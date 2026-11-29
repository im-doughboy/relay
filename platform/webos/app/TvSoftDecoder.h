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

    // Opens `url` and decodes until stop(); a movie starts at startSeconds.
    void start(const QString &url, const QString &userAgent, double startSeconds);
    void stop();
    bool running() const { return m_thread.joinable(); }

    // The size pictures are made at (the tile on screen), and how many a second.
    void setTargetSize(int width, int height) { m_targetW = width; m_targetH = height; }
    void setMaxFps(int fps) { m_maxFps = fps; }

    // The newest picture (a null image when there's none new).
    QImage takeFrame();

signals:
    void opened(int width, int height, double fps, const QString &codec);
    void frameReady();
    void failed(const QString &message);

private:
    void run(QString url, QString userAgent, double startSeconds);
    static int interrupted(void *self);

    std::thread m_thread;
    std::atomic<bool> m_stop{false};
    std::atomic<int> m_targetW{640}, m_targetH{360};
    std::atomic<int> m_maxFps{30};
    QMutex m_mutex;
    QImage m_frame;
};
