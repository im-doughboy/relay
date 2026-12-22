#include "CastRelay.h"
#include "MkvFrontInfo.h"
#include "HlsJoiner.h"

#include "TsSegmenter.h"
#ifdef RELAY_HAVE_LIBAV
#include "Remuxer.h"
#endif

#include <QElapsedTimer>
#include <QDateTime>
#include <QNetworkAccessManager>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>
#include <QtDebug>

namespace {
constexpr quint16 kFirstPort = 8790;
constexpr qint64 kSocketHighWater = 4 * 1024 * 1024;
constexpr qint64 kWaitForSegmentsMs = 25000;
// Remux: how far ahead of the receiver to make (HLS segments of ~4 s), what
// to keep from the start for a TV that asks again, and when a TV has enough.
constexpr int kRemuxSegmentsAhead = 6;
constexpr qint64 kRemuxHead = 16 * 1024 * 1024;
constexpr qint64 kRemuxBacklog = 4 * 1024 * 1024;
constexpr int kRequestsLogged = 6;                       // per stream; problems are always logged

QString newToken()
{
    QString t;
    for (int i = 0; i < 4; ++i) t += QString::number(QRandomGenerator::system()->generate(), 16).rightJustified(8, QLatin1Char('0'));
    return t;
}

QByteArray statusText(int status)
{
    switch (status) {
    case 200: return "OK";
    case 206: return "Partial Content";
    case 404: return "Not Found";
    case 416: return "Range Not Satisfiable";
    case 502: return "Bad Gateway";
    case 503: return "Service Unavailable";
    default: return "Status";
    }
}

// Lets receivers that fetch with JavaScript (Chromecast) read the answers, and
// tells DLNA TVs it's a stream they can play as it comes.
QByteArray commonHeaders(const QHash<QByteArray, QByteArray> &request, const QString &features = QString())
{
    QByteArray h = "Access-Control-Allow-Origin: *\r\n"
                   "Access-Control-Allow-Headers: *\r\n"
                   "Access-Control-Expose-Headers: Content-Length, Content-Range\r\n"
                   "Server: Relay\r\n";
    if (request.contains("getcontentfeatures.dlna.org") || !features.isEmpty())   // a TV's stream: always
        h += "transferMode.dlna.org: Streaming\r\n"
             "contentFeatures.dlna.org: "
             + (features.isEmpty() ? QByteArray("DLNA.ORG_OP=00;DLNA.ORG_CI=0;DLNA.ORG_FLAGS=01700000000000000000000000000000")
                                   : features.toLatin1()) + "\r\n";
    return h;
}

bool looksLikePlaylist(const QByteArray &type, const QUrl &url)
{
    const QByteArray t = type.toLower();
    return t.contains("mpegurl") || url.path().endsWith(QLatin1String(".m3u8"), Qt::CaseInsensitive);
}
} // namespace

CastRelay::CastRelay(QObject *parent)
    : QObject(parent), m_server(new QTcpServer(this)), m_net(new QNetworkAccessManager(this))
{
    connect(m_server, &QTcpServer::newConnection, this, &CastRelay::onConnection);
    m_waitTimer.setInterval(500);
    connect(&m_waitTimer, &QTimer::timeout, this, &CastRelay::answerWaiting);
}

CastRelay::~CastRelay() { clear(); }

bool CastRelay::ensureListening()
{
    if (m_server->isListening()) return true;
    // A fixed port when free, so a firewall rule keeps working.
    for (quint16 p = kFirstPort; p < kFirstPort + 10; ++p)
        if (m_server->listen(m_listenAddress, p)) break;
    if (!m_server->isListening() && !m_server->listen(m_listenAddress, 0)) {
        qWarning().noquote() << "Cast: couldn't start the stream relay:" << m_server->errorString();
        return false;
    }
    qInfo().noquote() << "Cast: stream relay on port" << m_server->serverPort();
    return true;
}

quint16 CastRelay::port() const { return m_server->serverPort(); }

void CastRelay::setListenAddress(const QHostAddress &address) { m_listenAddress = address; }

QString CastRelay::add(const Source &source)
{
    if (!ensureListening()) return QString();
    const QString token = newToken();
    Entry e;
    e.source = source;
    // A movie keeps more segments: the receiver may pause, and Relay waits for it.
    if (source.remux) e.segmenter = std::make_shared<TsSegmenter>(4.0, 40);
    else if (source.asHls || source.shareLive) e.segmenter = std::make_shared<TsSegmenter>();
    m_entries.insert(token, e);
    if (source.remux) {
        startRemux(token);
        return source.asHls ? QStringLiteral("/h/%1/live.m3u8").arg(token) : QStringLiteral("/s/%1/stream.ts").arg(token);
    }
    if (source.asHls) {
        startFeed(token);
        return QStringLiteral("/h/%1/live.m3u8").arg(token);
    }
    // Started now: by the time the TV asks, there's a key frame to start it on.
    if (source.shareLive) startFeed(token);
    // Some TVs (Samsung) go by how the address ends.
    const QString type = source.contentType;
    const QString ext = type.contains(QLatin1String("mp4")) ? QStringLiteral(".mp4")
                      : type.contains(QLatin1String("mkv")) || type.contains(QLatin1String("matroska")) ? QStringLiteral(".mkv")
                      : type.contains(QLatin1String("msvideo")) || type.contains(QLatin1String("avi")) ? QStringLiteral(".avi")
                      : type.contains(QLatin1String("mpegurl")) ? QStringLiteral(".m3u8")
                      : QStringLiteral(".ts");
    return QStringLiteral("/s/%1/stream%2").arg(token, ext);
}

void CastRelay::remove(const QString &path)
{
    const QStringList parts = path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (parts.size() < 2) return;
    auto it = m_entries.find(parts[1]);
    if (it == m_entries.end()) return;
    closeListeners(*it);
    if (QNetworkReply *f = it->feed) { it->feed = nullptr; f->abort(); }   // stopped, not dropped
    const QList<QPointer<QTcpSocket>> piped = it->piped;
    m_entries.erase(it);
    for (const QPointer<QTcpSocket> &s : piped)
        if (s) s->abort();   // and the provider's connection goes with it
}

void CastRelay::closeListeners(Entry &e)
{
    for (const QPointer<QTcpSocket> &l : std::as_const(e.listeners))
        if (l) l->disconnectFromHost();
    e.listeners.clear();
}

void CastRelay::clear()
{
    for (auto it = m_entries.begin(); it != m_entries.end(); ++it) {
        closeListeners(*it);
        if (QNetworkReply *f = it->feed) { it->feed = nullptr; f->abort(); }
    }
    m_entries.clear();
    m_waiting.clear();
    m_waitTimer.stop();
}

QHostAddress CastRelay::localAddressFacing(const QHostAddress &peer)
{
    if (peer.isLoopback()) return QHostAddress(QHostAddress::LocalHost);
    QHostAddress fallback;
    for (const QNetworkInterface &nif : QNetworkInterface::allInterfaces()) {
        if (!(nif.flags() & QNetworkInterface::IsUp) || (nif.flags() & QNetworkInterface::IsLoopBack)) continue;
        for (const QNetworkAddressEntry &a : nif.addressEntries()) {
            if (a.ip().protocol() != QAbstractSocket::IPv4Protocol) continue;
            if (fallback.isNull()) fallback = a.ip();
            if (a.prefixLength() > 0 && peer.isInSubnet(a.ip(), a.prefixLength())) return a.ip();
        }
    }
    return fallback.isNull() ? QHostAddress(QHostAddress::LocalHost) : fallback;
}

QString CastRelay::urlFor(const QString &path, const QHostAddress &peer) const
{
    return QStringLiteral("http://%1:%2%3").arg(localAddressFacing(peer).toString()).arg(m_server->serverPort()).arg(path);
}

QByteArray CastRelay::rewritePlaylist(const QByteArray &playlist, const QUrl &base,
                                      const std::function<QString(const QString &)> &register_)
{
    QByteArray out;
    for (const QByteArray &rawLine : playlist.split('\n')) {
        QByteArray line = rawLine;
        if (line.endsWith('\r')) line.chop(1);
        const QByteArray trimmed = line.trimmed();
        if (trimmed.isEmpty()) { out += '\n'; continue; }
        if (trimmed.startsWith('#')) {
            // Keys, init sections and alternate renditions: URI="…".
            const int at = trimmed.indexOf("URI=\"");
            if (at >= 0) {
                const int end = trimmed.indexOf('"', at + 5);
                if (end > at) {
                    const QString target = base.resolved(QUrl(QString::fromUtf8(trimmed.mid(at + 5, end - at - 5)))).toString();
                    line = trimmed.left(at + 5) + register_(target).toUtf8() + trimmed.mid(end);
                }
            }
            out += line + '\n';
            continue;
        }
        out += register_(base.resolved(QUrl(QString::fromUtf8(trimmed))).toString()).toUtf8() + '\n';
    }
    return out;
}

// ---- requests --------------------------------------------------------------------------------

void CastRelay::onConnection()
{
    while (QTcpSocket *socket = m_server->nextPendingConnection()) {
        auto head = std::make_shared<QByteArray>();
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QTcpSocket::readyRead, this, [this, socket, head] {
            if (socket->property("handled").toBool()) { socket->readAll(); return; }
            head->append(socket->readAll());
            const int end = head->indexOf("\r\n\r\n");
            if (end < 0) {
                if (head->size() > 32 * 1024) socket->abort();
                return;
            }
            socket->setProperty("handled", true);
            onRequest(socket, head->left(end));
        });
    }
}

void CastRelay::reply(QTcpSocket *socket, int status, const QByteArray &type, const QByteArray &body, const QByteArray &method,
                      const QString &features)
{
    if (!socket) return;
    QByteArray h = "HTTP/1.1 " + QByteArray::number(status) + ' ' + statusText(status) + "\r\n";
    h += commonHeaders({}, features);
    if (!type.isEmpty()) h += "Content-Type: " + type + "\r\n";
    h += "Content-Length: " + QByteArray::number(body.size()) + "\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n";
    socket->write(h);
    if (method != "HEAD") socket->write(body);
    socket->disconnectFromHost();
}

void CastRelay::onRequest(QTcpSocket *socket, const QByteArray &head)
{
    const QList<QByteArray> lines = head.split('\n');
    const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
    const QByteArray method = first.value(0);
    const QString path = QString::fromUtf8(first.value(1));
    QHash<QByteArray, QByteArray> headers;
    for (int i = 1; i < lines.size(); ++i) {
        const int colon = lines[i].indexOf(':');
        if (colon > 0) headers.insert(lines[i].left(colon).trimmed().toLower(), lines[i].mid(colon + 1).trimmed());
    }
    const QStringList parts = path.split(QLatin1Char('?')).first().split(QLatin1Char('/'), Qt::SkipEmptyParts);
    const bool known = parts.size() >= 3 && m_entries.contains(parts[1]);
    // What the receiver asks for (says why a TV gives up), without the token:
    // the first few requests of each stream, and anything unexpected.
    int *logged = known ? &m_entries[parts[1]].logged : nullptr;
    if (!logged || (*logged)++ < kRequestsLogged)
        qInfo().noquote() << QStringLiteral("Cast: %1 %2 asks %3 /%4/%5%6%7").arg(socket->peerAddress().toString(),
                                 QString::fromLatin1(headers.value("user-agent").left(40)), QString::fromLatin1(method),
                                 parts.value(0), parts.value(2),
                                 headers.contains("range") ? QStringLiteral(" range ") + QString::fromLatin1(headers.value("range")) : QString(),
                                 headers.contains("getcontentfeatures.dlna.org") ? QStringLiteral(" +dlna features") : QString());
    if (method == "OPTIONS") { reply(socket, 200, QByteArray(), QByteArray()); return; }
    if (method != "GET" && method != "HEAD") { reply(socket, 404, "text/plain", "no"); return; }

    if (!known) {
        qWarning().noquote() << "Cast: asked for a stream that isn't being cast:" << parts.value(0) << parts.value(2);
        reply(socket, 404, "text/plain", "not found", method);
        return;
    }
    const QString token = parts[1];
    Entry &e = m_entries[token];

    if (parts[0] == QLatin1String("h")) {                       // HLS made here
        if (parts[2] == QLatin1String("live.m3u8")) {
            const QByteArray list = e.segmenter->playlist(QString(), 2);
            if (!list.isEmpty()) {
                const QByteArray type = e.source.forceType && !e.source.contentType.isEmpty() ? e.source.contentType.toUtf8()
                                                                                           : QByteArray("application/vnd.apple.mpegurl");
                reply(socket, 200, type, list, method, e.source.dlnaFeatures);
                return;
            }
            m_waiting.append({socket, token, QDateTime::currentMSecsSinceEpoch()});
            m_waitTimer.start();
            return;
        }
        const int sequence = parts[2].section(QLatin1Char('.'), 0, 0).toInt();
        if (e.source.remux && sequence > e.lastAsked) { e.lastAsked = sequence; updateHold(e); }
        const QByteArray seg = e.segmenter->segment(sequence);
        if (seg.isEmpty()) {
            qWarning().noquote() << "Cast: the receiver asked for segment" << parts[2] << "which is gone (it fell behind)";
            reply(socket, 404, "text/plain", "gone", method);
        }
        else reply(socket, 200, "video/mp2t", seg, method);
        return;
    }
    if (parts[0] == QLatin1String("s")) {                       // the stream itself
        if (e.source.remux) serveRemux(socket, token, method, headers);
        else if (e.source.joinHls) serveJoined(socket, e.source, method, headers);
        else if (e.source.shareLive) serveShared(socket, token, method, headers);
        else pipe(socket, token, e.source.url, method, headers);
        return;
    }
    if (parts[0] == QLatin1String("u")) {                       // a part of an HLS playlist
        const int index = parts[2].section(QLatin1Char('.'), 0, 0).toInt();
        if (index < 0 || index >= e.parts.size()) { reply(socket, 404, "text/plain", "not found", method); return; }
        pipe(socket, token, e.parts[index], method, headers);
        return;
    }
    reply(socket, 404, "text/plain", "not found", method);
}

void CastRelay::pipe(QTcpSocket *socket, const QString &token, const QString &url, const QByteArray &method,
                     const QHash<QByteArray, QByteArray> &headers, int hops, int retries, QString origin, qint64 continueAt,
                     bool mkvCheck)
{
    if (origin.isEmpty()) origin = url;
    const Source source = m_entries.value(token).source;
    // An MKV movie: its layout is checked once (MkvFrontInfo). The first
    // request from the start is checked on its own first 64 KB, held back
    // until then; requests meanwhile wait for the result.
    auto entry = m_entries.find(token);
    bool checkHere = mkvCheck;   // carried through redirects and retries
    if (continueAt < 0 && entry != m_entries.end() && hops == 0 && retries == 0 && !source.shareLive && !source.joinHls && !source.remux
        && (QUrl(url).path().endsWith(QLatin1String(".mkv"), Qt::CaseInsensitive) || source.contentType.contains(QLatin1String("matroska")))) {
        if (entry->mkv == Entry::Mkv::Unchecked && m_mkvKnown.contains(source.url)) {
            const MkvKnown known = m_mkvKnown.value(source.url);
            entry->mkv = known.result;
            entry->mkvAt = known.at;
            entry->mkvPatch = known.patch;
        }
        const QByteArray range = headers.value("range").trimmed();
        const bool fromStart = range.isEmpty() || range == "bytes=0-";
        if (entry->mkv == Entry::Mkv::Unchecked && fromStart && method == "GET") {
            entry->mkv = Entry::Mkv::Checking;
            checkHere = true;
        } else if (entry->mkv == Entry::Mkv::Unchecked || entry->mkv == Entry::Mkv::Checking) {
            QPointer<QTcpSocket> waiting(socket);
            entry->mkvWaiting << [this, waiting, token, url, method, headers] {
                if (waiting) pipe(waiting, token, url, method, headers, 0, 0, QString());
            };
            if (entry->mkv == Entry::Mkv::Unchecked) { entry->mkv = Entry::Mkv::Checking; checkMkv(token); }
            return;
        }
    }
    struct MkvState { bool checking = false, asked = false, ended = false, handedOver = false; QByteArray held; qint64 at = -1; QByteArray patch; };
    auto mkv = std::make_shared<MkvState>();
    mkv->checking = checkHere;
    if (!checkHere && entry != m_entries.end() && entry->mkv == Entry::Mkv::Patched) { mkv->at = entry->mkvAt; mkv->patch = entry->mkvPatch; }
    auto offset = std::make_shared<qint64>(qMax<qint64>(0, continueAt));   // where in the file the next byte sent is
    QNetworkRequest req{QUrl(url)};
    if (!source.userAgent.isEmpty()) req.setRawHeader("User-Agent", source.userAgent.toUtf8());
    if (!source.referrer.isEmpty()) req.setRawHeader("Referer", source.referrer.toUtf8());
    if (continueAt >= 0) req.setRawHeader("Range", "bytes=" + QByteArray::number(continueAt) + '-');
    else if (headers.contains("range")) req.setRawHeader("Range", headers.value("range"));
    // Redirects are followed here, each as a request of its own: Qt doesn't
    // keep the read limit below on the request after a redirect, and Relay
    // then read the whole movie ahead of the player (25 MB a second on the
    // TV, until its memory ran out and it restarted).
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    const qint64 closedBefore = m_fileClosed.value(origin, 0);
    QNetworkReply *up = method == "HEAD" ? m_net->head(req) : m_net->get(req);
    if (auto e = m_entries.find(token); e != m_entries.end()) {
        e->piped.removeIf([socket](const QPointer<QTcpSocket> &s) { return !s || s == socket; });
        e->piped.append(QPointer<QTcpSocket>(socket));
    }
    // When it ends, however it ends: a provider may count it open a moment longer.
    connect(up, &QNetworkReply::finished, this, [this, origin] {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        m_fileClosed.removeIf([now](const auto &it) { return now - it.value() > 3000; });   // only the last moments matter
        m_fileClosed.insert(origin, now);
    });
    up->setReadBufferSize(source.paceLength > 0 ? 256 * 1024 : 2 * 1024 * 1024);
    QPointer<QTcpSocket> sock(socket);

    auto state = std::make_shared<int>(0);   // 0 waiting for headers, 1 streaming, 2 collecting a playlist, 3 asking again
    // A provider that doesn't answer at all (seen 47 minutes into a movie,
    // on the TV player's 45th request): ask again from the first address
    // before the player gives up (the TV's waits 40 s).
    auto noAnswer = std::make_shared<bool>(false);
    auto *answerTimer = new QTimer(up);
    answerTimer->setSingleShot(true);
    connect(answerTimer, &QTimer::timeout, up, [up, state, noAnswer] {
        if (*state != 0 || !up->isRunning()) return;
        *noAnswer = true;
        up->abort();
    });
    answerTimer->start(m_answerTimeoutMs);
    auto playlistBody = std::make_shared<QByteArray>();
    // Everything sent to the player goes through here (with the MKV patch).
    auto send = [sock, offset, mkv](QByteArray chunk) {
        if (mkv->at >= 0) MkvFrontInfo::apply(chunk, *offset, mkv->at, mkv->patch);
        *offset += chunk.size();
        sock->write(chunk);
    };
    // Paced (Source::paceLength): ten seconds' worth at once, then 1.25 times
    // the video's own speed.
    struct Pace { double perSec = 0, burst = 0; qint64 sent = 0; QElapsedTimer clock; QTimer *again = nullptr; };
    auto pace = std::make_shared<Pace>();
    auto pump = [this, up, sock, state, send, mkv, token, origin, headers, pace] {
        if (!sock || *state != 1) return;
        if (mkv->checking) {   // this answer's start decides the MKV check
            if (mkv->held.size() < 64 * 1024) mkv->held += up->read(64 * 1024 - mkv->held.size());
            if (mkv->held.size() < 64 * 1024 && up->isRunning()) return;   // more to come
            const auto it = m_entries.find(token);
            if (it == m_entries.end()) { if (mkv->ended) up->deleteLater(); return; }   // the stream was let go
            if (it->mkv == Entry::Mkv::Checking) {   // mkvResolved brings this back
                if (!mkv->asked) {
                    mkv->asked = true;
                    // Reading Info needs the provider to ourselves: this answer
                    // stops here and goes on from after the held bytes.
                    QPointer<QNetworkReply> upGuard(up);
                    mkvDecide(token, mkv->held, [upGuard, mkv] {
                        if (mkv->ended || !upGuard) return;
                        mkv->handedOver = true;
                        upGuard->abort();
                    });
                }
                return;
            }
            mkv->checking = false;
            if (it->mkv == Entry::Mkv::Patched) { mkv->at = it->mkvAt; mkv->patch = it->mkvPatch; }
            const qint64 heldEnd = mkv->held.size();
            send(std::exchange(mkv->held, QByteArray()));
            if (mkv->handedOver) {   // the rest from a request of its own (no headers again)
                pipe(sock, token, origin, "GET", headers, 0, 0, QString(), heldEnd);
                return;
            }
            if (mkv->ended) {   // the whole answer came during the check
                send(up->readAll());
                sock->disconnectFromHost();
                up->deleteLater();
                return;
            }
        }
        while (up->bytesAvailable() > 0 && sock->bytesToWrite() < kSocketHighWater) {
            qint64 most = 256 * 1024;
            if (pace->perSec > 0) {
                const double allowed = pace->burst + pace->perSec * pace->clock.elapsed() / 1000.0 - pace->sent;
                most = qMin<qint64>(most, qint64(allowed));
                if (most < 16 * 1024) { pace->again->start(); return; }
            }
            const QByteArray chunk = up->read(most);
            pace->sent += chunk.size();
            send(chunk);
        }
    };
    if (source.paceLength > 0) {
        pace->again = new QTimer(up);
        pace->again->setSingleShot(true);
        pace->again->setInterval(100);
        connect(pace->again, &QTimer::timeout, up, [pump] { pump(); });
    }
    if (checkHere)   // the socket, not `up`: up may be let go during the check
        connect(this, &CastRelay::mkvResolved, socket, [token, pump](const QString &t) { if (t == token) pump(); });
    connect(up, &QNetworkReply::metaDataChanged, this, [=] {
        if (!sock || *state != 0) return;
        const int status = up->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status >= 300 && status < 400) return;               // following a redirect
        // "Too many connections" right after this file's last one closed: the
        // provider hasn't let go of it yet. Asked once more before the player hears.
        if ((status == 403 || status == 429 || status == 458 || status == 509) && retries == 0 && hops <= 1
            && QDateTime::currentMSecsSinceEpoch() - closedBefore < 3000) {
            *state = 3;   // left for the second request
            up->abort();
            qInfo().noquote() << "Cast: the provider answered" << status << "just after closing; asking again";
            QTimer::singleShot(1500, socket, [=, this] {
                pipe(socket, token, origin, method, headers, 0, retries + 1, origin, continueAt, checkHere);
            });
            return;
        }
        if (source.paceLength > 0 && !pace->clock.isValid()) {
            const QByteArray range = up->rawHeader("Content-Range");
            const double total = range.contains('/') ? range.mid(range.indexOf('/') + 1).toDouble() : up->rawHeader("Content-Length").toDouble();
            const double own = total > 0 ? total / source.paceLength : 1e6;
            pace->perSec = own * 1.25;
            pace->burst = qBound(2e6, own * 10, 16e6);
            pace->clock.start();
        }
        if (continueAt >= 0) {   // the rest of an answer already under way
            if (status != 206) { up->abort(); sock->disconnectFromHost(); return; }
            *state = 1;
            return;
        }
        QByteArray type = up->header(QNetworkRequest::ContentTypeHeader).toByteArray();
        if (looksLikePlaylist(type, up->url())) { *state = 2; return; }
        if (type.isEmpty() || type.startsWith("application/octet-stream")) {
            const QString p = QUrl(url).path().toLower();
            type = !source.contentType.isEmpty() ? source.contentType.toUtf8()
                 : p.endsWith(QLatin1String(".mp4")) ? QByteArray("video/mp4")
                 : p.endsWith(QLatin1String(".mkv")) ? QByteArray("video/x-matroska")
                 : QByteArray("video/mp2t");
        }
        QByteArray h = "HTTP/1.1 " + QByteArray::number(status == 206 ? 206 : status >= 400 ? status : 200) + ' '
                     + statusText(status == 206 ? 206 : 200) + "\r\n";
        if (source.forceType && !source.contentType.isEmpty()) type = source.contentType.toUtf8();
        h += commonHeaders(headers, source.dlnaFeatures);
        h += "Content-Type: " + type + "\r\n";
        for (const QByteArray name : {QByteArray("Content-Length"), QByteArray("Content-Range"), QByteArray("Accept-Ranges")})
            if (up->hasRawHeader(name)) h += name + ": " + up->rawHeader(name) + "\r\n";
        h += "Connection: close\r\n\r\n";
        sock->write(h);
        *state = 1;
        // Where this answer starts in the file: "Content-Range: bytes 1000-1999/5000".
        if (status == 206) *offset = up->rawHeader("Content-Range").mid(6).split('-').value(0).trimmed().toLongLong();
        qInfo().noquote() << QStringLiteral("Cast: answered %1 with %2, %3%4").arg(QString::fromLatin1(method))
                                 .arg(status == 206 ? 206 : status >= 400 ? status : 200).arg(QString::fromLatin1(type),
                                      up->hasRawHeader("Content-Length") ? QStringLiteral(", ") + QString::fromLatin1(up->rawHeader("Content-Length")) + QStringLiteral(" bytes") : QStringLiteral(", live"));
        if (method == "HEAD") { up->abort(); sock->disconnectFromHost(); }
    });
    connect(up, &QNetworkReply::readyRead, this, [=] {
        if (*state == 2) playlistBody->append(up->readAll());
        else pump();
    });
    if (socket) connect(socket, &QTcpSocket::bytesWritten, up, [pump] { pump(); });
    connect(socket, &QTcpSocket::disconnected, up, [up] { if (up->isRunning()) up->abort(); });
    connect(up, &QNetworkReply::finished, this, [=] {
        if (mkv->handedOver) { up->deleteLater(); return; }   // let go for the Info read; the rest comes separately
        if (mkv->checking && *state == 1 && sock) {   // finished during the MKV check: pump ends it
            mkv->ended = true;
            pump();
            return;
        }
        up->deleteLater();
        if (!sock || *state == 3) return;
        if (*state == 2) {
            playlistBody->append(up->readAll());
            auto it = m_entries.find(token);
            if (it == m_entries.end()) { reply(sock, 404, "text/plain", "gone"); return; }
            const QByteArray list = rewritePlaylist(*playlistBody, up->url(), [this, token](const QString &target) {
                Entry &e = m_entries[token];
                int index = e.parts.indexOf(target);
                if (index < 0) { e.parts.append(target); index = int(e.parts.size()) - 1; }
                const QString ext = QUrl(target).path().endsWith(QLatin1String(".m3u8")) ? QStringLiteral(".m3u8") : QStringLiteral(".ts");
                return QStringLiteral("/u/%1/%2%3").arg(token).arg(index).arg(ext);
            });
            reply(sock, 200, "application/vnd.apple.mpegurl", list, method);
            return;
        }
        if (*state == 0) {   // never got going
            if (*noAnswer) {
                if (retries < 2) {
                    qWarning().noquote() << "Cast: the provider didn't answer in" << m_answerTimeoutMs / 1000 << "s; asking again";
                    pipe(sock, token, origin, method, headers, 0, retries + 1, origin, continueAt, checkHere);
                    return;
                }
                qWarning().noquote() << "Cast: the provider didn't answer";
                emit noAnswerFrom(token);
                reply(sock, 502, "text/plain", "provider error");
                return;
            }
            const int status = up->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QUrl to = up->url().resolved(up->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl());
            if (status >= 300 && status < 400 && to.isValid() && !to.isRelative()) {
                // Never from https to http (as Qt's NoLessSafeRedirectPolicy), at most 5 hops.
                const bool lessSafe = up->url().scheme() == QLatin1String("https") && to.scheme() != QLatin1String("https");
                if (hops < 5 && !lessSafe && (to.scheme() == QLatin1String("http") || to.scheme() == QLatin1String("https"))) {
                    pipe(sock, token, to.toString(), method, headers, hops + 1, retries, origin, continueAt, checkHere);
                    return;
                }
                qWarning().noquote() << "Cast: not following the provider's redirect"
                                     << (lessSafe ? "from https to http" : hops >= 5 ? "(too many)" : "(not a web address)");
                reply(sock, 502, "text/plain", "provider error");
                return;
            }
            qWarning().noquote() << "Cast: the provider answered" << (status ? QString::number(status) : up->errorString());
            if (!status) emit noAnswerFrom(token);
            reply(sock, 502, "text/plain", "provider error");
            return;
        }
        if (method == "HEAD") return;   // answered and closed already
        // Whatever's left, then close once it has gone out.
        send(up->readAll());
        sock->disconnectFromHost();
    });
}

// ---- MKV with its Info at the end (see MkvFrontInfo) -------------------------------------------

// A small piece of the file: done(bytes), empty when it can't be had.
void CastRelay::mkvFetch(const Source &source, qint64 from, qint64 length, const std::function<void(QByteArray)> &done)
{
    {
        QNetworkRequest req{QUrl(source.url)};
        if (!source.userAgent.isEmpty()) req.setRawHeader("User-Agent", source.userAgent.toUtf8());
        if (!source.referrer.isEmpty()) req.setRawHeader("Referer", source.referrer.toUtf8());
        req.setRawHeader("Range", "bytes=" + QByteArray::number(from) + '-' + QByteArray::number(from + length - 1));
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        req.setTransferTimeout(6000);   // a provider that says nothing: no fix, the movie as it is
        QNetworkReply *r = m_net->get(req);
        auto got = std::make_shared<QByteArray>();
        auto ended = std::make_shared<bool>(false);
        auto end = [r, got, ended, done, from, length] {
            if (*ended) return;
            *ended = true;
            const int status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            QByteArray data = *got;
            if (status != 206 && !(status == 200 && from == 0)) data.clear();   // not the part asked for
            if (r->isRunning()) r->abort();
            r->deleteLater();
            done(data.left(int(length)));
        };
        connect(r, &QNetworkReply::readyRead, this, [r, got, length, end] {
            *got += r->readAll();
            if (got->size() >= length) end();
        });
        connect(r, &QNetworkReply::finished, this, [r, got, end] { *got += r->readAll(); end(); });
    }
}

// The check on its own, for a first request that doesn't start at the start.
void CastRelay::checkMkv(const QString &token)
{
    mkvFetch(m_entries.value(token).source, 0, 64 * 1024, [this, token](const QByteArray &head) { mkvDecide(token, head); });
}

// From the file's first bytes: nothing to do, or read the Info element and patch.
void CastRelay::mkvDecide(const QString &token, const QByteArray &head, const std::function<void()> &beforeRead)
{
    if (!m_entries.contains(token)) return;
    const MkvFrontInfo::Plan plan = MkvFrontInfo::plan(head);
    if (!plan.needed) { mkvChecked(token, Entry::Mkv::AsIs); return; }
    if (beforeRead) beforeRead();
    mkvFetch(m_entries.value(token).source, plan.infoAt, 4096, [this, token, plan](const QByteArray &atInfo) {
        if (!m_entries.contains(token)) return;
        const QByteArray patch = MkvFrontInfo::patch(plan, atInfo);
        if (patch.isEmpty()) mkvChecked(token, Entry::Mkv::AsIs);
        else mkvChecked(token, Entry::Mkv::Patched, plan.voidAt, patch);
    });
}

void CastRelay::mkvChecked(const QString &token, Entry::Mkv result, qint64 at, const QByteArray &patch)
{
    auto it = m_entries.find(token);
    if (it == m_entries.end()) return;
    it->mkv = result;
    it->mkvAt = at;
    it->mkvPatch = patch;
    if (m_mkvKnown.size() > 200) m_mkvKnown.clear();
    m_mkvKnown.insert(it->source.url, {result, at, patch});
    if (result == Entry::Mkv::Patched)
        qInfo().noquote() << "Cast: this MKV keeps its length and timing at the end; the player gets them at the front";
    const QList<std::function<void()>> waiting = std::move(it->mkvWaiting);
    it->mkvWaiting.clear();
    for (const auto &go : waiting) go();
    emit mkvResolved(token);
}

// ---- live HLS -> one MPEG-TS stream (TVs that don't play HLS) ------------------------------------

void CastRelay::serveJoined(QTcpSocket *socket, const Source &source, const QByteArray &method,
                            const QHash<QByteArray, QByteArray> &headers)
{
    // A live stream: no length, no ranges.
    QByteArray h = "HTTP/1.1 200 OK\r\n";
    h += commonHeaders(headers, source.dlnaFeatures);
    h += "Content-Type: " + (source.contentType.isEmpty() ? QByteArray("video/mp2t") : source.contentType.toUtf8()) + "\r\n";
    h += "Cache-Control: no-cache\r\nConnection: close\r\n\r\n";
    socket->write(h);
    if (method == "HEAD") { socket->disconnectFromHost(); return; }
    qInfo().noquote() << "Cast: passing the channel's HLS on as one MPEG-TS stream";
    auto *joiner = new HlsJoiner(m_net, QUrl(source.url), source.userAgent, source.referrer, socket, this);
    joiner->start();
}

// ---- live MPEG-TS, one provider connection for all the TV's requests ------------------------------

void CastRelay::serveShared(QTcpSocket *socket, const QString &token, const QByteArray &method,
                            const QHash<QByteArray, QByteArray> &headers)
{
    // TVs often ask two or three times (a look, then the real thing, sometimes
    // overlapping): one connection to the provider for all of them, since many
    // providers allow just one, and it carries on if the provider drops it.
    Entry &e = m_entries[token];
    QByteArray h = "HTTP/1.1 200 OK\r\n";
    h += commonHeaders(headers, e.source.dlnaFeatures);
    h += "Content-Type: " + (e.source.contentType.isEmpty() ? QByteArray("video/mp2t") : e.source.contentType.toUtf8()) + "\r\n";
    h += "Cache-Control: no-cache\r\nConnection: close\r\n\r\n";
    socket->write(h);
    if (method == "HEAD") { socket->disconnectFromHost(); return; }
    // It had given up: try again for this request, but not at once and not every second (a TV asks
    // again and again while a provider keeps refusing, and each try is a new connection with a handshake).
    if (!e.feed && e.feedFailures > 5 && QDateTime::currentMSecsSinceEpoch() - e.gaveUpAt > 20000) {
        e.feedFailures = 0;
        startFeed(token);
    }
    // From the newest key frame, then live.
    socket->write(e.segmenter->joinData());
    e.listeners.append(QPointer<QTcpSocket>(socket));
}

// ---- live MPEG-TS -> HLS -----------------------------------------------------------------------

void CastRelay::startFeed(const QString &token)
{
    auto it = m_entries.find(token);
    if (it == m_entries.end()) return;
    QNetworkRequest req{QUrl(it->source.url)};
    if (!it->source.userAgent.isEmpty()) req.setRawHeader("User-Agent", it->source.userAgent.toUtf8());
    if (!it->source.referrer.isEmpty()) req.setRawHeader("Referer", it->source.referrer.toUtf8());
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply *feed = m_net->get(req);
    it->feed = feed;
    std::shared_ptr<TsSegmenter> seg = it->segmenter;
    const qint64 began = QDateTime::currentMSecsSinceEpoch();
    connect(feed, &QNetworkReply::metaDataChanged, this, [this, feed, token] {
        const int status = feed->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status >= 300 && status < 400) return;
        auto e = m_entries.find(token);
        if (e == m_entries.end() || e->feed != feed) return;
        if (status >= 400) {
            qWarning().noquote() << "Cast: the provider answered" << status << "for the channel";
            emit providerRefused(token, status);
        } else {
            emit providerRefused(token, 0);
        }
        // Not MPEG-TS after all, but an HLS playlist: a TV gets it joined into one stream.
        if (e->source.shareLive && looksLikePlaylist(feed->header(QNetworkRequest::ContentTypeHeader).toByteArray(), feed->url())) {
            qInfo().noquote() << "Cast: the channel is HLS; passing it on as one MPEG-TS stream";
            e->source.shareLive = false;
            e->source.joinHls = true;
            e->source.url = feed->url().toString();
            e->feed = nullptr;
            closeListeners(*e);
            feed->abort();
        }
    });
    connect(feed, &QNetworkReply::readyRead, this, [this, feed, seg, token] {
        const QByteArray data = feed->readAll();
        if (feed->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() >= 400) return;   // an error page, not video
        seg->feed(data);
        auto e = m_entries.find(token);
        if (e == m_entries.end()) return;
        for (int i = int(e->listeners.size()) - 1; i >= 0; --i) {
            QTcpSocket *l = e->listeners.at(i);
            if (!l || l->state() != QAbstractSocket::ConnectedState) { e->listeners.removeAt(i); continue; }
            if (l->bytesToWrite() > m_listenerHighWater) {
                qWarning().noquote() << "Cast: the TV stopped reading; letting that request go";
                l->abort();
                e->listeners.removeAt(i);
                emit listenerDropped(token);
                continue;
            }
            l->write(data);
        }
        if (!m_waiting.isEmpty()) answerWaiting();
    });
    connect(feed, &QNetworkReply::finished, this, [this, feed, seg, token, began] {
        feed->deleteLater();
        auto e = m_entries.find(token);
        if (e == m_entries.end() || e->feed != feed) return;   // stopped
        e->feed = nullptr;
        // Live streams shouldn't end: connect again, a few times. The next
        // piece starts on a key frame and the playlist marks the break.
        const bool failed = feed->error() != QNetworkReply::NoError;
        const qint64 lasted = (QDateTime::currentMSecsSinceEpoch() - began) / 1000;
        seg->discontinuity();
        if (lasted >= 30) e->feedFailures = 0;   // it had been flowing: a fresh set of tries
        // Some answers never change by asking again (a proxy wanting a sign-in, a wrong login, a channel
        // that isn't there): give up at once instead of reconnecting every second.
        const int status = feed->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool final = status == 401 || status == 404 || status == 407 || status == 410;
        if (final || ++e->feedFailures > 5) {
            qWarning().noquote() << (final ? QStringLiteral("Cast: the provider answered %1 for the channel; not asking again for a while").arg(status)
                                           : QStringLiteral("Cast: the provider keeps closing the channel; giving up"));
            e->feedFailures = 6;
            e->gaveUpAt = QDateTime::currentMSecsSinceEpoch();
            closeListeners(*e);
            return;
        }
        qWarning().noquote() << QStringLiteral("Cast: the provider %1 after %2 s; connecting again")
                                    .arg(failed ? QStringLiteral("closed the channel (%1)").arg(feed->errorString()) : QStringLiteral("ended the channel"))
                                    .arg(lasted);
        emit feedDropped(token);
        QTimer::singleShot(500 * e->feedFailures, this, [this, token] { startFeed(token); });
    });
}

// ---- a movie with a chosen sound track (Remuxer) -----------------------------------------------

bool CastRelay::canRemux()
{
#ifdef RELAY_HAVE_LIBAV
    return true;
#else
    return false;
#endif
}

void CastRelay::startRemux(const QString &token)
{
#ifdef RELAY_HAVE_LIBAV
    auto it = m_entries.find(token);
    if (it == m_entries.end()) return;
    Remuxer::Options o;
    o.url = it->source.url;
    o.userAgent = it->source.userAgent;
    o.referrer = it->source.referrer;
    o.start = it->source.remuxStart;
    o.audio = it->source.remuxAudio;
    auto remuxer = std::make_shared<Remuxer>(o);
    it->remuxer = remuxer;
    qInfo().noquote() << QStringLiteral("Cast: sending the movie with sound track %1 only, from %2 s")
                             .arg(o.audio + 1).arg(qRound(o.start));
    Remuxer *r = remuxer.get();
    connect(r, &Remuxer::data, this, [this, token, r](const QByteArray &ts) { onRemuxData(token, ts); r->taken(); });
    connect(remuxer.get(), &Remuxer::ended, this, [this, token](const QString &error) {
        auto e = m_entries.find(token);
        if (e == m_entries.end()) return;
        e->remuxEnded = true;
        e->segmenter->finish();
        if (error.isEmpty()) qInfo().noquote() << "Cast: the whole movie has been sent";
        else qWarning().noquote() << "Cast: repackaging the movie stopped:" << error;
        // The TV gets the rest of what's queued, then the end of the stream.
        for (const QPointer<QTcpSocket> &l : std::as_const(e->listeners))
            if (l) l->disconnectFromHost();
        e->listeners.clear();
        if (!m_waiting.isEmpty()) answerWaiting();
    });
    remuxer->start();
#else
    Q_UNUSED(token);
#endif
}

void CastRelay::onRemuxData(const QString &token, const QByteArray &ts)
{
    auto e = m_entries.find(token);
    if (e == m_entries.end()) return;
    e->segmenter->feed(ts);
    if (e->produced < kRemuxHead) e->head += ts;
    e->produced += ts.size();
    for (int i = int(e->listeners.size()) - 1; i >= 0; --i) {
        QTcpSocket *l = e->listeners.at(i);
        if (!l || l->state() != QAbstractSocket::ConnectedState) { e->listeners.removeAt(i); continue; }
        l->write(ts);
    }
    updateHold(*e);
    if (!m_waiting.isEmpty()) answerWaiting();
}

// Make only as far ahead as the receiver needs: a few segments past the one
// it last asked for, or until the TV's connection has a backlog.
void CastRelay::updateHold(Entry &e)
{
#ifdef RELAY_HAVE_LIBAV
    if (!e.remuxer) return;
    bool hold = false;
    if (e.source.asHls) {
        const auto &segs = e.segmenter->segments();
        const int newest = segs.isEmpty() ? -1 : segs.last().sequence;
        hold = newest - qMax(0, e.lastAsked) >= kRemuxSegmentsAhead;
    } else if (e.listeners.isEmpty()) {
        hold = e.produced >= kRemuxHead;   // waiting for the TV to ask
    } else {
        for (const QPointer<QTcpSocket> &l : std::as_const(e.listeners))
            if (l && l->bytesToWrite() > kRemuxBacklog) hold = true;
    }
    if (hold != e.remuxer->holding()) e.remuxer->hold(hold);
#else
    Q_UNUSED(e);
#endif
}

void CastRelay::serveRemux(QTcpSocket *socket, const QString &token, const QByteArray &method,
                           const QHash<QByteArray, QByteArray> &headers)
{
    Entry &e = m_entries[token];
    // Made as it goes: no length and no ranges, like a live channel.
    QByteArray h = "HTTP/1.1 200 OK\r\n";
    h += commonHeaders(headers, e.source.dlnaFeatures);
    h += "Content-Type: " + (e.source.contentType.isEmpty() ? QByteArray("video/mp2t") : e.source.contentType.toUtf8()) + "\r\n";
    h += "Cache-Control: no-cache\r\nConnection: close\r\n\r\n";
    socket->write(h);
    if (method == "HEAD") { socket->disconnectFromHost(); return; }
    // From the start while it's still all here (TVs often ask twice), else
    // from the newest key frame.
    socket->write(e.produced <= e.head.size() ? e.head : e.segmenter->joinData());
    if (e.remuxEnded) { socket->disconnectFromHost(); return; }
    e.listeners.append(QPointer<QTcpSocket>(socket));
    connect(socket, &QTcpSocket::bytesWritten, this, [this, token] {
        auto it = m_entries.find(token);
        if (it != m_entries.end()) updateHold(*it);
    });
    updateHold(e);
}

void CastRelay::answerWaiting()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (int i = m_waiting.size() - 1; i >= 0; --i) {
        Waiting &w = m_waiting[i];
        if (!w.socket) { m_waiting.removeAt(i); continue; }
        const auto it = m_entries.constFind(w.token);
        const QByteArray list = it != m_entries.constEnd() ? it->segmenter->playlist(QString(), 2) : QByteArray();
        if (!list.isEmpty()) {
            const Source &src = it->source;
            reply(w.socket, 200, src.forceType && !src.contentType.isEmpty() ? src.contentType.toUtf8() : QByteArray("application/vnd.apple.mpegurl"),
                  list, "GET", src.dlnaFeatures);
        }
        else if (it == m_entries.constEnd() || now - w.since > kWaitForSegmentsMs) {
            qWarning().noquote() << "Cast: no video from the provider yet; told the receiver to wait";
            reply(w.socket, 503, "text/plain", "not ready");
        }
        else continue;
        m_waiting.removeAt(i);
    }
    if (m_waiting.isEmpty()) m_waitTimer.stop();
}
