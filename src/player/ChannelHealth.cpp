#include "ChannelHealth.h"

#include "app/AppSettings.h"
#include "app/Servers.h"
#include "models/ChannelModel.h"
#include "sources/Channel.h"

#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSaveFile>
#include <QTimer>
#include <QUrl>
#include <QtDebug>

namespace {
constexpr qint64 kEnough = 96 * 1024;              // a few seconds of a channel
constexpr qint64 kKeepMs = 7LL * 24 * 3600 * 1000;
qint64 now() { return QDateTime::currentMSecsSinceEpoch(); }
const char *names[] = {"", "working", "slow", "dead"};
} // namespace

ChannelHealth::ChannelHealth(ChannelModel *channels, AppSettings *settings, const QString &dataDir, QObject *parent)
    : QObject(parent), m_channels(channels), m_settings(settings), m_file(dataDir + QStringLiteral("/health.json")),
      m_net(new QNetworkAccessManager(this)), m_timer(new QTimer(this))
{
    m_timer->setSingleShot(true);
    connect(m_timer, &QTimer::timeout, this, [this] { settle(judge(0, m_bytes, now() - m_started, true)); });
    load();
    // Another playlist: what's being checked belongs to the one before.
    connect(m_settings, &AppSettings::sourceChanged, this, [this] { if (running()) stop(); });
}

ChannelHealth::~ChannelHealth()
{
    // Closing Relay in the middle of a check: abort() says "finished" at once,
    // and with m_reply still set the reply's handler would mark the channel and
    // go on to the next one, asking the settings and the channel list, which
    // closing has already deleted (they're made first). That crashed a TV. So,
    // as in stop(), the reply is let go before it's aborted.
    if (QNetworkReply *r = m_reply) {
        m_reply = nullptr;
        r->abort();
    }
}

ChannelHealth::State ChannelHealth::judge(int http, qint64 bytes, qint64 ms, bool timedOut)
{
    if (http >= 400) return Dead;
    if (bytes >= kEnough) return ms <= 4000 ? Working : Slow;
    if (timedOut) return bytes >= 8 * 1024 ? Slow : Dead;   // something came, slowly
    return bytes >= 8 * 1024 ? Working : Dead;              // a short answer: what it had
}

QString ChannelHealth::keyFor(int globalIndex) const
{
    return m_settings->activeId() + QLatin1Char('|') + m_channels->keyAt(globalIndex);
}

ChannelHealth::State ChannelHealth::state(const QString &playlistId, const QString &key) const
{
    const Known k = m_known.value(playlistId + QLatin1Char('|') + key);
    return now() - k.at < kKeepMs ? k.state : Unknown;
}

QString ChannelHealth::stateOf(int globalIndex) const
{
    return QLatin1String(names[state(m_settings->activeId(), m_channels->keyAt(globalIndex))]);
}

int ChannelHealth::deadIn(int group) const
{
    int n = 0;
    for (int i : m_channels->members(group))
        if (state(m_settings->activeId(), m_channels->keyAt(i)) == Dead) ++n;
    return n;
}

int ChannelHealth::hideDead(int group)
{
    QVariantList dead;
    for (int i : m_channels->members(group))
        if (state(m_settings->activeId(), m_channels->keyAt(i)) == Dead) dead << i;
    m_channels->hideChannels(dead);
    return int(dead.size());
}

void ChannelHealth::check(int group)
{
    stop();
    m_queue = m_channels->members(group);
    std::reverse(m_queue.begin(), m_queue.end());   // taken from the end: in the group's order
    m_total = int(m_queue.size());
    m_done = m_retried = 0;
    std::fill(std::begin(m_counts), std::end(m_counts), 0);
    qInfo().noquote() << "Health: checking" << m_total << "channels";
    emit progress();
    // A moment first: what was playing lets go of its connection.
    QTimer::singleShot(1500, this, &ChannelHealth::next);
}

void ChannelHealth::stop()
{
    const bool was = running();
    m_queue.clear();
    m_timer->stop();
    if (m_reply) { QNetworkReply *r = m_reply; m_reply = nullptr; r->abort(); r->deleteLater(); }
    if (was) {
        save();
        emit progress();
        emit finished(m_counts[Working], m_counts[Slow], m_counts[Dead], false);
    }
}

void ChannelHealth::next()
{
    if (m_queue.isEmpty()) {
        if (m_current >= 0) {
            m_current = -1;
            save();
            qInfo().noquote() << QStringLiteral("Health: %1 working, %2 slow, %3 not working")
                                     .arg(m_counts[Working]).arg(m_counts[Slow]).arg(m_counts[Dead]);
            emit progress();
            emit finished(m_counts[Working], m_counts[Slow], m_counts[Dead], false);
        }
        return;
    }
    m_current = m_queue.last();
    const Channel *c = m_channels->channel(m_current);
    if (!c || c->url.isEmpty()) { m_queue.removeLast(); ++m_done; next(); return; }
    m_bytes = 0;
    m_started = now();
    probe(c->url, c->userAgent.isEmpty() ? m_settings->userAgent() : c->userAgent, 0);
}

void ChannelHealth::probe(const QString &url, const QString &userAgent, int depth)
{
    QNetworkRequest req(QUrl(Servers::instance()->route(url)));
    if (!userAgent.isEmpty()) req.setRawHeader("User-Agent", userAgent.toUtf8());
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply *r = m_net->get(req);
    m_reply = r;
    m_timer->start(qMax<qint64>(500, m_giveUpMs - (now() - m_started)));
    auto playlist = std::make_shared<QByteArray>();
    auto isList = std::make_shared<int>(-1);   // -1 not known yet
    connect(r, &QNetworkReply::readyRead, this, [this, r, playlist, isList] {
        if (r != m_reply) return;
        const QByteArray got = r->readAll();
        if (*isList < 0) *isList = got.trimmed().startsWith("#EXTM3U") ? 1 : 0;
        if (*isList) { if (playlist->size() < 512 * 1024) *playlist += got; return; }
        m_bytes += got.size();
        if (m_bytes >= kEnough) settle(judge(0, m_bytes, now() - m_started, false));
    });
    connect(r, &QNetworkReply::finished, this, [this, r, url, userAgent, depth, playlist, isList] {
        r->deleteLater();
        if (r != m_reply) return;
        m_reply = nullptr;
        const int http = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (isLimit(http)) {
            // A connection that was just let go may still be counted: once more, a little later.
            if (m_retried++ < 1) { m_timer->stop(); QTimer::singleShot(4000, this, [this] { if (running()) next(); }); return; }
            qWarning().noquote() << "Health: the provider has no connection to spare; stopped";
            m_queue.clear();
            m_timer->stop();
            save();
            emit progress();
            emit finished(m_counts[Working], m_counts[Slow], m_counts[Dead], true);
            return;
        }
        if (*isList == 1 && depth < 2 && http < 400) {
            // HLS: its first stream, then its first part.
            const QUrl base = r->url();
            for (const QByteArray &line : playlist->split('\n')) {
                const QByteArray l = line.trimmed();
                if (l.isEmpty() || l.startsWith('#')) continue;
                probe(base.resolved(QUrl(QString::fromUtf8(l))).toString(), userAgent, depth + 1);
                return;
            }
        }
        settle(judge(http ? http : (r->error() == QNetworkReply::NoError ? 0 : 400), m_bytes, now() - m_started, false));
    });
}

void ChannelHealth::settle(State s)
{
    if (m_current < 0) return;
    m_timer->stop();
    if (m_reply) { QNetworkReply *r = m_reply; m_reply = nullptr; r->abort(); r->deleteLater(); }
    m_known.insert(keyFor(m_current), {s, now()});
    ++m_counts[s];
    ++m_done;
    ++m_revision;
    if (!m_queue.isEmpty()) m_queue.removeLast();
    emit changed();
    emit progress();
    if (m_done % 20 == 0) save();
    next();
}

void ChannelHealth::load()
{
    QFile f(m_file);
    if (!f.open(QIODevice::ReadOnly)) return;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    for (auto it = o.constBegin(); it != o.constEnd(); ++it) {
        const QJsonArray a = it.value().toArray();
        const Known k{State(qBound(0, a.at(0).toInt(), 3)), qint64(a.at(1).toDouble())};
        if (now() - k.at < kKeepMs) m_known.insert(it.key(), k);
    }
}

void ChannelHealth::save()
{
    QJsonObject o;
    for (auto it = m_known.cbegin(); it != m_known.cend(); ++it)
        if (now() - it->at < kKeepMs) o.insert(it.key(), QJsonArray{int(it->state), double(it->at)});
    QSaveFile f(m_file);
    if (!f.open(QIODevice::WriteOnly)) return;
    f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
    f.commit();
}
