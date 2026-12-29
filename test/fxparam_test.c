/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Stick effect settings: the table behind the Effect settings page
 * (src/fxparam.c). No SDL. */
#include "../src/fxparam.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int near(float a, float b) { return fabsf(a - b) < 1e-5f; }

static void value(int type, int row, char *b, size_t n) { fxparam_row_value(type, row, b, n); }

int main(void) {
    int on = 0;

    /* g_fxp has its defaults before fxparam_defaults() (static initialiser) */
    assert(g_fxp[FX_ECHO].max == 100 && g_fxp[FX_ECHO].curve == FXC_LINEAR);
    assert(g_fxp[FX_ECHO].p[0] == 7 && g_fxp[FX_ECHO].p[1] == 10);
    assert(g_fxp[FX_FREEZE].curve == FXC_SWITCH);
    /* saved numbers: 0 to 9 mean what they did, FREEZE is appended */
    assert(FX_OFF == 0 && FX_LPF == 1 && FX_HPF == 2 && FX_ECHO == 3 && FX_REVERB == 4 && FX_ROLL == 5);
    assert(FX_GATE == 6 && FX_CRUSH == 7 && FX_FLANGER == 8 && FX_NOISE == 9 && FX_FREEZE == 11);
    assert(NFX == 12);
    /* 10 stays free */
    assert(!fx_exists(10) && fx_exists(FX_OFF) && !fx_exists(-1) && !fx_exists(NFX));
    assert(fx_step(FX_NOISE, 1) == FX_FREEZE && fx_step(FX_FREEZE, -1) == FX_NOISE);
    assert(fx_step(FX_FREEZE, 1) == FX_OFF && fx_step(FX_OFF, -1) == FX_FREEZE);
    assert(!fxparam_load("fxp__max", 60));

    fxparam_defaults();
    assert(near(fxparam_shape(FX_ECHO, .5f, &on), .5f));
    g_fxp[FX_ECHO].curve = FXC_SOFT;  assert(near(fxparam_shape(FX_ECHO, .5f, &on), .25f));
    g_fxp[FX_ECHO].curve = FXC_HARD;  assert(near(fxparam_shape(FX_ECHO, .5f, &on), .75f));
    g_fxp[FX_ECHO].curve = FXC_LINEAR;
    g_fxp[FX_ECHO].max = 70;          assert(near(fxparam_shape(FX_ECHO, 1.f, &on), .7f));
    assert(near(fxparam_limit(FX_ECHO, .5f), .35f));
    fxparam_defaults();

    /* every curve starts at 0 and ends at the maximum, for every effect */
    for (int t = 1; t < NFX; t++) if (fx_exists(t))
        for (int c = 0; c < NFXCURVE; c++) {
            int s = 0;
            g_fxp[t].curve = c;
            g_fxp[t].max = 40;
            assert(fxparam_shape(t, 0.f, &s) == 0);
            assert(near(fxparam_shape(t, 1.f, &s), .4f));
            assert(near(fxparam_limit(t, 1.f), .4f));
        }
    fxparam_defaults();

    /* SWITCH: 0.45 off, 0.55 on, 0.45 still on, 0.39 off */
    on = 0; g_fxp[FX_FREEZE].curve = FXC_SWITCH;
    assert(fxparam_shape(FX_FREEZE, .45f, &on) == 0);
    assert(near(fxparam_shape(FX_FREEZE, .55f, &on), 1));
    assert(near(fxparam_shape(FX_FREEZE, .45f, &on), 1));
    assert(fxparam_shape(FX_FREEZE, .39f, &on) == 0);
    fxparam_defaults();

    /* the maximum stops at its ends, from a value inside the range */
    int t = FX_NOISE;
    g_fxp[t].max = 100;
    fxparam_row_change(&t, 2, +1); assert(g_fxp[t].max == 100);
    fxparam_row_change(&t, 2, -1); assert(g_fxp[t].max == 95);
    fxparam_row_change(&t, 2, +1); assert(g_fxp[t].max == 100);
    g_fxp[t].max = 10;
    fxparam_row_change(&t, 2, -1); assert(g_fxp[t].max == 10);
    fxparam_row_change(&t, 2, +1); assert(g_fxp[t].max == 15);
    fxparam_defaults();

    /* the choice rows wrap: LEFT from the first choice gives the last */
    t = FX_ECHO;
    g_fxp[FX_ECHO].p[0] = 0;
    fxparam_row_change(&t, 3, -1); assert(g_fxp[FX_ECHO].p[0] == 13);   /* repeats */
    fxparam_row_change(&t, 3, +1); assert(g_fxp[FX_ECHO].p[0] == 0);
    fxparam_row_change(&t, 3, +1); assert(g_fxp[FX_ECHO].p[0] == 1);
    fxparam_defaults();
    t = FX_ECHO;
    fxparam_row_change(&t, 1, -1); assert(g_fxp[FX_ECHO].curve == FXC_SWITCH);  /* curve wraps too */
    fxparam_row_change(&t, 1, +1); assert(g_fxp[FX_ECHO].curve == FXC_LINEAR);
    fxparam_defaults();

    /* load: unknown keys 0; invalid values give the default; own rows an effect
     * does not have return 0 */
    assert(!fxparam_load("fx_au", 3));
    assert(!fxparam_load("fxp_nothing_max", 50));
    assert(!fxparam_load("fxp_lpf_2", 1));
    assert(!fxparam_load("fxp_off_max", 50));
    assert(fxparam_load("fxp_echo_max", 250) && g_fxp[FX_ECHO].max == 100);
    assert(fxparam_load("fxp_echo_max", 73)  && g_fxp[FX_ECHO].max == 100);
    assert(fxparam_load("fxp_echo_max", 70)  && g_fxp[FX_ECHO].max == 70);
    assert(fxparam_load("fxp_echo_curve", 9) && g_fxp[FX_ECHO].curve == FXC_LINEAR);
    assert(fxparam_load("fxp_freeze_curve", 9) && g_fxp[FX_FREEZE].curve == FXC_SWITCH);
    assert(fxparam_load("fxp_gate_2", -1)    && near(fxparam_num(FX_GATE, 1), .5f));
    assert(fxparam_load("fxp_echo_1", 3)     && near(fxparam_num(FX_ECHO, 0), .35f));
    fxparam_defaults();

    /* the numbers behind the rows */
    assert(near(fxparam_num(FX_ECHO, 0), .55f) && near(fxparam_num(FX_ECHO, 1), .75f));
    assert(near(fxparam_num(FX_NOISE, 0), 1.f) && near(fxparam_num(FX_NOISE, 1), 1.f));
    assert(fxparam_rows(FX_NOISE) == 8 && !strcmp(fxparam_row_name(FX_NOISE, 5), "Noise type") && !strcmp(fxparam_row_name(FX_NOISE, 6), "Width"));
    assert(near(fxparam_num(FX_NOISE, 2), 0) && near(fxparam_num(FX_NOISE, 3), 0));   /* WHITE, 0 % */
    assert(fxparam_load("fxp_noise_4", 4) && near(fxparam_num(FX_NOISE, 3), 1) && !fxparam_load("fxp_noise_5", 1) && !fxparam_load("fxp_freeze_4", 1));
    fxparam_defaults();
    assert(!strcmp(fxparam_row_name(FX_NOISE, 4), "Track underneath"));
    assert(near(fxparam_num(FX_FREEZE, 0), 0.f) && near(fxparam_num(FX_FREEZE, 1), 1.f) && near(fxparam_num(FX_FREEZE, 2), .1f));
    assert(near(fxparam_num(FX_GATE, 0), 0.f) && near(fxparam_num(FX_GATE, 1), .5f));
    assert(near(fxparam_num(FX_FLANGER, 0), 8.f) && near(fxparam_num(FX_FLANGER, 1), 1.f));
    assert(near(fxparam_num(FX_LPF, 0), .66f) && near(fxparam_num(FX_HPF, 0), .66f));
    assert(near(fxparam_num(FX_CRUSH, 0), 0.f) && near(fxparam_num(FX_REVERB, 1), .32f));
    assert(near(fxparam_num(FX_ROLL, 1), 0.f));   /* ROLL has one row: no second number */

    /* row 0 walks the 10 effects both ways and never shows OFF */
    t = FX_OFF;
    fxparam_row_change(&t, 0, +1); assert(t == FX_LPF);
    fxparam_row_change(&t, 0, -1); assert(t == FX_FREEZE);
    fxparam_row_change(&t, 0, +1); assert(t == FX_LPF);
    t = FX_LPF;
    for (int i = 0; i < 10; i++) {
        fxparam_row_change(&t, 0, +1);
        assert(t != FX_OFF && fx_exists(t));
    }
    assert(t == FX_LPF);
    for (int i = 0; i < 10; i++) {
        fxparam_row_change(&t, 0, -1);
        assert(t != FX_OFF);
    }
    assert(t == FX_LPF);

    /* every row of every effect: non-empty name and value; LEFT then RIGHT
     * restores the value; the reset row changes nothing */
    fxparam_defaults();
    char a[32], b[32];
    for (t = 1; t < NFX; t++) {
        if (!fx_exists(t)) continue;
        int rows = fxparam_rows(t);
        assert(rows >= 4);
        for (int r = 0; r < rows; r++) {
            assert(fxparam_row_name(t, r)[0]);
            value(t, r, a, sizeof a);
            assert(a[0]);
        }
        assert(!strcmp(fxparam_row_name(t, rows - 1), "Reset this effect"));
        for (int r = 1; r < rows - 1; r++) {     /* at the default, inside the range */
            int u = t;
            value(t, r, a, sizeof a);
            fxparam_row_change(&u, r, -1);
            fxparam_row_change(&u, r, +1);
            value(t, r, b, sizeof b);
            assert(!strcmp(a, b));
        }
        g_fxp[t].max = 60;
        int u = t;
        fxparam_row_change(&u, rows - 1, +1);      /* reset row: nothing */
        assert(g_fxp[t].max == 60);
        fxparam_reset(t);
        assert(g_fxp[t].max == 100);
    }
    fxparam_defaults();

    /* value texts */
    value(FX_ECHO, 2, a, sizeof a);   assert(!strcmp(a, "100 %"));
    value(FX_ECHO, 3, a, sizeof a);   assert(!strcmp(a, "55 %"));
    value(FX_ECHO, 4, a, sizeof a);   assert(!strcmp(a, "75 %"));
    value(FX_ROLL, 3, a, sizeof a);   assert(!strcmp(a, "FROM THE STICK"));
    value(FX_ROLL, 4, a, sizeof a);   assert(!strcmp(a, "PRESS"));   /* the reset row */
    value(FX_FREEZE, 4, a, sizeof a); assert(!strcmp(a, "1 s"));
    value(FX_FREEZE, 5, a, sizeof a); assert(!strcmp(a, "100 ms"));
    assert(!strcmp(fxparam_row_name(FX_FREEZE, 5), "Repeat time"));
    value(FX_GATE, 4, a, sizeof a);   assert(!strcmp(a, "50 %"));
    value(FX_ECHO, 1, a, sizeof a);   assert(!strcmp(a, "LINEAR"));
    value(FX_FREEZE, 1, a, sizeof a); assert(!strcmp(a, "SWITCH"));
    value(FX_ECHO, 0, a, sizeof a);   assert(!strcmp(a, "ECHO"));
    value(FX_ECHO, fxparam_rows(FX_ECHO) - 1, a, sizeof a); assert(a[0]);
    fxparam_defaults();

    /* save to a file, change everything, load the file line by line: g_fxp is back.
     * One step each: a row with three choices would be back after three. */
    for (t = 1; t < NFX; t++) {
        if (!fx_exists(t)) continue;
        int u = t;
        for (int r = 1; r < fxparam_rows(t) - 1; r++) {
            value(t, r, a, sizeof a);      /* at its default */
            if (r == 2) g_fxp[t].max = 45;
            else fxparam_row_change(&u, r, +1);
            value(t, r, b, sizeof b);
            assert(strcmp(a, b));
        }
    }
    FxParam snap[NFX];
    memcpy(snap, g_fxp, sizeof snap);

    FILE *f = tmpfile();
    assert(f);
    fxparam_save(f);
    fxparam_defaults();
    rewind(f);
    char line[128];
    int loaded = 0;
    while (fgets(line, sizeof line, f)) {
        char key[64];
        int v;
        if (sscanf(line, "%63[^ =] = %d", key, &v) == 2) {
            assert(fxparam_load(key, v));
            loaded++;
        }
    }
    fclose(f);
    assert(loaded > 0);
    assert(!memcmp(snap, g_fxp, sizeof snap));
    fxparam_defaults();

    /* an index out of range, loaded for every own row, gives the default */
    FxParam def[NFX];
    memcpy(def, g_fxp, sizeof def);
    f = tmpfile();
    assert(f);
    fxparam_save(f);
    rewind(f);
    int own = 0;
    while (fgets(line, sizeof line, f)) {
        char key[64];
        int v;
        if (sscanf(line, "%63[^ =] = %d", key, &v) != 2) continue;
        size_t len = strlen(key);
        if (strcmp(key + len - 2, "_1") && strcmp(key + len - 2, "_2") && strcmp(key + len - 2, "_3") && strcmp(key + len - 2, "_4")) continue;
        const int bad[] = { -1, 99 };
        for (int k = 0; k < 2; k++) {
            for (t = 1; t < NFX; t++) {
                if (!fx_exists(t)) continue;        /* away from the defaults first */
                int u = t;
                for (int r = 3; r < fxparam_rows(t) - 1; r++) fxparam_row_change(&u, r, +1);
            }
            FxParam before[NFX];
            memcpy(before, g_fxp, sizeof before);
            assert(fxparam_load(key, bad[k]));
            int changed = 0;
            for (t = 1; t < NFX; t++) if (fx_exists(t))
                for (int j = 0; j < 4; j++)
                    if (g_fxp[t].p[j] != before[t].p[j]) {
                        assert(g_fxp[t].p[j] == def[t].p[j]);
                        changed++;
                    }
            assert(changed == 1);
            fxparam_defaults();
        }
        own++;
    }
    fclose(f);
    assert(own == 19);

    /* one list of effect names, also the text of row 0 */
    for (t = 1; t < NFX; t++) {
        if (!fx_exists(t)) continue;
        value(t, 0, a, sizeof a);
        assert(!strcmp(a, FX_NAMES[t]));
    }
    assert(!strcmp(FX_NAMES[FX_OFF], "OFF"));

    /* held LEFT / RIGHT repeats on the maximum and the longer percentage lists:
     * not on Effect, curve, choice rows, Open time / Track underneath, Reset */
    fxparam_defaults();
    for (t = 1; t < NFX; t++) if (fx_exists(t))
        for (int r = 0; r < fxparam_rows(t); r++) {
            int want = r == 2 || (t == FX_ECHO && (r == 3 || r == 4)) || (t == FX_NOISE && (r == 3 || r == 6));
            assert(fxparam_row_repeats(t, r) == want);
        }
    assert(!fxparam_row_repeats(FX_ECHO, -1) && !fxparam_row_repeats(FX_ECHO, 99));

    /* the last row of each effect is Reset */
    for (t = 1; t < NFX; t++) if (fx_exists(t))
        for (int r = 0; r < fxparam_rows(t); r++)
            assert(fxparam_row_is_reset(t, r) == (r == fxparam_rows(t) - 1));

    /* the lines under the page: at least one for each effect, none behind the last;
     * some follow the settings */
    fxparam_defaults();
    for (t = 0; t < NFX; t++) {
        int n = 0;
        while (fxparam_help(t, n)) { assert(fxparam_help(t, n)[0]); n++; }
        assert(n <= FXP_HELP && (n > 0) == (t != FX_OFF && fx_exists(t)));
        assert(!fxparam_help(t, n + 1) && !fxparam_help(t, -1) && !fxparam_help(t, 99));
    }
#define HELP(type, i, text) assert(fxparam_help(type, i) && !strcmp(fxparam_help(type, i), text))
    const char *caught[] = { "0.25", "0.25", "0.25", "0.3", "0.5", "0.7" };   /* by Repeat time */
    for (int i = 0; i < 6; i++) {
        char want[96];
        snprintf(want, sizeof want, "Catches the first %s s after the push. Nothing you play later gets into the drone.", caught[i]);
        g_fxp[FX_FREEZE].p[2] = i;
        HELP(FX_FREEZE, 1, want);
    }
    HELP(FX_ROLL, 2, "Beat length FROM THE STICK: the push picks the slice: 1/2 beat, then 1/4 from 35 %, 1/8 from 60 %, 1/16 from 85 %.");
    HELP(FX_GATE, 1, "Beat length FROM THE STICK: the push picks the speed: 1/2 beat, then 1/4 from 35 %, 1/8 from 60 %, 1/16 from 85 %.");
    for (int i = 1; i < 5; i++) {
        g_fxp[FX_ROLL].p[0] = g_fxp[FX_GATE].p[0] = i;
        HELP(FX_ROLL, 2, "Beat length is fixed: the push only switches the roll on.");
        HELP(FX_GATE, 1, "Beat length is fixed: the push only sets how hard the gate cuts.");
    }
    printf("fxparam_test: passed\n");
    return 0;
}
