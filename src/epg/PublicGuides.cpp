#include "PublicGuides.h"

#include <QMap>
#include <QRegularExpression>

#include <algorithm>

namespace PublicGuides {

namespace {

// Country -> the file's name on the public guide host.
const QMap<QString, QString> &files()
{
    static const QMap<QString, QString> m = {
        {"ae", "AE1"}, {"al", "AL1"}, {"ar", "AR1"}, {"at", "AT1"}, {"au", "AU1"}, {"ba", "BA1"},
        {"bb", "BB1"}, {"be", "BE2"}, {"bg", "BG1"}, {"br", "BR1"}, {"ca", "CA2"}, {"ch", "CH1"},
        {"cl", "CL1"}, {"co", "CO1"}, {"cr", "CR1"}, {"cy", "CY1"}, {"cz", "CZ1"}, {"de", "DE1"},
        {"dk", "DK1"}, {"do", "DO1"}, {"ec", "EC1"}, {"es", "ES1"}, {"fi", "FI1"}, {"fr", "FR1"},
        {"gr", "GR1"}, {"hk", "HK1"}, {"hr", "HR1"}, {"hu", "HU1"}, {"id", "ID1"}, {"ie", "IE1"},
        {"il", "IL1"}, {"in", "IN1"}, {"it", "IT1"}, {"jm", "JM1"}, {"jp", "JP1"}, {"ke", "KE1"},
        {"kr", "KR1"}, {"kz", "KZ1"}, {"lt", "LT1"}, {"lu", "LU1"}, {"lv", "LV1"}, {"mn", "MN1"},
        {"mt", "MT1"}, {"mx", "MX1"}, {"my", "MY1"}, {"ng", "NG1"}, {"nl", "NL1"}, {"no", "NO1"},
        {"nz", "NZ1"}, {"pa", "PA1"}, {"pe", "PE1"}, {"ph", "PH2"}, {"pl", "PL1"}, {"pt", "PT1"},
        {"ro", "RO1"}, {"rs", "RS1"}, {"sa", "SA2"}, {"se", "SE1"}, {"sg", "SG1"}, {"sk", "SK1"},
        {"sv", "SV1"}, {"th", "TH1"}, {"tr", "TR1"}, {"ua", "UA1"}, {"uk", "UK1"}, {"us", "US2"},
        {"uy", "UY1"}, {"vn", "VN1"}, {"za", "ZA1"}, {"usl", "US_LOCALS1"},
    };
    return m;
}

constexpr char kHost[] = "https://epgshare01.online/epgshare01/epg_ripper_";
constexpr char kTag[] = "#relay-fill-";

QString known(QString code)
{
    code = code.toLower();
    if (code == QLatin1String("gb")) code = QStringLiteral("uk");
    return files().contains(code) ? code : QString();
}

} // namespace

QString countryOf(const Channel &c)
{
    // "abc.us", "abc.us@East", "abc.us2": the country ends the id.
    static const QRegularExpression idEnd(QStringLiteral("\\.([A-Za-z]{2})\\d?(?:@[^@.]*)?$"));
    if (!c.tvgId.isEmpty()) {
        const auto m = idEnd.match(c.tvgId.trimmed());
        if (m.hasMatch()) {
            const QString k = known(m.captured(1));
            if (!k.isEmpty()) return k;
        }
    }
    // "US: ABC", "UK | BBC One", "[DE] ZDF", "(FR) TF1", "us - ABC".
    static const QRegularExpression prefix(
        QStringLiteral("^\\s*(?:[\\[(]([A-Za-z]{2})[\\])]|([A-Za-z]{2})\\s*(?:[:|]|\\s-\\s))\\s*\\S"));
    for (const QString &text : {c.name, c.group}) {
        const auto m = prefix.match(text);
        if (m.hasMatch()) {
            const QString k = known(m.captured(m.capturedLength(1) ? 1 : 2));
            if (!k.isEmpty()) return k;
        }
    }
    // A group named for the country alone: "US", "UK".
    const QString g = c.group.trimmed();
    if (g.size() == 2) return known(g);
    return {};
}

QString callSign(const QString &name)
{
    static const QRegularExpression re(QStringLiteral("\\(([KW][A-Z]{2,3})(?:-[A-Z]{1,3})?\\)"));
    const auto m = re.match(name);
    return m.hasMatch() ? m.captured(1) : QString();
}

QStringList callSignNames(const QString &cs)
{
    const QString b = cs.toLower();
    QStringList out{b};
    for (const char *suffix : {"dt", "hd", "tv", "ld", "cd", "lp", "fm", "d"}) out << b + QLatin1String(suffix);
    return out;
}

QString sourceFor(const QString &country)
{
    const QString file = files().value(country);
    if (file.isEmpty()) return {};
    return QString::fromLatin1(kHost) + file + QStringLiteral(".xml.gz") + QString::fromLatin1(kTag) + country;
}

QString fillCountry(const QString &source)
{
    const int i = source.lastIndexOf(QLatin1String(kTag));
    return i < 0 ? QString() : source.mid(i + int(sizeof(kTag)) - 1);
}

QString withoutTag(const QString &source)
{
    const int i = source.lastIndexOf(QLatin1String(kTag));
    return i < 0 ? source : source.left(i);
}

QStringList countries() { return files().keys(); }

QString nameKey(const QString &country, const QString &normalizedName)
{
    return QChar(0x1f) + country + QChar(0x1f) + normalizedName;
}

QStringList countriesToFill(const QVector<Channel> &channels, const QVector<bool> &unmatched, int minChannels, int limit)
{
    QHash<QString, int> count;
    for (int i = 0; i < channels.size() && i < unmatched.size(); ++i) {
        if (!unmatched[i]) continue;
        const QString c = countryOf(channels[i]);
        if (!c.isEmpty()) ++count[c];
        if (c == QLatin1String("us") && !callSign(channels[i].name).isEmpty()) ++count[QStringLiteral("usl")];
    }
    QList<QPair<int, QString>> ranked;
    for (auto it = count.cbegin(); it != count.cend(); ++it)
        if (it.value() >= minChannels && it.key() != QLatin1String("usl")) ranked.append({it.value(), it.key()});
    std::sort(ranked.begin(), ranked.end(), [](const auto &a, const auto &b) {
        return a.first != b.first ? a.first > b.first : a.second < b.second;
    });
    QStringList out;
    for (const auto &r : ranked) {
        if (out.size() >= limit) break;
        out << r.second;
    }
    // The local stations' guide is large and asks for its own check.
    if (count.value(QStringLiteral("usl")) >= minChannels) out << QStringLiteral("usl");
    return out;
}

QString titleKey(const QString &title)
{
    QString out;
    for (const QChar ch : title)
        if (ch.isLetterOrNumber()) out += ch.toLower();
    return out;
}

bool detectShift(const QVector<ShiftPair> &pairs, int *minutes, int *votes)
{
    constexpr qint64 kMax = 14 * 3600;
    QHash<int, int> tally;   // minutes -> titles that agree
    for (const ShiftPair &p : pairs) {
        QHash<QString, QVector<qint64>> byTitle;
        for (const Airing &a : p.provider) byTitle[a.title].append(a.start);
        for (const Airing &a : p.publicGuide) {
            QSet<int> seen;   // one vote per programme and shift
            for (qint64 s : byTitle.value(a.title)) {
                const qint64 d = s - a.start;
                if (d < -kMax || d > kMax || d % 900 != 0) continue;
                seen.insert(int(d / 60));
            }
            for (int m : seen) ++tally[m];
        }
    }
    int best = 0, bestVotes = 0, second = 0;
    for (auto it = tally.cbegin(); it != tally.cend(); ++it) {
        if (it.value() > bestVotes) { second = bestVotes; bestVotes = it.value(); best = it.key(); }
        else if (it.value() > second) second = it.value();
    }
    if (bestVotes < 40 || bestVotes < 2 * second) return false;
    if (minutes) *minutes = best;
    if (votes) *votes = bestVotes;
    return true;
}

} // namespace PublicGuides
