// Where Relay is when its main thread is stuck (the screen and the remote
// stop answering): a watchdog thread notices a missed heartbeat and samples
// the main thread with a signal, writing where it is to <data>/freeze.log.
// The addresses are Relay's own code (Qt is built in), to look up in the
// unstripped relay.debug that build-app.sh keeps. Relay's log gets one line
// per freeze with how long it lasted.
//
// The same samples make a CPU profile of the main thread, for working on
// smoothness: while the file <data>/profile-on exists, one every 10 ms goes
// to <data>/profile.log. Each sample says when it was taken and how long the
// main thread's event loop had been held up then. If <data>/profile-start
// exists at launch, profiling is on from the start.

#include "TvPlatform.h"
#include "TvStack.h"

#include <QCoreApplication>
#include <QTimer>

#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <execinfo.h>
#include <fcntl.h>
#include <sys/syscall.h>
#include <thread>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

namespace {
std::atomic<long long> g_beat{0};   // the main thread's last heartbeat (ms); 0: not watching
pid_t g_mainTid = 0;
int g_fd = -1;                      // freeze.log
std::atomic<int> g_sampleFd{-1};    // where samples go: freeze.log, or profile.log while profiling
std::atomic<bool> g_profiling{false};
char g_profileFlag[512];            // <data>/profile-on: while it exists, sample every 10 ms
char g_profilePath[512];
TvSafeReader g_stack;               // the main thread's stack, read without running off its end
std::atomic<bool> g_stop{false};
std::atomic<long long> g_loop{0};   // while profiling: the event loop's last turn (ms)
QTimer *g_tick = nullptr;           // turns it, only while profiling

long long nowMs()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

void writeTo(int fd, const char *s) { if (fd >= 0 && write(fd, s, strlen(s)) < 0) {} }
void writeAll(const char *s) { writeTo(g_fd, s); }

// On the main thread, when the watchdog asks: where it is right now.
void onSample(int, siginfo_t *, void *context)
{
    const int fd = g_sampleFd.load();
    const auto *uc = static_cast<const ucontext_t *>(context);
    char line[200];
    const long long t = nowMs();
    snprintf(line, sizeof line, "sample: t %lld held %lld ", t, t - g_loop.load());
    writeTo(fd, line);
    // r7: the system call number, when it was in one (poll = idle, others = waiting).
    snprintf(line, sizeof line, "pc %08lx lr %08lx r7 %lu stack:", static_cast<unsigned long>(uc->uc_mcontext.arm_pc),
             static_cast<unsigned long>(uc->uc_mcontext.arm_lr), static_cast<unsigned long>(uc->uc_mcontext.arm_r7));
    writeTo(fd, line);
    // 64 KB: some calls keep more than 8 KB on the stack themselves (PCRE2's
    // compiler does), which hid who called them.
    if (fd >= 0) tvWriteStackWords(fd, g_stack, uc->uc_mcontext.arm_sp, 64, 65536);
    // The real calls, from the unwind tables (the words above can be stale).
    // Only while profiling: unwinding from a signal can crash, now and then.
    void *frames[48];
    const int n = g_profiling.load() ? backtrace(frames, 48) : 0;
    writeTo(fd, " bt:");
    for (int i = 0; i < n; ++i) {
        char text[16];
        snprintf(text, sizeof text, " %08lx", reinterpret_cast<unsigned long>(frames[i]));
        writeTo(fd, text);
    }
    writeTo(fd, "\n");
}

// A CPU profile of the main thread: while the flag file exists, a sample
// every 10 ms to profile.log, which starts with where everything is loaded
// (to tell Relay's code from the TV's libraries).
bool profile()
{
    // Opened once and kept: a sample still being written when profiling
    // stops must not land in whatever file got a closed descriptor's number.
    static int fd = -1;
    static bool active = false;
    const bool on = access(g_profileFlag, F_OK) == 0;
    if (on && !active) {
        if (fd < 0) fd = open(g_profilePath, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        else if (ftruncate(fd, 0) == 0) lseek(fd, 0, SEEK_SET);
        if (fd < 0) return false;
        const int maps = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
        if (maps >= 0) {
            char buf[4096];
            ssize_t n;
            while ((n = read(maps, buf, sizeof buf)) > 0)
                if (write(fd, buf, size_t(n)) < 0) break;
            close(maps);
        }
        g_sampleFd = fd;
        g_profiling = true;
        active = true;
        QMetaObject::invokeMethod(g_tick, [] { g_loop = nowMs(); g_tick->start(); }, Qt::QueuedConnection);
    } else if (!on && active) {
        g_sampleFd = g_fd;
        g_profiling = false;
        active = false;
        QMetaObject::invokeMethod(g_tick, &QTimer::stop, Qt::QueuedConnection);
    }
    if (active) syscall(SYS_tgkill, getpid(), g_mainTid, SIGUSR2);
    return active;
}

void watch()
{
    bool frozen = false;
    long long since = 0, lastSample = 0;
    int samples = 0;
    for (;;) {
        if (g_stop) return;   // Relay is closing: its main thread isn't watched any more
        if (profile()) { usleep(10000); continue; }
        usleep(250000);
        const long long t = nowMs(), beat = g_beat.load();
        if (!beat) continue;
        const long long late = t - beat;
        if (late > 1500) {
            if (!frozen) {
                frozen = true;
                since = beat;
                samples = 0;
                char line[96];
                snprintf(line, sizeof line, "freeze: the main thread stopped answering %lld ms ago\n", late);
                writeAll(line);
            }
            // A sample a second, up to 30 a freeze.
            if (samples < 30 && t - lastSample >= 1000) {
                lastSample = t;
                ++samples;
                syscall(SYS_tgkill, getpid(), g_mainTid, SIGUSR2);
            }
        } else if (frozen && late < 500) {
            frozen = false;
            char line[96];
            snprintf(line, sizeof line, "freeze over after %lld ms\n", beat - since);
            writeAll(line);
            qWarning("Freeze: the main thread was held up %lld ms (where: freeze.log)", beat - since);
        }
    }
}

void startWatchdog()
{
    const QByteArray path = tvDataBase() + "/freeze.log";
    g_fd = open(path.constData(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    g_sampleFd = g_fd;
    snprintf(g_profileFlag, sizeof g_profileFlag, "%s/profile-on", tvDataBase().constData());
    snprintf(g_profilePath, sizeof g_profilePath, "%s/profile.log", tvDataBase().constData());
    unlink(g_profileFlag);   // never left on from an earlier run
    // Asked for from the start (once).
    if (unlink((tvDataBase() + "/profile-start").constData()) == 0) {
        const int f = open(g_profileFlag, O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
        if (f >= 0) close(f);
    }
    g_tick = new QTimer(QCoreApplication::instance());
    g_tick->setInterval(10);
    QObject::connect(g_tick, &QTimer::timeout, [] { g_loop = nowMs(); });
    g_loop = nowMs();
    g_mainTid = pid_t(syscall(SYS_gettid));   // this runs on the main thread
    g_stack.open();
    {   // backtrace() loads its unwinder on first use: not inside a signal
        void *warm[4];
        backtrace(warm, 4);
    }
    struct sigaction sa{};
    sa.sa_sigaction = onSample;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigaction(SIGUSR2, &sa, nullptr);

    auto *heartbeat = new QTimer(QCoreApplication::instance());
    QObject::connect(heartbeat, &QTimer::timeout, [] { g_beat = nowMs(); });
    heartbeat->start(200);
    g_beat = nowMs();
    // Closing takes a moment with no heartbeat: that isn't a freeze.
    QObject::connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, [] {
        g_stop = true;
        g_profiling = false;   // unwinding while everything is being torn down crashed once
    });
    std::thread(watch).detach();
}
} // namespace

Q_COREAPP_STARTUP_FUNCTION(startWatchdog)
