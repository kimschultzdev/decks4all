/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* decks4all: entry point, pad input, frame loop, offline test mode.
 *
 * Input: press() / release() get every pad button (and the keyboard, mapped
 * onto the same buttons); on the deck screen they go through the mapping
 * (mapping.c: three layers, plain / SELECT held / START held), on the other
 * screens each screen handles its buttons here (browser, settings pages,
 * editor). continuous() reads the sticks every frame.
 *
 * Frame loop: draw only when something changed or plays; idle for 2 s drops
 * to ~15 fps, 3 s more to ~4 fps (battery and heat on the handheld).
 *
 * Test mode (OD2_TEST=1, run_test): no audio device, no window; the engine is
 * rendered block by block as fast as it goes and a script drives it:
 * OD2_SCRIPT="0:A.play,5:shot=a.png". run_cmd() is the command list -- a new
 * command is one more IS("name") line there. See docs/ARCHITECTURE.md. */
#define _GNU_SOURCE
#include "od2.h"
#include "record.h"
#include "impbank.h"
#ifdef OD2_DRAWCOUNT
#include "../test/drawcount.h"
DrawCount g_drawcount;                          /* make drawcount: see test/drawcount.h */
#endif
#include "plat.h"
#include "../third_party/stb_image_write.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

double now_seconds(void) {
#if defined(_WIN32)
    static double inv; if (!inv) inv = 1.0 / (double)SDL_GetPerformanceFrequency();
    return (double)SDL_GetPerformanceCounter() * inv;
#else
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
#endif
}

/* SDL_Delay is intentionally coarse on handheld Linux: asking it for one
 * millisecond can sleep for 2--4 ms and makes the jog/waveform frame cadence
 * visibly uneven. Sleep while there is useful work left, then finish the last
 * couple of milliseconds with a short monotonic spin. Audio remains in SDL's
 * callback thread; this only stabilizes the UI pacing deadline. */
static void pace_until(double deadline) {
    for (;;) {
        double left = deadline - now_seconds();
        if (left <= 0) return;
        if (left > 0.002) {
            Uint32 ms = (Uint32)((left - 0.001) * 1000.0);
            if (ms > 0) { SDL_Delay(ms); continue; }
        }
        /* A bounded sub-millisecond spin avoids SDL timer quantization. */
        while (now_seconds() < deadline) { }
        return;
    }
}
void od2_log(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    fprintf(stderr, "[%8.2f] ", now_seconds());
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

static int envi(const char *k, int d) { const char *v = getenv(k); return v && *v ? atoi(v) : d; }
static float envf(const char *k, float d) { const char *v = getenv(k); return v && *v ? (float)atof(v) : d; }
static const char *envs(const char *k, const char *d) { const char *v = getenv(k); return v && *v ? v : d; }

static char g_music[1024], g_data[1024], g_cache[1024];
static int  g_pending_cue[2];
static int  g_quit;
static int  g_editor_hot_pending[B_COUNT], g_editor_hot_deleted[B_COUNT], g_editor_hot_slot[B_COUNT];

/* ---- pad ----------------------------------------------------------------- */
/* Logical buttons are named by the LABEL printed on the R36 Ultra, which is
 * Nintendo-style: A right, B bottom, X top, Y left. Physical positions come
 * from ROCKNIX's own map (DEVICE_BTN_EAST etc.), passed in by the launcher. */
const char *BNAME[B_COUNT] = { "A", "B", "X", "Y", "L1", "R1", "L2", "R2", "SELECT", "START",
                               "L3", "R3", "UP", "DOWN", "LEFT", "RIGHT" };
static int    g_map[64];
static int    g_held[B_COUNT];
static int    g_fn_held;                 /* FN is down (any source): the FN layer */
static Uint32 g_down_at[B_COUNT], g_repeat_at[B_COUNT];
static int    g_axis[4];
static double g_last_input;              /* idle throttling: last button / stick activity */
static double g_start;
static float  g_inv[4];
static SDL_Joystick *g_joy;
static SDL_GameController *g_gc;          /* desktop: any standard gamepad, by position */
int g_desktop;                             /* not started by the PortMaster launcher */
#if defined(__IPHONEOS__) || defined(__ANDROID__)
int g_touch = 1;
#else
int g_touch;
#endif
static int g_pad_native;                   /* raw joystick indices (ROCKNIX map / pad.conf) */
static int local_grid_preview;
int editor_local_preview_active(void) { return local_grid_preview; }
static int pad_native(void) {
    const char *p = getenv("OD2_PAD");
    if (p && !strcmp(p, "native")) return 1;
    if (p && !strcmp(p, "gc")) return 0;
    static const char *K[] = { "OD2_BTN_EAST", "OD2_BTN_SOUTH", "OD2_BTN_NORTH", "OD2_BTN_WEST", "OD2_BTN_START", "OD2_BTN_SELECT" };
    for (size_t i = 0; i < sizeof K / sizeof K[0]; i++) if (getenv(K[i]) && *getenv(K[i])) return 1;
    return 0;
}

/* EmuELEC builds its controller mapping from EmulationStation's input config,
 * where the hotkey ("guide") and SELECT ("back") are usually the same button.
 * SDL reports a button under one name only, the first in the mapping, so with
 * guide first SELECT never arrives. Guide is read as SELECT then. */
static int g_guide_select;
static void pad_guide_check(void) {
    g_guide_select = 0;
    if (!g_gc) return;
    SDL_GameControllerButtonBind g = SDL_GameControllerGetBindForButton(g_gc, SDL_CONTROLLER_BUTTON_GUIDE);
    SDL_GameControllerButtonBind s = SDL_GameControllerGetBindForButton(g_gc, SDL_CONTROLLER_BUTTON_BACK);
    g_guide_select = g.bindType == SDL_CONTROLLER_BINDTYPE_BUTTON && s.bindType == SDL_CONTROLLER_BINDTYPE_BUTTON
                     && g.value.button == s.value.button;
    if (g_guide_select) od2_log("pad: guide and back share button %d, guide is read as SELECT", g.value.button);
}

static void pad_config(void) {
    for (int i = 0; i < 64; i++) g_map[i] = -1;
    struct { const char *env; int def; int btn; } m[] = {
        { "OD2_BTN_EAST", 1, B_A }, { "OD2_BTN_SOUTH", 0, B_B }, { "OD2_BTN_NORTH", 2, B_X }, { "OD2_BTN_WEST", 3, B_Y },
        { "OD2_BTN_L1", 4, B_L1 }, { "OD2_BTN_R1", 5, B_R1 }, { "OD2_BTN_L2", 6, B_L2 }, { "OD2_BTN_R2", 7, B_R2 },
        { "OD2_BTN_SELECT", 8, B_SELECT }, { "OD2_BTN_START", 9, B_START },
        { "OD2_BTN_L3", 11, B_L3 }, { "OD2_BTN_R3", 12, B_R3 },
        { "OD2_BTN_UP", 13, B_UP }, { "OD2_BTN_DOWN", 14, B_DOWN }, { "OD2_BTN_LEFT", 15, B_LEFT }, { "OD2_BTN_RIGHT", 16, B_RIGHT },
    };
    for (size_t i = 0; i < sizeof m / sizeof m[0]; i++) {
        int idx = envi(m[i].env, m[i].def);
        if (idx >= 0 && idx < 64) g_map[idx] = m[i].btn;
    }
    g_axis[0] = envi("OD2_AXIS_LX", 0); g_axis[1] = envi("OD2_AXIS_LY", 1);
    g_axis[2] = envi("OD2_AXIS_RX", 2); g_axis[3] = envi("OD2_AXIS_RY", 3);
    g_inv[0] = envi("OD2_INVERT_LX", 0) ? -1 : 1; g_inv[1] = envi("OD2_INVERT_LY", 0) ? -1 : 1;
    g_inv[2] = envi("OD2_INVERT_RX", 0) ? -1 : 1; g_inv[3] = envi("OD2_INVERT_RY", 0) ? -1 : 1;
}

/* The stick dead zone in percent: the setting once it was changed, else
 * OD2_DEADZONE (a fraction, pad.conf), else 14. axis() asks every frame, so
 * the environment is read once. */
int stick_deadzone(void) {
    static int env;
    if (g_set.deadzone) return g_set.deadzone;
    if (!env) {
        float f = envf("OD2_DEADZONE", 0.14f) * 100;
        env = f > 30 ? 30 : f >= 5 ? (int)lrintf(f) : 5;
    }
    return env;
}
/* a raw stick value without the dead zone, rescaled to -1..1 */
static float dead_zone(float v) {
    float dz = stick_deadzone() / 100.f, av = fabsf(v);
    if (av < dz) return 0;
    v = (v < 0 ? -1 : 1) * (av - dz) / (1 - dz);
    return v > 1 ? 1 : v < -1 ? -1 : v;
}

static float g_fake_axis[4]; static int g_fake_on;   /* test mode: stickAx= etc. */
static float axis(int a) {
    float v;
    if (g_fake_on) return g_fake_axis[a];
    if (g_gc) {
        static const SDL_GameControllerAxis ax[4] = { SDL_CONTROLLER_AXIS_LEFTX, SDL_CONTROLLER_AXIS_LEFTY,
                                                      SDL_CONTROLLER_AXIS_RIGHTX, SDL_CONTROLLER_AXIS_RIGHTY };
        v = SDL_GameControllerGetAxis(g_gc, ax[a]) / 32767.f;
    } else if (g_joy) v = SDL_JoystickGetAxis(g_joy, g_axis[a]) / 32767.f * g_inv[a];
    else return 0;
    return dead_zone(v);
}

/* ---- actions ------------------------------------------------------------- */

/* ---- the browser ------------------------------------------------------------
 * Tabs FOLDERS / FAVORITES / PLAYLISTS / PREPARE / HISTORY are views of the
 * library (library.c). The hold-SELECT layer and the row menu (SEL+A) hold
 * every list action; dialogs are g_bd (drawn by ui.c). */
BrowserDlg g_bd = { .move = -1 };
const char *BD_KEYMAP[BD_KEYROWS] = { "1234567890", "QWERTYUIOP", "ASDFGHJKL'", "ZXCVBNM-&." };
static char g_folder_dir[1024];                 /* where FOLDERS was */
static char g_bd_target[1024];                  /* the row a menu / picker / keyboard is for */
static int  g_bd_target_dir, g_bd_pl = -1;
static const char *TAB_NAMES[5] = { "FOLDERS", "FAVORITES", "PLAYLISTS", "PREPARE", "HISTORY" };
enum { MA_LOAD_A = 1, MA_LOAD_B, MA_FAV, MA_ADDPL, MA_PREP, MA_GRID, MA_SEARCH, MA_CLEAR_SEARCH, MA_SORT, MA_COLS,
       MA_REMOVE, MA_MOVE, MA_OPEN, MA_RENAME, MA_PL_UP, MA_PL_DOWN, MA_DUP, MA_EXPORT, MA_DELETE, MA_NEWPL,
       MA_CLEARPREP, MA_AUTOREMOVE, MA_HIST_SAVE, MA_ADDALL_PREP, MA_KEEP, MA_CONFIRM,
       MA_PICK_NEW = 90, MA_PICK_PREP = 91, MA_PICK = 100, MA_SORTPICK = 400, MA_COL = 500 };
enum { KP_NEWPL = 1, KP_RENAME, KP_SEARCH, KP_RECBASE, KP_RECDIR };
/* the text box is open: over BROWSE, or over Settings (names for recordings) */
static int keys_open(void) { return g_bd.open == BD_KEYS && (g_ui.browser || g_ui.settings); }
enum { CF_DELETE = 1, CF_CLEARPREP };

static int is_virtual(const char *p) { return !strncmp(p, "@d4a/", 5); }
static int is_xml_path(const char *p) { size_t l = strlen(p); return l > 4 && !strcasecmp(p + l - 4, ".xml"); }
static LibEntry *cur_row(void) { return g_lib.n > 0 && g_ui.sel >= 0 && g_ui.sel < g_lib.n ? &g_lib.e[g_ui.sel] : NULL; }
static int tab_of_view(void) {
    switch (library_view()) {
    case VIEW_FAV: return 1;
    case VIEW_PLS: case VIEW_PL: return 2;
    case VIEW_PREP: return 3;
    case VIEW_HIST: return 4;
    }
    return g_ui.fav_base[0] ? 1 : 0;
}

static void browse_to(const char *dir, const char *select_path);
static void browser_tab(int t);
/* open the same view again (lists changed), keeping a row under the cursor */
static void reopen_keep(const char *path) {
    char r[1024], p[1024]; snprintf(r, sizeof r, "%s", g_lib.root); snprintf(p, sizeof p, "%s", path ? path : "");
    browse_to(r, p[0] ? p : NULL);
}
static void open_keyboard(int purpose, const char *text);
static void load_to(int k) {
    int reference=g_set.single==1 && k==1;
    if (layout_single_deck()) k = 0;
    if (g_lib.n == 0) return;
    if (g_lib.e[g_ui.sel].kind != LIB_TRACK) {         /* a folder (or a list): open it */
        char p[1024]; snprintf(p, sizeof p, "%s", g_lib.e[g_ui.sel].path);
        if (!strcmp(p, VROOT_NEW)) { g_bd_target[0] = 0; open_keyboard(KP_NEWPL, NULL); return; }
        if (library_view() == VIEW_FAV && !is_virtual(p)) snprintf(g_ui.fav_base, sizeof g_ui.fav_base, "%s", p);
        browse_to(p, NULL); return;
    }
    if (reference) {
        guide_select(g_lib.e[g_ui.sel].path,g_lib.e[g_ui.sel].title);
        g_ui.browser=0; return;
    }
    Deck *d = &g_eng.deck[k];
    if (d->playing) { ui_toast("DECK %c is playing -- pause it to load", 'A' + k); return; }
    LibEntry *e = &g_lib.e[g_ui.sel];
    Track *t = track_load(e->path, g_eng.rate, g_cache, 1);
    deck_load(d, t);
    g_pending_cue[k] = 1;
    g_ui.browser = 0;
    ui_toast("DECK %c: %s", 'A' + k, e->title);
}
/* A one-deck client has a copy of the track it LOADed on the host, for its own
 * headphones. It follows the host's deck, whoever moves that. It never plays
 * when the host's deck holds another track. */
static unsigned g_copy_serial, g_copy_track;    /* the LOAD it came from, and which Track it is */
static int cue_copy_loaded(void) { const Track *t=g_eng.deck[assigned_deck_b()].track; return g_copy_serial && t && t->serial==g_copy_track; }
static int cue_copy_current(void) { return cue_copy_loaded() && g_copy_serial==link_remote_copy_serial() && link_remote_copy_state()==1; }
/* Edits made on the copy, until the host's state shows them. */
static struct { unsigned serial; int grid; double bpm, first; unsigned cues; double hot[8]; int tries; double next; } g_edit;
static void edit_pending(void) {
    if (g_edit.serial!=g_copy_serial) { memset(&g_edit,0,sizeof g_edit); g_edit.serial=g_copy_serial; }
    g_edit.tries=0; g_edit.next=0; link_remote_edit_new();
}
void client_edit_grid(double bpm,double downbeat) { edit_pending(); g_edit.grid=1; g_edit.bpm=bpm; g_edit.first=downbeat; }
void client_edit_hotcue(int slot,double seconds) { edit_pending(); g_edit.cues|=1u<<slot; g_edit.hot[slot]=seconds; }
static void send_edits(const Deck *host) {
    if (!g_edit.grid && !g_edit.cues) return;
    double now=now_seconds();
    if (g_edit.serial!=link_remote_copy_serial() || !link_remote_copy_state() || (g_edit.tries>=6 && now>=g_edit.next)) {
        g_edit.grid=g_edit.cues=0; ui_toast("NOT SAVED: THE HOST DID NOT TAKE THE EDIT"); return;
    }
    if (link_remote_copy_state()<0 || !host->track) return;                   /* it may be back in a moment */
    double bar=240/g_edit.bpm, off=g_edit.grid?host->track->first_beat-host->track->bar_phase*60/g_edit.bpm-g_edit.first:0;
    /* An older state may look the same by chance: set, deleted, set again. */
    int answered=link_remote_edit_answered();
    if (answered && g_edit.grid && fabs(host->track->bpm-g_edit.bpm)<.002 && fabs(off-bar*round(off/bar))<.002) g_edit.grid=0;
    for (int i=0;i<8;i++) if (answered && g_edit.cues>>i&1) {
        int set=host->cues.mask>>i&1;
        if (g_edit.hot[i]<0?!set:set && fabs(host->cues.hot[i]-g_edit.hot[i])<.002) g_edit.cues&=~(1u<<i);
    }
    if (now<g_edit.next) return;
    if (g_edit.grid) { link_remote_edit(LINK_CMD_EDIT_BPM,g_edit.bpm); link_remote_edit(LINK_CMD_EDIT_FIRST,g_edit.first); }
    for (int i=0;i<8;i++) if (g_edit.cues>>i&1) link_remote_edit(LINK_CMD_EDIT_HOT+i,g_edit.hot[i]);
    g_edit.tries++; g_edit.next=now+.5;
}
/* The host's grid and hot cues, until this device has edits of its own. */
static void copy_takes_marks(Deck *d,const Deck *host) {
    Track *t=d->track; const Track *h=host->track;
    if (!g_edit.cues) { d->cues.mask=host->cues.mask; memcpy(d->cues.hot,host->cues.hot,sizeof d->cues.hot); if (local_grid_preview) g_ed.cues=d->cues; }
    if (g_edit.grid || (local_grid_preview && g_ed.user_grid) || !atomic_load(&t->analysed) || h->bpm<=0) return;
    if (t->bpm!=h->bpm || t->first_beat!=h->first_beat || t->bar_phase!=h->bar_phase) editor_set_grid(t,h->bpm,h->first_beat,h->bar_phase);
}
static void cue_copy_tick(void) {
    int side=assigned_deck_b(), dk=-1; Deck *d=&g_eng.deck[side];
    send_edits(&remote_decks[side]);
    char path[1200];
    if (remote_copy_take(path,sizeof path,&dk) && dk==side) {
        Track *t=track_load(path,g_eng.rate,g_cache,1);
        if (t) {
            /* This device's knobs are the host's: a deck_load() that sets the
             * GAIN here would change it there. */
            float trim=d->trim_db;
            deck_load(d,t); d->trim_db=trim;
            g_copy_serial=link_remote_copy_serial(); g_copy_track=t->serial;
            ui_toast("CUE COPY: %s",remote_decks[side].track?remote_decks[side].track->title:path);
        }
    }
    if (!cue_copy_loaded()) return;
    double seconds, late;
    if (cue_copy_current()) {
        if (side) g_eng.pfl[1]=g_eng.pfl[0];     /* the host's cue button for this deck, as on the screen */
        if (link_remote_sample(side,&seconds,&late)) {
            deck_follow(d,&remote_decks[side],seconds,late);
            copy_takes_marks(d,&remote_decks[side]);
        }
    } else if (!link_connected()) {
        /* Without a host only the two-device layout has PLAY for the copy. */
        if (d->follow) deck_follow_stop(d,g_set.single==2);
    } else if (link_remote_copy_state()>=0 && (d->follow || d->playing)) deck_follow_stop(d,0);
}
static void service_remote_library_request(void) {
    /* Not a client any more, or of the other deck: a deck that still followed
     * a host would be silent on the master and deaf to its controls. */
    for (int k=0;k<2;k++)
        if (g_eng.deck[k].follow && !(remote_library_client() && layout_single_multiplayer() && k==assigned_deck_b())) deck_follow_stop(&g_eng.deck[k],0);
    if (g_set.sharing != 3) return;
    if (remote_library_client()) { cue_copy_tick(); return; }
    /* tab changes are now handled directly in receive_controls via
     * client_lib_tab, so link_take_tab_request is no longer polled here. */
    int ix=link_remote_library_take_request(); if (ix<0) return;
    int owner=link_remote_library_request_client();
    if (owner<0 || owner>1) return;
    if(ix>=client_lib_count(owner)) return;
    const RemoteLibEntry *re=client_lib_entry(owner,ix);
    const char *path=client_lib_path(owner,ix);
    if(!re || !path) return;
    if(re->kind!=LIB_TRACK) {
        if (!strcmp(path, VROOT_NEW)) return;           /* making a playlist needs the host's keyboard */
        client_lib_navigate(owner,path);
        return;
    }
    /* load the requested track onto the target deck */
    int dk=link_remote_library_request_deck();
    Deck *d=&g_eng.deck[dk];
    if (d->playing) return;
    Track *t=track_load(path,g_eng.rate,g_cache,1);
    if (t) {
        deck_load(d,t);
        g_pending_cue[dk]=1;
        char title[96]; snprintf(title,sizeof title,"%.95s",re->title);
        ui_toast("DECK %c: %s",'A'+dk,title);
    }
}
const char *od2_music_dir(void) { return g_music; }
const char *od2_music_home(void) {
    static char d[1024];
    const char *e = getenv("OD2_MUSIC");
    if (!d[0]) { if (e && *e) snprintf(d, sizeof d, "%s", e); else if (!g_desktop) snprintf(d, sizeof d, "/roms/music"); else plat_music_dir(d, sizeof d); }
    return d;
}
void remote_grid_open(const char *path) {
    if (!serves_library() || !path) return;
    editor_open(path,g_cache);
    g_ed.remote=1;
}

static int list_view(void) { int v = library_view(); return v == VIEW_PL || v == VIEW_PREP || v == VIEW_HIST; }

/* re-sort the folder, keeping the highlighted entry under the cursor */
static void browser_sort(int mode) {
    char keep[1024] = "";
    if (g_lib.n > 0 && g_ui.sel >= 0 && g_ui.sel < g_lib.n) snprintf(keep, sizeof keep, "%s", g_lib.e[g_ui.sel].path);
    g_set.sort = mode;
    library_sort(mode);
    for (int i = 0; i < g_lib.n; i++) if (!strcmp(g_lib.e[i].path, keep)) { g_ui.sel = i; break; }
}
/* inside a playlist / PREPARE / HISTORY: 0 = the list's own order */
static void browser_sort_list(int ls) {
    LibEntry *e = cur_row();
    char keep[1024] = ""; if (e) snprintf(keep, sizeof keep, "%s", e->path);
    g_set.list_sort = ls;
    if (!ls) { reopen_keep(keep); return; }
    library_sort(ls - 1);
    for (int i = 0; i < g_lib.n; i++) if (!strcmp(g_lib.e[i].path, keep)) { g_ui.sel = i; break; }
}
static const char *sort_label(void) {
    if (list_view()) return g_set.list_sort ? SORT_NAMES[g_set.list_sort - 1] : "LIST ORDER";
    if (library_view() == VIEW_PLS) return "YOUR ORDER";
    return SORT_NAMES[g_set.sort];
}

/* sorts by analysis results (BPM, length) settle once the folder is analysed */
static void browser_resort_when_analysed(void) {
    static int was_done = 1;
    int done = atomic_load(&g_lib.done);
    if (done && !was_done && !g_lib_filter[0] && g_bd.move < 0) {
        int m = list_view() ? g_set.list_sort - 1 : library_view() == VIEW_PLS ? -1 : g_set.sort;
        if (m == SORT_BPM || m == SORT_BPM_DESC || m == SORT_LENGTH) { if (list_view()) browser_sort_list(g_set.list_sort); else browser_sort(m); }
    }
    was_done = done;
}

static void browser_tab(int t) {
    t = (t + 5) % 5;
    g_ui.fav_base[0] = 0;
    g_bd.open = BD_NONE; g_bd.move = -1;
    static const char *R[5] = { NULL, VROOT_FAV, VROOT_PLS, VROOT_PREP, VROOT_HIST };
    if (t == 0) browse_to(g_folder_dir[0] ? g_folder_dir : g_music, NULL);
    else browse_to(R[t], NULL);
    g_ui.tab = t;
}

/* SEL + LEFT / RIGHT: the previous / next group of rows -- a first letter, or
 * 5 BPM when sorted by BPM, or a Camelot number when sorted by key */
static int jump_group(int i, int mode) {
    const LibEntry *e = &g_lib.e[i];
    if (e->kind != LIB_TRACK) return -1000 - e->kind;
    if (mode == SORT_BPM || mode == SORT_BPM_DESC) return e->state == 1 ? (int)(e->bpm / 5) : 9999;
    if (mode == SORT_KEY) { int k = key_resolve(e->key, e->key_det); return k < 0 ? 999 : key_camelot(k); }
    const char *s = mode == SORT_ARTIST ? e->artist : mode == SORT_NAME ? e->rel : e->title;
    unsigned char c = (unsigned char)s[0];
    return c >= 'a' && c <= 'z' ? c - 32 : c;
}
static void browser_jump(int dir) {
    if (g_lib.n < 2) return;
    int mode = list_view() ? g_set.list_sort - 1 : g_set.sort;
    if (mode < 0 || mode == SORT_LENGTH || mode == SORT_UNPLAYED) mode = SORT_TITLE;
    int i = g_ui.sel, g = jump_group(i, mode);
    if (dir > 0) { while (i < g_lib.n - 1 && jump_group(i, mode) == g) i++; }
    else if (i > 0) {
        i--; int t = jump_group(i, mode);
        if (t == g) { while (i > 0 && jump_group(i, mode) == g) i--; t = jump_group(i, mode); }
        while (i > 0 && jump_group(i - 1, mode) == t) i--;
    }
    g_ui.sel = i;
    const LibEntry *e = &g_lib.e[i];
    if (e->kind == LIB_TRACK) {
        if ((mode == SORT_BPM || mode == SORT_BPM_DESC) && e->state == 1) ui_toast("%d BPM", (int)(e->bpm / 5) * 5);
        else if (mode == SORT_KEY) { char kb[48]; key_label(e->key, e->key_det, kb, sizeof kb); ui_toast("%s", kb[0] ? kb : "NO KEY"); }
        else { int c = jump_group(i, mode); if (c > 32 && c < 127) ui_toast("%c", c); }
    }
}

static void browser_fav(void) {
    LibEntry *e = cur_row();
    if (!e || e->kind == LIB_UP || is_virtual(e->path) || is_xml_path(e->path)) { ui_toast("FOLDERS AND TRACKS CAN BE FAVORITES"); return; }
    int on = fav_toggle(e->path, e->kind == LIB_DIR);
    ui_toast(on ? "FAVORITE: %s" : "NOT A FAVORITE ANY MORE: %s", e->title[0] ? e->title : e->rel);
}
static void browser_prepare(void) {
    LibEntry *e = cur_row();
    if (!e || e->kind != LIB_TRACK) { ui_toast("PICK A TRACK TO ADD TO PREPARE"); return; }
    int r = list_add(PREP_LIST, e->path);
    ui_toast(r > 0 ? "ADDED TO PREPARE" : r == 0 ? "ALREADY IN PREPARE" : "COULD NOT SAVE PREPARE");
}
static void browser_remove(void) {
    LibEntry *e = cur_row();
    int v = library_view();
    if (!e || e->kind == LIB_UP || (e->kind != LIB_TRACK && v != VIEW_FAV)) return;
    if (v == VIEW_PL || v == VIEW_PREP) {
        const char *l = library_list_name();
        if (list_remove(l, e->path)) { ui_toast("REMOVED FROM %s", v == VIEW_PREP ? "PREPARE" : l); library_remove_row(g_ui.sel); }
    } else if (v == VIEW_FAV) {
        if (fav_is(e->path)) fav_toggle(e->path, e->kind == LIB_DIR);
        ui_toast("REMOVED FROM FAVORITES"); library_remove_row(g_ui.sel);
    } else if (v == VIEW_HIST) ui_toast("HISTORY IS THIS SET'S PLAY ORDER -- SAVE IT AS A PLAYLIST TO EDIT IT");
    else { ui_toast("SEL+X REMOVES FROM PLAYLISTS, PREPARE AND FAVORITES"); return; }
    if (g_ui.sel >= g_lib.n) g_ui.sel = g_lib.n - 1;
}
static const char *row_list_name(const LibEntry *e) {          /* a playlist row in PLAYLISTS */
    if (!e) return NULL;
    if (!strncmp(e->path, VROOT_PL, strlen(VROOT_PL))) return e->path + strlen(VROOT_PL);
    if (!strcmp(e->path, VROOT_PREP)) return PREP_LIST;
    return NULL;
}
static void browser_export(void) {
    const char *l = library_list_name();
    if (!l && library_view() == VIEW_PLS) l = row_list_name(cur_row());
    if (!l) l = PREP_LIST;
    if (playlist_export(l)) ui_toast("EXPORTED %s: JSON + REKORDBOX XML (data/playlists)", strcmp(l, PREP_LIST) ? l : "PREPARE");
    else ui_toast("EXPORT FAILED");
}

/* ---- dialogs ---- */
static void bd_clear(const char *title, const char *sub) {
    memset(g_bd.it, 0, sizeof g_bd.it);
    g_bd.n = 0; g_bd.sel = 0; g_bd.scroll = 0;
    snprintf(g_bd.title, sizeof g_bd.title, "%s", title ? title : "");
    snprintf(g_bd.sub, sizeof g_bd.sub, "%s", sub ? sub : "");
}
static void bd_add(const char *label, const char *hint, int act, int flag) {
    if (g_bd.n >= (int)(sizeof g_bd.it / sizeof g_bd.it[0])) return;
    BdItem *it = &g_bd.it[g_bd.n++];
    snprintf(it->label, sizeof it->label, "%s", label); snprintf(it->hint, sizeof it->hint, "%s", hint ? hint : "");
    it->act = act; it->flag = flag;
}
static void bd_close(void) { g_bd.open = BD_NONE; }

static void open_keyboard(int purpose, const char *text) {
    g_bd.open = BD_KEYS; g_bd.purpose = purpose; g_bd.kr = 1; g_bd.kc = 0;
    g_bd.file = purpose == KP_RECBASE ? 1 : purpose == KP_RECDIR ? 2 : 0; g_bd.small = 0;
    if (text) snprintf(g_bd.text, sizeof g_bd.text, "%s", text);
    else {
        time_t now = time(NULL); struct tm *tm = localtime(&now);
        char d[32]; strftime(d, sizeof d, "%d %b", tm);
        for (char *c = d; *c; c++) if (*c >= 'a' && *c <= 'z') *c -= 32;
        snprintf(g_bd.text, sizeof g_bd.text, "SET %s", d[0] == '0' ? d + 1 : d);
    }
    snprintf(g_bd.title, sizeof g_bd.title, "%s", purpose == KP_RECBASE ? "BASE FILENAME" : purpose == KP_RECDIR ? "NEW FOLDER" : purpose == KP_SEARCH ? "SEARCH THIS LIST" : purpose == KP_RENAME ? "RENAME PLAYLIST" : "NEW PLAYLIST");
}
void rec_name_keyboard(void) { open_keyboard(KP_RECBASE, g_set.rec_base); }
void rec_folder_keyboard(void) { open_keyboard(KP_RECDIR, ""); }
char bd_key(int r, int c) {                               /* file names: _ ( ) in place of & ' . , and small letters */
    char k = BD_KEYMAP[r][c];
    if (!g_bd.file) return k;
    if (k == '&') return '_';
    if (k == '\'') return '(';
    if (k == '.') return ')';
    return g_bd.small && k >= 'A' && k <= 'Z' ? (char)(k + 32) : k;
}
/* R1: ready-made names, one after the other */
static void keyboard_suggest(void) {
    static const char *const S[] = { "REC-", "LIVE", "MIX", "PRACTICE" };
    int n = (int)(sizeof S / sizeof S[0]), i = 0;
    while (i < n && strcmp(S[i], g_bd.text)) i++;
    snprintf(g_bd.text, sizeof g_bd.text, "%s", S[i < n ? (i + 1) % n : 0]);
}
static void open_picker(void) {
    LibEntry *e = cur_row();
    if (!e || (e->kind != LIB_TRACK && (e->kind != LIB_DIR || is_virtual(e->path) || is_xml_path(e->path)))) { ui_toast("PICK A TRACK OR A FOLDER TO ADD"); return; }
    snprintf(g_bd_target, sizeof g_bd_target, "%s", e->path); g_bd_target_dir = e->kind == LIB_DIR;
    char t[160]; snprintf(t, sizeof t, "ADD %s%.80s TO", g_bd_target_dir ? "ALL OF " : "", e->title[0] ? e->title : e->rel);
    bd_clear(t, g_bd_target_dir ? "every track in the folder (not its sub-folders)" : NULL);
    bd_add("+ NEW PLAYLIST", NULL, MA_PICK_NEW, BDF_GOOD);
    for (int i = 0; i < plist_count(); i++) {
        bd_add(plist_name(i), NULL, MA_PICK + i, !g_bd_target_dir && list_contains(plist_name(i), e->path) ? BDF_CHECK : 0);
        if (!strcmp(plist_name(i), plist_last())) g_bd.sel = g_bd.n - 1;
    }
    bd_add("PREPARE", NULL, MA_PICK_PREP, !g_bd_target_dir && list_contains(PREP_LIST, e->path) ? BDF_CHECK : 0);
    g_bd.open = BD_PICK;
}
static void open_cols(void) {
    static const char *N[NBCOLS] = { "ARTIST", "BPM", "KEY", "TIME (LENGTH)", "ALBUM", "GENRE", "LOUDNESS (LUFS)", "TAGS (STEMS, GRID)", "FILE NAME" };
    bd_clear("COLUMNS", "LEFT / RIGHT turns a column on or off");
    bd_add("TITLE  (always)", NULL, 0, BDF_OFF);
    for (int i = 0; i < NBCOLS; i++) bd_add(N[i], NULL, MA_COL + i, BDF_ONOFF | (g_set.bcols & (1 << i) ? BDF_ON : 0));
    g_bd.sel = 1;
    g_bd.open = BD_COLS;
}
static void open_sort(void) {
    bd_clear("SORT", list_view() ? "LIST ORDER is the playlist's own order" : NULL);
    if (list_view()) bd_add("LIST ORDER", NULL, MA_SORTPICK, g_set.list_sort == 0 ? BDF_CHECK : 0);
    for (int i = 0; i < NSORT; i++) {
        int on = list_view() ? g_set.list_sort == i + 1 : g_set.sort == i;
        bd_add(SORT_NAMES[i], NULL, MA_SORTPICK + 1 + i, on ? BDF_CHECK : 0);
        if (on) g_bd.sel = g_bd.n - 1;
    }
    g_bd.open = BD_SORT;
}
static void open_confirm(int purpose, const char *title, const char *sub, const char *yes) {
    bd_clear(title, sub);
    bd_add("KEEP IT", NULL, MA_KEEP, 0);
    bd_add(yes, NULL, MA_CONFIRM, BDF_DANGER);
    g_bd.purpose = purpose; g_bd.open = BD_CONFIRM;
}
static void open_menu(void) {
    LibEntry *e = cur_row();
    int v = library_view();
    char sub[160] = "";
    if (e) {
        snprintf(g_bd_target, sizeof g_bd_target, "%s", e->path); g_bd_target_dir = e->kind == LIB_DIR;
        if (e->kind == LIB_TRACK) {
            char kb[48]; key_label(e->key, e->key_det, kb, sizeof kb);
            if (e->state == 1) snprintf(sub, sizeof sub, "%.60s  \xC2\xB7  %.2f  %s", e->artist, e->bpm, kb);
            else snprintf(sub, sizeof sub, "%.100s", e->artist);
        } else snprintf(sub, sizeof sub, "%.140s", e->artist);
    }
    bd_clear(e ? (e->title[0] ? e->title : e->rel) : "BROWSER", sub);
    int single = layout_single_deck();
    if (e && e->kind == LIB_TRACK) {
        if (single) bd_add("LOAD", BNAME[B_Y], MA_LOAD_A, 0);
        else { bd_add("LOAD ON DECK A", BNAME[B_Y], MA_LOAD_A, 0); bd_add("LOAD ON DECK B", BNAME[B_B], MA_LOAD_B, 0); }
        bd_add(fav_is(e->path) ? "REMOVE FROM FAVORITES" : "FAVORITE", "SEL+Y", MA_FAV, 0);
        bd_add("ADD TO PLAYLIST", "SEL+B", MA_ADDPL, BDF_SUB);
        if (v != VIEW_PREP) bd_add("ADD TO PREPARE", "SEL+L2", MA_PREP, 0);
        if (v == VIEW_PL || v == VIEW_PREP) {
            bd_add("MOVE (CHANGE ITS PLACE)", NULL, MA_MOVE, 0);
            bd_add(v == VIEW_PREP ? "REMOVE FROM PREPARE" : "REMOVE FROM THIS PLAYLIST", "SEL+X", MA_REMOVE, 0);
        }
        if (v == VIEW_FAV) bd_add("REMOVE FROM FAVORITES LIST", "SEL+X", MA_REMOVE, 0);
        bd_add("GRID EDITOR", BNAME[B_L2], MA_GRID, 0);
    } else if (e && e->kind == LIB_DIR && v == VIEW_PLS) {
        const char *l = row_list_name(e);
        if (!strcmp(e->path, VROOT_NEW)) bd_add("NEW PLAYLIST", NULL, MA_NEWPL, BDF_GOOD);
        else {
            bd_add("OPEN", BNAME[B_RIGHT], MA_OPEN, 0);
            if (!strcmp(e->path, VROOT_HIST)) bd_add("SAVE AS A PLAYLIST", NULL, MA_HIST_SAVE, 0);
            else if (l && !strcmp(l, PREP_LIST)) {
                bd_add("REMOVE TRACKS ONCE PLAYED", NULL, MA_AUTOREMOVE, BDF_ONOFF | (g_set.prep_autoremove ? BDF_ON : 0));
                bd_add("EXPORT (JSON + REKORDBOX XML)", "SEL+R2", MA_EXPORT, 0);
                bd_add("CLEAR PREPARE", NULL, MA_CLEARPREP, BDF_DANGER);
            } else if (l) {
                g_bd_pl = plist_find(l);
                bd_add("RENAME", NULL, MA_RENAME, 0);
                bd_add("MOVE UP IN THE LIST", NULL, MA_PL_UP, 0);
                bd_add("MOVE DOWN IN THE LIST", NULL, MA_PL_DOWN, 0);
                bd_add("DUPLICATE", NULL, MA_DUP, 0);
                bd_add("EXPORT (JSON + REKORDBOX XML)", "SEL+R2", MA_EXPORT, 0);
                bd_add("DELETE", NULL, MA_DELETE, BDF_DANGER);
            }
        }
        bd_add("NEW PLAYLIST", NULL, MA_NEWPL, 0);
    } else if (e && e->kind == LIB_DIR && !is_virtual(e->path) && !is_xml_path(e->path)) {
        bd_add("OPEN", BNAME[B_RIGHT], MA_OPEN, 0);
        bd_add(fav_is(e->path) ? "REMOVE FROM FAVORITES" : "FAVORITE FOLDER", "SEL+Y", MA_FAV, 0);
        bd_add("ADD ALL ITS TRACKS TO A PLAYLIST", "SEL+B", MA_ADDPL, BDF_SUB);
        bd_add("ADD ALL ITS TRACKS TO PREPARE", NULL, MA_ADDALL_PREP, 0);
        if (v == VIEW_FAV) bd_add("REMOVE FROM FAVORITES LIST", "SEL+X", MA_REMOVE, 0);
    } else if (e && e->kind == LIB_DIR) bd_add("OPEN", BNAME[B_RIGHT], MA_OPEN, 0);
    if (v == VIEW_PREP) {
        bd_add("REMOVE TRACKS ONCE PLAYED", NULL, MA_AUTOREMOVE, BDF_ONOFF | (g_set.prep_autoremove ? BDF_ON : 0));
        bd_add("CLEAR PREPARE", NULL, MA_CLEARPREP, BDF_DANGER);
    }
    if (v == VIEW_HIST) bd_add("SAVE HISTORY AS A PLAYLIST", NULL, MA_HIST_SAVE, 0);
    if (v != VIEW_PLS) {
        if (g_lib_filter[0]) bd_add("CLEAR THE SEARCH", NULL, MA_CLEAR_SEARCH, 0);
        bd_add("SEARCH THIS LIST", g_desktop ? "/" : NULL, MA_SEARCH, BDF_SUB);
        bd_add("SORT", "SEL+UP/DOWN", MA_SORT, BDF_SUB);
    }
    bd_add("COLUMNS", NULL, MA_COLS, BDF_SUB);
    g_bd.open = BD_MENU;
}

static void add_target_to(const char *list) {
    const char *shown = strcmp(list, PREP_LIST) ? list : "PREPARE";
    if (g_bd_target_dir) {
        char **p; int n = library_folder_tracks(g_bd_target, &p), added = 0;
        for (int i = 0; i < n; i++) if (list_add(list, p[i]) > 0) added++;
        list_free(p, n);
        ui_toast("%d TRACK%s ADDED TO %s", added, added == 1 ? "" : "S", shown);
    } else {
        int r = list_add(list, g_bd_target);
        ui_toast(r > 0 ? "ADDED TO %s" : r == 0 ? "ALREADY IN %s" : "COULD NOT SAVE %s", shown);
    }
}
static void history_to_playlist(void) {
    char name[64];
    if (plist_create(NULL, name, sizeof name) < 0) { ui_toast("COULD NOT MAKE A PLAYLIST"); return; }
    open_keyboard(KP_NEWPL, NULL);                     /* only for its dated name */
    g_bd.open = BD_NONE;
    if (!plist_rename(plist_find(name), g_bd.text)) snprintf(g_bd.text, sizeof g_bd.text, "%s", name);
    else snprintf(name, sizeof name, "%s", g_bd.text);
    /* HISTORY's rows are the played tracks in order */
    char **p = calloc((size_t)(g_lib.n + 1), sizeof *p); int c = 0;
    if (library_view() == VIEW_HIST) for (int i = 0; i < g_lib.n; i++) if (g_lib.e[i].kind == LIB_TRACK) p[c++] = g_lib.e[i].path;
    list_write(name, p, c);
    free(p);
    ui_toast("HISTORY SAVED AS PLAYLIST %s (%d TRACKS)", name, c);
}

static void start_move(void) {
    LibEntry *e = cur_row();
    int v = library_view();
    if (!e || e->kind != LIB_TRACK || (v != VIEW_PL && v != VIEW_PREP)) return;
    if (g_lib_filter[0]) { ui_toast("CLEAR THE SEARCH FIRST"); return; }
    char keep[1024]; snprintf(keep, sizeof keep, "%s", e->path);
    if (g_set.list_sort) { g_set.list_sort = 0; settings_save(); reopen_keep(keep); ui_toast("BACK IN LIST ORDER TO MOVE"); }
    g_bd.move = g_ui.sel; snprintf(g_bd.move_path, sizeof g_bd.move_path, "%s", keep);
}
static void move_by(int d) {
    int step = d > 0 ? 1 : -1, first = g_lib.n && g_lib.e[0].kind == LIB_UP ? 1 : 0;
    for (int k = 0; k != d; k += step) {
        int j = g_bd.move + step;
        if (j < first || j >= g_lib.n) break;
        library_swap_rows(g_bd.move, j); g_bd.move = j;
    }
    g_ui.sel = g_bd.move;
}
static void move_press(int b) {
    switch (b) {
    case B_UP: move_by(-1); break;
    case B_DOWN: move_by(1); break;
    case B_L1: move_by(-10); break;
    case B_R1: move_by(10); break;
    case B_A: case B_START: {
        const char *l = library_list_name();
        char **p = calloc((size_t)g_lib.n + 1, sizeof *p); int c = 0;
        for (int i = 0; i < g_lib.n; i++) if (g_lib.e[i].kind == LIB_TRACK) p[c++] = g_lib.e[i].path;
        int ok = l && list_write(l, p, c);
        free(p);
        g_bd.move = -1;
        ui_toast(ok ? "NEW ORDER SAVED" : "COULD NOT SAVE THE LIST");
        break;
    }
    case B_B: g_bd.move = -1; reopen_keep(g_bd.move_path); ui_toast("MOVE CANCELLED"); break;
    }
}

static void run_act(int act) {
    LibEntry *e = cur_row();
    if (act >= MA_COL && act < MA_COL + NBCOLS) {
        g_set.bcols ^= 1 << (act - MA_COL);
        for (int i = 0; i < g_bd.n; i++) if (g_bd.it[i].act == act) g_bd.it[i].flag ^= BDF_ON;
        return;                                        /* stays open */
    }
    if (act >= MA_SORTPICK && act <= MA_SORTPICK + NSORT) {
        int k = act - MA_SORTPICK;
        bd_close();
        if (list_view()) browser_sort_list(k); else if (k > 0) browser_sort(k - 1);
        settings_save();
        ui_toast("SORT: %s", sort_label());
        return;
    }
    if (act >= MA_PICK && act < MA_PICK + plist_count()) { bd_close(); add_target_to(plist_name(act - MA_PICK)); return; }
    bd_close();
    switch (act) {
    case MA_PICK_NEW: open_keyboard(KP_NEWPL, NULL); break;
    case MA_PICK_PREP: add_target_to(PREP_LIST); break;
    case MA_LOAD_A: load_to(0); break;
    case MA_LOAD_B: load_to(1); break;
    case MA_FAV: browser_fav(); break;
    case MA_ADDPL: open_picker(); break;
    case MA_PREP: browser_prepare(); break;
    case MA_ADDALL_PREP: if (e) { snprintf(g_bd_target, sizeof g_bd_target, "%s", e->path); g_bd_target_dir = 1; add_target_to(PREP_LIST); } break;
    case MA_GRID: if (e && e->kind == LIB_TRACK) editor_open(e->path, g_cache); break;
    case MA_SEARCH: open_keyboard(KP_SEARCH, g_lib_filter); break;
    case MA_CLEAR_SEARCH: reopen_keep(e ? e->path : NULL); break;
    case MA_SORT: open_sort(); break;
    case MA_COLS: open_cols(); break;
    case MA_REMOVE: browser_remove(); break;
    case MA_MOVE: start_move(); break;
    case MA_OPEN: load_to(0); break;
    case MA_NEWPL: g_bd_target[0] = 0; open_keyboard(KP_NEWPL, NULL); break;
    case MA_RENAME: if (g_bd_pl >= 0) open_keyboard(KP_RENAME, plist_name(g_bd_pl)); break;
    case MA_PL_UP: case MA_PL_DOWN:
        if (g_bd_pl >= 0) {
            char keep[1024]; snprintf(keep, sizeof keep, "%s", e ? e->path : "");
            plist_move(g_bd_pl, act == MA_PL_UP ? -1 : 1); reopen_keep(keep);
        }
        break;
    case MA_DUP: {
        int k = plist_duplicate(g_bd_pl);
        if (k >= 0) { char p[1024]; snprintf(p, sizeof p, "%s%s", VROOT_PL, plist_name(k)); reopen_keep(p); ui_toast("COPY MADE: %s", plist_name(k)); }
        break;
    }
    case MA_EXPORT: browser_export(); break;
    case MA_DELETE:
        if (g_bd_pl >= 0) {
            char t[160], s[160]; int n = list_count(plist_name(g_bd_pl));
            snprintf(t, sizeof t, "DELETE \"%.60s\"?", plist_name(g_bd_pl));
            snprintf(s, sizeof s, "%d track%s. The music files are not touched.", n, n == 1 ? "" : "s");
            open_confirm(CF_DELETE, t, s, "DELETE PLAYLIST");
        }
        break;
    case MA_CLEARPREP: {
        char s[80]; int n = list_count(PREP_LIST);
        snprintf(s, sizeof s, "%d track%s. The music files are not touched.", n, n == 1 ? "" : "s");
        open_confirm(CF_CLEARPREP, "CLEAR PREPARE?", s, "CLEAR PREPARE");
        break;
    }
    case MA_AUTOREMOVE:
        g_set.prep_autoremove = !g_set.prep_autoremove; settings_save();
        ui_toast(g_set.prep_autoremove ? "PREPARE: PLAYED TRACKS LEAVE IT" : "PREPARE: PLAYED TRACKS STAY");
        break;
    case MA_HIST_SAVE: if (library_view() != VIEW_HIST) browse_to(VROOT_HIST, NULL); history_to_playlist(); break;
    case MA_CONFIRM:
        if (g_bd.purpose == CF_DELETE && g_bd_pl >= 0) {
            char nm[64]; snprintf(nm, sizeof nm, "%s", plist_name(g_bd_pl));
            if (plist_delete(g_bd_pl)) { ui_toast("PLAYLIST %s DELETED", nm); reopen_keep(NULL); }
            g_bd_pl = -1;
        } else if (g_bd.purpose == CF_CLEARPREP) {
            list_write(PREP_LIST, NULL, 0); ui_toast("PREPARE CLEARED");
            if (library_view() == VIEW_PREP || library_view() == VIEW_PLS) reopen_keep(NULL);
        }
        break;
    }
}

static void keyboard_done(void) {
    bd_close();
    char t[64]; snprintf(t, sizeof t, "%s", g_bd.text);
    if (g_bd.purpose == KP_RECDIR) recdir_make(t);
    else if (g_bd.purpose == KP_RECBASE) { rec_clean_name(t, g_set.rec_base, sizeof g_set.rec_base, "REC-"); settings_save(); }
    else if (g_bd.purpose == KP_SEARCH) {
        char keep[1024] = ""; LibEntry *e = cur_row(); if (e) snprintf(keep, sizeof keep, "%s", e->path);
        if (g_lib_filter[0]) reopen_keep(keep);       /* a new search starts from the whole list */
        if (!t[0]) return;
        library_filter(t);
        g_ui.sel = g_lib.n > 1 && g_lib.e[0].kind == LIB_UP ? 1 : 0; g_ui.scroll = 0;
        ui_toast("%d FOUND", g_lib.ntracks + g_lib.ndirs);
    } else if (g_bd.purpose == KP_RENAME) {
        if (plist_rename(g_bd_pl, t)) { char p[1024]; snprintf(p, sizeof p, "%s%s", VROOT_PL, plist_name(g_bd_pl)); reopen_keep(p); ui_toast("RENAMED"); }
        else ui_toast("THAT NAME IS TAKEN OR EMPTY");
    } else {
        char name[64];
        if (plist_create(t, name, sizeof name) < 0) { ui_toast("COULD NOT MAKE THE PLAYLIST"); return; }
        if (g_bd_target[0]) add_target_to(name); else ui_toast("PLAYLIST %s MADE", name);
        g_bd_target[0] = 0;
        if (library_view() == VIEW_PLS) { char p[1024]; snprintf(p, sizeof p, "%s%s", VROOT_PL, name); reopen_keep(p); }
    }
}
static void keyboard_type(const char *s) {
    size_t l = strlen(g_bd.text);
    while (*s && l + 1 < 48) g_bd.text[l++] = *s++;
    g_bd.text[l] = 0;
}
static void keyboard_back(void) {
    size_t l = strlen(g_bd.text);
    while (l && ((unsigned char)g_bd.text[l - 1] & 0xC0) == 0x80) l--;   /* a whole UTF-8 character */
    if (l) l--;
    g_bd.text[l] = 0;
}
/* the key row 4 holds SPACE (columns 0-2), DELETE (3-5), DONE (6-9) */
static void keyboard_press_key(void) {
    if (g_bd.kr < BD_KEYROWS) { char c[2] = { bd_key(g_bd.kr, g_bd.kc), 0 }; keyboard_type(c); }
    else if (g_bd.kc < 3) keyboard_type(" ");
    else if (g_bd.kc < 6) keyboard_back();
    else keyboard_done();
}
static void keyboard_press(int b) {
    switch (b) {
    case B_UP: g_bd.kr = (g_bd.kr + BD_KEYROWS) % (BD_KEYROWS + 1); break;
    case B_DOWN: g_bd.kr = (g_bd.kr + 1) % (BD_KEYROWS + 1); break;
    case B_LEFT: g_bd.kc = (g_bd.kc + BD_KEYCOLS - 1) % BD_KEYCOLS; break;
    case B_RIGHT: g_bd.kc = (g_bd.kc + 1) % BD_KEYCOLS; break;
    case B_A: keyboard_press_key(); break;
    case B_Y: keyboard_type(" "); break;
    case B_X: keyboard_back(); break;
    case B_START: keyboard_done(); break;
    case B_L1: if (g_bd.file) g_bd.small = !g_bd.small; break;
    case B_R1: if (g_bd.file) keyboard_suggest(); break;
    case B_B: bd_close(); g_bd_target[0] = 0; break;
    }
}
static void dlg_press(int b) {
    if (g_bd.open == BD_KEYS) { keyboard_press(b); return; }
    if (g_bd.n <= 0) { bd_close(); return; }
    BdItem *it = &g_bd.it[g_bd.sel];
    switch (b) {
    case B_UP: g_bd.sel = (g_bd.sel + g_bd.n - 1) % g_bd.n; break;
    case B_DOWN: g_bd.sel = (g_bd.sel + 1) % g_bd.n; break;
    case B_L1: g_bd.sel = g_bd.sel > 5 ? g_bd.sel - 5 : 0; break;
    case B_R1: g_bd.sel = g_bd.sel + 5 < g_bd.n ? g_bd.sel + 5 : g_bd.n - 1; break;
    case B_LEFT: case B_RIGHT:
        if (g_bd.open == BD_COLS) { if (!(it->flag & BDF_OFF)) run_act(it->act); }
        else if (b == B_RIGHT && (it->flag & BDF_SUB)) run_act(it->act);
        else if (b == B_LEFT) bd_close();
        break;
    case B_A: if (!(it->flag & BDF_OFF)) run_act(it->act); break;
    case B_B: case B_START:
        if (g_bd.open == BD_COLS) {
            bd_close(); settings_save();
            LibEntry *e = cur_row();
            if ((g_set.bcols & (BC_ALBUM | BC_GENRE)) && !g_lib_filter[0]) reopen_keep(e ? e->path : NULL);   /* read the new tags */
        } else bd_close();
        break;
    }
}

static void browser_press(int b) {
    if (remote_library_client()) {
        int n=link_remote_library_count();
        if (b == B_START) g_ui.browser = 0;
        else if (b == B_R2 && !g_held[B_SELECT]) g_ui.settings = 1;
        else if ((g_fn_held || g_held[B_SELECT]) && (b==B_L1 || b==B_R1))
            link_remote_command(LINK_CMD_TAB,(link_remote_tab()+(b==B_R1?1:4))%5);
        else if (g_held[B_SELECT]) ui_toast("LISTS AND FAVORITES ARE EDITED ON THE HOST");
        else if (b == B_UP) g_ui.sel--;
        else if (b == B_DOWN) g_ui.sel++;
        else if (b == B_L1) g_ui.sel-=ui_browser_rows();
        else if (b == B_R1) g_ui.sel+=ui_browser_rows();
        else if (b == B_L2 && g_ui.sel>=0 && g_ui.sel<n &&
                 link_remote_library_entry(g_ui.sel)->kind==LIB_TRACK) {
            int local_deck=assigned_deck_b();
            if (layout_single_multiplayer() && assigned_deck_b() && g_eng.deck[local_deck].track && cue_copy_current() &&
                !strcmp(link_remote_library_entry(g_ui.sel)->rel,link_remote_copy_rel())) {
                editor_open(g_eng.deck[local_deck].track->path,g_lib.cache);
                local_grid_preview = g_ed.open;
                ui_toast("OPENING LOCAL CUE GRID PREVIEW");
            } else {
                link_remote_command(LINK_CMD_GRID_OPEN,(float)g_ui.sel);
                ui_toast("OPENING HOST GRID EDITOR");
            }
        }
        else if (b==B_LEFT && n && link_remote_library_entry(0)->kind==LIB_UP)
            link_remote_library_request(0,assigned_deck_b());
        else if ((b==B_Y || b==B_B || b==B_RIGHT || b==B_A) && g_ui.sel>=0 && g_ui.sel<n) {
            int deck = layout_double_multiplayer() ? (b==B_B||b==B_A?1:0) : assigned_deck_b();
            int track = link_remote_library_entry(g_ui.sel)->kind==LIB_TRACK;
            /* The host decides: what is known here about its deck is a moment
             * old, and it may have stopped. */
            link_remote_library_request(g_ui.sel, deck);
            ui_toast(track?"LOADING ON HOST":"OPENING FOLDER");
        }
        if (g_ui.sel<0) g_ui.sel=0; if (g_ui.sel>=n && n) g_ui.sel=n-1;
        return;
    }
    if (g_bd.open) { dlg_press(b); return; }
    if (g_bd.move >= 0) { move_press(b); return; }
    if (g_fn_held) {
        if (b == B_L1 || b == B_R1) {
            browser_tab(tab_of_view() + (b == B_R1 ? 1 : -1));
            ui_toast("%s", TAB_NAMES[g_ui.tab]);
            return;
        }
        /* other FN+buttons fall through to plain browser behaviour */
    }
    if (g_held[B_SELECT]) {
        switch (b) {
        case B_UP: case B_DOWN:
            if (library_view() == VIEW_PLS) { ui_toast("PLAYLISTS KEEP YOUR ORDER -- SEL+A TO MOVE ONE"); break; }
            if (list_view()) browser_sort_list((g_set.list_sort + (b == B_DOWN ? 1 : NSORT)) % (NSORT + 1));
            else browser_sort((g_set.sort + (b == B_DOWN ? 1 : NSORT - 1)) % NSORT);
            ui_toast("SORT: %s", sort_label());
            settings_save();
            break;
        case B_L1: case B_R1: browser_tab(tab_of_view() + (b == B_R1 ? 1 : -1)); ui_toast("%s", TAB_NAMES[g_ui.tab]); break;
        case B_LEFT: case B_RIGHT: browser_jump(b == B_RIGHT ? 1 : -1); break;
        case B_Y: browser_fav(); break;
        case B_L2: browser_prepare(); break;
        case B_B: open_picker(); break;
        case B_A: open_menu(); break;
        case B_X: browser_remove(); break;
        case B_R2: browser_export(); break;
        }
        if (g_ui.sel >= g_lib.n) g_ui.sel = g_lib.n - 1;
        if (g_ui.sel < 0) g_ui.sel = 0;
        return;
    }
    switch (b) {
    case B_RIGHT: if (g_lib.n > 0 && g_lib.e[g_ui.sel].kind != LIB_TRACK) load_to(0); break;
    case B_LEFT:
        if (g_ui.fav_base[0] && !strcmp(g_lib.root, g_ui.fav_base)) {      /* back to FAVORITES */
            char from[1024]; snprintf(from, sizeof from, "%s", g_ui.fav_base);
            g_ui.fav_base[0] = 0;
            browse_to(VROOT_FAV, from);
        } else if (g_lib.n > 0 && g_lib.e[0].kind == LIB_UP) {   /* up a folder, keeping the one we came from selected */
            char up[1024], from[1024];
            snprintf(up, sizeof up, "%s", g_lib.e[0].path); snprintf(from, sizeof from, "%s", g_lib.root);
            if (is_xml_path(from) && library_view_of(up) == VIEW_FOLDER && xml_count() && tab_of_view() == 2) { browse_to(VROOT_PLS, from); break; }
            browse_to(up, from);
        } else if (library_view() == VIEW_FOLDER && g_lib_filter[0]) reopen_keep(NULL);
        break;
    case B_UP:    g_ui.sel--; break;
    case B_DOWN:  g_ui.sel++; break;
    case B_L1:    g_ui.sel -= ui_browser_rows(); break;
    case B_R1:    g_ui.sel += ui_browser_rows(); break;
    case B_Y:     load_to(0); break;
    case B_B:     load_to(1); break;
    case B_X:     deck_play(&g_eng.deck[0]); break;
    case B_A:     deck_play(&g_eng.deck[!layout_single_deck()]); break;
    case B_START: g_ui.browser = 0; break;
    case B_R2:    g_ui.settings = 1; break;
    case B_L2:
        if (g_lib.n > 0 && g_lib.e[g_ui.sel].kind == LIB_TRACK) editor_open(g_lib.e[g_ui.sel].path, g_cache);
        break;
    }
    if (g_ui.sel < 0) g_ui.sel = 0;
    if (g_ui.sel >= g_lib.n) g_ui.sel = g_lib.n - 1;
}
/* held D-pad: rows repeat; in a dialog or MOVE the press repeats */
static void browser_repeat(int b) {
    if (!remote_library_client() && (g_bd.open || g_bd.move >= 0)) { browser_press(b); return; }
    g_ui.sel += b == B_UP ? -1 : 1;
}

/* ---- mouse / touch in the browser ---- */
static void browser_click(int x, int y, int button, int clicks) {
    int arg = 0, h = ui_browser_hit(x, y, &arg);
    if (remote_library_client()) {
        int n = link_remote_library_count();
        if (h == HIT_CLOSE) g_ui.browser = 0;
        else if (h == HIT_SETTINGS) g_ui.settings = 1;
        else if (h == HIT_TAB) link_remote_command(LINK_CMD_TAB,arg);
        else if (h == HIT_PAGE) browser_press(arg ? B_R1 : B_L1);
        else if (h == HIT_ROW && arg >= 0 && arg < n) {
            g_ui.sel = arg;
            if (g_touch || clicks >= 2 || link_remote_library_entry(arg)->kind != LIB_TRACK) {
                int deck = x >= SCREEN_W / 2 ? 1 : 0;
                if (!layout_double_multiplayer()) deck = assigned_deck_b();
                const RemoteLibEntry *entry=link_remote_library_entry(arg);
                if (entry->kind==LIB_TRACK && remote_decks[deck].playing) {
                    ui_toast("Pause Deck %c to load",'A'+deck);
                    return;
                }
                if (entry->flags & RL_NEW) { ui_toast("Create playlists on the host"); return; }
                link_remote_library_request(g_ui.sel, deck);
                if (entry->kind==LIB_TRACK) ui_toast("Loading on Deck %c",'A'+deck);
            }
        }
        return;
    }
    if (g_bd.open) {
        if (h == HIT_ITEM && arg >= 0 && arg < g_bd.n) {
            g_bd.sel = arg;
            if (!(g_bd.it[arg].flag & BDF_OFF)) run_act(g_bd.it[arg].act);
        } else if (h == HIT_KEY) { g_bd.kr = arg / 16; g_bd.kc = arg % 16; keyboard_press_key(); }
        else if (h == HIT_KEYACT) { g_bd.kr = BD_KEYROWS; g_bd.kc = arg == 0 ? 0 : arg == 1 ? 3 : 6; keyboard_press_key(); }
        else if (h == HIT_OUTSIDE) dlg_press(B_B);
        return;
    }
    if (g_bd.move >= 0) { if (h == HIT_ROW) move_by(arg - g_bd.move); return; }
    switch (h) {
    case HIT_TAB: browser_tab(arg); break;
    case HIT_CLOSE: g_ui.browser = 0; break;
    case HIT_SETTINGS: g_ui.settings = 1; break;
    case HIT_PAGE: browser_press(arg ? B_R1 : B_L1); break;
    case HIT_SIDE: {
        const char *p = ui_browser_side_path(arg);
        if (!p || !p[0]) break;
        g_ui.fav_base[0] = 0;
        if (!strcmp(p, VROOT_NEW)) { g_bd_target[0] = 0; open_keyboard(KP_NEWPL, NULL); break; }
        if (!strcmp(p, "@d4a/folders")) { browser_tab(0); break; }
        if (!is_virtual(p) && fav_is(p)) {
            char q[1024]; snprintf(q, sizeof q, "%s", p);
            browse_to(q, NULL); snprintf(g_ui.fav_base, sizeof g_ui.fav_base, "%s", q); g_ui.tab = 1;
        } else { char q[1024]; snprintf(q, sizeof q, "%s", p); browse_to(q, NULL); }
        break;
    }
    case HIT_HDR:
        if (button == 3) { open_cols(); break; }
        if (arg == -2) { if (list_view()) browser_sort_list(0); }
        else if (arg >= 0) {
            int m = arg == SORT_BPM && (list_view() ? g_set.list_sort - 1 : g_set.sort) == SORT_BPM ? SORT_BPM_DESC : arg;
            if (list_view()) browser_sort_list(m + 1); else if (library_view() != VIEW_PLS) browser_sort(m);
        }
        settings_save();
        break;
    case HIT_ROW:
        if (arg < 0 || arg >= g_lib.n) break;
        g_ui.sel = arg;
        if (button == 3) open_menu();
        else if (g_touch || clicks >= 2 || g_lib.e[arg].kind != LIB_TRACK) load_to(g_lib.e[arg].kind == LIB_TRACK && x >= SCREEN_W / 2);
        break;
    }
}

/* ---- settings submenus ------------------------------------------------------- */
static void mapping_menu_press(int b) {
    char m[200];
    if (!g_ui.map_wait && (b == B_LEFT || b == B_RIGHT)) {
        mapping_midi_learn(-1);
        mapping_save();
        map_single ^= 1;
        mapping_load(g_data);
        g_ui.map_confirm = 0;
        return;
    }
    int act = g_ui.sub_sel;                          /* row 0 = reset, row k = action k */
    if (g_ui.map_wait) {
        /* layer keys: START alone is assigned when let go; with FN held it is a plain button */
        if (b == B_SELECT || (b == B_START && !g_fn_held)) return;
        g_ui.map_wait = 0;
        mapping_assign_pad(act, g_held[B_SELECT] ? LAYER_SELECT : g_fn_held ? LAYER_FN : g_held[B_START] ? LAYER_START : LAYER_PLAIN, b, m, sizeof m);
        if (m[0]) ui_toast("%s", m);
        return;
    }
    if (mapping_midi_learning() > 0) { mapping_midi_learn(-1); ui_toast("MIDI learn cancelled"); return; }
    switch (b) {
    case B_UP:   g_ui.sub_sel = (g_ui.sub_sel + NACT - 1) % NACT; g_ui.map_confirm = 0; break;
    case B_DOWN: g_ui.sub_sel = (g_ui.sub_sel + 1) % NACT; g_ui.map_confirm = 0; break;
    case B_L1:   g_ui.sub_sel = g_ui.sub_sel - 8 < 0 ? 0 : g_ui.sub_sel - 8; g_ui.map_confirm = 0; break;
    case B_R1:   g_ui.sub_sel = g_ui.sub_sel + 8 >= NACT ? NACT - 1 : g_ui.sub_sel + 8; g_ui.map_confirm = 0; break;
    case B_A:
        if (act == 0) {
            if (!g_ui.map_confirm) { g_ui.map_confirm = 1; ui_toast("Press A again to restore the default mapping"); break; }
            mapping_defaults(); g_ui.map_confirm = 0; ui_toast("DEFAULT MAPPING RESTORED");
        } else if (action_continuous(act)) ui_toast("For a MIDI fader / knob: press X, then move it");
        else { g_ui.map_wait = 1; g_ui.map_wait_until = SDL_GetTicks() + 6000; }
        break;
    case B_X:
        if (act == 0) break;
        if (!mapping_midi_device()) { ui_toast("No MIDI device -- plug one in over USB (OTG)"); break; }
        mapping_midi_learn(act);
        break;
    case B_Y:
        if (act == 0) break;
        mapping_clear(act, m, sizeof m); ui_toast("%s", m[0] ? m : "CLEARED");
        break;
    case B_B: case B_START:
        g_ui.sub = 0; g_ui.map_wait = 0; mapping_midi_learn(-1); mapping_save();
        map_single = !!layout_single_deck();
        mapping_load(g_data);
        break;
    }
}

static void audio_menu_press(int b) {
    switch (b) {
    case B_UP:    g_ui.sub_sel = (g_ui.sub_sel + audio_row_count() - 1) % audio_row_count(); break;
    case B_DOWN:  g_ui.sub_sel = (g_ui.sub_sel + 1) % audio_row_count(); break;
    case B_LEFT:  audio_row_change(g_ui.sub_sel, -1); break;
    case B_RIGHT: case B_A: audio_row_change(g_ui.sub_sel, +1); break;
    case B_B: case B_START: g_ui.sub = 0; settings_save(); break;
    }
}

/* leaving Settings: save, and if the BPM range changed, re-analyse the folder
 * on screen (other folders follow when they are opened: their cached results
 * carry the old range and count as not analysed) */
static void settings_close(void) {
    g_ui.settings = 0;
    settings_save();
    if (g_ui.reanalyse) {
        g_ui.reanalyse = 0;
        char d[1024]; snprintf(d, sizeof d, "%s", g_lib.root);
        int keep = g_ui.sel;
        library_reopen(d);
        g_ui.sel = keep < g_lib.n ? keep : 0;
        int lo = atomic_load(&g_bpm_lo);
        if (lo) ui_toast("Re-analysing this folder for %d - %d BPM", lo, 2 * lo);
        else ui_toast("Re-analysing this folder (BPM range AUTO)");
    }
}

static void gain_menu_press(int b) {
    switch (b) {
    case B_UP:    g_ui.sub_sel = (g_ui.sub_sel + NGAINROWS - 1) % NGAINROWS; break;
    case B_DOWN:  g_ui.sub_sel = (g_ui.sub_sel + 1) % NGAINROWS; break;
    case B_LEFT:  gain_row_change(g_ui.sub_sel, -1); break;
    case B_RIGHT: case B_A: gain_row_change(g_ui.sub_sel, +1); break;
    case B_B: case B_START: g_ui.sub = 0; settings_save(); break;
    }
}

/* Stems and Layout: plain row pages */
static void rows_menu_press(int b, int n, void (*change)(int, int)) {
    switch (b) {
    case B_UP:    g_ui.sub_sel = (g_ui.sub_sel + n - 1) % n; break;
    case B_DOWN:  g_ui.sub_sel = (g_ui.sub_sel + 1) % n; break;
    case B_LEFT:  change(g_ui.sub_sel, -1); break;
    case B_RIGHT: case B_A: change(g_ui.sub_sel, +1); break;
    case B_B: case B_START: g_ui.sub = 0; settings_save(); break;
    }
}

static void settings_press(int b) {
    if (g_bd.open == BD_KEYS) { keyboard_press(b); return; }
    if (g_ui.sub == SUB_RECDIR) { recdir_press(b); return; }
    if (g_ui.sub == 1) { mapping_menu_press(b); return; }
    if (g_ui.sub == 5) { rows_menu_press(b, NSTEMROWS, stem_row_change); return; }
    if (g_ui.sub == SUB_FX) {
        if (b == B_RIGHT && fx_page_row_is_reset(g_ui.sub_sel)) return;   /* Reset: A only */
        rows_menu_press(b, fx_page_rows(), fx_page_row_change); return;
    }
    if (g_ui.sub == 8) { rows_menu_press(b, DVS_ROWS, dvs_change); return; }
    if (g_ui.sub == 7 || g_ui.sub == 6) {
        if (g_ui.sub == 7) rows_menu_press(b, LINK_ROWS, link_change);
        else rows_menu_press(b, NLAYOUTROWS, layout_row_change);
        if (map_single != !!layout_single_deck()) {
            map_single = !!layout_single_deck();
            mapping_load(g_data);
            g_pending_cue[1] = 0;
        }
        return;
    }
    if (g_ui.sub == 2) { audio_menu_press(b); return; }
    if (g_ui.sub == 4) { gain_menu_press(b); return; }
    if (g_ui.sub == 3) {                               /* credits: scroll, back */
        if (b == B_UP && g_ui.sub_scroll > 0) g_ui.sub_scroll--;
        else if (b == B_DOWN) g_ui.sub_scroll++;       /* clamped when drawn */
        else if (b == B_B || b == B_START || b == B_A) g_ui.sub = 0;
        return;
    }
    switch (b) {
    case B_L1:
        g_ui.set_tab = (g_ui.set_tab + settings_tab_count() - 1) % settings_tab_count();
        g_ui.set_sel = g_ui.set_scroll = 0; break;
    case B_R1:
        g_ui.set_tab = (g_ui.set_tab + 1) % settings_tab_count();
        g_ui.set_sel = g_ui.set_scroll = 0; break;
    case B_UP:    g_ui.set_sel = (g_ui.set_sel + settings_visible_count() - 1) % settings_visible_count(); break;
    case B_DOWN:  g_ui.set_sel = (g_ui.set_sel + 1) % settings_visible_count(); break;
    case B_LEFT:  settings_change(settings_row_at(g_ui.set_sel), -1); break;
    case B_RIGHT: case B_A: settings_change(settings_row_at(g_ui.set_sel), +1); break;
    case B_B: case B_R2: case B_START: settings_close(); break;
    }
}

/* ---- grid editor input ---------------------------------------------------- */
static const float ED_ZOOMS[] = { 1, 2, 4, 8, 16 };
static void editor_bpm_step(double d) {
    Track *t = g_ed.t; if (!t) return;
    double b = t->bpm > 0 && atomic_load(&t->analysed) == 1 ? t->bpm : 120;
    editor_bpm_set(round((b + d) * 1000) / 1000);
}

static void editor_press(int b) {
    if (remote_library_client() && !local_grid_preview) {
        if (g_held[B_START] && b != B_START) {
            int slot=mapping_hotcue_slot(LAYER_START,b);
            if (slot>=0) {
                g_editor_hot_pending[b]=1; g_editor_hot_deleted[b]=0;
                g_editor_hot_slot[b]=slot; return;
            }
        }
        if (b==B_B && !g_held[B_SELECT] && !g_held[B_START]) {
            link_remote_command(LINK_CMD_GRID_CLOSE,0); g_ed.open=0;
            g_ed.t=NULL; g_ui.browser=1; return;
        }
        link_remote_command(LINK_CMD_GRID_BUTTON,(float)(b | (!!g_held[B_SELECT]<<8) |
                            (!!g_held[B_START]<<9)));
        return;
    }
    if (g_held[B_START] && b != B_START) {
        if (b == B_L3) {
            if (g_ed.hot_clear_until && SDL_GetTicks() < g_ed.hot_clear_until) {
                g_ed.hot_clear_until = 0; editor_hotcue_clear_all();
            } else {
                g_ed.hot_clear_until = SDL_GetTicks() + 2200;
                ui_toast("PRESS START + L3 AGAIN TO CLEAR ALL");
            }
            return;
        }
        int slot=mapping_hotcue_slot(LAYER_START,b);
        if (slot >= 0) {
            g_editor_hot_pending[b] = 1;
            g_editor_hot_deleted[b] = 0;
            g_editor_hot_slot[b] = slot;
            return;
        }
    }
    if (g_held[B_SELECT]) {
        Track *t = g_ed.t;
        int grid = t && atomic_load(&t->analysed) == 1 && t->bpm > 0;
        switch (b) {
        case B_L2: if (grid) { editor_bpm_set(t->bpm * 0.5); ui_toast("BPM HALVED"); } break;
        case B_R2: if (grid) { editor_bpm_set(t->bpm * 2.0); ui_toast("BPM DOUBLED"); } break;
        case B_A:  if (grid) { editor_round_bpm(); ui_toast("BPM ROUNDED"); } break;
        case B_B:  editor_revert(); ui_toast("GRID: back to how it was"); break;
        case B_X:  editor_auto(); break;
        case B_Y:  editor_snap_to_hit(); break;
        case B_UP: case B_DOWN: {
            int z = 2;
            for (int i = 0; i < 5; i++) if (fabsf(ED_ZOOMS[i] - g_ed.zoom) < 0.01f) z = i;
            z += b == B_UP ? -1 : 1; if (z < 0) z = 0; if (z > 4) z = 4;
            g_ed.zoom = ED_ZOOMS[z];
            break;
        }
        }
        return;
    }
    switch (b) {
    case B_START: editor_toggle_play(); break;
    case B_B:     editor_close(); local_grid_preview=0; break;
    case B_A:     editor_set_downbeat(); ui_toast("BEAT 1 HERE"); break;
    case B_Y:     editor_beat_here(); ui_toast("BEAT ON THE PLAYHEAD"); break;
    case B_X:     g_eng.ed_metro = !g_eng.ed_metro; ui_toast("METRONOME %s", g_eng.ed_metro ? "ON" : "OFF"); break;
    case B_LEFT:  editor_shift_ms(-1); break;
    case B_RIGHT: editor_shift_ms(+1); break;
    case B_UP:    editor_bpm_step(+0.01); break;
    case B_DOWN:  editor_bpm_step(-0.01); break;
    case B_L1:    editor_seek_beats(-4); break;
    case B_R1:    editor_seek_beats(+4); break;
    case B_L2:    editor_seek_beats(-64); break;
    case B_R2:    editor_seek_beats(+64); break;
    }
}
void remote_grid_button(int encoded) {
    if (!serves_library() || !g_ed.open) return;
    int b=encoded&255;
    if (b<0 || b>=B_COUNT) return;
    int sel=g_held[B_SELECT], start=g_held[B_START];
    g_held[B_SELECT]=!!(encoded&256); g_held[B_START]=!!(encoded&512);
    editor_press(b);
    g_held[B_SELECT]=sel; g_held[B_START]=start;
}

/* held buttons repeat, getting faster; sticks scrub */
static void editor_continuous(float dt, const float *st) {
    if (remote_library_client() && !local_grid_preview) {
        Uint32 now=SDL_GetTicks();
        for(int b=B_UP;b<=B_RIGHT;b++)
            if(g_held[b] && !g_editor_hot_pending[b] && now-g_down_at[b]>300 && now-g_repeat_at[b]>90) {
                g_repeat_at[b]=now;
                link_remote_command(LINK_CMD_GRID_BUTTON,
                    (float)(b | (!!g_held[B_SELECT]<<8)));
            }
        float x=st[0], fine=st[2];
        if(x!=0 || fine!=0) link_remote_command(LINK_CMD_GRID_SEEK,
            (float)(editor_pos()+(x*fabsf(x)*6+fine*fabsf(fine)*.25f)*dt));
        return;
    }
    Uint32 now = SDL_GetTicks();
    if (!g_held[B_SELECT]) {                           /* a button held for its hot cue does nothing else */
        for (int b = B_LEFT; b <= B_RIGHT; b++)
            if (g_held[b] && !g_editor_hot_pending[b] && now - g_down_at[b] > 300 && now - g_repeat_at[b] > 40) {
                g_repeat_at[b] = now;
                double ms = now - g_down_at[b] > 1500 ? 4 : 1;
                editor_shift_ms(b == B_LEFT ? -ms : ms);
            }
        /* BPM: a tap is 0.01. Held, it fine-tunes in 0.01 steps every 40 ms
         * (~0.25 BPM a second) for the first 3 s; after that it runs through
         * whole BPM numbers every 100 ms (~10 a second, landing on round
         * values). Steps follow the clock, not the frame rate. */
        for (int b = B_UP; b <= B_DOWN; b++) {
            if (!g_held[b] || g_editor_hot_pending[b]) continue;
            Uint32 held = now - g_down_at[b];
            if (held > 3000) {
                Uint32 due0 = g_down_at[b] + 3000;
                if ((int32_t)(g_repeat_at[b] - due0) < 0) g_repeat_at[b] = due0;
                for (int k = 0; k < 3 && (int32_t)(now - g_repeat_at[b]) >= 0; k++) {
                    g_repeat_at[b] += 100;
                    Track *t = g_ed.t;
                    double cur = t && t->bpm > 0 && atomic_load(&t->analysed) == 1 ? t->bpm : 120;
                    editor_bpm_set(b == B_UP ? floor(cur + 1e-6) + 1 : ceil(cur - 1e-6) - 1);
                }
            } else if (held > 300) {
                Uint32 due0 = g_down_at[b] + 300;
                if ((int32_t)(g_repeat_at[b] - due0) < 0) g_repeat_at[b] = due0;
                for (int k = 0; k < 4 && (int32_t)(now - g_repeat_at[b]) >= 0; k++) {
                    g_repeat_at[b] += 40;
                    editor_bpm_step(b == B_UP ? 0.01 : -0.01);
                }
            }
        }
        int jb[4] = { B_L1, B_R1, B_L2, B_R2 }, jn[4] = { -4, 4, -64, 64 };
        for (int i = 0; i < 4; i++)
            if (g_held[jb[i]] && !g_editor_hot_pending[jb[i]] && now - g_down_at[jb[i]] > 400 && now - g_repeat_at[jb[i]] > 160) {
                g_repeat_at[jb[i]] = now; editor_seek_beats(jn[i]);
            }
    }
    float x = st[0], fx = st[2];
    if (x != 0 || fx != 0) editor_seek(editor_pos() + (x * fabsf(x) * 6.0 + fx * fabsf(fx) * 0.25) * dt);
}


/* Stick gestures on the deck screen, made by pressing SELECT while a stick is
 * pushed:  up / down (an FX playing) -> lock the FX at that amount, or unlock
 * it;  left / right at least 75 % -> backspin (a playing deck).  That deck's
 * stick then does nothing until it is back in the centre, so the SELECT
 * layer's tempo / volume and the jog do not jump in. */
static int g_stick_used[2];
static float reach_scale(int a, float v);

/* A stick push (-1..1 after reach_scale, + up) as a signed effect amount: the
 * curve and maximum of the effect in that direction. SWITCH keeps a state per
 * deck and direction; the side the stick is not on is off again, and at rest
 * both are. */
static int g_fx_switch[2][2];                      /* [deck][0 up, 1 down] */
static float fx_stick(int k, float s) {
    int dir = s < 0;
    if (s == 0) { g_fx_switch[k][0] = g_fx_switch[k][1] = 0; return 0; }
    g_fx_switch[k][!dir] = 0;
    float a = fxparam_shape(g_eng.fx_type[k][dir], fabsf(s), &g_fx_switch[k][dir]);
    return dir ? -a : a;
}
/* a MIDI FX knob: the maximum, no curve */
static float fx_midi(int k) {
    float m = g_midi_fx[k], a = fxparam_limit(g_eng.fx_type[k][m < 0], fabsf(m));
    return m < 0 ? -a : a;
}
/* deck k's stick at x, y as the effect target: a mostly vertical push (not in
 * hot cue mode), else the MIDI knob. Also called at rest: SWITCH turns off. */
static float fx_target(int k, float x, float y) {
    float push = 0;                                    /* + up */
    if (fabsf(y) > fabsf(x) && !g_set.hc_mode[k]) push = -reach_scale(k * 2 + 1, y);
    float a = fx_stick(k, push);
    return push == 0 ? fx_midi(k) : a;                 /* a MIDI FX knob, when the stick rests */
}
/* A lock keeps the push; the effect's curve and maximum shape it every frame.
 * Its SWITCH state starts as the stick's was when locking. */
static int g_fx_lock_switch[2][2];                 /* [deck][0 up, 1 down] */

static int select_gestures(void) {                 /* 1: SELECT was part of one */
    int used = 0;
    for (int k = 0; k < (layout_single_deck()?1:2); k++) {
        float x = axis(k * 2), y = axis(k * 2 + 1);
        Deck *d = &g_eng.deck[k];
        if (fabsf(y) > fabsf(x) && fabsf(y) >= 0.25f) {     /* each direction locks on its own */
            float s = -reach_scale(k * 2 + 1, y);
            int dir = s > 0 ? 0 : 1;
            const char *nm = dir ? "DOWN" : "UP";
            if (g_ui.fx_lock[k][dir]) { g_ui.fx_lock[k][dir] = 0; ui_toast("DECK %c  %s FX UNLOCKED", 'A' + k, nm); }
            else {
                float amt = fabsf(fx_stick(k, s));      /* nothing to hold at 0 (SWITCH below half) */
                if (amt > 0) {
                    g_ui.fx_lock[k][dir] = 1; g_ui.fx_lock_val[k][dir] = fabsf(s);
                    g_fx_lock_switch[k][dir] = g_fx_switch[k][dir];
                    ui_toast("DECK %c  %s FX LOCKED  (stick %s + SELECT to unlock)", 'A' + k, nm, dir ? "down" : "up");
                }
            }
            g_stick_used[k] = used = 1;
        } else if (fabsf(reach_scale(k * 2, x)) >= 0.75f) {
            if (d->playing && d->track) { atomic_fetch_add(&d->spin_req, 1); ui_toast("DECK %c  BACKSPIN", 'A' + k); }
            g_stick_used[k] = used = 1;
        }
    }
    return used;
}

/* SELECT tapped alone (no other button, no stick, let go within 0.3 s) works
 * the action mapped to it -- only Record can be; held it is the layer key. */
#define SELECT_TAP_MS 300
static int g_select_armed, g_select_map;
static int sticks_rest(void) { for (int a = 0; a < 4; a++) if (fabsf(axis(a)) >= 0.25f) return 0; return 1; }

/* Mixer mode (double deck): on the plain layer the shoulders pick each deck's
 * strip control -- L1 / R1 up the channel (towards HI), L2 / R2 down (towards
 * VOL), round from one end to the other, so L2 from VOL goes to HI -- instead
 * of their mapped functions. A shoulder that turns the mode itself on and off
 * keeps that job. */
static int mixmode_press(int b) {
    if (!g_ui.mixmode || layout_single_deck()) return 0;
    if (b != B_L1 && b != B_L2 && b != B_R1 && b != B_R2) return 0;
    if (g_pad_map[LAYER_PLAIN][b] == ACT_MIX_MODE) return 0;
    int k = b == B_R1 || b == B_R2, n = mixmode_count(k);
    int i = g_ui.mixmode_sel[k] < n ? g_ui.mixmode_sel[k] : n - 1;
    i += b == B_L1 || b == B_R1 ? -1 : 1;
    g_ui.mixmode_sel[k] = (i + n) % n;
    return 1;
}

/* Mixer mode, every frame: the stick's up / down sets deck k's selected
 * control (gently near the centre); an EQ band stops at 0 dB until the stick
 * has come back, so flat is easy to find. */
static int g_mix_detent[2];
static void mixmode_stick(Deck *d, int k, float y, float dt) {
    if (fabsf(y) < 0.2f || g_mix_detent[k]) return;
    int c = mixmode_control(k, g_ui.mixmode_sel[k]);
    float *p = c == MIXC_VOL ? &d->volume : c <= MIXC_LOW ? &d->eq[c - MIXC_HI] : &d->stem_vol[c - MIXC_VOC];
    float v0 = *p, v = v0 - y * fabsf(y) * 0.9f * dt;   /* stick up (y < 0) raises */
    if (c <= MIXC_LOW && ((v0 < 0.5f && v >= 0.5f) || (v0 > 0.5f && v <= 0.5f))) { v = 0.5f; g_mix_detent[k] = 1; }
    *p = v < 0 ? 0 : v > 1 ? 1 : v;
}

/* START is a layer key on the deck screen: buttons pressed while it is held
 * use the START layer (stems by default); START's own action (BROWSE) runs
 * when it is let go without another button. In the mapping menu, START let
 * go alone (while waiting for a button) assigns START itself. */
static int g_start_armed, g_start_used, g_start_map;
/* HOT CUE mode (per deck, stick + START switches it): stick up + Y X B A is
 * hot cue 1-4, stick down + Y X B A is 5-8. A tap sets an empty cue or plays
 * from a set one; holding the button 1 s clears it. */
static int g_hc_btn[B_COUNT];             /* 1 + deck * NHOTCUES + cue the button is working, 0 none */
static int g_hc_done[B_COUNT];            /* the hold can no longer clear it */
static const int HC_SLOT[B_COUNT] = { [B_Y] = 1, [B_X] = 2, [B_B] = 3, [B_A] = 4 };
static int hc_bank(int k) {               /* -1, 0 stick up (1-4), 1 stick down (5-8) */
    if (!g_set.hc_mode[k] || g_stick_used[k]) return -1;
    float x = axis(k * 2), y = axis(k * 2 + 1);
    if (fabsf(y) <= fabsf(x) || fabsf(y) < 0.4f) return -1;
    return y < 0 ? 0 : 1;
}
static int deck_screen_gestures(int b) {  /* 1: the press was a stick gesture */
    if (b == B_START)
        for (int k = 0; k < 2; k++) {
            if (g_stick_used[k] || (fabsf(axis(k * 2)) < 0.4f && fabsf(axis(k * 2 + 1)) < 0.4f)) continue;
            g_set.hc_mode[k] = !g_set.hc_mode[k];
            settings_save();
            ui_toast("DECK %c  stick up / down: %s", 'A' + k, g_set.hc_mode[k] ? "HOT CUES  (+ Y X B A, hold 1 s clears)" : "FX");
            g_stick_used[k] = 1;
            return 1;
        }
    if (HC_SLOT[b])
        for (int k = 0; k < 2; k++) {
            int bank = hc_bank(k);
            if (bank < 0) continue;
            int i = bank * 4 + HC_SLOT[b] - 1;
            Deck *d = &g_eng.deck[k];
            g_hc_btn[b] = 1 + k * NHOTCUES + i;
            g_hc_done[b] = d->hotcue[i] < 0;              /* a cue just set is not cleared by holding on */
            deck_hotcue(d, i);
            return 1;
        }
    return 0;
}

static void press(int b) {
    Deck *A = &g_eng.deck[0], *B = &g_eng.deck[1];
    g_last_input = now_seconds();
    g_held[b] = 1; g_ui.pad_held[b] = 1; g_down_at[b] = g_repeat_at[b] = SDL_GetTicks();
    if (b == B_START && !g_held[B_SELECT] && !g_fn_held && g_ui.settings && g_ui.sub == 1 && g_ui.map_wait) { g_start_map = 1; return; }
    if (b != B_START && b != B_SELECT) g_start_map = 0;
    /* Any companion button makes this a START-layer gesture, never a tap.
     * Set this before routing to editor, browser, mixer or deck handlers so
     * releasing START cannot accidentally dispatch its plain BROWSE action. */
    if (b != B_START && b != B_SELECT && g_held[B_START] && g_start_armed) g_start_used = 1;
    if (b != B_SELECT) g_select_armed = g_select_map = 0;
    if (b == B_SELECT) {
        g_select_map = g_ui.settings && g_ui.sub == 1 && g_ui.map_wait && g_ui.sub_sel == ACT_RECORD && !g_held[B_START] && !g_fn_held;
        int used = !g_ui.settings && !g_ed.open && !g_ui.browser ? select_gestures() : 0;
        g_select_armed = !used && !g_ui.settings && !g_ed.open && !g_bd.open && !g_held[B_START] && !g_fn_held && sticks_rest();
        return;
    }
    if (g_held[B_SELECT] && b == B_START) { if (g_ui.settings) settings_save(); g_quit = 1; return; }
    if (g_ui.settings) { settings_press(b); return; }
    if (g_ed.open) {
        /* Grid Editor uses the same tap/hold START gesture as the deck. Do not
         * toggle preview on START-down: wait until release so a held START can
         * expose and edit the hotcue layer. */
        if (b == B_START && !g_held[B_SELECT]) {
            g_start_armed = 1; g_start_used = 0; return;
        }
        editor_press(b); return;
    }
    if (g_ui.browser) { browser_press(b); return; }
    if (g_ui.mixer_open && layout_single_deck() && !g_set.hide_mixer && b>=B_UP && !g_held[B_SELECT] && !g_held[B_START] && !g_fn_held) {
        int count=mixer_count();
        if (b==B_LEFT || b==B_RIGHT)
            g_ui.mix_sel=(g_ui.mix_sel+count+(b==B_LEFT?-1:1))%count;
        else {
            int i=g_ui.mix_sel;
            mixer_set(i,mixer_value(i)+(b==B_UP?.025f:-.025f));
        }
        return;
    }
    if (!g_held[B_SELECT] && !(g_held[B_START] && g_start_armed) && deck_screen_gestures(b)) return;   /* not on the START layer */
    /* the deck screen: whatever the mapping says (the default is the original layout) */
    if (b == B_START && !g_held[B_SELECT] && !g_fn_held) { g_start_armed = 1; g_start_used = 0; return; }
    int layer = g_held[B_SELECT] ? LAYER_SELECT : g_fn_held ? LAYER_FN : g_held[B_START] && g_start_armed ? LAYER_START : LAYER_PLAIN;
    if (layer == LAYER_PLAIN && mixmode_press(b)) return;
    mapping_pad_press(b, layer);
    (void)A; (void)B;
}

static void release(int b) {
    g_last_input = now_seconds();
    g_held[b] = 0; g_ui.pad_held[b] = 0;
    if (g_hc_btn[b]) { g_hc_btn[b] = 0; return; }
    if (g_ed.open && b != B_START && g_editor_hot_pending[b]) {
        if (remote_library_client() && !local_grid_preview) link_remote_command(
            SDL_GetTicks()-g_down_at[b]>=650 ? LINK_CMD_GRID_HOT_DELETE:LINK_CMD_GRID_HOT_SET,
            (float)g_editor_hot_slot[b]);
        else if (!g_editor_hot_deleted[b]) {
            /* held long enough, but no frame came in time to delete it */
            int slot=g_editor_hot_slot[b];
            if (SDL_GetTicks()-g_down_at[b]>=650 && g_ed.cues.mask>>slot&1) editor_hotcue_delete(slot);
            else editor_hotcue(slot);
        }
        g_editor_hot_pending[b] = g_editor_hot_deleted[b] = 0;
        g_editor_hot_slot[b] = -1;
        return;
    }
    if (b == B_SELECT) {
        int tap = g_select_armed && SDL_GetTicks() - g_down_at[b] <= SELECT_TAP_MS && sticks_rest(), map = g_select_map;
        g_select_armed = g_select_map = 0;
        if (map && g_ui.settings && g_ui.sub == 1 && g_ui.map_wait) {
            char m[200]; g_ui.map_wait = 0;
            mapping_assign_pad(g_ui.sub_sel, LAYER_PLAIN, B_SELECT, m, sizeof m);
            if (m[0]) ui_toast("%s", m);
        } else if (tap && g_pad_map[LAYER_PLAIN][B_SELECT]) { mapping_pad_press(B_SELECT, LAYER_PLAIN); mapping_pad_release(B_SELECT); }
        return;
    }
    if (b == B_START && g_start_map) {                 /* mapping menu: START alone */
        g_start_map = 0;
        if (g_ui.settings && g_ui.sub == 1 && g_ui.map_wait) {
            char m[200]; g_ui.map_wait = 0;
            mapping_assign_pad(g_ui.sub_sel, LAYER_PLAIN, B_START, m, sizeof m);
            if (m[0]) ui_toast("%s", m);
        }
        return;
    }
    if (b == B_START && g_start_armed) {               /* START tapped alone: its own action */
        g_start_armed = 0;
        g_ui.start_held = 0;
        if (!g_start_used && !g_ui.settings && (!g_ui.browser || g_ed.open)) {   /* the editor opens over the browser */
            if (g_ed.open) {
                if(remote_library_client() && !local_grid_preview) link_remote_command(LINK_CMD_GRID_BUTTON,B_START);
                else editor_toggle_play();
            }
            else mapping_pad_press(B_START, LAYER_PLAIN), mapping_pad_release(B_START);
        }
        return;
    }
    mapping_pad_release(b);
}

/* FN (the handheld's FN key, TAB on a keyboard) is a layer key like SELECT:
 * buttons pressed while it is held use the FN layer. It has no action of its
 * own, and START is a plain button while it is held. Each source is tracked
 * apart, so one letting go does not end the layer the other still holds. */
enum { FN_DEVICE = 1, FN_KEYBOARD = 2 };
static int g_fn_src;
static void fn_source(int src, int down) {
    int was = g_fn_held;
    g_fn_src = down ? g_fn_src | src : g_fn_src & ~src;
    g_fn_held = g_ui.fn_held = g_fn_src != 0;
    if (g_fn_held == was) return;
    g_last_input = now_seconds();
    if (g_fn_held && g_held[B_START] && g_start_armed) g_start_used = 1;   /* START + FN is not a START tap */
}

/* Handheld sticks rarely reach full scale (the R36 Ultra tops out near 80 %).
 * The FX amount is scaled by the furthest the stick has been seen to go, so
 * a full push always means full effect -- a full filter cut, for example. */
static float g_reach[4];
static float reach_scale(int a, float v) {
    /* measured after the dead zone, so a changed dead zone starts it again */
    static int dz;
    if (stick_deadzone() != dz) {
        dz = stick_deadzone();
        for (int i = 0; i < 4; i++) g_reach[i] = 0.72f;
    }
    float av = fabsf(v);
    if (av > g_reach[a]) g_reach[a] = av > 1 ? 1 : av;
    float r = v / g_reach[a];
    return r > 1 ? 1 : r < -1 ? -1 : r;
}

/* SDL still delivers ordinary taps as mouse clicks. Track the actual fingers
 * here so each waveform can have its own drag, even when fingers cross. */
typedef struct {
    int active, playing, moved;
    SDL_TouchID device;
    SDL_FingerID finger;
    unsigned serial;
    float x, jog;
    Uint32 at;
    double span, position;
    int remote, side;
} WaveDrag;
static WaveDrag drags[2];

static int wave_active(int k) {
    WaveDrag *w = &drags[k];
    if (!w->active) return 0;
    const Deck *d = w->remote ? &remote_decks[w->side] : &g_eng.deck[k];
    if (g_ui.browser || g_ui.settings || g_ed.open || w->remote != remote_library_client() ||
        (w->remote && (!link_connected() || w->side != (layout_single_deck() ? assigned_deck_b() : k))) ||
        (layout_single_deck() && (k || (g_ui.mixer_open && !g_set.hide_mixer))) ||
        !d->track || d->track->serial != w->serial || d->playing != w->playing)
        w->active = 0;
    return w->active;
}

static void wave_touch(const SDL_TouchFingerEvent *e) {
    if (e->type == SDL_FINGERDOWN) {
        double span;
        int k = ui_wave_hit((int)(e->x * SCREEN_W), (int)(e->y * SCREEN_H), &span);
        if (k < 0 || wave_active(k)) return;
        int remote = remote_library_client(), side = layout_single_deck() ? assigned_deck_b() : k;
        Deck *d = remote ? &remote_decks[side] : &g_eng.deck[k];
        if ((remote && !link_connected()) || !deck_ready(d) || g_ui.browser || g_ui.settings || g_ed.open) return;
        drags[k] = (WaveDrag){.active=1, .playing=d->playing, .device=e->touchId,
            .remote=remote, .side=side, .position=deck_seconds(d),
            .finger=e->fingerId, .serial=d->track->serial, .x=e->x, .at=e->timestamp, .span=span};
        return;
    }
    for (int k = 0; k < 2; k++) {
        WaveDrag *w = &drags[k];
        if (!wave_active(k) || w->device != e->touchId || w->finger != e->fingerId) continue;
        if (e->type == SDL_FINGERUP) { w->active = 0; return; }
        float dx = w->x - e->x;  /* dragging the waveform left advances the playhead */
        if (!dx || (!w->moved && fabsf(dx)*SCREEN_W < 4)) return;
        Deck *d = w->remote ? &remote_decks[w->side] : &g_eng.deck[k];
        if (w->playing) {
            /* Full bend at 1.5 screen widths/s. Bound coalesced event bursts. */
            float ms = fmaxf(8, e->timestamp - w->at);
            w->jog = fminf(1, fmaxf(-1, dx * 1000 / (1.5f * ms)));
        } else {
            double end = fmax(0, deck_length(d) - 1.0/d->track->rate);
            /* Integrate on the finger. Host position updates can be several
             * movements behind, and the newest absolute seek can stand alone. */
            w->position = fmin(end, fmax(0, w->position + dx*w->span));
            if (w->remote) link_remote_seek(w->side, w->position);
            else {
                g_pending_cue[k] = 0;
                deck_seek_seconds(d, w->position);
            }
        }
        w->moved = 1;
        w->at = e->timestamp;
        w->x = e->x;
        return;
    }
}

static void wave_cancel(void) {
    for (int k=0; k<2; k++) {
        if (drags[k].active) g_eng.deck[k].jog = 0;
        drags[k].active = 0;
    }
}

/* Headphone level, 1 % steps: held LEFT / RIGHT, one step every 100 ms after
 * 500 ms -- on a schedule, so the pace does not drift with the frame rate.
 * Returns 1 when b is one of the two (no other repeat applies then). */
static int cue_level_hold(int b, Uint32 now) {
    if (b != B_LEFT && b != B_RIGHT) return 0;
    if (!g_held[b] || now - g_down_at[b] < 500) return 1;
    if (g_repeat_at[b] == g_down_at[b]) g_repeat_at[b] = g_down_at[b] + 400;   /* first step at 500 ms */
    if ((int32_t)(now - g_repeat_at[b]) < 100) return 1;
    g_repeat_at[b] += 100;
    audio_row_change(6, b == B_LEFT ? -1 : 1);
    return 1;
}

/* continuous controls, every frame */
static void continuous(float dt) {
    Uint32 now = SDL_GetTicks();
    float st[4] = { axis(0), axis(1), axis(2), axis(3) };
    if (st[0] != 0 || st[1] != 0 || st[2] != 0 || st[3] != 0) g_last_input = now_seconds();
    for (int k = 0; k < 2; k++) {
        Deck *d = &g_eng.deck[k];
        int dragging = drags[k].active && wave_active(k);
        if (k && layout_single_deck()) {
            /* Two-device library sharing: the host's UI is single-deck
             * (deck A), but deck B still runs its audio and is driven by the
             * remote controller. There are no local controls for deck B, so
             * apply the controller's jog and FX (link_sticks) and skip the
             * local stick handling. */
            if (serves_library()) {
                float tg[2] = {0, 0}, jog = 0;
                link_sticks(k, &jog, tg);
                d->jog = jog;
                float a = dt * 18; if (a > 1) a = 1;
                for (int i = 0; i < 2; i++) {
                    d->fx_amt[i] += (tg[i] - d->fx_amt[i]) * a;
                    if (d->fx_amt[i] < 0.002f) d->fx_amt[i] = 0;
                }
                d->filter = d->fx_amt[0] - d->fx_amt[1];
            } else {
                d->jog = 0;
            }
            continue;
        }
        float x = st[k * 2], y = st[k * 2 + 1];
        float ftarget = 0;                             /* stick FX: + up effect, - down effect */
        if (g_stick_used[k]) {                         /* a gesture was made: wait for the centre */
            if (fabsf(x) < 0.15f && fabsf(y) < 0.15f) g_stick_used[k] = 0;
            else x = y = 0;
        }
        if (g_ui.settings && g_ui.sub == SUB_FX) {     /* tuning by ear: only the effect */
            d->jog = 0;
            ftarget = fx_target(k, x, y);
        } else if (g_ui.settings || g_ed.open) { d->jog = 0; }
        else if (g_ui.browser) {
            d->jog = 0;
            if (k == 0 && fabsf(y) > 0.2f && !g_bd.open && g_bd.move < 0) {
                static float acc; acc += y * dt * 14;
                while (acc >= 1) { g_ui.sel++; acc -= 1; }
                while (acc <= -1) { g_ui.sel--; acc += 1; }
            }
        } else if (g_held[B_SELECT] && !layout_single_deck()) {
            d->jog = 0;
            if (x != 0) {
                float delta = 0.04 * (d->range / 0.16) * x * x * x * dt;
                if (remote_library_client()) link_remote_command(LINK_CMD_TEMPO | (k ? 0x100 : 0), delta);
                else deck_tempo_nudge(d, delta);
            }
            if (y != 0) { d->volume -= y * 0.9f * dt; if (d->volume < 0) d->volume = 0; if (d->volume > 1) d->volume = 1; }
        } else if (g_ui.mixmode && !layout_single_deck()) {
            /* mixer mode: up / down sets the selected control, left / right still jogs */
            if (fabsf(y) < 0.2f) g_mix_detent[k] = 0;
            if (fabsf(x) >= fabsf(y)) d->jog = x;
            else { d->jog = 0; mixmode_stick(d, k, reach_scale(k * 2 + 1, y), dt); }
            if (!d->jog) d->jog = mapping_jog(k);
            ftarget = fx_midi(k);                          /* a MIDI FX knob still works */
        } else {
            if (layout_single_deck()) {
                float rx=st[2], ry=st[3];
                if (fabsf(rx)>fabsf(ry)) {
                    float delta=.04f*(d->range/.16f)*rx*rx*rx*dt;
                    if(remote_library_client()) link_remote_command(LINK_CMD_TEMPO,delta);
                    else deck_tempo_nudge(d,delta);
                } else if (ry) {
                    int ch=assigned_deck_b()?9:4;
                    mixer_set(ch,mixer_value(ch)-ry*.9f*dt);
                }
            }
            d->jog = fabsf(x) >= fabsf(y) ? x : 0;
            ftarget = fx_target(k, x, y);                      /* the stick as an effect */
            if (!d->jog) d->jog=mapping_jog(k);
        }
        /* the two effects are independent: a locked one holds (everywhere), the
         * other still follows the stick */
        float tg[2] = { ftarget > 0 ? ftarget : 0, ftarget < 0 ? -ftarget : 0 };
        for (int i = 0; i < 2; i++) if (g_ui.fx_lock[k][i])
            tg[i] = fxparam_shape(g_eng.fx_type[k][i], g_ui.fx_lock_val[k][i], &g_fx_lock_switch[k][i]);
        float jog=d->jog;
        if (dragging && drags[k].moved && drags[k].playing && now - drags[k].at < 80)
            jog = drags[k].jog;
        link_sticks(k,&jog,tg);
        d->jog=jog;
        float a = dt * 18; if (a > 1) a = 1;
        for (int i = 0; i < 2; i++) {
            d->fx_amt[i] += (tg[i] - d->fx_amt[i]) * a;
            if (d->fx_amt[i] < 0.002f) d->fx_amt[i] = 0;
        }
        d->filter = d->fx_amt[0] - d->fx_amt[1];
        /* VU decay */
        float v = d->vu; d->vu = 0;
        g_ui.vu[k] = fmaxf(v, g_ui.vu[k] * powf(0.05f, dt));
    }
    if (g_ed.open && !g_ui.settings) {
        for (int b = 0; b < B_COUNT && (!remote_library_client() || local_grid_preview); b++) {
            if (g_editor_hot_pending[b] && g_held[b] && !g_editor_hot_deleted[b] && now - g_down_at[b] >= 650) {
                if (g_ed.cues.mask & (1u << g_editor_hot_slot[b])) {
                    editor_hotcue_delete(g_editor_hot_slot[b]);
                    g_editor_hot_deleted[b] = 1;
                }
            }
        }
        editor_continuous(dt, st);
    }
    else if (g_ui.settings && (g_bd.open == BD_KEYS || g_ui.sub == SUB_RECDIR)) {
        for (int b = B_UP; b <= B_RIGHT; b++)
            if (g_held[b] && now - g_down_at[b] > 350 && now - g_repeat_at[b] > 90) {
                g_repeat_at[b] = now;
                if (g_bd.open == BD_KEYS || b <= B_DOWN) settings_press(b);
            }
    }
    else if (g_ui.settings && g_ui.sub) {
        if (g_ui.map_wait && SDL_GetTicks() > g_ui.map_wait_until) { g_ui.map_wait = 0; ui_toast("No button pressed -- nothing changed"); }
        if (!g_ui.map_wait && mapping_midi_learning() <= 0)
            for (int b = B_UP; b <= B_RIGHT; b++) {
                if (g_ui.sub == 2 && g_ui.sub_sel == 6 && cue_level_hold(b, now)) continue;
                if (g_held[b] && now - g_down_at[b] > 350 && now - g_repeat_at[b] > 90) {
                    g_repeat_at[b] = now;
                    int n = g_ui.sub == 1 ? NACT : g_ui.sub == 4 ? NGAINROWS : g_ui.sub == 5 ? NSTEMROWS : g_ui.sub == 6 ? NLAYOUTROWS : g_ui.sub == 7 ? LINK_ROWS : g_ui.sub == 8 ? DVS_ROWS : g_ui.sub == SUB_FX ? fx_page_rows() : audio_row_count();
                    if (g_ui.sub == 3) { if (b <= B_DOWN) settings_press(b); continue; }
                    if (b <= B_DOWN) g_ui.sub_sel = (g_ui.sub_sel + (b == B_UP ? n - 1 : 1)) % n;
                    else if (g_ui.sub == 2 && (g_ui.sub_sel == 5 || g_ui.sub_sel == 6 || g_ui.sub_sel == 9)) audio_row_change(g_ui.sub_sel, b == B_LEFT ? -1 : 1);
                    else if (g_ui.sub == 4) gain_row_change(g_ui.sub_sel, b == B_LEFT ? -1 : 1);
                    else if (g_ui.sub == SUB_FX && fx_page_row_repeats(g_ui.sub_sel)) fx_page_row_change(g_ui.sub_sel, b == B_LEFT ? -1 : 1);
                }
            }
    } else if (g_ui.settings) {
        for (int b = B_UP; b <= B_RIGHT; b++)
            if (settings_is_cue_level(settings_row_at(g_ui.set_sel)) && cue_level_hold(b, now)) continue;
            else if (g_held[b] && now - g_down_at[b] > 350 && now - g_repeat_at[b] > 120) {
                g_repeat_at[b] = now;
                /* set_sel is a display-row index.  The visible list is a
                 * filtered/reordered projection of the setting enum, so it
                 * must never be wrapped using NSETTINGS (the enum count). */
                int n = settings_visible_count();
                if (b <= B_DOWN) g_ui.set_sel = (g_ui.set_sel + (b == B_UP ? n - 1 : 1)) % n;
                else settings_change(settings_row_at(g_ui.set_sel), b == B_LEFT ? -1 : 1);
            }
    } else if (g_ui.browser) {
        for (int b = B_UP; b <= B_DOWN; b++)
            if (g_held[b] && !g_held[B_SELECT] && now - g_down_at[b] > 300 && now - g_repeat_at[b] > 55) {
                g_repeat_at[b] = now; browser_repeat(b);
            }
        if (g_ui.sel < 0) g_ui.sel = 0;
        int bn = (remote_library_client()) ? link_remote_library_count() : g_lib.n;
        if (g_ui.sel >= bn) g_ui.sel = bn ? bn - 1 : 0;
    } else {
        if (g_ui.mixer_open && layout_single_deck() && !g_set.hide_mixer && !g_held[B_SELECT] && !g_fn_held)
            for (int b=B_UP;b<=B_DOWN;b++) if (g_held[b] && now-g_down_at[b]>250) {
                int i=g_ui.mix_sel;
                mixer_set(i,mixer_value(i)+(b==B_UP?dt:-dt)*.75f);
            }
        for (int b = 0; b < B_COUNT; b++) {           /* crossfader buttons slide while held */
            if (!g_held[b] || now - g_down_at[b] <= 180) continue;
            int a = mapping_held_action(b);
            if (a == ACT_XF_LEFT)  { g_eng.xfade -= 1.2f * dt; if (g_eng.xfade < 0) g_eng.xfade = 0; }
            if (a == ACT_XF_RIGHT) { g_eng.xfade += 1.2f * dt; if (g_eng.xfade > 1) g_eng.xfade = 1; }
        }
    }
    /* Holding START by itself is also an intentional layer gesture: once the
     * panel has been held open past the tap window, releasing it must not run
     * START's plain BROWSE action. A quick press/release remains a tap. */
    if (g_start_armed && g_held[B_START] && now - g_down_at[B_START] >= 300) g_start_used = 1;
    int deck_screen = !g_ui.settings && !g_ed.open && !g_ui.browser;
    for (int k = 0; k < 2; k++) g_ui.hc_bank[k] = deck_screen && !g_held[B_SELECT] ? hc_bank(k) : -1;
    for (int b = 0; b < B_COUNT; b++)                  /* hot cue button held 1 s: clear it */
        if (g_hc_btn[b] && !g_hc_done[b] && g_held[b] && now - g_down_at[b] >= 1000) {
            int v = g_hc_btn[b] - 1;
            deck_hotcue_clear(&g_eng.deck[v / NHOTCUES], v % NHOTCUES);
            g_hc_done[b] = 1;
        }
    g_ui.select_held = g_held[B_SELECT];
    g_ui.start_held = g_held[B_START] && g_start_armed && !g_held[B_SELECT];
}

/* once analysis is known, park a freshly loaded deck on its auto cue */
static void apply_pending_cues(void) {
    for (int k = 0; k < 2; k++) {
        Deck *d = &g_eng.deck[k];
        if (!g_pending_cue[k] || !d->track) continue;
        int an = atomic_load(&d->track->analysed);
        if (an == 0) continue;
        double cs = an == 1 ? d->track->default_cue : d->track->audio_start;
        engine_lock();
        if (!d->playing && d->pos < 1 && d->cue < 1) { d->cue = cs * d->track->rate; d->pos = d->cue; }
        engine_unlock();
        g_pending_cue[k] = 0;
    }
}

/* Handheld (PortMaster): the launcher sets OD2_MUSIC and OD2_DATA.
 * Desktop: settings in the per-user app folder; music from the command line,
 * else OD2_MUSIC, else the last folder dropped on the window, else ~/Music. */
static void save_music_dir(void) {
    char p[1100]; snprintf(p, sizeof p, "%s/music_dir.txt", g_data);
    FILE *f = fopen(p, "w"); if (f) { fprintf(f, "%s\n", g_music); fclose(f); }
}
static void setup_paths(const char *arg_music) {
    if (!g_desktop) {
        snprintf(g_music, sizeof g_music, "%s", envs("OD2_MUSIC", "/roms/music"));
        snprintf(g_data, sizeof g_data, "%s", envs("OD2_DATA", "./data"));
        if (!getenv("OD2_TEST")) {                     /* the folder browsed last time, if it is still there */
            char p[1100], d[1024] = ""; snprintf(p, sizeof p, "%s/music_dir.txt", g_data);
            FILE *f = fopen(p, "r");
            if (f) { if (fgets(d, sizeof d, f)) d[strcspn(d, "\r\n")] = 0; fclose(f); }
            struct stat st;
            if (d[0] && stat(d, &st) == 0 && S_ISDIR(st.st_mode)) snprintf(g_music, sizeof g_music, "%s", d);
        }
    } else {
        const char *d = getenv("OD2_DATA");
        if (d && *d) snprintf(g_data, sizeof g_data, "%s", d); else plat_data_dir(g_data, sizeof g_data);
        g_music[0] = 0;
        if (arg_music) snprintf(g_music, sizeof g_music, "%s", arg_music);
        else if (getenv("OD2_MUSIC") && *getenv("OD2_MUSIC")) snprintf(g_music, sizeof g_music, "%s", getenv("OD2_MUSIC"));
        else {
            char p[1100]; snprintf(p, sizeof p, "%s/music_dir.txt", g_data);
            FILE *f = fopen(p, "r");
            if (f) { if (fgets(g_music, sizeof g_music, f)) g_music[strcspn(g_music, "\r\n")] = 0; fclose(f); }
        }
        if (!g_music[0]) plat_music_dir(g_music, sizeof g_music);
    }
    snprintf(g_cache, sizeof g_cache, "%s/cache", g_data);
    plat_mkdir(g_data); plat_mkdir(g_cache);
}

/* the browser moves to another folder (remembered for next time) */
static void browse_to(const char *dir, const char *select_path) {
    char d[1024]; snprintf(d, sizeof d, "%s", dir);         /* dir may point into g_lib */
    g_bd.move = -1;
    library_reopen(d);
    if (!is_virtual(d)) {                               /* a real folder: remembered for next time */
        snprintf(g_music, sizeof g_music, "%s", d);
        snprintf(g_folder_dir, sizeof g_folder_dir, "%s", d);
        if (!getenv("OD2_TEST")) save_music_dir();
        if (g_ui.fav_base[0] && strncmp(d, g_ui.fav_base, strlen(g_ui.fav_base))) g_ui.fav_base[0] = 0;
    } else g_ui.fav_base[0] = 0;
    g_ui.tab = tab_of_view();
    g_ui.sel = 0; g_ui.scroll = 0;
    if (select_path) {
        for (int i = 0; i < g_lib.n; i++) if (!strcmp(g_lib.e[i].path, select_path)) { g_ui.sel = i; break; }
    } else if (g_lib.n > 1 && g_lib.e[0].kind == LIB_UP) g_ui.sel = 1;  /* the first thing inside */
}

/* desktop: a folder (or a track in it) dropped on the window becomes the music folder */
static void drop_path(const char *p) {
    char dir[1024]; snprintf(dir, sizeof dir, "%s", p);
    struct stat st;
    if (stat(dir, &st) != 0) return;
    if (!S_ISDIR(st.st_mode)) {                       /* a file: use its folder */
        char *s1 = strrchr(dir, '/'), *s2 = strrchr(dir, '\\');
        char *s = s1 > s2 ? s1 : s2; if (!s) return; *s = 0;
    }
    browse_to(dir, NULL);
    g_ui.browser = 1;
    ui_toast("Music folder: %d tracks", g_lib.ntracks);
}
static void load_settings(void) { settings_load(g_data); map_single = !!layout_single_deck(); }

/* ---- offline test mode ----------------------------------------------------
 * OD2_TEST=1 OD2_LOAD_A=file OD2_LOAD_B=file OD2_SECONDS=20
 * OD2_SCRIPT="0:A.play,0:B.play,2:B.sync,19:shot=/tmp/a.png" OD2_WAV=/tmp/o.wav
 */
static SDL_Renderer *g_shot_r; static SDL_Surface *g_shot_s;

/* ---- screen size ------------------------------------------------------------
 * Logical size from the physical one. 720x720 stays 720x720 (1:1). Very
 * short screens (under 400 lines, e.g. 480x320) are drawn at 480 lines with
 * the compact layout; short ones at 600 logical lines and scaled down (640x480 -> 800x600),
 * very tall ones at 720 and scaled up (1920x1080 -> 1280x720), so text keeps a
 * sensible size; the width always follows the screen's shape.
 * Settings > Layout > Text size draws fewer lines and scales them up, for
 * sharp screens where the text comes out small: LARGE halfway to 600 lines,
 * LARGEST at 600, the least the full layout needs (1024x768 -> 912x684 /
 * 800x600). Screens already at 600 lines or fewer stay as they are. */
int g_sw = 720, g_sh = 720;
static int g_phys_w = 720, g_phys_h = 720;          /* the size screen_pick() was last given */
static void layout_size(int w, int h, int text, double *pw, double *ph) {
    /* Keep the shared layout bounded on desktop and handheld alike. */
    double lh = h < 400 ? 480 : h < 600 ? 600 : (h > 900 ? 720 : h), lw = w * lh / h;   /* 480x320 -> 720x480 (compact) */
    if (text > 0 && lh > 600) { double t = text >= 2 ? 600 : (lh + 600) / 2; lw = lw * t / lh; lh = t; }
    if (lw < 640) { lh = lh * 640 / lw; lw = 640; }
    if (lw > 1920) { lh = lh * 1920 / lw; lw = 1920; }
    if (lh > 1200) lh = 1200;
    *pw = lw; *ph = lh;
}
void screen_pick(int w, int h) {
    if (w < 64 || h < 64) { w = 720; h = 720; }
    g_phys_w = w; g_phys_h = h;
    double lw, lh; layout_size(w, h, g_set.text_size, &lw, &lh);
    g_sw = (int)(lw + 0.5); g_sh = (int)(lh + 0.5);
}
int screen_text_pct(int level) {
    double w0, h0, w1, h1;
    layout_size(g_phys_w, g_phys_h, 0, &w0, &h0);
    layout_size(g_phys_w, g_phys_h, level, &w1, &h1);
    return (int)(100 * h0 / h1 + 0.5);
}
static int env_res(int *w, int *h) {
    const char *e = getenv("OD2_RES");
    return e && sscanf(e, "%dx%d", w, h) == 2;
}

static void main_viewport(SDL_Renderer *r) {
    SDL_RenderSetLogicalSize(r, SCREEN_W, SCREEN_H);
#ifdef __IPHONEOS__
    extern void ios_layout(SDL_Renderer *, int, int);
    ios_layout(r, SCREEN_W, SCREEN_H);
#endif
}

static void desktop_resize(SDL_Window *win, SDL_Renderer *r, int w, int h) {
    if (!g_desktop || w < 64 || h < 64) return;
    screen_pick(w, h);
    main_viewport(r);
    ui_init(r);                         /* rebuild size-dependent wave caches */
    od2_log("window resize: %dx%d -> logical %dx%d", w, h, SCREEN_W, SCREEN_H);
    (void)win;
}

static void screenshot(const char *path) {
    if (!g_shot_s) {
        /* sized for Text size NORMAL, the largest layout, so a Text size
         * change later in the run still fits: the shot is its top-left part */
        double w, h; layout_size(g_phys_w, g_phys_h, 0, &w, &h);
        g_shot_s = SDL_CreateRGBSurfaceWithFormat(0, (int)(w + 0.5), (int)(h + 0.5), 32, SDL_PIXELFORMAT_ABGR8888);
        g_shot_r = SDL_CreateSoftwareRenderer(g_shot_s);
        if (ui_init(g_shot_r) != 0) { od2_log("test: ui_init failed"); return; }
    }
    ui_draw(g_shot_r);
    SDL_RenderPresent(g_shot_r);
    stbi_write_png(path, SCREEN_W, SCREEN_H, 4, g_shot_s->pixels, g_shot_s->pitch);
    od2_log("test: screenshot %s", path);
}

static void run_cmd(const char *c) {
    Deck *d = NULL;
    if (c[0] == 'A' && c[1] == '.') { d = &g_eng.deck[0]; c += 2; }
    else if (c[0] == 'B' && c[1] == '.') { d = &g_eng.deck[1]; c += 2; }
    const char *eq = strchr(c, '='); double v = eq ? atof(eq + 1) : 0;
    #define IS(s) (!strncmp(c, s, strlen(s)) && (c[strlen(s)] == 0 || c[strlen(s)] == '='))
    if (d) {
        if (IS("play")) deck_play(d);
        else if (IS("cue")) deck_cue_down(d);
        else if (IS("cueup")) deck_cue_up(d);
        else if (IS("sync")) deck_sync_toggle(d);
        else if (IS("loop")) deck_loop_toggle(d);
        else if (IS("hot")) deck_hot(d,(int)v);
        else if (IS("mem")) deck_perform(d,ACT_MEM_SAVE,1);
        else if (IS("prev")) deck_perform(d,ACT_MEM_PREV,1);
        else if (IS("shift")) {
            int steps=(int)fmax(-12,fmin(12,v));
            deck_perform(d,ACT_SHIFT_RESET,1);
            for (int i=0;i<abs(steps);i++) deck_perform(d,steps>0?ACT_SHIFT_UP:ACT_SHIFT_DOWN,1);
        }
        else if (IS("rev")) deck_perform(d,ACT_REV_TOGGLE,1);
        else if (IS("sliprev")) deck_perform(d,ACT_SLIP_REV,v!=0);
        else if (IS("slip")) deck_perform(d,ACT_SLIP,1);
        else if (IS("roll")) deck_perform(d,ACT_ROLL,1);
        else if (IS("rollup")) deck_perform(d,ACT_ROLL,0);
        else if (IS("in")) deck_perform(d,ACT_LOOP_IN,1);
        else if (IS("out")) deck_perform(d,ACT_LOOP_OUT,1);
        else if (IS("keylock")) deck_keylock_toggle(d);
        else if (IS("tempo")) deck_tempo_nudge(d, v - d->tempo);
        else if (IS("jog")) d->jog = (float)v;
        else if (IS("filter")) { d->filter = (float)v; d->fx_amt[0] = v > 0 ? (float)v : 0; d->fx_amt[1] = v < 0 ? (float)-v : 0; }
        else if (IS("vol")) d->volume = (float)v;
        else if (IS("seek")) deck_seek_seconds(d, v);
        else if (IS("jump")) deck_beat_jump(d, (int)v);
        else if (IS("loopx")) deck_loop_scale(d, (float)v);
        else if (IS("eqhi")) d->eq[0] = (float)v;
        else if (IS("eqmid")) d->eq[1] = (float)v;
        else if (IS("eqlow")) d->eq[2] = (float)v;
        else if (IS("killhi")) d->eq_kill[0] = (int)v;
        else if (IS("killmid")) d->eq_kill[1] = (int)v;
        else if (IS("killlow")) d->eq_kill[2] = (int)v;
        else if (IS("gain")) deck_trim(d, (float)v);
        else if (IS("mute")) { int q = (int)v; if (q >= 0 && q < NSTEMS) d->stem_mute[q] = !d->stem_mute[q]; }
        else if (IS("stemvol")) { int q = (int)v; if (q >= 0 && q < NSTEMS) d->stem_vol[q] = (float)(v - q); }   /* "2.5" = stem 2 at 0.5 */
        else if (IS("hc")) deck_hotcue(d, (int)v - 1);
        else if (IS("hcclear")) deck_hotcue_clear(d, (int)v - 1);
        else if (IS("hcmode")) g_set.hc_mode[d->id] = (int)v;
        else if (IS("hclog")) {
            char b[256]; int n = 0;
            for (int i = 0; i < NHOTCUES; i++) n += snprintf(b + n, sizeof b - n, " %d:%.3f", i + 1, d->hotcue[i]);
            od2_log("hclog %c: pos %.3f playing %d loop %d |%s", 'A' + d->id, d->pos / (d->track ? d->track->rate : 1), d->playing, d->loop_on, b);
        }
    } else if (IS("xfade")) g_eng.xfade = (float)v;
    else if (IS("click")) { int x=(int)v/10000, y=(int)v%10000; player_click(x,y,1); player_click(x,y,0); }
    else if (IS("finger") && eq) {
        int id; char phase; float x,y;
        if (sscanf(eq+1, "%d_%c_%f_%f", &id, &phase, &x, &y) == 4) {
            SDL_TouchFingerEvent e = { .touchId=1, .fingerId=id, .timestamp=SDL_GetTicks(),
                .type=phase=='d' ? SDL_FINGERDOWN : phase=='u' ? SDL_FINGERUP : SDL_FINGERMOTION,
                .x=x, .y=y };
            wave_touch(&e);
            continuous(0);
            od2_log("touch %d%c A %.3f jog %.2f B %.3f jog %.2f",id,phase,
                deck_seconds(&g_eng.deck[0]),g_eng.deck[0].jog,deck_seconds(&g_eng.deck[1]),g_eng.deck[1].jog);
        }
    }
    else if (IS("tags") && g_eng.deck[0].track) {
        const Track *t=g_eng.deck[0].track;
        od2_log("Deck tags %s / %s / %s",t->title,t->artist,t->key);
    }
    else if (IS("bankstate")) {
        Deck *a=g_eng.deck;
        od2_log("mask=%u memory=%d bpm=%.2f grid=%.3f loop=%d slip=%d pos=%.3f",a->cues.mask,a->cues.count,
            deck_bpm(a),a->track?a->track->first_beat:0,a->loop_on,!!a->slipping,deck_seconds(a));
    }
    else if (IS("browser")) g_ui.browser = (int)v;
    else if (IS("select")) g_ui.select_held = (int)v;
    else if (IS("start")) g_ui.start_held = (int)v;
    else if (IS("zoom")) g_ui.zoom = (float)v;
    else if (IS("sel")) g_ui.sel = (int)v;
    else if (IS("settings")) { if (!v && g_ui.settings) settings_close(); else g_ui.settings = (int)v; }
    else if (IS("waitlib")) { for (int i = 0; i < 1500 && !atomic_load(&g_lib.done); i++) SDL_Delay(20); }
    else if (IS("bpmrange")) { folder_range_set(g_lib.root, (int)v); g_ui.reanalyse = 1; }
    else if (IS("sort")) browser_sort((int)v);
    /* browser tests: press=<button>, hold / unhold=<button>, tab=n, search=text, plnew=name,
     * pladd=name (the highlighted row), fav, bmenu, bpick, bcols, bkeys=text, bmove, dsel=n */
    else if (IS("press") && eq && eq[1] >= '0' && eq[1] <= '9') {
        int b = (int)v; if (b >= 0 && b < B_COUNT) { press(b); release(b); }
    } /* named buttons use the press/release handler below */
    else if (IS("hold")) { int b = (int)v; if (b >= 0 && b < B_COUNT) { g_held[b] = 1; g_ui.select_held = g_held[B_SELECT]; } }
    else if (IS("unhold")) { int b = (int)v; if (b >= 0 && b < B_COUNT) { g_held[b] = 0; g_ui.select_held = g_held[B_SELECT]; } }
    else if (IS("tab")) browser_tab((int)v);
    else if (IS("search")) library_filter(eq ? eq + 1 : "");
    else if (IS("plnew")) plist_create(eq ? eq + 1 : "TEST", NULL, 0);
    else if (IS("pladd")) { LibEntry *r = cur_row(); if (r && r->kind == LIB_TRACK) list_add(eq ? eq + 1 : PREP_LIST, r->path); }
    else if (IS("fav")) browser_fav();
    else if (IS("bmenu")) open_menu();
    else if (IS("bpick")) open_picker();
    else if (IS("bcols")) open_cols();
    else if (IS("bkeys")) open_keyboard(KP_NEWPL, eq ? eq + 1 : NULL);
    else if (IS("bmove")) start_move();
    else if (IS("type")) { if (keys_open()) keyboard_type(eq ? eq + 1 : ""); }
    else if (IS("dirgo")) recdir_go(eq ? eq + 1 : "");
    else if (IS("submap")) { for (int a = 1; a < NACT; a++) if (eq && !strcmp(mapping_action_key(a), eq + 1)) g_ui.sub_sel = a; }
    else if (IS("dsel")) g_bd.sel = (int)v;
    else if (IS("played")) { for (int i = 0, c = 0; i < g_lib.n; i++) if (g_lib.e[i].kind == LIB_TRACK && c++ == (int)v) library_mark_played(g_lib.e[i].path); }
    else if (IS("setsel")) g_ui.set_sel = (int)v;
    else if (IS("settab")) { g_ui.set_tab = (int)v; g_ui.set_sel = g_ui.set_scroll = 0; }
    else if (IS("xcurve")) { g_set.xcurve = (int)v; g_eng.xcurve = (int)v; }
    else if (IS("pq")) { g_set.play_quant = (int)v; g_eng.play_quant = (int)v; }
    else if (IS("outmode")) { g_set.out_mode = (int)v; audio_apply_routing(); }
    else if (IS("pflA")) g_eng.pfl[0] = (int)v;
    else if (IS("pflB")) g_eng.pfl[1] = (int)v;
    else if (IS("kbhints")) g_ui.kb_hints = (int)v;
    else if (IS("fn")) fn_source(FN_KEYBOARD, v != 0);
    else if (IS("eqstate")) od2_log("eqstate: A kill %d %d %d | B kill %d %d %d",
        g_eng.deck[0].eq_kill[0], g_eng.deck[0].eq_kill[1], g_eng.deck[0].eq_kill[2],
        g_eng.deck[1].eq_kill[0], g_eng.deck[1].eq_kill[1], g_eng.deck[1].eq_kill[2]);
    else if (IS("stickAx") || IS("stickAy") || IS("stickBx") || IS("stickBy")) {
        g_fake_on = 1; g_fake_axis[(c[5] == 'B') * 2 + (c[6] == 'y')] = (float)v;
    }
    else if (IS("map")) {                              /* map=LAYER*100+BUTTON*... test helper: see docs */
        int layer = (int)v / 10000, b = ((int)v / 100) % 100, a = (int)v % 100;
        if (layer >= 0 && layer < NLAYERS && b >= 0 && b < B_COUNT && a >= 0 && a < NACT) g_pad_map[layer][b] = a;
    }
    else if (IS("hpauto")) { g_set.hp_auto = (int)v; g_eng.hp_auto = (int)v; }
    else if (IS("cuemix")) { g_set.cue_mix = (int)v; g_eng.cue_mix = v / 100.f; }
    else if (IS("cuelvl")) { g_set.cue_level = (int)v; g_eng.cue_level = v / 100.f; }
    else if (IS("mono")) { g_set.master_mono = (int)v; g_eng.master_mono = (int)v; }
    else if (IS("subsel")) g_ui.sub_sel = (int)v;
    else if (IS("sub")) { g_ui.sub = (int)v; g_ui.sub_sel = 0; }
    else if (!strncmp(c, "midi=", 5)) {               /* midi=90 24 64: raw bytes in hex */
        uint8_t mb[64]; int mn = 0; const char *p = c + 5;
        while (*p && mn < 64) { char *e2; long x = strtol(p, &e2, 16); if (e2 == p) break; mb[mn++] = (uint8_t)x; p = e2; while (*p == ' ' || *p == '_') p++; }
        mapping_midi_inject(mb, mn);
    }
    else if (IS("autogain")) { g_set.ag_on = (int)v; g_eng.ag_on = (int)v; }
    else if (IS("mautogain")) { g_set.mg_on = (int)v; g_eng.mg_on = (int)v; }
    else if (IS("mgain")) master_manual((float)v);
    else if (IS("master")) od2_log("master: short-term %.2f LUFS (before gain), auto %+.2f dB, manual %+.2f dB", g_eng.mg_lufs, g_eng.mg_auto, g_eng.master_db);
    else if (IS("gains")) od2_log("gains: A auto %+.2f total %+.2f (lufs %.2f loud %.2f ok %d) | B auto %+.2f total %+.2f (lufs %.2f loud %.2f ok %d)",
        g_eng.deck[0].ag_ui, g_eng.deck[0].gain_ui, g_eng.deck[0].track ? g_eng.deck[0].track->lufs : 0, g_eng.deck[0].track ? g_eng.deck[0].track->lufs_loud : 0, g_eng.deck[0].track ? atomic_load(&g_eng.deck[0].track->loud_ok) : 0,
        g_eng.deck[1].ag_ui, g_eng.deck[1].gain_ui, g_eng.deck[1].track ? g_eng.deck[1].track->lufs : 0, g_eng.deck[1].track ? g_eng.deck[1].track->lufs_loud : 0, g_eng.deck[1].track ? atomic_load(&g_eng.deck[1].track->loud_ok) : 0);
    else if (IS("controlstate")) od2_log("controls: jog %.2f midi %.2f tempo %.3f level %.2f mixer %d",
        g_eng.deck[0].jog,mapping_jog(0),g_eng.deck[0].tempo,g_eng.deck[0].volume,g_ui.mixer_open);
    else if (IS("mixstate")) od2_log("mixstate: mode %d sel %d %d | A vol %.3f eq %.3f %.3f %.3f | B vol %.3f eq %.3f %.3f %.3f | mixer %d",
        g_ui.mixmode, mixmode_control(0, g_ui.mixmode_sel[0]), mixmode_control(1, g_ui.mixmode_sel[1]),
        g_eng.deck[0].volume, g_eng.deck[0].eq[0], g_eng.deck[0].eq[1], g_eng.deck[0].eq[2],
        g_eng.deck[1].volume, g_eng.deck[1].eq[0], g_eng.deck[1].eq[1], g_eng.deck[1].eq[2], g_ui.mixer_open);
    else if (IS("midifxA")) g_midi_fx[0] = (float)v;
    else if (IS("rawdz")) od2_log("rawdz: %.2f -> %.2f (dead zone %d %%)", v, dead_zone((float)v), stick_deadzone());
    else if (IS("fxp_object_file")) { fxparam_choose(eq ? eq + 1 : ""); impbank_file_sync(); }
    else if (IS("fxdir")) { char v[128]; fx_page_row_value(4, v, sizeof v); od2_log("fxdir: %s", v); }   /* on RESPONSE's page */
    else if (IS("fxsound")) {                         /* RESPONSE's Sound row, its key and the first line under the page */
        char v[FXP_NAME]; fxparam_row_value(FX_OBJECT, 3, v, sizeof v);
        const char *h = fxparam_help(FX_OBJECT, 0);
        od2_log("fxsound: %s | key %d | help %s", v, fxparam_sound_key(), h ? h : "");
    }
    else if (!strncmp(c, "fxp_", 4) && eq) {          /* fxp_<effect>_<what>=N, as in settings.conf */
        char k[64]; snprintf(k, sizeof k, "%.*s", (int)(eq - c), c); fxparam_load(k, (int)v);
    }
    else if (IS("vols")) od2_log("vols: A %.3f B %.3f xfade %.3f midi_fx %.2f %.2f", g_eng.deck[0].volume, g_eng.deck[1].volume, g_eng.xfade, g_midi_fx[0], g_midi_fx[1]);
    else if (IS("cbload")) {                          /* for measurements on the handheld */
        long n = atomic_load(&g_eng.cb_reset) ? 0 : g_eng.cb_n;     /* 0: no block since */
        od2_log("cbload: avg %.1f %% max %.1f %%", n ? g_eng.cb_sum * 100 / n : 0, n ? g_eng.cb_peak * 100 : 0);
        atomic_store(&g_eng.cb_reset, 1);
    }
    else if (IS("fxstate")) od2_log("fxstate: A up %.2f dn %.2f lock %d/%d | B up %.2f dn %.2f lock %d/%d",
        g_eng.deck[0].fx_amt[0], g_eng.deck[0].fx_amt[1], g_ui.fx_lock[0][0], g_ui.fx_lock[0][1],
        g_eng.deck[1].fx_amt[0], g_eng.deck[1].fx_amt[1], g_ui.fx_lock[1][0], g_ui.fx_lock[1][1]);
    else if (IS("state")) od2_log("state: A play %d keylock %d hpf %d sync %d loop %d | B play %d keylock %d sync %d | xfade %.2f zoom %g quant %d | browser %d pfl %d",
                                  g_eng.deck[0].playing, g_eng.deck[0].keylock, g_eng.deck[0].hpf_lock, g_eng.deck[0].sync, g_eng.deck[0].loop_on,
                                  g_eng.deck[1].playing, g_eng.deck[1].keylock, g_eng.deck[1].sync, g_eng.xfade, g_ui.zoom, g_eng.quantize, g_ui.browser, g_eng.pfl[0]);
    else if (IS("range")) { g_set.range_pct = (int)v; for (int k = 0; k < 2; k++) g_eng.deck[k].range = v / 100.0; }
    else if (IS("skin")) { ui_legacy_skin((int)v, &g_set.skin, &g_set.palette); ui_apply_look(); }   /* 1.1 numbers */
    else if (IS("look")) { g_set.skin = (int)v; ui_apply_look(); }
    else if (IS("pal")) { g_set.palette = (int)v; ui_apply_look(); }
    else if (IS("wave")) { g_set.wave = (int)v; ui_apply_look(); }
    else if (IS("bg")) g_set.backdrop = (int)v;                    /* FRUTIGER AERO background, BACKDROP_* */
    else if (IS("fxAu")) g_eng.fx_type[0][0] = g_set.fx[0][0] = (int)v;
    else if (IS("fxAd")) g_eng.fx_type[0][1] = g_set.fx[0][1] = (int)v;
    else if (IS("fxBu")) g_eng.fx_type[1][0] = g_set.fx[1][0] = (int)v;
    else if (IS("fxBd")) g_eng.fx_type[1][1] = g_set.fx[1][1] = (int)v;
    else if (IS("hpfA")) deck_hpf_toggle(&g_eng.deck[0]);
    else if (IS("hpfB")) deck_hpf_toggle(&g_eng.deck[1]);
    else if (IS("bench")) {
        /* draw N frames as fast as possible; report ms per frame. Needs a
         * shot= earlier in the script (it creates the offscreen renderer). */
        if (!g_shot_r) { od2_log("bench: put a shot= before bench= (no renderer yet)"); return; }
        int nf = (int)v; double t0 = now_seconds();
        static float bb[1470 * 2];
#ifdef OD2_DRAWCOUNT
        memset(&g_drawcount, 0, sizeof g_drawcount);
#endif
        for (int i = 0; i < nf; i++) { engine_render(bb, 1470); ui_draw(g_shot_r); SDL_RenderPresent(g_shot_r); }
        od2_log("bench: %d frames, %.3f ms/frame", nf, (now_seconds() - t0) * 1000 / nf);
#ifdef OD2_DRAWCOUNT
        double scr = (double)SCREEN_W * SCREEN_H * nf;
        od2_log("drawcount: per frame %.0f calls (%.0f fills, %.0f blended fills, %.0f textures, %.0f geometry) -- "
                "%.2f screens of pixels (fills %.2f, blended %.2f, textures %.2f, geometry %.2f)",
                g_drawcount.calls / (double)nf, g_drawcount.fills / (double)nf, g_drawcount.blends / (double)nf, g_drawcount.copies / (double)nf, g_drawcount.geoms / (double)nf,
                (g_drawcount.px_fill + g_drawcount.px_blend + g_drawcount.px_copy + g_drawcount.px_geom) / scr, g_drawcount.px_fill / scr, g_drawcount.px_blend / scr, g_drawcount.px_copy / scr, g_drawcount.px_geom / scr);
#endif
    }
    else if (IS("resize") && eq && g_shot_r) {
        /* Reuse the output surface for smaller logical windows. */
        int w,h;
        if (sscanf(eq+1,"%dx%d",&w,&h)==2 && w>=640 && h>=600 &&
            w<=g_shot_s->w && h<=g_shot_s->h)
            desktop_resize(NULL,g_shot_r,w,h);
    }
    else if (IS("shot")) screenshot(eq + 1);
    else if (IS("shotB")) {
        static SDL_Renderer *r2;
        static SDL_Surface *s2;
        SDL_Renderer *r1=g_shot_r; SDL_Surface *s1=g_shot_s;
        g_shot_r=r2; g_shot_s=s2; ui_screen(1);
        screenshot(eq+1);
        r2=g_shot_r; s2=g_shot_s;
        g_shot_r=r1; g_shot_s=s1; ui_screen(0);
    }
    else if (IS("wait")) { SDL_Delay((Uint32)v); continuous(0); }     /* real time passes (button holds) */
    else if (IS("editor")) { int ti = -1; for (int i = 0, c = 0; i < g_lib.n; i++) if (g_lib.e[i].kind == LIB_TRACK && c++ == (int)v) { ti = i; break; }
        if (ti >= 0) { editor_open(g_lib.e[ti].path, g_cache); for (int i = 0; i < 400 && atomic_load(&g_ed.t->decode_state) == 0; i++) SDL_Delay(20); editor_poll(); } }
    else if (IS("edclose")) editor_close();
    else if (IS("edshift")) editor_shift_ms(v);
    else if (IS("edbpm")) editor_bpm_set(v);
    else if (IS("edbeat")) editor_seek_beats((int)v);
    else if (IS("edlog")) { if (g_ed.t) od2_log("edlog: bpm %.4f first_beat %.4f pos %.4f", g_ed.t->bpm, g_ed.t->first_beat, editor_pos()); }
    else if (IS("edseek")) editor_seek(v);
    else if (IS("edzoom")) g_ed.zoom = (float)v;
    else if (!strncmp(c, "press=", 6) || !strncmp(c, "release=", 8)) {
        const char *nm = strchr(c, '=') + 1;
        for (int i = 0; i < B_COUNT; i++) if (!strcmp(BNAME[i], nm)) { if (c[0] == 'p') press(i); else release(i); }
    }
    const char *m = deck_message(); if (m) { od2_log("msg: %s", m); ui_toast("%s", m); }
}

/* per-folder data (BPM ranges, played marks); a 1.0 global BPM range becomes the music folder's */
static void library_setup(void) {
    library_data_dir(g_data);
    playlist_init(g_data, g_music);
    if (g_set.bpm_range && !folder_range(g_music, NULL, 0)) folder_range_set(g_music, g_set.bpm_range);
    g_set.bpm_range = 0;
}

/* the manual deck GAIN, remembered per track: written 1 s after the last change */
static void gain_persist(void) {
    static const Track *t0[2]; static float saved[2], last[2]; static double changed_at[2];
    if (g_eng.ag_trim_mode != TRIM_PER_TRACK) return;
    double now = now_seconds();
    for (int k = 0; k < 2; k++) {
        Deck *d = &g_eng.deck[k];
        if (d->track != t0[k]) { t0[k] = d->track; saved[k] = last[k] = d->trim_db; continue; }
        if (!d->track) continue;
        if (d->trim_db != last[k]) { last[k] = d->trim_db; changed_at[k] = now; }
        if (last[k] != saved[k] && now - changed_at[k] > 1.0) { gain_override_save(g_cache, d->track->path, last[k]); saved[k] = last[k]; }
    }
}

/* played this set: 30 s on the master (deck playing, fader and crossfader open) */
static void played_update(float dt) {
    static const Track *seen[2]; static float aired[2]; static int marked[2];
    float pa, pb; xfade_gains(g_eng.xcurve, g_eng.xfade, &pa, &pb);
    if (layout_single_deck()) { pa = 1; pb = 0; }
    for (int k = 0; k < 2; k++) {
        Deck *d = &g_eng.deck[k];
        if (d->track != seen[k]) { seen[k] = d->track; aired[k] = 0; marked[k] = 0; }
        if (!d->track || marked[k] || !d->playing || d->follow) continue;   /* (a client's copy is not on the master) */
        if (d->volume * d->volume * (k ? pb : pa) < 0.1f) continue;
        aired[k] += dt;
        if (aired[k] >= 30) {
            marked[k] = 1; library_mark_played(d->track->path);
            if (g_set.prep_autoremove) list_remove(PREP_LIST, d->track->path);
        }
    }
}

static int run_test(void) {
    SDL_Init(0);
    g_touch = envi("OD2_TEST_TOUCH", g_touch);
    { int w = 720, h = 720; env_res(&w, &h); screen_pick(w, h); }
    setup_paths(NULL);
    engine_open(envi("OD2_RATE", 44100), 512, 1);
    load_settings();
    screen_pick(g_phys_w, g_phys_h);                   /* again, with the saved Text size */
    if (g_set.text_size) od2_log("text size %d: layout %dx%d", g_set.text_size, SCREEN_W, SCREEN_H);
    if (envi("OD2_TEST_DESKTOP", 0)) {
        int w = 1280, h = 800;
        env_res(&w, &h);
        g_desktop = g_ui.kb_hints = 1;
        screen_pick(w, h);
    }
    if (getenv("OD2_SKIN")) ui_legacy_skin(envi("OD2_SKIN", 0), &g_set.skin, &g_set.palette);   /* 1.1 numbers */
    if (getenv("OD2_LOOK")) g_set.skin = envi("OD2_LOOK", 0);
    if (getenv("OD2_PAL")) g_set.palette = envi("OD2_PAL", 0);
    if (getenv("OD2_WAVE")) g_set.wave = envi("OD2_WAVE", 0);
    if (getenv("OD2_BACKDROP")) g_set.backdrop = envi("OD2_BACKDROP", 0);
    ui_apply_look();
    mapping_load(g_data);
    library_setup();
    library_open(g_music, g_cache, g_eng.rate);
    if (envi("OD2_WAIT_LIBRARY", 0)) while (!atomic_load(&g_lib.done)) SDL_Delay(50);
    const char *la = getenv("OD2_LOAD_A"), *lb = getenv("OD2_LOAD_B");
    if (la) { deck_load(&g_eng.deck[0], track_load(la, g_eng.rate, g_cache, 1)); g_pending_cue[0] = 1; }
    if (lb && g_set.single==1) guide_select(lb,strrchr(lb,'/')?strrchr(lb,'/')+1:lb);
    if (lb && g_set.single==2 && getenv("OD2_TEST_GUIDE")) {
        AnalysisResult r={0};
        if (!cache_load(g_cache,lb,&r) && r.wave_cols>0) {
            peer_guide.valid=1; peer_guide.detected_key=r.key; peer_guide.bpm=r.bpm; peer_guide.phase=(16-r.first_beat)*r.bpm/60;
            library_tags(lb,peer_guide.title,sizeof peer_guide.title,peer_guide.artist,sizeof peer_guide.artist,peer_guide.key,sizeof peer_guide.key);
            cover_load(&peer_guide.cover,lb);
            for (int k=0;k<GUIDE_BINS;k++) {
                int j=(int)((k/50.+8)*WAVE_CPS);
                for (int band=0;band<NBANDS && j<r.wave_cols;band++)
                    if (r.wave[j*NBANDS+band]>peer_guide.wave[k]) peer_guide.wave[k]=r.wave[j*NBANDS+band];
            }
            free(r.wave);
        }
    }
    if (lb && !layout_single_deck()) { deck_load(&g_eng.deck[1], track_load(lb, g_eng.rate, g_cache, 1)); g_pending_cue[1] = 1; }
    for (int i = 0; i < 2000; i++) {
        int busy = 0;
        for (int k = 0; k < 2; k++) if (g_eng.deck[k].track && atomic_load(&g_eng.deck[k].track->decode_state) == 0) busy = 1;
        if (!busy) break;
        SDL_Delay(20);
    }
    if (envi("OD2_WAIT_ANALYSIS", 0))                  /* screenshots of finished decks: wait for BPM / grid / waveform (2 min at most) */
        for (int i = 0; i < 6000; i++) {
            int busy = 0;
            for (int k = 0; k < 2; k++) { Track *t = g_eng.deck[k].track; if (t && atomic_load(&t->decode_state) >= 0 && !atomic_load(&t->analysed)) busy = 1; }
            if (!busy) break;
            SDL_Delay(20);
        }
    apply_pending_cues();

    char script[4096]; snprintf(script, sizeof script, "%s", envs("OD2_SCRIPT", ""));
    struct { double t; char c[256]; } cmds[128]; int nc = 0;
    for (char *tok = strtok(script, ","); tok && nc < 128; tok = strtok(NULL, ",")) {
        char *col = strchr(tok, ':'); if (!col) continue;
        *col = 0; cmds[nc].t = atof(tok); snprintf(cmds[nc].c, sizeof cmds[nc].c, "%s", col + 1); nc++;
    }
    double dur = envf("OD2_SECONDS", 10);
    FILE *wav = getenv("OD2_WAV") ? fopen(getenv("OD2_WAV"), "wb") : NULL;
    if (wav) { char h[44] = {0}; fwrite(h, 1, 44, wav); }
    int arr_ch = envi("OD2_ARR_CH", 2);
    FILE *arr = getenv("OD2_WAV_ARR") ? fopen(getenv("OD2_WAV_ARR"), "wb") : NULL;
    if (arr) { char h[44] = {0}; fwrite(h, 1, 44, arr); }
    float buf[512 * 2]; int16_t s16[512 * 2];
    double t = 0, next_log = 0; int ci = 0; long frames_out = 0; int silent_blocks = 0, playing_blocks = 0;
    while (t < dur) {
        while (ci < nc && cmds[ci].t <= t) run_cmd(cmds[ci++].c);
        if (g_ui.relayout) {                           /* Text size changed in Settings */
            g_ui.relayout = 0; screen_pick(g_phys_w, g_phys_h);
            if (g_shot_r) ui_init(g_shot_r);           /* the shot surface fits any Text size */
            od2_log("text size %d: layout %dx%d", g_set.text_size, SCREEN_W, SCREEN_H);
        }
        if (!remote_library_client()) editor_poll();
        mapping_midi_poll();
        rec_tick();
        static int was_playing[2];
        engine_render(buf, 512);
        for (int k = 0; k < 2; k++) {              /* phase at the moment a deck starts */
            Deck *d = &g_eng.deck[k], *o = &g_eng.deck[!k];
            if (d->playing && !was_playing[k] && o->playing && deck_bpm(d) > 0 && deck_bpm(o) > 0) {
                double e = deck_beat_phase(o) - deck_beat_phase(d); e -= floor(e + 0.5);
                od2_log("start: deck %c starts %+.1f ms off deck %c's beat", 'A' + k, e * 60000 / deck_bpm(o), 'A' + !k);
            }
            was_playing[k] = d->playing;
        }
        float pk = 0;
        for (int i = 0; i < 1024; i++) { float v = buf[i]; if (fabsf(v) > pk) pk = fabsf(v); s16[i] = (int16_t)lrintf(v * 32767); }
        if (g_eng.deck[0].playing || g_eng.deck[1].playing) { playing_blocks++; if (pk < 1e-4f) silent_blocks++; }
        if (wav) fwrite(s16, 2, 1024, wav);
        if (arr) {                                    /* the device-arranged output, OD2_WAV_ARR channels */
            static float ab[512 * 8]; static int16_t a16[512 * 8];
            engine_arrange(ab, buf, engine_cue_buffer(), 512, arr_ch);
            for (int i = 0; i < 512 * arr_ch; i++) a16[i] = (int16_t)lrintf(fmaxf(-1.f, fminf(1.f, ab[i])) * 32767);
            fwrite(a16, 2, (size_t)512 * arr_ch, arr);
        }
        frames_out += 512;
        t += 512.0 / g_eng.rate;
        {   /* OD2_PACE=N: N simulated seconds per real second (background threads keep up) */
            static double pace = -1, wall0;
            if (pace < 0) { pace = envf("OD2_PACE", 0); wall0 = now_seconds(); }
            if (pace > 0) { double ahead = t / pace - (now_seconds() - wall0); if (ahead > 0.001) SDL_Delay((Uint32)(ahead * 1000)); }
        }
        if (g_fake_on) continuous((float)(512.0 / g_eng.rate));   /* stick tests: run the stick handling */
        played_update((float)(512.0 / g_eng.rate));
        if (t >= next_log) {
            next_log += 1;
            Deck *A = &g_eng.deck[0], *B = &g_eng.deck[1];
            double e = deck_beat_phase(B) - deck_beat_phase(A); e -= floor(e + 0.5);
            od2_log("t=%5.1f  A %6.2fs %6.2f BPM %s%s | B %6.2fs %6.2f BPM %s%s | B-A %+6.1f ms  pll %.4f",
                    t, deck_seconds(A), deck_bpm(A), A->playing ? "PLAY" : "    ", A->keylock ? " MT" : "",
                    deck_seconds(B), deck_bpm(B), B->playing ? "PLAY" : "    ", B->sync ? " SYNC" : "",
                    deck_bpm(A) > 0 ? e * 60000 / deck_bpm(A) : 0, B->pll);
        }
        for (int k = 0; k < 2; k++) { g_ui.vu[k] = fmaxf(g_eng.deck[k].vu, g_ui.vu[k] * 0.9f); g_eng.deck[k].vu = 0; }
    }
    while (ci < nc) run_cmd(cmds[ci++].c);
    od2_log("test: %d playing blocks, %d silent (dropouts)", playing_blocks, silent_blocks);
    if (wav) {
        uint32_t data = frames_out * 4, riff = 36 + data, sr = g_eng.rate, br = sr * 4, fmtlen = 16;
        uint16_t pcm = 1, ch = 2, ba = 4, bits = 16;
        fseek(wav, 0, SEEK_SET);
        fwrite("RIFF", 1, 4, wav); fwrite(&riff, 4, 1, wav); fwrite("WAVEfmt ", 1, 8, wav);
        fwrite(&fmtlen, 4, 1, wav); fwrite(&pcm, 2, 1, wav); fwrite(&ch, 2, 1, wav); fwrite(&sr, 4, 1, wav);
        fwrite(&br, 4, 1, wav); fwrite(&ba, 2, 1, wav); fwrite(&bits, 2, 1, wav); fwrite("data", 1, 4, wav); fwrite(&data, 4, 1, wav);
        fclose(wav);
    }
    if (arr) {
        uint32_t data = frames_out * 2 * arr_ch, riff = 36 + data, sr = g_eng.rate, br = sr * 2 * arr_ch, fmtlen = 16;
        uint16_t pcm = 1, ch = (uint16_t)arr_ch, ba = (uint16_t)(2 * arr_ch), bits = 16;
        fseek(arr, 0, SEEK_SET);
        fwrite("RIFF", 1, 4, arr); fwrite(&riff, 4, 1, arr); fwrite("WAVEfmt ", 1, 8, arr);
        fwrite(&fmtlen, 4, 1, arr); fwrite(&pcm, 2, 1, arr); fwrite(&ch, 2, 1, arr); fwrite(&sr, 4, 1, arr);
        fwrite(&br, 4, 1, arr); fwrite(&ba, 2, 1, arr); fwrite(&bits, 2, 1, arr); fwrite("data", 1, 4, arr); fwrite(&data, 4, 1, arr);
        fclose(arr);
    }
    rec_close();                       /* first: whatever comes next, the recording is complete */
    library_close();
    guide_clear();
    engine_close();
    return 0;
}

/* ---- device -------------------------------------------------------------- */

#ifdef __ANDROID__
#include "../platform/android/screen.inc"
#endif
static SDL_Window *secondary;
static SDL_Renderer *second_renderer;

static void close_second(void) {
    if (second_renderer) {
        SDL_DestroyRenderer(second_renderer);
        second_renderer=NULL;
        ui_drop_second();
    }
#ifdef __ANDROID__
    if (frame_b) { presentation_show(0); SDL_FreeSurface(frame_b); frame_b=NULL; }
#endif
    if (secondary) { SDL_DestroyWindow(secondary); secondary=NULL; }
}

static void update_second(int pw,int ph) {
    if (!g_set.dual) { close_second(); return; }
#ifdef __IPHONEOS__
    g_set.dual = 0;
    ui_toast("Use one screen on iPhone");
    return;
#endif
    if (second_renderer) return;
#ifdef __ANDROID__
    if (!presentation_show(1)) { g_set.dual=0; ui_toast("No secondary display detected"); return; }
    frame_b=SDL_CreateRGBSurfaceWithFormat(0,SCREEN_W,SCREEN_H,32,SDL_PIXELFORMAT_RGBA32);
    if (frame_b) second_renderer=SDL_CreateSoftwareRenderer(frame_b);
#else
    int displays=SDL_GetNumVideoDisplays();
    if (!g_desktop && displays<2) {
        g_set.dual=0; ui_toast("No secondary display detected"); return;
    }
    int pos=SDL_WINDOWPOS_CENTERED_DISPLAY(displays>1?1:0);
    Uint32 flags=g_desktop ? SDL_WINDOW_RESIZABLE|SDL_WINDOW_ALLOW_HIGHDPI : SDL_WINDOW_FULLSCREEN_DESKTOP;
    secondary=SDL_CreateWindow("decks4all - Screen B",pos,pos,pw,ph,flags);
    if (secondary) second_renderer=SDL_CreateRenderer(secondary,-1,0);
#endif
    if (second_renderer) {
        SDL_RenderSetLogicalSize(second_renderer,SCREEN_W,SCREEN_H);
        ui_screen(1);
        int ok=ui_init(second_renderer)==0;
        ui_screen(0);
        if (ok) { od2_log("Screen B initialized, layout %d",g_set.dual); return; }
    }
    od2_log("Screen B: %s",SDL_GetError());
    close_second(); g_set.dual=0; ui_toast("Cannot open screen B");
}

/* Settings > Layout > Text size changed: lay both screens out again at once,
 * the same way a desktop window resize does */
static void text_size_apply(SDL_Renderer *r) {
    screen_pick(g_phys_w, g_phys_h);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");    /* now scaled: smooth textures */
    main_viewport(r);
    ui_init(r);
    if (second_renderer) {
        SDL_RenderSetLogicalSize(second_renderer, SCREEN_W, SCREEN_H);
        ui_screen(1); ui_init(second_renderer); ui_screen(0);
    }
    od2_log("text size %d: layout %dx%d", g_set.text_size, SCREEN_W, SCREEN_H);
}

int main(int argc, char **argv) {
    if (getenv("OD2_TEST")) return run_test();
    /* command line (desktop): [--size WxH] [--fullscreen] [music folder] */
    const char *arg_music = NULL, *arg_size = NULL; int arg_full = -1;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--size") && i + 1 < argc) arg_size = argv[++i];
        else if (!strcmp(argv[i], "--fullscreen")) arg_full = 1;
        else if (!strcmp(argv[i], "--window")) arg_full = 0;
        else if (!strncmp(argv[i], "-psn", 4)) continue;   /* macOS Finder adds this */
        else if (argv[i][0] != '-') arg_music = argv[i];
    }
    g_desktop = plat_desktop();
#ifdef __IPHONEOS__
    arg_music = NULL;  /* Xcode launch arguments are not music paths. */
    int background = 0;
#endif
    if (g_desktop) {                               /* log next to the settings, not the terminal */
        char d[1024], p[1100];
        const char *e = getenv("OD2_DATA");
        if (e && *e) snprintf(d, sizeof d, "%s", e); else plat_data_dir(d, sizeof d);
        plat_mkdir(d); snprintf(p, sizeof p, "%s/log.txt", d);
        if (!getenv("OD2_LOG_STDERR")) freopen(p, "w", stderr);
        setvbuf(stderr, NULL, _IOLBF, 0);
    }
    od2_log("decks4all %s (%s)", OD2_VERSION, g_desktop ? "desktop" : "handheld");
    g_start = now_seconds();
#ifdef __SWITCH__
    plat_start();
#endif
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_RENDER_BATCHING, "1");
    SDL_SetHint(SDL_HINT_VIDEO_DOUBLE_BUFFER, "1");
    /* Pad: on ROCKNIX the launcher passes the firmware's own button map
     * (OD2_BTN_*), read natively. Everywhere else (Knulli, muOS, ArkOS,
     * AmberELEC, CrossMix, ... and desktops) the pad is opened as an SDL game
     * controller with PortMaster's mapping for the device
     * (SDL_GAMECONTROLLERCONFIG), which names buttons by POSITION -- so the
     * layout is right on the first try on any handheld PortMaster knows.
     * OD2_PAD=native / gc in pad.conf forces one or the other. */
    g_pad_native = pad_native();
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_JOYSTICK | SDL_INIT_EVENTS
                 | (g_pad_native ? 0 : SDL_INIT_GAMECONTROLLER)) != 0) {
        od2_log("SDL_Init: %s", SDL_GetError()); return 1;
    }
    setup_paths(arg_music);
    od2_log("paths: music %s, data %s", g_music, g_data);
    pad_config();
    int audio_ok = engine_open(envi("OD2_RATE", 44100), envi("OD2_BLOCK", 512), 0) == 0;
    /* Android used to force single deck; now all platforms default to double deck */
    load_settings();
    mapping_load(g_data);
    if (g_set.out_mode != OUT_STEREO || g_set.out_dev[0] || g_set.cue_dev[0]) {
        audio_apply_routing();
        audio_ok=g_eng.dev!=0;
    }
    library_setup();
    library_open(g_music, g_cache, g_eng.rate);

    int pw = 720, ph = 720;                         /* physical screen (handheld) / window (desktop) */
#ifdef __SWITCH__
    pw = 1280;                                      /* any other shape is stretched to the screen */
#endif
    SDL_DisplayMode dm;
    int have_dm = SDL_GetDesktopDisplayMode(0, &dm) == 0 && dm.w > 0 && dm.h > 0
                  && strcmp(SDL_GetCurrentVideoDriver(), "dummy");
    int full = g_desktop ? (arg_full >= 0 ? arg_full : envi("OD2_FULLSCREEN", 0)) : envi("OD2_FULLSCREEN", 1);
    if (arg_size && sscanf(arg_size, "%dx%d", &pw, &ph) == 2) {}
    else if (env_res(&pw, &ph)) {}
    else if (g_desktop && !full) {                  /* a 720x720 window, smaller on short desktops */
        if (have_dm && dm.h < 820) pw = ph = dm.h * 85 / 100;
    } else if (have_dm) { pw = dm.w; ph = dm.h; }
    screen_pick(pw, ph);
    od2_log("screen: %dx%d, layout %dx%d", pw, ph, SCREEN_W, SCREEN_H);
    if (SCREEN_W != pw || SCREEN_H != ph || g_desktop) SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
    Uint32 wf = SDL_WINDOW_SHOWN | (full ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0)
              | (g_desktop ? SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI : 0);
    SDL_Window *win = SDL_CreateWindow("decks4all", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, pw, ph, wf);
    if (!win) { od2_log("window: %s", SDL_GetError()); return 1; }
    SDL_Renderer *r = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!r) r = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    if (!r) { od2_log("renderer: %s", SDL_GetError()); return 1; }
    SDL_RendererInfo ri; SDL_GetRendererInfo(r, &ri);
    int ow, oh; SDL_GetRendererOutputSize(r, &ow, &oh);
    od2_log("video: driver %s, renderer %s, output %dx%d", SDL_GetCurrentVideoDriver(), ri.name, ow, oh);
    main_viewport(r);
    SDL_ShowCursor(g_desktop ? SDL_ENABLE : SDL_DISABLE);
    if (g_desktop) SDL_SetWindowMinimumSize(win, 360, 300);
    if (ui_init(r) != 0) { od2_log("ui init failed"); return 1; }

    if (!g_pad_native) {
        for (int i = 0; i < SDL_NumJoysticks() && !g_gc; i++)
            if (SDL_IsGameController(i)) g_gc = SDL_GameControllerOpen(i);
        if (g_gc) {
            char *m = SDL_GameControllerMapping(g_gc);
            od2_log("pad: %s (game controller, by position)  mapping: %s", SDL_GameControllerName(g_gc), m ? m : "?");
            SDL_free(m);
            pad_guide_check();
        }
    }
    if (!g_gc && SDL_NumJoysticks() > 0) {
        g_joy = SDL_JoystickOpen(0);
        if (g_joy) od2_log("pad: %s, %d buttons, %d axes, %d hats (native%s)", SDL_JoystickName(g_joy),
                           SDL_JoystickNumButtons(g_joy), SDL_JoystickNumAxes(g_joy), SDL_JoystickNumHats(g_joy),
                           g_pad_native ? ", firmware map" : ", no SDL mapping: default indices -- see pad.conf");
    } else if (!g_gc) od2_log("pad: none found");
    g_ui.fn_key = plat_fn_open() > 0;            /* a handheld's FN key: the FN layer */
    g_ui.show_pad_debug = envi("OD2_PAD_DEBUG", 0);
    g_ui.kb_hints = g_desktop && !g_touch && !g_gc && !g_joy;
    if (!audio_ok) ui_toast("NO AUDIO DEVICE -- check log.txt");
    g_ui.browser = 1;
    if (g_lib.n > 1 && g_lib.e[0].kind == LIB_UP) g_ui.sel = 1;   /* start on the first thing in the folder */

    int vsync = (ri.flags & SDL_RENDERER_PRESENTVSYNC) != 0;
    int refresh = 60;
    { SDL_DisplayMode dm; if (SDL_GetCurrentDisplayMode(0, &dm) == 0 && dm.refresh_rate > 20) refresh = dm.refresh_rate; }
    od2_log("video: vsync %s, refresh %d Hz, target %d fps", vsync ? "on" : "off", refresh, g_set.fps);
    double last = now_seconds(), fps_t = last, next_frame = last; int frames = 0;
    double work_acc = 0; int work_n = 0;
    double next_mem = last + 15;
    while (!g_quit) {
        rec_tick();
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
            case SDL_QUIT: g_quit = 1; break;
            case SDL_FINGERDOWN: case SDL_FINGERMOTION: case SDL_FINGERUP:
                if (e.tfinger.touchId != SDL_MOUSE_TOUCHID && e.tfinger.windowID == SDL_GetWindowID(win) &&
                    (g_touch || SDL_GetTouchDeviceType(e.tfinger.touchId) == SDL_TOUCH_DEVICE_DIRECT)) {
                    wave_touch(&e.tfinger);
                    g_last_input = now_seconds();
                }
                break;
            case SDL_APP_WILLENTERBACKGROUND:
                wave_cancel();
                player_click(0,0,0);
#ifdef __IPHONEOS__
                background = 1;
                if (g_eng.dev) SDL_PauseAudioDevice(g_eng.dev, 1);
                if (g_eng.cue_dev) SDL_PauseAudioDevice(g_eng.cue_dev, 1);
#endif
                break;
#ifdef __IPHONEOS__
            case SDL_APP_DIDENTERFOREGROUND:
                background = 0;
                if (g_eng.dev) SDL_PauseAudioDevice(g_eng.dev, 0);
                if (g_eng.cue_dev) SDL_PauseAudioDevice(g_eng.cue_dev, 0);
                main_viewport(r);
                if (g_ui.browser && !remote_library_client() && !g_bd.open && !is_virtual(g_lib.root) && !g_lib_filter[0])
                    reopen_keep(cur_row() ? cur_row()->path : NULL);
                break;
#endif
            case SDL_WINDOWEVENT:
                if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) wave_cancel();
                if (e.window.event==SDL_WINDOWEVENT_SIZE_CHANGED && g_desktop && e.window.windowID==SDL_GetWindowID(win)) {
                    wave_cancel();
                    desktop_resize(win, r, e.window.data1, e.window.data2);
                } else if (e.window.event==SDL_WINDOWEVENT_CLOSE) {
                    if (secondary && e.window.windowID==SDL_GetWindowID(secondary)) {
                        g_set.dual=0; close_second(); settings_save();
                    } else if (e.window.windowID==SDL_GetWindowID(win)) g_quit=1;
                }
                break;
            case SDL_RENDER_TARGETS_RESET: case SDL_RENDER_DEVICE_RESET: ui_backdrop_lost(); break;
            case SDL_JOYBUTTONDOWN:
            case SDL_JOYBUTTONUP: {
                if (g_gc) break;                       /* the same pad, read as a game controller */
                g_ui.kb_hints = 0;                     /* hint bar: show pad buttons */
                int idx = e.jbutton.button;
                int b = idx < 64 ? g_map[idx] : -1;
                snprintf(g_ui.pad_debug, sizeof g_ui.pad_debug, "button %d %s -> %s", idx,
                         e.type == SDL_JOYBUTTONDOWN ? "down" : "up", b >= 0 ? BNAME[b] : "unmapped");
                if (b < 0) break;
                if (e.type == SDL_JOYBUTTONDOWN) press(b); else release(b);
                break;
            }
            case SDL_AUDIODEVICEADDED:
            case SDL_AUDIODEVICEREMOVED: {
                if (e.adevice.iscapture || now_seconds() - g_start < 3.0) break;   /* startup enumeration */
                if (e.type == SDL_AUDIODEVICEADDED) {
                    const char *nm = SDL_GetAudioDeviceName((int)e.adevice.which, 0);
                    od2_log("audio: device added: %s", nm ? nm : "?");
                    int want_m = g_set.out_dev[0] && nm && !strcmp(nm, g_set.out_dev) && strcmp(g_eng.dev_name, g_set.out_dev);
                    int want_c = g_set.out_mode == OUT_TWO && g_set.cue_dev[0] && nm && !strcmp(nm, g_set.cue_dev) && strcmp(g_eng.cue_name, g_set.cue_dev);
                    if (split_decks(g_set.out_mode)) {
                        want_m=!g_eng.dev && nm && (g_set.out_mode==OUT_DECK_QUAD ?
                            (!g_set.quad_dev[0] || !strcmp(nm,g_set.quad_dev)) :
                            (!strcmp(nm,g_set.deck_dev[0]) || !strcmp(nm,g_set.deck_dev[1])));
                    }
                    if (want_m || want_c) {
                        audio_apply_routing();
                        if (g_eng.dev) ui_toast("AUDIO: %s connected", nm);
                        else ui_toast("AUDIO: check output routing");
                    }
                    else if (nm) ui_toast("New audio output: %s -- pick it in SETTINGS > Audio routing", nm);
                } else if (e.adevice.which == g_eng.dev || (g_eng.cue_dev && e.adevice.which == g_eng.cue_dev)) {
                    od2_log("audio: our output device went away -- reopening");
                    audio_apply_routing();
                    ui_toast(g_eng.dev?"AUDIO: output unplugged -- using what is available":"AUDIO: output unplugged -- check routing");
                }
                break;
            }
            case SDL_CONTROLLERBUTTONDOWN:
            case SDL_CONTROLLERBUTTONUP: {
                /* by position, like the handheld: right = A, bottom = B, top = X, left = Y */
                static const int8_t cb[SDL_CONTROLLER_BUTTON_MAX] = {
                    [SDL_CONTROLLER_BUTTON_A] = B_B + 1, [SDL_CONTROLLER_BUTTON_B] = B_A + 1,
                    [SDL_CONTROLLER_BUTTON_X] = B_Y + 1, [SDL_CONTROLLER_BUTTON_Y] = B_X + 1,
                    [SDL_CONTROLLER_BUTTON_BACK] = B_SELECT + 1, [SDL_CONTROLLER_BUTTON_START] = B_START + 1,
                    [SDL_CONTROLLER_BUTTON_LEFTSTICK] = B_L3 + 1, [SDL_CONTROLLER_BUTTON_RIGHTSTICK] = B_R3 + 1,
                    [SDL_CONTROLLER_BUTTON_LEFTSHOULDER] = B_L1 + 1, [SDL_CONTROLLER_BUTTON_RIGHTSHOULDER] = B_R1 + 1,
                    [SDL_CONTROLLER_BUTTON_DPAD_UP] = B_UP + 1, [SDL_CONTROLLER_BUTTON_DPAD_DOWN] = B_DOWN + 1,
                    [SDL_CONTROLLER_BUTTON_DPAD_LEFT] = B_LEFT + 1, [SDL_CONTROLLER_BUTTON_DPAD_RIGHT] = B_RIGHT + 1 };
                if (!g_gc || e.cbutton.which != SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(g_gc))) break;
                g_ui.kb_hints = 0;
                int b = e.cbutton.button < SDL_CONTROLLER_BUTTON_MAX ? cb[e.cbutton.button] - 1 : -1;
                if (g_guide_select && e.cbutton.button == SDL_CONTROLLER_BUTTON_GUIDE) b = B_SELECT;
                if (b < 0) break;
                if (e.type == SDL_CONTROLLERBUTTONDOWN) press(b); else release(b);
                break;
            }
            case SDL_CONTROLLERAXISMOTION: {           /* analog triggers act as L2 / R2 */
                static int tr[2];
                if (!g_gc) break;
                int k = e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT ? 0 : e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT ? 1 : -1;
                if (k < 0) break;
                int on = tr[k] ? e.caxis.value > 8000 : e.caxis.value > 16000;
                if (on != tr[k]) { tr[k] = on; if (on) press(k ? B_R2 : B_L2); else release(k ? B_R2 : B_L2); }
                break;
            }
            case SDL_CONTROLLERDEVICEADDED:
                if (!g_pad_native && !g_gc) {
                    g_gc = SDL_GameControllerOpen(e.cdevice.which);
                    if (g_gc) { if (g_joy) { SDL_JoystickClose(g_joy); g_joy = NULL; } ui_toast("Gamepad: %s", SDL_GameControllerName(g_gc)); }
                    pad_guide_check();
                }
                break;
            case SDL_CONTROLLERDEVICEREMOVED:
                if (g_gc && e.cdevice.which == SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(g_gc))) {
                    SDL_GameControllerClose(g_gc); g_gc = NULL; ui_toast("Gamepad disconnected");
                    pad_guide_check();
                }
                break;
            case SDL_DROPFILE:
                if (e.drop.file) { drop_path(e.drop.file); SDL_free(e.drop.file); }
                break;
            case SDL_JOYHATMOTION: {
                if (g_gc) break;
                g_ui.kb_hints = 0;
                static Uint8 prev;
                Uint8 v = e.jhat.value;
                int bits[4] = { SDL_HAT_UP, SDL_HAT_DOWN, SDL_HAT_LEFT, SDL_HAT_RIGHT };
                for (int i = 0; i < 4; i++) {
                    if ((v & bits[i]) && !(prev & bits[i])) press(B_UP + i);
                    if (!(v & bits[i]) && (prev & bits[i])) release(B_UP + i);
                }
                prev = v;
                break;
            }
            case SDL_MOUSEBUTTONDOWN: case SDL_MOUSEBUTTONUP:
                if (e.button.button == SDL_BUTTON_RIGHT && e.type == SDL_MOUSEBUTTONDOWN && g_ui.browser && !g_ui.settings && !g_ed.open &&
                    e.button.windowID == SDL_GetWindowID(win)) {
                    browser_click(e.button.x, e.button.y, 3, 1);
                    g_last_input = now_seconds();
                } else if (e.button.button == SDL_BUTTON_LEFT) {
                    int second=e.button.windowID==0xf0de || (secondary && e.button.windowID==SDL_GetWindowID(secondary));
                    ui_screen(second);
                    int x=e.button.x,y=e.button.y,down=e.type==SDL_MOUSEBUTTONDOWN;
                    if (!second && g_ui.settings && down) {
                        int sub=g_ui.sub;
                        int tab_cols = SCREEN_W >= 1100 ? settings_tab_count() : 7;
                        int tab_rows = (settings_tab_count() + tab_cols - 1) / tab_cols;
                        if (g_bd.open == BD_KEYS) browser_click(x, y, 1, e.button.clicks);
                        else if (sub == SUB_RECDIR && y >= 42 && y <= SCREEN_H - 48) {
                            int i, h = ui_browser_hit(x, y, &i);
                            if (h == HIT_ITEM && i < g_rd.n) { g_rd.sel = i; recdir_press(B_A); }
                        }
                        else if (y<42) settings_press(B_B);
                        else if (y >= 42 && y < 42 + tab_rows * 28 && !g_ui.sub) {
                            int tc = x * tab_cols / SCREEN_W;
                            int tr = (y - 42) / 28;
                            g_ui.set_tab = tr * tab_cols + tc;
                            if (g_ui.set_tab >= settings_tab_count()) g_ui.set_tab = settings_tab_count() - 1;
                            g_ui.set_sel = g_ui.set_scroll = 0;
                        }
                        else if (y>SCREEN_H-48) settings_press(x<SCREEN_W/2?B_UP:B_DOWN);
                        else if (!sub) {
                            int i=ui_settings_row_at(y);
                            if (i>=0) { g_ui.set_sel=i; settings_press(x<SCREEN_W/4?B_LEFT:B_A); }
                        } else if (sub==2) {
                            int i=(y-56)/audio_row_height();
                            if (y>=56 && i<audio_row_count()) { g_ui.sub_sel=i; settings_press(x<SCREEN_W/2?B_LEFT:B_A); }
                        } else if ((sub>=5 && sub<=8) || sub==SUB_FX) {
                            int count=sub==5?NSTEMROWS:sub==6?NLAYOUTROWS:sub==7?LINK_ROWS:sub==SUB_FX?fx_page_rows():DVS_ROWS;
                            int i=(y-56)/settings_row_height(count);
                            if (i>=0 && i<count) { g_ui.sub_sel=i; settings_press(x<SCREEN_W/2?B_LEFT:B_A); }
                        } else settings_press(x<SCREEN_W/2?B_LEFT:B_A);
                    } else if (!second && g_ed.open && down && y >= SCREEN_H - 60) {
                        /* Desktop mouse/touch equivalent of the editor's
                         * START-held hotcue row. Android delivers touches as
                         * mouse events through platform/android/screen.inc. */
                        int slot = x * 9 / SCREEN_W;
                        if (slot >= 8) {
                            if (g_ed.hot_clear_until && SDL_GetTicks() < g_ed.hot_clear_until) {
                                g_ed.hot_clear_until = 0; editor_hotcue_clear_all();
                            } else {
                                g_ed.hot_clear_until = SDL_GetTicks() + 2200;
                                ui_toast("CLICK CLEAR ALL AGAIN TO CONFIRM");
                            }
                        } else {
                            editor_hotcue(slot);
                        }
                    } else if (((!second && g_ui.browser) || (second && g_set.dual==2)) && !g_ed.open && down) {
                        browser_click(x, y, 1, e.button.clicks);
                    } else player_click(x,y,down);
                    ui_screen(0);
                    g_last_input = now_seconds();
                }
                break;
            case SDL_MOUSEMOTION:
                if (g_touch && e.motion.windowID == SDL_GetWindowID(win) && (e.motion.state & SDL_BUTTON_LMASK))
                    player_drag(e.motion.x);
                if (e.motion.windowID == SDL_GetWindowID(win) && g_ui.settings && !g_ui.sub)
                    ui_settings_hover(e.motion.y);
                break;
            case SDL_MOUSEWHEEL:
                if (g_ui.settings && g_ui.sub == SUB_RECDIR && !g_bd.open && e.wheel.y) recdir_press(e.wheel.y > 0 ? B_UP : B_DOWN);
                else if (g_ui.browser && !g_ui.settings && !g_ed.open && e.wheel.y) {
                    if (g_bd.open == BD_KEYS) break;
                    if (g_bd.open) { for (int i = 0; i < 2; i++) dlg_press(e.wheel.y > 0 ? B_UP : B_DOWN); }
                    else if (g_bd.move >= 0) move_by(e.wheel.y > 0 ? -1 : 1);
                    else {
                        g_ui.sel -= e.wheel.y * 3;
                        int bn = remote_library_client() ? link_remote_library_count() : g_lib.n;
                        if (g_ui.sel >= bn) g_ui.sel = bn - 1;
                        if (g_ui.sel < 0) g_ui.sel = 0;
                    }
                    g_last_input = now_seconds();
                } else if (g_ui.settings && !g_ui.sub && e.wheel.y) {
                    int n = settings_visible_count();
                    g_ui.set_sel = (g_ui.set_sel - (e.wheel.y > 0 ? 1 : -1) + n) % n;
                    g_last_input = now_seconds();
                }
                break;
            case SDL_TEXTINPUT:
                if (keys_open()) {
                    char t[40]; size_t k = 0;
                    for (const char *c = e.text.text; *c && k + 1 < sizeof t; c++) if ((unsigned char)*c >= 32) t[k++] = *c;
                    t[k] = 0; keyboard_type(t);
                }
                break;
            case SDL_KEYDOWN:
            case SDL_KEYUP: {
                SDL_Keycode ks = e.key.keysym.sym;
                int ctrl = (e.key.keysym.mod & (KMOD_CTRL | KMOD_GUI)) != 0;
                /* the browser's text box takes the keyboard: letters arrive as SDL_TEXTINPUT */
                if (keys_open() && ks != SDLK_LSHIFT && ks != SDLK_TAB) {
                    if (e.type == SDL_KEYDOWN) {
                        g_ui.kb_hints = 1; g_last_input = now_seconds();
                        if (ks == SDLK_BACKSPACE) keyboard_back();
                        else if (ks == SDLK_RETURN || ks == SDLK_KP_ENTER) keyboard_done();
                        else if (ks == SDLK_ESCAPE) { bd_close(); g_bd_target[0] = 0; }
                    }
                    break;
                }
                if (g_ui.browser && !g_ui.settings && !g_ed.open && !remote_library_client() && e.type == SDL_KEYDOWN && !e.key.repeat) {
                    int done = 1;
                    if (g_bd.open && ks == SDLK_ESCAPE) dlg_press(B_B);
                    else if (g_bd.open || g_bd.move >= 0) done = 0;
                    else if (ks == SDLK_SLASH || (ctrl && ks == SDLK_f)) open_keyboard(KP_SEARCH, g_lib_filter);
                    else if (ks == SDLK_f) browser_fav();
                    else if (ks == SDLK_DELETE || ks == SDLK_BACKSPACE) browser_remove();
                    else if (ks == SDLK_PAGEUP || ks == SDLK_PAGEDOWN) browser_press(ks == SDLK_PAGEUP ? B_L1 : B_R1);
                    else if (ctrl && ks >= SDLK_1 && ks <= SDLK_5) browser_tab(ks - SDLK_1);
                    else done = 0;
                    if (done) { g_ui.kb_hints = 1; g_last_input = now_seconds(); break; }
                }
                if (e.key.repeat) break;
                if (e.type == SDL_KEYDOWN) g_ui.kb_hints = 1;  /* hint bar: show keys */
                int b = -1;
                switch (e.key.keysym.sym) {
                case SDLK_a: b = B_Y; break; case SDLK_s: b = B_X; break;
                case SDLK_k: b = B_B; break; case SDLK_l: b = B_A; break;
                case SDLK_q: b = B_L1; break; case SDLK_w: b = B_L2; break;
                case SDLK_o: b = B_R1; break; case SDLK_p: b = B_R2; break;
                case SDLK_UP: b = B_UP; break; case SDLK_DOWN: b = B_DOWN; break;
                case SDLK_LEFT: b = B_LEFT; break; case SDLK_RIGHT: b = B_RIGHT; break;
                case SDLK_RETURN: b = B_START; break; case SDLK_LSHIFT: b = B_SELECT; break;
                case SDLK_z: b = B_L3; break; case SDLK_m: b = B_R3; break;
                case SDLK_TAB: fn_source(FN_KEYBOARD, e.type == SDL_KEYDOWN); break;
                case SDLK_ESCAPE: g_quit = 1; break;
                case SDLK_F11:                         /* desktop: fullscreen on / off */
                    if (g_desktop && e.type == SDL_KEYDOWN)
                        SDL_SetWindowFullscreen(win, (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN_DESKTOP) ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
                    break;
                }
                if (b >= 0) { if (e.type == SDL_KEYDOWN) press(b); else release(b); }
                break;
            }
            }
        }
#ifdef __IPHONEOS__
        /* Keep pumping UIKit without submitting Metal frames while suspended. */
        if (background) { SDL_Delay(25); continue; }
#endif
        double now = now_seconds();
        float dt = (float)(now - last); last = now;
        if (dt > 0.1f) dt = 0.1f;
        { int fn = plat_fn_poll(); if (fn >= 0) fn_source(FN_DEVICE, fn); }
        continuous(dt);
        link_tick(now);
        service_remote_library_request();
        played_update(dt);
        gain_persist();
        browser_resort_when_analysed();
        if (mapping_midi_poll() > 0) g_last_input = now_seconds();
        apply_pending_cues();
        editor_poll();
        const char *m = deck_message(); if (m) ui_toast("%s", m);
        if (g_ui.relayout) { g_ui.relayout = 0; text_size_apply(r); }

        update_second(pw,ph);
        if (second_renderer) {
            ui_screen(1);
            ui_draw(second_renderer);
            SDL_RenderPresent(second_renderer);
#ifdef __ANDROID__
            presentation_draw();
#endif
            ui_screen(0);
        }
        ui_draw(r);
        double drawn = now_seconds();
        work_acc += drawn - now; work_n++;
        SDL_RenderPresent(r);
        frames++;
        if (now - fps_t >= 1) { g_ui.fps = frames / (float)(now - fps_t); frames = 0; fps_t = now; }
        if (now >= next_mem) {
            next_mem = now + 15;
            od2_log("status: A %s %.1fs | B %s %.1fs | dsp %.0f%% | %.0f fps | cpu %.2f ms/frame",
                    g_eng.deck[0].playing ? "play" : "stop", deck_seconds(&g_eng.deck[0]),
                    g_eng.deck[1].playing ? "play" : "stop", deck_seconds(&g_eng.deck[1]),
                    g_eng.cb_load * 100, g_ui.fps, work_n ? work_acc * 1000 / work_n : 0);
            work_acc = 0; work_n = 0;
        }
        /* Idle: nothing playing, loading or being touched for 2 s -> draw at
         * ~15 fps and sleep in the event queue, which wakes at once on input.
         * Keeps the handheld cool, so it never throttles when it matters. */
        {
            int busy = link_active() || g_eng.ed_playing || now - g_last_input < 2.0 || SDL_GetTicks() < g_ui.toast_until + 300;
            for (int k = 0; k < 2 && !busy; k++) {
                Deck *d = &g_eng.deck[k];
                if (d->playing || d->cue_preview || g_ui.vu[k] > 0.002f || d->fx_amt[0] > 0.002f || d->fx_amt[1] > 0.002f) busy = 1;
                if (d->track && atomic_load(&d->track->decode_state) == 0) busy = 1;
            }
            if (!busy && g_ed.t && atomic_load(&g_ed.t->decode_state) == 0) busy = 1;
            if (!busy && g_ui.browser && !atomic_load(&g_lib.done)) busy = 1;
            /* Deep idle after 3 more quiet seconds: ~4 redraws a second. Any SDL
             * event (button, stick, key, USB) still wakes at once. MIDI is polled,
             * not an event, so with a controller connected we stay at ~15 fps. */
            static double idle_since;
            if (!busy) {
                if (idle_since == 0) idle_since = now;
                int deep = now - idle_since > 3.0 && !mapping_midi_device();
                SDL_WaitEventTimeout(NULL, deep ? 250 : 60);
                continue;
            }
            idle_since = 0;
        }
        /* Pacing. With vsync the present already lands on a display refresh;
         * for a rate below the refresh we sleep until a bit before the target
         * refresh so the next present catches it exactly (no 33/50 ms wobble). */
        double t = now_seconds(), period = 1.0 / g_set.fps;
        if (vsync) {
            if (g_set.fps < refresh - 2) {
                double wake = t + period - 0.6 / refresh;
                pace_until(wake);
            }
        } else {
            next_frame += period;
            if (next_frame < t - period) next_frame = t;
            pace_until(next_frame);
        }
    }
    dvs_quit();
    link_stop();
    od2_log("quit");
    rec_close();                       /* first: whatever takes long or hangs below, the recording is complete */
    if (g_ui.sub == 1) mapping_save();
    editor_close();
    library_close();
    guide_clear();
    engine_close();
    if (g_joy) SDL_JoystickClose(g_joy);
    if (g_gc) SDL_GameControllerClose(g_gc);
    plat_midi_close();
    close_second();
    SDL_DestroyRenderer(r); SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
