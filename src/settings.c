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
#include "record.h"
#include "impbank.h"
#include "plat.h"
#include <dirent.h>
#include <sys/stat.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Settings g_set = { 0, 60, 600, 0, 1, 16, 1, 0, 6, 0, { { FX_HPF, FX_LPF }, { FX_HPF, FX_LPF } }, 0, 0,
                   OUT_STEREO, 0, 0, 80, 1, 0, 3, 0, "", "",   /* ..., hp_auto, sync ms, cue buffer ms, bpm_range */
                   1, -14, AGM_TOP30, 3, 18, 0, TRIM_PER_TRACK, 1, -14, 2, 6, 0, -2, 0, 0,
                   1, STEM_FADE_SHORT, 0,   /* stems: load, mute fade, keep mutes */
                   1, 1, 1, 1,              /* layout: stem faders, EQ, hint lines, stem lanes */
                   0, 0,                    /* look: palette, waveform colours (skin is the first field) */
                   BACKDROP_PILLS, 0, 0, 4, 0, 1,                     /* FRUTIGER AERO background, client cue output */
                   .rec_start = REC_START_BUTTON, .rec_rate = 44100, .rec_base = "REC-" };
const char *STEM_FADE_NAMES[NSTEMFADE] = { "QUICK (15 ms)", "1/4 BEAT", "1/2 BEAT", "1 BEAT", "2 BEATS" };
static char g_path[1100], g_impulses[1100];          /* the latter: the standard folder of RESPONSE's WAV files */
static int g_imp_there;                              /* the folder in use could be opened */

/* Every former submenu is represented by rows in one of these tabs.  The
 * synthetic IDs keep the old setting IDs and persistence keys untouched. */
enum { PAGE_GAIN = 1000, PAGE_AUDIO = 1100, PAGE_CUE = 1200, PAGE_LINK = 1300, PAGE_MAPPING = 1400,
       PAGE_STEMS = 1500, PAGE_DVS = 1600, PAGE_LAYOUT = 1700, PAGE_CREDITS = 1800, PAGE_REC = 1900,
       SET_FXPAGE = 2002, SET_DEADZONE = 2003 };
static const int SETTINGS_ORDER[] = {
    SET_SKIN, SET_PALETTE, SET_WAVE, SET_BACKDROP,
    PAGE_LAYOUT + 12,
    PAGE_LAYOUT + 0, PAGE_LAYOUT + 1, PAGE_LAYOUT + 2, PAGE_LAYOUT + 3, PAGE_LAYOUT + 4, PAGE_LAYOUT + 5, PAGE_LAYOUT + 6, PAGE_LAYOUT + 7, PAGE_LAYOUT + 13,
    SET_KEYLOCK, SET_RANGE, SET_QUANTIZE, SET_QUANT_DIV, SET_PLAY_QUANT, SET_SYNC_LOCK,
    PAGE_CUE + 3, PAGE_CUE + 4, PAGE_CUE + 5, PAGE_CUE + 6, PAGE_CUE + 7, PAGE_CUE + 8, PAGE_CUE + 9,
    PAGE_AUDIO + 0, PAGE_AUDIO + 1, PAGE_AUDIO + 2, PAGE_AUDIO + 10,
    PAGE_REC + 0, PAGE_REC + 1, PAGE_REC + 2, PAGE_REC + 3, PAGE_REC + 4, PAGE_REC + 5, PAGE_REC + 6, PAGE_REC + 7,
    PAGE_GAIN + 0, PAGE_GAIN + 1, PAGE_GAIN + 2, PAGE_GAIN + 3, PAGE_GAIN + 4, PAGE_GAIN + 5, PAGE_GAIN + 6, PAGE_GAIN + 7, PAGE_GAIN + 8, PAGE_GAIN + 9, PAGE_GAIN + 10, PAGE_GAIN + 11, PAGE_GAIN + 12, PAGE_GAIN + 13,
    PAGE_LINK + 0, PAGE_LINK + 1, PAGE_LINK + 2, PAGE_LINK + 3, PAGE_LINK + 4, PAGE_LINK + 5, PAGE_LINK + 6, PAGE_LINK + 7, PAGE_LINK + 8,
    PAGE_MAPPING, SET_FX_AU, SET_FX_AD, SET_FX_BU, SET_FX_BD, SET_FXPAGE, SET_DEADZONE,
    SET_PLAYED, SET_KEYSRC, SET_BPM_RANGE,
    PAGE_STEMS + 0, PAGE_STEMS + 1, PAGE_STEMS + 2,
    PAGE_DVS + 0, PAGE_DVS + 1, PAGE_DVS + 2, PAGE_DVS + 3, PAGE_DVS + 4, PAGE_DVS + 5,
    SET_HPF, SET_MASTER_GAIN, SET_XCURVE, SET_FPS, SET_STATS, SET_ZOOM,
    PAGE_CREDITS
};
#define NSETTABS 13
static const char *const SETTINGS_TABS[NSETTABS] = {
    "MULTIPLAYER", "AUDIO OUTPUTS", "CUE & HEADPHONES", "GAIN & SAFETY", "DECKS", "PLAYBACK",
    "CONTROLS", "LIBRARY", "STEMS", "DVS", "ADVANCED", "APPEARANCE", "ABOUT"
};
const char *settings_tab_name(int tab) { return tab >= 0 && tab < NSETTABS ? SETTINGS_TABS[tab] : SETTINGS_TABS[0]; }
int settings_tab_count(void) { return NSETTABS; }
int settings_rec_row(int s) { return s >= PAGE_REC && s < PAGE_REC + NRECROWS ? s - PAGE_REC : -1; }
int settings_tab_of(int s) {
    if (s >= PAGE_LAYOUT && s < PAGE_LAYOUT + NLAYOUTROWS) return (s - PAGE_LAYOUT) < 8 ? 4 : 11;
    if (s >= PAGE_CUE + 3 && s <= PAGE_CUE + 9) return 2;
    if ((s >= PAGE_AUDIO && s < PAGE_AUDIO + 11) || settings_rec_row(s) >= 0) return 1;
    if (s >= PAGE_GAIN && s < PAGE_GAIN + NGAINROWS) return 3;
    if (s >= PAGE_LINK && s < PAGE_LINK + LINK_ROWS) return 0;
    if (s == PAGE_MAPPING || (s >= SET_FX_AU && s <= SET_FX_BD) || s == SET_FXPAGE || s == SET_DEADZONE) return 6;
    if (s == SET_PLAYED || s == SET_KEYSRC || s == SET_BPM_RANGE) return 7;
    if (s >= PAGE_STEMS && s < PAGE_STEMS + NSTEMROWS) return 8;
    if (s >= PAGE_DVS && s < PAGE_DVS + DVS_ROWS) return 9;
    if (s == SET_HPF || s == SET_MASTER_GAIN || s == SET_XCURVE || s == SET_FPS || s == SET_STATS || s == SET_ZOOM) return 10;
    if (s == PAGE_CREDITS) return 12;
    if (s == SET_SKIN || s == SET_PALETTE || s == SET_WAVE || s == SET_BACKDROP) return 11;
    return 5;
}
static int fx_row_hidden(int setting) {
    if (!layout_single_deck()) return 0;
    if (setting < SET_FX_AU || setting > SET_FX_BD) return 0;
    return (setting - SET_FX_AU) / 2 != assigned_deck_b();
}
int settings_is_cue_level(int s) { return s == PAGE_CUE + 6; }
int settings_visible_count(void) {
    int n = 0;
    for (int i = 0; i < (int)(sizeof SETTINGS_ORDER / sizeof SETTINGS_ORDER[0]); i++)
        if (settings_tab_of(SETTINGS_ORDER[i]) == g_ui.set_tab && !fx_row_hidden(SETTINGS_ORDER[i])) n++;
    return n;
}
int settings_row_at(int row) {
    int n = 0;
    for (int i = 0; i < (int)(sizeof SETTINGS_ORDER / sizeof SETTINGS_ORDER[0]); i++) {
        if (settings_tab_of(SETTINGS_ORDER[i]) != g_ui.set_tab || fx_row_hidden(SETTINGS_ORDER[i])) continue;
        if (n == row) return SETTINGS_ORDER[i];
        n++;
    }
    return SET_LINK;
}

/* Keep the four FX rows backed by one canonical slot calculation. */
static int *fx_setting_slot(int setting) {
    if (setting < SET_FX_AU || setting > SET_FX_BD) return NULL;
    int slot = setting - SET_FX_AU;
    return &g_set.fx[slot / 2][slot % 2];
}

static const int FPS_V[]   = { 30, 60 };
static const int HPF_V[]   = { 300, 400, 600, 800, 1000, 1500 };
static const int RANGE_V[] = { 6, 10, 16, 100 };
static const int ZOOM_V[]  = { 2, 3, 4, 6, 8, 12, 16 };
#define N(a) ((int)(sizeof a / sizeof a[0]))

static const char *NAMES[NSETTINGS] = {       /* the list's labels, by row (od2.h) */
    [SET_SKIN] = "Skin", [SET_PALETTE] = "Colours", [SET_WAVE] = "Waveform colours",
    [SET_BACKDROP] = "Background (FRUTIGER AERO)",
    [SET_FPS] = "Frame rate", [SET_HPF] = "HPF lock frequency", [SET_MASTER_GAIN] = "Master gain (manual)",
    [SET_KEYLOCK] = "Key lock on new decks", [SET_RANGE] = "Pitch range", [SET_QUANTIZE] = "Quantize", [SET_QUANT_DIV] = "Cue and loop grid",
    [SET_STATS] = "Show DSP / FPS", [SET_ZOOM] = "Default waveform zoom", [SET_XCURVE] = "Crossfader curve",
    [SET_FX_AU] = "Deck A stick up action", [SET_FX_AD] = "Deck A stick down action", [SET_FX_BU] = "Deck B stick up action", [SET_FX_BD] = "Deck B stick down action",
    [SET_PLAY_QUANT] = "Play button quantization", [SET_SYNC_LOCK] = "Sync tempo match",
    [SET_GAIN] = "Gain & loudness (auto-gain, master, limiter)",
    [SET_PLAYED] = "Played marks for this set", [SET_KEYSRC] = "Key display source", [SET_BPM_RANGE] = "BPM analysis range",
    [SET_STEMS] = "Stems", [SET_DVS] = "DVS decoder", [SET_LINK] = "Sync over WiFi", [SET_LAYOUT] = "Layout", [SET_MAPPING] = "Button & MIDI mapping",
    [SET_AUDIO] = "Audio routing & headphone cue", [SET_CREDITS] = "Credits",
};
const char *BACKDROP_NAMES[NBACKDROPS] = { "GRADIENT", "BUBBLES", "PILLS", "BEACH", "UNDERWATER", "SMILEY" };
static int page_id(int i, int *page, int *row) {
    if (i >= PAGE_GAIN && i < PAGE_GAIN + NGAINROWS) { *page=PAGE_GAIN; *row=i-PAGE_GAIN; return 1; }
    if (i >= PAGE_AUDIO && i < PAGE_AUDIO + 11) { *page=PAGE_AUDIO; *row=i-PAGE_AUDIO; return 1; }
    if (i >= PAGE_CUE + 3 && i <= PAGE_CUE + 9) { *page=PAGE_AUDIO; *row=i-PAGE_CUE; return 1; }
    if (settings_rec_row(i) >= 0) { *page=PAGE_REC; *row=settings_rec_row(i); return 1; }
    if (i >= PAGE_LINK && i < PAGE_LINK + LINK_ROWS) { *page=PAGE_LINK; *row=i-PAGE_LINK; return 1; }
    if (i >= PAGE_STEMS && i < PAGE_STEMS + NSTEMROWS) { *page=PAGE_STEMS; *row=i-PAGE_STEMS; return 1; }
    if (i >= PAGE_DVS && i < PAGE_DVS + DVS_ROWS) { *page=PAGE_DVS; *row=i-PAGE_DVS; return 1; }
    if (i >= PAGE_LAYOUT && i < PAGE_LAYOUT + NLAYOUTROWS) { *page=PAGE_LAYOUT; *row=i-PAGE_LAYOUT; return 1; }
    return 0;
}
const char *settings_name(int i) {
    int p, r;
    if (i == PAGE_MAPPING) return "Button & MIDI mapping";
    if (i == PAGE_CREDITS) return "Credits and version";
    if (i == SET_FXPAGE) return "Effect settings";
    if (i == SET_DEADZONE) return "Stick dead zone";
    if (page_id(i, &p, &r)) {
        if (p == PAGE_GAIN) return gain_row_name(r);
        if (p == PAGE_AUDIO) return audio_row_name(r);
        if (p == PAGE_REC) return rec_row_name(r);
        if (p == PAGE_LINK) return link_name(r);
        if (p == PAGE_STEMS) return stem_row_name(r);
        if (p == PAGE_DVS) return dvs_name(r);
        if (p == PAGE_LAYOUT) return layout_row_name(r);
    }
    return i >= 0 && i < NSETTINGS ? NAMES[i] : "";
}

void settings_value(int i, char *b, size_t n) {
    int p, r;
    if (i == PAGE_MAPPING) { snprintf(b, n, "EDIT ACTIONS"); return; }
    if (i == PAGE_CREDITS) { snprintf(b, n, "Kim Schultz"); return; }
    if (i == SET_FXPAGE) { snprintf(b, n, "EDIT"); return; }
    if (i == SET_DEADZONE) { snprintf(b, n, "%d %%", stick_deadzone()); return; }
    if (page_id(i, &p, &r)) {
        if (p == PAGE_GAIN) gain_row_value(r,b,n);
        else if (p == PAGE_AUDIO) audio_row_value(r,b,n);
        else if (p == PAGE_REC) rec_row_value(r,b,n);
        else if (p == PAGE_LINK) link_value(r,b,n);
        else if (p == PAGE_STEMS) stem_row_value(r,b,n);
        else if (p == PAGE_DVS) dvs_value(r,b,n);
        else if (p == PAGE_LAYOUT) layout_row_value(r,b,n);
        return;
    }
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
    case SET_QUANT_DIV: snprintf(b,n,"1/%d beat",g_set.quant_div?g_set.quant_div:1); break;
    case SET_QUANTIZE: snprintf(b, n, "%s", g_set.quantize ? "ON" : "OFF"); break;
    case SET_SYNC_LOCK: snprintf(b, n, "%s", g_set.sync_lock ? "LOCK (1:1)" : "AUTO (half/double)"); break;
    case SET_STATS: snprintf(b, n, "%s", g_set.show_stats ? "ON" : "OFF"); break;
    case SET_ZOOM: snprintf(b, n, "%d s", g_set.zoom_default); break;
    case SET_XCURVE: snprintf(b, n, "%s", XCURVE_NAMES[g_set.xcurve]); break;
    case SET_FX_AU: case SET_FX_AD: case SET_FX_BU: case SET_FX_BD: {
        int *v = fx_setting_slot(i);
        snprintf(b, n, "%s", FX_NAMES[v && fx_exists(*v) ? *v : FX_OFF]);
        break;
    }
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
    case SET_MAPPING: case SET_AUDIO: case SET_CREDITS: case SET_GAIN: case SET_STEMS: case SET_DVS: case SET_LINK: case SET_LAYOUT: snprintf(b, n, "DIRECT SETTINGS"); break;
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

/* The first start: the standard folder is made, with the WAV files that come in
 * a folder `impulses` beside the program (in a Mac app: Resources). Never again
 * after that, so what the user deletes stays deleted. */
static void impulses_first(void) {
    struct stat st;
    if (!stat(g_impulses, &st) || plat_mkdir(g_impulses)) return;
    char *base = SDL_GetBasePath(), from[1100], a[1400], b[1400];
    snprintf(from, sizeof from, "%simpulses", base ? base : "");
    DIR *d = base ? opendir(from) : NULL;
    SDL_free(base);
    struct dirent *de;
    while (d && (de = readdir(d))) {
        if (!fxparam_file_name(de->d_name)) continue;
        snprintf(a, sizeof a, "%s/%s", from, de->d_name);
        snprintf(b, sizeof b, "%s/%s", g_impulses, de->d_name);
        size_t n = 0;
        void *p = SDL_LoadFile(a, &n);
        FILE *f = p ? fopen(b, "wb") : NULL;
        int ok = f && fwrite(p, 1, n, f) == n;
        if (f && fclose(f)) ok = 0;
        if (f && !ok) remove(b);                     /* a full card: not half a file */
        if (!ok) od2_log("impulses: %s not copied", de->d_name);
        SDL_free(p);
    }
    if (d) closedir(d);
}

/* The folder with RESPONSE's WAV files. Only the standard one is made when it
 * is missing: another one may be on a stick that is not in. */
void impulse_dir(char *b, size_t n, int standard) { snprintf(b, n, "%s", standard || !g_set.imp_dir[0] ? g_impulses : g_set.imp_dir); }
static int impulse_dir_scan(void) {
    char d[1100]; impulse_dir(d, sizeof d, 0);
    if (!g_set.imp_dir[0]) impulses_first();
    int n = impbank_scan(d, !g_set.imp_dir[0]);
    g_imp_there = n >= 0;
    return n;
}
int impulse_dir_set(const char *path) {
    snprintf(g_set.imp_dir, sizeof g_set.imp_dir, "%s", strcmp(path, g_impulses) ? path : "");
    return impulse_dir_scan();
}

/* push settings into the engine and UI */
static void apply(int which) {
    ui_apply_look();
    g_eng.hpf_hz = (float)g_set.hpf_hz;
    master_manual((float)g_set.headroom_db);
    g_eng.quantize = g_set.quantize;
    g_eng.xcurve = g_set.xcurve;
    for (int k = 0; k < 2; k++) for (int s = 0; s < 2; s++) g_eng.fx_type[k][s] = g_set.fx[k][s];
    if (layout_single_deck()) {
        int r = assigned_deck_b();
        for (int s = 0; s < 2; s++) g_eng.fx_type[0][s] = g_set.fx[r][s];
    }
    g_eng.play_quant = g_set.play_quant;
    g_eng.stem_fade = g_set.stem_fade;
    gain_apply();
    atomic_store(&g_bpm_lo, g_set.bpm_range ? 50 + 10 * g_set.bpm_range : 0);
    if (g_eng.offline) { g_eng.out_mode=g_set.out_mode; g_eng.pair_swap=g_set.pair_swap; }
    g_eng.master_mono = g_set.master_mono;
    g_eng.cue_mix = g_set.cue_mix / 100.f; g_eng.cue_level = g_set.cue_level / 100.f; g_eng.hp_auto = g_set.hp_auto;
    engine_set_sync(g_set.hp_sync);
    for (int k = 0; k < 2; k++) {
        Deck *d = &g_eng.deck[k];
        d->range = g_set.range_pct / 100.0;
        if (d->tempo > d->range) d->tempo = d->range;
        if (d->tempo < -d->range) d->tempo = -d->range;
        if (which == SET_KEYLOCK || which < 0) { engine_lock(); d->keylock = g_set.keylock_default; if (!d->keylock) d->key_shift=0; d->ws_active = 0; engine_unlock(); }
    }
    if (which == SET_ZOOM || which < 0) g_ui.zoom = (float)g_set.zoom_default;
}

void settings_change(int i, int dir) {
    int p, r;
    if (i == PAGE_MAPPING) {
        g_ui.sub = 1; g_ui.sub_sel = 0; g_ui.sub_scroll = 0; g_ui.map_confirm = 0; return;
    }
    if (i == SET_FXPAGE) {                 /* starts on the up effect of deck A (single deck: the assigned one) */
        int t = g_set.fx[layout_single_deck() ? assigned_deck_b() : 0][0];
        g_ui.fx_page = t ? t : FX_LPF;
        impulse_dir_scan();                /* files may have come, gone or changed */
        g_ui.sub = SUB_FX; g_ui.sub_sel = 0; g_ui.sub_scroll = 0; return;
    }
    if (i == SET_DEADZONE) { g_set.deadzone = clampi(stick_deadzone() + dir, 5, 30); return; }
    if (i == PAGE_CREDITS) { g_ui.sub = 3; g_ui.sub_sel = 0; g_ui.sub_scroll = 0; return; }
    if (page_id(i, &p, &r)) {
        if (p == PAGE_GAIN) gain_row_change(r, dir);
        else if (p == PAGE_AUDIO) audio_row_change(r, dir);
        else if (p == PAGE_REC) rec_row_change(r, dir);
        else if (p == PAGE_LINK) link_change(r, dir);
        else if (p == PAGE_STEMS) stem_row_change(r, dir);
        else if (p == PAGE_DVS) dvs_change(r, dir);
        else if (p == PAGE_LAYOUT) layout_row_change(r, dir);
        return;
    }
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
    case SET_QUANT_DIV: {
        static const int divs[]={1,2,4,8};
        g_set.quant_div=step(divs,N(divs),g_set.quant_div,dir); break;
    }
    case SET_QUANTIZE: g_set.quantize = !g_set.quantize; break;
    case SET_STATS: g_set.show_stats = !g_set.show_stats; break;
    case SET_ZOOM: g_set.zoom_default = step(ZOOM_V, N(ZOOM_V), g_set.zoom_default, dir); break;
    case SET_XCURVE: g_set.xcurve = (g_set.xcurve + dir + NXCURVES) % NXCURVES; break;
    case SET_FX_AU: case SET_FX_AD: case SET_FX_BU: case SET_FX_BD: {
        int *v = fx_setting_slot(i);
        if (v) *v = fx_step(*v, dir);
        break;
    }
    case SET_PLAY_QUANT: g_set.play_quant = !g_set.play_quant; break;
    case SET_SYNC_LOCK: g_set.sync_lock = !g_set.sync_lock; break;
    case SET_PLAYED: if (dir > 0 && library_played_count()) { library_clear_played(); ui_toast("Played marks cleared -- a new set"); } return;
    case SET_KEYSRC: g_set.key_src = !g_set.key_src; break;
    case SET_BPM_RANGE: {                  /* for the folder on screen (and its sub-folders) */
        int k = (folder_range(g_lib.root, NULL, 0) + dir + NBPMRANGES) % NBPMRANGES;
        folder_range_set(g_lib.root, k);
        g_set.bpm_range = k; g_ui.reanalyse = 1; break;
    }
    case SET_MAPPING: case SET_AUDIO: case SET_CREDITS: case SET_GAIN: case SET_STEMS: case SET_DVS: case SET_LINK: case SET_LAYOUT:
        g_ui.sub = i == SET_MAPPING ? 1 : i == SET_AUDIO ? 2 : i == SET_GAIN ? 4 : i == SET_STEMS ? 5 : i == SET_LAYOUT ? 6 : i == SET_LINK ? 7 : i == SET_DVS ? 8 : 3;
        g_ui.sub_sel = 0; g_ui.sub_scroll = 0; g_ui.map_confirm = 0; return;
    }
    apply(i);
}

/* Settings > Effect settings (fxparam.h): the rows of the effect on the page.
 * RESPONSE has one more, under Sound: the folder with the user's own files. It is
 * no effect parameter, and Reset this effect leaves it alone. */
#define FOLDER_ROW 4
static int is_folder(int i) { return g_ui.fx_page == FX_OBJECT && i == FOLDER_ROW; }
static int fx_row(int i) { return i - (g_ui.fx_page == FX_OBJECT && i > FOLDER_ROW); }     /* fxparam's row */
int fx_page_rows(void) { return fxparam_rows(g_ui.fx_page) + (g_ui.fx_page == FX_OBJECT); }
int fx_page_row_repeats(int i) { return !is_folder(i) && fxparam_row_repeats(g_ui.fx_page, fx_row(i)); }
int fx_page_row_is_reset(int i) { return !is_folder(i) && fxparam_row_is_reset(g_ui.fx_page, fx_row(i)); }
const char *fx_page_row_name(int i) { return is_folder(i) ? "Sound folder" : fxparam_row_name(g_ui.fx_page, fx_row(i)); }
void fx_page_row_value(int i, char *b, size_t n) {
    if (!is_folder(i)) { fxparam_row_value(g_ui.fx_page, fx_row(i), b, n); return; }
    char d[1100], t[64]; impulse_dir(d, sizeof d, 0);
    path_tail(d, t, sizeof t, g_imp_there ? 26 : 16);
    snprintf(b, n, "%s%s", g_imp_there ? "" : "NOT FOUND: ", t);
}
void fx_page_row_change(int i, int dir) {
    if (is_folder(i)) { recdir_open(RDF_IMPULSES); return; }
    i = fx_row(i);
    if (!fxparam_row_is_reset(g_ui.fx_page, i)) fxparam_row_change(&g_ui.fx_page, i, dir);
    else if (dir > 0) fxparam_reset(g_ui.fx_page);       /* Reset this effect */
    impbank_file_sync();                                 /* the Sound row, or its reset */
}

void settings_load(const char *data_dir) {
    snprintf(g_path, sizeof g_path, "%s/settings.conf", data_dir);
    snprintf(g_impulses, sizeof g_impulses, "%s/impulses", data_dir);
    fxparam_defaults();
    g_set.bcols = BC_DEFAULT;
    /* New clients should route temporary library copies to their selected
     * physical output; an absent key must preserve that default. */
    g_set.client_cue_output = 1;
    const char *e = getenv("OD2_FPS");
    if (e && *e) g_set.fps = atoi(e) >= 45 ? 60 : 30;
    FILE *f = fopen(g_path, "r");
    if (f) {
        char line[1200];
        while (fgets(line, sizeof line, f)) {
            char k[64]; int v;
            line[strcspn(line, "\r\n")] = 0;
            if (!strncmp(line, "fxp_object_file = ", 18)) { fxparam_choose(line + 18); continue; }
            if (!strncmp(line,"deck_a_dev = ",13)) { snprintf(g_set.deck_dev[0],256,"%s",line+13); continue; }
            if (!strncmp(line,"deck_b_dev = ",13)) { snprintf(g_set.deck_dev[1],256,"%s",line+13); continue; }
            if (!strncmp(line,"quad_dev = ",11)) { snprintf(g_set.quad_dev,256,"%s",line+11); continue; }
            if (!strncmp(line, "out_dev = ", 10)) { snprintf(g_set.out_dev, sizeof g_set.out_dev, "%s", line + 10); continue; }
            if (!strncmp(line, "rec_dir = ", 10)) { snprintf(g_set.rec_dir, sizeof g_set.rec_dir, "%s", line + 10); continue; }
            if (!strncmp(line, "fxp_object_dir = ", 17)) { snprintf(g_set.imp_dir, sizeof g_set.imp_dir, "%s", line + 17); continue; }
            if (!strncmp(line, "rec_base = ", 11)) { rec_clean_name(line + 11, g_set.rec_base, sizeof g_set.rec_base, "REC-"); continue; }
            if (!strncmp(line, "cue_dev = ", 10)) { snprintf(g_set.cue_dev, sizeof g_set.cue_dev, "%s", line + 10); continue; }
            if (sscanf(line, " %63[a-z0-9_] = %d", k, &v) != 2) continue;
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
            else if (!strcmp(k,"quantize_divisor") && (v==1 || v==2 || v==4 || v==8)) g_set.quant_div=v;
            else if (!strcmp(k, "quantize")) g_set.quantize = !!v;
            else if (!strcmp(k, "show_stats")) g_set.show_stats = !!v;
            else if (!strcmp(k, "zoom_default")) g_set.zoom_default = step(ZOOM_V, N(ZOOM_V), v, 0);
            else if (!strcmp(k, "xcurve")) g_set.xcurve = v < 0 || v >= NXCURVES ? 0 : v;
            else if (!strncmp(k, "fx_", 3) && strlen(k) == 5 && (k[3] == 'a' || k[3] == 'b') && (k[4] == 'u' || k[4] == 'd'))
                g_set.fx[k[3] == 'b'][k[4] == 'd'] = fx_exists(v) ? v : FX_OFF;
            else if (!strcmp(k, "play_quant")) g_set.play_quant = !!v;
            else if (!strcmp(k, "sync_lock")) g_set.sync_lock = !!v;
            else if (!strcmp(k, "hotcue_mode_a") || !strcmp(k, "hotcue_mode_b")) g_set.hc_mode[k[12] == 'b'] = !!v;
            else if (!strcmp(k, "bpm_range")) g_set.bpm_range = v >= 0 && v < NBPMRANGES ? v : 0;   /* 1.0: migrated */
            else if (!strcmp(k, "key_shown_detected")) g_set.key_src = v != 0;
            else if (!strcmp(k, "browser_sort")) g_set.sort = v >= 0 && v < NSORT ? v : 0;
            else if (!strcmp(k, "browser_columns")) g_set.bcols = v & ((1 << NBCOLS) - 1);
            else if (!strcmp(k, "list_sort")) g_set.list_sort = v >= 0 && v <= NSORT ? v : 0;
            else if (!strcmp(k, "prepare_remove_played")) g_set.prep_autoremove = !!v;
            else if (!strcmp(k, "out_mode")) g_set.out_mode = v < 0 || v >= NOUTMODES ? 0 : v;
            else if (!strcmp(k,"pair_swap")) g_set.pair_swap=!!v;
            else if (!strcmp(k, "master_mono")) g_set.master_mono = !!v;
            else if (!strcmp(k, "cue_mix")) g_set.cue_mix = v < 0 ? 0 : v > 100 ? 100 : v;
            else if (!strcmp(k, "cue_level")) g_set.cue_level = v < 0 ? 0 : v > 100 ? 100 : v;
            else if (!strcmp(k, "hp_auto_master")) g_set.hp_auto = v != 0;
            else if (!strcmp(k, "rec_on")) g_set.rec_on = v != 0;
            else if (!strcmp(k, "rec_start")) g_set.rec_start = v != 0;
            else if (!strcmp(k, "rec_format")) g_set.rec_fmt = clampi(v, 0, NRECFMT - 1);
            else if (!strcmp(k, "rec_rate")) g_set.rec_rate = v == 48000 ? 48000 : 44100;
            else if (!strcmp(k, "rec_date_name")) g_set.rec_date = v != 0;
            else if (!strcmp(k, "rec_limit_h")) g_set.rec_limit = clampi(v, 0, 4);
            else if (!strcmp(k, "hp_sync_ms")) g_set.hp_sync = v < -150 ? -150 : v > 150 ? 150 : v;
            else if (!strcmp(k, "cue_buffer_ms")) g_set.cue_margin = v < 0 ? 0 : v > 50 ? 50 : v;
            else if (!strcmp(k, "client_cue_output")) g_set.client_cue_output = !!v;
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
            else if (!strcmp(k, "single_deck")) g_set.single = clampi(v,0,4);
            else if (!strcmp(k,"double_screen")) g_set.dual = clampi(v,0,2);
            else if (!strcmp(k,"screen_mixers")) g_set.placement = clampi(v,0,3);
            else if (!strcmp(k,"dvs_format") && v>=0 && v<9) g_set.dvs_format=v;
            else if (!strcmp(k,"dvs_absolute")) g_set.dvs_abs=!!v;
            else if (!strcmp(k,"dvs_deck")) g_set.dvs_deck=!!v;
            else if (!strcmp(k,"dj_player") && v>=0 && v<=6) g_set.dj_player=v;
            /* Compatibility read only. Audio over WiFi was removed; LAN sync
             * carries control and library metadata, never PCM. */
            else if (!strcmp(k,"wifi_master_audio")) g_set.wireless=0;
            else if (!strcmp(k,"wifi_role")) g_set.role = !!v;
            else if (!strcmp(k,"wifi_session")) g_set.session = clampi(v,0,31);
            else if (!strcmp(k,"wifi_sharing")) g_set.sharing = clampi(v,0,3);
            else if (!strcmp(k,"wifi_topology")) g_set.wifi_topology = clampi(v,0,3);
            else if (!strcmp(k, "hide_mixer")) g_set.hide_mixer = !!v;
            else if (!strcmp(k, "jump_half_beats") && v >= 1 && v <= 256 && !(v & (v-1))) g_set.jump_beats = v * .5f;
            else if (!strcmp(k, "layout_eq")) g_set.lay_eq = v != 0;
            else if (!strcmp(k, "layout_hint_lines")) g_set.lay_hints = v != 0;
            else if (!strcmp(k, "layout_stem_lanes")) g_set.lay_lanes = v != 0;
            else if (!strcmp(k, "text_size")) g_set.text_size = clampi(v, 0, 2);
            else if (!strcmp(k, "layout_mirror_strip")) g_set.lay_mirror = v != 0;
            /* Big resolution mode was removed. Ignore its old keys so older
             * settings files remain readable without reviving the feature. */
            else if (!strcmp(k, "dual_view")) g_set.dual_view = clampi(v, 0, 7);
            else if (!strcmp(k, "deadzone")) g_set.deadzone = v >= 5 && v <= 30 ? v : 0;
            else fxparam_load(k, v);
        }
        fclose(f);
        od2_log("settings: loaded %s", g_path);
    }
    configure_host_layout();
    if (g_set.single && !(g_set.single==3 && g_set.wifi_topology==1)) g_set.dual=0;
    apply(-1);
    impulse_dir_scan();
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
    fprintf(f, "play_quant = %d\nsync_lock = %d\n", g_set.play_quant, g_set.sync_lock);
    fprintf(f, "hotcue_mode_a = %d\nhotcue_mode_b = %d\n", g_set.hc_mode[0], g_set.hc_mode[1]);
    fprintf(f, "# hotcue_mode: stick up / down plays 0 the stick FX, 1 hot cues (stick + START switches)\n");
    fprintf(f, "browser_sort = %d\nkey_shown_detected = %d\n", g_set.sort, g_set.key_src);
    fprintf(f, "browser_columns = %d\nlist_sort = %d\nprepare_remove_played = %d\n", g_set.bcols, g_set.list_sort, g_set.prep_autoremove);
    fprintf(f, "out_mode = %d\nmaster_mono = %d\ncue_mix = %d\ncue_level = %d\nhp_auto_master = %d\nclient_cue_output = %d\n", g_set.out_mode, g_set.master_mono, g_set.cue_mix, g_set.cue_level, g_set.hp_auto, g_set.client_cue_output);
    fprintf(f, "# Recording: rec_start 0 with the audio, 1 double click; rec_format 0 WAV, 1 FLAC, 2 MP3 160, 3 MP3 320; rec_dir empty = RECORDINGS in the music folder\n"
               "rec_on = %d\nrec_start = %d\nrec_format = %d\nrec_rate = %d\nrec_date_name = %d\nrec_limit_h = %d\nrec_dir = %s\nrec_base = %s\n",
            g_set.rec_on, g_set.rec_start, g_set.rec_fmt, g_set.rec_rate, g_set.rec_date, g_set.rec_limit, g_set.rec_dir, g_set.rec_base);
    fprintf(f, "# TWO DEVICES: hp_sync_ms > 0 delays the master, < 0 the headphones; cue_buffer_ms = spare headphone buffer\nhp_sync_ms = %d\ncue_buffer_ms = %d\n", g_set.hp_sync, g_set.cue_margin);
    fprintf(f, "autogain = %d\nautogain_target = %d\nautogain_measure = %d\nautogain_max_boost = %d\n"
               "autogain_max_cut = %d\nautogain_wait_for_stop = %d\nmanual_gain_mode = %d\n",
            g_set.ag_on, g_set.ag_target, g_set.ag_mode, g_set.ag_boost, g_set.ag_cut, g_set.ag_live, g_set.ag_trim_mode);
    fprintf(f, "master_autogain = %d\nmaster_target = %d\nmaster_max_boost = %d\nmaster_max_cut = %d\nmaster_speed = %d\nlimiter_knee_db = %d\n",
            g_set.mg_on, g_set.mg_target, g_set.mg_boost, g_set.mg_cut, g_set.mg_speed, g_set.lim_knee_db);
    fprintf(f, "stems = %d\nstem_mute_fade = %d\nstem_mutes_stay = %d\n", g_set.stems_on, g_set.stem_fade, g_set.stem_keep);
    fprintf(f,"double_screen = %d\nscreen_mixers = %d\n",g_set.dual,g_set.placement);
    fprintf(f,"dvs_format = %d\ndvs_absolute = %d\ndvs_deck = %d\n",g_set.dvs_format,g_set.dvs_abs,g_set.dvs_deck);
    fprintf(f,"quantize_divisor = %d\n",g_set.quant_div?g_set.quant_div:1);
    fprintf(f,"dj_player = %d\n",g_set.dj_player);
    fprintf(f,"wifi_role = %d\nwifi_session = %d\nwifi_sharing = %d\nwifi_topology = %d\n",g_set.role,g_set.session,g_set.sharing,g_set.wifi_topology);
    fprintf(f, "single_deck = %d\nhide_mixer = %d\njump_half_beats = %d\n",
            g_set.single, g_set.hide_mixer, (int)(2*g_set.jump_beats));
    fprintf(f, "layout_stem_faders = %d\nlayout_eq = %d\nlayout_hint_lines = %d\nlayout_stem_lanes = %d\n",
            g_set.lay_stem_faders, g_set.lay_eq, g_set.lay_hints, g_set.lay_lanes);
    fprintf(f, "text_size = %d\n", g_set.text_size);
    fprintf(f, "layout_mirror_strip = %d\n", g_set.lay_mirror);
    fprintf(f, "dual_view = %d\n", g_set.dual_view);
    fprintf(f,"pair_swap = %d\ndeck_a_dev = %s\ndeck_b_dev = %s\nquad_dev = %s\n",
            g_set.pair_swap,g_set.deck_dev[0],g_set.deck_dev[1],g_set.quad_dev);
    fprintf(f, "out_dev = %s\ncue_dev = %s\n", g_set.out_dev, g_set.cue_dev);
    fprintf(f, "# Sticks: deadzone in %% (0 = OD2_DEADZONE, else 14); fxp_<effect>_curve 0 linear 1 soft 2 hard 3 switch, _max %% of full, _1 _2 _3 the effect's own rows, fxp_object_file a file name\n"
               "deadzone = %d\n", g_set.deadzone);
    fxparam_save(f);
    fprintf(f, "# fxp_object_dir: the folder with RESPONSE's WAV files, empty = impulses next to this file\nfxp_object_dir = %s\n", g_set.imp_dir);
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
    "Manual master trim", "Limiter starts at",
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
    "Output mode",    "Master output device", "Client cue output device", "Deck A cue",
    "Deck B cue", "Cue mix", "Cue level", "Master channel",
    "Monitor master when no cue is active", "Master–cue timing offset", "Library client cue output",
};
int audio_row_count(void) {
    return g_set.out_mode==OUT_DECK_QUAD?4:g_set.out_mode==OUT_DECK_TWO?3:NAUDIO;
}
const char *audio_row_name(int i) {
    if (i<0 || i>=audio_row_count()) return "";
    if (i && g_set.out_mode==OUT_DECK_QUAD)
        return i==1?"Audio interface":i==2?"Deck A stereo pair":"Deck B stereo pair";
    if (i && g_set.out_mode==OUT_DECK_TWO) return i==1?"Deck A output":"Deck B output";
    return AUD_NAMES[i];
}

static void dev_label(const char *name, char *b, size_t n) {
    if (!name[0]) { snprintf(b, n, "SYSTEM DEFAULT"); return; }
    snprintf(b, n, "%s", name);
}

void audio_row_value(int i, char *b, size_t n) {
    if (i>0 && g_set.out_mode==OUT_DECK_QUAD) {
        if (i==1) dev_label(g_set.quad_dev,b,n);
        else snprintf(b,n,"%s",((i==3)^g_set.pair_swap)?"3 - 4":"1 - 2");
        return;
    }
    if (i>0 && i<=2 && g_set.out_mode==OUT_DECK_TWO) {
        const char *name=g_set.deck_dev[i-1];
        snprintf(b,n,"%s",*name?name:"SELECT OUTPUT");
        return;
    }
    switch (i) {
    case 0: snprintf(b, n, "%s", OUT_MODE_NAMES[g_set.out_mode]); break;
    case 1: dev_label(g_set.out_dev, b, n); break;
    case 2: if (g_set.out_mode != OUT_TWO && !(remote_library_client() && g_set.sharing == 3)) snprintf(b, n, "SELECT CLIENT CUE MODE"); else dev_label(g_set.cue_dev, b, n); break;
    case 3: case 4: snprintf(b, n, "%s", g_eng.pfl[i - 3] ? "ON" : "OFF"); break;
    case 5: snprintf(b, n, g_set.cue_mix == 0 ? "CUE ONLY" : g_set.cue_mix == 100 ? "MASTER ONLY" : "%d %% master", g_set.cue_mix); break;
    case 6: snprintf(b, n, "%d %%", g_set.cue_level); break;
    case 7: snprintf(b, n, "%s", g_set.master_mono ? "MONO" : "STEREO"); break;
    case 8: snprintf(b, n, "%s", g_set.hp_auto ? "ON" : "OFF"); break;
    case 9: if (g_set.out_mode != OUT_TWO) snprintf(b, n, "(used in TWO DEVICES mode)");
            else if (!g_set.hp_sync) snprintf(b, n, "OFF");
            else snprintf(b, n, "DELAY %s %d ms", g_set.hp_sync > 0 ? "MASTER" : "HEADPHONES", abs(g_set.hp_sync)); break;
    case 10: snprintf(b, n, "%s", g_set.client_cue_output ? "SELECTED PHYSICAL OUTPUT" : "OFF"); break;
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
    dvs_stop();
    /* A control-only WiFi host keeps its controllers while changing outputs.
     * The decoded sample rate stays fixed across device changes. */
    if (!library_host() || (!split_decks(g_set.out_mode) && !split_decks(g_eng.out_mode))) link_stop();
    if (g_set.client_cue_output && remote_library_client() && g_set.sharing == 3)
        /* The client has no local master: its selected cue device is the
         * physical output for the temporary cue copy. */
        engine_routing_apply(g_set.cue_dev, NULL);
    else if (g_set.out_mode==OUT_DECK_TWO) engine_routing_apply(g_set.deck_dev[0],g_set.deck_dev[1]);
    else if (g_set.out_mode==OUT_DECK_QUAD) engine_routing_apply(g_set.quad_dev,NULL);
    else engine_routing_apply(g_set.out_dev, g_set.cue_dev);
}

void audio_row_change(int i, int dir) {
    if (i<0 || i>=audio_row_count()) return;
    if (i && g_set.out_mode==OUT_DECK_QUAD) {
        if (i==1) { cycle_device(g_set.quad_dev,sizeof g_set.quad_dev,dir); audio_apply_routing(); }
        else {
            /* Swap together so the two decks can never share a pair. */
            engine_lock();
            g_eng.pair_swap=g_set.pair_swap=!g_set.pair_swap;
            engine_unlock();
        }
        return;
    }
    if (i && g_set.out_mode==OUT_DECK_TWO) {
        cycle_device(g_set.deck_dev[i-1],sizeof g_set.deck_dev[0],dir);
        audio_apply_routing(); return;
    }
    switch (i) {
    case 0: g_set.out_mode = (g_set.out_mode + dir + NOUTMODES) % NOUTMODES; audio_apply_routing(); break;
    case 1: cycle_device(g_set.out_dev, sizeof g_set.out_dev, dir); audio_apply_routing(); break;
    case 2: if (g_set.out_mode == OUT_TWO || (remote_library_client() && g_set.sharing == 3)) { cycle_device(g_set.cue_dev, sizeof g_set.cue_dev, dir); audio_apply_routing(); } break;
    case 3: case 4:
        if (remote_library_client() && layout_single_multiplayer() && link_connected()) link_remote_command(LINK_CMD_PFL, 0);   /* the host has it */
        else g_eng.pfl[i - 3] = !g_eng.pfl[i - 3];
        break;
    case 5: g_set.cue_mix += dir * 10; if (g_set.cue_mix < 0) g_set.cue_mix = 0; if (g_set.cue_mix > 100) g_set.cue_mix = 100; g_eng.cue_mix = g_set.cue_mix / 100.f; break;
    case 6: g_set.cue_level += dir;      /* 1 % steps; held: main.c repeats them */ if (g_set.cue_level < 0) g_set.cue_level = 0; if (g_set.cue_level > 100) g_set.cue_level = 100; g_eng.cue_level = g_set.cue_level / 100.f; break;
    case 7: g_set.master_mono = !g_set.master_mono; g_eng.master_mono = g_set.master_mono; break;
    case 8: g_set.hp_auto = !g_set.hp_auto; g_eng.hp_auto = g_set.hp_auto; break;
    case 9: if (g_set.out_mode == OUT_TWO) { g_set.hp_sync = clampi(g_set.hp_sync + dir * 2, -150, 150); engine_set_sync(g_set.hp_sync); } break;
    case 10: g_set.client_cue_output = !g_set.client_cue_output; audio_apply_routing(); break;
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
    "Multiplayer layout", "Mixer", "Double screen", "Audio layout",
    "Stem faders (in place of the EQ on a stem deck)", "EQ bars (HI / MID / LOW)",
    "Hint lines at the bottom (cheat sheet)", "Stem lanes in the waveform",
    "Theme", "Theme colours", "Waveform colours", "Background (FRUTIGER AERO)",
    "Text size",
    "Deck B's EQ / stem fader order",
};
static const char *TEXT_SIZE_NAMES[] = { "NORMAL", "LARGE", "LARGEST" };
const char *layout_row_name(int i) { return i >= 0 && i < NLAYOUTROWS ? LAYOUT_NAMES[i] : ""; }
void layout_row_value(int i, char *b, size_t n) {
    if (!i) {
        const char *name = g_set.single==4 ? "DOUBLE DECK MULTIPLAYER" : g_set.single==3 ? "DOUBLE DECK HOST" : g_set.single==2 ? "SINGLE DECK MULTIPLAYER" : g_set.single ? "SINGLE DECK" : "DOUBLE DECK";
        snprintf(b,n,"%s",name); return;
    }
    if (i == 1) { snprintf(b,n,"%s",g_set.hide_mixer ? "HIDDEN" : "SHOWN"); return; }
    const char *views[]={"OFF","SINGLE A + SINGLE B","DOUBLE + BROWSER / GRID"};
    const char *mixers[]={"BOTH","SCREEN B","SCREEN A","NONE"};
    if (i == 2 || i == 3) { snprintf(b,n,"%s",i==2?views[g_set.dual]:mixers[g_set.placement]); return; }
    if (i == 8) { snprintf(b, n, "%s", SKIN_NAMES[g_set.skin]); return; }
    if (i == 9) { snprintf(b, n, "%s", ui_palette_name(g_set.skin, g_set.palette)); return; }
    if (i == 10) { snprintf(b, n, "%s", ui_wave_name(g_set.wave)); return; }
    if (i == 11) { snprintf(b, n, "%s", BACKDROP_NAMES[g_set.backdrop]); return; }
    if (i == 12) {                     /* with what it does on this screen */
        int pct = screen_text_pct(g_set.text_size);
        if (!g_set.text_size) snprintf(b, n, "%s", TEXT_SIZE_NAMES[0]);
        else if (pct > 100) snprintf(b, n, "%s  (+%d %%)", TEXT_SIZE_NAMES[g_set.text_size], pct - 100);
        else snprintf(b, n, "%s  (bigger browser rows)", TEXT_SIZE_NAMES[g_set.text_size]);
        return;
    }
    if (i == 13) { snprintf(b, n, "%s", g_set.lay_mirror ? "MIRRORED" : "SAME AS DECK A"); return; }
    i -= 4;
    int v = i == 0 ? g_set.lay_stem_faders : i == 1 ? g_set.lay_eq : i == 2 ? g_set.lay_hints : g_set.lay_lanes;
    snprintf(b, n, "%s", v ? "SHOWN" : "HIDDEN");
}
void layout_row_change(int i, int dir) {
    if (!i) {
        Deck *b = &g_eng.deck[1];
        if (!layout_single_deck() && (b->playing || b->cue_preview || b->play_wait)) {
            ui_toast("Stop deck B before switching"); return;
        }
        link_stop(); dvs_stop();
        g_set.dual=0;
        if (!layout_single_deck()) deck_load(b, NULL);
        engine_lock();
        /* User-facing order: SINGLE, DOUBLE, SINGLE MULTI, HOST, DOUBLE MULTI. */
        static const int modes[] = { 1, 0, 2, 3, 4 };
        int at = 0; while (at < 5 && modes[at] != g_set.single) at++;
        at = (at + (dir > 0 ? 1 : 4)) % 5;
        g_set.single = modes[at];
        if (g_set.single<2) {
            /* Leaving a controller layout must also restore local sound. */
            g_set.sharing=0;
        }
        if (g_set.single == 3 || g_set.single == 4) {
            /* Host mode is also the Share Library topology. Keep an explicitly
             * chosen Sync role; infer only when this is a fresh configuration. */
            configure_host_layout();
        }
        g_eng.deck[0].sync = g_eng.deck[1].sync = 0;
        g_eng.deck[0].pll = g_eng.deck[1].pll = 1;
        g_eng.pfl[1] = 0;
        engine_unlock();
        g_ui.mix_sel = g_ui.hot_open = g_ui.mixer_open = g_ui.mixmode = 0;
        return;
    }
    if (i == 1) { g_set.hide_mixer ^= 1; g_ui.mixer_open = 0; return; }
    if (i==2) {
        if (layout_single_deck()) { ui_toast("Select a double-deck mode to enable both decks"); return; }
        g_set.dual=(g_set.dual+dir+3)%3;
        g_ui.mixer_open=g_ui.hot_open=0;
        return;
    }
    if (i==3) { g_set.placement=(g_set.placement+dir+4)%4; return; }
    if (i == 8) { int to=(g_set.skin+dir+NSKINS)%NSKINS; g_set.palette=ui_palette_follow(g_set.skin,g_set.palette,to); g_set.skin=to; ui_apply_look(); return; }
    if (i == 9) { int np=ui_palette_count(g_set.skin); g_set.palette=(g_set.palette+dir+np)%np; ui_apply_look(); return; }
    if (i == 10) { g_set.wave=(g_set.wave+dir+NWAVESETS)%NWAVESETS; ui_apply_look(); return; }
    if (i == 11) { g_set.backdrop=(g_set.backdrop+dir+NBACKDROPS)%NBACKDROPS; ui_apply_look(); return; }
    if (i == 12) { g_set.text_size = (g_set.text_size + dir + 3) % 3; g_ui.relayout = 1; return; }
    if (i == 13) { g_set.lay_mirror ^= 1; return; }
    i -= 4;
    int *v = i == 0 ? &g_set.lay_stem_faders : i == 1 ? &g_set.lay_eq : i == 2 ? &g_set.lay_hints : &g_set.lay_lanes;
    *v = !*v;
}
