/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* The cache manager of a long ("windowed") track: one thread per track
 * that keeps the regions acache_regions() names decoded -- the playhead
 * window, every jump point, the loop and the slip position -- and frees
 * the chunks nobody needs. It decodes from the compressed file in RAM
 * (Track.file_data) with its own seeking decoder, writes into the track's
 * chunk table and publishes each block as soon as it is decoded
 * (track_publish), so the engine can play it at once.
 *
 * The audio thread never waits for anything here: it only reads the
 * per-chunk valid ranges. A chunk that is dropped is first published
 * empty and freed RETIRE_MS later, when no audio callback can still be
 * reading it; if it is needed again before that, it is reused. */
#include "od2.h"
#include "plat.h"
#include <stdlib.h>
#include <string.h>

#define BLOCK      4096          /* frames decoded between publishes */
#define WORK       16384         /* frames decoded before the plan is looked at again */
#define RETIRE_MS  250
#define MAX_RETIRE 512
#define MAX_REGIONS 64

struct PcmCache {
    Track         *t;
    SDL_Thread    *th;
    _Atomic int    stop;
    _Atomic int64_t urgent;      /* a jump needs this frame decoded first (-1 none) */
    Decoder       *dec;
    int64_t        dec_pos;      /* next frame the decoder delivers, -1 unknown */
    char           seek_file[1100];
    int            seek_saved;
    struct { int ci; Uint32 at; } ret[MAX_RETIRE];
    int            nret;
};

_Atomic int g_urgent;

static void retire(PcmCache *c, int ci) {
    for (int i = 0; i < c->nret; i++) if (c->ret[i].ci == ci) return;
    if (c->nret == MAX_RETIRE) return;                 /* keep it for now; tried again next round */
    track_publish(c->t, ci, 0, 0);
    c->ret[c->nret].ci = ci; c->ret[c->nret].at = SDL_GetTicks(); c->nret++;
}

static void free_retired(PcmCache *c, int all) {
    Uint32 now = SDL_GetTicks();
    for (int i = 0; i < c->nret; ) {
        int ci = c->ret[i].ci;
        if (all || now - c->ret[i].at >= RETIRE_MS) {
            uint64_t v = atomic_load(&c->t->valid[ci]);
            if ((uint32_t)v == (uint32_t)(v >> 32)) {          /* still empty: nobody refilled it */
                int16_t *q = c->t->chunk[ci];
                c->t->chunk[ci] = NULL;
                track_pcm_free(q);
            }
            c->ret[i] = c->ret[--c->nret];
        } else i++;
    }
}

static void unretire(PcmCache *c, int ci) {
    for (int i = 0; i < c->nret; i++) if (c->ret[i].ci == ci) { c->ret[i] = c->ret[--c->nret]; return; }
}

/* decode frames [base+a, base+b) of chunk ci; append: publish as it goes */
static int fill(PcmCache *c, int ci, int a, int b, int lo, int hi, int budget) {
    Track *t = c->t;
    int16_t *ch = t->chunk[ci];
    if (!ch) { if (!(ch = track_pcm_alloc())) return -1; t->chunk[ci] = ch; }
    else unretire(c, ci);
    int empty = hi <= lo, prepend = !empty && a < lo;
    int64_t base = (int64_t)ci << CHUNK_SHIFT, want = base + a;
    if (c->dec_pos != want) {
        double t0 = c->seek_saved ? 0 : now_seconds();
        if (!c->seek_saved && getenv("OD2_TEST") && getenv("OD2_TEST_SEEK_DELAY_MS"))   /* tests: a slow first seek, as on a handheld */
            for (int w = atoi(getenv("OD2_TEST_SEEK_DELAY_MS")); w > 0 && !atomic_load(&c->stop); w -= 10) SDL_Delay(10);
        if (decoder_seek(c->dec, want)) { c->dec_pos = -1; return -1; }
        c->dec_pos = want;
        if (!c->seek_saved && c->seek_file[0]) {
            od2_log("acache: %s first seek (seek table) took %.2f s", t->title, now_seconds() - t0);
            decoder_seek_table_save(c->dec, c->seek_file); c->seek_saved = 1;
        }
    }
    int end = prepend ? lo : b, pos = a, done = 0;
    int16_t buf[BLOCK * 2];
    while (pos < end && !atomic_load(&c->stop)) {
        int n = end - pos < BLOCK ? end - pos : BLOCK;
        n = decoder_read(c->dec, buf, n);
        if (n <= 0) {                                   /* the file ends before its header said: that is the end */
            int64_t end_at = base + pos;
            if (end_at < t->total_frames && !prepend) {
                od2_log("acache: %s ends at %.1f s, not %.1f s", t->title, (double)end_at / t->rate, (double)t->total_frames / t->rate);
                t->total_frames = end_at;
                atomic_store_explicit(&t->frames_ready, end_at, memory_order_release);
            }
            c->dec_pos = -1; break;
        }
        memcpy(ch + (size_t)pos * 2, buf, (size_t)n * 2 * sizeof *buf);
        pos += n; c->dec_pos += n; done += n;
        if (!prepend) track_publish(t, ci, empty ? a : lo, pos);       /* playable at once */
        if (!prepend && done >= budget) break;
    }
    if (prepend && pos >= end) track_publish(t, ci, a, hi);           /* contiguous with what was there */
    return done;
}

/* first piece of work: chunk ci and frames [a, b) of it still to decode */
static int need(const Track *t, int ci, int64_t from, int64_t to, int *a, int *b, int *lo, int *hi) {
    int64_t base = (int64_t)ci << CHUNK_SHIFT;
    int64_t x = from > base ? from : base, y = to < base + CHUNK_FRAMES ? to : base + CHUNK_FRAMES;
    if (x >= y) return 0;
    uint64_t v = atomic_load_explicit(&((Track *)t)->valid[ci], memory_order_acquire);
    int l = (int)(uint32_t)v, h = (int)(v >> 32), ra = (int)(x - base), rb = (int)(y - base);
    *lo = l; *hi = h;
    if (h <= l) { *a = ra; *b = rb; return 1; }
    if (ra < l) { *a = ra; *b = l; return 1; }          /* missing before what is there */
    if (rb > h) { *a = h; *b = rb; return 1; }          /* missing after it */
    return 0;
}

static int next_work(PcmCache *c, const AcacheRegion *r, int n, int64_t ph, int *ci, int *a, int *b, int *lo, int *hi) {
    const Track *t = c->t;
    int64_t u = atomic_load(&c->urgent);
    if (u >= 0) {                                       /* a jump: from its frame on, a few seconds (inside the track) */
        int64_t len = t->total_frames, e = u + 3 * (int64_t)t->rate < len ? u + 3 * (int64_t)t->rate : len;
        int k = (int)(u >> CHUNK_SHIFT);
        if (u < e && k < MAX_CHUNKS && need(t, k, u, e, a, b, lo, hi)) { *ci = k; return 1; }
        if (u < e && k + 1 < MAX_CHUNKS && need(t, k + 1, u, e, a, b, lo, hi)) { *ci = k + 1; return 1; }
        int64_t was = u;                                /* 3 s there: the library may go on */
        if (atomic_compare_exchange_strong(&c->urgent, &was, -1)) atomic_fetch_sub(&g_urgent, 1);
    }
    for (int i = 0; i < n; i++) {
        int first = (int)(r[i].from >> CHUNK_SHIFT), last = (int)((r[i].to - 1) >> CHUNK_SHIFT);
        if (i == 0) {                                   /* playhead window: ahead first, then behind */
            int pc = (int)(ph >> CHUNK_SHIFT);
            if (pc < first) pc = first; if (pc > last) pc = last;
            for (int k = pc; k <= last; k++) if (need(t, k, k == pc ? (ph > r[i].from ? ph : r[i].from) : r[i].from, r[i].to, a, b, lo, hi)) { *ci = k; return 1; }
            for (int k = pc; k >= first; k--) if (need(t, k, r[i].from, r[i].to, a, b, lo, hi)) { *ci = k; return 1; }
        } else {
            for (int k = first; k <= last; k++) if (need(t, k, r[i].from, r[i].to, a, b, lo, hi)) { *ci = k; return 1; }
        }
    }
    return 0;
}

static int cache_main(void *p) {
    PcmCache *c = p;
    Track *t = c->t;
    plat_lower_thread(8);
    int *ev = malloc(sizeof *ev * MAX_CHUNKS);
    if (!ev) return 0;
    while (!atomic_load(&c->stop)) {
        PcmHint h;
        if (!engine_track_hint(t, &h)) {                 /* not on a deck (yet): around its cue */
            memset(&h, 0, sizeof h);
            h.playhead = (int64_t)(t->default_cue * t->rate); h.slip = -1;
        }
        AcacheSettings s = acache_current();
        int64_t len = t->total_frames;
        AcacheRegion r[MAX_REGIONS];
        int n = acache_regions(h.playhead, h.slip, h.points, h.npoints, h.loop_in, h.loop_out, &s, t->rate, len, r, MAX_REGIONS);
        int64_t u = atomic_load(&c->urgent);
        if (u >= 0 && n < MAX_REGIONS) {                /* an urgent request is never evicted while it is filled */
            r[n].from = u; r[n].to = u + 3 * (int64_t)t->rate < len ? u + 3 * (int64_t)t->rate : len; r[n].prio = 0; n++;
        }
        /* drop what no region needs (first published empty, freed later) */
        int ne = acache_evict_order((const int16_t *const *)t->chunk, (int)((len >> CHUNK_SHIFT) + 1), r, n, h.playhead, ev);
        for (int i = 0; i < ne; i++) {
            uint64_t v = atomic_load(&t->valid[ev[i]]);
            if ((uint32_t)v != (uint32_t)(v >> 32)) retire(c, ev[i]);
        }
        free_retired(c, 0);
        int ci, a, b, lo, hi;
        if (next_work(c, r, n, h.playhead, &ci, &a, &b, &lo, &hi)) {
            if (fill(c, ci, a, b, lo, hi, WORK) <= 0) SDL_Delay(5);   /* no progress (seek failed, no memory): not a busy loop */
            continue;
        }
        SDL_Delay(5);
    }
    free(ev);
    return 0;
}

PcmCache *pcmcache_start(Track *t, const char *seek_file) {
    PcmCache *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->t = t; c->dec_pos = 0;
    atomic_store(&c->urgent, -1);
    c->dec = t->disc ? decoder_open(t->path, t->rate)                 /* disc play: from the SD card */
                     : decoder_open_mem(t->file_data, t->file_size, t->path, t->rate);
    if (!c->dec) { free(c); return NULL; }
    decoder_set_cancel(c->dec, &c->stop);               /* unloading stops a seek table scan at once */
    if (seek_file) {
        snprintf(c->seek_file, sizeof c->seek_file, "%s", seek_file);
        if (decoder_seek_table_load(c->dec, seek_file) == 0) { c->seek_saved = 1; cache_mark_used(seek_file); }
    }
    c->th = SDL_CreateThread(cache_main, "od2-pcmcache", c);
    if (!c->th) { decoder_close(c->dec); free(c); return NULL; }
    return c;
}

void pcmcache_stop(PcmCache *c) {
    if (!c) return;
    atomic_store(&c->stop, 1);
    SDL_WaitThread(c->th, NULL);
    if (atomic_exchange(&c->urgent, -1) >= 0) atomic_fetch_sub(&g_urgent, 1);
    c->nret = 0;                                        /* the track frees every chunk it still has */
    decoder_close(c->dec);
    free(c);
}

void pcmcache_urgent(PcmCache *c, int64_t frame) {
    if (!c) return;
    if (atomic_exchange(&c->urgent, frame < 0 ? 0 : frame) < 0) atomic_fetch_add(&g_urgent, 1);
}
int  pcmcache_ready_at(const PcmCache *c, int64_t frame) { return c && track_has(c->t, frame); }
