#pragma once

#include "Programme.h"
#include "sources/Channel.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QFuture>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QVariantList>

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

class EpgStore;
class QNetworkAccessManager;
class QTemporaryFile;

// Owns the TV guide: downloads XMLTV, imports it on a worker thread into
// SQLite, maps playlist channels to guide channels, and answers now/next
// questions quickly from a small cache.
class EpgService : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(QString status READ status NOTIFY stateChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY stateChanged)
    Q_PROPERTY(bool hasGuide READ hasGuide NOTIFY guideUpdated)
    Q_PROPERTY(int programmeCount READ programmeCount NOTIFY guideUpdated)
    Q_PROPERTY(QDateTime lastUpdated READ lastUpdated NOTIFY guideUpdated)

public:
    struct NowNext {
        bool hasNow = false;
        bool hasNext = false;
        Programme now;
        Programme next;
    };

    // What the importer keeps: guide channels matching these playlist
    // tvg-ids or normalized names. Everything else in the file is skipped.
    struct Wanted {
        QSet<QString> tvgIds;   // lowercase
        QSet<QString> names;    // EpgMatcher::normalize()
    };

    explicit EpgService(const QString &databasePath, QObject *parent = nullptr);
    ~EpgService() override;

    bool busy() const { return m_busy; }
    QString status() const { return m_status; }
    QString lastError() const { return m_lastError; }
    bool hasGuide() const { return m_programmeCount > 0; }
    int programmeCount() const { return m_programmeCount; }
    QDateTime lastUpdated() const { return m_lastUpdated; }
    // How far the provider's times run ahead of the public guides' (minutes), when the last
    // import could tell by comparing them; false when it couldn't.
    bool detectedShift(int *minutes) const { if (m_shiftKnown && minutes) *minutes = m_shift; return m_shiftKnown; }

    // Imports the guide files at `urls` (http(s), file:// or local paths;
    // earlier ones win when two list the same channel) for these channels,
    // unless the stored guide is already fresh for the same sources and
    // channels. `extraIds` are guide channels to keep whatever the playlist
    // says (listings chosen by hand).
    void refresh(const QVector<Channel> &channels, const QStringList &urls, bool force,
                 const QSet<QString> &extraIds = {});
    // How often refresh() re-downloads, how far ahead listings are kept, and
    // minutes to move every listing by (shown times, not stored ones).
    void setRefreshHours(int hours) { m_refreshAfter = qMax(1, hours) * 3600; }
    void setDaysAhead(int days) { m_keepFuture = qint64(qBound(1, days, 14)) * 24 * 3600; }
    void setOffsetMinutes(int minutes);
    Q_INVOKABLE void cancel();
    // Closes the database. Call while the application object still exists
    // (main() wires it to aboutToQuit); afterwards every query returns nothing.
    void shutdown();
    // Use another guide database (another playlist's). Stops any update.
    void setDatabase(const QString &path);

    // Guide channel id for each playlist channel ("" when there's no match).
    // `overrides` (by position) are listings chosen by hand: a guide channel
    // id, or "-" for none. `offsets` (by position, minutes) move a channel's
    // listings; they travel inside the returned id (see withOffset).
    QVector<QString> resolve(const QVector<Channel> &channels,
                             const QHash<int, QString> &overrides = {},
                             const QHash<int, int> &offsets = {}) const;
    // resolve() for a big playlist without holding the screen: matched on another
    // thread, then done(ids) here. A small one is answered before this returns.
    // On a TV, 19,000 channels held the screen for 3 seconds.
    void resolveLater(const QVector<Channel> &channels, const QHash<int, QString> &overrides,
                      const QHash<int, int> &offsets, QObject *context,
                      std::function<void(const QVector<QString> &)> done);
    static QString withOffset(const QString &id, int minutes);
    // Guide ids Relay makes up for event channels, from their names ("event:12"): one programme each.
    static bool isEventId(const QString &id) { return id.startsWith(QLatin1String("event:")); }
    static QString baseId(const QString &epgId);
    qint64 offsetSecs(const QString &epgId) const;   // the playlist's plus the channel's
    bool hasChannel(const QString &id) const;        // listings stored for this guide channel
    // Guide channels to pick from: [{id, name}] matching `text`.
    Q_INVOKABLE QVariantList guideChannels(const QString &text, int limit = 200) const;

    NowNext nowNext(const QString &epgId) const;
    QVector<Programme> range(const QString &epgId, qint64 from, qint64 to) const;
    QVector<Programme> search(const QString &text, int limit) const;
    // EpgStore::searchAny from now on (`from`, `to`: Unix seconds, 0: from
    // now / any time), in the guide's corrected times.
    // The event channels' entries (title matching any of `words`; none: all) that start before `to`
    // (0: any time) and end after `from`, soonest first.
    QVector<Programme> events(const QStringList &words, qint64 from, qint64 to, int limit) const;
    QVector<Programme> searchAny(const QStringList &words, qint64 from, qint64 to, qint64 minLen, qint64 maxLen, int limit) const;
    // The same two, away from the screen when the guide is big.
    // Programmes with `text` in the title that ended in the last `days` days, latest first.
    void searchPastLater(const QString &text, int days, int limit, QObject *context,
                         std::function<void(const QVector<Programme> &)> done);
    void searchLater(const QString &text, int limit, QObject *context,
                     std::function<void(const QVector<Programme> &)> done);
    void searchAnyLater(const QStringList &words, qint64 from, qint64 to, qint64 minLen, qint64 maxLen, int limit,
                        QObject *context, std::function<void(const QVector<Programme> &)> done);
    // For the guide grid: programmes overlapping [fromMs, toMs) as a list of
    // {title, subTitle, desc, category, episode, start, stop} (ms since epoch).
    Q_INVOKABLE QVariantList programmes(const QString &epgId, double fromMs, double toMs) const;

    static Wanted wantedFor(const QVector<Channel> &channels);
    static QString fingerprint(const QVector<Channel> &channels, const QString &url);
    static QString fingerprint(const QVector<Channel> &channels, const QStringList &urls,
                               const QSet<QString> &extraIds);

signals:
    void stateChanged();
    void guideUpdated();
    void importFailed(const QString &message);

private:
    // Runs a search on a worker with its own connection to the guide.
    void onWorker(std::function<QVector<Programme>(const EpgStore &)> query, QObject *context,
                  std::function<void(const QVector<Programme> &)> done);
    struct ImportResult {
        bool ok = false;
        int programmes = 0;
        QString error;
        QString warning;
    };
    static ImportResult runImport(const QStringList &files, const QString &databasePath,
                                  const Wanted &wanted, const QHash<QString, QString> &meta,
                                  const QHash<QString, QString> &fillOf, const QHash<QString, Wanted> &fillWanted,
                                  qint64 keepFuture,
                                  std::shared_ptr<std::atomic_bool> cancelled,
                                  const std::function<void(int)> &progress);

    // What refresh() works out from the channels: whether the stored guide still
    // fits them, and if not, what to keep from the new one.
    struct Check {
        QString print;
        bool current = false;
        Wanted wanted;
        QHash<QString, Wanted> fill;   // country -> what its public guide keeps
    };
    static Check check(const QVector<Channel> &channels, const QStringList &sources, const QSet<QString> &extraIds,
                       const QString &storedPrint, bool recent, bool force);
    void refreshChecked(const QStringList &sources, bool force, const Check &c);
    void startImport(const QStringList &files, const Wanted &wanted,
                     const QHash<QString, QString> &meta);
    // Fetches sources[index…] one after another, then imports what arrived.
    void fetchNext(quint64 gen, const QStringList &sources, int index, QStringList files,
                   QStringList problems, const Wanted &wanted, const QHash<QString, QString> &meta);
    void setState(bool busy, const QString &status);
    void finish(const ImportResult &result);
    void reloadStats();
    static QVector<QString> match(const EpgStore &store, const QVector<Channel> &channels,
                                  const QHash<int, QString> &overrides, const QHash<int, int> &offsets,
                                  QHash<QString, Programme> *events = nullptr);

    QString m_dbPath;
    std::unique_ptr<EpgStore> m_store;     // main-thread reader
    QNetworkAccessManager *m_net = nullptr;
    std::vector<std::unique_ptr<QTemporaryFile>> m_downloads;
    qint64 m_refreshAfter = 12 * 3600;
    qint64 m_keepFuture = 8 * 24 * 3600;
    qint64 m_offsetSecs = 0;
    std::shared_ptr<std::atomic_bool> m_cancelled;
    quint64 m_generation = 0;
    quint64 m_checkTicket = 0;              // the latest refresh()
    QList<QFuture<void>> m_matching;        // running ones, waited for before the database module goes
    QString m_pendingFingerprint;
    QHash<QString, QString> m_fillOf;        // downloaded file -> the country it fills in
    QHash<QString, Wanted> m_fillWanted;     // country -> the channels it may fill
    QElapsedTimer m_importClock;

    bool m_busy = false;
    QString m_status;
    QString m_lastError;
    int m_programmeCount = 0;
    QDateTime m_lastUpdated;
    bool m_shiftKnown = false;
    int m_shift = 0;

    mutable QHash<QString, Programme> m_events;   // event channels' own guide entries, by their made-up id
    struct CacheEntry { NowNext value; qint64 validUntil = 0; };
    mutable QHash<QString, CacheEntry> m_cache;
};
