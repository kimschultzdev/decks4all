/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Settings: opened from the browser with R2, saved to $OD2_DATA/settings.conf.
 *
 * The rows are named in od2.h (SET_SKIN ... SET_CREDITS, in list order); the
 * comment there says what a new setting needs. Pages of their own (Gain &
 * loudness, Stems, Layout, Audio routing) have their own row lists further
 * down (gain_row_*, stem_row_*, layout_row_*, audio_row_*). settings.conf is
 * "key = value" lines: unknown keys are skipped, missing ones keep their
 * default, so old and new versions can share one file. */
#include "od2.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Settings g_set = { 0, 60, 600, 0, 1, 16, 1, 0, 6, 0, { { FX_HPF, FX_LPF }, { FX_HPF, FX_LPF } }, 0,
                   OUT_STEREO, 0, 0, 80, 1, 0, "", "",
                   1, -14, AGM_TOP30, 3, 18, 0, TRIM_PER_TRACK, 1, -14, 2, 6, 0, -2, 0, 0,
                   1, STEM_FADE_SHORT, 0,   /* stems: load, mute fade, keep mutes */
                   1, 1, 1, 1,              /* layout: stem faders, EQ, hint lines, stem lanes */
                   0, 0,                    /* look: palette, waveform colours (skin is the first field) */
                   BACKDROP_PILLS,          /* FRUTIGER AERO background */
                   0 };                     /* text size: NORMAL */
const char *STEM_FADE_NAMES[NSTEMFADE] = { "QUICK (15 ms)", "1/4 BEAT", "1/2 BEAT", "1 BEAT", "2 BEATS" };
static char g_path[1100];

static const int FPS_V[]   = { 30, 60 };
static const int HPF_V[]   = { 300, 400, 600, 800, 1000, 1500 };
static const int RANGE_V[] = { 6, 10, 16, 100 };
static const int ZOOM_V[]  = { 2, 3, 4, 6, 8, 12, 16 };
#define N(a) ((int)(sizeof a / sizeof a[0]))

static const char *NAMES[NSETTINGS] = {       /* the list's labels, by row (od2.h) */
    [SET_SKIN] = "Skin", [SET_PALETTE] = "Colours", [SET_WAVE] = "Waveform colours",
    [SET_BACKDROP] = "Background (FRUTIGER AERO)",
    [SET_FPS] = "Frame rate", [SET_HPF] = "HPF lock frequency", [SET_MASTER_GAIN] = "Master gain (manual)",
    [SET_KEYLOCK] = "Key lock on new decks", [SET_RANGE] = "Pitch range", [SET_QUANTIZE] = "Quantize",
    [SET_STATS] = "Show DSP / FPS", [SET_ZOOM] = "Default waveform zoom", [SET_XCURVE] = "Crossfader curve",
    [SET_FX_AU] = "Deck A stick UP", [SET_FX_AD] = "Deck A stick DOWN", [SET_FX_BU] = "Deck B stick UP", [SET_FX_BD] = "Deck B stick DOWN",
    [SET_PLAY_QUANT] = "Play button quantization", [SET_GAIN] = "Gain & loudness (auto-gain, master, limiter)",
    [SET_PLAYED] = "Played-track marks (this set)", [SET_KEYSRC] = "Key shown", [SET_BPM_RANGE] = "BPM range for this folder",
    [SET_STEMS] = "Stems", [SET_LAYOUT] = "Layout (what the deck screen shows)",
    [SET_TEXT] = "Text size (browser & controls)", [SET_CONTROLS] = "Controls -- every button, big text", [SET_MAPPING] = "Button & MIDI mapping",
    [SET_AUDIO] = "Audio routing & headphone cue", [SET_CREDITS] = "Credits",
};
const char *TEXT_SIZE_NAMES[NTEXTSIZES] = { "NORMAL", "LARGE", "HUGE" };
const char *BACKDROP_NAMES[NBACKDROPS] = { "GRADIENT", "BUBBLES", "PILLS", "BEACH", "UNDERWATER", "SMILEY" };
const char *settings_name(int i) { return i >= 0 && i < NSETTINGS ? NAMES[i] : ""; }

void settings_value(int i, char *b, size_t n) {
    switch (i) {
    case SET_SKIN: snprintf(b, n, "%s", SKIN_NAMES[g_set.skin]); break;
    case SET_PALETTE: snprintf(b, n, "%s", ui_palette_name(g_set.skin, g_set.palette)); break;
    case SET_WAVE: snprintf(b, n, "%s", ui_wave_name(g_set.wave)); break;
    case SET_BACKDROP: snprintf(b, n, "%s%s", BACKDROP_NAMES[g_set.backdrop], g_set.skin == 2 ? "" : "  (shows on FRUTIGER AERO)"); break;
    case SET_FPS: snprintf(b, n, "%d fps", g_set.fps); break;
    case SET_HPF: snprintf(b, n, "%d Hz", g_set.hpf_hz); break;
    case SET_MASTER_GAIN: snprintf(b, n, "%+d dB", g_set.headroom_db); break;
    case SET_KEYLOCK: snprintf(b, n, "%s", g_set.keylock_default ? "ON" : "OFF"); break;
    case SET_RANGE: if (g_set.range_pct >= 100) snprintf(b, n, "WIDE \xC2\xB1" "100 %%"); else snprintf(b, n, "\xC2\xB1%d %%", g_set.range_pct); break;
    case SET_QUANTIZE: snprintf(b, n, "%s", g_set.quantize ? "ON" : "OFF"); break;
    case SET_STATS: snprintf(b, n, "%s", g_set.show_stats ? "ON" : "OFF"); break;
    case SET_ZOOM: snprintf(b, n, "%d s", g_set.zoom_default); break;
    case SET_XCURVE: snprintf(b, n, "%s", XCURVE_NAMES[g_set.xcurve]); break;
    case SET_FX_AU: case SET_FX_AD: case SET_FX_BU: case SET_FX_BD: snprintf(b, n, "%s", FX_NAMES[g_set.fx[(i - SET_FX_AU) / 2][(i - SET_FX_AU) % 2]]); break;
    case SET_PLAY_QUANT: snprintf(b, n, "%s", g_set.play_quant ? "QUANTIZED (with SYNC)" : "NOT QUANTIZED"); break;
    case SET_PLAYED: {
        int c = library_played_count();
        if (c) snprintf(b, n, "%d track%s  \xC2\xB7  RIGHT clears", c, c == 1 ? "" : "s"); else snprintf(b, n, "none yet");
        break;
    }
    case SET_KEYSRC: snprintf(b, n, "%s", g_set.key_src ? "DETECTED (ignore tags)" : "FROM TAGS, ELSE DETECTED"); break;
    case SET_BPM_RANGE: {
        char from[256]; int k = folder_range(g_lib.root, from, sizeof from);
        char v[64];
        if (!k) snprintf(v, sizeof v, "AUTO"); else snprintf(v, sizeof v, "%d - %d BPM", 50 + 10 * k, 2 * (50 + 10 * k));
        if (from[0]) snprintf(b, n, "%s  (from %s)", v, from); else snprintf(b, n, "%s", v);
        break;
    }
    case SET_MAPPING: case SET_AUDIO: case SET_CREDITS: case SET_GAIN: case SET_STEMS: case SET_LAYOUT: case SET_CONTROLS: snprintf(b, n, "OPEN"); break;
    case SET_TEXT: snprintf(b, n, "%s", TEXT_SIZE_NAMES[g_set.text_size]); break;
    default: b[0] = 0;
    }
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static int step(const int *v, int nv, int cur, int dir) {
    int k = 0;                                   /* nearest allowed value */
    for (int i = 0; i < nv; i++) if (abs(v[i] - cur) < abs(v[k] - cur)) k = i;
    k += dir; if (k < 0) k = 0; if (k >= nv) k = nv - 1;
    return v[k];
}

/* push settings into the engine and UI */
static void apply(int which) {
    ui_apply_look();
    g_eng.hpf_hz = (float)g_set.hpf_hz;
    master_manual((float)g_set.headroom_db);
    g_eng.quantize = g_set.quantize;
    g_eng.xcurve = g_set.xcurve;
    for (int k = 0; k < 2; k++) for (int s = 0; s < 2; s++) g_eng.fx_type[k][s] = g_set.fx[k][s];
    g_eng.play_quant = g_set.play_quant;
    g_eng.stem_fade = g_set.stem_fade;
    gain_apply();
    atomic_store(&g_bpm_lo, g_set.bpm_range ? 50 + 10 * g_set.bpm_range : 0);
    g_eng.out_mode = g_set.out_mode; g_eng.master_mono = g_set.master_mono;
    g_eng.cue_mix = g_set.cue_mix / 100.f; g_eng.cue_level = g_set.cue_level / 100.f; g_eng.hp_auto = g_set.hp_auto;
    for (int k = 0; k < 2; k++) {
        Deck *d = &g_eng.deck[k];
        d->range = g_set.range_pct / 100.0;
        if (d->tempo > d->range) d->tempo = d->range;
        if (d->tempo < -d->range) d->tempo = -d->range;
        if (which == SET_KEYLOCK || which < 0) { engine_lock(); d->keylock = g_set.keylock_default; d->ws_active = 0; engine_unlock(); }
    }
    if (which == SET_ZOOM || which < 0) g_ui.zoom = (float)g_set.zoom_default;
}

void settings_change(int i, int dir) {
    switch (i) {
    case SET_SKIN: { int to = (g_set.skin + dir + NSKINS) % NSKINS;
              g_set.palette = ui_palette_follow(g_set.skin, g_set.palette, to); g_set.skin = to; break; }
    case SET_PALETTE: { int np = ui_palette_count(g_set.skin); g_set.palette = (g_set.palette + dir + np) % np; break; }
    case SET_WAVE: g_set.wave = (g_set.wave + dir + NWAVESETS) % NWAVESETS; break;
    case SET_BACKDROP: g_set.backdrop = (g_set.backdrop + dir + NBACKDROPS) % NBACKDROPS; break;
    case SET_FPS: g_set.fps = step(FPS_V, N(FPS_V), g_set.fps, dir); break;
    case SET_HPF: g_set.hpf_hz = step(HPF_V, N(HPF_V), g_set.hpf_hz, dir); break;
    case SET_MASTER_GAIN: g_set.headroom_db = clampi(g_set.headroom_db + dir, -12, 6); break;
    case SET_KEYLOCK: g_set.keylock_default = !g_set.keylock_default; break;
    case SET_RANGE: g_set.range_pct = step(RANGE_V, N(RANGE_V), g_set.range_pct, dir); break;
    case SET_QUANTIZE: g_set.quantize = !g_set.quantize; break;
    case SET_STATS: g_set.show_stats = !g_set.show_stats; break;
    case SET_ZOOM: g_set.zoom_default = step(ZOOM_V, N(ZOOM_V), g_set.zoom_default, dir); break;
    case SET_XCURVE: g_set.xcurve = (g_set.xcurve + dir + NXCURVES) % NXCURVES; break;
    case SET_FX_AU: case SET_FX_AD: case SET_FX_BU: case SET_FX_BD: { int *v = &g_set.fx[(i - SET_FX_AU) / 2][(i - SET_FX_AU) % 2]; *v = (*v + dir + NFX) % NFX; break; }
    case SET_PLAY_QUANT: g_set.play_quant = !g_set.play_quant; break;
    case SET_PLAYED: if (dir > 0 && library_played_count()) { library_clear_played(); ui_toast("Played marks cleared -- a new set"); } return;
    case SET_KEYSRC: g_set.key_src = !g_set.key_src; break;
    case SET_BPM_RANGE: {                  /* for the folder on screen (and its sub-folders) */
        int k = (folder_range(g_lib.root, NULL, 0) + dir + NBPMRANGES) % NBPMRANGES;
        folder_range_set(g_lib.root, k);
        g_set.bpm_range = k; g_ui.reanalyse = 1; break;
    }
    case SET_TEXT: g_set.text_size = clampi(g_set.text_size + dir, 0, NTEXTSIZES - 1); break;
    case SET_CONTROLS: g_ui.controls = 1; g_ui.ctl_scroll = 0; return;
    case SET_MAPPING: case SET_AUDIO: case SET_CREDITS: case SET_GAIN: case SET_STEMS: case SET_LAYOUT:
        g_ui.sub = i == SET_MAPPING ? 1 : i == SET_AUDIO ? 2 : i == SET_GAIN ? 4 : i == SET_STEMS ? 5 : i == SET_LAYOUT ? 6 : 3;
        g_ui.sub_sel = 0; g_ui.sub_scroll = 0; g_ui.map_confirm = 0; return;
    }
    apply(i);
}

void settings_load(const char *data_dir) {
    snprintf(g_path, sizeof g_path, "%s/settings.conf", data_dir);
    const char *e = getenv("OD2_FPS");
    if (e && *e) g_set.fps = atoi(e) >= 45 ? 60 : 30;
    FILE *f = fopen(g_path, "r");
    if (f) {
        char line[400];
        while (fgets(line, sizeof line, f)) {
            char k[64]; int v;
            line[strcspn(line, "\r\n")] = 0;
            if (!strncmp(line, "out_dev = ", 10)) { snprintf(g_set.out_dev, sizeof g_set.out_dev, "%s", line + 10); continue; }
            if (!strncmp(line, "cue_dev = ", 10)) { snprintf(g_set.cue_dev, sizeof g_set.cue_dev, "%s", line + 10); continue; }
            if (sscanf(line, " %63[a-z_] = %d", k, &v) != 2) continue;
            if (!strcmp(k, "skin")) ui_legacy_skin(v, &g_set.skin, &g_set.palette);       /* 1.1: one list of 9 */
            else if (!strcmp(k, "look_skin")) g_set.skin = v;
            else if (!strcmp(k, "look_palette")) g_set.palette = v;
            else if (!strcmp(k, "wave_colors")) g_set.wave = v;
            else if (!strcmp(k, "aero_background")) g_set.backdrop = v < 0 || v >= NBACKDROPS ? BACKDROP_PILLS : v;
            else if (!strcmp(k, "fps")) g_set.fps = v >= 45 ? 60 : 30;
            else if (!strcmp(k, "hpf_hz")) g_set.hpf_hz = step(HPF_V, N(HPF_V), v, 0);
            else if (!strcmp(k, "headroom_db") || !strcmp(k, "master_gain_db")) g_set.headroom_db = clampi(v, -12, 6);
            else if (!strcmp(k, "keylock_default")) g_set.keylock_default = !!v;
            else if (!strcmp(k, "range_pct")) g_set.range_pct = step(RANGE_V, N(RANGE_V), v, 0);
            else if (!strcmp(k, "quantize")) g_set.quantize = !!v;
            else if (!strcmp(k, "show_stats")) g_set.show_stats = !!v;
            else if (!strcmp(k, "zoom_default")) g_set.zoom_default = step(ZOOM_V, N(ZOOM_V), v, 0);
            else if (!strcmp(k, "xcurve")) g_set.xcurve = v < 0 || v >= NXCURVES ? 0 : v;
            else if (!strncmp(k, "fx_", 3) && strlen(k) == 5 && (k[3] == 'a' || k[3] == 'b') && (k[4] == 'u' || k[4] == 'd'))
                g_set.fx[k[3] == 'b'][k[4] == 'd'] = v < 0 || v >= NFX ? 0 : v;
            else if (!strcmp(k, "play_quant")) g_set.play_quant = !!v;
            else if (!strcmp(k, "text_size")) g_set.text_size = clampi(v, 0, NTEXTSIZES - 1);
            else if (!strcmp(k, "bpm_range")) g_set.bpm_range = v >= 0 && v < NBPMRANGES ? v : 0;   /* 1.0: migrated */
            else if (!strcmp(k, "key_shown_detected")) g_set.key_src = v != 0;
            else if (!strcmp(k, "browser_sort")) g_set.sort = v >= 0 && v < NSORT ? v : 0;
            else if (!strcmp(k, "out_mode")) g_set.out_mode = v < 0 || v >= NOUTMODES ? 0 : v;
            else if (!strcmp(k, "master_mono")) g_set.master_mono = !!v;
            else if (!strcmp(k, "cue_mix")) g_set.cue_mix = v < 0 ? 0 : v > 100 ? 100 : v;
            else if (!strcmp(k, "cue_level")) g_set.cue_level = v < 0 ? 0 : v > 100 ? 100 : v;
            else if (!strcmp(k, "hp_auto_master")) g_set.hp_auto = v != 0;
            else if (!strcmp(k, "autogain")) g_set.ag_on = v != 0;
            else if (!strcmp(k, "autogain_target")) g_set.ag_target = clampi(v, -23, -8);
            else if (!strcmp(k, "autogain_measure")) g_set.ag_mode = clampi(v, 0, NAGM - 1);
            else if (!strcmp(k, "autogain_max_boost")) g_set.ag_boost = clampi(v, 0, 6);
            else if (!strcmp(k, "autogain_max_cut")) g_set.ag_cut = clampi(v, 3, 24);
            else if (!strcmp(k, "autogain_wait_for_stop")) g_set.ag_live = v != 0;
            else if (!strcmp(k, "manual_gain_mode")) g_set.ag_trim_mode = clampi(v, 0, NTRIM - 1);
            else if (!strcmp(k, "master_autogain")) g_set.mg_on = v != 0;
            else if (!strcmp(k, "master_target")) g_set.mg_target = clampi(v, -23, -6);
            else if (!strcmp(k, "master_max_boost")) g_set.mg_boost = clampi(v, 0, 6);
            else if (!strcmp(k, "master_max_cut")) g_set.mg_cut = clampi(v, 1, 12);
            else if (!strcmp(k, "master_speed")) g_set.mg_speed = clampi(v, 0, 2);
            else if (!strcmp(k, "limiter_knee_db")) g_set.lim_knee_db = clampi(v, -6, -1);
            else if (!strcmp(k, "stems")) g_set.stems_on = v != 0;
            else if (!strcmp(k, "stem_mute_fade")) g_set.stem_fade = clampi(v, 0, NSTEMFADE - 1);
            else if (!strcmp(k, "stem_mutes_stay")) g_set.stem_keep = v != 0;
            else if (!strcmp(k, "layout_stem_faders")) g_set.lay_stem_faders = v != 0;
            else if (!strcmp(k, "layout_eq")) g_set.lay_eq = v != 0;
            else if (!strcmp(k, "layout_hint_lines")) g_set.lay_hints = v != 0;
            else if (!strcmp(k, "layout_stem_lanes")) g_set.lay_lanes = v != 0;
        }
        fclose(f);
        od2_log("settings: loaded %s", g_path);
    }
    apply(-1);
}

void settings_save(void) {
    if (!g_path[0]) return;
    FILE *f = fopen(g_path, "w");
    if (!f) { od2_log("settings: cannot write %s", g_path); return; }
    fprintf(f, "# decks4all settings (edit in the app: BROWSE, then R2)\n");
    { int old = ui_legacy_index(g_set.skin, g_set.palette);
      fprintf(f, "skin = %d\nlook_skin = %d\nlook_palette = %d\nwave_colors = %d\naero_background = %d\n", old < 0 ? 0 : old, g_set.skin, g_set.palette, g_set.wave, g_set.backdrop); }
    fprintf(f, "fps = %d\nhpf_hz = %d\nmaster_gain_db = %d\nkeylock_default = %d\n"
               "range_pct = %d\nquantize = %d\nshow_stats = %d\nzoom_default = %d\nxcurve = %d\n",
            g_set.fps, g_set.hpf_hz, g_set.headroom_db, g_set.keylock_default,
            g_set.range_pct, g_set.quantize, g_set.show_stats, g_set.zoom_default, g_set.xcurve);
    fprintf(f, "fx_au = %d\nfx_ad = %d\nfx_bu = %d\nfx_bd = %d\n", g_set.fx[0][0], g_set.fx[0][1], g_set.fx[1][0], g_set.fx[1][1]);
    fprintf(f, "# fx: 0 off 1 low-pass 2 high-pass 3 echo 4 reverb 5 roll 6 gate 7 crush 8 flanger 9 noise\n");
    fprintf(f, "play_quant = %d\n", g_set.play_quant);
    fprintf(f, "text_size = %d\n# text_size: browser, toasts & CONTROLS page 0 normal 1 large 2 huge\n", g_set.text_size);
    fprintf(f, "browser_sort = %d\nkey_shown_detected = %d\n", g_set.sort, g_set.key_src);
    fprintf(f, "out_mode = %d\nmaster_mono = %d\ncue_mix = %d\ncue_level = %d\nhp_auto_master = %d\n", g_set.out_mode, g_set.master_mono, g_set.cue_mix, g_set.cue_level, g_set.hp_auto);
    fprintf(f, "autogain = %d\nautogain_target = %d\nautogain_measure = %d\nautogain_max_boost = %d\n"
               "autogain_max_cut = %d\nautogain_wait_for_stop = %d\nmanual_gain_mode = %d\n",
            g_set.ag_on, g_set.ag_target, g_set.ag_mode, g_set.ag_boost, g_set.ag_cut, g_set.ag_live, g_set.ag_trim_mode);
    fprintf(f, "master_autogain = %d\nmaster_target = %d\nmaster_max_boost = %d\nmaster_max_cut = %d\nmaster_speed = %d\nlimiter_knee_db = %d\n",
            g_set.mg_on, g_set.mg_target, g_set.mg_boost, g_set.mg_cut, g_set.mg_speed, g_set.lim_knee_db);
    fprintf(f, "stems = %d\nstem_mute_fade = %d\nstem_mutes_stay = %d\n", g_set.stems_on, g_set.stem_fade, g_set.stem_keep);
    fprintf(f, "layout_stem_faders = %d\nlayout_eq = %d\nlayout_hint_lines = %d\nlayout_stem_lanes = %d\n",
            g_set.lay_stem_faders, g_set.lay_eq, g_set.lay_hints, g_set.lay_lanes);
    fprintf(f, "out_dev = %s\ncue_dev = %s\n", g_set.out_dev, g_set.cue_dev);
    fclose(f);
    od2_log("settings: saved");
}

/* ---- gain & loudness submenu ------------------------------------------------------ */
void gain_apply(void) {
    g_eng.ag_on = g_set.ag_on; g_eng.ag_target = (float)g_set.ag_target; g_eng.ag_mode = g_set.ag_mode;
    g_eng.ag_boost = (float)g_set.ag_boost; g_eng.ag_cut = (float)g_set.ag_cut;
    g_eng.ag_live = g_set.ag_live; g_eng.ag_trim_mode = g_set.ag_trim_mode;
    g_eng.mg_on = g_set.mg_on; g_eng.mg_target = (float)g_set.mg_target;
    g_eng.mg_boost = (float)g_set.mg_boost; g_eng.mg_cut = (float)g_set.mg_cut; g_eng.mg_speed = g_set.mg_speed;
    g_eng.lim_knee = powf(10.f, g_set.lim_knee_db / 20.f);
    master_manual((float)g_set.headroom_db);
}

static const char *GAIN_NAMES[NGAINROWS] = {
    "Deck auto-gain", "Deck target loudness", "Deck loudness measured on", "Deck max boost", "Deck max cut",
    "Deck auto change while playing", "Manual deck GAIN",
    "Master auto-gain", "Master target loudness", "Master max boost", "Master max cut", "Master auto speed",
    "Master gain (manual)", "Limiter starts at",
};
const char *gain_row_name(int i) { return i >= 0 && i < NGAINROWS ? GAIN_NAMES[i] : ""; }

void gain_row_value(int i, char *b, size_t n) {
    static const char *MEAS[NAGM] = { "WHOLE TRACK", "LOUDEST 50 %", "LOUDEST 30 %", "LOUDEST 20 %", "LOUDEST 10 %" };
    static const char *TRIM[NTRIM] = { "REMEMBERED PER TRACK", "BACK TO 0 dB ON LOAD", "STAYS ON THE DECK" };
    static const char *SPD[3] = { "SLOW  0.15 dB/s", "MEDIUM  0.4 dB/s", "FAST  1 dB/s" };
    switch (i) {
    case 0: snprintf(b, n, "%s", g_set.ag_on ? "ON" : "OFF"); break;
    case 1: snprintf(b, n, "%d LUFS", g_set.ag_target); break;
    case 2: snprintf(b, n, "%s", MEAS[g_set.ag_mode]); break;
    case 3: snprintf(b, n, g_set.ag_boost ? "+%d dB (never past the peak)" : "NEVER BOOST", g_set.ag_boost); break;
    case 4: snprintf(b, n, "-%d dB", g_set.ag_cut); break;
    case 5: snprintf(b, n, "%s", g_set.ag_live ? "WAIT UNTIL STOPPED" : "GLIDE 3 dB/s"); break;
    case 6: snprintf(b, n, "%s", TRIM[g_set.ag_trim_mode]); break;
    case 7: snprintf(b, n, "%s", g_set.mg_on ? "ON (slow leveler)" : "OFF"); break;
    case 8: snprintf(b, n, "%d LUFS", g_set.mg_target); break;
    case 9: snprintf(b, n, g_set.mg_boost ? "+%d dB" : "NEVER BOOST", g_set.mg_boost); break;
    case 10: snprintf(b, n, "-%d dB", g_set.mg_cut); break;
    case 11: snprintf(b, n, "%s", SPD[g_set.mg_speed]); break;
    case 12: snprintf(b, n, "%+d dB", g_set.headroom_db); break;
    case 13: snprintf(b, n, "%d dBFS (soft, never clips)", g_set.lim_knee_db); break;
    default: b[0] = 0;
    }
}

void gain_row_change(int i, int dir) {
    static const int KNEE[4] = { -6, -3, -2, -1 };
    switch (i) {
    case 0: g_set.ag_on = !g_set.ag_on; break;
    case 1: g_set.ag_target = clampi(g_set.ag_target + dir, -23, -8); break;
    case 2: g_set.ag_mode = clampi(g_set.ag_mode + dir, 0, NAGM - 1); break;
    case 3: g_set.ag_boost = clampi(g_set.ag_boost + dir, 0, 6); break;
    case 4: g_set.ag_cut = clampi(g_set.ag_cut + 3 * dir, 3, 24); break;
    case 5: g_set.ag_live = !g_set.ag_live; break;
    case 6: g_set.ag_trim_mode = (g_set.ag_trim_mode + dir + NTRIM) % NTRIM; break;
    case 7: g_set.mg_on = !g_set.mg_on; break;
    case 8: g_set.mg_target = clampi(g_set.mg_target + dir, -23, -6); break;
    case 9: g_set.mg_boost = clampi(g_set.mg_boost + dir, 0, 6); break;
    case 10: g_set.mg_cut = clampi(g_set.mg_cut + dir, 1, 12); break;
    case 11: g_set.mg_speed = clampi(g_set.mg_speed + dir, 0, 2); break;
    case 12: g_set.headroom_db = clampi(g_set.headroom_db + dir, -12, 6); break;
    case 13: g_set.lim_knee_db = step(KNEE, 4, g_set.lim_knee_db, dir); break;
    }
    gain_apply();
}

/* ---- audio routing submenu ------------------------------------------------------
 * Devices come from SDL (PulseAudio / PipeWire sinks on ROCKNIX): the built-in
 * output, a USB DAC or DJ interface on the OTG port, Bluetooth, ... */
static const char *AUD_NAMES[NAUDIO] = {
    "Output mode", "Master output", "Headphone cue output", "Deck A headphone cue",
    "Deck B headphone cue", "Headphone cue / master mix", "Headphone level", "Master channel",
    "Master in headphones when no cue",
};
const char *audio_row_name(int i) { return i >= 0 && i < NAUDIO ? AUD_NAMES[i] : ""; }

static void dev_label(const char *name, char *b, size_t n) {
    if (!name[0]) { snprintf(b, n, "SYSTEM DEFAULT"); return; }
    snprintf(b, n, "%s", name);
}

void audio_row_value(int i, char *b, size_t n) {
    switch (i) {
    case 0: snprintf(b, n, "%s", OUT_MODE_NAMES[g_set.out_mode]); break;
    case 1: dev_label(g_set.out_dev, b, n); break;
    case 2: if (g_set.out_mode != OUT_TWO) snprintf(b, n, "(used in TWO DEVICES mode)"); else dev_label(g_set.cue_dev, b, n); break;
    case 3: case 4: snprintf(b, n, "%s", g_eng.pfl[i - 3] ? "ON" : "OFF"); break;
    case 5: snprintf(b, n, g_set.cue_mix == 0 ? "CUE ONLY" : g_set.cue_mix == 100 ? "MASTER ONLY" : "%d %% master", g_set.cue_mix); break;
    case 6: snprintf(b, n, "%d %%", g_set.cue_level); break;
    case 7: snprintf(b, n, "%s", g_set.master_mono ? "MONO" : "STEREO"); break;
    case 8: snprintf(b, n, "%s", g_set.hp_auto ? "ON" : "OFF"); break;
    default: b[0] = 0;
    }
}

/* step through "system default" and every output SDL can see */
static void cycle_device(char *cur, size_t sz, int dir) {
    int n = SDL_GetNumAudioDevices(0), at = -1;
    for (int k = 0; k < n; k++) { const char *nm = SDL_GetAudioDeviceName(k, 0); if (nm && !strcmp(nm, cur)) at = k; }
    at += dir;
    if (at < -1) at = n - 1;
    if (at >= n) at = -1;
    const char *nm = at >= 0 ? SDL_GetAudioDeviceName(at, 0) : NULL;
    snprintf(cur, sz, "%s", nm ? nm : "");
}

void audio_apply_routing(void) {
    g_eng.out_mode = g_set.out_mode;
    engine_routing_apply(g_set.out_dev, g_set.cue_dev);
}

void audio_row_change(int i, int dir) {
    switch (i) {
    case 0: g_set.out_mode = (g_set.out_mode + dir + NOUTMODES) % NOUTMODES; audio_apply_routing(); break;
    case 1: cycle_device(g_set.out_dev, sizeof g_set.out_dev, dir); audio_apply_routing(); break;
    case 2: if (g_set.out_mode == OUT_TWO) { cycle_device(g_set.cue_dev, sizeof g_set.cue_dev, dir); audio_apply_routing(); } break;
    case 3: case 4: g_eng.pfl[i - 3] = !g_eng.pfl[i - 3]; break;
    case 5: g_set.cue_mix += dir * 10; if (g_set.cue_mix < 0) g_set.cue_mix = 0; if (g_set.cue_mix > 100) g_set.cue_mix = 100; g_eng.cue_mix = g_set.cue_mix / 100.f; break;
    case 6: g_set.cue_level += dir * 5; if (g_set.cue_level < 0) g_set.cue_level = 0; if (g_set.cue_level > 100) g_set.cue_level = 100; g_eng.cue_level = g_set.cue_level / 100.f; break;
    case 7: g_set.master_mono = !g_set.master_mono; g_eng.master_mono = g_set.master_mono; break;
    case 8: g_set.hp_auto = !g_set.hp_auto; g_eng.hp_auto = g_set.hp_auto; break;
    }
}

/* ---- stems submenu ----------------------------------------------------------------- */
static const char *STEM_NAMES[NSTEMROWS] = { "Load stems when a track has them", "Stem mute fade", "Stem mutes on a new track" };
const char *stem_row_name(int i) { return i >= 0 && i < NSTEMROWS ? STEM_NAMES[i] : ""; }
void stem_row_value(int i, char *b, size_t n) {
    switch (i) {
    case 0: snprintf(b, n, "%s", g_set.stems_on ? "ON" : "OFF (play the track file)"); break;
    case 1: snprintf(b, n, "%s", STEM_FADE_NAMES[g_set.stem_fade]); break;
    case 2: snprintf(b, n, "%s", g_set.stem_keep ? "STAY AS THEY WERE" : "ALL STEMS BACK ON"); break;
    default: b[0] = 0;
    }
}
void stem_row_change(int i, int dir) {
    switch (i) {
    case 0: g_set.stems_on = !g_set.stems_on; break;
    case 1: g_set.stem_fade = (g_set.stem_fade + dir + NSTEMFADE) % NSTEMFADE; break;
    case 2: g_set.stem_keep = !g_set.stem_keep; break;
    }
    g_eng.stem_fade = g_set.stem_fade;
}

/* ---- layout submenu: only what is drawn ------------------------------------------- */
static const char *LAYOUT_NAMES[NLAYOUTROWS] = {
    "Stem faders (in place of the EQ on a stem deck)", "EQ bars (HI / MID / LOW)",
    "Hint lines at the bottom (cheat sheet)", "Stem lanes in the waveform",
};
const char *layout_row_name(int i) { return i >= 0 && i < NLAYOUTROWS ? LAYOUT_NAMES[i] : ""; }
void layout_row_value(int i, char *b, size_t n) {
    int v = i == 0 ? g_set.lay_stem_faders : i == 1 ? g_set.lay_eq : i == 2 ? g_set.lay_hints : g_set.lay_lanes;
    snprintf(b, n, "%s", v ? "SHOWN" : "HIDDEN");
}
void layout_row_change(int i, int dir) {
    (void)dir;
    int *v = i == 0 ? &g_set.lay_stem_faders : i == 1 ? &g_set.lay_eq : i == 2 ? &g_set.lay_hints : &g_set.lay_lanes;
    *v = !*v;
}
