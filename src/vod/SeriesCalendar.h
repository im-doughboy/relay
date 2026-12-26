#pragma once

#include "VodService.h"

#include <QDate>
#include <QObject>
#include <QSet>
#include <QVariantList>

class TmdbClient;

// The series calendar (QML: SeriesCalendar): the next episodes of the series a profile watches
// (or has on My List), by day, and which series had a new episode this week (their covers say so).
//
// TMDB says when each series' next episode airs (and when its last did); that is asked for each
// series and kept per profile in calendar.<profile>.json, fetched again after 12 hours. Needs a
// TMDB key.
class SeriesCalendar : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool available READ available NOTIFY changed)   // a TMDB key to ask with

public:
    struct Episode { QString date; int season = 0, episode = 0; QString name; };   // date: "2026-12-30"
    struct Entry { QString id, title, poster; Episode next, last; };

    SeriesCalendar(const QString &dir, VodService *vod, TmdbClient *tmdb, QObject *parent = nullptr);
    ~SeriesCalendar() override;

    int revision() const { return m_revision; }
    bool busy() const { return m_busy; }
    bool available() const;
    void setProfile(const QString &suffix);
    Q_INVOKABLE void refresh(bool force = false);
    // [{date, label, items: [{seriesId, title, poster, season, episode, name}]}], the coming days with something.
    Q_INVOKABLE QVariantList days() const;

    static QVariantList buildDays(const QVector<Entry> &entries, const QDate &today, int ahead = 60);
    // Series ids whose latest episode aired in the last seven days.
    static QSet<QString> freshIds(const QVector<Entry> &entries, const QDate &today);
    static Episode parseEpisode(const QJsonObject &o);

signals:
    void changed();

private:
    QString path() const;
    void load();
    void save() const;
    void start();
    void publish();

    QString m_dir, m_suffix;
    VodService *m_vod;
    TmdbClient *m_tmdb;
    QVector<Entry> m_entries;
    QString m_signature;
    qint64 m_at = 0;
    bool m_busy = false;
    bool m_waiting = false;
    int m_generation = 0;
    int m_revision = 0;
};
