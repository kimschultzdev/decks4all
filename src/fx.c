/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Stick FX: one slot for stick UP and one for stick DOWN on each deck.
 *
 * Every effect here is cheap on purpose (a Cortex-A35 runs two decks of
 * WSOLA key lock beside them): a handful of multiply-adds per sample, no FFT,
 * no oversampling. A slot costs nothing while it is at rest; echo and reverb
 * keep ringing after the stick springs back (spill-over) and then go quiet.
 *
 * amount 0..1 comes from the stick (already scaled to the stick's real reach).
 * Tempo-based effects follow the deck's effective BPM and beat grid.
 */
#include "od2.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

const char *FX_NAMES[NFX] = { "OFF", "LOW-PASS", "HIGH-PASS", "ECHO", "REVERB", "ROLL", "GATE", "CRUSH", "FLANGER", "NOISE" };
const char *FX_SHORT[NFX] = { "OFF", "LPF", "HPF", "ECHO", "VERB", "ROLL", "GATE", "CRUSH", "FLANGE", "NOISE" };

#define ECHO_MAX (48000 * 3)
#define ROLL_MAX (48000 * 2)
static const int RV_COMB[4] = { 1116, 1188, 1277, 1356 };
static const int RV_AP[2]   = { 556, 441 };
#define RV_SPREAD 23

void fx_init(FxSlot *s, int rate) {
    memset(s, 0, sizeof *s);
    s->type = -1; s->clear_pos = -1; s->f_fade = 1.f;
    s->eb = calloc((size_t)ECHO_MAX * 2, sizeof(float));
    s->ro = calloc((size_t)ROLL_MAX * 2, sizeof(float));
    float sc = rate / 44100.f;
    int total = 0;
    for (int i = 0; i < 4; i++) { s->rc_len[i] = (int)(RV_COMB[i] * sc); total += s->rc_len[i]; }
    for (int c = 0; c < 2; c++)
        for (int i = 0; i < 2; i++) { s->ra_len[c][i] = (int)((RV_AP[i] + c * RV_SPREAD) * sc); total += s->ra_len[c][i]; }
    s->rb = calloc((size_t)total + 8, sizeof(float));
    s->rng = 0x12345678u ^ (uint32_t)(uintptr_t)s;
}

/* cutoff for the two filter effects; shared with the UI label */
float fx_filter_hz(int type, float a) {
    if (a < 0) a = 0; if (a > 1) a = 1;
    return type == FX_HPF ? 20.f * fast_powf(9.64386f, a)          /* 20 Hz .. 16 kHz */
                          : 18000.f * fast_powf(-9.81378f, a);    /* 18 kHz .. 20 Hz */
}

static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline float frand(uint32_t *r) {
    *r ^= *r << 13; *r ^= *r >> 17; *r ^= *r << 5;
    return (int32_t)*r * (1.0f / 2147483648.0f);
}
/* stick depth -> beat division: ECHO, and the grid ROLL starts on */
static float division(float a) { return a < 0.35f ? 0.5f : a < 0.6f ? 0.25f : a < 0.85f ? 0.125f : 0.0625f; }
/* the beat length at a push: ROLL and GATE without steps, 1/2 .. 1/16 */
float fx_division_of(int type, float a) {
    return type == FX_ROLL || type == FX_GATE ? 0.5f * exp2f(-3.f * clampf(a, 0, 1)) : division(a);
}

/* zero big buffers a slice per block after a tail dies, so the next use
 * starts clean without a millisecond-long memset in one callback */
static void sweep_clear(FxSlot *s) {
    if (s->clear_pos < 0) return;
    int step = 8192, total = ECHO_MAX * 2;
    int e = s->clear_pos + step; if (e > total) e = total;
    memset(s->eb + s->clear_pos, 0, sizeof(float) * (size_t)(e - s->clear_pos));
    s->clear_pos = e >= total ? -1 : e;
}

static void reset_state(FxSlot *s, int type) {
    s->type = type; s->amt = 0; s->peak = 0; s->tail = 0;
    memset(s->f_ic, 0, sizeof s->f_ic); s->f_cut = 0; s->f_fade = 1.f; s->clear_pos = -1; s->send = 0;
    s->ed = 0; s->elp[0] = s->elp[1] = 0; s->ed_old = 0; s->exf = 0; s->e_div = 0; s->e_pend = 0; s->e_cnt = 0;
    memset(s->rc_lp, 0, sizeof s->rc_lp);
    s->r_state = 0; s->r_xf = 0;
    s->g_env = 1; s->g_x = -1; s->c_ph = 0; s->fw = 0; s->n_ic[0] = s->n_ic[1] = 0;
    memset(s->fl, 0, sizeof s->fl);
    if (type == FX_ECHO) s->clear_pos = 0;          /* stale echo: clear lazily */
    if (type == FX_REVERB) {
        int total = 0; for (int i = 0; i < 4; i++) total += s->rc_len[i];
        for (int c = 0; c < 2; c++) for (int i = 0; i < 2; i++) total += s->ra_len[c][i];
        memset(s->rb, 0, sizeof(float) * (size_t)total);
    }
}

/* ---- filters: 24 dB/oct, the last 12 % of travel fades to silence --------- */
static void run_filter(FxSlot *s, int hp, float *buf, int n, int rate) {
    float a = s->amt;
    float wet = clampf((a - 0.02f) / 0.10f, 0, 1);
    float cut = fx_filter_hz(hp ? FX_HPF : FX_LPF, a);
    if (s->f_cut <= 0) s->f_cut = cut;
    s->f_cut += (cut - s->f_cut) * 0.3f;
    float fc = s->f_cut, nyq = rate * 0.45f; if (fc > nyq) fc = nyq;
    float g = fast_tanpif(fc / rate);
    /* two stages: Q 0.54 and Q 1.5 -- Butterworth-ish with a little bite */
    const float K[2] = { 1.85f, 0.66f };
    float A1[2], A2[2], A3[2];
    for (int st = 0; st < 2; st++) { A1[st] = 1.f / (1.f + g * (g + K[st])); A2[st] = g * A1[st]; A3[st] = g * A2[st]; }
    float fade0 = s->f_fade, fade1 = a > 0.88f ? 1.f - (a - 0.88f) / 0.12f : 1.f;
    if (fade1 < 0) fade1 = 0;
    float fs = (fade1 - fade0) / n;
    for (int i = 0; i < n; i++) {
        float fade = fade0 + fs * (i + 1);
        for (int ch = 0; ch < 2; ch++) {
            float v = buf[2 * i + ch], x = v;
            for (int st = 0; st < 2; st++) {
                float *ic = s->f_ic[st][ch];
                float v3 = x - ic[1];
                float v1 = A1[st] * ic[0] + A2[st] * v3;
                float v2 = ic[1] + A2[st] * ic[0] + A3[st] * v3;
                ic[0] = 2 * v1 - ic[0]; ic[1] = 2 * v2 - ic[1];
                x = hp ? x - K[st] * v1 - v2 : v2;
            }
            buf[2 * i + ch] = (v + (x - v) * wet) * fade;
        }
    }
    s->f_fade = fade1;
}

/* ---- echo: ping-pong, beat-synced like ROLL, spill-over -------------------
 * Stick depth picks the delay: 1/2, 1/4, 1/8 or 1/16 of a beat at the deck's
 * current BPM. A new division must hold for ~70 ms before it takes over (so
 * the stick springing back does not sweep the tail through every division);
 * the switch crossfades two read taps over ~20 ms, so it never zips. Small
 * tempo moves (sync, nudges) glide the delay instead. */
static inline void echo_tap(const FxSlot *s, float d, float *yl, float *yr) {
    float rp = s->ew - d; if (rp < 0) rp += ECHO_MAX;
    int r0 = (int)rp; float fr = rp - r0; int r1 = r0 + 1 == ECHO_MAX ? 0 : r0 + 1;
    *yl = s->eb[2 * r0] + (s->eb[2 * r1] - s->eb[2 * r0]) * fr;
    *yr = s->eb[2 * r0 + 1] + (s->eb[2 * r1 + 1] - s->eb[2 * r0 + 1]) * fr;
}

static void run_echo(FxSlot *s, float *buf, int n, double bpm, int rate) {
    /* division: from the stick, debounced; kept as is once the stick is released */
    if (s->target >= 0.04f) {
        float want = division(s->target);
        if (s->e_div <= 0) { s->e_div = want; s->e_cnt = 0; }
        else if (want != s->e_div) {
            if (want != s->e_pend) { s->e_pend = want; s->e_cnt = 0; }
            else if ((s->e_cnt += n) > rate * 0.07f) { s->e_div = want; s->e_cnt = 0; }
        } else s->e_cnt = 0;
    }
    float div = s->e_div > 0 ? s->e_div : 0.25f;
    float D = (float)(div * 60.0 / (bpm > 0 ? bpm : 120.0) * rate);
    if (D < 64) D = 64; if (D > ECHO_MAX - 4) D = ECHO_MAX - 4;
    if (s->ed <= 0) s->ed = D;
    if (s->exf <= 0 && fabsf(D - s->ed) > 0.03f * s->ed) { s->ed_old = s->ed; s->ed = D; s->exf = 1.f; }
    else if (s->exf <= 0) s->ed += (D - s->ed) * 0.08f;
    float xstep = 1.f / (0.02f * rate);
    /* send comes in over the first part of the push; repeats keep their level */
    float send0 = s->send, send1 = clampf((s->amt - 0.03f) / 0.15f, 0, 1);
    const float fb = 0.55f;
    for (int i = 0; i < n; i++) {
        float send = send0 + (send1 - send0) * (i + 1) / n;
        float yl, yr;
        echo_tap(s, s->ed, &yl, &yr);
        if (s->exf > 0) {
            float ol, orr; echo_tap(s, s->ed_old, &ol, &orr);
            yl = yl + (ol - yl) * s->exf; yr = yr + (orr - yr) * s->exf;
            s->exf -= xstep; if (s->exf < 0) s->exf = 0;
        }
        s->elp[0] += (yl - s->elp[0]) * 0.55f;                  /* darker repeats */
        s->elp[1] += (yr - s->elp[1]) * 0.55f;
        float in = (buf[2 * i] + buf[2 * i + 1]) * 0.5f * send;
        s->eb[2 * s->ew] = in + s->elp[1] * fb;                 /* L <- input + R */
        s->eb[2 * s->ew + 1] = s->elp[0] * fb;                  /* R <- L */
        if (++s->ew >= ECHO_MAX) s->ew = 0;
        buf[2 * i] += yl * 0.75f; buf[2 * i + 1] += yr * 0.75f;
    }
    s->send = send1;
}

/* ---- reverb: Freeverb-lite (4 combs, 2 allpasses per side), mono send ----- */
static void run_reverb(FxSlot *s, float *buf, int n) {
    float send0 = s->send, send1 = s->amt;
    float fb = 0.80f + 0.06f * s->peak, damp = 0.32f;
    float *cb[4], *ab[2][2];
    float *p = s->rb;
    for (int i = 0; i < 4; i++) { cb[i] = p; p += s->rc_len[i]; }
    for (int c = 0; c < 2; c++) for (int i = 0; i < 2; i++) { ab[c][i] = p; p += s->ra_len[c][i]; }
    for (int i = 0; i < n; i++) {
        float send = send0 + (send1 - send0) * (i + 1) / n;
        float in = (buf[2 * i] + buf[2 * i + 1]) * 0.5f * send * 0.12f;
        float sum = 0;
        for (int k = 0; k < 4; k++) {
            int pos = s->rc_pos[k];
            float y = cb[k][pos];
            s->rc_lp[k] = y * (1 - damp) + s->rc_lp[k] * damp;
            cb[k][pos] = in + s->rc_lp[k] * fb;
            if (++pos >= s->rc_len[k]) pos = 0;
            s->rc_pos[k] = pos;
            sum += y;
        }
        for (int c = 0; c < 2; c++) {
            float x = sum;
            for (int k = 0; k < 2; k++) {
                int pos = s->ra_pos[c][k];
                float b = ab[c][k][pos];
                ab[c][k][pos] = x + b * 0.5f;
                x = b - x;
                if (++pos >= s->ra_len[c][k]) pos = 0;
                s->ra_pos[c][k] = pos;
            }
            buf[2 * i + c] = buf[2 * i + c] * (1.f - 0.2f * send) + x * 0.9f;
        }
    }
    s->send = send1;
}

/* ---- roll: loop a beat slice from the next grid line; deck keeps running --
 * Half a beat is recorded, the longest slice there is. The loop begins as soon as
 * the length of the push is there, and that length may change at any moment: the
 * round being played closes where it now ends, or goes on to the new end. */
static void run_roll(FxSlot *s, float *buf, int n, double bpm, double phase0, int rate) {
    enum { FL = 48 };                                 /* frames of the fades at both ends */
    float a = s->amt;
    double b = bpm > 0 ? bpm : 120.0;
    double bpf = b / 60.0 / rate;                     /* beats per output frame */
    float div = fx_division_of(FX_ROLL, a), grid = division(a);
    int len = (int)(div * 60.0 / b * rate); if (len < 2 * FL) len = 2 * FL; if (len > ROLL_MAX) len = ROLL_MAX;
    int full = (int)(0.5 * 60.0 / b * rate); if (full < len) full = len; if (full > ROLL_MAX) full = ROLL_MAX;
    if (a < 0.04f) { if (s->r_state == 3) s->r_xf = 1; s->r_state = 0; }
    else if (s->r_state == 0) { s->r_state = 1; s->r_div = grid; s->r_slot = -1e18; }
    else if (s->r_state == 1 && grid != s->r_div) { s->r_div = grid; s->r_slot = -1e18; }
    for (int i = 0; i < n; i++) {
        float l = buf[2 * i], r = buf[2 * i + 1];
        if (s->r_state == 1) {
            /* start recording on the next line of the grid */
            int go = phase0 < -1e8;
            if (!go) {
                double slot = floor((phase0 + i * bpf) / s->r_div);
                if (s->r_slot > -1e17 && slot != s->r_slot) go = 1;
                s->r_slot = slot;
            }
            if (go) { s->r_state = 2; s->r_cap = 0; }
        }
        int looping = s->r_state == 3;
        if (s->r_state >= 2 && s->r_cap < full) {
            s->ro[2 * s->r_cap] = l; s->ro[2 * s->r_cap + 1] = r;
            s->r_cap++;
            if (s->r_state == 2 && s->r_cap >= len) { s->r_state = 3; s->r_pos = s->r_out = 0; }
        }
        if (looping) {
            int p = s->r_pos, end = len < s->r_cap ? len : s->r_cap;
            if (!s->r_out && p >= end - FL) s->r_out = FL;
            float e = p < FL ? (float)p / FL : 1.f;
            if (s->r_out) e = fminf(e, (float)s->r_out / FL);
            buf[2 * i] = s->ro[2 * p] * e; buf[2 * i + 1] = s->ro[2 * p + 1] * e;
            s->r_last[0] = buf[2 * i]; s->r_last[1] = buf[2 * i + 1];
            s->r_pos++;
            if (s->r_out && !--s->r_out) s->r_pos = 0;
        }
        if (s->r_xf > 0) {                             /* back to the live deck */
            buf[2 * i] = l * (1 - s->r_xf) + s->r_last[0] * s->r_xf;
            buf[2 * i + 1] = r * (1 - s->r_xf) + s->r_last[1] * s->r_xf;
            s->r_xf -= 1.f / 96; if (s->r_xf < 0) s->r_xf = 0;
        }
    }
}

/* ---- gate: tempo-synced chop, depth grows with the stick -------------------
 * It starts on the beat grid and then goes its own way, since the length moves
 * with the push. */
static void run_gate(FxSlot *s, float *buf, int n, double bpm, double phase0, int rate) {
    float a = s->amt, div = fx_division_of(FX_GATE, a), depth = clampf(a * 1.6f, 0, 1);
    double b = bpm > 0 ? bpm : 120.0, bpf = b / 60.0 / rate;
    double ph = phase0 > -1e8 ? phase0 : s->g_ph;
    double x = s->g_x >= 0 ? s->g_x : ph / 0.5; x -= floor(x);
    double inc = bpf / div;
    for (int i = 0; i < n; i++) {
        float open = x < 0.5 ? 1.f : 0.f;
        s->g_env += (open - s->g_env) * 0.08f;
        float gn = 1.f - depth * (1.f - s->g_env);
        buf[2 * i] *= gn; buf[2 * i + 1] *= gn;
        x += inc; if (x >= 1) x -= 1;
    }
    s->g_ph = ph + n * bpf; s->g_x = x;
}

/* ---- crush: bit depth and sample-rate reduction ---------------------------- */
static void run_crush(FxSlot *s, float *buf, int n) {
    float a = s->amt;
    float wet = clampf(a * 8, 0, 1);
    float q = fast_exp2f(15.f - 12.f * a), iq = 1.f / q;
    float hold = 1.f + 22.f * a * a;
    for (int i = 0; i < n; i++) {
        s->c_ph += 1.f;
        if (s->c_ph >= hold) {
            s->c_ph -= hold;
            s->c_hold[0] = roundf(buf[2 * i] * q) * iq;
            s->c_hold[1] = roundf(buf[2 * i + 1] * q) * iq;
        }
        buf[2 * i] += (s->c_hold[0] - buf[2 * i]) * wet;
        buf[2 * i + 1] += (s->c_hold[1] - buf[2 * i + 1]) * wet;
    }
}

/* ---- flanger: slow tempo LFO (2 bars), short modulated delay --------------- */
static void run_flanger(FxSlot *s, float *buf, int n, double bpm, int rate) {
    float a = s->amt;
    double b = bpm > 0 ? bpm : 120.0;
    double inc = (b / 60.0) / 8.0 / rate;              /* one sweep per 8 beats */
    float mix = clampf(a * 2, 0, 1) * 0.5f, fb = 0.25f + 0.5f * a;
    float l0 = fast_sin_full((float)s->lfo), l1 = fast_sin_full((float)(s->lfo + inc * n));
    for (int i = 0; i < n; i++) {
        float lf = l0 + (l1 - l0) * i / n;
        float dms = 0.6f + (2.0f + 3.0f * a) * (0.5f + 0.5f * lf);
        float d = dms * 0.001f * rate; if (d > FL_MAX - 4) d = FL_MAX - 4;
        float rp = s->fw - d; if (rp < 0) rp += FL_MAX;
        int r0 = (int)rp; float fr = rp - r0; int r1 = (r0 + 1) & (FL_MAX - 1);
        for (int c = 0; c < 2; c++) {
            float y = s->fl[c][r0] + (s->fl[c][r1] - s->fl[c][r0]) * fr;
            s->fl[c][s->fw] = buf[2 * i + c] + y * fb;
            buf[2 * i + c] = buf[2 * i + c] * (1 - mix) + y * mix * 1.4f;
        }
        s->fw = (s->fw + 1) & (FL_MAX - 1);
    }
    s->lfo += inc * n; s->lfo -= floor(s->lfo);
}

/* ---- noise: a filtered white-noise sweep laid over the track ---------------- */
static void run_noise(FxSlot *s, float *buf, int n, int rate) {
    float a = s->amt;
    float fc = 400.f * fast_powf(4.90689f, a), nyq = rate * 0.45f; if (fc > nyq) fc = nyq;
    float g = fast_tanpif(fc / rate), k = 1.2f;
    float a1 = 1.f / (1.f + g * (g + k)), a2 = g * a1, a3 = g * a2;
    float lvl = 0.22f * a;
    for (int i = 0; i < n; i++) {
        float v0 = frand(&s->rng);
        float v3 = v0 - s->n_ic[1];
        float v1 = a1 * s->n_ic[0] + a2 * v3;
        float v2 = s->n_ic[1] + a2 * s->n_ic[0] + a3 * v3;
        s->n_ic[0] = 2 * v1 - s->n_ic[0]; s->n_ic[1] = 2 * v2 - s->n_ic[1];
        float hp = (v0 - k * v1 - v2) * lvl;
        buf[2 * i] += hp; buf[2 * i + 1] += hp * 0.9f;
    }
}

/* ---- dispatcher ----------------------------------------------------------- */
void fx_process(FxSlot *s, int type, float target, float *buf, int n, double bpm, double phase0, int rate) {
    /* Restoring the host selection after a remote gesture must let the
     * delay decay. A new gesture can still take over immediately. */
    if (target==0 && s->tail>0 && (s->type==FX_ECHO || s->type==FX_REVERB))
        type=s->type;
    if (type != s->type) reset_state(s, type);
    if (s->clear_pos >= 0 && type == FX_ECHO && s->amt <= 0 && target <= 0 && s->tail <= 0) { sweep_clear(s); return; }
    if (type == FX_OFF) return;
    if (target < 0) target = 0; if (target > 1) target = 1;
    s->target = target;
    s->amt += (target - s->amt) * 0.3f;               /* ~5 ms smoothing */
    if (s->amt < 1e-4f && target == 0) { s->amt = 0; s->g_x = -1; }
    int spill = type == FX_ECHO || type == FX_REVERB;
    if (s->amt > 0) {
        s->clear_pos = -1;
        if (s->amt > s->peak) s->peak = s->amt;
        s->tail = spill ? 6.0f : 0.05f;
    } else {
        if (s->tail <= 0 && s->r_xf <= 0 && s->f_fade >= 1.f) {
            if (spill && s->peak > 0) { s->peak = 0; if (type == FX_ECHO) { s->clear_pos = 0; s->e_div = 0; } }
            if (s->f_cut > 0) { memset(s->f_ic, 0, sizeof s->f_ic); s->f_cut = 0; }
            return;                                    /* at rest: costs nothing */
        }
        s->tail -= (float)n / rate;
        if (s->tail <= 0 && type != FX_ROLL && !(type == FX_LPF || type == FX_HPF)) return;
    }
    s->peak *= 0.9995f;
    switch (type) {
    case FX_LPF:     run_filter(s, 0, buf, n, rate); break;
    case FX_HPF:     run_filter(s, 1, buf, n, rate); break;
    case FX_ECHO:    run_echo(s, buf, n, bpm, rate); break;
    case FX_REVERB:  run_reverb(s, buf, n); break;
    case FX_ROLL:    run_roll(s, buf, n, bpm, phase0, rate); break;
    case FX_GATE:    run_gate(s, buf, n, bpm, phase0, rate); break;
    case FX_CRUSH:   run_crush(s, buf, n); break;
    case FX_FLANGER: run_flanger(s, buf, n, bpm, rate); break;
    case FX_NOISE:   run_noise(s, buf, n, rate); break;
    }
}
