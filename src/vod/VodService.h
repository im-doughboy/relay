#pragma once
#include <vector>

#include "VodParser.h"

#include <QAbstractListModel>
#include <QDateTime>
#include <QHash>
#include <QSet>
#include <QObject>
#include <memory>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

class QNetworkAccessManager;
class QTimer;
class QNetworkReply;
class UserLibrary;
class TmdbClient;

// The posters shown in the movies/series grid for the current section,
// category, filter and sort.
class VodModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Role {
        IdRole = Qt::UserRole + 1, KindRole, TitleRole, PosterRole, YearRole, RatingRole,
        SubtitleRole, ProgressRole, WatchedRole, FavoriteRole, BadgeRole,
    };
    struct Row {
        VodItem item;
        QString kind;         // "movie" or "series"
        QString subtitle;     // e.g. "S2 E5 · 23 min left" in Continue watching
        QString progressKey;  // library key whose progress the poster shows
    };

    explicit VodModel(QObject *parent = nullptr) : QAbstractListModel(parent) {}
    void setLibrary(UserLibrary *library) { m_library = library; }
    void setRows(QVector<Row> rows);
    // The same list with some titles more or less: only those change, so the
    // screen keeps its place.
    void update(QVector<Row> rows);
    void refreshMarks();   // progress / favorite changed
    // The small label on a cover ("4K", "New episode"), or empty.
    void setBadger(std::function<QString(const QString &kind, const VodItem &)> badger) { m_badger = std::move(badger); }
    // Poster, year or rating of one item filled in (TMDB).
    void updateItem(const QString &kind, const VodItem &item);
    const Row *row(int i) const { return i >= 0 && i < m_rows.size() ? &m_rows[i] : nullptr; }
    int count() const { return int(m_rows.size()); }

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

signals:
    void countChanged();

private:
    QVector<Row> m_rows;
    QHash<QString, QList<int>> m_where;   // "kind:id" -> its rows (a title can be in several)
    UserLibrary *m_library = nullptr;
    std::function<QString(const QString &, const VodItem &)> m_badger;
    // A big list still on its way into m_rows.
    void takeRows(int n);
    void addMore(quint64 fill);
    QVector<Row> m_later;
    int m_next = 0;
    quint64 m_fill = 0;
    QHash<QString, VodItem> m_missed;     // posters for rows not there yet
};

// Movies and series ("video on demand"). With an Xtream login (typed in, or
// found in a get.php playlist link) the catalogue comes from the server's
// API, cached on disk for a day; otherwise it is built from the movie and
// episode entries in the M3U playlist.
class VodService : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool available READ available NOTIFY availableChanged)
    // Watched at: how far in (85, 90, 95 or 98 %) a movie or episode counts as watched.
    Q_PROPERTY(int watchedAt READ watchedAt WRITE setWatchedAt NOTIFY watchedAtChanged)
    // Skip intro, recap and credits: 0 a button, 1 by itself, 2 off.
    Q_PROPERTY(int skipMode READ skipMode WRITE setSkipMode NOTIFY skipModeChanged)
    // Subtitle search: with the user's own OpenSubtitles key.
    Q_PROPERTY(bool subtitleSearch READ subtitleSearch NOTIFY subtitleSearchChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY stateChanged)
    Q_PROPERTY(bool checkingAges READ checkingAges NOTIFY stateChanged)
    Q_PROPERTY(bool lookupsPaused READ lookupsPaused WRITE setLookupsPaused NOTIFY lookupsPausedChanged)
    Q_PROPERTY(bool loaded READ loaded NOTIFY stateChanged)
    Q_PROPERTY(QString status READ status NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    Q_PROPERTY(bool none READ none NOTIFY stateChanged)
    Q_PROPERTY(int movieCount READ movieCount NOTIFY stateChanged)
    Q_PROPERTY(int seriesCount READ seriesCount NOTIFY stateChanged)
    // 0 = Movies, 1 = Series
    Q_PROPERTY(int section READ section WRITE setSection NOTIFY sectionChanged)
    // [{id, label, count}]; ids "continue", "favorites", "all", "c:<id>"
    Q_PROPERTY(QVariantList categories READ categories NOTIFY categoriesChanged)
    Q_PROPERTY(QString category READ category WRITE setCategory NOTIFY categoryChanged)
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)
    // False while the title grid is covered (by the home page).
    Q_PROPERTY(bool gridShown READ gridShown WRITE setGridShown NOTIFY gridShownChanged)
    // 0 server order, 1 recently added, 2 A–Z, 3 rating, 4 year
    Q_PROPERTY(int sort READ sort WRITE setSort NOTIFY sortChanged)
    Q_PROPERTY(QStringList sortNames READ sortNames CONSTANT)
    Q_PROPERTY(VodModel *items READ items CONSTANT)
    // Movies and series of every playlist together, each title once (Settings).
    Q_PROPERTY(bool combine READ combine WRITE setCombine NOTIFY combineChanged)
    // Up next: movies and episodes to play after this one (here or on the TV).
    Q_PROPERTY(QVariantList queue READ queue NOTIFY queueChanged)

public:
    VodService(UserLibrary *library, const QString &cacheDir, QObject *parent = nullptr);

    bool available() const { return m_mode != Mode::None || extrasOnly(); }
    bool loading() const { return m_loading; }
    bool loaded() const { return m_loaded || extrasOnly(); }
    // No playlist at all: the sources that are always there (free films, your own media) are read at
    // once, so Movies & series has something to offer before a playlist is added.
    void setStandalone(bool on);
    QString status() const { return m_status; }
    QString error() const { return m_error; }
    // Everything that's shown is in, and there's not one movie or series.
    bool none() const;
    // A series' episodes, asked of the server afresh (NewEpisodes). Not for
    // portals; done isn't called when it can't be known.
    void countEpisodes(const QString &id, std::function<void(int)> done);
    int movieCount() const { return int(m_movies.size()); }
    int seriesCount() const { return int(m_series.size()); }
    int section() const { return m_section; }
    void setSection(int s);
    QVariantList categories() const { return m_categoryList; }
    QString category() const { return m_category; }
    void setCategory(const QString &id);
    QString filter() const { return m_filter; }
    void setFilter(const QString &f);
    int sort() const { return m_sort; }
    void setSort(int s);
    QStringList sortNames() const;
    VodModel *items() const { return m_items; }

    // Parental lock: categories that are locked right now (section, id).
    // Their titles are left out of All, search and Continue watching.
    void setBlockedCategoryCheck(std::function<bool(int, const QString &)> check) { m_catBlocked = std::move(check); }
    // A kids profile: only these categories (section, id) are there at all.
    void setAllowedCategoryCheck(std::function<bool(int, const QString &)> check) { m_catAllowed = std::move(check); }
    // Is this title over the watcher's age limit? `limited` while there is one.
    // `checking` while ratings are still being looked up; `opened` says which
    // category is on screen, to look its up first; `prepare` is told of each
    // whole list (section, titles, a number that changes with them).
    void setAgeCheck(std::function<bool()> limited, std::function<bool(int, const VodItem &)> over,
                     std::function<bool()> checking = {}, std::function<void(int, const QString &)> opened = {},
                     std::function<void(int, const QVector<VodItem> &, quint64)> prepare = {})
    {
        m_prepare = std::move(prepare);
        m_limited = std::move(limited);
        m_overAge = std::move(over);
        m_checking = std::move(checking);
        m_opened = std::move(opened);
    }
    bool checkingAges() const { return m_limited && m_limited() && m_checking && m_checking(); }
    // More ratings are known: the lists take them in where you are.
    void refreshAges();
    // Something is playing: the background ratings lookups wait.
    bool lookupsPaused() const { return m_lookupsPaused; }
    void setLookupsPaused(bool paused)
    {
        if (paused == m_lookupsPaused) return;
        m_lookupsPaused = paused;
        emit lookupsPausedChanged();
    }
    // A certification the provider or TMDB gave.
    void setCertified(std::function<void(int, const VodItem &, const QString &)> told) { m_certified = std::move(told); }
    // Every category the provider has, [{id, label}] (for choosing a kids profile's).
    Q_INVOKABLE QVariantList allCategories(int section) const;
    Q_INVOKABLE void refresh();   // locks changed

    // From the loaded playlist. Called by Session.
    void setSource(const struct PlaylistResult &result);
    void clear();
    ~VodService() override;

    // ---- Several playlists as one catalogue ----------------------------------------
    // The other playlists' movies and series join these: a title several
    // sources have shows once and plays from the best of them (4K before
    // FHD before HD…), with the others to switch to. Its place, favorite and
    // watched mark belong to the title, whichever source played.
    bool combine() const { return m_combine; }
    void setCombine(bool on);
    void setOwnSource(const QString &playlistId, const QString &name) { m_ownId = playlistId; m_ownName = name; }
    // always: shown even with combining off, kept by clearExtraSources() and
    // replaced when added again (your own media: Plex, Jellyfin, Emby).
    void addExtraSource(const QString &playlistId, const QString &name, const struct PlaylistResult &result,
                        bool always = false);
    void clearExtraSources();                        // the other playlists' (not your own media)
    void removeExtraSource(const QString &playlistId);
    // Your own media's watched marks and resume points ([{kind: "movie" |
    // "episode", title, year, id (an episode's, as its page has it), seriesId, seriesTitle, seriesPoster,
    // season, episode, pos, dur, watched, at (ms)}]), as the server has them.
    // Relay's own newer progress wins; marks it set before are updated.
    void setServerMarks(const QString &source, const QVariantList &marks);
    // Is a playlist's account busy right now (a recording, multi-view…)?
    void setBusyCheck(std::function<bool(const QString &playlistId)> check) { m_busy = std::move(check); }
    // Your own media's trailers (OwnMedia::findTrailer): asked for, with a
    // movie's addresses, when its page opens; one found is its trailer (a
    // video address, which plays without yt-dlp).
    using TrailerFinder = std::function<void(const QStringList &urls, std::function<void(const QString &trailer)> done)>;
    void setTrailerFinder(TrailerFinder finder)
    {
        m_trailerFinder = std::move(finder);
        for (const auto &e : std::as_const(m_extras)) if (e.svc) e.svc->m_trailerFinder = m_trailerFinder;
    }
    // Where a title plays: [{index, playlistId, name, quality ("4K", "FHD", "HD", "SD" or ""), busy, best}].
    Q_INVOKABLE QVariantList sources(const QString &kind, const QString &id) const;
    // Plays a title or episode (as playback() describes) from its best
    // source, or from `sourceIndex` (sources()); answers with playbackReady()
    // or playbackProblem(). The descriptor carries sourceIndex, sourceCount
    // and sourceName.
    Q_INVOKABLE void startPlayback(const QVariantMap &details, int episodeIndex = -1, bool fromStart = false,
                                   int sourceIndex = -1);
    // The source to carry on from when those in `tried` (indexes) stopped: one
    // from a playlist not tried yet first (a provider's limits stop its other
    // copies too), best picture first; accounts busy recording are left alone.
    // -1: none left.
    Q_INVOKABLE int nextSource(const QString &kind, const QString &id, const QVariantList &tried) const;
    // Every place a title can be played from, also when it's only one:
    // [{index, playlistId, quality (0..4)}].
    QVariantList copies(const QString &kind, const QString &id) const;
    // A copy's address for the movie, or for an episode of its series ("": it hasn't one).
    void copyAddress(const QVariantMap &details, int episodeIndex, int sourceIndex, std::function<void(const QString &)> done);
    // Held back by the parental lock (or not known, so it can't be told).
    bool titleBlocked(const QString &kind, const QString &id) const;
    QString categoryNameOf(const QString &kind, const QString &id) const;
    // The same movie or episode from another source, carrying on at `position`.
    // `automatic` comes back in playbackReady()'s descriptor: nobody chose it.
    Q_INVOKABLE void switchSource(const QVariantMap &descriptor, int sourceIndex, double position, bool automatic = false);
    // "4K" / "FHD" / "HD" / "SD" from a title's tags: 4, 3, 2, 1; 0 when it doesn't say.
    static int qualityOf(const QString &title);

    QVariantList queue() const { return m_queue; }
    // Adds a playback() descriptor (false if it's already there).
    Q_INVOKABLE bool enqueue(const QVariantMap &descriptor);
    Q_INVOKABLE QVariantMap takeNext();             // {} when empty
    Q_INVOKABLE void removeFromQueue(int index);
    Q_INVOKABLE void clearQueue();

    Q_INVOKABLE void ensureLoaded();       // load on first use (cache or network)
    Q_INVOKABLE void reload();             // fetch again from the server
    // Let go of the loaded catalogue (a TV, a while after Movies & series
    // closed): the next ensureLoaded() reads it again from the saved copy.
    Q_INVOKABLE void release();
    // Fetch details for an item in the grid (row) or by kind/id; answers
    // with detailsReady(details). See VodParser for the keys; added here:
    // kind, id, key, favorite, pos, dur, watched, resumeIndex (series),
    // and per episode key, pos, dur, watched.
    Q_INVOKABLE void requestDetails(const QString &kind, const QString &id);
    // Just the wide picture for a title's big card on the browse home, ahead of its details (which
    // wait for the provider and then TMDB): TMDB's search alone, kept like the rest, so most answers
    // are already here. Answers with backdropReady(kind, id, url); the url empty when TMDB has none.
    Q_INVOKABLE void requestBackdrop(const QString &kind, const QString &id);
    Q_INVOKABLE QVariantMap rowAt(int row) const;
    // The browse home's rows for the current section: [{id, label, count, items:
    // [{id, kind, title, poster, year, rating, progress, watched, subtitle}]}],
    // Continue watching, Favorites, Recently added, Top rated, then the
    // provider's categories. id is a category for "See all" (recent/top: all, sorted).
    Q_INVOKABLE QVariantList shelves(int perRow = 24) const;
    // The For you page: Continue watching, For you's rows with movies and
    // series mixed (rows of the same name joined), then documentaries and
    // stand-up and specials from the provider's categories of that name.
    Q_INVOKABLE QVariantList forYouShelves(int perRow = 24) const;
    // The words of For you's threads (Martial arts, Anime…), for live TV on now.
    Q_INVOKABLE QStringList forYouThreads() const;
    // A poster's or backdrop's address for showing `width` pixels across:
    // TMDB pictures at the smallest size that covers it (see
    // TmdbClient::imageAtWidth), other addresses as they are.
    Q_INVOKABLE static QString picture(const QString &url, int width);

    // Descriptor for Player.playVod(). `episodeIndex` picks an episode of
    // a series. fromStart ignores saved progress.
    // "1 h 30 min" or "52 min" (the catalogue's running time) in seconds, or 0.
    static double lengthFromText(const QString &text);
    Q_INVOKABLE QVariantMap playback(const QVariantMap &details, int episodeIndex = -1,
                                     bool fromStart = false) const;
    // The episode after the one in `descriptor`, or {} at the end (or when
    // the series' episodes aren't loaded: requestNextEpisode loads them).
    Q_INVOKABLE QVariantMap nextEpisode(const QVariantMap &descriptor) const;
    // The same, loading the series' episodes first if they aren't (from
    // whichever playlist has the series): answers with nextEpisodeFound.
    Q_INVOKABLE void requestNextEpisode(const QVariantMap &descriptor);
    void findNextEpisode(const QVariantMap &descriptor, std::function<void(const QVariantMap &)> done);
    // In a series' details: the episode after `descriptor`'s (the next season's
    // first after a season's last), matched by its id or else its season and
    // number (another playlist's copy of the series names episodes differently).
    QVariantMap episodeAfter(const QVariantMap &details, const QVariantMap &descriptor) const;
    Q_INVOKABLE void saveProgress(const QVariantMap &descriptor, double position, double duration);
    int watchedAt() const { return m_watchedAt; }
    void setWatchedAt(int percent);
    int skipMode() const { return m_skipMode; }
    void setSkipMode(int mode);

    // Skip intro, recap and credits. A part to skip is {kind: "intro",
    // "recap" or "credits", start, end} in seconds (end 0: to the end).
    // The parts a movie or episode's own chapters name (from its chapter
    // list: [{title, time}]).
    Q_INVOKABLE static QVariantList skipsFromChapters(const QVariantList &chapters, double duration);
    // TheIntroDB's answer (by TMDB id) and IntroDB's (by IMDb id).
    static QVariantList skipsFromTheIntroDb(const QJsonObject &answer);
    static QVariantList skipsFromIntroDb(const QJsonObject &answer);
    // `first`, with the kinds it lacks taken from `more`.
    Q_INVOKABLE static QVariantList mergeSkips(const QVariantList &first, const QVariantList &more);
    // Looks the movie or episode up (TMDB for its ids; then TheIntroDB, then
    // IntroDB for what that lacks): answers with skipTimesFound.
    Q_INVOKABLE void requestSkipTimes(const QVariantMap &descriptor);
    // Subtitle search. searchSubtitles answers with subtitlesFound(key,
    // [{fileId, name, lang}], best first) or subtitleProblem(message);
    // fetchSubtitle with subtitleLoaded(cues, label). Cues: [{start, end,
    // text}] in seconds, from SRT or WebVTT text (parseSubtitles).
    void setOpenSubtitlesKey(const QString &key);
    bool subtitleSearch() const { return !m_openSubtitlesKey.isEmpty(); }
    Q_INVOKABLE void searchSubtitles(const QVariantMap &descriptor, const QString &language);
    Q_INVOKABLE void fetchSubtitle(int fileId, const QString &label);
    Q_INVOKABLE static QVariantList parseSubtitles(const QString &text);
    static QString subtitleText(const QByteArray &bytes);   // UTF-8, else Windows-1252
    // A subtitle file on this computer: its cues ([] if it has none).
    Q_INVOKABLE QVariantList readSubtitleFile(const QUrl &file) const;
    void setSubtitleService(const QString &base) { m_openSubtitles = base; }

    // Shared Continue watching. What this Relay's one watching got to lately
    // (its own, not what came from elsewhere): [{kind, title, year,
    // seriesTitle, season, episode, pos, dur, t, watched}], newest 200 of 60 days.
    QVariantList sharedProgress() const;
    // The same from another Relay at home or Trakt's paused list: each newer
    // than what's here is matched to this catalogue by title (and year) and
    // shows in Continue watching. Kept and tried again when the catalogue loads.
    void applySharedProgress(const QVariantList &entries, const QString &from);
    void forgetShared() { m_shared.clear(); }   // another profile now
    // Where the skip services are (tests point them at a local server).
    void setSkipServices(const QString &theIntroDb, const QString &introDb) { m_theIntroDb = theIntroDb; m_introDb = introDb; }
    Q_INVOKABLE void forgetProgress(const QString &key);   // remove from Continue watching
    Q_INVOKABLE void setWatched(const QVariantMap &descriptor, bool watched);
    Q_INVOKABLE bool toggleFavorite(const QString &kind, const QString &id);
    // My List ("movie" or "series"): to watch later, per profile, and on the profile's Trakt watchlist
    // when Trakt is connected. Returns whether the title is on it now.
    // Surprise me: a title of this page's kind the viewer hasn't watched, well rated when ratings are known,
    // that the profile may see ({} when there is none).
    Q_INVOKABLE QVariantMap surprise() const;
    // The language a title or category name says its sound is in ("de" for "DE - Title", "[GERMAN]"...), or "".
    static QString languageOf(const QString &title);
    // The best version (index into sources()) other than `except` that says it has sound in `code`, or -1.
    Q_INVOKABLE int sourceInLanguage(const QString &kind, const QString &id, const QString &code, int except) const;
    // The series this profile watches or has on My List, newest first: [{id, title, year, poster}].
    QVariantList watchedSeries(int limit = 40) const;
    // Series with a new episode this week (SeriesCalendar): their covers say so.
    void setNewEpisodes(const QSet<QString> &seriesIds);
    // The label a cover wears: "New episode" or "4K".
    QString badgeOf(const QString &kind, const VodItem &item) const;
    Q_INVOKABLE bool toggleMyList(const QString &kind, const QString &id);
    // Trakt's watchlist, [{kind, title, year}] (TraktService::parseWatchlist): what's new there comes
    // onto the list, what was taken off there goes off it, and what's only here goes up.
    void applyTraktWatchlist(const QVariantList &entries);
    // [{kind, id, title, poster, year}] matching `text`, movies then series.
    Q_INVOKABLE QVariantList search(const QString &text, int limit) const;
    // Search in your own words: titles or categories with any of
    // filter.words, of filter.kinds ("movie", "series"; none: both). Title
    // matches first, then more words, then rating. Like search().
    Q_INVOKABLE QVariantList searchAny(const QVariantMap &filter, int limit) const;

    // TMDB (posters and details for titles that come without them).
    void setTmdbKey(const QString &key);
    // Tries a key; answers with tmdbChecked(ok, message).
    Q_INVOKABLE void checkTmdbKey(const QString &key);

    // Trakt: what's watched there shows as watched here (TraktService::parseWatched()).
    void applyTraktWatched(const QVariantMap &watched);
    // Title as compared across services (provider tags removed, folded).
    static QString matchKey(const QString &title);

    // For you (ForYou): the catalogue, whether a title is out of bounds
    // (locked, or outside a kids profile), TMDB, and the rows to show after
    // Continue watching: [{label, picks: [(item id, reason)]}].
    const QVector<VodItem> &catalogue(int section) const { return section == 0 ? m_movies : m_series; }
    bool hiddenItem(int section, const VodItem &item) const { return blockedItem(section, item); }
    TmdbClient *tmdb() const { return m_tmdb; }
    struct PickRow { QString label; QVector<QPair<QString, QString>> picks; bool isThread = false; };   // isThread: named after a thread (Martial arts)
    void setPicks(std::function<QVector<PickRow>(int section)> picks) { m_picks = std::move(picks); }
    // Top lists and services (TopLists): shelves named after a list, of catalogue ids; credit: JustWatch's data.
    struct TopShelf { QString id, label; QStringList ids; bool credit = false; };
    void setTopShelves(std::function<QVector<TopShelf>(int section)> top) { m_top = std::move(top); }

signals:
    void availableChanged();
    void stateChanged();
    void lookupsPausedChanged();
    void sectionChanged();
    void categoriesChanged();
    void gridShownChanged();
    void categoryChanged();
    void filterChanged();
    void sortChanged();
    void detailsReady(const QVariantMap &details);
    void backdropReady(const QString &kind, const QString &id, const QString &url);
    void nextEpisodeFound(const QVariantMap &next);   // {} when there's none
    void continueChanged();                           // Continue watching gained the next episode
    void detailsFailed(const QString &kind, const QString &id, const QString &message);
    void tmdbChecked(bool ok, const QString &message);
    void tmdbKeyRejected();
    void tmdbKeyAccepted();
    // OpenSubtitles refused the key (401/403), and an answer that shows it works again.
    void openSubtitlesRefused();
    void openSubtitlesWorks();
    // Marked watched / not watched by hand (for Trakt).
    void watchedByHand(const QVariantMap &descriptor, bool watched);
    // A title went on or off My List ({kind, title, year}): Trakt's watchlist follows.
    void myListChanged(const QVariantMap &descriptor, bool on);
    // Every time where a movie or episode got to is kept (the watch history follows).
    void progressSaved(const QVariantMap &descriptor, double position, double duration, bool watched);
    void watchedAtChanged();
    void skipModeChanged();
    void subtitleSearchChanged();
    void subtitlesFound(const QString &key, const QVariantList &found);
    void subtitleLoaded(const QVariantList &cues, const QString &label);
    void subtitleProblem(const QString &message);
    void skipTimesFound(const QString &key, const QVariantList &skips);
    void combineChanged();
    void queueChanged();
    void playbackReady(const QVariantMap &descriptor);
    void playbackProblem(const QString &message);

private:
    enum class Mode { None, Xtream, M3u, Portal };
    struct Catalogue {
        QVector<VodItem> movies, series;
        QVector<VodParser::Category> movieCats, seriesCats;
        QStringList movieFolded, seriesFolded;
        QHash<QString, int> movieIndex, seriesIndex;
        QHash<QString, QVariantList> m3uEpisodes;
        QHash<QString, QVariantMap> portalInfo;
        QString error;
        bool fromCache = false;
    };

    void loadFromCacheOrNetwork(bool forceNetwork);
    void fetchFromServer(bool quiet);
    void applyCatalogue(Catalogue cat);
    void useM3uFallback(const QString &reason);
    // Stalker / MAC portal: every category's pages, a few at a time.
    void fetchFromPortal(bool quiet);
    static Catalogue portalCatalogueFromJson(const QByteArray &json);
    static QByteArray portalCatalogueToJson(const Catalogue &cat);
    void portalSeriesDetails(const VodItem &item, std::function<void(const QVariantMap &, const QString &)> done);
    void setStatus(const QString &status);
    void setError(const QString &error);
    void setLoading(bool loading);
    void rebuildCategories();
    void rebuild();
    struct Title { QString name; int year = 0; };
    static Title titleOf(const QVariantMap &progress);
    static bool sameTitle(const Title &a, const Title &b);
    QVector<VodModel::Row> continueRows() const;
    QVector<VodModel::Row> favoriteRows() const;
    QVector<VodModel::Row> listRows() const;
    QVector<VodModel::Row> savedRows(const QStringList &keys, bool list) const;
    void setOnMyList(const QString &kind, const QString &id, bool on, bool tell);
    const VodItem *find(const QString &kind, const QString &id) const;
    QVariantMap decorate(QVariantMap details, const QString &kind, const VodItem &item) const;
    QString cachePath(const QString &name) const;
    // Details out to the info screen, with TMDB's filled in where missing.
    void publish(const QVariantMap &details);
    // Posters for the grid from TMDB, shown rows first.
    void fillPosters();
    struct PosterAsk { QString kind, id, title, year; };
    void askPosters(quint64 gen, const std::shared_ptr<QVector<PosterAsk>> &list, int from);
    void markTraktMovies();
    void markTraktMovies(const QStringList &ids);
    static bool traktMovieWatched(const QHash<QString, QList<int>> &trakt, const VodItem &item);
    QHash<QString, QList<int>> m_traktMovies;            // title key -> years
    QHash<QString, QSet<QString>> m_traktEpisodes;       // title key -> "season:episode"
    QNetworkReply *get(const QString &action, const QString &extra = QString());

    UserLibrary *m_library;
    QString m_cacheRoot;
    QNetworkAccessManager *m_net;
    VodModel *m_items;
    TmdbClient *m_tmdb;

    Mode m_mode = Mode::None;
    XtreamParser::Credentials m_creds;
    QString m_account;                 // cache folder for this login
    QString m_portal;                  // PortalClient account (Mode::Portal)
    QVariantMap shelfItem(const VodModel::Row &r) const;

    // ---- several playlists ----
    struct SourceRef { int extra = -1; QString id; int quality = 0; QString lang; };   // extra -1: this playlist; lang: "de", from the title or category ("" when it doesn't say)
    struct Extra { QString playlistId, name; VodService *svc = nullptr; bool always = false; };
    int extraIndex(const VodService *svc) const {
        for (int i = 0; i < m_extras.size(); ++i) if (m_extras[i].svc == svc) return i;
        return -1;
    }
    bool extraShown(const Extra &e) const { return m_combine || e.always; }
    void applyServerMarks();
    void applyShared();
    // Titles by matchKey, built once per catalogue (cleaning every title is slow
    // on a TV): movies' indexes, and each series' first index.
    // Titles by matchKey, for finding what another Relay or a server watched.
    struct MatchIndex {
        QHash<QString, QVector<int>> movies;
        QHash<QString, int> series;
    };
    static MatchIndex matchIndexOf(const QVector<VodItem> &movies, const QVector<VodItem> &series);
    bool buildMatchIndex();   // false: being built, and the marks follow when it is
    MatchIndex m_match;
    quint64 m_catalogueSerial = 1, m_matchSerial = 0;   // which catalogue m_match is of
    bool m_matchBuilding = false;
    QHash<QString, QVariantList> m_shared;   // by where it came from
    QHash<QString, QVariantList> m_serverMarks;
    QVector<Extra> m_extras;
    QHash<QString, QVector<SourceRef>> m_sourcesOf;   // "movie:<id>" / "series:<id>": where it plays (first: its own details)
    QVector<VodItem> m_ownMovies, m_ownSeries;
    QHash<QString, int> m_ownMovieIndex, m_ownSeriesIndex;   // by id
    QVector<VodParser::Category> m_ownMovieCats, m_ownSeriesCats;
    QStringList m_ownMovieFolded, m_ownSeriesFolded;
    bool m_combine = true;
    QVariantList m_queue;
    bool m_isExtra = false;           // a helper holding another playlist's catalogue
    QString m_ownId, m_ownName;
    std::function<bool(const QString &)> m_busy;
    TrailerFinder m_trailerFinder;
    QHash<QString, QString> m_serverTrailers;          // movie id: its server's trailer ("" none)
    QSet<QString> m_askingTrailer;
    QSet<QString> m_askingBackdrop;   // "kind:id" being looked up for requestBackdrop()
    QStringList movieUrls(const QString &id) const;
    QTimer *m_mergeTimer = nullptr;
    // Shows the titles as they are now; false when the combined ones are
    // still being made in the background (they replace these when ready).
    bool merge();
    // merge()'s work, off the main thread (it took 15 s on a TV for 40,000
    // titles): each playlist's own lists in, the combined lists out.
    struct MergeSource {
        int extra = -1;                // -1: this playlist
        QString prefix;                // "@<playlist id>:" for another playlist's ids
        QVector<VodItem> movies, series;
        QVector<VodParser::Category> movieCats, seriesCats;
        QStringList movieFolded, seriesFolded;
    };
    struct Merged {
        QVector<VodItem> movies, series;
        QVector<VodParser::Category> movieCats, seriesCats;
        QStringList movieFolded, seriesFolded;
        QHash<QString, QVector<SourceRef>> sourcesOf;
        QHash<QString, int> movieAliases, seriesAliases;
        QHash<QString, int> movieIndex, seriesIndex;   // by id, aliases included
        int shared = 0;
    };
    static Merged combined(const QVector<MergeSource> &sources);
    quint64 m_mergeGeneration = 0;     // a background merge started before the latest is dropped
    bool m_fillAfterMerge = false;     // posters and Trakt marks wait for the combined lists
    VodService *serviceOf(const SourceRef &r) { return r.extra < 0 ? this : m_extras.value(r.extra).svc; }
    QString playlistOf(const SourceRef &r) const { return r.extra < 0 ? m_ownId : m_extras.value(r.extra).playlistId; }
    QString nameOf(const SourceRef &r) const { return r.extra < 0 ? m_ownName : m_extras.value(r.extra).name; }
    int bestSource(const QVector<SourceRef> &refs) const;
    void extraDetails(int extra, const QVariantMap &d);
    QHash<QString, std::function<void(const QVariantMap &)>> m_waitingExtra;
    QSet<QString> m_extraPages;       // "<extra>|kind:id" asked for by a title's page
    void detailsOf(const SourceRef &r, const QString &kind, std::function<void(const QVariantMap &)> done);
    void startPlaybackAt(const QVariantMap &details, int episodeIndex, bool fromStart, int sourceIndex, double start, bool automatic = false);   // "<extra>|kind:id" -> continue with its details
    QHash<QString, std::pair<qint64, QVariantMap>> m_recentDetails;   // "kind:id" -> (when, details)
    QHash<QString, QVariantMap> m_portalInfo;   // "movie:<id>" / "series:<id>" -> details
    QVector<Channel> m_m3uMovies, m_m3uEpisodes;
    quint64 m_generation = 0;

    bool m_loading = false;
    bool m_loaded = false;
    bool m_standalone = false;
    // No movies or series of this playlist's own, only the other sources' titles.
    // (Only with no playlist: a playlist of channels alone stays without movies, as a kids profile expects.)
    bool extrasOnly() const { return m_standalone && m_mode == Mode::None && (!m_movies.isEmpty() || !m_series.isEmpty()); }
    bool m_wanted = false;   // Movies & series asked for the catalogue (until let go)
    QString m_status, m_error;

    QVector<VodItem> m_movies, m_series;
    QVector<VodParser::Category> m_movieCats, m_seriesCats;
    QStringList m_movieFolded, m_seriesFolded;
    QHash<QString, int> m_movieIndex, m_seriesIndex;
    QHash<QString, QVariantList> m_m3uEpisodeMap;
    QHash<QString, QVariantMap> m_seriesDetails;   // cache, by series id

    int m_section = 0;
    bool m_gridShown = true, m_gridStale = false;
    int m_watchedAt = 90;
    int m_skipMode = 0;
    QString m_openSubtitlesKey;
    QString m_openSubtitles = QStringLiteral("https://api.opensubtitles.com/api/v1");
    QString m_theIntroDb = QStringLiteral("https://api.theintrodb.org/v2/media");
    QString m_introDb = QStringLiteral("https://api.introdb.app/segments");
    QHash<QString, QVariantList> m_skipTimes;   // by descriptor key, this run
    QString m_category = QStringLiteral("all");
    QString m_filter;
    int m_sort = 0;
    QVariantList m_categoryList;
    std::function<bool(int, const QString &)> m_catBlocked, m_catAllowed;
    std::function<bool()> m_limited;
    std::function<bool(int, const VodItem &)> m_overAge;
    std::function<bool()> m_checking;
    std::function<void(int, const QString &)> m_opened;
    bool m_updating = false;   // refreshAges(): the grid keeps your place
    bool m_wasChecking = false;
    // refreshAges() on a big list: asked a slice at a time, so no press waits.
    void ageSlice(qsizetype from, quint64 pass, quint64 serial, int section);
    void applyAges();
    quint64 m_agePass = 0;          // a newer look at the lists ends a slicing one
    bool m_sliced = false;          // m_shown is ready for the next count
    bool m_lookupsPaused = false;
    // Which of the page's titles an age limit allows, from counting the
    // categories: the home rows use it rather than ask 100,000 times again.
    QByteArray m_shown;
    const VodItem *m_shownOf = nullptr;
    void showRows(QVector<VodModel::Row> rows);
    std::function<void(int, const VodItem &, const QString &)> m_certified;
    std::function<void(int, const QVector<VodItem> &, quint64)> m_prepare;
    std::function<QVector<PickRow>(int)> m_picks;
    QSet<QString> m_newEpisodes;
    std::function<QVector<TopShelf>(int)> m_top;
    void inTurns(std::vector<std::function<void()>> steps);
    void nextTurn(const std::shared_ptr<std::vector<std::function<void()>>> &steps, size_t at, quint64 generation, quint64 serial);
    void putPoster(quint64 gen, const QString &kind, const QString &id, const QString &poster,
                   const QString &year = QString(), double rating = 0, int waited = 0);
    void dropLists();
public:
    bool gridShown() const { return m_gridShown; }
    void setGridShown(bool shown);
private:
    bool barredItem(int section, const VodItem &item) const {
        return m_catAllowed && !m_catAllowed(section, item.categoryId);
    }
    bool blockedItem(int section, const VodItem &item) const {
        return barredItem(section, item)
            || (m_catBlocked && !item.categoryId.isEmpty() && m_catBlocked(section, item.categoryId))
            || (m_overAge && m_overAge(section, item));
    }
};
