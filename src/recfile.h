/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* A recording's file: its name and its contents (WAV, FLAC, MP3), and the
 * change of sampling rate. Used by record.c's writing thread only. */
#ifndef RECFILE_H
#define RECFILE_H
#include <stddef.h>
#include <stdint.h>
#include <time.h>

enum { REC_WAV, REC_FLAC, REC_MP3_160, REC_MP3_320, NRECFMT };
const char *rec_suffix(int fmt);                       /* "wav", "flac", "mp3" */
double      rec_bytes_per_s(int fmt, int rate);        /* FLAC: estimated */

/* a name FAT, exFAT and Windows accept; `fallback` when nothing is left */
void rec_clean_name(const char *in, char *out, size_t n, const char *fallback);
/* the next free path: <dir>/<base>_NNN.<suffix> (one above the highest number
 * in the folder, whatever its format) or <base>_<date>_<time>.<suffix>;
 * no _ after a base name that ends in - or _ */
void rec_next_path(const char *dir, const char *base, int by_date, int fmt, time_t now, char *out, size_t n);
const char *rec_joint(const char *base);               /* "_" or "" */
/* SET_001.wav, 2 -> SET_001_part2.wav */
void rec_part_path(const char *first, int part, char *out, size_t n);

typedef struct RecFile RecFile;
RecFile  *recfile_open(const char *path, int fmt, int in_rate, int out_rate);     /* NULL: cannot */
int       recfile_write(RecFile *f, const int16_t *st, int frames);               /* 0, or -1: write error */
int       recfile_sync(RecFile *f);             /* what was written so far is on the disk and playable */
int       recfile_close(RecFile *f);            /* finishes and frees it, also after an error */
long long recfile_bytes(const RecFile *f);
#endif
