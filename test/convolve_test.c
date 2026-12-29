/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Partitioned convolution (src/convolve.c) against a direct O(n^2) sum:
 * same result delayed by CV_PART, whatever the block sizes; exact silence
 * after a reset; a change of impulse without a click. The later frames of an
 * impulse are worked on in larger parts, spread over several blocks, so
 * everything is also tried at every stage of such a part. No SDL. */
#include "../src/convolve.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define INLEN 8192                        /* samples of real input, then silence */
#define FIRST (2 * CV_TAIL)               /* the frames with parts of CV_PART */
#define STAGES (CV_TAIL / CV_PART)        /* blocks per large part */
/* also in a build with NDEBUG, where assert() would not run what it is given */
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static unsigned g_rnd = 1;
static float rnd(void) {                  /* -1 .. 1 */
    g_rnd ^= g_rnd << 13; g_rnd ^= g_rnd >> 17; g_rnd ^= g_rnd << 5;
    return (float)g_rnd / 2147483648.f - 1.f;
}
static float *zeros(int n) { float *p = calloc((size_t)n, sizeof *p); assert(p); return p; }

typedef struct { float *l, *r; int n; CvKernel *k; } Imp;
static Imp imp_new(int n) {               /* noise that dies away, like a room */
    Imp h = { zeros(n), zeros(n), n, NULL };
    for (int i = 0; i < n; i++) {
        float e = expf(-4.f * i / n) / sqrtf(n * .1f + 1.f);
        h.l[i] = e * rnd(); h.r[i] = e * rnd();
    }
    h.k = cv_kernel(h.l, h.r, n);
    assert(h.k && cv_kernel_frames(h.k) == n);
    return h;
}
static void imp_free(Imp *h) { free(h->l); free(h->r); cv_kernel_free(h->k); }

/* what conv_run has to give: the direct sum, CV_PART samples late */
static float *direct(const float *in, int len, const Imp *h) {
    float *o = zeros(2 * len);
    for (int t = CV_PART; t < len; t++) {
        int s = t - CV_PART;
        double l = 0, r = 0;
        for (int i = 0; i < h->n && i <= s; i++) {
            l += (double)in[s - i] * h->l[i];
            r += (double)in[s - i] * h->r[i];
        }
        o[2 * t] = (float)l; o[2 * t + 1] = (float)r;
    }
    return o;
}

/* feed `len` samples in blocks of n (0: a random 1 .. 700 each time) */
static void run(Conv *c, const CvKernel *k, const float *in, float *out, int len, int n) {
    for (int t = 0; t < len;) {
        int m = n ? n : 1 + (int)((rnd() + 1.f) * 349.5f);
        if (m > 700 && !n) m = 700;
        if (m > len - t) m = len - t;
        int arrived = conv_run(c, k, NULL, in + t, out + 2 * t, m);
        CHECK(!arrived);
        t += m;
    }
}

static void against_direct(int frames) {
    Imp h = imp_new(frames);
    int len = INLEN + frames + 2 * CV_PART;
    float *in = zeros(len);
    for (int i = 0; i < INLEN; i++) in[i] = rnd();
    float *ref = direct(in, len, &h);
    float peak = 0;
    for (int i = 0; i < 2 * len; i++) if (fabsf(ref[i]) > peak) peak = fabsf(ref[i]);
    assert(peak > 0.01f);

    static const int N[] = { 64, 512, 2048, 0 };
    float *first = zeros(2 * len), *out = zeros(2 * len);
    Conv *c = conv_new(frames);
    assert(c);
    for (int j = 0; j < 4; j++) {
        conv_reset(c);                    /* a used convolver starts like a new one */
        float *o = j ? out : first;
        run(c, h.k, in, o, len, N[j]);
        float worst = 0;
        for (int i = 0; i < 2 * len; i++) if (fabsf(o[i] - ref[i]) > worst) worst = fabsf(o[i] - ref[i]);
        if (j == 0) printf("impulse %5d: largest error %.2g of the peak\n", frames, worst / peak);
        assert(worst < 1e-4f * peak);
        if (j) assert(!memcmp(o, first, (size_t)len * 2 * sizeof *o));
    }
    conv_free(c);
    free(in); free(ref); free(first); free(out); imp_free(&h);
}

/* after a reset nothing of the old input is left; decayed input ends in zeros */
static void silence_and_denormals(void) {
    Imp h = imp_new(6000);
    int len = 20000;
    float *in = zeros(len), *out = zeros(2 * len);
    Conv *c = conv_new(6000);
    for (int i = 0; i < len; i++) in[i] = rnd();
    run(c, h.k, in, out, len - 100, 512); /* stops in the middle of a part */
    conv_reset(c);
    memset(in, 0, (size_t)len * sizeof *in);
    run(c, h.k, in, out, len, 300);
    for (int i = 0; i < 2 * len; i++) assert(out[i] == 0.f);

    for (int i = 0; i < len; i++) in[i] = 1e-30f * rnd();         /* decayed, not zero */
    in[0] = 1e-41f;                                               /* a denormal */
    run(c, h.k, in, out, len, 512);
    for (int i = 0; i < 2 * len; i++) assert(out[i] == 0.f);

    float g = 1;                                                  /* a long fade into the denormals */
    for (int i = 0; i < len; i++, g *= .99f) in[i] = g * rnd();
    run(c, h.k, in, out, len, 512);
    for (int i = 0; i < 2 * len; i++) assert(out[i] == 0.f || fpclassify(out[i]) == FP_NORMAL);
    for (int i = 2 * (len - 2000); i < 2 * len; i++) assert(out[i] == 0.f);

    conv_free(c); free(in); free(out); imp_free(&h);
}

static float max_step(const float *o, int from, int to) {
    float m = 0;
    for (int t = from; t < to; t++)
        for (int ch = 0; ch < 2; ch++) {
            float d = fabsf(o[2 * t + ch] - o[2 * (t - 1) + ch]);
            if (d > m) m = d;
        }
    return m;
}

/* k -> next in a stream, asked for at sample `start`: two parts of cross-fade,
 * one "arrived". The fade begins when the late parts of `next` are ready, at
 * most 3 * CV_TAIL after `next` is first seen, at once if it has none. */
static void change(int fk, int fnext, int block, int keep_passing, int start) {
    Imp a = imp_new(fk), b = imp_new(fnext);
    const int len = start + 3 * CV_TAIL + 12 * CV_PART;
    float *in = zeros(len), *oa = zeros(2 * len), *ob = zeros(2 * len), *o = zeros(2 * len);
    for (int i = 0; i < len; i++) in[i] = .5f * sinf(i * .14f) + .1f * rnd();

    Conv *c = conv_new(48000);            /* longer than both: the unused parts stay out */
    run(c, a.k, in, oa, len, 512);
    conv_reset(c);
    run(c, b.k, in, ob, len, 512);
    conv_reset(c);

    const CvKernel *k = a.k, *next = NULL;
    int arrived = 0, when = 0;
    for (int t = 0; t < len;) {
        int m = block ? block : 1 + (int)((rnd() + 1.f) * 300.f);
        if (t < start && t + m > start) m = start - t;
        if (m > len - t) m = len - t;
        if (t == start) next = b.k;
        if (conv_run(c, k, next, in + t, o + 2 * t, m)) {
            arrived++;
            when = t + m;
            CHECK(next == b.k && t + m >= start + 2 * CV_PART);
            if (!keep_passing) {          /* the old one may go at once */
                k = b.k; next = NULL;
                cv_kernel_free(a.k); a.k = NULL;
            }
        }
        t += m;
    }
    CHECK(arrived == 1);

    /* the change is asked for at `start`; the part being filled then is worked
     * out when it is full and heard CV_PART later: there the fade may begin.
     * Where it did: the first part that no longer sounds like k alone. */
    int asked = start / CV_PART * CV_PART, at = 0;
    float peak = 0;
    for (int i = 0; i < 2 * len; i++) {
        if (fabsf(oa[i]) > peak) peak = fabsf(oa[i]);
        if (fabsf(ob[i]) > peak) peak = fabsf(ob[i]);
    }
    while (at < 2 * len - 1 && fabsf(o[at] - oa[at]) <= 1e-5f * peak) at++;
    int f0 = at / 2 / CV_PART * CV_PART, f1 = f0 + 2 * CV_PART;
    CHECK(f0 >= asked + CV_PART && f0 <= asked + 3 * CV_TAIL && f1 < len);
    if (fnext <= FIRST) CHECK(f0 == asked + CV_PART);
    CHECK(when >= f0 + CV_PART && (block > CV_PART || block == 0 || when < f0 + CV_PART + block));
    for (int t = 0; t < len; t++)
        for (int ch = 0; ch < 2; ch++) {
            int i = 2 * t + ch;
            float w = t < f0 ? 0 : t >= f1 ? 1 : (t - f0 + 1) / (2.f * CV_PART);
            CHECK(fabsf(o[i] - (oa[i] + w * (ob[i] - oa[i]))) < 1e-5f * peak);
        }
    float sa = max_step(oa, f0, f1 + 1), sb = max_step(ob, f0, f1 + 1);
    CHECK(max_step(o, f0, f1 + 1) <= 1.1f * (sa > sb ? sa : sb));

    conv_free(c); free(in); free(oa); free(ob); free(o); imp_free(&a); imp_free(&b);
}

/* `next` taken back before it arrived (fx.c does on a change of type) and freed:
 * no trace of it, and another one can follow */
static void withdrawn(int after) {
    Imp a = imp_new(30000), b = imp_new(44100), d = imp_new(20000);
    const int start = 24 * CV_PART, stop = start + after * CV_PART, again = stop + CV_PART;
    const int len = again + 3 * CV_TAIL + 12 * CV_PART;
    float *in = zeros(len), *oa = zeros(2 * len), *od = zeros(2 * len), *o = zeros(2 * len);
    for (int i = 0; i < len; i++) in[i] = rnd();
    Conv *c = conv_new(44100);
    run(c, a.k, in, oa, len, 512);
    conv_reset(c);
    run(c, d.k, in, od, len, 512);
    conv_reset(c);
    int arrived = 0, gone = 0;
    for (int t = 0; t < len; t += CV_PART) {
        if (t == stop) { gone = arrived; cv_kernel_free(b.k); b.k = NULL; }
        if (gone) break;                  /* it had arrived before: nothing to test */
        const CvKernel *next = t >= again ? d.k : t >= start && t < stop ? b.k : NULL;
        arrived += conv_run(c, a.k, next, in + t, o + 2 * t, CV_PART);
    }
    if (!gone) {
        CHECK(arrived == 1);
        int same = stop;                  /* b may be heard until it is taken back */
        for (int i = 0; i < 2 * start; i++) CHECK(o[i] == oa[i]);
        for (int i = 2 * (same + CV_PART); i < 2 * again; i++) CHECK(o[i] == oa[i]);
        for (int i = 2 * (len - 4 * CV_PART); i < 2 * len; i++) CHECK(o[i] == od[i]);
    }
    conv_free(c); free(in); free(oa); free(od); free(o); imp_free(&a); imp_free(&b); imp_free(&d);
}

/* reset after `used` samples, with `next` waiting or half faded in: from then on
 * the same bits as a new convolver, the moment of the fade included */
static void reset_at(const Imp *a, const Imp *b, const float *in, int len, int used) {
    float *o = zeros(2 * len), *ref = zeros(2 * len);
    Conv *c = conv_new(44100), *fresh = conv_new(44100);
    CHECK(c && fresh);
    int asked = 20 * CV_PART;
    for (int t = 0; t < used;) {
        int m = used - t < 300 ? used - t : 300;
        conv_run(c, a->k, t >= asked ? b->k : NULL, in + t, o + 2 * t, m);
        t += m;
    }
    conv_reset(c);
    int n = 0, nref = 0;
    for (int t = 0; t < len; t += 256) {  /* next asked for part way through */
        const CvKernel *next = t >= 14 * CV_PART ? b->k : NULL;
        n += conv_run(c, a->k, next, in + t, o + 2 * t, 256);
        nref += conv_run(fresh, a->k, next, in + t, ref + 2 * t, 256);
        CHECK(n == nref);
    }
    CHECK(n == 1);
    CHECK(!memcmp(o, ref, (size_t)len * 2 * sizeof *o));
    conv_free(c); conv_free(fresh); free(o); free(ref);
}

static void reset_at_every_stage(void) {
    Imp a = imp_new(44100), b = imp_new(30000);
    const int len = 96 * CV_PART;
    float *in = zeros(len);
    for (int i = 0; i < len; i++) in[i] = rnd();
    for (int s = 0; s <= 2 * STAGES; s++) reset_at(&a, &b, in, len, 17 * CV_PART + s * CV_PART + 99);
    /* 20 parts in, `next` is asked for: preparing, fading, arrived */
    for (int s = 0; s <= 4 * STAGES + 2; s++) reset_at(&a, &b, in, len, 20 * CV_PART + s * CV_PART + 1);
    free(in); imp_free(&a); imp_free(&b);
}

/* an impulse longer than conv_new was told is cut at the end of a part */
static void cut(int max, int frames) {
    Imp h = imp_new(frames);
    Imp s = h;
    s.n = max <= FIRST ? (max + CV_PART - 1) / CV_PART * CV_PART
                       : FIRST + (max - FIRST + CV_TAIL - 1) / CV_TAIL * CV_TAIL;
    CHECK(s.n < frames);
    int len = INLEN + s.n + 2 * CV_PART;
    float *in = zeros(len), *o = zeros(2 * len);
    for (int i = 0; i < INLEN; i++) in[i] = rnd();
    float *ref = direct(in, len, &s), peak = 0;
    for (int i = 0; i < 2 * len; i++) if (fabsf(ref[i]) > peak) peak = fabsf(ref[i]);
    Conv *c = conv_new(max);
    CHECK(c);
    run(c, h.k, in, o, len, 0);
    for (int i = 0; i < 2 * len; i++) CHECK(fabsf(o[i] - ref[i]) < 1e-4f * peak);
    conv_free(c); free(in); free(o); free(ref); imp_free(&h);
}

/* no impulse is silence, but the input is remembered for the one that comes */
static void from_nothing(int frames) {
    Imp h = imp_new(frames);
    /* from here on only h is heard: after the fade, which waits for a tail */
    const int start = 10 * CV_PART, alone = start + 3 * CV_PART + (frames > FIRST ? 3 * CV_TAIL : 0);
    const int len = alone + 10 * CV_PART;
    float *in = zeros(len), *ref = zeros(2 * len), *o = zeros(2 * len);
    for (int i = 0; i < len; i++) in[i] = rnd();
    Conv *c = conv_new(frames);
    run(c, h.k, in, ref, len, 512);
    conv_reset(c);
    run(c, NULL, in, o, start, 512);
    for (int i = 0; i < 2 * start; i++) CHECK(o[i] == 0.f);
    int arrived = 0;
    for (int t = start; t < len; t += 512)
        arrived += conv_run(c, NULL, h.k, in + t, o + 2 * t, 512);
    CHECK(arrived == 1);
    for (int i = 2 * alone; i < 2 * len; i++) CHECK(o[i] == ref[i]);
    arrived = conv_run(c, h.k, NULL, in, o, 0);
    CHECK(!arrived);
    conv_free(c); free(in); free(ref); free(o); imp_free(&h);
}

int main(void) {
    static const int F[] = { 1, 511, 512, 513, 6000, FIRST - 1, FIRST, FIRST + 1,
                             FIRST + CV_TAIL, FIRST + CV_TAIL + 1, 44100, 48000 };
    for (int i = 0; i < (int)(sizeof F / sizeof *F); i++) against_direct(F[i]);
    silence_and_denormals();
    cut(1000, 3000);
    cut(FIRST, 44100);
    cut(FIRST + 100, 44100);
    change(6000, 6000, 512, 0, 20 * CV_PART);
    change(513, 20000, 0, 0, 20 * CV_PART);   /* random blocks, different lengths */
    change(20000, 1, 2048, 1, 20 * CV_PART);  /* a caller that goes on asking */
    change(44100, 1000, 512, 0, 40 * CV_PART);        /* a shorter end, or none */
    change(1000, 44100, 512, 0, 40 * CV_PART);        /* none before, a long one after */
    change(44100, 12000, 512, 0, 40 * CV_PART);
    change(12000, 48000, 0, 1, 40 * CV_PART + 13);
    change(30000, 30000, 512, 0, 0);                  /* from the first block on */
    /* asked for at every stage of a large part, and before the first is done */
    for (int s = 0; s < 4 * STAGES; s++) change(30000, 44100, 512, 0, s * CV_PART + 7);
    for (int s = 0; s < 2 * STAGES; s++) change(44100, 30000, 512, s & 1, 48 * CV_PART + s * CV_PART);
    for (int s = 1; s <= 3 * STAGES + 2; s++) withdrawn(s);
    reset_at_every_stage();
    from_nothing(3000);
    from_nothing(30000);
    puts("convolve_test: ok");
    return 0;
}
