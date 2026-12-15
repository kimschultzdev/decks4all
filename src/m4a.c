/* SPDX-License-Identifier: GPL-3.0-or-later
 * M4A / MP4 audio for the decoder in track.c, the tags in read_tags() and the
 * cover in cover.c.
 *
 * Decoding: minimp4 (CC0) finds the first AAC track and the position of every
 * sample (= one AAC frame); FAAD2 (GPL-2.0-or-later) decodes each frame to
 * int16. The first frame is decoded in m4a_open(), because only the decoded
 * frame tells the real output rate and channel count: HE-AAC doubles the rate
 * of the AudioSpecificConfig (SBR) and HE-AACv2 turns mono into stereo (PS).
 * More than two channels are downmixed to stereo by FAAD2.
 *
 * Tags and cover: a small bounded box walker over moov/udta/meta/ilst
 * (©nam, ©ART, ----:initialkey, covr). It reads only the boxes on that path,
 * so the library scan stays cheap even for large files. */
#define _GNU_SOURCE
#include "m4a.h"
#include <ctype.h>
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

#ifdef _WIN32
#define m4a_seek _fseeki64
#define m4a_tell _ftelli64
#else
#define m4a_seek fseeko
#define m4a_tell ftello
#endif

/* ---- decoder ------------------------------------------------------------ */

struct M4aDec {
    FILE          *f;
    MP4D_demux_t   mp4;
    unsigned       track, nsamples, next;   /* next MP4 sample to decode */
    NeAACDecHandle aac;
    int            ch, rate;                 /* what m4a_read() delivers */
    unsigned char *in;  unsigned in_cap;     /* one coded frame */
    int16_t       *pend; int pend_cap;       /* decoded, not yet read (frames) */
    int            pend_n, pend_pos;
    int            errors;                   /* consecutive bad frames */
};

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

/* decode MP4 samples until one yields audio; 0 at the end of the track */
static int decode_next(M4aDec *m) {
    while (m->next < m->nsamples) {
        unsigned bytes = 0, dts, pts, dur; int sync;
        MP4D_file_offset_t off = MP4D_frame_offset(&m->mp4, m->track, m->next++, &bytes, &dts, &pts, &dur, &sync);
        if (!bytes || bytes > (1u << 20)) continue;
        if (bytes > m->in_cap) {
            unsigned char *n = realloc(m->in, bytes);
            if (!n) return 0;
            m->in = n; m->in_cap = bytes;
        }
        if (mp4_read((int64_t)off, m->in, bytes, m->f)) return 0;
        NeAACDecFrameInfo fi;
        int16_t *pcm = NeAACDecDecode(m->aac, &fi, m->in, bytes);
        if (fi.error || !pcm) {
            if (++m->errors > 64) return 0;        /* not AAC we can decode */
            continue;
        }
        m->errors = 0;
        if (!fi.samples || !fi.channels) continue;     /* decoder delay frame */
        int fch = fi.channels, frames = (int)(fi.samples / (unsigned long)fch);
        if (!m->rate) {                                 /* first audio: the real format */
            m->rate = (int)fi.samplerate;
            m->ch = fch >= 2 ? 2 : 1;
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

M4aDec *m4a_open(const char *path) {
    M4aDec *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    m->f = fopen(path, "rb");
    if (!m->f || m4a_seek(m->f, 0, SEEK_END)) goto fail;
    int64_t size = (int64_t)m4a_tell(m->f);
    if (size < 16 || !m4a_is_mp4(m->f)) goto fail;
    if (!MP4D_open(&m->mp4, mp4_read, m->f, size)) { memset(&m->mp4, 0, sizeof m->mp4); goto fail; }
    m->track = (unsigned)-1;
    for (unsigned i = 0; i < m->mp4.track_count; i++)
        if (is_aac(&m->mp4.track[i])) { m->track = i; break; }
    if (m->track == (unsigned)-1) goto fail;
    const MP4D_track_t *t = &m->mp4.track[m->track];
    m->nsamples = t->sample_count;

    m->aac = NeAACDecOpen();
    if (!m->aac) goto fail;
    NeAACDecConfigurationPtr cfg = NeAACDecGetCurrentConfiguration(m->aac);
    cfg->outputFormat = FAAD_FMT_16BIT;
    cfg->downMatrix = 1;                           /* 5.1 -> stereo */
    cfg->defObjectType = LC;
    NeAACDecSetConfiguration(m->aac, cfg);
    unsigned long rate = 0; unsigned char ch = 0;
    /* returns a plain char: -1 is 255 where char is unsigned (ARM) */
    if ((signed char)NeAACDecInit2(m->aac, t->dsi, t->dsi_bytes, &rate, &ch) < 0) goto fail;
    if (!decode_next(m) || m->rate < 8000) goto fail;
    return m;
fail:
    m4a_close(m);
    return NULL;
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

void m4a_close(M4aDec *m) {
    if (!m) return;
    if (m->aac) NeAACDecClose(m->aac);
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
