#include "Tmdb.h"
#include "../models/Parallel.h"

#include "VodParser.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QtConcurrent>
#include <QtDebug>

#include <algorithm>
#include <limits>

// The YouTube trailer among TMDB's videos: an official trailer first, then
// any trailer, then a teaser.
// The title's logo (a transparent PNG of its name, as on the poster): in the
// viewer's language, else English, else one without words; the best voted.
QString TmdbClient::logoPath(const QJsonArray &logos)
{
    const QString lang = languageCode();
    QString best;
    int bestRank = -1;
    double bestVotes = -1;
    for (const QJsonValue &v : logos) {
        const QJsonObject l = v.toObject();
        const QString path = l.value(QLatin1String("file_path")).toString();
        if (!path.endsWith(QLatin1String(".png"), Qt::CaseInsensitive)) continue;   // SVGs need more than Qt has here
        const QString iso = l.value(QLatin1String("iso_639_1")).toString();
        const int rank = iso == lang ? 3 : iso == QLatin1String("en") ? 2 : iso.isEmpty() ? 1 : 0;
        if (rank == 0) continue;
        const double votes = l.value(QLatin1String("vote_average")).toDouble();
        if (rank > bestRank || (rank == bestRank && votes > bestVotes)) { best = path; bestRank = rank; bestVotes = votes; }
    }
    return best;
}

// The age rating where the viewer is (else the US one): PG-13, TV-MA, 12…
QString TmdbClient::certification(const QJsonObject &o, bool tv)
{
    const QString here = QLocale::territoryToCode(QLocale::system().territory());
    QString found, us;
    if (tv) {
        for (const QJsonValue &v : o.value(QLatin1String("content_ratings")).toObject().value(QLatin1String("results")).toArray()) {
            const QJsonObject r = v.toObject();
            const QString c = r.value(QLatin1String("iso_3166_1")).toString(), rating = r.value(QLatin1String("rating")).toString();
            if (rating.isEmpty()) continue;
            if (c == here) found = rating;
            if (c == QLatin1String("US")) us = rating;
        }
    } else {
        for (const QJsonValue &v : o.value(QLatin1String("release_dates")).toObject().value(QLatin1String("results")).toArray()) {
            const QJsonObject r = v.toObject();
            const QString c = r.value(QLatin1String("iso_3166_1")).toString();
            for (const QJsonValue &d : r.value(QLatin1String("release_dates")).toArray()) {
                const QString rating = d.toObject().value(QLatin1String("certification")).toString().trimmed();
                if (rating.isEmpty()) continue;
                if (c == here && found.isEmpty()) found = rating;
                if (c == QLatin1String("US") && us.isEmpty()) us = rating;
            }
        }
    }
    return found.isEmpty() ? us : found;
}

QString TmdbClient::trailerKey(const QJsonArray &videos)
{
    int best = -1;
    QString key;
    for (const QJsonValue &v : videos) {
        const QJsonObject o = v.toObject();
        if (o.value(QLatin1String("site")).toString() != QLatin1String("YouTube")) continue;
        const QString type = o.value(QLatin1String("type")).toString();
        const int score = (type == QLatin1String("Trailer") ? 4 : type == QLatin1String("Teaser") ? 1 : 0)
                        + (o.value(QLatin1String("official")).toBool() ? 2 : 0);
        if (score > best && score > 0) { best = score; key = o.value(QLatin1String("key")).toString(); }
    }
    return key;
}

namespace {
constexpr int kParallel = 4;
constexpr qint64 kFoundDays = 30, kMissingDays = 7;

QString fold(const QString &s)
{
    QString out;
    for (const QChar c : s.normalized(QString::NormalizationForm_KD))
        if (c.isLetterOrNumber()) out += c.toLower();
    return out;
}

QString yearOfDate(const QString &date) { return date.left(4).toInt() > 1800 ? date.left(4) : QString(); }
} // namespace

TmdbClient::TmdbClient(const QString &cacheDir, QObject *parent)
    : QObject(parent), m_net(new QNetworkAccessManager(this))
{
    m_language = QLocale().name().replace(QLatin1Char('_'), QLatin1Char('-'));
    if (m_language == QLatin1String("C")) m_language = QStringLiteral("en-US");
    QDir().mkpath(cacheDir);
    const QString base = cacheDir + QStringLiteral("/tmdb-") + m_language;
    m_cacheFile = base + QStringLiteral(".cache");
    // Relay 0.8 and earlier kept one large JSON file. It is only a cache, and reading it
    // takes the memory this change is about, so it goes.
    QFile::remove(base + QStringLiteral(".json"));
    QTimer::singleShot(0, this, [this] {
        if (!m_onlyWhenAsked) startLoad();
    });
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(4000);
    connect(&m_saveTimer, &QTimer::timeout, this, &TmdbClient::save);
}

void TmdbClient::startLoad()
{
    if (m_loadStarted) return;
    m_loadStarted = true;
    m_load = QtConcurrent::run([file = m_cacheFile] {
        QHash<QString, Entry> cache;
        QFile f(file);
        if (!f.open(QIODevice::ReadOnly)) return cache;
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        while (!f.atEnd()) {   // one answer a line: key, a tab, its JSON
            QByteArray line = f.readLine();
            if (line.endsWith('\n')) line.chop(1);
            const qsizetype tab = line.indexOf('\t');
            if (tab <= 0) continue;
            const QByteArray json = line.mid(tab + 1);
            const QJsonObject o = QJsonDocument::fromJson(json).object();
            const qint64 at = qint64(o.value(QLatin1String("t")).toDouble());
            const bool missing = o.value(QLatin1String("none")).toBool();
            if (now - at < (missing ? kMissingDays : kFoundDays) * 86400)
                cache.insert(QString::fromUtf8(line.left(tab)), {at, qCompress(json, 6)});
        }
        trim(cache);
        return cache;
    });
    m_load.then(this, [this](const QHash<QString, Entry> &) { ensureCache(); });
}

TmdbClient::~TmdbClient()
{
    m_saving.waitForFinished();
    if (m_saveTimer.isActive()) save();
    m_saving.waitForFinished();
    letGo(std::move(m_cache));   // thousands of answers: not freed on the screen's thread
}

void TmdbClient::ensureCache()
{
    if (m_cacheReady) return;
    startLoad();
    m_cacheReady = true;
    QHash<QString, Entry> saved = m_load.result();   // waits only if it isn't read yet
    for (auto it = m_cache.constBegin(); it != m_cache.constEnd(); ++it) saved.insert(it.key(), it.value());   // newer
    m_cache = std::move(saved);
    m_load = {};   // let go of the future's own copy
}

void TmdbClient::trim(QHash<QString, Entry> &cache)
{
    qint64 bytes = 0;
    for (const Entry &e : std::as_const(cache)) bytes += e.packed.size();
    if (cache.size() <= kMaxCached && bytes <= kMaxCachedBytes) return;
    QVector<QPair<qint64, QString>> byAge;
    byAge.reserve(cache.size());
    for (auto it = cache.constBegin(); it != cache.constEnd(); ++it) byAge.append({it->at, it.key()});
    std::sort(byAge.begin(), byAge.end());
    // Down to nine tenths, so this isn't done again at every answer.
    for (qsizetype i = 0; i < byAge.size()
         && (cache.size() > kMaxCached * 9 / 10 || bytes > kMaxCachedBytes * 9 / 10); ++i) {
        bytes -= cache.value(byAge[i].second).packed.size();
        cache.remove(byAge[i].second);
    }
}

QString TmdbClient::apiBase()
{
    const QString env = qEnvironmentVariable("RELAY_TMDB_URL");
    return env.isEmpty() ? QStringLiteral("https://api.themoviedb.org/3") : env;
}

QString TmdbClient::imageBase()
{
    const QString env = qEnvironmentVariable("RELAY_TMDB_IMAGE_URL");
    return env.isEmpty() ? QStringLiteral("https://image.tmdb.org/t/p/") : env;
}

QString TmdbClient::imageAtWidth(const QString &url, int width)
{
    if (width <= 0) return url;
    // https://image.tmdb.org/t/p/<size>/<file>
    static const QRegularExpression address(
        QStringLiteral("^(https?://image\\.tmdb\\.org/t/p/)([^/]+)(/[^/?#]+\\.(?:jpe?g|png|webp))$"),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch m = address.match(url);
    if (!m.hasMatch()) return url;
    const QString size = m.captured(2);
    QString smaller;

    // TMDB's own pages use poster sizes cut to 2:3, "w600_and_h900_bestv2"
    // and its smaller twins; providers copy the largest.
    static const QRegularExpression cut(QStringLiteral("^w(\\d+)_and_h(\\d+)_(bestv2|face)$"));
    const QRegularExpressionMatch c = cut.match(size);
    if (c.hasMatch()) {
        static const int twins[][2] = {{220, 330}, {300, 450}, {600, 900}};
        const int w = c.captured(1).toInt(), h = c.captured(2).toInt();
        bool known = false;
        for (const auto &t : twins) known = known || (t[0] == w && t[1] == h);
        if (!known) return url;
        for (const auto &t : twins) {
            if (t[0] < width) continue;
            if (t[0] < w) smaller = QStringLiteral("w%1_and_h%2_%3").arg(t[0]).arg(t[1]).arg(c.captured(3));
            break;
        }
    } else {
        // Plain widths ("w780", or "original"): the next that covers `width`.
        static const QRegularExpression plain(QStringLiteral("^w(\\d+)$"));
        const QRegularExpressionMatch p = plain.match(size);
        if (!p.hasMatch() && size != QLatin1String("original")) return url;
        const int w = p.hasMatch() ? p.captured(1).toInt() : std::numeric_limits<int>::max();
        for (const int candidate : {185, 342, 500, 780, 1280}) {
            if (candidate < width) continue;
            if (candidate < w) smaller = QStringLiteral("w%1").arg(candidate);
            break;
        }
    }
    return smaller.isEmpty() ? url : m.captured(1) + smaller + m.captured(3);
}

void TmdbClient::setKey(const QString &key)
{
    const QString k = key.trimmed();
    if (k == m_key) return;
    m_key = k;
    m_rejected = false;
    if (m_told && k.isEmpty()) { m_told = false; emit keyAccepted(); }   // no key, nothing to refuse
}

// ---- titles ---------------------------------------------------------------------------------

// "EN", "4K-NF", "EXYU": what providers put before a name. Any other capitals
// before ":" or "-" are the title's own ("TRON: Legacy").
static bool providerTag(const QString &word)
{
    static const QSet<QString> tags{
        QStringLiteral("4K"), QStringLiteral("UHD"), QStringLiteral("FHD"), QStringLiteral("VOD"), QStringLiteral("ENG"),
        QStringLiteral("FRE"), QStringLiteral("GER"), QStringLiteral("ARA"), QStringLiteral("SPA"), QStringLiteral("ITA"),
        QStringLiteral("POR"), QStringLiteral("LAT"), QStringLiteral("MUL"), QStringLiteral("SIN"), QStringLiteral("SOM"),
        QStringLiteral("EAR"), QStringLiteral("EXYU"), QStringLiteral("WWE"), QStringLiteral("AMZ"), QStringLiteral("AMZN"),
        QStringLiteral("DSNP"), QStringLiteral("NETFLIX")};
    static const QRegularExpression joints(QStringLiteral("[-+]"));
    const QStringList pieces = word.split(joints, Qt::SkipEmptyParts);
    return std::all_of(pieces.begin(), pieces.end(), [](const QString &p) {
        return tags.contains(p) || (p.size() == 2 && p[0].isLetter() && p[1].isLetter());
    });
}

TmdbClient::Query TmdbClient::clean(const QString &titleIn, const QString &yearIn)
{
    QString t = titleIn;
    // Provider prefixes: "EN - ", "|EN| ", "[EN] ", "VOD: ", "4K-NF: ".
    static const QRegularExpression prefix(QStringLiteral(
        "^\\s*(?:\\[[^\\]]{1,12}\\]|\\|[^|]{1,12}\\||([A-Z0-9][A-Z0-9+-]{1,7})\\s*(-|:|\\|)\\s+)"));
    for (int i = 0; i < 3; ++i) {
        const QRegularExpressionMatch m = prefix.match(t);
        if (!m.hasMatch()) break;
        if (!m.captured(1).isEmpty() && m.captured(2) != QLatin1String("|")) {
            if (!providerTag(m.captured(1))) break;
            // "UP - 2009" is Up: nothing but its year follows. ("EN - 1917" of
            // 2019 is 1917.)
            static const QRegularExpression onlyYear(QStringLiteral(
                "^\\s*((?:19|20)\\d{2})\\s*(?:[\\(\\[]\\s*((?:19|20)\\d{2})\\s*[\\)\\]])?\\s*$"));
            const QRegularExpressionMatch rest = onlyYear.match(t.mid(m.capturedLength()));
            if (rest.hasMatch()) {
                const QString known = yearIn.isEmpty() ? rest.captured(2) : yearIn.left(4);
                if (known.isEmpty() || known == rest.captured(1)) break;
            }
        }
        t = t.mid(m.capturedLength());
    }
    QString year = yearIn.left(4);
    static const QRegularExpression bracketYear(QStringLiteral("[\\(\\[]\\s*((?:19|20)\\d{2})\\s*[\\)\\]]"));
    const QRegularExpressionMatch by = bracketYear.match(t);
    if (by.hasMatch() && year.isEmpty()) year = by.captured(1);
    static const QRegularExpression brackets(QStringLiteral("[\\(\\[\\{][^\\)\\]\\}]*[\\)\\]\\}]"));
    t.remove(brackets);
    // Scene-style names use dots or underscores for spaces.
    if (!t.contains(QLatin1Char(' ')) && (t.count(QLatin1Char('.')) >= 2 || t.contains(QLatin1Char('_'))))
        t.replace(QLatin1Char('.'), QLatin1Char(' ')).replace(QLatin1Char('_'), QLatin1Char(' '));
    static const QRegularExpression quality(QStringLiteral(
        "(?:^|\\s)(?:4K|UHD|FHD|HD|SD|HDR|HDR10|DV|1080p|720p|2160p|480p|HEVC|H\\.?26[45]|x26[45]|MULTI|VOSTFR|VOST|"
        "SUBS?|DUB(?:BED)?|LATINO|CAM|HDCAM|TS|WEB-?DL|WEB-?Rip|BluRay|BRRip|DVDRip|REMUX|10bit|ATMOS)(?=\\s|$)"),
        QRegularExpression::CaseInsensitiveOption);
    for (int i = 0; i < 4 && t.contains(quality); ++i) t.replace(quality, QStringLiteral(" "));
    t = t.simplified();
    static const QRegularExpression edges(QStringLiteral("^[\\s\\-:|·.]+|[\\s\\-:|·.]+$"));
    t.remove(edges);
    // A year at the end ("Arrival 2016") — or a number that belongs to the
    // title ("Blade Runner 2049"): keep both spellings.
    QString withNumber;
    static const QRegularExpression trailingYear(QStringLiteral("(?:^|\\s|-)((?:19|20)\\d{2})$"));
    const QRegularExpressionMatch ty = trailingYear.match(t);
    if (ty.hasMatch() && ty.capturedStart() > 0) {
        withNumber = t;
        if (year.isEmpty()) year = ty.captured(1);
        t.truncate(ty.capturedStart());
        t.remove(edges);
    }
    t = t.simplified();
    Query q{t.isEmpty() ? titleIn.trimmed() : t, year.toInt() > 1800 ? year : QString(), withNumber};
    return q;
}

int TmdbClient::bestMatch(const QJsonObject &answer, const Query &q, bool tv)
{
    const QJsonArray results = answer.value(QLatin1String("results")).toArray();
    if (results.isEmpty()) return -1;
    const QString want = fold(q.title);
    int sameTitle = -1;
    for (int i = 0; i < results.size(); ++i) {
        const QJsonObject r = results[i].toObject();
        const QString title = r.value(QLatin1String(tv ? "name" : "title")).toString();
        const QString original = r.value(QLatin1String(tv ? "original_name" : "original_title")).toString();
        if (fold(title) != want && fold(original) != want) continue;
        const int year = yearOfDate(r.value(QLatin1String(tv ? "first_air_date" : "release_date")).toString()).toInt();
        if (!q.year.isEmpty() && qAbs(year - q.year.toInt()) <= 1) return i;
        if (sameTitle < 0) sameTitle = i;
    }
    return sameTitle >= 0 ? sameTitle : 0;
}

// ---- network --------------------------------------------------------------------------------

void TmdbClient::get(const QString &path, QUrlQuery query, QObject *context,
                     std::function<void(int, const QJsonObject &)> done)
{
    if (!m_key.startsWith(QLatin1String("eyJ"))) query.addQueryItem(QStringLiteral("api_key"), m_key);
    if (!query.hasQueryItem(QStringLiteral("language"))) query.addQueryItem(QStringLiteral("language"), m_language);
    m_queue.append({path, query, m_key, context, std::move(done)});
    pump();
}

void TmdbClient::pump()
{
    while (m_running < kParallel && !m_queue.isEmpty()) {
        Pending p = m_queue.takeFirst();
        if (!p.context) continue;
        QUrl url(apiBase() + p.path);
        url.setQuery(p.query);
        QNetworkRequest req(url);
        if (p.key.startsWith(QLatin1String("eyJ"))) req.setRawHeader("Authorization", "Bearer " + p.key.toUtf8());
        req.setRawHeader("Accept", "application/json");
        req.setTransferTimeout(20000);
        ++m_running;
        QNetworkReply *reply = m_net->get(req);
        connect(reply, &QNetworkReply::finished, this, [this, reply, p] {
            reply->deleteLater();
            --m_running;
            const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QJsonObject body = QJsonDocument::fromJson(reply->readAll()).object();
            if (http == 401 && !m_rejected && p.key == m_key) {
                m_rejected = true;
                qWarning().noquote() << "TMDB: the key was refused";
                m_told = true;
                emit keyRejected();
            } else if (http == 200 && m_told && p.key == m_key) {
                m_told = false;
                emit keyAccepted();
            }
            if (p.context) p.done(http, body);
            pump();
        });
    }
}

QJsonObject TmdbClient::cached(const QString &key, bool *found)
{
    ensureCache();
    const auto it = m_cache.constFind(key);
    *found = it != m_cache.constEnd();
    return *found ? QJsonDocument::fromJson(qUncompress(it->packed)).object() : QJsonObject();
}

void TmdbClient::store(const QString &key, const QJsonObject &valueIn)
{
    QJsonObject value = valueIn;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    value.insert(QStringLiteral("t"), double(now));
    ensureCache();
    m_cache.insert(key, {now, qCompress(QJsonDocument(value).toJson(QJsonDocument::Compact), 6)});
    if (m_cache.size() > kMaxCached) trim(m_cache);
    scheduleSave();
}

void TmdbClient::scheduleSave()
{
    if (!m_saveTimer.isActive()) m_saveTimer.start();
}

void TmdbClient::save()
{
    m_saveTimer.stop();
    ensureCache();
    if (m_saving.isRunning()) { scheduleSave(); return; }   // one write at a time
    trim(m_cache);
    m_saving = QtConcurrent::run([file = m_cacheFile, cache = m_cache] {
        QSaveFile f(file);
        if (!f.open(QIODevice::WriteOnly)) return;
        // Written an answer at a time, so saving doesn't build the whole cache again in memory.
        for (auto it = cache.constBegin(); it != cache.constEnd(); ++it) {
            const QByteArray key = it.key().toUtf8();
            if (key.contains('\t') || key.contains('\n')) continue;
            f.write(key + '\t' + qUncompress(it->packed) + '\n');
        }
        f.commit();
    });
}

QVariantMap TmdbClient::infoFromSearch(const QJsonObject &r, bool tv) const
{
    QVariantMap info;
    info.insert(QStringLiteral("id"), r.value(QLatin1String("id")).toInt());
    const QString poster = r.value(QLatin1String("poster_path")).toString();
    if (!poster.isEmpty()) info.insert(QStringLiteral("poster"), imageBase() + QStringLiteral("w342") + poster);
    const QString backdrop = r.value(QLatin1String("backdrop_path")).toString();
    if (!backdrop.isEmpty()) info.insert(QStringLiteral("backdrop"), imageBase() + QStringLiteral("w1280") + backdrop);
    info.insert(QStringLiteral("year"), yearOfDate(r.value(QLatin1String(tv ? "first_air_date" : "release_date")).toString()));
    info.insert(QStringLiteral("rating"), r.value(QLatin1String("vote_average")).toDouble());
    info.insert(QStringLiteral("plot"), r.value(QLatin1String("overview")).toString());
    info.insert(QStringLiteral("tmdbTitle"), r.value(QLatin1String(tv ? "name" : "title")).toString());
    return info;
}

// ---- lookups -------------------------------------------------------------------------------

void TmdbClient::lookup(const QString &kind, const QString &title, const QString &year, QObject *context,
                        std::function<void(const QVariantMap &)> done, bool keep)
{
    if (!active() || title.trimmed().isEmpty()) { done({}); return; }
    const bool tv = kind != QLatin1String("movie");
    const Query q = clean(title, year);
    const QString key = QStringLiteral("search|%1|%2|%3").arg(tv ? QStringLiteral("tv") : QStringLiteral("movie"), fold(q.title), q.year);
    bool found = false;
    const QJsonObject hit = cached(key, &found);
    if (found) {
        done(hit.value(QLatin1String("none")).toBool() ? QVariantMap() : hit.value(QLatin1String("info")).toObject().toVariantMap());
        return;
    }
    // The same title asked for twice at once: one request.
    QPointer<QObject> ctx(context);
    auto &waiting = m_waiting[key];
    waiting.append([ctx, done](const QVariantMap &info) { if (ctx) done(info); });
    if (waiting.size() > 1) return;

    auto finish = [this, key, keep](const QVariantMap &info, bool remember) {
        if (remember && keep) {
            if (info.isEmpty()) store(key, QJsonObject{{"none", true}});
            else store(key, QJsonObject{{"info", QJsonObject::fromVariantMap(info)}});
        }
        const auto callbacks = m_waiting.take(key);
        for (const auto &cb : callbacks) cb(info);
    };
    // Tries: title + year, the title with its number (no year), the title alone.
    auto search = std::make_shared<std::function<void(int)>>();
    *search = [=](int attempt) {
        if (attempt == 1 && q.withNumber.isEmpty()) attempt = 2;
        if (attempt == 0 && q.year.isEmpty()) attempt = q.withNumber.isEmpty() ? 2 : 1;
        const bool withYear = attempt == 0;
        const Query asked{attempt == 1 ? q.withNumber : q.title, withYear ? q.year : QString(), QString()};
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("query"), asked.title);
        if (withYear) query.addQueryItem(tv ? QStringLiteral("first_air_date_year") : QStringLiteral("year"), q.year);
        query.addQueryItem(QStringLiteral("include_adult"), QStringLiteral("false"));
        get(tv ? QStringLiteral("/search/tv") : QStringLiteral("/search/movie"), query, this,
            [=](int http, const QJsonObject &body) {
                if (http != 200) { finish({}, http == 404); return; }   // try again next time
                const int best = bestMatch(body, asked, tv);
                if (best < 0 && attempt < 2) { (*search)(attempt + 1); return; }   // the playlist's year may be off
                finish(best < 0 ? QVariantMap() : infoFromSearch(body.value(QLatin1String("results")).toArray()[best].toObject(), tv), true);
            });
    };
    (*search)(0);
}

void TmdbClient::fetch(const QString &path, const QUrlQuery &query, QObject *context,
                       std::function<void(const QJsonObject &)> done)
{
    if (!active()) { done({}); return; }
    const QString key = QStringLiteral("get|") + path + QLatin1Char('?') + query.toString();
    bool found = false;
    const QJsonObject hit = cached(key, &found);
    if (found) { done(hit.value(QLatin1String("body")).toObject()); return; }
    QPointer<QObject> ctx(context);
    get(path, query, this, [this, key, ctx, done](int http, const QJsonObject &body) {
        if (http == 200) store(key, QJsonObject{{"body", body}});
        if (ctx) done(http == 200 ? body : QJsonObject());
    });
}

void TmdbClient::fetchFresh(const QString &path, const QUrlQuery &query, QObject *context,
                            std::function<void(int, const QJsonObject &)> done)
{
    if (!active()) { done(0, {}); return; }
    get(path, query, context, std::move(done));
}

void TmdbClient::certificationOf(const QString &kind, const QString &title, const QString &year, QObject *context,
                                 std::function<void(bool, const QString &)> done)
{
    QPointer<QObject> ctx(context);
    if (!active()) { done(false, QString()); return; }
    const QString asked = clean(title, year).title;
    lookup(kind, title, year, this, [this, kind, asked, ctx, done](const QVariantMap &info) {
        if (!ctx) return;
        const int id = info.value(QStringLiteral("id")).toInt();
        // Nothing found says nothing: it isn't kept, and the search has its own memory.
        if (id <= 0) { done(false, QString()); return; }
        // The search falls back to its first result: another film's rating
        // must never stand for this one.
        if (fold(info.value(QStringLiteral("tmdbTitle")).toString()) != fold(asked)) { done(true, QString()); return; }
        if (ctx) certificationById(kind, id, ctx, done);
    }, false);
}

void TmdbClient::certificationById(const QString &kind, int id, QObject *context,
                                   std::function<void(bool, const QString &)> done)
{
    QPointer<QObject> ctx(context);
    if (!active()) { done(false, QString()); return; }
    const bool tv = kind != QLatin1String("movie");
    const QString path = QStringLiteral("/%1/%2/%3").arg(tv ? QStringLiteral("tv") : QStringLiteral("movie")).arg(id)
                             .arg(tv ? QStringLiteral("content_ratings") : QStringLiteral("release_dates"));
    get(path, QUrlQuery(), this, [tv, ctx, done](int http, const QJsonObject &body) {
        if (!ctx) return;
        const QJsonObject all{{tv ? QStringLiteral("content_ratings") : QStringLiteral("release_dates"), body}};
        // An id TMDB doesn't have is an answer too: no rating.
        done(http == 200 || http == 404, http == 200 ? certification(all, tv) : QString());
    });
}

void TmdbClient::details(const QString &kind, const QString &title, const QString &year, const QList<int> &seasons,
                         QObject *context, std::function<void(const QVariantMap &)> done)
{
    QPointer<QObject> ctx(context);
    lookup(kind, title, year, this, [=](const QVariantMap &base) {
        if (!ctx) return;
        const int id = base.value(QStringLiteral("id")).toInt();
        if (base.isEmpty() || id <= 0) { done(base); return; }
        const bool tv = kind != QLatin1String("movie");
        const QString type = tv ? QStringLiteral("tv") : QStringLiteral("movie");

        struct State { QVariantMap out; QVariantMap episodes; int left = 0; };
        auto st = std::make_shared<State>();
        st->out = base;
        auto oneDone = [=] {
            if (--st->left > 0 || !ctx) return;
            if (!st->episodes.isEmpty()) st->out.insert(QStringLiteral("episodes"), st->episodes);
            done(st->out);
        };
        auto applyFull = [=](const QJsonObject &o) {
            QStringList genres;
            for (const QJsonValue &g : o.value(QLatin1String("genres")).toArray())
                genres << g.toObject().value(QLatin1String("name")).toString();
            if (!genres.isEmpty()) st->out.insert(QStringLiteral("genre"), genres.join(QStringLiteral(", ")));
            const QString trailer = trailerKey(o.value(QLatin1String("videos")).toObject().value(QLatin1String("results")).toArray());
            if (!trailer.isEmpty()) st->out.insert(QStringLiteral("trailer"), trailer);
            const QJsonObject credits = o.value(QLatin1String("credits")).toObject();
            QStringList cast;
            for (const QJsonValue &c : credits.value(QLatin1String("cast")).toArray()) {
                cast << c.toObject().value(QLatin1String("name")).toString();
                if (cast.size() == 6) break;
            }
            if (!cast.isEmpty()) st->out.insert(QStringLiteral("cast"), cast.join(QStringLiteral(", ")));
            QStringList directors;
            for (const QJsonValue &c : credits.value(QLatin1String("crew")).toArray())
                if (c.toObject().value(QLatin1String("job")).toString() == QLatin1String("Director"))
                    directors << c.toObject().value(QLatin1String("name")).toString();
            for (const QJsonValue &c : o.value(QLatin1String("created_by")).toArray())
                directors << c.toObject().value(QLatin1String("name")).toString();
            directors.removeDuplicates();
            if (!directors.isEmpty()) st->out.insert(QStringLiteral("director"), directors.mid(0, 3).join(QStringLiteral(", ")));
            int minutes = o.value(QLatin1String("runtime")).toInt();
            if (minutes <= 0) {
                const QJsonArray runs = o.value(QLatin1String("episode_run_time")).toArray();
                if (!runs.isEmpty()) minutes = runs.first().toInt();
            }
            // Writers (Writing department), the age rating, and the title's logo.
            QStringList writers;
            for (const QJsonValue &c : credits.value(QLatin1String("crew")).toArray())
                if (c.toObject().value(QLatin1String("department")).toString() == QLatin1String("Writing"))
                    writers << c.toObject().value(QLatin1String("name")).toString();
            writers.removeDuplicates();
            if (!writers.isEmpty()) st->out.insert(QStringLiteral("writer"), writers.mid(0, 4).join(QStringLiteral(", ")));
            const QString cert = certification(o, tv);
            if (!cert.isEmpty()) st->out.insert(QStringLiteral("certification"), cert);
            const QString logo = logoPath(o.value(QLatin1String("images")).toObject().value(QLatin1String("logos")).toArray());
            if (!logo.isEmpty()) st->out.insert(QStringLiteral("logo"), imageBase() + QStringLiteral("w500") + logo);
            if (minutes > 0)
                st->out.insert(QStringLiteral("duration"), minutes >= 60 ? QStringLiteral("%1 h %2 min").arg(minutes / 60).arg(minutes % 60)
                                                                         : QStringLiteral("%1 min").arg(minutes));
        };
        auto fetch = [=](const QString &cacheKey, const QString &path, QUrlQuery query,
                         std::function<void(const QJsonObject &)> use) {
            ensureCache();
            if (const auto it = m_cache.constFind(cacheKey); it != m_cache.constEnd()) {
                // Unpacked away from the screen: a long series has dozens of
                // saved seasons, and together they held a TV up for a second.
                QtConcurrent::run([packed = it->packed] { return QJsonDocument::fromJson(qUncompress(packed)).object(); })
                    .then(this, [=](const QJsonObject &hit) { use(hit.value(QLatin1String("data")).toObject()); oneDone(); });
                return;
            }
            get(path, query, this, [=](int http, const QJsonObject &body) {
                if (http == 200) {
                    store(cacheKey, QJsonObject{{"data", body}});
                    use(body);
                }
                oneDone();
            });
        };

        st->left = 1 + (tv ? int(seasons.size()) : 0);
        QUrlQuery withCredits;
        withCredits.addQueryItem(QStringLiteral("append_to_response"),
                                 tv ? QStringLiteral("credits,videos,images,content_ratings") : QStringLiteral("credits,videos,images,release_dates"));
        withCredits.addQueryItem(QStringLiteral("include_image_language"), languageCode() + QStringLiteral(",en,null"));
        fetch(QStringLiteral("%1|%2|2").arg(type).arg(id), QStringLiteral("/%1/%2").arg(type).arg(id), withCredits, applyFull);
        if (!tv) return;
        for (int season : seasons) {
            fetch(QStringLiteral("season|%1|%2").arg(id).arg(season), QStringLiteral("/tv/%1/season/%2").arg(id).arg(season), {},
                  [=](const QJsonObject &o) {
                for (const QJsonValue &v : o.value(QLatin1String("episodes")).toArray()) {
                    const QJsonObject e = v.toObject();
                    const QString still = e.value(QLatin1String("still_path")).toString();
                    st->episodes.insert(QStringLiteral("%1:%2").arg(season).arg(e.value(QLatin1String("episode_number")).toInt()),
                                        QVariantMap{{QStringLiteral("title"), e.value(QLatin1String("name")).toString()},
                                                    {QStringLiteral("plot"), e.value(QLatin1String("overview")).toString()},
                                                    {QStringLiteral("still"), still.isEmpty() ? QString() : imageBase() + QStringLiteral("w300") + still}});
                }
            });
        }
    });
}

void TmdbClient::check(const QString &key, QObject *context, std::function<void(bool, const QString &)> done)
{
    const QString previous = m_key;
    const bool wasRejected = m_rejected;
    m_key = key.trimmed();
    m_rejected = false;
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("query"), QStringLiteral("Casablanca"));
    get(QStringLiteral("/search/movie"), q, context, [=](int http, const QJsonObject &) {
        if (http == 200) done(true, tr("The key works."));
        else if (http == 401) done(false, tr("TMDB didn't accept this key."));
        else if (http == 0) done(false, tr("Couldn't reach TMDB. Check the internet connection."));
        else done(false, tr("TMDB answered with HTTP %1.").arg(http));
    });
    m_key = previous;   // the request already has the key being tried
    m_rejected = wasRejected;
}
