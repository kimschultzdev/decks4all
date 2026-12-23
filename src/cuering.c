/* SPDX-License-Identifier: GPL-3.0-or-later
 * Headphone cue ring for TWO DEVICES (see cuering.h).
 *
 * Fill. The raw count seen by the reader jumps by a whole block whenever the
 * writer's callback runs just before or just after it, so the controller works
 * on a "smooth" fill that treats the writer as continuous: the last block
 * pushed counts as arriving over one block's time after the push.
 *
 * Target. How much fill is needed depends on the devices: a USB DAC asks for
 * audio in bursts (on the R36 Ultra up to ~11 ms late at 256-frame blocks,
 * then twice in a row), and as the two clocks drift the bursts slide past the
 * master's callbacks, so the worst moment comes round only every few tens of
 * seconds. The ring starts with one reader block plus 10 ms of room for that,
 * measures at every read how far the real spare dips below the smoothed fill
 * the controller steers (the depth), and grows the room at once if a dip goes
 * deeper (a dropout adds 2 ms more). It never shrinks it: the delay must stay
 * put, or the master / headphone sync the user set would drift. The target is
 * that depth, a small margin and the extra headphone delay the user asked for.
 *
 * Speed. A PI controller turns the smoothed fill error into a reading speed
 * within +-0.5 %; the integral learns the drift between the two crystals. The
 * reader interpolates (Catmull-Rom). After a dropout it waits until the ring
 * holds the (now deeper) target again, so a dip costs one short gap, not a run
 * of them. */
#include "cuering.h"
#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

#define CR_N 32768                         /* frames, a power of two (0.7 s at 44.1 kHz) */
#define MAX_DEV 0.005                      /* reading speed limit: +-0.5 % */

static float g_cr[CR_N * 2];
static _Atomic uint64_t g_w, g_r;          /* frames written / integer read position */
static _Atomic int64_t  g_push_ns;         /* when the last block was pushed */
static _Atomic int      g_push_n;          /* its size */
static _Atomic int      g_extra;           /* extra headphone delay, frames (any thread sets it) */

/* reader only */
static double r_frac, r_fill, r_depth, r_margin, r_gain, r_integ;
static int    r_primed, r_rate, r_block, r_extra;          /* r_extra: the extra delay in effect */

/* published for the UI */
static _Atomic int s_fill, s_target, s_ppm, s_under, s_resync, s_low = 1 << 30;

static int64_t now_ns(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

void cuering_reset(int rate, int block_out, float margin_ms) {
    atomic_store(&g_w, 0); atomic_store(&g_r, 0);
    atomic_store(&g_push_ns, 0); atomic_store(&g_push_n, 0);
    memset(g_cr, 0, sizeof g_cr);
    r_rate = rate > 0 ? rate : 44100;
    r_block = block_out > 0 ? block_out : 512;
    r_margin = margin_ms * 0.001 * r_rate;
    r_depth = r_block + 4 + 0.010 * r_rate;                    /* one block, the taps, 10 ms for bursts */
    r_gain = MAX_DEV / (0.05 * r_rate);                        /* 50 ms off target -> full correction */
    r_frac = 0; r_fill = 0; r_integ = 0; r_primed = 0; r_extra = atomic_load(&g_extra);
    atomic_store(&s_fill, 0); atomic_store(&s_ppm, 0); atomic_store(&s_under, 0); atomic_store(&s_resync, 0);
    atomic_store(&s_target, (int)(r_depth + r_margin));
}

void cuering_push(const float *c, int frames) {
    uint64_t w = atomic_load_explicit(&g_w, memory_order_relaxed), r = atomic_load_explicit(&g_r, memory_order_acquire);
    int space = CR_N - (int)(w - r) - 8;                       /* keep the interpolator's history intact */
    if (frames > space) frames = space > 0 ? space : 0;      /* reader stalled: drop the newest */
    for (int i = 0; i < frames; i++) {
        uint64_t p = (w + i) & (CR_N - 1);
        g_cr[2 * p] = c[2 * i]; g_cr[2 * p + 1] = c[2 * i + 1];
    }
    atomic_store_explicit(&g_push_ns, now_ns(), memory_order_relaxed);
    atomic_store_explicit(&g_push_n, frames, memory_order_relaxed);
    atomic_store_explicit(&g_w, w + frames, memory_order_release);
}

static inline float tap(uint64_t i, int c) { return g_cr[2 * (i & (CR_N - 1)) + c]; }

/* n frames read at r + frac + i*ratio (Catmull-Rom, taps idx-1 .. idx+2); returns the end position */
static double render(float *out, uint64_t r, double frac, double ratio, int n) {
    double pos = frac;
    for (int i = 0; i < n; i++, pos += ratio) {
        double ip = floor(pos); float f = (float)(pos - ip);
        uint64_t k = r + (uint64_t)ip;
        for (int c = 0; c < 2; c++) {
            float p0 = tap(k - 1, c), p1 = tap(k, c), p2 = tap(k + 1, c), p3 = tap(k + 2, c);
            out[2 * i + c] = p1 + 0.5f * f * (p2 - p0 + f * (2.f * p0 - 5.f * p1 + 4.f * p2 - p3 + f * (3.f * (p1 - p2) + p3 - p0)));
        }
    }
    return pos;
}

void cuering_pull(float *out, int frames) {
    int64_t now = now_ns(), t; uint64_t w; int pn;
    for (int tries = 0;; tries++) {                            /* w, time and size of the same push */
        w = atomic_load_explicit(&g_w, memory_order_acquire);
        t = atomic_load_explicit(&g_push_ns, memory_order_relaxed);
        pn = atomic_load_explicit(&g_push_n, memory_order_relaxed);
        if (atomic_load_explicit(&g_w, memory_order_acquire) == w || tries > 2) break;
    }
    uint64_t r = atomic_load_explicit(&g_r, memory_order_relaxed);
    if (!t) { memset(out, 0, sizeof(float) * 2 * (size_t)frames); return; }
    double since = (double)(now - t) * 1e-9 * r_rate;
    if (since < 0) since = 0;
    if (since > pn) since = pn;
    double fill = (double)(w - r) - pn + since - r_frac;      /* the smooth fill */
    int extra = atomic_load_explicit(&g_extra, memory_order_relaxed);
    double target = r_depth + r_margin + extra;

    /* the extra delay changed: jump the read position by the difference and
     * crossfade from the old position over this block (no ramp, no click) */
    uint64_t xf_r = 0; int xf = 0;
    if (r_primed && extra != r_extra) {
        int64_t back = extra - r_extra, have = (int64_t)(w - r);
        if (have + back > CR_N - 4 * r_block) back = CR_N - 4 * r_block - have;      /* history the writer kept */
        if (have + back < frames + 8) back = frames + 8 - have;                       /* audio still to come */
        xf_r = r; xf = 1;
        r -= (uint64_t)back; fill += (double)back; r_fill += (double)back;
        r_extra += (int)back;
        if (r_extra != extra) r_extra = extra;          /* clamped: settle the rest through the speed */
    }

    if (!r_primed) {                                            /* (re)start at the target */
        if (fill < target) { memset(out, 0, sizeof(float) * 2 * (size_t)frames); return; }
        uint64_t skip = (uint64_t)(fill - target);
        r += skip; fill -= (double)skip;
        r_fill = fill; r_primed = 1; r_extra = extra;
    } else if (fill > target + 4.0 * r_block + 4096) {          /* stalled for a while: cut back */
        uint64_t skip = (uint64_t)(fill - target);
        r += skip; fill -= (double)skip; r_fill = fill;
        atomic_fetch_add_explicit(&s_resync, 1, memory_order_relaxed);
    }

    double a = (double)frames / (2.0 * r_rate);                 /* ~2 s smoothing */
    r_fill += (a > 1 ? 1 : a) * (fill - r_fill);
    double p = (r_fill - target) * r_gain;                      /* proportional, plus an integral */
    r_integ += p * frames / (10.0 * r_rate);                    /* (10 s) that takes out the clock drift */
    if (r_integ > MAX_DEV) r_integ = MAX_DEV;
    if (r_integ < -MAX_DEV) r_integ = -MAX_DEV;
    double dev = p + r_integ;
    if (dev > MAX_DEV) dev = MAX_DEV;
    if (dev < -MAX_DEV) dev = -MAX_DEV;
    double ratio = 1.0 + dev;

    /* output frame i reads at r + r_frac + i*ratio, using taps idx-1 .. idx+2 */
    int avail = (int)(w - r), n = frames;
    double need = r_frac + (frames - 1) * ratio + 3;
    double spare = avail - need;
    if (spare < atomic_load_explicit(&s_low, memory_order_relaxed)) atomic_store_explicit(&s_low, (int)floor(spare), memory_order_relaxed);
    double depth = r_fill - spare;                              /* how far the real spare dips below the controlled fill */
    if (depth > r_depth) r_depth = depth;
    /* a long stall drains the ring and the smoothed fill lags behind it, so
     * the "dip" can approach the whole fill -- with a large sync delay that
     * would push the target past the ring and the headphones would never
     * start again: no safety depth beyond an eighth of the ring */
    if (r_depth > CR_N / 8) r_depth = CR_N / 8;
    if (spare < 0) {                                            /* ran dry: play what is there */
        n = avail - 3 > r_frac ? (int)((avail - 3 - r_frac) / ratio) + 1 : 0;
        if (n > frames) n = frames;
        if (n < 0) n = 0;
        r_primed = 0;
        r_depth += 0.002 * r_rate;                              /* and keep 2 ms more from now on */
        atomic_fetch_add_explicit(&s_under, 1, memory_order_relaxed);
    }
    double pos = render(out, r, r_frac, ratio, n);
    if (xf && n > 0) {
        static float old[8192 * 2];
        int m = n < 8192 ? n : 8192;
        render(old, xf_r, r_frac, ratio, m);
        for (int i = 0; i < m; i++) {
            float g = (i + 1.f) / (float)m;
            out[2 * i] = (1 - g) * old[2 * i] + g * out[2 * i];
            out[2 * i + 1] = (1 - g) * old[2 * i + 1] + g * out[2 * i + 1];
        }
    }
    if (n < frames) memset(out + 2 * n, 0, sizeof(float) * 2 * (size_t)(frames - n));
    double adv = floor(pos);
    r_frac = pos - adv;
    atomic_store_explicit(&g_r, r + (uint64_t)adv, memory_order_release);
    atomic_store_explicit(&s_fill, (int)r_fill, memory_order_relaxed);
    atomic_store_explicit(&s_target, (int)target, memory_order_relaxed);
    atomic_store_explicit(&s_ppm, (int)lrint(dev * 1e6), memory_order_relaxed);
}

void cuering_set_extra(float ms) {
    int rate = r_rate > 0 ? r_rate : 44100;
    int frames = ms > 0 ? (int)(ms * 0.001f * rate) : 0;
    /* the target (extra + depth) must fit the ring, or after a dropout it is
     * never reached again: about 490 ms at 48 kHz, 245 ms at 96 kHz */
    int most = CR_N * 3 / 4 - 4 * (r_block > 0 ? r_block : 512);
    if (frames > most) frames = most;
    atomic_store_explicit(&g_extra, frames, memory_order_relaxed);
}

void cuering_stats(CueRingStats *s) {
    int rate = r_rate > 0 ? r_rate : 44100;
    s->fill_ms = 1000.f * (float)atomic_load_explicit(&s_fill, memory_order_relaxed) / (float)rate;
    s->target_ms = 1000.f * (float)atomic_load_explicit(&s_target, memory_order_relaxed) / (float)rate;
    s->ppm = atomic_load_explicit(&s_ppm, memory_order_relaxed);
    s->underruns = atomic_load_explicit(&s_under, memory_order_relaxed);
    s->resyncs = atomic_load_explicit(&s_resync, memory_order_relaxed);
    int low = atomic_exchange_explicit(&s_low, 1 << 30, memory_order_relaxed);
    s->low_ms = low == 1 << 30 ? 0 : 1000.f * (float)low / (float)rate;
}
