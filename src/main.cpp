#include "app/AppSettings.h"
#include "app/Backup.h"
#include "app/SetupTour.h"
#include "app/Activity.h"
#include "app/LaunchLink.h"
#include "app/Translations.h"
#include "app/SecretStore.h"
#include "app/Fonts.h"
#include "app/Log.h"
#include "app/Session.h"
#include "app/Trakt.h"
#include "app/Updater.h"
#include "app/RemoteInput.h"
#include "app/Gamepads.h"
#include "app/PhoneRemote.h"
#include "app/TvPower.h"
#include "app/Report.h"
#include "app/Servers.h"
#include "app/Subscriptions.h"
#include "vod/AgeRatings.h"
#include "vod/ThemeBlocks.h"
#include "vod/Previews.h"
#include "vod/Trailers.h"
#include "cast/CastService.h"
#include "app/UserLibrary.h"
#include "app/Parental.h"
#include "app/ProfilePictures.h"
#include "app/Notices.h"
#include "app/SignInNotices.h"
#include "vod/NewEpisodes.h"
#include "app/Profiles.h"
#include "app/WatchHistory.h"
#include "app/Ai.h"
#include "vod/ForYou.h"
#include "vod/TopLists.h"
#include "vod/SeriesCalendar.h"
#include "vod/FreeFilms.h"
#include "media/OwnMedia.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include "app/OtherPlaylists.h"
#include "epg/EpgService.h"
#include "models/ChannelModel.h"
#ifdef RELAY_WEBOS
#include "TvPlatform.h"   // platform/webos/app: SDL's window and the TV's player
#include "TvVideo.h"
#include <QEventLoop>
#include <QQmlComponent>
#include <QQmlIncubator>
#include <memory>
#else
#include "player/MpvItem.h"
#endif
#include "player/Failover.h"
#include "player/ChannelHealth.h"
#include "player/PlayerController.h"
#include "sources/PlaylistService.h"
#include "sources/ChannelLogos.h"
#include "sources/ProviderTest.h"
#include "sources/XtreamParser.h"
#include "vod/VodService.h"
#include "sources/CatchupService.h"
#include "record/ScheduleService.h"

#include <openssl/opensslv.h>
#if OPENSSL_VERSION_MAJOR >= 3
#include <openssl/provider.h>
#endif
#include <QCommandLineParser>
#include <QNetworkAccessManager>
#include <QNetworkDiskCache>
#include <QUrl>
#include <QUrlQuery>
#include <QQmlNetworkAccessManagerFactory>
#include <QDir>
#include <QSettings>
#include <QStandardPaths>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSurfaceFormat>
#include <QSysInfo>
#include <QTimer>

#include <clocale>

#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
#include <QStyleHints>
#endif
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#endif

namespace {
// Channel logos and posters are kept on disk (up to 300 MB), so the movie
// grid doesn't download every poster again on each visit.
class CachedNetworkFactory : public QQmlNetworkAccessManagerFactory
{
public:
    explicit CachedNetworkFactory(QString dir) : m_dir(std::move(dir)) {}
    QNetworkAccessManager *create(QObject *parent) override
    {
        auto *nam = new QNetworkAccessManager(parent);
        auto *cache = new QNetworkDiskCache(nam);
        cache->setCacheDirectory(m_dir);
        cache->setMaximumCacheSize(300LL * 1024 * 1024);
        nam->setCache(cache);
        nam->setTransferTimeout(20000);
        return nam;
    }
private:
    QString m_dir;
};
// A dark title bar in Relay's colours, whatever the system theme.
void darkTitleBar(QWindow *window)
{
#ifdef Q_OS_WIN
    if (!window) return;
    const HWND hwnd = reinterpret_cast<HWND>(window->winId());
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
    // Windows 11: the exact background colour (#0A0C10) and light text.
    const COLORREF caption = RGB(0x0A, 0x0C, 0x10);
    const COLORREF text = RGB(0xE8, 0xEA, 0xEE);
    DwmSetWindowAttribute(hwnd, 35 /* DWMWA_CAPTION_COLOR */, &caption, sizeof caption);
    DwmSetWindowAttribute(hwnd, 34 /* DWMWA_BORDER_COLOR */, &caption, sizeof caption);
    DwmSetWindowAttribute(hwnd, 36 /* DWMWA_TEXT_COLOR */, &text, sizeof text);
#else
    Q_UNUSED(window);
#endif
}
#ifdef RELAY_WEBOS
// Main.qml, loaded and built while the event loop keeps running. Returns the
// window (the caller's to delete), or nothing if the screens couldn't be made.
QObject *buildScreens(QQmlEngine &engine, const QVariantMap &initial)
{
    QEventLoop wait;
    QQmlComponent component(&engine);
    // By its address: Qt crashes building a loadFromModule() component in slices.
    component.loadUrl(QUrl(QStringLiteral("qrc:/qt/qml/Relay/Main.qml")), QQmlComponent::Asynchronous);
    QElapsedTimer waited;
    waited.start();
    while (!component.isReady() && !component.isError() && waited.elapsed() < 60000)
        QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents);
    if (!component.isReady()) {
        qWarning().noquote() << "Screens: couldn't load them" << component.status() << component.errorString();
        return nullptr;
    }
    struct Incubator : QQmlIncubator {
        explicit Incubator(QEventLoop &loop) : QQmlIncubator(Asynchronous), done(loop) {}
        void statusChanged(Status s) override { if (s == Ready || s == Error) done.quit(); }
        QEventLoop &done;
    } incubator(wait);
    QQmlIncubationController controller;
    engine.setIncubationController(&controller);
    QTimer slices;
    QObject::connect(&slices, &QTimer::timeout, &slices, [&controller] { controller.incubateFor(20); });
    slices.start(5);
    incubator.setInitialProperties(initial);
    component.create(incubator);
    if (incubator.isLoading()) wait.exec();
    engine.setIncubationController(nullptr);
    if (!incubator.isReady()) {
        for (const QQmlError &e : incubator.errors()) qWarning().noquote() << "Screens:" << e.toString();
        return nullptr;
    }
    // From here the window builds whatever is made later, between its frames.
    if (auto *window = qobject_cast<QQuickWindow *>(incubator.object()))
        engine.setIncubationController(window->incubationController());
    return incubator.object();
}
#endif
} // namespace

int main(int argc, char *argv[])
{
#if OPENSSL_VERSION_MAJOR >= 3
    // Qt's QCryptographicHash (used by the picture disk cache on several threads) loads
    // OpenSSL's "default" provider for every hash and unloads it again. Each unload that
    // takes the last reference tears the provider's algorithms out of the shared method
    // store while another thread may be walking it (TLS handshake, decoder setup): the
    // rare TV crash in libcrypto on "QNetworkAccessM". Holding one reference for the whole
    // run means those unloads only drop a count. retain_fallbacks keeps OpenSSL's own
    // automatic loading of the default provider, as Qt does.
    static OSSL_PROVIDER *const keepDefaultProvider = OSSL_PROVIDER_try_load(nullptr, "default", 1);
    Q_UNUSED(keepDefaultProvider);
#endif
    QElapsedTimer startup;   // where the time goes before the first picture, for the log
    startup.start();
#ifdef RELAY_WEBOS
    if (!tvPrepare()) return 1;
    Backup::setRestart(tvRestartApp);
    SecretStore::useFile(QString::fromLocal8Bit(tvLoginsFile()));   // no system store on the TV
#endif
    // libmpv renders through OpenGL, so the scene graph must use OpenGL too
    // (Qt 6 defaults to Direct3D on Windows and Metal on macOS).
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
    QSurfaceFormat fmt = QSurfaceFormat::defaultFormat();
#ifdef Q_OS_MACOS
    fmt.setVersion(3, 2);
    fmt.setProfile(QSurfaceFormat::CoreProfile);
#endif
    // Ask to be told when the graphics card resets (a driver fault, a driver
    // update): Qt then rebuilds the picture instead of drawing into a dead
    // OpenGL context.
    fmt.setOption(QSurfaceFormat::ResetNotification);
    QSurfaceFormat::setDefaultFormat(fmt);

    // Interface size (Settings): everything Relay draws is scaled by Qt, so
    // it has to be known before the application object exists.
    if (!qEnvironmentVariableIsSet("QT_SCALE_FACTOR")) {
        const int percent = QSettings(QStringLiteral("Relay"), QStringLiteral("Relay"))
                                .value(QStringLiteral("ui/scale"), AppSettings::defaultUiScale()).toInt();
        if (percent != 100 && percent >= 75 && percent <= 200)
            qputenv("QT_SCALE_FACTOR", QByteArray::number(percent / 100.0, 'f', 2));
    }

    QGuiApplication app(argc, argv);
    // Started from a link (relay://guide, relay://search?q=news, a TV's launch parameters) while Relay
    // is already running: tell that one and leave.
    QString launchLink;
    for (const QString &arg : app.arguments().mid(1))
        if (LaunchLink::parse(arg).valid()) { launchLink = arg; break; }
    if (!launchLink.isEmpty() && LaunchLink::forward(launchLink)) return 0;
    QGuiApplication::setOrganizationName(QStringLiteral("Relay"));
    QGuiApplication::setApplicationName(QStringLiteral("Relay"));
    QGuiApplication::setApplicationVersion(QStringLiteral(RELAY_VERSION));
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    // Relay is always dark: dark window frame and controls on every system.
    QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Dark);
#endif
    QGuiApplication::setWindowIcon(QIcon(QStringLiteral(":/icons/relay.png")));
    useBundledFonts();   // Inter on every system; the system's fonts for scripts it lacks

    // mpv requires the C numeric locale (Qt may have changed it).
    std::setlocale(LC_NUMERIC, "C");

    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dataDir);
    Log::install(dataDir);
    qInfo().noquote() << QStringLiteral("Relay %1 · Qt %2 · %3")
                             .arg(QGuiApplication::applicationVersion(), QString::fromLatin1(qVersion()),
                                  QSysInfo::prettyProductName());
    qInfo().noquote() << "Data folder:" << QDir::toNativeSeparators(dataDir);
    {
        // Settings that can't be saved are lost without a word otherwise (a file
        // another user owns, a full disk): say so where it can be found.
        QSettings probe;
        if (!probe.isWritable()) qWarning().noquote() << "Settings: can't be saved to" << QDir::toNativeSeparators(probe.fileName());
    }

    QCommandLineParser cli;
    cli.addHelpOption();
    cli.addVersionOption();
    QCommandLineOption playlistOpt(QStringLiteral("playlist"),
                                   QStringLiteral("Open this M3U URL or file and remember it."),
                                   QStringLiteral("location"));
    QCommandLineOption fullscreenOpt(QStringLiteral("fullscreen"), QStringLiteral("Start fullscreen."));
    QCommandLineOption shotOpt(QStringLiteral("screenshot"),
                               QStringLiteral("Developer: save a window capture to <file> and quit."),
                               QStringLiteral("file"));
    QCommandLineOption shotDelayOpt(QStringLiteral("screenshot-delay"),
                                    QStringLiteral("Developer: milliseconds before the capture."),
                                    QStringLiteral("ms"), QStringLiteral("4000"));
    QCommandLineOption shotCountOpt(QStringLiteral("screenshot-count"),
                                    QStringLiteral("Developer: take <n> captures, one per delay."),
                                    QStringLiteral("n"), QStringLiteral("1"));
    cli.addOptions({playlistOpt, fullscreenOpt, shotOpt, shotDelayOpt, shotCountOpt});
    cli.process(app);

    QQuickStyle::setStyle(QStringLiteral("Basic"));

    // A backup chosen in Settings → Restore is put in place before anything
    // opens the files it replaces.
    Backup::applyPending(dataDir);

    auto *settings = new AppSettings(&app);
    // Nothing of these reaches the log.
    auto hideLogins = [settings] {
        for (const QString &id : settings->playlistIds()) {
            const AppSettings::Source s = settings->source(id);
            Log::hidePlaylist(settings->playlistName(id));
            Log::hideAddress(s.m3u);
            Log::hideAddress(s.server);
            Log::hideSecret(s.user);
            Log::hideSecret(s.password);
            for (const QString &b : AppSettings::splitServers(settings->backupServersFor(id))) Log::hideAddress(b);
        }
        Log::hideSecret(settings->tmdbKey());
        Log::hideSecret(settings->openSubtitlesKey());
    };
    QObject::connect(settings, &AppSettings::playlistsChanged, &app, hideLogins);
    QObject::connect(settings, &AppSettings::sourceChanged, &app, hideLogins);
    QObject::connect(settings, &AppSettings::tmdbKeyChanged, &app, hideLogins);
    QObject::connect(settings, &AppSettings::openSubtitlesKeyChanged, &app, hideLogins);
    hideLogins();
    Log::maskPrevious();
    // Each playlist's addresses (its backups), and the one that worked last.
    auto servers = Servers::instance();
    auto setServers = [settings, servers] {
        for (const QString &id : settings->playlistIds())
            servers->setPlaylist(id, settings->playlistName(id), settings->primaryServer(id),
                                 AppSettings::splitServers(settings->backupServersFor(id)), settings->serverIndex(id));
        servers->removeOthers(settings->playlistIds());
    };
    QObject::connect(settings, &AppSettings::playlistsChanged, &app, setServers);
    QObject::connect(settings, &AppSettings::sourceChanged, &app, setServers);
    QObject::connect(servers, &Servers::switched, &app, [settings](const QString &id, const QString &, int index) { settings->setServerIndex(id, index); });
    setServers();   // an older Relay left it as it was
    auto *playlists = new PlaylistService(&app);
    // Each playlist has its own favorites/locks/progress and guide database.
    Session::prepareStorage(dataDir, settings->activeId());
    const QString playlistDir = Session::storageDir(dataDir, settings->activeId());
    auto *library = new UserLibrary(playlistDir + QStringLiteral("/library.json"), &app);
    auto *channels = new ChannelModel(&app);
    channels->setLibrary(library);
    channels->setNameCleaning(settings->cleanNames(), settings->nameRules());
    auto *logos = new LogoService(dataDir, &app);
    QObject::connect(logos, &LogoService::indexChanged, channels, [logos, channels] { channels->setLogoIndex(logos->index()); });
    QObject::connect(settings, &AppSettings::openLogosChanged, logos, [settings, logos] { logos->setEnabled(settings->openLogos()); });
    logos->setEnabled(settings->openLogos());
    QObject::connect(settings, &AppSettings::nameCleaningChanged, channels, [settings, channels] {
        channels->setNameCleaning(settings->cleanNames(), settings->nameRules());
    });
    QObject::connect(&app, &QCoreApplication::aboutToQuit, library, &UserLibrary::saveNow);
    auto *player = new PlayerController(channels, settings, &app);

    auto *epg = new EpgService(playlistDir + QStringLiteral("/guide.sqlite"), &app);
    channels->setEpg(epg);
    // Close the guide database while the application still exists; Qt's SQL
    // module needs it (otherwise a warning is printed on exit).
    QObject::connect(&app, &QCoreApplication::aboutToQuit, epg, &EpgService::shutdown);
    player->setEpg(epg);

    auto *vod = new VodService(library, dataDir + QStringLiteral("/vod"), &app);
    vod->setTmdbKey(settings->tmdbKey());
    auto *profiles = new Profiles(&app);
    library->setProfile(Profiles::fileSuffix(profiles->current()), !profiles->kids());
    settings->setProfileSuffix(Profiles::fileSuffix(profiles->current()));
    TraktService::setStartProfile(profiles->current());
    auto *trakt = new TraktService(&app);
    auto *history = new WatchHistory(dataDir, &app);
    history->setProfile(Profiles::fileSuffix(profiles->current()));
    history->setDevice(settings->tv() ? QStringLiteral("tv") : QStringLiteral("pc"));
    QObject::connect(&app, &QCoreApplication::aboutToQuit, history, &WatchHistory::saveNow);
    QObject::connect(vod, &VodService::progressSaved, history, &WatchHistory::record);
    QObject::connect(vod, &VodService::watchedByHand, history, [history](const QVariantMap &d, bool watched) {
        if (!watched) history->markWatched(d, false);
    });
    QObject::connect(trakt, &TraktService::watchedFetched, history, &WatchHistory::importTrakt);
    QObject::connect(history, &WatchHistory::thumbed, trakt, &TraktService::rate);

    // Your own media: Plex, Jellyfin and Emby beside the provider's movies and series.
    auto *media = new OwnMedia(vod, &app);
    QObject::connect(vod, &VodService::progressSaved, media, &OwnMedia::played);
    QObject::connect(vod, &VodService::watchedByHand, media, &OwnMedia::markedByHand);
    vod->setTrailerFinder([media = QPointer<OwnMedia>(media)](const QStringList &urls, std::function<void(const QString &)> done) {
        if (media) media->findTrailer(urls, std::move(done));
        else done(QString());
    });
    // AI with your own key: the playlists' logins and servers never go out.
    auto *ai = new AiService(&app);
    ai->setPrivateWords([settings, media] {
        QStringList words;
        for (const QString &id : settings->playlistIds()) {
            const AppSettings::Source src = settings->source(id);
            words << src.user << src.password << src.server << QUrl(src.server).host();
            const QUrl m3u(src.m3u);
            words << m3u.host() << m3u.userName() << m3u.password();
            for (const auto &item : QUrlQuery(m3u).queryItems()) words << item.second;
            for (const QString &server : AppSettings::splitServers(settings->backupServersFor(id)))
                words << server << QUrl(server).host();
        }
        words << media->privateWords();
        return words;
    });
    QObject::connect(trakt, &TraktService::watchedFetched, vod, &VodService::applyTraktWatched);
    QObject::connect(vod, &VodService::watchedByHand, trakt, &TraktService::markWatched);
    QObject::connect(vod, &VodService::myListChanged, trakt, &TraktService::watchlist);
    QObject::connect(trakt, &TraktService::watchlistFetched, vod, &VodService::applyTraktWatchlist);
    QObject::connect(settings, &AppSettings::tmdbKeyChanged, vod, [vod, settings] { vod->setTmdbKey(settings->tmdbKey()); });
    vod->setOpenSubtitlesKey(settings->openSubtitlesKey());
    QObject::connect(settings, &AppSettings::openSubtitlesKeyChanged, vod, [vod, settings] { vod->setOpenSubtitlesKey(settings->openSubtitlesKey()); });
    auto *parental = new Parental(channels, library, &app);
    player->setParental(parental);
    vod->setBlockedCategoryCheck([parental](int section, const QString &id) {
        return parental->categoryBlocked(section, id);
    });
    QObject::connect(parental, &Parental::changed, vod, &VodService::refresh);
    // A kids profile sees only its own groups and categories.
    channels->setGroupFilter([profiles, settings](const QString &group) {
        return profiles->groupAllowed(settings->activeId(), group);
    });
    // For you: recommendations from the catalogue, per profile.
    auto *forYou = new ForYou(dataDir, vod, history, trakt, ai, &app);
    // Top 10, Trending, the streaming services and classics, from TMDB's lists.
    auto *topLists = new TopLists(dataDir, vod, vod->tmdb(), &app);
    // The next episodes of the series each profile watches, and which had a new one this week.
    // Public-domain films from the Internet Archive, beside the provider's (and with no provider).
    auto *freeFilms = new FreeFilms(dataDir, vod, &app);
    freeFilms->setEnabled(settings->freeFilms());
    QObject::connect(settings, &AppSettings::freeFilmsChanged, freeFilms, [freeFilms, settings] { freeFilms->setEnabled(settings->freeFilms()); });
    QTimer::singleShot(3000, freeFilms, [freeFilms] { freeFilms->refresh(); });   // the saved list, and a new one a week on
    auto *calendar = new SeriesCalendar(dataDir, vod, vod->tmdb(), &app);
    calendar->setProfile(Profiles::fileSuffix(profiles->current()));
    forYou->setProfile(Profiles::fileSuffix(profiles->current()));
    // Age limits: what each title is certified for, and who may see it.
    auto *ages = new AgeRatings(dataDir + QStringLiteral("/vod"), vod->tmdb(), &app);
    vod->setCertified([ages](int section, const VodItem &item, const QString &certification) {
        ages->record(section, item, certification);
    });
    // Ratings are only needed when some profile has a limit.
    auto anyLimit = [profiles] {
        const QStringList ids = profiles->ids();
        return std::any_of(ids.begin(), ids.end(), [profiles](const QString &id) { return profiles->limit(id) > 0; });
    };
    // Hidden themes: what TMDB lists under them, read for the themes any profile hides.
    auto *themes = new ThemeBlocks(dataDir + QStringLiteral("/vod"), vod->tmdb(), &app);
    auto readThemes = [themes, profiles] { themes->setWanted(profiles->allHiddenThemes()); };
    QObject::connect(profiles, &Profiles::hiddenChanged, themes, readThemes);
    QObject::connect(profiles, &Profiles::listChanged, themes, readThemes);
    QTimer::singleShot(15000, themes, readThemes);
    QObject::connect(themes, &ThemeBlocks::changed, vod, [vod] { vod->refreshAges(); });
    QObject::connect(profiles, &Profiles::hiddenChanged, vod, [vod] { vod->refreshAges(); });
    vod->setAgeCheck([profiles] { return profiles->limit(profiles->current()) > 0 || profiles->hidesFreeFilms() || !profiles->hiddenThemes(profiles->current()).isEmpty(); },
                     [profiles, settings, ages, themes](int section, const VodItem &item) {
        if (themes->hides(section, item, profiles->hiddenThemes(profiles->current()))) return true;
        if (profiles->hidesFreeFilms() && item.id.startsWith(QLatin1String("@free-films:"))) return true;
        if (profiles->limit(profiles->current()) <= 0) return false;
        const int age = ages->ageOf(section, item);
        if (age == AgeRatings::kNotReady) return true;
        return profiles->overLimit(settings->activeId(), section, item.categoryId, age);
    },
                     [ages] { return ages->busy(); },
                     [ages](int section, const QString &categoryId) { ages->setFirst(section, categoryId); },
                     [ages, anyLimit](int section, const QVector<VodItem> &items, quint64 serial) {
        if (anyLimit()) ages->prepare(section, items, serial);
    });
    QObject::connect(vod, &VodService::lookupsPausedChanged, ages, [ages, vod] { ages->setPaused(vod->lookupsPaused()); });
    QObject::connect(ages, &AgeRatings::changed, vod, [profiles, vod] {
        if (profiles->limit(profiles->current()) > 0) vod->refreshAges();
    });
    // Looked up before a kids profile opens: the list is read in the
    // background soon after start, a new playlist or a first limit.
    auto *warm = new QTimer(&app);
    warm->setSingleShot(true);
    warm->setInterval(20000);
    QObject::connect(warm, &QTimer::timeout, vod, [vod, settings, anyLimit] {
        if (anyLimit() && !settings->tmdbKey().isEmpty()) {
            vod->ensureLoaded();
            vod->refreshAges();   // a list already there is gone through now
        }
    });
    auto warmSoon = [warm] { warm->start(); };
    QObject::connect(settings, &AppSettings::sourceChanged, warm, warmSoon);
    QObject::connect(profiles, &Profiles::allowedChanged, warm, warmSoon);
    QObject::connect(profiles, &Profiles::listChanged, warm, warmSoon);
    warm->start();
    vod->setAllowedCategoryCheck([profiles, settings](int section, const QString &id) {
        return profiles->vodCategoryAllowed(settings->activeId(), section, id);
    });
    QObject::connect(profiles, &Profiles::currentChanged, vod, [vod] { vod->forgetShared(); });
    QObject::connect(profiles, &Profiles::currentChanged, &app, [=] {
        library->setProfile(Profiles::fileSuffix(profiles->current()), !profiles->kids());
        trakt->setProfile(profiles->current());
        history->setProfile(Profiles::fileSuffix(profiles->current()));
        forYou->setProfile(Profiles::fileSuffix(profiles->current()));
        calendar->setProfile(Profiles::fileSuffix(profiles->current()));
        parental->lock();
        // Before the lists reload: what's on may be hidden from this profile, and the
        // channel picked then must not be remembered as the last profile's.
        settings->setProfileSuffix(Profiles::fileSuffix(profiles->current()));
        channels->reloadLibrary();
        vod->refresh();
        // Its own last channel; with none yet, nothing: the channel list opens.
        const QString mine = settings->lastChannelUrl();
        if (mine.isEmpty()) player->leaveLive();
        else if (mine != channels->keyAt(player->currentIndex()) || channels->isBarred(player->currentIndex())) player->restoreAfterLoad();
    });
    QObject::connect(profiles, &Profiles::allowedChanged, &app, [=] {
        channels->reloadLibrary();
        vod->refresh();
    });
    auto *catchup = new CatchupService(channels, &app);
    auto *schedule = new ScheduleService(
        channels, epg, dataDir,
        QDir(QStandardPaths::writableLocation(QStandardPaths::MoviesLocation)).filePath(QStringLiteral("Relay")),
        settings->activeId(), &app);
    schedule->setProfile(profiles->current());
    QObject::connect(profiles, &Profiles::currentChanged, schedule, [schedule, profiles] { schedule->setProfile(profiles->current()); });
    QObject::connect(&app, &QCoreApplication::aboutToQuit, schedule, &ScheduleService::shutdown);
    // The bell: each profile's notices.
    auto *notices = new Notices(dataDir, &app);
    notices->setProfile(profiles->current());
    QObject::connect(profiles, &Profiles::currentChanged, notices, [notices, profiles] { notices->setProfile(profiles->current()); });
    // Whatever can be signed out of (Trakt, a key, a playlist's login, a media server) says so in the
    // bell until it works again.
    auto *signIns = new SignInNotices(notices, [profiles] { return profiles->ids(); },
                                      [profiles](const QString &id) { return profiles->isKids(id); }, &app);
    QObject::connect(trakt, &TraktService::signInLost, signIns, [signIns](const QString &profile) { signIns->lostFor(profile, QStringLiteral("trakt")); });
    QObject::connect(trakt, &TraktService::signInOk, signIns, [signIns](const QString &profile) { signIns->okFor(profile, QStringLiteral("trakt")); });
    QObject::connect(vod, &VodService::tmdbKeyRejected, signIns, [signIns] { signIns->lost(QStringLiteral("tmdb")); });
    QObject::connect(vod, &VodService::tmdbKeyAccepted, signIns, [signIns] { signIns->ok(QStringLiteral("tmdb")); });
    QObject::connect(vod, &VodService::openSubtitlesRefused, signIns, [signIns] { signIns->lost(QStringLiteral("opensubtitles")); });
    QObject::connect(vod, &VodService::openSubtitlesWorks, signIns, [signIns] { signIns->ok(QStringLiteral("opensubtitles")); });
    QObject::connect(ai, &AiService::keyRefused, signIns, [signIns](const QString &provider) { signIns->lost(QStringLiteral("ai"), provider); });
    QObject::connect(ai, &AiService::keyWorks, signIns, [signIns](const QString &provider) { signIns->ok(QStringLiteral("ai"), provider); });
    QObject::connect(media, &OwnMedia::signInLost, signIns, [signIns](const QString &id, const QString &name) { signIns->lost(QStringLiteral("media"), id, name); });
    QObject::connect(media, &OwnMedia::signInOk, signIns, [signIns](const QString &id) { signIns->ok(QStringLiteral("media"), id); });
    // A reminder that came due is kept: seen when it popped up, unseen when
    // someone else was watching.
    auto keepReminder = [notices](const QString &profile, const QVariantMap &item, bool seen) {
        notices->add(profile, QStringLiteral("reminder"), item.value(QStringLiteral("id")).toString(),
                     {{QStringLiteral("title"), item.value(QStringLiteral("title"))},
                      {QStringLiteral("channelName"), item.value(QStringLiteral("channelName"))},
                      {QStringLiteral("channelKey"), item.value(QStringLiteral("channelKey"))},
                      {QStringLiteral("playlistId"), item.value(QStringLiteral("playlistId"))},
                      {QStringLiteral("start"), item.value(QStringLiteral("start"))},
                      {QStringLiteral("stop"), item.value(QStringLiteral("stop"))}}, seen);
    };
    QObject::connect(schedule, &ScheduleService::reminderDue, notices, [keepReminder](const QVariantMap &item) {
        keepReminder(item.value(QStringLiteral("profile")).toString(), item, true);
    });
    QObject::connect(schedule, &ScheduleService::reminderMissed, notices, [keepReminder](const QVariantMap &item) {
        keepReminder(item.value(QStringLiteral("profile")).toString(), item, false);
    });
    player->setCatchup(catchup);
    auto *session = new Session(settings, playlists, channels, player, epg, vod, catchup, &app);
    session->setStorage(library, schedule, dataDir);
    auto *others = new OtherPlaylists(settings, dataDir, &app);
    // A dead channel carries on from another copy of it.
    auto *failover = new Failover(channels, player, settings, library, others, &app);
    failover->setParental(parental);
    auto *health = new ChannelHealth(channels, settings, dataDir, &app);
    channels->setHealthLookup([health](int i) { return health->stateOf(i); });
    QObject::connect(health, &ChannelHealth::changed, channels, &ChannelModel::healthChanged);
    failover->setHealthCheck([health](const QString &pid, const QString &key) { return int(health->state(pid, key)); });
    failover->setBusyCheck([schedule](const QString &playlistId) { return schedule->recordingFrom(playlistId); });

    // Movies & series from every playlist as one catalogue: the other
    // playlists' logins (an M3U without one is read for its movie entries).
    vod->setBusyCheck([schedule](const QString &playlistId) { return schedule->recordingFrom(playlistId); });
    auto extrasGen = std::make_shared<int>(0);
    auto refreshVodExtras = [vod, settings, extrasGen] {
        ++*extrasGen;
        const int gen = *extrasGen;
        vod->setOwnSource(settings->activeId(), settings->activeName());
        vod->clearExtraSources();
        // Switching playlists asks several times over: the others are added
        // once, after the last, and after the switch has been drawn (together
        // they held a TV's screen).
#ifdef RELAY_WEBOS
        constexpr int kAfter = 300;
#else
        constexpr int kAfter = 0;
#endif
        QTimer::singleShot(kAfter, vod, [vod, settings, extrasGen, gen] {
            if (gen != *extrasGen) return;
            for (const QString &id : settings->playlistIds()) {
                if (id == settings->activeId()) continue;
                const AppSettings::Source src = settings->source(id);
                const QString name = settings->playlistName(id);
                PlaylistResult r;
                XtreamParser::Credentials c;
                if (src.type == QLatin1String("xtream") && !src.server.isEmpty()) {
                    r.xtreamServer = src.server; r.xtreamUser = src.user; r.xtreamPassword = src.password;
                } else if (src.type == QLatin1String("m3u") && !src.m3u.isEmpty()
                           && XtreamParser::credentialsFromPlaylistUrl(QUrl::fromUserInput(src.m3u), &c)) {
                    r.xtreamServer = c.server; r.xtreamUser = c.username; r.xtreamPassword = c.password;
                } else if (src.type == QLatin1String("m3u") && !src.m3u.isEmpty()) {
                    // A whole playlist to read: only once Movies & series are opened.
                    auto start = [vod, id, name, url = src.m3u, gen, extrasGen] {
                        if (gen != *extrasGen) return;
                        auto *loader = new PlaylistService(vod);
                        QObject::connect(loader, &PlaylistService::loaded, vod, [vod, loader, id, name, gen, extrasGen](const PlaylistResult &res) {
                            loader->deleteLater();
                            if (gen == *extrasGen) vod->addExtraSource(id, name, res);
                        });
                        QObject::connect(loader, &PlaylistService::failed, loader, &QObject::deleteLater);
                        loader->loadM3u(url);
                    };
                    // And only while playlists are combined: otherwise its titles are
                    // never shown, and a TV downloaded all of them for nothing.
                    auto ready = [vod] { return vod->combine() && (vod->loaded() || vod->loading()); };
                    if (ready()) { start(); continue; }
                    auto once = std::make_shared<std::pair<QMetaObject::Connection, QMetaObject::Connection>>();
                    auto when = [start, ready, once, gen, extrasGen] {
                        const bool stale = gen != *extrasGen;   // the playlists were gone through again since
                        if (!once->first || (!stale && !ready())) return;
                        QObject::disconnect(once->first);
                        QObject::disconnect(once->second);
                        once->first = {};
                        if (!stale) start();
                    };
                    once->first = QObject::connect(vod, &VodService::stateChanged, vod, when);
                    once->second = QObject::connect(vod, &VodService::combineChanged, vod, when);
                    continue;
                } else {
                    continue;   // a portal: not combined (yet)
                }
                vod->addExtraSource(id, name, r);
            }
        });
    };
    QObject::connect(settings, &AppSettings::playlistsChanged, vod, refreshVodExtras);
    QObject::connect(settings, &AppSettings::sourceChanged, vod, refreshVodExtras);
    QObject::connect(session, &Session::readyChanged, vod, refreshVodExtras);
    // With no playlist, free films are read at once (the first screen offers them).
    auto standalone = [vod, settings] { vod->setStandalone(!settings->hasSource()); };
    QObject::connect(settings, &AppSettings::playlistsChanged, vod, standalone);
    QObject::connect(settings, &AppSettings::sourceChanged, vod, standalone);
    standalone();
    refreshVodExtras();

    qmlRegisterType<MpvItem>("Relay.Video", 1, 0, "MpvVideo");
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Settings", settings);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Playlists", playlists);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Channels", channels);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Player", player);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Session", session);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Epg", epg);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Vod", vod);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Trakt", trakt);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Ai", ai);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "ForYou", forYou);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "TopLists", topLists);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "SeriesCalendar", calendar);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Media", media);
    auto *updates = new Updater(&app);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Updates", updates);
    QObject::connect(updates, &Updater::tokenRefused, signIns, [signIns] { signIns->lost(QStringLiteral("updates")); });
    QObject::connect(updates, &Updater::tokenWorks, signIns, [signIns] { signIns->ok(QStringLiteral("updates")); });
    auto *report = new Report(settings, updates->repository(), &app);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Report", report);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Servers", Servers::instance());
    auto *subscriptions = new Subscriptions(settings, &app);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Subscriptions", subscriptions);
    QObject::connect(subscriptions, &Subscriptions::accountRefused, signIns,
                     [signIns](const QString &id, const QString &name) { signIns->lost(QStringLiteral("playlist"), id, name); });
    QObject::connect(subscriptions, &Subscriptions::accountFine, signIns, [signIns](const QString &id) { signIns->ok(QStringLiteral("playlist"), id); });
    // Remotes, game controllers and the phone remote all come in here.
    auto *remote = new RemoteInput(&app);
    app.installEventFilter(remote);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Remote", remote);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Gamepads", new Gamepads(remote, &app));
    auto *phone = new PhoneRemote(remote, &app);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Phone", phone);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "TvPower", new TvPower(&app));
    // Shared Continue watching: with the other Relays at home (same profile
    // name), and Trakt's paused list.
    phone->setContinueProvider([vod, profiles] {
        return QJsonObject{{QStringLiteral("profile"), profiles->currentName()},
                           {QStringLiteral("profiles"), profiles->shareable()},
                           {QStringLiteral("entries"), QJsonArray::fromVariantList(vod->sharedProgress())}};
    });
    QObject::connect(vod, &VodService::progressSaved, phone, [phone] { phone->continueChanged(); });
    QObject::connect(phone, &PhoneRemote::sharedContinue, vod, [vod, profiles](const QString &id, const QJsonObject &shared) {
        profiles->heard(id, shared.value(QLatin1String("profiles")).toArray());
        if (shared.value(QLatin1String("profile")).toString() == profiles->currentName())
            vod->applySharedProgress(shared.value(QLatin1String("entries")).toArray().toVariantList(), QStringLiteral("relay:") + id);
    });
    QObject::connect(trakt, &TraktService::playbackFetched, vod, [vod](const QVariantList &entries) { vod->applySharedProgress(entries, QStringLiteral("trakt")); });
    // The phone's Test (setup): sign in with the provider, answer in plain words.
    auto *providerTest = new ProviderTest(&app);
    QObject::connect(phone, &PhoneRemote::testRequested, providerTest, [phone, providerTest](const QVariantMap &p) {
        providerTest->run(p, [phone](const ProviderTest::Result &r) { phone->setTestResult(r.ok, r.message); });
    });
    auto *trailers = new Trailers(&app);
    trailers->setProfile(profiles->current());
    QObject::connect(profiles, &Profiles::currentChanged, trailers, [=] { trailers->setProfile(profiles->current()); });
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Trailers", trailers);
    auto *previews = new Previews(vod, settings, parental, dataDir, &app);
    previews->setRecordingCheck([schedule](const QString &playlistId) { return schedule->recordingFrom(playlistId); });
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Previews", previews);
    auto *cast = new CastService(&app);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Cast", cast);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Catchup", catchup);
    // New episodes of what the watcher watches, for their bell.
    auto *episodes = new NewEpisodes(
        [vod](const QString &id, std::function<void(int)> done) { vod->countEpisodes(id, std::move(done)); },
        [vod] { return vod->lookupsPaused() || vod->loading(); }, &app);
    QObject::connect(episodes, &NewEpisodes::found, notices,
                     [notices](const QString &profile, const QString &id, const QString &title, const QString &poster, int added) {
        notices->add(profile, QStringLiteral("episodes"), QStringLiteral("episodes|") + id,
                     {{QStringLiteral("seriesId"), id}, {QStringLiteral("title"), title},
                      {QStringLiteral("poster"), poster}, {QStringLiteral("count"), added}});
    });
    // What's in Continue watching and Favorites; looked at a minute after the
    // start or a change of profile, and every six hours.
    auto watched = [library] {
        QVector<NewEpisodes::Series> out;
        QSet<QString> seen;
        auto add = [&](const QString &id, const QVariant &title, const QVariant &poster) {
            if (id.isEmpty() || seen.contains(id) || title.toString().isEmpty()) return;
            seen.insert(id);
            out.append({id, title.toString(), poster.toString()});
        };
        for (const QVariantMap &e : library->allVodProgress())
            add(e.value(QStringLiteral("seriesId")).toString(), e.value(QStringLiteral("seriesTitle")),
                e.value(QStringLiteral("seriesPoster")));
        for (const QString &key : library->vodFavorites()) {
            if (!key.startsWith(QLatin1String("series:"))) continue;
            const QVariantMap f = library->vodFavorite(key);
            add(key.mid(7), f.value(QStringLiteral("title")), f.value(QStringLiteral("poster")));
        }
        return out;
    };
    auto *episodesDue = new QTimer(&app);
    episodesDue->setInterval(60 * 1000);
    QObject::connect(episodesDue, &QTimer::timeout, &app, [=] {
        episodesDue->setInterval(6 * 3600 * 1000);
        const auto series = watched();
        if (series.isEmpty()) return;
        // Xtream is only asked about these; an M3U's episodes are known once
        // Movies & series has loaded it.
        episodes->check(profiles->current(), settings->activeId(), series);
    });
    auto soon = [episodesDue] { episodesDue->start(60 * 1000); };
    QObject::connect(profiles, &Profiles::currentChanged, episodesDue, [episodes, soon] {
        episodes->check({}, {}, {});   // the other's look ends
        soon();
    });
    episodesDue->start();
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Schedule", schedule);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Notices", notices);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Parental", parental);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Profiles", profiles);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "History", history);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "OtherPlaylists", others);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Failover", failover);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Health", health);
    auto *backup = new Backup(settings, library, dataDir, &app);
    backup->setHistory(history);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Backup", backup);
    auto *tour = new SetupTour(channels, settings, &app);
    phone->setTour(tour);
    phone->setChannels(channels);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Tour", tour);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Activity", new Activity(&app));
    auto *launchLinks = new LaunchLink(&app);
    launchLinks->listen();
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "LaunchLinks", launchLinks);
    // Relay's own words in the profile's display language (the system's until changed).
    auto *translations = new Translations(&app);
    qmlRegisterSingletonInstance("Relay.Core", 1, 0, "Translations", translations);
    translations->apply(settings->displayLanguage());
    QObject::connect(settings, &AppSettings::profileOptionsChanged, translations, [settings, translations] { translations->apply(settings->displayLanguage()); });
    phone->setBackupHandlers([backup](const QString &f) { return backup->describe(f); },
                             [backup](const QString &f, const QString &pass) { return backup->restoreFrom(f, pass); },
                             [backup] { backup->restart(); });
    phone->setBackupMaker([backup](const QString &pass) { return backup->contents(pass); });
    phone->setReportMaker([report] { return report->text().toUtf8(); }, [report] { return report->issueUrl(); });
    qmlRegisterUncreatableType<VodModel>("Relay.Core", 1, 0, "VodModel", QStringLiteral("Use Vod.items"));

    // Declared before the engine so it outlives it.
    CachedNetworkFactory imageCache(
        QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/images"));
    QQmlApplicationEngine engine;
    engine.addImageProvider(QStringLiteral("profile"), new ProfilePictureProvider);
    engine.setNetworkAccessManagerFactory(&imageCache);
    // Qt.quit() in the screens ("Leave Relay"): on the TV nothing was listening, so it did nothing.
    QObject::connect(&engine, &QQmlEngine::quit, &app, &QCoreApplication::quit);
    QObject::connect(translations, &Translations::changed, &engine, [&engine] { engine.retranslate(); });
    engine.setInitialProperties({{QStringLiteral("startFullscreen"), cli.isSet(fullscreenOpt)}});
    const qint64 servicesReady = startup.elapsed();
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
#ifdef RELAY_WEBOS
    // The TV takes seconds to load and build the screens. Both are done while
    // the event loop runs: the files on Qt's own thread, then the screens a
    // few milliseconds at a time. The playlist starts loading after, as before.
    const std::unique_ptr<QObject> root(buildScreens(engine, {{QStringLiteral("startFullscreen"), cli.isSet(fullscreenOpt)}}));
    if (!root) {
        epg->shutdown();   // close the guide database while the app object still exists
        return 1;
    }
    QObject *const mainWindow = root.get();
#else
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    engine.loadFromModule("Relay", "Main");
#else
    engine.load(QUrl(QStringLiteral("qrc:/Relay/Main.qml")));
#endif
    if (engine.rootObjects().isEmpty()) {
        epg->shutdown();   // close the guide database while the app object still exists
        return 1;
    }

    QObject *const mainWindow = engine.rootObjects().first();
#endif

    const qint64 screensReady = startup.elapsed();
    darkTitleBar(qobject_cast<QWindow *>(mainWindow));
    if (auto *window = qobject_cast<QQuickWindow *>(mainWindow)) {
        QObject::connect(window, &QQuickWindow::frameSwapped, window, [startup, servicesReady, screensReady] {
            qInfo().noquote() << QStringLiteral("Startup: services %1 ms, screens %2 ms, first picture at %3 ms")
                                     .arg(servicesReady).arg(screensReady - servicesReady).arg(startup.elapsed());
        }, static_cast<Qt::ConnectionType>(Qt::QueuedConnection | Qt::SingleShotConnection));
        QObject::connect(window, &QQuickWindow::sceneGraphError, window, [](QQuickWindow::SceneGraphError, const QString &message) {
            qWarning().noquote() << "Graphics:" << message;
        });
        QObject::connect(window, &QQuickWindow::sceneGraphInvalidated, window, [] {
            qInfo().noquote() << "Graphics: the picture's graphics resources were released";
        });
    }

    // The link Relay was started with, once the screens listen.
    if (!launchLink.isEmpty()) QTimer::singleShot(0, launchLinks, [launchLinks, launchLink] { launchLinks->open(launchLink); });
#ifdef RELAY_WEBOS
    // Started again from another app while open: the TV says so on the bus.
    tvWatchRelaunch([launchLinks](const QString &parameters) { launchLinks->open(parameters); });
#endif

    // Open straight into live TV, like a set-top box.
    if (cli.isSet(playlistOpt)) session->addM3u(cli.value(playlistOpt));
    else if (settings->hasSource()) session->reload();

    if (cli.isSet(shotOpt)) {
        auto *window = qobject_cast<QQuickWindow *>(mainWindow);
        const QString path = cli.value(shotOpt);
        const int count = qMax(1, cli.value(shotCountOpt).toInt());
        auto *timer = new QTimer(&app);
        timer->setInterval(cli.value(shotDelayOpt).toInt());
        QObject::connect(timer, &QTimer::timeout, &app, [window, path, count, n = 0]() mutable {
            ++n;
            QString file = path;
            if (count > 1) {
                const int dot = file.lastIndexOf(QLatin1Char('.'));
                file.insert(dot < 0 ? file.size() : dot, QStringLiteral("-%1").arg(n));
            }
            window->grabWindow().save(file);
            if (n >= count) QCoreApplication::quit();
        });
        timer->start();
    }

    return app.exec();
}
