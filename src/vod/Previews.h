#pragma once

#include "sources/XtreamParser.h"

#include <QHash>
#include <QObject>
#include <QPair>
#include <QSet>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

class AppSettings;
class Parental;
class QNetworkAccessManager;
class QTimer;
class VodService;

// Previews (QML: Previews): a short scene of a title that has no trailer
// Relay can play, from the title's own file. Decides whether one may play,
// from which source and where it starts. Watching one counts for nothing: no
// Continue watching, no progress, no Trakt.
//
// One at a time, and only from a provider with a connection to spare: an
// Xtream account says how many it has (and how many are in use, here or on
// other devices); any other provider is taken to have one. What's being
// watched comes first: when it drops just after a preview from the same
// account opened, the preview ends, and after the second time that account
// gets no previews beside it for a day.
//
// Providers may go on counting connections Relay has closed (a live channel
// that reconnects leaves one each time). An account that says it's full, but
// had a connection to spare earlier and was used by Relay lately, gets one
// try; refused, it's left alone for a while. One that has been full all along
// is in use somewhere else, and isn't tried.
class Previews : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    // The playlists something is playing from now, one entry per connection.
    Q_PROPERTY(QStringList playing READ playing WRITE setPlaying NOTIFY playingChanged)
    // The TV's own player is free for a preview (live TV has let go of it, nothing else uses it):
    // a larger copy is worth asking for, and the preview plays on it instead of Relay's decoding.
    Q_PROPERTY(bool tvPlayerFree READ tvPlayerFree WRITE setTvPlayerFree NOTIFY tvPlayerFreeChanged)

public:
    Previews(VodService *vod, AppSettings *settings, Parental *parental, const QString &dataDir, QObject *parent = nullptr);
    ~Previews() override;

    bool enabled() const;
    void setEnabled(bool on);
    QStringList playing() const { return m_playing; }
    bool tvPlayerFree() const { return m_tvFree; }
    void setTvPlayerFree(bool on) { if (on != m_tvFree) { m_tvFree = on; emit tvPlayerFreeChanged(); } }
    void setPlaying(const QStringList &playlistIds);
    // A playlist that's recording (one more connection).
    void setRecordingCheck(std::function<bool(const QString &)> check) { m_recording = std::move(check); }

    // May this title (Vod.detailsReady()) have a preview: switched on, its file
    // known, and nothing the parental lock holds back.
    Q_INVOKABLE bool allowed(const QVariantMap &details) const;
    // Asks for its preview: answers with ready() or none(), with the number
    // returned. The one before is off.
    // `sinceMs`: how long ago the title was selected (for the log).
    Q_INVOKABLE int request(const QVariantMap &details, int sinceMs = -1);
    // The accounts' numbers, ahead of the first preview.
    Q_INVOKABLE void prepare();
    // It shows its first picture. It doesn't (slow, refused…): ready() again
    // with another copy, or false when there's none.
    Q_INVOKABLE void opened(int token);
    Q_INVOKABLE bool hasNext(int token) const;
    Q_INVOKABLE bool next(int token, const QString &why, bool refused = true);
    // What's being watched was cut off by its provider.
    Q_INVOKABLE void streamDropped();
    // It's over (or isn't wanted after all): its connection is free.
    // Where a preview that was showing had got to: asked for again at once, it goes on from there.
    Q_INVOKABLE void leftAt(int token, double seconds);
    Q_INVOKABLE void release(int token);
    // Where the scene was found, for the next time. And: it didn't play.
    Q_INVOKABLE void remember(int token, double seconds);
    Q_INVOKABLE void failed(int token);

    // ---- pieces, for the tests ----
    // What to play: {episodeIndex (-1: the movie), from (seconds; -1: find a scene), duration}; {} when nothing.
    static QVariantMap sceneOf(const QVariantMap &details);
    static bool adultRated(const QVariantMap &details);
    struct Account { int limit = 1; int elsewhere = 0; };
    // Connections free, with `here` of them used by Relay itself.
    static int freeConnections(const Account &a, int here) { return a.limit - a.elsewhere - here; }
    // player_api.php's max_connections (1 when it doesn't say) and active_cons; false: not an account's answer.
    static bool parseAccount(const QByteArray &json, int *limit, int *active);
    // Index into `sources` ([{quality (0..4), free, ms}]): with a free
    // connection, the one that's been opening faster (`ms`, 0: not known),
    // then the smaller copy, 4K last (`maybe`, a try, after all others); -1: none.
    // `larger`: the TV's own player plays it, so the best copy below 4K, not the smallest.
    static int choose(const QVariantList &sources, bool larger = false);
    // Tests: how long an account's numbers hold, and a closed connection may stay counted.
    void setAccountTimes(int every, int linger) { m_accountMs = every; m_lingerMs = linger; }

signals:
    void enabledChanged();
    void playingChanged();
    void tvPlayerFreeChanged();
    // {url, userAgent, from, length, duration, episode}
    void ready(int token, const QVariantMap &preview);
    void none(int token, const QString &why);
    // End it now: what's being watched needs the connection.
    void stopNow(int token);

private:
    bool loginOf(const QString &playlistId, XtreamParser::Credentials *c) const;
    QString accountOf(const QString &playlistId) const;    // the same login in two playlists is one account
    int usedHere(const QString &account) const;
    void refreshAccounts(const QSet<QString> &playlistIds, std::function<void()> then);
    void go(int token);
    void give(int token, const QString &why, const QString &log);
    int pick(QVariantList *sources, QStringList *why = nullptr) const;
    bool start(int token);
    void tryEnded(bool opened);
    static QString hashed(const QString &account);
    void load();
    void save();
    QString keyOf(const QVariantMap &details) const;

    VodService *m_vod;
    AppSettings *m_settings;
    Parental *m_parental;
    QString m_file;
    QNetworkAccessManager *m_net;
    QTimer *m_saveTimer;
    std::function<bool(const QString &)> m_recording;
    QStringList m_playing;
    bool m_tvFree = false;

    int m_token = 0;                    // the one asked for last, 0 = none
    int m_lastToken = 0;
    QVariantMap m_details;
    QString m_key, m_source;            // its spot's key; the playlist it plays from
    QString m_lastAccount;              // where the last preview was opened, and when
    qint64 m_connectedAt = 0;
    qint64 m_startedAt = 0;             // this one, 0: not yet
    bool m_opened = false, m_beside = false;   // beside: something else was playing from that account
    bool m_try = false;                 // this one is a try (see above)
    qint64 m_lingerMs = 90 * 1000;
    qint64 m_accountMs = 60 * 1000;     // an account's numbers are asked for again after this
    QSet<int> m_tried;                  // copies tried for this title
    int m_attempt = 0;
    struct Known { Account account; bool measured = false, said = false; qint64 at = 0; int ms = 0; qint64 aloneUntil = 0; int drops = 0; int least = 1000; qint64 noTryUntil = 0; bool asking = false; };
    QHash<QString, Known> m_accounts;
    QHash<QString, QList<std::function<void()>>> m_waiting;   // for an account's numbers
    QHash<QString, qint64> m_closedAt;  // when Relay last let a connection go: the provider may still count it
    QHash<QString, qint64> m_bad;       // "playlist|title": didn't play lately
    QHash<QString, QPair<double, qint64>> m_spots;   // title -> seconds, when used
    QString m_leftKey;
    double m_leftSeconds = 0;
    qint64 m_leftWhen = 0;
};
