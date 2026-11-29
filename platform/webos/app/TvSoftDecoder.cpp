#include "TvSoftDecoder.h"

#include <QElapsedTimer>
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

const char *skipName(AVDiscard d)
{
    return d == AVDISCARD_NONKEY ? "key frames only" : d == AVDISCARD_NONREF ? "skipping some pictures" : "every picture";
}
} // namespace

TvSoftDecoder::TvSoftDecoder(QObject *parent) : QObject(parent) {}

TvSoftDecoder::~TvSoftDecoder() { stop(); }

void TvSoftDecoder::start(const QString &url, const QString &userAgent, double startSeconds)
{
    stop();
    m_stop = false;
    {
        QMutexLocker lock(&m_mutex);
        m_frame = QImage();
    }
    m_thread = std::thread(&TvSoftDecoder::run, this, url, userAgent, startSeconds);
}

void TvSoftDecoder::stop()
{
    m_stop = true;
    if (m_thread.joinable()) m_thread.join();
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

void TvSoftDecoder::run(QString url, QString userAgent, double startSeconds)
{
    QThread::currentThread()->setObjectName(QStringLiteral("tile decoder"));
    AVFormatContext *fmt = avformat_alloc_context();
    fmt->interrupt_callback = {&TvSoftDecoder::interrupted, this};
    AVDictionary *opts = nullptr;
    if (!userAgent.isEmpty()) av_dict_set(&opts, "user_agent", userAgent.toUtf8().constData(), 0);
    av_dict_set(&opts, "rw_timeout", "10000000", 0);        // 10 s without data: stopped
    av_dict_set(&opts, "probesize", "1000000", 0);          // start quickly
    av_dict_set(&opts, "analyzeduration", "1500000", 0);
    const QByteArray address = url.toUtf8();
    int r = avformat_open_input(&fmt, address.constData(), nullptr, &opts);
    av_dict_free(&opts);
    if (r < 0) {
        if (!m_stop) emit failed(tr("The channel didn't open."));
        return;   // avformat_open_input frees fmt on failure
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

    ctx = avcodec_alloc_context3(codec);
    avcodec_parameters_to_context(ctx, stream->codecpar);
    // Two of the TV's four cores; the rest stay with Relay and the TV. Faster,
    // slightly softer pictures: no deblocking (too small to see in a tile).
    ctx->thread_count = 2;
    ctx->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
    ctx->skip_loop_filter = AVDISCARD_ALL;
    ctx->flags2 |= AV_CODEC_FLAG2_FAST;
    if (avcodec_open2(ctx, codec, nullptr) < 0) {
        if (!m_stop) emit failed(tr("Relay can't show this channel in a small picture on the TV."));
        cleanup();
        return;
    }
    if (startSeconds > 1)
        av_seek_frame(fmt, -1, int64_t(startSeconds * AV_TIME_BASE), AVSEEK_FLAG_BACKWARD);

    const double fps = av_q2d(av_guess_frame_rate(fmt, stream, nullptr));
    qInfo().noquote() << "Tile: decoding" << safeAddress(url) << "on the TV's processor ·" << codec->name
                      << ctx->width << "x" << ctx->height << "at" << fps << "fps";
    emit opened(ctx->width, ctx->height, fps, QString::fromLatin1(codec->name));

    const double tb = av_q2d(stream->time_base);
    QElapsedTimer clock;            // wall time since the first picture
    double firstPts = NAN;
    qint64 lastShownMs = -1000;
    AVDiscard skip = AVDISCARD_DEFAULT;
    // Every 10 s: how it keeps up (for measuring on the TV).
    QElapsedTimer statsClock;
    statsClock.start();
    int decoded = 0, shown = 0;
    double worstLag = 0;

    QElapsedTimer readClock;
    while (!m_stop) {
        readClock.restart();
        r = av_read_frame(fmt, pkt);
        // It had to wait for the channel: decoding keeps up. Count from here
        // (after a gap, the time it waited isn't time it's behind).
        if (readClock.elapsed() > 30) firstPts = NAN;
        if (r < 0) {
            if (!m_stop) emit failed(tr("The channel stopped sending."));
            break;
        }
        if (pkt->stream_index != vs) { av_packet_unref(pkt); continue; }
        r = avcodec_send_packet(ctx, pkt);
        av_packet_unref(pkt);
        if (r < 0 && r != AVERROR(EAGAIN)) continue;   // a damaged packet: carry on
        while (!m_stop && avcodec_receive_frame(ctx, frame) == 0) {
            ++decoded;
            const int64_t ts = frame->best_effort_timestamp;
            const double pts = ts == AV_NOPTS_VALUE ? NAN : ts * tb;
            double lag = 0;
            if (!std::isnan(pts)) {
                if (std::isnan(firstPts) || std::fabs(pts - firstPts - clock.elapsed() / 1000.0) > 10) {
                    firstPts = pts;      // the start, or the stream's clock jumped
                    clock.restart();
                }
                lag = clock.elapsed() / 1000.0 - (pts - firstPts);   // > 0: behind the channel
                // Ahead (a movie read from a file, or a burst at the start): wait for its time.
                if (lag < -0.02) std::this_thread::sleep_for(std::chrono::milliseconds(int(qMin(-lag, 0.5) * 1000)));
            }
            worstLag = qMax(worstLag, lag);
            // Falling behind: decode less, until it has caught up again.
            const AVDiscard want = lag > 4 ? AVDISCARD_NONKEY : lag > 1.5 ? AVDISCARD_NONREF : lag < 0.3 ? AVDISCARD_DEFAULT : skip;
            if (want != skip) {
                qInfo().noquote() << "Tile:" << QString::number(lag, 'f', 1) << "s behind;" << skipName(want);
                skip = want;
                ctx->skip_frame = skip;
                if (lag > 8) { firstPts = NAN; }   // far behind: start counting again from here
            }

            const int maxFps = qMax(1, m_maxFps.load());
            const qint64 now = clock.elapsed();
            if (now - lastShownMs < 1000 / maxFps - 5) continue;
            lastShownMs = now;

            // Fit the tile, keeping the picture's shape, never larger than the source.
            const int tw = qMax(16, m_targetW.load()), th = qMax(16, m_targetH.load());
            const double sar = frame->sample_aspect_ratio.num > 0 ? av_q2d(frame->sample_aspect_ratio) : 1.0;
            const double srcW = frame->width * sar, srcH = frame->height;
            const double scale = qMin(1.0, qMin(tw / srcW, th / srcH));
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
