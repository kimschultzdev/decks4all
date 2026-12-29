/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* The calculated impulses (src/impulse.c): their shapes, and the two loudness
 * rules checked from outside, with pink noise through the real convolution and
 * with a much finer spectrum than imp_level itself takes. No SDL. */
#include "../src/impulse.h"
#include "../src/convolve.h"
#include "../src/fxparam.h"
#include <assert.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <unistd.h>

#define PI    3.14159265358979323846
#define LIMIT 12.1                        /* dB, highest magnitude */
#define BUILTIN 1.0                       /* dB, pink noise */
#define SPEC  (1 << 20)                   /* bins of the check: 21 and more per resolution step */
#define NOISE (1 << 18)                   /* one period of the pink noise */

static unsigned g_rnd = 7;
static double rnd(void) {                 /* 0 .. 1 */
    g_rnd ^= g_rnd << 13; g_rnd ^= g_rnd >> 17; g_rnd ^= g_rnd << 5;
    return g_rnd / 4294967296.0;
}

static void fft(double *re, double *im, int n) {
    for (int i = 1, j = 0; i < n; i++) {
        int b = n >> 1;
        for (; j & b; b >>= 1) j ^= b;
        j |= b;
        if (i < j) { double t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    double *w = malloc((size_t)n * sizeof *w);
    assert(w);
    for (int i = 0; i < n / 2; i++) { w[2 * i] = cos(-2 * PI * i / n); w[2 * i + 1] = sin(-2 * PI * i / n); }
    for (int h = 1; h < n; h <<= 1)
        for (int s = 0; s < n; s += 2 * h)
            for (int j = 0; j < h; j++) {
                double wr = w[2 * j * (n / 2 / h)], wi = w[2 * j * (n / 2 / h) + 1];
                double tr = re[s + j + h] * wr - im[s + j + h] * wi, ti = re[s + j + h] * wi + im[s + j + h] * wr;
                re[s + j + h] = re[s + j] - tr; im[s + j + h] = im[s + j] - ti;
                re[s + j] += tr; im[s + j] += ti;
            }
    free(w);
}

/* highest magnitude of either channel, dB */
static double highest(const Impulse *m) {
    double *re = malloc(SPEC * sizeof *re), *im = malloc(SPEC * sizeof *im), top = 0;
    assert(re && im && m->frames < SPEC);
    for (int ch = 0; ch < 2; ch++) {
        const float *x = ch ? m->r : m->l;
        for (int i = 0; i < SPEC; i++) { re[i] = i < m->frames ? x[i] : 0; im[i] = 0; }
        fft(re, im, SPEC);
        for (int i = 0; i <= SPEC / 2; i++) if (hypot(re[i], im[i]) > top) top = hypot(re[i], im[i]);
    }
    free(re); free(im);
    return 20 * log10(top);
}

/* pink noise, 20 Hz .. 20 kHz, exactly periodic: equal power in equal octaves */
static float *pink(int rate) {
    double *re = calloc(NOISE, sizeof *re), *im = calloc(NOISE, sizeof *im), e = 0;
    float *x = malloc(NOISE * sizeof *x);
    assert(re && im && x);
    for (int k = 1; k < NOISE / 2; k++) {
        double f = (double)k * rate / NOISE;
        if (f < 20 || f > 20000) continue;
        double p = 2 * PI * rnd(), a = 1 / sqrt(f);
        re[k] = a * cos(p); im[k] = a * sin(p);
        re[NOISE - k] = re[k]; im[NOISE - k] = -im[k];
    }
    fft(re, im, NOISE);
    for (int i = 0; i < NOISE; i++) e += re[i] * re[i];
    for (int i = 0; i < NOISE; i++) x[i] = (float)(re[i] * .1 / sqrt(e / NOISE));
    free(re); free(im);
    return x;
}

/* how much louder pink noise comes out of the convolution, mean of both ears, dB */
static double pink_gain(const Impulse *m, int rate) {
    float *x = pink(rate), out[2 * 512];
    CvKernel *k = cv_kernel(m->l, m->r, m->frames);
    Conv *c = conv_new(m->frames);
    assert(k && c);
    int warm = (m->frames + CV_PART + 511) / 512 * 512;      /* until the tail is full */
    double in = 0, o = 0;
    for (int t = 0; t < warm + NOISE; t += 512) {
        float block[512];
        for (int i = 0; i < 512; i++) block[i] = x[(t + i) % NOISE];
        conv_run(c, k, NULL, block, out, 512);
        if (t < warm) continue;
        for (int i = 0; i < 512; i++) {
            in += (double)block[i] * block[i];
            o += ((double)out[2 * i] * out[2 * i] + (double)out[2 * i + 1] * out[2 * i + 1]) / 2;
        }
    }
    conv_free(c); cv_kernel_free(k); free(x);
    return 10 * log10(o / in);
}

/* both loudness rules */
static void loudness(const char *name, const Impulse *m, int rate) {
    double top = highest(m), lv = pink_gain(m, rate);
    printf("  %-12s %6d frames  pink %+6.2f dB  highest %+6.2f dB\n", name, m->frames, lv, top);
    assert(top <= LIMIT);                 /* tone_limit: wins over the other rule */
    /* pink_level. The rule lets the tone limit make a sound quieter; the built-in
     * ones are made so that it hardly has to, so they are held to 1 dB */
    assert(fabs(lv) <= BUILTIN);
}

static double energy(const Impulse *m, int from, int n) {
    double e = 0;
    for (int i = from; i < from + n; i++) if (i >= 0 && i < m->frames) e += (double)m->l[i] * m->l[i] + (double)m->r[i] * m->r[i];
    return e;
}

static void sound(const Impulse *m, int rate) {
    assert(m->l && m->r && m->frames > 0 && m->frames <= IMP_SECS * rate);
    for (int i = 0; i < m->frames; i++) assert(isfinite(m->l[i]) && isfinite(m->r[i]));
    assert(memcmp(m->l, m->r, (size_t)m->frames * sizeof *m->l));
}

static void same(const Impulse *a, const Impulse *b) {
    assert(a->frames == b->frames);
    assert(!memcmp(a->l, b->l, (size_t)a->frames * sizeof *a->l));
    assert(!memcmp(a->r, b->r, (size_t)a->frames * sizeof *a->r));
}

static double ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static void swell_frames(void) {
    assert(imp_swell_frames(120, 1, 44100) == 22050);
    assert(imp_swell_frames(100, 2, 44100) == 26460);
    assert(imp_swell_frames(0, 1, 44100) == 22050);
    assert(imp_swell_frames(-1, 1, 44100) == 22050);
    assert(imp_swell_frames(50, 1, 44100) == 26460);
    assert(abs(imp_swell_frames(174, .5f, 44100) - 7603) <= 1);
    assert(imp_swell_frames(60, 1, 48000) == 48000);      /* 1 s is allowed */
    /* 2 beats at 120 BPM are exactly 1 s: a tempo a hair under it (a synced
     * deck, an analysed 119.99) must not halve them; 1.005 s still count as 1 s */
    static const double BPM[] = { 120, 119.99999999999999, 119.99, 119.5 };
    static const int RATES[] = { 44100, 48000 };
    for (int r = 0; r < 2; r++) {
        int rate = RATES[r];
        for (int i = 0; i < 4; i++) {
            int n = imp_swell_frames(BPM[i], 2, rate);
            assert(n == (int)(120 / BPM[i] * rate + .5));
            Impulse m;
            int ok = imp_swell(&m, rate, n);                  /* and the convolver takes it, */
            assert(ok && m.frames <= rate && m.frames == n - CV_PART + 3 * rate / 1000);   /* uncut */
            imp_free(&m);
        }
        assert(imp_swell_frames(119, 2, rate) == (int)(60. / 119 * rate + .5));
    }
}

static void swell(int rate, double bpm, float beats) {
    int frames = imp_swell_frames(bpm, beats, rate), end = frames - CV_PART, w = rate / 50, at = 0;
    int stop = end + 3 * rate / 1000;                     /* closed 3 ms after the beat */
    Impulse m, again;
    double t0 = ms();
    int ok = imp_swell(&m, rate, frames);
    double t1 = ms();
    int ok2 = imp_swell(&again, rate, frames);
    assert(ok && ok2);
    sound(&m, rate); same(&m, &again);
    printf("  (made in %.1f ms)\n", t1 - t0);
    loudness("swell", &m, rate);

    double best = 0;                                      /* the highest window, any position */
    for (int i = 0; i + w <= m.frames; i++) {
        double e = energy(&m, i, w);
        if (e > best) { best = e; at = i + w; }
    }
    assert(abs(at - end) <= rate / 200);
    assert(m.frames == stop && m.l[stop - 1] == 0 && m.r[stop - 1] == 0);
    assert(fabsf(m.l[end]) + fabsf(m.r[end]) > 0);        /* still sounding at the beat */
    /* rising, window by window (counted back from the end), smoothed over 3 */
    int n = end / w;
    double prev = -999;
    for (int j = n - 3; j >= 0; j--) {                    /* j windows before the end */
        double e = energy(&m, end - (j + 3) * w, 3 * w), db = 10 * log10(e + 1e-30);
        assert(db >= prev - 1);
        prev = db;
    }
    assert(10 * log10(energy(&m, end - w, w) / (energy(&m, end - n * w, w) + 1e-30)) > 20);
    imp_free(&m); imp_free(&again);
    assert(!m.l && !m.frames);
}

static double corr(const float *a, int na, const float *b, int nb) {
    double ab = 0, aa = 0, bb = 0;
    for (int i = 0; i < na || i < nb; i++) {
        double x = i < na ? a[i] : 0, y = i < nb ? b[i] : 0;
        ab += x * y; aa += x * x; bb += y * y;
    }
    return ab / sqrt(aa * bb);
}

/* the files that come with the app (run from the project's folder) */
static void shipped(int rate) {
    static const char *const NAME[5] = { "Spring", "Metal Plate", "Pipe", "Tin Can", "Large Church" };
    static const float SECS[5] = { 1, 1, .6f, .2f, 4 };
    Impulse m[5];
    for (int o = 0; o < 5; o++) {
        char p[80];
        snprintf(p, sizeof p, "assets/impulses/%s.wav", NAME[o]);
        int ok = imp_wav(&m[o], rate, p);
        assert(ok == 1 && fabsf((float)m[o].frames / rate - SECS[o]) < .002f);
        sound(&m[o], rate);
        loudness(NAME[o], &m[o], rate);
        assert(fabs(corr(m[o].l, m[o].frames, m[o].r, m[o].frames)) < .9);
        assert(fabsf(m[o].l[m[o].frames - 1]) < 1e-4f && fabsf(m[o].r[m[o].frames - 1]) < 1e-4f);
    }
    for (int a = 0; a < 5; a++)
        for (int b = a + 1; b < 5; b++) {
            assert(fabs(corr(m[a].l, m[a].frames, m[b].l, m[b].frames)) < .5);
            assert(fabs(corr(m[a].r, m[a].frames, m[b].r, m[b].frames)) < .5);
        }
    for (int o = 0; o < 5; o++) imp_free(&m[o]);
    static const char *const MORE[11] = { "Burst 0.15 s", "Burst 0.25 s", "Burst 0.4 s", "Wash-Out 4 s",
                                         "Wash-Out 4 s Dark", "Wash-Out 4 s Bright", "Wash-Out Long",
                                          "Air Raid Shelter", "HMS Ocelot", "House Cellar", "Ropery" };
    for (int o = 0; o < 11; o++) {
        char p[80];
        snprintf(p, sizeof p, "assets/impulses/%s.wav", MORE[o]);
        int ok = imp_wav(&m[0], rate, p);
        assert(ok == 1);
        sound(&m[0], rate);
        printf("  %s: %.2f s, highest %+.2f dB\n", MORE[o], (double)m[0].frames / rate, highest(&m[0]));
        assert(highest(&m[0]) <= LIMIT);
        imp_free(&m[0]);
    }
}

/* samples no sound has (a damaged float file): whatever comes in, what leaves
 * imp_level is finite and within the limit */
static void damaged(int rate) {
    static float l[4800], r[4800];
    static const float BAD[] = { NAN, INFINITY, -INFINITY, 1e30f, FLT_MAX };
    for (int j = 0; j < 7; j++) {
        for (int i = 0; i < 4800; i++) l[i] = r[i] = j == 5 ? 1e30f : j == 6 ? (i & 1 ? -FLT_MAX : FLT_MAX) : 100;
        if (j < 5) (j & 1 ? r : l)[1234] = BAD[j];
        Impulse m = { l, r, 4800 };
        imp_level(&m, rate);
        for (int i = 0; i < 4800; i++) assert(isfinite(l[i]) && isfinite(r[i]));
        double top = highest(&m);
        printf("  damaged %d: highest %+.2f dB\n", j, top);
        assert(top <= LIMIT);
    }
}

/* a resonance as sharp as they come (a user's file): the tone limit wins */
static void tone_limit(int rate) {
    static float l[48000], r[48000];
    for (int i = 0; i < rate; i++) {
        l[i] = (float)(exp(-3.0 * i / rate) * sin(2 * PI * 60 * i / rate));
        r[i] = .5f * l[i];
    }
    Impulse m = { l, r, rate };
    imp_level(&m, rate);
    double top = highest(&m);
    printf("  60 Hz sine: highest %+.2f dB\n", top);
    assert(top <= LIMIT && top > 11.8);
    assert(fabsf(r[1000] - .5f * l[1000]) < 1e-6f);       /* one gain for both ears */

    /* and between two bins of any FFT size that is a power of two */
    for (int i = 0; i < rate; i++) l[i] = r[i] = (float)sin(2 * PI * 1000.0917 * i / rate);
    imp_level(&m, rate);
    top = highest(&m);
    printf("  held 1000.09 Hz: highest %+.2f dB\n", top);
    assert(top <= LIMIT && top > 11.8);

    memset(l, 0, sizeof l); memset(r, 0, sizeof r);       /* silence stays silence */
    imp_level(&m, rate);
    for (int i = 0; i < rate; i++) assert(l[i] == 0 && r[i] == 0);
}

/* ---- the user's own files ------------------------------------------------- */
static char g_dir[64];

static const char *in_dir(const char *name) {
    static char p[400];
    snprintf(p, sizeof p, "%s/%s", g_dir, name);
    return p;
}

static void le(FILE *f, unsigned v, int bytes) {
    for (int i = 0; i < bytes; i++) fputc((int)(v >> 8 * i & 255), f);
}

/* `x`: frames * ch samples in -1 .. 1; fmt 1 PCM, 3 float */
static void wav(const char *name, int rate, int ch, int bits, int fmt, const float *x, int frames) {
    FILE *f = fopen(in_dir(name), "wb");
    assert(f);
    unsigned data = (unsigned)frames * ch * (bits / 8);
    fputs("RIFF", f); le(f, 36 + data, 4); fputs("WAVEfmt ", f); le(f, 16, 4);
    le(f, fmt, 2); le(f, ch, 2); le(f, rate, 4); le(f, rate * ch * (bits / 8), 4);
    le(f, ch * (bits / 8), 2); le(f, bits, 2); fputs("data", f); le(f, data, 4);
    for (size_t i = 0; i < (size_t)frames * ch; i++) {
        if (fmt == 3) { union { float v; unsigned u; } c = { x[i] }; le(f, c.u, 4); }
        else le(f, (unsigned)(int)lrint(x[i] * (pow(2, bits - 1) - 1)), bits / 8);
    }
    fclose(f);
}

/* decaying noise, different in each channel */
static float *noisy(int ch, int frames, int rate, double decay) {
    float *x = malloc((size_t)frames * ch * sizeof *x);
    assert(x);
    for (int i = 0; i < frames; i++)
        for (int c = 0; c < ch; c++) x[(size_t)i * ch + c] = (float)((rnd() - .5) * exp(-decay * i / rate));
    x[0] = .9f;                           /* starts at once */
    return x;
}

static Impulse load(const char *name, int rate) {
    Impulse m = { 0 };
    double t0 = ms();
    int r = imp_wav(&m, rate, in_dir(name));
    double t1 = ms();
    if (r != 1) printf("  %s: imp_wav %d\n", name, r);
    assert(r == 1);
    printf("  (%s: read in %.1f ms)\n", name, t1 - t0);
    for (int i = 0; i < m.frames; i++) assert(isfinite(m.l[i]) && isfinite(m.r[i]));
    assert(m.frames > 0 && m.frames <= IMP_SECS * rate && m.r == m.l + m.frames);
    return m;
}

static void refused(const char *name, int want, int rate) {
    Impulse m;
    int r = imp_wav(&m, rate, in_dir(name));
    if (r != want) printf("  %s: imp_wav %d, want %d\n", name, r, want);
    assert(r == want);
}

static void truncate_to(const char *name, long bytes) {
    int r = truncate(in_dir(name), bytes);
    assert(!r);
}

/* frequency from the upward zero crossings */
static double pitch(const float *x, int n, int rate) {
    double first = -1, last = 0;
    int count = 0;
    for (int i = 1; i < n; i++)
        if (x[i - 1] < 0 && x[i] >= 0) {
            double at = i - 1 + x[i - 1] / (double)(x[i - 1] - x[i]);
            if (first < 0) first = at; else count++;
            last = at;
        }
    assert(count > 10);
    return count * rate / (last - first);
}

/* how strong the tone at hz is in the middle of the left channel (Hann window) */
static double tone(const Impulse *m, double hz, int rate) {
    int from = m->frames / 10, n = m->frames - 2 * from;
    double re = 0, im = 0;
    for (int i = 0; i < n; i++) {
        double w = .5 - .5 * cos(2 * PI * i / n), p = 2 * PI * hz * i / rate;
        re += w * m->l[from + i] * cos(p); im += w * m->l[from + i] * sin(p);
    }
    return hypot(re, im);
}

static void files(int rate) {
    static const char *const MADE[] = { "t8.wav", "t96.wav", "s16.wav", "s24.wav", "s32.wav", "f32.wav", "six.wav",
        "two.wav", "long.wav", "late.wav", "lead.wav", "floor.wav", "silent.wav", "empty.wav", "head.wav",
        "cut.wav", "after9.wav", "after11.wav", "huge.wav", "\xC3\x9C" "ber t\xC3\xB6nt.wav", "res.wav",
        "bad.wav", "junk.wav" };
    int n;
    float *x;
    Impulse a, b;

    /* a tone keeps its pitch, from below and from above the rate */
    static const int SRC[] = { 8000, 96000 };
    for (int k = 0; k < 2; k++) {
        const char *name = k ? "t96.wav" : "t8.wav";
        n = SRC[k] / 2;
        x = malloc((size_t)n * sizeof *x); assert(x);
        for (int i = 0; i < n; i++) x[i] = (float)(.5 * sin(2 * PI * 440 * i / SRC[k] + 1));
        wav(name, SRC[k], 1, 16, 1, x, n);
        free(x);
        a = load(name, rate);
        assert(abs(a.frames - rate / 2) <= 1);
        double hz = pitch(a.l + rate / 20, a.frames - rate / 10, rate);
        printf("  %s: %.2f Hz\n", name, hz);
        assert(fabs(hz / 440 - 1) < .01);
        assert(!memcmp(a.l, a.r, (size_t)a.frames * sizeof *a.l));      /* mono: both ears */
        imp_free(&a);
    }

    /* 16, 24, 32 bit and float give the same sound */
    n = 44100 / 2;
    x = noisy(2, n, 44100, 8);
    wav("s16.wav", 44100, 2, 16, 1, x, n);
    wav("s24.wav", 44100, 2, 24, 1, x, n);
    wav("s32.wav", 44100, 2, 32, 1, x, n);
    wav("f32.wav", 44100, 2, 32, 3, x, n);
    a = load("s16.wav", rate);
    assert(abs(a.frames - (int)((double)n * rate / 44100 + .5)) <= 1);
    assert(fabs(corr(a.l, a.frames, a.r, a.frames)) < .9);
    static const char *const SAME[] = { "s24.wav", "s32.wav", "f32.wav" };
    for (int k = 0; k < 3; k++) {
        b = load(SAME[k], rate);
        assert(b.frames == a.frames && corr(a.l, a.frames, b.l, b.frames) > .999 && corr(a.r, a.frames, b.r, b.frames) > .999);
        assert(fabs(energy(&a, 0, a.frames) / energy(&b, 0, b.frames) - 1) < .01);
        imp_free(&b);
    }
    loudness("own noise", &a, rate);
    imp_free(&a);
    free(x);

    /* six channels: the first two */
    x = noisy(6, n, 44100, 8);
    float *two = malloc((size_t)n * 2 * sizeof *two); assert(two);
    for (int i = 0; i < n; i++) {
        two[2 * i] = x[6 * i]; two[2 * i + 1] = x[6 * i + 1];
        for (int c = 2; c < 6; c++) x[6 * i + c] = .99f;
    }
    wav("six.wav", 44100, 6, 16, 1, x, n);
    wav("two.wav", 44100, 2, 16, 1, two, n);
    a = load("six.wav", rate); b = load("two.wav", rate);
    same(&a, &b);
    imp_free(&a); imp_free(&b);
    free(x); free(two);

    /* 5 s: cut to 4 s, the last half second fading */
    x = noisy(2, 5 * rate, rate, 0);
    wav("long.wav", rate, 2, 16, 1, x, 5 * rate);
    free(x);
    a = load("long.wav", rate);
    int f = rate / 2, w = rate / 200, end = IMP_SECS * rate;
    assert(a.frames == end && a.l[end - 1] == 0 && a.r[end - 1] == 0);
    double mid = energy(&a, rate / 2, w), before = energy(&a, end - f - w, w), half = energy(&a, end - f / 2 - w / 2, w);
    assert(before > .5 * mid && half > .1 * mid && half < .5 * mid && energy(&a, end - w, w) < .02 * mid);
    imp_free(&a);

    /* 300 ms of silence first, or of noise 70 dB down: removed */
    n = rate / 2;
    int lead = rate * 3 / 10;
    float *y = noisy(1, n, rate, 8);
    wav("late.wav", rate, 1, 24, 1, y, n);
    float *z = calloc((size_t)lead + n, sizeof *z); assert(z);
    memcpy(z + lead, y, (size_t)n * sizeof *z);
    wav("lead.wav", rate, 1, 24, 1, z, lead + n);
    for (int i = 0; i < lead; i++) z[i] = (float)((rnd() - .5) * 2 * .9 * pow(10, -70 / 20.));
    wav("floor.wav", rate, 1, 24, 1, z, lead + n);
    a = load("late.wav", rate);
    b = load("lead.wav", rate); same(&a, &b); imp_free(&b);
    b = load("floor.wav", rate); same(&a, &b); imp_free(&b);
    /* ... also a long one: the hit is found behind 1.5 s and 6 s of that noise */
    static const double LEAD[] = { 1.5, 6 };
    for (int k = 0; k < 2; k++) {
        int quiet = (int)(LEAD[k] * rate);
        float *h = malloc(((size_t)quiet + n) * sizeof *h); assert(h);
        for (int i = 0; i < quiet; i++) h[i] = (float)((rnd() - .5) * 2 * .9 * pow(10, -70 / 20.));
        memcpy(h + quiet, y, (size_t)n * sizeof *h);
        wav("floor.wav", rate, 1, 24, 1, h, quiet + n);
        b = load("floor.wav", rate); same(&a, &b); imp_free(&b);
        free(h);
    }
    /* ... and a name with umlauts */
    wav("\xC3\x9C" "ber t\xC3\xB6nt.wav", rate, 1, 24, 1, y, n);
    b = load("\xC3\x9C" "ber t\xC3\xB6nt.wav", rate); same(&a, &b); imp_free(&b);
    imp_free(&a);

    /* nothing to play */
    refused("missing.wav", 0, rate);
    memset(z, 0, (size_t)(lead + n) * sizeof *z);
    wav("silent.wav", rate, 1, 16, 1, z, n);
    refused("silent.wav", -1, rate);
    fclose(fopen(in_dir("empty.wav"), "wb"));
    refused("empty.wav", -1, rate);
    wav("head.wav", rate, 1, 16, 1, y, n);
    truncate_to("head.wav", 30);
    refused("head.wav", -1, rate);
    wav("junk.wav", rate, 1, 16, 1, y, 0);                                /* no samples at all */
    refused("junk.wav", -1, rate);
    { int r = mkdir(in_dir("folder.wav"), 0755); assert(!r); }
    refused("folder.wav", -1, rate);
    rmdir(in_dir("folder.wav"));
    /* cut off in the data: what is there is used */
    wav("cut.wav", rate, 1, 16, 1, y, n);
    truncate_to("cut.wav", 44 + 2 * (n / 4));
    a = load("cut.wav", rate);
    assert(a.frames == n / 4);
    imp_free(&a);
    free(y); free(z);

    /* the start is looked for in the first 10 s */
    y = calloc((size_t)rate * 12, sizeof *y); assert(y);
    for (int i = 0; i < rate / 10; i++) y[rate * 9 + i] = (float)(rnd() - .5);
    wav("after9.wav", rate, 1, 16, 1, y, rate * 10);
    a = load("after9.wav", rate);
    assert(a.frames >= rate / 10 - 10 && a.frames <= IMP_SECS * rate && energy(&a, 0, rate / 10) > 0);
    imp_free(&a);
    memset(y + rate * 9, 0, (size_t)rate * sizeof *y);
    for (int i = 0; i < rate / 10; i++) y[rate * 10 + rate / 2 + i] = (float)(rnd() - .5);
    wav("after11.wav", rate, 1, 16, 1, y, rate * 12);
    refused("after11.wav", -1, rate);
    free(y);

    /* converting down, what the lower rate cannot hold is gone, not folded back:
     * a tone just above its half rate and one far above, beside tones below */
    for (int k = 0; k < 2; k++) {
        double above = k ? 30000 : 1.12 * rate / 2;
        n = 96000 / 2;
        x = malloc((size_t)n * sizeof *x); assert(x);
        for (int i = 0; i < n; i++)
            x[i] = (float)(.3 * (sin(2 * PI * 1000 * i / 96000.) + sin(2 * PI * 15000 * i / 96000.) + sin(2 * PI * above * i / 96000.)));
        wav("t96.wav", 96000, 1, 24, 1, x, n);
        free(x);
        a = load("t96.wav", rate);
        double low = tone(&a, 1000, rate), high = tone(&a, 15000, rate), folded = tone(&a, rate - above, rate);
        printf("  %.0f Hz from 96 kHz: %.1f dB below 1 kHz, 15 kHz %+.2f dB\n", above, 20 * log10(low / folded), 20 * log10(high / low));
        assert(20 * log10(low / folded) >= 40);
        assert(fabs(20 * log10(high / low)) < 1);
        imp_free(&a);
    }

    /* a huge file: only its start is read (the rest is a hole) */
    x = noisy(2, rate, rate, 3);
    wav("huge.wav", rate, 2, 16, 1, x, rate);
    free(x);
    { FILE *h = fopen(in_dir("huge.wav"), "r+b"); assert(h);
      fseek(h, 40, SEEK_SET); le(h, 800u << 20, 4); fclose(h); }
    truncate_to("huge.wav", 44 + (800L << 20));
    double t0 = ms();
    a = load("huge.wav", rate);
    assert(ms() - t0 < 500 && a.frames == IMP_SECS * rate);
    imp_free(&a);

    /* a sharp resonance in a file: the tone limit wins */
    x = malloc((size_t)rate * sizeof *x); assert(x);
    for (int i = 0; i < rate; i++) x[i] = (float)(.8 * exp(-2.0 * i / rate) * sin(2 * PI * 55 * i / rate + 1));
    wav("res.wav", rate, 1, 32, 3, x, rate);
    a = load("res.wav", rate);
    double top = highest(&a);
    printf("  res.wav: highest %+.2f dB\n", top);
    assert(top <= LIMIT && top > 11);
    imp_free(&a);
    /* damaged float samples */
    x[100] = NAN; x[200] = INFINITY; x[300] = -INFINITY;
    wav("bad.wav", rate, 1, 32, 3, x, rate);
    a = load("bad.wav", rate);
    assert(highest(&a) <= LIMIT && energy(&a, 0, a.frames) > 0);
    imp_free(&a);
    free(x);

    /* through a slot's port: the file under its key, or nothing but its state */
    static const struct { const char *name; int state; } WANT[] = {
        { "s16.wav", 0 }, { "missing.wav", 1 }, { "silent.wav", 2 }, { NULL, 1 } };
    ImpPort port = { 0 };
    for (int k = 0; k < 4; k++) {
        ImpKey key = { FX_OBJECT, 7 + k, 0 };
        uint64_t want = imp_pack(key, 0);
        const char *file = WANT[k].name ? in_dir(WANT[k].name) : NULL;
        int state = -1, made = imp_make(&port, want, rate, file, &state);
        assert(made == !WANT[k].state && state == WANT[k].state);
        ImpItem *it = atomic_exchange(&port.ready, NULL);
        assert(!it == !made && (!it || (it->key.type == FX_OBJECT && it->key.arg == 7 + k)));
        imp_item_free(it);
        state = -1;
        assert(!imp_make(&port, want, rate, file, &state) && state == -1);      /* not tried again */
    }
    assert(!imp_live());

    for (int i = 0; i < (int)(sizeof MADE / sizeof *MADE); i++) unlink(in_dir(MADE[i]));
}

int main(void) {
    static const int RATE[] = { 44100, 48000 };
    setvbuf(stdout, NULL, _IOLBF, 0);      /* keep the figures when a check fails */
    swell_frames();
    strcpy(g_dir, "/tmp/impulse-test-XXXXXX");
    if (getenv("TMPDIR") && strlen(getenv("TMPDIR")) < 30) snprintf(g_dir, sizeof g_dir, "%s/impulse-XXXXXX", getenv("TMPDIR"));
    char *made = mkdtemp(g_dir);
    assert(made);
    for (int i = 0; i < 2; i++) {
        int rate = RATE[i];
        printf("%d Hz\n", rate);
        swell(rate, 120, 1);
        swell(rate, 174, .5f);
        swell(rate, 60, 1);
        swell(rate, 119.5, 2);                            /* the longest there is */
        shipped(rate);
        tone_limit(rate);
        damaged(rate);
        files(rate);
    }
    rmdir(g_dir);
    puts("impulse_test: ok");
    return 0;
}
