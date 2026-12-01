#pragma once

#include <QObject>
#include <QString>
#include <QVector>

#include <atomic>
#include <functional>
#include <memory>

struct AVFormatContext;

// Where a title's preview starts: a scene from the first third, after the
// opening; the first spot there whose pictures hold something. Black or
// near-empty ones (fades, titles on black) are very small in the file, so
// nothing has to be decoded to tell.
namespace SceneFinder {

// Seconds into a video of `duration` seconds, in the order to look. Empty
// when the video is too short to have a scene.
QVector<double> candidates(double duration, bool episode);

// Is a picture this small empty? `keyBytes`: a key frame of w×h pixels;
// `bytesPerSec`: what the next seconds of picture take; `usual`: what the
// file takes a second, on average (0: unknown).
bool nearEmpty(int keyBytes, int w, int h, double bytesPerSec, double usual);

#if defined(RELAY_HAVE_LIBAV) || defined(RELAY_TV_SOFTVIDEO)
// In an open file (its video stream `vs`): the spot, or -1. `hint`: the
// catalogue's length, for when the file doesn't say its own. Leaves the file
// positioned anywhere. `stop` ends it early.
// `there`: set when the file was left a little into the spot, so it can be
// read on from a key frame without another request.
double find(AVFormatContext *fmt, int vs, double hint, bool episode, const std::atomic<bool> &stop, bool *there = nullptr);
// To the key frame before `at` (seconds into the video).
bool seekTo(AVFormatContext *fmt, double at, double hint);
#endif

// The same for an address (one connection, closed again before it returns).
// Blocks: call it on a thread of its own. -1: not found.
double findAt(const QString &url, const QString &userAgent, double hint, bool episode, const std::atomic<bool> &stop);

// The same on a thread of its own: `done` comes back on `context`'s thread,
// unless it's gone or the search was stopped (set what's returned to true).
std::shared_ptr<std::atomic<bool>> findAsync(QObject *context, const QString &url, const QString &userAgent, double hint,
                                             bool episode, std::function<void(double)> done);

} // namespace SceneFinder
