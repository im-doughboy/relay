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
    connect(&m_told, &QTimer::timeout, this, [this] { m_toldOnce = true; save(); emit changed(); });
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

// The first answers show soon; after that once a minute, so the lists aren't
// redrawn under whoever is browsing while thousands are looked up.
void AgeRatings::tellSoon()
{
    if (!m_told.isActive()) m_told.start(m_toldOnce ? 60000 : 5000);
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

void AgeRatings::want(int section, const QString &title, const QString &year)
{
    if (!m_tmdb || !m_tmdb->active()) return;
    const QString k = key(section, title, year);
    load();
    if (m_levels.contains(k) || m_asked.contains(k)) return;
    m_asked.insert(k);
    m_wanted.append(k);
    if (m_running < kAtOnce) QMetaObject::invokeMethod(this, &AgeRatings::next, Qt::QueuedConnection);
}

void AgeRatings::next()
{
    if (m_running >= kAtOnce || m_wanted.isEmpty()) return;
    const QString k = m_wanted.takeLast();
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
            m_asked.remove(k);   // asked again another time
        }
        QMetaObject::invokeMethod(this, &AgeRatings::next, Qt::QueuedConnection);
    });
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
