/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Settings: opened from the browser with R2, saved to $OD2_DATA/settings.conf. */
#include "od2.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Settings g_set = { 0, 60, 600, 0, 1, 16, 1, 0, 6, 0, { { FX_HPF, FX_LPF }, { FX_HPF, FX_LPF } }, 0,
                   OUT_STEREO, 0, 0, 80, 1, 0, "", "" };
static char g_path[1100];

static const int FPS_V[]   = { 30, 60 };
static const int HPF_V[]   = { 300, 400, 600, 800, 1000, 1500 };
static const int HEAD_V[]  = { 0, -3, -6, -9 };
static const int RANGE_V[] = { 6, 10, 16, 100 };
static const int ZOOM_V[]  = { 2, 3, 4, 6, 8, 12, 16 };
#define N(a) ((int)(sizeof a / sizeof a[0]))

static const char *NAMES[NSETTINGS] = {
    "Skin", "Frame rate", "HPF lock frequency", "Master headroom", "Key lock on new decks",
    "Pitch range", "Quantize", "Show DSP / FPS", "Default waveform zoom", "Crossfader curve",
    "Deck A stick UP", "Deck A stick DOWN", "Deck B stick UP", "Deck B stick DOWN",
    "Play button quantization", "BPM range (track analysis)", "Button & MIDI mapping",
    "Audio routing & headphone cue", "Credits",
};
const char *settings_name(int i) { return i >= 0 && i < NSETTINGS ? NAMES[i] : ""; }

void settings_value(int i, char *b, size_t n) {
    switch (i) {
    case 0: snprintf(b, n, "%s", SKIN_NAMES[g_set.skin]); break;
    case 1: snprintf(b, n, "%d fps", g_set.fps); break;
    case 2: snprintf(b, n, "%d Hz", g_set.hpf_hz); break;
    case 3: snprintf(b, n, g_set.headroom_db ? "%d dB" : "0 dB (full)", g_set.headroom_db); break;
    case 4: snprintf(b, n, "%s", g_set.keylock_default ? "ON" : "OFF"); break;
    case 5: if (g_set.range_pct >= 100) snprintf(b, n, "WIDE \xC2\xB1" "100 %%"); else snprintf(b, n, "\xC2\xB1%d %%", g_set.range_pct); break;
    case 6: snprintf(b, n, "%s", g_set.quantize ? "ON" : "OFF"); break;
    case 7: snprintf(b, n, "%s", g_set.show_stats ? "ON" : "OFF"); break;
    case 8: snprintf(b, n, "%d s", g_set.zoom_default); break;
    case 9: snprintf(b, n, "%s", XCURVE_NAMES[g_set.xcurve]); break;
    case 10: case 11: case 12: case 13: snprintf(b, n, "%s", FX_NAMES[g_set.fx[(i - 10) / 2][(i - 10) % 2]]); break;
    case 14: snprintf(b, n, "%s", g_set.play_quant ? "QUANTIZED (with SYNC)" : "NOT QUANTIZED"); break;
    case SET_BPM_RANGE:
        if (!g_set.bpm_range) snprintf(b, n, "AUTO");
        else snprintf(b, n, "%d - %d BPM", 50 + 10 * g_set.bpm_range, 2 * (50 + 10 * g_set.bpm_range));
        break;
    case SET_MAPPING: case SET_AUDIO: case SET_CREDITS: snprintf(b, n, "OPEN"); break;
    default: b[0] = 0;
    }
}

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
    g_eng.master_gain = powf(10.f, g_set.headroom_db / 20.f);
    g_eng.quantize = g_set.quantize;
    g_eng.xcurve = g_set.xcurve;
    for (int k = 0; k < 2; k++) for (int s = 0; s < 2; s++) g_eng.fx_type[k][s] = g_set.fx[k][s];
    g_eng.play_quant = g_set.play_quant;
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
    case 3: g_set.headroom_db = step(HEAD_V, N(HEAD_V), g_set.headroom_db, -dir); break;
    case 4: g_set.keylock_default = !g_set.keylock_default; break;
    case 5: g_set.range_pct = step(RANGE_V, N(RANGE_V), g_set.range_pct, dir); break;
    case 6: g_set.quantize = !g_set.quantize; break;
    case 7: g_set.show_stats = !g_set.show_stats; break;
    case 8: g_set.zoom_default = step(ZOOM_V, N(ZOOM_V), g_set.zoom_default, dir); break;
    case 9: g_set.xcurve = (g_set.xcurve + dir + NXCURVES) % NXCURVES; break;
    case 10: case 11: case 12: case 13: { int *v = &g_set.fx[(i - 10) / 2][(i - 10) % 2]; *v = (*v + dir + NFX) % NFX; break; }
    case 14: g_set.play_quant = !g_set.play_quant; break;
    case SET_BPM_RANGE: g_set.bpm_range = (g_set.bpm_range + dir + NBPMRANGES) % NBPMRANGES; g_ui.reanalyse = 1; break;
    case SET_MAPPING: case SET_AUDIO: case SET_CREDITS:
        g_ui.sub = i == SET_MAPPING ? 1 : i == SET_AUDIO ? 2 : 3;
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
            else if (!strcmp(k, "headroom_db")) g_set.headroom_db = step(HEAD_V, N(HEAD_V), v, 0);
            else if (!strcmp(k, "keylock_default")) g_set.keylock_default = !!v;
            else if (!strcmp(k, "range_pct")) g_set.range_pct = step(RANGE_V, N(RANGE_V), v, 0);
            else if (!strcmp(k, "quantize")) g_set.quantize = !!v;
            else if (!strcmp(k, "show_stats")) g_set.show_stats = !!v;
            else if (!strcmp(k, "zoom_default")) g_set.zoom_default = step(ZOOM_V, N(ZOOM_V), v, 0);
            else if (!strcmp(k, "xcurve")) g_set.xcurve = v < 0 || v >= NXCURVES ? 0 : v;
            else if (!strncmp(k, "fx_", 3) && strlen(k) == 5 && (k[3] == 'a' || k[3] == 'b') && (k[4] == 'u' || k[4] == 'd'))
                g_set.fx[k[3] == 'b'][k[4] == 'd'] = v < 0 || v >= NFX ? 0 : v;
            else if (!strcmp(k, "play_quant")) g_set.play_quant = !!v;
            else if (!strcmp(k, "bpm_range")) g_set.bpm_range = v >= 0 && v < NBPMRANGES ? v : 0;
            else if (!strcmp(k, "out_mode")) g_set.out_mode = v < 0 || v >= NOUTMODES ? 0 : v;
            else if (!strcmp(k, "master_mono")) g_set.master_mono = !!v;
            else if (!strcmp(k, "cue_mix")) g_set.cue_mix = v < 0 ? 0 : v > 100 ? 100 : v;
            else if (!strcmp(k, "cue_level")) g_set.cue_level = v < 0 ? 0 : v > 100 ? 100 : v;
            else if (!strcmp(k, "hp_auto_master")) g_set.hp_auto = v != 0;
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
    fprintf(f, "skin = %d\nfps = %d\nhpf_hz = %d\nheadroom_db = %d\nkeylock_default = %d\n"
               "range_pct = %d\nquantize = %d\nshow_stats = %d\nzoom_default = %d\nxcurve = %d\n",
            g_set.skin, g_set.fps, g_set.hpf_hz, g_set.headroom_db, g_set.keylock_default,
            g_set.range_pct, g_set.quantize, g_set.show_stats, g_set.zoom_default, g_set.xcurve);
    fprintf(f, "fx_au = %d\nfx_ad = %d\nfx_bu = %d\nfx_bd = %d\n", g_set.fx[0][0], g_set.fx[0][1], g_set.fx[1][0], g_set.fx[1][1]);
    fprintf(f, "# fx: 0 off 1 low-pass 2 high-pass 3 echo 4 reverb 5 roll 6 gate 7 crush 8 flanger 9 noise\n");
    fprintf(f, "play_quant = %d\n", g_set.play_quant);
    fprintf(f, "bpm_range = %d\n", g_set.bpm_range);
    fprintf(f, "out_mode = %d\nmaster_mono = %d\ncue_mix = %d\ncue_level = %d\nhp_auto_master = %d\n", g_set.out_mode, g_set.master_mono, g_set.cue_mix, g_set.cue_level, g_set.hp_auto);
    fprintf(f, "out_dev = %s\ncue_dev = %s\n", g_set.out_dev, g_set.cue_dev);
    fclose(f);
    od2_log("settings: saved");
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
