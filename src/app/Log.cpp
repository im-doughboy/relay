#include "Log.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QHostAddress>
#include <QMutex>
#include <QPair>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSysInfo>
#include <QUrl>
#include <QUrlQuery>
#include <QtConcurrentRun>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstdio>

namespace {

QMutex g_mutex;
QFile *g_file = nullptr;
QString g_path;

// ---- what's hidden ----
QMutex g_hiddenMutex;
QHash<QString, QString> g_hosts;      // host (lower case) -> "server1" / "device1"
QHash<QString, QString> g_words;      // anything else, lower case -> what's written instead
QRegularExpression g_hidden;          // all of them, the longest first
bool g_hiddenStale = true;
int g_servers = 0, g_devices = 0, g_playlists = 0;

// Services Relay itself uses: their names say nothing about anyone.
bool publicHost(const QString &host)
{
    static const QStringList own{QStringLiteral("localhost"), QStringLiteral("github.com"), QStringLiteral("githubusercontent.com"),
                                 QStringLiteral("themoviedb.org"), QStringLiteral("tmdb.org"), QStringLiteral("trakt.tv"),
                                 QStringLiteral("youtube.com"), QStringLiteral("youtu.be"), QStringLiteral("ytimg.com")};
    if (host.startsWith(QLatin1String("127.")) || host == QLatin1String("::1") || host == QLatin1String("0.0.0.0")) return true;
    for (const QString &o : own)
        if (host == o || host.endsWith(QLatin1Char('.') + o)) return true;
    return false;
}

bool isLabel(const QString &s)
{
    static const QRegularExpression label(QStringLiteral("^(server|device)\\d+$"));
    return label.match(s).hasMatch();
}

// "server1" for a host; the same one every time. Call with g_hiddenMutex held.
QString hostLabel(const QString &hostIn)
{
    const QString host = hostIn.toLower();
    if (host.isEmpty() || isLabel(host) || publicHost(host)) return hostIn;
    const auto known = g_hosts.constFind(host);
    if (known != g_hosts.constEnd()) return *known;
    const QHostAddress ip(host);
    const bool isIp = ip.protocol() != QAbstractSocket::UnknownNetworkLayerProtocol;
    const bool lan = (isIp && (ip.isPrivateUse() || ip.isLinkLocal())) || host.endsWith(QLatin1String(".local"));
    // Subdomains go under the name of the domain they belong to.
    QString base;
    if (!isIp && !lan) {
        const QStringList parts = host.split(QLatin1Char('.'));
        static const QStringList second{QStringLiteral("co"), QStringLiteral("com"), QStringLiteral("org"), QStringLiteral("net"),
                                        QStringLiteral("ac"), QStringLiteral("gov")};
        if (parts.size() >= 2) {
            const int take = parts.size() >= 3 && second.contains(parts[parts.size() - 2]) ? 3 : 2;
            base = parts.mid(parts.size() - take).join(QLatin1Char('.'));
        }
    }
    QString label = base.isEmpty() ? QString() : g_hosts.value(base);
    if (label.isEmpty()) label = lan ? QStringLiteral("device%1").arg(++g_devices) : QStringLiteral("server%1").arg(++g_servers);
    g_hosts.insert(host, label);
    if (!base.isEmpty()) g_hosts.insert(base, label);
    g_hiddenStale = true;
    return label;
}

void hideWord(const QString &word, const QString &instead)
{
    static const QStringList common{QStringLiteral("root"), QStringLiteral("user"), QStringLiteral("admin"), QStringLiteral("relay"),
                                    QStringLiteral("home"), QStringLiteral("owner"), QStringLiteral("guest"), QStringLiteral("public"),
                                    QStringLiteral("test"), QStringLiteral("demo"), QStringLiteral("live"), QStringLiteral("movie"),
                                    QStringLiteral("movies"), QStringLiteral("series"), QStringLiteral("developer"), QStringLiteral("playlist"),
                                    QStringLiteral("true"), QStringLiteral("false"), QStringLiteral("none"), QStringLiteral("info"),
                                    QStringLiteral("xtream"), QStringLiteral("iptv"), QStringLiteral("cast"), QStringLiteral("guide")};
    const QString w = word.trimmed().toLower();
    bool number = false;
    w.toLongLong(&number);
    if (w.size() < (number ? 6 : 4) || common.contains(w) || isLabel(w)) return;   // elsewhere in a line it may just be a word
    if (g_words.contains(w)) return;
    g_words.insert(w, instead);
    g_hiddenStale = true;
}

// The account's name and this device's.
void hideAccount()
{
    hideWord(QFileInfo(QDir::homePath()).fileName(), QStringLiteral("~"));
    for (const char *v : {"USERNAME", "USER", "LOGNAME"}) hideWord(qEnvironmentVariable(v), QStringLiteral("~"));
    hideWord(QSysInfo::machineHostName(), QStringLiteral("this-device"));
}

QString maskAddress(const QString &address)
{
    const int at = address.indexOf(QLatin1String("://"));
    const QString scheme = address.left(at);
    QString rest = address.mid(at + 3);
    int end = 0;
    while (end < rest.size() && !QStringLiteral("/?#").contains(rest[end])) ++end;
    QString authority = rest.left(end), tail = rest.mid(end);
    const int user = authority.lastIndexOf(QLatin1Char('@'));
    if (user >= 0) authority = authority.mid(user + 1);
    QString host = authority, port;
    if (authority.startsWith(QLatin1Char('['))) {
        const int close = authority.indexOf(QLatin1Char(']'));
        host = authority.mid(1, close - 1);
        port = authority.mid(close + 1);
    } else if (const int colon = authority.lastIndexOf(QLatin1Char(':')); colon >= 0) {
        host = authority.left(colon);
        port = authority.mid(colon);
    }
    const QString out = scheme + QStringLiteral("://") + hostLabel(host) + port;
    const int q = tail.indexOf(QLatin1Char('?'));
    const QString query = q >= 0 ? tail.mid(q + 1) : QString();
    QString path = (q >= 0 ? tail.left(q) : tail).section(QLatin1Char('#'), 0, 0);
    if (path.size() > 1 && !(publicHost(host.toLower()) && !host.startsWith(QLatin1String("127.")))) {
        // A stream's path holds the login or a token: only its kind stays.
        static const QRegularExpression page(QStringLiteral("/([a-z_]+\\.php)$")), ext(QStringLiteral("(\\.[A-Za-z0-9]{2,5})$"));
        const auto p = page.match(path);
        path = p.hasMatch() ? QLatin1Char('/') + p.captured(1) : QStringLiteral("/…") + ext.match(path).captured(1);
    }
    QString tailOut = path;
    if (!query.isEmpty()) {
        static const QRegularExpression action(QStringLiteral("^[a-z_]{1,40}$"));
        const QString a = QUrlQuery(query).queryItemValue(QStringLiteral("action"));
        tailOut += action.match(a).hasMatch() ? QStringLiteral("?action=") + a + QStringLiteral("&…") : QStringLiteral("?…");
    }
    return out + tailOut;
}

// Every match of `re` in `s` replaced with what `with` makes of it.
template <typename F>
void replaceEach(QString &s, const QRegularExpression &re, F with)
{
    QString out;
    qsizetype last = 0;
    auto it = re.globalMatch(s);
    while (it.hasNext()) {
        const auto m = it.next();
        out += QStringView(s).mid(last, m.capturedStart() - last);
        out += with(m);
        last = m.capturedEnd();
    }
    if (last == 0) return;
    out += QStringView(s).mid(last);
    s = out;
}

void rebuildHidden()
{
    g_hiddenStale = false;
    QStringList all = g_hosts.keys() + g_words.keys();
    all.removeDuplicates();
    std::sort(all.begin(), all.end(), [](const QString &a, const QString &b) { return a.size() > b.size(); });
    for (QString &a : all) a = QRegularExpression::escape(a);
    g_hidden = all.isEmpty() ? QRegularExpression()
                             : QRegularExpression(QStringLiteral("(?<![\\w-])(?:[\\w-]+\\.)*?(%1)(?![\\w-])").arg(all.join(QLatin1Char('|'))),
                                                  QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
}

// Relay is ending (exit(), --version say): what redact() uses may be gone, so
// nothing more is written.
std::atomic<bool> g_ending{false};
void ending() { g_ending = true; }

void handler(QtMsgType type, const QMessageLogContext &, const QString &msg)
{
    if (g_ending) return;
    // Providers often list channel logos that no longer exist; one line per
    // missing logo would bury everything useful.
    if (msg.contains(QLatin1String("Error transferring")) && msg.contains(QLatin1String("QQuickImage"))) return;

    const char *level = "debug";
    switch (type) {
    case QtInfoMsg: level = "info"; break;
    case QtWarningMsg: level = "WARN"; break;
    case QtCriticalMsg: level = "ERROR"; break;
    case QtFatalMsg: level = "FATAL"; break;
    default: break;
    }
    // Every line, not only the addresses Relay logs itself: Qt's own messages
    // (a picture that didn't load, say) can carry a provider's address too.
    const QByteArray line = QStringLiteral("%1 %2 %3\n")
                                .arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss.zzz")),
                                     QString::fromLatin1(level), Log::redact(msg))
                                .toUtf8();
    QMutexLocker lock(&g_mutex);
    if (g_file) {
        g_file->write(line);
        g_file->flush();
    }
    std::fputs(line.constData(), stderr);
}

} // namespace

namespace Log {

void install(const QString &dataDir)
{
    // Everything redact() keeps is made now, so that ending() (registered
    // after) runs before any of it is cleaned up at exit.
    redact(QStringLiteral("x http://a.example/b.php?action=c&u=1 d@e.example user=f 10.1.2.3 00:11:22:33:44:55 C:/Users/g /home/h Bearer i"));
    resetHidden();
    std::atexit(ending);
    {
        QMutexLocker lock(&g_hiddenMutex);
        hideAccount();
    }
    g_path = dataDir + QStringLiteral("/relay.log");
    const QString previous = dataDir + QStringLiteral("/relay.previous.log");
    QFile::remove(previous);
    QFile::rename(g_path, previous);

    g_file = new QFile(g_path);
    if (!g_file->open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        delete g_file;
        g_file = nullptr;
    }
    qInstallMessageHandler(handler);
}

QString filePath() { return g_path; }

void hideServer(const QString &host)
{
    QMutexLocker lock(&g_hiddenMutex);
    hostLabel(host.trimmed());
}

void hidePlaylist(const QString &name)
{
    QMutexLocker lock(&g_hiddenMutex);
    const QString n = name.trimmed().toLower();
    if (n.isEmpty() || g_words.contains(n)) return;
    const QString label = QStringLiteral("playlist %1").arg(++g_playlists);
    // Even a short one: it's the owner's word for a provider. ("Playlist" itself says nothing.)
    if (n.size() >= 2 && n != QLatin1String("playlist")) {
        g_words.insert(n, label);
        g_hiddenStale = true;
    }
}

void hideSecret(const QString &value)
{
    QMutexLocker lock(&g_hiddenMutex);
    hideWord(value, QStringLiteral("***"));
    const QString encoded = QString::fromLatin1(QUrl::toPercentEncoding(value));
    if (encoded != value) hideWord(encoded, QStringLiteral("***"));
}

void hideAddress(const QString &address)
{
    if (address.trimmed().isEmpty()) return;
    const QUrl url = QUrl::fromUserInput(address.trimmed());
    if (url.isLocalFile()) return;
    hideServer(url.host());
    hideSecret(url.userName());
    hideSecret(url.password());
    const QUrlQuery q(url);
    for (const char *k : {"username", "password", "token", "mac"}) hideSecret(q.queryItemValue(QLatin1String(k), QUrl::FullyDecoded));
}

void resetHidden()
{
    QMutexLocker lock(&g_hiddenMutex);
    g_hosts.clear();
    g_words.clear();
    g_hiddenStale = true;
    g_servers = g_devices = g_playlists = 0;
}

void maskPrevious()
{
    if (g_path.isEmpty()) return;
    const QString path = QFileInfo(g_path).path() + QStringLiteral("/relay.previous.log");
    (void)QtConcurrent::run([path] {
        QFile in(path);
        if (!in.open(QIODevice::ReadOnly)) return;
        QSaveFile out(path);
        if (!out.open(QIODevice::WriteOnly)) return;
        while (!in.atEnd()) out.write(redact(QString::fromUtf8(in.readLine())).toUtf8());
        in.close();
        out.commit();
    });
}

QString redact(const QString &line)
{
    QString s = line;

    static const QRegularExpression email(QStringLiteral("[A-Za-z0-9._%+-]+@[A-Za-z0-9-]+(\\.[A-Za-z0-9-]+)+"));
    static const QRegularExpression address(
        QStringLiteral("\\b(?:https?|rtsps?|rtmps?|rtp|udp|mmsh?|wss?|ftp|smb|portal)://[^\\s\"'<>()\\[\\]{}]*(?:\\[[0-9a-fA-F:]+\\][^\\s\"'<>()\\[\\]{}]*)?"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression path(QStringLiteral("/(live|movie|series|timeshift)/([^/\\s]+)/([^/\\s]+)/"));
    static const QRegularExpression secret(
        QStringLiteral("(\\b(?:password|passwd|pwd|pass|token|access_token|refresh_token|api_key|apikey|client_secret|secret|auth|sig|signature|play_token)\"?\\s*[=:]\\s*\"?)([^&\\s\"',;)}]+)"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression name(QStringLiteral("(\\b(?:username|user|login|mac)\"?\\s*=\\s*\"?)([^&\\s\"',;)}]+)"),
                                         QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression bearer(QStringLiteral("\\bBearer\\s+[^\\s\"']+"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression mac(QStringLiteral("\\b(?:[0-9A-Fa-f]{2}[:-]){5}[0-9A-Fa-f]{2}\\b"));
    static const QRegularExpression ip(QStringLiteral("(?<![\\w.])(?:\\d{1,3}\\.){3}\\d{1,3}(?![\\w]|\\.\\d)"));
    static const QRegularExpression folder(QStringLiteral("([A-Za-z]:[\\\\/]+Users[\\\\/]+|/Users/|/home/)([^\\\\/\\s\"']+)"),
                                           QRegularExpression::CaseInsensitiveOption);

    QMutexLocker lock(&g_hiddenMutex);
    if (s.contains(QLatin1String("://"))) replaceEach(s, address, [](const QRegularExpressionMatch &m) {
        // A full stop or comma after it belongs to the sentence.
        QString a = m.captured(), after;
        while (!a.isEmpty() && QStringLiteral(".,;:!").contains(a.back())) { after.prepend(a.back()); a.chop(1); }
        return maskAddress(a) + after;
    });
    if (s.contains(QLatin1Char('@')))
        replaceEach(s, email, [](const QRegularExpressionMatch &) { return QStringLiteral("~email"); });
    if (s.contains(QLatin1Char('/'))) s.replace(path, QStringLiteral("/\\1/~/***/"));
    if (s.contains(QLatin1Char('=')) || s.contains(QLatin1Char(':'))) {
        s.replace(secret, QStringLiteral("\\1***"));
        s.replace(name, QStringLiteral("\\1~"));
        s.replace(mac, QStringLiteral("~mac"));
    }
    s.replace(bearer, QStringLiteral("Bearer ***"));
    // The account's folder (as a whole: its name may hold spaces), then any other's.
    static const QString home = QDir::homePath();
    if (home.size() > 3 && home != QLatin1String("/root")) {
        s.replace(home, QStringLiteral("~"), Qt::CaseInsensitive);
        s.replace(QDir::toNativeSeparators(home), QStringLiteral("~"), Qt::CaseInsensitive);
    }
    s.replace(folder, QStringLiteral("\\1~"));
    if (g_hiddenStale) rebuildHidden();
    if (!g_hidden.pattern().isEmpty())
        replaceEach(s, g_hidden, [](const QRegularExpressionMatch &m) {
            const QString w = m.captured(1).toLower();
            return g_words.contains(w) ? g_words.value(w) : g_hosts.value(w);
        });
    replaceEach(s, ip, [](const QRegularExpressionMatch &m) {
        return QHostAddress(m.captured()).isNull() ? m.captured() : hostLabel(m.captured());
    });
    return s;
}

} // namespace Log
