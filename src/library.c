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
            LibEntry *e = add(p, de->d_name, LIB_DIR);
            snprintf(e->title, sizeof e->title, "%s", de->d_name); snprintf(e->artist, sizeof e->artist, "folder");
        } else if (S_ISREG(st.st_mode) && st.st_size > 1024 && is_audio_file(de->d_name)) add(p, de->d_name, LIB_TRACK);
    }
    closedir(d);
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
            g_lib.e[i].bpm = r->bpm; g_lib.e[i].duration = r->duration;
            g_lib.e[i].state = r->bpm > 0 ? 1 : -1;
            g_lib.e[i].user_grid = r->user_grid;
        }
    }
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

static int worker(void *p) {
    (void)p;
    plat_lower_thread(15);
    for (int i = 0; i < g_lib.n && !atomic_load(&g_lib.stop); i++) {
        if (g_lib.e[i].kind != LIB_TRACK || g_lib.e[i].state != 0) continue;
        while ((atomic_load(&g_loaders) > 0 || atomic_load(&g_lib.pause)) && !atomic_load(&g_lib.stop)) SDL_Delay(200);
        if (atomic_load(&g_lib.stop)) break;
        double t0 = now_seconds();
        Decoder *dec = decoder_open(g_lib.e[i].path, g_lib.rate);
        if (!dec) { g_lib.e[i].state = -1; continue; }
        Analyzer *an = analyzer_new(g_lib.rate, NULL);
        int16_t buf[4096 * 2];
        int n, aborted = 0;
        while ((n = decoder_read(dec, buf, 4096)) > 0) {
            analyzer_feed(an, buf, n);
            if (atomic_load(&g_lib.stop)) { aborted = 1; break; }
            /* yield to a deck that started loading */
            while (atomic_load(&g_loaders) > 0 && !atomic_load(&g_lib.stop)) SDL_Delay(100);
        }
        decoder_close(dec);
        if (!aborted) {
            AnalysisResult r;
            int ok = analyzer_finish(an, &r) == 0;
            if (ok) cache_save(g_lib.cache, g_lib.e[i].path, &r);
            if (!ok) r.bpm = 0;
            library_note(g_lib.e[i].path, &r);
            od2_log("library: %s -> %.2f BPM (%.1f s)", g_lib.e[i].rel, r.bpm, now_seconds() - t0);
            free(r.wave);
        }
        analyzer_free(an);
    }
    atomic_store(&g_lib.done, 1);
    return 0;
}

void library_open(const char *root, const char *cache, int rate) {
    snprintf(g_lib.root, sizeof g_lib.root, "%s", root);
    snprintf(g_lib.cache, sizeof g_lib.cache, "%s", cache);
    g_lib.rate = rate;
    g_lib.mu = SDL_CreateMutex();
    g_lib.ntracks = g_lib.ndirs = 0;
    scan(root);
    if (g_lib.n) qsort(g_lib.e, g_lib.n, sizeof(LibEntry), cmp_entry);
    int cached = 0;
    for (int i = 0; i < g_lib.n; i++) {
        LibEntry *e = &g_lib.e[i];
        if (e->kind != LIB_TRACK) continue;
        read_tags(e->path, e->title, sizeof e->title, e->artist, sizeof e->artist, e->key, sizeof e->key);
        AnalysisResult r;
        if (cache_load(cache, e->path, &r) == 0) {
            e->bpm = r.bpm; e->duration = r.duration; e->state = r.bpm > 0 ? 1 : -1; e->user_grid = r.user_grid;
            free(r.wave); cached++;
        }
    }
    od2_log("library: %s: %d folders, %d tracks (%d already analysed)", root[0] ? root : "(drives)", g_lib.ndirs, g_lib.ntracks, cached);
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
