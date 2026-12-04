#include "TvPower.h"

#include "SecretStore.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QTcpSocket>
#include <QTimer>
#include <QtDebug>

namespace {
const QString kKey = QStringLiteral("tv-power-key");
}

TvPower::TvPower(QObject *parent) : QObject(parent)
{
#ifdef RELAY_WEBOS
    m_available = true;
#endif
    m_timeout = new QTimer(this);
    m_timeout->setSingleShot(true);
    connect(m_timeout, &QTimer::timeout, this, [this] {
        finish(false, m_goal == Goal::Pair ? tr("The TV didn't answer. Try again, and choose Accept on the TV.")
                                           : tr("The TV didn't answer."));
    });
}

TvPower::~TvPower()
{
    if (m_socket) m_socket->abort();
}

bool TvPower::paired() const { return !SecretStore::read(kKey).isEmpty(); }

void TvPower::forget()
{
    SecretStore::remove(kKey);
    m_status.clear();
    emit changed();
}

void TvPower::pair() { start(Goal::Pair); }

void TvPower::turnOff()
{
    if (!paired()) { emit turnedOff(false); return; }
    start(Goal::TurnOff);
}

void TvPower::start(Goal goal)
{
    if (!m_available) { emit goal == Goal::Pair ? pairingDone(false) : turnedOff(false); return; }
    if (m_socket) { m_socket->abort(); m_socket->deleteLater(); }
    m_goal = goal;
    m_buffer.clear();
    m_upgraded = false;
    m_status = goal == Goal::Pair ? tr("Asking the TV… choose Accept on the screen.") : QString();
    auto *socket = new QTcpSocket(this);
    m_socket = socket;
    connect(socket, &QTcpSocket::connected, this, [this, socket] {
        QByteArray nonce(16, 0);
        for (char &c : nonce) c = char(QRandomGenerator::global()->bounded(256));
        socket->write("GET / HTTP/1.1\r\nHost: " + m_host.toLatin1() + ':' + QByteArray::number(m_port)
                      + "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " + nonce.toBase64()
                      + "\r\nSec-WebSocket-Version: 13\r\n\r\n");
    });
    connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
        m_buffer += socket->readAll();
        if (!m_upgraded) {
            const int end = m_buffer.indexOf("\r\n\r\n");
            if (end < 0) return;
            if (!m_buffer.startsWith("HTTP/1.1 101")) { finish(false, tr("The TV's remote control service turned Relay away.")); return; }
            m_buffer.remove(0, end + 4);
            m_upgraded = true;
            send(registration());
        }
        QByteArray payload;
        int op;
        while (m_socket == socket && (op = takeFrame(m_buffer, payload)) >= 0) {
            if (op == 9) socket->write(frame(payload).replace(0, 1, "\x8A"));   // ping: pong
            else if (op == 8) { finish(false, tr("The TV closed the connection.")); return; }
            else if (op == 1) onMessage(QJsonDocument::fromJson(payload).object());
        }
    });
    connect(socket, &QTcpSocket::errorOccurred, this, [this, socket] {
        if (m_socket == socket) finish(false, tr("Can't reach the TV's remote control service."));
    });
    // Pairing waits for someone to answer on the TV; standby doesn't.
    m_timeout->start(goal == Goal::Pair ? 90000 : 10000);
    emit changed();
    socket->connectToHost(m_host, m_port);
}

QJsonObject TvPower::registration() const
{
    QJsonObject payload{{QStringLiteral("forcePairing"), false}, {QStringLiteral("pairingType"), QStringLiteral("PROMPT")},
                        {QStringLiteral("manifest"), QJsonObject{
                             {QStringLiteral("manifestVersion"), 1},
                             {QStringLiteral("appVersion"), QStringLiteral("1.0")},
                             {QStringLiteral("signed"), QJsonObject{{QStringLiteral("appId"), QStringLiteral("com.imdoughboy.relay")},
                                                                    {QStringLiteral("vendorId"), QStringLiteral("im-doughboy")},
                                                                    {QStringLiteral("localizedAppNames"), QJsonObject{{QString(), QStringLiteral("Relay")}}}}},
                             {QStringLiteral("permissions"), QJsonArray{QStringLiteral("CONTROL_POWER"), QStringLiteral("READ_POWER_STATE")}}}}};
    const QString key = SecretStore::read(kKey);
    if (!key.isEmpty()) payload.insert(QStringLiteral("client-key"), key);
    return QJsonObject{{QStringLiteral("type"), QStringLiteral("register")}, {QStringLiteral("id"), QStringLiteral("register")},
                       {QStringLiteral("payload"), payload}};
}

void TvPower::onMessage(const QJsonObject &m)
{
    const QString type = m.value(QLatin1String("type")).toString();
    const QJsonObject payload = m.value(QLatin1String("payload")).toObject();
    if (type == QLatin1String("registered")) {
        const QString key = payload.value(QLatin1String("client-key")).toString();
        if (!key.isEmpty()) SecretStore::write(kKey, key);
        if (m_goal == Goal::Pair) { finish(true, tr("Relay can turn off the TV.")); return; }
        send(QJsonObject{{QStringLiteral("type"), QStringLiteral("request")}, {QStringLiteral("id"), QStringLiteral("off")},
                         {QStringLiteral("uri"), QStringLiteral("ssap://system/turnOff")}});
        return;
    }
    if (type == QLatin1String("error")) {
        const QString why = m.value(QLatin1String("error")).toString();
        qWarning().noquote() << "TV power: the TV said" << why;
        if (m.value(QLatin1String("id")).toString() == QLatin1String("register") && m_goal == Goal::TurnOff)
            SecretStore::remove(kKey);   // the TV forgot Relay (or it was turned down): ask again next time
        finish(false, m_goal == Goal::Pair ? tr("The TV said no.") : tr("The TV wouldn't turn off: %1").arg(why));
        return;
    }
    if (type == QLatin1String("response") && m.value(QLatin1String("id")).toString() == QLatin1String("off"))
        finish(payload.value(QLatin1String("returnValue")).toBool(true), QString());
    // "response" to register with pairingType PROMPT: the TV is asking on screen.
}

void TvPower::send(const QJsonObject &m)
{
    if (m_socket) m_socket->write(frame(QJsonDocument(m).toJson(QJsonDocument::Compact)));
}

void TvPower::finish(bool ok, const QString &status)
{
    m_timeout->stop();
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
    m_status = status;
    qInfo().noquote() << (m_goal == Goal::Pair ? "TV power: pairing" : "TV power: standby") << (ok ? "worked" : "didn't work");
    emit changed();
    if (m_goal == Goal::Pair) emit pairingDone(ok);
    else emit turnedOff(ok);
}

QByteArray TvPower::frame(const QByteArray &text)
{
    QByteArray out;
    out.append(char(0x81));
    const qsizetype n = text.size();
    if (n < 126) out.append(char(0x80 | n));
    else if (n < 65536) { out.append(char(0x80 | 126)); out.append(char(n >> 8)); out.append(char(n & 0xff)); }
    else { out.append(char(0x80 | 127)); for (int i = 7; i >= 0; --i) out.append(char((quint64(n) >> (8 * i)) & 0xff)); }
    char mask[4];
    for (char &c : mask) c = char(QRandomGenerator::global()->bounded(256));
    out.append(mask, 4);
    for (qsizetype i = 0; i < n; ++i) out.append(char(text[i] ^ mask[i % 4]));
    return out;
}

int TvPower::takeFrame(QByteArray &buffer, QByteArray &payload)
{
    if (buffer.size() < 2) return -1;
    const auto b = [&](qsizetype i) { return quint8(buffer[i]); };
    const int op = b(0) & 0x0f;
    const bool masked = b(1) & 0x80;
    quint64 n = b(1) & 0x7f;
    qsizetype at = 2;
    if (n == 126) { if (buffer.size() < 4) return -1; n = (quint64(b(2)) << 8) | b(3); at = 4; }
    else if (n == 127) { if (buffer.size() < 10) return -1; n = 0; for (int i = 0; i < 8; ++i) n = (n << 8) | b(2 + i); at = 10; }
    const qsizetype maskAt = at;
    if (masked) at += 4;
    if (quint64(buffer.size() - at) < n) return -1;
    payload = buffer.mid(at, qsizetype(n));
    if (masked) for (qsizetype i = 0; i < payload.size(); ++i) payload[i] = char(payload[i] ^ buffer[maskAt + i % 4]);
    buffer.remove(0, at + qsizetype(n));
    return op;
}
