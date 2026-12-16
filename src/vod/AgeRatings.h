#pragma once

#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QTimer>

class TmdbClient;

// Which age each movie and series is certified for, for profiles with a limit:
// what the provider or TMDB said, remembered (ratings.json). A title asked
// about and not known is looked up on TMDB a few at a time: the open category's
// first, then one from each category in turn, so each gets something soon.
class AgeRatings : public QObject
{
    Q_OBJECT
public:
    AgeRatings(const QString &dir, TmdbClient *tmdb, QObject *parent = nullptr);
    ~AgeRatings() override;

    // The age a certification is for (G 0, PG 7, PG-13 13, R 17, TV-MA 17,
    // "12A" 12…); -1 when it says nothing Relay knows.
    static int level(const QString &certification);

    // section: 0 movies, 1 series. -1 unknown.
    int of(int section, const QString &title, const QString &year) const;
    void record(int section, const QString &title, const QString &year, const QString &certification);
    // of(), asking for it to be looked up when unknown: one go, for whole lists.
    int ask(int section, const QString &title, const QString &year, const QString &categoryId);
    // The category on screen: its titles are looked up before the rest.
    void setFirst(int section, const QString &categoryId);
    bool busy() const { return m_running > 0 || m_queued > 0; }

signals:
    void changed();   // more titles are known (at most every few seconds)

private:
    static QString key(int section, const QString &title, const QString &year);
    void next();
    void save();
    void load() const;   // at the first use: nothing to read until there is a limit
    void tellSoon();
    QString m_file;
    TmdbClient *m_tmdb;
    mutable QHash<QString, int> m_levels;    // -1: looked up, and it has none
    mutable bool m_loaded = false;
    int m_wait = 5000;               // until the screens are next told
    QHash<QString, QStringList> m_queues;   // "section|category" -> titles to look up
    QStringList m_groups;            // the categories with a queue, taking turns
    QString m_first;
    int m_turn = 0, m_queued = 0;
    QSet<QString> m_asked;
    QStringList m_failed;            // no answer: may be asked again after a while
    QTimer m_retry;
    int m_running = 0;
    QTimer m_told;
};
