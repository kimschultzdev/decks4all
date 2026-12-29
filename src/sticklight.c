/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Stick lights (see sticklight.h). The picker is pure; the mode file part
 * writes only when the mode changes (a write takes about 1 ms on the R36,
 * and the rings follow 64 changes per second). */
#include "sticklight.h"
#include <math.h>
#include <stddef.h>

#define HOT_FLASH  0.120   /* s after a hot cue press */
#define END_WARN   30.0    /* s left */
#define BLINK      0.5     /* s per blink: half lit, half dark */

const int sticklight_defaults[SLS_N] = {
    [SLS_A_PLAY] = SL_BLUE, [SLS_B_PLAY] = SL_RED,
    [SLS_STOP] = SL_OFF, [SLS_LOOP] = SL_OFF, [SLS_IDLE] = SL_OFF, [SLS_END] = SL_RED, [SLS_HOT] = SL_WHITE,
};

static const char *const NAMES[SL_NCHOICES] = {
    "OFF", "BLACK", "RED", "GREEN", "BLUE", "YELLOW", "CYAN", "PURPLE", "WHITE", "BREATHING", "SCROLLING" };
static const char *const MODES[SL_NCHOICES] = {
    NULL, "off", "red", "green", "blue", "red_green", "green_blue", "blue_red", "red_green_blue", "breathing", "scrolling" };

const char *sticklight_choice_name(int c) { return c >= 0 && c < SL_NCHOICES ? NAMES[c] : "OFF"; }
const char *sticklight_mode(int c)        { return c >= 0 && c < SL_NCHOICES ? MODES[c] : NULL; }

int sticklight_master(const SlState *s, int prev) {
    prev = prev ? 1 : 0;
    if (s->playing[0] && s->playing[1]) {
        if (fabsf(s->gain[0] - s->gain[1]) < 1e-4f) return prev;   /* a tie: no flapping */
        return s->gain[1] > s->gain[0];
    }
    if (s->playing[0]) return 0;
    if (s->playing[1]) return 1;
    return prev;                                                    /* none: the last one */
}

double sticklight_left_s(int decoded, double length_s, double pos_s, double tempo) {
    if (!decoded || length_s <= 0) return -1;
    return (length_s - pos_s) / (1 + tempo);
}

const char *sticklight_pick(const int cfg[SLS_N], const SlState *s, int master) {
    int k = master ? 1 : 0;
    const char *m;
    if (s->since_hot < HOT_FLASH && (m = sticklight_mode(cfg[SLS_HOT]))) return m;
    if (s->playing[k] && !s->looping[k] && s->left_s[k] >= 0 && s->left_s[k] < END_WARN && cfg[SLS_END] != SL_OFF)
        return fmod(s->now, BLINK) < BLINK / 2 ? sticklight_mode(cfg[SLS_END]) : "off";
    if (s->playing[k] && s->loop_or_slip[k] && (m = sticklight_mode(cfg[SLS_LOOP]))) return m;
    /* no beat: the LED controller can't keep time (see README) */
    if (s->playing[k])               /* the master plays whenever any deck does */
        return (m = sticklight_mode(cfg[k ? SLS_B_PLAY : SLS_A_PLAY])) ? m : "off";
    if (s->playing[!k]) return "off";
    if (s->loaded[0] || s->loaded[1]) return (m = sticklight_mode(cfg[SLS_STOP])) ? m : "off";
    return (m = sticklight_mode(cfg[SLS_IDLE])) ? m : "off";
}

/* ---- the mode file ---- */
#if defined(__linux__) && !defined(__ANDROID__)
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static void mode_path(char *b, size_t n) {
    const char *d = getenv("OD2_LED_DIR");
    snprintf(b, n, "%s/mode", d && *d ? d : "/sys/class/leds/joyled");
}
int sticklight_available(void) {
    char p[600];
    mode_path(p, sizeof p);
    return access(p, F_OK) == 0;
}
#include <fcntl.h>
#include <time.h>
#include <string.h>
void od2_log(const char *fmt, ...);   /* od2.h; kept out so the unit test needs no SDL */

static char g_start[32];    /* the mode before decks4all, restored on quit */
static char g_now[32];      /* the mode written last */
static int  g_open, g_dead; /* opened; a write failed (stay silent) */

/* The controller now and then drops a command (or applies it seconds late):
 * after a change the mode goes out REPEATS more times, REPEAT_GAP apart.
 * Sending the shown mode again does not flicker (R36). */
#define REPEATS    3
#define REPEAT_GAP 0.1
static double g_at;         /* when the mode changed */
static int    g_sent;       /* sends of the current mode so far (0: not sent by us) */

static int put(const char *mode) {
    char p[600];
    mode_path(p, sizeof p);
    int fd = open(p, O_WRONLY | O_TRUNC);
    size_t n = strlen(mode);
    int ok = fd >= 0 && write(fd, mode, n) == (ssize_t)n;
    if (fd >= 0) close(fd);
    if (!ok) { od2_log("sticklight: cannot write %s -- the stick lights stay as they are", p); g_dead = 1; }
    return ok;
}

void sticklight_open(void) {
    char p[600], line[96];
    g_open = g_dead = 0; g_now[0] = 0; g_sent = 0;
    if (!sticklight_available()) return;
    mode_path(p, sizeof p);
    snprintf(g_start, sizeof g_start, "off");      /* "current: unknown" after boot: dark */
    FILE *f = fopen(p, "r");
    if (f) {
        char m[32];
        if (fgets(line, sizeof line, f) && sscanf(line, "current: %31[a-z_]", m) == 1 && strcmp(m, "unknown"))
            snprintf(g_start, sizeof g_start, "%s", m);
        fclose(f);
    }
    snprintf(g_now, sizeof g_now, "%s", g_start);
    g_open = 1;
}
void sticklight_set_at(const char *mode, double now) {
    if (!g_open || g_dead) return;
    if (!mode) mode = g_start;
    if (!strcmp(mode, g_now)) {                      /* the same: again now and then */
        /* repeat k at change + k x REPEAT_GAP (a little slack for rounding) */
        if (!g_sent || g_sent > REPEATS || now < g_at + g_sent * REPEAT_GAP - 1e-6) return;
        if (put(mode)) g_sent++;
        return;
    }
    if (!put(mode)) return;
    snprintf(g_now, sizeof g_now, "%s", mode);
    g_at = now; g_sent = 1;
    static int told;
    const char *v = getenv("OD2_LED_LOG");          /* every change (tests) */
    if (v && *v == '1') od2_log("sticklight: %s", mode);
    else if (!told) od2_log("sticklight: driving the stick lights (restores \"%s\" on quit)", g_start);
    told = 1;
}
void sticklight_set(const char *mode) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    sticklight_set_at(mode, ts.tv_sec + ts.tv_nsec / 1e9);
}
void sticklight_close(void) { sticklight_set(NULL); g_open = 0; }
#else
int  sticklight_available(void) { return 0; }
void sticklight_open(void) {}
void sticklight_set_at(const char *mode, double now) { (void)mode; (void)now; }
void sticklight_set(const char *mode) { (void)mode; }
void sticklight_close(void) {}
#endif

static volatile unsigned g_hot;
void sticklight_hot(void) { g_hot++; }
unsigned sticklight_hot_count(void) { return g_hot; }
