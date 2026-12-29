#pragma once

#include "VodService.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QStringList>

class AiService;
class TraktService;
class WatchHistory;

// For you (QML: ForYou): recommendations from what the playlists have, per
// profile.
//
// Relay narrows the catalogue itself. The seeds are the titles the one
// watching loved, liked or finished (recent ones count most). For each seed
// TMDB gives similar titles and its keywords ("time loop", "found family");
// keywords that two or more seeds share are threads, and TMDB lists more
// titles with them. Trakt adds its own picks when it's connected. Only
// titles in the catalogue are kept, never ones already watched or rated, and
// never adult ones or ones the locks or a kids profile keep out.
//
// Rows are named after what was liked, not genres ("Because you finished
// Dark", "Time loop"), plus Off your usual path: titles that share a thread
// with what's loved, from genres, languages or decades rarely watched. Each
// title has its reason; the strongest few say We think you'll love this!
//
// With AI connected, it ranks a shortlist of up to 200 of those titles,
// writes the reasons, names the rows and picks the ones to love; every
// answer is checked against the shortlist. Without it (or when it fails),
// Relay's own rows stay.
//
// Kept in foryou.json (foryou.<profile>.json) and made again after 12 hours,
// or sooner when the ratings or what was finished change.
class ForYou : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    Q_PROPERTY(bool byAi READ byAi NOTIFY changed)

public:
    ForYou(const QString &dir, VodService *vod, WatchHistory *history, TraktService *trakt, AiService *ai,
           QObject *parent = nullptr);
    ~ForYou() override;

    bool busy() const { return m_busy; }
    int revision() const { return m_revision; }
    bool byAi() const { return m_byAi; }

    void setProfile(const QString &suffix);
    // Makes the rows again when they're old or what they're made from changed
    // (force: anyway).
    Q_INVOKABLE void refresh(bool force = false);
    // A title's reason, and whether Relay thinks it'll be loved.
    Q_INVOKABLE QString reasonFor(const QString &kind, const QString &id) const;
    Q_INVOKABLE bool lovesIt(const QString &kind, const QString &id) const;

    struct Row { QString kind; QString label; QVector<QPair<QString, QString>> picks; };   // item id, reason
    QVector<VodService::PickRow> rows(int section) const;
    QVector<Row> allRows() const { return m_rows; }

signals:
    void changed();
    void busyChanged();

private:
    struct Seed {
        QString kind, title, year, verb;
        double weight = 0;
        QList<int> genres;
        QString lang;
        int decade = 0;
        QList<QPair<int, QString>> keywords;
        QJsonArray recs;
    };
    struct Cand {
        QString kind, id, title, year, lang, about;
        double score = 0, rating = 0;
        QHash<QString, double> because;     // seed title: weight (similar titles)
        QHash<QString, double> nearby;      // seed title: weight (same category, no TMDB)
        QSet<int> threads;
        QList<int> genres;
        bool trakt = false;
    };
    struct Run;

    QString path() const;
    void load();
    void save();
    QString signature() const;
    void start();
    void startSeeds(const std::shared_ptr<Run> &run);
    void seedsDone(const std::shared_ptr<Run> &run);
    void finish(const std::shared_ptr<Run> &run);
    void askAi(const std::shared_ptr<Run> &run, const QVector<Cand> &shortlist);
    void setBusy(bool busy);
    QString reasonOf(const Run &run, const Cand &c) const;

    QString m_dir;
    QString m_suffix;
    QPointer<VodService> m_vod;   // Relay deletes its pieces in the order they were made, so this one is gone before ~ForYou runs
    WatchHistory *m_history;
    TraktService *m_trakt;
    AiService *m_ai;

    QVector<Row> m_rows;
    QSet<QString> m_love;                 // "kind:id"
    QHash<QString, QString> m_reasons;    // "kind:id": reason
    QString m_signature;
    qint64 m_at = 0;
    bool m_byAi = false;
    bool m_busy = false;
    bool m_waiting = false;               // asked before the catalogue was loaded
    int m_generation = 0;
    int m_revision = 0;
};
