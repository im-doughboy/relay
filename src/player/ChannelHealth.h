#pragma once

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QVector>

class AppSettings;
class ChannelModel;
class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

// Channel health check (QML: Health): plays a few seconds of each channel in
// a group, one at a time, and marks it working, slow or not working, so dead
// ones can be hidden. Switch to a working copy goes to working copies first.
// What it finds is kept for a week.
class ChannelHealth : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool running READ running NOTIFY progress)
    Q_PROPERTY(int done READ done NOTIFY progress)
    Q_PROPERTY(int total READ total NOTIFY progress)
    Q_PROPERTY(int revision READ revision NOTIFY changed)   // what's known changed (QML bindings)

public:
    enum State { Unknown = 0, Working = 1, Slow = 2, Dead = 3 };
    Q_ENUM(State)

    ChannelHealth(ChannelModel *channels, AppSettings *settings, const QString &dataDir, QObject *parent = nullptr);
    ~ChannelHealth() override;

    bool running() const { return m_queue.size() > 0 || m_reply; }
    int done() const { return m_done; }
    int total() const { return m_total; }
    int revision() const { return m_revision; }

    // Checks every channel in the group (ChannelModel's group index).
    Q_INVOKABLE void check(int group);
    Q_INVOKABLE void stop();
    // "working", "slow", "dead" or "" for a channel of the playlist in use.
    Q_INVOKABLE QString stateOf(int globalIndex) const;
    State state(const QString &playlistId, const QString &key) const;
    Q_INVOKABLE int deadIn(int group) const;
    // Hides the group's channels found not working; how many.
    Q_INVOKABLE int hideDead(int group);

    // ---- pieces, for the tests ----
    // From what came back: `bytes` in `ms` (or an HTTP error / nothing in time).
    static State judge(int httpStatus, qint64 bytes, qint64 ms, bool timedOut);
    static bool isLimit(int httpStatus) { return httpStatus == 407 || httpStatus == 429 || httpStatus == 458 || httpStatus == 509; }
    void setTimes(int enoughMs, int giveUpMs) { m_slowMs = enoughMs; m_giveUpMs = giveUpMs; }

signals:
    void progress();
    void changed();
    // Done (or stopped); `busy`: the provider has no connection to spare.
    void finished(int working, int slow, int dead, bool busy);

private:
    struct Known { State state = Unknown; qint64 at = 0; };
    void next();
    void probe(const QString &url, const QString &userAgent, int depth);
    void settle(State s);
    void load();
    void save();
    QString keyFor(int globalIndex) const;

    ChannelModel *m_channels;
    AppSettings *m_settings;
    QString m_file;
    QNetworkAccessManager *m_net;
    QTimer *m_timer;
    QPointer<QNetworkReply> m_reply;
    QVector<int> m_queue;
    int m_current = -1, m_done = 0, m_total = 0, m_retried = 0;
    int m_counts[4] = {0, 0, 0, 0};
    qint64 m_bytes = 0, m_started = 0;
    int m_slowMs = 4000, m_giveUpMs = 10000;
    QHash<QString, Known> m_known;   // "playlist|key"
    int m_revision = 0;
};
