#include "ChannelMatch.h"

#include <QHash>
#include <QRegularExpression>
#include <QStringList>

namespace {

// Country and region tags as playlists write them.
const QHash<QString, QString> &regions()
{
    static const QHash<QString, QString> map = [] {
        QHash<QString, QString> m;
        const char *rows[] = {
            "us usa", "uk gb gbr", "ca can canada", "de ger deu germany", "fr fra france", "es esp spain", "it ita italy",
            "pt por portugal", "nl ned nld netherlands", "be bel belgium", "ch sui switzerland", "at aut austria",
            "se swe sweden", "no nor norway", "dk den dnk denmark", "fi fin finland", "pl pol poland", "tr tur turkey",
            "gr gre grc greece", "ro rou romania", "ru rus russia", "ua ukr ukraine", "in ind india", "pk pak pakistan",
            "ar ara arabic", "mx mex mexico", "br bra brazil", "au aus australia", "nz nzl", "ie irl ireland", "za rsa",
            "il isr israel", "al alb albania", "rs srb serbia", "hr cro croatia", "hu hun hungary", "cz cze czech",
            "sk svk slovakia", "bg bul bulgaria", "ir irn iran", "af afg afghanistan", "ph phi philippines",
            "lat latam latino", "co colombia", "cl chile", "pe peru", "jp japan", "kr korea", "cn china",
        };
        for (const char *row : rows) {
            const QStringList names = QString::fromLatin1(row).split(QLatin1Char(' '));
            for (const QString &n : names) m.insert(n, names.first());
        }
        return m;
    }();
    return map;
}

// 0: not a quality word; otherwise its quality (9: says nothing about which).
int qualityWord(const QString &w)
{
    static const QHash<QString, int> map = {
        {QStringLiteral("8k"), 4}, {QStringLiteral("4k"), 4}, {QStringLiteral("uhd"), 4}, {QStringLiteral("2160p"), 4},
        {QStringLiteral("fhd"), 3}, {QStringLiteral("1080p"), 3}, {QStringLiteral("1080i"), 3}, {QStringLiteral("fullhd"), 3},
        {QStringLiteral("hd"), 2}, {QStringLiteral("720p"), 2}, {QStringLiteral("sd"), 1}, {QStringLiteral("480p"), 1},
        {QStringLiteral("576p"), 1}, {QStringLiteral("hq"), 9}, {QStringLiteral("lq"), 1}, {QStringLiteral("hevc"), 9},
        {QStringLiteral("h264"), 9}, {QStringLiteral("h265"), 9}, {QStringLiteral("x265"), 9}, {QStringLiteral("50fps"), 9},
        {QStringLiteral("60fps"), 9}, {QStringLiteral("raw"), 9}, {QStringLiteral("backup"), 9},
    };
    return map.value(w);
}

const QRegularExpression &separators()
{
    static const QRegularExpression re(QStringLiteral("[^\\p{L}\\p{N}]+"));
    return re;
}

// Lower case without accents; superscripts (ᴴᴰ) become plain letters.
QString fold(const QString &s)
{
    QString out;
    for (const QChar c : s.normalized(QString::NormalizationForm_KD))
        if (c.category() != QChar::Mark_NonSpacing) out += c.toLower();
    return out;
}

// "US:", "UK |", "[DE]", "(FR)", "US -" at the start; returns the region, and takes it off.
QString takeRegion(QString *s)
{
    static const QRegularExpression tag(
        QStringLiteral("^\\s*(?:[\\[(|]\\s*([a-z]{2,11})\\s*[\\])|]|([a-z]{2,11})\\s*(?:[:|★•]|\\s[-–]\\s))\\s*"));
    const QRegularExpressionMatch m = tag.match(*s);
    if (!m.hasMatch()) return QString();
    const QString region = regions().value(m.captured(1).isEmpty() ? m.captured(2) : m.captured(1));
    if (!region.isEmpty()) s->remove(0, m.capturedEnd());
    return region;
}

QString idCountry(const QString &tvgId)
{
    const QString last = tvgId.toLower().section(QLatin1Char('.'), -1);
    return last == tvgId.toLower() ? QString() : regions().value(last);
}

} // namespace

namespace ChannelMatch {

Name parse(const QString &name, const QString &group)
{
    Name out;
    static const QRegularExpression heading(QStringLiteral("^\\s*([#=*~_▬━─-])\\s*\\1"));
    if (heading.match(name).hasMatch()) return out;

    QString s = fold(name);
    out.region = takeRegion(&s);
    // "CNN (US)", "CNN [UK]".
    static const QRegularExpression bracket(QStringLiteral("[\\[(]\\s*([a-z]{2,11})\\s*[\\])]"));
    QRegularExpressionMatch m = bracket.match(s);
    if (m.hasMatch() && regions().contains(m.captured(1))) {
        if (out.region.isEmpty()) out.region = regions().value(m.captured(1));
        s.replace(m.capturedStart(), m.capturedLength(), QStringLiteral(" "));
    }
    if (out.region.isEmpty()) {
        QString g = fold(group);
        out.region = takeRegion(&g);
        if (out.region.isEmpty()) {
            // "USA NFL GAMES": a first word, unless it's a short one that is also an ordinary word.
            const QString first = g.split(separators(), Qt::SkipEmptyParts).value(0);
            if (first.size() >= 3 || first == QLatin1String("us") || first == QLatin1String("uk"))
                out.region = regions().value(first);
        }
    }

    s.replace(QLatin1String("full hd"), QLatin1String("fhd"));
    s.replace(QLatin1Char('+'), QStringLiteral(" plus "));   // "Sky Cinema +1" isn't "Sky Cinema 1"
    s.replace(QLatin1Char('&'), QStringLiteral(" and "));
    QStringList kept;
    for (const QString &w : s.split(separators(), Qt::SkipEmptyParts)) {
        const int q = qualityWord(w);
        if (q == 0) kept << w;
        else if (q < 9) out.quality = qMax(out.quality, q);
    }
    out.key = kept.join(QString());
    return out;
}

Match compare(const Name &a, const QString &idA, const Name &b, const QString &idB)
{
    if (a.key.isEmpty() || a.key != b.key) return No;
    if (!a.region.isEmpty() && !b.region.isEmpty() && a.region != b.region) return No;
    const QString ca = idCountry(idA), cb = idCountry(idB);
    if (!ca.isEmpty() && !cb.isEmpty() && ca != cb) return No;
    if (!idA.isEmpty() && idA.compare(idB, Qt::CaseInsensitive) == 0) return Same;
    return a.region == b.region ? Same : Maybe;   // one says its country, the other doesn't
}

QString qualityLabel(int q)
{
    static const char *names[] = {"", "SD", "HD", "FHD", "4K"};
    return QString::fromLatin1(names[qBound(0, q, 4)]);
}

} // namespace ChannelMatch
