/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Audio cache planning: see acache.h. */
#include "acache.h"
#include <stdlib.h>

#define MIB 1048576LL
#define CHUNK_SHIFT_ 16

long long acache_pcm_bytes(double seconds, int rate) { return (long long)(seconds * rate) * 4; }

/* 11025 Hz, 4 bit, 4-byte header per 1024 samples */
long long acache_lowres_bytes(double seconds) { return (long long)(seconds * 11025.0 / 2.0 * 516.0 / 512.0); }

AcacheBytes acache_need(const AcacheSettings *s, int rate, int npoints, long long file_bytes,
                        double length_s, int lowres_on) {
    AcacheBytes b;
    b.window = acache_pcm_bytes(s->window_s, rate);
    b.points = (long long)npoints * acache_pcm_bytes(2.0 * s->pre_s, rate);
    b.files = file_bytes;
    b.lowres = lowres_on ? acache_lowres_bytes(length_s) : 0;
    b.total = b.window + b.points + b.files + b.lowres;
    return b;
}

/* bytes left for the two windows */
static long long window_room(long avail_mb, long long held, const AcacheBytes deck[2]) {
    long long room = avail_mb * MIB + held - ACACHE_RESERVE_MB * MIB;
    for (int k = 0; k < 2; k++) room -= deck[k].points + deck[k].files + deck[k].lowres;
    return room;
}

static int window_for_n(long long room, int rate, int n) {
    long long per = room / (n > 0 ? n : 1);
    int s = per > 0 ? (int)(per / ((long long)rate * 4)) : 0;
    return s / ACACHE_WINDOW_STEP * ACACHE_WINDOW_STEP;
}

static int window_for(long long room, int rate) { return window_for_n(room, rate, 2); }

int acache_max_window_s(long avail_mb, long long held, const AcacheBytes deck[2], int rate) {
    int s = window_for(window_room(avail_mb, held, deck), rate);
    return s < ACACHE_WINDOW_MIN_S ? ACACHE_WINDOW_MIN_S : s;
}

int acache_is_full_track(double length_s, int window_s, int has_stems, int seekable) {
    return length_s <= window_s || has_stems || !seekable;
}

long long acache_file_budget(long avail_mb, long long held, const AcacheSettings *s, int rate) {
    long long other = acache_pcm_bytes(s->window_s, rate) +          /* the window set: lowering it keeps larger files in RAM */
                      ACACHE_REF_POINTS * acache_pcm_bytes(2.0 * s->pre_s, rate) +
                      (s->lowres_mode != ACACHE_LOWRES_OFF ? acache_lowres_bytes(2 * 3600) : 0);
    long long room = avail_mb * MIB + held - ACACHE_RESERVE_MB * MIB - 2 * other;
    return room > 0 ? room / 2 : 0;
}

int acache_trim(const AcacheSettings *s, long avail_mb, long long held, int rate,
                AcacheBytes deck[2], const int playing[2], int *window_s_out) {
    int nd = (deck[0].window > 0) + (deck[1].window > 0);   /* decks holding a long track share the room */
    int w = window_for_n(window_room(avail_mb, held, deck), rate, nd);
    if (w >= s->window_s) { *window_s_out = s->window_s; return 0; }
    int res = 1;
    if (w < ACACHE_WINDOW_MIN_S) {
        w = ACACHE_WINDOW_MIN_S;
        for (int k = 0; k < 2; k++) if (!playing[k]) deck[k].points = 0;   /* idle decks give up their points */
        if (window_for_n(window_room(avail_mb, held, deck), rate, nd) < ACACHE_WINDOW_MIN_S) res = 2;
    }
    *window_s_out = w;
    for (int k = 0; k < 2; k++) {
        deck[k].window = acache_pcm_bytes(w, rate);
        deck[k].total = deck[k].window + deck[k].points + deck[k].files + deck[k].lowres;
    }
    return res;
}

static int add(AcacheRegion *out, int n, int max, int64_t a, int64_t b, int64_t length, int prio) {
    if (a < 0) a = 0;
    if (b > length) b = length;
    if (a >= b || n >= max) return n;
    out[n].from = a; out[n].to = b; out[n].prio = prio;
    return n + 1;
}

int acache_regions(int64_t ph, int64_t slip, const int64_t *pts, int np, int64_t li, int64_t lo,
                   const AcacheSettings *s, int rate, int64_t length, AcacheRegion *out, int max) {
    int64_t W = (int64_t)s->window_s * rate, pre = (int64_t)s->pre_s * rate;
    int n = add(out, 0, max, ph - W / 3, ph + W - W / 3, length, 0);
    for (int i = 0; i < np; i++) if (pts && pts[i] >= 0) n = add(out, n, max, pts[i] - pre, pts[i] + pre, length, 1);
    if (lo > li) {
        if (lo - li <= W) n = add(out, n, max, li - pre, lo + pre, length, 1);
        else { n = add(out, n, max, li - pre, li + pre, length, 1); n = add(out, n, max, lo - pre, lo + pre, length, 1); }
    }
    if (slip >= 0) n = add(out, n, max, slip - pre, slip + pre, length, 1);
    return n;
}

double acache_jump_delay_ms(int disc, int worst, const SdResult *r, int block_frames, int rate, double decode_ms) {
    double ms = 1000.0 * block_frames / rate + decode_ms;
    if (disc && r && r->done) {
        ms += worst ? r->seek_worst_ms : r->seek_typ_ms;
        if (r->read_mbs > 0) ms += 65536.0 / (r->read_mbs * 1e6) * 1000.0;
    }
    return ms;
}

int acache_jump_warn(double ms) { return ms > 100.0; }

typedef struct { long long dist; int idx; } Cand;
static int by_dist_desc(const void *a, const void *b) {
    long long x = ((const Cand *)a)->dist, y = ((const Cand *)b)->dist;
    return x < y ? 1 : x > y ? -1 : 0;
}

int acache_evict_order(const int16_t *const *chunks, int nchunks, const AcacheRegion *r, int nr,
                       int64_t ph, int *out) {
    Cand *c = malloc(sizeof *c * (size_t)(nchunks > 0 ? nchunks : 1));
    if (!c) return 0;
    int n = 0, pc = (int)(ph >> CHUNK_SHIFT_);
    for (int i = 0; i < nchunks; i++) {
        if (!chunks[i] || i == pc) continue;
        int64_t a = (int64_t)i << CHUNK_SHIFT_, b = a + (1 << CHUNK_SHIFT_);
        int keep = 0;
        for (int k = 0; k < nr && !keep; k++) keep = a < r[k].to && b > r[k].from;
        if (keep) continue;
        c[n].dist = llabs(a - ph); c[n].idx = i; n++;
    }
    qsort(c, (size_t)n, sizeof *c, by_dist_desc);
    for (int i = 0; i < n; i++) out[i] = c[i].idx;
    free(c);
    return n;
}
