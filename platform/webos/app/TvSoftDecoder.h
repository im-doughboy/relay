#pragma once

// Multi-view's extra tiles on the TV. The TV gives an app one hardware video
// decoder (a second player silently takes it from the first), so the selected
// tile plays on the TV's player and the others are decoded here, on the TV's
// processor, with FFmpeg: at the tile's size, at most maxFps pictures a
// second, without sound. When the processor can't keep up it decodes less
// (no pictures others don't depend on, then key frames only) rather than
// falling behind the channel.

#include <QImage>
#include <QMutex>
#include <QObject>
#include <QString>

#include <atomic>
#include <thread>

class TvSoftDecoder : public QObject
{
    Q_OBJECT
public:
    explicit TvSoftDecoder(QObject *parent = nullptr);
    ~TvSoftDecoder() override;

    // A trailer, or a scene of a movie (a preview), rather than a channel: it
    // ends (ended()), is never caught up with, and is asked for once only.
    struct Clip {
        bool on = false;
        double from = 0;        // seconds; below 0: find a scene (spotFound())
        double length = 0;      // seconds; 0: to its end
        double hint = 0;        // the catalogue's length
        bool episode = false;
    };
    // Opens `url` and decodes until stop(); a movie starts at startSeconds.
    void start(const QString &url, const QString &userAgent, double startSeconds, const Clip &clip);
    void start(const QString &url, const QString &userAgent, double startSeconds) { start(url, userAgent, startSeconds, Clip()); }
    void stop();
    // Stops without waiting (a server may be slow to let go), then deletes itself.
    void retire();
    bool running() const { return m_thread.joinable(); }

    // The size pictures are made at (the tile on screen), and how many a second.
    void setTargetSize(int width, int height) { m_targetW = width; m_targetH = height; }
    void setMaxFps(int fps) { m_maxFps = fps; }
    void setCover(bool on) { m_cover = on; }    // cover that size (the rest is cut off) instead of fitting in it

    // The newest picture (a null image when there's none new).
    QImage takeFrame();

signals:
    void opened(int width, int height, double fps, const QString &codec);
    void frameReady();
    void failed(const QString &message);
    void ended();
    void spotFound(double seconds);

private:
    void run(QString url, QString userAgent, double startSeconds, Clip clip);
    static int interrupted(void *self);

    std::thread m_thread;
    std::atomic<bool> m_stop{false};
    std::atomic<int> m_targetW{640}, m_targetH{360};
    std::atomic<int> m_maxFps{60};
    std::atomic<bool> m_cover{false};
    QMutex m_mutex;
    QImage m_frame;
};
