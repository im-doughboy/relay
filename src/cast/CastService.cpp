#include "CastService.h"

#include "app/Servers.h"

#include "sources/PortalClient.h"
#ifdef RELAY_HAVE_LIBAV
#include "Remuxer.h"
#endif

#include <QFutureWatcher>
#include <QtConcurrent>

#include <QtDebug>

CastService::CastService(QObject *parent)
    : QObject(parent), m_discovery(new CastDiscovery(this)), m_relay(new CastRelay(this))
{
    connect(m_discovery, &CastDiscovery::devicesChanged, this, &CastService::devicesChanged);
    connect(m_discovery, &CastDiscovery::message, this, [this](const QString &t) { emit message(t, true); });
    m_scanTimer.setSingleShot(true);
    m_scanTimer.setInterval(6000);
    connect(&m_scanTimer, &QTimer::timeout, this, &CastService::devicesChanged);
}

QVariantList CastService::devices() const
{
    QList<CastDevice> list = m_discovery->devices().values();
    std::sort(list.begin(), list.end(), [](const CastDevice &a, const CastDevice &b) {
        return a.name.localeAwareCompare(b.name) < 0;
    });
    QVariantList out;
    for (const CastDevice &d : list) out.append(d.toMap());
    return out;
}

void CastService::scan()
{
    m_discovery->scan();
    // Again a moment later: answers get lost on busy networks.
    QTimer::singleShot(1500, m_discovery, &CastDiscovery::scan);
    m_scanTimer.start();
    emit devicesChanged();
}

void CastService::forgetDevice(const QString &id)
{
    m_discovery->forget(id);
}

void CastService::addDevice(const QString &address)
{
    m_discovery->addByAddress(address);
}

QString CastService::mimeFor(const QString &url, bool live)
{
    const QString path = QUrl(url).path().toLower();
    if (path.endsWith(QLatin1String(".m3u8")) || path.endsWith(QLatin1String(".m3u"))) return QStringLiteral("application/x-mpegurl");
    if (path.endsWith(QLatin1String(".mp4")) || path.endsWith(QLatin1String(".m4v"))) return QStringLiteral("video/mp4");
    if (path.endsWith(QLatin1String(".mkv"))) return QStringLiteral("video/x-matroska");
    if (path.endsWith(QLatin1String(".avi"))) return QStringLiteral("video/x-msvideo");
    if (path.endsWith(QLatin1String(".webm"))) return QStringLiteral("video/webm");
    if (path.endsWith(QLatin1String(".mp3"))) return QStringLiteral("audio/mpeg");
    if (path.endsWith(QLatin1String(".aac"))) return QStringLiteral("audio/aac");
    return live || path.endsWith(QLatin1String(".ts")) ? QStringLiteral("video/mp2t") : QStringLiteral("video/mp4");
}

void CastService::setState(const QString &s)
{
    if (s == m_state) return;
    m_state = s;
    emit stateChanged();
}

void CastService::start(const QString &deviceId, const QVariantMap &source)
{
    const auto it = m_discovery->devices().constFind(deviceId);
    if (it == m_discovery->devices().constEnd()) { emit message(tr("That device isn't around any more · scan again"), true); return; }
    const QString url = Servers::instance()->route(source.value(QStringLiteral("url")).toString());
    if (url.isEmpty()) { emit message(tr("Nothing to cast"), true); return; }

    // Another device: let go of the one before.
    if (m_device.id != it->id) {
        if (m_dlna) { m_dlna->stopAndDelete(); m_dlna = nullptr; }
        if (m_cc) { m_cc->stopAndDelete(); m_cc = nullptr; }
    }
    m_device = it.value();
    m_title = source.value(QStringLiteral("title")).toString();
    m_live = source.value(QStringLiteral("live")).toBool();
    m_recoveries = 0;
    setProgress(m_live ? 0 : source.value(QStringLiteral("start")).toDouble(), 0);
    const quint64 gen = ++m_generation;
    setState(QStringLiteral("connecting"));
    qInfo().noquote() << QStringLiteral("Cast: \"%1\" to %2 \"%3\"").arg(m_title, m_device.kind, m_device.name);

    if (PortalClient::isPortalUrl(url)) {
        // The portal hands out the real address when asked.
        PortalClient::instance()->resolveAt(url, this, [this, gen, source](const QString &real, const QString &error, int skip) {
            if (gen != m_generation) return;
            if (real.isEmpty()) { finish(error); return; }
            QVariantMap s = source;
            if (skip > 1) s.insert(QStringLiteral("start"), s.value(QStringLiteral("start")).toDouble() + skip);
            begin(real, s);
        });
        return;
    }
    begin(url, source);
}

void CastService::begin(const QString &url, const QVariantMap &source)
{
    if (!m_path.isEmpty()) m_relay->remove(m_path);
    m_path.clear();
    m_castUrl = url;
    m_castSource = source;
    m_triedHls = false;
    m_remux = false;
    const bool chromecast = m_device.kind == QLatin1String("chromecast");

#ifdef RELAY_HAVE_LIBAV
    // A movie or episode: TVs play the file's first sound track, so look at
    // its tracks first; if another was picked (or is in Settings' language),
    // send that one only.
    const bool wantsTrack = source.value(QStringLiteral("audioIndex"), -1).toInt() >= 0
                         || !source.value(QStringLiteral("audioLang")).toString().isEmpty()
                         || !source.value(QStringLiteral("audioTitle")).toString().isEmpty()
                         || !source.value(QStringLiteral("audioPreferred")).toString().isEmpty();
    if (!m_live && wantsTrack && !source.contains(QStringLiteral("_remuxAudio"))) {
        const quint64 gen = m_generation;
        const QString ua = source.value(QStringLiteral("userAgent")).toString();
        const QString ref = source.value(QStringLiteral("referrer")).toString();
        auto *watcher = new QFutureWatcher<Remuxer::Probe>(this);
        connect(watcher, &QFutureWatcher<Remuxer::Probe>::finished, this, [this, watcher, gen, url, source] {
            watcher->deleteLater();
            if (gen != m_generation) return;   // stopped or moved on meanwhile
            const Remuxer::Probe p = watcher->result();
            QVariantMap s = source;
            int audio = -1;
            if (!p.error.isEmpty()) {
                qWarning().noquote() << "Cast: couldn't look at the video's sound tracks:" << p.error;
            } else {
                const int chosen = Remuxer::choose(p.audio, source.value(QStringLiteral("audioIndex"), -1).toInt(),
                                                   source.value(QStringLiteral("audioLang")).toString(),
                                                   source.value(QStringLiteral("audioTitle")).toString(),
                                                   source.value(QStringLiteral("audioPreferred")).toString());
                if (chosen >= 0 && chosen != Remuxer::receiverDefault(p.audio)) audio = chosen;
                qInfo().noquote() << QStringLiteral("Cast: the video has %1 sound tracks; %2").arg(p.audio.size())
                                         .arg(audio >= 0 ? QStringLiteral("sending track %1").arg(audio + 1)
                                                         : QStringLiteral("the TV's own pick is the right one"));
            }
            s.insert(QStringLiteral("_remuxAudio"), audio);
            s.insert(QStringLiteral("_duration"), p.duration);
            begin(url, s);
        });
        watcher->setFuture(QtConcurrent::run([url, ua, ref] { return Remuxer::probe(url, ua, ref); }));
        return;
    }
#endif
    if (source.value(QStringLiteral("_remuxAudio"), -1).toInt() >= 0) {
        m_remux = true;
        m_remuxFrom = source.value(QStringLiteral("start")).toDouble();
        m_remuxDuration = source.value(QStringLiteral("_duration")).toDouble();
        setProgress(m_remuxFrom, m_remuxDuration);
    }
    const QString mime = m_remux ? QStringLiteral("video/mp2t") : mimeFor(url, m_live);
    if (chromecast) { serve(url, source, mime); return; }

    if (!m_dlna) {
        m_dlna = new DlnaRenderer(m_device, this);
        connect(m_dlna, &DlnaRenderer::playing, this, [this] { setState(QStringLiteral("playing")); });
        connect(m_dlna, &DlnaRenderer::failed, this, [this](const QString &problem) {
            // A TV that won't take a live channel as it comes may take it as HLS.
            const bool liveTs = m_live && mimeFor(m_castUrl, true) == QLatin1String("video/mp2t");
            const bool tvTakesHls = m_dlna && (m_dlna->sink().isEmpty() || m_dlna->plays(QStringLiteral("application/vnd.apple.mpegurl")));
            if (!m_triedHls && liveTs && tvTakesHls && m_state == QLatin1String("connecting")) { retryAsHls(); return; }
            finish(problem);
        });
        connect(m_dlna, &DlnaRenderer::stopped, this, [this] {
            // A repackaged movie has no length the TV knows: judge the end here.
            if (m_remux && m_remuxDuration > 0 && m_position >= m_remuxDuration - 90) {
                qInfo().noquote() << "Cast: played to the end";
                emit finished();
                return;
            }
            finish(QString());
        });
        connect(m_dlna, &DlnaRenderer::finished, this, [this] { qInfo().noquote() << "Cast: played to the end"; emit finished(); });
        connect(m_dlna, &DlnaRenderer::progress, this, &CastService::deviceProgress);
    }
    // The name this TV uses for the type (Samsung is particular about it).
    const quint64 generation = m_generation;
    m_dlna->acceptedType(mime, [this, url, source, mime, generation](const QString &type) {
        if (generation != m_generation || !m_dlna) return;   // stopped or moved on meanwhile
        // An HLS channel for a TV that doesn't list HLS (Samsung): one MPEG-TS stream instead.
        if (mime == QLatin1String("application/x-mpegurl") && m_live && !m_dlna->plays(QStringLiteral("application/vnd.apple.mpegurl"))) {
            const QString ts = DlnaRenderer::pickType(m_dlna->sink(), QStringLiteral("video/mp2t"));
            qInfo().noquote() << "Cast: the TV doesn't list HLS; sending the channel as" << ts;
            m_triedHls = true;   // nothing to fall back to
            serve(url, source, ts, false, true);
            return;
        }
        serve(url, source, type);
    });
}

void CastService::retryAsHls()
{
    m_triedHls = true;
    qInfo().noquote() << "Cast: the TV didn't play the stream as it comes; trying it as HLS";
    if (!m_path.isEmpty()) m_relay->remove(m_path);
    m_path.clear();
    const quint64 generation = m_generation;
    m_dlna->acceptedType(QStringLiteral("application/vnd.apple.mpegurl"), [this, generation](const QString &type) {
        if (generation != m_generation || !m_dlna) return;
        serve(m_castUrl, m_castSource, type, true);
    });
}

void CastService::serve(const QString &url, const QVariantMap &source, const QString &mime, bool makeHls, bool joinHls)
{
    const bool chromecast = m_device.kind == QLatin1String("chromecast");
    const bool hlsSource = !makeHls && !joinHls && mime == QLatin1String("application/x-mpegurl");

    CastRelay::Source rs;
    rs.url = url;
    rs.userAgent = source.value(QStringLiteral("userAgent")).toString();
    rs.referrer = source.value(QStringLiteral("referrer")).toString();
    // Chromecast plays HLS, not a raw TS stream: live TS goes out as HLS.
    rs.asHls = makeHls || (chromecast && m_live && !hlsSource && mime == QLatin1String("video/mp2t"));
    rs.contentType = mime;
    rs.joinHls = joinHls;
    // A live channel on a TV: one provider connection, however many times the TV asks.
    rs.shareLive = !chromecast && m_live && !hlsSource && !joinHls && !makeHls;
    if (!chromecast) {
        rs.forceType = !hlsSource;   // the same type the TV was told
        rs.dlnaFeatures = DlnaRenderer::features(m_live || m_remux);   // made as it goes: no seeking by bytes
    }
    if (m_remux) {
        m_remuxType = mime;
        rs.remux = true;
        rs.remuxAudio = source.value(QStringLiteral("_remuxAudio")).toInt();
        rs.remuxStart = source.value(QStringLiteral("start")).toDouble();
        rs.asHls = chromecast;   // Chromecast plays HLS; a TV one MPEG-TS stream
        rs.shareLive = false;
        rs.joinHls = false;
        rs.contentType = chromecast ? QStringLiteral("video/mp2t") : mime;
    }
    m_path = m_relay->add(rs);
    if (m_path.isEmpty()) { finish(tr("Couldn't start sharing the stream on this computer")); return; }
    const QString castUrl = m_relay->urlFor(m_path, m_device.address);
    const double start = source.value(QStringLiteral("start")).toDouble();
    qInfo().noquote() << "Cast: serving" << castUrl;

    if (chromecast) {
        if (!m_cc) {
            m_cc = new ChromecastClient(m_device, this);
            connect(m_cc, &ChromecastClient::playing, this, [this] { setState(QStringLiteral("playing")); });
            connect(m_cc, &ChromecastClient::failed, this, [this](const QString &problem) {
                // A live channel that was playing: start it again (a hiccup from
                // the provider shouldn't end the evening), a few times.
                if (m_live && m_state == QLatin1String("playing") && m_recoveries < 3) {
                    ++m_recoveries;
                    qWarning().noquote() << "Cast:" << problem << "· starting the channel again on the TV";
                    begin(m_castUrl, m_castSource);
                    return;
                }
                finish(problem);
            });
            connect(m_cc, &ChromecastClient::stopped, this, [this] { finish(QString()); });
            connect(m_cc, &ChromecastClient::finished, this, [this] { qInfo().noquote() << "Cast: played to the end"; emit finished(); });
            connect(m_cc, &ChromecastClient::progress, this, &CastService::deviceProgress);
        }
        const QString type = rs.asHls || hlsSource ? QStringLiteral("application/x-mpegurl")
                           : mime == QLatin1String("video/x-matroska") ? QStringLiteral("video/mp4")   // what it plays them as
                           : mime;
        m_cc->load(castUrl, m_title, type, m_live, m_live || m_remux ? 0 : start);
    } else {
        if (!m_live && !m_remux) m_dlna->seekWhenPlaying(start);
        m_dlna->load(castUrl, m_title, mime, m_live);
    }
}

void CastService::togglePause()
{
    if (m_state == QLatin1String("playing")) {
        if (m_cc) m_cc->pause();
        if (m_dlna) m_dlna->pause();
        setState(QStringLiteral("paused"));
    } else if (m_state == QLatin1String("paused")) {
        if (m_cc) m_cc->play();
        if (m_dlna) m_dlna->play();
        setState(QStringLiteral("playing"));
    }
}

void CastService::setProgress(double position, double duration)
{
    if (qFuzzyCompare(position + 1, m_position + 1) && qFuzzyCompare(duration + 1, m_duration + 1)) return;
    m_position = position;
    if (duration > 0) m_duration = duration;
    emit progressChanged();
}

void CastService::deviceProgress(double position, double duration)
{
    // A repackaged movie starts where it was sent from, and is as long as the video.
    if (m_remux) setProgress(m_remuxFrom + position, m_remuxDuration > 0 ? m_remuxDuration : 0);
    else setProgress(position, duration);
}

// A repackaged movie can't be jumped in by the TV (it only has what was
// sent): send it again from there.
void CastService::restartRemux(double seconds)
{
    QVariantMap s = m_castSource;
    s.insert(QStringLiteral("start"), seconds);
    m_castSource = s;
    m_remuxFrom = seconds;
    if (!m_path.isEmpty()) m_relay->remove(m_path);
    m_path.clear();
    setState(QStringLiteral("connecting"));
    serve(m_castUrl, s, m_remuxType.isEmpty() ? QStringLiteral("video/mp2t") : m_remuxType);
}

void CastService::seek(double seconds)
{
    if (!active() || m_live) return;
    seconds = qMax(0.0, m_duration > 0 ? qMin(seconds, m_duration - 5) : seconds);
    if (m_remux) {
        restartRemux(seconds);
        setProgress(seconds, m_duration);
        return;
    }
    if (m_cc) m_cc->seek(seconds);
    if (m_dlna) m_dlna->seek(seconds);
    setProgress(seconds, m_duration);   // shown at once; the TV confirms
}

void CastService::seekBy(double seconds) { seek(m_position + seconds); }

void CastService::stop()
{
    if (!active()) return;
    ++m_generation;
    if (m_cc) { m_cc->stopAndDelete(); m_cc = nullptr; }
    if (m_dlna) { m_dlna->stopAndDelete(); m_dlna = nullptr; }
    finish(QString());
}

void CastService::finish(const QString &problem)
{
    if (!active()) return;
    ++m_generation;
    if (!problem.isEmpty()) {
        qWarning().noquote() << "Cast:" << problem;   // shown with ended()
    } else {
        qInfo().noquote() << "Cast: stopped";
    }
    if (m_cc) { m_cc->deleteLater(); m_cc = nullptr; }
    if (m_dlna) { m_dlna->deleteLater(); m_dlna = nullptr; }
    m_relay->clear();
    m_path.clear();
    setState(QString());
    emit ended(problem);
}
