/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* The recorder's side that the user sees: Settings > AUDIO OUTPUTS rows, the
 * folder chooser (also for RESPONSE's own WAV files), the double click, messages. record.c does the recording. */
#define _GNU_SOURCE
#include "od2.h"
#include "plat.h"
#include "record.h"
#include "fxparam.h"
#include <dirent.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define DOUBLE_CLICK_MS 400
static const char *const FMT[NRECFMT] = { "WAV", "FLAC", "MP3 160 KBIT", "MP3 320 KBIT" };
const char *rec_format_name(int fmt) { return fmt >= 0 && fmt < NRECFMT ? FMT[fmt] : ""; }

static void default_dir(char *b, size_t n) {
    const char *m = od2_music_home(); size_t l = strlen(m);
    snprintf(b, n, "%s%sRECORDINGS", m, l && (m[l - 1] == '/' || m[l - 1] == '\\') ? "" : "/");
}
static void current_dir(char *b, size_t n) { if (g_set.rec_dir[0]) snprintf(b, n, "%s", g_set.rec_dir); else default_dir(b, n); }

/* ---- every frame ---------------------------------------------------------------- */
void rec_tick(void) {
    static RecConfig c;
    memset(&c, 0, sizeof c);
    c.on = g_set.rec_on; c.start = g_set.rec_start; c.fmt = g_set.rec_fmt; c.rate = g_set.rec_rate;
    c.by_date = g_set.rec_date; c.limit_s = g_set.rec_limit * 3600;
    c.blocked = split_decks(g_eng.out_mode) || remote_library_client();
    c.offline = g_eng.offline;
    current_dir(c.dir, sizeof c.dir); default_dir(c.alt, sizeof c.alt);
    rec_clean_name(g_set.rec_base, c.base, sizeof c.base, "REC-");
    rec_config(&c);
    char m[160];
    if (rec_message(m, sizeof m)) ui_toast_for(3000, "%s", m);
}

/* the mapped button: two presses within 0.4 s */
void rec_button(void) {
    static Uint32 last; static int armed;
    Uint32 now = SDL_GetTicks();
    if (armed && now - last <= DOUBLE_CLICK_MS) {
        armed = 0;
        if (!g_set.rec_on) { ui_toast_for(3000, "RECORDING IS OFF: SETTINGS > AUDIO OUTPUTS"); return; }
        rec_tick(); rec_click(); return;
    }
    armed = 1; last = now;
}

/* ---- Settings > AUDIO OUTPUTS ------------------------------------------------------ */
static const char *const ROWS[NRECROWS] = { "Master output recording", "Start / stop recording", "Recording format", "Recording sampling rate",
    "Recording directory", "Base filename", "Filename extension", "Record limit" };
const char *rec_row_name(int i) { return i >= 0 && i < NRECROWS ? ROWS[i] : ""; }

/* the end of a path or name that fits in max characters */
void path_tail(const char *s, char *b, size_t n, size_t max) {
    size_t l = strlen(s);
    if (l <= max) { snprintf(b, n, "%s", s); return; }
    const char *p = s + l - max;
    const char *sl = strchr(p, '/');
    if (sl && sl[1]) p = sl;
    while (((unsigned char)*p & 0xC0) == 0x80) p++;
    snprintf(b, n, "...%s", p);
}

void rec_row_value(int i, char *b, size_t n) {
    char t[1100]; int l, bt;
    switch (i) {
    case 0: snprintf(b, n, "%s", g_set.rec_on ? "ON" : "OFF"); break;
    case 1:
        if (g_set.rec_start == REC_START_AUDIO) snprintf(b, n, "SYNC TO AUDIO OUTPUT");
        else if (mapping_pad_of(ACT_RECORD, &l, &bt)) snprintf(b, n, "DOUBLE CLICK BUTTON");
        else snprintf(b, n, "DOUBLE CLICK (NO BUTTON MAPPED)");
        break;
    case 2: snprintf(b, n, "%s", rec_format_name(g_set.rec_fmt)); break;
    case 3: snprintf(b, n, "%s", g_set.rec_rate == 48000 ? "48 KHZ" : "44.1 KHZ"); break;
    case 4: current_dir(t, sizeof t); path_tail(t, b, n, 26); break;
    case 5: path_tail(g_set.rec_base, b, n, 26); break;
    case 6: snprintf(b, n, "%s", g_set.rec_date ? "DATE AND TIME" : "3-DIGIT NUMBER"); break;
    case 7: if (g_set.rec_limit) snprintf(b, n, "%d H", g_set.rec_limit); else snprintf(b, n, "OFF"); break;
    default: b[0] = 0;
    }
}

void rec_row_change(int i, int dir) {
    switch (i) {
    case 0: g_set.rec_on = !g_set.rec_on; break;
    case 1: g_set.rec_start = !g_set.rec_start; break;
    case 2: g_set.rec_fmt = (g_set.rec_fmt + dir + NRECFMT) % NRECFMT; break;
    case 3: g_set.rec_rate = g_set.rec_rate == 48000 ? 44100 : 48000; break;
    case 4: recdir_open(RDF_REC); break;
    case 5: rec_name_keyboard(); break;
    case 6: g_set.rec_date = !g_set.rec_date; break;
    case 7: g_set.rec_limit = (g_set.rec_limit + dir + 5) % 5; break;
    }
}

const char *rec_row_help(int i) {
    switch (i) {
    case 0: return "Records the master output -- what the audience hears -- to a file. The headphone cue is never in it.";
    case 1: {                                             /* names the button: the row does not */
        static char h[260]; int l, bt; char w[48] = "none";
        if (mapping_pad_of(ACT_RECORD, &l, &bt)) snprintf(w, sizeof w, "%s%s", LAYER_PREFIX[l], BNAME[bt]);
        snprintf(h, sizeof h, "DOUBLE CLICK BUTTON: %s starts and stops. SYNC TO AUDIO OUTPUT: starts with the first sound, ends after 1 min of silence.", w);
        return h; }
    case 2: return "WAV: exact, least work, largest file. FLAC: exact, about 60 % of the size. MP3: smallest. Applies to the next recording.";
    case 3: return "The decks play at 44.1 kHz. 48 kHz is converted while saving, for video or DAWs that want it. Applies to the next recording.";
    case 4: return "A or RIGHT opens the folder list: USB sticks, a new folder, any folder. If it is missing later, recordings go to RECORDINGS in the music folder.";
    case 5: return "A or RIGHT opens the keyboard. The number or date and the ending are added by themselves.";
    case 6: return "What makes each name different: the next free number, or the date and time the recording started.";
    case 7: return "Ends the file after this time. With SYNC TO AUDIO OUTPUT, the next one starts after a minute of silence.";
    }
    return "";
}

/* What the next file will be called and how much fits. The folder may be on a
 * stick that is mounted by this very look, or full of files: a thread looks,
 * once for every change, and not again and again (that would keep a stick
 * mounted for good). */
typedef struct { char dir[1024], base[48]; int set, by_date, fmt, rate, there, nr; } RecLook;
static RecLook g_look, g_seen; static long long g_look_free, g_seen_free; static char g_look_name[1300], g_seen_name[1300];
static atomic_int g_looking;                              /* 0 no, 1 the thread has g_look*, 2 done */
static int looker(void *u) {
    (void)u;
    DIR *d = opendir(g_look.dir); g_look.there = d != NULL; if (d) closedir(d);
    rec_next_path(g_look.dir, g_look.base, g_look.by_date, g_look.fmt, time(NULL), g_look_name, sizeof g_look_name);
    g_look_free = plat_free_bytes(g_look.there || g_look.set ? g_look.dir : od2_music_home());
    atomic_store(&g_looking, 2);
    return 0;
}
static int look(const char *base) {                       /* 1: g_seen is up to date */
    static RecLook want; static int files; static int was;
    if (rec_active() != was) { was = rec_active(); files++; }
    memset(&want, 0, sizeof want);
    char dir[1100]; current_dir(dir, sizeof dir); snprintf(want.dir, sizeof want.dir, "%.1023s", dir);
    rec_clean_name(base, want.base, sizeof want.base, "REC-");
    want.set = g_set.rec_dir[0] != 0; want.by_date = g_set.rec_date; want.fmt = g_set.rec_fmt; want.rate = g_set.rec_rate; want.nr = files + 1;
    if (atomic_load(&g_looking) == 2) { g_seen = g_look; g_seen_free = g_look_free; memcpy(g_seen_name, g_look_name, sizeof g_seen_name); atomic_store(&g_looking, 0); }
    want.there = g_seen.there;
    if (!memcmp(&want, &g_seen, sizeof want)) return 1;
    if (!atomic_load(&g_looking)) {
        g_look = want; atomic_store(&g_looking, 1);
        SDL_Thread *t = SDL_CreateThread(looker, "look", NULL);
        if (t) SDL_DetachThread(t); else atomic_store(&g_looking, 0);
    }
    return 0;
}

void rec_file_example(const char *base, char *b, size_t n) {
    char c[64];
    if (look(base)) { const char *s = strrchr(g_seen_name, '/'); snprintf(b, n, "%.127s", s ? s + 1 : g_seen_name); return; }
    rec_clean_name(base, c, sizeof c, "REC-");
    snprintf(b, n, "%s%s....%s", c, rec_joint(c), rec_suffix(g_set.rec_fmt));
}

/* "Next: RECORDINGS/REC-004.wav \xC2\xB7 45 GB free, about 70 h" */
void rec_status_line(char *b, size_t n) {
    RecStatus s; rec_status(&s);
    if (s.recording) { const char *p = strrchr(s.path, '/'); snprintf(b, n, "Recording %.200s", p ? p + 1 : s.path); return; }
    char f[128], room[64] = "", d[64];
    rec_file_example(g_set.rec_base, f, sizeof f);
    if (!look(g_set.rec_base)) { snprintf(b, n, "Next: %s", f); return; }
    long long fr = g_seen_free;
    if (fr >= 0) {
        double h = fr / rec_bytes_per_s(g_set.rec_fmt, g_set.rec_rate) / 3600;
        if (fr >= 10LL << 30) snprintf(room, sizeof room, "  \xC2\xB7  %lld GB free, about %.0f h", fr >> 30, h);
        else snprintf(room, sizeof room, "  \xC2\xB7  %.1f GB free, about %.*f h", fr / 1073741824.0, h < 10 ? 1 : 0, h);
    }
    path_tail(g_seen.dir, d, sizeof d, 30);
    snprintf(b, n, "%s%s/%s%s", !g_seen.there && g_set.rec_dir[0] ? "FOLDER NOT FOUND: " : "Next: ", d, f, room);
}

/* ---- folder chooser ------------------------------------------------------------------ */
RecDir g_rd;

static void add(int kind, const char *name, const char *path) {
    if (g_rd.n >= RECDIR_MAX) return;
    RecDirItem *it = &g_rd.it[g_rd.n++];
    it->kind = kind; snprintf(it->name, sizeof it->name, "%.255s", name); snprintf(it->path, sizeof it->path, "%.1023s", path);
}
static int by_name(const void *a, const void *b) { return strcasecmp(((const RecDirItem *)a)->name, ((const RecDirItem *)b)->name); }
static int inside(const char *p, const char *dir) { size_t l = strlen(dir); while (l > 1 && dir[l - 1] == '/') l--; return !strncmp(p, dir, l) && (!p[l] || p[l] == '/'); }
static void join(char *b, size_t n, const char *dir, const char *name) {
    size_t l = strlen(dir);
    snprintf(b, n, "%s%s%s", dir, l && dir[l - 1] == '/' ? "" : "/", name);
}

/* the folder above; 0 when there is none */
static int above(const char *p, char *b, size_t n) {
    snprintf(b, n, "%s", p);
    size_t l = strlen(b);
    while (l && b[l - 1] == '/') b[--l] = 0;
    char *s = strrchr(b, '/');
    if (!l || !s) { b[0] = 0; char d[2][8]; return p[0] && plat_drives(d, 2) > 0; }          /* C:/ -> the drives */
    if (s == b || s[-1] == ':') s[1] = 0; else *s = 0;
    return 1;
}

static void list(const char *path, const char *select) {
    char p[1024], u[1024]; snprintf(p, sizeof p, "%s", path);
    for (char *c = p; *c; c++) if (*c == '\\') *c = '/';
    g_rd.n = g_rd.wavs = 0; g_rd.sel = g_rd.scroll = 0;
    snprintf(g_rd.path, sizeof g_rd.path, "%s", p);
    DIR *d = p[0] ? opendir(p) : NULL;                   /* first: this mounts a stick */
    g_rd.read_only = p[0] && access(p, W_OK) != 0;
    g_rd.free = p[0] ? plat_free_bytes(p) : -1;
    if (p[0]) { add(RD_USE, "USE THIS FOLDER", p); add(RD_NEW, "+ NEW FOLDER", p); }
    if (above(p, u, sizeof u)) add(RD_UP, "UP A FOLDER", u);
    if (!inside(p, od2_music_home())) add(RD_PLACE, "MUSIC FOLDER", od2_music_home());
    if (g_rd.use == RDF_IMPULSES) { char def[1100]; impulse_dir(def, sizeof def, 1); if (strcmp(p, def)) add(RD_PLACE, "STANDARD FOLDER", def); }
    static char m[8][1024]; int k = plat_media(m, 8);
    for (int i = 0; i < k; i++) if (!inside(p, m[i]) && !plat_network(m[i])) { const char *s = strrchr(m[i], '/'); add(RD_PLACE, s ? s + 1 : m[i], m[i]); }
    char dr[26][8]; int nd = p[0] ? 0 : plat_drives(dr, 26);
    for (int i = 0; i < nd; i++) add(RD_DIR, dr[i], dr[i]);
    int first = g_rd.n;
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) && g_rd.n < RECDIR_MAX) {
            if (e->d_name[0] == '.' || !strcmp(e->d_name, "System Volume Information")) continue;
            char f[1300]; join(f, sizeof f, p, e->d_name);
            if (plat_network(f)) continue;                 /* read-only, and may not answer */
            struct stat st;
            if (strlen(f) >= sizeof g_rd.it[0].path || stat(f, &st)) continue;
            if (S_ISDIR(st.st_mode)) add(RD_DIR, e->d_name, f);
            else if (S_ISREG(st.st_mode)) g_rd.wavs += fxparam_file_name(e->d_name);
        }
        closedir(d);
    }
    qsort(g_rd.it + first, (size_t)(g_rd.n - first), sizeof g_rd.it[0], by_name);
    for (int i = 0; select && i < g_rd.n; i++) if (!strcmp(g_rd.it[i].path, select) && g_rd.it[i].kind >= RD_PLACE) g_rd.sel = i;
}

void recdir_open(int use) {
    char p[1100], u[1100];
    g_rd.use = use; g_rd.back_sel = g_ui.sub_sel;
    if (use == RDF_IMPULSES) impulse_dir(p, sizeof p, 0); else current_dir(p, sizeof p);
    DIR *d;
    while (!(d = opendir(p)) && above(p, u, sizeof u) && strcmp(p, u)) snprintf(p, sizeof p, "%s", u);
    if (d) closedir(d);
    if (use == RDF_REC && !g_set.rec_dir[0] && !inside(p, od2_music_home())) snprintf(p, sizeof p, "%s", od2_music_home());
    list(p, NULL);
    g_ui.sub = SUB_RECDIR; g_ui.sub_sel = 0; g_ui.sub_scroll = 0;
}

void recdir_go(const char *path) { char p[1024]; snprintf(p, sizeof p, "%s", path); list(p, NULL); }

static void up(void) {
    char u[1024], from[1024]; snprintf(from, sizeof from, "%s", g_rd.path);
    if (above(from, u, sizeof u) && strcmp(u, from)) list(u, from);
}

static void leave(void) {
    g_ui.sub = g_rd.use == RDF_IMPULSES ? SUB_FX : 0;
    if (g_ui.sub) g_ui.sub_sel = g_rd.back_sel;
}

static void use_folder(void) {
    if (g_rd.use == RDF_IMPULSES) {
        int n = impulse_dir_set(g_rd.path);
        char t[64]; path_tail(g_rd.path, t, sizeof t, 40);
        if (n > 0) ui_toast("%d WAV FILE%s IN %s", n, n == 1 ? "" : "S", t);
        else ui_toast("NO WAV FILES IN %s", t);
    } else {
        char def[1100]; default_dir(def, sizeof def);
        snprintf(g_set.rec_dir, sizeof g_set.rec_dir, "%s", strcmp(g_rd.path, def) ? g_rd.path : "");
        ui_toast("RECORDING TO %.60s", g_rd.path);
    }
    leave(); settings_save();
}

void recdir_press(int b) {
    if (g_rd.n <= 0) { leave(); return; }
    RecDirItem it = g_rd.it[g_rd.sel];
    switch (b) {
    case B_UP:   g_rd.sel = (g_rd.sel + g_rd.n - 1) % g_rd.n; break;
    case B_DOWN: g_rd.sel = (g_rd.sel + 1) % g_rd.n; break;
    case B_L1:   g_rd.sel = g_rd.sel > 8 ? g_rd.sel - 8 : 0; break;
    case B_R1:   g_rd.sel = g_rd.sel + 8 < g_rd.n ? g_rd.sel + 8 : g_rd.n - 1; break;
    case B_LEFT: up(); break;
    case B_RIGHT: if (it.kind < RD_UP) break;            /* fall through */
    case B_A:
        if (it.kind == RD_UP) up();
        else if (it.kind >= RD_PLACE) list(it.path, NULL);
        else if (g_rd.read_only && !(it.kind == RD_USE && g_rd.use == RDF_IMPULSES)) ui_toast("THIS FOLDER IS READ ONLY");
        else if (it.kind == RD_NEW) rec_folder_keyboard();
        else use_folder();
        break;
    case B_B: case B_START: leave(); break;
    }
}

/* the keyboard's answer for + NEW FOLDER */
void recdir_make(const char *text) {
    char n[64], p[1300]; rec_clean_name(text, n, sizeof n, "");
    if (!n[0]) return;
    join(p, sizeof p, g_rd.path, n);
    struct stat st;
    if (strlen(p) >= sizeof g_rd.path) { ui_toast("THIS PATH IS TOO LONG"); return; }
    if (stat(p, &st) == 0 ? !S_ISDIR(st.st_mode) : plat_mkdir(p) != 0) { ui_toast("COULD NOT MAKE THE FOLDER"); return; }
    list(p, NULL);
}
