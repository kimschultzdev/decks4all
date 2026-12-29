/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Recording the master output to a file. The audio thread only copies its
 * samples into a ring in memory (rec_feed); one low-priority thread does the
 * rest: when to start and stop, encoding, writing. */
#ifndef RECORD_H
#define RECORD_H
#include <stddef.h>
#include "recfile.h"

enum { REC_START_AUDIO, REC_START_BUTTON };
typedef struct {
    int  on;                    /* Master output recording */
    int  start;                 /* REC_START_* */
    int  fmt, rate;             /* REC_WAV ..., the file's sampling rate */
    int  by_date;               /* name ends with date and time instead of a number */
    int  limit_s;               /* 0: none */
    int  blocked;               /* there is no master to record (split decks, a client device) */
    int  offline;               /* tests: rec_feed waits for room instead of dropping */
    long long part_bytes;       /* a new part before the file grows past this; 0: just under 4 GB (FAT) */
    char dir[1024];             /* where to; when it is missing or fails: */
    char alt[1024];             /* the default folder (made when it is not there) */
    char base[64];
} RecConfig;
#define REC_MIN_FREE_MB 100

typedef struct {
    int    on, recording, fmt;
    double seconds;
    char   path[1200];          /* the file being written */
} RecStatus;

void rec_config(const RecConfig *c);                         /* main thread, cheap when nothing changed */
void rec_feed(const float *st, int frames, int rate);        /* audio thread: never blocks */
void rec_click(void);                                        /* start / stop (a double click on the button) */
void rec_status(RecStatus *s);
int  rec_active(void);                                       /* 1 while a file is being written */
int  rec_message(char *b, size_t n);                         /* 1: something to tell the user */
int  rec_is_writing(const char *path);
void rec_close(void);                                        /* finishes the file; the audio has stopped */
#endif
