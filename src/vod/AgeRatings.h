#pragma once

#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QTimer>

class TmdbClient;

// Which age each movie and series is certified for, for profiles with a limit:
// what the provider or TMDB said, remembered (ratings.json). A title asked
// about and not known is looked up on TMDB a few at a time, newest asked first.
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
    void want(int section, const QString &title, const QString &year);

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
    bool m_toldOnce = false;
    QStringList m_wanted;            // the last is looked up first
    QSet<QString> m_asked;
    int m_running = 0;
    QTimer m_told;
};
