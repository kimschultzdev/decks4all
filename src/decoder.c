/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* The decoder: any supported file (MP3, FLAC, WAV/AIFF, M4A) -> stereo int16
 * at the engine's output rate, behind decoder_open() / decoder_read(). */
#define _GNU_SOURCE
#include "tmpname.h"
#include "cachesrc.h"
#include "od2.h"
#include "../third_party/dr_mp3.h"
#include "../third_party/dr_flac.h"
#include "../third_party/dr_wav.h"
#include "m4a.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* ---- decoder: any supported file -> stereo int16 at out_rate ----------- */

enum { DEC_MP3 = 1, DEC_FLAC, DEC_WAV, DEC_M4A };

struct Decoder {
    int      type;
    drmp3    mp3;
    drflac  *flac;
    drwav    wav;
    M4aDec  *m4a;
    int      ch, in_rate, out_rate;
    int16_t  raw[4096 * 8];        /* native channels */
    /* streaming cubic resampler (only when in_rate != out_rate) */
    float    ib[8192 * 2];         /* stereo input window */
    int64_t  ib_start;             /* absolute input frame of ib[0] */
    int      ib_n;
    int64_t  n_out;                /* next output frame; its input position is n_out * in_rate / out_rate,
                                      computed exactly, so a seek lands on the same samples as reading from 0 */
    int      eof;
    uint64_t native;               /* frames read from the file */
    drmp3_seek_point *seek;        /* MP3 seek table (built on the first seek or loaded) */
    drmp3_uint32 nseek;
    _Atomic int *cancel;           /* set: the MP3 reader reports the end at once (decoder_set_cancel) */
    drmp3_read_proc mp3_read;      /* dr_mp3's own reader and its data, wrapped while cancel is set */
    drmp3_seek_proc mp3_seekp;
    void   *mp3_user;
    const unsigned char *mem;      /* MP3 from memory: read through mem_read (so a stop flag can end a scan) */
    size_t   mem_size, mem_pos;
    int64_t  length;               /* output frames, 0 = not asked yet, -1 unknown */
    char     path[1024];           /* the file (named at the end of a saved seek table) */
};

/* MP3 seek points: one per 1/4 s, so a seek decodes at most ~10 frames */
#define MP3_SEEK_PER_SECOND 4

static const char *ext_of(const char *p) {
    const char *d = strrchr(p, '.');
    return d ? d + 1 : "";
}

int is_audio_file(const char *name) {
    if (name[0] == '.') return 0;                 /* hidden + macOS ._ sidecars */
    const char *e = ext_of(name);
    return !strcasecmp(e, "mp3") || !strcasecmp(e, "flac") || !strcasecmp(e, "wav") ||
           !strcasecmp(e, "aif") || !strcasecmp(e, "aiff") || !strcasecmp(e, "m4a");
}

/* MP3 from memory through callbacks: dr_mp3's own memory mode reads the
 * buffer directly, so a scan of the whole file could not be stopped */
static size_t mem_read(void *u, void *out, size_t n) {
    Decoder *d = u;
    size_t left = d->mem_size - d->mem_pos;
    if (n > left) n = left;
    memcpy(out, d->mem + d->mem_pos, n); d->mem_pos += n;
    return n;
}
static drmp3_bool32 mem_seek(void *u, int off, drmp3_seek_origin o) {
    Decoder *d = u;
    long long p = o == DRMP3_SEEK_SET ? off : o == DRMP3_SEEK_CUR ? (long long)d->mem_pos + off : (long long)d->mem_size + off;
    if (p < 0 || p > (long long)d->mem_size) return DRMP3_FALSE;
    d->mem_pos = (size_t)p;
    return DRMP3_TRUE;
}
static drmp3_bool32 mem_tell(void *u, drmp3_int64 *pos) { *pos = (drmp3_int64)((Decoder *)u)->mem_pos; return DRMP3_TRUE; }

/* data != NULL: open from memory, else from the file at path */
static Decoder *open_any(const char *path, const void *data, size_t size, int out_rate) {
    Decoder *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    snprintf(d->path, sizeof d->path, "%s", path);
    const char *e = ext_of(path);
    if (!strcasecmp(e, "mp3")) {
        if (data) { d->mem = data; d->mem_size = size; d->mem_pos = 0; }
        if (!(data ? drmp3_init(&d->mp3, mem_read, mem_seek, mem_tell, NULL, d, NULL) : drmp3_init_file(&d->mp3, path, NULL))) goto fail;
        d->type = DEC_MP3; d->ch = d->mp3.channels; d->in_rate = d->mp3.sampleRate;
    } else if (!strcasecmp(e, "flac")) {
        d->flac = data ? drflac_open_memory(data, size, NULL) : drflac_open_file(path, NULL);
        if (!d->flac) goto fail;
        d->type = DEC_FLAC; d->ch = d->flac->channels; d->in_rate = d->flac->sampleRate;
    } else if (!strcasecmp(e, "m4a")) {
        d->m4a = data ? m4a_open_mem(data, size) : NULL;
        if (!d->m4a) d->m4a = m4a_open(path);       /* no fmemopen on this platform */
        if (!d->m4a) goto fail;
        d->type = DEC_M4A; d->ch = m4a_channels(d->m4a); d->in_rate = m4a_rate(d->m4a);
    } else {
        if (!(data ? drwav_init_memory(&d->wav, data, size, NULL) : drwav_init_file(&d->wav, path, NULL))) goto fail;
        d->type = DEC_WAV; d->ch = d->wav.channels; d->in_rate = d->wav.sampleRate;
    }
    if (d->ch < 1 || d->ch > 8 || d->in_rate < 8000) { decoder_close(d); return NULL; }
    d->out_rate = out_rate;
    return d;
fail:
    free(d);
    return NULL;
}

Decoder *decoder_open(const char *path, int out_rate) { return open_any(path, NULL, 0, out_rate); }
Decoder *decoder_open_mem(const void *data, size_t size, const char *name, int out_rate) {
    return data ? open_any(name, data, size, out_rate) : NULL;
}

/* native read -> stereo int16; returns frames */
static int read_stereo(Decoder *d, int16_t *out, int max) {
    if (max > 4096) max = 4096;
    uint64_t n = 0;
    switch (d->type) {
    case DEC_MP3:  n = drmp3_read_pcm_frames_s16(&d->mp3, max, d->raw); break;
    case DEC_FLAC: n = drflac_read_pcm_frames_s16(d->flac, max, d->raw); break;
    case DEC_WAV:  n = drwav_read_pcm_frames_s16(&d->wav, max, d->raw); break;
    case DEC_M4A:  n = (uint64_t)m4a_read(d->m4a, d->raw, max); break;
    }
    d->native += n;
    for (uint64_t i = 0; i < n; i++) {
        if (d->ch == 1) { out[2 * i] = out[2 * i + 1] = d->raw[i]; }
        else { out[2 * i] = d->raw[i * d->ch]; out[2 * i + 1] = d->raw[i * d->ch + 1]; }
    }
    return (int)n;
}

int decoder_damaged(const Decoder *d) {
    if (!d->native) return 1;                                   /* no audio at all */
    uint64_t total = 0;
    switch (d->type) {
    case DEC_M4A:  return m4a_bad_frames(d->m4a) > 0;
    case DEC_FLAC: total = d->flac->totalPCMFrameCount; break;
    case DEC_WAV:  total = d->wav.totalPCMFrameCount; break;
    default:       return 0;                                    /* MP3: no length to check against */
    }
    return total && d->native < total - total / 1000;          /* cut short */
}

static inline float cubic(float y0, float y1, float y2, float y3, float t) {
    float a = -0.5f * y0 + 1.5f * y1 - 1.5f * y2 + 0.5f * y3;
    float b = y0 - 2.5f * y1 + 2.f * y2 - 0.5f * y3;
    float c = -0.5f * y0 + 0.5f * y2;
    return ((a * t + b) * t + c) * t + y1;
}

int decoder_read(Decoder *d, int16_t *out, int max) {
    if (d->in_rate == d->out_rate) return read_stereo(d, out, max);

    int produced = 0;
    while (produced < max) {
        int64_t num = d->n_out * d->in_rate;           /* exact: input position = num / out_rate */
        int64_t ip = num / d->out_rate;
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
        float t = (float)(num - ip * d->out_rate) / (float)d->out_rate;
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
        d->n_out++;
    }
    return produced;
}

/* native frame count, -1 unknown */
static int cancelled(const Decoder *d) { return d->cancel && atomic_load(d->cancel); }

/* MP3: dr_mp3 reads through these while a stop flag is attached, so a scan
 * of the whole file (frame count, seek table) ends at the next read */
static size_t mp3_read_cb(void *u, void *out, size_t n) {
    Decoder *d = u;
    return cancelled(d) ? 0 : d->mp3_read(d->mp3_user, out, n);
}
static drmp3_bool32 mp3_seek_cb(void *u, int off, drmp3_seek_origin o) {
    Decoder *d = u;
    return d->mp3_seekp(d->mp3_user, off, o);
}

void decoder_set_cancel(Decoder *d, _Atomic int *flag) {
    if (!d) return;
    d->cancel = flag;
    if (d->type != DEC_MP3 || d->mp3_read) return;
    d->mp3_read = d->mp3.onRead; d->mp3_seekp = d->mp3.onSeek; d->mp3_user = d->mp3.pUserData;
    d->mp3.onRead = mp3_read_cb; d->mp3.onSeek = mp3_seek_cb; d->mp3.pUserData = d;
}

static int64_t native_length(Decoder *d) {
    switch (d->type) {
    case DEC_MP3:  return (int64_t)drmp3_get_pcm_frame_count(&d->mp3);
    case DEC_FLAC: return d->flac->totalPCMFrameCount ? (int64_t)d->flac->totalPCMFrameCount : -1;
    case DEC_WAV:  return (int64_t)d->wav.totalPCMFrameCount;
    case DEC_M4A:  return m4a_length(d->m4a);
    }
    return -1;
}

int64_t decoder_length(Decoder *d) {
    if (d->length) return d->length;
    int64_t n = native_length(d);
    if (cancelled(d)) return -1;                   /* stopped half way: not known (and not kept) */
    if (n < 0) return d->length = -1;
    if (d->in_rate == d->out_rate) return d->length = n;
    /* the resampler makes output frames while floor(k * in / out) < n */
    return d->length = (n * d->out_rate + d->in_rate - 1) / d->in_rate;
}

static int mp3_seek_table(Decoder *d) {
    if (d->seek) return 0;
    int64_t n = (int64_t)drmp3_get_pcm_frame_count(&d->mp3);
    if (cancelled(d)) return -1;
    drmp3_uint32 want = (drmp3_uint32)(n / (d->in_rate / MP3_SEEK_PER_SECOND) + 2);
    drmp3_seek_point *p = malloc(sizeof *p * want);
    if (!p) return -1;
    if (!drmp3_calculate_seek_points(&d->mp3, &want, p) || cancelled(d) ||   /* a stopped scan leaves half a table */
        !drmp3_bind_seek_table(&d->mp3, want, p)) { free(p); return -1; }
    d->seek = p; d->nseek = want;
    return 0;
}

static int native_seek(Decoder *d, int64_t f) {
    switch (d->type) {
    case DEC_MP3:
        if (f > 0 && mp3_seek_table(d)) return -1;
        return drmp3_seek_to_pcm_frame(&d->mp3, (drmp3_uint64)f) ? 0 : -1;
    case DEC_FLAC: return drflac_seek_to_pcm_frame(d->flac, (drflac_uint64)f) ? 0 : -1;
    case DEC_WAV:  return drwav_seek_to_pcm_frame(&d->wav, (drwav_uint64)f) ? 0 : -1;
    case DEC_M4A:  return m4a_seek_frame(d->m4a, f);
    }
    return -1;
}

int decoder_seek(Decoder *d, int64_t out_frame) {
    if (out_frame < 0) out_frame = 0;
    d->eof = 0;
    if (d->in_rate == d->out_rate) return native_seek(d, out_frame);
    /* resampled: refill the input window from one frame before the position
     * (the cubic needs ip-1 .. ip+2) */
    int64_t ip = out_frame * d->in_rate / d->out_rate, from = ip > 0 ? ip - 1 : 0;
    if (native_seek(d, from)) return -1;
    d->ib_start = from; d->ib_n = 0; d->n_out = out_frame;
    return 0;
}

DecoderCaps decoder_caps(const Decoder *d) {
    DecoderCaps c = { 1, 0, 0 };
    if (d->type == DEC_M4A) c.preroll_frames = m4a_preroll_frames(d->m4a);
    if (d->type == DEC_MP3) c.preroll_frames = d->in_rate / MP3_SEEK_PER_SECOND;   /* worst case between seek points */
    if (d->in_rate != d->out_rate) c.preroll_frames = (int)((int64_t)c.preroll_frames * d->out_rate / d->in_rate) + 2;
    c.needs_lowres = c.preroll_frames > d->out_rate / 20 && d->type == DEC_M4A;      /* > 50 ms: HE-AAC */
    return c;
}

#define SEEK_MAGIC "OD2S"
int decoder_seek_table_save(Decoder *d, const char *file) {
    if (d->type != DEC_MP3) return 0;
    if (mp3_seek_table(d)) return -1;
    char tmp[1200]; tmp_name(file, tmp, sizeof tmp);
    FILE *f = fopen(tmp, "wb");
    if (!f) return -1;
    uint32_t n = d->nseek;
    int ok = fwrite(SEEK_MAGIC, 4, 1, f) == 1 && fwrite(&n, sizeof n, 1, f) == 1 &&
             fwrite(d->seek, sizeof *d->seek, n, f) == n && cache_src_write(f, d->path);
    ok &= fclose(f) == 0;
    if (!ok || rename(tmp, file)) { remove(tmp); return -1; }
    return 0;
}

int decoder_seek_table_load(Decoder *d, const char *file) {
    if (d->type != DEC_MP3) return 0;
    FILE *f = fopen(file, "rb");
    if (!f) return -1;
    char m[4]; uint32_t n = 0; drmp3_seek_point *p = NULL;
    int ok = fread(m, 4, 1, f) == 1 && !memcmp(m, SEEK_MAGIC, 4) && fread(&n, sizeof n, 1, f) == 1 &&
             n > 0 && n < (1u << 24) && (p = malloc(sizeof *p * n)) && fread(p, sizeof *p, n, f) == n;
    fclose(f);
    if (!ok || !drmp3_bind_seek_table(&d->mp3, n, p)) { free(p); return -1; }
    free(d->seek); d->seek = p; d->nseek = n;
    return 0;
}

/* ---- length estimate (no decoding) ------------------------------------------ */

static uint32_t be32(const unsigned char *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

static double mp3_estimate(FILE *f, long long fsize) {
    unsigned char b[4096];
    long off = 0;
    if (fread(b, 1, 10, f) == 10 && !memcmp(b, "ID3", 3))           /* ID3v2 tag: skip it */
        off = 10 + ((b[6] & 0x7f) << 21 | (b[7] & 0x7f) << 14 | (b[8] & 0x7f) << 7 | (b[9] & 0x7f)) + (b[5] & 0x10 ? 10 : 0);
    static const int BR1[16] = { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0 };   /* MPEG-1 layer III */
    static const int BR2[16] = { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0 };      /* MPEG-2/2.5 layer III */
    static const int SR[4] = { 44100, 48000, 32000, 0 };
    for (long scan = 0; scan < 65536; scan += 4096 - 4) {             /* the first frame header */
        if (fseek(f, off + scan, SEEK_SET) || fread(b, 1, sizeof b, f) < 64) return -1;
        for (int i = 0; i + 4 <= (int)sizeof b - 64; i++) {
            if (b[i] != 0xff || (b[i + 1] & 0xe0) != 0xe0) continue;
            int ver = b[i + 1] >> 3 & 3, layer = b[i + 1] >> 1 & 3, bri = b[i + 2] >> 4, sri = b[i + 2] >> 2 & 3, mono = (b[i + 3] >> 6) == 3;
            if (ver == 1 || layer != 1 || bri == 0 || bri == 15 || sri == 3) continue;   /* layer III only */
            int mpeg1 = ver == 3, rate = SR[sri] >> (ver == 3 ? 0 : ver == 2 ? 1 : 2);
            int kbps = mpeg1 ? BR1[bri] : BR2[bri], spf = mpeg1 ? 1152 : 576;
            const unsigned char *x = b + i + 4 + (mpeg1 ? (mono ? 17 : 32) : (mono ? 9 : 17));
            if ((!memcmp(x, "Xing", 4) || !memcmp(x, "Info", 4)) && (x[7] & 1)) return (double)be32(x + 8) * spf / rate;
            const unsigned char *v = b + i + 4 + 32;
            if (!memcmp(v, "VBRI", 4)) return (double)be32(v + 14) * spf / rate;
            return (double)(fsize - off - scan - i) * 8 / (kbps * 1000.0);   /* constant bitrate */
        }
    }
    return -1;
}

static double flac_estimate(FILE *f) {
    unsigned char b[42];
    if (fread(b, 1, sizeof b, f) != sizeof b || memcmp(b, "fLaC", 4) || (b[4] & 0x7f) != 0) return -1;   /* STREAMINFO first */
    const unsigned char *s = b + 8;
    uint32_t rate = (uint32_t)s[10] << 12 | (uint32_t)s[11] << 4 | s[12] >> 4;
    uint64_t n = (uint64_t)(s[13] & 0x0f) << 32 | be32(s + 14);
    return rate && n ? (double)n / rate : -1;
}

double decoder_estimate_seconds(const char *path, long long fsize) {
    const char *e = ext_of(path);
    if (!strcasecmp(e, "wav") || !strcasecmp(e, "aif") || !strcasecmp(e, "aiff")) return fsize / 176400.0;   /* by size only */
    if (!strcasecmp(e, "m4a")) {
        M4aDec *m = m4a_open(path);
        if (!m) return -1;
        int64_t n = m4a_length(m); int r = m4a_rate(m);
        m4a_close(m);
        return n > 0 && r > 0 ? (double)n / r : -1;
    }
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    double s = !strcasecmp(e, "mp3") ? mp3_estimate(f, fsize) : !strcasecmp(e, "flac") ? flac_estimate(f) : -1;
    fclose(f);
    return s;
}

void decoder_close(Decoder *d) {
    if (!d) return;
    switch (d->type) {
    case DEC_MP3:
        if (d->mp3_read) { d->mp3.onRead = d->mp3_read; d->mp3.onSeek = d->mp3_seekp; d->mp3.pUserData = d->mp3_user; }   /* uninit closes its own file */
        drmp3_uninit(&d->mp3); break;
    case DEC_FLAC: drflac_close(d->flac); break;
    case DEC_WAV:  drwav_uninit(&d->wav); break;
    case DEC_M4A:  m4a_close(d->m4a); break;
    }
    free(d->seek);
    free(d);
}
