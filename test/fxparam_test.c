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

/* the Sound row of RESPONSE: the WAV files of the folder, and nothing else */
static void own_files(void) {
    char b[300], want[96];
    int t = FX_OBJECT;
    FILE *f;
    /* no files: no sound, the page says so, and the row stays where it is */
    fxparam_files(NULL, 0);
    fxparam_defaults();
    assert(!strcmp(fxparam_file(), "") && fxparam_sound_key() == 0 && !fxparam_sound_ok());
    fxparam_row_change(&t, 3, +1); fxparam_row_change(&t, 3, -1);
    value(t, 3, b, sizeof b);
    assert(!strcmp(b, "NONE") && !strcmp(fxparam_file(), ""));
    assert(!strcmp(fxparam_help(t, 0), "No sound: put WAV files into the Sound folder and open this page again."));
    assert(!strncmp(fxparam_help(t, 1), "Makes the track sound as if", 27));

    /* files appear and nothing was chosen: the first one is */
    const char *three[] = { "Glocke.wav", "Kuh Stall.WAV", "\xC3\x9C" "ber.wav" };
    static const char *const SHOWN[] = { "Glocke", "Kuh Stall", "\xC3\x9C" "ber" };
    fxparam_files(three, 3);
    int key = fxparam_sound_key();
    assert(!strcmp(fxparam_file(), three[0]) && key > 0 && fxparam_sound_ok());
    assert(!strncmp(fxparam_help(t, 0), "Makes the track sound as if", 27));
    for (int i = 1; i <= 6; i++) {                      /* RIGHT, twice round */
        fxparam_row_change(&t, 3, +1);
        value(t, 3, b, sizeof b);
        assert(!strcmp(b, SHOWN[i % 3]) && !strcmp(fxparam_file(), three[i % 3]));
        assert(fxparam_sound_key() > key);              /* every choice anew */
        key = fxparam_sound_key();
    }
    fxparam_row_change(&t, 3, -1);                      /* LEFT from the first: the last */
    assert(!strcmp(fxparam_file(), three[2]));

    /* a scan that finds the file changed */
    key = fxparam_sound_key();
    fxparam_file_touch();
    assert(fxparam_sound_key() > key && !strcmp(fxparam_file(), three[2]));

    /* a changed list keeps the choice */
    const char *more[] = { "A.wav", "Glocke.wav", "\xC3\x9C" "ber.wav", "z.wav" };
    key = fxparam_sound_key();
    fxparam_files(more, 4);
    value(t, 3, b, sizeof b);
    assert(!strcmp(fxparam_file(), "\xC3\x9C" "ber.wav") && !strcmp(b, "\xC3\x9C" "ber") && fxparam_sound_key() == key);
    fxparam_row_change(&t, 3, +1);
    assert(!strcmp(fxparam_file(), "z.wav"));

    /* a chosen file that is gone is still shown; RIGHT goes to the first file, LEFT to the last */
    fxparam_files(three, 3);
    value(t, 3, b, sizeof b);
    assert(!strcmp(b, "z") && !strcmp(fxparam_file(), "z.wav"));
    fxparam_row_change(&t, 3, +1);
    assert(!strcmp(fxparam_file(), three[0]));
    fxparam_choose("z.wav");
    fxparam_row_change(&t, 3, -1);
    assert(!strcmp(fxparam_file(), three[2]));
    fxparam_choose("z.wav");
    fxparam_files(NULL, 0);
    assert(!strcmp(fxparam_file(), "z.wav"));           /* perhaps the stick is not in */
    fxparam_row_change(&t, 3, -1);
    value(t, 3, b, sizeof b);
    assert(!strcmp(b, "NONE") && !strcmp(fxparam_file(), "") && fxparam_sound_key() == 0);

    /* the standard sound is Spring.wav where there is one */
    const char *with[] = { "Metal Plate.wav", "Spring.wav", "Tin Can.wav" };
    fxparam_files(with, 3);
    assert(!strcmp(fxparam_file(), "Spring.wav"));
    fxparam_row_change(&t, 3, +1);
    key = fxparam_sound_key();
    fxparam_reset(FX_OBJECT);
    assert(!strcmp(fxparam_file(), "Spring.wav") && fxparam_sound_key() == key + 1);
    fxparam_reset(FX_OBJECT);
    assert(fxparam_sound_key() == key + 1);             /* the same one: not read again */
    fxparam_files(NULL, 0);
    fxparam_row_change(&t, 3, +1);

    /* saved by name, after the row's number; loaded in either order */
    fxparam_files(three, 3);
    fxparam_choose("Kuh Stall.WAV");
    f = tmpfile();
    assert(f);
    fxparam_save(f);
    rewind(f);
    char line[400];
    int found = 0;
    while (fgets(line, sizeof line, f))
        if (!strcmp(line, "fxp_object_file = Kuh Stall.WAV\n")) found++;
    fclose(f);
    assert(found == 1);
    fxparam_defaults();
    assert(!strcmp(fxparam_file(), three[0]));
    fxparam_choose("Kuh Stall.WAV");
    fxparam_load("fxp_object_1", 3);                    /* the row has one number */
    assert(!strcmp(fxparam_file(), "Kuh Stall.WAV") && g_fxp[FX_OBJECT].p[0] == 0);

    /* another effect's reset leaves the choice alone; without files a reset drops it */
    fxparam_reset(FX_SWELL);
    assert(!strcmp(fxparam_file(), "Kuh Stall.WAV"));
    fxparam_files(NULL, 0);
    fxparam_reset(FX_OBJECT);
    assert(!strcmp(fxparam_file(), "") && fxparam_sound_key() == 0);
    f = tmpfile();
    assert(f);
    fxparam_save(f);
    rewind(f);
    found = 0;
    while (fgets(line, sizeof line, f))
        if (!strcmp(line, "fxp_object_file = \n")) found++;
    fclose(f);
    assert(found == 1);

    /* names that are no file of the folder */
    static const char *const BAD[] = { "../x.wav", "a/b.wav", ".hidden.wav", "x.mp3", "wav", "a\nb.wav", "" };
    for (int i = 0; i < 7; i++) {
        fxparam_choose(BAD[i]);
        assert(!strcmp(fxparam_file(), "") && fxparam_sound_key() == 0);
    }
    fxparam_files(BAD, 7);
    fxparam_row_change(&t, 3, -1);
    assert(!strcmp(fxparam_file(), ""));               /* none of them is listed */
    fxparam_defaults();

    /* the same rule the scan of the folder goes by */
    assert(fxparam_file_name("x.wav") && fxparam_file_name("\xC3\x9C y.WaV"));
    for (int i = 0; i < 7; i++) assert(!fxparam_file_name(BAD[i]));

    /* 40 names give 32 */
    static char names[40][16];
    const char *ptr[40];
    for (int i = 0; i < 40; i++) { snprintf(names[i], sizeof names[i], "f%02d.wav", i); ptr[i] = names[i]; }
    fxparam_files(ptr, 40);
    fxparam_row_change(&t, 3, -1);
    assert(!strcmp(fxparam_file(), "f31.wav"));
    fxparam_row_change(&t, 3, +1);
    assert(!strcmp(fxparam_file(), "f00.wav"));

    /* a name of 255 bytes, the longest there is */
    char longest[256];
    memset(longest, 'n', 251);
    strcpy(longest + 251, ".wav");
    fxparam_choose(longest);
    assert(!strcmp(fxparam_file(), longest));
    value(FX_OBJECT, 3, b, sizeof b);
    assert(strlen(b) == 251);

    /* the help line under the page says what is wrong with the file */
    fxparam_choose("Glocke.wav");
    const char *never = fxparam_help(FX_OBJECT, 0);     /* what it says with no message */
    assert(!strncmp(never, "Makes the track sound as if", 27) && fxparam_sound_ok());
    assert(!strcmp(fxparam_help(FX_OBJECT, 0), never));
    fxparam_file_state(1);
    assert(!fxparam_sound_ok() && fxparam_sound_key() > 0);     /* still asked for */
    assert(!strcmp(fxparam_help(FX_OBJECT, 0), "Glocke.wav not found: the track plays unchanged."));
    fxparam_file_state(2);
    assert(!strcmp(fxparam_help(FX_OBJECT, 0), "Glocke.wav cannot be read: the track plays unchanged."));
    fxparam_file_state(0);
    assert(!strcmp(fxparam_help(FX_OBJECT, 0), never));
    fxparam_file_state(2);
    fxparam_choose("z.wav");                            /* the state was the old file's */
    assert(!strcmp(fxparam_help(FX_OBJECT, 0), never));
    fxparam_file_state(2);
    fxparam_defaults();                                 /* the first file has none */
    assert(!strcmp(fxparam_help(FX_OBJECT, 0), never));
    /* a long name is cut, not the message behind it; between two letters' bytes */
    memset(longest, 0, sizeof longest);
    for (int i = 0; i < 60; i++) strcat(longest, "\xC3\xA4");
    strcat(longest, ".wav");
    fxparam_choose(longest);
    fxparam_file_state(1);
    snprintf(want, sizeof want, "%.38s\xE2\x80\xA6 not found: the track plays unchanged.", longest);
    assert(!strcmp(fxparam_help(FX_OBJECT, 0), want));
    fxparam_defaults();
    fxparam_files(NULL, 0);
}

int main(void) {
    int on = 0;

    /* g_fxp has its defaults before fxparam_defaults() (static initialiser) */
    assert(g_fxp[FX_ECHO].max == 100 && g_fxp[FX_ECHO].curve == FXC_LINEAR);
    assert(g_fxp[FX_ECHO].p[0] == 7 && g_fxp[FX_ECHO].p[1] == 10);
    assert(g_fxp[FX_FREEZE].curve == FXC_SWITCH);
    /* saved numbers: 0 to 9 mean what they did, the new ones are appended */
    assert(FX_OFF == 0 && FX_LPF == 1 && FX_HPF == 2 && FX_ECHO == 3 && FX_REVERB == 4 && FX_ROLL == 5);
    assert(FX_GATE == 6 && FX_CRUSH == 7 && FX_FLANGER == 8 && FX_NOISE == 9 && FX_FREEZE == 11);
    assert(NFX == 15 && FX_SWELL == 12 && FX_OBJECT == 14);
    /* 10 and 13 stay free */
    assert(!fx_exists(10) && !fx_exists(13) && fx_exists(FX_OFF) && !fx_exists(-1) && !fx_exists(NFX));
    assert(fx_step(FX_NOISE, 1) == FX_FREEZE && fx_step(FX_FREEZE, -1) == FX_NOISE && fx_step(FX_SWELL, 1) == FX_OBJECT);
    assert(fx_step(FX_OBJECT, 1) == FX_OFF && fx_step(FX_OFF, -1) == FX_OBJECT && fx_step(FX_OBJECT, -1) == FX_SWELL);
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

    /* SWELL and RESPONSE: names, rows, defaults, every choice and its number */
    static const struct {
        int type;
        const char *name, *key, *row, *text[4];
        int n, def, trk;                              /* choices; default of each row */
        float num[4];
    } IMP[] = {
        { FX_SWELL,  "SWELL",  "swell",  "Length", { "1/2 BEAT", "1 BEAT", "2 BEATS" },           3, 1, 1, { .5f, 1, 2 } },
        { FX_OBJECT, "RESPONSE", "object", "Sound",  { "NONE" }, 1, 0, 0, { 0 } },
    };
    static const char *const TRK[] = { "0 %", "50 %", "100 %" };
    for (int k = 0; k < 2; k++) {
        int u = IMP[k].type;
        char got[32], key[32];
        assert(!strcmp(FX_NAMES[u], IMP[k].name));
        assert(fxparam_rows(u) == 6);
        assert(g_fxp[u].curve == FXC_LINEAR && g_fxp[u].max == 100);
        assert(!strcmp(fxparam_row_name(u, 3), IMP[k].row));
        assert(!strcmp(fxparam_row_name(u, 4), "Track underneath"));
        value(u, 3, got, sizeof got); assert(!strcmp(got, IMP[k].text[IMP[k].def]));
        value(u, 4, got, sizeof got); assert(!strcmp(got, TRK[IMP[k].trk]));
        assert(near(fxparam_num(u, 0), IMP[k].num[IMP[k].def]));
        assert(near(fxparam_num(u, 1), IMP[k].trk * .5f));
        assert(fxparam_num(u, 2) == 0);
        for (int j = 0; j < 2; j++) {
            int rows = j ? 3 : IMP[k].n, def = j ? IMP[k].trk : IMP[k].def;
            snprintf(key, sizeof key, "fxp_%s_%d", IMP[k].key, j + 1);
            for (int i = 0; i < rows; i++) {
                assert(fxparam_load(key, i));
                value(u, 3 + j, got, sizeof got);
                assert(!strcmp(got, j ? TRK[i] : IMP[k].text[i]));
                assert(near(fxparam_num(u, j), j ? i * .5f : IMP[k].num[i]));
            }
            const int bad[] = { -1, rows };
            for (int i = 0; i < 2; i++) {
                assert(fxparam_load(key, (def + 1) % rows));
                assert(fxparam_load(key, bad[i]) && g_fxp[u].p[j] == def);
            }
        }
        snprintf(key, sizeof key, "fxp_%s_3", IMP[k].key);
        assert(!fxparam_load(key, 0));
        fxparam_reset(u);
        assert(g_fxp[u].p[0] == IMP[k].def && g_fxp[u].p[1] == IMP[k].trk);
    }
    fxparam_defaults();

    /* row 0 walks the 12 effects both ways and never shows OFF */
    t = FX_OFF;
    fxparam_row_change(&t, 0, +1); assert(t == FX_LPF);
    fxparam_row_change(&t, 0, -1); assert(t == FX_OBJECT);
    fxparam_row_change(&t, 0, +1); assert(t == FX_LPF);
    t = FX_LPF;
    for (int i = 0; i < 12; i++) {
        fxparam_row_change(&t, 0, +1);
        assert(t != FX_OFF && fx_exists(t));
    }
    assert(t == FX_LPF);
    for (int i = 0; i < 12; i++) {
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
            assert(strcmp(a, b) || !strcmp(fxparam_row_name(t, r), "Sound"));     /* one file */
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
            assert(changed == (strcmp(key, "fxp_object_1") != 0));     /* the Sound row has one number */
            fxparam_defaults();
        }
        own++;
    }
    fclose(f);
    assert(own == 23);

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

    const char *some[] = { "bell.wav" };
    fxparam_files(some, 1);                             /* with none RESPONSE has a message first */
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
    /* a message about the file comes first, the others move down */
    const char *first = fxparam_help(FX_OBJECT, 0);
    fxparam_choose("bell.wav"); fxparam_file_state(1);
    HELP(FX_OBJECT, 0, "bell.wav not found: the track plays unchanged.");
    HELP(FX_OBJECT, 1, first);
    fxparam_defaults();

    own_files();

    printf("fxparam_test: passed\n");
    return 0;
}
