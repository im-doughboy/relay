#include "ChannelLogos.h"

#include "ChannelNames.h"
#include "epg/EpgMatcher.h"

#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QtConcurrent>
#include <QtDebug>

#include <functional>

namespace {

const char kChannelsUrl[] = "https://iptv-org.github.io/api/channels.json";
const char kLogosUrl[] = "https://iptv-org.github.io/api/logos.json";
const char kTreeUrl[] = "https://api.github.com/repos/tv-logo/tv-logos/git/trees/main?recursive=1";
const char kRawBase[] = "https://raw.githubusercontent.com/tv-logo/tv-logos/main/";

bool usableUrl(const QString &url)
{
    if (!url.startsWith(QLatin1String("https://")) && !url.startsWith(QLatin1String("http://"))) return false;
    for (const QChar c : url)
        if (c.isSpace()) return false;
    return true;
}

// Names too short to tell channels apart.
bool usableKey(const QString &key) { return key.size() >= 2; }

void addCandidate(QVector<LogoIndex::Candidate> &list, const QString &country, const QString &url)
{
    for (const auto &c : std::as_const(list))
        if (c.country == country && c.url == url) return;
    list.append({country, url});
}

// The network a US local station belongs to ("TX | Austin | ABC KVUE",
// "US: NBC 4 New York"), else empty. A station has no logo of its own in the
// open lists, so the network's does.
QString usNetwork(const QString &name, const QString &group)
{
    static const QRegularExpression network(
        QStringLiteral("(?<![A-Za-z])(ABC|CBS|NBC|FOX|PBS|CW|Telemundo|Univision)(?![A-Za-z])[^A-Za-z0-9]*([A-Za-z]+|[0-9]+)?"),
        QRegularExpression::CaseInsensitiveOption);
    const auto n = network.match(name);
    if (!n.hasMatch()) return {};
    const QString next = n.captured(2);
    // "FOX Sports" and "ABC Kids" are channels of their own, not stations.
    static const QSet<QString> others = {
        QStringLiteral("sports"), QStringLiteral("sport"),  QStringLiteral("news"),     QStringLiteral("business"),
        QStringLiteral("kids"),   QStringLiteral("family"), QStringLiteral("life"),     QStringLiteral("movies"),
        QStringLiteral("crime"),  QStringLiteral("nation"), QStringLiteral("universe"), QStringLiteral("golf"),
        QStringLiteral("soccer"), QStringLiteral("deportes"),
    };
    if (others.contains(next.toLower())) return {};

    // A US call sign (KVUE, WABC) says it's a station by itself.
    static const QRegularExpression callSign(QStringLiteral("(?<![A-Za-z0-9])[KW][A-Z]{2,3}(?![A-Za-z0-9])"));
    static const QSet<QString> words = {
        QStringLiteral("WEST"), QStringLiteral("WILD"), QStringLiteral("WIDE"), QStringLiteral("WEB"), QStringLiteral("WAR"),
        QStringLiteral("WWE"),  QStringLiteral("WNBA"), QStringLiteral("WOW"),  QStringLiteral("KIDS"),
    };
    for (auto it = callSign.globalMatch(name); it.hasNext();)
        if (!words.contains(it.next().captured())) return n.captured(1);

    // Without one, it takes both the US and a channel number: "US: NBC 4 New York".
    static const QRegularExpression us(QStringLiteral("(?<![A-Za-z])(US|USA)(?![A-Za-z])"));
    if (!next.isEmpty() && next.at(0).isDigit() && (us.match(name).hasMatch() || us.match(group).hasMatch()))
        return n.captured(1);
    return {};
}

// The league a game or team channel is for ("MLB 03", "... :MLS 01",
// "MLB | Boston Red Sox"), as the index's name for that league's own channel.
QString leagueChannel(const QString &name)
{
    static const QRegularExpression league(
        QStringLiteral("(?<![A-Za-z])(MLB|NBA|WNBA|MLS|NFL|NHL)(?:\\s*[0-9]{1,3}(?![0-9A-Za-z])|\\s*[|:])"));
    const QString code = league.match(name).captured(1);
    if (code.isEmpty()) return {};
    static const QHash<QString, QString> keys = {
        {QStringLiteral("MLB"), QStringLiteral("mlbnetwork")}, {QStringLiteral("NBA"), QStringLiteral("nba")},
        {QStringLiteral("WNBA"), QStringLiteral("wnbaleaguepass")}, {QStringLiteral("MLS"), QStringLiteral("mlslogo")},
        {QStringLiteral("NFL"), QStringLiteral("nflnetwork")}, {QStringLiteral("NHL"), QStringLiteral("nhlnetwork")},
    };
    return keys.value(code);
}

// The file paths in GitHub's tree listing of the logo repository.
QStringList pathsFromTree(const QByteArray &json)
{
    QStringList out;
    const QJsonArray tree = QJsonDocument::fromJson(json).object().value(QLatin1String("tree")).toArray();
    for (const QJsonValue &v : tree) {
        const QJsonObject o = v.toObject();
        const QString path = o.value(QLatin1String("path")).toString();
        if (o.value(QLatin1String("type")).toString() == QLatin1String("blob") && path.endsWith(QLatin1String(".png")))
            out << path;
    }
    return out;
}

}  // namespace

// ---- the index -------------------------------------------------------------------------

void LogoIndex::addIptvOrg(const QByteArray &channelsJson, const QByteArray &logosJson)
{
    // The best picture for each channel: its own (not a regional feed's), in
    // use, a format Qt reads everywhere (not SVG), and wide enough to look sharp.
    struct Best { int score = -1; QString url; };
    QHash<QString, Best> best;
    {
        const QJsonArray logos = QJsonDocument::fromJson(logosJson).array();
        for (const QJsonValue &v : logos) {
            const QJsonObject o = v.toObject();
            const QString format = o.value(QLatin1String("format")).toString().toUpper();
            if (format != QLatin1String("PNG") && format != QLatin1String("JPEG") && format != QLatin1String("WEBP")) continue;
            const QString url = o.value(QLatin1String("url")).toString();
            const QString id = o.value(QLatin1String("channel")).toString().toLower();
            if (id.isEmpty() || !usableUrl(url)) continue;
            int score = 0;
            if (o.value(QLatin1String("feed")).isNull()) score += 8;
            if (o.value(QLatin1String("in_use")).toBool()) score += 4;
            if (format == QLatin1String("PNG")) score += 1;
            score += qBound(0, o.value(QLatin1String("width")).toInt(), 512) / 128;
            Best &b = best[id];
            if (score > b.score) { b.score = score; b.url = url; }
        }
    }
    const QJsonArray channels = QJsonDocument::fromJson(channelsJson).array();
    for (const QJsonValue &v : channels) {
        const QJsonObject o = v.toObject();
        const QString id = o.value(QLatin1String("id")).toString().toLower();
        const auto it = best.constFind(id);
        if (it == best.constEnd()) continue;
        const QString country = ChannelNames::canonicalCountry(o.value(QLatin1String("country")).toString());
        m_byId.insert(id, it->url);
        QStringList names{o.value(QLatin1String("name")).toString()};
        for (const QJsonValue &alt : o.value(QLatin1String("alt_names")).toArray()) names << alt.toString();
        for (const QString &n : std::as_const(names)) {
            const QString key = EpgMatcher::normalize(n);
            if (usableKey(key)) addCandidate(m_byName[key], country, it->url);
        }
    }
}

void LogoIndex::addTvLogos(const QStringList &paths)
{
    static const QRegularExpression file(QStringLiteral("^countries/[^/]+/(.+)\\.png$"));
    static const QRegularExpression suffix(QStringLiteral("^(.+)-([a-z]{2,3})$"));
    static const QSet<QString> variants = {
        QStringLiteral("light"), QStringLiteral("dark"), QStringLiteral("white"), QStringLiteral("black"),
        QStringLiteral("old"),   QStringLiteral("alt"),
    };
    // One logo for each country and name: the shortest file name, which is the plain one.
    QHash<QString, QString> chosen;   // "GB|key" -> path
    for (const QString &path : paths) {
        const auto f = file.match(path);
        if (!f.hasMatch()) continue;
        const QString slug = f.captured(1);
        const auto s = suffix.match(slug);
        if (!s.hasMatch()) continue;
        const QString name = s.captured(1);
        if (variants.contains(name.section(QLatin1Char('-'), -1))) continue;
        const QString key = EpgMatcher::normalize(QString(name).replace(QLatin1Char('-'), QLatin1Char(' ')));
        if (!usableKey(key)) continue;
        const QString k = ChannelNames::canonicalCountry(s.captured(2)) + QLatin1Char('|') + key;
        const auto it = chosen.constFind(k);
        if (it == chosen.constEnd() || path.size() < it->size() || (path.size() == it->size() && path < *it))
            chosen.insert(k, path);
    }
    // Sorted, so the same list always gives the same index.
    QStringList keys = chosen.keys();
    keys.sort();
    for (const QString &k : std::as_const(keys)) {
        const int bar = k.indexOf(QLatin1Char('|'));
        const QString url = QString::fromLatin1(kRawBase) + chosen.value(k);
        if (usableUrl(url)) addCandidate(m_byName[k.mid(bar + 1)], k.left(bar), url);
    }
}

QString LogoIndex::find(const QString &tvgId, const QString &epgId, const QString &name, const QString &group,
                        QString *why) const
{
    for (const QString &raw : {tvgId, epgId}) {
        QString id = raw.trimmed().toLower();
        const int at = id.indexOf(QLatin1Char('@'));   // "cnn.us@sd" is the channel "cnn.us"
        if (at > 0) id.truncate(at);
        const auto it = m_byId.constFind(id);
        if (!id.isEmpty() && it != m_byId.constEnd()) return it.value();
    }

    // The name as written, then (when a short tag in front ends in | or :, such as
    // "Carib-AMP | CNN") the name after it, with the tag's country if it has one.
    struct Variant { QString name; QString hint; };
    QVector<Variant> variants{{name, ChannelNames::region(name)}};
    const int sep = name.indexOf(QRegularExpression(QStringLiteral("[|:]")));
    if (sep > 0 && sep <= 14) {
        const QString tag = name.left(sep).trimmed();
        QString tagHint;
        for (const QString &part : tag.split(QLatin1Char('-'), Qt::SkipEmptyParts))
            if (ChannelNames::isRegionCode(part)) tagHint = ChannelNames::canonicalCountry(part);
        variants.append({name.mid(sep + 1).trimmed(), tagHint});
    }

    QString reason = QStringLiteral("short");
    for (const Variant &v : std::as_const(variants)) {
        const QString key = EpgMatcher::normalize(v.name);
        if (!usableKey(key)) continue;
        const auto found = m_byName.constFind(key);
        if (found == m_byName.constEnd() || found->isEmpty()) { reason = QStringLiteral("unknown"); continue; }
        const QVector<Candidate> &cands = *found;

        // Which country does the channel say it's from?
        QString hint = v.hint;
        if (hint.isEmpty()) {
            const QString suffix = tvgId.section(QLatin1Char('.'), -1).section(QLatin1Char('@'), 0, 0);
            if (tvgId.contains(QLatin1Char('.')) && suffix.size() >= 2 && suffix.size() <= 3)
                hint = ChannelNames::canonicalCountry(suffix);
        }
        if (hint.isEmpty()) {
            // A group named "US", "UK Entertainment": only when it points at exactly one of the candidates.
            QString only;
            int hits = 0;
            for (const QString &tok : group.split(QRegularExpression(QStringLiteral("[^A-Za-z]+")), Qt::SkipEmptyParts)) {
                if (tok.size() < 2 || tok.size() > 3 || tok != tok.toUpper()) continue;
                const QString cc = ChannelNames::canonicalCountry(tok);
                for (const Candidate &c : cands)
                    if (c.country == cc && only != cc) { only = cc; ++hits; break; }
            }
            if (hits == 1) hint = only;
        }

        // The international picture (tv-logos' "international" folder) suits any country.
        auto international = [&]() -> QString {
            for (const Candidate &c : cands)
                if (c.country == QLatin1String("INT")) return c.url;
            return {};
        };
        if (!hint.isEmpty()) {
            for (const Candidate &c : cands)
                if (c.country == hint) return c.url;
            // Known only in other countries: fine when it's the one channel of that name anywhere.
            const QString intl = international();
            if (!intl.isEmpty()) return intl;
            if (cands.size() == 1) return cands.first().url;
            reason = QStringLiteral("other-country");
            continue;
        }
        // No hint: when every candidate is from one place, or there's the international one.
        bool oneCountry = true;
        for (const Candidate &c : cands)
            if (c.country != cands.first().country) { oneCountry = false; break; }
        if (oneCountry) return cands.first().url;
        const QString intl = international();
        if (!intl.isEmpty()) return intl;
        reason = QStringLiteral("ambiguous");
    }

    // Failing its own name: a US station's network, a game or team channel's league.
    const QString network = usNetwork(name, group);
    for (const QString &key : {network.isEmpty() ? QString() : EpgMatcher::normalize(network), leagueChannel(name)})
        for (const Candidate &c : m_byName.value(key))
            if (c.country == QLatin1String("US")) return c.url;
    if (why) *why = reason;
    return {};
}

QByteArray LogoIndex::serialize() const
{
    QByteArray out = "RelayLogos 1 " + QByteArray::number(built.toSecsSinceEpoch()) + '\n';
    QStringList ids = m_byId.keys();
    ids.sort();
    for (const QString &id : std::as_const(ids))
        out += "I\t" + id.toUtf8() + '\t' + m_byId.value(id).toUtf8() + '\n';
    QStringList names = m_byName.keys();
    names.sort();
    for (const QString &n : std::as_const(names))
        for (const Candidate &c : m_byName.value(n))
            out += "N\t" + n.toUtf8() + '\t' + c.country.toUtf8() + '\t' + c.url.toUtf8() + '\n';
    return out;
}

LogoIndex LogoIndex::parse(const QByteArray &data)
{
    LogoIndex idx;
    const QList<QByteArray> lines = data.split('\n');
    if (lines.isEmpty() || !lines.first().startsWith("RelayLogos 1 ")) return idx;
    idx.built = QDateTime::fromSecsSinceEpoch(lines.first().mid(13).toLongLong());
    for (qsizetype i = 1; i < lines.size(); ++i) {
        const QList<QByteArray> f = lines[i].split('\t');
        if (f.size() == 3 && f[0] == "I") idx.m_byId.insert(QString::fromUtf8(f[1]), QString::fromUtf8(f[2]));
        else if (f.size() == 4 && f[0] == "N")
            idx.m_byName[QString::fromUtf8(f[1])].append({QString::fromUtf8(f[2]), QString::fromUtf8(f[3])});
    }
    return idx;
}

// ---- fetching and keeping it ---------------------------------------------------------

LogoService::LogoService(const QString &dataDir, QObject *parent)
    : QObject(parent), m_file(dataDir + QStringLiteral("/logos-index.txt"))
{
}

void LogoService::setEnabled(bool enabled)
{
    if (enabled == m_enabled) return;
    m_enabled = enabled;
    if (!enabled) {
        const bool had = m_index != nullptr;
        m_index.reset();
        if (had) emit indexChanged();
        return;
    }
    load();
}

void LogoService::load()
{
    auto *watch = new QFutureWatcher<LogoIndex>(this);
    connect(watch, &QFutureWatcherBase::finished, this, [this, watch] {
        watch->deleteLater();
        if (!m_enabled) return;
        LogoIndex idx = watch->result();
        const bool fresh = !idx.isEmpty() && idx.built.isValid() && idx.built.daysTo(QDateTime::currentDateTime()) < kRefreshDays;
        if (!idx.isEmpty()) {
            m_index = std::make_shared<const LogoIndex>(std::move(idx));
            emit indexChanged();
        }
        if (!fresh) fetch();
    });
    const QString file = m_file;
    watch->setFuture(QtConcurrent::run([file] {
        QFile f(file);
        return f.open(QIODevice::ReadOnly) ? LogoIndex::parse(f.readAll()) : LogoIndex();
    }));
}

void LogoService::fetch()
{
    if (m_busy || !m_enabled) return;
    // A failed try waits a day, so a computer without a network isn't asked again at every start.
    const QFileInfo tried(m_file + QStringLiteral(".try"));
    if (tried.exists() && tried.lastModified().secsTo(QDateTime::currentDateTime()) < 24 * 3600) return;
    { QSaveFile f(m_file + QStringLiteral(".try")); if (f.open(QIODevice::WriteOnly)) { f.write("1"); f.commit(); } }
    m_busy = true;
    if (!m_net) m_net = new QNetworkAccessManager(this);

    struct State { QByteArray channels, logos, tree; };
    auto state = std::make_shared<State>();
    const QPointer<LogoService> self(this);
    const QUrl urls[3] = {QUrl(QString::fromLatin1(kChannelsUrl)), QUrl(QString::fromLatin1(kLogosUrl)),
                          QUrl(QString::fromLatin1(kTreeUrl))};
    // One after the other, so only one of the big lists is in memory at a time.
    auto step = std::make_shared<std::function<void(int)>>();
    const std::weak_ptr<std::function<void(int)>> weakStep = step;
    *step = [self, state, weakStep, urls](int n) {
        if (!self) return;
        if (n == 3) {
            self->build(state->channels, state->logos, state->tree);
            return;
        }
        QNetworkRequest req(urls[n]);
        req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Relay"));
        req.setRawHeader("Accept", n == 2 ? "application/vnd.github+json" : "application/json");
        req.setTransferTimeout(90000);
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        QNetworkReply *reply = self->m_net->get(req);
        const auto keep = weakStep.lock();   // the next step lives while this request does
        QObject::connect(reply, &QNetworkReply::finished, self.data(), [self, state, keep, reply, n] {
            reply->deleteLater();
            if (!self) return;
            if (reply->error() != QNetworkReply::NoError) {
                qWarning().noquote() << "Logos: couldn't fetch part" << (n + 1) << "of 3:" << reply->errorString();
                self->m_busy = false;
                return;
            }
            const QByteArray body = reply->readAll();
            (n == 0 ? state->channels : n == 1 ? state->logos : state->tree) = body;
            (*keep)(n + 1);
        });
    };
    (*step)(0);
}

void LogoService::build(const QByteArray &channels, const QByteArray &logos, const QByteArray &tree)
{
    auto *watch = new QFutureWatcher<LogoIndex>(this);
    connect(watch, &QFutureWatcherBase::finished, this, [this, watch] {
        watch->deleteLater();
        m_busy = false;
        LogoIndex idx = watch->result();
        if (idx.isEmpty() || !m_enabled) return;
        qInfo().noquote() << "Logos: index built," << idx.size() << "entries";
        m_index = std::make_shared<const LogoIndex>(std::move(idx));
        emit indexChanged();
    });
    const QString file = m_file;
    watch->setFuture(QtConcurrent::run([channels, logos, tree, file] {
        LogoIndex idx;
        idx.addTvLogos(pathsFromTree(tree));      // first: these are the tidier pictures
        idx.addIptvOrg(channels, logos);
        idx.built = QDateTime::currentDateTime();
        if (!idx.isEmpty()) {
            QSaveFile f(file);
            if (f.open(QIODevice::WriteOnly)) { f.write(idx.serialize()); f.commit(); }
        }
        return idx;
    }));
}
