#include "TopLists.h"

#include "Tmdb.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QPointer>
#include <QSaveFile>
#include <QUrlQuery>
#include <QtConcurrent>
#include <QtDebug>

#include <memory>

namespace {
constexpr qint64 kFreshFor = 12 * 3600;

QString fold(const QString &s)
{
    QString out;
    for (const QChar c : s.normalized(QString::NormalizationForm_KD))
        if (c.isLetterOrNumber()) out += c.toLower();
    return out;
}

// TMDB's watch provider ids (JustWatch's services).
struct Service { const char *name; int id; };
const Service kServices[] = {{"Netflix", 8}, {"Prime Video", 9}, {"Disney+", 337}, {"Apple TV+", 350},
                             {"Max", 1899}, {"Hulu", 15}, {"Paramount+", 531}, {"Peacock", 386}};
}

QString TopLists::regionCode()
{
    const QString code = QLocale::territoryToCode(QLocale().territory());
    return code.size() == 2 ? code : QStringLiteral("US");
}

QVector<TopLists::List> TopLists::definitions(const QString &region)
{
    QVector<List> out;
    for (const char *kind : {"movie", "series"}) {
        const bool movie = QLatin1String(kind) == QLatin1String("movie");
        const QString type = movie ? QStringLiteral("movie") : QStringLiteral("tv");
        auto add = [&](const QString &id, const QString &label, const QString &path, const QString &query, int pages, int keep, bool credit = false) {
            List l;
            l.kind = QLatin1String(kind);
            l.id = id;
            l.label = label;
            l.path = path;
            l.query = query;
            l.pages = pages;
            l.keep = keep;
            l.credit = credit;
            out.append(l);
        };
        add(QStringLiteral("top10"), tr("Top 10 today"), QStringLiteral("/trending/%1/day").arg(type), QString(), 1, 10);
        add(QStringLiteral("trending"), tr("Trending this week"), QStringLiteral("/trending/%1/week").arg(type), QString(), 1, 30);
        add(QStringLiteral("top100"), tr("Top 100"), QStringLiteral("/%1/top_rated").arg(type), QString(), 5, 100);
        for (const Service &s : kServices)
            add(QStringLiteral("svc:%1").arg(s.id), tr("On %1").arg(QLatin1String(s.name)), QStringLiteral("/discover/%1").arg(type),
                QStringLiteral("with_watch_providers=%1&watch_region=%2&sort_by=popularity.desc&watch_monetization_types=flatrate").arg(s.id).arg(region),
                1, 30, true);
        add(QStringLiteral("classics"), movie ? tr("Classic movies") : tr("Classic series"), QStringLiteral("/discover/%1").arg(type),
            movie ? QStringLiteral("sort_by=vote_average.desc&vote_count.gte=3000&primary_release_date.lte=1985-12-31")
                  : QStringLiteral("sort_by=vote_average.desc&vote_count.gte=500&first_air_date.lte=1995-12-31"),
            2, 30);
    }
    return out;
}

QVector<TopLists::Entry> TopLists::parseEntries(const QJsonObject &answer, bool series)
{
    QVector<Entry> out;
    for (const QJsonValue &v : answer.value(QLatin1String("results")).toArray()) {
        const QJsonObject o = v.toObject();
        const QString title = o.value(QLatin1String(series ? "name" : "title")).toString();
        const QString date = o.value(QLatin1String(series ? "first_air_date" : "release_date")).toString();
        if (!title.isEmpty()) out.append({title, date.left(4)});
    }
    return out;
}

TopLists::TopLists(const QString &dir, VodService *vod, TmdbClient *tmdb, QObject *parent)
    : QObject(parent), m_dir(dir), m_vod(vod), m_tmdb(tmdb)
{
    load();
    m_vod->setTopShelves([this](int section) { return shelves(section); });
    connect(m_vod, &VodService::stateChanged, this, [this] {
        if (!m_vod->loaded()) return;
        if (m_waiting) { m_waiting = false; refresh(); return; }
        if (m_vod->movieCount() != m_matchedMovies || m_vod->seriesCount() != m_matchedSeries) match();
    });
    connect(m_tmdb, &TmdbClient::keyAccepted, this, [this] { refresh(); });
}

TopLists::~TopLists()
{
    if (m_vod) m_vod->setTopShelves({});
}

QString TopLists::path() const
{
    return QDir(m_dir).filePath(QStringLiteral("toplists.json"));
}

void TopLists::load()
{
    m_lists.clear();
    m_at = 0;
    m_region.clear();
    QFile f(path());
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        m_at = o.value("at").toInteger();
        m_region = o.value("region").toString();
        QVector<List> shape = definitions(m_region.isEmpty() ? QStringLiteral("US") : m_region);
        const QJsonObject lists = o.value("lists").toObject();
        for (List &l : shape) {
            for (const QJsonValue &v : lists.value(l.kind + QLatin1Char('/') + l.id).toArray())
                l.entries.append({v.toArray().at(0).toString(), v.toArray().at(1).toString()});
            m_lists.append(l);
        }
    }
    ++m_revision;
    emit changed();
}

void TopLists::save() const
{
    QJsonObject lists;
    for (const List &l : m_lists) {
        QJsonArray entries;
        for (const Entry &e : l.entries) entries.append(QJsonArray{e.title, e.year});
        lists.insert(l.kind + QLatin1Char('/') + l.id, entries);
    }
    QDir().mkpath(m_dir);
    QSaveFile f(path());
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(QJsonObject{{"version", 1}, {"at", m_at}, {"region", m_region}, {"lists", lists}}).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

void TopLists::refresh(bool force)
{
    if (m_busy) return;
    if (!m_tmdb->active()) return;
    if (!m_vod->loaded()) { m_waiting = true; return; }
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    if (!force && m_region == regionCode() && now - m_at < kFreshFor && !m_lists.isEmpty()) {
        if (m_matchedMovies < 0) match();
        return;
    }
    fetchAll();
}

void TopLists::fetchAll()
{
    m_busy = true;
    const int generation = ++m_generation;
    const QString region = regionCode();
    auto lists = std::make_shared<QVector<List>>(definitions(region));
    auto pending = std::make_shared<int>(0);
    auto pages = std::make_shared<QVector<QVector<QVector<Entry>>>>(lists->size());   // list, page: what TMDB named
    auto finish = [this, lists, pages, pending, region, generation] {
        if (--*pending > 0) return;
        m_busy = false;
        for (int i = 0; i < lists->size(); ++i)
            for (const QVector<Entry> &page : pages->at(i)) (*lists)[i].entries += page;   // in page order
        if (generation != m_generation) return;
        // Nothing came at all (offline, key refused): the lists from before stay.
        int got = 0;
        for (const List &l : *lists) got += l.entries.size();
        if (got == 0) { qInfo().noquote() << "Top lists: TMDB gave none (kept the ones from before)"; return; }
        m_lists = *lists;
        m_region = region;
        m_at = QDateTime::currentSecsSinceEpoch();
        save();
        qInfo().noquote() << QStringLiteral("Top lists: %1 lists for %2").arg(m_lists.size()).arg(region);
        match();
    };
    for (int li = 0; li < lists->size(); ++li) {
        const List &l = lists->at(li);
        (*pages)[li].resize(l.pages);
        for (int page = 1; page <= l.pages; ++page) {
            QUrlQuery query(l.query);
            if (l.pages > 1) query.addQueryItem(QStringLiteral("page"), QString::number(page));
            ++*pending;
            const bool series = l.kind == QLatin1String("series");
            m_tmdb->fetchFresh(l.path, query, this, [pages, li, series, finish, page](int http, const QJsonObject &answer) {
                if (http == 200) (*pages)[li][page - 1] = parseEntries(answer, series);
                finish();
            });
        }
    }
    if (*pending == 0) { m_busy = false; }
}

// Which of each list's titles the catalogue has.
void TopLists::match()
{
    const int generation = ++m_matchGeneration;
    m_matchedMovies = m_vod->movieCount();
    m_matchedSeries = m_vod->seriesCount();
    QVector<List> lists = m_lists;
    const QVector<VodItem> movies = m_vod->catalogue(0), series = m_vod->catalogue(1);
    QPointer<TopLists> self(this);
    QtConcurrent::run([lists, movies, series]() mutable {
        QHash<QString, QVector<QPair<QString, QString>>> movieIndex;   // folded title: (year, id)
        QHash<QString, QString> seriesIndex;
        for (const VodItem &it : movies) {
            const TmdbClient::Query q = TmdbClient::clean(it.title, it.year);
            const QString f = fold(q.title);
            if (!f.isEmpty()) movieIndex[f].append({q.year, it.id});
        }
        for (const VodItem &it : series) {
            const QString f = fold(TmdbClient::clean(it.title, it.year).title);
            if (!f.isEmpty() && !seriesIndex.contains(f)) seriesIndex.insert(f, it.id);
        }
        for (List &l : lists) {
            l.ids.clear();
            for (const Entry &e : std::as_const(l.entries)) {
                if (l.ids.size() >= l.keep) break;
                const QString f = fold(TmdbClient::clean(e.title, e.year).title);
                QString id;
                if (l.kind == QLatin1String("series")) id = seriesIndex.value(f);
                else {
                    QString loose;
                    for (const auto &p : movieIndex.value(f)) {
                        if (p.first.isEmpty() || e.year.isEmpty() || p.first == e.year) { id = p.second; break; }
                        if (qAbs(p.first.toInt() - e.year.toInt()) <= 1) loose = p.second;
                    }
                    if (id.isEmpty()) id = loose;
                }
                if (!id.isEmpty() && !l.ids.contains(id)) l.ids.append(id);
            }
        }
        return lists;
    }).then(this, [self, generation](const QVector<List> &done) {
        if (!self || generation != self->m_matchGeneration) return;
        self->m_lists = done;
        ++self->m_revision;
        emit self->changed();
    });
}

QVector<VodService::TopShelf> TopLists::shelves(int section) const
{
    QVector<VodService::TopShelf> out;
    const QString kind = section == 0 ? QStringLiteral("movie") : QStringLiteral("series");
    for (const List &l : m_lists)
        if (l.kind == kind && l.ids.size() >= 3) out.append({l.id, l.label, l.ids, l.credit});
    return out;
}
