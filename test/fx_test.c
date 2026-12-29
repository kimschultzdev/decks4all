/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Stick effects and their settings (src/fx.c): with untouched settings the
 * sound is bit for bit the one of test/fx_reference.inc (src/fx.c of 1.6.3,
 * before the settings), and every setting can be heard. No SDL is linked.
 * FREEZE is new and has tests of its own. */
#include "../src/od2.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define fx_init      ref_fx_init
#define fx_process   ref_fx_process
#define fx_filter_hz ref_fx_filter_hz
#define fx_division  ref_fx_division
#define FX_NAMES     ref_FX_NAMES
#define FX_SHORT     ref_FX_SHORT
#define n_ic n_ch[0].ic          /* where the filter of its NOISE is now */
#include "fx_reference.inc"
#undef n_ic
#undef fx_init
#undef fx_process
#undef fx_filter_hz
#undef fx_division
#undef FX_NAMES
#undef FX_SHORT

#define RATE  44100
#define BLOCK 512
#define SEC(x) ((int)((x) * RATE))

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

typedef void (*Init)(FxSlot *, int);
typedef void (*Process)(FxSlot *, int, float, float *, int, double, double, int);

/* one stick gesture on one effect: rise s from 0 to `top`, held until
 * `release`, then let go. From the release the dispatcher is given `after`. */
typedef struct { int type, after; float top, rise, release; double bpm; } Run;

/* when set, may change what the dispatcher is given, block by block */
static void (*hook)(float t, int *type, float *amount, double *bpm);

static int catches;           /* times FREEZE began to catch in the last render */

static int block_size = BLOCK;

static void free_slot(FxSlot *s) {
    free(s->eb); free(s->ro); free(s->rb);
}

static void render(Init init, Process process, Run r, const float *in, float *out, int frames) {
    static FxSlot s;
    init(&s, RATE);
    s.rng = 0x12345678u;                 /* the noise must not depend on an address */
    memcpy(out, in, sizeof(float) * 2 * (size_t)frames);
    catches = 0;
    int was = 0;
    for (int i = 0; i < frames; i += block_size) {
        int n = frames - i < block_size ? frames - i : block_size;
        float t = (float)i / RATE;
        int held = t < r.release;
        float a = !held ? 0 : t < r.rise ? r.top * t / r.rise : r.top;
        int type = held ? r.type : r.after;
        double bpm = r.bpm;
        if (hook) hook(t, &type, &a, &bpm);
        process(&s, type, a, out + 2 * i, n, bpm, i * bpm / 60.0 / RATE, RATE);
        if (process == fx_process) {                    /* c_state 1: catching */
            if (s.c_state == 1 && was != 1) catches++;
            was = s.c_state;
        }
    }
    free_slot(&s);
}

static float *buffer(int frames) {
    float *p = calloc((size_t)frames * 2, sizeof(float));
    assert(p);
    return p;
}

/* a kick on each beat plus noise at -12 dBFS */
static float *music(int frames, double bpm) {
    float *p = buffer(frames);
    uint32_t r = 0xC0FFEEu;
    double beat = 60.0 / bpm;
    for (int i = 0; i < frames; i++) {
        double t = fmod((double)i / RATE, beat);
        float kick = (float)(0.6 * sin(2 * M_PI * 55 * t) * exp(-18 * t));
        for (int c = 0; c < 2; c++) p[2 * i + c] = kick + 0.25f * frand(&r);
    }
    return p;
}

/* how many values own row j of effect t has; leaves the defaults in place */
static int choices(int t, int j) {
    fxparam_defaults();
    int def = g_fxp[t].p[j], n = 0, u = t;
    do { fxparam_row_change(&u, 3 + j, +1); n++; } while (g_fxp[t].p[j] != def && n < 100);
    fxparam_defaults();
    return n;
}
static int own_rows(int t) { return fxparam_rows(t) - 4; }

/* ---- untouched settings sound as before ----------------------------------- */
static void same(Run r, int frames) {
    float *in = music(frames, r.bpm), *a = buffer(frames), *b = buffer(frames);
    fxparam_defaults();
    render(fx_init, fx_process, r, in, a, frames);
    render(ref_fx_init, ref_fx_process, r, in, b, frames);
    CHECK(!memcmp(a, b, sizeof(float) * 2 * (size_t)frames),
          "same_sound: %s at %.0f BPM differs from the reference", FX_NAMES[r.type], r.bpm);
    CHECK(memcmp(a, in, sizeof(float) * 2 * (size_t)frames), "same_sound: %s does nothing", FX_NAMES[r.type]);
    free(in); free(a); free(b);
}

static void same_sound(void) {
    for (int t = FX_LPF; t <= FX_NOISE; t++) same((Run){ t, t, 1, 3, 4, 124 }, SEC(8));
    /* the spill-over ends where it did, also on a slow deck */
    for (int t = FX_ECHO; t <= FX_REVERB; t++) {
        same((Run){ t, t, .2f, .5f, 3, 60 }, SEC(16));
        same((Run){ t, t, .2f, .5f, 3, 40 }, SEC(16));
    }
}

static void each_setting_is_heard(void) {
    int frames = SEC(8);
    float *in = music(frames, 124), *def = buffer(frames), *out = buffer(frames);
    for (int t = FX_LPF; t < NFX; t++) {
        if (!fx_exists(t)) continue;
        Run r = { t, t, 1, 3, 4, 124 };
        fxparam_defaults();
        render(fx_init, fx_process, r, in, def, frames);
        CHECK(own_rows(t) > 0, "%s has no own row", FX_NAMES[t]);
        for (int j = 0; j < own_rows(t); j++) {
            int n = choices(t, j), d = g_fxp[t].p[j];
            for (int v = 0; v < n; v++) {
                if (v == d) continue;
                fxparam_defaults();
                g_fxp[t].p[j] = v;
                render(fx_init, fx_process, r, in, out, frames);
                char val[32];
                fxparam_row_value(t, 3 + j, val, sizeof val);
                CHECK(memcmp(out, def, sizeof(float) * 2 * (size_t)frames),
                      "heard: %s, %s = %s sounds like the default", FX_NAMES[t], fxparam_row_name(t, 3 + j), val);
            }
        }
    }
    fxparam_defaults();
    free(in); free(def); free(out);
}

static void bounds(void) {
    int frames = SEC(4);
    float *in = music(frames, 124), *out = buffer(frames);
    float worst = 0;
    float *full = buffer(frames);                     /* full-scale noise */
    uint32_t rng = 0xFEEDu;
    for (int i = 0; i < 2 * frames; i++) full[i] = frand(&rng);
    for (int t = FX_LPF; t < NFX; t++) {
        if (!fx_exists(t)) continue;
        int n0 = own_rows(t) > 0 ? choices(t, 0) : 1, n1 = own_rows(t) > 1 ? choices(t, 1) : 1;
        for (int u = 0; u < n0; u++)
            for (int v = 0; v < n1; v++) {
                fxparam_defaults();
                g_fxp[t].p[0] = u; g_fxp[t].p[1] = v;
                render(fx_init, fx_process, (Run){ t, t, 1, 0, 99, 124 },
                       t >= FX_FREEZE ? full : in, out, frames);
                float peak = 0;
                int finite = 1;
                for (int i = 0; i < 2 * frames; i++) {
                    if (!isfinite(out[i])) finite = 0;
                    else if (fabsf(out[i]) > peak) peak = fabsf(out[i]);
                }
                CHECK(finite && peak < 8, "bounds: %s p = %d, %d: peak %g finite %d", FX_NAMES[t], u, v, peak, finite);
                if (peak > worst) worst = peak;
            }
    }
    printf("bounds: largest sample %.2f\n", worst);
    fxparam_defaults();
    free(in); free(out); free(full);
}

/* largest output / input of a slow 20 Hz .. 16 kHz sine sweep, stick at half */
static float sweep_gain(int type, int res) {
    int frames = SEC(20);
    float *in = buffer(frames), *out = buffer(frames);
    double ph = 0;
    for (int i = 0; i < frames; i++) {
        ph += 2 * M_PI * 20 * pow(800, (double)i / frames) / RATE;
        in[2 * i] = in[2 * i + 1] = (float)(0.25 * sin(ph));
    }
    fxparam_defaults();
    g_fxp[type].p[0] = res;
    render(fx_init, fx_process, (Run){ type, type, .5f, 0, 99, 124 }, in, out, frames);
    float peak = 0;
    for (int i = SEC(.5); i < frames; i++) if (fabsf(out[2 * i]) > peak) peak = fabsf(out[2 * i]);
    fxparam_defaults();
    free(in); free(out);
    return peak / 0.25f;
}

static void resonance(void) {
    for (int t = FX_LPF; t <= FX_HPF; t++) {
        float soft = sweep_gain(t, 0), sharp = sweep_gain(t, 2);
        printf("resonance: %s SOFT %.3f, SHARP %.3f (%.1f dB)\n", FX_NAMES[t], soft, sharp, 20 * log10f(sharp));
        CHECK(sharp <= 2.0f, "resonance: %s SHARP gain %.3f", FX_NAMES[t], sharp);
        CHECK(sharp > soft * 1.2f, "resonance: %s SHARP %.3f is not sharper than SOFT %.3f", FX_NAMES[t], sharp, soft);
    }
}

/* how far the tail had come down (dB below its peak, over `window` seconds)
 * where the output became the input again; *rang: seconds after `release` */
static float cut_level(const float *in, const float *out, int frames, float release, float window, float *rang) {
    int cut = 0;                          /* from here on the output is the input */
    float peak = 0, last = 0;
    for (int i = 0; i < 2 * frames; i++) {
        float e = fabsf(out[i] - in[i]);
        if (e > 0) cut = i / 2 + 1;
        if (e > peak) peak = e;
    }
    for (int i = cut > SEC(window) ? cut - SEC(window) : 0; i < cut; i++)
        for (int c = 0; c < 2; c++) if (fabsf(out[2 * i + c] - in[2 * i + c]) > last) last = fabsf(out[2 * i + c] - in[2 * i + c]);
    *rang = (float)cut / RATE - release;
    return 20 * log10f(last / peak);
}

/* repeats 85 %, 60 BPM, 1/2 beat: the tail dies away, it is not cut off. The
 * same when the dispatcher is handed another type after the release. */
static void echo_rings_out(int after) {
    float release = 3, rang;
    int frames = SEC(release + 27);
    float *in = music(frames, 60), *out = buffer(frames);
    fxparam_defaults();
    g_fxp[FX_ECHO].p[0] = 13;
    char val[32];
    fxparam_row_value(FX_ECHO, 3, val, sizeof val);
    assert(!strcmp(val, "85 %"));
    render(fx_init, fx_process, (Run){ FX_ECHO, after, .2f, .5f, release, 60 }, in, out, frames);
    float db = cut_level(in, out, frames, release, .5f, &rang);      /* one delay time */
    printf("echo ring-out (after = %s): %.2f s after the release, last repeat %.1f dB\n", FX_NAMES[after], rang, db);
    CHECK(db <= -55, "ring-out: cut at %.1f dB", db);
    CHECK(rang <= 25.5f, "ring-out: still going after %.2f s", rang);
    fxparam_defaults();
    free(in); free(out);
}

/* Repeats raised, or the tempo dropped, one second into the ring-out */
static void raise_repeats(float t, int *type, float *a, double *bpm) {
    (void)type; (void)a; (void)bpm;
    g_fxp[FX_ECHO].p[0] = t < 4 ? 7 : 13;
}
static void drop_tempo(float t, int *type, float *a, double *bpm) {
    (void)type; (void)a;
    if (t >= 4) *bpm = 60;
}

static void echo_tail_follows(const char *what, double bpm, int repeats,
                              void (*change)(float, int *, float *, double *)) {
    float release = 3, rang;
    int frames = SEC(release + 27);
    float *in = music(frames, bpm), *out = buffer(frames);
    fxparam_defaults();
    g_fxp[FX_ECHO].p[0] = repeats;
    hook = change;
    render(fx_init, fx_process, (Run){ FX_ECHO, FX_ECHO, .2f, .5f, release, bpm }, in, out, frames);
    hook = NULL;
    float db = cut_level(in, out, frames, release, .5f, &rang);
    printf("echo ring-out, %s: %.2f s after the release, last repeat %.1f dB\n", what, rang, db);
    CHECK(db <= -55, "ring-out, %s: cut at %.1f dB", what, db);
    CHECK(rang <= 25.5f, "ring-out, %s: still going after %.2f s", what, rang);
    fxparam_defaults();
    free(in); free(out);
}

/* ---- FREEZE -------------------------------------------------- */
/* white noise, L and R independent unless mono */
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
static void silence(float *p, int from, int to) { memset(p + 2 * from, 0, sizeof(float) * 2 * (size_t)(to - from)); }

static float rms(const float *p, float from, float to) {
    double e = 0;
    for (int i = 2 * SEC(from); i < 2 * SEC(to); i++) e += (double)p[i] * p[i];
    return (float)sqrt(e / (2 * (SEC(to) - SEC(from))));
}
static float db_of(float x, float ref) { return 20 * log10f(x / ref + 1e-20f); }
/* samples in [from, to) seconds that differ */
static int differ(const float *a, const float *b, float from, float to) {
    int n = 0;
    for (int i = 2 * SEC(from); i < 2 * SEC(to); i++) if (a[i] != b[i]) n++;
    return n;
}

/* pushed again after the tail, with silent input: nothing of the old is left */
static float late_at;
static int late_type;
static void push_late(float t, int *type, float *a, double *bpm) {
    (void)bpm;
    if (t >= late_at) { *type = late_type; *a = 1; }
}
static void cloud_is_gone(int cloud) {
    int frames = SEC(10);
    float *in = noise(frames, .25f, 0), *out = buffer(frames);
    silence(in, SEC(2), frames);
    fxparam_defaults();
    late_at = 8;
    late_type = cloud;
    hook = push_late;
    render(fx_init, fx_process, (Run){ cloud, cloud, 1, 0, 2, 124 }, in, out, frames);
    hook = NULL;
    CHECK(rms(out, 2.2f, 2.5f) > .01f, "%s: no tail", FX_NAMES[cloud]);
    CHECK(!differ(out, in, 8, 10), "%s pushed after its tail: %d old samples", FX_NAMES[cloud], differ(out, in, 8, 10));
    fxparam_defaults();
    free(in); free(out);
}

/* 60 s of drone from 1 s of noise: as loud as the input, and it stays */
static void freeze_holds(float amount, int mono) {
    int frames = SEC(61);
    float *in = noise(frames, .25f, mono), *out = buffer(frames);
    float level = rms(in, 0, 1);
    silence(in, SEC(1), frames);                /* what is heard then is the drone */
    fxparam_defaults();
    render(fx_init, fx_process, (Run){ FX_FREEZE, FX_FREEZE, amount, 0, 99, 124 }, in, out, frames);
    float first = rms(out, 1.25f, 2.25f), last = rms(out, 59.9f, 60.9f);
    float db = db_of(first, level);
    printf("freeze at %.1f (%s): drone %+.1f dB, after 60 s %+.2f dB\n", amount, mono ? "mono" : "stereo", db, db_of(last, first));
    CHECK(fabsf(db - 20 * log10f(amount)) <= 6, "freeze drone at %.1f: %+.1f dB", amount, db);
    CHECK(fabsf(db_of(last, first)) <= 1, "freeze held: %+.2f dB after 60 s", db_of(last, first));
    fxparam_defaults();
    free(in); free(out);
}

/* what is played after catching does not get into the drone; with Track
 * underneath at 100 % it is heard unchanged below it */
static void freeze_is_closed(void) {
    int frames = SEC(4);
    float *in = noise(frames, .25f, 0), *hush = noise(frames, .25f, 0), *a = buffer(frames), *b = buffer(frames);
    sine(in, SEC(1), frames, 1000, .5f);
    silence(hush, SEC(1), frames);
    Run r = { FX_FREEZE, FX_FREEZE, 1, 0, 99, 124 };
    fxparam_defaults();
    render(fx_init, fx_process, r, in, a, frames);
    render(fx_init, fx_process, r, hush, b, frames);
    CHECK(rms(b, 2, 4) > .05f, "freeze: no drone");
    CHECK(!differ(a, b, 1, 4), "freeze: the new input is heard (%d samples)", differ(a, b, 1, 4));
    g_fxp[FX_FREEZE].p[0] = 2;
    char val[32];
    fxparam_row_value(FX_FREEZE, 3, val, sizeof val);
    assert(!strcmp(val, "100 %"));
    render(fx_init, fx_process, r, in, a, frames);
    render(fx_init, fx_process, r, hush, b, frames);
    float worst = 0;
    for (int i = 2 * SEC(1); i < 2 * frames; i++) if (fabsf(a[i] - b[i] - in[i]) > worst) worst = fabsf(a[i] - b[i] - in[i]);
    CHECK(worst < 1e-5f, "freeze underneath 100 %%: the dry sound is changed by %g", worst);
    fxparam_defaults();
    free(in); free(hush); free(a); free(b);
}

/* released: a linear fade over the set time, then the input alone */
static void freeze_fades(float amount) {
    static const float FADE[3] = { .2f, 1, 4 };
    float release = 2;
    int frames = SEC(8);
    float *in = noise(frames, .25f, 0), *hush = noise(frames, .25f, 0), *out = buffer(frames);
    silence(hush, SEC(1), frames);
    for (int k = 0; k < 3; k++) {
        fxparam_defaults();
        g_fxp[FX_FREEZE].p[1] = k;
        float fade = fxparam_num(FX_FREEZE, 1), end = release + fade + .1f;
        assert(fade == FADE[k]);
        Run r = { FX_FREEZE, FX_FREEZE, amount, 0, release, 124 };
        render(fx_init, fx_process, r, in, out, frames);
        CHECK(!differ(out, in, end, 8), "freeze fade %g: not the input after %g s", fade, end);
        CHECK(differ(out, in, release, release + .5f * fade), "freeze fade %g: cut at once", fade);
        render(fx_init, fx_process, r, hush, out, frames);       /* the drone alone */
        float mid = db_of(rms(out, release + .4f * fade, release + .6f * fade), rms(out, 1.5f, 2));
        printf("freeze fade %g s at %.1f: %+.1f dB half way\n", fade, amount, mid);
        CHECK(fabsf(mid + 6) <= 3, "freeze fade %g: %+.1f dB half way", fade, mid);
        float left = 0;
        for (int i = 2 * SEC(end); i < 2 * frames; i++) left += fabsf(out[i]);
        CHECK(left == 0, "freeze fade %g: not silent", fade);
    }
    fxparam_defaults();
    free(in); free(hush); free(out);
}

static void freeze_of_silence(void) {
    int frames = SEC(6);
    float *in = buffer(frames), *out = buffer(frames);
    fxparam_defaults();
    render(fx_init, fx_process, (Run){ FX_FREEZE, FX_FREEZE, 1, 0, 3, 124 }, in, out, frames);
    CHECK(!differ(in, out, 0, 6), "freeze of silence: %d samples not 0", differ(in, out, 0, 6));
    free(in); free(out);
}

/* pushed, released, pushed again while the 4 s fade runs */
static void push_again(float t, int *type, float *a, double *bpm) {
    (void)type; (void)bpm;
    *a = t < 2 || t >= 3 ? 1 : 0;
}
static float step_in(const float *p, float from, float to) {
    float d = 0;
    for (int i = 2 * SEC(from); i < 2 * SEC(to); i++) if (fabsf(p[i + 2] - p[i]) > d) d = fabsf(p[i + 2] - p[i]);
    return d;
}
static void freeze_again(void) {
    int frames = SEC(6);
    float *in = noise(frames, .25f, 0), *other = buffer(frames), *a = buffer(frames), *b = buffer(frames);
    sine(in, SEC(2), frames, 1000, .25f);
    sine(other, SEC(2), frames, 1000, .25f);
    fxparam_defaults();
    g_fxp[FX_FREEZE].p[1] = 2;
    Run r = { FX_FREEZE, FX_FREEZE, 1, 0, 99, 124 };
    hook = push_again;
    render(fx_init, fx_process, r, in, a, frames);
    render(fx_init, fx_process, r, other, b, frames);     /* first catch: silence */
    CHECK(!differ(a, b, 3.1f, 6), "freeze again: the old sound is left (%d samples)", differ(a, b, 3.1f, 6));
    CHECK(rms(a, 4, 6) > .05f, "freeze again: the new sound is not caught");
    /* no click where the old drone is cleared */
    float *low = buffer(frames);
    sine(low, 0, SEC(1), 100, .25f);
    render(fx_init, fx_process, r, low, a, frames);
    hook = NULL;
    float before = step_in(a, 2.5f, 3), at = step_in(a, 3, 3.05f);
    printf("freeze again: largest step %.4f before, %.4f at the second push\n", before, at);
    CHECK(at <= 1.5f * before, "freeze again: click %.4f, drone %.4f", at, before);
    fxparam_defaults();
    free(in); free(other); free(a); free(b); free(low);
}

/* Repeat time: a click comes back first after the shortest delay line (0.60 of
 * the set time), and at every setting the drone is as loud and stays */
static void freeze_repeat_time(void) {
    int n = choices(FX_FREEZE, 2), frames = SEC(22);
    float *in = noise(frames, .25f, 0), *out = buffer(frames), *click = buffer(frames);
    float level = rms(in, 0, 1);
    silence(in, SEC(1), frames);
    click[2 * SEC(.05f)] = click[2 * SEC(.05f) + 1] = .5f;
    CHECK(n == 6, "freeze repeat time: %d choices", n);
    for (int k = 0; k < n; k++) {
        Run r = { FX_FREEZE, FX_FREEZE, 1, 0, 99, 124 };
        g_fxp[FX_FREEZE].p[2] = k;
        float set = fxparam_num(FX_FREEZE, 2);
        render(fx_init, fx_process, r, click, out, SEC(2));
        int i = SEC(.05f) + 2;
        while (i < SEC(2) && fabsf(out[2 * i]) < 1e-4f && fabsf(out[2 * i + 1]) < 1e-4f) i++;
        float first = (float)i / RATE - .05f;
        CHECK(fabsf(first - .602f * set) < .03f * set, "freeze repeat %g s: first repeat after %.4f s", set, first);
        render(fx_init, fx_process, r, in, out, frames);
        float a = rms(out, 1.5f, 3.5f), b = rms(out, 19.5f, 21.5f);
        printf("freeze repeat %g s: first after %.4f s, drone %+.1f dB, after 20 s %+.2f dB\n", set, first, db_of(a, level), db_of(b, a));
        CHECK(fabsf(db_of(a, level)) <= 6, "freeze repeat %g s: drone %+.1f dB", set, db_of(a, level));
        CHECK(fabsf(db_of(b, a)) <= 1, "freeze repeat %g s: %+.2f dB after 20 s", set, db_of(b, a));
    }
    fxparam_defaults();
    free(in); free(out); free(click);
}

/* a new Repeat time while the drone sounds: it catches anew at once, nothing
 * of the old drone is left and there is no click */
static int rep_from, rep_to;
static void repeat_moves(float t, int *type, float *a, double *bpm) {
    (void)type; (void)bpm; (void)a;
    g_fxp[FX_FREEZE].p[2] = t < 2 ? rep_from : rep_to;
}
static void freeze_repeat_changed(int from, int to) {
    int frames = SEC(6);
    float *in = noise(frames, .25f, 0), *other = buffer(frames), *a = buffer(frames), *b = buffer(frames);
    sine(in, SEC(1), frames, 100, .25f);
    sine(other, 0, frames, 100, .25f);
    fxparam_defaults();
    rep_from = from; rep_to = to; hook = repeat_moves;
    Run r = { FX_FREEZE, FX_FREEZE, 1, 0, 99, 124 };
    render(fx_init, fx_process, r, in, a, frames);
    CHECK(catches == 2, "freeze repeat %d -> %d: %d catches", from, to, catches);
    render(fx_init, fx_process, r, other, b, frames);
    CHECK(!differ(a, b, 2.1f, 6), "freeze repeat %d -> %d: the old sound is left (%d samples)", from, to, differ(a, b, 2.1f, 6));
    CHECK(rms(b, 4, 6) > .03f, "freeze repeat %d -> %d: no drone", from, to);
    float before = step_in(b, 1, 2), at = step_in(b, 2, 2.05f);
    CHECK(at <= 1.5f * before + .01f, "freeze repeat %d -> %d: click %.4f, drone %.4f", from, to, at, before);
    hook = NULL; fxparam_defaults();
    free(in); free(other); free(a); free(b);
}

/* a long Repeat time leaves nothing behind for the next effect in the slot */
static int then_type;
static void then_other(float t, int *type, float *a, double *bpm) {
    (void)bpm;
    *type = t < 3 ? FX_FREEZE : then_type;
    *a = (t >= .5f && t < 1.5f) || t >= 4 ? 1 : 0;
}
static void freeze_repeat_then(int type) {
    int frames = SEC(8);
    float *in = noise(frames, .25f, 0), *a = buffer(frames), *b = buffer(frames);
    fxparam_defaults();
    then_type = type; hook = then_other;
    g_fxp[FX_FREEZE].p[1] = 0;                        /* faded long before 3 s */
    Run r = { FX_FREEZE, FX_FREEZE, 1, 0, 99, 124 };
    render(fx_init, fx_process, r, in, a, frames);
    g_fxp[FX_FREEZE].p[2] = 5;
    render(fx_init, fx_process, r, in, b, frames);
    CHECK(!differ(a, b, 3, 8), "freeze repeat 0.5 s, then %s: %d samples differ", FX_NAMES[type], differ(a, b, 3, 8));
    hook = NULL; fxparam_defaults();
    free(in); free(a); free(b);
}

/* the amount as main.c hands it over: it glides to the stick's position,
 * 0.3 of the way per screen frame */
static float (*stick)(float t);
static float glide_amt, glide_t;
static void glide(float t, int *type, float *a, double *bpm) {
    (void)type; (void)bpm;
    for (; glide_t <= t; glide_t += 1.f / 60) {
        glide_amt += (stick(glide_t) - glide_amt) * 18.f / 60;
        if (glide_amt < .002f) glide_amt = 0;
    }
    *a = glide_amt;
}
static void render_glide(int cloud, float (*position)(float), const float *in, float *out, int frames) {
    stick = position; glide_amt = glide_t = 0;
    hook = glide;
    render(fx_init, fx_process, (Run){ cloud, cloud, 0, 0, 999, 124 }, in, out, frames);
    hook = NULL;
}

static float top;                                     /* the stick's maximum */
static float held(float t) { (void)t; return top; }
static float let_go(float t) { return t < 2 ? top : 0; }
static float let_go_6(float t) { return t < 6 ? top : 0; }
static float eased(float t) { return t < 1.5f ? top : .6f * top; }   /* above half */
static float twice(float t) { return t < 2 || t >= 3 ? top : 0; }
static float hover(float t) { return (int)(t * 10) & 1 ? .03f : .05f; }
static float to_hover(float t) { return t < 1 ? top : hover(t); }
static float small_rise(float t) { return t < 2 ? top : t < 2.5f ? 0 : .08f; }

/* eased to 0.3 and held: the fade, then nothing, until it is pushed on to 0.6 */
static float eased_low(float t) { return t < 1 ? 1 : t < 3.5f ? .3f : .6f; }
/* eased, then let go for a moment only, then a push smaller than the eased stick */
static float eased_let_go(float t) { return t < 1 ? 1 : t < 3.5f ? .3f : t < 3.8f ? 0 : .08f; }
/* let go and pushed again when the slot has long been at rest */
static float pushed_later(float t) { return t < 1 || t >= 4 ? top : 0; }

static void freeze_eased_stays_off(void) {
    int frames = SEC(5);
    float *in = noise(frames, .25f, 0), *out = buffer(frames);
    fxparam_defaults();                               /* fade-out 1 s */
    render_glide(FX_FREEZE, eased_low, in, out, SEC(3.5f));
    CHECK(catches == 1, "freeze eased to 0.3 and held: %d catches", catches);
    CHECK(!differ(out, in, 2.2f, 3.5f), "freeze eased to 0.3: %d samples are not the input", differ(out, in, 2.2f, 3.5f));
    render_glide(FX_FREEZE, eased_low, in, out, frames);
    CHECK(catches == 2, "freeze eased to 0.3, then 0.6: %d catches", catches);
    CHECK(differ(out, in, 4, 5), "freeze eased to 0.3, then 0.6: nothing is heard");
    render_glide(FX_FREEZE, eased_let_go, in, out, frames);
    CHECK(catches == 2, "freeze eased, let go, pushed to 0.08: %d catches", catches);
    free(in); free(out);
}

static void freeze_later(float max) {
    int frames = SEC(5);
    float *in = noise(frames, .25f, 0), *out = buffer(frames);
    top = max;
    fxparam_defaults();
    render_glide(FX_FREEZE, pushed_later, in, out, frames);
    CHECK(catches == 2, "freeze pushed again after its fade at %.1f: %d catches", max, catches);
    free(in); free(out);
}

static void freeze_glide_release(float max, int k) {
    int frames = SEC(8);
    float *in = noise(frames, .25f, 0), *a = buffer(frames), *b = buffer(frames);
    silence(in, SEC(1.5f), frames);                   /* the drone alone */
    top = max;
    fxparam_defaults();
    g_fxp[FX_FREEZE].p[1] = k;
    float fade = fxparam_num(FX_FREEZE, 1);
    render_glide(FX_FREEZE, held, in, a, frames);
    render_glide(FX_FREEZE, let_go, in, b, frames);
    float db = db_of(rms(b, 2.04f, 2.06f), rms(a, 2.04f, 2.06f));
    int end = 0;
    for (int i = 0; i < 2 * frames; i++) if (b[i] != 0) end = i / 2;
    float took = (float)end / RATE - 2;
    printf("freeze gliding release at %.1f, fade %g s: %+.1f dB after 50 ms, gone after %.2f s\n", max, fade, db, took);
    CHECK(fabsf(db) <= 1.5f, "freeze gliding release at %.1f, fade %g: %+.1f dB after 50 ms", max, fade, db);
    CHECK(fabsf(took - fade) <= .25f, "freeze gliding release at %.1f, fade %g: gone after %.2f s", max, fade, took);
    CHECK(catches == 1, "freeze gliding release at %.1f, fade %g: %d catches", max, fade, catches);
    fxparam_defaults();
    free(in); free(a); free(b);
}

/* easing the stick, but not below half, moves neither the drone nor the dry */
static void freeze_level_stays(float max) {
    int frames = SEC(4);
    float *in = noise(frames, .25f, 0), *a = buffer(frames), *b = buffer(frames);
    top = max;
    fxparam_defaults();
    render_glide(FX_FREEZE, held, in, a, frames);
    render_glide(FX_FREEZE, eased, in, b, frames);
    CHECK(!differ(a, b, 1, 4), "freeze eased at %.1f: %d samples changed", max, differ(a, b, 1, 4));
    fxparam_defaults();
    free(in); free(a); free(b);
}

static void freeze_catches_once(const char *what, float (*position)(float), float max) {
    int frames = SEC(4);          /* within the fade: after it, above 0.04 catches again */
    float *in = noise(frames, .25f, 0), *out = buffer(frames);
    top = max;
    fxparam_defaults();
    g_fxp[FX_FREEZE].p[1] = 2;                        /* 4 s: the fade outlasts the test */
    render_glide(FX_FREEZE, position, in, out, frames);
    CHECK(catches == 1, "freeze %s at %.1f: %d catches", what, max, catches);
    fxparam_defaults();
    free(in); free(out);
}

/* pushed again in the middle of the fade: the new sound, nothing of the old */
static void freeze_glide_again(float max) {
    int frames = SEC(6);
    float *in = noise(frames, .25f, 0), *other = buffer(frames), *a = buffer(frames), *b = buffer(frames);
    sine(in, SEC(2), SEC(4), 1000, .25f);
    sine(other, SEC(2), SEC(4), 1000, .25f);
    silence(in, SEC(4), frames);                      /* then the drone alone */
    top = max;
    fxparam_defaults();
    g_fxp[FX_FREEZE].p[1] = 2;
    render_glide(FX_FREEZE, twice, in, a, frames);
    CHECK(catches == 2, "freeze pushed again at %.1f: %d catches", max, catches);
    render_glide(FX_FREEZE, twice, other, b, frames);
    CHECK(!differ(a, b, 3.5f, 6), "freeze pushed again at %.1f: old sound left (%d samples)", max, differ(a, b, 3.5f, 6));
    CHECK(rms(a, 4.2f, 6) > .03f * max, "freeze pushed again at %.1f: the new sound is not caught", max);
    fxparam_defaults();
    free(in); free(other); free(a); free(b);
}

/* the type changed to ECHO at full stick while the cloud rings or is held.
 * The echo has run for 0.3 s before: its read position then lies in
 * the part of the buffer the network has used. */
static float switch_at;
static void to_echo(float t, int *type, float *a, double *bpm) {
    (void)bpm;
    if (t < .3f || t >= switch_at) { *type = FX_ECHO; *a = 1; }
}
static void cloud_then_echo(int cloud, float release) {
    int frames = SEC(8);
    float *in = noise(frames, .25f, 0), *out = buffer(frames);
    silence(in, 0, SEC(.4f));
    silence(in, SEC(2), frames);
    fxparam_defaults();
    switch_at = 2.5f;
    hook = to_echo;
    render(fx_init, fx_process, (Run){ cloud, cloud, 1, 0, release, 124 }, in, out, frames);
    hook = NULL;
    CHECK(rms(out, 2.2f, 2.5f) > .01f, "%s: nothing rings before the change", FX_NAMES[cloud]);
    CHECK(!differ(out, in, 2.52f, 8), "%s then ECHO: %d samples of old sound", FX_NAMES[cloud], differ(out, in, 2.52f, 8));
    free(in); free(out);
}

/* a fixed 1/4 beat loops with that period wherever the stick is */
static void roll_fixed_length(float amount) {
    int frames = SEC(4), period = (int)(60.0 / 124 / 4 * RATE);
    float *in = music(frames, 124), *out = buffer(frames);
    fxparam_defaults();
    g_fxp[FX_ROLL].p[0] = 2;
    char val[32];
    fxparam_row_value(FX_ROLL, 3, val, sizeof val);
    assert(!strcmp(val, "1/4 BEAT"));
    render(fx_init, fx_process, (Run){ FX_ROLL, FX_ROLL, amount, 0, 99, 124 }, in, out, frames);
    int off = 0;
    for (int i = SEC(1); i + period < frames; i++) if (out[2 * i] != out[2 * (i + period)]) off++;
    CHECK(!off, "roll 1/4 at %.1f: %d samples do not repeat after %d", amount, off, period);
    CHECK(memcmp(out + 2 * SEC(1), in + 2 * SEC(1), sizeof(float) * 2 * (size_t)period), "roll is not looping");
    fxparam_defaults();
    free(in); free(out);
}

/* NOISE over a constant: what is left of it is the track, the rest is the same
 * noise as over silence. It fades with the push, without a step, and is back
 * after the release. */
static void noise_track_underneath(void) {
    int frames = SEC(4);
    float *in = buffer(frames), *hush = buffer(frames), *a = buffer(frames), *b = buffer(frames);
    for (int i = 0; i < 2 * frames; i++) in[i] = .5f;
    for (int u = 0; u < 3; u++) for (int half = 0; half < 2; half++) {
        fxparam_defaults();
        if (u < 2) g_fxp[FX_NOISE].p[1] = u;           /* 100 % is the default */
        Run r = { FX_NOISE, FX_NOISE, half ? .5f : 1, 0, 2, 124 };
        render(fx_init, fx_process, r, in, a, frames);
        render(fx_init, fx_process, r, hush, b, frames);
        float want = .5f * (1 - r.top * (1 - u * .5f)), step = 0;
        for (int i = 1; i < frames; i++) step = fmaxf(step, fabsf((a[2 * i] - b[2 * i]) - (a[2 * i - 2] - b[2 * i - 2])));
        int m = SEC(1.5f), e = SEC(3);
        CHECK(fabsf(a[2 * m] - b[2 * m] - want) < 1e-3f && fabsf(a[2 * m + 1] - b[2 * m + 1] - want) < 1e-3f,
              "noise: %d %% underneath, push %.1f: track at %.3f, not %.3f", u * 50, r.top, a[2 * m] - b[2 * m], want);
        CHECK(step < 2e-3f, "noise: %d %% underneath: a step of %.4f", u * 50, step);
        CHECK(a[2 * e] == .5f && rms(b, 1, 2) > .02f, "noise: %d %% underneath: after the release %.3f", u * 50, a[2 * e]);
    }
    fxparam_defaults();
    free(in); free(hush); free(a); free(b);
}

/* what NOISE adds to silence, with these settings */
static void hiss(int type, int width, float push, float *hush, float *out, int frames) {
    fxparam_defaults();
    g_fxp[FX_NOISE].p[2] = type; g_fxp[FX_NOISE].p[3] = width;
    render(fx_init, fx_process, (Run){ FX_NOISE, FX_NOISE, push, 0, 99, 124 }, hush, out, frames);
}

/* the types differ in pitch (counted in zero crossings), at every push, and
 * no one is much louder than another */
static void noise_types(void) {
    int frames = SEC(4);
    float *hush = buffer(frames), *out = buffer(frames);
    static const float PUSH[3] = { .25f, .5f, 1 };
    for (int k = 0; k < 3; k++) {
        float hz[4], db[4];
        for (int t = 0; t < 4; t++) {
            hiss(t, 0, PUSH[k], hush, out, frames);
            int n = 0;
            for (int i = SEC(1) + 1; i < frames; i++) n += (out[2 * i] < 0) != (out[2 * i - 2] < 0);
            hz[t] = n / 2.f / 3; db[t] = db_of(rms(out, 1, 4), 1);
        }
        printf("noise, push %.2f: white %.0f Hz %.1f dB, purple %.0f Hz %.1f dB, brown %.0f Hz %.1f dB, perlin %.0f Hz %.1f dB\n",
               PUSH[k], hz[0], db[0], hz[1], db[1], hz[2], db[2], hz[3], db[3]);
        CHECK(hz[1] > hz[0] && hz[0] > 2 * hz[3] && hz[3] > 0 && hz[0] > 4 * hz[2], "noise types: pitch at push %.2f", PUSH[k]);
        for (int t = 1; t < 4; t++) CHECK(fabsf(db[t] - db[0]) < 9, "noise type %d: %.1f dB, white %.1f dB", t, db[t], db[0]);
    }
    fxparam_defaults();
    free(hush); free(out);
}

/* 0 %: one noise on both sides; 100 %: two of their own. As loud at any width,
 * and never out of phase: it does not vanish in mono. */
static void noise_width(void) {
    int frames = SEC(4);
    float *hush = buffer(frames), *out = buffer(frames);
    for (int t = 0; t < 4; t++) {
        float flat = 0;
        for (int w = 0; w < 5; w++) {
            hiss(t, w, .5f, hush, out, frames);
            double ll = 0, rr = 0, lr = 0;
            for (int i = SEC(1); i < frames; i++) { ll += out[2 * i] * out[2 * i]; rr += out[2 * i + 1] * out[2 * i + 1]; lr += out[2 * i] * out[2 * i + 1]; }
            float c = (float)(lr / sqrt(ll * rr)), want = cosf(w * .25f * 1.5707963f), l = (float)sqrt(ll);
            if (!w) flat = l;
            CHECK(fabsf(c - want) < .12f, "noise type %d, width %d %%: likeness %.2f, not %.2f", t, w * 25, c, want);
            CHECK(fabsf(db_of(l, flat)) < 1.5f, "noise type %d, width %d %%: %.1f dB", t, w * 25, db_of(l, flat));
        }
    }
    fxparam_defaults();
    free(hush); free(out);
}

/* type and width changed while it sounds: no click */
static void noise_moves(float t, int *type, float *a, double *bpm) {
    (void)type; (void)a; (void)bpm;
    g_fxp[FX_NOISE].p[2] = t < 1 ? 2 : t < 2 ? 3 : 2;
    g_fxp[FX_NOISE].p[3] = t < 3 ? 0 : 4;
}
static void noise_settings_move(void) {
    int frames = SEC(4);
    float *hush = buffer(frames), *out = buffer(frames);
    fxparam_defaults();
    hook = noise_moves;
    render(fx_init, fx_process, (Run){ FX_NOISE, FX_NOISE, .3f, 0, 99, 124 }, hush, out, frames);
    hook = NULL;
    float calm = fmaxf(step_in(out, .3f, .95f), step_in(out, 1.1f, 1.95f)), most = 0;
    for (int k = 1; k < 4; k++) most = fmaxf(most, step_in(out, k - .02f, k + .05f));
    CHECK(most < 1.5f * calm, "noise: a change of type or width clicks: %.4f, steady %.4f", most, calm);
    fxparam_defaults();
    free(hush); free(out);
}

static void gate_open_time(void) {
    int frames = SEC(4);
    float *in = buffer(frames), *out = buffer(frames);
    for (int i = 0; i < 2 * frames; i++) in[i] = .5f;
    for (int v = 0; v < 3; v++) {
        fxparam_defaults();
        g_fxp[FX_GATE].p[1] = v;
        float want = fxparam_num(FX_GATE, 1);
        render(fx_init, fx_process, (Run){ FX_GATE, FX_GATE, 1, 0, 99, 124 }, in, out, frames);
        int open = 0;
        for (int i = SEC(1); i < frames; i++) if (out[2 * i] > .25f) open++;
        float share = (float)open / (frames - SEC(1));
        CHECK(fabsf(want - (v + 1) * .25f) < 1e-6f && fabsf(share - want) <= .05f,
              "gate: open time %.2f gives share %.3f", want, share);
    }
    fxparam_defaults();
    free(in); free(out);
}

static void division_of(void) {
    fxparam_defaults();
    CHECK(fx_division_of(FX_ECHO, .80f) == .125f, "division_of echo");
    CHECK(fx_division_of(FX_ROLL, .2f) == .5f && fx_division_of(FX_GATE, .9f) == .0625f, "division_of from the stick");
    g_fxp[FX_ROLL].p[0] = 4;
    CHECK(fx_division_of(FX_ROLL, .2f) == .0625f, "division_of roll 1/16");
    CHECK(fx_division_of(FX_GATE, .2f) == .5f, "division_of: roll's row does not move gate");
    g_fxp[FX_GATE].p[0] = 2;
    CHECK(fx_division_of(FX_GATE, .9f) == .25f, "division_of gate 1/4");
    CHECK(fx_division_of(FX_ECHO, .80f) == .125f, "division_of: echo stays on the stick");
    fxparam_defaults();
}

/* the last 12 % of the filters' travel fades to silence */
static void filter_cut(void) {
    int frames = SEC(2);
    float *in = music(frames, 124), *out = buffer(frames);
    for (int t = FX_LPF; t <= FX_HPF; t++) {
        float amount[2] = { .85f, 1 };
        for (int k = 0; k < 2; k++) {
            fxparam_defaults();
            render(fx_init, fx_process, (Run){ t, t, amount[k], 0, 99, 124 }, in, out, frames);
            float peak = 0;
            for (int i = 2 * SEC(.5); i < 2 * frames; i++) if (fabsf(out[i]) > peak) peak = fabsf(out[i]);
            /* the fade ends at a rounding remainder, not at exactly 0 */
            CHECK(k ? peak < 1e-5f : peak > .01f, "filter cut: %s at %.2f: peak %g", FX_NAMES[t], amount[k], peak);
        }
    }
    free(in); free(out);
}

int main(void) {
    same_sound();
    each_setting_is_heard();
    bounds();
    resonance();
    echo_rings_out(FX_ECHO);
    echo_rings_out(FX_OFF);
    echo_tail_follows("repeats raised", 60, 7, raise_repeats);
    echo_tail_follows("tempo dropped", 124, 13, drop_tempo);
    freeze_holds(1, 0);
    freeze_holds(1, 1);
    freeze_holds(.7f, 0);
    freeze_is_closed();
    freeze_fades(1);
    freeze_fades(.7f);
    freeze_of_silence();
    freeze_again();
    freeze_repeat_time();
    freeze_repeat_changed(1, 5);
    freeze_repeat_changed(5, 0);
    freeze_repeat_then(FX_ECHO);
    cloud_then_echo(FX_FREEZE, 99);
    cloud_is_gone(FX_FREEZE);
    for (int k = 1; k <= 2; k++) { freeze_glide_release(1, k); freeze_glide_release(.7f, k); }
    freeze_level_stays(1);
    freeze_level_stays(.7f);
    freeze_catches_once("released", let_go, 1);
    freeze_catches_once("released to a hover", to_hover, 1);
    freeze_catches_once("hovering from rest", hover, 1);
    freeze_catches_once("released, then a rise under 0.1", small_rise, 1);
    freeze_catches_once("released, then a rise under 0.1", small_rise, .7f);
    freeze_glide_again(1);
    freeze_glide_again(.7f);
    freeze_glide_again(.1f);
    freeze_eased_stays_off();
    freeze_later(1);
    freeze_later(.1f);
    roll_fixed_length(.2f);
    roll_fixed_length(1.0f);
    gate_open_time();
    noise_track_underneath();
    noise_types(); noise_width(); noise_settings_move();
    division_of();
    filter_cut();
    if (fails) { printf("fx_test: %d failed\n", fails); return 1; }
    printf("fx_test: passed\n");
    return 0;
}
