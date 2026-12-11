#pragma once
#include <QCoreApplication>
#include <QDebug>
#include <QElapsedTimer>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <QVector>
#include <QtConcurrent>
#include <memory>
#include <tuple>
#include <utility>
#ifdef RELAY_WEBOS
#include <malloc.h>
#endif

// parallelFor's own threads: the screen waits for them, so they mustn't be
// queued behind whatever else is running in the background.
inline QThreadPool *workPool()
{
    static QThreadPool pool;
    return &pool;
}

// One thread for tidying memory away, so it never takes the others'.
inline QThreadPool *cleanupPool()
{
    struct Pool : QThreadPool {
        Pool() { setMaxThreadCount(1); }
    };
    static Pool pool;
    return &pool;
}

// Runs work(from, to) over 0..count in pieces spread across the processor's
// cores, and returns when all of it is done. For long lists that have to be
// ready before the screen carries on: a TV has four slow cores. The pieces run
// at the same time, so work() may only touch its own part of anything.
template <typename Work> void parallelFor(qsizetype count, Work work)
{
    const int cores = QThread::idealThreadCount();
    if (count < 2000 || cores < 2) {
        work(qsizetype(0), count);
        return;
    }
    QVector<std::pair<qsizetype, qsizetype>> pieces;
    const qsizetype size = count / (cores * 4) + 1;
    for (qsizetype from = 0; from < count; from += size) pieces.append({from, qMin(count, from + size)});
    QtConcurrent::blockingMap(workPool(), pieces, [&work](const std::pair<qsizetype, qsizetype> &p) { work(p.first, p.second); });
}

// Freeing a hundred thousand titles, or a playlist's channels, held a TV's
// screen for a second: what's replaced is handed to another thread to free.
// (What's passed in is left empty.)
template <typename... T> void letGo(T &&...old)
{
    auto held = std::make_shared<std::tuple<std::decay_t<T>...>>(std::forward<T>(old)...);
    (void)QtConcurrent::run(cleanupPool(), [held = std::move(held)]() mutable {
        QElapsedTimer t;
        t.start();
        held.reset();
        if (t.elapsed() > 150) qInfo() << "Memory: freeing old lists took" << t.elapsed() << "ms";
    });
}

#ifdef RELAY_WEBOS
// Hands freed memory back to the TV, which judges apps by what they hold (the
// C library would otherwise keep it for Relay's own later use). On a worker:
// it held a TV's screen for most of a second. And a few seconds later, not at
// once: while it runs, whatever else asks for memory waits, so not in the
// middle of switching playlists.
inline void trimMemory()
{
    QTimer::singleShot(6000, qApp, [] {
        (void)QtConcurrent::run(cleanupPool(), [] {
            QElapsedTimer t;
            t.start();
            malloc_trim(0);
            if (t.elapsed() > 150) qInfo() << "Memory: handing it back took" << t.elapsed() << "ms";
        });
    });
}
#endif
