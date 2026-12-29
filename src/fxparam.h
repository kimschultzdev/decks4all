/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Stick effect settings: the rows of Settings > Effect settings, their
 * values, defaults and the stick curve (src/fxparam.c). No SDL here, so the
 * unit test builds without it. */
#ifndef FXPARAM_H
#define FXPARAM_H

#include <stddef.h>
#include <stdio.h>

/* the stick effects; OFF is no effect. New ones are appended: the numbers are saved. */
enum { FX_OFF, FX_LPF, FX_HPF, FX_ECHO, FX_REVERB, FX_ROLL, FX_GATE, FX_CRUSH, FX_FLANGER, FX_NOISE,
       /* 10 and 13 stay free: the others have the numbers they were first used
        * with, since numbers are saved and sent to linked devices */
       FX_FREEZE = 11, FX_SWELL, FX_OBJECT = 14, NFX };
int  fx_exists(int type);                            /* also FX_OFF */
int  fx_step(int type, int dir);                     /* the next one, FX_OFF among them */

/* the stick curve: LINEAR x, SOFT x^2, HARD 1-(1-x)^2, SWITCH on/off */
enum { FXC_LINEAR, FXC_SOFT, FXC_HARD, FXC_SWITCH, NFXCURVE };

#define FXP_OWN 4                                    /* own rows of an effect, at most */
typedef struct { int curve, max, p[FXP_OWN]; } FxParam;   /* max in %, p: index into the row's choices */
extern FxParam g_fxp[NFX];
extern const char *FX_NAMES[NFX];                   /* the effects' full names */

void  fxparam_defaults(void);
void  fxparam_reset(int type);
int   fxparam_rows(int type);                        /* effect, curve, maximum, own rows, reset */
const char *fxparam_row_name(int type, int row);
void  fxparam_row_value(int type, int row, char *b, size_t n);
void  fxparam_row_change(int *type, int row, int dir);   /* row 0 changes *type, never to FX_OFF */
int   fxparam_row_repeats(int type, int row);        /* 1: a held LEFT / RIGHT goes on changing it */
int   fxparam_row_is_reset(int type, int row);
#define FXP_HELP 6                                   /* lines under an effect's page, at most (and a message) */
const char *fxparam_help(int type, int i);           /* the i-th of them, NULL behind the last */
float fxparam_num(int type, int i);                  /* the number behind p[i] */
float fxparam_shape(int type, float x, int *on);     /* 0..1 -> curve, then maximum; *on: SWITCH state */
float fxparam_limit(int type, float x);              /* maximum only */
int   fxparam_load(const char *key, int v);          /* 1: the key was an effect key */
void  fxparam_save(FILE *f);


/* RESPONSE's "Sound" row: the WAV files of its folder. impbank.c lists them and
 * reads the chosen one; the choice is saved by name. With nothing chosen the
 * standard one is taken as soon as files are listed: Spring.wav, else the
 * first. All of this is the interface thread's, but for the key and the ok. */
#define FXP_FILES     32                             /* listed at most */
#define FXP_NAME     256                             /* bytes of a name, with its end */
int   fxparam_file_name(const char *name);           /* 1: a name the row can take */
void  fxparam_files(const char *const *names, int n);   /* the folder's, in row order */
const char *fxparam_file(void);                      /* the chosen file's name, or "": there is none */
void  fxparam_choose(const char *name);              /* "" or no file name: the standard one */
void  fxparam_file_touch(void);                      /* the chosen file is another one now */
/* 0 no file, else a new number for every choice and every touch. It is the
 * `arg` of a RESPONSE key; also the audio thread calls these two. */
int   fxparam_sound_key(void);
int   fxparam_sound_ok(void);                        /* a file is chosen and, as far as known, can be played */
void  fxparam_file_state(int state);                 /* 0 fine, 1 not found, 2 cannot be read */

#endif
