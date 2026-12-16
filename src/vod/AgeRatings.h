#pragma once

#include "VodParser.h"

#include <QFuture>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QTimer>

#include <functional>

class TmdbClient;

// Which age each movie and series is certified for, for profiles with a limit:
// what the provider or TMDB said, remembered between starts.
//
// Titles are known by TMDB's id where the server gives one, else by name and
// year (ratings.json), so one lookup covers every copy, and by the playlist's own ids (rated.bin), so a profile with a limit
// opens full. Ages are kept, never "shown or not": they're right for any limit.
//
// What isn't known is looked up in the background a little at a time, paused
// while something plays: the category on screen first, then what the home rows
// would show, then a title from each category in turn. Movies are looked for
// in TMDB's lists by rating first (20 a request); the rest one by one.
class AgeRatings : public QObject
{
    Q_OBJECT
public:
    // ageOf(): the titles are still being matched up; show none of them yet.
    static constexpr int kNotReady = -2;

    AgeRatings(const QString &dir, TmdbClient *tmdb, QObject *parent = nullptr);
    ~AgeRatings() override;

    // The age a certification is for (G 0, PG 7, PG-13 13, R 17, TV-MA 17,
    // "12A" 12…); -1 when it says nothing Relay knows.
    static int level(const QString &certification);
    // A name as TMDB's lists and a playlist's are compared: letters and digits.
    static QString plain(const QString &title);

    // section: 0 movies, 1 series. -1 unknown (and then asked for).
    int ageOf(int section, const VodItem &item);
    // A whole list, before it's gone through: a big one is matched up away
    // from the screen. `serial` changes with the list.
    void prepare(int section, const QVector<VodItem> &items, quint64 serial);
    // What a title's own page said.
    void record(int section, const VodItem &item, const QString &certification);
    // The category on screen: its titles are looked up before the rest.
    void setFirst(int section, const QString &categoryId);
    // Something is playing: only the category on screen is looked up.
    void setPaused(bool paused);
    bool busy() const;

signals:
    void changed();   // more titles are known (at most every few seconds)

private:
    struct Known { quint32 title = 0; qint8 age = -1; };
    struct Waiting { QString id; quint32 title; };
    // One title of a list, as matching it up needs it.
    struct Entry { QString id, title, year, category; double rating = 0; qint64 added = 0; int tmdb = 0; };
    // Placed and waiting (or with no TMDB key to ask): not saved, but not
    // matched up by name again each time either.
    static constexpr qint8 kPending = -3;
    static quint32 hashOf(const QString &title, int tmdb);
    void forgetPending();
    static QString keyOf(int section, const QString &title, const QString &year, int tmdb);
    void place(int section, const Entry &entry, const QString &key);
    void answer(const QString &key, int age);
    void next();
    void start(const QString &key);
    bool takeNext(QString *key);
    void discover();
    void discoverAsk();
    void discoverPage(int at, int page);
    void discovered();
    void answerListed(const QList<std::pair<QString, int>> &found);
    void keepLists();
    void save(bool wait);
    void load();
    void tellSoon();

    QString m_dir;
    TmdbClient *m_tmdb;
    QFuture<std::pair<QHash<QString, int>, std::pair<QHash<QString, Known>, QHash<QString, Known>>>> m_loading;
    bool m_loaded = false;
    QHash<QString, int> m_levels;            // by name and year; -1: looked up, and it has none
    QHash<QString, Known> m_byId[2];         // by the playlist's ids
    QHash<QString, QList<Waiting>> m_waiting;   // asked for: who is waiting for the answer
    quint64 m_prepared[2] = {0, 0}, m_preparing[2] = {0, 0};
    bool m_wasActive = false;   // a TMDB key to ask with

    QHash<QString, QStringList> m_queues;    // "section|category" -> names to look up
    QStringList m_groups;                    // the categories with a queue, taking turns
    QStringList m_home;                      // what the home rows would show
    QString m_first;
    int m_turn = 0, m_running = 0;
    bool m_paused = false, m_dirty = false;
    QStringList m_failed;                    // no answer: may be asked again after a while
    QTimer m_retry, m_told;
    int m_wait = 5000;                       // until the screens are next told
    QFuture<void> m_saving;

    // TMDB's movies by rating.
    bool m_discovering = false, m_discoveredAll = false;
    QString m_country;
    QList<std::pair<QString, int>> m_certs;  // certification, age
    QHash<QString, int> m_listed;            // "plain title|year" and "#id" -> age
};
