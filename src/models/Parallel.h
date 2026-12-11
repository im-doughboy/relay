#pragma once
#include <QThread>
#include <QVector>
#include <QtConcurrent>
#include <memory>
#include <tuple>
#include <utility>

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
    QtConcurrent::blockingMap(pieces, [&work](const std::pair<qsizetype, qsizetype> &p) { work(p.first, p.second); });
}

// Freeing a hundred thousand titles, or a playlist's channels, held a TV's
// screen for a second: what's replaced is handed to another thread to free.
// (What's passed in is left empty.)
template <typename... T> void letGo(T &&...old)
{
    auto held = std::make_shared<std::tuple<std::decay_t<T>...>>(std::forward<T>(old)...);
    (void)QtConcurrent::run([held = std::move(held)]() mutable { held.reset(); });
}
