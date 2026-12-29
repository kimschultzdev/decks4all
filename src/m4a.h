/* SPDX-License-Identifier: GPL-3.0-or-later
 * M4A / MP4 audio: AAC-LC, HE-AAC, HE-AACv2 (FAAD2) and Apple Lossless (Apple's
 * ALAC decoder), MP4 demux with minimp4, and the iTunes-style tags and cover in
 * moov/udta/meta/ilst. */
#ifndef OD2_M4A_H
#define OD2_M4A_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef struct M4aDec M4aDec;

/* NULL when the file is not an MP4 with an AAC audio track */
M4aDec *m4a_open(const char *path);
int     m4a_channels(const M4aDec *m);       /* 1 or 2 (more is downmixed) */
int     m4a_rate(const M4aDec *m);           /* output rate, incl. SBR doubling */
/* interleaved int16, m4a_channels() per frame; returns frames, 0 at the end */
int     m4a_read(M4aDec *m, int16_t *out, int max_frames);
void    m4a_close(M4aDec *m);
/* the same from memory (not copied); NULL where the platform has no fmemopen */
M4aDec *m4a_open_mem(const void *data, size_t size);
/* continue at output frame f, sample-exact (pre-roll decoded and dropped); 0 ok */
int     m4a_seek_frame(M4aDec *m, int64_t f);
/* output frames in the track, -1 unknown */
int64_t m4a_length(const M4aDec *m);
/* output frames decoded and dropped per seek */
int     m4a_preroll_frames(const M4aDec *m);
/* frames that could not be read or decoded so far */
int     m4a_bad_frames(const M4aDec *m);

/* 1 when the first box is 'ftyp' (an ISO/MP4 file); f is left at offset 0 */
int     m4a_is_mp4(FILE *f);
/* ©nam / ©ART / initialkey; fields not found stay as they were */
void    m4a_tags(const char *path, char *title, size_t tn, char *artist, size_t an, char *key, size_t kn);
/* the first 'covr' picture (JPEG/PNG bytes, malloc'd) or NULL */
unsigned char *m4a_cover(FILE *f, unsigned *len, unsigned limit);
#endif
