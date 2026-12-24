/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Stick lights: the RGB rings around the R36 Ultra's sticks. The LED
 * controller only takes a mode for both rings at once (a colour, breathing or
 * scrolling; no single pixels), through /sys/class/leds/joyled/mode. The
 * rings show the master deck: of the playing decks, the one heard most. */
#ifndef STICKLIGHT_H
#define STICKLIGHT_H

/* what a scenario shows: OFF = ignored (the next scenario decides),
 * BLACK = the rings dark, then the colours the controller has */
enum { SL_OFF, SL_BLACK, SL_RED, SL_GREEN, SL_BLUE, SL_YELLOW, SL_CYAN, SL_PURPLE, SL_WHITE,
       SL_BREATH, SL_SCROLL, SL_NCHOICES };   /* the controller's own animations last (saved values stay) */
/* the scenarios, in the Settings > Stick lights order (rows 1..) */
enum { SLS_A_PLAY, SLS_B_PLAY,
       SLS_STOP,   /* decks off: a track loaded, nothing playing */
       SLS_LOOP,
       SLS_IDLE,   /* nothing loaded */
       SLS_END, SLS_HOT, SLS_N };

typedef struct {
    int    playing[2];
    int    loaded[2];      /* a track on the deck */
    float  gain[2];        /* channel fader x crossfader gain */
    double left_s[2];      /* real seconds left at the current tempo; < 0 = unknown */
    int    loop_or_slip[2];
    int    looping[2];     /* a loop holds the playhead: the track won't end */
    double since_hot;      /* seconds since the last hot cue press */
    double now;            /* seconds, monotonic */
} SlState;

extern const int sticklight_defaults[SLS_N];
const char *sticklight_choice_name(int c);   /* "OFF", "BLACK", "RED" ... "WHITE" */
const char *sticklight_mode(int c);          /* the mode file's word; SL_OFF -> NULL */
int         sticklight_master(const SlState *s, int prev);   /* 0 = deck A, 1 = deck B */
/* real seconds left once the length is known (decoded: the whole track), else -1 */
double      sticklight_left_s(int decoded, double length_s, double pos_s, double tempo);
const char *sticklight_pick(const int cfg[SLS_N], const SlState *s, int master);  /* never NULL */

/* the mode file (Linux; elsewhere these do nothing). OD2_LED_DIR replaces
 * /sys/class/leds/joyled for tests. */
int  sticklight_available(void);
void sticklight_open(void);              /* remembers the mode to restore */
void sticklight_set(const char *mode);   /* writes on a change; NULL = the remembered mode */
void sticklight_set_at(const char *mode, double now);   /* the same at a given time (s; tests) */
void sticklight_close(void);             /* restores the remembered mode */
void sticklight_hot(void);               /* a hot cue was pressed (any thread) */
unsigned sticklight_hot_count(void);

#endif
