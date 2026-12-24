/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
#include "btout.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int bt_is(const char *name) { return name && !strcmp(name, BT_DEV_NAME); }

int bt_parse_delay(const char *line) {
    if (strncmp(line, "Delay:", 6)) return -1;
    char *end;
    double v = strtod(line + 6, &end);
    if (end == line + 6 || v < 0) return -1;
    while (*end == ' ') end++;
    return (int)(strncmp(end, "ms", 2) ? v / 10.0 + 0.5 : v + 0.5);   /* without a unit: 1/10 ms (the D-Bus value) */
}

#if defined(__linux__) && !defined(__ANDROID__)
#include <unistd.h>

/* bt_open changes the environment and popen copies it into the child: the two
 * never run at the same time (getenv/setenv are not thread-safe) */
static SDL_mutex *g_env_lock;
static SDL_mutex *env_lock(void) {
    static SDL_SpinLock once;
    SDL_AtomicLock(&once);
    if (!g_env_lock) g_env_lock = SDL_CreateMutex();
    SDL_AtomicUnlock(&once);
    return g_env_lock;
}

int bt_available(void) {
    const char *test = getenv("OD2_BT_CONF");
    if (test) return access(test, F_OK) == 0;
    return access("/usr/share/alsa/alsa.conf.d/20-bluealsa.conf", F_OK) == 0 ||
           access("/etc/alsa/conf.d/20-bluealsa.conf", F_OK) == 0;
}

/* SDL's ALSA backend opens $AUDIODEV when no device name is given: set it for
 * this one call and put back what was there, so nothing else follows it */
SDL_AudioDeviceID bt_open(const SDL_AudioSpec *want, SDL_AudioSpec *have, int flags) {
    if (!bt_available()) { SDL_SetError("bluez-alsa is not installed"); return 0; }
    SDL_LockMutex(env_lock());
    const char *old = getenv("AUDIODEV");
    char *keep = old ? strdup(old) : NULL;
    setenv("AUDIODEV", "bluealsa", 1);
    SDL_AudioDeviceID d = SDL_OpenAudioDevice(NULL, 0, want, have, flags);
    if (keep) { setenv("AUDIODEV", keep, 1); free(keep); }
    else unsetenv("AUDIODEV");
    SDL_UnlockMutex(env_lock());
    return d;
}

/* ---- connection watch ---------------------------------------------------- */
static SDL_atomic_t g_run, g_conn, g_delay = { -1 }, g_changed, g_ready;   /* g_run: the running thread's number, 0 = stop */
static int g_gen;
static SDL_Thread *g_thread;
static char g_tool[512];                  /* the bluealsa-cli command, read once at start */

/* run `<cli> <args>` with a 2 s limit; the output's lines go to fn */
static void cli(const char *args, void (*fn)(const char *line, void *ud), void *ud) {
    char cmd[1200];
    snprintf(cmd, sizeof cmd, "timeout 2 %s %s 2>/dev/null", g_tool, args);
    SDL_LockMutex(env_lock());                          /* only while the child is started */
    FILE *p = popen(cmd, "r");
    SDL_UnlockMutex(env_lock());
    if (!p) return;
    char line[512];
    while (fgets(line, sizeof line, p)) { line[strcspn(line, "\r\n")] = 0; fn(line, ud); }
    pclose(p);
}

static void pick_sink(const char *line, void *ud) {      /* the first A2DP sink: headphones, a speaker */
    char *path = ud;
    if (!path[0] && strstr(line, "/a2dpsrc/sink") && strlen(line) < 256 && !strpbrk(line, "'\"`$;&|<> "))
        snprintf(path, 256, "%s", line);
}

static void read_delay(const char *line, void *ud) {
    int d = bt_parse_delay(line);
    if (d >= 0) *(int *)ud = d;
}

static int SDLCALL watch(void *arg) {
    int me = (int)(intptr_t)arg, first = 1;              /* a thread left from an earlier start ends */
    while (SDL_AtomicGet(&g_run) == me) {
        char path[256] = "";
        cli("list-pcms", pick_sink, path);
        int delay = -1;
        if (path[0]) { char a[300]; snprintf(a, sizeof a, "info %s", path); cli(a, read_delay, &delay); }
        if (SDL_AtomicGet(&g_run) != me) break;         /* stopped meanwhile: its answer is stale */
        int conn = path[0] != 0;
        SDL_AtomicSet(&g_delay, conn ? delay : -1);
        /* the first answer is the starting state (the outputs were just opened
         * with it), not a change */
        if (SDL_AtomicSet(&g_conn, conn) != conn && !first) SDL_AtomicSet(&g_changed, 1);
        first = 0;
        SDL_AtomicSet(&g_ready, 1);
        for (int i = 0; i < 30 && SDL_AtomicGet(&g_run) == me; i++) SDL_Delay(100);
    }
    return 0;
}

void bt_poll_start(void) {
    if (g_thread || !bt_available()) return;
    const char *tool = getenv("OD2_BT_CLI");
    snprintf(g_tool, sizeof g_tool, "%s", tool && *tool ? tool : "bluealsa-cli");
    if (++g_gen <= 0) g_gen = 1;
    SDL_AtomicSet(&g_run, g_gen);
    SDL_AtomicSet(&g_conn, 0); SDL_AtomicSet(&g_delay, -1); SDL_AtomicSet(&g_changed, 0); SDL_AtomicSet(&g_ready, 0);
    g_thread = SDL_CreateThread(watch, "bluetooth", (void *)(intptr_t)g_gen);
}

/* the thread is never waited for: a hanging bluealsa-cli must not hold up the
 * caller (it ends by itself within the 2 s limit) */
void bt_poll_stop(void) {
    if (!g_thread) return;
    SDL_AtomicSet(&g_run, 0);
    SDL_DetachThread(g_thread);
    g_thread = NULL;
}
int bt_polling(void) { return g_thread != NULL; }
int bt_ready(void) { return SDL_AtomicGet(&g_ready); }
int bt_connected(void) { return SDL_AtomicGet(&g_conn); }
int bt_delay_ms(void) { return SDL_AtomicGet(&g_delay); }
int bt_take_change(void) { return SDL_AtomicSet(&g_changed, 0); }
#else
int bt_available(void) { return 0; }
void bt_poll_start(void) {}
void bt_poll_stop(void) {}
int bt_polling(void) { return 0; }
int bt_ready(void) { return 0; }
int bt_connected(void) { return 0; }
int bt_delay_ms(void) { return -1; }
int bt_take_change(void) { return 0; }
SDL_AudioDeviceID bt_open(const SDL_AudioSpec *want, SDL_AudioSpec *have, int flags) {
    (void)want; (void)have; (void)flags;
    SDL_SetError("Bluetooth output is listed by the system here");
    return 0;
}
#endif
