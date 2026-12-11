#include "Session.h"

#include "app/AppSettings.h"
#include "app/SecretStore.h"
#include "app/UserLibrary.h"
#include "record/ScheduleService.h"
#include "epg/EpgService.h"
#include "epg/PublicGuides.h"
#include "models/ChannelModel.h"
#include "models/Parallel.h"
#include "player/PlayerController.h"
#include "sources/PlaylistService.h"
#include "sources/SavedPlaylist.h"
#include "sources/XtreamParser.h"
#include "vod/VodService.h"
#include "sources/CatchupService.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QLocale>
#include <QTimer>
#include <QUrl>
#include <QtConcurrent>

#include <algorithm>
#include <utility>

#ifdef RELAY_WEBOS
#include <malloc.h>
#endif

namespace {

// Opened on the saved channels, Relay fetches the new list this long after,
// once the first channel is on, unless the saved list is younger than
// kSavedRecentSecs (a quick restart).
constexpr int kRefreshAfterSavedMs = 10000;
constexpr qint64 kSavedRecentSecs = 3600;

// What identifies a playlist's saved channels and puts their login back.
struct SavedSource {
    QByteArray key;
    QStringList secrets;                 // the password, then the username: kept out of the file
    XtreamParser::Credentials login;     // the server's, for movies and series, as a load sets it
};

// False when the active playlist's channels aren't saved: portals, playlist
// files (quick to read anyway), and, on a computer that keeps playlist
// addresses in its credential store, an address without a login Relay
// knows, since its channels' addresses may carry the same token.
bool savedSourceFor(const AppSettings::Source &s, SavedSource *out)
{
    QString description;
    if (s.type == QLatin1String("xtream")) {
        if (s.output == QLatin1String("portal") || s.server.trimmed().isEmpty()) return false;
        out->login.server = s.server;
        out->login.username = s.user;
        out->login.password = s.password;
        out->login.output = s.output;
        description = QStringLiteral("xtream\n%1\n%2")
                          .arg(XtreamParser::normalizeServer(out->login.server).toString(), out->login.output);
    } else if (s.type == QLatin1String("m3u")) {
        const QString location = s.m3u.trimmed();
        const QUrl url = QUrl::fromUserInput(location, QString(), QUrl::AssumeLocalFile);
        if (location.isEmpty() || url.isLocalFile()) return false;
        if (!XtreamParser::credentialsFromPlaylistUrl(url, &out->login)) {
            if (SecretStore::available()) return false;
            out->login = {};
        }
        description = QStringLiteral("m3u\n") + location;
    } else {
        return false;
    }
    out->secrets = {out->login.password, out->login.username};
    out->key = SavedPlaylist::sourceKey(description, out->secrets);
    return true;
}

} // namespace

Session::Session(AppSettings *settings, PlaylistService *playlists, ChannelModel *channels,
                 PlayerController *player, EpgService *epg, VodService *vod, CatchupService *catchup,
                 QObject *parent)
    : QObject(parent), m_settings(settings), m_playlists(playlists),
      m_channels(channels), m_player(player), m_epg(epg), m_vod(vod), m_catchup(catchup)
{
    connect(m_playlists, &PlaylistService::loaded, this, &Session::onLoaded);
    connect(m_playlists, &PlaylistService::failed, this, &Session::onFailed);
    connect(m_epg, &EpgService::guideUpdated, this, &Session::applyGuideMapping);
    connect(m_epg, &EpgService::guideUpdated, this, &Session::checkGuideZone);

    // Twice-daily guide refresh happens inside refresh(); just poll hourly.
    auto *timer = new QTimer(this);
    timer->setInterval(3600 * 1000);
    connect(timer, &QTimer::timeout, this, [this] {
        if (m_ready) refreshGuideIfNeeded(false);
    });
    timer->start();

    m_refreshTimer = new QTimer(this);
    m_refreshTimer->setSingleShot(true);
    m_refreshTimer->setInterval(kRefreshAfterSavedMs);
    connect(m_refreshTimer, &QTimer::timeout, this, [this] {
        m_refreshingSaved = true;
        reloadQuietly();
        if (!m_quiet) m_refreshingSaved = false;   // couldn't start now: the automatic refresh will
    });
    applyGuideSettings();
    connect(m_settings, &AppSettings::optionsChanged, this, &Session::applyGuideSettings);
    connect(m_settings, &AppSettings::sourceChanged, this, &Session::applyGuideSettings);
}

void Session::applyGuideSettings()
{
    m_epg->setRefreshHours(m_settings->guideRefreshHours());
    m_epg->setDaysAhead(m_settings->guideDaysAhead());
    m_epg->setOffsetMinutes(m_settings->guideOffsetMinutes());
}

QSet<QString> Session::chosenGuideIds() const
{
    QSet<QString> ids;
    if (!m_library) return ids;
    for (const QString &id : m_library->guideIds())
        if (!id.isEmpty() && id != QLatin1String("-")) ids.insert(id);
    return ids;
}

void Session::refreshGuideIfNeeded(bool force)
{
    m_epg->refresh(m_channels->originalChannels(), guideUrls(), force, chosenGuideIds());
}

QString Session::guideChoice(int globalIndex) const
{
    return m_library ? m_library->guideId(m_channels->keyAt(globalIndex)) : QString();
}

void Session::setGuideChoice(int globalIndex, const QString &guideId)
{
    const QString key = m_channels->keyAt(globalIndex);
    if (!m_library || key.isEmpty()) return;
    m_library->setGuideId(key, guideId);
    applyGuideMapping();
    // Listings for a guide channel that wasn't kept need another import.
    if (!guideId.isEmpty() && guideId != QLatin1String("-") && !m_epg->hasChannel(guideId))
        refreshGuideIfNeeded(false);
}

int Session::guideOffset(int globalIndex) const
{
    const QString key = m_channels->keyAt(globalIndex);
    if (m_library && m_library->guideOffsets().contains(key)) return m_library->guideOffset(key);
    const Channel *c = m_channels->channel(globalIndex);
    return c ? c->tvgShiftMinutes : 0;
}

void Session::setGuideOffset(int globalIndex, int minutes)
{
    const QString key = m_channels->keyAt(globalIndex);
    if (!m_library || key.isEmpty()) return;
    m_library->setGuideOffset(key, minutes);
    applyGuideMapping();
}

void Session::setPendingUserAgent(const QString &ua)
{
    m_pendingUserAgent = ua.trimmed();
    m_settings->setTransientUserAgent(m_pendingUserAgent);
}

bool Session::playlistDue() const
{
    const int hours = m_settings->playlistRefreshHours();
    return hours > 0 && m_ready && !m_playlists->busy() && m_loadedAt.isValid()
        && m_loadedAt.secsTo(QDateTime::currentDateTimeUtc()) >= qint64(hours) * 3600;
}

void Session::reloadQuietly()
{
    if (!m_ready || m_playlists->busy() || m_pending != Pending::None) return;
    const QString type = m_settings->sourceType();
    if (type != QLatin1String("m3u") && type != QLatin1String("xtream")) return;
    qInfo() << "Playlist: automatic refresh";
    m_loadedAt = QDateTime::currentDateTimeUtc();   // a failed try waits for the next interval
    m_quiet = true;
    loadFresh();
}

// The addresses typed in Settings (several allowed), then the playlist's own
// when there are none or "also use the playlist's guide" is on.
QStringList Session::guideUrls() const
{
    QStringList urls = AppSettings::splitAddresses(m_settings->epgOverride());
    if (urls.isEmpty() || m_settings->guideKeepOwn())
        for (const QString &u : AppSettings::splitAddresses(m_playlistGuideUrl))
            if (!urls.contains(u)) urls << u;
    // Free public guides for the countries whose channels the provider's guide misses.
    if (m_settings->guidePublicFill())
        for (const QString &country : m_settings->guideFillCountries()) {
            const QString s = PublicGuides::sourceFor(country);
            if (!s.isEmpty() && !urls.contains(s)) urls << s;
        }
    return urls;
}

void Session::applyGuideMapping()
{
    // Listings chosen by hand and per-channel time offsets, by position.
    QHash<int, QString> chosen;
    QHash<int, int> offsets;
    if (m_library) {
        for (auto it = m_library->guideIds().constBegin(); it != m_library->guideIds().constEnd(); ++it) {
            const int i = m_channels->indexOfKey(it.key());
            if (i >= 0) chosen.insert(i, it.value());
        }
        for (auto it = m_library->guideOffsets().constBegin(); it != m_library->guideOffsets().constEnd(); ++it) {
            const int i = m_channels->indexOfKey(it.key());
            if (i >= 0) offsets.insert(i, it.value());
        }
    }
    // Only the latest asked counts, and only for the channels it was asked about.
    const quint64 ticket = ++m_matchTicket;
    const quint64 serial = m_channels->playlistSerial();
    m_epg->resolveLater(m_channels->originalChannels(), chosen, offsets, this,
                        [this, ticket, serial](const QVector<QString> &ids) {
        if (ticket != m_matchTicket || serial != m_channels->playlistSerial()) return;
        m_channels->setEpgIds(ids);
        m_player->refreshProgram();
        if (m_epg->hasGuide()) {
            const int matched = int(std::count_if(ids.cbegin(), ids.cend(),
                                                  [](const QString &id) { return !id.isEmpty(); }));
            qInfo().noquote() << QStringLiteral("Guide: matched %1 of %2 channels")
                                     .arg(matched).arg(ids.size());
            m_lastGuideIds = ids;
            noteUnmatched(ids);
        }
    });
}

// The provider's guide in the wrong time zone: when comparing it with a public guide shows
// every title off by the same time, move the guide by that (the playlist-wide setting).
// Never over a time the household set, and undone for good when they undo it.
void Session::checkGuideZone()
{
    int ahead = 0;
    if (!m_epg->hasGuide() || !m_epg->detectedShift(&ahead) || m_settings->guideZoneUndone()) return;
    const int now = m_settings->guideOffsetMinutes();
    const int mine = m_settings->guideAutoOffset();
    if (ahead == 0) {                       // the times agree now: take back what Relay moved
        if (mine != 0 && now == mine) m_settings->setGuideOffsetMinutes(0);
        m_settings->setGuideAutoOffset(0);
        return;
    }
    if (now != 0 && now != mine) return;    // a time of their own
    const int want = -ahead;
    if (now != want) {
        qInfo().noquote() << QStringLiteral("Guide: times were %1 min off; moved them").arg(ahead);
        m_settings->setGuideOffsetMinutes(want);
    }
    m_settings->setGuideAutoOffset(want);
}

// Which countries the channels without a guide belong to (counts only in the log), and,
// when public guides are on, the ones worth downloading. A country once chosen stays: its
// channels are matched now, so they no longer count as missing.
void Session::noteUnmatched(const QVector<QString> &ids)
{
    const QVector<Channel> &channels = m_channels->originalChannels();
    QVector<bool> missing(channels.size());
    QHash<QString, int> byCountry;
    int none = 0, total = 0;
    for (int i = 0; i < channels.size() && i < ids.size(); ++i) {
        if (!ids[i].isEmpty()) continue;
        missing[i] = true;
        ++total;
        const QString c = PublicGuides::countryOf(channels[i]);
        if (c.isEmpty()) ++none; else ++byCountry[c];
    }
    QStringList shown;
    for (auto it = byCountry.cbegin(); it != byCountry.cend(); ++it)
        if (it.value() >= 25) shown << QStringLiteral("%1 %2").arg(it.key()).arg(it.value());
    qInfo().noquote() << QStringLiteral("Guide: %1 channels without one (no country %2; %3)")
                             .arg(total).arg(none).arg(shown.join(QStringLiteral(", ")));
    if (!m_settings->guidePublicFill()) return;
    QStringList chosen = m_settings->guideFillCountries();
    bool added = false;
    for (const QString &c : PublicGuides::countriesToFill(channels, missing))
        if (!chosen.contains(c)) { chosen << c; added = true; }
    if (!added) return;
    chosen.sort();
    m_settings->setGuideFillCountries(chosen);
    refreshGuideIfNeeded(false);
}

// Public guides were just switched on: choose their countries now, from the last mapping.
void Session::fillGuideGaps()
{
    if (m_ready && !m_lastGuideIds.isEmpty()) noteUnmatched(m_lastGuideIds);
}

void Session::refreshGuide()
{
    if (!m_ready) return;
    refreshGuideIfNeeded(true);
}

QString Session::storageDir(const QString &dataDir, const QString &id)
{
    return dataDir + QStringLiteral("/playlists/") + (id.isEmpty() ? QStringLiteral("new") : id);
}

void Session::prepareStorage(const QString &dataDir, const QString &activeId)
{
    const QString dir = storageDir(dataDir, activeId);
    QDir().mkpath(dir);
    // Before multiple playlists, the files sat in the data folder itself.
    if (activeId.isEmpty() || QFile::exists(dir + QStringLiteral("/library.json"))) return;
    bool moved = false;
    for (const char *name : {"library.json", "guide.sqlite", "guide.sqlite-wal", "guide.sqlite-shm"}) {
        const QString from = dataDir + QLatin1Char('/') + QLatin1String(name);
        if (QFile::exists(from) && QFile::rename(from, dir + QLatin1Char('/') + QLatin1String(name))) moved = true;
    }
    if (moved) qInfo().noquote() << "Playlists: moved this playlist's favorites and guide into" << QDir::toNativeSeparators(dir);
}

void Session::setStorage(UserLibrary *library, ScheduleService *schedule, const QString &dataDir)
{
    m_library = library;
    m_schedule = schedule;
    m_dataDir = dataDir;
}

void Session::switchStorage(const QString &id)
{
    // Where the time goes, said when it's long enough to notice.
    QElapsedTimer all, one;
    all.start();
    one.start();
    QStringList took;
    auto step = [&](const char *what) { took << QStringLiteral("%1 %2").arg(QLatin1String(what)).arg(one.restart()); };
    endQuietRefresh();
    m_digest.clear();
    m_playlists->cancel();
    m_epg->cancel();
    m_player->stopVod();
    m_player->reset();
    step("player");
    // The other playlists' titles go first, so the lists are redrawn once,
    // without them, not once as each goes.
    m_vod->clearExtraSources();
    m_vod->clear();
#ifdef RELAY_WEBOS
    // The movie lists are read again when Movies & series next opens, not
    // while the new channel list loads: together they took a TV's memory, and
    // it closed Relay. (After clear(), so it has nothing left to redraw.)
    m_vod->release();
#endif
    m_catchup->clear();
    step("movies");
    m_channels->setPlaylist(PlaylistResult{});
    step("channels");
    m_playlistGuideUrl.clear();
    m_summary.clear();
    emit summaryChanged();
    if (m_ready) { m_ready = false; emit readyChanged(); }
    step("screen");
    m_settings->setActive(id);
    step("source");
    const QString dir = storageDir(m_dataDir, id);
    QDir().mkpath(dir);
    if (m_library) m_library->setPath(dir + QStringLiteral("/library.json"));
    step("library");
    m_epg->setDatabase(dir + QStringLiteral("/guide.sqlite"));
    step("guide");
    if (m_schedule) m_schedule->setPlaylist(id);
    step("schedule");
    if (all.elapsed() > 150)
        qInfo().noquote() << QStringLiteral("Playlists: switching took %1 ms (%2)").arg(all.elapsed()).arg(took.join(QStringLiteral(", ")));
    qInfo().noquote() << "Playlists: now using" << m_settings->playlistName(id);
}

void Session::switchPlaylist(const QString &id)
{
    if (!m_settings->playlistIds().contains(id)) return;
    if (id == m_settings->activeId() && (m_ready || m_playlists->busy())) return;
    clearError();
    m_pending = Pending::None;
    m_pendingNew = false;
    switchStorage(id);
    reload();
}

void Session::switchPlaylistAndTune(const QString &id, const QString &channelKey)
{
    if (id == m_settings->activeId() && m_ready) {
        const int idx = m_channels->indexOfKey(channelKey);
        if (idx >= 0) m_player->tune(idx);
        return;
    }
    switchPlaylist(id);
    m_pendingTuneKey = channelKey;
}

void Session::addNewM3u(const QString &name, const QString &location, const QString &guideUrl)
{
    clearError();
    endQuietRefresh();
    m_pending = Pending::M3u;
    m_pendingNew = true;
    m_pendingName = name.trimmed().isEmpty() ? AppSettings::suggestName(location) : name.trimmed();
    m_pendingGuide = guideUrl.trimmed();
    m_pendingA = location;
    m_playlists->loadM3u(location);
}

void Session::addNewXtream(const QString &name, const QString &server, const QString &user,
                           const QString &password, const QString &output, const QString &guideUrl)
{
    clearError();
    endQuietRefresh();
    m_pending = Pending::Xtream;
    m_pendingNew = true;
    m_pendingName = name.trimmed().isEmpty() ? AppSettings::suggestName(server) : name.trimmed();
    m_pendingGuide = guideUrl.trimmed();
    m_pendingA = server;
    m_pendingB = user;
    m_pendingC = password;
    m_pendingD = output;
    m_playlists->loadXtream(server, user, password, output);
}

void Session::addM3u(const QString &location)
{
    clearError();
    endQuietRefresh();
    if (m_settings->activeId().isEmpty()) { addNewM3u(QString(), location, m_settings->epgOverride()); return; }
    m_pendingNew = false;
    m_pending = Pending::M3u;
    m_pendingA = location;
    m_playlists->loadM3u(location);
}

void Session::addXtream(const QString &server, const QString &user,
                        const QString &password, const QString &output)
{
    clearError();
    endQuietRefresh();
    if (m_settings->activeId().isEmpty()) { addNewXtream(QString(), server, user, password, output, QString()); return; }
    m_pendingNew = false;
    m_pending = Pending::Xtream;
    m_pendingA = server;
    m_pendingB = user;
    // An empty password on the settings screen means "keep the saved one".
    const bool keepSaved = password.isEmpty()
        && m_settings->sourceType() == QLatin1String("xtream");
    m_pendingC = keepSaved ? m_settings->xtreamPassword() : password;
    m_pendingD = output;
    m_playlists->loadXtream(server, user, m_pendingC, output);
}

void Session::reload()
{
    clearError();
    endQuietRefresh();
    m_pending = Pending::None;
    // Open on the channels saved after the last load; onLoaded() fetches the
    // new list in the background.
    const QString path = savedPath();
    SavedSource saved;
    if (!path.isEmpty() && QFile::exists(path) && savedSourceFor(m_settings->source(m_settings->activeId()), &saved)) {
        m_playlists->loadSaved(path, saved.key, saved.secrets, saved.login, [this] { loadFresh(); });
        return;
    }
    loadFresh();
}

bool Session::loadSavedChannels(const AppSettings::Source &source, const QString &dataDir, const QString &id,
                                PlaylistService *loader, std::function<void()> none)
{
    const QString path = storageDir(dataDir, id) + QStringLiteral("/channels.saved");
    SavedSource saved;
    if (!QFile::exists(path) || !savedSourceFor(source, &saved)) return false;
    loader->loadSaved(path, saved.key, saved.secrets, saved.login, std::move(none));
    return true;
}

void Session::loadFresh()
{
    if (m_settings->sourceType() == QLatin1String("m3u"))
        m_playlists->loadM3u(m_settings->m3uLocation());
    else if (m_settings->sourceType() == QLatin1String("xtream"))
        m_playlists->loadXtream(m_settings->xtreamServer(), m_settings->xtreamUser(),
                                m_settings->xtreamPassword(), m_settings->xtreamOutput());
}

void Session::endQuietRefresh()
{
    m_quiet = false;
    m_refreshingSaved = false;
    if (m_refreshTimer) m_refreshTimer->stop();
}

QString Session::savedPath() const
{
    const QString id = m_settings->activeId();
    if (m_dataDir.isEmpty() || id.isEmpty()) return QString();
    return storageDir(m_dataDir, id) + QStringLiteral("/channels.saved");
}

void Session::saveChannels(const PlaylistResult &result)
{
    const QString path = savedPath();
    SavedSource saved;
    if (path.isEmpty() || result.channels.isEmpty() || !result.portalAccount.isEmpty()
        || !savedSourceFor(m_settings->source(m_settings->activeId()), &saved))
        return;
    PlaylistResult copy = result;
    // With a login the server lists the movies and series itself (VodService).
    if (!saved.login.username.isEmpty()) {
        copy.vodMovies.clear();
        copy.vodEpisodes.clear();
    }
    (void)QtConcurrent::run([path, copy = std::move(copy), saved]() mutable {
        if (!SavedPlaylist::save(path, copy, saved.key, saved.secrets))
            qWarning().noquote() << "Playlist: couldn't save the channel list for the next start";
#ifdef RELAY_WEBOS
        // Reading a large playlist leaves the C library holding what it used
        // (115 MB after a 100 MB M3U): hand it back to the TV, which judges
        // apps by what they hold.
        copy = PlaylistResult{};
        trimMemory();
#endif
    });
}

void Session::removePlaylist()
{
    removePlaylistById(m_settings->activeId());
}

void Session::removePlaylistById(const QString &id)
{
    if (id.isEmpty()) return;
    const bool active = id == m_settings->activeId();
    if (active) {
        endQuietRefresh();
        m_digest.clear();
        m_playlists->cancel();
        m_epg->cancel();
        m_channels->setPlaylist(PlaylistResult{});
        m_playlistGuideUrl.clear();
        m_summary.clear();
        emit summaryChanged();
        m_player->stopVod();
        m_player->reset();
        m_vod->clear();
        m_catchup->clear();
        if (m_ready) { m_ready = false; emit readyChanged(); }
        // Let go of the files before deleting them.
        const QString temp = storageDir(m_dataDir, QString());
        QDir().mkpath(temp);
        if (m_library) m_library->setPath(temp + QStringLiteral("/library.json"));
        m_epg->setDatabase(temp + QStringLiteral("/guide.sqlite"));
    }
    m_settings->removePlaylist(id);
    QDir(storageDir(m_dataDir, id)).removeRecursively();
    qInfo().noquote() << "Playlists: removed" << id;
    // Carry on with another playlist, if there is one.
    if (active && !m_settings->playlistIds().isEmpty()) switchPlaylist(m_settings->playlistIds().first());
}

void Session::clearError() { setError(QString()); }

QVariantMap Session::splitXtreamLink(const QString &text) const
{
    XtreamParser::Credentials c;
    if (!XtreamParser::credentialsFromPastedLink(text, &c)) return {};
    return {{QStringLiteral("server"), c.server}, {QStringLiteral("user"), c.username},
            {QStringLiteral("pass"), c.password}, {QStringLiteral("output"), c.output}};
}

void Session::setError(const QString &e)
{
    if (m_lastError == e) return;
    m_lastError = e;
    emit lastErrorChanged();
}

void Session::onLoaded(const PlaylistResult &result)
{
    // Opened on the saved channels: they count as loaded when they were saved.
    m_loadedAt = result.savedAt.isValid() ? result.savedAt : QDateTime::currentDateTimeUtc();
    if (m_quiet) {
        // Automatic refresh: swap the channels in underneath what's playing.
        m_quiet = false;
        m_refreshingSaved = false;
        saveChannels(result);
        if (!result.digest.isEmpty() && result.digest == m_digest) {
            // The same channels: nothing on screen changes.
            qInfo().noquote() << QStringLiteral("Playlist: refreshed, %1 channels, no changes")
                                     .arg(result.channels.size());
            return;
        }
        m_digest = result.digest;
        const QString current = m_channels->keyAt(m_player->currentIndex());
        const QString previous = m_channels->keyAt(m_player->previousIndex());
        const Channel *was = m_channels->channel(m_player->currentIndex());
        const QString url = was ? was->url : QString();
        const QString group = m_channels->groupName(m_channels->currentGroup());
        m_channels->setPlaylist(result);
        const int g = m_channels->groupIndex(group);
        if (g >= 0) m_channels->setCurrentGroup(g);
        m_catchup->setSource(result);
        m_playlistGuideUrl = result.epgUrl;
        applyGuideMapping();
        m_player->rebindAfterReload(current, previous, url);
        refreshGuideIfNeeded(result.guideIsNew);
        qInfo().noquote() << QStringLiteral("Playlist: refreshed, %1 channels").arg(result.channels.size());
        return;
    }
    // Only remember a new playlist once it has actually worked.
    if (m_pendingNew && m_pending != Pending::None) {
        const QString id = m_settings->createPlaylist(m_pendingName);
        switchStorage(id);
        if (!m_pendingGuide.isEmpty()) m_settings->setEpgOverride(m_pendingGuide);
        m_settings->setUserAgent(m_pendingUserAgent);
        m_pendingUserAgent.clear();
        m_settings->setBackupServers(std::exchange(m_pendingBackups, QString()));
        m_pendingNew = false;
    }
    if (m_pending == Pending::M3u) m_settings->saveM3u(m_pendingA);
    else if (m_pending == Pending::Xtream)
        m_settings->saveXtream(m_pendingA, m_pendingB, m_pendingC, m_pendingD);
    m_pending = Pending::None;
    m_pendingC.clear();

    m_channels->setPlaylist(result);
    m_catchup->setSource(result);
    m_playlistGuideUrl = result.epgUrl;

    const QLocale locale;
    m_summary = tr("%1 live channels").arg(locale.toString(result.channels.size()));
    if (!result.xtreamServer.isEmpty())
        m_summary += tr(" · movies and series from the server");
    else if (result.skippedMovies + result.skippedSeries > 0)
        m_summary += tr(" · %1 movies and %2 episodes")
                         .arg(locale.toString(result.skippedMovies), locale.toString(result.skippedSeries));
    emit summaryChanged();
    applyGuideMapping();   // the stored guide shows up instantly
    if (!m_ready) { m_ready = true; emit readyChanged(); }
    // A channel asked for while switching (a reminder or multi-view tile
    // from this playlist) opens instead of the last one.
    if (!m_pendingTuneKey.isEmpty() && m_channels->indexOfKey(m_pendingTuneKey) >= 0)
        m_settings->setLastChannelUrl(m_pendingTuneKey);
    m_pendingTuneKey.clear();
    m_player->restoreAfterLoad();
    m_vod->setSource(result);
    refreshGuideIfNeeded(result.guideIsNew);

    m_digest = result.digest;
    if (!result.savedAt.isValid()) {   // just downloaded
        m_refreshTimer->stop();
        saveChannels(result);
        return;
    }
    // Opened on the saved channels: the new list comes in the background.
    const qint64 age = result.savedAt.secsTo(QDateTime::currentDateTimeUtc());
    if (age < 0 || age >= kSavedRecentSecs) m_refreshTimer->start();
    else qInfo().noquote() << QStringLiteral("Playlist: saved %1 minutes ago, not fetched again yet").arg(age / 60);
}

void Session::onFailed(const QString &message)
{
    if (m_quiet) {      // an automatic refresh that didn't work: carry on with what we have
        m_quiet = false;
        qWarning().noquote() << "Playlist: automatic refresh failed:" << message;
        // After opening on the saved channels this is the start's own load:
        // say so (an expired login, say), without taking the channels away.
        if (std::exchange(m_refreshingSaved, false))
            setError(tr("Couldn't refresh the channel list: %1").arg(message));
        return;
    }
    m_pending = Pending::None;
    m_pendingNew = false;
    m_pendingTuneKey.clear();
    m_pendingC.clear();
    setError(message);
}
