/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Decoding, tags, the per-deck loader thread and the analysis cache.
 *
 * A load: track_load() makes the Track and starts a loader thread, which
 * decodes into 64k-frame int16 chunks (pcm_alloc: every chunk counts towards
 * g_pcm_bytes, the 1 GB budget) and publishes frames_ready as it goes, so a
 * deck can play the start while the rest decodes. Then it analyses (BPM,
 * grid, waveform, loudness, key: analysis.c / key.c) unless the cache file
 * (<hash>.od2, CACHE_VER) already has it. With stems (stems.c) the four stems
 * are decoded instead of the track file -- load_stems() -- and they replace
 * its PCM; if they don't fit or don't match the track, the plain file plays.
 *
 * A new audio format: a decoder in decoder_open() / decoder_read() (they
 * hide dr_mp3 / dr_flac / dr_wav / m4a.c behind one interface) and its extension in
 * is_audio_file() (here; the browser uses it). Bump CACHE_VER only when the analysis itself
 * changes: every library is analysed again after that. */
#define _GNU_SOURCE
#include "tmpname.h"
#include "od2.h"
#include "m4a.h"
#include <utime.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "plat.h"

static const char *ext_of(const char *p) {
    const char *d = strrchr(p, '.');
    return d ? d + 1 : "";
}


/* ---- tags: ID3v2 TIT2 / TPE1 / TKEY (M4A: ©nam / ©ART / initialkey),
 *      else "Artist - Title.ext" ------------------------------------------ */

static void utf8_put(char **o, char *end, unsigned cp) {
    char *p = *o;
    if (cp < 0x80) { if (p + 1 >= end) return; *p++ = (char)cp; }
    else if (cp < 0x800) { if (p + 2 >= end) return; *p++ = 0xC0 | (cp >> 6); *p++ = 0x80 | (cp & 63); }
    else if (cp < 0x10000) { if (p + 3 >= end) return; *p++ = 0xE0 | (cp >> 12); *p++ = 0x80 | ((cp >> 6) & 63); *p++ = 0x80 | (cp & 63); }
    else { if (p + 4 >= end) return; *p++ = 0xF0 | (cp >> 18); *p++ = 0x80 | ((cp >> 12) & 63); *p++ = 0x80 | ((cp >> 6) & 63); *p++ = 0x80 | (cp & 63); }
    *o = p;
}

static void id3_text(const unsigned char *f, int len, char *dst, size_t dn) {
    if (len < 1 || dn < 2) return;
    int enc = f[0]; const unsigned char *p = f + 1; const unsigned char *e = f + len;
    char *o = dst, *end = dst + dn - 1;
    if (enc == 0) { for (; p < e && *p; p++) utf8_put(&o, end, *p); }
    else if (enc == 3) { for (; p < e && *p && o < end; p++) *o++ = (char)*p; }
    else {
        int be = (enc == 2);
        if (enc == 1 && e - p >= 2) {
            if (p[0] == 0xFF && p[1] == 0xFE) { be = 0; p += 2; }
            else if (p[0] == 0xFE && p[1] == 0xFF) { be = 1; p += 2; }
        }
        while (p + 1 < e) {
            unsigned u = be ? (p[0] << 8 | p[1]) : (p[1] << 8 | p[0]);
            p += 2;
            if (!u) break;
            if (u >= 0xD800 && u < 0xDC00 && p + 1 < e) {
                unsigned lo = be ? (p[0] << 8 | p[1]) : (p[1] << 8 | p[0]);
                p += 2;
                u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00);
            }
            utf8_put(&o, end, u);
        }
    }
    *o = 0;
    /* trim */
    while (o > dst && (o[-1] == ' ' || o[-1] == '\t')) *--o = 0;
}

static void from_filename(const char *path, char *title, size_t tn, char *artist, size_t an) {
    const char *b = strrchr(path, '/'); b = b ? b + 1 : path;
    char tmp[512]; snprintf(tmp, sizeof tmp, "%s", b);
    char *dot = strrchr(tmp, '.'); if (dot) *dot = 0;
    for (char *c = tmp; *c; c++) if (*c == '_') *c = ' ';
    char *sep = strstr(tmp, " - ");
    if (sep && !artist[0]) { *sep = 0; snprintf(artist, an, "%s", tmp); snprintf(title, tn, "%s", sep + 3); }
    else if (!title[0]) snprintf(title, tn, "%s", tmp);
}

/* ID3v2 album and genre, for the browser's ALBUM / GENRE columns */
void library_tags_ext(const char *path, char *album, size_t aln, char *genre, size_t gn) {
    album[0] = genre[0] = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return;
    unsigned char h[10];
    if (fread(h, 1, 10, f) == 10 && !memcmp(h, "ID3", 3) && (h[3] == 3 || h[3] == 4)) {
        int ver = h[3];
        uint32_t size = (h[6] & 127) << 21 | (h[7] & 127) << 14 | (h[8] & 127) << 7 | (h[9] & 127);
        if (size > 0 && size < 8 * 1024 * 1024) {
            unsigned char *buf = malloc(size);
            if (buf && fread(buf, 1, size, f) == size) {
                uint32_t p = 0;
                if (h[5] & 0x40 && size > 4)
                    p = ver == 4 ? ((buf[0] & 127) << 21 | (buf[1] & 127) << 14 | (buf[2] & 127) << 7 | (buf[3] & 127))
                                 : (uint32_t)(buf[0] << 24 | buf[1] << 16 | buf[2] << 8 | buf[3]) + 4;
                while (p + 10 <= size && buf[p]) {
                    const unsigned char *fr = buf + p;
                    uint32_t fs = ver == 4 ? ((fr[4] & 127) << 21 | (fr[5] & 127) << 14 | (fr[6] & 127) << 7 | (fr[7] & 127))
                                           : (uint32_t)(fr[4] << 24 | fr[5] << 16 | fr[6] << 8 | fr[7]);
                    if (fs == 0 || p + 10 + fs > size) break;
                    if (!memcmp(fr, "TALB", 4)) id3_text(fr + 10, fs, album, aln);
                    else if (!memcmp(fr, "TCON", 4)) id3_text(fr + 10, fs, genre, gn);
                    p += 10 + fs;
                }
            }
            free(buf);
        }
    }
    fclose(f);
    if (genre[0] == '(') {                         /* "(17)" or "(17)Rock": keep the words */
        char *e = strchr(genre, ')');
        if (e && e[1]) memmove(genre, e + 1, strlen(e + 1) + 1);
    }
}

void read_tags(const char *path, char *title, size_t tn, char *artist, size_t an, char *key, size_t kn) {
    title[0] = artist[0] = key[0] = 0;
    if (!strcasecmp(ext_of(path), "m4a")) {
        m4a_tags(path, title, tn, artist, an, key, kn);
        if (!title[0] || !artist[0]) from_filename(path, title, tn, artist, an);
        return;
    }
    FILE *f = fopen(path, "rb");
    if (f) {
        unsigned char h[10];
        if (fread(h, 1, 10, f) == 10 && !memcmp(h, "ID3", 3) && (h[3] == 3 || h[3] == 4)) {
            int ver = h[3];
            uint32_t size = (h[6] & 127) << 21 | (h[7] & 127) << 14 | (h[8] & 127) << 7 | (h[9] & 127);
            if (size > 0 && size < 8 * 1024 * 1024) {
                unsigned char *buf = malloc(size);
                if (buf && fread(buf, 1, size, f) == size) {
                    uint32_t p = 0;
                    if (h[5] & 0x40 && size > 4) {         /* extended header */
                        uint32_t es = ver == 4 ? ((buf[0] & 127) << 21 | (buf[1] & 127) << 14 | (buf[2] & 127) << 7 | (buf[3] & 127))
                                               : (buf[0] << 24 | buf[1] << 16 | buf[2] << 8 | buf[3]) + 4;
                        p = es;
                    }
                    while (p + 10 <= size && buf[p]) {
                        const unsigned char *fr = buf + p;
                        uint32_t fs = ver == 4 ? ((fr[4] & 127) << 21 | (fr[5] & 127) << 14 | (fr[6] & 127) << 7 | (fr[7] & 127))
                                               : (uint32_t)(fr[4] << 24 | fr[5] << 16 | fr[6] << 8 | fr[7]);
                        if (fs == 0 || p + 10 + fs > size) break;
                        if (!memcmp(fr, "TIT2", 4)) id3_text(fr + 10, fs, title, tn);
                        else if (!memcmp(fr, "TPE1", 4)) id3_text(fr + 10, fs, artist, an);
                        else if (!memcmp(fr, "TKEY", 4)) id3_text(fr + 10, fs, key, kn);
                        p += 10 + fs;
                    }
                }
                free(buf);
            }
        }
        fclose(f);
    }
    if (!title[0] || !artist[0]) from_filename(path, title, tn, artist, an);
}

/* ---- cache ------------------------------------------------------------- */

#define CACHE_MAGIC "OD2C"
#define CACHE_VER 10  /* 10: kick energy on the off-beat before doubling to 233+; 9: harmonic comb filter candidates, improved octave test, weighted phase */
/* the file's version word also carries the BPM range the result was made for
 * (Settings > BPM range): another range reads as "not analysed yet" */
static uint32_t cache_ver(void) { return CACHE_VER | (uint32_t)atomic_load(&g_bpm_lo) << 16; }

static void cache_file(const char *dir, const char *path, char *out, size_t n) {
    struct stat st; memset(&st, 0, sizeof st); stat(path, &st);
    const char *b = strrchr(path, '/'); b = b ? b + 1 : path;
    uint64_t h = 1469598103934665603ULL;
    for (const char *c = b; *c; c++) { h ^= (unsigned char)*c; h *= 1099511628211ULL; }
    uint64_t extra[2] = { (uint64_t)st.st_size, (uint64_t)st.st_mtime };
    for (int i = 0; i < 16; i++) { h ^= ((unsigned char *)extra)[i]; h *= 1099511628211ULL; }
    snprintf(out, n, "%s/%016llx.od2", dir, (unsigned long long)h);
}

typedef struct {
    char   magic[4];
    uint32_t ver;
    double bpm, first_beat, audio_start, default_cue, duration, confidence;
    float  wave_gain;
    uint32_t wave_cols;
    float  lufs, lufs_loud, peak_db, lufs_top[4];
    int32_t key; float key_conf;
    int32_t bar_phase;
} CacheHdr;

static void seek_file(const char *dir, const char *path, char *out, size_t n) {
    cache_file(dir, path, out, n);
    size_t l = strlen(out);
    if (l > 4 && !strcmp(out + l - 4, ".od2")) snprintf(out + l - 4, n - (l - 4), ".seek");
}

static void lowres_file(const char *dir, const char *path, char *out, size_t n) {
    cache_file(dir, path, out, n);
    size_t l = strlen(out);
    if (l > 4 && !strcmp(out + l - 4, ".od2")) snprintf(out + l - 4, n - (l - 4), ".lowres");
}

void cache_lowres_file(const char *dir, const char *path, char *out, size_t n) { lowres_file(dir, path, out, n); }
void cache_seek_file(const char *dir, const char *path, char *out, size_t n) { seek_file(dir, path, out, n); }
void cache_mark_used(const char *file) { utime(file, NULL); }   /* the cleanup keeps what was used lately */

static void grid_file(const char *dir, const char *path, char *out, size_t n) {
    cache_file(dir, path, out, n);
    size_t l = strlen(out);
    if (l > 4 && !strcmp(out + l - 4, ".od2")) snprintf(out + l - 4, n - (l - 4), ".grid");
}

void imported_grid_save(const char *dir,const char *path,double bpm,double first) {
    char fn[1200],tmp[1220]; grid_file(dir,path,fn,sizeof fn);
    strcat(fn,".rb"); snprintf(tmp,sizeof tmp,"%s.tmp",fn);
    FILE *f=fopen(tmp,"w");
    if (!f) return;
    fprintf(f,"bpm = %.8f\nfirst_beat = %.8f\n",bpm,first);
    if (!fclose(f)) plat_replace_file(tmp,fn);
}

int grid_override_load(const char *dir, const char *path, double *bpm, double *fb) {
    char fn[1200]; grid_file(dir, path, fn, sizeof fn);
    FILE *f = fopen(fn, "r");
    if (!f) { strcat(fn,".rb"); f=fopen(fn,"r"); }
    if (!f) return 0;
    double b = 0, o = -1; char line[128];
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, " bpm = %lf", &b) == 1) continue;
        sscanf(line, " first_beat = %lf", &o);
    }
    fclose(f);
    if (b < 30 || b > 300 || o < 0) return 0;
    *bpm = b; *fb = o;
    return 1;
}

void grid_override_save(const char *dir, const char *path, double bpm, double fb) {
    char fn[1200], tmp[1300]; grid_file(dir, path, fn, sizeof fn);
    snprintf(tmp, sizeof tmp, "%s.tmp", fn);
    FILE *f = fopen(tmp, "w");
    if (!f) { od2_log("grid: cannot write %s", fn); return; }
    const char *b = strrchr(path, '/');
    fprintf(f, "# decks4all grid edit for %s\nbpm = %.6f\nfirst_beat = %.6f\n", b ? b + 1 : path, bpm, fb);
    if (fclose(f) == 0) plat_replace_file(tmp, fn); else remove(tmp);
}

/* a track's manual GAIN (Settings > Gain & loudness > manual deck GAIN: per track) */
static void gain_file(const char *dir, const char *path, char *out, size_t n) {
    cache_file(dir, path, out, n);
    size_t l = strlen(out);
    if (l > 4 && !strcmp(out + l - 4, ".od2")) snprintf(out + l - 4, n - (l - 4), ".gain");
}

int gain_override_load(const char *dir, const char *path, float *db) {
    char fn[1200]; gain_file(dir, path, fn, sizeof fn);
    FILE *f = fopen(fn, "r");
    if (!f) return 0;
    float g = 0; char line[128]; int ok = 0;
    while (fgets(line, sizeof line, f)) if (sscanf(line, " gain_db = %f", &g) == 1) ok = 1;
    fclose(f);
    if (!ok || !(g >= -12 && g <= 12)) return 0;
    *db = g;
    return 1;
}

void gain_override_save(const char *dir, const char *path, float db) {
    char fn[1200], tmp[1300]; gain_file(dir, path, fn, sizeof fn);
    if (fabsf(db) < 0.05f) { remove(fn); return; }
    snprintf(tmp, sizeof tmp, "%s.tmp", fn);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    const char *b = strrchr(path, '/');
    fprintf(f, "# decks4all manual GAIN for %s\ngain_db = %.1f\n", b ? b + 1 : path, db);
    if (fclose(f) == 0) plat_replace_file(tmp, fn); else remove(tmp);
}

/* stem alignment, cached per set of stems: <hash of the first stem>.stemoff */
static int stemoff_load(const char *dir, const char *first_stem, const char *track, int rate, int *off) {
    char fn[1200]; cache_file(dir, first_stem, fn, sizeof fn);
    size_t l = strlen(fn); if (l > 4) snprintf(fn + l - 4, sizeof fn - (l - 4), ".stemoff");
    char tk[1200]; cache_file(dir, track, tk, sizeof tk);
    const char *th = strrchr(tk, '/'); th = th ? th + 1 : tk;
    FILE *f = fopen(fn, "r");
    if (!f) return -1;
    double sec = 0; int match = -1; char line[256], tr[256] = "";
    while (fgets(line, sizeof line, f)) {
        sscanf(line, " offset_seconds = %lf", &sec);
        sscanf(line, " match = %d", &match);
        sscanf(line, " track = %255s", tr);
    }
    fclose(f);
    if (match < 0 || strcmp(tr, th)) return -1;      /* made for another track file */
    *off = (int)lround(sec * rate);
    return match;
}
static void stemoff_save(const char *dir, const char *first_stem, const char *track, int rate, int off, int match) {
    char fn[1200]; cache_file(dir, first_stem, fn, sizeof fn);
    size_t l = strlen(fn); if (l > 4) snprintf(fn + l - 4, sizeof fn - (l - 4), ".stemoff");
    char tk[1200]; cache_file(dir, track, tk, sizeof tk);
    const char *th = strrchr(tk, '/'); th = th ? th + 1 : tk;
    FILE *f = fopen(fn, "w");
    if (!f) return;
    fprintf(f, "# decks4all stems of %s\noffset_seconds = %.6f\nmatch = %d\ntrack = %s\n", track, (double)off / rate, match, th);
    fclose(f);
}

static void check_file(const char *dir, const char *path, char *out, size_t n) {
    cache_file(dir, path, out, n);
    size_t l = strlen(out);
    if (l > 4 && !strcmp(out + l - 4, ".od2")) snprintf(out + l - 4, n - (l - 4), ".chk");
}
int check_mark_load(const char *dir, const char *path) {
    char fn[1200]; check_file(dir, path, fn, sizeof fn);
    FILE *f = fopen(fn, "r");
    if (!f) return -1;
    char line[256]; int bad = -1;
    while (fgets(line, sizeof line, f)) if (sscanf(line, "damaged = %d", &bad) == 1) break;
    fclose(f);
    return bad < 0 ? -1 : bad != 0;
}
void check_mark_save(const char *dir, const char *path, int bad) {
    char fn[1200], tmp[1300]; check_file(dir, path, fn, sizeof fn);
    snprintf(tmp, sizeof tmp, "%s.tmp", fn);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "# decks4all decode check of %s\ndamaged = %d\n", path, bad != 0);
    if (fclose(f) == 0) plat_replace_file(tmp, fn); else remove(tmp);
}

/* a track's hot cues, seconds ("hotcue_3 = 61.234"); the file goes when all are cleared */
static void hotcue_file(const char *dir, const char *path, char *out, size_t n) {
    cache_file(dir, path, out, n);
    size_t l = strlen(out);
    if (l > 4 && !strcmp(out + l - 4, ".od2")) snprintf(out + l - 4, n - (l - 4), ".cues");
}

int hotcue_load(const char *dir, const char *path, double *cues) {
    char fn[1200]; hotcue_file(dir, path, fn, sizeof fn);
    FILE *f = fopen(fn, "r");
    if (!f) return 0;
    char line[128]; int i, n = 0; double s;
    while (fgets(line, sizeof line, f))
        if (sscanf(line, " hotcue_%d = %lf", &i, &s) == 2 && i >= 1 && i <= NHOTCUES && s >= 0) { cues[i - 1] = s; n++; }
    fclose(f);
    return n;
}

void hotcue_save(const char *dir, const char *path, const double *cues) {
    char fn[1200], tmp[1300]; hotcue_file(dir, path, fn, sizeof fn);
    int any = 0;
    for (int i = 0; i < NHOTCUES; i++) any |= cues[i] >= 0;
    if (!any) { remove(fn); return; }
    snprintf(tmp, sizeof tmp, "%s.tmp", fn);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    const char *b = strrchr(path, '/');
    fprintf(f, "# decks4all hot cues for %s (seconds)\n", b ? b + 1 : path);
    for (int i = 0; i < NHOTCUES; i++) if (cues[i] >= 0) fprintf(f, "hotcue_%d = %.4f\n", i + 1, cues[i]);
    if (fclose(f) == 0) plat_replace_file(tmp, fn); else remove(tmp);
}

void grid_override_clear(const char *dir, const char *path) {
    char fn[1200]; grid_file(dir, path, fn, sizeof fn);
    remove(fn);
}

void grid_apply_override(const char *dir, const char *path, AnalysisResult *r) {
    double b, o;
    if (grid_override_load(dir, path, &b, &o)) {
        r->bpm = b; r->first_beat = o; r->bar_phase = 0; r->user_grid = 1;
    }
}

int cache_load(const char *dir, const char *path, AnalysisResult *r) {
    if (cache_load_raw(dir, path, r) != 0) return -1;
    grid_apply_override(dir, path, r);
    return 0;
}

int cache_load_raw(const char *dir, const char *path, AnalysisResult *r) {
    char fn[1200]; cache_file(dir, path, fn, sizeof fn);
    FILE *f = fopen(fn, "rb");
    if (!f) return -1;
    CacheHdr h;
    int ok = fread(&h, sizeof h, 1, f) == 1 && !memcmp(h.magic, CACHE_MAGIC, 4) && h.ver == cache_ver();
    /* older versions saved every column of a long track: keep the first
     * MAX_WAVE_COLS (all a deck can show) instead of rejecting the file */
    if (ok && h.wave_cols > (uint32_t)MAX_WAVE_COLS) h.wave_cols = MAX_WAVE_COLS;
    if (ok) {
        memset(r, 0, sizeof *r);
        r->bpm = h.bpm; r->first_beat = h.first_beat; r->audio_start = h.audio_start;
        r->default_cue = h.default_cue; r->duration = h.duration; r->confidence = h.confidence;
        r->wave_gain = h.wave_gain; r->wave_cols = h.wave_cols;
        r->lufs = h.lufs; r->lufs_loud = h.lufs_loud; r->peak_db = h.peak_db;
        memcpy(r->lufs_top, h.lufs_top, sizeof r->lufs_top);
        r->key = h.key; r->key_conf = h.key_conf;
        r->bar_phase = h.bar_phase;
        r->wave = malloc((size_t)h.wave_cols * NBANDS + 1);
        ok = fread(r->wave, NBANDS, h.wave_cols, f) == h.wave_cols;
        if (!ok) { free(r->wave); r->wave = NULL; }
    }
    fclose(f);
    return ok ? 0 : -1;
}

void cache_save(const char *dir, const char *path, const AnalysisResult *r) {
    char fn[1200], tmp[1300];
    cache_file(dir, path, fn, sizeof fn);
    tmp_name(fn, tmp, sizeof tmp);                     /* a deck and the library may save it at once */
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    CacheHdr h; memset(&h, 0, sizeof h);
    memcpy(h.magic, CACHE_MAGIC, 4); h.ver = cache_ver();
    h.bpm = r->bpm; h.first_beat = r->first_beat; h.audio_start = r->audio_start;
    h.default_cue = r->default_cue; h.duration = r->duration; h.confidence = r->confidence;
    /* a long track's analysis has more columns than a deck shows; store only
     * those, so cache_load_raw() accepts the file and the track is not
     * analysed again on every start */
    uint32_t cols = r->wave_cols > MAX_WAVE_COLS ? (uint32_t)MAX_WAVE_COLS : (uint32_t)r->wave_cols;
    h.wave_gain = r->wave_gain; h.wave_cols = cols;
    h.lufs = r->lufs; h.lufs_loud = r->lufs_loud; h.peak_db = r->peak_db;
    memcpy(h.lufs_top, r->lufs_top, sizeof h.lufs_top);
    h.key = r->key; h.key_conf = r->key_conf;
    h.bar_phase = r->bar_phase;
    int ok = fwrite(&h, sizeof h, 1, f) == 1 &&
             (cols == 0 || fwrite(r->wave, NBANDS, cols, f) == (size_t)cols);
    ok &= fclose(f) == 0;
    if (ok) plat_replace_file(tmp, fn); else remove(tmp);
}

/* ---- tracks ------------------------------------------------------------ */

static char g_cache_dir[1024];
const char *track_cache_dir(void) { return g_cache_dir; }
extern _Atomic int g_loaders;          /* library.c pauses while > 0 */

void track_retain(Track *t) { if (t) atomic_fetch_add(&t->refs, 1); }

/* decoded-audio chunks, counted so stems can stay inside the memory budget */
#define CHUNK_BYTES ((long long)CHUNK_FRAMES * 2 * sizeof(int16_t))
#define SYNC_FRAMES 44100                               /* track_read_sync(): decoded 1 s at a time */
static int16_t *pcm_alloc(void) {
    int16_t *c = calloc((size_t)CHUNK_FRAMES * 2, sizeof(int16_t));
    if (c) {
        long long now = atomic_fetch_add(&g_pcm_bytes, CHUNK_BYTES) + CHUNK_BYTES, pk = atomic_load(&g_pcm_peak);
        while (now > pk && !atomic_compare_exchange_weak(&g_pcm_peak, &pk, now)) { }
    }
    return c;
}
static void pcm_free(int16_t *c) {
    if (!c) return;
    free(c); atomic_fetch_sub(&g_pcm_bytes, CHUNK_BYTES);
}
typedef struct { Decoder *d; int64_t at; int n; int16_t buf[SYNC_FRAMES * 2]; } SyncRd;

int track_read_sync(Track *t, int64_t f, int16_t *out, int n) {
    if (f < 0 || n <= 0) return 0;
    if (track_run(t, f, n) == n) {                     /* decoded: copy from the chunks */
        const int16_t *c = t->chunk[f >> CHUNK_SHIFT] + 2 * (f & CHUNK_MASK);
        memcpy(out, c, (size_t)n * 2 * sizeof *out);
        return n;
    }
    if (!t->windowed || (!t->file_data && !t->disc) || n > SYNC_FRAMES) return 0;
    SyncRd *r = t->sync_rd;
    if (!r) {
        if (!(r = calloc(1, sizeof *r))) return 0;
        r->d = t->disc ? decoder_open(t->path, t->rate) : decoder_open_mem(t->file_data, t->file_size, t->path, t->rate);
        if (!r->d) { free(r); return 0; }
        char sf[1200]; seek_file(g_cache_dir, t->path, sf, sizeof sf);
        decoder_seek_table_load(r->d, sf);              /* MP3: the cache thread's table, not a second scan here */
        t->sync_rd = r;
    }
    if (f < r->at || f + n > r->at + r->n) {           /* refill 1 s from f */
        if (decoder_seek(r->d, f)) return 0;
        int got = 0;
        while (got < SYNC_FRAMES) { int k = decoder_read(r->d, r->buf + 2 * got, SYNC_FRAMES - got > 4096 ? 4096 : SYNC_FRAMES - got); if (k <= 0) break; got += k; }
        r->at = f; r->n = got;
        if (f + n > r->at + r->n) return 0;
    }
    memcpy(out, r->buf + 2 * (f - r->at), (size_t)n * 2 * sizeof *out);
    return n;
}

int16_t *track_pcm_alloc(void) { return pcm_alloc(); }
void     track_pcm_free(int16_t *c) { pcm_free(c); }

static void stems_free(Track *t) {
    if (!t->stem) return;
    for (int k = 0; k < NSTEMS; k++) for (int i = 0; i < MAX_CHUNKS; i++) pcm_free(t->stem[k][i]);
    free(t->stem);
    t->stem = NULL;
}
/* room for `bytes` more decoded audio? (1 GB rule, and what Linux says is free) */
static int pcm_budget(long long bytes) {
    if (atomic_load(&g_pcm_bytes) + bytes > (long long)STEM_MEM_MAX_MB << 20) return 0;
    long av = mem_available_mb();
    return av < 0 || av - (long)(bytes >> 20) >= STEM_MEM_RESERVE_MB;
}

void track_release(Track *t) {
    if (!t) return;
    if (atomic_fetch_sub(&t->refs, 1) != 1) { atomic_store(&t->cancel, 1); return; }
    pcmcache_stop(t->cache);                            /* windowed: its thread writes the chunk table */
    atomic_fetch_sub(&g_acache_spent, (long long)t->file_size + (long long)lowres_bytes(t->lowres));
    lowres_free(t->lowres);
    if (t->sync_rd) { decoder_close(((SyncRd *)t->sync_rd)->d); free(t->sync_rd); }
    free(t->file_data);
    for (int i = 0; i < MAX_CHUNKS; i++) if (t->chunk[i]) pcm_free(t->chunk[i]);   /* sparse for windowed tracks */
    stems_free(t);
    free(t->swave);
    free(t->wave);
    free(t);
}

static void lower_priority(int niceness) {
    plat_lower_thread(niceness);
}

static void apply_loudness(Track *t, const AnalysisResult *r) {
    t->lufs = r->lufs; t->lufs_loud = r->lufs_loud; t->peak_db = r->peak_db;
    memcpy(t->lufs_top, r->lufs_top, sizeof t->lufs_top);
    t->key_det = r->key;
    atomic_store_explicit(&t->loud_ok, r->lufs > LOUD_UNKNOWN + 1 ? 1 : -1, memory_order_release);
}

static void apply_result(Track *t, const AnalysisResult *r) {
    t->bpm = r->bpm; t->first_beat = r->first_beat; t->bar_phase = r->bar_phase;
    t->audio_start = r->audio_start; t->default_cue = r->default_cue; t->wave_gain = r->wave_gain;
    apply_loudness(t, r);
    atomic_store_explicit(&t->analysed, r->bpm > 0 ? 1 : -1, memory_order_release);
}

/* Decode the stems into t->stem (lined up with the track file by `off`
 * frames), feeding the analyser their sum. 0 done, -1 out of memory (the
 * caller falls back to the plain track), -2 a stem file cannot be read. */
static int load_stems(Track *t, char sp[NSTEMS][1024], int mask, int off, Analyzer *an) {
    Decoder *dec[NSTEMS] = { 0 };
    for (int k = 0; k < NSTEMS; k++)
        if (mask >> k & 1 && !(dec[k] = decoder_open(sp[k], t->rate))) {
            od2_log("stems: cannot open %s", sp[k]);
            for (int j = 0; j < NSTEMS; j++) if (dec[j]) decoder_close(dec[j]);
            return -2;
        }
    int16_t (*b)[4096 * 2] = malloc(sizeof(int16_t) * NSTEMS * 4096 * 2);
    int16_t mix[4096 * 2];
    if (!b) { for (int j = 0; j < NSTEMS; j++) if (dec[j]) decoder_close(dec[j]); return -1; }
    if (off > 0)                                       /* stems start late: skip their head */
        for (int k = 0; k < NSTEMS; k++) {
            if (!dec[k]) continue;
            int left = off;
            while (left > 0) { int r = decoder_read(dec[k], b[k], left < 4096 ? left : 4096); if (r <= 0) break; left -= r; }
        }
    t->stem = calloc(NSTEMS, sizeof *t->stem);
    t->swave = calloc((size_t)MAX_WAVE_COLS, NSTEMS);
    t->stem_mask = mask;
    int64_t f = off < 0 ? -off : 0;                    /* stems start early: silence first */
    int col = 0; float pk[NSTEMS] = { 0 };
    double cpf = WAVE_CPS / t->rate;
    int res = 0;
    while (!atomic_load(&t->cancel)) {
        int n = 0, got[NSTEMS] = { 0 };
        for (int k = 0; k < NSTEMS; k++) if (dec[k]) { got[k] = decoder_read(dec[k], b[k], 4096); if (got[k] > n) n = got[k]; }
        if (n <= 0) break;
        for (int k = 0; k < NSTEMS; k++) {               /* a shorter stem: silence */
            if (!dec[k]) continue;
            if (got[k] < 0) got[k] = 0;
            if (got[k] < n) memset(b[k] + 2 * got[k], 0, sizeof(int16_t) * 2 * (n - got[k]));
        }
        /* chunks for this block, inside the budget */
        int64_t last = f + n - 1;
        if ((last >> CHUNK_SHIFT) >= MAX_CHUNKS) break;
        for (int64_t ci = f >> CHUNK_SHIFT; ci <= last >> CHUNK_SHIFT; ci++)
            for (int k = 0; k < NSTEMS; k++) {
                if (!dec[k] || t->stem[k][ci]) continue;
                if (!pcm_budget(CHUNK_BYTES) || !(t->stem[k][ci] = pcm_alloc())) { res = -1; goto done; }
            }
        for (int i = 0; i < n; i++) {
            int64_t fr = f + i;
            int ci = (int)(fr >> CHUNK_SHIFT), o = (int)(fr & CHUNK_MASK) * 2;
            int sl = 0, sr = 0;
            for (int k = 0; k < NSTEMS; k++) {
                if (!dec[k]) continue;
                int16_t l = b[k][2 * i], r = b[k][2 * i + 1];
                t->stem[k][ci][o] = l; t->stem[k][ci][o + 1] = r;
                sl += l; sr += r;
                float a = fabsf((l + r) * (0.5f / 32768.f)); if (a > pk[k]) pk[k] = a;
            }
            mix[2 * i] = (int16_t)(sl > 32767 ? 32767 : sl < -32768 ? -32768 : sl);
            mix[2 * i + 1] = (int16_t)(sr > 32767 ? 32767 : sr < -32768 ? -32768 : sr);
            int c = (int)(fr * cpf);
            if (c != col) {                              /* a waveform column is complete */
                if (col >= 0 && col < MAX_WAVE_COLS)
                    for (int k = 0; k < NSTEMS; k++) { t->swave[col * NSTEMS + k] = (uint8_t)(255.f * sqrtf(pk[k] > 1 ? 1 : pk[k])); pk[k] = 0; }
                if (col + 1 <= MAX_WAVE_COLS) atomic_store_explicit(&t->swave_cols, col + 1, memory_order_release);
                col = c;
            }
        }
        if (an) analyzer_feed(an, mix, n);
        f += n;
        atomic_store_explicit(&t->frames_ready, f, memory_order_release);
    }
done:
    free(b);
    for (int k = 0; k < NSTEMS; k++) if (dec[k]) decoder_close(dec[k]);
    if (res == 0) t->total_frames = f;
    return res;
}

static void finish_analysis(Track *t, Analyzer *an, int cancelled) {
    if (!an) return;
    if (!cancelled) {
        AnalysisResult r;
        if (analyzer_finish(an, &r) == 0) {
            cache_save(g_cache_dir, t->path, &r);
            grid_apply_override(g_cache_dir, t->path, &r);
            apply_result(t, &r);
            library_note(t->path, &r);
            od2_log("analysis: %s  %.2f BPM  first beat %.3f s  cue %.3f s  (conf %.2f)",
                    t->title, r.bpm, r.first_beat, r.default_cue, r.confidence);
        } else {
            t->audio_start = r.audio_start; t->default_cue = r.audio_start; t->wave_gain = r.wave_gain;
            apply_loudness(t, &r);
            atomic_store(&t->analysed, -1);
        }
        free(r.wave);
    }
    analyzer_free(an);
}

static unsigned char *read_file(const char *path, size_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    unsigned char *b = NULL;
    if (fseeko(f, 0, SEEK_END) == 0) {
        off_t n = ftello(f);
        if (n > 0 && fseeko(f, 0, SEEK_SET) == 0 && (b = malloc((size_t)n)) && fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); b = NULL; }
        if (b) *size = (size_t)n;
    }
    fclose(f);
    return b;
}

/* A long track: keep only the playhead window and the jump points decoded
 * (pcmcache.c), from the file held in RAM. The loader makes one pass over
 * the whole track for the analysis when it is not cached, without keeping
 * the audio. Returns 0 when it took the track, -1 to decode it the usual way. */
static int load_windowed(Track *t, int cached, double t0) {
    size_t size = 0;
    unsigned char *data = NULL;
    struct stat st;
    long long fbytes = stat(t->path, &st) == 0 ? (long long)st.st_size : 0;
    if (acache_file_too_big(fbytes)) t->disc = 1;         /* windowed already (caching off may have fallen back here) */
    else if (!(data = read_file(t->path, &size))) t->disc = 1;   /* cannot hold it in RAM: from the SD card */
    Decoder *d = t->disc ? decoder_open(t->path, t->rate) : decoder_open_mem(data, size, t->path, t->rate);
    if (d) decoder_set_cancel(d, &t->cancel);          /* MP3 without a length header: a scan, stopped by an unload */
    int64_t len = d ? decoder_length(d) : -1;
    if (d) decoder_close(d);
    if (len <= 0) { free(data); t->disc = 0; return -1; }
    int64_t cap = (int64_t)MAX_CHUNKS << CHUNK_SHIFT;
    if (len > cap) { od2_log("load: %s is longer than %.0f min: cut there", t->title, cap / (60.0 * t->rate)); len = cap; }
    t->file_data = data; t->file_size = size; t->windowed = 1;
    atomic_fetch_add(&g_acache_spent, (long long)size);
    t->total_frames = len;
    atomic_store_explicit(&t->frames_ready, len, memory_order_release);
    char sf[1200]; seek_file(g_cache_dir, t->path, sf, sizeof sf);
    engine_lock(); t->cache = pcmcache_start(t, sf); engine_unlock();
    if (!t->cache) { od2_log("load: %s -- cannot start its cache", t->title); atomic_store(&t->decode_state, -1); return 0; }
    AcacheSettings s = acache_current();
    if (t->disc) od2_log("load: %s windowed: %.1f s, window %d:%02d, disc play (%.1f MB file)", t->title, (double)len / t->rate,
                         s.window_s / 60, s.window_s % 60, fbytes / 1e6);
    else od2_log("load: %s windowed: %.1f s, window %d:%02d, file %.1f MB in RAM", t->title, (double)len / t->rate,
                 s.window_s / 60, s.window_s % 60, size / 1e6);
    /* ready once the cue region is there (a few hundred ms) */
    for (int i = 0; i < 500 && !atomic_load(&t->cancel); i++) {
        int64_t cue = (int64_t)(t->default_cue * t->rate);
        if (track_run(t, cue, 4096) == 4096 || track_run(t, cue, 4096) == (int)(len - cue)) break;
        SDL_Delay(10);
    }
    atomic_store_explicit(&t->decode_state, 1, memory_order_release);

    /* low-res backup audio: wanted for every long track, for disc play, or
     * because this format needs long pre-roll after a seek */
    char lf[1200]; lowres_file(g_cache_dir, t->path, lf, sizeof lf);
    int want_lr = g_set.acache_lowres == ACACHE_LOWRES_ALL || (g_set.acache_lowres == ACACHE_LOWRES_DISC && t->disc);
    { Decoder *cd = t->disc ? decoder_open(t->path, t->rate) : decoder_open_mem(data, size, t->path, t->rate); if (cd) { want_lr |= decoder_caps(cd).needs_lowres; decoder_close(cd); } }
    Lowres *lr = want_lr ? lowres_load(lf, t->rate) : NULL;
    if (lr) { engine_lock(); t->lowres = lr; engine_unlock(); want_lr = 0; atomic_fetch_add(&g_acache_spent, (long long)lowres_bytes(lr)); cache_mark_used(lf); }
    if (cached && !want_lr) return 0;
    atomic_store(&t->lowres_busy, want_lr);
    /* one pass over the whole track, nothing kept: the analysis (when not
     * cached) and the low-res backup audio (when wanted and not made yet) */
    Decoder *ad = t->disc ? decoder_open(t->path, t->rate) : decoder_open_mem(data, size, t->path, t->rate);
    if (!ad) { atomic_store(&t->lowres_busy, 0); return 0; }
    Analyzer *an = cached ? NULL : analyzer_new(t->rate, t);
    LowresEnc *le = want_lr ? lowres_enc_new(t->rate) : NULL;
    if (le) { lowres_enc_source(le, t->path); lowres_enc_stream(le, lf); }                  /* to the file as it goes, not ~40 MB in RAM (stays in RAM if that fails) */
    int16_t buf[4096 * 2];
    int64_t f = 0; int at_end = 0;
    while (!atomic_load(&t->cancel)) {
        int n = decoder_read(ad, buf, 4096);
        if (n <= 0) { at_end = 1; break; }
        if (an) analyzer_feed(an, buf, n);
        if (le) lowres_enc_feed(le, buf, n);
        f += n;
    }
    if (at_end && an) library_set_damaged(t->path, decoder_damaged(ad));
    decoder_close(ad);
    od2_log("load: %s %s %.1f s in %.2f s", t->title, an ? "analysed" : "made low-res audio for", (double)f / t->rate, now_seconds() - t0);
    if (le) {                                           /* before the beat grid: it takes a while longer */
        if (at_end && lowres_enc_finish(le, lf) == 0 && (lr = lowres_load(lf, t->rate))) {
            engine_lock(); t->lowres = lr; engine_unlock();
            atomic_fetch_add(&g_acache_spent, (long long)lowres_bytes(lr));
            od2_log("load: %s low-res backup audio %.1f MB", t->title, lowres_bytes(lr) / 1e6);
        } else if (!at_end) lowres_enc_free(le);
    }
    atomic_store(&t->lowres_busy, 0);
    finish_analysis(t, an, atomic_load(&t->cancel));
    return 0;
}

static int loader_main(void *p) {
    Track *t = p;
    lower_priority(8);
    atomic_fetch_add(&g_loaders, 1);
    double t0 = now_seconds();
    int cached = atomic_load(&t->analysed) != 0;
    cover_load(&t->cover,t->path);
    atomic_store_explicit(&t->cover_ready,1,memory_order_release);

    /* stems first, when the track has them; any trouble falls back to the track itself */
    if (t->want_stems && g_set.stems_on) {
        char sp[NSTEMS][1024];
        int mask = stems_find(t->path, sp);
        if (mask) {
            atomic_store(&t->stem_state, STEMS_LOADING);
            int first = 0; while (!(mask >> first & 1)) first++;
            int off = 0, match = stemoff_load(g_cache_dir, sp[first], t->path, t->rate, &off);
            if (match < 0) {
                match = stems_offset(t->path, sp, mask, t->rate, &off);
                if (match >= 0) stemoff_save(g_cache_dir, sp[first], t->path, t->rate, off, match);
            }
            int nst = 0; for (int k = 0; k < NSTEMS; k++) nst += mask >> k & 1;
            double dur = t->cached_dur > 0 ? t->cached_dur : 360;
            long long need = (long long)(nst * dur * t->rate) * 2 * (long long)sizeof(int16_t);
            if (match <= 0) { atomic_store(&t->stem_state, STEMS_NO_MATCH); od2_log("stems: %s -- stems do not match the track", t->title); }
            else if (!pcm_budget(need)) { atomic_store(&t->stem_state, STEMS_NO_MEMORY); od2_log("stems: %s -- not enough memory (%lld MB)", t->title, need >> 20); }
            else {
                Analyzer *an = cached ? NULL : analyzer_new(t->rate, t);
                int r = load_stems(t, sp, mask, off, an);
                if (r == 0) {
                    atomic_store(&t->stem_state, STEMS_ON);
                    int cancelled = atomic_load(&t->cancel);
                    atomic_store_explicit(&t->decode_state, cancelled ? -1 : 1, memory_order_release);
                    od2_log("load: %s -- %d stems, %.1f s in %.2f s, %lld MB decoded audio in all", t->title, nst,
                            (double)t->total_frames / t->rate, now_seconds() - t0, atomic_load(&g_pcm_bytes) >> 20);
                    if (an) {
                        if (!cancelled) {
                            AnalysisResult res;
                            if (analyzer_finish(an, &res) == 0) {
                                cache_save(g_cache_dir, t->path, &res);
                                grid_apply_override(g_cache_dir, t->path, &res);
                                apply_result(t, &res);
                                library_note(t->path, &res);
                            } else { t->audio_start = res.audio_start; t->default_cue = res.audio_start; apply_loudness(t, &res); atomic_store(&t->analysed, -1); }
                            free(res.wave);
                        }
                        analyzer_free(an);
                    }
                    atomic_fetch_sub(&g_loaders, 1);
                    track_release(t);
                    return 0;
                }
                /* out of memory half-way (or a stem would not open): drop the stems and play the track */
                engine_lock();
                atomic_store_explicit(&t->frames_ready, 0, memory_order_release);
                int16_t *(*st)[MAX_CHUNKS] = t->stem; t->stem = NULL;
                engine_unlock();
                t->stem = st; stems_free(t);
                atomic_store(&t->swave_cols, 0);
                atomic_store(&t->wave_cols, cached ? atomic_load(&t->wave_cols) : 0);
                if (an) analyzer_free(an);
                atomic_store(&t->stem_state, r == -1 ? STEMS_NO_MEMORY : STEMS_NONE);
                od2_log("stems: %s -- %s, playing the track", t->title, r == -1 ? "ran out of memory" : "a stem could not be read");
            }
        }
    }

    Decoder *dec = decoder_open(t->path, t->rate);
    if (!dec) {
        od2_log("load: cannot open %s", t->path);
        library_set_damaged(t->path, 1);
        atomic_store(&t->decode_state, -1);
        atomic_fetch_sub(&g_loaders, 1);
        track_release(t);
        return 0;
    }
    /* a long track (longer than the decoding window): windowed */
    {
        double len_s = t->cached_dur > 0 ? t->cached_dur : (double)decoder_length(dec) / t->rate;
        AcacheSettings s = acache_current();
        int windowed = len_s > 0 && !acache_is_full_track(len_s, s.window_s, 0, decoder_caps(dec).seekable);
        if (windowed && g_set.acache_off) {                /* caching off: in full, if it fits at all */
            long av = mem_available_mb();
            long long need = acache_pcm_bytes(len_s, t->rate);
            if (av < 0 || need / 1048576 + ACACHE_RESERVE_MB < av) windowed = 0;
            else od2_log("load: %s needs %lld MB in full, %ld MB free: windowed despite caching off", t->title, need >> 20, av);
        }
        if (windowed) {
            decoder_close(dec);
            dec = NULL;
            atomic_fetch_sub(&g_loaders, 1);            /* the library may analyse while this one plays */
            if (load_windowed(t, cached, t0) == 0) { track_release(t); return 0; }
            atomic_fetch_add(&g_loaders, 1);
            dec = decoder_open(t->path, t->rate);
            if (!dec) { atomic_store(&t->decode_state, -1); atomic_fetch_sub(&g_loaders, 1); track_release(t); return 0; }
        }
    }
    Analyzer *an = cached ? NULL : analyzer_new(t->rate, t);
    int16_t buf[4096 * 2];
    int64_t f = 0;
    int at_end = 0;
    while (!atomic_load(&t->cancel)) {
        int n = decoder_read(dec, buf, 4096);
        if (n <= 0) { at_end = 1; break; }
        int64_t done = 0;
        while (done < n) {
            int64_t fr = f + done;
            int ci = (int)(fr >> CHUNK_SHIFT);
            if (ci >= MAX_CHUNKS) break;
            long avm = !t->chunk[ci] && (ci & 15) == 0 ? mem_available_mb() : -1;   /* every 16 chunks (24 s) */
            if (avm >= 0 && avm < ACACHE_RESERVE_MB) {            /* full decode: never into the last free memory */
                od2_log("load: %s cut at %.1f s: not enough memory", t->title, (double)fr / t->rate);
                ui_toast_for(5000, "%s: cut at %d:%02d (not enough memory)", t->title, (int)(fr / t->rate) / 60, (int)(fr / t->rate) % 60);
                break;
            }
            if (!t->chunk[ci]) t->chunk[ci] = pcm_alloc();
            if (!t->chunk[ci]) break;
            int off = (int)(fr & CHUNK_MASK);
            int take = CHUNK_FRAMES - off; if (take > n - done) take = (int)(n - done);
            memcpy(t->chunk[ci] + off * 2, buf + done * 2, (size_t)take * 2 * sizeof(int16_t));
            track_publish(t, ci, 0, off + take);
            done += take;
        }
        if (an) analyzer_feed(an, buf, (int)done);
        f += done;
        atomic_store_explicit(&t->frames_ready, f, memory_order_release);
        if (done < n) break;                                /* too long */
    }
    if (at_end) library_set_damaged(t->path, decoder_damaged(dec));
    decoder_close(dec);
    t->total_frames = f;
    int cancelled = atomic_load(&t->cancel);
    atomic_store_explicit(&t->decode_state, cancelled ? -1 : 1, memory_order_release);
    od2_log("load: %s decoded %.1f s of audio in %.2f s%s", t->title, (double)f / t->rate,
            now_seconds() - t0, cancelled ? " (cancelled)" : "");

    if (an) {
        if (!cancelled) {
            AnalysisResult r;
            if (analyzer_finish(an, &r) == 0) {
                cache_save(g_cache_dir, t->path, &r);
                grid_apply_override(g_cache_dir, t->path, &r);
                apply_result(t, &r);
                library_note(t->path, &r);
                od2_log("analysis: %s  %.2f BPM  first beat %.3f s  cue %.3f s  (conf %.2f)",
                        t->title, r.bpm, r.first_beat, r.default_cue, r.confidence);
            } else {
                t->audio_start = r.audio_start; t->default_cue = r.audio_start; t->wave_gain = r.wave_gain;
                apply_loudness(t, &r);
                atomic_store(&t->analysed, -1);
            }
            free(r.wave);
        }
        analyzer_free(an);
    }
    atomic_fetch_sub(&g_loaders, 1);
    track_release(t);
    return 0;
}

unsigned track_next_serial(void) {
    static atomic_uint n;
    return atomic_fetch_add(&n, 1) + 1;
}

Track *track_load(const char *path, int rate, const char *cache_dir, int want_stems) {
    snprintf(g_cache_dir, sizeof g_cache_dir, "%s", cache_dir);
    Track *t = calloc(1, sizeof *t);
    t->serial = track_next_serial();
    snprintf(t->path, sizeof t->path, "%s", path);
    t->want_stems = want_stems;
    char sp[NSTEMS][1024];                           /* shown as STEMS at once, before they load */
    if (want_stems && g_set.stems_on && stems_find(path, sp)) atomic_store(&t->stem_state, STEMS_LOADING);
    library_tags(path, t->title, sizeof t->title, t->artist, sizeof t->artist, t->key, sizeof t->key);
    t->rate = rate;
    t->wave_gain = 2.f;
    t->key_det = -1;
    t->wave = calloc((size_t)MAX_WAVE_COLS, NBANDS);
    atomic_store(&t->refs, 2);                       /* caller + loader */

    AnalysisResult r;
    if (cache_load(cache_dir, path, &r) == 0) {
        int n = r.wave_cols < MAX_WAVE_COLS ? r.wave_cols : MAX_WAVE_COLS;
        memcpy(t->wave, r.wave, (size_t)n * NBANDS);
        atomic_store(&t->wave_cols, n);
        apply_result(t, &r);
        t->cached_dur = r.duration;
        free(r.wave);
    }
    t->thread = SDL_CreateThread(loader_main, "od2-loader", t);
    if (t->thread) SDL_DetachThread(t->thread);
    else { atomic_store(&t->decode_state, -1); track_release(t); }
    return t;
}

/* Cue files keep seconds so changing the audio sample rate preserves positions.
 * Imported XML has its own layer. Local edits always take precedence. */
static void cue_file(char *file,const char *dir,const char *path,int imported) {
    cache_file(dir,path,file,1200);
    strcpy(file+strlen(file)-4,imported?".rbcue":".cue");
}
void cues_save(const char *dir,const char *path,const CueBank *bank,int imported) {
    char file[1200],tmp[1240];
    cue_file(file,dir,path,imported);
    snprintf(tmp,sizeof tmp,"%s.tmp",file);
    FILE *f=fopen(tmp,"w");
    if (!f) { od2_log("Unable to save cues for %s",path); return; }
    for (int i=0;i<8;i++) if (bank->mask&(1u<<i))
        fprintf(f,"%d %.8f %.8f\n",i,bank->hot[i],bank->end[i]);
    for (int i=0;i<bank->count;i++) fprintf(f,"-1 %.8f %.8f\n",bank->memory[i],bank->out[i]);
    int ok=!ferror(f);
    if (fclose(f)==0 && ok) plat_replace_file(tmp,file); else remove(tmp);
}
void cues_load(const char *dir,const char *path,CueBank *bank) {
    char file[1200];
    *bank=(CueBank){0};
    cue_file(file,dir,path,0);
    FILE *f=fopen(file,"r");
    if (!f) { cue_file(file,dir,path,1); f=fopen(file,"r"); }
    if (!f) return;
    double a,b; int k;
    while (fscanf(f,"%d%lf%lf",&k,&a,&b)==3) {
        if (!(a>=0 && a<3000 && b>=0 && b<=3000)) continue;
        if (k==-1 && bank->count<10) {
            bank->memory[bank->count]=a; bank->out[bank->count++]=b;
        } else if (k>=0 && k<8) {
            bank->mask|=1u<<k; bank->hot[k]=a; bank->end[k]=b;
        }
    }
    fclose(f);
}
