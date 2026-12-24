/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* The audio engine: two decks, mixer, sync, loops, key lock.
 *
 * engine_render() is the whole signal path. It runs in SDL's audio thread,
 * or directly in offline test mode. Work is done in 64-frame sub-blocks so
 * that sync, filter and jog respond within ~1.5 ms.
 *
 * Rules for anything that runs in here (a dropout on stage is the worst bug):
 *   - no malloc / free, no file or log I/O, no locks, no waiting: buffers are
 *     static or live in Deck / Engine, and the UI talks to the engine through
 *     plain fields (or atomics) it writes, which are read once per sub-block;
 *   - the UI thread changes a deck's track only inside engine_lock() (that is
 *     SDL_LockAudioDevice: the callback is not running then);
 *   - decoded audio is int16 in 64k-frame chunks that only ever grow while a
 *     track loads (frames_ready, acquire / release): read it with the read_*
 *     helpers, which turn anything not decoded yet into silence;
 *   - cost: a Cortex-A35 runs this. Per-sample work is a few multiply-adds;
 *     anything heavier works per sub-block or per grain (see ws_step).
 *
 * Where things are, in signal order: deck_render() (play position, scratch /
 * backspin, loops, key lock or cubic resampling, stem levels) -> per deck in
 * engine_render(): gain stage, 3-band EQ, stick FX, HPF lock, cue tap, channel
 * fader -> crossfader -> master gain, leveler, soft limiter -> routing.
 * A new per-deck stage: state in Deck (od2.h), reset in deck_load(), run it
 * in engine_render()'s per-deck loop at the place it belongs.
 *
 * Checking a change to the sound: render the same test script before and
 * after with OD2_WAV=out.wav (docs/ARCHITECTURE.md, Testing) and compare the
 * files; an optimisation must give a byte-identical file.
 */
#include "od2.h"
#include "cuering.h"
#include <math.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#if defined(__linux__) && !defined(__ANDROID__)
#include <pthread.h>
#include <sched.h>
#endif

Engine g_eng;
static char   g_msg[160];
static float  g_win[WS_N];
static float  g_mix[8192 * 2];
static float  g_cue[8192 * 2];                 /* headphone cue mix of the last render */
static float  g_out[8192 * 8];                 /* arranged for the device's channels */
const char *OUT_MODE_NAMES[NOUTMODES] = { "STEREO MASTER", "SPLIT CUE (L master, R cue)", "4-CHANNEL INTERFACE", "TWO DEVICES", "SPLIT DECK / 4 OUT", "SPLIT DECK / 2 DEVICES" };
const float *engine_cue_buffer(void) { return g_cue; }

#define SUB 64

/* fast tanh for the soft limiter: Padé [3,2] approximant, < 2 % relative
 * error in the limiter's working range.  Clamped to [-1,1] because the
 * Padé overshoots past |x| > 3; the branch is never taken in practice. */
static inline float fast_tanhf(float x) {
    float x2 = x * x;
    float r = x * (27.f + x2) / (27.f + 9.f * x2);
    return r > 1.f ? 1.f : r < -1.f ? -1.f : r;
}


/* ---- helpers ------------------------------------------------------------ */

static void msg(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    vsnprintf(g_msg, sizeof g_msg, fmt, ap);
    va_end(ap);
}
const char *deck_message(void) {
    static char out[160];
    if (!g_msg[0]) return NULL;
    snprintf(out, sizeof out, "%s", g_msg);
    g_msg[0] = 0;
    return out;
}

void engine_lock(void)   { if (g_eng.dev) SDL_LockAudioDevice(g_eng.dev); }
void engine_unlock(void) { if (g_eng.dev) SDL_UnlockAudioDevice(g_eng.dev); }

static inline int64_t total_frames(const Track *t) {
    return atomic_load_explicit(&((Track *)t)->decode_state, memory_order_acquire) == 1
         ? t->total_frames
         : atomic_load_explicit(&((Track *)t)->frames_ready, memory_order_acquire);
}
static inline int analysed(const Track *t) {
    return t && atomic_load_explicit(&((Track *)t)->analysed, memory_order_acquire) == 1 && t->bpm > 0;
}
static inline double beat_frames(const Deck *d) { return 60.0 / d->track->bpm * d->track->rate; }

int deck_ready(const Deck *d) {
    return d->track && atomic_load(&d->track->frames_ready) > 0;
}
int deck_has_grid(const Deck *d) { return analysed(d->track); }
double deck_bpm(const Deck *d) { return deck_has_grid(d) ? d->track->bpm * (1 + d->tempo) : 0; }
double deck_seconds(const Deck *d) { return d->track ? d->pos / d->track->rate : 0; }
double deck_length(const Deck *d) {
    if (!d->track) return 0;
    return (double)total_frames(d->track) / d->track->rate;
}
double deck_beat_phase(const Deck *d) {
    if (!deck_has_grid(d)) return 0;
    return (d->pos / d->track->rate - d->track->first_beat) * d->track->bpm / 60.0;
}

static double snap_beat(const Deck *d, double pos) {
    if (!g_eng.quantize || !deck_has_grid(d)) return pos;
    double bf = beat_frames(d), o = d->track->first_beat * d->track->rate;
    if (g_set.quant_div>1) bf/=g_set.quant_div;
    double k = round((pos - o) / bf);
    double s = o + k * bf;
    while (s < 0) s += bf;
    return s;
}
/* the beat at or just before pos (a beat a few ms ahead counts) */
static double beat_floor(const Deck *d, double pos) {
    double bf = beat_frames(d), o = d->track->first_beat * d->track->rate;
    if (g_set.quant_div>1) bf/=g_set.quant_div;
    double k = floor((pos - o) / bf + 0.04);
    double s = o + k * bf;
    while (s < 0) s += bf;
    return s;
}

/* ---- state-variable filter (zero-delay feedback, Simper) ---------------- */

static void svf_run(Svf *f, float *buf, int n, float target, int rate) {
    /* target: -1..1. >0 high-pass rising from 20 Hz, <0 low-pass falling from 20 kHz */
    float a = fabsf(target);
    float wet = (a - 0.04f) / 0.12f; if (wet < 0) wet = 0; if (wet > 1) wet = 1;
    int mode = target >= 0 ? 1 : -1;
    float cut = mode > 0 ? 20.f * fast_powf(8.64386f, a) : 20000.f * fast_powf(-7.02237f, a);
    if (f->cur_cut <= 0) f->cur_cut = cut;
    if (mode != f->mode) { f->mode = mode; f->ic1[0] = f->ic1[1] = f->ic2[0] = f->ic2[1] = 0; f->cur_cut = cut; }
    f->cur_cut += (cut - f->cur_cut) * 0.35f;
    if (wet <= 0) return;
    float fc = f->cur_cut, nyq = rate * 0.45f;
    if (fc > nyq) fc = nyq;
    float g = fast_tanpif(fc / rate), k = 1.f / 0.85f;
    float a1 = 1.f / (1.f + g * (g + k)), a2 = g * a1, a3 = g * a2;
    for (int i = 0; i < n; i++) {
        for (int ch = 0; ch < 2; ch++) {
            float v0 = buf[2 * i + ch];
            float v3 = v0 - f->ic2[ch];
            float v1 = a1 * f->ic1[ch] + a2 * v3;
            float v2 = f->ic2[ch] + a2 * f->ic1[ch] + a3 * v3;
            f->ic1[ch] = 2 * v1 - f->ic1[ch];
            f->ic2[ch] = 2 * v2 - f->ic2[ch];
            float y = mode > 0 ? v0 - k * v1 - v2 : v2;
            buf[2 * i + ch] = v0 + (y - v0) * wet;
        }
    }
}

/* ---- 3-band EQ (DJ-mixer isolator) -----------------------------------------
 * Linkwitz-Riley 24 dB/oct crossovers at 250 Hz and 2.5 kHz:
 *   low  = LR4 low-pass (250) of the input,  rest = LR4 high-pass (250)
 *   mid  = LR4 low-pass (2.5k) of rest,       high = LR4 high-pass (2.5k) of rest
 * and the low band goes through the 2.5 kHz all-pass, so the three bands add
 * back up to a flat response (an all-pass of the input). Each LR4 pair is one
 * shared SVF stage plus one more stage per side; 7 SVF stages in all.
 * Knob: 0 = kill, 0.5 = 0 dB, 1 = +6 dB. When every band sits at 0 dB for
 * 300 ms the EQ fades (20 ms) back to the untouched input and stops working;
 * touching a knob fades it back in -- no clicks either way, no cost when flat. */
float eq_band_gain(float v) {
    if (v <= 0.002f) return 0.f;
    if (v < 0.5f) { float t = v / 0.5f; return t * t; }          /* kill .. 0 dB */
    return fast_db2lin((v - 0.5f) * 12.f);                         /* 0 .. +6 dB */
}

typedef struct { float a1, a2, a3; } SvfK;
#define EQ_K 1.41421356f                               /* Butterworth Q 0.707 */
static inline float svf_tick(float *s, float x, const SvfK *c, float *bp) {
    float v3 = x - s[1], v1 = c->a1 * s[0] + c->a2 * v3, v2 = s[1] + c->a2 * s[0] + c->a3 * v3;
    s[0] = 2 * v1 - s[0]; s[1] = 2 * v2 - s[1];
    *bp = v1;
    return v2;                                         /* low-pass; high = x - k*bp - lp */
}

/* A one-deck client has its own channel in slot 0, also as Deck B, where the
 * copy it follows is in slot 1: slot 1's knobs are the host's Deck A. */
static const Deck *strip(const Deck *d) { return d->follow ? &g_eng.deck[0] : d; }

static void eq_run(Deck *d, float *buf, int n, int rate) {
    float tg[3]; int flat = 1; const Deck *knobs = strip(d);
    for (int b = 0; b < 3; b++) {
        tg[b] = knobs->eq_kill[b] ? 0.f : eq_band_gain(knobs->eq[b]);
        if (fabsf(tg[b] - 1.f) > 1e-4f || fabsf(d->eq_g[b] - 1.f) > 1e-4f) flat = 0;
    }
    if (!flat) d->eq_idle = 0; else if (d->eq_idle < (1 << 28)) d->eq_idle += n;
    float wt = flat && d->eq_idle > (int)(0.3f * rate) ? 0.f : 1.f;  /* wanted wet level */
    if (flat && d->eq_w <= 0.f) {                                      /* resting: input untouched */
        if (d->eq_w == 0.f && d->eq_s[0][0][0] != 0.f) memset(d->eq_s, 0, sizeof d->eq_s);
        d->eq_w = 0.f;
        return;
    }
    static SvfK c1, c2; static int crate;
    if (crate != rate) {
        float g1 = fast_tanpif(250.f / rate), g2 = fast_tanpif(2500.f / rate);
        c1.a1 = 1.f / (1.f + g1 * (g1 + EQ_K)); c1.a2 = g1 * c1.a1; c1.a3 = g1 * c1.a2;
        c2.a1 = 1.f / (1.f + g2 * (g2 + EQ_K)); c2.a2 = g2 * c2.a1; c2.a3 = g2 * c2.a2;
        crate = rate;
    }
    float g0[3], gs[3];
    for (int b = 0; b < 3; b++) {                      /* ~6 ms glide per band */
        float nx = d->eq_g[b] + (tg[b] - d->eq_g[b]) * 0.25f;
        if (fabsf(nx - tg[b]) < 1e-4f) nx = tg[b];
        g0[b] = d->eq_g[b]; gs[b] = (nx - g0[b]) / n; d->eq_g[b] = nx;
    }
    float w = d->eq_w, wstep = 1.f / (0.02f * rate);
    for (int i = 0; i < n; i++) {
        float gh = g0[0] + gs[0] * (i + 1), gm = g0[1] + gs[1] * (i + 1), gl = g0[2] + gs[2] * (i + 1);
        if (w < wt) { w += wstep; if (w > wt) w = wt; } else if (w > wt) { w -= wstep; if (w < wt) w = wt; }
        for (int ch = 0; ch < 2; ch++) {
            float x = buf[2 * i + ch], bp;
            float l1 = svf_tick(d->eq_s[0][ch], x, &c1, &bp), h1 = x - EQ_K * bp - l1;   /* 250 Hz split */
            float low = svf_tick(d->eq_s[1][ch], l1, &c1, &bp);
            float r2 = svf_tick(d->eq_s[2][ch], h1, &c1, &bp), rest = h1 - EQ_K * bp - r2;
            float l2 = svf_tick(d->eq_s[3][ch], rest, &c2, &bp), h2 = rest - EQ_K * bp - l2; /* 2.5 kHz split */
            float mid = svf_tick(d->eq_s[4][ch], l2, &c2, &bp);
            float r3 = svf_tick(d->eq_s[5][ch], h2, &c2, &bp), high = h2 - EQ_K * bp - r3;
            svf_tick(d->eq_s[6][ch], low, &c2, &bp);   /* low band through the 2.5 kHz all-pass */
            float lowc = low - 2.f * EQ_K * bp;
            float y = gl * lowc + gm * mid + gh * high;
            buf[2 * i + ch] = x + (y - x) * w;
        }
    }
    d->eq_w = w;
}

/* ---- HPF lock: fixed 2-pole high-pass, ramped in and out ---------------- */

static void hpf_run(Deck *d, float *buf, int n, int rate) {
    float target = d->hpf_lock ? 1.f : 0.f;
    if (target == 0.f && d->hpf_wet <= 0.f) { d->hp_ic1[0] = d->hp_ic1[1] = d->hp_ic2[0] = d->hp_ic2[1] = 0; return; }
    float fc = g_eng.hpf_hz > 20 ? g_eng.hpf_hz : 600.f;
    float g = fast_tanpif(fc / rate), k = 1.41421356f;             /* Butterworth */
    float a1 = 1.f / (1.f + g * (g + k)), a2 = g * a1, a3 = g * a2;
    float step = 1.f / (0.015f * rate);                             /* 15 ms ramp */
    float w = d->hpf_wet;
    for (int i = 0; i < n; i++) {
        if (w < target) { w += step; if (w > target) w = target; }
        else if (w > target) { w -= step; if (w < target) w = target; }
        for (int ch = 0; ch < 2; ch++) {
            float v0 = buf[2 * i + ch];
            float v3 = v0 - d->hp_ic2[ch];
            float v1 = a1 * d->hp_ic1[ch] + a2 * v3;
            float v2 = d->hp_ic2[ch] + a2 * d->hp_ic1[ch] + a3 * v3;
            d->hp_ic1[ch] = 2 * v1 - d->hp_ic1[ch];
            d->hp_ic2[ch] = 2 * v2 - d->hp_ic2[ch];
            float y = v0 - k * v1 - v2;
            buf[2 * i + ch] = v0 + (y - v0) * w;
        }
    }
    d->hpf_wet = w;
}

/* ---- WSOLA key lock ------------------------------------------------------ */

/* Resample the stretched output by a semitone ratio. The inverse ratio
 * in ws_step keeps the transport clock and beat grid at the requested BPM.
 * Build the short windowed sinc filters before opening the audio device. */
#define SHIFT_PHASES 64
static float shift_filter[25][SHIFT_PHASES][SHIFT_TAPS];
static double shift_ratio[25];
static void shift_init(void) {
    for (int i=0;i<25;i++) {
        double ratio=shift_ratio[i]=exp2((i-12)/12.);
        double cut=.94/fmax(1.,ratio);
        for (int p=0;p<SHIFT_PHASES;p++) {
            float *filter=shift_filter[i][p];
            double sum=0;
            for (int k=0;k<SHIFT_TAPS;k++) {
                double x=k-(SHIFT_TAPS/2-1)-p/(double)SHIFT_PHASES;
                double sinc=x==0?cut:sin(M_PI*cut*x)/(M_PI*x);
                filter[k]=sinc*(.5+.5*cos(M_PI*x/(SHIFT_TAPS/2)));
                sum+=filter[k];
            }
            for (int k=0;k<SHIFT_TAPS;k++) filter[k]/=sum;
        }
    }
}

static void ws_reset(Wsola *w, double pos) {
    memset(w, 0, sizeof *w);
    w->in_pos = pos;
}

/* Stems: the deck plays the sum of its stems, each at its own level. The
 * readers below take the levels from g_rg and the deck from g_rgd (set by
 * deck_render for the deck being rendered; audio thread only).
 *
 * Mix cache: key lock reads every frame about five times (search window,
 * template and grain overlap) and the cubic resampler four times, and each
 * read of a stem track mixes four stems. So each deck keeps its last
 * STEM_MIXC mixed frames (32 KB), tagged with the frame number and an
 * "epoch" that moves on whenever the levels change (a mute fading, a stem
 * fader moving): a stale frame can never be used, and while the levels sit
 * still -- nearly all the time -- a frame is mixed once. The values are the
 * very same floats a fresh mix gives, so the sound is bit-identical. */
static const float *g_rg;
static int g_rgd;
#define STEM_MIXC 4096                  /* frames per deck, a power of two */
typedef struct {
    uint64_t tag[STEM_MIXC];            /* frame | epoch << 40; 0 = empty */
    float    lr[STEM_MIXC][2];
    float    lv[NSTEMS];                /* the levels this epoch was mixed with */
    const Track *t;
    uint64_t epoch;
} StemMix;
static StemMix g_stemmix[2];
/* call once before a batch of stem_frame()s: starts a new epoch when the
 * track or the levels changed since the cache was filled */
static inline StemMix *stem_mix_sync(const Track *t) {
    StemMix *m = &g_stemmix[g_rgd];
    if (m->t != t || memcmp(m->lv, g_rg, sizeof m->lv)) {
        m->t = t; memcpy(m->lv, g_rg, sizeof m->lv);
        if (((++m->epoch) & 0xFFFFFF) == 0) { memset(m->tag, 0, sizeof m->tag); m->epoch++; }   /* 24-bit wrap: forget all */
    }
    return m;
}
static inline __attribute__((always_inline)) void stem_frame(StemMix *m, const Track *t, int64_t f, float *l, float *r) {
    uint64_t key = (uint64_t)f | (m->epoch & 0xFFFFFF) << 40;
    int slot = (int)(f & (STEM_MIXC - 1));
    if (m->tag[slot] == key) { *l = m->lr[slot][0]; *r = m->lr[slot][1]; return; }
    int ci = (int)(f >> CHUNK_SHIFT), o = (int)(f & CHUNK_MASK) * 2;
    float L = 0, R = 0;
    for (int k = 0; k < NSTEMS; k++) {
        const int16_t *c = t->stem[k][ci]; float g = g_rg[k];
        if (c && g != 0.f) { L += c[o] * g; R += c[o + 1] * g; }
    }
    *l = L * (1.f / 32768.f); *r = R * (1.f / 32768.f);
    m->tag[slot] = key; m->lr[slot][0] = *l; m->lr[slot][1] = *r;
}
/* one loop per mode: `mode` is a constant in each call below, so the
 * compiler drops the switch out of the per-frame loop */
static inline __attribute__((always_inline))
void stem_read_m(StemMix *m, const Track *t, int64_t ready, int64_t start, int n, float *out, const int mode, int stride) {
    for (int i = 0; i < n; i++) {
        int64_t f = mode == 2 ? start + 4 * (int64_t)i : start + i;
        float l = 0, r = 0;
        if (f >= 0 && f < ready) stem_frame(m, t, f, &l, &r);   /* only decoded frames go in the cache */
        if (mode == 0 || mode == 2) out[i] = (l + r) * 0.5f;
        else if (mode == 1) { out[2 * i] = l; out[2 * i + 1] = r; }
        else out[(i & 3) * stride + (i >> 2)] = (l + r) * 0.5f;
    }
}
static void stem_read(const Track *t, int64_t start, int n, float *out, int mode, int stride) {
    /* mode 0 mono, 1 stereo, 2 mono every 4th frame, 3 mono split in 4 phases */
    int64_t ready = atomic_load_explicit(&((Track *)t)->frames_ready, memory_order_acquire);
    StemMix *m = stem_mix_sync(t);
    switch (mode) {
    case 0:  stem_read_m(m, t, ready, start, n, out, 0, stride); break;
    case 1:  stem_read_m(m, t, ready, start, n, out, 1, stride); break;
    case 2:  stem_read_m(m, t, ready, start, n, out, 2, stride); break;
    default: stem_read_m(m, t, ready, start, n, out, 3, stride); break;
    }
}

/* Readers for spans of decoded PCM: whole runs straight out of a chunk,
 * one acquire load per call instead of per sample. Undecoded or negative
 * frames read as silence, exactly like track_sample(). */
static void read_mono(const Track *t, int64_t start, int n, float *out) {
    if (t->stem) { stem_read(t, start, n, out, 0, 0); return; }
    const float k = 0.5f / 32768.f;
    int i = 0;
    while (i < n) {
        int64_t f = start + i;
        int run = track_run(t, f, n - i);
        if (!run) { out[i++] = 0.f; continue; }
        int off = (int)(f & CHUNK_MASK);
        const int16_t *c = t->chunk[f >> CHUNK_SHIFT] + 2 * off;
        for (int j = 0; j < run; j++) out[i + j] = (float)(c[2 * j] + c[2 * j + 1]) * k;
        i += run;
    }
}
static void read_stereo_f(const Track *t, int64_t start, int n, float *out) {
    if (t->stem) { stem_read(t, start, n, out, 1, 0); return; }
    const float k = 1.f / 32768.f;
    int i = 0;
    while (i < n) {
        int64_t f = start + i;
        int run = track_run(t, f, n - i);
        if (!run) { out[2 * i] = out[2 * i + 1] = 0.f; i++; continue; }
        int off = (int)(f & CHUNK_MASK);
        const int16_t *c = t->chunk[f >> CHUNK_SHIFT] + 2 * off;
        for (int j = 0; j < 2 * run; j++) out[2 * i + j] = (float)c[j] * k;
        i += run;
    }
}

/* mono, but only every 4th frame (the correlation template) */
static void read_mono4(const Track *t, int64_t start, int n, float *out) {
    if (t->stem) { stem_read(t, start, n, out, 2, 0); return; }
    const float k = 0.5f / 32768.f;
    for (int i = 0; i < n; i++) {
        int64_t f = start + 4 * (int64_t)i;
        if (!track_has(t, f)) { out[i] = 0.f; continue; }
        const int16_t *c = t->chunk[f >> CHUNK_SHIFT] + 2 * (f & CHUNK_MASK);
        out[i] = (float)(c[0] + c[1]) * k;
    }
}
/* mono span written straight into its four sample phases: out[ph][j] = frame 4j+ph */
static void read_mono_split4(const Track *t, int64_t start, int n, float *out, int stride) {
    if (t->stem) { stem_read(t, start, n, out, 3, stride); return; }
    const float k = 0.5f / 32768.f;
    int i = 0;
    while (i < n) {
        int64_t f = start + i;
        int run = track_run(t, f, n - i);
        if (!run) { out[(i & 3) * stride + (i >> 2)] = 0.f; i++; continue; }
        int off = (int)(f & CHUNK_MASK);
        const int16_t *c = t->chunk[f >> CHUNK_SHIFT] + 2 * off;
        for (int j = 0; j < run; j++) { int q = i + j; out[(q & 3) * stride + (q >> 2)] = (float)(c[2 * j] + c[2 * j + 1]) * k; }
        i += run;
    }
}

/* 128-term dot product: the key-lock search's inner loop. On the R36's
 * Cortex-A35 this is two NEON fused multiply-add chains, 8 floats a step. */
#if defined(__aarch64__)
#include <arm_neon.h>
static inline float dot128(const float *restrict a, const float *restrict b) {
    float32x4_t s0 = vdupq_n_f32(0.f), s1 = vdupq_n_f32(0.f);
    for (int i = 0; i < WS_HS / 4; i += 8) {
        s0 = vfmaq_f32(s0, vld1q_f32(a + i), vld1q_f32(b + i));
        s1 = vfmaq_f32(s1, vld1q_f32(a + i + 4), vld1q_f32(b + i + 4));
    }
    return vaddvq_f32(vaddq_f32(s0, s1));
}
#else
static inline float dot128(const float *restrict a, const float *restrict b) {
    float s0 = 0, s1 = 0, s2 = 0, s3 = 0;
    for (int i = 0; i < WS_HS / 4; i += 4) { s0 += a[i] * b[i]; s1 += a[i + 1] * b[i + 1]; s2 += a[i + 2] * b[i + 2]; s3 += a[i + 3] * b[i + 3]; }
    return (s0 + s1) + (s2 + s3);
}
#endif

/* produce WS_HS frames; returns the nominal position the first one maps to */
static double ws_step(Deck *d, double speed) {
    Wsola *w = &d->ws;
    const Track *t = d->track;
    int64_t nominal = (int64_t)llround(w->in_pos);
    int64_t start = nominal;

    if (w->primed) {
        /* Template: what would naturally follow the previous grain. The
         * search correlates every 4th sample; splitting the candidate span
         * into its four sample phases makes every correlation contiguous, and
         * the coarse pass (step 8 = two phase-0 samples) can slide its energy
         * along instead of re-summing it. Same candidates, same winner. */
        enum { CL = WS_HS + 2 * WS_TOL + 1, Q = WS_HS / 4, PL = (CL + 3) / 4 + 4 };
        static float t4[Q], c4[4][PL];
        read_mono4(t, w->prev_start + WS_HS, Q, t4);
        read_mono_split4(t, nominal - WS_TOL, CL, &c4[0][0], PL);
        for (int ph = 0; ph < 4; ph++)                 /* zero the tails past the span */
            for (int j = (CL - ph + 3) / 4; j < PL; j++) c4[ph][j] = 0.f;
        /* score = xc*|xc| / energy: same order as xc / sqrt(energy), no sqrt */
        float best = -1e30f; int bd = 0;
        const float *p0 = c4[0];
        float e = 0; for (int i = 0; i < Q; i++) e += p0[i] * p0[i];
        for (int dlt = -WS_TOL; dlt <= WS_TOL; dlt += 8) {
            int j0 = (dlt + WS_TOL) >> 2;
            float xc = dot128(t4, p0 + j0), en = e > 1e-9f ? e : 1e-9f;
            float s = xc * fabsf(xc) / en;
            if (s > best) { best = s; bd = dlt; }
            e += p0[j0 + Q] * p0[j0 + Q] + p0[j0 + Q + 1] * p0[j0 + Q + 1] - p0[j0] * p0[j0] - p0[j0 + 1] * p0[j0 + 1];
        }
        int lo = bd - 8 < -WS_TOL ? -WS_TOL : bd - 8, hi = bd + 8 > WS_TOL ? WS_TOL : bd + 8;
        for (int dlt = lo; dlt <= hi; dlt++) {
            int b0 = dlt + WS_TOL;
            const float *c = c4[b0 & 3] + (b0 >> 2);
            float xc = dot128(t4, c), en = dot128(c, c) + 1e-9f;
            float s = xc * fabsf(xc) / en;
            if (s > best) { best = s; bd = dlt; }
        }
        start = nominal + bd;
    }
    {
        static float gr[WS_N * 2];
        read_stereo_f(t, start, WS_N, gr);
        int pr = w->primed;
        for (int k = 0; k < WS_HS; k++) {
            float wa = g_win[k], wb = g_win[WS_HS + k];
            w->out[2 * k]     = (pr ? w->tail[2 * k] : 0) + gr[2 * k] * wa;
            w->out[2 * k + 1] = (pr ? w->tail[2 * k + 1] : 0) + gr[2 * k + 1] * wa;
            w->tail[2 * k]     = gr[2 * (WS_HS + k)] * wb;
            w->tail[2 * k + 1] = gr[2 * (WS_HS + k) + 1] * wb;
        }
    }
    if (!w->primed) {                          /* first grain: no overlap partner */
        for (int k = 0; k < WS_HS; k++) { w->out[2 * k] /= g_win[k] > 0.05f ? g_win[k] : 1; w->out[2 * k + 1] /= g_win[k] > 0.05f ? g_win[k] : 1; }
    }
    w->prev_start = start;
    w->primed = 1;
    double base = w->in_pos;
    w->in_pos += WS_HS * speed;
    if (d->loop_on && w->in_pos >= d->loop_end) {
        double len = d->loop_end - d->loop_start;
        atomic_fetch_add(&d->jumps, 1);
        w->in_pos -= len;
        w->prev_start -= (int64_t)llround(len);
    }
    w->out_avail = WS_HS; w->out_read = 0;
    return base;
}

static void shift_render(Deck *d,float *out,int n,double stretch,double ratio) {
    Wsola *w=&d->ws;
    for (int i=0;i<n;i++) {
        if (w->out_read>=w->out_avail) {
            int carry=w->out_read-w->out_avail;
            memcpy(w->out+2*WS_HS,w->out+2*(WS_HS-SHIFT_TAPS),2*SHIFT_TAPS*sizeof(float));
            ws_step(d,stretch);
            w->out_read=carry;
        }
        const float *filter=shift_filter[d->key_shift+12][(int)(w->fraction*SHIFT_PHASES)];
        int start=w->out_read+1-SHIFT_TAPS;
        float left=0,right=0;
        for (int k=0;k<SHIFT_TAPS;k++) {
            int frame=start+k;
            if (frame<0) frame+=WS_HS+SHIFT_TAPS;
            left+=w->out[2*frame]*filter[k];
            right+=w->out[2*frame+1]*filter[k];
        }
        out[2*i]=left; out[2*i+1]=right;
        w->fraction+=ratio;
        int advance=(int)w->fraction;
        w->fraction-=advance; w->out_read+=advance;
    }
}

/* ---- one deck, one sub-block ------------------------------------------- */

static void slip_start(Deck *,int);
static void slip_end(Deck *,int);
static int64_t resident_ahead(const Track *t, int64_t f, int64_t need);
static void deck_render(Deck *d, float *o, int n) {
    memset(o, 0, sizeof(float) * 2 * n);
    Track *t = d->track;
    if (!t || atomic_load_explicit(&t->frames_ready, memory_order_acquire) == 0) return;
    int64_t total = total_frames(t);
    int done = atomic_load_explicit(&t->decode_state, memory_order_acquire) == 1;

    if (t->windowed) {
        /* PLAY pressed before the audio there was decoded: start now that it is */
        int64_t need_pl = total - (int64_t)d->pos < 4096 ? total - (int64_t)d->pos : 4096;   /* less near the end */
        if (d->play_latch && need_pl > 0 && resident_ahead(t, (int64_t)d->pos, need_pl) == need_pl) { d->play_latch = 0; d->playing = 1; d->declick = 0; atomic_fetch_add(&d->jumps, 1); }
        /* late join: land once a block of audio is decoded at target + elapsed */
        if (d->join_pending) {
            double sp = d->cur_speed != 0 ? d->cur_speed : 1.0;
            double want = d->join_target + (double)(g_eng.clock - d->join_t0) * sp;
            if (want < 0) want = 0;
            int64_t need_j = total - (int64_t)want + 1 < 4096 ? total - (int64_t)want + 1 : 4096;
            d->join_speed = sp;
            /* the landing point moves on while the decoder gets there (a slow
             * first seek: ~10 s for a 2 h MP3's seek table on a handheld): ask
             * again for where it is now, a quarter second ahead, every 0.5 s */
            if (t->cache && g_eng.clock - d->join_ask >= g_eng.rate / 2) {
                d->join_ask = g_eng.clock;
                double ahead = want + 0.25 * t->rate * sp;
                pcmcache_urgent(t->cache, (int64_t)(ahead < 0 ? 0 : ahead < total ? ahead : total - 1));
            }
            if (want >= total || resident_ahead(t, (int64_t)want - 1, need_j) == need_j) {
                d->join_log_target = d->join_target / t->rate; d->join_log_pos = want / t->rate;
                d->join_log_late_ms = (double)(g_eng.clock - d->join_t0) * 1000.0 / g_eng.rate;
                atomic_fetch_add(&d->join_n, 1);
                d->join_pending = 0;
                d->pos = want < total ? want : (double)total;
                d->ws_active = 0; d->declick = 0;
                atomic_fetch_add(&d->jumps, 1);
            }
        }
        /* low-res backup audio: while full quality is not decoded here (after
         * a jump, or if playback ever outran the decoding), play the low-res
         * copy at deck speed, then crossfade to full quality */
        if (t->lowres && d->playing && !d->lr_active && !d->join_pending && d->pos < total && !track_has(t, (int64_t)d->pos)) {
            d->lr_active = 1; lowres_cursor_reset(&d->lr_cur); d->lr_t0 = g_eng.clock; d->declick = 0;
            atomic_fetch_add(&d->lr_starts, 1);
            if (t->cache) pcmcache_urgent(t->cache, (int64_t)d->pos);
        }
        if (d->lr_active) {
            double sp = (1 + d->tempo) * d->pll; if (d->reverse) sp = -sp;
            int64_t span = (int64_t)(fabs(sp) * n) + 8;
            int64_t from = sp >= 0 ? (int64_t)d->pos - 1 : (int64_t)(d->pos + sp * n) - 4;
            if (!t->lowres || !d->playing || resident_ahead(t, from < 0 ? 0 : from, span) >= span) {
                enum { XF = 256 };                         /* full quality is there: crossfade into it */
                float lr[XF]; int x = n < XF ? n : XF;
                double p = d->pos;
                for (int i = 0; i < x; i++) { lr[i] = t->lowres ? lowres_read(t->lowres, &d->lr_cur, (int64_t)p) : 0.f; p += sp; }
                d->lr_log_ms = (double)(g_eng.clock - d->lr_t0) * 1000.0 / g_eng.rate;
                atomic_fetch_add(&d->lr_n, 1);
                d->lr_active = 0;                          /* the fade-in, if still running, goes on */
                deck_render(d, o, n);
                for (int i = 0; i < x; i++) { float w = (float)i / x; o[2 * i] = lr[i] * (1 - w) + o[2 * i] * w; o[2 * i + 1] = lr[i] * (1 - w) + o[2 * i + 1] * w; }
                return;
            }
            for (int i = 0; i < n; i++) {
                float v = lowres_read(t->lowres, &d->lr_cur, (int64_t)d->pos);
                if (d->declick < 1.f) { v *= d->declick; d->declick += 1.f / 96.f; if (d->declick > 1.f) d->declick = 1.f; }   /* fade in like every jump */
                o[2 * i] = o[2 * i + 1] = v;
                d->pos += sp;
                if (d->pos < 0) d->pos = 0;
                if (d->pos >= total) { d->pos = (double)total; d->playing = 0; d->lr_active = 0; break; }
            }
            d->cur_speed = sp;
            return;
        }
    }

    /* backspin: the platter is flicked backwards (0.06 s), then slows to a
     * stop with friction (1.4 s in all) and the deck pauses there */
    int req = atomic_load_explicit(&d->spin_req, memory_order_relaxed);
    if (req != d->spin_seen) {
        d->spin_seen = req;
        if (d->playing) { d->spin = 1; d->spin_t = 0; d->spin_v0 = d->cur_speed > 0 ? (float)d->cur_speed : 1.f; }
    }
    if (d->spin && !d->playing) d->spin = 0;              /* PLAY pressed during the spin */

    /* stem levels glide towards level x mute, over the mute fade */
    float sg0[NSTEMS];
    if (t->stem) {
        double fade = 0.015 * g_eng.rate;
        if (g_eng.stem_fade != STEM_FADE_SHORT) {
            static const double BEATS[NSTEMFADE] = { 0, 0.25, 0.5, 1, 2 };
            double bpm = deck_bpm(d) > 0 ? deck_bpm(d) : 120;
            fade = BEATS[g_eng.stem_fade] * 60.0 / bpm * g_eng.rate;
        }
        float stp = (float)(n / fade);
        for (int k = 0; k < NSTEMS; k++) {
            float tg = d->stem_mute[k] ? 0.f : d->stem_vol[k];
            sg0[k] = d->stem_g[k];
            if (d->stem_g[k] < tg) { d->stem_g[k] += stp; if (d->stem_g[k] > tg) d->stem_g[k] = tg; }
            else if (d->stem_g[k] > tg) { d->stem_g[k] -= stp; if (d->stem_g[k] < tg) d->stem_g[k] = tg; }
        }
        g_rg = d->stem_g; g_rgd = d->id;
    }

    double platter=0; int dvs=dvs_render(d,n,&platter);
    float j = dvs || d->follow?0:d->jog, aj = fabsf(j);   /* (the host's speed has the jog in it) */
    int scrub = (!d->playing || d->vinyl) && aj > 0.10f;
    if (scrub && d->slip && d->playing) slip_start(d,ACT_VINYL);
    else slip_end(d,ACT_VINYL);
    if (d->slipping && d->playing) d->slip_pos+=n*(1+d->tempo)*d->pll;
    if (!d->playing && !scrub) { d->ws_active = 0; d->cur_speed = 0; return; }

    double speed; float gain = 1.f;
    if (dvs) speed=platter;
    else if (d->spin) {
        const float T = 1.4f, A = 0.06f, V = 3.0f;
        float t = d->spin_t;
        if (t < A) speed = d->spin_v0 + (-V - d->spin_v0) * (t / A);
        else { float u = (t - A) / (T - A); speed = -V * powf(1 - (u > 1 ? 1 : u), 1.6f); gain = u > 0.66f ? (1 - u) * 3 : 1; }
        gain *= 1.f / (1.f + (float)fabs(speed) / 4.f) * 1.3f;
        d->spin_t += (float)n / g_eng.rate;
        if (d->spin_t >= T) {
            d->spin = 0; d->playing = 0; d->cue_preview = 0; d->ws_active = 0; d->cur_speed = 0;
            atomic_fetch_add(&d->jumps, 1);
            return;
        }
    } else if (scrub) {
        float m = (aj - 0.10f) / 0.90f;
        speed = copysign(0.12 + 2.0 * m * m + 14.0 * m * m * m * m, j);
        gain = 1.f / (1.f + (float)fabs(speed) / 3.f);
    } else {
        double bend = aj > 0.06f ? 1 + copysign(pow((aj - 0.06) / 0.94, 1.6), j) * 0.10 : 1;
        speed = (1 + d->tempo) * bend * d->pll;
    }
    if (d->reverse && !dvs) speed=-fabs(speed);
    d->cur_speed = speed;

    double ratio=shift_ratio[d->key_shift+12],stretch=speed/ratio;
    if (d->keylock && !dvs && !d->reverse && !scrub && !d->spin &&
        (!d->loop_on || d->loop_end-d->loop_start>WS_HS*stretch)) {
        if (!d->ws_active) { ws_reset(&d->ws, d->pos); d->ws_active = 1; }
        if (d->key_shift) shift_render(d,o,n,stretch,ratio);
        else for (int i = 0; i < n; i++) {
            if (d->ws.out_read >= d->ws.out_avail) ws_step(d, speed);
            o[2 * i]     = d->ws.out[2 * d->ws.out_read];
            o[2 * i + 1] = d->ws.out[2 * d->ws.out_read + 1];
            d->ws.out_read++;
        }
        /* audible position: output sample k of a step maps to base + k*speed,
         * and in_pos = base + WS_HS*speed, so what is sounding now is: */
        d->pos = d->ws.in_pos - (d->ws.out_avail - d->ws.out_read - d->ws.fraction) * stretch;
        if (d->pos < 0) d->pos = 0;
        if (done && d->ws.in_pos >= total) { d->playing = 0; d->cue_preview = 0; d->pos = (double)total; d->ws_active = 0; d->cur_speed = 0; atomic_fetch_add(&d->jumps, 1); }
    } else {
        d->ws_active = 0;
        int64_t ready = atomic_load_explicit(&t->frames_ready, memory_order_acquire);
        for (int i = 0; i < n; i++) {
            double p = d->pos;
            int64_t ip = (int64_t)floor(p);
            float fr = (float)(p - ip);
            if (t->stem) {                              /* stems: levels move sample by sample */
                float gk[NSTEMS], u = (float)(i + 1) / n;
                for (int k = 0; k < NSTEMS; k++) gk[k] = sg0[k] + (d->stem_g[k] - sg0[k]) * u;
                g_rg = gk;
                StemMix *m = stem_mix_sync(t);          /* steady levels: gk == stem_g, the cache holds */
                float y[4][2];
                for (int q = 0; q < 4; q++) {
                    int64_t f = ip - 1 + q;
                    if (f >= 0 && f < ready) stem_frame(m, t, f, &y[q][0], &y[q][1]); else y[q][0] = y[q][1] = 0;
                }
                g_rg = d->stem_g;
                for (int ch = 0; ch < 2; ch++) {
                    float a = -0.5f * y[0][ch] + 1.5f * y[1][ch] - 1.5f * y[2][ch] + 0.5f * y[3][ch];
                    float b = y[0][ch] - 2.5f * y[1][ch] + 2.f * y[2][ch] - 0.5f * y[3][ch];
                    float c = -0.5f * y[0][ch] + 0.5f * y[2][ch];
                    o[2 * i + ch] = (((a * fr + b) * fr + c) * fr + y[1][ch]) * gain;
                }
                goto advance;
            }
            if (track_run(t, ip - 1, 4) == 4) {             /* ip-1 .. ip+2 decoded, in one chunk */
                const int16_t *c = t->chunk[ip >> CHUNK_SHIFT] + (((ip - 1) & CHUNK_MASK) << 1);
                const float sc = 1.0f / 32768.0f;
                for (int ch = 0; ch < 2; ch++) {
                    float y0 = c[ch] * sc, y1 = c[2 + ch] * sc, y2 = c[4 + ch] * sc, y3 = c[6 + ch] * sc;
                    float a = -0.5f * y0 + 1.5f * y1 - 1.5f * y2 + 0.5f * y3;
                    float b = y0 - 2.5f * y1 + 2.f * y2 - 0.5f * y3;
                    float cc = -0.5f * y0 + 0.5f * y2;
                    o[2 * i + ch] = (((a * fr + b) * fr + cc) * fr + y1) * gain;
                }
                goto advance;
            }
            for (int ch = 0; ch < 2; ch++) {
                float y0 = track_sample(t, ip - 1, ch), y1 = track_sample(t, ip, ch);
                float y2 = track_sample(t, ip + 1, ch), y3 = track_sample(t, ip + 2, ch);
                float a = -0.5f * y0 + 1.5f * y1 - 1.5f * y2 + 0.5f * y3;
                float b = y0 - 2.5f * y1 + 2.f * y2 - 0.5f * y3;
                float c = -0.5f * y0 + 0.5f * y2;
                o[2 * i + ch] = (((a * fr + b) * fr + c) * fr + y1) * gain;
            }
        advance:
            d->pos += speed;
            if (d->loop_on && speed > 0 && d->pos >= d->loop_end) { d->pos -= d->loop_end - d->loop_start; atomic_fetch_add(&d->jumps, 1); }
            if (d->pos < 0) { d->pos = 0; d->cur_speed = 0; break; }
            if (done && d->pos >= total) {
                d->pos = (double)total; d->playing = 0; d->cue_preview = 0; d->cur_speed = 0;
                atomic_fetch_add(&d->jumps, 1);
                break;
            }
        }
    }
    /* de-click after jumps */
    if (d->declick < 1.f) {
        for (int i = 0; i < n; i++) {
            o[2 * i] *= d->declick; o[2 * i + 1] *= d->declick;
            d->declick += 1.f / 96.f; if (d->declick > 1.f) d->declick = 1.f;
        }
    }
}

/* ---- sync: follow the other deck's tempo, lock the phase ---------------- */

static void jump_to(Deck *d, double pos);

static void sync_update(Deck *d, Deck *lead) {
    if (d->follow) return;                                /* deck_follow() sets tempo and pll */
    d->pll = 1.0;
    d->phase_err = 0;
    if (!d->sync || d->reverse || d->slipping) return;
    /* In single-deck mode only deck A follows the remote peer; a library
     * host rendering deck B in the background still syncs deck B to deck A
     * locally. So "remote" applies to deck 0, never to deck 1. */
    int remote = layout_single_deck() && d == &g_eng.deck[0];
    if (!analysed(d->track) || (remote ? g_eng.peer_bpm<=0 : !analysed(lead->track))) return;
    double lead_bpm = remote ? g_eng.peer_bpm : lead->track->bpm * (1 + lead->tempo);
    double r = lead_bpm / d->track->bpm, best = r, mult = 1;
    if (!g_set.sync_lock) {
        if (fabs(r * 2 - 1) < fabs(best - 1)) { best = r * 2; mult = 2; }
        if (fabs(r / 2 - 1) < fabs(best - 1)) { best = r / 2; mult = 0.5; }
    }
    double tempo = best - 1;
    if (tempo > d->range) tempo = d->range;
    if (tempo < -d->range) tempo = -d->range;
    d->tempo = tempo;
    if (mult != 1 || !d->playing || !(remote ? g_eng.peer_playing : lead->playing) || d->loop_on || d->spin || (!remote && lead->spin)) return;
    double phase = remote ? g_eng.peer_phase+(now_seconds()-g_eng.peer_time)*lead_bpm/60 : deck_beat_phase(lead);
    double e = phase - deck_beat_phase(d);
    e -= floor(e + 0.5);                                  /* -0.5 .. 0.5 beats */
    d->phase_err = (float)e;
    double c = e * 0.9;
    if (c > 0.03) c = 0.03; if (c < -0.03) c = -0.03;
    d->pll = 1 + c;
}

static double quant_start_frames(const Deck *d, const Deck *lead, double ph_d, double ph_l);

/* ---- crossfader curves --------------------------------------------------
 * Every curve is smooth (no corners) so a fast cut never clicks:
 *   SMOOTH   equal power (sin/cos): constant loudness through the blend
 *   BLEND    straight linear fade: a gentle dip in the middle
 *   FULL     dipless: both decks at full until the centre, then a cosine
 *            fall-off -- long mixes with no volume hole
 *   SLOPE    both full for the outer thirds, an equal-power S in the middle
 *            third: transitions happen only around the centre
 *   CUT      scratch: the far deck opens within the last 4 % of travel,
 *            through a tiny raised-cosine so it still never clicks */
const char *XCURVE_NAMES[NXCURVES] = { "SMOOTH", "BLEND", "FULL", "SLOPE", "CUT" };

static float ramp_cos(float t) {           /* 0..1 -> 0..1, zero slope at both ends */
    if (t <= 0) return 0; if (t >= 1) return 1;
    return 0.5f - 0.5f * fast_cosf_q(3.14159265f * t);
}
void xfade_gains(int c, float x, float *a, float *b) {
    if (x < 0) x = 0; if (x > 1) x = 1;
    switch (c) {
    case 1: *a = 1 - x; *b = x; break;
    case 2: *a = x <= .5f ? 1 : fast_cosf_q((x - .5f) * 3.14159265f);
            *b = x >= .5f ? 1 : fast_cosf_q((.5f - x) * 3.14159265f); break;
    case 3: {
        float t = (x - 1.f / 3) * 3; if (t < 0) t = 0; if (t > 1) t = 1;
        float s = ramp_cos(t);
        *a = fast_cosf_q(s * 1.57079633f); *b = fast_sinf_q(s * 1.57079633f); break;
    }
    case 4: *a = 1 - ramp_cos((x - 0.96f) / 0.04f); *b = ramp_cos(x / 0.04f); break;
    default: *a = fast_cosf_q(x * 1.57079633f); *b = fast_sinf_q(x * 1.57079633f); break;
    }
    if (*a < 0) *a = 0; if (*b < 0) *b = 0;
}

/* ---- the whole signal path --------------------------------------------- */

/* ---- auto-gain -------------------------------------------------------------
 * A static level per track, from the loudness the analyser measured: target
 * minus the track's loudness (its loud parts by default), cut as far as
 * needed (to max cut), lifted only a little (max boost) and never past the
 * track's own sample peak (-1 dBFS), so boosting cannot add clipping.
 * Nothing is measured live: the value is fixed per track, so the level can
 * never pump or "react" during a set. */
float autogain_db(const Track *t) {
    if (!g_eng.ag_on || !t || atomic_load_explicit(&t->loud_ok, memory_order_acquire) != 1) return 0;
    int m = g_eng.ag_mode;
    float L = m == AGM_WHOLE || m < 0 || m >= NAGM ? t->lufs : t->lufs_top[m - AGM_TOP50];
    float g = g_eng.ag_target - L;
    if (g > g_eng.ag_boost) g = g_eng.ag_boost;
    if (g > 0) { float room = -1.f - t->peak_db; if (room < 0) room = 0; if (g > room) g = room; }
    if (g < -g_eng.ag_cut) g = -g_eng.ag_cut;
    return g;
}

void deck_trim(Deck *d, float db) {
    d->trim_db = db < -12 ? -12 : db > 12 ? 12 : db;
}

void master_manual(float db) {
    if (db < -12) db = -12; if (db > 6) db = 6;
    g_eng.master_db = db;
    g_eng.master_gain = fast_db2lin(db);
}

/* ---- master stage -------------------------------------------------------------
 * The summed decks -> manual + auto master gain -> soft limiter.
 * Master auto-gain is a slow leveler on the 3 s short-term loudness
 * (BS.1770 K-weighted) of the sum BEFORE the master gain, so it never chases
 * itself: it moves only when the music is near the target (within 8 LU), so
 * breakdowns, quiet intros and silence hold the gain where it is; a dead band
 * of 1 LU keeps it still in normal playing, and it moves at a fixed slow rate
 * (cuts twice as fast as lifts), so it can never pump or jump. */
static inline float bq2(Biquad2 *q, float x) {
    float y = q->b0 * x + q->z1;
    q->z1 = q->b1 * x - q->a1 * y + q->z2;
    q->z2 = q->b2 * x - q->a2 * y;
    return y;
}

static void master_kw_init(void) {
    double rate = g_eng.rate;
    double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
    double K = tan(M_PI * f0 / rate), Vh = pow(10, G / 20), Vb = pow(Vh, 0.4996667741545416), a0 = 1 + K / Q + K * K;
    Biquad2 sh = { (float)((Vh + Vb * K / Q + K * K) / a0), (float)(2 * (K * K - Vh) / a0), (float)((Vh - Vb * K / Q + K * K) / a0),
                   (float)(2 * (K * K - 1) / a0), (float)((1 - K / Q + K * K) / a0), 0, 0 };
    f0 = 38.13547087602444; Q = 0.5003270373238773; K = tan(M_PI * f0 / rate); a0 = 1 + K / Q + K * K;
    Biquad2 hp = { 1, -2, 1, (float)(2 * (K * K - 1) / a0), (float)((1 - K / Q + K * K) / a0), 0, 0 };
    for (int c = 0; c < 2; c++) { g_eng.mg_kw[c][0] = sh; g_eng.mg_kw[c][1] = hp; }
    g_eng.mg_acc = 0; g_eng.mg_n = 0; g_eng.mg_ri = g_eng.mg_rn = 0;
}

static void master_stage(float *o, int n, int any_playing) {
    /* measure (every sample; ~10 float ops) */
    int blk = g_eng.rate / 10;
    for (int i = 0; i < n; i++) {
        float l = bq2(&g_eng.mg_kw[0][1], bq2(&g_eng.mg_kw[0][0], o[2 * i]));
        float r = bq2(&g_eng.mg_kw[1][1], bq2(&g_eng.mg_kw[1][0], o[2 * i + 1]));
        g_eng.mg_acc += l * l + r * r;
        if (++g_eng.mg_n >= blk) {
            g_eng.mg_ring[g_eng.mg_ri] = (float)(g_eng.mg_acc / g_eng.mg_n);
            g_eng.mg_ri = (g_eng.mg_ri + 1) % 30; if (g_eng.mg_rn < 30) g_eng.mg_rn++;
            g_eng.mg_acc = 0; g_eng.mg_n = 0;
            float z = 0; for (int k = 0; k < g_eng.mg_rn; k++) z += g_eng.mg_ring[k];
            z /= g_eng.mg_rn > 0 ? g_eng.mg_rn : 1;
            float L = z > 1e-10f ? -0.691f + 10.f * log10f(z) : -100.f;
            g_eng.mg_lufs = L;
            /* leveler step, 10x a second */
            float cur = g_eng.mg_auto, want = cur;
            if (!g_eng.mg_on) want = 0;
            else if (any_playing && g_eng.mg_rn >= 30 && L > g_eng.mg_target - 8) {
                want = g_eng.mg_target - L;
                if (want > g_eng.mg_boost) want = g_eng.mg_boost;
                if (want < -g_eng.mg_cut) want = -g_eng.mg_cut;
                if (want > cur && L < g_eng.mg_target - 4) want = cur;   /* lift only on full-level music, never a breakdown */
                if (fabsf(want - cur) < 1.f) want = cur;          /* dead band */
            }
            static const float UP[3] = { 0.15f, 0.4f, 1.f };   /* dB per second */
            float up = UP[g_eng.mg_speed < 0 || g_eng.mg_speed > 2 ? 0 : g_eng.mg_speed] * 0.1f, dn = 2 * up;
            if (!g_eng.mg_on) up = dn = 0.3f;                    /* switched off: glide home */
            if (want > cur) cur = cur + up > want ? want : cur + up;
            else if (want < cur) cur = cur - dn < want ? want : cur - dn;
            g_eng.mg_auto = cur;
        }
    }
    /* apply manual + auto, ramped */
    float g1 = fast_db2lin(g_eng.master_db + g_eng.mg_auto), g0 = g_eng.mg_g;
    g_eng.mg_g = g1;
    if (g0 != 1.f || g1 != 1.f) {
        float gs = (g1 - g0) / n;
        for (int i = 0; i < n; i++) { float g = g0 + gs * (i + 1); o[2 * i] *= g; o[2 * i + 1] *= g; }
    }
}

/* deck input gain, per sub-block: auto part + GAIN knob, ramped per sample.
 * The auto part only moves while the deck is audible when the track's value
 * changes under it (analysis finished after loading, settings changed); it
 * then glides at 3 dB/s, or waits for the deck to stop (Settings). */
static void gain_stage(Deck *d, float *buf, int n, int audible) {
    float tgt = autogain_db(d->track);
    if (d->track != d->ag_trk) { d->ag_trk = d->track; if (!audible) d->ag_cur = tgt; }
    if (!audible) d->ag_cur = tgt;
    else if (!g_eng.ag_live && d->ag_cur != tgt) {
        float st = 3.f * n / g_eng.rate;
        if (fabsf(tgt - d->ag_cur) <= st) d->ag_cur = tgt; else d->ag_cur += tgt > d->ag_cur ? st : -st;
    }
    float tr = strip(d)->trim_db, a = 1.f - fast_expf(-(float)n / (0.03f * g_eng.rate));
    d->trim_cur += (tr - d->trim_cur) * a;
    if (fabsf(tr - d->trim_cur) < 0.01f) d->trim_cur = tr;
    float db = d->ag_cur + d->trim_cur;
    float g1 = fast_db2lin(db), g0 = d->g_lin;
    d->g_lin = g1; d->ag_ui = d->ag_cur; d->gain_ui = db;
    if (g0 == 1.f && g1 == 1.f) return;
    float gs = (g1 - g0) / n;
    for (int i = 0; i < n; i++) { float g = g0 + gs * (i + 1); buf[2 * i] *= g; buf[2 * i + 1] *= g; }
}

/* Keep the chosen bus until it becomes occupied. Reserve quantized starts
 * and held cues too, so a pending transport action always wins. */
static int preview_route(void) {
    int first=atomic_load(&g_eng.preview_route)==1?0:1;
    for (int i=0;i<2;i++) {
        int k=first^i;
        Deck *d=&g_eng.deck[k];
        if (!d->playing && !d->cue_preview && !d->play_wait) return k+1;
    }
    return 3;
}

void engine_render(float *out, int frames) {
    Uint64 t0 = SDL_GetPerformanceCounter();
    static int remote_sync_seen;
    const int split=split_decks(g_eng.out_mode);
    /* A connected dual controller has no local audio owner. Skip duplicate
     * DSP but keep publishing the display clock below. */
    int controller=layout_double_multiplayer() && remote_library_client() && link_connected();
    /* The legacy two-device path can assign either controller side while the
     * temporary copy is still parked on its requested deck. */
    int local_cue=remote_library_client() && g_set.sharing==3 &&
                  (g_eng.deck[0].track || g_eng.deck[1].track);
    float db[SUB * 2];
    /* the fader is smoothed (~12 ms) and its gains ramped per sample, so
     * D-pad steps and fast cuts glide instead of stepping */
    float sa = 1.f - fast_expf(-(float)SUB / (0.012f * g_eng.rate));
    float pa, pb; xfade_gains(g_eng.xcurve, g_eng.xf_s, &pa, &pb);
    /* A library host renders both decks even with a single-deck layout, so it
     * keeps the crossfader instead of forcing deck A only. */
    if (layout_single_deck() && !serves_library()) { pa = 1; pb = 0; }
    for (int off = 0; off < frames; off += SUB) {
        int n = frames - off < SUB ? frames - off : SUB;
        g_eng.xf_s += (g_eng.xfade - g_eng.xf_s) * sa;
        if (fabsf(g_eng.xfade - g_eng.xf_s) < 1e-4f) g_eng.xf_s = g_eng.xfade;
        float na, nb; xfade_gains(g_eng.xcurve, g_eng.xf_s, &na, &nb);
        if (layout_single_deck() && !serves_library()) { na = 1; nb = 0; }
        float *o = out + off * 2, *q = g_cue + off * 2;
        memset(o, 0, sizeof(float) * 2 * n);
        memset(q, 0, sizeof(float) * 2 * n);
        if (controller) continue;
        if (layout_single_deck()) {
            sync_update(&g_eng.deck[0], &g_eng.deck[1]);
            /* A master hand-off is the network equivalent of pressing SYNC
             * on the other local deck: snap a large phase error once, then
             * let the same PLL used by dual-deck mode make fine corrections. */
            if (g_eng.deck[0].sync && !g_eng.deck[0].follow && !remote_sync_seen && g_eng.peer_playing &&
                fabs(g_eng.deck[0].phase_err) > .06 && !g_eng.deck[0].loop_on)
                jump_to(&g_eng.deck[0], fmin(total_frames(g_eng.deck[0].track),
                    g_eng.deck[0].pos + g_eng.deck[0].phase_err * beat_frames(&g_eng.deck[0])));
            remote_sync_seen = g_eng.deck[0].sync;
            /* A library host still renders deck B (below), so sync it to
             * deck A locally instead of leaving its PLL floating. */
            if (serves_library())
                sync_update(&g_eng.deck[1], &g_eng.deck[0]);
        }
        if (!layout_single_deck()) {
            sync_update(&g_eng.deck[0], &g_eng.deck[1]);
            sync_update(&g_eng.deck[1], &g_eng.deck[0]);
        }
        double phs[2];                                  /* beat phases at the sub-block start */
        for (int k = 0; k < 2; k++) phs[k] = deck_has_grid(&g_eng.deck[k]) ? deck_beat_phase(&g_eng.deck[k]) : -1e9;
        for (int k = 0; k < 2; k++) {
            Deck *d = &g_eng.deck[k];
            if (k && layout_single_deck() && !serves_library() && !local_cue) break;
            double ph0 = phs[k];
            if (d->play_wait && !d->playing) {
                double f = quant_start_frames(d, &g_eng.deck[!k], phs[k], phs[!k]);
                int s = f < 0 ? 0 : (int)floor(f + 0.5);
                if (s < n) {                            /* the beat lands in this sub-block */
                    d->play_wait = 0; d->playing = 1; d->declick = 0;
                    atomic_fetch_add(&d->jumps, 1);
                    memset(db, 0, sizeof(float) * 2 * s);
                    deck_render(d, db + 2 * s, n - s);
                } else memset(db, 0, sizeof(float) * 2 * n);
            } else {
                if (d->playing) d->play_wait = 0;
                deck_render(d, db, n);
            }
            gain_stage(d, db, n, d->playing || d->cue_preview);
            eq_run(d, db, n, g_eng.rate);                  /* deck -> GAIN -> EQ -> FX -> cue / fader */
            double bpm = deck_bpm(d);
            fx_process(&d->fx[0], g_eng.fx_type[k][0], d->fx_amt[0], db, n, bpm, ph0, g_eng.rate);
            fx_process(&d->fx[1], g_eng.fx_type[k][1], d->fx_amt[1], db, n, bpm, ph0, g_eng.rate);
            hpf_run(d, db, n, g_eng.rate);
            /* headphone cue: after the FX, before the channel fader */
            float pt = g_eng.pfl[k] ? 1.f : 0.f, pg = g_eng.pfl_g[k];
            if (!split && (pt > 0 || pg > 0)) {
                float st = 1.f / (0.005f * g_eng.rate);
                for (int i = 0; i < n; i++) {
                    if (pg < pt) { pg += st; if (pg > pt) pg = pt; } else if (pg > pt) { pg -= st; if (pg < pt) pg = pt; }
                    q[2 * i] += db[2 * i] * pg; q[2 * i + 1] += db[2 * i + 1] * pg;
                }
                g_eng.pfl_g[k] = pg;
            }
            float g0 = d->volume * d->volume * (k == 0 ? pa : pb);
            float g1 = d->volume * d->volume * (k == 0 ? na : nb);
            /* In external mixer mode the two stereo buses carry A and B.
             * Keep channel processing and bypass the internal crossfader. */
            float *bus=split && k?q:o;
            if (split) g0=g1=d->volume*d->volume;
            if (d->follow) g0=g1=0;                          /* the host plays the master; here only the cue */
            float gs = (g1 - g0) / n, pk = 0;
            for (int i = 0; i < n; i++) {
                float g = g0 + gs * (i + 1);
                float v0 = db[2 * i] * g, v1 = db[2 * i + 1] * g;
                bus[2 * i] += v0; bus[2 * i + 1] += v1;
                float av = fabsf(v0) > fabsf(v1) ? fabsf(v0) : fabsf(v1); if (av > pk) pk = av;
            }
            if (pk > d->vu) d->vu = pk;
        }
        pa = na; pb = nb;
        /* grid editor preview + metronome */
        Track *et = g_eng.ed_track;
        int route=split && et?preview_route():0;
        if (et) {
            if (g_eng.preview_route!=route) g_eng.preview_route=route;
            if (route>=3) g_eng.ed_playing=0;
        }
        if (et && g_eng.ed_playing) {
            int64_t total = total_frames(et);
            int done = atomic_load_explicit(&et->decode_state, memory_order_acquire) == 1;
            int grid = g_eng.ed_metro && analysed(et);
            double bf = grid ? 60.0 / et->bpm * et->rate : 1, fo = grid ? et->first_beat * et->rate : 0;
            static float cdec; if (cdec == 0) cdec = fast_expf(-1.f / (0.012f * g_eng.rate));
            /* with a headphone output, the preview plays there (the master keeps
             * playing the decks); a single stereo output plays it on the master */
            int on_cue = split ? route==2 : g_eng.out_mode != OUT_STEREO || editor_local_preview_active();   /* (a client has no master) */
            float *eo = on_cue ? q : o;
            float mg = 0.75f * fast_db2lin(autogain_db(et));
            for (int i = 0; i < n; i++) {
                int64_t f = (int64_t)g_eng.ed_pos;
                if (f >= total) { if (done) g_eng.ed_playing = 0; break; }
                float l = track_sample(et, f, 0), r = track_sample(et, f, 1);
                if (grid) {
                    long k = (long)floor((f - fo) / bf);
                    if (k != g_eng.ed_last_beat) {
                        if (k == g_eng.ed_last_beat + 1 && f >= fo) {
                            g_eng.ed_ck_env = 1; g_eng.ed_ck_ph = 0;
                            g_eng.ed_ck_inc = (grid_beat_in_bar(k, et->bar_phase) == 0 ? 1760.f : 1175.f) / g_eng.rate;
                        }
                        g_eng.ed_last_beat = k;
                    }
                }
                float ck = 0;
                if (g_eng.ed_ck_env > 1e-4f) {
                    ck = fast_sin_full(g_eng.ed_ck_ph) * g_eng.ed_ck_env * 0.45f;
                    g_eng.ed_ck_ph += g_eng.ed_ck_inc; if (g_eng.ed_ck_ph >= 1) g_eng.ed_ck_ph -= 1;
                    g_eng.ed_ck_env *= cdec;
                }
                eo[2 * i] += (l * 0.9f + ck) * mg; eo[2 * i + 1] += (r * 0.9f + ck) * mg;
                g_eng.ed_pos += 1;
            }
        }
        /* Share Library keeps one audio owner. Host is authoritative; if the
         * host disappears, Deck A becomes the audible fallback. Deck B never
         * becomes an accidental second output. */
        int suppress_local = 0;
        if (g_set.sharing == 3) {
            if (g_set.wifi_topology == 2) suppress_local = link_connected();
            else if (g_set.wifi_topology == 3) suppress_local = 1;
            else if (g_set.wifi_topology == 0 && g_set.role == 1) suppress_local = 1;
        }
        if (suppress_local) {
            memset(o, 0, sizeof(float) * 2 * n);
            if (!local_cue) memset(q, 0, sizeof(float) * 2 * n);
        }
        if (split) {
            /* No shared loudness detector: gain on one deck must never
             * pump the other deck. Limit each sample independently. */
            float kn=g_eng.lim_knee, kr=1.f-kn, pk=0;
            for (int k=0;k<2;k++) {
                float *bus=k?q:o;
                for (int i=0;i<2*n;i++) {
                    float x=bus[i]*g_eng.master_gain, ax=fabsf(x);
                    if (ax>kn) x=copysignf(kn+kr*fast_tanhf((ax-kn)/kr),x);
                    bus[i]=x;
                    if (fabsf(x)>pk) pk=fabsf(x);
                }
            }
            if (pk>g_eng.master_vu) g_eng.master_vu=pk;
            continue;
        }
        master_stage(o, n, !suppress_local && (g_eng.deck[0].playing || g_eng.deck[1].playing));
        /* soft limiter: linear below the knee, tanh above it, never past 0 dBFS */
        float mpk = 0, kn = g_eng.lim_knee, kr = 1.f - kn, ki = 1.f / kr;
        for (int i = 0; i < n * 2; i++) {
            float x = o[i], ax = fabsf(x);
            if (ax > kn) { float y = kn + kr * fast_tanhf((ax - kn) * ki); o[i] = x < 0 ? -y : y; ax = y; }
            if (ax > mpk) mpk = ax;
        }
        if (mpk > g_eng.master_vu) g_eng.master_vu = mpk;
        /* The library-sharing client has no local master.  Its temporary copy
         * is nevertheless rendered into q for the headphone cue path.  In the
         * normal stereo device mode, make that cue bus the device output; the
         * host remains the only master renderer. */
        if (local_cue && suppress_local && g_set.client_cue_output && g_eng.out_mode == OUT_STEREO)
            memcpy(o, q, sizeof(float) * 2 * n);

        /* cue output = cue bus blended with the master, at the headphone level.
         * With no deck cue on, the headphones simply play the master; pressing
         * any deck's cue switches to cue listening (blended by the cue / master
         * mix setting). The change glides over 20 ms, so it never clicks. */
        if (g_eng.out_mode != OUT_STEREO) {
            int ed_cue = g_eng.ed_track && g_eng.ed_playing;     /* grid editor preview counts as a cue */
            float mt = g_eng.pfl[0] || g_eng.pfl[1] || ed_cue || !g_eng.hp_auto ? g_eng.cue_mix : 1.f;
            float m = g_eng.hp_mix, lv = g_eng.cue_level, ms = 1.f / (0.02f * g_eng.rate);
            for (int i = 0; i < n; i++) {
                if (m < mt) { m += ms; if (m > mt) m = mt; } else if (m > mt) { m -= ms; if (m < mt) m = mt; }
                for (int c = 0; c < 2; c++) {
                    float x = (q[2 * i + c] * (1.f - m) + o[2 * i + c] * m) * lv, ax = fabsf(x);
                    if (ax > 0.8f) { float y = 0.8f + 0.2f * fast_tanhf((ax - 0.8f) / 0.2f); x = x < 0 ? -y : y; }
                    q[2 * i + c] = x;
                }
            }
            g_eng.hp_mix = m;
        }
    }
    g_eng.clock += frames;
    double dt = (double)(SDL_GetPerformanceCounter() - t0) / SDL_GetPerformanceFrequency();
    double blk = (double)frames / g_eng.rate;
    g_eng.cb_load = g_eng.cb_load * 0.95 + 0.05 * (dt / blk);

    /* publish positions for the display, seqlock style */
    atomic_fetch_add_explicit(&g_eng.ui_seq, 1, memory_order_acq_rel);
    for (int k = 0; k < 2; k++) {
        Deck *d = &g_eng.deck[k];
        d->ui_pos = d->pos;
        d->ui_speed = d->playing || fabs(d->cur_speed) > 0 ? d->cur_speed : 0;
    }
    g_eng.ed_ui_pos = g_eng.ed_pos;
    g_eng.ui_time = now_seconds();
    atomic_fetch_add_explicit(&g_eng.ui_seq, 1, memory_order_acq_rel);
}

/* the editor's display clock: same idea as the decks, speed is 1 or 0 */
double editor_display_pos(double now) {
    static double disp, last_now; static int last_j = -1;
    double p, ts; unsigned s0, s1; int tries = 0;
    do {
        s0 = atomic_load_explicit(&g_eng.ui_seq, memory_order_acquire);
        p = g_eng.ed_ui_pos; ts = g_eng.ui_time;
        s1 = atomic_load_explicit(&g_eng.ui_seq, memory_order_acquire);
    } while ((s0 != s1 || (s0 & 1)) && ++tries < 8);
    int j = atomic_load(&g_eng.ed_jumps);
    if (!g_eng.ed_playing || g_eng.offline || !g_eng.dev || j != last_j) {
        disp = g_eng.ed_playing && g_eng.dev && !g_eng.offline ? p : g_eng.ed_pos;
        last_j = j; last_now = now;
        return disp;
    }
    double age = now - ts; if (age < 0) age = 0; if (age > 0.25) age = 0.25;
    double est = p + g_eng.rate * age;
    double dt = now - last_now; last_now = now; if (dt < 0 || dt > 0.25) dt = 0;
    double pred = disp + g_eng.rate * dt, err = est - pred;
    disp = fabs(err) > g_eng.rate * 0.15 ? est : pred + err * 0.12;
    return disp;
}

/* ---- smooth display clock --------------------------------------------------
 * PulseAudio hands us audio blocks in bursts, so the raw deck position moves
 * in uneven steps. The display runs its own clock at the deck's exact speed
 * and is gently pulled toward the audio estimate; real jumps (cue, loop wrap,
 * beat jump, play/stop) snap. */
double deck_display_pos(int k, double now) {
    static double disp[2], last_now[2];
    static int    last_jumps[2] = { -1, -1 };
    static const Track *last_track[2];
    Deck *d = &g_eng.deck[k];
    double p, sp, ts; unsigned s0, s1; int tries = 0;
    do {
        s0 = atomic_load_explicit(&g_eng.ui_seq, memory_order_acquire);
        p = d->ui_pos; sp = d->ui_speed; ts = g_eng.ui_time;
        s1 = atomic_load_explicit(&g_eng.ui_seq, memory_order_acquire);
    } while ((s0 != s1 || (s0 & 1)) && ++tries < 8);
    if (g_eng.offline || !g_eng.dev || !d->track) { disp[k] = d->pos; last_now[k] = now; return d->pos; }
    int j = atomic_load(&d->jumps);
    double age = now - ts; if (age < 0) age = 0; if (age > 0.25) age = 0.25;
    double est = p + sp * d->track->rate * age;
    double dt = now - last_now[k]; last_now[k] = now;
    if (dt < 0 || dt > 0.25) dt = 0;
    if (j != last_jumps[k] || d->track != last_track[k] || sp == 0) {
        disp[k] = sp == 0 ? d->pos : est;
        last_jumps[k] = j; last_track[k] = d->track;
        return disp[k];
    }
    double pred = disp[k] + sp * d->track->rate * dt;
    double err = est - pred;
    if (fabs(err) > d->track->rate * 0.15) pred = est;       /* lost: snap */
    else pred += err * 0.12;                                  /* gentle pull */
    disp[k] = pred;
    return pred;
}

/* Flush denormals to zero in the audio thread: echo / reverb tails and
 * filter states decay through the subnormal range, where some FPUs crawl. */
static void audio_thread_fp_setup(void) {
#if defined(__aarch64__)
    uint64_t fpcr;
    __asm__ volatile("mrs %0, fpcr" : "=r"(fpcr));
    fpcr |= (1ull << 24);                            /* FZ */
    __asm__ volatile("msr fpcr, %0" :: "r"(fpcr));
#elif defined(__x86_64__)
    unsigned csr; __asm__ volatile("stmxcsr %0" : "=m"(csr));
    csr |= 0x8040;                                   /* FTZ | DAZ */
    __asm__ volatile("ldmxcsr %0" :: "m"(csr));
#endif
#if defined(__linux__) && !defined(__ANDROID__)
    struct sched_param sp = { .sched_priority = 50 };
    pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
#endif
}

/* ---- routing ---------------------------------------------------------------
 * Lay the master (m) and the headphone cue (c) out for the device:
 *   STEREO  master L/R (or mono)
 *   SPLIT   left = master in mono, right = cue in mono (one jack + splitter)
 *   QUAD    channels 1-2 master, 3-4 cue (DJ interfaces with two outputs)
 *   TWO     master here; the cue goes to a second device through a ring */
void engine_arrange(float *dst, const float *m, const float *c, int frames, int ch) {
    int mode = g_eng.out_mode, mono = g_eng.master_mono;
    if (split_decks(mode)) {
        memset(dst,0,sizeof(float)*frames*ch);
        if (ch<2 || (mode==OUT_DECK_QUAD && ch<4)) return;
        int a=mode==OUT_DECK_QUAD && g_eng.pair_swap?2:0;
        for(int i=0;i<frames;i++) {
            float *o=dst+i*ch;
            o[a]=m[2*i]; o[a+1]=m[2*i+1];
            if (ch>=4) { o[2-a]=c[2*i]; o[3-a]=c[2*i+1]; }
        }
        return;
    }
    if (mode == OUT_QUAD && ch < 4) mode = OUT_STEREO;
    for (int i = 0; i < frames; i++) {
        float ml = m[2 * i], mr = m[2 * i + 1], *o = dst + i * ch;
        if (mono || mode == OUT_SPLIT) ml = mr = 0.5f * (ml + mr);
        if (mode == OUT_SPLIT) { o[0] = ml; o[1] = 0.5f * (c[2 * i] + c[2 * i + 1]); }
        else { o[0] = ml; o[1] = mr; }
        if (ch >= 4) {
            if (mode == OUT_QUAD) { o[2] = c[2 * i]; o[3] = c[2 * i + 1]; } else o[2] = o[3] = 0;
            for (int k = 4; k < ch; k++) o[k] = 0;
        } else if (ch == 3) o[2] = 0;
    }
}

static void to_device(Uint8 *stream, const float *src, int samples, int is_float) {
    if (is_float) { memcpy(stream, src, (size_t)samples * 4); return; }
    int16_t *s = (int16_t *)stream;
    for (int i = 0; i < samples; i++) {
        float v = src[i] * 32767.f;
        s[i] = v > 32767.f ? 32767 : v < -32768.f ? -32768 : (int16_t)lrintf(v);
    }
}

/* The headphone device runs with small blocks of its own: the ring decouples
 * it from the master. A USB DAC's own buffer (two blocks plus its USB queue)
 * then shrinks too -- on the R36 Ultra the KM_B2 goes from 52 ms at 940 frames
 * to 19 ms at 256, which more than makes up for the ring. */
#define CUE_BLOCK 256

void engine_set_sync(int ms) {
    if (g_eng.out_mode != OUT_TWO) ms = 0;     /* the setting is for TWO DEVICES (deck outputs stay undelayed) */
    if (ms > 150) ms = 150;
    if (ms < -150) ms = -150;
    g_eng.master_delay_ms = ms > 0 ? ms : 0;
    cuering_set_extra(ms < 0 ? (float)-ms : 0.f);
}

static void cue_cb(void *ud, Uint8 *stream, int len) {
    (void)ud;
    static float buf[8192 * 2];
    static int fp_ready;
    if (!fp_ready) { audio_thread_fp_setup(); fp_ready = 1; }
    int frames = len / (g_eng.cue_float ? 8 : 4);
    if (frames > 8192) { memset(stream,0,len); frames = 8192; }
    cuering_pull(buf, frames);
    to_device(stream, buf, frames * 2, g_eng.cue_float);
}

/* master delay for TWO DEVICES: when the headphones come out later than the
 * master (their device buffers more, or the user's ears say so), delaying the
 * master lines the two up. The other way round goes through the cue ring. The
 * history is kept in every mode so switching the delay on starts cleanly, and
 * a change crossfades from the old delay to the new one over one block. */
#define MD_N 32768
static float g_md[MD_N * 2];
static uint64_t g_md_w;
static int g_md_cur;                                   /* frames */

static void master_delay(float *buf, int frames) {
    int want = g_eng.out_mode == OUT_TWO ? (int)((int64_t)g_eng.master_delay_ms * g_eng.rate / 1000) : 0;
    if (want > MD_N - 8192 - 1) want = MD_N - 8192 - 1;
    for (int i = 0; i < frames; i++) { uint64_t p = (g_md_w + i) & (MD_N - 1); g_md[2 * p] = buf[2 * i]; g_md[2 * p + 1] = buf[2 * i + 1]; }
    if (want != g_md_cur) {
        for (int i = 0; i < frames; i++) {
            float a = (i + 1.f) / frames;
            uint64_t po = (g_md_w + i - g_md_cur) & (MD_N - 1), pn = (g_md_w + i - want) & (MD_N - 1);
            buf[2 * i] = (1 - a) * g_md[2 * po] + a * g_md[2 * pn];
            buf[2 * i + 1] = (1 - a) * g_md[2 * po + 1] + a * g_md[2 * pn + 1];
        }
        g_md_cur = want;
    } else if (want) {
        for (int i = 0; i < frames; i++) {
            uint64_t p = (g_md_w + i - want) & (MD_N - 1);
            buf[2 * i] = g_md[2 * p]; buf[2 * i + 1] = g_md[2 * p + 1];
        }
    }
    g_md_w += frames;
}

static void audio_cb(void *ud, Uint8 *stream, int len) {
    (void)ud;
    static int fp_ready;
    if (!fp_ready) { audio_thread_fp_setup(); fp_ready = 1; }
    int ch = g_eng.out_channels > 0 ? g_eng.out_channels : 2;
    int frames = len / ((g_eng.float_out ? 4 : 2) * ch);
    if (frames > 8192) { memset(stream,0,len); frames = 8192; }
    engine_render(g_mix, frames);
    master_delay(g_mix, frames);
    if (ch == 2 && g_eng.out_mode != OUT_SPLIT && !g_eng.master_mono) {
        to_device(stream, g_mix, frames * 2, g_eng.float_out);          /* the plain case: no copy */
    } else {
        engine_arrange(g_out, g_mix, g_cue, frames, ch);
        to_device(stream, g_out, frames * ch, g_eng.float_out);
    }
    if ((g_eng.out_mode == OUT_TWO || g_eng.out_mode==OUT_DECK_TWO) && g_eng.cue_dev) cuering_push(g_cue, frames);
}

static SDL_AudioDeviceID open_out(const char *name, int channels, int block, SDL_AudioCallback cb, SDL_AudioSpec *have) {
    SDL_AudioSpec want; SDL_zero(want);
    want.freq = g_eng.rate; want.format = AUDIO_F32SYS; want.channels = (Uint8)channels;
    want.samples = (Uint16)(block > 0 ? block : 512); want.callback = cb;
    /* the rate stays fixed (tracks are decoded at it); SDL resamples if needed */
    int fl = SDL_AUDIO_ALLOW_FORMAT_CHANGE | SDL_AUDIO_ALLOW_SAMPLES_CHANGE | (channels > 2 ? SDL_AUDIO_ALLOW_CHANNELS_CHANGE : 0);
    SDL_AudioDeviceID d = SDL_OpenAudioDevice(name && *name ? name : NULL, 0, &want, have, fl);
    if (d && have->format != AUDIO_F32SYS && have->format != AUDIO_S16SYS) {
        SDL_CloseAudioDevice(d);
        want.format = AUDIO_S16SYS;
        d = SDL_OpenAudioDevice(name && *name ? name : NULL, 0, &want, have, fl & ~SDL_AUDIO_ALLOW_FORMAT_CHANGE);
    }
    return d;
}

void engine_routing_apply(const char *master, const char *cue) {
    if (g_eng.dev) { SDL_CloseAudioDevice(g_eng.dev); g_eng.dev = 0; }
    if (g_eng.cue_dev) { SDL_CloseAudioDevice(g_eng.cue_dev); g_eng.cue_dev = 0; }
    g_eng.out_mode=g_set.out_mode;
    /* A library-sharing client has no master bus of its own.  Its explicit
     * client-cue setting sends the temporary cue copy to the selected master
     * device (system default or out_dev), while the host remains authoritative. */
    if (remote_library_client() && g_set.client_cue_output) g_eng.out_mode=OUT_STEREO;
    g_eng.pair_swap=g_set.pair_swap;
    engine_set_sync(g_set.hp_sync);                  /* off outside TWO DEVICES */
    g_eng.dev_name[0]=g_eng.cue_name[0]=0;
    int quad=g_eng.out_mode==OUT_DECK_QUAD, two=g_eng.out_mode==OUT_DECK_TWO;
    g_eng.preview_route=quad || two?4:0;
    if (g_eng.ed_track) g_eng.ed_playing=0;
    int chans = quad || g_eng.out_mode == OUT_QUAD ? 4 : 2;
    if (g_eng.offline) { g_eng.out_channels=chans; return; }
    if (two && (!*master || !*cue || !strcmp(master,cue))) {
        msg("Select two different deck outputs"); return;
    }
    SDL_AudioSpec have;
    g_eng.dev = open_out(master, chans, g_eng.block, audio_cb, &have);
    if (!g_eng.dev && master && *master && !split_decks(g_eng.out_mode)) {
        od2_log("audio: cannot open \"%s\" (%s) -- using the system default", master, SDL_GetError());
        msg("AUDIO: %s not available -- system default", master);
        master = NULL;
        g_eng.dev = open_out(NULL, chans, g_eng.block, audio_cb, &have);
    }
    if (!g_eng.dev) { od2_log("audio: no output device: %s", SDL_GetError()); g_eng.dev_name[0] = 0; return; }
    if ((quad && have.channels<4) || have.channels<2 || have.channels>8) {
        SDL_CloseAudioDevice(g_eng.dev); g_eng.dev=0;
        msg("AUDIO: unsupported output channel count"); return;
    }
    g_eng.out_channels = have.channels;
    g_eng.float_out = have.format == AUDIO_F32SYS;
    snprintf(g_eng.dev_name, sizeof g_eng.dev_name, "%s", master && *master ? master : "");
    od2_log("audio: master on %s -- %d ch, %d Hz, %s, block %d, mode %s", master && *master ? master : "system default",
            have.channels, have.freq, g_eng.float_out ? "f32" : "s16", have.samples, OUT_MODE_NAMES[g_eng.out_mode]);
    if (g_eng.out_mode == OUT_QUAD && have.channels < 4) {
        od2_log("audio: the device has only %d channels -- 4-channel routing needs a DJ interface", have.channels);
        msg("AUDIO: this output has %d channels, not 4", have.channels);
    }
    g_eng.cue_name[0] = 0;
    if (g_eng.out_mode == OUT_TWO || two) {
        SDL_AudioSpec ch;
        g_eng.cue_dev = open_out(cue, 2, CUE_BLOCK, cue_cb, &ch);
        if (g_eng.cue_dev) {
            g_eng.cue_float = ch.format == AUDIO_F32SYS;
            cuering_reset(g_eng.rate, ch.samples, (float)g_set.cue_margin);
            engine_set_sync(g_set.hp_sync);
            snprintf(g_eng.cue_name, sizeof g_eng.cue_name, "%s", cue && *cue ? cue : "");
            CueRingStats st; cuering_stats(&st);
            od2_log("audio: cue on %s -- %d Hz, block %d, ring %.1f ms", cue && *cue ? cue : "system default", ch.freq, ch.samples, st.target_ms);
            SDL_PauseAudioDevice(g_eng.cue_dev, 0);
        } else {
            od2_log("audio: cannot open the cue device \"%s\": %s", cue ? cue : "", SDL_GetError());
            if (two) {
                SDL_CloseAudioDevice(g_eng.dev); g_eng.dev=0;
                msg("Deck B output unavailable"); return;
            }
            msg("AUDIO: cue device not available");
        }
    }
    SDL_PauseAudioDevice(g_eng.dev, 0);
}

static void fx_setup(void) {
    for (int k = 0; k < 2; k++)
        for (int s = 0; s < 2; s++) fx_init(&g_eng.deck[k].fx[s], g_eng.rate);
    g_eng.fx_type[0][0] = g_eng.fx_type[1][0] = FX_HPF;
    g_eng.fx_type[0][1] = g_eng.fx_type[1][1] = FX_LPF;
}

int engine_open(int want_rate, int block, int offline) {
    memset(&g_eng, 0, sizeof g_eng);
    shift_init();
    for (int i = 0; i < WS_N; i++) g_win[i] = 0.5f - 0.5f * cosf(2 * (float)M_PI * i / WS_N);
    for (int k = 0; k < 2; k++) {
        Deck *d = &g_eng.deck[k];
        d->id = k; d->volume = 1.f; d->range = 0.16; d->loop_beats = 4; d->keylock = 1;
        for (int b = 0; b < 3; b++) { d->eq[b] = 0.5f; d->eq_g[b] = 1.f; }
        d->pll = 1; d->declick = 1.f;
        for (int q = 0; q < NSTEMS; q++) { d->stem_vol[q] = 1.f; d->stem_g[q] = 1.f; }
        for (int i = 0; i < NHOTCUES; i++) d->hotcue[i] = -1;
    }
    g_eng.xfade = 0.5f; g_eng.xf_s = 0.5f; g_eng.quantize = 1;
    g_eng.hpf_hz = 600.f; g_eng.master_gain = 1.f;
    g_eng.master_db = 0; g_eng.mg_g = 1.f; g_eng.lim_knee = 0.8f;
    g_eng.ag_on = 1; g_eng.ag_target = -14; g_eng.ag_mode = AGM_TOP30; g_eng.ag_boost = 3; g_eng.ag_cut = 18;
    g_eng.mg_on = 1; g_eng.mg_target = -14; g_eng.mg_boost = 2; g_eng.mg_cut = 6;
    for (int k = 0; k < 2; k++) g_eng.deck[k].g_lin = 1.f;
    g_eng.cue_mix = 0.f; g_eng.cue_level = 0.8f; g_eng.out_channels = 2; g_eng.hp_mix = 1.f; g_eng.hp_auto = 1;
    g_eng.offline = offline;
    if (offline) { g_eng.rate = want_rate; g_eng.block = block; g_eng.float_out = 1; fx_setup(); master_kw_init(); return 0; }

    SDL_AudioSpec want, have;
    SDL_zero(want);
    want.freq = want_rate; want.format = AUDIO_F32SYS; want.channels = 2;
    want.samples = (Uint16)block; want.callback = audio_cb;
    g_eng.dev = SDL_OpenAudioDevice(NULL, 0, &want, &have,
                                    SDL_AUDIO_ALLOW_FREQUENCY_CHANGE | SDL_AUDIO_ALLOW_FORMAT_CHANGE | SDL_AUDIO_ALLOW_SAMPLES_CHANGE);
    if (!g_eng.dev) goto unavailable;
    if (have.format != AUDIO_F32SYS && have.format != AUDIO_S16SYS) {
        SDL_CloseAudioDevice(g_eng.dev);
        want.format = AUDIO_S16SYS;
        g_eng.dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE | SDL_AUDIO_ALLOW_SAMPLES_CHANGE);
        if (!g_eng.dev) goto unavailable;
    }
    g_eng.rate = have.freq; g_eng.block = have.samples;
    g_eng.float_out = have.format == AUDIO_F32SYS;
    g_eng.out_channels = have.channels;
    fx_setup(); master_kw_init();
    od2_log("audio: driver %s, %d Hz, %s, block %d (%.1f ms)", SDL_GetCurrentAudioDriver(), have.freq,
            g_eng.float_out ? "f32" : "s16", have.samples, 1000.0 * have.samples / have.freq);
    SDL_PauseAudioDevice(g_eng.dev, 0);
    return 0;
unavailable:
    /* A saved split route may work even if the default device failed.
     * Set up DSP before allowing the routing page to open a callback. */
    od2_log("audio: %s", SDL_GetError());
    g_eng.rate=want_rate; g_eng.block=block;
    fx_setup(); master_kw_init();
    return -1;
}

void engine_close(void) {
    if (g_eng.dev) SDL_CloseAudioDevice(g_eng.dev);
    g_eng.dev = 0;
    if (g_eng.cue_dev) SDL_CloseAudioDevice(g_eng.cue_dev);
    g_eng.cue_dev = 0;
    for (int k = 0; k < 2; k++) { track_release(g_eng.deck[k].track); g_eng.deck[k].track = NULL; }
}

/* where a deck plays a track and can jump to (the cache manager of a long
 * track asks this from its own thread; the fields are plain reads) */
int engine_track_hint(const Track *t, PcmHint *h) {
    memset(h, 0, sizeof *h);
    h->slip = -1;
    for (int k = 0; k < 2; k++) {
        const Deck *d = &g_eng.deck[k];
        if (d->track != t) continue;
        double r = t->rate;
        int n = 0;
#define PT(f) do { if (n < (int)(sizeof h->points / sizeof h->points[0])) h->points[n++] = (int64_t)(f); } while (0)
        h->playhead = (int64_t)d->pos; h->playing = d->playing;
        if (d->slipping) h->slip = (int64_t)d->slip_pos;
        if (d->join_pending) {                         /* a late join waits for it: keep where it lands now */
            double sp = d->join_speed != 0 ? d->join_speed : 1.0;
            double w = d->join_target + (double)(g_eng.clock - d->join_t0) * sp;
            PT(w < 0 ? 0 : w);
        }
        PT(d->cue);
        if (d->manual_in || d->loop_end > d->loop_start) PT(d->loop_start);   /* LOOP IN set (OUT jumps back there) or a loop to re-enter */
        for (int i = 0; i < NHOTCUES; i++) if (d->hotcue[i] >= 0) PT(d->hotcue[i] * r);
        for (int i = 0; i < 8; i++) if (d->cues.mask >> i & 1) { PT(d->cues.hot[i] * r); if (d->cues.end[i] > d->cues.hot[i]) PT(d->cues.end[i] * r); }
        for (int i = 0; i < d->cues.count && i < 10; i++) { PT(d->cues.memory[i] * r); if (d->cues.out[i] > d->cues.memory[i]) PT(d->cues.out[i] * r); }
#undef PT
        h->npoints = n;
        if (d->loop_on && d->loop_end > d->loop_start) { h->loop_in = (int64_t)d->loop_start; h->loop_out = (int64_t)d->loop_end; }
        return 1;
    }
    if (g_eng.ed_track == t) { h->playhead = (int64_t)g_eng.ed_pos; h->playing = g_eng.ed_playing; return 1; }
    return 0;
}

/* ---- commands (UI thread) ---------------------------------------------- */

/* decoded frames from f on, up to need, across chunks */
static int64_t resident_ahead(const Track *t, int64_t f, int64_t need) {
    int64_t got = 0;
    while (got < need) { int r = track_run(t, f + got, (int)(need - got > CHUNK_FRAMES ? CHUNK_FRAMES : need - got)); if (!r) break; got += r; }
    return got;
}

static void jump_to(Deck *d, double pos) {
    Track *t = d->track;
    if (pos < 0) pos = 0;
    if (t && t->windowed && t->total_frames > 0 && pos > t->total_frames) pos = (double)t->total_frames;
    if (t && t->windowed && t->cache && pos < t->total_frames && !track_has(t, (int64_t)pos)) {
        pcmcache_urgent(t->cache, (int64_t)pos);          /* decode there first */
        if (d->playing && t->lowres) {                    /* low-res backup audio: jump on time */
            d->join_pending = 0;
            d->pos = pos; atomic_fetch_add(&d->jumps, 1); d->ws_active = 0; d->declick = 0;
            d->lr_active = 1; lowres_cursor_reset(&d->lr_cur); d->lr_t0 = g_eng.clock;
            atomic_fetch_add(&d->lr_starts, 1);
            return;
        }
        if (d->playing) {                                 /* keep playing; deck_render lands when it is there */
            d->join_pending = 1; d->join_target = pos; d->join_t0 = g_eng.clock; d->join_ask = g_eng.clock; d->join_speed = 0;
            return;
        }
    }
    d->join_pending = 0;
    atomic_fetch_add(&d->jumps, 1);
    d->pos = pos;
    d->ws_active = 0;
    d->declick = 0;
}

void deck_load(Deck *d, Track *t) {
    CueBank bank={0};
    if (t) cues_load(track_cache_dir(),t->path,&bank);
    float g = 0;                                       /* the track's remembered manual GAIN */
    if (t && g_eng.ag_trim_mode == TRIM_PER_TRACK) gain_override_load(track_cache_dir(), t->path, &g);
    double hc[NHOTCUES];                               /* and its hot cues */
    for (int i = 0; i < NHOTCUES; i++) hc[i] = -1;
    if (t) hotcue_load(track_cache_dir(), t->path, hc);
    engine_lock();
    Track *old = d->track;
    d->track = t;
    d->cues=bank; d->last_hot=-1; d->key_shift=d->reverse=d->slipping=d->manual_in=0; d->loop_start = d->loop_end = 0;
    g_stemmix[d->id].t = NULL; g_stemmix[d->id].epoch |= 0xFFFFFF; /* stems mix cache: next sync wraps and clears (a new track may reuse the old one's address) */
    d->pos = 0; d->cue = 0; d->playing = 0; d->cue_preview = 0; d->follow = 0;
    memcpy(d->hotcue, hc, sizeof hc);
    d->loop_on = 0; d->ws_active = 0; d->pll = 1; d->declick = 0; d->play_wait = 0;
    d->join_pending = 0; d->play_latch = 0; d->lr_active = 0;
    if (g_eng.ag_trim_mode != TRIM_STAYS) { d->trim_db = g; d->trim_cur = g; }
    for (int q = 0; q < NSTEMS; q++) {                 /* stems: all back on, unless they stay (Settings > Stems) */
        if (!g_set.stem_keep) { d->stem_vol[q] = 1.f; d->stem_mute[q] = 0; }
        d->stem_g[q] = d->stem_mute[q] ? 0.f : d->stem_vol[q];
    }
    engine_unlock();
    track_release(old);
}

void deck_play(Deck *d) {
    if (!deck_ready(d)) { msg("DECK %c: load a track first", 'A' + d->id); return; }
    engine_lock();
    if (d->cue_preview) d->cue_preview = 0;            /* CUE held + PLAY: keep going */
    else if (d->play_wait) d->play_wait = 0;            /* armed: pressing again cancels */
    else {
        if (!d->playing && d->track->total_frames > 0 && d->pos >= d->track->total_frames - 1) jump_to(d, d->cue);
        const Deck *lead = &g_eng.deck[!d->id];
        if (!d->playing && g_eng.play_quant && d->sync && analysed(d->track) && (layout_single_deck() ? g_eng.peer_playing && g_eng.peer_bpm>0 : lead->playing && analysed(lead->track))) {
            d->play_wait = 1;                           /* starts on the lead's matching beat */
        } else if (!d->playing && d->track->windowed && !d->track->lowres && !track_has(d->track, (int64_t)d->pos) && d->pos < d->track->total_frames) {
            d->play_latch = !d->play_latch;                 /* starts once the audio there is decoded */
            if (d->track->cache) pcmcache_urgent(d->track->cache, (int64_t)d->pos);
        } else {
            d->playing = !d->playing;
            d->play_latch = 0;
            atomic_fetch_add(&d->jumps, 1);
            if (d->playing) d->declick = 0;
            else d->join_pending = 0;
        }
    }
    engine_unlock();
}

/* Quantized PLAY: frames until the lead deck's beat phase reaches this
 * deck's (both run at the same effective tempo under SYNC), or -1 when the
 * conditions are gone and the deck should simply start now. */
static double quant_start_frames(const Deck *d, const Deck *lead, double ph_d, double ph_l) {
    int remote=layout_single_deck();
    if (!d->sync || !analysed(d->track) || (remote ? !g_eng.peer_playing || g_eng.peer_bpm<=0 :
        !lead->playing || !analysed(lead->track))) return -1;
    double lead_bpm = remote ? g_eng.peer_bpm : lead->track->bpm * (1 + lead->tempo);
    if (remote) ph_l=g_eng.peer_phase+(now_seconds()-g_eng.peer_time)*lead_bpm/60;
    double r = lead_bpm / d->track->bpm;
    if (fabs(r * 2 - 1) < fabs(r - 1) || fabs(r / 2 - 1) < fabs(r - 1)) return -1;   /* half / double: no phase lock */
    double bpf = lead_bpm * (remote ? 1 : lead->pll) / 60.0 / g_eng.rate;                         /* lead beats per output frame */
    double delta = (ph_d - floor(ph_d)) - (ph_l - floor(ph_l));
    delta -= floor(delta);
    if (delta > 0.999) delta = 0;
    return delta / bpf;
}

void deck_cue_down(Deck *d) {
    if (!deck_ready(d)) return;
    engine_lock();
    d->play_wait = 0;
    if (d->playing && !d->cue_preview) {               /* back-cue */
        d->playing = 0;
        jump_to(d, d->cue);
    } else if (!d->playing) {
        if (fabs(d->pos - d->cue) > d->track->rate * 0.004) {
            d->cue = snap_beat(d, d->pos);
            msg("DECK %c: CUE set", 'A' + d->id);
        }
        jump_to(d, d->cue);
        d->playing = 1; d->cue_preview = 1;
    }
    engine_unlock();
}

void deck_cue_up(Deck *d) {
    engine_lock();
    if (d->cue_preview) { d->playing = 0; d->cue_preview = 0; jump_to(d, d->cue); }
    engine_unlock();
}

/* Hot cues. An empty one is set at the playhead (on the beat with quantize);
 * a set one is jumped to and the deck plays from there. A playing deck with
 * quantize keeps its place in the beat, so a jump never knocks the mix off
 * the grid. */
void deck_hotcue(Deck *d, int i) {
    if (i < 0 || i >= NHOTCUES || !deck_ready(d)) return;
    if (d->hotcue[i] < 0) {
        engine_lock();
        d->hotcue[i] = snap_beat(d, d->pos) / d->track->rate;
        engine_unlock();
        hotcue_save(track_cache_dir(), d->track->path, d->hotcue);
        msg("DECK %c: HOT CUE %d set", 'A' + d->id, i + 1);
        return;
    }
    engine_lock();
    double np = d->hotcue[i] * d->track->rate;
    if (d->playing && !d->cue_preview && g_eng.quantize && deck_has_grid(d)) {
        double bf = beat_frames(d), o = d->track->first_beat * d->track->rate;
        double off = fmod(d->pos - o, bf); if (off < 0) off += bf;
        if (off > bf / 2) off -= bf;                   /* nearest beat: land just before or after the cue */
        np += off;
    }
    double len = (double)total_frames(d->track);
    if (np < 0) np = 0; if (np > len - 1) np = len - 1;
    if (d->loop_on && (np < d->loop_start || np >= d->loop_end)) d->loop_on = 0;
    d->play_wait = 0; d->cue_preview = 0;
    jump_to(d, np);
    d->playing = 1;
    engine_unlock();
    msg("DECK %c: HOT CUE %d", 'A' + d->id, i + 1);
}

void deck_hotcue_clear(Deck *d, int i) {
    if (i < 0 || i >= NHOTCUES || !d->track || d->hotcue[i] < 0) return;
    d->hotcue[i] = -1;
    hotcue_save(track_cache_dir(), d->track->path, d->hotcue);
    msg("DECK %c: HOT CUE %d cleared", 'A' + d->id, i + 1);
}

void deck_hpf_toggle(Deck *d) {
    engine_lock();
    d->hpf_lock = !d->hpf_lock;
    int on = d->hpf_lock;
    engine_unlock();
    msg("DECK %c: HPF %d Hz %s", 'A' + d->id, (int)g_eng.hpf_hz, on ? "LOCKED" : "off");
}

void deck_sync_align_remote(void) {
    Deck *d = &g_eng.deck[0];
    if (!layout_single_deck() || !d->sync || !deck_has_grid(d) || g_eng.peer_bpm <= 0) return;
    engine_lock();
    sync_update(d, &g_eng.deck[1]);
    if (fabs(d->phase_err) > .06 && !d->loop_on && d->playing && g_eng.peer_playing)
        jump_to(d, fmin(total_frames(d->track), d->pos + d->phase_err * beat_frames(d)));
    engine_unlock();
}

void deck_sync_toggle(Deck *d) {
    if (layout_single_deck()) {
        if (!link_connected()) { msg("Connect in Sync over WiFi"); return; }
        if (link_master()) { msg("Beat master %c", 'A'+g_set.role); return; }
        if (!d->sync && (!deck_has_grid(d) || g_eng.peer_bpm<=0)) { msg("SYNC needs beat grids"); return; }
        engine_lock();
        d->sync ^= 1; d->pll = 1;
        if (d->sync) { engine_unlock(); deck_sync_align_remote(); }
        else engine_unlock();
        msg("Beat sync %s",d->sync ? "ON" : "OFF"); return;
    }
    Deck *o = &g_eng.deck[!d->id];
    if (d->sync) { engine_lock(); d->sync = 0; d->pll = 1; engine_unlock(); msg("DECK %c: SYNC off", 'A' + d->id); return; }
    if (!deck_has_grid(d) || !deck_has_grid(o)) { msg("SYNC needs both decks analysed"); return; }
    engine_lock();
    o->sync = 0; o->pll = 1;
    d->sync = 1;
    /* match tempo now and snap the phase if it is clearly off */
    double lead_bpm = o->track->bpm * (1 + o->tempo);
    double r = lead_bpm / d->track->bpm;
    double best = r;
    if (fabs(r * 2 - 1) < fabs(best - 1)) best = r * 2;
    if (fabs(r / 2 - 1) < fabs(best - 1)) best = r / 2;
    int out_of_range = fabs(best - 1) > d->range;
    d->tempo = best - 1 > d->range ? d->range : best - 1 < -d->range ? -d->range : best - 1;
    if (best == r && d->playing && o->playing && !d->loop_on) {
        double e = deck_beat_phase(o) - deck_beat_phase(d);
        e -= floor(e + 0.5);
        if (fabs(e) > 0.06) jump_to(d, d->pos + e * beat_frames(d));
    }
    engine_unlock();
    if (out_of_range) msg("DECK %c: SYNC -- tempo outside +/-%.0f%%", 'A' + d->id, d->range * 100);
    else msg("DECK %c: SYNC to %.2f BPM", 'A' + d->id, lead_bpm);
}

void deck_loop_toggle(Deck *d) {
    if (!deck_ready(d)) return;
    if (d->loop_on) { engine_lock(); slip_end(d,ACT_A_LOOP); d->loop_on = 0; engine_unlock(); msg("DECK %c: LOOP exit", 'A' + d->id); return; }
    if (!deck_has_grid(d)) { msg("DECK %c: no beat grid yet", 'A' + d->id); return; }
    engine_lock();
    double s = g_eng.quantize ? beat_floor(d, d->pos) : d->pos;
    if (d->slip) slip_start(d,ACT_A_LOOP);
    double len=d->loop_beats*beat_frames(d);
    if (d->pos>=s+len) s+=floor((d->pos-s)/len)*len;
    d->loop_start = s;
    d->loop_end = s+len;
    d->loop_on = 1;
    engine_unlock();
    msg("DECK %c: LOOP %g", 'A' + d->id, d->loop_beats);
}

void deck_loop_scale(Deck *d, float f) {
    float nb = d->loop_beats * f;
    if (nb < 1.f/32) nb = 1.f/32; if (nb > 64) nb = 64;
    engine_lock();
    d->loop_beats = nb;
    if (d->loop_on && deck_has_grid(d)) {
        double len = nb * beat_frames(d);
        d->loop_end = d->loop_start + len;
        if (d->pos >= d->loop_end) jump_to(d, d->loop_start + fmod(d->pos - d->loop_start, len));
    }
    engine_unlock();
    msg("DECK %c: LOOP %s%g beats", 'A' + d->id, nb < 1 ? "1/" : "", nb < 1 ? 1 / nb : nb);
}

void deck_keylock_toggle(Deck *d) {
    engine_lock(); d->keylock = !d->keylock; d->key_shift=0; d->ws_active = 0; engine_unlock();
    msg("DECK %c: KEY LOCK %s", 'A' + d->id, d->keylock ? "on" : "off");
}

void deck_tempo_nudge(Deck *d, double delta) {
    if (layout_single_deck() && d->sync) { msg("Turn SYNC off to change tempo"); return; }
    if (d->sync) {                         /* audio thread writes tempo while synced */
        engine_lock(); d->sync = 0; d->pll = 1; engine_unlock();
        msg("DECK %c: SYNC off (tempo moved)", 'A' + d->id);
    }
    double t = d->tempo + delta;
    if (t > d->range) t = d->range; if (t < -d->range) t = -d->range;
    d->tempo = t;
}

void deck_tempo_reset(Deck *d) {
    if (layout_single_deck() && d->sync) { msg("Turn SYNC off to change tempo"); return; }
    engine_lock(); d->sync = 0; d->pll = 1; d->tempo = 0; engine_unlock();
    msg("DECK %c: TEMPO 0", 'A' + d->id);
}

static void cue_call(Deck *d,double in,double out) {
    if (in*d->track->rate>=total_frames(d->track)) return;
    jump_to(d,in*d->track->rate);
    d->loop_on=out>in+.005 && out*d->track->rate<=total_frames(d->track);
    if (d->loop_on) {
        d->loop_start=d->pos; d->loop_end=out*d->track->rate;
        if (deck_has_grid(d)) d->loop_beats=(d->loop_end-d->loop_start)/beat_frames(d);
    }
}
static void slip_start(Deck *d,int action) {
    if (d->slipping || !d->playing || d->loop_on) return;
    d->slipping=action; d->slip_pos=d->pos;
}
static void slip_end(Deck *d,int action) {
    if (d->slipping!=action) return;
    d->slipping=0; d->loop_on=0;
    jump_to(d,fmin(d->slip_pos,total_frames(d->track)));
}
static void store_cues(Deck *d) {
    cues_save(track_cache_dir(),d->track->path,&d->cues,0);
}
void deck_hot(Deck *d,int slot) {
    if (!deck_ready(d) || slot<0 || slot>=8) return;
    CueBank *c=&d->cues;
    int exists=c->mask&(1u<<slot);
    engine_lock();
    d->last_hot=slot;
    if (exists) {
        if (d->slip) slip_start(d,ACT_HOT1+slot%4);
        cue_call(d,c->hot[slot],c->end[slot]);
        d->playing=1; d->play_wait=0;
    } else {
        c->hot[slot]=(d->loop_on?d->loop_start:snap_beat(d,d->pos))/d->track->rate;
        c->end[slot]=d->loop_on?d->loop_end/d->track->rate:0;
        c->mask|=1u<<slot;
    }
    engine_unlock();
    if (!exists) store_cues(d);
}
void deck_perform(Deck *d,int action,int pressed) {
    if (action==ACT_SLIP || action==ACT_VINYL) {
        if (!pressed) return;
        engine_lock();
        if (action==ACT_SLIP) d->slip^=1; else d->vinyl^=1;
        engine_unlock();
        msg("%s %s",action==ACT_SLIP?"SLIP":"VINYL",(action==ACT_SLIP?d->slip:d->vinyl)?"ON":"OFF");
        return;
    }
    if (!deck_ready(d)) return;
    engine_lock();
    if (!pressed) {
        slip_end(d,action);
        if (action==ACT_REVERSE || action==ACT_SLIP_REV) d->reverse=0;
        engine_unlock(); return;
    }
    CueBank *c=&d->cues;
    int save=0;
    double now=snap_beat(d,d->pos),sec=(d->loop_on?d->loop_start:now)/d->track->rate;
    switch (action) {
    case ACT_SHIFT_DOWN: case ACT_SHIFT_UP: case ACT_SHIFT_RESET: {
        int value=action==ACT_SHIFT_RESET?0:d->key_shift+(action==ACT_SHIFT_UP?1:-1);
        if (value>=-12 && value<=12 && value!=d->key_shift) {
            d->key_shift=value; d->keylock=1; d->ws_active=0; d->declick=0;
        }
        msg("KEY SHIFT %+d",d->key_shift);
        break;
    }
    case ACT_REV_TOGGLE:
        d->reverse=!d->reverse;
        msg("REVERSE %s",d->reverse?"ON":"OFF"); break;
    case ACT_SLIP_REV:
        if (d->playing && !d->slipping) { slip_start(d,action); d->reverse=1; }
        break;
    case ACT_LOOP_IN:
        d->loop_on=0; d->loop_start=now; d->loop_end=0; d->manual_in=1;
        msg("LOOP IN"); break;
    case ACT_LOOP_OUT:
        if (!d->manual_in || now-d->loop_start<.005*d->track->rate) { msg("Set an earlier LOOP IN"); break; }
        d->loop_end=now; d->loop_on=1; d->manual_in=0;
        if (deck_has_grid(d)) d->loop_beats=(now-d->loop_start)/beat_frames(d);
        if (d->pos>=now) jump_to(d,d->loop_start);
        msg("LOOP OUT"); break;
    case ACT_REVERSE:
        if (d->slip) slip_start(d,action);
        d->reverse=1; break;
    case ACT_ROLL:
        if (!deck_has_grid(d) || !d->playing || d->slipping || d->loop_on) break;
        slip_start(d,action);
        { double len=beat_frames(d)*d->loop_beats;
          double base=g_eng.quantize?beat_floor(d,d->pos):d->pos;
          d->loop_start=base+fmax(0,floor((d->pos-base)/len))*len;
          d->loop_end=d->loop_start+len; d->loop_on=1; }
        break;
    case ACT_MEM_SAVE: {
        int i=0;
        while (i<c->count && c->memory[i]<sec-.001) i++;
        if (i<c->count && fabs(c->memory[i]-sec)<.001) { msg("Memory cue already stored"); break; }
        if (c->count>=10) { msg("10 memory cues stored"); break; }
        for (int j=c->count;j>i;j--) { c->memory[j]=c->memory[j-1]; c->out[j]=c->out[j-1]; }
        c->memory[i]=sec; c->out[i]=d->loop_on?d->loop_end/d->track->rate:0;
        c->count++; save=1; msg("MEMORY %d",i+1); break;
    }
    case ACT_MEM_NEXT: case ACT_MEM_PREV: case ACT_MEM_DELETE: {
        int i=-1; double distance=1e9;
        for (int j=0;j<c->count;j++) {
            double delta=c->memory[j]-deck_seconds(d);
            if (action==ACT_MEM_NEXT && delta<=.02) continue;
            if (action==ACT_MEM_PREV && delta>=-.02) continue;
            if (fabs(delta)<distance) { i=j; distance=fabs(delta); }
        }
        if (i<0) { msg("No memory cue"); break; }
        if (action==ACT_MEM_DELETE) {
            if (distance>.1) { msg("Call the memory cue to delete"); break; }
            c->count--;
            for (int j=i;j<c->count;j++) { c->memory[j]=c->memory[j+1]; c->out[j]=c->out[j+1]; }
            save=1; msg("Memory cue deleted");
        } else {
            d->playing=d->play_wait=0;
            cue_call(d,c->memory[i],c->out[i]); d->cue=d->pos;
            msg("MEMORY %d / %d",i+1,c->count);
        }
        break;
    }
    case ACT_HOT_CLEAR:
        if (d->last_hot>=0) {
            c->mask&=~(1u<<d->last_hot); save=1;
            msg("Hot cue %c deleted",'A'+d->last_hot); d->last_hot=-1;
        }
        break;
    }
    engine_unlock();
    if (save) store_cues(d);
}
void deck_reloop(Deck *d) {
    if (!deck_ready(d) || d->loop_end <= d->loop_start) return;
    engine_lock();
    if (d->loop_on) { slip_end(d,ACT_A_LOOP); d->loop_on = 0; }
    else { if (d->slip) slip_start(d,ACT_A_LOOP); jump_to(d,d->loop_start); d->loop_on = 1; }
    engine_unlock();
}

void deck_beat_jump(Deck *d, double beats) {
    if (!deck_has_grid(d)) { msg("DECK %c: no beat grid yet", 'A' + d->id); return; }
    engine_lock();
    double delta = beats * beat_frames(d);
    double np = d->pos + delta;
    double len = (double)total_frames(d->track);
    if (len<=0) { engine_unlock(); return; }
    if (d->loop_on) {
        delta = fmax(-d->loop_start,fmin(delta,len-d->loop_end));
        np = d->pos+delta;
    }
    if (np < 0) np = 0; if (np > len - 1) np = len - 1;
    delta = np - d->pos;
    if (d->loop_on) { d->loop_start += delta; d->loop_end += delta; }
    jump_to(d, np);
    engine_unlock();
    msg("DECK %c: JUMP %+g", 'A' + d->id, beats);
}

void deck_seek_seconds(Deck *d, double s) {
    if (!d->track) return;
    engine_lock(); jump_to(d, s * d->track->rate); engine_unlock();
}

/* The host's speed carries the copy; its position only corrects that. Small
 * errors (two sound cards, the network's unevenness) are averaged and steered
 * away with at most 2 % of speed. A large one is a jump on the host. */
void deck_follow(Deck *d, const Deck *host, double seconds, double late) {
    if (!deck_ready(d) || !host->track) return;
    double rate = d->track->rate, end = total_frames(d->track), nominal = 1 + host->tempo, motion = host->cur_speed;
    int moves = host->playing || fabs(motion) > .01;
    if (host->playing && fabs(motion) < .001) motion = nominal;          /* PLAY, before its first block */
    int steady = motion > nominal * .8 && motion < nominal * 1.25;       /* no scratch, spin or reverse */
    double k = rate / host->track->rate, in = host->loop_start * k, len = (host->loop_end - host->loop_start) * k;
    int loop = host->loop_on && len > 0;
    double want = seconds * rate;
    int there = want < end || atomic_load(&d->track->decode_state) == 1;   /* else: not decoded yet, wait for it */
    if (loop && want >= in + len) want -= len * floor((want - in) / len);
    want = fmin(fmax(want, 0), fmax(end - 1, 0));

    static double before;
    engine_lock();
    int starts = !d->follow || !d->playing;
    d->follow = 1; d->sync = 0; d->play_wait = 0; d->cue_preview = 0; d->spin = 0; d->reverse = 0; d->slipping = 0;
    d->tempo = host->tempo; d->cue = host->cue * k; d->hpf_lock = host->hpf_lock;
    d->keylock = host->keylock && steady;
    d->loop_on = loop; d->loop_start = in; d->loop_end = in + len;
    /* d->pos moves a whole audio block at a time: add the time since the last */
    double here = d->pos;
    if (g_eng.dev && !g_eng.offline) here += d->cur_speed * rate * fmin(.1, fmax(0, now_seconds() - g_eng.ui_time));
    double err = want - here;
    if (loop && d->pos > in - .06 * rate && d->pos < in + 2 * len) err -= len * round(err / len);   /* only one of them has wrapped yet */
    err /= rate;
    if (!moves || !there) {
        d->playing = 0; d->pll = 1;
        if (fabs(err) > .002) jump_to(d, want);              /* it stands still: also a late state is right */
    } else if (starts) {
        d->playing = 1; before = d->follow_err = 0; d->pll = motion / nominal;
        jump_to(d, want);
    } else {
        /* One sample alone may be off. A second one, or a step too big for
         * how late it is, is a jump. */
        int exact = late <= 0;
        int jumps = fabs(err) > .25 + late * fabs(motion) || (exact && steady && fabs(err) > .06 && err * before > 0 && fabs(before) > .06);
        if (exact) before = err;
        if (jumps) { jump_to(d, want); err = before = d->follow_err = 0; }
        if (!steady) { d->follow_err = 0; d->pll = (motion + (exact ? 8 * err : 0)) / nominal; }
        else {
            if (exact) d->follow_err += (err - d->follow_err) * .06;
            d->pll = motion / nominal * (1 + fmin(.02, fmax(-.02, d->follow_err)));
        }
    }
    engine_unlock();
}
void deck_follow_stop(Deck *d, int keep_playing) {
    engine_lock();
    d->follow = 0; d->pll = 1;
    if (!keep_playing) { d->playing = 0; d->loop_on = 0; }
    engine_unlock();
}

/* the deck plays stems (they are loading or loaded) */
int deck_stem_mode(int k) {
    const Track *t = g_eng.deck[k].track;
    return t && t->stem != NULL;
}
