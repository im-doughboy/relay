#include "ChannelNames.h"
#include "EventNames.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>

namespace ChannelNames {

namespace {

// Country and region tags playlists put in front of a name, upper case as
// they are written ("US |", "[DE]", "EX-YU:"). Only these are taken off, so
// "ESPN: College Extra" keeps ESPN.
const QSet<QString> &regions()
{
    static const QSet<QString> s = [] {
        const char *codes[] = {
            "AD","AE","AF","AG","AL","AM","AO","AR","AT","AU","AZ","BA","BB","BD","BE","BF","BG","BH",
            "BI","BJ","BN","BO","BR","BS","BW","BY","BZ","CA","CD","CF","CG","CH","CI","CL","CM","CN",
            "CO","CR","CU","CV","CY","CZ","DE","DJ","DK","DO","DZ","EC","EE","EG","ER","ES","ET","FI",
            "FJ","FR","GA","GB","GE","GH","GM","GN","GQ","GR","GT","GY","HK","HN","HR","HT","HU","ID",
            "IE","IL","IN","IQ","IR","IS","IT","JM","JO","JP","KE","KG","KH","KP","KR","KW","KZ","LA",
            "LB","LK","LR","LS","LT","LU","LV","LY","MA","MC","MD","ME","MG","MK","ML","MM","MN","MO",
            "MR","MT","MU","MV","MW","MX","MY","MZ","NA","NE","NG","NI","NL","NO","NP","NZ","OM","PA",
            "PE","PG","PH","PK","PL","PR","PS","PT","PY","QA","RO","RS","RU","RW","SA","SD","SE","SG",
            "SI","SK","SL","SN","SO","SR","SV","SY","SZ","TD","TG","TH","TJ","TM","TN","TR","TT","TW",
            "TZ","UA","UG","US","UY","UZ","VE","VN","YE","ZA","ZM","ZW",
            // What IPTV lists use besides ISO codes.
            "UK","EU","USA","GBR","LAT","LATAM","ARB","ARAB","EXYU","EX-YU","AFR","ASIA","INT","NORDIC",
        };
        QSet<QString> out;
        for (const char *c : codes) out.insert(QString::fromLatin1(c));
        return out;
    }();
    return s;
}

const QString kQuality = QStringLiteral(
    "(?:fhd|uhd|hd|sd|hq|4k|8k|hevc|h\\.?26[45]|x26[45]|raw|\\d{3,4}[pi]|\\d{2,3}\\s?fps)");

// A quality tag standing as a word of its own.
const QRegularExpression &qualityWord()
{
    static const QRegularExpression re(
        QStringLiteral("(?<![\\p{L}\\p{N}])") + kQuality + QStringLiteral("(?![\\p{L}\\p{N}])"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    return re;
}

const QRegularExpression &qualityWhole()
{
    static const QRegularExpression re(
        QStringLiteral("^") + kQuality + QStringLiteral("$"),
        QRegularExpression::CaseInsensitiveOption);
    return re;
}

// Emoji, symbols and invisible marks. Box-drawing bars stand for "|".
QString withoutDecoration(const QString &in)
{
    QString out;
    out.reserve(in.size());
    for (int i = 0; i < in.size(); ++i) {
        uint u = in.at(i).unicode();
        if (QChar::isHighSurrogate(u) && i + 1 < in.size() && QChar::isLowSurrogate(in.at(i + 1).unicode())) {
            u = QChar::surrogateToUcs4(QChar(ushort(u)), in.at(i + 1));
            ++i;
        }
        if (u >= 0x2500 && u <= 0x257F) { out.append(QLatin1Char('|')); continue; }
        if (u >= 0xFE00 && u <= 0xFE0F) continue;                 // variation selectors
        if (u == 0xB0) { out.append(QChar(ushort(u))); continue; }  // degree sign
        switch (QChar::category(u)) {
        case QChar::Symbol_Other:
        case QChar::Symbol_Modifier:
        case QChar::Other_Format:
        case QChar::Other_Surrogate:
        case QChar::Other_PrivateUse:
        case QChar::Other_NotAssigned:
            out.append(QLatin1Char(' '));
            break;
        default:
            if (QChar::requiresSurrogates(u)) {
                out.append(QChar(QChar::highSurrogate(u)));
                out.append(QChar(QChar::lowSurrogate(u)));
            } else {
                out.append(QChar(ushort(u)));
            }
        }
    }
    return out;
}

// "[HD]", "(US)", "[]": a bracket holding only region or quality tags.
bool tagOnlyBracket(const QString &inner, bool keepQuality)
{
    static const QRegularExpression split(QStringLiteral("[^\\p{L}\\p{N}.\\-]+"),
                                          QRegularExpression::UseUnicodePropertiesOption);
    const QStringList parts = inner.split(split, Qt::SkipEmptyParts);
    for (const QString &p : parts) {
        const bool region = p == p.toUpper() && regions().contains(p);
        const bool quality = !keepQuality && qualityWhole().match(p).hasMatch();
        if (!region && !quality) return false;
    }
    return true;
}

}  // namespace

QString clean(const QString &raw, const QStringList &userRules, bool keepQuality)
{
    // An event channel shows its event, not the provider's long label with its times.
    const QString event = EventNames::shortName(raw);
    if (!event.isEmpty()) return event;
    static const QRegularExpression brackets(QStringLiteral("\\[([^\\]]*)\\]|\\(([^)]*)\\)"));
    static const QRegularExpression prefix(
        QStringLiteral("^\\s*([A-Za-z]{2,5}(?:-[A-Za-z]{2,4})?)\\s*(?:[:|]|\\s[-\\x{2013}\\x{2014}]\\s)\\s*"),
        QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression spaces(QStringLiteral("\\s+"));
    static const QRegularExpression edges(
        QStringLiteral("^[\\s\\-\\x{2013}\\x{2014}:|\\x{B7}\\x{2022}/]+|[\\s\\-\\x{2013}\\x{2014}:|\\x{B7}\\x{2022}/]+$"),
        QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression emptyBrackets(QStringLiteral("\\[\\s*\\]|\\(\\s*\\)"));

    QString s = withoutDecoration(raw.normalized(QString::NormalizationForm_KC));

    for (const QString &rule : userRules) {
        const QString r = rule.trimmed();
        if (!r.isEmpty()) s.remove(r, Qt::CaseInsensitive);
    }

    // Brackets that hold nothing but region or quality tags.
    QString t;
    qsizetype last = 0;
    for (auto it = brackets.globalMatch(s); it.hasNext();) {
        const auto m = it.next();
        const QString inner = m.captured(1).isNull() ? m.captured(2) : m.captured(1);
        if (tagOnlyBracket(inner, keepQuality)) {
            t += QStringView(s).mid(last, m.capturedStart() - last);
            t += QLatin1Char(' ');
            last = m.capturedEnd();
        }
    }
    t += QStringView(s).mid(last);
    s = t;

    // A country tag in front: "US | ", "DE: ", "EX-YU - ".
    for (int i = 0; i < 2; ++i) {
        const auto m = prefix.match(s);
        if (!m.hasMatch()) break;
        const QString tag = m.captured(1);
        if (tag != tag.toUpper() || !regions().contains(tag)) break;
        s.remove(0, m.capturedEnd());
    }

    if (!keepQuality) {
        // The first word stays: "HD Movies" is a name, "Sky Sports HD" is a tag.
        const QString lead = s.trimmed();
        const qsizetype firstAt = s.indexOf(lead.left(1));
        QString u;
        qsizetype from = 0;
        for (auto it = qualityWord().globalMatch(s); it.hasNext();) {
            const auto m = it.next();
            if (m.capturedStart() <= firstAt) continue;
            u += QStringView(s).mid(from, m.capturedStart() - from);
            from = m.capturedEnd();
        }
        u += QStringView(s).mid(from);
        s = u;
    }

    s.remove(emptyBrackets);
    s.replace(spaces, QStringLiteral(" "));
    s.remove(edges);
    return s.isEmpty() ? raw : s;
}

QString canonicalCountry(const QString &code)
{
    const QString u = code.trimmed().toUpper();
    if (u == QLatin1String("UK") || u == QLatin1String("GBR")) return QStringLiteral("GB");
    if (u == QLatin1String("USA")) return QStringLiteral("US");
    return u;
}

bool isRegionCode(const QString &code)
{
    return regions().contains(code.trimmed().toUpper());
}

QString region(const QString &raw)
{
    static const QRegularExpression prefix(
        QStringLiteral("^\\s*([A-Za-z]{2,5}(?:-[A-Za-z]{2,4})?)\\s*(?:[:|]|\\s[-\\x{2013}\\x{2014}]\\s)"),
        QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression bracket(QStringLiteral("\\[([^\\]]*)\\]|\\(([^)]*)\\)"));
    static const QRegularExpression split(QStringLiteral("[^\\p{L}\\p{N}\\-]+"),
                                          QRegularExpression::UseUnicodePropertiesOption);
    const QString s = withoutDecoration(raw.normalized(QString::NormalizationForm_KC));
    const auto m = prefix.match(s);
    if (m.hasMatch()) {
        const QString tag = m.captured(1);
        if (tag == tag.toUpper() && regions().contains(tag)) return canonicalCountry(tag);
    }
    for (auto it = bracket.globalMatch(s); it.hasNext();) {
        const auto b = it.next();
        const QString inner = b.captured(1).isNull() ? b.captured(2) : b.captured(1);
        for (const QString &p : inner.split(split, Qt::SkipEmptyParts))
            if (p == p.toUpper() && regions().contains(p)) return canonicalCountry(p);
    }
    return {};
}

QVector<QString> cleanAll(const QVector<Channel> &channels, const QStringList &userRules)
{
    const qsizetype n = channels.size();
    QVector<QString> out(n);
    for (qsizetype i = 0; i < n; ++i) out[i] = clean(channels[i].name, userRules, false);

    auto collisions = [&](const QVector<qsizetype> &only) {
        // Keys (group + name) that more than one different playlist name maps to.
        QHash<QString, QString> seen;
        QSet<QString> bad;
        auto visit = [&](qsizetype i) {
            const QString k = channels[i].group + QLatin1Char('\n') + out[i].toLower();
            const auto it = seen.constFind(k);
            if (it == seen.constEnd()) seen.insert(k, channels[i].name);
            else if (it.value() != channels[i].name) bad.insert(k);
        };
        if (only.isEmpty()) for (qsizetype i = 0; i < n; ++i) visit(i);
        else for (qsizetype i : only) visit(i);
        return bad;
    };
    auto keyOf = [&](qsizetype i) { return channels[i].group + QLatin1Char('\n') + out[i].toLower(); };

    // Pass 1: names that now look the same only because a tag went. Keep tags.
    const QSet<QString> bad = collisions({});
    if (bad.isEmpty()) return out;
    QVector<qsizetype> redone;
    for (qsizetype i = 0; i < n; ++i)
        if (bad.contains(keyOf(i))) {
            out[i] = clean(channels[i].name, userRules, true);
            redone.append(i);
        }

    // Pass 2: still the same (a different tag was the only difference): as the playlist has it.
    const QSet<QString> still = collisions(redone);
    if (!still.isEmpty())
        for (qsizetype i : redone)
            if (still.contains(keyOf(i))) out[i] = channels[i].name;
    return out;
}

}  // namespace ChannelNames
