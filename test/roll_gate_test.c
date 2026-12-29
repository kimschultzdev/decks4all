/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* ROLL and GATE (src/fx.c) follow the stick without steps. No SDL is linked. */
#include "../src/od2.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RATE  44100
#define BLOCK 512
#define SEC(x) ((int)((x) * RATE))

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

/* when set, may change what the dispatcher is given, block by block */
static void (*hook)(float t, int *type, float *amount, double *bpm);

/* one gesture on one effect: at `top` from 0 on, held until `release` */
typedef struct { int type, after; float top, rise, release; double bpm; } Run;

static void render(Run r, const float *in, float *out, int frames) {
    static FxSlot s;
    fx_init(&s, RATE);
    memcpy(out, in, sizeof(float) * 2 * (size_t)frames);
    for (int i = 0; i < frames; i += BLOCK) {
        int n = frames - i < BLOCK ? frames - i : BLOCK, type = r.type;
        float t = (float)i / RATE, a = t < r.release ? r.top : 0;
        double bpm = r.bpm;
        if (hook) hook(t, &type, &a, &bpm);
        fx_process(&s, type, a, out + 2 * i, n, bpm, i * bpm / 60.0 / RATE, RATE);
    }
    free(s.eb); free(s.ro); free(s.rb);
}

static float *buffer(int frames) {
    float *p = calloc((size_t)frames * 2, sizeof(float));
    if (!p) exit(2);
    return p;
}
static float frand(uint32_t *r) {
    *r ^= *r << 13; *r ^= *r >> 17; *r ^= *r << 5;
    return (int32_t)*r * (1.0f / 2147483648.0f);
}
static float *noise(int frames, float level, int mono) {
    float *p = buffer(frames);
    uint32_t r = 0xBEEFu;
    for (int i = 0; i < frames; i++) {
        p[2 * i] = level * frand(&r);
        p[2 * i + 1] = mono ? p[2 * i] : level * frand(&r);
    }
    return p;
}
static void sine(float *p, int from, int to, float hz, float level) {
    for (int i = from; i < to; i++) p[2 * i] = p[2 * i + 1] = level * (float)sin(2 * M_PI * hz * i / RATE);
}

/* samples in [from, to) seconds that differ */
static int differ(const float *a, const float *b, float from, float to) {
    int n = 0;
    for (int i = 2 * SEC(from); i < 2 * SEC(to); i++) if (a[i] != b[i]) n++;
    return n;
}

static float step_in(const float *p, float from, float to) {
    float d = 0;
    for (int i = 2 * SEC(from); i < 2 * SEC(to); i++) if (fabsf(p[i + 2] - p[i]) > d) d = fabsf(p[i + 2] - p[i]);
    return d;
}
/* ---- ROLL and GATE without steps ------------------------------------------- */
static float sway_from;                    /* the push goes up and down between this and 1, every 2 s */
static void sway(float t, int *type, float *a, double *bpm) {
    (void)type; (void)bpm;
    if (t >= .5f) *a = sway_from + (1 - sway_from) * (.5f - .5f * cosf(3.14159265f * (t - .5f)));
}

static void lengths_have_no_steps(void) {
    for (int t = FX_ROLL; t <= FX_GATE; t++) {
        CHECK(fabsf(fx_division_of(t, 0) - .5f) < 1e-3f && fabsf(fx_division_of(t, 1) - .0625f) < 1e-3f, "%s: ends of the stick", FX_NAMES[t]);
        for (int i = 1; i <= 200; i++) {
            float r = fx_division_of(t, i / 200.f) / fx_division_of(t, (i - 1) / 200.f);
            CHECK(r < 1 && r > .98f, "%s: from %.3f to %.3f the length changes %.3f times", FX_NAMES[t], (i - 1) / 200.f, i / 200.f, r);
        }
    }
}

/* the slice repeats in the length of the push; while the stick moves up and
 * down the loop goes on (never the live track) and nothing clicks */
static void roll_without_steps(void) {
    int frames = SEC(8);
    float *in = noise(frames, .25f, 0), *out = buffer(frames), *low = buffer(frames);
    static const float PUSH[4] = { .2f, .5f, .73f, 1 };
    for (int k = 0; k < 4; k++) {
        render((Run){ FX_ROLL, FX_ROLL, PUSH[k], 0, 99, 124 }, in, out, frames);
        int len = (int)(.5 * pow(2, -3 * PUSH[k]) * 60 / 124 * RATE), best = 0;
        double most = -1;
        for (int d = len - 60; d <= len + 60; d++) {
            double c = 0;
            for (int i = SEC(3); i < SEC(4); i++) c += out[2 * i] * out[2 * (i + d)];
            if (c > most) { most = c; best = d; }
        }
        CHECK(abs(best - len) <= 2, "roll at %.2f: repeats after %d frames, not %d", PUSH[k], best, len);
    }
    sway_from = .1f; hook = sway;
    render((Run){ FX_ROLL, FX_ROLL, 1, 0, 99, 124 }, in, out, frames);
    int live = 0;
    for (int i = SEC(1.5f); i + 441 < frames; i += 441)
        if (!differ(out, in, (float)i / RATE, (float)(i + 441) / RATE)) live++;
    CHECK(!live, "roll, stick moving: %d times 10 ms of the live track", live);
    sine(low, 0, frames, 50, .5f);
    render((Run){ FX_ROLL, FX_ROLL, 1, 0, 99, 124 }, low, out, frames);
    hook = NULL;
    CHECK(step_in(out, 1.5f, 7.9f) < .03f, "roll, stick moving: a step of %.3f", step_in(out, 1.5f, 7.9f));
    free(in); free(out); free(low);
}

/* the openings follow each other in the length of the push, at rest and moving */
static void gate_without_steps(void) {
    int frames = SEC(8);
    float *in = buffer(frames), *out = buffer(frames);
    for (int i = 0; i < 2 * frames; i++) in[i] = .5f;
    sway_from = .4f;
    for (int k = 0; k < 4; k++) {
        float push = k == 3 ? 1 : .5f + .2f * k;
        hook = k == 3 ? sway : NULL;
        render((Run){ FX_GATE, FX_GATE, push, 0, 99, 124 }, in, out, frames);
        float beat = 60.f / 124 * RATE, least = 1e9f, most = 0;
        int last = 0;
        for (int i = SEC(1.5f); i < frames; i++)
            if (out[2 * i] > .3f && out[2 * i - 2] <= .3f) {
                if (last) { least = fminf(least, (i - last) / beat); most = fmaxf(most, (i - last) / beat); }
                last = i;
            }
        float lo = .5f * powf(2, -3 * push), hi = k == 3 ? .5f * powf(2, -3 * sway_from) : lo;
        CHECK(least > .97f * lo && most < 1.03f * hi && most > .8f * hi, "gate at %.1f%s: openings %.4f to %.4f beats apart, not %.4f to %.4f",
              push, k == 3 ? ", moving" : "", least, most, lo, hi);
    }
    hook = NULL;
    free(in); free(out);
}


int main(void) {
    lengths_have_no_steps();
    roll_without_steps();
    gate_without_steps();
    printf("roll_gate_test: %s\n", fails ? "FAILED" : "passed");
    return fails != 0;
}
