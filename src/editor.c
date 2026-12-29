/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Grid editor: fixes one track's beat grid by hand.
 *
 * The grid is two numbers: BPM and first_beat (seconds, a bar line). Beats
 * fall every 60/BPM s from there and every 4th beat starts a bar. Fixing a
 * grid is therefore:
 *   - offset wrong (lines miss the kicks)  -> snap a beat to a hit, or nudge
 *   - bar count wrong (1 lands on a 3)     -> "beat 1 here"
 *   - drift along the track                -> BPM, pivoting on the anchor
 * Edits apply live (to any deck holding the same track) and are saved as a
 * small override file next to the analysis cache, a moment after the last
 * change and again when the editor closes.
 */
#include "od2.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Editor g_ed;
static char g_cache_dir[1024];

static int has_grid(void) {
    return g_ed.t && atomic_load(&g_ed.t->analysed) == 1 && g_ed.t->bpm > 0;
}

/* first_beat is kept inside the first bar so bar numbers start at 1 */
static double norm_fb(double fb, double bpm) {
    double bar = 4 * 60.0 / bpm;
    fb = fmod(fb, bar);
    if (fb < 0) fb += bar;
    return fb;
}

void editor_set_grid(Track *t, double bpm, double fb, int phase) {
    engine_lock();
    t->bpm = bpm; t->first_beat = fb; t->bar_phase = phase;
    atomic_store(&t->analysed, 1);
    for (int k = 0; k < 2; k++) {                    /* same file on a deck, other object */
        Track *dt = g_eng.deck[k].track;
        if (dt && dt != t && !strcmp(dt->path, t->path)) {
            dt->bpm = bpm; dt->first_beat = fb; dt->bar_phase = phase;
            atomic_store(&dt->analysed, 1);
        }
    }
    engine_unlock();
}

static void apply_grid(double bpm, double fb, int phase, int user) {
    Track *t = g_ed.t;
    if (bpm < 40) bpm = 40; if (bpm > 300) bpm = 300;
    if (user) fb = norm_fb(fb, bpm);
    editor_set_grid(t, bpm, fb, phase);
    g_ed.user_grid = user;
    if (user) { g_ed.dirty = 1; g_ed.dirty_at = now_seconds(); }
    library_set_grid(t->path, bpm, user);
}

/* Manual sidecars store a downbeat. Preserve the detected bar during
 * nudges, tempo edits and snaps, even when the track starts with a pickup. */
static void apply(double bpm, double fb, int user) {
    int phase = has_grid() ? g_ed.t->bar_phase : 0;
    apply_grid(bpm, fb - phase * 60.0 / bpm, 0, user);
}

/* On a client's copy the file here is a temporary one: the host has the track. */
static void send_grid(void) {
    client_edit_grid(g_ed.t->bpm, norm_fb(g_ed.t->first_beat - g_ed.t->bar_phase * 60.0 / g_ed.t->bpm, g_ed.t->bpm));
}
static void store_cues(void) {
    if (!editor_local_preview_active()) cues_save(g_cache_dir, g_ed.t->path, &g_ed.cues, 0);
}

static void save_now(void) {
    if (!g_ed.t || !g_ed.dirty) return;
    if (g_ed.user_grid && has_grid() && editor_local_preview_active()) send_grid();
    else if (g_ed.user_grid && has_grid()) {
        grid_override_save(g_cache_dir, g_ed.t->path, g_ed.t->bpm, g_ed.t->first_beat);
        od2_log("grid: saved %s  %.3f BPM  first beat %.4f s", g_ed.t->title, g_ed.t->bpm, g_ed.t->first_beat);
    }
    g_ed.dirty = 0;
}

void editor_open(const char *path, const char *cache_dir) {
    if (g_ed.open) editor_close();
    snprintf(g_cache_dir, sizeof g_cache_dir, "%s", cache_dir);
    Track *t = NULL;
    for (int k = 0; k < 2; k++)                      /* already on a deck: share it */
        if (g_eng.deck[k].track && !strcmp(g_eng.deck[k].track->path, path)
            && atomic_load(&g_eng.deck[k].track->stem_state) != STEMS_LOADING) {   /* (stems may still be dropped while loading) */
            t = g_eng.deck[k].track; track_retain(t); break;
        }
    if (!t) t = track_load(path, g_eng.rate, cache_dir, 0);
    memset(&g_ed, 0, sizeof g_ed);
    g_ed.t = t; g_ed.open = 1; g_ed.zoom = 4.f; g_ed.anchor = -1;
    cues_load(cache_dir, t->path, &g_ed.cues);
    engine_lock();
    g_eng.preview_route=split_decks(g_eng.out_mode) && !g_eng.dev && !g_eng.offline?4:0;
    g_eng.ed_track = t; g_eng.ed_pos = 0; g_eng.ed_playing = 0; g_eng.ed_metro = 1; g_eng.ed_last_beat = -1000000;
    engine_unlock();
    atomic_fetch_add(&g_eng.ed_jumps, 1);
    editor_poll();
}

void editor_close(void) {
    if (!g_ed.open) return;
    save_now();
    if (g_ed.cues_dirty) store_cues();
    engine_lock();
    g_eng.ed_track = NULL; g_eng.ed_playing = 0;
    engine_unlock();
    track_release(g_ed.t);
    g_ed.t = NULL; g_ed.open = 0;
}

void editor_hotcue(int slot) {
    if (!g_ed.t || slot < 0 || slot >= 8) return;
    double p=editor_pos();
    if (p < 0 || p >= 3000) return;
    g_ed.cues.hot[slot]=p;
    g_ed.cues.end[slot]=0;
    g_ed.cues.mask |= 1u<<slot;
    g_ed.cues_dirty=1;
    store_cues();
    if (editor_local_preview_active()) client_edit_hotcue(slot,p);
    for (int k=0;k<2;k++) {
        Deck *d=&g_eng.deck[k];
        if (d->track && !strcmp(d->track->path,g_ed.t->path)) d->cues=g_ed.cues;
    }
    ui_toast("HOT CUE %d SET  %.2fs",slot+1,p);
}

static void editor_sync_cues(void) {
    for (int k=0;k<2;k++) {
        Deck *d=&g_eng.deck[k];
        if (d->track && g_ed.t && !strcmp(d->track->path,g_ed.t->path)) d->cues=g_ed.cues;
    }
}

void editor_hotcue_delete(int slot) {
    if (!g_ed.t || slot < 0 || slot >= 8 || !(g_ed.cues.mask & (1u << slot))) return;
    g_ed.cues.mask &= ~(1u << slot);
    g_ed.cues.hot[slot] = g_ed.cues.end[slot] = 0;
    g_ed.cues_dirty = 1;
    store_cues();
    if (editor_local_preview_active()) client_edit_hotcue(slot, -1);
    editor_sync_cues();
    ui_toast("HOT CUE %d DELETED", slot + 1);
}

void editor_client_grid(Deck *d, double bpm, double downbeat) {
    Track *t = d->track;
    bpm = round(bpm * 1e4) / 1e4;                    /* it came as a float */
    editor_set_grid(t, bpm, norm_fb(downbeat, bpm), 0);
    library_set_grid(t->path, bpm, 1);
    grid_override_save(track_cache_dir(), t->path, bpm, t->first_beat);
    od2_log("grid: saved %s  %.3f BPM  first beat %.4f s (from a client)", t->title, bpm, t->first_beat);
}

void editor_client_hotcue(Deck *d, int slot, double seconds) {
    CueBank *c = &d->cues;
    if (seconds < 0) c->mask &= ~(1u << slot); else c->mask |= 1u << slot;
    c->hot[slot] = seconds < 0 ? 0 : seconds; c->end[slot] = 0;
    cues_save(track_cache_dir(), d->track->path, c, 0);
    Deck *o = &g_eng.deck[!d->id];                   /* the same track may be on both, or in the editor here */
    if (o->track && !strcmp(o->track->path, d->track->path)) o->cues = *c;
    if (g_ed.t && !strcmp(g_ed.t->path, d->track->path)) g_ed.cues = *c;
}

void editor_hotcue_clear_all(void) {
    if (!g_ed.t || !g_ed.cues.mask) { ui_toast("NO HOT CUES TO CLEAR"); return; }
    for (int i = 0; i < 8; i++) if (g_ed.cues.mask >> i & 1 && editor_local_preview_active()) client_edit_hotcue(i, -1);
    memset(&g_ed.cues, 0, sizeof g_ed.cues);
    g_ed.cues_dirty = 1;
    store_cues();
    editor_sync_cues();
    ui_toast("ALL HOT CUES CLEARED");
}

void editor_poll(void) {
    Track *t = g_ed.t;
    if (!t) return;
    int an = atomic_load(&t->analysed);
    if (an != 0 && !g_ed.have_orig) {
        g_ed.orig_bpm = t->bpm; g_ed.orig_fb = t->first_beat; g_ed.orig_phase = t->bar_phase; g_ed.have_orig = 1;
        double b, o;
        g_ed.orig_user = g_ed.user_grid = grid_override_load(g_cache_dir, t->path, &b, &o);
    }
    if (an != 0 && !g_ed.parked && !g_eng.ed_playing) {
        double cue = an == 1 ? t->default_cue : t->audio_start;
        engine_lock(); g_eng.ed_pos = cue * t->rate; engine_unlock();
        atomic_fetch_add(&g_eng.ed_jumps, 1);
        g_ed.parked = 1;
    }
    if (g_ed.dirty && now_seconds() - g_ed.dirty_at > 1.5) save_now();
}

double editor_pos(void) {
    if (!g_ed.t) return 0;
    if (remote_library_client() && !editor_local_preview_active()) return remote_seconds(2);
    return editor_display_pos(now_seconds()) / g_ed.t->rate;
}

void editor_seek(double s) {
    Track *t = g_ed.t; if (!t) return;
    double len = (double)atomic_load(&t->frames_ready) / t->rate;
    if (s < 0) s = 0; if (len > 0 && s > len - 0.01) s = len - 0.01;
    g_eng.ed_pos = s * t->rate;
    atomic_fetch_add(&g_eng.ed_jumps, 1);
}

void editor_seek_beats(int n) {
    double p = editor_pos();
    if (!has_grid()) { editor_seek(p + n * 0.5); return; }
    double per = 60.0 / g_ed.t->bpm, fb = g_ed.t->first_beat;
    double k = round((p - fb) / per);
    editor_seek(fb + (k + n) * per);
}

void editor_toggle_play(void) {
    if (!g_ed.t) return;
    if (split_decks(g_eng.out_mode) && !g_eng.offline && !g_eng.dev) return;
    engine_lock();
    g_eng.ed_playing = !g_eng.ed_playing;
    g_eng.ed_last_beat = -1000000;
    engine_unlock();
    atomic_fetch_add(&g_eng.ed_jumps, 1);
}

int editor_bar_beat(double s, int *bar, int *beat) {
    if (!has_grid()) return 0;
    double per = 60.0 / g_ed.t->bpm;
    long k = (long)floor((s - g_ed.t->first_beat) / per + 1e-6);
    long grid_beat = k + g_ed.t->bar_phase;
    long bar_index = grid_beat >= 0 ? grid_beat / 4 : -((-grid_beat + 3) / 4);
    if (bar_index < 0) return 0;
    *bar = (int)bar_index + 1; *beat = (int)(grid_beat - bar_index * 4) + 1;
    return 1;
}

/* ---- edits ------------------------------------------------------------------ */

void editor_shift_ms(double ms) {
    if (!has_grid()) return;
    if (g_ed.anchor >= 0) g_ed.anchor += ms / 1000.0;
    apply(g_ed.t->bpm, g_ed.t->first_beat + ms / 1000.0, 1);
}

/* BPM changes keep the anchor beat (or the beat nearest the playhead) still */
void editor_bpm_set(double bpm) {
    Track *t = g_ed.t;
    if (!t) return;
    if (!has_grid()) {                               /* no analysis: start a grid here */
        apply(bpm, editor_pos(), 1);
        g_ed.anchor = t->first_beat;
        return;
    }
    if (bpm < 40) bpm = 40; if (bpm > 300) bpm = 300;
    double per0 = 60.0 / t->bpm, per1 = 60.0 / bpm, fb = t->first_beat;
    double a = g_ed.anchor >= 0 ? g_ed.anchor : editor_pos();
    double k = round((a - fb) / per0), beat = fb + k * per0;
    if (g_ed.anchor < 0) g_ed.anchor = beat;
    apply(bpm, beat - k * per1, 1);
}

void editor_round_bpm(void) {
    if (!has_grid()) return;
    double b = round(g_ed.t->bpm);
    if (fabs(b - g_ed.t->bpm) < 1e-9) return;
    editor_bpm_set(b);
}

/* the grid line nearest the playhead becomes beat 1 of a bar */
void editor_set_downbeat(void) {
    if (!has_grid()) return;
    double per = 60.0 / g_ed.t->bpm, fb = g_ed.t->first_beat, p = editor_pos();
    double b = fb + round((p - fb) / per) * per;
    g_ed.anchor = b;
    apply_grid(g_ed.t->bpm, b, 0, 1);
}

/* ---- finding the beat -------------------------------------------------------
 * Same rule as the analysis (analysis.c), so a snapped grid and an automatic
 * grid agree: full-band energy in 1 ms windows on the track's own ms grid,
 * the attack is the steepest 3 ms rise in log energy within +/-40 ms, and it
 * counts only if it is louder than -40 dB and jumps more than ~6 dB. One
 * beat can be fooled by a hat or a bass note; the median of 32 is not. */
static float fine_ln(const Track *tr, long i) {
    double len = tr->rate / FINE_RATE;
    int64_t a = (int64_t)(i * len), b = (int64_t)((i + 1) * len);
    if (a < 0 || b >= atomic_load(&((Track *)tr)->frames_ready) || b <= a) return logf(1e-6f);
    double s = 0;
    if (tr->windowed && track_run(tr, a, (int)(b - a)) < b - a) {   /* a long track: not decoded here */
        int16_t tmp[2 * 256];
        int m = b - a < 256 ? (int)(b - a) : 256;
        if (track_read_sync((Track *)tr, a, tmp, m) != m) return logf(1e-6f);
        for (int i = 0; i < m; i++) { float x = 0.5f * (tmp[2 * i] + tmp[2 * i + 1]) / 32768.f; s += x * x; }
        return logf((float)(s / m) + 1e-6f);
    }
    for (int64_t f = a; f < b; f++) { float x = 0.5f * (track_sample(tr, f, 0) + track_sample(tr, f, 1)); s += x * x; }
    return logf((float)(s / (double)(b - a)) + 1e-6f);
}

static int attack_near(const Track *tr, double t, double *at) {
    long c = (long)(t * FINE_RATE);
    float f[86];                                     /* windows c-42 .. c+43 */
    for (int j = 0; j < 86; j++) f[j] = fine_ln(tr, c - 42 + j);
    float bd = 0, peak = -99; int bi = -1;
    for (int i = 2; i <= 82; i++) {                  /* c-40 .. c+40 */
        float d = f[i + 1] - f[i - 2];
        if (d > bd) { bd = d; bi = i; }
        if (f[i] > peak) peak = f[i];
    }
    if (bi < 0 || peak <= -9.2f || bd <= 1.4f) return 0;
    *at = (c - 42 + bi) / FINE_RATE;
    return 1;
}

/* Stack the 32 beats around t (period per) and find the attack in the
 * average: one sharp jump where the kicks line up, nothing in a breakdown.
 * Returns the offset of that attack from t, 0 if there is no clear one. */
static int beat_offset(double t, double per, double *off) {
    enum { D = 45, NB = 32 };
    double F[2 * D + 4]; memset(F, 0, sizeof F);
    double bias = 0; int n = 0;
    for (int j = -NB / 2; j < NB / 2; j++) {
        double b = t + j * per;
        if (b < 0.1) continue;
        long c = (long)floor(b * FINE_RATE);
        bias += c / FINE_RATE - b;
        for (int d = -D - 2; d <= D + 1; d++) F[d + D + 2] += fine_ln(g_ed.t, c + d);
        n++;
    }
    if (n < 12) return 0;
    for (int i = 0; i < 2 * D + 4; i++) F[i] /= n;
    bias /= n;
    double br = 0; int bd = 0;
    for (int d = -40; d <= 40; d++) {
        double r = F[d + 1 + D + 2] - F[d - 2 + D + 2];
        if (r > br) { br = r; bd = d; }
    }
    if (getenv("OD2_HITDBG")) od2_log("fold: %d beats, attack %+d ms, jump %.2f", n, bd, br);
    if (br < 1.2) return 0;                          /* no steady beat here (about +5 dB average jump) */
    *off = bd / FINE_RATE + bias;
    return 1;
}

/* Y: the beat nearest the playhead moves exactly onto the playhead.
 * BPM and bar count stay; predictable, and as precise as the zoom. */
void editor_beat_here(void) {
    Track *t = g_ed.t;
    if (!t) return;
    double p = editor_pos();
    if (!has_grid()) { apply(120, p, 1); g_ed.anchor = p; return; }
    double per = 60.0 / t->bpm, k = round((p - t->first_beat) / per);
    g_ed.anchor = p;
    apply(t->bpm, p - k * per, 1);
}

/* SELECT+Y: find the kicks around the playhead (32 beats stacked) and put
 * the beat on them; refuses when there is no steady kick to find. */
void editor_snap_to_hit(void) {
    Track *t = g_ed.t;
    if (!t) return;
    double p = editor_pos(), off = 0, at;
    double per = has_grid() ? 60.0 / t->bpm : 0.5;
    /* search around the grid's own beats: "the grid is close, pull it onto the kicks" */
    if (has_grid()) p = t->first_beat + round((p - t->first_beat) / per) * per;
    int ok = beat_offset(p, per, &off);
    (void)at;
    if (!ok) { ui_toast("No steady kick here -- use Y with the playhead on a kick"); return; }
    double h = p + off;
    if (!has_grid()) { apply(120, h, 1); g_ed.anchor = h; return; }
    double k = round((h - t->first_beat) / per);
    g_ed.anchor = h;
    apply(t->bpm, h - k * per, 1);
    if (!g_eng.ed_playing) editor_seek(h);
    ui_toast("BEAT SNAPPED TO THE KICKS");
}

void editor_revert(void) {
    if (!g_ed.t || !g_ed.have_orig || g_ed.orig_bpm <= 0) return;
    apply_grid(g_ed.orig_bpm, g_ed.orig_fb, g_ed.orig_phase, g_ed.orig_user);
    if (!g_ed.orig_user) { grid_override_clear(g_cache_dir, g_ed.t->path); g_ed.dirty = 0; }
    else { g_ed.dirty = 1; g_ed.dirty_at = now_seconds(); }
    if (editor_local_preview_active()) send_grid();
    g_ed.anchor = -1;
}

void editor_auto(void) {
    Track *t = g_ed.t;
    if (!t) return;
    AnalysisResult r;
    if (cache_load_raw(g_cache_dir, t->path, &r) != 0 || r.bpm <= 0) { ui_toast("No analysis to go back to yet"); return; }
    free(r.wave);
    grid_override_clear(g_cache_dir, t->path);
    apply_grid(r.bpm, r.first_beat, r.bar_phase, 0);
    if (editor_local_preview_active()) send_grid();
    g_ed.dirty = 0; g_ed.anchor = -1;
}
