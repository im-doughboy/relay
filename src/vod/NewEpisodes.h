#pragma once

#include <QHash>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <functional>

// New episodes of the series a profile watches: each one's episodes are
// counted now and then, one series at a time and not while something plays,
// and compared with the count kept in the settings. (The count, not the
// server's "last modified", which also moves when a poster changes.) The bell
// uses it; the Series calendar can too.
class NewEpisodes : public QObject
{
    Q_OBJECT

public:
    struct Series { QString id, title, poster; };
    // count(seriesId, done): done with the number of episodes, when it's known.
    using Count = std::function<void(const QString &, std::function<void(int)>)>;

    NewEpisodes(Count count, std::function<bool()> busy, QObject *parent = nullptr);

    // Look through these for this profile; where is "<profile>/<playlist>".
    // Replaces a look that's still going.
    void check(const QString &profile, const QString &playlist, const QVector<Series> &series);
    void setInterval(int ms) { m_timer.setInterval(ms); }

signals:
    // added: how many more than last time.
    void found(const QString &profile, const QString &seriesId, const QString &title, const QString &poster, int added);

private:
    void next();

    Count m_count;
    std::function<bool()> m_busy;
    QString m_profile, m_playlist;
    QVector<Series> m_queue;
    QTimer m_timer;
};
