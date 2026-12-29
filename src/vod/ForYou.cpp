#include "ForYou.h"

#include "Tmdb.h"
#include "../models/Parallel.h"
#include "app/Ai.h"
#include "app/Trakt.h"
#include "app/WatchHistory.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QPointer>
#include <QSaveFile>
#include <QUrlQuery>
#include <QtConcurrent>
#include <QtDebug>

#include <algorithm>
#include <cmath>
#include <memory>

namespace {
constexpr qint64 kFreshFor = 12 * 3600;
constexpr int kSeeds = 8;
constexpr int kThreads = 4;
constexpr int kShortlist = 200;

QString fold(const QString &s)
{
    QString out;
    for (const QChar c : s.normalized(QString::NormalizationForm_KD))
        if (c.isLetterOrNumber()) out += c.toLower();
    return out;
}

// TMDB's genres (the same ids for good), for Off your usual path and for the AI.
QString genreName(int id)
{
    static const QHash<int, QString> names{
        {28, "Action"}, {12, "Adventure"}, {16, "Animation"}, {35, "Comedy"}, {80, "Crime"},
        {99, "Documentary"}, {18, "Drama"}, {10751, "Family"}, {14, "Fantasy"}, {36, "History"},
        {27, "Horror"}, {10402, "Music"}, {9648, "Mystery"}, {10749, "Romance"}, {878, "Science fiction"},
        {10770, "TV movie"}, {53, "Thriller"}, {10752, "War"}, {37, "Western"}, {10759, "Action & adventure"},
        {10762, "Kids"}, {10763, "News"}, {10764, "Reality"}, {10765, "Sci-fi & fantasy"}, {10766, "Soap"},
        {10767, "Talk"}, {10768, "War & politics"}};
    return names.value(id);
}

QString capitalized(QString s)
{
    s = s.trimmed();
    if (!s.isEmpty()) s[0] = s[0].toUpper();
    return s;
}
}

// One making of the rows.
struct ForYou::Run
{
    int generation = 0;
    QVector<Seed> seeds;
    QHash<QString, Cand> cands;                       // "kind:id"
    QSet<QString> seen;                               // WatchHistory keys
    QHash<QString, QVector<QPair<QString, QString>>> movieIndex;   // folded title: (year, id)
    QHash<QString, QString> seriesIndex;              // folded title: id
    QHash<QString, QString> categoryOf;               // "kind:id": category
    QList<int> threads;                               // TMDB keyword ids
    QHash<int, QString> threadName;
    QHash<int, QStringList> threadSeeds;              // keyword: seed titles
    int pending = 0;
    std::function<void()> then;

    // Indexes of the whole catalogue: freeing them held a TV's screen for a third of a second.
    ~Run() { letGo(std::move(movieIndex), std::move(seriesIndex), std::move(categoryOf), std::move(cands)); }

    QString match(const QString &kind, const QString &title, const QString &year) const
    {
        const TmdbClient::Query q = TmdbClient::clean(title, year);
        const QString f = fold(q.title);
        if (f.isEmpty()) return {};
        if (kind == QLatin1String("series")) return seriesIndex.value(f);
        const auto list = movieIndex.value(f);
        QString loose;
        for (const auto &p : list) {
            if (q.year.isEmpty() || p.first.isEmpty() || p.first == q.year) return p.second;
            if (qAbs(p.first.toInt() - q.year.toInt()) <= 1) loose = p.second;
        }
        return loose;
    }
    void done() { if (--pending == 0 && then) { auto t = then; then = nullptr; t(); } }
};

ForYou::ForYou(const QString &dir, VodService *vod, WatchHistory *history, TraktService *trakt, AiService *ai,
               QObject *parent)
    : QObject(parent), m_dir(dir), m_vod(vod), m_history(history), m_trakt(trakt), m_ai(ai)
{
    load();
    m_vod->setPicks([this](int section) { return rows(section); });
    connect(m_vod, &VodService::stateChanged, this, [this] {
        if (m_waiting && m_vod->loaded()) { m_waiting = false; refresh(); }
    });
}

ForYou::~ForYou()
{
    if (m_vod) m_vod->setPicks({});
}

QString ForYou::path() const
{
    return QDir(m_dir).filePath(QStringLiteral("foryou%1.json").arg(m_suffix));
}

void ForYou::setProfile(const QString &suffix)
{
    if (suffix == m_suffix) return;
    m_suffix = suffix;
    ++m_generation;   // a making for the last profile is dropped
    setBusy(false);
    load();
}

void ForYou::load()
{
    m_rows.clear();
    m_love.clear();
    m_reasons.clear();
    m_signature.clear();
    m_at = 0;
    m_byAi = false;
    QFile f(path());
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        m_at = o.value("at").toInteger();
        m_signature = o.value("signature").toString();
        m_byAi = o.value("ai").toBool();
        for (const QJsonValue &rv : o.value("rows").toArray()) {
            const QJsonObject r = rv.toObject();
            Row row{r.value("kind").toString(), r.value("label").toString(), {}};
            for (const QJsonValue &p : r.value("picks").toArray())
                row.picks.append({p.toArray().at(0).toString(), p.toArray().at(1).toString()});
            m_rows.append(row);
        }
        for (const QJsonValue &v : o.value("love").toArray()) m_love.insert(v.toString());
        const QJsonObject reasons = o.value("reasons").toObject();
        for (auto it = reasons.begin(); it != reasons.end(); ++it) m_reasons.insert(it.key(), it.value().toString());
    }
    ++m_revision;
    emit changed();
}

void ForYou::save()
{
    QJsonArray rows;
    for (const Row &r : std::as_const(m_rows)) {
        QJsonArray picks;
        for (const auto &p : r.picks) picks.append(QJsonArray{p.first, p.second});
        rows.append(QJsonObject{{"kind", r.kind}, {"label", r.label}, {"picks", picks}});
    }
    QJsonObject reasons;
    for (auto it = m_reasons.cbegin(); it != m_reasons.cend(); ++it) reasons.insert(it.key(), it.value());
    const QJsonObject o{{"version", 1}, {"at", m_at}, {"signature", m_signature}, {"ai", m_byAi},
                        {"rows", rows}, {"love", QJsonArray::fromStringList(QStringList(m_love.begin(), m_love.end()))},
                        {"reasons", reasons}};
    QDir().mkpath(m_dir);
    QSaveFile f(path());
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

// What the rows are made from: ratings, what was finished, the catalogue's size.
QString ForYou::signature() const
{
    QStringList parts;
    for (const QVariant &v : m_history->entries()) {
        const QVariantMap e = v.toMap();
        const int thumb = e.value("thumb").toInt();
        const bool finished = e.value("finished").toBool();
        if (thumb || finished) parts << e.value("key").toString() + QLatin1Char('=') + QString::number(thumb) + (finished ? "f" : "");
    }
    parts.sort();
    parts << QString::number(m_vod->movieCount()) << QString::number(m_vod->seriesCount());
    return QString::number(qHash(parts.join(QLatin1Char(';'))), 16);
}

void ForYou::setBusy(bool busy)
{
    if (busy == m_busy) return;
    m_busy = busy;
    emit busyChanged();
}

void ForYou::refresh(bool force)
{
    if (m_busy) return;
    if (!m_vod->loaded()) { m_waiting = true; return; }
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    if (!force && m_signature == signature() && now - m_at < kFreshFor && (m_byAi || !m_ai->connected())) return;
    start();
}

QString ForYou::reasonFor(const QString &kind, const QString &id) const
{
    return m_reasons.value(kind + QLatin1Char(':') + id);
}

bool ForYou::lovesIt(const QString &kind, const QString &id) const
{
    return m_love.contains(kind + QLatin1Char(':') + id);
}

QVector<VodService::PickRow> ForYou::rows(int section) const
{
    const QString kind = section == 0 ? QStringLiteral("movie") : QStringLiteral("series");
    QVector<VodService::PickRow> out;
    const QString top = tr("Top picks for you"), off = tr("Off your usual path");
    const QStringList because{tr("Because you loved %1"), tr("Because you liked %1"), tr("Because you finished %1"),
                              tr("Because you watched %1")};
    for (const Row &r : m_rows) {
        if (r.kind != kind) continue;
        bool thread = r.label != top && r.label != off;
        for (const QString &b : because) if (r.label.startsWith(b.section(QLatin1String("%1"), 0, 0))) thread = false;
        out.append({r.label, r.picks, thread});
    }
    return out;
}

// ---- making the rows ---------------------------------------------------------------------------

void ForYou::start()
{
    auto run = std::make_shared<Run>();
    run->generation = ++m_generation;
    setBusy(true);

    // The catalogue, without what's locked or outside a kids profile,
    // indexed by title away from the screen: tens of thousands of titles
    // take seconds on a TV.
    // What's hidden goes by category, so only that is asked here; the lists
    // themselves are shared with the other thread, not copied.
    QSet<QString> hidden[2];
    for (int section = 0; section < 2; ++section) {
        QSet<QString> asked;
        QString last;
        bool first = true;
        for (const VodItem &it : m_vod->catalogue(section)) {
            if (!first && it.categoryId == last) continue;
            first = false;
            last = it.categoryId;
            if (asked.contains(last)) continue;
            asked.insert(last);
            if (m_vod->hiddenItem(section, it)) hidden[section].insert(last);
        }
    }
    QPointer<ForYou> self(this);
    QtConcurrent::run([run, movies = m_vod->catalogue(0), series = m_vod->catalogue(1),
                       hiddenMovies = hidden[0], hiddenSeries = hidden[1]] {
        for (int section = 0; section < 2; ++section) {
            const QString kind = section == 0 ? QStringLiteral("movie") : QStringLiteral("series");
            const QSet<QString> &skip = section == 0 ? hiddenMovies : hiddenSeries;
            for (const VodItem &it : section == 0 ? movies : series) {
                if (skip.contains(it.categoryId)) continue;
                const TmdbClient::Query q = TmdbClient::clean(it.title, it.year);
                const QString f = fold(q.title);
                if (f.isEmpty()) continue;
                if (section == 0) run->movieIndex[f].append({q.year, it.id});
                else if (!run->seriesIndex.contains(f)) run->seriesIndex.insert(f, it.id);
                run->categoryOf.insert(kind + QLatin1Char(':') + it.id, it.categoryId);
            }
        }
    }).then(this, [self, run] {
        if (self && run->generation == self->m_generation) self->startSeeds(run);
    });
}

void ForYou::startSeeds(const std::shared_ptr<Run> &run)
{

    // The seeds: loved, liked and finished titles, recent ones counting most.
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    for (const QVariant &v : m_history->entries()) {
        const QVariantMap e = v.toMap();
        run->seen.insert(e.value("key").toString());
        const int thumb = e.value("thumb").toInt();
        const bool finished = e.value("finished").toBool();
        const double progress = e.value("progress").toDouble();
        Seed s;
        s.kind = e.value("kind").toString();
        s.title = e.value("title").toString();
        s.year = e.value("year").toInt() > 0 ? QString::number(e.value("year").toInt()) : QString();
        if (thumb >= 2) { s.weight = 3; s.verb = QStringLiteral("loved"); }
        else if (thumb == 1) { s.weight = 2; s.verb = QStringLiteral("liked"); }
        else if (thumb < 0) continue;
        else if (finished) { s.weight = 1.5; s.verb = QStringLiteral("finished"); }
        else if (progress >= 0.5 && !e.value("quit").toBool()) { s.weight = 1; s.verb = QStringLiteral("watched"); }
        else continue;
        // Rated without being played here: as if a month ago.
        const qint64 last = e.value("last").toLongLong();
        const double days = last > 0 ? qMax<qint64>(0, nowMs - last) / 86400000.0 : 30.0;
        s.weight *= qMax(0.15, std::pow(0.5, days / 120.0));
        if (!s.title.isEmpty()) run->seeds.append(s);
    }
    std::sort(run->seeds.begin(), run->seeds.end(), [](const Seed &a, const Seed &b) { return a.weight > b.weight; });
    if (run->seeds.size() > kSeeds) run->seeds.resize(kSeeds);

    // Each seed's details from TMDB (genres, language, keywords, similar
    // titles), and Trakt's picks.
    QPointer<ForYou> self(this);
    TmdbClient *tmdb = m_vod->tmdb();
    run->pending = 1;
    run->then = [self, run] { if (self && run->generation == self->m_generation) self->seedsDone(run); };
    for (int i = 0; i < run->seeds.size(); ++i) {
        if (!tmdb || !tmdb->active()) break;
        ++run->pending;
        const Seed s = run->seeds[i];
        tmdb->lookup(s.kind, s.title, s.year, this, [self, run, tmdb, i, s](const QVariantMap &found) {
            const int id = found.value("id").toInt();
            if (!self || id <= 0) { run->done(); return; }
            const bool tv = s.kind != QLatin1String("movie");
            QUrlQuery q;
            q.addQueryItem(QStringLiteral("append_to_response"), QStringLiteral("keywords,recommendations"));
            tmdb->fetch(QStringLiteral("/%1/%2").arg(tv ? "tv" : "movie").arg(id), q, self,
                        [run, i, tv](const QJsonObject &o) {
                Seed &seed = run->seeds[i];
                for (const QJsonValue &g : o.value("genres").toArray()) seed.genres << g.toObject().value("id").toInt();
                seed.lang = o.value("original_language").toString();
                seed.decade = o.value(tv ? "first_air_date" : "release_date").toString().left(3).toInt() * 10;
                const QJsonObject kw = o.value("keywords").toObject();
                for (const QJsonValue &k : kw.value(tv ? "results" : "keywords").toArray())
                    seed.keywords.append({k.toObject().value("id").toInt(), k.toObject().value("name").toString()});
                seed.recs = o.value("recommendations").toObject().value("results").toArray();
                run->done();
            });
        });
    }
    if (m_trakt && m_trakt->connected()) {
        for (const QString kind : {QStringLiteral("movie"), QStringLiteral("series")}) {
            ++run->pending;
            m_trakt->recommendations(kind, [self, run, kind](const QVariantList &list) {
                if (self)
                    for (const QVariant &v : list) {
                        const QVariantMap m = v.toMap();
                        const QString id = run->match(kind, m.value("title").toString(), m.value("year").toString());
                        if (id.isEmpty()) continue;
                        Cand &c = run->cands[kind + QLatin1Char(':') + id];
                        c.kind = kind; c.id = id; c.title = m.value("title").toString(); c.year = m.value("year").toString();
                        if (!c.trakt) c.score += 2.0;
                        c.trakt = true;
                    }
                run->done();
            });
        }
    }
    run->done();
}

void ForYou::seedsDone(const std::shared_ptr<Run> &run)
{
    // A title TMDB lists (a seed's similar titles, or one with a thread).
    auto add = [run](const QString &kind, const QJsonObject &r) -> Cand * {
        if (r.value("adult").toBool()) return nullptr;
        const bool tv = kind == QLatin1String("series");
        const QString title = r.value(tv ? "name" : "title").toString();
        const QString year = r.value(tv ? "first_air_date" : "release_date").toString().left(4);
        QString id = run->match(kind, title, year);
        if (id.isEmpty()) id = run->match(kind, r.value(tv ? "original_name" : "original_title").toString(), year);
        if (id.isEmpty()) return nullptr;
        Cand &c = run->cands[kind + QLatin1Char(':') + id];
        c.kind = kind; c.id = id;
        if (c.title.isEmpty()) c.title = title;
        if (c.year.isEmpty()) c.year = year;
        if (c.genres.isEmpty()) for (const QJsonValue &g : r.value("genre_ids").toArray()) c.genres << g.toInt();
        if (c.lang.isEmpty()) c.lang = r.value("original_language").toString();
        if (c.about.isEmpty()) c.about = r.value("overview").toString().left(200);
        c.rating = r.value("vote_average").toDouble();
        return &c;
    };

    // Similar titles, weighted by how much their seed was liked.
    QHash<int, double> keywordWeight;
    for (const Seed &s : std::as_const(run->seeds)) {
        const QString kind = s.kind == QLatin1String("movie") ? QStringLiteral("movie") : QStringLiteral("series");
        for (const QJsonValue &v : s.recs)
            if (Cand *c = add(kind, v.toObject())) { c->score += s.weight; c->because[s.title] += s.weight; }
        for (const auto &k : s.keywords) {
            keywordWeight[k.first] += s.weight;
            run->threadName.insert(k.first, k.second);
            if (!run->threadSeeds[k.first].contains(s.title)) run->threadSeeds[k.first] << s.title;
        }
    }
    // Threads: keywords two or more seeds share.
    QList<int> shared;
    for (auto it = run->threadSeeds.cbegin(); it != run->threadSeeds.cend(); ++it)
        if (it.value().size() >= 2) shared << it.key();
    std::sort(shared.begin(), shared.end(), [&](int a, int b) { return keywordWeight.value(a) > keywordWeight.value(b); });
    run->threads = shared.mid(0, kThreads);

    QPointer<ForYou> self(this);
    TmdbClient *tmdb = m_vod->tmdb();
    run->pending = 1;
    run->then = [self, run] { if (self && run->generation == self->m_generation) self->finish(run); };
    for (const int t : std::as_const(run->threads)) {
        const double w = keywordWeight.value(t) / qMax<qsizetype>(1, run->threadSeeds.value(t).size());
        for (const QString kind : {QStringLiteral("movie"), QStringLiteral("series")}) {
            ++run->pending;
            QUrlQuery q;
            q.addQueryItem(QStringLiteral("with_keywords"), QString::number(t));
            q.addQueryItem(QStringLiteral("sort_by"), QStringLiteral("vote_count.desc"));
            q.addQueryItem(QStringLiteral("include_adult"), QStringLiteral("false"));
            tmdb->fetch(kind == QLatin1String("movie") ? QStringLiteral("/discover/movie") : QStringLiteral("/discover/tv"), q, this,
                        [run, add, t, w, kind](const QJsonObject &o) {
                for (const QJsonValue &v : o.value("results").toArray())
                    if (Cand *c = add(kind, v.toObject())) { c->score += 0.6 * w; c->threads.insert(t); }
                run->done();
            });
        }
    }
    run->done();
}

QString ForYou::reasonOf(const Run &run, const Cand &c) const
{
    auto verbOf = [&run](const QString &title) {
        for (const Seed &s : run.seeds) if (s.title == title) return s.verb;
        return QStringLiteral("watched");
    };
    auto best = [](const QHash<QString, double> &h) {
        QStringList titles = h.keys();
        std::sort(titles.begin(), titles.end(), [&](const QString &a, const QString &b) { return h.value(a) > h.value(b); });
        return titles;
    };
    if (!c.because.isEmpty()) {
        const QStringList titles = best(c.because);
        const QString verb = verbOf(titles.first());
        const QString what = titles.size() > 1 ? tr("%1 and %2").arg(titles[0], titles[1]) : titles[0];
        if (verb == QLatin1String("loved")) return tr("Because you loved %1").arg(what);
        if (verb == QLatin1String("liked")) return tr("Because you liked %1").arg(what);
        if (verb == QLatin1String("finished")) return tr("Because you finished %1").arg(what);
        return tr("Because you watched %1").arg(what);
    }
    if (!c.threads.isEmpty()) {
        const int t = *c.threads.cbegin();
        return tr("%1, like %2").arg(capitalized(run.threadName.value(t)), run.threadSeeds.value(t).value(0));
    }
    if (c.trakt) return tr("Trakt recommends it for you");
    if (!c.nearby.isEmpty()) return tr("In the same category as %1").arg(best(c.nearby).first());
    return {};
}

void ForYou::finish(const std::shared_ptr<Run> &run)
{
    // Nothing from TMDB or Trakt (no key, nothing matched): the best rated in
    // the categories the seeds are in.
    if (run->cands.isEmpty()) {
        for (const Seed &s : std::as_const(run->seeds)) {
            const QString kind = s.kind == QLatin1String("movie") ? QStringLiteral("movie") : QStringLiteral("series");
            const QString id = run->match(kind, s.title, s.year);
            const QString cat = run->categoryOf.value(kind + QLatin1Char(':') + id);
            if (id.isEmpty() || cat.isEmpty()) continue;
            const int section = kind == QLatin1String("movie") ? 0 : 1;
            QVector<const VodItem *> same;
            for (const VodItem &it : m_vod->catalogue(section))
                if (it.categoryId == cat && it.id != id && !m_vod->hiddenItem(section, it)) same << &it;
            std::sort(same.begin(), same.end(), [](const VodItem *a, const VodItem *b) { return a->rating > b->rating; });
            for (const VodItem *it : same.mid(0, 15)) {
                Cand &c = run->cands[kind + QLatin1Char(':') + it->id];
                c.kind = kind; c.id = it->id;
                if (c.title.isEmpty()) c.title = TmdbClient::clean(it->title, it->year).title;
                if (c.year.isEmpty()) c.year = it->year;
                c.rating = it->rating;
                c.score += 0.25 * s.weight;
                c.nearby[s.title] += 0.25 * s.weight;
            }
        }
    }

    // Never what's been watched or rated already.
    QVector<Cand> all;
    for (auto it = run->cands.cbegin(); it != run->cands.cend(); ++it) {
        const Cand &c = it.value();
        const QString key = WatchHistory::keyOf({{"kind", c.kind}, {"title", c.title}, {"year", c.year}});
        if (run->seen.contains(key)) continue;
        Cand copy = c;
        copy.score += 0.05 * c.rating;   // ties: the better rated
        all.append(copy);
    }
    std::sort(all.begin(), all.end(), [](const Cand &a, const Cand &b) { return a.score > b.score; });

    // Off your usual path: what the seeds usually are.
    QHash<int, double> genreWeight;
    QSet<QString> langs;
    QSet<int> decades;
    for (const Seed &s : std::as_const(run->seeds)) {
        for (int g : s.genres) genreWeight[g] += s.weight;
        if (!s.lang.isEmpty()) langs.insert(s.lang);
        if (s.decade) decades.insert(s.decade);
    }
    QList<int> usual = genreWeight.keys();
    std::sort(usual.begin(), usual.end(), [&](int a, int b) { return genreWeight.value(a) > genreWeight.value(b); });
    usual = usual.mid(0, 3);
    auto offPath = [&](const Cand &c) {
        if (c.threads.isEmpty() && c.because.isEmpty()) return false;
        if (c.genres.isEmpty() || usual.isEmpty()) return false;
        bool usualGenre = false;
        for (int g : c.genres) if (usual.contains(g)) usualGenre = true;
        const int decade = c.year.left(3).toInt() * 10;
        return !usualGenre || (!c.lang.isEmpty() && !langs.contains(c.lang)) || (decade && !decades.isEmpty() && !decades.contains(decade));
    };

    QVector<Row> rows;
    QHash<QString, QString> reasons;
    QSet<QString> love;
    for (const QString kind : {QStringLiteral("movie"), QStringLiteral("series")}) {
        Row top{kind, tr("Top picks for you"), {}};
        for (const Cand &c : std::as_const(all)) {
            if (c.kind != kind) continue;
            const QString why = reasonOf(*run, c);
            reasons.insert(kind + QLatin1Char(':') + c.id, why);
            if (top.picks.size() < 24) top.picks.append({c.id, why});
        }
        rows.append(top);
        // A row for each of the three strongest seeds.
        int seedRows = 0;
        for (const Seed &s : std::as_const(run->seeds)) {
            if (seedRows >= 3) break;
            Row r{kind, {}, {}};
            r.label = s.verb == QLatin1String("loved") ? tr("Because you loved %1").arg(s.title)
                    : s.verb == QLatin1String("liked") ? tr("Because you liked %1").arg(s.title)
                    : s.verb == QLatin1String("finished") ? tr("Because you finished %1").arg(s.title)
                                                          : tr("Because you watched %1").arg(s.title);
            for (const Cand &c : std::as_const(all))
                if (c.kind == kind && c.because.contains(s.title)) r.picks.append({c.id, reasons.value(kind + QLatin1Char(':') + c.id)});
            if (r.picks.size() >= 3) { rows.append(r); ++seedRows; }
        }
        // A row for each thread.
        for (const int t : std::as_const(run->threads)) {
            Row r{kind, capitalized(run->threadName.value(t)), {}};
            const QString why = tr("%1, like %2").arg(capitalized(run->threadName.value(t)),
                                                      run->threadSeeds.value(t).mid(0, 2).join(tr(" and ")));
            for (const Cand &c : std::as_const(all))
                if (c.kind == kind && c.threads.contains(t)) r.picks.append({c.id, why});
            if (r.picks.size() >= 3) rows.append(r);
        }
        Row off{kind, tr("Off your usual path"), {}};
        for (const Cand &c : std::as_const(all))
            if (c.kind == kind && offPath(c) && off.picks.size() < 16)
                off.picks.append({c.id, tr("Something different: %1").arg(reasonOf(*run, c))});
        if (off.picks.size() >= 3) rows.append(off);
    }
    // We think you'll love this!: the strongest, backed by two loved or liked
    // titles (or a loved one and a thread).
    const double bar = all.isEmpty() ? 0 : qMax(1.0, all.first().score * 0.6);
    for (const Cand &c : std::as_const(all)) {
        if (love.size() >= 5 || c.score < bar) break;
        bool loved = false;
        for (auto it = c.because.cbegin(); it != c.because.cend(); ++it)
            for (const Seed &s : std::as_const(run->seeds))
                if (s.title == it.key() && s.verb == QLatin1String("loved")) loved = true;
        if (c.because.size() >= 2 || (loved && !c.threads.isEmpty())) love.insert(c.kind + QLatin1Char(':') + c.id);
    }

    m_rows = rows;
    m_reasons = reasons;
    m_love = love;
    m_byAi = false;
    m_at = QDateTime::currentSecsSinceEpoch();
    m_signature = signature();
    qInfo().noquote() << QStringLiteral("For you: %1 rows from %2 titles (%3 seeds, %4 threads)")
                             .arg(rows.size()).arg(all.size()).arg(run->seeds.size()).arg(run->threads.size());
    save();
    ++m_revision;
    emit changed();

    if (m_ai && m_ai->connected() && !all.isEmpty()) askAi(run, all.mid(0, kShortlist));
    else setBusy(false);
}

// ---- with AI -----------------------------------------------------------------------------------

void ForYou::askAi(const std::shared_ptr<Run> &run, const QVector<Cand> &shortlist)
{
    QJsonArray titles;
    for (int i = 0; i < shortlist.size(); ++i) {
        const Cand &c = shortlist[i];
        QJsonArray genres;
        for (int g : c.genres) if (!genreName(g).isEmpty()) genres.append(genreName(g));
        QJsonObject o{{"i", i}, {"kind", c.kind}, {"title", c.title}, {"why", reasonOf(*run, c)}};
        if (!c.year.isEmpty()) o.insert("year", c.year);
        if (!genres.isEmpty()) o.insert("genres", genres);
        if (!c.lang.isEmpty()) o.insert("language", c.lang);
        if (!c.about.isEmpty()) o.insert("about", c.about);
        titles.append(o);
    }
    // What was watched: titles, ratings and how far it got. Nothing else.
    QVariantList entries = m_history->entries();
    std::sort(entries.begin(), entries.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("last").toLongLong() > b.toMap().value("last").toLongLong();
    });
    QJsonArray watched;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    for (const QVariant &v : entries.mid(0, 60)) {
        const QVariantMap e = v.toMap();
        const int thumb = e.value("thumb").toInt();
        QJsonObject o{{"title", e.value("title").toString()}, {"kind", e.value("kind").toString()},
                      {"progress", qRound(e.value("progress").toDouble() * 100)},
                      {"daysAgo", int((nowMs - e.value("last").toLongLong()) / 86400000)}};
        if (e.value("year").toInt() > 0) o.insert("year", e.value("year").toInt());
        if (thumb) o.insert("rating", thumb >= 2 ? "love this" : thumb == 1 ? "like this" : "not for me");
        if (e.value("finished").toBool()) o.insert("finished", true);
        if (e.value("quit").toBool()) o.insert("stoppedEarly", true);
        watched.append(o);
    }

    const QJsonObject item{{"type", "object"}, {"additionalProperties", false}, {"required", QJsonArray{"i", "reason"}},
                           {"properties", QJsonObject{{"i", QJsonObject{{"type", "integer"}}}, {"reason", QJsonObject{{"type", "string"}}}}}};
    const QJsonObject schema{
        {"type", "object"}, {"additionalProperties", false}, {"required", QJsonArray{"rows", "offPath", "love"}},
        {"properties", QJsonObject{
            {"rows", QJsonObject{{"type", "array"}, {"items", QJsonObject{
                {"type", "object"}, {"additionalProperties", false}, {"required", QJsonArray{"name", "kind", "items"}},
                {"properties", QJsonObject{{"name", QJsonObject{{"type", "string"}}},
                                           {"kind", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"movie", "series"}}}},
                                           {"items", QJsonObject{{"type", "array"}, {"items", item}}}}}}}}},
            {"offPath", QJsonObject{{"type", "array"}, {"items", item}}},
            {"love", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}}}}}};
    const QString instructions = QStringLiteral(
        "You recommend movies and series for one person in a TV app, choosing only from the shortlist given "
        "(\"titles\", each with an index i). \"watched\" is what they watched: their rating (love this, like this, "
        "not for me), whether they finished it or stopped early, and how many days ago. Recent viewing counts most; "
        "steer away from what resembles titles rated not for me or stopped early.\n"
        "Make 3 to 6 rows for movies and 3 to 6 for series (fewer if the shortlist is small), each with 6 to 20 titles, "
        "best first. Name each row after a thread or a tone the person likes, never a plain genre: for example "
        "\"Because you finished <title>\", \"Slow-burn mysteries in small towns\", \"Found family in space\". "
        "Row names at most 45 characters. A title may be in more than one row.\n"
        "For each title give a reason of at most 90 characters that names what it shares with something they "
        "watched (\"Same quiet dread as <title>\"), never a match percentage.\n"
        "\"offPath\": up to 12 titles from genres, countries, languages or decades they rarely watch that still share "
        "a thread with what they love, each with its reason.\n"
        "\"love\": the indexes of up to 5 titles you're most sure they'll love.\n"
        "Write in the language of the language code \"%1\".").arg(QLocale().name().left(2));
    const QJsonObject input{{"titles", titles}, {"watched", watched}};

    QPointer<ForYou> self(this);
    const int generation = run->generation;
    m_ai->ask(instructions, input, schema, [self, generation, shortlist](const QJsonObject &answer, const QString &error) {
        if (!self || generation != self->m_generation) return;
        self->setBusy(false);
        if (!error.isEmpty()) {
            qWarning().noquote() << "For you: the AI didn't rank them, Relay's own rows stay:" << error.left(200);
            return;
        }
        // Every answer checked against the shortlist.
        auto valid = [&](const QJsonValue &v, const QString &kind) {
            const int i = v.toObject().contains("i") ? v.toObject().value("i").toInt(-1) : v.toInt(-1);
            return i >= 0 && i < shortlist.size() && (kind.isEmpty() || shortlist[i].kind == kind) ? i : -1;
        };
        auto reasonText = [](const QJsonValue &v) {
            return v.toObject().value("reason").toString().simplified().left(120);
        };
        QVector<Row> rows;
        QHash<QString, QString> reasons;
        int dropped = 0;
        for (const QJsonValue &rv : answer.value("rows").toArray()) {
            const QJsonObject r = rv.toObject();
            const QString kind = r.value("kind").toString();
            if (kind != QLatin1String("movie") && kind != QLatin1String("series")) continue;
            Row row{kind, r.value("name").toString().simplified().left(60), {}};
            QSet<int> in;
            for (const QJsonValue &v : r.value("items").toArray()) {
                const int i = valid(v, kind);
                if (i < 0) { ++dropped; continue; }
                if (in.contains(i)) continue;
                in.insert(i);
                const QString why = reasonText(v);
                row.picks.append({shortlist[i].id, why});
                const QString key = kind + QLatin1Char(':') + shortlist[i].id;
                if (!reasons.contains(key) && !why.isEmpty()) reasons.insert(key, why);
            }
            if (row.picks.size() >= 3 && !row.label.isEmpty()) rows.append(row);
        }
        for (const QString kind : {QStringLiteral("movie"), QStringLiteral("series")}) {
            Row off{kind, tr("Off your usual path"), {}};
            for (const QJsonValue &v : answer.value("offPath").toArray()) {
                const int i = valid(v, kind);
                if (i < 0) continue;
                const QString why = reasonText(v);
                off.picks.append({shortlist[i].id, why});
                const QString key = kind + QLatin1Char(':') + shortlist[i].id;
                if (!reasons.contains(key) && !why.isEmpty()) reasons.insert(key, why);
            }
            if (off.picks.size() >= 3) rows.append(off);
        }
        if (rows.isEmpty()) {
            qWarning().noquote() << "For you: the AI's answer had no usable rows, Relay's own rows stay";
            return;
        }
        QSet<QString> love;
        for (const QJsonValue &v : answer.value("love").toArray()) {
            const int i = valid(v, QString());
            if (i >= 0 && love.size() < 5) love.insert(shortlist[i].kind + QLatin1Char(':') + shortlist[i].id);
        }
        // Titles the AI left without a reason keep Relay's.
        for (auto it = self->m_reasons.cbegin(); it != self->m_reasons.cend(); ++it)
            if (!reasons.contains(it.key())) reasons.insert(it.key(), it.value());
        self->m_rows = rows;
        self->m_reasons = reasons;
        self->m_love = love;
        self->m_byAi = true;
        qInfo().noquote() << QStringLiteral("For you: the AI made %1 rows (%2 answers not on the shortlist dropped)")
                                 .arg(rows.size()).arg(dropped);
        self->save();
        ++self->m_revision;
        emit self->changed();
    });
}
