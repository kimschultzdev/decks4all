/* decks4all -- SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Settings > ADVANCED > System time: shows the clock and sets it.
 *
 * Only root may set the clock. The app starts itself again through sudo with
 * --set-clock SECONDS (ArkOS-style systems let the user do that without a
 * password); that sets the system clock and writes the clock chip, so the time
 * survives a restart without Wi-Fi. "Automatic" is systemd's time service
 * (timedatectl set-ntp). Commands run in a thread: they may take a while.
 *
 * Tests: OD2_CLOCK_CMD is a program called instead, as "set SECONDS",
 * "auto on|off" and "status" (prints yes or no),
 * OD2_CLOCK_SYNCED: it was checked with the internet; OD2_CLOCK_NOW a fixed time. */
#define _GNU_SOURCE
#include "od2.h"
#include "sysclock.h"
#include "plat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(__linux__) && !defined(__ANDROID__)
#  define CAN_SET 1
#  include <fcntl.h>
#  include <linux/rtc.h>
#  include <sys/ioctl.h>
#  include <sys/timex.h>
#  include <unistd.h>
#else
#  define CAN_SET 0
#endif

enum { JOB_STATUS, JOB_SET, JOB_AUTO };
static struct tm g_t; static int g_edited;         /* the date and time on the page; until a row is changed it is the clock's */
static int g_auto = -2;                            /* the time service: 1 on, 0 off, -1 not there, -2 not asked yet */
static atomic_int g_job;                           /* 0 none, 1 running, 2 done: g_what, g_ok, g_auto_seen are valid */
static int g_what, g_ok, g_auto_seen; static long long g_arg;

static time_t now(void) { const char *t = getenv("OD2_CLOCK_NOW"); return t && *t ? (time_t)atoll(t) : time(NULL); }
static struct tm local(time_t t) { struct tm *p = localtime(&t), z; memset(&z, 0, sizeof z); return p ? *p : z; }
static const struct tm *page_time(void) { if (!g_edited) { g_t = local(now()); g_t.tm_sec = 0; } return &g_t; }

int sysclock_can_set(void) { return CAN_SET && (getenv("OD2_CLOCK_CMD") || !plat_desktop()); }

#if CAN_SET
int sysclock_main(int argc, char **argv) {
    if (argc != 3 || strcmp(argv[1], "--set-clock")) return -1;
    char *e; long long s = strtoll(argv[2], &e, 10);
    if (*e || s < 946684800LL || s >= 4102444800LL) { fprintf(stderr, "--set-clock: seconds, 2000 to 2099\n"); return 2; }
    struct timespec ts = { .tv_sec = (time_t)s };
    if (clock_settime(CLOCK_REALTIME, &ts) != 0) { perror("--set-clock"); return 1; }
    int fd = open("/dev/rtc0", O_RDONLY | O_CLOEXEC);     /* the chip runs in UTC */
    if (fd >= 0) {
        time_t t = ts.tv_sec; struct tm u; gmtime_r(&t, &u);
        struct rtc_time r = { .tm_sec = u.tm_sec, .tm_min = u.tm_min, .tm_hour = u.tm_hour,
                              .tm_mday = u.tm_mday, .tm_mon = u.tm_mon, .tm_year = u.tm_year };
        if (ioctl(fd, RTC_SET_TIME, &r) != 0) perror("--set-clock: clock chip");
        close(fd);
    }
    return 0;
}

/* runs cmd; its first line goes to out; 1: it ended well */
static int run(const char *cmd, char *out, size_t n) {
    char line[128] = "";
    FILE *p = popen(cmd, "r");
    if (!p) return 0;
    if (!fgets(line, sizeof line, p)) line[0] = 0;
    line[strcspn(line, "\r\n")] = 0;
    if (out) snprintf(out, n, "%s", line);
    return pclose(p) == 0;
}
static int job(void *u) {
    (void)u;
    char cmd[2400], me[1024], out[32]; const char *test = getenv("OD2_CLOCK_CMD");
    if (g_what == JOB_SET) {
        ssize_t l = readlink("/proc/self/exe", me, sizeof me - 1); me[l > 0 ? l : 0] = 0;
        if (test) snprintf(cmd, sizeof cmd, "'%s' set %lld", test, g_arg);
        else snprintf(cmd, sizeof cmd, "timeout 10 sudo -n '%s' --set-clock %lld 2>&1", me, g_arg);
        g_ok = (test || (me[0] && !strchr(me, '\''))) && run(cmd, NULL, 0);
    } else if (g_what == JOB_AUTO) {
        if (test) snprintf(cmd, sizeof cmd, "'%s' auto %s", test, g_arg ? "on" : "off");
        else snprintf(cmd, sizeof cmd, "timeout 10 sudo -n timedatectl set-ntp %s 2>&1", g_arg ? "true" : "false");
        g_ok = run(cmd, NULL, 0);
    } else g_ok = 1;
    if (test) snprintf(cmd, sizeof cmd, "'%s' status", test);
    else snprintf(cmd, sizeof cmd, "timeout 5 timedatectl show -p NTP --value 2>/dev/null");
    out[0] = 0; run(cmd, out, sizeof out);
    g_auto_seen = !strcmp(out, "yes") ? 1 : !strcmp(out, "no") ? 0 : -1;
    atomic_store(&g_job, 2);
    return 0;
}
static int synced(void) {
    if (getenv("OD2_CLOCK_CMD")) return getenv("OD2_CLOCK_SYNCED") != NULL;
    struct timex t; memset(&t, 0, sizeof t); return adjtimex(&t) >= 0 && !(t.status & STA_UNSYNC);
}
#else
int sysclock_main(int argc, char **argv) { (void)argc; (void)argv; return -1; }
static int job(void *u) { (void)u; g_ok = 0; g_auto_seen = -1; atomic_store(&g_job, 2); return 0; }
static int synced(void) { return 0; }
#endif

static void start(int what, long long arg) {
    if (atomic_load(&g_job)) { if (what != JOB_STATUS) ui_toast("ONE MOMENT"); return; }
    g_what = what; g_arg = arg; atomic_store(&g_job, 1);
    SDL_Thread *t = SDL_CreateThread(job, "clock", NULL);
    if (t) SDL_DetachThread(t); else { g_ok = 0; g_auto_seen = g_auto; atomic_store(&g_job, 2); }
}

void sysclock_tick(void) {
    if (atomic_load(&g_job) != 2) return;
    int what = g_what, ok = g_ok; g_auto = g_auto_seen;
    atomic_store(&g_job, 0);
    if (what == JOB_SET) {
        char b[32]; if (ok) g_edited = 0;
        sysclock_now(b, sizeof b);
        od2_log("clock: %s", ok ? "set" : "not set");
        if (ok) ui_toast_for(3000, "CLOCK SET: %s", b); else ui_toast_for(3000, "CLOCK NOT SET: THE SYSTEM DOES NOT ALLOW IT");
    } else if (what == JOB_AUTO && !ok) ui_toast_for(3000, "NOT CHANGED: THE SYSTEM DOES NOT ALLOW IT");
}

void sysclock_open(void) { g_edited = 0; start(JOB_STATUS, 0); }

void sysclock_now(char *b, size_t n) {
    struct tm t = local(now());
    if (!strftime(b, n, "%Y-%m-%d %H:%M", &t) && n) b[0] = 0;
}
void sysclock_status(char *b, size_t n, int *good) {
    struct tm t = local(now()); char z[80];
#if defined(_WIN32)
    if (!strftime(z, sizeof z, "%Y-%m-%d %H:%M:%S", &t)) z[0] = 0;      /* its zone names are long and localised */
#else
    if (!strftime(z, sizeof z, "%Y-%m-%d %H:%M:%S %Z", &t)) z[0] = 0;
#endif
    *good = synced();
    snprintf(b, n, "Clock now: %s  \xC2\xB7  %s", z, *good ? "checked with the internet" : "not checked with the internet");
}

static const char *const ROWS[NCLOCKROWS] = { "Automatic (internet)", "Year", "Month", "Day", "Hour", "Minute", "Set the clock" };
const char *clock_row_name(int i) { return i >= 0 && i < NCLOCKROWS ? ROWS[i] : ""; }

void clock_row_value(int i, char *b, size_t n) {
    static const char *const MON[12] = { "JANUARY", "FEBRUARY", "MARCH", "APRIL", "MAY", "JUNE", "JULY", "AUGUST", "SEPTEMBER", "OCTOBER", "NOVEMBER", "DECEMBER" };
    const struct tm *t = page_time();
    switch (i) {
    case CLK_AUTO: snprintf(b, n, "%s", g_auto == -2 ? "..." : g_auto < 0 ? "NOT AVAILABLE" : g_auto ? "ON" : "OFF"); break;
    case CLK_YEAR: snprintf(b, n, "%d", t->tm_year + 1900); break;
    case CLK_MONTH: snprintf(b, n, "%s", MON[t->tm_mon % 12]); break;
    case CLK_DAY: snprintf(b, n, "%d", t->tm_mday); break;
    case CLK_HOUR: snprintf(b, n, "%02d", t->tm_hour); break;
    case CLK_MINUTE: snprintf(b, n, "%02d", t->tm_min); break;
    case CLK_SET: snprintf(b, n, "A: SET TO %04d-%02d-%02d %02d:%02d", t->tm_year + 1900, t->tm_mon + 1, t->tm_mday, t->tm_hour, t->tm_min); break;
    default: if (n) b[0] = 0;
    }
}

static int wrap(int v, int lo, int hi) { return v < lo ? hi : v > hi ? lo : v; }
static int month_days(int y, int m) {
    static const int D[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    return D[m] + (m == 1 && ((y % 4 == 0 && y % 100) || y % 400 == 0));
}
void clock_row_change(int i, int dir) {
    if (i == CLK_AUTO) { if (g_auto < 0) ui_toast("NOT AVAILABLE HERE"); else start(JOB_AUTO, !g_auto); return; }
    page_time();
    if (i == CLK_SET) {
        if (dir < 0) return;
        if (g_auto == 1 && synced()) { ui_toast_for(3000, "AUTOMATIC IS ON: SWITCH IT OFF FIRST"); return; }   /* it would be corrected at once */
        struct tm t = g_t; t.tm_isdst = -1;
        time_t s = mktime(&t);
        if (!g_edited) s = now();                           /* nothing chosen: not back to the full minute */
        if (s != (time_t)-1) start(JOB_SET, (long long)s);
        return;
    }
    dir = dir < 0 ? -1 : 1; g_edited = 1;
    switch (i) {
    case CLK_YEAR: g_t.tm_year = g_t.tm_year < 124 ? 124 : wrap(g_t.tm_year + dir, 124, 199); break;   /* 2024 .. 2099; a clock that lost its time starts at 2024 */
    case CLK_MONTH: g_t.tm_mon = wrap(g_t.tm_mon + dir, 0, 11); break;
    case CLK_DAY: g_t.tm_mday = wrap(g_t.tm_mday + dir, 1, month_days(g_t.tm_year + 1900, g_t.tm_mon)); break;
    case CLK_HOUR: g_t.tm_hour = wrap(g_t.tm_hour + dir, 0, 23); break;
    case CLK_MINUTE: g_t.tm_min = wrap(g_t.tm_min + dir, 0, 59); break;
    }
    int d = month_days(g_t.tm_year + 1900, g_t.tm_mon);
    if (g_t.tm_mday > d) g_t.tm_mday = d;
}
