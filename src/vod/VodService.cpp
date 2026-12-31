#include "app/Profiles.h"
#include "app/AppSettings.h"
#include "VodService.h"
#include "models/Parallel.h"

#include "app/Servers.h"

#include <QDateTime>

#include "app/Log.h"
#include "app/UserLibrary.h"
#include "sources/PortalClient.h"
#include "Tmdb.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QMutex>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QPointer>
#include <QSet>
#include <QRegularExpression>
#include <QSettings>
#include <QStringDecoder>
#include <QTimer>
#include <QRandomGenerator>
#include <QUrlQuery>
#include <QtConcurrent>
#include <tuple>

#ifdef RELAY_WEBOS
#include <malloc.h>
#endif

#include <algorithm>
#include <utility>
#include <limits>
#include <memory>
#include <numeric>

namespace {

constexpr qint64 kCacheMaxAgeSecs = 24 * 3600;
constexpr int kTimeoutMs = 120000;
const char *const kLists[4] = {"get_vod_categories", "get_vod_streams",
                               "get_series_categories", "get_series"};

QString fold(const QString &s)
{
    const QString d = s.normalized(QString::NormalizationForm_KD);
    QString out;
    out.reserve(d.size());
    for (const QChar c : d) {
        if (c.category() == QChar::Mark_NonSpacing) continue;
        out.append(c.toLower());
    }
    return out;
}

QStringList foldAll(const QVector<VodItem> &items)
{
    QStringList out;
    out.reserve(items.size());
    for (const VodItem &it : items) out << fold(it.title);
    return out;
}

// What a freshly read list needs before it's shown, worked out on the thread
// that read it: names folded for searching, and where each title is by id.
template <typename Catalogue> void foldAndIndex(Catalogue &cat)
{
    cat.movieFolded = foldAll(cat.movies);
    cat.seriesFolded = foldAll(cat.series);
    cat.movieIndex.reserve(cat.movies.size());
    for (int i = 0; i < cat.movies.size(); ++i) cat.movieIndex.insert(cat.movies[i].id, i);
    cat.seriesIndex.reserve(cat.series.size());
    for (int i = 0; i < cat.series.size(); ++i) cat.seriesIndex.insert(cat.series[i].id, i);
}

bool matches(const QString &folded, const QStringList &tokens)
{
    for (const QString &t : tokens)
        if (!folded.contains(t)) return false;
    return true;
}

QStringList tokensOf(const QString &text)
{
    return fold(text).split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

QString minutesLeft(double pos, double dur)
{
    if (dur <= 0) return QCoreApplication::translate("VodService", "%1 min in").arg(qRound(pos / 60));
    const int left = qMax(1, qRound((dur - pos) / 60));
    return QCoreApplication::translate("VodService", "%1 min left").arg(left);
}

QString episodeCode(int season, int episode)
{
    return QStringLiteral("S%1 E%2").arg(season).arg(episode);
}

QVariantMap itemMap(const VodItem &it, const QString &kind)
{
    return {
        {QStringLiteral("kind"), kind},
        {QStringLiteral("id"), it.id},
        {QStringLiteral("title"), it.title},
        {QStringLiteral("poster"), it.poster},
        {QStringLiteral("year"), it.year},
        {QStringLiteral("rating"), it.rating},
        {QStringLiteral("added"), it.added},   // seconds since 1970, 0: the server doesn't say
    };
}

} // namespace

// ---- VodModel ------------------------------------------------------------------

namespace {

// Logs which steps took the time, when together they took long enough to be felt.
struct StepTimes {
    QString what;
    QStringList steps;
    QElapsedTimer all, one;
    explicit StepTimes(QString w) : what(std::move(w)) { all.start(); one.start(); }
    void done(const char *step) { steps << QStringLiteral("%1 %2").arg(QLatin1String(step)).arg(one.restart()); }
    ~StepTimes()
    {
        if (all.elapsed() > 150)
            qInfo().noquote() << QStringLiteral("%1 took %2 ms (%3)").arg(what).arg(all.elapsed()).arg(steps.join(QStringLiteral(", ")));
    }
};

// For going through a whole list: whether a title is locked or barred depends
// only on its category, so it's asked once for each, not for all 100,000.
// (perTitle: with an age limit each title has its own answer.)
template <typename Ask> auto perCategory(Ask ask, bool perTitle)
{
    // Titles mostly come a category at a time: the last answer is tried first.
    return [ask, perTitle, known = QHash<QString, bool>(), last = QString(), answer = false, any = false](const VodItem &it) mutable {
        if (perTitle) return bool(ask(it));
        if (any && it.categoryId == last) return answer;
        auto at = known.constFind(it.categoryId);
        if (at == known.constEnd()) at = known.insert(it.categoryId, ask(it));
        any = true;
        last = it.categoryId;
        return answer = at.value();
    };
}
// A list this long is shown a step at a time (see inTurns).
constexpr int kBigCatalogue = 20000;
}

// Putting 80,000 titles into the grid at once held a TV's screen for most of a
// second: a big list starts with its first screenfuls, the rest following.
namespace {
#ifdef RELAY_WEBOS
constexpr int kAllAtOnce = 8000, kFirstRows = 1000, kMoreRows = 800;   // each lot under 200 ms on a TV
// And the poster cards on screen are made a line at a time: all at once,
// they held it for 150 ms.
constexpr int kLine = 8, kLines = 4, kShort = 200;
#else
constexpr int kAllAtOnce = 8000, kFirstRows = 1000, kMoreRows = 2000;
#endif
}

void VodModel::setRows(QVector<Row> rows)
{
    ++m_fill;
    beginResetModel();
    if (m_rows.size() > 5000 || m_later.size() > 5000) letGo(std::move(m_rows), std::move(m_where), std::move(m_later));
    m_rows = {};
    m_where = {};
    m_later = {};
    m_missed.clear();
    m_next = 0;
#ifdef RELAY_WEBOS
    // Long lists only: a short one (Continue watching) is made again while
    // you're in it, and has to keep your place.
    const bool inLots = rows.size() > kShort;
    const int first = kLine;
#else
    const bool inLots = rows.size() > kAllAtOnce;
    const int first = kFirstRows;
#endif
    if (inLots) {
        m_later = std::move(rows);
        m_rows.reserve(m_later.size());
        m_where.reserve(m_later.size());
        takeRows(first);
    } else {
        m_rows = std::move(rows);
        for (int i = 0; i < m_rows.size(); ++i) m_where[m_rows[i].kind + QLatin1Char(':') + m_rows[i].item.id].append(i);
    }
    endResetModel();
    emit countChanged();
    if (m_next < m_later.size()) QTimer::singleShot(16, this, [this, fill = m_fill] { addMore(fill); });
}

void VodModel::update(QVector<Row> rows)
{
    if (m_rows.isEmpty() || m_next < m_later.size()) { setRows(std::move(rows)); return; }
    auto keyOf = [](const Row &r) { return QString(r.kind + QLatin1Char(':') + r.item.id); };
    QSet<QString> wanted;
    for (const Row &r : std::as_const(rows)) wanted.insert(keyOf(r));
    bool any = false;
    for (int last = int(m_rows.size()) - 1; last >= 0; --last) {
        if (wanted.contains(keyOf(m_rows[last]))) continue;
        int first = last;
        while (first > 0 && !wanted.contains(keyOf(m_rows[first - 1]))) --first;
        beginRemoveRows({}, first, last);
        m_rows.remove(first, last - first + 1);
        endRemoveRows();
        any = true;
        last = first;
    }
    QSet<QString> shown;
    for (const Row &r : std::as_const(m_rows)) shown.insert(keyOf(r));
    for (int i = 0; i < rows.size(); ++i) {
        if (i < m_rows.size() && keyOf(m_rows[i]) == keyOf(rows[i])) continue;
        int end = i;
        while (end < rows.size() && !shown.contains(keyOf(rows[end]))) ++end;
        if (end == i) { setRows(std::move(rows)); return; }   // in another order
        beginInsertRows({}, i, end - 1);
        for (int j = i; j < end; ++j) m_rows.insert(j, rows[j]);
        endInsertRows();
        any = true;
        i = end - 1;
    }
    if (!any) return;
    m_where = {};
    for (int i = 0; i < m_rows.size(); ++i) m_where[keyOf(m_rows[i])].append(i);
    emit countChanged();
}

void VodModel::takeRows(int n)
{
    for (; n > 0 && m_next < m_later.size(); --n, ++m_next) {
        Row r = std::move(m_later[m_next]);
        const QString key = r.kind + QLatin1Char(':') + r.item.id;
        // A poster that arrived while it waited.
        if (!m_missed.isEmpty())
            if (const auto it = m_missed.constFind(key); it != m_missed.constEnd()) {
                r.item.poster = it->poster;
                r.item.year = it->year;
                r.item.rating = it->rating;
            }
        m_where[key].append(int(m_rows.size()));
        m_rows.append(std::move(r));
    }
}

void VodModel::addMore(quint64 fill)
{
    if (fill != m_fill) return;   // another list since
#ifdef RELAY_WEBOS
    const int lot = m_rows.size() < kLine * kLines ? kLine : kMoreRows;
    const int wait = m_rows.size() < kLine * kLines ? 40 : 16;   // a frame drawn between lines
#else
    const int lot = kMoreRows, wait = 16;
#endif
    const int n = qMin<int>(lot, int(m_later.size()) - m_next);
    beginInsertRows({}, int(m_rows.size()), int(m_rows.size()) + n - 1);
    takeRows(n);
    endInsertRows();
    emit countChanged();
    if (m_next < m_later.size()) {
        QTimer::singleShot(wait, this, [this, fill] { addMore(fill); });
        return;
    }
    letGo(std::move(m_later));
    m_later = {};
    m_missed.clear();
    m_next = 0;
}

void VodModel::updateItem(const QString &kind, const VodItem &item)
{
    // Looked up, not searched: thousands of posters can arrive at once.
    const QString key = kind + QLatin1Char(':') + item.id;
    if (m_next < m_later.size()) m_missed.insert(key, item);
    for (int i : m_where.value(key)) {
        m_rows[i].item.poster = item.poster;
        m_rows[i].item.year = item.year;
        m_rows[i].item.rating = item.rating;
        emit dataChanged(index(i), index(i), {PosterRole, YearRole, RatingRole});
    }
}

void VodModel::refreshMarks()
{
    if (m_rows.isEmpty()) return;
    emit dataChanged(index(0), index(int(m_rows.size()) - 1),
                     {ProgressRole, WatchedRole, FavoriteRole, SubtitleRole, BadgeRole});
}

int VodModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant VodModel::data(const QModelIndex &index, int role) const
{
    const Row *r = row(index.row());
    if (!r) return {};
    switch (role) {
    case IdRole: return r->item.id;
    case KindRole: return r->kind;
    case TitleRole: return r->item.title;
    case PosterRole: return r->item.poster;
    case YearRole: return r->item.year;
    case RatingRole: return r->item.rating;
    case SubtitleRole: return r->subtitle;
    case ProgressRole:
    case WatchedRole: {
        const QString key = r->progressKey.isEmpty() && r->kind == QLatin1String("movie")
            ? QStringLiteral("movie:") + r->item.id : r->progressKey;
        const QVariantMap p = m_library && !key.isEmpty() ? m_library->vodProgress(key) : QVariantMap();
        const bool watched = p.value(QStringLiteral("watched")).toBool();
        if (role == WatchedRole) return watched;
        const double dur = p.value(QStringLiteral("dur")).toDouble();
        if (watched || dur <= 0) return -1.0;
        return qBound(0.0, p.value(QStringLiteral("pos")).toDouble() / dur, 1.0);
    }
    case FavoriteRole:
        return m_library && m_library->isVodFavorite(r->kind + QLatin1Char(':') + r->item.id);
    case BadgeRole:
        return m_badger ? m_badger(r->kind, r->item) : QString();
    }
    return {};
}

QHash<int, QByteArray> VodModel::roleNames() const
{
    return {
        {IdRole, "itemId"}, {KindRole, "kind"}, {TitleRole, "title"}, {PosterRole, "poster"},
        {YearRole, "year"}, {RatingRole, "rating"}, {SubtitleRole, "subtitle"},
        {ProgressRole, "progress"}, {WatchedRole, "watched"}, {FavoriteRole, "favorite"}, {BadgeRole, "badge"},
    };
}

// ---- VodService ------------------------------------------------------------------

VodService::VodService(UserLibrary *library, const QString &cacheDir, QObject *parent)
    : QObject(parent), m_library(library), m_cacheRoot(cacheDir),
      m_net(new QNetworkAccessManager(this)), m_items(new VodModel(this)),
      m_tmdb(new TmdbClient(cacheDir, this))
{
    const QSettings stored;   // one: each new one reads the settings file again
    setWatchedAt(stored.value(QStringLiteral("vod/watchedAt"), 90).toInt());
    m_skipMode = qBound(0, stored.value(QStringLiteral("vod/skipMode"), 0).toInt(), 2);
    m_items->setLibrary(library);
    m_items->setBadger([this](const QString &kind, const VodItem &item) { return badgeOf(kind, item); });
    connect(m_tmdb, &TmdbClient::keyRejected, this, &VodService::tmdbKeyRejected);
    connect(m_tmdb, &TmdbClient::keyAccepted, this, &VodService::tmdbKeyAccepted);
#ifdef RELAY_WEBOS
    // On a TV each playlist's catalogue on its own unless turned on in
    // Settings: several together take more memory than a TV gives an app.
    const bool combineByDefault = false;
#else
    const bool combineByDefault = true;
#endif
    m_combine = stored.value(QStringLiteral("vod/combine"), combineByDefault).toBool();
    // Other playlists' catalogues arrive one by one: merged once they settle.
    m_mergeTimer = new QTimer(this);
    m_mergeTimer->setSingleShot(true);
    m_mergeTimer->setInterval(250);
    connect(m_mergeTimer, &QTimer::timeout, this, [this] {
        if (!merge()) return;   // shown when the background merge is done
        emit stateChanged();
        rebuildCategories();
        rebuild();
    });
}

// ---- TMDB ----------------------------------------------------------------------------------

void VodService::setTmdbKey(const QString &key)
{
    const bool was = m_tmdb->active();
    m_tmdb->setKey(key);
    if (m_tmdb->active() && !was && m_loaded) fillPosters();
}

void VodService::checkTmdbKey(const QString &key)
{
    m_tmdb->check(key, this, [this](bool ok, const QString &message) { emit tmdbChecked(ok, message); });
}

// ---- Trakt ---------------------------------------------------------------------------------

QString VodService::matchKey(const QString &title)
{
    QString out;
    for (const QChar c : TmdbClient::clean(title).title.normalized(QString::NormalizationForm_KD))
        if (c.isLetterOrNumber()) out += c.toLower();
    return out;
}

bool VodService::traktMovieWatched(const QHash<QString, QList<int>> &trakt, const VodItem &item)
{
    const auto it = trakt.constFind(matchKey(item.title));
    if (it == trakt.constEnd()) return false;
    const int year = TmdbClient::clean(item.title, item.year).year.toInt();
    if (year <= 0) return true;
    for (int y : it.value())
        if (y <= 0 || qAbs(y - year) <= 1) return true;
    return false;
}

void VodService::applyTraktWatched(const QVariantMap &watched)
{
    m_traktMovies.clear();
    m_traktEpisodes.clear();
    for (const QVariant &v : watched.value(QStringLiteral("movies")).toList()) {
        const QVariantMap m = v.toMap();
        m_traktMovies[matchKey(m.value(QStringLiteral("title")).toString())].append(m.value(QStringLiteral("year")).toInt());
    }
    for (const QVariant &v : watched.value(QStringLiteral("episodes")).toList()) {
        const QVariantMap e = v.toMap();
        m_traktEpisodes[matchKey(e.value(QStringLiteral("title")).toString())]
            .insert(QStringLiteral("%1:%2").arg(e.value(QStringLiteral("season")).toInt()).arg(e.value(QStringLiteral("episode")).toInt()));
    }
    markTraktMovies();
}

void VodService::markTraktMovies()
{
    if (m_traktMovies.isEmpty() || m_movies.isEmpty()) return;
    // Matching every title's name is slow on a TV (tens of thousands of
    // movies): done away from the screen, then marked here.
    const quint64 gen = m_generation;
    QtConcurrent::run([movies = m_movies, trakt = m_traktMovies] {
        QStringList ids;
        for (const VodItem &it : movies)
            if (traktMovieWatched(trakt, it)) ids << it.id;
        return ids;
    }).then(this, [this, gen](const QStringList &ids) {
        if (gen == m_generation) markTraktMovies(ids);
    });
}

void VodService::markTraktMovies(const QStringList &ids)
{
    int marked = 0;
    for (const QString &id : ids) {
        const auto at = m_movieIndex.constFind(id);
        if (at == m_movieIndex.constEnd()) continue;
        const VodItem &it = m_movies.at(at.value());
        const QString key = QStringLiteral("movie:") + it.id;
        const QVariantMap p = m_library->vodProgress(key);
        if (p.value(QStringLiteral("watched")).toBool()) continue;
        QVariantMap entry = itemMap(it, QStringLiteral("movie"));
        entry.remove(QStringLiteral("url"));
        entry.insert(QStringLiteral("pos"), 1);
        entry.insert(QStringLiteral("dur"), 1);
        entry.insert(QStringLiteral("t"), p.isEmpty() ? QDateTime::currentMSecsSinceEpoch() : p.value(QStringLiteral("t")).toLongLong());
        entry.insert(QStringLiteral("watched"), true);
        entry.insert(QStringLiteral("trakt"), true);
        m_library->setVodProgress(key, entry);
        ++marked;
    }
    if (marked > 0) {
        qInfo().noquote() << QStringLiteral("Trakt: marked %1 movies watched").arg(marked);
        m_items->refreshMarks();
    }
}

void VodService::fillPosters()
{
    if (!m_tmdb->active()) return;
    auto list = std::make_shared<QVector<PosterAsk>>();
    QSet<QString> asked;
    auto ask = [&](const QString &kind, const VodItem &it) {
        if (!it.poster.isEmpty()) return;
        const QString key = kind + QLatin1Char(':') + it.id;
        if (asked.contains(key)) return;
        asked.insert(key);
        list->append(PosterAsk{kind, it.id, it.title, it.year});
    };
    // What's on screen first, then everything else.
    for (int i = 0; i < m_items->count(); ++i)
        if (const VodModel::Row *r = m_items->row(i)) ask(r->kind, r->item);
    for (const VodItem &it : std::as_const(m_movies)) ask(QStringLiteral("movie"), it);
    for (const VodItem &it : std::as_const(m_series)) ask(QStringLiteral("series"), it);
    if (list->isEmpty()) return;
    qInfo().noquote() << QStringLiteral("TMDB: looking up %1 titles without a poster").arg(list->size());
    askPosters(m_generation, list, 0);
}

// A few milliseconds' worth at a time: answers already kept come back at
// once, and a thousand of them together held a TV's screen for two seconds.
void VodService::askPosters(quint64 gen, const std::shared_ptr<QVector<PosterAsk>> &list, int from)
{
    if (gen != m_generation) return;
    QElapsedTimer spent;
    spent.start();
    while (from < list->size() && spent.elapsed() < 8) {
        const PosterAsk a = list->at(from++);
        const QString kind = a.kind, id = a.id;
        m_tmdb->lookup(kind, a.title, a.year, this, [this, gen, kind, id](const QVariantMap &info) {
            if (gen != m_generation || info.isEmpty()) return;
            putPoster(gen, kind, id, info.value(QStringLiteral("poster")).toString(), info.value(QStringLiteral("year")).toString(),
                      info.value(QStringLiteral("rating")).toDouble());
        });
    }
    if (from < list->size())
        QTimer::singleShot(8, this, [this, gen, list, from] { askPosters(gen, list, from); });
}

QStringList VodService::movieUrls(const QString &id) const
{
    QStringList out;
    if (const VodItem *own = find(QStringLiteral("movie"), id); own && !own->url.isEmpty()) out << own->url;
    for (const SourceRef &r : m_sourcesOf.value(QStringLiteral("movie:") + id)) {
        const VodService *svc = r.extra >= 0 && r.extra < m_extras.size() ? m_extras[r.extra].svc : this;
        if (const VodItem *it = svc ? svc->find(QStringLiteral("movie"), r.id) : nullptr; it && !it->url.isEmpty() && !out.contains(it->url))
            out << it->url;
    }
    return out;
}

// A poster found for a title that had none, into its list and the grid. While
// another thread is still reading a big list, writing to it would copy all
// 100,000 titles on the screen's thread: it waits a moment instead.
void VodService::putPoster(quint64 gen, const QString &kind, const QString &id, const QString &poster,
                           const QString &year, double rating, int waited)
{
    if (gen != m_generation || poster.isEmpty()) return;
    const bool movie = kind == QLatin1String("movie");
    QVector<VodItem> &list = movie ? m_movies : m_series;
    const auto &index = movie ? m_movieIndex : m_seriesIndex;
    const auto at = index.constFind(id);
    if (at == index.constEnd() || at.value() >= list.size() || !list.at(at.value()).poster.isEmpty()) return;
    if (list.size() >= kBigCatalogue && !list.isDetached() && waited < 20) {
        QTimer::singleShot(150, this, [this, gen, kind, id, poster, year, rating, waited] {
            putPoster(gen, kind, id, poster, year, rating, waited + 1);
        });
        return;
    }
    VodItem &item = list[at.value()];
    item.poster = poster;
    if (item.year.isEmpty()) item.year = year;
    if (item.rating <= 0) item.rating = rating;
    m_items->updateItem(kind, item);
}

void VodService::publish(const QVariantMap &dIn)
{
    QVariantMap d = dIn;
    // A movie on your own server: the server's trailer, when it has one.
    if (m_trailerFinder && d.value(QStringLiteral("kind")).toString() == QLatin1String("movie")) {
        const QString id = d.value(QStringLiteral("id")).toString();
        const auto known = m_serverTrailers.constFind(id);
        if (known != m_serverTrailers.constEnd()) {
            if (!known->isEmpty()) d.insert(QStringLiteral("trailer"), *known);
        } else if (!m_askingTrailer.contains(id)) {
            const QStringList urls = movieUrls(id);
            if (!urls.isEmpty()) {
                m_askingTrailer.insert(id);
                QPointer<VodService> self(this);
                m_trailerFinder(urls, [self, id](const QString &trailer) {
                    if (!self) return;
                    self->m_askingTrailer.remove(id);
                    self->m_serverTrailers.insert(id, trailer);
                    if (trailer.isEmpty()) return;
                    // The page as last sent, now with the trailer.
                    const QString key = QStringLiteral("movie:") + id;
                    auto recent = self->m_recentDetails.find(key);
                    if (recent == self->m_recentDetails.end()) return;
                    recent->second.insert(QStringLiteral("trailer"), trailer);
                    emit self->detailsReady(recent->second);
                });
            }
        }
    }
    auto send = [this](const QVariantMap &sent) {
        QVariantMap out = sent;
        // What it's certified for, kept for age limits.
        const QString certified = out.value(QStringLiteral("certification")).toString();
        if (m_certified && !certified.isEmpty()) {
            const QString kind = out.value(QStringLiteral("kind")).toString();
            if (const VodItem *item = find(kind, out.value(QStringLiteral("id")).toString()))
                m_certified(kind == QLatin1String("movie") ? 0 : 1, *item, certified);
        }
        if (out.value(QStringLiteral("kind")).toString() == QLatin1String("movie")) {
            const QString server = m_serverTrailers.value(out.value(QStringLiteral("id")).toString());
            if (!server.isEmpty()) out.insert(QStringLiteral("trailer"), server);
        }
        // Kept a while: browsing moves across many titles and back.
        if (m_recentDetails.size() > 400) m_recentDetails.clear();
        m_recentDetails.insert(out.value(QStringLiteral("kind")).toString() + QLatin1Char(':') + out.value(QStringLiteral("id")).toString(),
                               {QDateTime::currentSecsSinceEpoch(), out});
        QMetaObject::invokeMethod(this, [this, out] { emit detailsReady(out); }, Qt::QueuedConnection);
    };
    const bool series = d.value(QStringLiteral("kind")).toString() == QLatin1String("series");
    QList<int> seasons;
    bool episodeGaps = false;
    for (const QVariant &v : d.value(QStringLiteral("seasons")).toList())
        if (seasons.size() < 12) seasons << v.toMap().value(QStringLiteral("number")).toInt();
    for (const QVariant &v : d.value(QStringLiteral("episodes")).toList())
        if (v.toMap().value(QStringLiteral("title")).toString().isEmpty() || v.toMap().value(QStringLiteral("plot")).toString().isEmpty())
            { episodeGaps = true; break; }
    const bool gaps = d.value(QStringLiteral("plot")).toString().isEmpty() || d.value(QStringLiteral("poster")).toString().isEmpty()
        || d.value(QStringLiteral("backdrop")).toString().isEmpty() || d.value(QStringLiteral("cast")).toString().isEmpty()
        || (series && episodeGaps);
    if (!m_tmdb->active()) { send(d); return; }
    // Nothing missing: shown now, and TMDB's extras (logo, age rating,
    // writers) follow when they're here (usually from its cache).
    if (!gaps) send(d);

    const quint64 gen = m_generation;
    const QString kind = series ? QStringLiteral("series") : QStringLiteral("movie");
    m_tmdb->details(kind, d.value(QStringLiteral("title")).toString(), d.value(QStringLiteral("year")).toString(),
                    series && episodeGaps ? seasons : QList<int>(), this, [this, gen, d, kind, send, gaps](const QVariantMap &t) {
        if (gen != m_generation) return;
        if (t.isEmpty()) { if (gaps) send(d); return; }
        QVariantMap out = d;
        bool added = false;
        for (const char *k : {"plot", "poster", "backdrop", "genre", "cast", "director", "duration", "year", "trailer",
                              "logo", "certification", "writer"}) {
            const QString key = QLatin1String(k);
            if (out.value(key).toString().isEmpty() && !t.value(key).toString().isEmpty()) { out.insert(key, t.value(key)); added = true; }
        }
        if (!gaps && !added) return;   // already sent, and TMDB had nothing more
        if (out.value(QStringLiteral("rating")).toDouble() <= 0) out.insert(QStringLiteral("rating"), t.value(QStringLiteral("rating")));
        const QVariantMap eps = t.value(QStringLiteral("episodes")).toMap();
        if (!eps.isEmpty()) {
            QVariantList episodes = out.value(QStringLiteral("episodes")).toList();
            for (QVariant &v : episodes) {
                QVariantMap e = v.toMap();
                const QVariantMap m = eps.value(QStringLiteral("%1:%2").arg(e.value(QStringLiteral("season")).toInt())
                                                    .arg(e.value(QStringLiteral("episode")).toInt())).toMap();
                if (m.isEmpty()) continue;
                for (const auto &[mine, theirs] : {std::pair{"title", "title"}, std::pair{"plot", "plot"}, std::pair{"poster", "still"}})
                    if (e.value(QLatin1String(mine)).toString().isEmpty())
                        e.insert(QLatin1String(mine), m.value(QLatin1String(theirs)));
                v = e;
            }
            out.insert(QStringLiteral("episodes"), episodes);
        }
        // The grid gets the poster too.
        putPoster(gen, kind, out.value(QStringLiteral("id")).toString(), out.value(QStringLiteral("poster")).toString());
        send(out);
    });
}

void VodService::requestBackdrop(const QString &kind, const QString &id)
{
    const QString key = kind + QLatin1Char(':') + id;
    // A title only another playlist has: found in that playlist's catalogue, asked of TMDB from here
    // (one cache for all), and answered under the id the page knows it by.
    if (id.startsWith(QLatin1Char('@'))) {
        const QString pid = id.mid(1).section(QLatin1Char(':'), 0, 0), theirs = id.mid(1).section(QLatin1Char(':'), 1);
        if (!m_tmdb->active() || m_askingBackdrop.contains(key)) return;
        for (const Extra &e : std::as_const(m_extras)) {
            if (e.playlistId != pid) continue;
            const VodItem *item = e.svc->find(kind, theirs);
            if (!item || item->title.isEmpty()) return;
            m_askingBackdrop.insert(key);
            const quint64 gen = m_generation;
            m_tmdb->lookup(kind, item->title, item->year, this, [this, gen, kind, id, key](const QVariantMap &info) {
                m_askingBackdrop.remove(key);
                if (gen != m_generation) return;
                emit backdropReady(kind, id, info.value(QStringLiteral("backdrop")).toString());   // empty: TMDB has none
            });
            return;
        }
        return;
    }
    // Details seen lately already have it.
    const auto recent = m_recentDetails.constFind(key);
    if (recent != m_recentDetails.constEnd()) {
        const QString url = recent->second.value(QStringLiteral("backdrop")).toString();
        if (!url.isEmpty()) {
            QMetaObject::invokeMethod(this, [this, kind, id, url] { emit backdropReady(kind, id, url); }, Qt::QueuedConnection);
            return;
        }
    }
    if (!m_tmdb->active() || m_askingBackdrop.contains(key)) return;
    const VodItem *item = find(kind, id);
    if (!item || item->title.isEmpty()) return;
    m_askingBackdrop.insert(key);
    const quint64 gen = m_generation;
    m_tmdb->lookup(kind, item->title, item->year, this, [this, gen, kind, id, key](const QVariantMap &info) {
        m_askingBackdrop.remove(key);
        if (gen != m_generation) return;
        // Empty when TMDB has none: the page then knows not to wait for one.
        emit backdropReady(kind, id, info.value(QStringLiteral("backdrop")).toString());
    });
}

QStringList VodService::sortNames() const
{
    return {tr("Default order"), tr("Recently added"), tr("A–Z"), tr("Top rated"), tr("Newest")};
}

void VodService::setSection(int s)
{
    s = qBound(0, s, 1);
    if (s == m_section) return;
    m_section = s;
    emit sectionChanged();
    rebuildCategories();
    // Keep the same kind of category when switching between movies and series.
    if (!m_category.startsWith(QLatin1String("c:"))) rebuild();
    else setCategory(QStringLiteral("all"));
}

void VodService::setCategory(const QString &id)
{
    if (id == m_category) return;
    m_category = id;
    emit categoryChanged();
    rebuild();
}

void VodService::setFilter(const QString &f)
{
    if (f == m_filter) return;
    m_filter = f;
    emit filterChanged();
    rebuild();
}

void VodService::setSort(int s)
{
    s = qBound(0, s, 4);
    if (s == m_sort) return;
    m_sort = s;
    emit sortChanged();
    rebuild();
}

void VodService::setStatus(const QString &status)
{
    if (status == m_status) return;
    m_status = status;
    emit stateChanged();
}

void VodService::setError(const QString &error)
{
    if (error == m_error) return;
    m_error = error;
    emit stateChanged();
}

void VodService::setLoading(bool loading)
{
    if (loading == m_loading) return;
    m_loading = loading;
    emit stateChanged();
}

QString VodService::cachePath(const QString &name) const
{
    return m_cacheRoot + QLatin1Char('/') + m_account + QLatin1Char('/') + name + QStringLiteral(".json");
}

// ---- source -------------------------------------------------------------------------

void VodService::setSource(const PlaylistResult &result)
{
    const bool wasAvailable = available();
    Mode mode = Mode::None;
    XtreamParser::Credentials creds;
    QString account;
    if (!result.portalAccount.isEmpty()) {
        mode = Mode::Portal;
        account = QStringLiteral("portal-") + result.portalAccount;
    } else if (!result.xtreamServer.isEmpty() && !result.xtreamUser.isEmpty()) {
        mode = Mode::Xtream;
        creds.server = result.xtreamServer;
        creds.username = result.xtreamUser;
        creds.password = result.xtreamPassword;
        account = QString::fromLatin1(
            QCryptographicHash::hash((XtreamParser::normalizeServer(creds.server).toString()
                                      + QLatin1Char('\n') + creds.username).toUtf8(),
                                     QCryptographicHash::Sha1).toHex().left(12));
    } else if (!result.vodMovies.isEmpty() || !result.vodEpisodes.isEmpty()) {
        mode = Mode::M3u;
        account = QStringLiteral("m3u");
    }

    const bool same = mode == m_mode && account == m_account
        && (mode != Mode::Xtream || creds.password == m_creds.password);
    m_m3uMovies = result.vodMovies;
    m_m3uEpisodes = result.vodEpisodes;
    if (same && (mode == Mode::Xtream || mode == Mode::Portal) && m_loaded) {
        // Same account, catalogue already here: the playlist entries aren't needed.
        m_m3uMovies.clear();
        m_m3uEpisodes.clear();
        return;
    }

    clear();
    m_mode = mode;
    m_creds = creds;
    m_account = account;
    m_portal = result.portalAccount;
    m_m3uMovies = result.vodMovies;
    m_m3uEpisodes = result.vodEpisodes;
    if (wasAvailable != available()) emit availableChanged();
    if (m_mode == Mode::None) return;
    qInfo().noquote() << (m_mode == Mode::Portal ? QStringLiteral("VOD: using the portal's movies and series")
                          : m_mode == Mode::Xtream
                              ? QStringLiteral("VOD: using the server's movie and series lists")
                              : QStringLiteral("VOD: using the playlist's %1 movie and %2 episode entries")
                                    .arg(m_m3uMovies.size()).arg(m_m3uEpisodes.size()));
#ifndef RELAY_WEBOS
    // Have it ready by the time someone opens Movies; the cache makes this cheap.
    QTimer::singleShot(6000, this, &VodService::ensureLoaded);
#endif
    // On a TV it loads when Movies & series opens: a large catalogue (or
    // several playlists' together) takes 150 MB or more that live TV needs.
}

// Other playlists' services are deleted when the playlist changes.
VodService::~VodService() { dropLists(); }

// The lists, freed on another thread and left empty.
void VodService::dropLists()
{
    letGo(std::move(m_movies), std::move(m_series), std::move(m_movieFolded), std::move(m_seriesFolded),
          std::move(m_movieIndex), std::move(m_seriesIndex), std::move(m_ownMovies), std::move(m_ownSeries),
          std::move(m_ownMovieIndex), std::move(m_ownSeriesIndex), std::move(m_ownMovieFolded),
          std::move(m_ownSeriesFolded), std::move(m_sourcesOf), std::move(m_m3uEpisodeMap), std::move(m_match),
          std::move(m_m3uMovies), std::move(m_m3uEpisodes), std::move(m_seriesDetails));
    m_match = {};
    m_matchSerial = 0;
}

void VodService::clear()
{
    const bool wasAvailable = available();
    ++m_generation;
    m_mode = Mode::None;
    m_creds = {};
    m_account.clear();
    ++m_catalogueSerial;
    dropLists();
    m_m3uMovies.clear();
    m_m3uEpisodes.clear();
    m_movies.clear();
    m_series.clear();
    m_movieCats.clear();
    m_seriesCats.clear();
    m_movieFolded.clear();
    m_seriesFolded.clear();
    m_movieIndex.clear();
    m_seriesIndex.clear();
    m_ownMovies.clear();
    m_ownMovieIndex.clear();
    m_ownSeriesIndex.clear();
    m_ownSeries.clear();
    m_ownMovieCats.clear();
    m_ownSeriesCats.clear();
    m_ownMovieFolded.clear();
    m_ownSeriesFolded.clear();
    m_sourcesOf.clear();
    m_m3uEpisodeMap.clear();
    m_seriesDetails.clear();
    m_recentDetails.clear();   // by id: another playlist's title can have the same one
    m_portal.clear();
    m_portalInfo.clear();
    m_loaded = false;
    m_loading = false;
    m_status.clear();
    m_error.clear();
    emit stateChanged();
    rebuildCategories();
    rebuild();
    if (wasAvailable != available()) emit availableChanged();
#ifdef RELAY_WEBOS
    trimMemory();   // a few seconds from now, on a worker
#endif
}

void VodService::ensureLoaded()
{
    m_wanted = true;
    // Other playlists' catalogues only show when combined.
    for (const Extra &e : std::as_const(m_extras)) if (extraShown(e)) e.svc->ensureLoaded();
    if (m_mode == Mode::None || m_loaded || m_loading) return;
    loadFromCacheOrNetwork(false);
}

void VodService::release()
{
    for (const Extra &e : std::as_const(m_extras)) e.svc->release();
    m_wanted = false;
    if (!m_loaded && !m_loading) return;
    qInfo().noquote() << "VOD: letting go of the catalogue until Movies & series opens again";
    ++m_generation;   // a load still on its way is dropped
    ++m_catalogueSerial;
    // Freeing three playlists' titles here held a TV's screen for two seconds,
    // while its owner was somewhere else.
    letGo(std::move(m_movies), std::move(m_series), std::move(m_movieFolded), std::move(m_seriesFolded),
          std::move(m_movieIndex), std::move(m_seriesIndex), std::move(m_ownMovies), std::move(m_ownSeries),
          std::move(m_ownMovieIndex), std::move(m_ownSeriesIndex), std::move(m_ownMovieFolded),
          std::move(m_ownSeriesFolded), std::move(m_sourcesOf), std::move(m_m3uEpisodeMap), std::move(m_match));
    m_match = {};
    m_matchSerial = 0;
    m_movies.clear();
    m_series.clear();
    m_movieCats.clear();
    m_seriesCats.clear();
    m_movieFolded.clear();
    m_seriesFolded.clear();
    m_movieIndex.clear();
    m_seriesIndex.clear();
    m_ownMovies.clear();
    m_ownMovieIndex.clear();
    m_ownSeriesIndex.clear();
    m_ownSeries.clear();
    m_ownMovieCats.clear();
    m_ownSeriesCats.clear();
    m_ownMovieFolded.clear();
    m_ownSeriesFolded.clear();
    m_sourcesOf.clear();
    m_m3uEpisodeMap.clear();
    m_seriesDetails.clear();
    m_recentDetails.clear();
    m_loaded = false;
    m_loading = false;
    m_status.clear();
    emit stateChanged();
    rebuildCategories();
    rebuild();
#ifdef RELAY_WEBOS
    trimMemory();
#endif
}

void VodService::reload()
{
    if (m_combine) for (const Extra &e : std::as_const(m_extras)) e.svc->reload();
    if (m_mode == Mode::None || m_loading) return;
    m_seriesDetails.clear();
    loadFromCacheOrNetwork(true);
}

void VodService::loadFromCacheOrNetwork(bool forceNetwork)
{
    setError(QString());
    if (m_mode == Mode::M3u) {
        useM3uFallback(QString());
        return;
    }
    if (m_mode == Mode::Portal) {
        const QFileInfo fi(cachePath(QStringLiteral("portal")));
        if (forceNetwork || !fi.exists()) { fetchFromPortal(false); return; }
        setLoading(true);
        setStatus(tr("Loading movies and series…"));
        const quint64 gen = m_generation;
        const bool stale = QDateTime::currentSecsSinceEpoch() - fi.lastModified().toSecsSinceEpoch() > kCacheMaxAgeSecs;
        const QString path = fi.filePath();
        QtConcurrent::run([path] {
            QFile f(path);
            Catalogue cat = f.open(QIODevice::ReadOnly) ? portalCatalogueFromJson(f.readAll()) : Catalogue();
            cat.fromCache = true;
            return cat;
        }).then(this, [this, gen, stale](Catalogue cat) {
            if (gen != m_generation) return;
            if (cat.movies.isEmpty() && cat.series.isEmpty()) { fetchFromPortal(false); return; }
            applyCatalogue(std::move(cat));
            if (stale) fetchFromPortal(true);
        });
        return;
    }

    bool haveCache = !forceNetwork;
    qint64 oldest = std::numeric_limits<qint64>::max();
    for (const char *name : kLists) {
        const QFileInfo fi(cachePath(QString::fromLatin1(name)));
        if (!fi.exists()) { haveCache = false; break; }
        oldest = qMin(oldest, fi.lastModified().toSecsSinceEpoch());
    }
    if (!haveCache) { fetchFromServer(false); return; }

    setLoading(true);
    setStatus(tr("Loading movies and series…"));
    const quint64 gen = m_generation;
    QStringList paths;
    for (const char *name : kLists) paths << cachePath(QString::fromLatin1(name));
    const bool stale = QDateTime::currentSecsSinceEpoch() - oldest > kCacheMaxAgeSecs;
    QtConcurrent::run([paths] {
        Catalogue cat;
        QByteArray data[4];
        for (int i = 0; i < 4; ++i) {
            QFile f(paths[i]);
            if (f.open(QIODevice::ReadOnly)) data[i] = f.readAll();
        }
        cat.movieCats = VodParser::parseCategories(data[0]);
        data[0].clear();
        cat.movies = VodParser::parseMovies(data[1]);
        data[1].clear();   // each file's text goes as soon as it's read: tens of MB
        cat.seriesCats = VodParser::parseCategories(data[2]);
        data[2].clear();
        cat.series = VodParser::parseSeries(data[3]);
        data[3].clear();
        foldAndIndex(cat);
        cat.fromCache = true;
        return cat;
    }).then(this, [this, gen, stale](Catalogue cat) {
        if (gen != m_generation) return;
        const bool empty = cat.movies.isEmpty() && cat.series.isEmpty();
        if (empty) { fetchFromServer(false); return; }
        applyCatalogue(std::move(cat));
        // The saved copy is good, so the playlist's own entries aren't needed.
        m_m3uMovies.clear();
        m_m3uEpisodes.clear();
        if (stale) fetchFromServer(true);   // refresh in the background
    });
}

QNetworkReply *VodService::get(const QString &action, const QString &extra)
{
    QUrl url = XtreamParser::apiUrl(m_creds, action);
    if (!extra.isEmpty()) {
        QUrlQuery q(url);
        const int eq = extra.indexOf(QLatin1Char('='));
        q.addQueryItem(extra.left(eq), extra.mid(eq + 1));
        url.setQuery(q);
    }
    QNetworkRequest req(QUrl(Servers::instance()->route(url.toString())));
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  AppSettings::effectiveUserAgent());
    req.setTransferTimeout(kTimeoutMs);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    return m_net->get(req);
}

void VodService::fetchFromServer(bool quiet)
{
    setLoading(true);
    if (!quiet) setStatus(tr("Loading movies and series…"));
    const quint64 gen = m_generation;

    struct Pending {
        QByteArray data[4];
        QString error[4];
        qint64 received[4] = {0, 0, 0, 0};
        int remaining = 4;
        QElapsedTimer timer;
    };
    auto pending = std::make_shared<Pending>();
    pending->timer.start();

    for (int i = 0; i < 4; ++i) {
        QNetworkReply *reply = get(QString::fromLatin1(kLists[i]));
        if (!quiet) {
            connect(reply, &QNetworkReply::downloadProgress, this, [this, gen, pending, i](qint64 got, qint64) {
                if (gen != m_generation) return;
                pending->received[i] = got;
                const qint64 total = pending->received[0] + pending->received[1]
                    + pending->received[2] + pending->received[3];
                if (total > 512 * 1024)
                    setStatus(tr("Loading movies and series… %1 MB").arg(total / 1048576.0, 0, 'f', 1));
            });
        }
        connect(reply, &QNetworkReply::finished, this, [this, reply, gen, pending, i, quiet] {
            reply->deleteLater();
            if (gen != m_generation) return;
            if (reply->error() != QNetworkReply::NoError) {
                const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                pending->error[i] = http >= 400 ? tr("the server responded with HTTP %1").arg(http)
                                                : reply->errorString();
            } else {
                pending->data[i] = reply->readAll();
            }
            if (--pending->remaining > 0) return;

            // Checking, saving and reading 80 MB of lists held a TV's screen for
            // ten seconds: all of it away from the UI thread.
            const qint64 took = pending->timer.elapsed();
            QStringList paths;
            for (const char *list : kLists) paths << cachePath(QString::fromLatin1(list));
            const QString folder = m_cacheRoot + QLatin1Char('/') + m_account;
            const QString notAList = tr("the server didn't send a list");
            if (!quiet) setStatus(tr("Reading movies and series…"));
            QtConcurrent::run([pending, paths, folder, notAList] {
                for (int k = 0; k < 4; ++k)
                    if (pending->error[k].isEmpty() && !VodParser::isList(pending->data[k])) {
                        pending->error[k] = notAList;
                        pending->data[k].clear();
                    }
                Catalogue cat;
                if (!pending->error[1].isEmpty() && !pending->error[3].isEmpty()) return cat;
                // Cache what arrived.
                QDir().mkpath(folder);
                for (int k = 0; k < 4; ++k) {
                    if (!pending->error[k].isEmpty()) continue;
                    QSaveFile f(paths[k]);
                    if (f.open(QIODevice::WriteOnly)) { f.write(pending->data[k]); f.commit(); }
                }
                cat.movieCats = VodParser::parseCategories(pending->data[0]);
                cat.movies = VodParser::parseMovies(pending->data[1]);
                cat.seriesCats = VodParser::parseCategories(pending->data[2]);
                cat.series = VodParser::parseSeries(pending->data[3]);
                foldAndIndex(cat);
                return cat;
            }).then(this, [this, gen, pending, took, quiet](Catalogue cat) {
                if (gen != m_generation) return;
                const bool moviesOk = pending->error[1].isEmpty();
                const bool seriesOk = pending->error[3].isEmpty();
                qInfo().noquote() << QStringLiteral("VOD: server lists downloaded in %1 ms (%2 MB)%3")
                                         .arg(took)
                                         .arg((pending->data[1].size() + pending->data[3].size()) / 1048576.0, 0, 'f', 1)
                                         .arg(moviesOk && seriesOk ? QString()
                                              : QStringLiteral(" · problems: movies %1, series %2")
                                                    .arg(moviesOk ? QStringLiteral("ok") : pending->error[1],
                                                         seriesOk ? QStringLiteral("ok") : pending->error[3]));
                for (QByteArray &d : pending->data) d.clear();
                if (!moviesOk && !seriesOk) {
                    const QString why = pending->error[1];
                    if (!m_m3uMovies.isEmpty() || !m_m3uEpisodes.isEmpty()) { useM3uFallback(why); return; }
                    setLoading(false);
                    setStatus(QString());
                    if (!quiet) setError(tr("Couldn't load movies and series: %1.").arg(why));
                    return;
                }
                if (cat.movies.isEmpty() && cat.series.isEmpty()
                    && (!m_m3uMovies.isEmpty() || !m_m3uEpisodes.isEmpty())) {
                    useM3uFallback(tr("the server's lists are empty"));
                    return;
                }
                applyCatalogue(std::move(cat));
                m_m3uMovies.clear();       // not needed with the server's lists
                m_m3uEpisodes.clear();
            });
        });
    }
}

void VodService::useM3uFallback(const QString &reason)
{
    if (!reason.isEmpty())
        qInfo().noquote() << "VOD: server lists unavailable (" << reason << "), using the playlist entries";
    setLoading(true);
    setStatus(tr("Reading movies and series…"));
    const quint64 gen = m_generation;
    const QVector<Channel> movies = m_m3uMovies, episodes = m_m3uEpisodes;
    QtConcurrent::run([movies, episodes] {
        const VodParser::M3uCatalogue m = VodParser::buildM3uCatalogue(movies, episodes);
        Catalogue cat;
        cat.movies = m.movies;
        cat.series = m.series;
        for (const QString &c : m.movieCategories) cat.movieCats.append({c, c});
        for (const QString &c : m.seriesCategories) cat.seriesCats.append({c, c});
        cat.m3uEpisodes = m.episodes;
        foldAndIndex(cat);
        return cat;
    }).then(this, [this, gen](Catalogue cat) {
        if (gen != m_generation) return;
        applyCatalogue(std::move(cat));
    });
}

// ---- Stalker / MAC portal -------------------------------------------------------------------

namespace {
QJsonObject itemJson(const VodItem &it)
{
    return {{"id", it.id}, {"title", it.title}, {"poster", it.poster}, {"cat", it.categoryId}, {"year", it.year},
            {"rating", it.rating}, {"added", double(it.added)}, {"url", it.url}};
}
VodItem itemFromJson(const QJsonObject &o)
{
    VodItem it;
    it.id = o.value(QLatin1String("id")).toString();
    it.title = o.value(QLatin1String("title")).toString();
    it.poster = o.value(QLatin1String("poster")).toString();
    it.categoryId = o.value(QLatin1String("cat")).toString();
    it.year = o.value(QLatin1String("year")).toString();
    it.rating = o.value(QLatin1String("rating")).toDouble();
    it.added = qint64(o.value(QLatin1String("added")).toDouble());
    it.url = o.value(QLatin1String("url")).toString();
    return it;
}
// get_categories: [{id, title}], "*" (all) left out.
QVector<VodParser::Category> portalCategories(const QByteArray &json, const QString &prefix)
{
    QVector<VodParser::Category> out;
    const QJsonValue js = QJsonDocument::fromJson(json).object().value(QLatin1String("js"));
    for (const QJsonValue &v : js.toArray()) {
        const QJsonObject o = v.toObject();
        const QJsonValue idv = o.value(QLatin1String("id"));
        const QString id = idv.isDouble() ? QString::number(idv.toInt()) : idv.toString();
        const QString name = o.value(QLatin1String("title")).toString().trimmed();
        if (id.isEmpty() || id == QLatin1String("*") || name.isEmpty()) continue;
        out.append({prefix + id, name});
    }
    return out;
}
constexpr int kPortalParallel = 6;
constexpr int kPortalMaxPagesPerCategory = 500;
} // namespace

QByteArray VodService::portalCatalogueToJson(const Catalogue &cat)
{
    auto cats = [](const QVector<VodParser::Category> &list) {
        QJsonArray a;
        for (const auto &c : list) a.append(QJsonObject{{"id", c.id}, {"name", c.name}});
        return a;
    };
    auto items = [](const QVector<VodItem> &list) {
        QJsonArray a;
        for (const VodItem &it : list) a.append(itemJson(it));
        return a;
    };
    QJsonObject info;
    for (auto it = cat.portalInfo.begin(); it != cat.portalInfo.end(); ++it)
        info.insert(it.key(), QJsonObject::fromVariantMap(it.value()));
    return QJsonDocument(QJsonObject{{"version", 1}, {"movieCats", cats(cat.movieCats)}, {"seriesCats", cats(cat.seriesCats)},
                                     {"movies", items(cat.movies)}, {"series", items(cat.series)}, {"info", info}})
        .toJson(QJsonDocument::Compact);
}

VodService::Catalogue VodService::portalCatalogueFromJson(const QByteArray &json)
{
    Catalogue cat;
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    if (o.value(QLatin1String("version")).toInt() != 1) return cat;
    auto cats = [&o](const char *key) {
        QVector<VodParser::Category> out;
        for (const QJsonValue &v : o.value(QLatin1String(key)).toArray())
            out.append({v.toObject().value(QLatin1String("id")).toString(), v.toObject().value(QLatin1String("name")).toString()});
        return out;
    };
    cat.movieCats = cats("movieCats");
    cat.seriesCats = cats("seriesCats");
    for (const QJsonValue &v : o.value(QLatin1String("movies")).toArray()) cat.movies.append(itemFromJson(v.toObject()));
    for (const QJsonValue &v : o.value(QLatin1String("series")).toArray()) cat.series.append(itemFromJson(v.toObject()));
    const QJsonObject info = o.value(QLatin1String("info")).toObject();
    for (auto it = info.begin(); it != info.end(); ++it) cat.portalInfo.insert(it.key(), it.value().toObject().toVariantMap());
    foldAndIndex(cat);
    return cat;
}

void VodService::fetchFromPortal(bool quiet)
{
    PortalClient *portal = PortalClient::instance();
    const QString account = m_portal;
    if (portal->serverOf(account).isEmpty()) {
        setLoading(false);
        if (!quiet) setError(tr("The portal isn't signed in yet. Reload the playlist."));
        return;
    }
    setLoading(true);
    if (!quiet) setStatus(tr("Loading movies and series…"));
    const quint64 gen = m_generation;
    const QUrl base = portal->baseOf(account);

    struct Job { QString section, category; int page; };
    struct State {
        Catalogue cat;
        QVector<Job> queue;
        int running = 0, done = 0, total = 0, failed = 0;
        QSet<QString> seenMovies, seenSeries;
        QSet<QString> seriesCatsUsed;
        QElapsedTimer timer;
        QString firstError;
        int categoriesLeft = 2;
    };
    auto st = std::make_shared<State>();
    st->timer.start();

    auto finish = std::make_shared<std::function<void()>>();
    auto pump = std::make_shared<std::function<void()>>();
    *pump = [=] {
        if (gen != m_generation) return;
        while (st->running < kPortalParallel && !st->queue.isEmpty()) {
            const Job job = st->queue.takeFirst();
            ++st->running;
            const QString catId = job.category.mid(1);   // without the section letter
            portal->request(account, {{QStringLiteral("type"), job.section}, {QStringLiteral("action"), QStringLiteral("get_ordered_list")},
                                      {QStringLiteral("category"), catId}, {QStringLiteral("genre"), catId},
                                      {QStringLiteral("p"), QString::number(job.page)}, {QStringLiteral("sortby"), QStringLiteral("added")}},
                            this, [=](const QByteArray &body, const QString &error) {
                if (gen != m_generation) return;
                --st->running;
                ++st->done;
                if (!error.isEmpty()) {
                    ++st->failed;
                    if (st->firstError.isEmpty()) st->firstError = error;
                } else {
                    const VodParser::PortalPage page = VodParser::parsePortalPage(body, job.section, job.category, account, base);
                    for (const VodItem &it : page.movies)
                        if (!st->seenMovies.contains(it.id)) { st->seenMovies.insert(it.id); st->cat.movies.append(it); }
                    for (const VodItem &it : page.series)
                        if (!st->seenSeries.contains(it.id)) {
                            st->seenSeries.insert(it.id);
                            st->cat.series.append(it);
                            st->seriesCatsUsed.insert(it.categoryId);
                        }
                    for (auto it = page.info.begin(); it != page.info.end(); ++it) st->cat.portalInfo.insert(it.key(), it.value());
                    if (job.page == 1)
                        for (int p = 2; p <= qMin(page.pages, kPortalMaxPagesPerCategory); ++p) {
                            st->queue.append({job.section, job.category, p});
                            ++st->total;
                        }
                }
                if (!quiet && st->total > 0)
                    setStatus(tr("Loading movies and series… %1%").arg(qMin(99, 100 * st->done / st->total)));
                if (st->running == 0 && st->queue.isEmpty()) (*finish)();
                else (*pump)();
            }, 60000);
        }
    };
    *finish = [=] {
        if (gen != m_generation) return;
        Catalogue &cat = st->cat;
        // Series that live in the movie section show under their movie categories.
        for (const auto &c : std::as_const(cat.movieCats))
            if (st->seriesCatsUsed.contains(c.id)) cat.seriesCats.append(c);
        QVector<VodParser::Category> movieCats;
        QSet<QString> movieCatsUsed;
        for (const VodItem &it : std::as_const(cat.movies)) movieCatsUsed.insert(it.categoryId);
        for (const auto &c : std::as_const(cat.movieCats))
            if (movieCatsUsed.contains(c.id)) movieCats.append(c);
        cat.movieCats = movieCats;
        qInfo().noquote() << QStringLiteral("VOD: portal lists: %1 pages in %2 s%3")
                                 .arg(st->done).arg(st->timer.elapsed() / 1000.0, 0, 'f', 1)
                                 .arg(st->failed ? QStringLiteral(" · %1 failed (%2)").arg(st->failed).arg(st->firstError) : QString());
        if (cat.movies.isEmpty() && cat.series.isEmpty()) {
            setLoading(false);
            setStatus(QString());
            if (!quiet) setError(st->firstError.isEmpty() ? tr("This portal has no movies or series.")
                                                          : tr("Couldn't load movies and series: %1").arg(st->firstError));
            return;
        }
        QDir().mkpath(m_cacheRoot + QLatin1Char('/') + m_account);
        QSaveFile f(cachePath(QStringLiteral("portal")));
        if (f.open(QIODevice::WriteOnly)) { f.write(portalCatalogueToJson(cat)); f.commit(); }
        foldAndIndex(cat);
        applyCatalogue(std::move(cat));
    };

    // Categories first (both sections), then page 1 of each.
    for (const QString &section : {QStringLiteral("vod"), QStringLiteral("series")}) {
        portal->request(account, {{QStringLiteral("type"), section}, {QStringLiteral("action"), QStringLiteral("get_categories")}}, this,
                        [=](const QByteArray &body, const QString &error) {
            if (gen != m_generation) return;
            const QString prefix = section == QLatin1String("vod") ? QStringLiteral("v") : QStringLiteral("s");
            const QVector<VodParser::Category> cats = error.isEmpty() ? portalCategories(body, prefix) : QVector<VodParser::Category>();
            if (section == QLatin1String("vod")) st->cat.movieCats = cats;
            else st->cat.seriesCats = cats;
            if (!error.isEmpty() && section == QLatin1String("vod") && st->firstError.isEmpty()) st->firstError = error;
            for (const auto &c : cats) {
                st->queue.append({section, c.id, 1});
                ++st->total;
            }
            if (--st->categoriesLeft > 0) return;
            if (st->queue.isEmpty()) { (*finish)(); return; }
            (*pump)();
        }, 30000);
    }
}

void VodService::portalSeriesDetails(const VodItem &item, std::function<void(const QVariantMap &, const QString &)> done)
{
    const QVariantMap info = m_portalInfo.value(QStringLiteral("series:") + item.id);
    QVariantMap d = info;
    for (const char *k : {"section", "movieId", "cmd", "numbers"}) d.remove(QLatin1String(k));
    const QString account = m_portal;
    // Older portals list the episode numbers on the series itself.
    const QVariantList numbers = info.value(QStringLiteral("numbers")).toList();
    if (!numbers.isEmpty()) {
        d.insert(QStringLiteral("episodes"), VodParser::portalEpisodes(account, item.id, 1, info.value(QStringLiteral("cmd")).toString(), numbers));
        d.insert(QStringLiteral("seasons"), QVariantList{QVariantMap{{QStringLiteral("number"), 1}, {QStringLiteral("name"), tr("Season %1").arg(1)}}});
        done(d, QString());
        return;
    }
    const QString section = info.value(QStringLiteral("section")).toString();
    const QString movieId = info.value(QStringLiteral("movieId")).toString();
    if (section.isEmpty() || movieId.isEmpty()) { done({}, tr("The portal has no episodes listed for this series.")); return; }
    PortalClient *portal = PortalClient::instance();
    const quint64 gen = m_generation;

    struct State { QVariantList seasons, episodes, seasonList; int next = 0; };
    auto st = std::make_shared<State>();
    auto step = std::make_shared<std::function<void()>>();
    *step = [=] {
        if (gen != m_generation) return;
        if (st->next >= st->seasons.size()) {
            if (st->episodes.isEmpty()) { done({}, tr("The portal has no episodes listed for this series.")); return; }
            QVariantMap out = d;
            out.insert(QStringLiteral("episodes"), st->episodes);
            out.insert(QStringLiteral("seasons"), st->seasonList);
            done(out, QString());
            return;
        }
        const QVariantMap season = st->seasons[st->next++].toMap();
        const int number = season.value(QStringLiteral("number")).toInt();
        const QString name = season.value(QStringLiteral("name")).toString();
        const QString cmd = season.value(QStringLiteral("cmd")).toString();
        auto add = [=](const QVariantList &eps) {
            if (eps.isEmpty()) return;
            st->episodes.append(eps);
            st->seasonList.append(QVariantMap{{QStringLiteral("number"), number},
                                              {QStringLiteral("name"), name.isEmpty() ? tr("Season %1").arg(number) : name}});
        };
        const QVariantList numbersOnSeason = season.value(QStringLiteral("numbers")).toList();
        if (!numbersOnSeason.isEmpty()) {
            add(VodParser::portalEpisodes(account, item.id, number, cmd, numbersOnSeason));
            (*step)();
            return;
        }
        // Newer portals: the season lists its episodes.
        portal->request(account, {{QStringLiteral("type"), section}, {QStringLiteral("action"), QStringLiteral("get_ordered_list")},
                                  {QStringLiteral("movie_id"), movieId}, {QStringLiteral("season_id"), season.value(QStringLiteral("id")).toString()},
                                  {QStringLiteral("episode_id"), QStringLiteral("0")}, {QStringLiteral("p"), QStringLiteral("1")}},
                        this, [=](const QByteArray &body, const QString &error) {
            if (gen != m_generation) return;
            if (error.isEmpty()) add(VodParser::portalEpisodes(account, item.id, number, cmd, VodParser::parsePortalSeasonList(body)));
            (*step)();
        });
    };
    portal->request(account, {{QStringLiteral("type"), section}, {QStringLiteral("action"), QStringLiteral("get_ordered_list")},
                              {QStringLiteral("movie_id"), movieId}, {QStringLiteral("season_id"), QStringLiteral("0")},
                              {QStringLiteral("episode_id"), QStringLiteral("0")}, {QStringLiteral("p"), QStringLiteral("1")}},
                    this, [=](const QByteArray &body, const QString &error) {
        if (gen != m_generation) return;
        if (!error.isEmpty()) { done({}, tr("Couldn't load the episodes: %1").arg(error)); return; }
        st->seasons = VodParser::parsePortalSeasonList(body);
        std::stable_sort(st->seasons.begin(), st->seasons.end(), [](const QVariant &a, const QVariant &b) {
            return a.toMap().value(QStringLiteral("number")).toInt() < b.toMap().value(QStringLiteral("number")).toInt();
        });
        (*step)();
    });
}

void VodService::applyCatalogue(Catalogue cat)
{
    m_ownMovieIndex = std::move(cat.movieIndex);
    m_ownSeriesIndex = std::move(cat.seriesIndex);
    m_ownMovies = std::move(cat.movies);
    m_ownSeries = std::move(cat.series);
    m_ownMovieCats = std::move(cat.movieCats);
    m_ownSeriesCats = std::move(cat.seriesCats);
    m_ownMovieFolded = std::move(cat.movieFolded);
    m_ownSeriesFolded = std::move(cat.seriesFolded);
    m_m3uEpisodeMap = std::move(cat.m3uEpisodes);
    m_portalInfo = std::move(cat.portalInfo);
    m_loaded = true;   // before merge(), which waits for this playlist's titles
    m_loading = false;
    StepTimes times(QStringLiteral("VOD: showing a list"));
    const bool listsFinal = merge();   // with the other playlists' titles (or just these)
    times.done("merge");
    if (m_isExtra) {
        // Another playlist's titles are only combined into the main list and
        // looked up from it: no screen list, categories or posters of their own.
        m_seriesDetails.clear();
        m_status.clear();
        m_error.clear();
        qInfo().noquote() << QStringLiteral("VOD: %1 movies and %2 series from another playlist%3")
                                 .arg(m_movies.size()).arg(m_series.size())
                                 .arg(cat.fromCache ? QStringLiteral(" (saved copy)") : QString());
        emit stateChanged();
        return;
    }
    m_seriesDetails.clear();
    m_status.clear();
    m_error.clear();
    qInfo().noquote() << QStringLiteral("VOD: %1 movies in %2 categories, %3 series in %4 categories%5")
                             .arg(m_movies.size()).arg(m_movieCats.size())
                             .arg(m_series.size()).arg(m_seriesCats.size())
                             .arg(cat.fromCache ? QStringLiteral(" (saved copy)") : QString());
    emit stateChanged();
    times.done("screen");
    if (!listsFinal) m_fillAfterMerge = true;
    inTurns({[this] { rebuildCategories(); },
             [this] {
                 bool known = !m_category.startsWith(QLatin1String("c:"));
                 for (const QVariant &c : std::as_const(m_categoryList))
                     if (c.toMap().value(QStringLiteral("id")).toString() == m_category) known = true;
                 if (!known) { m_category = QStringLiteral("all"); emit categoryChanged(); }
                 rebuild();
             },
             [this, listsFinal] {
                 if (!listsFinal) return;
                 fillPosters();
                 markTraktMovies();
             }});
}

// Runs the steps in order. For a big catalogue each gets its own turn of the
// event loop, so the screen and the remote answer in between; the rest are
// dropped if the lists are replaced or let go meanwhile.
void VodService::inTurns(std::vector<std::function<void()>> steps)
{
    if (m_movies.size() + m_series.size() < kBigCatalogue) {
        for (const auto &step : steps) step();
        return;
    }
    nextTurn(std::make_shared<std::vector<std::function<void()>>>(std::move(steps)), 0, m_generation, m_catalogueSerial);
}

void VodService::nextTurn(const std::shared_ptr<std::vector<std::function<void()>>> &steps, size_t at,
                          quint64 generation, quint64 serial)
{
    if (at >= steps->size()) return;
    QTimer::singleShot(10, this, [this, steps, at, generation, serial] {
        if (generation != m_generation || serial != m_catalogueSerial) return;
        {
            StepTimes times(QStringLiteral("VOD: showing a list, step %1").arg(at + 1));
            (*steps)[at]();
            times.done("it");
        }
        nextTurn(steps, at + 1, generation, serial);
    });
}

// ---- categories and the grid ------------------------------------------------------

void VodService::rebuildCategories()
{
    const bool movies = m_section == 0;
    const QVector<VodItem> &items = movies ? m_movies : m_series;
    const QVector<VodParser::Category> &cats = movies ? m_movieCats : m_seriesCats;

    // With an age limit only what may be shown is counted, so a category with
    // nothing to show yet isn't listed.
    // Both lists (search shows both); main.cpp decides whether anyone needs them.
    if (m_prepare && !m_isExtra) {
        m_prepare(0, m_movies, m_catalogueSerial);
        m_prepare(1, m_series, m_catalogueSerial);
    }
    const bool limited = m_limited && m_limited() && m_overAge;
    StepTimes times(QStringLiteral("VOD: the categories"));
    QHash<QString, int> counts;
    const bool sliced = limited && std::exchange(m_sliced, false) && m_shownOf == items.constData()
                        && m_shown.size() == items.size();
    if (!sliced) {
        ++m_agePass;
        m_shown.clear();
        m_shownOf = nullptr;
    }
    if (limited) {
        if (!sliced) {
            m_shown.resize(items.size());
            m_shownOf = items.constData();
        }
        for (qsizetype i = 0; i < items.size(); ++i) {
            if (!sliced) m_shown[i] = !m_overAge(m_section, items[i]);
            if (m_shown[i]) ++counts[items[i].categoryId];
        }
    } else {
        // 100,000 titles counted on all the processor's cores.
        QMutex adding;
        const VodItem *in = items.constData();
        parallelFor(items.size(), [&](qsizetype from, qsizetype to) {
            QHash<QString, int> part;
            const QString *last = nullptr;
            int *n = nullptr;
            for (qsizetype i = from; i < to; ++i) {
                if (!last || in[i].categoryId != *last) {
                    last = &in[i].categoryId;
                    n = &part[*last];
                }
                ++*n;
            }
            const QMutexLocker lock(&adding);
            for (auto it = part.cbegin(); it != part.cend(); ++it) counts[it.key()] += it.value();
        });
    }
    times.done("count");
    // "Checking age ratings" from the start, not only once answers arrive.
    if (checkingAges() != m_wasChecking) {
        m_wasChecking = !m_wasChecking;
        emit stateChanged();
    }
    int total = 0;
    for (auto it = counts.begin(); it != counts.end();) {
        VodItem one;
        one.categoryId = it.key();
        if (barredItem(m_section, one)) { it = counts.erase(it); continue; }
        total += it.value();
        ++it;
    }

    QVariantList list;
    auto add = [&list](const QString &id, const QString &label, int count) {
        list.append(QVariantMap{{QStringLiteral("id"), id}, {QStringLiteral("label"), label},
                                {QStringLiteral("count"), count}});
    };
    int cont = 0;
    for (const VodModel::Row &r : continueRows()) cont += r.kind == (movies ? QLatin1String("movie") : QLatin1String("series"));
    const int favs = int(favoriteRows().size());
    const int onList = int(listRows().size());
    if (onList > 0 || m_category == QLatin1String("mylist")) add(QStringLiteral("mylist"), tr("My List"), onList);
    if (cont > 0 || m_category == QLatin1String("continue")) add(QStringLiteral("continue"), tr("Continue watching"), cont);
    if (favs > 0 || m_category == QLatin1String("favorites")) add(QStringLiteral("favorites"), tr("Favorites"), favs);
    add(QStringLiteral("all"), movies ? tr("All movies") : tr("All series"), total);
    QSet<QString> listed;
    for (const VodParser::Category &c : cats) {
        const int n = counts.value(c.id);
        listed.insert(c.id);
        if (n > 0) add(QStringLiteral("c:") + c.id, c.name, n);
    }
    int other = 0;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it)
        if (!listed.contains(it.key())) other += it.value();
    if (other > 0) {
        // Items whose category the server didn't list.
        add(QStringLiteral("other"), tr("Other"), other);
    }
    if (list != m_categoryList) {
        m_categoryList = list;
        emit categoriesChanged();
    }
}

// One title across playlists and their copies ("EN - Martin" and "Martin"): the
// same name, and years within one of each other when both say.
bool VodService::sameTitle(const Title &a, const Title &b)
{
    return !a.name.isEmpty() && a.name == b.name && (a.year <= 0 || b.year <= 0 || qAbs(a.year - b.year) <= 1);
}

VodService::Title VodService::titleOf(const QVariantMap &progress)
{
    const bool episode = progress.value(QStringLiteral("kind")).toString() == QLatin1String("episode");
    const QString title = progress.value(episode ? QStringLiteral("seriesTitle") : QStringLiteral("title")).toString();
    // Kept: Continue watching is rebuilt as things play, and cleaning a title is slow.
    static QHash<QString, Title> known;
    const QString year = progress.value(QStringLiteral("year")).toString();   // episodes have none
    const QString key = title + QChar(0x1f) + year;
    auto it = known.constFind(key);
    if (it == known.constEnd())
        it = known.insert(key, {matchKey(title), TmdbClient::clean(title, year).year.toInt()});
    return it.value();
}

QVector<VodModel::Row> VodService::continueRows() const
{
    QVector<VodModel::Row> rows;
    QVector<qint64> times;
    QVector<bool> hidden;   // finished: no row, but it still stands for its title's other copies
    const auto &all = m_library->allVodProgress();
    // Movies and series together, on both pages (newest first).
    {
        for (auto it = all.cbegin(); it != all.cend(); ++it) {
            const QVariantMap &p = it.value();
            const bool watched = p.value(QStringLiteral("watched")).toBool();
            // Trakt's marks are dated when they were fetched, not when watched.
            if (p.value(QStringLiteral("kind")).toString() != QLatin1String("movie")
                || (watched && p.value(QStringLiteral("trakt")).toBool()))
                continue;
            VodModel::Row r;
            const QString id = p.value(QStringLiteral("id")).toString();
            if (const VodItem *known = find(QStringLiteral("movie"), id)) r.item = *known;
            else {
                r.item.id = id;
                r.item.title = p.value(QStringLiteral("title")).toString();
                r.item.poster = p.value(QStringLiteral("poster")).toString();
                r.item.year = p.value(QStringLiteral("year")).toString();
            }
            r.kind = QStringLiteral("movie");
            r.progressKey = it.key();
            r.subtitle = minutesLeft(p.value(QStringLiteral("pos")).toDouble(), p.value(QStringLiteral("dur")).toDouble());
            rows.append(r);
            times.append(p.value(QStringLiteral("t")).toLongLong());
            hidden.append(watched);
        }
    }
    {
        // One poster per series, for its most recently watched episode.
        QHash<QString, QString> latest;   // series id -> progress key
        for (auto it = all.cbegin(); it != all.cend(); ++it) {
            const QVariantMap &p = it.value();
            if (p.value(QStringLiteral("kind")).toString() != QLatin1String("episode")) continue;
            const QString sid = p.value(QStringLiteral("seriesId")).toString();
            const QString cur = latest.value(sid);
            if (cur.isEmpty() || all.value(cur).value(QStringLiteral("t")).toLongLong()
                                     < p.value(QStringLiteral("t")).toLongLong())
                latest.insert(sid, it.key());
        }
        for (auto it = latest.cbegin(); it != latest.cend(); ++it) {
            const QVariantMap p = all.value(it.value());
            // Its latest episode finished with nothing queued after it (before
            // the next one could be found from another playlist): kept two
            // weeks as "Next episode"; its page knows which.
            const bool finished = p.value(QStringLiteral("watched")).toBool();
            const bool old = finished && p.value(QStringLiteral("t")).toLongLong() < QDateTime::currentMSecsSinceEpoch() - 14LL * 24 * 3600 * 1000;
            VodModel::Row r;
            if (const VodItem *known = find(QStringLiteral("series"), it.key())) r.item = *known;
            else {
                r.item.id = it.key();
                r.item.title = p.value(QStringLiteral("seriesTitle")).toString();
                r.item.poster = p.value(QStringLiteral("seriesPoster")).toString();
            }
            r.kind = QStringLiteral("series");
            r.progressKey = it.value();
            const QString code = episodeCode(p.value(QStringLiteral("season")).toInt(),
                                             p.value(QStringLiteral("episode")).toInt());
            r.subtitle = finished ? tr("Next episode")
                : p.value(QStringLiteral("upNext")).toBool()
                ? tr("Next: %1").arg(code)
                : code + QStringLiteral(" · ") + minutesLeft(p.value(QStringLiteral("pos")).toDouble(),
                                                             p.value(QStringLiteral("dur")).toDouble());
            rows.append(r);
            times.append(p.value(QStringLiteral("t")).toLongLong());
            hidden.append(old);
        }
    }
    QVector<int> order(rows.size());
    std::iota(order.begin(), order.end(), 0);
    // Newest first; of two copies watched at the same moment, this playlist's own.
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        if (times[a] != times[b]) return times[a] > times[b];
        return !rows[a].item.id.startsWith(QLatin1Char('@')) && rows[b].item.id.startsWith(QLatin1Char('@'));
    });
    QVector<VodModel::Row> sorted;
    sorted.reserve(rows.size());
    QMultiHash<QString, Title> seen;
    for (int i : order) {
        const Title title = titleOf(all.value(rows[i].progressKey));
        const QString slot = rows[i].kind + QLatin1Char(':') + title.name;
        const QList<Title> before = seen.values(slot);
        if (std::any_of(before.cbegin(), before.cend(), [&](const Title &t) { return sameTitle(t, title); })) continue;
        seen.insert(slot, title);
        if (!hidden[i]) sorted.append(rows[i]);
    }
    return sorted;
}

QVector<VodModel::Row> VodService::favoriteRows() const { return savedRows(m_library->vodFavorites(), false); }
QVector<VodModel::Row> VodService::listRows() const { return savedRows(m_library->vodList(), true); }

QVector<VodModel::Row> VodService::savedRows(const QStringList &keys, bool list) const
{
    QVector<VodModel::Row> rows;
    const QString kind = m_section == 0 ? QStringLiteral("movie") : QStringLiteral("series");
    const QString prefix = kind + QLatin1Char(':');
    for (const QString &key : keys) {
        if (!key.startsWith(prefix)) continue;
        const QString id = key.mid(prefix.size());
        VodModel::Row r;
        if (const VodItem *known = find(kind, id)) r.item = *known;
        else {
            // Not in the catalogue (yet): show what was saved with the favorite.
            const QVariantMap meta = list ? m_library->vodListItem(key) : m_library->vodFavorite(key);
            r.item.id = id;
            r.item.title = meta.value(QStringLiteral("title")).toString();
            r.item.poster = meta.value(QStringLiteral("poster")).toString();
            r.item.year = meta.value(QStringLiteral("year")).toString();
        }
        r.kind = kind;
        rows.append(r);
    }
    return rows;
}

void VodService::setWatchedAt(int percent)
{
    percent = percent <= 85 ? 85 : percent <= 90 ? 90 : percent <= 95 ? 95 : 98;
    if (percent == m_watchedAt) return;
    m_watchedAt = percent;
    QSettings().setValue(QStringLiteral("vod/watchedAt"), percent);
    emit watchedAtChanged();
}

void VodService::setSkipMode(int mode)
{
    mode = qBound(0, mode, 2);
    if (mode == m_skipMode) return;
    m_skipMode = mode;
    QSettings().setValue(QStringLiteral("vod/skipMode"), mode);
    emit skipModeChanged();
}

namespace {
QVariantMap skipPart(const QString &kind, double start, double end)
{
    return {{QStringLiteral("kind"), kind}, {QStringLiteral("start"), start}, {QStringLiteral("end"), end}};
}
bool hasSkip(const QVariantList &list, const QString &kind)
{
    return std::any_of(list.begin(), list.end(), [&](const QVariant &v) { return v.toMap().value(QStringLiteral("kind")).toString() == kind; });
}
}

QVariantList VodService::skipsFromChapters(const QVariantList &chapters, double duration)
{
    static const QRegularExpression intro(QStringLiteral("^(intro|opening|title sequence|opening credits|main titles?)\\b"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression recap(QStringLiteral("^(recap|previously)\\b"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression credits(QStringLiteral("^(credits|end credits|closing credits|ending|outro)\\b"), QRegularExpression::CaseInsensitiveOption);
    QVariantList out;
    for (int i = 0; i < chapters.size(); ++i) {
        const QVariantMap c = chapters[i].toMap();
        const QString title = c.value(QStringLiteral("title")).toString().trimmed();
        const double start = c.value(QStringLiteral("time")).toDouble();
        const double end = i + 1 < chapters.size() ? chapters[i + 1].toMap().value(QStringLiteral("time")).toDouble() : duration;
        if (end <= start) continue;
        QString kind;
        if (intro.match(title).hasMatch()) kind = QStringLiteral("intro");
        else if (recap.match(title).hasMatch()) kind = QStringLiteral("recap");
        else if (credits.match(title).hasMatch()) kind = QStringLiteral("credits");
        if (kind.isEmpty() || hasSkip(out, kind)) continue;
        if (kind != QLatin1String("credits") && end - start > 300) continue;   // not an intro that long
        out << skipPart(kind, start, kind == QLatin1String("credits") && i + 1 >= chapters.size() ? 0 : end);
    }
    return out;
}

QVariantList VodService::skipsFromTheIntroDb(const QJsonObject &answer)
{
    QVariantList out;
    const std::pair<const char *, const char *> kinds[] = {{"intro", "intro"}, {"recap", "recap"}, {"credits", "credits"}};
    for (const auto &[key, kind] : kinds) {
        const QJsonObject o = answer.value(QLatin1String(key)).toArray().first().toObject();
        if (!o.contains(QLatin1String("start_ms"))) continue;
        const double start = o.value(QLatin1String("start_ms")).toDouble() / 1000;
        const double end = o.value(QLatin1String("end_ms")).toDouble() / 1000;   // null: to the end
        if (end > 0 && end <= start) continue;
        out << skipPart(QString::fromLatin1(kind), start, end);
    }
    return out;
}

QVariantList VodService::skipsFromIntroDb(const QJsonObject &answer)
{
    QVariantList out;
    const std::pair<const char *, const char *> kinds[] = {{"intro", "intro"}, {"recap", "recap"}, {"outro", "credits"}};
    for (const auto &[key, kind] : kinds) {
        const QJsonObject o = answer.value(QLatin1String(key)).toObject();
        if (!o.contains(QLatin1String("start_ms"))) continue;
        const double start = o.value(QLatin1String("start_ms")).toDouble() / 1000;
        const double end = o.value(QLatin1String("end_ms")).toDouble() / 1000;
        if (end > 0 && end <= start) continue;
        out << skipPart(QString::fromLatin1(kind), start, end);
    }
    return out;
}

QVariantList VodService::mergeSkips(const QVariantList &first, const QVariantList &more)
{
    QVariantList out = first;
    for (const QVariant &v : more)
        if (!hasSkip(out, v.toMap().value(QStringLiteral("kind")).toString())) out << v;
    return out;
}

void VodService::requestSkipTimes(const QVariantMap &descriptor)
{
    const QString key = descriptor.value(QStringLiteral("key")).toString();
    const QString kind = descriptor.value(QStringLiteral("kind")).toString();
    const bool episode = kind == QLatin1String("episode");
    if (key.isEmpty() || (!episode && kind != QLatin1String("movie"))) return;
    if (m_skipTimes.contains(key)) { emit skipTimesFound(key, m_skipTimes.value(key)); return; }
    if (!m_tmdb || !m_tmdb->active()) { qInfo("Skip times: not looked up (no TMDB key)"); return; }   // the services go by TMDB's and IMDb's ids
    const int season = descriptor.value(QStringLiteral("season")).toInt();
    const int number = descriptor.value(QStringLiteral("episode")).toInt();
    if (episode && (season <= 0 || number <= 0)) { qInfo("Skip times: not looked up (no season or episode number)"); return; }
    const QString title = descriptor.value(episode ? QStringLiteral("seriesTitle") : QStringLiteral("title")).toString();
    const QString year = episode ? QString() : descriptor.value(QStringLiteral("year")).toString();
    QPointer<VodService> self(this);
    auto finish = [self, key](const QVariantList &skips) {
        if (!self) return;
        QStringList kinds;
        for (const QVariant &v : skips) kinds << v.toMap().value(QStringLiteral("kind")).toString();
        qInfo().noquote() << "Skip times:" << (kinds.isEmpty() ? QStringLiteral("none found") : kinds.join(QLatin1Char(' ')));
        self->m_skipTimes.insert(key, skips);
        emit self->skipTimesFound(key, skips);
    };
    auto get = [self](const QString &base, QUrlQuery q, std::function<void(const QJsonObject &)> done) {
        QUrl url(base);
        url.setQuery(q);
        QNetworkRequest req(url);
        req.setTransferTimeout(10000);
        QNetworkReply *reply = self->m_net->get(req);
        QObject::connect(reply, &QNetworkReply::finished, self, [reply, done] {
            reply->deleteLater();
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            done(status == 200 ? QJsonDocument::fromJson(reply->readAll()).object() : QJsonObject());
        });
    };
    m_tmdb->lookup(episode ? QStringLiteral("series") : QStringLiteral("movie"), title, year, this,
                   [self, episode, season, number, get, finish](const QVariantMap &found) {
        if (!self) return;
        const int tmdbId = found.value(QStringLiteral("id")).toInt();
        if (tmdbId <= 0) { qInfo("Skip times: no TMDB match"); finish({}); return; }
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("tmdb_id"), QString::number(tmdbId));
        if (episode) {
            q.addQueryItem(QStringLiteral("season"), QString::number(season));
            q.addQueryItem(QStringLiteral("episode"), QString::number(number));
        }
        get(self->m_theIntroDb, q, [self, episode, season, number, tmdbId, get, finish](const QJsonObject &answer) {
            if (!self) return;
            const QVariantList first = skipsFromTheIntroDb(answer);
            if (hasSkip(first, QStringLiteral("intro")) && hasSkip(first, QStringLiteral("credits"))) { finish(first); return; }
            // IntroDB for the rest, by the IMDb id TMDB knows.
            self->m_tmdb->fetch(QStringLiteral("/%1/%2/external_ids").arg(episode ? QStringLiteral("tv") : QStringLiteral("movie")).arg(tmdbId),
                                QUrlQuery(), self, [self, episode, season, number, first, get, finish](const QJsonObject &ids) {
                if (!self) return;
                const QString imdb = ids.value(QLatin1String("imdb_id")).toString();
                if (!imdb.startsWith(QLatin1String("tt"))) { finish(first); return; }
                QUrlQuery q;
                q.addQueryItem(QStringLiteral("imdb_id"), imdb);
                if (episode) {
                    q.addQueryItem(QStringLiteral("season"), QString::number(season));
                    q.addQueryItem(QStringLiteral("episode"), QString::number(number));
                }
                get(self->m_introDb, q, [first, finish](const QJsonObject &answer) {
                    finish(mergeSkips(first, skipsFromIntroDb(answer)));
                });
            });
        });
    });
}

void VodService::setOpenSubtitlesKey(const QString &key)
{
    if (key == m_openSubtitlesKey) return;
    m_openSubtitlesKey = key;
    emit subtitleSearchChanged();
}

namespace {
QNetworkRequest openSubtitlesRequest(const QString &base, const QString &path, const QString &key)
{
    QNetworkRequest req(QUrl(base + path));
    req.setRawHeader("Api-Key", key.toUtf8());
    // OpenSubtitles asks every app to name itself and its version.
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Relay v%1").arg(QCoreApplication::applicationVersion()));
    req.setRawHeader("Accept", "application/json");
    req.setTransferTimeout(15000);
    return req;
}
QString openSubtitlesError(QNetworkReply *reply, const QByteArray &body)
{
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QString message = QJsonDocument::fromJson(body).object().value(QLatin1String("message")).toString();
    if (status == 401 || status == 403) return VodService::tr("OpenSubtitles didn't accept the key. Check it in Settings → Movies & series.");
    if (status == 406 || status == 429) return message.isEmpty() ? VodService::tr("OpenSubtitles' limit for today is reached. Try again tomorrow.") : message;
    if (status == 0) return VodService::tr("Can't reach OpenSubtitles.");
    return message.isEmpty() ? VodService::tr("OpenSubtitles answered with an error (%1).").arg(status) : message;
}
}

void VodService::searchSubtitles(const QVariantMap &descriptor, const QString &languageIn)
{
    const QString key = descriptor.value(QStringLiteral("key")).toString();
    const QString kind = descriptor.value(QStringLiteral("kind")).toString();
    const bool episode = kind == QLatin1String("episode");
    if (m_openSubtitlesKey.isEmpty() || key.isEmpty()) return;
    if (!episode && kind != QLatin1String("movie")) { emit subtitleProblem(tr("Subtitle search is for movies and episodes.")); return; }
    QString language = languageIn.trimmed().toLower();
    if (language.isEmpty() || language == QLatin1String("off")) language = QStringLiteral("en");
    if (language == QLatin1String("pt")) language = QStringLiteral("pt-pt,pt-br");
    const int season = descriptor.value(QStringLiteral("season")).toInt();
    const int number = descriptor.value(QStringLiteral("episode")).toInt();
    const QString title = descriptor.value(episode ? QStringLiteral("seriesTitle") : QStringLiteral("title")).toString();
    const QString year = episode ? QString() : descriptor.value(QStringLiteral("year")).toString();
    QPointer<VodService> self(this);
    auto search = [self, key, episode, season, number, title, year, language](int tmdbId) {
        if (!self) return;
        QUrlQuery q;
        if (episode) {
            if (tmdbId > 0) q.addQueryItem(QStringLiteral("parent_tmdb_id"), QString::number(tmdbId));
            q.addQueryItem(QStringLiteral("season_number"), QString::number(season));
            q.addQueryItem(QStringLiteral("episode_number"), QString::number(number));
        } else if (tmdbId > 0) {
            q.addQueryItem(QStringLiteral("tmdb_id"), QString::number(tmdbId));
        }
        if (tmdbId <= 0) {
            const TmdbClient::Query clean = TmdbClient::clean(title, year);
            q.addQueryItem(QStringLiteral("query"), clean.title);
            if (!episode && !clean.year.isEmpty()) q.addQueryItem(QStringLiteral("year"), clean.year);
        }
        q.addQueryItem(QStringLiteral("languages"), language);
        q.addQueryItem(QStringLiteral("order_by"), QStringLiteral("download_count"));
        QNetworkRequest req = openSubtitlesRequest(self->m_openSubtitles, QStringLiteral("/subtitles"), self->m_openSubtitlesKey);
        QUrl url = req.url();
        url.setQuery(q);
        req.setUrl(url);
        QNetworkReply *reply = self->m_net->get(req);
        QObject::connect(reply, &QNetworkReply::finished, self, [self, reply, key] {
            reply->deleteLater();
            const QByteArray body = reply->readAll();
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status == 401 || status == 403) emit self->openSubtitlesRefused();
            else if (status == 200) emit self->openSubtitlesWorks();
            if (status != 200) {
                emit self->subtitleProblem(openSubtitlesError(reply, body));
                return;
            }
            QVariantList found;
            for (const QJsonValue &v : QJsonDocument::fromJson(body).object().value(QLatin1String("data")).toArray()) {
                const QJsonObject a = v.toObject().value(QLatin1String("attributes")).toObject();
                const QJsonObject file = a.value(QLatin1String("files")).toArray().first().toObject();
                const int id = file.value(QLatin1String("file_id")).toInt();
                if (id <= 0) continue;
                QString name = a.value(QLatin1String("release")).toString();
                if (name.isEmpty()) name = file.value(QLatin1String("file_name")).toString();
                found << QVariantMap{{QStringLiteral("fileId"), id}, {QStringLiteral("name"), name},
                                     {QStringLiteral("lang"), a.value(QLatin1String("language")).toString()},
                                     {QStringLiteral("hearingImpaired"), a.value(QLatin1String("hearing_impaired")).toBool()}};
            }
            emit self->subtitlesFound(key, found);
        });
    };
    if (m_tmdb && m_tmdb->active())
        m_tmdb->lookup(episode ? QStringLiteral("series") : QStringLiteral("movie"), title, year, this,
                       [search](const QVariantMap &found) { search(found.value(QStringLiteral("id")).toInt()); });
    else
        search(0);
}

void VodService::fetchSubtitle(int fileId, const QString &label)
{
    if (m_openSubtitlesKey.isEmpty() || fileId <= 0) return;
    QNetworkRequest req = openSubtitlesRequest(m_openSubtitles, QStringLiteral("/download"), m_openSubtitlesKey);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply *reply = m_net->post(req, QJsonDocument(QJsonObject{{QStringLiteral("file_id"), fileId}}).toJson(QJsonDocument::Compact));
    QPointer<VodService> self(this);
    connect(reply, &QNetworkReply::finished, this, [self, reply, label] {
        reply->deleteLater();
        const QByteArray body = reply->readAll();
        const QString link = QJsonDocument::fromJson(body).object().value(QLatin1String("link")).toString();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401 || status == 403) emit self->openSubtitlesRefused();
        else if (status == 200) emit self->openSubtitlesWorks();
        if (status != 200 || !link.startsWith(QLatin1String("http"))) {
            emit self->subtitleProblem(openSubtitlesError(reply, body));
            return;
        }
        QNetworkRequest get{QUrl(link)};
        get.setTransferTimeout(20000);
        QNetworkReply *file = self->m_net->get(get);
        QObject::connect(file, &QNetworkReply::finished, self, [self, file, label] {
            file->deleteLater();
            const QVariantList cues = file->error() == QNetworkReply::NoError ? parseSubtitles(subtitleText(file->readAll())) : QVariantList();
            if (cues.isEmpty()) emit self->subtitleProblem(tr("That subtitle file didn't load."));
            else emit self->subtitleLoaded(cues, label);
        });
    });
}

QString VodService::subtitleText(const QByteArray &bytes)
{
    QByteArray b = bytes;
    if (b.startsWith("\xEF\xBB\xBF")) b.remove(0, 3);
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString text = utf8.decode(b);
    if (!utf8.hasError()) return text;
    QStringDecoder latin(QStringDecoder::Latin1);   // most older .srt files are Windows-1252
    return latin.decode(b);
}

QVariantList VodService::parseSubtitles(const QString &textIn)
{
    // "00:01:02,345 --> 00:01:04,000" (SRT) or "01:02.345 --> 01:04.000" (WebVTT).
    static const QRegularExpression timing(QStringLiteral("^\\s*(?:(\\d+):)?(\\d{1,2}):(\\d{2})[,.](\\d{1,3})\\s*-->\\s*(?:(\\d+):)?(\\d{1,2}):(\\d{2})[,.](\\d{1,3})"));
    static const QRegularExpression tags(QStringLiteral("<[^>]*>|\\{\\\\[^}]*\\}"));
    auto seconds = [](const QRegularExpressionMatch &m, int at) {
        const QString ms = m.captured(at + 3).leftJustified(3, QLatin1Char('0'));
        return m.captured(at).toInt() * 3600 + m.captured(at + 1).toInt() * 60 + m.captured(at + 2).toInt() + ms.toInt() / 1000.0;
    };
    QString text = textIn;
    text.replace(QLatin1String("\r\n"), QLatin1String("\n")).replace(QLatin1Char('\r'), QLatin1Char('\n'));
    const QStringList lines = text.split(QLatin1Char('\n'));
    QVariantList cues;
    for (int i = 0; i < lines.size(); ++i) {
        const QRegularExpressionMatch m = timing.match(lines[i]);
        if (!m.hasMatch()) continue;
        QStringList body;
        int j = i + 1;
        for (; j < lines.size() && !lines[j].trimmed().isEmpty(); ++j) {
            if (timing.match(lines[j]).hasMatch()) break;
            body << QString(lines[j]).remove(tags).trimmed();
        }
        const double start = seconds(m, 1), end = seconds(m, 5);
        const QString words = body.join(QLatin1Char('\n')).trimmed();
        if (end > start && !words.isEmpty())
            cues << QVariantMap{{QStringLiteral("start"), start}, {QStringLiteral("end"), end}, {QStringLiteral("text"), words}};
        i = j - 1;
    }
    std::sort(cues.begin(), cues.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value(QStringLiteral("start")).toDouble() < b.toMap().value(QStringLiteral("start")).toDouble();
    });
    return cues;
}

QVariantList VodService::readSubtitleFile(const QUrl &url) const
{
    QFile f(url.isLocalFile() ? url.toLocalFile() : url.toString());
    if (f.size() > 8 * 1024 * 1024 || !f.open(QIODevice::ReadOnly)) return {};
    return parseSubtitles(subtitleText(f.readAll()));
}

QVariantList VodService::allCategories(int section) const
{
    QVariantList out;
    for (const VodParser::Category &c : section == 0 ? m_movieCats : m_seriesCats)
        out.append(QVariantMap{{QStringLiteral("id"), c.id}, {QStringLiteral("label"), c.name}});
    return out;
}

void VodService::refresh()
{
    rebuildCategories();
    // A category that has nothing to show for this watcher isn't there.
    if (m_loaded && m_category.startsWith(QLatin1String("c:"))) {
        bool listed = false;
        for (const QVariant &c : std::as_const(m_categoryList))
            if (c.toMap().value(QStringLiteral("id")).toString() == m_category) listed = true;
        if (!listed) {
            m_category = QStringLiteral("all");
            m_updating = false;   // another list: made again
            emit categoryChanged();
        }
    }
    rebuild();
}

void VodService::refreshAges()
{
    const QVector<VodItem> &items = m_section == 0 ? m_movies : m_series;
    if (items.size() < kBigCatalogue || !m_limited || !m_limited() || !m_overAge) {
        applyAges();
        return;
    }
    m_shown.clear();
    m_shownOf = nullptr;
    m_shown.resize(items.size());
    ageSlice(0, ++m_agePass, m_catalogueSerial, m_section);
}

void VodService::ageSlice(qsizetype from, quint64 pass, quint64 serial, int section)
{
    // Another list, page or profile since: it was counted afresh.
    if (pass != m_agePass || serial != m_catalogueSerial || section != m_section || !m_overAge) return;
    const QVector<VodItem> &items = section == 0 ? m_movies : m_series;
    constexpr qsizetype kSlice = 4000;   // about a frame or two of a TV's time
    const qsizetype to = qMin(items.size(), from + kSlice);
    for (qsizetype i = from; i < to; ++i) m_shown[i] = !m_overAge(section, items[i]);
    if (to < items.size()) {
        QTimer::singleShot(8, this, [this, to, pass, serial, section] { ageSlice(to, pass, serial, section); });
        return;
    }
    m_shownOf = items.constData();
    m_sliced = true;
    applyAges();
}

void VodService::applyAges()
{
    m_updating = true;
    refresh();
    m_updating = false;
    m_sliced = false;
    emit stateChanged();   // checkingAges
}

void VodService::showRows(QVector<VodModel::Row> rows)
{
    if (m_updating) m_items->update(std::move(rows));
    else m_items->setRows(std::move(rows));
}

void VodService::setGridShown(bool shown)
{
    if (shown == m_gridShown) return;
    m_gridShown = shown;
    emit gridShownChanged();
    if (shown && m_gridStale) rebuild();
}

void VodService::rebuild()
{
    const bool movies = m_section == 0;
    const QString kind = movies ? QStringLiteral("movie") : QStringLiteral("series");
    const QStringList tokens = tokensOf(m_filter);
    QVector<VodModel::Row> rows;

    // A big list nobody can see isn't built until it's shown: on a TV it held
    // the home page up for half a second.
    if (!m_gridShown && m_movies.size() + m_series.size() >= kBigCatalogue) {
        m_gridStale = true;
        m_items->setRows({});
        return;
    }
    m_gridStale = false;
    if (m_opened && m_gridShown && m_category.startsWith(QLatin1String("c:"))) m_opened(m_section, m_category.mid(2));

    if (m_category == QLatin1String("continue") || m_category == QLatin1String("favorites") || m_category == QLatin1String("mylist")) {
        const QVector<VodModel::Row> all = m_category == QLatin1String("continue") ? continueRows() : m_category == QLatin1String("mylist") ? listRows() : favoriteRows();
        for (const VodModel::Row &r : all)
            if ((tokens.isEmpty() || matches(fold(r.item.title), tokens)) && !blockedItem(m_section, r.item)
                && r.kind == (movies ? QLatin1String("movie") : QLatin1String("series")))   // this page's kind
                rows.append(r);
        showRows(std::move(rows));
        return;
    }

    // Searching: movies and series together, every category, this page's kind first.
    if (!tokens.isEmpty()) {
        StepTimes times(QStringLiteral("VOD: search"));
        QVector<int> hits[2];
        for (int pass = 0; pass < 2; ++pass) {
            const int section = pass == 0 ? m_section : 1 - m_section;
            const QVector<VodItem> &all = section == 0 ? m_movies : m_series;
            const QStringList &fold = section == 0 ? m_movieFolded : m_seriesFolded;
            // Compared on all the processor's cores: 100,000 titles per letter typed.
            const qsizetype n = qMin(all.size(), fold.size());
            QByteArray found(n, 0);
            char *is = found.data();
            parallelFor(n, [is, &fold, &tokens](qsizetype from, qsizetype to) {
                for (qsizetype i = from; i < to; ++i) is[i] = matches(fold.at(i), tokens);
            });
            QVector<int> &hit = hits[pass];
            auto blocked = perCategory([this, section](const VodItem &it) { return blockedItem(section, it); }, m_limited && m_limited());
            for (int i = 0; i < n; ++i)
                if (is[i] && !blocked(all[i])) hit.append(i);
            times.done(pass == 0 ? "match" : "match other");
            switch (m_sort) {
            case 1: std::stable_sort(hit.begin(), hit.end(), [&](int a, int b) { return all[a].added > all[b].added; }); break;
            case 2: std::stable_sort(hit.begin(), hit.end(), [&](int a, int b) { return fold[a] < fold[b]; }); break;
            case 3: std::stable_sort(hit.begin(), hit.end(), [&](int a, int b) { return all[a].rating > all[b].rating; }); break;
            case 4: std::stable_sort(hit.begin(), hit.end(), [&](int a, int b) { return all[a].year > all[b].year; }); break;
            default: break;
            }
            times.done("sort");
        }
        // Made once at their full length: growing it copied every row again.
        rows.resize(hits[0].size() + hits[1].size());
        VodModel::Row *out = rows.data();
        for (int pass = 0; pass < 2; ++pass) {
            const int section = pass == 0 ? m_section : 1 - m_section;
            const VodItem *in = (section == 0 ? m_movies : m_series).constData();
            const QString k = section == 0 ? QStringLiteral("movie") : QStringLiteral("series");
            const int *at = hits[pass].constData();
            parallelFor(hits[pass].size(), [=, &k](qsizetype from, qsizetype to) {
                for (qsizetype i = from; i < to; ++i) out[i] = VodModel::Row{in[at[i]], k, QString(), QString()};
            });
            out += hits[pass].size();
        }
        times.done("rows");
        showRows(std::move(rows));
        times.done("model");
        return;
    }

    const QVector<VodItem> &items = movies ? m_movies : m_series;
    const QStringList &folded = movies ? m_movieFolded : m_seriesFolded;
    QSet<QString> listed;
    if (m_category == QLatin1String("other"))
        for (const VodParser::Category &c : movies ? m_movieCats : m_seriesCats) listed.insert(c.id);
    const QString cat = m_category.startsWith(QLatin1String("c:")) ? m_category.mid(2) : QString();

    StepTimes times(QStringLiteral("VOD: the grid"));
    auto ask = perCategory([this](const VodItem &it) { return blockedItem(m_section, it); }, m_limited && m_limited());
    // On a ratings refresh the ages were just asked, when the categories were counted.
    const bool counted = m_updating && m_shownOf == items.constData() && m_shown.size() == items.size();
    auto blocked = [&](const VodItem &it) {
        if (!counted) return ask(it);
        if (!m_shown.at(&it - items.constData())) return true;
        return barredItem(m_section, it) || (m_catBlocked && !it.categoryId.isEmpty() && m_catBlocked(m_section, it.categoryId));
    };
    QVector<int> idx;
    idx.reserve(items.size());
    for (int i = 0; i < items.size(); ++i) {
        const VodItem &it = items[i];
        if (!cat.isEmpty() && it.categoryId != cat) continue;
        if (blocked(it)) continue;   // locked category
        if (m_category == QLatin1String("other") && listed.contains(it.categoryId)) continue;
        if (!tokens.isEmpty() && !matches(folded[i], tokens)) continue;
        idx.append(i);
    }
    times.done("filter");
    switch (m_sort) {
    case 1: std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) { return items[a].added > items[b].added; }); break;
    case 2: std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) { return folded[a] < folded[b]; }); break;
    case 3: std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) { return items[a].rating > items[b].rating; }); break;
    case 4: std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) { return items[a].year > items[b].year; }); break;
    default: break;
    }
    times.done("sort");
    // 100,000 rows, built on all the processor's cores.
    rows.resize(idx.size());
    VodModel::Row *out = rows.data();
    const VodItem *in = items.constData();
    const int *at = idx.constData();
    parallelFor(idx.size(), [=, &kind](qsizetype from, qsizetype to) {
        for (qsizetype i = from; i < to; ++i) out[i] = VodModel::Row{in[at[i]], kind, QString(), QString()};
    });
    times.done("rows");
    showRows(std::move(rows));
    times.done("model");
}

QVariantMap VodService::shelfItem(const VodModel::Row &r) const
{
    QVariantMap m = itemMap(r.item, r.kind);
    m.insert(QStringLiteral("badge"), badgeOf(r.kind, r.item));
    m.insert(QStringLiteral("subtitle"), r.subtitle);
    m.insert(QStringLiteral("progressKey"), r.progressKey);
    const QString key = r.progressKey.isEmpty() && r.kind == QLatin1String("movie")
        ? QStringLiteral("movie:") + r.item.id : r.progressKey;
    const QVariantMap p = m_library && !key.isEmpty() ? m_library->vodProgress(key) : QVariantMap();
    const double dur = p.value(QStringLiteral("dur")).toDouble();
    // A series in Continue watching waiting on its next episode (queued, or
    // its latest finished): "Start next episode", not a watched mark.
    const bool upNext = r.kind == QLatin1String("series") && !r.progressKey.isEmpty()
        && (p.value(QStringLiteral("upNext")).toBool() || p.value(QStringLiteral("watched")).toBool());
    const bool watched = !upNext && p.value(QStringLiteral("watched")).toBool();
    m.insert(QStringLiteral("upNext"), upNext);
    m.insert(QStringLiteral("watched"), watched);
    // The next episode hasn't started: an empty bar (not the finished one's full bar).
    m.insert(QStringLiteral("progress"), upNext ? 0.0
             : watched || dur <= 0 ? -1.0 : qBound(0.0, p.value(QStringLiteral("pos")).toDouble() / dur, 1.0));
    return m;
}

QVariantList VodService::shelves(int perRow) const
{
    const bool movies = m_section == 0;
    const QString kind = movies ? QStringLiteral("movie") : QStringLiteral("series");
    const QVector<VodItem> &items = movies ? m_movies : m_series;
    const QVector<VodParser::Category> &cats = movies ? m_movieCats : m_seriesCats;
    perRow = qBound(4, perRow, 60);
    QVariantList out;
    auto shelf = [&](const QString &id, const QString &label, int count, const QVariantList &list) {
        if (!list.isEmpty())
            out.append(QVariantMap{{QStringLiteral("id"), id}, {QStringLiteral("label"), label},
                                   {QStringLiteral("count"), count}, {QStringLiteral("items"), list}});
    };
    auto fromRows = [&](const QVector<VodModel::Row> &rows) {
        QVariantList list;
        for (const VodModel::Row &r : rows) {
            if (blockedItem(r.kind == QLatin1String("movie") ? 0 : 1, r.item)) continue;   // Continue watching has both
            list.append(shelfItem(r));
            if (list.size() >= perRow) break;
        }
        return list;
    };
    // Continue watching: this page's kind only (For you has both).
    QVector<VodModel::Row> cont;
    for (const VodModel::Row &r : continueRows()) if (r.kind == kind) cont.append(r);
    const QVector<VodModel::Row> favs = favoriteRows();
    const QVector<VodModel::Row> mine = listRows();
    shelf(QStringLiteral("continue"), tr("Continue watching"), int(cont.size()), fromRows(cont));
    shelf(QStringLiteral("mylist"), tr("My List"), int(mine.size()), fromRows(mine));
    // For you: rows named after what was liked, each title with its reason.
    if (m_picks) {
        const QHash<QString, int> &index = movies ? m_movieIndex : m_seriesIndex;
        int n = 0;
        for (const PickRow &row : m_picks(m_section)) {
            QVariantList list;
            for (const auto &pick : row.picks) {
                const int i = index.value(pick.first, -1);
                if (i < 0 || i >= items.size() || blockedItem(m_section, items[i])) continue;
                QVariantMap m = shelfItem(VodModel::Row{items[i], kind, QString(), QString()});
                if (m.value(QStringLiteral("watched")).toBool()) continue;
                m.insert(QStringLiteral("subtitle"), pick.second);
                list.append(m);
                if (list.size() >= perRow) break;
            }
            if (list.size() >= 3)
                out.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("fy:%1").arg(n++)}, {QStringLiteral("label"), row.label},
                                       {QStringLiteral("count"), int(list.size())}, {QStringLiteral("items"), list},
                                       {QStringLiteral("forYou"), true}});
        }
    }
    // Top lists and services: what TMDB names as top or trending, that the catalogue has.
    if (m_top) {
        const QHash<QString, int> &index = movies ? m_movieIndex : m_seriesIndex;
        for (const TopShelf &top : m_top(m_section)) {
            QVariantList list;
            for (const QString &id : top.ids) {
                const int i = index.value(id, -1);
                if (i < 0 || i >= items.size() || blockedItem(m_section, items[i])) continue;
                list.append(shelfItem(VodModel::Row{items[i], kind, QString(), QString()}));
                if (list.size() >= perRow) break;
            }
            if (list.size() >= 3)
                out.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("top:%1").arg(top.id)}, {QStringLiteral("label"), top.label},
                                       {QStringLiteral("count"), int(list.size())}, {QStringLiteral("items"), list},
                                       {QStringLiteral("forYou"), true},   // a fixed row: no See all
                                       {QStringLiteral("credit"), top.credit ? tr("via JustWatch") : QString()}});
        }
    }
    shelf(QStringLiteral("favorites"), tr("Favorites"), int(favs.size()), fromRows(favs));

    const bool limited = m_limited && m_limited();
    // With a limit the ages were asked when the categories were counted.
    const bool counted = limited && m_shownOf == items.constData() && m_shown.size() == items.size();
    auto ask = perCategory([this](const VodItem &it) { return blockedItem(m_section, it); }, limited);
    auto blocked = [&](const VodItem &it) {
        if (!counted) return ask(it);
        if (!m_shown.at(&it - items.constData())) return true;
        return barredItem(m_section, it) || (m_catBlocked && !it.categoryId.isEmpty() && m_catBlocked(m_section, it.categoryId));
    };
    auto topBy = [&](auto better, auto keep) {
        QVector<int> idx;
        for (int i = 0; i < items.size(); ++i) if (keep(items[i]) && !blocked(items[i])) idx.append(i);
        const int n = qMin<int>(perRow, int(idx.size()));
        std::partial_sort(idx.begin(), idx.begin() + n, idx.end(), [&](int a, int b) { return better(items[a], items[b]); });
        QVector<VodModel::Row> rows;
        for (int i = 0; i < n; ++i) rows.append(VodModel::Row{items[idx[i]], kind, QString(), QString()});
        return rows;
    };
    // Recently added (when the server says when), and top rated.
    shelf(QStringLiteral("recent"), tr("Recently added"), int(items.size()),
          fromRows(topBy([](const VodItem &a, const VodItem &b) { return a.added > b.added; },
                         [](const VodItem &it) { return it.added > 0; })));
    shelf(QStringLiteral("top"), tr("Top rated"), int(items.size()),
          fromRows(topBy([](const VodItem &a, const VodItem &b) { return a.rating > b.rating; },
                         [](const VodItem &it) { return it.rating > 0; })));

    // Then each of the provider's categories, in its order.
    QHash<QString, QVector<VodModel::Row>> byCat;
    QHash<QString, int> counts;
    for (const VodItem &it : items) {
        if (limited && blocked(it)) continue;   // counted only if it's shown
        ++counts[it.categoryId];
        QVector<VodModel::Row> &rows = byCat[it.categoryId];
        if (rows.size() < perRow && (limited || !blocked(it))) rows.append(VodModel::Row{it, kind, QString(), QString()});
    }
    for (const VodParser::Category &c : cats)
        if (counts.value(c.id) > 0) shelf(QStringLiteral("c:") + c.id, c.name, counts.value(c.id), fromRows(byCat.value(c.id)));
    return out;
}

QVariantList VodService::forYouShelves(int perRow) const
{
    perRow = qBound(4, perRow, 60);
    StepTimes times(QStringLiteral("VOD: the For you rows"));
    QVariantList out;
    // Continue watching has both kinds already.
    QVariantList cont;
    for (const VodModel::Row &r : continueRows()) {
        if (blockedItem(r.kind == QLatin1String("movie") ? 0 : 1, r.item)) continue;
        cont.append(shelfItem(r));
        if (cont.size() >= perRow) break;
    }
    if (!cont.isEmpty())
        out.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("continue")}, {QStringLiteral("label"), tr("Continue watching")},
                               {QStringLiteral("count"), int(cont.size())}, {QStringLiteral("items"), cont}});

    times.done("continue");
    // For you's rows: a movie row and a series row of the same name become one,
    // the two taking turns; series-only rows go before the last (Off your usual path).
    auto picksOf = [&](int section, const PickRow &row) {
        const bool movies = section == 0;
        const QHash<QString, int> &index = movies ? m_movieIndex : m_seriesIndex;
        const QVector<VodItem> &items = movies ? m_movies : m_series;
        const QString kind = movies ? QStringLiteral("movie") : QStringLiteral("series");
        QVariantList list;
        for (const auto &pick : row.picks) {
            const int i = index.value(pick.first, -1);
            if (i < 0 || i >= items.size() || blockedItem(section, items[i])) continue;
            QVariantMap m = shelfItem(VodModel::Row{items[i], kind, QString(), QString()});
            if (m.value(QStringLiteral("watched")).toBool()) continue;
            m.insert(QStringLiteral("subtitle"), pick.second);
            list.append(m);
            if (list.size() >= perRow) break;
        }
        return list;
    };
    QStringList order;
    QHash<QString, QVariantList> parts[2];
    if (m_picks) {
        for (int section = 0; section < 2; ++section) {
            const QVector<PickRow> rows = m_picks(section);
            const bool lastIsShared = !order.isEmpty() && !rows.isEmpty() && rows.last().label == order.last();
            for (const PickRow &row : rows) {
                parts[section].insert(row.label, picksOf(section, row));
                if (order.contains(row.label)) continue;
                if (section == 1 && lastIsShared) order.insert(order.size() - 1, row.label);
                else order.append(row.label);
            }
        }
    }
    int n = 0;
    for (const QString &label : order) {
        const QVariantList a = parts[0].value(label), b = parts[1].value(label);
        QVariantList list;
        for (int i = 0; list.size() < perRow && (i < a.size() || i < b.size()); ++i) {
            if (i < a.size()) list.append(a[i]);
            if (i < b.size() && list.size() < perRow) list.append(b[i]);
        }
        if (list.size() >= 3)
            out.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("fy:%1").arg(n++)}, {QStringLiteral("label"), label},
                                   {QStringLiteral("count"), int(list.size())}, {QStringLiteral("items"), list},
                                   {QStringLiteral("forYou"), true}});
    }

    times.done("picks");
    // Kinds of things the provider files apart: the best rated not yet watched.
    struct Kind { const char *id; QString label; QRegularExpression names; };
    const Kind kinds[] = {
        {"docs", tr("Documentaries"), QRegularExpression(QStringLiteral("documentar|docu|\\bdoc\\b"), QRegularExpression::CaseInsensitiveOption)},
        {"specials", tr("Stand-up and specials"),
         QRegularExpression(QStringLiteral("stand.?up|special|comedy show|concert"), QRegularExpression::CaseInsensitiveOption)},
    };
    for (const Kind &k : kinds) {
        // Where they are, not copies: there can be thousands, for 30 cards.
        // Looked for on all the processor's cores.
        QVector<std::pair<const VodItem *, int>> found;
        for (int section = 0; section < 2; ++section) {
            QSet<QString> catIds;
            for (const VodParser::Category &c : section == 0 ? m_movieCats : m_seriesCats) {
                if (!k.names.match(c.name).hasMatch()) continue;
                VodItem one;
                one.categoryId = c.id;
                // Ages are each title's own: asked below.
                if (!barredItem(section, one) && !(m_catBlocked && m_catBlocked(section, c.id)))
                    catIds.insert(c.id);   // asked here: not for other threads
            }
            if (catIds.isEmpty()) continue;
            const QVector<VodItem> &items = section == 0 ? m_movies : m_series;
            const VodItem *in = items.constData();
            QMutex adding;
            QVector<std::pair<const VodItem *, int>> here;
            parallelFor(items.size(), [&](qsizetype from, qsizetype to) {
                QVector<std::pair<const VodItem *, int>> part;
                const QString *last = nullptr;
                bool wanted = false;
                for (qsizetype i = from; i < to; ++i) {
                    if (!last || in[i].categoryId != *last) {
                        last = &in[i].categoryId;
                        wanted = catIds.contains(*last);
                    }
                    if (wanted) part.append({in + i, section});
                }
                const QMutexLocker lock(&adding);
                here += part;
            });
            // Back in the list's own order.
            std::sort(here.begin(), here.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
            found += here;
        }
        std::stable_sort(found.begin(), found.end(), [](const auto &a, const auto &b) { return a.first->rating > b.first->rating; });
        QVariantList list;
        for (const auto &[item, section] : std::as_const(found)) {
            if (m_limited && m_limited() && blockedItem(section, *item)) continue;
            QVariantMap m = shelfItem(VodModel::Row{*item, section == 0 ? QStringLiteral("movie") : QStringLiteral("series"),
                                                    QString(), QString()});
            if (m.value(QStringLiteral("watched")).toBool()) continue;
            list.append(m);
            if (list.size() >= perRow) break;
        }
        if (list.size() >= 3)
            out.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("fy:") + QLatin1String(k.id)}, {QStringLiteral("label"), k.label},
                                   {QStringLiteral("count"), int(list.size())}, {QStringLiteral("items"), list},
                                   {QStringLiteral("forYou"), true}});
    }
    times.done("kinds");
    return out;
}

// Words in For you's row names that say little about what's on.
static const QSet<QString> kVague{
    QStringLiteral("with"), QStringLiteral("from"), QStringLiteral("that"), QStringLiteral("their"), QStringLiteral("about"),
    QStringLiteral("like"), QStringLiteral("edge"), QStringLiteral("edges"), QStringLiteral("sharp"), QStringLiteral("found"),
    QStringLiteral("family"), QStringLiteral("close-knit"), QStringLiteral("crew"), QStringLiteral("hearts"), QStringLiteral("worlds"),
    QStringLiteral("world"), QStringLiteral("journeys"), QStringLiteral("bonds"), QStringLiteral("team"), QStringLiteral("super-team"),
    QStringLiteral("small"), QStringLiteral("towns"), QStringLiteral("slow-burn"), QStringLiteral("stories"), QStringLiteral("tales"),
    QStringLiteral("cozy"), QStringLiteral("feel-good"), QStringLiteral("powers"), QStringLiteral("quests"), QStringLiteral("sagas"),
    QStringLiteral("ancient"), QStringLiteral("epic"), QStringLiteral("dark"), QStringLiteral("light"), QStringLiteral("good"),
    QStringLiteral("more"), QStringLiteral("most"), QStringLiteral("people"), QStringLiteral("lives"), QStringLiteral("life"),
};

QStringList VodService::forYouThreads() const
{
    QStringList out;
    if (!m_picks) return out;
    for (int section = 0; section < 2; ++section)
        for (const PickRow &row : m_picks(section))
            if (row.isThread) {
                // Short names (Martial arts, Anime) as they are; long ones (the AI's
                // "Sagas of gods and warriors") by their words, as guides rarely say more.
                const QString name = row.label.section(QLatin1String(", "), 0, 0);
                const QStringList parts = name.split(QRegularExpression(QStringLiteral("[^\\w'-]+")), Qt::SkipEmptyParts);
                QStringList words;
                if (parts.size() <= 2) words << name;
                else for (QString w : parts) {
                    w = w.toLower();
                    if (w.size() < 4 || kVague.contains(w)) continue;
                    if (w.endsWith(QLatin1String("ies"))) w = w.chopped(3) + QLatin1Char('y');   // comedies: comedy
                    else if (w.endsWith(QLatin1String("oes"))) w.chop(2);                          // heroes: hero
                    else if (w.endsWith(QLatin1Char('s')) && !w.endsWith(QLatin1String("ss"))) w.chop(1);
                    words << w;
                }
                for (const QString &w : std::as_const(words)) if (!out.contains(w, Qt::CaseInsensitive)) out << w;
            }
    return out;
}

QString VodService::picture(const QString &url, int width)
{
    return TmdbClient::imageAtWidth(url, width);
}

QVariantMap VodService::rowAt(int row) const
{
    const VodModel::Row *r = m_items->row(row);
    if (!r) return {};
    QVariantMap m = itemMap(r->item, r->kind);
    m.insert(QStringLiteral("subtitle"), r->subtitle);
    m.insert(QStringLiteral("progressKey"), r->progressKey);
    return m;
}

const VodItem *VodService::find(const QString &kind, const QString &id) const
{
    if (kind == QLatin1String("movie")) {
        const int i = m_movieIndex.value(id, -1);
        return i >= 0 ? &m_movies[i] : nullptr;
    }
    const int i = m_seriesIndex.value(id, -1);
    return i >= 0 ? &m_series[i] : nullptr;
}

QVariantList VodService::search(const QString &text, int limit) const
{
    QVariantList out;
    const QStringList tokens = tokensOf(text);
    if (tokens.isEmpty() || !loaded()) return out;
    for (int pass = 0; pass < 2; ++pass) {
        const QVector<VodItem> &items = pass == 0 ? m_movies : m_series;
        const QStringList &folded = pass == 0 ? m_movieFolded : m_seriesFolded;
        const QString kind = pass == 0 ? QStringLiteral("movie") : QStringLiteral("series");
        int n = 0;
        for (int i = 0; i < items.size() && n < limit; ++i) {
            if (!matches(folded[i], tokens) || blockedItem(pass, items[i])) continue;
            out.append(itemMap(items[i], kind));
            ++n;
        }
    }
    return out;
}

QVariantList VodService::searchAny(const QVariantMap &filter, int limit) const
{
    QVariantList out;
    QStringList words;
    for (const QString &w : filter.value(QStringLiteral("words")).toStringList()) {
        const QString f = fold(w).trimmed();
        if (f.size() >= 2 && !words.contains(f)) words << f;
    }
    const QStringList kinds = filter.value(QStringLiteral("kinds")).toStringList();
    if (words.isEmpty() || !loaded()) return out;
    for (int pass = 0; pass < 2; ++pass) {
        const QString kind = pass == 0 ? QStringLiteral("movie") : QStringLiteral("series");
        if (!kinds.isEmpty() && !kinds.contains(kind)) continue;
        const QVector<VodItem> &items = pass == 0 ? m_movies : m_series;
        const QStringList &folded = pass == 0 ? m_movieFolded : m_seriesFolded;
        QHash<QString, QString> cats;
        for (const VodParser::Category &c : pass == 0 ? m_movieCats : m_seriesCats) cats.insert(c.id, fold(c.name));
        struct Hit { int i; int score; double rating; };
        QVector<Hit> hits;
        for (int i = 0; i < items.size() && i < folded.size(); ++i) {
            const QString cat = cats.value(items[i].categoryId);
            int score = 0;
            for (const QString &w : words) {
                if (folded[i].contains(w)) score += 3;
                else if (cat.contains(w)) score += 1;
            }
            if (score > 0 && !blockedItem(pass, items[i])) hits.append({i, score, items[i].rating});
        }
        std::stable_sort(hits.begin(), hits.end(), [](const Hit &a, const Hit &b) {
            return a.score != b.score ? a.score > b.score : a.rating > b.rating;
        });
        for (int n = 0; n < hits.size() && n < limit; ++n) out.append(itemMap(items[hits[n].i], kind));
    }
    return out;
}

// ---- details ------------------------------------------------------------------------

QVariantMap VodService::decorate(QVariantMap d, const QString &kind, const VodItem &item) const
{
    d.insert(QStringLiteral("kind"), kind);
    d.insert(QStringLiteral("id"), item.id);
    const QString key = kind + QLatin1Char(':') + item.id;
    d.insert(QStringLiteral("key"), key);
    d.insert(QStringLiteral("favorite"), m_library->isVodFavorite(key));
    d.insert(QStringLiteral("onList"), m_library->isOnVodList(key));
    if (d.value(QStringLiteral("title")).toString().isEmpty()) d.insert(QStringLiteral("title"), item.title);
    if (d.value(QStringLiteral("poster")).toString().isEmpty()) d.insert(QStringLiteral("poster"), item.poster);
    if (d.value(QStringLiteral("year")).toString().isEmpty()) d.insert(QStringLiteral("year"), item.year);

    if (kind == QLatin1String("movie")) {
        const QVariantMap p = m_library->vodProgress(key);
        d.insert(QStringLiteral("pos"), p.value(QStringLiteral("pos")).toDouble());
        d.insert(QStringLiteral("dur"), p.value(QStringLiteral("dur")).toDouble());
        d.insert(QStringLiteral("watched"), p.value(QStringLiteral("watched")).toBool());
        return d;
    }

    // Episodes watched on Trakt (shown as watched; Relay's own progress wins).
    const QSet<QString> onTrakt = m_traktEpisodes.value(matchKey(d.value(QStringLiteral("title")).toString()));
    QVariantList episodes = d.value(QStringLiteral("episodes")).toList();
    int latest = -1, traktLast = -1;
    qint64 latestT = -1;
    for (int i = 0; i < episodes.size(); ++i) {
        QVariantMap e = episodes[i].toMap();
        const QString ekey = QStringLiteral("episode:") + e.value(QStringLiteral("id")).toString();
        QVariantMap p = m_library->vodProgress(ekey);
        const QVariantMap shared = m_library->vodProgress(QStringLiteral("episode:~%1:%2:%3").arg(item.id)
                                                              .arg(e.value(QStringLiteral("season")).toInt()).arg(e.value(QStringLiteral("episode")).toInt()));
        if (!shared.isEmpty() && shared.value(QStringLiteral("t")).toLongLong() > p.value(QStringLiteral("t")).toLongLong()) p = shared;
        e.insert(QStringLiteral("key"), ekey);
        e.insert(QStringLiteral("pos"), p.value(QStringLiteral("pos")).toDouble());
        e.insert(QStringLiteral("dur"), p.value(QStringLiteral("dur")).toDouble());
        const bool traktWatched = p.isEmpty()
            && onTrakt.contains(QStringLiteral("%1:%2").arg(e.value(QStringLiteral("season")).toInt()).arg(e.value(QStringLiteral("episode")).toInt()));
        e.insert(QStringLiteral("watched"), p.value(QStringLiteral("watched")).toBool() || traktWatched);
        if (traktWatched && latest < 0) traktLast = i;
        if (!p.isEmpty() && p.value(QStringLiteral("t")).toLongLong() > latestT) {
            latestT = p.value(QStringLiteral("t")).toLongLong();
            latest = i;
        }
        episodes[i] = e;
    }
    int resume = 0;
    if (latest < 0 && traktLast >= 0) resume = qMin(traktLast + 1, int(episodes.size()) - 1);   // after the last one watched on Trakt
    if (latest >= 0) {
        resume = latest;
        if (episodes[latest].toMap().value(QStringLiteral("watched")).toBool() && latest + 1 < episodes.size())
            resume = latest + 1;
    }
    d.insert(QStringLiteral("episodes"), episodes);
    d.insert(QStringLiteral("resumeIndex"), episodes.isEmpty() ? -1 : resume);
    d.insert(QStringLiteral("started"), latest >= 0);
    return d;
}

void VodService::requestDetails(const QString &kind, const QString &id)
{
    // A title only another playlist has: that playlist's details.
    if (id.startsWith(QLatin1Char('@'))) {
        const QString pid = id.mid(1).section(QLatin1Char(':'), 0, 0), theirs = id.mid(1).section(QLatin1Char(':'), 1);
        for (int i = 0; i < m_extras.size(); ++i) {
            if (m_extras[i].playlistId != pid) continue;
            m_extraPages.insert(QString::number(i) + QLatin1Char('|') + kind + QLatin1Char(':') + theirs);
            m_extras[i].svc->requestDetails(kind, theirs);
            return;
        }
        QMetaObject::invokeMethod(this, [this, kind, id] {
            emit detailsFailed(kind, id, tr("That playlist's movies and series aren't loaded"));
        }, Qt::QueuedConnection);
        return;
    }
    VodItem item;
    if (const VodItem *known = find(kind, id)) item = *known;
    else {
        // e.g. opened from Continue watching before the catalogue loaded
        item.id = id;
        if (id.startsWith(QLatin1String("u:"))) item.url = id.mid(2);   // playlist entries are keyed by address
        const QVariantMap fav = m_library->vodFavorite(kind + QLatin1Char(':') + id);
        item.title = fav.value(QStringLiteral("title")).toString();
        item.poster = fav.value(QStringLiteral("poster")).toString();
        for (const QVariantMap &p : m_library->allVodProgress()) {
            if (kind == QLatin1String("movie") && p.value(QStringLiteral("id")).toString() == id) {
                item.title = p.value(QStringLiteral("title")).toString();
                item.poster = p.value(QStringLiteral("poster")).toString();
                if (p.contains(QStringLiteral("url"))) item.url = p.value(QStringLiteral("url")).toString();   // older saves
                break;
            }
            if (kind == QLatin1String("series") && p.value(QStringLiteral("seriesId")).toString() == id) {
                item.title = p.value(QStringLiteral("seriesTitle")).toString();
                item.poster = p.value(QStringLiteral("seriesPoster")).toString();
                break;
            }
        }
    }

    // Seen in the last half hour: the provider's and TMDB's part again, with
    // progress, favorite and watched marks as they are now.
    const auto recent = m_recentDetails.constFind(kind + QLatin1Char(':') + id);
    if (recent != m_recentDetails.constEnd() && QDateTime::currentSecsSinceEpoch() - recent->first < 30 * 60) {
        const QVariantMap d = decorate(recent->second, kind, item);
        QMetaObject::invokeMethod(this, [this, d] { emit detailsReady(d); }, Qt::QueuedConnection);
        return;
    }

    auto deliver = [this](const QVariantMap &d) { publish(d); };

    if (m_mode == Mode::Portal) {
        if (kind == QLatin1String("movie")) {
            QVariantMap d = m_portalInfo.value(QStringLiteral("movie:") + id);
            for (const char *k : {"section", "movieId", "cmd", "numbers"}) d.remove(QLatin1String(k));
            d.insert(QStringLiteral("url"), item.url);
            deliver(decorate(d, kind, item));
            return;
        }
        if (m_seriesDetails.contains(id)) { deliver(decorate(m_seriesDetails.value(id), kind, item)); return; }
        portalSeriesDetails(item, [this, item, kind, id](const QVariantMap &d, const QString &error) {
            if (!error.isEmpty()) { emit detailsFailed(kind, id, error); return; }
            m_seriesDetails.insert(id, d);
            publish(decorate(d, kind, item));
        });
        return;
    }
    const bool m3u = m_mode == Mode::M3u || id.startsWith(QLatin1String("u:")) || id.startsWith(QLatin1String("g:"));
    if (kind == QLatin1String("movie")) {
        if (m3u || m_mode != Mode::Xtream) {
            deliver(decorate(QVariantMap{{QStringLiteral("url"), item.url}}, kind, item));
            return;
        }
        const quint64 gen = m_generation;
        QNetworkReply *reply = get(QStringLiteral("get_vod_info"), QStringLiteral("vod_id=") + id);
        connect(reply, &QNetworkReply::finished, this, [this, reply, gen, item, kind] {
            reply->deleteLater();
            if (gen != m_generation) return;
            QVariantMap d;
            if (reply->error() == QNetworkReply::NoError)
                d = VodParser::parseMovieInfo(reply->readAll(), m_creds, item);
            else {
                // Details are a nicety; the movie still plays without them.
                qInfo().noquote() << "VOD: movie details unavailable:" << reply->errorString();
                d.insert(QStringLiteral("url"), item.url.isEmpty()
                                                    ? VodParser::movieUrl(m_creds, item.id, item.ext) : item.url);
            }
            publish(decorate(d, kind, item));
        });
        return;
    }

    if (m_seriesDetails.contains(id)) { deliver(decorate(m_seriesDetails.value(id), kind, item)); return; }
    if (m3u || m_mode != Mode::Xtream) {
        QVariantList episodes = m_m3uEpisodeMap.value(id);
        std::stable_sort(episodes.begin(), episodes.end(), [](const QVariant &a, const QVariant &b) {
            const QVariantMap x = a.toMap(), y = b.toMap();
            const int sx = x.value(QStringLiteral("season")).toInt(), sy = y.value(QStringLiteral("season")).toInt();
            return sx != sy ? sx < sy : x.value(QStringLiteral("episode")).toInt() < y.value(QStringLiteral("episode")).toInt();
        });
        QVariantList seasons;
        int last = -1;
        for (const QVariant &e : std::as_const(episodes)) {
            const int s = e.toMap().value(QStringLiteral("season")).toInt();
            if (s == last) continue;
            last = s;
            seasons.append(QVariantMap{{QStringLiteral("number"), s}, {QStringLiteral("name"), tr("Season %1").arg(s)}});
        }
        QVariantMap d{{QStringLiteral("episodes"), episodes}, {QStringLiteral("seasons"), seasons}};
        m_seriesDetails.insert(id, d);
        deliver(decorate(d, kind, item));
        return;
    }
    const quint64 gen = m_generation;
    QNetworkReply *reply = get(QStringLiteral("get_series_info"), QStringLiteral("series_id=") + id);
    connect(reply, &QNetworkReply::finished, this, [this, reply, gen, item, kind, id] {
        reply->deleteLater();
        if (gen != m_generation) return;
        if (reply->error() != QNetworkReply::NoError) {
            emit detailsFailed(kind, id, tr("Couldn't load the episodes: %1").arg(reply->errorString()));
            return;
        }
        // Hundreds of episodes are read away from the screen.
        QtConcurrent::run([body = reply->readAll(), creds = m_creds, item] { return VodParser::parseSeriesInfo(body, creds, item); })
            .then(this, [this, gen, item, kind, id](const QVariantMap &d) {
                if (gen != m_generation) return;
                if (d.value(QStringLiteral("episodes")).toList().isEmpty()) {
                    emit detailsFailed(kind, id, tr("The server has no episodes listed for this series."));
                    return;
                }
                m_seriesDetails.insert(id, d);
                publish(decorate(d, kind, item));
            });
    });
}

// ---- playback and progress ------------------------------------------------------------

double VodService::lengthFromText(const QString &text)
{
    static const QRegularExpression re(QStringLiteral(R"(^\s*(?:(\d+)\s*h)?\s*(?:(\d+)\s*min)?\s*$)"));
    const QRegularExpressionMatch m = re.match(text);
    if (!m.hasMatch()) return 0;
    return m.captured(1).toInt() * 3600.0 + m.captured(2).toInt() * 60.0;
}

// "length": the catalogue's running time, for when the player's own is
// wrong (the TV's said 8.8 s for a 90-minute MKV).
QVariantMap VodService::playback(const QVariantMap &details, int episodeIndex, bool fromStart) const
{
    const QString kind = details.value(QStringLiteral("kind")).toString();
    auto startAt = [fromStart](const QVariantMap &m) {
        if (fromStart || m.value(QStringLiteral("watched")).toBool()) return 0.0;
        return qMax(0.0, m.value(QStringLiteral("pos")).toDouble() - 5);   // a few seconds of context
    };
    if (kind == QLatin1String("movie")) {
        const QString year = details.value(QStringLiteral("year")).toString();
        return {
            {QStringLiteral("kind"), QStringLiteral("movie")},
            {QStringLiteral("id"), details.value(QStringLiteral("id"))},
            {QStringLiteral("key"), details.value(QStringLiteral("key"))},
            {QStringLiteral("url"), details.value(QStringLiteral("url"))},
            {QStringLiteral("title"), details.value(QStringLiteral("title"))},
            {QStringLiteral("subtitle"), year},
            {QStringLiteral("year"), year},
            {QStringLiteral("poster"), details.value(QStringLiteral("poster"))},
            {QStringLiteral("plot"), details.value(QStringLiteral("plot"))},
            {QStringLiteral("start"), startAt(details)},
            {QStringLiteral("length"), lengthFromText(details.value(QStringLiteral("duration")).toString())},
        };
    }
    const QVariantList episodes = details.value(QStringLiteral("episodes")).toList();
    if (episodeIndex < 0) episodeIndex = details.value(QStringLiteral("resumeIndex")).toInt();
    if (episodeIndex < 0 || episodeIndex >= episodes.size()) return {};
    const QVariantMap e = episodes[episodeIndex].toMap();
    const int season = e.value(QStringLiteral("season")).toInt();
    const int number = e.value(QStringLiteral("episode")).toInt();
    const QString title = e.value(QStringLiteral("title")).toString();
    QString subtitle = episodeCode(season, number);
    if (!title.isEmpty() && !title.contains(QStringLiteral("E%1").arg(number, 2, 10, QLatin1Char('0'))))
        subtitle += QStringLiteral(" · ") + title;
    const QString poster = e.value(QStringLiteral("poster")).toString();
    return {
        {QStringLiteral("kind"), QStringLiteral("episode")},
        {QStringLiteral("id"), e.value(QStringLiteral("id"))},
        {QStringLiteral("key"), QStringLiteral("episode:") + e.value(QStringLiteral("id")).toString()},
        {QStringLiteral("url"), e.value(QStringLiteral("url"))},
        {QStringLiteral("title"), details.value(QStringLiteral("title"))},
        {QStringLiteral("subtitle"), subtitle},
        {QStringLiteral("poster"), poster.isEmpty() ? details.value(QStringLiteral("poster")) : poster},
        {QStringLiteral("seriesId"), details.value(QStringLiteral("id"))},
        {QStringLiteral("seriesTitle"), details.value(QStringLiteral("title"))},
        {QStringLiteral("seriesPoster"), details.value(QStringLiteral("poster"))},
        {QStringLiteral("season"), season},
        {QStringLiteral("episode"), number},
        {QStringLiteral("episodeIndex"), episodeIndex},
        {QStringLiteral("length"), lengthFromText(e.value(QStringLiteral("duration")).toString())},
        {QStringLiteral("start"), startAt(e)},
    };
}

QVariantMap VodService::nextEpisode(const QVariantMap &descriptor) const
{
    if (descriptor.value(QStringLiteral("kind")).toString() != QLatin1String("episode")) return {};
    const QString sid = descriptor.value(QStringLiteral("seriesId")).toString();
    if (!m_seriesDetails.contains(sid)) return {};
    VodItem item;
    if (const VodItem *known = find(QStringLiteral("series"), sid)) item = *known;
    else {
        item.id = sid;
        item.title = descriptor.value(QStringLiteral("seriesTitle")).toString();
        item.poster = descriptor.value(QStringLiteral("seriesPoster")).toString();
    }
    return episodeAfter(decorate(m_seriesDetails.value(sid), QStringLiteral("series"), item), descriptor);
}

QVariantMap VodService::episodeAfter(const QVariantMap &details, const QVariantMap &descriptor) const
{
    const QVariantList episodes = details.value(QStringLiteral("episodes")).toList();
    const QString id = descriptor.value(QStringLiteral("id")).toString();
    const int season = descriptor.value(QStringLiteral("season")).toInt();
    const int number = descriptor.value(QStringLiteral("episode")).toInt();
    int at = -1;
    for (int i = 0; i < episodes.size() && at < 0; ++i)
        if (!id.isEmpty() && episodes[i].toMap().value(QStringLiteral("id")).toString() == id) at = i;
    for (int i = 0; i < episodes.size() && at < 0; ++i) {
        const QVariantMap e = episodes[i].toMap();
        if (number > 0 && e.value(QStringLiteral("season")).toInt() == season && e.value(QStringLiteral("episode")).toInt() == number) at = i;
    }
    if (at < 0 || at + 1 >= episodes.size()) return {};
    return playback(details, at + 1, true);
}

void VodService::requestNextEpisode(const QVariantMap &descriptor)
{
    findNextEpisode(descriptor, [this](const QVariantMap &next) { emit nextEpisodeFound(next); });
}

void VodService::findNextEpisode(const QVariantMap &descriptor, std::function<void(const QVariantMap &)> done)
{
    const QVariantMap known = nextEpisode(descriptor);
    if (!known.value(QStringLiteral("url")).toString().isEmpty()) {
        QMetaObject::invokeMethod(this, [known, done] { done(known); }, Qt::QueuedConnection);
        return;
    }
    const QString sid = descriptor.value(QStringLiteral("seriesId")).toString();
    if (descriptor.value(QStringLiteral("kind")).toString() != QLatin1String("episode") || sid.isEmpty()) {
        QMetaObject::invokeMethod(this, [done] { done({}); }, Qt::QueuedConnection);
        return;
    }
    // The series' episodes, as its page loads them (from whichever playlist has it).
    auto conns = std::make_shared<QList<QMetaObject::Connection>>();
    auto finish = [conns, done](const QVariantMap &next) {
        if (conns->isEmpty()) return;   // answered already
        for (const auto &c : std::as_const(*conns)) QObject::disconnect(c);
        conns->clear();
        done(next);
    };
    conns->append(connect(this, &VodService::detailsReady, this, [this, sid, descriptor, finish](const QVariantMap &d) {
        if (d.value(QStringLiteral("kind")).toString() == QLatin1String("series") && d.value(QStringLiteral("id")).toString() == sid)
            finish(episodeAfter(d, descriptor));
    }));
    conns->append(connect(this, &VodService::detailsFailed, this, [sid, finish](const QString &kind, const QString &id, const QString &) {
        if (kind == QLatin1String("series") && id == sid) finish({});
    }));
    QTimer::singleShot(20000, this, [finish] { finish({}); });   // no answer: as if it were the last
    qInfo().noquote() << "VOD: loading the series' episodes to find the next one";
    requestDetails(QStringLiteral("series"), sid);
}

void VodService::saveProgress(const QVariantMap &descriptor, double position, double duration)
{
    const QString key = descriptor.value(QStringLiteral("key")).toString();
    if (key.isEmpty() || position < 0 || Profiles::privateNow()) return;   // a private session keeps nothing
    const bool watched = duration > 0 && position / duration >= m_watchedAt / 100.0;
    if (position < 15 && !watched) return;   // just a peek
    emit progressSaved(descriptor, position, duration, watched);

    QVariantMap entry;
    // No "url": stream addresses contain the login.
    for (const char *k : {"kind", "id", "title", "poster", "year", "subtitle", "seriesId",
                          "seriesTitle", "seriesPoster", "season", "episode"}) {
        const QVariant v = descriptor.value(QLatin1String(k));
        if (v.isValid() && !v.toString().isEmpty()) entry.insert(QLatin1String(k), v);
    }
    entry.insert(QStringLiteral("pos"), qRound(position));
    entry.insert(QStringLiteral("dur"), qRound(duration));
    entry.insert(QStringLiteral("t"), QDateTime::currentMSecsSinceEpoch());
    entry.insert(QStringLiteral("watched"), watched);
    m_library->setVodProgress(key, entry);

    // Finished an episode: queue the next one in Continue watching (found as
    // playing it does: from whichever playlist has the series).
    if (watched && descriptor.value(QStringLiteral("kind")).toString() == QLatin1String("episode"))
        findNextEpisode(descriptor, [this](const QVariantMap &next) {
        const QString nextKey = next.value(QStringLiteral("key")).toString();
        if (!nextKey.isEmpty() && m_library->vodProgress(nextKey).isEmpty()) {
            QVariantMap n;
            for (const char *k : {"kind", "id", "title", "poster", "subtitle", "seriesId",
                                  "seriesTitle", "seriesPoster", "season", "episode"})
                if (next.contains(QLatin1String(k))) n.insert(QLatin1String(k), next.value(QLatin1String(k)));
            n.insert(QStringLiteral("pos"), 0);
            n.insert(QStringLiteral("dur"), 0);
            n.insert(QStringLiteral("t"), QDateTime::currentMSecsSinceEpoch() + 1);
            n.insert(QStringLiteral("watched"), false);
            n.insert(QStringLiteral("upNext"), true);
            m_library->setVodProgress(nextKey, n);
            rebuildCategories();
            if (m_category == QLatin1String("continue")) rebuild();
            emit continueChanged();
        }
    });

    m_items->refreshMarks();
    rebuildCategories();
    if (m_category == QLatin1String("continue")) rebuild();
}

void VodService::forgetProgress(const QString &key)
{
    // A series' key forgets every episode of it; and the title's other copies go
    // too, or one of them would take its place in Continue watching.
    const bool series = key.startsWith(QLatin1String("series:"));
    const bool movie = key.startsWith(QLatin1String("movie:"));
    const auto &all = m_library->allVodProgress();
    QStringList keys{key};
    QVector<Title> titles;
    for (auto it = all.cbegin(); it != all.cend(); ++it)
        if (series ? it.value().value(QStringLiteral("seriesId")).toString() == key.mid(7) : movie && it.key() == key)
            titles << titleOf(it.value());
    const QString kind = series ? QStringLiteral("episode") : QStringLiteral("movie");
    for (auto it = all.cbegin(); it != all.cend(); ++it) {
        if (it.value().value(QStringLiteral("kind")).toString() != kind) continue;
        const Title other = titleOf(it.value());
        if ((series && it.value().value(QStringLiteral("seriesId")).toString() == key.mid(7))
            || std::any_of(titles.cbegin(), titles.cend(), [&](const Title &t) { return sameTitle(t, other); }))
            keys << it.key();
    }
    for (const QString &k : std::as_const(keys)) m_library->removeVodProgress(k);
    m_items->refreshMarks();
    rebuildCategories();
    if (m_category == QLatin1String("continue")) rebuild();
}

void VodService::setWatched(const QVariantMap &descriptor, bool watched)
{
    const QString key = descriptor.value(QStringLiteral("key")).toString();
    if (key.isEmpty() || (watched && Profiles::privateNow())) return;
    emit watchedByHand(descriptor, watched);
    if (!watched) { forgetProgress(key); return; }
    saveProgress(descriptor, 1, 1);   // 100 %
}

bool VodService::toggleFavorite(const QString &kind, const QString &id)
{
    const QString key = kind + QLatin1Char(':') + id;
    const bool fav = !m_library->isVodFavorite(key);
    QVariantMap meta;
    if (const VodItem *it = find(kind, id)) meta = itemMap(*it, kind);
    m_library->setVodFavorite(key, fav, meta);
    m_items->refreshMarks();
    rebuildCategories();
    if (m_category == QLatin1String("favorites")) rebuild();
    return fav;
}

QString VodService::badgeOf(const QString &kind, const VodItem &item) const
{
    if (kind == QLatin1String("series") && m_newEpisodes.contains(item.id)) return tr("New episode");
    return qualityOf(item.title) == 4 ? QStringLiteral("4K") : QString();
}

void VodService::setNewEpisodes(const QSet<QString> &seriesIds)
{
    if (seriesIds == m_newEpisodes) return;
    m_newEpisodes = seriesIds;
    m_items->refreshMarks();
    emit continueChanged();   // the shelves are made again
}

QVariantList VodService::watchedSeries(int limit) const
{
    struct S { QVariantMap m; qint64 t; };
    QHash<QString, S> seen;
    const auto &all = m_library->allVodProgress();
    for (auto it = all.cbegin(); it != all.cend(); ++it) {
        const QVariantMap &p = it.value();
        const QString id = p.value(QStringLiteral("seriesId")).toString();
        if (id.isEmpty()) continue;
        const qint64 t = p.value(QStringLiteral("t")).toLongLong();
        if (seen.contains(id) && seen[id].t >= t) continue;
        const VodItem *known = find(QStringLiteral("series"), id);
        QVariantMap m{{QStringLiteral("id"), id},
                      {QStringLiteral("title"), known ? known->title : p.value(QStringLiteral("seriesTitle")).toString()},
                      {QStringLiteral("year"), known ? known->year : QString()},
                      {QStringLiteral("poster"), known ? known->poster : p.value(QStringLiteral("seriesPoster")).toString()}};
        seen.insert(id, {m, t});
    }
    for (const QString &key : m_library->vodList()) {   // series on My List count too
        if (!key.startsWith(QLatin1String("series:"))) continue;
        const QString id = key.mid(7);
        if (seen.contains(id)) continue;
        const VodItem *known = find(QStringLiteral("series"), id);
        const QVariantMap meta = m_library->vodListItem(key);
        seen.insert(id, {QVariantMap{{QStringLiteral("id"), id},
                                     {QStringLiteral("title"), known ? known->title : meta.value(QStringLiteral("title")).toString()},
                                     {QStringLiteral("year"), known ? known->year : meta.value(QStringLiteral("year")).toString()},
                                     {QStringLiteral("poster"), known ? known->poster : meta.value(QStringLiteral("poster")).toString()}}, 1});
    }
    QList<S> list = seen.values();
    std::sort(list.begin(), list.end(), [](const S &a, const S &b) { return a.t > b.t; });
    QVariantList out;
    for (const S &s : std::as_const(list)) {
        if (s.m.value(QStringLiteral("title")).toString().isEmpty()) continue;
        out.append(s.m);
        if (out.size() >= limit) break;
    }
    return out;
}

QVariantMap VodService::surprise() const
{
    const bool movies = m_section == 0;
    const QString kind = movies ? QStringLiteral("movie") : QStringLiteral("series");
    const QVector<VodItem> &items = movies ? m_movies : m_series;
    if (items.isEmpty()) return {};
    // Well rated ones first (better than 6.5 of 10), then anything.
    for (const double least : {6.5, 0.0}) {
        for (int tries = 0; tries < 60; ++tries) {
            const VodItem &it = items[QRandomGenerator::global()->bounded(int(items.size()))];
            if (it.rating < least || it.poster.isEmpty()) continue;
            if (m_library->vodProgress(kind + QLatin1Char(':') + it.id).value(QStringLiteral("watched")).toBool()) continue;
            if (blockedItem(m_section, it)) continue;
            return itemMap(it, kind);
        }
    }
    return {};
}

bool VodService::toggleMyList(const QString &kind, const QString &id)
{
    const bool on = !m_library->isOnVodList(kind + QLatin1Char(':') + id);
    setOnMyList(kind, id, on, true);
    return on;
}

void VodService::setOnMyList(const QString &kind, const QString &id, bool on, bool tell)
{
    const QString key = kind + QLatin1Char(':') + id;
    QVariantMap meta;
    if (const VodItem *it = find(kind, id)) meta = itemMap(*it, kind);
    else meta = m_library->vodListItem(key);
    m_library->setOnVodList(key, on, meta);
    if (tell)
        emit myListChanged(QVariantMap{{QStringLiteral("kind"), kind}, {QStringLiteral("title"), meta.value(QStringLiteral("title"))},
                                       {QStringLiteral("year"), meta.value(QStringLiteral("year"))}}, on);
    m_items->refreshMarks();
    rebuildCategories();
    if (m_category == QLatin1String("mylist")) rebuild();
}

void VodService::applyTraktWatchlist(const QVariantList &entries)
{
    // Which of the catalogue's titles are on Trakt's watchlist (by name and year, as watched ones are).
    QSet<QString> onTrakt;
    for (const QVariant &v : entries) {
        const QVariantMap e = v.toMap();
        const QString kind = e.value(QStringLiteral("kind")).toString();
        const QVector<VodItem> &items = kind == QLatin1String("movie") ? m_movies : m_series;
        const QString name = matchKey(e.value(QStringLiteral("title")).toString());
        const int year = e.value(QStringLiteral("year")).toInt();
        if (name.isEmpty()) continue;
        for (const VodItem &it : items) {
            if (matchKey(it.title) != name) continue;
            const int have = TmdbClient::clean(it.title, it.year).year.toInt();
            if (year > 0 && have > 0 && qAbs(year - have) > 1) continue;
            onTrakt.insert(kind + QLatin1Char(':') + it.id);
            break;
        }
    }
    const QSet<QString> before = m_library->vodListSynced();
    QSet<QString> synced = onTrakt;
    for (const QString &key : onTrakt) {
        if (m_library->isOnVodList(key)) continue;
        const int at = key.indexOf(QLatin1Char(':'));
        if (before.contains(key)) {   // taken off here since: Trakt follows
            if (const VodItem *it = find(key.left(at), key.mid(at + 1)))
                emit myListChanged(QVariantMap{{QStringLiteral("kind"), key.left(at)}, {QStringLiteral("title"), it->title},
                                               {QStringLiteral("year"), it->year}}, false);
            synced.remove(key);
        } else {                       // new on Trakt
            setOnMyList(key.left(at), key.mid(at + 1), true, false);
        }
    }
    const QStringList mine = m_library->vodList();
    for (const QString &key : mine) {
        if (onTrakt.contains(key)) continue;
        const int at = key.indexOf(QLatin1Char(':'));
        if (before.contains(key)) {   // taken off on Trakt since
            setOnMyList(key.left(at), key.mid(at + 1), false, false);
        } else {                       // new here: goes up
            const QVariantMap meta = m_library->vodListItem(key);
            emit myListChanged(QVariantMap{{QStringLiteral("kind"), key.left(at)}, {QStringLiteral("title"), meta.value(QStringLiteral("title"))},
                                           {QStringLiteral("year"), meta.value(QStringLiteral("year"))}}, true);
            synced.insert(key);
        }
    }
    m_library->setVodListSynced(synced);
}

// ---- Several playlists as one catalogue ------------------------------------------------

QString VodService::languageOf(const QString &text)
{
    static const QHash<QString, QString> codes{
        {"EN", "en"}, {"ENG", "en"}, {"DE", "de"}, {"GER", "de"}, {"DEU", "de"}, {"FR", "fr"}, {"FRA", "fr"}, {"FRE", "fr"},
        {"ES", "es"}, {"SPA", "es"}, {"ESP", "es"}, {"IT", "it"}, {"ITA", "it"}, {"PT", "pt"}, {"POR", "pt"}, {"NL", "nl"},
        {"NLD", "nl"}, {"DUT", "nl"}, {"PL", "pl"}, {"POL", "pl"}, {"TR", "tr"}, {"TUR", "tr"}, {"AR", "ar"}, {"ARA", "ar"},
        {"RU", "ru"}, {"RUS", "ru"}, {"SV", "sv"}, {"SWE", "sv"}, {"DA", "da"}, {"DAN", "da"}, {"NO", "no"}, {"NOR", "no"},
        {"FI", "fi"}, {"FIN", "fi"}, {"EL", "el"}, {"GRE", "el"}, {"HI", "hi"}, {"JA", "ja"}, {"JPN", "ja"}, {"KO", "ko"},
        {"KOR", "ko"}, {"ZH", "zh"}, {"CHI", "zh"}, {"CS", "cs"}, {"CZE", "cs"}, {"HU", "hu"}, {"HUN", "hu"}, {"RO", "ro"},
        {"RON", "ro"}, {"UA", "uk"}, {"UKR", "uk"}};
    // "DE - Title", "DE | Title", "[DE] Title", "(DE) Title".
    static const QRegularExpression tag(QStringLiteral("^\\s*(?:[\\[(]([A-Za-z]{2,3})[\\])]|([A-Za-z]{2,3})\\s*(?:[-|:]|$))"));
    const QRegularExpressionMatch m = tag.match(text);
    if (m.hasMatch()) {
        const QString c = codes.value((m.captured(1).isEmpty() ? m.captured(2) : m.captured(1)).toUpper());
        if (!c.isEmpty()) return c;
    }
    static const QVector<QPair<QRegularExpression, QString>> words = [] {
        const QList<QPair<QString, QString>> list{
            {"ENGLISH", "en"}, {"GERMAN|DEUTSCH", "de"}, {"FRENCH|FRAN[CÇ]AIS", "fr"}, {"SPANISH|ESPA[NÑ]OL|CASTELLANO", "es"},
            {"ITALIAN|ITALIANO", "it"}, {"PORTUGUESE|PORTUGU[EÊ]S", "pt"}, {"DUTCH|NEDERLANDS", "nl"}, {"POLISH|POLSKI", "pl"},
            {"TURKISH|T[UÜ]RK[CÇ]E", "tr"}, {"ARABIC", "ar"}, {"RUSSIAN", "ru"}, {"SWEDISH|SVENSKA", "sv"}, {"HINDI", "hi"}};
        QVector<QPair<QRegularExpression, QString>> out;
        for (const auto &p : list)
            out.append({QRegularExpression(QStringLiteral("(?<![A-Z])(%1)(?![A-Z])").arg(p.first), QRegularExpression::CaseInsensitiveOption), p.second});
        return out;
    }();
    for (const auto &p : words)
        if (p.first.match(text).hasMatch()) return p.second;
    return {};
}

int VodService::sourceInLanguage(const QString &kind, const QString &id, const QString &code, int except) const
{
    const QString k = kind == QLatin1String("episode") ? QStringLiteral("series") : kind;
    const QVector<SourceRef> refs = m_sourcesOf.value(k + QLatin1Char(':') + id);
    int best = -1, bestQuality = -1;
    for (int i = 0; i < refs.size(); ++i) {
        if (i == except || refs[i].lang != code.left(2).toLower()) continue;
        if (m_busy && m_busy(playlistOf(refs[i]))) continue;
        const int q = refs[i].quality > 0 ? refs[i].quality : 2;
        if (q > bestQuality) { best = i; bestQuality = q; }
    }
    return best;
}

int VodService::qualityOf(const QString &title)
{
    static const QRegularExpression uhd(QStringLiteral("(?<![A-Z0-9])(4K|UHD|2160P?)(?![A-Z0-9])"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression fhd(QStringLiteral("(?<![A-Z0-9])(FHD|FULL ?HD|1080P?)(?![A-Z0-9])"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression hd(QStringLiteral("(?<![A-Z0-9])(HD|720P?)(?![A-Z0-9])"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression sd(QStringLiteral("(?<![A-Z0-9])(SD|480P?|576P?)(?![A-Z0-9])"), QRegularExpression::CaseInsensitiveOption);
    if (uhd.match(title).hasMatch()) return 4;
    if (fhd.match(title).hasMatch()) return 3;
    if (hd.match(title).hasMatch()) return 2;
    if (sd.match(title).hasMatch()) return 1;
    return 0;
}

void VodService::setCombine(bool on)
{
    if (on == m_combine) return;
    m_combine = on;
    QSettings().setValue(QStringLiteral("vod/combine"), on);
    emit combineChanged();
    if (on) for (const Extra &e : std::as_const(m_extras)) if (m_loaded || m_loading) e.svc->ensureLoaded();
    m_mergeTimer->stop();
    merge();
    emit stateChanged();
    rebuildCategories();
    rebuild();
}

void VodService::addExtraSource(const QString &playlistId, const QString &name, const PlaylistResult &result, bool always)
{
    if (m_isExtra || playlistId.isEmpty() || playlistId == m_ownId) return;
    for (const Extra &e : std::as_const(m_extras)) {
        if (e.playlistId != playlistId) continue;
        if (!always) return;
        removeExtraSource(playlistId);   // your own media, loaded again
        break;
    }
    auto *svc = new VodService(m_library, m_cacheRoot, this);
    svc->m_isExtra = true;
    svc->m_tmdb->onlyWhenAsked();   // another copy of the poster cache is rarely used
    svc->m_trailerFinder = m_trailerFinder;
    svc->setSource(result);
    if (!svc->available()) { svc->deleteLater(); m_mergeTimer->start(); return; }
    m_extras.append(Extra{playlistId, name, svc, always});
    connect(svc, &VodService::stateChanged, this, [this, svc] {
        const int i = extraIndex(svc);
        if (i >= 0 && svc->loaded() && extraShown(m_extras[i])) m_mergeTimer->start();
    });
    connect(svc, &VodService::detailsReady, this, [this, svc](const QVariantMap &d) {
        const int i = extraIndex(svc);
        if (i >= 0) extraDetails(i, d);
    });
    connect(svc, &VodService::detailsFailed, this, [this, svc](const QString &kind, const QString &id, const QString &message) {
        const int index = extraIndex(svc);
        if (index < 0) return;
        const QString key = QString::number(index) + QLatin1Char('|') + kind + QLatin1Char(':') + id;
        if (auto done = m_waitingExtra.take(key)) done({});
        if (m_extraPages.remove(key))
            emit detailsFailed(kind, QLatin1Char('@') + m_extras.value(index).playlistId + QLatin1Char(':') + id, message);
    });
    qInfo().noquote() << "VOD: adding the movies and series of" << name;
    // Only once Movies & series wants it: not at start, before this
    // playlist's own source is even set.
    if ((m_combine || always) && (m_loaded || m_loading || m_wanted || (always && m_standalone))) svc->ensureLoaded();
}

void VodService::setStandalone(bool on)
{
    const bool was = available();
    m_standalone = on;
    if (was != available()) { emit availableChanged(); emit stateChanged(); }
    if (!on) return;
    for (const Extra &e : std::as_const(m_extras)) if (e.always) e.svc->ensureLoaded();
    m_mergeTimer->start();   // after the last playlist went, what's left is shown again
}

void VodService::removeExtraSource(const QString &playlistId)
{
    for (int i = 0; i < m_extras.size(); ++i) {
        if (m_extras[i].playlistId != playlistId) continue;
        m_extras[i].svc->deleteLater();
        m_extras.removeAt(i);
        m_waitingExtra.clear();   // kept by index: they'd point at the wrong one
        m_extraPages.clear();
        m_mergeTimer->start();
        return;
    }
}

void VodService::setServerMarks(const QString &source, const QVariantList &marks)
{
    if (marks.isEmpty()) m_serverMarks.remove(source);
    else m_serverMarks.insert(source, marks);
    applyServerMarks();
}

void VodService::applyServerMarks()
{
    if (m_serverMarks.isEmpty() || m_isExtra) return;
    if (!buildMatchIndex()) return;
    int changed = 0;
    for (const QVariantList &marks : std::as_const(m_serverMarks)) {
        for (const QVariant &v : marks) {
            const QVariantMap m = v.toMap();
            const bool movie = m.value(QStringLiteral("kind")).toString() == QLatin1String("movie");
            const bool watched = m.value(QStringLiteral("watched")).toBool();
            const double pos = m.value(QStringLiteral("pos")).toDouble(), dur = m.value(QStringLiteral("dur")).toDouble();
            QString key;
            QVariantMap entry;
            if (movie) {
                // The title it's part of here (the provider's, when both have it).
                const QString want = matchKey(m.value(QStringLiteral("title")).toString());
                const int year = m.value(QStringLiteral("year")).toInt();
                const VodItem *found = nullptr;
                for (const int i : m_match.movies.value(want)) {
                    const VodItem &it = m_movies[i];
                    const int y = TmdbClient::clean(it.title, it.year).year.toInt();
                    if (year <= 0 || y <= 0 || qAbs(y - year) <= 1) { found = &it; break; }
                }
                if (!found) continue;
                key = QStringLiteral("movie:") + found->id;
                entry = itemMap(*found, QStringLiteral("movie"));
                entry.remove(QStringLiteral("url"));
            } else {
                key = QStringLiteral("episode:") + m.value(QStringLiteral("id")).toString();
                entry = QVariantMap{{QStringLiteral("kind"), QStringLiteral("episode")}, {QStringLiteral("id"), m.value(QStringLiteral("id"))}};
                for (const char *k : {"seriesId", "seriesTitle", "seriesPoster", "season", "episode", "title"})
                    entry.insert(QLatin1String(k), m.value(QLatin1String(k)));
            }
            const QVariantMap mine = m_library->vodProgress(key);
            const qint64 at = m.value(QStringLiteral("at")).toLongLong();
            const bool fromServer = mine.value(QStringLiteral("server")).toBool();
            // Relay's own, newer than the server's: kept (it's sent to the server as it plays).
            if (!mine.isEmpty() && !fromServer && mine.value(QStringLiteral("t")).toLongLong() >= at) continue;
            if (!watched && pos <= 0) {
                if (fromServer) { m_library->removeVodProgress(key); ++changed; }   // unmarked on the server
                continue;
            }
            entry.insert(QStringLiteral("pos"), watched ? qMax(1.0, dur) : pos);
            entry.insert(QStringLiteral("dur"), qMax(1.0, dur));
            entry.insert(QStringLiteral("t"), at > 0 ? at : QDateTime::currentMSecsSinceEpoch() - 30LL * 24 * 3600 * 1000);
            entry.insert(QStringLiteral("watched"), watched);
            entry.insert(QStringLiteral("server"), true);
            if (fromServer && mine.value(QStringLiteral("watched")) == entry.value(QStringLiteral("watched"))
                && qAbs(mine.value(QStringLiteral("pos")).toDouble() - entry.value(QStringLiteral("pos")).toDouble()) < 1)
                continue;
            m_library->setVodProgress(key, entry);
            ++changed;
        }
    }
    if (changed > 0) {
        qInfo().noquote() << QStringLiteral("Your own media: %1 watched marks and resume points from the server").arg(changed);
        m_items->refreshMarks();
        emit continueChanged();
    }
}

QVariantList VodService::sharedProgress() const
{
    QList<QVariantMap> list;
    const qint64 since = QDateTime::currentMSecsSinceEpoch() - 60LL * 24 * 3600 * 1000;
    const auto &all = m_library->allVodProgress();
    for (auto it = all.cbegin(); it != all.cend(); ++it) {
        const QVariantMap &p = it.value();
        if (p.value(QStringLiteral("shared")).toBool() || p.value(QStringLiteral("server")).toBool()
            || p.value(QStringLiteral("upNext")).toBool() || p.value(QStringLiteral("t")).toLongLong() < since)
            continue;
        const QString kind = p.value(QStringLiteral("kind")).toString();
        if (kind != QLatin1String("movie") && kind != QLatin1String("episode")) continue;
        QVariantMap e;
        for (const char *k : {"kind", "title", "year", "seriesTitle", "season", "episode", "pos", "dur", "t", "watched"})
            if (p.contains(QLatin1String(k))) e.insert(QLatin1String(k), p.value(QLatin1String(k)));
        list << e;
    }
    std::sort(list.begin(), list.end(), [](const QVariantMap &a, const QVariantMap &b) {
        return a.value(QStringLiteral("t")).toLongLong() > b.value(QStringLiteral("t")).toLongLong();
    });
    QVariantList out;
    for (int i = 0; i < list.size() && i < 200; ++i) out << list[i];
    return out;
}

void VodService::applySharedProgress(const QVariantList &entries, const QString &from)
{
    m_shared.insert(from, entries);
    applyShared();
}

VodService::MatchIndex VodService::matchIndexOf(const QVector<VodItem> &movies, const QVector<VodItem> &series)
{
    MatchIndex index;
    for (int i = 0; i < movies.size(); ++i) index.movies[matchKey(movies[i].title)].append(i);
    // The first series of a name, as before.
    for (int i = 0; i < series.size(); ++i) {
        const QString k = matchKey(series[i].title);
        if (!index.series.contains(k)) index.series.insert(k, i);
    }
    return index;
}

bool VodService::buildMatchIndex()
{
    if (m_matchSerial == m_catalogueSerial) return true;
    constexpr int kBigCatalogue = 5000;
    if (m_movies.size() + m_series.size() < kBigCatalogue) {
        m_match = matchIndexOf(m_movies, m_series);
        m_matchSerial = m_catalogueSerial;
        return true;
    }
    // Cleaning 100,000 titles held a TV's screen for 9 seconds: done away from
    // it, and the marks are put on when it's ready.
    if (m_matchBuilding) return false;
    m_matchBuilding = true;
    const quint64 serial = m_catalogueSerial;
    QtConcurrent::run(&VodService::matchIndexOf, m_movies, m_series).then(this, [this, serial](MatchIndex index) {
        m_matchBuilding = false;
        if (serial == m_catalogueSerial) {
            m_match = std::move(index);
            m_matchSerial = serial;
        }
        applyServerMarks();   // builds again if the catalogue changed meanwhile
        applyShared();
    });
    return false;
}

void VodService::applyShared()
{
    if (m_shared.isEmpty() || m_isExtra || (m_movies.isEmpty() && m_series.isEmpty())) return;
    if (!buildMatchIndex()) return;
    int changed = 0;
    const auto &all = m_library->allVodProgress();
    for (const QVariantList &entries : std::as_const(m_shared)) {
        for (const QVariant &v : entries) {
            const QVariantMap m = v.toMap();
            const qint64 t = m.value(QStringLiteral("t")).toLongLong();
            const double pos = m.value(QStringLiteral("pos")).toDouble(), dur = m.value(QStringLiteral("dur")).toDouble();
            const bool watched = m.value(QStringLiteral("watched")).toBool();
            if (t <= 0 || (!watched && pos < 15)) continue;
            QString key;
            QVariantMap entry;
            if (m.value(QStringLiteral("kind")).toString() == QLatin1String("movie")) {
                const QString want = matchKey(m.value(QStringLiteral("title")).toString());
                const int year = TmdbClient::clean(m.value(QStringLiteral("title")).toString(), m.value(QStringLiteral("year")).toString()).year.toInt();
                const VodItem *found = nullptr;
                for (const int i : m_match.movies.value(want)) {
                    const VodItem &it = m_movies[i];
                    const int y = TmdbClient::clean(it.title, it.year).year.toInt();
                    if (year <= 0 || y <= 0 || qAbs(y - year) <= 1) { found = &it; break; }
                }
                if (!found) continue;
                key = QStringLiteral("movie:") + found->id;
                // As new here already, under this copy or another playlist's?
                const Title wanted = titleOf(m);
                if (std::any_of(all.cbegin(), all.cend(), [&](const QVariantMap &p) {
                        return p.value(QStringLiteral("kind")).toString() == QLatin1String("movie")
                               && p.value(QStringLiteral("t")).toLongLong() >= t && sameTitle(titleOf(p), wanted);
                    })) continue;
                entry = itemMap(*found, QStringLiteral("movie"));
                entry.remove(QStringLiteral("url"));
            } else {
                const QString want = matchKey(m.value(QStringLiteral("seriesTitle")).toString());
                const int season = m.value(QStringLiteral("season")).toInt(), number = m.value(QStringLiteral("episode")).toInt();
                if (want.isEmpty() || season <= 0 || number <= 0) continue;
                const auto at = m_match.series.constFind(want);
                const VodItem *found = at == m_match.series.constEnd() ? nullptr : &m_series[at.value()];
                if (!found) continue;
                // As new here already (this episode, under this series or another playlist's copy)?
                const Title wanted = titleOf(m);
                const bool newer = std::any_of(all.cbegin(), all.cend(), [&](const QVariantMap &p) {
                    return p.value(QStringLiteral("season")).toInt() == season && p.value(QStringLiteral("episode")).toInt() == number
                           && p.value(QStringLiteral("t")).toLongLong() >= t
                           && (p.value(QStringLiteral("seriesId")).toString() == found->id
                               || (p.value(QStringLiteral("kind")).toString() == QLatin1String("episode") && sameTitle(titleOf(p), wanted)));
                });
                if (newer) continue;
                // Its episodes aren't loaded: kept by season and number, which
                // the series' page matches to its own episode (decorate).
                const QString id = QStringLiteral("~%1:%2:%3").arg(found->id).arg(season).arg(number);
                key = QStringLiteral("episode:") + id;
                entry = QVariantMap{{QStringLiteral("kind"), QStringLiteral("episode")}, {QStringLiteral("id"), id},
                                    {QStringLiteral("seriesId"), found->id}, {QStringLiteral("seriesTitle"), found->title},
                                    {QStringLiteral("seriesPoster"), found->poster}, {QStringLiteral("season"), season},
                                    {QStringLiteral("episode"), number}, {QStringLiteral("title"), m.value(QStringLiteral("title"))}};
            }
            entry.insert(QStringLiteral("pos"), qRound(pos));
            entry.insert(QStringLiteral("dur"), qRound(dur));
            entry.insert(QStringLiteral("t"), t);
            entry.insert(QStringLiteral("watched"), watched);
            entry.insert(QStringLiteral("shared"), true);
            m_library->setVodProgress(key, entry);
            ++changed;
        }
    }
    if (changed > 0) {
        qInfo().noquote() << QStringLiteral("Continue watching: %1 from other Relays or Trakt").arg(changed);
        m_items->refreshMarks();
        rebuildCategories();
        if (m_category == QLatin1String("continue")) rebuild();
        emit continueChanged();
    }
}

void VodService::clearExtraSources()
{
    if (m_extras.isEmpty()) return;
    QVector<Extra> kept;
    for (const Extra &e : std::as_const(m_extras)) {
        if (e.always) kept.append(e);
        else e.svc->deleteLater();
    }
    m_extras = kept;
    m_waitingExtra.clear();
    m_extraPages.clear();
    m_mergeTimer->start();
}

void VodService::countEpisodes(const QString &id, std::function<void(int)> done)
{
    if (id.startsWith(QLatin1Char('@'))) {
        const QString pid = id.mid(1).section(QLatin1Char(':'), 0, 0), theirs = id.mid(1).section(QLatin1Char(':'), 1);
        for (const Extra &e : std::as_const(m_extras))
            if (e.playlistId == pid) { e.svc->countEpisodes(theirs, std::move(done)); return; }
        return;
    }
    if (const auto it = m_m3uEpisodeMap.constFind(id); it != m_m3uEpisodeMap.constEnd()) {
        done(int(it->size()));
        return;
    }
    if (m_mode != Mode::Xtream) return;
    const quint64 gen = m_generation;
    QNetworkReply *reply = get(QStringLiteral("get_series_info"), QStringLiteral("series_id=") + id);
    connect(reply, &QNetworkReply::finished, this, [this, reply, gen, id, done] {
        reply->deleteLater();
        if (gen != m_generation || reply->error() != QNetworkReply::NoError) return;
        VodItem item;
        item.id = id;
        QtConcurrent::run([body = reply->readAll(), creds = m_creds, item] { return VodParser::parseSeriesInfo(body, creds, item); })
            .then(this, [done](const QVariantMap &d) { done(int(d.value(QStringLiteral("episodes")).toList().size())); });
    });
}

bool VodService::none() const
{
    if (!m_loaded || m_loading || !m_movies.isEmpty() || !m_series.isEmpty()) return false;
    for (const Extra &e : m_extras)
        if (extraShown(e) && (!e.svc->m_loaded || !e.svc->m_ownMovies.isEmpty() || !e.svc->m_ownSeries.isEmpty()))
            return false;
    return true;
}

bool VodService::merge()
{
    const quint64 gen = ++m_mergeGeneration;
    const bool wasAvailable = available();
    bool always = false;
    for (const Extra &e : std::as_const(m_extras)) always = always || e.always;
    const bool combining = !m_isExtra && (m_combine || always);
    if (!combining || (m_movies.isEmpty() && m_series.isEmpty())) {
        // This playlist's own titles, at once (and until the combined ones are ready).
        m_sourcesOf.clear();
        m_movies = m_ownMovies;
        m_series = m_ownSeries;
        m_movieCats = m_ownMovieCats;
        m_seriesCats = m_ownSeriesCats;
        m_movieFolded = m_ownMovieFolded;
        m_seriesFolded = m_ownSeriesFolded;
        ++m_catalogueSerial;
        m_movieIndex = m_ownMovieIndex;
        m_seriesIndex = m_ownSeriesIndex;
        if (wasAvailable != available()) emit availableChanged();
    }
    if (!combining) return true;
    // Not while this playlist's own titles are still loading: they're
    // combined when they arrive. (Showing the other playlists' titles
    // combined first was followed by a 13-second freeze on a TV.)
    if (m_loading && !m_loaded) return true;

    // Combining tens of thousands of titles takes seconds on a TV: done in
    // the background on copies, shown when it's ready.
    QVector<MergeSource> sources;
    sources.append(MergeSource{-1, QString(), m_ownMovies, m_ownSeries, m_ownMovieCats, m_ownSeriesCats,
                               m_ownMovieFolded, m_ownSeriesFolded});
    for (int i = 0; i < m_extras.size(); ++i) {
        const VodService *svc = m_extras[i].svc;
        if (!svc->loaded() || !extraShown(m_extras[i])) continue;
        sources.append(MergeSource{i, QLatin1Char('@') + m_extras[i].playlistId + QLatin1Char(':'),
                                   svc->m_ownMovies, svc->m_ownSeries, svc->m_ownMovieCats, svc->m_ownSeriesCats,
                                   svc->m_ownMovieFolded, svc->m_ownSeriesFolded});
    }
    const int playlists = int(sources.size());
    const quint64 load = m_generation;
    const bool had = available();
    QtConcurrent::run([sources] { return combined(sources); }).then(this, [this, gen, load, playlists, had](Merged m) {
        if (gen != m_mergeGeneration || load != m_generation) return;   // something newer, or let go
        StepTimes times(QStringLiteral("VOD: showing the combined lists"));
        letGo(std::move(m_movies), std::move(m_series), std::move(m_movieFolded), std::move(m_seriesFolded),
              std::move(m_movieIndex), std::move(m_seriesIndex), std::move(m_sourcesOf));
        m_movies = std::move(m.movies);
        m_series = std::move(m.series);
        m_movieCats = std::move(m.movieCats);
        m_seriesCats = std::move(m.seriesCats);
        m_movieFolded = std::move(m.movieFolded);
        m_seriesFolded = std::move(m.seriesFolded);
        m_sourcesOf = std::move(m.sourcesOf);
        ++m_catalogueSerial;
        m_movieIndex = std::move(m.movieIndex);
        m_seriesIndex = std::move(m.seriesIndex);
        if (playlists > 1 || m.shared > 0)
            qInfo().noquote() << QStringLiteral("VOD: %1 movies and %2 series from %3 playlists, %4 titles on more than one source")
                                     .arg(m_movies.size()).arg(m_series.size()).arg(playlists).arg(m.shared);
        times.done("index");
        if (had != available()) emit availableChanged();
        emit stateChanged();
        times.done("screen");
        inTurns({[this] { rebuildCategories(); },
                 [this] { rebuild(); },
                 [this] {
                     applyServerMarks();
                     applyShared();
                 },
                 [this] {
                     if (!std::exchange(m_fillAfterMerge, false)) return;
                     fillPosters();
                     markTraktMovies();
                 }});
    });
    return false;
}

// Each title once: this playlist's first, then the others' in playlist
// order. Titles match by name (tags like "EN -", "[4K]" left out) and year;
// one without a year matches by name. The first one found is the title
// (its details, its place); the rest are sources to play from.
VodService::Merged VodService::combined(const QVector<MergeSource> &sources)
{
    Merged m;
    if (sources.isEmpty()) return m;
    const MergeSource &own = sources.first();
    auto one = [&](bool movies, QVector<VodItem> &out, QVector<VodParser::Category> &cats, QStringList &folded,
                   QHash<QString, int> &aliases) {
        const QString kind = movies ? QStringLiteral("movie") : QStringLiteral("series");
        cats = movies ? own.movieCats : own.seriesCats;
        QHash<QString, QString> catByName;               // folded name -> category id
        for (const VodParser::Category &c : std::as_const(cats)) catByName.insert(matchKey(c.name), c.id);
        QHash<QString, int> exact, loose;                // "name|year" / "name" -> position in out
        QStringList years;
        QVector<QVector<SourceRef>> refs;

        auto add = [&](const QVector<VodItem> &items, const QStringList &itemFolded, const QVector<VodParser::Category> &itemCats,
                       int extra, const QString &prefix) {
            QHash<QString, QString> catName, catMap;
            for (const VodParser::Category &c : itemCats) catName.insert(c.id, c.name);
            if (extra >= 0) {
                for (const VodParser::Category &c : itemCats) {
                    const QString k = matchKey(c.name);
                    QString id = catByName.value(k);
                    if (id.isEmpty()) {
                        id = prefix + c.id;
                        catByName.insert(k, id);
                        cats.append(VodParser::Category{id, c.name});
                    }
                    catMap.insert(c.id, id);
                }
            }
            for (int i = 0; i < items.size(); ++i) {
                const VodItem &src = items[i];
                const TmdbClient::Query q = TmdbClient::clean(src.title, src.year);
                const QString name = matchKey(src.title);
                const QString year = q.year;
                int at = -1;
                if (!name.isEmpty()) {
                    if (!year.isEmpty()) at = exact.value(name + QLatin1Char('|') + year, -1);
                    if (at < 0) {
                        const int l = loose.value(name, -1);
                        if (l >= 0 && (year.isEmpty() || years[l].isEmpty())) at = l;
                    }
                }
                QString lang = languageOf(src.title);
                if (lang.isEmpty()) lang = languageOf(catName.value(src.categoryId));
                const SourceRef ref{extra, src.id, qualityOf(src.title + QLatin1Char(' ') + catName.value(src.categoryId)), lang};
                const QString mergedId = extra < 0 ? src.id : prefix + src.id;
                if (at >= 0) {
                    refs[at].append(ref);
                    aliases.insert(mergedId, at);
                    VodItem &kept = out[at];
                    if (kept.poster.isEmpty()) kept.poster = src.poster;
                    if (kept.rating <= 0) kept.rating = src.rating;
                    if (kept.year.isEmpty()) kept.year = src.year;
                    if (!kept.tmdb) kept.tmdb = src.tmdb;   // ratings match exactly by it
                    kept.added = qMax(kept.added, src.added);
                    continue;
                }
                VodItem it = src;
                it.id = mergedId;
                if (extra >= 0) it.categoryId = catMap.value(src.categoryId, it.categoryId.isEmpty() ? QString() : mergedId.section(QLatin1Char(':'), 0, 0) + QLatin1Char(':') + src.categoryId);
                const int pos = int(out.size());
                out.append(it);
                folded.append(i < itemFolded.size() ? itemFolded[i] : fold(src.title));
                years.append(year);
                refs.append({ref});
                if (!name.isEmpty()) {
                    if (!year.isEmpty() && !exact.contains(name + QLatin1Char('|') + year)) exact.insert(name + QLatin1Char('|') + year, pos);
                    if (!loose.contains(name)) loose.insert(name, pos);
                }
            }
        };
        for (const MergeSource &s : sources)
            add(movies ? s.movies : s.series, movies ? s.movieFolded : s.seriesFolded,
                movies ? s.movieCats : s.seriesCats, s.extra, s.prefix);
        for (int i = 0; i < refs.size(); ++i)
            if (refs[i].size() > 1) { m.sourcesOf.insert(kind + QLatin1Char(':') + out[i].id, refs[i]); ++m.shared; }
    };
    one(true, m.movies, m.movieCats, m.movieFolded, m.movieAliases);
    one(false, m.series, m.seriesCats, m.seriesFolded, m.seriesAliases);
    auto index = [](const QVector<VodItem> &items, QHash<QString, int> &aliases, QHash<QString, int> &out) {
        out.reserve(items.size() + aliases.size());
        for (int i = 0; i < items.size(); ++i) out.insert(items[i].id, i);
        // Another source's id (Continue watching from before, a favorite) finds the title.
        for (auto it = aliases.constBegin(); it != aliases.constEnd(); ++it)
            if (!out.contains(it.key())) out.insert(it.key(), it.value());
        aliases.clear();
    };
    index(m.movies, m.movieAliases, m.movieIndex);
    index(m.series, m.seriesAliases, m.seriesIndex);
    return m;
}

int VodService::bestSource(const QVector<SourceRef> &refs) const
{
    int best = 0, bestQ = -1;
    for (int i = 0; i < refs.size(); ++i) {
        const int q = refs[i].quality > 0 ? refs[i].quality : 2;   // not saying: about HD
        if (q > bestQ) { best = i; bestQ = q; }
    }
    return best;
}

QVariantList VodService::sources(const QString &kind, const QString &id) const
{
    const QString k = kind == QLatin1String("episode") ? QStringLiteral("series") : kind;
    const QVector<SourceRef> refs = m_sourcesOf.value(k + QLatin1Char(':') + id);
    QVariantList out;
    if (refs.size() < 2) return out;
    const int best = bestSource(refs);
    static const char *names[] = {"", "SD", "HD", "FHD", "4K"};
    for (int i = 0; i < refs.size(); ++i) {
        const QString pid = playlistOf(refs[i]);
        out.append(QVariantMap{{QStringLiteral("index"), i}, {QStringLiteral("playlistId"), pid},
                               {QStringLiteral("name"), nameOf(refs[i])},
                               {QStringLiteral("quality"), QString::fromLatin1(names[qBound(0, refs[i].quality, 4)])},
                               {QStringLiteral("language"), refs[i].lang},
                               {QStringLiteral("busy"), m_busy ? m_busy(pid) : false},
                               {QStringLiteral("best"), i == best}});
    }
    return out;
}

int VodService::nextSource(const QString &kind, const QString &id, const QVariantList &tried) const
{
    const QString k = kind == QLatin1String("episode") ? QStringLiteral("series") : kind;
    const QVector<SourceRef> refs = m_sourcesOf.value(k + QLatin1Char(':') + id);
    QSet<int> done;
    QSet<QString> lists;
    for (const QVariant &v : tried) {
        const int i = v.toInt();
        if (i < 0 || i >= refs.size()) continue;
        done.insert(i);
        lists.insert(playlistOf(refs[i]));
    }
    int best = -1, bestScore = -1;
    for (int i = 0; i < refs.size(); ++i) {
        const QString pid = playlistOf(refs[i]);
        if (done.contains(i) || (m_busy && m_busy(pid))) continue;
        const int score = (lists.contains(pid) ? 0 : 100) + (refs[i].quality > 0 ? refs[i].quality : 2);
        if (score > bestScore) { best = i; bestScore = score; }
    }
    return best;
}

// Another source's details for a title (its address, its episodes).
void VodService::detailsOf(const SourceRef &r, const QString &kind, std::function<void(const QVariantMap &)> done)
{
    if (r.extra >= 0) {
        VodService *svc = m_extras.value(r.extra).svc;
        if (!svc) { done({}); return; }
        m_waitingExtra.insert(QString::number(r.extra) + QLatin1Char('|') + kind + QLatin1Char(':') + r.id, std::move(done));
        svc->requestDetails(kind, r.id);
        return;
    }
    // This playlist (a duplicate it lists twice).
    auto conns = std::make_shared<QList<QMetaObject::Connection>>();
    auto finish = [conns, done](const QVariantMap &d) {
        for (const auto &c : std::as_const(*conns)) QObject::disconnect(c);
        conns->clear();
        done(d);
    };
    conns->append(connect(this, &VodService::detailsReady, this, [kind, r, finish](const QVariantMap &d) {
        if (d.value(QStringLiteral("kind")).toString() == kind && d.value(QStringLiteral("id")).toString() == r.id) finish(d);
    }));
    conns->append(connect(this, &VodService::detailsFailed, this, [kind, r, finish](const QString &k, const QString &id, const QString &) {
        if (k == kind && id == r.id) finish({});
    }));
    requestDetails(kind, r.id);
}

void VodService::extraDetails(int extra, const QVariantMap &theirs)
{
    const QString kind = theirs.value(QStringLiteral("kind")).toString();
    const QString id = theirs.value(QStringLiteral("id")).toString();
    const QString key = QString::number(extra) + QLatin1Char('|') + kind + QLatin1Char(':') + id;
    if (auto done = m_waitingExtra.take(key)) done(theirs);
    if (!m_extraPages.remove(key)) return;
    // For its page here: under this catalogue's id, its episodes with their own keys.
    const QString prefix = QLatin1Char('@') + m_extras.value(extra).playlistId + QLatin1Char(':');
    QVariantMap d = theirs;
    QVariantList episodes = d.value(QStringLiteral("episodes")).toList();
    for (QVariant &v : episodes) {
        QVariantMap e = v.toMap();
        e.insert(QStringLiteral("id"), prefix + e.value(QStringLiteral("id")).toString());
        v = e;
    }
    if (!episodes.isEmpty()) d.insert(QStringLiteral("episodes"), episodes);
    VodItem item;
    if (const VodItem *known = find(kind, prefix + id)) item = *known;
    else { item.id = prefix + id; item.title = d.value(QStringLiteral("title")).toString(); }
    publish(decorate(d, kind, item));
}

void VodService::startPlayback(const QVariantMap &details, int episodeIndex, bool fromStart, int sourceIndex)
{
    startPlaybackAt(details, episodeIndex, fromStart, sourceIndex, -1);
}

void VodService::startPlaybackAt(const QVariantMap &details, int episodeIndex, bool fromStart, int sourceIndex, double start, bool automatic)
{
    const QString kind = details.value(QStringLiteral("kind")).toString();
    const QString id = details.value(QStringLiteral("id")).toString();
    QVariantMap base = playback(details, episodeIndex, fromStart);
    if (base.isEmpty()) { emit playbackProblem(tr("There's nothing to play")); return; }
    if (start >= 0) base.insert(QStringLiteral("start"), start);
    base.insert(QStringLiteral("detailsKind"), kind);
    base.insert(QStringLiteral("detailsId"), id);
    if (automatic) base.insert(QStringLiteral("automatic"), true);
    const QVector<SourceRef> refs = m_sourcesOf.value(kind + QLatin1Char(':') + id);
    const int index = sourceIndex >= 0 && sourceIndex < refs.size() ? sourceIndex : (refs.size() > 1 ? bestSource(refs) : 0);
    const QString playlist = !refs.isEmpty() ? playlistOf(refs[index])
        : id.startsWith(QLatin1Char('@')) ? id.mid(1).section(QLatin1Char(':'), 0, 0) : m_ownId;
    auto ready = [this, base, refs, index, playlist](const QString &url) {
        QVariantMap d = base;
        d.insert(QStringLiteral("playlistId"), playlist);
        if (!url.isEmpty()) d.insert(QStringLiteral("url"), url);
        d.insert(QStringLiteral("sourceIndex"), index);
        d.insert(QStringLiteral("sourceCount"), qMax(1, int(refs.size())));
        d.insert(QStringLiteral("sourceName"), refs.size() > 1 ? nameOf(refs[index]) : QString());
        if (refs.size() > 1)
            qInfo().noquote() << "VOD: playing" << d.value(QStringLiteral("title")).toString() << "from" << nameOf(refs[index])
                              << QStringLiteral("(%1 of %2)").arg(index + 1).arg(refs.size());
        emit playbackReady(d);
    };
    if (refs.size() < 2 || index == 0) { ready(QString()); return; }   // the source whose details these are

    const bool movie = kind == QLatin1String("movie");
    const QString name = nameOf(refs[index]);
    copyAddress(details, base.value(QStringLiteral("episodeIndex"), -1).toInt(), index, [this, ready, movie, name](const QString &url) {
        if (url.isEmpty()) {
            emit playbackProblem(movie ? tr("%1 couldn't give this movie's address").arg(name)
                                       : tr("%1 doesn't have this episode").arg(name));
            return;
        }
        ready(url);
    });
}

QVariantList VodService::copies(const QString &kind, const QString &id) const
{
    const QVector<SourceRef> refs = m_sourcesOf.value(kind + QLatin1Char(':') + id);
    QVariantList out;
    for (int i = 0; i < refs.size(); ++i)
        out.append(QVariantMap{{QStringLiteral("index"), i}, {QStringLiteral("playlistId"), playlistOf(refs[i])},
                               {QStringLiteral("quality"), refs[i].quality}});
    if (out.isEmpty())
        out.append(QVariantMap{{QStringLiteral("index"), 0}, {QStringLiteral("quality"), 0},
                               {QStringLiteral("playlistId"), id.startsWith(QLatin1Char('@')) ? id.mid(1).section(QLatin1Char(':'), 0, 0) : m_ownId}});
    return out;
}

void VodService::copyAddress(const QVariantMap &details, int episodeIndex, int sourceIndex, std::function<void(const QString &)> done)
{
    const QString kind = details.value(QStringLiteral("kind")).toString();
    const QVector<SourceRef> refs = m_sourcesOf.value(kind + QLatin1Char(':') + details.value(QStringLiteral("id")).toString());
    const bool movie = kind == QLatin1String("movie");
    const QVariantMap mine = movie ? details : details.value(QStringLiteral("episodes")).toList().value(episodeIndex).toMap();
    if (sourceIndex <= 0 || sourceIndex >= refs.size()) {   // the source whose details these are
        done(mine.value(QStringLiteral("url")).toString());
        return;
    }
    // Another source: its address for the same movie, or the same episode.
    const int season = mine.value(QStringLiteral("season")).toInt(), number = mine.value(QStringLiteral("episode")).toInt();
    detailsOf(refs[sourceIndex], kind, [movie, season, number, done](const QVariantMap &d) {
        if (movie) { done(d.value(QStringLiteral("url")).toString()); return; }
        for (const QVariant &v : d.value(QStringLiteral("episodes")).toList()) {
            const QVariantMap e = v.toMap();
            if (e.value(QStringLiteral("season")).toInt() != season || e.value(QStringLiteral("episode")).toInt() != number) continue;
            done(e.value(QStringLiteral("url")).toString());
            return;
        }
        done(QString());
    });
}

bool VodService::titleBlocked(const QString &kind, const QString &id) const
{
    const VodItem *item = find(kind, id);
    return !item || blockedItem(kind == QLatin1String("movie") ? 0 : 1, *item);
}

QString VodService::categoryNameOf(const QString &kind, const QString &id) const
{
    const VodItem *item = find(kind, id);
    if (item)
        for (const VodParser::Category &c : kind == QLatin1String("movie") ? m_movieCats : m_seriesCats)
            if (c.id == item->categoryId) return c.name;
    return QString();
}

void VodService::switchSource(const QVariantMap &descriptor, int sourceIndex, double position, bool automatic)
{
    const QString kind = descriptor.value(QStringLiteral("detailsKind")).toString();
    const QString id = descriptor.value(QStringLiteral("detailsId")).toString();
    const int episodeIndex = descriptor.value(QStringLiteral("episodeIndex"), -1).toInt();
    if (kind.isEmpty() || id.isEmpty()) { emit playbackProblem(tr("This can't switch source")); return; }
    auto go = [this, episodeIndex, sourceIndex, position, automatic](const QVariantMap &details) {
        if (details.isEmpty()) { emit playbackProblem(tr("The title's details didn't load")); return; }
        startPlaybackAt(details, episodeIndex, false, sourceIndex, position, automatic);
    };
    const auto recent = m_recentDetails.constFind(kind + QLatin1Char(':') + id);
    if (recent != m_recentDetails.constEnd()) {
        VodItem item;
        if (const VodItem *known = find(kind, id)) item = *known;
        else item.id = id;
        go(decorate(recent->second, kind, item));
        return;
    }
    detailsOf(SourceRef{-1, id, 0}, kind, go);
}

// ---- Up next ----------------------------------------------------------------------------

bool VodService::enqueue(const QVariantMap &descriptor)
{
    const QString key = descriptor.value(QStringLiteral("key")).toString();
    if (descriptor.value(QStringLiteral("url")).toString().isEmpty()) return false;
    for (const QVariant &v : std::as_const(m_queue))
        if (!key.isEmpty() && v.toMap().value(QStringLiteral("key")).toString() == key) return false;
    m_queue.append(descriptor);
    emit queueChanged();
    return true;
}

QVariantMap VodService::takeNext()
{
    if (m_queue.isEmpty()) return {};
    const QVariantMap next = m_queue.takeFirst().toMap();
    emit queueChanged();
    return next;
}

void VodService::removeFromQueue(int index)
{
    if (index < 0 || index >= m_queue.size()) return;
    m_queue.removeAt(index);
    emit queueChanged();
}

void VodService::clearQueue()
{
    if (m_queue.isEmpty()) return;
    m_queue.clear();
    emit queueChanged();
}
