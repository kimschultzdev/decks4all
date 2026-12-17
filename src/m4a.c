/* SPDX-License-Identifier: GPL-3.0-or-later
 * M4A / MP4 audio for the decoder in track.c, the tags in read_tags() and the
 * cover in cover.c. Two codecs: AAC (lossy) and ALAC (Apple Lossless).
 *
 * Decoding: minimp4 (CC0) finds the first AAC track and the position of every
 * sample (= one AAC frame); FAAD2 (GPL-2.0-or-later) decodes each frame to
 * int16. The first frame is decoded in m4a_open(), because only the decoded
 * frame tells the real output rate and channel count: HE-AAC doubles the rate
 * of the AudioSpecificConfig (SBR) and HE-AACv2 turns mono into stereo (PS).
 * More than two channels are downmixed to stereo by FAAD2.
 *
 * ALAC: minimp4 gives the sample table but not the codec setup, so the
 * ALACSpecificConfig is read from the 'alac' box in moov/trak/.../stsd with
 * the box walker below, and Apple's decoder (third_party/alac, Apache-2.0)
 * decodes each frame; 20/24/32-bit samples become int16 by keeping the top
 * 16 bits, and 3 to 8 channels are downmixed in ALAC's channel order.
 *
 * Tags and cover: a small bounded box walker over moov/udta/meta/ilst
 * (©nam, ©ART, ----:initialkey, covr). It reads only the boxes on that path,
 * so the library scan stays cheap even for large files. */
#define _GNU_SOURCE
#include "m4a.h"
#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/types.h>

#define MINIMP4_IMPLEMENTATION
#ifdef __GNUC__
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wsign-compare"
#endif
#include "../third_party/minimp4.h"
#ifdef __GNUC__
#pragma GCC diagnostic pop
#endif
#include "../third_party/faad2/libfaad/neaacdec.h"
#include "../third_party/alac/alac_dec.h"

#ifdef _WIN32
#define m4a_seek _fseeki64
#define m4a_tell _ftelli64
#else
#define m4a_seek fseeko
#define m4a_tell ftello
#endif

/* ---- decoder ------------------------------------------------------------ */

enum { CODEC_AAC = 1, CODEC_ALAC };

struct M4aDec {
    int            codec;
    FILE          *f;
    MP4D_demux_t   mp4;
    unsigned       track, nsamples, next;   /* next MP4 sample to decode */
    NeAACDecHandle aac;
    int            ch, rate;                 /* what m4a_read() delivers */
    unsigned char *in;  unsigned in_cap;     /* one coded frame */
    int16_t       *pend; int pend_cap;       /* decoded, not yet read (frames) */
    int            pend_n, pend_pos;
    int            errors;                   /* consecutive bad frames */
    int            bad;                      /* all bad frames */
    ALACDecoder   *alac;
    uint8_t       *alac_out;                 /* one decoded ALAC frame, native format */
    int            au_frames;                /* output frames per access unit (AAC 1024/2048, ALAC frameLength) */
    int            sbr;                      /* HE-AAC (SBR or PS): state needs more pre-roll after a seek */
};

static int child(FILE *f, int64_t start, int64_t end, const char *type, int64_t *ps, int64_t *pe);
static int child_n(FILE *f, int64_t start, int64_t end, const char *type, int n, int64_t *ps, int64_t *pe);

static int mp4_read(int64_t off, void *buf, size_t size, void *token) {
    FILE *f = token;
    if (m4a_seek(f, (off_t)off, SEEK_SET)) return 1;
    return fread(buf, 1, size, f) != size;
}

static int is_aac(const MP4D_track_t *t) {
    unsigned o = t->object_type_indication;
    return t->dsi && t->dsi_bytes >= 2 && t->sample_count > 0 &&
           (o == MP4_OBJECT_TYPE_AUDIO_ISO_IEC_14496_3 || (o >= 0x66 && o <= 0x68));
}

/* ALAC channel order (ALACAudioTypes.h layouts) -> weights into L and R.
 * C 0.707 to both, surrounds and wides to their side, LFE left out. */
static void alac_weights(int ch, float wl[8], float wr[8]) {
    static const char *order[9] = { "", "C", "LR", "CLR", "CLRc", "CLRlr", "CLRlrE", "CLRlrcE", "CabLRlrE" };
    for (int i = 0; i < 8; i++) wl[i] = wr[i] = 0;
    const char *o = order[ch];
    float sl = 0, sr = 0;
    for (int i = 0; o[i]; i++) {
        switch (o[i]) {
        case 'C': wl[i] = wr[i] = ch == 1 ? 1.f : 0.7071f; break;
        case 'L': wl[i] = 1.f; break;
        case 'R': wr[i] = 1.f; break;
        case 'l': case 'a': wl[i] = 0.7071f; break;   /* left surround / left centre */
        case 'r': case 'b': wr[i] = 0.7071f; break;
        case 'c': wl[i] = wr[i] = 0.5f; break;         /* centre surround */
        default: break;                                /* E = LFE */
        }
        sl += wl[i]; sr += wr[i];
    }
    if (ch > 2) for (int i = 0; i < 8; i++) { wl[i] /= sl; wr[i] /= sr; }   /* never clips */
}

static inline int32_t alac_sample(const uint8_t *buf, int bits, size_t idx) {
    switch (bits) {
    case 16: return ((const int16_t *)buf)[idx];
    case 32: return ((const int32_t *)buf)[idx] >> 16;
    default: {                                     /* 20/24: left-aligned in 3 bytes, LE */
        const uint8_t *b = buf + idx * 3;
        return (int16_t)(b[2] << 8 | b[1]);
    }
    }
}

/* one ALAC frame -> pend; 1 = audio, 0 = empty, -1 = bad frame */
static int alac_frame(M4aDec *m, unsigned bytes) {
    const ALACSpecificConfig *c = &m->alac->mConfig;
    BitBuffer bb; uint32_t got = 0;
    BitBufferInit(&bb, m->in, bytes);
    if (ALACDecoderDecode(m->alac, &bb, m->alac_out, c->frameLength, c->numChannels, &got) != ALAC_noErr ||
        got > c->frameLength) return -1;
    if (!got) return 0;
    if ((int)got > m->pend_cap) {
        int16_t *n = realloc(m->pend, (size_t)got * 2 * sizeof *n);
        if (!n) return -1;
        m->pend = n; m->pend_cap = (int)got;
    }
    int nch = c->numChannels, bits = c->bitDepth;
    if (nch <= 2) {
        for (uint32_t i = 0; i < got; i++) {
            int32_t a = alac_sample(m->alac_out, bits, (size_t)i * nch);
            if (m->ch == 1) m->pend[i] = (int16_t)a;
            else { m->pend[2 * i] = (int16_t)a; m->pend[2 * i + 1] = (int16_t)(nch == 2 ? alac_sample(m->alac_out, bits, (size_t)i * nch + 1) : a); }
        }
    } else {
        float wl[8], wr[8];
        alac_weights(nch, wl, wr);
        for (uint32_t i = 0; i < got; i++) {
            float l = 0, r = 0;
            for (int k = 0; k < nch; k++) {
                float v = (float)alac_sample(m->alac_out, bits, (size_t)i * nch + k);
                l += v * wl[k]; r += v * wr[k];
            }
            m->pend[2 * i] = (int16_t)lrintf(l); m->pend[2 * i + 1] = (int16_t)lrintf(r);
        }
    }
    m->pend_n = (int)got; m->pend_pos = 0;
    return 1;
}

/* the ALACSpecificConfig of the n-th trak (moov/trak/mdia/minf/stbl/stsd/alac/alac) */
static int alac_config(FILE *f, int n, unsigned char cfg[24]) {
    int64_t s, e, ts = 0, te = 0;
    if (m4a_seek(f, 0, SEEK_END)) return 0;
    int64_t size = (int64_t)m4a_tell(f);
    if (!child(f, 0, size, "moov", &s, &e) || !child_n(f, s, e, "trak", n, &ts, &te) ||
        !child(f, ts, te, "mdia", &s, &e) || !child(f, s, e, "minf", &s, &e) ||
        !child(f, s, e, "stbl", &s, &e) || !child(f, s, e, "stsd", &s, &e)) return 0;
    /* stsd: version/flags, entry count, then the 'alac' sample entry: 28 bytes
     * of AudioSampleEntry fields (QuickTime sound description v1: 16 more,
     * v2: 36 more) and then the 'alac' box with the config */
    unsigned char v[2];
    if (!child(f, s + 8, e, "alac", &s, &e) || m4a_seek(f, (off_t)(s + 8), SEEK_SET) || fread(v, 1, 2, f) != 2) return 0;
    int extra = v[1] == 1 ? 16 : v[1] == 2 ? 36 : 0;
    if (!child(f, s + 28 + extra, e, "alac", &s, &e) || e - s < 4 + 24) return 0;
    return !m4a_seek(f, (off_t)(s + 4), SEEK_SET) && fread(cfg, 1, 24, f) == 24;
}

/* decode MP4 samples until one yields audio; 0 at the end of the track */
static int decode_next(M4aDec *m) {
    while (m->next < m->nsamples) {
        unsigned bytes = 0, dts, pts, dur; int sync;
        MP4D_file_offset_t off = MP4D_frame_offset(&m->mp4, m->track, m->next++, &bytes, &dts, &pts, &dur, &sync);
        if (!bytes || bytes > (1u << 20)) { m->bad++; continue; }
        if (bytes + 64 > m->in_cap) {            /* +64: ALAC's bit readers read ahead */
            unsigned char *n = realloc(m->in, bytes + 64);
            if (!n) return 0;
            m->in = n; m->in_cap = bytes + 64;
        }
        if (mp4_read((int64_t)off, m->in, bytes, m->f)) { m->bad++; return 0; }    /* cut short */
        memset(m->in + bytes, 0, 64);
        if (m->codec == CODEC_ALAC) {
            int r = alac_frame(m, bytes);
            if (r < 0) { m->bad++; if (++m->errors > 64) return 0; continue; }
            m->errors = 0;
            if (r > 0) return 1;
            continue;
        }
        NeAACDecFrameInfo fi;
        NeAACDecSetPnsSeed(m->aac, m->next - 1);      /* same noise whether decoded from the start or after a seek */
        int16_t *pcm = NeAACDecDecode(m->aac, &fi, m->in, bytes);
        if (fi.error || !pcm) {
            m->bad++;
            if (++m->errors > 64) return 0;        /* not AAC we can decode */
            continue;
        }
        m->errors = 0;
        if (!fi.samples || !fi.channels) continue;     /* decoder delay frame */
        int fch = fi.channels, frames = (int)(fi.samples / (unsigned long)fch);
        if (!m->rate) {                                 /* first audio: the real format */
            m->rate = (int)fi.samplerate;
            m->ch = fch >= 2 ? 2 : 1;
            m->au_frames = frames;
            m->sbr = fi.sbr != 0 || fi.ps != 0;
        }
        if (frames > m->pend_cap) {
            int16_t *n = realloc(m->pend, (size_t)frames * 2 * sizeof *n);
            if (!n) return 0;
            m->pend = n; m->pend_cap = frames;
        }
        for (int i = 0; i < frames; i++) {
            const int16_t *s = pcm + (size_t)i * fch;
            if (m->ch == 1) m->pend[i] = s[0];
            else { m->pend[2 * i] = s[0]; m->pend[2 * i + 1] = fch >= 2 ? s[1] : s[0]; }
        }
        m->pend_n = frames; m->pend_pos = 0;
        return 1;
    }
    return 0;
}

static NeAACDecHandle aac_new(const MP4D_track_t *t) {
    NeAACDecHandle h = NeAACDecOpen();
    if (!h) return NULL;
    NeAACDecConfigurationPtr cfg = NeAACDecGetCurrentConfiguration(h);
    cfg->outputFormat = FAAD_FMT_16BIT;
    cfg->downMatrix = 1;                           /* 5.1 -> stereo */
    cfg->defObjectType = LC;
    NeAACDecSetConfiguration(h, cfg);
    unsigned long rate = 0; unsigned char ch = 0;
    /* returns a plain char: -1 is 255 where char is unsigned (ARM) */
    if ((signed char)NeAACDecInit2(h, t->dsi, t->dsi_bytes, &rate, &ch) < 0) { NeAACDecClose(h); return NULL; }
    return h;
}

static M4aDec *open_stream(FILE *f) {
    M4aDec *m = calloc(1, sizeof *m);
    if (!m) { if (f) fclose(f); return NULL; }
    m->f = f;
    if (!m->f || m4a_seek(m->f, 0, SEEK_END)) goto fail;
    int64_t size = (int64_t)m4a_tell(m->f);
    if (size < 16 || !m4a_is_mp4(m->f)) goto fail;
    if (!MP4D_open(&m->mp4, mp4_read, m->f, size)) { memset(&m->mp4, 0, sizeof m->mp4); goto fail; }
    m->track = (unsigned)-1;
    unsigned char acfg[24];
    for (unsigned i = 0; i < m->mp4.track_count && m->track == (unsigned)-1; i++) {
        if (is_aac(&m->mp4.track[i])) { m->track = i; m->codec = CODEC_AAC; }
        else if (m->mp4.track[i].sample_count && alac_config(m->f, (int)i, acfg)) { m->track = i; m->codec = CODEC_ALAC; }
    }
    if (m->track == (unsigned)-1) goto fail;
    const MP4D_track_t *t = &m->mp4.track[m->track];
    m->nsamples = t->sample_count;

    if (m->codec == CODEC_ALAC) {
        m->alac = ALACDecoderNew();
        if (!m->alac || ALACDecoderInit(m->alac, acfg, sizeof acfg) != ALAC_noErr) goto fail;
        const ALACSpecificConfig *c = &m->alac->mConfig;
        m->alac_out = malloc((size_t)c->frameLength * c->numChannels * 4);
        if (!m->alac_out) goto fail;
        m->rate = (int)c->sampleRate;
        m->ch = c->numChannels == 1 ? 1 : 2;
        m->au_frames = (int)c->frameLength;
        if (m->rate < 8000 || !decode_next(m)) goto fail;
        return m;
    }

    m->aac = aac_new(t);
    if (!m->aac) goto fail;
    if (!decode_next(m) || m->rate < 8000) goto fail;
    return m;
fail:
    m4a_close(m);
    return NULL;
}

M4aDec *m4a_open(const char *path) { return open_stream(fopen(path, "rb")); }

M4aDec *m4a_open_mem(const void *data, size_t size) {
#if defined(_WIN32)
    (void)data; (void)size;
    return NULL;                                   /* no fmemopen: callers open the file */
#else
    return open_stream(fmemopen((void *)data, size, "rb"));
#endif
}

/* Output frame f (m4a_rate) lies in the audio of access unit f / au_frames
 * for ALAC. FAAD2 outputs nothing for the first unit it decodes (the
 * overlap needs two), so unit k's audio starts at (k - 1) * au_frames, and
 * a fresh decoder started at unit k0 delivers from k0 * au_frames on: one
 * unit of pre-roll gives the exact audio for AAC-LC; SBR/PS state needs
 * more (M4A_SBR_PREROLL units). */
#define M4A_LC_PREROLL 1
#define M4A_SBR_PREROLL 8
int m4a_preroll_frames(const M4aDec *m) {
    if (m->codec == CODEC_ALAC) return 0;
    return (m->sbr ? M4A_SBR_PREROLL : M4A_LC_PREROLL) * m->au_frames;
}

int m4a_seek_frame(M4aDec *m, int64_t f) {
    if (f < 0 || m->au_frames <= 0) return -1;
    int64_t n = m->au_frames, skip;
    m->errors = 0; m->pend_n = m->pend_pos = 0;
    if (m->codec == CODEC_ALAC) {
        int64_t k = f / n;
        if (k >= m->nsamples) { m->next = m->nsamples; return 0; }
        m->next = (unsigned)k; skip = f - k * n;
    } else {
        int64_t k0 = f / n + 1 - (m->sbr ? M4A_SBR_PREROLL : M4A_LC_PREROLL);
        if (k0 < 0) k0 = 0;
        if (k0 >= m->nsamples) { m->next = m->nsamples; return 0; }
        NeAACDecHandle h = aac_new(&m->mp4.track[m->track]);
        if (!h) return -1;
        NeAACDecClose(m->aac); m->aac = h;
        m->next = (unsigned)k0; skip = f - k0 * n;
    }
    while (skip > 0) {                             /* pre-roll: decode and drop */
        if (!decode_next(m)) return 0;             /* past the end: reads give 0 */
        if (skip < m->pend_n) { m->pend_pos = (int)skip; break; }
        skip -= m->pend_n; m->pend_n = 0;
    }
    return 0;
}

int64_t m4a_length(const M4aDec *m) {
    if (m->au_frames <= 0 || !m->nsamples) return -1;
    const MP4D_track_t *t = &m->mp4.track[m->track];
    if (m->codec == CODEC_AAC) return (int64_t)(m->nsamples - 1) * m->au_frames;
    unsigned bytes, dts, pts, dur; int sync;           /* ALAC: the last frame may be short */
    MP4D_frame_offset((MP4D_demux_t *)&m->mp4, m->track, m->nsamples - 1, &bytes, &dts, &pts, &dur, &sync);
    (void)t;
    int64_t last = dur > 0 && dur <= (unsigned)m->au_frames ? dur : m->au_frames;
    return (int64_t)(m->nsamples - 1) * m->au_frames + last;
}

int m4a_channels(const M4aDec *m) { return m->ch; }
int m4a_rate(const M4aDec *m)     { return m->rate; }

int m4a_read(M4aDec *m, int16_t *out, int max_frames) {
    int got = 0;
    while (got < max_frames) {
        if (m->pend_pos >= m->pend_n && !decode_next(m)) break;
        int n = m->pend_n - m->pend_pos;
        if (n > max_frames - got) n = max_frames - got;
        memcpy(out + (size_t)got * m->ch, m->pend + (size_t)m->pend_pos * m->ch, (size_t)n * m->ch * sizeof *out);
        got += n; m->pend_pos += n;
    }
    return got;
}

int m4a_bad_frames(const M4aDec *m) { return m->bad; }

void m4a_close(M4aDec *m) {
    if (!m) return;
    if (m->aac) NeAACDecClose(m->aac);
    ALACDecoderFree(m->alac);
    free(m->alac_out);
    if (m->mp4.track) MP4D_close(&m->mp4);
    if (m->f) fclose(m->f);
    free(m->in); free(m->pend);
    free(m);
}

/* ---- boxes: tags and cover ---------------------------------------------- */

static uint32_t be32(const unsigned char *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

int m4a_is_mp4(FILE *f) {
    unsigned char h[8];
    int ok = !m4a_seek(f, 0, SEEK_SET) && fread(h, 1, 8, f) == 8 && !memcmp(h + 4, "ftyp", 4);
    m4a_seek(f, 0, SEEK_SET);
    return ok;
}

/* find the child box 'type' inside [start, end); its payload is [*ps, *pe) */
static int child(FILE *f, int64_t start, int64_t end, const char *type, int64_t *ps, int64_t *pe) {
    int64_t p = start;
    for (int guard = 0; guard < 4096 && p + 8 <= end; guard++) {
        unsigned char h[16];
        if (m4a_seek(f, (off_t)p, SEEK_SET) || fread(h, 1, 8, f) != 8) return 0;
        int64_t size = be32(h), hdr = 8;
        if (size == 1) {                               /* 64-bit size */
            if (fread(h + 8, 1, 8, f) != 8) return 0;
            size = (int64_t)((uint64_t)be32(h + 8) << 32 | be32(h + 12)); hdr = 16;
        } else if (size == 0) size = end - p;          /* to the end */
        if (size < hdr || p + size > end) return 0;
        if (!memcmp(h + 4, type, 4)) { *ps = p + hdr; *pe = p + size; return 1; }
        p += size;
    }
    return 0;
}

/* the n-th (0-based) child box 'type' */
static int child_n(FILE *f, int64_t start, int64_t end, const char *type, int n, int64_t *ps, int64_t *pe) {
    int64_t s = start, e;
    for (int i = 0; i <= n; i++) {
        if (!child(f, s, end, type, ps, &e)) return 0;
        *pe = e; s = e;                            /* continue after this box */
    }
    return 1;
}

/* moov/udta/meta/ilst (or moov/meta/ilst); 'meta' is normally a full box
 * (4 bytes version/flags), but QuickTime writes it without them */
static int find_ilst(FILE *f, int64_t *s, int64_t *e) {
    if (m4a_seek(f, 0, SEEK_END)) return 0;
    int64_t size = (int64_t)m4a_tell(f), ms, me, us, ue;
    if (!child(f, 0, size, "moov", &ms, &me)) return 0;
    if (!(child(f, ms, me, "udta", &us, &ue) && child(f, us, ue, "meta", &ms, &me)) &&
        !child(f, ms, me, "meta", &ms, &me)) return 0;
    unsigned char h[8];
    if (m4a_seek(f, (off_t)ms, SEEK_SET) || fread(h, 1, 8, f) != 8) return 0;
    if (memcmp(h + 4, "hdlr", 4) && memcmp(h + 4, "ilst", 4)) ms += 4;   /* full box */
    return child(f, ms, me, "ilst", s, e);
}

/* the 'data' box of an ilst item: type indicator and the value range */
static int item_data(FILE *f, int64_t s, int64_t e, uint32_t *kind, int64_t *vs, int64_t *ve) {
    int64_t ds, de; unsigned char h[8];
    if (!child(f, s, e, "data", &ds, &de) || de - ds < 8) return 0;
    if (m4a_seek(f, (off_t)ds, SEEK_SET) || fread(h, 1, 8, f) != 8) return 0;
    *kind = be32(h) & 0xffffff; *vs = ds + 8; *ve = de;
    return 1;
}

static void read_text(FILE *f, int64_t s, int64_t e, char *dst, size_t dn) {
    if (!dn) return;
    size_t n = (size_t)(e - s);
    if (n > dn - 1) n = dn - 1;
    if (m4a_seek(f, (off_t)s, SEEK_SET) || fread(dst, 1, n, f) != n) n = 0;
    dst[n] = 0;
    while (n && (dst[n - 1] == ' ' || dst[n - 1] == '\t' || !dst[n - 1])) dst[--n] = 0;
}

/* '----' item: its 'name' child, e.g. "initialkey" */
static void freeform_name(FILE *f, int64_t s, int64_t e, char *name, size_t nn) {
    int64_t ns, ne;
    name[0] = 0;
    if (child(f, s, e, "name", &ns, &ne) && ne - ns > 4) read_text(f, ns + 4, ne, name, nn);
}

void m4a_tags(const char *path, char *title, size_t tn, char *artist, size_t an, char *key, size_t kn) {
    FILE *f = fopen(path, "rb");
    if (!f) return;
    int64_t s, e;
    if (m4a_is_mp4(f) && find_ilst(f, &s, &e)) {
        int64_t p = s;
        for (int guard = 0; guard < 1024 && p + 8 <= e; guard++) {
            unsigned char h[8];
            if (m4a_seek(f, (off_t)p, SEEK_SET) || fread(h, 1, 8, f) != 8) break;
            int64_t size = be32(h);
            if (size < 8 || p + size > e) break;
            int64_t is = p + 8, ie = p + size, vs, ve; uint32_t kind;
            char *dst = NULL; size_t dn = 0;
            if (!memcmp(h + 4, "\xA9" "nam", 4)) { dst = title; dn = tn; }
            else if (!memcmp(h + 4, "\xA9" "ART", 4)) { dst = artist; dn = an; }
            else if (!memcmp(h + 4, "----", 4)) {
                char name[32];
                freeform_name(f, is, ie, name, sizeof name);
                if (!strcasecmp(name, "initialkey") || !strcasecmp(name, "key")) { dst = key; dn = kn; }
            }
            if (dst && dn && item_data(f, is, ie, &kind, &vs, &ve) && kind == 1)   /* 1 = UTF-8 */
                read_text(f, vs, ve, dst, dn);
            p += size;
        }
    }
    fclose(f);
}

unsigned char *m4a_cover(FILE *f, unsigned *len, unsigned limit) {
    int64_t s, e, cs, ce, vs, ve; uint32_t kind;
    *len = 0;
    if (!m4a_is_mp4(f) || !find_ilst(f, &s, &e) || !child(f, s, e, "covr", &cs, &ce) ||
        !item_data(f, cs, ce, &kind, &vs, &ve) || ve - vs < 8 || ve - vs > (int64_t)limit) return NULL;
    unsigned n = (unsigned)(ve - vs);
    unsigned char *buf = malloc(n);
    if (!buf) return NULL;
    if (m4a_seek(f, (off_t)vs, SEEK_SET) || fread(buf, 1, n, f) != n) { free(buf); return NULL; }
    *len = n;
    return buf;
}
