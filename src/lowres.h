/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Low-res backup audio: a whole track as 11025 Hz mono IMA-ADPCM (4 bit,
 * ~5.5 KB/s, ~40 MB for 2 h), made during the analysis pass and held in RAM
 * so a jump to a position that is not decoded yet can play at once.
 *
 * File: "OD2L", version, source rate, number of 11025 Hz samples (uint64),
 * then blocks of LOWRES_BLOCK samples, each starting with its predictor
 * (int16) and step index (uint8) so any block decodes on its own.
 * Reading is lock- and allocation-free: a caller-owned LowresCursor keeps
 * the decoder state, so sequential reads cost O(1) and a jump decodes at
 * most one block. */
#ifndef OD2_LOWRES_H
#define OD2_LOWRES_H
#include <stddef.h>
#include <stdint.h>

#define LOWRES_RATE  11025
#define LOWRES_BLOCK 1024

typedef struct LowresEnc LowresEnc;
LowresEnc *lowres_enc_new(int in_rate);
void       lowres_enc_feed(LowresEnc *e, const int16_t *stereo, int frames);
/* from now on write the blocks straight to a temporary file for file (the
 * ones so far included) instead of keeping them in RAM; 0 on success */
int        lowres_enc_stream(LowresEnc *e, const char *file);
/* the track it is made from: named at the end of the file (cache cleanup) */
void       lowres_enc_source(LowresEnc *e, const char *track_path);
/* writes the file (atomically) and frees e; 0 on success */
int        lowres_enc_finish(LowresEnc *e, const char *file);
void       lowres_enc_free(LowresEnc *e);            /* drop without writing */

typedef struct Lowres Lowres;
Lowres *lowres_load(const char *file, int out_rate);
size_t  lowres_bytes(const Lowres *l);
int64_t lowres_frames(const Lowres *l);              /* length in out_rate frames */
void    lowres_free(Lowres *l);

typedef struct {
    int64_t j;           /* last decoded sample (11025 Hz index), -1 none */
    int     v, prev;     /* its value and the one before */
    int     pred, step;  /* ADPCM state after sample j */
    int     prev_ok;     /* prev is the real value of sample j-1 */
    int     first_ok;    /* (block start reached by stepping across: the value before it is known) */
} LowresCursor;
void  lowres_cursor_reset(LowresCursor *c);
/* mono, -1..1, at output frame out_frame (out_rate given to lowres_load) */
float lowres_read(const Lowres *l, LowresCursor *c, int64_t out_frame);
#endif
