#pragma once

#include <QFuture>
#include <QHash>
#include <QJsonObject>
#include <QJsonArray>
#include <QLocale>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <QUrlQuery>
#include <QVariantMap>

#include <functional>

class QNetworkAccessManager;

// Posters and details from The Movie Database (themoviedb.org), for
// playlists whose movies and series come without them (plain M3U lists,
// and gaps in Xtream or portal catalogues). Needs the user's own TMDB key:
// the short "API key" or the long "API read access token".
//
// Answers are kept on disk (tmdb-<language>.cache in the cache folder, one a line):
// titles that were found for 30 days, titles that weren't for 7. In memory they stay
// compressed and are opened one at a time: unpacked, they took 200 MB of a TV's 1.6 GB
// and webOS closed Relay.
//
// "This product uses the TMDB API but is not endorsed or certified by TMDB."
class TmdbClient : public QObject
{
    Q_OBJECT

public:
    static constexpr int kMaxCached = 3000;                    // answers kept
    static constexpr qint64 kMaxCachedBytes = 12 * 1024 * 1024;   // compressed
    static QString trailerKey(const QJsonArray &videos);
    static QString logoPath(const QJsonArray &logos);
    static QString certification(const QJsonObject &details, bool tv);
    // A title's certification alone (for age limits). answered false: no
    // answer (no key, or TMDB couldn't be reached), so worth asking again.
    // The same, of the very title with this id.
    void certificationById(const QString &kind, int id, QObject *context,
                           std::function<void(bool, const QString &)> done);
    void certificationOf(const QString &kind, const QString &title, const QString &year, QObject *context,
                         std::function<void(bool answered, const QString &certification)> done);
    // "en" from QLocale (the viewer's language, two letters).
    static QString languageCode() { const QString n = QLocale().name().left(2); return n == QLatin1String("C") || n.isEmpty() ? QStringLiteral("en") : n; }
    TmdbClient(const QString &cacheDir, QObject *parent = nullptr);
    ~TmdbClient() override;
    // The saved answers are read when first needed, not straight away.
    void onlyWhenAsked() { m_onlyWhenAsked = true; }

    void setKey(const QString &key);
    bool active() const { return !m_key.isEmpty() && !m_rejected; }

    // A playlist title made searchable: "EN - The Matrix (1999) [4K]" ->
    // ("The Matrix", "1999"). `year` is used when the title has none.
    // withNumber: the title with a trailing year-like number kept, to try
    // when the year reading finds nothing ("Blade Runner 2049").
    struct Query { QString title; QString year; QString withNumber; };
    static Query clean(const QString &title, const QString &year = QString());
    // The closest search result: same title (and year, give or take one)
    // first, then same title, then the first result.
    static int bestMatch(const QJsonObject &searchAnswer, const Query &q, bool tv);

    // Poster, year, rating and plot for the grid: {id, poster, year,
    // rating, plot} or {} when nothing matched (or no key). `kind` is
    // "movie" or "series".
    // keep false: the answer isn't saved (a whole catalogue's would push out
    // the posters').
    void lookup(const QString &kind, const QString &title, const QString &year, QObject *context,
                std::function<void(const QVariantMap &)> done, bool keep = true);
    // Everything for the info screen: lookup() plus backdrop, genre, cast,
    // director, duration, and for series "episodes": {"<season>:<episode>":
    // {title, plot, still}} for the seasons asked for.
    void details(const QString &kind, const QString &title, const QString &year, const QList<int> &seasons,
                 QObject *context, std::function<void(const QVariantMap &)> done);
    // Any TMDB answer (For you: a title's keywords and recommendations,
    // titles with a keyword), kept like the rest for 30 days. done(answer):
    // {} when it failed or there's no key.
    void fetch(const QString &path, const QUrlQuery &query, QObject *context,
               std::function<void(const QJsonObject &)> done);
    // The same, asked anew and not kept (long lists read once: age ratings).
    void fetchFresh(const QString &path, const QUrlQuery &query, QObject *context,
                    std::function<void(int http, const QJsonObject &)> done);
    // Tries the key: done(ok, message).
    void check(const QString &key, QObject *context, std::function<void(bool, const QString &)> done);

    static QString apiBase();     // RELAY_TMDB_URL overrides (tests)
    static QString imageBase();   // RELAY_TMDB_IMAGE_URL overrides (tests)

    // A TMDB picture's address at the smallest size TMDB has that still
    // covers `width` pixels across. Providers list posters at 600×900, four
    // times what a TV's card shows: the 300×450 one is a third of the
    // download and a quarter of the decoding. Addresses that aren't TMDB
    // pictures, or are already that small, come back unchanged.
    static QString imageAtWidth(const QString &url, int width);

signals:
    void keyRejected();
    void keyAccepted();   // after it was refused: an answer came, or the key was taken away

private:
    struct Pending {
        QString path;
        QUrlQuery query;
        QString key;
        QPointer<QObject> context;
        std::function<void(int http, const QJsonObject &)> done;
    };
    void get(const QString &path, QUrlQuery query, QObject *context,
             std::function<void(int http, const QJsonObject &)> done);
    void pump();
    QJsonObject cached(const QString &key, bool *found);
    void ensureCache();
    void store(const QString &key, const QJsonObject &value);
    void scheduleSave();
    void save();
    QVariantMap infoFromSearch(const QJsonObject &result, bool tv) const;

    QNetworkAccessManager *m_net;
    QString m_cacheFile;
    QString m_key;
    QString m_language;
    bool m_rejected = false;
    bool m_told = false;      // keyRejected went out and keyAccepted has not followed
    struct Entry { qint64 at = 0; QByteArray packed; };   // when it was had; qCompress'd JSON
    static void trim(QHash<QString, Entry> &cache);       // the oldest go beyond the limits
    QHash<QString, Entry> m_cache;
    // Read and written away from the screen. Until read, a lookup waits for it.
    QFuture<QHash<QString, Entry>> m_load;
    bool m_cacheReady = false;
    bool m_loadStarted = false, m_onlyWhenAsked = false;
    void startLoad();
    QFuture<void> m_saving;
    QHash<QString, QList<std::function<void(const QVariantMap &)>>> m_waiting;   // lookups in flight
    QList<Pending> m_queue;
    int m_running = 0;
    QTimer m_saveTimer;
};
