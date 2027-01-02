// Presses and holds a button of the TV's own remote over SSH, so a scrolling test needs nobody on the sofa. Root only.
//
//   hold list                          the TV's input devices: which have the arrows, and which another program keeps to itself
//   hold watch [seconds]               prints what arrives (press a button on the real remote once to see its device and code)
//   hold <device> <button> <seconds>   e.g.  hold /dev/input/event3 down 40     (0.05 seconds is a single press)
//
// <button> is up, down, left, right, or a code as `hold watch` prints it. The press goes in where the remote's own does, so
// the TV repeats it at the remote's own rate. If `watch` shows the real remote sending its repeats itself (value 2), add
// how often, in ms:  hold <device> down 40 50
// On the owner's LG (webOS 10.3, /dev/input/event0 "LGE RCU") the TV does NOT repeat an injected key: without the repeat argument a
// 40 s hold moves one row. Use `hold /dev/input/event0 down 40 50` for about 20 presses a second, as the real remote sends (tried 2 Jan 2027).
// The button is always let go of, also when this is interrupted. If it is killed in the middle, run it once more with 0.05.
//
// Build (static, runs on any webOS TV):  arm-linux-gnueabi-gcc -static -O2 -march=armv7-a -o hold hold.c
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t stop;
static void onSignal(int s) { (void)s; stop = 1; }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static void say(const char *what)
{
    struct timeval t; char b[16]; gettimeofday(&t, 0); struct tm *l = localtime(&t.tv_sec);
    strftime(b, sizeof b, "%H:%M:%S", l); printf("%s.%03d %s\n", b, (int)(t.tv_usec / 1000), what); fflush(stdout);
}
static int has(const unsigned char *bits, int n) { return bits[n / 8] >> (n % 8) & 1; }

static int list(void)
{
    for (int i = 0; i < 64; ++i) {
        char path[32], name[128] = "?"; unsigned char ev[8] = {0}, key[KEY_MAX / 8 + 1] = {0};
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0) { if (errno != ENOENT) printf("%s: %s\n", path, strerror(errno)); continue; }
        ioctl(fd, EVIOCGNAME(sizeof name), name); ioctl(fd, EVIOCGBIT(0, sizeof ev), ev); ioctl(fd, EVIOCGBIT(EV_KEY, sizeof key), key);
        const int kept = ioctl(fd, EVIOCGRAB, 1) < 0; if (!kept) ioctl(fd, EVIOCGRAB, 0);
        printf("%s  %-32s %s%s%s\n", path, name, has(key, KEY_UP) && has(key, KEY_DOWN) ? "has the arrows" : "",
               has(ev, EV_REP) ? ", the kernel repeats its keys" : "", kept ? ", KEPT by another program (a press sent here won't arrive)" : "");
        close(fd);
    }
    return 0;
}

static int watch(double seconds)
{
    struct pollfd p[64]; int id[64], n = 0;
    for (int i = 0; i < 64; ++i) {
        char path[32]; snprintf(path, sizeof path, "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK); if (fd >= 0) { p[n].fd = fd; p[n].events = POLLIN; id[n++] = i; }
    }
    printf("watching %d devices for %.0f s: press a button on the remote\n", n, seconds); fflush(stdout);
    for (const double end = now() + seconds; !stop && now() < end;) {
        if (poll(p, n, 200) <= 0) continue;
        for (int k = 0; k < n; ++k) {
            struct input_event e;
            while (p[k].revents & POLLIN && read(p[k].fd, &e, sizeof e) == sizeof e)
                if (e.type == EV_KEY) {
                    char b[96]; snprintf(b, sizeof b, "/dev/input/event%d  code %d  value %d (%s)", id[k], e.code, e.value,
                                         e.value == 1 ? "pressed" : e.value == 0 ? "let go" : "repeats"); say(b);
                }
        }
    }
    return 0;
}

static int sendKey(int fd, int code, int value)
{
    struct input_event e[2]; memset(e, 0, sizeof e);
    e[0].type = EV_KEY; e[0].code = code; e[0].value = value; e[1].type = EV_SYN; e[1].code = SYN_REPORT;
    return write(fd, e, sizeof e) == (ssize_t)sizeof e ? 0 : -1;
}

int main(int argc, char **argv)
{
    struct sigaction a; memset(&a, 0, sizeof a); a.sa_handler = onSignal;
    sigaction(SIGINT, &a, 0); sigaction(SIGTERM, &a, 0); sigaction(SIGHUP, &a, 0); signal(SIGPIPE, SIG_IGN);
    if (argc == 2 && !strcmp(argv[1], "list")) return list();
    if (argc >= 2 && !strcmp(argv[1], "watch")) return watch(argc > 2 ? atof(argv[2]) : 10);
    if (argc < 4) { fprintf(stderr, "hold list | hold watch [seconds] | hold <device> up|down|left|right|<code> <seconds> [repeat ms]\n"); return 2; }
    const char *b = argv[2];
    const int code = !strcmp(b, "up") ? KEY_UP : !strcmp(b, "down") ? KEY_DOWN : !strcmp(b, "left") ? KEY_LEFT : !strcmp(b, "right") ? KEY_RIGHT : atoi(b);
    const double seconds = atof(argv[3]); const int every = argc > 4 ? atoi(argv[4]) : 0;
    if (code <= 0 || code > KEY_MAX || seconds <= 0 || seconds > 300) { fprintf(stderr, "a button (1 to %d) and 0 to 300 seconds, please\n", KEY_MAX); return 2; }
    const int fd = open(argv[1], O_WRONLY);
    if (fd < 0) { fprintf(stderr, "%s: %s\n", argv[1], strerror(errno)); return 1; }
    if (sendKey(fd, code, 1)) { fprintf(stderr, "the press wasn't taken: %s\n", strerror(errno)); return 1; }
    say("pressed");
    double next = now() + 0.5;
    for (const double end = now() + seconds; !stop && now() < end;) {
        struct timespec t = { 0, 2000000 }; nanosleep(&t, 0);
        if (every > 0 && now() >= next) { sendKey(fd, code, 2); next += every / 1000.0; }
    }
    int failed = 1;
    for (int i = 0; i < 5 && failed; ++i) { failed = sendKey(fd, code, 0) != 0; if (failed) usleep(50000); }
    say(failed ? "COULD NOT LET GO: run this again with 0.05 seconds" : stop ? "interrupted: let go" : "let go");
    close(fd);
    return failed;
}
