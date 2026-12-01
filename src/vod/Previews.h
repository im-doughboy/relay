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
// other devices); any other provider is taken to have one.
class Previews : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    // The playlists something is playing from now, one entry per connection.
    Q_PROPERTY(QStringList playing READ playing WRITE setPlaying NOTIFY playingChanged)

public:
    Previews(VodService *vod, AppSettings *settings, Parental *parental, const QString &dataDir, QObject *parent = nullptr);
    ~Previews() override;

    bool enabled() const;
    void setEnabled(bool on);
    QStringList playing() const { return m_playing; }
    void setPlaying(const QStringList &playlistIds);
    // A playlist that's recording (one more connection).
    void setRecordingCheck(std::function<bool(const QString &)> check) { m_recording = std::move(check); }

    // May this title (Vod.detailsReady()) have a preview: switched on, its file
    // known, and nothing the parental lock holds back.
    Q_INVOKABLE bool allowed(const QVariantMap &details) const;
    // Asks for its preview: answers with ready() or none(), with the number
    // returned. The one before is off.
    Q_INVOKABLE int request(const QVariantMap &details);
    // It's over (or isn't wanted after all): its connection is free.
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
    // Index into `sources` ([{quality (0..4), free}]): the smallest copy with
    // a free connection; -1: none.
    static int choose(const QVariantList &sources);

signals:
    void enabledChanged();
    void playingChanged();
    // {url, userAgent, from, length, duration, episode}
    void ready(int token, const QVariantMap &preview);
    void none(int token);

private:
    bool loginOf(const QString &playlistId, XtreamParser::Credentials *c) const;
    QString accountOf(const QString &playlistId) const;    // the same login in two playlists is one account
    int usedHere(const QString &account) const;
    void refreshAccounts(const QSet<QString> &playlistIds, std::function<void()> then);
    void go(int token);
    void give(int token);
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

    int m_token = 0;                    // the one asked for last, 0 = none
    int m_lastToken = 0;
    QVariantMap m_details;
    QString m_key, m_source;            // its spot's key; the playlist it plays from
    struct Known { Account account; bool measured = false; qint64 at = 0; };
    QHash<QString, Known> m_accounts;
    QHash<QString, qint64> m_closedAt;  // when Relay last let a connection go: the provider may still count it
    QHash<QString, qint64> m_bad;       // "playlist|title": didn't play lately
    QHash<QString, QPair<double, qint64>> m_spots;   // title -> seconds, when used
};
