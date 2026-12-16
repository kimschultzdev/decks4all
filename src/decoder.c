/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* The decoder: any supported file (MP3, FLAC, WAV/AIFF, M4A) -> stereo int16
 * at the engine's output rate, behind decoder_open() / decoder_read(). */
#define _GNU_SOURCE
#include "od2.h"
#include "../third_party/dr_mp3.h"
#include "../third_party/dr_flac.h"
#include "../third_party/dr_wav.h"
#include "m4a.h"
#include <math.h>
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
    double   pos;                  /* absolute input position */
    int      eof;
    uint64_t native;               /* frames read from the file */
};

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
    } else if (!strcasecmp(e, "m4a")) {
        d->m4a = m4a_open(path);
        if (!d->m4a) goto fail;
        d->type = DEC_M4A; d->ch = m4a_channels(d->m4a); d->in_rate = m4a_rate(d->m4a);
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
    case DEC_M4A:  m4a_close(d->m4a); break;
    }
    free(d);
}
