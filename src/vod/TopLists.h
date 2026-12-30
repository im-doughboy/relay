#pragma once

#include "VodService.h"

#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QVector>

class TmdbClient;

// Top lists and services (QML: shelves on Movies & series and For you): Top 10 Today, Trending,
// a Top 100, a row for each streaming service (as each has them in the viewer's country, from
// TMDB's data, which comes from JustWatch and must be credited to it), and classics.
//
// TMDB names the titles; only those the playlist's catalogue has are shown, matched by title and
// year the way For you does. The names are kept in toplists.json and fetched again after 12 hours
// (or when the country changes), so the rows are there at once the next start.
class TopLists : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int revision READ revision NOTIFY changed)

public:
    struct Entry { QString title, year; };
    struct List {
        QString kind;            // "movie" or "series"
        QString id, label;
        QString path;            // TMDB's
        QString query;           // its fixed parameters: "a=b&c=d"
        int pages = 1;
        int keep = 24;           // how many matches at most
        bool credit = false;     // a streaming service: JustWatch's data
        QVector<Entry> entries;  // what TMDB named, in order
        QStringList ids;         // those the catalogue has
    };

    TopLists(const QString &dir, VodService *vod, TmdbClient *tmdb, QObject *parent = nullptr);
    ~TopLists() override;

    int revision() const { return m_revision; }
    // Fetches again when the lists are old, or the country changed (force: anyway).
    Q_INVOKABLE void refresh(bool force = false);
    // The shelves for a page (0 movies, 1 series): only those with at least three titles.
    QVector<VodService::TopShelf> shelves(int section) const;

    // The lists there are for a country ("US": its streaming services).
    static QVector<List> definitions(const QString &region);
    // "US" from the system's language and country settings.
    static QString regionCode();
    // TMDB's answer for a list -> its titles ("results": title / name and the date).
    static QVector<Entry> parseEntries(const QJsonObject &answer, bool series);

signals:
    void changed();

private:
    QString path() const;
    void load();
    void save() const;
    void fetchAll();
    void match();

    QString m_dir;
    QPointer<VodService> m_vod;   // gone before ~TopLists runs when Relay closes (children go in the order they were made)
    TmdbClient *m_tmdb;
    QVector<List> m_lists;
    QString m_region;
    qint64 m_at = 0;
    bool m_busy = false;
    bool m_waiting = false;   // asked before the catalogue (or the key) was there
    int m_generation = 0;        // of fetches
    int m_matchGeneration = 0;   // of matches: one made while TMDB answers doesn't drop the fetch
    int m_revision = 0;
    int m_matchedMovies = -1, m_matchedSeries = -1;   // the catalogue's size when matched
};
