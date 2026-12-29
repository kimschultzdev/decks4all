/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* A recording's file: see recfile.h. */
#define _GNU_SOURCE
#include "recfile.h"
#include "../third_party/flac/include/FLAC/stream_encoder.h"
#include "../third_party/lame/lame.h"
#include <ctype.h>
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#if defined(_WIN32)
#  include <io.h>
#  define fseeko _fseeki64
#  define ftello _ftelli64
#else
#  include <unistd.h>
#endif

/* ---- names ----------------------------------------------------------------- */
const char *rec_suffix(int fmt) { return fmt == REC_WAV ? "wav" : fmt == REC_FLAC ? "flac" : "mp3"; }

double rec_bytes_per_s(int fmt, int rate) {
    return fmt == REC_MP3_160 ? 20000 : fmt == REC_MP3_320 ? 40000 : fmt == REC_FLAC ? rate * 4 * 0.65 : rate * 4.0;
}

void rec_clean_name(const char *in, char *out, size_t n, const char *fallback) {
    size_t k = 0;
    while (*in == ' ' || *in == '.') in++;
    for (; *in && k + 1 < n; in++)
        if ((unsigned char)*in >= 32 && *in != 127 && !strchr("/\\:*?\"<>|", *in)) out[k++] = *in;
    if (*in) while (k && ((unsigned char)*in & 0xC0) == 0x80) {  /* cut inside a UTF-8 character: drop it whole */
        in--; k--;
    }
    out[k] = 0;
    while (k && (out[k - 1] == ' ' || out[k - 1] == '.')) out[--k] = 0;
    size_t lead = strspn(out, " .");                             /* dots uncovered by what was dropped */
    if (lead) memmove(out, out + lead, strlen(out + lead) + 1);
    if (!out[0]) snprintf(out, n, "%s", fallback);
}

static int exists(const char *p) { struct stat st; return stat(p, &st) == 0; }

/* between the base name and the number or date: "SET" -> SET_001, "REC-" -> REC-001 */
const char *rec_joint(const char *base) { size_t l = strlen(base); return l && (base[l - 1] == '-' || base[l - 1] == '_') ? "" : "_"; }

/* <base>_<digits>[_...].wav|flac|mp3 -> the number, else 0 */
static long name_number(const char *name, const char *base) {
    size_t bl = strlen(base), jl = strlen(rec_joint(base));
    if (strncasecmp(name, base, bl) || (jl && name[bl] != '_')) return 0;
    const char *d = name + bl + jl; char *e;
    if (!isdigit((unsigned char)*d) || strspn(d, "0123456789") < 3 || strspn(d, "0123456789") > 8) return 0;
    long v = strtol(d, &e, 10);
    if (*e == '_') {                       /* _part2, or _2 .. _999; "SET_2025_001" is another base name's file */
        const char *k = e + 1; int part = !strncmp(k, "part", 4); if (part) k += 4;
        size_t nd = strspn(k, "0123456789");
        if (!nd || *k == '0' || (!part && nd > 3) || k[nd] != '.') return 0;
    } else if (*e != '.') return 0;
    const char *x = strrchr(e, '.');
    return x && (!strcasecmp(x, ".wav") || !strcasecmp(x, ".flac") || !strcasecmp(x, ".mp3")) ? v : 0;
}

void rec_next_path(const char *dir, const char *base, int by_date, int fmt, time_t now, char *out, size_t n) {
    char tag[48];
    if (by_date) {
        struct tm *tm = localtime(&now);
        if (!tm || !strftime(tag, sizeof tag, "%Y-%m-%d_%H-%M-%S", tm)) snprintf(tag, sizeof tag, "0000-00-00");
    } else {
        long top = 0;
        DIR *d = opendir(dir);
        if (d) {
            struct dirent *e;
            while ((e = readdir(d))) { long v = name_number(e->d_name, base); if (v > top) top = v; }
            closedir(d);
        }
        snprintf(tag, sizeof tag, "%03ld", top + 1);
    }
    size_t l = strlen(dir); const char *sl = l && (dir[l - 1] == '/' || dir[l - 1] == '\\') ? "" : "/";
    snprintf(out, n, "%s%s%s%s%s.%s", dir, sl, base, rec_joint(base), tag, rec_suffix(fmt));
    for (int k = 2; exists(out) && k < 1000; k++) snprintf(out, n, "%s%s%s%s%s_%d.%s", dir, sl, base, rec_joint(base), tag, k, rec_suffix(fmt));
}

void rec_part_path(const char *first, int part, char *out, size_t n) {
    const char *dot = strrchr(first, '.'), *sl = strrchr(first, '/');
    if (!dot || (sl && dot < sl)) dot = first + strlen(first);
    snprintf(out, n, "%.*s_part%d%s", (int)(dot - first), first, part, dot);
    for (int k = 2; exists(out) && k < 1000; k++) snprintf(out, n, "%.*s_part%d_%d%s", (int)(dot - first), first, part, k, dot);
}

/* ---- sampling rate: a polyphase windowed-sinc filter, L / M ------------------ */
typedef struct {
    int L, M, T;                /* out = in * L / M; T taps per phase */
    float *c;                   /* L * T */
    float *x; int have, cap;    /* stereo input not used up yet */
    int pos, ph;                /* the next output: first input frame of its window, phase */
    int64_t in, out;
} Resampler;

static double bessel_i0(double x) { double s = 1, t = 1; for (int k = 1; k < 40; k++) { t *= x / (2 * k) * (x / (2 * k)); s += t; } return s; }

static int rs_open(Resampler *r, int from, int to) {
    int a = from, b = to; while (b) { int t = a % b; a = b; b = t; }
    r->L = to / a; r->M = from / a;
    double down = to < from ? (double)to / from : 1, fc = 0.955 * down;      /* cut-off, of the input's Nyquist */
    r->T = 2 * (int)ceil(32 / down);
    r->c = malloc(sizeof(float) * (size_t)r->L * (size_t)r->T);
    if (!r->c) return -1;
    double half = r->T / 2.0, i0 = bessel_i0(9);
    for (int p = 0; p < r->L; p++) {
        double sum = 0; float *c = r->c + (size_t)p * r->T;
        for (int k = 0; k < r->T; k++) {
            double t = k - (r->T / 2 - 1) - (double)p / r->L, w = t / half;
            double s = t == 0 ? fc : sin(M_PI * fc * t) / (M_PI * t);
            s *= fabs(w) < 1 ? bessel_i0(9 * sqrt(1 - w * w)) / i0 : 0;
            c[k] = (float)s; sum += s;
        }
        for (int k = 0; k < r->T; k++) c[k] = (float)(c[k] / sum);
    }
    r->cap = r->T + 8192;
    r->x = calloc((size_t)r->cap * 2, sizeof(float));
    if (!r->x) return -1;
    r->have = r->T / 2 - 1;                    /* silence before the start: the filter's delay is taken out */
    return 0;
}

/* at most 4096 frames in; returns the frames out (out holds rs_max()) */
static int rs_run(Resampler *r, const int16_t *in, int n, int16_t *out) {
    float *x = r->x + 2 * r->have;
    for (int i = 0; i < 2 * n; i++) x[i] = in ? in[i] : 0;
    r->have += n;
    int m = 0;
    while (r->pos + r->T <= r->have) {
        const float *c = r->c + (size_t)r->ph * r->T, *s = r->x + 2 * r->pos;
        float a = 0, b = 0;
        for (int k = 0; k < r->T; k++) { a += c[k] * s[2 * k]; b += c[k] * s[2 * k + 1]; }
        a = a > 32767 ? 32767 : a < -32768 ? -32768 : a; b = b > 32767 ? 32767 : b < -32768 ? -32768 : b;
        out[2 * m] = (int16_t)lrintf(a); out[2 * m + 1] = (int16_t)lrintf(b); m++;
        r->ph += r->M; r->pos += r->ph / r->L; r->ph %= r->L;
    }
    int used = r->pos < r->have ? r->pos : r->have;
    memmove(r->x, r->x + 2 * used, sizeof(float) * 2 * (size_t)(r->have - used));
    r->have -= used; r->pos -= used;
    return m;
}
static int rs_max(const Resampler *r) { return (int)((int64_t)4096 * r->L / r->M) + 8; }

/* ---- files ------------------------------------------------------------------- */
struct RecFile {
    FILE *f; int fmt, rate, err;
    int64_t frames;             /* handed to the format's encoder */
    int resample; Resampler rs; int16_t *rsbuf;
    FLAC__StreamEncoder *flac; int32_t *fbuf;
    lame_t lame; unsigned char *mbuf; int mcap;
};

static void le32(unsigned char *p, uint32_t v) { p[0] = v & 255; p[1] = v >> 8 & 255; p[2] = v >> 16 & 255; p[3] = v >> 24; }

static int wav_header(RecFile *r) {
    unsigned char h[44];
    uint64_t data = (uint64_t)r->frames * 4; if (data > 0xFFFFFFFFu - 36) data = 0xFFFFFFFFu - 36;
    memcpy(h, "RIFF", 4); le32(h + 4, (uint32_t)data + 36); memcpy(h + 8, "WAVEfmt ", 8);
    le32(h + 16, 16); h[20] = 1; h[21] = 0; h[22] = 2; h[23] = 0;
    le32(h + 24, (uint32_t)r->rate); le32(h + 28, (uint32_t)r->rate * 4); h[32] = 4; h[33] = 0; h[34] = 16; h[35] = 0;
    memcpy(h + 36, "data", 4); le32(h + 40, (uint32_t)data);
    return fseeko(r->f, 0, SEEK_SET) == 0 && fwrite(h, 1, 44, r->f) == 44 && fseeko(r->f, 0, SEEK_END) == 0 ? 0 : -1;
}

static FLAC__StreamEncoderWriteStatus fl_write(const FLAC__StreamEncoder *e, const FLAC__byte b[], size_t n, uint32_t samples, uint32_t frame, void *u) {
    (void)e; (void)samples; (void)frame;
    return fwrite(b, 1, n, ((RecFile *)u)->f) == n ? FLAC__STREAM_ENCODER_WRITE_STATUS_OK : FLAC__STREAM_ENCODER_WRITE_STATUS_FATAL_ERROR;
}
static FLAC__StreamEncoderSeekStatus fl_seek(const FLAC__StreamEncoder *e, FLAC__uint64 at, void *u) {
    (void)e; return fseeko(((RecFile *)u)->f, (int64_t)at, SEEK_SET) == 0 ? FLAC__STREAM_ENCODER_SEEK_STATUS_OK : FLAC__STREAM_ENCODER_SEEK_STATUS_ERROR;
}
static FLAC__StreamEncoderTellStatus fl_tell(const FLAC__StreamEncoder *e, FLAC__uint64 *at, void *u) {
    (void)e; int64_t p = ftello(((RecFile *)u)->f);
    if (p < 0) return FLAC__STREAM_ENCODER_TELL_STATUS_ERROR;
    *at = (FLAC__uint64)p; return FLAC__STREAM_ENCODER_TELL_STATUS_OK;
}

static void rf_free(RecFile *r) {
    if (r->flac) FLAC__stream_encoder_delete(r->flac);
    if (r->lame) lame_close(r->lame);
    free(r->fbuf); free(r->mbuf); free(r->rsbuf); free(r->rs.c); free(r->rs.x); free(r);
}

RecFile *recfile_open(const char *path, int fmt, int in_rate, int out_rate) {
    if (exists(path) || in_rate <= 0 || out_rate <= 0) return NULL;       /* never over an existing file */
    RecFile *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->fmt = fmt; r->rate = out_rate;
    int bad = 0, most = 4096;
    if (in_rate != out_rate) {
        r->resample = 1; bad = rs_open(&r->rs, in_rate, out_rate) != 0;
        if (!bad) { most = rs_max(&r->rs); bad = !(r->rsbuf = malloc(sizeof(int16_t) * 2 * (size_t)most)); }
    }
    if (bad || !(r->f = fopen(path, "wb+"))) { rf_free(r); return NULL; }
    if (fmt == REC_WAV) bad = wav_header(r) != 0;
    else if (fmt == REC_FLAC) {
        r->fbuf = malloc(sizeof(int32_t) * 2 * (size_t)most); r->flac = FLAC__stream_encoder_new();
        bad = !r->fbuf || !r->flac || !FLAC__stream_encoder_set_compression_level(r->flac, 5) ||
              !FLAC__stream_encoder_set_channels(r->flac, 2) || !FLAC__stream_encoder_set_bits_per_sample(r->flac, 16) ||
              !FLAC__stream_encoder_set_sample_rate(r->flac, (uint32_t)out_rate) ||
              FLAC__stream_encoder_init_stream(r->flac, fl_write, fl_seek, fl_tell, NULL, r) != FLAC__STREAM_ENCODER_INIT_STATUS_OK;
    } else {
        r->mcap = most * 5 / 4 + 7200; r->mbuf = malloc((size_t)r->mcap); r->lame = lame_init();
        bad = !r->mbuf || !r->lame;
        if (!bad) {
            lame_set_num_channels(r->lame, 2); lame_set_in_samplerate(r->lame, out_rate); lame_set_out_samplerate(r->lame, out_rate);
            lame_set_mode(r->lame, JOINT_STEREO); lame_set_brate(r->lame, fmt == REC_MP3_160 ? 160 : 320);
            lame_set_bWriteVbrTag(r->lame, 1);             /* the exact length, written at the end */
            bad = lame_init_params(r->lame) < 0;
        }
    }
    if (bad) { fclose(r->f); remove(path); rf_free(r); return NULL; }
    return r;
}

static int encode(RecFile *r, const int16_t *st, int n) {
    if (n <= 0) return 0;
    r->frames += n;
    if (r->fmt == REC_WAV) {
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#error "recfile.c writes samples as they are in memory: little endian only"
#endif
        return fwrite(st, 4, (size_t)n, r->f) == (size_t)n ? 0 : -1;
    }
    if (r->fmt == REC_FLAC) {
        for (int i = 0; i < 2 * n; i++) r->fbuf[i] = st[i];
        return FLAC__stream_encoder_process_interleaved(r->flac, r->fbuf, (uint32_t)n) ? 0 : -1;
    }
    int b = lame_encode_buffer_interleaved(r->lame, (short *)(uintptr_t)st, n, r->mbuf, r->mcap);
    return b >= 0 && fwrite(r->mbuf, 1, (size_t)b, r->f) == (size_t)b ? 0 : -1;
}

int recfile_write(RecFile *r, const int16_t *st, int frames) {
    while (frames > 0 && !r->err) {
        int n = frames > 4096 ? 4096 : frames;
        if (r->resample) { r->rs.in += n; int m = rs_run(&r->rs, st, n, r->rsbuf); r->rs.out += m; r->err = encode(r, r->rsbuf, m); }
        else r->err = encode(r, st, n);
        st += 2 * n; frames -= n;
    }
    return r->err ? -1 : 0;
}

/* the STREAMINFO of an unfinished FLAC file says 0 samples: put in what the
 * complete frames in the file hold (the encoder keeps up to a block back) */
static int flac_length(RecFile *r) {
    uint32_t bs = FLAC__stream_encoder_get_blocksize(r->flac);
    uint64_t n = r->frames > 0 ? (uint64_t)(r->frames - 1) / bs * bs : 0;
    unsigned char b[5];
    if (fseeko(r->f, 8 + 13, SEEK_SET) || fread(b, 1, 5, r->f) != 5) return -1;
    b[0] = (unsigned char)((b[0] & 0xF0) | (n >> 32 & 15)); b[1] = n >> 24 & 255; b[2] = n >> 16 & 255; b[3] = n >> 8 & 255; b[4] = n & 255;
    return fseeko(r->f, 8 + 13, SEEK_SET) == 0 && fwrite(b, 1, 5, r->f) == 5 && fseeko(r->f, 0, SEEK_END) == 0 ? 0 : -1;
}

static int to_disk(FILE *f) {
    if (fflush(f)) return -1;
#if defined(_WIN32)
    return _commit(_fileno(f));
#else
    return fsync(fileno(f));
#endif
}

int recfile_sync(RecFile *r) {
    if (!r->err && r->fmt == REC_WAV) r->err = wav_header(r);
    if (!r->err && r->fmt == REC_FLAC) r->err = flac_length(r);
    if (!r->err) r->err = to_disk(r->f);
    return r->err ? -1 : 0;
}

int recfile_close(RecFile *r) {
    if (r->resample && !r->err) {                          /* the filter's tail, cut to the exact length */
        int64_t want = (r->rs.in * r->rs.L + r->rs.M / 2) / r->rs.M;
        for (int k = 0; k < 64 && r->rs.out < want && !r->err; k++) {
            int m = rs_run(&r->rs, NULL, 256, r->rsbuf);
            if (r->rs.out + m > want) m = (int)(want - r->rs.out);
            r->rs.out += m; r->err = encode(r, r->rsbuf, m);
        }
    }
    if (r->fmt == REC_WAV && !r->err) r->err = wav_header(r);
    if (r->fmt == REC_FLAC && !FLAC__stream_encoder_finish(r->flac)) r->err = -1;
    if (r->lame && !r->err) {
        int b = lame_encode_flush(r->lame, r->mbuf, r->mcap);
        if (b < 0 || fwrite(r->mbuf, 1, (size_t)b, r->f) != (size_t)b) r->err = -1;
        size_t t = r->err ? 0 : lame_get_lametag_frame(r->lame, r->mbuf, (size_t)r->mcap);
        if (t && t <= (size_t)r->mcap && (fseeko(r->f, 0, SEEK_SET) || fwrite(r->mbuf, 1, t, r->f) != t)) r->err = -1;
    }
    if (!r->err) r->err = to_disk(r->f);
    if (fclose(r->f)) r->err = -1;
    int e = r->err;
    rf_free(r);
    return e ? -1 : 0;
}

long long recfile_bytes(const RecFile *r) { return ftello(r->f); }
