#include "Servers.h"

#include "sources/XtreamParser.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QNetworkReply>
#include <QPointer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <QtDebug>

#include <memory>

Servers *Servers::instance()
{
    static Servers *s = new Servers(QCoreApplication::instance());
    return s;
}

QString Servers::origin(const QString &url)
{
    const int at = url.indexOf(QLatin1String("://"));
    if (at <= 0) return QString();
    int end = url.indexOf(QLatin1Char('/'), at + 3);
    for (const QChar c : {QLatin1Char('?'), QLatin1Char('#')}) {
        const int e = url.indexOf(c, at + 3);
        if (e >= 0 && (end < 0 || e < end)) end = e;
    }
    QString authority = url.mid(at + 3, end < 0 ? -1 : end - at - 3);
    if (const int user = authority.lastIndexOf(QLatin1Char('@')); user >= 0) authority = authority.mid(user + 1);
    const QString scheme = url.left(at).toLower();
    authority = authority.toLower();
    const bool bracket = authority.startsWith(QLatin1Char('['));
    const int colon = authority.lastIndexOf(QLatin1Char(':'));
    const bool hasPort = colon > 0 && (!bracket || colon > authority.indexOf(QLatin1Char(']')));
    if (!hasPort) authority += scheme == QLatin1String("https") ? QStringLiteral(":443") : QStringLiteral(":80");
    return scheme + QStringLiteral("://") + authority;
}

QString Servers::originOrEmpty(const QString &address)
{
    const QString a = address.trimmed();
    if (a.isEmpty()) return QString();
    const QUrl u = XtreamParser::normalizeServer(a);
    return u.host().isEmpty() ? QString() : origin(u.toString());
}

bool Servers::noAnswer(QNetworkReply *reply)
{
    const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (http == 502 || http == 503 || http == 504 || (http >= 520 && http <= 526)) return true;   // a proxy in front of a dead server
    switch (reply->error()) {
    case QNetworkReply::ConnectionRefusedError:
    case QNetworkReply::RemoteHostClosedError:
    case QNetworkReply::HostNotFoundError:
    case QNetworkReply::TimeoutError:
    case QNetworkReply::OperationCanceledError:   // the transfer timeout
    case QNetworkReply::TemporaryNetworkFailureError:
    case QNetworkReply::NetworkSessionFailedError:
    case QNetworkReply::SslHandshakeFailedError:
    case QNetworkReply::UnknownNetworkError:
        return true;
    default:
        return false;
    }
}

void Servers::setPlaylist(const QString &id, const QString &name, const QString &primary, const QStringList &backups, int current)
{
    QMutexLocker lock(&m_mutex);
    Group g;
    g.name = name;
    for (const QString &a : QStringList{primary} + backups) {
        const QString o = originOrEmpty(a);
        if (!o.isEmpty() && !g.addresses.contains(o)) g.addresses << o;
    }
    for (auto it = m_byOrigin.begin(); it != m_byOrigin.end();)
        it = it.value() == id ? m_byOrigin.erase(it) : std::next(it);
    if (g.addresses.size() < 2) { m_groups.remove(id); return; }   // nothing to switch between
    g.current = qBound(0, current, int(g.addresses.size()) - 1);
    if (const auto old = m_groups.constFind(id); old != m_groups.constEnd() && old->addresses == g.addresses) g.current = old->current;
    for (const QString &o : std::as_const(g.addresses)) m_byOrigin.insert(o, id);
    m_groups.insert(id, g);
}

void Servers::removeOthers(const QStringList &ids)
{
    QMutexLocker lock(&m_mutex);
    for (const QString &id : m_groups.keys())
        if (!ids.contains(id)) {
            m_groups.remove(id);
            for (auto it = m_byOrigin.begin(); it != m_byOrigin.end();)
                it = it.value() == id ? m_byOrigin.erase(it) : std::next(it);
        }
}

QString Servers::route(const QString &url) const
{
    QMutexLocker lock(&m_mutex);
    if (m_groups.isEmpty()) return url;
    const QString o = origin(url);
    const auto id = m_byOrigin.constFind(o);
    if (id == m_byOrigin.constEnd()) return url;
    const Group &g = m_groups[*id];
    const QString &to = g.addresses[g.current];
    if (to == o) return url;
    // Everything after the address stays: the path holds the login and the stream.
    const int at = url.indexOf(QLatin1String("://"));
    int end = url.indexOf(QLatin1Char('/'), at + 3);
    for (const QChar c : {QLatin1Char('?'), QLatin1Char('#')}) {
        const int e = url.indexOf(c, at + 3);
        if (e >= 0 && (end < 0 || e < end)) end = e;
    }
    return to + (end < 0 ? QString() : url.mid(end));
}

int Servers::current(const QString &id) const
{
    QMutexLocker lock(&m_mutex);
    const auto g = m_groups.constFind(id);
    return g == m_groups.constEnd() ? -1 : g->current;
}

void Servers::probe(const QString &address, std::function<void(bool)> done)
{
    const QUrl u(address);
    auto *socket = new QTcpSocket(this);
    auto finished = std::make_shared<bool>(false);
    auto end = [socket, finished, done](bool ok) {
        if (*finished) return;
        *finished = true;
        socket->abort();
        socket->deleteLater();
        done(ok);
    };
    connect(socket, &QTcpSocket::connected, this, [end] { end(true); });
    connect(socket, &QTcpSocket::errorOccurred, this, [end] { end(false); });
    QTimer::singleShot(m_probeMs, socket, [end] { end(false); });
    socket->connectToHost(u.host(), quint16(u.port(u.scheme() == QLatin1String("https") ? 443 : 80)));
}

void Servers::recover(const QString &url, std::function<void(bool)> done)
{
    QString id;
    QStringList addresses;
    int from = 0;
    const QString in = origin(route(url));   // (route() takes the lock itself)
    {
        QMutexLocker lock(&m_mutex);
        const auto it = m_byOrigin.constFind(in);
        if (it == m_byOrigin.constEnd()) { QMetaObject::invokeMethod(this, [done] { done(false); }, Qt::QueuedConnection); return; }
        id = *it;
        Group &g = m_groups[id];
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - g.checking < 2 * m_probeMs) { QMetaObject::invokeMethod(this, [done] { done(false); }, Qt::QueuedConnection); return; }
        g.checking = now;
        addresses = g.addresses;
        from = g.current;
    }
    // The one in use first: answering, it isn't the address's fault.
    auto order = std::make_shared<QList<int>>();
    for (int i = 0; i < addresses.size(); ++i) order->append((from + i) % int(addresses.size()));
    auto step = std::make_shared<std::function<void()>>();
    QPointer<Servers> self(this);
    *step = [self, id, addresses, order, step, done, from] {
        if (!self) return;
        if (order->isEmpty()) {
            qWarning().noquote() << "Servers: none of the playlist's addresses answers";
            if (QMutexLocker lock(&self->m_mutex); self->m_groups.contains(id)) self->m_groups[id].checking = 0;
            done(false);
            return;
        }
        const int i = order->takeFirst();
        self->probe(addresses[i], [self, id, i, from, step, done](bool ok) {
            if (!self) return;
            if (!ok) { (*step)(); return; }
            QString name;
            {
                QMutexLocker lock(&self->m_mutex);
                if (!self->m_groups.contains(id)) { done(false); return; }
                Group &g = self->m_groups[id];
                g.checking = 0;
                g.current = i;
                name = g.name;
            }
            if (i == from) { done(false); return; }   // the one in use answers: something else is wrong
            qInfo().noquote() << QStringLiteral("Servers: %1's address %2 doesn't answer; using %3")
                                     .arg(name).arg(from + 1).arg(i + 1);
            emit self->switched(id, name, i);
            done(true);
        });
    };
    (*step)();
}
