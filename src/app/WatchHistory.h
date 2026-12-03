#pragma once

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QTimer>
#include <QVariantList>

// WatchHistory (QML: History): what the one watching has watched, per
// profile, on this device and in backups. For each movie and series: how far
// it got, whether it was finished (Watched at) or left in the first ten
// minutes and never resumed, when each episode was watched (how fast a series
// went), the hours of the day and the devices. Plus a thumb up or down.
// Nothing about the person: no age, gender or other details.
//
// A title is known by its cleaned name and year (as Trakt and TMDB know it),
// so the same film from two playlists is one entry; an episode counts for its
// series.
class WatchHistory : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int revision READ revision NOTIFY changed)

public:
    // dir: where history.json (and history.<profile>.json) go.
    explicit WatchHistory(const QString &dir, QObject *parent = nullptr);
    ~WatchHistory() override;

    int revision() const { return m_revision; }
    // Who's watching (Profiles::fileSuffix).
    void setProfile(const QString &suffix);
    void saveNow();

    // From a playback descriptor (kind, title, year, seriesTitle, season, episode).
    static QString keyOf(const QVariantMap &descriptor);

    // Playing: where it is now, and whether that counts as watched.
    void record(const QVariantMap &descriptor, double position, double duration, bool finished);
    // Marked watched (or not) by hand.
    void markWatched(const QVariantMap &descriptor, bool watched);
    // Trakt's history (TraktService::parseWatched): fills in what isn't here.
    void importTrakt(const QVariantMap &watched);

    // 2 love it, 1 like it, -1 not for me, 0 none.
    Q_INVOKABLE int thumb(const QVariantMap &descriptor) const;
    Q_INVOKABLE void setThumb(const QVariantMap &descriptor, int value);

    // Every title, with what For you needs: {key, kind, title, year, thumb,
    // finished, quit, progress (0..1), episodes, perDay (series), last (ms),
    // hours [24], devices {tv, pc}}.
    Q_INVOKABLE QVariantList entries() const;
    QJsonObject entry(const QString &key) const { return m_entries.value(key); }

    void setDevice(const QString &device) { m_device = device; }

signals:
    void changed();
    // Rated (Trakt rates it too).
    void thumbed(const QVariantMap &descriptor, int value);

private:
    QString path() const;
    void load();
    void touch();
    QJsonObject fresh(const QVariantMap &descriptor, const QString &key) const;

    QString m_dir;
    QString m_suffix;
    QString m_device;
    QHash<QString, QJsonObject> m_entries;
    QString m_lastKey;
    qint64 m_lastAt = 0;
    int m_revision = 0;
    bool m_dirty = false;
    QTimer m_saveTimer;
};
