#include "app/AppSettings.h"
#include "app/Backup.h"
#include "app/BackupLock.h"
#include "app/LaunchLink.h"
#include "app/Translations.h"
#include "vod/TopLists.h"
#include "vod/SeriesCalendar.h"
#include "vod/FreeFilms.h"
#include "app/SecretStore.h"
#include "app/Log.h"
#include "app/UserLibrary.h"
#include "app/Parental.h"
#include "app/ProfilePictures.h"
#include "app/ProfileSettings.h"
#include "player/MpvItem.h"
#include "vod/AgeRatings.h"
#include "vod/ThemeBlocks.h"
#include <mpv/client.h>
#include "app/Profiles.h"
#include "app/WatchHistory.h"
#include "app/Ai.h"
#include "vod/ForYou.h"
#include "media/OwnMedia.h"
#include "media/SmbShare.h"
#include "sources/ProtectedStream.h"
#include "app/OtherPlaylists.h"
#include "app/Session.h"
#include "models/ChannelModel.h"
#include "player/Failover.h"
#include "player/ChannelHealth.h"
#include "vod/Previews.h"
#include "vod/SceneFinder.h"
#include "player/PlayerController.h"
#include "sources/ChannelMatch.h"
#include "sources/ChannelNames.h"
#include "epg/EpgMatcher.h"
#include "sources/ChannelLogos.h"
#include "sources/M3uParser.h"
#include "sources/SavedPlaylist.h"
#include "sources/XtreamParser.h"
#include "sources/PortalClient.h"
#include "sources/ProviderTest.h"
#include "sources/Catchup.h"
#include "vod/Tmdb.h"
#include "app/Trakt.h"
#include "app/Updater.h"
#include "app/RemoteInput.h"
#include "vod/Trailers.h"
#include "app/Gamepads.h"
#include "app/PhoneRemote.h"
#include "app/TvPower.h"
#include "app/Report.h"
#include "app/Subscriptions.h"
#include "app/Servers.h"
#include "sources/PlaylistService.h"
#ifdef RELAY_HAVE_SDL
# ifndef SDL_MAIN_HANDLED
#  define SDL_MAIN_HANDLED
# endif
# include <SDL.h>
#endif
#include "cast/CastDevices.h"
#include "cast/CastRelay.h"
#include "cast/MkvFrontInfo.h"
#include "cast/HlsJoiner.h"
#include "cast/CastService.h"
#ifdef RELAY_HAVE_LIBAV
#include "cast/Remuxer.h"
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}
#endif
#include "app/Languages.h"
#include "cast/TsSegmenter.h"
#include "vod/VodParser.h"
#include "epg/EpgService.h"
#include "app/SetupTour.h"
#include "vod/VodParser.h"
#include "sources/Catchup.h"
#include "sources/CatchupService.h"
#include "record/HlsPlaylist.h"
#include "record/Recorder.h"
#include "record/ScheduleService.h"
#include "app/Notices.h"
#include "app/SignInNotices.h"
#include "vod/NewEpisodes.h"

#include <QNetworkAccessManager>
#include <QTcpServer>
#include <QTcpSocket>
#include "vod/VodService.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QNetworkReply>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <clocale>
#include <cstring>
#include <QElapsedTimer>
#include <QtTest>
#include <QProcess>
#include <QRandomGenerator>
#include <QStandardPaths>

#include <memory>
#include <thread>

// Tiny HTTP server for recording tests: /live.ts streams 64 KB chunks every
// 50 ms and never ends; /hls.m3u8 is a live playlist whose segments are
// /seg<N>.ts with 1000 bytes each.
class StreamServer : public QTcpServer
{
public:
    int hlsSequence = 10;
    int requests = 0;
    StreamServer() { listen(QHostAddress::LocalHost); }
    QString base() const { return QStringLiteral("http://127.0.0.1:%1").arg(serverPort()); }
protected:
    void incomingConnection(qintptr fd) override
    {
        auto *sock = new QTcpSocket(this);
        sock->setSocketDescriptor(fd);
        connect(sock, &QTcpSocket::readyRead, sock, [this, sock] {
            const QByteArray req = sock->readAll();
            const QByteArray path = req.split(' ').value(1);
            ++requests;
            if (path == "/live.ts") {
                sock->write("HTTP/1.1 200 OK\r\nContent-Type: video/mp2t\r\n\r\n");
                auto *t = new QTimer(sock);
                connect(t, &QTimer::timeout, sock, [sock] { sock->write(QByteArray(65536, 'G')); });
                t->start(50);
                return;
            }
            QByteArray body;
            if (path == "/hls.m3u8") {
                body = "#EXTM3U\n#EXT-X-TARGETDURATION:1\n#EXT-X-MEDIA-SEQUENCE:" + QByteArray::number(hlsSequence) + "\n";
                for (int i = 0; i < 5; ++i)
                    body += "#EXTINF:1.0,\nseg" + QByteArray::number(hlsSequence + i) + ".ts\n";
                ++hlsSequence;
            } else if (path.startsWith("/seg")) {
                body = QByteArray(1000, 'S');
            } else {
                sock->write("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                sock->disconnectFromHost();
                return;
            }
            sock->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(body.size())
                        + "\r\nConnection: close\r\n\r\n" + body);
            sock->disconnectFromHost();
        });
    }
};


// Stand-in for GitHub's API: the latest release, and its installer behind a
// redirect to another host (localhost instead of 127.0.0.1), the way GitHub
// sends downloads elsewhere.
class GithubServer : public QTcpServer
{
public:
    QByteArray file = QByteArray(300000, 'R');
    QByteArray digest;            // "sha256:..." in the release, if set
    QByteArray requireToken;      // the API answers 404 without it
    bool rejectToken = false;     // any token is turned away (401)
    QList<QByteArray> requests;   // "path|authorization"
    GithubServer() { listen(QHostAddress::Any); }
    QString base() const { return QStringLiteral("http://127.0.0.1:%1").arg(serverPort()); }
protected:
    void incomingConnection(qintptr fd) override
    {
        auto *sock = new QTcpSocket(this);
        sock->setSocketDescriptor(fd);
        connect(sock, &QTcpSocket::readyRead, sock, [this, sock] {
            const QByteArray req = sock->readAll();
            const QByteArray path = req.split(' ').value(1);
            QByteArray auth;
            for (const QByteArray &line : req.split('\n'))
                if (line.toLower().startsWith("authorization:")) auth = line.mid(14).trimmed();
            requests << path + '|' + auth;
            const QByteArray port = QByteArray::number(serverPort());
            auto send = [sock](const QByteArray &status, const QByteArray &body, const QByteArray &extra = {}) {
                sock->write("HTTP/1.1 " + status + "\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n" + extra
                            + "Connection: close\r\n\r\n" + body);
                sock->disconnectFromHost();
            };
            if (rejectToken && !auth.isEmpty()) { send("401 Unauthorized", "{}"); return; }
            if (path == "/repos/me/relay/releases/latest") {
                if (!requireToken.isEmpty() && auth != "Bearer " + requireToken) { send("404 Not Found", "{}"); return; }
                QJsonObject asset{{"name", "Relay-0.9.0-setup.exe"}, {"size", file.size()},
                                  {"url", QString::fromLatin1("http://127.0.0.1:" + port + "/repos/me/relay/releases/assets/7")}};
                if (!digest.isEmpty()) asset.insert("digest", QString::fromLatin1(digest));
                QJsonObject zip{{"name", "Relay-0.9.0-windows.zip"}, {"size", 5}, {"url", "http://x/zip"}};
                const QJsonObject rel{{"tag_name", "v0.9.0"}, {"html_url", "https://github.com/me/relay/releases/tag/v0.9.0"},
                                      {"body", "Better things"}, {"draft", false}, {"prerelease", false},
                                      {"assets", QJsonArray{zip, asset}}};
                send("200 OK", QJsonDocument(rel).toJson());
            } else if (path.startsWith("/repos/me/relay/releases?")) {
                // Beta: the recent releases, a pre-release among them (and a draft).
                auto one = [](const char *tag, bool pre, bool draft) {
                    return QJsonObject{{"tag_name", tag}, {"html_url", "https://github.com/me/relay/releases/tag/x"},
                                       {"body", pre ? "Early things" : "Better things"}, {"draft", draft}, {"prerelease", pre},
                                       {"assets", QJsonArray{}}};
                };
                send("200 OK", QJsonDocument(QJsonArray{one("v1.0.0-beta.2", true, false), one("v1.0.0-beta.10", true, false),
                                                         one("v1.1.0", false, true), one("v0.9.0", false, false)}).toJson());
            } else if (path == "/repos/me/relay/releases/assets/7") {
                send("302 Found", "", "Location: http://localhost:" + port + "/download/setup.exe\r\n");
            } else if (path == "/download/setup.exe") {
                send("200 OK", file);
            } else {
                send("404 Not Found", "");
            }
        });
    }
};

// JSON written with ' for " (moc trips over raw string literals).
static QByteArray js(const char *text)
{
    QByteArray b(text);
    b.replace('\'', '"');
    return b;
}

// Stand-in for Trakt: device sign-in, token refresh and sign-out, keeping
// each request's path and JSON body. /users/settings turns the first call
// away (401), so Relay has to refresh its sign-in once.
// Stands in for Claude, ChatGPT, Gemini and Ollama: keeps each request's
// path, headers and body; "bad-key" is turned away.
class AiServer : public QTcpServer
{
public:
    struct Request { QByteArray path; QByteArray head; QByteArray body; };
    QList<Request> requests;
    QByteArray answer = "{\"titles\":[\"Harbor Lights\"]}";
    AiServer() { listen(QHostAddress::LocalHost); }
    QString base() const { return QStringLiteral("http://127.0.0.1:%1").arg(serverPort()); }
protected:
    void incomingConnection(qintptr fd) override
    {
        auto *sock = new QTcpSocket(this);
        sock->setSocketDescriptor(fd);
        connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
        auto buffer = std::make_shared<QByteArray>();
        connect(sock, &QTcpSocket::readyRead, sock, [this, sock, buffer] {
            buffer->append(sock->readAll());
            const qsizetype end = buffer->indexOf("\r\n\r\n");
            if (end < 0) return;
            qsizetype length = 0;
            for (const QByteArray &line : buffer->left(end).split('\n'))
                if (line.toLower().startsWith("content-length:")) length = line.mid(15).trimmed().toLongLong();
            if (buffer->size() < end + 4 + length) return;
            const QByteArray head = buffer->left(end), body = buffer->mid(end + 4, length);
            const QByteArray path = head.split(' ').value(1);
            requests << Request{path, head.toLower(), body};
            buffer->clear();
            QByteArray status = "200 OK", reply = "{}";
            const QJsonValue a(QString::fromUtf8(answer));
            auto wrap = [](const QJsonObject &o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); };
            if (head.toLower().contains("bad-key")) { status = "401 Unauthorized"; reply = js("{'error':{'message':'invalid x-api-key'}}"); }
            else if (path.startsWith("/v1/models")) reply = js("{'data':[{'id':'claude-opus-5-5'},{'id':'gpt-5'},{'id':'gpt-image-1'},{'id':'o4-mini'},{'id':'dall-e-3'}]}");
            else if (path.startsWith("/v1beta/models?")) reply = js("{'models':[{'name':'models/gemini-3-pro','supportedGenerationMethods':['generateContent']},"
                                                                    "{'name':'models/text-embedding','supportedGenerationMethods':['embedContent']}]}");
            else if (path == "/api/tags") reply = js("{'models':[{'name':'llama4'}]}");
            else if (path == "/v1/messages") reply = wrap({{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", a}}}}, {"stop_reason", "end_turn"}});
            else if (path == "/v1/chat/completions") reply = wrap({{"choices", QJsonArray{QJsonObject{{"message", QJsonObject{{"content", a}}}}}}});
            else if (path.endsWith(":generateContent")) reply = wrap({{"candidates", QJsonArray{QJsonObject{{"content", QJsonObject{{"parts", QJsonArray{QJsonObject{{"text", a}}}}}}}}}});
            else if (path == "/api/chat") reply = wrap({{"message", QJsonObject{{"content", QString("```json\n" + QString::fromUtf8(answer) + "\n```")}}}});
            sock->write("HTTP/1.1 " + status + "\r\nContent-Type: application/json\r\nContent-Length: "
                        + QByteArray::number(reply.size()) + "\r\nConnection: close\r\n\r\n" + reply);
            sock->disconnectFromHost();
        });
    }
};

// Stands in for plex.tv and a Plex server, a Jellyfin server or an Emby
// server: keeps each request (path, headers in lower case, body).
class MediaServer : public QTcpServer
{
public:
    struct Request { QByteArray path, head, body; };
    QList<Request> requests;
    QByteArray resources;
    int pinPolls = 0;
    bool quietBayWatched = true;   // Plex: Quiet Bay watched there
    explicit MediaServer(const char *kind) : m_kind(kind) { listen(QHostAddress::LocalHost); }
    QString base() const { return QStringLiteral("http://127.0.0.1:%1").arg(serverPort()); }
    const Request *last(const QByteArray &prefix) const
    {
        for (qsizetype i = requests.size() - 1; i >= 0; --i) if (requests[i].path.startsWith(prefix)) return &requests[i];
        return nullptr;
    }
    bool asked(const QByteArray &prefix) const { return last(prefix) != nullptr; }
    QByteArray head(const QByteArray &prefix) const { const Request *r = last(prefix); return r ? r->head : QByteArray(); }
    QByteArray pathOf(const QByteArray &prefix) const { const Request *r = last(prefix); return r ? r->path : QByteArray(); }
    QByteArray bodyOf(const QByteArray &prefix) const { const Request *r = last(prefix); return r ? r->body : QByteArray(); }
protected:
    QByteArray answer(const QByteArray &path, const QByteArray &head, const QByteArray &body, QByteArray *status)
    {
        auto media = [](const char *rk) {
            return QString::fromUtf8(js("'Media':[{'Part':[{'key':'/library/parts/%1/file.mkv'}]}]")).arg(rk).toUtf8();
        };
        if (m_kind == "webdav") {
            // Name "me", password "pw".
            if (!head.contains("authorization: basic " + QByteArray("me:pw").toBase64().toLower())) { *status = "401 Unauthorized"; return ""; }
            *status = "207 Multi-Status";
            auto list = [&](const QList<QPair<QByteArray, bool>> &entries) {
                QByteArray out = "<?xml version=\"1.0\"?><D:multistatus xmlns:D=\"DAV:\">";
                for (const auto &e : QList<QPair<QByteArray, bool>>{{path, true}} + entries)
                    out += "<D:response><D:href>" + e.first + "</D:href><D:propstat><D:prop><D:resourcetype>"
                         + (e.second ? "<D:collection/>" : "") + "</D:resourcetype></D:prop></D:propstat></D:response>";
                return out + "</D:multistatus>";
            };
            if (head.contains("depth: 0")) return list({});
            if (path == "/dav/") return list({{"/dav/Movies/", true}, {"/dav/Shows/", true}, {"/dav/.hidden/", true}});
            if (path == "/dav/Movies/") return list({{"/dav/Movies/Harbor.Lights.2020.1080p.WEB-DL.mkv", false}, {"/dav/Movies/notes.txt", false},
                                                     {"/dav/Movies/Quiet%20Bay%20(2021)/", true}});
            if (path == "/dav/Movies/Quiet%20Bay%20(2021)/") return list({{"/dav/Movies/Quiet%20Bay%20(2021)/qb-1080p.mkv", false},
                                                                         {"/dav/Movies/Quiet%20Bay%20(2021)/qb-sample.mkv", false}});
            if (path == "/dav/Shows/") return list({{"/dav/Shows/Night%20Shift/", true}});
            if (path == "/dav/Shows/Night%20Shift/") return list({{"/dav/Shows/Night%20Shift/Season%201/", true}});
            if (path == "/dav/Shows/Night%20Shift/Season%201/")
                return list({{"/dav/Shows/Night%20Shift/Season%201/Night.Shift.S01E02.Second.mkv", false},
                             {"/dav/Shows/Night%20Shift/Season%201/03%20-%20Third.mp4", false}});
            *status = "404 Not Found";
            return "";
        }
        if (m_kind == "opensubtitles") {
            if (path.startsWith("/file.srt")) return "1\r\n00:00:01,500 --> 00:00:03,000\r\n<i>Hello</i> there\r\n\r\n";
            if (!head.contains("api-key: k1") || !head.contains("user-agent: relay v")) { *status = "401 Unauthorized"; return "{}"; }
            if (path.startsWith("/subtitles?"))
                return js("{'data':[{'attributes':{'language':'en','release':'Show.S01E02.WEB','hearing_impaired':false,"
                          "'files':[{'file_id':42,'file_name':'a.srt'}]}}]}");
            if (path == "/download" && body.contains("\"file_id\":42"))
                return QByteArray("{\"link\":\"") + base().toUtf8() + "/file.srt\"}";
            *status = "404 Not Found";
            return "{}";
        }
        if (m_kind == "dlna") {
            if (path == "/desc.xml")
                return "<?xml version=\"1.0\"?><root xmlns=\"urn:schemas-upnp-org:device-1-0\"><device><friendlyName>Shelf</friendlyName>"
                       "<UDN>uuid:shelf-1</UDN><serviceList><service><serviceType>urn:schemas-upnp-org:service:ConnectionManager:1</serviceType>"
                       "<controlURL>/cm</controlURL></service><service><serviceType>urn:schemas-upnp-org:service:ContentDirectory:1</serviceType>"
                       "<controlURL>/cd</controlURL></service></serviceList></device></root>";
            if (path != "/cd") return "";
            const QByteArray object = body.mid(body.indexOf("<ObjectID>") + 10).split('<').first();
            QByteArray didl;
            if (object == "0")
                didl = "<container id=\"v\"><dc:title>Video</dc:title></container><container id=\"m\"><dc:title>Music</dc:title></container>";
            else if (object == "v")
                didl = "<item id=\"i1\"><dc:title>Long Road (2017)</dc:title><upnp:class>object.item.videoItem.movie</upnp:class>"
                       "<res duration=\"1:30:00.000\" protocolInfo=\"http-get:*:video/x-matroska:*\">" + base().toUtf8() + "/v/1.mkv</res></item>"
                       "<item id=\"i2\"><dc:title>Pilot</dc:title><upnp:class>object.item.videoItem</upnp:class><upnp:seriesTitle>Night Shift</upnp:seriesTitle>"
                       "<upnp:episodeSeason>1</upnp:episodeSeason><upnp:episodeNumber>1</upnp:episodeNumber>"
                       "<res protocolInfo=\"http-get:*:video/mp4:*\">" + base().toUtf8() + "/v/2.mp4</res></item>"
                       "<item id=\"i3\"><dc:title>Song</dc:title><upnp:class>object.item.audioItem.musicTrack</upnp:class><res>" + base().toUtf8() + "/a.mp3</res></item>";
            const QByteArray full = "<DIDL-Lite xmlns=\"urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/\" xmlns:dc=\"http://purl.org/dc/elements/1.1/\" "
                                    "xmlns:upnp=\"urn:schemas-upnp-org:metadata-1-0/upnp/\">" + didl + "</DIDL-Lite>";
            const int n = int(didl.count("<item") + didl.count("<container"));
            return "<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\"><s:Body>"
                   "<u:BrowseResponse xmlns:u=\"urn:schemas-upnp-org:service:ContentDirectory:1\"><Result>"
                   + QString::fromUtf8(full).toHtmlEscaped().toUtf8() + "</Result><NumberReturned>" + QByteArray::number(n)
                   + "</NumberReturned><TotalMatches>" + QByteArray::number(n) + "</TotalMatches></u:BrowseResponse></s:Body></s:Envelope>";
        }
        if (m_kind == "plex") {
            if (path.startsWith("/api/v2/pins?")) return js("{'id':42,'code':'ABCD'}");
            if (path == "/api/v2/pins/42") return ++pinPolls < 2 ? js("{'id':42,'authToken':null}") : js("{'id':42,'authToken':'user-tok'}");
            if (path.startsWith("/api/v2/resources")) return resources;
            if (path == "/identity") return "{}";
            if (path == "/library/metadata/101?includeExtras=1")
                return js("{'MediaContainer':{'Metadata':[{'ratingKey':'101','Extras':{'Metadata':[ {'extraType':5,'Media':[{'Part':[{'key':'/library/parts/900/scene.mp4'}]}]}, {'extraType':1,'Media':[{'Part':[{'key':'/library/parts/901/trailer.mp4'}]}]}]}}]}}");
            if (path == "/library/sections")
                return js("{'MediaContainer':{'Directory':[{'key':'1','type':'movie'},{'key':'2','type':'show'}]}}");
            if (path == "/library/sections/1/all?type=1")
                return js("{'MediaContainer':{'Metadata':[ {'ratingKey':'101','type':'movie','title':'Harbor Lights','year':2020,'thumb':'/t/101','duration':6000000, 'viewOffset':1200000,'lastViewedAt':1764000000,") + media("101") + js("}, {'ratingKey':'102','type':'movie','title':'Quiet Bay','year':2021,") + (quietBayWatched ? QByteArray("\"viewCount\":1,") : QByteArray()) + js("'duration':5000000, 'lastViewedAt':1764000000,") + media("102") + js("}]}}");
            if (path == "/library/sections/2/all?type=4")
                return js("{'MediaContainer':{'Metadata':[ {'ratingKey':'201','type':'episode','title':'Pilot','grandparentTitle':'Night Shift','parentIndex':1,'index':1, 'duration':3000000,'viewCount':1,'lastViewedAt':1764000000,") + media("201") + js("}]}}");
            return "{}";
        }
        if (path == "/System/Info/Public") return m_kind == "emby" ? js("{'ServerName':'Attic'}") : js("{'ServerName':'Den'}");
        if (m_kind == "jellyfin") {
            if (path == "/QuickConnect/Enabled") return "true";
            if (path == "/QuickConnect/Initiate") return js("{'Secret':'s1','Code':'123456'}");
            if (path.startsWith("/QuickConnect/Connect?Secret=s1")) return js("{'Authenticated':true}");
            if (path == "/Users/AuthenticateWithQuickConnect") return js("{'AccessToken':'jf-tok','User':{'Id':'u1'}}");
            if (path == "/Items/m1/LocalTrailers?userId=u1") return js("[{'Id':'t1'}]");
            if (path.startsWith("/Items?userId=u1&"))
                return js("{'Items':[{'Type':'Movie','Id':'m1','Name':'Long Road','ProductionYear':2017,'RunTimeTicks':54000000000, 'ImageTags':{'Primary':'tag'},'UserData':{'Played':false,'PlaybackPositionTicks':6000000000, 'LastPlayedDate':'2026-11-30T20:00:00.0000000Z'}}]}");
            return "";
        }
        if (path == "/Users/AuthenticateByName") {
            if (QJsonDocument::fromJson(body).object().value("Pw").toString() == QLatin1String("right-pass"))
                return js("{'AccessToken':'em-tok','User':{'Id':'u2'}}");
            *status = "401 Unauthorized";
            return "{}";
        }
        if (path.startsWith("/Users/u2/Items?"))
            return js("{'Items':[{'Type':'Movie','Id':'e1','Name':'Far Shore','ProductionYear':2019,'RunTimeTicks':60000000000,'UserData':{'Played':false}}]}");
        return "";
    }
    void incomingConnection(qintptr fd) override
    {
        auto *sock = new QTcpSocket(this);
        sock->setSocketDescriptor(fd);
        connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
        auto buffer = std::make_shared<QByteArray>();
        connect(sock, &QTcpSocket::readyRead, sock, [this, sock, buffer] {
            buffer->append(sock->readAll());
            const qsizetype end = buffer->indexOf("\r\n\r\n");
            if (end < 0) return;
            qsizetype length = 0;
            for (const QByteArray &line : buffer->left(end).split('\n'))
                if (line.toLower().startsWith("content-length:")) length = line.mid(15).trimmed().toLongLong();
            if (buffer->size() < end + 4 + length) return;
            const QByteArray head = buffer->left(end), body = buffer->mid(end + 4, length);
            const QByteArray path = head.split(' ').value(1);
            requests << Request{path, head.toLower(), body};
            buffer->clear();
            QByteArray status = "200 OK";
            const QByteArray reply = answer(path, head.toLower(), body, &status);
            sock->write("HTTP/1.1 " + status + "\r\nContent-Type: application/json\r\nContent-Length: "
                        + QByteArray::number(reply.size()) + "\r\nConnection: close\r\n\r\n" + reply);
            sock->disconnectFromHost();
        });
    }
private:
    QByteArray m_kind;
};

class TraktServer : public QTcpServer
{
public:
    QList<QPair<QByteArray, QJsonObject>> requests;
    bool turnAwayOnce = true;
    bool refuseRefresh = false;   // /oauth/token says the refresh token is no good
    TraktServer() { listen(QHostAddress::LocalHost); }
    QString base() const { return QStringLiteral("http://127.0.0.1:%1").arg(serverPort()); }
    QJsonObject last(const QByteArray &path) const
    {
        for (qsizetype i = requests.size() - 1; i >= 0; --i)
            if (requests[i].first == path) return requests[i].second;
        return {};
    }
    bool asked(const QByteArray &path) const
    {
        for (const auto &r : requests) if (r.first == path) return true;
        return false;
    }
protected:
    void incomingConnection(qintptr fd) override
    {
        auto *sock = new QTcpSocket(this);
        sock->setSocketDescriptor(fd);
        connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
        auto buffer = std::make_shared<QByteArray>();
        connect(sock, &QTcpSocket::readyRead, sock, [this, sock, buffer] {
            buffer->append(sock->readAll());
            const qsizetype end = buffer->indexOf("\r\n\r\n");
            if (end < 0) return;
            qsizetype length = 0;
            for (const QByteArray &line : buffer->left(end).split('\n'))
                if (line.toLower().startsWith("content-length:")) length = line.mid(15).trimmed().toLongLong();
            if (buffer->size() < end + 4 + length) return;   // the body is still on its way
            const QByteArray path = buffer->left(end).split(' ').value(1);
            requests << qMakePair(path, QJsonDocument::fromJson(buffer->mid(end + 4, length)).object());
            buffer->clear();
            const qint64 now = QDateTime::currentSecsSinceEpoch();
            auto tokens = [now](const char *access, const char *refresh) {
                return QJsonDocument(QJsonObject{{"access_token", access}, {"refresh_token", refresh},
                                                 {"expires_in", 604800}, {"created_at", now}}).toJson();
            };
            QByteArray status = "200 OK", reply = "[]";
            if (path == "/oauth/device/code")
                reply = js("{'device_code':'dev1','user_code':'ABCD1234','verification_url':'https://trakt.tv/activate',"
                           "'expires_in':600,'interval':1}");
            else if (path == "/oauth/device/token") reply = tokens("a1", "r1");
            else if (path == "/oauth/token") {
                if (refuseRefresh) { status = "400 Bad Request"; reply = js("{'error':'invalid_grant','error_description':'invalid refresh token'}"); }
                else reply = tokens("a2", "r2");
            }
            else if (path == "/oauth/revoke") reply = "";
            else if (path.startsWith("/search/movie?")) reply = js("[{'movie':{'title':'Harbor Lights','ids':{'trakt':7}}}]");
            else if (path.startsWith("/search/show?")) reply = js("[{'show':{'title':'Harbor Lights','ids':{'trakt':9}}}]");
            else if (path.startsWith("/scrobble/") || path.startsWith("/sync/ratings")) status = "201 Created";
            else if (path == "/users/settings") {
                if (turnAwayOnce) { turnAwayOnce = false; status = "401 Unauthorized"; reply = "{}"; }
                else reply = js("{'user':{'username':'viewer'}}");
            }
            sock->write("HTTP/1.1 " + status + "\r\nContent-Type: application/json\r\nContent-Length: "
                        + QByteArray::number(reply.size()) + "\r\nConnection: close\r\n\r\n" + reply);
            sock->disconnectFromHost();
        });
    }
};

namespace {
LogoIndex logoFixture()
{
    const QByteArray channels = "["
            "{\"id\":\"CNN.us\",\"name\":\"CNN\",\"alt_names\":[\"CNN US\"],\"country\":\"US\",\"closed\":null},"
            "{\"id\":\"CNN.br\",\"name\":\"CNN\",\"alt_names\":[],\"country\":\"BR\",\"closed\":null},"
            "{\"id\":\"BBCOne.uk\",\"name\":\"BBC One\",\"alt_names\":[\"BBC 1\"],\"country\":\"GB\",\"closed\":null},"
            "{\"id\":\"Arte.fr\",\"name\":\"Arte\",\"alt_names\":[],\"country\":\"FR\",\"closed\":null},"
            "{\"id\":\"NoLogo.us\",\"name\":\"No Logo\",\"alt_names\":[],\"country\":\"US\",\"closed\":null}"
            "]";
    const QByteArray logos = "["
            "{\"channel\":\"CNN.us\",\"feed\":null,\"in_use\":true,\"width\":500,\"height\":500,\"format\":\"PNG\",\"url\":\"https://img.example/cnn-us.png\"},"
            "{\"channel\":\"CNN.us\",\"feed\":null,\"in_use\":true,\"width\":500,\"height\":500,\"format\":\"SVG\",\"url\":\"https://img.example/cnn-us.svg\"},"
            "{\"channel\":\"CNN.br\",\"feed\":null,\"in_use\":true,\"width\":300,\"height\":300,\"format\":\"PNG\",\"url\":\"https://img.example/cnn-br.png\"},"
            "{\"channel\":\"BBCOne.uk\",\"feed\":\"HD\",\"in_use\":true,\"width\":900,\"height\":900,\"format\":\"PNG\",\"url\":\"https://img.example/bbc-hd.png\"},"
            "{\"channel\":\"BBCOne.uk\",\"feed\":null,\"in_use\":true,\"width\":400,\"height\":400,\"format\":\"PNG\",\"url\":\"https://img.example/bbc.png\"},"
            "{\"channel\":\"Arte.fr\",\"feed\":null,\"in_use\":true,\"width\":400,\"height\":400,\"format\":\"SVG\",\"url\":\"https://img.example/arte.svg\"}"
            "]";
    LogoIndex idx;
    idx.addTvLogos({
        QStringLiteral("countries/france/tf1-fr.png"),
        QStringLiteral("countries/france/tf1-light-fr.png"),
        QStringLiteral("countries/united-kingdom/sky-news-uk.png"),
        QStringLiteral("countries/united-kingdom/sky-news-hd-uk.png"),
        QStringLiteral("countries/united-states/readme.txt"),
        QStringLiteral("countries/international/euronews-int.png"),
        QStringLiteral("countries/france/euronews-fr.png"),
        QStringLiteral("countries/australia/abc-au.png"),
        QStringLiteral("countries/united-states/abc-us.png"),
        QStringLiteral("countries/united-states/fox-us.png"),
        QStringLiteral("countries/united-states/mlb-network-us.png"),
        QStringLiteral("countries/united-states/nba-tv-us.png"),
        QStringLiteral("countries/united-states/wnba-league-pass-us.png"),
        QStringLiteral("countries/united-states/mls-logo-us.png"),
    });
    idx.addIptvOrg(channels, logos);
    return idx;
}
}

class TestSources : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QCoreApplication::setOrganizationName(QStringLiteral("RelayTests"));
        QCoreApplication::setApplicationName(QStringLiteral("RelayTests"));
        QSettings().clear();
    }

    // ---- M3U ----

    void m3u_basic()
    {
        const QByteArray data =
            "\xEF\xBB\xBF#EXTM3U url-tvg=\"http://epg.example/guide.xml\"\r\n"
            "#EXTINF:-1 tvg-id=\"news.us\" tvg-name=\"News HD\" tvg-logo=\"http://l/n.png\" "
            "group-title=\"News, Weather\",News HD\r\n"
            "http://s/1.ts\r\n"
            "#EXTINF:-1 tvg-chno=\"42\" group-title=\"Sports\",Sports One\n"
            "#EXTVLCOPT:http-user-agent=CustomUA/1.0\n"
            "#EXTVLCOPT:http-referrer=http://ref.example/\n"
            "http://s/2.m3u8\n";
        const PlaylistResult r = M3uParser::parse(data);
        QVERIFY(r.error.isEmpty());
        QCOMPARE(r.epgUrl, QStringLiteral("http://epg.example/guide.xml"));
        QCOMPARE(r.channels.size(), 2);

        const Channel &a = r.channels[0];
        QCOMPARE(a.name, QStringLiteral("News HD"));
        QCOMPARE(a.group, QStringLiteral("News, Weather"));   // comma inside quotes
        QCOMPARE(a.tvgId, QStringLiteral("news.us"));
        QCOMPARE(a.logo, QStringLiteral("http://l/n.png"));
        QCOMPARE(a.url, QStringLiteral("http://s/1.ts"));
        QCOMPARE(a.number, 1);

        const Channel &b = r.channels[1];
        QCOMPARE(b.number, 42);
        QCOMPARE(b.userAgent, QStringLiteral("CustomUA/1.0"));
        QCOMPARE(b.referrer, QStringLiteral("http://ref.example/"));
    }

    void m3u_extgrp_and_missing_name()
    {
        const QByteArray data =
            "#EXTM3U\n"
            "#EXTINF:0 tvg-name=\"From Attr\",\n"
            "#EXTGRP:Movies\n"
            "http://s/movie.ts\n"
            "http://s/bare/stream.m3u8\n";
        const PlaylistResult r = M3uParser::parse(data);
        QCOMPARE(r.channels.size(), 2);
        QCOMPARE(r.channels[0].name, QStringLiteral("From Attr"));
        QCOMPARE(r.channels[0].group, QStringLiteral("Movies"));
        QCOMPARE(r.channels[1].name, QStringLiteral("stream.m3u8"));
        QCOMPARE(r.channels[1].group, QStringLiteral("Uncategorized"));
    }

    void m3u_catchup_attrs()
    {
        const QByteArray data =
            "#EXTM3U\n"
            "#EXTINF:-1 catchup=\"shift\" catchup-days=\"7\" group-title=Kids,Cartoons\n"
            "http://s/c.ts\n";
        const PlaylistResult r = M3uParser::parse(data);
        QCOMPARE(r.channels.size(), 1);
        QCOMPARE(r.channels[0].catchupType, QStringLiteral("shift"));
        QCOMPARE(r.channels[0].catchupDays, 7);
        QCOMPARE(r.channels[0].group, QStringLiteral("Kids"));   // unquoted value
        QCOMPARE(r.channels[0].name, QStringLiteral("Cartoons"));
    }

    void m3u_skips_movies_and_series()
    {
        const QByteArray data =
            "#EXTM3U\n"
            "#EXTINF:-1 group-title=\"News\",News One\nhttp://h:80/user/pass/101\n"
            "#EXTINF:-1 group-title=\"Sports\",Sports One\nhttp://h:80/live/user/pass/102.ts\n"
            "#EXTINF:-1 group-title=\"Movies\",Some Film (2020)\nhttp://h:80/movie/user/pass/9001.mkv\n"
            "#EXTINF:-1 group-title=\"Shows\",Show S01 E01\nhttp://h:80/series/user/pass/7001.mp4\n"
            "#EXTINF:-1 group-title=\"Shows\",Show S01 E02\nhttp://h:80/series/user/pass/7002.mp4\n"
            "#EXTINF:-1 group-title=\"Movies\",Other Film\nhttp://cdn.example/files/other.mp4?token=1\n"
            "#EXTINF:-1 group-title=\"HLS\",Live HLS\nhttp://h:80/live/user/pass/103.m3u8\n";
        const PlaylistResult r = M3uParser::parse(data);
        QVERIFY(r.error.isEmpty());
        QCOMPARE(r.channels.size(), 3);
        QCOMPARE(r.channels[0].name, QStringLiteral("News One"));
        QCOMPARE(r.channels[2].name, QStringLiteral("Live HLS"));
        QCOMPARE(r.channels[2].number, 3);   // numbered after filtering
        QCOMPARE(r.skippedMovies, 2);
        QCOMPARE(r.skippedSeries, 2);
        QCOMPARE(r.vodMovies.size(), 2);     // kept for the Movies screen
        QCOMPARE(r.vodEpisodes.size(), 2);
    }

    void m3u_keeps_all_vod_playlist()
    {
        // A list of nothing but video files isn't emptied.
        const PlaylistResult r = M3uParser::parse(
            "#EXTM3U\n#EXTINF:-1,Home Video\nfile:///videos/a.mp4\n"
            "#EXTINF:-1,Trip\nfile:///videos/b.mkv\n");
        QCOMPARE(r.channels.size(), 2);
        QCOMPARE(r.skippedMovies, 0);
    }

    void m3u_rejects_garbage()
    {
        QVERIFY(!M3uParser::parse("<html>Not found</html>").error.isEmpty());
        QVERIFY(!M3uParser::parse("#EXTM3U\n").error.isEmpty());
        QVERIFY(!M3uParser::parse("").error.isEmpty());
    }

    // ---- Xtream ----

    // 0.6 step 4: Test signs in and answers in plain words.
    void provider_test_plain_words()
    {
        QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, this, [&] {
            QTcpSocket *sock = server.nextPendingConnection();
            connect(sock, &QTcpSocket::readyRead, sock, [sock] {
                const QByteArray req = sock->readAll();
                const QUrl url(QString::fromLatin1("http://x" + req.split(' ').value(1)));
                const QUrlQuery q(url);
                const QString user = q.queryItemValue("username"), action = q.queryItemValue("action");
                QByteArray status = "200 OK", body;
                if (url.path() == "/player_api.php" && action.isEmpty()) {
                    if (user == "good") body = R"({"user_info":{"auth":1,"status":"Active","exp_date":"1893499200","max_connections":"2"},"server_info":{}})";
                    else if (user == "old") body = R"({"user_info":{"auth":1,"status":"Expired","exp_date":"1700000000"}})";
                    else if (user == "banned") body = R"({"user_info":{"auth":1,"status":"Banned"}})";
                    else body = R"({"user_info":{"auth":0}})";
                } else if (action == "get_live_streams") body = R"([{"stream_id":1},{"stream_id":2},{"stream_id":3}])";
                else if (action == "get_vod_streams") body = R"([{"stream_id":7},{"stream_id":8}])";
                else if (action == "get_series") body = R"([{"series_id":4}])";
                else if (url.path() == "/xmltv.php") body = R"(<?xml version="1.0"?><tv><programme/></tv>)";
                else if (url.path() == "/web/player_api.php" || url.path() == "/page.m3u") body = "<html><body>Hello</body></html>";
                else if (url.path() == "/list.m3u") body = "#EXTM3U\n#EXTINF:-1,A\nhttp://a/1\n#EXTINF:-1,B\nhttp://a/2\n";
                else status = "404 Not Found";
                sock->write("HTTP/1.1 " + status + "\r\nContent-Length: " + QByteArray::number(body.size())
                            + "\r\nConnection: close\r\n\r\n" + body);
                sock->disconnectFromHost();
            });
        });
        const QString base = QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort());
        ProviderTest tester;
        auto test = [&](const QVariantMap &p) {
            ProviderTest::Result got;
            bool done = false;
            tester.run(p, [&](const ProviderTest::Result &r) { got = r; done = true; });
            [&] { QTRY_VERIFY_WITH_TIMEOUT(done, 10000); }();
            return got;
        };
        auto xtream = [&](const QString &user, const QString &server = QString()) {
            return test({{"kind", "xtream"}, {"server", server.isEmpty() ? base : server}, {"user", user}, {"pass", "pw"}});
        };
        ProviderTest::Result r = xtream("good");
        QVERIFY2(r.ok, qPrintable(r.message));
        for (const char *part : {"3 channels", "2 movies", "1 series", "guide found", "2030", "2 screens at a time"})
            QVERIFY2(r.message.contains(QLatin1String(part)), qPrintable(r.message));
        QVERIFY(!r.message.contains("pw"));                                  // never the login
        r = xtream("someone");
        QVERIFY(!r.ok);
        QCOMPARE(r.message, QString("Wrong username or password."));
        r = xtream("old");
        QVERIFY(!r.ok);
        QVERIFY2(r.message.contains("expired") && r.message.contains("2023"), qPrintable(r.message));
        QVERIFY2(xtream("banned").message.contains("blocked"), "banned");
        QVERIFY2(xtream("good", base + "/web").message.contains("not like an Xtream Codes server"), "html");
        QTcpServer gone;
        QVERIFY(gone.listen(QHostAddress::LocalHost));
        const quint16 nobody = gone.serverPort();
        gone.close();
        r = xtream("good", QStringLiteral("http://127.0.0.1:%1").arg(nobody));
        QVERIFY(!r.ok);
        QVERIFY2(r.message.contains("refused"), qPrintable(r.message));

        // M3U links: a playlist, a web page, nothing there, and a get.php link (tested as Xtream).
        r = test({{"kind", "m3u"}, {"link", base + "/list.m3u"}});
        QVERIFY2(r.ok && r.message.contains("2 channels"), qPrintable(r.message));
        QVERIFY2(test({{"kind", "m3u"}, {"link", base + "/page.m3u"}}).message.contains("didn't give a playlist"), "page");
        QVERIFY2(test({{"kind", "m3u"}, {"link", base + "/nothing.m3u"}}).message.contains("Nothing was found"), "404");
        QTemporaryDir dir;
        QFile local(dir.filePath("local.m3u"));
        QVERIFY(local.open(QIODevice::WriteOnly));
        local.write("#EXTM3U\n#EXTINF:-1,A\nhttp://a/1\n");
        local.close();
        r = test({{"kind", "m3u"}, {"link", local.fileName()}});             // a file, as the form accepts
        QVERIFY2(r.ok && r.message.contains("1 channel or video"), qPrintable(r.message));
        r = test({{"kind", "m3u"}, {"link", base + "/get.php?username=good&password=pw&type=m3u_plus"}});
        QVERIFY2(r.ok && r.message.contains("3 channels"), qPrintable(r.message));

        // Account checks on their own: an end date already past counts as expired.
        const ProviderTest::Account a = ProviderTest::account(R"({"user_info":{"auth":1,"status":"Active","exp_date":"1000"}})");
        QVERIFY(!a.ok);
        QVERIFY(a.problem.contains("expired"));
        QLocale::setDefault(QLocale::system());
    }

    // The catalogue's running time, for a player that misreads a file's length.
    void vod_length_from_text()
    {
        QCOMPARE(VodService::lengthFromText(QStringLiteral("1 h 30 min")), 5400.0);
        QCOMPARE(VodService::lengthFromText(QStringLiteral("52 min")), 3120.0);
        QCOMPARE(VodService::lengthFromText(QStringLiteral("2 h 0 min")), 7200.0);
        QCOMPARE(VodService::lengthFromText(QString()), 0.0);
        QCOMPARE(VodService::lengthFromText(QStringLiteral("soon")), 0.0);
        QVariantMap movie{{"kind", "movie"}, {"id", "7"}, {"key", "m7"}, {"url", "http://x/7.mkv"}, {"title", "T"},
                          {"duration", "1 h 30 min"}};
        QTemporaryDir dir;
        UserLibrary lib(dir.filePath("library.json"));
        VodService vod(&lib, dir.filePath("vod"));
        QCOMPARE(vod.playback(movie).value("length").toDouble(), 5400.0);

        // The episode after: into the next season; by id, or by season and
        // number when another playlist's copy names it differently; none after the last.
        auto ep = [](const char *id, int s, int e) {
            return QVariant(QVariantMap{{"id", id}, {"season", s}, {"episode", e}, {"url", QString("http://x/") + id}});
        };
        const QVariantMap series{{"kind", "series"}, {"id", "s9"}, {"title", "Show"},
                                 {"episodes", QVariantList{ep("a", 1, 1), ep("b", 1, 2), ep("c", 2, 1)}}};
        QCOMPARE(vod.episodeAfter(series, {{"id", "a"}, {"season", 1}, {"episode", 1}}).value("id").toString(), QString("b"));
        QCOMPARE(vod.episodeAfter(series, {{"id", "b"}, {"season", 1}, {"episode", 2}}).value("id").toString(), QString("c"));
        const QVariantMap other = vod.episodeAfter(series, {{"id", "elsewhere-12"}, {"season", 1}, {"episode", 2}});
        QCOMPARE(other.value("id").toString(), QString("c"));
        QCOMPARE(other.value("season").toInt(), 2);
        QCOMPARE(other.value("seriesId").toString(), QString("s9"));
        QCOMPARE(other.value("start").toDouble(), 0.0);
        QVERIFY(vod.episodeAfter(series, {{"id", "c"}, {"season", 2}, {"episode", 1}}).isEmpty());
        QVERIFY(vod.episodeAfter(series, {{"id", "zz"}, {"season", 5}, {"episode", 9}}).isEmpty());
    }

    // 0.6: a provider's whole link pasted where the server goes.
    void xtream_pasted_link()
    {
        XtreamParser::Credentials c;
        QVERIFY(XtreamParser::credentialsFromPastedLink(
            QStringLiteral("  http://line.example.tv:8080/get.php?username=ann&password=p%26w%201&type=m3u_plus&output=ts "), &c));
        QCOMPARE(c.server, QStringLiteral("http://line.example.tv:8080"));
        QCOMPARE(c.username, QStringLiteral("ann"));
        QCOMPARE(c.password, QStringLiteral("p&w 1"));
        QCOMPARE(c.output, QStringLiteral("ts"));
        // No http://, a path before get.php, HLS.
        QVERIFY(XtreamParser::credentialsFromPastedLink(
            QStringLiteral("line.example.tv/iptv/get.php?username=ann&password=x&output=m3u8"), &c));
        QCOMPARE(c.server, QStringLiteral("http://line.example.tv/iptv"));
        QCOMPARE(c.output, QStringLiteral("m3u8"));
        // player_api.php works too; https is kept.
        QVERIFY(XtreamParser::credentialsFromPastedLink(
            QStringLiteral("https://line.example.tv/player_api.php?username=ann&password=x"), &c));
        QCOMPARE(c.server, QStringLiteral("https://line.example.tv"));
        // Not one: no password, another file, two links, a plain server, empty.
        QVERIFY(!XtreamParser::credentialsFromPastedLink(QStringLiteral("http://line.example.tv/get.php?username=ann"), &c));
        QVERIFY(!XtreamParser::credentialsFromPastedLink(QStringLiteral("http://line.example.tv/list.m3u?username=a&password=b"), &c));
        QVERIFY(!XtreamParser::credentialsFromPastedLink(QStringLiteral("http://a/get.php?username=a&password=b http://b"), &c));
        QVERIFY(!XtreamParser::credentialsFromPastedLink(QStringLiteral("http://line.example.tv:8080"), &c));
        QVERIFY(!XtreamParser::credentialsFromPastedLink(QString(), &c));
        QVERIFY(!XtreamParser::credentialsFromPastedLink(QStringLiteral("ftp://line.example.tv/get.php?username=a&password=b"), &c));
    }

    void xtream_urls()
    {
        XtreamParser::Credentials c{QStringLiteral("example.com:8080/"), QStringLiteral("u@1"),
                                    QStringLiteral("p&w"), QStringLiteral("ts")};
        QCOMPARE(XtreamParser::normalizeServer(c.server).toString(),
                 QStringLiteral("http://example.com:8080"));
        QCOMPARE(XtreamParser::normalizeServer(QStringLiteral("https://x.tv/player_api.php")).toString(),
                 QStringLiteral("https://x.tv"));
        const QUrl api = XtreamParser::apiUrl(c, QStringLiteral("get_live_streams"));
        QCOMPARE(api.path(), QStringLiteral("/player_api.php"));
        QVERIFY(api.query(QUrl::FullyEncoded).contains(QStringLiteral("action=get_live_streams")));
        QVERIFY(api.query(QUrl::FullyEncoded).contains(QStringLiteral("password=p%26w")));
    }

    void xtream_guide_from_m3u_link()
    {
        QCOMPARE(XtreamParser::guideUrlForPlaylist(QUrl(QStringLiteral(
                     "http://srv.example:8080/get.php?username=bob&password=p%26w&type=m3u_plus&output=ts"))),
                 QStringLiteral("http://srv.example:8080/xmltv.php?username=bob&password=p%26w"));
        QCOMPARE(XtreamParser::guideUrlForPlaylist(QUrl(QStringLiteral(
                     "https://x.tv/sub/get.php?username=a&password=b"))),
                 QStringLiteral("https://x.tv/sub/xmltv.php?username=a&password=b"));
        QVERIFY(XtreamParser::guideUrlForPlaylist(QUrl(QStringLiteral("http://x.tv/list.m3u"))).isEmpty());
        QVERIFY(XtreamParser::guideUrlForPlaylist(QUrl(QStringLiteral("http://x.tv/get.php?username=a"))).isEmpty());
    }

    void redact()
    {
        Log::resetHidden();
        auto r = [](const char *s) { return Log::redact(QString::fromUtf8(s)); };
        QCOMPARE(r("http://h.example/xmltv.php?username=u&password=secret"), QString("http://server1/xmltv.php?…"));
        QCOMPARE(r("http://h.example:80/live/user/secret/101.ts"), QString("http://server1:80/….ts"));
        QCOMPARE(r("Playlist: loading http://name:pw@cdn.h.example/get.php?type=m3u"), QString("Playlist: loading http://server1/get.php?…"));
        QCOMPARE(r("get http://h.example/player_api.php?username=u&password=p&action=get_live_streams."),
                 QString("get http://server1/player_api.php?action=get_live_streams&…."));
        QCOMPARE(r("to https://other.co.uk/hls/abcdef0123456789/index.m3u8?token=xyz, next"), QString("to https://server2/….m3u8?…, next"));
        // The same server outside an address, in any spelling; and what's masked already stays.
        QCOMPARE(r("Host live.H.Example not found"), QString("Host server1 not found"));
        QCOMPARE(r(r("http://h.example/a.ts").toUtf8().constData()), QString("http://server1/….ts"));
        QCOMPARE(r("http://127.0.0.1:8790/s/abcd/stream.ts"), QString("http://127.0.0.1:8790/….ts"));
        QCOMPARE(r("see https://api.github.com/repos/x/releases?per_page=1"), QString("see https://api.github.com/repos/x/releases?…"));
        QCOMPARE(r("on, at http://192.168.7.20:8765/?k=abc"), QString("on, at http://device1:8765/?…"));
        QCOMPARE(r("paired a phone at 192.168.7.20"), QString("paired a phone at device1"));
        QCOMPARE(r("from 203.0.113.9:8080 closed"), QString("from server3:8080 closed"));
        QCOMPARE(r("portal://acc/abc/00:1A:79:11:22:33"), QString("portal://server4/…"));
        // Logins and tokens without an address.
        QCOMPARE(r("bad login username=bob password=p%26w"), QString("bad login username=~ password=***"));
        QCOMPARE(r("{\"access_token\":\"abc.def\",\"ok\":1}"), QString("{\"access_token\":\"***\",\"ok\":1}"));
        QCOMPARE(r("Authorization: Bearer abc.def"), QString("Authorization: Bearer ***"));
        QCOMPARE(r("/series/bob/secret/7.mkv"), QString("/series/~/***/7.mkv"));
        QCOMPARE(r("box 00:1A:79:11:22:33 said no"), QString("box ~mac said no"));
        QCOMPARE(r("asked someone@mail.example for"), QString("asked ~email for"));
        // Hidden by name: playlists, usernames and passwords, wherever they are.
        Log::hidePlaylist(QStringLiteral("Best TV"));
        Log::hidePlaylist(QStringLiteral("myprovider.example"));
        Log::hideAddress(QStringLiteral("http://srv.myprovider.example:8080/get.php?username=bobby77&password=p%26w9x"));
        QCOMPARE(r("VOD: adding the movies and series of Best TV"), QString("VOD: adding the movies and series of playlist 1"));
        QCOMPARE(r("Preview: opening X from myprovider.example at 3 s"), QString("Preview: opening X from playlist 2 at 3 s"));
        QCOMPARE(r("Bobby77 / p&w9x / p%26w9x refused by srv.myprovider.example").count("***"), 3);
        QVERIFY(!r("refused by srv.myprovider.example").contains("myprovider"));
        // Folders.
        QCOMPARE(r("C:\\Users\\Jane\\Videos\\x.ts"), QString("C:\\Users\\~\\Videos\\x.ts"));
        QCOMPARE(r("/home/jane/relay"), QString("/home/~/relay"));
        QVERIFY(!Log::redact(QDir::homePath() + "/x").contains(QFileInfo(QDir::homePath()).fileName()));
        // Everything else stays readable.
        for (const char *s : {"Tuned: 1 News HD", "Relay 0.6.0 · Qt 6.12.1 · webOS TV 10.3.1", "WARN qrc:/qt/qml/Relay/Main.qml:784:25: x",
                              "Freeze: the main thread was held up 1732 ms (where: freeze.log)", "a 407 at 12:30:05.123",
                              "TV player: event {\"mediaId\":\"_PUkgigC9JBUWFu\"}", "luna://com.webos.media/load"})
            QCOMPARE(r(s), QString::fromUtf8(s));
        Log::resetHidden();
    }

    // Report a problem: what it holds, and what it must not.
    void problem_report()
    {
        QSettings().remove("playlists");
        Log::resetHidden();
        AppSettings settings;
        const QString id = settings.createPlaylist(QStringLiteral("Secret Provider"));
        settings.setActive(id);
        settings.saveM3u(QStringLiteral("http://secret.example/get.php?username=secretuser&password=secretpass"));
        Report report(&settings, QStringLiteral("someone/relay"));
        const QUrl url(report.issueUrl(), QUrl::StrictMode);
        QVERIFY(url.isValid());
        QCOMPARE(url.host(), QString("github.com"));
        QCOMPARE(url.path(), QString("/someone/relay/issues/new"));
        QVERIFY(report.issueUrl().size() < 6000);
        const QString body = QUrlQuery(url).queryItemValue(QStringLiteral("body"), QUrl::FullyDecoded);
        QVERIFY(body.contains("Relay:") && body.contains("1 m3u") && body.contains("Qt " + QString(qVersion())));
        QTemporaryDir dir;
        const QString file = dir.filePath(report.suggestedName());
        QCOMPARE(report.saveTo(QUrl::fromLocalFile(file).toString()), QString());
        QFile f(file);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(f.readAll());
        QVERIFY(text.contains("Relay problem report") && text.contains("System:"));
        for (const QString &s : {body, text}) QVERIFY(!s.contains("secret", Qt::CaseInsensitive));
        QVERIFY(!report.saveTo(dir.filePath("no/such/folder/x.txt")).isEmpty());
        QSettings().remove("playlists");
    }

    // Subscription warning: from three days before, once a day.
    void subscription_warning()
    {
        const QDate today(2026, 12, 1);
        int days = 99;
        using K = Subscriptions::Known;
        QVERIFY(!Subscriptions::dueOn(K{today.addDays(4), false}, today, &days));
        QVERIFY(Subscriptions::dueOn(K{today.addDays(3), false}, today, &days)); QCOMPARE(days, 3);
        QVERIFY(Subscriptions::dueOn(K{today, false}, today, &days)); QCOMPARE(days, 0);
        QVERIFY(Subscriptions::dueOn(K{today.addDays(-2), true}, today, &days)); QCOMPARE(days, -2);
        QVERIFY(Subscriptions::dueOn(K{QDate(), true}, today, &days)); QCOMPARE(days, -1);
        QVERIFY(!Subscriptions::dueOn(K{QDate(), false}, today, &days));   // the server doesn't say

        QSettings().remove("playlists");
        QSettings().remove("subscriptions");
        AppSettings settings;
        const QString a = settings.createPlaylist(QStringLiteral("Main")), b = settings.createPlaylist(QStringLiteral("Spare"));
        Subscriptions subs(&settings);
        QSignalSpy changed(&subs, &Subscriptions::changed);
        subs.setKnown(a, K{QDate::currentDate().addDays(2), false});
        subs.setKnown(b, K{QDate::currentDate().addDays(40), false});
        QCOMPARE(subs.due().size(), 1);
        const QVariantMap d = subs.due().first().toMap();
        QCOMPARE(d.value("name").toString(), QString("Main"));
        QCOMPARE(d.value("days").toInt(), 2);
        QVERIFY(subs.untilText(a).contains("in 2 days"));
        QVERIFY(subs.untilText(b).contains("in 40 days"));
        subs.dismiss(a);                       // not again today
        QVERIFY(subs.due().isEmpty());
        QSettings().setValue("subscriptions/said/" + a, QDate::currentDate().addDays(-1));
        QCOMPARE(subs.due().size(), 1);        // tomorrow it's said again
        subs.setKnown(a, K{QDate::currentDate().addDays(365), false});   // renewed
        QVERIFY(subs.due().isEmpty());
        QVERIFY(changed.count() >= 4);
        subs.setKnown(b, K{QDate::currentDate().addDays(-1), true});   // ended: said first
        QCOMPARE(subs.due().first().toMap().value("name").toString(), QString("Spare"));
        // What the server says.
        const ProviderTest::Account ended = ProviderTest::account(R"({"user_info":{"auth":1,"status":"Expired","exp_date":"1764547200"}})");
        QVERIFY(!ended.ok && ended.until.isValid());
        QSettings().remove("playlists");
        QSettings().remove("subscriptions");
    }

    // Backup server addresses: every address goes to the one that works.
    void backup_servers()
    {
        QCOMPARE(Servers::origin("HTTP://Main.Example/get.php?x=1"), QString("http://main.example:80"));
        QCOMPARE(Servers::origin("https://u:p@a.example:8443?x"), QString("https://a.example:8443"));
        QCOMPARE(Servers::originOrEmpty("backup.example:8080"), QString("http://backup.example:8080"));
        QCOMPARE(AppSettings::splitServers(" a.example:1, b.example:2\nb.example:2 ;c.example "), QStringList({"a.example:1", "b.example:2", "c.example"}));

        // One that answers, one that doesn't.
        QTcpServer alive;
        QVERIFY(alive.listen(QHostAddress::LocalHost));
        QTcpServer gone;
        QVERIFY(gone.listen(QHostAddress::LocalHost));
        const quint16 deadPort = gone.serverPort();
        gone.close();
        const QString dead = QStringLiteral("http://127.0.0.1:%1").arg(deadPort);
        const QString good = QStringLiteral("http://127.0.0.1:%1").arg(alive.serverPort());

        Servers s;
        s.setProbeTimeout(1500);
        QSignalSpy switched(&s, &Servers::switched);
        s.setPlaylist("p1", "Main", dead, {"localhost:1", good}, 0);
        QCOMPARE(s.current("p1"), 0);
        QCOMPARE(s.route(dead + "/live/u/p/1.ts?x=1"), dead + "/live/u/p/1.ts?x=1");
        QCOMPARE(s.route("http://elsewhere.example/a.ts"), QString("http://elsewhere.example/a.ts"));
        bool result = false, called = false;
        s.recover(dead + "/get.php", [&](bool r) { result = r; called = true; });
        QTRY_VERIFY_WITH_TIMEOUT(called, 8000);
        QVERIFY(result);
        QCOMPARE(s.current("p1"), 2);
        QCOMPARE(switched.count(), 1);
        QCOMPARE(switched.first().at(2).toInt(), 2);
        // Everything after the address stays as it was.
        QCOMPARE(s.route(dead + "/live/u/p/1.ts?x=1"), good + "/live/u/p/1.ts?x=1");
        QCOMPARE(s.route(QString(dead).replace("http://127.0.0.1", "http://u:p@127.0.0.1") + "/m.mkv"), good + "/m.mkv");
        // The one in use answers: it's something else; nothing changes.
        called = false;
        QTest::qWait(3100);   // (not again at once)
        s.recover(good + "/x", [&](bool r) { result = r; called = true; });
        QTRY_VERIFY_WITH_TIMEOUT(called, 8000);
        QVERIFY(!result);
        QCOMPARE(s.current("p1"), 2);
        // Not one of its addresses, or only one address: nothing to do.
        called = false;
        s.recover("http://elsewhere.example/x", [&](bool r) { result = r; called = true; });
        QTRY_VERIFY(called);
        QVERIFY(!result);
        s.setPlaylist("p1", "Main", dead, {}, 0);
        QCOMPARE(s.current("p1"), -1);
        QCOMPARE(s.route(dead + "/a"), dead + "/a");

        // A playlist whose own address is down loads from its backup, and says so.
        QSettings().remove("playlists");
        AppSettings settings;
        settings.saveM3u(dead + "/get.php?username=u&password=p&type=m3u_plus");
        settings.setBackupServers(good);
        QCOMPARE(settings.backupServers(), good);
        QCOMPARE(Servers::originOrEmpty(settings.primaryServer(settings.activeId())), Servers::origin(dead));
        auto serve = [&alive] {
          while (QTcpSocket *c = alive.nextPendingConnection()) {   // (the probes' too)
            connect(c, &QTcpSocket::readyRead, c, [c] {
                if (!c->peek(65536).contains("\r\n\r\n")) return;
                const QByteArray head = c->readAll();
                const QByteArray body = head.startsWith("GET /get.php?username=u&password=p") ? "#EXTM3U\n#EXTINF:-1,One\nhttp://x/1.ts\n" : "";
                c->write("HTTP/1.1 " + QByteArray(body.isEmpty() ? "404 No" : "200 OK") + "\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                c->disconnectFromHost();
            });
          }
        };
        connect(&alive, &QTcpServer::newConnection, this, serve);
        serve();
        Servers *global = Servers::instance();
        global->setProbeTimeout(1500);
        global->setPlaylist(settings.activeId(), "Main", settings.primaryServer(settings.activeId()), AppSettings::splitServers(settings.backupServers()), 0);
        PlaylistService loader;
        QSignalSpy loaded(&loader, &PlaylistService::loaded), failed(&loader, &PlaylistService::failed);
        loader.loadM3u(settings.m3uLocation());
        QTRY_VERIFY_WITH_TIMEOUT(loaded.count() + failed.count() > 0, 15000);
        QVERIFY2(failed.isEmpty(), failed.isEmpty() ? "" : qPrintable(failed.first().first().toString()));
        QCOMPARE(loaded.first().first().value<PlaylistResult>().channels.size(), 1);
        QCOMPARE(global->current(settings.activeId()), 1);
        global->removeOthers({});
        QSettings().remove("playlists");
    }

    // Channel health check: each channel of a group once, marked, and failover goes by it.
    void channel_health()
    {
        using H = ChannelHealth;
        QCOMPARE(H::judge(404, 0, 100, false), H::Dead);
        QCOMPARE(H::judge(0, 200 * 1024, 1500, false), H::Working);
        QCOMPARE(H::judge(0, 200 * 1024, 7000, false), H::Slow);
        QCOMPARE(H::judge(0, 20 * 1024, 10000, true), H::Slow);
        QCOMPARE(H::judge(0, 100, 10000, true), H::Dead);
        QCOMPARE(H::judge(0, 50 * 1024, 300, false), H::Working);   // a short stream that ended
        QVERIFY(H::isLimit(407) && !H::isLimit(404));

        // A server: one channel streams, one is slow, one is gone, one never answers.
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QList<QPointer<QTcpSocket>> keep;
        connect(&server, &QTcpServer::newConnection, this, [&] {
            while (QTcpSocket *c = server.nextPendingConnection()) {
                keep << c;
                connect(c, &QTcpSocket::readyRead, c, [c] {
                    const QByteArray head = c->readAll();
                    if (head.contains("GET /good")) {
                        c->write("HTTP/1.1 200 OK\r\nContent-Type: video/mp2t\r\n\r\n" + QByteArray(200 * 1024, 'G'));
                    } else if (head.contains("GET /slow")) {
                        c->write("HTTP/1.1 200 OK\r\n\r\n" + QByteArray(20 * 1024, 'S'));   // and then nothing
                    } else if (head.contains("GET /list")) {
                        c->write("HTTP/1.1 200 OK\r\nContent-Type: application/vnd.apple.mpegurl\r\n\r\n#EXTM3U\n#EXTINF:4,\n/good/part.ts\n");
                        c->disconnectFromHost();
                    } else if (head.contains("GET /gone")) {
                        c->write("HTTP/1.1 404 No\r\nContent-Length: 0\r\n\r\n");
                        c->disconnectFromHost();
                    }   // /hang: nothing at all
                });
            }
        });
        const QString base = QStringLiteral("http://127.0.0.1:%1/").arg(server.serverPort());
        QSettings().remove("playlists");
        QTemporaryDir dir;
        AppSettings settings;
        settings.saveM3u(QStringLiteral("http://one/list.m3u"));
        UserLibrary lib(dir.filePath("library.json"));
        ChannelModel model;
        model.setLibrary(&lib);
        QByteArray m3u = "#EXTM3U\n";
        for (const char *n : {"good", "slow", "gone", "hang", "list"})
            m3u += QByteArray("#EXTINF:-1 group-title=\"News\",") + n + "\n" + base.toUtf8() + n + "\n";
        model.setPlaylist(M3uParser::parse(m3u));
        const int news = model.groupIndex(QStringLiteral("News"));
        QVERIFY(news > 0);
        {
            ChannelHealth health(&model, &settings, dir.path());
            health.setTimes(1500, 2500);
            model.setHealthLookup([&health](int i) { return health.stateOf(i); });
            QSignalSpy finished(&health, &ChannelHealth::finished);
            health.check(news);
            QVERIFY(health.running());
            QCOMPARE(health.total(), 5);
            QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 20000);
            QCOMPARE(finished.first().at(0).toInt(), 2);   // good, and the HLS one
            QCOMPARE(finished.first().at(1).toInt(), 1);   // slow
            QCOMPARE(finished.first().at(2).toInt(), 2);   // gone, hang
            QCOMPARE(health.stateOf(0), QString("working"));
            QCOMPARE(health.stateOf(2), QString("dead"));
            QCOMPARE(model.listGroup(news).size(), 5);
            QCOMPARE(health.deadIn(news), 2);
            QCOMPARE(health.hideDead(news), 2);
            QCOMPARE(model.listGroup(news).size(), 3);
            QCOMPARE(health.state(settings.activeId(), model.keyAt(0)), ChannelHealth::Working);
        }
        // Kept for next time.
        ChannelHealth again(&model, &settings, dir.path());
        QCOMPARE(again.state(settings.activeId(), model.keyAt(0)), ChannelHealth::Working);
        QSettings().remove("playlists");
    }

    // Closing Relay while a channel is being checked (it crashed a TV on 23 Dec 2026):
    // aborting the reply that's out mustn't mark that channel or go on to the next one.
    // The app makes the settings and the channel list first, so closing deletes them
    // before the check.
    void channel_health_closing()
    {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        int asked = 0;
        connect(&server, &QTcpServer::newConnection, this, [&] {
            while (QTcpSocket *c = server.nextPendingConnection())
                connect(c, &QTcpSocket::readyRead, c, [c, &asked] {
                    if (c->readAll().contains("GET /")) ++asked;   // and never answers
                });
        });
        const QByteArray base = QStringLiteral("http://127.0.0.1:%1/").arg(server.serverPort()).toUtf8();
        QByteArray m3u = "#EXTM3U\n";
        for (const char *n : {"one", "two", "three"})
            m3u += QByteArray("#EXTINF:-1 group-title=\"News\",") + n + "\n" + base + n + "\n";
        QTemporaryDir dir;
        {
            // With the channel list still there: nothing marked, nothing more said.
            AppSettings settings;
            ChannelModel model;
            model.setPlaylist(M3uParser::parse(m3u));
            auto *health = new ChannelHealth(&model, &settings, dir.path());
            QSignalSpy changed(health, &ChannelHealth::changed);
            QSignalSpy finished(health, &ChannelHealth::finished);
            health->check(model.groupIndex(QStringLiteral("News")));
            QTRY_COMPARE_WITH_TIMEOUT(asked, 1, 10000);   // the first channel's reply is out
            delete health;
            QCOMPARE(changed.count(), 0);
            QCOMPARE(finished.count(), 0);
        }
        {
            // As main.cpp makes them, and so deleted in that order.
            auto *app = new QObject;
            auto *settings = new AppSettings(app);
            auto *model = new ChannelModel(app);
            model->setPlaylist(M3uParser::parse(m3u));
            auto *health = new ChannelHealth(model, settings, dir.path(), app);
            const int before = asked;
            health->check(model->groupIndex(QStringLiteral("News")));
            QTRY_VERIFY_WITH_TIMEOUT(asked > before, 10000);
            delete app;
        }
    }

    void xtream_auth()
    {
        QVERIFY(XtreamParser::parseAuth("{\"user_info\":{\"auth\":1,\"status\":\"Active\"}}").ok);
        QVERIFY(!XtreamParser::parseAuth("{\"user_info\":{\"auth\":0}}").ok);
        QVERIFY(!XtreamParser::parseAuth("{\"user_info\":{\"auth\":1,\"status\":\"Expired\"}}").ok);
        QVERIFY(!XtreamParser::parseAuth("not json").ok);
    }

    void xtream_streams()
    {
        QStringList order;
        const auto cats = XtreamParser::parseCategories(
            "[{\"category_id\":\"2\",\"category_name\":\"Sports\"},{\"category_id\":1,\"category_name\":\"News\"}]",
            &order);
        QCOMPARE(order, (QStringList{QStringLiteral("Sports"), QStringLiteral("News")}));

        const QByteArray streams = "[\n"
            "            {\"num\":1,\"name\":\"CNN\",\"stream_id\":101,\"stream_icon\":\"http://l/cnn.png\",\n"
            "             \"epg_channel_id\":\"cnn.us\",\"category_id\":\"1\",\"tv_archive\":1,\"tv_archive_duration\":\"3\"},\n"
            "            {\"num\":\"2\",\"name\":\"ESPN\",\"stream_id\":\"202\",\"category_id\":\"2\"},\n"
            "            {\"num\":3,\"name\":\"Broken\"}\n"
            "        ]";
        XtreamParser::Credentials c{QStringLiteral("http://srv:80"), QStringLiteral("user"),
                                    QStringLiteral("pass"), QStringLiteral("m3u8")};
        const PlaylistResult r = XtreamParser::parseLiveStreams(streams, cats, c, order);
        QVERIFY(r.error.isEmpty());
        QCOMPARE(r.channels.size(), 2);
        QCOMPARE(r.channels[0].url, QStringLiteral("http://srv:80/live/user/pass/101.m3u8"));
        QCOMPARE(r.channels[0].group, QStringLiteral("News"));
        QCOMPARE(r.channels[0].catchupDays, 3);
        QCOMPARE(r.channels[1].number, 2);
        QCOMPARE(r.channels[1].group, QStringLiteral("Sports"));
        QVERIFY(r.epgUrl.startsWith(QStringLiteral("http://srv:80/xmltv.php")));
        QCOMPARE(r.groupOrder, order);
    }

    // ---- Clean channel names ----

    void clean_names_cases()
    {
        using ChannelNames::clean;
        QCOMPARE(clean(QStringLiteral("US | CNN HD")), QStringLiteral("CNN"));
        QCOMPARE(clean(QStringLiteral("[DE] Das Erste FHD")), QStringLiteral("Das Erste"));
        QCOMPARE(clean(QStringLiteral("EX-YU: RTS 1")), QStringLiteral("RTS 1"));
        QCOMPARE(clean(QStringLiteral("CNN (US)")), QStringLiteral("CNN"));
        // Only country tags come off a prefix: these are names.
        QCOMPARE(clean(QStringLiteral("ESPN: College Extra")), QStringLiteral("ESPN: College Extra"));
        QCOMPARE(clean(QStringLiteral("TV Land")), QStringLiteral("TV Land"));
        QCOMPARE(clean(QStringLiteral("HD Movies")), QStringLiteral("HD Movies"));
        // Small-capital and superscript tags, emoji and bars.
        QCOMPARE(clean(QString::fromUtf8("BBC One \xE1\xB4\xB4\xE1\xB4\xB0")), QStringLiteral("BBC One"));
        QCOMPARE(clean(QString::fromUtf8("\xE2\x98\x85 Sky Sports \xF0\x9F\x8F\x86 4K")), QStringLiteral("Sky Sports"));
        QCOMPARE(clean(QString::fromUtf8("UK\xE2\x94\x83" "Sky News")), QStringLiteral("Sky News"));
        // Timeshift tags, ! and & stay; so do East and West.
        QCOMPARE(clean(QStringLiteral("US: HBO +1 HD")), QStringLiteral("HBO +1"));
        QCOMPARE(clean(QStringLiteral("E! East")), QStringLiteral("E! East"));
        QCOMPARE(clean(QStringLiteral("Discovery & Science")), QStringLiteral("Discovery & Science"));
        // Nothing left: the playlist's name.
        QCOMPARE(clean(QStringLiteral("[HD]")), QStringLiteral("[HD]"));
        // The household's own text, any case.
        QCOMPARE(clean(QStringLiteral("VIP Sport One"), {QStringLiteral("vip")}), QStringLiteral("Sport One"));
    }

    void clean_names_keep_tags_that_tell_copies_apart()
    {
        QVector<Channel> list;
        auto add = [&](const QString &name, const QString &group) {
            Channel c;
            c.name = name;
            c.group = group;
            c.url = QStringLiteral("http://h/%1").arg(list.size());
            list.append(c);
        };
        add(QStringLiteral("US | BBC One HD"), QStringLiteral("UK"));
        add(QStringLiteral("US | BBC One"), QStringLiteral("UK"));
        add(QStringLiteral("US | CNN HD"), QStringLiteral("News"));
        add(QStringLiteral("US | CNN HD"), QStringLiteral("Other"));   // another group: no clash
        const QVector<QString> out = ChannelNames::cleanAll(list);
        QCOMPARE(out[0], QStringLiteral("BBC One HD"));
        QCOMPARE(out[1], QStringLiteral("BBC One"));
        QCOMPARE(out[2], QStringLiteral("CNN"));
        QCOMPARE(out[3], QStringLiteral("CNN"));
    }

    void clean_names_in_the_model()
    {
        const QByteArray m3u =
            "#EXTM3U\n"
            "#EXTINF:-1 tvg-id=\"cnn.us\" group-title=\"News\",US | CNN HD\nhttp://h/live/u/p/101.ts\n"
            "#EXTINF:-1 group-title=\"News\",[DE] Tagesschau FHD\nhttp://h/live/u/p/102.ts\n";
        ChannelModel on;
        on.setNameCleaning(true, {});
        on.setPlaylist(M3uParser::parse(m3u));
        ChannelModel off;
        off.setNameCleaning(false, {});
        off.setPlaylist(M3uParser::parse(m3u));

        QCOMPARE(on.data(on.index(0), ChannelModel::NameRole).toString(), QStringLiteral("CNN"));
        QCOMPARE(off.data(off.index(0), ChannelModel::NameRole).toString(), QStringLiteral("US | CNN HD"));
        // Keys (favorites, hides, locks) and the guide's names don't move with cleaning.
        for (int i = 0; i < 2; ++i) {
            QCOMPARE(on.keyAt(i), off.keyAt(i));
            QCOMPARE(on.originalChannels()[i].name, off.originalChannels()[i].name);
            QCOMPARE(on.originalChannelName(i), off.originalChannelName(i));
        }
        // A word of either name finds it.
        QCOMPARE(on.searchChannels(QStringLiteral("cnn"), 5).size(), 1);
        QCOMPARE(on.searchChannels(QStringLiteral("us"), 5).size(), 1);
        // Switching it off brings the playlist's names back.
        on.setNameCleaning(false, {});
        QCOMPARE(on.data(on.index(0), ChannelModel::NameRole).toString(), QStringLiteral("US | CNN HD"));
        // A rule applies.
        on.setNameCleaning(true, {QStringLiteral("schau")});
        QCOMPARE(on.data(on.index(1), ChannelModel::NameRole).toString(), QStringLiteral("Tages"));
    }

    void clean_names_a_rename_wins()
    {
        QTemporaryDir dir;
        UserLibrary library(dir.path() + QStringLiteral("/library.json"));
        ChannelModel model;
        model.setLibrary(&library);
        model.setNameCleaning(true, {});
        model.setPlaylist(M3uParser::parse(QByteArray("#EXTM3U\n#EXTINF:-1 group-title=\"News\",US | CNN HD\nhttp://h/live/u/p/101.ts\n")));
        QCOMPARE(model.data(model.index(0), ChannelModel::NameRole).toString(), QStringLiteral("CNN"));
        model.renameChannel(0, QStringLiteral("My news"));
        QCOMPARE(model.data(model.index(0), ChannelModel::NameRole).toString(), QStringLiteral("My news"));
        model.setNameCleaning(false, {});
        QCOMPARE(model.data(model.index(0), ChannelModel::NameRole).toString(), QStringLiteral("My news"));
        // Typing the tidied name back is the same as no rename.
        model.setNameCleaning(true, {});
        model.renameChannel(0, QStringLiteral("CNN"));
        QCOMPARE(library.channelName(model.keyAt(0)), QString());
    }

    // 0.9's target is 200,000 channels: tidying them all has to stay quick.
    void clean_names_large_playlist()
    {
        QVector<Channel> list;
        list.reserve(200000);
        for (int i = 0; i < 200000; ++i) {
            Channel c;
            c.name = QStringLiteral("US | Sports Channel %1 %2").arg(i).arg(i % 3 ? "HD" : "FHD");
            c.group = QStringLiteral("Group %1").arg(i % 50);
            list.append(c);
        }
        QElapsedTimer timer;
        timer.start();
        const QVector<QString> out = ChannelNames::cleanAll(list);
        qInfo() << "cleaned 200000 names in" << timer.elapsed() << "ms";
        QCOMPARE(out[1], QStringLiteral("Sports Channel 1"));
        QVERIFY(timer.elapsed() < 5000);
    }

    // A big playlist is tidied on another thread; its names change when that's done.
    void clean_names_big_playlist_in_the_model()
    {
        QByteArray m3u = "#EXTM3U\n";
        for (int i = 0; i < 6000; ++i)
            m3u += "#EXTINF:-1 group-title=\"G\",US | Channel " + QByteArray::number(i) + " HD\nhttp://h/live/u/p/"
                   + QByteArray::number(1000 + i) + ".ts\n";
        ChannelModel model;
        model.setNameCleaning(true, {});
        model.setPlaylist(M3uParser::parse(m3u));
        QTRY_VERIFY_WITH_TIMEOUT(!model.cleaningBusy(), 20000);
        QTRY_COMPARE_WITH_TIMEOUT(model.data(model.index(5), ChannelModel::NameRole).toString(), QStringLiteral("Channel 5"), 5000);
    }

    // ---- Logos from open logo projects ----

    void logos_match_by_guide_id()
    {
        const LogoIndex idx = logoFixture();
        QCOMPARE(idx.find(QStringLiteral("CNN.us"), {}, {}, {}), QStringLiteral("https://img.example/cnn-us.png"));
        // A feed's id is its channel's; the guide id works as well as the playlist's.
        QCOMPARE(idx.find(QStringLiteral("CNN.us@SD"), {}, {}, {}), QStringLiteral("https://img.example/cnn-us.png"));
        QCOMPARE(idx.find({}, QStringLiteral("cnn.br"), {}, {}), QStringLiteral("https://img.example/cnn-br.png"));
        // The channel's own picture, not its HD feed's.
        QCOMPARE(idx.find(QStringLiteral("BBCOne.uk"), {}, {}, {}), QStringLiteral("https://img.example/bbc.png"));
        // SVG is left out; a channel with only that has none.
        QCOMPARE(idx.find(QStringLiteral("Arte.fr"), {}, {}, {}), QString());
    }

    void logos_match_by_name_with_a_country()
    {
        const LogoIndex idx = logoFixture();
        // The country in the name decides between two CNNs.
        QCOMPARE(idx.find({}, {}, QStringLiteral("US | CNN HD"), {}), QStringLiteral("https://img.example/cnn-us.png"));
        QCOMPARE(idx.find({}, {}, QStringLiteral("[BR] CNN"), {}), QStringLiteral("https://img.example/cnn-br.png"));
        // The guide id's country, or a group that is one of them.
        QCOMPARE(idx.find(QStringLiteral("Other.br"), {}, QStringLiteral("CNN"), {}), QStringLiteral("https://img.example/cnn-br.png"));
        QCOMPARE(idx.find({}, {}, QStringLiteral("CNN"), QStringLiteral("US News")), QStringLiteral("https://img.example/cnn-us.png"));
        // Alternative names work (and UK is GB).
        QCOMPARE(idx.find({}, {}, QStringLiteral("UK: BBC 1"), {}), QStringLiteral("https://img.example/bbc.png"));
    }

    void logos_leave_unsure_channels_alone()
    {
        const LogoIndex idx = logoFixture();
        // CNN with no country: two countries have it, so none.
        QCOMPARE(idx.find({}, {}, QStringLiteral("CNN"), {}), QString());
        // Tagged with a country that has none of that name.
        QCOMPARE(idx.find({}, {}, QStringLiteral("DE | CNN"), {}), QString());
        // Only one country has it: no country needed.
        QCOMPARE(idx.find({}, {}, QStringLiteral("Sky News"), {}), QStringLiteral("https://raw.githubusercontent.com/tv-logo/tv-logos/main/countries/united-kingdom/sky-news-uk.png"));
        // Light and dark variants and non-pictures aren't taken.
        QCOMPARE(idx.find({}, {}, QStringLiteral("TF1"), {}), QStringLiteral("https://raw.githubusercontent.com/tv-logo/tv-logos/main/countries/france/tf1-fr.png"));
        QCOMPARE(idx.find({}, {}, QStringLiteral("Unknown Channel"), {}), QString());
    }

    void logos_match_names_after_a_tag_and_international_ones()
    {
        const LogoIndex idx = logoFixture();
        const QString sky = QStringLiteral("https://raw.githubusercontent.com/tv-logo/tv-logos/main/countries/united-kingdom/sky-news-uk.png");
        // A tag the index doesn't know ("Carib-AMP |"): the name after it.
        QCOMPARE(idx.find({}, {}, QStringLiteral("Carib-AMP | Sky News"), {}), sky);
        // The one channel of that name anywhere, tagged with another country.
        QCOMPARE(idx.find({}, {}, QStringLiteral("PT | Sky News"), {}), sky);
        // The tag names the country ("SP-PT").
        QCOMPARE(idx.find({}, {}, QStringLiteral("SP-PT | Sky News HD"), {}), sky);
        // The international picture suits a country that has none of its own, and no country.
        const QString intl = QStringLiteral("https://raw.githubusercontent.com/tv-logo/tv-logos/main/countries/international/euronews-int.png");
        QCOMPARE(idx.find({}, {}, QStringLiteral("DE | Euronews"), {}), intl);
        QCOMPARE(idx.find({}, {}, QStringLiteral("Euronews"), {}), intl);
        QCOMPARE(idx.find({}, {}, QStringLiteral("FR | Euronews"), {}), QStringLiteral("https://raw.githubusercontent.com/tv-logo/tv-logos/main/countries/france/euronews-fr.png"));
        // Still none for two countries' CNN with an unknown tag.
        QCOMPARE(idx.find({}, {}, QStringLiteral("Carib-AMP | CNN"), {}), QString());
    }

    void logos_for_us_local_stations_come_from_their_network()
    {
        const LogoIndex idx = logoFixture();
        const QString abc = QStringLiteral("https://raw.githubusercontent.com/tv-logo/tv-logos/main/countries/united-states/abc-us.png");
        for (const char *name : {"TX | Austin | ABC KVUE", "TX | Beaumont | ABC 12 KBMT", "TX | EL PASO | USA ABC 7 KVIA",
                                 "US: ABC 7 New York", "SC | COLUMBIA | ABC25 WOLO"})
            QCOMPARE(idx.find({}, {}, QString::fromLatin1(name), {}), abc);
        QCOMPARE(idx.find({}, {}, QStringLiteral("ABC 13 Houston"), QStringLiteral("USA Locals")), abc);
        QVERIFY(!idx.find({}, {}, QStringLiteral("NY | FOX 5 WNYW"), {}).isEmpty());
        // Not stations: a network's other channels, another country's ABC, a number with no country.
        for (const char *name : {"US: FOX SPORTS WEST", "AU: ABC KIDS", "AU: ABC ME", "ABC 7", "US: ABC NEWS LIVE"})
            QCOMPARE(idx.find({}, {}, QString::fromLatin1(name), {}), QString());
    }

    void logos_for_game_and_team_channels_come_from_their_league()
    {
        const LogoIndex idx = logoFixture();
        const QString base = QStringLiteral("https://raw.githubusercontent.com/tv-logo/tv-logos/main/countries/united-states/");
        const std::pair<const char *, const char *> cases[] = {
            {"MLB 03", "mlb-network-us.png"},
            {"Brewers vs Rays @ Oct 28 8:00 PM :MLB 01", "mlb-network-us.png"},
            {"MLB | Boston Red Sox", "mlb-network-us.png"},
            {"NBA 51", "nba-tv-us.png"},
            {"WNBA 02", "wnba-league-pass-us.png"},
            {"Revolution vs Charlotte FC @ Dec 12 6:30 PM :MLS 02", "mls-logo-us.png"},
        };
        for (const auto &c : cases)
            QCOMPARE(idx.find({}, {}, QString::fromLatin1(c.first), {}), base + QString::fromLatin1(c.second));
        // Only a slot or team channel: not a programme that mentions the league.
        QCOMPARE(idx.find({}, {}, QStringLiteral("Best of the NBA"), {}), QString());
    }

    void logos_index_keeps_through_a_file()
    {
        LogoIndex idx = logoFixture();
        idx.built = QDateTime::fromSecsSinceEpoch(1700000000);
        const LogoIndex back = LogoIndex::parse(idx.serialize());
        QCOMPARE(back.built, idx.built);
        QCOMPARE(back.size(), idx.size());
        QCOMPARE(back.find({}, {}, QStringLiteral("US | CNN"), {}), idx.find({}, {}, QStringLiteral("US | CNN"), {}));
        QCOMPARE(back.find(QStringLiteral("CNN.us"), {}, {}, {}), QStringLiteral("https://img.example/cnn-us.png"));
        QVERIFY(LogoIndex::parse(QByteArray("not an index")).isEmpty());
    }

    void logos_in_the_model()
    {
        const QByteArray m3u =
            "#EXTM3U\n"
            "#EXTINF:-1 tvg-id=\"CNN.us\" group-title=\"News\",CNN\nhttp://h/live/u/p/101.ts\n"
            "#EXTINF:-1 tvg-id=\"BBCOne.uk\" tvg-logo=\"http://own.example/bbc.png\" group-title=\"UK\",BBC One\nhttp://h/live/u/p/102.ts\n"
            "#EXTINF:-1 group-title=\"Other\",Unknown thing\nhttp://h/live/u/p/103.ts\n";
        const PlaylistResult result = M3uParser::parse(m3u);
        const QByteArray digestBefore = SavedPlaylist::digest(result);

        ChannelModel model;
        model.setPlaylist(result);
        QCOMPARE(model.data(model.index(0), ChannelModel::LogoRole).toString(), QString());
        model.setLogoIndex(std::make_shared<const LogoIndex>(logoFixture()));

        // Found for the channel without one.
        QCOMPARE(model.data(model.index(0), ChannelModel::LogoRole).toString(), QStringLiteral("https://img.example/cnn-us.png"));
        QCOMPARE(model.data(model.index(0), ChannelModel::LogoFallbackRole).toString(), QString());
        // The playlist's own logo stays, with the found one to fall back to.
        QCOMPARE(model.data(model.index(1), ChannelModel::LogoRole).toString(), QStringLiteral("http://own.example/bbc.png"));
        QCOMPARE(model.data(model.index(1), ChannelModel::LogoFallbackRole).toString(), QStringLiteral("https://img.example/bbc.png"));
        // Nothing sure: none.
        QCOMPARE(model.data(model.index(2), ChannelModel::LogoRole).toString(), QString());
        // The playlist, its fingerprint and the channels' keys are as they were.
        QCOMPARE(model.originalChannels()[0].logo, QString());
        QCOMPARE(SavedPlaylist::digest(result), digestBefore);
        ChannelModel plain;
        plain.setPlaylist(result);
        for (int i = 0; i < 3; ++i) QCOMPARE(model.keyAt(i), plain.keyAt(i));

        // Turned off: back to what the playlist gave.
        model.setLogoIndex(nullptr);
        QCOMPARE(model.data(model.index(0), ChannelModel::LogoRole).toString(), QString());
    }

    // Against the real lists, when RELAY_LOGO_DATA names a folder holding iptv-org's
    // channels.json and logos.json and the tv-logos tree.json (a listing of its files
    // from GitHub's API). Reports how many of iptv-org's own channels get the right
    // logo from a decorated name alone. Skipped otherwise: CI needs no network.
    void logos_real_lists_if_given()
    {
        const QString dir = QString::fromLocal8Bit(qgetenv("RELAY_LOGO_DATA"));
        if (dir.isEmpty()) QSKIP("RELAY_LOGO_DATA not set");
        auto read = [&](const char *name) { QFile f(dir + QLatin1Char('/') + QLatin1String(name)); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); };
        const QByteArray channels = read("channels.json"), logos = read("logos.json"), tree = read("tree.json");
        QVERIFY(!channels.isEmpty() && !logos.isEmpty() && !tree.isEmpty());
        QStringList paths;
        for (const QJsonValue &v : QJsonDocument::fromJson(tree).object().value("tree").toArray()) paths << v.toObject().value("path").toString();

        QElapsedTimer timer;
        timer.start();
        LogoIndex idx;
        idx.addTvLogos(paths);
        idx.addIptvOrg(channels, logos);
        idx.built = QDateTime::currentDateTime();
        qInfo() << "index built in" << timer.elapsed() << "ms:" << idx.size() << "entries";
        timer.restart();
        const QByteArray file = idx.serialize();
        const LogoIndex back = LogoIndex::parse(file);
        qInfo() << "file" << file.size() / 1024 << "KB, written and read back in" << timer.elapsed() << "ms";
        QCOMPARE(back.size(), idx.size());

        int total = 0, byId = 0, byName = 0, same = 0, other = 0;
        QStringList wrong;
        for (const QJsonValue &v : QJsonDocument::fromJson(channels).array()) {
            const QJsonObject o = v.toObject();
            const QString id = o.value("id").toString(), name = o.value("name").toString(), cc = o.value("country").toString();
            if (!o.value("closed").isNull() || cc.isEmpty()) continue;
            ++total;
            const QString viaId = idx.find(id, {}, {}, {});
            if (viaId.isEmpty()) continue;
            ++byId;
            // The channel as a playlist writes it: country tag, quality tag, no id.
            const QString viaName = idx.find({}, {}, QStringLiteral("%1 | %2 HD").arg(cc, name), {});
            if (viaName.isEmpty()) continue;
            ++byName;
            if (viaName == viaId) ++same;
            else if (viaName.contains(QLatin1String("tv-logos"))) ++other;   // tv-logos' picture of it, not iptv-org's
            else if (wrong.size() < 12) wrong << QStringLiteral("%1 -> %2").arg(id, viaName);
        }
        qInfo() << "channels" << total << "| with a logo by id" << byId << "| found from the name" << byName
                << "| same picture" << same << "| tv-logos picture" << other
                << "| a different iptv-org picture" << (byName - same - other);
        for (const QString &w : std::as_const(wrong)) qInfo().noquote() << "  differs:" << w;
        QVERIFY(byId > 10000);
    }

    // With RELAY_LOGO_DATA (as above) and RELAY_SAVED_PLAYLIST, a playlist's channels.saved
    // file: how many of its channels get a logo and why the others don't. Names only, no
    // addresses. Skipped otherwise.
    void logos_on_a_saved_playlist_if_given()
    {
        const QString dir = QString::fromLocal8Bit(qgetenv("RELAY_LOGO_DATA"));
        const QString saved = QString::fromLocal8Bit(qgetenv("RELAY_SAVED_PLAYLIST"));
        if (dir.isEmpty() || saved.isEmpty()) QSKIP("RELAY_LOGO_DATA or RELAY_SAVED_PLAYLIST not set");
        auto read = [&](const char *name) { QFile f(dir + QLatin1Char('/') + QLatin1String(name)); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); };
        QStringList paths;
        for (const QJsonValue &v : QJsonDocument::fromJson(read("tree.json")).object().value("tree").toArray()) paths << v.toObject().value("path").toString();
        LogoIndex idx;
        idx.addTvLogos(paths);
        idx.addIptvOrg(read("channels.json"), read("logos.json"));

        // The file starts (after its header) with the source it was saved for.
        QFile f(saved);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray data = f.readAll();
        QDataStream in(data.mid(28));
        in.setVersion(QDataStream::Qt_6_0);
        QByteArray source;
        in >> source;
        PlaylistResult r;
        QVERIFY(SavedPlaylist::read(saved, source, {}, &r));

        int withOwn = 0, filled = 0, byId = 0, noId = 0, ownWithFallback = 0;
        QFile dump(QString::fromLocal8Bit(qgetenv("RELAY_DUMP_LOGOS")));   // a sample of the playlist's own logo addresses, to see how many load
        if (!dump.fileName().isEmpty()) dump.open(QIODevice::WriteOnly);
        QHash<QString, int> why;
        QHash<QString, QStringList> examples;
        for (const Channel &c : std::as_const(r.channels)) {
            if (!c.logo.isEmpty()) {
                ++withOwn;
                if (!idx.find(c.tvgId, c.epgId, c.name, c.group).isEmpty()) ++ownWithFallback;
                if (dump.isOpen() && (withOwn % 40) == 0) dump.write(c.logo.toUtf8() + '\n');
                continue;
            }
            QString reason;
            const QString url = idx.find(c.tvgId, c.epgId, c.name, c.group, &reason);
            if (!url.isEmpty()) { ++filled; continue; }
            if (c.tvgId.isEmpty()) ++noId;
            if (reason.isEmpty()) reason = QStringLiteral("other");
            ++why[reason];
            if (examples[reason].size() < qEnvironmentVariableIntValue("RELAY_EXAMPLES", nullptr) + 14) examples[reason] << c.name;
        }
        qInfo() << "of the own logos, a found one to fall back to for" << ownWithFallback;
        qInfo() << "channels" << r.channels.size() << "| with the playlist's own logo" << withOwn << "| filled" << filled
                << "| still none" << (r.channels.size() - withOwn - filled) << "(of which no guide id" << noId << ")";
        for (auto it = why.constBegin(); it != why.constEnd(); ++it) {
            qInfo().noquote() << "  none because" << it.key() << ":" << it.value();
            qInfo().noquote() << "    e.g." << examples[it.key()].join(QStringLiteral(" / "));
        }
    }

    // Turning either off after a big playlist was tidied (on another thread) crashed
    // the TV: the cleared watcher still said "finished", with nothing in it.
    void turning_off_on_a_big_playlist()
    {
        QByteArray m3u = "#EXTM3U\n";
        for (int i = 0; i < 6000; ++i)
            m3u += "#EXTINF:-1 group-title=\"G\",US | Channel " + QByteArray::number(i) + " HD\nhttp://h/live/u/p/"
                   + QByteArray::number(1000 + i) + ".ts\n";
        ChannelModel model;
        model.setNameCleaning(true, {});
        model.setLogoIndex(std::make_shared<const LogoIndex>(logoFixture()));
        model.setPlaylist(M3uParser::parse(m3u));
        QTRY_VERIFY_WITH_TIMEOUT(!model.cleaningBusy() && !model.logosBusy(), 20000);
        QTest::qWait(100);
        model.setLogoIndex(nullptr);
        model.setNameCleaning(false, {});
        QTest::qWait(200);
        QCOMPARE(model.data(model.index(5), ChannelModel::NameRole).toString(), QStringLiteral("US | Channel 5 HD"));
        // And on again.
        model.setNameCleaning(true, {});
        QTRY_COMPARE_WITH_TIMEOUT(model.data(model.index(5), ChannelModel::NameRole).toString(), QStringLiteral("Channel 5"), 20000);
    }

    void clean_names_settings()
    {
        QSettings().remove("names");
        AppSettings s;
        QVERIFY(s.cleanNames());                 // on until turned off
        s.setNameRules({QStringLiteral(" VIP "), QString(), QStringLiteral("vip"), QStringLiteral("PPV")});
        QCOMPARE(s.nameRules(), QStringList({QStringLiteral("VIP"), QStringLiteral("PPV")}));
        s.setCleanNames(false);
        QVERIFY(!s.cleanNames());
    }

    // The roadmap's very large playlist (200,000 items), timed. Run with RELAY_BIG=1.
    void very_large_playlist_if_asked()
    {
        if (qEnvironmentVariableIsEmpty("RELAY_BIG")) QSKIP("RELAY_BIG=1 times a 200,000-item playlist");
        const char *words[] = {"News", "Sports", "Movie", "Kids", "Music", "Nature", "History", "Comedy", "Drama", "World"};
        QByteArray m3u = "#EXTM3U\n";
        m3u.reserve(40 * 1024 * 1024);
        auto add = [&](const QByteArray &name, const QByteArray &group, const QByteArray &path) {
            m3u += "#EXTINF:-1 tvg-logo=\"http://h/logo.png\" group-title=\"" + group + "\"," + name + "\nhttp://h/" + path + "\n";
        };
        for (int i = 0; i < 100000; ++i)
            add("US | " + QByteArray(words[i % 10]) + " " + words[(i / 10) % 10] + " " + QByteArray::number(i) + " HD",
                "US " + QByteArray(words[i % 7]), "live/u/p/" + QByteArray::number(i) + ".ts");
        for (int i = 0; i < 50000; ++i)
            add(QByteArray(words[i % 10]) + " Story " + QByteArray::number(i) + " (2001)", "Films " + QByteArray(words[i % 9]),
                "movie/u/p/" + QByteArray::number(i) + ".mp4");
        for (int i = 0; i < 50000; ++i)
            add(QByteArray(words[i % 10]) + " Show " + QByteArray::number(i / 20) + " S01 E" + QByteArray::number(i % 20 + 1),
                "Series " + QByteArray(words[i % 8]), "series/u/p/" + QByteArray::number(i) + ".mp4");

        QElapsedTimer clock;
        auto took = [&](const char *what) { const qint64 ms = clock.restart(); qInfo().noquote() << "BIG" << what << ms << "ms"; return ms; };
        clock.start();
        const PlaylistResult r = M3uParser::parse(m3u);
        took("parse");
        QTemporaryDir dir;
        UserLibrary lib(dir.filePath("library.json"));
        ChannelModel model;
        model.setLibrary(&lib);
        model.setNameCleaning(true, {});
        clock.restart();
        model.setPlaylist(r);
        took("channels (screen held)");
        QTRY_VERIFY_WITH_TIMEOUT(!model.cleaningBusy(), 120000);
        took("names cleaned (behind)");
        for (const char *q : {"n", "ne", "news", "sports 4242", "zzzz"}) {
            clock.restart();
            model.searchChannels(QString::fromLatin1(q), 40);
            QVERIFY(took(qPrintable(QStringLiteral("channel search '%1'").arg(q))) < 100);
        }
        // The name tidying that matching to a guide does for every channel (the screen is held).
        clock.restart();
        for (const Channel &c : model.originalChannels()) EpgMatcher::normalize(c.name);
        took("tidying names for the guide (screen held)");
        VodService vod(&lib, dir.filePath("vod"));
        clock.restart();
        vod.setSource(r);
        vod.ensureLoaded();
        took("movies and series (screen held)");
        QTRY_VERIFY_WITH_TIMEOUT(vod.movieCount() > 0, 120000);
        took("movies and series ready");
        for (const char *q : {"n", "news", "zzzz"}) {
            clock.restart();
            vod.search(QString::fromLatin1(q), 20);
            QVERIFY(took(qPrintable(QStringLiteral("movie search '%1'").arg(q))) < 100);
            vod.setFilter(QString::fromLatin1(q));
            QVERIFY(took(qPrintable(QStringLiteral("movie page filter '%1'").arg(q))) < 100);
        }
        vod.setFilter(QString());
        took("filter cleared");
        QProcess mem;
        mem.start(QStringLiteral("powershell"), {"-NoProfile", "-Command",
                  QStringLiteral("(Get-Process -Id %1).PeakWorkingSet64 / 1MB").arg(QCoreApplication::applicationPid())});
        if (mem.waitForFinished(20000)) qInfo().noquote() << "BIG peak memory MB" << mem.readAllStandardOutput().trimmed();
    }

    // ---- Model + controller ----

    // Before a playlist loads, "All channels" is selected and empty (Relay
    // 0.2.1 read past the end of its group lists here and crashed on some PCs).
    void model_before_a_playlist()
    {
        ChannelModel model;
        QCOMPARE(model.currentGroup(), int(ChannelModel::AllGroup));
        QCOMPARE(model.rowCount(), 0);
        QVERIFY(!model.data(model.index(0), ChannelModel::NameRole).isValid());
        QCOMPARE(model.globalIndexAt(0), -1);
        QCOMPARE(model.rowOf(0), -1);
        QCOMPARE(model.findByNumber(1), -1);
        for (int g = 0; g < 3; ++g) model.setCurrentGroup(g);
        QCOMPARE(model.rowCount(), 0);
    }

    void model_groups_and_zapping()
    {
        ChannelModel model;
        model.setPlaylist(M3uParser::parse(sample()));
        // Favorites, "All channels", then groups in order of appearance.
        QCOMPARE(model.groups().size(), 5);
        QCOMPARE(model.groupName(3), QStringLiteral("News"));
        QCOMPARE(model.currentGroup(), int(ChannelModel::AllGroup));
        QCOMPARE(model.count(), 4);

        model.setCurrentGroup(4);   // Sports
        QCOMPARE(model.count(), 2);
        QCOMPARE(model.globalIndexAt(0), 1);
        QCOMPARE(model.rowOf(0), -1);

        // Zapping wraps inside the group.
        QCOMPARE(model.step(1, +1, 4), 3);
        QCOMPARE(model.step(3, +1, 4), 1);
        QCOMPARE(model.step(1, -1, 4), 3);
        QCOMPARE(model.findByNumber(4), 3);
    }

    void controller_number_entry_and_previous()
    {
        ChannelModel model;
        AppSettings settings;
        settings.saveM3u(QStringLiteral("http://test/list.m3u"));   // a playlist to remember the channel in
        model.setPlaylist(M3uParser::parse(sample()));
        PlayerController player(&model, &settings);
        QSignalSpy plays(&player, &PlayerController::playRequested);
        QSignalSpy missing(&player, &PlayerController::numberNotFound);

        player.restoreAfterLoad();
        QCOMPARE(player.currentIndex(), 0);
        QVERIFY(!player.hasPrevious());

        player.tune(1, 4);          // Sports One, picked from the Sports group
        player.channelUp();         // stays in Sports -> Sports Two (index 3)
        QCOMPARE(player.currentIndex(), 3);
        player.previousChannel();
        QCOMPARE(player.currentIndex(), 1);

        player.typeDigit(3);
        QCOMPARE(player.pendingNumber(), QStringLiteral("3"));
        player.commitNumber();
        QCOMPARE(player.currentIndex(), 2);

        player.typeDigit(9);
        player.typeDigit(9);
        player.commitNumber();
        QCOMPARE(missing.count(), 1);
        QCOMPARE(player.currentIndex(), 2);
        QCOMPARE(plays.count(), 5);

        // Last channel is remembered across loads.
        PlayerController again(&model, &settings);
        again.restoreAfterLoad();
        QCOMPARE(again.currentIndex(), 2);
    }

    // Closing Relay while watching from a group (a category, a Favorites list) and opening it again
    // puts you on that channel in that group, not in All channels.
    // Relay's own words in a profile's display language: the system's until changed, one of the
    // languages the roadmap names, Arabic reading right to left, and each profile its own.
    void display_language()
    {
        using T = Translations;
        QCOMPARE(T::supported(), (QStringList{"en", "es", "pt", "fr", "de", "tr", "ar"}));
        QCOMPARE(T::resolve(QStringLiteral("es")), QStringLiteral("es"));
        QCOMPARE(T::resolve(QStringLiteral(" AR ")), QStringLiteral("ar"));
        QCOMPARE(T::resolve(QString(), QLocale(QLocale::Portuguese, QLocale::Brazil)), QStringLiteral("pt"));   // "" is the system's
        QCOMPARE(T::resolve(QStringLiteral("xx"), QLocale(QLocale::French, QLocale::Canada)), QStringLiteral("fr"));
        QCOMPARE(T::resolve(QString(), QLocale(QLocale::Japanese)), QStringLiteral("en"));              // none of ours: as written
        QVERIFY(T::isRtl(QStringLiteral("ar")));
        QVERIFY(!T::isRtl(QStringLiteral("es")));
        QCOMPARE(T::nativeName(QStringLiteral("tr")), QString::fromUtf8("Türkçe"));
        Translations t;
        QSignalSpy changed(&t, &Translations::changed);
        t.apply(QStringLiteral("en"));
        QCOMPARE(changed.size(), 0);                    // nothing to change
        QCOMPARE(t.languages().size(), 7);
        // Each profile has its own.
        QSettings().remove(QStringLiteral("profiles"));
        QSettings().remove(QStringLiteral("player"));
        Profiles profiles;
        AppSettings settings;
        const QString other = profiles.add(QStringLiteral("Other"), false);
        QCOMPARE(settings.displayLanguage(), QString());
        settings.setDisplayLanguage(QStringLiteral(" ES "));
        QCOMPARE(settings.displayLanguage(), QStringLiteral("es"));
        settings.setDisplayLanguage(QStringLiteral("klingon"));
        QCOMPARE(settings.displayLanguage(), QString());   // not one of ours: the system's
        settings.setDisplayLanguage(QStringLiteral("ar"));
        QCOMPARE(settings.profileValue(other, QStringLiteral("displayLanguage")).toString(), QString());
        QSettings().remove(QStringLiteral("profiles"));
        QSettings().remove(QStringLiteral("player"));
    }

    void last_channel_comes_back_in_its_group()
    {
        AppSettings settings;
        settings.saveM3u(QStringLiteral("http://test/list.m3u"));
        {
            ChannelModel model;
            model.setPlaylist(M3uParser::parse(sample()));
            PlayerController player(&model, &settings);
            player.restoreAfterLoad();
            player.tune(1, 4);                                   // Sports One, from the Sports group
        }
        ChannelModel model;
        model.setPlaylist(M3uParser::parse(sample()));
        QCOMPARE(model.currentGroup(), int(ChannelModel::AllGroup));
        PlayerController again(&model, &settings);
        again.restoreAfterLoad();
        QCOMPARE(again.currentIndex(), 1);
        QCOMPARE(again.zapGroup(), 4);                            // zapping stays in Sports
        QCOMPARE(model.currentGroup(), 4);                        // and the list opens on it
        again.channelUp();
        QCOMPARE(again.currentIndex(), 3);
        // A channel picked from All channels comes back in All channels.
        again.tune(2, int(ChannelModel::AllGroup));
        ChannelModel model2;
        model2.setPlaylist(M3uParser::parse(sample()));
        PlayerController third(&model2, &settings);
        third.restoreAfterLoad();
        QCOMPARE(third.currentIndex(), 2);
        QCOMPARE(model2.currentGroup(), int(ChannelModel::AllGroup));
        settings.clearSource();
    }

    void channel_keys()
    {
        Channel a; a.url = QStringLiteral("http://h:80/user/pass/12345");
        Channel b; b.url = QStringLiteral("http://other-domain:8080/live/user/newpass/12345.ts");
        Channel c; c.url = QStringLiteral("http://cdn.example/news/index.m3u8");
        QCOMPARE(ChannelModel::channelKey(a), QStringLiteral("s:12345"));
        QCOMPARE(ChannelModel::channelKey(b), ChannelModel::channelKey(a));   // survives domain/password changes
        QCOMPARE(ChannelModel::channelKey(c), QStringLiteral("u:http://cdn.example/news/index.m3u8"));
    }

    void favorites_and_hiding()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("library.json"));
        {
            UserLibrary library(path);
            ChannelModel model;
            model.setLibrary(&library);
            model.setPlaylist(M3uParser::parse(sample()));
            AppSettings settings;
            PlayerController player(&model, &settings);

            QCOMPARE(model.toggleFavorite(3), true);   // Sports Two
            QCOMPARE(model.toggleFavorite(0), true);   // News One
            model.setCurrentGroup(ChannelModel::FavoritesGroup);
            QCOMPARE(model.count(), 2);
            QCOMPARE(model.globalIndexAt(0), 3);       // order added
            QVERIFY(model.isFavorite(3));

            // Zapping inside Favorites survives a group being hidden (indexes shift).
            player.tune(3, ChannelModel::FavoritesGroup);
            model.hideGroup(QStringLiteral("News"));
            QCOMPARE(model.groupIndex(QStringLiteral("News")), -1);
            QCOMPARE(model.groupIndex(QStringLiteral("Sports")), 3);
            QCOMPARE(model.count(), 2);                // favorites still listed
            player.channelUp();
            QCOMPARE(player.currentIndex(), 0);        // News One, via Favorites

            // Hidden group's channels leave All channels and number entry.
            model.setCurrentGroup(ChannelModel::AllGroup);
            QCOMPARE(model.count(), 2);
            QCOMPARE(model.findByNumber(1), -1);
            QCOMPARE(model.hiddenGroupsList().size(), 1);

            // Hiding a channel removes it from favorites too.
            model.hideChannel(3);
            QCOMPARE(model.count(), 1);
            QVERIFY(!model.isFavorite(3));
            QCOMPARE(model.hiddenChannelsList().size(), 1);
            library.saveNow();
        }
        {
            // Everything comes back after a restart / playlist refresh.
            UserLibrary library(path);
            ChannelModel model;
            model.setLibrary(&library);
            model.setPlaylist(M3uParser::parse(sample()));
            QCOMPARE(model.groupIndex(QStringLiteral("News")), -1);
            QCOMPARE(model.count(), 1);                // All channels: Sports One
            QVERIFY(model.isFavorite(0));
            QVERIFY(!model.isFavorite(3));

            model.unhideGroup(QStringLiteral("News"));
            model.unhideChannel(model.hiddenChannelsList().first().toMap().value("key").toString());
            QCOMPARE(model.count(), 4);
            QCOMPARE(model.groupIndex(QStringLiteral("News")), 3);
        }
    }

    // The channel editor: many changes at once, hidden channels listed, sent as one.
    // The phone editor's groups: unticked ones hidden, ticked again, and put in another order.
    void channel_editor_groups()
    {
        QTemporaryDir dir;
        UserLibrary library(dir.filePath(QStringLiteral("library.json")));
        ChannelModel model;
        model.setLibrary(&library);
        model.setPlaylist(M3uParser::parse(sample()));
        auto names = [&] {
            QStringList out;
            for (const QJsonValue &v : model.editorGroups().value("groups").toArray()) out << v.toObject().value("name").toString();
            return out;
        };
        const QStringList before = names();
        QVERIFY(before.size() >= 2);
        QStringList turned = before;
        turned.move(turned.size() - 1, 0);
        const auto done = model.editorApply(QJsonObject{{"hideGroups", QJsonArray{before.first(), "no such group"}},
                                                        {"groupOrder", QJsonArray::fromStringList(turned)}});
        QCOMPARE(done.value("groupsHidden").toInt(), 1);
        QCOMPARE(names(), turned);
        QVERIFY(library.isGroupHidden(before.first()));
        QCOMPARE(model.groupIndex(before.first()), -1);       // gone from the group list
        model.editorApply(QJsonObject{{"showGroups", QJsonArray{before.first()}}});
        QVERIFY(!library.isGroupHidden(before.first()));
        QVERIFY(model.groupIndex(turned.first()) < model.groupIndex(turned.last()));   // the list shows the new order
    }

    // A 10,000-channel playlist, raw (messy names, many countries, copies in other qualities), goes
    // from loading to tidy (countries dropped, copies hidden, the editor listing the rest) in moments.
    void ten_thousand_channels_raw_to_tidy()
    {
        QByteArray m3u = "#EXTM3U\n";
        const char *codes[] = {"US", "DE", "FR", "UK", "ES"};
        for (int i = 0; i < 10000; ++i) {
            m3u += QStringLiteral("#EXTINF:-1 tvg-id=\"c%1\" group-title=\"%2 | Group %3\",%2 | Channel %4 %5\nhttp://x.invalid/%1.ts\n")
                       .arg(i).arg(QLatin1String(codes[(i / 2) % 5])).arg(i % 25).arg(i / 2).arg(i % 2 ? "FHD" : "HD").toUtf8();
        }
        QElapsedTimer clock;
        clock.start();
        QTemporaryDir dir;
        UserLibrary library(dir.filePath(QStringLiteral("library.json")));
        ChannelModel model;
        model.setLibrary(&library);
        model.setPlaylist(M3uParser::parse(m3u));
        AppSettings settings;
        SetupTour tour(&model, &settings);
        tour.begin();
        QTRY_VERIFY_WITH_TIMEOUT(tour.ready(), 60000);
        for (const QString code : {QStringLiteral("de"), QStringLiteral("fr"), QStringLiteral("es")}) tour.setKeep(code, false);
        tour.setHideDuplicates(true);
        const int hidden = tour.apply();
        const qint64 ms = clock.elapsed();
        qInfo() << "Tour: 10000 channels from raw to tidy in" << ms << "ms; hid" << hidden;
        QVERIFY(hidden > 6000);                                            // three countries, and the copies in the rest
        QVERIFY(model.editorGroups().value("channelCount").toInt() == 10000);
        QVERIFY(ms < 300000);                                              // under five minutes (it takes seconds)
    }

    void channel_editor_changes_many()
    {
        QTemporaryDir dir;
        UserLibrary library(dir.filePath(QStringLiteral("library.json")));
        ChannelModel model;
        model.setLibrary(&library);
        model.setPlaylist(M3uParser::parse(sample()));
        const int all = model.editorGroups().value("channelCount").toInt();
        QVERIFY(all >= 4);
        QCOMPARE(model.editorChannels({}, {}, false, 0, 500).value("total").toInt(), all);
        QCOMPARE(model.editorChannels({}, {}, false, 0, 2).value("rows").toArray().size(), 2);   // a page
        QVERIFY(model.editorChannels({}, QStringLiteral("zzzz-nothing"), false, 0, 50).value("total").toInt() == 0);
        const QString first = model.editorChannels({}, {}, false, 0, 1).value("rows").toArray().first().toObject().value("name").toString();

        const auto done = model.editorApply(QJsonObject{{"hide", QJsonArray{0, 1}}, {"rename", QJsonArray{QJsonObject{{"i", 2}, {"name", "  Renamed   here "}}}},
                                                        {"list", QJsonObject{{"newName", "Mine"}, {"add", QJsonArray{2, 3}}}}});
        QCOMPARE(done.value("hidden").toInt(), 2);
        QCOMPARE(done.value("renamed").toInt(), 1);
        QCOMPARE(done.value("added").toInt(), 2);
        QCOMPARE(model.hiddenChannelsList().size(), 2);                       // what the tour hides shows here too
        const auto hiddenOnly = model.editorChannels({}, {}, true, 0, 50);
        QCOMPARE(hiddenOnly.value("total").toInt(), 2);
        QVERIFY(hiddenOnly.value("rows").toArray().first().toObject().value("hidden").toBool());
        QCOMPARE(model.originalChannelName(2) == model.editorChannels({}, {}, false, 2, 1).value("rows").toArray().first().toObject().value("original").toString(), true);
        QCOMPARE(model.editorChannels({}, QStringLiteral("renamed here"), false, 0, 50).value("total").toInt(), 1);
        QCOMPARE(model.editorGroups().value("lists").toArray().size(), 1);
        QCOMPARE(model.editorGroups().value("hiddenCount").toInt(), 2);

        const auto back = model.editorApply(QJsonObject{{"unhide", QJsonArray{0, 1}}, {"rename", QJsonArray{QJsonObject{{"i", 2}, {"name", ""}}}}});
        QCOMPARE(back.value("shown").toInt(), 2);
        QCOMPARE(model.hiddenChannelsList().size(), 0);
        QVERIFY(model.editorChannels({}, QStringLiteral("renamed here"), false, 0, 50).value("total").toInt() == 0);
        QVERIFY(!first.isEmpty());
        QVERIFY(model.editorApply(QJsonObject{{"hide", QJsonArray{-5, 99999}}}).value("hidden").toInt() == 0);   // nonsense is ignored

        // Move: the ticked channels together to the top of their group, or after a chosen channel.
        const QString group = model.editorChannels({}, {}, false, 0, 1).value("rows").toArray().first().toObject().value("group").toString();
        auto order = [&](const QString &g) {
            QStringList names;
            for (const QJsonValue &v : model.editorChannels(g, {}, false, 0, 500).value("rows").toArray()) names << v.toObject().value("name").toString();
            return names;
        };
        const QStringList before = order(group);
        if (before.size() >= 3) {
            const auto rows = model.editorChannels(group, {}, false, 0, 500).value("rows").toArray();
            const int last = rows.last().toObject().value("i").toInt();
            const auto r = model.editorApply(QJsonObject{{"move", QJsonObject{{"group", group}, {"channels", QJsonArray{last}}, {"after", -1}}}});
            QCOMPARE(r.value("moved").toInt(), 1);
            QCOMPARE(order(group).first(), before.last());                              // to the top
            QCOMPARE(order(group).size(), before.size());
            const int first = model.editorChannels(group, {}, false, 0, 500).value("rows").toArray().at(1).toObject().value("i").toInt();
            model.editorApply(QJsonObject{{"moves", QJsonArray{QJsonObject{{"group", group}, {"channels", QJsonArray{last}}, {"after", first}}}}});
            QCOMPARE(order(group).at(2), before.last());                                // after the chosen channel
        }
        // In a list, in the list's own order.
        const QString listId = model.editorGroups().value("lists").toArray().first().toObject().value("id").toString();
        QVERIFY(!listId.isEmpty());
        const QStringList inList = order(listId);
        QCOMPARE(inList.size(), 2);
        const int second = model.editorChannels(listId, {}, false, 0, 10).value("rows").toArray().at(1).toObject().value("i").toInt();
        QCOMPARE(model.editorApply(QJsonObject{{"move", QJsonObject{{"group", listId}, {"channels", QJsonArray{second}}, {"after", -1}}}}).value("moved").toInt(), 1);
        QCOMPARE(order(listId).first(), inList.last());
    }

    // Two profiles keep their own favourites; a kids profile sees only its groups.
    void profiles()
    {
        QSettings().remove(QStringLiteral("profiles"));
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("library.json"));
        const QString pl = QStringLiteral("pl");
        UserLibrary library(path);
        Profiles profiles;
        ChannelModel model;
        model.setLibrary(&library);
        model.setGroupFilter([&](const QString &g) { return profiles.groupAllowed(pl, g); });
        model.setPlaylist(M3uParser::parse(sample()));
        QVERIFY(!profiles.ask());
        QCOMPARE(model.toggleFavorite(0), true);              // News One, the main profile's

        const QString kid = profiles.add(QStringLiteral("Kid"), true);
        QVERIFY(!kid.isEmpty());
        QVERIFY(profiles.add(QStringLiteral("kid"), false).isEmpty());   // taken
        QVERIFY(profiles.ask());
        QVERIFY(!profiles.remove(QStringLiteral("main")));

        auto switchTo = [&](const QString &id) {
            profiles.switchTo(id);
            library.setProfile(Profiles::fileSuffix(id));
            model.reloadLibrary();
            model.setCurrentGroup(ChannelModel::AllGroup);
        };
        switchTo(kid);
        QVERIFY(profiles.kids());
        QCOMPARE(model.count(), 0);                            // nothing chosen for it yet
        profiles.setAllowed(kid, pl, QStringLiteral("g:Sports"), true);
        switchTo(kid);
        model.reloadLibrary();
        model.setCurrentGroup(ChannelModel::AllGroup);
        QCOMPARE(model.count(), 2);
        QCOMPARE(model.groupIndex(QStringLiteral("News")), -1);
        QVERIFY(model.groupIndex(QStringLiteral("Sports")) > 0);
        QCOMPARE(model.findByNumber(1), -1);
        QVERIFY(!model.isFavorite(0));
        QCOMPARE(model.toggleFavorite(3), true);              // Sports Two, the kid's
        // With no age limit chosen (a kids profile from before), the ticks alone.
        profiles.setLimit(kid, -1);
        QVERIFY(!profiles.vodCategoryAllowed(pl, 0, QStringLiteral("5")));
        profiles.setAllowed(kid, pl, QStringLiteral("v0:5"), true);
        QVERIFY(profiles.vodCategoryAllowed(pl, 0, QStringLiteral("5")));
        QVERIFY(!profiles.vodCategoryAllowed(pl, 1, QStringLiteral("5")));
        library.saveNow();
        QVERIFY(QFile::exists(dir.filePath(QStringLiteral("library.%1.json").arg(kid))));

        switchTo(QStringLiteral("main"));
        QVERIFY(!profiles.kids());
        QCOMPARE(model.count(), 4);
        QVERIFY(model.isFavorite(0));
        QVERIFY(!model.isFavorite(3));

        const QString sam = profiles.add(QStringLiteral("Sam"), false);
        QVERIFY(profiles.setPin(sam, QStringLiteral("1234")));
        QVERIFY(profiles.hasPin(sam));
        QVERIFY(profiles.checkPin(sam, QStringLiteral("1234")));
        QVERIFY(!profiles.checkPin(sam, QStringLiteral("9999")));
        library.saveNow();
        {
            // After a restart each still has their own.
            UserLibrary again(path);
            QCOMPARE(again.favorites(), QStringList{model.keyAt(0)});
            again.setProfile(Profiles::fileSuffix(kid));
            QCOMPARE(again.favorites(), QStringList{model.keyAt(3)});
            again.setProfile(Profiles::fileSuffix(sam));
            QVERIFY(again.favorites().isEmpty());
        }
        QVERIFY(profiles.remove(kid));
        QVERIFY(!profiles.ids().contains(kid));
        QSettings().remove(QStringLiteral("profiles"));
    }

    // What a profile hides is its own; a kids profile goes by the main one's.
    void each_profile_hides_its_own()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        UserLibrary library(dir.filePath(QStringLiteral("library.json")));
        library.setGroupHidden(QStringLiteral("Adult"), true);

        library.setProfile(QStringLiteral(".p1"));
        QVERIFY(library.isGroupHidden(QStringLiteral("Adult")));      // starts as a copy
        library.setGroupHidden(QStringLiteral("Adult"), false);
        library.setChannelHidden(QStringLiteral("k1"), true, QStringLiteral("One"));

        library.setProfile(QString());
        QVERIFY(library.isGroupHidden(QStringLiteral("Adult")));
        QVERIFY(!library.isChannelHidden(QStringLiteral("k1")));
        library.setGroupHidden(QStringLiteral("News"), true);

        library.setProfile(QStringLiteral(".p1"));
        QVERIFY(!library.isGroupHidden(QStringLiteral("News")));      // hidden later: not theirs
        QVERIFY(!library.isGroupHidden(QStringLiteral("Adult")));
        QVERIFY(library.isChannelHidden(QStringLiteral("k1")));

        library.setChannelHidden(QStringLiteral("k1"), false);        // nothing left hidden
        library.setProfile(QString());
        library.setProfile(QStringLiteral(".p1"));                    // still its own, no new copy
        QVERIFY(!library.isGroupHidden(QStringLiteral("News")));
        QVERIFY(!library.isChannelHidden(QStringLiteral("k1")));

        library.setProfile(QStringLiteral(".p2"), false);             // a kids profile
        QVERIFY(library.isGroupHidden(QStringLiteral("News")));
        QVERIFY(library.isGroupHidden(QStringLiteral("Adult")));
        QVERIFY(!library.isChannelHidden(QStringLiteral("k1")));
        library.setChannelHidden(QStringLiteral("k2"), true);         // not theirs to do
        library.setGroupHidden(QStringLiteral("News"), false);
        QVERIFY(!library.isChannelHidden(QStringLiteral("k2")));
        library.setProfile(QString());
        QVERIFY(library.isGroupHidden(QStringLiteral("News")));
        QVERIFY(!library.isChannelHidden(QStringLiteral("k2")));
    }

    // The age ratings are saved by adding keys in sorted order, which is only
    // quick if a QJsonObject keeps them in that order (each goes on the end).
    void a_big_json_object_is_built_in_order()
    {
        QStringList keys{"b", "aa", "a|1999", QString::fromUtf8("\xc3\xa9|2001"),
                         QString::fromUtf8("\xe6\x98\xa0|2001"), QStringLiteral("0|tmdb:5|")};
        for (int i = 0; i < 150000; ++i) keys.append(QStringLiteral("0|title %1|2000").arg(i));
        keys.sort();
        QElapsedTimer t;
        t.start();
        QJsonObject o;
        for (const QString &k : std::as_const(keys)) o.insert(k, 7);
        qInfo() << "150,000 keys in order:" << t.elapsed() << "ms";
        QCOMPARE(o.keys(), keys);
    }

    // Every profile gets a picture of its own from the set, and keeps it.
    void profile_pictures()
    {
        QSettings().remove(QStringLiteral("profiles"));
        QCOMPARE(ProfilePictures::families().size(), 8);
        QCOMPARE(ProfilePictures::pictures().size(), 68);
        // Every listed file is in the build, and rounds to the size asked for.
        ProfilePictureProvider provider;
        for (const QVariant &v : ProfilePictures::pictures()) {
            const QString id = v.toMap().value(QStringLiteral("id")).toString();
            const QImage img = provider.requestImage(id + QStringLiteral("/16"), nullptr, QSize(96, 96));
            QVERIFY2(img.size() == QSize(96, 96), qPrintable(id));
            QCOMPARE(qAlpha(img.pixel(0, 0)), 0);
            QCOMPARE(qAlpha(img.pixel(48, 48)), 255);
        }
        QString first;
        {
            Profiles profiles;
            first = profiles.picture(QStringLiteral("main"));
            QVERIFY(ProfilePictures::known(first));
            QVERIFY(!profiles.named());
            const QString a = profiles.add(QStringLiteral("A"), false), b = profiles.add(QStringLiteral("B"), false);
            QCOMPARE(QSet<QString>({first, profiles.picture(a), profiles.picture(b)}).size(), 3);
            QVERIFY(!profiles.setPicture(a, QStringLiteral("no-such")));
            QVERIFY(profiles.setPicture(a, QStringLiteral("unicorn")));
        }
        Profiles again;
        QCOMPARE(again.picture(QStringLiteral("main")), first);
        QCOMPARE(again.picture(again.ids().at(1)), QStringLiteral("unicorn"));
        QSettings().remove(QStringLiteral("profiles"));
    }

    // Kids experience: a kids profile's own switch, on from the start.
    void kids_experience_switch()
    {
        QSettings().remove(QStringLiteral("profiles"));
        Profiles profiles;
        const QString kid = profiles.add(QStringLiteral("Mo"), true);
        const QString grown = profiles.add(QStringLiteral("Sam"), false);
        QVERIFY(profiles.experience(kid));
        QVERIFY(!profiles.experience(grown));
        QVERIFY(!profiles.experience(QStringLiteral("main")));
        QSignalSpy look(&profiles, &Profiles::lookChanged);
        profiles.setExperience(grown, true);      // only a kids profile's
        QVERIFY(!profiles.experience(grown));
        profiles.switchTo(kid);
        QVERIFY(profiles.kidsLook());
        profiles.setExperience(kid, false);
        QVERIFY(!profiles.kidsLook());
        QCOMPARE(look.count(), 2);
        QCOMPARE(profiles.limit(kid), 7);         // the limit is its own
        QSettings().remove(QStringLiteral("profiles"));
    }

    // The villains are never offered or given to a kids profile.
    void kids_profiles_have_no_villains()
    {
        QSettings().remove(QStringLiteral("profiles"));
        QVERIFY(ProfilePictures::known(QStringLiteral("vampire")));
        QVERIFY(!ProfilePictures::forKids(QStringLiteral("vampire")));
        QVERIFY(ProfilePictures::forKids(QStringLiteral("unicorn")));
        Profiles profiles;
        const QString kid = profiles.add(QStringLiteral("Kid"), true);
        QVERIFY(ProfilePictures::forKids(profiles.picture(kid)));
        QVERIFY(!profiles.setPicture(kid, QStringLiteral("vampire")));
        QVERIFY(ProfilePictures::forKids(profiles.picture(kid)));
        QVERIFY(profiles.setPicture(QStringLiteral("main"), QStringLiteral("vampire")));
        // More kids profiles than there are pictures for them: still no villain.
        for (int i = 0; i < 60; ++i) {
            const QString id = profiles.add(QStringLiteral("Kid %1").arg(i), true);
            QVERIFY2(ProfilePictures::forKids(profiles.picture(id)), qPrintable(profiles.picture(id)));
        }
        // A profile made a kids profile while it has a villain gets another.
        const QString grown = profiles.add(QStringLiteral("Grown"), false);
        QVERIFY(profiles.setPicture(grown, QStringLiteral("witch")));
        QSettings().setValue(QStringLiteral("profiles/%1/kids").arg(grown), true);
        Profiles again;
        QVERIFY(ProfilePictures::forKids(again.picture(grown)));
        QCOMPARE(again.picture(QStringLiteral("main")), QStringLiteral("vampire"));
        QSettings().remove(QStringLiteral("profiles"));
    }

    // Sound, subtitles and autoplay are each profile's own, and travel with it.
    void launch_links()
    {
        using L = LaunchLink;
        const auto is = [](const QString &arg, const char *action, const char *text = "") {
            const L::Link l = L::parse(arg);
            return l.action == QLatin1String(action) && l.text == QLatin1String(text);
        };
        QVERIFY(is("relay://guide", "guide"));
        QVERIFY(is("RELAY://Guide", "guide"));
        QVERIFY(is("relay:guide", "guide"));
        QVERIFY(is("relay:///movies", "movies"));
        QVERIFY(is("relay://series", "movies"));
        QVERIFY(is("relay://home", "home"));
        QVERIFY(is("relay://favorites/", "favorites"));
        QVERIFY(is("relay://settings", "settings"));
        QVERIFY(is("relay://search", "search"));
        QVERIFY(is("relay://search?q=the%20news", "search", "the news"));
        QVERIFY(is("relay://search/world cup", "search", "world cup"));
        QVERIFY(is("relay://channel/5", "channel", "5"));
        QVERIFY(is("relay://channel?number=12", "channel", "12"));
        QVERIFY(is("relay://channel/BBC%20One", "channel", "BBC One"));
        // Words only where they mean something.
        QVERIFY(is("relay://guide?q=ignored", "guide"));
        // Not ours, or nothing to go to.
        QVERIFY(!L::parse("http://guide").valid());
        QVERIFY(!L::parse("relay://").valid());
        QVERIFY(!L::parse("relay://nonsense").valid());
        QVERIFY(!L::parse("relay://channel").valid());
        QVERIFY(!L::parse("--fullscreen").valid());
        QVERIFY(!L::parse("").valid());
        QCOMPARE(L::parse("relay://search?q=" + QString(500, QLatin1Char('a'))).text.size(), 200);
        // The TV's launch parameters.
        QVERIFY(is("{\"link\":\"relay://guide\"}", "guide"));
        QVERIFY(is("{\"reason\":\"x\",\"parameters\":{\"link\":\"relay://search?q=news\"}}", "search", "news"));
        QVERIFY(is("{\"action\":\"search\",\"text\":\"news\"}", "search", "news"));
        QVERIFY(is("{\"action\":\"channel\",\"text\":7}", "channel", "7"));
        QVERIFY(is("{\"action\":\"movies\"}", "movies"));
        QVERIFY(!L::parse("{\"action\":\"reboot\"}").valid());
        QVERIFY(!L::parse("{\"@system_native_app\":true}").valid());
        QVERIFY(!L::parse("{broken").valid());
        // A running Relay hears a second one.
        L::setServerNameForTests(QStringLiteral("RelayLaunchLinksTest%1").arg(QCoreApplication::applicationPid()));
        LaunchLink first;
        QVERIFY(first.listen());
        QSignalSpy heard(&first, &LaunchLink::requested);
        // Another program does the telling, so it runs apart from this one's event loop.
        bool told = false;
        std::thread teller([&] { told = L::forward("relay://search?q=news"); });
        QVERIFY(heard.wait(3000));
        teller.join();
        QVERIFY(told);
        QCOMPARE(heard.at(0).at(0).toString(), QStringLiteral("search"));
        QCOMPARE(heard.at(0).at(1).toString(), QStringLiteral("news"));
        std::thread other([&] { L::forward("not a link"); });   // arrives, and is ignored
        QTest::qWait(300);
        other.join();
        QCOMPARE(heard.size(), 1);
    }

    void profile_settings()
    {
        QSettings().remove(QStringLiteral("profiles"));
        QSettings().remove(QStringLiteral("player"));
        QSettings().remove(QStringLiteral("vod/autoplayTrailers"));
        // A Relay from before: the profiles it had keep what was everyone's.
        QSettings().setValue(QStringLiteral("profiles/order"), QStringList{QStringLiteral("p111111")});
        QSettings().setValue(QStringLiteral("profiles/p111111/name"), QStringLiteral("Old"));
        QSettings().setValue(QStringLiteral("player/subtitleLanguage"), QStringLiteral("es"));
        {
            Profiles profiles;
            AppSettings settings;
            QCOMPARE(settings.subtitleLanguage(), QStringLiteral("es"));
            settings.setProfileSuffix(QStringLiteral(".p111111"));
            QCOMPARE(settings.subtitleLanguage(), QStringLiteral("es"));
            // Changing one leaves the other's alone, both ways.
            QSignalSpy changed(&settings, &AppSettings::profileOptionsChanged);
            settings.setSubtitleLanguage(QStringLiteral("fr"));
            settings.setAutoplayNext(false);
            settings.setSubtitleSize(9);
            settings.setSecondSubtitleLanguage(QStringLiteral(" FI "));
            QCOMPARE(changed.size(), 4);
            QCOMPARE(settings.secondSubtitleLanguage(), QStringLiteral("fi"));
            QCOMPARE(settings.subtitleSize(), 3);
            settings.setProfileSuffix(QString());
            QCOMPARE(settings.subtitleLanguage(), QStringLiteral("es"));
            QVERIFY(settings.autoplayNext());
            QCOMPARE(settings.subtitleSize(), 1);
            QCOMPARE(settings.secondSubtitleLanguage(), QString());   // the other profile has none
            settings.setAudioLanguage(QStringLiteral("de"));
            // A new profile starts at Relay's defaults, not the main one's choices.
            const QString fresh = profiles.add(QStringLiteral("Fresh"), false);
            QCOMPARE(settings.profileValue(fresh, QStringLiteral("subtitleLanguage")).toString(), QString());
            // Another Relay gets them with the profile, held to what they can be.
            QJsonArray there = profiles.shareable();
            QJsonObject old = there.at(1).toObject();
            QJsonObject set = old.value(QStringLiteral("settings")).toObject();
            QCOMPARE(set.value(QStringLiteral("subtitleLanguage")).toString(), QStringLiteral("fr"));
            set.insert(QStringLiteral("dialogueBoost"), 40);
            set.insert(QStringLiteral("pin"), QStringLiteral("x"));
            old.insert(QStringLiteral("settings"), set);
            there.replace(1, old);
            QSettings().remove(QStringLiteral("profiles"));
            QSettings().remove(QStringLiteral("player"));
            Profiles here;
            here.heard(QStringLiteral("tv"), there);
            here.addElsewhere();
            const QString id = here.ids().at(1);
            QCOMPARE(here.name(id), QStringLiteral("Old"));
            QCOMPARE(settings.profileValue(id, QStringLiteral("subtitleLanguage")).toString(), QStringLiteral("fr"));
            QCOMPARE(settings.profileValue(id, QStringLiteral("autoplayNext")).toBool(), false);
            QCOMPARE(settings.profileValue(id, QStringLiteral("dialogueBoost")).toInt(), 2);
            QVERIFY(!here.hasPin(id));
            // The look is each profile's own, held to what it can be.
            QCOMPARE(settings.theme(), QStringLiteral("relay"));
            QCOMPARE(settings.accent(), QStringLiteral("amber"));
            settings.setProfileSuffix(QStringLiteral(".p111111"));
            settings.setTheme(QStringLiteral("black"));
            settings.setAccent(QStringLiteral("green"));
            QCOMPARE(settings.theme(), QStringLiteral("black"));
            QCOMPARE(settings.accent(), QStringLiteral("green"));
            settings.setAccent(QStringLiteral("not a colour"));
            QCOMPARE(settings.accent(), QStringLiteral("amber"));
            settings.setTheme(QStringLiteral("neon"));
            QCOMPARE(settings.theme(), QStringLiteral("relay"));
            settings.setTheme(QStringLiteral("contrast"));
            settings.setProfileSuffix(QString());
            QCOMPARE(settings.theme(), QStringLiteral("relay"));   // the main profile's own is untouched
            QCOMPARE(settings.profileValue(QStringLiteral("p111111"), QStringLiteral("theme")).toString(), QStringLiteral("contrast"));
            // Removing a profile removes its settings.
            QVERIFY(here.remove(id));
            QVERIFY(!QSettings().contains(ProfileSettings::key(id, QStringLiteral("subtitleLanguage"))));
        }
        QSettings().remove(QStringLiteral("profiles"));
        QSettings().remove(QStringLiteral("player"));
    }

    // The subtitle look's mpv properties are ones this mpv has, with values it takes.
    void subtitle_look_options()
    {
        std::setlocale(LC_NUMERIC, "C");   // mpv refuses to start otherwise (a Mac's locale is not "C"); main.cpp does the same
        mpv_handle *mpv = mpv_create();
        QVERIFY(mpv);
        mpv_set_option_string(mpv, "vo", "null");
        mpv_set_option_string(mpv, "ao", "null");
        QCOMPARE(mpv_initialize(mpv), 0);
        // mpv before 0.38 (some Linux systems') has no sub-border-style: there
        // the box colour draws the box by itself.
        char *style = mpv_get_property_string(mpv, "sub-border-style");
        const bool hasStyle = style != nullptr;
        mpv_free(style);
        for (bool box : {true, false})
            for (const auto &o : MpvItem::subtitleOptions(2, box))
                if (hasStyle || o.first != "sub-border-style")
                    QVERIFY2(mpv_set_property_string(mpv, o.first.constData(), o.second.constData()) >= 0,
                         qPrintable(o.first + " " + o.second));
        QVERIFY(MpvItem::subtitleOptions(0, false) != MpvItem::subtitleOptions(3, true));
        mpv_terminate_destroy(mpv);
    }

    // Age limits: certified titles go by their rating, the rest by the ticks.
    void age_limits()
    {
        QCOMPARE(AgeRatings::level(QStringLiteral("PG-13")), 13);
        QCOMPARE(AgeRatings::level(QStringLiteral("TV-MA")), 17);
        QCOMPARE(AgeRatings::level(QStringLiteral("12A")), 12);
        QCOMPARE(AgeRatings::level(QStringLiteral("FSK 16")), 16);
        QCOMPARE(AgeRatings::level(QStringLiteral("6+")), 6);
        QCOMPARE(AgeRatings::level(QStringLiteral("NR")), -1);
        QCOMPARE(AgeRatings::level(QString()), -1);
        QSettings().remove(QStringLiteral("profiles"));
        Profiles profiles;
        const QString kid = profiles.add(QStringLiteral("Kid"), true);
        QCOMPARE(profiles.limit(kid), 7);
        QCOMPARE(profiles.limit(QStringLiteral("main")), -1);
        profiles.setAllowed(kid, QStringLiteral("p1"), QStringLiteral("v0:5"), true);
        profiles.switchTo(kid);
        QVERIFY(!profiles.overLimit(QStringLiteral("p1"), 0, QStringLiteral("9"), 7));
        QVERIFY(profiles.overLimit(QStringLiteral("p1"), 0, QStringLiteral("5"), 13));    // ticked, but rated above
        QVERIFY(!profiles.overLimit(QStringLiteral("p1"), 0, QStringLiteral("5"), -1));   // no rating, ticked
        QVERIFY(profiles.overLimit(QStringLiteral("p1"), 0, QStringLiteral("9"), -1));    // no rating, not ticked
        // Answered once per category: each playlist and section its own, and a
        // tick added or taken away counts at once.
        QVERIFY(profiles.overLimit(QStringLiteral("p2"), 0, QStringLiteral("5"), -1));
        QVERIFY(profiles.overLimit(QStringLiteral("p1"), 1, QStringLiteral("5"), -1));
        QVERIFY(!profiles.overLimit(QStringLiteral("p1"), 0, QStringLiteral("5"), -1));
        profiles.setAllowed(kid, QStringLiteral("p1"), QStringLiteral("v0:9"), true);
        QVERIFY(!profiles.overLimit(QStringLiteral("p1"), 0, QStringLiteral("9"), -1));
        profiles.setAllowed(kid, QStringLiteral("p1"), QStringLiteral("v0:9"), false);
        QVERIFY(profiles.overLimit(QStringLiteral("p1"), 0, QStringLiteral("9"), -1));
        profiles.setLimit(kid, 13);
        QVERIFY(!profiles.overLimit(QStringLiteral("p1"), 0, QStringLiteral("9"), 13));
        QVERIFY(profiles.hidesFreeFilms());                                       // unrated, so not for kids
        // No limit chosen (a kids profile from before): the ticks alone, as it was.
        profiles.setLimit(kid, -1);
        QVERIFY(!profiles.vodCategoryAllowed(QStringLiteral("p1"), 0, QStringLiteral("9")));
        QVERIFY(profiles.vodCategoryAllowed(QStringLiteral("p1"), 0, QStringLiteral("5")));
        profiles.setLimit(kid, 0);
        QVERIFY(!profiles.hidesFreeFilms());                                      // 'all ages' was chosen
        QVERIFY(profiles.vodCategoryAllowed(QStringLiteral("p1"), 0, QStringLiteral("9")));
        profiles.setLimit(kid, 11);
        QCOMPARE(profiles.limit(kid), 0);
        profiles.switchTo(QStringLiteral("main"));
        QVERIFY(!profiles.hidesFreeFilms());
        // A kids profile from before age limits starts at 7+; a chosen one stays.
        QSettings().remove(QStringLiteral("profiles/%1/limit").arg(kid));
        const QString older = profiles.add(QStringLiteral("Older"), true);
        profiles.setLimit(older, 16);
        Profiles again;
        QCOMPARE(again.limit(kid), 7);
        QCOMPARE(again.limit(older), 16);
        QCOMPARE(again.limit(QStringLiteral("main")), -1);
        QSettings().remove(QStringLiteral("profiles"));
    }

    void profiles_from_another_relay()
    {
        QSettings().remove(QStringLiteral("profiles"));
        Profiles here;
        QVERIFY(here.elsewhere().isEmpty());
        QJsonArray there{QJsonObject{{"name", "Remsky"}, {"kids", false}, {"main", true}},
                         QJsonObject{{"name", "Queen T"}, {"kids", false}, {"main", false}},
                         QJsonObject{{"name", "Kids test"}, {"kids", true}, {"main", false}}};
        here.heard(QStringLiteral("tv"), there);
        QCOMPARE(here.elsewhere().size(), 3);
        QCOMPARE(here.addElsewhere(), 3);
        QCOMPARE(here.name(QStringLiteral("main")), QStringLiteral("Remsky"));   // "Me" took the TV's name
        QCOMPARE(here.ids().size(), 3);
        QVERIFY(here.isKids(here.ids().at(2)));
        QVERIFY(here.elsewhere().isEmpty());
        // Only names, pictures and kids go out: never a PIN.
        QVERIFY(here.setPin(QStringLiteral("main"), QStringLiteral("1234")));
        const QJsonObject mine = here.shareable().at(0).toObject();
        QCOMPARE(mine.keys(), (QStringList{"kids", "main", "name", "picture", "settings"}));
        // A main profile with its own name keeps it; the other's main is added beside it.
        QSettings().remove(QStringLiteral("profiles"));
        Profiles named;
        QVERIFY(named.rename(QStringLiteral("main"), QStringLiteral("Dad")));
        named.heard(QStringLiteral("tv"), there);
        QCOMPARE(named.elsewhere().size(), 3);
        QCOMPARE(named.addElsewhere(), 3);
        QCOMPARE(named.name(QStringLiteral("main")), QStringLiteral("Dad"));
        QCOMPARE(named.ids().size(), 4);
        QSettings().remove(QStringLiteral("profiles"));
    }

    void rename_reorder_and_search()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("library.json"));
        const QByteArray playlist =
            "#EXTM3U\n"
            "#EXTINF:-1 tvg-chno=\"1\" group-title=\"News\",News One\nhttp://h/u/p/101\n"
            "#EXTINF:-1 tvg-chno=\"2\" group-title=\"Sports\",Sports Zeta\nhttp://h/u/p/102\n"
            "#EXTINF:-1 tvg-chno=\"3\" group-title=\"News\",Télé Matin\nhttp://h/u/p/103\n"
            "#EXTINF:-1 tvg-chno=\"4\" group-title=\"Sports\",Sports Alpha\nhttp://h/u/p/104\n"
            "#EXTINF:-1 tvg-chno=\"5\" group-title=\"Kids\",Cartoons\nhttp://h/u/p/105\n";
        {
            UserLibrary library(path);
            ChannelModel model;
            model.setLibrary(&library);
            model.setPlaylist(M3uParser::parse(playlist));

            // Search: accents/case ignored, all words must match, numbers rank first.
            QCOMPARE(model.searchChannels(QStringLiteral("tele")).size(), 1);
            QCOMPARE(model.searchChannels(QStringLiteral("SPORTS al")).size(), 1);
            QCOMPARE(model.searchChannels(QStringLiteral("sports")).size(), 2);
            const QVariantList byNumber = model.searchChannels(QStringLiteral("4"));
            QCOMPARE(byNumber.first().toMap().value("name").toString(), QStringLiteral("Sports Alpha"));

            // Rename a channel and a group; ids stay the same for hiding/zapping.
            model.renameChannel(0, QStringLiteral("Morning News"));
            QCOMPARE(model.channel(0)->name, QStringLiteral("Morning News"));
            QCOMPARE(model.originalChannels()[0].name, QStringLiteral("News One"));
            QCOMPARE(model.searchChannels(QStringLiteral("morning")).size(), 1);
            const int sports = model.groupIndex(QStringLiteral("Sports"));
            model.renameGroup(sports, QStringLiteral("Live Sport"));
            QCOMPARE(model.groupLabel(sports), QStringLiteral("Live Sport"));
            QCOMPARE(model.groupName(sports), QStringLiteral("Sports"));
            QCOMPARE(model.groups()[sports].toMap().value("name").toString(), QStringLiteral("Live Sport"));

            // Reorder groups: Kids up to the top of the playlist groups.
            int kids = model.groupIndex(QStringLiteral("Kids"));
            QCOMPARE(kids, 5);
            kids = model.moveGroup(kids, -1);
            kids = model.moveGroup(kids, -1);
            QCOMPARE(kids, 3);
            QCOMPARE(model.moveGroup(kids, -1), 3);   // can't pass All channels

            // Reorder channels inside Sports, then sort A–Z and reset.
            model.setCurrentGroup(model.groupIndex(QStringLiteral("Sports")));
            QCOMPARE(model.globalIndexAt(0), 1);      // Sports Zeta first (playlist order)
            // A move or a sort is told to the list as rows moved (so it can slide them), not as a reset.
            QSignalSpy resets(&model, &QAbstractItemModel::modelReset);
            QSignalSpy moves(&model, &QAbstractItemModel::rowsMoved);
            QCOMPARE(model.moveChannel(1, -1), 0);
            QCOMPARE(model.globalIndexAt(0), 3);
            QCOMPARE(moves.size(), 1);
            QCOMPARE(resets.size(), 0);
            model.resetGroupOrder(model.currentGroup());
            QCOMPARE(model.globalIndexAt(0), 1);
            QVERIFY(moves.size() >= 2);
            model.sortGroup(model.currentGroup());
            QCOMPARE(model.globalIndexAt(0), 3);      // Alpha before Zeta
            QCOMPARE(resets.size(), 0);

            // Favorites order.
            model.toggleFavorite(4);
            model.toggleFavorite(2);
            model.setCurrentGroup(ChannelModel::FavoritesGroup);
            QCOMPARE(model.globalIndexAt(0), 4);
            QCOMPARE(model.moveChannel(1, -1), 0);
            QCOMPARE(model.globalIndexAt(0), 2);
            // A channel taken out of a list and put back is told as one row leaving and one arriving, not a reset.
            QSignalSpy gone(&model, &QAbstractItemModel::rowsRemoved);
            QSignalSpy back(&model, &QAbstractItemModel::rowsInserted);
            resets.clear();
            const int before = model.count();
            model.toggleFavorite(2);
            QCOMPARE(model.count(), before - 1);
            QCOMPARE(gone.size(), 1);
            QCOMPARE(gone.first().at(1).toInt(), 0);       // the row that was first
            QCOMPARE(resets.size(), 0);
            QCOMPARE(model.globalIndexAt(0), 4);
            model.toggleFavorite(2);
            QCOMPARE(model.count(), before);
            QCOMPARE(back.size(), 1);
            QCOMPARE(resets.size(), 0);
            QCOMPARE(model.globalIndexAt(1), 2);           // back at the end of the favorites
            QCOMPARE(model.moveChannel(1, -1), 0);          // and up again, as the rest of the test expects
            QCOMPARE(model.globalIndexAt(0), 2);

            // All channels can't be reordered.
            model.setCurrentGroup(ChannelModel::AllGroup);
            QVERIFY(!model.canMoveChannels());
            QCOMPARE(model.moveChannel(0, 1), 0);

            // Recently watched: newest first, no duplicates; while zapping
            // inside it the order on screen waits for refreshRecent().
            model.noteWatched(1, false);
            model.noteWatched(4, false);
            model.noteWatched(1, false);
            model.setCurrentGroup(ChannelModel::RecentGroup);
            QCOMPARE(model.count(), 2);
            QCOMPARE(model.globalIndexAt(0), 1);
            QVERIFY(!model.canMoveChannels());
            model.noteWatched(4, true);
            QCOMPARE(model.globalIndexAt(0), 1);
            model.refreshRecent();
            QCOMPARE(model.globalIndexAt(0), 4);
            library.saveNow();
        }
        {
            // Everything survives a restart / playlist refresh.
            UserLibrary library(path);
            ChannelModel model;
            model.setLibrary(&library);
            model.setPlaylist(M3uParser::parse(playlist));
            QCOMPARE(model.channel(0)->name, QStringLiteral("Morning News"));
            QCOMPARE(model.groupIndex(QStringLiteral("Kids")), 3);
            model.setCurrentGroup(ChannelModel::RecentGroup);
            QCOMPARE(model.globalIndexAt(0), 4);       // remembered
            QCOMPARE(model.groupLabel(model.groupIndex(QStringLiteral("Sports"))), QStringLiteral("Live Sport"));
            model.setCurrentGroup(model.groupIndex(QStringLiteral("Sports")));
            QCOMPARE(model.globalIndexAt(0), 3);
            model.setCurrentGroup(ChannelModel::FavoritesGroup);
            QCOMPARE(model.globalIndexAt(0), 2);

            // Clearing a name restores the original.
            model.renameChannel(0, QString());
            QCOMPARE(model.channel(0)->name, QStringLiteral("News One"));
        }
    }
    void xtream_credentials_from_m3u_link()
    {
        XtreamParser::Credentials c;
        QVERIFY(XtreamParser::credentialsFromPlaylistUrl(
            QUrl(QStringLiteral("http://tv.example:8080/get.php?username=me&password=p%40ss&type=m3u_plus&output=ts")), &c));
        QCOMPARE(c.server, QStringLiteral("http://tv.example:8080"));
        QCOMPARE(c.username, QStringLiteral("me"));
        QCOMPARE(c.password, QStringLiteral("p@ss"));
        QCOMPARE(XtreamParser::apiUrl(c, QStringLiteral("get_vod_streams")).toString(),
                 QStringLiteral("http://tv.example:8080/player_api.php?username=me&password=p@ss&action=get_vod_streams"));
        QVERIFY(!XtreamParser::credentialsFromPlaylistUrl(QUrl(QStringLiteral("http://x/list.m3u")), &c));
        QVERIFY(!XtreamParser::credentialsFromPlaylistUrl(QUrl(QStringLiteral("file:///get.php?username=a&password=b")), &c));
    }

    void vod_lists()
    {
        const QByteArray cats = "[{\"category_id\":\"5\",\"category_name\":\"Action\"},"
                                "{\"category_id\":6,\"category_name\":\"Drama\"},{\"category_id\":\"5\",\"category_name\":\"dup\"}]";
        const auto c = VodParser::parseCategories(cats);
        QCOMPARE(c.size(), 2);
        QCOMPARE(c[1].id, QStringLiteral("6"));
        QVERIFY(VodParser::isList("[]"));
        QVERIFY(!VodParser::isList("{\"user_info\":{}}"));
        QVERIFY(!VodParser::isList("<html>"));

        const QByteArray movies =
            "[{\"num\":1,\"name\":\"Big Film (2019)\",\"stream_id\":101,\"stream_icon\":\"http://i/1.jpg\","
            "\"rating\":\"7.4\",\"added\":\"1700000000\",\"category_id\":\"5\",\"container_extension\":\"mkv\"},"
            "{\"name\":\"No id\"},"
            "{\"name\":\"Second\",\"stream_id\":\"102\",\"rating\":null,\"year\":\"2021\",\"category_id\":6}]";
        const auto ids = VodParser::parseMovies(R"([{"stream_id":1,"tmdb":815071},{"stream_id":2,"tmdb_id":"1321008"},{"stream_id":3}])");
        QCOMPARE(ids.value(0).tmdb, 815071);
        QCOMPARE(ids.value(1).tmdb, 1321008);
        QCOMPARE(ids.value(2).tmdb, 0);
        const auto m = VodParser::parseMovies(movies);
        QCOMPARE(m.size(), 2);
        QCOMPARE(m[0].id, QStringLiteral("101"));
        QCOMPARE(m[0].year, QStringLiteral("2019"));
        QCOMPARE(m[0].ext, QStringLiteral("mkv"));
        QCOMPARE(m[0].added, qint64(1700000000));
        QVERIFY(qAbs(m[0].rating - 7.4) < 0.001);
        QCOMPARE(m[1].year, QStringLiteral("2021"));
        QCOMPARE(m[1].categoryId, QStringLiteral("6"));

        const auto s = VodParser::parseSeries(
            "[{\"name\":\"Show\",\"series_id\":9,\"cover\":\"http://i/s.jpg\",\"releaseDate\":\"2015-02-01\",\"category_id\":\"3\"}]");
        QCOMPARE(s.size(), 1);
        QCOMPARE(s[0].poster, QStringLiteral("http://i/s.jpg"));
        QCOMPARE(s[0].year, QStringLiteral("2015"));
    }

    // The lists are read a title at a time: what's inside a title's text
    // mustn't split it, and a list that was cut short is none at all.
    void vod_lists_read_a_title_at_a_time()
    {
        const auto m = VodParser::parseMovies(
            "\xef\xbb\xbf [ null, 3,\n {\"stream_id\":1,\"name\":\"A, \\\"B\\\" }] {[\\\\\",\"extra\":{\"x\":[1,2]}} ,\r\n"
            "\t{\"stream_id\":2,\"name\":\"C\"} ]\n");
        QCOMPARE(m.size(), 2);
        QCOMPARE(m[0].title, QStringLiteral("A, \"B\" }] {[\\"));
        QCOMPARE(m[1].title, QStringLiteral("C"));
        QVERIFY(VodParser::isList(" [ ] "));
        for (const char *broken : {"[{\"stream_id\":1},", "[{\"stream_id\":1}", "[{\"stream_id\":1},]",
                                   "[{\"stream_id\":1}} ]", "[{\"stream_id\":1} {\"stream_id\":2}]",
                                   "[{\"stream_id\":1}] x", "[{\"stream_id\":}]", "[nonsense]", ""}) {
            QVERIFY2(VodParser::parseMovies(broken).isEmpty(), broken);
            QVERIFY2(!VodParser::isList(broken), broken);
        }
    }

    void vod_details()
    {
        XtreamParser::Credentials c{QStringLiteral("http://h:80/"), QStringLiteral("u"), QStringLiteral("p")};
        VodItem film;
        film.id = QStringLiteral("101");
        film.title = QStringLiteral("Big Film");
        film.ext = QStringLiteral("mkv");
        const QVariantMap d = VodParser::parseMovieInfo(
            "{\"info\":{\"plot\":\"A plot.\",\"genre\":\"Action\",\"duration_secs\":6300,\"rating\":\"8\","
            "\"cast\":\"A, B\",\"backdrop_path\":[\"http://i/b.jpg\"],\"releasedate\":\"2019-05-03\"},"
            "\"movie_data\":{\"stream_id\":101,\"container_extension\":\"mp4\"}}", c, film);
        QCOMPARE(d.value("plot").toString(), QStringLiteral("A plot."));
        QCOMPARE(d.value("duration").toString(), QStringLiteral("1 h 45 min"));
        QCOMPARE(d.value("backdrop").toString(), QStringLiteral("http://i/b.jpg"));
        QCOMPARE(d.value("year").toString(), QStringLiteral("2019"));
        QCOMPARE(d.value("url").toString(), QStringLiteral("http://h:80/movie/u/p/101.mp4"));
        // Missing info still gives a playable address.
        QCOMPARE(VodParser::parseMovieInfo("not json", c, film).value("url").toString(),
                 QStringLiteral("http://h:80/movie/u/p/101.mkv"));

        VodItem show;
        show.id = QStringLiteral("9");
        show.title = QStringLiteral("Show");
        // Episodes keyed by season (the usual shape), out of order.
        const QVariantMap s = VodParser::parseSeriesInfo(
            "{\"seasons\":[{\"season_number\":2,\"name\":\"Second Season\"}],\"info\":{\"plot\":\"P\"},"
            "\"episodes\":{\"2\":[{\"id\":\"21\",\"episode_num\":1,\"title\":\"Two-one\",\"container_extension\":\"mkv\"}],"
            "\"1\":[{\"id\":\"12\",\"episode_num\":2,\"title\":\"One-two\",\"container_extension\":\"mp4\",\"info\":{\"duration\":\"00:42:00\"}},"
            "{\"id\":\"11\",\"episode_num\":1,\"title\":\"One-one\",\"container_extension\":\"mp4\"}]}}", c, show);
        const QVariantList eps = s.value("episodes").toList();
        QCOMPARE(eps.size(), 3);
        QCOMPARE(eps[0].toMap().value("id").toString(), QStringLiteral("11"));
        QCOMPARE(eps[1].toMap().value("duration").toString(), QStringLiteral("42 min"));
        QCOMPARE(eps[2].toMap().value("url").toString(), QStringLiteral("http://h:80/series/u/p/21.mkv"));
        // "Show - S01E02 - Title" keeps just the title; other names are left alone.
        const QVariantMap named = VodParser::parseSeriesInfo(
            "{\"episodes\":{\"1\":[{\"id\":\"1\",\"episode_num\":1,\"title\":\"Show - S01E01 - Pilot\"},"
            "{\"id\":\"2\",\"episode_num\":2,\"title\":\"S01 E02\"},"
            "{\"id\":\"3\",\"episode_num\":3,\"title\":\"The Return\"}]}}", c, show);
        const QVariantList ne = named.value("episodes").toList();
        QCOMPARE(ne[0].toMap().value("title").toString(), QStringLiteral("Pilot"));
        QCOMPARE(ne[1].toMap().value("title").toString(), QString());
        QCOMPARE(ne[2].toMap().value("title").toString(), QStringLiteral("The Return"));
        const QVariantList seasons = s.value("seasons").toList();
        QCOMPARE(seasons.size(), 2);
        QCOMPARE(seasons[0].toMap().value("name").toString(), QStringLiteral("Season 1"));
        QCOMPARE(seasons[1].toMap().value("name").toString(), QStringLiteral("Second Season"));
        // Some panels send a flat array.
        const QVariantMap flat = VodParser::parseSeriesInfo(
            "{\"episodes\":[{\"id\":\"5\",\"season\":3,\"episode_num\":4}]}", c, show);
        QCOMPARE(flat.value("episodes").toList().first().toMap().value("season").toInt(), 3);
    }

    void vod_m3u_catalogue()
    {
        const PlaylistResult r = M3uParser::parse(
            "#EXTM3U\n#EXTINF:-1,Live\nhttp://h/live/u/p/1.ts\n"
            "#EXTINF:-1 group-title=\"Films\" tvg-logo=\"http://i/f.jpg\",Film (2020)\nhttp://h/movie/u/p/50.mp4\n"
            "#EXTINF:-1 group-title=\"Shows\",My Show S01 E02\nhttp://h/series/u/p/62.mp4\n"
            "#EXTINF:-1 group-title=\"Shows\",My Show S01E01 - Pilot\nhttp://h/series/u/p/61.mp4\n"
            "#EXTINF:-1 group-title=\"Shows\",My Show S02 E01\nhttp://h/series/u/p/63.mp4\n"
            "#EXTINF:-1 group-title=\"Shows\",Other.Show.S01E01\nhttp://h/series/u/p/70.mp4\n");
        const auto cat = VodParser::buildM3uCatalogue(r.vodMovies, r.vodEpisodes);
        QCOMPARE(cat.movies.size(), 1);
        QCOMPARE(cat.movies[0].year, QStringLiteral("2020"));
        QCOMPARE(cat.movies[0].id, QStringLiteral("u:http://h/movie/u/p/50.mp4"));
        QCOMPARE(cat.series.size(), 2);
        QCOMPARE(cat.series[0].title, QStringLiteral("My Show"));
        QCOMPARE(cat.series[1].title, QStringLiteral("Other.Show"));
        const QVariantList eps = cat.episodes.value(cat.series[0].id);
        QCOMPARE(eps.size(), 3);
        QCOMPARE(eps[1].toMap().value("title").toString(), QStringLiteral("Pilot"));
        QCOMPARE(eps[1].toMap().value("episode").toInt(), 1);
        QCOMPARE(cat.seriesCategories, QStringList{QStringLiteral("Shows")});
    }

    // Search in your own words: any word, in the title or the category; titles first.
    void vod_search_any()
    {
        QTemporaryDir dir;
        UserLibrary lib(dir.filePath("library.json"));
        VodService vod(&lib, dir.filePath("vod"));
        vod.setSource(M3uParser::parse(
            "#EXTM3U\n#EXTINF:-1,Live\nhttp://h/live/u/p/1.ts\n"
            "#EXTINF:-1 group-title=\"Thrillers\",Night Chase\nhttp://one/a.mp4\n"
            "#EXTINF:-1 group-title=\"Comedy\",Sunny Days\nhttp://one/b.mp4\n"
            "#EXTINF:-1 group-title=\"Drama\",The Thriller Next Door\nhttp://one/c.mp4\n"));
        vod.ensureLoaded();
        QTRY_VERIFY(vod.loaded());
        QTRY_COMPARE(vod.movieCount(), 3);
        const QVariantList hits = vod.searchAny({{"words", QStringList{"Thriller", "suspense"}}, {"kinds", QStringList{"movie", "live"}}}, 10);
        QCOMPARE(hits.size(), 2);
        QCOMPARE(hits[0].toMap().value("title").toString(), QString("The Thriller Next Door"));
        QCOMPARE(hits[1].toMap().value("title").toString(), QString("Night Chase"));
        QVERIFY(vod.searchAny({{"words", QStringList{"thriller"}}, {"kinds", QStringList{"series"}}}, 10).isEmpty());
        QVERIFY(vod.searchAny({{"words", QStringList{}}}, 10).isEmpty());
    }

    // My List: kept per profile, shown as a category, and in step with Trakt's watchlist.
    void my_list_and_trakt_watchlist()
    {
        // Trakt's answer, as the list the app reads.
        const QJsonArray wm = QJsonDocument::fromJson(js("[{'type':'movie','movie':{'title':'Night Chase','year':2019}},{'movie':{'title':''}}]")).array();
        const QJsonArray ws = QJsonDocument::fromJson(js("[{'type':'show','show':{'title':'Harbor Lights','year':2022}}]")).array();
        const QVariantList parsed = TraktService::parseWatchlist(wm, ws);
        QCOMPARE(parsed.size(), 2);
        QCOMPARE(parsed[0].toMap().value("kind").toString(), QString("movie"));
        QCOMPARE(parsed[0].toMap().value("year").toInt(), 2019);
        QCOMPARE(parsed[1].toMap().value("kind").toString(), QString("series"));

        QTemporaryDir dir;
        UserLibrary lib(dir.filePath("library.json"));
        VodService vod(&lib, dir.filePath("vod"));
        vod.setSource(M3uParser::parse(
            "#EXTM3U\n#EXTINF:-1,Live\nhttp://h/live/u/p/1.ts\n"
            "#EXTINF:-1 group-title=\"Thrillers\",Night Chase (2019)\nhttp://one/a.mp4\n"
            "#EXTINF:-1 group-title=\"Comedy\",Sunny Days (2015)\nhttp://one/b.mp4\n"
            "#EXTINF:-1 group-title=\"Drama\",The Last Pier (2021)\nhttp://one/c.mp4\n"));
        vod.ensureLoaded();
        QTRY_VERIFY(vod.loaded());
        QTRY_COMPARE(vod.movieCount(), 3);
        QSignalSpy told(&vod, &VodService::myListChanged);
        const QVariantList all = vod.search("Night", 10);
        QCOMPARE(all.size(), 1);
        const QString night = all[0].toMap().value("id").toString();
        const QString sunny = vod.search("Sunny", 10)[0].toMap().value("id").toString();
        const QString pier = vod.search("Pier", 10)[0].toMap().value("id").toString();

        // On and off, and Trakt is told with the title.
        QVERIFY(vod.toggleMyList("movie", night));
        QVERIFY(lib.isOnVodList("movie:" + night));
        QCOMPARE(told.size(), 1);
        QCOMPARE(told.at(0).at(0).toMap().value("title").toString(), QString("Night Chase (2019)"));
        QVERIFY(told.at(0).at(1).toBool());
        QVERIFY(!vod.toggleMyList("movie", night));
        QVERIFY(!lib.isOnVodList("movie:" + night));
        QCOMPARE(told.size(), 2);
        QVERIFY(vod.toggleMyList("movie", night));
        told.clear();

        // Another profile has its own list.
        lib.setProfile(".p222222");
        QVERIFY(!lib.isOnVodList("movie:" + night));
        lib.setProfile(QString());
        QVERIFY(lib.isOnVodList("movie:" + night));

        // First sync: Trakt has Night Chase (here already) and nothing else; Sunny Days goes up, being new here.
        QVERIFY(vod.toggleMyList("movie", sunny));
        told.clear();
        vod.applyTraktWatchlist(QVariantList{QVariantMap{{"kind", "movie"}, {"title", "Night Chase"}, {"year", 2019}}});
        QCOMPARE(told.size(), 1);                       // Sunny Days is new here: it goes up
        QCOMPARE(told.at(0).at(0).toMap().value("title").toString(), QString("Sunny Days (2015)"));
        QVERIFY(lib.isOnVodList("movie:" + night));
        QVERIFY(lib.isOnVodList("movie:" + sunny));
        QVERIFY(lib.vodListSynced().contains("movie:" + night));
        QVERIFY(lib.vodListSynced().contains("movie:" + sunny));
        told.clear();

        // Next sync: Sunny Days is gone from Trakt (taken off there) and The Last Pier is new there.
        vod.applyTraktWatchlist(QVariantList{QVariantMap{{"kind", "movie"}, {"title", "Night Chase"}, {"year", 2019}},
                                             QVariantMap{{"kind", "movie"}, {"title", "The Last Pier"}, {"year", 2021}},
                                             QVariantMap{{"kind", "movie"}, {"title", "Not In This Playlist"}, {"year", 2000}}});
        QVERIFY(!lib.isOnVodList("movie:" + sunny));    // taken off there: off here
        QVERIFY(lib.isOnVodList("movie:" + pier));      // new there: on here
        QVERIFY(lib.isOnVodList("movie:" + night));
        QCOMPARE(told.size(), 0);                       // nothing to tell Trakt: it has all of it
        QCOMPARE(lib.vodList().size(), 2);

        // Taken off here while Trakt wasn't asked (offline): the next sync takes it off Trakt, and it doesn't come back.
        lib.setOnVodList("movie:" + night, false);
        vod.applyTraktWatchlist(QVariantList{QVariantMap{{"kind", "movie"}, {"title", "Night Chase"}, {"year", 2019}},
                                             QVariantMap{{"kind", "movie"}, {"title", "The Last Pier"}, {"year", 2021}}});
        QVERIFY(!lib.isOnVodList("movie:" + night));
        QCOMPARE(told.size(), 1);
        QVERIFY(!told.at(0).at(1).toBool());
        QVERIFY(!lib.vodListSynced().contains("movie:" + night));
        // And what's on the list is kept with the library, and shows as a category and a shelf.
        bool shelf = false;
        for (const QVariant &v : vod.shelves(10))
            if (v.toMap().value("id").toString() == "mylist") shelf = v.toMap().value("count").toInt() == 1;
        QVERIFY(shelf);                                 // The Last Pier
        bool category = false;
        for (const QVariant &v : vod.categories())
            if (v.toMap().value("id").toString() == "mylist") category = true;
        QVERIFY(category);
        {
            lib.saveNow();
            UserLibrary reread(dir.filePath("library.json"));
            QVERIFY(reread.isOnVodList("movie:" + pier));
        }
    }

    // Free films: the Internet Archive's public-domain films, built and checked by Relay.
    void free_films()
    {
        QCOMPARE(FreeFilms::cleanTitle("  The  Lost World (1925) "), QString("The Lost World"));
        QCOMPARE(FreeFilms::cleanTitle("Nosferatu - 1922"), QString("Nosferatu"));
        const QVector<FreeFilms::Film> read = FreeFilms::parseSearch(
            QJsonDocument::fromJson(js("{'response':{'docs':[{'identifier':'a','title':'Alpha','year':1925},{'identifier':'b','title':'Beta','year':'1919'},{'identifier':'','title':'x'},{'identifier':'c'}]}}")).object(), QString());
        QCOMPARE(read.size(), 2);
        QCOMPARE(read[0].year, QString("1925"));
        QCOMPARE(read[1].year, QString("1919"));
        qint64 size = 0;
        const QString file = FreeFilms::pickFile(QJsonDocument::fromJson(js(
            "{'files':[{'name':'a.mp4','format':'h.264','size':'900000000'},{'name':'a_512kb.mp4','format':'512Kb MPEG4','size':'90000000'},"
            "{'name':'a.ogv','format':'Ogg Video','size':'400000000'},{'name':'sample.mp4','format':'h.264','size':'1000'},"
            "{'name':'dir/b.mp4','format':'MPEG4','size':'950000000'}]}")).object(), &size);
        QCOMPARE(file, QString("a.mp4"));           // h.264 first, whole files only; never an Ogg (a TV shows no picture)
        QCOMPARE(size, qint64(900000000));
        QCOMPARE(FreeFilms::pickFile(QJsonDocument::fromJson(js("{'files':[{'name':'x.ogv','format':'Ogg Video','size':'400000000'},"
            "{'name':'x_512kb.mp4','format':'512Kb MPEG4','size':'90000000'}]}")).object()), QString("x_512kb.mp4"));
        QVERIFY(FreeFilms::pickFile(QJsonDocument::fromJson(js("{'files':[{'name':'x.ogv','format':'Ogg Video','size':'400000000'}]}")).object()).isEmpty());
        QVERIFY(FreeFilms::pickFile(QJsonDocument::fromJson(js("{'files':[{'name':'a.txt','size':'900000000'}]}")).object()).isEmpty());

        QTemporaryDir dir;
        QTcpServer server;
        server.listen(QHostAddress::LocalHost);
        int heads = 0;
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            QTcpSocket *sock = server.nextPendingConnection();
            connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
            connect(sock, &QTcpSocket::readyRead, sock, [&, sock] {
                const QList<QByteArray> line = sock->readAll().split('\r').value(0).split(' ');
                const QByteArray method = line.value(0), path = line.value(1);
                QByteArray status = "200 OK", body, extra;
                if (path.startsWith("/advancedsearch.php"))
                    body = js("{'response':{'docs':[{'identifier':'slow','title':'Slow Film','year':1921},{'identifier':'good','title':'Good Film','year':1922},{'identifier':'dead','title':'Dead Link','year':1925},{'identifier':'tiny','title':'No Video','year':1927}]}}");
                else if (path.startsWith("/metadata/slow"))
                    body = js("{'files':[{'name':'slow.mp4','format':'h.264','size':'50000000'}]}");
                else if (path.startsWith("/metadata/good"))
                    body = js("{'files':[{'name':'good.mp4','format':'h.264','size':'50000000'}]}");
                else if (path.startsWith("/metadata/dead"))
                    body = js("{'files':[{'name':'dead.mp4','format':'h.264','size':'50000000'}]}");
                else if (path.startsWith("/metadata/tiny"))
                    body = js("{'files':[{'name':'readme.txt','size':'50000000'}]}");
                else if (method == "HEAD" && (path.startsWith("/download/good/") || path.startsWith("/download/slow/"))) { ++heads; extra = "Content-Length: 50000000\r\n"; }
                else if (method == "HEAD") { ++heads; status = "404 Not Found"; }
                else status = "404 Not Found";
                const QByteArray reply = method == "HEAD" ? "HTTP/1.1 " + status + "\r\n" + extra + "Connection: close\r\n\r\n"
                    : "HTTP/1.1 " + status + "\r\nContent-Type: application/json\r\nContent-Length: "
                      + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
                // The most watched film's answer comes last.
                QTimer::singleShot(path.startsWith("/metadata/slow") ? 300 : 0, sock, [sock, reply] { sock->write(reply); sock->disconnectFromHost(); });
            });
        });
        UserLibrary lib(dir.filePath("library.json"));
        VodService vod(&lib, dir.filePath("vod"));
        const QString base = QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort());
        {
            FreeFilms films(dir.path(), &vod, nullptr, base);
            films.refresh(true);
            QTRY_VERIFY_WITH_TIMEOUT(films.count() > 0, 20000);
            QCOMPARE(films.count(), 2);                        // the dead link and the film with no video are left out
            QCOMPARE(films.films()[0].title, QString("Slow Film"));   // the Archive's order, not the order the checks finished
            QCOMPARE(films.films()[1].title, QString("Good Film"));
            QVERIFY(films.films()[1].url.endsWith("/download/good/good.mp4"));
            QVERIFY(films.films()[1].poster.contains("/services/img/good"));
            QVERIFY(heads >= 1);
            // They are in Movies & series, as the source "Free films", with no playlist.
            vod.ensureLoaded();
            QTRY_COMPARE(vod.movieCount(), 2);
        }
        // Next start: the saved list is there at once, nothing is asked again within the week.
        const int asked = heads;
        FreeFilms again(dir.path(), &vod, nullptr, base);
        QCOMPARE(again.count(), 2);
        again.refresh();
        QTest::qWait(300);
        QCOMPARE(heads, asked);
        again.setEnabled(false);
        QTRY_COMPARE(vod.movieCount(), 0);
    }

    // With no playlist at all, free films are loaded, available and found by search, and stay
    // (or come back) after the last playlist goes.
    void free_films_without_a_playlist()
    {
        QTemporaryDir dir;
        UserLibrary lib(dir.filePath("library.json"));
        VodService vod(&lib, dir.filePath("vod"));
        vod.setStandalone(true);
        QSignalSpy available(&vod, &VodService::availableChanged);
        PlaylistResult films;
        Channel film;
        film.group = QStringLiteral("Free films");
        film.name = QStringLiteral("Nosferatu (1922)");
        film.url = QStringLiteral("http://127.0.0.1:9/nosferatu.mp4");
        films.vodMovies << film;
        // Nothing opens Movies & series first: they are there for the first screen's button.
        vod.addExtraSource(QStringLiteral("free-films"), QStringLiteral("Free films"), films, true);
        QTRY_VERIFY(vod.available());
        QVERIFY(vod.loaded());
        QVERIFY(available.count() >= 1);
        QCOMPARE(vod.search(QStringLiteral("nosfer"), 10).size(), 1);
        // A playlist of channels alone: as before, it has no movies and series.
        vod.setStandalone(false);
        QVERIFY(!vod.available());
        QVERIFY(!vod.loaded());
        vod.setStandalone(true);
        QVERIFY(vod.available());
        // The last playlist is removed (Session clears, main sets standalone again).
        vod.clear();
        QVERIFY(!vod.available());
        vod.setStandalone(true);
        QTRY_COMPARE(vod.movieCount(), 1);
        QCOMPARE(vod.search(QStringLiteral("nosfer"), 10).size(), 1);
        // Turned off: nothing left to offer.
        vod.removeExtraSource(QStringLiteral("free-films"));
        QTRY_VERIFY(!vod.available());
    }

    // What was searched for is remembered: latest first, once each, eight at most.
    void recent_searches()
    {
        AppSettings s;
        s.forgetSearches();
        s.rememberSearch(QStringLiteral("a"));                 // too short
        s.rememberSearch(QStringLiteral("  news   tonight "));
        s.rememberSearch(QStringLiteral("Movie"));
        s.rememberSearch(QStringLiteral("NEWS tonight"));      // again: moved up, once
        QCOMPARE(s.recentSearches(), (QStringList{QStringLiteral("NEWS tonight"), QStringLiteral("Movie")}));
        for (int i = 0; i < 12; ++i) s.rememberSearch(QStringLiteral("word %1").arg(i));
        QCOMPARE(s.recentSearches().size(), 8);
        QCOMPARE(s.recentSearches()[0], QStringLiteral("word 11"));
        s.forgetSearches();
        QVERIFY(s.recentSearches().isEmpty());
    }

    // The series calendar: next episodes by day, badges for new ones and 4K.
    void series_calendar()
    {
        const QDate today(2026, 12, 26);
        auto entry = [](const char *id, const char *title, const char *next, const char *last) {
            SeriesCalendar::Entry e;
            e.id = id; e.title = title;
            e.next.date = next; e.next.season = 2; e.next.episode = 3; e.next.name = "Pilot";
            e.last.date = last;
            return e;
        };
        const QVector<SeriesCalendar::Entry> entries{entry("b", "Beta", "2026-12-27", "2026-12-20"), entry("a", "Alpha", "2026-12-27", "2026-11-01"),
                                                     entry("c", "Gamma", "2026-12-26", ""), entry("d", "Old", "2026-12-01", ""),
                                                     entry("e", "Far", "2027-06-01", ""), entry("f", "None", "", "2026-12-25")};
        const QVariantList days = SeriesCalendar::buildDays(entries, today);
        QCOMPARE(days.size(), 2);                                   // the past, far off and unknown ones are left out
        QCOMPARE(days[0].toMap().value("label").toString(), QString("Today"));
        QCOMPARE(days[1].toMap().value("label").toString(), QString("Tomorrow"));
        const QVariantList tomorrow = days[1].toMap().value("items").toList();
        QCOMPARE(tomorrow.size(), 2);
        QCOMPARE(tomorrow[0].toMap().value("title").toString(), QString("Alpha"));   // by name
        QCOMPARE(tomorrow[1].toMap().value("episode").toInt(), 3);
        const QSet<QString> fresh = SeriesCalendar::freshIds(entries, today);
        QVERIFY(fresh.contains("b"));        // an episode six days ago
        QVERIFY(fresh.contains("f"));
        QVERIFY(!fresh.contains("a"));       // weeks ago
        QVERIFY(!fresh.contains("c"));
        QCOMPARE(SeriesCalendar::parseEpisode(QJsonDocument::fromJson(js("{'air_date':'2026-12-30','season_number':4,'episode_number':7,'name':'Finale'}")).object()).season, 4);
        QVERIFY(SeriesCalendar::parseEpisode(QJsonObject()).date.isEmpty());

        // From TMDB to the cover: a watched series gets asked for, its episode lands on the calendar.
        QTemporaryDir dir;
        QTcpServer server;
        server.listen(QHostAddress::LocalHost);
        const QString soon = QDate::currentDate().addDays(1).toString(Qt::ISODate);
        const QString before = QDate::currentDate().addDays(-2).toString(Qt::ISODate);
        bool down = false;
        int asked = 0;
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            QTcpSocket *sock = server.nextPendingConnection();
            connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
            connect(sock, &QTcpSocket::readyRead, sock, [&, sock] {
                const QByteArray path = sock->readAll().split(' ').value(1);
                ++asked;
                if (down) {
                    sock->write("HTTP/1.1 500 Down\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                    sock->disconnectFromHost();
                    return;
                }
                QJsonObject reply{{"results", QJsonArray{}}};
                if (path.startsWith("/search/tv"))
                    reply = {{"results", QJsonArray{QJsonObject{{"id", 55}, {"name", "Harbor Lights"}, {"first_air_date", "2022-09-09"}}}}};
                else if (path.startsWith("/tv/55"))
                    reply = {{"id", 55}, {"next_episode_to_air", QJsonObject{{"air_date", soon}, {"season_number", 3}, {"episode_number", 1}, {"name", "Return"}}},
                             {"last_episode_to_air", QJsonObject{{"air_date", before}, {"season_number", 2}, {"episode_number", 8}}}};
                const QByteArray body = QJsonDocument(reply).toJson(QJsonDocument::Compact);
                sock->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
                            + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                sock->disconnectFromHost();
            });
        });
        qputenv("RELAY_TMDB_URL", QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()).toUtf8());
        UserLibrary lib(dir.filePath("library.json"));
        VodService vod(&lib, dir.filePath("vod"));
        vod.setSource(M3uParser::parse(
            "#EXTM3U\n#EXTINF:-1,Live\nhttp://h/live/u/p/1.ts\n"
            "#EXTINF:-1 tvg-logo=\"http://l/a.png\" group-title=\"Drama\",Harbor Lights (2022) [4K]\nhttp://one/a.mp4\n"
            "#EXTINF:-1 group-title=\"Shows\",Harbor Lights S01E01\nhttp://one/series/1.mp4\n"));
        vod.ensureLoaded();
        QTRY_VERIFY(vod.loaded());
        vod.tmdb()->setKey(QStringLiteral("k"));
        QCOMPARE(vod.catalogue(1).size(), 1);
        const QString show = vod.catalogue(1)[0].id;
        QVariantMap watched{{"kind", "episode"}, {"id", "e1"}, {"title", "Pilot"}, {"seriesId", show}, {"seriesTitle", "Harbor Lights"},
                            {"seriesPoster", "http://l/p.png"}, {"key", "episode:s1:1:1"}, {"season", 1}, {"episode", 1}};
        vod.saveProgress(watched, 100, 120);
        QCOMPARE(vod.watchedSeries().size(), 1);
        QCOMPARE(vod.watchedSeries()[0].toMap().value("title").toString(), QString("Harbor Lights"));
        {
            SeriesCalendar cal(dir.path(), &vod, vod.tmdb());
            cal.refresh(true);
            QTRY_VERIFY_WITH_TIMEOUT(!cal.days().isEmpty(), 20000);
            const QVariantMap item = cal.days()[0].toMap().value("items").toList()[0].toMap();
            QCOMPARE(item.value("title").toString(), QString("Harbor Lights"));
            QCOMPARE(item.value("season").toInt(), 3);
            QCOMPARE(item.value("name").toString(), QString("Return"));
        }
        // Next start: the calendar is there at once, without asking.
        SeriesCalendar again(dir.path(), &vod, vod.tmdb());
        QCOMPARE(again.days().size(), 1);
        // A category this profile may not see: its series isn't named here either.
        vod.setBlockedCategoryCheck([](int section, const QString &) { return section == 1; });
        QVERIFY(again.days().isEmpty());
        vod.setBlockedCategoryCheck({});
        QCOMPARE(again.days().size(), 1);
        // A cover says 4K from the title, and a new episode from the calendar.
        VodItem four; four.id = "x"; four.title = "Harbor Lights (2022) [4K]";
        QCOMPARE(vod.badgeOf("movie", four), QString("4K"));
        VodItem plain; plain.id = show; plain.title = "Harbor Lights";
        QCOMPARE(vod.badgeOf("series", plain), QString("New episode"));   // its last one aired two days ago
        vod.setNewEpisodes({});
        QCOMPARE(vod.badgeOf("series", plain), QString());
        vod.setNewEpisodes({show});
        QCOMPARE(vod.badgeOf("series", plain), QString("New episode"));

        // TMDB can't be reached: what was known stays, on screen and on disk.
        down = true;
        again.refresh(true);
        QVERIFY(again.busy());
        QTRY_VERIFY_WITH_TIMEOUT(!again.busy(), 20000);
        QCOMPARE(again.days().size(), 1);
        QCOMPARE(vod.badgeOf("series", plain), QString("New episode"));
        QCOMPARE(SeriesCalendar(dir.path(), &vod, vod.tmdb()).days().size(), 1);

        // No key: the calendar says so, and asks nothing.
        vod.tmdb()->setKey(QString());
        QVERIFY(!again.available());
        const int before2 = asked;
        again.refresh(true);
        QTest::qWait(200);
        QVERIFY(!again.busy());
        QCOMPARE(asked, before2);
        qunsetenv("RELAY_TMDB_URL");
    }

    // Top 10, Trending, the streaming services and classics: TMDB names them, the catalogue's titles show.
    void top_lists()
    {
        // The lists there are, for a country, and how TMDB's answer reads.
        const QVector<TopLists::List> defs = TopLists::definitions("SE");
        bool netflix = false, classics = false;
        for (const TopLists::List &l : defs) {
            if (l.kind == "movie" && l.id == "svc:8") netflix = l.query.contains("watch_region=SE") && l.credit;
            if (l.kind == "series" && l.id == "classics") classics = l.path == "/discover/tv";
        }
        QVERIFY(netflix);
        QVERIFY(classics);
        const QVector<TopLists::Entry> read = TopLists::parseEntries(
            QJsonDocument::fromJson(js("{'results':[{'title':'Alpha','release_date':'2020-03-01'},{'title':''},{'name':'x'}]}")).object(), false);
        QCOMPARE(read.size(), 1);
        QCOMPARE(read[0].year, QString("2020"));
        const QVector<TopLists::Entry> tv = TopLists::parseEntries(
            QJsonDocument::fromJson(js("{'results':[{'name':'Harbor Lights','first_air_date':'2022-09-09'}]}")).object(), true);
        QCOMPARE(tv[0].title, QString("Harbor Lights"));

        QTemporaryDir dir;
        QTcpServer server;
        server.listen(QHostAddress::LocalHost);
        auto film = [](const char *title, const char *date) { return QJsonObject{{"title", title}, {"release_date", date}}; };
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            QTcpSocket *sock = server.nextPendingConnection();
            connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
            connect(sock, &QTcpSocket::readyRead, sock, [&, sock] {
                const QByteArray path = sock->readAll().split(' ').value(1);
                QJsonObject reply{{"results", QJsonArray{}}};
                if (path.startsWith("/trending/movie/day"))
                    reply = {{"results", QJsonArray{film("Missing From Here", "2024-01-01"), film("Night Chase", "2019-05-05"),
                                                    film("Sunny Days", "2015-01-01"), film("Missing Too", "2020-01-01"), film("The Last Pier", "2021-02-02")}}};
                else if (path.startsWith("/discover/movie") && path.contains("with_watch_providers=8&"))
                    reply = {{"results", QJsonArray{film("The Last Pier", "2021-02-02"), film("Night Chase", "2019-05-05"), film("Sunny Days", "2015-01-01")}}};
                else if (path.startsWith("/discover/movie") && path.contains("with_watch_providers=9&"))
                    reply = {{"results", QJsonArray{film("Night Chase", "2019-05-05")}}};   // too few: no row
                const QByteArray body = QJsonDocument(reply).toJson(QJsonDocument::Compact);
                sock->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
                            + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                sock->disconnectFromHost();
            });
        });
        qputenv("RELAY_TMDB_URL", QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()).toUtf8());
        UserLibrary lib(dir.filePath("library.json"));
        VodService vod(&lib, dir.filePath("vod"));
        vod.setSource(M3uParser::parse(
            "#EXTM3U\n#EXTINF:-1,Live\nhttp://h/live/u/p/1.ts\n"
            "#EXTINF:-1 tvg-logo=\"http://l/a.png\" group-title=\"Thrillers\",Night Chase (2019)\nhttp://one/a.mp4\n"
            "#EXTINF:-1 tvg-logo=\"http://l/b.png\" group-title=\"Comedy\",Sunny Days (2015)\nhttp://one/b.mp4\n"
            "#EXTINF:-1 tvg-logo=\"http://l/c.png\" group-title=\"Drama\",The Last Pier (2021)\nhttp://one/c.mp4\n"));
        vod.ensureLoaded();
        QTRY_VERIFY(vod.loaded());
        QTRY_COMPARE(vod.movieCount(), 3);
        vod.tmdb()->setKey(QStringLiteral("k"));
        {
            // No key: no rows, and nothing asked.
            vod.tmdb()->setKey(QString());
            TopLists top(dir.path(), &vod, vod.tmdb());
            top.refresh(true);
            QVERIFY(top.shelves(0).isEmpty());
            vod.tmdb()->setKey(QStringLiteral("k"));
            top.refresh(true);
            emit vod.stateChanged();   // the catalogue says something while TMDB is still answering
            QTRY_VERIFY_WITH_TIMEOUT(!top.shelves(0).isEmpty(), 20000);
            const QVector<VodService::TopShelf> shelves = top.shelves(0);
            QCOMPARE(shelves.size(), 2);                       // Top 10 today, On Netflix; Prime Video had too few
            QCOMPARE(shelves[0].id, QString("top10"));
            QCOMPARE(shelves[0].ids.size(), 3);                // the two missing ones left out, the order kept
            QCOMPARE(vod.search("Night", 5)[0].toMap().value("id").toString(), shelves[0].ids[0]);
            QVERIFY(!shelves[0].credit);
            QCOMPARE(shelves[1].id, QString("svc:8"));
            QVERIFY(shelves[1].credit);                        // JustWatch's data
            QVERIFY(top.shelves(1).isEmpty());                 // no series in this catalogue
            // They are on Movies & series' home, with JustWatch named on the service's.
            vod.setSection(0);
            bool top10 = false, credited = false;
            for (const QVariant &v : vod.shelves(30)) {
                const QVariantMap m = v.toMap();
                if (m.value("id").toString() == "top:top10") top10 = m.value("items").toList().size() == 3;
                if (m.value("id").toString() == "top:svc:8") credited = !m.value("credit").toString().isEmpty();
            }
            QVERIFY(top10);
            QVERIFY(credited);
        }
        // Next start: the lists are there at once, without asking TMDB.
        TopLists again(dir.path(), &vod, vod.tmdb());
        again.refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!again.shelves(0).isEmpty(), 5000);
        QCOMPARE(again.shelves(0)[0].ids.size(), 3);
        // Surprise me: a title with a picture that hasn't been watched.
        const QVariantMap pick = vod.surprise();
        QVERIFY(!pick.value("id").toString().isEmpty());
        QCOMPARE(pick.value("kind").toString(), QString("movie"));
        qunsetenv("RELAY_TMDB_URL");
    }

    // A profile can hide whole themes, whatever the rating: TMDB's lists for the
    // theme (a genre or a keyword) are read, kept, and matched by id or by name.
    void hidden_themes()
    {
        QSettings().remove(QStringLiteral("profiles"));
        QTemporaryDir dir;
        int requests = 0;
        QTcpServer server;
        server.listen(QHostAddress::LocalHost);
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            QTcpSocket *sock = server.nextPendingConnection();
            connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
            connect(sock, &QTcpSocket::readyRead, sock, [&, sock] {
                const QByteArray path = sock->readAll().split(' ').value(1);
                ++requests;
                QJsonObject reply{{"total_pages", 1}, {"results", QJsonArray{}}};
                if (path.startsWith("/search/keyword?query=gore"))
                    reply = {{"results", QJsonArray{QJsonObject{{"id", 99}, {"name", "gore"}}}}};
                else if (path.startsWith("/discover/movie") && path.contains("with_genres=27"))
                    reply["results"] = QJsonArray{QJsonObject{{"id", 11}, {"title", "Night Hollow"}, {"original_title", "Night Hollow"}, {"release_date", "2019-10-31"}}};
                else if (path.startsWith("/discover/movie") && path.contains("with_keywords=99"))
                    reply["results"] = QJsonArray{QJsonObject{{"id", 12}, {"title", "Red Cabin"}, {"original_title", "Red Cabin"}, {"release_date", "2015-03-01"}}};
                else if (path.startsWith("/discover/tv") && path.contains("with_keywords=99"))
                    reply["results"] = QJsonArray{QJsonObject{{"id", 21}, {"name", "Dark Ward"}, {"original_name", "Dark Ward"}, {"first_air_date", "2020-01-01"}}};
                else if (path.startsWith("/discover/tv"))
                    reply["results"] = QJsonArray{QJsonObject{{"id", 22}, {"name", "Haunted Lane"}, {"original_name", "Haunted Lane"}, {"first_air_date", "2018-01-01"}}};
                const QByteArray body = QJsonDocument(reply).toJson(QJsonDocument::Compact);
                sock->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
                            + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                sock->disconnectFromHost();
            });
        });
        qputenv("RELAY_TMDB_URL", QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()).toUtf8());
        auto item = [](const QString &id, const QString &title, const QString &year, int tmdb = 0) {
            VodItem it;
            it.id = id; it.title = title; it.year = year; it.tmdb = tmdb;
            return it;
        };
        Profiles profiles;
        const QString kid = profiles.add(QStringLiteral("Kid"), false);
        QVERIFY(profiles.hiddenThemes(kid).isEmpty());
        QSignalSpy hiddenChanged(&profiles, &Profiles::hiddenChanged);
        profiles.setThemeHidden(kid, QStringLiteral("horror"), true);
        profiles.setThemeHidden(kid, QStringLiteral("gore"), true);
        profiles.setThemeHidden(kid, QStringLiteral("gore"), true);   // already
        QCOMPARE(hiddenChanged.count(), 2);
        QCOMPARE(profiles.allHiddenThemes().size(), 2);
        {
            TmdbClient tmdb(dir.path());
            tmdb.setKey(QStringLiteral("k"));
            ThemeBlocks blocks(dir.path(), &tmdb);
            QSignalSpy changed(&blocks, &ThemeBlocks::changed);
            blocks.setWanted(profiles.allHiddenThemes());
            QTRY_VERIFY_WITH_TIMEOUT(blocks.loaded("horror") && blocks.loaded("gore") && !blocks.busy(), 20000);
            const QStringList both = profiles.hiddenThemes(kid);
            QVERIFY(blocks.hides(0, item("a", "Night Hollow", "2019"), both));        // by name and year
            QVERIFY(blocks.hides(0, item("b", "NIGHT HOLLOW (HD)", "2020"), {"horror"}));            // tags don't hide it
            QVERIFY(blocks.hides(0, item("b2", "DE - Night Hollow - Das Haus der Angst [4K]", "2019"), {"horror"}));   // prefix, translated tail, tag
            QVERIFY(blocks.hides(0, item("b3", "[ES] Night Hollow (2019)", "2019"), {"horror"}));
            QVERIFY(!blocks.hides(0, item("b4", "Night Hollow Returns", "2019"), {"horror"}));          // another title
            QVERIFY(!blocks.hides(0, item("b5", "DE - Sunny Days - Night Hollow", "2005"), {"horror"})); // the year must fit
            QCOMPARE(ThemeBlocks::plainNames(QStringLiteral("DE - Smile - Siehst du es auch? (2022)")),
                     (QStringList{QStringLiteral("desmilesiehstduesauch2022"), QStringLiteral("smile"), QStringLiteral("siehstduesauch")}));
            QVERIFY(blocks.hides(0, item("c", "Whatever", "2000", 11), both));       // by TMDB's id
            QVERIFY(blocks.hides(0, item("d", "Red Cabin", "2014"), both));          // a year either way, gore
            QVERIFY(!blocks.hides(0, item("d", "Red Cabin", "2014"), {"horror"}));   // only the themes asked
            QVERIFY(blocks.hides(1, item("e", "Dark Ward", "2020"), both));          // a series
            QVERIFY(!blocks.hides(0, item("e", "Dark Ward", "2020"), both));         // not a film
            QVERIFY(!blocks.hides(0, item("f", "Sunny Days", "2020"), both));
            QVERIFY(!blocks.hides(0, item("a", "Night Hollow", "2019"), {}));
        }
        const int asked = requests;
        TmdbClient tmdb(dir.path());
        tmdb.setKey(QStringLiteral("k"));
        ThemeBlocks again(dir.path(), &tmdb);                      // kept: not asked again this week
        again.setWanted(profiles.allHiddenThemes());
        QTest::qWait(300);
        QCOMPARE(requests, asked);
        QVERIFY(again.hides(0, item("a", "Night Hollow", "2019"), {"horror"}));
        qunsetenv("RELAY_TMDB_URL");
    }

    // One discover query stops at 10,000 titles, most popular first: each list is read
    // in release-year bands, each capped, so older and quieter titles are reached too.
    void hidden_themes_year_bands()
    {
        QSettings().remove(QStringLiteral("profiles"));
        QTemporaryDir dir;
        int movieRequests = 0, maxPage = 0;
        QTcpServer server;
        server.listen(QHostAddress::LocalHost);
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            QTcpSocket *sock = server.nextPendingConnection();
            connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
            connect(sock, &QTcpSocket::readyRead, sock, [&, sock] {
                const QByteArray path = sock->readAll().split(' ').value(1);
                QJsonObject reply{{"total_pages", 500}, {"results", QJsonArray{}}};   // TMDB's cap
                if (path.startsWith("/discover/movie") && path.contains("with_genres=27")) {
                    ++movieRequests;
                    const QUrlQuery q{QString::fromLatin1(path.mid(path.indexOf('?') + 1))};
                    maxPage = qMax(maxPage, q.queryItemValue("page").toInt());
                    // Only the 2010-2014 band holds this one, far down the popularity order.
                    if (q.queryItemValue("primary_release_date.gte") == "2010-01-01"
                        && q.queryItemValue("primary_release_date.lte") == "2014-12-31" && q.queryItemValue("page") == "30")
                        reply["results"] = QJsonArray{QJsonObject{{"id", 77}, {"title", "Quiet Cellar"}, {"original_title", "Quiet Cellar"}, {"release_date", "2012-05-05"}}};
                }
                const QByteArray body = QJsonDocument(reply).toJson(QJsonDocument::Compact);
                sock->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
                            + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                sock->disconnectFromHost();
            });
        });
        qputenv("RELAY_TMDB_URL", QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()).toUtf8());
        TmdbClient tmdb(dir.path());
        tmdb.setKey(QStringLiteral("k"));
        ThemeBlocks blocks(dir.path(), &tmdb);
        blocks.setWanted({QStringLiteral("horror")});
        QTRY_VERIFY_WITH_TIMEOUT(blocks.loaded("horror") && !blocks.busy(), 30000);
        VodItem it;
        it.title = QStringLiteral("ES - Quiet Cellar [HD]"); it.year = QStringLiteral("2012");
        QVERIFY(blocks.hides(0, it, {"horror"}));
        it.year = QStringLiteral("1990");
        QVERIFY(!blocks.hides(0, it, {"horror"}));
        QCOMPARE(maxPage, 40);                    // a band stops at its cap, not at TMDB's 500
        QCOMPARE(movieRequests, 7 * 40);          // 7 bands, and not more
        qunsetenv("RELAY_TMDB_URL");
    }

    // A list saved before the year bands (no "v") hides at once and is read again; one
    // saved in the new format and still fresh is left alone.
    void hidden_themes_old_lists_are_read_again()
    {
        QSettings().remove(QStringLiteral("profiles"));
        int movieRequests = 0;
        QTcpServer server;
        server.listen(QHostAddress::LocalHost);
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            QTcpSocket *sock = server.nextPendingConnection();
            connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
            connect(sock, &QTcpSocket::readyRead, sock, [&, sock] {
                const QByteArray path = sock->readAll().split(' ').value(1);
                if (path.startsWith("/discover/movie")) ++movieRequests;
                const QByteArray body = QJsonDocument(QJsonObject{{"total_pages", 1}, {"results", QJsonArray{}}}).toJson(QJsonDocument::Compact);
                sock->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
                            + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                sock->disconnectFromHost();
            });
        });
        qputenv("RELAY_TMDB_URL", QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()).toUtf8());
        auto run = [&](bool banded) {
            QTemporaryDir dir;
            QJsonObject o{{"at", double(QDateTime::currentSecsSinceEpoch())}, {"ids0", QJsonArray{5}}, {"ids1", QJsonArray{}},
                          {"names0", QJsonArray{}}, {"names1", QJsonArray{}}};
            if (banded) o.insert(QStringLiteral("v"), 2);
            QFile f(dir.filePath(QStringLiteral("themes.json")));
            if (!f.open(QIODevice::WriteOnly)) return -1;
            f.write(QJsonDocument(QJsonObject{{"horror", o}}).toJson(QJsonDocument::Compact));
            f.close();
            movieRequests = 0;
            TmdbClient tmdb(dir.path());
            tmdb.setKey(QStringLiteral("k"));
            ThemeBlocks blocks(dir.path(), &tmdb);
            blocks.setWanted({QStringLiteral("horror")});
            QTest::qWait(1500);
            for (int i = 0; i < 600 && blocks.busy(); ++i) QTest::qWait(50);
            if (blocks.busy()) return -3;
            VodItem it;
            it.tmdb = 5;
            if (!blocks.hides(0, it, {"horror"})) return -2;   // the old list keeps hiding
            return movieRequests;
        };
        QVERIFY(run(false) > 0);
        QCOMPARE(run(true), 0);
        qunsetenv("RELAY_TMDB_URL");
    }

    // Ratings are looked up in the background (TMDB's lists by rating, then one
    // by one), and known at once the next start.
    void age_ratings_background()
    {
        QTemporaryDir dir;
        auto film = [](int id, const char *title, const char *date) {
            return QJsonObject{{"id", id}, {"title", title}, {"original_title", title}, {"release_date", date}};
        };
        int requests = 0;
        QTcpServer server;
        server.listen(QHostAddress::LocalHost);
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            QTcpSocket *sock = server.nextPendingConnection();
            connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
            connect(sock, &QTcpSocket::readyRead, sock, [&, sock] {
                const QByteArray path = sock->readAll().split(' ').value(1);
                ++requests;
                QJsonObject reply{{"results", QJsonArray{}}};
                if (path.startsWith("/certification/movie/list"))
                    reply = {{"certifications", QJsonObject{{"US", QJsonArray{QJsonObject{{"certification", "R"}},
                        QJsonObject{{"certification", "NR"}}, QJsonObject{{"certification", "G"}}}}}}};
                else if (path.startsWith("/discover/movie") && path.contains("certification=G&"))
                    reply = {{"total_pages", 1}, {"results", QJsonArray{film(1, "Alpha", "2020-01-01"), film(2, "Same", "2001-01-01")}}};
                else if (path.startsWith("/discover/movie") && path.contains("certification=R&"))
                    reply = {{"total_pages", 1}, {"results", QJsonArray{film(3, "Same", "2001-05-05")}}};
                else if (path.startsWith("/search/movie?query=gamma"))
                    reply = {{"results", QJsonArray{film(7, "Gamma", "2018-01-01")}}};
                else if (path.startsWith("/search/movie?query=delta"))
                    reply = {{"results", QJsonArray{film(8, "Delta Force", "2018-01-01")}}};
                else if (path.startsWith("/movie/7/release_dates") || path.startsWith("/movie/8/release_dates"))
                    reply = {{"results", QJsonArray{QJsonObject{{"iso_3166_1", "US"},
                        {"release_dates", QJsonArray{QJsonObject{{"certification", "R"}}}}}}}};
                const QByteArray body = QJsonDocument(reply).toJson(QJsonDocument::Compact);
                sock->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
                            + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                sock->disconnectFromHost();
            });
        });
        qputenv("RELAY_TMDB_URL", QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()).toUtf8());
        auto item = [](const QString &id, const QString &title, const QString &year) {
            VodItem it;
            it.id = id; it.title = title; it.year = year; it.categoryId = QStringLiteral("1");
            return it;
        };
        QVector<VodItem> movies{item("a", "EN - Alpha", "2020"), item("s", "Same", "2001"),
                                item("g", "Gamma", "2018"), item("d", "Delta", "2018"),
                                item("s2", "Same", "2001"), item("u", "Same", "2001")};
        movies[4].tmdb = 2;   // TMDB's id: the G one, listed
        movies[5].tmdb = 9;   // not listed, and without a rating
        for (int i = 0; i < 320; ++i) movies.append(item(QStringLiteral("f%1").arg(i), QStringLiteral("Filler %1").arg(i), "1990"));
        {
            TmdbClient tmdb(dir.path());
            tmdb.setKey(QStringLiteral("k"));
            AgeRatings ages(dir.path(), &tmdb);
            ages.setPaused(true);
            ages.prepare(0, movies, 1);
            QTest::qWait(200);
            QCOMPARE(requests, 0);   // something plays: nothing is asked
            QCOMPARE(ages.ageOf(0, movies[0]), -1);
            ages.setPaused(false);
            QTRY_VERIFY_WITH_TIMEOUT(!ages.busy(), 30000);
            QCOMPARE(ages.ageOf(0, movies[0]), 0);    // listed as G
            QCOMPARE(ages.ageOf(0, movies[1]), 17);   // two of a name: the stricter
            QCOMPARE(ages.ageOf(0, movies[2]), 17);   // asked by itself
            QCOMPARE(ages.ageOf(0, movies[3]), -1);   // only another film found
            QCOMPARE(ages.ageOf(0, movies[4]), 0);    // no namesake's rating
            QCOMPARE(ages.ageOf(0, movies[5]), -1);
        }
        const int asked = requests;
        TmdbClient tmdb(dir.path());
        tmdb.setKey(QStringLiteral("k"));
        AgeRatings again(dir.path(), &tmdb);
        QCOMPARE(again.ageOf(0, movies[0]), 0);
        QCOMPARE(again.ageOf(0, movies[1]), 17);
        QCOMPARE(requests, asked);
        // The same id for another title (another playlist): not its age.
        QCOMPARE(again.ageOf(0, item("a", "Omega", "2020")), -1);
        // An id the server gives later: matched again by it, not by the name it
        // was rated by ("s" was 17). A page's rating, found by name, isn't taken.
        VodItem unrated = item("s", "Same", "2001");
        unrated.tmdb = 9;
        again.ageOf(0, unrated);
        QTRY_VERIFY_WITH_TIMEOUT(!again.busy(), 10000);
        QCOMPARE(again.ageOf(0, unrated), -1);
        again.record(0, unrated, QStringLiteral("G"));
        QCOMPARE(again.ageOf(0, unrated), -1);
        qunsetenv("RELAY_TMDB_URL");
    }

    // With an age limit a category is listed once it has something to show.
    void vod_age_limit_categories()
    {
        QTemporaryDir dir;
        UserLibrary lib(dir.filePath("library.json"));
        VodService vod(&lib, dir.filePath("vod"));
        QSet<QString> fine{QStringLiteral("Sunny Days")};
        QString opened;
        vod.setAgeCheck([] { return true; },
                        [&](int, const VodItem &item) { return !fine.contains(item.title); },
                        [] { return true; },
                        [&](int, const QString &id) { opened = id; });
        vod.setSource(M3uParser::parse(
            "#EXTM3U\n#EXTINF:-1,Live\nhttp://h/live/u/p/1.ts\n"
            "#EXTINF:-1 group-title=\"Thrillers\",Night Chase\nhttp://one/a.mp4\n"
            "#EXTINF:-1 group-title=\"Comedy\",Sunny Days\nhttp://one/b.mp4\n"
            "#EXTINF:-1 group-title=\"Comedy\",Grim Days\nhttp://one/c.mp4\n"));
        vod.ensureLoaded();
        QTRY_VERIFY(vod.loaded());
        auto listed = [&] {
            QStringList out;
            for (const QVariant &c : vod.categories())
                out << c.toMap().value("label").toString() + QLatin1Char('=') + c.toMap().value("count").toString();
            return out;
        };
        QTRY_COMPARE(listed(), (QStringList{"All movies=1", "Comedy=1"}));
        QVERIFY(vod.checkingAges());
        vod.setGridShown(true);
        vod.setCategory(vod.categories().at(1).toMap().value("id").toString());
        QVERIFY(!opened.isEmpty());
        QCOMPARE(vod.items()->count(), 1);
        // More become known: added where you are, without the list starting over.
        QSignalSpy reset(vod.items(), &QAbstractItemModel::modelReset);
        fine << QStringLiteral("Grim Days") << QStringLiteral("Night Chase");
        vod.refreshAges();
        QCOMPARE(vod.items()->count(), 2);
        QCOMPARE(reset.size(), 0);
        QCOMPARE(listed(), (QStringList{"All movies=3", "Thrillers=1", "Comedy=2"}));
        // Nothing left of the open one: it goes, and All is shown.
        fine = {QStringLiteral("Night Chase")};
        vod.refreshAges();
        QCOMPARE(vod.category(), QStringLiteral("all"));
        QCOMPARE(listed(), (QStringList{"All movies=1", "Thrillers=1"}));
    }

    void vod_for_you_page()
    {
        QTemporaryDir dir;
        UserLibrary lib(dir.filePath("library.json"));
        VodService vod(&lib, dir.filePath("vod"));
        vod.setSource(M3uParser::parse(
            "#EXTM3U\n#EXTINF:-1,Live\nhttp://h/live/u/p/1.ts\n"
            "#EXTINF:-1 group-title=\"Action\",Fist One\nhttp://one/a.mp4\n"
            "#EXTINF:-1 group-title=\"Action\",Fist Two\nhttp://one/b.mp4\n"
            "#EXTINF:-1 group-title=\"Documentaries\",Deep Sea\nhttp://one/c.mp4\n"
            "#EXTINF:-1 group-title=\"Documentaries\",High Peaks\nhttp://one/d.mp4\n"
            "#EXTINF:-1 group-title=\"Documentaries\",Old Roads\nhttp://one/e.mp4\n"
            "#EXTINF:-1 group-title=\"Anime\",Kick Show S01 E01\nhttp://h/series/u/p/11.mp4\n"
            "#EXTINF:-1 group-title=\"Anime\",Punch Show S01 E01\nhttp://h/series/u/p/12.mp4\n"));
        vod.ensureLoaded();
        QTRY_VERIFY(vod.loaded());
        auto idOf = [&](const QString &title) {
            const QVariantList hits = vod.search(title, 5);
            return hits.isEmpty() ? QString() : hits[0].toMap().value("id").toString();
        };
        const QString m1 = idOf("Fist One"), m2 = idOf("Fist Two"), d1 = idOf("Deep Sea");
        const QString s1 = idOf("Kick Show"), s2 = idOf("Punch Show");
        QVERIFY(!m1.isEmpty() && !s1.isEmpty() && !s2.isEmpty());
        vod.setPicks([=](int section) {
            QVector<VodService::PickRow> rows;
            if (section == 0) {
                rows.append({"Martial arts", {{m1, "why"}, {m2, "why"}}, true});
                rows.append({"Off your usual path", {{d1, "different"}}, false});
            } else {
                rows.append({"Martial arts", {{s1, "why"}, {s2, "why"}}, true});
                rows.append({"Shounen", {{s1, "why"}}, true});
                rows.append({"Off your usual path", {{s2, "different"}}, false});
            }
            return rows;
        });
        const QVariantList page = vod.forYouShelves(10);
        QStringList labels;
        for (const QVariant &v : page) labels << v.toMap().value("label").toString();
        // Movies and series in one row, taking turns; rows with fewer than three left out.
        QCOMPARE(labels, (QStringList{"Martial arts", "Documentaries"}));
        const QVariantList mixed = page[0].toMap().value("items").toList();
        QCOMPARE(mixed.size(), 4);
        QCOMPARE(mixed[0].toMap().value("kind").toString(), QString("movie"));
        QCOMPARE(mixed[1].toMap().value("kind").toString(), QString("series"));
        QCOMPARE(vod.forYouThreads(), (QStringList{"Martial arts", "Shounen"}));
        // Search on the Movies page finds series too.
        vod.setSection(0);
        vod.setFilter("show");
        QTRY_COMPARE(vod.rowAt(0).value("kind").toString(), QString("series"));
        QCOMPARE(vod.rowAt(1).value("kind").toString(), QString("series"));
        QVERIFY(vod.rowAt(2).isEmpty());
    }

    void vod_combined_sources()
    {
        QCOMPARE(VodService::qualityOf("Alpha (2020) [4K]"), 4);
        QCOMPARE(VodService::qualityOf("EN - Beta FHD"), 3);
        QCOMPARE(VodService::qualityOf("Gamma 720p"), 2);
        QCOMPARE(VodService::qualityOf("Hidden Figures"), 0);

        QTemporaryDir dir;
        UserLibrary lib(dir.filePath("library.json"));
        VodService vod(&lib, dir.filePath("vod"));
        vod.setCombine(true);
        vod.setOwnSource("p1", "Home");
        // This playlist: Alpha in HD, Beta twice (HD and FHD), a show with two episodes.
        vod.setSource(M3uParser::parse(
            "#EXTM3U\n#EXTINF:-1,Live\nhttp://h/live/u/p/1.ts\n"
            "#EXTINF:-1 group-title=\"Films\",Alpha (2020)\nhttp://one/alpha.mp4\n"
            "#EXTINF:-1 group-title=\"Films\",Beta\nhttp://one/beta.mp4\n"
            "#EXTINF:-1 group-title=\"Films FHD\",Beta FHD\nhttp://one/beta-fhd.mp4\n"
            "#EXTINF:-1 group-title=\"Shows\",Show S01 E01\nhttp://one/series/u/p/11.mp4\n"
            "#EXTINF:-1 group-title=\"Shows\",Show S01 E02\nhttp://one/series/u/p/12.mp4\n"));
        vod.ensureLoaded();
        QTRY_VERIFY(vod.loaded());
        QTRY_COMPARE(vod.movieCount(), 2);                     // Beta once (combined in the background)
        // Another playlist: Alpha in 4K, Delta, and the show with a third episode.
        vod.addExtraSource("p2", "Other", M3uParser::parse(
            "#EXTM3U\n#EXTINF:-1,Live\nhttp://h2/live/u/p/1.ts\n"
            "#EXTINF:-1 group-title=\"Movies\",EN - Alpha (2020) [4K]\nhttp://two/alpha4k.mp4\n"
            "#EXTINF:-1 group-title=\"Movies\",Delta\nhttp://two/delta.mp4\n"
            "#EXTINF:-1 group-title=\"Shows\",Show S01 E01\nhttp://two/series/u/p/21.mp4\n"
            "#EXTINF:-1 group-title=\"Shows\",Show S01 E02\nhttp://two/series/u/p/22.mp4\n"
            "#EXTINF:-1 group-title=\"Shows\",Show S01 E03\nhttp://two/series/u/p/23.mp4\n"));
        vod.ensureLoaded();
        QTRY_COMPARE(vod.movieCount(), 3);                     // Alpha, Beta, Delta
        QCOMPARE(vod.seriesCount(), 1);

        vod.setSort(2);
        QString alpha, delta;
        for (int i = 0; i < vod.items()->count(); ++i) {
            const QVariantMap r = vod.rowAt(i);
            if (r.value("title").toString().startsWith("Alpha")) alpha = r.value("id").toString();
            if (r.value("title").toString() == "Delta") delta = r.value("id").toString();
        }
        QVERIFY(!alpha.startsWith('@'));                       // this playlist's title
        QVERIFY(delta.startsWith("@p2:"));                     // only the other one has it
        const QVariantList src = vod.sources("movie", alpha);
        QCOMPARE(src.size(), 2);
        QCOMPARE(src[1].toMap().value("quality").toString(), QString("4K"));
        QVERIFY(src[1].toMap().value("best").toBool());
        QCOMPARE(src[1].toMap().value("name").toString(), QString("Other"));

        // Which version says it has sound in a language: from "EN - " in the title.
        QCOMPARE(src[1].toMap().value("language").toString(), QString("en"));
        QCOMPARE(src[0].toMap().value("language").toString(), QString());
        QCOMPARE(vod.sourceInLanguage("movie", alpha, "en", 0), 1);
        QCOMPARE(vod.sourceInLanguage("movie", alpha, "en-US", 0), 1);
        QCOMPARE(vod.sourceInLanguage("movie", alpha, "en", 1), -1);      // not the one already playing
        QCOMPARE(vod.sourceInLanguage("movie", alpha, "de", 0), -1);
        QCOMPARE(VodService::languageOf("DE - Der Pate"), QString("de"));
        QCOMPARE(VodService::languageOf("[FR] Le Parrain"), QString("fr"));
        QCOMPARE(VodService::languageOf("GER | Film"), QString("de"));
        QCOMPARE(VodService::languageOf("Movies (German)"), QString("de"));
        QCOMPARE(VodService::languageOf("Filme Deutsch HD"), QString("de"));
        QCOMPARE(VodService::languageOf("IT: Film"), QString("it"));
        QCOMPARE(VodService::languageOf("Hidden Figures"), QString());
        QCOMPARE(VodService::languageOf("Germany Is Calling"), QString());   // not a word of its own
        QCOMPARE(VodService::languageOf("XX - Film"), QString());
        // One stopped: another playlist's first, each once, not one that's recording.
        QCOMPARE(vod.nextSource("movie", alpha, {1}), 0);
        QCOMPARE(vod.nextSource("movie", alpha, {0}), 1);
        QCOMPARE(vod.nextSource("movie", alpha, {0, 1}), -1);
        vod.setBusyCheck([](const QString &id) { return id == QLatin1String("p2"); });
        QCOMPARE(vod.nextSource("movie", alpha, {0}), -1);
        vod.setBusyCheck({});

        // Plays from the best source (4K, the other playlist), or the one asked for.
        QSignalSpy details(&vod, &VodService::detailsReady);
        QSignalSpy ready(&vod, &VodService::playbackReady);
        vod.requestDetails("movie", alpha);
        QTRY_COMPARE(details.count(), 1);
        const QVariantMap d = details.takeFirst().first().toMap();
        vod.startPlayback(d);
        QTRY_COMPARE(ready.count(), 1);
        QVariantMap play = ready.takeFirst().first().toMap();
        QCOMPARE(play.value("url").toString(), QString("http://two/alpha4k.mp4"));
        QCOMPARE(play.value("sourceIndex").toInt(), 1);
        QCOMPARE(play.value("sourceCount").toInt(), 2);
        QCOMPARE(play.value("key").toString(), "movie:" + alpha);   // its place belongs to the title
        vod.startPlayback(d, -1, false, 0);
        QTRY_COMPARE(ready.count(), 1);
        QCOMPARE(ready.takeFirst().first().toMap().value("url").toString(), QString("http://one/alpha.mp4"));
        // Carrying on by itself from another source: where it stopped, and marked as nobody's choice.
        QVERIFY(!play.contains("automatic"));
        vod.switchSource(play, 0, 1234, true);
        QTRY_COMPARE(ready.count(), 1);
        {
            const QVariantMap on = ready.takeFirst().first().toMap();
            QCOMPARE(on.value("url").toString(), QString("http://one/alpha.mp4"));
            QCOMPARE(on.value("start").toDouble(), 1234.0);
            QCOMPARE(on.value("key"), play.value("key"));
            QVERIFY(on.value("automatic").toBool());
        }
        // Switching carries on where it was.
        vod.switchSource(play, 0, 321);
        QTRY_COMPARE(ready.count(), 1);
        play = ready.takeFirst().first().toMap();
        QCOMPARE(play.value("url").toString(), QString("http://one/alpha.mp4"));
        QCOMPARE(play.value("start").toDouble(), 321.0);

        // A title only the other playlist has: its page and its address.
        vod.requestDetails("movie", delta);
        QTRY_COMPARE(details.count(), 1);
        const QVariantMap dd = details.takeFirst().first().toMap();
        QCOMPARE(dd.value("id").toString(), delta);
        QCOMPARE(dd.value("url").toString(), QString("http://two/delta.mp4"));
        QCOMPARE(dd.value("key").toString(), "movie:" + delta);

        // The same episode from the other source.
        const QString show = vod.shelves(10).isEmpty() ? QString() : QString();
        Q_UNUSED(show);
        vod.setSection(1);
        const QString series = vod.rowAt(0).value("id").toString();
        QCOMPARE(vod.sources("series", series).size(), 2);
        vod.requestDetails("series", series);
        QTRY_COMPARE(details.count(), 1);
        const QVariantMap sd = details.takeFirst().first().toMap();
        vod.startPlayback(sd, 1, false, 1);
        QTRY_COMPARE(ready.count(), 1);
        play = ready.takeFirst().first().toMap();
        QCOMPARE(play.value("url").toString(), QString("http://two/series/u/p/22.mp4"));
        QCOMPARE(play.value("episode").toInt(), 2);

        // Off: just this playlist (Beta twice again).
        vod.setCombine(false);
        vod.setSection(0);
        QCOMPARE(vod.movieCount(), 3);
        QCOMPARE(vod.items()->count(), 3);
        QVERIFY(vod.sources("movie", alpha).isEmpty());
        vod.setCombine(true);
    }

    void vod_service_m3u_progress_and_favorites()
    {
        QTemporaryDir dir;
        UserLibrary lib(dir.filePath("library.json"));
        VodService vod(&lib, dir.filePath("vod"));
        const PlaylistResult r = M3uParser::parse(
            "#EXTM3U\n#EXTINF:-1,Live\nhttp://h/live/u/p/1.ts\n"
            "#EXTINF:-1 group-title=\"Films\",Alpha Film\nhttp://cdn/a.mp4\n"
            "#EXTINF:-1 group-title=\"Films\",Beta Film\nhttp://cdn/b.mp4\n"
            "#EXTINF:-1 group-title=\"Other\",Gamma\nhttp://cdn/c.mkv\n"
            "#EXTINF:-1 group-title=\"Shows\",Show S01 E01\nhttp://h/series/u/p/1.mp4\n"
            "#EXTINF:-1 group-title=\"Shows\",Show S01 E02\nhttp://h/series/u/p/2.mp4\n");
        vod.setSource(r);
        QVERIFY(vod.available());
        QSignalSpy state(&vod, &VodService::stateChanged);
        vod.ensureLoaded();
        QTRY_VERIFY(vod.loaded());
        QCOMPARE(vod.movieCount(), 3);
        QCOMPARE(vod.seriesCount(), 1);
        QCOMPARE(vod.items()->count(), 3);

        vod.setFilter(QStringLiteral("film"));
        QCOMPARE(vod.items()->count(), 2);
        vod.setFilter(QString());
        vod.setCategory(QStringLiteral("c:Other"));
        QCOMPARE(vod.items()->count(), 1);
        vod.setCategory(QStringLiteral("all"));
        vod.setSort(2);
        QCOMPARE(vod.rowAt(0).value("title").toString(), QStringLiteral("Alpha Film"));

        // Movie: details, playback, progress -> Continue watching.
        QSignalSpy details(&vod, &VodService::detailsReady);
        const QString alpha = vod.rowAt(0).value("id").toString();
        vod.requestDetails(QStringLiteral("movie"), alpha);
        QTRY_COMPARE(details.count(), 1);
        QVariantMap d = details.takeFirst().first().toMap();
        QCOMPARE(d.value("url").toString(), QStringLiteral("http://cdn/a.mp4"));
        QVariantMap play = vod.playback(d);
        QCOMPARE(play.value("start").toDouble(), 0.0);
        {   // A private session keeps nothing: no progress, so no Continue watching.
            Profiles::setPrivateSessionForTest(true);
            vod.saveProgress(play, 600, 6000);
            Profiles::setPrivateSessionForTest(false);
            QVERIFY(lib.vodProgress(play.value("key").toString()).isEmpty());
        }
        vod.saveProgress(play, 600, 6000);
        bool hasContinue = false;
        for (const QVariant &c : vod.categories())
            if (c.toMap().value("id") == QLatin1String("continue")) hasContinue = c.toMap().value("count").toInt() == 1;
        QVERIFY(hasContinue);
        vod.setCategory(QStringLiteral("continue"));
        QCOMPARE(vod.items()->count(), 1);
        QCOMPARE(vod.rowAt(0).value("subtitle").toString(), QStringLiteral("90 min left"));
        vod.requestDetails(QStringLiteral("movie"), alpha);
        QTRY_COMPARE(details.count(), 1);
        d = details.takeFirst().first().toMap();
        QCOMPARE(vod.playback(d).value("start").toDouble(), 595.0);     // resumes a little earlier
        QCOMPARE(vod.playback(d, -1, true).value("start").toDouble(), 0.0);
        vod.saveProgress(play, 5500, 6000);                            // >= 90 %: watched
        QCOMPARE(vod.items()->count(), 0);

        // Series: episodes, next episode, "up next" in Continue watching.
        vod.setSection(1);
        vod.setCategory(QStringLiteral("all"));
        QCOMPARE(vod.items()->count(), 1);
        const QString show = vod.rowAt(0).value("id").toString();
        vod.requestDetails(QStringLiteral("series"), show);
        QTRY_COMPARE(details.count(), 1);
        d = details.takeFirst().first().toMap();
        QCOMPARE(d.value("episodes").toList().size(), 2);
        QCOMPARE(d.value("resumeIndex").toInt(), 0);
        const QVariantMap ep1 = vod.playback(d);
        QCOMPARE(ep1.value("subtitle").toString(), QStringLiteral("S1 E1"));
        const QVariantMap ep2 = vod.nextEpisode(ep1);
        QCOMPARE(ep2.value("episode").toInt(), 2);
        QVERIFY(vod.nextEpisode(ep2).isEmpty());
        QSignalSpy queued(&vod, &VodService::continueChanged);
        vod.saveProgress(ep1, 1300, 1400);   // finished: E2 is queued (once the lookup answers)
        vod.setCategory(QStringLiteral("continue"));
        QCOMPARE(vod.items()->count(), 1);
        QCOMPARE(vod.rowAt(0).value("subtitle").toString(), QStringLiteral("Next episode"));   // until then
        QTRY_COMPARE(queued.count(), 1);
        QCOMPARE(vod.rowAt(0).value("subtitle").toString(), QStringLiteral("Next: S1 E2"));
        QVERIFY(vod.shelves(10).value(0).toMap().value("items").toList().value(0).toMap().value("upNext").toBool());
        vod.requestDetails(QStringLiteral("series"), show);
        QTRY_COMPARE(details.count(), 1);
        QCOMPARE(details.takeFirst().first().toMap().value("resumeIndex").toInt(), 1);
        vod.forgetProgress(QStringLiteral("series:") + show);
        QCOMPARE(vod.items()->count(), 0);

        // Favorites survive a restart of the library.
        QVERIFY(vod.toggleFavorite(QStringLiteral("series"), show));
        vod.setCategory(QStringLiteral("favorites"));
        QCOMPARE(vod.items()->count(), 1);
        QVERIFY(vod.items()->data(vod.items()->index(0), VodModel::FavoriteRole).toBool());
        lib.saveNow();
        UserLibrary again(dir.filePath("library.json"));
        QVERIFY(again.isVodFavorite(QStringLiteral("series:") + show));
        QCOMPARE(again.vodFavorite(QStringLiteral("series:") + show).value("title").toString(), QStringLiteral("Show"));
        QVERIFY(!again.vodProgress(QStringLiteral("movie:") + alpha).isEmpty());
    }

    void catchup_urls()
    {
        Catchup::Account acc;
        acc.server = QStringLiteral("http://tv.example:8080");
        acc.username = QStringLiteral("me");
        acc.password = QStringLiteral("p@ss");
        acc.zone = QTimeZone("Europe/London");
        QCOMPARE(Catchup::streamIdFromUrl(QStringLiteral("http://h:80/live/u/p/1234.ts")), QStringLiteral("1234"));
        QCOMPARE(Catchup::streamIdFromUrl(QStringLiteral("http://h:80/u/p/987")), QStringLiteral("987"));
        QCOMPARE(Catchup::streamIdFromUrl(QStringLiteral("http://h/live/news.m3u8")), QString());

        Channel ch;
        ch.url = QStringLiteral("http://tv.example:8080/live/me/p%40ss/1234.ts");
        ch.catchupType = QStringLiteral("xc");
        ch.catchupDays = 3;
        // 2026-07-01 18:00:30 UTC = 19:00 in London (summer time), 60 min show.
        const qint64 start = QDateTime(QDate(2026, 7, 1), QTime(18, 0, 30), QTimeZone::utc()).toSecsSinceEpoch();
        int adjust = -1;
        QCOMPARE(Catchup::url(ch, start, start + 3570, start + 7200, acc, &adjust),
                 QStringLiteral("http://tv.example:8080/timeshift/me/p%40ss/60/2026-07-01:19-00/1234.ts"));
        QCOMPARE(adjust, 30);
        // In winter London is UTC+0.
        const qint64 winter = QDateTime(QDate(2026, 1, 10), QTime(20, 15), QTimeZone::utc()).toSecsSinceEpoch();
        QVERIFY(Catchup::url(ch, winter, winter + 1800, winter + 3600, acc).contains(QStringLiteral("/30/2026-01-10:20-15/")));
        // No zone name: use the server clock's offset.
        Catchup::Account off = acc;
        off.zone = QTimeZone();
        off.offsetSecs = -5 * 3600;
        QVERIFY(Catchup::url(ch, winter, winter + 1800, winter + 3600, off).contains(QStringLiteral("2026-01-10:15-15")));
        // Without an account, "xc" isn't usable.
        QVERIFY(!Catchup::supported(ch, Catchup::Account{}));

        // M3U templates
        Channel m;
        m.url = QStringLiteral("http://cdn/ch/index.m3u8");
        m.catchupDays = 2;
        m.catchupType = QStringLiteral("default");
        m.catchupSource = QStringLiteral("http://cdn/ch/archive-{utc}-{duration}.m3u8?end=${end}&d={Y}{m}{d}{H}{M}&now={lutc}&x={unknown}");
        QCOMPARE(Catchup::url(m, 1000, 4600, 9000, Catchup::Account{}),
                 QStringLiteral("http://cdn/ch/archive-1000-3600.m3u8?end=4600&d=197001010016&now=9000&x={unknown}"));
        m.catchupType = QStringLiteral("append");
        m.catchupSource = QStringLiteral("?utc={utc}&lutc={lutc}&min={duration:60}");
        QCOMPARE(Catchup::url(m, 1000, 4600, 9000, Catchup::Account{}),
                 QStringLiteral("http://cdn/ch/index.m3u8?utc=1000&lutc=9000&min=60"));
        m.catchupType = QStringLiteral("shift");
        QCOMPARE(Catchup::url(m, 1000, 4600, 9000, Catchup::Account{}),
                 QStringLiteral("http://cdn/ch/index.m3u8?utc=1000&lutc=9000"));
        // The other names for it, with and without the playlist's own template.
        for (const char *type : {"timeshift", "archive"}) {
            m.catchupType = QString::fromLatin1(type);
            m.catchupSource.clear();
            QCOMPARE(Catchup::url(m, 1000, 4600, 9000, Catchup::Account{}), QStringLiteral("http://cdn/ch/index.m3u8?utc=1000&lutc=9000"));
            QVERIFY(Catchup::supported(m, Catchup::Account{}));
            m.catchupSource = QStringLiteral("http://cdn/ch/archive-{utc}-{duration}.ts");
            QCOMPARE(Catchup::url(m, 1000, 4600, 9000, Catchup::Account{}), QStringLiteral("http://cdn/ch/archive-1000-3600.ts"));
            m.catchupSource = QStringLiteral("?start={utc}");
            QCOMPARE(Catchup::url(m, 1000, 4600, 9000, Catchup::Account{}), QStringLiteral("http://cdn/ch/index.m3u8?start=1000"));
        }
        m.url = QStringLiteral("http://cdn/ch/index.m3u8?token=1");
        QCOMPARE(Catchup::url(m, 1000, 4600, 9000, Catchup::Account{}), QStringLiteral("http://cdn/ch/index.m3u8?token=1&start=1000"));
        m.url = QStringLiteral("http://cdn/ch/index.m3u8");
        m.catchupType = QStringLiteral("shift");
        m.catchupSource.clear();
        m.catchupType = QStringLiteral("flussonic");
        QCOMPARE(Catchup::url(m, 1000, 4600, 9000, Catchup::Account{}),
                 QStringLiteral("http://cdn/ch/index-1000-3600.m3u8"));
        m.url = QStringLiteral("http://cdn/ch/mpegts?token=1");
        QCOMPARE(Catchup::url(m, 1000, 4600, 9000, Catchup::Account{}),
                 QStringLiteral("http://cdn/ch/timeshift_abs-1000.ts?token=1"));
        m.catchupType = QStringLiteral("vod");   // not a type we know
        QVERIFY(Catchup::url(m, 1000, 4600, 9000, Catchup::Account{}).isEmpty());
        QCOMPARE(Catchup::expand(QStringLiteral("{utc:Y-m-d H:M:S}"), 0, 0, 0), QStringLiteral("1970-01-01 00:00:00"));
    }

    void catchup_server_info()
    {
        const auto a = XtreamParser::parseAuth(
            "{\"user_info\":{\"auth\":1,\"status\":\"Active\"},"
            "\"server_info\":{\"timezone\":\"America/New_York\",\"time_now\":\"2026-11-09 16:20:11\"}}");
        QVERIFY(a.ok);
        QCOMPARE(a.timezone, QStringLiteral("America/New_York"));
        QCOMPARE(a.timeNow, QStringLiteral("2026-11-09 16:20:11"));
        const auto days = XtreamParser::parseArchiveDays(
            "[{\"stream_id\":1,\"tv_archive\":1,\"tv_archive_duration\":\"5\"},"
            "{\"stream_id\":\"2\",\"tv_archive\":0,\"tv_archive_duration\":3},"
            "{\"stream_id\":3,\"tv_archive\":\"1\",\"tv_archive_duration\":0}]");
        QCOMPARE(days.size(), 1);
        QCOMPARE(days.value(QStringLiteral("1")), 5);
    }

    void catchup_model_and_player()
    {
        AppSettings settings;
        settings.clearSource();
        ChannelModel model;
        // get.php style playlist: no catch-up attributes in the entries.
        model.setPlaylist(M3uParser::parse(
            "#EXTM3U\n#EXTINF:-1 group-title=\"A\",One\nhttp://tv:80/u/p/11\n"
            "#EXTINF:-1 group-title=\"A\",Two\nhttp://tv:80/u/p/22\n"));
        CatchupService catchup(&model);
        PlayerController player(&model, &settings);
        player.setCatchup(&catchup);
        const double now = double(QDateTime::currentMSecsSinceEpoch());
        QVERIFY(!catchup.available(0, now - 3600000));

        QCOMPARE(model.applyArchiveDays({{QStringLiteral("11"), 2}}), 1);
        // Days known, but no account yet: still unavailable.
        QVERIFY(!catchup.available(0, now - 3600000));
        Catchup::Account acc;
        acc.server = QStringLiteral("http://tv:80");
        acc.username = QStringLiteral("u");
        acc.password = QStringLiteral("p");
        acc.zone = QTimeZone::utc();
        catchup.setAccount(acc);
        QCOMPARE(catchup.channelCount(), 1);
        QVERIFY(catchup.available(0, now - 3600000));
        QVERIFY(!catchup.available(0, now - 3 * 86400000.0));   // older than the archive
        QVERIFY(!catchup.available(0, now + 60000));             // not aired yet
        QVERIFY(!catchup.available(1, now - 3600000));           // no archive
        QCOMPARE(model.data(model.index(0), ChannelModel::CatchupDaysRole).toInt(), 2);
        QCOMPARE(model.data(model.index(1), ChannelModel::CatchupDaysRole).toInt(), 0);

        QSignalSpy vod(&player, &PlayerController::vodRequested);
        const double start = now - 2 * 3600000.0 - 15000;   // started 2 h ago (15 s past a minute or so)
        const QVariantMap show{{"title", QStringLiteral("News")}, {"start", start}, {"stop", start + 3600000.0}};
        QVERIFY(player.playCatchup(0, show, 600));
        QCOMPARE(vod.count(), 1);
        QVERIFY(player.vodActive());
        QCOMPARE(player.currentIndex(), 0);
        const QString url = vod.takeFirst().first().toString();
        QVERIFY(url.startsWith(QStringLiteral("http://tv:80/timeshift/u/p/")));
        QVERIFY(url.endsWith(QStringLiteral("/11.ts")));
        QCOMPARE(player.vod().value("programmeStart").toDouble(), start);
        QCOMPARE(player.vod().value("offset").toDouble(), 600.0);
        // Seeking asks again from the new time, within the same show.
        player.seekCatchup(1200);
        QCOMPARE(vod.count(), 1);
        QCOMPARE(player.vod().value("offset").toDouble(), 1200.0);
        QCOMPARE(player.vod().value("programmeStop").toDouble(), start + 3600000.0);
        // No archive on channel 2.
        QVERIFY(!player.playCatchup(1, show, 0));
        player.stopVod();
        QVERIFY(!player.vodActive());
    }

    void hls_playlists()
    {
        const auto master = Hls::parse(
            "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=800000\nlow/index.m3u8\n"
            "#EXT-X-STREAM-INF:BANDWIDTH=4000000,RESOLUTION=1920x1080\nhigh/index.m3u8\n",
            QUrl(QStringLiteral("http://cdn/ch/master.m3u8")));
        QVERIFY(master.valid && master.master);
        QCOMPARE(master.variants.first(), QUrl(QStringLiteral("http://cdn/ch/high/index.m3u8")));
        const auto media = Hls::parse(
            "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:120\n"
            "#EXTINF:4.0,\nseg120.ts\n#EXTINF:4.0,\nhttp://other/seg121.ts\n",
            QUrl(QStringLiteral("http://cdn/ch/high/index.m3u8")));
        QVERIFY(!media.master);
        QCOMPARE(media.segments.size(), 2);
        QCOMPARE(media.segments[0].sequence, qint64(120));
        QCOMPARE(media.segments[0].url, QUrl(QStringLiteral("http://cdn/ch/high/seg120.ts")));
        QCOMPARE(media.segments[1].url, QUrl(QStringLiteral("http://other/seg121.ts")));
        QCOMPARE(media.targetDuration, 4.0);
        QVERIFY(Hls::parse("#EXTM3U\n#EXT-X-KEY:METHOD=AES-128,URI=\"k\"\n", QUrl()).encrypted);
        QVERIFY(!Hls::parse("#EXTM3U\n#EXT-X-KEY:METHOD=NONE\n", QUrl()).encrypted);
        QVERIFY(!Hls::parse("<html>", QUrl()).valid);
        QVERIFY(Hls::looksLikeHls(QUrl(QStringLiteral("http://h/a/index.m3u8?t=1"))));
        QVERIFY(!Hls::looksLikeHls(QUrl(QStringLiteral("http://h/live/u/p/1.ts"))));
    }

    void recorder_ts_and_hls()
    {
        StreamServer server;
        QNetworkAccessManager net;
        QTemporaryDir dir;

        Recorder ts(&net, QUrl(server.base() + QStringLiteral("/live.ts")), {}, {}, dir.filePath("a.ts"));
        ts.start();
        QTRY_VERIFY_WITH_TIMEOUT(ts.bytes() > 200000, 5000);
        QCOMPARE(ts.state(), Recorder::State::Recording);
        ts.stop();
        QCOMPARE(ts.state(), Recorder::State::Finished);
        QCOMPARE(QFileInfo(dir.filePath("a.ts")).size(), ts.bytes());

        // HLS: starts near live (last 3 segments), then follows new ones.
        Recorder hls(&net, QUrl(server.base() + QStringLiteral("/hls.m3u8")), {}, {}, dir.filePath("b.ts"));
        hls.start();
        QTRY_VERIFY_WITH_TIMEOUT(hls.bytes() >= 5000, 8000);
        hls.stop();
        QCOMPARE(hls.state(), Recorder::State::Finished);
        QCOMPARE(QFileInfo(dir.filePath("b.ts")).size() % 1000, 0);

        // Nothing there: retries, then fails on stop with nothing saved.
        Recorder bad(&net, QUrl(server.base() + QStringLiteral("/missing.ts")), {}, {}, dir.filePath("c.ts"));
        bad.start();
        QTRY_COMPARE_WITH_TIMEOUT(bad.state(), Recorder::State::Retrying, 3000);
        bad.stop();
        QCOMPARE(bad.state(), Recorder::State::Failed);
    }

    // A reminder is its maker's: nobody else sees it or is interrupted by it.
    void reminders_belong_to_a_profile()
    {
        QTemporaryDir dir;
        ChannelModel model;
        model.setPlaylist(M3uParser::parse("#EXTM3U\n#EXTINF:-1,One\nhttp://127.0.0.1:1/one.ts\n"));
        const double now = double(QDateTime::currentMSecsSinceEpoch());
        const QVariantMap later{{"title", QStringLiteral("Later")}, {"start", now + 7200000}, {"stop", now + 9000000}};
        const QVariantMap soon{{"title", QStringLiteral("Soon")}, {"start", now + 62000}, {"stop", now + 1830000}};
        // One from before profiles is the main one's.
        QFile old(dir.filePath(QStringLiteral("schedule.json")));
        QVERIFY(old.open(QIODevice::WriteOnly));
        old.write(QStringLiteral("{\"items\":[{\"id\":\"o\",\"type\":\"reminder\",\"status\":\"scheduled\",\"title\":\"Old\",\"start\":%1,\"stop\":%2}]}")
                      .arg(qint64(now / 1000) + 9000).arg(qint64(now / 1000) + 9900).toUtf8());
        old.close();
        ScheduleService schedule(&model, nullptr, dir.path(), dir.filePath("Recordings"));
        QSignalSpy due(&schedule, &ScheduleService::reminderDue);
        QSignalSpy missed(&schedule, &ScheduleService::reminderMissed);
        QCOMPARE(schedule.items().size(), 1);
        schedule.setProfile(QStringLiteral("p2"));
        QVERIFY(schedule.items().isEmpty());
        QVERIFY(!schedule.addReminder(0, later).isEmpty());
        QVERIFY(!schedule.addReminder(0, soon).isEmpty());   // due in two seconds
        schedule.setProfile(QStringLiteral("main"));
        QCOMPARE(schedule.markFor(0, later.value("start").toDouble()), QString());
        QCOMPARE(schedule.idFor(0, later.value("start").toDouble()), QString());
        QTest::qWait(2500);
        schedule.tick();
        QCOMPARE(due.count(), 0);
        QCOMPARE(missed.count(), 1);
        QCOMPARE(missed.first().first().toMap().value("profile").toString(), QStringLiteral("p2"));
        schedule.setProfile(QStringLiteral("p2"));
        QCOMPARE(schedule.items().size(), 1);
        QCOMPARE(schedule.markFor(0, later.value("start").toDouble()), QStringLiteral("reminder"));
    }

    // Anything that can be signed out of keeps a notice in the bell until it works again: a profile's
    // own (Trakt) in its bell, the household's in every profile that can open Settings, never a kid's.
    void sign_in_notices_stay_until_it_works()
    {
        QTemporaryDir dir;
        Notices notices(dir.path());
        SignInNotices signIns(&notices, [] { return QStringList{"main", "p2", "p3"}; },
                              [](const QString &id) { return id == "p3"; });
        auto ids = [&](const QString &profile) {
            notices.setProfile(profile);
            QStringList out;
            for (const QVariant &v : notices.items()) out << v.toMap().value("id").toString();
            return out;
        };
        signIns.lost(QStringLiteral("tmdb"));
        signIns.lost(QStringLiteral("tmdb"));                        // said twice: one notice
        signIns.lost(QStringLiteral("playlist"), QStringLiteral("p9"), QStringLiteral("Evening"));
        QCOMPARE(ids("main").size(), 2);
        QCOMPARE(ids("p2").size(), 2);
        QCOMPARE(ids("p3").size(), 0);                                // a kids profile can't open Settings
        notices.setProfile("main");
        QCOMPARE(notices.items().first().toMap().value("kind").toString(), QStringLiteral("signin"));
        QCOMPARE(notices.items().first().toMap().value("data").toMap().value("name").toString(), QStringLiteral("Evening"));
        signIns.ok(QStringLiteral("tmdb"));
        QCOMPARE(ids("main"), QStringList{"signin|playlist|p9"});
        QCOMPARE(ids("p2"), QStringList{"signin|playlist|p9"});
        signIns.ok(QStringLiteral("tmdb"));                           // already clear: nothing more to do
        signIns.lost(QStringLiteral("tmdb"));                         // and lost again, it's back
        QCOMPARE(ids("p2").size(), 2);
        // One profile's own sign-in (Trakt): only its bell, and a kids profile gets none.
        signIns.lostFor(QStringLiteral("p2"), QStringLiteral("trakt"));
        signIns.lostFor(QStringLiteral("p3"), QStringLiteral("trakt"));
        QVERIFY(ids("p2").contains("signin|trakt"));
        QVERIFY(!ids("main").contains("signin|trakt"));
        QCOMPARE(ids("p3").size(), 0);
        // Working again takes it away from that profile alone, whichever bell is open.
        notices.setProfile("main");
        signIns.okFor(QStringLiteral("p2"), QStringLiteral("trakt"));
        QVERIFY(!ids("p2").contains("signin|trakt"));
        QVERIFY(ids("p2").contains("signin|tmdb"));
    }

    void notices_are_each_profiles_own()
    {
        QTemporaryDir dir;
        Notices notices(dir.path());
        QSignalSpy added(&notices, &Notices::added);
        notices.add(QStringLiteral("main"), QStringLiteral("reminder"), QStringLiteral("a"), {{"title", "Mine"}});
        notices.add(QStringLiteral("p2"), QStringLiteral("reminder"), QStringLiteral("b"), {{"title", "Theirs"}});
        QCOMPARE(added.count(), 2);
        QCOMPARE(notices.items().size(), 1);
        QCOMPARE(notices.unseen(), 1);
        notices.markSeen();
        QCOMPARE(notices.unseen(), 0);
        notices.putOffUpdate(QStringLiteral("9.0"));
        notices.putOffUpdate(QStringLiteral("9.1"));      // one, the newest
        QCOMPARE(notices.items().size(), 2);
        notices.setProfile(QStringLiteral("p2"));
        QCOMPARE(notices.items().size(), 1);
        QCOMPARE(notices.items().first().toMap().value("data").toMap().value("title").toString(), QStringLiteral("Theirs"));
        notices.clear();
        Notices again(dir.path());                        // kept between starts
        QCOMPARE(again.items().size(), 2);
        again.remove(QStringLiteral("a"));
        QCOMPARE(again.items().size(), 1);
    }

    void new_episodes_are_the_extra_ones()
    {
        QSettings().remove(QStringLiteral("profiles"));
        int episodes = 8;
        bool playing = false;
        NewEpisodes check([&](const QString &, std::function<void(int)> done) { done(episodes); },
                          [&] { return playing; });
        check.setInterval(10);
        QSignalSpy found(&check, &NewEpisodes::found);
        const QVector<NewEpisodes::Series> series{{QStringLiteral("7"), QStringLiteral("Show"), QString()}};
        check.check(QStringLiteral("main"), QStringLiteral("a"), series);
        QTest::qWait(60);
        QCOMPARE(found.count(), 0);          // the first count is remembered
        episodes = 10;
        playing = true;
        check.check(QStringLiteral("main"), QStringLiteral("a"), series);
        QTest::qWait(60);
        QCOMPARE(found.count(), 0);          // not while something plays
        playing = false;
        QTRY_COMPARE(found.count(), 1);
        QCOMPARE(found.first().at(4).toInt(), 2);
        for (int n : {8, 10}) {              // a short answer, then the full one again
            episodes = n;
            check.check(QStringLiteral("main"), QStringLiteral("a"), series);
            QTest::qWait(60);
        }
        QCOMPARE(found.count(), 1);
        QSettings().remove(QStringLiteral("profiles"));
    }

    void schedule_reminders_and_recordings()
    {
        StreamServer server;
        QTemporaryDir dir;
        ChannelModel model;
        model.setPlaylist(M3uParser::parse(
            "#EXTM3U\n#EXTINF:-1 group-title=\"A\",One\n" + (server.base() + QStringLiteral("/live.ts")).toUtf8() + "\n"
            "#EXTINF:-1 group-title=\"A\",Two\nhttp://127.0.0.1:1/none.ts\n"));
        const double now = double(QDateTime::currentMSecsSinceEpoch());
        {
            ScheduleService schedule(&model, nullptr, dir.path(), dir.filePath("Recordings"));
            QSignalSpy due(&schedule, &ScheduleService::reminderDue);

            // Reminder for a show starting in 30 s: due now (fires a minute early).
            const QVariantMap soon{{"title", QStringLiteral("Soon Show")}, {"start", now + 30000}, {"stop", now + 1830000}};
            QVERIFY(!schedule.addReminder(0, soon).isEmpty());
            QCOMPARE(due.count(), 1);
            QCOMPARE(due.first().first().toMap().value("title").toString(), QStringLiteral("Soon Show"));
            QVERIFY(schedule.items().isEmpty());
            // Reminder for later stays, and is shown in the guide.
            const QVariantMap later{{"title", QStringLiteral("Later")}, {"start", now + 7200000}, {"stop", now + 9000000}};
            const QString rid = schedule.addReminder(1, later);
            QCOMPARE(schedule.markFor(1, later.value("start").toDouble()), QStringLiteral("reminder"));
            QCOMPARE(schedule.addReminder(1, later), rid);   // no duplicates
            // No reminders for shows that have started.
            QVERIFY(schedule.addReminder(0, {{"title", "x"}, {"start", now - 1000}, {"stop", now + 1000}}).isEmpty());

            // Recording a show that's on: starts straight away.
            const QVariantMap on{{"title", QStringLiteral("News: Live?")}, {"start", now - 600000}, {"stop", now + 600000}};
            const QString id = schedule.addRecording(0, on);
            QVERIFY(!id.isEmpty());
            QCOMPARE(schedule.recordingCount(), 1);
            QCOMPARE(schedule.markFor(0, on.value("start").toDouble()), QStringLiteral("recording"));
            QTRY_VERIFY_WITH_TIMEOUT(schedule.item(id).value("bytes").toDouble() > 100000, 5000);
            const QString file = schedule.item(id).value("file").toString();
            QVERIFY(file.contains(QStringLiteral("News_ Live_ - One - ")));
            schedule.stopRecording(id);
            QCOMPARE(schedule.recordingCount(), 0);
            QCOMPARE(schedule.item(id).value("status").toString(), QStringLiteral("done"));
            QVERIFY(QFileInfo(file).size() > 100000);

            // A show already over can't be recorded; a future one waits.
            QVERIFY(schedule.addRecording(0, {{"title", "old"}, {"start", now - 7200000}, {"stop", now - 3600000}}).isEmpty());
            const QString fut = schedule.addRecording(1, later);
            QCOMPARE(schedule.item(fut).value("status").toString(), QStringLiteral("scheduled"));
            QCOMPARE(schedule.recordingCount(), 0);
        }
        // Everything survives a restart; deleting removes the file.
        ScheduleService again(&model, nullptr, dir.path(), dir.filePath("Recordings"));
        QCOMPARE(again.items().size(), 3);   // reminder, finished recording, scheduled recording
        QString doneId, doneFile;
        for (const QVariant &v : again.items()) {
            const QVariantMap m = v.toMap();
            if (m.value("status") == QLatin1String("done")) { doneId = m.value("id").toString(); doneFile = m.value("file").toString(); }
        }
        QVERIFY(QFileInfo::exists(doneFile));
        again.remove(doneId, true);
        QCOMPARE(again.items().size(), 2);
        // The file waits a while, so a delete can be undone with the recording in one piece.
        QVERIFY(QFileInfo::exists(doneFile));
        QVERIFY(again.canUndo());
        QVERIFY(again.undo());
        QCOMPARE(again.items().size(), 3);
        QVERIFY(QFileInfo::exists(doneFile));
        QVERIFY(!again.undo());                 // nothing more to bring back
        again.remove(doneId, true);
        // A new delete settles the one before it: its file goes for good.
        const QString other = again.items().first().toMap().value("id").toString();
        again.remove(other, false);
        QVERIFY(!QFileInfo::exists(doneFile));
        QVERIFY(again.undo());                  // only the newest can be undone
        QCOMPARE(again.items().size(), 2);
    }

    // Undo brings back a reminder, a recording or a whole series rule where it was, and what is
    // cancelled for good (the file, an airing that stays cancelled) happens only once it is too late.
    void schedule_delete_can_be_undone()
    {
        QTemporaryDir dir;
        ChannelModel model;
        model.setPlaylist(M3uParser::parse("#EXTM3U\n#EXTINF:-1 group-title=\"A\",One\nhttp://127.0.0.1:1/a.ts\n"));
        const double now = double(QDateTime::currentMSecsSinceEpoch());
        ScheduleService schedule(&model, nullptr, dir.path(), dir.filePath("R"), QStringLiteral("p1"));
        QSignalSpy due(&schedule, &ScheduleService::reminderDue);
        const QString first = schedule.addRecording(0, {{"title", "First"}, {"start", now + 7200000}, {"stop", now + 10800000}});
        const QString second = schedule.addRecording(0, {{"title", "Second"}, {"start", now + 14400000}, {"stop", now + 18000000}});
        QVERIFY(!first.isEmpty() && !second.isEmpty());
        QStringList order;
        for (const QVariant &v : schedule.items()) order << v.toMap().value("id").toString();
        QCOMPARE(order.size(), 2);

        // Gone while it waits (the guide shows no mark), and back in its place.
        schedule.remove(order.first(), false);
        QCOMPARE(schedule.items().size(), 1);
        QVERIFY(schedule.undo());
        QStringList again;
        for (const QVariant &v : schedule.items()) again << v.toMap().value("id").toString();
        QCOMPARE(again, order);

        // Nothing waits forever: after the time is up it can't be undone.
        schedule.remove(order.last(), false);
        QVERIFY(schedule.canUndo());
        schedule.shutdown();
        QVERIFY(!schedule.canUndo());
        QVERIFY(!schedule.undo());
        QCOMPARE(schedule.items().size(), 1);
        QCOMPARE(due.count(), 0);
    }

    void recordings_folder_stays_with_its_device()
    {
        QTemporaryDir dir;
        const QString usual = dir.filePath("Usual");
        auto saved = [&] {
            QFile f(dir.filePath("schedule.json"));
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };
        auto write = [&](const QByteArray &json) {
            QFile f(dir.filePath("schedule.json"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(json);
        };
        {
            ScheduleService schedule(nullptr, nullptr, dir.path(), usual);
            schedule.setFolder(dir.filePath("Chosen"));
            QVERIFY(saved().contains("Chosen"));
            schedule.setFolder(usual);
            QVERIFY(!saved().contains("folder"));   // the usual one isn't written down
        }
        write("{\"version\":1,\"folder\":\"not/a/whole/path\"}");
        QCOMPARE(ScheduleService(nullptr, nullptr, dir.path(), usual).folder(), usual);
        QVERIFY(!saved().contains("folder"));   // taken out, so no backup carries it
        write("{\"version\":1,\"folder\":\"" + usual.toUtf8() + "\"}");
        QCOMPARE(ScheduleService(nullptr, nullptr, dir.path(), usual).folder(), usual);
        QVERIFY(!saved().contains("folder"));
        write("{\"version\":1,\"folder\":\"" + dir.filePath("Chosen").toUtf8() + "\"}");
        QCOMPARE(ScheduleService(nullptr, nullptr, dir.path(), usual).folder(), dir.filePath("Chosen"));
    }

    void parental_pin_and_locks()
    {
        QSettings().remove("parental");
        QTemporaryDir dir;
        AppSettings settings;
        settings.clearSource();
        UserLibrary lib(dir.filePath("library.json"));
        ChannelModel model;
        model.setLibrary(&lib);
        model.setPlaylist(M3uParser::parse(
            "#EXTM3U\n#EXTINF:-1 tvg-chno=\"1\" group-title=\"News\",News One\nhttp://s/1\n"
            "#EXTINF:-1 tvg-chno=\"2\" group-title=\"Adult\",Late One\nhttp://s/2\n"
            "#EXTINF:-1 tvg-chno=\"3\" group-title=\"Adult\",Late Two\nhttp://s/3\n"
            "#EXTINF:-1 tvg-chno=\"4\" group-title=\"News\",News Two\nhttp://s/4\n"));
        Parental parental(&model, &lib);
        PlayerController player(&model, &settings);
        player.setParental(&parental);

        QVERIFY(!parental.hasPin());
        QVERIFY(parental.unlocked());
        QVERIFY(!Parental::validPin(QStringLiteral("12a4")));
        QVERIFY(!parental.setPin({}, QStringLiteral("123")));
        QVERIFY(parental.setPin({}, QStringLiteral("2468")));
        QVERIFY(parental.hasPin());
        QVERIFY(parental.unlocked());   // whoever set it can carry on

        // Lock the "Adult" group (index 3: Favorites, All, News, Adult).
        const int adult = model.groupIndex(QStringLiteral("Adult"));
        QVERIFY(adult > ChannelModel::AllGroup);
        QVERIFY(parental.toggleGroupLock(adult));
        QVERIFY(parental.isChannelLocked(1));
        QVERIFY(!parental.blocked(1));        // still unlocked this session
        parental.lock();
        QVERIFY(!parental.unlocked());
        QVERIFY(parental.blocked(1));
        QVERIFY(parental.blocked(2));
        QVERIFY(!parental.blocked(0));
        QVERIFY(model.groups()[adult].toMap().value("locked").toBool());

        // Zapping skips locked channels; search leaves them out.
        QCOMPARE(model.step(0, 1, ChannelModel::AllGroup), 3);
        QCOMPARE(model.step(3, -1, ChannelModel::AllGroup), 0);
        QCOMPARE(model.searchChannels(QStringLiteral("late")).size(), 0);
        QCOMPARE(model.searchChannels(QStringLiteral("one")).size(), 1);

        // Tuning a locked channel asks for the PIN, then carries on.
        QSignalSpy pin(&player, &PlayerController::pinRequired);
        QSignalSpy play(&player, &PlayerController::playRequested);
        player.tune(1);
        QCOMPARE(pin.count(), 1);
        QCOMPARE(play.count(), 0);
        QVERIFY(!parental.enterPin(QStringLiteral("0000")));
        QVERIFY(parental.enterPin(QStringLiteral("2468")));
        player.resumePending();
        QCOMPARE(play.count(), 1);
        QCOMPARE(player.currentIndex(), 1);
        QCOMPARE(model.searchChannels(QStringLiteral("late")).size(), 2);

        // Five wrong tries: a pause before the next one counts.
        parental.lock();
        for (int i = 0; i < 5; ++i) QVERIFY(!parental.enterPin(QStringLiteral("1111")));
        QVERIFY(parental.retryWait() > 0);
        QVERIFY(!parental.enterPin(QStringLiteral("2468")));   // even the right PIN waits

        // Locks are remembered; a single channel can be locked too.
        Parental again(&model, &lib);
        QVERIFY(again.isChannelLocked(2));
        QVERIFY(again.blocked(2));
        QVERIFY(!again.isChannelLocked(3));
        lib.setChannelLocked(model.keyAt(3), true);
        QVERIFY(again.blocked(3));
        // Movies: category locks.
        QVERIFY(again.toggleCategoryLock(0, QStringLiteral("44")));
        QVERIFY(again.categoryBlocked(0, QStringLiteral("44")));
        QVERIFY(!again.categoryBlocked(1, QStringLiteral("44")));

        QSettings().remove("parental");
        model.setBlockedCheck({});
    }

    void secrets_stay_out_of_settings_where_possible()
    {
        AppSettings settings;
        settings.saveM3u(QStringLiteral("http://h/get.php?username=u&password=secret"));
        QCOMPARE(settings.m3uLocation(), QStringLiteral("http://h/get.php?username=u&password=secret"));
        AppSettings reread;   // a new instance reads it back
        QCOMPARE(reread.m3uLocation(), QStringLiteral("http://h/get.php?username=u&password=secret"));
        settings.saveXtream(QStringLiteral("h"), QStringLiteral("u"), QStringLiteral("pw"), QStringLiteral("ts"));
        QCOMPARE(settings.xtreamPassword(), QStringLiteral("pw"));
        settings.clearSource();
        QVERIFY(settings.m3uLocation().isEmpty());
        QVERIFY(settings.xtreamPassword().isEmpty());
    }

    void playlists_list_and_migration()
    {
        QSettings raw;
        raw.remove("playlists");
        // Settings from before multiple playlists move into the list.
        raw.setValue("source/type", "m3u");
        raw.setValue("source/m3u", "http://www.provider.example/get.php?username=u&password=p");
        raw.setValue("guide/url", "http://guide.example/epg.xml");
        raw.setValue("player/lastChannelUrl", "s:42");
        raw.sync();
        {
            AppSettings s;
            QCOMPARE(s.playlistIds(), QStringList{QStringLiteral("p1")});
            QCOMPARE(s.activeId(), QStringLiteral("p1"));
            QCOMPARE(s.activeName(), QStringLiteral("provider.example"));
            QCOMPARE(s.m3uLocation(), QStringLiteral("http://www.provider.example/get.php?username=u&password=p"));
            QCOMPARE(s.epgOverride(), QStringLiteral("http://guide.example/epg.xml"));
            QCOMPARE(s.lastChannelUrl(), QStringLiteral("s:42"));
            QVERIFY(!QSettings().contains("source/type"));

            // A second playlist, its own settings.
            const QString id = s.createPlaylist(QStringLiteral("Backup"));
            QCOMPARE(id, QStringLiteral("p2"));
            s.setActive(id);
            QVERIFY(!s.hasSource());
            s.saveXtream(QStringLiteral("http://x.example:8080"), QStringLiteral("me"), QStringLiteral("pw"), QStringLiteral("ts"));
            QCOMPARE(s.sourceType(), QStringLiteral("xtream"));
            QCOMPARE(s.xtreamPassword(), QStringLiteral("pw"));
            QVERIFY(s.epgOverride().isEmpty());
            s.setLastChannelUrl(QStringLiteral("s:7"));
            s.setActive(QStringLiteral("p1"));
            QCOMPARE(s.sourceType(), QStringLiteral("m3u"));
            QCOMPARE(s.lastChannelUrl(), QStringLiteral("s:42"));
            // Each profile has its own last channel.
            s.setProfileSuffix(QStringLiteral(".k1"));
            QVERIFY(s.lastChannelUrl().isEmpty());
            s.setLastChannelUrl(QStringLiteral("s:9"));
            s.setProfileSuffix(QString());
            QCOMPARE(s.lastChannelUrl(), QStringLiteral("s:42"));
            s.setProfileSuffix(QStringLiteral(".k1"));
            QCOMPARE(s.lastChannelUrl(), QStringLiteral("s:9"));
            s.setProfileSuffix(QString());
            const QVariantList list = s.playlists();
            QCOMPARE(list.size(), 2);
            QVERIFY(list[0].toMap().value("active").toBool());
            QCOMPARE(list[1].toMap().value("name").toString(), QStringLiteral("Backup"));
            s.renamePlaylist(QStringLiteral("p2"), QStringLiteral("Spare"));
            s.movePlaylist(QStringLiteral("p2"), -1);
            QCOMPARE(s.playlistIds(), (QStringList{QStringLiteral("p2"), QStringLiteral("p1")}));
            QCOMPARE(s.playlistName(QStringLiteral("p2")), QStringLiteral("Spare"));
            // Removing the active one leaves none active.
            s.removePlaylist(QStringLiteral("p1"));
            QVERIFY(s.activeId().isEmpty());
            QCOMPARE(s.playlistIds(), QStringList{QStringLiteral("p2")});
        }
        AppSettings again;   // opens on the remaining playlist
        QCOMPARE(again.activeId(), QStringLiteral("p2"));
        QCOMPARE(again.xtreamUser(), QStringLiteral("me"));
        QSettings().remove("playlists");
    }

    void schedule_belongs_to_playlist()
    {
        QTemporaryDir dir;
        ChannelModel model;
        model.setPlaylist(M3uParser::parse("#EXTM3U\n#EXTINF:-1,One\nhttp://127.0.0.1:1/a.ts\n"));
        ScheduleService schedule(&model, nullptr, dir.path(), dir.filePath("R"), QStringLiteral("p1"));
        QSignalSpy due(&schedule, &ScheduleService::reminderDue);
        const double now = double(QDateTime::currentMSecsSinceEpoch());
        const QVariantMap later{{"title", QStringLiteral("Later")}, {"start", now + 7200000}, {"stop", now + 9000000}};
        schedule.addReminder(0, later);
        QCOMPARE(schedule.markFor(0, later.value("start").toDouble()), QStringLiteral("reminder"));
        schedule.setPlaylist(QStringLiteral("p2"));   // same key, other playlist: not marked
        QVERIFY(schedule.markFor(0, later.value("start").toDouble()).isEmpty());
        QCOMPARE(schedule.items().first().toMap().value("globalIndex").toInt(), -1);
        // A recording due while another playlist is open is missed.
        schedule.setPlaylist(QStringLiteral("p1"));
        const QVariantMap soon{{"title", QStringLiteral("Soon")}, {"start", now + 30000}, {"stop", now + 600000}};
        const QString id = schedule.addRecording(0, soon);
        QCOMPARE(schedule.item(id).value("status").toString(), QStringLiteral("recording"));
        schedule.stopRecording(id);
        const QVariantMap next{{"title", QStringLiteral("Next")}, {"start", now + 3600000}, {"stop", now + 5400000}};
        const QString id2 = schedule.addRecording(0, next);
        schedule.setPlaylist(QStringLiteral("p2"));
        schedule.tick();
        QCOMPARE(schedule.item(id2).value("status").toString(), QStringLiteral("scheduled"));   // not due yet
    }

    void other_playlists_for_multiview()
    {
        QSettings().remove("playlists");
        QTemporaryDir dir;
        QFile m3u(dir.filePath("second.m3u"));
        QVERIFY(m3u.open(QIODevice::WriteOnly));
        m3u.write("#EXTM3U\n"
                  "#EXTINF:-1 tvg-chno=\"1\" group-title=\"News\",Second News\nhttp://two/1.ts\n"
                  "#EXTINF:-1 tvg-chno=\"2\" group-title=\"Adult\",Late\nhttp://two/2.ts\n"
                  "#EXTINF:-1 tvg-chno=\"3\" group-title=\"News\",Hidden One\nhttp://two/3.ts\n"
                  "#EXTINF:-1 tvg-chno=\"4\" group-title=\"Sport\",Second Sport\nhttp://two/4.ts\n");
        m3u.close();

        AppSettings settings;
        settings.saveM3u(QStringLiteral("http://one/list.m3u"));          // p1, being watched
        const QString p2 = settings.createPlaylist(QStringLiteral("Second"));
        const QString p1 = settings.activeId();
        settings.setActive(p2);
        settings.saveM3u(dir.filePath("second.m3u"));
        settings.setActive(p1);
        // The second playlist's own choices: one hidden channel, a locked group, a renamed channel.
        QDir().mkpath(Session::storageDir(dir.path(), p2));
        QFile lib(Session::storageDir(dir.path(), p2) + "/library.json");
        QVERIFY(lib.open(QIODevice::WriteOnly));
        {
            Channel c3, c4;
            c3.url = QStringLiteral("http://two/3.ts");
            c4.url = QStringLiteral("http://two/4.ts");
            QJsonObject o;
            o.insert("hiddenChannels", QJsonObject{{ChannelModel::channelKey(c3), "Hidden One"}});
            o.insert("lockedGroups", QJsonArray{"Adult"});
            o.insert("channelNames", QJsonObject{{ChannelModel::channelKey(c4), "Sport HD"}});
            lib.write(QJsonDocument(o).toJson());
        }
        lib.close();

        auto keyOf = [](const char *url) { Channel c; c.url = QString::fromLatin1(url); return ChannelModel::channelKey(c); };
        OtherPlaylists others(&settings, dir.path());
        others.ensure(p1);                         // the one being watched: nothing to do
        QVERIFY(others.state(p1).isEmpty());
        others.ensure(p2);
        QTRY_COMPARE(others.state(p2), QStringLiteral("ready"));
        const QVariantList all = others.channels(p2, QString());
        QCOMPARE(all.size(), 3);                   // hidden one left out
        QCOMPARE(all[2].toMap().value("name").toString(), QStringLiteral("Sport HD"));
        QCOMPARE(others.channels(p2, QStringLiteral("sport")).size(), 1);
        QCOMPARE(others.channels(p2, QStringLiteral("2")).first().toMap().value("name").toString(), QStringLiteral("Late"));
        const QVariantMap late = others.info(p2, keyOf("http://two/2.ts"));
        QCOMPARE(late.value("url").toString(), QStringLiteral("http://two/2.ts"));
        QVERIFY(late.value("locked").toBool());
        QVERIFY(others.isLocked(p2, keyOf("http://two/2.ts")));
        // Zapping skips shown and (when asked) locked channels.
        QCOMPARE(others.step(p2, keyOf("http://two/1.ts"), 1, {}, true), keyOf("http://two/4.ts"));
        QCOMPARE(others.step(p2, keyOf("http://two/1.ts"), 1, {}, false), keyOf("http://two/2.ts"));
        QCOMPARE(others.step(p2, keyOf("http://two/4.ts"), 1, {keyOf("http://two/1.ts")}, true), QString());
        // Removing the playlist forgets its channels.
        settings.removePlaylist(p2);
        QVERIFY(others.state(p2).isEmpty());
        QSettings().remove("playlists");
    }

    // Previews: what's shown, when it may be, and from where.
    void preview_scenes()
    {
        // A movie: a scene after the opening, in the first third.
        const auto spots = SceneFinder::candidates(6000, false);
        QCOMPARE(spots.size(), 4);
        for (double s : spots) QVERIFY(s > 600 && s < 2000);
        for (double s : SceneFinder::candidates(1320, true)) QVERIFY(s > 150 && s < 440);
        QVERIFY(SceneFinder::candidates(60, false).isEmpty());
        QVERIFY(SceneFinder::nearEmpty(4000, 1920, 1080, 300000, 500000));      // black
        QVERIFY(!SceneFinder::nearEmpty(90000, 1920, 1080, 400000, 500000));
        QVERIFY(!SceneFinder::nearEmpty(20000, 1920, 1080, 150000, 500000));    // dark, not empty
        QVERIFY(SceneFinder::nearEmpty(20000, 1920, 1080, 30000, 500000));      // a still title
        QVERIFY(!SceneFinder::nearEmpty(90000, 1920, 1080, 0, 0));              // no times, no sizes

        QVariantMap movie{{"kind", "movie"}, {"id", "7"}, {"url", "http://one/movie/7.mp4"}, {"duration", "1 h 40 min"}};
        QCOMPARE(Previews::sceneOf(movie).value("from").toDouble(), -1.0);
        QCOMPARE(Previews::sceneOf(movie).value("duration").toDouble(), 6000.0);
        movie["pos"] = 1800.0; movie["dur"] = 6100.0;      // in progress: just before where it stopped
        QCOMPARE(Previews::sceneOf(movie).value("from").toDouble(), 1770.0);
        QCOMPARE(Previews::sceneOf(movie).value("duration").toDouble(), 6100.0);
        movie["watched"] = true;
        QCOMPARE(Previews::sceneOf(movie).value("from").toDouble(), -1.0);
        movie["url"] = "";
        QVERIFY(Previews::sceneOf(movie).isEmpty());
        auto ep = [](int season, int n, double pos = 0) {
            return QVariantMap{{"season", season}, {"episode", n}, {"url", QStringLiteral("http://one/%1x%2").arg(season).arg(n)}, {"pos", pos}};
        };
        QVariantMap series{{"kind", "series"}, {"id", "3"}, {"resumeIndex", 0},
                           {"episodes", QVariantList{ep(0, 1), ep(2, 1), ep(1, 2), ep(1, 1)}}};
        QCOMPARE(Previews::sceneOf(series).value("episodeIndex").toInt(), 3);   // the first, not a special
        series["episodes"] = QVariantList{ep(0, 1), ep(1, 1), ep(1, 2, 300)};
        series["resumeIndex"] = 2;
        QCOMPARE(Previews::sceneOf(series).value("episodeIndex").toInt(), 2);
        QCOMPARE(Previews::sceneOf(series).value("from").toDouble(), 270.0);
        series["episodes"] = QVariantList();
        QVERIFY(Previews::sceneOf(series).isEmpty());

        for (const char *c : {"R", "NC-17", "TV-MA", "18", "r18+"}) QVERIFY2(Previews::adultRated({{"certification", c}}), c);
        for (const char *c : {"", "PG-13", "TV-14", "12A", "15"}) QVERIFY2(!Previews::adultRated({{"certification", c}}), c);
        QVERIFY(Previews::adultRated({{"category", "XXX | Movies"}}));
        QVERIFY(Previews::adultRated({{"genre", "Adult, Drama"}}));
        QVERIFY(Previews::adultRated({{"title", "Something [18+]"}}));
        QVERIFY(!Previews::adultRated({{"title", "Adulthood"}, {"genre", "Young Adulthood"}, {"category", "Essex"}}));

        int limit = 0, active = 0;
        QVERIFY(Previews::parseAccount(R"({"user_info":{"max_connections":"3","active_cons":1}})", &limit, &active));
        QCOMPARE(limit, 3); QCOMPARE(active, 1);
        QVERIFY(Previews::parseAccount(R"({"user_info":{"username":"u"}})", &limit, &active));
        QCOMPARE(limit, 1); QCOMPARE(active, 0);
        QVERIFY(!Previews::parseAccount("<html>", &limit, &active));
        QCOMPARE(Previews::freeConnections({2, 1}, 0), 1);
        QCOMPARE(Previews::freeConnections({2, 1}, 1), 0);
        auto src = [](int quality, int free) { return QVariantMap{{"quality", quality}, {"free", free}}; };
        QCOMPARE(Previews::choose({src(4, 1), src(2, 0), src(3, 1)}), 2);      // the smallest with one free
        QCOMPARE(Previews::choose({src(3, 1), src(0, 1), src(1, 2)}), 2);
        QCOMPARE(Previews::choose({src(3, 1), src(0, 1), src(1, 2)}, true), 0);   // the TV's player: the larger copy
        QCOMPARE(Previews::choose({src(4, 1), src(2, 1), src(3, 1)}, true), 2);   // 4K still last
        QCOMPARE(Previews::choose({src(1, 0), src(2, -1)}), -1);
        // Faster first, then smaller; 4K last whatever it is.
        auto fast = [](int quality, int ms) { return QVariantMap{{"quality", quality}, {"free", 1}, {"ms", ms}}; };
        QCOMPARE(Previews::choose({fast(1, 7000), fast(3, 1800)}), 1);
        QCOMPARE(Previews::choose({fast(3, 1800), fast(1, 2600)}), 1);
        QCOMPARE(Previews::choose({fast(4, 500), fast(3, 9000)}), 1);
        QCOMPARE(Previews::choose({fast(3, 8000), fast(3, 0)}), 1);
        QCOMPARE(Previews::choose({QVariantMap{{"quality", 1}, {"free", 1}, {"maybe", true}}, src(4, 1)}), 1);   // a try last
        Trailers trailers;
        QVERIFY(trailers.canPlay(QStringLiteral("http://one/trailer.mp4")));
        QVERIFY(!trailers.canPlay(QString()));
        QCOMPARE(trailers.canPlay(QStringLiteral("https://youtu.be/aaaaaaaaaaa")), trailers.available());
    }

    void previews_ask_and_remember()
    {
        QSettings().remove("playlists");
        QSettings().remove("vod/previews");
        QTemporaryDir dir;
        AppSettings settings;
        settings.saveM3u(QStringLiteral("http://one/list.m3u"));
        const QString p1 = settings.activeId();
        UserLibrary lib(dir.filePath("library.json"));
        ChannelModel channels;
        channels.setLibrary(&lib);
        Parental parental(&channels, &lib);
        VodService vod(&lib, dir.path());
        vod.setOwnSource(p1, QStringLiteral("One"));
        PlaylistResult r;
        Channel c;
        c.name = QStringLiteral("Alpha (2020)"); c.group = QStringLiteral("Movies"); c.url = QStringLiteral("http://one/alpha.mp4");
        r.vodMovies = {c};
        vod.setSource(r);
        vod.ensureLoaded();
        QTRY_COMPARE(vod.movieCount(), 1);
        QSignalSpy details(&vod, &VodService::detailsReady);
        vod.requestDetails(QStringLiteral("movie"), QStringLiteral("u:http://one/alpha.mp4"));
        QTRY_VERIFY(details.count() >= 1);
        const QVariantMap alpha = details.last().first().toMap();

        {
            Previews previews(&vod, &settings, &parental, dir.path());
            QSignalSpy ready(&previews, &Previews::ready), none(&previews, &Previews::none);
            QVERIFY(previews.allowed(alpha));
            int token = previews.request(alpha);
            QTRY_COMPARE(ready.count(), 1);
            QCOMPARE(ready.last().at(0).toInt(), token);
            QVariantMap p = ready.takeLast().at(1).toMap();
            QCOMPARE(p.value("url").toString(), QString("http://one/alpha.mp4"));
            QCOMPARE(p.value("from").toDouble(), -1.0);
            previews.remember(token, 742.3);
            previews.release(token);

            // Its spot is kept; one asked for while another is on ends that one.
            token = previews.request(alpha);
            const int second = previews.request(alpha);
            QVERIFY(second != token);
            QTRY_COMPARE(ready.count(), 1);
            QCOMPARE(ready.last().at(0).toInt(), second);
            QCOMPARE(ready.takeLast().at(1).toMap().value("from").toDouble(), 742.3);
            previews.release(second);

            // One connection (nothing says otherwise), in use: none.
            previews.setPlaying({p1});
            token = previews.request(alpha);
            QTRY_COMPARE(none.count(), 1);
            QCOMPARE(none.takeLast().at(0).toInt(), token);
            previews.setPlaying({});
            previews.setRecordingCheck([p1](const QString &id) { return id == p1; });
            previews.request(alpha);
            QTRY_COMPARE(none.count(), 1);
            none.clear();
            previews.setRecordingCheck({});

            // Locked: not from a locked category, nor adult-rated.
            QVERIFY(parental.setPin(QString(), QStringLiteral("1234")));
            parental.lock();
            QVERIFY(previews.allowed(alpha));
            QVariantMap adult = alpha;
            adult["certification"] = "R";
            QVERIFY(!previews.allowed(adult));
            vod.setBlockedCategoryCheck([](int, const QString &) { return true; });
            QVERIFY(!previews.allowed(alpha));
            vod.setBlockedCategoryCheck({});
            QVERIFY(parental.enterPin(QStringLiteral("1234")));
            QVERIFY(previews.allowed(adult));
            QVERIFY(parental.removePin(QStringLiteral("1234")));

            previews.setEnabled(false);
            QVERIFY(!previews.allowed(alpha));
            previews.setEnabled(true);

            // One copy: no other to go to, and the same request goes on.
            token = previews.request(alpha);
            QTRY_COMPARE(ready.count(), 1);
            QVERIFY(!previews.next(token, "slow"));
            previews.opened(token);
            // Nothing else was playing from there: a drop isn't its doing.
            QSignalSpy stop(&previews, &Previews::stopNow);
            previews.streamDropped();
            QCOMPARE(stop.count(), 0);
            previews.release(token);
            ready.clear();

            // It played and was cut off: it may play again.
            token = previews.request(alpha);
            QTRY_COMPARE(ready.count(), 1);
            previews.opened(token);
            previews.failed(token);
            ready.clear();

            // It didn't play: not from there again for a while.
            token = previews.request(alpha);
            QTRY_COMPARE(ready.count(), 1);
            previews.remember(token, 742.3);
            previews.failed(token);
            previews.request(alpha);
            QTRY_COMPARE(none.count(), 1);
        }
        // Nothing of it counts as watched.
        QVERIFY(lib.allVodProgress().isEmpty());
        QSettings().remove("playlists");
        QSettings().remove("vod/previews");
    }

    // Two providers: the other copy when one is slow, and what's being watched first.
    void previews_two_providers()
    {
        QSettings().remove("playlists");
        // Accounts that allow two connections.
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        auto active = std::make_shared<QHash<QByteArray, int>>();   // by user name
        connect(&server, &QTcpServer::newConnection, this, [&server, active] {
            QTcpSocket *s = server.nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, s, [s, active] {
                if (!s->peek(65536).contains("\r\n\r\n")) return;
                const QByteArray head = s->readAll();
                const QByteArray user = head.contains("username=u1") ? "u1" : "u2";
                const QByteArray body = "{\"user_info\":{\"auth\":1,\"max_connections\":\"2\",\"active_cons\":\"" + QByteArray::number(active->value(user)) + "\"}}";
                s->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
                s->disconnectFromHost();
            });
        });
        const QString base = QStringLiteral("http://127.0.0.1:%1/get.php?type=m3u_plus&username=").arg(server.serverPort());
        QTemporaryDir dir;
        AppSettings settings;
        const QString p1 = settings.createPlaylist(QStringLiteral("One")), p2 = settings.createPlaylist(QStringLiteral("Two"));
        settings.setActive(p2);
        settings.saveM3u(base + "u2&password=x");
        settings.setActive(p1);
        settings.saveM3u(base + "u1&password=x");
        UserLibrary lib(dir.filePath("library.json"));
        VodService vod(&lib, dir.path());
        vod.setOwnSource(p1, QStringLiteral("One"));
        auto list = [](const char *host) {
            PlaylistResult r;
            Channel c;
            c.name = QStringLiteral("Alpha (2020)"); c.group = QStringLiteral("Movies"); c.url = QStringLiteral("http://%1/alpha.mp4").arg(host);
            r.vodMovies = {c};
            return r;
        };
        vod.setSource(list("one"));
        vod.addExtraSource(p2, QStringLiteral("Two"), list("two"));
        vod.ensureLoaded();
        const QString id = QStringLiteral("u:http://one/alpha.mp4");
        QTRY_COMPARE(vod.copies("movie", id).size(), 2);
        QSignalSpy details(&vod, &VodService::detailsReady);
        vod.requestDetails(QStringLiteral("movie"), id);
        QTRY_VERIFY(details.count() >= 1);
        const QVariantMap alpha = details.last().first().toMap();
        auto host = [](QSignalSpy &spy) { return QUrl(spy.takeLast().at(1).toMap().value("url").toString()).host(); };
        {
            Previews previews(&vod, &settings, nullptr, dir.path());
            QSignalSpy ready(&previews, &Previews::ready), none(&previews, &Previews::none), stop(&previews, &Previews::stopNow);
            int token = previews.request(alpha);
            QTRY_COMPARE(ready.count(), 1);
            const QString first = host(ready);
            // Slow to open: the other one's copy, once.
            QVERIFY(previews.next(token, "slow"));
            QTRY_COMPARE(ready.count(), 1);
            const QString second = host(ready);
            QVERIFY(second != first);
            QVERIFY(!previews.next(token, "slow"));
            previews.release(token);

            // Live TV from the first: a preview from it may open beside it…
            const QString pid = first == QLatin1String("one") ? p1 : p2, other = pid == p1 ? p2 : p1;
            previews.setPlaying({pid, other, other});   // the other has none to spare
            token = previews.request(alpha);
            QTRY_COMPARE(ready.count(), 1);
            QCOMPARE(host(ready), first);
            previews.opened(token);
            // …until that cuts it off: ended. Twice: none beside it from now on.
            previews.streamDropped();
            QCOMPARE(stop.count(), 1);
            QCOMPARE(stop.last().at(0).toInt(), token);
            token = previews.request(alpha);
            QTRY_COMPARE(ready.count(), 1);
            QCOMPARE(host(ready), first);
            previews.opened(token);
            previews.streamDropped();
            QCOMPARE(stop.count(), 2);
            previews.request(alpha);
            QTRY_COMPARE(none.count(), 1);
            // With nothing playing from it, it still has previews.
            previews.setPlaying({});
            token = previews.request(alpha);
            QTRY_COMPARE(ready.count(), 1);
            previews.remember(token, 12);
            previews.release(token);
        }
        // Remembered, and without the login written down.
        QFile f(dir.filePath("previews.json"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray kept = f.readAll();
        QVERIFY(!kept.contains("u1") && !kept.contains("u2") && !kept.contains("127.0.0.1"));
        {
            Previews previews(&vod, &settings, nullptr, dir.path());
            QSignalSpy ready(&previews, &Previews::ready), none(&previews, &Previews::none);
            previews.setPlaying({p1, p2});
            previews.request(alpha);   // beside the one that never dropped, not the one that did
            QTRY_COMPARE(ready.count(), 1);
            QVERIFY(none.isEmpty());
        }
        // Full, though it had one to spare and Relay used it lately: one try.
        {
            QTemporaryDir fresh;
            (*active)["u1"] = 0;
            (*active)["u2"] = 2;       // in use somewhere else all along
            Previews previews(&vod, &settings, nullptr, fresh.path());
            previews.setAccountTimes(-1, 0);   // asked for again every time
            QSignalSpy ready(&previews, &Previews::ready), none(&previews, &Previews::none);
            previews.setPlaying({p1});
            int token = previews.request(alpha);   // seen with one to spare
            QTRY_COMPARE(ready.count(), 1);
            QCOMPARE(host(ready), QString("one"));
            previews.opened(token);
            previews.release(token);
            (*active)["u1"] = 5;       // leftovers of a channel that reconnected
            token = previews.request(alpha);
            QTRY_COMPARE(none.count(), 1);   // not beside what plays
            none.clear();
            previews.setPlaying({});
            previews.setPlaying({p1, p1, p1});
            QTest::qWait(50);
            previews.setPlaying({});
            token = previews.request(alpha);
            QTRY_COMPARE(ready.count(), 1);
            QCOMPARE(host(ready), QString("one"));
            previews.opened(token);          // it opens: the next may too
            previews.release(token);
            token = previews.request(alpha);
            QTRY_COMPARE(ready.count(), 1);
            QCOMPARE(host(ready), QString("one"));
            QVERIFY(!previews.next(token, "refused"));   // never the one in use elsewhere
            previews.failed(token);
            previews.request(alpha);
            QTRY_COMPARE(none.count(), 1);
        }
        QSettings().remove("playlists");
    }

#ifdef RELAY_HAVE_LIBAV
    // A scene is found by how much there is to see: here the whole start of
    // the film but one stretch is black.
    void preview_finds_a_picture()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("film.mkv");
        const int w = 320, h = 180, fps = 5, secs = 300;
        const double spot = SceneFinder::candidates(secs, false).at(2);   // the third place it looks
        {
            AVFormatContext *oc = nullptr;
            QVERIFY(avformat_alloc_output_context2(&oc, nullptr, "matroska", path.toUtf8().constData()) >= 0);
            const AVCodec *codec = avcodec_find_encoder(AV_CODEC_ID_MPEG4);
            if (!codec) QSKIP("no encoder");
            AVCodecContext *cc = avcodec_alloc_context3(codec);
            cc->width = w; cc->height = h; cc->pix_fmt = AV_PIX_FMT_YUV420P;
            cc->time_base = {1, fps}; cc->gop_size = fps; cc->bit_rate = 400000;
            if (oc->oformat->flags & AVFMT_GLOBALHEADER) cc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
            QVERIFY(avcodec_open2(cc, codec, nullptr) >= 0);
            AVStream *st = avformat_new_stream(oc, nullptr);
            avcodec_parameters_from_context(st->codecpar, cc);
            st->time_base = cc->time_base;
            QVERIFY(avio_open(&oc->pb, path.toUtf8().constData(), AVIO_FLAG_WRITE) >= 0);
            QVERIFY(avformat_write_header(oc, nullptr) >= 0);
            AVFrame *f = av_frame_alloc();
            f->format = cc->pix_fmt; f->width = w; f->height = h;
            QVERIFY(av_frame_get_buffer(f, 0) >= 0);
            AVPacket *pkt = av_packet_alloc();
            auto drain = [&] {
                while (avcodec_receive_packet(cc, pkt) == 0) {
                    av_packet_rescale_ts(pkt, cc->time_base, st->time_base);
                    pkt->stream_index = 0;
                    av_interleaved_write_frame(oc, pkt);
                }
            };
            quint32 seed = 1;
            for (int i = 0; i < secs * fps; ++i) {
                av_frame_make_writable(f);
                const double t = double(i) / fps;
                const bool picture = t > secs * 0.5 || qAbs(t - spot) < 6;
                for (int p = 0; p < 3; ++p)
                    for (int y = 0; y < (p ? h / 2 : h); ++y)
                        for (int x = 0; x < (p ? w / 2 : w); ++x) {
                            seed = seed * 1664525 + 1013904223;
                            f->data[p][y * f->linesize[p] + x] = picture ? quint8(seed >> 24) : (p ? 128 : 16);
                        }
                f->pts = i;
                avcodec_send_frame(cc, f);
                drain();
            }
            avcodec_send_frame(cc, nullptr);
            drain();
            av_write_trailer(oc);
            avio_closep(&oc->pb);
            av_packet_free(&pkt); av_frame_free(&f); avcodec_free_context(&cc); avformat_free_context(oc);
        }
        std::atomic<bool> stop{false};
        QVERIFY(qAbs(SceneFinder::findAt(path, QString(), 0, false, stop) - spot) < 1);
        stop = true;
        QCOMPARE(SceneFinder::findAt(path, QString(), 0, false, stop), -1.0);
        stop = false;
        QCOMPARE(SceneFinder::findAt(dir.filePath("missing.mkv"), QString(), 0, false, stop), -1.0);
    }
#endif

    // Which channels are copies of one another.
    void channel_copies_match()
    {
        auto match = [](const char *a, const char *b, const char *groupA = "", const char *groupB = "",
                        const char *idA = "", const char *idB = "") {
            return ChannelMatch::compare(ChannelMatch::parse(QString::fromUtf8(a), QString::fromUtf8(groupA)), QString::fromUtf8(idA),
                                         ChannelMatch::parse(QString::fromUtf8(b), QString::fromUtf8(groupB)), QString::fromUtf8(idB));
        };
        using namespace ChannelMatch;
        QCOMPARE(match("US: CNN FHD", "USA | CNN HD"), Same);
        QCOMPARE(match("CNN ᴴᴰ", "CNN 4K"), Same);
        QCOMPARE(match("[UK] Sky Sports 1 HEVC", "UK - Sky Sports 1 (backup)"), Same);
        QCOMPARE(match("ESPN", "ESPN HD", "USA SPORTS", "US| SPORTS"), Same);
        // Not the same channel.
        QCOMPARE(match("UK: Sky Sports 1", "DE: Sky Sports 1"), No);
        QCOMPARE(match("ESPN", "ESPN 2"), No);
        QCOMPARE(match("Sky Cinema", "Sky Cinema +1"), No);
        QCOMPARE(match("Sky Cinema 1", "Sky Cinema +1"), No);
        QCOMPARE(match("HBO East", "HBO West"), No);
        QCOMPARE(match("ABC (WABC)", "ABC (KABC)"), No);
        QCOMPARE(match("NFL 04", "NFL 05"), No);
        QCOMPARE(match("ABC", "ABC", "", "", "abc.us", "abc.au"), No);
        QCOMPARE(match("##### NEWS #####", "##### NEWS #####"), No);   // headings
        // Perhaps: one says its country, the other doesn't; the guide id settles it.
        QCOMPARE(match("US: ABC", "ABC"), Maybe);
        QCOMPARE(match("US: ABC", "ABC", "", "", "abc.us", "ABC.us"), Same);
        QCOMPARE(parse(QStringLiteral("CNN 1080p")).quality, 3);
        QCOMPARE(parse(QStringLiteral("CNN")).quality, 0);
    }

    // A big playlist's copies are worked out away from the screen; a dead channel waits for them.
    void failover_big_playlist()
    {
        QSettings().remove("playlists");
        QTemporaryDir dir;
        AppSettings settings;
        settings.saveM3u(QStringLiteral("http://one/list.m3u"));
        UserLibrary lib(dir.filePath("library.json"));
        QByteArray m3u = "#EXTM3U\n#EXTINF:-1,US: CNN FHD\nhttp://one/live/u/p/1.ts\n#EXTINF:-1,US: CNN HD\nhttp://one/live/u/p/2.ts\n";
        for (int i = 0; i < 3000; ++i)
            m3u += "#EXTINF:-1,Channel " + QByteArray::number(i) + "\nhttp://one/live/u/p/" + QByteArray::number(100 + i) + ".ts\n";
        ChannelModel model;
        model.setLibrary(&lib);
        model.setPlaylist(M3uParser::parse(m3u));
        PlayerController player(&model, &settings);
        OtherPlaylists others(&settings, dir.path());
        Failover failover(&model, &player, &settings, &lib, &others);
        QStringList played;
        connect(&player, &PlayerController::playRequested, this, [&](const QString &u) { played << u.section('/', -1); });
        player.tune(0);
        QSignalSpy ready(&failover, &Failover::copiesReady);
        QCOMPARE(failover.versions(0).size(), 1);            // only itself, for now
        QVERIFY(failover.failed(404));                       // on its way
        model.setPlaylist(M3uParser::parse(m3u));            // refreshed while waiting: still arrives
        QTRY_COMPARE_WITH_TIMEOUT(played.value(played.size() - 1), QString("2.ts"), 20000);
        QVERIFY(ready.count() >= 1);
        QCOMPARE(failover.versions(0).size(), 2);
    }

    // A refreshed playlist keeps each channel's guide listings until it's matched again.
    void guide_listings_survive_a_refresh()
    {
        const PlaylistResult r = M3uParser::parse("#EXTM3U\n#EXTINF:-1,News\nhttp://one/live/u/p/1.ts\n");
        ChannelModel model;
        model.setPlaylist(r);
        model.setEpgIds({QStringLiteral("news.id")});
        model.setPlaylist(r);
        QCOMPARE(model.data(model.index(0), ChannelModel::EpgIdRole).toString(), QStringLiteral("news.id"));
    }

    // A dead channel carries on from another copy; the channel on screen stays.
    void failover_live()
    {
        QSettings().remove("playlists");
        QTemporaryDir dir;
        QFile m3u(dir.filePath("second.m3u"));
        QVERIFY(m3u.open(QIODevice::WriteOnly));
        m3u.write("#EXTM3U\n"
                  "#EXTINF:-1 group-title=\"USA\",US: CNN\nhttp://two/live/u/p/1.ts\n"
                  "#EXTINF:-1 group-title=\"UK\",UK: CNN\nhttp://two/live/u/p/2.ts\n"
                  "#EXTINF:-1 group-title=\"USA\",US: Fox\nhttp://two/live/u/p/3.ts\n");
        m3u.close();
        AppSettings settings;
        settings.saveM3u(QStringLiteral("http://one/list.m3u"));
        const QString p2 = settings.createPlaylist(QStringLiteral("Second"));
        const QString p1 = settings.activeId();
        settings.setActive(p2);
        settings.saveM3u(dir.filePath("second.m3u"));
        settings.setActive(p1);

        UserLibrary lib(dir.filePath("library.json"));
        ChannelModel model;
        model.setLibrary(&lib);
        model.setPlaylist(M3uParser::parse(
            "#EXTM3U\n"
            "#EXTINF:-1 group-title=\"USA\",US: CNN FHD\nhttp://one/live/u/p/11.ts\n"
            "#EXTINF:-1 group-title=\"USA\",US: CNN SD\nhttp://one/live/u/p/12.ts\n"
            "#EXTINF:-1 group-title=\"USA\",US: CNN HD\nhttp://one/live/u/p/13.ts\n"
            "#EXTINF:-1 group-title=\"Odd\",CNN\nhttp://one/live/u/p/14.ts\n"
            "#EXTINF:-1 group-title=\"USA\",US: ESPN\nhttp://one/live/u/p/15.ts\n"
            "#EXTINF:-1 group-title=\"USA\",US: Fox News Extra\nhttp://one/live/u/p/16.ts\n"));
        PlayerController player(&model, &settings);
        OtherPlaylists others(&settings, dir.path());
        Failover failover(&model, &player, &settings, &lib, &others);
        failover.setDelays(3000, 30);
        QStringList played;
        connect(&player, &PlayerController::playRequested, this, [&](const QString &u) { played << u.section('/', 2, 2) + '/' + u.section('/', -1); });
        auto last = [&] { return played.isEmpty() ? QString() : played.last(); };

        // It never starts: another quality here first, the nearest one.
        player.tune(0);
        QVERIFY(failover.failed(404));
        QCOMPARE(last(), QString("one/13.ts"));
        QCOMPARE(player.currentIndex(), 0);                       // still CNN FHD
        QCOMPARE(player.castSource().value("url").toString(), QString("http://one/live/u/p/13.ts"));
        QVERIFY(failover.failed(0));
        QCOMPARE(last(), QString("one/12.ts"));
        // Then the other playlist, which loads for it; never the UK one or the uncertain one.
        QSignalSpy searching(&failover, &Failover::searching);
        QVERIFY(failover.failed(0));
        QCOMPARE(searching.count(), 1);
        QTRY_COMPARE(last(), QString("two/1.ts"));
        QVERIFY(!failover.failed(0));                              // it never played: nothing left
        QCOMPARE(played.size(), 4);

        // Trying again by hand starts over, from the channel itself.
        player.retry();
        QCOMPARE(last(), QString("one/11.ts"));
        QVERIFY(player.copy().isEmpty());
        // The provider's connection limit: its other copies aren't tried.
        QVERIFY(failover.failed(407));
        QCOMPARE(last(), QString("two/1.ts"));

        // The same when the refused channel just hangs (the TV's player).
        player.retry();
        QVERIFY(failover.stalled(407));
        QCOMPARE(last(), QString("two/1.ts"));

        // Cut while playing: the other playlist first.
        player.tune(4);
        QVERIFY(!failover.failed(0));                              // ESPN has no copies
        player.tune(0);
        failover.started();
        QVERIFY(failover.stalled());
        QCOMPARE(last(), QString("two/1.ts"));
        // Everything fails: the channel itself is tried a few more times.
        QSignalSpy again(&failover, &Failover::tryingAgain);
        QVERIFY(failover.failed(0));
        QVERIFY(failover.failed(0));
        QVERIFY(failover.failed(0));
        QCOMPARE(again.count(), 1);
        QTRY_COMPARE(last(), QString("one/11.ts"));
        for (int i = 0; i < 2; ++i) {
            const int n = played.size();
            QVERIFY(failover.failed(0));
            QTRY_COMPARE(played.size(), n + 1);
        }
        QVERIFY(!failover.failed(0));

        // Stopped on purpose: nothing starts it again.
        player.tune(0);
        failover.started();
        for (int i = 0; i < 4; ++i) QVERIFY(failover.failed(0));
        const int before = played.size();
        failover.cancel();
        QTest::qWait(120);
        QCOMPARE(played.size(), before);

        // A playlist that's recording is left alone.
        failover.setBusyCheck([p2](const QString &id) { return id == p2; });
        player.tune(0);
        QVERIFY(!failover.failed(407));
        failover.setBusyCheck({});

        // Other versions: the uncertain one is offered; by hand it plays, is linked or taken off.
        QVariantList v = failover.versions(0);
        QCOMPARE(v.size(), 5);                                     // itself, HD, SD, uncertain, the other playlist's
        QVERIFY(v[0].toMap().value("own").toBool());
        QVariantMap odd;
        for (const QVariant &x : v) if (x.toMap().value("maybe").toBool()) odd = x.toMap();
        QCOMPARE(odd.value("name").toString(), QString("CNN"));
        failover.play(odd);
        QCOMPARE(last(), QString("one/14.ts"));
        failover.unlink(0, odd);
        QCOMPARE(failover.versions(0).size(), 4);
        // Linked: used first, and kept.
        QVariantMap fox;
        for (const QVariant &x : failover.search(QStringLiteral("fox"))) if (x.toMap().value("playlistId").toString() == p2) fox = x.toMap();
        QCOMPARE(fox.value("name").toString(), QString("US: Fox"));
        failover.link(5, fox);
        player.tune(5);
        QVERIFY(failover.failed(404));
        QCOMPARE(last(), QString("two/3.ts"));
        lib.saveNow();
        UserLibrary again2(dir.filePath("library.json"));
        QCOMPARE(again2.linkedCopies(model.keyAt(5)).size(), 1);
        QCOMPARE(again2.refusedCopies(model.keyAt(0)).size(), 1);

        // Locked channels aren't used until the PIN is entered; off is off.
        {
            Parental parental(&model, &lib);
            QVERIFY(parental.setPin(QString(), QStringLiteral("1234")));
            parental.lock();
            lib.setChannelLocked(model.keyAt(2), true);
            failover.setParental(&parental);
            for (const QVariant &x : failover.versions(0)) QVERIFY(x.toMap().value("name").toString() != QString("US: CNN HD"));
            failover.setParental(nullptr);
            lib.setChannelLocked(model.keyAt(2), false);
            QVERIFY(parental.removePin(QStringLiteral("1234")));
        }
        settings.setSwitchCopies(false);
        player.tune(0);
        QVERIFY(!failover.failed(404));
        settings.setSwitchCopies(true);
        QSettings().remove("playlists");
    }

    // Where there's no system store (the TV): logins in a file only Relay can
    // open, and the ones saved in the settings file before move into it.
    void logins_in_a_private_file()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath(QStringLiteral("private/logins.json"));
        QSettings().clear();
        SecretStore::useFile(file);
        QVERIFY(SecretStore::available());
        auto inFile = [&](const QString &text) {
            QFile f(file);
            return f.open(QIODevice::ReadOnly) && f.readAll().contains(text.toUtf8());
        };
        const QString link = QStringLiteral("http://provider.example/get.php?username=viewer&password=s3cret-pass");
        QString id;
        {
            AppSettings s;
            s.saveM3u(link);
            id = s.activeId();
            QVERIFY(!QSettings().contains("playlists/" + id + "/m3u"));   // not in the settings file
            QVERIFY(inFile("s3cret-pass"));
        }
        QCOMPARE(AppSettings().m3uLocation(), link);
#ifndef Q_OS_WIN
        QCOMPARE(QFile::permissions(file) & 0x0077, QFileDevice::Permissions());   // nobody else's
#endif
        // Saved by a version before this one, in the settings file: moved in at the next start.
        const QString older = QStringLiteral("http://provider.example/get.php?username=viewer&password=older-pass");
        {
            QSettings s;
            s.setValue("playlists/" + id + "/m3u", older);
            s.remove("playlists/" + id + "/m3uSecure");
            s.setValue("updates/token", "ghp_test-token");
            s.setValue("trakt/access", "trakt-access-token");
            s.setValue("trakt/refresh", "trakt-refresh-token");
            s.setValue("trakt/secure", false);
        }
        {
            AppSettings s;
            QCOMPARE(s.m3uLocation(), older);
        }
        { Updater u; QVERIFY(u.property("hasToken").toBool()); }
        { TraktService t; Q_UNUSED(t); }
        QSettings s;
        for (const char *k : {"m3u", "xtreamPassword"}) QVERIFY(!s.contains("playlists/" + id + "/" + k));
        QVERIFY(!s.contains("updates/token"));
        QVERIFY(!s.contains("trakt/access") && !s.contains("trakt/refresh"));
        QVERIFY(inFile("older-pass") && !inFile("s3cret-pass"));
        QVERIFY(inFile("ghp_test-token") && inFile("trakt-access-token") && inFile("trakt-refresh-token"));
        QCOMPARE(TraktService().connected(), true);   // still signed in, from the file
        // A playlist removed: its login goes too.
        AppSettings(nullptr).clearSource();
        QVERIFY(!inFile("older-pass"));
        SecretStore::useFile(QString());
        QSettings().clear();
    }

    // After setup Relay offers a backup; a week later, with still none, it reminds once.
    void backup_offer_reminds_once()
    {
        QTemporaryDir dir;
        QSettings().clear();
        AppSettings settings;
        settings.saveM3u(QStringLiteral("http://provider.example/list.m3u"));
        Backup backup(&settings, nullptr, dir.path());
        QSignalSpy changed(&backup, &Backup::savedChanged);
        QVERIFY(!backup.saved());
        QVERIFY(!backup.reminderDue());                       // never offered
        backup.offered();
        QVERIFY(!backup.reminderDue());                       // not a week yet
        settings.store().setValue(QStringLiteral("backup/offeredAt"), QDateTime::currentDateTime().addDays(-8));
        backup.offered();                                     // the first offer counts
        QVERIFY(backup.reminderDue());
        backup.reminded();
        QVERIFY(!backup.reminderDue());                       // once only
        QCOMPARE(changed.count(), 1);
        backup.reminded();
        QCOMPARE(changed.count(), 1);

        // A backup made: saved here, and a device restored from it has one too.
        settings.store().remove(QStringLiteral("backup/reminded"));
        QVERIFY(backup.reminderDue());
        QVERIFY(backup.contents(QStringLiteral("short")).isEmpty());   // not without a passphrase
        QVERIFY(!backup.saved());
        const QString pass = QStringLiteral("correct horse");
        bool wrong = false;
        const QJsonObject made = QJsonDocument::fromJson(BackupLock::unlock(QJsonDocument::fromJson(backup.contents(pass)).object(), pass, &wrong)).object();
        QVERIFY(backup.saved());
        QVERIFY(!backup.reminderDue());
        QCOMPARE(changed.count(), 2);
        const QJsonObject kept = made.value("settings").toObject();
        QVERIFY(kept.contains("backup/lastSaved"));
        QVERIFY(!kept.contains("backup/offeredAt"));
        QVERIFY(kept.contains("playlists/" + settings.activeId() + "/m3u"));
        // Saving to a file counts the same; a second one changes nothing to say.
        QCOMPARE(backup.saveTo(dir.filePath("b.relaybackup"), pass), QString());
        QCOMPARE(changed.count(), 2);
        settings.clearSource();
        QSettings().clear();
    }

    void backup_round_trip()
    {
        QTemporaryDir dir;
        const QString data = dir.path() + QStringLiteral("/data");
        QDir().mkpath(data);
        QString file;
        {
            QSettings().clear();
            AppSettings settings;
            settings.saveM3u(QStringLiteral("http://provider.example/get.php?username=a&password=b"));
            settings.setPictureShape(QStringLiteral("4:3"));
            settings.setUserAgent(QStringLiteral("MyBox/1.0"));
            const QString id = settings.activeId();
            QDir().mkpath(data + QStringLiteral("/playlists/") + id);
            UserLibrary library(data + QStringLiteral("/playlists/") + id + QStringLiteral("/library.json"));
            library.setFavorite(QStringLiteral("s:7"), true);
            library.addRecent(QStringLiteral("s:9"));
            QFile sched(data + QStringLiteral("/schedule.json"));
            QVERIFY(sched.open(QIODevice::WriteOnly));
            sched.write("{\"items\":[]}");
            sched.close();

            Backup backup(&settings, &library, data);
            file = dir.path() + QStringLiteral("/b");
            const QString pass = QStringLiteral("grüne Katze 7");
            QVERIFY(!backup.saveTo(file, QStringLiteral("short")).isEmpty());
            QVERIFY(!QFile::exists(file + ".relaybackup"));
            QCOMPARE(backup.saveTo(QUrl::fromLocalFile(file).toString(), pass), QString());
            file += QStringLiteral(".relaybackup");
            QVERIFY(QFile::exists(file));
            // Nothing in it to read without the passphrase.
            QFile raw(file);
            QVERIFY(raw.open(QIODevice::ReadOnly));
            const QByteArray bytes = raw.readAll();
            raw.close();
            for (const char *s : {"provider.example", "username", "MyBox", "settings", "library", "s:7"}) QVERIFY2(!bytes.contains(s), s);
            QVariantMap d = backup.describe(file);
            QVERIFY(d.value("ok").toBool() && d.value("locked").toBool());
            QVERIFY(!d.value("created").toString().isEmpty());
            QVERIFY(d.value("playlists").toStringList().isEmpty());
            QVERIFY(!backup.describe(file, QStringLiteral("wrong passphrase")).value("ok").toBool());
            d = backup.describe(file, pass);
            QVERIFY(d.value("ok").toBool());
            QCOMPARE(d.value("playlists").toStringList().size(), 1);
            QVERIFY(!backup.restoreFrom(file).isEmpty());
            QVERIFY(!backup.restoreFrom(file, QStringLiteral("wrong passphrase")).isEmpty());
            QVERIFY(!QFile::exists(data + "/restore-pending.json"));
            // Two backups of the same things have nothing in common, and a changed one doesn't open.
            QJsonObject o = QJsonDocument::fromJson(bytes).object();
            bool wrong = false;
            // The shortest passphrase the checks under the box say, and what the lock accepts, are the same.
            QCOMPARE(Backup::shortestPassphrase(), BackupLock::kShortest);
            QVERIFY(!Backup::passphraseProblem(QString(BackupLock::kShortest - 1, QLatin1Char('a'))).isEmpty());
            QVERIFY(Backup::passphraseProblem(QString(BackupLock::kShortest, QLatin1Char('a'))).isEmpty());
            QVERIFY(BackupLock::lock("x", pass, "now") != BackupLock::lock("x", pass, "now"));
            QCOMPARE(BackupLock::unlock(QJsonDocument::fromJson(BackupLock::lock("x", pass, "now")).object(), pass.normalized(QString::NormalizationForm_D), &wrong), QByteArray("x"));
            for (const char *k : {"data", "created", "salt", "nonce"}) {
                QJsonObject changed = o;
                QString v = changed.value(QLatin1String(k)).toString();
                v[2] = v[2] == 'A' ? 'B' : 'A';
                changed[QLatin1String(k)] = v;
                QVERIFY2(BackupLock::unlock(changed, pass, &wrong).isEmpty() && wrong, k);
            }
            o["n"] = 1 << 28;   // a made-up file can't ask for gigabytes
            QVERIFY(BackupLock::unlock(o, pass, &wrong).isEmpty() && !wrong);
            // One from before backups were locked still restores.
            QFile old(dir.filePath("old.relaybackup"));
            QVERIFY(old.open(QIODevice::WriteOnly));
            old.write(BackupLock::unlock(QJsonDocument::fromJson(bytes).object(), pass, &wrong));
            old.close();
            QVERIFY(!backup.describe(old.fileName()).value("locked").toBool());
            QCOMPARE(backup.restoreFrom(old.fileName()), QString());
            // Not a backup: refused.
            QFile junk(dir.path() + QStringLiteral("/junk.json"));
            QVERIFY(junk.open(QIODevice::WriteOnly));
            junk.write("{\"settings\":{}}");
            junk.close();
            QVERIFY(!backup.restoreFrom(junk.fileName()).isEmpty());
            QCOMPARE(backup.restoreFrom(file, pass), QString());
        }
        // Everything changes before the restart…
        QSettings().clear();
        QFile::remove(data + QStringLiteral("/schedule.json"));
        QDir(data + QStringLiteral("/playlists")).removeRecursively();
        // …and comes back when it's applied.
        QVERIFY(Backup::applyPending(data));
        QVERIFY(!Backup::applyPending(data));          // only once
        AppSettings settings;
        QCOMPARE(settings.playlistIds().size(), 1);
        QCOMPARE(settings.m3uLocation(), QStringLiteral("http://provider.example/get.php?username=a&password=b"));
        QCOMPARE(settings.pictureShape(), QStringLiteral("4:3"));
        QCOMPARE(settings.userAgent(), QStringLiteral("MyBox/1.0"));
        QCOMPARE(AppSettings::effectiveUserAgent(), QStringLiteral("MyBox/1.0"));
        UserLibrary library(data + QStringLiteral("/playlists/") + settings.activeId() + QStringLiteral("/library.json"));
        QVERIFY(library.isFavorite(QStringLiteral("s:7")));
        QCOMPARE(library.recent().value(0), QStringLiteral("s:9"));
        QVERIFY(QFile::exists(data + QStringLiteral("/schedule.json")));
        settings.clearSource();
        QSettings().clear();
    }

    // Backups made by every version from 0.6 on open in this one: written the way that version wrote them
    // (0.6 and earlier plain, 0.7 on locked, 0.8 on with profiles, history and notices).
    void backups_from_older_versions_restore()
    {
        const QString pass = QStringLiteral("grüne Katze 7");
        struct Old { QString version; bool locked; bool profiles; };
        for (const Old &old : {Old{"0.6.0", false, false}, Old{"0.7.0", true, false}, Old{"0.8.1", true, true}, Old{"0.9.0", true, true}}) {
            QTemporaryDir dir;
            const QString data = dir.path() + QStringLiteral("/data");
            QDir().mkpath(data);
            QSettings().clear();
            QJsonObject settings{
                {"playlists/order", QJsonArray{"p1"}}, {"playlists/active", "p1"},
                {"playlists/p1/name", "Old box"}, {"playlists/p1/type", "m3u"},
                {"playlists/p1/m3u", "http://provider.example/get.php?username=a&password=b"},
                {"view/pictureShape", "4:3"}};
            QJsonObject files{
                {"schedule.json", "{\"items\":[]}"},
                {"playlists/p1/library.json", "{\"favorites\":[\"s:7\"],\"recent\":[\"s:9\"]}"}};
            if (old.profiles) {
                settings.insert("profiles/order", QJsonArray{"p118532"});
                files.insert("history.p118532.json", "{\"entries\":[]}");
                files.insert("notices.p118532.json", "{\"notices\":[]}");
            }
            QJsonObject root{{"relayBackup", 1}, {"version", old.version}, {"created", "2025-03-01T10:00:00"},
                             {"playlistNames", QJsonArray{"Old box"}}, {"settings", settings}, {"files", files}};
            QByteArray bytes = QJsonDocument(root).toJson(QJsonDocument::Indented);
            if (old.locked) bytes = BackupLock::lock(bytes, pass, "2025-03-01T10:00:00");
            const QString file = dir.filePath(QStringLiteral("old.relaybackup"));
            QFile out(file);
            QVERIFY(out.open(QIODevice::WriteOnly));
            out.write(bytes);
            out.close();

            AppSettings settingsNow;
            UserLibrary libraryNow(data + QStringLiteral("/library.json"));
            Backup backup(&settingsNow, &libraryNow, data);
            const QVariantMap d = backup.describe(file, old.locked ? pass : QString());
            QVERIFY2(d.value("ok").toBool(), qPrintable(old.version));
            QCOMPARE(d.value("locked").toBool(), old.locked);
            QCOMPARE(d.value("playlists").toStringList(), QStringList{"Old box"});
            QCOMPARE(backup.restoreFrom(file, old.locked ? pass : QString()), QString());
            QSettings().clear();
            QVERIFY2(Backup::applyPending(data), qPrintable(old.version));
            AppSettings restored;
            QCOMPARE(restored.playlistIds(), QStringList{"p1"});
            QCOMPARE(restored.m3uLocation(), QStringLiteral("http://provider.example/get.php?username=a&password=b"));
            UserLibrary library(data + QStringLiteral("/playlists/p1/library.json"));
            QVERIFY2(library.isFavorite(QStringLiteral("s:7")), qPrintable(old.version));
            QCOMPARE(library.recent().value(0), QStringLiteral("s:9"));
            QVERIFY(QFile::exists(data + QStringLiteral("/schedule.json")));
            QCOMPARE(QFile::exists(data + QStringLiteral("/history.p118532.json")), old.profiles);
            restored.clearSource();
            QSettings().clear();
        }
    }

    void favorites_lists()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("library.json"));
        QString sportsId;
        {
            UserLibrary library(path);
            ChannelModel model;
            model.setLibrary(&library);
            model.setPlaylist(M3uParser::parse(sample()));
            const int firstPlaylistGroup = ChannelModel::AllGroup + 1;
            const QString firstName = model.groupName(firstPlaylistGroup);

            const int sports = model.createList(QStringLiteral("Sports"));
            QCOMPARE(sports, ChannelModel::AllGroup + 1);          // right after All channels
            QVERIFY(model.isListGroup(sports));
            QCOMPARE(model.groupLabel(sports), QStringLiteral("Sports"));
            QCOMPARE(model.groupName(sports + 1), firstName);      // playlist groups follow
            QCOMPARE(model.createList(QStringLiteral("  ")), -1);
            sportsId = model.groupName(sports);
            const int kids = model.createList(QStringLiteral("Kids"));
            QCOMPARE(kids, sports + 1);

            model.setInList(3, sportsId, true);
            model.setInList(0, sportsId, true);
            model.setInList(3, sportsId, true);                    // twice: still once
            QCOMPARE(model.groupCounts().at(sports).toInt(), 2);
            QCOMPARE(model.listsFor(3).at(0).toMap().value("member").toBool(), true);
            QCOMPARE(model.listsFor(3).at(1).toMap().value("member").toBool(), false);
            QCOMPARE(model.listsFor(1).at(0).toMap().value("member").toBool(), false);
            QVERIFY(!model.isFavorite(3));                         // separate from Favorites

            // Order inside the list, and zapping stays inside it.
            model.setCurrentGroup(sports);
            QCOMPARE(model.globalIndexAt(0), 3);
            QCOMPARE(model.moveChannel(0, 1), 1);
            QCOMPARE(model.globalIndexAt(0), 0);
            QCOMPARE(model.step(0, 1, sports), 3);
            QCOMPARE(model.step(3, 1, sports), 0);

            // Lists move among themselves only; hiding and locking don't apply.
            QCOMPARE(model.moveGroup(kids, -1), sports);
            QCOMPARE(model.groupLabel(sports), QStringLiteral("Kids"));
            QCOMPARE(model.moveGroup(sports + 1, 1), sports + 1);  // can't go below a playlist group
            model.hideGroup(sportsId);
            QVERIFY(model.groupIndex(sportsId) > 0);
            model.renameGroup(model.groupIndex(sportsId), QStringLiteral("Football"));
            QCOMPARE(model.groupLabel(model.groupIndex(sportsId)), QStringLiteral("Football"));
            model.renameGroup(model.groupIndex(sportsId), QString());   // a list needs a name
            QCOMPARE(model.groupLabel(model.groupIndex(sportsId)), QStringLiteral("Football"));

            // A hidden channel leaves the list (and comes back when unhidden).
            model.hideChannel(3);
            QCOMPARE(model.groupCounts().at(model.groupIndex(sportsId)).toInt(), 1);
            model.unhideChannel(model.keyAt(3));
            QCOMPARE(model.groupCounts().at(model.groupIndex(sportsId)).toInt(), 2);
        }
        {
            UserLibrary library(path);
            ChannelModel model;
            model.setLibrary(&library);
            model.setPlaylist(M3uParser::parse(sample()));
            const int g = model.groupIndex(sportsId);
            QCOMPARE(g, ChannelModel::AllGroup + 2);               // Kids first, as moved
            QCOMPARE(model.groupLabel(g), QStringLiteral("Football"));
            model.setCurrentGroup(g);
            QCOMPARE(model.count(), 2);
            QCOMPARE(model.globalIndexAt(0), 0);
            model.setInList(0, sportsId, false);
            QCOMPARE(model.count(), 1);
            // A channel taken off a list goes back to its place in it.
            QVERIFY(model.undoList());
            QCOMPARE(model.count(), 2);
            QCOMPARE(model.globalIndexAt(0), 0);
            QVERIFY(!model.undoList());                            // one step back only
            model.setInList(0, sportsId, false);
            QCOMPARE(model.count(), 1);
            model.deleteList(g);
            QCOMPARE(model.groupIndex(sportsId), -1);
            QCOMPARE(model.currentGroup(), int(ChannelModel::AllGroup));
            // A deleted list comes back with its name, its channels and its position among the lists.
            QVERIFY(model.undoList());
            QCOMPARE(model.groupIndex(sportsId), g);
            QCOMPARE(model.groupLabel(g), QStringLiteral("Football"));
            model.setCurrentGroup(g);
            QCOMPARE(model.count(), 1);
            model.setInList(0, sportsId, true);
            model.deleteList(g);
            QCOMPARE(model.groupIndex(sportsId), -1);
            model.deleteList(ChannelModel::AllGroup + 2);          // a playlist group: nothing happens
            QVERIFY(model.groups().size() > 4);
        }
    }

    void portal_parsing()
    {
        QCOMPARE(PortalClient::normalizeMac(QStringLiteral("00:1a:79:ab:cd:ef")), QStringLiteral("00:1A:79:AB:CD:EF"));
        QCOMPARE(PortalClient::normalizeMac(QStringLiteral(" 001A79ABCDEF ")), QStringLiteral("00:1A:79:AB:CD:EF"));
        QCOMPARE(PortalClient::normalizeMac(QStringLiteral("00-1A-79-AB-CD-EF")), QStringLiteral("00:1A:79:AB:CD:EF"));
        QCOMPARE(PortalClient::normalizeMac(QStringLiteral("00:1A:79:AB:CD")), QString());
        QCOMPARE(PortalClient::normalizeMac(QStringLiteral("user@example")), QString());

        auto first = [](const QString &server) { return PortalClient::endpoints(server).value(0).toString(); };
        QCOMPARE(first(QStringLiteral("http://tv.example:8080/c/")), QStringLiteral("http://tv.example:8080/portal.php"));
        QCOMPARE(first(QStringLiteral("tv.example:8080")), QStringLiteral("http://tv.example:8080/portal.php"));
        QCOMPARE(first(QStringLiteral("http://tv.example/stalker_portal/c/index.html")),
                 QStringLiteral("http://tv.example/stalker_portal/server/load.php"));
        QCOMPARE(first(QStringLiteral("https://tv.example/stalker_portal")),
                 QStringLiteral("https://tv.example/stalker_portal/server/load.php"));
        QCOMPARE(first(QStringLiteral("http://tv.example/custom/load.php?x=1")), QStringLiteral("http://tv.example/custom/load.php"));
        QCOMPARE(PortalClient::endpoints(QStringLiteral("http://tv.example/c")).size(), 3);
        QVERIFY(PortalClient::endpoints(QStringLiteral("   ")).isEmpty());

        const QByteArray shake = js("{'js':{'token':'ABC123','random':'x'}}");
        QCOMPARE(PortalClient::parseToken(shake), QStringLiteral("ABC123"));
        QCOMPARE(PortalClient::parseToken("<html>not a portal</html>"), QString());

        QStringList order;
        const auto genres = PortalClient::parseGenres(
            js("{'js':[{'id':'*','title':'All'},{'id':'1','title':'News'},{'id':2,'title':'Sports'}]}"), &order);
        QCOMPARE(genres.size(), 2);
        QCOMPARE(order, QStringList({QStringLiteral("News"), QStringLiteral("Sports")}));

        const QString account = PortalClient::accountId(QStringLiteral("http://tv.example/c/"), QStringLiteral("00:1A:79:AB:CD:EF"));
        const PlaylistResult r = PortalClient::parseChannels(
            js("{'js':{'total_items':3,'data':["
"{'id':'101','name':'News One','number':'5','tv_genre_id':'1','logo':'http://l/1.png','cmd':'ffmpeg http://localhost/ch/101_'},"
"{'id':102,'name':'Match TV','number':'','tv_genre_id':2,'cmds':[{'url':'ffmpeg http://localhost/ch/102_'}]},"
"{'id':'103','name':'','cmd':'x'},"
"{'id':'104','name':'Unsorted','tv_genre_id':'9','cmd':'auto http://direct/104.ts'}]}}"),
            genres, order, account);
        QVERIFY(r.error.isEmpty());
        QCOMPARE(r.channels.size(), 3);
        QCOMPARE(r.channels[0].number, 5);
        QCOMPARE(r.channels[0].group, QStringLiteral("News"));
        QCOMPARE(r.channels[0].tvgId, QStringLiteral("101"));
        QCOMPARE(r.channels[1].group, QStringLiteral("Sports"));
        QCOMPARE(r.channels[1].number, 2);
        QCOMPARE(r.channels[2].group, QStringLiteral("Other"));
        QVERIFY(PortalClient::isPortalUrl(r.channels[0].url));
        QVERIFY(!r.channels[0].url.contains(QLatin1Char(' ')));
        QCOMPARE(QUrl(r.channels[0].url).host(), account);
        // The key (favorites, last channel) is the portal's channel id.
        QCOMPARE(ChannelModel::channelKey(r.channels[0]), QStringLiteral("s:101"));
        QCOMPARE(ChannelModel::channelKey(r.channels[1]), QStringLiteral("s:102"));
        const QByteArray none = js("{'js':{'data':[]}}");
        QVERIFY(!PortalClient::parseChannels(none, genres, order, account).error.isEmpty());

        const QByteArray link1 = js("{'js':{'id':'101','cmd':'ffmpeg http://cdn.example/play/live.php?mac=00:1A&stream=101&token=xyz'}}");
        const QByteArray link2 = js("{'js':{'cmd':'http://cdn.example/101.m3u8'}}");
        const QByteArray link3 = js("{'js':[]}");
        QCOMPARE(PortalClient::parseLink(link1), QStringLiteral("http://cdn.example/play/live.php?mac=00:1A&stream=101&token=xyz"));
        QCOMPARE(PortalClient::parseLink(link2), QStringLiteral("http://cdn.example/101.m3u8"));
        QCOMPARE(PortalClient::parseLink(link3), QString());

        int count = 0;
        const QByteArray xml = PortalClient::xmltvFromEpg(
            js("{'js':{'data':{'101':[{'name':'Morning <News> & more','descr':'Headlines.','start_timestamp':'1700000000','stop_timestamp':1700003600},"
"{'name':'','start_timestamp':'1700003600','stop_timestamp':'1700007200'}],"
"'102':[{'name':'The Match','start_timestamp':1700000000,'stop_timestamp':1700007200}]}}}"), &count);
        QCOMPARE(count, 2);
        QVERIFY(xml.contains("<channel id=\"101\">"));
        QVERIFY(xml.contains("start=\"20231114221320 +0000\""));
        QVERIFY(xml.contains("Morning &lt;News> &amp; more") || xml.contains("Morning &lt;News&gt; &amp; more"));
        const QByteArray empty = js("{'js':{'data':{}}}");
        QVERIFY(PortalClient::xmltvFromEpg(empty).isEmpty());
    }

    void portal_movies_and_series()
    {
        const QString account = QStringLiteral("acc1");
        const QUrl base(QStringLiteral("http://tv.example:8080"));
        const VodParser::PortalPage page = VodParser::parsePortalPage(js(
            "{'js':{'total_items':30,'max_page_items':14,'data':["
            "{'id':'501','name':'Big Film','year':'2019-05-01','rating_imdb':'7.4','description':'Plot.','director':'D','actors':'A, B',"
            "'genres_str':'Action','time':'125','screenshot_uri':'/stalker_portal/screenshots/1.jpg','cmd':'/media/file_501.mpg',"
            "'added':'2026-01-02 10:00:00','is_series':'0','series':[]},"
            "{'id':'800','name':'Old Show','is_series':'1','series':[1,2,'3'],'cmd':'/media/800.mpg'},"
            "{'id':'802','name':'Quiet Show','is_series':0,'series':[4]},"
            "{'id':'','name':'No id'}]}}"), QStringLiteral("vod"), QStringLiteral("v10"), account, base);
        QCOMPARE(page.pages, 3);
        QCOMPARE(page.movies.size(), 1);
        QCOMPARE(page.series.size(), 2);   // flagged, or with episode numbers
        const VodItem &m = page.movies[0];
        QCOMPARE(m.id, QStringLiteral("501"));
        QCOMPARE(m.year, QStringLiteral("2019"));
        QCOMPARE(m.rating, 7.4);
        QCOMPARE(m.categoryId, QStringLiteral("v10"));
        QCOMPARE(m.poster, QStringLiteral("http://tv.example:8080/stalker_portal/screenshots/1.jpg"));
        QVERIFY(m.added > 0);
        QVERIFY(PortalClient::isPortalUrl(m.url));
        QCOMPARE(QUrl(m.url).path(), QStringLiteral("/vod"));
        const QVariantMap info = page.info.value(QStringLiteral("movie:501"));
        QCOMPARE(info.value("duration").toString(), QStringLiteral("2 h 5 min"));
        QCOMPARE(info.value("cast").toString(), QStringLiteral("A, B"));
        QCOMPARE(page.info.value(QStringLiteral("series:800")).value("numbers").toList().size(), 3);
        QVERIFY(page.series[0].url.isEmpty());

        // The series section's ids get an "s" so they can't clash with the movie section's.
        const VodParser::PortalPage shows = VodParser::parsePortalPage(js("{'js':{'total_items':1,'max_page_items':14,"
            "'data':[{'id':'900','name':'Harbor Lights'}]}}"), QStringLiteral("series"), QStringLiteral("s20"), account, base);
        QCOMPARE(shows.series.size(), 1);
        QCOMPARE(shows.series[0].id, QStringLiteral("s900"));
        QCOMPARE(shows.info.value(QStringLiteral("series:s900")).value("movieId").toString(), QStringLiteral("900"));

        // Seasons carrying their episode numbers, and seasons listing episodes.
        int pages = 0;
        const QVariantList seasons = VodParser::parsePortalSeasonList(js("{'js':{'total_items':2,'max_page_items':14,'data':["
            "{'id':'900:2','name':'Season 2','series':[1,2],'cmd':'/media/900_2.mpg'},"
            "{'id':'900:1','name':'Сезон 1','series':[],'cmd':''}]}}"), &pages);
        QCOMPARE(pages, 1);
        QCOMPARE(seasons.size(), 2);
        QCOMPARE(seasons[0].toMap().value("number").toInt(), 2);
        QCOMPARE(seasons[1].toMap().value("number").toInt(), 1);
        const QVariantList fromNumbers = VodParser::portalEpisodes(account, QStringLiteral("s900"), 2,
            seasons[0].toMap().value("cmd").toString(), seasons[0].toMap().value("numbers").toList());
        QCOMPARE(fromNumbers.size(), 2);
        const QVariantMap e1 = fromNumbers[0].toMap();
        QCOMPARE(e1.value("id").toString(), QStringLiteral("s900:2:1"));
        QCOMPARE(e1.value("season").toInt(), 2);
        QCOMPARE(QUrlQuery(QUrl(e1.value("url").toString())).queryItemValue("series"), QStringLiteral("1"));

        const QVariantList listed = VodParser::parsePortalSeasonList(js("{'js':{'total_items':2,'max_page_items':14,'data':["
            "{'id':'e2','name':'Episode 2','series_number':2,'cmd':'/media/ep2.mpg'},"
            "{'id':'e1','name':'Pilot','series_number':1,'cmd':'/media/ep1.mpg','description':'It begins.'}]}}"));
        const QVariantList eps = VodParser::portalEpisodes(account, QStringLiteral("s901"), 1, QString(), listed);
        QCOMPARE(eps.size(), 2);
        QCOMPARE(eps[0].toMap().value("title").toString(), QStringLiteral("Pilot"));       // in episode order
        QCOMPARE(eps[0].toMap().value("plot").toString(), QStringLiteral("It begins."));
        QCOMPARE(eps[1].toMap().value("title").toString(), QString());                      // "Episode 2" says nothing
        const QUrl ep1(eps[0].toMap().value("url").toString());
        QCOMPARE(QUrl::fromPercentEncoding(QUrlQuery(ep1).queryItemValue("cmd", QUrl::FullyEncoded).toLatin1()), QStringLiteral("/media/ep1.mpg"));
        QVERIFY(!QUrlQuery(ep1).hasQueryItem("series"));
    }

    void portal_catchup()
    {
        // Channels the portal archives get catch-up.
        QStringList order;
        const QString account = QStringLiteral("acc1");
        const PlaylistResult r = PortalClient::parseChannels(js("{'js':{'data':["
            "{'id':'101','name':'News','tv_archive':'1','tv_archive_duration':'168','cmd':'ffmpeg http://localhost/ch/101_'},"
            "{'id':'102','name':'Sport','tv_archive':1,'cmd':'ffmpeg http://localhost/ch/102_'},"
            "{'id':'103','name':'Kids','tv_archive':'0','cmd':'ffmpeg http://localhost/ch/103_'}]}}"), {}, order, account);
        QCOMPARE(r.channels.size(), 3);
        QCOMPARE(r.channels[0].catchupType, QStringLiteral("portal"));
        QCOMPARE(r.channels[0].catchupDays, 7);
        QCOMPARE(r.channels[1].catchupDays, 3);   // length not given: three days
        QCOMPARE(r.channels[2].catchupDays, 0);
        QVERIFY(Catchup::supported(r.channels[0], {}));
        QVERIFY(!Catchup::supported(r.channels[2], {}));
        const QString url = Catchup::url(r.channels[0], 1700000000, 1700003600, 1700100000, {});
        QVERIFY(PortalClient::isPortalUrl(url));
        QCOMPARE(QUrl(url).path(), QStringLiteral("/archive/101"));
        QCOMPARE(QUrlQuery(QUrl(url)).queryItemValue("from"), QStringLiteral("1700000000"));
        QCOMPARE(QUrl(url).host(), account);

        // Programme ids from the guide, and from a day's table.
        auto known = PortalClient::archiveIdsFromEpg(js("{'js':{'data':{'101':["
            "{'id':'p1','start_timestamp':'1700000000'},{'id':'p2','start_timestamp':1700003600}]}}}"));
        QCOMPARE(known.value("101").size(), 2);
        qint64 start = 0;
        QCOMPARE(PortalClient::archiveProgramme(known, QStringLiteral("101"), 1700000600, &start), QStringLiteral("p1"));
        QCOMPARE(start, qint64(1700000000));
        QCOMPARE(PortalClient::archiveProgramme(known, QStringLiteral("101"), 1700003600), QStringLiteral("p2"));
        QCOMPARE(PortalClient::archiveProgramme(known, QStringLiteral("101"), 1699999999), QString());
        QCOMPARE(PortalClient::archiveProgramme(known, QStringLiteral("102"), 1700000600), QString());
        int pages = 0;
        const auto table = PortalClient::parseArchiveTable(js("{'js':{'total_items':25,'max_page_items':10,'data':["
            "{'id':'x1','ch_id':'102','start_timestamp':'1700000000'}]}}"), &pages);
        QCOMPARE(pages, 3);
        QCOMPARE(table.value("102").value(1700000000), QStringLiteral("x1"));
    }

    void tmdb_logos_and_ratings()
    {
        // The logo: a PNG, in English (or without words) when there's none in the viewer's language; best voted.
        const QJsonArray logos = QJsonDocument::fromJson(R"([
            {"file_path":"/fr.png","iso_639_1":"fr","vote_average":9},
            {"file_path":"/en-low.png","iso_639_1":"en","vote_average":2},
            {"file_path":"/en.svg","iso_639_1":"en","vote_average":10},
            {"file_path":"/en-best.png","iso_639_1":"en","vote_average":5.3},
            {"file_path":"/none.png","iso_639_1":null,"vote_average":8}])").array();
        if (TmdbClient::languageCode() == QLatin1String("en")) QCOMPARE(TmdbClient::logoPath(logos), QStringLiteral("/en-best.png"));
        QCOMPARE(TmdbClient::logoPath(QJsonDocument::fromJson(R"([{"file_path":"/x.png","iso_639_1":null}])").array()), QStringLiteral("/x.png"));
        QVERIFY(TmdbClient::logoPath({}).isEmpty());
        // Age ratings: a film's from its release dates, a series' from its content ratings (the US one when the viewer's isn't there).
        const QJsonObject movie = QJsonDocument::fromJson(R"({"release_dates":{"results":[
            {"iso_3166_1":"ZZ","release_dates":[{"certification":"18"}]},
            {"iso_3166_1":"US","release_dates":[{"certification":""},{"certification":"PG-13"}]}]}})").object();
        QCOMPARE(TmdbClient::certification(movie, false), QStringLiteral("PG-13"));
        const QJsonObject tv = QJsonDocument::fromJson(R"({"content_ratings":{"results":[{"iso_3166_1":"US","rating":"TV-MA"}]}})").object();
        QCOMPARE(TmdbClient::certification(tv, true), QStringLiteral("TV-MA"));
        QVERIFY(TmdbClient::certification(QJsonObject(), true).isEmpty());
    }

    void saved_playlist()
    {
        // The channels saved for a quick start: no login in the file, a new
        // password still works, another source's list or a damaged file isn't used.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("channels.saved"));
        const QString user = QStringLiteral("viewer42"), pass = QStringLiteral("s3cretPass");
        PlaylistResult r;
        r.epgUrl = QStringLiteral("http://example.com:8080/xmltv.php?username=%1&password=%2").arg(user, pass);
        r.groupOrder = {QStringLiteral("News"), QStringLiteral("Sport")};
        r.skippedMovies = 12;
        r.skippedSeries = 34;
        for (int i = 1; i <= 3; ++i) {
            Channel c;
            c.number = i;
            c.name = QStringLiteral("Channel %1 é").arg(i);
            c.group = i == 3 ? QStringLiteral("Sport") : QStringLiteral("News");
            c.logo = QStringLiteral("http://img.example.com/%1.png").arg(i);
            c.url = QStringLiteral("http://example.com:8080/live/%1/%2/%3.ts").arg(user, pass).arg(1000 + i);
            c.tvgId = QStringLiteral("ch%1.uk").arg(i);
            c.tvgShiftMinutes = i * 30;
            c.catchupType = QStringLiteral("xc");
            c.catchupDays = i;
            r.channels << c;
        }
        const QStringList secrets{pass, user};
        const QByteArray key = SavedPlaylist::sourceKey(QStringLiteral("xtream\nhttp://example.com:8080\nts"), secrets);
        QVERIFY(SavedPlaylist::save(path, r, key, secrets));

        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray bytes = file.readAll();
        file.close();
        QVERIFY(!bytes.contains(pass.toUtf8()));
        QVERIFY(!bytes.contains(user.toUtf8()));

        PlaylistResult back;
        QVERIFY(SavedPlaylist::read(path, key, secrets, &back));
        QCOMPARE(back.channels.size(), 3);
        QCOMPARE(back.channels[2].url, r.channels[2].url);
        QCOMPARE(back.channels[2].name, r.channels[2].name);
        QCOMPARE(back.channels[1].tvgShiftMinutes, 60);
        QCOMPARE(back.channels[2].catchupDays, 3);
        QCOMPARE(back.epgUrl, r.epgUrl);
        QCOMPARE(back.groupOrder, r.groupOrder);
        QCOMPARE(back.skippedSeries, 34);
        QVERIFY(back.savedAt.isValid());
        QCOMPARE(back.digest, SavedPlaylist::digest(r));   // the same channels as loaded

        // A new password: the saved channels carry it.
        PlaylistResult renewed;
        QVERIFY(SavedPlaylist::read(path, key, {QStringLiteral("n3wPass"), user}, &renewed));
        QCOMPARE(renewed.channels[0].url, QStringLiteral("http://example.com:8080/live/viewer42/n3wPass/1001.ts"));
        // ...and the key doesn't change with it.
        QCOMPARE(SavedPlaylist::sourceKey(QStringLiteral("m3u\nhttp://h/get.php?username=u1&password=p1"),
                                          {QStringLiteral("p1"), QStringLiteral("u1")}),
                 SavedPlaylist::sourceKey(QStringLiteral("m3u\nhttp://h/get.php?username=u1&password=p2"),
                                          {QStringLiteral("p2"), QStringLiteral("u1")}));

        // Another server's list isn't used.
        PlaylistResult other;
        QVERIFY(!SavedPlaylist::read(path, SavedPlaylist::sourceKey(QStringLiteral("xtream\nhttp://other.example\nts"), secrets),
                                     secrets, &other));

        // A changed channel changes the fingerprint.
        PlaylistResult changed = r;
        changed.channels[1].name = QStringLiteral("Renamed");
        QVERIFY(SavedPlaylist::digest(changed) != SavedPlaylist::digest(r));

        // A damaged or cut-off file isn't used, and neither is a missing one.
        QByteArray damaged = bytes;
        damaged[damaged.size() / 2] = char(damaged[damaged.size() / 2] ^ 0x5a);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(damaged);
        file.close();
        PlaylistResult broken;
        QVERIFY(!SavedPlaylist::read(path, key, secrets, &broken));
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(bytes.left(bytes.size() - 7));
        file.close();
        QVERIFY(!SavedPlaylist::read(path, key, secrets, &broken));
        QVERIFY(!SavedPlaylist::read(dir.filePath(QStringLiteral("missing")), key, secrets, &broken));
        QVERIFY(broken.channels.isEmpty());

        // A password inside the username (or the reverse) still comes back exactly.
        PlaylistResult tricky;
        Channel t;
        t.url = QStringLiteral("http://h/live/abcdef/abc/7.ts");
        tricky.channels << t;
        const QStringList overlapping{QStringLiteral("abc"), QStringLiteral("abcdef")};
        QVERIFY(SavedPlaylist::save(path, tricky, key, overlapping));
        PlaylistResult trickyBack;
        QVERIFY(SavedPlaylist::read(path, key, overlapping, &trickyBack));
        QCOMPARE(trickyBack.channels[0].url, t.url);
        const QStringList reversed{QStringLiteral("abcdef"), QStringLiteral("abc")};
        QVERIFY(SavedPlaylist::save(path, tricky, key, reversed));
        QVERIFY(SavedPlaylist::read(path, key, reversed, &trickyBack));
        QCOMPARE(trickyBack.channels[0].url, t.url);
    }

    void tmdb_picture_sizes()
    {
        // Providers list posters at 600×900; a card 287 wide gets TMDB's 300×450, a grid's 170 wide its 220×330.
        const QString base = QStringLiteral("https://image.tmdb.org/t/p/");
        const QString big = base + QStringLiteral("w600_and_h900_bestv2/aBc123.jpg");
        QCOMPARE(TmdbClient::imageAtWidth(big, 287), base + QStringLiteral("w300_and_h450_bestv2/aBc123.jpg"));
        QCOMPARE(TmdbClient::imageAtWidth(big, 300), base + QStringLiteral("w300_and_h450_bestv2/aBc123.jpg"));
        QCOMPARE(TmdbClient::imageAtWidth(big, 170), base + QStringLiteral("w220_and_h330_bestv2/aBc123.jpg"));
        QCOMPARE(TmdbClient::imageAtWidth(big, 430), big);    // nothing smaller covers it
        QCOMPARE(TmdbClient::imageAtWidth(base + QStringLiteral("w600_and_h900_face/a.jpg"), 200), base + QStringLiteral("w220_and_h330_face/a.jpg"));
        QCOMPARE(TmdbClient::imageAtWidth(base + QStringLiteral("w300_and_h450_bestv2/a.jpg"), 287), base + QStringLiteral("w300_and_h450_bestv2/a.jpg"));
        QCOMPARE(TmdbClient::imageAtWidth(base + QStringLiteral("w533_and_h300_bestv2/a.jpg"), 200), base + QStringLiteral("w533_and_h300_bestv2/a.jpg"));   // not a pair known here
        // Plain widths and "original": the next width that covers it.
        QCOMPARE(TmdbClient::imageAtWidth(base + QStringLiteral("w1280/b.jpg"), 764), base + QStringLiteral("w780/b.jpg"));
        QCOMPARE(TmdbClient::imageAtWidth(base + QStringLiteral("original/b.png"), 300), base + QStringLiteral("w342/b.png"));
        QCOMPARE(TmdbClient::imageAtWidth(base + QStringLiteral("w780/b.jpg"), 780), base + QStringLiteral("w780/b.jpg"));
        QCOMPARE(TmdbClient::imageAtWidth(base + QStringLiteral("w154/s.jpg"), 300), base + QStringLiteral("w154/s.jpg"));     // already smaller
        QCOMPARE(TmdbClient::imageAtWidth(base + QStringLiteral("original/b.jpg"), 1900), base + QStringLiteral("original/b.jpg"));
        // Left alone: other hosts, other kinds of file, no width.
        QCOMPARE(TmdbClient::imageAtWidth(QStringLiteral("https://example.com/t/p/w600_and_h900_bestv2/a.jpg"), 287),
                 QStringLiteral("https://example.com/t/p/w600_and_h900_bestv2/a.jpg"));
        QCOMPARE(TmdbClient::imageAtWidth(base + QStringLiteral("original/logo.svg"), 300), base + QStringLiteral("original/logo.svg"));
        QCOMPARE(TmdbClient::imageAtWidth(big, 0), big);
        QCOMPARE(TmdbClient::imageAtWidth(QString(), 287), QString());
    }

    void tmdb_titles()
    {
        auto clean = [](const char *t, const char *y = "") { return TmdbClient::clean(QString::fromUtf8(t), QString::fromUtf8(y)); };
        QCOMPARE(clean("EN - The Matrix (1999) [4K]").title, QStringLiteral("The Matrix"));
        QCOMPARE(clean("EN - The Matrix (1999) [4K]").year, QStringLiteral("1999"));
        QCOMPARE(clean("|EN| Arrival 2016 FHD").title, QStringLiteral("Arrival"));
        QCOMPARE(clean("|EN| Arrival 2016 FHD").year, QStringLiteral("2016"));
        // A title's own first word isn't a provider's tag: "CODA" was looked up
        // as a film called "2021", and took that one's age rating.
        QCOMPARE(clean("CODA - 2021", "2021").title, QStringLiteral("CODA"));
        QCOMPARE(clean("CODA - 2021").year, QStringLiteral("2021"));
        QCOMPARE(clean("UP - 2009").title, QStringLiteral("UP"));
        QCOMPARE(clean("TRON: Legacy (2010)").title, QStringLiteral("TRON: Legacy"));
        QCOMPARE(clean("EN - CODA - 2021").title, QStringLiteral("CODA"));
        QCOMPARE(clean("4K-NF: Dune").title, QStringLiteral("Dune"));
        QCOMPARE(clean("EN - 1917 - 2019").title, QStringLiteral("1917"));
        QCOMPARE(clean("EXYU - Heat").title, QStringLiteral("Heat"));
        QCOMPARE(clean("[FR] Amélie MULTI HEVC").title, QStringLiteral("Amélie"));
        QCOMPARE(clean("4K-NF: Glass Onion").title, QStringLiteral("Glass Onion"));
        QCOMPARE(clean("The.Dark.Knight.2008.1080p.BluRay.x264").title, QStringLiteral("The Dark Knight"));
        QCOMPARE(clean("The.Dark.Knight.2008.1080p.BluRay.x264").year, QStringLiteral("2008"));
        QCOMPARE(clean("Dune: Part Two", "2024").year, QStringLiteral("2024"));
        QCOMPARE(clean("Dune: Part Two", "2024").title, QStringLiteral("Dune: Part Two"));
        const auto br = clean("Blade Runner 2049");
        QCOMPARE(br.title, QStringLiteral("Blade Runner"));
        QCOMPARE(br.withNumber, QStringLiteral("Blade Runner 2049"));
        QCOMPARE(clean("1917").title, QStringLiteral("1917"));          // a year-like title on its own stays
        QCOMPARE(clean("  ").title, QString());

        const QJsonObject answer = QJsonDocument::fromJson(js("{'results':["
            "{'title':'The Matrix Resurrections','release_date':'2021-12-16'},"
            "{'title':'The Matrix','release_date':'1999-03-30'},"
            "{'title':'The Matrix','release_date':'2021-01-01'}]}")).object();
        QCOMPARE(TmdbClient::bestMatch(answer, {QStringLiteral("The Matrix"), QStringLiteral("1999"), {}}, false), 1);
        QCOMPARE(TmdbClient::bestMatch(answer, {QStringLiteral("The Matrix"), QStringLiteral("2020"), {}}, false), 2);   // a year out
        QCOMPARE(TmdbClient::bestMatch(answer, {QStringLiteral("the matrix"), {}, {}}, false), 1);
        QCOMPARE(TmdbClient::bestMatch(answer, {QStringLiteral("Matrix Something"), {}, {}}, false), 0);
        QCOMPARE(TmdbClient::bestMatch(QJsonObject(), {QStringLiteral("X"), {}, {}}, false), -1);
        const QJsonObject shows = QJsonDocument::fromJson(js("{'results':[{'name':'Other','original_name':'Harbor Lights','first_air_date':'2022-01-01'}]}")).object();
        QCOMPARE(TmdbClient::bestMatch(shows, {QStringLiteral("Harbor Lights"), {}, {}}, true), 0);
    }

    void ts_to_hls()
    {
        // A synthetic stream: PAT, PMT (H.264 on PID 0x100, AAC on 0x101), then
        // one video packet every 40 ms carrying the clock, a key frame every second.
        auto pkt = [](int pid, bool start, int cc, const QByteArray &adapt, const QByteArray &payload) {
            QByteArray p(188, char(0xFF));
            p[0] = 0x47;
            p[1] = char((start ? 0x40 : 0) | ((pid >> 8) & 0x1F));
            p[2] = char(pid & 0xFF);
            int pos = 4;
            if (!adapt.isEmpty()) {
                p[3] = char(0x30 | (cc & 0xF));
                p[4] = char(adapt.size());
                for (int i = 0; i < adapt.size(); ++i) p[5 + i] = adapt[i];
                pos = 5 + int(adapt.size());
            } else {
                p[3] = char(0x10 | (cc & 0xF));
            }
            for (int i = 0; i < payload.size() && pos + i < 188; ++i) p[pos + i] = payload[i];
            return p;
        };
        const QByteArray pat = QByteArray::fromHex("00" "00b00d0001c100000001f0000000000000");
        const QByteArray pmt = QByteArray::fromHex("00" "02b0170001c10000e100f000" "1be100f000" "0fe101f000" "00000000");
        auto pcrField = [](qint64 ticks90k, bool key) {
            QByteArray a(7, '\0');
            a[0] = char(0x10 | (key ? 0x40 : 0));
            a[1] = char(ticks90k >> 25); a[2] = char(ticks90k >> 17); a[3] = char(ticks90k >> 9);
            a[4] = char(ticks90k >> 1); a[5] = char(((ticks90k & 1) << 7) | 0x7E); a[6] = 0;
            return a;
        };
        TsSegmenter seg(4.0, 6);
        QByteArray stream;
        stream += pkt(0, true, 0, {}, pat);
        stream += pkt(0x100, false, 0, {}, QByteArray(10, 'x'));   // before the PMT: dropped
        stream += pkt(0x1000, true, 0, {}, pmt);
        for (int i = 0; i < 25 * 30; ++i) {                          // 30 seconds
            const bool key = i % 25 == 0;
            stream += pkt(0x100, true, i, pcrField(qint64(i) * 3600, key), QByteArray(20, 'v'));
            stream += pkt(0x101, true, i, {}, QByteArray(20, 'a'));
        }
        // In awkward pieces, as from the network.
        for (int at = 0; at < stream.size(); at += 1000) seg.feed(stream.mid(at, 1000));
        QCOMPARE(seg.videoPid(), 0x100);
        QCOMPARE(seg.videoStreamType(), 0x1B);
        QVERIFY(seg.segments().size() >= 5);
        QCOMPARE(seg.segments().size(), 6);                          // only the newest kept
        for (const auto &s : seg.segments()) {
            QVERIFY(s.duration >= 3.9 && s.duration <= 5.1);         // cut at the next key frame after 4 s
            QCOMPARE(s.data.size() % 188, 0);
            QCOMPARE(s.data.left(188), pkt(0, true, 0, {}, pat));    // starts with PAT, PMT
            QCOMPARE(int(uchar(s.data[188 + 1]) & 0x1F) << 8 | uchar(s.data[188 + 2]), 0x1000);
            QCOMPARE(int(uchar(s.data[376 + 5])) & 0x40, 0x40);       // then a key frame
        }
        const QByteArray list = seg.playlist(QStringLiteral("seg/"));
        QVERIFY(list.startsWith("#EXTM3U"));
        QVERIFY(list.contains("#EXT-X-TARGETDURATION:4"));
        QVERIFY(list.contains("#EXT-X-MEDIA-SEQUENCE:" + QByteArray::number(seg.segments().first().sequence)));
        QVERIFY(list.contains("seg/" + QByteArray::number(seg.segments().last().sequence) + ".ts"));
        QVERIFY(!list.contains("#EXT-X-ENDLIST"));
        QCOMPARE(seg.segment(seg.segments().first().sequence), seg.segments().first().data);
        QVERIFY(seg.segment(0).isEmpty());                           // dropped long ago
        QVERIFY(TsSegmenter().playlist(QString()).isEmpty());
    }

    // A synthetic H.264 stream whose broadcaster never sets the random-access
    // flag: key frames only show in the video (SPS + IDR), every `gop` frames.
    static QByteArray h264Stream(int frames, int gop, int firstFrame = 0, qint64 clockStart = 0)
    {
        auto pkt = [](int pid, bool start, int cc, const QByteArray &adapt, const QByteArray &payload) {
            QByteArray p(188, char(0xFF));
            p[0] = 0x47;
            p[1] = char((start ? 0x40 : 0) | ((pid >> 8) & 0x1F));
            p[2] = char(pid & 0xFF);
            int pos = 4;
            if (!adapt.isEmpty()) {
                p[3] = char(0x30 | (cc & 0xF));
                p[4] = char(adapt.size());
                for (int i = 0; i < adapt.size(); ++i) p[5 + i] = adapt[i];
                pos = 5 + int(adapt.size());
            } else {
                p[3] = char(0x10 | (cc & 0xF));
            }
            for (int i = 0; i < payload.size() && pos + i < 188; ++i) p[pos + i] = payload[i];
            return p;
        };
        auto pcrField = [](qint64 t) {
            QByteArray a(7, '\0');
            a[0] = 0x10;   // PCR, no random-access flag
            a[1] = char(t >> 25); a[2] = char(t >> 17); a[3] = char(t >> 9);
            a[4] = char(t >> 1); a[5] = char(((t & 1) << 7) | 0x7E); a[6] = 0;
            return a;
        };
        const QByteArray pat = QByteArray::fromHex("00" "00b00d0001c100000001f0000000000000");
        const QByteArray pmt = QByteArray::fromHex("00" "02b0170001c10000e100f000" "1be100f000" "0fe101f000" "00000000");
        const QByteArray pes = QByteArray::fromHex("000001e000008080052100010001");   // PES header with a PTS
        QByteArray out;
        for (int i = firstFrame; i < firstFrame + frames; ++i) {
            if (i % 25 == firstFrame % 25) { out += pkt(0, true, i, {}, pat); out += pkt(0x1000, true, i, {}, pmt); }
            const bool key = i % gop == 0;
            const QByteArray nal = key ? QByteArray::fromHex("0000000109f0" "00000001674d4028" "0000000168ee3c80" "0000000165888400")
                                       : QByteArray::fromHex("0000000109f0" "00000001419a0000");
            out += pkt(0x100, true, i, pcrField(clockStart + qint64(i - firstFrame) * 3600), pes + nal);
            out += pkt(0x101, true, i, {}, QByteArray(20, 'a'));
        }
        return out;
    }

    void ts_key_frames_and_breaks()
    {
        // Key frames found in the video itself; the first segment waits for one.
        const QByteArray sps = QByteArray::fromHex("67");
        TsSegmenter seg(4.0, 8);
        const QByteArray stream = h264Stream(25 * 20, 50, 13);   // starts mid-GOP, a key frame every 2 s
        for (int at = 0; at < stream.size(); at += 777) seg.feed(stream.mid(at, 777));
        QVERIFY(seg.segments().size() >= 3);
        for (const auto &s : seg.segments()) {
            QVERIFY2(s.duration >= 3.9 && s.duration <= 4.1, qPrintable(QString::number(s.duration)));   // whole GOPs
            QVERIFY(TsSegmenter::keyFrameInPayload(s.data.constData() + 376, 0x1B));   // after PAT, PMT: a key frame
            QVERIFY(!s.discontinuity);
        }
        QVERIFY(!seg.playlist(QString()).contains("DISCONTINUITY"));
        QVERIFY(seg.joinData().startsWith(seg.segments().last().data.left(188)));

        // The provider drops and a new connection starts its clock elsewhere:
        // the break is marked, and the next segment starts on a key frame again.
        const int before = int(seg.segments().size());
        seg.feed(QByteArray(100, 0x47));   // half a packet from the old connection
        seg.discontinuity();
        const QByteArray again = h264Stream(25 * 12, 50, 7, 90000LL * 5000);
        for (int at = 0; at < again.size(); at += 1000) seg.feed(again.mid(at, 1000));
        const auto &list = seg.segments();
        int breaks = 0;
        for (const auto &s : list) {
            if (s.discontinuity) ++breaks;
            QVERIFY(TsSegmenter::keyFrameInPayload(s.data.constData() + 376, 0x1B));
        }
        QCOMPARE(breaks, 1);
        QVERIFY(list.size() > 1 && int(list.size()) <= 8);
        QVERIFY(seg.playlist(QString()).contains("#EXT-X-DISCONTINUITY\n"));
        Q_UNUSED(before);
        // Once the break has scrolled off, the playlist counts it.
        const QByteArray more = h264Stream(25 * 40, 50, 0, 90000LL * 9000);
        for (int at = 0; at < more.size(); at += 1000) seg.feed(more.mid(at, 1000));
        const QByteArray later = seg.playlist(QString());
        QVERIFY(!later.contains("#EXT-X-DISCONTINUITY\n"));
        QVERIFY(later.contains("#EXT-X-DISCONTINUITY-SEQUENCE:1\n"));

        // Not key frames: other slices, and data that isn't a frame start.
        const QByteArray s1 = h264Stream(2, 50, 1);                       // frame 1: a P slice
        QVERIFY(!TsSegmenter::keyFrameInPayload(s1.constData() + 2 * 188, 0x1B));
        Q_UNUSED(sps);
    }

    // A TV that stops reading a shared live channel is let go, and the relay
    // says so: the TV's player behind it has no source now (TvPlayer opens
    // the channel again; the TV's player sometimes froze without a word).
    void cast_shared_live_reports_a_stalled_tv()
    {
        QTcpServer provider;
        QVERIFY(provider.listen(QHostAddress::LocalHost));
        connect(&provider, &QTcpServer::newConnection, this, [&] {
            QTcpSocket *s = provider.nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, s, [s] {
                if (!s->readAll().contains("\r\n\r\n") || s->property("going").toBool()) return;
                s->setProperty("going", true);
                s->write("HTTP/1.1 200 OK\r\nContent-Type: video/mp2t\r\nConnection: close\r\n\r\n");
                // Video as fast as it goes, until 20 MB (far more than this relay keeps for a TV).
                const QByteArray video = h264Stream(25 * 8, 50, 3, 90000 * 1000);
                auto sent = std::make_shared<qint64>(0);
                auto more = [s, video, sent] {
                    while (s->bytesToWrite() < 4 * 1024 * 1024 && *sent < 20LL * 1024 * 1024) { s->write(video); *sent += video.size(); }
                };
                connect(s, &QTcpSocket::bytesWritten, s, more);
                more();
            });
        });
        CastRelay relay;
        relay.setListenerHighWater(1024 * 1024);
        CastRelay::Source tv;
        tv.url = QStringLiteral("http://127.0.0.1:%1/live/u/p/9.ts").arg(provider.serverPort());
        tv.shareLive = true;
        const QString path = relay.add(tv);
        QSignalSpy dropped(&relay, &CastRelay::listenerDropped);
        QTcpSocket player;
        player.setReadBufferSize(1);   // asks, then reads nothing
        player.connectToHost(QHostAddress::LocalHost, relay.port());
        QVERIFY(player.waitForConnected(3000));
        player.write("GET " + path.toLatin1() + " HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
        QTRY_VERIFY_WITH_TIMEOUT(dropped.count() >= 1, 20000);
        QVERIFY(path.contains(dropped.first().first().toString()));
    }

    // A stopped stream takes its provider connection with it, and a refusal right
    // after a file's last connection closed is asked once more before the player hears.
    void cast_relay_closes_and_asks_again()
    {
        QTcpServer provider;
        QVERIFY(provider.listen(QHostAddress::LocalHost));
        int requests = 0, closed = 0;
        connect(&provider, &QTcpServer::newConnection, this, [&] {
            QTcpSocket *s = provider.nextPendingConnection();
            connect(s, &QTcpSocket::disconnected, s, [&] { ++closed; });
            connect(s, &QTcpSocket::readyRead, s, [s, &requests] {
                if (!s->readAll().contains("\r\n\r\n")) return;
                if (++requests == 2) {   // the one just after closing: "too many connections"
                    s->write("HTTP/1.1 509 Limit\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                    s->disconnectFromHost();
                    return;
                }
                // A file that isn't finished while the player is there.
                s->write("HTTP/1.1 200 OK\r\nContent-Type: video/mp4\r\nContent-Length: 1000000\r\nConnection: close\r\n\r\n");
                s->write(QByteArray(1000, 'x'));
            });
        });
        CastRelay relay;
        CastRelay::Source movie;
        movie.url = QStringLiteral("http://127.0.0.1:%1/movie/u/p/1.mp4").arg(provider.serverPort());
        auto ask = [&relay](QTcpSocket &player, const QString &path) {
            player.connectToHost(QHostAddress::LocalHost, relay.port());
            if (!player.waitForConnected(3000)) return false;
            player.write("GET " + path.toLatin1() + " HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
            return true;
        };
        const QString first = relay.add(movie);
        QTcpSocket a;
        QByteArray gotA;
        connect(&a, &QTcpSocket::readyRead, &a, [&] { gotA += a.readAll(); });
        QVERIFY(ask(a, first));
        QTRY_VERIFY_WITH_TIMEOUT(gotA.contains("200"), 5000);
        relay.remove(first);
        QTRY_COMPARE_WITH_TIMEOUT(closed, 1, 3000);            // the provider's connection went too

        const QString second = relay.add(movie);
        QTcpSocket b;
        QByteArray gotB;
        connect(&b, &QTcpSocket::readyRead, &b, [&] { gotB += b.readAll(); });
        QVERIFY(ask(b, second));
        QTRY_VERIFY_WITH_TIMEOUT(gotB.contains("\r\n\r\n"), 8000);
        QVERIFY2(gotB.startsWith("HTTP/1.1 200"), gotB.left(40).constData());
        QCOMPARE(requests, 3);
        relay.remove(second);
    }

    void cast_shared_live()
    {
        // A live channel for a TV: one provider connection however many times
        // the TV asks, each answer starting on a key frame, and when the
        // provider drops the channel, Relay connects again and the TV carries on.
        QTcpServer provider;
        QVERIFY(provider.listen(QHostAddress::LocalHost));
        int connections = 0;
        connect(&provider, &QTcpServer::newConnection, this, [&] {
            QTcpSocket *s = provider.nextPendingConnection();
            ++connections;
            const int n = connections;
            connect(s, &QTcpSocket::readyRead, s, [s, n] {
                if (!s->readAll().contains("\r\n\r\n") || s->property("going").toBool()) return;
                s->setProperty("going", true);
                s->write("HTTP/1.1 200 OK\r\nContent-Type: video/mp2t\r\nConnection: close\r\n\r\n");
                // Eight seconds of video, sent quickly, a bit at a time.
                auto data = std::make_shared<QByteArray>(h264Stream(25 * 8, 50, n * 3, qint64(n) * 90000 * 1000));
                auto *t = new QTimer(s);
                QObject::connect(t, &QTimer::timeout, s, [s, data, t, n] {
                    s->write(data->left(20 * 188));
                    data->remove(0, 20 * 188);
                    if (data->isEmpty()) { t->stop(); if (n == 1) s->disconnectFromHost(); }   // the first one drops
                });
                t->start(5);
            });
        });
        CastRelay relay;
        CastRelay::Source tv;
        tv.url = QStringLiteral("http://127.0.0.1:%1/live/u/p/9.ts").arg(provider.serverPort());
        tv.contentType = QStringLiteral("video/vnd.dlna.mpeg-tts");
        tv.forceType = true;
        tv.dlnaFeatures = DlnaRenderer::features(true);
        tv.shareLive = true;
        const QString path = relay.add(tv);
        QVERIFY(path.endsWith(".ts"));
        QTRY_COMPARE_WITH_TIMEOUT(connections, 1, 3000);      // started before the TV asks

        QNetworkAccessManager net;
        const QUrl url(relay.urlFor(path, QHostAddress::LocalHost));
        QNetworkRequest head(url);
        QNetworkReply *h = net.head(head);
        QTRY_VERIFY_WITH_TIMEOUT(h->isFinished(), 5000);
        QCOMPARE(h->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 200);
        QCOMPARE(h->header(QNetworkRequest::ContentTypeHeader).toString(), QStringLiteral("video/vnd.dlna.mpeg-tts"));
        h->deleteLater();

        QTest::qWait(400);   // a segment's worth arrives
        auto got1 = std::make_shared<QByteArray>(), got2 = std::make_shared<QByteArray>();
        QNetworkReply *a = net.get(QNetworkRequest(url));
        connect(a, &QNetworkReply::readyRead, a, [a, got1] { got1->append(a->readAll()); });
        QTest::qWait(100);
        QNetworkReply *b = net.get(QNetworkRequest(url));                   // the TV asks again, overlapping
        connect(b, &QNetworkReply::readyRead, b, [b, got2] { got2->append(b->readAll()); });
        QTRY_VERIFY_WITH_TIMEOUT(got1->size() > 188 * 3 && got2->size() > 188 * 3, 5000);
        QCOMPARE(connections, 1);                                           // still one connection to the provider
        // Both start with PAT, PMT and a key frame.
        for (const auto &g : {got1, got2}) {
            QCOMPARE(uchar(g->at(0)), uchar(0x47));
            QCOMPARE((uchar(g->at(1)) & 0x1F) << 8 | uchar(g->at(2)), 0);
            QVERIFY(TsSegmenter::keyFrameInPayload(g->constData() + 376, 0x1B));
        }
        // The provider drops the channel: Relay connects again, the TV's answer goes on.
        QTRY_COMPARE_WITH_TIMEOUT(connections, 2, 8000);
        const qint64 sizeAtReconnect = got1->size();
        QTRY_VERIFY_WITH_TIMEOUT(got1->size() > sizeAtReconnect + 188 * 50, 5000);
        QVERIFY(a->isRunning());
        relay.clear();
        QTRY_VERIFY_WITH_TIMEOUT(a->isFinished() && b->isFinished(), 3000);
        a->deleteLater();
        b->deleteLater();
    }

    void languages_and_track_choice()
    {
        // Tags in either code form, names in titles, nothing from an "undefined" tag.
        QVERIFY(Languages::matches("en", "eng", ""));
        QVERIFY(Languages::matches("en", "en-US", ""));
        QVERIFY(!Languages::matches("en", "tur", "English"));          // the tag decides
        QVERIFY(Languages::matches("en", "", "English 5.1"));
        QVERIFY(Languages::matches("en", "und", "English"));
        QVERIFY(Languages::matches("tr", "", "Türkçe"));
        QVERIFY(Languages::matches("es", "", "Spanish (Latino)"));
        QVERIFY(!Languages::matches("en", "", "Englishman"));          // whole words only
        QCOMPARE(Languages::mpvList("en"), QStringLiteral("en,eng"));
        QCOMPARE(Languages::mpvList(""), QString());
#ifdef RELAY_HAVE_LIBAV
        const QList<Remuxer::Track> audio = { {"tur", "Türkçe", true}, {"eng", "English", false} };
        QCOMPARE(Remuxer::receiverDefault(audio), 0);
        QCOMPARE(Remuxer::choose(audio, 1, "eng", "English", ""), 1);          // what was picked
        QCOMPARE(Remuxer::choose(audio, 0, "eng", "English", ""), 1);          // same labels, another place
        QCOMPARE(Remuxer::choose(audio, -1, "", "", "en"), 1);                 // Settings' language
        QCOMPARE(Remuxer::choose(audio, -1, "", "", "fr"), -1);                // not there: the TV's own pick
        QCOMPARE(Remuxer::choose(audio, 1, "fre", "Français", "tr"), 0);       // another episode: Settings, then place
#endif
    }

#ifdef RELAY_HAVE_LIBAV
    void cast_remux_chosen_audio()
    {
        // A movie with Turkish first and English second, cast with English:
        // the receiver gets the picture and the English track only.
        const QString ffmpeg = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
        const QString ffprobe = QStandardPaths::findExecutable(QStringLiteral("ffprobe"));
        if (ffmpeg.isEmpty() || ffprobe.isEmpty()) QSKIP("ffmpeg and ffprobe are needed to make a test movie");
        QTemporaryDir dir;
        const QString movie = dir.filePath("movie.mkv");
        QProcess make;
        make.start(ffmpeg, {"-v", "error", "-f", "lavfi", "-i", "testsrc=size=320x240:rate=25",
                            "-f", "lavfi", "-i", "sine=frequency=440", "-f", "lavfi", "-i", "sine=frequency=880",
                            "-t", "60", "-map", "0", "-map", "1", "-map", "2",
                            "-c:v", "mpeg2video", "-g", "25", "-c:a", "aac",
                            "-metadata:s:a:0", "language=tur", "-metadata:s:a:0", "title=Türkçe",
                            "-metadata:s:a:1", "language=eng", "-metadata:s:a:1", "title=English",
                            "-disposition:a:0", "default", "-disposition:a:1", "0", movie});
        QVERIFY(make.waitForFinished(60000));
        QCOMPARE(make.exitCode(), 0);

        const Remuxer::Probe p = Remuxer::probe(movie, QString(), QString());
        QVERIFY2(p.error.isEmpty(), qPrintable(p.error));
        QCOMPARE(p.audio.size(), 2);
        QCOMPARE(p.audio[1].lang, QStringLiteral("eng"));
        QVERIFY(p.duration > 59 && p.duration < 61);

        auto audioOf = [&](const QByteArray &ts) {
            const QString f = dir.filePath(QStringLiteral("out%1.ts").arg(QRandomGenerator::global()->generate()));
            QFile out(f);
            out.open(QIODevice::WriteOnly);
            out.write(ts);
            out.close();
            QProcess pr;
            pr.start(ffprobe, {"-v", "error", "-show_streams", "-of", "json", f});
            pr.waitForFinished(30000);
            QStringList found;   // "video", "audio,eng"
            for (const QJsonValue &v : QJsonDocument::fromJson(pr.readAllStandardOutput()).object().value("streams").toArray()) {
                const QJsonObject o = v.toObject();
                const QString lang = o.value("tags").toObject().value("language").toString();
                found << o.value("codec_type").toString() + (lang.isEmpty() ? QString() : "," + lang);
            }
            return found;
        };

        CastRelay relay;
        QNetworkAccessManager net;
        auto fetch = [&](const QUrl &url) -> QByteArray {
            QNetworkReply *r = net.get(QNetworkRequest(url));
            QElapsedTimer t;
            t.start();
            while (!r->isFinished() && t.elapsed() < 20000) QTest::qWait(10);
            const QByteArray body = r->readAll();
            r->deleteLater();
            return body;
        };

        // Chromecast: HLS made from it, to the end of the movie.
        CastRelay::Source cc;
        cc.url = movie;
        cc.remux = true;
        cc.remuxAudio = 1;
        cc.asHls = true;
        const QString hlsPath = relay.add(cc);
        QVERIFY(hlsPath.endsWith("live.m3u8"));
        const QUrl list(relay.urlFor(hlsPath, QHostAddress::LocalHost));
        // It makes only a little ahead of the receiver, which hasn't asked yet.
        QTest::qWait(1500);
        QByteArray playlist = fetch(list);
        QVERIFY(playlist.count("#EXTINF") <= 8);
        QVERIFY(!playlist.contains("#EXT-X-ENDLIST"));
        QByteArray movieTs;
        int next = 0;
        for (int round = 0; round < 60 && !playlist.contains("#EXT-X-ENDLIST"); ++round) {
            playlist = fetch(list);
            for (const QByteArray &line : playlist.split('\n')) {
                if (line.isEmpty() || line.startsWith('#')) continue;
                const int seq = line.left(line.indexOf('.')).toInt();
                if (seq < next) continue;
                movieTs += fetch(list.resolved(QUrl(QString::fromUtf8(line))));
                next = seq + 1;
            }
            QTest::qWait(50);
        }
        QVERIFY(playlist.contains("#EXT-X-ENDLIST"));        // the whole movie, waiting for the receiver
        const QStringList streams = audioOf(movieTs);
        QVERIFY2(streams.size() == 2, qPrintable(streams.join(" / ")));
        QVERIFY(streams.contains("video"));
        QVERIFY(streams.contains("audio,eng"));
        relay.remove(hlsPath);

        // A TV: one MPEG-TS stream, from 10 s in.
        CastRelay::Source tv = cc;
        tv.asHls = false;
        tv.remuxStart = 10;
        tv.contentType = QStringLiteral("video/mp2t");
        const QString tsPath = relay.add(tv);
        const QByteArray stream = fetch(QUrl(relay.urlFor(tsPath, QHostAddress::LocalHost)));
        QVERIFY(stream.size() > 188 * 100);
        QVERIFY(audioOf(stream).contains("audio,eng"));
        QVERIFY(stream.size() < movieTs.size() * 0.9);        // it started part way in
    }
#endif

    void cast_devices()
    {
        // mDNS: a Chromecast answering the _googlecast._tcp question.
        auto name = [](const QStringList &labels) {
            QByteArray out;
            for (const QString &l : labels) { out += char(l.toUtf8().size()); out += l.toUtf8(); }
            return out + '\0';
        };
        auto rr = [](const QByteArray &owner, int type, const QByteArray &data) {
            QByteArray r = owner;
            r += char(type >> 8); r += char(type & 0xFF);
            r += QByteArray::fromHex("8001" "00000078");
            r += char(data.size() >> 8); r += char(data.size() & 0xFF);
            return r + data;
        };
        const QByteArray service = name({"_googlecast", "_tcp", "local"});
        const QByteArray instance = name({"Chromecast-abc123", "_googlecast", "_tcp", "local"});
        const QByteArray host = name({"abc123", "local"});
        QByteArray txt;
        for (const QByteArray kv : {QByteArray("id=abc123"), QByteArray("md=Chromecast Ultra"), QByteArray("fn=Living Room")}) { txt += char(kv.size()); txt += kv; }
        QByteArray packet = QByteArray::fromHex("0000840000000004" "00000000");
        packet[7] = 1; packet[9] = 0; packet[11] = 3;   // 1 answer, 3 additional
        packet += rr(service, 12, instance);
        packet += rr(instance, 33, QByteArray::fromHex("00000000" "1f49") + host);
        packet += rr(instance, 16, txt);
        packet += rr(host, 1, QByteArray::fromHex("c0a8010f"));
        const auto found = CastDiscovery::parseMdns(packet, QHostAddress(QStringLiteral("192.168.1.99")));
        QCOMPARE(found.size(), 1);
        QCOMPARE(found[0].name, QStringLiteral("Living Room"));
        QCOMPARE(found[0].model, QStringLiteral("Chromecast Ultra"));
        QCOMPARE(found[0].address.toString(), QStringLiteral("192.168.1.15"));
        QCOMPARE(found[0].port, quint16(8009));
        QCOMPARE(found[0].kind, QStringLiteral("chromecast"));
        QVERIFY(CastDiscovery::parseMdns("short", QHostAddress()).isEmpty());
        const QByteArray q = CastDiscovery::mdnsQuery("_googlecast._tcp.local");
        QVERIFY(q.contains("\x0b_googlecast\x04_tcp\x05local"));

        // SSDP and the TV's description.
        QCOMPARE(CastDiscovery::ssdpLocation("HTTP/1.1 200 OK\r\nST: x\r\nLocation: http://192.168.1.20:9197/dmr\r\n\r\n"),
                 QUrl(QStringLiteral("http://192.168.1.20:9197/dmr")));
        QVERIFY(CastDiscovery::ssdpSearch().contains("AVTransport:1"));
        const CastDevice tv = CastDiscovery::parseDescription(
            "<root><device><friendlyName>[TV] Samsung Q80</friendlyName><modelName>QE55</modelName><serviceList>"
            "<service><serviceType>urn:schemas-upnp-org:service:RenderingControl:1</serviceType><controlURL>/rc</controlURL></service>"
            "<service><serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType><controlURL>upnp/control/AVTransport1</controlURL></service>"
            "</serviceList></device></root>", QUrl(QStringLiteral("http://192.168.1.20:9197/dmr")));
        QCOMPARE(tv.name, QStringLiteral("[TV] Samsung Q80"));
        QCOMPARE(tv.controlUrl, QUrl(QStringLiteral("http://192.168.1.20:9197/upnp/control/AVTransport1")));
        QCOMPARE(tv.kind, QStringLiteral("dlna"));
        QVERIFY(!CastDiscovery::parseDescription("<root><device><friendlyName>Speaker</friendlyName></device></root>",
                                                 QUrl(QStringLiteral("http://h/d"))).controlUrl.isValid());

        // DLNA requests carry escaped addresses and metadata.
        const QByteArray didl = DlnaRenderer::didl(QStringLiteral("http://h:1/s/a?x=1&y=2"), QStringLiteral("News <HD> & more"),
                                                   QStringLiteral("video/mp2t"), true);
        QVERIFY(didl.contains("http://h:1/s/a?x=1&amp;y=2"));
        QVERIFY(didl.contains("News &lt;HD&gt; &amp; more"));
        QVERIFY(didl.contains("http-get:*:video/mp2t:DLNA.ORG_OP=00"));
        QVERIFY(DlnaRenderer::soapBody(QStringLiteral("Play"), QStringLiteral("<Speed>1</Speed>")).contains("<u:Play xmlns:u=\"urn:schemas-upnp-org:service:AVTransport:1\"><InstanceID>0</InstanceID><Speed>1</Speed></u:Play>"));

        // Cast protocol messages there and back, two at once and one in pieces.
        QByteArray buffer = ChromecastClient::frame(QStringLiteral("sender-0"), QStringLiteral("receiver-0"),
                                                    QStringLiteral("urn:x-cast:com.google.cast.tp.heartbeat"), "{\"type\":\"PING\"}");
        const QByteArray second = ChromecastClient::frame(QStringLiteral("receiver-0"), QStringLiteral("sender-0"),
                                                          QStringLiteral("urn:x-cast:com.google.cast.media"), QByteArray(300, 'x'));
        buffer += second.left(50);
        auto msgs = ChromecastClient::unframe(buffer);
        QCOMPARE(msgs.size(), 1);
        QCOMPARE(msgs[0].source, QStringLiteral("sender-0"));
        QCOMPARE(msgs[0].destination, QStringLiteral("receiver-0"));
        QCOMPARE(msgs[0].ns, QStringLiteral("urn:x-cast:com.google.cast.tp.heartbeat"));
        QCOMPARE(msgs[0].payload, QByteArray("{\"type\":\"PING\"}"));
        buffer += second.mid(50);
        msgs = ChromecastClient::unframe(buffer);
        QCOMPARE(msgs.size(), 1);
        QCOMPARE(msgs[0].payload.size(), 300);   // a long payload (two-byte length)
        QVERIFY(buffer.isEmpty());

        QCOMPARE(CastService::mimeFor(QStringLiteral("http://p/live/u/p/1.ts"), true), QStringLiteral("video/mp2t"));
        QCOMPARE(CastService::mimeFor(QStringLiteral("http://p/live/u/p/1"), true), QStringLiteral("video/mp2t"));
        QCOMPARE(CastService::mimeFor(QStringLiteral("http://p/x/index.m3u8?t=1"), true), QStringLiteral("application/x-mpegurl"));
        QCOMPARE(CastService::mimeFor(QStringLiteral("http://p/movie/u/p/5.MKV"), false), QStringLiteral("video/x-matroska"));
        QCOMPARE(CastService::mimeFor(QStringLiteral("http://p/movie/u/p/5"), false), QStringLiteral("video/mp4"));
    }

    // Samsung TVs name MPEG-TS their own way and give up on streams labelled
    // otherwise; Relay asks the TV and uses its name.
    void cast_tv_types()
    {
        const QByteArray desc = js("<?xml version='1.0'?><root><URLBase>http://192.168.1.30:9197/</URLBase><device>"
            "<friendlyName>[TV] Samsung 7 Series (50)</friendlyName><modelName>UN50TU7000</modelName><serviceList>"
            "<service><serviceType>urn:schemas-upnp-org:service:ConnectionManager:1</serviceType><controlURL>/cm</controlURL></service>"
            "<service><serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType><controlURL>/avt</controlURL></service>"
            "</serviceList></device></root>");
        const CastDevice d = CastDiscovery::parseDescription(desc, QUrl("http://192.168.1.30:9197/dmr"));
        QCOMPARE(d.controlUrl, QUrl("http://192.168.1.30:9197/avt"));
        QCOMPARE(d.connectionUrl, QUrl("http://192.168.1.30:9197/cm"));

        const QString samsung = "http-get:*:video/vnd.dlna.mpeg-tts:DLNA.ORG_PN=AVC_TS_HD_NA;DLNA.ORG_FLAGS=ED100000000000000000000000000000,"
                                "http-get:*:video/mpeg:*,http-get:*:video/mp4:*,http-get:*:video/x-mkv:*";
        QCOMPARE(DlnaRenderer::pickType(samsung, "video/mp2t"), QString("video/vnd.dlna.mpeg-tts"));
        QCOMPARE(DlnaRenderer::pickType(samsung, "video/x-matroska"), QString("video/x-mkv"));
        QCOMPARE(DlnaRenderer::pickType(samsung, "video/mp4"), QString("video/mp4"));
        // A TV that knows video/mp2t keeps it; one that says nothing gets what it is.
        QCOMPARE(DlnaRenderer::pickType("http-get:*:video/mpeg:*,http-get:*:video/mp2t:*", "video/mp2t"), QString("video/mp2t"));
        QCOMPARE(DlnaRenderer::pickType("", "video/mp2t"), QString("video/mp2t"));
        QCOMPARE(DlnaRenderer::pickType("http-get:*:audio/mpeg:*", "video/mp2t"), QString("video/mp2t"));
        // HLS (the second try for a live channel), under the TV's name for it.
        QCOMPARE(DlnaRenderer::pickType("http-get:*:application/x-mpegURL:*", "application/vnd.apple.mpegurl"),
                 QString("application/x-mpegURL"));

        // Asking ConnectionManager takes no InstanceID; AVTransport does.
        const QByteArray ask = DlnaRenderer::soapBody("GetProtocolInfo", QString(), "urn:schemas-upnp-org:service:ConnectionManager:1");
        QVERIFY(ask.contains("<u:GetProtocolInfo xmlns:u=\"urn:schemas-upnp-org:service:ConnectionManager:1\"></u:GetProtocolInfo>"));
        QVERIFY(DlnaRenderer::soapBody("Play", "<Speed>1</Speed>").contains("<InstanceID>0</InstanceID><Speed>1</Speed>"));

        // The same seek flags in the metadata and on the stream: live can't be sought.
        QVERIFY(DlnaRenderer::didl("http://x/s", "T", "video/vnd.dlna.mpeg-tts", true)
                    .contains("http-get:*:video/vnd.dlna.mpeg-tts:" + DlnaRenderer::features(true).toUtf8()));
        QVERIFY(DlnaRenderer::features(true).startsWith("DLNA.ORG_OP=00"));
        QVERIFY(DlnaRenderer::features(false).startsWith("DLNA.ORG_OP=01"));
    }

    // A Samsung TV plays MPEG-TS but not HLS: an HLS channel goes to it as one
    // continuous TS stream made of the channel's segments.
    void cast_hls_to_ts()
    {
        const QUrl base("http://p/live/ch/index.m3u8");
        auto master = HlsJoiner::parse("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=800000\nlow/i.m3u8\n"
                                       "#EXT-X-STREAM-INF:BANDWIDTH=4000000,RESOLUTION=1920x1080\nhigh/i.m3u8\n", base);
        QVERIFY(master.master);
        QCOMPARE(HlsJoiner::pickVariant(master), QUrl("http://p/live/ch/high/i.m3u8"));
        auto media = HlsJoiner::parse("#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXT-X-MEDIA-SEQUENCE:120\n"
                                      "#EXTINF:4.0,\n120.ts\n#EXTINF:4.0,\n/abs/121.ts\n", base);
        QVERIFY(!media.master);
        QCOMPARE(media.sequence, 120);
        QCOMPARE(media.targetDuration, 4.0);
        QCOMPARE(media.segments, (QList<QUrl>{QUrl("http://p/live/ch/120.ts"), QUrl("http://p/abs/121.ts")}));
        QVERIFY(HlsJoiner::parse("#EXT-X-KEY:METHOD=AES-128,URI=\"k\"\n1.ts\n", base).encrypted);
        QVERIFY(!HlsJoiner::parse("#EXT-X-KEY:METHOD=NONE\n1.ts\n", base).encrypted);
        QVERIFY(HlsJoiner::parse("#EXT-X-MAP:URI=\"init.mp4\"\n1.m4s\n", base).fmp4);

        // The whole way: master -> media playlist -> the last 3 segments, in order.
        QTcpServer provider;
        QVERIFY(provider.listen(QHostAddress::LocalHost));
        QStringList asked;
        connect(&provider, &QTcpServer::newConnection, this, [&] {
            QTcpSocket *s = provider.nextPendingConnection();
            auto buf = std::make_shared<QByteArray>();
            connect(s, &QTcpSocket::readyRead, s, [s, buf, &asked] {
                *buf += s->readAll();
                if (!buf->contains("\r\n\r\n")) return;
                const QByteArray path = buf->split(' ').value(1);
                asked << QString::fromLatin1(path);
                QByteArray body, type = "application/vnd.apple.mpegurl";
                if (path == "/live/ch.m3u8") body = "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1\nhd.m3u8\n";
                else if (path == "/live/hd.m3u8")
                    body = "#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXT-X-MEDIA-SEQUENCE:7\n"
                           "#EXTINF:2,\ns7.ts\n#EXTINF:2,\ns8.ts\n#EXTINF:2,\ns9.ts\n#EXTINF:2,\ns10.ts\n#EXT-X-ENDLIST\n";
                else if (path.startsWith("/live/s")) { type = "video/mp2t"; body = QByteArray(188, char(0x47)) + path.mid(6); }
                s->write("HTTP/1.1 200 OK\r\nContent-Type: " + type + "\r\nContent-Length: " + QByteArray::number(body.size())
                         + "\r\nConnection: close\r\n\r\n" + body);
                s->disconnectFromHost();
            });
        });
        CastRelay relay;
        CastRelay::Source src;
        src.url = QStringLiteral("http://127.0.0.1:%1/live/ch.m3u8").arg(provider.serverPort());
        src.contentType = QStringLiteral("video/vnd.dlna.mpeg-tts");
        src.forceType = true;
        src.dlnaFeatures = DlnaRenderer::features(true);
        src.joinHls = true;
        const QString path = relay.add(src);
        QVERIFY(path.endsWith(".ts"));
        QNetworkAccessManager net;
        QNetworkRequest req{QUrl(relay.urlFor(path, QHostAddress::LocalHost))};
        req.setRawHeader("getcontentFeatures.dlna.org", "1");
        // HEAD first, the way the TV does: headers, no body.
        QNetworkReply *head = net.head(req);
        QTRY_VERIFY_WITH_TIMEOUT(head->isFinished(), 5000);
        QCOMPARE(head->header(QNetworkRequest::ContentTypeHeader).toString(), QStringLiteral("video/vnd.dlna.mpeg-tts"));
        QCOMPARE(head->rawHeader("transferMode.dlna.org"), QByteArray("Streaming"));
        head->deleteLater();
        QNetworkReply *r = net.get(req);
        QTRY_VERIFY_WITH_TIMEOUT(r->isFinished(), 10000);
        const QByteArray got = r->readAll();
        // The playlist ended (a short test), so from the start: s7..s10, in order.
        const QByteArray want = QByteArray(188, char(0x47)) + "s7.ts" + QByteArray(188, char(0x47)) + "s8.ts"
                              + QByteArray(188, char(0x47)) + "s9.ts" + QByteArray(188, char(0x47)) + "s10.ts";
        QCOMPARE(got, want);
        QVERIFY2(asked.mid(0, 2) == (QStringList{"/live/ch.m3u8", "/live/hd.m3u8"}), qPrintable(asked.join(", ")));
        r->deleteLater();
    }

    // A movie through the relay to a player that reads slowly (the TV's, a
    // Chromecast): Relay reads from the provider only as fast as the player
    // takes it. Reading ahead without limit filled the TV's memory and
    // restarted it within half a minute.
    void cast_movie_reads_at_players_pace()
    {
        const qint64 size = 2000LL * 1024 * 1024;   // a 2 GB movie, sent as fast as the network allows
        qint64 sent = 0;
        QTcpServer provider;
        QVERIFY(provider.listen(QHostAddress::LocalHost));
        connect(&provider, &QTcpServer::newConnection, this, [&] {
            QTcpSocket *s = provider.nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, s, [&, s] {
                const QByteArray req = s->readAll();
                if (req.startsWith("GET /movie/u/p/1.mp4 ")) {   // the playlist's server sends it elsewhere
                    s->write("HTTP/1.1 302 Found\r\nLocation: /stream/1.mp4?token=t\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                    s->disconnectFromHost();
                    return;
                }
                s->write("HTTP/1.1 200 OK\r\nContent-Type: video/mp4\r\nAccept-Ranges: bytes\r\nContent-Length: "
                         + QByteArray::number(size) + "\r\nConnection: close\r\n\r\n");
                auto more = [&, s] {
                    while (s->bytesToWrite() < 1024 * 1024 && sent < size) {
                        s->write(QByteArray(256 * 1024, 'M'));
                        sent += 256 * 1024;
                    }
                };
                connect(s, &QTcpSocket::bytesWritten, s, more);
                more();
            });
        });
        CastRelay relay;
        CastRelay::Source movie;
        movie.url = QStringLiteral("http://127.0.0.1:%1/movie/u/p/1.mp4").arg(provider.serverPort());
        const QString path = relay.add(movie);
        QVERIFY(!path.isEmpty());

        // The player: asks for the movie, takes 1 MB, then pauses (its buffer is full).
        QTcpSocket player;
        player.setReadBufferSize(64 * 1024);
        player.connectToHost(QHostAddress::LocalHost, relay.port());
        QVERIFY(player.waitForConnected(3000));
        player.write("GET " + path.toLatin1() + " HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
        qint64 got = 0;
        connect(&player, &QTcpSocket::readyRead, &player, [&] { if (got < 1024 * 1024) got += player.read(64 * 1024).size(); });
        QTRY_VERIFY_WITH_TIMEOUT(got >= 1024 * 1024, 5000);
        QTest::qWait(3000);
        // Relay's own buffers (2 MB from the provider, 4 MB to the player) plus
        // the system's socket buffers; not the movie.
        QVERIFY2(sent < 64LL * 1024 * 1024, qPrintable(QStringLiteral("the provider sent %1 MB while the player took 1 MB")
                                                         .arg(sent / (1024 * 1024))));
    }

    // A provider that doesn't answer a request at all: the relay asks again
    // from the first address, before the player gives up.
    void cast_asks_again_when_provider_hangs()
    {
        int requests = 0;
        QTcpServer provider;
        QVERIFY(provider.listen(QHostAddress::LocalHost));
        connect(&provider, &QTcpServer::newConnection, this, [&] {
            QTcpSocket *s = provider.nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, s, [&, s] {
                const QByteArray req = s->readAll();
                if (!req.startsWith("GET ")) return;
                if (++requests == 1) return;   // the first one: silence
                if (req.startsWith("GET /movie/u/p/1.mp4 ")) {
                    s->write("HTTP/1.1 302 Found\r\nLocation: /stream/1.mp4?token=t\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                } else {
                    QVERIFY(req.toLower().contains("\r\nrange: bytes=100-"));   // (Qt 6.8 sends header names in lower case)
                    s->write("HTTP/1.1 206 Partial Content\r\nContent-Type: video/x-matroska\r\nContent-Range: bytes 100-104/105\r\n"
                             "Content-Length: 5\r\nConnection: close\r\n\r\nmovie");
                }
                s->disconnectFromHost();
            });
        });
        CastRelay relay;
        relay.setAnswerTimeout(300);
        CastRelay::Source movie;
        movie.url = QStringLiteral("http://127.0.0.1:%1/movie/u/p/1.mp4").arg(provider.serverPort());
        const QString path = relay.add(movie);
        QNetworkAccessManager net;
        QNetworkRequest req{QUrl(relay.urlFor(path, QHostAddress::LocalHost))};
        req.setRawHeader("Range", "bytes=100-");
        QNetworkReply *r = net.get(req);
        QTRY_VERIFY_WITH_TIMEOUT(r->isFinished(), 5000);
        QCOMPARE(r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 206);
        QCOMPARE(r->readAll(), QByteArray("movie"));
        QCOMPARE(requests, 3);   // the silent one, then the playlist's address again and its redirect
        r->deleteLater();
    }

    // An MKV with its Info element at the end (HandBrake): the relay moves it
    // into the padding in front, without changing the file's size or any
    // position in it, so a TV that reads only the front knows the length.
    void cast_mkv_info_moved_to_front()
    {
        // EBML: ID bytes, an 8-byte size, the data.
        auto el = [](const QByteArray &id, const QByteArray &data) {
            QByteArray size(8, '\0');
            quint64 v = quint64(data.size()) | (quint64(1) << 56);
            for (int i = 7; i >= 0; --i) { size[i] = char(v & 0xFF); v >>= 8; }
            return id + size + data;
        };
        auto num = [](quint64 v, int bytes) {
            QByteArray b(bytes, '\0');
            for (int i = bytes - 1; i >= 0; --i) { b[i] = char(v & 0xFF); v >>= 8; }
            return b;
        };
        const QByteArray idInfo = QByteArray::fromHex("1549a966");
        const QByteArray info = el(idInfo, el(QByteArray::fromHex("2ad7b1"), num(1000000, 3))
                                           + el(QByteArray::fromHex("4489"), QByteArray::fromHex("4155fd7380000000")));
        auto file = [&](bool infoAtEnd) {
            const QByteArray header = el(QByteArray::fromHex("1a45dfa3"), el(QByteArray::fromHex("4282"), "matroska"));
            const QByteArray padding = el(QByteArray::fromHex("ec"), QByteArray(500, '\0'));
            const QByteArray cluster = el(QByteArray::fromHex("1f43b675"), QByteArray(100000, 'v'));   // past the 64 KB checked
            const QByteArray cues = el(QByteArray::fromHex("1c53bb6b"), QByteArray(300, 'c'));
            auto seekHead = [&](quint64 infoPos) {
                return el(QByteArray::fromHex("114d9b74"), el(QByteArray::fromHex("4dbb"),
                          el(QByteArray::fromHex("53ab"), idInfo) + el(QByteArray::fromHex("53ac"), num(infoPos, 8))));
            };
            const qint64 seekLen = seekHead(0).size();
            const QByteArray body = infoAtEnd
                ? seekHead(quint64(seekLen + padding.size() + cluster.size() + cues.size())) + padding + cluster + cues + info
                : seekHead(quint64(seekLen)) + info + padding + cluster + cues;
            return header + QByteArray::fromHex("1853806701ffffffffffffff") + body;   // a Segment of unknown size
        };
        const QByteArray late = file(true), early = file(false);
        const qint64 voidAt = late.indexOf(QByteArray::fromHex("ec01000000000001f4"));
        QVERIFY(voidAt > 0);

        // The plan and the patch.
        const MkvFrontInfo::Plan plan = MkvFrontInfo::plan(late.left(2000));
        QVERIFY(plan.needed);
        QCOMPARE(plan.voidAt, voidAt);
        QCOMPARE(plan.infoAt, qint64(late.size() - info.size()));
        QCOMPARE(plan.voidSize, qint64(509));
        const QByteArray patch = MkvFrontInfo::patch(plan, late.mid(int(plan.infoAt), 4096));
        QCOMPARE(patch.size(), 509);
        QVERIFY(patch.startsWith(info));
        QCOMPARE(quint8(patch.at(info.size())), quint8(0xEC));
        QVERIFY(!MkvFrontInfo::plan(early.left(2000)).needed);       // already in front
        QVERIFY(MkvFrontInfo::patch(plan, QByteArray("not info")).isEmpty());
        QByteArray expected = late;
        expected.replace(int(voidAt), patch.size(), patch);

        // Through the relay, whole and from the middle of the padding.
        QHash<QString, QByteArray> files{{"/stream/late.mkv", late}, {"/stream/early.mkv", early}, {"/stream/late.mp4", late}};
        // One connection at a time, like providers that answer a second with 509.
        int requests = 0, open = 0, refused = 0;
        QTcpServer provider;
        QVERIFY(provider.listen(QHostAddress::LocalHost));
        connect(&provider, &QTcpServer::newConnection, this, [&] {
            QTcpSocket *sock = provider.nextPendingConnection();
            ++open;
            connect(sock, &QTcpSocket::disconnected, sock, [&, sock] { --open; sock->deleteLater(); });
            connect(sock, &QTcpSocket::readyRead, sock, [&, sock] {
                const QByteArray req = sock->readAll();
                if (!req.startsWith("GET ")) return;
                ++requests;
                if (open > 1) {
                    ++refused;
                    sock->write("HTTP/1.1 509 Bandwidth Limit Exceeded\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                    sock->disconnectFromHost();
                    return;
                }
                const QByteArray asked = req.split(' ').value(1);
                if (asked.startsWith("/movie/")) {   // the playlist's server sends it to a stream server
                    sock->write("HTTP/1.1 302 Found\r\nLocation: /stream/" + asked.mid(7) + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                    sock->disconnectFromHost();
                    return;
                }
                const QByteArray body = files.value(QString::fromLatin1(asked));
                qint64 from = 0, to = body.size() - 1;
                const int r = req.toLower().indexOf("range: bytes=");
                if (r >= 0) {
                    const QList<QByteArray> range = req.mid(r + 13, req.indexOf("\r\n", r) - r - 13).split('-');
                    from = range.value(0).toLongLong();
                    if (!range.value(1).isEmpty()) to = qMin(to, range.value(1).toLongLong());
                }
                const QByteArray part = body.mid(int(from), int(to - from + 1));
                sock->write((r >= 0 ? "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes " + QByteArray::number(from) + '-'
                                          + QByteArray::number(to) + '/' + QByteArray::number(body.size())
                                    : QByteArray("HTTP/1.1 200 OK")) + "\r\nContent-Type: video/x-matroska\r\nContent-Length: "
                            + QByteArray::number(part.size()) + "\r\nConnection: close\r\n\r\n" + part);
                sock->disconnectFromHost();
            });
        });
        CastRelay relay;
        auto get = [&](const QString &path, const QByteArray &range) {
            QNetworkAccessManager net;
            QNetworkRequest req{QUrl(relay.urlFor(path, QHostAddress::LocalHost))};
            if (!range.isEmpty()) req.setRawHeader("Range", range);
            QNetworkReply *r = net.get(req);
            QSignalSpy done(r, &QNetworkReply::finished);
            done.wait(5000);
            r->deleteLater();
            return r->readAll();
        };
        CastRelay::Source src;
        src.url = QStringLiteral("http://127.0.0.1:%1/movie/late.mkv").arg(provider.serverPort());
        const QString path = relay.add(src);
        QCOMPARE(get(path, {}), expected);
        QCOMPARE(requests, 6);   // each through a redirect: the movie (its start checked, then let go), Info, the rest
        QCOMPARE(refused, 0);    // never two at once
        QCOMPARE(get(path, "bytes=" + QByteArray::number(voidAt + 100) + "-"), expected.mid(int(voidAt + 100)));
        QCOMPARE(requests, 8);                                             // checked once
        // Played again (a new stream of the same address): known, no check.
        QCOMPARE(get(relay.add(src), "bytes=0-"), expected);
        QCOMPARE(requests, 10);
        src.url = QStringLiteral("http://127.0.0.1:%1/movie/early.mkv").arg(provider.serverPort());
        requests = 0;
        QCOMPARE(get(relay.add(src), {}), early);                          // nothing to do
        QCOMPARE(requests, 2);                                             // and nothing extra asked
        src.url = QStringLiteral("http://127.0.0.1:%1/movie/late.mp4").arg(provider.serverPort());
        requests = 0;
        QCOMPARE(get(relay.add(src), {}), late);                           // not an MKV: not looked at
        QCOMPARE(requests, 2);
    }

    // A Fire TV (or anything else) added as a Chromecast: say what it is.
    void cast_not_a_chromecast()
    {
        QTcpServer fireTv;
        QVERIFY(fireTv.listen(QHostAddress::LocalHost));
        connect(&fireTv, &QTcpServer::newConnection, this, [&] {
            QTcpSocket *s = fireTv.nextPendingConnection();
            s->disconnectFromHost();
        });
        CastDevice d;
        d.kind = QStringLiteral("chromecast");
        d.address = QHostAddress::LocalHost;
        d.port = fireTv.serverPort();
        ChromecastClient cc(d);
        QSignalSpy failed(&cc, &ChromecastClient::failed);
        cc.load(QStringLiteral("http://127.0.0.1/x"), QStringLiteral("T"), QStringLiteral("video/mp4"), false, 0);
        QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, 10000);
        QVERIFY2(failed.first().first().toString().contains("doesn't answer like a Chromecast"),
                 qPrintable(failed.first().first().toString()));
    }

    // Remotes, controllers and the phone: one set of actions.
    void remote_actions()
    {
        QCOMPARE(RemoteInput::keyFor("ok"), int(Qt::Key_Return));
        QCOMPARE(RemoteInput::keyFor("back"), int(Qt::Key_Escape));
        QCOMPARE(RemoteInput::keyFor("chup"), int(Qt::Key_ChannelUp));
        QCOMPARE(RemoteInput::keyFor("rewind"), int(Qt::Key_AudioRewind));
        QCOMPARE(RemoteInput::keyFor("guide"), 0);   // the user's key: QML decides
        QCOMPARE(RemoteInput::actionForRemoteKey(Qt::Key_Back), QString("back"));
        QCOMPARE(RemoteInput::actionForRemoteKey(Qt::Key_HomePage), QString("home"));
        QCOMPARE(RemoteInput::actionForRemoteKey(Qt::Key_Menu), QString("menu"));
        QCOMPARE(RemoteInput::actionForRemoteKey(Qt::Key_A), QString());
        RemoteInput r;
        QSignalSpy spy(&r, &RemoteInput::action);
        r.trigger("guide");
        r.trigger("ok");   // a key, not an action()
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.first().first().toString(), QString("guide"));
        QVERIFY(RemoteInput::actions().contains("home"));
    }

    // Controller buttons and sticks -> Relay's actions; a virtual pad end to end.
    void gamepad_actions()
    {
        QCOMPARE(Gamepads::actionForButton(0), QString("ok"));       // A / Cross
        QCOMPARE(Gamepads::actionForButton(1), QString("back"));     // B / Circle
        QCOMPARE(Gamepads::actionForButton(3), QString("guide"));    // Y / Triangle
        QCOMPARE(Gamepads::actionForButton(5), QString("home"));     // Xbox / PS button
        QCOMPARE(Gamepads::actionForButton(11), QString("up"));      // D-pad
        QCOMPARE(Gamepads::actionForAxis(1, -30000), QString("up"));
        QCOMPARE(Gamepads::actionForAxis(1, 3000), QString());       // resting: nothing
        QCOMPARE(Gamepads::actionForAxis(5, 30000), QString("pagedown"));
#ifdef RELAY_HAVE_SDL
        RemoteInput remote;
        Gamepads pads(&remote);
        QVERIFY(pads.available());
        pads.setRequireActive(false);
        QSignalSpy connected(&pads, &Gamepads::connectedChanged);
        QSignalSpy actions(&remote, &RemoteInput::action);
        const int index = SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER, SDL_CONTROLLER_AXIS_MAX,
                                                    SDL_CONTROLLER_BUTTON_MAX, 0);
        QVERIFY2(index >= 0, SDL_GetError());
        SDL_Joystick *j = SDL_JoystickOpen(index);
        QVERIFY(j);
        QTRY_VERIFY(!pads.connected().isEmpty());
        SDL_JoystickSetVirtualButton(j, SDL_CONTROLLER_BUTTON_Y, 1);
        QTRY_COMPARE(actions.count(), 1);
        QCOMPARE(actions.first().first().toString(), QString("guide"));
        SDL_JoystickSetVirtualButton(j, SDL_CONTROLLER_BUTTON_Y, 0);
        SDL_JoystickClose(j);
        SDL_JoystickDetachVirtual(index);
        QTRY_VERIFY(pads.connected().isEmpty());
#endif
    }

    // The phone remote: page, pairing, buttons; unpaired phones can't press anything.
    void phone_remote()
    {
        QVERIFY(PhoneRemote::isLocal(QHostAddress("192.168.0.20")));
        QVERIFY(PhoneRemote::isLocal(QHostAddress("::ffff:10.1.2.3")));
        QVERIFY(PhoneRemote::isLocal(QHostAddress("127.0.0.1")));
        QVERIFY(!PhoneRemote::isLocal(QHostAddress("8.8.8.8")));
        const QVariantMap q = PhoneRemote::qr("http://192.168.0.231:8800");
        QVERIFY(q.value("size").toInt() >= 21);
        QCOMPARE(q.value("modules").toString().size(), q.value("size").toInt() * q.value("size").toInt());

        QSettings().remove("phone");
        QSettings().setValue("phone/shareContinue", false);   // shared Continue watching runs the server too
        RemoteInput remote;
        PhoneRemote phone(&remote);
        QVERIFY(!phone.running());   // off until it's turned on
        phone.setEnabled(true);
        QTRY_VERIFY_WITH_TIMEOUT(phone.running(), 12000);   // 8800, or the next one after waiting for it
        QCOMPARE(phone.code().size(), 4);
        phone.setNowShowing("4791 · Take the Lead");
        const QString base = QStringLiteral("http://127.0.0.1:%1").arg(phone.port());
        QNetworkAccessManager net;
        auto call = [&](const QByteArray &method, const QString &path, const QByteArray &body = {}, const QByteArray &token = {}) {
            QNetworkRequest req{QUrl(base + path)};
            if (!token.isEmpty()) req.setRawHeader("X-Relay-Token", token);
            if (!body.isEmpty()) req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
            QNetworkReply *r = net.sendCustomRequest(req, method, body);
            QSignalSpy done(r, &QNetworkReply::finished);
            done.wait(5000);
            r->deleteLater();
            return qMakePair(r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), r->readAll());
        };
        auto page = call("GET", "/");
        QCOMPARE(page.first, 200);
        QVERIFY(page.second.contains("Pair this phone"));
        QCOMPARE(call("POST", "/a/guide").first, 403);                       // not paired
        QCOMPARE(call("POST", "/pair", "{\"code\":\"nope\"}").first, 403);    // wrong code
        auto paired = call("POST", "/pair", QJsonDocument(QJsonObject{{"code", phone.code()}}).toJson());
        QCOMPARE(paired.first, 200);
        const QByteArray token = QJsonDocument::fromJson(paired.second).object().value("token").toString().toLatin1();
        QVERIFY(token.size() >= 32);
        QCOMPARE(phone.paired(), 1);
        auto state = call("GET", "/state", {}, token);
        QVERIFY(state.second.contains("\"paired\":true"));
        QVERIFY(state.second.contains("Take the Lead"));
        QSignalSpy actions(&remote, &RemoteInput::action);
        QCOMPARE(call("POST", "/a/guide", {}, token).first, 204);
        QCOMPARE(actions.count(), 1);
        QCOMPARE(actions.first().first().toString(), QString("guide"));
        QCOMPARE(call("POST", "/a/format-disk", {}, token).first, 400);     // only Relay's buttons
        // Forgetting phones: the token stops working, and the code changes.
        const QString oldCode = phone.code();
        phone.forgetPhones();
        QCOMPARE(call("POST", "/a/guide", {}, token).first, 403);
        QVERIFY(phone.code() != oldCode || phone.code().size() == 4);
        // Five wrong codes: a new code, and a minute's wait.
        for (int i = 0; i < 5; ++i) call("POST", "/pair", "{\"code\":\"x\"}");
        QCOMPARE(call("POST", "/pair", QJsonDocument(QJsonObject{{"code", phone.code()}}).toJson()).first, 429);
        phone.setEnabled(false);
        QVERIFY(!phone.running());
        QSettings().remove("phone");
    }

    // Setup from the phone: the page runs with the phone remote off, and the
    // QR code's key pairs one phone, once, while it's fresh.
    void phone_setup()
    {
        QSettings().remove("phone");
        QSettings().setValue("phone/shareContinue", false);
        RemoteInput remote;
        PhoneRemote phone(&remote);
        QVERIFY(!phone.running());
        QVERIFY(phone.setupUrl().isEmpty());
        phone.setSetup(true);
        QVERIFY(!phone.enabled());                                 // the phone remote stays off in Settings
        QTRY_VERIFY_WITH_TIMEOUT(phone.running(), 12000);
        const QString key = phone.setupKey();
        QCOMPARE(key.size(), 24);
        if (!phone.url().isEmpty()) QCOMPARE(phone.setupUrl(), phone.url() + "/#k=" + key);
        const QString base = QStringLiteral("http://127.0.0.1:%1").arg(phone.port());
        QNetworkAccessManager net;
        auto pair = [&](const QJsonObject &body) {
            QNetworkRequest req{QUrl(base + "/pair")};
            req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
            QNetworkReply *r = net.post(req, QJsonDocument(body).toJson());
            QSignalSpy done(r, &QNetworkReply::finished);
            done.wait(5000);
            r->deleteLater();
            return qMakePair(r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), r->readAll());
        };
        QCOMPARE(pair({{"key", "0123456789abcdef01234567"}}).first, 403);   // not this key
        auto ok = pair({{"key", key}});
        QCOMPARE(ok.first, 200);
        QVERIFY(QJsonDocument::fromJson(ok.second).object().value("token").toString().size() >= 32);
        QCOMPARE(phone.paired(), 1);
        QVERIFY(phone.setupKey() != key);                          // a new QR code for the next phone
        QCOMPARE(pair({{"key", key}}).first, 403);                 // used
        // Add a provider from the phone: paired phones only, checked, and the
        // login never comes back.
        const QByteArray token = QJsonDocument::fromJson(ok.second).object().value("token").toString().toLatin1();
        auto send = [&](const QByteArray &path, const QJsonObject &body, const QByteArray &tok) {
            QNetworkRequest req{QUrl(base + path)};
            req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
            if (!tok.isEmpty()) req.setRawHeader("X-Relay-Token", tok);
            QNetworkReply *r = body.isEmpty() ? net.get(req) : net.post(req, QJsonDocument(body).toJson());
            QSignalSpy done(r, &QNetworkReply::finished);
            done.wait(5000);
            r->deleteLater();
            return qMakePair(r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), r->readAll());
        };
        QSignalSpy provided(&phone, &PhoneRemote::providerSubmitted);
        const QJsonObject xtream{{"kind", "xtream"}, {"name", "Main"}, {"server", "http://p.example:8080"},
                                 {"user", "viewer"}, {"pass", "s3cret-pass"}};
        QCOMPARE(send("/setup/provider", xtream, {}).first, 403);                          // not paired
        QCOMPARE(send("/setup/provider", QJsonObject{{"kind", "ftp"}}, token).first, 400);
        QCOMPARE(send("/setup/provider", QJsonObject{{"kind", "m3u"}, {"link", " "}}, token).first, 400);
        QCOMPARE(provided.count(), 0);
        QCOMPARE(send("/setup/provider", xtream, token).first, 204);
        QCOMPARE(provided.count(), 1);
        const QVariantMap got = provided.first().first().toMap();
        QCOMPARE(got.value("kind").toString(), QString("xtream"));
        QCOMPARE(got.value("server").toString(), QString("http://p.example:8080"));
        QCOMPARE(got.value("pass").toString(), QString("s3cret-pass"));
        QCOMPARE(phone.setupStatus(), QString("busy"));
        const auto st = send("/state", {}, token);
        QVERIFY(st.second.contains("\"setup\":true"));
        QVERIFY(st.second.contains("\"setupStatus\":\"busy\""));
        QVERIFY(!st.second.contains("setupGoal"));                            // the first playlist
        phone.setSetupGoal("Main provider");                                  // from Settings: change this one
        QVERIFY(send("/state", {}, token).second.contains("\"setupGoal\":\"Main provider\""));
        phone.setSetupGoal("");
        QVERIFY(!st.second.contains("s3cret-pass") && !st.second.contains("viewer"));
        QVERIFY(PhoneRemote::checkProvider({{"kind", "portal"}, {"portal", "http://x/c/"}, {"mac", "00:1A:79:00:00:01"}}).isEmpty());
        QVERIFY(!PhoneRemote::checkProvider({{"kind", "m3u"}, {"link", QString(3000, 'x')}}).isEmpty());
        // Test: paired phones only; busy until Relay answers, then the answer (never the login).
        QSignalSpy testAsked(&phone, &PhoneRemote::testRequested);
        QCOMPARE(send("/setup/test", xtream, {}).first, 403);
        QCOMPARE(send("/setup/test", xtream, token).first, 202);
        QCOMPARE(testAsked.count(), 1);
        QVERIFY(send("/state", {}, token).second.contains("\"setupTest\":{\"busy\":true}"));
        phone.setTestResult(false, "Wrong username or password.");
        const auto tested = send("/state", {}, token).second;
        QVERIFY(tested.contains("Wrong username or password.") && tested.contains("\"ok\":false"));
        QVERIFY(!tested.contains("s3cret-pass"));
        // Adding it: the progress or the reason goes to the phone, without addresses (they can hold the login).
        phone.setSetupStatus("failed");
        phone.setSetupText("Error transferring http://p.example:8080/player_api.php?username=viewer&password=s3cret-pass - server replied: Forbidden");
        const auto failed = send("/state", {}, token).second;
        QVERIFY(failed.contains("Error transferring the address - server replied: Forbidden"));
        QVERIFY(!failed.contains("s3cret-pass") && !failed.contains("p.example"));
        QCOMPARE(PhoneRemote::withoutAddresses("Downloading playlist… 40.0 MB"), QString("Downloading playlist… 40.0 MB"));

        // More options: the guide address and user agent go along.
        QSignalSpy more(&phone, &PhoneRemote::providerSubmitted);
        QJsonObject withMore = xtream;
        withMore.insert("epg", "http://guide.example/epg.xml");
        withMore.insert("ua", "VLC/3.0");
        QCOMPARE(send("/setup/provider", withMore, token).first, 204);
        QCOMPARE(more.first().first().toMap().value("epg").toString(), QString("http://guide.example/epg.xml"));
        QCOMPARE(more.first().first().toMap().value("ua").toString(), QString("VLC/3.0"));

        // Restore a backup: up (bigger than other requests may be), what's in it, then restored and started again.
        QString described, restored;
        int restarts = 0;
        phone.setBackupHandlers(
            [&](const QString &f) {
                described = f;
                QFile file(f);
                file.open(QIODevice::ReadOnly);
                return file.readAll().startsWith("RELAY")
                    ? QVariantMap{{"ok", true}, {"locked", true}, {"created", "28/11/2026"}, {"playlists", QStringList{"Main", "Spare"}}}
                    : QVariantMap{{"ok", false}, {"error", "That isn't a Relay backup."}};
            },
            [&](const QString &f, const QString &pass) { if (pass != "open sesame") return QString("wrong"); restored = f; return QString(); },
            [&] { ++restarts; });
        auto upload = [&](const QByteArray &path, const QByteArray &body) {
            QNetworkRequest req{QUrl(base + path)};
            req.setHeader(QNetworkRequest::ContentTypeHeader, "application/octet-stream");
            req.setRawHeader("X-Relay-Token", token);
            QNetworkReply *r = net.post(req, body);
            QSignalSpy done(r, &QNetworkReply::finished);
            done.wait(5000);
            r->deleteLater();
            return qMakePair(r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), r->readAll());
        };
        auto bad = upload("/setup/backup", "not a backup");
        QCOMPARE(bad.first, 400);
        QCOMPARE(bad.second, QByteArray("That isn't a Relay backup."));
        QCOMPARE(upload("/setup/backup/restore", {}).first, 409);           // nothing sent yet
        auto good = upload("/setup/backup", "RELAY" + QByteArray(200 * 1024, 'x'));   // 200 KB
        QCOMPARE(good.first, 200);
        QVERIFY(good.second.contains("28/11/2026") && good.second.contains("Spare"));
        QVERIFY(good.second.contains("\"locked\":true"));
        QCOMPARE(upload("/setup/backup/restore", "{\"passphrase\":\"no\"}").first, 400);   // the file waits for the right one
        QVERIFY(QFile::exists(described));
        QCOMPARE(upload("/setup/backup/restore", "{\"passphrase\":\"open sesame\"}").first, 202);
        QCOMPARE(restored, described);
        QVERIFY(!QFile::exists(described));                                // the copy is gone
        QTRY_COMPARE_WITH_TIMEOUT(restarts, 1, 4000);
        // Too old: replaced after its lifetime.
        phone.setSetupKeyLifetime(200);
        QVERIFY(pair({{"key", phone.setupKey()}}).first == 200);   // (this one restarts the clock)
        const QString aging = phone.setupKey();
        QTRY_VERIFY_WITH_TIMEOUT(phone.setupKey() != aging, 2000);
        QCOMPARE(pair({{"key", aging}}).first, 403);
        // Setup ends (a playlist was added): the page stops, unless the phone remote is on.
        phone.setSetup(false);
        QVERIFY(!phone.running());
        QVERIFY(phone.setupUrl().isEmpty());
        QVERIFY(!PhoneRemote::checkProvider({{"kind", "xtream"}, {"server", "s"}}).isEmpty());
        phone.setEnabled(true);
        QTRY_VERIFY_WITH_TIMEOUT(phone.running(), 12000);
        phone.setSetup(true);
        phone.setSetup(false);
        QVERIFY(phone.running());

        // After setup: a backup downloaded to a paired phone, only while Relay offers it.
        const QString here = QStringLiteral("http://127.0.0.1:%1").arg(phone.port());
        auto get = [&](const QByteArray &path, const QByteArray &tok) {
            QNetworkRequest req{QUrl(here + path)};
            if (!tok.isEmpty()) req.setRawHeader("X-Relay-Token", tok);
            QNetworkReply *r = net.get(req);
            QSignalSpy done(r, &QNetworkReply::finished);
            done.wait(5000);
            r->deleteLater();
            return qMakePair(r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), r->readAll());
        };
        int made = 0;
        phone.setBackupMaker([&](const QString &pass) { if (pass != "open sesame") return QByteArray(); ++made; return QByteArray("{\"relayBackup\":1}"); });
        QSignalSpy downloaded(&phone, &PhoneRemote::backupDownloaded);
        auto fetchBackup = [&](const QByteArray &tok, const QByteArray &pass = "open sesame") {
            QNetworkRequest req{QUrl(here + "/backup.relaybackup")};
            req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
            if (!tok.isEmpty()) req.setRawHeader("X-Relay-Token", tok);
            QNetworkReply *r = net.post(req, "{\"passphrase\":\"" + pass + "\"}");
            QSignalSpy done(r, &QNetworkReply::finished);
            done.wait(5000);
            r->deleteLater();
            return qMakePair(r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), r->readAll());
        };
        QCOMPARE(fetchBackup(token).first, 409);            // not offered
        QVERIFY(!get("/state", token).second.contains("offerBackup"));
        QVERIFY(phone.setupUrl().isEmpty());
        phone.setOfferBackup(true);
        QVERIFY(!phone.setupUrl().isEmpty());     // a QR code pairs a phone that hasn't the page open
        QVERIFY(get("/state", token).second.contains("\"offerBackup\":true"));
        QCOMPARE(fetchBackup({}).first, 403);              // paired phones only
        QCOMPARE(fetchBackup("nope").first, 403);
        QCOMPARE(fetchBackup(token, "short").first, 400);  // not without a passphrase
        QCOMPARE(get("/backup.relaybackup", token).first, 404);
        QCOMPARE(made, 0);
        const auto file = fetchBackup(token);
        QCOMPARE(file.first, 200);
        QCOMPARE(file.second, QByteArray("{\"relayBackup\":1}"));
        QCOMPARE(made, 1);
        QCOMPARE(downloaded.count(), 1);
        phone.setOfferBackup(false);
        QVERIFY(phone.setupUrl().isEmpty());
        QVERIFY(phone.running());                 // the phone remote is still on
        // The set-up tour, the same way: answered from the phone only while it is open on the screen.
        {
            ChannelModel tourChannels;
            AppSettings tourSettings;
            SetupTour tour(&tourChannels, &tourSettings);
            phone.setTour(&tour);
            QCOMPARE(get("/tour", token).first, 409);                       // not open
            phone.setOfferTour(true);
            QVERIFY(!phone.setupUrl().isEmpty());
            QVERIFY(get("/state", token).second.contains("\"offerTour\":true"));
            QCOMPARE(get("/tour", {}).first, 403);                           // paired phones only
            const auto t = get("/tour", token);
            QCOMPARE(t.first, 200);
            QVERIFY(t.second.contains("\"ready\":false") && t.second.contains("countries"));
            phone.setOfferTour(false);
            QCOMPARE(get("/tour", token).first, 409);
            QVERIFY(phone.setupUrl().isEmpty());
            phone.setTour(nullptr);
        }
        {
            ChannelModel editChannels;
            phone.setChannels(&editChannels);
            QCOMPARE(get("/edit/groups", token).first, 409);                // not offered
            phone.setOfferEdit(true);
            QVERIFY(get("/state", token).second.contains("\"offerEdit\":true"));
            QCOMPARE(get("/edit/groups", {}).first, 403);
            QCOMPARE(get("/edit/groups", token).first, 200);
            phone.setOfferEdit(false);
            QCOMPARE(get("/edit/groups", token).first, 409);
            phone.setChannels(nullptr);
        }
        // The problem report, the same way.
        phone.setReportMaker([] { return QByteArray("a report"); }, [] { return QStringLiteral("https://github.com/x/y/issues/new?body=z"); });
        QCOMPARE(get("/report.txt", token).first, 409);
        phone.setOfferReport(true);
        QVERIFY(!phone.setupUrl().isEmpty());
        QVERIFY(get("/state", token).second.contains("https://github.com/x/y/issues/new?body=z"));
        QCOMPARE(get("/report.txt", {}).first, 403);
        QCOMPARE(get("/report.txt", token).second, QByteArray("a report"));
        phone.setOfferReport(false);
        QCOMPARE(get("/report.txt", token).first, 409);
        QVERIFY(phone.setupUrl().isEmpty());
        phone.setEnabled(false);
        QVERIFY(!phone.running());
        // Offered with the phone remote off: the page runs for it, then stops.
        phone.setOfferBackup(true);
        QTRY_VERIFY_WITH_TIMEOUT(phone.running(), 12000);   // (another Relay may hold the port: it tries again)
        phone.setOfferBackup(false);
        QVERIFY(!phone.running());
        QSettings().remove("phone");
    }

    // The browse home's rows, and trailers.
    void vod_browse_and_trailers()
    {
        QCOMPARE(Trailers::youtubeId("dQw4w9WgXcQ"), QString("dQw4w9WgXcQ"));
        QCOMPARE(Trailers::youtubeId("https://www.youtube.com/watch?v=dQw4w9WgXcQ&t=3"), QString("dQw4w9WgXcQ"));
        QCOMPARE(Trailers::youtubeId("https://youtu.be/dQw4w9WgXcQ"), QString("dQw4w9WgXcQ"));
        QCOMPARE(Trailers::youtubeId("https://www.youtube.com/embed/dQw4w9WgXcQ"), QString("dQw4w9WgXcQ"));
        QCOMPARE(Trailers::youtubeId("http://cdn/trailer.mp4"), QString());
        QCOMPARE(Trailers::pageUrl("dQw4w9WgXcQ"), QString("https://www.youtube.com/watch?v=dQw4w9WgXcQ"));
        const QJsonArray videos = QJsonDocument::fromJson(js("[{'site':'YouTube','type':'Teaser','key':'tease','official':true},"
            "{'site':'Vimeo','type':'Trailer','key':'vim'},{'site':'YouTube','type':'Trailer','key':'fan','official':false},"
            "{'site':'YouTube','type':'Trailer','key':'real','official':true}]")).array();
        QCOMPARE(TmdbClient::trailerKey(videos), QString("real"));
        QCOMPARE(TmdbClient::trailerKey(QJsonArray()), QString());

        // yt-dlp (a stand-in here): YouTube -> video and audio addresses, remembered.
        QTemporaryDir dir;
#ifndef Q_OS_WIN
        const QString tool = dir.filePath("yt-dlp");
        {
            QFile f(tool);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("#!/bin/sh\necho \"$@\" >> \"$0.calls\"\necho http://v/video.mp4\necho http://v/audio.m4a\n");
        }
        QFile::setPermissions(tool, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        qputenv("RELAY_YTDLP", tool.toUtf8());
        {
            Trailers t;
            QVERIFY(t.available());
            QSignalSpy ok(&t, &Trailers::resolved);
            t.resolve("dQw4w9WgXcQ");
            QTRY_COMPARE(ok.count(), 1);
            QCOMPARE(ok.first().at(1).toString(), QString("http://v/video.mp4"));
            QCOMPARE(ok.first().at(2).toString(), QString("http://v/audio.m4a"));
            t.resolve("https://youtu.be/dQw4w9WgXcQ");   // the same one: no second run
            QCOMPARE(ok.count(), 2);
            QFile calls(tool + ".calls");
            QVERIFY(calls.open(QIODevice::ReadOnly));
            QCOMPARE(calls.readAll().count('\n'), 1);
            t.resolve("http://cdn/trailer.mp4");          // direct: as it is
            QCOMPARE(ok.count(), 3);
            QCOMPARE(ok.last().at(1).toString(), QString("http://cdn/trailer.mp4"));
        }
        qunsetenv("RELAY_YTDLP");
#endif

        // Rows: Continue watching and Favorites first, then the provider's categories.
        UserLibrary lib(dir.filePath("library.json"));
        VodService vod(&lib, dir.filePath("vod"));
        vod.setSource(M3uParser::parse(
            "#EXTM3U\n#EXTINF:-1,Live\nhttp://h/live/u/p/1.ts\n"
            "#EXTINF:-1 group-title=\"Shows\",Show S01 E01\nhttp://h/series/u/p/1.mp4\n"
            "#EXTINF:-1 group-title=\"Films\",Alpha Film\nhttp://cdn/a.mp4\n"
            "#EXTINF:-1 group-title=\"Films\",Beta Film\nhttp://cdn/b.mp4\n"
            "#EXTINF:-1 group-title=\"Other\",Gamma\nhttp://cdn/c.mkv\n"));
        vod.ensureLoaded();
        QTRY_VERIFY2(vod.loaded(), qPrintable(vod.status() + " | " + vod.error()));
        auto ids = [&] { QStringList out; for (const QVariant &v : vod.shelves(24)) out << v.toMap().value("id").toString(); return out; };
        QCOMPARE(ids(), (QStringList{"c:Films", "c:Other"}));
        const QVariantMap films = vod.shelves(24).first().toMap();
        QCOMPARE(films.value("label").toString(), QString("Films"));
        QCOMPARE(films.value("items").toList().size(), 2);
        QCOMPARE(films.value("items").toList().first().toMap().value("progress").toDouble(), -1.0);

        QSignalSpy details(&vod, &VodService::detailsReady);
        const QString gamma = vod.shelves(24).last().toMap().value("items").toList().first().toMap().value("id").toString();
        vod.requestDetails("movie", gamma);
        QTRY_COMPARE(details.count(), 1);
        const QVariantMap d = details.takeFirst().first().toMap();
        vod.saveProgress(vod.playback(d), 300, 3000);
        vod.toggleFavorite("movie", gamma);
        QCOMPARE(ids(), (QStringList{"continue", "favorites", "c:Films", "c:Other"}));
        const QVariantMap cont = vod.shelves(24).first().toMap().value("items").toList().first().toMap();
        QCOMPARE(cont.value("title").toString(), QString("Gamma"));
        QCOMPARE(cont.value("progress").toDouble(), 0.1);
        // Details asked again (remembered): the favorite and progress as they are now.
        vod.requestDetails("movie", gamma);
        QTRY_COMPARE(details.count(), 1);
        const QVariantMap again = details.takeFirst().first().toMap();
        QVERIFY(again.value("favorite").toBool());
        QCOMPARE(again.value("pos").toDouble(), 300.0);
    }

    void cast_relay()
    {
        // Playlists are rewritten so every part comes through Relay.
        QStringList seen;
        const QByteArray out = CastRelay::rewritePlaylist(
            "#EXTM3U\r\n#EXT-X-KEY:METHOD=AES-128,URI=\"key.bin\"\r\n#EXTINF:4,\r\nseg1.ts?tok=a\r\n#EXTINF:4,\r\nhttp://cdn.example/x/seg2.ts\r\n",
            QUrl(QStringLiteral("http://p.example/live/chan/index.m3u8")),
            [&seen](const QString &target) { seen << target; return QStringLiteral("/u/T/%1.ts").arg(seen.size() - 1); });
        QCOMPARE(seen, QStringList({QStringLiteral("http://p.example/live/chan/key.bin"),
                                    QStringLiteral("http://p.example/live/chan/seg1.ts?tok=a"),
                                    QStringLiteral("http://cdn.example/x/seg2.ts")}));
        QVERIFY(out.contains("URI=\"/u/T/0.ts\""));
        QVERIFY(out.contains("\n/u/T/1.ts\n"));
        QVERIFY(out.contains("\n/u/T/2.ts\n"));
        QVERIFY(!out.contains('\r'));

        // The relay itself: a stream from a little server, through Relay, with
        // the channel's user agent going to the provider.
        QTcpServer provider;
        QVERIFY(provider.listen(QHostAddress::LocalHost));
        QByteArray askedWith;
        connect(&provider, &QTcpServer::newConnection, this, [&] {
            QTcpSocket *s = provider.nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, s, [s, &askedWith] {
                askedWith += s->readAll();
                if (!askedWith.contains("\r\n\r\n")) return;
                s->write("HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: 1880\r\nConnection: close\r\n\r\n");
                s->write(QByteArray(1880, 0x47));
                s->disconnectFromHost();
            });
        });
        CastRelay relay;
        const QString path = relay.add({QStringLiteral("http://127.0.0.1:%1/live/1.ts").arg(provider.serverPort()),
                                        QStringLiteral("TestAgent/1"), QString(), false, QStringLiteral("video/mp2t")});
        QVERIFY(path.startsWith(QLatin1String("/s/")));
        const QString url = relay.urlFor(path, QHostAddress::LocalHost);
        QVERIFY(url.startsWith(QLatin1String("http://127.0.0.1:")));
        QNetworkAccessManager net;
        QNetworkRequest req{QUrl(url)};
        req.setRawHeader("getcontentFeatures.dlna.org", "1");
        QNetworkReply *r = net.get(req);
        QTRY_VERIFY_WITH_TIMEOUT(r->isFinished(), 5000);
        QCOMPARE(r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 200);
        QCOMPARE(r->readAll(), QByteArray(1880, 0x47));
        QCOMPARE(r->header(QNetworkRequest::ContentTypeHeader).toString(), QStringLiteral("video/mp2t"));
        QVERIFY(r->hasRawHeader("contentFeatures.dlna.org"));
        QCOMPARE(r->rawHeader("Access-Control-Allow-Origin"), QByteArray("*"));
        QVERIFY(askedWith.toLower().contains("user-agent: testagent/1"));
        r->deleteLater();

        // For a DLNA TV: the TV's name for the type, even over the provider's,
        // and the same live flags the TV was given.
        CastRelay::Source tv;
        tv.url = QStringLiteral("http://127.0.0.1:%1/live/2.ts").arg(provider.serverPort());
        tv.contentType = QStringLiteral("video/vnd.dlna.mpeg-tts");
        tv.forceType = true;
        tv.dlnaFeatures = DlnaRenderer::features(true);
        askedWith.clear();
        const QString tvPath = relay.add(tv);
        QVERIFY2(tvPath.endsWith(".ts"), qPrintable(tvPath));   // Samsung goes by the ending
        QNetworkRequest tvReq{QUrl(relay.urlFor(tvPath, QHostAddress::LocalHost))};
        tvReq.setRawHeader("getcontentFeatures.dlna.org", "1");
        QNetworkReply *tr = net.get(tvReq);
        QTRY_VERIFY_WITH_TIMEOUT(tr->isFinished(), 5000);
        QCOMPARE(tr->header(QNetworkRequest::ContentTypeHeader).toString(), QStringLiteral("video/vnd.dlna.mpeg-tts"));
        QCOMPARE(QString::fromLatin1(tr->rawHeader("contentFeatures.dlna.org")), DlnaRenderer::features(true));
        tr->deleteLater();

        // Unknown or stopped streams aren't served.
        QNetworkReply *bad = net.get(QNetworkRequest(QUrl(relay.urlFor(QStringLiteral("/s/nope/stream"), QHostAddress::LocalHost))));
        QTRY_VERIFY_WITH_TIMEOUT(bad->isFinished(), 5000);
        QCOMPARE(bad->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 404);
        relay.remove(path);
        QNetworkReply *gone = net.get(QNetworkRequest(QUrl(url)));
        QTRY_VERIFY_WITH_TIMEOUT(gone->isFinished(), 5000);
        QCOMPARE(gone->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 404);
        bad->deleteLater();
        gone->deleteLater();
    }


    void update_versions()
    {
        QCOMPARE(Updater::compareVersions("0.10.0", "0.9.9"), 1);
        QCOMPARE(Updater::compareVersions("v1.2", "1.2.0"), 0);
        QCOMPARE(Updater::compareVersions("1.2.0", "1.2.1"), -1);
        // A beta is before the version it leads to, and betas go in order (beta.10 after beta.2).
        QCOMPARE(Updater::compareVersions("2.0.0-beta", "2.0.0"), -1);
        QCOMPARE(Updater::compareVersions("2.0.0", "2.0.0-beta.3"), 1);
        QCOMPARE(Updater::compareVersions("1.0.0-beta.2", "1.0.0-beta.10"), -1);
        QCOMPARE(Updater::compareVersions("1.0.0-beta.1", "1.0.0-beta.1"), 0);
        QCOMPARE(Updater::compareVersions("1.0.0-beta.9", "1.0.1"), -1);
        QCOMPARE(Updater::compareVersions("1.0.0-rc.1", "1.0.0-beta.9"), 1);
        QCOMPARE(Updater::compareVersions("1.0", "0.99.99"), 1);

        const QByteArray release = js("{'tag_name':'v0.3.1','html_url':'https://h/r','body':'notes','draft':false,'prerelease':false,"
                                      "'assets':[{'name':'Relay-0.3.1-windows.zip','url':'u1','size':1},"
                                      "{'name':'Relay-0.3.1-setup.exe','url':'u2','size':42,'digest':'sha256:ABCD'}]}");
        QVariantMap r = Updater::parseRelease(release, "windows");
        QCOMPARE(r.value("version").toString(), QString("0.3.1"));
        QCOMPARE(r.value("assetUrl").toString(), QString("u2"));
        QCOMPARE(r.value("assetSize").toLongLong(), 42);
        QCOMPARE(r.value("sha256").toString(), QString("abcd"));
        QCOMPARE(r.value("page").toString(), QString("https://h/r"));
        // No installer for Linux: the version (and page) without a download.
        r = Updater::parseRelease(release, "linux");
        QCOMPARE(r.value("version").toString(), QString("0.3.1"));
        QVERIFY(!r.contains("assetUrl"));
        // Drafts, pre-releases and tags that aren't versions are ignored.
        QVERIFY(Updater::parseRelease(js("{'tag_name':'v9','draft':true}"), "windows").isEmpty());
        QVERIFY(Updater::parseRelease(js("{'tag_name':'v9','prerelease':true}"), "windows").isEmpty());
        QVERIFY(Updater::parseRelease(js("{'tag_name':'nightly'}"), "windows").isEmpty());
        // A tag with a suffix is a version only for Beta.
        QVERIFY(Updater::parseRelease(js("{'tag_name':'v1.0.0-beta.1'}"), "windows").isEmpty());
        QCOMPARE(Updater::parseRelease(js("{'tag_name':'v1.0.0-beta.1','prerelease':true}"), "windows", true).value("version").toString(),
                 QString("1.0.0-beta.1"));
        QVERIFY(Updater::parseRelease(js("{'tag_name':'v1.0.0-beta.1','draft':true}"), "windows", true).isEmpty());
        // Beta takes the newest of the list, drafts and Stable's choice included.
        const QByteArray list = js("[{'tag_name':'v1.0.0-beta.2','prerelease':true},{'tag_name':'v1.0.0-beta.10','prerelease':true},"
                                   "{'tag_name':'v1.1.0','draft':true},{'tag_name':'v0.9.0'}]");
        QCOMPARE(Updater::newestRelease(list, "windows", true).value("version").toString(), QString("1.0.0-beta.10"));
        QCOMPARE(Updater::newestRelease(list, "windows", false).value("version").toString(), QString("0.9.0"));
    }

    // A GitHub token that is turned away is said (the bell keeps it), and clears when it is taken away.
    void update_token_refused()
    {
        QSettings().remove("updates");
        GithubServer gh;
        gh.rejectToken = true;
        qputenv("RELAY_UPDATE_URL", gh.base().toUtf8());
        qputenv("RELAY_UPDATE_REPO", "me/relay");
        {
            Updater up;
            QSignalSpy refused(&up, &Updater::tokenRefused);
            QSignalSpy works(&up, &Updater::tokenWorks);
            up.setToken("old-token");                       // checks at once
            QTRY_COMPARE(refused.count(), 1);
            up.setToken(QString());                         // no token: nothing to refuse
            QCOMPARE(works.count(), 1);
            // Without a token, the answer isn't about one: nothing is said either way.
            up.check(true);
            QTRY_VERIFY(up.state().isEmpty() || up.state() == QStringLiteral("error"));
            QCOMPARE(refused.count(), 1);
        }
        QSettings().remove("updates");
        qunsetenv("RELAY_UPDATE_URL");
        qunsetenv("RELAY_UPDATE_REPO");
    }

    void update_channels()
    {
        QSettings().remove("updates");
        GithubServer gh;
        qputenv("RELAY_UPDATE_URL", gh.base().toUtf8());
        qputenv("RELAY_UPDATE_REPO", "me/relay");
        const QString version = QCoreApplication::applicationVersion();
        QCoreApplication::setApplicationVersion("0.8.2");
        {
            Updater up;
            QVERIFY(!up.beta());
            up.check(true);
            QTRY_COMPARE(up.latestVersion(), QString("0.9.0"));   // Stable: GitHub's "latest"
            QVERIFY(gh.requests.last().startsWith("/repos/me/relay/releases/latest"));
            up.setBeta(true);   // checks again
            QVERIFY(up.beta());
            QVERIFY(up.latestVersion().isEmpty());   // what Stable found isn't offered meanwhile
            QTRY_COMPARE(up.latestVersion(), QString("1.0.0-beta.10"));
            QVERIFY(up.available());
            QVERIFY(gh.requests.last().startsWith("/repos/me/relay/releases?"));
        }
        {
            Updater up;   // the choice is kept
            QVERIFY(up.beta());
            // A beta running is offered the next beta, and later the version itself.
            QCoreApplication::setApplicationVersion("1.0.0-beta.2");
            up.check(true);
            QTRY_COMPARE(up.latestVersion(), QString("1.0.0-beta.10"));
            QVERIFY(up.available());
            QCoreApplication::setApplicationVersion("1.0.0-beta.10");
            QVERIFY(!up.available());
            // Back to Stable: 0.9.0 isn't newer than the beta running, so nothing is offered (no going back).
            up.setBeta(false);
            QTRY_COMPARE(up.latestVersion(), QString("0.9.0"));
            QVERIFY(!up.available());
        }
        QSettings().remove("updates");
        QCoreApplication::setApplicationVersion(version);
        qunsetenv("RELAY_UPDATE_URL");
        qunsetenv("RELAY_UPDATE_REPO");
    }

    void update_check_and_download()
    {
        QSettings().remove("updates");
        GithubServer gh;
        gh.requireToken = "tok123";
        qputenv("RELAY_UPDATE_URL", gh.base().toUtf8());
        qputenv("RELAY_UPDATE_REPO", "me/relay");
        qputenv("RELAY_UPDATE_NO_INSTALL", "1");
        const QString version = QCoreApplication::applicationVersion();
        QCoreApplication::setApplicationVersion("0.8.2");

        Updater up;
        QCOMPARE(up.repository(), QString("me/relay"));
        // Private repository without a token: explained, nothing offered.
        up.check(true);
        QTRY_COMPARE(up.state(), QString("error"));
        QVERIFY(up.status().contains("token"));
        QVERIFY(up.needsToken());
        QVERIFY(!up.available());

        up.setToken("tok123");   // checks again
        QVERIFY(up.hasToken());
        QTRY_VERIFY(up.available());
        QVERIFY(!up.needsToken());
        QCOMPARE(up.latestVersion(), QString("0.9.0"));
        QVERIFY(up.offered());
        QCOMPARE(up.notes(), QString("Better things"));

        // Later: still available, but not offered again for this version.
        up.later();
        QVERIFY(up.available());
        QVERIFY(!up.offered());
        QSettings().remove("updates/skipped");

        // Download (with the checksum GitHub lists), on any system in the test.
        gh.digest = "sha256:" + QCryptographicHash::hash(gh.file, QCryptographicHash::Sha256).toHex();
        QVariantMap rel = Updater::parseRelease([&] {
            // The same release, for Windows, so there's an installer to fetch.
            QNetworkAccessManager nam; QNetworkRequest req(QUrl(gh.base() + "/repos/me/relay/releases/latest"));
            req.setRawHeader("Authorization", "Bearer tok123");
            QNetworkReply *r = nam.get(req);
            QSignalSpy done(r, &QNetworkReply::finished);
            done.wait(5000);
            const QByteArray b = r->readAll(); r->deleteLater(); return b;
        }(), "windows");
        QVERIFY(rel.contains("sha256"));
        QSignalSpy got(&up, &Updater::downloaded);
        up.setReleaseForTest(rel);
        up.updateNow();
        QTRY_COMPARE_WITH_TIMEOUT(got.count(), 1, 10000);
        QCOMPARE(up.state(), QString("installing"));
        const QString path = got.first().first().toString();
        {
            QFile f(path);   // closed again: Windows can't delete an open file
            QVERIFY(f.open(QIODevice::ReadOnly));
            QCOMPARE(f.readAll(), gh.file);
        }
        // The token went to the API, but not to the other host that had the file.
        bool assetWithToken = false, fileWithoutToken = false;
        for (const QByteArray &r : gh.requests) {
            if (r == "/repos/me/relay/releases/assets/7|Bearer tok123") assetWithToken = true;
            if (r == "/download/setup.exe|") fileWithoutToken = true;
        }
        QVERIFY2(assetWithToken && fileWithoutToken, gh.requests.join(", "));

        // A file that doesn't match the checksum isn't run.
        Updater up2;
        rel.insert("sha256", QString(64, '0'));
        up2.setReleaseForTest(rel);
        QSignalSpy got2(&up2, &Updater::downloaded);
        up2.updateNow();
        QTRY_COMPARE_WITH_TIMEOUT(up2.state(), QString("error"), 10000);
        QVERIFY(up2.status().contains("checksum"));
        QCOMPARE(got2.count(), 0);
        QVERIFY(!QFile::exists(path));

        up.setToken("");
        QVERIFY(!up.hasToken());
        QCoreApplication::setApplicationVersion(version);
        qunsetenv("RELAY_UPDATE_URL"); qunsetenv("RELAY_UPDATE_REPO"); qunsetenv("RELAY_UPDATE_NO_INSTALL");
        QSettings().remove("updates");
    }

    void trakt_watched()
    {
        const QJsonArray movies = QJsonDocument::fromJson(js("[{'plays':2,'movie':{'title':'Arrival','year':2016,'ids':{'trakt':1}}},"
                                                             "{'movie':{'title':''}}]")).array();
        const QJsonArray shows = QJsonDocument::fromJson(js("[{'show':{'title':'Harbor Lights','year':2022},'seasons':["
                                                            "{'number':1,'episodes':[{'number':1},{'number':2}]},{'number':2,'episodes':[{'number':5}]}]}]")).array();
        const QVariantMap w = TraktService::parseWatched(movies, shows);
        QCOMPARE(w.value("movies").toList().size(), 1);
        QCOMPARE(w.value("movies").toList()[0].toMap().value("year").toInt(), 2016);
        const QVariantList eps = w.value("episodes").toList();
        QCOMPARE(eps.size(), 3);
        QCOMPARE(eps[2].toMap().value("season").toInt(), 2);
        QCOMPARE(eps[2].toMap().value("episode").toInt(), 5);
        QCOMPARE(TraktService::titleKey(QStringLiteral("|EN| Arrival 2016 FHD")), QStringLiteral("arrival"));
        QCOMPARE(VodService::matchKey(QStringLiteral("EN - Harbor Lights [4K]")), QStringLiteral("harborlights"));
    }

    void trakt_sign_in_without_secret()
    {
        // Trakt apps made since its 2026 changes have no Client Secret:
        // signing in, refreshing and signing out send none, and no redirect
        // address. An older app's secret still goes along.
        TraktServer trakt;
        qputenv("RELAY_TRAKT_URL", trakt.base().toUtf8());
        QSettings().remove("trakt");
        const QString builtIn = TraktService::builtInClientId();
        TraktService::setBuiltInClientId(QString());   // a build without Relay's own app
        {
            TraktService t;
            QVERIFY(!t.configured());
            t.signIn(QStringLiteral("client-1"), QString());
            QVERIFY(t.configured());
            QVERIFY(!t.hasSecret());
            QTRY_VERIFY(t.connected());
            QCOMPARE(trakt.last("/oauth/device/code").value("client_id").toString(), QStringLiteral("client-1"));
            const QJsonObject device = trakt.last("/oauth/device/token");
            QCOMPARE(device.value("code").toString(), QStringLiteral("dev1"));
            QCOMPARE(device.value("client_id").toString(), QStringLiteral("client-1"));
            QVERIFY(!device.contains("client_secret"));

            // The first call after signing in is turned away: Relay refreshes once and carries on.
            QTRY_COMPARE(t.user(), QStringLiteral("viewer"));
            const QJsonObject refresh = trakt.last("/oauth/token");
            QCOMPARE(refresh.value("grant_type").toString(), QStringLiteral("refresh_token"));
            QCOMPARE(refresh.value("refresh_token").toString(), QStringLiteral("r1"));
            QCOMPARE(refresh.value("client_id").toString(), QStringLiteral("client-1"));
            QVERIFY(!refresh.contains("client_secret"));
            QVERIFY(!refresh.contains("redirect_uri"));

            t.signOut();
            QVERIFY(!t.connected());
            QTRY_VERIFY(trakt.asked("/oauth/revoke"));
            QCOMPARE(trakt.last("/oauth/revoke").value("token").toString(), QStringLiteral("a2"));   // the refreshed one
            QVERIFY(!trakt.last("/oauth/revoke").contains("client_secret"));

            // An older app with a secret: it's sent. Another app's Client ID drops it.
            t.signIn(QStringLiteral("client-2"), QStringLiteral("older-secret"));
            QVERIFY(t.hasSecret());
            QTRY_VERIFY(t.connected());
            QCOMPARE(trakt.last("/oauth/device/token").value("client_secret").toString(), QStringLiteral("older-secret"));
            t.signOut();
            t.signIn(QStringLiteral("client-3"), QString());
            QVERIFY(!t.hasSecret());
            QTRY_VERIFY(t.connected());
            QCOMPARE(trakt.last("/oauth/device/token").value("client_id").toString(), QStringLiteral("client-3"));
            QVERIFY(!trakt.last("/oauth/device/token").contains("client_secret"));
            t.signOut();
        }
        TraktService::setBuiltInClientId(builtIn);
        QSettings().remove("trakt");
        qunsetenv("RELAY_TRAKT_URL");
    }

    // The provider turning a login away is told apart from an account that has simply ended.
    void provider_refusal_is_not_an_ended_account()
    {
        QVERIFY(ProviderTest::account(R"({"user_info":{"auth":0}})").refused);
        QVERIFY(ProviderTest::account(R"({"user_info":{"auth":1,"status":"Banned"}})").refused);
        QVERIFY(ProviderTest::account(R"({"user_info":{"auth":1,"status":"Disabled"}})").refused);
        const ProviderTest::Account ended = ProviderTest::account(R"({"user_info":{"auth":1,"status":"Expired","exp_date":"1764547200"}})");
        QVERIFY(!ended.ok && !ended.refused);
        QVERIFY(!ProviderTest::account(R"({"user_info":{"auth":1,"status":"Active","exp_date":"4102444800"}})").refused);
    }

    // Trakt taking the sign-in back signs Relay out of it and says so (the bell keeps that).
    void trakt_sign_in_lost_is_announced()
    {
        TraktServer trakt;
        trakt.refuseRefresh = true;       // the first call is turned away, and the refresh isn't taken
        qputenv("RELAY_TRAKT_URL", trakt.base().toUtf8());
        QSettings().remove("trakt");
        const QString builtIn = TraktService::builtInClientId();
        TraktService::setBuiltInClientId(QString());
        {
            TraktService t;
            QSignalSpy lost(&t, &TraktService::signInLost);
            QSignalSpy said(&t, &TraktService::message);
            QSignalSpy works(&t, &TraktService::signInOk);
            t.signIn(QStringLiteral("client-1"), QString());
            QTRY_COMPARE(lost.count(), 1);
            QCOMPARE(lost.first().first().toString(), QStringLiteral("main"));
            QVERIFY(!t.connected());
            QVERIFY(said.count() >= 1);
            // Signing in again works, and says so (the bell's notice goes).
            const int before = works.count();
            trakt.refuseRefresh = false;
            trakt.turnAwayOnce = false;
            t.signIn(QStringLiteral("client-1"), QString());
            QTRY_VERIFY(t.connected());
            QVERIFY(works.count() > before);
            QCOMPARE(works.last().first().toString(), QStringLiteral("main"));
        }
        TraktService::setBuiltInClientId(builtIn);
        QSettings().remove("trakt");
        qunsetenv("RELAY_TRAKT_URL");
    }

    void trakt_relays_own_app()
    {
        // Relay's own Trakt app: connecting is just the code, with its
        // Client ID and no secret; choosing it forgets the user's own app.
        TraktServer trakt;
        qputenv("RELAY_TRAKT_URL", trakt.base().toUtf8());
        QSettings().remove("trakt");
        const QString builtIn = TraktService::builtInClientId();
        TraktService::setBuiltInClientId(QStringLiteral("relay-app"));
        {
            TraktService t;
            QVERIFY(t.builtIn());
            QVERIFY(t.configured());
            QVERIFY(!t.ownApp());
            t.connectRelay();
            QTRY_VERIFY(t.connected());
            QCOMPARE(trakt.last("/oauth/device/code").value("client_id").toString(), QStringLiteral("relay-app"));
            QCOMPARE(trakt.last("/oauth/device/token").value("client_id").toString(), QStringLiteral("relay-app"));
            QVERIFY(!trakt.last("/oauth/device/token").contains("client_secret"));
            QTRY_COMPARE(t.user(), QStringLiteral("viewer"));
            QCOMPARE(trakt.last("/oauth/token").value("client_id").toString(), QStringLiteral("relay-app"));
            t.signOut();

            // Their own app instead, then back to Relay's: its ID and secret are forgotten.
            t.signIn(QStringLiteral("own-app"), QStringLiteral("own-secret"));
            QVERIFY(t.ownApp());
            QTRY_VERIFY(t.connected());
            QCOMPARE(trakt.last("/oauth/device/code").value("client_id").toString(), QStringLiteral("own-app"));
            t.signOut();
            t.connectRelay();
            QVERIFY(!t.ownApp());
            QVERIFY(!t.hasSecret());
            QVERIFY(QSettings().value("trakt/clientId").toString().isEmpty());
            QTRY_VERIFY(t.connected());
            QCOMPARE(trakt.last("/oauth/device/token").value("client_id").toString(), QStringLiteral("relay-app"));
            QVERIFY(!trakt.last("/oauth/device/token").contains("client_secret"));
            t.signOut();
        }
        { TraktService t; QVERIFY(!t.ownApp()); QVERIFY(t.configured()); }   // kept after a restart
        TraktService::setBuiltInClientId(builtIn);
        QSettings().remove("trakt");
        qunsetenv("RELAY_TRAKT_URL");
    }

    // Trakt hears "start" when a movie starts and "stop" once when it's left
    // or finished, however often it's asked: a stop of 80% or more adds a play.
    // Thumbs become Trakt ratings: 10 up, 1 down, for the movie or the show.
    // AI with your own key: each company's request, the key check, and
    // nothing private in what goes out.
    void ai_own_key()
    {
        AiServer server;
        QSettings().remove("ai");
        AiService ai;
        ai.setBaseUrl(server.base());
        QVERIFY(!ai.connected());

        // A key that's turned away isn't kept.
        ai.setProvider("claude");
        QSignalSpy checked(&ai, &AiService::keyChecked);
        QSignalSpy refused(&ai, &AiService::keyRefused);
        QSignalSpy works(&ai, &AiService::keyWorks);
        ai.setKey("bad-key");
        QTRY_COMPARE(checked.count(), 1);
        QCOMPARE(checked.takeFirst().first().toBool(), false);
        QVERIFY(!ai.hasKey());
        QVERIFY(ai.statusBad());
        QCOMPARE(refused.count(), 1);                      // the bell is told
        QCOMPARE(refused.first().first().toString(), QStringLiteral("claude"));

        ai.setKey("good-key-1");
        QTRY_COMPARE(checked.count(), 1);
        QVERIFY(checked.takeFirst().first().toBool());
        QVERIFY(ai.hasKey());
        QVERIFY(ai.connected());
        QVERIFY(works.count() >= 1);                       // and the notice can go
        QCOMPARE(ai.model(), QStringLiteral("claude-opus-5-5"));
        QVERIFY(server.requests.last().head.contains("x-api-key: good-key-1"));
        QVERIFY(server.requests.last().head.contains("anthropic-version:"));

        // What goes out is cleaned: logins, servers, addresses and links.
        ai.setPrivateWords([] { return QStringList{"viewer77", "s3cretpass", "tv.provider.example"}; });
        const QJsonObject input{
            {"titles", QJsonArray{"Harbor Lights", "Night Shift"}},
            {"note", "from http://tv.provider.example:8080/get.php?username=viewer77&password=s3cretpass"},
            {"also", QJsonArray{QJsonObject{{"where", "tv.provider.example and 10.0.0.5:8000"}},
                                "rtmp://cdn.example/live/1", "mail me@example.org", "user viewer77"}}};
        const QJsonObject schema{{"type", "object"}, {"properties", QJsonObject{{"titles", QJsonObject{{"type", "array"}}}}}};
        QJsonObject got;
        QString error = "pending";
        ai.ask("Pick one.", input, schema, [&](const QJsonObject &a, const QString &e) { got = a; error = e; });
        QTRY_COMPARE(error, QString());
        QCOMPARE(got.value("titles").toArray().first().toString(), QStringLiteral("Harbor Lights"));
        const AiServer::Request sent = server.requests.last();
        QCOMPARE(sent.path, QByteArray("/v1/messages"));
        for (const char *secret : {"viewer77", "s3cretpass", "provider.example", "10.0.0.5", "rtmp:", "http:", "me@example.org"}) {
            QVERIFY2(!sent.body.contains(secret), secret);
            QVERIFY2(!ai.lastSent().contains(QString::fromLatin1(secret)), secret);
        }
        QVERIFY(sent.body.contains("Harbor Lights"));
        QVERIFY(sent.body.contains("Night Shift"));


        QCOMPARE(AiService::languageName("de"), QString("German"));
        const QJsonObject body = QJsonDocument::fromJson(sent.body).object();
        QCOMPARE(body.value("model").toString(), QStringLiteral("claude-opus-5-5"));
        QCOMPARE(body.value("output_config").toObject().value("format").toObject().value("type").toString(), QStringLiteral("json_schema"));
        QVERIFY(ai.lastSent().contains("Harbor Lights"));

        // The key is kept for its company: back to Claude finds it again.
        ai.setProvider("openai");
        QVERIFY(!ai.hasKey());
        ai.setKey("good-key-2");
        QTRY_VERIFY(ai.connected());
        QVERIFY(server.requests.last().head.contains("authorization: bearer good-key-2"));
        QCOMPARE(ai.models(), (QStringList{"o4-mini", "gpt-5"}));   // chat models only
        error = "pending";
        ai.ask("Pick one.", QJsonObject{{"titles", QJsonArray{"Harbor Lights"}}}, schema,
               [&](const QJsonObject &a, const QString &e) { got = a; error = e; });
        QTRY_COMPARE(error, QString());
        QCOMPARE(server.requests.last().path, QByteArray("/v1/chat/completions"));
        QCOMPARE(QJsonDocument::fromJson(server.requests.last().body).object().value("model").toString(), QStringLiteral("o4-mini"));
        ai.setProvider("claude");
        QVERIFY(ai.hasKey());
        // Its models are asked for again: wait, so that request doesn't land after Gemini's.
        QTRY_VERIFY(!ai.models().isEmpty());

        ai.setProvider("gemini");
        ai.setKey("good-key-3");
        QTRY_VERIFY(ai.connected());
        QCOMPARE(ai.models(), QStringList{"gemini-3-pro"});
        QVERIFY(server.requests.last().head.contains("x-goog-api-key: good-key-3"));
        error = "pending";
        ai.ask("Pick one.", QJsonObject{{"t", 1}}, {}, [&](const QJsonObject &a, const QString &e) { got = a; error = e; });
        QTRY_COMPARE(error, QString());
        QCOMPARE(server.requests.last().path, QByteArray("/v1beta/models/gemini-3-pro:generateContent"));
        QVERIFY(got.contains("titles"));

        // Ollama: no key, its address; the answer in ``` fences still reads.
        ai.setProvider("ollama");
        QTRY_VERIFY(ai.connected());
        QCOMPARE(ai.model(), QStringLiteral("llama4"));
        error = "pending";
        ai.ask("Pick one.", QJsonObject{{"t", 1}}, {}, [&](const QJsonObject &a, const QString &e) { got = a; error = e; });
        QTRY_COMPARE(error, QString());
        QCOMPARE(server.requests.last().path, QByteArray("/api/chat"));
        QVERIFY(got.contains("titles"));

        // An answer that isn't JSON is an error, not a crash.
        server.answer = "Sorry, I can't.";
        error = "pending";
        ai.ask("Pick one.", QJsonObject{{"t", 1}}, {}, [&](const QJsonObject &a, const QString &e) { got = a; error = e; });
        QTRY_VERIFY(error != QLatin1String("pending"));
        QVERIFY(!error.isEmpty());

        // Subtitle lines translated: the same number back, in order, or it says so.
        QSignalSpy translated(&ai, &AiService::linesTranslated), notTranslated(&ai, &AiService::translateFailed);
        const QByteArray answerBefore = server.answer;
        server.answer = "{\"lines\":[\"Hola\",\"Adios\"]}";
        ai.translateLines({"Hello there", "Goodbye"}, "es", 7);
        QTRY_COMPARE(translated.count(), 1);
        QCOMPARE(translated[0][0].toInt(), 7);
        QCOMPARE(translated[0][1].toStringList(), QStringList({"Hola", "Adios"}));
        QVERIFY(server.requests.last().body.contains("Spanish"));
        ai.translateLines({"One", "Two", "Three"}, "es", 8);
        QTRY_COMPARE(notTranslated.count(), 1);
        QCOMPARE(notTranslated[0][0].toInt(), 8);

        // Search in your own words: only the words and the time go; the answer becomes a search.
        server.answer = R"({"words":["football","soccer","x"],"kinds":["live","bogus"],"from":"2026-12-04T18:00","to":"2026-12-04T23:59",)"
                        R"("minMinutes":0,"maxMinutes":5000,"summary":"Football tonight"})";
        QSignalSpy understood(&ai, &AiService::searchUnderstood), notUnderstood(&ai, &AiService::searchFailed);
        ai.understandSearch("football tonight", 9);
        QTRY_COMPARE(understood.count(), 1);
        QCOMPARE(understood[0][0].toInt(), 9);
        const QVariantMap f = understood[0][1].toMap();
        QCOMPARE(f.value("words").toStringList(), QStringList({"football", "soccer"}));
        QCOMPARE(f.value("kinds").toStringList(), QStringList({"live"}));
        QCOMPARE(f.value("from").toDouble(), double(QDateTime(QDate(2026, 12, 4), QTime(18, 0)).toMSecsSinceEpoch()));
        QCOMPARE(f.value("maxMinutes").toInt(), 1440);
        QCOMPARE(f.value("summary").toString(), QString("Football tonight"));
        QVERIFY(server.requests.last().body.contains("football tonight"));
        server.answer = R"({"words":[],"kinds":[],"from":"","to":"","minMinutes":0,"maxMinutes":0,"summary":""})";
        ai.understandSearch("hmm", 10);
        QTRY_COMPARE(notUnderstood.count(), 1);
        QCOMPARE(notUnderstood[0][0].toInt(), 10);
        QCOMPARE(AiService::searchFilter(QJsonObject{}).value("kinds").toStringList(), QStringList({"live", "movie", "series"}));
        server.answer = answerBefore;

        // Off: nothing is asked.
        ai.setProvider("");
        const qsizetype before = server.requests.size();
        error = "pending";
        ai.ask("Pick one.", QJsonObject{{"t", 1}}, {}, [&](const QJsonObject &, const QString &e) { error = e; });
        QVERIFY(!error.isEmpty() && error != QLatin1String("pending"));
        QCOMPARE(server.requests.size(), before);

        for (const char *p : {"claude", "openai", "gemini"}) { ai.setProvider(p); ai.removeKey(); }
        QSettings().remove("ai");
    }

    // Closing Relay: its pieces are children of the application and go in the
    // order they were made, so the movie service is already deleted when the
    // For you rows are. The For you rows used to write into it then (a crash on
    // the TV, where freed memory is overwritten). Here the freed memory is
    // overwritten the same way.
    void for_you_closing()
    {
        struct Poisoned : VodService {
            using VodService::VodService;
            static void operator delete(void *p, std::size_t n) { std::memset(p, 0xa5, n); ::operator delete(p); }
        };
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        UserLibrary lib(dir.filePath("library.json"));
        WatchHistory history(dir.path());
        AiService ai;
        auto *app = new QObject;
        auto *vod = new Poisoned(&lib, dir.filePath("vod"), app);
        new ForYou(dir.path(), vod, &history, nullptr, &ai, app);
        new TopLists(dir.path(), vod, vod->tmdb(), app);
        delete app;   // must not crash
    }

    // For you: similar titles and threads from TMDB, only what the catalogue
    // has and nothing already rated; rows, reasons, Off your usual path and
    // We think you'll love this!; then the AI's rows, checked against the
    // shortlist.
    void for_you_rows()
    {
        QSettings().remove("ai");
        QTemporaryDir dir;
        // TMDB: two liked films that share "time loop", their similar titles,
        // and what else has a time loop.
        auto movie = [](int id, const char *title, const char *date, int genre, const char *lang = "en") {
            return QJsonObject{{"id", id}, {"title", title}, {"original_title", title}, {"release_date", date},
                               {"genre_ids", QJsonArray{genre}}, {"original_language", lang}, {"vote_average", 7.0},
                               {"overview", "A story."}};
        };
        const QJsonArray recs1{movie(3, "Quiet Bay", "2021-05-01", 18), movie(4, "Deep Water", "2018-01-01", 18),
                               movie(9, "Ghost Title", "2015-01-01", 18)};
        const QJsonArray recs2{movie(3, "Quiet Bay", "2021-05-01", 18), movie(5, "Long Road", "2017-01-01", 53)};
        const QJsonArray loop{movie(3, "Quiet Bay", "2021-05-01", 18), movie(6, "Ember Hall", "2016-01-01", 18),
                              movie(7, "Seoul Nights", "1985-01-01", 10749, "ko"), movie(8, "Hanok Story", "1988-01-01", 10749, "ko"),
                              movie(10, "Paris Rain", "1962-01-01", 10749, "fr")};
        auto details = [](int id, const char *title, const char *date, int genre, const QJsonArray &recs) {
            return QJsonObject{{"id", id}, {"title", title}, {"release_date", date}, {"original_language", "en"},
                               {"genres", QJsonArray{QJsonObject{{"id", genre}}}},
                               {"keywords", QJsonObject{{"keywords", QJsonArray{QJsonObject{{"id", 50}, {"name", "time loop"}}}}}},
                               {"recommendations", QJsonObject{{"results", recs}}}};
        };
        QHash<QByteArray, QJsonObject> answers{
            {"/search/movie?query=Harbor", QJsonObject{{"results", QJsonArray{QJsonObject{{"id", 1}, {"title", "Harbor Lights"}, {"release_date", "2020-01-01"}}}}}},
            {"/search/movie?query=Night", QJsonObject{{"results", QJsonArray{QJsonObject{{"id", 2}, {"title", "Night Shift"}, {"release_date", "2019-01-01"}}}}}},
            {"/movie/1?", details(1, "Harbor Lights", "2020-01-01", 18, recs1)},
            {"/movie/2?", details(2, "Night Shift", "2019-01-01", 53, recs2)},
            {"/discover/movie?", QJsonObject{{"results", loop}}},
            {"/discover/tv?", QJsonObject{{"results", QJsonArray{}}}}};
        QTcpServer tmdb;
        tmdb.listen(QHostAddress::LocalHost);
        connect(&tmdb, &QTcpServer::newConnection, &tmdb, [&] {
            QTcpSocket *sock = tmdb.nextPendingConnection();
            connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
            connect(sock, &QTcpSocket::readyRead, sock, [&, sock] {
                const QByteArray head = sock->readAll();
                const QByteArray path = head.split(' ').value(1);
                QJsonObject reply{{"results", QJsonArray{}}};
                for (auto it = answers.cbegin(); it != answers.cend(); ++it)
                    if (path.startsWith(it.key())) reply = it.value();
                const QByteArray body = QJsonDocument(reply).toJson(QJsonDocument::Compact);
                sock->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
                            + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                sock->disconnectFromHost();
            });
        });
        qputenv("RELAY_TMDB_URL", QStringLiteral("http://127.0.0.1:%1").arg(tmdb.serverPort()).toUtf8());

        UserLibrary lib(dir.filePath("library.json"));
        VodService vod(&lib, dir.filePath("vod"));
        PlaylistResult r;
        for (const char *name : {"Harbor Lights (2020)", "Night Shift (2019)", "Quiet Bay (2021)", "Deep Water (2018)",
                                 "Long Road (2017)", "Ember Hall (2016)", "Seoul Nights (1985)", "Hanok Story (1988)",
                                 "Paris Rain (1962)", "Unrelated (2010)"}) {
            Channel c;
            c.name = QString::fromLatin1(name); c.group = QStringLiteral("Movies");
            c.url = QStringLiteral("http://one/") + QString::number(qHash(c.name)) + QStringLiteral(".mp4");
            r.vodMovies << c;
        }
        vod.setSource(r);
        vod.ensureLoaded();
        QTRY_COMPARE(vod.movieCount(), 10);
        vod.setTmdbKey(QStringLiteral("k"));
        auto idOf = [&](const QString &title) {
            for (const VodItem &it : vod.catalogue(0)) if (it.title.startsWith(title)) return it.id;
            return QString();
        };

        WatchHistory history(dir.path());
        history.setThumb({{"kind", "movie"}, {"title", "Harbor Lights"}, {"year", "2020"}}, 2);
        history.setThumb({{"kind", "movie"}, {"title", "Night Shift"}, {"year", "2019"}}, 1);
        AiService ai;
        ForYou fy(dir.path(), &vod, &history, nullptr, &ai);
        fy.refresh();
        QTRY_VERIFY(!fy.busy());
        QVERIFY(!fy.byAi());

        const QVector<ForYou::Row> rows = fy.allRows();
        QVERIFY(!rows.isEmpty());
        const ForYou::Row top = rows.first();
        QCOMPARE(top.label, QStringLiteral("Top picks for you"));
        QCOMPARE(top.picks.first().first, idOf("Quiet Bay"));   // both liked films lead to it
        QCOMPARE(top.picks.first().second, QStringLiteral("Because you loved Harbor Lights and Night Shift"));
        QSet<QString> picked;
        for (const ForYou::Row &row : rows) for (const auto &p : row.picks) picked << p.first;
        QVERIFY(!picked.contains(idOf("Harbor Lights")));        // already rated
        QVERIFY(!picked.contains(idOf("Night Shift")));
        QVERIFY(!picked.contains(idOf("Unrelated")));
        auto rowNamed = [&](const QString &label) {
            for (const ForYou::Row &row : rows) if (row.label == label) return row;
            return ForYou::Row();
        };
        QCOMPARE(rowNamed("Time loop").picks.size(), 5);
        const ForYou::Row off = rowNamed("Off your usual path");
        QVERIFY(off.picks.size() >= 3);
        QVERIFY(std::any_of(off.picks.begin(), off.picks.end(), [&](const auto &p) { return p.first == idOf("Seoul Nights"); }));
        QVERIFY(std::none_of(off.picks.begin(), off.picks.end(), [&](const auto &p) { return p.first == idOf("Quiet Bay"); }));
        QVERIFY(fy.lovesIt("movie", idOf("Quiet Bay")));
        QVERIFY(!fy.lovesIt("movie", idOf("Ember Hall")));
        QCOMPARE(fy.reasonFor("movie", idOf("Quiet Bay")), QStringLiteral("Because you loved Harbor Lights and Night Shift"));

        // On the Movies home, after Continue watching, with the reasons.
        const QVariantList shelves = vod.shelves(24);
        const QVariantMap first = shelves.first().toMap();
        QCOMPARE(first.value("label").toString(), QStringLiteral("Top picks for you"));
        QVERIFY(first.value("forYou").toBool());
        QCOMPARE(first.value("items").toList().first().toMap().value("subtitle").toString(),
                 QStringLiteral("Because you loved Harbor Lights and Night Shift"));

        // Kept: the same rows after a restart, without asking again.
        {
            ForYou again(dir.path(), &vod, &history, nullptr, &ai);
            QCOMPARE(again.allRows().size(), rows.size());
            again.refresh();
            QVERIFY(!again.busy());
        }

        // With AI: its rows, with anything not on the shortlist dropped.
        AiServer server;
        server.answer = R"({"rows":[{"name":"Quiet dread by the sea","kind":"movie","items":[{"i":0,"reason":"Same calm as Harbor Lights"},{"i":1,"reason":"r1"},{"i":2,"reason":"r2"},{"i":999,"reason":"made up"}]}],"offPath":[],"love":[0,999]})";
        ai.setBaseUrl(server.base());
        ai.setProvider("ollama");
        QTRY_VERIFY(ai.connected());
        fy.refresh();   // AI now connected: made again
        QTRY_VERIFY(fy.byAi());
        QTRY_VERIFY(!fy.busy());
        const QVector<ForYou::Row> aiRows = fy.allRows();
        QCOMPARE(aiRows.first().label, QStringLiteral("Quiet dread by the sea"));
        QCOMPARE(aiRows.first().picks.size(), 3);
        QCOMPARE(aiRows.first().picks.first().first, idOf("Quiet Bay"));
        QCOMPARE(fy.reasonFor("movie", idOf("Quiet Bay")), QStringLiteral("Same calm as Harbor Lights"));
        QVERIFY(fy.lovesIt("movie", idOf("Quiet Bay")));
        // What went to the AI: titles and ratings, no addresses.
        const QByteArray sent = server.requests.last().body;
        QVERIFY(sent.contains("Harbor Lights"));
        QVERIFY(!sent.contains("http://one/"));
        QVERIFY(!sent.contains("127.0.0.1"));

        ai.setProvider("");
        QSettings().remove("ai");
        qunsetenv("RELAY_TMDB_URL");
    }

    // TMDB's saved answers: one a line, old ones and the oldest beyond the limit left out,
    // 0.8's one large file removed.
    void tmdb_cache()
    {
        QTemporaryDir dir;
        QString language = QLocale().name().replace(QLatin1Char('_'), QLatin1Char('-'));
        if (language == QLatin1String("C")) language = QStringLiteral("en-US");
        const QString base = dir.filePath(QStringLiteral("tmdb-") + language);
        QFile old(base + QStringLiteral(".json"));
        QVERIFY(old.open(QIODevice::WriteOnly));
        old.write("{}");
        old.close();
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        auto line = [](const QString &path, qint64 at) {
            return "get|" + path.toUtf8() + "?\t{\"body\":{\"n\":1},\"t\":" + QByteArray::number(at) + "}\n";
        };
        QFile saved(base + QStringLiteral(".cache"));
        QVERIFY(saved.open(QIODevice::WriteOnly));
        saved.write(line("/expired", now - 31 * 86400));
        saved.write(line("/oldest", now - 20 * 86400));
        for (int i = 0; i < 3000; ++i) saved.write(line(QStringLiteral("/%1").arg(i), now - 100));
        saved.close();

        qputenv("RELAY_TMDB_URL", "http://127.0.0.1:1");
        {
            TmdbClient tmdb(dir.path());
            tmdb.setKey(QStringLiteral("k"));
            QVERIFY(!QFile::exists(base + QStringLiteral(".json")));
            auto ask = [&](const QString &path) {
                int n = -1;
                tmdb.fetch(path, {}, this, [&](const QJsonObject &o) { n = o.value(QStringLiteral("n")).toInt(); });
                [&] { QTRY_VERIFY(n >= 0); }();
                return n;
            };
            QCOMPARE(ask("/2999"), 1);
            QCOMPARE(ask("/expired"), 0);
            QCOMPARE(ask("/oldest"), 0);
        }
        // What is saved is read back by the next start.
        QTcpServer server;
        server.listen(QHostAddress::LocalHost);
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            QTcpSocket *sock = server.nextPendingConnection();
            connect(sock, &QTcpSocket::readyRead, sock, [sock] {
                sock->readAll();
                sock->write("HTTP/1.1 200 OK\r\nContent-Length: 7\r\nConnection: close\r\n\r\n{\"n\":2}");
                sock->disconnectFromHost();
            });
        });
        for (const QByteArray &url : {"http://127.0.0.1:" + QByteArray::number(server.serverPort()),
                                      QByteArray("http://127.0.0.1:1")}) {   // then only from the file
            qputenv("RELAY_TMDB_URL", url);
            TmdbClient tmdb(dir.path());
            tmdb.setKey(QStringLiteral("k"));
            int n = -1;
            tmdb.fetch(QStringLiteral("/new"), {}, this, [&](const QJsonObject &o) { n = o.value(QStringLiteral("n")).toInt(); });
            QTRY_COMPARE(n, 2);
        }
        qunsetenv("RELAY_TMDB_URL");
    }

    // Your own media: signing in to Plex (a code at plex.tv/link), Jellyfin
    // (Quick Connect) and Emby (name and password); their libraries in Movies
    // and Series beside the provider's; the server's watched marks and resume
    // points here; what's watched here back on the server.
    void own_media()
    {
        QSettings().remove("media");
        MediaServer plex("plex"), jellyfin("jellyfin"), emby("emby");
        qputenv("RELAY_PLEX_TV_URL", plex.base().toUtf8());
        plex.resources = QString::fromUtf8(js("[{'name':'Home','provides':'server','accessToken':'srv-tok','connections':[ {'uri':'http://127.0.0.1:1','local':false,'relay':true},{'uri':'%1','local':true,'relay':false}]}]")).arg(plex.base()).toUtf8();

        QTemporaryDir dir;
        UserLibrary lib(dir.filePath("library.json"));
        VodService vod(&lib, dir.filePath("vod"));
        PlaylistResult r;
        for (const char *name : {"Harbor Lights (2020)", "Other Film (2001)"}) {
            Channel c;
            c.name = QString::fromLatin1(name); c.group = QStringLiteral("Movies");
            c.url = QStringLiteral("http://provider.example/") + QString::number(qHash(c.name)) + QStringLiteral(".mp4");
            r.vodMovies << c;
        }
        vod.setSource(r);
        vod.ensureLoaded();
        QTRY_COMPARE(vod.movieCount(), 2);
        auto idOf = [&](const QString &title) {
            for (const VodItem &it : vod.catalogue(0)) if (it.title.startsWith(title)) return it.id;
            return QString();
        };

        OwnMedia media(&vod);
        QVERIFY(media.accounts().isEmpty());

        // Plex: the code, then the server that answers.
        media.signInPlex();
        QTRY_COMPARE(media.code(), QStringLiteral("ABCD"));
        QCOMPARE(media.codeWhere(), QStringLiteral("plex.tv/link"));
        QVERIFY(plex.head("/api/v2/pins?strong=false").contains("x-plex-client-identifier:"));
        QTRY_VERIFY_WITH_TIMEOUT(media.accounts().size() == 1, 15000);
        QVERIFY(media.code().isEmpty());
        QCOMPARE(media.accounts().first().toMap().value("name").toString(), QStringLiteral("Home"));
        QVERIFY(plex.head("/identity").contains("x-plex-token: srv-tok"));
        // Its movies join the provider's: Harbor Lights is one title with two sources.
        QTRY_COMPARE(vod.movieCount(), 3);
        QTRY_COMPARE(vod.seriesCount(), 1);
        QCOMPARE(vod.sources("movie", idOf("Harbor Lights")).size(), 2);
        QTRY_COMPARE(media.accounts().first().toMap().value("movies").toInt(), 2);
        // The server's marks: Quiet Bay watched, Harbor Lights stopped at 20 minutes.
        QTRY_VERIFY(lib.vodProgress("movie:" + idOf("Quiet Bay")).value("watched").toBool());
        // Not watched on the server any more: not watched here either; then watched again.
        plex.quietBayWatched = false;
        media.refresh();
        QTRY_VERIFY(!lib.vodProgress("movie:" + idOf("Quiet Bay")).value("watched").toBool());
        plex.quietBayWatched = true;
        media.refresh();
        QTRY_VERIFY(lib.vodProgress("movie:" + idOf("Quiet Bay")).value("watched").toBool());
        QCOMPARE(lib.vodProgress("movie:" + idOf("Harbor Lights")).value("pos").toDouble(), 1200.0);
        QVERIFY(!lib.vodProgress("movie:" + idOf("Harbor Lights")).value("watched").toBool());
        const QVariantMap pilot = lib.vodProgress("episode:@media-" + media.accounts().first().toMap().value("id").toString()
                                                  + ":u:" + plex.base() + "/library/parts/201/file.mkv?X-Plex-Token=srv-tok");
        QVERIFY(pilot.value("watched").toBool());
        QCOMPARE(pilot.value("seriesTitle").toString(), QStringLiteral("Night Shift"));

        // Played here from the server: where it got to, then watched.
        const QVariantMap harbor{{"kind", "movie"}, {"url", plex.base() + "/library/parts/101/file.mkv?X-Plex-Token=srv-tok"}};
        media.played(harbor, 600, 6000, false);
        QTRY_VERIFY(plex.asked("/:/timeline?"));
        QVERIFY(plex.pathOf("/:/timeline?").contains("ratingKey=101"));
        QVERIFY(plex.pathOf("/:/timeline?").contains("time=600000"));
        media.played(harbor, 5990, 6000, true);
        QTRY_VERIFY(plex.asked("/:/scrobble?"));
        QVERIFY(plex.pathOf("/:/scrobble?").contains("key=101"));
        // Not the server's: nothing sent.
        const int before = int(plex.requests.size());
        media.played({{"url", "http://provider.example/x.mp4"}}, 600, 6000, true);
        QTest::qWait(200);
        QCOMPARE(int(plex.requests.size()), before);

        // Jellyfin: Quick Connect.
        media.addServer("jellyfin", jellyfin.base());
        QTRY_COMPARE(media.code(), QStringLiteral("123456"));
        QTRY_VERIFY_WITH_TIMEOUT(media.accounts().size() == 2, 15000);
        QTRY_VERIFY(jellyfin.head("/Items?userId=u1&").contains("authorization: mediabrowser client=\"relay\""));
        QVERIFY(jellyfin.head("/Items?userId=u1&").contains("token=\"jf-tok\""));
        QTRY_COMPARE(vod.movieCount(), 4);
        QTRY_COMPARE(lib.vodProgress("movie:" + idOf("Long Road")).value("pos").toDouble(), 600.0);
        const QVariantMap road{{"kind", "movie"}, {"url", jellyfin.base() + "/Videos/m1/stream?static=true&api_key=jf-tok"}};
        media.played(road, 900, 5400, false);
        // The resume point itself, not a "stopped" report (Jellyfin logs each one).
        QTRY_VERIFY(jellyfin.asked("/UserItems/m1/UserData?userId=u1"));
        const QJsonObject stopped = QJsonDocument::fromJson(jellyfin.bodyOf("/UserItems/m1/UserData?userId=u1")).object();
        QCOMPARE(stopped.value("PlaybackPositionTicks").toInteger(), 9000000000LL);
        QVERIFY(!stopped.value("Played").toBool(true));
        QVERIFY(!jellyfin.asked("/Sessions/Playing"));
        media.markedByHand(road, true);
        QTRY_VERIFY(jellyfin.asked("/UserPlayedItems/m1?userId=u1"));

        // The servers' own trailers, on the movie's page.
        vod.setTrailerFinder([&media](const QStringList &urls, std::function<void(const QString &)> done) { media.findTrailer(urls, done); });
        QHash<QString, QString> trailers;
        const auto seen = QObject::connect(&vod, &VodService::detailsReady, [&](const QVariantMap &d) {
            trailers.insert(d.value("id").toString(), d.value("trailer").toString());
        });
        vod.requestDetails("movie", idOf("Harbor Lights"));
        vod.requestDetails("movie", idOf("Long Road"));
        QTRY_COMPARE(trailers.value(idOf("Harbor Lights")), plex.base() + "/library/parts/901/trailer.mp4?X-Plex-Token=srv-tok");
        QTRY_COMPARE(trailers.value(idOf("Long Road")), jellyfin.base() + "/Videos/t1/stream?static=true&api_key=jf-tok");
        QObject::disconnect(seen);

        // Emby: a name and password; a wrong one isn't taken, the password isn't kept.
        media.addServer("emby", emby.base());
        QTRY_VERIFY(media.needsPassword());
        media.signInWithPassword("me", "wrong");
        QTRY_VERIFY(media.statusBad());
        QCOMPARE(media.accounts().size(), 2);
        media.signInWithPassword("me", "right-pass");
        QTRY_COMPARE(media.accounts().size(), 3);
        QVERIFY(emby.head("/Users/AuthenticateByName").contains("x-emby-authorization: mediabrowser client=\"relay\""));
        QTRY_VERIFY(emby.head("/Users/u2/Items?").contains("x-emby-token: em-tok"));
        // Played here: Emby gets the resume point itself (it ignores a "stopped"
        // report with no "started" one before it).
        QTRY_VERIFY(!idOf("Far Shore").isEmpty());
        media.played({{"kind", "movie"}, {"url", emby.base() + "/Videos/e1/stream?static=true&api_key=em-tok"}}, 900, 6000, false);
        QTRY_VERIFY(emby.asked("/Users/u2/Items/e1/UserData"));
        const QJsonObject resume = QJsonDocument::fromJson(emby.bodyOf("/Users/u2/Items/e1/UserData")).object();
        QCOMPARE(resume.value("PlaybackPositionTicks").toInteger(), 9000000000LL);
        QVERIFY(!emby.asked("/Sessions/Playing"));
        {
            QSettings s;
            for (const QString &k : s.allKeys()) {
                const QString v = s.value(k).toString();
                QVERIFY2(!v.contains("right-pass"), qPrintable(k));
                if (SecretStore::available()) QVERIFY2(!v.contains("srv-tok") && !v.contains("jf-tok") && !v.contains("em-tok"), qPrintable(k));
            }
        }
        // Their addresses and tokens never go to the AI.
        QVERIFY(media.privateWords().contains("jf-tok"));
        QVERIFY(media.privateWords().contains(QUrl(jellyfin.base()).host()));

        // A WebDAV folder: it asks for a name and password; movies and episodes from the names.
        MediaServer dav("webdav");
        media.addServer("webdav", dav.base() + "/dav");
        QTRY_VERIFY(media.needsPassword());
        QCOMPARE(media.accounts().size(), 3);
        media.signInWithPassword("me", "wrong");
        QTRY_VERIFY(media.statusBad());
        media.signInWithPassword("me", "pw");
        QTRY_COMPARE(media.accounts().size(), 4);
        QTRY_COMPARE(media.accounts().last().toMap().value("movies").toInt(), 2);
        QCOMPARE(media.accounts().last().toMap().value("episodes").toInt(), 2);
        QVERIFY(!dav.asked("/dav/.hidden/"));
        QTRY_COMPARE(vod.sources("movie", idOf("Harbor Lights")).size(), 3);
        QTRY_VERIFY(!idOf("Quiet Bay").isEmpty());
        // Played from the folder: nothing sent to it.
        const int davAsked = int(dav.requests.size());
        media.played({{"url", dav.base() + "/dav/Movies/Harbor.Lights.2020.1080p.WEB-DL.mkv"}}, 600, 6000, true);
        QTest::qWait(100);
        QCOMPARE(int(dav.requests.size()), davAsked);

        // DLNA: the server found, its videos (not its music).
        MediaServer dlna("dlna");
        qputenv("RELAY_DLNA_DESCRIPTION", (dlna.base() + "/desc.xml").toUtf8());
        media.findDlna();
        QTRY_COMPARE(media.accounts().size(), 5);
        QCOMPARE(media.accounts().last().toMap().value("name").toString(), QStringLiteral("Shelf"));
        QTRY_COMPARE(media.accounts().last().toMap().value("episodes").toInt(), 1);
        QCOMPARE(media.accounts().last().toMap().value("movies").toInt(), 1);
        QVERIFY(dlna.head("/cd").contains("soapaction: \"urn:schemas-upnp-org:service:contentdirectory:1#browse\""));
        QVERIFY(!dlna.bodyOf("/cd").isEmpty());
        for (const auto &r : dlna.requests) QVERIFY(!r.body.contains("<ObjectID>m</ObjectID>"));
        QTRY_COMPARE(vod.sources("movie", idOf("Long Road")).size(), 2);
        // Found again: the same server, not a second one.
        media.findDlna();
        QTest::qWait(300);
        QCOMPARE(media.accounts().size(), 5);
        qunsetenv("RELAY_DLNA_DESCRIPTION");

        // Kept: signed in again after a restart.
        {
            OwnMedia again(&vod);
            QCOMPARE(again.accounts().size(), 5);
        }
        // Removed: their titles go, the provider's stay.
        for (const QVariant &a : media.accounts()) media.remove(a.toMap().value("id").toString());
        QVERIFY(media.accounts().isEmpty());
        QTRY_COMPARE(vod.movieCount(), 2);
        QSettings().remove("media");
        qunsetenv("RELAY_PLEX_TV_URL");
    }

    // Protected channels: the playlist's Kodi lines, as a marker the player takes off.
    void protected_channels()
    {
        const QString kid = "9eb4050de44b4802932e27d75083e266", key = "166634c675823c235a4a9446fad52e4d";
        const QByteArray m3u =
            "#EXTM3U\n"
            "#EXTINF:-1 group-title=\"News\",Hex\n"
            "#KODIPROP:inputstream.adaptive.license_type=clearkey\n"
            "#KODIPROP:inputstream.adaptive.license_key=9EB4050DE44B4802932E27D75083E266:166634c675823c235a4a9446fad52e4d\n"
            "http://cdn.example/a/manifest.mpd\n"
            "#KODIPROP:inputstream.adaptive.license_type=org.w3.clearkey\n"
            "#KODIPROP:inputstream.adaptive.license_key={\"keys\":[{\"kty\":\"oct\",\"k\":\"FmY0xnWCPCNaSpRG-tUuTQ\",\"kid\":\"nrQFDeRLSAKTLifXUIPiZg\"}],\"type\":\"temporary\"}\n"
            "#EXTINF:-1,Json before EXTINF\n"
            "http://cdn.example/b/manifest.mpd\n"
            "#EXTINF:-1,Legacy\n"
            "#KODIPROP:inputstream.adaptive.drm_legacy=org.w3.clearkey|9eb4050d-e44b-4802-932e-27d75083e266:166634c675823c235a4a9446fad52e4d\n"
            "http://cdn.example/c/manifest.mpd\n"
            "#EXTINF:-1,Widevine\n"
            "#KODIPROP:inputstream.adaptive.license_type=com.widevine.alpha\n"
            "#KODIPROP:inputstream.adaptive.license_key=https://license.example/wv\n"
            "http://cdn.example/d/manifest.mpd\n"
            "#EXTINF:-1,Plain\n"
            "http://cdn.example/e/stream.m3u8\n";
        const PlaylistResult r = M3uParser::parse(m3u);
        QCOMPARE(r.channels.size(), 5);
        for (int i = 0; i < 3; ++i) {
            const ProtectedStream::Parts p = ProtectedStream::split(r.channels[i].url);
            QCOMPARE(p.clearKeys, kid + "=" + key);
            QVERIFY(p.url.endsWith("/manifest.mpd"));
            QVERIFY(p.drm.isEmpty());
        }
        QCOMPARE(ProtectedStream::split(r.channels[3].url).drm, QStringLiteral("widevine"));
        QCOMPARE(r.channels[3].url.startsWith("http://cdn.example/d/manifest.mpd#"), true);
        QCOMPARE(r.channels[4].url, QStringLiteral("http://cdn.example/e/stream.m3u8"));
        QCOMPARE(ProtectedStream::split(r.channels[4].url).url, r.channels[4].url);
        // A licence server for ClearKey: not fetched, so not playable here.
        QCOMPARE(ProtectedStream::split(ProtectedStream::mark("http://x/m.mpd", {{"inputstream.adaptive.license_type", "clearkey"},
                                                                                 {"inputstream.adaptive.license_key", "https://keys.example/"}})).drm,
                 QStringLiteral("clearkey"));
        // Several keys; Kodi 21's drm JSON.
        QCOMPARE(ProtectedStream::keysFrom(kid + ":" + key + "," + key + ":" + kid), kid + "=" + key + ":" + key + "=" + kid);
        QCOMPARE(ProtectedStream::keysFrom(QString(R"({"org.w3.clearkey":{"license":{"keyids":{"%1":"%2"}}}})").arg(kid, key)), kid + "=" + key);
        QVERIFY(ProtectedStream::keysFrom("not-a-key:also-not").isEmpty());
    }

    // WebDAV and DLNA files: movies and episodes told apart by their names and folders.
    // TV standby through the TV's remote-control service (a stand-in for it here).
    void tv_power()
    {
        QByteArray f = TvPower::frame("hello");
        QByteArray got;
        QCOMPARE(TvPower::takeFrame(f, got), 1);
        QCOMPARE(got, QByteArray("hello"));
        QVERIFY(f.isEmpty());
        QByteArray half = TvPower::frame(QByteArray(300, 'x')).left(100);
        QCOMPARE(TvPower::takeFrame(half, got), -1);   // not all here yet

        QTcpServer tv;
        QVERIFY(tv.listen(QHostAddress::LocalHost));
        QStringList seen;
        bool refuse = false;
        QObject::connect(&tv, &QTcpServer::newConnection, &tv, [&] {
            QTcpSocket *s = tv.nextPendingConnection();
            auto buf = std::make_shared<QByteArray>();
            auto up = std::make_shared<bool>(false);
            QObject::connect(s, &QTcpSocket::readyRead, s, [&, s, buf, up] {
                *buf += s->readAll();
                if (!*up) {
                    const int end = buf->indexOf("\r\n\r\n");
                    if (end < 0) return;
                    buf->remove(0, end + 4);
                    *up = true;
                    s->write("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n\r\n");
                }
                auto say = [s](const QByteArray &json) {
                    QByteArray out(1, char(0x81));
                    out.append(char(json.size()));   // short test messages
                    s->write(out + json);
                };
                QByteArray payload;
                while (TvPower::takeFrame(*buf, payload) == 1) {
                    const QJsonObject m = QJsonDocument::fromJson(payload).object();
                    const QJsonObject p = m.value("payload").toObject();
                    if (m.value("type").toString() == "register") {
                        seen << (p.contains("client-key") ? "register-with-key" : "register");
                        QVERIFY(p.value("manifest").toObject().value("permissions").toArray().contains("CONTROL_POWER"));
                        if (refuse) { say(R"({"type":"error","id":"register","error":"403 cancelled"})"); continue; }
                        if (!p.contains("client-key")) say(R"({"type":"response","id":"register","payload":{"pairingType":"PROMPT"}})");
                        say(R"({"type":"registered","id":"register","payload":{"client-key":"K1"}})");
                    } else if (m.value("uri").toString() == "ssap://system/turnOff") {
                        seen << "turnOff";
                        say(R"({"type":"response","id":"off","payload":{"returnValue":true}})");
                    }
                }
            });
        });
        // Kept in a private file, as on the TV (CI's Linux has no keyring).
        QTemporaryDir keys;
        SecretStore::useFile(keys.filePath(QStringLiteral("private/logins.json")));
        struct Back { ~Back() { SecretStore::useFile(QString()); } } back;
        TvPower power;
        power.setAddress("127.0.0.1", tv.serverPort());
        QVERIFY(!power.paired());
        QSignalSpy off(&power, &TvPower::turnedOff), paired(&power, &TvPower::pairingDone);
        power.turnOff();                         // not paired: nothing asked
        QCOMPARE(off.count(), 1);
        QCOMPARE(off[0][0].toBool(), false);
        power.pair();
        QTRY_COMPARE(paired.count(), 1);
        QVERIFY(paired[0][0].toBool());
        QVERIFY(power.paired());
        power.turnOff();
        QTRY_COMPARE(off.count(), 2);
        QVERIFY(off[1][0].toBool());
        QCOMPARE(seen, QStringList({"register", "register-with-key", "turnOff"}));
        // The TV forgot Relay: no standby, and it asks again next time.
        refuse = true;
        power.turnOff();
        QTRY_COMPARE(off.count(), 3);
        QVERIFY(!off[2][0].toBool());
        QVERIFY(!power.paired());
    }

    // A title saved under two playlists' copies is one row of Continue watching.
    void continue_once_per_title()
    {
        QTemporaryDir dir;
        UserLibrary lib(dir.filePath("library.json"));
        VodService vod(&lib, dir.filePath("vod"));
        auto movie = [&](const QString &id, const QString &title, const QString &year, qint64 t, bool watched = false) {
            lib.setVodProgress("movie:" + id, {{"kind", "movie"}, {"id", id}, {"title", title}, {"year", year},
                                               {"pos", 100}, {"dur", 1000}, {"t", t}, {"watched", watched}});
        };
        auto episode = [&](const QString &series, const QString &title, int number, qint64 t) {
            const QString id = QStringLiteral("~%1:1:%2").arg(series).arg(number);
            lib.setVodProgress("episode:" + id, {{"kind", "episode"}, {"id", id}, {"seriesId", series}, {"seriesTitle", title},
                                                 {"season", 1}, {"episode", number}, {"pos", 100}, {"dur", 1000}, {"t", t}});
        };
        auto count = [&] {
            for (const QVariant &c : vod.categories())
                if (c.toMap().value("id") == QLatin1String("continue")) return c.toMap().value("count").toInt();
            return 0;
        };
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        movie("1", "Heat", "1995", now - 5000);
        movie("@p2:9", "EN - Heat", "1995", now - 4000);
        movie("@p3:9", "FR - Heat - 1995 [4K]", "", now - 6000);
        movie("@p4:9", "EN - Heat [MULTI-SUB] - 1995", "", now - 6500);
        movie("2", "Dune", "1984", now - 3000);
        movie("3", "Dune", "2021", now - 2000);              // another film of the name
        movie("4", "Alien", "1979", now - 9000);
        movie("@p2:4", "Alien", "1979", now - 8000, true);   // finished since, on the other copy
        episode("7", "Martin", 1, now - 7000);
        episode("@p3:7", "EN - Martin", 2, now - 6000);
        episode("@p4:7", "IT - Martin (1992) [MULTI-SUB]", 1, now - 6200);
        vod.refresh();
        vod.setSection(0);
        vod.setCategory(QStringLiteral("continue"));
        QCOMPARE(vod.items()->count(), 3);                   // Dune twice, Heat (once)
        QCOMPARE(count(), 3);
        vod.setSection(1);
        vod.setCategory(QStringLiteral("continue"));
        QCOMPARE(vod.items()->count(), 1);                   // Martin
        vod.forgetProgress(QStringLiteral("series:@p3:7"));
        QCOMPARE(vod.items()->count(), 0);                   // not back as its other copy
        vod.setSection(0);
        vod.setCategory(QStringLiteral("continue"));
        vod.forgetProgress(QStringLiteral("movie:@p2:9"));
        QCOMPARE(vod.items()->count(), 2);
        QVERIFY(lib.vodProgress("movie:1").isEmpty());
        QVERIFY(lib.vodProgress("episode:~7:1:1").isEmpty());

        // Another Relay's progress isn't written again beside a copy that has it.
        PlaylistResult r;
        Channel c;
        c.name = QStringLiteral("Heat (1995)"); c.group = QStringLiteral("Movies"); c.url = QStringLiteral("http://one/1.mp4");
        r.vodMovies << c;
        vod.setSource(r);
        vod.ensureLoaded();
        QTRY_COMPARE(vod.movieCount(), 1);
        movie("@p2:9", "EN - Heat", "1995", now - 1000);
        const qsizetype before = lib.allVodProgress().size();
        vod.applySharedProgress({QVariantMap{{"kind", "movie"}, {"title", "Heat"}, {"year", "1995"},
                                             {"pos", 100}, {"dur", 1000}, {"t", now - 1000}}}, QStringLiteral("tv"));
        QCOMPARE(lib.allVodProgress().size(), before);
    }

    // In a big catalogue another Relay's progress is matched away from the screen, then put on.
    void shared_progress_in_a_big_catalogue()
    {
        QTemporaryDir dir;
        UserLibrary lib(dir.filePath("library.json"));
        VodService vod(&lib, dir.filePath("vod"));
        PlaylistResult r;
        for (int i = 0; i < 6000; ++i) {
            Channel c;
            c.name = QStringLiteral("Film number %1 (2001)").arg(i);
            c.group = QStringLiteral("Movies");
            c.url = QStringLiteral("http://one/%1.mp4").arg(i);
            r.vodMovies << c;
        }
        vod.setSource(r);
        vod.ensureLoaded();
        QTRY_COMPARE_WITH_TIMEOUT(vod.movieCount(), 6000, 20000);
        vod.applySharedProgress({QVariantMap{{"kind", "movie"}, {"title", "Film number 42"}, {"year", "2001"},
                                             {"pos", 100}, {"dur", 1000}, {"t", QDateTime::currentMSecsSinceEpoch()}}},
                                QStringLiteral("tv"));
        QVERIFY(lib.allVodProgress().isEmpty());             // not yet
        QTRY_COMPARE_WITH_TIMEOUT(lib.allVodProgress().size(), 1, 20000);
    }

    // Shared Continue watching: Trakt's paused list, and what another Relay asks for.
    void shared_continue()
    {
        const QJsonArray paused = QJsonDocument::fromJson(R"([
            {"progress":25.0,"paused_at":"2026-12-01T20:00:00.000Z","type":"movie","movie":{"title":"Heat","year":1995,"runtime":170}},
            {"progress":50.0,"paused_at":"2026-12-02T20:00:00.000Z","type":"episode",
             "episode":{"season":2,"number":3,"title":"Ep","runtime":60},"show":{"title":"Show"}},
            {"progress":10.0,"paused_at":"2026-12-02T20:00:00.000Z","type":"movie","movie":{"title":"No length","year":2000}}])").array();
        const QVariantList e = TraktService::parsePlayback(paused);
        QCOMPARE(e.size(), 2);
        QCOMPARE(e[0].toMap().value("pos").toInt(), 2550);
        QCOMPARE(e[0].toMap().value("dur").toInt(), 10200);
        QCOMPARE(e[0].toMap().value("year").toString(), QString("1995"));
        QCOMPARE(e[1].toMap().value("seriesTitle").toString(), QString("Show"));
        QCOMPARE(e[1].toMap().value("season").toInt(), 2);
        QCOMPARE(e[1].toMap().value("episode").toInt(), 3);
        QCOMPARE(e[1].toMap().value("pos").toInt(), 1800);
        QCOMPARE(e[1].toMap().value("t").toLongLong(), QDateTime::fromString("2026-12-02T20:00:00.000Z", Qt::ISODateWithMs).toMSecsSinceEpoch());

        QSettings().remove("phone");
        RemoteInput remote;
        PhoneRemote phone(&remote);
        QVERIFY(phone.shareContinue());
        QTRY_VERIFY_WITH_TIMEOUT(phone.running(), 12000);   // for the other Relays, even with the phone remote off
        phone.setContinueProvider([] { return QJsonObject{{"profile", "Main"}, {"entries", QJsonArray{QJsonObject{{"kind", "movie"}, {"title", "Heat"}}}}}; });
        QNetworkAccessManager net;
        QNetworkReply *r = net.get(QNetworkRequest(QUrl(QStringLiteral("http://127.0.0.1:%1/continue").arg(phone.port()))));
        QTRY_VERIFY(r->isFinished());
        const QJsonObject got = QJsonDocument::fromJson(r->readAll()).object();
        QCOMPARE(got.value("profile").toString(), QString("Main"));
        QCOMPARE(got.value("entries").toArray().size(), 1);
        r->deleteLater();
        phone.setShareContinue(false);
        QVERIFY(!phone.running());
    }

    // Subtitle search (OpenSubtitles, with the user's key), and SRT / WebVTT.
    void subtitles()
    {
        const QVariantList srt = VodService::parseSubtitles(QString(QChar(0xFEFF)) + QStringLiteral(
            "1\r\n00:00:01,000 --> 00:00:02,500\r\n<b>One</b>\r\nline two\r\n\r\n"
            "2\r\n01:00:00,000 --> 01:00:01,000\r\n{\\an8}Top\r\n\r\n"));
        QCOMPARE(srt.size(), 2);
        QCOMPARE(srt[0].toMap().value("start").toDouble(), 1.0);
        QCOMPARE(srt[0].toMap().value("end").toDouble(), 2.5);
        QCOMPARE(srt[0].toMap().value("text").toString(), QString("One\nline two"));
        QCOMPARE(srt[1].toMap().value("start").toDouble(), 3600.0);
        QCOMPARE(srt[1].toMap().value("text").toString(), QString("Top"));
        const QVariantList vtt = VodService::parseSubtitles(QStringLiteral("WEBVTT\n\n00:05.5 --> 00:07.000 align:middle\n- Hi\n"));
        QCOMPARE(vtt.size(), 1);
        QCOMPARE(vtt[0].toMap().value("start").toDouble(), 5.5);
        QCOMPARE(VodService::subtitleText(QByteArray("caf\xe9")), QString::fromUtf8("caf\xc3\xa9"));   // Windows-1252

        MediaServer os("opensubtitles");
        QTemporaryDir dir;
        UserLibrary lib(dir.filePath("library.json"));
        VodService vod(&lib, dir.filePath("vod"));
        vod.setSubtitleService(os.base());
        QVERIFY(!vod.subtitleSearch());
        vod.setOpenSubtitlesKey("k1");
        QVERIFY(vod.subtitleSearch());
        QSignalSpy found(&vod, &VodService::subtitlesFound), loaded(&vod, &VodService::subtitleLoaded), problem(&vod, &VodService::subtitleProblem);
        const QVariantMap ep{{"kind", "episode"}, {"key", "episode:9"}, {"seriesTitle", "Show"}, {"season", 1}, {"episode", 2}};
        vod.searchSubtitles(ep, "en");
        QTRY_COMPARE(found.size(), 1);
        QCOMPARE(found[0][0].toString(), QString("episode:9"));
        const QVariantList list = found[0][1].toList();
        QCOMPARE(list.size(), 1);
        QCOMPARE(list[0].toMap().value("fileId").toInt(), 42);
        const QByteArray asked = os.pathOf("/subtitles?");
        QVERIFY2(asked.contains("query=Show") && asked.contains("season_number=1") && asked.contains("episode_number=2")
                 && asked.contains("languages=en"), asked.constData());
        vod.fetchSubtitle(42, "EN");
        QTRY_COMPARE(loaded.size(), 1);
        QCOMPARE(loaded[0][0].toList().size(), 1);
        QCOMPARE(loaded[0][0].toList()[0].toMap().value("text").toString(), QString("Hello there"));
        // A key OpenSubtitles turns away says so.
        vod.setOpenSubtitlesKey("bad");
        vod.searchSubtitles(ep, "en");
        QTRY_COMPARE(problem.size(), 1);
        QVERIFY(problem[0][0].toString().contains("key"));
    }

    // Skip intro, recap and credits: chapters, TheIntroDB and IntroDB.
    void skip_times()
    {
        const QVariantList chapters = {
            QVariantMap{{"title", "Previously on"}, {"time", 0.0}},
            QVariantMap{{"title", "Opening"}, {"time", 45.0}},
            QVariantMap{{"title", "Chapter 3"}, {"time", 120.0}},
            QVariantMap{{"title", "Ed's story"}, {"time", 900.0}},
            QVariantMap{{"title", "End Credits"}, {"time", 2500.0}},
        };
        const QVariantList c = VodService::skipsFromChapters(chapters, 2600);
        QCOMPARE(c.size(), 3);
        QCOMPARE(c[0].toMap().value("kind").toString(), QString("recap"));
        QCOMPARE(c[0].toMap().value("end").toDouble(), 45.0);
        QCOMPARE(c[1].toMap().value("kind").toString(), QString("intro"));
        QCOMPARE(c[1].toMap().value("start").toDouble(), 45.0);
        QCOMPARE(c[1].toMap().value("end").toDouble(), 120.0);
        QCOMPARE(c[2].toMap().value("kind").toString(), QString("credits"));
        QCOMPARE(c[2].toMap().value("end").toDouble(), 0.0);   // to the end
        // A long "Intro" chapter isn't one to skip.
        QVERIFY(VodService::skipsFromChapters({QVariantMap{{"title", "Intro"}, {"time", 0.0}},
                                               QVariantMap{{"title", "Part 2"}, {"time", 900.0}}}, 2000).isEmpty());

        const QJsonObject tidb = QJsonDocument::fromJson(R"({"tmdb_id":1,"type":"tv","season":1,"episode":2,
            "intro":[{"start_ms":314499,"end_ms":331115}],"credits":[{"start_ms":2848491,"end_ms":null}]})").object();
        const QVariantList a = VodService::skipsFromTheIntroDb(tidb);
        QCOMPARE(a.size(), 2);
        QCOMPARE(a[0].toMap().value("kind").toString(), QString("intro"));
        QCOMPARE(a[0].toMap().value("start").toDouble(), 314.499);
        QCOMPARE(a[1].toMap().value("end").toDouble(), 0.0);
        const QJsonObject idb = QJsonDocument::fromJson(R"({"imdb_id":"tt1","intro":{"start_ms":314500,"end_ms":331000},
            "recap":{"start_ms":0,"end_ms":30000},"outro":{"start_ms":2843000,"end_ms":2901000},"post_credits":null})").object();
        const QVariantList b = VodService::skipsFromIntroDb(idb);
        QCOMPARE(b.size(), 3);
        QCOMPARE(b[2].toMap().value("kind").toString(), QString("credits"));
        const QVariantList m = VodService::mergeSkips(a, b);
        QCOMPARE(m.size(), 3);   // TheIntroDB's intro and credits, IntroDB's recap
        QCOMPARE(m[0].toMap().value("start").toDouble(), 314.499);
        QCOMPARE(m[2].toMap().value("kind").toString(), QString("recap"));
    }

    void own_media_names()
    {
        auto item = [](const QStringList &folders, const QString &name) {
            return QString::fromUtf8(QJsonDocument(OwnMedia::fileItem(folders, name)).toJson(QJsonDocument::Compact));
        };
        auto movie = [](const char *title, int year) {
            QJsonObject o{{"kind", "movie"}, {"title", title}};
            if (year) o.insert("year", year);
            return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
        };
        auto episode = [](const char *show, int s, int e, const char *title) {
            return QString::fromUtf8(QJsonDocument(QJsonObject{{"kind", "episode"}, {"series", show}, {"season", s}, {"episode", e},
                                                               {"title", title}}).toJson(QJsonDocument::Compact));
        };
        QCOMPARE(item({}, "Harbor.Lights.2020.1080p.WEB-DL.x264-GRP.mkv"), movie("Harbor Lights", 2020));
        QCOMPARE(item({}, "Harbor Lights (2020).mp4"), movie("Harbor Lights", 2020));
        QCOMPARE(item({}, "1917 (2019) [1080p].mkv"), movie("1917", 2019));
        QCOMPARE(item({}, "Blade Runner 2049.mkv"), movie("Blade Runner 2049", 0));
        QCOMPARE(item({}, "Mr. Smith Goes to Town.avi"), movie("Mr. Smith Goes to Town", 0));
        QCOMPARE(item({"Movies", "Quiet Bay (2021)"}, "qb-1080p.mkv"), movie("Quiet Bay", 2021));
        QCOMPARE(item({"Shows", "Night Shift"}, "Night.Shift.S01E02.Second.Night.720p.mkv"), episode("Night Shift", 1, 2, "Second Night"));
        QCOMPARE(item({"Night Shift (2019)", "Season 1"}, "S01E03.mkv"), episode("Night Shift", 1, 3, ""));
        QCOMPARE(item({"Night Shift", "Season 2"}, "04 - The Fourth.mkv"), episode("Night Shift", 2, 4, "The Fourth"));
        QCOMPARE(item({}, "Night Shift 1x05 Fifth.mkv"), episode("Night Shift", 1, 5, "Fifth"));
        QVERIFY(OwnMedia::fileItem({}, "notes.txt").isEmpty());
        QVERIFY(OwnMedia::fileItem({}, "Harbor.Lights.sample.mkv").isEmpty());
        // DLNA titles have no extension.
        QCOMPARE(QString::fromUtf8(QJsonDocument(OwnMedia::fileItem({"Video"}, "Long Road (2017)", false)).toJson(QJsonDocument::Compact)),
                 movie("Long Road", 2017));

        // SMB addresses, however they're typed.
        for (const char *a : {"smb://nas/video/Films", "\\\\nas\\video\\Films\\", "nas/video/Films"}) {
            const SmbShare::Login l = SmbShare::parse(a);
            QCOMPARE(l.server, QStringLiteral("nas"));
            QCOMPARE(l.share, QStringLiteral("video"));
            QCOMPARE(l.path, QStringLiteral("Films"));
            QCOMPARE(SmbShare::address(l), QStringLiteral("smb://nas/video/Films"));
        }
        QVERIFY(SmbShare::parse("smb://nas").server.isEmpty());
        // Its files are served only with the key, and only for a known share.
        QSettings().remove("media");
        SmbShare smb;
        QVERIFY(smb.urlFor("s1", "Films/a.mkv").isEmpty() == false);
        smb.setLogin("s1", SmbShare::parse("nas/video"));
        const QUrl served(smb.urlFor("s1", "Films/Harbor Lights (2020).mkv"));
        QCOMPARE(served.host(), QStringLiteral("127.0.0.1"));
        QVERIFY(served.toString(QUrl::FullyEncoded).endsWith("/s1/Films/Harbor%20Lights%20%282020%29.mkv"));
        QNetworkAccessManager net;
        auto status = [&](const QUrl &u) {
            QNetworkReply *r = net.get(QNetworkRequest(u));
            QSignalSpy finished(r, &QNetworkReply::finished);
            finished.wait(5000);
            r->deleteLater();
            return r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        };
        QUrl wrongKey = served;
        wrongKey.setPath(QStringLiteral("/nokey/s1/Films/x.mkv"));
        QCOMPARE(status(wrongKey), 404);
        smb.forget("s1");
        QCOMPARE(status(served), 404);
        // Kept between runs, so the catalogue's addresses keep working.
        {
            SmbShare again;
            QCOMPARE(QUrl(again.urlFor("s1", "a.mkv")).path().section('/', 1, 1), served.path().section('/', 1, 1));
        }
        QSettings().remove("media");
    }

    // A real SMB share, when one is given (RELAY_TEST_SMB=server[:port]/share,
    // RELAY_TEST_SMB_LOGIN=name:password): its files listed, and one read
    // through Relay from its middle, as the player seeks (a Films/*.mkv over
    // 1000 bytes; RELAY_TEST_SMB_AT1000: its 16 bytes from 1000, in hex).
    void own_media_smb_live()
    {
        const QString where = qEnvironmentVariable("RELAY_TEST_SMB");
        if (where.isEmpty()) QSKIP("No test share (RELAY_TEST_SMB)");
        SmbShare::Login login = SmbShare::parse(where);
        const QString user = qEnvironmentVariable("RELAY_TEST_SMB_LOGIN");
        login.user = user.section(':', 0, 0);
        login.password = user.section(':', 1);
        SmbShare::Login wrong = login;
        wrong.password = "not-it";
        QVERIFY(SmbShare::list(wrong, 0).needsLogin);
        const SmbShare::Listing l = SmbShare::list(login, 100);
        QVERIFY2(l.error.isEmpty(), qPrintable(l.error));
        QVERIFY(!l.files.isEmpty());
        QString file;
        for (const QString &f : l.files) if (f.startsWith("Films/") && f.endsWith(".mkv")) file = f;
        QVERIFY2(!file.isEmpty(), qPrintable(l.files.join(", ")));

        QSettings().remove("media");
        SmbShare smb;
        smb.setLogin("live", login);
        QNetworkAccessManager net;
        QNetworkRequest req{QUrl(smb.urlFor("live", file))};
        req.setRawHeader("Range", "bytes=1000-");
        QNetworkReply *r = net.get(req);
        QSignalSpy finished(r, &QNetworkReply::finished);
        QVERIFY(finished.wait(30000));
        QCOMPARE(r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 206);
        const QByteArray got = r->readAll();
        const qint64 size = r->rawHeader("Content-Range").split(QLatin1Char('/').toLatin1()).value(1).toLongLong();
        QCOMPARE(qint64(got.size()), size - 1000);
        QCOMPARE(got.left(16), QByteArray::fromHex(qgetenv("RELAY_TEST_SMB_AT1000")));
        r->deleteLater();
        QSettings().remove("media");
    }

    void trakt_ratings()
    {
        TraktServer trakt;
        trakt.turnAwayOnce = false;
        qputenv("RELAY_TRAKT_URL", trakt.base().toUtf8());
        QSettings().remove("trakt");
        {
            TraktService t;
            t.signIn(QStringLiteral("client-1"), QString());
            QTRY_VERIFY(t.connected());
            t.rate({{"kind", "movie"}, {"title", "Harbor Lights"}, {"year", "2024"}}, 2);
            QTRY_VERIFY(trakt.asked("/sync/ratings"));
            QCOMPARE(trakt.last("/sync/ratings").value("movies").toArray().first().toObject().value("rating").toInt(), 10);
            trakt.requests.clear();
            t.rate({{"kind", "movie"}, {"title", "Harbor Lights"}, {"year", "2024"}}, 1);
            QTRY_VERIFY(trakt.asked("/sync/ratings"));
            QCOMPARE(trakt.last("/sync/ratings").value("movies").toArray().first().toObject().value("rating").toInt(), 8);
            t.rate({{"kind", "series"}, {"title", "Harbor Lights"}}, -1);
            QTRY_VERIFY(trakt.last("/sync/ratings").contains("shows"));
            const QJsonObject show = trakt.last("/sync/ratings").value("shows").toArray().first().toObject();
            QCOMPARE(show.value("rating").toInt(), 2);
            QCOMPARE(show.value("ids").toObject().value("trakt").toInt(), 9);
            t.rate({{"kind", "movie"}, {"title", "Harbor Lights"}, {"year", "2024"}}, 0);
            QTRY_VERIFY(trakt.asked("/sync/ratings/remove"));
            t.signOut();
        }
        QSettings().remove("trakt");
        qunsetenv("RELAY_TRAKT_URL");
    }

    // The watch history: per profile, finished or left early, episodes, thumbs, Trakt's.
    // A private session keeps nothing until Relay closes: not the history
    // For you reads, not Trakt, not the recent channels; and choosing another
    // profile ends it.
    void private_session_keeps_nothing()
    {
        QSettings().remove(QStringLiteral("profiles"));
        QTemporaryDir dir;
        Profiles profiles;
        const QString other = profiles.add(QStringLiteral("Other"), false);
        QVERIFY(!profiles.privateSession());
        const QVariantMap movie{{"kind", "movie"}, {"title", "Harbor Lights"}, {"year", "2024"}};
        WatchHistory h(dir.path());
        QSignalSpy privateChanged(&profiles, &Profiles::privateChanged);
        profiles.setPrivateSession(true);
        QCOMPARE(privateChanged.count(), 1);
        h.record(movie, 5800, 6000, true);
        h.markWatched(movie, true);
        h.setThumb(movie, 2);
        QVERIFY(h.entries().isEmpty());
        QCOMPARE(h.thumb(movie), 0);
        profiles.switchTo(other);                               // another profile: private is over
        QVERIFY(!profiles.privateSession());
        h.record(movie, 5800, 6000, true);
        QCOMPARE(h.entries().size(), 1);
        profiles.setPrivateSession(true);
        profiles.setPrivateSession(false);                      // ended by hand: recording again
        h.setThumb(movie, 2);
        QCOMPARE(h.thumb(movie), 2);
    }

    void watch_history()
    {
        QTemporaryDir dir;
        const QVariantMap movie{{"kind", "movie"}, {"title", "Harbor Lights"}, {"year", "2024"}};
        const QVariantMap ep1{{"kind", "episode"}, {"title", "Pilot"}, {"seriesTitle", "Night Shift"}, {"season", 1}, {"episode", 1}};
        const QVariantMap ep2{{"kind", "episode"}, {"title", "Two"}, {"seriesTitle", "Night Shift"}, {"season", 1}, {"episode", 2}};
        auto find = [](const QVariantList &l, const QString &key) {
            for (const QVariant &v : l) if (v.toMap().value("key") == key) return v.toMap();
            return QVariantMap();
        };
        // The same film however a playlist names it.
        QCOMPARE(WatchHistory::keyOf({{"kind", "movie"}, {"title", "Harbor Lights (2024)"}}), WatchHistory::keyOf(movie));
        QCOMPARE(WatchHistory::keyOf(ep1), WatchHistory::keyOf(ep2));
        const QString mk = WatchHistory::keyOf(movie), sk = WatchHistory::keyOf(ep1);
        {
            WatchHistory h(dir.path());
            h.setDevice(QStringLiteral("tv"));
            QSignalSpy thumbed(&h, &WatchHistory::thumbed);
            h.record(movie, 300, 6000, false);                  // left after five minutes
            QVariantMap m = find(h.entries(), mk);
            QVERIFY(m.value("quit").toBool());
            QVERIFY(!m.value("finished").toBool());
            QCOMPARE(m.value("devices").toMap().value("tv").toInt(), 1);
            h.record(movie, 5800, 6000, true);                  // came back and finished it
            m = find(h.entries(), mk);
            QVERIFY(m.value("finished").toBool());
            QVERIFY(!m.value("quit").toBool());
            QCOMPARE(m.value("plays").toInt(), 1);              // one sitting
            h.record(ep1, 1500, 1500, true);
            h.record(ep2, 1500, 1500, true);
            const QVariantMap s = find(h.entries(), sk);
            QCOMPARE(s.value("kind").toString(), QStringLiteral("series"));
            QCOMPARE(s.value("episodes").toInt(), 2);
            h.setThumb(ep2, 1);                                 // the series, not the episode
            QCOMPARE(h.thumb(ep1), 1);
            QCOMPARE(thumbed.size(), 1);
            QCOMPARE(thumbed.first().at(0).toMap().value("kind").toString(), QStringLiteral("series"));
            QCOMPARE(thumbed.first().at(0).toMap().value("title").toString(), QStringLiteral("Night Shift"));
            h.setThumb(movie, 2);
            QCOMPARE(h.thumb(movie), 2);
            h.setThumb(movie, -1);
            QCOMPARE(h.thumb({{"kind", "movie"}, {"title", "Harbor Lights (2024)"}}), -1);
            h.markWatched(movie, false);
            QVERIFY(!find(h.entries(), mk).value("finished").toBool());
            h.markWatched(movie, true);                          // by hand: not another sitting
            QVERIFY(find(h.entries(), mk).value("finished").toBool());
            QCOMPARE(find(h.entries(), mk).value("plays").toInt(), 1);

            // Another profile starts empty, and Trakt fills it.
            h.setProfile(QStringLiteral(".p1"));
            QVERIFY(h.entries().isEmpty());
            h.importTrakt({{"movies", QVariantList{QVariantMap{{"title", "Harbor Lights"}, {"year", 2024}}}},
                           {"episodes", QVariantList{QVariantMap{{"title", "Night Shift"}, {"season", 1}, {"episode", 3}}}}});
            QVERIFY(find(h.entries(), mk).value("finished").toBool());
            QCOMPARE(find(h.entries(), sk).value("episodes").toInt(), 1);
            h.setProfile(QString());
            QCOMPARE(h.thumb(movie), -1);
        }
        {
            WatchHistory again(dir.path());                     // kept after a restart
            QCOMPARE(again.entries().size(), 2);
            again.setProfile(QStringLiteral(".p1"));
            QCOMPARE(again.entries().size(), 2);
        }
        QVERIFY(QFile::exists(dir.filePath("history.json")));
        QVERIFY(QFile::exists(dir.filePath("history.p1.json")));
    }

    void trakt_scrobbles_once()
    {
        TraktServer trakt;
        trakt.turnAwayOnce = false;
        qputenv("RELAY_TRAKT_URL", trakt.base().toUtf8());
        QSettings().remove("trakt");
        {
            TraktService t;
            t.signIn(QStringLiteral("client-1"), QString());
            QTRY_VERIFY(t.connected());
            const QVariantMap movie{{"kind", "movie"}, {"title", "Harbor Lights"}, {"year", "2024"}, {"key", "m1"}};
            auto count = [&](const QByteArray &path) { int n = 0; for (const auto &r : trakt.requests) n += r.first == path; return n; };
            t.scrobble(QStringLiteral("stop"), movie, 40);    // never started: nothing
            t.scrobble(QStringLiteral("start"), movie, 41);
            QTRY_COMPARE(count("/scrobble/start"), 1);
            t.scrobble(QStringLiteral("stop"), movie, 100);   // it finished
            t.scrobble(QStringLiteral("stop"), movie, 100);   // and was left
            t.scrobble(QStringLiteral("stop"), movie, 90);
            QTRY_COMPARE(count("/scrobble/stop"), 1);
            QTest::qWait(300);
            QCOMPARE(count("/scrobble/stop"), 1);
            QCOMPARE(trakt.last("/scrobble/stop").value("progress").toDouble(), 100.0);
            t.scrobble(QStringLiteral("start"), movie, 0);    // watched again
            t.scrobble(QStringLiteral("stop"), movie, 95);
            QTRY_COMPARE(count("/scrobble/stop"), 2);
            t.signOut();
        }
        QSettings().remove("trakt");
        qunsetenv("RELAY_TRAKT_URL");
    }

    // Search finds a programme that has already aired, from a channel with an archive,
    // and only while the archive still has it; a channel with none finds nothing.
    void catchup_search_results()
    {
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const qint64 hour = now - now % 3600;
        auto prog = [](const char *channel, qint64 start, const char *title) {
            auto stamp = [](qint64 t) { return QDateTime::fromSecsSinceEpoch(t).toUTC().toString(QStringLiteral("yyyyMMddHHmmss")); };
            return QStringLiteral("<programme channel=\"%1\" start=\"%2 +0000\" stop=\"%3 +0000\"><title>%4</title></programme>\n")
                .arg(QLatin1String(channel), stamp(start), stamp(start + 3600), QLatin1String(title));
        };
        const QString guide = dir.filePath(QStringLiteral("guide.xml"));
        {
            QFile f(guide);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(("<?xml version=\"1.0\"?><tv><channel id=\"one\"><display-name>One</display-name></channel>"
                     "<channel id=\"two\"><display-name>Two</display-name></channel>"
                     + prog("one", hour - 7200, "Harbor Lights Yesterday's Edition")      // two hours ago: in the archive
                     + prog("one", hour - 3 * 86400, "Harbor Lights Last Week")          // beyond the archive's two days
                     + prog("one", hour + 3600, "Harbor Lights Tonight")                 // not aired yet
                     + prog("two", hour - 7200, "Harbor Lights On Two")                  // a channel with no archive
                     + "</tv>").toUtf8());
        }
        ChannelModel model;
        model.setPlaylist(M3uParser::parse(
            "#EXTM3U\n#EXTINF:-1 tvg-id=\"one\" catchup=\"shift\" catchup-days=\"2\" group-title=\"A\",One\nhttp://127.0.0.1:1/one.ts\n"
            "#EXTINF:-1 tvg-id=\"two\" group-title=\"A\",Two\nhttp://127.0.0.1:1/two.ts\n"));
        EpgService epg(dir.filePath(QStringLiteral("guide.sqlite")));
        QSignalSpy updated(&epg, &EpgService::guideUpdated);
        epg.refresh(model.originalChannels(), {guide}, true);
        QTRY_COMPARE_WITH_TIMEOUT(updated.count(), 1, 10000);
        model.setEpg(&epg);
        model.setEpgIds(epg.resolve(model.originalChannels()));

        QSignalSpy found(&model, &ChannelModel::programmesFound);
        model.searchPastProgrammesLater(QStringLiteral("past:1"), QStringLiteral("harbor"), 10);
        QTRY_COMPARE(found.count(), 1);
        QCOMPARE(found.at(0).at(0).toString(), QStringLiteral("past:1"));
        const QVariantList list = found.at(0).at(1).toList();
        QCOMPARE(list.size(), 1);                                        // not last week's, tonight's or channel Two's
        const QVariantMap hit = list.first().toMap();
        QCOMPARE(hit.value("title").toString(), QStringLiteral("Harbor Lights Yesterday's Edition"));
        QCOMPARE(hit.value("channelName").toString(), QStringLiteral("One"));
        QCOMPARE(hit.value("globalIndex").toInt(), 0);
        QVERIFY(hit.value("stop").toDouble() / 1000 <= now);
        // Too short a search says nothing.
        found.clear();
        model.searchPastProgrammesLater(QStringLiteral("past:2"), QStringLiteral("h"), 10);
        QTRY_COMPARE(found.count(), 1);
        QVERIFY(found.at(0).at(1).toList().isEmpty());
    }

    void series_recording()
    {
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const qint64 base = now - now % 3600 + 7200;   // two hours from the top of this hour
        auto prog = [](qint64 start, const char *title, const char *episode) {
            auto stamp = [](qint64 t) { return QDateTime::fromSecsSinceEpoch(t).toUTC().toString(QStringLiteral("yyyyMMddHHmmss")); };
            return QStringLiteral("<programme channel=\"one\" start=\"%1 +0000\" stop=\"%2 +0000\"><title>%3</title>%4</programme>\n")
                .arg(stamp(start), stamp(start + 3600), QLatin1String(title),
                     *episode ? QStringLiteral("<episode-num system=\"onscreen\">%1</episode-num>").arg(QLatin1String(episode)) : QString());
        };
        const QString guide = dir.filePath(QStringLiteral("guide.xml"));
        {
            QFile f(guide);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(("<?xml version=\"1.0\"?><tv><channel id=\"one\"><display-name>One</display-name></channel>"
                     + prog(base, "Harbor Lights", "S1 E1") + prog(base + 3600, "Other Show", "")
                     + prog(base + 7200, "HARBOR LIGHTS", "S1 E2") + prog(base + 86400, "Harbor Lights", "S1 E1")   // a repeat
                     + prog(base + 90000, "Harbor Lights", "S1 E3") + "</tv>").toUtf8());
        }
        ChannelModel model;
        model.setPlaylist(M3uParser::parse(
            "#EXTM3U\n#EXTINF:-1 tvg-id=\"one\" group-title=\"A\",One\nhttp://127.0.0.1:1/one.ts\n"
            "#EXTINF:-1 group-title=\"A\",Two\nhttp://127.0.0.1:1/two.ts\n"));
        EpgService epg(dir.filePath(QStringLiteral("guide.sqlite")));
        QSignalSpy updated(&epg, &EpgService::guideUpdated);
        epg.refresh(model.originalChannels(), {guide}, true);
        QTRY_COMPARE_WITH_TIMEOUT(updated.count(), 1, 10000);
        model.setEpgIds(epg.resolve(model.originalChannels()));

        QString firstId;
        {
            ScheduleService schedule(&model, &epg, dir.path(), dir.filePath("R"), QStringLiteral("p1"));
            const QVariantMap show{{"title", QStringLiteral("Harbor Lights")}, {"start", double(base) * 1000}, {"stop", double(base + 3600) * 1000}};
            QCOMPARE(schedule.seriesFor(0, QStringLiteral("harbor lights")), QString());
            const QString id = schedule.addSeries(0, show);
            QVERIFY(!id.isEmpty());
            QCOMPARE(schedule.addSeries(0, show), id);                         // once per show and channel
            QCOMPARE(schedule.seriesFor(0, QStringLiteral("harbor lights")), id);
            QCOMPARE(schedule.seriesFor(1, QStringLiteral("Harbor Lights")), QString());
            // Three episodes; the repeat of S1 E1 and the other show are left out.
            QCOMPARE(schedule.items().size(), 3);
            QCOMPARE(schedule.series().at(0).toMap().value("upcoming").toInt(), 3);
            QCOMPARE(qint64(schedule.series().at(0).toMap().value("next").toDouble() / 1000), base);
            QCOMPARE(schedule.markFor(0, double(base + 7200) * 1000), QStringLiteral("recording"));
            QCOMPARE(schedule.markFor(0, double(base + 86400) * 1000), QString());
            QVERIFY(schedule.items().last().toMap().value("title").toString().contains(QStringLiteral("S1 E1")));
            QVERIFY(schedule.items().last().toMap().value("series").toBool());

            // Cancelling one airing sticks; the rule doesn't put it back.
            firstId = schedule.idFor(0, double(base) * 1000);
            schedule.remove(firstId, false);
            // ...unless it is undone straight away: then it is as if it was never cancelled.
            QVERIFY(schedule.undo());
            schedule.applySeries();
            QCOMPARE(schedule.markFor(0, double(base) * 1000), QStringLiteral("recording"));
            QCOMPARE(schedule.items().size(), 3);
            schedule.remove(firstId, false);
            schedule.applySeries();
            QCOMPARE(schedule.items().size(), 3);                               // the repeat takes the cancelled episode's place
            QCOMPARE(schedule.markFor(0, double(base) * 1000), QString());
            QCOMPARE(schedule.markFor(0, double(base + 86400) * 1000), QStringLiteral("recording"));
            schedule.applySeries();
            QCOMPARE(schedule.items().size(), 3);
        }
        {
            // Rules and their recordings survive a restart.
            ScheduleService schedule(&model, &epg, dir.path(), dir.filePath("R"), QStringLiteral("p1"));
            QCOMPARE(schedule.series().size(), 1);
            QCOMPARE(schedule.items().size(), 3);
            schedule.applySeries();
            QCOMPARE(schedule.items().size(), 3);
            // A one-off recording isn't touched when the rule goes.
            QVERIFY(!schedule.addRecording(0, {{"title", QStringLiteral("Other Show")}, {"start", double(base + 3600) * 1000},
                                               {"stop", double(base + 7200) * 1000}}).isEmpty());
            const QString rule = schedule.series().at(0).toMap().value("id").toString();
            schedule.removeSeries(rule);
            QCOMPARE(schedule.series().size(), 0);
            QCOMPARE(schedule.items().size(), 1);
            // Undo brings back the rule and the airings it had set up.
            QVERIFY(schedule.undo());
            QCOMPARE(schedule.series().size(), 1);
            QCOMPARE(schedule.items().size(), 4);
            schedule.removeSeries(rule);
            QCOMPARE(schedule.series().size(), 0);
            QCOMPARE(schedule.items().size(), 1);
            QCOMPARE(schedule.items().at(0).toMap().value("title").toString(), QStringLiteral("Other Show"));
            QCOMPARE(schedule.seriesFor(0, QStringLiteral("Harbor Lights")), QString());
        }
        {
            // Another playlist is open: its rules wait.
            ScheduleService schedule(&model, &epg, dir.path(), dir.filePath("R"), QStringLiteral("p2"));
            QVERIFY(!schedule.addSeries(0, {{"title", QStringLiteral("Harbor Lights")}}).isEmpty());
            QCOMPARE(schedule.series().size(), 1);
            schedule.setPlaylist(QStringLiteral("p1"));
            schedule.applySeries();
            QCOMPARE(schedule.seriesFor(0, QStringLiteral("Harbor Lights")), QString());
            QCOMPARE(schedule.items().size(), 4);   // p2's three + the one-off
        }
    }

    void changed_keys_are_saved()
    {
        QSettings().clear();
        {
            AppSettings settings;
            QSignalSpy changed(&settings, &AppSettings::keysChanged);
            QVERIFY(settings.keys().isEmpty());
            settings.setKey(QStringLiteral("guide"), Qt::Key_T);
            settings.setKey(QStringLiteral("mute"), Qt::Key_F2);
            QCOMPARE(changed.count(), 2);
            settings.setUiScale(130);
            settings.setUiScale(500);
            QCOMPARE(settings.uiScale(), 200);
            settings.setExternalPlayer(QStringLiteral("file:///opt/vlc/vlc"));
            QCOMPARE(settings.externalPlayer(), QStringLiteral("/opt/vlc/vlc"));
        }
        AppSettings settings;
        QCOMPARE(settings.keys().value("guide").toInt(), int(Qt::Key_T));
        QCOMPARE(settings.keys().size(), 2);
        settings.setKey(QStringLiteral("guide"), 0);
        QCOMPARE(settings.keys().size(), 1);
        settings.resetKeys();
        QVERIFY(settings.keys().isEmpty());
        QCOMPARE(settings.uiScale(), 200);
        QSettings().clear();
    }

    void guide_addresses_split()
    {
        QCOMPARE(AppSettings::splitAddresses(QStringLiteral("http://a/x.xml.gz, http://b/y.xml")),
                 QStringList({QStringLiteral("http://a/x.xml.gz"), QStringLiteral("http://b/y.xml")}));
        // A comma inside an address stays.
        QCOMPARE(AppSettings::splitAddresses(QStringLiteral("http://a/epg?ids=1,2;http://b/e")),
                 QStringList({QStringLiteral("http://a/epg?ids=1,2"), QStringLiteral("http://b/e")}));
        QCOMPARE(AppSettings::splitAddresses(QStringLiteral("  \nhttp://a\n\nC:\\guide.xml\n")),
                 QStringList({QStringLiteral("http://a"), QStringLiteral("C:\\guide.xml")}));
    }

private:
    static QByteArray sample()
    {
        return "#EXTM3U\n"
               "#EXTINF:-1 group-title=\"News\",News One\nhttp://s/1\n"
               "#EXTINF:-1 group-title=\"Sports\",Sports One\nhttp://s/2\n"
               "#EXTINF:-1 group-title=\"News\",News Two\nhttp://s/3\n"
               "#EXTINF:-1 group-title=\"Sports\",Sports Two\nhttp://s/4\n";
    }


};

QTEST_GUILESS_MAIN(TestSources)
#include "test_sources.moc"
