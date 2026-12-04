#include "OwnMedia.h"

#include "app/Log.h"
#include "app/SecretStore.h"
#include "sources/Channel.h"
#include "vod/VodService.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QSettings>
#include <QSysInfo>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>
#include <QtDebug>

#include <memory>

namespace {
constexpr double kTicks = 10000000.0;     // Jellyfin and Emby count time in 100 ns
constexpr int kRefreshHours = 6;
constexpr int kTellEvery = 30;            // seconds between positions sent while playing

QString typeName(const QString &type)
{
    if (type == QLatin1String("plex")) return QStringLiteral("Plex");
    if (type == QLatin1String("jellyfin")) return QStringLiteral("Jellyfin");
    return QStringLiteral("Emby");
}

QString address(QString a)
{
    a = a.trimmed();
    while (a.endsWith(QLatin1Char('/'))) a.chop(1);
    if (!a.isEmpty() && !a.contains(QLatin1String("://"))) a.prepend(QStringLiteral("http://"));
    return a;
}

qint64 msOf(const QString &isoDate)
{
    const QDateTime t = QDateTime::fromString(isoDate, Qt::ISODateWithMs);
    return t.isValid() ? t.toMSecsSinceEpoch() : 0;
}

QString errorText(int http, const QByteArray &data)
{
    if (http == 401 || http == 403) return QObject::tr("The server didn't accept the sign-in.");
    if (http == 0) return QObject::tr("The server didn't answer. Check the address, and that it's on.");
    const QString message = QJsonDocument::fromJson(data).object().value("error").toString();
    return message.isEmpty() ? QObject::tr("The server answered with an error (%1).").arg(http) : message;
}
}

OwnMedia::OwnMedia(VodService *vod, QObject *parent)
    : QObject(parent), m_vod(vod), m_net(new QNetworkAccessManager(this))
{
    loadAccounts();
    m_refreshTimer.setInterval(kRefreshHours * 3600 * 1000);
    connect(&m_refreshTimer, &QTimer::timeout, this, &OwnMedia::refresh);
    m_refreshTimer.start();
    // After the rest has started.
    QTimer::singleShot(m_accounts.isEmpty() ? 0 : 3000, this, &OwnMedia::refresh);
}

OwnMedia::~OwnMedia() = default;

QString OwnMedia::plexTvBase()
{
    const QString env = qEnvironmentVariable("RELAY_PLEX_TV_URL");
    return env.isEmpty() ? QStringLiteral("https://plex.tv") : env;
}

QString OwnMedia::deviceId() const
{
    QSettings s;
    QString id = s.value(QStringLiteral("media/deviceId")).toString();
    if (id.isEmpty()) {
        id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        s.setValue(QStringLiteral("media/deviceId"), id);
    }
    return id;
}

// ---- accounts ----------------------------------------------------------------------------------

void OwnMedia::loadAccounts()
{
    QSettings s;
    for (const QString &id : s.value(QStringLiteral("media/order")).toStringList()) {
        s.beginGroup(QStringLiteral("media/") + id);
        Account a;
        a.id = id;
        a.type = s.value(QStringLiteral("type")).toString();
        a.name = s.value(QStringLiteral("name")).toString();
        a.url = s.value(QStringLiteral("url")).toString();
        a.user = s.value(QStringLiteral("user")).toString();
        const bool secure = s.value(QStringLiteral("tokenSecure")).toBool();
        a.token = secure ? SecretStore::read(QStringLiteral("media-") + id) : s.value(QStringLiteral("token")).toString();
        s.endGroup();
        if (a.type.isEmpty() || a.url.isEmpty() || a.token.isEmpty()) continue;
        Log::hideAddress(a.url);
        Log::hideSecret(a.token);
        m_accounts.append(a);
    }
}

void OwnMedia::saveAccount(const Account &a)
{
    QSettings s;
    QStringList order = s.value(QStringLiteral("media/order")).toStringList();
    if (!order.contains(a.id)) order << a.id;
    s.setValue(QStringLiteral("media/order"), order);
    s.beginGroup(QStringLiteral("media/") + a.id);
    s.setValue(QStringLiteral("type"), a.type);
    s.setValue(QStringLiteral("name"), a.name);
    s.setValue(QStringLiteral("url"), a.url);
    s.setValue(QStringLiteral("user"), a.user);
    s.remove(QStringLiteral("token"));
    s.remove(QStringLiteral("tokenSecure"));
    if (SecretStore::available() && SecretStore::write(QStringLiteral("media-") + a.id, a.token))
        s.setValue(QStringLiteral("tokenSecure"), true);
    else
        s.setValue(QStringLiteral("token"), a.token);
    s.endGroup();
}

void OwnMedia::addAccount(Account a)
{
    // The same server signed in to again: its new token.
    for (Account &known : m_accounts) {
        if (known.type == a.type && known.url == a.url && known.user == a.user) {
            known.token = a.token;
            known.name = a.name;
            saveAccount(known);
            Log::hideSecret(a.token);
            loadLibrary(known.id);
            return;
        }
    }
    a.id = QUuid::createUuid().toString(QUuid::Id128).left(10);
    Log::hideAddress(a.url);
    Log::hideSecret(a.token);
    m_accounts.append(a);
    saveAccount(a);
    qInfo().noquote() << "Your own media: added a" << typeName(a.type) << "server";
    emit changed();
    loadLibrary(a.id);
}

void OwnMedia::remove(const QString &id)
{
    for (int i = 0; i < m_accounts.size(); ++i) {
        if (m_accounts[i].id != id) continue;
        const Account a = m_accounts.takeAt(i);
        QSettings s;
        QStringList order = s.value(QStringLiteral("media/order")).toStringList();
        order.removeAll(id);
        s.setValue(QStringLiteral("media/order"), order);
        s.remove(QStringLiteral("media/") + id);
        SecretStore::remove(QStringLiteral("media-") + id);
        for (auto it = m_byUrl.begin(); it != m_byUrl.end();)
            it = it.value().account == id ? m_byUrl.erase(it) : std::next(it);
        m_vod->removeExtraSource(QStringLiteral("media-") + id);
        m_vod->setServerMarks(QStringLiteral("media-") + id, {});
        qInfo().noquote() << "Your own media: removed a" << typeName(a.type) << "server";
        setStatus(tr("%1 removed.").arg(a.name));
        emit changed();
        return;
    }
}

OwnMedia::Account *OwnMedia::find(const QString &id)
{
    for (Account &a : m_accounts) if (a.id == id) return &a;
    return nullptr;
}

QVariantList OwnMedia::accounts() const
{
    QVariantList out;
    for (const Account &a : m_accounts)
        out.append(QVariantMap{{"id", a.id}, {"type", a.type}, {"typeName", typeName(a.type)}, {"name", a.name},
                               {"movies", a.movies}, {"episodes", a.episodes}, {"status", a.status}});
    return out;
}

QStringList OwnMedia::privateWords() const
{
    QStringList out;
    for (const Account &a : m_accounts) out << a.url << QUrl(a.url).host() << a.token << a.user;
    return out;
}

void OwnMedia::setStatus(const QString &text, bool bad)
{
    m_status = text;
    m_statusBad = bad;
    emit changed();
}

// ---- talking to servers ------------------------------------------------------------------------

QNetworkRequest OwnMedia::request(const Account &a, const QString &pathOrUrl) const
{
    QNetworkRequest req(QUrl(pathOrUrl.startsWith(QLatin1String("http")) ? pathOrUrl : a.url + pathOrUrl));
    req.setRawHeader("Accept", "application/json");
    req.setTransferTimeout(30000);
    const QByteArray version = QCoreApplication::applicationVersion().toUtf8();
    if (a.type == QLatin1String("plex")) {
        req.setRawHeader("X-Plex-Product", "Relay");
        req.setRawHeader("X-Plex-Version", version.isEmpty() ? "1" : version);
        req.setRawHeader("X-Plex-Client-Identifier", deviceId().toUtf8());
        req.setRawHeader("X-Plex-Device-Name", "Relay");
        req.setRawHeader("X-Plex-Platform", QSysInfo::productType().toUtf8());
        if (!a.token.isEmpty()) req.setRawHeader("X-Plex-Token", a.token.toUtf8());
    } else {
        QByteArray auth = "MediaBrowser Client=\"Relay\", Device=\"Relay\", DeviceId=\"" + deviceId().toUtf8()
                        + "\", Version=\"" + (version.isEmpty() ? "1" : version) + "\"";
        if (!a.token.isEmpty()) auth += ", Token=\"" + a.token.toUtf8() + "\"";
        // Jellyfin reads Authorization; Emby, X-Emby-Authorization and X-Emby-Token.
        if (a.type == QLatin1String("jellyfin")) req.setRawHeader("Authorization", auth);
        else {
            req.setRawHeader("X-Emby-Authorization", auth);
            if (!a.token.isEmpty()) req.setRawHeader("X-Emby-Token", a.token.toUtf8());
        }
    }
    return req;
}

void OwnMedia::call(const QByteArray &verb, const QNetworkRequest &reqIn, const QByteArray &body,
                    std::function<void(int, const QByteArray &)> done)
{
    QNetworkRequest req = reqIn;
    if (!body.isEmpty() && !req.header(QNetworkRequest::ContentTypeHeader).isValid())
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    ++m_busy;
    emit changed();
    QNetworkReply *reply = m_net->sendCustomRequest(req, verb, body);
    QPointer<OwnMedia> self(this);
    connect(reply, &QNetworkReply::finished, this, [self, reply, done] {
        reply->deleteLater();
        if (!self) return;
        --self->m_busy;
        const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray data = reply->readAll();
        done(http, data);
        emit self->changed();
    });
}

// ---- signing in: Plex --------------------------------------------------------------------------

void OwnMedia::signInPlex()
{
    cancelSignIn();
    const int attempt = ++m_signIn;
    Account plex{QString(), QStringLiteral("plex"), QString(), QString(), QString(), QString()};
    setStatus(tr("Asking Plex for a code…"));
    call("POST", request(plex, plexTvBase() + QStringLiteral("/api/v2/pins?strong=false")), QByteArray(),
         [this, attempt](int http, const QByteArray &data) {
        if (attempt != m_signIn) return;
        const QJsonObject o = QJsonDocument::fromJson(data).object();
        if (http < 200 || http >= 300 || o.value("code").toString().isEmpty()) { setStatus(errorText(http, data), true); return; }
        m_code = o.value("code").toString();
        m_codeWhere = QStringLiteral("plex.tv/link");
        setStatus(tr("On your phone or computer, go to plex.tv/link and enter the code."));
        pollPlex(o.value("id").toInt());
    });
}

void OwnMedia::pollPlex(int pinId)
{
    const int attempt = m_signIn;
    auto tries = std::make_shared<int>(0);
    auto poll = std::make_shared<std::function<void()>>();
    QPointer<OwnMedia> self(this);
    *poll = [self, attempt, pinId, tries, poll] {
        if (!self || attempt != self->m_signIn) return;
        if (++*tries > 450) { self->cancelSignIn(); self->setStatus(tr("The code ran out. Try again."), true); return; }
        Account plex{QString(), QStringLiteral("plex"), QString(), QString(), QString(), QString()};
        self->call("GET", self->request(plex, plexTvBase() + QStringLiteral("/api/v2/pins/%1").arg(pinId)), QByteArray(),
                   [self, attempt, poll](int http, const QByteArray &data) {
            if (!self || attempt != self->m_signIn) return;
            const QString token = QJsonDocument::fromJson(data).object().value("authToken").toString();
            if (http == 200 && !token.isEmpty()) { self->plexServers(token); return; }
            if (http == 404) { self->cancelSignIn(); self->setStatus(tr("The code ran out. Try again."), true); return; }
            QTimer::singleShot(2000, self, [poll] { (*poll)(); });
        });
    };
    QTimer::singleShot(2000, this, [poll] { (*poll)(); });
}

// Every server on the account, at the first address that answers (the
// ones at home first, Plex's relay last).
void OwnMedia::plexServers(const QString &userToken)
{
    m_code.clear();
    m_codeWhere.clear();
    setStatus(tr("Signed in to Plex. Finding your servers…"));
    Log::hideSecret(userToken);
    const int attempt = m_signIn;
    Account plex{QString(), QStringLiteral("plex"), QString(), QString(), QString(), userToken};
    call("GET", request(plex, plexTvBase() + QStringLiteral("/api/v2/resources?includeHttps=1&includeRelay=1")), QByteArray(),
         [this, attempt](int http, const QByteArray &data) {
        if (attempt != m_signIn) return;
        if (http != 200) { setStatus(errorText(http, data), true); return; }
        int servers = 0;
        auto found = std::make_shared<int>(0), left = std::make_shared<int>(0);
        for (const QJsonValue &v : QJsonDocument::fromJson(data).array()) {
            const QJsonObject r = v.toObject();
            if (!r.value("provides").toString().split(QLatin1Char(',')).contains(QStringLiteral("server"))) continue;
            ++servers;
            QList<QJsonObject> connections;
            for (const QJsonValue &c : r.value("connections").toArray()) connections << c.toObject();
            std::stable_sort(connections.begin(), connections.end(), [](const QJsonObject &a, const QJsonObject &b) {
                auto rank = [](const QJsonObject &c) { return c.value("relay").toBool() ? 2 : c.value("local").toBool() ? 0 : 1; };
                return rank(a) < rank(b);
            });
            Account a{QString(), QStringLiteral("plex"), r.value("name").toString(), QString(), QString(),
                      r.value("accessToken").toString()};
            if (a.name.isEmpty()) a.name = QStringLiteral("Plex");
            ++*left;
            // Tries each address in turn.
            auto next = std::make_shared<std::function<void(int)>>();
            QPointer<OwnMedia> self(this);
            *next = [self, a, connections, next, found, left](int i) {
                if (!self) return;
                if (i >= connections.size()) {
                    if (--*left == 0 && *found == 0) self->setStatus(tr("Signed in, but none of your Plex servers answered."), true);
                    return;
                }
                Account tryIt = a;
                tryIt.url = address(connections[i].value("uri").toString());
                self->call("GET", self->request(tryIt, QStringLiteral("/identity")), QByteArray(),
                           [self, tryIt, next, i, found, left](int http, const QByteArray &) {
                    if (!self) return;
                    if (http != 200) { (*next)(i + 1); return; }
                    ++*found;
                    --*left;
                    self->setStatus(tr("Added %1.").arg(tryIt.name));
                    self->addAccount(tryIt);
                });
            };
            (*next)(0);
        }
        if (servers == 0) setStatus(tr("Signed in, but there's no Plex server on this account."), true);
    });
}

// ---- signing in: Jellyfin and Emby -------------------------------------------------------------

void OwnMedia::addServer(const QString &type, const QString &addressIn)
{
    cancelSignIn();
    const int attempt = ++m_signIn;
    m_pending = Account{QString(), type == QLatin1String("emby") ? QStringLiteral("emby") : QStringLiteral("jellyfin"),
                        QString(), address(addressIn), QString(), QString()};
    if (m_pending.url.isEmpty()) return;
    setStatus(tr("Looking for the server…"));
    call("GET", request(m_pending, QStringLiteral("/System/Info/Public")), QByteArray(), [this, attempt](int http, const QByteArray &data) {
        if (attempt != m_signIn) return;
        if (http != 200) { const QString e = errorText(http, data); cancelSignIn(); setStatus(e, true); return; }
        m_pending.name = QJsonDocument::fromJson(data).object().value("ServerName").toString();
        if (m_pending.name.isEmpty()) m_pending.name = typeName(m_pending.type);
        if (m_pending.type == QLatin1String("emby")) {
            m_pendingPassword = true;
            setStatus(tr("Found %1. Sign in with your name and password.").arg(m_pending.name));
            return;
        }
        // Jellyfin: Quick Connect when the server has it on.
        call("GET", request(m_pending, QStringLiteral("/QuickConnect/Enabled")), QByteArray(), [this, attempt](int http, const QByteArray &data) {
            if (attempt != m_signIn) return;
            const bool on = http == 200 && QJsonDocument::fromJson("[" + data + "]").array().first().toBool();
            if (!on) {
                m_pendingPassword = true;
                setStatus(tr("Found %1. Quick Connect is off on it: sign in with your name and password.").arg(m_pending.name));
                return;
            }
            call("POST", request(m_pending, QStringLiteral("/QuickConnect/Initiate")), QByteArray(), [this, attempt](int http, const QByteArray &data) {
                if (attempt != m_signIn) return;
                const QJsonObject o = QJsonDocument::fromJson(data).object();
                if (http != 200 || o.value("Code").toString().isEmpty()) {
                    m_pendingPassword = true;
                    setStatus(tr("Quick Connect didn't start: sign in with your name and password."));
                    return;
                }
                m_code = o.value("Code").toString();
                m_codeWhere = tr("Jellyfin: your profile, then Quick Connect");
                m_pendingPassword = true;   // the other way stays open
                setStatus(tr("In Jellyfin on your phone or computer, open your profile, choose Quick Connect and enter the code. Or sign in with your name and password."));
                pollQuickConnect(o.value("Secret").toString());
            });
        });
    });
}

void OwnMedia::pollQuickConnect(const QString &secret)
{
    const int attempt = m_signIn;
    auto tries = std::make_shared<int>(0);
    auto poll = std::make_shared<std::function<void()>>();
    QPointer<OwnMedia> self(this);
    *poll = [self, attempt, secret, tries, poll] {
        if (!self || attempt != self->m_signIn) return;
        if (++*tries > 300) { self->m_code.clear(); self->setStatus(tr("The code ran out. Try again."), true); return; }
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("Secret"), secret);
        self->call("GET", self->request(self->m_pending, QStringLiteral("/QuickConnect/Connect?") + q.toString(QUrl::FullyEncoded)), QByteArray(),
                   [self, attempt, secret, poll](int http, const QByteArray &data) {
            if (!self || attempt != self->m_signIn) return;
            if (http == 200 && QJsonDocument::fromJson(data).object().value("Authenticated").toBool()) {
                self->call("POST", self->request(self->m_pending, QStringLiteral("/Users/AuthenticateWithQuickConnect")),
                           QJsonDocument(QJsonObject{{"Secret", secret}}).toJson(QJsonDocument::Compact),
                           [self, attempt](int http, const QByteArray &data) {
                    if (!self || attempt != self->m_signIn) return;
                    if (http != 200) { self->setStatus(errorText(http, data), true); return; }
                    self->signedIn(data);
                });
                return;
            }
            if (http != 200 && http != 0) { self->m_code.clear(); self->setStatus(tr("Quick Connect stopped. Try again."), true); return; }
            QTimer::singleShot(2000, self, [poll] { (*poll)(); });
        });
    };
    QTimer::singleShot(2000, this, [poll] { (*poll)(); });
}

void OwnMedia::signInWithPassword(const QString &user, const QString &password)
{
    if (m_pending.url.isEmpty() || user.trimmed().isEmpty()) return;
    const int attempt = m_signIn;
    setStatus(tr("Signing in…"));
    call("POST", request(m_pending, QStringLiteral("/Users/AuthenticateByName")),
         QJsonDocument(QJsonObject{{"Username", user.trimmed()}, {"Pw", password}}).toJson(QJsonDocument::Compact),
         [this, attempt](int http, const QByteArray &data) {
        if (attempt != m_signIn) return;
        if (http != 200) {
            setStatus(http == 401 ? tr("That name and password didn't work.") : errorText(http, data), true);
            return;
        }
        signedIn(data);
    });
}

void OwnMedia::signedIn(const QByteArray &authAnswer)
{
    const QJsonObject o = QJsonDocument::fromJson(authAnswer).object();
    Account a = m_pending;
    a.token = o.value("AccessToken").toString();
    a.user = o.value("User").toObject().value("Id").toString();
    if (a.token.isEmpty() || a.user.isEmpty()) { setStatus(tr("The server's answer had no sign-in in it."), true); return; }
    ++m_signIn;   // done: no more polling
    m_pending = Account();
    m_pendingPassword = false;
    m_code.clear();
    m_codeWhere.clear();
    setStatus(tr("Added %1.").arg(a.name));
    addAccount(a);
}

void OwnMedia::cancelSignIn()
{
    ++m_signIn;
    m_pending = Account();
    m_pendingPassword = false;
    m_code.clear();
    m_codeWhere.clear();
    m_status.clear();
    emit changed();
}

// ---- libraries ---------------------------------------------------------------------------------

void OwnMedia::refresh()
{
    for (const Account &a : std::as_const(m_accounts)) loadLibrary(a.id);
}

void OwnMedia::loadLibrary(const QString &id)
{
    const Account *a = find(id);
    if (!a) return;
    if (a->type == QLatin1String("plex")) loadPlex(*a);
    else loadEmby(*a);
}

void OwnMedia::loadEmby(const Account &a)
{
    // Jellyfin 10.9 moved the user's items to /Items?userId= (the old
    // address is going); Emby has them at /Users/<id>/Items.
    const QString query = QStringLiteral("Recursive=true&IncludeItemTypes=Movie,Episode"
                                         "&Fields=ProductionYear,PremiereDate&EnableUserData=true"
                                         "&EnableImageTypes=Primary&ImageTypeLimit=1");
    const QString path = a.type == QLatin1String("jellyfin") ? QStringLiteral("/Items?userId=%1&").arg(a.user) + query
                                                             : QStringLiteral("/Users/%1/Items?").arg(a.user) + query;
    const QString id = a.id;
    call("GET", request(a, path), QByteArray(), [this, id](int http, const QByteArray &data) {
        Account *acc = find(id);
        if (!acc) return;
        if (http != 200) {
            acc->status = errorText(http, data);
            qWarning().noquote() << "Your own media: a" << typeName(acc->type) << "library didn't load:" << http;
            emit changed();
            return;
        }
        const QString base = acc->url, token = acc->token;
        auto image = [&](const QString &item, const QString &tag) {
            return tag.isEmpty() ? QString() : QStringLiteral("%1/Items/%2/Images/Primary?maxHeight=600&tag=%3").arg(base, item, tag);
        };
        QVector<QJsonObject> items;
        for (const QJsonValue &v : QJsonDocument::fromJson(data).object().value("Items").toArray()) {
            const QJsonObject o = v.toObject();
            const bool movie = o.value("Type").toString() == QLatin1String("Movie");
            const QJsonObject ud = o.value("UserData").toObject();
            QJsonObject it{{"kind", movie ? "movie" : "episode"}, {"item", o.value("Id").toString()},
                           {"title", o.value("Name").toString()},
                           {"url", QStringLiteral("%1/Videos/%2/stream?static=true&api_key=%3").arg(base, o.value("Id").toString(), token)},
                           {"dur", o.value("RunTimeTicks").toDouble() / kTicks},
                           {"pos", ud.value("PlaybackPositionTicks").toDouble() / kTicks},
                           {"watched", ud.value("Played").toBool()},
                           {"at", double(msOf(ud.value("LastPlayedDate").toString()))}};
            if (movie) {
                if (o.value("ProductionYear").toInt() > 0) it.insert("year", o.value("ProductionYear").toInt());
                it.insert("poster", image(o.value("Id").toString(), o.value("ImageTags").toObject().value("Primary").toString()));
            } else {
                it.insert("series", o.value("SeriesName").toString());
                it.insert("season", o.value("ParentIndexNumber").toInt());
                it.insert("episode", o.value("IndexNumber").toInt());
                it.insert("poster", image(o.value("SeriesId").toString(), o.value("SeriesPrimaryImageTag").toString()));
            }
            items.append(it);
        }
        publish(*acc, items);
    });
}

void OwnMedia::loadPlex(const Account &a)
{
    const QString id = a.id;
    call("GET", request(a, QStringLiteral("/library/sections")), QByteArray(), [this, id](int http, const QByteArray &data) {
        Account *acc = find(id);
        if (!acc) return;
        if (http != 200) {
            acc->status = errorText(http, data);
            qWarning().noquote() << "Your own media: a Plex library didn't load:" << http;
            emit changed();
            return;
        }
        // Each movie section's movies (type 1) and each show section's episodes (type 4).
        QStringList paths;
        for (const QJsonValue &v : QJsonDocument::fromJson(data).object().value("MediaContainer").toObject().value("Directory").toArray()) {
            const QJsonObject d = v.toObject();
            const QString type = d.value("type").toString();
            if (type == QLatin1String("movie")) paths << QStringLiteral("/library/sections/%1/all?type=1").arg(d.value("key").toString());
            else if (type == QLatin1String("show")) paths << QStringLiteral("/library/sections/%1/all?type=4").arg(d.value("key").toString());
        }
        auto items = std::make_shared<QVector<QJsonObject>>();
        auto left = std::make_shared<int>(int(paths.size()));
        if (paths.isEmpty()) { publish(*acc, {}); return; }
        for (const QString &path : std::as_const(paths)) {
            call("GET", request(*acc, path), QByteArray(), [this, id, items, left](int http, const QByteArray &data) {
                Account *acc = find(id);
                if (!acc) return;
                const QString base = acc->url, token = acc->token;
                auto withToken = [&](const QString &p) {
                    return p.isEmpty() ? QString() : base + p + (p.contains(QLatin1Char('?')) ? QLatin1Char('&') : QLatin1Char('?'))
                                                     + QStringLiteral("X-Plex-Token=") + token;
                };
                if (http == 200)
                    for (const QJsonValue &v : QJsonDocument::fromJson(data).object().value("MediaContainer").toObject().value("Metadata").toArray()) {
                        const QJsonObject o = v.toObject();
                        const QString part = o.value("Media").toArray().first().toObject().value("Part").toArray().first().toObject().value("key").toString();
                        if (part.isEmpty()) continue;
                        const bool movie = o.value("type").toString() == QLatin1String("movie");
                        QJsonObject it{{"kind", movie ? "movie" : "episode"}, {"item", o.value("ratingKey").toString()},
                                       {"title", o.value("title").toString()}, {"url", withToken(part)},
                                       {"dur", o.value("duration").toDouble() / 1000.0},
                                       {"pos", o.value("viewOffset").toDouble() / 1000.0},
                                       {"watched", o.value("viewCount").toInt() > 0},
                                       {"at", o.value("lastViewedAt").toDouble() * 1000.0}};
                        if (movie) {
                            if (o.value("year").toInt() > 0) it.insert("year", o.value("year").toInt());
                            it.insert("poster", withToken(o.value("thumb").toString()));
                        } else {
                            it.insert("series", o.value("grandparentTitle").toString());
                            it.insert("season", o.value("parentIndex").toInt());
                            it.insert("episode", o.value("index").toInt());
                            it.insert("poster", withToken(o.value("grandparentThumb").toString()));
                        }
                        items->append(it);
                    }
                if (--*left == 0) publish(*acc, *items);
            });
        }
    });
}

// A library as a playlist's movies and episodes: they join the catalogue
// the same way, with the server's marks.
void OwnMedia::publish(const Account &a, const QVector<QJsonObject> &items)
{
    const QString source = QStringLiteral("media-") + a.id;
    const QString group = a.name;
    PlaylistResult r;
    QVariantList marks;
    int movies = 0, episodes = 0;
    for (auto it = m_byUrl.begin(); it != m_byUrl.end();)
        it = it.value().account == a.id ? m_byUrl.erase(it) : std::next(it);
    for (const QJsonObject &o : items) {
        Channel c;
        c.group = group;
        c.url = o.value("url").toString();
        c.logo = o.value("poster").toString();
        const bool movie = o.value("kind").toString() == QLatin1String("movie");
        const double pos = o.value("pos").toDouble(), dur = o.value("dur").toDouble();
        const bool watched = o.value("watched").toBool();
        QVariantMap mark{{"kind", movie ? "movie" : "episode"}, {"pos", pos}, {"dur", dur}, {"watched", watched},
                         {"at", qint64(o.value("at").toDouble())}};
        if (movie) {
            const int year = o.value("year").toInt();
            c.name = year > 0 ? QStringLiteral("%1 (%2)").arg(o.value("title").toString()).arg(year) : o.value("title").toString();
            r.vodMovies << c;
            ++movies;
            mark.insert("title", o.value("title").toString());
            mark.insert("year", year);
        } else {
            const QString show = o.value("series").toString().trimmed();
            const int season = o.value("season").toInt(), number = o.value("episode").toInt();
            if (show.isEmpty()) continue;
            c.name = QStringLiteral("%1 S%2E%3 %4").arg(show).arg(season, 2, 10, QLatin1Char('0'))
                         .arg(number, 2, 10, QLatin1Char('0')).arg(o.value("title").toString()).trimmed();
            r.vodEpisodes << c;
            ++episodes;
            const QString prefix = QLatin1Char('@') + source + QLatin1Char(':');
            mark.insert("id", prefix + QStringLiteral("u:") + c.url);
            mark.insert("seriesId", prefix + QStringLiteral("g:") + group + QLatin1Char('/') + show);
            mark.insert("seriesTitle", show);
            mark.insert("seriesPoster", c.logo);
            mark.insert("season", season);
            mark.insert("episode", number);
            mark.insert("title", o.value("title").toString());
        }
        m_byUrl.insert(c.url, Ref{a.id, o.value("item").toString()});
        if (watched || pos > 0) marks.append(mark);
    }
    if (Account *acc = find(a.id)) {
        acc->movies = movies;
        acc->episodes = episodes;
        acc->status.clear();
    }
    qInfo().noquote() << QStringLiteral("Your own media: %1 movies and %2 episodes from a %3 server")
                             .arg(movies).arg(episodes).arg(typeName(a.type));
    m_vod->addExtraSource(source, a.name, r, true);
    m_vod->setServerMarks(source, marks);
    emit changed();
}

// ---- back to the server ------------------------------------------------------------------------

void OwnMedia::played(const QVariantMap &d, double position, double duration, bool watched)
{
    const auto it = m_byUrl.constFind(d.value("url").toString());
    if (it == m_byUrl.constEnd()) return;
    tell(it.value(), position, duration, watched, false);
}

void OwnMedia::markedByHand(const QVariantMap &d, bool watched)
{
    const auto it = m_byUrl.constFind(d.value("url").toString());
    if (it == m_byUrl.constEnd()) return;
    tell(it.value(), 0, 0, watched, true);
}

void OwnMedia::tell(const Ref &ref, double position, double duration, bool watched, bool force)
{
    const Account *a = find(ref.account);
    if (!a) return;
    const QString key = ref.account + QLatin1Char('/') + ref.item;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    const bool watchedChanged = m_toldWatched.value(key, false) != watched || force;
    // Where it got to, every half minute while playing.
    if (!watched && position > 0 && now - m_lastTold.value(key) >= kTellEvery) {
        m_lastTold.insert(key, now);
        if (a->type == QLatin1String("plex")) {
            QUrlQuery q;
            q.addQueryItem(QStringLiteral("ratingKey"), ref.item);
            q.addQueryItem(QStringLiteral("key"), QStringLiteral("/library/metadata/") + ref.item);
            q.addQueryItem(QStringLiteral("state"), QStringLiteral("stopped"));
            q.addQueryItem(QStringLiteral("time"), QString::number(qint64(position * 1000)));
            q.addQueryItem(QStringLiteral("duration"), QString::number(qint64(duration * 1000)));
            call("GET", request(*a, QStringLiteral("/:/timeline?") + q.toString(QUrl::FullyEncoded)), QByteArray(), [](int, const QByteArray &) {});
        } else {
            // Stopped at this point: the server keeps it as where to resume.
            call("POST", request(*a, QStringLiteral("/Sessions/Playing/Stopped")),
                 QJsonDocument(QJsonObject{{"ItemId", ref.item}, {"PositionTicks", qint64(position * kTicks)}}).toJson(QJsonDocument::Compact),
                 [](int, const QByteArray &) {});
        }
    }
    if (!watchedChanged) return;
    m_toldWatched.insert(key, watched);
    if (a->type == QLatin1String("plex")) {
        call("GET", request(*a, QStringLiteral("/:/%1?identifier=com.plexapp.plugins.library&key=%2")
                                    .arg(watched ? "scrobble" : "unscrobble", ref.item)), QByteArray(), [](int, const QByteArray &) {});
    } else {
        const QString path = a->type == QLatin1String("jellyfin")
            ? QStringLiteral("/UserPlayedItems/%1?userId=%2").arg(ref.item, a->user)     // Jellyfin 10.9 and later
            : QStringLiteral("/Users/%1/PlayedItems/%2").arg(a->user, ref.item);
        call(watched ? "POST" : "DELETE", request(*a, path), QByteArray(), [](int, const QByteArray &) {});
    }
    qInfo().noquote() << "Your own media:" << (watched ? "marked watched" : "marked not watched") << "on the" << typeName(a->type) << "server";
}
