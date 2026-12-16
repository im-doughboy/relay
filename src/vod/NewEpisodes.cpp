#include "NewEpisodes.h"

#include <QPointer>
#include <QSettings>

namespace {
constexpr int kMost = 40;   // series looked at per profile
}

NewEpisodes::NewEpisodes(Count count, std::function<bool()> busy, QObject *parent)
    : QObject(parent), m_count(std::move(count)), m_busy(std::move(busy))
{
    m_timer.setInterval(3000);
    connect(&m_timer, &QTimer::timeout, this, &NewEpisodes::next);
}

void NewEpisodes::check(const QString &profile, const QString &playlist, const QVector<Series> &series)
{
    m_profile = profile;
    m_playlist = playlist;
    m_queue = series.mid(0, kMost);
    if (m_queue.isEmpty()) m_timer.stop();
    else m_timer.start();
}

void NewEpisodes::next()
{
    if (m_busy && m_busy()) return;   // try again at the next tick
    if (m_queue.isEmpty()) { m_timer.stop(); return; }
    const Series s = m_queue.takeFirst();
    const QString key = QStringLiteral("profiles/%1/episodes/%2|%3")
                            .arg(m_profile, m_playlist, QString::fromLatin1(s.id.toUtf8().toPercentEncoding()));
    m_count(s.id, [self = QPointer<NewEpisodes>(this), s, key, profile = m_profile](int count) {
        if (!self || count <= 0) return;
        QSettings settings;
        const int before = settings.value(key, -1).toInt();
        // Only a rise is kept: a short answer mustn't make the next full one news.
        if (count > before) settings.setValue(key, count);
        // The first count is only remembered.
        if (before >= 0 && count > before) emit self->found(profile, s.id, s.title, s.poster, count - before);
    });
}
