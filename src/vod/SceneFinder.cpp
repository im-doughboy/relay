#include "SceneFinder.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QPointer>

#include <cmath>
#include <thread>

#if defined(RELAY_HAVE_LIBAV) || defined(RELAY_TV_SOFTVIDEO)
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}
#endif

namespace SceneFinder {

namespace {
constexpr double kClip = 30;              // a preview's length
[[maybe_unused]] constexpr double kLookSecs = 2;          // how much of each spot is looked at
[[maybe_unused]] constexpr qint64 kLookBytes = 2 << 20;   // and at most this much
[[maybe_unused]] constexpr int kMaxMs = 12000;            // all in all
} // namespace

QVector<double> candidates(double duration, bool episode)
{
    if (duration < 90) return {};
    // Studio logos, titles, "previously on…": a tenth of it, within reason.
    const double opening = qBound(20.0, duration * (episode ? 0.12 : 0.10), episode ? 240.0 : 900.0);
    const double end = qMin(duration / 3, duration - kClip - 5);
    if (end <= opening) return {};
    QVector<double> out;
    for (double f : {0.45, 0.7, 0.25, 0.95}) out << opening + (end - opening) * f;
    return out;
}

bool nearEmpty(int keyBytes, int w, int h, double bytesPerSec, double usual)
{
    const double pixels = double(w) * h;
    if (pixels <= 0) return false;
    // A black 1080p key frame takes a few kB; a dark scene's, 20 or more.
    if (keyBytes * 8.0 / pixels < 0.04) return true;
    return usual > 0 && bytesPerSec < usual * 0.12;
}

#if defined(RELAY_HAVE_LIBAV) || defined(RELAY_TV_SOFTVIDEO)

namespace {
struct Interrupt {
    const std::atomic<bool> *stop;
    QElapsedTimer clock;
    static int check(void *self)
    {
        auto *i = static_cast<Interrupt *>(self);
        return i->stop->load() || i->clock.elapsed() > kMaxMs + 8000;
    }
};
} // namespace

bool seekTo(AVFormatContext *fmt, double at, double hint)
{
    const double duration = fmt->duration > 0 ? fmt->duration / double(AV_TIME_BASE) : hint;
    const int64_t size = fmt->pb ? avio_size(fmt->pb) : -1;
    // An MPEG-TS has no index: by its size, one request instead of a search
    // through the file.
    if (qstrncmp(fmt->iformat->name, "mpegts", 6) == 0 && size > 0 && duration > 0)
        return avformat_seek_file(fmt, -1, INT64_MIN, int64_t(size * qMin(1.0, at / duration)), INT64_MAX, AVSEEK_FLAG_BYTE) >= 0;
    const double from = fmt->start_time == AV_NOPTS_VALUE ? 0 : fmt->start_time / double(AV_TIME_BASE);
    return av_seek_frame(fmt, -1, int64_t((at + from) * AV_TIME_BASE), AVSEEK_FLAG_BACKWARD) >= 0;
}

double find(AVFormatContext *fmt, int vs, double hint, bool episode, const std::atomic<bool> &stop, bool *there)
{
    if (there) *there = false;
    const double duration = fmt->duration > 0 ? fmt->duration / double(AV_TIME_BASE) : hint;
    const QVector<double> spots = candidates(duration, episode);
    if (spots.isEmpty() || vs < 0) return -1;
    const AVCodecParameters *par = fmt->streams[vs]->codecpar;
    const double tb = av_q2d(fmt->streams[vs]->time_base);
    const double usual = par->bit_rate > 0 ? par->bit_rate / 8.0 : fmt->bit_rate > 0 ? fmt->bit_rate / 8.0 : 0;

    QElapsedTimer clock;
    clock.start();
    AVPacket *pkt = av_packet_alloc();
    double best = -1, bestRate = -1;
    for (double at : spots) {
        if (stop || clock.elapsed() > kMaxMs) break;
        if (!seekTo(fmt, at, hint)) continue;
        int key = 0;
        qint64 bytes = 0, all = 0;
        double first = NAN, last = NAN;
        while (!stop && clock.elapsed() < kMaxMs && av_read_frame(fmt, pkt) >= 0) {
            all += pkt->size;
            if (pkt->stream_index == vs) {
                const bool isKey = pkt->flags & AV_PKT_FLAG_KEY;
                const int64_t ts = pkt->dts != AV_NOPTS_VALUE ? pkt->dts : pkt->pts;
                if (key > 0 || isKey) {
                    if (isKey) key = qMax(key, pkt->size);
                    bytes += pkt->size;
                    if (ts != AV_NOPTS_VALUE) { if (std::isnan(first)) first = ts * tb; last = ts * tb; }
                }
            }
            av_packet_unref(pkt);
            if (all > (key > 0 ? kLookBytes : 4 * kLookBytes)) break;
            if (key > 0 && !std::isnan(first) && last - first >= kLookSecs) break;
        }
        if (key == 0) continue;
        const double secs = !std::isnan(first) && last > first ? last - first : 0;
        const double rate = secs > 0.2 ? bytes / secs : 0;
        if (rate > bestRate) { bestRate = rate; best = at; }   // all near empty: the fullest
        if (!nearEmpty(key, par->width, par->height, rate, rate > 0 ? usual : 0)) {
            best = at;
            if (there) *there = true;
            break;
        }
    }
    av_packet_free(&pkt);
    return stop ? -1 : best;
}

double findAt(const QString &url, const QString &userAgent, double hint, bool episode, const std::atomic<bool> &stop)
{
#ifdef RELAY_TV_SOFTVIDEO
    av_log_set_level(AV_LOG_QUIET);   // its own messages hold addresses, logins and all
#endif
    Interrupt interrupt{&stop, {}};
    interrupt.clock.start();
    AVFormatContext *fmt = avformat_alloc_context();
    fmt->interrupt_callback = {&Interrupt::check, &interrupt};
    AVDictionary *opts = nullptr;
    if (!userAgent.isEmpty()) av_dict_set(&opts, "user_agent", userAgent.toUtf8().constData(), 0);
    av_dict_set(&opts, "rw_timeout", "8000000", 0);
    av_dict_set(&opts, "recv_buffer_size", "393216", 0);   // little read beyond what's looked at
    av_dict_set(&opts, "probesize", "500000", 0);
    av_dict_set(&opts, "analyzeduration", "500000", 0);
    const int r = avformat_open_input(&fmt, url.toUtf8().constData(), nullptr, &opts);   // frees fmt when it fails
    av_dict_free(&opts);
    if (r < 0) return -1;
    double spot = -1;
    if (avformat_find_stream_info(fmt, nullptr) >= 0) {
        const int vs = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        for (unsigned i = 0; vs >= 0 && i < fmt->nb_streams; ++i)
            if (int(i) != vs) fmt->streams[i]->discard = AVDISCARD_ALL;
        if (vs >= 0) spot = find(fmt, vs, hint, episode, stop);
    }
    avformat_close_input(&fmt);
    return spot;
}

#else

double findAt(const QString &, const QString &, double hint, bool episode, const std::atomic<bool> &)
{
    const QVector<double> spots = candidates(hint, episode);   // not looked at
    return spots.isEmpty() ? -1 : spots.first();
}

#endif

std::shared_ptr<std::atomic<bool>> findAsync(QObject *context, const QString &url, const QString &userAgent, double hint,
                                             bool episode, std::function<void(double)> done)
{
    auto stop = std::make_shared<std::atomic<bool>>(false);
    QPointer<QObject> guard(context);
    std::thread([=] {
        const double spot = findAt(url, userAgent, hint, episode, *stop);
        if (*stop || !QCoreApplication::instance()) return;
        QMetaObject::invokeMethod(QCoreApplication::instance(), [=] { if (guard && !*stop) done(spot); }, Qt::QueuedConnection);
    }).detach();
    return stop;
}

} // namespace SceneFinder
