#include "SeriesCalendar.h"

#include "Tmdb.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QSaveFile>
#include <QtDebug>

#include <algorithm>
#include <memory>

namespace {
constexpr qint64 kFreshFor = 12 * 3600;
constexpr int kSeries = 30;

QJsonObject toJson(const SeriesCalendar::Episode &e)
{
    return {{"date", e.date}, {"season", e.season}, {"episode", e.episode}, {"name", e.name}};
}
SeriesCalendar::Episode fromJson(const QJsonObject &o)
{
    SeriesCalendar::Episode e;
    e.date = o.value("date").toString();
    e.season = o.value("season").toInt();
    e.episode = o.value("episode").toInt();
    e.name = o.value("name").toString();
    return e;
}
}

SeriesCalendar::SeriesCalendar(const QString &dir, VodService *vod, TmdbClient *tmdb, QObject *parent)
    : QObject(parent), m_dir(dir), m_vod(vod), m_tmdb(tmdb)
{
    load();
    connect(m_vod, &VodService::stateChanged, this, [this] {
        if (m_waiting && m_vod->loaded()) { m_waiting = false; refresh(); }
    });
    connect(m_tmdb, &TmdbClient::keyAccepted, this, [this] { refresh(); });
}

SeriesCalendar::~SeriesCalendar() = default;

bool SeriesCalendar::available() const { return m_tmdb->active(); }

QString SeriesCalendar::path() const
{
    return QDir(m_dir).filePath(QStringLiteral("calendar%1.json").arg(m_suffix));
}

void SeriesCalendar::setProfile(const QString &suffix)
{
    if (suffix == m_suffix) return;
    m_suffix = suffix;
    ++m_generation;   // a fetch for the last profile is dropped
    m_busy = false;
    load();
}

void SeriesCalendar::load()
{
    m_entries.clear();
    m_at = 0;
    m_signature.clear();
    QFile f(path());
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        m_at = o.value("at").toInteger();
        m_signature = o.value("signature").toString();
        for (const QJsonValue &v : o.value("series").toArray()) {
            const QJsonObject s = v.toObject();
            m_entries.append({s.value("id").toString(), s.value("title").toString(), s.value("poster").toString(),
                              fromJson(s.value("next").toObject()), fromJson(s.value("last").toObject())});
        }
    }
    publish();
}

void SeriesCalendar::save() const
{
    QJsonArray series;
    for (const Entry &e : m_entries)
        series.append(QJsonObject{{"id", e.id}, {"title", e.title}, {"poster", e.poster}, {"next", toJson(e.next)}, {"last", toJson(e.last)}});
    QDir().mkpath(m_dir);
    QSaveFile f(path());
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(QJsonObject{{"version", 1}, {"at", m_at}, {"signature", m_signature}, {"series", series}}).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

void SeriesCalendar::publish()
{
    m_vod->setNewEpisodes(freshIds(m_entries, QDate::currentDate()));
    ++m_revision;
    emit changed();
}

SeriesCalendar::Episode SeriesCalendar::parseEpisode(const QJsonObject &o)
{
    Episode e;
    if (o.isEmpty()) return e;
    e.date = o.value(QLatin1String("air_date")).toString();
    e.season = o.value(QLatin1String("season_number")).toInt();
    e.episode = o.value(QLatin1String("episode_number")).toInt();
    e.name = o.value(QLatin1String("name")).toString();
    return e;
}

void SeriesCalendar::refresh(bool force)
{
    if (m_busy || !m_tmdb->active()) return;
    if (!m_vod->loaded()) { m_waiting = true; return; }
    const QVariantList watched = m_vod->watchedSeries(kSeries);
    QStringList ids;
    for (const QVariant &v : watched) ids << v.toMap().value("id").toString();
    ids.sort();   // the same series watched in another order need no asking
    const QString signature = ids.join(QLatin1Char(','));
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    if (!force && signature == m_signature && now - m_at < kFreshFor) return;
    start();
}

void SeriesCalendar::start()
{
    const QVariantList watched = m_vod->watchedSeries(kSeries);
    const int generation = ++m_generation;
    m_busy = true;
    emit changed();
    auto found = std::make_shared<QVector<Entry>>();
    auto pending = std::make_shared<int>(watched.size());
    QStringList ids;
    for (const QVariant &v : watched) ids << v.toMap().value("id").toString();
    QStringList sortedIds = ids;
    sortedIds.sort();
    const QString signature = sortedIds.join(QLatin1Char(','));
    auto finish = [this, found, pending, generation, signature, ids] {
        if (--*pending > 0) return;
        if (generation != m_generation) return;
        m_busy = false;
        // In the order the series were asked for. One TMDB gave no answer for
        // (offline, a refused key) keeps what was known about it.
        QVector<Entry> sorted;
        for (const QString &id : ids) {
            const auto is = [&id](const Entry &e) { return e.id == id; };
            const auto fresh = std::find_if(found->cbegin(), found->cend(), is);
            if (fresh != found->cend()) { sorted.append(*fresh); continue; }
            const auto known = std::find_if(m_entries.cbegin(), m_entries.cend(), is);
            if (known != m_entries.cend()) sorted.append(*known);
        }
        m_entries = sorted;
        // Nothing at all answered: ask again next time.
        if (!found->isEmpty() || ids.isEmpty()) {
            m_signature = signature;
            m_at = QDateTime::currentSecsSinceEpoch();
        }
        save();
        qInfo().noquote() << QStringLiteral("Calendar: %1 series").arg(m_entries.size());
        publish();
    };
    if (watched.isEmpty()) { *pending = 1; finish(); return; }
    for (const QVariant &v : watched) {
        const QVariantMap s = v.toMap();
        const QString id = s.value("id").toString(), title = s.value("title").toString();
        m_tmdb->lookup(QStringLiteral("series"), title, s.value("year").toString(), this,
                       [this, found, finish, id, title, poster = s.value("poster").toString()](const QVariantMap &info) {
            const int tmdbId = info.value("id").toInt();
            if (tmdbId <= 0) { finish(); return; }
            m_tmdb->fetchFresh(QStringLiteral("/tv/%1").arg(tmdbId), QUrlQuery(), this, [found, finish, id, title, poster](int http, const QJsonObject &o) {
                if (http == 200)
                    found->append({id, title, poster, parseEpisode(o.value("next_episode_to_air").toObject()),
                                   parseEpisode(o.value("last_episode_to_air").toObject())});
                finish();
            });
        });
    }
}

QVariantList SeriesCalendar::days() const
{
    // Not what this profile may not see now (a lock or a limit set since it was watched).
    QVector<Entry> shown;
    for (const Entry &e : m_entries)
        if (!m_vod->loaded() || !m_vod->titleBlocked(QStringLiteral("series"), e.id)) shown.append(e);
    return buildDays(shown, QDate::currentDate());
}

QVariantList SeriesCalendar::buildDays(const QVector<Entry> &entries, const QDate &today, int ahead)
{
    QMap<QDate, QVariantList> byDay;
    for (const Entry &e : entries) {
        const QDate d = QDate::fromString(e.next.date, Qt::ISODate);
        if (!d.isValid() || d < today || d > today.addDays(ahead)) continue;
        byDay[d].append(QVariantMap{{"seriesId", e.id}, {"title", e.title}, {"poster", e.poster},
                                    {"season", e.next.season}, {"episode", e.next.episode}, {"name", e.next.name}});
    }
    QVariantList out;
    for (auto it = byDay.cbegin(); it != byDay.cend(); ++it) {
        QVariantList items = it.value();
        std::sort(items.begin(), items.end(), [](const QVariant &a, const QVariant &b) {
            return a.toMap().value("title").toString().localeAwareCompare(b.toMap().value("title").toString()) < 0;
        });
        const qint64 away = today.daysTo(it.key());
        const QString label = away == 0 ? tr("Today") : away == 1 ? tr("Tomorrow") : QLocale().toString(it.key(), QLocale::LongFormat);
        out.append(QVariantMap{{"date", it.key().toString(Qt::ISODate)}, {"label", label}, {"items", items}});
    }
    return out;
}

QSet<QString> SeriesCalendar::freshIds(const QVector<Entry> &entries, const QDate &today)
{
    QSet<QString> out;
    for (const Entry &e : entries) {
        const QDate d = QDate::fromString(e.last.date, Qt::ISODate);
        if (d.isValid() && d <= today && d.daysTo(today) <= 7) out.insert(e.id);
    }
    return out;
}
