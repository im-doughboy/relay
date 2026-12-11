#include "SetupTour.h"

#include "AppSettings.h"
#include "models/ChannelModel.h"
#include "sources/ChannelMatch.h"

#include <QDateTime>
#include <QDebug>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QLocale>
#include <QPointer>
#include <QRegularExpression>
#include <QtConcurrent>

#include <algorithm>

namespace SetupTourPlan {

namespace {

const QRegularExpression &eastWest()
{
    static const QRegularExpression re(QStringLiteral("\\b(east|west)\\b"), QRegularExpression::CaseInsensitiveOption);
    return re;
}

} // namespace

Analysis analyse(const QVector<Channel> &channels)
{
    Analysis a;
    const int n = channels.size();
    a.region.resize(n);
    a.duplicate.fill(false, n);
    a.feed.fill(0, n);

    struct Best { int index = -1; int quality = -1; };
    QHash<QString, Best> best;                       // region|key -> its best copy
    QVector<QString> keyOf(n);
    struct Pair { QVector<int> east, west; };
    QHash<QString, Pair> pairs;

    for (int i = 0; i < n; ++i) {
        const Channel &c = channels[i];
        const ChannelMatch::Name nm = ChannelMatch::parse(c.name, c.group);
        a.region[i] = nm.region;
        if (!nm.region.isEmpty()) ++a.countryCount[nm.region];
        if (nm.key.isEmpty()) continue;
        const QString id = nm.region + QLatin1Char('|') + nm.key;
        keyOf[i] = id;
        Best &b = best[id];
        if (b.index < 0 || nm.quality > b.quality) { b.index = i; b.quality = nm.quality; }

        const auto m = eastWest().match(c.name);
        if (m.hasMatch()) {
            QString base = c.name;
            base.remove(eastWest());
            const ChannelMatch::Name bn = ChannelMatch::parse(base, c.group);
            if (!bn.key.isEmpty()) {
                Pair &p = pairs[bn.region + QLatin1Char('|') + bn.key];
                (m.captured(1).compare(QLatin1String("east"), Qt::CaseInsensitive) == 0 ? p.east : p.west).append(i);
            }
        }
    }
    // Copies: all but the best of channels that are the same name in the same country.
    QHash<QString, int> seen;
    for (int i = 0; i < n; ++i) {
        if (keyOf[i].isEmpty()) continue;
        if (best.value(keyOf[i]).index != i) a.duplicate[i] = true;
    }
    for (auto it = pairs.cbegin(); it != pairs.cend(); ++it) {
        if (it->east.isEmpty() || it->west.isEmpty()) continue;
        for (int i : it->east) a.feed[i] = 'e';
        for (int i : it->west) a.feed[i] = 'w';
    }
    a.countries = a.countryCount.keys().toVector();
    std::sort(a.countries.begin(), a.countries.end(), [&](const QString &x, const QString &y) {
        const int cx = a.countryCount.value(x), cy = a.countryCount.value(y);
        return cx != cy ? cx > cy : x < y;
    });
    return a;
}

QVector<int> localStations(const QVector<Channel> &channels, const QString &area)
{
    QVector<int> out;
    QString city = area.section(QLatin1Char(','), 0, 0).trimmed();
    if (city.size() < 3 || city.at(0).isDigit()) return out;
    for (int i = 0; i < channels.size(); ++i)
        if (channels[i].name.contains(city, Qt::CaseInsensitive)) out.append(i);
    return out;
}

QString feedFor(const QString &area, int deviceOffsetMinutes)
{
    const QString a = area.trimmed();
    static const QRegularExpression zip(QStringLiteral("\\b(\\d{5})(?:-\\d{4})?\\b"));
    static const QRegularExpression state(QStringLiteral("(?:^|[\\s,])([A-Za-z]{2})\\s*$"));
    const auto z = zip.match(a);
    if (z.hasMatch()) {
        const int d = z.captured(1).at(0).digitValue();
        return d >= 8 ? QStringLiteral("west") : QStringLiteral("east");   // 8 and 9: the Mountain and Pacific states
    }
    const auto s = state.match(a);
    if (s.hasMatch()) {
        static const QSet<QString> west = {"CA", "OR", "WA", "NV", "AZ", "UT", "ID", "MT", "WY", "CO", "NM", "AK", "HI"};
        static const QSet<QString> all = {"AL", "AR", "CT", "DE", "FL", "GA", "IA", "IL", "IN", "KS", "KY", "LA", "MA", "MD", "ME",
                                          "MI", "MN", "MO", "MS", "NC", "ND", "NE", "NH", "NJ", "NY", "OH", "OK", "PA", "RI", "SC",
                                          "SD", "TN", "TX", "VA", "VT", "WI", "WV", "DC"};
        const QString st = s.captured(1).toUpper();
        if (west.contains(st)) return QStringLiteral("west");
        if (all.contains(st)) return QStringLiteral("east");
    }
    if (a.isEmpty() && deviceOffsetMinutes != 0) {
        if (deviceOffsetMinutes <= -420 && deviceOffsetMinutes >= -600) return QStringLiteral("west");
        if (deviceOffsetMinutes <= -240 && deviceOffsetMinutes > -420) return QStringLiteral("east");
    }
    return {};
}

QString countryName(const QString &code)
{
    const QString c = code.toLower();
    if (c == QLatin1String("ar")) return QObject::tr("Arabic");
    if (c == QLatin1String("lat")) return QObject::tr("Latin America");
    const QString iso = c == QLatin1String("uk") ? QStringLiteral("GB") : c.toUpper();
    const auto t = QLocale::codeToTerritory(iso);
    if (t == QLocale::AnyTerritory) return code.toUpper();
    return QLocale::territoryToString(t);
}

} // namespace SetupTourPlan

// ---- the tour ----------------------------------------------------------------------

SetupTour::SetupTour(ChannelModel *channels, AppSettings *settings, QObject *parent)
    : QObject(parent), m_model(channels), m_settings(settings)
{
}

QVariantList SetupTour::steps() const
{
    // Later releases add their steps here.
    return {
        QVariantMap{{"id", "countries"}, {"title", tr("Countries to keep")}},
        QVariantMap{{"id", "area"}, {"title", tr("Your area")}},
        QVariantMap{{"id", "duplicates"}, {"title", tr("Duplicates")}},
    };
}

QVariantList SetupTour::countries() const
{
    QVariantList out;
    for (const QString &code : m_analysis.countries)
        out.append(QVariantMap{{"code", code},
                               {"name", SetupTourPlan::countryName(code)},
                               {"count", m_analysis.countryCount.value(code)},
                               {"keep", !m_dropped.contains(code)}});
    return out;
}

QString SetupTour::area() const { return m_settings->tourArea(); }

void SetupTour::setArea(const QString &area)
{
    if (area.trimmed() == m_settings->tourArea()) return;
    m_settings->setTourArea(area.trimmed());
    m_local = int(SetupTourPlan::localStations(m_channels, area).size());
    recount();
}

int SetupTour::feedPairs() const
{
    int n = 0;
    for (char f : m_analysis.feed) if (f) ++n;
    return n;
}

QString SetupTour::suggestedFeed() const
{
    if (feedPairs() == 0) return {};
    return SetupTourPlan::feedFor(area(), QDateTime::currentDateTime().offsetFromUtc() / 60);
}

void SetupTour::setFeed(const QString &feed)
{
    if (feed == m_feed) return;
    m_feed = feed;
    recount();
}

int SetupTour::duplicateCount() const
{
    int n = 0;
    for (int i = 0; i < m_analysis.duplicate.size(); ++i)
        if (m_analysis.duplicate[i] && !m_dropped.contains(m_analysis.region[i])) ++n;
    return n;
}

void SetupTour::setHideDuplicates(bool on)
{
    if (on == m_hideDuplicates) return;
    m_hideDuplicates = on;
    recount();
}

void SetupTour::setKeep(const QString &code, bool keep)
{
    if (keep == !m_dropped.contains(code)) return;
    if (keep) m_dropped.remove(code); else m_dropped.insert(code);
    recount();
}

QVector<int> SetupTour::plan() const
{
    QVector<int> out;
    const QString drop = m_feed == QLatin1String("east") ? QStringLiteral("w")
                       : m_feed == QLatin1String("west") ? QStringLiteral("e") : QString();
    for (int i = 0; i < m_channels.size(); ++i) {
        const bool region = !m_analysis.region[i].isEmpty() && m_dropped.contains(m_analysis.region[i]);
        const bool dup = m_hideDuplicates && m_analysis.duplicate[i];
        const bool feed = !drop.isEmpty() && m_analysis.feed[i] && QChar(m_analysis.feed[i]) == drop.at(0);
        if (region || dup || feed) out.append(i);
    }
    return out;
}

void SetupTour::recount()
{
    m_willHide = m_ready ? int(plan().size()) : 0;
    emit changed();
}

void SetupTour::begin()
{
    m_channels = m_model->originalChannels();
    m_analysis = {};
    m_dropped.clear();
    m_feed.clear();
    m_hideDuplicates = true;
    m_ready = false;
    m_busy = true;
    m_local = 0;
    const quint64 run = ++m_run;
    emit changed();
    QElapsedTimer clock;
    clock.start();
    QtConcurrent::run([channels = m_channels] { return SetupTourPlan::analyse(channels); })
        .then(this, [this, run, clock](SetupTourPlan::Analysis a) {
            if (run != m_run) return;
            qInfo().noquote() << QStringLiteral("Tour: looked through %1 channels in %2 ms").arg(m_channels.size()).arg(clock.elapsed());
            m_analysis = std::move(a);
            m_busy = false;
            m_ready = true;
            m_local = int(SetupTourPlan::localStations(m_channels, area()).size());
            // The suggestion is the starting answer; the household can change it.
            m_feed = suggestedFeed();
            recount();
        });
}

QJsonObject SetupTour::toJson() const
{
    QJsonArray steps, countries;
    for (const QVariant &s : this->steps()) steps.append(QJsonObject::fromVariantMap(s.toMap()));
    for (const QVariant &c : this->countries()) countries.append(QJsonObject::fromVariantMap(c.toMap()));
    return QJsonObject{{"busy", m_busy}, {"ready", m_ready}, {"steps", steps}, {"countries", countries},
                       {"area", area()}, {"localCount", m_local}, {"feedPairs", feedPairs()},
                       {"suggestedFeed", suggestedFeed()}, {"feed", m_feed}, {"duplicateCount", duplicateCount()},
                       {"hideDuplicates", m_hideDuplicates}, {"willHide", m_willHide}, {"channelCount", m_channels.size()}};
}

void SetupTour::answer(const QJsonObject &a)
{
    if (!m_ready) return;
    const QJsonObject keep = a.value(QLatin1String("keep")).toObject();
    for (auto it = keep.begin(); it != keep.end(); ++it) setKeep(it.key(), it.value().toBool(true));
    if (a.contains(QLatin1String("area"))) setArea(a.value(QLatin1String("area")).toString());
    if (a.contains(QLatin1String("feed"))) setFeed(a.value(QLatin1String("feed")).toString());
    if (a.contains(QLatin1String("hideDuplicates"))) setHideDuplicates(a.value(QLatin1String("hideDuplicates")).toBool(true));
}

int SetupTour::apply()
{
    if (!m_ready) return 0;
    QVariantList indexes;
    for (int i : plan()) indexes.append(i);
    m_model->hideChannels(indexes);
    const int n = int(indexes.size());
    finish();
    emit applied(n);
    return n;
}

bool SetupTour::done() const { return m_settings->tourDone(); }

void SetupTour::finish()
{
    m_settings->setTourDone(true);
    m_ready = false;
    ++m_run;
    emit changed();
    emit finished();
}
