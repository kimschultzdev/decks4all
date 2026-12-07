/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Settings: opened from the browser with R2, saved to $OD2_DATA/settings.conf. */
#include "od2.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Settings g_set = { 0, 60, 600, 0, 1, 16, 1, 0, 6, 0, { { FX_HPF, FX_LPF }, { FX_HPF, FX_LPF } }, 0,
                   OUT_STEREO, 0, 0, 80, 1, 0, "", "",
                   1, -14, AGM_TOP30, 3, 18, 0, TRIM_PER_TRACK, 1, -14, 2, 6, 0, -2, 0 };
static char g_path[1100];

static const int FPS_V[]   = { 30, 60 };
static const int HPF_V[]   = { 300, 400, 600, 800, 1000, 1500 };
static const int RANGE_V[] = { 6, 10, 16, 100 };
static const int ZOOM_V[]  = { 2, 3, 4, 6, 8, 12, 16 };
#define N(a) ((int)(sizeof a / sizeof a[0]))

static const char *NAMES[NSETTINGS] = {
    "Skin", "Frame rate", "HPF lock frequency", "Master gain (manual)", "Key lock on new decks",
    "Pitch range", "Quantize", "Show DSP / FPS", "Default waveform zoom", "Crossfader curve",
    "Deck A stick UP", "Deck A stick DOWN", "Deck B stick UP", "Deck B stick DOWN",
    "Play button quantization", "Gain & loudness (auto-gain, master, limiter)",
    "Played-track marks (this set)", "Key shown", "BPM range for this folder", "Button & MIDI mapping",
    "Audio routing & headphone cue", "Credits",
};
const char *settings_name(int i) { return i >= 0 && i < NSETTINGS ? NAMES[i] : ""; }

void settings_value(int i, char *b, size_t n) {
    switch (i) {
    case 0: snprintf(b, n, "%s", SKIN_NAMES[g_set.skin]); break;
    case 1: snprintf(b, n, "%d fps", g_set.fps); break;
    case 2: snprintf(b, n, "%d Hz", g_set.hpf_hz); break;
    case 3: snprintf(b, n, "%+d dB", g_set.headroom_db); break;
    case 4: snprintf(b, n, "%s", g_set.keylock_default ? "ON" : "OFF"); break;
    case 5: if (g_set.range_pct >= 100) snprintf(b, n, "WIDE \xC2\xB1" "100 %%"); else snprintf(b, n, "\xC2\xB1%d %%", g_set.range_pct); break;
    case 6: snprintf(b, n, "%s", g_set.quantize ? "ON" : "OFF"); break;
    case 7: snprintf(b, n, "%s", g_set.show_stats ? "ON" : "OFF"); break;
    case 8: snprintf(b, n, "%d s", g_set.zoom_default); break;
    case 9: snprintf(b, n, "%s", XCURVE_NAMES[g_set.xcurve]); break;
    case 10: case 11: case 12: case 13: snprintf(b, n, "%s", FX_NAMES[g_set.fx[(i - 10) / 2][(i - 10) % 2]]); break;
    case 14: snprintf(b, n, "%s", g_set.play_quant ? "QUANTIZED (with SYNC)" : "NOT QUANTIZED"); break;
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
    case SET_MAPPING: case SET_AUDIO: case SET_CREDITS: case SET_GAIN: snprintf(b, n, "OPEN"); break;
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
    ui_apply_skin(g_set.skin);
    g_eng.hpf_hz = (float)g_set.hpf_hz;
    master_manual((float)g_set.headroom_db);
    g_eng.quantize = g_set.quantize;
    g_eng.xcurve = g_set.xcurve;
    for (int k = 0; k < 2; k++) for (int s = 0; s < 2; s++) g_eng.fx_type[k][s] = g_set.fx[k][s];
    g_eng.play_quant = g_set.play_quant;
    gain_apply();
    atomic_store(&g_bpm_lo, g_set.bpm_range ? 50 + 10 * g_set.bpm_range : 0);
    g_eng.out_mode = g_set.out_mode; g_eng.master_mono = g_set.master_mono;
    g_eng.cue_mix = g_set.cue_mix / 100.f; g_eng.cue_level = g_set.cue_level / 100.f; g_eng.hp_auto = g_set.hp_auto;
    for (int k = 0; k < 2; k++) {
        Deck *d = &g_eng.deck[k];
        d->range = g_set.range_pct / 100.0;
        if (d->tempo > d->range) d->tempo = d->range;
        if (d->tempo < -d->range) d->tempo = -d->range;
        if (which == 4 || which < 0) { engine_lock(); d->keylock = g_set.keylock_default; d->ws_active = 0; engine_unlock(); }
    }
    if (which == 8 || which < 0) g_ui.zoom = (float)g_set.zoom_default;
}

void settings_change(int i, int dir) {
    switch (i) {
    case 0: g_set.skin = (g_set.skin + dir + NSKINS) % NSKINS; break;
    case 1: g_set.fps = step(FPS_V, N(FPS_V), g_set.fps, dir); break;
    case 2: g_set.hpf_hz = step(HPF_V, N(HPF_V), g_set.hpf_hz, dir); break;
    case 3: g_set.headroom_db = clampi(g_set.headroom_db + dir, -12, 6); break;
    case 4: g_set.keylock_default = !g_set.keylock_default; break;
    case 5: g_set.range_pct = step(RANGE_V, N(RANGE_V), g_set.range_pct, dir); break;
    case 6: g_set.quantize = !g_set.quantize; break;
    case 7: g_set.show_stats = !g_set.show_stats; break;
    case 8: g_set.zoom_default = step(ZOOM_V, N(ZOOM_V), g_set.zoom_default, dir); break;
    case 9: g_set.xcurve = (g_set.xcurve + dir + NXCURVES) % NXCURVES; break;
    case 10: case 11: case 12: case 13: { int *v = &g_set.fx[(i - 10) / 2][(i - 10) % 2]; *v = (*v + dir + NFX) % NFX; break; }
    case 14: g_set.play_quant = !g_set.play_quant; break;
    case SET_PLAYED: if (dir > 0 && library_played_count()) { library_clear_played(); ui_toast("Played marks cleared -- a new set"); } return;
    case SET_KEYSRC: g_set.key_src = !g_set.key_src; break;
    case SET_BPM_RANGE: {                  /* for the folder on screen (and its sub-folders) */
        int k = (folder_range(g_lib.root, NULL, 0) + dir + NBPMRANGES) % NBPMRANGES;
        folder_range_set(g_lib.root, k);
        g_set.bpm_range = k; g_ui.reanalyse = 1; break;
    }
    case SET_MAPPING: case SET_AUDIO: case SET_CREDITS: case SET_GAIN:
        g_ui.sub = i == SET_MAPPING ? 1 : i == SET_AUDIO ? 2 : i == SET_GAIN ? 4 : 3;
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
            if (!strcmp(k, "skin")) g_set.skin = v < 0 || v >= NSKINS ? 0 : v;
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
    fprintf(f, "skin = %d\nfps = %d\nhpf_hz = %d\nmaster_gain_db = %d\nkeylock_default = %d\n"
               "range_pct = %d\nquantize = %d\nshow_stats = %d\nzoom_default = %d\nxcurve = %d\n",
            g_set.skin, g_set.fps, g_set.hpf_hz, g_set.headroom_db, g_set.keylock_default,
            g_set.range_pct, g_set.quantize, g_set.show_stats, g_set.zoom_default, g_set.xcurve);
    fprintf(f, "fx_au = %d\nfx_ad = %d\nfx_bu = %d\nfx_bd = %d\n", g_set.fx[0][0], g_set.fx[0][1], g_set.fx[1][0], g_set.fx[1][1]);
    fprintf(f, "# fx: 0 off 1 low-pass 2 high-pass 3 echo 4 reverb 5 roll 6 gate 7 crush 8 flanger 9 noise\n");
    fprintf(f, "play_quant = %d\n", g_set.play_quant);
    fprintf(f, "browser_sort = %d\nkey_shown_detected = %d\n", g_set.sort, g_set.key_src);
    fprintf(f, "out_mode = %d\nmaster_mono = %d\ncue_mix = %d\ncue_level = %d\nhp_auto_master = %d\n", g_set.out_mode, g_set.master_mono, g_set.cue_mix, g_set.cue_level, g_set.hp_auto);
    fprintf(f, "autogain = %d\nautogain_target = %d\nautogain_measure = %d\nautogain_max_boost = %d\n"
               "autogain_max_cut = %d\nautogain_wait_for_stop = %d\nmanual_gain_mode = %d\n",
            g_set.ag_on, g_set.ag_target, g_set.ag_mode, g_set.ag_boost, g_set.ag_cut, g_set.ag_live, g_set.ag_trim_mode);
    fprintf(f, "master_autogain = %d\nmaster_target = %d\nmaster_max_boost = %d\nmaster_max_cut = %d\nmaster_speed = %d\nlimiter_knee_db = %d\n",
            g_set.mg_on, g_set.mg_target, g_set.mg_boost, g_set.mg_cut, g_set.mg_speed, g_set.lim_knee_db);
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
