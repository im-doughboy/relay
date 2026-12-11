#include "PhoneRemote.h"
#include "SetupTour.h"
#include "models/ChannelModel.h"

#include "RemoteInput.h"
#include "BackupLock.h"
#include "vod/VodService.h"
#include "third_party/qrcodegen/qrcodegen.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QJsonArray>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSettings>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUdpSocket>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QUuid>
#include <QtDebug>

namespace {
constexpr quint16 kFirstPort = 8800;
constexpr int kPorts = 10;
constexpr int kMaxWrongCodes = 5;

QByteArray hashOf(const QByteArray &token)
{
    return QCryptographicHash::hash(token, QCryptographicHash::Sha256).toHex();
}
} // namespace

PhoneRemote::PhoneRemote(RemoteInput *remote, QObject *parent) : QObject(parent), m_remote(remote)
{
    if (code().isEmpty()) newCode();
    if (wanted()) start();
    if (shareContinue()) startSharing();
}

bool PhoneRemote::enabled() const { return QSettings().value(QStringLiteral("phone/enabled"), false).toBool(); }

void PhoneRemote::setEnabled(bool on)
{
    if (on == enabled() && wanted() == running()) return;
    QSettings().setValue(QStringLiteral("phone/enabled"), on);
    if (wanted()) start(); else stop();
    emit changed();
}

void PhoneRemote::setSetup(bool on)
{
    if (on == m_setup) return;
    const bool was = keyed();
    m_setup = on;
    qInfo().noquote() << "Phone remote: setup from the phone is" << (on ? "on" : "off");
    keyedChanged(was);
    emit changed();
}

void PhoneRemote::setOfferBackup(bool on)
{
    if (on == m_offerBackup) return;
    const bool was = keyed();
    m_offerBackup = on;
    qInfo().noquote() << "Phone remote: backup to the phone is" << (on ? "offered" : "off");
    keyedChanged(was);
    emit changed();
}

void PhoneRemote::setOfferEdit(bool on)
{
    if (on == m_offerEdit) return;
    const bool was = keyed();
    m_offerEdit = on;
    qInfo().noquote() << "Phone remote: the channel editor is" << (on ? "offered" : "off");
    keyedChanged(was);
    emit changed();
}

void PhoneRemote::setOfferTour(bool on)
{
    if (on == m_offerTour) return;
    const bool was = keyed();
    m_offerTour = on;
    qInfo().noquote() << "Phone remote: the set-up tour on the phone is" << (on ? "offered" : "off");
    keyedChanged(was);
    emit changed();
}

void PhoneRemote::setOfferReport(bool on)
{
    if (on == m_offerReport) return;
    const bool was = keyed();
    m_offerReport = on;
    qInfo().noquote() << "Phone remote: problem report to the phone is" << (on ? "offered" : "off");
    keyedChanged(was);
    emit changed();
}

void PhoneRemote::setReportMaker(std::function<QByteArray()> make, std::function<QString()> issueUrl)
{
    m_makeReport = std::move(make);
    m_issueUrl = std::move(issueUrl);
}

void PhoneRemote::keyedChanged(bool was)
{
    if (keyed() == was) return;
    if (!m_setupTimer) {
        m_setupTimer = new QTimer(this);
        m_setupTimer->setInterval(m_setupLifetimeMs);
        connect(m_setupTimer, &QTimer::timeout, this, [this] { newSetupKey(); emit changed(); });
    }
    if (keyed()) {
        newSetupKey();
        start();
    } else {
        m_setupTimer->stop();
        m_setupKey.clear();
        if (!wanted()) stop();
    }
}

void PhoneRemote::setBackupMaker(std::function<QByteArray(const QString &)> make) { m_makeBackup = std::move(make); }

void PhoneRemote::setSetupStatus(const QString &status)
{
    if (status == m_setupStatus) return;
    m_setupStatus = status;
    emit changed();
}

QString PhoneRemote::checkProvider(const QVariantMap &p)
{
    const QString kind = p.value(QStringLiteral("kind")).toString();
    const QStringList need = kind == QLatin1String("xtream") ? QStringList{QStringLiteral("server"), QStringLiteral("user"), QStringLiteral("pass")}
                           : kind == QLatin1String("m3u") ? QStringList{QStringLiteral("link")}
                           : kind == QLatin1String("portal") ? QStringList{QStringLiteral("portal"), QStringLiteral("mac")}
                           : QStringList();
    if (need.isEmpty()) return QStringLiteral("Choose Xtream Codes, M3U link or Portal (MAC).");
    for (auto it = p.constBegin(); it != p.constEnd(); ++it)
        if (it.value().toString().size() > 2048) return QStringLiteral("That's too long.");
    for (const QString &k : need)
        if (p.value(k).toString().trimmed().isEmpty()) return QStringLiteral("Fill in every box.");
    return QString();
}

void PhoneRemote::setSetupText(const QString &text)
{
    if (text == m_setupText) return;
    m_setupText = text;
    emit changed();
}

QString PhoneRemote::withoutAddresses(const QString &text)
{
    static const QRegularExpression address(QStringLiteral(R"(\b[a-zA-Z][a-zA-Z0-9+.-]*://\S+)"));
    QString out = text;
    return out.replace(address, tr("the address"));
}

void PhoneRemote::setBackupHandlers(std::function<QVariantMap(const QString &)> describe,
                                    std::function<QString(const QString &, const QString &)> restore, std::function<void()> restart)
{
    m_describeBackup = std::move(describe);
    m_restoreBackup = std::move(restore);
    m_restart = std::move(restart);
}

QString PhoneRemote::backupPath() const
{
    return QDir::temp().filePath(QStringLiteral("relay-from-phone.relaybackup"));
}

void PhoneRemote::setTestResult(bool ok, const QString &message)
{
    m_test = QJsonObject{{QStringLiteral("ok"), ok}, {QStringLiteral("message"), message}};
    qInfo().noquote() << "Phone remote: test" << (ok ? "passed" : "failed");
}

void PhoneRemote::setSetupKeyLifetime(int ms)
{
    m_setupLifetimeMs = ms;
    if (m_setupTimer) m_setupTimer->setInterval(ms);
}

void PhoneRemote::newSetupKey()
{
    QByteArray fresh(12, Qt::Uninitialized);
    QRandomGenerator::system()->fillRange(reinterpret_cast<quint32 *>(fresh.data()), fresh.size() / 4);
    m_setupKey = fresh.toHex();
    if (m_setupTimer) m_setupTimer->start();   // 15 minutes from now
}

// The key goes after # : a browser never sends that part to a server.
QString PhoneRemote::setupUrl() const
{
    const QString base = url();
    return keyed() && !base.isEmpty() && !m_setupKey.isEmpty() ? base + QStringLiteral("/#k=") + QString::fromLatin1(m_setupKey) : QString();
}

bool PhoneRemote::running() const { return m_server && m_server->isListening(); }
quint16 PhoneRemote::port() const { return running() ? m_server->serverPort() : 0; }

QStringList PhoneRemote::urls() const
{
    QStringList out;
    if (!running()) return out;
    for (const QNetworkInterface &iface : QNetworkInterface::allInterfaces()) {
        const auto flags = iface.flags();
        if (!(flags & QNetworkInterface::IsUp) || !(flags & QNetworkInterface::IsRunning) || (flags & QNetworkInterface::IsLoopBack)) continue;
        for (const QNetworkAddressEntry &e : iface.addressEntries()) {
            const QHostAddress a = e.ip();
            if (a.protocol() == QAbstractSocket::IPv4Protocol && isLocal(a) && !a.isLoopback())
                out << QStringLiteral("http://%1:%2").arg(a.toString()).arg(port());
        }
    }
    // Home networks first (192.168.x, then 10.x / 172.16-31.x).
    std::stable_sort(out.begin(), out.end(), [](const QString &a, const QString &b) {
        return a.contains(QLatin1String("//192.168.")) && !b.contains(QLatin1String("//192.168."));
    });
    return out;
}

QString PhoneRemote::url() const { return urls().value(0); }
QString PhoneRemote::code() const { return QSettings().value(QStringLiteral("phone/code")).toString(); }
int PhoneRemote::paired() const { return QSettings().value(QStringLiteral("phone/paired")).toStringList().size(); }

void PhoneRemote::setNowShowing(const QString &text)
{
    if (text == m_nowShowing) return;
    m_nowShowing = text;
    emit nowShowingChanged();
}

void PhoneRemote::newCode()
{
    QSettings().setValue(QStringLiteral("phone/code"),
                         QStringLiteral("%1").arg(QRandomGenerator::system()->bounded(10000), 4, 10, QLatin1Char('0')));
}

void PhoneRemote::forgetPhones()
{
    QSettings().remove(QStringLiteral("phone/paired"));
    newCode();
    qInfo().noquote() << "Phone remote: forgot the paired phones";
    emit changed();
}

bool PhoneRemote::isLocal(const QHostAddress &peerIn)
{
    bool ok = false;
    const quint32 v4 = peerIn.toIPv4Address(&ok);   // also IPv4 written as IPv6 (::ffff:a.b.c.d)
    if (ok) {
        const QHostAddress peer(v4);
        return peer.isLoopback() || peer.isInSubnet(QHostAddress(QStringLiteral("10.0.0.0")), 8)
            || peer.isInSubnet(QHostAddress(QStringLiteral("172.16.0.0")), 12)
            || peer.isInSubnet(QHostAddress(QStringLiteral("192.168.0.0")), 16)
            || peer.isInSubnet(QHostAddress(QStringLiteral("169.254.0.0")), 16);
    }
    return peerIn.isLoopback() || peerIn.isLinkLocal() || peerIn.isUniqueLocalUnicast();
}

// A phone that isn't paired (or was forgotten in Settings): it has to pair again.
void PhoneRemote::refused(QTcpSocket *socket, const QByteArray &token)
{
    noteOnce(QStringLiteral("unpaired ") + socket->peerAddress().toString(),
             QStringLiteral("Phone remote: a phone at %1 isn't paired%2 · it shows the code screen again")
                 .arg(socket->peerAddress().toString(), token.isEmpty() ? QString() : QStringLiteral(" (forgotten, or paired with another computer)")));
    reply(socket, 403, "text/plain", "Pair this phone first.");
}

bool PhoneRemote::tokenValid(const QByteArray &token) const
{
    if (token.size() < 16) return false;
    return QSettings().value(QStringLiteral("phone/paired")).toStringList().contains(QString::fromLatin1(hashOf(token)));
}

QVariantMap PhoneRemote::qr(const QString &text)
{
    const auto code = qrcodegen::QrCode::encodeText(text.toUtf8().constData(), qrcodegen::QrCode::Ecc::MEDIUM);
    QString modules;
    modules.reserve(code.getSize() * code.getSize());
    for (int y = 0; y < code.getSize(); ++y)
        for (int x = 0; x < code.getSize(); ++x) modules += code.getModule(x, y) ? QLatin1Char('1') : QLatin1Char('0');
    return {{QStringLiteral("size"), code.getSize()}, {QStringLiteral("modules"), modules}};
}

// ---- the server --------------------------------------------------------------------------------

void PhoneRemote::start()
{
    if (running()) return;
    if (!m_server) {
        m_server = new QTcpServer(this);
        connect(m_server, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *socket = m_server->nextPendingConnection()) {
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                if (!isLocal(socket->peerAddress())) {   // home network only
                    noteOnce(QStringLiteral("refused ") + socket->peerAddress().toString(),
                             QStringLiteral("Phone remote: turned away %1 (not an address on a home network)").arg(socket->peerAddress().toString()));
                    socket->abort();
                    continue;
                }
                auto buffer = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::readyRead, this, [this, socket, buffer] {
                    buffer->append(socket->readAll());
                    // A backup from the phone may be bigger; anything else stays small.
                    const qint64 limit = buffer->startsWith("POST /setup/backup ") ? 16 * 1024 * 1024
                                       : buffer->startsWith("POST /subtitle") ? 4 * 1024 * 1024 : 64 * 1024;
                    if (buffer->size() > limit) { socket->abort(); return; }
                    const int end = buffer->indexOf("\r\n\r\n");
                    if (end < 0) return;
                    const QList<QByteArray> lines = buffer->left(end).split('\n');
                    const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
                    QHash<QByteArray, QByteArray> headers;
                    for (int i = 1; i < lines.size(); ++i) {
                        const int colon = lines[i].indexOf(':');
                        if (colon > 0) headers.insert(lines[i].left(colon).trimmed().toLower(), lines[i].mid(colon + 1).trimmed());
                    }
                    const int length = headers.value("content-length").toInt();
                    if (buffer->size() - end - 4 < length) return;   // the body isn't all here yet
                    const QByteArray body = buffer->mid(end + 4, length);
                    disconnect(socket, &QTcpSocket::readyRead, this, nullptr);
                    onRequest(socket, first.value(0), QString::fromUtf8(first.value(1)), headers, body);
                });
            }
        });
    }
    // The same address every time (the phone keeps it): 8800, waiting a few
    // seconds if it's still taken (Relay closing after an update), and only
    // then the next free port.
    if (m_server->listen(QHostAddress::Any, kFirstPort)) { announce(); return; }
    m_portTries = 0;
    auto *retry = new QTimer(this);
    retry->setInterval(500);
    connect(retry, &QTimer::timeout, this, [this, retry] {
        if (running() || !wanted()) { retry->deleteLater(); return; }
        if (m_server->listen(QHostAddress::Any, kFirstPort) || ++m_portTries >= 16) {
            retry->deleteLater();
            if (!running()) {
                qWarning().noquote() << QStringLiteral("Phone remote: port %1 is in use by another program; using the next free one (the phone needs the new address)").arg(kFirstPort);
                for (int i = 1; i < kPorts; ++i)
                    if (m_server->listen(QHostAddress::Any, quint16(kFirstPort + i))) break;
            }
            announce();
        }
    });
    retry->start();
}

// ---- shared Continue watching ------------------------------------------------------------------

namespace { constexpr quint16 kSharePort = 8799; }

bool PhoneRemote::shareContinue() const { return QSettings().value(QStringLiteral("phone/shareContinue"), true).toBool(); }

void PhoneRemote::setShareContinue(bool on)
{
    if (on == shareContinue()) return;
    QSettings().setValue(QStringLiteral("phone/shareContinue"), on);
    if (on) { if (!running()) start(); startSharing(); }
    else {
        if (m_udp) { m_udp->close(); m_udp->deleteLater(); m_udp = nullptr; }
        if (!wanted()) stop();
    }
    emit changed();
}

void PhoneRemote::continueChanged()
{
    ++m_shareStamp;
    if (m_shareSoon && !m_shareSoon->isActive()) m_shareSoon->start();
}

void PhoneRemote::startSharing()
{
    if (m_udp || !shareContinue()) return;
    if (m_relayId.isEmpty()) {
        QSettings s;
        m_relayId = s.value(QStringLiteral("phone/relayId")).toString();
        if (m_relayId.isEmpty()) {
            m_relayId = QUuid::createUuid().toString(QUuid::Id128).left(16);
            s.setValue(QStringLiteral("phone/relayId"), m_relayId);
        }
    }
    if (!m_shareNet) m_shareNet = new QNetworkAccessManager(this);
    m_udp = new QUdpSocket(this);
    if (!m_udp->bind(QHostAddress::AnyIPv4, kSharePort, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint))
        qWarning().noquote() << "Continue watching: can't hear other Relays at home:" << m_udp->errorString();
    connect(m_udp, &QUdpSocket::readyRead, this, [this] {
        while (m_udp && m_udp->hasPendingDatagrams()) {
            QHostAddress from;
            QByteArray data(int(qMax<qint64>(0, m_udp->pendingDatagramSize())), 0);
            m_udp->readDatagram(data.data(), data.size(), &from);
            const QJsonObject o = QJsonDocument::fromJson(data).object();
            const QString id = o.value(QLatin1String("relay")).toString();
            const int port = o.value(QLatin1String("port")).toInt(), stamp = o.value(QLatin1String("stamp")).toInt(-1);
            if (id.isEmpty() || id == m_relayId || port <= 0 || !isLocal(from)) continue;
            const bool fresh = !m_peerStamps.contains(id);
            if (!fresh && m_peerStamps.value(id) == stamp) continue;
            m_peerStamps.insert(id, stamp);
            if (fresh) m_shareSoon->start();   // a Relay just started: it hears this one too
            QUrl url;
            url.setScheme(QStringLiteral("http"));
            url.setHost(QHostAddress(from.toIPv4Address()).toString());
            url.setPort(port);
            url.setPath(QStringLiteral("/continue"));
            QNetworkRequest req(url);
            req.setTransferTimeout(8000);
            QNetworkReply *reply = m_shareNet->get(req);
            connect(reply, &QNetworkReply::finished, this, [this, reply, id] {
                reply->deleteLater();
                const QJsonObject shared = QJsonDocument::fromJson(reply->readAll()).object();
                if (reply->error() != QNetworkReply::NoError || shared.isEmpty()) { m_peerStamps.remove(id); return; }
                emit sharedContinue(id, shared);
            });
        }
    });
    if (!m_shareSoon) {
        m_shareSoon = new QTimer(this);
        m_shareSoon->setSingleShot(true);
        m_shareSoon->setInterval(2000);
        connect(m_shareSoon, &QTimer::timeout, this, &PhoneRemote::announceShare);
        auto *every = new QTimer(this);
        every->setInterval(30000);
        connect(every, &QTimer::timeout, this, &PhoneRemote::announceShare);
        every->start();
    }
    m_shareSoon->start();
}

void PhoneRemote::announceShare()
{
    if (!m_udp || !running() || !m_continue) return;
    const QByteArray msg = QJsonDocument(QJsonObject{{QStringLiteral("relay"), m_relayId}, {QStringLiteral("port"), int(port())},
                                                     {QStringLiteral("stamp"), m_shareStamp}}).toJson(QJsonDocument::Compact);
    m_udp->writeDatagram(msg, QHostAddress::Broadcast, kSharePort);
}

void PhoneRemote::announce()
{
    if (running()) qInfo().noquote() << "Phone remote: on, at" << (url().isEmpty() ? QStringLiteral("port %1").arg(port()) : url());
    else qWarning().noquote() << "Phone remote: couldn't open a port:" << m_server->errorString();
    emit changed();
}

void PhoneRemote::noteOnce(const QString &key, const QString &line)
{
    if (m_noted.contains(key)) return;
    if (m_noted.size() > 50) m_noted.clear();
    m_noted.insert(key);
    qWarning().noquote() << line;
}

void PhoneRemote::stop()
{
    if (m_server) m_server->close();
    qInfo().noquote() << "Phone remote: off";
}

void PhoneRemote::reply(QTcpSocket *socket, int status, const QByteArray &type, const QByteArray &body)
{
    const QByteArray text = status == 200 ? "OK" : status == 202 ? "Accepted" : status == 204 ? "No Content" : status == 403 ? "Forbidden"
                          : status == 429 ? "Too Many Requests" : status == 400 ? "Bad Request" : status == 409 ? "Conflict" : "Not Found";
    QByteArray h = "HTTP/1.1 " + QByteArray::number(status) + ' ' + text + "\r\n";
    if (!type.isEmpty()) h += "Content-Type: " + type + "\r\n";
    h += "Content-Length: " + QByteArray::number(body.size()) + "\r\n"
         "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n";
    socket->write(h + body);
    socket->disconnectFromHost();
}

void PhoneRemote::onRequest(QTcpSocket *socket, const QByteArray &method, const QString &path,
                            const QHash<QByteArray, QByteArray> &headers, const QByteArray &body)
{
    const QByteArray token = headers.value("x-relay-token");
    if (method == "GET" && (path == QLatin1String("/") || path.startsWith(QLatin1String("/?")))) {
        QFile page(QStringLiteral(":/web/remote.html"));
        page.open(QIODevice::ReadOnly);
        reply(socket, 200, "text/html; charset=utf-8", page.readAll());
        return;
    }
    if (method == "GET" && path == QLatin1String("/state")) {
        const bool ok = tokenValid(token);
        QJsonObject o{{QStringLiteral("paired"), ok}};
        if (ok) {
            o.insert(QStringLiteral("now"), m_nowShowing);
            o.insert(QStringLiteral("setup"), m_setup);
            if (m_offerBackup) o.insert(QStringLiteral("offerBackup"), true);
            if (m_offerTour) o.insert(QStringLiteral("offerTour"), true);
            if (m_offerEdit) o.insert(QStringLiteral("offerEdit"), true);
            if (m_offerReport) {
                o.insert(QStringLiteral("offerReport"), true);
                o.insert(QStringLiteral("issueUrl"), m_issueUrl ? m_issueUrl() : QString());
            }
            o.insert(QStringLiteral("setupStatus"), m_setupStatus);
            if (!m_setupText.isEmpty()) o.insert(QStringLiteral("setupText"), withoutAddresses(m_setupText));
            if (m_setup && !m_setupGoal.isEmpty()) o.insert(QStringLiteral("setupGoal"), m_setupGoal);
            if (!m_test.isEmpty()) o.insert(QStringLiteral("setupTest"), m_test);
            o.insert(QStringLiteral("field"), QJsonObject::fromVariantMap(RemoteInput::fieldState()));
        }
        reply(socket, 200, "application/json", QJsonDocument(o).toJson(QJsonDocument::Compact));
        return;
    }
    if (method == "POST" && path == QLatin1String("/pair")) {
        const QDateTime now = QDateTime::currentDateTimeUtc();
        if (m_lockedUntil.isValid() && now < m_lockedUntil) { reply(socket, 429, "text/plain", "Too many wrong codes. Wait a minute."); return; }
        const QJsonObject asked = QJsonDocument::fromJson(body).object();
        const QString given = asked.value(QLatin1String("code")).toString().trimmed();
        const QByteArray key = asked.value(QLatin1String("key")).toString().toLatin1();
        // The QR code's one-time key (setup), or the code Relay shows.
        const bool byKey = !key.isEmpty() && !m_setupKey.isEmpty() && key == m_setupKey;
        if (!byKey && (given.isEmpty() || given != code())) {
            if (++m_wrongCodes >= kMaxWrongCodes) {
                // Too many guesses: wait, and a new code.
                m_wrongCodes = 0;
                m_lockedUntil = now.addSecs(60);
                newCode();
                emit changed();
                qWarning().noquote() << "Phone remote: too many wrong codes from" << socket->peerAddress().toString() << "· new code";
            }
            reply(socket, 403, "text/plain", "That code isn't right.");
            return;
        }
        m_wrongCodes = 0;
        if (byKey) newSetupKey();   // once only: the next phone gets a new QR code
        QByteArray fresh(24, Qt::Uninitialized);
        QRandomGenerator::system()->fillRange(reinterpret_cast<quint32 *>(fresh.data()), fresh.size() / 4);
        const QByteArray newToken = fresh.toHex();
        QSettings s;
        QStringList pairedList = s.value(QStringLiteral("phone/paired")).toStringList();
        pairedList << QString::fromLatin1(hashOf(newToken));
        s.setValue(QStringLiteral("phone/paired"), pairedList);
        qInfo().noquote() << "Phone remote: paired a phone at" << socket->peerAddress().toString() << (byKey ? "(setup QR code)" : "");
        emit changed();
        emit phonePaired();
        reply(socket, 200, "application/json", QJsonDocument(QJsonObject{{QStringLiteral("token"), QString::fromLatin1(newToken)}}).toJson(QJsonDocument::Compact));
        return;
    }
    if (method == "POST" && path.startsWith(QLatin1String("/a/"))) {
        if (!tokenValid(token)) { refused(socket, token); return; }
        const QString action = path.mid(3);
        if (!RemoteInput::actions().contains(action)) { reply(socket, 400, "text/plain", "Unknown button."); return; }
        emit m_remote->used(QStringLiteral("phone"));
        m_remote->trigger(action);
        reply(socket, 204, QByteArray(), QByteArray());
        return;
    }
    // Test a provider (setup): Relay signs in and answers in /state, in plain words.
    if (method == "POST" && path == QLatin1String("/setup/test")) {
        if (!tokenValid(token)) { refused(socket, token); return; }
        if (!m_setup) { reply(socket, 409, "text/plain", "Relay isn't waiting for a playlist now."); return; }
        const QJsonObject o = QJsonDocument::fromJson(body).object();
        QVariantMap p;
        for (const char *k : {"kind", "name", "server", "user", "pass", "link", "portal", "mac"})
            p.insert(QLatin1String(k), o.value(QLatin1String(k)).toString());
        const QString wrong = checkProvider(p);
        if (!wrong.isEmpty()) { reply(socket, 400, "text/plain", wrong.toUtf8()); return; }
        qInfo().noquote() << "Phone remote: testing a provider ·" << p.value(QStringLiteral("kind")).toString();
        m_test = QJsonObject{{QStringLiteral("busy"), true}};
        emit testRequested(p);
        reply(socket, 202, QByteArray(), QByteArray());
        return;
    }
    // Restore a backup (setup): the file comes up, Relay says what's in it;
    // then, when asked, restores it and starts again.
    if (method == "POST" && (path == QLatin1String("/setup/backup") || path == QLatin1String("/setup/backup/restore"))) {
        if (!tokenValid(token)) { refused(socket, token); return; }
        if (!m_setup) { reply(socket, 409, "text/plain", "Relay isn't waiting for a playlist now."); return; }
        if (!m_describeBackup || !m_restoreBackup) { reply(socket, 404, "text/plain", "Not here."); return; }
        if (path == QLatin1String("/setup/backup")) {
            QFile f(backupPath());
            if (body.isEmpty() || !f.open(QIODevice::WriteOnly) || f.write(body) != body.size()) {
                reply(socket, 400, "text/plain", "Relay couldn't take that file.");
                return;
            }
            f.close();
            const QVariantMap d = m_describeBackup(f.fileName());
            if (!d.value(QStringLiteral("ok")).toBool()) {
                QFile::remove(f.fileName());
                reply(socket, 400, "text/plain", d.value(QStringLiteral("error")).toString().toUtf8());
                return;
            }
            qInfo().noquote() << "Phone remote: a backup came from the phone";
            const QJsonObject o{{QStringLiteral("locked"), d.value(QStringLiteral("locked")).toBool()},
                                {QStringLiteral("created"), d.value(QStringLiteral("created")).toString()},
                                {QStringLiteral("playlists"), QJsonArray::fromStringList(d.value(QStringLiteral("playlists")).toStringList())}};
            reply(socket, 200, "application/json", QJsonDocument(o).toJson(QJsonDocument::Compact));
            return;
        }
        if (!QFile::exists(backupPath())) { reply(socket, 409, "text/plain", "Send the backup first."); return; }
        const bool locked = m_describeBackup(backupPath()).value(QStringLiteral("locked")).toBool();
        const QString error = m_restoreBackup(backupPath(), QJsonDocument::fromJson(body).object().value(QLatin1String("passphrase")).toString());
        if (error.isEmpty() || !locked) QFile::remove(backupPath());   // a wrong passphrase: again
        if (!error.isEmpty()) { reply(socket, 400, "text/plain", error.toUtf8()); return; }
        qInfo().noquote() << "Phone remote: restoring the backup from the phone; Relay starts again";
        reply(socket, 202, QByteArray(), QByteArray());
        if (m_restart) QTimer::singleShot(1500, this, m_restart);   // the phone hears it first
        return;
    }
    // The channel editor: many channels hidden, renamed, listed and sorted at once.
    if (path.startsWith(QLatin1String("/edit/"))) {
        if (!tokenValid(token)) { refused(socket, token); return; }
        if (!m_offerEdit || !m_channels) { reply(socket, 409, "text/plain", "Relay isn't offering the channel editor now."); return; }
        const QJsonObject in = QJsonDocument::fromJson(body).object();
        QJsonObject out;
        if (method == "GET" && path == QLatin1String("/edit/groups")) out = m_channels->editorGroups();
        else if (method == "POST" && path == QLatin1String("/edit/channels"))
            out = m_channels->editorChannels(in.value(QLatin1String("group")).toString(), in.value(QLatin1String("q")).toString(),
                                             in.value(QLatin1String("hidden")).toBool(), qMax(0, in.value(QLatin1String("offset")).toInt()),
                                             qBound(1, in.value(QLatin1String("limit")).toInt(100), 500));
        else if (method == "POST" && path == QLatin1String("/edit/apply")) {
            out = m_channels->editorApply(in);
            qInfo().noquote() << "Phone remote: channel changes from the phone ·" << out.value(QLatin1String("hidden")).toInt() << "hidden,"
                              << out.value(QLatin1String("renamed")).toInt() << "renamed";
        } else { reply(socket, 404, "text/plain", "Not here."); return; }
        reply(socket, 200, "application/json", QJsonDocument(out).toJson(QJsonDocument::Compact));
        return;
    }
    // The set-up tour, answered from the phone while it is open on the screen.
    if (path == QLatin1String("/tour") || path == QLatin1String("/tour/apply") || path == QLatin1String("/tour/skip")) {
        if (!tokenValid(token)) { refused(socket, token); return; }
        if (!m_offerTour || !m_tour) { reply(socket, 409, "text/plain", "Relay isn't showing the set-up tour now."); return; }
        if (method == "GET" && path == QLatin1String("/tour")) {
            reply(socket, 200, "application/json", QJsonDocument(m_tour->toJson()).toJson(QJsonDocument::Compact));
            return;
        }
        if (method != "POST") { reply(socket, 405, "text/plain", "Not here."); return; }
        if (path == QLatin1String("/tour")) {
            m_tour->answer(QJsonDocument::fromJson(body).object());
            reply(socket, 200, "application/json", QJsonDocument(m_tour->toJson()).toJson(QJsonDocument::Compact));
        } else if (path == QLatin1String("/tour/apply")) {
            const int n = m_tour->apply();
            reply(socket, 200, "application/json", QJsonDocument(QJsonObject{{QStringLiteral("hidden"), n}}).toJson(QJsonDocument::Compact));
        } else {
            m_tour->finish();
            reply(socket, 204, QByteArray(), QByteArray());
        }
        return;
    }
    // Download a backup (offered after setup), locked with the passphrase the
    // phone sends. Only a paired phone gets it, and only while Relay offers it.
    if (method == "POST" && path == QLatin1String("/backup.relaybackup")) {
        if (!tokenValid(token)) { refused(socket, token); return; }
        if (!m_offerBackup || !m_makeBackup) { reply(socket, 409, "text/plain", "Relay isn't offering a backup now."); return; }
        const QString passphrase = QJsonDocument::fromJson(body).object().value(QLatin1String("passphrase")).toString();
        const QString wrong = BackupLock::problem(passphrase);
        if (!wrong.isEmpty()) { reply(socket, 400, "text/plain", wrong.toUtf8()); return; }
        const QByteArray file = m_makeBackup(passphrase);
        if (file.isEmpty()) { reply(socket, 400, "text/plain", "Relay couldn't make the backup."); return; }
        qInfo().noquote() << "Phone remote: a backup went to the phone";
        reply(socket, 200, "application/octet-stream", file);
        emit backupDownloaded();
        return;
    }
    // Report a problem: paired phones only, and only while Relay offers it.
    if (method == "GET" && path == QLatin1String("/report.txt")) {
        if (!tokenValid(token)) { refused(socket, token); return; }
        if (!m_offerReport || !m_makeReport) { reply(socket, 409, "text/plain", "Relay isn't offering a report now."); return; }
        qInfo().noquote() << "Phone remote: the problem report went to the phone";
        reply(socket, 200, "text/plain; charset=utf-8", m_makeReport());
        return;
    }
    // Add a provider (setup): the login goes to Relay and is never sent back or logged.
    if (method == "POST" && path == QLatin1String("/setup/provider")) {
        if (!tokenValid(token)) { refused(socket, token); return; }
        if (!m_setup) { reply(socket, 409, "text/plain", "Relay isn't waiting for a playlist now."); return; }
        const QJsonObject o = QJsonDocument::fromJson(body).object();
        QVariantMap p;
        for (const char *k : {"kind", "name", "server", "user", "pass", "link", "portal", "mac", "output", "epg", "ua", "backups"})
            p.insert(QLatin1String(k), o.value(QLatin1String(k)).toString());
        const QString wrong = checkProvider(p);
        if (!wrong.isEmpty()) { reply(socket, 400, "text/plain", wrong.toUtf8()); return; }
        qInfo().noquote() << "Phone remote: a provider came from the phone ·" << p.value(QStringLiteral("kind")).toString();
        emit m_remote->used(QStringLiteral("phone"));
        m_setupStatus = QStringLiteral("busy");   // until Relay says otherwise
        emit providerSubmitted(p);
        reply(socket, 204, QByteArray(), QByteArray());
        emit changed();
        return;
    }
    if (method == "POST" && path == QLatin1String("/text")) {
        if (!tokenValid(token)) { refused(socket, token); return; }
        const QJsonValue text = QJsonDocument::fromJson(body).object().value(QLatin1String("text"));
        if (!text.isString()) { reply(socket, 400, "text/plain", "No text."); return; }
        if (!m_remote->setFieldText(text.toString())) { reply(socket, 409, "text/plain", "Nothing to type into."); return; }
        reply(socket, 204, QByteArray(), QByteArray());
        return;
    }
    // Another Relay at home asking where this one's watcher got to.
    if (method == "GET" && path == QLatin1String("/continue")) {
        if (!shareContinue() || !m_continue) { reply(socket, 404, "text/plain", "Not shared."); return; }
        reply(socket, 200, "application/json", QJsonDocument(m_continue()).toJson(QJsonDocument::Compact));
        return;
    }
    if (method == "POST" && path == QLatin1String("/subtitle")) {
        if (!tokenValid(token)) { refused(socket, token); return; }
        const QVariantList cues = VodService::parseSubtitles(VodService::subtitleText(body));
        if (cues.isEmpty()) { reply(socket, 400, "text/plain", "No subtitles in that file (.srt or .vtt)."); return; }
        emit subtitleReceived(cues, QString::fromUtf8(QByteArray::fromPercentEncoding(headers.value("x-relay-name"))).left(80));
        reply(socket, 204, QByteArray(), QByteArray());
        return;
    }
    reply(socket, 404, "text/plain", "Not here.");
}
