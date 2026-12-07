/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Musical key detection, streaming (fed from the track analyser).
 *
 *   mono -> 6th-order low-pass at 2 kHz -> decimate to ~5.5 kHz
 *   -> 4096-point FFT (0.74 s, 1.35 Hz bins), hop 2048, Hann window
 *   -> spectral peaks 55 Hz .. 2.1 kHz, frequency refined by parabolic
 *      interpolation, weighted by sqrt(magnitude) and kept only when they
 *      stand out of the local spectrum (so drums and noise mostly drop out)
 *   -> a 120-bin pitch-class histogram (10 cents) for the whole track
 *   -> tuning: the 10-cent offset where the histogram peaks (circular mean),
 *      so a track that is 30 cents sharp still lands on the right notes
 *   -> 12-bin chroma
 *   -> each of the 24 keys scored: correlation of the chroma with a key
 *      profile (see below).
 *
 * Cost: ~2.7 FFTs per second of audio; a few ms of CPU per minute of music
 * on the handheld. Memory: ~40 kB per analyser. */
#include "od2.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>

#define KN     4096                       /* FFT size */
#define KHOP   2048
#define KBINS  120                        /* 10-cent pitch-class bins */

typedef struct { float b0, b1, b2, a1, a2, z1, z2; } KBq;

struct KeyDet {
    int     dec;                          /* decimation factor */
    double  fs;                           /* decimated rate */
    KBq     lp[3];
    int     dcnt;
    float   buf[KN];                      /* ring of decimated samples */
    int     bpos, fill, since;
    float   win[KN];
    float   re[KN / 2], im[KN / 2];       /* complex FFT of N/2 points */
    float   cs[KN / 2], sn[KN / 2];       /* twiddles for the N/2 FFT + real split */
    int     rev[KN / 2];
    float   mag[KN / 2 + 1];
    double  hist[KBINS];
    int     frames;
};

static void kbq_lp(KBq *q, double f, double rate, double Q) {
    double w = 2 * M_PI * f / rate, c = cos(w), al = sin(w) / (2 * Q), a0 = 1 + al;
    q->b0 = (float)((1 - c) / 2 / a0); q->b1 = (float)((1 - c) / a0); q->b2 = q->b0;
    q->a1 = (float)(-2 * c / a0); q->a2 = (float)((1 - al) / a0); q->z1 = q->z2 = 0;
}
static inline float kbq(KBq *q, float x) {
    float y = q->b0 * x + q->z1;
    q->z1 = q->b1 * x - q->a1 * y + q->z2;
    q->z2 = q->b2 * x - q->a2 * y;
    return y;
}

KeyDet *keydet_new(int rate) {
    KeyDet *k = calloc(1, sizeof *k);
    k->dec = rate / 5500; if (k->dec < 1) k->dec = 1;
    k->fs = (double)rate / k->dec;
    /* 6th-order Butterworth-ish low-pass (Q of a 6th-order Butterworth) */
    static const double Q[3] = { 0.5176, 0.7071, 1.9319 };
    for (int i = 0; i < 3; i++) kbq_lp(&k->lp[i], 2000, rate, Q[i]);
    for (int i = 0; i < KN; i++) k->win[i] = (float)(0.5 - 0.5 * cos(2 * M_PI * i / KN));
    int M = KN / 2, bits = 0; while ((1 << bits) < M) bits++;
    for (int i = 0; i < M; i++) {
        int r = 0; for (int b = 0; b < bits; b++) if (i & (1 << b)) r |= 1 << (bits - 1 - b);
        k->rev[i] = r;
        k->cs[i] = (float)cos(2 * M_PI * i / KN); k->sn[i] = (float)sin(2 * M_PI * i / KN);
    }
    return k;
}

void keydet_free(KeyDet *k) { free(k); }

/* real FFT of N points as a complex FFT of N/2 points + split; mag[0..N/2] */
static void kfft(KeyDet *k, const float *x) {
    int M = KN / 2;
    for (int i = 0; i < M; i++) { int r = k->rev[i]; k->re[r] = x[2 * i]; k->im[r] = x[2 * i + 1]; }
    for (int len = 2; len <= M; len <<= 1) {
        int half = len >> 1, step = KN / len;               /* twiddle index step in the N-point table */
        for (int i = 0; i < M; i += len)
            for (int j = 0; j < half; j++) {
                float wr = k->cs[j * step], wi = -k->sn[j * step];
                int a = i + j, b = a + half;
                float tr = k->re[b] * wr - k->im[b] * wi, ti = k->re[b] * wi + k->im[b] * wr;
                k->re[b] = k->re[a] - tr; k->im[b] = k->im[a] - ti;
                k->re[a] += tr; k->im[a] += ti;
            }
    }
    /* split into the N-point real spectrum */
    for (int i = 0; i <= M; i++) {
        int i1 = i % M, i2 = (M - i) % M;
        float er = 0.5f * (k->re[i1] + k->re[i2]), ei = 0.5f * (k->im[i1] - k->im[i2]);
        float or_ = 0.5f * (k->im[i1] + k->im[i2]), oi = -0.5f * (k->re[i1] - k->re[i2]);
        float wr = i < M ? k->cs[i] : -1.f, wi = i < M ? -k->sn[i] : 0.f;
        float xr = er + or_ * wr - oi * wi, xi = ei + or_ * wi + oi * wr;
        k->mag[i] = sqrtf(xr * xr + xi * xi);
    }
}

static float envf_(const char *n, float d) { const char *v = getenv(n); return v && *v ? (float)atof(v) : d; }
static float P_FMIN = 55, P_FMAX = 2100, P_THR = 2.0f, P_HARM = 0;
static int g_kparams;

static void frame(KeyDet *k) {
    if (!g_kparams && getenv("KEY_TUNE")) { g_kparams = 1; P_FMIN = envf_("KEY_FMIN", P_FMIN); P_FMAX = envf_("KEY_FMAX", P_FMAX); P_THR = envf_("KEY_THR", P_THR); P_HARM = envf_("KEY_HARM", P_HARM); }
    float x[KN];
    for (int i = 0; i < KN; i++) x[i] = k->buf[(k->bpos + i) % KN] * k->win[i];
    kfft(k, x);
    double binhz = k->fs / KN;
    int k0 = (int)(P_FMIN / binhz), k1 = (int)(P_FMAX / binhz);
    if (k1 > KN / 2 - 2) k1 = KN / 2 - 2;
    float mx = 0; double tot = 0;
    for (int i = k0; i <= k1; i++) { if (k->mag[i] > mx) mx = k->mag[i]; tot += k->mag[i]; }
    if (mx < 1e-4f) return;                                  /* silence */
    /* local mean over +-24 bins (~ +-32 Hz), running sum */
    float pk_f[256], pk_w[256]; int np = 0;
    double run = 0; int lo = k0 - 24 < 1 ? 1 : k0 - 24, hi = lo;
    for (int i = k0; i <= k1 && np < 256; i++) {
        while (hi <= i + 24 && hi < KN / 2) run += k->mag[hi++];
        while (lo < i - 24) run -= k->mag[lo++];
        float m = k->mag[i];
        if (m <= k->mag[i - 1] || m < k->mag[i + 1] || m < 0.02f * mx) continue;
        float mean = (float)(run / (hi - lo));
        if (m < P_THR * mean) continue;
        /* parabolic interpolation on log magnitude */
        float a = logf(k->mag[i - 1] + 1e-9f), b = logf(m + 1e-9f), c = logf(k->mag[i + 1] + 1e-9f);
        float d = a - 2 * b + c, off = d < 0 ? 0.5f * (a - c) / d : 0;
        pk_f[np] = (float)((i + off) * binhz); pk_w[np] = sqrtf(m - mean); np++;
    }
    if (!np) return;
    if (P_HARM > 0) {                       /* a peak that is a harmonic (2..6x) of a stronger lower peak loses weight */
        for (int i = np - 1; i > 0; i--)
            for (int j = 0; j < i; j++) {
                float r = pk_f[i] / pk_f[j], h = roundf(r);
                if (h >= 2 && h <= 6 && fabsf(r - h) < 0.03f * h && pk_w[j] > 0.5f * pk_w[i]) { pk_w[i] *= 1.f - P_HARM; break; }
            }
    }
    double ws = 0; for (int i = 0; i < np; i++) ws += pk_w[i];
    for (int i = 0; i < np; i++) {
        double p = 69 + 12 * log2(pk_f[i] / 440.0);          /* MIDI pitch */
        double pc = fmod(p, 12); if (pc < 0) pc += 12;
        int bin = (int)(pc * 10 + 0.5) % KBINS;
        double w = pk_w[i] / ws;                             /* every frame counts the same */
        k->hist[bin] += w;
    }
    k->frames++;
}

void keydet_feed(KeyDet *k, float x) {
    float y = kbq(&k->lp[2], kbq(&k->lp[1], kbq(&k->lp[0], x)));
    if (++k->dcnt < k->dec) return;
    k->dcnt = 0;
    k->buf[(k->bpos + k->fill) % KN] = y;
    if (k->fill < KN) { k->fill++; if (k->fill < KN) return; k->since = KHOP; }
    else { k->bpos = (k->bpos + 1) % KN; }
    if (++k->since >= KHOP) { k->since = 0; frame(k); }
}

/* Profiles: tonic first. A plain diatonic profile with the tonic triad
 * lifted (what decides keys in dance music is mostly the tonic chord and
 * the bass), tuned on 52 tracks with known keys. */
static const double PMAJ[12] = { 1.00, 0.00, 0.50, 0.00, 0.75, 0.50, 0.00, 0.85, 0.00, 0.50, 0.00, 0.45 };
static const double PMIN[12] = { 1.00, 0.00, 0.50, 0.75, 0.00, 0.50, 0.00, 0.85, 0.45, 0.00, 0.50, 0.00 };
/* Dance music is mostly minor: a minor key needs slightly less evidence. On
 * 51 club / bass / pop tracks tagged by another key tool this agrees exactly
 * on 63 % (MIREX score 0.69; most of the rest are a fifth or the relative
 * key, which mix fine anyway). Tried and rejected on the same set: Krumhansl
 * and Temperley profiles, a bass-chroma term, harmonic suppression, other
 * frequency ranges and peak thresholds -- none did better. */
#define MINOR_BIAS 0.10

static double corr12(const double *x, const double *p, int rot) {
    double mx = 0, mp = 0;
    for (int i = 0; i < 12; i++) { mx += x[i]; mp += p[i]; }
    mx /= 12; mp /= 12;
    double sxy = 0, sxx = 0, spp = 0;
    for (int i = 0; i < 12; i++) {
        double a = x[(i + rot) % 12] - mx, b = p[i] - mp;
        sxy += a * b; sxx += a * a; spp += b * b;
    }
    return sxx > 0 && spp > 0 ? sxy / sqrt(sxx * spp) : 0;
}

/* fold the 10-cent histogram into 12 notes around the tuning offset */
static void fold(const double *h, int t, double *c) {
    for (int n = 0; n < 12; n++) {
        c[n] = 0;
        for (int d = -5; d <= 5; d++) {
            double w = cos(M_PI * d / 11.0); w *= w;
            c[n] += h[((n * 10 + t + d) % KBINS + KBINS) % KBINS] * w;
        }
    }
}

int keydet_finish(KeyDet *k, float *confidence) {
    if (confidence) *confidence = 0;
    if (k->frames < 20) return -1;
    if (getenv("KEY_DUMP")) {
        fprintf(stderr, "KEYDUMP H");
        for (int b = 0; b < KBINS; b++) fprintf(stderr, " %.5f", k->hist[b]);
        fprintf(stderr, " B 0");
        fprintf(stderr, "\n");
    }
    /* tuning: circular mean of the position within each 100-cent step */
    double sx = 0, sy = 0;
    for (int b = 0; b < KBINS; b++) { double a = 2 * M_PI * (b % 10) / 10.0; sx += k->hist[b] * cos(a); sy += k->hist[b] * sin(a); }
    int t = (int)lround(atan2(sy, sx) / (2 * M_PI) * 10); t = ((t % 10) + 10) % 10; if (t > 5) t -= 10;
    double c[12];
    fold(k->hist, t, c);
    double best = -1e9, second = -1e9; int bk = -1;
    for (int key = 0; key < 24; key++) {
        int root = key % 12, minor = key >= 12;
        double s = corr12(c, minor ? PMIN : PMAJ, root) + (minor ? MINOR_BIAS : 0);
        if (s > best) { second = best; best = s; bk = key; } else if (s > second) second = s;
    }
    if (confidence) *confidence = (float)(best - second);
    return bk;
}

/* ---- names --------------------------------------------------------------- */
static const char *NOTE[12] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
int key_camelot(int key) {                 /* 1..12 */
    static const int MAJ[12] = { 8, 3, 10, 5, 12, 7, 2, 9, 4, 11, 6, 1 }, MIN[12] = { 5, 12, 7, 2, 9, 4, 11, 6, 1, 8, 3, 10 };
    return key < 0 ? 0 : key >= 12 ? MIN[key % 12] : MAJ[key % 12];
}
void key_name(int key, char *b, size_t n) {   /* "8A  A min" */
    if (key < 0 || key > 23) { b[0] = 0; return; }
    snprintf(b, n, "%d%c  %s %s", key_camelot(key), key >= 12 ? 'A' : 'B', NOTE[key % 12], key >= 12 ? "min" : "maj");
}
void key_short(int key, char *b, size_t n) {  /* "8A" */
    if (key < 0 || key > 23) { b[0] = 0; return; }
    snprintf(b, n, "%d%c", key_camelot(key), key >= 12 ? 'A' : 'B');
}
void key_music(int key, char *b, size_t n) {  /* "A minor" */
    if (key < 0 || key > 23) { b[0] = 0; return; }
    snprintf(b, n, "%s %s", NOTE[key % 12], key >= 12 ? "minor" : "major");
}

/* any common notation -> key index (0..11 major root, 12..23 minor), -1 unknown */
int key_parse(const char *k) {
    while (*k == ' ') k++;
    if (!*k) return -1;
    char *end; long n = strtol(k, &end, 10);
    static const int MAJ[13] = { 0, 11, 6, 1, 8, 3, 10, 5, 0, 7, 2, 9, 4 };    /* camelot nB -> root */
    static const int MIN[13] = { 0, 8, 3, 10, 5, 0, 7, 2, 9, 4, 11, 6, 1 };    /* camelot nA -> root */
    if (end != k && n >= 1 && n <= 12) {
        char c = *end | 32;
        if (c == 'a') return 12 + MIN[n];
        if (c == 'b') return MAJ[n];
        int cam = (int)((n + 6) % 12) + 1;                                  /* Open Key 1m = 8A */
        if (c == 'm') return 12 + MIN[cam];
        if (c == 'd') return MAJ[cam];
        return -1;
    }
    static const int ST[7] = { 9, 11, 0, 2, 4, 5, 7 };
    char c = *k | 32; if (c < 'a' || c > 'g') return -1;
    int s = ST[c - 'a']; k++;
    if (*k == '#') { s++; k++; }
    else if (!strncmp(k, "\xE2\x99\xAF", 3)) { s++; k += 3; }
    else if (*k == 'b') { s--; k++; }
    else if (!strncmp(k, "\xE2\x99\xAD", 3)) { s--; k += 3; }
    s = (s + 12) % 12;
    while (*k == ' ') k++;
    int minor = (*k == 'm' && strncasecmp(k, "maj", 3) != 0) || !strncasecmp(k, "min", 3);
    return minor ? 12 + s : s;
}

/* what to show for a track: its tag (Mixed In Key, rekordbox, Traktor...)
 * first when it can be read, else the detected key (Settings: key shown) */
int key_resolve(const char *tag, int detected) {
    int t = tag && tag[0] ? key_parse(tag) : -1;
    if (g_set.key_src == 1) return detected >= 0 ? detected : t;
    return t >= 0 ? t : detected;
}
void key_label(const char *tag, int detected, char *b, size_t n) {   /* "8A \xC2\xB7 A min" */
    int k = key_resolve(tag, detected);
    if (k < 0) { snprintf(b, n, "%s", tag ? tag : ""); return; }
    static const char *NOTE[12] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
    snprintf(b, n, "%d%c \xC2\xB7 %s %s", key_camelot(k), k >= 12 ? 'A' : 'B', NOTE[k % 12], k >= 12 ? "min" : "maj");
}
