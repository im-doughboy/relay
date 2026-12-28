#include "TvPlatform.h"

#include "TvLuna.h"
#include "TvStack.h"
#include "qsdlintegration.h"

#include <SDL2/SDL.h>
#include <SDL2/SDL_webOS.h>

#include <luna-service2/lunaservice.h>

#include <QByteArray>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QSize>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QTimer>
#include <QtPlugin>

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/prctl.h>
#include <dirent.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <ucontext.h>
#include <unistd.h>

Q_IMPORT_PLUGIN(QSdlIntegrationPlugin)

namespace {
QByteArray g_base;   // see tvDataBase()
} // namespace

QByteArray tvDataBase() { return g_base; }
QByteArray g_logins;   // see tvLoginsFile()
QByteArray tvLoginsFile() { return g_logins; }

namespace {
bool onRestartScheduled(LSHandle *, LSMessage *msg, void *)
{
    const QByteArray payload(LSMessageGetPayload(msg));
    qInfo().noquote() << "TV: start again in 3 s:" << (payload.contains("\"returnValue\":true") ? QByteArray("scheduled") : payload.left(200));
    QMetaObject::invokeMethod(qApp, &QCoreApplication::quit, Qt::QueuedConnection);   // the bus has its own thread
    return true;
}
} // namespace

namespace {
std::function<void(const QString &)> g_onLink;
bool onLifeEvent(LSHandle *, LSMessage *msg, void *)
{
    const QByteArray payload(LSMessageGetPayload(msg));
    qInfo().noquote() << "TV: app event" << payload.left(300);
    const QJsonObject o = QJsonDocument::fromJson(payload).object();
    // The TV's "close" is enough to leave: the window system's own quit message
    // did not always follow it while Relay was busy loading, and the TV then
    // forced Relay shut after 10 s.
    if (o.value(QStringLiteral("event")).toString() == QLatin1String("close"))
        QMetaObject::invokeMethod(qApp, [] { qInfo("TV: asked to close Relay (life event)"); QCoreApplication::quit(); }, Qt::QueuedConnection);
    if (o.value(QStringLiteral("event")).toString() == QLatin1String("relaunch") && g_onLink) {
        const QJsonValue p = o.value(QStringLiteral("parameters"));
        const QString text = p.isObject() ? QString::fromUtf8(QJsonDocument(p.toObject()).toJson(QJsonDocument::Compact)) : p.toString();
        QMetaObject::invokeMethod(qApp, [text] { g_onLink(text); }, Qt::QueuedConnection);   // the bus has its own thread
    }
    return true;
}
} // namespace

void tvWatchRelaunch(std::function<void(const QString &)> onLink)
{
    g_onLink = std::move(onLink);
    LSHandle *ls = tvLuna();
    LSError err;
    LSErrorInit(&err);
    if (!ls || !LSCall(ls, "luna://com.webos.service.applicationmanager/registerApp", "{\"subscribe\":true}", onLifeEvent, nullptr, nullptr, &err)) {
        qWarning().noquote() << "TV: couldn't listen for launch links:" << (err.message ? err.message : "no bus");
        LSErrorFree(&err);
    }
}

void tvRestartApp()
{
    const QByteArray env = qgetenv("APPID");
    const QString id = env.isEmpty() ? QStringLiteral("com.imdoughboy.relay") : QString::fromLatin1(env);
    const QJsonObject activity{
        {QStringLiteral("name"), QStringLiteral("relay-start-again")},
        {QStringLiteral("description"), QStringLiteral("Start Relay again after a restore")},
        {QStringLiteral("type"), QJsonObject{{QStringLiteral("foreground"), true}}},
        {QStringLiteral("schedule"), QJsonObject{{QStringLiteral("start"), QDateTime::currentDateTimeUtc().addSecs(3).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))},
                                                 {QStringLiteral("local"), false}}},
        {QStringLiteral("callback"), QJsonObject{{QStringLiteral("method"), QStringLiteral("luna://com.webos.service.applicationmanager/launch")},
                                                 {QStringLiteral("params"), QJsonObject{{QStringLiteral("id"), id}}}}}};
    const QByteArray payload = QJsonDocument(QJsonObject{{QStringLiteral("activity"), activity}, {QStringLiteral("start"), true},
                                                         {QStringLiteral("replace"), true}}).toJson(QJsonDocument::Compact);
    LSHandle *ls = tvLuna();
    LSError err;
    LSErrorInit(&err);
    if (!ls || !LSCallOneReply(ls, "luna://com.webos.service.activitymanager/create", payload.constData(), onRestartScheduled, nullptr, nullptr, &err)) {
        qWarning().noquote() << "TV: couldn't ask the TV to start Relay again:" << (err.message ? err.message : "no bus");
        LSErrorFree(&err);
    }
    QTimer::singleShot(2000, qApp, &QCoreApplication::quit);   // whatever the answer
}

namespace {
// Before Relay's own log exists (it starts once Qt does).
void early(const char *what, const char *detail = "")
{
    std::fprintf(stderr, "Relay TV: %s%s%s\n", what, *detail ? ": " : "", detail);
}

// A crash leaves its address in <data>/crash.log (with where the program was
// loaded), to look up in the unstripped relay.debug that build-app.sh keeps.
char g_crashPath[512];
TvSafeReader g_crashStack;   // the crashed thread's stack, read without running off its end

void writeAll(int fd, const char *s) { if (write(fd, s, strlen(s)) < 0) {} }

// Which library (or Relay itself) an address is in, and where in its file:
// read off /proc/self/maps, so a crash note names its own functions without
// anyone matching addresses by hand. For a library, look the offset up in its
// unstripped copy (the SDK's sysroot has the TV's OpenSSL); for Relay itself,
// look up the address (relay.debug).
struct CrashSpot {
    unsigned long address = 0;
    char module[96] = "";
    unsigned long offset = 0;
    bool found = false;
};

unsigned long hexNumber(const char *&p)
{
    unsigned long v = 0;
    for (;; ++p) {
        const char c = *p;
        if (c >= '0' && c <= '9') v = v * 16 + unsigned(c - '0');
        else if (c >= 'a' && c <= 'f') v = v * 16 + unsigned(c - 'a' + 10);
        else return v;
    }
}

void spotInMapsLine(const char *line, CrashSpot *spots, int count)
{
    const char *p = line;
    const unsigned long start = hexNumber(p);
    if (*p != '-') return;
    ++p;
    const unsigned long end = hexNumber(p);
    while (*p == ' ') ++p;
    while (*p && *p != ' ') ++p;              // permissions
    while (*p == ' ') ++p;
    const unsigned long fileOffset = hexNumber(p);
    for (int field = 0; field < 2; ++field) { // device, inode
        while (*p == ' ') ++p;
        while (*p && *p != ' ') ++p;
    }
    while (*p == ' ') ++p;
    const char *name = p;
    for (const char *s = p; *s; ++s)
        if (*s == '/' && s[1]) name = s + 1;  // after the last slash
    for (int i = 0; i < count; ++i) {
        CrashSpot &s = spots[i];
        if (s.found || s.address < start || s.address >= end) continue;
        s.found = true;
        s.offset = s.address - start + fileOffset;
        size_t n = 0;
        for (const char *c = *name ? name : "(anonymous memory)"; *c && n + 1 < sizeof s.module; ++c) s.module[n++] = *c;
        s.module[n] = 0;
    }
}

void findSpots(CrashSpot *spots, int count)
{
    const int maps = open("/proc/self/maps", O_RDONLY);
    if (maps < 0) return;
    char buf[2048];
    char line[400];
    size_t len = 0;
    ssize_t n;
    while ((n = read(maps, buf, sizeof buf)) > 0) {
        for (ssize_t i = 0; i < n; ++i) {
            if (buf[i] == '\n') {
                line[len] = 0;
                spotInMapsLine(line, spots, count);
                len = 0;
            } else if (len + 1 < sizeof line) {
                line[len++] = buf[i];
            }
        }
    }
    close(maps);
}

void writeSpot(int fd, const char *what, const CrashSpot &s)
{
    char line[200];
    if (s.found)
        snprintf(line, sizeof line, "  %s: %s+0x%lx\n", what, s.module, s.offset);
    else
        snprintf(line, sizeof line, "  %s: %08lx (not in any mapping)\n", what, s.address);
    writeAll(fd, line);
}

void onCrash(int sig, siginfo_t *, void *context)
{
    const int fd = open(g_crashPath, O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (fd >= 0) {
        const auto *uc = static_cast<const ucontext_t *>(context);
        char thread[17] = "";
        prctl(PR_GET_NAME, thread, 0, 0, 0);
        char line[200];
        snprintf(line, sizeof line, "Relay crashed: signal %d at pc %08lx lr %08lx sp %08lx in thread \"%s\"\n", sig,
                 static_cast<unsigned long>(uc->uc_mcontext.arm_pc), static_cast<unsigned long>(uc->uc_mcontext.arm_lr),
                 static_cast<unsigned long>(uc->uc_mcontext.arm_sp), thread);
        writeAll(fd, line);
        CrashSpot spots[2];
        spots[0].address = static_cast<unsigned long>(uc->uc_mcontext.arm_pc);
        spots[1].address = static_cast<unsigned long>(uc->uc_mcontext.arm_lr);
        findSpots(spots, 2);
        writeSpot(fd, "pc", spots[0]);
        writeSpot(fd, "lr", spots[1]);
        const int maps = open("/proc/self/maps", O_RDONLY);
        if (maps >= 0) {
            char buf[4096];
            ssize_t n;
            while ((n = read(maps, buf, sizeof buf)) > 0)
                if (write(fd, buf, size_t(n)) < 0) break;
            close(maps);
        }
        // The calls that led here: words on the crashed thread's stack that
        // point into Relay's own code (look them up in relay.debug). Not every
        // one is a real return address, but the real ones are among them.
        writeAll(fd, "stack:");
        tvWriteStackWords(fd, g_crashStack, uc->uc_mcontext.arm_sp, 48);
        writeAll(fd, "\n");
        close(fd);
    }
    signal(sig, SIG_DFL);
    raise(sig);
}

void makeDir(const std::string &path)
{
    for (size_t i = 1; i <= path.size(); ++i)
        if (i == path.size() || path[i] == '/') mkdir(path.substr(0, i).c_str(), 0755);
}

// A folder only Relay can open: every app on the TV runs as its own user, so
// the others can't read what's in it (settings and logins, and the channel
// lists, whose addresses carry the login). Returns the folder to use.
std::string privateDir(const std::string &base, const char *sub)
{
    std::string path = base + sub;
    makeDir(path);
    struct stat st{};
    if (stat(path.c_str(), &st) == 0 && st.st_uid == getuid()) {
        chmod(path.c_str(), 0700);
        return path;
    }
    // Made under another user ID (a TV update can give apps new ones). Still
    // open to Relay: use it as it is. Closed: start again beside it (a backup
    // brings everything back).
    if (access(path.c_str(), R_OK | W_OK | X_OK) == 0) {
        early("this folder belongs to another app user and can't be made private", path.c_str());
        return path;
    }
    path += "-" + std::to_string(getuid());
    makeDir(path);
    chmod(path.c_str(), 0700);
    early("the folder before belongs to another app user; starting again in", path.c_str());
    return path;
}

// OpenSSL sets each part of itself up the first time it's used: its digests
// (Qt's QCryptographicHash goes through OpenSSL in this build, image cache
// names included), then the TV's certificates for the first secure
// connection. Several threads doing that at once crashed Relay at startup,
// in ossl_lib_ctx_get_data while Qt's image thread read the certificates,
// once starting on the saved channels made the threads meet (3 starts in 9).
// So it's all done here, on the main thread, while QCoreApplication is being
// made: before the screens, the image thread and the network threads exist.
void prepareOpenSsl()
{
    QElapsedTimer clock;
    clock.start();
    for (const auto method : {QCryptographicHash::Sha1, QCryptographicHash::Sha256, QCryptographicHash::Md5})
        QCryptographicHash::hash(QByteArrayView("relay"), method);
    const bool secure = QSslSocket::supportsSsl();
    const qsizetype certificates = secure ? QSslConfiguration::defaultConfiguration().caCertificates().size() : 0;
    const qint64 ms = clock.elapsed();
    // Relay's log starts after this: report it once the event loop runs.
    QTimer::singleShot(0, [secure, certificates, ms] {
        if (secure)
            qInfo().noquote() << QStringLiteral("OpenSSL: set up on the main thread in %1 ms, %2 certificates")
                                     .arg(ms).arg(certificates);
        else
            qWarning().noquote() << "OpenSSL: no secure connections";
    });
}
} // namespace

Q_COREAPP_STARTUP_FUNCTION(prepareOpenSsl)

bool tvPrepare()
{
    // Relay's files. The app's own folder (HOME) is replaced when a new
    // version is installed, so settings, logins and the guide live in the
    // developer storage, which keeps them across updates and restarts.
    const char *override = std::getenv("RELAY_DATA");
    const std::string base = override && *override ? override : "/media/developer/temp/relay";
    g_base = QByteArray::fromStdString(base);
    makeDir(base + "/videos");   // recordings: as they were
    const std::string config = privateDir(base, "/config");
    const std::string data = privateDir(base, "/data");
    const std::string cache = privateDir(base, "/cache");
    g_logins = QByteArray::fromStdString(privateDir(base, "/private") + "/logins.json");
    // The logs beside them (and one an earlier test left) can name the provider: Relay's alone too.
    for (const char *log : { "/crash.log", "/freeze.log", "/profile.log", "/stderr.log" }) {
        struct stat st{};
        const std::string path = base + log;
        if (stat(path.c_str(), &st) == 0 && st.st_uid == getuid()) chmod(path.c_str(), 0600);
    }
    snprintf(g_crashPath, sizeof g_crashPath, "%s/crash.log", base.c_str());
    // If the TV runs out of memory, Relay is the first to go, rather than one
    // of the TV's own services (losing those can restart the whole TV).
    if (FILE *oom = std::fopen("/proc/self/oom_score_adj", "w")) {
        std::fputs("1000", oom);
        std::fclose(oom);
    }
    // No core dumps: the TV wrote a whole copy of Relay's memory (100 to 600 MB)
    // into the app's folder at every crash, kept them across updates, and
    // filled its app storage (3.2 GB) until apps couldn't be installed.
    // crash.log, below, says what's needed.
    const struct rlimit noCore{0, 0};
    setrlimit(RLIMIT_CORE, &noCore);
    // And the ones already there (from versions before this, or a crash the
    // limit didn't cover): "core" or "core.<pid>" in the app's folder.
    char exe[512];
    const ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (n > 0) {
        exe[n] = 0;
        if (char *slash = std::strrchr(exe, '/')) {
            *slash = 0;
            if (DIR *dir = opendir(exe)) {
                while (dirent *e = readdir(dir)) {
                    const char *name = e->d_name;
                    bool core = std::strncmp(name, "core", 4) == 0 && (name[4] == 0 || name[4] == '.');
                    for (const char *c = name + 5; core && name[4] == '.' && *c; ++c) core = *c >= '0' && *c <= '9';
                    if (!core) continue;
                    const std::string path = std::string(exe) + "/" + name;
                    if (unlink(path.c_str()) == 0) early("removed an old core dump", name);
                }
                closedir(dir);
            }
        }
    }
    g_crashStack.open();
    struct sigaction sa{};
    sa.sa_sigaction = onCrash;
    sa.sa_flags = SA_SIGINFO;
    for (int sig : { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT }) sigaction(sig, &sa, nullptr);
    setenv("XDG_CONFIG_HOME", config.c_str(), 1);
    setenv("XDG_DATA_HOME", data.c_str(), 1);
    setenv("XDG_CACHE_HOME", cache.c_str(), 1);
    setenv("XDG_VIDEOS_DIR", (base + "/videos").c_str(), 1);
    // The TV starts apps in the plain "C" locale; Qt needs UTF-8 for file
    // names and text (glibc has C.UTF-8 built in).
    setenv("LC_ALL", "C.UTF-8", 1);

    // The TV's services first, shared with SDL: without this the TV keeps
    // the remote's Back button, and its player can't be reached.
    const char *appId = std::getenv("APPID");
    const std::string lunaError = tvLunaRegister(appId && *appId ? appId : "com.imdoughboy.relay");
    if (!lunaError.empty()) early("no connection to the TV's services", lunaError.c_str());
    // Once Relay has shut down (Qt gone, settings saved), end at once: the
    // bus's thread is still running, and the library's own clean-up at exit
    // crashed under it (in libluna-service2, as the TV closed Relay).
    std::atexit([] {
        std::fflush(nullptr);
        _exit(0);
    });

    // The remote's Back key comes to Relay (as Escape) instead of closing it.
    SDL_SetHint(SDL_HINT_WEBOS_ACCESS_POLICY_KEYS_BACK, "true");
    SDL_SetHint(SDL_HINT_WEBOS_REGISTER_APP, "true");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) { early("SDL didn't start", SDL_GetError()); return false; }

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    // OpenGL ES 3 lets Qt keep the graphics programs it builds, so the TV
    // doesn't build them again (a second or more of a still screen) next time.
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);     // see-through where the video plays
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);    // Qt Quick sorts opaque parts with it
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);   // clipping
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    // Relay's screens are drawn at 1080p and the TV scales them to its 4K
    // panel: much lighter on the TV, and the video has its own full-resolution layer.
    const QSize size(1920, 1080);
    SDL_Window *window = SDL_CreateWindow("Relay", 0, 0, size.width(), size.height(),
                                          SDL_WINDOW_FULLSCREEN | SDL_WINDOW_OPENGL);
    if (!window) { early("no window", SDL_GetError()); return false; }
    SDL_GLContext context = SDL_GL_CreateContext(window);
    if (!context) {   // an older TV
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
        context = SDL_GL_CreateContext(window);
    }
    if (!context) { early("no OpenGL ES context", SDL_GetError()); return false; }
    SDL_GL_MakeCurrent(window, context);
    SDL_GL_SetSwapInterval(1);
    SDL_webOSCursorVisibility(SDL_TRUE);   // LG's Magic Remote pointer
    qsdlSetWindow(window, context, size);

    setenv("QT_QPA_PLATFORM", "sdl", 1);
    setenv("QSG_RHI_BACKEND", "opengl", 1);
    setenv("QSG_RENDER_LOOP", "basic", 1);   // Qt Quick draws on the main thread, with SDL
    setenv("QT_QUICK_CONTROLS_STYLE", "Basic", 1);
    // The TV sets this for its own Qt; Relay's Qt has no such backend.
    unsetenv("QMLSCENE_DEVICE");
    return true;
}
