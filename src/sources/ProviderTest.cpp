#include "ProviderTest.h"

#include "PortalClient.h"
#include "Channel.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QTimeZone>
#include <QUrlQuery>

#include <memory>

namespace {
constexpr int kQuietMs = 15000;   // a server silent this long "isn't answering"

// "1 channel", "1,240 channels"
QString many(qint64 n, const QString &one, const QString &more)
{
    return n == 1 ? one : more.arg(QLocale().toString(n));
}

QString text(const QJsonObject &o, const char *key)
{
    const QJsonValue v = o.value(QLatin1String(key));
    return v.isString() ? v.toString() : v.isDouble() ? QString::number(qint64(v.toDouble())) : QString();
}
} // namespace

ProviderTest::ProviderTest(QObject *parent) : QObject(parent), m_net(new QNetworkAccessManager(this)) {}

ProviderTest::Account ProviderTest::account(const QByteArray &answer, const QDateTime &now)
{
    Account a;
    const QJsonDocument doc = QJsonDocument::fromJson(answer);
    if (!doc.isObject()) {
        a.problem = tr("That address answered, but not like an Xtream Codes server. Check the server address.");
        return a;
    }
    const QJsonObject info = doc.object().value(QLatin1String("user_info")).toObject();
    if (info.isEmpty() || text(info, "auth") != QLatin1String("1")) {
        a.problem = tr("Wrong username or password.");
        a.refused = true;
        return a;
    }
    const qint64 exp = text(info, "exp_date").toLongLong();
    if (exp > 0) a.until = QDateTime::fromSecsSinceEpoch(exp).date();   // the day here
    a.screens = text(info, "max_connections").toInt();
    const QString status = text(info, "status").toLower();
    const QString on = a.until.isValid() ? QLocale().toString(a.until, QLocale::LongFormat) : QString();
    if (status == QLatin1String("expired") || (exp > 0 && exp < now.toSecsSinceEpoch())) {
        a.problem = on.isEmpty() ? tr("The account has expired.") : tr("The account expired on %1.").arg(on);
        return a;
    }
    if (status == QLatin1String("banned")) { a.problem = tr("The provider has blocked this account."); a.refused = true; return a; }
    if (status == QLatin1String("disabled")) { a.problem = tr("The provider has turned this account off."); a.refused = true; return a; }
    if (!status.isEmpty() && status != QLatin1String("active")) {
        a.problem = tr("The account isn't active (the server says \"%1\").").arg(text(info, "status"));
        return a;
    }
    a.ok = true;
    return a;
}

QString ProviderTest::problem(QNetworkReply::NetworkError error, int http)
{
    if (http == 401 || http == 403)
        return tr("The server turned the login away. Check the username and password, or whether the account is still active.");
    if (http == 404) return tr("Nothing was found at that address. Check it, and the port.");
    if (http == 429 || http == 503 || http == 509 || http == 458)
        return tr("The server is busy or limiting connections, maybe because another device is using the account. Try again in a minute.");
    switch (error) {
    case QNetworkReply::HostNotFoundError:
        return tr("Relay can't find that server. Check the address.");
    case QNetworkReply::ConnectionRefusedError:
        return tr("The server refused the connection. Check the address and the port.");
    case QNetworkReply::TimeoutError:
    case QNetworkReply::OperationCanceledError:   // the quiet-time limit
        return tr("The server isn't answering. Check the address, or try again later.");
    case QNetworkReply::SslHandshakeFailedError:
        return tr("The server's secure connection failed. Try the address with http:// instead of https://.");
    case QNetworkReply::RemoteHostClosedError:
        return tr("The server closed the connection without answering. Try again in a minute.");
    default:
        break;
    }
    if (http >= 400) return tr("The server answered with an error (HTTP %1).").arg(http);
    return tr("Relay couldn't reach the server. Check the address and the network.");
}

QString ProviderTest::summary(qint64 channels, qint64 movies, qint64 series, bool guide, const Account &a)
{
    const QLocale l;
    QStringList parts;
    if (channels >= 0) parts << many(channels, tr("1 channel"), tr("%1 channels"));
    if (movies > 0) parts << many(movies, tr("1 movie"), tr("%1 movies"));
    if (series > 0) parts << tr("%1 series").arg(l.toString(series));
    parts << (guide ? tr("guide found") : tr("no guide"));
    QString out = parts.join(QStringLiteral(", "));
    if (a.until.isValid()) out += QStringLiteral(" · ") + tr("until %1").arg(l.toString(a.until, QLocale::LongFormat));
    if (a.screens > 0) out += QStringLiteral(" · ") + (a.screens == 1 ? tr("1 screen at a time") : tr("%1 screens at a time").arg(a.screens));
    return out;
}

void ProviderTest::run(const QVariantMap &p, const std::function<void(const Result &)> &done)
{
    const int run = ++m_run;
    const QString kind = p.value(QStringLiteral("kind")).toString();
    if (kind == QLatin1String("xtream")) {
        XtreamParser::Credentials c;
        c.server = p.value(QStringLiteral("server")).toString().trimmed();
        c.username = p.value(QStringLiteral("user")).toString().trimmed();
        c.password = p.value(QStringLiteral("pass")).toString();
        xtream(c, run, done);
    } else if (kind == QLatin1String("m3u")) {
        m3u(p.value(QStringLiteral("link")).toString().trimmed(), run, done);
    } else if (kind == QLatin1String("portal")) {
        PortalClient::instance()->load(p.value(QStringLiteral("portal")).toString(), p.value(QStringLiteral("mac")).toString(), this,
            [](const QString &) {},
            [this, run, done](const PlaylistResult &r) {
                if (run != m_run) return;
                if (!r.error.isEmpty()) { done({false, r.error}); return; }
                done({true, tr("Signed in: %1").arg(many(r.channels.size(), tr("1 channel"), tr("%1 channels")))});
            });
    } else {
        done({false, tr("Choose Xtream Codes, M3U link or Portal (MAC).")});
    }
}

void ProviderTest::count(const QUrl &url, const QByteArray &needle, const Counted &done)
{
    QNetworkRequest req(url);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(kQuietMs);
    QNetworkReply *r = m_net->get(req);
    auto found = std::make_shared<qint64>(0);
    auto tail = std::make_shared<QByteArray>();    // the end of the last piece, for a needle split across two
    auto start = std::make_shared<QByteArray>();
    connect(r, &QNetworkReply::readyRead, this, [r, needle, found, tail, start] {
        const QByteArray piece = r->readAll();
        if (start->size() < 4096) *start += piece.left(4096 - int(start->size()));
        if (needle.isEmpty()) return;   // only the start was wanted
        // The tail kept is shorter than the needle, so nothing is counted twice.
        const QByteArray look = *tail + piece;
        for (qsizetype at = look.indexOf(needle); at >= 0; at = look.indexOf(needle, at + needle.size())) ++*found;
        *tail = look.right(int(needle.size()) - 1);
    });
    connect(r, &QNetworkReply::finished, this, [r, found, start, done] {
        r->deleteLater();
        const int http = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        done(*found, http, r->error(), *start);
    });
}

void ProviderTest::xtream(const XtreamParser::Credentials &c, int run, const std::function<void(const Result &)> &done)
{
    if (c.server.isEmpty() || c.username.isEmpty() || c.password.isEmpty()) {
        done({false, tr("Fill in the server, username and password.")});
        return;
    }
    auto alive = [this, run] { return run == m_run; };
    count(XtreamParser::apiUrl(c), QByteArray(), [=](qint64, int http, QNetworkReply::NetworkError error, const QByteArray &answer) {
        if (!alive()) return;
        if (error != QNetworkReply::NoError && answer.isEmpty()) { done({false, problem(error, http)}); return; }
        const Account a = account(answer);
        if (!a.ok) { done({false, a.problem}); return; }
        // Signed in: how much there is, one list after another (some
        // providers allow one connection), then the guide.
        count(XtreamParser::apiUrl(c, QStringLiteral("get_live_streams")), "\"stream_id\"",
              [=](qint64 channels, int, QNetworkReply::NetworkError e1, const QByteArray &) {
            if (!alive()) return;
            const qint64 live = e1 == QNetworkReply::NoError ? channels : -1;
            count(XtreamParser::apiUrl(c, QStringLiteral("get_vod_streams")), "\"stream_id\"",
                  [=](qint64 movies, int, QNetworkReply::NetworkError, const QByteArray &) {
                if (!alive()) return;
                count(XtreamParser::apiUrl(c, QStringLiteral("get_series")), "\"series_id\"",
                      [=](qint64 series, int, QNetworkReply::NetworkError, const QByteArray &) {
                    if (!alive()) return;
                    QUrl guide = XtreamParser::normalizeServer(c.server);
                    guide.setPath(guide.path() + QStringLiteral("/xmltv.php"));
                    QUrlQuery q;
                    q.addQueryItem(QStringLiteral("username"), c.username);
                    q.addQueryItem(QStringLiteral("password"), c.password);
                    guide.setQuery(q);
                    count(guide, "<programme", [=](qint64, int http, QNetworkReply::NetworkError e4, const QByteArray &start) {
                        if (!alive()) return;
                        const bool found = e4 == QNetworkReply::NoError && http < 400 && start.contains("<tv");
                        done({true, tr("Signed in: %1").arg(summary(live, movies, series, found, a))});
                    });
                });
            });
        });
    });
}

void ProviderTest::m3u(const QString &link, int run, const std::function<void(const Result &)> &done)
{
    if (link.isEmpty()) { done({false, tr("Fill in the playlist link.")}); return; }
    // A provider's get.php link has an Xtream login in it: test that, it says more.
    XtreamParser::Credentials c;
    if (XtreamParser::credentialsFromPastedLink(link, &c)) { xtream(c, run, done); return; }
    // A web address, or a file on this computer or TV (as the form accepts).
    const QUrl url = QUrl::fromUserInput(link, QString(), QUrl::AssumeLocalFile);
    if (!url.isValid() || (url.host().isEmpty() && !url.isLocalFile())) { done({false, tr("That isn't a web address.")}); return; }
    count(url, "#EXTINF", [this, run, done](qint64 channels, int http, QNetworkReply::NetworkError error, const QByteArray &start) {
        if (run != m_run) return;
        if (error != QNetworkReply::NoError && channels == 0) { done({false, problem(error, http)}); return; }
        if (!start.contains("#EXTM3U") && !start.contains("#EXTINF")) {
            done({false, tr("That link didn't give a playlist. Check that it's the M3U link from the provider.")});
            return;
        }
        done({true, tr("Found a playlist: %1.").arg(many(channels, tr("1 channel or video"), tr("%1 channels and videos")))});
    });
}
