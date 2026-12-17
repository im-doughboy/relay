#include "AgeRatings.h"
#include "Tmdb.h"

#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QSaveFile>
#include <QUrlQuery>
#include <QtConcurrent>

#include <algorithm>

namespace {
constexpr int kAtOnce = 2;          // leaves TMDB room for posters and title pages
constexpr int kInline = 2000;       // a list this short is matched up at once
constexpr int kListWorthIt = 300;   // fewer movies than this are asked one by one
constexpr int kPages = 500;         // as far as TMDB's lists go
constexpr int kHomeFirst = 60;      // of Recently added and of Top rated
constexpr quint32 kFormat = 0x52617403;   // 3: matched up again, by TMDB id where there is one
constexpr qint64 kListsKept = 7 * 24 * 3600;   // TMDB's lists, then asked for anew

// The lists kept from this week; empty: there are none to use.
QHash<QString, int> keptLists(const QString &path)
{
    QHash<QString, int> out;
    QFile kept(path);
    if (!kept.open(QIODevice::ReadOnly)) return out;
    const QJsonObject o = QJsonDocument::fromJson(kept.readAll()).object();
    if (!o.value(QLatin1String("ids")).toBool()
        || QDateTime::currentSecsSinceEpoch() - qint64(o.value(QLatin1String("at")).toDouble()) >= kListsKept)
        return out;
    const QJsonObject ages = o.value(QLatin1String("ages")).toObject();
    for (auto it = ages.begin(); it != ages.end(); ++it) out.insert(it.key(), it.value().toInt());
    return out;
}

// Which of the movies asked about the lists answer.
QList<std::pair<QString, int>> matchListed(const QStringList &asked, const QHash<QString, int> &listed)
{
    QList<std::pair<QString, int>> found;
    for (const QString &key : asked) {
        if (!key.startsWith(QLatin1Char('0'))) continue;
        const QString title = key.section(QLatin1Char('|'), 1, -2);
        if (title.startsWith(QLatin1String("tmdb:"))) {
            const int age = listed.value(QLatin1Char('#') + title.mid(5), -1);
            if (age >= 0) found.append({key, age});
            continue;
        }
        const QString name = AgeRatings::plain(title);
        const int year = key.section(QLatin1Char('|'), -1).toInt();
        if (!year || name.isEmpty()) continue;   // no year: asked one by one
        int age = -1;
        for (const int y : {year - 1, year, year + 1})
            age = qMax(age, listed.value(name + QLatin1Char('|') + QString::number(y), -1));
        if (age >= 0) found.append({key, age});   // not listed says nothing
    }
    return found;
}

// Added in key order, so each goes on the end. In a hash's own order every one
// makes room in the middle: 150,000 ratings took a TV a minute and a half.
QJsonObject jsonOf(const QHash<QString, int> &values)
{
    QStringList keys = values.keys();
    keys.sort();
    QJsonObject o;
    for (const QString &key : std::as_const(keys)) o.insert(key, values.value(key));
    return o;
}
}

int AgeRatings::level(const QString &certification)
{
    QString c = certification.trimmed().toUpper();
    if (c.startsWith(QLatin1String("FSK"))) c = c.mid(3).trimmed();
    if (c.endsWith(QLatin1Char('+'))) c.chop(1);
    static const QHash<QString, int> named{
        {"G", 0}, {"PG", 7}, {"PG-13", 13}, {"R", 17}, {"NC-17", 18},
        {"TV-Y", 0}, {"TV-G", 0}, {"TV-Y7", 7}, {"TV-Y7-FV", 7}, {"TV-PG", 7}, {"TV-14", 14}, {"TV-MA", 17},
        {"U", 0}, {"UC", 0}, {"AL", 0}, {"ALL", 0}, {"L", 0}, {"TP", 0}, {"APTA", 0},
        {"12A", 12}, {"14A", 14}, {"18A", 18}, {"R18", 18}, {"X18", 18},
        {"M", 15}, {"MA15", 15}, {"R13", 13}, {"R15", 15}, {"R16", 16}};
    const auto it = named.constFind(c);
    if (it != named.constEnd()) return *it;
    bool number = false;
    const int age = c.toInt(&number);
    return number && age >= 0 && age <= 21 ? age : -1;
}

QString AgeRatings::plain(const QString &title)
{
    QString out;
    for (const QChar c : title.normalized(QString::NormalizationForm_KD))
        if (c.isLetterOrNumber()) out += c.toLower();
    return out;
}

// The TMDB id too: a title that gains one (another playlist's copy) is matched again.
quint32 AgeRatings::hashOf(const QString &title, int tmdb) { return quint32(qHash(title, size_t(1))) + quint32(tmdb) * 2654435761u; }

// "EN - The Matrix (1999) [4K]" and "The Matrix" of 1999 are one title.
QString AgeRatings::keyOf(int section, const QString &title, const QString &year, int tmdb)
{
    // The very film: another of the same name can't lend it its rating.
    if (tmdb > 0) return QStringLiteral("%1|tmdb:%2|").arg(section).arg(tmdb);
    const TmdbClient::Query q = TmdbClient::clean(title, year);
    return QString::number(section) + QLatin1Char('|') + q.title.toCaseFolded() + QLatin1Char('|') + q.year;
}

AgeRatings::AgeRatings(const QString &dir, TmdbClient *tmdb, QObject *parent)
    : QObject(parent), m_dir(dir), m_tmdb(tmdb)
{
    QDir().mkpath(dir);
    m_told.setSingleShot(true);
    m_retry.setSingleShot(true);
    m_retry.setInterval(10 * 60 * 1000);
    connect(&m_retry, &QTimer::timeout, this, [this] {
        for (const QString &k : std::as_const(m_failed)) m_waiting.remove(k);
        m_failed.clear();
        forgetPending();   // queued again with the next look
    });
    connect(&m_told, &QTimer::timeout, this, [this] {
        m_wait = qMin(m_wait * 2, 60000);
        save(false);
        emit changed();
    });
    // Read away from the screen, ready by the time there is a list.
    m_loading = QtConcurrent::run([dir] {
        std::pair<QHash<QString, int>, std::pair<QHash<QString, Known>, QHash<QString, Known>>> out;
        QFile names(dir + QStringLiteral("/ratings.json"));
        if (names.open(QIODevice::ReadOnly)) {
            const QJsonObject o = QJsonDocument::fromJson(names.readAll()).object();
            for (auto it = o.begin(); it != o.end(); ++it) out.first.insert(it.key(), it.value().toInt(-1));
        }
        QFile ids(dir + QStringLiteral("/rated.bin"));
        if (ids.open(QIODevice::ReadOnly)) {
            QDataStream in(&ids);
            quint32 format = 0;
            in >> format;
            if (format == kFormat)
                for (QHash<QString, Known> *map : {&out.second.first, &out.second.second}) {
                    qint32 n = 0;
                    in >> n;
                    for (qint32 i = 0; i < n && in.status() == QDataStream::Ok; ++i) {
                        QString id;
                        Known k;
                        in >> id >> k.title >> k.age;
                        map->insert(id, k);
                    }
                }
        }
        return out;
    });
}

AgeRatings::~AgeRatings()
{
    if (m_dirty) save(true);
    m_saving.waitForFinished();
}

void AgeRatings::load()
{
    if (m_loaded) return;
    m_loaded = true;
    auto had = m_loading.takeResult();
    m_levels = std::move(had.first);
    m_byId[0] = std::move(had.second.first);
    m_byId[1] = std::move(had.second.second);
}

void AgeRatings::save(bool wait)
{
    if (!m_dirty) return;
    if (m_saving.isRunning()) {
        if (!wait) return;   // with the next answers
        m_saving.waitForFinished();
    }
    m_dirty = false;
    m_saving = QtConcurrent::run([dir = m_dir, levels = m_levels, movies = m_byId[0], series = m_byId[1]] {
        QSaveFile names(dir + QStringLiteral("/ratings.json"));
        if (names.open(QIODevice::WriteOnly)) {
            names.write(QJsonDocument(jsonOf(levels)).toJson(QJsonDocument::Compact));
            names.commit();
        }
        QSaveFile ids(dir + QStringLiteral("/rated.bin"));
        if (!ids.open(QIODevice::WriteOnly)) return;
        QDataStream out(&ids);
        out << kFormat;
        for (const QHash<QString, Known> *map : {&movies, &series}) {
            qint32 n = 0;
            for (const Known &k : *map) n += k.age != kPending;
            out << n;
            for (auto it = map->constBegin(); it != map->constEnd(); ++it)
                if (it->age != kPending) out << it.key() << it->title << it->age;
        }
        ids.commit();
    });
    if (wait) m_saving.waitForFinished();
}

// The first answers show soon, then less and less often (once a minute at
// most), so the lists aren't redrawn all the time while thousands are looked up.
void AgeRatings::tellSoon()
{
    m_dirty = true;
    if (!m_told.isActive()) m_told.start(m_wait);
}

bool AgeRatings::busy() const
{
    return m_running > 0 || m_discovering || m_preparing[0] || m_preparing[1] || !m_home.isEmpty() || !m_groups.isEmpty();
}

int AgeRatings::ageOf(int section, const VodItem &item)
{
    load();
    const auto had = m_byId[section].constFind(item.id);
    // The name is checked too: another list can give an id to another title.
    const quint32 title = hashOf(item.title, item.tmdb);
    if (had != m_byId[section].constEnd() && had->title == title) return qMax(-1, int(had->age));
    if (m_preparing[section]) return kNotReady;
    place(section, {item.id, item.title, item.year, item.categoryId, item.rating, item.added, item.tmdb},
          keyOf(section, item.title, item.year, item.tmdb));
    const auto now = m_byId[section].constFind(item.id);
    return now != m_byId[section].constEnd() && now->title == title ? qMax(-1, int(now->age)) : -1;
}

// A title of a list: known by name already, or waiting to be looked up.
void AgeRatings::place(int section, const Entry &entry, const QString &key)
{
    const quint32 title = hashOf(entry.title, entry.tmdb);
    const auto known = m_levels.constFind(key);
    if (known != m_levels.constEnd()) {
        m_byId[section].insert(entry.id, {title, qint8(*known)});
        m_dirty = true;
        return;
    }
    m_byId[section].insert(entry.id, {title, kPending});
    if (!m_tmdb || !m_tmdb->active()) return;
    QList<Waiting> &waiting = m_waiting[key];
    for (const Waiting &w : std::as_const(waiting))
        if (w.id == entry.id) return;
    const bool queued = !waiting.isEmpty();
    waiting.append({entry.id, title});
    if (queued) return;
    const QString group = QString::number(section) + QLatin1Char('|') + entry.category;
    QStringList &queue = m_queues[group];
    if (queue.isEmpty()) m_groups.append(group);
    queue.append(key);
    if (m_running < kAtOnce) QMetaObject::invokeMethod(this, &AgeRatings::next, Qt::QueuedConnection);
}

void AgeRatings::forgetPending()
{
    for (QHash<QString, Known> &map : m_byId)
        map.removeIf([](const QHash<QString, Known>::iterator &it) { return it->age == kPending; });
    m_prepared[0] = m_prepared[1] = 0;
}

void AgeRatings::prepare(int section, const QVector<VodItem> &items, quint64 serial)
{
    // A TMDB key added (or taken away) since: what waits is queued afresh.
    if (const bool active = m_tmdb && m_tmdb->active(); active != m_wasActive) {
        m_wasActive = active;
        load();
        forgetPending();
    }
    if (m_prepared[section] == serial || m_preparing[section] == serial) return;
    load();
    QList<Entry> unknown;
    for (const VodItem &it : items) {
        const auto had = m_byId[section].constFind(it.id);
        if (had == m_byId[section].constEnd() || had->title != hashOf(it.title, it.tmdb))
            unknown.append({it.id, it.title, it.year, it.categoryId, it.rating, it.added, it.tmdb});
    }
    auto take = [this, section, serial](const QList<Entry> &entries, const QStringList &keys) {
        // What the home rows would show goes first.
        for (const bool newest : {true, false}) {
            QList<int> order(entries.size());
            for (int i = 0; i < order.size(); ++i) order[i] = i;
            const int n = qMin<int>(kHomeFirst, int(order.size()));
            std::partial_sort(order.begin(), order.begin() + n, order.end(), [&](int a, int b) {
                return newest ? entries[a].added > entries[b].added : entries[a].rating > entries[b].rating;
            });
            for (int i = 0; i < n; ++i)
                if (!m_levels.contains(keys[order[i]]) && m_tmdb && m_tmdb->active()) m_home.append(keys[order[i]]);
        }
        for (int i = 0; i < entries.size(); ++i) place(section, entries[i], keys[i]);
        m_prepared[section] = serial;
        m_preparing[section] = 0;
    };
    auto keys = [section](const QList<Entry> &entries) {
        QStringList out;
        out.reserve(entries.size());
        for (const Entry &e : entries) out.append(keyOf(section, e.title, e.year, e.tmdb));
        return out;
    };
    if (unknown.size() <= kInline) {
        take(unknown, keys(unknown));
        return;
    }
    // Cleaning a hundred thousand names takes a TV a second or two.
    m_preparing[section] = serial;
    QtConcurrent::run([unknown, keys] { return keys(unknown); })
        .then(this, [this, section, serial, unknown, take](const QStringList &made) {
            if (m_preparing[section] != serial) return;   // another list since
            take(unknown, made);
            m_dirty = true;
            m_told.start(0);
        });
}

void AgeRatings::answer(const QString &key, int age)
{
    const int section = key.left(1).toInt();
    m_levels.insert(key, age);
    for (const Waiting &w : m_waiting.take(key)) m_byId[section].insert(w.id, {w.title, qint8(age)});
    tellSoon();
}

void AgeRatings::record(int section, const VodItem &item, const QString &certification)
{
    const int age = level(certification);
    // A title with TMDB's id is asked about by it: the page's rating was found
    // by name, and may be another film's.
    if (age < 0 || item.tmdb > 0) return;
    load();
    const QString key = keyOf(section, item.title, item.year, 0);
    const auto had = m_byId[section].constFind(item.id);
    if (m_levels.value(key, -1) == age && had != m_byId[section].constEnd() && had->age == age) return;
    m_byId[section].insert(item.id, {hashOf(item.title, 0), qint8(age)});
    answer(key, age);
}

void AgeRatings::setFirst(int section, const QString &categoryId)
{
    const QString group = QString::number(section) + QLatin1Char('|') + categoryId;
    if (group == m_first) return;
    m_first = group;
    // Its first answers are shown soon, too.
    m_wait = 5000;
    if (m_told.isActive() && m_told.remainingTime() > m_wait) m_told.start(m_wait);
    QMetaObject::invokeMethod(this, &AgeRatings::next, Qt::QueuedConnection);
}

void AgeRatings::setPaused(bool paused)
{
    if (paused == m_paused) return;
    m_paused = paused;
    if (paused) return;
    if (m_discovering) return;
    for (int i = 0; i < kAtOnce; ++i) QMetaObject::invokeMethod(this, &AgeRatings::next, Qt::QueuedConnection);
}

// The next name to look up: the category on screen, then (unless something
// plays) the home rows' and one from each category in turn.
bool AgeRatings::takeNext(QString *key)
{
    for (;;) {
        QString group;
        if (m_queues.contains(m_first)) group = m_first;
        else if (m_paused) return false;
        else if (!m_home.isEmpty()) {
            *key = m_home.takeFirst();
            if (m_waiting.contains(*key) && !m_levels.contains(*key)) return true;
            continue;
        } else if (!m_groups.isEmpty()) {
            if (m_turn >= m_groups.size()) m_turn = 0;
            group = m_groups.at(m_turn++);
        } else {
            return false;
        }
        QStringList &queue = m_queues[group];
        *key = queue.takeFirst();
        if (queue.isEmpty()) {
            const int at = int(m_groups.indexOf(group));
            m_groups.removeAt(at);
            if (at < m_turn) --m_turn;
            m_queues.remove(group);
        }
        if (m_waiting.contains(*key) && !m_levels.contains(*key)) return true;   // else answered since
    }
}

void AgeRatings::next()
{
    if (m_running >= kAtOnce || !m_tmdb || !m_tmdb->active() || m_discovering) return;
    // A big pile of movies: TMDB's lists answer most of it in far fewer requests.
    if (!m_discoveredAll && !m_paused && !m_preparing[0]) {
        int movies = 0;
        for (auto it = m_queues.cbegin(); it != m_queues.cend() && movies < kListWorthIt; ++it)
            if (it.key().startsWith(QLatin1String("0|"))) movies += int(it->size());
        if (movies >= kListWorthIt) {
            discover();
            return;
        }
    }
    QString key;
    if (!takeNext(&key)) return;
    start(key);
    // The other of the two at once.
    if (m_running < kAtOnce) QMetaObject::invokeMethod(this, &AgeRatings::next, Qt::QueuedConnection);
}

void AgeRatings::start(const QString &key)
{
    const bool movie = key.startsWith(QLatin1Char('0'));
    const QString title = key.section(QLatin1Char('|'), 1, -2), year = key.section(QLatin1Char('|'), -1);
    ++m_running;
    const QString kind = movie ? QStringLiteral("movie") : QStringLiteral("series");
    auto done = [this, key](bool answered, const QString &certification) {
        --m_running;
        if (answered) {
            answer(key, level(certification));
        } else {
            // Not at once: a title TMDB doesn't have would be asked over and over.
            m_failed.append(key);
            if (!m_retry.isActive()) m_retry.start();
        }
        // All done: said now, so "Checking age ratings" goes.
        if (!busy()) m_told.start(1000);
        QMetaObject::invokeMethod(this, &AgeRatings::next, Qt::QueuedConnection);
    };
    if (title.startsWith(QLatin1String("tmdb:"))) m_tmdb->certificationById(kind, title.mid(5).toInt(), this, done);
    else m_tmdb->certificationOf(kind, title, year, this, done);
}

// TMDB's movies certified G, PG, PG-13… where the viewer is, most popular
// first. Each rating is asked for on its own: the lists don't say which of
// several a title has, and "up to PG" would take in the unrated ("NR").
void AgeRatings::discover()
{
    m_discovering = true;
    m_listed.clear();
    // Had this week: matched again (a new playlist) without asking. Read away
    // from the screen: on a TV it takes a good part of a second.
    QtConcurrent::run(keptLists, m_dir + QStringLiteral("/listed.json"))
        .then(this, [this](const QHash<QString, int> &kept) {
            if (kept.isEmpty()) {
                discoverAsk();
                return;
            }
            m_listed = kept;
            discovered();
        });
}

void AgeRatings::discoverAsk()
{
    m_tmdb->fetchFresh(QStringLiteral("/certification/movie/list"), QUrlQuery(), this, [this](int http, const QJsonObject &body) {
        const QJsonObject all = body.value(QLatin1String("certifications")).toObject();
        m_country = QLocale::territoryToCode(QLocale::system().territory());
        if (!all.contains(m_country)) m_country = QStringLiteral("US");
        m_certs.clear();
        for (const QJsonValue &v : all.value(m_country).toArray()) {
            const QString c = v.toObject().value(QLatin1String("certification")).toString();
            if (level(c) >= 0) m_certs.append({c, level(c)});
        }
        // The youngest first: they're what a profile with a limit can see.
        std::stable_sort(m_certs.begin(), m_certs.end(), [](const auto &a, const auto &b) { return a.second < b.second; });
        if (http != 200 || m_certs.isEmpty()) { discovered(); return; }
        discoverPage(0, 1);
    });
}

void AgeRatings::discoverPage(int at, int page)
{
    // Something plays: carried on later.
    if (m_paused) {
        QTimer::singleShot(5000, this, [this, at, page] { discoverPage(at, page); });
        return;
    }
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("certification_country"), m_country);
    query.addQueryItem(QStringLiteral("certification"), m_certs[at].first);
    query.addQueryItem(QStringLiteral("sort_by"), QStringLiteral("popularity.desc"));
    query.addQueryItem(QStringLiteral("include_adult"), QStringLiteral("false"));
    query.addQueryItem(QStringLiteral("page"), QString::number(page));
    m_tmdb->fetchFresh(QStringLiteral("/discover/movie"), query, this, [this, at, page](int http, const QJsonObject &body) {
        // Half the lists would leave out the stricter ratings: none of them then.
        if (http != 200) { m_listed.clear(); discovered(); return; }
        const int age = m_certs[at].second;
        for (const QJsonValue &v : body.value(QLatin1String("results")).toArray()) {
            const QJsonObject o = v.toObject();
            if (const int id = o.value(QLatin1String("id")).toInt(); id > 0) {
                int &listed = m_listed[QLatin1Char('#') + QString::number(id)];
                listed = qMax(listed, age);
            }
            const QString year = o.value(QLatin1String("release_date")).toString().left(4);
            if (year.isEmpty()) continue;
            for (const char *field : {"title", "original_title"}) {
                const QString name = plain(o.value(QLatin1String(field)).toString());
                if (name.isEmpty()) continue;
                int &listed = m_listed[name + QLatin1Char('|') + year];
                listed = qMax(listed, age);   // two of a name: the stricter
            }
        }
        const int pages = qMin(kPages, body.value(QLatin1String("total_pages")).toInt());
        if (page < pages) discoverPage(at, page + 1);
        else if (at + 1 < m_certs.size()) discoverPage(at + 1, 1);
        else { keepLists(); discovered(); }
    });
}

void AgeRatings::keepLists()
{
    QtConcurrent::run([dir = m_dir, listed = m_listed] {
        QSaveFile f(dir + QStringLiteral("/listed.json"));
        if (!f.open(QIODevice::WriteOnly)) return;
        f.write(QJsonDocument(QJsonObject{{"at", double(QDateTime::currentSecsSinceEpoch())}, {"ids", true}, {"ages", jsonOf(listed)}})
                    .toJson(QJsonDocument::Compact));
        f.commit();
    });
}

// Only once every rating's list is in: a same-named film rated higher must
// have had its say. Matched away from the screen, like the reading.
void AgeRatings::discovered()
{
    if (m_listed.isEmpty()) {
        answerListed({});
        return;
    }
    QtConcurrent::run(matchListed, m_waiting.keys(), std::exchange(m_listed, {}))
        .then(this, [this](const QList<std::pair<QString, int>> &found) { answerListed(found); });
}

void AgeRatings::answerListed(const QList<std::pair<QString, int>> &found)
{
    for (const auto &[key, age] : found)
        if (m_waiting.contains(key)) answer(key, age);
    qInfo().noquote() << "Age ratings:" << found.size() << "found in TMDB's lists";
    m_listed.clear();
    m_discovering = false;
    m_discoveredAll = true;   // once a start
    for (int i = 0; i < kAtOnce; ++i) QMetaObject::invokeMethod(this, &AgeRatings::next, Qt::QueuedConnection);
    if (!busy()) m_told.start(1000);
}
