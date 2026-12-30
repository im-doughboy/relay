#pragma once

#include "VodParser.h"

#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QVariantList>

class TmdbClient;

// Hidden themes: a profile can hide whole themes (horror, violence, gore…)
// whatever a title's rating. TMDB says which titles have a theme, by genre and
// keyword: its discover lists, most popular first, are read in the background
// for the themes some profile hides and kept for a week. A title in a playlist
// is matched to them by TMDB's id where the server gives one, else by name and
// year (one either way), as age ratings are.
//
// Each list is read in release-year bands, the most popular titles of each (up to
// 40 pages of 20 a band), as one discover query stops at 10,000 titles and a
// popularity order alone leaves the obscure ones out. A title below even that
// can still get through; its rating still applies.
class ThemeBlocks : public QObject
{
    Q_OBJECT
public:
    ThemeBlocks(const QString &dir, TmdbClient *tmdb, QObject *parent = nullptr);

    // [{id, label}] in the order they are offered.
    static QVariantList themes();
    static QString label(const QString &id);

    // The themes any profile hides: read when missing or older than a week.
    void setWanted(const QStringList &themes);
    // Is this title (section 0 movies, 1 series) in one of these themes?
    bool hides(int section, const VodItem &item, const QStringList &themes) const;
    // Still reading lists for these themes.
    bool busy() const { return m_running; }
    bool loaded(const QString &theme) const { return m_done.contains(theme); }

signals:
    void changed();

private:
    struct Query { QString kind; int genre = 0; QString keyword; };
    static QList<Query> queriesOf(const QString &theme);
    void load();
    void run(const QString &theme, int index);
    void page(const QString &theme, int index, const QString &keywordId, int band, int page);
    void finish(const QString &theme);
    void read();
    void save();
    static QString plain(const QString &title);
public:
    // The names a playlist title may be known by: the whole of it, and each part between " - " or " | "
    // once the [tags] and (brackets) are gone ("DE - Smile - Siehst du es auch? (2022) [4K]" -> Smile).
    static QStringList plainNames(const QString &title);
private:

    QString m_dir;
    TmdbClient *m_tmdb;
    QStringList m_wanted;
    QSet<QString> m_done;        // themes read this week
    QHash<QString, qint64> m_at;
    bool m_running = false;
    QStringList m_queue;
    // theme -> [movie, series] -> TMDB ids, and "plain|year" names.
    QHash<QString, QSet<int>> m_ids[2];
    QHash<QString, QSet<QString>> m_names[2];
};
