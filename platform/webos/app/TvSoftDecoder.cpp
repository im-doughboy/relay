#include "TvSoftDecoder.h"

#include "vod/SceneFinder.h"

#include <QElapsedTimer>
#include <QList>
#include <QMutexLocker>
#include <QThread>
#include <QUrl>
#include <QtDebug>

#include <chrono>
#include <cmath>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

namespace {
QString safeAddress(const QString &url)
{
    const QUrl u(url);
    return u.isValid() ? u.scheme() + QStringLiteral("://") + u.host() + QStringLiteral("/…") : QStringLiteral("(invalid)");
}

// Tiles decoding right now, in the order they started. The TV's processor
// decodes every picture of the first two; with more, each tile skips the
// pictures no others depend on (it keeps moving, a little less smoothly).
QMutex g_activeMutex;
QList<const void *> g_active;
constexpr int kMoving = 2;

const char *skipName(AVDiscard d)
{
    return d == AVDISCARD_NONREF ? "skipping some pictures" : "every picture";
}
} // namespace

TvSoftDecoder::TvSoftDecoder(QObject *parent) : QObject(parent) {}

TvSoftDecoder::~TvSoftDecoder() { stop(); }

void TvSoftDecoder::start(const QString &url, const QString &userAgent, double startSeconds, const Clip &clip)
{
    stop();
    m_stop = false;
    {
        QMutexLocker lock(&m_mutex);
        m_frame = QImage();
    }
    m_thread = std::thread(&TvSoftDecoder::run, this, url, userAgent, startSeconds, clip);
}

void TvSoftDecoder::stop()
{
    m_stop = true;
    if (m_thread.joinable()) m_thread.join();
}

void TvSoftDecoder::retire()
{
    m_stop = true;
    disconnect();
    std::thread([this] {
        if (m_thread.joinable()) m_thread.join();
        deleteLater();   // on its own thread
    }).detach();
}

QImage TvSoftDecoder::takeFrame()
{
    QMutexLocker lock(&m_mutex);
    QImage f = m_frame;
    m_frame = QImage();
    return f;
}

int TvSoftDecoder::interrupted(void *self)
{
    return static_cast<TvSoftDecoder *>(self)->m_stop.load() ? 1 : 0;
}

void TvSoftDecoder::run(QString url, QString userAgent, double startSeconds, Clip clip)
{
    av_log_set_level(AV_LOG_QUIET);   // its own messages hold addresses, logins and all
    QThread::currentThread()->setObjectName(QStringLiteral("tile decoder"));
    {
        QMutexLocker lock(&g_activeMutex);
        g_active.append(this);
    }
    struct Leave {
        const void *who;
        ~Leave() { QMutexLocker lock(&g_activeMutex); g_active.removeAll(who); }
    } leave{this};
    bool crowded;
    {
        QMutexLocker lock(&g_activeMutex);
        crowded = g_active.size() > kMoving;
        qInfo().noquote() << "Tile: decoder" << g_active.indexOf(this) + 1 << "of" << g_active.size();
    }
    const QByteArray address = url.toUtf8();
    AVFormatContext *fmt = nullptr;
    int r = -1;
    // A channel just added to the relay can refuse the first request while the
    // relay connects to the provider: a few quick tries before giving up.
    for (int attempt = 0; attempt < (clip.on ? 1 : 4) && !m_stop; ++attempt) {
        if (attempt > 0) std::this_thread::sleep_for(std::chrono::milliseconds(600));
        fmt = avformat_alloc_context();
        fmt->interrupt_callback = {&TvSoftDecoder::interrupted, this};
        AVDictionary *opts = nullptr;
        if (!userAgent.isEmpty()) av_dict_set(&opts, "user_agent", userAgent.toUtf8().constData(), 0);
        av_dict_set(&opts, "rw_timeout", "10000000", 0);        // 10 s without data: stopped
        if (clip.on) av_dict_set(&opts, "recv_buffer_size", "393216", 0);   // little waiting beyond what's shown
        av_dict_set(&opts, "probesize", clip.on ? "500000" : "1000000", 0);          // start quickly
        av_dict_set(&opts, "analyzeduration", clip.on ? "500000" : "1500000", 0);
        r = avformat_open_input(&fmt, address.constData(), nullptr, &opts);   // frees fmt when it fails
        av_dict_free(&opts);
        if (r >= 0) break;
    }
    if (r < 0) {
        if (!m_stop) emit failed(tr("The channel didn't open."));
        return;
    }

    AVCodecContext *ctx = nullptr;
    SwsContext *sws = nullptr;
    AVPacket *pkt = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    auto cleanup = [&] {
        sws_freeContext(sws);
        av_frame_free(&frame);
        av_packet_free(&pkt);
        avcodec_free_context(&ctx);
        avformat_close_input(&fmt);
    };

    const AVCodec *codec = nullptr;
    int vs = -1;
    if (avformat_find_stream_info(fmt, nullptr) >= 0)
        vs = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
    if (vs < 0 || !codec) {
        if (!m_stop) emit failed(tr("Relay can't show this channel in a small picture on the TV."));
        cleanup();
        return;
    }
    for (unsigned i = 0; i < fmt->nb_streams; ++i)
        if (int(i) != vs) fmt->streams[i]->discard = AVDISCARD_ALL;   // no sound: only the picture is read
    AVStream *stream = fmt->streams[vs];

    bool there = false;    // the file is at the scene already
    if (clip.on) {
        // More than the TV's processor decodes smoothly.
        if (stream->codecpar->width > 1920) {
            qInfo().noquote() << "Tile: a clip" << stream->codecpar->width << "pixels wide isn't decoded here";
            if (!m_stop) emit failed(tr("Relay can't show this channel in a small picture on the TV."));
            cleanup();
            return;
        }
        if (clip.from < 0) {
            clip.from = SceneFinder::find(fmt, vs, clip.hint, clip.episode, m_stop, &there);
            if (clip.from < 0) {
                if (!m_stop) emit failed(tr("No scene to show was found."));
                cleanup();
                return;
            }
            emit spotFound(clip.from);
        }
        startSeconds = there ? 0 : clip.from;
    }

    ctx = avcodec_alloc_context3(codec);
    avcodec_parameters_to_context(ctx, stream->codecpar);
    // Two of the TV's four cores; the rest stay with Relay and the TV. Faster,
    // slightly softer pictures: no deblocking (too small to see in a tile).
    ctx->thread_count = crowded ? 2 : 3;   // alone: three of the four cores
    ctx->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
    ctx->skip_loop_filter = AVDISCARD_ALL;
    ctx->flags2 |= AV_CODEC_FLAG2_FAST;
    if (avcodec_open2(ctx, codec, nullptr) < 0) {
        if (!m_stop) emit failed(tr("Relay can't show this channel in a small picture on the TV."));
        cleanup();
        return;
    }
    if (startSeconds > 1) {
        if (clip.on) SceneFinder::seekTo(fmt, startSeconds, clip.hint);
        else av_seek_frame(fmt, -1, int64_t(startSeconds * AV_TIME_BASE), AVSEEK_FLAG_BACKWARD);
    }

    const double fps = av_q2d(av_guess_frame_rate(fmt, stream, nullptr));
    qInfo().noquote() << "Tile: decoding" << safeAddress(url) << "on the TV's processor ·" << codec->name
                      << ctx->width << "x" << ctx->height << "at" << fps << "fps";
    emit opened(ctx->width, ctx->height, fps, QString::fromLatin1(codec->name));
    if (crowded) qInfo().noquote() << "Tile: more than" << kMoving << "tiles decoding; skipping some pictures";
    // Each picture is shown at its own time, half a second after it arrives:
    // the channel comes in bursts, and shown as soon as decoded the pictures
    // came in clumps (judder). The tile has no sound, so the delay is unseen.
    const qint64 kDelayMs = clip.on ? 150 : 500;   // a file comes as fast as it's read
    QElapsedTimer showClock;        // never restarted
    showClock.start();
    double anchorPts = NAN;         // this picture time…
    qint64 anchorMs = 0;            // …is due at this showClock time (before the delay)

    const double tb = av_q2d(stream->time_base);
    qint64 lastShownMs = -1000;
    AVDiscard least = crowded ? AVDISCARD_NONREF : AVDISCARD_DEFAULT;   // never decodes more than this
    AVDiscard skip = least;
    ctx->skip_frame = skip;
    // Every 10 s: how it keeps up (for measuring on the TV).
    QElapsedTimer statsClock;
    statsClock.start();
    int decoded = 0, shown = 0;
    double worstLag = 0;

    double clipStart = NAN;
    bool clipKey = !clip.on;        // a clip starts on a key frame
    QElapsedTimer readClock;
    bool catchingUp = false, caughtUp = false;
    while (!m_stop) {
        readClock.restart();
        r = av_read_frame(fmt, pkt);
        // It had to wait for the channel: decoding keeps up (late pictures
        // after that are the channel's pause, not the decoder's).
        const bool readWaited = readClock.elapsed() > 30;
        if (readWaited) caughtUp = true;
        if (r < 0) {
            if (m_stop) break;
            if (clip.on && r == AVERROR_EOF) emit ended();
            else emit failed(tr("The channel stopped sending."));
            break;
        }
        if (pkt->stream_index != vs) { av_packet_unref(pkt); continue; }
        if (!clipKey) {
            if (!(pkt->flags & AV_PKT_FLAG_KEY)) { av_packet_unref(pkt); continue; }
            clipKey = true;
        }
        // Tiles opened or closed: decode every picture again, or fewer.
        bool nowCrowded;
        {
            QMutexLocker lock(&g_activeMutex);
            nowCrowded = g_active.size() > kMoving;
        }
        if (nowCrowded != crowded) {
            crowded = nowCrowded;
            least = crowded ? AVDISCARD_NONREF : AVDISCARD_DEFAULT;
            if (skip < least || !crowded) { skip = least; ctx->skip_frame = skip; }
        }
        // Far behind: read through to the live point without decoding, and
        // carry on from the next key frame there (a jump, not a freeze).
        if (catchingUp) {
            if (!caughtUp || !(pkt->flags & AV_PKT_FLAG_KEY)) { av_packet_unref(pkt); continue; }
            catchingUp = false;
            avcodec_flush_buffers(ctx);
            anchorPts = NAN;
            qInfo().noquote() << "Tile: caught up with the channel";
        }
        r = avcodec_send_packet(ctx, pkt);
        av_packet_unref(pkt);
        if (r < 0 && r != AVERROR(EAGAIN)) continue;   // a damaged packet: carry on
        while (!m_stop && avcodec_receive_frame(ctx, frame) == 0) {
            ++decoded;
            const int64_t ts = frame->best_effort_timestamp;
            const double pts = ts == AV_NOPTS_VALUE ? NAN : ts * tb;
            if (clip.on && clip.length > 0 && !std::isnan(pts)) {
                if (std::isnan(clipStart)) clipStart = pts;
                if (pts - clipStart >= clip.length) {
                    if (!m_stop) emit ended();
                    m_stop = true;
                    break;
                }
            }
            double lag = 0;   // seconds past this picture's time
            if (!std::isnan(pts)) {
                const qint64 nowMs = showClock.elapsed();
                if (std::isnan(anchorPts) || std::fabs((pts - anchorPts) - (nowMs - anchorMs) / 1000.0) > 10) {
                    anchorPts = pts;     // the start, or the stream's clock jumped
                    anchorMs = nowMs;
                }
                const qint64 due = anchorMs + qint64((pts - anchorPts) * 1000) + kDelayMs;
                lag = (nowMs - due) / 1000.0;
                // Late because the channel paused (the provider reconnecting):
                // carry on from here rather than counting the pause as behind.
                if (lag > 0.05 && readWaited) {
                    anchorMs += qint64(lag * 1000);
                    lag = 0;
                }
                // Early: wait for its time, so pictures come evenly.
                if (lag < -0.002) std::this_thread::sleep_for(std::chrono::milliseconds(qint64(qMin(-lag, 1.0) * 1000)));
                if (m_stop) break;
            }
            worstLag = qMax(worstLag, lag);
            // Falling behind: decode less, until it has caught up again.
            if (lag > 3 && clip.on) { anchorPts = NAN; lag = 0; }   // a clip just carries on
            if (lag > 3 && !catchingUp) {
                qInfo().noquote() << "Tile:" << QString::number(lag, 'f', 1) << "s behind; jumping to the live point";
                catchingUp = true;
                caughtUp = false;   // until a read has to wait for the channel
                break;
            }
            AVDiscard want = lag > 1.5 ? AVDISCARD_NONREF : lag < 0.3 ? AVDISCARD_DEFAULT : skip;
            if (want < least) want = least;
            if (want != skip) {
                qInfo().noquote() << "Tile:" << QString::number(lag, 'f', 1) << "s behind;" << skipName(want);
                skip = want;
                ctx->skip_frame = skip;
            }

            // A little late: skip showing it (the next is due soon). More tiles: at most 30 a second.
            if (lag > 0.1) continue;
            const int maxFps = qMax(1, crowded ? qMin(30, m_maxFps.load()) : m_maxFps.load());
            const qint64 now = showClock.elapsed();
            if (now - lastShownMs < 1000 / maxFps - 3) continue;
            lastShownMs = now;

            // Fit the tile, keeping the picture's shape, never larger than the source.
            const int tw = qMax(16, m_targetW.load()), th = qMax(16, m_targetH.load());
            const double sar = frame->sample_aspect_ratio.num > 0 ? av_q2d(frame->sample_aspect_ratio) : 1.0;
            const double srcW = frame->width * sar, srcH = frame->height;
            const double scale = qMin(1.0, m_cover ? qMax(tw / srcW, th / srcH) : qMin(tw / srcW, th / srcH));
            const int w = qMax(2, int(srcW * scale) & ~1), h = qMax(2, int(srcH * scale) & ~1);
            sws = sws_getCachedContext(sws, frame->width, frame->height, AVPixelFormat(frame->format),
                                       w, h, AV_PIX_FMT_RGBA, SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);
            if (!sws) continue;
            QImage img(w, h, QImage::Format_RGBA8888);
            uint8_t *dst[4] = {img.bits(), nullptr, nullptr, nullptr};
            int dstStride[4] = {int(img.bytesPerLine()), 0, 0, 0};
            sws_scale(sws, frame->data, frame->linesize, 0, frame->height, dst, dstStride);
            {
                QMutexLocker lock(&m_mutex);
                m_frame = img;
            }
            ++shown;
            emit frameReady();
        }
        if (statsClock.elapsed() >= 10000) {
            const double secs = statsClock.elapsed() / 1000.0;
            qInfo().noquote() << "Tile:" << QString::number(decoded / secs, 'f', 1) << "pictures decoded a second,"
                              << QString::number(shown / secs, 'f', 1) << "shown ·" << skipName(skip)
                              << "· at most" << QString::number(worstLag, 'f', 1) << "s behind";
            statsClock.restart();
            decoded = shown = 0;
            worstLag = 0;
        }
    }
    cleanup();
}
