#include "Previews.h"
#include "../models/Parallel.h"

#include "VodService.h"
#include "app/AppSettings.h"
#include "app/Parental.h"

#include <QCryptographicHash>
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
#include <tuple>
#include <utility>

namespace {
constexpr int kLength = 30;                       // seconds
constexpr qint64 kCarryOnMs = 5000;               // a card's preview, then its title's page
constexpr qint64 kLeftoverMs = 30 * 60 * 1000;    // closed connections may stay counted this long
constexpr qint64 kNoTryMs = 10 * 60 * 1000;
constexpr qint64 kStaleMs = 5 * 60 * 1000;        // …and waited for after this
constexpr qint64 kDropMs = 8000;                  // a drop this soon after a preview opened is its doing
constexpr qint64 kAloneMs = 24LL * 3600 * 1000;
constexpr int kDrops = 2;                         // some channels drop by themselves: once proves nothing
constexpr int kAddressMs = 5000;                  // a provider gets this long to say where its copy is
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

Previews::~Previews()
{
    if (m_saveTimer->isActive()) save();
    cleanupPool()->waitForDone();   // on disk before Relay is gone
}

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
            if (m_recording(id) && accountOf(id) == account) ++n;   // its login is only read if so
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
        const Known known = m_accounts.value(account);
        if (asked.contains(account) || now() - known.at < m_accountMs) continue;
        asked.insert(account);
        // Known lately: used as it is, and asked for again meanwhile.
        if (now() - known.at > qMin<qint64>(kStaleMs, m_accountMs * 5)) {
            ++*left;
            m_waiting[account].append(finished);
        }
        if (known.asking) continue;
        m_accounts[account].asking = true;
        QNetworkRequest req(XtreamParser::apiUrl(c));
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        req.setTransferTimeout(4000);
        QNetworkReply *r = m_net->get(req);
        connect(r, &QNetworkReply::finished, this, [this, r, account] {
            r->deleteLater();
            Known &k = m_accounts[account];
            k.asking = false;
            int limit = 1, active = 0;
            if (r->error() == QNetworkReply::NoError && parseAccount(r->read(1 << 20), &limit, &active)) {
                k.account.limit = limit;
                k.said = true;
                k.least = qMin(k.least, qMax(0, active - usedHere(account)));
                // Other devices: what's in use besides Relay's own. Just after
                // Relay closed one the provider may still count it.
                const bool lingering = now() - m_closedAt.value(account) < m_lingerMs;
                if (!lingering || !k.measured)
                    k.account.elsewhere = qMax(0, active - usedHere(account) - (lingering ? 1 : 0));
                k.measured = k.measured || !lingering;
            }
            k.at = now();   // no answer either: not asked again at every title
            for (const auto &go : m_waiting.take(account)) go();
        });
    }
    finished();
}

int Previews::choose(const QVariantList &sources, bool larger)
{
    int best = -1;
    std::tuple<bool, bool, int, int, int> score;
    for (int i = 0; i < sources.size(); ++i) {
        const QVariantMap s = sources[i].toMap();
        const int free = s.value(QStringLiteral("free")).toInt(), q = s.value(QStringLiteral("quality")).toInt();
        if (free < 1) continue;
        const int ms = s.value(QStringLiteral("ms")).toInt();
        // Within a second and a half of one another they're as fast; not
        // saying a quality: about HD.
        const std::tuple<bool, bool, int, int, int> here{s.value(QStringLiteral("maybe")).toBool(), q == 4, (ms > 0 ? ms : 2500) / 1500, larger ? -(q > 0 ? q : 2) : (q > 0 ? q : 2), -free};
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

void Previews::prepare()
{
    if (!enabled()) return;
    const QStringList ids = m_settings->playlistIds();
    refreshAccounts(QSet<QString>(ids.begin(), ids.end()), [] {});
}

int Previews::request(const QVariantMap &details, int sinceMs)
{
    if (m_token) release(m_token);   // one at a time
    const int token = m_token = ++m_lastToken;
    m_details = details;
    m_key = keyOf(details);
    m_source.clear();
    m_tried.clear();
    m_opened = false;
    const qint64 asked = now();
    // Never answers from inside the call: the caller doesn't have the number yet.
    QMetaObject::invokeMethod(this, [this, token, sinceMs, asked] {
        if (token != m_token) return;
        if (!allowed(m_details)) { give(token, QString(), QStringLiteral("not allowed (off, locked, or no file)")); return; }
        QSet<QString> ids;
        for (const QVariant &v : m_vod->copies(m_details.value(QStringLiteral("kind")).toString(), m_details.value(QStringLiteral("id")).toString()))
            ids.insert(v.toMap().value(QStringLiteral("playlistId")).toString());
        refreshAccounts(ids, [this, token, sinceMs, asked] {
            if (token != m_token) return;
            qInfo().noquote() << QStringLiteral("Preview: %1 asked for%2, connections checked in %3 ms")
                                     .arg(m_details.value(QStringLiteral("title")).toString(),
                                          sinceMs >= 0 ? QStringLiteral(" %1 ms after it was selected").arg(sinceMs) : QString())
                                     .arg(now() - asked);
            if (!start(token)) {
                QVariantList none;
                QStringList why;
                pick(&none, &why);
                give(token, tr("There's no preview right now: your provider has no connection to spare"),
                     QStringLiteral("no copy with a connection to spare (%1)").arg(why.join(QStringLiteral("; "))));
            }
        });
    }, Qt::QueuedConnection);
    return token;
}

void Previews::give(int token, const QString &why, const QString &log)
{
    qInfo().noquote() << "Preview: none of" << m_details.value(QStringLiteral("title")).toString() << "·" << log;
    m_token = 0;
    m_source.clear();
    emit none(token, why);
}

int Previews::pick(QVariantList *out, QStringList *why) const
{
    QVariantList sources;
    for (const QVariant &v : m_vod->copies(m_details.value(QStringLiteral("kind")).toString(), m_details.value(QStringLiteral("id")).toString())) {
        QVariantMap s = v.toMap();
        const QString pid = s.value(QStringLiteral("playlistId")).toString(), account = accountOf(pid);
        const Known k = m_accounts.value(account);
        const int here = usedHere(account);
        const bool bad = now() - m_bad.value(pid + QLatin1Char('|') + m_key) < kBadMs;
        if (why)
            *why << QStringLiteral("%1: %2 allowed%3, %4 elsewhere, %5 here%6%7")
                        .arg(m_settings->playlistName(pid)).arg(k.account.limit)
                        .arg(k.said ? QString() : QStringLiteral(" (not said)")).arg(k.account.elsewhere).arg(here)
                        .arg(here > 0 && now() < k.aloneUntil ? QStringLiteral(", none beside what plays") : QString(),
                             bad ? QStringLiteral(", didn't play lately") : QString());
        if (m_tried.contains(s.value(QStringLiteral("index")).toInt()) || bad) continue;
        int free = here > 0 && now() < k.aloneUntil ? 0 : freeConnections(k.account, here);
        if (free < 1 && here == 0 && k.said && k.least < k.account.limit && now() > k.noTryUntil
            && now() - m_closedAt.value(account) < kLeftoverMs) {
            free = 1;
            s.insert(QStringLiteral("maybe"), true);
        }
        s.insert(QStringLiteral("free"), free);
        s.insert(QStringLiteral("ms"), k.ms);
        sources.append(s);
    }
    *out = sources;
    return choose(sources, m_tvFree);
}

// The best copy not tried yet; false when there's none.
bool Previews::start(int token)
{
    QVariantList sources;
    const int at = pick(&sources);
    if (at < 0) return false;
    const QVariantMap source = sources[at].toMap();
    const int index = source.value(QStringLiteral("index")).toInt();
    m_tried.insert(index);
    m_source = source.value(QStringLiteral("playlistId")).toString();
    m_try = source.value(QStringLiteral("maybe")).toBool();
    const int attempt = ++m_attempt;
    const QVariantMap scene = sceneOf(m_details);
    const qint64 asked = now();
    auto nothing = [this, token](const QString &why) {
        if (!next(token, why)) give(token, QString(), why);
    };
    QTimer::singleShot(kAddressMs, this, [this, token, attempt, nothing] {
        if (token == m_token && attempt == m_attempt && m_startedAt == 0) nothing(QStringLiteral("no address for it in time"));
    });
    m_startedAt = 0;
    m_vod->copyAddress(m_details, scene.value(QStringLiteral("episodeIndex")).toInt(), index,
                       [this, token, attempt, scene, asked, nothing](const QString &url) {
        if (token != m_token || attempt != m_attempt) return;
        // A portal's address is asked for only when it's played.
        if (!QUrl(url).scheme().startsWith(QLatin1String("http"))) { nothing(QStringLiteral("no address for it")); return; }
        double from = scene.value(QStringLiteral("from")).toDouble();
        if (m_key == m_leftKey && now() - m_leftWhen < kCarryOnMs) from = m_leftSeconds;
        else if (from < 0) {
            const auto spot = m_spots.find(m_key);
            if (spot != m_spots.end()) {
                from = spot->first;
                spot->second = now() / 1000;
            }
        }
        m_lastAccount = accountOf(m_source);
        m_beside = usedHere(m_lastAccount) > 0;
        m_startedAt = m_connectedAt = now();
        qInfo().noquote() << QStringLiteral("Preview: opening %1 from %2 %3, address in %4 ms%5")
                                 .arg(m_details.value(QStringLiteral("title")).toString(), m_settings->playlistName(m_source),
                                      from < 0 ? QStringLiteral("(finding a scene)") : QStringLiteral("at %1 s").arg(qRound(from)))
                                 .arg(now() - asked).arg(m_beside ? QStringLiteral(", beside what's playing from it")
                                       : m_try ? QStringLiteral(", a try: its account says it's full") : QString());
        emit ready(token, {{QStringLiteral("url"), url}, {QStringLiteral("userAgent"), m_settings->userAgentFor(m_source)},
                           {QStringLiteral("from"), from}, {QStringLiteral("length"), kLength},
                           {QStringLiteral("duration"), scene.value(QStringLiteral("duration"))},
                           {QStringLiteral("episode"), scene.value(QStringLiteral("episodeIndex")).toInt() >= 0}});
    });
    return true;
}

void Previews::opened(int token)
{
    if (token <= 0 || token != m_token || m_opened) return;
    m_opened = true;
    const int ms = int(qBound(qint64(1), now() - m_startedAt, qint64(30000)));
    Known &k = m_accounts[accountOf(m_source)];
    k.ms = k.ms > 0 ? (k.ms * 2 + ms) / 3 : ms;   // how fast its previews open lately
    m_saveTimer->start();
    qInfo().noquote() << "Preview: showing after" << ms << "ms";
    tryEnded(true);
}

// A try that opened: the count held leftovers. Refused: it was right.
void Previews::tryEnded(bool opened)
{
    if (!m_try) return;
    m_try = false;
    if (!opened) m_accounts[accountOf(m_source)].noTryUntil = now() + kNoTryMs;
    qInfo().noquote() << "Preview: the try" << (opened ? "opened" : "didn't open; no more for ten minutes");
}

bool Previews::hasNext(int token) const
{
    QVariantList sources;
    return token > 0 && token == m_token && !m_opened && pick(&sources) >= 0;
}

bool Previews::next(int token, const QString &why, bool refused)
{
    if (token <= 0 || token != m_token || m_opened) return false;
    const QString account = accountOf(m_source), source = m_source;
    const qint64 began = m_startedAt;
    if (refused) tryEnded(false);
    else m_try = false;   // only slow: nothing learnt about the account
    if (began) {
        Known &k = m_accounts[account];
        const int ms = int(qMin<qint64>(30000, qMax<qint64>(8000, now() - began)));
        k.ms = k.ms > 0 ? (k.ms * 2 + ms) / 3 : ms;
    }
    if (!start(token)) return false;
    if (began) m_closedAt.insert(account, now());
    qInfo().noquote() << "Preview:" << m_settings->playlistName(source) << "·" << why << "· trying" << m_settings->playlistName(m_source);
    return true;
}

void Previews::streamDropped()
{
    if (m_lastAccount.isEmpty() || !m_beside || now() - m_connectedAt > kDropMs) return;
    Known &k = m_accounts[m_lastAccount];
    m_beside = false;
    const bool enough = ++k.drops >= kDrops;
    if (enough) {
        k.aloneUntil = now() + kAloneMs;
        k.drops = 0;
        m_saveTimer->start();
    }
    qInfo().noquote() << "Preview: what's playing dropped just after a preview from the same provider opened"
                      << (enough ? "again; none beside it for a day" : "; that one ends");
    const int token = m_token;
    if (token && accountOf(m_source) == m_lastAccount) {
        release(token);
        emit stopNow(token);
    }
}

void Previews::leftAt(int token, double seconds)
{
    if (token <= 0 || token != m_token || !m_opened) return;
    m_leftKey = m_key;
    m_leftSeconds = seconds;
    m_leftWhen = now();
}

void Previews::release(int token)
{
    if (token <= 0 || token != m_token) return;
    // Beside what plays without harming it: what dropped before was by itself.
    if (m_opened && m_beside && now() - m_connectedAt > kDropMs) m_accounts[accountOf(m_source)].drops = 0;
    if (!m_source.isEmpty()) {
        m_closedAt.insert(accountOf(m_source), now());
        if (!m_opened && m_startedAt)
            qInfo().noquote() << "Preview: left after" << now() - m_startedAt << "ms, before it showed anything";
    }
    m_token = 0;
    m_source.clear();
}

void Previews::failed(int token)
{
    if (token <= 0 || token != m_token) return;
    if (m_opened) {   // it played, and was cut off: nothing wrong with the copy
        qInfo().noquote() << "Preview: cut off by" << m_settings->playlistName(m_source);
        release(token);
        return;
    }
    tryEnded(false);
    qInfo().noquote() << "Preview: didn't play from" << m_settings->playlistName(m_source);
    m_bad.insert(m_source + QLatin1Char('|') + m_key, now());
    m_spots.remove(m_key);   // perhaps it was the spot: a different file now
    m_startedAt = 0;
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

// Accounts are logins: not written down as they are.
QString Previews::hashed(const QString &account)
{
    return QString::fromLatin1(QCryptographicHash::hash(account.toUtf8(), QCryptographicHash::Sha256).toHex().left(16));
}

// ---- kept spots -------------------------------------------------------------------------------

void Previews::load()
{
    QFile f(m_file);
    if (!f.open(QIODevice::ReadOnly)) return;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    // (Files from before the accounts were kept hold only the spots.)
    const QJsonObject accounts = o.value(QLatin1String("providers")).toObject();
    for (const QString &id : m_settings->playlistIds()) {
        const QJsonArray a = accounts.value(hashed(accountOf(id))).toArray();
        if (a.isEmpty()) continue;
        Known &k = m_accounts[accountOf(id)];
        k.ms = a.at(0).toInt();
        k.aloneUntil = qint64(a.at(1).toDouble());
    }
    const QJsonObject spots = o.contains(QLatin1String("spots")) ? o.value(QLatin1String("spots")).toObject() : o;
    for (auto it = spots.constBegin(); it != spots.constEnd(); ++it) {
        const QJsonArray a = it.value().toArray();
        m_spots.insert(it.key(), {a.at(0).toDouble(), qint64(a.at(1).toDouble())});
    }
}

void Previews::save()
{
    QJsonObject spots, accounts;
    for (auto it = m_spots.cbegin(); it != m_spots.cend(); ++it)
        spots.insert(it.key(), QJsonArray{qRound(it->first * 10) / 10.0, double(it->second)});
    for (auto it = m_accounts.cbegin(); it != m_accounts.cend(); ++it)
        if (it->ms > 0 || it->aloneUntil > now()) accounts.insert(hashed(it.key()), QJsonArray{it->ms, double(it->aloneUntil)});
    const QJsonObject o{{QStringLiteral("spots"), spots}, {QStringLiteral("providers"), accounts}};
    // Written on another thread: waiting for a TV's storage held its screen.
    // One thread, so a later save can't be overtaken by an earlier one.
    (void)QtConcurrent::run(cleanupPool(), [path = m_file, json = QJsonDocument(o).toJson(QJsonDocument::Compact)] {
        QSaveFile f(path);
        if (!f.open(QIODevice::WriteOnly)) return;
        f.write(json);
        f.commit();
    });
}
