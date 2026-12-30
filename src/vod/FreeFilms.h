#pragma once

#include <QObject>
#include <QString>
#include <QVector>

class QJsonObject;
class QNetworkAccessManager;
class VodService;
struct PlaylistResult;

// Free films: public-domain feature films from the Internet Archive, playable with no provider.
//
// Relay builds the list itself: the Archive's most watched feature films published in 1930 or
// earlier (public domain in the United States), each one's files looked up, a playable video
// picked, and its address asked for (a HEAD request) so that nothing dead is listed. The result is
// kept in freefilms.json and built again after a week. The films are added to Movies & series like
// your own media is, as the source "Free films".
class FreeFilms : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY changed)

public:
    struct Film { QString id, title, year, url, poster; qint64 size = 0; int rank = 0; };   // rank: place in the Archive's answer

    FreeFilms(const QString &dir, VodService *vod, QObject *parent = nullptr,
              const QString &base = QStringLiteral("https://archive.org"));

    int count() const { return int(m_films.size()); }
    const QVector<Film> &films() const { return m_films; }
    // Off: the films are taken away again; on: built or shown from the saved list.
    void setEnabled(bool on);
    bool enabled() const { return m_enabled; }
    Q_INVOKABLE void refresh(bool force = false);

    // The Archive's search answer -> films with an id, a title and a year (no address yet).
    static QVector<Film> parseSearch(const QJsonObject &answer, const QString &base);
    // The best file of an item's metadata to play: an MP4 (H.264) of a sensible size. "" when none.
    static QString pickFile(const QJsonObject &metadata, qint64 *size = nullptr);
    static QString cleanTitle(const QString &title);

signals:
    void changed();

private:
    void load();
    void save() const;
    void publish();
    void build();
    void next();

    QString m_dir, m_base;
    VodService *m_vod;
    QNetworkAccessManager *m_net;
    QVector<Film> m_films;
    QVector<Film> m_todo, m_made;
    int m_inFlight = 0, m_generation = 0;
    qint64 m_at = 0;
    bool m_enabled = true, m_busy = false;
};
