/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Stick effect settings (see fxparam.h). One table describes every row of
 * the Effect settings page; the defaults are today's sound. */
#include "fxparam.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

/* a row of an effect: choices with their texts and numbers, or a range of
 * percentages (pct_step != 0: base + i * step, shown as "N %", number N / 100) */
typedef struct {
    const char *name;
    unsigned char n, def;                 /* choices, default choice */
    short pct_base, pct_step;
    const char *const *text;              /* choice texts */
    const float *num;                     /* choice numbers */
} Own;

static const char *const T_RES[]   = { "SOFT", "NORMAL", "SHARP" };
static const float       N_RES[]   = { 1.2f, .66f, .35f };
static const char *const T_RLEN[]  = { "SHORT", "NORMAL", "LONG" };
static const float       N_RLEN[]  = { .70f, .80f, .88f };
static const char *const T_RBRI[]  = { "DARK", "NORMAL", "BRIGHT" };
static const float       N_RBRI[]  = { .60f, .32f, .12f };
static const char *const T_BEAT[]  = { "FROM THE STICK", "1/2 BEAT", "1/4 BEAT", "1/8 BEAT", "1/16 BEAT" };
static const float       N_BEAT[]  = { 0, .5f, .25f, .125f, .0625f };
static const char *const T_CRUSH[] = { "BOTH", "BITS ONLY", "SAMPLE RATE ONLY" };
static const float       N_CRUSH[] = { 0, 1, 2 };
static const char *const T_SWEEP[] = { "2 BEATS", "4 BEATS", "8 BEATS", "16 BEATS" };
static const float       N_SWEEP[] = { 2, 4, 8, 16 };
static const char *const T_FB[]    = { "LOW", "NORMAL", "HIGH" };
static const float       N_FB[]    = { .4f, 1, 1.2f };
static const char *const T_NTYPE[] = { "WHITE", "PURPLE", "BROWN", "PERLIN" };
static const float       N_NTYPE[] = { 0, 1, 2, 3 };
static const char *const T_FFADE[] = { "0.2 s", "1 s", "4 s" };
static const float       N_FFADE[] = { .2f, 1, 4 };
static const char *const T_FREP[]  = { "25 ms", "50 ms", "100 ms", "200 ms", "350 ms", "500 ms" };
static const float       N_FREP[]  = { .025f, .05f, .1f, .2f, .35f, .5f };
static const char *const T_SLEN[]  = { "1/2 BEAT", "1 BEAT", "2 BEATS" };
static const float       N_SLEN[]  = { .5f, 1, 2 };                        /* beats */
static const char *const T_SOUND[] = { "NONE" };      /* the row shows the file's name */
static const float       N_SOUND[] = { 0 };

static const Own R_RES   = { "Resonance",        3, 1,   0,  0, T_RES,   N_RES };
static const Own R_REP   = { "Repeats",         14, 7,  20,  5, NULL,    NULL };
static const Own R_ELOUD = { "Loudness",        16, 10, 25,  5, NULL,    NULL };
static const Own R_RLEN  = { "Length",           3, 1,   0,  0, T_RLEN,  N_RLEN };
static const Own R_RBRI  = { "Brightness",       3, 1,   0,  0, T_RBRI,  N_RBRI };
static const Own R_BEAT  = { "Beat length",      5, 0,   0,  0, T_BEAT,  N_BEAT };
static const Own R_OPEN  = { "Open time",        3, 1,  25, 25, NULL,    NULL };
static const Own R_CRUSH = { "Type",             3, 0,   0,  0, T_CRUSH, N_CRUSH };
static const Own R_SWEEP = { "Sweep",            4, 2,   0,  0, T_SWEEP, N_SWEEP };
static const Own R_FB    = { "Feedback",         3, 1,   0,  0, T_FB,    N_FB };
static const Own R_NLOUD = { "Loudness",         8, 3,  25, 25, NULL,    NULL };
static const Own R_NTYPE = { "Noise type",       4, 0,   0,  0, T_NTYPE, N_NTYPE };
static const Own R_NWIDE = { "Width",            5, 0,   0, 25, NULL,    NULL };
static const Own R_FTRK  = { "Track underneath", 3, 0,   0, 50, NULL,    NULL };
static const Own R_FFADE = { "Fade-out",         3, 1,   0,  0, T_FFADE, N_FFADE };
static const Own R_FREP  = { "Repeat time",      6, 2,   0,  0, T_FREP,  N_FREP };
static const Own R_SLEN  = { "Length",           3, 1,   0,  0, T_SLEN,  N_SLEN };
static const Own R_STRK  = { "Track underneath", 3, 1,   0, 50, NULL,    NULL };
static const Own R_BTRK  = { "Track underneath", 3, 2,   0, 50, NULL,    NULL };
static const Own R_SOUND = { "Sound",            1, 0,   0,  0, T_SOUND, N_SOUND };

/* the own rows of each effect, in page order (contiguous, then NULL) */
static const Own *const OWN[NFX][FXP_OWN] = {
    [FX_LPF]    = { &R_RES },
    [FX_HPF]    = { &R_RES },
    [FX_ECHO]   = { &R_REP, &R_ELOUD },
    [FX_REVERB] = { &R_RLEN, &R_RBRI },
    [FX_ROLL]   = { &R_BEAT },
    [FX_GATE]   = { &R_BEAT, &R_OPEN },
    [FX_CRUSH]  = { &R_CRUSH },
    [FX_FLANGER] = { &R_SWEEP, &R_FB },
    [FX_NOISE]  = { &R_NLOUD, &R_BTRK, &R_NTYPE, &R_NWIDE },
    [FX_FREEZE] = { &R_FTRK, &R_FFADE, &R_FREP },
    [FX_SWELL]  = { &R_SLEN, &R_STRK },
    [FX_OBJECT] = { &R_SOUND, &R_FTRK },
};

const char *FX_NAMES[NFX] = {
    "OFF", "LOW-PASS", "HIGH-PASS", "ECHO", "REVERB", "ROLL", "GATE", "CRUSH", "FLANGER", "NOISE",
    "", "FREEZE", "SWELL", "", "RESPONSE" };
static const char *const KEY[NFX] = {
    "", "lpf", "hpf", "echo", "reverb", "roll", "gate", "crush", "flanger", "noise", "", "freeze",
    "swell", "", "object" };
static const char *const CURVE_TXT[NFXCURVE] = { "LINEAR", "SOFT", "HARD", "SWITCH" };

/* the defaults: today's sound (curve LINEAR, FREEZE SWITCH; maximum 100 %) */
#define FXP_DEFAULTS {                                                              \
    [FX_OFF]     = { FXC_LINEAR, 100, { 0, 0 } },                                  \
    [FX_LPF]     = { FXC_LINEAR, 100, { 1, 0 } },                                  \
    [FX_HPF]     = { FXC_LINEAR, 100, { 1, 0 } },                                  \
    [FX_ECHO]    = { FXC_LINEAR, 100, { 7, 10 } },                                 \
    [FX_REVERB]  = { FXC_LINEAR, 100, { 1, 1 } },                                  \
    [FX_ROLL]    = { FXC_LINEAR, 100, { 0, 0 } },                                  \
    [FX_GATE]    = { FXC_LINEAR, 100, { 0, 1 } },                                  \
    [FX_CRUSH]   = { FXC_LINEAR, 100, { 0, 0 } },                                  \
    [FX_FLANGER] = { FXC_LINEAR, 100, { 2, 1 } },                                  \
    [FX_NOISE]   = { FXC_LINEAR, 100, { 3, 2, 0, 0 } },                            \
    [FX_FREEZE]  = { FXC_SWITCH, 100, { 0, 1, 2 } },                               \
    [FX_SWELL]   = { FXC_LINEAR, 100, { 1, 1 } },                                  \
    [FX_OBJECT]  = { FXC_LINEAR, 100, { 0, 0 } },                                  \
}
static const FxParam FXP_DEF[NFX] = FXP_DEFAULTS;
FxParam g_fxp[NFX] = FXP_DEFAULTS;

int fx_exists(int type) { return type >= 0 && type < NFX && FX_NAMES[type][0]; }
int fx_step(int type, int dir) {
    int t = fx_exists(type) ? type : FX_OFF;
    do t = (t + (dir > 0 ? 1 : NFX - 1)) % NFX; while (!fx_exists(t));
    return t;
}
static int ok(int type) { return fx_exists(type) ? type : FX_OFF; }

static char g_files[FXP_FILES][FXP_NAME];
static int g_nfiles;
static char g_file[FXP_NAME];                        /* chosen; "": none */
static atomic_int g_filekey;                         /* its sound key, 0: none */
static atomic_int g_fstate;
static int g_keys;                                   /* the last file key given */

/* a WAV file in the folder itself: no path, not hidden, no line break (it is
 * saved as a line) */
int fxparam_file_name(const char *s) {
    size_t n = strlen(s);
    if (n < 5 || n >= FXP_NAME || s[0] == '.') return 0;
    for (size_t i = 0; i < n; i++) if ((unsigned char)s[i] < 32 || s[i] == '/') return 0;
#ifdef _WIN32
    if (strchr(s, '\\')) return 0;
#endif
    const char *e = s + n - 4;                       /* .wav in any case */
    return e[0] == '.' && (e[1] | 32) == 'w' && (e[2] | 32) == 'a' && (e[3] | 32) == 'v';
}

/* a new key for the chosen file; the 24 bits of an impulse key's arg */
static void new_key(void) {
    g_keys = g_keys < 0xffffff ? g_keys + 1 : 1;
    atomic_store(&g_fstate, 0);
    atomic_store(&g_filekey, g_keys);
}

/* what plays when nothing is chosen */
static const char *standard(void) {
    for (int i = 0; i < g_nfiles; i++) if (!strcmp(g_files[i], "Spring.wav")) return g_files[i];
    return g_nfiles ? g_files[0] : "";
}

void fxparam_choose(const char *name) {
    if (!name || !fxparam_file_name(name)) name = standard();
    if (!strcmp(name, g_file)) return;
    snprintf(g_file, sizeof g_file, "%s", name);
    if (g_file[0]) new_key();
    else { atomic_store(&g_filekey, 0); atomic_store(&g_fstate, 0); }
}

const char *fxparam_file(void) { return g_file; }
void fxparam_file_touch(void) { if (g_file[0]) new_key(); }
void fxparam_file_state(int state) { atomic_store(&g_fstate, state); }

void fxparam_files(const char *const *names, int n) {
    g_nfiles = 0;
    for (int i = 0; i < n && g_nfiles < FXP_FILES; i++)
        if (fxparam_file_name(names[i])) snprintf(g_files[g_nfiles++], FXP_NAME, "%s", names[i]);
    if (!g_file[0]) fxparam_choose("");
}

static int nown(int type) {
    int n = 0;
    for (int j = 0; j < FXP_OWN; j++) if (OWN[type][j]) n++;
    return n;
}

/* a stored index in range, else the row's default */
static int pidx(const Own *r, int i) { return i >= 0 && i < r->n ? i : r->def; }

static void choice_text(const Own *r, int i, char *b, size_t n) {
    if (r->pct_step) snprintf(b, n, "%d %%", r->pct_base + i * r->pct_step);
    else snprintf(b, n, "%s", r->text[i]);
}

static float choice_num(const Own *r, int i) {
    return r->pct_step ? (r->pct_base + i * r->pct_step) / 100.f : r->num[i];
}

int fxparam_sound_key(void) { return atomic_load(&g_filekey); }
int fxparam_sound_ok(void) { return atomic_load(&g_filekey) && !atomic_load(&g_fstate); }

/* LEFT / RIGHT on the Sound row; from a file that is gone to the last or the first */
static void sound_step(int dir) {
    int cur = dir > 0 ? -1 : g_nfiles;
    for (int i = 0; i < g_nfiles; i++) if (!strcmp(g_file, g_files[i])) cur = i;
    fxparam_choose(g_nfiles ? g_files[(cur + dir + g_nfiles) % g_nfiles] : "");
}

void fxparam_defaults(void) {
    memcpy(g_fxp, FXP_DEF, sizeof g_fxp);
    fxparam_choose("");
}

void fxparam_reset(int type) {
    type = ok(type);
    g_fxp[type] = FXP_DEF[type];
    if (type == FX_OBJECT) fxparam_choose("");
}

/* effect, curve, maximum, own rows, reset */
int fxparam_rows(int type) { return 3 + nown(ok(type)) + 1; }

const char *fxparam_row_name(int type, int row) {
    type = ok(type);
    int own = nown(type);
    if (row == 0) return "Effect";
    if (row == 1) return "Stick curve";
    if (row == 2) return "Maximum strength";
    if (row >= 3 && row < 3 + own) return OWN[type][row - 3]->name;
    if (row == 3 + own) return "Reset this effect";
    return "";
}

void fxparam_row_value(int type, int row, char *b, size_t n) {
    type = ok(type);
    const FxParam *p = &g_fxp[type];
    int own = nown(type);
    if (row == 0) snprintf(b, n, "%s", FX_NAMES[type]);
    else if (row == 1) snprintf(b, n, "%s", CURVE_TXT[p->curve >= 0 && p->curve < NFXCURVE ? p->curve : FXC_LINEAR]);
    else if (row == 2) snprintf(b, n, "%d %%", p->max);
    else if (row >= 3 && row < 3 + own) {
        const Own *r = OWN[type][row - 3];
        if (r == &R_SOUND && g_file[0]) snprintf(b, n, "%.*s", (int)strlen(g_file) - 4, g_file);
        else choice_text(r, pidx(r, p->p[row - 3]), b, n);
    }
    else if (row == 3 + own) snprintf(b, n, "PRESS");
    else if (n) b[0] = 0;
}

/* row 0 walks the effects (never OFF); the maximum stops at 10 and 100, all
 * other rows wrap; the reset row does nothing (the page presses it) */
void fxparam_row_change(int *type, int row, int dir) {
    if (!type) return;
    dir = dir > 0 ? 1 : -1;
    int t = ok(*type);
    int own = nown(t);
    FxParam *p = &g_fxp[t];
    if (row == 0) {
        do t = fx_step(t, dir); while (t == FX_OFF);
        *type = t;
    }
    else if (row == 1) p->curve = (p->curve + dir + NFXCURVE) % NFXCURVE;
    else if (row == 2) {
        p->max += 5 * dir;
        if (p->max < 10) p->max = 10;
        if (p->max > 100) p->max = 100;
    }
    else if (row >= 3 && row < 3 + own) {
        const Own *r = OWN[t][row - 3];
        if (r == &R_SOUND) sound_step(dir);
        else p->p[row - 3] = (pidx(r, p->p[row - 3]) + dir + r->n) % r->n;
    }
}

/* the maximum and the percentage lists longer than three choices */
int fxparam_row_repeats(int type, int row) {
    type = ok(type);
    if (row == 2) return 1;
    if (row < 3 || row >= 3 + nown(type)) return 0;
    const Own *r = OWN[type][row - 3];
    return r->pct_step && r->n > 3;
}

int fxparam_row_is_reset(int type, int row) { return row == fxparam_rows(type) - 1; }

/* what is wrong with the chosen file; a long name is cut here, so that the
 * message behind it stays on the screen */
static const char *file_help(int state) {
    static char b[96];
    int n = (int)strlen(g_file), cut = n > 40;
    if (cut) for (n = 38; n && (g_file[n] & 0xc0) == 0x80; n--) { }   /* not inside a letter */
    snprintf(b, sizeof b, "%.*s%s %s: the track plays unchanged.", n, g_file, cut ? "\xE2\x80\xA6" : "",
             state == 1 ? "not found" : "cannot be read");
    return b;
}

/* the lines under the page of each effect. ROLL, GATE and FREEZE have some that
 * follow their settings: fxparam_help */
static const char *const HELP[NFX][FXP_HELP] = {
    [FX_LPF] = {
        "Takes away the highs: the further you push, the duller the track, until only the bass is left.",
        "The last part of a full push fades to silence. With Maximum strength at 85 % or less it never does.",
        "Resonance: emphasis at the point where the filter cuts. SHARP whistles along as you move the stick, SOFT stays smooth.",
    },
    [FX_HPF] = {
        "Takes away the bass: the further you push, the thinner the track, until only the hiss of the hi-hats is left.",
        "The last part of a full push fades to silence. With Maximum strength at 85 % or less it never does.",
        "Resonance: emphasis at the point where the filter cuts. SHARP whistles along as you move the stick, SOFT stays smooth.",
    },
    [FX_ECHO] = {
        "Repeats the track in time with the beat, bouncing left and right, each repeat darker. They ring out after you let go.",
        "The push picks the spacing, not the loudness: 1/2 beat, then 1/4 from 35 %, 1/8 from 60 %, 1/16 from 85 %.",
        "Repeats: how much of each repeat goes into the next one. 20 % dies away at once, 85 % goes on for many seconds.",
    },
    [FX_REVERB] = {
        "Puts the track in a room: a soft wash behind every sound. It rings out after you let go.",
        "The further you push, the louder the room, and a little longer. The track itself stays almost as loud as before.",
    },
    [FX_ROLL] = {
        "Catches a short slice of the track and repeats it like a stutter. It starts on the next beat division.",
        "The track runs on silently underneath, so it comes back in time when you let go.",
        "Beat length FROM THE STICK: the push picks the slice: 1/2 beat, then 1/4 from 35 %, 1/8 from 60 %, 1/16 from 85 %.",
    },
    [FX_GATE] = {
        "Chops the track on and off in time with the beat. The further you push, the harder the cuts.",
        "Beat length FROM THE STICK: the push picks the speed: 1/2 beat, then 1/4 from 35 %, 1/8 from 60 %, 1/16 from 85 %.",
        "Open time: how much of each step you hear. 25 % gives short, choppy bits, 75 % only small gaps.",
    },
    [FX_CRUSH] = {
        "Makes the track sound like an old computer or a cheap sampler: rough, gritty and distorted.",
        "BITS ONLY adds a gritty noise. SAMPLE RATE ONLY adds harsh, metallic tones. BOTH does the two together.",
    },
    [FX_FLANGER] = {
        "A slow whoosh, like a jet plane passing through the track. The further you push, the deeper and stronger it gets.",
        "Sweep: how long one whoosh takes, up and down again, in beats of the track.",
        "Feedback: HIGH makes the whoosh ring like a metal tube, LOW keeps it soft.",
    },
    [FX_NOISE] = {
        "Lays noise over the track, for build-ups. The further you push, the louder and brighter it gets.",
        "Track underneath: what is left of the track at a full push. At 100 % it stays as it is, at 0 % only the noise is left.",
        "Noise type: WHITE hisses, PURPLE is a thinner hiss, BROWN rumbles deep, PERLIN is a soft, wavering tone that rises.",
        "Width: at 0 % the noise sits in the centre, at 100 % it fills both sides.",
    },
    [FX_FREEZE] = {
        "Holds one short moment of the track as a steady drone for as long as you push. Let go and it fades out.",
        "Catches the first 0.25 s after the push. Nothing you play later gets into the drone.",
        "Track underneath: how much of the track you still hear under the drone at a full push.",
        "Repeat time: how fast the caught moment comes round again. Short times buzz like a tone, long ones sound like a loop.",
        "Stick curve SWITCH suits it best: the drone is either on or off. Other curves let the push set its loudness.",
    },
    [FX_SWELL] = {
        "Every hit swells up like a reverb played backwards and stops dead on the beat.",
        "Length: how long after the hit the swell ends. It lasts 1 s at most; longer lengths are halved.",
        "The first half of the push brings the effect in, the second half fades the track down to Track underneath.",
    },
    [FX_OBJECT] = {
        "Makes the track sound as if it were played inside a room or through an object, using an impulse response or any other recording in mono/stereo WAV format of up to 4 s in length.",
        "Every moment of the track sets off that recording, so the track takes on its echoes, its ringing and its tone.",
        "A stairwell adds bright echoes, a tin can sounds thin and hollow, a spring twangs. Short recordings colour, long ones blur.",
        "Sound folder: where your WAV files are. Press A to choose a folder.",
        "The first half of the push brings the effect in, the second half fades the track down to Track underneath.",
    },
};

const char *fxparam_help(int type, int i) {
    type = ok(type);
    if (type == FX_OBJECT && !fxparam_sound_ok()) {   /* why nothing is heard comes first */
        if (!i) return g_file[0] ? file_help(atomic_load(&g_fstate))
                                 : "No sound: put WAV files into the Sound folder and open this page again.";
        i--;
    }
    if (i < 0 || i >= FXP_HELP) return NULL;
    if (type == FX_ROLL && i == 2 && fxparam_num(type, 0) > 0) return "Beat length is fixed: the push only switches the roll on.";
    if (type == FX_GATE && i == 1 && fxparam_num(type, 0) > 0) return "Beat length is fixed: the push only sets how hard the gate cuts.";
    if (type == FX_FREEZE && i == 1) {        /* the time follows Repeat time: see freeze_catch in fx.c */
        float rep = fxparam_num(FX_FREEZE, 2);
#define CATCHES(s) "Catches the first " s " s after the push. Nothing you play later gets into the drone."
        return rep > .4f ? CATCHES("0.7") : rep > .3f ? CATCHES("0.5") : rep > .15f ? CATCHES("0.3") : HELP[type][i];
#undef CATCHES
    }
    return HELP[type][i];
}

float fxparam_num(int type, int i) {
    type = ok(type);
    if (i < 0 || i >= FXP_OWN || !OWN[type][i]) return 0;
    const Own *r = OWN[type][i];
    return choice_num(r, pidx(r, g_fxp[type].p[i]));
}

static float clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }

float fxparam_shape(int type, float x, int *on) {
    const FxParam *p = &g_fxp[ok(type)];
    float y;
    x = clamp01(x);
    switch (p->curve) {
    case FXC_SOFT:  y = x * x; break;
    case FXC_HARD:  { float c = 1 - x; y = 1 - c * c; } break;
    case FXC_SWITCH: {   /* on above 50 %, off below 40 %: no flutter between */
        int s = on ? *on : 0;
        if (x > .5f) s = 1;
        else if (x < .4f) s = 0;
        if (on) *on = s;
        y = (float)s;
        break;
    }
    default: y = x; break;
    }
    return y * p->max / 100.f;
}

float fxparam_limit(int type, float x) {
    return clamp01(x) * g_fxp[ok(type)].max / 100.f;
}

/* "fxp_<name>_curve", "_max", "_1" to "_4"; 1 when the key was one of this
 * effect's keys (and was stored, valid or defaulted) */
int fxparam_load(const char *key, int v) {
    if (!key || strncmp(key, "fxp_", 4)) return 0;
    const char *s = key + 4;
    const char *u = strchr(s, '_');
    if (!u) return 0;
    int t = 0;
    for (int k = 1; k < NFX && !t; k++)
        if (KEY[k][0] && strlen(KEY[k]) == (size_t)(u - s) && !strncmp(KEY[k], s, u - s)) t = k;
    if (!t) return 0;
    FxParam *p = &g_fxp[t];
    const char *what = u + 1;
    if (!strcmp(what, "curve")) {
        p->curve = v >= 0 && v < NFXCURVE ? v : FXP_DEF[t].curve;
        return 1;
    }
    if (!strcmp(what, "max")) {
        p->max = v >= 10 && v <= 100 && v % 5 == 0 ? v : FXP_DEF[t].max;
        return 1;
    }
    if (what[0] >= '1' && what[0] < '1' + FXP_OWN && !what[1]) {
        int j = what[0] - '1';
        const Own *r = OWN[t][j];
        if (!r) return 0;
        p->p[j] = v >= 0 && v < r->n ? v : r->def;
        return 1;
    }
    return 0;
}

void fxparam_save(FILE *f) {
    if (!f) return;
    for (int t = 1; t < NFX; t++) {
        if (!fx_exists(t)) continue;
        const FxParam *p = &g_fxp[t];
        fprintf(f, "fxp_%s_curve = %d\n", KEY[t], p->curve);
        fprintf(f, "fxp_%s_max = %d\n", KEY[t], p->max);
        for (int j = 0; j < nown(t); j++) fprintf(f, "fxp_%s_%d = %d\n", KEY[t], j + 1, p->p[j]);
        if (t == FX_OBJECT) fprintf(f, "fxp_%s_file = %s\n", KEY[t], g_file);
    }
}
