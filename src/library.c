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
#include "cachesrc.h"

Library g_lib;
_Atomic int g_loaders;

static LibEntry *add(const char *path, const char *rel, int kind) {
    if (g_lib.n % 64 == 0) g_lib.e = realloc(g_lib.e, sizeof(LibEntry) * (g_lib.n + 64));
    LibEntry *e = &g_lib.e[g_lib.n++];
    memset(e, 0, sizeof *e);
    snprintf(e->path, sizeof e->path, "%s", path);
    snprintf(e->rel, sizeof e->rel, "%s", rel);
    e->kind = kind;
    if (kind == LIB_TRACK) { struct stat st; if (stat(path, &st) == 0) e->fsize = (long long)st.st_size; }
    if (kind == LIB_TRACK) g_lib.ntracks++; else if (kind == LIB_DIR) g_lib.ndirs++;
    return e;
}

/* the folder above dir; "" when dir is the top ("/" -- or a drive on Windows,
 * whose parent is the drive list "") */
void library_parent(const char *dir, char *out, size_t n) {
    char p[1024]; snprintf(p, sizeof p, "%s", dir);
    size_t l = strlen(p);
    while (l > 1 && (p[l - 1] == '/' || p[l - 1] == '\\')) p[--l] = 0;          /* trailing slashes */
#ifdef __IPHONEOS__
    const char *music = getenv("OD2_MUSIC");
    if (music && !strcmp(p, music)) { out[0] = 0; return; }
#endif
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

static void scan_virtual(const char *dir);
static void scan(const char *dir) {
    if (!strncmp(dir, "@d4a/", 5)) { scan_virtual(dir); return; }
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
    { size_t l = strlen(dir); if (l > 4 && !strcasecmp(dir + l - 4, ".xml")) xml_remember(dir); }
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
            g_lib.e[i].lufs = r->lufs > LOUD_UNKNOWN + 1 ? r->lufs : 0;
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
/* wait while a deck loads or a jump on a long track waits for audio */
static void yield_to_decks(void) {
    int told = 0;
    while ((atomic_load(&g_loaders) > 0 || atomic_load(&g_urgent) > 0) && !atomic_load(&g_lib.stop)) {
        if (atomic_load(&g_urgent) > 0) {
            if (!told) { od2_log("library: paused for a jump"); told = 1; }
            SDL_Delay(5);
        } else SDL_Delay(100);
    }
}

static void check_only(const char *path) {
    while ((atomic_load(&g_loaders) > 0 || atomic_load(&g_urgent) > 0 || atomic_load(&g_lib.pause)) && !atomic_load(&g_lib.stop)) SDL_Delay(atomic_load(&g_urgent) > 0 ? 5 : 200);
    if (atomic_load(&g_lib.stop)) return;
    Decoder *dec = decoder_open(path, g_lib.rate);
    if (!dec) { library_set_damaged(path, 1); return; }
    int16_t buf[4096 * 2];
    int aborted = 0;
    while (decoder_read(dec, buf, 4096) > 0) {
        if (atomic_load(&g_lib.stop)) { aborted = 1; break; }
        yield_to_decks();
    }
    if (!aborted) library_set_damaged(path, decoder_damaged(dec));
    decoder_close(dec);
}

/* Low-res backup audio made in the background (Settings > Audio cache >
 * "Low-res in background"), so a long track has it on its first load. */
static int bg_lowres_on(int needs_lowres) {
    return g_set.acache_lowres_bg && !g_set.acache_off && (g_set.acache_lowres != ACACHE_LOWRES_OFF || needs_lowres);
}
static void lowres_done(LowresEnc *le, const char *lf, const char *rel, double t0) {
    if (lowres_enc_finish(le, lf) != 0) { od2_log("library: %s low-res backup audio could not be written", rel); return; }
    struct stat st; double mb = stat(lf, &st) == 0 ? st.st_size / 1e6 : 0;
    od2_log("library: %s low-res backup audio %.1f MB (%.1f s)", rel, mb, now_seconds() - t0);
}

/* Cache cleanup, once per start: low-res copies and MP3 seek tables name
 * their track (cachesrc.h). Removed: those of a track that changed (it is
 * there, but its cache name is another), those of a track that is gone (or
 * unknown) and not used for 30 days -- a track that was moved keeps its
 * cache name, and one on a drive that is not plugged in keeps its copy for a
 * while -- and temporary files older than an hour (a writer that crashed). */
static void cache_cleanup(void) {
    static int done;
    if (done || !g_lib.cache[0]) return;
    done = 1;
    DIR *dir = opendir(g_lib.cache);
    if (!dir) return;
    time_t now = time(NULL);
    int removed = 0; long long bytes = 0;
    struct dirent *de;
    while ((de = readdir(dir)) && !atomic_load(&g_lib.stop)) {
        const char *nm = de->d_name; size_t l = strlen(nm);
        int tmp = l > 4 && !strcmp(nm + l - 4, ".tmp");
        int lr = l > 7 && !strcmp(nm + l - 7, ".lowres"), sk = l > 5 && !strcmp(nm + l - 5, ".seek");
        if (!tmp && !lr && !sk) continue;
        char p[1400]; snprintf(p, sizeof p, "%s/%s", g_lib.cache, nm);
        struct stat st;
        if (stat(p, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        int drop = 0;
        if (tmp) drop = now - st.st_mtime > 3600;
        else {
            char src[1024], want[1200];
            if (cache_src_read(p, src, sizeof src) == 0 && stat(src, &(struct stat){0}) == 0) {
                if (lr) cache_lowres_file(g_lib.cache, src, want, sizeof want);
                else cache_seek_file(g_lib.cache, src, want, sizeof want);
                const char *b = strrchr(want, '/');
                drop = strcmp(b ? b + 1 : want, nm) != 0;          /* the track changed since */
            } else drop = now - st.st_mtime > 30L * 24 * 3600;     /* gone (or unknown) and not used for 30 days */
        }
        if (drop && remove(p) == 0) { removed++; bytes += st.st_size; }
    }
    closedir(dir);
    if (removed) od2_log("library: removed %d old cache files (%.1f MB)", removed, bytes / 1e6);
}

/* a track analysed before: decode it once more, for the low-res copy only */
static void lowres_only(const char *path, const char *rel, long long fsize, double dur) {
    char lf[1200]; cache_lowres_file(g_lib.cache, path, lf, sizeof lf);
    if (stat(lf, &(struct stat){0}) == 0) return;
    while ((atomic_load(&g_loaders) > 0 || atomic_load(&g_urgent) > 0 || atomic_load(&g_lib.pause)) && !atomic_load(&g_lib.stop)) SDL_Delay(atomic_load(&g_urgent) > 0 ? 5 : 200);
    if (atomic_load(&g_lib.stop)) return;
    Decoder *dec = decoder_open(path, g_lib.rate);
    if (!dec) return;
    int needs = decoder_caps(dec).needs_lowres;
    LowresEnc *le = NULL;
    if (bg_lowres_on(needs) && acache_wants_lowres(fsize, dur, needs) && (le = lowres_enc_new(g_lib.rate)) &&
        (lowres_enc_source(le, path), lowres_enc_stream(le, lf) == 0)) {
        double t0 = now_seconds();
        int16_t buf[4096 * 2]; int n, aborted = 0;
        while ((n = decoder_read(dec, buf, 4096)) > 0) {
            lowres_enc_feed(le, buf, n);
            if (atomic_load(&g_lib.stop)) { aborted = 1; break; }
            yield_to_decks();
        }
        if (aborted) lowres_enc_free(le); else lowres_done(le, lf, rel, t0);
    } else lowres_enc_free(le);
    decoder_close(dec);
}

/* Background analysis. The browser may re-sort g_lib.e at any time (under
 * the mutex), so the worker never keeps an index: each round it picks the
 * first pending track under the mutex, copies its path and marks it busy. */
static int worker(void *p) {
    (void)p;
    plat_lower_thread(15);
    cache_cleanup();
    while (!atomic_load(&g_lib.stop)) {
        char path[1024], rel[512]; int found = 0; long long fsize = 0; double dur = 0;
        SDL_LockMutex(g_lib.mu);
        for (int i = 0; i < g_lib.n; i++)
            if (g_lib.e[i].kind == LIB_TRACK && g_lib.e[i].state == 0) {
                snprintf(path, sizeof path, "%s", g_lib.e[i].path); snprintf(rel, sizeof rel, "%s", g_lib.e[i].rel);
                fsize = g_lib.e[i].fsize; g_lib.e[i].lr_checked = 1;
                g_lib.e[i].state = 2; found = 1; break;               /* 2: being analysed (drawn as pending) */
            }
        if (!found)                                                     /* then: decode-check tracks analysed before */
            for (int i = 0; i < g_lib.n; i++)
                if (g_lib.e[i].kind == LIB_TRACK && g_lib.e[i].damaged == -1 && g_lib.e[i].state != 0 && g_lib.e[i].state != 2) {
                    snprintf(path, sizeof path, "%s", g_lib.e[i].path); snprintf(rel, sizeof rel, "%s", g_lib.e[i].rel);
                    g_lib.e[i].damaged = -2; found = 2; break;
                }
        if (!found)                                                     /* then: low-res copies for long tracks analysed before */
            for (int i = 0; i < g_lib.n; i++)
                if (g_lib.e[i].kind == LIB_TRACK && g_lib.e[i].state == 1 && !g_lib.e[i].lr_checked) {
                    g_lib.e[i].lr_checked = 1;
                    if (g_lib.e[i].duration <= g_set.acache_window_s || !g_set.acache_lowres_bg) continue;
                    snprintf(path, sizeof path, "%s", g_lib.e[i].path); snprintf(rel, sizeof rel, "%s", g_lib.e[i].rel);
                    fsize = g_lib.e[i].fsize; dur = g_lib.e[i].duration; found = 3; break;
                }
        SDL_UnlockMutex(g_lib.mu);
        if (!found) break;
        if (found == 2) { check_only(path); continue; }
        if (found == 3) { lowres_only(path, rel, fsize, dur); continue; }
        while ((atomic_load(&g_loaders) > 0 || atomic_load(&g_urgent) > 0 || atomic_load(&g_lib.pause)) && !atomic_load(&g_lib.stop)) SDL_Delay(atomic_load(&g_urgent) > 0 ? 5 : 200);
        if (atomic_load(&g_lib.stop)) break;
        double t0 = now_seconds();
        AnalysisResult r; memset(&r, 0, sizeof r);
        Decoder *dec = decoder_open(path, g_lib.rate);
        if (!dec) { library_set_damaged(path, 1); library_note(path, &r); continue; }
        Analyzer *an = analyzer_new(g_lib.rate, NULL);
        /* low-res copy in the same pass: kept in RAM until the track is longer
         * than the decoding window, then (if it wants one) written as it goes */
        int needs = decoder_caps(dec).needs_lowres;
        char lf[1200]; cache_lowres_file(g_lib.cache, path, lf, sizeof lf);
        LowresEnc *le = bg_lowres_on(needs) && stat(lf, &(struct stat){0}) != 0 ? lowres_enc_new(g_lib.rate) : NULL;
        lowres_enc_source(le, path);
        int streaming = 0; int64_t frames = 0;
        int16_t buf[4096 * 2];
        int n, aborted = 0;
        while ((n = decoder_read(dec, buf, 4096)) > 0) {
            analyzer_feed(an, buf, n);
            if (le) {
                lowres_enc_feed(le, buf, n);
                frames += n;
                if (!streaming && frames > (int64_t)g_set.acache_window_s * g_lib.rate) {
                    if (acache_wants_lowres(fsize, (double)frames / g_lib.rate, needs) && lowres_enc_stream(le, lf) == 0) streaming = 1;
                    else { lowres_enc_free(le); le = NULL; }
                }
            }
            if (atomic_load(&g_lib.stop)) { aborted = 1; break; }
            /* yield to a deck that started loading */
            yield_to_decks();
        }
        if (!aborted) library_set_damaged(path, decoder_damaged(dec));
        decoder_close(dec);
        if (le && streaming && !aborted) lowres_done(le, lf, rel, t0);
        else lowres_enc_free(le);                       /* short track, or stopped */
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
const char *library_played_path(int i) { return (i >= 0 && i < g_npl) ? g_pl[i].path : NULL; }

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
    g_lib_filter[0] = 0;
    scan(root);
    int view = library_view_of(root);
    if (g_lib.n && !strstr(root,"/@playlist-") && view == VIEW_FOLDER) qsort(g_lib.e, g_lib.n, sizeof(LibEntry), cmp_entry);
    int cached = 0;
    for (int i = 0; i < g_lib.n; i++) {
        LibEntry *e = &g_lib.e[i];
        if (e->kind != LIB_TRACK) continue;
        if (!e->title[0]) read_tags(e->path, e->title, sizeof e->title, e->artist, sizeof e->artist, e->key, sizeof e->key);
        if (g_set.bcols & (BC_ALBUM | BC_GENRE)) library_tags_ext(e->path, e->album, sizeof e->album, e->genre, sizeof e->genre);
        AnalysisResult r;
        e->key_det = -1;
        e->damaged = check_mark_load(cache, e->path);
        e->est_dur = -1;
        if (cache_load(cache, e->path, &r) == 0) {
            e->key_det = r.key;
            e->bpm = r.bpm; e->duration = r.duration; e->state = r.bpm > 0 ? 1 : -1; e->user_grid = r.user_grid;
            e->lufs = r.lufs > LOUD_UNKNOWN + 1 ? r.lufs : 0;
            free(r.wave); cached++;
        } else if (e->fsize > 1000000)                 /* not analysed: the browser flags disc play from this */
            e->est_dur = decoder_estimate_seconds(e->path, e->fsize);
    }
    if (view == VIEW_FOLDER || view == VIEW_FAV) { if (g_set.sort) library_sort(g_set.sort); }
    else if (view != VIEW_PLS && g_set.list_sort > 0) library_sort(g_set.list_sort - 1);
    od2_log("library: %s: %d folders, %d tracks (%d already analysed)%s", root[0] ? root : "(drives)", g_lib.ndirs, g_lib.ntracks, cached,
            k ? "  [folder BPM range set]" : "");
    if (getenv("OD2_TEST") && getenv("OD2_LIB_PAUSE")) atomic_store(&g_lib.pause, 1);   /* tests: the library holds back */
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

void library_wake(void) {
    if (!g_lib.mu) return;
    SDL_LockMutex(g_lib.mu);
    for (int i = 0; i < g_lib.n; i++) g_lib.e[i].lr_checked = 0;
    SDL_UnlockMutex(g_lib.mu);
    if (g_lib.worker && atomic_load(&g_lib.done) && !atomic_load(&g_lib.stop)) {
        SDL_WaitThread(g_lib.worker, NULL);
        atomic_store(&g_lib.done, 0);
        g_lib.worker = SDL_CreateThread(worker, "od2-library", NULL);
    }
}

void library_close(void) {
    atomic_store(&g_lib.stop, 1);
    if (g_lib.worker) SDL_WaitThread(g_lib.worker, NULL);
    g_lib.worker = NULL;
}

/* ---- browser views: favorites, playlists, PREPARE, HISTORY ----------------------
 * They are folders too: g_lib.root names the view, the rows are tracks (real
 * paths, so analysis, loading, sorting and the host library all work as in a
 * folder) and folder rows that open other views or real folders. */
char g_lib_filter[64];

int library_view_of(const char *r) {
    if (strncmp(r, "@d4a/", 5)) return VIEW_FOLDER;
    if (!strcmp(r, VROOT_FAV)) return VIEW_FAV;
    if (!strcmp(r, VROOT_PREP)) return VIEW_PREP;
    if (!strcmp(r, VROOT_HIST)) return VIEW_HIST;
    if (!strncmp(r, VROOT_PL, strlen(VROOT_PL))) return VIEW_PL;
    return VIEW_PLS;
}
int library_view(void) { return library_view_of(g_lib.root); }
const char *library_list_name(void) {
    int v = library_view();
    if (v == VIEW_PREP) return PREP_LIST;
    if (v == VIEW_PL) return g_lib.root + strlen(VROOT_PL);
    return NULL;
}

static const char *base_name(const char *p) {
    const char *a = strrchr(p, '/'), *b = strrchr(p, '\\');
    const char *s = a > b ? a : b;
    return s && s[1] ? s + 1 : p;
}
static void add_track_row(const char *path) {
    struct stat st;
    LibEntry *e = add(path, base_name(path), LIB_TRACK);
    if (stat(path, &st) != 0) { e->damaged = 1; e->state = -1; }   /* gone: a red row */
}
static void add_list_rows(const char *list) {
    char **p; int n = list_read(list, &p);
    for (int i = 0; i < n; i++) add_track_row(p[i]);
    list_free(p, n);
}
static void scan_virtual(const char *dir) {
    int v = library_view_of(dir);
    char b[160];
    if (v == VIEW_FAV) {
        for (int pass = 0; pass < 2; pass++)
            for (int i = 0; i < fav_count(); i++) {
                int folder; const char *p = fav_get(i, &folder);
                if (folder != !pass) continue;
                if (folder) {
                    LibEntry *e = add(p, base_name(p), LIB_DIR);
                    snprintf(e->title, sizeof e->title, "%s", base_name(p));
                    char up[1024]; library_parent(p, up, sizeof up);
                    snprintf(e->artist, sizeof e->artist, "%s", up);
                } else add_track_row(p);
            }
    } else if (v == VIEW_PLS) {
        LibEntry *e = add(VROOT_NEW, "+", LIB_DIR);
        snprintf(e->title, sizeof e->title, "+ NEW PLAYLIST"); snprintf(e->artist, sizeof e->artist, "an empty playlist, named for today");
        e = add(VROOT_PREP, "PREPARE", LIB_DIR);
        snprintf(e->title, sizeof e->title, "PREPARE");
        int n = list_count(PREP_LIST);
        snprintf(e->artist, sizeof e->artist, "%d track%s waiting for the set", n, n == 1 ? "" : "s");
        e = add(VROOT_HIST, "HISTORY", LIB_DIR);
        snprintf(e->title, sizeof e->title, "HISTORY");
        n = library_played_count();
        snprintf(e->artist, sizeof e->artist, "%d played this set", n);
        for (int i = 0; i < plist_count(); i++) {
            char path[1024]; snprintf(path, sizeof path, "%s%s", VROOT_PL, plist_name(i));
            e = add(path, plist_name(i), LIB_DIR);
            snprintf(e->title, sizeof e->title, "%s", plist_name(i));
            n = list_count(plist_name(i));
            snprintf(e->artist, sizeof e->artist, "playlist \xC2\xB7 %d track%s", n, n == 1 ? "" : "s");
        }
        for (int i = 0; i < xml_count(); i++) {
            e = add(xml_get(i), base_name(xml_get(i)), LIB_DIR);
            snprintf(e->title, sizeof e->title, "%s", base_name(xml_get(i)));
            snprintf(e->artist, sizeof e->artist, "rekordbox XML (read-only)");
        }
    } else if (v == VIEW_PL) {
        LibEntry *e = add(VROOT_PLS, "..", LIB_UP);
        snprintf(e->title, sizeof e->title, "ALL PLAYLISTS"); snprintf(e->artist, sizeof e->artist, "PLAYLISTS");
        add_list_rows(dir + strlen(VROOT_PL));
    } else if (v == VIEW_PREP) add_list_rows(PREP_LIST);
    else if (v == VIEW_HIST) {
        for (int i = 0; i < g_npl; i++) add_track_row(g_pl[i].path);
    }
    (void)b;
}

static int has(const char *h, const char *n) {          /* case-blind strstr (no strcasestr on Windows) */
    size_t l = strlen(n);
    for (; *h; h++) if (!strncasecmp(h, n, l)) return 1;
    return !l;
}
/* search: keep the rows whose title, artist, album or file name holds every word of q */
static int matches(const LibEntry *e, const char *q) {
    char w[64]; const char *s = q;
    while (*s) {
        while (*s == ' ') s++;
        size_t l = strcspn(s, " ");
        if (!l) break;
        snprintf(w, sizeof w, "%.*s", (int)(l < 63 ? l : 63), s);
        if (!has(e->title, w) && !has(e->artist, w) && !has(e->album, w) && !has(e->rel, w)) return 0;
        s += l;
    }
    return 1;
}
void library_filter(const char *q) {
    if (!g_lib.mu) return;
    SDL_LockMutex(g_lib.mu);
    int w = 0; g_lib.ntracks = g_lib.ndirs = 0;
    for (int i = 0; i < g_lib.n; i++) {
        LibEntry *e = &g_lib.e[i];
        if (e->kind != LIB_UP && !matches(e, q)) continue;
        if (e->kind == LIB_TRACK) g_lib.ntracks++; else if (e->kind == LIB_DIR) g_lib.ndirs++;
        if (w != i) g_lib.e[w] = *e;
        w++;
    }
    g_lib.n = w;
    snprintf(g_lib_filter, sizeof g_lib_filter, "%s", q);
    library_revision++;
    SDL_UnlockMutex(g_lib.mu);
}
void library_remove_row(int i) {
    if (!g_lib.mu || i < 0 || i >= g_lib.n) return;
    SDL_LockMutex(g_lib.mu);
    if (g_lib.e[i].kind == LIB_TRACK) g_lib.ntracks--; else if (g_lib.e[i].kind == LIB_DIR) g_lib.ndirs--;
    memmove(&g_lib.e[i], &g_lib.e[i + 1], sizeof(LibEntry) * (size_t)(g_lib.n - i - 1));
    g_lib.n--;
    library_revision++;
    SDL_UnlockMutex(g_lib.mu);
}
void library_swap_rows(int i, int j) {
    if (!g_lib.mu || i < 0 || j < 0 || i >= g_lib.n || j >= g_lib.n || i == j) return;
    SDL_LockMutex(g_lib.mu);
    LibEntry t = g_lib.e[i]; g_lib.e[i] = g_lib.e[j]; g_lib.e[j] = t;
    library_revision++;
    SDL_UnlockMutex(g_lib.mu);
}
static int by_path(const void *a, const void *b) { return strcasecmp(*(char *const *)a, *(char *const *)b); }
int library_folder_tracks(const char *dir, char ***paths) {
    *paths = NULL;
    DIR *d = opendir(dir); if (!d) return 0;
    int n = 0, cap = 0; struct dirent *de;
    while ((de = readdir(d))) {
        if (de->d_name[0] == '.' || !is_audio_file(de->d_name) || stems_suffix(de->d_name, NULL) >= 0) continue;
        char p[1024]; struct stat st;
        snprintf(p, sizeof p, "%s/%s", dir, de->d_name);
        if (stat(p, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 1024) continue;
        if (n == cap) { cap = cap ? cap * 2 : 64; char **q = realloc(*paths, sizeof *q * (size_t)cap); if (!q) break; *paths = q; }
        (*paths)[n++] = strdup(p);
    }
    closedir(d);
    if (n > 1) qsort(*paths, (size_t)n, sizeof **paths, by_path);
    return n;
}

/* --------------- per-client remote library scan -------------------------
 * Build a RemoteLibEntry array for a directory (or virtual root) WITHOUT
 * touching g_lib.  The host calls this to populate a connected client's
 * independent library view.  The caller owns *out and *out_paths (free
 * both with free()).  Returns 0 on success. */

/* local entry buffer (not visible outside this function) */
typedef struct { LibEntry e; } RScan;
static int rs_cap, rs_n, rs_ntracks, rs_ndirs;
static RScan *rs_buf;

static LibEntry *rs_add(const char *path, const char *rel, int kind) {
    if (rs_n % 64 == 0 && rs_n >= rs_cap) {
        rs_cap = rs_n + 64;
        rs_buf = realloc(rs_buf, sizeof(RScan) * (size_t)rs_cap);
    }
    LibEntry *e = &rs_buf[rs_n].e;
    memset(e, 0, sizeof *e);
    snprintf(e->path, sizeof e->path, "%s", path);
    snprintf(e->rel, sizeof e->rel, "%s", rel);
    e->kind = kind;
    if (kind == LIB_TRACK) rs_ntracks++; else if (kind == LIB_DIR) rs_ndirs++;
    rs_n++;
    return e;
}

static void rs_scan_physical(const char *dir) {
    char up[1024]; library_parent(dir, up, sizeof up);
    if (dir[0] && up[0]) {
        LibEntry *e = rs_add(up, "..", LIB_UP);
        snprintf(e->title, sizeof e->title, "UP A FOLDER");
        snprintf(e->artist, sizeof e->artist, "%s", up);
    }
    { size_t l = strlen(dir); if (l > 4 && !strcasecmp(dir + l - 4, ".xml")) xml_remember(dir); }
    if (rekordbox_open(dir, rs_add)) return;
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *de;
    size_t dlen = strlen(dir); int slash = dlen && (dir[dlen-1]=='/'||dir[dlen-1]=='\\');
    while ((de = readdir(d))) {
        if (de->d_name[0]=='.'||de->d_name[0]=='$') continue;
        char p[1024]; snprintf(p,sizeof p,"%s%s%s",dir,slash?"":"/",de->d_name);
        struct stat st; if (stat(p,&st)!=0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (stems_is_folder(de->d_name)) { LibEntry *e=rs_add(p,de->d_name,LIB_DIR); e->state=-9; continue; }
            LibEntry *e=rs_add(p,de->d_name,LIB_DIR);
            snprintf(e->title,sizeof e->title,"%s",de->d_name);
            snprintf(e->artist,sizeof e->artist,"folder");
        } else if (S_ISREG(st.st_mode)&&strlen(p)>4&&!strcasecmp(p+strlen(p)-4,".xml")) {
            LibEntry *e=rs_add(p,de->d_name,LIB_DIR);
            snprintf(e->title,sizeof e->title,"%s",de->d_name);
            snprintf(e->artist,sizeof e->artist,"Open rekordbox XML");
        } else if (S_ISREG(st.st_mode)&&st.st_size>1024&&is_audio_file(de->d_name))
            rs_add(p,de->d_name,LIB_TRACK);
    }
    closedir(d);
    /* stems filtering */
    int *drop = calloc((size_t)rs_n + 1, sizeof(int));
    for (int i=0;i<rs_n;i++) {
        LibEntry *e = &rs_buf[i].e; size_t bl=0;
        if (e->kind==LIB_DIR&&e->state==-9) bl=strlen(e->rel)-6;
        else if (e->kind!=LIB_TRACK||stems_suffix(e->rel,&bl)<0) continue;
        for (int j=0;j<rs_n;j++) {
            LibEntry *o=&rs_buf[j].e;
            if (j==i||o->kind!=LIB_TRACK) continue;
            const char *dot=strrchr(o->rel,'.'); size_t ol=dot?(size_t)(dot-o->rel):strlen(o->rel);
            if (ol==bl&&!strncasecmp(o->rel,e->rel,bl)&&stems_suffix(o->rel,NULL)<0) { drop[i]=1; o->stems=1; }
        }
        if (e->kind==LIB_DIR) { e->state=0; if (!drop[i]) drop[i]=1; }
    }
    int w=0;
    for (int i=0;i<rs_n;i++) {
        if (drop[i]) { if (rs_buf[i].e.kind==LIB_TRACK) rs_ntracks--; else if (rs_buf[i].e.kind==LIB_DIR) rs_ndirs--; continue; }
        if (w!=i) rs_buf[w]=rs_buf[i]; w++;
    }
    rs_n=w; free(drop);
}

static void rs_add_track_row(const char *path) {
    struct stat st;
    LibEntry *e = rs_add(path, base_name(path), LIB_TRACK);
    if (stat(path, &st) != 0) { e->damaged = 1; e->state = -1; }
}
static void rs_add_list_rows(const char *list) {
    char **p; int nc = list_read(list, &p);
    for (int i = 0; i < nc; i++) rs_add_track_row(p[i]);
    list_free(p, nc);
}

static void rs_scan_virtual(const char *dir) {
    int v = library_view_of(dir);
    if (v == VIEW_FAV) {
        for (int pass=0;pass<2;pass++)
            for (int i=0;i<fav_count();i++) {
                int folder; const char *p=fav_get(i,&folder);
                if (folder!=!pass) continue;
                if (folder) {
                    LibEntry *e=rs_add(p,base_name(p),LIB_DIR);
                    snprintf(e->title,sizeof e->title,"%s",base_name(p));
                    char up[1024]; library_parent(p,up,sizeof up);
                    snprintf(e->artist,sizeof e->artist,"%s",up);
                } else rs_add_track_row(p);
            }
    } else if (v == VIEW_PLS) {
        LibEntry *e=rs_add(VROOT_NEW,"+",LIB_DIR);
        snprintf(e->title,sizeof e->title,"+ NEW PLAYLIST");
        snprintf(e->artist,sizeof e->artist,"an empty playlist, named for today");
        e=rs_add(VROOT_PREP,"PREPARE",LIB_DIR);
        snprintf(e->title,sizeof e->title,"PREPARE");
        int nc=list_count(PREP_LIST);
        snprintf(e->artist,sizeof e->artist,"%d track%s waiting for the set",nc,nc==1?"":"s");
        e=rs_add(VROOT_HIST,"HISTORY",LIB_DIR);
        snprintf(e->title,sizeof e->title,"HISTORY");
        nc=library_played_count();
        snprintf(e->artist,sizeof e->artist,"%d played this set",nc);
        for (int i=0;i<plist_count();i++) {
            char path[1024]; snprintf(path,sizeof path,"%s%s",VROOT_PL,plist_name(i));
            e=rs_add(path,plist_name(i),LIB_DIR);
            snprintf(e->title,sizeof e->title,"%s",plist_name(i));
            nc=list_count(plist_name(i));
            snprintf(e->artist,sizeof e->artist,"playlist \xC2\xB7 %d track%s",nc,nc==1?"":"s");
        }
        for (int i=0;i<xml_count();i++) {
            e=rs_add(xml_get(i),base_name(xml_get(i)),LIB_DIR);
            snprintf(e->title,sizeof e->title,"%s",base_name(xml_get(i)));
            snprintf(e->artist,sizeof e->artist,"rekordbox XML (read-only)");
        }
    } else if (v == VIEW_PL) {
        LibEntry *e=rs_add(VROOT_PLS,"..",LIB_UP);
        snprintf(e->title,sizeof e->title,"ALL PLAYLISTS");
        snprintf(e->artist,sizeof e->artist,"PLAYLISTS");
        rs_add_list_rows(dir + strlen(VROOT_PL));
    } else if (v == VIEW_PREP) rs_add_list_rows(PREP_LIST);
    else if (v == VIEW_HIST) {
        for (int i=0;i<g_npl;i++) rs_add_track_row(g_pl[i].path);
    }
}

/* would the host play this track from the SD card? duration 0: not analysed
 * yet, estimated from the file header or size as in the host's own browser */
int library_row_discplay(const char *path, int duration) {
    struct stat st;
    if (stat(path, &st) != 0) return 0;
    double len = duration > 0 ? duration : st.st_size > 1000000 ? decoder_estimate_seconds(path, (long long)st.st_size) : -1;
    return acache_is_discplay((long long)st.st_size, len);
}

int library_scan_remote(const char *root, const char *cache, int rate,
                        RemoteLibEntry **out, char (**out_paths)[1024], int *count)
{
    (void)rate;
    *out = NULL; *out_paths = NULL; *count = 0;
    rs_cap = 64; rs_n = 0; rs_ntracks = 0; rs_ndirs = 0;
    rs_buf = calloc((size_t)rs_cap, sizeof(RScan));
    if (!rs_buf) return -1;

    /* phase 1: collect entries */
    if (!strncmp(root, "@d4a/", 5)) rs_scan_virtual(root);
    else rs_scan_physical(root);

    int v = library_view_of(root);
    if (rs_n && v == VIEW_FOLDER)
        qsort(rs_buf, (size_t)rs_n, sizeof(RScan), cmp_entry);

    /* phase 2: tags + analysis cache */
    for (int i = 0; i < rs_n; i++) {
        LibEntry *e = &rs_buf[i].e;
        if (e->kind != LIB_TRACK) continue;
        if (!e->title[0]) read_tags(e->path, e->title, sizeof e->title,
                                     e->artist, sizeof e->artist, e->key, sizeof e->key);
        e->key_det = -1;
        if (e->damaged == 0) e->damaged = check_mark_load(cache, e->path);
        AnalysisResult r;
        if (cache_load(cache, e->path, &r) == 0) {
            e->key_det = r.key; e->bpm = r.bpm; e->duration = r.duration;
            e->state = r.bpm > 0 ? 1 : -1; e->user_grid = r.user_grid;
            free(r.wave);
        }
    }

    /* phase 3: build output arrays */
    int n = rs_n;
    *out = calloc(n ? (size_t)n : 1, sizeof(RemoteLibEntry));
    *out_paths = calloc(n ? (size_t)n : 1, sizeof(char[1024]));
    if (!*out || !*out_paths) { free(*out); free(*out_paths); free(rs_buf);
                                 *out=NULL; *out_paths=NULL; rs_buf=NULL; return -1; }
    *count = n;
    for (int i = 0; i < n; i++) {
        LibEntry *s = &rs_buf[i].e;
        RemoteLibEntry *r = &(*out)[i];
        memset(r, 0, sizeof *r);
        snprintf((*out_paths)[i], 1024, "%s", s->path);
        r->kind = s->kind;
        snprintf(r->title, sizeof r->title, "%.95s", s->title[0] ? s->title : s->rel);
        snprintf(r->artist, sizeof r->artist, "%.95s", s->artist);
        snprintf(r->rel, sizeof r->rel, "%.255s", s->rel);
        if (s->kind == LIB_TRACK) {
            int key = key_resolve(s->key, s->key_det);
            r->bpm100 = s->state==1 && s->bpm>0 ? (uint32_t)lround(s->bpm*100) : 0;
            r->key = (uint32_t)(key<0 ? -1 : key);
            r->dur = s->duration>0 ? (uint32_t)s->duration : 0;
            r->flags = (fav_is(s->path)?RL_FAV:0)|(s->stems?RL_STEMS:0)|
                       (s->user_grid?RL_GRID:0)|(s->damaged>0?RL_DAMAGED:0)|
                       (s->damaged<=0&&library_row_discplay(s->path,(int)s->duration)?RL_DISCPLAY:0)|
                       ((uint32_t)(library_played(s->path)&0xfff)<<8);
        } else {
            r->key = 0xffffffffu;
            if (!strcmp(s->path, VROOT_NEW)) r->flags = RL_NEW;
        }
    }
    free(rs_buf); rs_buf = NULL;
    return 0;
}
