#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QString>

class QTcpSocket;
class QTimer;

// Turning the TV off from Relay (QML: TvPower): standby through the TV's own
// remote-control service (the one LG's phone app uses, ws://127.0.0.1:3000
// on the TV itself). The first time, the TV asks on screen whether Relay may
// control it; the key it then gives is kept with Relay's other logins (in
// Relay's private folder on the TV). On a computer it isn't available.
class TvPower : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(bool paired READ paired NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)

public:
    explicit TvPower(QObject *parent = nullptr);
    ~TvPower() override;

    bool available() const { return m_available; }
    bool paired() const;
    bool busy() const { return m_socket != nullptr; }
    QString status() const { return m_status; }

    // Asks the TV for its permission (it asks on screen): pairingDone(ok).
    Q_INVOKABLE void pair();
    // Standby now: turnedOff(ok). Not paired, or the TV said no: ok is false.
    Q_INVOKABLE void turnOff();
    Q_INVOKABLE void forget();

    // Tests: another address, and on a computer too.
    void setAddress(const QString &host, quint16 port) { m_host = host; m_port = port; m_available = true; }

    // One WebSocket text frame as a client sends it (masked).
    static QByteArray frame(const QByteArray &text);
    // Takes one whole frame off the front of `buffer`: its opcode and
    // payload, or -1 when it isn't all there yet.
    static int takeFrame(QByteArray &buffer, QByteArray &payload);

signals:
    void changed();
    void pairingDone(bool ok);
    void turnedOff(bool ok);

private:
    enum class Goal { Pair, TurnOff };
    void start(Goal goal);
    void finish(bool ok, const QString &status);
    void onMessage(const QJsonObject &m);
    void send(const QJsonObject &m);
    QJsonObject registration() const;

    bool m_available = false;
    QString m_host = QStringLiteral("127.0.0.1");
    quint16 m_port = 3000;
    QString m_status;
    Goal m_goal = Goal::Pair;
    QPointer<QTcpSocket> m_socket;
    QTimer *m_timeout = nullptr;
    QByteArray m_buffer;
    bool m_upgraded = false;
};
