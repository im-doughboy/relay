#include "LaunchLink.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QUrl>
#include <QUrlQuery>

namespace {
const QStringList kActions = {QStringLiteral("home"), QStringLiteral("guide"), QStringLiteral("movies"), QStringLiteral("search"),
                              QStringLiteral("favorites"), QStringLiteral("settings"), QStringLiteral("channel")};

LaunchLink::Link make(QString action, QString text)
{
    action = action.trimmed().toLower();
    if (action == QLatin1String("series")) action = QStringLiteral("movies");
    if (!kActions.contains(action)) return {};
    // Only a search and a channel take words.
    if (action != QLatin1String("search") && action != QLatin1String("channel")) text.clear();
    text = text.trimmed().left(200);
    if (action == QLatin1String("channel") && text.isEmpty()) return {};
    return {action, text};
}

LaunchLink::Link fromUrl(const QString &text)
{
    const QUrl url(text.trimmed(), QUrl::TolerantMode);
    if (url.scheme().compare(QLatin1String("relay"), Qt::CaseInsensitive) != 0) return {};
    // relay://guide, relay:guide and relay:///guide are the same.
    QString action = url.host();
    QString rest = url.path();
    if (action.isEmpty()) {
        const QStringList parts = rest.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        action = parts.value(0);
        rest = parts.mid(1).join(QLatin1Char('/'));
    }
    QString words = rest.startsWith(QLatin1Char('/')) ? rest.mid(1) : rest;
    const QUrlQuery query(url);
    for (const char *key : {"q", "query", "text", "name", "number"})
        if (query.hasQueryItem(QLatin1String(key))) { words = query.queryItemValue(QLatin1String(key), QUrl::FullyDecoded); break; }
    return make(action, words);
}
} // namespace

LaunchLink::Link LaunchLink::parse(const QString &argument)
{
    const QString arg = argument.trimmed();
    if (arg.startsWith(QLatin1Char('{'))) {
        // An LG TV: {"event":"launch", ..., "parameters": {"link": "relay://guide"}} or the words apart.
        const QJsonObject all = QJsonDocument::fromJson(arg.toUtf8()).object();
        const QJsonObject p = all.contains(QLatin1String("parameters")) ? all.value(QLatin1String("parameters")).toObject() : all;
        if (p.contains(QLatin1String("link"))) return fromUrl(p.value(QLatin1String("link")).toString());
        return make(p.value(QLatin1String("action")).toString(), p.value(QLatin1String("text")).toVariant().toString());
    }
    return fromUrl(arg);
}

static QString s_serverName = QStringLiteral("RelayLaunchLinks");
QString LaunchLink::serverName() { return s_serverName; }
void LaunchLink::setServerNameForTests(const QString &name) { s_serverName = name; }

bool LaunchLink::forward(const QString &argument)
{
    QLocalSocket socket;
    socket.connectToServer(serverName());
    if (!socket.waitForConnected(500)) return false;
    const QByteArray bytes = argument.toUtf8();
    if (socket.write(bytes) != bytes.size()) return false;
    socket.flush();
    // Written already (nothing left to wait for), or on its way.
    const bool sent = socket.bytesToWrite() == 0 || socket.waitForBytesWritten(1000);
    socket.disconnectFromServer();
    if (socket.state() != QLocalSocket::UnconnectedState) socket.waitForDisconnected(500);
    return sent;
}

bool LaunchLink::listen()
{
    if (m_server) return true;
    m_server = new QLocalServer(this);
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    QLocalServer::removeServer(serverName());   // one a crashed Relay left
    if (!m_server->listen(serverName())) return false;
    connect(m_server, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *s = m_server->nextPendingConnection()) {
            connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
            connect(s, &QLocalSocket::readyRead, this, [this, s] { open(QString::fromUtf8(s->read(4096))); });
        }
    });
    return true;
}

void LaunchLink::open(const QString &argument)
{
    const Link link = parse(argument);
    if (link.valid()) emit requested(link.action, link.text);
}
