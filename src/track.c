/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Decoding, tags, the per-deck loader thread and the analysis cache. */
#define _GNU_SOURCE
#include "od2.h"
#include "../third_party/dr_mp3.h"
#include "../third_party/dr_flac.h"
#include "../third_party/dr_wav.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "plat.h"

/* ---- decoder: any supported file -> stereo int16 at out_rate ----------- */

enum { DEC_MP3 = 1, DEC_FLAC, DEC_WAV };

struct Decoder {
    int      type;
    drmp3    mp3;
    drflac  *flac;
    drwav    wav;
    int      ch, in_rate, out_rate;
    int16_t  raw[4096 * 8];        /* native channels */
    /* streaming cubic resampler (only when in_rate != out_rate) */
    float    ib[8192 * 2];         /* stereo input window */
    int64_t  ib_start;             /* absolute input frame of ib[0] */
    int      ib_n;
    double   pos;                  /* absolute input position */
    int      eof;
};

static const char *ext_of(const char *p) {
    const char *d = strrchr(p, '.');
    return d ? d + 1 : "";
}

int is_audio_file(const char *name) {
    if (name[0] == '.') return 0;                 /* hidden + macOS ._ sidecars */
    const char *e = ext_of(name);
    return !strcasecmp(e, "mp3") || !strcasecmp(e, "flac") || !strcasecmp(e, "wav") ||
           !strcasecmp(e, "aif") || !strcasecmp(e, "aiff");
}

Decoder *decoder_open(const char *path, int out_rate) {
    Decoder *d = calloc(1, sizeof *d);
    const char *e = ext_of(path);
    if (!strcasecmp(e, "mp3")) {
        if (!drmp3_init_file(&d->mp3, path, NULL)) goto fail;
        d->type = DEC_MP3; d->ch = d->mp3.channels; d->in_rate = d->mp3.sampleRate;
    } else if (!strcasecmp(e, "flac")) {
        d->flac = drflac_open_file(path, NULL);
        if (!d->flac) goto fail;
        d->type = DEC_FLAC; d->ch = d->flac->channels; d->in_rate = d->flac->sampleRate;
    } else {
        if (!drwav_init_file(&d->wav, path, NULL)) goto fail;
        d->type = DEC_WAV; d->ch = d->wav.channels; d->in_rate = d->wav.sampleRate;
    }
    if (d->ch < 1 || d->ch > 8 || d->in_rate < 8000) { decoder_close(d); return NULL; }
    d->out_rate = out_rate;
    return d;
fail:
    free(d);
    return NULL;
}

/* native read -> stereo int16; returns frames */
static int read_stereo(Decoder *d, int16_t *out, int max) {
    if (max > 4096) max = 4096;
    uint64_t n = 0;
    switch (d->type) {
    case DEC_MP3:  n = drmp3_read_pcm_frames_s16(&d->mp3, max, d->raw); break;
    case DEC_FLAC: n = drflac_read_pcm_frames_s16(d->flac, max, d->raw); break;
    case DEC_WAV:  n = drwav_read_pcm_frames_s16(&d->wav, max, d->raw); break;
    }
    for (uint64_t i = 0; i < n; i++) {
        if (d->ch == 1) { out[2 * i] = out[2 * i + 1] = d->raw[i]; }
        else { out[2 * i] = d->raw[i * d->ch]; out[2 * i + 1] = d->raw[i * d->ch + 1]; }
    }
    return (int)n;
}

static inline float cubic(float y0, float y1, float y2, float y3, float t) {
    float a = -0.5f * y0 + 1.5f * y1 - 1.5f * y2 + 0.5f * y3;
    float b = y0 - 2.5f * y1 + 2.f * y2 - 0.5f * y3;
    float c = -0.5f * y0 + 0.5f * y2;
    return ((a * t + b) * t + c) * t + y1;
}

int decoder_read(Decoder *d, int16_t *out, int max) {
    if (d->in_rate == d->out_rate) return read_stereo(d, out, max);

    double step = (double)d->in_rate / d->out_rate;
    int produced = 0;
    while (produced < max) {
        int64_t ip = (int64_t)floor(d->pos);
        /* need ip-1 .. ip+2 inside the window */
        if (ip + 2 >= d->ib_start + d->ib_n) {
            if (d->eof) {
                if (ip >= d->ib_start + d->ib_n) break;   /* drained */
            } else {
                /* slide: keep from ip-1 onwards */
                int64_t keep_from = ip - 1;
                if (keep_from < d->ib_start) keep_from = d->ib_start;
                int drop = (int)(keep_from - d->ib_start);
                if (drop > 0) {
                    memmove(d->ib, d->ib + drop * 2, (size_t)(d->ib_n - drop) * 2 * sizeof(float));
                    d->ib_n -= drop; d->ib_start += drop;
                }
                int16_t tmp[4096 * 2];
                int room = 8192 - d->ib_n; if (room > 4096) room = 4096;
                int n = read_stereo(d, tmp, room);
                if (n <= 0) { d->eof = 1; continue; }
                for (int i = 0; i < n * 2; i++) d->ib[d->ib_n * 2 + i] = tmp[i];
                d->ib_n += n;
                continue;
            }
        }
        float t = (float)(d->pos - ip);
        int b = (int)(ip - d->ib_start);
        for (int ch = 0; ch < 2; ch++) {
            float y0 = b - 1 >= 0 ? d->ib[(b - 1) * 2 + ch] : d->ib[b * 2 + ch];
            float y1 = d->ib[b * 2 + ch];
            float y2 = b + 1 < d->ib_n ? d->ib[(b + 1) * 2 + ch] : y1;
            float y3 = b + 2 < d->ib_n ? d->ib[(b + 2) * 2 + ch] : y2;
            float v = cubic(y0, y1, y2, y3, t);
            if (v > 32767.f) v = 32767.f; if (v < -32768.f) v = -32768.f;
            out[produced * 2 + ch] = (int16_t)lrintf(v);
        }
        produced++;
        d->pos += step;
    }
    return produced;
}

void decoder_close(Decoder *d) {
    if (!d) return;
    switch (d->type) {
    case DEC_MP3:  drmp3_uninit(&d->mp3); break;
    case DEC_FLAC: drflac_close(d->flac); break;
    case DEC_WAV:  drwav_uninit(&d->wav); break;
    }
    free(d);
}

/* ---- tags: ID3v2 TIT2 / TPE1 / TKEY, else "Artist - Title.ext" --------- */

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

void read_tags(const char *path, char *title, size_t tn, char *artist, size_t an, char *key, size_t kn) {
    title[0] = artist[0] = key[0] = 0;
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
#define CACHE_VER 6   /* 6: 1.1 -- key detection; 5: -- loudness for auto-gain, beat 1 fix, whole-number BPM, octave */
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
} CacheHdr;

static void grid_file(const char *dir, const char *path, char *out, size_t n) {
    cache_file(dir, path, out, n);
    size_t l = strlen(out);
    if (l > 4 && !strcmp(out + l - 4, ".od2")) snprintf(out + l - 4, n - (l - 4), ".grid");
}

int grid_override_load(const char *dir, const char *path, double *bpm, double *fb) {
    char fn[1200]; grid_file(dir, path, fn, sizeof fn);
    FILE *f = fopen(fn, "r");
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

void grid_override_clear(const char *dir, const char *path) {
    char fn[1200]; grid_file(dir, path, fn, sizeof fn);
    remove(fn);
}

int cache_load(const char *dir, const char *path, AnalysisResult *r) {
    if (cache_load_raw(dir, path, r) != 0) return -1;
    double b, o;
    if (grid_override_load(dir, path, &b, &o)) { r->bpm = b; r->first_beat = o; r->user_grid = 1; }
    return 0;
}

int cache_load_raw(const char *dir, const char *path, AnalysisResult *r) {
    char fn[1200]; cache_file(dir, path, fn, sizeof fn);
    FILE *f = fopen(fn, "rb");
    if (!f) return -1;
    CacheHdr h;
    int ok = fread(&h, sizeof h, 1, f) == 1 && !memcmp(h.magic, CACHE_MAGIC, 4) && h.ver == cache_ver() &&
             h.wave_cols <= (uint32_t)MAX_WAVE_COLS;
    if (ok) {
        memset(r, 0, sizeof *r);
        r->bpm = h.bpm; r->first_beat = h.first_beat; r->audio_start = h.audio_start;
        r->default_cue = h.default_cue; r->duration = h.duration; r->confidence = h.confidence;
        r->wave_gain = h.wave_gain; r->wave_cols = h.wave_cols;
        r->lufs = h.lufs; r->lufs_loud = h.lufs_loud; r->peak_db = h.peak_db;
        memcpy(r->lufs_top, h.lufs_top, sizeof r->lufs_top);
        r->key = h.key; r->key_conf = h.key_conf;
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
    snprintf(tmp, sizeof tmp, "%s.tmp", fn);
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    CacheHdr h; memset(&h, 0, sizeof h);
    memcpy(h.magic, CACHE_MAGIC, 4); h.ver = cache_ver();
    h.bpm = r->bpm; h.first_beat = r->first_beat; h.audio_start = r->audio_start;
    h.default_cue = r->default_cue; h.duration = r->duration; h.confidence = r->confidence;
    h.wave_gain = r->wave_gain; h.wave_cols = r->wave_cols;
    h.lufs = r->lufs; h.lufs_loud = r->lufs_loud; h.peak_db = r->peak_db;
    memcpy(h.lufs_top, r->lufs_top, sizeof h.lufs_top);
    h.key = r->key; h.key_conf = r->key_conf;
    int ok = fwrite(&h, sizeof h, 1, f) == 1 &&
             (r->wave_cols == 0 || fwrite(r->wave, NBANDS, r->wave_cols, f) == (size_t)r->wave_cols);
    ok &= fclose(f) == 0;
    if (ok) plat_replace_file(tmp, fn); else remove(tmp);
}

/* ---- tracks ------------------------------------------------------------ */

static char g_cache_dir[1024];
const char *track_cache_dir(void) { return g_cache_dir; }
extern _Atomic int g_loaders;          /* library.c pauses while > 0 */

void track_retain(Track *t) { if (t) atomic_fetch_add(&t->refs, 1); }

void track_release(Track *t) {
    if (!t) return;
    if (atomic_fetch_sub(&t->refs, 1) != 1) { atomic_store(&t->cancel, 1); return; }
    for (int i = 0; i < MAX_CHUNKS && t->chunk[i]; i++) free(t->chunk[i]);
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
    t->bpm = r->bpm; t->first_beat = r->first_beat; t->audio_start = r->audio_start;
    t->default_cue = r->default_cue; t->wave_gain = r->wave_gain;
    apply_loudness(t, r);
    atomic_store_explicit(&t->analysed, r->bpm > 0 ? 1 : -1, memory_order_release);
}

static int loader_main(void *p) {
    Track *t = p;
    lower_priority(8);
    atomic_fetch_add(&g_loaders, 1);
    double t0 = now_seconds();
    int cached = atomic_load(&t->analysed) != 0;

    Decoder *dec = decoder_open(t->path, t->rate);
    if (!dec) {
        od2_log("load: cannot open %s", t->path);
        atomic_store(&t->decode_state, -1);
        atomic_fetch_sub(&g_loaders, 1);
        track_release(t);
        return 0;
    }
    Analyzer *an = cached ? NULL : analyzer_new(t->rate, t);
    int16_t buf[4096 * 2];
    int64_t f = 0;
    while (!atomic_load(&t->cancel)) {
        int n = decoder_read(dec, buf, 4096);
        if (n <= 0) break;
        int64_t done = 0;
        while (done < n) {
            int64_t fr = f + done;
            int ci = (int)(fr >> CHUNK_SHIFT);
            if (ci >= MAX_CHUNKS) break;
            if (!t->chunk[ci]) t->chunk[ci] = malloc((size_t)CHUNK_FRAMES * 2 * sizeof(int16_t));
            int off = (int)(fr & CHUNK_MASK);
            int take = CHUNK_FRAMES - off; if (take > n - done) take = (int)(n - done);
            memcpy(t->chunk[ci] + off * 2, buf + done * 2, (size_t)take * 2 * sizeof(int16_t));
            done += take;
        }
        if (an) analyzer_feed(an, buf, (int)done);
        f += done;
        atomic_store_explicit(&t->frames_ready, f, memory_order_release);
        if (done < n) break;                                /* too long */
    }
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
                double gb, go;                      /* a hand-made grid wins */
                if (grid_override_load(g_cache_dir, t->path, &gb, &go)) { r.bpm = gb; r.first_beat = go; r.user_grid = 1; }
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

Track *track_load(const char *path, int rate, const char *cache_dir) {
    snprintf(g_cache_dir, sizeof g_cache_dir, "%s", cache_dir);
    Track *t = calloc(1, sizeof *t);
    snprintf(t->path, sizeof t->path, "%s", path);
    read_tags(path, t->title, sizeof t->title, t->artist, sizeof t->artist, t->key, sizeof t->key);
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
        free(r.wave);
    }
    t->thread = SDL_CreateThread(loader_main, "od2-loader", t);
    if (t->thread) SDL_DetachThread(t->thread);
    else { atomic_store(&t->decode_state, -1); track_release(t); }
    return t;
}
