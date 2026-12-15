/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* The browser's folder: its sub-folders and tracks, tags, cached analysis,
 * and background analysis of its tracks not yet analysed (paused while a
 * deck is loading). Browsing goes anywhere on the storage: the first entry is
 * the parent folder (LIB_UP), then the sub-folders (LIB_DIR), then the tracks
 * (LIB_TRACK). On Windows the top of the tree ("") lists the drives. */
#define _GNU_SOURCE
#include "od2.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include "plat.h"

Library g_lib;
_Atomic int g_loaders;

static LibEntry *add(const char *path, const char *rel, int kind) {
    if (g_lib.n % 64 == 0) g_lib.e = realloc(g_lib.e, sizeof(LibEntry) * (g_lib.n + 64));
    LibEntry *e = &g_lib.e[g_lib.n++];
    memset(e, 0, sizeof *e);
    snprintf(e->path, sizeof e->path, "%s", path);
    snprintf(e->rel, sizeof e->rel, "%s", rel);
    e->kind = kind;
    if (kind == LIB_TRACK) g_lib.ntracks++; else if (kind == LIB_DIR) g_lib.ndirs++;
    return e;
}

/* the folder above dir; "" when dir is the top ("/" -- or a drive on Windows,
 * whose parent is the drive list "") */
void library_parent(const char *dir, char *out, size_t n) {
    char p[1024]; snprintf(p, sizeof p, "%s", dir);
    size_t l = strlen(p);
    while (l > 1 && (p[l - 1] == '/' || p[l - 1] == '\\')) p[--l] = 0;          /* trailing slashes */
    if (!l || !strcmp(p, "/") || (l == 2 && p[1] == ':')) { out[0] = 0; return; }   /* "/" or "C:" */
    char *a = strrchr(p, '/'), *b = strrchr(p, '\\'), *s = a > b ? a : b;
    if (!s) { out[0] = 0; return; }
    if (s == p) snprintf(out, n, "/");                                         /* "/music" -> "/" */
    else if (s == p + 2 && p[1] == ':') { s[1] = 0; snprintf(out, n, "%s", p); }   /* "C:/Music" -> "C:/" */
    else { *s = 0; snprintf(out, n, "%s", p); }
}

/* Use the same tags as the browser, including any edits from an XML
 * export. Loads, reference selection and navigation run on the UI thread. */
void library_tags(const char *path,char *title,size_t tn,char *artist,size_t an,char *key,size_t kn) {
    for (int i=0;i<g_lib.n;i++) {
        const LibEntry *e=&g_lib.e[i];
        if (e->kind!=LIB_TRACK || strcmp(e->path,path)) continue;
        snprintf(title,tn,"%s",e->title);
        snprintf(artist,an,"%s",e->artist);
        snprintf(key,kn,"%s",e->key);
        return;
    }
    read_tags(path,title,tn,artist,an,key,kn);
}

static void scan(const char *dir) {
    char up[1024]; library_parent(dir, up, sizeof up);
    char dl[26][8];
    if (dir[0] && up[0]) {                             /* the parent folder */
        LibEntry *e = add(up, "..", LIB_UP);
        snprintf(e->title, sizeof e->title, "UP A FOLDER"); snprintf(e->artist, sizeof e->artist, "%s", up);
    } else if (dir[0] && plat_drives(dl, 26) > 0) {    /* Windows, at a drive's top: all drives */
        LibEntry *e = add("", "..", LIB_UP);
        snprintf(e->title, sizeof e->title, "ALL DRIVES");
    }
    if (!dir[0]) {                                     /* Windows: the drive list */
        int nd = plat_drives(dl, 26);
        for (int i = 0; i < nd; i++) { LibEntry *e = add(dl[i], dl[i], LIB_DIR); snprintf(e->title, sizeof e->title, "%s", dl[i]); snprintf(e->artist, sizeof e->artist, "drive"); }
        return;
    }
    if (rekordbox_open(dir,add)) return;
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *de;
    size_t dlen = strlen(dir); int slash = dlen && (dir[dlen - 1] == '/' || dir[dlen - 1] == '\\');
    while ((de = readdir(d))) {
        if (de->d_name[0] == '.' || de->d_name[0] == '$') continue;               /* hidden, system */
        char p[1024];
        snprintf(p, sizeof p, "%s%s%s", dir, slash ? "" : "/", de->d_name);
        struct stat st;
        if (stat(p, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (stems_is_folder(de->d_name)) { LibEntry *e = add(p, de->d_name, LIB_DIR); e->state = -9; continue; }   /* stems: sorted out below */
            LibEntry *e = add(p, de->d_name, LIB_DIR);
            snprintf(e->title, sizeof e->title, "%s", de->d_name); snprintf(e->artist, sizeof e->artist, "folder");
        } else if (S_ISREG(st.st_mode) && strlen(p)>4 && !strcasecmp(p+strlen(p)-4,".xml")) {
            LibEntry *e=add(p,de->d_name,LIB_DIR);
            snprintf(e->title,sizeof e->title,"%s",de->d_name);
            snprintf(e->artist,sizeof e->artist,"Open rekordbox XML");
        } else if (S_ISREG(st.st_mode) && st.st_size > 1024 && is_audio_file(de->d_name)) add(p, de->d_name, LIB_TRACK);
    }
    closedir(d);
    /* stems: "Track.stems" folders and "Track (Vocals).wav" files belonging to
     * a track in this folder are not listed; the track gets a STEMS mark */
    int *drop = calloc((size_t)g_lib.n + 1, sizeof(int));
    for (int i = 0; i < g_lib.n; i++) {
        LibEntry *e = &g_lib.e[i];
        size_t bl = 0;
        if (e->kind == LIB_DIR && e->state == -9) bl = strlen(e->rel) - 6;
        else if (e->kind != LIB_TRACK || stems_suffix(e->rel, &bl) < 0) continue;
        for (int j = 0; j < g_lib.n; j++) {
            LibEntry *o = &g_lib.e[j];
            if (j == i || o->kind != LIB_TRACK) continue;
            const char *dot = strrchr(o->rel, '.');
            size_t ol = dot ? (size_t)(dot - o->rel) : strlen(o->rel);
            if (ol == bl && !strncasecmp(o->rel, e->rel, bl) && stems_suffix(o->rel, NULL) < 0) { drop[i] = 1; o->stems = 1; }
        }
        if (e->kind == LIB_DIR) { e->state = 0; if (!drop[i]) drop[i] = 1; }   /* a .stems folder without its track: hidden too */
    }
    int w = 0;
    for (int i = 0; i < g_lib.n; i++) {
        if (drop[i]) { if (g_lib.e[i].kind == LIB_TRACK) g_lib.ntracks--; else if (g_lib.e[i].kind == LIB_DIR) g_lib.ndirs--; continue; }
        if (w != i) g_lib.e[w] = g_lib.e[i];
        w++;
    }
    g_lib.n = w;
    free(drop);
}

static int cmp_entry(const void *a, const void *b) {    /* parent, folders, tracks; by name */
    const LibEntry *x = a, *y = b;
    int kx = x->kind == LIB_UP ? 0 : x->kind == LIB_DIR ? 1 : 2, ky = y->kind == LIB_UP ? 0 : y->kind == LIB_DIR ? 1 : 2;
    if (kx != ky) return kx - ky;
    return strcasecmp(x->rel, y->rel);
}

void library_note(const char *path, const AnalysisResult *r) {
    if (!g_lib.mu) return;
    SDL_LockMutex(g_lib.mu);
    for (int i = 0; i < g_lib.n; i++) {
        if (!strcmp(g_lib.e[i].path, path)) {
            g_lib.e[i].bpm = r->bpm; g_lib.e[i].duration = r->duration; g_lib.e[i].key_det = r->key;
            g_lib.e[i].state = r->bpm > 0 ? 1 : -1;
            g_lib.e[i].user_grid = r->user_grid;
        }
    }
    SDL_UnlockMutex(g_lib.mu);
}

void library_set_damaged(const char *path, int bad) {
    bad = bad != 0;
    const char *dir = g_lib.cache[0] ? g_lib.cache : track_cache_dir();
    if (bad != check_mark_load(dir, path)) check_mark_save(dir, path, bad);
    if (bad) od2_log("library: %s is damaged", path);
    if (!g_lib.mu) return;
    SDL_LockMutex(g_lib.mu);
    for (int i = 0; i < g_lib.n; i++)
        if (!strcmp(g_lib.e[i].path, path)) g_lib.e[i].damaged = bad;
    SDL_UnlockMutex(g_lib.mu);
}

void library_set_grid(const char *path, double bpm, int user_grid) {
    if (!g_lib.mu) return;
    SDL_LockMutex(g_lib.mu);
    for (int i = 0; i < g_lib.n; i++)
        if (!strcmp(g_lib.e[i].path, path)) {
            g_lib.e[i].bpm = bpm; g_lib.e[i].user_grid = user_grid;
            if (bpm > 0) g_lib.e[i].state = 1;
        }
    SDL_UnlockMutex(g_lib.mu);
}

/* Decode a track to the end only to see whether it is damaged (tracks that
 * were analysed before the check existed). Yields to loading decks. */
static void check_only(const char *path) {
    while ((atomic_load(&g_loaders) > 0 || atomic_load(&g_lib.pause)) && !atomic_load(&g_lib.stop)) SDL_Delay(200);
    if (atomic_load(&g_lib.stop)) return;
    Decoder *dec = decoder_open(path, g_lib.rate);
    if (!dec) { library_set_damaged(path, 1); return; }
    int16_t buf[4096 * 2];
    int aborted = 0;
    while (decoder_read(dec, buf, 4096) > 0) {
        if (atomic_load(&g_lib.stop)) { aborted = 1; break; }
        while (atomic_load(&g_loaders) > 0 && !atomic_load(&g_lib.stop)) SDL_Delay(100);
    }
    if (!aborted) library_set_damaged(path, decoder_damaged(dec));
    decoder_close(dec);
}

/* Background analysis. The browser may re-sort g_lib.e at any time (under
 * the mutex), so the worker never keeps an index: each round it picks the
 * first pending track under the mutex, copies its path and marks it busy. */
static int worker(void *p) {
    (void)p;
    plat_lower_thread(15);
    while (!atomic_load(&g_lib.stop)) {
        char path[1024], rel[512]; int found = 0;
        SDL_LockMutex(g_lib.mu);
        for (int i = 0; i < g_lib.n; i++)
            if (g_lib.e[i].kind == LIB_TRACK && g_lib.e[i].state == 0) {
                snprintf(path, sizeof path, "%s", g_lib.e[i].path); snprintf(rel, sizeof rel, "%s", g_lib.e[i].rel);
                g_lib.e[i].state = 2; found = 1; break;               /* 2: being analysed (drawn as pending) */
            }
        if (!found)                                                     /* then: decode-check tracks analysed before */
            for (int i = 0; i < g_lib.n; i++)
                if (g_lib.e[i].kind == LIB_TRACK && g_lib.e[i].damaged == -1 && g_lib.e[i].state != 0 && g_lib.e[i].state != 2) {
                    snprintf(path, sizeof path, "%s", g_lib.e[i].path); snprintf(rel, sizeof rel, "%s", g_lib.e[i].rel);
                    g_lib.e[i].damaged = -2; found = 2; break;
                }
        SDL_UnlockMutex(g_lib.mu);
        if (!found) break;
        if (found == 2) { check_only(path); continue; }
        while ((atomic_load(&g_loaders) > 0 || atomic_load(&g_lib.pause)) && !atomic_load(&g_lib.stop)) SDL_Delay(200);
        if (atomic_load(&g_lib.stop)) break;
        double t0 = now_seconds();
        AnalysisResult r; memset(&r, 0, sizeof r);
        Decoder *dec = decoder_open(path, g_lib.rate);
        if (!dec) { library_set_damaged(path, 1); library_note(path, &r); continue; }
        Analyzer *an = analyzer_new(g_lib.rate, NULL);
        int16_t buf[4096 * 2];
        int n, aborted = 0;
        while ((n = decoder_read(dec, buf, 4096)) > 0) {
            analyzer_feed(an, buf, n);
            if (atomic_load(&g_lib.stop)) { aborted = 1; break; }
            /* yield to a deck that started loading */
            while (atomic_load(&g_loaders) > 0 && !atomic_load(&g_lib.stop)) SDL_Delay(100);
        }
        if (!aborted) library_set_damaged(path, decoder_damaged(dec));
        decoder_close(dec);
        if (!aborted) {
            int ok = analyzer_finish(an, &r) == 0;
            if (ok) {
                cache_save(g_lib.cache, path, &r);
                grid_apply_override(g_lib.cache, path, &r);
            }
            if (!ok) r.bpm = 0;
            library_note(path, &r);
            od2_log("library: %s -> %.2f BPM (%.1f s)", rel, r.bpm, now_seconds() - t0);
            free(r.wave);
        }
        analyzer_free(an);
    }
    atomic_store(&g_lib.done, 1);
    return 0;
}

/* ---- sorting -------------------------------------------------------------------- */
const char *SORT_NAMES[NSORT] = { "FILE NAME", "TITLE", "ARTIST", "BPM LOW-HIGH", "BPM HIGH-LOW", "KEY (CAMELOT)", "LENGTH", "NOT PLAYED FIRST" };

static int g_sort_mode;
static int cmp_sorted(const void *a, const void *b) {
    const LibEntry *x = a, *y = b;
    int kx = x->kind == LIB_UP ? 0 : x->kind == LIB_DIR ? 1 : 2, ky = y->kind == LIB_UP ? 0 : y->kind == LIB_DIR ? 1 : 2;
    if (kx != ky) return kx - ky;
    if (kx == 2) {
        int c = 0;
        int ax = x->state == 1, ay = y->state == 1;                   /* not analysed yet: at the end */
        switch (g_sort_mode) {
        case SORT_TITLE:  c = strcasecmp(x->title, y->title); break;
        case SORT_ARTIST: c = strcasecmp(x->artist, y->artist); if (!c) c = strcasecmp(x->title, y->title); break;
        case SORT_BPM: case SORT_BPM_DESC:
            if (ax != ay) return ay - ax;
            c = x->bpm < y->bpm ? -1 : x->bpm > y->bpm;
            if (g_sort_mode == SORT_BPM_DESC) c = -c;
            break;
        case SORT_KEY: {
            int a = key_resolve(x->key, x->key_det), b = key_resolve(y->key, y->key_det);
            int ca = a < 0 ? 999 : key_camelot(a) * 2 + (a < 12), cb = b < 0 ? 999 : key_camelot(b) * 2 + (b < 12);
            c = ca - cb; break;
        }
        case SORT_LENGTH:
            if ((x->duration > 0) != (y->duration > 0)) return (y->duration > 0) - (x->duration > 0);
            c = x->duration < y->duration ? -1 : x->duration > y->duration; break;
        case SORT_UNPLAYED: c = (library_played(x->path) > 0) - (library_played(y->path) > 0); break;
        }
        if (c) return c;
    }
    return strcasecmp(x->rel, y->rel);
}

unsigned library_revision=1;
void library_sort(int mode) {
    library_revision++;
    if (!g_lib.mu || g_lib.n < 2) return;
    SDL_LockMutex(g_lib.mu);
    g_sort_mode = mode < 0 || mode >= NSORT ? 0 : mode;
    qsort(g_lib.e, g_lib.n, sizeof(LibEntry), cmp_sorted);
    SDL_UnlockMutex(g_lib.mu);
}

/* ---- per-folder BPM range --------------------------------------------------------
 * data/folder_bpm_ranges.conf: "<range index> <folder>" per line. A folder
 * without its own range takes its nearest parent's, else AUTO. */
#define MAX_FR 256
static struct { char dir[1024]; int k; } g_fr[MAX_FR];
static int g_nfr;
static char g_ldata[1024];

static void norm_dir(const char *d, char *o, size_t n) {
    snprintf(o, n, "%s", d);
    size_t l = strlen(o);
    while (l > 1 && (o[l - 1] == '/' || o[l - 1] == '\\') && !(l == 3 && o[1] == ':')) o[--l] = 0;
}

int folder_range(const char *dir, char *from, size_t n) {
    char d[1024]; norm_dir(dir, d, sizeof d);
    if (from && n) from[0] = 0;
    for (int depth = 0; d[0] && depth < 64; depth++) {
        for (int i = 0; i < g_nfr; i++)
            if (!strcmp(g_fr[i].dir, d)) {
                if (from && depth) { const char *b = strrchr(d, '/'); snprintf(from, n, "%s", b && b[1] ? b + 1 : d); }
                return g_fr[i].k;
            }
        char up[1024]; library_parent(d, up, sizeof up);
        if (!strcmp(up, d)) break;
        snprintf(d, sizeof d, "%s", up);
    }
    return 0;
}

static void fr_save(void) {
    char p[1100], t[1200]; snprintf(p, sizeof p, "%s/folder_bpm_ranges.conf", g_ldata); snprintf(t, sizeof t, "%s.tmp", p);
    FILE *f = fopen(t, "w"); if (!f) return;
    fprintf(f, "# decks4all: BPM range per folder (sub-folders follow). 0 AUTO, k = %d+10k .. 2x that BPM\n", 50);
    for (int i = 0; i < g_nfr; i++) fprintf(f, "%d %s\n", g_fr[i].k, g_fr[i].dir);
    if (fclose(f) == 0) plat_replace_file(t, p); else remove(t);
}

void folder_range_set(const char *dir, int k) {
    char d[1024]; norm_dir(dir, d, sizeof d);
    int i = 0; while (i < g_nfr && strcmp(g_fr[i].dir, d)) i++;
    if (i == g_nfr) { if (g_nfr == MAX_FR) return; g_nfr++; snprintf(g_fr[i].dir, sizeof g_fr[i].dir, "%s", d); }
    g_fr[i].k = k;
    /* a folder set back to what its parent gives needs no line of its own */
    char up[1024]; library_parent(d, up, sizeof up);
    int saved = g_fr[i].k; g_fr[i].dir[0] = 1;                     /* hide it while asking the parent */
    int inherited = up[0] && strcmp(up, d) ? folder_range(up, NULL, 0) : 0;
    snprintf(g_fr[i].dir, sizeof g_fr[i].dir, "%s", d); g_fr[i].k = saved;
    if (inherited == k) { g_fr[i] = g_fr[--g_nfr]; }
    fr_save();
}

/* ---- played this set ------------------------------------------------------------
 * A track counts as played once it has been on the master (fader and
 * crossfader open, deck playing) for 30 s. Kept in data/played_this_set.txt,
 * so a restart in the middle of a set keeps the marks; marks older than 8 h
 * are dropped when the app starts (a new set). */
#define MAX_PL 2048
static struct { char path[1024]; long when; } *g_pl;
static int g_npl;

int library_played(const char *path) {
    for (int i = g_npl - 1; i >= 0; i--) if (!strcmp(g_pl[i].path, path)) return i + 1;
    return 0;
}
int library_played_count(void) { return g_npl; }

static void pl_save(void) {
    char p[1100]; snprintf(p, sizeof p, "%s/played_this_set.txt", g_ldata);
    FILE *f = fopen(p, "w"); if (!f) return;
    for (int i = 0; i < g_npl; i++) fprintf(f, "%ld %s\n", g_pl[i].when, g_pl[i].path);
    fclose(f);
}

void library_mark_played(const char *path) {
    if (!path[0] || library_played(path) || g_npl >= MAX_PL) return;
    snprintf(g_pl[g_npl].path, sizeof g_pl[g_npl].path, "%s", path);
    g_pl[g_npl].when = (long)time(NULL); g_npl++;
    pl_save();
}

void library_clear_played(void) { g_npl = 0; pl_save(); }

void library_data_dir(const char *data) {
    snprintf(g_ldata, sizeof g_ldata, "%s", data);
    if (!g_pl) g_pl = calloc(MAX_PL, sizeof *g_pl);
    char p[1100], line[1200];
    snprintf(p, sizeof p, "%s/folder_bpm_ranges.conf", data);
    FILE *f = fopen(p, "r"); g_nfr = 0;
    if (f) {
        while (fgets(line, sizeof line, f) && g_nfr < MAX_FR) {
            line[strcspn(line, "\r\n")] = 0;
            int k; char *sp = strchr(line, ' ');
            if (line[0] == '#' || !sp || sscanf(line, "%d", &k) != 1 || k < 0 || k >= NBPMRANGES) continue;
            norm_dir(sp + 1, g_fr[g_nfr].dir, sizeof g_fr[g_nfr].dir); g_fr[g_nfr].k = k; g_nfr++;
        }
        fclose(f);
    }
    snprintf(p, sizeof p, "%s/played_this_set.txt", data);
    f = fopen(p, "r"); g_npl = 0;
    long now = (long)time(NULL), last = 0;
    if (f) {
        while (fgets(line, sizeof line, f) && g_npl < MAX_PL) {
            line[strcspn(line, "\r\n")] = 0;
            long w; char *sp = strchr(line, ' ');
            if (!sp || sscanf(line, "%ld", &w) != 1) continue;
            snprintf(g_pl[g_npl].path, sizeof g_pl[g_npl].path, "%s", sp + 1); g_pl[g_npl].when = w; g_npl++;
            if (w > last) last = w;
        }
        fclose(f);
    }
    if (g_npl && now - last > 8 * 3600) { od2_log("played: last set ended %.1f h ago -- starting a new one", (now - last) / 3600.0); g_npl = 0; pl_save(); }
    else if (g_npl) od2_log("played: %d tracks already played in this set", g_npl);
}

void library_open(const char *root, const char *cache, int rate) {
    snprintf(g_lib.root, sizeof g_lib.root, "%s", root);
    snprintf(g_lib.cache, sizeof g_lib.cache, "%s", cache);
    g_lib.rate = rate;
    g_lib.mu = SDL_CreateMutex();
    g_lib.ntracks = g_lib.ndirs = 0;
    /* the folder's BPM range decides which analysis results are valid here */
    int k = folder_range(root, NULL, 0);
    g_set.bpm_range = k;
    atomic_store(&g_bpm_lo, k ? 50 + 10 * k : 0);
    library_revision++;
    scan(root);
    if (g_lib.n && !strstr(root,"/@playlist-")) qsort(g_lib.e, g_lib.n, sizeof(LibEntry), cmp_entry);
    int cached = 0;
    for (int i = 0; i < g_lib.n; i++) {
        LibEntry *e = &g_lib.e[i];
        if (e->kind != LIB_TRACK) continue;
        if (!e->title[0]) read_tags(e->path, e->title, sizeof e->title, e->artist, sizeof e->artist, e->key, sizeof e->key);
        AnalysisResult r;
        e->key_det = -1;
        e->damaged = check_mark_load(cache, e->path);
        if (cache_load(cache, e->path, &r) == 0) {
            e->key_det = r.key;
            e->bpm = r.bpm; e->duration = r.duration; e->state = r.bpm > 0 ? 1 : -1; e->user_grid = r.user_grid;
            free(r.wave); cached++;
        }
    }
    if (g_set.sort) library_sort(g_set.sort);
    od2_log("library: %s: %d folders, %d tracks (%d already analysed)%s", root[0] ? root : "(drives)", g_lib.ndirs, g_lib.ntracks, cached,
            k ? "  [folder BPM range set]" : "");
    g_lib.worker = SDL_CreateThread(worker, "od2-library", NULL);
}

/* Browse another folder (the browser, or a folder dropped on the window).
 * Called from the UI thread, which is the only reader of g_lib.e. */
void library_reopen(const char *root) {
    library_close();
    if (g_lib.mu) SDL_DestroyMutex(g_lib.mu);
    free(g_lib.e); g_lib.e = NULL; g_lib.n = 0;
    atomic_store(&g_lib.stop, 0); atomic_store(&g_lib.done, 0); atomic_store(&g_lib.pause, 0);
    char cache[1024]; snprintf(cache, sizeof cache, "%s", g_lib.cache);
    library_open(root, cache, g_lib.rate);
}

void library_close(void) {
    atomic_store(&g_lib.stop, 1);
    if (g_lib.worker) SDL_WaitThread(g_lib.worker, NULL);
    g_lib.worker = NULL;
}
