/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Stick FX: one slot for stick UP and one for stick DOWN on each deck.
 *
 * Every effect here is cheap on purpose (a Cortex-A35 runs two decks of
 * WSOLA key lock beside them): a handful of multiply-adds per sample, no FFT,
 * no oversampling. A slot costs nothing while it is at rest; echo, reverb and
 * freeze keep ringing after the stick springs back (spill-over) and then go quiet.
 *
 * amount 0..1 comes from the stick (already scaled to the stick's real reach).
 * The adjustable numbers come from the settings table (fxparam.c); the UI may
 * change them at any time, so each is read once per block.
 * Tempo-based effects follow the deck's effective BPM and beat grid.
 */
#include "od2.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

const char *FX_SHORT[NFX] = { "OFF", "LPF", "HPF", "ECHO", "VERB", "ROLL", "GATE", "CRUSH", "FLANGE", "NOISE", "", "FREEZE" };

#define ECHO_MAX (48000 * 3)
#define ROLL_MAX (48000 * 2)
#define ECHO_TAIL 6.0f        /* seconds echo and reverb ring after the stick */
#define ECHO_TAIL_MAX 25.0f
#define ECHO_FB_DEF 0.55f     /* the table's default for Repeats (fxparam.c) */
static const int RV_COMB[4] = { 1116, 1188, 1277, 1356 };
static const int RV_AP[2]   = { 556, 441 };
#define RV_SPREAD 23
/* the delay lines of FREEZE, in samples at 44100 Hz: 0.1 s on
 * average. FREEZE stretches them to its Repeat time (0.5 s: 3.8 s in all, eb
 * holds 6 s at 48 kHz). */
static const int CL_LEN[8] = { 2657, 3049, 3527, 3907, 4337, 4787, 5303, 5861 };
#define CL_REP 0.1f           /* the Repeat time CL_LEN stands for */
#define FREEZE_IN 0.43f       /* into the network: the drone as loud as the input */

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
    for (int i = 0; i < 8; i++) s->c_len[i] = s->c_base[i] = (int)(CL_LEN[i] * sc);
    s->c_rep = CL_REP;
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
/* stick depth -> beat division, shared by ROLL and GATE */
static float division(float a) { return a < 0.35f ? 0.5f : a < 0.6f ? 0.25f : a < 0.85f ? 0.125f : 0.0625f; }
/* ROLL and GATE can be set to a fixed beat length (0: from the stick) */
float fx_division_of(int type, float a) {
    if (type == FX_ROLL || type == FX_GATE) {
        float beats = fxparam_num(type, 0);
        if (beats > 0) return beats;
    }
    return division(a);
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

static int is_cloud(int type) { return type == FX_FREEZE; }

/* empty the network and put it at rest, in one go: about 34000 floats at
 * 44.1 kHz, 36400 at 48 kHz (FREEZE: up to five times that) */
static void clear_cloud(FxSlot *s) {
    int total = 0;
    for (int i = 0; i < 8; i++) total += s->c_len[i];
    memset(s->eb, 0, sizeof(float) * (size_t)total);
    memset(s->c_pos, 0, sizeof s->c_pos); memset(s->c_lp, 0, sizeof s->c_lp);
    s->c_state = 0; s->c_left = 0; s->c_out = 0; s->c_in = 0; s->c_dry = 1.f;
    s->c_level = 0; s->c_floor = 0; s->c_wait = 0;
}

/* an empty network with the delay lines of a Repeat time: emptied over the old
 * lengths too, so nothing is left behind the new ones */
static void set_cloud(FxSlot *s, float rep) {
    clear_cloud(s);
    if (rep == s->c_rep) return;
    for (int i = 0; i < 8; i++) s->c_len[i] = rep == CL_REP ? s->c_base[i] : (int)(s->c_base[i] * (rep / CL_REP));
    s->c_rep = rep;
    clear_cloud(s);
}

/* seconds FREEZE catches: enough to fill its longest line (1.33 x Repeat time) */
static float freeze_catch(float rep) { return fmaxf(0.25f, 1.35f * rep); }

static void reset_state(FxSlot *s, int type) {
    if (is_cloud(s->type) || is_cloud(type)) set_cloud(s, CL_REP);
    s->type = type; s->since = 0; s->amt = 0; s->peak = 0; s->tail = 0;
    memset(s->f_ic, 0, sizeof s->f_ic); s->f_cut = 0; s->f_fade = 1.f; s->clear_pos = -1; s->send = 0;
    s->ed = 0; s->elp[0] = s->elp[1] = 0; s->ed_old = 0; s->exf = 0; s->e_div = 0; s->e_pend = 0; s->e_cnt = 0;
    memset(s->rc_lp, 0, sizeof s->rc_lp);
    s->r_state = 0; s->r_xf = 0;
    s->g_env = 1; s->c_ph = 0; s->fw = 0; s->n_dry = 1; s->n_type = -1; s->n_new = 0;
    memset(s->n_ch, 0, sizeof s->n_ch);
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
    /* two stages: Q 0.54 and, by default, Q 1.5 -- Butterworth-ish with a little bite */
    const float K[2] = { 1.85f, fxparam_num(hp ? FX_HPF : FX_LPF, 0) };   /* resonance */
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

/* let the tail last `secs` from the release; only ever makes it longer, so
 * the settings and the tempo may change during the ring-out */
static void ring_for(FxSlot *s, float secs) {
    float left = secs - s->since;
    if (left > s->tail) s->tail = left;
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
    const float fb = fxparam_num(FX_ECHO, 0), out = fxparam_num(FX_ECHO, 1);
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
        buf[2 * i] += yl * out; buf[2 * i + 1] += yr * out;
    }
    s->send = send1;
    /* more repeats than the default ring longer than the dispatcher's
     * ECHO_TAIL: until they are 60 dB down, counted from the release */
    if (fb > ECHO_FB_DEF)
        ring_for(s, clampf(s->ed / rate * 3.f / -log10f(fb), ECHO_TAIL, ECHO_TAIL_MAX));
}

/* ---- reverb: Freeverb-lite (4 combs, 2 allpasses per side), mono send ----- */
static void run_reverb(FxSlot *s, float *buf, int n) {
    float send0 = s->send, send1 = s->amt;
    float fb = fxparam_num(FX_REVERB, 0) + 0.06f * s->peak, damp = fxparam_num(FX_REVERB, 1);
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

/* ---- roll: loop a beat slice from the next grid line; deck keeps running -- */
static void run_roll(FxSlot *s, float *buf, int n, double bpm, double phase0, int rate) {
    float a = s->amt;
    double b = bpm > 0 ? bpm : 120.0;
    double bpf = b / 60.0 / rate;                     /* beats per output frame */
    float div = fx_division_of(FX_ROLL, a);
    int len = (int)(div * 60.0 / b * rate); if (len < 64) len = 64; if (len > ROLL_MAX) len = ROLL_MAX;
    if (a < 0.04f) { if (s->r_state == 3) s->r_xf = 1; s->r_state = 0; }
    else if (s->r_state == 0) { s->r_state = 1; s->r_div = div; s->r_slot = -1e18; }
    else if (div != s->r_div) {
        if (s->r_state == 3 && len <= s->r_cap) { s->r_len = len; s->r_div = div; if (s->r_pos >= len) s->r_pos %= len; }
        else { s->r_state = 1; s->r_div = div; s->r_slot = -1e18; }
    }
    for (int i = 0; i < n; i++) {
        float l = buf[2 * i], r = buf[2 * i + 1];
        if (s->r_state == 1) {
            /* start capturing on the next division line of the grid */
            int go = phase0 < -1e8;
            if (!go) {
                double slot = floor((phase0 + i * bpf) / s->r_div);
                if (s->r_slot > -1e17 && slot != s->r_slot) go = 1;
                s->r_slot = slot;
            }
            if (go) { s->r_state = 2; s->r_pos = 0; s->r_len = len; }
        }
        if (s->r_state == 2) {
            s->ro[2 * s->r_pos] = l; s->ro[2 * s->r_pos + 1] = r;
            if (++s->r_pos >= s->r_len) { s->r_state = 3; s->r_cap = s->r_len; s->r_pos = 0; }
        } else if (s->r_state == 3) {
            int fl = 48, p = s->r_pos;
            float e = p < fl ? (float)p / fl : p > s->r_len - fl ? (float)(s->r_len - p) / fl : 1.f;
            buf[2 * i] = s->ro[2 * p] * e; buf[2 * i + 1] = s->ro[2 * p + 1] * e;
            s->r_last[0] = buf[2 * i]; s->r_last[1] = buf[2 * i + 1];
            if (++s->r_pos >= s->r_len) s->r_pos = 0;
        }
        if (s->r_xf > 0) {                             /* back to the live deck */
            buf[2 * i] = l * (1 - s->r_xf) + s->r_last[0] * s->r_xf;
            buf[2 * i + 1] = r * (1 - s->r_xf) + s->r_last[1] * s->r_xf;
            s->r_xf -= 1.f / 96; if (s->r_xf < 0) s->r_xf = 0;
        }
    }
}

/* ---- gate: tempo-synced chop, depth grows with the stick ------------------- */
static void run_gate(FxSlot *s, float *buf, int n, double bpm, double phase0, int rate) {
    float a = s->amt, div = fx_division_of(FX_GATE, a), depth = clampf(a * 1.6f, 0, 1);
    float open_time = fxparam_num(FX_GATE, 1);         /* share of each step */
    double b = bpm > 0 ? bpm : 120.0, bpf = b / 60.0 / rate;
    double ph = phase0 > -1e8 ? phase0 : s->g_ph;
    double x = ph / div; x -= floor(x);
    double inc = bpf / div;
    for (int i = 0; i < n; i++) {
        float open = x < open_time ? 1.f : 0.f;
        s->g_env += (open - s->g_env) * 0.08f;
        float gn = 1.f - depth * (1.f - s->g_env);
        buf[2 * i] *= gn; buf[2 * i + 1] *= gn;
        x += inc; if (x >= 1) x -= 1;
    }
    s->g_ph = ph + n * bpf;
}

/* ---- crush: bit depth and sample-rate reduction ---------------------------- */
static void run_crush(FxSlot *s, float *buf, int n) {
    float a = s->amt;
    float wet = clampf(a * 8, 0, 1);
    float q = fast_exp2f(15.f - 12.f * a), iq = 1.f / q;
    int type = (int)fxparam_num(FX_CRUSH, 0);           /* 0 both, 1 bits, 2 rate */
    float hold = type == 1 ? 1.f : 1.f + 22.f * a * a;
    for (int i = 0; i < n; i++) {
        s->c_ph += 1.f;
        if (s->c_ph >= hold) {
            s->c_ph -= hold;
            for (int c = 0; c < 2; c++)
                s->c_hold[c] = type == 2 ? buf[2 * i + c] : roundf(buf[2 * i + c] * q) * iq;
        }
        buf[2 * i] += (s->c_hold[0] - buf[2 * i]) * wet;
        buf[2 * i + 1] += (s->c_hold[1] - buf[2 * i + 1]) * wet;
    }
}

/* ---- flanger: slow tempo LFO (2 bars), short modulated delay --------------- */
static void run_flanger(FxSlot *s, float *buf, int n, double bpm, int rate) {
    float a = s->amt;
    double b = bpm > 0 ? bpm : 120.0;
    double inc = (b / 60.0) / fxparam_num(FX_FLANGER, 0) / rate;   /* beats per sweep */
    float mix = clampf(a * 2, 0, 1) * 0.5f, fb = (0.25f + 0.5f * a) * fxparam_num(FX_FLANGER, 1);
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

/* ---- noise: a sweep of noise laid over the track, which fades with the push
 * down to "Track underneath" (100 %: not at all). WHITE and PURPLE go through a
 * high-pass that rises with the push, BROWN, which has next to no highs, through
 * a low-pass that opens. PERLIN has no filter: random slopes at regular points,
 * joined smoothly, and the push sets the points closer together.
 * Width: a second noise is added on one side and taken away on the other. At
 * 100 % the sides have nothing in common; in mono only the first one is left. */
enum { NT_WHITE, NT_PURPLE, NT_BROWN, NT_PERLIN };

static inline float noise_source(FxSlot *s, int c, int type, float leak, const double *inc) {
    float w, y = 0;
    switch (type) {
    case NT_PURPLE:                                    /* the difference: +6 dB per octave */
        w = frand(&s->rng); y = w - s->n_ch[c].x; s->n_ch[c].x = w; return y;
    case NT_BROWN:                                     /* the sum: -6 dB per octave */
        return s->n_ch[c].x = s->n_ch[c].x * leak + frand(&s->rng);
    case NT_PERLIN:
        for (int k = 0; k < 2; k++) {
            float *g = s->n_ch[c].g[k], t;
            if ((s->n_ch[c].ph[k] += inc[k]) >= 1) { s->n_ch[c].ph[k] -= 1; g[0] = g[1]; g[1] = frand(&s->rng); }
            t = (float)s->n_ch[c].ph[k];
            float a = g[0] * t, b = g[1] * (t - 1);
            y += (a + (b - a) * t * t * t * (t * (t * 6 - 15) + 10)) * (k ? .5f : 1);
        }
        return y;
    default: return frand(&s->rng);
    }
}

static void run_noise(FxSlot *s, float *buf, int n, int rate) {
    /* PURPLE and PERLIN about as loud as WHITE at a full push (LUFS); BROWN stays
     * 5 dB below, its peaks are already 5 dB higher */
    static const float LEVEL[4] = { 1, .6f, .13f, 3.f };
    float a = s->amt, width = fxparam_num(FX_NOISE, 3);
    int want = (int)fxparam_num(FX_NOISE, 2), wide;
    if (s->n_type < 0) { s->n_type = want; s->n_mid = -1; }
    int type = s->n_type, leaves = type != want;       /* out in this block, the new one in from the next */
    float in0 = s->n_new ? 0 : 1, in1 = leaves ? 0 : 1;
    float fc = type == NT_BROWN ? 250.f * fast_powf(5.5f, a) : 400.f * fast_powf(4.90689f, a), nyq = rate * 0.45f;
    if (fc > nyq) fc = nyq;
    float g = fast_tanpif(fc / rate), k = 1.2f;
    float a1 = 1.f / (1.f + g * (g + k)), a2 = g * a1, a3 = g * a2;
    float lvl = 0.22f * a * fxparam_num(FX_NOISE, 0) * LEVEL[type];  /* loudness */
    float leak = 1.f - 6.2831853f * 80.f / rate;   /* BROWN: nothing below 80 Hz, it only costs level */
    double inc[2]; inc[0] = 250.f * fast_powf(3.85f, a) / rate; inc[1] = 2 * inc[0];
    float dry0 = s->n_dry, dry1 = 1.f - a * (1.f - fxparam_num(FX_NOISE, 1));
    float mid1 = cosf(width * 0.78539816f), side1 = sinf(width * 0.78539816f);
    if (s->n_mid < 0) { s->n_mid = mid1; s->n_side = side1; }
    float mid0 = s->n_mid, side0 = s->n_side, right = 0.9f + 0.1f * width;
    wide = side0 > 0 || side1 > 0;
    for (int i = 0; i < n; i++) {
        float x = (float)(i + 1) / n, v[2] = { 0, 0 };
        for (int c = 0; c <= wide; c++) {
            float v0 = noise_source(s, c, type, leak, inc), *ic = s->n_ch[c].ic;
            if (type == NT_PERLIN) { v[c] = v0; continue; }
            float v3 = v0 - ic[1];
            float v1 = a1 * ic[0] + a2 * v3;
            float v2 = ic[1] + a2 * ic[0] + a3 * v3;
            ic[0] = 2 * v1 - ic[0]; ic[1] = 2 * v2 - ic[1];
            v[c] = type == NT_BROWN ? v2 : v0 - k * v1 - v2;
        }
        float in = in0 + (in1 - in0) * x, dry = dry0 + (dry1 - dry0) * x;
        float m = v[0] * lvl * in * (mid0 + (mid1 - mid0) * x), e = v[1] * lvl * in * (side0 + (side1 - side0) * x);
        buf[2 * i] = buf[2 * i] * dry + (m + e); buf[2 * i + 1] = buf[2 * i + 1] * dry + (m - e) * right;
    }
    s->n_dry = dry1; s->n_mid = mid1; s->n_side = side1;
    s->n_new = leaves;
    if (leaves) { s->n_type = want; memset(s->n_ch, 0, sizeof s->n_ch); }
}

/* ---- freeze: an eight-line feedback delay network -------------------------
 * The lines lie end to end in the slot's echo buffer. They are mixed by a
 * Householder matrix, which keeps the energy exactly, and nothing is taken away
 * on the way round, so what was caught stays. */
enum { CL_REST, CL_CATCH, CL_HOLD, CL_FADE };

static inline float slew(float v, float to, float step) { return v + clampf(to - v, -step, step); }

static void run_cloud(FxSlot *s, float *buf, int n, int rate) {
    float a = s->amt;
    float under = fxparam_num(FX_FREEZE, 0), fade = fxparam_num(FX_FREEZE, 1), rep = fxparam_num(FX_FREEZE, 2);
    /* The amount glides (main.c), so a release is no step: the drone keeps
     * the highest level of this catch until the amount is below half of
     * it, and fades from there. After that a clear rise is a new push,
     * during the fade and after it, so an eased stick that is still held
     * catches nothing. Once the amount has been below 0.04, the fade over,
     * a push from 0.04 on catches as the first one did. */
    if (a < 0.04f) s->c_wait = 0;
    if ((s->c_state == CL_CATCH || s->c_state == CL_HOLD) && rep != s->c_rep && a >= 0.04f) {
        s->c_state = CL_FADE; s->c_left = rate / 200;   /* a new Repeat time: 5 ms out, then catch anew */
        s->c_floor = a; s->c_wait = 0;
    }
    if (s->c_state == CL_REST || s->c_state == CL_FADE) {
        if (a < s->c_floor) s->c_floor = a;
        int rise = a > 0.04f && a >= s->c_floor + fminf(0.1f, 0.5f * s->c_level);
        if (s->c_state == CL_REST && a > 0.04f && (!s->c_wait || rise)) {
            set_cloud(s, rep);
            s->c_state = CL_CATCH; s->c_left = (int)(freeze_catch(rep) * rate);
        } else if (s->c_state == CL_FADE && rise && s->c_left > rate / 200)
            s->c_left = rate / 200;                /* 5 ms out, then catch anew */
    }
    if (s->c_state == CL_CATCH || s->c_state == CL_HOLD) {
        if (a > s->c_level) s->c_level = a;
        if (a < 0.04f || a < 0.5f * s->c_level) {
            s->c_state = CL_FADE; s->c_left = (int)(fade * rate); s->c_floor = a;
            s->c_wait = a >= 0.04f;
        }
    }
    /* as loud at any Repeat time: the caught energy spreads over the lines */
    float in_to = s->c_state == CL_CATCH ? FREEZE_IN * sqrtf(s->c_rep / CL_REP * 0.25f / freeze_catch(s->c_rep)) : 0;
    float dry_to = s->c_state == CL_HOLD ? 1.f - s->c_level * (1.f - under) : 1.f;
    float out_to = s->c_state == CL_CATCH || s->c_state == CL_HOLD ? s->c_level : 0;
    float fall = 0;
    if (s->c_state == CL_FADE && s->c_left > 0) fall = s->c_out / s->c_left;
    if (s->amt > 0) ring_for(s, fade + 0.1f);
    float *line[8], *p = s->eb;
    for (int k = 0; k < 8; k++) { line[k] = p; p += s->c_len[k]; }
    const float step = 1.f / (0.02f * rate);           /* 20 ms for a full swing */
    const int fading = s->c_state == CL_FADE;
    for (int i = 0; i < n; i++) {
        float l = buf[2 * i], r = buf[2 * i + 1];
        s->c_in = slew(s->c_in, in_to, step);
        s->c_dry = slew(s->c_dry, dry_to, step);
        if (fading) { s->c_out -= fall; if (s->c_out < 0) s->c_out = 0; }
        else s->c_out = slew(s->c_out, out_to, step);
        float in = (l + r) * 0.5f * s->c_in, y[8], sum = 0;
        for (int k = 0; k < 8; k++) {
            y[k] = line[k][s->c_pos[k]];
            float v = y[k];
            /* -240 dB: a dying tail ends in exact 0, never in denormals */
            s->c_lp[k] = fabsf(v) > 1e-12f ? v : 0;
            sum += s->c_lp[k];
        }
        sum *= 0.25f;
        for (int k = 0; k < 8; k++) {
            line[k][s->c_pos[k]] = in + (s->c_lp[k] - sum);
            if (++s->c_pos[k] >= s->c_len[k]) s->c_pos[k] = 0;
        }
        buf[2 * i] = l * s->c_dry + (y[0] - y[2] + y[4] - y[6]) * s->c_out;
        buf[2 * i + 1] = r * s->c_dry + (y[1] - y[3] + y[5] - y[7]) * s->c_out;
    }
    if (s->c_state == CL_CATCH || s->c_state == CL_FADE) {
        s->c_left -= n;
        if (s->c_left <= 0) {
            if (s->c_state == CL_CATCH) s->c_state = CL_HOLD;
            else { s->c_state = CL_REST; s->c_out = 0; }
        }
    }
}

/* ---- dispatcher ----------------------------------------------------------- */
void fx_process(FxSlot *s, int type, float target, float *buf, int n, double bpm, double phase0, int rate) {
    /* Restoring the host selection after a remote gesture must let the
     * delay decay. A new gesture can still take over immediately. */
    if (target==0 && s->tail>0 && (s->type==FX_ECHO || s->type==FX_REVERB || is_cloud(s->type)))
        type=s->type;
    if (type != s->type) reset_state(s, type);
    if (s->clear_pos >= 0 && type == FX_ECHO && s->amt <= 0 && target <= 0 && s->tail <= 0) { sweep_clear(s); return; }
    if (type == FX_OFF) return;
    if (target < 0) target = 0; if (target > 1) target = 1;
    s->target = target;
    /* ~5 ms smoothing; FREEZE ramps its own gains, sample by sample */
    s->amt += (target - s->amt) * (is_cloud(type) ? 1.f : 0.3f);
    if (s->amt < 1e-4f && target == 0) s->amt = 0;
    int spill = type == FX_ECHO || type == FX_REVERB;   /* ring for ECHO_TAIL */
    if (s->amt > 0) {
        s->clear_pos = -1;
        if (s->amt > s->peak) s->peak = s->amt;
        s->tail = spill ? ECHO_TAIL : 0.05f;           /* FREEZE asks for more */
        s->since = 0;
    } else {
        if (s->tail <= 0 && s->r_xf <= 0 && s->f_fade >= 1.f) {
            if (spill && s->peak > 0) { s->peak = 0; if (type == FX_ECHO) { s->clear_pos = 0; s->e_div = 0; } }
            if (is_cloud(type) && s->peak > 0) { s->peak = 0; clear_cloud(s); }
            if (s->f_cut > 0) { memset(s->f_ic, 0, sizeof s->f_ic); s->f_cut = 0; }
            return;                                    /* at rest: costs nothing */
        }
        s->tail -= (float)n / rate;
        s->since += (float)n / rate;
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
    case FX_FREEZE:  run_cloud(s, buf, n, rate); break;
    }
}
