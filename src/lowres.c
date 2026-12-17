/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Low-res backup audio: see lowres.h. */
#include "tmpname.h"
#include "cachesrc.h"
#include "lowres.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAGIC "OD2L"
#define VERSION 1
#define BLOCK_BYTES (4 + LOWRES_BLOCK / 2)

/* ---- IMA-ADPCM ---------------------------------------------------------- */

static const int16_t STEP[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230,
    253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
    1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327,
    3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442,
    11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767 };
static const int8_t INDEX[16] = { -1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8 };

static inline int adpcm_step(int nib, int *pred, int *idx) {
    int st = STEP[*idx], d = st >> 3;
    if (nib & 1) d += st >> 2;
    if (nib & 2) d += st >> 1;
    if (nib & 4) d += st;
    int p = *pred + (nib & 8 ? -d : d);
    *pred = p > 32767 ? 32767 : p < -32768 ? -32768 : p;
    int i = *idx + INDEX[nib];
    *idx = i < 0 ? 0 : i > 88 ? 88 : i;
    return *pred;
}

static inline int adpcm_encode(int x, int *pred, int *idx) {
    int st = STEP[*idx], d = x - *pred, nib = 0;
    if (d < 0) { nib = 8; d = -d; }
    if (d >= st) { nib |= 4; d -= st; }
    if (d >= st >> 1) { nib |= 2; d -= st >> 1; }
    if (d >= st >> 2) nib |= 1;
    adpcm_step(nib, pred, idx);                       /* track the decoder exactly */
    return nib;
}

/* ---- encoder: mono, lowpass, resample to 11025 Hz, ADPCM ---------------- */

/* Windowed-sinc lowpass (cut 5 kHz), TAPS taps, PHASES fractional positions;
 * taps are centred on the output position, so the output has no delay. */
#define TAPS   32
#define HALF   (TAPS / 2)
#define PHASES 128
#define HIST   8192

struct LowresEnc {
    int     in_rate;
    float   coef[PHASES + 1][TAPS];
    float   hist[HIST];          /* mono input ring */
    int64_t in_n;                /* input samples received */
    int64_t out_n;               /* 11025 Hz samples produced */
    unsigned char *buf; size_t len, cap;   /* blocks in RAM (until lowres_enc_stream) */
    FILE   *out;                 /* streaming: blocks go straight to the temporary file */
    char    tmp[1200];
    int     err;                 /* a block could not be stored: the file is not written */
    char    src[1024];           /* the track it is made from (written at the end of the file) */
    int     pred, idx, k;        /* ADPCM state, position in the block */
    int     block_pred, block_idx;
    unsigned char block[BLOCK_BYTES];
};

LowresEnc *lowres_enc_new(int in_rate) {
    LowresEnc *e = calloc(1, sizeof *e);
    if (!e) return NULL;
    e->in_rate = in_rate;
    double cut = 5000.0 / in_rate;                     /* cycles per input sample */
    for (int p = 0; p <= PHASES; p++) {
        double frac = (double)p / PHASES, sum = 0;
        for (int t = 0; t < TAPS; t++) {
            double x = (t - (HALF - 1)) - frac;          /* distance from the output position */
            double s = x == 0 ? 2 * cut : sin(2 * M_PI * cut * x) / (M_PI * x);
            double w = 0.42 + 0.5 * cos(M_PI * x / HALF) + 0.08 * cos(2 * M_PI * x / HALF);   /* Blackman */
            if (fabs(x) >= HALF) w = 0;
            e->coef[p][t] = (float)(s * w); sum += s * w;
        }
        for (int t = 0; t < TAPS; t++) e->coef[p][t] = (float)(e->coef[p][t] / sum);
    }
    return e;
}

static void put_sample(LowresEnc *e, float v) {
    int x = (int)lrintf(v * 32767.f);
    x = x > 32767 ? 32767 : x < -32768 ? -32768 : x;
    if (e->k == 0) {                                    /* block header: the state before sample 0 */
        e->block[0] = (unsigned char)(e->pred & 0xff); e->block[1] = (unsigned char)((e->pred >> 8) & 0xff);
        e->block[2] = (unsigned char)e->idx; e->block[3] = 0;
        memset(e->block + 4, 0, BLOCK_BYTES - 4);
    }
    int nib = adpcm_encode(x, &e->pred, &e->idx);
    e->block[4 + (e->k >> 1)] |= (unsigned char)(e->k & 1 ? nib << 4 : nib);
    if (++e->k == LOWRES_BLOCK) {
        if (e->out) { if (fwrite(e->block, BLOCK_BYTES, 1, e->out) != 1) e->err = 1; }
        else {
            if (e->len + BLOCK_BYTES > e->cap) {
                size_t cap = e->cap ? e->cap * 2 : 1 << 20;
                unsigned char *b = realloc(e->buf, cap);
                if (!b) { e->err = 1; cap = e->cap; }
                else { e->buf = b; e->cap = cap; }
            }
            if (e->len + BLOCK_BYTES <= e->cap) { memcpy(e->buf + e->len, e->block, BLOCK_BYTES); e->len += BLOCK_BYTES; }
        }
        e->k = 0;
    }
    e->out_n++;
}

/* produce every output sample whose filter window lies inside the input so far */
static void produce(LowresEnc *e, int flush) {
    for (;;) {
        int64_t num = e->out_n * e->in_rate;           /* input position = num / LOWRES_RATE */
        int64_t ip = num / LOWRES_RATE;
        if (!flush && ip + HALF >= e->in_n) return;
        if (flush && ip >= e->in_n) return;
        int ph = (int)((num - ip * LOWRES_RATE) * PHASES / LOWRES_RATE);
        float acc = 0;
        for (int t = 0; t < TAPS; t++) {
            int64_t i = ip - (HALF - 1) + t;
            float x = i >= 0 && i < e->in_n && e->in_n - i <= HIST ? e->hist[i % HIST] : 0.f;
            acc += x * e->coef[ph][t];
        }
        put_sample(e, acc);
    }
}

void lowres_enc_feed(LowresEnc *e, const int16_t *stereo, int frames) {
    for (int i = 0; i < frames; i++) {
        e->hist[e->in_n % HIST] = (stereo[2 * i] + stereo[2 * i + 1]) * (0.5f / 32768.f);
        e->in_n++;
        if ((e->in_n & 255) == 0) produce(e, 0);
    }
    produce(e, 0);
}

void lowres_enc_free(LowresEnc *e) {
    if (!e) return;
    if (e->out) { fclose(e->out); remove(e->tmp); }
    free(e->buf); free(e);
}

static int write_header(FILE *f, int in_rate, uint64_t n) {
    uint32_t ver = VERSION, rate = (uint32_t)in_rate;
    return fwrite(MAGIC, 4, 1, f) == 1 && fwrite(&ver, 4, 1, f) == 1 && fwrite(&rate, 4, 1, f) == 1 && fwrite(&n, 8, 1, f) == 1;
}

void lowres_enc_source(LowresEnc *e, const char *track_path) { if (e) snprintf(e->src, sizeof e->src, "%s", track_path); }

int lowres_enc_stream(LowresEnc *e, const char *file) {
    if (e->out) return 0;
    tmp_name(file, e->tmp, sizeof e->tmp);
    FILE *f = fopen(e->tmp, "wb");
    if (!f) return -1;
    if (!write_header(f, e->in_rate, 0) || (e->len && fwrite(e->buf, 1, e->len, f) != e->len)) { fclose(f); remove(e->tmp); return -1; }
    free(e->buf); e->buf = NULL; e->len = e->cap = 0;
    e->out = f;
    return 0;
}

int lowres_enc_finish(LowresEnc *e, const char *file) {
    produce(e, 1);
    int64_t total = e->out_n;
    int ok = e->out || lowres_enc_stream(e, file) == 0;
    while (e->k) put_sample(e, 0.f), e->out_n--;          /* pad the last block (not counted) */
    if (ok) {
        FILE *f = e->out; e->out = NULL;
        ok = !e->err && (!e->src[0] || cache_src_write(f, e->src)) &&
             fseek(f, 0, SEEK_SET) == 0 && write_header(f, e->in_rate, (uint64_t)total);
        ok &= fclose(f) == 0;
        if (ok) ok = rename(e->tmp, file) == 0;
        if (!ok) remove(e->tmp);
    }
    lowres_enc_free(e);
    return ok ? 0 : -1;
}

/* ---- reader --------------------------------------------------------------- */

struct Lowres {
    unsigned char *blocks;
    size_t   bytes;
    int64_t  n;                  /* 11025 Hz samples */
    int      out_rate;
};

Lowres *lowres_load(const char *file, int out_rate) {
    FILE *f = fopen(file, "rb");
    if (!f) return NULL;
    char m[4]; uint32_t ver, rate; uint64_t n;
    Lowres *l = NULL;
    if (fread(m, 4, 1, f) == 1 && !memcmp(m, MAGIC, 4) && fread(&ver, 4, 1, f) == 1 && ver == VERSION &&
        fread(&rate, 4, 1, f) == 1 && fread(&n, 8, 1, f) == 1 && n < ((uint64_t)1 << 32)) {
        size_t nb = (size_t)((n + LOWRES_BLOCK - 1) / LOWRES_BLOCK) * BLOCK_BYTES;
        l = calloc(1, sizeof *l);
        if (l && (l->blocks = malloc(nb ? nb : 1)) && fread(l->blocks, 1, nb, f) == nb) {
            l->bytes = nb; l->n = (int64_t)n; l->out_rate = out_rate;
        } else if (l) { free(l->blocks); free(l); l = NULL; }
    }
    fclose(f);
    return l;
}

size_t  lowres_bytes(const Lowres *l)  { return l ? l->bytes : 0; }
int64_t lowres_frames(const Lowres *l) { return l ? l->n * l->out_rate / LOWRES_RATE : 0; }
void    lowres_free(Lowres *l)         { if (l) { free(l->blocks); free(l); } }

void lowres_cursor_reset(LowresCursor *c) { memset(c, 0, sizeof *c); c->j = -1; }

/* the sample before position k of the block is known: inside the block
 * always, before its first sample only when the cursor stepped across */
static inline int keep_prev(const LowresCursor *c, int k) { return k > 0 || c->first_ok; }

/* value of 11025 Hz sample j, moving the cursor */
static int sample_at(const Lowres *l, LowresCursor *c, int64_t j) {
    if (j < 0 || j >= l->n) return 0;
    if (j == c->j) return c->v;
    if (j == c->j - 1 && c->prev_ok) return c->prev;
    int64_t b = j / LOWRES_BLOCK;
    if (!(c->j >= 0 && j > c->j && c->j / LOWRES_BLOCK == b)) {   /* not ahead in this block: start of block b */
        const unsigned char *h = l->blocks + b * BLOCK_BYTES;
        int keep = j == c->j + 1 && c->j >= 0;                   /* stepping into the next block keeps prev */
        c->first_ok = keep;                                      /* is the value before the block known? */
        int prev = keep ? c->v : 0;
        c->pred = (int16_t)(h[0] | h[1] << 8); c->step = h[2] > 88 ? 88 : h[2];
        c->j = b * LOWRES_BLOCK - 1; c->v = prev;
    }
    const unsigned char *data = l->blocks + (c->j + 1) / LOWRES_BLOCK * BLOCK_BYTES + 4;
    while (c->j < j) {
        int k = (int)((c->j + 1) % LOWRES_BLOCK);
        int nib = k & 1 ? data[k >> 1] >> 4 : data[k >> 1] & 15;
        c->prev_ok = keep_prev(c, k);
        c->prev = c->v;
        c->v = adpcm_step(nib, &c->pred, &c->step);
        c->j++;
    }
    return c->v;
}

float lowres_read(const Lowres *l, LowresCursor *c, int64_t out_frame) {
    if (!l || out_frame < 0) return 0.f;
    int64_t num = out_frame * LOWRES_RATE;
    int64_t j = num / l->out_rate;
    if (j >= l->n) return 0.f;
    float t = (float)(num - j * l->out_rate) / (float)l->out_rate;
    int a = sample_at(l, c, j);
    int b = t > 0.f ? sample_at(l, c, j + 1) : a;
    return (a + (b - a) * t) * (1.f / 32768.f);
}
