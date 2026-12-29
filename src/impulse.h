/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Impulse responses of the impulse effects, calculated (SWELL) or read from a WAV
 * file (RESPONSE), and levelled. No SDL, no threads; they allocate and take milliseconds, so
 * never in the audio callback. */
#ifndef IMPULSE_H
#define IMPULSE_H
#include "impport.h"

typedef struct { float *l, *r; int frames; } Impulse;   /* from here: one block, r behind l */

#define IMP_SECS 4                        /* the longest impulse: a file is cut there */

/* levelled, the same on every call; 0 = no memory */
int  imp_swell(Impulse *m, int rate, int frames);       /* peak at frames - CV_PART, ends 3 ms later */
/* a WAV file: the first IMP_SECS seconds behind the leading silence, at `rate`,
 * levelled. 1 made, 0 not found, -1 cannot be read or silent (or no memory) */
int  imp_wav(Impulse *m, int rate, const char *path);
void imp_level(Impulse *m, int rate);                   /* the two loudness rules; silenced if no memory */
void imp_free(Impulse *m);                              /* one of the makers' */
int  imp_swell_frames(double bpm, float beats, int rate);   /* bpm < 1: 120; halved while over 1.005 s */

/* The background side of a slot's port: frees `done`, makes what `want` asks
 * for and puts it in `ready`; 1 if it made something. Without memory nothing
 * is put there, and the same want is not tried again. One thread at a time.
 *
 * For a RESPONSE key it reads `file` (a full path, or NULL). If that cannot be
 * played nothing is put in `ready`. *state (may be NULL) is set then: 0 fine,
 * 1 not found, 2 cannot be read; it is left alone when no file was tried. */
int  imp_serve(ImpPort *p, int rate, const char *file, int *state);
void imp_drop(ImpPort *p);                              /* its first half alone: frees `done` */
int  imp_make(ImpPort *p, uint64_t want, int rate, const char *file, int *state);   /* the second, for a `want` already read */
void imp_item_free(ImpItem *it);                        /* NULL is fine */
int  imp_live(void);                                    /* items made and not yet freed */

#endif
