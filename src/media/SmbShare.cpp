#include "SmbShare.h"

#include <QHash>
#include <QHostAddress>
#include <QMutex>
#include <QRandomGenerator>
#include <QSettings>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>
#include <QtDebug>

#include <cerrno>
#include <cstdint>
#include <ctime>
#include <fcntl.h>
#include <thread>
#include <vector>

extern "C" {
#include <smb2/smb2.h>
#include <smb2/libsmb2.h>
}

struct SmbShare::State {
    QMutex lock;
    QHash<QString, Login> logins;
    QString key;
};

namespace {
constexpr int kTimeout = 15;              // seconds for the share to answer
constexpr qint64 kAhead = 4 << 20;        // bytes waiting to go to the player before reading more

// A connected share; disconnected and freed when it goes.
struct Session {
    smb2_context *ctx = nullptr;
    bool connected = false;
    QString error;
    bool turnedAway = false;

    explicit Session(const SmbShare::Login &l)
    {
        ctx = smb2_init_context();
        if (!ctx) { error = QStringLiteral("no memory"); return; }
        smb2_set_timeout(ctx, kTimeout);
        smb2_set_security_mode(ctx, SMB2_NEGOTIATE_SIGNING_ENABLED);
        QString user = l.user.trimmed();
        const qsizetype slash = user.indexOf(QLatin1Char('\\'));
        if (slash > 0) {
            smb2_set_domain(ctx, user.left(slash).toUtf8().constData());
            user = user.mid(slash + 1);
        }
        if (user.isEmpty()) user = QStringLiteral("guest");
        const QByteArray u = user.toUtf8();
        smb2_set_user(ctx, u.constData());
        smb2_set_password(ctx, l.password.toUtf8().constData());
        const int rc = smb2_connect_share(ctx, l.server.toUtf8().constData(), l.share.toUtf8().constData(), u.constData());
        if (rc < 0) {
            error = QString::fromUtf8(smb2_get_error(ctx));
            turnedAway = rc == -EACCES || rc == -EPERM || error.contains(QLatin1String("LOGON_FAILURE"))
                      || error.contains(QLatin1String("ACCESS_DENIED")) || error.contains(QLatin1String("ACCOUNT"));
            return;
        }
        connected = true;
    }
    ~Session()
    {
        if (!ctx) return;
        if (connected) smb2_disconnect_share(ctx);
        smb2_destroy_context(ctx);
    }
    Session(const Session &) = delete;
    Session &operator=(const Session &) = delete;
};

QString join(const QString &a, const QString &b)
{
    return a.isEmpty() ? b : a + QLatin1Char('/') + b;
}

bool skipped(const QString &name)
{
    return name.startsWith(QLatin1Char('.')) || name.startsWith(QLatin1Char('@')) || name.startsWith(QLatin1Char('#'))
        || name.startsWith(QLatin1Char('$')) || name == QLatin1String("System Volume Information");
}

QByteArray contentType(const QString &path)
{
    const QString ext = path.section(QLatin1Char('.'), -1).toLower();
    if (ext == QLatin1String("mkv")) return "video/x-matroska";
    if (ext == QLatin1String("mp4") || ext == QLatin1String("m4v")) return "video/mp4";
    if (ext == QLatin1String("webm")) return "video/webm";
    if (ext == QLatin1String("avi")) return "video/x-msvideo";
    if (ext == QLatin1String("ts") || ext == QLatin1String("m2ts") || ext == QLatin1String("mts")) return "video/mp2t";
    if (ext == QLatin1String("mov")) return "video/quicktime";
    return "application/octet-stream";
}

void answer(QTcpSocket &sock, const QByteArray &status)
{
    sock.write("HTTP/1.1 " + status + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
    sock.waitForBytesWritten(5000);
    sock.disconnectFromHost();
}

// One request from the player: the file, or the part of it asked for.
void serve(qintptr fd, std::shared_ptr<SmbShare::State> state)
{
    QTcpSocket sock;
    if (!sock.setSocketDescriptor(fd)) return;
    QByteArray head;
    while (!head.contains("\r\n\r\n")) {
        if (!sock.waitForReadyRead(10000) || head.size() > 16384) return;
        head += sock.readAll();
    }
    const QList<QByteArray> lines = head.left(head.indexOf("\r\n\r\n")).split('\n');
    const QList<QByteArray> request = lines.value(0).trimmed().split(' ');
    const QByteArray method = request.value(0);
    if (method != "GET" && method != "HEAD") { answer(sock, "405 Method Not Allowed"); return; }
    // /<key>/<id>/<path in the share>
    const QStringList parts = QUrl::fromPercentEncoding(request.value(1)).split(QLatin1Char('/'));
    SmbShare::Login login;
    {
        QMutexLocker locked(&state->lock);
        if (parts.size() < 4 || parts.at(1) != state->key || !state->logins.contains(parts.at(2))) { answer(sock, "404 Not Found"); return; }
        login = state->logins.value(parts.at(2));
    }
    const QString path = join(login.path, parts.mid(3).join(QLatin1Char('/')));
    qint64 from = 0, to = -1;
    bool ranged = false;
    for (const QByteArray &line : lines) {
        const QByteArray l = line.trimmed().toLower();
        if (!l.startsWith("range:")) continue;
        const QByteArray spec = l.mid(6).trimmed();
        if (!spec.startsWith("bytes=")) continue;
        const QList<QByteArray> ends = spec.mid(6).split(',').value(0).split('-');
        from = ends.value(0).trimmed().toLongLong();
        if (!ends.value(1).trimmed().isEmpty()) to = ends.value(1).trimmed().toLongLong();
        ranged = true;
    }

    Session s(login);
    if (!s.connected) {
        qWarning().noquote() << "Your own media: an SMB share didn't answer:" << s.error;
        answer(sock, "502 Bad Gateway");
        return;
    }
    smb2fh *fh = smb2_open(s.ctx, path.toUtf8().constData(), O_RDONLY);
    if (!fh) { answer(sock, "404 Not Found"); return; }
    smb2_stat_64 st{};
    if (smb2_fstat(s.ctx, fh, &st) < 0) { smb2_close(s.ctx, fh); answer(sock, "502 Bad Gateway"); return; }
    const qint64 size = qint64(st.smb2_size);
    if (to < 0 || to >= size) to = size - 1;
    if (ranged && (from >= size || from > to)) {
        smb2_close(s.ctx, fh);
        sock.write("HTTP/1.1 416 Range Not Satisfiable\r\nContent-Range: bytes */" + QByteArray::number(size)
                   + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
        sock.waitForBytesWritten(5000);
        return;
    }
    const qint64 length = size > 0 ? to - from + 1 : 0;
    QByteArray reply = ranged ? "HTTP/1.1 206 Partial Content\r\n" : "HTTP/1.1 200 OK\r\n";
    reply += "Content-Type: " + contentType(path) + "\r\nAccept-Ranges: bytes\r\nContent-Length: " + QByteArray::number(length) + "\r\n";
    if (ranged) reply += "Content-Range: bytes " + QByteArray::number(from) + '-' + QByteArray::number(to) + '/' + QByteArray::number(size) + "\r\n";
    sock.write(reply + "Connection: close\r\n\r\n");
    if (method == "GET" && length > 0) {
        uint64_t at = 0;
        if (from > 0 && smb2_lseek(s.ctx, fh, from, SEEK_SET, &at) < 0) { smb2_close(s.ctx, fh); return; }
        const uint32_t chunk = qMin<uint32_t>(smb2_get_max_read_size(s.ctx), 1u << 20);
        std::vector<uint8_t> buf(chunk > 0 ? chunk : 65536);
        qint64 left = length;
        while (left > 0 && sock.state() == QAbstractSocket::ConnectedState) {
            const int n = smb2_read(s.ctx, fh, buf.data(), uint32_t(qMin<qint64>(left, qint64(buf.size()))));
            if (n <= 0) break;
            sock.write(reinterpret_cast<const char *>(buf.data()), n);
            left -= n;
            while (sock.bytesToWrite() > kAhead)
                if (!sock.waitForBytesWritten(30000)) { left = -1; break; }
        }
    }
    smb2_close(s.ctx, fh);
    while (sock.bytesToWrite() > 0 && sock.waitForBytesWritten(30000)) {}
    sock.disconnectFromHost();
    if (sock.state() != QAbstractSocket::UnconnectedState) sock.waitForDisconnected(1000);
}

class Server : public QTcpServer
{
public:
    Server(std::shared_ptr<SmbShare::State> state, QObject *parent) : QTcpServer(parent), m_state(std::move(state)) {}
protected:
    void incomingConnection(qintptr fd) override
    {
        std::thread([fd, state = m_state] { serve(fd, state); }).detach();
    }
private:
    std::shared_ptr<SmbShare::State> m_state;
};
}

SmbShare::SmbShare(QObject *parent) : QObject(parent), m_state(std::make_shared<State>())
{
    // The same key and port between runs, so the addresses in the catalogue keep working.
    QSettings s;
    m_state->key = s.value(QStringLiteral("media/smbKey")).toString();
    if (m_state->key.isEmpty()) {
        m_state->key = QString::number(QRandomGenerator::system()->generate64(), 36)
                     + QString::number(QRandomGenerator::system()->generate64(), 36);
        s.setValue(QStringLiteral("media/smbKey"), m_state->key);
    }
    const quint16 port = quint16(s.value(QStringLiteral("media/smbPort")).toUInt());
    m_server = new Server(m_state, this);
    if (!(port && m_server->listen(QHostAddress::LocalHost, port)) && !m_server->listen(QHostAddress::LocalHost, 0)) {
        qWarning() << "Your own media: SMB files can't be served:" << m_server->errorString();
        return;
    }
    if (m_server->serverPort() != port) s.setValue(QStringLiteral("media/smbPort"), m_server->serverPort());
}

SmbShare::~SmbShare() = default;

SmbShare::Login SmbShare::parse(const QString &addressIn)
{
    QString a = addressIn.trimmed();
    a.replace(QLatin1Char('\\'), QLatin1Char('/'));
    if (a.startsWith(QLatin1String("smb://"), Qt::CaseInsensitive)) a = a.mid(6);
    while (a.startsWith(QLatin1Char('/'))) a.remove(0, 1);
    QStringList parts = a.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    Login l;
    if (parts.size() < 2) return l;
    l.server = parts.takeFirst();
    l.share = parts.takeFirst();
    l.path = parts.join(QLatin1Char('/'));
    return l;
}

QString SmbShare::address(const Login &l)
{
    QString out = QStringLiteral("smb://") + l.server + QLatin1Char('/') + l.share;
    if (!l.path.isEmpty()) out += QLatin1Char('/') + l.path;
    return out;
}

SmbShare::Listing SmbShare::list(const Login &login, int maxFolders)
{
    Listing out;
    Session s(login);
    if (!s.connected) {
        out.error = s.error;
        out.needsLogin = s.turnedAway;
        return out;
    }
    QStringList queue{login.path};
    int read = 0;
    while (!queue.isEmpty()) {
        const QString folder = queue.takeFirst();
        smb2dir *dir = smb2_opendir(s.ctx, folder.toUtf8().constData());
        if (!dir) {
            if (read == 0) {
                out.error = QString::fromUtf8(smb2_get_error(s.ctx));
                out.needsLogin = out.error.contains(QLatin1String("ACCESS_DENIED"));
                return out;
            }
            continue;
        }
        ++read;
        while (smb2dirent *e = smb2_readdir(s.ctx, dir)) {
            const QString name = QString::fromUtf8(e->name);
            if (name == QLatin1String(".") || name == QLatin1String("..") || skipped(name)) continue;
            const QString path = join(folder, name);
            if (e->st.smb2_type == SMB2_TYPE_DIRECTORY) queue << path;
            else if (e->st.smb2_type == SMB2_TYPE_FILE)
                out.files << (login.path.isEmpty() ? path : path.mid(login.path.size() + 1));
        }
        smb2_closedir(s.ctx, dir);
        if (read >= maxFolders) break;
    }
    return out;
}

void SmbShare::setLogin(const QString &id, const Login &login)
{
    QMutexLocker locked(&m_state->lock);
    m_state->logins.insert(id, login);
}

void SmbShare::forget(const QString &id)
{
    QMutexLocker locked(&m_state->lock);
    m_state->logins.remove(id);
}

QString SmbShare::urlFor(const QString &id, const QString &path) const
{
    if (!m_server->isListening()) return QString();
    QString encoded;
    for (const QString &part : path.split(QLatin1Char('/'), Qt::SkipEmptyParts))
        encoded += QLatin1Char('/') + QString::fromUtf8(QUrl::toPercentEncoding(part));
    return QStringLiteral("http://127.0.0.1:%1/%2/%3").arg(m_server->serverPort()).arg(m_state->key, id) + encoded;
}
