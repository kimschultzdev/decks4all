/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Stick effects and their settings (src/fx.c): with untouched settings the
 * sound is bit for bit the one of test/fx_reference.inc (src/fx.c of 1.6.3,
 * before the settings), and every setting can be heard. No SDL is linked.
 * FREEZE, SWELL and RESPONSE are new and have tests of their
 * own. render() plays the thread that makes the impulses (imp_serve). */
#include "../src/od2.h"
#include "../src/impulse.h"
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

/* the thread that makes the impulses: looks before every block, from
 * `serve_from` to `serve_until`, `serve_lag` blocks after a new want (-1: 1 to
 * 5 blocks, at random) */
static float serve_from, serve_until = 1e9f;
static int serve_lag, made;
static int block_size = BLOCK;

/* RESPONSE's sounds: the files that come with the app (run from the project's
 * folder), chosen by number */
static const char *const SOUND[4] = { "Spring.wav", "Metal Plate.wav", "Pipe.wav", "Tin Can.wav" };
static void sound(int k) { fxparam_choose(SOUND[k]); }
/* one look of that thread; as in impbank.c a key that is not the chosen file's is passed over */
static int serve(ImpPort *p) {
    char path[300];
    ImpKey k = imp_unpack(atomic_load(&p->want));
    if (k.type == FX_OBJECT && k.arg != fxparam_sound_key()) { imp_drop(p); return 0; }
    snprintf(path, sizeof path, "assets/impulses/%s", fxparam_file());
    return imp_serve(p, RATE, path, NULL);
}

/* called inside fx_process, after it has given away what it could (Makefile:
 * IMP_AFTER_GIVE): the other thread runs just then, once, if the slot still
 * holds an impulse of another type */
static int race_armed, alone;      /* alone: seen with i_next and no i_cur */
void fx_test_race(FxSlot *s);
void fx_test_race(FxSlot *s) {
    if (s->i_next && !s->i_cur) alone = 1;
    if (!race_armed || !s->i_cur || s->i_cur->key.type == s->type) return;
    race_armed = 0;
    made += serve(&s->imp);
}

static void free_slot(FxSlot *s) {
    fx_drop_impulses(s);                 /* the app's way, at its end */
    imp_item_free(atomic_exchange(&s->imp.ready, NULL));
    imp_item_free(atomic_exchange(&s->imp.done, NULL));
    free(s->eb); free(s->ro); free(s->rb);
}

static void render(Init init, Process process, Run r, const float *in, float *out, int frames) {
    static FxSlot s;
    init(&s, RATE);
    s.rng = 0x12345678u;                 /* the noise must not depend on an address */
    memcpy(out, in, sizeof(float) * 2 * (size_t)frames);
    catches = 0;
    int was = 0;
    uint64_t seen = 0;
    int wait = 0;
    uint32_t lag = 0x1a9u;
    made = 0;
    for (int i = 0; i < frames; i += block_size) {
        int n = frames - i < block_size ? frames - i : block_size;
        float t = (float)i / RATE;
        int held = t < r.release;
        float a = !held ? 0 : t < r.rise ? r.top * t / r.rise : r.top;
        int type = held ? r.type : r.after;
        double bpm = r.bpm;
        if (hook) hook(t, &type, &a, &bpm);
        uint64_t w = atomic_load(&s.imp.want);
        if (w != seen) {
            seen = w; lag ^= lag << 13; lag ^= lag >> 17; lag ^= lag << 5;
            wait = serve_lag < 0 ? 1 + (int)(lag % 5) : serve_lag;
        }
        if (wait > 0) wait--;
        else if (t >= serve_from && t < serve_until) made += serve(&s.imp);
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

/* ---- SWELL and RESPONSE ---------------------------------------------- */
#define PART ((float)CV_PART / RATE)

#define SCREEN (RATE / 60)    /* samples per screen frame of main.c */
static int glided;            /* the amounts glide to the hands' as in main.c continuous() */
static void (*deck_hook)(int i);             /* before every block */
static float unserved[2];     /* seconds until which slot k of deck A gets no impulse */
static float tempo_at;        /* from here on the decks play at tempo_then BPM */
static double tempo_then;
static void serve_all(void) {
    race_armed = 0; serve_from = 0; serve_until = 1e9f; serve_lag = 0; block_size = BLOCK; hook = NULL;
    glided = 0; deck_hook = NULL; unserved[0] = unserved[1] = tempo_at = 0; tempo_then = 0;
    fxparam_defaults();
}

/* a click on a beat: the loudest 5 ms of the effect lie one length later */
static void swell_on_the_beat(double bpm, int beats_row, double beats) {
    double beat = 60.0 / bpm, len = beats * beat;
    int click = SEC(3 * beat), frames = click + SEC(2), w = SEC(.005);
    float *in = buffer(frames), *out = buffer(frames);
    in[2 * click] = in[2 * click + 1] = .5f;
    serve_all();
    g_fxp[FX_SWELL].p[0] = beats_row;
    render(fx_init, fx_process, (Run){ FX_SWELL, FX_SWELL, .5f, 0, 99, bpm }, in, out, frames);
    double e = 0, best = 0;
    int at = 0;
    for (int i = click + 1; i < frames; i++) {
        float l = out[2 * i] - in[2 * i], r = out[2 * i + 1] - in[2 * i + 1];
        e += l * l + r * r;
        if (i - w > click) {
            float ol = out[2 * (i - w)], or_ = out[2 * (i - w) + 1];
            e -= ol * ol + or_ * or_;
        }
        if (e > best) { best = e; at = i - w / 2; }
    }
    double err = 1000 * ((double)(at - click) / RATE - len);
    printf("swell at %g BPM, %g beat(s) setting: peak %+.2f ms from %.4f s\n", bpm, fxparam_num(FX_SWELL, 0), err, len);
    CHECK(best > 0 && fabs(err) <= 5, "swell on the beat at %g BPM: %+.2f ms", bpm, err);
    serve_all();
    free(in); free(out);
}

/* how far a 200 Hz output bends from a smooth sine: the largest second
 * difference over what a sine of the channel's peak has (a jump is far above) */
static float bend(const float *p, float from, float to) {
    float worst = 0, w = (float)(2 * M_PI * 200 / RATE);
    for (int c = 0; c < 2; c++) {
        float peak = 0, d = 0;
        for (int i = SEC(from); i < SEC(to); i++) {
            peak = fmaxf(peak, fabsf(p[2 * i + c]));
            d = fmaxf(d, fabsf(p[2 * i + 2 + c] - 2 * p[2 * i + c] + p[2 * i - 2 + c]));
        }
        worst = fmaxf(worst, d / (w * w * peak));
    }
    return worst;
}

/* the tempo moves after the impulse is made, by so much that the length
 * changes by `ms`: under 2 ms the old one stays, and its loudest 5 ms are
 * still within 5 ms of the new beat */
static double bpm_from, bpm_to;
static void tempo_step(float t, int *type, float *a, double *bpm) {
    (void)type; (void)a;
    *bpm = t < .5f ? bpm_from : bpm_to;
}
static void swell_off_tempo(double bpm, int beats_row, double beats, double ms) {
    double len = beats * 60.0 / bpm + ms / 1000;
    int click = SEC(1.5f), frames = click + SEC(1.5f), w = SEC(.005);
    float *in = buffer(frames), *out = buffer(frames);
    in[2 * click] = in[2 * click + 1] = .5f;
    serve_all();
    g_fxp[FX_SWELL].p[0] = beats_row;
    bpm_from = bpm; bpm_to = beats * 60.0 / len; hook = tempo_step;
    render(fx_init, fx_process, (Run){ FX_SWELL, FX_SWELL, .5f, 0, 99, bpm }, in, out, frames);
    if (fabs(ms) > 2) {
        CHECK(made == 2, "swell %g BPM, %+.1f ms: %d impulses, not a new one", bpm, ms, made);
    } else {
        double e = 0, best = 0;
        int at = 0;
        for (int i = click + 1; i < frames; i++) {
            float l = out[2 * i] - in[2 * i], r = out[2 * i + 1] - in[2 * i + 1];
            e += l * l + r * r;
            if (i - w > click) {
                float ol = out[2 * (i - w)], or_ = out[2 * (i - w) + 1];
                e -= ol * ol + or_ * or_;
            }
            if (e > best) { best = e; at = i - w / 2; }
        }
        double err = 1000 * ((double)(at - click) / RATE - len);
        printf("swell from %g BPM, %g beat(s), length %+.1f ms: peak %+.2f ms from the beat\n", bpm, beats, ms, err);
        CHECK(made == 1, "swell %g BPM, %+.1f ms: %d impulses", bpm, ms, made);
        CHECK(best > 0 && fabs(err) <= 5, "swell %g BPM, %+.1f ms: %+.2f ms from the beat", bpm, ms, err);
    }
    serve_all();
    free(in); free(out);
}

/* the tempo moving while SWELL is held: no click, and no pile-up of impulses.
 * Noise by the largest step. A sine, whose level differs from one length to
 * the next, by how smooth it stays: the straight cross-fade of two sines has
 * corners at its ends, at most 2 * peak / (2 * CV_PART) on top of the sine */
static void slide(float t, int *type, float *a, double *bpm) {
    (void)type; (void)a;
    *bpm = t < 2 ? 120 : t < 6 ? 120 + 1.5 * (t - 2) : 126;
}
static void swell_tempo_slides(int tone) {
    int frames = SEC(8);
    float *in = tone ? buffer(frames) : noise(frames, .25f, 0), *a = buffer(frames), *b = buffer(frames);
    if (tone) sine(in, 0, frames, 200, .25f);
    serve_all();
    g_fxp[FX_SWELL].p[1] = 0;                         /* the effect alone */
    Run r = { FX_SWELL, FX_SWELL, 1, 0, 99, 120 };
    render(fx_init, fx_process, r, in, a, frames);
    hook = slide;
    render(fx_init, fx_process, r, in, b, frames);
    float steady = tone ? bend(a, 1.5f, 7.5f) : step_in(a, 1.5f, 7.5f);
    float moved = tone ? bend(b, 1.5f, 7.5f) : step_in(b, 1.5f, 7.5f);
    const char *what = tone ? "200 Hz, bend" : "noise, step";
    printf("swell tempo slide (%s): %.4f, steady %.4f (%.2f x), %d impulses\n", what, moved, steady, moved / steady, made);
    float w = (float)(2 * M_PI * 200 / RATE);
    float most = tone ? steady + 2 / (2 * CV_PART * w * w) : 1.5f * steady;
    CHECK(moved <= most, "swell tempo slide (%s): %.4f, steady %.4f, at most %.4f", what, moved, steady, most);
    CHECK(made >= 5 && made <= 13, "swell tempo slide: %d impulses for 5 %% of tempo", made);
    CHECK(differ(a, b, 4, 8), "swell tempo slide: the length did not follow");
    serve_all();
    free(in); free(a); free(b);
}

static void object_sounds_differ(void) {
    int frames = SEC(3);
    float *in = noise(frames, .25f, 0), *out[4];
    for (int k = 0; k < 4; k++) {
        out[k] = buffer(frames);
        serve_all();
        sound(k);
        render(fx_init, fx_process, (Run){ FX_OBJECT, FX_OBJECT, 1, 0, 99, 124 }, in, out[k], frames);
        CHECK(rms(out[k], 1.5f, 3) > .02f, "object %d: silent", k);
        for (int j = 0; j < k; j++) {
            double e = 0;
            for (int i = 2 * SEC(1.5f); i < 2 * frames; i++) e += (out[k][i] - out[j][i]) * (out[k][i] - out[j][i]);
            float d = (float)sqrt(e / (2 * (frames - SEC(1.5f))));
            CHECK(d > .3f * rms(out[k], 1.5f, 3), "object sounds %d and %d are alike", j, k);
        }
    }
    serve_all();
    for (int k = 0; k < 4; k++) free(out[k]);
    free(in);
}

/* the track: full up to half, then down to Track underneath. A click comes
 * through at once; the effect follows a part later */
static void stick_law(int type) {
    int frames = SEC(3), click = SEC(1.5f);
    float *in = buffer(frames), *out = buffer(frames);
    in[2 * click] = .5f; in[2 * click + 1] = -.25f;    /* mono .125: not silent */
    float wet[4];
    for (int u = 0; u < 3; u++)
        for (int k = 0; k < 4; k++) {
            float a = .25f * (k + 1), under = .5f * u;
            serve_all();
            g_fxp[type].p[1] = u;
            CHECK(fxparam_num(type, 1) == under, "stick law: underneath row");
            render(fx_init, fx_process, (Run){ type, type, a, 0, 99, 124 }, in, out, frames);
            float dry = out[2 * click] / in[2 * click], want = 1 - fmaxf(0, 2 * a - 1) * (1 - under);
            CHECK(fabsf(dry - want) <= .01f * want + 1e-6f, "stick law: %s at %.2f, under %g: dry %.4f, not %.4f",
                  FX_NAMES[type], a, under, dry, want);
            wet[k] = rms(out, 1.5f + PART, 2.5f);
            float in_to = fminf(1, 2 * a);
            CHECK(wet[0] > 0 && fabsf(wet[k] / wet[0] - in_to / .5f) <= .02f * in_to / .5f,
                  "stick law: %s at %.2f: effect %.3f x that at .25", FX_NAMES[type], a, wet[k] / wet[0]);
        }
    serve_all();
    free(in); free(out);
}

static void not_ready_passes(int type) {
    int frames = SEC(3);
    float *in = noise(frames, .25f, 0), *out = buffer(frames);
    serve_all();
    serve_from = 1e9f;
    render(fx_init, fx_process, (Run){ type, type, 1, .5f, 2, 124 }, in, out, frames);
    CHECK(!differ(out, in, 0, 3), "%s never ready: %d samples changed", FX_NAMES[type], differ(out, in, 0, 3));
    /* ready in the middle of a push */
    memset(in, 0, sizeof(float) * 2 * (size_t)frames);
    sine(in, 0, frames, 200, .25f);
    serve_from = 1.5f;
    g_fxp[type].p[1] = 0;
    render(fx_init, fx_process, (Run){ type, type, 1, 0, 99, 124 }, in, out, frames);
    CHECK(!differ(out, in, 0, 1.49f), "%s not yet ready: the track is changed", FX_NAMES[type]);
    CHECK(differ(out, in, 1.6f, 3), "%s: did not come in when ready", FX_NAMES[type]);
    float dry = step_in(in, 0, 1), later = step_in(out, 2.6f, 2.99f), at = step_in(out, 1.45f, 2.5f);
    printf("%s ready mid-push: largest step %.4f, track %.4f, effect %.4f\n", FX_NAMES[type], at, dry, later);
    CHECK(at <= 1.5f * fmaxf(dry, later), "%s ready mid-push: click %.4f", FX_NAMES[type], at);
    serve_all();
    free(in); free(out);
}

static void cycle_types(float t, int *type, float *a, double *bpm) {
    static const int T[4] = { FX_SWELL, FX_OBJECT, FX_ECHO, FX_OBJECT };
    (void)bpm; (void)a;
    *type = T[(int)(t * 10) % 4];
}
static void type_changes_midway(void) {
    int frames = SEC(6);
    float *in = noise(frames, .25f, 0), *out = buffer(frames);
    serve_all();
    serve_lag = -1;
    hook = cycle_types;
    render(fx_init, fx_process, (Run){ FX_SWELL, FX_SWELL, 1, 0, 99, 124 }, in, out, frames);
    float peak = 0;
    int finite = 1;
    for (int i = 0; i < 2 * frames; i++) {
        if (!isfinite(out[i])) finite = 0;
        else if (fabsf(out[i]) > peak) peak = fabsf(out[i]);
    }
    printf("type changes every 100 ms: %d impulses made, peak %.3f, %d left\n", made, peak, imp_live());
    CHECK(finite && peak < 4 * .25f, "type changes: peak %g, finite %d", peak, finite);
    CHECK(made >= 30, "type changes: only %d impulses (the effect does not come back)", made);
    CHECK(!imp_live(), "type changes: %d impulses not freed", imp_live());
    serve_all();
    free(in); free(out);
}

/* another type in the middle of a cross-fade: two impulses have to go, one
 * after the other, and the second waits while nobody empties `done` */
static float back_at;                     /* when RESPONSE is chosen again */
static void leave_mid_fade(float t, int *type, float *a, double *bpm) {
    (void)bpm; (void)a;
    int block = (int)(t * RATE / BLOCK + .5f);
    sound(block < 86 ? 0 : 2);         /* served and taken in 87 */
    *type = block < 88 || t >= back_at ? FX_OBJECT : FX_ECHO;
    serve_from = block >= 88 && t < 2 ? 1e9f : 0;
}
static void type_change_mid_fade(float back) {
    int frames = SEC(4);
    float *in = noise(frames, .25f, 0), *out = buffer(frames);
    serve_all();
    back_at = back;
    hook = leave_mid_fade;
    render(fx_init, fx_process, (Run){ FX_OBJECT, FX_OBJECT, 1, 0, 99, 124 }, in, out, frames);
    CHECK(made >= 2 && differ(out, in, 3.5f, 4), "type change mid-fade (back at %.2f s): the effect is gone", back);
    CHECK(!imp_live(), "type change mid-fade (back at %.2f s): %d impulses lost", back, imp_live());
    serve_all();
    free(in); free(out);
}

/* the other type is chosen and nobody makes its impulse: the old one is silent */
static void to_swell(float t, int *type, float *a, double *bpm) {
    (void)bpm; (void)a;
    *type = t < 2 ? FX_OBJECT : FX_SWELL;
}
static void wrong_type_never_sounds(void) {
    int frames = SEC(4);
    float *in = noise(frames, .25f, 0), *out = buffer(frames);
    serve_all();
    serve_until = 1;
    hook = to_swell;
    render(fx_init, fx_process, (Run){ FX_OBJECT, FX_OBJECT, 1, 0, 99, 124 }, in, out, frames);
    CHECK(differ(out, in, 1, 2), "wrong type: RESPONSE never sounded");
    CHECK(!differ(out, in, 2.05f, 4), "wrong type: the old impulse sounds as SWELL");
    CHECK(!imp_live(), "wrong type: %d impulses not freed", imp_live());
    serve_all();
    free(in); free(out);
}

/* noise, released at 16 blocks of 4096, then silence, then noise again */
static void tail_ends(int type) {
    float release = 65536.f / RATE, again = 4;
    int frames = SEC(5);
    float *in = noise(frames, .25f, 0), *out = buffer(frames), *big = buffer(frames);
    silence(in, 65536, SEC(again));
    serve_all();
    float len = type == FX_SWELL ? 60.f / 124 : 1;
    float end = release + len + 3 * PART + .03f;
    Run r = { type, type, 1, 0, release, 124 };
    render(fx_init, fx_process, r, in, out, frames);
    CHECK(rms(out, release + .03f, release + .6f * len) > 1e-3f, "%s: no tail", FX_NAMES[type]);
    float left = 0;
    for (int i = 2 * SEC(end); i < 2 * SEC(again); i++) left += fabsf(out[i]);
    CHECK(left == 0, "%s: not exact zero after the tail (%g)", FX_NAMES[type], left);
    CHECK(!differ(out, in, again, 5), "%s at rest: the track is changed", FX_NAMES[type]);
    float last = 0;                                   /* the tail is at its end when it is cut */
    int stop = 0;
    for (int i = 65536; i < SEC(again); i++) if (out[2 * i] != 0) stop = i;
    for (int i = stop - 8; i <= stop; i++) last = fmaxf(last, fabsf(out[2 * i]));   /* inside the 2 ms close */
    printf("%s tail: ends %.3f s after the release, last samples %.1e\n", FX_NAMES[type],
           (float)stop / RATE - release, last);
    CHECK(last < 1e-3f, "%s: the tail is cut off at %g", FX_NAMES[type], last);
    block_size = 4096;
    render(fx_init, fx_process, r, in, big, frames);
    float worst = 0;                      /* after the first block, when it has come in */
    for (int i = 2 * SEC(1.2f); i < 2 * SEC(again); i++) worst = fmaxf(worst, fabsf(big[i] - out[i]));
    CHECK(worst < 1e-5f, "%s: blocks of 4096 change the tail by %g", FX_NAMES[type], worst);
    serve_all();
    free(in); free(out); free(big);
}

/* a new push during the tail goes on with what is there */
static float again_at;
static void push_in_tail(float t, int *type, float *a, double *bpm) {
    (void)type; (void)bpm;
    *a = t < 1 || t >= again_at ? 1 : 0;
}
static void tail_goes_on(void) {
    int frames = SEC(3);
    float *in = noise(frames, .25f, 0), *a = buffer(frames), *b = buffer(frames);
    silence(in, SEC(1), frames);
    serve_all();
    Run r = { FX_OBJECT, FX_OBJECT, 1, 0, 99, 124 };
    hook = push_in_tail;
    again_at = 99;
    render(fx_init, fx_process, r, in, a, frames);
    again_at = 1.2f;
    render(fx_init, fx_process, r, in, b, frames);
    CHECK(rms(a, 1.3f, 1.8f) > 1e-3f, "tail goes on: no tail");
    CHECK(!differ(a, b, 1, 1.9f), "a push during the tail changes it (%d samples)", differ(a, b, 1, 1.9f));
    serve_all();
    free(in); free(a); free(b);
}

/* another sound while held: a cross-fade, then exactly the new one */
static void to_pipe(float t, int *type, float *a, double *bpm) {
    (void)type; (void)bpm; (void)a;
    sound(t < 2 ? 0 : 2);
}
static void sound_changes_while_held(void) {
    int frames = SEC(5);
    float *in = buffer(frames), *a = buffer(frames), *b = buffer(frames);
    sine(in, 0, frames, 220, .25f);
    serve_all();
    Run r = { FX_OBJECT, FX_OBJECT, 1, 0, 99, 124 };
    hook = to_pipe;
    render(fx_init, fx_process, r, in, a, frames);
    CHECK(made == 2, "sound changed: %d impulses", made);
    hook = NULL;
    sound(2);
    render(fx_init, fx_process, r, in, b, frames);
    float before = step_in(a, 1.5f, 1.99f), after = step_in(a, 3.5f, 4.5f), at = step_in(a, 1.99f, 2.5f);
    float worst = 0;
    for (int i = 2 * SEC(3.5f); i < 2 * frames; i++) worst = fmaxf(worst, fabsf(a[i] - b[i]));
    printf("sound changed while held: largest step %.4f, before %.4f, after %.4f\n", at, before, after);
    CHECK(at <= 1.5f * fmaxf(before, after), "sound changed: click %.4f", at);
    CHECK(worst < 1e-4f, "sound changed: not the new sound (%g)", worst);
    serve_all();
    free(in); free(a); free(b);
}

/* the file cannot be played: the effect closes and the track passes unchanged,
 * and the next good file does not begin with the old one's sound */
static void lose_the_file(float t, int *type, float *a, double *bpm) {
    (void)type; (void)bpm; (void)a;
    sound(t < 1 ? 0 : t < 3 ? 1 : 2);
    fxparam_file_state(t >= 1 && t < 3);
}
static void only_late(float t, int *type, float *a, double *bpm) {
    lose_the_file(t < 1 ? 1 : t, type, a, bpm);
}
static void no_sound(void) {
    int frames = SEC(5);
    float *in = buffer(frames), *a = buffer(frames), *b = buffer(frames);
    sine(in, 0, frames, 220, .25f);
    serve_all();
    Run r = { FX_OBJECT, FX_OBJECT, 1, 0, 99, 124 };
    hook = lose_the_file;
    render(fx_init, fx_process, r, in, a, frames);
    CHECK(differ(a, in, .5f, 1), "no sound: the first file was not heard");
    CHECK(!differ(a, in, 2.3f, 3), "no sound: the track is changed (%d samples)", differ(a, in, 2.3f, 3));
    float most = 1.5f * fmaxf(step_in(in, 0, 1), step_in(a, .5f, .99f)), at = step_in(a, .99f, 2.3f);
    CHECK(at <= most, "no sound: click %.4f, at most %.4f", at, most);
    CHECK(differ(a, in, 3.2f, 4), "no sound: the next good file is not heard");
    hook = only_late;
    render(fx_init, fx_process, r, in, b, frames);
    CHECK(!differ(b, in, 0, 3) && !differ(a, b, 3, 5), "no sound: the old file is heard again (%d samples)", differ(a, b, 3, 5));
    CHECK(!imp_live(), "no sound: %d impulses not freed", imp_live());
    /* nothing chosen at all */
    hook = NULL;
    fxparam_files(NULL, 0); fxparam_choose("");
    render(fx_init, fx_process, r, in, b, frames);
    CHECK(!differ(b, in, 0, 5) && !made, "no sound: without files the track is changed");
    fxparam_files(SOUND, 4);
    serve_all();
    free(in); free(a); free(b);
}

/* the engine hands over pieces of any length */
static void any_block_size(int type) {
    static const int SIZE[3] = { 37, 1000, 4096 };
    int frames = SEC(3);
    float *in = noise(frames, .25f, 0), *a = buffer(frames), *b = buffer(frames);
    serve_all();
    Run r = { type, type, 1, 0, 99, 124 };
    render(fx_init, fx_process, r, in, a, frames);
    for (int k = 0; k < 3; k++) {
        block_size = SIZE[k];
        render(fx_init, fx_process, r, in, b, frames);
        float worst = 0;
        for (int i = 2 * SEC(1.5f); i < 2 * frames; i++) worst = fmaxf(worst, fabsf(a[i] - b[i]));
        CHECK(worst < 1e-5f, "%s in pieces of %d: differs by %g", FX_NAMES[type], SIZE[k], worst);
    }
    serve_all();
    free(in); free(a); free(b);
}

/* RESPONSE to SWELL while `done` is still full, and the other thread empties it
 * and hands over SWELL's impulse in the middle of that call */
static int stale_block;
static void race_at(float t, int *type, float *a, double *bpm) {
    (void)bpm; (void)a;
    int block = (int)(t * RATE / BLOCK + .5f);
    sound(block < 86 ? 0 : 2);         /* the old one stays in `done` ... */
    serve_from = block >= 88 && block < 200 ? 1e9f : 0; /* ... as nobody empties it */
    *type = block < stale_block ? FX_OBJECT : FX_SWELL;
    if (block == stale_block) race_armed = 1;
}
static void late_hand_over(void) {
    int frames = SEC(5);
    float *in = noise(frames, .25f, 0), *out = buffer(frames);
    serve_all();
    stale_block = 172;
    alone = 0;
    hook = race_at;
    render(fx_init, fx_process, (Run){ FX_OBJECT, FX_OBJECT, 1, 0, 99, 124 }, in, out, frames);
    CHECK(!race_armed, "late hand-over: the race was not run");
    CHECK(!alone, "late hand-over: the new impulse was taken before the old type's had left");
    CHECK(differ(out, in, 3, 5), "late hand-over: SWELL stays silent while held");
    CHECK(!imp_live(), "late hand-over: %d impulses not freed", imp_live());
    serve_all();
    free(in); free(out);
}

/* a slot left with only i_next (no way there any more) plays it; a cross-fade
 * the convolver had begun towards it is dropped, without a step */
static void next_without_current(int mid_fade) {
    static FxSlot s;
    fx_init(&s, RATE);
    serve_all();
    int blocks = 260, leave = 88;
    float *in = buffer(blocks * BLOCK), *out = buffer(blocks * BLOCK);
    sine(in, 0, blocks * BLOCK, 220, .25f);
    memcpy(out, in, sizeof(float) * 2 * (size_t)(blocks * BLOCK));
    for (int b = 0; b < blocks; b++) {
        if (mid_fade && b == 86) sound(2);
        serve(&s.imp);
        if (b == leave) {
            if (mid_fade) {
                CHECK(s.i_cur && s.i_next, "next without current: no cross-fade at block %d", b);
                imp_item_free(s.i_cur);
            } else s.i_next = s.i_cur;
            s.i_cur = NULL;
        }
        fx_process(&s, FX_OBJECT, 1, out + 2 * b * BLOCK, BLOCK, 124, 0, RATE);
    }
    float end = (float)(blocks * BLOCK) / RATE;
    CHECK(s.i_cur && !s.i_next, "next without current%s: not taken over", mid_fade ? " mid-fade" : "");
    CHECK(differ(out, in, end - 1, end), "next without current%s: silent", mid_fade ? " mid-fade" : "");
    if (!mid_fade) {                                   /* coming back, not jumping in */
        float at = step_in(out, (float)(leave + 2) * BLOCK / RATE, end - .1f), later = step_in(out, end - 1, end - .1f);
        CHECK(at <= 1.5f * later, "next without current: click %.4f, steady %.4f", at, later);
    }
    free_slot(&s);
    serve_all();
    free(in); free(out);
}

/* gestures for the two tests below: held until off_at, again from on_at;
 * RESPONSE's sound changes from `sound0` to `sound1` at swap_at */
static float off_at, on_at, swap_at;
static int sound0, sound1;
static void gesture(float t, int *type, float *a, double *bpm) {
    (void)bpm; (void)type;
    sound(t < swap_at ? sound0 : sound1);
    *a = t < off_at || t >= on_at ? .5f : 0;           /* the track stays full */
}
static void render_gesture(int from, int to, const float *in, float *out, int frames) {
    sound0 = from; sound1 = to;
    hook = gesture;
    render(fx_init, fx_process, (Run){ FX_OBJECT, FX_OBJECT, .5f, 0, 99, 124 }, in, out, frames);
    hook = NULL;
}
#define AT_BLOCK(b) ((float)(b) * BLOCK / RATE)
/* the change at swap_at with the stick released at off_at, then silent input:
 * the tail alone, no step above what either sound does, then exact zero */
static void changed_in_tail(const char *what, float off, float swap) {
    int frames = SEC(3.5f);
    float *in = buffer(frames), *a = buffer(frames), *b = buffer(frames), *c = buffer(frames);
    serve_all();
    off_at = off; on_at = 99; swap_at = swap;
    sine(in, 0, (int)(off * RATE + .5f), 220, .25f);
    render_gesture(0, 0, in, a, frames);
    render_gesture(2, 2, in, b, frames);
    render_gesture(0, 2, in, c, frames);
    float end = off + 1 + 3 * PART + .03f, from = off + .03f;
    float most = 1.5f * fmaxf(step_in(a, from, end), step_in(b, from, end)), at = step_in(c, from, end);
    printf("%s: largest step in the tail %.4f, at most %.4f\n", what, at, most);
    CHECK(made == 2 && differ(c, a, from, end), "%s: the sound did not change", what);
    CHECK(at <= most, "%s: click %.4f, at most %.4f", what, at, most);
    float left = 0;
    for (int i = 2 * SEC(end); i < 2 * frames; i++) left += fabsf(c[i]);
    CHECK(left == 0, "%s: not exact zero after the tail (%g)", what, left);
    CHECK(!imp_live(), "%s: %d impulses not freed", what, imp_live());
    serve_all();
    free(in); free(a); free(b); free(c);
}

/* a new sound chosen while the slot is at rest: at the next push it is there
 * from the first sample, with nothing of the old one */
static void changed_at_rest(void) {
    int frames = SEC(5);
    float *in = buffer(frames), *b = buffer(frames), *c = buffer(frames);
    sine(in, 0, frames, 220, .25f);
    serve_all();
    off_at = 1; on_at = 3; swap_at = 2.5f;
    render_gesture(2, 2, in, b, frames);
    render_gesture(0, 2, in, c, frames);
    CHECK(made == 2, "changed at rest: %d impulses", made);
    CHECK(!differ(c, in, 2.2f, 3), "changed at rest: the track is changed at rest");
    CHECK(!differ(c, b, 3, 5), "changed at rest: not the new sound at once (%d samples)", differ(c, b, 3, 5));
    float most = 1.5f * fmaxf(step_in(b, 3.5f, 5 - .01f), step_in(in, 0, 1)), at = step_in(c, 2.9f, 3.5f);
    printf("changed at rest: largest step at the next push %.4f, at most %.4f\n", at, most);
    CHECK(at <= most, "changed at rest: click %.4f", at);
    serve_all();
    free(in); free(b); free(c);
}

static void impulse_effects(void) {
    swell_on_the_beat(80, 1, 1);
    swell_on_the_beat(120, 1, 1);
    swell_on_the_beat(174, 1, 1);
    swell_on_the_beat(100, 2, 1);                     /* 2 beats are 1.2 s: halved */
    for (int side = -1; side <= 1; side += 2)
        for (int far = 0; far < 2; far++) {
            double ms = side * (far ? 2.1 : 1.9);
            swell_off_tempo(80, 1, 1, ms);
            swell_off_tempo(120, 1, 1, ms);
            swell_off_tempo(174, 1, 1, ms);
            swell_off_tempo(121, 2, 2, ms);
        }
    swell_tempo_slides(0);
    swell_tempo_slides(1);
    object_sounds_differ();
    for (int t = FX_SWELL; t <= FX_OBJECT; t++) {
        if (!fx_exists(t)) continue;
        stick_law(t);
        not_ready_passes(t);
        tail_ends(t);
        any_block_size(t);
    }
    type_changes_midway();
    type_change_mid_fade(1.05f);          /* before `done` is emptied again */
    type_change_mid_fade(3);
    wrong_type_never_sounds();
    tail_goes_on();
    sound_changes_while_held();
    no_sound();
    late_hand_over();
    next_without_current(0);
    next_without_current(1);
    changed_in_tail("released mid cross-fade", AT_BLOCK(88), AT_BLOCK(86));
    changed_in_tail("changed while the tail rings", 1, 1.3f);
    changed_at_rest();
}

/* ---- one impulse effect per deck ------------------------------------------ */
/* one slot's gesture: full stick in [on, off) and [on2, off2) seconds; from
 * `at` (if set) the effect `then` is chosen */
typedef struct { int type; float on, off, on2, off2; int then; float at; } Hand;

static FxSlot decks[2][2];
static unsigned char *ran;    /* per frame: bit k set, slot k of deck A calculated;
                               * TURN set, DOWN of deck A has the turn */
static unsigned ran_now;
static int live_before_end;
#define TURN 4
void fx_test_run(FxSlot *s);
void fx_test_run(FxSlot *s) {
    if (s == &decks[0][0]) ran_now |= 1;
    if (s == &decks[0][1]) ran_now |= 2;
}

static void hands(const Hand h[2], int i, int type[2], float amt[2]) {
    for (int k = 0; k < 2; k++) {
        type[k] = h[k].at > 0 && i >= SEC(h[k].at) ? h[k].then : h[k].type;
        amt[k] = (i >= SEC(h[k].on) && i < SEC(h[k].off)) || (i >= SEC(h[k].on2) && i < SEC(h[k].off2));
    }
}

/* the engine's way with `ndecks` decks, each on its own buffer; without `rule`
 * the slots are processed as they were before fx_one_impulse. A block ends
 * where a hand moves, so every block size sees the same gestures. */
static void play_decks(const Hand h[][2], int ndecks, int rule, const float *in, float *const *out, int frames) {
    free(ran);
    ran = calloc((size_t)frames, 1);
    assert(ran);
    for (int d = 0; d < ndecks; d++) {
        for (int k = 0; k < 2; k++) { fx_init(&decks[d][k], RATE); decks[d][k].rng = 0x12345678u; }
        memcpy(out[d], in, sizeof(float) * 2 * (size_t)frames);
    }
    made = 0;
    float g[2][2] = { { 0 } };
    for (int i = 0, n; i < frames; i += n) {
        for (n = 1; n < block_size && i + n < frames; n++) {
            if ((glided && (i + n) % SCREEN == 0) || i + n == SEC(unserved[0])) break;
            int moved = 0;
            for (int d = 0; d < ndecks; d++) {
                int t0[2], t1[2];
                float a0[2], a1[2];
                hands(h[d], i, t0, a0); hands(h[d], i + n, t1, a1);
                moved |= t0[0] != t1[0] || t0[1] != t1[1] || a0[0] != a1[0] || a0[1] != a1[1];
            }
            if (moved) break;
        }
        double bpm = tempo_then > 0 && i >= SEC(tempo_at) ? tempo_then : 124;
        if (deck_hook) deck_hook(i);
        for (int d = 0; d < ndecks; d++) {
            int type[2];
            float amt[2];
            hands(h[d], i, type, amt);
            for (int k = 0; k < 2 && glided; k++) {
                if (i % SCREEN == 0) {
                    g[d][k] += (amt[k] - g[d][k]) * (18.f / 60);
                    if (g[d][k] < .002f) g[d][k] = 0;
                }
                amt[k] = g[d][k];
            }
            for (int k = 0; k < 2; k++)
                if (d || i >= SEC(unserved[k])) made += serve(&decks[d][k].imp);
            if (rule) fx_one_impulse(decks[d], type, amt);
            ran_now = 0;
            for (int k = 0; k < 2; k++)
                fx_process(&decks[d][k], type[k], amt[k], out[d] + 2 * i, n, bpm, i * bpm / 60.0 / RATE, RATE);
            if (d == 0) memset(ran + i, (int)ran_now | (decks[0][0].i_wait ? TURN : 0), (size_t)n);
        }
    }
    live_before_end = imp_live();
    for (int d = 0; d < ndecks; d++) for (int k = 0; k < 2; k++) free_slot(&decks[d][k]);
}
static void play(const Hand h[2], int rule, const float *in, float *out, int frames) {
    play_decks((const Hand (*)[2])h, 1, rule, in, &out, frames);
}

/* frames in [from, to) seconds in which all the slots of `bits` calculated */
static int calc(int bits, float from, float to) {
    int n = 0;
    for (int i = SEC(from); i < SEC(to); i++) if ((ran[i] & bits) == bits) n++;
    return n;
}
static float apart(const float *a, const float *b, float from, float to) {
    float worst = 0;
    for (int i = 2 * SEC(from); i < 2 * SEC(to); i++) worst = fmaxf(worst, fabsf(a[i] - b[i]));
    return worst;
}
static float imp_len(int type) { return type == FX_SWELL ? 60.f / 124 : 1; }
#define CHANGE .05f           /* seconds a change may take */
#define UP   1
#define DOWN 2

/* UP locked from 0.5 s, DOWN pushed from 1.5 s to 3 s: DOWN alone, then UP
 * again. The waiting slot does not calculate, and keeps its impulse. */
static void one_impulse_per_deck(int up, int down) {
    int frames = SEC(5);
    float *in = noise(frames, .25f, 0), *out = buffer(frames), *ref = buffer(frames);
    const char *u = FX_NAMES[up], *d = FX_NAMES[down];
    serve_all();
    Hand h[2] = { { up, .5f, 99 }, { down, 1.5f, 3 } };
    play(h, 1, in, out, frames);
    int both = calc(UP | DOWN, 0, 5), change = calc(UP | DOWN, 1.5f, 1.5f + CHANGE) + calc(UP | DOWN, 3, 3 + CHANGE);
    CHECK(both == change, "one impulse, %s + %s: both calculate for %d frames outside the changes", u, d, both - change);
    CHECK(!calc(UP, 1.5f + CHANGE, 3) && calc(DOWN, 1.6f, 2.9f) > SEC(1.2f), "one impulse, %s + %s: UP does not wait", u, d);
    CHECK(calc(UP, 3.1f, 5) > SEC(1.8f) && !calc(DOWN, 3 + CHANGE, 5), "one impulse, %s + %s: UP does not come back", u, d);
    CHECK(made == 2 && live_before_end == 2 && !imp_live(),
          "one impulse, %s + %s: %d impulses made, %d held, %d left", u, d, made, live_before_end, imp_live());
    /* what is heard is the newest alone, once the input before the change has
     * left its impulse */
    Hand alone[2] = { { up, 0, 0 }, { down, 1.5f, 3 } };
    play(alone, 1, in, ref, frames);
    float from = 1.5f + CHANGE + imp_len(down) + 3 * PART;
    CHECK(from < 3 && apart(out, ref, from, 3) < 1e-5f, "one impulse, %s + %s: not %s alone (%g)", u, d, d, apart(out, ref, from, 3));
    Hand locked[2] = { { up, .5f, 99 }, { down, 0, 0 } };
    play(locked, 1, in, ref, frames);
    from = 3 + CHANGE + imp_len(up) + 3 * PART;
    CHECK(apart(out, ref, from, 5) < 1e-4f, "one impulse, %s + %s: not %s again (%g)", u, d, u, apart(out, ref, from, 5));
    serve_all();
    free(in); free(out); free(ref);
}

static void other_deck(void) {
    int frames = SEC(3);
    float *in = noise(frames, .25f, 0), *a = buffer(frames), *b = buffer(frames), *ref = buffer(frames);
    float *both[2] = { a, b };
    const Hand h[2][2] = { { { FX_OBJECT, .5f, 99 }, { FX_SWELL, 1.5f, 2.5f } },
                           { { FX_OBJECT, .5f, 99 }, { FX_OFF, 0, 0 } } };
    serve_all();
    play_decks(h, 2, 1, in, both, frames);
    play(h[1], 0, in, ref, frames);
    CHECK(!memcmp(b, ref, sizeof(float) * 2 * (size_t)frames), "other deck: changed by the first one's push");
    serve_all();
    free(in); free(a); free(b); free(ref);
}

/* a tail that rings is closed as well when the other slot is pushed, and so is
 * the newest one's when a locked slot comes back */
static void tails_close(void) {
    int frames = SEC(4);
    float *in = noise(frames, .25f, 0), *out = buffer(frames);
    serve_all();
    silence(in, SEC(1.5f), frames);
    /* DOWN released, then UP: UP gets silence, so all that is left is DOWN's */
    Hand down_then_up[2] = { { FX_SWELL, 1.7f, 3 }, { FX_OBJECT, .5f, 1.5f } };
    play(down_then_up, 1, in, out, frames);
    CHECK(rms(out, 1.6f, 1.69f) > 1e-3f, "tail before the push: none");
    CHECK(!calc(DOWN, 1.7f + CHANGE, 4) && apart(out, in, 1.7f + CHANGE, 4) == 0,
          "tail released before the other push: still %g", apart(out, in, 1.7f + CHANGE, 4));
    Hand up_then_down[2] = { { FX_OBJECT, .5f, 1.5f }, { FX_SWELL, 1.7f, 3 } };
    play(up_then_down, 1, in, out, frames);
    CHECK(!calc(UP, 1.7f + CHANGE, 4), "tail of UP released before DOWN: still calculated");
    /* the same when its type has been changed to OFF meanwhile */
    Hand gone_off[2] = { { FX_SWELL, 1.7f, 3 }, { FX_OBJECT, .5f, 1.5f, 0, 0, FX_OFF, 1.5f } };
    play(gone_off, 1, in, out, frames);
    CHECK(!calc(DOWN, 1.7f + CHANGE, 4) && apart(out, in, 1.7f + CHANGE, 4) == 0, "tail of a slot set to OFF: still there");
    /* DOWN released while UP is locked: UP has silence to come back with */
    silence(in, 0, frames);
    float *n = noise(SEC(2.5f), .25f, 0);
    memcpy(in, n, sizeof(float) * 2 * (size_t)SEC(2.5f));
    Hand back[2] = { { FX_SWELL, .5f, 99 }, { FX_OBJECT, 1.5f, 2.5f } };
    play(back, 1, in, out, frames);
    CHECK(!calc(DOWN, 2.5f + CHANGE, 4) && apart(out, in, 2.5f + CHANGE, 4) == 0,
          "the released tail beside a locked slot: still %g", apart(out, in, 2.5f + CHANGE, 4));
    serve_all();
    free(in); free(out); free(n);
}

/* neither pushed: the newest one's tail rings out, the other stays silent */
static void tail_rings_on(void) {
    int frames = SEC(5);
    float *in = noise(frames, .25f, 0), *out = buffer(frames), *ref = buffer(frames);
    serve_all();
    Hand h[2] = { { FX_SWELL, .5f, 3 }, { FX_OBJECT, 1.5f, 3 } };
    play(h, 1, in, out, frames);
    Hand alone[2] = { { FX_SWELL, 0, 0 }, { FX_OBJECT, 1.5f, 3 } };
    play(alone, 1, in, ref, frames);
    CHECK(apart(ref, in, 3.1f, 3.9f) > .01f && apart(out, ref, 3, 5) < 1e-5f,
          "both released: not the newest one's tail (%g)", apart(out, ref, 3, 5));
    serve_all();
    free(in); free(out); free(ref);
}

/* no click when one closes and the other opens, when the first comes back, and
 * when the newest is only tapped, so the first is pushed back while it closes.
 * An effect's own start may step more than its steady sound, so each change is
 * held against a fresh push of the effect that opens there. */
static void change_without_click(int up, int down, float off) {
    int frames = SEC(4.5f);
    float *in = buffer(frames), *out = buffer(frames), *first = buffer(frames), *again = buffer(frames);
    sine(in, 0, frames, 200, .25f);
    serve_all();
    Hand h[2] = { { up, .5f, 99 }, { down, 1.8f, off } };
    play(h, 1, in, out, frames);
    Hand d[2] = { { up, 0, 0 }, { down, 1.8f, 99 } }, u[2] = { { up, off, 99 }, { down, 0, 0 } };
    play(d, 1, in, first, frames);
    play(u, 1, in, again, frames);
    float most = fmaxf(step_in(in, 0, 1), step_in(out, 1.6f, 1.79f));
    most = fmaxf(most, step_in(out, 4.2f, 4.49f));
    if (off > 2.9f) most = fmaxf(most, step_in(out, 2.9f, off - .01f));
    float at = step_in(out, 1.8f, 1.8f + CHANGE), after = step_in(out, off, off + 1.1f);
    float at_most = 1.2f * fmaxf(most, step_in(first, 1.8f, 1.8f + CHANGE));
    float after_most = 1.2f * fmaxf(most, step_in(again, off, off + 1.1f));
    printf("one impulse, %s / %s until %.2f s: largest step %.4f (at most %.4f), %.4f (at most %.4f)\n",
           FX_NAMES[up], FX_NAMES[down], off, at, at_most, after, after_most);
    CHECK(at <= at_most && after <= after_most, "one impulse, %s / %s: click %.4f, %.4f",
          FX_NAMES[up], FX_NAMES[down], at, after);
    if (off > 2.9f)                       /* UP had come to rest: a fresh push */
        CHECK(apart(out, again, off + CHANGE, 4.5f) < 1e-5f, "one impulse, %s / %s: %s does not come back as pushed (%g)",
              FX_NAMES[up], FX_NAMES[down], FX_NAMES[up], apart(out, again, off + CHANGE, 4.5f));
    serve_all();
    free(in); free(out); free(first); free(again);
}

/* pushed in the same call: DOWN wins */
static void both_at_once(void) {
    int frames = SEC(3);
    float *in = noise(frames, .25f, 0), *out = buffer(frames), *ref = buffer(frames);
    serve_all();
    Hand h[2] = { { FX_OBJECT, 1, 99 }, { FX_SWELL, 1, 99 } };
    play(h, 1, in, out, frames);
    CHECK(!calc(UP, 0, 3) && calc(DOWN, 1.1f, 3) > SEC(1.8f), "both at once: not DOWN");
    Hand alone[2] = { { FX_OBJECT, 0, 0 }, { FX_SWELL, 1, 99 } };
    play(alone, 1, in, ref, frames);
    CHECK(!differ(out, ref, 0, 3), "both at once: not DOWN alone (%d samples)", differ(out, ref, 0, 3));
    serve_all();
    free(in); free(out); free(ref);
}

/* choosing an impulse effect on a held slot is a push; the newest slot set to
 * another effect gives the turn back */
static void type_switched_while_held(void) {
    int frames = SEC(4);
    float *in = noise(frames, .25f, 0), *out = buffer(frames);
    serve_all();
    static const int FROM[2] = { FX_OBJECT, FX_ECHO };    /* the waiting slot, and no impulse */
    for (int k = 0; k < 2; k++) {
        Hand h[2] = { { FROM[k], .5f, 99, 0, 0, FX_SWELL, 2.5f }, { FX_OBJECT, 1.5f, 99 } };
        play(h, 1, in, out, frames);
        CHECK(!calc(DOWN, 2.5f + CHANGE, 4) && calc(UP, 2.6f, 4) > SEC(1.3f),
              "%s switched to SWELL while held: not the newest", FX_NAMES[FROM[k]]);
    }
    Hand h[2] = { { FX_OBJECT, .5f, 99 }, { FX_OBJECT, 1.5f, 99, 0, 0, FX_ECHO, 2.5f } };
    play(h, 1, in, out, frames);
    CHECK(!calc(UP, 1.5f + CHANGE, 2.5f) && calc(UP, 2.6f, 4) > SEC(1.3f), "newest switched to ECHO: UP does not come back");
    serve_all();
    free(in); free(out);
}

/* without two impulse effects on the deck not a bit changes */
static void others_unchanged(void) {
    static const int PAIR[][2] = { { FX_OBJECT, FX_ECHO }, { FX_ECHO, FX_SWELL }, { FX_LPF, FX_GATE },
                                   { FX_SWELL, FX_OFF }, { FX_OFF, FX_OBJECT }, { FX_SWELL, FX_FREEZE },
                                   { FX_REVERB, FX_SWELL } };
    int frames = SEC(5);
    float *in = music(frames, 124), *a = buffer(frames), *b = buffer(frames);
    serve_all();
    for (int k = 0; k < (int)(sizeof PAIR / sizeof PAIR[0]); k++) {
        Hand h[2] = { { PAIR[k][0], .5f, 2, 2.3f, 3 }, { PAIR[k][1], 1, 3.5f } };
        play(h, 1, in, a, frames);
        play(h, 0, in, b, frames);
        CHECK(!memcmp(a, b, sizeof(float) * 2 * (size_t)frames), "%s beside %s: changed (%d samples)",
              FX_NAMES[PAIR[k][0]], FX_NAMES[PAIR[k][1]], differ(a, b, 0, 5));
    }
    serve_all();
    free(in); free(a); free(b);
}

static void one_impulse_any_block_size(void) {
    static const int SIZE[4] = { 64, 37, 1001, 4096 };
    int frames = SEC(4);
    float *in = noise(frames, .25f, 0), *a = buffer(frames), *b = buffer(frames);
    serve_all();
    Hand h[2] = { { FX_OBJECT, .5f, 99 }, { FX_SWELL, 1.5f, 2.5f, 2.51f, 2.52f } };
    play(h, 1, in, a, frames);
    for (int k = 0; k < 4; k++) {
        block_size = SIZE[k];
        play(h, 1, in, b, frames);
        CHECK(apart(a, b, 0, 4) < 1e-5f, "one impulse in pieces of %d: differs by %g", SIZE[k], apart(a, b, 0, 4));
        /* `ran` marks whole blocks: the one in which UP closes may be longer */
        CHECK(!calc(UP, 1.5f + fmaxf(CHANGE, (float)SIZE[k] / RATE), 2.5f), "one impulse in pieces of %d: UP does not wait", SIZE[k]);
    }
    serve_all();
    free(in); free(a); free(b);
}

/* how often the turn goes from one slot to the other */
static int turns(int frames) {
    int n = 0;
    for (int i = 1; i < frames; i++) if ((ran[i] ^ ran[i - 1]) & TURN) n++;
    return n;
}

/* up, a short push down, up again, while the first amount still glides: UP has
 * the turn again at once, at any block size */
static void quick_second_push(int k, float tap) {
    int frames = SEC(3);
    float *in = noise(frames, .25f, 0), *out = buffer(frames);
    unsigned char *first = malloc((size_t)frames);
    assert(first);
    serve_all();
    glided = 1;
    float back = 1.5f + tap;
    Hand h[2];
    h[k] = (Hand){ FX_OBJECT, .5f, 1.5f, back, 99 };
    h[!k] = (Hand){ FX_SWELL, 1.5f, back };
    int mine = k ? DOWN : UP, other = k ? UP : DOWN, changes = k ? 3 : 2;  /* the log starts at UP */
    static const int SIZE[4] = { 64, 37, 1001, 4096 };
    for (int s = 0; s < 4; s++) {
        block_size = SIZE[s];
        play(h, 1, in, out, frames);
        float by = back + .1f + (float)SIZE[s] / RATE;
        CHECK(turns(frames) == changes, "quick second push, slot %d, %.3f s, blocks of %d: the turn changed %d times",
              k, tap, SIZE[s], turns(frames));
        CHECK(calc(mine, by, 3) > SEC(2.9f - by) && !calc(other, by + CHANGE, 3),
              "quick second push, slot %d, %.3f s, blocks of %d: it does not sound again", k, tap, SIZE[s]);
        int diff = 0;
        for (int i = 0; i < frames; i++) {
            if (!s) first[i] = ran[i] & TURN;
            else diff += first[i] != (ran[i] & TURN);
        }
        CHECK(!diff, "quick second push, blocks of %d: the turn differs for %d frames", SIZE[s], diff);
    }
    serve_all();
    free(in); free(out); free(first);
}

/* gliding amounts: a locked slot waits and comes back once, two locks leave the
 * last push, and two amounts rising together do not pass the turn to and fro */
static void gliding_turns(void) {
    static const struct { const char *what; Hand up, down; int changes, ends; } G[] = {
        { "DOWN beside a locked UP", { FX_OBJECT, .5f, 99 }, { FX_SWELL, 1.5f, 2.5f }, 2, UP },
        { "UP locked, then DOWN",    { FX_OBJECT, .5f, 99 }, { FX_SWELL, 1.5f, 99 }, 1, DOWN },
        { "DOWN locked, then UP",    { FX_OBJECT, 1.5f, 99 }, { FX_SWELL, .5f, 99 }, 2, UP },
        { "both at once",            { FX_OBJECT, .5f, 99 }, { FX_SWELL, .5f, 99 }, 1, DOWN },
        { "DOWN while UP still rises", { FX_OBJECT, .5f, 99 }, { FX_SWELL, .5f + 2.f / 60, 99 }, 1, DOWN },
    };
    int frames = SEC(4);
    float *in = noise(frames, .25f, 0), *out = buffer(frames);
    serve_all();
    glided = 1;
    for (int k = 0; k < (int)(sizeof G / sizeof G[0]); k++) {
        Hand h[2] = { G[k].up, G[k].down };
        play(h, 1, in, out, frames);
        int other = G[k].ends == UP ? DOWN : UP;
        CHECK(turns(frames) == G[k].changes && calc(G[k].ends, 3.2f, 4) > SEC(.7f) && !calc(other, 3.2f, 4),
              "gliding, %s: the turn changed %d times", G[k].what, turns(frames));
    }
    serve_all();
    free(in); free(out);
}

/* UP's sound changes, and DOWN is pushed while UP cross-fades to it */
static int mid_fade;
static void swap_under(int i) {
    sound(i < SEC(1.5f) - 2048 ? 0 : 2);
    if (i == SEC(1.5f)) mid_fade = decks[0][0].i_next != NULL;
}

/* UP is closed half way through something: it rests, and comes back at 2.5 s
 * as a fresh push would, without a click. `late`: its first impulse is made
 * only then (0: at once). `hook` NULL or swap_under. */
static void closed_half_way(const char *what, float late, void (*change)(int)) {
    int frames = SEC(4.5f);
    float *in = buffer(frames), *out = buffer(frames), *again = buffer(frames), *first = buffer(frames);
    sine(in, 0, frames, 200, .25f);
    serve_all();
    float ready = late > 2.5f ? late : 2.5f;
    Hand h[2] = { { FX_OBJECT, .5f, 99 }, { FX_SWELL, 1.5f, 2.5f } };
    Hand u[2] = { { FX_OBJECT, ready, 99 }, { FX_SWELL, 0, 0 } };
    Hand d[2] = { { FX_OBJECT, 0, 0 }, { FX_SWELL, 1.5f, 99 } };
    mid_fade = 0;
    unserved[0] = late; deck_hook = change;
    play(h, 1, in, out, frames);
    CHECK(!change || mid_fade, "%s: DOWN was not pushed mid cross-fade", what);
    CHECK(!calc(UP, 1.5f + CHANGE, 2.5f), "%s: UP is not at rest", what);
    CHECK(late <= 2.5f || (!differ(out, in, 2.5f + CHANGE + .26f, late) && !calc(UP, 2.5f, late)),
          "%s: something sounds before the impulse is there", what);
    CHECK(calc(UP, ready + .1f, 4.5f) > SEC(4.3f - ready) && !imp_live(), "%s: UP does not come back", what);
    play(u, 1, in, again, frames);
    CHECK(apart(out, again, ready + CHANGE + .26f, 4.5f) < 1e-5f, "%s: not as pushed afresh (%g)", what,
          apart(out, again, ready + CHANGE + .26f, 4.5f));
    play(d, 1, in, first, frames);
    float most = fmaxf(step_in(in, 0, 1), step_in(out, 1.2f, 1.4f));
    most = 1.2f * fmaxf(most, fmaxf(step_in(first, 1.5f, 1.55f), step_in(again, ready, 4.49f)));
    float at = step_in(out, 1.5f, 1.5f + CHANGE), after = step_in(out, 2.5f, 4.49f);
    printf("%s: largest step %.4f at the push, %.4f after, at most %.4f\n", what, at, after, most);
    CHECK(at <= most && after <= most, "%s: click %.4f, %.4f, at most %.4f", what, at, after, most);
    serve_all();
    free(in); free(out); free(again); free(first);
}

/* a new tempo or length while the slot waits: it comes back with the new one */
static void longer_swell(int i) { g_fxp[FX_SWELL].p[0] = i < SEC(2) ? 0 : 2; }
static void changed_while_waiting(int type) {
    int frames = SEC(5);
    float *in = noise(frames, .25f, 0), *out = buffer(frames), *ref = buffer(frames), *old = buffer(frames);
    serve_all();
    Hand h[2] = { { type, .5f, 99 }, { FX_OBJECT, 1.5f, 3 } };
    Hand u[2] = { { type, 3, 99 }, { FX_OBJECT, 0, 0 } };
    play(u, 1, in, old, frames);
    if (type == FX_SWELL) { tempo_at = 2; tempo_then = 100; }
    else deck_hook = longer_swell;
    play(h, 1, in, out, frames);
    CHECK(made == 3, "%s changed while waiting: %d impulses made", FX_NAMES[type], made);
    play(u, 1, in, ref, frames);
    CHECK(apart(out, ref, 4.1f, 5) < 1e-5f && apart(ref, old, 4.1f, 5) > 1e-3f,
          "%s changed while waiting: not the new impulse (%g, %g from the old)", FX_NAMES[type],
          apart(out, ref, 4.1f, 5), apart(out, old, 4.1f, 5));
    serve_all();
    free(in); free(out); free(ref); free(old);
}

/* RESPONSE without a sound does not silence the deck's other effect */
static void no_sound_takes_no_turn(void) {
    int frames = SEC(3);
    float *in = noise(frames, .25f, 0), *out = buffer(frames);
    serve_all();
    fxparam_file_state(1);
    Hand h[2] = { { FX_SWELL, .5f, 99 }, { FX_OBJECT, 1.5f, 99 } };
    play(h, 1, in, out, frames);
    CHECK(calc(UP, 1.6f, 3) > SEC(1.3f) && !calc(DOWN, 0, 3), "no sound: RESPONSE takes the turn");
    fxparam_file_state(0);
    serve_all();
    free(in); free(out);
}

static void one_impulse(void) {
    no_sound_takes_no_turn();
    one_impulse_per_deck(FX_OBJECT, FX_SWELL);
    one_impulse_per_deck(FX_SWELL, FX_OBJECT);
    one_impulse_per_deck(FX_OBJECT, FX_OBJECT);
    other_deck();
    tails_close();
    tail_rings_on();
    change_without_click(FX_OBJECT, FX_SWELL, 3);
    change_without_click(FX_SWELL, FX_OBJECT, 3);
    change_without_click(FX_SWELL, FX_OBJECT, 3);
    change_without_click(FX_OBJECT, FX_SWELL, 1.81f);
    both_at_once();
    type_switched_while_held();
    others_unchanged();
    one_impulse_any_block_size();
    for (int k = 0; k < 2; k++) { quick_second_push(k, .15f); quick_second_push(k, 1.f / 60); }
    gliding_turns();
    closed_half_way("closed mid cross-fade", 0, swap_under);
    closed_half_way("first impulse made while waiting", 2, NULL);
    closed_half_way("first impulse made while closing", 1.51f, NULL);
    closed_half_way("first impulse made after the turn is back", 3, NULL);
    changed_while_waiting(FX_SWELL);
    changed_while_waiting(FX_SWELL);
    free(ran); ran = NULL;
}

int main(void) {
    fxparam_files(SOUND, 4);              /* Spring unless a test chooses another */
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
    impulse_effects();
    one_impulse();
    if (fails) { printf("fx_test: %d failed\n", fails); return 1; }
    printf("fx_test: passed\n");
    return 0;
}
