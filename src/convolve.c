/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Partitioned convolution (overlap-save), in two sections of different part
 * sizes.
 *
 * The impulse is cut into parts and each part is turned into a spectrum once
 * (cv_kernel). Every time a part's worth of new input has come in, it is turned
 * into a spectrum too (together with the part before it, so the FFT is twice
 * the part) and kept in a ring. The output for those frames is then
 *
 *     sum over j of  (input spectrum of j parts ago) * (spectrum of part j)
 *
 * brought back to time; its second half is the convolution, the first half has
 * wrapped around and is thrown away. So the long work is one complex
 * multiply-add per bin and part, the FFTs hardly count.
 *
 * What costs on the handheld is reading those spectra: they do not fit in the
 * cache. With parts of 512 frames throughout, a 1 s impulse read 1 MB for
 * every 512 frames. Hence:
 *
 *   head  the first 2 * M frames of the impulse (M = CV_TAIL), parts of
 *         P = CV_PART frames, worked out whenever a part of input is full. It
 *         sets the delay of the output, P.
 *   tail  the rest, parts of M frames. A spectrum is read once per M frames
 *         instead of once per P, so about M / P times fewer bytes.
 *
 * Spreading the tail. Input is counted in blocks of P, Q = M / P of them make a
 * large block. Large block B (input B*M .. (B+1)*M) gives the tail's output for
 * the input times (B+2)*M .. (B+3)*M, because the tail begins 2*M into the
 * impulse. That leaves a whole large block of time in between, and its work is
 * cut into Q shares, one per block of P, so that no block carries it all.
 * With d = the convolver's phase (0 .. Q-1), counted from the last reset:
 *
 *     block B*Q + d + c      share c (0 .. Q-1) of the multiply-adds of the
 *                            parts 1, 2, ... (their input is already known)
 *     block B*Q + Q - 1 + d  input block B is complete: its spectrum, one FFT
 *     block (B+1)*Q + d      part 0 (needs that spectrum) and the inverse FFT;
 *                            the output is kept
 *     blocks (B+2)*Q ..      it is added to what the head gives
 *
 * So the two large FFTs of a large block fall into different blocks, and
 * convolvers with different phases (conv_new hands them out) do them at
 * different times if their counts began together. The phase is counted from
 * each convolver's own reset, so with convolvers started at different moments
 * their heavy blocks can still coincide; this costs a few per cent of a block.
 * The phase moves work only, not a bit of the output.
 *
 * Cross-fade. The head of `next` can be worked out at any moment, its tail only
 * two large blocks ahead. So from the next large block on both tails are worked
 * out (which kernels, is noted at block B*Q, whatever the phase), and the fade
 * begins two large blocks later, when every tail still to be heard has the one
 * of `next`: at most 3 * M after `next` first came. Until then the tail of
 * `next` costs a second set of multiply-adds and inverse FFTs, the head of
 * `next` only the two parts of the fade.
 *
 * Kernels are remembered by a serial number, never by pointer, and only those
 * passed in the current call are read: the caller may free one at once.
 *
 * Both ears come out of one complex inverse FFT: it is fed with L + i * R, and
 * L is its real part, R its imaginary part.
 *
 * Spectra are stored in blocks of four bins (four real parts, four imaginary
 * parts), which is what the NEON registers want; a kernel block of both ears
 * is one 64-byte cache line.
 *
 * Numbers too small to hear are set to zero on the way in (input and impulse),
 * so nothing decays into denormals, which are very slow on the handheld. */
#include "convolve.h"
#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#if defined(__aarch64__) && !defined(CV_NO_NEON)
#include <arm_neon.h>
#define CV_NEON 1
#endif

#define P      CV_PART
#define M      CV_TAIL
#define Q      (M / P)                    /* blocks per large block */
#define HEAD   (2 * Q)                    /* parts of the head: 2 * M frames */
#define NT     (2 * M)                    /* the largest FFT */
#define NB(m)  ((m) / 4 + 1)              /* blocks of four bins, for bins 0 .. m */
#define XF(m)  (8 * NB(m))                /* floats: one input spectrum */
#define HF(m)  (16 * NB(m))               /* floats: one kernel part, or a sum */
#define TINY   1e-15f                     /* -300 dB */
_Static_assert(!(M & (M - 1)) && !(P & (P - 1)) && Q >= 2, "CV_TAIL: a power of two, at least 2 * CV_PART");

struct CvKernel {
    int      frames, parts, tail;         /* parts of the head and of the tail */
    unsigned id;                          /* serial number, never 0 */
    float   *h, *t;                       /* parts * HF(P), tail * HF(M): per block Lre Lim Rre Rim */
};

typedef struct {                          /* the input spectra of one section */
    float         *x;                     /* len * XF(m): per block re im */
    unsigned char *loud;                  /* per slot: anything but silence? */
    int            len, m;                /* slots, part size */
} Ring;

struct Conv {
    Ring     head, tail;                  /* tail.len 0: no impulse will need one */
    int      newest, have;                /* newest head spectrum; how many since the reset */
    int      pos;                         /* samples of the block now being filled */
    int      fade;                        /* parts of the cross-fade done */
    unsigned done;                        /* serial of the `next` already arrived at */
    int      phase;                       /* d: which blocks do the tail's FFTs */
    int64_t  blocks;                      /* blocks of P since the reset */
    float    in[2 * P];                   /* the block before + the one being filled */
    float    out[2 * P];                  /* what is being played, L R */
    float    wet[2][2 * P];               /* the two sides of a cross-fade */
    float    sum[HF(P)];
    float   *zr, *zi, *tr, *ti;           /* NT each: FFT in and out */
    /* the tail */
    float   *tin;                         /* input, the last three large blocks */
    unsigned char sec[3];                 /* each: anything but silence? */
    unsigned seen[2];                     /* serials of k and next at block B*Q */
    unsigned coming;                      /* the `next` being prepared */
    int64_t  since;                       /* first large block that has its tail */
    float   *tsum[2];                     /* the two sums in the making */
    unsigned tag[2];                      /* whose they are, 0: not used */
    int      tany[2];                     /* anything added yet? */
    float   *y[2][2];                     /* [B & 1][sum]: M frames of output, L R */
    unsigned ytag[2][2];
    int      yany[2][2];
};

/* ---- FFT ------------------------------------------------------------------- */
static uint16_t g_rev[NT / 4];            /* bit reversal of the groups of four */
static float    g_wr[NT], g_wi[NT];       /* stage of half-length h: at h .. 2h-1 */
static const float g_zero[HF(M)];         /* silence, and a part that adds nothing */
static atomic_uint g_serial, g_phase;
static atomic_int g_tables;               /* 0 none, 1 being made, 2 ready */

static void tables(void) {                /* cv_kernel may run on another thread */
    int none = 0;
    if (!atomic_compare_exchange_strong(&g_tables, &none, 1)) {
        while (atomic_load(&g_tables) != 2) {}
        return;
    }
    int bits = 0; while ((1 << bits) < NT / 4) bits++;
    for (int i = 0; i < NT / 4; i++) {
        int r = 0;
        for (int b = 0; b < bits; b++) if (i & (1 << b)) r |= 1 << (bits - 1 - b);
        g_rev[i] = (uint16_t)r;
    }
    for (int h = 4; h < NT; h <<= 1)
        for (int j = 0; j < h; j++) {
            double a = -3.14159265358979323846 * j / h;
            g_wr[h + j] = (float)cos(a); g_wi[h + j] = (float)sin(a);
        }
    atomic_store(&g_tables, 2);
}

/* complex FFT of n points (a power of two up to NT), not in place. The inverse
 * (times n) is the same with real and imaginary swapped, on the way in and on
 * the way out. */
static void fft(const float *restrict xr, const float *restrict xi, float *restrict re, float *restrict im, int n) {
    int shift = __builtin_ctz((unsigned)(NT / n));    /* the table is for NT points */
    for (int g = 0; g < n / 4; g++) {     /* first two stages: no twiddles */
        int a = g_rev[g] >> shift, b = a + n / 2, c = a + n / 4, d = a + 3 * n / 4;
        float y0r = xr[a] + xr[b], y0i = xi[a] + xi[b], y1r = xr[a] - xr[b], y1i = xi[a] - xi[b];
        float y2r = xr[c] + xr[d], y2i = xi[c] + xi[d], y3r = xr[c] - xr[d], y3i = xi[c] - xi[d];
        float *r = re + 4 * g, *i = im + 4 * g;
        r[0] = y0r + y2r; i[0] = y0i + y2i;
        r[1] = y1r + y3i; i[1] = y1i - y3r;
        r[2] = y0r - y2r; i[2] = y0i - y2i;
        r[3] = y1r - y3i; i[3] = y1i + y3r;
    }
    for (int h = 4; h < n; h <<= 1)
        for (int s = 0; s < n; s += 2 * h) {
            float *ar = re + s, *ai = im + s, *br = ar + h, *bi = ai + h;
#ifdef CV_NEON
            for (int j = 0; j < h; j += 4) {
                float32x4_t wr = vld1q_f32(g_wr + h + j), wi = vld1q_f32(g_wi + h + j);
                float32x4_t vr = vld1q_f32(br + j), vi = vld1q_f32(bi + j);
                float32x4_t ur = vld1q_f32(ar + j), ui = vld1q_f32(ai + j);
                float32x4_t tr = vfmsq_f32(vmulq_f32(vr, wr), vi, wi);
                float32x4_t ti = vfmaq_f32(vmulq_f32(vr, wi), vi, wr);
                vst1q_f32(ar + j, vaddq_f32(ur, tr)); vst1q_f32(ai + j, vaddq_f32(ui, ti));
                vst1q_f32(br + j, vsubq_f32(ur, tr)); vst1q_f32(bi + j, vsubq_f32(ui, ti));
            }
#else
            for (int j = 0; j < h; j++) {
                float wr = g_wr[h + j], wi = g_wi[h + j];
                float tr = br[j] * wr - bi[j] * wi, ti = br[j] * wi + bi[j] * wr;
                br[j] = ar[j] - tr; bi[j] = ai[j] - ti;
                ar[j] += tr; ai[j] += ti;
            }
#endif
        }
}

/* spectrum bins 0 .. m into blocks: re at dst[stride * block], im four later */
static void to_blocks(float *dst, int stride, const float *re, const float *im, int m) {
    for (int k = 0; k < 4 * NB(m); k++) {
        float *d = dst + stride * (k / 4) + k % 4;
        d[0] = k <= m ? re[k] : 0;
        d[4] = k <= m ? im[k] : 0;
    }
}

/* ---- multiply-add ------------------------------------------------------------
 * y += x0 * h0 + x1 * h1, for both ears. Two parts in one pass, so the sum is
 * loaded and stored half as often; the eight products of each part go round the
 * four sums in turn, so that none waits for the one before (in-order core). */
static void mac2(float *restrict y, const float *x0, const float *h0, const float *x1, const float *h1, int nb) {
    for (int b = 0; b < nb; b++, y += 16, x0 += 8, x1 += 8, h0 += 16, h1 += 16) {
#ifdef CV_NEON
        if (b + 4 < nb) { __builtin_prefetch(h0 + 64); __builtin_prefetch(h1 + 64); }
        float32x4_t lr = vld1q_f32(y), li = vld1q_f32(y + 4), rr = vld1q_f32(y + 8), ri = vld1q_f32(y + 12);
        float32x4_t ar = vld1q_f32(x0), ai = vld1q_f32(x0 + 4), br = vld1q_f32(x1), bi = vld1q_f32(x1 + 4);
        float32x4_t alr = vld1q_f32(h0), ali = vld1q_f32(h0 + 4), arr = vld1q_f32(h0 + 8), ari = vld1q_f32(h0 + 12);
        float32x4_t blr = vld1q_f32(h1), bli = vld1q_f32(h1 + 4), brr = vld1q_f32(h1 + 8), bri = vld1q_f32(h1 + 12);
        lr = vfmaq_f32(lr, ar, alr); li = vfmaq_f32(li, ar, ali); rr = vfmaq_f32(rr, ar, arr); ri = vfmaq_f32(ri, ar, ari);
        lr = vfmsq_f32(lr, ai, ali); li = vfmaq_f32(li, ai, alr); rr = vfmsq_f32(rr, ai, ari); ri = vfmaq_f32(ri, ai, arr);
        lr = vfmaq_f32(lr, br, blr); li = vfmaq_f32(li, br, bli); rr = vfmaq_f32(rr, br, brr); ri = vfmaq_f32(ri, br, bri);
        lr = vfmsq_f32(lr, bi, bli); li = vfmaq_f32(li, bi, blr); rr = vfmsq_f32(rr, bi, bri); ri = vfmaq_f32(ri, bi, brr);
        vst1q_f32(y, lr); vst1q_f32(y + 4, li); vst1q_f32(y + 8, rr); vst1q_f32(y + 12, ri);
#else
        for (int i = 0; i < 4; i++) {
            float ar = x0[i], ai = x0[i + 4], br = x1[i], bi = x1[i + 4];
            y[i]      += ar * h0[i]      - ai * h0[i + 4]  + br * h1[i]      - bi * h1[i + 4];
            y[i + 4]  += ar * h0[i + 4]  + ai * h0[i]      + br * h1[i + 4]  + bi * h1[i];
            y[i + 8]  += ar * h0[i + 8]  - ai * h0[i + 12] + br * h1[i + 8]  - bi * h1[i + 12];
            y[i + 12] += ar * h0[i + 12] + ai * h0[i + 8]  + br * h1[i + 12] + bi * h1[i + 8];
        }
#endif
    }
}

/* y += sum over j = from .. to-1 of (input spectrum in slot - (j - from)) * (part j
 * of h). y is cleared before the first thing added to it (*any). */
static void mac_parts(const Ring *r, float *y, int *any, int slot, int from, int to, const float *h) {
    int nb = NB(r->m);
    const float *x0 = NULL, *h0 = NULL;
    for (int j = from; j < to; j++, slot = slot ? slot - 1 : r->len - 1) {
        if (!r->loud[slot]) continue;
        const float *x = r->x + (size_t)slot * XF(r->m), *hj = h + (size_t)j * HF(r->m);
        if (!*any) { memset(y, 0, HF(r->m) * sizeof *y); *any = 1; }
        if (!x0) { x0 = x; h0 = hj; continue; }
        mac2(y, x0, h0, x, hj, nb);
        x0 = NULL;
    }
    if (x0) mac2(y, x0, h0, g_zero, g_zero, nb);
}

/* a sum of products back to time: the second half of the FFT, m frames L R */
static void back(Conv *c, const float *sum, int m, float *out_lr) {
    /* L + i * R over all 2m bins; both are spectra of real signals */
    for (int b = 0; b <= m; b++) {
        const float *y = sum + 16 * (b / 4) + b % 4;
        float lr = y[0], li = y[4], rr = y[8], ri = y[12];
        c->zr[b] = lr - ri; c->zi[b] = li + rr;
        if (b > 0 && b < m) { c->zr[2 * m - b] = lr + ri; c->zi[2 * m - b] = rr - li; }
    }
    fft(c->zi, c->zr, c->ti, c->tr, 2 * m);           /* inverse */
    for (int i = 0; i < m; i++) { out_lr[2 * i] = c->tr[m + i]; out_lr[2 * i + 1] = c->ti[m + i]; }
}

/* ---- kernel ---------------------------------------------------------------- */
static float *align64(void *p) { return (float *)(((uintptr_t)p + 63) & ~(uintptr_t)63); }

/* one section of an impulse: `parts` spectra of m frames each. z: 3 * NT floats */
static void spectra(float *dst, const float *l, const float *r, int frames, int parts, int m, float *z) {
    float *x = z, *re = z + NT, *im = z + 2 * NT;
    for (int j = 0; j < parts; j++)
        for (int ear = 0; ear < 2; ear++) {
            const float *src = (ear ? r : l) + (size_t)j * m;
            int n = frames - j * m < m ? frames - j * m : m;
            memset(x, 0, (size_t)2 * m * sizeof *x);  /* the part, then silence */
            for (int i = 0; i < n; i++)
                x[i] = fabsf(src[i]) < TINY ? 0 : src[i] * (1.f / (2 * m));   /* the inverse FFT's 1/n */
            fft(x, g_zero, re, im, 2 * m);
            to_blocks(dst + (size_t)j * HF(m) + 8 * ear, 16, re, im, m);
        }
}

CvKernel *cv_kernel(const float *l, const float *r, int frames) {
    tables();
    if (frames < 0) frames = 0;
    int parts = frames < HEAD * P ? (frames + P - 1) / P : HEAD;
    int tail = frames > 2 * M ? (frames - 2 * M + M - 1) / M : 0;
    size_t hf = (size_t)parts * HF(P), tf = (size_t)tail * HF(M);
    CvKernel *k = malloc(sizeof *k + (hf + tf) * sizeof(float) + 64);
    float *z = malloc(3 * NT * sizeof *z);
    if (!k || !z) { free(k); free(z); return NULL; }
    k->frames = frames; k->parts = parts; k->tail = tail;
    k->id = atomic_fetch_add(&g_serial, 1) + 1;
    k->h = align64(k + 1); k->t = k->h + hf;
    spectra(k->h, l, r, frames < 2 * M ? frames : 2 * M, parts, P, z);
    if (tail) spectra(k->t, l + 2 * M, r + 2 * M, frames - 2 * M, tail, M, z);
    free(z);
    return k;
}

void cv_kernel_free(CvKernel *k) { free(k); }
int  cv_kernel_frames(const CvKernel *k) { return k->frames; }

/* ---- stream ---------------------------------------------------------------- */
static float *take(float **at, size_t n) {            /* the next n floats, 64-byte steps */
    float *p = *at;
    *at += (n + 15) & ~(size_t)15;
    return p;
}

Conv *conv_new(int max_frames) {
    tables();
    int parts = max_frames <= P ? 1 : max_frames < HEAD * P ? (max_frames + P - 1) / P : HEAD;
    int tail = max_frames > 2 * M ? (max_frames - 2 * M + M - 1) / M : 0;
    size_t floats = (size_t)parts * XF(P) + 4 * NT + 64;
    if (tail) floats += (size_t)tail * XF(M) + 3 * M + 2 * HF(M) + 4 * 2 * M + 256;
    Conv *c = calloc(1, sizeof *c + floats * sizeof(float) + (size_t)(parts + tail) + 64);
    if (!c) return NULL;
    float *at = align64(c + 1);
    c->head = (Ring){ take(&at, (size_t)parts * XF(P)), NULL, parts, P };
    c->zr = take(&at, NT); c->zi = take(&at, NT); c->tr = take(&at, NT); c->ti = take(&at, NT);
    if (tail) {
        c->tail = (Ring){ take(&at, (size_t)tail * XF(M)), NULL, tail, M };
        c->tin = take(&at, 3 * M);
        for (int i = 0; i < 2; i++) c->tsum[i] = take(&at, HF(M));
        for (int i = 0; i < 4; i++) c->y[i / 2][i % 2] = take(&at, 2 * M);
    }
    c->head.loud = (unsigned char *)at;
    c->tail.loud = c->head.loud + parts;
    c->phase = (int)(atomic_fetch_add(&g_phase, 1) % Q);
    return c;
}

void conv_free(Conv *c) { free(c); }

void conv_reset(Conv *c) {                /* old spectra stay, the counts hide them */
    c->have = c->pos = c->fade = 0;
    c->blocks = 0;
    c->done = c->coming = 0;
    memset(c->in, 0, sizeof c->in);
    memset(c->out, 0, sizeof c->out);
}

/* ---- the tail -------------------------------------------------------------- */
/* the kernel with this serial among those passed now */
static const CvKernel *which(unsigned id, const CvKernel *a, const CvKernel *b) {
    if (!id) return NULL;
    return a && a->id == id ? a : b && b->id == id ? b : NULL;
}
static unsigned tail_id(const CvKernel *k) { return k && k->tail ? k->id : 0; }
static int tail_parts(const Conv *c, const CvKernel *k) { return k->tail < c->tail.len ? k->tail : c->tail.len; }

/* input block B is complete: the spectrum of large blocks B-1 and B */
static void tail_forward(Conv *c, int64_t B) {
    int slot = (int)(B % c->tail.len), now = (int)(B % 3), before = (int)((B + 2) % 3);
    int loud = c->sec[now] || (B && c->sec[before]);
    c->tail.loud[slot] = (unsigned char)loud;
    if (!loud) return;
    if (B) memcpy(c->zr, c->tin + before * M, M * sizeof *c->zr);
    else memset(c->zr, 0, M * sizeof *c->zr);         /* nothing before the reset */
    memcpy(c->zr + M, c->tin + now * M, M * sizeof *c->zr);
    fft(c->zr, g_zero, c->tr, c->ti, NT);
    to_blocks(c->tail.x + (size_t)slot * XF(M), 8, c->tr, c->ti, M);
}

/* this block's share of the tail's work; a: the kernel playing, b: the one to come */
static void tail_step(Conv *c, const CvKernel *a, const CvKernel *b) {
    if (c->blocks % Q == 0) {
        c->seen[0] = tail_id(a); c->seen[1] = b == a ? 0 : tail_id(b);
        if (c->coming != c->seen[1]) { c->coming = c->seen[1]; c->since = c->blocks / Q; }
    }
    int64_t u = c->blocks + 1 - c->phase;             /* large block B begins at u = B*Q + 1 */
    if (u < 1) return;
    int64_t B = (u - 1) / Q;
    int share = (int)((u - 1) % Q), len = c->tail.len;

    if (share == 0) {
        if (B > 0)                                    /* finish large block B-1 */
            for (int i = 0; i < 2; i++) {
                const CvKernel *k = which(c->tag[i], a, b);
                int buf = (int)((B - 1) & 1);
                c->ytag[buf][i] = k ? k->id : 0;
                if (!k) continue;
                mac_parts(&c->tail, c->tsum[i], &c->tany[i], (int)((B - 1) % len), 0, 1, k->t);
                c->yany[buf][i] = c->tany[i];
                if (c->tany[i]) back(c, c->tsum[i], M, c->y[buf][i]);
            }
        for (int i = 0; i < 2; i++) { c->tag[i] = c->seen[i]; c->tany[i] = 0; }
    }

    for (int i = 0; i < 2; i++) {                     /* parts 1, 2, ... in Q shares */
        const CvKernel *k = which(c->tag[i], a, b);
        if (!k) { c->tag[i] = 0; continue; }          /* no longer wanted */
        int rest = tail_parts(c, k) - 1;
        int from = 1 + rest * share / Q, to = 1 + rest * (share + 1) / Q;
        if (to > B + 1) to = (int)(B + 1);            /* no input older than the reset */
        if (from < to) mac_parts(&c->tail, c->tsum[i], &c->tany[i], (int)((B - from) % len), from, to, k->t);
    }

    if (share == Q - 1) tail_forward(c, B);
}

/* May a fade to `next` begin with this block? Its tail is worked out for large
 * blocks `since` and later, and large block B plays at blocks (B+2)*Q ..; all
 * that are still to be heard must have it. */
static int tail_ready(const Conv *c, const CvKernel *next) {
    return c->coming == next->id && (!c->since || c->blocks / Q >= c->since + 2);
}

/* the P output frames of k through the history, head and tail */
static void synth(Conv *c, const CvKernel *k, float *out_lr) {
    int parts = !k ? 0 : k->parts < c->have ? k->parts : c->have, any = 0;
    mac_parts(&c->head, c->sum, &any, c->newest, 0, parts, k ? k->h : NULL);
    if (any) back(c, c->sum, P, out_lr);
    else memset(out_lr, 0, 2 * P * sizeof *out_lr);

    int64_t B = c->blocks / Q - 2;
    if (!c->tail.len || !tail_id(k) || B < 0) return;
    for (int i = 0; i < 2; i++)
        if (c->ytag[B & 1][i] == k->id) {
            if (!c->yany[B & 1][i]) return;
            const float *y = c->y[B & 1][i] + 2 * P * (c->blocks % Q);
            for (int j = 0; j < 2 * P; j++) out_lr[j] += y[j];
            return;
        }
}

/* a block is full: take its spectrum and work out the next output block */
static int part(Conv *c, const CvKernel *k, const CvKernel *next) {
    Ring *r = &c->head;
    c->newest = c->newest + 1 < r->len ? c->newest + 1 : 0;
    if (c->have < r->len) c->have++;
    int fresh = 0;
    for (int i = P; i < 2 * P; i++) fresh |= c->in[i] != 0;
    int loud = fresh;
    for (int i = 0; i < P; i++) loud |= c->in[i] != 0;
    r->loud[c->newest] = (unsigned char)loud;
    if (loud) {
        fft(c->in, g_zero, c->tr, c->ti, 2 * P);
        to_blocks(r->x + (size_t)c->newest * XF(P), 8, c->tr, c->ti, P);
    }

    if (!next) { c->done = c->coming = 0; c->fade = 0; }
    else if (next->id == c->done) { k = next; next = NULL; }

    if (c->tail.len) {
        int sec = (int)(c->blocks / Q % 3), at = (int)(c->blocks % Q);
        if (!at) c->sec[sec] = 0;
        c->sec[sec] |= (unsigned char)fresh;
        memcpy(c->tin + sec * M + at * P, c->in + P, P * sizeof *c->tin);
        tail_step(c, k, next);
    }
    memcpy(c->in, c->in + P, P * sizeof *c->in);

    /* the fade waits for the tail of `next`, if it has one that is not playing */
    if (next && !c->fade && c->tail.len && tail_id(next) && next != k && !tail_ready(c, next))
        next = NULL;

    int arrived = 0;
    if (!next) synth(c, k, c->out);
    else {
        synth(c, k, c->wet[0]);
        synth(c, next, c->wet[1]);
        for (int i = 0; i < 2 * P; i++) {
            float w = (float)(c->fade * P + i / 2 + 1) * (1.f / (2 * P));
            c->out[i] = c->wet[0][i] + w * (c->wet[1][i] - c->wet[0][i]);
        }
        if (++c->fade == 2) { c->fade = 0; c->done = next->id; arrived = 1; }
    }
    c->blocks++;
    return arrived;
}

int conv_run(Conv *c, const CvKernel *k, const CvKernel *next, const float *in, float *out_lr, int n) {
    int arrived = 0;
    while (n > 0) {
        int m = P - c->pos < n ? P - c->pos : n;
        float *to = c->in + P + c->pos;
        for (int i = 0; i < m; i++) to[i] = fabsf(in[i]) < TINY ? 0 : in[i];
        memcpy(out_lr, c->out + 2 * c->pos, (size_t)m * 2 * sizeof *out_lr);
        c->pos += m; in += m; out_lr += 2 * m; n -= m;
        if (c->pos == P) { arrived |= part(c, k, next); c->pos = 0; }
    }
    return arrived;
}
