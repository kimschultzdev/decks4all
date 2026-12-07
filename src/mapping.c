/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Button & MIDI mapping for the deck screen.
 *
 * Every deck-screen function is an action; pad buttons point at actions on
 * three layers (plain, SELECT held, START held), and any action can also take
 * one MIDI note or CC. The default table is the original fixed layout plus
 * the stems on the START layer. Things stay fixed so the app can never lock
 * you out: SELECT and START are the layer keys, SELECT + START quits, and
 * BROWSE always keeps a pad button. START's own action (BROWSE by default)
 * happens when START is let go without another button.
 *
 * MIDI bytes come from the platform backend in plat.c (ALSA raw MIDI on
 * Linux, WinMM on Windows, CoreMIDI on macOS) and are parsed here, once per
 * frame, without blocking. Plugging a controller in or out is noticed within
 * two seconds.
 */
#define _GNU_SOURCE
#include "od2.h"
#include "plat.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int      g_pad_map[NLAYERS][B_COUNT];
const char *LAYER_PREFIX[NLAYERS] = { "", "SELECT + ", "START + " };
MidiBind g_midi_map[NACT];
float    g_midi_fx[2];
static char g_path[1100];

static const struct { const char *key, *name; int deck, cont; } ACT[NACT] = {
    [ACT_NONE]         = { "NONE", "--", -1, 0 },
    [ACT_A_CUE]        = { "A_CUE", "Deck A  CUE", 0, 0 },
    [ACT_A_PLAY]       = { "A_PLAY", "Deck A  PLAY / PAUSE", 0, 0 },
    [ACT_A_SYNC]       = { "A_SYNC", "Deck A  SYNC", 0, 0 },
    [ACT_A_LOOP]       = { "A_LOOP", "Deck A  LOOP on / off", 0, 0 },
    [ACT_A_LOOP_X2]    = { "A_LOOP_X2", "Deck A  loop x2", 0, 0 },
    [ACT_A_LOOP_HALF]  = { "A_LOOP_HALF", "Deck A  loop \xC3\xB7" "2", 0, 0 },
    [ACT_A_KEYLOCK]    = { "A_KEYLOCK", "Deck A  KEY LOCK", 0, 0 },
    [ACT_A_HPF]        = { "A_HPF", "Deck A  HPF LOCK", 0, 0 },
    [ACT_A_TEMPO0]     = { "A_TEMPO0", "Deck A  tempo to 0", 0, 0 },
    [ACT_A_JUMP_FWD]   = { "A_JUMP_FWD", "Deck A  beat jump +16", 0, 0 },
    [ACT_A_JUMP_BACK]  = { "A_JUMP_BACK", "Deck A  beat jump -16", 0, 0 },
    [ACT_A_PFL]        = { "A_PFL", "Deck A  headphone cue", 0, 0 },
    [ACT_A_KILL_HI]    = { "A_KILL_HI", "Deck A  EQ HI kill", 0, 0 },
    [ACT_A_KILL_MID]   = { "A_KILL_MID", "Deck A  EQ MID kill", 0, 0 },
    [ACT_A_KILL_LOW]   = { "A_KILL_LOW", "Deck A  EQ LOW kill", 0, 0 },
    [ACT_A_EQ_RESET]   = { "A_EQ_RESET", "Deck A  EQ reset (flat)", 0, 0 },
    [ACT_A_GAIN_UP]    = { "A_GAIN_UP", "Deck A  GAIN +1 dB", 0, 0 },
    [ACT_A_GAIN_DOWN]  = { "A_GAIN_DOWN", "Deck A  GAIN -1 dB", 0, 0 },
    [ACT_A_GAIN_RESET] = { "A_GAIN_RESET", "Deck A  GAIN back to auto (0 dB)", 0, 0 },
    [ACT_B_CUE]        = { "B_CUE", "Deck B  CUE", 1, 0 },
    [ACT_B_PLAY]       = { "B_PLAY", "Deck B  PLAY / PAUSE", 1, 0 },
    [ACT_B_SYNC]       = { "B_SYNC", "Deck B  SYNC", 1, 0 },
    [ACT_B_LOOP]       = { "B_LOOP", "Deck B  LOOP on / off", 1, 0 },
    [ACT_B_LOOP_X2]    = { "B_LOOP_X2", "Deck B  loop x2", 1, 0 },
    [ACT_B_LOOP_HALF]  = { "B_LOOP_HALF", "Deck B  loop \xC3\xB7" "2", 1, 0 },
    [ACT_B_KEYLOCK]    = { "B_KEYLOCK", "Deck B  KEY LOCK", 1, 0 },
    [ACT_B_HPF]        = { "B_HPF", "Deck B  HPF LOCK", 1, 0 },
    [ACT_B_TEMPO0]     = { "B_TEMPO0", "Deck B  tempo to 0", 1, 0 },
    [ACT_B_JUMP_FWD]   = { "B_JUMP_FWD", "Deck B  beat jump +16", 1, 0 },
    [ACT_B_JUMP_BACK]  = { "B_JUMP_BACK", "Deck B  beat jump -16", 1, 0 },
    [ACT_B_PFL]        = { "B_PFL", "Deck B  headphone cue", 1, 0 },
    [ACT_B_KILL_HI]    = { "B_KILL_HI", "Deck B  EQ HI kill", 1, 0 },
    [ACT_B_KILL_MID]   = { "B_KILL_MID", "Deck B  EQ MID kill", 1, 0 },
    [ACT_B_KILL_LOW]   = { "B_KILL_LOW", "Deck B  EQ LOW kill", 1, 0 },
    [ACT_B_EQ_RESET]   = { "B_EQ_RESET", "Deck B  EQ reset (flat)", 1, 0 },
    [ACT_B_GAIN_UP]    = { "B_GAIN_UP", "Deck B  GAIN +1 dB", 1, 0 },
    [ACT_B_GAIN_DOWN]  = { "B_GAIN_DOWN", "Deck B  GAIN -1 dB", 1, 0 },
    [ACT_B_GAIN_RESET] = { "B_GAIN_RESET", "Deck B  GAIN back to auto (0 dB)", 1, 0 },
    [ACT_XF_LEFT]      = { "XF_LEFT", "Crossfader towards A (hold slides)", -1, 0 },
    [ACT_XF_RIGHT]     = { "XF_RIGHT", "Crossfader towards B (hold slides)", -1, 0 },
    [ACT_XF_A]         = { "XF_A", "Crossfader hard A", -1, 0 },
    [ACT_XF_B]         = { "XF_B", "Crossfader hard B", -1, 0 },
    [ACT_XF_CENTRE]    = { "XF_CENTRE", "Crossfader centre", -1, 0 },
    [ACT_ZOOM_IN]      = { "ZOOM_IN", "Waveform zoom in", -1, 0 },
    [ACT_ZOOM_OUT]     = { "ZOOM_OUT", "Waveform zoom out", -1, 0 },
    [ACT_QUANTIZE]     = { "QUANTIZE", "Quantize on / off", -1, 0 },
    [ACT_BROWSER]      = { "BROWSER", "Open BROWSE", -1, 0 },
    [ACT_MASTER_UP]    = { "MASTER_UP", "Master gain +1 dB", -1, 0 },
    [ACT_MASTER_DOWN]  = { "MASTER_DOWN", "Master gain -1 dB", -1, 0 },
    [ACT_MASTER_RESET] = { "MASTER_RESET", "Master gain back to 0 dB", -1, 0 },
    [ACT_XFADER]       = { "XFADER", "Crossfader (MIDI fader)", -1, 1 },
    [ACT_A_VOL]        = { "A_VOL", "Deck A  volume (MIDI fader)", 0, 1 },
    [ACT_B_VOL]        = { "B_VOL", "Deck B  volume (MIDI fader)", 1, 1 },
    [ACT_A_FX]         = { "A_FX", "Deck A  stick FX amount (MIDI knob)", 0, 1 },
    [ACT_B_FX]         = { "B_FX", "Deck B  stick FX amount (MIDI knob)", 1, 1 },
    [ACT_A_TEMPO]      = { "A_TEMPO", "Deck A  tempo (MIDI fader)", 0, 1 },
    [ACT_B_TEMPO]      = { "B_TEMPO", "Deck B  tempo (MIDI fader)", 1, 1 },
    [ACT_CUE_MIX]      = { "CUE_MIX", "Headphone cue / master mix (MIDI knob)", -1, 1 },
    [ACT_CUE_VOL]      = { "CUE_VOL", "Headphone level (MIDI knob)", -1, 1 },
    [ACT_A_EQ_HI]      = { "A_EQ_HI", "Deck A  EQ HI (MIDI knob)", 0, 1 },
    [ACT_A_EQ_MID]     = { "A_EQ_MID", "Deck A  EQ MID (MIDI knob)", 0, 1 },
    [ACT_A_EQ_LOW]     = { "A_EQ_LOW", "Deck A  EQ LOW (MIDI knob)", 0, 1 },
    [ACT_B_EQ_HI]      = { "B_EQ_HI", "Deck B  EQ HI (MIDI knob)", 1, 1 },
    [ACT_B_EQ_MID]     = { "B_EQ_MID", "Deck B  EQ MID (MIDI knob)", 1, 1 },
    [ACT_B_EQ_LOW]     = { "B_EQ_LOW", "Deck B  EQ LOW (MIDI knob)", 1, 1 },
    [ACT_A_GAIN]       = { "A_GAIN", "Deck A  GAIN +-12 dB (MIDI knob)", 0, 1 },
    [ACT_B_GAIN]       = { "B_GAIN", "Deck B  GAIN +-12 dB (MIDI knob)", 1, 1 },
    [ACT_MASTER_GAIN]  = { "MASTER_GAIN", "Master gain -12..+6 dB (MIDI knob)", -1, 1 },
    [ACT_A_STEM_VOC]   = { "A_STEM_VOC", "Deck A  stem VOCALS mute", 0, 0 },
    [ACT_A_STEM_DRM]   = { "A_STEM_DRM", "Deck A  stem DRUMS mute", 0, 0 },
    [ACT_A_STEM_BAS]   = { "A_STEM_BAS", "Deck A  stem BASS mute", 0, 0 },
    [ACT_A_STEM_INS]   = { "A_STEM_INS", "Deck A  stem OTHER (INS) mute", 0, 0 },
    [ACT_A_STEMS_ALL]  = { "A_STEMS_ALL", "Deck A  all stems back on", 0, 0 },
    [ACT_B_STEM_VOC]   = { "B_STEM_VOC", "Deck B  stem VOCALS mute", 1, 0 },
    [ACT_B_STEM_DRM]   = { "B_STEM_DRM", "Deck B  stem DRUMS mute", 1, 0 },
    [ACT_B_STEM_BAS]   = { "B_STEM_BAS", "Deck B  stem BASS mute", 1, 0 },
    [ACT_B_STEM_INS]   = { "B_STEM_INS", "Deck B  stem OTHER (INS) mute", 1, 0 },
    [ACT_B_STEMS_ALL]  = { "B_STEMS_ALL", "Deck B  all stems back on", 1, 0 },
    [ACT_A_STEM_VOC_VOL] = { "A_STEM_VOC_VOL", "Deck A  stem VOCALS level (MIDI fader)", 0, 1 },
    [ACT_A_STEM_DRM_VOL] = { "A_STEM_DRM_VOL", "Deck A  stem DRUMS level (MIDI fader)", 0, 1 },
    [ACT_A_STEM_BAS_VOL] = { "A_STEM_BAS_VOL", "Deck A  stem BASS level (MIDI fader)", 0, 1 },
    [ACT_A_STEM_INS_VOL] = { "A_STEM_INS_VOL", "Deck A  stem OTHER level (MIDI fader)", 0, 1 },
    [ACT_B_STEM_VOC_VOL] = { "B_STEM_VOC_VOL", "Deck B  stem VOCALS level (MIDI fader)", 1, 1 },
    [ACT_B_STEM_DRM_VOL] = { "B_STEM_DRM_VOL", "Deck B  stem DRUMS level (MIDI fader)", 1, 1 },
    [ACT_B_STEM_BAS_VOL] = { "B_STEM_BAS_VOL", "Deck B  stem BASS level (MIDI fader)", 1, 1 },
    [ACT_B_STEM_INS_VOL] = { "B_STEM_INS_VOL", "Deck B  stem OTHER level (MIDI fader)", 1, 1 },
};

const char *action_name(int a) { return a > 0 && a < NACT ? ACT[a].name : "--"; }
int action_deck(int a) { return a > 0 && a < NACT ? ACT[a].deck : -1; }
int action_continuous(int a) { return a > 0 && a < NACT ? ACT[a].cont : 0; }

/* the original fixed layout, plus the stems while START is held */
static void start_layer_defaults(void) {
    int *t = g_pad_map[LAYER_START];
    t[B_Y] = ACT_A_STEM_VOC; t[B_X] = ACT_A_STEM_DRM; t[B_L1] = ACT_A_STEM_BAS; t[B_L2] = ACT_A_STEM_INS;
    t[B_B] = ACT_B_STEM_VOC; t[B_A] = ACT_B_STEM_DRM; t[B_R1] = ACT_B_STEM_BAS; t[B_R2] = ACT_B_STEM_INS;
    t[B_L3] = ACT_A_STEMS_ALL; t[B_R3] = ACT_B_STEMS_ALL;
}
void mapping_defaults(void) {
    memset(g_pad_map, 0, sizeof g_pad_map);
    int *p = g_pad_map[0], *s = g_pad_map[1];
    start_layer_defaults();
    p[B_Y] = ACT_A_CUE;  p[B_X] = ACT_A_PLAY;  p[B_B] = ACT_B_CUE;  p[B_A] = ACT_B_PLAY;
    p[B_L1] = ACT_A_SYNC; p[B_R1] = ACT_B_SYNC; p[B_L2] = ACT_A_LOOP; p[B_R2] = ACT_B_LOOP;
    p[B_LEFT] = ACT_XF_LEFT; p[B_RIGHT] = ACT_XF_RIGHT; p[B_UP] = ACT_ZOOM_IN; p[B_DOWN] = ACT_ZOOM_OUT;
    p[B_START] = ACT_BROWSER; p[B_L3] = ACT_A_JUMP_FWD; p[B_R3] = ACT_B_JUMP_FWD;
    s[B_Y] = ACT_A_KEYLOCK; s[B_X] = ACT_A_HPF; s[B_B] = ACT_B_KEYLOCK; s[B_A] = ACT_B_HPF;
    s[B_L1] = ACT_A_LOOP_X2; s[B_L2] = ACT_A_LOOP_HALF; s[B_R1] = ACT_B_LOOP_X2; s[B_R2] = ACT_B_LOOP_HALF;
    s[B_LEFT] = ACT_XF_A; s[B_RIGHT] = ACT_XF_B; s[B_DOWN] = ACT_XF_CENTRE; s[B_UP] = ACT_QUANTIZE;
    s[B_L3] = ACT_A_TEMPO0; s[B_R3] = ACT_B_TEMPO0;
    memset(g_midi_map, 0, sizeof g_midi_map);
}

/* ---- doing things -------------------------------------------------------- */
static const float ZOOMS[] = { 2, 3, 4, 6, 8, 12, 16 };

static void zoom_step(int dir) {
    int z = 3;
    for (int i = 0; i < 7; i++) if (fabsf(ZOOMS[i] - g_ui.zoom) < 0.01f) z = i;
    z += dir; if (z < 0) z = 0; if (z > 6) z = 6;
    g_ui.zoom = ZOOMS[z];
    ui_toast("ZOOM %g s", g_ui.zoom);
}

static void pfl_toggle(int k) {
    g_eng.pfl[k] = !g_eng.pfl[k];
    ui_toast("DECK %c HEADPHONE CUE %s", 'A' + k, g_eng.pfl[k] ? "ON" : "OFF");
}

static const char *BAND[3] = { "HI", "MID", "LOW" };
static void eq_kill(int k, int band) {
    Deck *d = &g_eng.deck[k];
    d->eq_kill[band] = !d->eq_kill[band];
    ui_toast("DECK %c  %s %s", 'A' + k, BAND[band], d->eq_kill[band] ? "KILLED" : "BACK");
}
static void eq_reset(int k) {
    Deck *d = &g_eng.deck[k];
    for (int b = 0; b < 3; b++) { d->eq[b] = 0.5f; d->eq_kill[b] = 0; }
    ui_toast("DECK %c  EQ FLAT", 'A' + k);
}

static void stem_toggle(int k, int st) {
    Deck *d = &g_eng.deck[k];
    if (!deck_stem_mode(k)) { ui_toast("DECK %c: no stems on this track", 'A' + k); return; }
    d->stem_mute[st] = !d->stem_mute[st];
    ui_toast("DECK %c  %s %s", 'A' + k, STEM_SHORT[st], d->stem_mute[st] ? "MUTED" : "ON");
}
static void stems_all(int k) {
    Deck *d = &g_eng.deck[k];
    for (int s = 0; s < NSTEMS; s++) { d->stem_mute[s] = 0; d->stem_vol[s] = 1.f; }
    if (deck_stem_mode(k)) ui_toast("DECK %c  ALL STEMS ON", 'A' + k);
}

static void gain_step(int k, float step) {
    Deck *d = &g_eng.deck[k];
    deck_trim(d, step == 0 ? 0 : roundf(d->trim_db + step));
    float au = autogain_db(d->track);
    if (g_eng.ag_on) ui_toast("DECK %c  GAIN %+.0f dB  (auto %+.1f dB)", 'A' + k, d->trim_db, au);
    else ui_toast("DECK %c  GAIN %+.0f dB", 'A' + k, d->trim_db);
}

static void action_down(int a) {
    Deck *A = &g_eng.deck[0], *B = &g_eng.deck[1];
    switch (a) {
    case ACT_A_CUE: deck_cue_down(A); break;          case ACT_B_CUE: deck_cue_down(B); break;
    case ACT_A_PLAY: deck_play(A); break;             case ACT_B_PLAY: deck_play(B); break;
    case ACT_A_SYNC: deck_sync_toggle(A); break;      case ACT_B_SYNC: deck_sync_toggle(B); break;
    case ACT_A_LOOP: deck_loop_toggle(A); break;      case ACT_B_LOOP: deck_loop_toggle(B); break;
    case ACT_A_LOOP_X2: deck_loop_scale(A, 2.f); break;   case ACT_B_LOOP_X2: deck_loop_scale(B, 2.f); break;
    case ACT_A_LOOP_HALF: deck_loop_scale(A, .5f); break; case ACT_B_LOOP_HALF: deck_loop_scale(B, .5f); break;
    case ACT_A_KEYLOCK: deck_keylock_toggle(A); break; case ACT_B_KEYLOCK: deck_keylock_toggle(B); break;
    case ACT_A_HPF: deck_hpf_toggle(A); break;        case ACT_B_HPF: deck_hpf_toggle(B); break;
    case ACT_A_TEMPO0: deck_tempo_reset(A); break;    case ACT_B_TEMPO0: deck_tempo_reset(B); break;
    case ACT_A_JUMP_FWD: deck_beat_jump(A, 16); break; case ACT_B_JUMP_FWD: deck_beat_jump(B, 16); break;
    case ACT_A_JUMP_BACK: deck_beat_jump(A, -16); break; case ACT_B_JUMP_BACK: deck_beat_jump(B, -16); break;
    case ACT_A_PFL: pfl_toggle(0); break;             case ACT_B_PFL: pfl_toggle(1); break;
    case ACT_A_KILL_HI: eq_kill(0, 0); break;         case ACT_B_KILL_HI: eq_kill(1, 0); break;
    case ACT_A_KILL_MID: eq_kill(0, 1); break;        case ACT_B_KILL_MID: eq_kill(1, 1); break;
    case ACT_A_KILL_LOW: eq_kill(0, 2); break;        case ACT_B_KILL_LOW: eq_kill(1, 2); break;
    case ACT_A_EQ_RESET: eq_reset(0); break;          case ACT_B_EQ_RESET: eq_reset(1); break;
    case ACT_A_GAIN_UP: gain_step(0, 1); break;       case ACT_B_GAIN_UP: gain_step(1, 1); break;
    case ACT_A_GAIN_DOWN: gain_step(0, -1); break;    case ACT_B_GAIN_DOWN: gain_step(1, -1); break;
    case ACT_A_GAIN_RESET: gain_step(0, 0); break;    case ACT_B_GAIN_RESET: gain_step(1, 0); break;
    case ACT_XF_LEFT:  g_eng.xfade -= 0.05f; if (g_eng.xfade < 0) g_eng.xfade = 0; break;
    case ACT_XF_RIGHT: g_eng.xfade += 0.05f; if (g_eng.xfade > 1) g_eng.xfade = 1; break;
    case ACT_XF_A: g_eng.xfade = 0.f; ui_toast("CROSSFADER: A"); break;
    case ACT_XF_B: g_eng.xfade = 1.f; ui_toast("CROSSFADER: B"); break;
    case ACT_XF_CENTRE: g_eng.xfade = .5f; ui_toast("CROSSFADER: centre"); break;
    case ACT_A_STEM_VOC: case ACT_A_STEM_DRM: case ACT_A_STEM_BAS: case ACT_A_STEM_INS: stem_toggle(0, a - ACT_A_STEM_VOC); break;
    case ACT_B_STEM_VOC: case ACT_B_STEM_DRM: case ACT_B_STEM_BAS: case ACT_B_STEM_INS: stem_toggle(1, a - ACT_B_STEM_VOC); break;
    case ACT_A_STEMS_ALL: stems_all(0); break;
    case ACT_B_STEMS_ALL: stems_all(1); break;
    case ACT_ZOOM_IN: zoom_step(-1); break;
    case ACT_ZOOM_OUT: zoom_step(+1); break;
    case ACT_QUANTIZE: g_eng.quantize = !g_eng.quantize; g_set.quantize = g_eng.quantize; ui_toast("QUANTIZE %s", g_eng.quantize ? "ON" : "OFF"); break;
    case ACT_BROWSER: g_ui.browser = 1; break;
    case ACT_MASTER_UP: case ACT_MASTER_DOWN: case ACT_MASTER_RESET:
        master_manual(a == ACT_MASTER_RESET ? 0 : roundf(g_eng.master_db) + (a == ACT_MASTER_UP ? 1 : -1));
        g_set.headroom_db = (int)lroundf(g_eng.master_db);
        if (g_eng.mg_on) ui_toast("MASTER %+.0f dB  (auto %+.1f dB)", g_eng.master_db, g_eng.mg_auto);
        else ui_toast("MASTER %+.0f dB", g_eng.master_db);
        break;
    }
}

static void action_up(int a) {
    if (a == ACT_A_CUE) deck_cue_up(&g_eng.deck[0]);
    else if (a == ACT_B_CUE) deck_cue_up(&g_eng.deck[1]);
}

/* faders and knobs: v 0..127 */
static void action_value(int a, int v) {
    float x = v / 127.f;
    switch (a) {
    case ACT_XFADER: g_eng.xfade = x; break;
    case ACT_A_VOL: g_eng.deck[0].volume = x; break;
    case ACT_B_VOL: g_eng.deck[1].volume = x; break;
    case ACT_A_FX: case ACT_B_FX: {                  /* centre detent = off */
        float f = (v - 64) / 63.f; if (fabsf(f) < 0.03f) f = 0; if (f < -1) f = -1;
        g_midi_fx[a == ACT_B_FX] = f; break;
    }
    case ACT_A_TEMPO: case ACT_B_TEMPO: {
        Deck *d = &g_eng.deck[a == ACT_B_TEMPO];
        float f = (v - 64) / 63.f; if (abs(v - 64) <= 1) f = 0; if (f < -1) f = -1;
        deck_tempo_nudge(d, f * d->range - d->tempo); break;
    }
    case ACT_A_EQ_HI: case ACT_A_EQ_MID: case ACT_A_EQ_LOW:
    case ACT_B_EQ_HI: case ACT_B_EQ_MID: case ACT_B_EQ_LOW: {
        int k = a >= ACT_B_EQ_HI, band = (a - (k ? ACT_B_EQ_HI : ACT_A_EQ_HI));
        g_eng.deck[k].eq[band] = abs(v - 64) <= 1 ? 0.5f : x;      /* centre detent = 0 dB */
        break;
    }
    case ACT_A_GAIN: case ACT_B_GAIN:                   /* centre detent = 0 dB */
        deck_trim(&g_eng.deck[a == ACT_B_GAIN], abs(v - 64) <= 1 ? 0.f : (v - 64) / 63.f * 12.f); break;
    case ACT_MASTER_GAIN:                              /* centre detent = 0 dB; -12 .. +6 */
        master_manual(abs(v - 64) <= 1 ? 0.f : v < 64 ? (v - 64) / 64.f * 12.f : (v - 64) / 63.f * 6.f);
        g_set.headroom_db = (int)lroundf(g_eng.master_db); break;
    case ACT_A_STEM_VOC_VOL: case ACT_A_STEM_DRM_VOL: case ACT_A_STEM_BAS_VOL: case ACT_A_STEM_INS_VOL:
        g_eng.deck[0].stem_vol[a - ACT_A_STEM_VOC_VOL] = x; break;
    case ACT_B_STEM_VOC_VOL: case ACT_B_STEM_DRM_VOL: case ACT_B_STEM_BAS_VOL: case ACT_B_STEM_INS_VOL:
        g_eng.deck[1].stem_vol[a - ACT_B_STEM_VOC_VOL] = x; break;
    case ACT_CUE_MIX: g_eng.cue_mix = x; g_set.cue_mix = (int)lroundf(x * 100); break;
    case ACT_CUE_VOL: g_eng.cue_level = x; g_set.cue_level = (int)lroundf(x * 100); break;
    }
}

/* ---- pad --------------------------------------------------------------------- */
static int g_held_act[B_COUNT];

void mapping_pad_press(int btn, int layer) {
    int a = g_pad_map[layer >= 0 && layer < NLAYERS ? layer : 0][btn];
    g_held_act[btn] = a;
    if (a) action_down(a);
}
void mapping_pad_release(int btn) {
    int a = g_held_act[btn];
    g_held_act[btn] = 0;
    if (a) action_up(a);
}
int mapping_held_action(int btn) { return g_held_act[btn]; }

int mapping_pad_of(int act, int *layer, int *btn) {
    for (int l = 0; l < NLAYERS; l++)
        for (int b = 0; b < B_COUNT; b++)
            if (g_pad_map[l][b] == act) { *layer = l; *btn = b; return 1; }
    return 0;
}
int mapping_layer_used(int layer) {
    for (int b = 0; b < B_COUNT; b++) if (g_pad_map[layer][b]) return 1;
    return 0;
}

static int pad_count(int act) {
    int n = 0;
    for (int l = 0; l < NLAYERS; l++) for (int b = 0; b < B_COUNT; b++) n += g_pad_map[l][b] == act;
    return n;
}

int mapping_assign_pad(int act, int layer, int btn, char *msg, size_t n) {
    msg[0] = 0;
    if (act <= 0 || act >= NACT) return 0;
    if (action_continuous(act)) { snprintf(msg, n, "This one is for a MIDI fader or knob"); return 0; }
    if (btn == B_SELECT) { snprintf(msg, n, "SELECT is the layer key -- pick another button"); return 0; }
    if (layer == LAYER_SELECT && btn == B_START) { snprintf(msg, n, "SELECT + START always quits"); return 0; }
    if (layer == LAYER_START && btn == B_START) { snprintf(msg, n, "START is the START layer key -- pick another button"); return 0; }
    int prev = g_pad_map[layer][btn];
    if (prev == ACT_BROWSER && act != ACT_BROWSER && pad_count(ACT_BROWSER) <= 1) {
        snprintf(msg, n, "That button opens BROWSE -- move BROWSE first"); return 0;
    }
    for (int l = 0; l < NLAYERS; l++) for (int b = 0; b < B_COUNT; b++) if (g_pad_map[l][b] == act) g_pad_map[l][b] = ACT_NONE;
    g_pad_map[layer][btn] = act;
    if (prev && prev != act) snprintf(msg, n, "%s%s taken from: %s", LAYER_PREFIX[layer], BNAME[btn], action_name(prev));
    else snprintf(msg, n, "%s%s -> %s", LAYER_PREFIX[layer], BNAME[btn], action_name(act));
    return 1;
}

void mapping_clear(int act, char *msg, size_t n) {
    msg[0] = 0;
    if (act <= 0 || act >= NACT) return;
    if (act == ACT_BROWSER) snprintf(msg, n, "BROWSE keeps its button (MIDI cleared)");
    else for (int l = 0; l < NLAYERS; l++) for (int b = 0; b < B_COUNT; b++) if (g_pad_map[l][b] == act) g_pad_map[l][b] = ACT_NONE;
    memset(&g_midi_map[act], 0, sizeof g_midi_map[act]);
}

void midi_bind_text(const MidiBind *m, char *b, size_t n) {
    if (m->type == 1) snprintf(b, n, "NOTE %d  ch %d", m->num, m->ch + 1);
    else if (m->type == 2) snprintf(b, n, "CC %d  ch %d", m->num, m->ch + 1);
    else snprintf(b, n, "--");
}

/* ---- save / load ------------------------------------------------------------- */
static int act_by_key(const char *k) {
    for (int a = 1; a < NACT; a++) if (!strcmp(ACT[a].key, k)) return a;
    return 0;
}
static int btn_by_name(const char *k) {
    for (int b = 0; b < B_COUNT; b++) if (!strcmp(BNAME[b], k)) return b;
    return -1;
}

void mapping_save(void) {
    if (!g_path[0]) return;
    char tmp[1200]; snprintf(tmp, sizeof tmp, "%s.tmp", g_path);
    FILE *f = fopen(tmp, "w");
    if (!f) { od2_log("mapping: cannot write %s", g_path); return; }
    fprintf(f, "# decks4all button & MIDI mapping. Edit in the app: BROWSE > R2 > Button & MIDI mapping.\n");
    fprintf(f, "# Delete this file to get the default layout back.\n");
    static const char *LN[NLAYERS] = { "plain", "select", "start" };
    for (int l = 0; l < NLAYERS; l++)
        for (int b = 0; b < B_COUNT; b++)
            if (g_pad_map[l][b]) fprintf(f, "pad %s %s %s\n", LN[l], BNAME[b], ACT[g_pad_map[l][b]].key);
    fprintf(f, "start_layer_saved 1\n");
    for (int a = 1; a < NACT; a++) {
        MidiBind *m = &g_midi_map[a];
        if (m->type) fprintf(f, "midi %s %d %d %s\n", m->type == 1 ? "note" : "cc", m->ch + 1, m->num, ACT[a].key);
    }
    if (fclose(f) == 0) plat_replace_file(tmp, g_path); else remove(tmp);
    od2_log("mapping: saved");
}

void mapping_load(const char *data_dir) {
    snprintf(g_path, sizeof g_path, "%s/mapping.conf", data_dir);
    mapping_defaults();
    FILE *f = fopen(g_path, "r");
    if (!f) return;
    memset(g_pad_map, 0, sizeof g_pad_map);
    char line[256]; int start_saved = 0;
    while (fgets(line, sizeof line, f)) {
        char w1[16], w2[16], w3[16], w4[32]; int ch, num;
        if (!strncmp(line, "start_layer_saved", 17)) { start_saved = 1; continue; }
        if (sscanf(line, "pad %15s %15s %31s", w2, w3, w4) == 3) {
            int b = btn_by_name(w3), a = act_by_key(w4), l = !strcmp(w2, "select") ? LAYER_SELECT : !strcmp(w2, "start") ? LAYER_START : LAYER_PLAIN;
            if (b >= 0 && b != B_SELECT && a && !action_continuous(a) && !(l != LAYER_PLAIN && b == B_START)) g_pad_map[l][b] = a;
        } else if (sscanf(line, "midi %15s %d %d %31s", w1, &ch, &num, w4) == 4) {
            int a = act_by_key(w4);
            if (a && ch >= 1 && ch <= 16 && num >= 0 && num <= 127) {
                g_midi_map[a].type = !strcmp(w1, "note") ? 1 : 2;
                g_midi_map[a].ch = (uint8_t)(ch - 1); g_midi_map[a].num = (uint8_t)num;
            }
        }
    }
    fclose(f);
    if (!start_saved) {                               /* a 1.1 mapping: add the stems layer, where free */
        int keep[B_COUNT]; memcpy(keep, g_pad_map[LAYER_START], sizeof keep);
        start_layer_defaults();
        for (int b = 0; b < B_COUNT; b++) {
            int a = g_pad_map[LAYER_START][b];
            if (keep[b]) g_pad_map[LAYER_START][b] = keep[b];
            else if (a && pad_count(a) > 1) g_pad_map[LAYER_START][b] = 0;
        }
    }
    if (!pad_count(ACT_BROWSER)) {                    /* never lock the user out */
        int b = g_pad_map[0][B_START] ? -1 : B_START;
        if (b < 0) for (int i = 0; i < B_COUNT && b < 0; i++) if (i != B_SELECT && !g_pad_map[0][i]) b = i;
        g_pad_map[0][b < 0 ? B_START : b] = ACT_BROWSER;
    }
    od2_log("mapping: loaded %s", g_path);
}

/* ---- MIDI input ---------------------------------------------------------------- */
static int    g_mfd = -1;
static char   g_mname[160];
static double g_mscan;
static int    g_learn = -1;
static uint8_t g_st, g_d[2]; static int g_need, g_have, g_sysex;
static uint8_t g_ccbtn[16][128];                      /* last CC value, for CC used as a button */

const char *mapping_midi_device(void) { return g_mfd >= 0 ? g_mname : NULL; }
void mapping_midi_learn(int act) { g_learn = act; }
int  mapping_midi_learning(void) { return g_learn; }

static void midi_open(void) {
    if (plat_midi_open(g_mname, sizeof g_mname)) {
        g_mfd = 1;
        g_st = 0; g_have = 0; g_sysex = 0;
        od2_log("midi: opened %s", g_mname);
        ui_toast("MIDI: %s connected", g_mname);
    }
}

static void midi_message(int type, int ch, int num, int val) {
    /* type 1 note on, 0 note off, 2 CC */
    if (g_learn > 0 && (type == 1 || type == 2)) {
        int t = type == 1 ? 1 : 2;
        for (int a = 1; a < NACT; a++)
            if (g_midi_map[a].type == t && g_midi_map[a].ch == ch && g_midi_map[a].num == num) memset(&g_midi_map[a], 0, sizeof g_midi_map[a]);
        g_midi_map[g_learn].type = (uint8_t)t; g_midi_map[g_learn].ch = (uint8_t)ch; g_midi_map[g_learn].num = (uint8_t)num;
        char b[48]; midi_bind_text(&g_midi_map[g_learn], b, sizeof b);
        ui_toast("%s -> %s", b, action_name(g_learn));
        g_learn = -1;
        return;
    }
    int t = type == 2 ? 2 : 1;
    for (int a = 1; a < NACT; a++) {
        MidiBind *m = &g_midi_map[a];
        if (m->type != t || m->ch != ch || m->num != num) continue;
        if (action_continuous(a)) action_value(a, type == 0 ? 0 : val);
        else if (t == 1) { if (type == 1) action_down(a); else action_up(a); }
        else {                                        /* CC as a button: crossing 64 */
            int was = g_ccbtn[ch][num] >= 64, now = val >= 64;
            if (now && !was) action_down(a); else if (!now && was) action_up(a);
        }
    }
    if (type == 2) g_ccbtn[ch][num] = (uint8_t)val;
}

static void midi_bytes(const uint8_t *buf, int r) {
    for (int i = 0; i < r; i++) {
        uint8_t b = buf[i];
        if (b >= 0xF8) continue;                      /* clock and other real-time bytes */
        if (b >= 0xF0) { g_st = 0; g_sysex = b == 0xF0; continue; }
        if (g_sysex) continue;
        if (b & 0x80) { g_st = b; g_have = 0; g_need = (b & 0xE0) == 0xC0 ? 1 : 2; continue; }
        if (!g_st) continue;
        g_d[g_have++] = b;
        if (g_have < g_need) continue;
        g_have = 0;                                   /* running status keeps g_st */
        int hi = g_st & 0xF0, ch = g_st & 0x0F;
        if (hi == 0x90) midi_message(g_d[1] ? 1 : 0, ch, g_d[0], g_d[1]);
        else if (hi == 0x80) midi_message(0, ch, g_d[0], 0);
        else if (hi == 0xB0) midi_message(2, ch, g_d[0], g_d[1]);
    }
}
void mapping_midi_inject(const uint8_t *b, int n) { midi_bytes(b, n); }

/* returns the number of MIDI bytes handled (the main loop treats them as input) */
int mapping_midi_poll(void) {
    double now = now_seconds();
    if (g_mfd < 0) {
        if (now - g_mscan > 2.0) { g_mscan = now; midi_open(); }
        return 0;
    }
    uint8_t buf[512];
    int total = 0;
    for (int guard = 0; guard < 8; guard++) {
        int r = plat_midi_read(buf, sizeof buf);
        if (r < 0) {
            od2_log("midi: %s gone", g_mname);
            ui_toast("MIDI: %s disconnected", g_mname);
            plat_midi_close(); g_mfd = -1; g_mscan = now;
            return total;
        }
        midi_bytes(buf, r); total += r;
        if (r < (int)sizeof buf) break;
    }
    return total;
}
