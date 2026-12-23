/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Streaming track analysis: 3-band waveform, tempo, beat grid, auto cue.
 *
 * Fed with the decoded stereo stream (any rate). Nothing keeps the PCM:
 * memory is the waveform (3 bytes per 1/150 s) plus two envelopes.
 *
 * Tempo:  onset curve (log-energy flux of a kick band and a high band at
 *         100 Hz) -> autocorrelation peaks as candidates (60-260 BPM) ->
 *         the octave family whose beats fold sharpest -> the octave, by
 *         checking whether the off-beat holds the same kick (see below).
 * Refine: fold the onset curve over the WHOLE track at candidate tempos and
 *         keep the one whose folded histogram is sharpest. A tempo that is
 *         0.01 BPM off drifts ~25 ms across 700 beats and smears the peak,
 *         so this pins the tempo far below the 10 ms envelope resolution.
 *         Snap to an integer (or .5) BPM when it scores as well, then prefer
 *         a whole number when the grid stays locked with it (whole_bpm).
 * Phase:  compare repeated bass attacks across eight sections, then
 *         refine against the 1 ms broadband envelope. Measure bar accents
 *         relative to the final grid, including any pickup beats.
 */
#include "od2.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { double b0, b1, b2, a1, a2, z1, z2; } Biquad;

static void bq_lp(Biquad *q, double f, double rate, double Q) {
    double w = 2 * M_PI * f / rate, c = cos(w), al = sin(w) / (2 * Q), a0 = 1 + al;
    q->b0 = (1 - c) / 2 / a0; q->b1 = (1 - c) / a0; q->b2 = q->b0;
    q->a1 = -2 * c / a0; q->a2 = (1 - al) / a0; q->z1 = q->z2 = 0;
}
static void bq_hp(Biquad *q, double f, double rate, double Q) {
    double w = 2 * M_PI * f / rate, c = cos(w), al = sin(w) / (2 * Q), a0 = 1 + al;
    q->b0 = (1 + c) / 2 / a0; q->b1 = -(1 + c) / a0; q->b2 = q->b0;
    q->a1 = -2 * c / a0; q->a2 = (1 - al) / a0; q->z1 = q->z2 = 0;
}
static inline double bq_run(Biquad *q, double x) {
    double y = q->b0 * x + q->z1;
    q->z1 = q->b1 * x - q->a1 * y + q->z2;
    q->z2 = q->b2 * x - q->a2 * y;
    return y;
}

typedef struct { float *v; int n, cap; } FVec;
static void fv_push(FVec *f, float x) {
    if (f->n == f->cap) { f->cap = f->cap ? f->cap * 2 : 4096; f->v = realloc(f->v, f->cap * sizeof(float)); }
    f->v[f->n++] = x;
}

struct Analyzer {
    int     rate;
    Track  *pub;
    Biquad  w_lp, w_hp;          /* waveform bands: <250 Hz, >2.5 kHz */
    Biquad  k_lp1, k_lp2;        /* kick band, 4th order ~120 Hz */
    Biquad  h_hp;                /* onset high band > 3 kHz */
    Biquad  m_hp, m_lp;          /* mid band 300-2000 Hz (harmonic onsets) */

    /* waveform */
    double  col_len, col_acc;
    float   pk[NBANDS];
    uint8_t *wave; int wcols, wcap;

    /* onset envelope */
    double  hop_len, hop_acc;
    double  e_low, e_hi, e_mid; int e_n;
    FVec    env_low, env_hi, env_mid;

    /* fine kick envelope */
    double  fine_len, fine_acc, f_sum; int f_n;
    FVec    fine;

    int64_t frames;
    int64_t first_audible;       /* -1 until found */

    /* loudness (ITU-R BS.1770 K-weighting), 100 ms mean squares of L + R */
    Biquad  kw1[2], kw2[2];      /* [ch]: pre-filter shelf, RLB high-pass */
    double  ld_len, ld_acc, ld_sum; int ld_n;
    FVec    ld;
    int     peak;                /* |sample| max, int16 units */
    KeyDet *kd;
};

/* BS.1770 K-weighting for any sample rate (the standard 48 kHz filters
 * re-derived from their analog prototypes, as libebur128 does) */
static void kweight_init(Biquad *shelf, Biquad *hp, double rate) {
    double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
    double K = tan(M_PI * f0 / rate), Vh = pow(10, G / 20), Vb = pow(Vh, 0.4996667741545416);
    double a0 = 1 + K / Q + K * K;
    shelf->b0 = (Vh + Vb * K / Q + K * K) / a0; shelf->b1 = 2 * (K * K - Vh) / a0;
    shelf->b2 = (Vh - Vb * K / Q + K * K) / a0;
    shelf->a1 = 2 * (K * K - 1) / a0; shelf->a2 = (1 - K / Q + K * K) / a0;
    shelf->z1 = shelf->z2 = 0;
    f0 = 38.13547087602444; Q = 0.5003270373238773; K = tan(M_PI * f0 / rate);
    a0 = 1 + K / Q + K * K;
    hp->b0 = 1; hp->b1 = -2; hp->b2 = 1;
    hp->a1 = 2 * (K * K - 1) / a0; hp->a2 = (1 - K / Q + K * K) / a0;
    hp->z1 = hp->z2 = 0;
}

Analyzer *analyzer_new(int rate, Track *publish_to) {
    Analyzer *a = calloc(1, sizeof *a);
    a->rate = rate; a->pub = publish_to;
    bq_lp(&a->w_lp, 250, rate, 0.707);
    bq_hp(&a->w_hp, 2500, rate, 0.707);
    bq_lp(&a->k_lp1, 120, rate, 0.707);
    bq_lp(&a->k_lp2, 120, rate, 0.707);
    bq_hp(&a->h_hp, 3000, rate, 0.707);
    bq_hp(&a->m_hp, 300, rate, 0.707);
    bq_lp(&a->m_lp, 2000, rate, 0.707);
    a->col_len  = rate / WAVE_CPS;
    a->hop_len  = rate / ENV_RATE;
    a->fine_len = rate / FINE_RATE;
    a->first_audible = -1;
    for (int c = 0; c < 2; c++) kweight_init(&a->kw1[c], &a->kw2[c], rate);
    a->ld_len = rate / 10.0;
    a->kd = keydet_new(rate);
    return a;
}

static void wave_push(Analyzer *a) {
    if (a->wcols == a->wcap) {
        a->wcap = a->wcap ? a->wcap * 2 : 16384;
        a->wave = realloc(a->wave, (size_t)a->wcap * NBANDS);
    }
    uint8_t *c = a->wave + (size_t)a->wcols * NBANDS;
    for (int b = 0; b < NBANDS; b++) {
        float v = a->pk[b] * 170.f;                          /* 1.5 FS -> 255 */
        c[b] = v > 255.f ? 255 : (uint8_t)v;
        a->pk[b] = 0;
    }
    if (a->pub && a->pub->wave && a->wcols < MAX_WAVE_COLS) {
        memcpy(a->pub->wave + (size_t)a->wcols * NBANDS, c, NBANDS);
        atomic_store_explicit(&a->pub->wave_cols, a->wcols + 1, memory_order_release);
    }
    a->wcols++;
}

void analyzer_feed(Analyzer *a, const int16_t *s, int frames) {
    const float thr = 0.004f * 32768.f;                     /* -48 dBFS */
    for (int i = 0; i < frames; i++) {
        float l = s[2 * i], r = s[2 * i + 1];
        int al = abs(s[2 * i]), ar = abs(s[2 * i + 1]);
        if (al > a->peak) a->peak = al;
        if (ar > a->peak) a->peak = ar;
        {                                                    /* loudness */
            double kl = bq_run(&a->kw2[0], bq_run(&a->kw1[0], l * (1.0 / 32768)));
            double kr = bq_run(&a->kw2[1], bq_run(&a->kw1[1], r * (1.0 / 32768)));
            a->ld_sum += kl * kl + kr * kr; a->ld_n++;
            if (++a->ld_acc >= a->ld_len) {
                a->ld_acc -= a->ld_len;
                fv_push(&a->ld, (float)(a->ld_sum / a->ld_n));
                a->ld_sum = 0; a->ld_n = 0;
            }
        }
        if (a->first_audible < 0 && (fabsf(l) > thr || fabsf(r) > thr)) a->first_audible = a->frames;
        double x = (l + r) * (0.5 / 32768.0);
        keydet_feed(a->kd, (float)x);

        /* waveform bands */
        double lo = bq_run(&a->w_lp, x), hi = bq_run(&a->w_hp, x), mid = x - lo - hi;
        float alo = fabs(lo), ami = fabs(mid), ahi = fabs(hi);
        if (alo > a->pk[BAND_LOW])  a->pk[BAND_LOW]  = alo;
        if (ami > a->pk[BAND_MID])  a->pk[BAND_MID]  = ami;
        if (ahi > a->pk[BAND_HIGH]) a->pk[BAND_HIGH] = ahi;
        if (++a->col_acc >= a->col_len) { a->col_acc -= a->col_len; wave_push(a); }

        /* onset bands */
        double k = bq_run(&a->k_lp2, bq_run(&a->k_lp1, x));
        double h = bq_run(&a->h_hp, x);
        double m = bq_run(&a->m_lp, bq_run(&a->m_hp, x));
        a->e_low += k * k; a->e_hi += h * h; a->e_mid += m * m; a->e_n++;
        if (++a->hop_acc >= a->hop_len) {
            a->hop_acc -= a->hop_len;
            fv_push(&a->env_low, (float)log(1e-9 + a->e_low / a->e_n));
            fv_push(&a->env_hi,  (float)log(1e-9 + a->e_hi  / a->e_n));
            fv_push(&a->env_mid, (float)log(1e-9 + a->e_mid / a->e_n));
            a->e_low = a->e_hi = a->e_mid = 0; a->e_n = 0;
        }
        a->f_sum += x * x; a->f_n++;                         /* full-band energy */
        if (++a->fine_acc >= a->fine_len) {
            a->fine_acc -= a->fine_len;
            fv_push(&a->fine, (float)(a->f_sum / a->f_n));
            a->f_sum = 0; a->f_n = 0;
        }
        a->frames++;
    }
}

/* ---- tempo ------------------------------------------------------------- */

/* Sharpness of the onset curve folded at period P (in envelope samples):
 * peak of a smoothed phase histogram over its mean. Also returns the peak
 * phase in samples. */
/* fmod(x, b) for x >= 0 and a whole number b, to the last bit, without the
 * libm call: q is floor(x / b) or one off (x * ib rounds), the remainder
 * x - q * b is exact (Sterbenz), and one step puts a one-off q right. The
 * folds below call this for every onset sample, hundreds of times per track
 * (refine_t): with fmod it was ~15 % of a track's analysis. */
static inline double fmod_pos(double x, double b, double ib) {
    double q = floor(x * ib), r = x - q * b;
    if (r < 0) r = x - (q - 1) * b;
    else if (r >= b) r = x - (q + 1) * b;
    return r;
}

/* smoothed onset histogram over one period P (bins <= 256) */
static void fold_hist(const float *o, int n, double P, int bins, double *s) {
    double h[256] = {0};
    double inv = bins / P, fb = bins, ib = 1.0 / bins;
    for (int t = 0; t < n; t++) {
        if (o[t] <= 0) continue;
        double pos = fmod_pos(t * inv, fb, ib);
        int b0 = (int)pos; double fr = pos - b0;
        h[b0] += o[t] * (1 - fr);
        h[b0 + 1 == bins ? 0 : b0 + 1] += o[t] * fr;
    }
    for (int b = 0; b < bins; b++) s[b] = 0.25 * h[(b + bins - 1) % bins] + 0.5 * h[b] + 0.25 * h[(b + 1) % bins];
}

static double fold_score(const float *o, int n, double P, int bins, double *phase_out) {
    double h[256] = {0};
    double inv = bins / P, fb = bins, ib = 1.0 / bins;
    for (int t = 0; t < n; t++) {
        if (o[t] <= 0) continue;
        double pos = fmod_pos(t * inv, fb, ib);
        int b0 = (int)pos; double fr = pos - b0;
        h[b0] += o[t] * (1 - fr);
        h[b0 + 1 == bins ? 0 : b0 + 1] += o[t] * fr;
    }
    double best = -1, mean = 0; int bi = 0;
    double s[256];
    for (int b = 0; b < bins; b++) {
        s[b] = 0.25 * h[(b + bins - 1) % bins] + 0.5 * h[b] + 0.25 * h[(b + 1) % bins];
        mean += s[b];
    }
    mean /= bins;
    for (int b = 0; b < bins; b++) if (s[b] > best) { best = s[b]; bi = b; }
    if (phase_out) {
        /* parabolic interpolation around the peak bin */
        double ym = s[(bi + bins - 1) % bins], y0 = s[bi], yp = s[(bi + 1) % bins];
        double den = ym - 2 * y0 + yp, d = den != 0 ? 0.5 * (ym - yp) / den : 0;
        if (d > 0.5) d = 0.5; if (d < -0.5) d = -0.5;
        *phase_out = (bi + d) / bins * P;
    }
    return mean > 0 ? best / mean : 0;
}


/* best fold score near T: a 0.05 BPM sweep over T +-span, then +-0.08 in 0.004 steps */
static double refine_t(const float *o, int n, double T, double span, double *score) {
    double best = -1, bt = T;
    for (double b = T * (1 - span); b < T * (1 + span); b += 0.05) {
        double sc = fold_score(o, n, 60 * ENV_RATE / b, 64, NULL);
        if (sc > best) { best = sc; bt = b; }
    }
    double b0 = bt;
    for (double b = b0 - 0.08; b < b0 + 0.08; b += 0.004) {
        double sc = fold_score(o, n, 60 * ENV_RATE / b, 64, NULL);
        if (sc > best) { best = sc; bt = b; }
    }
    if (score) *score = best;
    return bt;
}

/* how much of the beat's onset energy sits on the off-beat (half a beat later) */
static double offbeat_ratio(const float *o, int n, double T) {
    double s[96]; fold_hist(o, n, 60 * ENV_RATE / T, 96, s);
    int i = 0; for (int b = 1; b < 96; b++) if (s[b] > s[i]) i = b;
    double off = 0; for (int d = -3; d <= 3; d++) { double v = s[(i + 48 + d + 96) % 96]; if (v > off) off = v; }
    return s[i] > 0 ? off / s[i] : 0;
}

_Atomic int g_bpm_lo;                                     /* 0 = AUTO */

static double acf_at(const double *acf, int len, double L) {      /* linear interpolation */
    int i = (int)L; double f = L - i;
    return i + 1 < len ? acf[i] * (1 - f) + acf[i + 1] * f : 0;
}

static int cmp_f(const void *a, const void *b) {
    float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}

/* How far the kicks drift against a grid at tempo T between the first and the last third of the
 * track (seconds), from the median attack offsets per third: a right tempo keeps them where they
 * were; a tempo 0.1 BPM off moves them ~45 ms over 6 minutes. Large (1) when there aren't enough
 * clear attacks to tell. f is the log fine envelope (FINE_RATE), o the onset curve for the phase. */
static double grid_drift(const float *f, int fn, const float *o, int n, double T, double duration) {
    double P = 60 * ENV_RATE / T, ph = 0, period = 60.0 / T;
    fold_score(o, n, P, 128, &ph);
    double t0 = ph / ENV_RATE + 0.5 / ENV_RATE;
    double med[2];
    for (int q = 0; q < 2; q++) {
        double from = q ? duration * 2 / 3 : 0, to = q ? duration : duration / 3;
        int cap = (int)((to - from) / period) + 4, nb = 0;
        float *offs = malloc(cap * sizeof(float));
        double t = t0 + ceil((from - t0) / period) * period;
        for (; t < to && nb < cap; t += period) {
            int c = (int)(t * FINE_RATE), lo = c - 40, hi = c + 40;
            if (lo < 2 || hi >= fn - 1) continue;
            float bd = 0; int bi = -1; float peak = -99;
            for (int i = lo; i <= hi; i++) {
                float d = f[i + 1] - f[i - 2];
                if (d > bd) { bd = d; bi = i; }
                if (f[i] > peak) peak = f[i];
            }
            if (bi >= 0 && peak > -9.2f && bd > 1.4f) offs[nb++] = (float)(bi / FINE_RATE - t);
        }
        if (nb < 12) { free(offs); return 1; }
        qsort(offs, nb, sizeof(float), cmp_f);
        med[q] = offs[nb / 2];
        free(offs);
    }
    return fabs(med[1] - med[0]);
}

/* Whole numbers. Nearly every track is made at a whole-number tempo, so a result with decimals
 * is more likely a measuring error than the truth. Tried, nearest first:
 *  - the whole numbers either side (within 0.35 BPM), kept if the grid stays locked to the kicks
 *    from the first third of the track to the last as well as the decimal tempo did (within 6 ms);
 *  - 3/2, 2/3, 4/3 and 3/4 of it, when one is a whole number and folds the beats at least as sharply
 *    and stays locked (85.33 -> 128).
 * A track really off the whole numbers (tape-era recordings, live drummers) drifts against every
 * candidate and keeps its decimals. */
static double whole_bpm(const float *f, int fn, const float *o, int n, double fb, double duration, int lo_range) {
    if (fabs(fb - round(fb)) * duration / 60 < 0.005) return round(fb);
    double d0 = grid_drift(f, fn, o, n, fb, duration);
    int dbg = getenv("OD2_DEBUG_TEMPO") != NULL;
    if (dbg) fprintf(stderr, "  whole: %.4f drifts %.1f ms\n", fb, d0 * 1000);
    /* 1. the neighbours, nearest first */
    double c1 = round(fb), c2 = fb < c1 ? c1 - 1 : c1 + 1;
    double near[2] = { c1, c2 };
    for (int i = 0; i < 2; i++) {
        double c = near[i];
        if (fabs(c - fb) > 0.35) continue;
        double d = grid_drift(f, fn, o, n, c, duration);
        if (dbg) fprintf(stderr, "  whole: %.0f drifts %.1f ms\n", c, d * 1000);
        if (d <= d0 + 0.006 && d < 0.020) return c;
    }
    /* Integer preference must never change the chosen octave. */
    double fs0 = fold_score(o, n, 60 * ENV_RATE / fb, 64, NULL);
    const double ratios[4] = { 1.5, 2.0 / 3, 4.0 / 3, 0.75 };
    for (int i = 0; i < 4; i++) {
        double c = round(fb * ratios[i]);
        if (c < 60 || c > 262 || fabs(fb * ratios[i] - c) > 0.05) continue;
        if (lo_range > 0 && (c < lo_range || c >= 2 * lo_range)) continue;
        double fs = fold_score(o, n, 60 * ENV_RATE / c, 64, NULL), d = grid_drift(f, fn, o, n, c, duration);
        if (dbg) fprintf(stderr, "  whole: x%.2f -> %.0f folds %.2f (was %.2f), drifts %.1f ms\n", ratios[i], c, fs, fs0, d * 1000);
        if (fs >= fs0 && d < 0.015) return c;
    }
    return fb;
}

/* ---- loudness --------------------------------------------------------------
 * Integrated loudness: BS.1770-4 (400 ms blocks, 75 % overlap, -70 LUFS
 * absolute and -10 LU relative gates).
 * Loud parts: 3 s short-term windows every second, gated the same way, then
 * the power mean of the loudest 50 / 30 / 20 / 10 % of the windows, leaving
 * out the top 5 % (default: loudest 30 %, i.e. 70th-95th percentile): the
 * drops and choruses, without the single loudest moments. A percentile is a
 * plain sort -- no model, nothing to "guess" -- and it ignores long quiet
 * intros and breakdowns, which is what a DJ hears when matching levels. */
static double lufs_of(double ms) { return -0.691 + 10 * log10(ms > 1e-12 ? ms : 1e-12); }
static void loudness(const FVec *ld, float *integ, float top[4]) {
    int n = ld->n;
    *integ = LOUD_UNKNOWN;
    for (int i = 0; i < 4; i++) top[i] = LOUD_UNKNOWN;
    if (n < 4) return;
    double sum = 0, gsum = 0; int cnt = 0, gcnt = 0;
    for (int j = 0; j + 4 <= n; j++) {
        double z = (ld->v[j] + ld->v[j + 1] + ld->v[j + 2] + ld->v[j + 3]) * 0.25;
        if (lufs_of(z) > -70) { sum += z; cnt++; }
    }
    if (!cnt) return;
    double rel = lufs_of(sum / cnt) - 10;
    for (int j = 0; j + 4 <= n; j++) {
        double z = (ld->v[j] + ld->v[j + 1] + ld->v[j + 2] + ld->v[j + 3]) * 0.25;
        double L = lufs_of(z);
        if (L > -70 && L > rel) { gsum += z; gcnt++; }
    }
    if (!gcnt) return;
    *integ = (float)lufs_of(gsum / gcnt);
    for (int i = 0; i < 4; i++) top[i] = *integ;
    int nw = n >= 30 ? (n - 30) / 10 + 1 : 0;
    if (nw < 3) return;
    float *w = malloc(nw * sizeof(float)); int m = 0;
    for (int k = 0; k < nw; k++) {
        double z = 0; for (int j = 0; j < 30; j++) z += ld->v[k * 10 + j];
        z /= 30;
        double L = lufs_of(z);
        if (L > -70 && L > *integ - 10) w[m++] = (float)z;
    }
    if (m >= 3) {
        qsort(w, m, sizeof(float), cmp_f);                  /* mean squares, ascending = by loudness */
        static const double FROM[4] = { 0.50, 0.70, 0.80, 0.90 };
        int hi = (int)(m * 0.95); if (hi > m) hi = m;
        for (int i = 0; i < 4; i++) {
            int lo = (int)(m * FROM[i]); if (lo >= hi) lo = hi - 1; if (lo < 0) lo = 0;
            double z = 0; for (int j = lo; j < hi; j++) z += w[j];
            top[i] = (float)lufs_of(z / (hi - lo));
        }
    }
    free(w);
}

/* Reward sustained bass attacks rather than large log changes out of silence.
 * Each section gets one vote so a single loud break cannot set the phase.
 * Measure the rise across the boundary between hops, not at the bass peak. */
static double kick_phase(const float *low, int n, double period, double fallback, const float *fine, int fn) {
    enum { BINS = 96, PARTS = 8 };
    double h[PARTS][BINS] = {{0}}, sum[BINS] = {0};
    for (int t = 0; t < n; ++t) {
        double pos = t * BINS / period;
        int i = (int)pos, b = i % BINS;
        double frac = pos - i;
        h[(long long)t * PARTS / n][b] += low[t] * (1 - frac);
        h[(long long)t * PARTS / n][(b+1)%BINS] += low[t] * frac;
    }
    int best = 0, votes = 0;
    for (int b = 0; b < BINS; ++b) {
        for (int j = 0; j < PARTS; ++j) sum[b] += h[j][b];
        if (sum[b] > sum[best]) best = b;
    }
    double total = 0, other = 0;
    for (int b = 0; b < BINS; ++b) {
        int d = abs(b-best);
        total += sum[b];
        if (d > 9 && d < BINS-9 && sum[b] > other) other = sum[b];
    }
    for (int j = 0; j < PARTS; ++j) {
        int peak = 0;
        for (int b = 1; b < BINS; ++b) if (h[j][b] > h[j][peak]) peak = b;
        int d = abs(peak-best);
        if (h[j][peak] > 0 && (d <= 5 || d >= BINS-5)) ++votes;
    }
    double phase = best * period / BINS;
    if (getenv("OD2_DEBUG_TEMPO"))
        fprintf(stderr,"  kick: shift %.3f votes %d contrast %.2f ratio %.2f\n",
                remainder((phase-fallback)/period,1), votes, sum[best]*BINS/(total+1e-10),sum[best]/(other+1e-10));
    if (votes < 4 || sum[best]*BINS < 2.4*total || sum[best] < 1.10*other || !fine)
        return fallback;

    /* A kick can take 80 ms to reach full weight. Find a repeatable
     * broadband edge leading into it. Limit each edge's vote so that
     * isolated edits and silences cannot pull the grid. */
    enum { SIZE = 512 };
    double edges[SIZE] = {0}, p = period * FINE_RATE / ENV_RATE;
    for (int i = 2; i < fn-1; ++i) {
        double jump = fine[i+1]-fine[i-2];
        if (jump < 0.8 || fine[i+1] < -10) continue;
        int b = (int)(llround((double)i*SIZE/p) % SIZE);     /* double: i*SIZE overflows int past ~70 min */
        edges[b] += fmin(6,jump);
    }
    double high = 0, at = fallback, mean = 0;
    for (int i = 0; i < SIZE; ++i) {
        double t = period*i/SIZE;
        double lead = remainder(phase-t,period)/ENV_RATE;
        mean += edges[i];
        if (lead < -0.010 || lead > fmin(0.095,0.23*period/ENV_RATE)) continue;
        double score = 0;
        for (int j = -4; j <= 4; ++j) score += edges[(i+j+SIZE)%SIZE];
        if (score > high) { at = t; high = score; }
    }
    if (high > 1.8*mean*9/SIZE) return at;
    /* In compressed mixes with no sharp edge, only resolve a clear
     * half-beat ambiguity. Retain the original sub-beat timing. */
    double half = fallback + 0.5*period;
    double lag = remainder(phase-half,period)/ENV_RATE;
    if (votes >= 6 && lag >= -0.012 && lag <= 0.085 && sum[best] > 1.3*other)
        return half;
    return fallback;
}

/* Beat numbers are relative to the final attack-locked first beat. A pickup
 * of one beat makes first_beat beat FOUR, not beat two. Weak or conflicting
 * accents leave the first audible grid beat as the bar origin. */
static int downbeat_phase(const float *low, int n, double first, double period) {
    double energy[4] = {0};
    int bars = 0, votes[4] = {0};
    for (double t = first; t + 3*period + 2 < n; t += 4*period) {
        double a[4] = {0}, sum = 0;
        int best = 0;
        for (int j = 0; j < 4; ++j) {
            int center = (int)lround(t+j*period);
            for (int i = center-2; i <= center+2; ++i)
                if (i >= 0 && i < n && low[i] > a[j]) a[j] = low[i];
            sum += a[j];
            if (a[j] > a[best]) best = j;
        }
        if (sum < 0.02) continue;
        for (int j = 0; j < 4; ++j) energy[j] += a[j]/sum;
        if (a[best] > 0.30*sum) ++votes[best];
        ++bars;
    }
    int best = 0;
    for (int j = 1; j < 4; ++j) if (energy[j] > energy[best]) best = j;
    if (bars < 4 || votes[best]*2 < bars) return 0;
    for (int j = 0; j < 4; ++j) if (j != best && energy[best] < 1.18*energy[j]) return 0;
    return (4-best)%4;
}

int analyzer_finish(Analyzer *a, AnalysisResult *r) {
    memset(r, 0, sizeof *r);
    if (a->col_acc > 0) wave_push(a);
    r->duration = (double)a->frames / a->rate;
    r->audio_start = a->first_audible >= 0 ? (double)a->first_audible / a->rate : 0;
    if (a->ld_n > a->ld_len / 4) fv_push(&a->ld, (float)(a->ld_sum / a->ld_n));
    loudness(&a->ld, &r->lufs, r->lufs_top);
    r->lufs_loud = r->lufs_top[1];
    r->key = keydet_finish(a->kd, &r->key_conf);
    r->peak_db = a->peak > 0 ? (float)(20 * log10(a->peak / 32768.0)) : -96.f;

    /* waveform gain from the 99.5th percentile column */
    if (a->wcols > 0) {
        int n = a->wcols; float *mx = malloc(n * sizeof(float));
        for (int i = 0; i < n; i++) {
            uint8_t *c = a->wave + (size_t)i * NBANDS;
            int m = c[0]; if (c[1] > m) m = c[1]; if (c[2] > m) m = c[2];
            mx[i] = m;
        }
        qsort(mx, n, sizeof(float), cmp_f);
        float p = mx[(int)(n * 0.995)];
        free(mx);
        r->wave_gain = p > 1 ? 235.f / p : 1.f;
        if (r->wave_gain > 8.f) r->wave_gain = 8.f;
        if (r->wave_gain < 0.8f) r->wave_gain = 0.8f;
        r->wave = a->wave; r->wave_cols = a->wcols;
        a->wave = NULL;
    }

    int n = a->env_low.n;
    if (a->first_audible < 0 || n < (int)(ENV_RATE * 8)) return -1;                 /* < 8 s: no tempo */

    /* onset curve: rectified log-energy flux, local mean removed.
     * Mid-band (300-2000 Hz) flux catches harmonic changes that the kick and
     * hi-hat bands miss in ambient / pad intros and melodic passages. */
    float *o = calloc(n, sizeof(float));
    for (int t = 1; t < n; t++) {
        float dl = a->env_low.v[t] - a->env_low.v[t - 1];
        float dh = a->env_hi.v[t]  - a->env_hi.v[t - 1];
        float dm = a->env_mid.v[t] - a->env_mid.v[t - 1];
        o[t] = (dl > 0 ? dl : 0) + 0.5f * (dh > 0 ? dh : 0) + 0.3f * (dm > 0 ? dm : 0);
    }
    {
        int W = (int)(ENV_RATE * 0.5);
        float *m = calloc(n, sizeof(float));
        double acc = 0;
        for (int t = 0; t < n; t++) {
            acc += o[t]; if (t >= W) acc -= o[t - W];
            m[t] = acc / (t < W ? t + 1 : W);
        }
        for (int t = 0; t < n; t++) { float v = o[t] - m[t]; o[t] = v > 0 ? v : 0; }
        free(m);
    }

    if (getenv("OD2_DUMP_ONSET")) {                        /* analysis research: dump the onset curves */
        FILE *df = fopen(getenv("OD2_DUMP_ONSET"), "wb");
        if (df) {
            fwrite(&n, sizeof n, 1, df); fwrite(o, sizeof(float), n, df);
            for (int t = 0; t < n; t++) { float dl = t ? a->env_low.v[t] - a->env_low.v[t - 1] : 0; float v = dl > 0 ? dl : 0; fwrite(&v, sizeof v, 1, df); }
            fclose(df);
        }
    }
    /* kick-band onsets alone (same treatment): used to tell the octave */
    float *ol = calloc(n, sizeof(float));
    for (int t = 1; t < n; t++) { float dl = a->env_low.v[t] - a->env_low.v[t - 1]; ol[t] = dl > 0 ? dl : 0; }
    {
        int W = (int)(ENV_RATE * 0.5);
        float *m = calloc(n, sizeof(float));
        double acc = 0;
        for (int t = 0; t < n; t++) {
            acc += ol[t]; if (t >= W) acc -= ol[t - W];
            m[t] = acc / (t < W ? t + 1 : W);
        }
        for (int t = 0; t < n; t++) { float v = ol[t] - m[t]; ol[t] = v > 0 ? v : 0; }
        free(m);
    }

    /* Tempo, 60-260 BPM, in three steps (tuned on house, techno, psytrance,
     * hardstyle, hardcore / frenchcore up to 245, drum & bass, dubstep, hip-hop):
     * 1. candidates: the strongest autocorrelation peaks, with their doubles
     *    and halves, each refined to its sharpest fold over the whole track;
     * 2. family: candidates an octave apart are one family; the family whose
     *    beats line up sharpest wins (this rejects the 2/3 and 4/3 tempos that
     *    off-beat hats and bass create);
     * 3. octave: start in 88-176 BPM and double while the off-beat holds the
     *    same kick (kick-band onsets on the half beat >= 70 % of the beat, and
     *    the kick pattern folds >= 1.2x sharper at the double) -- that is a
     *    fast track (hardstyle, hardcore, frenchcore), not off-beat bass. */
    const double TMIN = 60, TMAX = 262;
    int lacf = (int)(60 * ENV_RATE / TMIN) + 3;
    double *acf = calloc(lacf + 1, sizeof(double));
    for (int L = 1; L <= lacf && L < n; L++) {
        double sum = 0;
        for (int t = 0; t + L < n; t++) sum += o[t] * o[t + L];
        acf[L] = sum / (n - L);
    }
    enum { NG = 809, NPK = 6, NC = NPK * 3, NF = NC };
    double gv[NG], cand[NC]; int nc = 0;
    for (int g = 0; g < NG; g++) gv[g] = acf_at(acf, lacf + 1, 60 * ENV_RATE / (TMIN + g * 0.25));
    /* Pick peaks from raw ACF, then rank families using the harmonic comb
     * filter score (which naturally suppresses sub-harmonic ghosts). */
    int pk[NPK]; int np = 0;
    for (int k = 0; k < NPK; k++) {
        int bi = -1;
        for (int g = 1; g < NG - 1; g++) {
            if (gv[g] < gv[g - 1] || gv[g] < gv[g + 1]) continue;
            int used = 0; for (int q = 0; q < np; q++) if (pk[q] == g) used = 1;
            if (!used && (bi < 0 || gv[g] > gv[bi])) bi = g;
        }
        if (bi < 0) break;
        pk[np++] = bi;
    }
    free(acf);
    for (int k = 0; k < np; k++)
        for (int m = 0; m < 3; m++) {
            double t = (TMIN + pk[k] * 0.25) * (m == 0 ? 0.5 : m == 1 ? 1 : 2);
            if (t < TMIN || t > TMAX - 2) continue;
            int dup = 0; for (int q = 0; q < nc; q++) if (fabs(cand[q] / t - 1) < 0.001) dup = 1;
            if (!dup) cand[nc++] = t;
        }
    double fam_b[NF], fam_s[NF]; int nf = 0;
    for (int q = 0; q < nc; q++) {
        double sc, t = refine_t(o, n, cand[q], 0.012, &sc), b = t;
        while (b < 88) b *= 2;
        while (b >= 176) b /= 2;
        int f = 0; while (f < nf && fabs(fam_b[f] / b - 1) >= 0.01) f++;
        if (f == nf) { fam_b[nf] = b; fam_s[nf] = sc; nf++; } else if (sc > fam_s[f]) { fam_b[f] = b; fam_s[f] = sc; }
    }
    double bb = 120;
    if (nf) {
        int f = 0; for (int q = 1; q < nf; q++) if (fam_s[q] > fam_s[f]) f = q;
        if (getenv("OD2_DEBUG_TEMPO")) for (int q = 0; q < nf; q++) fprintf(stderr, "  family %.2f score %.3f%s\n", fam_b[q], fam_s[q], q == f ? " *" : "");
        bb = refine_t(o, n, fam_b[f], 0.006, NULL);
        int lo = atomic_load(&g_bpm_lo);
        if (lo > 0) {                                   /* a range chosen in Settings: put it there */
            double b0 = bb;
            while (bb < lo) bb *= 2;
            while (bb >= 2 * lo) bb /= 2;
            if (bb != b0) bb = refine_t(o, n, bb, 0.003, NULL);
        } else if (2 * bb <= TMAX) {
            double sl, sl2, rl = offbeat_ratio(ol, n, bb);
            refine_t(ol, n, bb, 0.003, &sl); refine_t(ol, n, 2 * bb, 0.003, &sl2);
            double gk = sl > 0 ? sl2 / sl : 0;
            int dbl;
            double comb_S = 0, comb_G = 0;
            if (bb > 116.5) {
                /* The double is 233+: require clear off-beat evidence from
                 * BOTH kick and all-onset bands.  The old test used only kick,
                 * which was fooled by syncopated bass (e.g. 180 BPM read as
                 * 240 because the bass pattern has a strong off-beat).
                 * The onsets are log-energy rises, so a quiet off-beat bass
                 * note scores almost like a kick (indie dance at 125 read as
                 * 250). A real double has the same kick on the off-beat: also
                 * require >= 30 % of the beat's kick-band ENERGY there. */
                double so, so2; refine_t(o, n, bb, 0.003, &so); refine_t(o, n, 2 * bb, 0.003, &so2);
                double ra = offbeat_ratio(o, n, bb), ga = so > 0 ? so2 / so : 0;
                float *el = malloc(n * sizeof(float));
                for (int t = 0; t < n; t++) el[t] = expf(a->env_low.v[t]);
                double re = offbeat_ratio(el, n, bb);
                free(el);
                comb_S = (rl + ra) / 2; comb_G = (gk + ga) / 2;
                dbl = rl >= 0.7 && ra >= 0.55 && gk >= 1.25 && re >= 0.3;
                if (getenv("OD2_DEBUG_TEMPO")) fprintf(stderr, "  high zone: onsets off-beat %.2f, gain %.2f, kick energy off-beat %.2f\n", ra, ga, re);
            }
            else {
                /* 88-116 BPM: the double (176-232) is the hardcore / frenchcore / D&B
                 * zone, where a half-time reading is the usual mistake. Kick-band and
                 * all-onset evidence are averaged: S how much the half beat carries,
                 * G how much sharper the pattern folds at the double. Tuned on 72
                 * tracks with known tempo (SOPHIE - Ponyboy 108 stays 108). */
                double so, so2; refine_t(o, n, bb, 0.003, &so); refine_t(o, n, 2 * bb, 0.003, &so2);
                double ra = offbeat_ratio(o, n, bb), ga = so > 0 ? so2 / so : 0;
                comb_S = (rl + ra) / 2; comb_G = (gk + ga) / 2;
                dbl = (comb_S >= 0.75 && comb_G >= 1.08)
                   || (comb_S >= 0.62 && comb_G >= 1.22)
                   || (ra >= 0.75 && ga >= 1.35);
                if (getenv("OD2_DEBUG_TEMPO")) fprintf(stderr, "  low zone: onsets off-beat %.2f, gain %.2f  S %.3f G %.3f\n", ra, ga, comb_S, comb_G);
            }
            /* Above 200 BPM require an independently sharper kick fold,
             * unless the combined evidence is overwhelming. */
            if (2*bb > 200 && gk < 1.20 && !(comb_S >= 0.85 && comb_G >= 1.15)) dbl = 0;
            if (getenv("OD2_DEBUG_TEMPO")) fprintf(stderr, "  octave check %.2f: off-beat kick %.3f, gain %.4f -> %s\n", bb, rl, gk, dbl ? "double" : "keep");
            if (dbl) bb = refine_t(o, n, 2 * bb, 0.003, NULL);
        }
    }

    double fb = bb, fs = -1;
    /* Drift-aware sweep: a tempo that drifts against the kicks across the track
     * gets a penalty, so the sweep naturally finds the tempo where the grid
     * stays locked from start to finish. Tracks with live drummers or tape-era
     * wobble converge on the best single tempo rather than an average. */
    int have_fine = a->fine.n > 100;
    float *flog = NULL; int fn = 0;
    if (have_fine) {
        fn = a->fine.n;
        flog = malloc(fn * sizeof(float));
        for (int i = 0; i < fn; i++) flog[i] = logf(a->fine.v[i] + 1e-6f);
    }
    for (double b = bb - 0.08; b <= bb + 0.08; b += 0.002) {
        double sc = fold_score(o, n, 60 * ENV_RATE / b, 64, NULL);
        if (have_fine && r->duration > 30) {
            double d = grid_drift(flog, fn, o, n, b, r->duration);
            if (d < 0.025) sc *= 1.0 + 0.15 * (0.025 - d) / 0.025;
            else sc *= fmax(0.7, 1.0 - 2.0 * (d - 0.025));
        }
        if (sc > fs) { fs = sc; fb = b; }
    }
    /* Snap to an integer (or .5) BPM when the difference could not be told
     * apart over this track anyway: total drift across all its beats under
     * 0.016 beats (~8 ms). A real 127.5 drifts by beats, so it never snaps.
     * Comparing fold scores instead is unreliable: the score ripples as the
     * peak straddles histogram bins. */
    double nbeats = (r->duration * fb) / 60.0;
    double snaps[2] = { round(fb), round(fb * 2) / 2 };
    for (int i = 0; i < 2; i++) {
        double drift = fabs(snaps[i] - fb) * nbeats / fb;
        if (drift < 0.016) { fb = snaps[i]; fs = fold_score(o, n, 60 * ENV_RATE / fb, 64, NULL); break; }
    }
    /* whole numbers first (see whole_bpm) */
    if (have_fine) {
        double w = whole_bpm(flog, fn, o, n, fb, r->duration, atomic_load(&g_bpm_lo));
        if (w != fb) { fb = w; fs = fold_score(o, n, 60 * ENV_RATE / fb, 64, NULL); }
    }

    /* Refinement may have crossed the exact edge of a selected octave. */
    int range = atomic_load(&g_bpm_lo);
    if (range > 0) {
        while (fb < range) fb *= 2;
        while (fb >= 2*range) fb /= 2;
    }
    if (getenv("OD2_DEBUG_TEMPO"))
        fprintf(stderr, "  fold %.3f, final %.4f score %.3f\n", bb, fb, fs);
    r->bpm = fb;
    r->confidence = fold_score(o, n, 60 * ENV_RATE / fb, 64, NULL);

    /* phase: peak of the folded histogram (the MODE of the onsets -- robust
     * to side-chain pumping that drags any mean-based phase).
     * Also compute an exponentially weighted fold (decay ~8 s) that emphasises
     * the second half of the track -- what the DJ hears approaching the mix
     * point.  When the two disagree by more than a quarter beat, prefer the
     * weighted version: the ending is more reliable than a long ambient intro. */
    double P = 60 * ENV_RATE / fb, ph = 0;
    fold_score(o, n, P, 128, &ph);
    {
        double decay = 8.0 * ENV_RATE;
        double wh[128] = {0};
        for (int t = 0; t < n; t++) {
            if (o[t] <= 0) continue;
            double w = exp((t - n) / decay);
            double pos = fmod_pos(t * 128.0 / P, 128.0, 1.0 / 128);
            int b0 = (int)pos; double fr = pos - b0;
            wh[b0] += o[t] * w * (1 - fr);
            wh[b0 + 1 == 128 ? 0 : b0 + 1] += o[t] * w * fr;
        }
        double ws[128], wbest = -1; int wbi = 0;
        for (int b = 0; b < 128; b++) {
            ws[b] = 0.25 * wh[(b + 127) % 128] + 0.5 * wh[b] + 0.25 * wh[(b + 1) % 128];
            if (ws[b] > wbest) { wbest = ws[b]; wbi = b; }
        }
        double ym = ws[(wbi + 127) % 128], y0 = ws[wbi], yp = ws[(wbi + 1) % 128];
        double den = ym - 2 * y0 + yp, d = den != 0 ? 0.5 * (ym - yp) / den : 0;
        if (d > 0.5) d = 0.5; if (d < -0.5) d = -0.5;
        double wph = (wbi + d) / 128.0 * P;
        double diff = fabs(remainder((wph - ph) / P, 1.0));
        if (diff > 0.25 && wbest > 0) {
            if (getenv("OD2_DEBUG_TEMPO"))
                fprintf(stderr, "  phase: uniform %.2f vs weighted %.2f (diff %.2f beats) -> weighted\n",
                        ph / P, wph / P, diff);
            ph = wph;
        }
    }

    double period = 60.0 / fb;
    /* Reuse the octave envelope storage for linear bass energy. */
    for (int t = 0; t < n; ++t) ol[t] = expf(a->env_low.v[t]);
    double prev = 0, history[3] = {0};
    for (int t = 0; t < n; ++t) {
        double next = t+2 < n ? ol[t]+ol[t+1]+ol[t+2] : 0;
        double rise = next - prev;
        prev += ol[t] - history[t%3];
        history[t%3] = ol[t];
        ol[t] = rise > 0 ? (float)sqrt(rise) : 0;
    }
    double t0 = kick_phase(ol, n, P, ph + 0.5, flog, fn) / ENV_RATE;

    /* If the first sound itself repeats strongly throughout the track,
     * prefer that timing over an equally strong syncopated bass or hat.
     * Ignore intros with no corroborating peak on the folded beat. */
    double onset[64], strongest = 0, total = 0, start_score = 0;
    fold_hist(o, n, P, 64, onset);
    free(o);
    int start_bin = (int)lround((r->audio_start*ENV_RATE - 0.5)*64/P);
    for (int b = 0; b < 64; ++b) {
        double sc = 0;
        for (int j = -2; j <= 2; ++j) sc += onset[(b+j+64)%64];
        if (sc > strongest) strongest = sc;
        if (b == (start_bin%64+64)%64) start_score = sc;
        total += sc;
    }
    int anchored = start_score*64 > 2*total && start_score >= 0.72*strongest;
    if (anchored) t0 = fmod(r->audio_start,period);

    /* Pull onto the attacks. A kick's low band keeps building for ~40 ms
     * after the hit, so its steepest rise is the BODY, not the beat. The hit
     * itself is a broadband click: the steepest rise of log full-band energy
     * at 1 ms resolution. Median over all beats. */
    if (have_fine) {
        float *f = flog;
        for (int pass = 0; pass < 2; pass++) {
            int nb = 0, cap = (int)(r->duration / period) + 8;
            float *offs = malloc(cap * sizeof(float));
            for (double t = fmod(t0, period); t < r->duration && nb < cap; t += period) {
                int c = (int)(t * FINE_RATE);
                int radius = anchored ? 15 : 40;
                int lo = c - radius, hi = c + radius;
                if (lo < 2 || hi >= fn - 1) continue;
                float bd = 0; int bi = -1; float peak = -99;
                for (int i = lo; i <= hi; i++) {
                    float d = f[i + 1] - f[i - 2];
                    if (d > bd) { bd = d; bi = i; }
                    if (f[i] > peak) peak = f[i];
                }
                /* a real hit: > -40 dB and a jump of > ~6 dB */
                if (bi >= 0 && peak > -9.2f && bd > 1.4f) offs[nb++] = (float)(bi / FINE_RATE - t);
            }
            if (nb > 16) {
                qsort(offs, nb, sizeof(float), cmp_f);
                t0 += offs[nb / 2];
            }
            free(offs);
        }
        free(f);
    }
    t0 = fmod(t0, period); if (t0 < 0) t0 += period;

    if (getenv("OD2_DEBUG_DRIFT") && a->fine.n > 100) {
        /* median attack offset per third of the track, with the final grid */
        int fn = a->fine.n;
        for (int third = 0; third < 3; third++) {
            double from = r->duration * third / 3, to = r->duration * (third + 1) / 3;
            float offs[4096]; int nb = 0;
            for (double t = t0; t < r->duration && nb < 4096; t += period) {
                if (t < from || t >= to) continue;
                int c = (int)(t * FINE_RATE), lo = c - 40, hi = c + 40;
                if (lo < 2 || hi >= fn - 1) continue;
                float bd = 0; int bi = -1; float peak = -99;
                for (int i = lo; i <= hi; i++) {
                    float d = logf(a->fine.v[i + 1] + 1e-6f) - logf(a->fine.v[i - 2] + 1e-6f);
                    if (d > bd) { bd = d; bi = i; }
                    float lv = logf(a->fine.v[i] + 1e-6f); if (lv > peak) peak = lv;
                }
                if (bi >= 0 && peak > -9.2f && bd > 1.4f) offs[nb++] = (float)(bi / FINE_RATE - t);
            }
            qsort(offs, nb, sizeof(float), cmp_f);
            fprintf(stderr, "  third %d: %3d beats, median attack offset %+6.1f ms (IQR %+.1f..%+.1f)\n", third, nb,
                    nb ? offs[nb / 2] * 1000 : 0, nb ? offs[nb / 4] * 1000 : 0, nb ? offs[3 * nb / 4] * 1000 : 0);
        }
    }

    /* Bar origin: the first grid beat at the first sound. t0 was folded into 0..period, so a track
     * that starts right on its first kick -- whose beat sits a few ms BEFORE the first sample, or
     * before the -48 dB threshold, once the grid is on the attacks -- had that beat wrapped to the
     * END of the beat, and the grid began on beat 2 (1.0 skipped "beat 1" on most club edits).
     * Now a beat up to a fifth of a beat (at most 70 ms) before the first sound is beat 1. */
    double tol = 0.2 * period; if (tol > 0.07) tol = 0.07; if (tol < 0.03) tol = 0.03;
    double fbt = t0 - period;
    while (fbt < r->audio_start - tol) fbt += period;
    r->first_beat = fbt;                                   /* may be a few ms before 0: still beat 1 */
    r->bar_phase = downbeat_phase(ol, n, fbt * ENV_RATE, period * ENV_RATE);
    free(ol);
    double cue = (fbt - r->audio_start < 4 * period) ? fbt : r->audio_start;
    r->default_cue = cue < 0 ? 0 : cue;
    return 0;
}

void analyzer_free(Analyzer *a) {
    if (!a) return;
    free(a->wave); free(a->env_low.v); free(a->env_hi.v); free(a->env_mid.v); free(a->fine.v); free(a->ld.v);
    keydet_free(a->kd);
    free(a);
}
