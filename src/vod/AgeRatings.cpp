#include "AgeRatings.h"
#include "Tmdb.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace {
constexpr int kAtOnce = 2;   // leaves TMDB room for posters and title pages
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

AgeRatings::AgeRatings(const QString &dir, TmdbClient *tmdb, QObject *parent)
    : QObject(parent), m_file(dir + QStringLiteral("/ratings.json")), m_tmdb(tmdb)
{
    QDir().mkpath(dir);
    m_told.setSingleShot(true);
    m_retry.setSingleShot(true);
    m_retry.setInterval(10 * 60 * 1000);
    connect(&m_retry, &QTimer::timeout, this, [this] {
        for (const QString &k : std::as_const(m_failed)) m_asked.remove(k);
        m_failed.clear();
    });
    connect(&m_told, &QTimer::timeout, this, [this] { m_wait = qMin(m_wait * 2, 60000); save(); emit changed(); });
}

void AgeRatings::load() const
{
    if (m_loaded) return;
    m_loaded = true;
    QFile f(m_file);
    if (!f.open(QIODevice::ReadOnly)) return;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    for (auto it = o.begin(); it != o.end(); ++it) m_levels.insert(it.key(), it.value().toInt(-1));
}

// The first answers show soon, then less and less often (once a minute at
// most), so the lists aren't redrawn all the time while thousands are looked up.
void AgeRatings::tellSoon()
{
    if (!m_told.isActive()) m_told.start(m_wait);
}

AgeRatings::~AgeRatings()
{
    if (m_told.isActive()) save();
}

QString AgeRatings::key(int section, const QString &title, const QString &year)
{
    return QString::number(section) + QLatin1Char('|') + title + QLatin1Char('|') + year;
}

int AgeRatings::of(int section, const QString &title, const QString &year) const
{
    load();
    return m_levels.value(key(section, title, year), -1);
}

void AgeRatings::record(int section, const QString &title, const QString &year, const QString &certification)
{
    const int age = level(certification);
    const QString k = key(section, title, year);
    load();
    if (age < 0 || m_levels.value(k, -1) == age) return;
    m_levels.insert(k, age);
    tellSoon();
}

int AgeRatings::ask(int section, const QString &title, const QString &year, const QString &categoryId)
{
    const QString k = key(section, title, year);
    load();
    const auto known = m_levels.constFind(k);
    if (known != m_levels.constEnd()) return *known;
    if (!m_tmdb || !m_tmdb->active() || m_asked.contains(k)) return -1;
    m_asked.insert(k);
    const QString group = QString::number(section) + QLatin1Char('|') + categoryId;
    QStringList &queue = m_queues[group];
    if (queue.isEmpty()) m_groups.append(group);
    queue.append(k);
    ++m_queued;
    if (m_running < kAtOnce) QMetaObject::invokeMethod(this, &AgeRatings::next, Qt::QueuedConnection);
    return -1;
}

void AgeRatings::setFirst(int section, const QString &categoryId)
{
    const QString group = QString::number(section) + QLatin1Char('|') + categoryId;
    if (group == m_first) return;
    m_first = group;
    // Its first answers are shown soon, too.
    m_wait = 5000;
    if (m_told.isActive() && m_told.remainingTime() > m_wait) m_told.start(m_wait);
}

void AgeRatings::next()
{
    if (m_running >= kAtOnce || m_queued <= 0) return;
    QString group = m_first;
    if (!m_queues.contains(group)) {
        if (m_turn >= m_groups.size()) m_turn = 0;
        group = m_groups.at(m_turn++);
    }
    QStringList &queue = m_queues[group];
    const QString k = queue.takeFirst();
    --m_queued;
    if (queue.isEmpty()) {
        const int at = m_groups.indexOf(group);
        m_groups.removeAt(at);
        if (at < m_turn) --m_turn;
        m_queues.remove(group);
    }
    const int section = k.left(1).toInt();
    const QString title = k.section(QLatin1Char('|'), 1, -2), year = k.section(QLatin1Char('|'), -1);
    ++m_running;
    m_tmdb->certificationOf(section == 0 ? QStringLiteral("movie") : QStringLiteral("series"), title, year, this,
                            [this, k](bool answered, const QString &certification) {
        --m_running;
        if (answered) {
            m_levels.insert(k, level(certification));
            tellSoon();
        } else {
            // Not at once: a title TMDB doesn't have would be asked over and over.
            m_failed.append(k);
            if (!m_retry.isActive()) m_retry.start();
        }
        // All done: said now, so "Checking age ratings" goes.
        if (!busy()) m_told.start(1000);
        QMetaObject::invokeMethod(this, &AgeRatings::next, Qt::QueuedConnection);
    });
    // The other of the two at once.
    if (m_running < kAtOnce) QMetaObject::invokeMethod(this, &AgeRatings::next, Qt::QueuedConnection);
}

void AgeRatings::save()
{
    QJsonObject o;
    for (auto it = m_levels.constBegin(); it != m_levels.constEnd(); ++it) o.insert(it.key(), it.value());
    QSaveFile f(m_file);
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
    f.commit();
}
