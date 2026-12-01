#include "Previews.h"

#include "VodService.h"
#include "app/AppSettings.h"
#include "app/Parental.h"

#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QTimer>
#include <QUrl>
#include <QtDebug>

#include <algorithm>
#include <memory>
#include <utility>

namespace {
constexpr int kLength = 30;                       // seconds
constexpr qint64 kAccountMs = 60 * 1000;          // an account's numbers are asked for again after this
constexpr qint64 kLingerMs = 90 * 1000;           // a closed connection may still be counted this long
constexpr qint64 kBadMs = 10 * 60 * 1000;
constexpr int kMaxSpots = 3000;
qint64 now() { return QDateTime::currentMSecsSinceEpoch(); }
} // namespace

Previews::Previews(VodService *vod, AppSettings *settings, Parental *parental, const QString &dataDir, QObject *parent)
    : QObject(parent), m_vod(vod), m_settings(settings), m_parental(parental),
      m_file(dataDir + QStringLiteral("/previews.json")), m_net(new QNetworkAccessManager(this)), m_saveTimer(new QTimer(this))
{
    m_saveTimer->setSingleShot(true);
    m_saveTimer->setInterval(5000);
    connect(m_saveTimer, &QTimer::timeout, this, &Previews::save);
    load();
}

Previews::~Previews() { if (m_saveTimer->isActive()) save(); }

bool Previews::enabled() const { return QSettings().value(QStringLiteral("vod/previews"), true).toBool(); }

void Previews::setEnabled(bool on)
{
    if (on == enabled()) return;
    QSettings().setValue(QStringLiteral("vod/previews"), on);
    emit enabledChanged();
}

void Previews::setPlaying(const QStringList &ids)
{
    if (ids == m_playing) return;
    for (const QString &id : std::as_const(m_playing))
        if (ids.count(id) < m_playing.count(id)) m_closedAt.insert(accountOf(id), now());
    m_playing = ids;
    emit playingChanged();
}

// ---- what, and whether ------------------------------------------------------------------------

QVariantMap Previews::sceneOf(const QVariantMap &d)
{
    auto scene = [](const QVariantMap &m, int episode) {
        // In progress: the half minute before where it stopped.
        const double pos = m.value(QStringLiteral("pos")).toDouble();
        const bool going = pos > 60 && !m.value(QStringLiteral("watched")).toBool();
        double length = m.value(QStringLiteral("dur")).toDouble();
        if (length <= 0) length = VodService::lengthFromText(m.value(QStringLiteral("duration")).toString());
        return QVariantMap{{QStringLiteral("episodeIndex"), episode},
                           {QStringLiteral("from"), going ? pos - kLength : -1.0},
                           {QStringLiteral("duration"), length}};
    };
    auto hasFile = [](const QVariantMap &m) { return !m.value(QStringLiteral("url")).toString().isEmpty(); };

    if (d.value(QStringLiteral("kind")).toString() == QLatin1String("movie"))
        return hasFile(d) ? scene(d, -1) : QVariantMap();

    const QVariantList episodes = d.value(QStringLiteral("episodes")).toList();
    const int resume = d.value(QStringLiteral("resumeIndex"), -1).toInt();
    if (resume >= 0 && resume < episodes.size() && hasFile(episodes[resume].toMap())) {
        const QVariantMap s = scene(episodes[resume].toMap(), resume);
        if (s.value(QStringLiteral("from")).toDouble() >= 0) return s;
    }
    // The first episode (specials, season 0, only when there's nothing else).
    int first = -1;
    std::pair<int, int> at;
    for (int i = 0; i < episodes.size(); ++i) {
        const QVariantMap e = episodes[i].toMap();
        const int season = e.value(QStringLiteral("season")).toInt();
        const std::pair<int, int> here{season > 0 ? season : 9999, e.value(QStringLiteral("episode")).toInt()};
        if (first < 0 || here < at) { first = i; at = here; }
    }
    if (first < 0 || !hasFile(episodes[first].toMap())) return {};
    QVariantMap e = episodes[first].toMap();
    e.remove(QStringLiteral("pos"));
    return scene(e, first);
}

bool Previews::adultRated(const QVariantMap &d)
{
    static const QSet<QString> adult{
        QStringLiteral("R"), QStringLiteral("NC-17"), QStringLiteral("NC17"), QStringLiteral("X"), QStringLiteral("XXX"),
        QStringLiteral("TV-MA"), QStringLiteral("18"), QStringLiteral("18+"), QStringLiteral("R18"), QStringLiteral("R18+"),
        QStringLiteral("R-18"), QStringLiteral("X18"), QStringLiteral("X18+"), QStringLiteral("AO"), QStringLiteral("18A"),
        QStringLiteral("K-18"), QStringLiteral("K18"), QStringLiteral("FSK18"), QStringLiteral("FSK 18"), QStringLiteral("-18"),
        QStringLiteral("VM18"), QStringLiteral("A"), QStringLiteral("R21"), QStringLiteral("21+"), QStringLiteral("M18")};
    if (adult.contains(d.value(QStringLiteral("certification")).toString().trimmed().toUpper())) return true;
    // A provider's own words for it.
    static const QRegularExpression words(QStringLiteral("(^|\\W)(xxx|adults?|porn\\w*|erotic\\w*|18\\+|\\+18)(\\W|$)"),
                                          QRegularExpression::CaseInsensitiveOption);
    if (words.match(d.value(QStringLiteral("genre")).toString()).hasMatch()
        || words.match(d.value(QStringLiteral("category")).toString()).hasMatch()) return true;
    static const QRegularExpression marked(QStringLiteral("(^|\\W)(xxx|18\\+|\\+18)(\\W|$)"),
                                           QRegularExpression::CaseInsensitiveOption);
    return marked.match(d.value(QStringLiteral("title")).toString()).hasMatch();
}

bool Previews::allowed(const QVariantMap &d) const
{
    if (!enabled() || sceneOf(d).isEmpty()) return false;
    if (m_parental && !m_parental->unlocked()) {
        const QString kind = d.value(QStringLiteral("kind")).toString(), id = d.value(QStringLiteral("id")).toString();
        if (m_vod->titleBlocked(kind, id)) return false;
        QVariantMap named = d;
        named.insert(QStringLiteral("category"), m_vod->categoryNameOf(kind, id));
        if (adultRated(named)) return false;
    }
    return true;
}

// ---- connections ------------------------------------------------------------------------------

bool Previews::loginOf(const QString &id, XtreamParser::Credentials *c) const
{
    const AppSettings::Source s = m_settings->source(id);
    if (s.type == QLatin1String("xtream")) {
        if (s.output == QLatin1String("portal") || s.server.isEmpty()) return false;
        c->server = s.server;
        c->username = s.user;
        c->password = s.password;
        return true;
    }
    return s.type == QLatin1String("m3u") && !s.m3u.isEmpty()
        && XtreamParser::credentialsFromPlaylistUrl(QUrl::fromUserInput(s.m3u), c);
}

QString Previews::accountOf(const QString &id) const
{
    XtreamParser::Credentials c;
    if (!loginOf(id, &c)) return id;
    return XtreamParser::normalizeServer(c.server).host().toLower() + QLatin1Char('|') + c.username;
}

int Previews::usedHere(const QString &account) const
{
    int n = 0;
    for (const QString &id : m_playing)
        if (accountOf(id) == account) ++n;
    if (m_recording)
        for (const QString &id : m_settings->playlistIds())
            if (accountOf(id) == account && m_recording(id)) ++n;
    return n;
}

bool Previews::parseAccount(const QByteArray &json, int *limit, int *active)
{
    const QJsonValue v = QJsonDocument::fromJson(json).object().value(QLatin1String("user_info"));
    if (!v.isObject()) return false;
    const QJsonObject o = v.toObject();   // numbers, or numbers in quotes
    *limit = qMax(1, o.value(QLatin1String("max_connections")).toVariant().toString().toInt());
    *active = qMax(0, o.value(QLatin1String("active_cons")).toVariant().toString().toInt());
    return true;
}

void Previews::refreshAccounts(const QSet<QString> &ids, std::function<void()> then)
{
    auto left = std::make_shared<int>(1);
    auto finished = [left, then] { if (--*left == 0) then(); };
    QSet<QString> asked;
    for (const QString &id : ids) {
        XtreamParser::Credentials c;
        if (!loginOf(id, &c)) continue;
        const QString account = accountOf(id);
        if (asked.contains(account) || now() - m_accounts.value(account).at < kAccountMs) continue;
        asked.insert(account);
        ++*left;
        QNetworkRequest req(XtreamParser::apiUrl(c));
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        req.setTransferTimeout(5000);
        QNetworkReply *r = m_net->get(req);
        connect(r, &QNetworkReply::finished, this, [this, r, account, finished] {
            r->deleteLater();
            Known &k = m_accounts[account];
            int limit = 1, active = 0;
            if (r->error() == QNetworkReply::NoError && parseAccount(r->read(1 << 20), &limit, &active)) {
                k.account.limit = limit;
                // Other devices: what's in use besides Relay's own. Just after
                // Relay closed one the provider may still count it.
                const bool lingering = now() - m_closedAt.value(account) < kLingerMs;
                if (!lingering || !k.measured)
                    k.account.elsewhere = qMax(0, active - usedHere(account) - (lingering ? 1 : 0));
                k.measured = k.measured || !lingering;
            }
            k.at = now();   // no answer either: not asked again at every title
            finished();
        });
    }
    finished();
}

int Previews::choose(const QVariantList &sources)
{
    int best = -1;
    std::pair<int, int> score;
    for (int i = 0; i < sources.size(); ++i) {
        const QVariantMap s = sources[i].toMap();
        const int free = s.value(QStringLiteral("free")).toInt(), q = s.value(QStringLiteral("quality")).toInt();
        if (free < 1) continue;
        const std::pair<int, int> here{q > 0 ? q : 2, -free};   // not saying: about HD
        if (best < 0 || here < score) { best = i; score = here; }
    }
    return best;
}

// ---- asking -----------------------------------------------------------------------------------

QString Previews::keyOf(const QVariantMap &d) const
{
    const QString id = d.value(QStringLiteral("id")).toString();
    return (id.startsWith(QLatin1Char('@')) ? QString() : m_settings->activeId() + QLatin1Char(':'))
        + d.value(QStringLiteral("kind")).toString() + QLatin1Char(':') + id;
}

int Previews::request(const QVariantMap &details)
{
    if (m_token) release(m_token);   // one at a time
    const int token = m_token = ++m_lastToken;
    m_details = details;
    m_key = keyOf(details);
    m_source.clear();
    // Never answers from inside the call: the caller doesn't have the number yet.
    QMetaObject::invokeMethod(this, [this, token] {
        if (token != m_token) return;
        if (!allowed(m_details)) { give(token); return; }
        QSet<QString> ids;
        for (const QVariant &v : m_vod->copies(m_details.value(QStringLiteral("kind")).toString(), m_details.value(QStringLiteral("id")).toString()))
            ids.insert(v.toMap().value(QStringLiteral("playlistId")).toString());
        refreshAccounts(ids, [this, token] { if (token == m_token) go(token); });
    }, Qt::QueuedConnection);
    return token;
}

void Previews::give(int token)
{
    m_token = 0;
    m_source.clear();
    emit none(token);
}

void Previews::go(int token)
{
    const QString kind = m_details.value(QStringLiteral("kind")).toString(), id = m_details.value(QStringLiteral("id")).toString();
    QVariantList sources;
    for (const QVariant &v : m_vod->copies(kind, id)) {
        QVariantMap s = v.toMap();
        const QString pid = s.value(QStringLiteral("playlistId")).toString(), account = accountOf(pid);
        if (now() - m_bad.value(pid + QLatin1Char('|') + m_key) < kBadMs) continue;
        s.insert(QStringLiteral("free"), freeConnections(m_accounts.value(account).account, usedHere(account)));
        sources.append(s);
    }
    const int pick = choose(sources);
    if (pick < 0) { give(token); return; }
    const QVariantMap source = sources[pick].toMap();
    m_source = source.value(QStringLiteral("playlistId")).toString();
    const QVariantMap scene = sceneOf(m_details);
    m_vod->copyAddress(m_details, scene.value(QStringLiteral("episodeIndex")).toInt(), source.value(QStringLiteral("index")).toInt(),
                       [this, token, scene](const QString &url) {
        if (token != m_token) return;
        if (!QUrl(url).scheme().startsWith(QLatin1String("http"))) { give(token); return; }   // a portal's: asked for when played
        double from = scene.value(QStringLiteral("from")).toDouble();
        if (from < 0) {
            const auto spot = m_spots.find(m_key);
            if (spot != m_spots.end()) {
                from = spot->first;
                spot->second = now() / 1000;
            }
        }
        qInfo().noquote() << "Preview:" << m_details.value(QStringLiteral("title")).toString() << "from" << m_settings->playlistName(m_source)
                          << (from < 0 ? QStringLiteral("(finding a scene)") : QStringLiteral("at %1 s").arg(qRound(from)));
        emit ready(token, {{QStringLiteral("url"), url}, {QStringLiteral("userAgent"), m_settings->userAgentFor(m_source)},
                           {QStringLiteral("from"), from}, {QStringLiteral("length"), kLength},
                           {QStringLiteral("duration"), scene.value(QStringLiteral("duration"))},
                           {QStringLiteral("episode"), scene.value(QStringLiteral("episodeIndex")).toInt() >= 0}});
    });
}

void Previews::release(int token)
{
    if (token <= 0 || token != m_token) return;
    if (!m_source.isEmpty()) m_closedAt.insert(accountOf(m_source), now());
    m_token = 0;
    m_source.clear();
}

void Previews::failed(int token)
{
    if (token <= 0 || token != m_token) return;
    m_bad.insert(m_source + QLatin1Char('|') + m_key, now());
    m_spots.remove(m_key);   // perhaps it was the spot: a different file now
    release(token);
}

void Previews::remember(int token, double seconds)
{
    if (token <= 0 || token != m_token || seconds < 0) return;
    m_spots.insert(m_key, {seconds, now() / 1000});
    if (m_spots.size() > kMaxSpots) {
        QList<QPair<qint64, QString>> old;
        for (auto it = m_spots.cbegin(); it != m_spots.cend(); ++it) old.append({it->second, it.key()});
        std::sort(old.begin(), old.end());
        for (int i = 0; i < kMaxSpots / 10; ++i) m_spots.remove(old[i].second);
    }
    m_saveTimer->start();
}

// ---- kept spots -------------------------------------------------------------------------------

void Previews::load()
{
    QFile f(m_file);
    if (!f.open(QIODevice::ReadOnly)) return;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    for (auto it = o.constBegin(); it != o.constEnd(); ++it) {
        const QJsonArray a = it.value().toArray();
        m_spots.insert(it.key(), {a.at(0).toDouble(), qint64(a.at(1).toDouble())});
    }
}

void Previews::save()
{
    QJsonObject o;
    for (auto it = m_spots.cbegin(); it != m_spots.cend(); ++it)
        o.insert(it.key(), QJsonArray{qRound(it->first * 10) / 10.0, double(it->second)});
    QSaveFile f(m_file);
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
    f.commit();
}
