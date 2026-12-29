/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Recording the master output: see record.h.
 *
 * Audio thread -> ring (about 22 s) -> writing thread -> recfile.c. The ring
 * has one writer and one reader and no locks. A "mark" travels beside it: at
 * this position, so many frames were lost (the card stood still for longer
 * than the ring lasts) or the sampling rate changed. Lost frames are written
 * as silence, so the file's timing stays right.
 *
 * The writing thread always empties the ring while Master output recording is on, also
 * between recordings; it finds the first loud sample itself. */
#include "record.h"
#include "plat.h"
#include <SDL2/SDL.h>
#include <dirent.h>
#include <math.h>
#include <stdatomic.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void od2_log(const char *fmt, ...);

#define RING (1 << 20)                    /* frames */
#define LOUD 33                           /* -60 dBFS */
#define QUIET_S 60                        /* this long below it: the set is over */
#define TAIL_S 2                          /* kept after the last sound */
#define SYNC_MS 5000

static int16_t *g_ring;
static _Atomic int64_t g_w, g_r;          /* frames written / read, ever growing */
static atomic_int g_live;                 /* the audio thread may write */
static atomic_int g_mark;                 /* 1: the mark below belongs to the reader */
static int64_t g_mark_at, g_mark_lost; static int g_mark_rate;
static int64_t g_lost; static int g_rate_in;              /* audio thread */
static _Atomic int64_t g_click_at = -1;   /* ring position of a start / stop click */

static SDL_mutex *g_mx;                   /* config, status, messages: never taken by the audio thread */
static SDL_Thread *g_th;
static atomic_int g_stop, g_active, g_wait, g_click_ms;
static RecConfig g_cfg; static int g_cfg_n;
static RecStatus g_st;
static char g_msg[4][160]; static int g_msg_n;

/* ---- audio thread ------------------------------------------------------------- */
void rec_feed(const float *st, int n, int rate) {
    if (!atomic_load_explicit(&g_live, memory_order_acquire)) return;
    int64_t w = atomic_load_explicit(&g_w, memory_order_relaxed);
    int64_t room = RING - (w - atomic_load_explicit(&g_r, memory_order_acquire));
    if (atomic_load_explicit(&g_wait, memory_order_relaxed)) while (room < n && !atomic_load(&g_stop)) { SDL_Delay(1); room = RING - (w - atomic_load(&g_r)); }
    if (room < n || (g_lost && room < RING / 4)) { g_lost += n; return; }
    if (g_lost || rate != g_rate_in) {
        if (atomic_load_explicit(&g_wait, memory_order_relaxed)) while (atomic_load(&g_mark) && !atomic_load(&g_stop)) SDL_Delay(1);
        if (atomic_load_explicit(&g_mark, memory_order_acquire)) { g_lost += n; return; }
        g_mark_at = w; g_mark_lost = g_lost; g_mark_rate = rate; g_lost = 0; g_rate_in = rate;
        atomic_store_explicit(&g_mark, 1, memory_order_release);
    }
    for (int i = 0; i < n; i++, w++) {
        int16_t *o = g_ring + 2 * (w & (RING - 1));
        for (int c = 0; c < 2; c++) { float v = st[2 * i + c]; v = v > 1 ? 1 : v > -1 ? v : -1; o[c] = (int16_t)lrintf(v * 32767); }
    }
    atomic_store_explicit(&g_w, w, memory_order_release);
}

/* ---- writing thread ------------------------------------------------------------ */
typedef struct {
    RecConfig c; int cfg_n;
    int rate;                             /* of what comes out of the ring */
    RecFile *f; char first[1200], path[1200]; int part, in_alt, fmt, out_rate;   /* format and rate: of the running recording */
    int64_t frames;                       /* recorded, held silence included */
    int64_t quiet;                        /* frames since the last loud one */
    int64_t held;                         /* of these, not written yet */
    int wait_quiet;                       /* wait for a pause before starting by itself again */
    Uint32 synced;
} Writer;

static void say(const char *fmt, ...) {
    char b[160]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    od2_log("record: %s", b);
    SDL_LockMutex(g_mx);
    if (g_msg_n == 4) { memmove(g_msg, g_msg + 1, sizeof g_msg - sizeof g_msg[0]); g_msg_n--; }
    snprintf(g_msg[g_msg_n++], sizeof g_msg[0], "%s", b);
    SDL_UnlockMutex(g_mx);
}
static const char *base_name(const char *p) { const char *a = strrchr(p, '/'); return a ? a + 1 : p; }

static void show(Writer *w) {
    atomic_store(&g_active, w->f != NULL);
    SDL_LockMutex(g_mx);
    g_st.recording = w->f != NULL;
    g_st.seconds = w->f && w->rate ? (double)w->frames / w->rate : 0;
    if (w->f) snprintf(g_st.path, sizeof g_st.path, "%s", w->path); else g_st.path[0] = 0;
    SDL_UnlockMutex(g_mx);
}

/* opening it (not only looking it up) also mounts a stick that is mounted on use */
static int dir_there(const char *p) { DIR *d = p[0] ? opendir(p) : NULL; if (d) closedir(d); return d != NULL; }

static int open_file(Writer *w, int alt) {                 /* 0, -1: cannot write there, -2: no room */
    const RecConfig *c = &w->c;
    const char *dir = alt ? c->alt : c->dir;
    w->in_alt = !strcmp(dir, c->alt);
    if (!dir_there(dir)) {
        if (!w->in_alt) { od2_log("record: %s is not there", dir); return -1; }
        plat_mkdir(dir);
    }
    long long room = plat_free_bytes(dir);
    if (room >= 0 && room < (long long)REC_MIN_FREE_MB << 20) return -2;
    rec_next_path(dir, c->base, c->by_date, c->fmt, time(NULL), w->path, sizeof w->path);
    w->f = recfile_open(w->path, c->fmt, w->rate, c->rate);
    if (!w->f) { od2_log("record: cannot open %s", w->path); return -1; }
    snprintf(w->first, sizeof w->first, "%s", w->path); w->part = 1; w->fmt = c->fmt; w->out_rate = c->rate;
    w->synced = SDL_GetTicks();
    return 0;
}

static void start(Writer *w) {
    w->frames = w->quiet = w->held = 0;
    int e = open_file(w, 0), other = 0;
    if (e && !w->in_alt) { e = open_file(w, 1); other = 1; }
    if (e) {
        if (e == -2) say("NOT RECORDING: LESS THAN %d MB FREE", REC_MIN_FREE_MB); else say("CANNOT RECORD: NO FOLDER TO WRITE TO");
        w->wait_quiet = 1;
        return;
    }
    say(other ? "FOLDER NOT USABLE: REC %s/%s" : "REC %s%s", other ? base_name(w->c.alt) : "", base_name(w->path));
    show(w);
}

static void finish(Writer *w, const char *why) {
    if (!w->f) return;
    int64_t t = w->rate ? (w->frames - w->held) / w->rate : 0;
    int64_t kept = w->frames - w->held;
    int e = recfile_close(w->f);
    w->f = NULL;
    if (!kept && w->part == 1) remove(w->path);            /* started and stopped at once: no empty file */
    else if (e) say("ERROR WHILE SAVING %s", base_name(w->path));
    else say("%sSAVED %s  %d:%02d:%02d", why, base_name(w->path), (int)(t / 3600), (int)(t / 60 % 60), (int)(t % 60));
    show(w);
}

/* the file cannot be written any more (stick pulled out, card full) */
static int broken(Writer *w) {
    char old[1200]; snprintf(old, sizeof old, "%s", w->path);
    recfile_close(w->f); w->f = NULL;
    od2_log("record: error writing %s", old);
    if (!w->in_alt && open_file(w, 1) == 0) { say("WRITE ERROR: GOING ON IN %s", base_name(w->path)); show(w); return 0; }
    say("RECORDING STOPPED: WRITE ERROR"); w->wait_quiet = 1; w->quiet = 0;
    show(w);
    return -1;
}

static int next_part(Writer *w) {
    char p[1200];
    rec_part_path(w->first, w->part + 1, p, sizeof p);
    if (recfile_close(w->f)) { w->f = NULL; say("ERROR WHILE SAVING %s", base_name(w->path)); }
    w->f = recfile_open(p, w->fmt, w->rate, w->out_rate);
    if (!w->f && !w->in_alt && open_file(w, 1) == 0) { say("WRITE ERROR: GOING ON IN %s", base_name(w->path)); show(w); return 0; }
    if (!w->f) { say("RECORDING STOPPED: WRITE ERROR"); w->wait_quiet = 1; w->quiet = 0; show(w); return -1; }
    od2_log("record: going on in %s", p);
    snprintf(w->path, sizeof w->path, "%s", p); w->part++;
    show(w);
    return 0;
}

static int put(Writer *w, const int16_t *s, int n) {
    long long most = w->c.part_bytes ? w->c.part_bytes : 4000000000LL;
    if (recfile_bytes(w->f) + 64 * 1024 > most && next_part(w)) return -1;
    if (recfile_write(w->f, s, n) == 0) return 0;
    if (broken(w)) return -1;
    if (recfile_write(w->f, s, n) == 0) return 0;
    w->in_alt = 1;
    return broken(w);
}
static int put_silence(Writer *w, int64_t n) {
    static const int16_t zero[2 * 4096];
    while (n > 0) { int k = n > 4096 ? 4096 : (int)n; if (put(w, zero, k)) return -1; n -= k; }
    return 0;
}

static int loud(const int16_t *s) { return s[0] > LOUD || s[0] < -LOUD || s[1] > LOUD || s[1] < -LOUD; }

/* n frames (at most 4096) out of the ring; s NULL: silence for lost ones */
static void take(Writer *w, const int16_t *s, int n) {
    static const int16_t zero[2 * 4096];
    if (!s) s = zero;
    while (n > 0) {
        int first = 0; while (first < n && !loud(s + 2 * first)) first++;
        if (!w->f) {
            if (w->wait_quiet) {                           /* after the limit or an error: a new set begins after a pause */
                w->quiet = first < n ? 0 : w->quiet + n;
                if (w->quiet >= (int64_t)QUIET_S * w->rate) w->wait_quiet = 0;
                return;
            }
            if (w->c.start != REC_START_AUDIO || w->c.blocked || first == n) return;
            s += 2 * first; n -= first;
            start(w);
            if (!w->f) return;
            continue;
        }
        int k = n, over = 0;
        int64_t lim = (int64_t)w->c.limit_s * w->rate;
        if (lim && w->frames + k >= lim) { k = lim > w->frames ? (int)(lim - w->frames) : 0; over = 1; }
        int last = k - 1; while (last >= 0 && !loud(s + 2 * last)) last--;       /* last loud frame of these */
        int64_t tail = (int64_t)TAIL_S * w->rate - (last < 0 ? w->quiet : 0);    /* silence still written at once */
        if (w->c.start == REC_START_AUDIO && tail > 0 && k - 1 - last > tail) { k = last + 1 + (int)tail; over = 0; }
        if (w->c.start == REC_START_AUDIO && last < 0 && tail <= 0) {
            w->quiet += k; w->held += k; w->frames += k;   /* a pause, or the end? wait and see */
        } else {
            if (w->held) { int64_t h = w->held; w->held = 0; if (put_silence(w, h)) return; }
            if (k && put(w, s, k)) return;
            w->quiet = last >= 0 ? k - 1 - last : w->quiet + k;
            w->frames += k;
        }
        s += 2 * k; n -= k;
        if (over) { finish(w, "TIME LIMIT: "); w->wait_quiet = 1; w->quiet = 0; }
        else if (w->c.start == REC_START_AUDIO && w->quiet >= (int64_t)QUIET_S * w->rate) finish(w, "");
    }
}

static void click(Writer *w) {
    if (w->f) { if (w->c.start == REC_START_BUTTON) finish(w, ""); else say("RECORDING STARTS AND STOPS WITH THE AUDIO"); }
    else if (w->c.blocked) say("NO MASTER TO RECORD IN THIS AUDIO MODE");
    else if (w->c.start != REC_START_BUTTON) say("RECORDING STARTS AND STOPS WITH THE AUDIO");
    else if (!w->rate) say("NO AUDIO TO RECORD");
    else { w->wait_quiet = 0; start(w); }
}

static void get_config(Writer *w) {
    SDL_LockMutex(g_mx);
    int changed = w->cfg_n != g_cfg_n;
    if (changed) {
        if (w->c.on != g_cfg.on || w->c.start != g_cfg.start || strcmp(w->c.dir, g_cfg.dir)) w->wait_quiet = 0;
        w->c = g_cfg; w->cfg_n = g_cfg_n;
    }
    SDL_UnlockMutex(g_mx);
    if (changed && w->f && (!w->c.on || w->c.blocked)) finish(w, "");
}

static int writer(void *u) {
    (void)u;
    plat_lower_thread(10);
    static Writer W; Writer *w = &W; memset(w, 0, sizeof *w);
    w->cfg_n = -1;
    for (;;) {
        int stop = atomic_load(&g_stop);                   /* read first: then what is in the ring is all there will be */
        get_config(w);
        int64_t r = atomic_load_explicit(&g_r, memory_order_relaxed);
        for (;;) {
            int64_t end = atomic_load_explicit(&g_w, memory_order_acquire), ck = atomic_load(&g_click_at);
            if (atomic_load_explicit(&g_mark, memory_order_acquire)) {
                if (g_mark_at == r) {
                    int64_t lost = g_mark_lost;
                    if (lost && w->f) { od2_log("record: %lld frames lost", (long long)lost); while (lost > 0) { int k = lost > 4096 ? 4096 : (int)lost; take(w, NULL, k); lost -= k; } }
                    if (g_mark_rate != w->rate) {
                        int go = w->f != NULL;             /* the output changed: go on in a new file */
                        finish(w, ""); w->rate = g_mark_rate;
                        if (go) start(w);
                    }
                    atomic_store_explicit(&g_mark, 0, memory_order_release);
                } else if (g_mark_at < end) end = g_mark_at;
            }
            if (ck >= 0 && ck <= r && !w->rate && !stop && SDL_GetTicks() - (Uint32)atomic_load(&g_click_ms) < 500) break;   /* switched on this moment: the audio is about to come */
            if (ck >= 0 && ck <= r) { atomic_store(&g_click_at, -1); get_config(w); if (w->c.on) click(w); continue; }
            if (ck >= 0 && ck < end) end = ck;
            int64_t n = end - r, wrap = RING - (r & (RING - 1));
            if (n <= 0) break;
            if (n > 4096) n = 4096;
            if (n > wrap) n = wrap;
            if (w->c.on) take(w, g_ring + 2 * (r & (RING - 1)), (int)n);
            r += n;
            atomic_store_explicit(&g_r, r, memory_order_release);
        }
        if (w->f) {
            if (SDL_GetTicks() - w->synced >= SYNC_MS) {
                w->synced = SDL_GetTicks();
                long long room;
                if (recfile_sync(w->f)) broken(w);
                else if ((room = plat_free_bytes(w->path)) >= 0 && room < (long long)REC_MIN_FREE_MB << 19) { finish(w, "CARD FULL: "); w->wait_quiet = 1; w->quiet = 0; }
            }
            show(w);
        }
        if (stop) break;
        SDL_Delay(!w->c.on ? 200 : w->c.offline ? 1 : 40);
    }
    finish(w, "");
    return 0;
}

/* ---- main thread ----------------------------------------------------------------- */
void rec_config(const RecConfig *c) {
    if (!g_th) {
        if (!c->on) return;
        if (!g_mx) g_mx = SDL_CreateMutex();
        if (!g_ring) g_ring = malloc(sizeof(int16_t) * 2 * RING);
        if (!g_mx || !g_ring) return;
        g_cfg = *c; g_cfg_n++;
        atomic_store(&g_stop, 0); atomic_store(&g_mark, 0); atomic_store(&g_click_at, -1);
        g_rate_in = 0; g_lost = 0;                         /* the audio thread keeps out until g_live */
        g_th = SDL_CreateThread(writer, "record", NULL);
        if (!g_th) return;
    } else if (memcmp(c, &g_cfg, sizeof *c)) {             /* only this thread writes g_cfg */
        SDL_LockMutex(g_mx); g_cfg = *c; g_cfg_n++; SDL_UnlockMutex(g_mx);
    } else return;
    atomic_store(&g_wait, c->offline);
    atomic_store_explicit(&g_live, c->on, memory_order_release);
}

void rec_click(void) {
    if (!g_th || !g_cfg.on) return;
    atomic_store(&g_click_ms, (int)SDL_GetTicks());
    atomic_store(&g_click_at, atomic_load(&g_w));
}

void rec_status(RecStatus *s) {
    memset(s, 0, sizeof *s);
    if (!g_th) return;
    SDL_LockMutex(g_mx); *s = g_st; s->on = g_cfg.on; s->fmt = g_cfg.fmt; SDL_UnlockMutex(g_mx);
}
int rec_active(void) { return atomic_load(&g_active); }

int rec_message(char *b, size_t n) {
    if (!g_mx) return 0;
    SDL_LockMutex(g_mx);
    int k = g_msg_n;
    if (k) { snprintf(b, n, "%s", g_msg[0]); memmove(g_msg, g_msg + 1, sizeof g_msg - sizeof g_msg[0]); g_msg_n--; }
    SDL_UnlockMutex(g_mx);
    return k > 0;
}

int rec_is_writing(const char *path) {
    if (!g_mx || !atomic_load(&g_active)) return 0;
    SDL_LockMutex(g_mx);
    int y = !strcmp(path, g_st.path);
    SDL_UnlockMutex(g_mx);
    return y;
}

void rec_close(void) {
    if (!g_th) return;
    atomic_store(&g_live, 0);
    atomic_store(&g_stop, 1);
    SDL_WaitThread(g_th, NULL); g_th = NULL;
}
