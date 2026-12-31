#include "ThemeBlocks.h"

#include "Tmdb.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTimer>
#include <QUrlQuery>

namespace {
// TMDB's discover stops at 500 pages of 20 whatever the query, and the most popular
// titles come first. One list of the top 1,200 left the obscure titles out, so each
// list is read in release-year bands, the most popular titles of each band:
// 7 bands of up to 40 pages is up to 5,600 titles a list, 280 requests at most.
constexpr int kBandPages = 40;
struct Band { int from; int to; };               // release years, inclusive; 0 = open
const Band kBands[] = {{0, 1979}, {1980, 1999}, {2000, 2009}, {2010, 2014}, {2015, 2019}, {2020, 2022}, {2023, 0}};
constexpr int kBandCount = int(sizeof(kBands) / sizeof(kBands[0]));
constexpr qint64 kWeek = 7LL * 24 * 3600;
constexpr int kFormat = 2;                       // 1: the top 1,200 of a list; 2: release-year bands

struct Theme { const char *id; const char *label; };
const Theme kThemes[] = {
    {"horror", QT_TRANSLATE_NOOP("ThemeBlocks", "Horror")},
    {"violence", QT_TRANSLATE_NOOP("ThemeBlocks", "Violence")},
    {"gore", QT_TRANSLATE_NOOP("ThemeBlocks", "Gore")},
    {"war", QT_TRANSLATE_NOOP("ThemeBlocks", "War")},
    {"drugs", QT_TRANSLATE_NOOP("ThemeBlocks", "Drug use")},
    {"nudity", QT_TRANSLATE_NOOP("ThemeBlocks", "Nudity")},
};
}

ThemeBlocks::ThemeBlocks(const QString &dir, TmdbClient *tmdb, QObject *parent)
    : QObject(parent), m_dir(dir), m_tmdb(tmdb)
{
    QDir().mkpath(m_dir);
    read();
}

QVariantList ThemeBlocks::themes()
{
    QVariantList out;
    for (const Theme &t : kThemes)
        out.append(QVariantMap{{"id", QString::fromLatin1(t.id)}, {"label", label(QString::fromLatin1(t.id))}});
    return out;
}

QString ThemeBlocks::label(const QString &id)
{
    for (const Theme &t : kThemes)
        if (id == QLatin1String(t.id)) return tr(t.label);
    return id;
}

QString ThemeBlocks::plain(const QString &title)
{
    QString out;
    for (const QChar c : title)
        if (c.isLetterOrNumber()) out += c.toLower();
    return out;
}

QStringList ThemeBlocks::plainNames(const QString &title)
{
    QStringList out;
    const QString whole = plain(title);
    if (!whole.isEmpty()) out << whole;
    // Most titles have nothing to strip: no regular expression for them (this runs for every title of a catalogue).
    bool plainTitle = true;
    for (const QChar c : title)
        if (c == QLatin1Char('[') || c == QLatin1Char('(') || c == QLatin1Char('{') || c == QLatin1Char('|')
            || c == QLatin1Char('-') || c == QChar(0x2013) || c == QChar(0x2014)) { plainTitle = false; break; }
    if (plainTitle) return out;
    static const QRegularExpression tags(QStringLiteral("\\[[^\\]]*\\]|\\([^)]*\\)|\\{[^}]*\\}"));
    static const QRegularExpression separator(QStringLiteral("\\s+[-\u2013\u2014|]\\s+"));
    QString clean = title;
    clean.remove(tags);
    const QStringList parts = clean.split(separator, Qt::SkipEmptyParts);
    for (const QString &part : parts) {
        const QString p = plain(part);
        if (p.size() >= 3 && !out.contains(p)) out << p;
    }
    return out;
}

QList<ThemeBlocks::Query> ThemeBlocks::queriesOf(const QString &theme)
{
    if (theme == QLatin1String("horror")) return {{"movie", 27, {}}, {"tv", 0, QStringLiteral("horror")}};
    if (theme == QLatin1String("violence")) return {{"movie", 0, QStringLiteral("violence")}, {"tv", 0, QStringLiteral("violence")}};
    if (theme == QLatin1String("gore")) return {{"movie", 0, QStringLiteral("gore")}, {"tv", 0, QStringLiteral("gore")}};
    if (theme == QLatin1String("war")) return {{"movie", 10752, {}}, {"tv", 10768, {}}};
    if (theme == QLatin1String("drugs")) return {{"movie", 0, QStringLiteral("drug abuse")}, {"tv", 0, QStringLiteral("drug abuse")}};
    if (theme == QLatin1String("nudity")) return {{"movie", 0, QStringLiteral("nudity")}, {"tv", 0, QStringLiteral("nudity")}};
    return {};
}

void ThemeBlocks::setWanted(const QStringList &themes)
{
    m_wanted.clear();
    for (const QString &t : themes)
        if (!queriesOf(t).isEmpty() && !m_wanted.contains(t)) m_wanted << t;
    load();
}

void ThemeBlocks::load()
{
    if (!m_tmdb || !m_tmdb->active()) return;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    for (const QString &t : std::as_const(m_wanted))
        if (!m_queue.contains(t) && (!m_done.contains(t) || now - m_at.value(t) > kWeek)) m_queue << t;
    if (m_running || m_queue.isEmpty()) return;
    m_running = true;
    run(m_queue.first(), 0);   // a list read again adds to the old one, which blocks meanwhile
}

void ThemeBlocks::run(const QString &theme, int index)
{
    const QList<Query> queries = queriesOf(theme);
    if (index >= queries.size()) { finish(theme); return; }
    const Query &q = queries[index];
    if (q.keyword.isEmpty()) { page(theme, index, QString(), 0, 1); return; }
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("query"), q.keyword);
    m_tmdb->fetchFresh(QStringLiteral("/search/keyword"), query, this, [this, theme, index, q](int http, const QJsonObject &body) {
        QString id;
        for (const QJsonValue &v : body.value(QLatin1String("results")).toArray()) {
            const QJsonObject o = v.toObject();
            if (o.value(QLatin1String("name")).toString().compare(q.keyword, Qt::CaseInsensitive) == 0) {
                id = QString::number(o.value(QLatin1String("id")).toInt());
                break;
            }
        }
        if (http != 200) { m_running = false; m_queue.removeAll(theme); QTimer::singleShot(60000, this, &ThemeBlocks::load); return; }   // asked again
        if (id.isEmpty()) { run(theme, index + 1); return; }
        page(theme, index, id, 0, 1);
    });
}

void ThemeBlocks::page(const QString &theme, int index, const QString &keywordId, int band, int pageNo)
{
    const Query q = queriesOf(theme)[index];
    const bool tv = q.kind == QLatin1String("tv");
    QUrlQuery query;
    if (q.genre) query.addQueryItem(QStringLiteral("with_genres"), QString::number(q.genre));
    if (!keywordId.isEmpty()) query.addQueryItem(QStringLiteral("with_keywords"), keywordId);
    query.addQueryItem(QStringLiteral("sort_by"), QStringLiteral("popularity.desc"));
    query.addQueryItem(QStringLiteral("include_adult"), QStringLiteral("false"));
    query.addQueryItem(QStringLiteral("page"), QString::number(pageNo));
    const QString dateField = QLatin1String(tv ? "first_air_date" : "primary_release_date");
    if (kBands[band].from) query.addQueryItem(dateField + QStringLiteral(".gte"), QString::number(kBands[band].from) + QStringLiteral("-01-01"));
    if (kBands[band].to) query.addQueryItem(dateField + QStringLiteral(".lte"), QString::number(kBands[band].to) + QStringLiteral("-12-31"));
    m_tmdb->fetchFresh(QStringLiteral("/discover/") + q.kind, query, this,
                       [this, theme, index, keywordId, band, pageNo, tv](int http, const QJsonObject &body) {
        if (http != 200) {   // not half a list: dropped, and asked for again in a minute
            m_running = false;
            m_queue.removeAll(theme);
            if (!m_done.contains(theme)) {
                m_ids[0].remove(theme); m_ids[1].remove(theme);
                m_names[0].remove(theme); m_names[1].remove(theme);
            }
            QTimer::singleShot(60000, this, &ThemeBlocks::load);
            return;
        }
        const int section = tv ? 1 : 0;
        for (const QJsonValue &v : body.value(QLatin1String("results")).toArray()) {
            const QJsonObject o = v.toObject();
            if (const int id = o.value(QLatin1String("id")).toInt(); id > 0) m_ids[section][theme].insert(id);
            const QString year = o.value(QLatin1String(tv ? "first_air_date" : "release_date")).toString().left(4);
            if (year.isEmpty()) continue;
            // Two plain arrays: a std::initializer_list picked with ?: would be gone before the loop runs.
            static const char *const kTv[] = {"name", "original_name"};
            static const char *const kMovie[] = {"title", "original_title"};
            const char *const *fields = tv ? kTv : kMovie;
            for (int f = 0; f < 2; ++f) {
                const char *field = fields[f];
                const QString name = plain(o.value(QLatin1String(field)).toString());
                if (!name.isEmpty()) m_names[section][theme].insert(name + QLatin1Char('|') + year);
            }
        }
        const int pages = qMin(kBandPages, body.value(QLatin1String("total_pages")).toInt());
        if (pageNo < pages) page(theme, index, keywordId, band, pageNo + 1);
        else if (band + 1 < kBandCount) page(theme, index, keywordId, band + 1, 1);
        else run(theme, index + 1);
    });
}

void ThemeBlocks::finish(const QString &theme)
{
    m_done.insert(theme);
    m_at.insert(theme, QDateTime::currentSecsSinceEpoch());
    m_queue.removeAll(theme);
    m_running = false;
    save();
    qInfo().noquote() << "Hidden themes:" << theme << m_ids[0].value(theme).size() << "movies," << m_ids[1].value(theme).size() << "series";
    emit changed();
    load();
}

bool ThemeBlocks::hides(int section, const VodItem &item, const QStringList &themes) const
{
    if (themes.isEmpty() || (section != 0 && section != 1)) return false;
    const QStringList candidates = plainNames(item.title);
    const int year = item.year.left(4).toInt();
    for (const QString &t : themes) {
        if (item.tmdb > 0 && m_ids[section].value(t).contains(item.tmdb)) return true;
        if (candidates.isEmpty() || !year) continue;
        const QSet<QString> &names = m_names[section].value(t);
        for (const QString &name : candidates)
            for (const int y : {year - 1, year, year + 1})
                if (names.contains(name + QLatin1Char('|') + QString::number(y))) return true;
    }
    return false;
}

void ThemeBlocks::read()
{
    QFile f(m_dir + QStringLiteral("/themes.json"));
    if (!f.open(QIODevice::ReadOnly)) return;
    const QJsonObject all = QJsonDocument::fromJson(f.readAll()).object();
    for (auto it = all.begin(); it != all.end(); ++it) {
        const QJsonObject o = it.value().toObject();
        const QString theme = it.key();
        if (queriesOf(theme).isEmpty()) continue;
        // A list saved before the year bands still hides, but counts as old: it is read again at once.
        m_at.insert(theme, o.value(QLatin1String("v")).toInt() >= kFormat ? qint64(o.value(QLatin1String("at")).toDouble()) : 0);
        for (int s = 0; s < 2; ++s) {
            for (const QJsonValue &v : o.value(QLatin1String(s ? "ids1" : "ids0")).toArray()) m_ids[s][theme].insert(v.toInt());
            for (const QJsonValue &v : o.value(QLatin1String(s ? "names1" : "names0")).toArray()) m_names[s][theme].insert(v.toString());
        }
        m_done.insert(theme);
    }
}

void ThemeBlocks::save()
{
    QJsonObject all;
    for (const QString &theme : std::as_const(m_done)) {
        QJsonObject o{{"at", double(m_at.value(theme))}, {"v", kFormat}};
        for (int s = 0; s < 2; ++s) {
            QJsonArray ids, names;
            for (const int id : m_ids[s].value(theme)) ids.append(id);
            for (const QString &n : m_names[s].value(theme)) names.append(n);
            o.insert(QLatin1String(s ? "ids1" : "ids0"), ids);
            o.insert(QLatin1String(s ? "names1" : "names0"), names);
        }
        all.insert(theme, o);
    }
    QSaveFile f(m_dir + QStringLiteral("/themes.json"));
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(QJsonDocument(all).toJson(QJsonDocument::Compact));
    f.commit();
}
