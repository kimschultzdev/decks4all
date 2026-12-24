/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Stick lights: the mode the R36 Ultra's stick rings show for a state
 * (src/sticklight.c). Both rings show one picture: the master deck's. */
#include "../src/sticklight.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>

void od2_log(const char *fmt, ...) { (void)fmt; }   /* sticklight.c logs its writes */

static SlState base(void) {
    SlState s;
    memset(&s, 0, sizeof s);
    for (int k = 0; k < 2; k++) { s.gain[k] = 1; s.left_s[k] = 999; }
    s.since_hot = 99; s.now = 10.0;
    return s;
}
static int cfg[SLS_N];
static void defaults(void) { memcpy(cfg, sticklight_defaults, sizeof cfg); }
#define PICK(s, m, want) assert(!strcmp(sticklight_pick(cfg, &(s), (m)), (want)))

int main(void) {
    /* defaults */
    const int want[SLS_N] = { SL_BLUE, SL_RED, SL_OFF, SL_OFF, SL_OFF, SL_RED, SL_WHITE };
    assert(SLS_N == 7);
    assert(!memcmp(sticklight_defaults, want, sizeof want));

    /* names */
    assert(!strcmp(sticklight_mode(SL_YELLOW), "red_green"));
    assert(!strcmp(sticklight_mode(SL_CYAN), "green_blue"));
    assert(!strcmp(sticklight_mode(SL_PURPLE), "blue_red"));
    assert(!strcmp(sticklight_mode(SL_WHITE), "red_green_blue"));
    assert(!strcmp(sticklight_mode(SL_BLACK), "off"));
    assert(!strcmp(sticklight_mode(SL_RED), "red"));
    assert(sticklight_mode(SL_OFF) == NULL);
    assert(!strcmp(sticklight_choice_name(SL_CYAN), "CYAN"));
    assert(!strcmp(sticklight_choice_name(SL_OFF), "OFF"));
    assert(!strcmp(sticklight_choice_name(SL_BLACK), "BLACK"));
    assert(!strcmp(sticklight_mode(SL_BREATH), "breathing"));
    assert(!strcmp(sticklight_mode(SL_SCROLL), "scrolling"));
    assert(!strcmp(sticklight_choice_name(SL_BREATH), "BREATHING"));
    assert(!strcmp(sticklight_choice_name(SL_SCROLL), "SCROLLING"));
    assert(SL_NCHOICES == 11 && SL_WHITE == 8);           /* saved values stay valid */

    /* idle: nothing loaded; decks off: a track loaded, nothing playing */
    defaults();
    SlState s = base();
    PICK(s, 0, "off");
    cfg[SLS_IDLE] = SL_GREEN;
    PICK(s, 0, "green");
    cfg[SLS_STOP] = SL_RED;
    PICK(s, 0, "green");                         /* nothing loaded: idle */
    s.loaded[1] = 1;
    PICK(s, 0, "red");                           /* a track on B, stopped: decks off */
    PICK(s, 1, "red");
    cfg[SLS_STOP] = SL_OFF;
    PICK(s, 0, "off");                           /* decks off ignored; not idle either */
    cfg[SLS_STOP] = SL_SCROLL;
    PICK(s, 0, "scrolling");

    /* playing: a steady colour (no beat: the LED controller can't keep time,
     * see README) */
    defaults();
    s = base(); s.playing[0] = 1;
    PICK(s, 0, "blue");
    s.now = 10.25; PICK(s, 0, "blue");

    /* black vs off */
    cfg[SLS_A_PLAY] = SL_BLACK; PICK(s, 0, "off");
    cfg[SLS_A_PLAY] = SL_OFF;   PICK(s, 0, "off");      /* nothing else applies while playing */

    /* deck B as master */
    defaults();
    s = base(); s.playing[1] = 1;
    PICK(s, 1, "red");

    /* loop or slip, over the playing colour */
    defaults(); cfg[SLS_LOOP] = SL_PURPLE;
    s = base(); s.playing[0] = 1; s.loop_or_slip[0] = 1;
    PICK(s, 0, "blue_red");

    /* track end: blink twice a second, over the loop */
    s.left_s[0] = 20; s.now = 10.1; PICK(s, 0, "red");
    s.now = 10.3;                   PICK(s, 0, "off");
    s.loop_or_slip[0] = 0;
    s.left_s[0] = 31; PICK(s, 0, "blue");
    s.left_s[0] = -1; PICK(s, 0, "blue");               /* unknown length */
    s.left_s[0] = 20; s.playing[0] = 0; s.now = 10.1; PICK(s, 0, "off");  /* stopped: no warning */

    /* a loop holds the playhead: no track-end warning (slip above does not) */
    defaults(); cfg[SLS_LOOP] = SL_PURPLE;
    s = base(); s.playing[0] = 1; s.loop_or_slip[0] = s.looping[0] = 1; s.left_s[0] = 20; s.now = 10.3;
    PICK(s, 0, "blue_red");
    cfg[SLS_LOOP] = SL_OFF;
    PICK(s, 0, "blue");

    /* time left: only once the length is known (a track still decoding has
     * only the decoded part), at the current tempo */
    assert(sticklight_left_s(0, 100, 80, 0) < 0);
    assert(sticklight_left_s(1, 0, 0, 0) < 0);
    assert(sticklight_left_s(1, 100, 80, 0) == 20);
    assert(sticklight_left_s(1, 100, 80, 0.25) == 16);

    /* hot cue flash, over everything (even the dark half of the blink) */
    defaults();
    s = base(); s.playing[0] = 1; s.left_s[0] = 20; s.now = 10.3; s.since_hot = 0.05;
    PICK(s, 0, "red_green_blue");
    s.since_hot = 0.2; PICK(s, 0, "off");

    /* master: the deck heard most */
    s = base(); s.playing[0] = s.playing[1] = 1; s.gain[0] = 0.2f; s.gain[1] = 0.9f;
    assert(sticklight_master(&s, 0) == 1);
    s.playing[1] = 0; assert(sticklight_master(&s, 1) == 0);
    s.playing[0] = 0; assert(sticklight_master(&s, 1) == 1);   /* none: the last one */
    /* tie keeps the previous master */
    s = base(); s.playing[0] = s.playing[1] = 1; s.gain[0] = s.gain[1] = 0.5f;
    assert(sticklight_master(&s, 1) == 1);
    assert(sticklight_master(&s, 0) == 0);

    /* the controller sometimes drops a command: the mode goes out three more
     * times, 100 ms apart, after each change (a repeat shows no flicker) */
    {
        char dir[] = "/tmp/sticklight_test.XXXXXX", path[64], buf[32];
        assert(mkdtemp(dir));
        snprintf(path, sizeof path, "%s/mode", dir);
        #define PUT(t) do { FILE *f_ = fopen(path, "w"); fputs((t), f_); fclose(f_); } while (0)
        #define GOT() (memset(buf, 0, sizeof buf), fclose((fread(buf, 1, sizeof buf - 1, fp = fopen(path, "r")), fp)), buf)
        FILE *fp;
        PUT("current: red\n");
        setenv("OD2_LED_DIR", dir, 1);
        sticklight_open();
        sticklight_set_at("blue", 0.0);   assert(!strcmp(GOT(), "blue"));
        PUT("x");                          /* stands for a dropped command */
        sticklight_set_at("blue", 0.05);  assert(!strcmp(GOT(), "x"));
        sticklight_set_at("blue", 0.11);  assert(!strcmp(GOT(), "blue"));   /* repeat 1 */
        PUT("x");
        sticklight_set_at("blue", 0.15);  assert(!strcmp(GOT(), "x"));
        sticklight_set_at("blue", 0.21);  assert(!strcmp(GOT(), "blue"));   /* repeat 2 */
        PUT("x");
        sticklight_set_at("blue", 0.31);  assert(!strcmp(GOT(), "blue"));   /* repeat 3 */
        PUT("x");
        sticklight_set_at("blue", 0.45);  assert(!strcmp(GOT(), "x"));      /* no more */
        sticklight_set_at("blue", 2.5);   assert(!strcmp(GOT(), "x"));
        sticklight_set_at("blue", 10.0);  assert(!strcmp(GOT(), "x"));
        sticklight_set_at("red", 10.05);  assert(!strcmp(GOT(), "red"));    /* a change at once */
        PUT("x");
        sticklight_set_at("red", 10.16);  assert(!strcmp(GOT(), "red"));
        sticklight_set_at("blue", 10.2);  assert(!strcmp(GOT(), "blue"));   /* a new change restarts */
        PUT("x");
        sticklight_set_at("blue", 10.25); assert(!strcmp(GOT(), "x"));
        sticklight_set_at("blue", 10.31); assert(!strcmp(GOT(), "blue"));
        sticklight_set_at("red", 11.0);   /* back to the start mode before close */
        sticklight_close();               assert(!strcmp(GOT(), "red"));    /* the start mode */
        remove(path); rmdir(dir);
    }
    puts("sticklight_test: ok");
    return 0;
}
