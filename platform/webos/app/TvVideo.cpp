#include "TvVideo.h"

#include "app/Languages.h"
#include "vod/SceneFinder.h"

#include "TvPlayer.h"
#ifdef RELAY_TV_SOFTVIDEO
#  include "TvSoftDecoder.h"
#  include "cast/CastRelay.h"
#  include <QHostAddress>
#endif

#include <QGuiApplication>
#include <QQuickWindow>
#include <QSGFlatColorMaterial>
#include <QSGGeometryNode>
#include <QSGSimpleTextureNode>
#include <QUrl>

namespace {
bool g_quitting = false;   // Relay is closing
// Writes "nothing here" (transparent black) over its area without blending,
// so the TV's video layer under Qt Quick's shows through. Marked opaque, it is
// drawn before the see-through parts of the screen and hides what's behind
// it, while anything drawn over the video (info bar, menus) still is.
class VideoHoleMaterial : public QSGFlatColorMaterial
{
public:
    VideoHoleMaterial()
    {
        setColor(Qt::transparent);
        setFlag(Blending, false);
    }
};

// What can be shown in Relay's log about an address: scheme and host only.
QString safeAddress(const QString &url)
{
    const QUrl u(url);
    return u.isValid() ? u.scheme() + QStringLiteral("://") + u.host() + QStringLiteral("/…") : QStringLiteral("(invalid)");
}

constexpr int kMaxReconnects = 4;

#ifdef RELAY_TV_SOFTVIDEO
// Tiles decoded by Relay read live channels through a relay of their own, as
// the TV's player does: it reconnects to the provider when a channel drops
// (some end every few seconds), and the tile's decoder doesn't notice.
CastRelay *softRelay()
{
    static CastRelay *relay = [] {
        auto *r = new CastRelay(QCoreApplication::instance());
        r->setListenAddress(QHostAddress::LocalHost);
        return r;
    }();
    return relay;
}
#endif
} // namespace

TvVideo::TvVideo(QQuickItem *parent) : QQuickItem(parent)
{
    setFlag(ItemHasContents, true);
    m_reconnectTimer.setSingleShot(true);
    connect(&m_reconnectTimer, &QTimer::timeout, this, &TvVideo::open);
    m_openTimer.setSingleShot(true);
    m_openTimer.setInterval(400);
    connect(&m_openTimer, &QTimer::timeout, this, &TvVideo::open);
    m_spotTimer.setSingleShot(true);
    m_spotTimer.setInterval(6000);
    connect(&m_spotTimer, &QTimer::timeout, this, [this] {
        if (!m_waitingForSpot || !owns()) return;
        // Never the opening instead: this copy isn't shown.
        qInfo().noquote() << "TV player: never got to the scene at" << int(m_clipFrom) << "s (at" << int(m_position) << "s)";
        m_waitingForSpot = false;
        m_refused = false;
        m_gaveUp = true;
        TvPlayer::instance()->unload();
        setBuffering(false);
        emit playbackError(tr("The preview didn't get to its scene."));
    });

    TvPlayer *p = TvPlayer::instance();
    // Another item took the TV's player (a preview, then a title's page): this one's picture is gone.
    connect(p, &TvPlayer::ownerLost, this, [this](QObject *previous) {
        if (previous != this || m_software) return;
        setShowVideo(false);
        setBuffering(false);
        if (m_playing) {
            setPlaying(false);
            if (m_clip) emit finished();
        }
    });
    connect(p, &TvPlayer::loaded, this, [this] { if (owns() && !m_waitingForSpot) setShowVideo(true); });
    connect(p, &TvPlayer::playing, this, [this] { if (owns()) onPlaying(); });
    connect(p, &TvPlayer::paused, this, [this] { if (owns()) setPaused(true); });
    connect(p, &TvPlayer::buffering, this, [this](bool on) { if (owns()) setBuffering(on); });
    connect(p, &TvPlayer::ended, this, [this] { if (owns()) onEnded(); });
    connect(p, &TvPlayer::streamDropped, this, [this] { if (owns()) emit streamDropped(); });
    connect(p, &TvPlayer::providerRefused, this, [this](int status) { if (owns()) m_httpStatus = status; });
    // A preview that failed because nothing answered: not this copy's fault.
    connect(p, &TvPlayer::providerSilent, this, [this] { if (owns() && m_clip) m_refused = false; });
    connect(p, &TvPlayer::failed, this, [this](const QString &m) { if (owns()) onFailed(m); });
    connect(p, &TvPlayer::positionChanged, this, [this](double s) {
        if (!owns() || !m_vod) return;
        if (m_waitingForSpot) {
            m_position = s;
            // A file starts at its nearest key frame: up to some seconds early.
            if (s >= m_clipFrom - 12 && s <= m_clipFrom + m_clipLength) reveal();
            return;
        }
        if (qAbs(s - m_position) < 0.25) return;
        m_position = s;
        emit positionChanged();
        if (m_clip && m_clipLength > 0 && m_playing && s >= m_clipFrom + m_clipLength) {
            stop();
            emit finished();
            return;
        }
        // Playing well past the length the TV gave: that length was wrong.
        if (m_duration > 0 && s > m_duration + 10) {
            qWarning().noquote() << "TV player: playing at" << int(s) << "s of a video it said was" << int(m_duration) << "s long; the length is unknown now";
            m_duration = 0;
            emit durationChanged();
            emit seekableChanged();
        }
    });
    connect(p, &TvPlayer::durationChanged, this, [this](double s) {
        if (!owns() || qFuzzyCompare(s, m_duration)) return;
        // The TV's player misreads some files' length (8.8 s for a 90-minute
        // MKV): taken as true, seeking went back to the start and the movie
        // was saved as watched. Under two minutes isn't a movie or an
        // episode; the catalogue's running time is used instead (QML).
        if (m_vod && s < 120) {
            qWarning().noquote() << "TV player: says the video is" << s << "s long; not believed";
            return;
        }
        m_duration = s;
        emit durationChanged();
        emit seekableChanged();
    });
    connect(p, &TvPlayer::audioLanguages, this, [this](const QStringList &languages) { if (owns()) m_audioLanguages = languages; });
    connect(p, &TvPlayer::videoInfo, this, [this](int w, int h, double fps, const QString &vc, const QString &ac) {
        if (!owns()) return;
        if (w > 0) m_videoW = w;
        if (h > 0) m_videoH = h;
        if (fps > 0) m_fps = fps;
        if (!vc.isEmpty()) m_vcodec = vc;
        if (!ac.isEmpty()) m_acodec = ac;
        emit videoInfoChanged();
    });

    // The TV's home screen, another app or input in front: let go of the
    // TV's video decoder (another app may need it), and pick up the same
    // channel or movie where it was when Relay is back.
    connect(qGuiApp, &QCoreApplication::aboutToQuit, this, [] { g_quitting = true; });
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive) resume();
        else release();
    });
}

TvVideo::~TvVideo()
{
    if (owns()) TvPlayer::instance()->unload();
#ifdef RELAY_TV_SOFTVIDEO
    if (m_clip) dropSoft();
    // Not waited for: a decoder stuck on its server held the screen when
    // Multi-view closed. (As Relay closes there's no later to finish in.)
    if (m_soft && !QCoreApplication::closingDown() && !g_quitting) m_soft->retire();
    else delete m_soft;   // stops its thread
    if (!m_softPath.isEmpty()) softRelay()->remove(m_softPath);
#endif
}

void TvVideo::setSoftware(bool on)
{
#ifndef RELAY_TV_SOFTVIDEO
    on = false;   // this build can't
#endif
    if (on == m_software) return;
    m_software = on;
    emit softwareChanged();
    if (m_url.isEmpty()) return;
    // The same channel again, the other way: from the TV's player to Relay's
    // decoder (another tile was selected) or back (this one was).
    m_reconnectTimer.stop();
    m_openTimer.stop();
    if (on && owns()) TvPlayer::instance()->unload();
#ifdef RELAY_TV_SOFTVIDEO
    if (!on && m_soft) { m_soft->retire(); m_soft = nullptr; }
    if (!on && !m_softPath.isEmpty()) { softRelay()->remove(m_softPath); m_softPath.clear(); }
#endif
    setShowVideo(false);
    m_everStarted = false;
    m_attempt = 0;
    setPlaying(false);
    open();
}

bool TvVideo::owns() const { return TvPlayer::instance()->owner() == this; }

// ---- what Relay asks for ----------------------------------------------------------------------

void TvVideo::play(const QString &url, const QString &userAgent, const QString &)
{
    m_userAgent = userAgent.isEmpty() ? m_defaultUserAgent : userAgent;
    start(url, false, 0);
}

void TvVideo::playVod(const QString &url, double startSeconds)
{
    m_userAgent = m_defaultUserAgent;
    start(url, true, startSeconds);
}

void TvVideo::playTrailer(const QString &video, const QString &)
{
    // A video file (from the provider): in a card it's decoded here, without
    // sound; full screen it plays on the TV's player.
    m_userAgent = m_defaultUserAgent;
    start(video, true, 0);
    m_clip = true;
}

void TvVideo::playPreview(const QVariantMap &p)
{
    stop();
    const QString url = p.value(QStringLiteral("url")).toString();
    const QString agent = p.value(QStringLiteral("userAgent")).toString();
    double from = p.value(QStringLiteral("from")).toDouble();
    const double hint = p.value(QStringLiteral("duration")).toDouble();
    const double length = qMax(5.0, p.value(QStringLiteral("length")).toDouble());
    const bool episode = p.value(QStringLiteral("episode")).toBool();
    // On the TV's player no scene is looked for first (another connection, and
    // slow): the first likely one, unless the length isn't known.
    if (!m_software && from < 0 && hint > 0) {
        const QVector<double> spots = SceneFinder::candidates(hint, episode);
        if (!spots.isEmpty()) from = spots.first();
    }
    auto begin = [=](double at) {
        m_userAgent = agent.isEmpty() ? m_defaultUserAgent : agent;
        start(url, true, qMax(0.0, at));
        m_clip = true;
        m_clipFrom = at;
        m_clipLength = length;
        m_clipHint = hint;
        m_clipEpisode = episode;
        emit previewOpening();
    };
    // Relay's decoder looks for the scene itself, on the one connection.
    if (m_software || from >= 0) { begin(from); return; }
    setBuffering(true);
    m_finding = SceneFinder::findAsync(this, url, agent.isEmpty() ? m_defaultUserAgent : agent, hint, episode, [=](double spot) {
        m_finding.reset();
        if (spot < 0) {
            setBuffering(false);
            emit playbackError(tr("No scene to show was found."));
            return;
        }
        emit previewSpot(spot);
        begin(spot);
    });
}

void TvVideo::stopFinding()
{
    if (m_finding) *m_finding = true;
    m_finding.reset();
}

// Relay's decoder for this item, without waiting for a clip's server to let go.
void TvVideo::dropSoft()
{
#ifdef RELAY_TV_SOFTVIDEO
    if (!m_soft) return;
    if (!m_clip) { m_soft->stop(); return; }
    m_soft->retire();
    m_soft = nullptr;
#endif
}

void TvVideo::start(const QString &url, bool vod, double startSeconds)
{
    m_reconnectTimer.stop();
    m_spotTimer.stop();
    m_waitingForSpot = false;
    m_refused = true;
    stopFinding();
    dropSoft();
    m_clip = false;
    m_clipLength = 0;
    m_url = url;
    m_httpStatus = 0;
    m_released = false;
    m_letGo = false;
    m_gaveUp = true;   // until it's opened, a failure belongs to what played before
    m_everStarted = false;
    m_attempt = 0;
    m_startSeconds = startSeconds;
    setVod(vod);
    m_position = vod ? startSeconds : 0;
    m_duration = 0;
    emit positionChanged();
    emit durationChanged();
    resetInfo();
    setReconnecting(false);
    // Changing channels quickly (holding CH, pressing it several times):
    // the TV's player takes a second or more to start each stream, so only
    // the channel the presses stop on is started. The first press starts
    // at once; the info bar follows every press meanwhile.
    const bool quick = !vod && m_lastStart.isValid() && m_lastStart.elapsed() < 800;
    m_lastStart.restart();
    if (quick) {
        setBuffering(true);
        m_openTimer.start(400);
        return;
    }
    // A moment later, not at once: an item just made (a multi-view tile) gets
    // all its settings first, such as which player it uses.
    m_openTimer.start(0);
}

void TvVideo::open()
{
    if (m_url.isEmpty()) return;
    m_gaveUp = false;
    setPlaying(false);
    setPaused(false);
    setBuffering(true);
    m_lastRect = QRect();
#ifdef RELAY_TV_SOFTVIDEO
    if (m_software) {
        if (!m_soft) {
            m_soft = new TvSoftDecoder;
            // What a decoder let go of (dropSoft()) still had to say is ignored.
            auto *soft = m_soft;
            connect(m_soft, &TvSoftDecoder::opened, this, [this, soft](int w, int h, double fps, const QString &codec) {
                if (soft != m_soft) return;
                m_videoW = w; m_videoH = h; m_fps = fps; m_vcodec = codec;
                emit videoInfoChanged();
            });
            connect(m_soft, &TvSoftDecoder::frameReady, this, [this, soft] {
                if (soft != m_soft) return;
                const QImage f = m_soft->takeFrame();
                if (f.isNull()) return;
                m_softFrame = f;
                m_softFrameNew = true;
                if (!m_playing) onPlaying();
                update();
            });
            connect(m_soft, &TvSoftDecoder::failed, this, [this, soft](const QString &m) {
                if (!m_software || soft != m_soft) return;
                dropSoft();
                onFailed(m);
            });
            connect(m_soft, &TvSoftDecoder::spotFound, this, [this, soft](double s) { if (soft == m_soft) emit previewSpot(s); });
            connect(m_soft, &TvSoftDecoder::ended, this, [this, soft] {
                if (soft != m_soft) return;
                stop();
                emit finished();
            });
        }
        m_softFrame = QImage();
        if (m_clip) {
            TvSoftDecoder::Clip clip;
            clip.on = true;
            clip.from = m_clipLength > 0 ? m_clipFrom : 0;
            clip.length = m_clipLength;
            clip.hint = m_clipHint;
            clip.episode = m_clipEpisode;
            m_soft->setCover(m_shape == QLatin1String("fill"));
            m_soft->setMaxFps(30);
            m_soft->setTargetSize(qBound(320, int(width()), 1280), qBound(180, int(height()), 720));
            m_soft->start(m_url, m_userAgent, 0, clip);
            return;
        }
        QString uri = m_url;
        const bool hls = QUrl(m_url).path().endsWith(QLatin1String(".m3u8"), Qt::CaseInsensitive);
        if (!m_vod && !hls) {   // movies (seeking) and HLS (FFmpeg follows it) go straight to the provider
            if (!m_softPath.isEmpty()) softRelay()->remove(m_softPath);
            CastRelay::Source source;
            source.url = m_url;
            source.userAgent = m_userAgent;
            source.contentType = QStringLiteral("video/mp2t");
            source.shareLive = true;
            m_softPath = softRelay()->add(source);
            if (!m_softPath.isEmpty()) uri = QStringLiteral("http://127.0.0.1:%1%2").arg(softRelay()->port()).arg(m_softPath);
        }
        m_soft->start(uri, m_userAgent, m_vod ? m_startSeconds : 0);
        return;
    }
#endif
    // Everything through Relay's stream relay, movies and episodes too: the
    // TV's player reconnects to a movie now and then, and asked straight at
    // the provider's stream server again it got a 509 (cut off after 20 to
    // 65 s). The relay starts each request from the playlist's address. A
    // movie the relay doesn't get going plays once more, directly.
    const bool direct = m_vod && m_attempt > 0;
    // A preview: not more than is shown, though the TV's player would like to.
    const bool clipAt = m_clip && m_clipLength > 0 && m_clipFrom > 1;
    m_waitingForSpot = clipAt;
    TvPlayer::instance()->load(this, m_url, m_userAgent, m_vod, direct, m_clip && m_clipLength > 0 ? m_clipHint > 60 ? m_clipHint : 5400 : 0,
                               clipAt ? m_clipFrom : 0);
    trackGeometry();
    applyVolume();
}

void TvVideo::stop()
{
    m_reconnectTimer.stop();
    m_openTimer.stop();
    m_spotTimer.stop();
    m_waitingForSpot = false;
    stopFinding();
    m_url.clear();
    m_released = false;
    m_letGo = false;
    if (owns()) TvPlayer::instance()->unload();
    dropSoft();
    m_clip = false;
    m_clipLength = 0;
#ifdef RELAY_TV_SOFTVIDEO
    if (!m_softPath.isEmpty()) { softRelay()->remove(m_softPath); m_softPath.clear(); }
    m_softFrame = QImage();
#endif
    setShowVideo(false);
    setPlaying(false);
    setBuffering(false);
    setPaused(false);
    setReconnecting(false);
    setVod(false);
    resetInfo();
}

void TvVideo::togglePause()
{
    if (!owns() || !m_playing) return;
    if (m_paused) {
        TvPlayer::instance()->play();
        setPaused(false);
    } else {
        TvPlayer::instance()->pause();
        setPaused(true);
    }
}

void TvVideo::seek(double seconds, bool relative)
{
    if (!owns() || !m_vod) return;
    double target = relative ? m_position + seconds : seconds;
    if (m_duration > 0) target = qBound(0.0, target, qMax(0.0, m_duration - 1));
    m_position = qMax(0.0, target);
    emit positionChanged();
    TvPlayer::instance()->seek(m_position);
}

// Sound tracks, subtitles and pausing live TV come with later work on the TV.
QVariantList TvVideo::tracks(const QString &) const { return {}; }
int TvVideo::trackInLanguage(const QString &type, const QString &code) const
{
    if (type != QLatin1String("audio") || code.isEmpty()) return -1;
    for (int i = 0; i < m_audioLanguages.size(); ++i)
        if (Languages::matches(code, m_audioLanguages.at(i), QString())) return i;
    return -1;
}
void TvVideo::setTrack(const QString &, int) {}
void TvVideo::seekLive(double) {}
void TvVideo::goLive() {}

// ---- what the TV's player says ----------------------------------------------------------------

void TvVideo::onPlaying()
{
    if (m_waitingForSpot) {   // playing, but not shown until it's at the scene
        // The jump there can take as long again as opening did: its own wait,
        // and the page's wait for this copy starts over (emit previewOpening).
        if (!m_spotTimer.isActive()) { m_spotTimer.start(); emit previewOpening(); }
        return;
    }
    setShowVideo(true);
    setBuffering(false);
    setPaused(false);
    setReconnecting(false);
    const bool first = !m_playing;
    setPlaying(true);
    if (!first) return;
    m_attempt = 0;
    if (!m_everStarted) {
        m_everStarted = true;
        emit playbackStarted();
        if (m_vod && !m_clip && m_startSeconds > 1 && owns()) TvPlayer::instance()->seek(m_startSeconds);   // Continue watching
    }
}

void TvVideo::reveal()
{
    m_waitingForSpot = false;
    m_spotTimer.stop();
    qInfo().noquote() << "TV player: at the scene," << int(m_position) << "s";
    emit positionChanged();
    applyVolume();
    onPlaying();
}

void TvVideo::onEnded()
{
    // The TV's player also reports the end of a stream that had already
    // failed (30 s after a provider's 509, say). That isn't the movie
    // finishing: taken as one, it was saved as watched and left the movie
    // while Relay was offering other sources.
    if (!m_playing) {
        qInfo().noquote() << "TV player: ignoring the end of a stream that had already stopped";
        return;
    }
    if (m_vod) {
        qInfo().noquote() << "TV player: the movie or episode finished";
        setPlaying(false);
        emit finished();
        return;
    }
    onFailed(tr("The channel stopped sending."));
}

void TvVideo::onFailed(const QString &message)
{
    qWarning().noquote() << (m_software ? "Tile:" : "TV player:") << message;
    if (m_playing && !m_clip && !m_software) emit streamDropped();
    // The TV's player reports one failure twice ("server error", then
    // "Network Error"). With a retry already waiting, the second report is
    // the same failure: taken as the retry failing, it showed the error and
    // the source chooser over the movie the retry then played.
    if (m_reconnectTimer.isActive()) return;
    // Already told: told again, the chooser opened over the movie that was
    // carrying on from another source.
    if (m_gaveUp) return;
    // A live channel that played drops now and then: open it again a few
    // times, waiting longer each time. One that never started gets a single
    // quick second try before the error shows; a movie that never started,
    // one more try straight from the provider.
    const int limit = m_clip ? 0 : m_vod ? (m_everStarted ? 0 : 1) : (m_everStarted ? kMaxReconnects : 1);
    if (!m_url.isEmpty() && m_attempt < limit) {
        ++m_attempt;
        setReconnecting(m_everStarted);
        setBuffering(true);
        m_reconnectTimer.start(1000 * m_attempt);
        qInfo().noquote() << (m_software ? "Tile: trying" : "TV player: trying") << safeAddress(m_url) << "again (" << m_attempt << "of" << limit << ")";
        return;
    }
    m_gaveUp = true;
    setReconnecting(false);
    setBuffering(false);
    setPlaying(false);
    setShowVideo(false);
    emit playbackError(message);
}

void TvVideo::reconnect() { open(); }

// ---- background ---------------------------------------------------------------------------------

void TvVideo::release()
{
    if (m_url.isEmpty() || m_released) return;
    if (m_clip) {   // not worth coming back to
        stop();
        emit finished();
        return;
    }
    m_released = true;
    m_reconnectTimer.stop();
    m_openTimer.stop();
    if (m_vod) m_startSeconds = m_position;
    qInfo().noquote() << "TV player: Relay is in the background; the video is let go";
    if (owns()) TvPlayer::instance()->unload();
#ifdef RELAY_TV_SOFTVIDEO
    if (m_soft) m_soft->stop();
#endif
    setShowVideo(false);
}

void TvVideo::resume()
{
    if (!m_released || m_letGo) return;
    m_released = false;
    qInfo().noquote() << "TV player: Relay is back; playing" << safeAddress(m_url) << "again";
    m_everStarted = false;   // a movie starts again where it was (m_startSeconds)
    m_attempt = 0;
    setPlaying(false);
    open();
}

void TvVideo::letGo()
{
    if (m_vod) return;
    release();
    m_letGo = m_released;
    if (!m_letGo) return;
    setPlaying(false);
    setBuffering(false);
    setReconnecting(false);
}

void TvVideo::pickUp()
{
    if (!m_letGo) return;
    m_letGo = false;
    if (qGuiApp->applicationState() == Qt::ApplicationActive) resume();   // else when Relay is back in front
}

// ---- picture ------------------------------------------------------------------------------------

void TvVideo::itemChange(ItemChange change, const ItemChangeData &data)
{
    QQuickItem::itemChange(change, data);
    if (change == ItemSceneChange && data.window)
        // Each frame: the item can move with what holds it (the guide's small picture).
        connect(data.window, &QQuickWindow::afterAnimating, this, &TvVideo::trackGeometry, Qt::UniqueConnection);
}

void TvVideo::trackGeometry()
{
    if (m_software || !owns() || width() <= 0 || height() <= 0) return;
    const QRect screen(0, 0, 1920, 1080);
    // The TV places its video in screen pixels; at another Interface size Qt's are bigger or smaller.
    const qreal dpr = window() ? window()->effectiveDevicePixelRatio() : 1.0;
    const QRectF at = mapRectToScene(QRectF(0, 0, width(), height()));
    const QRect whole = QRectF(at.topLeft() * dpr, at.size() * dpr).toAlignedRect();
    const QRect rect = whole & screen;
    QRect source = screen;
    if (m_clip && m_shape == QLatin1String("fill") && !rect.isEmpty()) {
        // A card the picture fills: the middle of the 16:9 picture, cropped to the card's shape,
        // and the part of that which is on the screen when the card is partly off it.
        const qreal card = qreal(whole.width()) / qMax(1, whole.height());
        const qreal wide = 1920.0 / 1080.0;
        const QSizeF part = card < wide ? QSizeF(1080.0 * card, 1080.0) : QSizeF(1920.0, 1920.0 / card);
        const QRectF full((1920.0 - part.width()) / 2, (1080.0 - part.height()) / 2, part.width(), part.height());
        const qreal fx = qreal(rect.x() - whole.x()) / whole.width(), fy = qreal(rect.y() - whole.y()) / whole.height();
        const qreal fw = qreal(rect.width()) / whole.width(), fh = qreal(rect.height()) / whole.height();
        source = QRectF(full.x() + fx * full.width(), full.y() + fy * full.height(), fw * full.width(), fh * full.height()).toAlignedRect() & screen;
        if (source.isEmpty()) source = screen;
    }
    if (rect == m_lastRect && source == m_lastSource) return;
    if (rect.isEmpty()) return;
    m_lastRect = rect;
    m_lastSource = source;
    TvPlayer::instance()->setVideoRect(rect, source);
}

void TvVideo::setShowVideo(bool on)
{
    if (on == m_showVideo) return;
    m_showVideo = on;
    update();
}

QSGNode *TvVideo::updatePaintNode(QSGNode *old, UpdatePaintNodeData *)
{
    if (!m_showVideo || width() <= 0 || height() <= 0) {
        delete old;
        return nullptr;
    }
    // A node of the other kind (software <-> the TV's player): start again.
    if (old && m_textureNode != m_software) { delete old; old = nullptr; }
    m_textureNode = m_software;
#ifdef RELAY_TV_SOFTVIDEO
    if (m_software) {
        // Relay's own picture, fitted in the item keeping its shape.
        if (m_soft) {
            const qreal dpr = window() ? window()->effectiveDevicePixelRatio() : 1.0;
            if (m_clip) m_soft->setTargetSize(qBound(320, int(width() * dpr), 1280), qBound(180, int(height() * dpr), 720));
            else m_soft->setTargetSize(int(width() * dpr), int(height() * dpr));
        }
        auto *tex = static_cast<QSGSimpleTextureNode *>(old);
        if (!tex) {
            if (m_softFrame.isNull()) return nullptr;
            tex = new QSGSimpleTextureNode;
            tex->setOwnsTexture(true);
            tex->setFiltering(QSGTexture::Linear);
            m_softFrameNew = true;
        }
        if (m_softFrameNew && !m_softFrame.isNull()) {
            tex->setTexture(window()->createTextureFromImage(m_softFrame));
            m_softFrameNew = false;
        }
        const QSizeF src = m_softFrame.isNull() ? tex->texture()->textureSize() : QSizeF(m_softFrame.size());
        if (m_clip && m_shape == QLatin1String("fill")) {   // covers the item, the middle of it
            const qreal c = qMin(src.width() / width(), src.height() / height());
            const QSizeF part(width() * c, height() * c);
            tex->setSourceRect(QRectF((src.width() - part.width()) / 2, (src.height() - part.height()) / 2, part.width(), part.height()));
            tex->setRect(QRectF(0, 0, width(), height()));
            return tex;
        }
        tex->setSourceRect(QRectF(QPointF(0, 0), src));
        const qreal s = qMin(width() / src.width(), height() / src.height());
        const QSizeF fit = src * s;
        tex->setRect(QRectF((width() - fit.width()) / 2, (height() - fit.height()) / 2, fit.width(), fit.height()));
        return tex;
    }
#endif
    auto *node = static_cast<QSGGeometryNode *>(old);
    if (!node) {
        node = new QSGGeometryNode;
        node->setGeometry(new QSGGeometry(QSGGeometry::defaultAttributes_Point2D(), 4));
        node->setFlag(QSGNode::OwnsGeometry);
        node->setMaterial(new VideoHoleMaterial);
        node->setFlag(QSGNode::OwnsMaterial);
    }
    QSGGeometry::updateRectGeometry(node->geometry(), QRectF(0, 0, width(), height()));
    node->markDirty(QSGNode::DirtyGeometry);
    return node;
}

// ---- small state changes ------------------------------------------------------------------------

void TvVideo::setBuffering(bool b) { if (b != m_buffering) { m_buffering = b; emit bufferingChanged(); } }
void TvVideo::setPlaying(bool p) { if (p != m_playing) { m_playing = p; emit playingChanged(); } }
void TvVideo::setPaused(bool p) { if (p != m_paused) { m_paused = p; emit pausedChanged(); } }
void TvVideo::setReconnecting(bool r) { if (r != m_reconnecting) { m_reconnecting = r; emit reconnectingChanged(); } }

void TvVideo::setVod(bool v)
{
    if (v == m_vod) return;
    m_vod = v;
    emit vodChanged();
    emit seekableChanged();
}

void TvVideo::resetInfo()
{
    m_videoW = m_videoH = 0;
    m_audioLanguages.clear();
    m_fps = 0;
    m_vcodec.clear();
    m_acodec.clear();
    emit videoInfoChanged();
}

void TvVideo::applyVolume()
{
    if (owns()) TvPlayer::instance()->setVolume(m_muted || m_waitingForSpot ? 0 : m_volume);
}

void TvVideo::setMuted(bool m)
{
    if (m == m_muted) return;
    m_muted = m;
    emit mutedChanged();
    applyVolume();
}

void TvVideo::setVolume(int v)
{
    v = qBound(0, v, 100);
    if (v == m_volume) return;
    m_volume = v;
    emit volumeChanged();
    applyVolume();
}

void TvVideo::setTimeshiftMb(int mb)
{
    if (mb == m_timeshiftMb) return;
    m_timeshiftMb = mb;
    emit timeshiftMbChanged();
}

void TvVideo::setPictureShape(const QString &shape)
{
    if (shape == m_shape) return;
    m_shape = shape;
    emit pictureChanged();
}

void TvVideo::setDeinterlace(const QString &mode)
{
    if (mode == m_deinterlace) return;
    m_deinterlace = mode;
    emit pictureChanged();
}

void TvVideo::setAudioDelayMs(int ms)
{
    if (ms == m_audioDelayMs) return;
    m_audioDelayMs = ms;
    emit pictureChanged();
}

void TvVideo::setSpeed(double speed)
{
    if (qFuzzyCompare(speed, m_speed)) return;
    m_speed = speed;
    emit speedChanged();
}

void TvVideo::setPreferredAudio(const QString &code)
{
    if (code == m_prefAudio) return;
    m_prefAudio = code;
    emit pictureChanged();
}

void TvVideo::setPreferredSubtitles(const QString &code)
{
    if (code == m_prefSubs) return;
    m_prefSubs = code;
    emit pictureChanged();
}
