/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Drawing: the 720x720 two-deck screen and the browser.
 *
 *   0  .. 74   deck A header      title, artist, pills, time, BPM, tempo
 *   76 .. 108  deck A overview    whole track
 *   112.. 262  deck A waveform    scrolling, beat grid, cue, loop
 *   264.. 290  phase meter        beat-in-bar for both, phase offset
 *   292.. 442  deck B waveform
 *   446.. 478  deck B overview
 *   480.. 554  deck B header
 *   558.. 674  mixer              volumes, VU, filters, crossfader
 *   676.. 720  hints              change while SELECT is held
 */
#include "od2.h"
#include "record.h"
#include "cuering.h"
#include "../third_party/stb_truetype.h"
#include "../third_party/stb_image.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

UiState g_ui = { .hc_bank = { -1, -1 } };
static SDL_Texture *g_splash_tex;
static SDL_Renderer *g_splash_renderer;
static int g_splash_w, g_splash_h;

static unsigned char *splash_file(const char *path, int *size) {
    SDL_RWops *rw = SDL_RWFromFile(path, "rb"); if (!rw) return NULL;
    Sint64 n = SDL_RWsize(rw);
    if (n <= 0 || n > 32 * 1024 * 1024) { SDL_RWclose(rw); return NULL; }
    unsigned char *p = malloc((size_t)n);
    if (!p || SDL_RWread(rw, p, 1, (size_t)n) != (size_t)n) { free(p); p = NULL; }
    SDL_RWclose(rw); if (p) *size = (int)n; return p;
}

static void splash_load(SDL_Renderer *r) {
    if (g_splash_renderer == r && g_splash_tex) return;
    if (g_splash_tex) SDL_DestroyTexture(g_splash_tex);
    g_splash_tex = NULL; g_splash_renderer = r; g_splash_w = g_splash_h = 0;
    char base_asset[1024]; const char *base = SDL_GetBasePath();
    if (base) { snprintf(base_asset, sizeof base_asset, "%s../Resources/decks4all-splash.png", base); SDL_free((void *)base); }
    else base_asset[0] = 0;
    const char *paths[] = { "assets/decks4all-splash.png", "decks4all-splash.png", base_asset, NULL };
    unsigned char *pix = NULL; int w = 0, h = 0, n = 0;
    for (int i = 0; paths[i] && !pix; i++) {
        int bytes = 0; unsigned char *file = splash_file(paths[i], &bytes);
        if (file) { pix = stbi_load_from_memory(file, bytes, &w, &h, &n, 4); free(file); }
    }
    if (!pix) return;
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormatFrom(pix, w, h, 32, w * 4, SDL_PIXELFORMAT_RGBA32);
    if (s) {
        g_splash_tex = SDL_CreateTextureFromSurface(r, s);
        SDL_FreeSurface(s);
    }
    stbi_image_free(pix);
    if (g_splash_tex) { g_splash_w = w; g_splash_h = h; SDL_SetTextureBlendMode(g_splash_tex, SDL_BLENDMODE_BLEND); }
}

static int draw_splash(void) {
    if (!g_ui.splash_until || SDL_GetTicks() >= g_ui.splash_until) return 0;
    SDL_SetRenderDrawColor(g_splash_renderer, 0, 0, 0, 255); SDL_RenderClear(g_splash_renderer);
    if (g_splash_tex && g_splash_w > 0 && g_splash_h > 0) {
        float scale = fminf((float)SCREEN_W / g_splash_w, (float)SCREEN_H / g_splash_h);
        int w = (int)(g_splash_w * scale), h = (int)(g_splash_h * scale);
        SDL_Rect d = { (SCREEN_W - w) / 2, (SCREEN_H - h) / 2, w, h };
        SDL_RenderCopy(g_splash_renderer, g_splash_tex, NULL, &d);
    }
    return 1;
}

extern const unsigned char font_semibold[], font_bold[];
extern const size_t font_semibold_len, font_bold_len;

/* ---- palette ----------------------------------------------------------- */
typedef struct { Uint8 r, g, b, a; } Col;
typedef struct {
    Col bg, panel, line, text, dim, faint, deck[2], wlow, wmid, whigh, cue, loop, bar, good, mt, sel, hpf;
    int style;                    /* STYLE_FLAT, STYLE_GLOSS (glass panels, sky), STYLE_BEVEL (3D desktop) */
} Skin;
enum { STYLE_FLAT, STYLE_GLOSS, STYLE_BEVEL };
#define C(r, g, b) { r, g, b, 255 }
#define NPAL 17
static const Skin PAL[NPAL] = {
    /* CLASSIC: the XDJ night look */
    { C(5,6,9), C(14,17,23), C(34,40,51), C(242,244,246), C(139,149,163), C(74,82,96),
      { C(47,143,255), C(255,138,31) }, C(31,99,255), C(255,161,26), C(245,245,245),
      C(255,140,0), C(255,210,63), C(255,59,59), C(60,200,80), C(224,48,48), C(27,42,68), C(0,200,170) },
    /* NEON: club blacklight, magenta / cyan RGB waveform */
    { C(0,0,4), C(10,8,22), C(38,30,70), C(240,244,255), C(150,140,200), C(80,70,120),
      { C(0,225,255), C(255,40,170) }, C(255,0,120), C(0,200,255), C(255,255,255),
      C(255,120,0), C(255,235,0), C(255,30,90), C(0,255,150), C(255,40,90), C(40,20,80), C(120,255,60) },
    /* Waveform bands are always three clearly different hues (low / mid /
     * high): eyes follow hue changes far better than shades of one colour.
     * DAYLIGHT: high-contrast light theme for outdoor gigs */
    { C(232,234,238), C(250,251,252), C(196,202,212), C(16,20,28), C(84,92,108), C(150,158,172),
      { C(0,96,220), C(225,92,0) }, C(10,70,200), C(230,110,0), C(0,140,90),
      C(232,104,0), C(210,150,0), C(214,30,30), C(10,150,60), C(205,30,40), C(200,216,244), C(0,150,130) },
    /* CANDY: plum night, hot pink and lavender decks, pastel waveform */
    { C(24,8,24), C(44,14,42), C(92,40,84), C(255,236,248), C(232,168,214), C(146,86,132),
      { C(255,105,185), C(185,135,255) }, C(255,60,160), C(80,220,230), C(255,240,140),
      C(255,140,205), C(255,214,120), C(255,60,140), C(140,250,200), C(220,60,160), C(92,32,84), C(150,220,255) },
    /* RETRO: warm amber hi-fi, teal second deck, brown chrome */
    { C(20,14,8), C(38,28,16), C(82,62,32), C(255,222,152), C(204,164,96), C(122,92,52),
      { C(255,170,40), C(80,200,180) }, C(40,160,150), C(255,170,40), C(255,245,225),
      C(255,120,40), C(240,220,90), C(230,70,40), C(150,210,90), C(210,70,40), C(72,52,26), C(80,200,180) },
    /* BOOTH: club-player look -- black chrome, 3-band blue / amber / white waveform */
    { C(0,0,0), C(18,18,20), C(52,52,56), C(255,255,255), C(172,172,178), C(92,92,98),
      { C(40,130,255), C(255,150,0) }, C(0,96,255), C(255,166,0), C(255,255,255),
      C(255,140,0), C(255,205,0), C(255,0,0), C(0,220,90), C(255,60,60), C(44,44,50), C(0,200,255) },
    /* SAKURA: light blush theme, plum text, hot pink / violet decks, raspberry-pink-lilac waveform */
    { C(250,240,244), C(255,250,252), C(236,204,220), C(52,18,40), C(128,84,108), C(196,156,178),
      { C(226,46,134), C(132,84,214) }, C(170,20,100), C(60,160,70), C(60,140,230),
      C(236,96,40), C(204,136,0), C(214,28,92), C(18,150,92), C(206,36,112), C(250,212,230), C(0,140,150) },
    /* SKY GLASS: the mid-2000s "Frutiger Aero" look -- sky gradient, glossy
     * glass panels, aqua and grass-green decks, water-blue waveform */
    { C(150,206,240), C(228,243,252), C(150,196,226), C(8,36,70), C(46,92,136), C(110,150,186),
      { C(0,122,216), C(52,164,38) }, C(0,70,190), C(60,170,30), C(240,130,0),
      C(255,140,0), C(240,180,0), C(220,40,40), C(30,150,40), C(214,40,60), C(176,224,250), C(0,150,170),
      STYLE_GLOSS },
    /* DESKTOP 95: 90s desktop -- teal desk, raised grey panels, navy and
     * maroon decks, navy / yellow / white waveform */
    { C(0,128,128), C(192,192,192), C(128,128,128), C(0,0,0), C(64,64,64), C(112,112,112),
      { C(0,0,160), C(128,0,0) }, C(0,0,128), C(255,255,0), C(255,255,255),
      C(255,128,0), C(128,128,0), C(255,0,0), C(0,128,0), C(160,0,0), C(255,255,255), C(0,96,96),
      STYLE_BEVEL },
    /* ---- added with the skin / palette split (the nine above keep their
     * places: a 1.1 "skin = n" setting maps straight onto them) ---- */
    /* DESKTOP 95 PLUM: plum desk, mauve-grey windows, purple and teal decks */
    { C(72,30,80), C(204,188,200), C(140,120,136), C(0,0,0), C(70,48,66), C(124,104,120),
      { C(112,0,112), C(0,110,110) }, C(255,110,210), C(110,230,255), C(255,255,255),
      C(255,128,0), C(150,120,0), C(230,0,0), C(0,128,0), C(170,0,40), C(240,228,240), C(110,0,110),
      STYLE_BEVEL },
    /* DESKTOP 95 SLATE: blue-grey desk, cool grey windows, blue and rust decks */
    { C(46,62,80), C(180,188,198), C(112,120,136), C(0,0,0), C(52,60,72), C(104,112,128),
      { C(0,64,170), C(176,64,0) }, C(70,150,255), C(255,170,30), C(240,240,240),
      C(255,128,0), C(140,140,0), C(220,0,0), C(0,128,0), C(170,0,0), C(236,240,246), C(0,96,112),
      STYLE_BEVEL },
    /* DESKTOP 95 NEON: dark windows on a black-violet desk, NEON's colours */
    { C(8,0,26), C(38,30,64), C(90,70,140), C(240,244,255), C(170,160,220), C(100,90,150),
      { C(0,225,255), C(255,40,170) }, C(255,0,120), C(0,200,255), C(255,255,255),
      C(255,120,0), C(255,235,0), C(255,30,90), C(0,255,150), C(255,40,90), C(70,40,130), C(120,255,60),
      STYLE_BEVEL },
    /* DESKTOP 95 CANDY: plum desk, bubblegum windows, CANDY's waveform */
    { C(64,16,64), C(255,214,236), C(214,150,190), C(60,10,50), C(130,60,110), C(190,130,170),
      { C(220,40,140), C(120,80,220) }, C(255,60,160), C(80,220,230), C(255,240,140),
      C(255,120,40), C(200,140,0), C(230,30,110), C(20,150,100), C(210,30,130), C(255,190,225), C(0,140,170),
      STYLE_BEVEL },
    /* FRUTIGER AERO OCEAN: shallow-water aqua, deep blue and teal decks, coral highs */
    { C(110,198,224), C(214,238,248), C(120,180,214), C(4,30,60), C(36,80,120), C(96,136,172),
      { C(0,96,200), C(0,150,140) }, C(0,60,170), C(0,140,110), C(240,100,50),
      C(255,140,0), C(230,170,0), C(220,40,40), C(20,150,60), C(214,40,60), C(166,222,244), C(0,120,160),
      STYLE_GLOSS },
    /* FRUTIGER AERO MEADOW: spring green and sky, grass and sky-blue decks */
    { C(164,216,150), C(236,248,228), C(156,198,146), C(14,46,14), C(56,96,48), C(116,156,106),
      { C(40,140,20), C(0,116,200) }, C(0,70,180), C(220,100,0), C(170,20,120),
      C(255,140,0), C(200,160,0), C(210,40,40), C(20,140,30), C(200,40,50), C(200,240,180), C(0,140,120),
      STYLE_GLOSS },
    /* FRUTIGER AERO NEON NIGHT: dark glass over a violet night, NEON's colours */
    { C(18,8,48), C(46,32,96), C(92,72,164), C(240,244,255), C(176,166,226), C(104,94,156),
      { C(0,225,255), C(255,40,170) }, C(255,0,120), C(0,200,255), C(255,255,255),
      C(255,120,0), C(255,235,0), C(255,30,90), C(0,255,150), C(255,40,90), C(84,44,156), C(120,255,60),
      STYLE_GLOSS },
    /* FRUTIGER AERO CANDY BUBBLE: bubblegum sky, pink glass, raspberry / aqua / violet waveform */
    { C(255,176,218), C(255,234,246), C(240,170,210), C(70,10,60), C(140,60,120), C(196,136,176),
      { C(226,40,150), C(140,80,230) }, C(200,0,120), C(0,140,180), C(120,60,220),
      C(255,120,0), C(214,150,0), C(220,30,90), C(20,150,100), C(210,30,120), C(255,204,234), C(0,140,170),
      STYLE_GLOSS },
};
static const char *PAL_NAMES[NPAL] = { "CLASSIC", "NEON", "DAYLIGHT", "CANDY", "RETRO", "BOOTH", "SAKURA", "SKY", "TEAL",
                                       "PLUM", "SLATE", "NEON", "CANDY", "OCEAN", "MEADOW", "NEON NIGHT", "CANDY BUBBLE" };
/* each skin's palettes, in Settings order (-1 ends a list) */
static const int SKIN_PAL[NSKINS][8] = {
    { 0, 1, 2, 3, 4, 5, 6, -1 },          /* REGULAR: the flat ones */
    { 8, 9, 10, 11, 12, -1 },             /* DESKTOP 95 */
    { 7, 13, 14, 15, 16, -1 },            /* FRUTIGER AERO */
};
const char *SKIN_NAMES[NSKINS] = { "REGULAR", "DESKTOP 95", "FRUTIGER AERO" };
/* waveform colour sets, chosen apart from the palette: always three
 * clearly different hues for low / mid / high. MATCH = the palette's own. */
typedef struct { const char *name; Col low, mid, high; } WaveSet;
static const WaveSet WAVES[NWAVESETS] = {
    { "MATCH THE COLOURS", C(0,0,0), C(0,0,0), C(0,0,0) },
    { "BLUE / AMBER / WHITE", C(0,96,255), C(255,166,0), C(255,255,255) },
    { "NEON", C(255,0,120), C(0,200,255), C(255,255,255) },
    { "CANDY", C(255,60,160), C(80,220,230), C(255,240,140) },
    { "RGB", C(255,40,40), C(40,220,60), C(60,140,255) },
    { "OCEAN", C(0,80,220), C(0,200,170), C(255,140,60) },
    { "SUNSET", C(150,50,230), C(255,90,40), C(255,220,60) },
    { "FIRE & ICE", C(235,30,40), C(255,255,255), C(0,190,255) },
};
#undef C
int ui_palette_count(int skin) {
    int n = 0;
    if (skin < 0 || skin >= NSKINS) return 1;
    while (n < 8 && SKIN_PAL[skin][n] >= 0) n++;
    return n;
}
const char *ui_palette_name(int skin, int p) {
    if (skin < 0 || skin >= NSKINS || p < 0 || p >= ui_palette_count(skin)) return "";
    return PAL_NAMES[SKIN_PAL[skin][p]];
}
const char *ui_wave_name(int w) { return w >= 0 && w < NWAVESETS ? WAVES[w].name : ""; }
/* 1.1's single "skin = n" <-> skin + palette */
void ui_legacy_skin(int old, int *skin, int *pal) {
    if (old == 7) { *skin = 2; *pal = 0; }
    else if (old == 8) { *skin = 1; *pal = 0; }
    else { *skin = 0; *pal = old >= 0 && old <= 6 ? old : 0; }
}
int ui_legacy_index(int skin, int pal) {
    if (skin < 0 || skin >= NSKINS || pal < 0 || pal >= ui_palette_count(skin)) return 0;
    int k = SKIN_PAL[skin][pal];
    return k <= 8 ? k : -1;
}
/* switching skin keeps a palette of the same first word (NEON -> NEON NIGHT, CANDY -> CANDY BUBBLE) */
int ui_palette_follow(int from_skin, int from_pal, int to_skin) {
    const char *a = ui_palette_name(from_skin, from_pal);
    size_t la = strcspn(a, " ");
    for (int p = 0; p < ui_palette_count(to_skin); p++) {
        const char *b = ui_palette_name(to_skin, p);
        if (strcspn(b, " ") == la && la && !strncmp(a, b, la)) return p;
    }
    return 0;
}
static Col BG, PANEL, LINE, TEXT, DIM, FAINT, DECKC[2], W_LOW, W_MID, W_HIGH, CUEC, LOOPC, BARC, GOOD, MTC, SELC, HPFC;
static int STYLE;
static int g_skin = -1, g_skin_gen;

static float lum(Col c) { return (0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b) / 255.f; }
static Col mixc(Col a, Col b, float t);
static const Col WHITE_, BLACK_;
/* a waveform set's colour made readable on this palette's background:
 * on a light one a white band turns into the text colour and bright bands
 * get darker; on a dark one very dark bands get lighter */
static Col wave_fit(Col c) {
    float bl = lum(BG);
    int mx = c.r > c.g ? (c.r > c.b ? c.r : c.b) : (c.g > c.b ? c.g : c.b);
    int mn = c.r < c.g ? (c.r < c.b ? c.r : c.b) : (c.g < c.b ? c.g : c.b);
    if (bl > 0.55f) {
        if (mx - mn < 48 && lum(c) > 0.8f) return TEXT;
        float l = lum(c);
        if (l > 0.55f && mx > mn) {                   /* full saturation first (pastels stay clean, not muddy), then darker */
            float k = (float)mx / (mx - mn);
            Col o = { (Uint8)((c.r - mn) * k), (Uint8)((c.g - mn) * k), (Uint8)((c.b - mn) * k), 255 };
            c = o; l = lum(c);
        }
        if (l > 0.5f) { float f = 0.5f / l; c.r = (Uint8)(c.r * f); c.g = (Uint8)(c.g * f); c.b = (Uint8)(c.b * f); }
    } else if (bl < 0.3f) {
        for (int i = 0; i < 8 && lum(c) < 0.2f; i++) c = mixc(c, WHITE_, 0.2f);
    }
    return c;
}

/* g_set.skin / palette / wave -> the colours (clamped, written back) */
void ui_apply_look(void) {
    if (g_set.skin < 0 || g_set.skin >= NSKINS) g_set.skin = 0;
    if (g_set.palette < 0 || g_set.palette >= ui_palette_count(g_set.skin)) g_set.palette = 0;
    if (g_set.wave < 0 || g_set.wave >= NWAVESETS) g_set.wave = 0;
    int k = (g_set.skin * 16 + g_set.palette) * 16 + g_set.wave;
    if (k == g_skin) return;
    const Skin *s = &PAL[SKIN_PAL[g_set.skin][g_set.palette]];
    BG = s->bg; PANEL = s->panel; LINE = s->line; TEXT = s->text; DIM = s->dim; FAINT = s->faint;
    DECKC[0] = s->deck[0]; DECKC[1] = s->deck[1]; W_LOW = s->wlow; W_MID = s->wmid; W_HIGH = s->whigh;
    CUEC = s->cue; LOOPC = s->loop; BARC = s->bar; GOOD = s->good; MTC = s->mt; SELC = s->sel; HPFC = s->hpf;
    STYLE = s->style;
    if (g_set.wave > 0) {
        const WaveSet *w = &WAVES[g_set.wave];
        W_LOW = wave_fit(w->low); W_MID = wave_fit(w->mid); W_HIGH = wave_fit(w->high);
    }
    g_skin = k; g_skin_gen++;
}
static double g_disp[2];               /* smoothed display position, seconds */
/* hot cue colours, the same in every skin so a cue is always "the green one" */
static const Col HCC[NHOTCUES] = { { 60, 210, 90, 255 }, { 235, 60, 60, 255 }, { 40, 190, 235, 255 }, { 240, 200, 40, 255 },
                                   { 170, 90, 240, 255 }, { 255, 140, 30, 255 }, { 255, 90, 180, 255 }, { 70, 110, 255, 255 } };
static const Col HC_INK = { 0, 0, 0, 255 };
static inline Uint32 argb(Col c) { return 0xFF000000u | (Uint32)c.r << 16 | (Uint32)c.g << 8 | c.b; }

static SDL_Renderer *R;
static int screen_index;
void ui_screen(int screen) { screen_index=screen; }
static int mixer_visible(void) {
    return g_set.dual ? !(g_set.placement & (1<<screen_index)) : !g_set.hide_mixer || g_ui.mixmode;   /* mixer mode shows it */
}
static void col(Col c) { SDL_SetRenderDrawColor(R, c.r, c.g, c.b, c.a); }
static void cola(Col c, Uint8 a) { SDL_SetRenderDrawColor(R, c.r, c.g, c.b, a); }
static void fill(int x, int y, int w, int h) { SDL_Rect r = { x, y, w, h }; SDL_RenderFillRect(R, &r); }
static void frame(int x, int y, int w, int h) { SDL_Rect r = { x, y, w, h }; SDL_RenderDrawRect(R, &r); }
static void vline(int x, int y0, int y1) { SDL_RenderDrawLine(R, x, y0, x, y1); }

static void tri(float x0, float y0, float x1, float y1, float x2, float y2, Col c) {
    SDL_Vertex v[3] = {
        { { x0, y0 }, { c.r, c.g, c.b, c.a }, { 0, 0 } },
        { { x1, y1 }, { c.r, c.g, c.b, c.a }, { 0, 0 } },
        { { x2, y2 }, { c.r, c.g, c.b, c.a }, { 0, 0 } },
    };
    SDL_RenderGeometry(R, NULL, v, 3, NULL, 0);
}

/* ---- skin styles: panels, selection bars, backgrounds ---------------------
 * Flat skins fill; SKY GLASS draws glass (a vertical gradient with a shine on
 * the upper half); DESKTOP 95 draws raised / sunken 3D bevels. Everything is
 * a handful of rectangles or one 4-vertex gradient: no textures, no cost. */
static Col mixc(Col a, Col b, float t) {
    Col c = { (Uint8)(a.r + (b.r - a.r) * t), (Uint8)(a.g + (b.g - a.g) * t), (Uint8)(a.b + (b.b - a.b) * t), (Uint8)(a.a + (b.a - a.a) * t) };
    return c;
}
static void grad(int x, int y, int w, int h, Col top, Col bot) {
    if (w <= 0 || h <= 0) return;
    SDL_Vertex v[4] = {
        { { (float)x, (float)y }, { top.r, top.g, top.b, top.a }, { 0, 0 } },
        { { (float)(x + w), (float)y }, { top.r, top.g, top.b, top.a }, { 0, 0 } },
        { { (float)(x + w), (float)(y + h) }, { bot.r, bot.g, bot.b, bot.a }, { 0, 0 } },
        { { (float)x, (float)(y + h) }, { bot.r, bot.g, bot.b, bot.a }, { 0, 0 } },
    };
    static const int idx[6] = { 0, 1, 2, 0, 2, 3 };
    SDL_RenderGeometry(R, NULL, v, 4, idx, 6);
}
static const Col WHITE_ = { 255, 255, 255, 255 }, BLACK_ = { 0, 0, 0, 255 }, GREY_ = { 128, 128, 128, 255 };
static void bevel(int x, int y, int w, int h, int raised) {
    Col hi = raised ? WHITE_ : GREY_, lo = raised ? GREY_ : WHITE_;
    col(hi); fill(x, y, w, 1); fill(x, y, 1, h);
    col(lo); fill(x, y + h - 1, w, 1); fill(x + w - 1, y, 1, h);
    if (raised && h > 6 && w > 6) { col(BLACK_); fill(x + 1, y + h - 1, w - 1, 1); fill(x + w - 1, y + 1, 1, h - 1); col(GREY_); fill(x + 1, y + h - 2, w - 2, 1); fill(x + w - 2, y + 1, 1, h - 2); }
}
static void glass(int x, int y, int w, int h, Col base) {
    int dark = lum(base) < 0.3f;                                    /* dark glass (NEON NIGHT): a dimmer shine keeps light text readable */
    Col top = mixc(base, WHITE_, dark ? 0.16f : 0.55f), bot = base;
    grad(x, y, w, h, top, bot);
    Col s0 = { 255, 255, 255, dark ? 44 : 120 }, s1 = { 255, 255, 255, dark ? 6 : 25 };
    grad(x, y, w, h / 2, s0, s1);                                   /* the shine */
    cola(WHITE_, dark ? 110 : 200); fill(x, y, w, 1);
    Col edge = mixc(base, BLACK_, 0.25f); col(edge); fill(x, y + h - 1, w, 1);
}
/* a panel area */
static void surface(int x, int y, int w, int h) {
    if (STYLE == STYLE_GLOSS && h > 3) glass(x, y, w, h, PANEL);
    else if (STYLE == STYLE_BEVEL && h > 3) { col(PANEL); fill(x, y, w, h); bevel(x, y, w, h, 1); }
    else { col(PANEL); fill(x, y, w, h); }
}
/* the highlighted row */
static void selbar(int x, int y, int w, int h) {
    if (STYLE == STYLE_GLOSS) glass(x, y, w, h, SELC);
    else if (STYLE == STYLE_BEVEL) { col(SELC); fill(x, y, w, h); bevel(x, y, w, h, 0); }
    else { col(SELC); fill(x, y, w, h); }
}
/* A two-tone capsule pill (FRUTIGER AERO backdrop): one half in colour c,
 * the other white, a glossy shine along its upper side. Each half is one
 * closed triangle fan (16 vertices); a pill is 4 fans (2 halves + shine),
 * so the 7 pills are 28 tiny geometry calls -- nothing on the GPU. */
static void capsule_half(float cx, float cy, float dx, float dy, float h, float r, int end, Col c) {
    /* end -1: the half towards -d, +1: towards +d. n is d turned 90 degrees. */
    float nx = -dy, ny = dx, ex = cx + end * dx * h, ey = cy + end * dy * h;
    SDL_Vertex v[17]; int idx[45], nv = 0, ni = 0;
    SDL_Color cc = { c.r, c.g, c.b, c.a };
    v[nv++] = (SDL_Vertex){ { (cx + ex) / 2, (cy + ey) / 2 }, cc, { 0, 0 } };      /* fan centre */
    v[nv++] = (SDL_Vertex){ { cx + nx * r * end, cy + ny * r * end }, cc, { 0, 0 } };
    for (int i = 0; i <= 12; i++) {                     /* the round end, from +n*end through d*end to -n*end */
        float t = (float)(i * M_PI / 12), cs = cosf(t), sn = sinf(t);
        v[nv++] = (SDL_Vertex){ { ex + r * (end * nx * cs + end * dx * sn), ey + r * (end * ny * cs + end * dy * sn) }, cc, { 0, 0 } };
    }
    v[nv++] = (SDL_Vertex){ { cx - nx * r * end, cy - ny * r * end }, cc, { 0, 0 } };
    for (int i = 1; i < nv - 1; i++) { idx[ni++] = 0; idx[ni++] = i; idx[ni++] = i + 1; }
    idx[ni++] = 0; idx[ni++] = nv - 1; idx[ni++] = 1;  /* close the fan along the middle line */
    SDL_RenderGeometry(R, NULL, v, nv, idx, ni);
}
static void capsule(float cx, float cy, float len, float r, float ang, Col c, int dark) {
    float dx = cosf(ang), dy = sinf(ang), h = len / 2 - r;
    Col a = c; a.a = dark ? 95 : 115;                   /* soft: it is a backdrop, text sits on top */
    Col w = WHITE_; w.a = dark ? 55 : 140;
    capsule_half(cx, cy, dx, dy, h, r, -1, a);
    capsule_half(cx, cy, dx, dy, h, r, +1, w);
    /* shine: a thin pill on the upper side (the side whose normal points up on screen) */
    float nx = -dy, ny = dx; if (ny > 0) { nx = -nx; ny = -ny; }
    Col s = WHITE_; s.a = dark ? 45 : 110;
    float sr = r * 0.22f, off = r * 0.5f;
    capsule_half(cx + nx * off, cy + ny * off, dx, dy, h * 0.8f, sr, -1, s);
    capsule_half(cx + nx * off, cy + ny * off, dx, dy, h * 0.8f, sr, +1, s);
}

/* ---- backgrounds (FRUTIGER AERO: Settings > Background) -----------------
 * GRADIENT, BUBBLES, PILLS, BEACH, UNDERWATER, SMILEY. Every scene is
 * vector shapes in code (no image files), painted ONCE into a texture the
 * size of the screen when the look or the screen changes; after that a
 * frame costs one opaque copy, however detailed the scene. If the GPU has
 * no render targets the scene is painted straight every frame (still cheap).
 * Nothing moves on purpose: a still screen lets the app idle down to 4 fps.
 *
 * Add a scene: a BACKDROP_ name (od2.h, before NBACKDROPS), its label in
 * BACKDROP_NAMES (settings.c), a scene_*() below, a case in backdrop_paint().
 * Draw in screen coordinates: X(f) / Y(f) for 0..1 of the width / height,
 * U for sizes (1 at 720 lines) so shapes stay round on wide screens.
 * The helpers, all one SDL_RenderGeometry call each:
 *   fan(cx, cy, pts, n, c0, c1)   any convex shape: centre colour c0, edge c1
 *                                 (an off-centre c0 = a cheap 3D sphere look)
 *   ball(cx, cy, rx, ry, hx, hy, c0, c1)   a shaded ellipse, light at hx, hy
 *   blob(x0, y0, x1, y1, r, c0, c1)        a shaded capsule (fingers, pills)
 *   ribbon(path, widths, n, c0, c1)        a strip along a path (trunks,
 *                                          leaves, seaweed, smiles), c0 -> c1
 * BEACH, UNDERWATER and SMILEY are fixed-colour scenes built from the
 * "Aero kit" further down (glow, sun, flare, sparkle, aero_bubble, cloud,
 * hill, fish ...); a veil of the palette's background goes on top (tint())
 * so the palette's text stays readable. */
#define X(f) ((float)(f) * SCREEN_W)
#define Y(f) ((float)(f) * SCREEN_H)
#define U ((float)SCREEN_H / 720.f)
#define MAXPTS 96
typedef struct { float x, y; } P2;
static SDL_Color scol(Col c) { SDL_Color o = { c.r, c.g, c.b, c.a }; return o; }
static Col rgba(int r, int g, int b, int a) { Col c = { (Uint8)r, (Uint8)g, (Uint8)b, (Uint8)a }; return c; }
static void fan(float cx, float cy, const P2 *p, int n, Col c0, Col c1) {
    SDL_Vertex v[MAXPTS + 1]; int idx[MAXPTS * 3], ni = 0;
    if (n > MAXPTS) n = MAXPTS;
    v[0] = (SDL_Vertex){ { cx, cy }, scol(c0), { 0, 0 } };
    for (int i = 0; i < n; i++) v[i + 1] = (SDL_Vertex){ { p[i].x, p[i].y }, scol(c1), { 0, 0 } };
    for (int i = 0; i < n; i++) { idx[ni++] = 0; idx[ni++] = 1 + i; idx[ni++] = 1 + (i + 1) % n; }
    SDL_RenderGeometry(R, NULL, v, n + 1, idx, ni);
}
static int ellipse_pts(P2 *p, float cx, float cy, float rx, float ry, float rot, int n) {
    float cr = cosf(rot), sr = sinf(rot);
    for (int i = 0; i < n; i++) {
        float a = (float)(i * 2 * M_PI / n), x = rx * cosf(a), y = ry * sinf(a);
        p[i].x = cx + x * cr - y * sr; p[i].y = cy + x * sr + y * cr;
    }
    return n;
}
static void ball(float cx, float cy, float rx, float ry, float hx, float hy, Col c0, Col c1) {
    P2 p[48]; ellipse_pts(p, cx, cy, rx, ry, 0, 48);
    fan(cx + hx * rx, cy + hy * ry, p, 48, c0, c1);
}
static void rball(float cx, float cy, float rx, float ry, float rot, Col c0, Col c1) {   /* turned, lit in the middle */
    P2 p[40]; ellipse_pts(p, cx, cy, rx, ry, rot, 40); fan(cx, cy, p, 40, c0, c1);
}
/* the outline of a capsule from (x0, y0) to (x1, y1), radius r */
static int capsule_pts(P2 *p, float x0, float y0, float x1, float y1, float r, int seg) {
    float dx = x1 - x0, dy = y1 - y0, L = sqrtf(dx * dx + dy * dy);
    if (L < 1e-3f) { dx = 1; dy = 0; } else { dx /= L; dy /= L; }
    float nx = -dy, ny = dx; int k = 0;
    for (int i = 0; i <= seg; i++) { float t = (float)(i * M_PI / seg), c = cosf(t), sn = sinf(t); p[k].x = x1 + r * (nx * c + dx * sn); p[k].y = y1 + r * (ny * c + dy * sn); k++; }
    for (int i = 0; i <= seg; i++) { float t = (float)(i * M_PI / seg), c = cosf(t), sn = sinf(t); p[k].x = x0 - r * (nx * c + dx * sn); p[k].y = y0 - r * (ny * c + dy * sn); k++; }
    return k;
}
static void blob(float x0, float y0, float x1, float y1, float r, Col c0, Col c1) {
    P2 p[34]; int n = capsule_pts(p, x0, y0, x1, y1, r, 16);
    fan((x0 + x1) / 2 - r * 0.25f, (y0 + y1) / 2 - r * 0.35f, p, n, c0, c1);   /* lit from the top left */
}
static void ribbon(const P2 *pt, const float *w, int n, Col c0, Col c1) {
    SDL_Vertex v[2 * MAXPTS]; int idx[6 * MAXPTS], ni = 0;
    if (n > MAXPTS) n = MAXPTS;
    for (int i = 0; i < n; i++) {
        int a = i ? i - 1 : i, b = i < n - 1 ? i + 1 : i;
        float dx = pt[b].x - pt[a].x, dy = pt[b].y - pt[a].y, L = sqrtf(dx * dx + dy * dy);
        if (L < 1e-4f) L = 1;
        float nx = -dy / L * w[i] / 2, ny = dx / L * w[i] / 2;
        SDL_Color c = scol(mixc(c0, c1, n > 1 ? (float)i / (n - 1) : 0));
        v[2 * i]     = (SDL_Vertex){ { pt[i].x + nx, pt[i].y + ny }, c, { 0, 0 } };
        v[2 * i + 1] = (SDL_Vertex){ { pt[i].x - nx, pt[i].y - ny }, c, { 0, 0 } };
        if (i) { int q = 2 * (i - 1); idx[ni++] = q; idx[ni++] = q + 1; idx[ni++] = q + 2; idx[ni++] = q + 1; idx[ni++] = q + 3; idx[ni++] = q + 2; }
    }
    SDL_RenderGeometry(R, NULL, v, 2 * n, idx, ni);
}
static void line2(float x0, float y0, float x1, float y1, float w, Col c) {   /* a straight ribbon */
    P2 p[2] = { { x0, y0 }, { x1, y1 } }; float ww[2] = { w, w }; ribbon(p, ww, 2, c, c);
}

/* GRADIENT: the palette's sky (top darker, bottom lighter; a dark palette
 * glows at the horizon in deck B's colour) */
static void scene_gradient(void) {
    int dark = lum(BG) < 0.3f;
    Col top = mixc(BG, BLACK_, dark ? 0.3f : 0.18f), bot = dark ? mixc(BG, DECKC[1], 0.28f) : mixc(BG, WHITE_, 0.55f);
    grad(0, 0, SCREEN_W, SCREEN_H, top, bot);
}
/* BUBBLES: 1.1's SKY GLASS look -- a few soft bubbles, fixed places */
static void scene_bubbles(void) {
    scene_gradient();
    static const float BX[6] = { 0.08f, 0.9f, 0.82f, 0.15f, 0.5f, 0.68f }, BY[6] = { 0.85f, 0.15f, 0.78f, 0.3f, 0.92f, 0.45f }, BR[6] = { 40, 28, 54, 18, 24, 14 };
    for (int b = 0; b < 6; b++) {
        float cx = BX[b] * SCREEN_W, cy = BY[b] * SCREEN_H, r = BR[b] * SCREEN_H / 720.f;
        SDL_Vertex v[26]; int idx[72], ni = 0;
        v[0] = (SDL_Vertex){ { cx - r * 0.3f, cy - r * 0.3f }, { 255, 255, 255, 70 }, { 0, 0 } };
        for (int i = 0; i <= 24; i++) {
            float a = (float)(i * 2 * M_PI / 24);
            v[i + 1] = (SDL_Vertex){ { cx + r * cosf(a), cy + r * sinf(a) }, { 255, 255, 255, 14 }, { 0, 0 } };
            if (i < 24) { idx[ni++] = 0; idx[ni++] = i + 1; idx[ni++] = i + 2; }
        }
        SDL_RenderGeometry(R, NULL, v, 26, idx, ni);
    }
}
/* PILLS: two-tone capsules (deck colour + white) with a shine, fixed places and angles */
static void scene_pills(void) {
    scene_gradient();
    int dark = lum(BG) < 0.3f;
    static const float PX[7] = { 0.09f, 0.88f, 0.80f, 0.17f, 0.52f, 0.66f, 0.34f },
                       PY[7] = { 0.84f, 0.14f, 0.77f, 0.29f, 0.93f, 0.45f, 0.62f },
                       PL[7] = { 92, 60, 110, 46, 64, 40, 54 },          /* length at 720 lines */
                       PA[7] = { -0.5f, 0.7f, 0.25f, -1.1f, 1.35f, -0.2f, 2.4f };   /* radians */
    for (int b = 0; b < 7; b++) {
        float len = PL[b] * U;
        capsule(PX[b] * SCREEN_W, PY[b] * SCREEN_H, len, len * 0.21f, PA[b], DECKC[b & 1], dark);
    }
}
/* ---- the Aero kit: what makes BEACH, UNDERWATER and SMILEY read as
 * FRUTIGER AERO. Drawn after the style's references (the Consumer
 * Aesthetics Research Institute, which named it, the Aesthetics Wiki, and
 * the wallpapers and MSN-era emoticons of 2005-2012): saturated sky blue,
 * turquoise and grass green; light that blooms (sun glow, lens flare, god
 * rays, sparkles); glass bubbles with a hard white highlight; glossy "jelly"
 * shapes lit from above. All of it is original vector drawing, no pictures.
 * Light is painted additively (add_on): it adds up as it does on a lens. */
static void add_on(int on) { SDL_SetRenderDrawBlendMode(R, on ? SDL_BLENDMODE_ADD : SDL_BLENDMODE_BLEND); }

/* a radial gradient with stops: ring k at t[k] (t[0] = 0, the centre, ..
 * 1, the edge) in colour c[k]; up to 8 stops. With alpha going to 0 at the
 * edge it is a soft glow, with a bright last-but-one ring a glass rim. */
#define RSEG 48
static void radial(float cx, float cy, float rx, float ry, float rot, const float *t, const Col *c, int ns) {
    static SDL_Vertex v[1 + 7 * RSEG]; static int idx[3 * RSEG + 6 * 6 * RSEG];
    if (ns > 8) ns = 8;
    float cr = cosf(rot), sr = sinf(rot); int nv = 0, ni = 0;
    v[nv++] = (SDL_Vertex){ { cx, cy }, scol(c[0]), { 0, 0 } };
    for (int k = 1; k < ns; k++)
        for (int i = 0; i < RSEG; i++) {
            float a = (float)(i * 2 * M_PI / RSEG), x = rx * t[k] * cosf(a), y = ry * t[k] * sinf(a);
            v[nv++] = (SDL_Vertex){ { cx + x * cr - y * sr, cy + x * sr + y * cr }, scol(c[k]), { 0, 0 } };
        }
    for (int i = 0; i < RSEG; i++) { idx[ni++] = 0; idx[ni++] = 1 + i; idx[ni++] = 1 + (i + 1) % RSEG; }
    for (int k = 1; k + 1 < ns; k++)
        for (int i = 0; i < RSEG; i++) {
            int a = 1 + (k - 1) * RSEG, b = a + RSEG, i1 = (i + 1) % RSEG;
            idx[ni++] = a + i; idx[ni++] = b + i; idx[ni++] = b + i1;
            idx[ni++] = a + i; idx[ni++] = b + i1; idx[ni++] = a + i1;
        }
    SDL_RenderGeometry(R, NULL, v, nv, idx, ni);
}
static void glow(float cx, float cy, float rx, float ry, Col c) {      /* soft: alpha falls as (1 - t)^2 */
    static const float t[6] = { 0, 0.2f, 0.4f, 0.6f, 0.8f, 1 };
    Col s[6];
    for (int k = 0; k < 6; k++) { s[k] = c; s[k].a = (Uint8)(c.a * (1 - t[k]) * (1 - t[k])); }
    radial(cx, cy, rx, ry, 0, t, s, 6);
}
static void puff(float cx, float cy, float rx, float ry, Col c0, Col c1) {   /* a disc c0 -> c1 with a soft rim */
    static const float t[4] = { 0, 0.72f, 0.9f, 1 };
    Col s[4] = { c0, mixc(c0, c1, 0.7f), c1, c1 }; s[3].a = 0;
    radial(cx, cy, rx, ry, 0, t, s, 4);
}
/* an ellipse filled top to bottom: the glossy cap of jelly shapes, hills */
static void vellipse(float cx, float cy, float rx, float ry, Col top, Col bot) {
    SDL_Vertex v[50]; int idx[144], ni = 0;
    for (int k = 0; k < 25; k++) {
        float ct = cosf((float)M_PI * k / 24.f), y = cy - ry * ct, hw = rx * sqrtf(fmaxf(0.f, 1 - ct * ct));
        SDL_Color c = scol(mixc(top, bot, (1 - ct) / 2));
        v[2 * k] = (SDL_Vertex){ { cx - hw, y }, c, { 0, 0 } }; v[2 * k + 1] = (SDL_Vertex){ { cx + hw, y }, c, { 0, 0 } };
        if (k) { int q = 2 * (k - 1); idx[ni++] = q; idx[ni++] = q + 1; idx[ni++] = q + 3; idx[ni++] = q; idx[ni++] = q + 3; idx[ni++] = q + 2; }
    }
    SDL_RenderGeometry(R, NULL, v, 50, idx, ni);
}
/* a crescent along an ellipse's rim, angles a0 .. a1, widest in the middle */
static void crescent(float cx, float cy, float rx, float ry, float a0, float a1, float w, Col c0, Col c1) {
    P2 p[24]; float ww[24];
    for (int i = 0; i < 24; i++) {
        float s = i / 23.f, a = a0 + (a1 - a0) * s;
        p[i].x = cx + cosf(a) * rx; p[i].y = cy + sinf(a) * ry; ww[i] = w * fmaxf(0.f, sinf((float)M_PI * s));
    }
    ribbon(p, ww, 24, c0, c1);
}
/* sun rays: n thin wedges out of (cx, cy), lengths r0 .. r1, fading out */
static void rays(float cx, float cy, int n, float r0, float r1, float w, Col c) {
    SDL_Color z = { c.r, c.g, c.b, 0 };
    for (int i = 0; i < n; i++) {
        float a = (float)(i * 2 * M_PI / n) + 0.12f * sinf(i * 2.7f), dx = cosf(a), dy = sinf(a);
        float L = r0 + (r1 - r0) * (0.5f + 0.5f * sinf(i * 1.9f + 0.7f)), hw = w * (0.6f + 0.4f * cosf(i * 3.1f));
        SDL_Vertex v[3] = { { { cx, cy }, scol(c), { 0, 0 } },
                            { { cx + dx * L - dy * hw, cy + dy * L + dx * hw }, z, { 0, 0 } },
                            { { cx + dx * L + dy * hw, cy + dy * L - dx * hw }, z, { 0, 0 } } };
        SDL_RenderGeometry(R, NULL, v, 3, NULL, 0);
    }
}
/* the Aero sun: a wide bloom, rays, a white-hot core */
static void sun(float cx, float cy, float s) {
    add_on(1);
    glow(cx, cy, 340 * s, 340 * s, rgba(255, 236, 170, 120));
    rays(cx, cy, 24, 170 * s, 430 * s, 9 * s, rgba(255, 255, 225, 60));
    glow(cx, cy, 120 * s, 120 * s, rgba(255, 255, 230, 210));
    add_on(0);
    puff(cx, cy, 40 * s, 40 * s, rgba(255, 255, 255, 255), rgba(255, 252, 225, 255));
}
/* a lens flare: faint discs, one hexagon (the iris), on the line from the
 * sun through the middle of the screen, as a camera lens makes them */
static void flare(float sx, float sy) {
    static const float FT[7] = { 0.2f, 0.36f, 0.48f, 0.64f, 0.78f, 0.94f, 1.1f }, FR[7] = { 14, 30, 7, 46, 18, 70, 32 };
    static const Uint8 FC[7][4] = { { 140, 255, 170, 70 }, { 90, 200, 255, 45 }, { 255, 255, 255, 120 }, { 255, 130, 230, 30 },
                                    { 160, 255, 230, 55 }, { 110, 170, 255, 26 }, { 255, 230, 120, 40 } };
    static const float t[4] = { 0, 0.75f, 0.92f, 1 };
    float dx = 2 * (X(0.5f) - sx), dy = 2 * (Y(0.5f) - sy);
    add_on(1);
    for (int k = 0; k < 7; k++) {
        float x = sx + dx * FT[k], y = sy + dy * FT[k], r = FR[k] * U;
        Col c = rgba(FC[k][0], FC[k][1], FC[k][2], FC[k][3]), e = c;
        e.a = (Uint8)fminf(255.f, c.a * 1.8f);
        Col s[4] = { c, c, e, c }; s[0].a /= 2; s[3].a = 0;
        if (k == 3) {
            P2 h[6];
            for (int i = 0; i < 6; i++) { float a = (float)(i * M_PI / 3) + 0.3f; h[i].x = x + r * cosf(a); h[i].y = y + r * sinf(a); }
            fan(x, y, h, 6, s[0], e);
        } else radial(x, y, r, r, 0, t, s, 4);
    }
    add_on(0);
}
static void sparkle(float x, float y, float s, Uint8 a) {               /* a four-point twinkle */
    Col c = rgba(255, 255, 255, a), z = rgba(255, 255, 255, 0);
    P2 h[4] = { { x - s, y }, { x, y - s * 0.07f }, { x + s, y }, { x, y + s * 0.07f } };
    P2 v[4] = { { x, y - s }, { x + s * 0.07f, y }, { x, y + s }, { x - s * 0.07f, y } };
    add_on(1); fan(x, y, h, 4, c, z); fan(x, y, v, 4, c, z); glow(x, y, s * 0.45f, s * 0.45f, c); add_on(0);
}
/* a glass bubble, THE Aero motif: a see-through body, a bright rim, a hard
 * white crescent at the top left and a small glint at the bottom right */
static void aero_bubble(float cx, float cy, float r, Col tint) {
    static const float t[5] = { 0, 0.6f, 0.86f, 0.97f, 1 };
    Col c[5] = { tint, tint, tint, rgba(255, 255, 255, 170), rgba(255, 255, 255, 70) };
    c[0].a = 12; c[1].a = 26; c[2].a = 80;
    radial(cx, cy, r, r, 0, t, c, 5);
    crescent(cx, cy, r * 0.72f, r * 0.72f, (float)M_PI * 1.05f, (float)M_PI * 1.62f, r * 0.2f, rgba(255, 255, 255, 240), rgba(255, 255, 255, 210));
    add_on(1); glow(cx + r * 0.48f, cy + r * 0.5f, r * 0.2f, r * 0.14f, rgba(255, 255, 255, 190)); add_on(0);
}
/* a cumulus cloud: a cool underside, white puffs on top, a soft glow */
static void cloud(float cx, float cy, float s) {
    static const float PF[9][3] = { { -96, 14, 32 }, { -60, -8, 44 }, { -14, -32, 56 }, { 36, -22, 50 }, { 80, 0, 40 },
                                    { 112, 16, 26 }, { -34, 14, 38 }, { 16, 12, 44 }, { 62, 18, 34 } };
    add_on(1); glow(cx, cy - 10 * s, 210 * s, 120 * s, rgba(255, 255, 255, 70)); add_on(0);
    puff(cx + 8 * s, cy + 30 * s, 128 * s, 22 * s, rgba(196, 214, 240, 255), rgba(186, 206, 236, 255));
    for (int k = 0; k < 9; k++)
        puff(cx + PF[k][0] * s, cy + (PF[k][1] + 9) * s, PF[k][2] * s, PF[k][2] * s, rgba(214, 228, 246, 255), rgba(188, 208, 238, 255));
    for (int k = 0; k < 9; k++)
        puff(cx + (PF[k][0] - 4) * s, cy + (PF[k][1] - 5) * s, PF[k][2] * 0.88f * s, PF[k][2] * 0.88f * s, rgba(255, 255, 255, 255), rgba(248, 251, 255, 255));
}
/* a glossy grass hill (green hill, blue sky: the era's desktop): a
 * gradient, a shine along the crest, blades of grass on the skyline */
static void hill(float cx, float cy, float rx, float ry, Col top, Col low, int blades) {
    vellipse(cx, cy, rx, ry, top, low);
    crescent(cx, cy, rx * 0.99f, ry * 0.95f, (float)M_PI * 1.08f, (float)M_PI * 1.92f, ry * 0.06f, rgba(255, 255, 255, 70), rgba(255, 255, 255, 70));
    static SDL_Vertex v[3 * 400]; int nv = 0;
    SDL_Color base = scol(top), tipa = scol(mixc(top, rgba(240, 255, 170, 255), 0.5f)), tipb = scol(mixc(top, low, 0.25f));
    for (int i = 0; i < blades && nv + 3 <= 3 * 400; i++) {
        float a = (float)M_PI * (1.0f + (i + 0.5f) / blades), ca = cosf(a), sa = sinf(a);
        float bx = cx + ca * rx, by = cy + sa * ry;
        if (bx < -20 || bx > SCREEN_W + 20 || by > SCREEN_H) continue;
        float nx = ca / rx, ny = sa / ry, L = sqrtf(nx * nx + ny * ny); nx /= L; ny /= L;   /* outward normal */
        float tx = -ny, ty = nx, h = 0.5f + 0.5f * sinf(i * 12.9898f) * sinf(i * 4.1414f);     /* h: a fixed pseudo-random 0..1 */
        float len = (7 + 15 * h) * U, bw = 2.4f * U, lean = (h - 0.5f) * 12 * U;
        v[nv++] = (SDL_Vertex){ { bx - tx * bw + nx * 2 * U, by - ty * bw + ny * 2 * U }, base, { 0, 0 } };
        v[nv++] = (SDL_Vertex){ { bx + tx * bw + nx * 2 * U, by + ty * bw + ny * 2 * U }, base, { 0, 0 } };
        v[nv++] = (SDL_Vertex){ { bx + nx * len + tx * lean, by + ny * len + ty * lean }, (i & 1) ? tipa : tipb, { 0, 0 } };
    }
    SDL_RenderGeometry(R, NULL, v, nv, NULL, 0);
}
/* tropical fish, glossy: kind 0 clownfish, 1 blue tang, 2 yellow tang;
 * dir +1 swims right, -1 left */
static void fish(float cx, float cy, float s, float dir, int kind) {
    static const Uint8 FB[3][3][3] = { { { 255, 176, 70 }, { 236, 88, 0 }, { 255, 120, 10 } },
                                       { { 80, 160, 255 }, { 10, 48, 170 }, { 255, 214, 0 } },
                                       { { 255, 248, 130 }, { 238, 176, 0 }, { 255, 222, 40 } } };
    Col b0 = rgba(FB[kind][0][0], FB[kind][0][1], FB[kind][0][2], 255), b1 = rgba(FB[kind][1][0], FB[kind][1][1], FB[kind][1][2], 255),
        fin = rgba(FB[kind][2][0], FB[kind][2][1], FB[kind][2][2], 255), find = mixc(fin, BLACK_, 0.3f);
    float rx = (kind == 2 ? 30 : 40) * s, ry = (kind == 2 ? 27 : 21) * s;
    P2 t[3] = { { cx - dir * rx * 0.75f, cy }, { cx - dir * (rx + 24 * s), cy - 18 * s }, { cx - dir * (rx + 24 * s), cy + 18 * s } };
    fan(cx - dir * (rx + 6 * s), cy, t, 3, fin, find);                                   /* tail */
    P2 d[3] = { { cx - dir * rx * 0.55f, cy - ry * 0.7f }, { cx + dir * rx * 0.35f, cy - ry * 0.85f }, { cx - dir * rx * 0.45f, cy - ry - 13 * s } };
    fan(cx - dir * rx * 0.2f, cy - ry * 0.9f, d, 3, fin, find);                          /* back fin */
    P2 e[3] = { { cx - dir * rx * 0.5f, cy + ry * 0.7f }, { cx + dir * rx * 0.1f, cy + ry * 0.85f }, { cx - dir * rx * 0.4f, cy + ry + 9 * s } };
    fan(cx - dir * rx * 0.25f, cy + ry * 0.9f, e, 3, fin, find);                         /* belly fin */
    ball(cx, cy, rx, ry, dir * 0.15f, -0.45f, b0, b1);
    if (kind == 0)                                                                       /* clownfish bands */
        for (int k = 0; k < 3; k++) {
            float ox = (k == 0 ? 0.45f : k == 1 ? -0.05f : -0.62f) * rx, h = ry * sqrtf(fmaxf(0.f, 1 - (ox / rx) * (ox / rx))) * 0.97f;
            rball(cx + dir * ox, cy, 6.5f * s, h, 0, rgba(20, 16, 20, 255), rgba(20, 16, 20, 255));
            rball(cx + dir * ox, cy, 4.2f * s, h * 0.93f, 0, rgba(255, 255, 255, 255), rgba(236, 240, 246, 255));
        }
    else if (kind == 1) {                                                                /* the tang's dark sweep */
        P2 p[10]; float w[10];
        for (int i = 0; i < 10; i++) { float u = i / 9.f; p[i].x = cx + dir * (0.5f - u) * rx * 1.5f; p[i].y = cy - ry * 0.3f + sinf(u * 3.1f) * ry * 0.35f; w[i] = ry * 0.28f * sinf((float)M_PI * fminf(1.f, u * 1.1f)); }
        ribbon(p, w, 10, rgba(10, 14, 40, 210), rgba(10, 14, 40, 160));
    }
    vellipse(cx + dir * rx * 0.05f, cy - ry * 0.5f, rx * 0.68f, ry * 0.36f, rgba(255, 255, 255, 170), rgba(255, 255, 255, 0));   /* gloss */
    float ex = cx + dir * rx * 0.6f, ey = cy - ry * 0.2f;
    ball(ex, ey, 5.5f * s, 5.5f * s, 0, 0, rgba(255, 255, 255, 255), rgba(225, 228, 236, 255));
    ball(ex + dir * 0.8f * s, ey, 3.2f * s, 3.2f * s, 0, 0, rgba(12, 12, 24, 255), rgba(12, 12, 24, 255));
    ball(ex + dir * 0.2f * s, ey - 1.3f * s, 1.2f * s, 1.2f * s, 0, 0, rgba(255, 255, 255, 255), rgba(255, 255, 255, 255));
}
/* a dolphin seen from the side, dir +1 swims right: a body thick in the
 * middle, a pale belly, a shine along the back, fins and flukes */
static void dolphin(float cx, float cy, float s, float dir) {
    enum { N = 26 };
    static const float T[9] = { 0, 0.04f, 0.1f, 0.2f, 0.36f, 0.52f, 0.7f, 0.86f, 1 },
                       WD[9] = { 0.1f, 0.13f, 0.32f, 0.45f, 0.48f, 0.42f, 0.26f, 0.12f, 0.08f };
    P2 p[N], q[N]; float w[N], wq[N], nx[N], ny[N];
    for (int i = 0; i < N; i++) {
        float t = i / (N - 1.f); int k = 0;
        p[i].x = cx + dir * (0.5f - t) * 205 * s;
        p[i].y = cy - sinf((float)M_PI * t) * 20 * s + t * t * 26 * s;                 /* an arched back, the tail a little low */
        while (k < 7 && t > T[k + 1]) k++;
        float f = (t - T[k]) / (T[k + 1] - T[k]);
        w[i] = (WD[k] + (WD[k + 1] - WD[k]) * (0.5f - 0.5f * cosf((float)M_PI * f))) * 118 * s;
    }
    for (int i = 0; i < N; i++) {                                                        /* the normal towards the belly */
        int a = i ? i - 1 : i, b = i < N - 1 ? i + 1 : i;
        float dx = p[b].x - p[a].x, dy = p[b].y - p[a].y, L = sqrtf(dx * dx + dy * dy);
        nx[i] = -dy / L; ny[i] = dx / L; if (ny[i] < 0) { nx[i] = -nx[i]; ny[i] = -ny[i]; }
    }
    Col back = rgba(62, 112, 178, 255), mid = rgba(104, 156, 214, 255), belly = rgba(228, 240, 250, 255);
    /* back fin, behind the body: curved back like a hook */
    { float bx = p[15].x - p[14].x, by = p[15].y - p[14].y, L = sqrtf(bx * bx + by * by); bx /= L; by /= L;
      #define UPB(i, up, bk) { p[i].x - nx[i] * (w[i] * 0.5f + (up) * s) + bx * (bk) * s, p[i].y - ny[i] * (w[i] * 0.5f + (up) * s) + by * (bk) * s }
      P2 f[6] = { UPB(10, -6, 0), UPB(11, 12, 0), UPB(13, 26, 4), UPB(15, 34, 18), UPB(15, 14, 4), UPB(16, -6, 0) };
      #undef UPB
      fan((f[0].x + f[5].x) / 2, (f[0].y + f[5].y) / 2, f, 6, back, mixc(back, BLACK_, 0.25f)); }
    /* flukes */
    { float ex = p[N - 1].x, ey = p[N - 1].y, bx = ex - p[N - 2].x, by = ey - p[N - 2].y, L = sqrtf(bx * bx + by * by); bx /= L; by /= L;
      float mx = -by, my = bx;
      P2 f[5] = { { ex + mx * 4 * s, ey + my * 4 * s }, { ex + bx * 32 * s + mx * 30 * s, ey + by * 32 * s + my * 30 * s },
                  { ex + bx * 16 * s, ey + by * 16 * s },
                  { ex + bx * 32 * s - mx * 30 * s, ey + by * 32 * s - my * 30 * s }, { ex - mx * 4 * s, ey - my * 4 * s } };
      fan(ex + bx * 8 * s, ey + by * 8 * s, f, 5, mid, back); }
    ribbon(p, w, N, mid, back);                                                          /* body */
    ball(p[0].x, p[0].y, w[0] * 0.5f, w[0] * 0.5f, 0, 0, mid, mid);                     /* a round nose */
    for (int i = 0; i < N; i++) { q[i].x = p[i].x + nx[i] * w[i] * 0.22f; q[i].y = p[i].y + ny[i] * w[i] * 0.22f; wq[i] = w[i] * 0.52f; }
    ribbon(q, wq, N, belly, rgba(186, 208, 232, 255));                                   /* belly */
    for (int i = 0; i < N; i++) { q[i].x = p[i].x - nx[i] * w[i] * 0.3f; q[i].y = p[i].y - ny[i] * w[i] * 0.3f; wq[i] = w[i] * 0.1f; }
    ribbon(q, wq, N, rgba(255, 255, 255, 150), rgba(255, 255, 255, 30));                 /* shine along the back */
    /* the flipper, in front */
    { P2 f[3] = { { p[7].x + nx[7] * w[7] * 0.15f, p[7].y + ny[7] * w[7] * 0.15f },
                  { p[11].x + nx[11] * (w[11] * 0.5f + 24 * s), p[11].y + ny[11] * (w[11] * 0.5f + 24 * s) },
                  { p[9].x + nx[9] * w[9] * 0.2f, p[9].y + ny[9] * w[9] * 0.2f } };
      fan(p[8].x + nx[8] * w[8] * 0.3f, p[8].y + ny[8] * w[8] * 0.3f, f, 3, mid, back); }
    ball(p[3].x - nx[3] * w[3] * 0.08f, p[3].y - ny[3] * w[3] * 0.08f, 3.4f * s, 3.4f * s, 0, 0, rgba(16, 24, 40, 255), rgba(16, 24, 40, 255));   /* eye */
    line2(p[0].x + nx[0] * w[0] * 0.15f, p[0].y + ny[0] * w[0] * 0.15f, p[2].x + nx[2] * w[2] * 0.2f, p[2].y + ny[2] * w[2] * 0.2f, 1.6f * s, rgba(40, 70, 110, 150));   /* mouth */
}
/* branching coral: rounded fingers from one root */
static void coral(float x, float y, float s, Col c) {
    static const float A[6] = { -2.45f, -2.05f, -1.72f, -1.4f, -1.05f, -0.7f }, L[6] = { 46, 68, 82, 74, 60, 42 };
    Col hi = mixc(c, WHITE_, 0.45f), lo = mixc(c, BLACK_, 0.28f);
    for (int k = 0; k < 6; k++) {
        float x1 = x + cosf(A[k]) * L[k] * s, y1 = y + sinf(A[k]) * L[k] * s;
        blob(x, y, x1, y1, 8 * s, hi, lo);
        ball(x1, y1, 9.5f * s, 9.5f * s, -0.3f, -0.45f, hi, c);
    }
}
/* the palette's veil over a fixed-colour scene. A light palette: a faint
 * frost of its background. A dark one (NEON NIGHT): night falls -- the scene
 * is multiplied by the palette's hue (so it keeps its contrast and colour,
 * where a dark veil would only grey it), then a light veil. */
static void tint(void) {
    if (lum(BG) < 0.3f) {
        int m = BG.r > BG.g ? BG.r : BG.g; if (BG.b > m) m = BG.b; if (m < 1) m = 1;
        float k = 150.f / m;                                             /* the hue at full strength, then 40 % white */
        col(mixc(rgba((int)(BG.r * k), (int)(BG.g * k), (int)(BG.b * k), 255), WHITE_, 0.4f));
        SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_MOD); fill(0, 0, SCREEN_W, SCREEN_H);
        SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_BLEND);
        cola(BG, 70);
    } else cola(BG, 45);
    fill(0, 0, SCREEN_W, SCREEN_H);
}

/* BEACH: a tropical lagoon -- deep blue sky, a sun with a lens flare,
 * clouds, a turquoise sea glittering, white sand, a palm, glass bubbles */
static void scene_beach(void) {
    const float W = SCREEN_W, H = SCREEN_H, hz = H * 0.5f, shore = H * 0.75f, sx = X(0.8f), sy = Y(0.14f);
    grad(0, 0, (int)W, (int)(hz * 0.55f) + 1, rgba(0, 78, 210, 255), rgba(24, 146, 246, 255));
    grad(0, (int)(hz * 0.55f), (int)W, (int)(hz * 0.45f) + 1, rgba(24, 146, 246, 255), rgba(196, 238, 255, 255));
    sun(sx, sy, U);
    cloud(X(0.2f), Y(0.17f), 0.95f * U); cloud(X(0.52f), Y(0.38f), 0.55f * U); cloud(X(1.0f), Y(0.4f), 0.5f * U);
    /* a green island on the horizon */
    vellipse(X(0.12f), hz + 4 * U, 150 * U, 34 * U, rgba(90, 190, 70, 255), rgba(20, 100, 40, 255));
    /* the sea: deep blue at the horizon, turquoise, then the lagoon over the sand */
    grad(0, (int)hz, (int)W, (int)((shore - hz) * 0.55f) + 1, rgba(0, 92, 196, 255), rgba(0, 176, 214, 255));
    grad(0, (int)(hz + (shore - hz) * 0.55f), (int)W, (int)((shore - hz) * 0.45f) + 1, rgba(0, 176, 214, 255), rgba(70, 232, 222, 255));
    grad(0, (int)hz, (int)W, (int)(6 * U), rgba(220, 245, 255, 200), rgba(220, 245, 255, 0));    /* haze on the horizon */
    add_on(1);
    glow(sx, hz + 40 * U, 150 * U, 40 * U, rgba(255, 255, 220, 120));                            /* the sun on the water */
    add_on(0);
    for (int i = 0; i < 12; i++) {
        float y = hz + (8 + i * i * 1.6f) * U, x = sx + ((i * 53) % 37 - 18) * 3 * U;
        sparkle(x, y, (10 + (i % 4) * 5) * U, 200);
    }
    /* sand, a wet band, the foam line with a glow */
    grad(0, (int)shore, (int)W, (int)(H - shore) + 1, rgba(255, 246, 216, 255), rgba(246, 224, 172, 255));
    grad(0, (int)shore, (int)W, (int)(16 * U), rgba(150, 210, 200, 170), rgba(150, 210, 200, 0));
    {
        P2 f[MAXPTS]; float fw[MAXPTS]; int n = 48;
        for (int i = 0; i < n; i++) { f[i].x = W * i / (n - 1); f[i].y = shore + 2 * U + sinf(i * 0.9f) * 3 * U; fw[i] = (7 + 3 * sinf(i * 1.7f)) * U; }
        add_on(1); glow(X(0.5f), shore, W * 0.7f, 22 * U, rgba(255, 255, 255, 90)); add_on(0);
        ribbon(f, fw, n, rgba(255, 255, 255, 240), rgba(255, 255, 255, 240));
    }
    /* palm: a curved trunk with rings, glossy fronds, coconuts */
    float bx = W * 0.1f, by = H * 1.0f, tx = 0, ty = 0;
    {
        P2 t[14]; float tw[14];
        for (int i = 0; i < 14; i++) { float s = i / 13.f; t[i].x = bx + s * s * 120 * U + s * 20 * U; t[i].y = by - s * H * 0.56f; tw[i] = (34 - 16 * s) * U; }
        ribbon(t, tw, 14, rgba(150, 104, 58, 255), rgba(196, 150, 94, 255));
        for (int i = 1; i < 13; i++) {
            float dx = t[i + 1].x - t[i - 1].x, dy = t[i + 1].y - t[i - 1].y, L = sqrtf(dx * dx + dy * dy), nx = -dy / L * tw[i] / 2, ny = dx / L * tw[i] / 2;
            line2(t[i].x - nx, t[i].y - ny, t[i].x + nx, t[i].y + ny, 2.5f * U, rgba(110, 72, 38, 140));
        }
        for (int i = 0; i < 14; i++) { t[i].x -= tw[i] * 0.22f; tw[i] *= 0.18f; }
        ribbon(t, tw, 14, rgba(255, 230, 180, 90), rgba(255, 240, 200, 120));          /* the lit side */
        tx = t[13].x + 3 * U; ty = t[13].y;
    }
    static const float FA[7] = { -2.9f, -2.3f, -1.75f, -1.2f, -0.6f, -0.05f, 0.45f }, FL[7] = { 150, 170, 120, 140, 175, 160, 120 };
    for (int k = 0; k < 7; k++) {
        P2 l[16]; float lw[16], mw[16]; float L = FL[k] * U;
        for (int j = 0; j < 16; j++) {
            float s = j / 15.f;
            l[j].x = tx + cosf(FA[k]) * L * s; l[j].y = ty + sinf(FA[k]) * L * s + 70 * U * s * s;
            lw[j] = 36 * U * powf(fmaxf(0.f, sinf((float)M_PI * (0.08f + 0.92f * s))), 0.7f);   /* fmaxf: sinf(pi) is a hair below 0 -> NaN */
            mw[j] = 3 * U * (1 - s);
        }
        ribbon(l, lw, 16, rgba(20, 140, 52, 255), rgba(130, 226, 70, 255));
        ribbon(l, mw, 16, rgba(220, 255, 150, 200), rgba(220, 255, 150, 60));            /* the shiny midrib */
    }
    for (int k = 0; k < 3; k++) ball(tx + (k - 1) * 14 * U, ty + (10 + (k & 1) * 8) * U, 11 * U, 11 * U, -0.3f, -0.45f, rgba(176, 124, 70, 255), rgba(92, 56, 26, 255));
    /* glass bubbles drifting over the sea */
    static const float BX[8] = { 0.6f, 0.68f, 0.9f, 0.47f, 0.82f, 0.4f, 0.95f, 0.74f }, BY[8] = { 0.62f, 0.5f, 0.6f, 0.8f, 0.86f, 0.24f, 0.28f, 0.71f },
                       BR[8] = { 34, 16, 48, 22, 30, 14, 20, 12 };
    for (int b = 0; b < 8; b++) aero_bubble(X(BX[b]), Y(BY[b]), BR[b] * U, rgba(150, 236, 255, 255));
    flare(sx, sy);
    tint();
}
/* UNDERWATER: a bright reef -- the surface glowing above, god rays, white
 * sand with caustics, coral, sea grass, tropical fish, a dolphin, bubbles */
static void scene_underwater(void) {
    const float W = SCREEN_W, H = SCREEN_H, sx = X(0.62f);
    grad(0, 0, (int)W, (int)(H * 0.45f) + 1, rgba(60, 222, 250, 255), rgba(0, 150, 226, 255));
    grad(0, (int)(H * 0.45f), (int)W, (int)(H * 0.55f) + 1, rgba(0, 150, 226, 255), rgba(0, 62, 170, 255));
    /* the surface seen from below: bright and rippled */
    grad(0, 0, (int)W, (int)(56 * U), rgba(235, 255, 255, 230), rgba(150, 240, 255, 0));
    for (int k = 0; k < 4; k++) {
        P2 f[MAXPTS]; float fw[MAXPTS]; int n = 48;
        for (int i = 0; i < n; i++) { f[i].x = W * i / (n - 1); f[i].y = (6 + k * 12) * U + sinf(i * 0.6f + k * 2.1f) * 4 * U; fw[i] = (3.5f - k * 0.7f) * U * (0.6f + 0.4f * sinf(i * 1.3f + k)); }
        ribbon(f, fw, n, rgba(255, 255, 255, 150 - 30 * k), rgba(255, 255, 255, 150 - 30 * k));
    }
    /* the sun through the surface, and its rays fanning down */
    add_on(1);
    glow(sx, 0, 400 * U, 260 * U, rgba(255, 255, 225, 150));
    for (int i = 0; i < 9; i++) {
        float f = (i - 4) / 4.f, w0 = (14 + 12 * (i % 3)) * U, xb = sx + f * W * 0.75f, w1 = w0 * 3;
        SDL_Vertex v[4] = { { { sx + f * 40 * U - w0, 0 }, { 255, 255, 240, 70 }, { 0, 0 } }, { { sx + f * 40 * U + w0, 0 }, { 255, 255, 240, 70 }, { 0, 0 } },
                            { { xb + w1, H * 0.92f }, { 255, 255, 240, 0 }, { 0, 0 } }, { { xb - w1, H * 0.92f }, { 255, 255, 240, 0 }, { 0, 0 } } };
        static const int id[6] = { 0, 1, 2, 0, 2, 3 };
        SDL_RenderGeometry(R, NULL, v, 4, id, 6);
    }
    add_on(0);
    /* white sand: two dunes, light caustics on them */
    vellipse(W * 0.25f, H * 1.07f, 440 * U, 130 * U, rgba(255, 248, 214, 255), rgba(150, 140, 110, 255));
    vellipse(W * 0.86f, H * 1.09f, 340 * U, 118 * U, rgba(250, 240, 204, 255), rgba(146, 136, 106, 255));
    add_on(1);
    for (int k = 0; k < 6; k++) {
        P2 f[MAXPTS]; float fw[MAXPTS]; int n = 40;
        for (int i = 0; i < n; i++) { f[i].x = W * i / (n - 1); f[i].y = H * (0.9f + k * 0.018f) + sinf(i * 0.9f + k * 1.7f) * 6 * U; fw[i] = 2.2f * U * fmaxf(0.f, sinf(i * 0.45f + k)); }
        ribbon(f, fw, n, rgba(255, 255, 230, 70), rgba(255, 255, 230, 70));
    }
    add_on(0);
    /* sea grass, coral */
    static const float SX[7] = { 0.04f, 0.08f, 0.13f, 0.66f, 0.9f, 0.94f, 0.98f }, SH[7] = { 0.4f, 0.3f, 0.22f, 0.2f, 0.34f, 0.42f, 0.28f };
    for (int k = 0; k < 7; k++) {
        P2 q[18]; float qw[18];
        for (int j = 0; j < 18; j++) { float s = j / 17.f; q[j].x = X(SX[k]) + sinf(s * 5 + k * 1.3f) * 16 * U * s; q[j].y = H * 1.0f - s * H * SH[k]; qw[j] = (15 - 10 * s) * U; }
        ribbon(q, qw, 18, rgba(20, 130, 60, 255), rgba(150, 236, 80, 255));
    }
    coral(X(0.22f), Y(0.95f), 1.1f * U, rgba(255, 96, 150, 255));
    coral(X(0.78f), Y(0.96f), 0.9f * U, rgba(255, 140, 50, 255));
    coral(X(0.36f), Y(0.98f), 0.6f * U, rgba(176, 100, 236, 255));
    ball(X(0.56f), Y(0.97f), 46 * U, 30 * U, -0.2f, -0.6f, rgba(255, 220, 120, 255), rgba(214, 120, 40, 255));   /* a round sponge */
    /* fish and a dolphin */
    dolphin(X(0.42f), Y(0.36f), 1.15f * U, 1);
    fish(X(0.8f), Y(0.56f), 1.0f * U, -1, 0);
    fish(X(0.2f), Y(0.6f), 0.9f * U, 1, 1);
    fish(X(0.6f), Y(0.74f), 0.75f * U, -1, 2);
    fish(X(0.88f), Y(0.3f), 0.6f * U, -1, 2);
    /* glass bubbles rising in streams */
    static const float BCX[3] = { 0.12f, 0.5f, 0.9f };
    for (int c = 0; c < 3; c++)
        for (int i = 0; i < 6; i++) {
            float r = (26 - i * 3.2f) * U * (c == 1 ? 0.8f : 1), x = X(BCX[c]) + sinf(i * 1.9f + c) * 14 * U, y = H * (0.86f - i * 0.13f) - c * 24 * U;
            aero_bubble(x, y, r, rgba(170, 240, 255, 255));
        }
    tint();
}
/* SMILEY: a glossy smiley in sunglasses giving a thumbs up, on a green hill
 * under a deep blue sky with a sun, a lens flare, clouds and bubbles */
static void scene_smiley(void) {
    const float W = SCREEN_W, H = SCREEN_H, sx = X(0.14f), sy = Y(0.12f);
    grad(0, 0, (int)W, (int)(H * 0.38f) + 1, rgba(0, 80, 212, 255), rgba(30, 152, 246, 255));
    grad(0, (int)(H * 0.38f), (int)W, (int)(H * 0.4f) + 1, rgba(30, 152, 246, 255), rgba(200, 240, 255, 255));
    sun(sx, sy, 0.9f * U);
    cloud(X(0.5f), Y(0.18f), 0.8f * U); cloud(X(0.95f), Y(0.1f), 0.55f * U); cloud(X(0.14f), Y(0.5f), 0.5f * U);
    hill(X(0.12f), Y(0.86f) + 330 * U, 640 * U, 330 * U, rgba(120, 214, 60, 255), rgba(10, 90, 20, 255), 160);
    hill(X(0.82f), Y(0.74f) + 420 * U, 700 * U, 420 * U, rgba(150, 232, 66, 255), rgba(14, 100, 22, 255), 200);
    static const float BX[6] = { 0.32f, 0.4f, 0.25f, 0.92f, 0.46f, 0.06f }, BY[6] = { 0.34f, 0.5f, 0.68f, 0.34f, 0.26f, 0.3f }, BR[6] = { 30, 16, 22, 18, 10, 14 };
    for (int b = 0; b < 6; b++) aero_bubble(X(BX[b]), Y(BY[b]), BR[b] * U, rgba(170, 236, 255, 255));
    /* the smiley: jelly yellow, lit from above, a glossy cap */
    const float r = 150 * U, cx = X(0.68f), cy = Y(0.5f);
    P2 p[MAXPTS];
    puff(cx + 0.05f * r, cy + 1.0f * r, 0.85f * r, 0.13f * r, rgba(0, 60, 0, 130), rgba(0, 60, 0, 60));      /* shadow on the grass */
    ball(cx, cy, r, r, 0, -0.35f, rgba(255, 240, 80, 255), rgba(246, 146, 0, 255));
    { static const float t[3] = { 0, 0.82f, 1 }; Col c[3] = { rgba(200, 90, 0, 0), rgba(200, 90, 0, 0), rgba(200, 90, 0, 120) }; radial(cx, cy, r, r, 0, t, c, 3); }
    crescent(cx, cy, 0.9f * r, 0.9f * r, (float)M_PI * 0.2f, (float)M_PI * 0.8f, 0.1f * r, rgba(255, 240, 150, 80), rgba(255, 240, 150, 80));   /* light bouncing up */
    ball(cx - 0.6f * r, cy + 0.2f * r, 0.17f * r, 0.11f * r, 0, 0, rgba(255, 110, 80, 120), rgba(255, 110, 80, 0));   /* cheeks */
    ball(cx + 0.6f * r, cy + 0.2f * r, 0.17f * r, 0.11f * r, 0, 0, rgba(255, 110, 80, 120), rgba(255, 110, 80, 0));
    vellipse(cx, cy - 0.68f * r, 0.56f * r, 0.25f * r, rgba(255, 255, 255, 215), rgba(255, 255, 255, 0));   /* the gloss */
    {   /* the grin: an open mouth, teeth, a tongue */
        float mx = cx, my = cy + 0.08f * r, rx = 0.55f * r, ry = 0.48f * r; int n = 0;
        for (int i = 0; i <= 30; i++) { float a = 0.2f + (float)(M_PI - 0.4) * i / 30; p[n].x = mx + rx * cosf(a); p[n].y = my + ry * sinf(a); n++; }
        fan(mx, my + 0.3f * r, p, n, rgba(150, 40, 30, 255), rgba(90, 20, 14, 255));
        float ax = rx * cosf(0.2f), ay = my + ry * sinf(0.2f), bx2 = rx * cosf(0.48f), by2 = ay + 0.11f * r;
        P2 t[4] = { { mx - ax, ay }, { mx + ax, ay }, { mx + bx2, by2 }, { mx - bx2, by2 } };
        fan(mx, (ay + by2) / 2, t, 4, rgba(255, 255, 255, 255), rgba(225, 225, 230, 255));
        ball(mx, my + 0.4f * r, 0.2f * r, 0.08f * r, 0, -0.3f, rgba(255, 130, 140, 255), rgba(210, 70, 80, 255));
    }
    /* sunglasses: glossy black with the sky in them */
    for (int s = -1; s <= 1; s += 2) {
        float lx = cx + s * 0.36f * r, ly = cy - 0.2f * r;
        rball(lx, ly, 0.37f * r, 0.26f * r, s * 0.1f, rgba(24, 24, 30, 255), rgba(6, 6, 10, 255));
        P2 q[40]; ellipse_pts(q, lx, ly, 0.32f * r, 0.21f * r, s * 0.1f, 40);
        fan(lx, ly + 0.08f * r, q, 40, rgba(30, 40, 70, 255), rgba(8, 10, 20, 255));
        vellipse(lx, ly - 0.08f * r, 0.27f * r, 0.12f * r, rgba(140, 200, 255, 200), rgba(40, 90, 200, 20));   /* the sky, reflected */
        line2(lx - 0.2f * r, ly + 0.08f * r, lx - 0.06f * r, ly - 0.14f * r, 0.05f * r, rgba(255, 255, 255, 170));
        line2(lx - 0.07f * r, ly + 0.11f * r, lx + 0.02f * r, ly - 0.01f * r, 0.03f * r, rgba(255, 255, 255, 120));
        line2(cx + s * 0.7f * r, cy - 0.3f * r, cx + s * 0.97f * r, cy - 0.2f * r, 0.06f * r, rgba(14, 14, 20, 255));   /* arm */
    }
    {
        P2 b[9]; float bw[9];
        for (int i = 0; i < 9; i++) { float s2 = i / 8.f; b[i].x = cx - 0.72f * r + 1.44f * r * s2; b[i].y = cy - 0.42f * r - sinf((float)M_PI * s2) * 0.04f * r; bw[i] = 0.07f * r; }
        ribbon(b, bw, 9, rgba(14, 14, 20, 255), rgba(14, 14, 20, 255));
        for (int i = 0; i < 9; i++) { b[i].y -= 0.012f * r; bw[i] = 0.018f * r; }
        ribbon(b, bw, 9, rgba(255, 255, 255, 90), rgba(255, 255, 255, 30));              /* shine on the frame */
    }
    /* thumbs up, the same jelly: a fist, four curled fingers, the thumb, a white cuff */
    {
        const float h = 0.62f * r, hx = cx - 0.98f * r, hy = cy + 0.5f * r;
        Col sk0 = rgba(255, 238, 96, 255), sk1 = rgba(236, 146, 8, 255), ln = rgba(196, 110, 0, 255);
        ball(hx, hy, 0.44f * h, 0.38f * h, -0.3f, -0.45f, sk0, sk1);
        for (int k = 0; k < 4; k++) {
            float fy = hy - 0.21f * h + k * 0.17f * h;
            blob(hx - 0.02f * h, fy, hx + 0.36f * h, fy, 0.1f * h, ln, ln);
            blob(hx - 0.02f * h, fy, hx + 0.36f * h, fy, 0.085f * h, sk0, sk1);
            line2(hx + 0.04f * h, fy - 0.04f * h, hx + 0.28f * h, fy - 0.04f * h, 0.03f * h, rgba(255, 255, 255, 140));   /* shine */
        }
        blob(hx - 0.16f * h, hy - 0.22f * h, hx - 0.1f * h, hy - 0.86f * h, 0.155f * h, ln, ln);
        blob(hx - 0.16f * h, hy - 0.22f * h, hx - 0.1f * h, hy - 0.86f * h, 0.14f * h, sk0, sk1);
        line2(hx - 0.2f * h, hy - 0.32f * h, hx - 0.16f * h, hy - 0.8f * h, 0.045f * h, rgba(255, 255, 255, 150));   /* shine */
        rball(hx - 0.1f * h, hy - 0.88f * h, 0.07f * h, 0.05f * h, -0.1f, rgba(255, 246, 200, 220), rgba(255, 246, 200, 60));   /* thumbnail */
        blob(hx - 0.32f * h, hy + 0.42f * h, hx + 0.26f * h, hy + 0.42f * h, 0.14f * h, rgba(255, 255, 255, 255), rgba(200, 210, 224, 255));   /* cuff */
    }
    sparkle(cx + 0.62f * r, cy - 0.72f * r, 34 * U, 230);
    sparkle(cx - 0.9f * r, cy - 0.5f * r, 20 * U, 200);
    flare(sx, sy);
    tint();
}

static void backdrop_paint(void) {
    switch (g_set.backdrop) {
    case BACKDROP_GRADIENT:   scene_gradient(); break;
    case BACKDROP_BUBBLES:    scene_bubbles(); break;
    case BACKDROP_BEACH:      scene_beach(); break;
    case BACKDROP_UNDERWATER: scene_underwater(); break;
    case BACKDROP_SMILEY:     scene_smiley(); break;
    default:                  scene_pills(); break;
    }
}
static struct {
    SDL_Texture *texture;
    SDL_Renderer *renderer;
    int key,w,h,failed;
} backgrounds[2];
#define g_bd_tex backgrounds[screen_index].texture
#define g_bd_r backgrounds[screen_index].renderer
#define g_bd_key backgrounds[screen_index].key
#define g_bd_w backgrounds[screen_index].w
#define g_bd_h backgrounds[screen_index].h
#define g_bd_fail backgrounds[screen_index].failed
            /* the painted background, SCREEN_W x SCREEN_H */


void ui_backdrop_lost(void) { g_bd_key = -1; }   /* SDL_RENDER_TARGETS_RESET: paint it again */

static int g_halo;                       /* text gets a halo this frame (see text()) */

/* a whole-screen background */
static void backdrop(void) {
    g_halo = STYLE == STYLE_GLOSS && g_set.backdrop >= BACKDROP_BEACH;    /* the busy scenes: text gets a halo */
    if (STYLE == STYLE_GLOSS) {
        int key = g_skin_gen * NBACKDROPS + g_set.backdrop;
        if (g_bd_r != R || g_bd_w != SCREEN_W || g_bd_h != SCREEN_H) {      /* new renderer or size: a new texture */
            if (g_bd_tex && g_bd_r == R) SDL_DestroyTexture(g_bd_tex);   /* (another renderer's texture died with it) */
            g_bd_tex = NULL; g_bd_r = R; g_bd_w = SCREEN_W; g_bd_h = SCREEN_H; g_bd_key = -1; g_bd_fail = 0;
        }
        if (!g_bd_tex && !g_bd_fail) {
            g_bd_tex = SDL_RenderTargetSupported(R) ? SDL_CreateTexture(R, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, SCREEN_W, SCREEN_H) : NULL;
            if (g_bd_tex) SDL_SetTextureBlendMode(g_bd_tex, SDL_BLENDMODE_NONE);   /* opaque: the cheapest copy */
            else g_bd_fail = 1;
        }
        if (!g_bd_tex) { backdrop_paint(); return; }                    /* no render targets: paint every frame */
        if (key != g_bd_key) {
            SDL_Texture *was = SDL_GetRenderTarget(R);
            if (SDL_SetRenderTarget(R, g_bd_tex) == 0) {
                col(BG); SDL_RenderClear(R);
                backdrop_paint();
                SDL_SetRenderTarget(R, was);
                g_bd_key = key;
            } else { SDL_DestroyTexture(g_bd_tex); g_bd_tex = NULL; g_bd_fail = 1; backdrop_paint(); return; }
        }
        SDL_RenderCopy(R, g_bd_tex, NULL, NULL);
    } else if (STYLE == STYLE_BEVEL) { col(PANEL); fill(0, 0, SCREEN_W, SCREEN_H); }   /* a window face; the desk shows behind the waveforms */
    else { col(BG); fill(0, 0, SCREEN_W, SCREEN_H); }
}

/* ---- fonts ------------------------------------------------------------- */
enum { F_SEMI, F_BOLD, NFONTS };
#define NSIZES 6
static const int SIZES[NSIZES] = { 13, 15, 17, 20, 24, 30 };
#define ATLAS 1024

typedef struct {
    stbtt_packedchar latin[224];    /* 32..255 */
    stbtt_packedchar ell[1];        /* U+2026 */
    stbtt_packedchar arrows[6];     /* U+2190..2195 */
    stbtt_packedchar shapes[15];    /* U+25B2..25C0 */
    float ascent;
    int   has_arrows, has_shapes;
} FontSize;

static FontSize    g_fs[NFONTS][NSIZES];
static SDL_Texture *atlases[2];
#define g_atlas atlases[screen_index]

/* layout sizes that follow the screen (set in ui_init) */
#define RING_MAX 4096           /* wide layouts: 2 x width + 3 columns at +100 % */
static int g_ring = 2048, wave_heights[2], g_edwave_h = 270, g_dw = 228;
/* Compact layout for short screens (480x320 and alike, drawn at 720x480):
 * slimmer deck headers and mixer, no hint lines on the deck screen (hold
 * SELECT to see them), no drift check in the grid editor. */
static int g_compact, g_hints_on = 1;
#define HDR_H   (g_compact ? 56 : 74)
#define MIX_H   (g_ui.mixmode ? (g_compact ? 124 : 168) : g_compact ? 92 : 116)   /* mixer mode draws it bigger */
#define RING      g_ring
#define g_wave_h wave_heights[screen_index]
#define WAVE_H    g_wave_h       /* deck waveforms: (height - 420) / 2, 150 at 720 */
#define ED_WAVE_H g_edwave_h     /* grid editor: 270 + (height - 720) */
#define OVMAX 1904               /* overview strips are width - 16 (704 at 720) */
#define OVW   (SCREEN_W - 16)

static int size_idx(int px) {
    for (int i = 0; i < NSIZES; i++) if (SIZES[i] >= px) return i;
    return NSIZES - 1;
}

static void textures_reset(void);

int ui_init(SDL_Renderer *r) {
    R = r;
    splash_load(r);
    if (!getenv("OD2_TEST") && !g_ui.splash_until) g_ui.splash_until = SDL_GetTicks() + 3000;
    g_ring = SCREEN_W * 2 + 3 <= 2048 ? 2048 : RING_MAX;
    g_compact = SCREEN_H < 560;
    /* fixed rows: 2 headers, 2 overviews, phase row, mixer, hint bar */
    g_hints_on = g_set.lay_hints;
    g_wave_h = (SCREEN_H - (HDR_H + 2) - 36 - 2 - 28 - 4 - 34 - (HDR_H + 4) - MIX_H - (g_hints_on ? 46 : 0)) / 2;   /* 150 at 720 */
    g_edwave_h = g_compact ? SCREEN_H - 112 - 44 - 46 : 270 + (SCREEN_H - 720);
    g_dw = (SCREEN_W - 36) / 3;
    if (g_ui.zoom <= 0) g_ui.zoom = 6.f;
    if (g_skin < 0) ui_apply_look();
    textures_reset();
    /* Font sizes are independent of the window dimensions. */
    if (g_atlas) return 0;
    unsigned char *bmp = calloc(ATLAS * ATLAS, 1);
    stbtt_pack_context pc;
    if (!stbtt_PackBegin(&pc, bmp, ATLAS, ATLAS, 0, 1, NULL)) return -1;
    stbtt_PackSetOversampling(&pc, 2, 1);
    const unsigned char *data[NFONTS] = { font_semibold, font_bold };
    for (int f = 0; f < NFONTS; f++) {
        stbtt_fontinfo info;
        stbtt_InitFont(&info, data[f], stbtt_GetFontOffsetForIndex(data[f], 0));
        int asc, desc, gap; stbtt_GetFontVMetrics(&info, &asc, &desc, &gap);
        for (int s = 0; s < NSIZES; s++) {
            FontSize *fs = &g_fs[f][s];
            fs->ascent = asc * stbtt_ScaleForPixelHeight(&info, SIZES[s]);
            fs->has_arrows = stbtt_FindGlyphIndex(&info, 0x2190) != 0;
            fs->has_shapes = stbtt_FindGlyphIndex(&info, 0x25B2) != 0;
            stbtt_pack_range rg[4] = {
                { (float)SIZES[s], 32, NULL, 224, fs->latin, 0, 0 },
                { (float)SIZES[s], 0x2026, NULL, 1, fs->ell, 0, 0 },
                { (float)SIZES[s], 0x2190, NULL, 6, fs->arrows, 0, 0 },
                { (float)SIZES[s], 0x25B2, NULL, 15, fs->shapes, 0, 0 },
            };
            if (!stbtt_PackFontRanges(&pc, data[f], 0, rg, 4)) od2_log("ui: atlas full at font %d size %d", f, SIZES[s]);
        }
    }
    stbtt_PackEnd(&pc);
    Uint32 *px = malloc(ATLAS * ATLAS * 4);
    for (int i = 0; i < ATLAS * ATLAS; i++) px[i] = ((Uint32)bmp[i] << 24) | 0xFFFFFF;
    free(bmp);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
    g_atlas = SDL_CreateTexture(R, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, ATLAS, ATLAS);
    if (!g_atlas) { free(px); return -1; }
    SDL_UpdateTexture(g_atlas, NULL, px, ATLAS * 4);
    SDL_SetTextureBlendMode(g_atlas, SDL_BLENDMODE_BLEND);
    free(px);
    SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_BLEND);
    return 0;
}

static unsigned utf8_next(const char **s) {
    const unsigned char *p = (const unsigned char *)*s;
    unsigned c = *p++;
    if (c >= 0xF0 && p[0] && p[1] && p[2]) { c = (c & 7) << 18 | (p[0] & 63) << 12 | (p[1] & 63) << 6 | (p[2] & 63); p += 3; }
    else if (c >= 0xE0 && p[0] && p[1]) { c = (c & 15) << 12 | (p[0] & 63) << 6 | (p[1] & 63); p += 2; }
    else if (c >= 0xC0 && p[0]) { c = (c & 31) << 6 | (p[0] & 63); p += 1; }
    *s = (const char *)p;
    return c;
}

static stbtt_packedchar *glyph(FontSize *fs, unsigned cp) {
    if (cp >= 32 && cp < 256) return &fs->latin[cp - 32];
    if (cp == 0x2026) return &fs->ell[0];
    if (cp >= 0x2190 && cp <= 0x2195 && fs->has_arrows) return &fs->arrows[cp - 0x2190];
    if (cp >= 0x25B2 && cp <= 0x25C0 && fs->has_shapes) return &fs->shapes[cp - 0x25B2];
    return &fs->latin['?' - 32];
}

static float text_w(int font, int px, const char *s) {
    FontSize *fs = &g_fs[font][size_idx(px)];
    float w = 0;
    while (*s) w += glyph(fs, utf8_next(&s))->xadvance;
    return w;
}

/* ---- batched text ------------------------------------------------------
 * Every glyph of a frame goes into one vertex buffer (colour per vertex) and
 * is drawn with a single SDL_RenderGeometry call: ~400 glyphs become one GPU
 * draw instead of ~60 colour-state changes interleaved with fills. Text is
 * always the top layer, so drawing it last changes nothing on screen; the
 * one overlay drawn above text (the toast) flushes the batch first. */
#define TQ_MAX 2048
static SDL_Vertex g_tv[TQ_MAX * 4];
static int        g_ti[TQ_MAX * 6];
static int        g_tn;

static void text_flush(void) {
    if (!g_tn) return;
    if (!g_ti[5]) for (int i = 0; i < TQ_MAX; i++) {
        int v = i * 4, *ix = g_ti + i * 6;
        ix[0] = v; ix[1] = v + 1; ix[2] = v + 2; ix[3] = v + 2; ix[4] = v + 1; ix[5] = v + 3;
    }
    SDL_RenderGeometry(R, g_atlas, g_tv, g_tn * 4, g_ti, g_tn * 6);
    g_tn = 0;
}

/* draws s with its top-left at (x, y); returns the advance */
static float text_quads(int font, int px, float x, float y, Col c, const char *s) {
    FontSize *fs = &g_fs[font][size_idx(px)];
    float x0 = x, base = y + fs->ascent;
    const float ia = 1.f / ATLAS;
    SDL_Color vc = { c.r, c.g, c.b, c.a };
    while (*s) {
        stbtt_packedchar *g = glyph(fs, utf8_next(&s));
        if (g->x1 > g->x0 && g->y1 > g->y0) {
            if (g_tn == TQ_MAX) text_flush();
            SDL_Vertex *v = g_tv + g_tn * 4;
            float l = x + g->xoff, t = base + g->yoff, r = x + g->xoff2, b = base + g->yoff2;
            float u0 = g->x0 * ia, v0 = g->y0 * ia, u1 = g->x1 * ia, v1 = g->y1 * ia;
            v[0] = (SDL_Vertex){ { l, t }, vc, { u0, v0 } };
            v[1] = (SDL_Vertex){ { r, t }, vc, { u1, v0 } };
            v[2] = (SDL_Vertex){ { l, b }, vc, { u0, v1 } };
            v[3] = (SDL_Vertex){ { r, b }, vc, { u1, v1 } };
            g_tn++;
        }
        x += g->xadvance;
    }
    return x - x0;
}

/* Text over a busy background (BEACH, UNDERWATER, SMILEY: backdrop() turns
 * g_halo on) gets a soft halo of the palette's background, as Vista put a
 * glow behind title text on glass: four offset copies queued in the same
 * batch, so no extra draw calls. */
static float text(int font, int px, float x, float y, Col c, const char *s) {
    if (g_halo) {
        static const float O[4][2] = { { -1, -1 }, { 1, -1 }, { -1, 1 }, { 1, 1 } };
        Col h = BG; h.a = (Uint8)(150 * c.a / 255);
        for (int k = 0; k < 4; k++) text_quads(font, px, x + O[k][0], y + O[k][1], h, s);
    }
    return text_quads(font, px, x, y, c, s);
}
static void text_r(int font, int px, float xr, float y, Col c, const char *s) { text(font, px, xr - text_w(font, px, s), y, c, s); }
static void text_c(int font, int px, float xc, float y, Col c, const char *s) { text(font, px, xc - text_w(font, px, s) / 2, y, c, s); }

/* fit to max width with an ellipsis */
/* one pass: measure as we go and cut where the text plus an ellipsis fits */
static void text_fit(int font, int px, float x, float y, float maxw, Col c, const char *s) {
    FontSize *fs = &g_fs[font][size_idx(px)];
    float ell = glyph(fs, 0x2026)->xadvance, w = 0;
    const char *q = s, *cut = NULL;
    while (*q) {
        const char *at = q;
        float a = glyph(fs, utf8_next(&q))->xadvance;
        if (!cut && w + a + ell > maxw) cut = at;     /* last place an ellipsis still fits */
        w += a;
        if (w > maxw && cut) break;
    }
    if (w <= maxw || !cut) { text(font, px, x, y, c, s); return; }
    char buf[512]; size_t n = (size_t)(cut - s); if (n > 500) n = 500;
    memcpy(buf, s, n); memcpy(buf + n, "\xE2\x80\xA6", 4);
    text(font, px, x, y, c, buf);
}

static float pill(float x, float y, const char *s, Col bg, Col fg) {
    float w = text_w(F_SEMI, 13, s) + 12;
    col(bg); fill((int)x, (int)y, (int)w, 17);
    text(F_SEMI, 13, x + 6, y + 1, fg, s);
    return w + 5;
}

void ui_toast_for(Uint32 ms, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    vsnprintf(g_ui.toast, sizeof g_ui.toast, fmt, ap);
    va_end(ap);
    g_ui.toast_until = SDL_GetTicks() + ms;
    if (g_eng.offline) od2_log("toast %s (%u ms)", g_ui.toast, (unsigned)ms);
}

void ui_toast(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    vsnprintf(g_ui.toast, sizeof g_ui.toast, fmt, ap);
    va_end(ap);
    g_ui.toast_until = SDL_GetTicks() + 1600;
}

static void fmt_time(char *b, size_t n, double s, int sign) {
    if (s < 0) s = 0;
    int m = (int)(s / 60); double r = s - m * 60;
    snprintf(b, n, "%s%02d:%04.1f", sign ? "-" : "", m, r);
}

/* ---- waveform helpers --------------------------------------------------- */

static const float BANDG[NBANDS] = { 1.0f, 0.8f, 0.55f };
static int band_h(uint8_t v, float gain, int half) {
    float h = v / 255.f * gain;
    if (h > 1) h = 1;
    return (int)(h * half);
}

/* One waveform column into a pixel buffer: bands centred on cy, high on top.
 * Same picture the old per-frame rectangles drew, built once. */
static void wave_column(Uint32 *p, int pitch, int h, int cy, int half, const uint8_t m[NBANDS], float gain) {
    int hl = band_h(m[0], gain * BANDG[0], half), hm = band_h(m[1], gain * BANDG[1], half), hh = band_h(m[2], gain * BANDG[2], half);
    Uint32 cb = argb(BG), cl = argb(LINE), c0 = argb(W_LOW), c1 = argb(W_MID), c2 = argb(W_HIGH);
    for (int y = 0; y < h; y++) {
        int d = y > cy ? y - cy : cy - y;
        Uint32 c = d <= hh ? c2 : d <= hm ? c1 : d <= hl ? c0 : (d == 0 ? cl : cb);
        p[y * pitch] = c;
    }
}

/* Stem lanes: the waveform split in four rows, top to bottom vocals, drums,
 * bass, other -- each row its stem's level, mirrored around the row's centre.
 * Colours come from the skin: bass the low band's, drums the mid's, vocals
 * the high's, other the HPF colour. A muted stem's row turns grey. */
static Col lane_col(int st) { return st == STEM_VOC ? W_HIGH : st == STEM_DRM ? W_MID : st == STEM_BAS ? W_LOW : HPFC; }
static void lane_column(Uint32 *p, int pitch, int h, const uint8_t lv[NSTEMS], int muted) {
    Uint32 cb = argb(BG), cl = argb(LINE);
    for (int st = 0; st < NSTEMS; st++) {
        int y0 = h * st / NSTEMS, y1 = h * (st + 1) / NSTEMS, lh = y1 - y0, cy = y0 + lh / 2;
        int half = lh / 2 - 1; if (half < 1) half = 1;
        int a = lv[st] * half / 255;
        Uint32 c = (muted >> st & 1) ? cl : argb(lane_col(st));
        for (int y = y0; y < y1; y++) {
            int d = y > cy ? y - cy : cy - y;
            p[y * pitch] = d <= a && lv[st] > 6 ? c : (y == y0 && st ? cl : cb);
        }
    }
}

/* ---- GPU caches ---------------------------------------------------------
 * The scrolling waveforms live in a ring texture per deck, indexed by
 * absolute pixel column at the current zoom. A frame only computes the few
 * columns that scrolled in and uploads them; drawing is two textured quads
 * at a sub-pixel offset, so the scroll is perfectly even. */
/* 2048 slots: enough for a full screen even at +100 % tempo, where the
 * waveform is drawn squeezed to half width (see ring_draw). */

typedef struct {
    SDL_Texture *tex;
    Uint32  *px;                 /* h rows x RING columns */
    int      h, stride;
    int64_t tag[RING_MAX];
    int     comp[RING_MAX];      /* wave columns available when computed */
    uint8_t dirty[RING_MAX];
    const Track *t; unsigned serial; float zoom; int gen;
    int lanes;                   /* -1 the 3-band waveform, else stem lanes (bits: muted stems) */
} WaveRing;
static WaveRing rings[2][3];
#define g_wr rings[screen_index]         /* deck A, deck B, grid editor */

typedef struct {
    SDL_Texture *tex;
    Uint32 px[32 * OVMAX];
    const Track *t; unsigned serial; int cols, key, gen; Uint32 at;
} OvTex;
static OvTex strips[2][3];
typedef struct { SDL_Texture *texture; CoverArt last; } CoverTexture;
static CoverTexture covers[2][2];
#define g_ovt strips[screen_index]

/* SDL destroys renderer-owned textures when the second window closes. */
static void clear_second_drift(void);
void ui_drop_second(void) {
    clear_second_drift();
    for (int k=0;k<3;k++) free(rings[1][k].px);
    memset(rings[1],0,sizeof rings[1]);
    memset(strips[1],0,sizeof strips[1]);
    memset(covers[1],0,sizeof covers[1]);
    memset(&backgrounds[1],0,sizeof backgrounds[1]);
    atlases[1]=NULL;
    ui_screen(0);
}

static void textures_reset(void) {
    for (int k = 0; k < 3; k++) {
        WaveRing *w = &g_wr[k];
        if (w->tex) SDL_DestroyTexture(w->tex);
        if (g_ovt[k].tex) SDL_DestroyTexture(g_ovt[k].tex);
        if (k == 1 && layout_single_deck()) {
            free(w->px); memset(w,0,sizeof *w); g_ovt[k].tex = NULL;
            continue;
        }
        int nh = k == 2 ? ED_WAVE_H : WAVE_H;
        if (!w->px || nh != w->h || w->stride != RING) { free(w->px); w->px = calloc((size_t)nh * RING, sizeof(Uint32)); }
        w->h = nh; w->stride = RING;
        memset(w->dirty,0,sizeof w->dirty);
        w->tex = SDL_CreateTexture(R, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, RING, w->h);
        g_ovt[k].tex = SDL_CreateTexture(R, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, OVW, 32);
        if (w->tex) { SDL_SetTextureBlendMode(w->tex, SDL_BLENDMODE_NONE); SDL_SetTextureScaleMode(w->tex, SDL_ScaleModeLinear); }
        if (g_ovt[k].tex) SDL_SetTextureBlendMode(g_ovt[k].tex, SDL_BLENDMODE_NONE);
        w->t = NULL; w->gen = -1;
        g_ovt[k].t = NULL; g_ovt[k].gen = -1;
    }
}

/* Upload the changed column spans. Each span is packed into a tight buffer
 * first: with a pitch that matches the rect, SDL's GLES2 backend hands it
 * straight to glTexSubImage2D instead of allocating and copying every call. */
static void ring_upload(WaveRing *w) {
    static Uint32 *stage; static size_t stage_n;
    for (int s = 0; s < RING; ) {
        if (!w->dirty[s]) { s++; continue; }
        int e = s; while (e < RING && w->dirty[e]) { w->dirty[e] = 0; e++; }
        int cw = e - s;
        size_t need = (size_t)cw * w->h;
        if (need > stage_n) { free(stage); stage = malloc(need * 4); stage_n = stage ? need : 0; }
        SDL_Rect rc = { s, 0, cw, w->h };
        if (stage) {
            for (int y = 0; y < w->h; y++) memcpy(stage + (size_t)y * cw, w->px + (size_t)y * RING + s, (size_t)cw * 4);
            SDL_UpdateTexture(w->tex, &rc, stage, cw * 4);
        } else SDL_UpdateTexture(w->tex, &rc, w->px + s, RING * 4);
        s = e;
    }
}

/* Draw a track's scrolling waveform centred on pos (seconds).
 * Columns are built once at the zoom's pixel rate and cached by absolute
 * column; tempo only changes how wide they are drawn. A deck playing at
 * speed s shows its source audio squeezed by 1/s, so two synced decks show
 * their beats at the same screen spacing across the whole width -- not just
 * at the playhead. Source time t lands at x = cx + (t - pos) * pps / speed. */
static void ring_draw(WaveRing *w, const Track *t, double pos, float zoom, double speed, int y0, int lanes) {
    const int cx = SCREEN_W / 2, h = w->h, half = h / 2 - 2;
    double spp = zoom / SCREEN_W, pps = SCREEN_W / zoom;
    int cols = lanes >= 0 ? atomic_load_explicit(&((Track *)t)->swave_cols, memory_order_acquire)
                          : atomic_load_explicit(&((Track *)t)->wave_cols, memory_order_acquire);
    float gain = t->wave_gain;
    if (w->t != t || w->serial != t->serial || w->zoom != zoom || w->gen != g_skin_gen || w->lanes != lanes) {
        for (int s = 0; s < RING; s++) w->tag[s] = INT64_MIN;
        w->t = t; w->serial = t->serial; w->zoom = zoom; w->gen = g_skin_gen; w->lanes = lanes;
    }
    double P = pos * pps;                              /* playhead, absolute source pixels */
    int64_t X0 = (int64_t)floor(P - cx * speed);
    int N = (int)ceil(SCREEN_W * speed) + 3; if (N > RING) N = RING;
    for (int i = 0; i < N; i++) {
        int64_t X = X0 + i;
        int s = (int)(((X % RING) + RING) % RING);
        if (w->tag[s] == X && (w->comp[s] < 0 || w->comp[s] >= cols)) continue;
        int c0 = (int)floor(X * spp * WAVE_CPS), c1 = (int)floor((X + 1) * spp * WAVE_CPS);
        if (c1 <= c0) c1 = c0 + 1;
        if (lanes >= 0) {
            uint8_t lv[NSTEMS] = { 0 };
            for (int c = c0 < 0 ? 0 : c0; c < c1 && c < cols; c++)
                for (int st = 0; st < NSTEMS; st++) if (t->swave[c * NSTEMS + st] > lv[st]) lv[st] = t->swave[c * NSTEMS + st];
            lane_column(w->px + s, RING, h, lv, lanes);
        } else {
            uint8_t m[NBANDS] = { 0, 0, 0 };
            for (int c = c0 < 0 ? 0 : c0; c < c1 && c < cols; c++)
                for (int b = 0; b < NBANDS; b++) if (t->wave[c * NBANDS + b] > m[b]) m[b] = t->wave[c * NBANDS + b];
            wave_column(w->px + s, RING, h, h / 2, half, m, gain);
        }
        w->tag[s] = X; w->comp[s] = c1 > cols && c0 >= 0 ? cols : -1;
        w->dirty[s] = 1;
    }
    ring_upload(w);
    if (!w->tex) return;
    int s0 = (int)(((X0 % RING) + RING) % RING);
    float k = (float)(1.0 / speed);
    float fx = (float)(cx + ((double)X0 - P) / speed);
    int first = RING - s0 < N ? RING - s0 : N;
    SDL_Rect sr = { s0, 0, first, h };
    SDL_FRect dr = { fx, (float)y0, first * k, (float)h };
    SDL_RenderCopyF(R, w->tex, &sr, &dr);
    if (first < N) {
        SDL_Rect sr2 = { 0, 0, N - first, h };
        SDL_FRect dr2 = { fx + first * k, (float)y0, (N - first) * k, (float)h };
        SDL_RenderCopyF(R, w->tex, &sr2, &dr2);
    }
}

/* display speed of a deck: its tempo, clamped so WIDE -100 % stays drawable */
static double deck_view_speed(const Deck *d) {
    double s = 1.0 + d->tempo;
    return s < 0.25 ? 0.25 : s;
}

/* ---- deck pieces --------------------------------------------------------- */

static void draw_header(const Deck *d, int y0) {
    const Track *t = d->track;
    Col dc = DECKC[d->id];
    const int cp = g_compact;
    surface(0, y0, SCREEN_W, HDR_H);
    /* badge */
    char L[2] = { (char)('A' + d->id), 0 };
    if (cp) { col(dc); fill(8, y0 + 8, 40, 40); text_c(F_BOLD, 26, 28, y0 + 12, BG, L); }
    else { col(dc); fill(8, y0 + 12, 46, 46); text_c(F_BOLD, 30, 31, y0 + 17, BG, L); }
    const int tx = cp ? 56 : 64;

    char b[64];
    if (!t) {
        text(F_SEMI, cp ? 20 : 24, tx, y0 + (cp ? 4 : 8), FAINT, "No track");
        text(F_SEMI, cp ? 15 : 17, tx, y0 + (cp ? 30 : 38), FAINT, "START to browse");
        return;
    }
    if (cp) {                                   /* title, then "artist" after it in the dim colour */
        float tw = text_w(F_SEMI, 20, t->title[0] ? t->title : "Untitled"), mw = SCREEN_W - 330;
        text_fit(F_SEMI, 20, tx, y0 + 2, mw, TEXT, t->title[0] ? t->title : "Untitled");
        if (t->artist[0] && tw + 40 < mw) text_fit(F_SEMI, 15, tx + tw + 10, y0 + 6, mw - tw - 10, DIM, t->artist);
    } else {
        text_fit(F_SEMI, 24, tx, y0 + 4, SCREEN_W - 370, TEXT, t->title[0] ? t->title : "Untitled");
        text_fit(F_SEMI, 17, tx, y0 + 32, SCREEN_W - 370, DIM, t->artist[0] ? t->artist : "");
    }

    /* pills */
    float px = tx; float py = y0 + (cp ? 32 : 54);
    int an = atomic_load(&((Track *)t)->analysed);
    int st = atomic_load(&((Track *)t)->decode_state);
    const Deck *other = &g_eng.deck[!d->id];
    if (g_eng.pfl[d->id]) px += pill(px, py, "HP CUE", LOOPC, BG);
    if (d->play_wait) px += pill(px, py, "WAIT BEAT", (SDL_GetTicks() / 150) & 1 ? dc : LINE, (SDL_GetTicks() / 150) & 1 ? BG : TEXT);
    if (d->sync) px += pill(px, py, "SYNC", dc, BG);
    else if (other->sync && deck_has_grid(d)) px += pill(px, py, "MASTER", LINE, TEXT);
    if (d->keylock) px += pill(px, py, "MT", MTC, TEXT);
    if (d->hpf_lock) { snprintf(b, sizeof b, "HPF %d", (int)g_eng.hpf_hz); px += pill(px, py, b, HPFC, BG); }
    if (g_ui.fx_lock[d->id][0]) px += pill(px, py, "UP LOCK", LOOPC, BG);
    if (g_ui.fx_lock[d->id][1]) px += pill(px, py, "DN LOCK", LOOPC, BG);
    if (g_set.hc_mode[d->id]) {
        int bank = g_ui.hc_bank[d->id];
        px += pill(px, py, bank < 0 ? "HOT CUE" : bank ? "HOT CUE 5-8" : "HOT CUE 1-4", bank < 0 ? LINE : dc, bank < 0 ? TEXT : BG);
    }
    if (d->loop_on) {
        if (d->loop_beats < 1) snprintf(b, sizeof b, "LOOP 1/%g", 1 / d->loop_beats);
        else snprintf(b, sizeof b, "LOOP %g", d->loop_beats);
        px += pill(px, py, b, LOOPC, BG);
    }
    { char kb[48]; key_label(t->key, t->key_det, kb, sizeof kb); if (kb[0]) px += pill(px, py, kb, LINE, TEXT); }
    {   /* stems: on, loading, or why not */
        int ss = atomic_load(&((Track *)t)->stem_state);
        if (ss == STEMS_ON) px += pill(px, py, "STEMS", LOOPC, BG);
        else if (ss == STEMS_LOADING) px += pill(px, py, "STEMS...", LINE, LOOPC);
        else if (ss == STEMS_NO_MEMORY) px += pill(px, py, "STEMS: NO MEMORY", MTC, TEXT);
        else if (ss == STEMS_NO_MATCH) px += pill(px, py, "STEMS DON'T MATCH", MTC, TEXT);
    }
    if (st == 0) px += pill(px, py, "LOADING", LINE, DIM);
    else if (an == 0) px += pill(px, py, "ANALYSING", LINE, DIM);
    else if (an < 0) px += pill(px, py, "NO GRID", LINE, DIM);
    if (st < 0) px += pill(px, py, "LOAD FAILED", MTC, TEXT);

    /* time */
    double len = deck_length(d), pos = g_disp[d->id];
    if (cp) {
        int rx = SCREEN_W - 128;
        if (st == 0) { snprintf(b, sizeof b, "%02d:%02d", (int)(len / 60), (int)len % 60); text_r(F_BOLD, 20, rx, y0 + 4, DIM, b); text_r(F_SEMI, 13, rx, y0 + 30, DIM, "DECODED"); }
        else {
            fmt_time(b, sizeof b, len - pos, 1);
            int warn = len - pos < 30 && d->playing && ((SDL_GetTicks() / 400) & 1);
            text_r(F_BOLD, 20, rx, y0 + 4, warn ? BARC : TEXT, b);
            fmt_time(b, sizeof b, pos, 0);
            text_r(F_SEMI, 13, rx, y0 + 30, DIM, b);
        }
        double bpm = deck_bpm(d);
        if (bpm > 0) snprintf(b, sizeof b, "%.2f", bpm); else snprintf(b, sizeof b, "--.--");
        text_r(F_BOLD, 26, SCREEN_W - 8, y0 + 0, bpm > 0 ? TEXT : FAINT, b);
        snprintf(b, sizeof b, "%+.2f%%", d->tempo * 100);
        text_r(F_SEMI, 15, SCREEN_W - 8, y0 + 32, fabs(d->tempo) < 0.00005 ? DIM : TEXT, b);
        snprintf(b, sizeof b, "\xC2\xB1%.0f", d->range * 100);
        text_r(F_SEMI, 13, SCREEN_W - 8 - text_w(F_SEMI, 15, "+0.00%") - 6, y0 + 34, FAINT, b);
        return;
    }
    if (st == 0) {
        snprintf(b, sizeof b, "%02d:%02d", (int)(len / 60), (int)len % 60);
        text_r(F_SEMI, 15, SCREEN_W - 164, y0 + 10, DIM, "DECODED");
        text_r(F_BOLD, 24, SCREEN_W - 164, y0 + 28, DIM, b);
    } else {
        fmt_time(b, sizeof b, len - pos, 1);
        int warn = len - pos < 30 && d->playing && ((SDL_GetTicks() / 400) & 1);
        text_r(F_BOLD, 24, SCREEN_W - 164, y0 + 6, warn ? BARC : TEXT, b);
        fmt_time(b, sizeof b, pos, 0);
        text_r(F_SEMI, 15, SCREEN_W - 164, y0 + 36, DIM, b);
    }

    /* tempo block */
    double bpm = deck_bpm(d);
    if (bpm > 0) snprintf(b, sizeof b, "%.2f", bpm); else snprintf(b, sizeof b, "--.--");
    text_r(F_BOLD, 30, SCREEN_W - 8, y0 + 2, bpm > 0 ? TEXT : FAINT, b);
    snprintf(b, sizeof b, "%+.2f%%", d->tempo * 100);
    text_r(F_SEMI, 17, SCREEN_W - 8, y0 + 38, fabs(d->tempo) < 0.00005 ? DIM : TEXT, b);
    snprintf(b, sizeof b, "\xC2\xB1%.0f", d->range * 100);
    text_r(F_SEMI, 13, SCREEN_W - 8 - text_w(F_SEMI, 17, "+0.00%") - 8, y0 + 41, FAINT, b);
    text_r(F_SEMI, 13, SCREEN_W - 8, y0 + 56, FAINT, "BPM");
}

/* Whole-track overview strip (704 x 32 at x 8), cached in a texture.
 * Returns the track length it is scaled to, 0 if nothing to show. */
static void draw_cue_regions(const CueBank *, double, int);
static double overview_strip(int slot, const Track *t, double len, int y0) {
    const int x0 = 8, h = 32, half = h / 2, cy = y0 + half;
    col(BG); fill(0, y0, SCREEN_W, h);
    /* Scale to the whole track as soon as it is known: a cached waveform is
     * complete before decoding is, so use whichever is longer. */
    if (t) {
        double wl = atomic_load(&((Track *)t)->wave_cols) / WAVE_CPS;
        if (atomic_load(&((Track *)t)->analysed) != 0 && wl > len) len = wl;
    }
    col(LINE); SDL_RenderDrawLine(R, x0, cy, x0 + OVW - 1, cy);
    if (!t || len <= 0) return 0;
    /* rebuild the cached picture when the data, length or skin changed;
     * while a track is still streaming in, at most 5 times a second */
    OvTex *ot = &g_ovt[slot];
    int cols = atomic_load_explicit(&((Track *)t)->wave_cols, memory_order_acquire), key = (int)(len * 4);
    Uint32 now = SDL_GetTicks();
    int fresh = ot->t != t || ot->serial != t->serial;
    int changed = fresh || ot->gen != g_skin_gen || ot->cols != cols || ot->key != key;
    if (changed && (fresh || ot->gen != g_skin_gen || now - ot->at > 200)) {
        /* Bin directly into the current renderer's texture. Reusing peaks
         * computed at the old width shifts every transient after a resize. */
        double per = len * WAVE_CPS / OVW;
        for (int x=0; x<OVW; x++) {
            int first=(int)(x*per), end=(int)((x+1)*per);
            if (end<=first) end=first+1;
            uint8_t peak[NBANDS]={0};
            for (int c=first; c<end && c<cols; c++)
                for (int b=0; b<NBANDS; b++)
                    if (t->wave[c*NBANDS+b]>peak[b]) peak[b]=t->wave[c*NBANDS+b];
            wave_column(ot->px+x,OVW,h,half,half-1,peak,t->wave_gain);
        }
        if (ot->tex) SDL_UpdateTexture(ot->tex, NULL, ot->px, OVW * 4);
        ot->t = t; ot->serial = t->serial; ot->gen = g_skin_gen; ot->cols = cols; ot->key = key; ot->at = now;
    }
    SDL_Rect dst = { x0, y0, OVW, h };
    if (ot->tex) SDL_RenderCopy(R, ot->tex, NULL, &dst);
    /* Hotcue regions are drawn over the cached waveform so their theme colors
     * remain visible without rebuilding the expensive overview texture. */
    if (slot < 2) {
        int side=layout_double_multiplayer()?slot:assigned_deck_b();
        draw_cue_regions(remote_library_client()?&remote_decks[side].cues:&g_eng.deck[slot].cues, len, y0);
    }
    return len;
}

static Col hotcue_color(int slot) {
    const Col c[] = { DECKC[0], DECKC[1], LOOPC, BARC, GOOD, MTC, HPFC, W_HIGH };
    return c[slot & 7];
}

static void draw_cue_regions(const CueBank *c, double len, int y0) {
    if (!c || len <= 0) return;
    double p[8]; int n = 0;
    for (int i = 0; i < 8; i++) if (c->mask & (1u << i) && c->hot[i] >= 0 && c->hot[i] < len) p[n++] = c->hot[i];
    for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) if (p[j] < p[i]) { double q = p[i]; p[i] = p[j]; p[j] = q; }
    for (int i = 0; i < 8; i++) if (c->mask & (1u << i) && c->hot[i] >= 0 && c->hot[i] < len) {
        double end = len;
        for (int j = 0; j < n; j++) if (p[j] > c->hot[i]) { end = p[j]; break; }
        int x0 = 8 + (int)(c->hot[i] / len * OVW), x1 = 8 + (int)(end / len * OVW);
        Col hc = hotcue_color(i); hc.a = 72;
        if (x1 > x0) { col(hc); fill(x0, y0 + 2, x1 - x0, 22); }
        col(hotcue_color(i)); fill(x0 - 1, y0, 3, 28);
    }
}

static void draw_overview(const Deck *d, int y0) {
    const int x0 = 8, h = 32;
    const Track *t = d->track;
    double len = overview_strip(layout_single_deck() ? 0 : d->id, t, deck_length(d), y0);
    if (len <= 0) return;
    double pos = g_disp[d->id];
    int play_x = (int)fmin(OVW-1, fmax(0,pos / len * OVW));
    /* played part dimmed */
    cola(BG, 150); fill(x0, y0, play_x, h);
    /* minute ticks */
    cola(FAINT, 200);
    for (int m = 1; m * 60 < len; m++) { int x = x0 + (int)(m * 60 / len * OVW); vline(x, y0 + h - 4, y0 + h - 1); }
    /* loop, cue, playhead */
    if (d->loop_on) {
        int a = x0 + (int)(d->loop_start / t->rate / len * OVW), b = x0 + (int)(d->loop_end / t->rate / len * OVW);
        cola(LOOPC, 90); fill(a, y0, b - a + 1, h);
    }
    for (int i = 0; i < NHOTCUES; i++) {
        if (d->hotcue[i] < 0) continue;
        int hx = x0 + (int)(d->hotcue[i] / len * OVW);
        col(HCC[i]); fill(hx - 1, y0 + h - 9, 3, 9);
    }
    int cx = x0 + (int)(d->cue / t->rate / len * OVW);
    tri(cx - 4, y0, cx + 4, y0, cx, y0 + 6, CUEC);
    col(TEXT); fill(x0 + play_x - 1, y0, 2, h);
}

/* Only the scrolling audio actually visible on the main screen is draggable. */
static SDL_Rect wave_area[2];
static double wave_span[2];
int ui_wave_hit(int x, int y, double *span) {
    SDL_Point p = {x,y};
    for (int k = 0; k < 2; k++) {
        if (SDL_PointInRect(&p, &wave_area[k])) {
            *span = wave_span[k];
            return k;
        }
    }
    return -1;
}

static void draw_wave(const Deck *d, int y0, int h) {
    const int cx = SCREEN_W / 2, cy = y0 + h / 2;
    const Track *t = d->track;
    if (!t) { col(BG); fill(0, y0, SCREEN_W, h); col(LINE); SDL_RenderDrawLine(R, 0, cy, SCREEN_W, cy); }
    int display_id = layout_single_multiplayer() ? assigned_deck_b() : d->id;
    Col dc = DECKC[display_id];
    char L[2] = { (char)('A' + display_id), 0 };
    if (!t) { text(F_BOLD, 20, 8, y0 + 4, FAINT, L); return; }
    /* A single-deck controller always sends stick zero, even on Deck B. */
    int slot = layout_single_deck() ? 0 : d->id;
    if (!screen_index) {
        wave_area[slot] = (SDL_Rect){0, y0, SCREEN_W, h};
        wave_span[slot] = g_ui.zoom * deck_view_speed(d);
    }

    if (fabsf(lum(dc)-lum(BG))<.24f) dc=mixc(dc,lum(BG)<.5f?WHITE_:BLACK_,.6f);
    double pos = g_disp[d->id];
    double speed = deck_view_speed(d);
    double spp = g_ui.zoom / SCREEN_W * speed;         /* source seconds per screen pixel */
    double pps = SCREEN_W / g_ui.zoom / speed;         /* screen pixels per source second */
    /* a stem deck: lanes (Settings > Layout), once the stems' levels are in */
    int lanes = -1;
    if (g_set.lay_lanes && t->stem && t->swave && atomic_load(&((Track *)t)->stem_state) >= STEMS_ON) {
        lanes = 0;
        for (int st = 0; st < NSTEMS; st++) if (d->stem_mute[st] || !(t->stem_mask >> st & 1)) lanes |= 1 << st;
    }
    ring_draw(&g_wr[slot], t, pos, g_ui.zoom, speed, y0, lanes);

    /* beat grid */
    if (deck_has_grid(d)) {
        double per = 60.0 / t->bpm, fb = t->first_beat;
        double tl = pos - cx * spp, tr = pos + (SCREEN_W - cx) * spp;
        long k0 = (long)ceil((tl - fb) / per), k1 = (long)floor((tr - fb) / per);
        for (long k = k0; k <= k1; k++) {
            double bt = fb + k * per;
            if (bt < 0) continue;
            float x = (float)(cx + (bt - pos) * pps);
            int bar = grid_beat_in_bar(k, t->bar_phase) == 0;
            if (bar) {
                col(BARC);
                SDL_FRect m1 = { x - 1, (float)y0, 2, 7 }, m2 = { x - 1, (float)(y0 + h - 7), 2, 7 };
                SDL_RenderFillRectF(R, &m1); SDL_RenderFillRectF(R, &m2);
                cola(BARC, 110); SDL_FRect l = { x - 0.5f, (float)(y0 + 7), 1, (float)(h - 14) }; SDL_RenderFillRectF(R, &l);
            } else {
                /* Keep individual beat lines opaque: the handheld GLES
                 * renderer loses the low-alpha line against bright peaks. */
                col(LINE); SDL_FRect l = { x - 0.5f, (float)y0, 1, (float)h }; SDL_RenderFillRectF(R, &l);
            }
        }
    }
    /* loop region */
    if (d->loop_on) {
        int a = cx + (int)lround((d->loop_start / t->rate - pos) * pps);
        int b = cx + (int)lround((d->loop_end / t->rate - pos) * pps);
        cola(LOOPC, 55); fill(a, y0, b - a, h);
        col(LOOPC); fill(a - 1, y0, 2, h); fill(b - 1, y0, 2, h);
    }
    /* hot cues: a line and a numbered flag */
    for (int i = 0; i < NHOTCUES; i++) {
        if (d->hotcue[i] < 0) continue;
        int hx = cx + (int)lround((d->hotcue[i] - pos) * pps);
        if (hx < -20 || hx > SCREEN_W + 2) continue;
        cola(HCC[i], 210); fill(hx - 1, y0, 2, h);
        col(HCC[i]); fill(hx, y0 + h - 18, 16, 18);
        char n[2] = { (char)('1' + i), 0 };
        text_c(F_BOLD, 14, hx + 8, y0 + h - 18, HC_INK, n);
    }
    /* cue */
    int qx = cx + (int)lround((d->cue / t->rate - pos) * pps);
    if (qx > -8 && qx < SCREEN_W + 8) {
        col(CUEC); vline(qx, y0, y0 + h);
        tri(qx - 6, y0, qx + 6, y0, qx, y0 + 9, CUEC);
    }
    /* playhead */
    col(lum(BG)<.5f?WHITE_:BLACK_); fill(cx - 1, y0, 2, h);
    tri(cx - 7, y0, cx + 7, y0, cx, y0 + 8, dc);
    tri(cx - 7, y0 + h, cx + 7, y0 + h, cx, y0 + h - 8, dc);
    /* deck letter */
    col(dc); fill(0, y0, 4, h);
    text(F_BOLD, 20, 10, y0 + 4, dc, L);
    if (lanes >= 0 && h / NSTEMS >= 18)                 /* lane names on a dark chip, right of the deck letter */
        for (int st = 0; st < NSTEMS; st++) {
            int ly = y0 + h * st / NSTEMS + (h / NSTEMS - 15) / 2;
            int m = lanes >> st & 1;
            cola(BG, 190); fill(30, ly - 1, 34, 17);
            text(F_BOLD, 13, 34, ly, m ? (d->stem_mute[st] ? MTC : FAINT) : lane_col(st), STEM_SHORT[st]);
        }
    if (!d->playing && d->cue_preview == 0 && d->track) {
        float a = fabsf(d->jog);
        if (a > 0.1f) text(F_SEMI, 13, 10, y0 + h - 20, DIM, a > 0.7f ? "SEARCH >>" : "SCRUB");
    }
}

static void draw_phase(int y0) {
    const int h = 26;
    surface(0, y0, SCREEN_W, h);
    for (int k = 0; k < 2; k++) {
        const Deck *d = layout_double_multiplayer() ? &remote_decks[k] : &g_eng.deck[k];
        int side = k ^ assigned_deck_b();
        int x0 = side == 0 ? 10 : SCREEN_W - 10 - 4 * 40;
        int lit = -1;
        if (deck_has_grid(d)) {
            double ph = deck_beat_phase(d);
            lit = grid_beat_in_bar((long)floor(ph), d->track->bar_phase);
        }
        for (int i = 0; i < 4; i++) {
            Col c = i == lit ? (i == 0 ? BARC : DECKC[k]) : LINE;
            if (i == lit && !d->playing) c.a = 140;
            col(c); fill(x0 + i * 40, y0 + 7, 36, 12);
        }
    }
    if (layout_single_deck()) {
        const Deck *local=&g_eng.deck[0];
        char status[64];
        if (link_connected() && g_eng.peer_bpm>0) {
            double beat=g_eng.peer_phase;
            if (g_eng.peer_playing) beat+=(now_seconds()-g_eng.peer_time)*g_eng.peer_bpm/60;
            double err=beat-deck_beat_phase(local);
            err-=floor(err+.5);
            if (link_external()) snprintf(status,sizeof status,"LINK   %.2f BPM    %+.0f ms",g_eng.peer_bpm,err*60000/g_eng.peer_bpm);
            else snprintf(status,sizeof status,"MASTER %c   %.2f BPM   %+.0f ms",
                          'A'+(link_master()?g_set.role:!g_set.role),
                          link_master()?deck_bpm(local):g_eng.peer_bpm,err*60000/g_eng.peer_bpm);
        } else if (layout_single_multiplayer() && peer_guide.valid) snprintf(status,sizeof status,"WAVEFORM PREVIEW");
        else snprintf(status,sizeof status,"%s",link_connected()?"CONNECTED":link_active()?"SEARCHING":layout_single_multiplayer()?"OFFLINE":"BEAT");
        text_c(F_BOLD,15,SCREEN_W/2,y0+4,link_connected()?GOOD:DIM,status);
        return;
    }
    /* phase offset of B against A */
    const Deck *a = &g_eng.deck[0], *b = &g_eng.deck[1];
    int mx0 = 190, mw = SCREEN_W - 380, mcx = mx0 + mw / 2, my = y0 + 13;
    col(LINE); SDL_RenderDrawLine(R, mx0, my, mx0 + mw, my);
    col(FAINT); vline(mcx, y0 + 4, y0 + h - 4);
    if (deck_has_grid(a) && deck_has_grid(b) && a->playing && b->playing) {
        double e = deck_beat_phase(b) - deck_beat_phase(a);
        e -= floor(e + 0.5);
        int x = mcx + (int)(e * 2 * (mw / 2));
        Col c = fabs(e) < 0.02 ? GOOD : (fabs(e) < 0.08 ? LOOPC : BARC);
        col(c); fill(x - 4, y0 + 5, 8, h - 10);
        char t[32];
        double ms = e * 60000.0 / deck_bpm(a);
        if (fabs(e) < 0.02) snprintf(t, sizeof t, "IN PHASE");
        else snprintf(t, sizeof t, "B %+.0f ms", ms);
        text_c(F_SEMI, 13, mcx, y0 + 6, fabs(e) < 0.02 ? GOOD : DIM, t);
    } else {
        text_c(F_SEMI, 13, mcx, y0 + 6, FAINT, "PHASE");
    }
}

/* one effect at depth a, e.g. "HPF 1.2k", "ECHO 1/4"; 0 if it makes no sound */
static int fx_one(char *b, size_t n, int t, float a) {
    if (t == FX_OFF) { snprintf(b, n, "FX OFF"); return 0; }
    if (t == FX_LPF || t == FX_HPF) {
        if (a > 0.97f) { snprintf(b, n, "%s CUT", FX_SHORT[t]); return 1; }
        float cut = fx_filter_hz(t, a);
        if (cut >= 1000) snprintf(b, n, "%s %.1fk", FX_SHORT[t], cut / 1000); else snprintf(b, n, "%s %.0f", FX_SHORT[t], cut);
    } else if (t == FX_ROLL || t == FX_GATE || t == FX_ECHO) {
        float dv = fx_division_of(t, a);
        snprintf(b, n, "%s 1/%d", FX_SHORT[t], (int)lroundf(1.f / dv));
    } else snprintf(b, n, "%s %d%%", FX_SHORT[t], (int)lroundf(a * 100));
    return 1;
}

/* "UP HPF  DN LPF" at rest; the live effect(s) and depth while in use --
 * both when the up and down effects are on together (one of them locked) */
static int fx_label(char *b, size_t n, int k, const float *amt) {
    int up = g_eng.fx_type[k][0], dn = g_eng.fx_type[k][1];
    int on0 = amt[0] >= 0.05f, on1 = amt[1] >= 0.05f;
    if (!on0 && !on1) {
        if (g_set.hc_mode[k]) snprintf(b, n, "U/D HOT CUES");
        else snprintf(b, n, "UP %s  DN %s", FX_SHORT[up], FX_SHORT[dn]);
        return 0;
    }
    char b0[40] = "", b1[40] = "";
    int l0 = on0 ? fx_one(b0, sizeof b0, up, amt[0]) : 0, l1 = on1 ? fx_one(b1, sizeof b1, dn, amt[1]) : 0;
    if (on0 && on1) snprintf(b, n, "%s + %s", b0, b1); else snprintf(b, n, "%s", on0 ? b0 : b1);
    return l0 || l1;
}

static int g_barlab = 13;               /* fader label size: bigger while mixer mode draws the strip */
/* where EQ band / stem i of n sits on deck k's side of the strip, counted
 * from GAIN inwards: deck B's run the other way, the same HI-MID-LOW order
 * on both sides, unless Settings > Layout mirrors the strip */
static int strip_slot(int k, int i, int n) { return k && !g_set.lay_mirror ? n - 1 - i : i; }

/* EQ indicator, centre-zero like the knob it shows: the white tick is 0 dB,
 * up = boost (to +6 dB at the top), down = cut, red cap + label = killed */
static void eq_bar(int x, int y, int w, int h, float knob, int killed, Col c, const char *lab) {
    col(BG); fill(x, y, w, h); col(LINE); frame(x, y, w, h);
    int mid = y + h / 2;
    int kill = killed || knob <= 0.002f;
    if (!kill) {
        float t = (knob - 0.5f) / 0.5f;                     /* -1 .. 1 */
        int len = (int)(fabsf(t) * (h / 2 - 2) + 0.5f);
        if (len > 0) { col(c); if (t > 0) fill(x + 2, mid - len, w - 4, len + 1); else fill(x + 2, mid, w - 4, len + 1); }
    } else { col(BARC); fill(x + 2, y + h - 6, w - 4, 4); }
    col(TEXT); fill(x - 2, mid, w + 4, 1);                  /* 0 dB tick */
    text_c(F_BOLD, g_barlab, x + w / 2.f, y + h + 1, kill ? BARC : DIM, lab);
}

/* stem fader: the stem's level from the bottom (full = as split), in its
 * lane colour; muted: a red cap, red label, the level greyed */
static void stem_bar(int x, int y, int w, int h, float vol, int muted, Col c, const char *lab) {
    col(BG); fill(x, y, w, h); col(LINE); frame(x, y, w, h);
    int len = (int)(vol * (h - 4) + 0.5f);
    if (len > 0) { if (muted) cola(FAINT, 120); else col(c); fill(x + 2, y + h - 2 - len, w - 4, len); }
    if (muted) { col(BARC); fill(x + 2, y + 2, w - 4, 4); }
    text_c(F_BOLD, g_barlab, x + w / 2.f, y + h + 1, muted ? BARC : DIM, lab);
}

/* GAIN meter, centre-zero like the EQ: the bar is the total input gain
 * (auto + GAIN knob, full scale +-12 dB, clamped), the white tick on it the
 * auto part alone, so a knob move shows as the gap between the two. Label
 * turns the deck colour while the knob is off 0 dB, grey "AUTO" when off. */
static void gain_bar(int x, int y, int w, int h, float total, float aut, int on, float trim, Col c) {
    col(BG); fill(x, y, w, h); col(LINE); frame(x, y, w, h);
    int mid = y + h / 2, half = h / 2 - 2;
    float t = total / 12.f; if (t > 1) t = 1; if (t < -1) t = -1;
    int len = (int)(fabsf(t) * half + 0.5f);
    if (len > 0) { cola(c, 150); if (t > 0) fill(x + 2, mid - len, w - 4, len + 1); else fill(x + 2, mid, w - 4, len + 1); }
    col(TEXT); fill(x - 2, mid, w + 4, 1);                  /* 0 dB */
    if (on) {
        float u = aut / 12.f; if (u > 1) u = 1; if (u < -1) u = -1;
        int ay = mid - (int)(u * half + (u > 0 ? 0.5f : -0.5f));
        col(TEXT); fill(x + 1, ay - 1, w - 2, 2);
    }
    int knob = fabsf(trim) >= 0.5f;
    text_c(F_BOLD, g_barlab, x + w / 2.f, y + h + 1, knob ? c : DIM, "GAIN");
}

/* Mixer mode's controls: what the strip shows for the deck, top to bottom
 * like a mixer channel -- HI MID LOW, or the stem faders in their place, then
 * VOL. */
static int strip_stems(int k) { return g_set.lay_stem_faders && deck_stem_mode(k); }
int mixmode_count(int k) { return strip_stems(k) ? NSTEMS + 1 : 4; }
int mixmode_control(int k, int i) {
    int n = mixmode_count(k);
    if (i >= n - 1) return MIXC_VOL;
    if (i < 0) i = 0;
    return strip_stems(k) ? MIXC_VOC + i : MIXC_HI + i;
}
/* its name and value, for mixer mode's readout: "A  MID" and "-4.5 dB";
 * 1 when the control is killed or muted (the value turns red) */
static int mixmode_label(int k, const Deck *d, char *nm, size_t nn, char *val, size_t vn) {
    static const char *NM[] = { "HI", "MID", "LOW", "VOC", "DRM", "BAS", "INS", "VOL" };
    int c = mixmode_control(k, g_ui.mixmode_sel[k]);
    snprintf(nm, nn, "%c  %s", 'A' + k, NM[c]);
    if (c == MIXC_VOL) { snprintf(val, vn, "%d%%", (int)lroundf(d->volume * 100)); return 0; }
    if (c >= MIXC_VOC) {
        int st = c - MIXC_VOC;
        if (d->stem_mute[st]) { snprintf(val, vn, "MUTED"); return 1; }
        snprintf(val, vn, "%d%%", (int)lroundf(d->stem_vol[st] * 100));
        return 0;
    }
    float v = d->eq[c - MIXC_HI];
    if (d->eq_kill[c - MIXC_HI] || v <= 0.002f) { snprintf(val, vn, "KILL"); return 1; }
    snprintf(val, vn, "%+.1f dB", v < 0.5f ? 40.f * log10f(v / 0.5f) : (v - 0.5f) * 12.f);
    return 0;
}

/* a file is being recorded: "REC 0:12:34" with a blinking red square, under
 * the crossfader; draw_rec_badge() where no crossfader is on the screen */
static int g_rec_shown;                                   /* the mixer strip of this frame has it */
static int rec_label(char *b, size_t n, int *blink) {
    if (!rec_active()) return 0;
    RecStatus s; rec_status(&s);
    int t = (int)s.seconds;
    snprintf(b, n, "REC %d:%02d:%02d", t / 3600, t / 60 % 60, t % 60);
    *blink = t % 2 == 0;
    return s.recording;
}

/* The mixer strip. Mixer mode draws it bigger (MIX_H grows, the waveforms
 * give up the room): faders half as big again with bigger labels, and the
 * selected controls' names and values large over the crossfader, in place of
 * the FX / LOOP / KEY LOCK and QUANTIZE lines. */
static SDL_Rect cross_area;
static int cross_drag;
static void draw_mixer(int y0) {
    const int h = MIX_H, cp = g_compact, big = g_ui.mixmode;
    surface(0, y0, SCREEN_W, h);
    col(LINE); SDL_RenderDrawLine(R, 0, y0, SCREEN_W, y0);
    char b[48];
    /* a stem deck shows four stem faders where the EQ was (Settings > Layout):
     * its labels move out by one fader and the crossfader gets shorter */
    int stemv[2], any_stem = 0;
    for (int k = 0; k < 2; k++) { stemv[k] = g_set.lay_stem_faders && deck_stem_mode(k); any_stem |= stemv[k]; }
    /* from the screen edge inwards: VOL, level meter, GAIN, HI MID LOW (or the stems), labels */
#define MZ(v) (big ? (v) * 3 / 2 : (v))
    const int o_fx = MZ(12), w_fx = MZ(14), o_vx = MZ(32), w_vx = MZ(6), o_gn = MZ(48), w_gn = MZ(12),
              o_eq = MZ(74), p_eq = big ? 36 : 22, w_eq = MZ(12);
#undef MZ
    const int ty = y0 + (big ? (cp ? 8 : 10) : cp ? 6 : 8), th = big ? (cp ? 90 : 130) : cp ? 62 : 82;
    const int lr = cp ? 16 : 22, lf = cp ? 13 : 15;
    int o_lab[2];
    for (int k = 0; k < 2; k++)
        o_lab[k] = big ? o_eq + (stemv[k] ? NSTEMS - 1 : 2) * p_eq + w_eq + 16 : stemv[k] ? 162 : 140;
    g_barlab = big ? 15 : 13;
    for (int k = 0; k < 2; k++) {
        const Deck *d = &g_eng.deck[k];
        Col dc = DECKC[k];
        int left = k == 0;
        int fx = left ? o_fx : SCREEN_W - o_fx - w_fx;
        int vx = left ? o_vx : SCREEN_W - o_vx - w_vx;
        col(BG); fill(fx, ty, w_fx, th); col(LINE); frame(fx, ty, w_fx, th);
        int fh = (int)(d->volume * (th - 4));
        col(dc); fill(fx + 2, ty + th - 2 - fh, w_fx - 4, fh);
        text_c(F_BOLD, g_barlab, fx + w_fx / 2.f, ty + th + 1, DIM, "VOL");
        {
            int gx = left ? o_gn : SCREEN_W - o_gn - w_gn;
            gain_bar(gx, ty, w_gn, th, d->gain_ui, d->ag_ui, g_eng.ag_on && d->track && atomic_load(&d->track->loud_ok) == 1, d->trim_db, dc);
        }
        static const char *BL[3] = { "HI", "MID", "LOW" };
        if (stemv[k]) {                                     /* VOC-DRM-BAS-INS, see strip_slot() */
            for (int st = 0; st < NSTEMS; st++) {
                int slot = strip_slot(k, st, NSTEMS);
                int ex = left ? o_eq + slot * p_eq : SCREEN_W - o_eq - slot * p_eq - w_eq;
                int has = d->track && (d->track->stem_mask >> st & 1);
                stem_bar(ex, ty, w_eq, th, has ? d->stem_vol[st] : 0, d->stem_mute[st], lane_col(st), STEM_SHORT[st]);
            }
        } else if (g_set.lay_eq || big)
        for (int bnd = 0; bnd < 3; bnd++) {                 /* HI-MID-LOW, see strip_slot() */
            int slot = strip_slot(k, bnd, 3);
            int ex = left ? o_eq + slot * p_eq : SCREEN_W - o_eq - slot * p_eq - w_eq;
            eq_bar(ex, ty, w_eq, th, d->eq[bnd], d->eq_kill[bnd], dc, BL[bnd]);
        }
        /* vu, decays in the UI */
        float v = g_ui.vu[k];
        float db = v > 1e-5f ? 20 * log10f(v) : -60;
        float lvl = (db + 48) / 48; if (lvl < 0) lvl = 0; if (lvl > 1) lvl = 1;
        col(BG); fill(vx, ty, w_vx, th);
        int segs = 16;
        for (int s = 0; s < segs; s++) {
            float on = (float)(s + 1) / segs <= lvl;
            Col c = s >= segs - 2 ? BARC : s >= segs - 5 ? LOOPC : GOOD;
            cola(c, on ? 255 : 40);
            fill(vx, ty + th - (s + 1) * (th / segs), w_vx, th / segs - 1);
        }
        if (big) {
            /* mixer mode: a frame round the selected control, wide enough for its label */
            static const char *NM[] = { "HI", "MID", "LOW", "VOC", "DRM", "BAS", "INS", "VOL" };
            int c = mixmode_control(k, g_ui.mixmode_sel[k]), x = fx, w = w_fx;
            if (c != MIXC_VOL) {
                int slot = c >= MIXC_VOC ? strip_slot(k, c - MIXC_VOC, NSTEMS) : strip_slot(k, c - MIXC_HI, 3);
                x = left ? o_eq + slot * p_eq : SCREEN_W - o_eq - slot * p_eq - w_eq; w = w_eq;
            }
            int fw = w + 8, tw = (int)text_w(F_BOLD, g_barlab, NM[c]) + 6;
            if (tw > fw) fw = tw;
            int fl = x + w / 2 - fw / 2;
            col(dc); frame(fl, ty - 4, fw, th + g_barlab + 9); frame(fl + 1, ty - 3, fw - 2, th + g_barlab + 7);
            continue;                                       /* the readout over the crossfader stands in for the labels */
        }
        /* labels */
        int lx = left ? o_lab[k] : SCREEN_W - o_lab[k];
        snprintf(b, sizeof b, "CH %c  %d%%", 'A' + k, (int)lroundf(d->volume * 100));
        if (left) text(F_SEMI, lf, lx, ty, dc, b); else text_r(F_SEMI, lf, lx, ty, dc, b);
        int live = fx_label(b, sizeof b, k, d->fx_amt);
        Col fc = live ? TEXT : FAINT;
        /* Fader and stick values are local. Transport flags follow the host. */
        if (layout_double_multiplayer() && remote_decks[k].track) d=&remote_decks[k];
        if (d->hpf_lock) {
            char hb[24]; snprintf(hb, sizeof hb, "  +HPF %d", (int)g_eng.hpf_hz);
            if (!live) snprintf(b, sizeof b, "HPF LOCK %d", (int)g_eng.hpf_hz);
            else strncat(b, hb, sizeof b - strlen(b) - 1);
            fc = HPFC;
        }
        if (left) text(F_SEMI, lf, lx, ty + lr, fc, b); else text_r(F_SEMI, lf, lx, ty + lr, fc, b);
        if (d->loop_beats<=0) snprintf(b,sizeof b,"LOOP OFF");
        else snprintf(b, sizeof b, "LOOP %s%g", d->loop_beats < 1 ? "1/" : "", d->loop_beats < 1 ? 1 / d->loop_beats : d->loop_beats);
        if (left) text(F_SEMI, lf, lx, ty + 2 * lr, d->loop_on ? LOOPC : FAINT, b); else text_r(F_SEMI, lf, lx, ty + 2 * lr, d->loop_on ? LOOPC : FAINT, b);
        snprintf(b, sizeof b, "KEY LOCK %s", d->keylock ? "ON" : "OFF");
        if (left) text(F_SEMI, lf, lx, ty + 3 * lr, d->keylock ? MTC : FAINT, b); else text_r(F_SEMI, lf, lx, ty + 3 * lr, d->keylock ? MTC : FAINT, b);
    }
    g_barlab = 13;
    /* crossfader */
    int xw = SCREEN_W - (any_stem ? 580 : 500), xy = y0 + (cp ? 46 : 64);
    if (big) {
        /* the selected controls, large: deck A's from the left, B's from the right,
         * both values at the biggest size the room between the faders takes */
        char nm[2][16], val[2][16];
        int red[2], x0 = o_lab[0], x1 = SCREEN_W - o_lab[1], cw = x1 - x0;
        for (int k = 0; k < 2; k++) red[k] = mixmode_label(k, &g_eng.deck[k], nm[k], sizeof nm[k], val[k], sizeof val[k]);
        static const int VS[] = { 30, 24, 20, 17 };
        int vs = 17;
        for (int i = cp; i < 4; i++)
            if (text_w(F_BOLD, VS[i], val[0]) + text_w(F_BOLD, VS[i], val[1]) + 24 <= cw) { vs = VS[i]; break; }
        int ns = cp ? 15 : 17, ny = y0 + (cp ? 6 : 8), vy = ny + ns + 4;
        text(F_BOLD, ns, x0, ny, DECKC[0], nm[0]);
        text_r(F_BOLD, ns, x1, ny, DECKC[1], nm[1]);
        text(F_BOLD, vs, x0, vy, red[0] ? BARC : TEXT, val[0]);
        text_r(F_BOLD, vs, x1, vy, red[1] ? BARC : TEXT, val[1]);
        if (xw > cw - 60) xw = cw - 60;
        xy = y0 + (cp ? 74 : 110);
    }
    int xx = (SCREEN_W - xw) / 2;
    if (g_touch && !screen_index && !g_set.dual && !layout_single_deck())
        cross_area = (SDL_Rect){xx, xy-28, xw, 56};
    if (!big || !cp) {
        snprintf(b, sizeof b, "CROSSFADER \xC2\xB7 %s", XCURVE_NAMES[g_eng.xcurve]);
        text_c(F_SEMI, 13, SCREEN_W / 2, big ? y0 + 78 : y0 + (cp ? 4 : 8), FAINT, b);
    }
    if (!big) {
        snprintf(b, sizeof b, "QUANTIZE %s", g_eng.quantize ? "ON" : "OFF");
        text_c(F_SEMI, 13, SCREEN_W / 2, y0 + (cp ? 18 : 26), g_eng.quantize ? DIM : FAINT, b);
    }
    col(BG); fill(xx, xy - 3, xw, 6);
    col(FAINT); vline(xx + xw / 2, xy - 8, xy + 8);
    text(F_BOLD, 17, xx - 18, xy - 11, DECKC[0], "A");
    text(F_BOLD, 17, xx + xw + 8, xy - 11, DECKC[1], "B");
    int kx = xx + (int)(g_eng.xfade * xw);
    col(TEXT); fill(kx - 9, xy - 16, 18, 32);
    col(BG); fill(kx - 1, xy - 12, 2, 24);
    /* master gain: manual + auto */
    {
        float tot = g_eng.master_db + g_eng.mg_auto;
        if (g_eng.mg_on) snprintf(b, sizeof b, "MASTER %+.1f dB  \xC2\xB7  AUTO %+.1f", tot, g_eng.mg_auto);
        else snprintf(b, sizeof b, "MASTER %+.1f dB", tot);
        text_c(F_SEMI, 13, SCREEN_W / 2, big ? y0 + (cp ? 93 : 132) : y0 + (cp ? 68 : 84), fabsf(g_eng.master_db) >= 0.5f ? TEXT : FAINT, b);
    }
    /* the last line: a running recording, load / diagnostics */
    char rec[32]; int blink, rs = cp ? 13 : 15, rec_on = rec_label(rec, sizeof rec, &blink);
    b[0] = 0;
    if (g_set.show_stats) snprintf(b, sizeof b, "DSP %d%%  %d Hz  %.0f fps", (int)(g_eng.cb_load * 100), g_eng.rate, g_ui.fps);
    if (rec_on) {
        int w = 15 + (int)text_w(F_BOLD, rs, rec), all = w + (b[0] ? 14 + (int)text_w(F_SEMI, 13, b) : 0);
        int x = (SCREEN_W - all) / 2, y = y0 + h - 3 - rs;
        if (blink) { col(MTC); fill(x, y + (cp ? 4 : 5), 9, 9); }
        text(F_BOLD, rs, x + 15, y, MTC, rec);
        if (b[0]) text(F_SEMI, 13, x + w + 14, y0 + h - 15, FAINT, b);
        g_rec_shown = 1;
    } else if (b[0]) text_c(F_SEMI, 13, SCREEN_W / 2, y0 + h - 15, FAINT, b);
}

/* ---- hint bar -------------------------------------------------------------------
 * Two lines at the bottom of every screen. On the deck screen they are built
 * from the live button mapping (both layers), so they follow any remap. Labels
 * are the gamepad buttons, or the keyboard keys when the keyboard was used
 * last (g_ui.kb_hints). Fixed screens use templates: @Y, @L1, @SEL, @START,
 * @DPAD, ... become button or key names; [ ... ] is shown on a gamepad only
 * (sticks). */
static const char *const KB_KEY[B_COUNT] = {
    [B_A] = "L", [B_B] = "K", [B_X] = "S", [B_Y] = "A", [B_L1] = "Q", [B_R1] = "O",
    [B_L2] = "W", [B_R2] = "P", [B_SELECT] = "SHIFT", [B_START] = "ENTER", [B_L3] = "Z",
    [B_R3] = "M", [B_UP] = "UP", [B_DOWN] = "DOWN", [B_LEFT] = "LEFT", [B_RIGHT] = "RIGHT",
};
static const char *btn_label(int b) { return g_ui.kb_hints ? KB_KEY[b] : BNAME[b]; }
static const char *fn_label(void) { return g_ui.kb_hints ? "TAB" : "FN"; }      /* the FN layer key */

/* a pair of buttons, first for deck A / left / up, second for deck B / right / down */
static void pair_label(int b1, int b2, char *o, size_t n) {
    const char *dp = g_ui.kb_hints ? "ARROWS" : "D-PAD";
    if (b1 == B_LEFT && b2 == B_RIGHT) snprintf(o, n, "%s L/R", dp);
    else if (b1 == B_UP && b2 == B_DOWN) snprintf(o, n, "%s U/D", dp);
    else snprintf(o, n, "%s/%s", btn_label(b1), btn_label(b2));
}

static void hint_expand(const char *t, char *o, size_t n) {
    static const struct { const char *tok; int b; } TOK[] = {
        { "@START", B_START }, { "@SEL", B_SELECT }, { "@L1", B_L1 }, { "@L2", B_L2 }, { "@L3", B_L3 },
        { "@R1", B_R1 }, { "@R2", B_R2 }, { "@R3", B_R3 }, { "@UP", B_UP }, { "@DOWN", B_DOWN },
        { "@LEFT", B_LEFT }, { "@RIGHT", B_RIGHT }, { "@A", B_A }, { "@B", B_B }, { "@X", B_X }, { "@Y", B_Y },
    };
    size_t k = 0;
    while (*t && k + 1 < n) {
        if (*t == '[' || *t == ']') {
            if (*t == '[' && g_ui.kb_hints) { while (*t && *t != ']') t++; }
            if (*t) t++;
            continue;
        }
        if (*t == '@') {
            const char *w = NULL; size_t tl = 0;
            if (!strncmp(t, "@DPAD", 5)) { w = g_ui.kb_hints ? "ARROWS" : "D-PAD"; tl = 5; }
            else if (!strncmp(t, "@SELECT", 7)) { w = btn_label(B_SELECT); tl = 7; }
            else for (size_t q = 0; q < sizeof TOK / sizeof TOK[0]; q++)
                if (!strncmp(t, TOK[q].tok, strlen(TOK[q].tok))) { w = btn_label(TOK[q].b); tl = strlen(TOK[q].tok); break; }
            if (w) { while (*w && k + 1 < n) o[k++] = *w++; t += tl; continue; }
        }
        o[k++] = *t++;
    }
    o[k] = 0;
}

/* deck functions (A action; B is the same + offset) with their short names */
static const struct { int a; const char *name; int extra; } HINT_DECK[] = {
    { ACT_A_CUE, "cue", 0 }, { ACT_A_PLAY, "play", 0 }, { ACT_A_SYNC, "sync", 0 }, { ACT_A_LOOP, "loop", 0 },
    { ACT_A_LOOP_X2, "loop x2", 0 }, { ACT_A_LOOP_HALF, "loop \xC3\xB7" "2", 0 }, { ACT_A_KEYLOCK, "key lock", 0 },
    { ACT_A_HPF, "HPF lock", 0 }, { ACT_A_PFL, "phones", 0 }, { ACT_A_KILL_HI, "kill HI", 0 },
    { ACT_A_KILL_MID, "kill MID", 0 }, { ACT_A_KILL_LOW, "kill LOW", 0 }, { ACT_A_EQ_RESET, "EQ flat", 0 },
    { ACT_A_TEMPO0, "tempo 0", 1 }, { ACT_A_JUMP_FWD, "+16", 1 }, { ACT_A_JUMP_BACK, "-16", 1 },
};
/* deck-less functions: pairs share a name, singles carry their own */
static const struct { int a1, a2; const char *pair, *n1, *n2; } HINT_GLOB[] = {
    { ACT_XF_LEFT, ACT_XF_RIGHT, "xfade", "xfade A", "xfade B" },
    { ACT_XF_A, ACT_XF_B, "cut", "cut A", "cut B" },
    { ACT_XF_CENTRE, 0, NULL, "centre", NULL },
    { ACT_ZOOM_IN, ACT_ZOOM_OUT, "zoom", "zoom +", "zoom -" },
    { ACT_QUANTIZE, 0, NULL, "quantize", NULL },
    { ACT_MIX_MODE, 0, NULL, "mixer mode", NULL },
};

static int btn_for(int layer, int act) {           /* first button with this action, -1 none */
    if (act <= 0) return -1;
    for (int b = 0; b < B_COUNT; b++) if (g_pad_map[layer][b] == act) return b;
    return -1;
}
static void hcat(char *o, size_t n, const char *sep, const char *item) {
    if (o[0]) strncat(o, sep, n - strlen(o) - 1);
    strncat(o, item, n - strlen(o) - 1);
}

/* the START and FN layers: whatever is on one, deck A's then deck B's, short names */
static int is_stem(int a) {
    switch (a) {
    case ACT_A_STEM_VOC: case ACT_B_STEM_VOC: case ACT_A_STEM_DRM: case ACT_B_STEM_DRM:
    case ACT_A_STEM_BAS: case ACT_B_STEM_BAS: case ACT_A_STEM_INS: case ACT_B_STEM_INS:
    case ACT_A_STEMS_ALL: case ACT_B_STEMS_ALL: return 1;
    }
    return 0;
}
static int is_kill(int a) {
    switch (a) {
    case ACT_A_KILL_HI: case ACT_B_KILL_HI: case ACT_A_KILL_MID: case ACT_B_KILL_MID:
    case ACT_A_KILL_LOW: case ACT_B_KILL_LOW: return 1;
    }
    return 0;
}
static const char *layer_name(int a) {
    switch (a) {
    case ACT_A_STEM_VOC: case ACT_B_STEM_VOC: return "vocals";
    case ACT_A_STEM_DRM: case ACT_B_STEM_DRM: return "drums";
    case ACT_A_STEM_BAS: case ACT_B_STEM_BAS: return "bass";
    case ACT_A_STEM_INS: case ACT_B_STEM_INS: return "other";
    case ACT_A_STEMS_ALL: case ACT_B_STEMS_ALL: return "all stems";
    case ACT_A_KILL_HI: case ACT_B_KILL_HI: return "hi kill";
    case ACT_A_KILL_MID: case ACT_B_KILL_MID: return "mid kill";
    case ACT_A_KILL_LOW: case ACT_B_KILL_LOW: return "low kill";
    case ACT_A_EQ_RESET: case ACT_B_EQ_RESET: return "EQ flat";
    }
    return NULL;
}
static int layer_kills(int layer) {
    for (int b = 0; b < B_COUNT; b++) if (is_kill(g_pad_map[layer][b])) return 1;
    return 0;
}
static void layer_hints(int layer, char *l1, char *l2, size_t n) {
    char ga[300] = "", gb[300] = "", go[400] = "", it[120], k[16], idle[200] = "";
    int stems = 0, kills = 0;
    for (int b = 0; b < B_COUNT; b++) {
        int a = g_pad_map[layer][b];
        if (!a) continue;
        const char *nm = layer_name(a);
        int dk = action_deck(a);
        stems |= is_stem(a); kills |= is_kill(a);
        if (nm && dk >= 0) { snprintf(it, sizeof it, "%s %s", btn_label(b), nm); hcat(dk ? gb : ga, dk ? sizeof gb : sizeof ga, "  ", it); }
        else { snprintf(it, sizeof it, "%s %s", btn_label(b), action_name(a)); hcat(go, sizeof go, "   ", it); }
    }
    const char *key = layer == LAYER_FN ? fn_label() : btn_label(B_START);
    snprintf(k, sizeof k, "%s+  ", key);
    if (stems) hcat(idle, sizeof idle, "  \xC2\xB7  ", "stems mute / come back as you press");
    if (kills) hcat(idle, sizeof idle, "  \xC2\xB7  ", "a kill cuts its band until pressed again");
    snprintf(it, sizeof it, "let %s go to return", key); hcat(idle, sizeof idle, "  \xC2\xB7  ", it);
    snprintf(l1, n, "%s%s%s%s%s%s", k, ga[0] ? "A:  " : "", ga, ga[0] && gb[0] ? "      " : "", gb[0] ? "B:  " : "", gb);
    snprintf(l2, n, "%s%s", go[0] ? k : "", go[0] ? go : idle);
}

static void deck_hints(int layer, char *l1, char *l2, size_t n) {
    if (layer == LAYER_START || layer == LAYER_FN) { layer_hints(layer, l1, l2, n); return; }
    const int off = ACT_B_CUE - ACT_A_CUE, nd = (int)(sizeof HINT_DECK / sizeof HINT_DECK[0]);
    char it[96], ga[300] = "", gb[300] = "";
    l1[0] = l2[0] = 0;
    for (int i = 0; i < nd; i++) {
        int ba = btn_for(layer, HINT_DECK[i].a), bb = btn_for(layer, HINT_DECK[i].a + off);
        if (ba < 0 && bb < 0) continue;
        int pair = layer == 1 || HINT_DECK[i].extra;          /* SELECT layer and extras: "Y/B key lock" */
        if (pair && ba >= 0 && bb >= 0) {
            char pl[40]; pair_label(ba, bb, pl, sizeof pl);
            snprintf(it, sizeof it, "%s %s", pl, HINT_DECK[i].name);
            hcat(HINT_DECK[i].extra ? l2 : l1, n, "   ", it);
        } else if (pair) {
            snprintf(it, sizeof it, "%s %s %s", btn_label(ba >= 0 ? ba : bb), HINT_DECK[i].name, ba >= 0 ? "A" : "B");
            hcat(HINT_DECK[i].extra ? l2 : l1, n, "   ", it);
        } else {
            if (ba >= 0) { snprintf(it, sizeof it, "%s %s", btn_label(ba), HINT_DECK[i].name); hcat(ga, sizeof ga, "  ", it); }
            if (bb >= 0) { snprintf(it, sizeof it, "%s %s", btn_label(bb), HINT_DECK[i].name); hcat(gb, sizeof gb, "  ", it); }
        }
    }
    if (ga[0] || gb[0]) {                                   /* normal layer: "A:  Y cue ...   B:  B cue ..." */
        char d[640];
        snprintf(d, sizeof d, "%s%s%s%s%s", ga[0] ? "A:  " : "", ga, ga[0] && gb[0] ? "      " : "", gb[0] ? "B:  " : "", gb);
        char rest[600]; snprintf(rest, sizeof rest, "%s", l1); snprintf(l1, n, "%s", d);
        if (rest[0]) hcat(l1, n, "   ", rest);
    }
    /* line 2: sticks (gamepad only), deck-less functions, extras, browse */
    char g[600] = "";
    if (!g_ui.kb_hints) {
        if (layer) snprintf(g, sizeof g, "sticks L/R tempo  U/D volume");
        else {
            const char *ud = g_set.hc_mode[0] && g_set.hc_mode[1] ? "hot cues" : g_set.hc_mode[0] ? "A cues B FX" : g_set.hc_mode[1] ? "A FX B cues" : "FX";
            if (g_set.hc_mode[0] || g_set.hc_mode[1]) snprintf(g, sizeof g, "sticks L/R jog  U/D %s  (+START: FX / cues  +SELECT: backspin / FX lock)", ud);
            else snprintf(g, sizeof g, "sticks L/R jog  U/D FX  (+SELECT: backspin / FX lock)");   /* as before hot cues */
        }
    }
    for (size_t i = 0; i < sizeof HINT_GLOB / sizeof HINT_GLOB[0]; i++) {
        int b1 = btn_for(layer, HINT_GLOB[i].a1), b2 = HINT_GLOB[i].a2 ? btn_for(layer, HINT_GLOB[i].a2) : -1;
        if (b1 >= 0 && b2 >= 0) { char pl[40]; pair_label(b1, b2, pl, sizeof pl); snprintf(it, sizeof it, "%s %s", pl, HINT_GLOB[i].pair); hcat(g, sizeof g, "   ", it); }
        else {
            if (b1 >= 0) { snprintf(it, sizeof it, "%s %s", btn_label(b1), HINT_GLOB[i].n1); hcat(g, sizeof g, "   ", it); }
            if (b2 >= 0) { snprintf(it, sizeof it, "%s %s", btn_label(b2), HINT_GLOB[i].n2); hcat(g, sizeof g, "   ", it); }
        }
    }
    if (l2[0]) hcat(g, sizeof g, "   ", l2);
    int bb = btn_for(layer, ACT_BROWSER);
    if (bb >= 0) { snprintf(it, sizeof it, "%s browse", btn_label(bb)); hcat(g, sizeof g, "   ", it); }
    if (!layer) { snprintf(it, sizeof it, "hold %s", btn_label(B_SELECT)); hcat(g, sizeof g, "   ", it); }
    if (!layer && mapping_layer_used(LAYER_START)) { snprintf(it, sizeof it, "hold %s stems", btn_label(B_START)); hcat(g, sizeof g, "   ", it); }
    if (!layer && mapping_layer_used(LAYER_FN) && (g_ui.fn_key || g_ui.kb_hints)) {
        snprintf(it, sizeof it, "hold %s%s", fn_label(), layer_kills(LAYER_FN) ? " kills" : ""); hcat(g, sizeof g, "   ", it);
    }
    snprintf(l2, n, "%s%s", layer ? (g_ui.kb_hints ? "SHIFT+  " : "SEL+  ") : "", g);
    if (layer) { char t[640]; snprintf(t, sizeof t, "%s%s", g_ui.kb_hints ? "SHIFT+  " : "SEL+  ", l1); snprintf(l1, n, "%s", t); }
}

static void draw_pane_hints(int y0, int browser) {
    if (STYLE == STYLE_FLAT) { col(BG); fill(0, y0, SCREEN_W, SCREEN_H - y0); }
    else surface(0, y0, SCREEN_W, SCREEN_H - y0);                 /* glass / a taskbar */
    col(LINE); SDL_RenderDrawLine(R, 0, y0, SCREEN_W, y0);
    /* The two lines only change with the screen, the SELECT layer, the input
     * device or the mapping: build and measure them only then. */
    int screen = g_ed.open && !g_ui.settings ? 1 : g_ui.settings ? 10 + g_ui.sub : browser ? 20 + g_bd.open * 4 + (g_bd.move >= 0) * 2 + (g_bd.open == BD_KEYS && g_desktop) : 8;
    uint32_t key = 2166136261u;
    int hk = -1;                                                  /* a deck's hot cue bank is up */
    for (int k = 0; k < 2 && screen == 8; k++) if (g_ui.hc_bank[k] >= 0) { hk = k; break; }
    int parts[9] = { screen, g_ui.select_held + 2 * g_ui.start_held + 4 * g_ui.fn_held + 8 * g_ui.fn_key + 16 * g_ui.mixmode, g_ui.kb_hints, SCREEN_W, g_set.hc_mode[0], g_set.hc_mode[1],
                     hk, hk >= 0 ? g_ui.hc_bank[hk] : -1 };
    for (int i = 0; i < 9; i++) { key ^= (uint32_t)parts[i]; key *= 16777619u; }
    if (screen == 8) for (int i = 0; i < NLAYERS * B_COUNT; i++) { key ^= (uint32_t)g_pad_map[i / B_COUNT][i % B_COUNT]; key *= 16777619u; }
    static uint32_t ckey; static int cfs, cvalid; static float cw[2]; static char l1[640], l2[640];
    if (!cvalid || key != ckey) {
    const char *t1, *t2;
    if (g_ed.open && !g_ui.settings) {
        if (g_ui.select_held) {
            t1 = "@SEL+  @Y snap to the kicks    @L2 / @R2 BPM \xC3\xB7" "2 / x2    @A round BPM    @UP / @DOWN zoom";
            t2 = "@SEL+  @B undo all changes    @X back to automatic grid    @START quit";
        } else {
            t1 = "@DPAD L/R move grid  U/D BPM   @Y beat on playhead   @A beat 1 here   @X metronome";
            t2 = "[sticks scrub   ]@L1/@R1 1 bar   @L2/@R2 16 bars   @START play   @B back   hold @SELECT";
        }
    } else if (g_ui.settings && g_bd.open == BD_KEYS) {
        if (g_ui.kb_hints) { t1 = "type    BACKSPACE delete"; t2 = "ENTER done    ESC cancel"; }
        else { t1 = "@DPAD move    @A type    @Y space    @X delete"; t2 = "@L1 ABC / abc    @R1 suggestion    @START done    @B cancel"; }
    } else if (g_ui.settings && g_ui.sub == SUB_RECDIR) {
        t1 = "@UP / @DOWN choose    @A or @RIGHT open    @LEFT up a folder"; t2 = "@L1 / @R1 page    @B cancel";
    } else if (g_ui.settings && g_ui.sub == 1) {
        t1 = "@UP / @DOWN choose    @A assign a pad button    @X MIDI learn    @Y clear";
        t2 = "@L1 / @R1 page    @B back (saves)    @SELECT + @START quit";
    } else if (g_ui.settings && g_ui.sub == 3) {
        t1 = "@UP / @DOWN scroll";
        t2 = "@B back    @SELECT + @START quit";
    } else if (g_ui.settings && (g_ui.sub == 2 || g_ui.sub == 4 || g_ui.sub == 5 || g_ui.sub == 6 || g_ui.sub == 7 || g_ui.sub == 8 || g_ui.sub == SUB_FX)) {
        t1 = "@UP / @DOWN choose    @LEFT / @RIGHT change (applies at once)";
        t2 = "@B back (saves)    @SELECT + @START quit";
    } else if (g_ui.settings) {
        t1 = "@L1 / @R1 switch tab    @UP / @DOWN choose    @LEFT / @RIGHT change (applies live)";
        t2 = "@B or @R2 back to BROWSE (saves)    @SELECT + @START quit";
    } else if (browser && g_bd.open == BD_KEYS) {
        if (g_ui.kb_hints) { t1 = "type    BACKSPACE delete"; t2 = "ENTER done    ESC cancel"; }
        else { t1 = "@DPAD move    @A type    @Y space    @X delete"; t2 = "@START done    @B cancel"; }
    } else if (browser && g_bd.open == BD_COLS) {
        t1 = "@UP / @DOWN choose    @LEFT / @RIGHT on / off"; t2 = "@B back (saves)";
    } else if (browser && g_bd.open) {
        t1 = "@UP / @DOWN choose    @A select"; t2 = "@B back";
    } else if (browser && g_bd.move >= 0) {
        t1 = "@UP / @DOWN move the track    @L1 / @R1 10 places"; t2 = "@A drop it here (saves)    @B cancel";
    } else if (browser && g_ui.select_held && !remote_library_client()) {
        t1 = "@SEL+  @L1 / @R1 tab    @UP / @DOWN sort    @LEFT / @RIGHT jump    @Y favorite";
        t2 = "@SEL+  @A menu    @L2 prepare    @B add to playlist    @X remove    @R2 export";
    } else if (browser) {
        t1 = g_set.single==1 ? "@DPAD select    @Y load    @B reference    @L1 / @R1 page" : g_set.single ? "@DPAD select    @LEFT / @RIGHT folders    @L1 / @R1 page    @Y / @B load" : "@DPAD[ / L-STICK] select    @LEFT / @RIGHT folder up / open    @L1 / @R1 page    @Y / @B load A / B";
        t2 = remote_library_client() ? "@L2 GRID EDITOR    @R2 SETTINGS    @START close"
           : layout_single_deck() ? "@X / @A play    @L2 GRID EDITOR    @R2 SETTINGS    hold @SELECT more    @START close"
           : "@X / @A play A / B    @L2 GRID EDITOR    @R2 SETTINGS    hold @SELECT more    @START close";
    } else if (g_ui.mixmode && !g_ui.select_held && !g_ui.start_held && !layout_single_deck()) {
        /* mixer mode: how to pick and set, and the button that ends it */
        static char ex[160];
        int l, bt;
        ex[0] = 0;
        if (mapping_pad_of(ACT_MIX_MODE, &l, &bt))
            snprintf(ex, sizeof ex, "    %s%s exits", l == LAYER_SELECT ? "@SEL + " : l == LAYER_START ? "@START + " : LAYER_PREFIX[l], btn_label(bt));
        t1 = "MIXER MODE    @L1 / @L2 deck A up / down the strip    @R1 / @R2 deck B[    sticks U/D set it, L/R jog]";
        static char t2b[240];
        snprintf(t2b, sizeof t2b, "EQ stops at 0 dB: let go and push again to pass%s", ex);
        t2 = t2b;
    } else if (hk >= 0) {
        int o = g_ui.hc_bank[hk] * 4;
        snprintf(l1, sizeof l1, "DECK %c  HOT CUES %d-%d:    %s %d    %s %d    %s %d    %s %d", 'A' + hk, o + 1, o + 4,
                 btn_label(B_Y), o + 1, btn_label(B_X), o + 2, btn_label(B_B), o + 3, btn_label(B_A), o + 4);
        snprintf(l2, sizeof l2, "tap: set an empty cue / play from it    hold 1 s: clear it");
        t1 = t2 = NULL;
    } else {
        deck_hints(g_ui.select_held ? LAYER_SELECT : g_ui.fn_held ? LAYER_FN : g_ui.start_held ? LAYER_START : LAYER_PLAIN, l1, l2, sizeof l1);
        t1 = t2 = NULL;
    }
    if (t1) { hint_expand(t1, l1, sizeof l1); hint_expand(t2, l2, sizeof l2); }
    cfs = text_w(F_SEMI, 15, l1) > SCREEN_W - 8 || text_w(F_SEMI, 15, l2) > SCREEN_W - 8 ? 13 : 15;
    cw[0] = text_w(F_SEMI, cfs, l1); cw[1] = text_w(F_SEMI, cfs, l2);
    ckey = key; cvalid = 1;
    }
    int fs = cfs;
    Col c = g_ui.select_held || ((g_ui.start_held || g_ui.fn_held || g_ui.mixmode) && screen == 8) ? LOOPC : DIM;
    for (int k = 0; k < 2; k++) {
        const char *l = k ? l2 : l1; float y = y0 + (k ? 23 : 4);
        float w = cw[k];
        if (w <= SCREEN_W - 8) text_c(F_SEMI, fs, SCREEN_W / 2, y, c, l);
        else text_fit(F_SEMI, fs, 4, y, SCREEN_W - 8, c, l);   /* very long custom mapping: cut */
    }
}

static void draw_hints(int y0) { draw_pane_hints(y0, 1); }

/* ---- browser ----------------------------------------------------------- */
/* Layout by logical width: under 900 two-line rows under tabs; 900+ a table
 * with columns; 1200+ the table plus a sidebar of lists. Text size (Settings)
 * already shrinks the logical screen, so it moves a window to a simpler
 * layout by itself. On screens Text size cannot grow (600 lines or fewer)
 * LARGE / LARGEST give the browser bigger rows instead. */

/* mouse hit areas, rebuilt every time the browser is drawn (per screen) */
typedef struct { short x, y, w, h; int kind, arg; } Hit;
static Hit g_hits[2][200];
static int g_nhits[2];
static int g_brows[2] = { 10, 10 };
static void hit(int x, int y, int w, int h, int kind, int arg) {
    int s = screen_index;
    if (g_nhits[s] >= 200) return;
    g_hits[s][g_nhits[s]++] = (Hit){ (short)x, (short)y, (short)w, (short)h, kind, arg };
}
int ui_browser_hit(int x, int y, int *arg) {
    int s = screen_index;
    for (int i = g_nhits[s] - 1; i >= 0; i--) {
        const Hit *h = &g_hits[s][i];
        if (x >= h->x && x < h->x + h->w && y >= h->y && y < h->y + h->h) { if (arg) *arg = h->arg; return h->kind; }
    }
    return HIT_NONE;
}
int ui_browser_rows(void) { return g_brows[0] > 1 ? g_brows[0] - 1 : 1; }

/* a five-point star, filled scanline by scanline (no glyph needed) */
static void star(float cx, float cy, float r, Col c) {
    float px[10], py[10];
    for (int i = 0; i < 10; i++) {
        float a = -1.5707963f + i * 0.62831853f, rr = i % 2 ? r * 0.45f : r;
        px[i] = cx + rr * cosf(a); py[i] = cy + rr * sinf(a);
    }
    col(c);
    for (int y = (int)floorf(cy - r); y <= (int)ceilf(cy + r); y++) {
        float yy = y + 0.5f, xs[10]; int n = 0;
        for (int i = 0; i < 10; i++) {
            int j = (i + 1) % 10;
            if ((yy >= py[i]) != (yy >= py[j])) xs[n++] = px[i] + (yy - py[i]) * (px[j] - px[i]) / (py[j] - py[i]);
        }
        for (int a = 1; a < n; a++) for (int b = a; b > 0 && xs[b - 1] > xs[b]; b--) { float t = xs[b]; xs[b] = xs[b - 1]; xs[b - 1] = t; }
        for (int k = 0; k + 1 < n; k += 2) { SDL_FRect f = { xs[k], (float)y, xs[k + 1] - xs[k], 1 }; SDL_RenderFillRectF(R, &f); }
    }
}
static void sort_tri(int cx, int y, int h, int up, Col c) {            /* a small sort arrow */
    col(c);
    for (int k = 0; k < h; k++) { int w = up ? k : h - 1 - k; fill(cx - w, y + k, 2 * w + 1, 1); }
}
static void tickmark(int x, int y, int s, Col c) {
    col(c);
    for (int k = 0; k < 4; k++) fill(x + k * s / 3, y + k * s / 3, s, s);
    for (int k = 0; k < 9; k++) fill(x + (4 + k) * s / 3, y + (3 - k) * s / 3, s, s);
}
static void icon_folder(int x, int y, float s, Col c, Col inner) {
    col(c); fill(x, y + (int)(15 * s), (int)(12 * s), (int)(4 * s)); fill(x, y + (int)(18 * s), (int)(28 * s), (int)(17 * s));
    col(inner); fill(x + (int)(2 * s), y + (int)(21 * s), (int)(24 * s), (int)(12 * s));
}
static void icon_list(int x, int y, float s, Col c) {
    col(c);
    for (int i = 0; i < 3; i++) fill(x, y + (int)((15 + i * 7) * s), (int)(26 * s), (int)(3 * s));
    fill(x + (int)(20 * s), y + (int)(11 * s), (int)(7 * s), (int)(7 * s));
}
static void icon_plus(int x, int y, float s, Col c) {
    col(c); fill(x + (int)(11 * s), y + (int)(12 * s), (int)(4 * s), (int)(24 * s)); fill(x + (int)s, y + (int)(22 * s), (int)(24 * s), (int)(4 * s));
}
static void icon_up(int x, int y, float s, Col c) {
    col(c);
    int n = (int)(11 * s);
    for (int k = 0; k < n; k++) fill(x + n - k, y + (int)(12 * s) + k, 2 * k + 1, 1);
    fill(x + n - (int)(4 * s), y + (int)(12 * s) + n, (int)(9 * s), (int)(12 * s));
}

/* one row, from the library or the host's (remote) library */
typedef struct {
    const char *title, *artist, *album, *genre, *rel, *path;
    int kind, analysed, pending, played, loaded, fav, stems, grid, damaged, special;
    double bpm, dur; float lufs; char key[48];
} BRow;
enum { SP_NONE, SP_NEW, SP_PREP, SP_HIST, SP_LIST, SP_XML };
static int brow_count(int remote) { return remote ? link_remote_library_count() : g_lib.n; }
static void brow_get(int remote, int i, BRow *r) {
    memset(r, 0, sizeof *r);
    if (remote) {
        const RemoteLibEntry *e = link_remote_library_entry(i);
        r->title = e->title; r->artist = e->artist; r->rel = e->rel; r->path = e->rel; r->album = r->genre = "";
        r->kind = e->kind; r->bpm = e->bpm100 / 100.0; r->analysed = e->bpm100 > 0; r->dur = e->dur;
        if (e->kind == LIB_TRACK && e->key != 0xffffffffu) key_label("", (int)e->key, r->key, sizeof r->key);
        r->fav = !!(e->flags & RL_FAV); r->stems = !!(e->flags & RL_STEMS); r->grid = !!(e->flags & RL_GRID);
        r->damaged = !!(e->flags & RL_DAMAGED); r->played = (int)(e->flags >> 8);
        return;
    }
    const LibEntry *e = &g_lib.e[i];
    r->title = e->title[0] ? e->title : e->rel; r->artist = e->artist; r->album = e->album; r->genre = e->genre;
    r->rel = e->rel; r->path = e->path; r->kind = e->kind;
    if (e->kind == LIB_TRACK) {
        r->analysed = e->state == 1; r->pending = e->state == 0 || e->state == 2; r->bpm = e->bpm; r->dur = e->duration;
        key_label(e->key, e->key_det, r->key, sizeof r->key);
        r->played = library_played(e->path); r->stems = e->stems; r->grid = e->user_grid; r->damaged = e->damaged > 0; r->lufs = e->lufs;
        for (int k = 0; k < 2; k++) if (g_eng.deck[k].track && !strcmp(g_eng.deck[k].track->path, e->path)) r->loaded |= 1 << k;
        r->fav = fav_is(e->path);
    } else if (e->kind == LIB_DIR) {
        if (!strcmp(e->path, VROOT_NEW)) r->special = SP_NEW;
        else if (!strcmp(e->path, VROOT_PREP)) r->special = SP_PREP;
        else if (!strcmp(e->path, VROOT_HIST)) r->special = SP_HIST;
        else if (!strncmp(e->path, VROOT_PL, strlen(VROOT_PL))) r->special = SP_LIST;
        else { size_t l = strlen(e->path); if (l > 4 && !strcasecmp(e->path + l - 4, ".xml")) r->special = SP_XML; else r->fav = fav_is(e->path); }
    }
}

static const char *TAB_LABELS[5] = { "FOLDERS", "FAVORITES", "PLAYLISTS", "PREPARE", "HISTORY" };
static void browser_tabs(int x0, int remote) {
    int fs = SCREEN_W < 680 ? 15 : 17, gap = SCREEN_W < 680 ? 12 : 18, x = x0 + 12;
    if (remote && !link_connected()) { text(F_BOLD, 24, 14, 10, TEXT, "HOST LIBRARY"); return; }
    for (int t = 0; t < 5; t++) {
        float w = text_w(F_BOLD, fs, TAB_LABELS[t]);
        int on = t == (remote ? link_remote_tab() : g_ui.tab);
        text(F_BOLD, fs, x, fs == 17 ? 14 : 16, on ? TEXT : DIM, TAB_LABELS[t]);
        if (on) { col(TEXT); fill(x, 44, (int)w, 3); }
        hit(x - gap / 2, 0, (int)w + gap, 50, HIT_TAB, t);
        x += (int)w + gap;
    }
}
static int tabs_width(void) {
    int fs = SCREEN_W < 680 ? 15 : 17, gap = SCREEN_W < 680 ? 12 : 18; float w = 12;
    for (int t = 0; t < 5; t++) w += text_w(F_BOLD, fs, TAB_LABELS[t]) + gap;
    return (int)w;
}

/* the sidebar (1200+): lists, favorite folders, playlists, folders */
typedef struct { char label[96], count[16], path[1024]; int head, star; Col c; } SideItem;
static SideItem g_side[48];
static int g_nside;
static unsigned g_side_rev;
static Uint32 g_side_at;
const char *ui_browser_side_path(int i) { return i >= 0 && i < g_nside ? g_side[i].path : NULL; }
static void side_add(const char *label, const char *count, const char *path, int head, int st, Col c) {
    if (g_nside >= 48) return;
    SideItem *s = &g_side[g_nside++];
    snprintf(s->label, sizeof s->label, "%s", label); snprintf(s->count, sizeof s->count, "%s", count ? count : "");
    snprintf(s->path, sizeof s->path, "%s", path ? path : ""); s->head = head; s->star = st; s->c = c;
}
static void side_build(void) {
    if (g_nside && g_side_rev == library_revision && SDL_GetTicks() - g_side_at < 3000) return;
    g_side_rev = library_revision; g_side_at = SDL_GetTicks(); g_nside = 0;
    char n[16];
    side_add("LISTS", NULL, NULL, 1, 0, FAINT);
    snprintf(n, sizeof n, "%d", list_count(PREP_LIST)); side_add("PREPARE", n, VROOT_PREP, 0, 0, LOOPC);
    snprintf(n, sizeof n, "%d", library_played_count()); side_add("HISTORY", n, VROOT_HIST, 0, 0, GOOD);
    side_add("FAVORITES", NULL, NULL, 1, 0, FAINT);
    side_add("ALL FAVORITES", NULL, VROOT_FAV, 0, 1, TEXT);
    for (int i = 0; i < fav_count() && g_nside < 26; i++) {
        int folder; const char *p = fav_get(i, &folder);
        if (!folder) continue;
        const char *a = strrchr(p, '/'), *b = strrchr(p, '\\'); const char *s = a > b ? a : b;
        side_add(s && s[1] ? s + 1 : p, NULL, p, 0, 1, TEXT);
    }
    side_add("PLAYLISTS", NULL, NULL, 1, 0, FAINT);
    for (int i = 0; i < plist_count() && g_nside < 44; i++) {
        char p[1024]; snprintf(p, sizeof p, "%s%s", VROOT_PL, plist_name(i));
        snprintf(n, sizeof n, "%d", list_count(plist_name(i)));
        side_add(plist_name(i), n, p, 0, 0, TEXT);
    }
    side_add("+ NEW PLAYLIST", NULL, VROOT_NEW, 0, 0, GOOD);
    side_add("FOLDERS", NULL, NULL, 1, 0, FAINT);
    side_add("MUSIC FOLDERS", NULL, "@d4a/folders", 0, 0, TEXT);
}
static void draw_sidebar(int w, int y0, int y1) {
    side_build();
    if (STYLE == STYLE_FLAT) { col(PANEL); fill(0, y0, w, y1 - y0); } else surface(0, y0, w, y1 - y0);
    col(LINE); fill(w, y0, 1, y1 - y0);
    int y = y0 + 8, v = library_view();
    for (int i = 0; i < g_nside && y + 30 <= y1; i++) {
        const SideItem *s = &g_side[i];
        if (s->head) { text(F_BOLD, 13, 16, y + 9, FAINT, s->label); y += 30; continue; }
        int on = !strcmp(s->path, g_lib.root) || (g_ui.fav_base[0] && !strcmp(s->path, g_ui.fav_base)) ||
                 (!strcmp(s->path, "@d4a/folders") && v == VIEW_FOLDER && !g_ui.fav_base[0]);
        if (on) { selbar(0, y, w, 30); col(TEXT); fill(0, y, 4, 30); }
        int x = 18;
        if (s->star) { star(x + 7, y + 15, 7, LOOPC); x += 20; }
        text_fit(F_SEMI, 17, x, y + 5, w - x - 46, on ? TEXT : s->c.r == TEXT.r && s->c.g == TEXT.g && s->c.b == TEXT.b ? DIM : s->c, s->label);
        if (s->count[0]) text_r(F_SEMI, 15, w - 12, y + 7, FAINT, s->count);
        hit(0, y, w, 30, HIT_SIDE, i);
        y += 31;
    }
}

/* table columns (900+) */
enum { CO_ST, CO_FAV, CO_NUM, CO_TITLE, CO_ARTIST, CO_ALBUM, CO_GENRE, CO_BPM, CO_KEY, CO_TIME, CO_LUFS, CO_TAGS, CO_FILE, NCO };
typedef struct { int id; float w, flex, min; int right, sort; const char *h; float x, wd; } Colm;
static int table_cols(Colm *c, int x0, int x1, int numbered) {
    int n = 0, b = g_set.bcols;
    #define ADD(I, W, F, M, RT, S, H) c[n++] = (Colm){ I, W, F, M, RT, S, H, 0, 0 }
    ADD(CO_ST, 56, 0, 0, 0, SORT_UNPLAYED, "");
    ADD(CO_FAV, 22, 0, 0, 0, -1, "");
    if (numbered) ADD(CO_NUM, 40, 0, 0, 1, -2, "#");
    ADD(CO_TITLE, 0, 3, 170, 0, SORT_TITLE, "TITLE");
    if (b & BC_ARTIST) ADD(CO_ARTIST, 0, 2, 110, 0, SORT_ARTIST, "ARTIST");
    if (b & BC_ALBUM) ADD(CO_ALBUM, 0, 1.5f, 110, 0, -1, "ALBUM");
    if (b & BC_GENRE) ADD(CO_GENRE, 110, 0, 0, 0, -1, "GENRE");
    if (b & BC_FILE) ADD(CO_FILE, 0, 1.5f, 120, 0, SORT_NAME, "FILE");
    if (b & BC_BPM) ADD(CO_BPM, 80, 0, 0, 1, SORT_BPM, "BPM");
    if (b & BC_KEY) ADD(CO_KEY, 96, 0, 0, 1, SORT_KEY, "KEY");
    if (b & BC_TIME) ADD(CO_TIME, 60, 0, 0, 1, SORT_LENGTH, "TIME");
    if (b & BC_LUFS) ADD(CO_LUFS, 62, 0, 0, 1, -1, "LUFS");
    if (b & BC_TAGS) ADD(CO_TAGS, 100, 0, 0, 0, -1, "TAGS");
    #undef ADD
    /* too narrow: drop the low-priority columns first */
    static const int DROP[] = { CO_TAGS, CO_FILE, CO_GENRE, CO_ALBUM, CO_LUFS };
    for (int d = 0; d < 5; d++) {
        float need = 0; for (int i = 0; i < n; i++) need += c[i].w + c[i].min + 10;
        if (need <= x1 - x0) break;
        for (int i = 0; i < n; i++) if (c[i].id == DROP[d]) { memmove(&c[i], &c[i + 1], sizeof *c * (size_t)(n - i - 1)); n--; break; }
    }
    float fixed = 0, flex = 0;
    for (int i = 0; i < n; i++) { fixed += c[i].w + 10; flex += c[i].flex; }
    float free_ = x1 - x0 - fixed; if (free_ < 0) free_ = 0;
    float x = (float)x0 + 4;
    for (int i = 0; i < n; i++) { c[i].x = x; c[i].wd = c[i].w + (flex > 0 ? free_ * c[i].flex / flex : 0); x += c[i].wd + 10; }
    return n;
}

static void draw_empty(int remote, int y) {
    const char *a = "", *b = "";
    char buf[300];
    if (remote) a = !link_connected() ? "CONNECT TO HOST" : link_remote_total() == 0 ? "EMPTY FOLDER" : "RECEIVING HOST LIBRARY";
    else if (g_lib_filter[0]) { snprintf(buf, sizeof buf, "Nothing found for \"%s\"", g_lib_filter); a = buf; b = "SELECT + A: menu, CLEAR THE SEARCH (or LEFT)"; }
    else switch (library_view()) {
        case VIEW_FAV: a = "No favorites yet"; b = "Hold SELECT and press Y on a folder or a track to star it"; break;
        case VIEW_PREP: a = "PREPARE is empty"; b = "Hold SELECT and press L2 on a track to line it up here"; break;
        case VIEW_HIST: a = "Nothing played yet in this set"; b = "A track counts once it has been on the master for 30 s"; break;
        case VIEW_PL: a = "This playlist is empty"; b = "Hold SELECT and press B on a track (or a folder) to add it"; break;
        default:
            a = "No music found";
#ifdef __IPHONEOS__
            b = "In Files, copy tracks to On My iPhone / decks4all / Music";
#else
            snprintf(buf, sizeof buf, "Copy MP3, FLAC or WAV files into %s", g_lib.root[0] ? g_lib.root : "a folder"); b = buf;
#endif
    }
    text_c(F_SEMI, 20, SCREEN_W / 2, y, TEXT, a);
    if (b[0]) text_c(F_SEMI, 15, SCREEN_W / 2, y + 34, DIM, b);
}

static void view_path(char *o, size_t n) {
    switch (library_view()) {
    case VIEW_FAV: snprintf(o, n, "FAVORITE FOLDERS AND TRACKS"); return;
    case VIEW_PLS: snprintf(o, n, "PLAYLISTS  \xC2\xB7  PREPARE, HISTORY AND YOUR LISTS"); return;
    case VIEW_PL: snprintf(o, n, "PLAYLISTS  /  %s", g_lib.root + strlen(VROOT_PL)); return;
    case VIEW_PREP: snprintf(o, n, "PREPARE  \xC2\xB7  TRACKS LINED UP FOR THE SET"); return;
    case VIEW_HIST: snprintf(o, n, "HISTORY  \xC2\xB7  THIS SET, IN PLAY ORDER"); return;
    }
    /* a folder: its last three parts */
    const char *r = g_lib.root, *p = r + strlen(r); int parts = 0;
#ifdef __IPHONEOS__
    const char *music = getenv("OD2_MUSIC");
    if (music && !strncmp(r, music, strlen(music))) r += strlen(music) - strlen("Music");
#endif
    while (p > r) { p--; if ((*p == '/' || *p == '\\') && p[1] && ++parts == 3) { p++; break; } }
    char b[1024]; size_t k = 0;
    for (const char *s = p; *s && k + 6 < sizeof b; s++) {
        if ((*s == '/' || *s == '\\') && s[1]) { memcpy(b + k, "  /  ", 5); k += 5; } else if (*s != '/' && *s != '\\') b[k++] = *s;
    }
    b[k] = 0;
    snprintf(o, n, "%s", r[0] ? b : "ALL DRIVES");
}
static const char *view_sort(void) {
    int v = library_view();
    if (v == VIEW_PLS) return "YOUR ORDER";
    if (v == VIEW_PL || v == VIEW_PREP || v == VIEW_HIST) return g_set.list_sort ? SORT_NAMES[g_set.list_sort - 1] : "LIST ORDER";
    return SORT_NAMES[g_set.sort];
}

/* ---- dialogs ---- */
static void dim_screen(void) { text_flush(); cola(BLACK_, 150); fill(0, 0, SCREEN_W, SCREEN_H); hit(0, 0, SCREEN_W, SCREEN_H, HIT_OUTSIDE, 0); }
static void dlg_panel(int x, int y, int w, int h) {
    if (STYLE == STYLE_FLAT) { col(PANEL); fill(x, y, w, h); col(LINE); frame(x, y, w, h); }
    else surface(x, y, w, h);
    hit(x, y, w, h, HIT_NONE, 0);
}
static void draw_menu_dlg(void) {
    dim_screen();
    int w = SCREEN_W - 60 < 500 ? SCREEN_W - 60 : 500, rh = 44;
    int sub = g_bd.sub[0] != 0, head = sub ? 70 : 52;
    int maxrows = (SCREEN_H - 44 - 40 - head - 44) / rh; if (maxrows < 3) maxrows = 3;
    int rows = g_bd.n < maxrows ? g_bd.n : maxrows;
    if (g_bd.sel < g_bd.scroll) g_bd.scroll = g_bd.sel;
    if (g_bd.sel >= g_bd.scroll + rows) g_bd.scroll = g_bd.sel - rows + 1;
    int h = head + rows * rh + 14, x = (SCREEN_W - w) / 2, y = (SCREEN_H - 44 - h) / 2; if (y < 20) y = 20;
    dlg_panel(x, y, w, h);
    text_fit(F_BOLD, 24, x + 18, y + 12, w - 36, TEXT, g_bd.title);
    if (sub) text_fit(F_SEMI, 15, x + 18, y + 42, w - 36, DIM, g_bd.sub);
    int yy = y + head;
    for (int r = 0; r < rows; r++) {
        int i = g_bd.scroll + r; const BdItem *it = &g_bd.it[i];
        if (i == g_bd.sel) { selbar(x + 6, yy, w - 12, rh - 4); col(TEXT); fill(x + 6, yy, 4, rh - 4); }
        Col c = it->flag & BDF_OFF ? FAINT : it->flag & BDF_DANGER ? MTC : it->flag & BDF_GOOD ? GOOD : TEXT;
        int right = x + w - 20;
        if (it->flag & BDF_ONOFF) { const char *v = it->flag & BDF_ON ? "ON" : "OFF"; text_r(F_BOLD, 17, right, yy + 10, it->flag & BDF_ON ? GOOD : FAINT, v); right -= 50; }
        if (it->flag & BDF_CHECK) { tickmark(right - 22, yy + 17, 3, GOOD); right -= 34; }
        if (it->flag & BDF_SUB) { text_r(F_BOLD, 20, right, yy + 8, DIM, ">"); right -= 22; }
        if (it->hint[0]) { text_r(F_BOLD, 13, right, yy + 14, FAINT, it->hint); right -= (int)text_w(F_BOLD, 13, it->hint) + 12; }
        text_fit(F_SEMI, 20, x + 22, yy + 8, right - x - 30, c, it->label);
        hit(x + 6, yy, w - 12, rh - 4, HIT_ITEM, i);
        yy += rh;
    }
    if (g_bd.n > rows) {                                  /* more below / above */
        int th = rows * rh, bh = th * rows / g_bd.n, by = y + head + (th - bh) * g_bd.scroll / (g_bd.n - rows);
        col(LINE); fill(x + w - 5, y + head, 3, th); col(DIM); fill(x + w - 5, by, 3, bh);
    }
}
static void draw_keys_dlg(void) {
    dim_screen();
    int kw = (SCREEN_W - 80) / BD_KEYCOLS; if (kw > 58) kw = 58;
    int kh = 46, w = kw * BD_KEYCOLS + 40, h = 112 + (BD_KEYROWS + 1) * kh + 16;
    int x = (SCREEN_W - w) / 2, y = (SCREEN_H - 44 - h) / 2; if (y < 10) y = 10;
    dlg_panel(x, y, w, h);
    text(F_BOLD, 20, x + 20, y + 12, TEXT, g_bd.title);
    if (g_bd.file == 1) {                                 /* how the next file will be called */
        char ex[128]; rec_file_example(g_bd.text, ex, sizeof ex);
        float tw = text_w(F_BOLD, 20, g_bd.title), most = w - 60 - tw, ew = text_w(F_SEMI, 17, ex);
        text_fit(F_SEMI, 17, x + w - 20 - (ew < most ? ew : most), y + 14, most, DIM, ex);
    }
    col(BG); fill(x + 20, y + 44, w - 40, 48); col(LINE); frame(x + 20, y + 44, w - 40, 48);
    text_fit(F_SEMI, 24, x + 32, y + 54, w - 70, TEXT, g_bd.text[0] ? g_bd.text : "");
    float cw = text_w(F_SEMI, 24, g_bd.text); if (cw > w - 70) cw = (float)(w - 70);
    if ((SDL_GetTicks() / 500) % 2 == 0) { col(LOOPC); fill(x + 34 + (int)cw, y + 52, 2, 32); }
    int yy = y + 104;
    for (int r = 0; r < BD_KEYROWS; r++) {
        for (int c = 0; c < BD_KEYCOLS; c++) {
            int kx = x + 20 + c * kw, on = g_bd.kr == r && g_bd.kc == c;
            if (on) { selbar(kx + 2, yy + 2, kw - 4, kh - 4); col(TEXT); frame(kx + 2, yy + 2, kw - 4, kh - 4); frame(kx + 3, yy + 3, kw - 6, kh - 6); }
            else { col(BG); fill(kx + 2, yy + 2, kw - 4, kh - 4); col(LINE); frame(kx + 2, yy + 2, kw - 4, kh - 4); }
            char k[2] = { bd_key(r, c), 0 };
            text_c(F_BOLD, 20, kx + kw / 2, yy + 11, TEXT, k);
            hit(kx, yy, kw, kh, HIT_KEY, r * 16 + c);
        }
        yy += kh;
    }
    static const char *ACT[3] = { "SPACE", "DELETE", "DONE" };
    static const int SPAN[3][2] = { { 0, 3 }, { 3, 3 }, { 6, 4 } };
    for (int a = 0; a < 3; a++) {
        int kx = x + 20 + SPAN[a][0] * kw, bw = SPAN[a][1] * kw;
        int on = g_bd.kr == BD_KEYROWS && g_bd.kc >= SPAN[a][0] && g_bd.kc < SPAN[a][0] + SPAN[a][1];
        if (a == 2) { col(GOOD); fill(kx + 2, yy + 4, bw - 4, kh - 6); }
        else if (on) selbar(kx + 2, yy + 4, bw - 4, kh - 6);
        else { col(BG); fill(kx + 2, yy + 4, bw - 4, kh - 6); }
        col(on ? TEXT : LINE); frame(kx + 2, yy + 4, bw - 4, kh - 6); if (on) frame(kx + 3, yy + 5, bw - 6, kh - 8);
        char lab[40];
        if (g_ui.kb_hints) snprintf(lab, sizeof lab, "%s", a == 0 ? "SPACE" : a == 1 ? "BACKSPACE" : "ENTER  DONE");
        else snprintf(lab, sizeof lab, "%s %s", a == 0 ? BNAME[B_Y] : a == 1 ? BNAME[B_X] : BNAME[B_START], ACT[a]);
        text_c(F_BOLD, 17, kx + bw / 2, yy + 14, a == 2 ? BG : TEXT, lab);
        hit(kx, yy, bw, kh, HIT_KEYACT, a);
    }
}

static void draw_browser(void) {
    backdrop();
    g_nhits[screen_index] = 0;
    int remote = remote_library_client();
    int W = SCREEN_W, H = g_sh;
    int table = !g_touch && W >= 900, side = !g_touch && W >= 1200 && !remote;
    int x0 = side ? 236 : 0;
    char b[512];
    /* top bar */
    surface(0, 0, W, 50);
    if (side) text(F_BOLD, 24, 14, 10, TEXT, "BROWSE"); else browser_tabs(0, remote);
    int right = W - 14;
    if (g_desktop || remote || g_touch) {                     /* a mouse / touch close button */
        col(DIM); for (int k = 0; k < 14; k++) { fill(W - 34 + k, 18 + k, 3, 2); fill(W - 34 + k, 31 - k, 3, 2); }
        hit(W - 50, 0, 50, 50, HIT_CLOSE, 0); right = W - 56;
    }
    if (g_touch) {
        int width = (int)text_w(F_BOLD, 17, "SETTINGS");
        text_r(F_BOLD, 17, right, 15, TEXT, "SETTINGS");
        hit(right - width - 8, 0, width + 16, 50, HIT_SETTINGS, 0);
        right -= width + 20;
    }
    if (!remote) {
        int pending = 0;
        for (int i = 0; i < g_lib.n; i++) if (g_lib.e[i].kind == LIB_TRACK && (g_lib.e[i].state == 0 || g_lib.e[i].state == 2)) pending++;
        char nd[40] = "";
        if (g_lib.ndirs) snprintf(nd, sizeof nd, "%d %s \xC2\xB7 ", g_lib.ndirs, library_view() == VIEW_PLS ? (g_lib.ndirs == 1 ? "list" : "lists") : g_lib.ndirs == 1 ? "folder" : "folders");
        if (pending && !atomic_load(&g_lib.done)) snprintf(b, sizeof b, "%s%d track%s \xC2\xB7 analysing %d", nd, g_lib.ntracks, g_lib.ntracks == 1 ? "" : "s", pending);
        else snprintf(b, sizeof b, "%s%d track%s", nd, g_lib.ntracks, g_lib.ntracks == 1 ? "" : "s");
        float tw_ = text_w(F_SEMI, 15, b);
        if (right - tw_ > (side ? 160 : tabs_width() + 10)) text_r(F_SEMI, 15, right, 16, DIM, b);
    }
    /* path / sort line */
    int bot = H - 44;
    if (side) draw_sidebar(x0, 50, bot);
    if (!remote) {
        view_path(b, sizeof b);
        char rs[200];
        Col rc = DIM;
        if (g_bd.move >= 0) { snprintf(rs, sizeof rs, "MOVING #%d", g_bd.move + (g_lib.n && g_lib.e[0].kind == LIB_UP ? 0 : 1)); rc = LOOPC; }
        else if (g_lib_filter[0]) { snprintf(rs, sizeof rs, "SEARCH \"%s\"  \xC2\xB7  %d FOUND", g_lib_filter, g_lib.ntracks + g_lib.ndirs); rc = LOOPC; }
        else snprintf(rs, sizeof rs, "SORT  %s", view_sort());
        float sw = text_w(F_BOLD, 13, rs);
        text_r(F_BOLD, 13, W - 14, 57, rc, rs);
        text_fit(F_SEMI, 15, x0 + 14, 55, W - x0 - 40 - sw, FAINT, b);
    } else {
        int total=link_remote_total();
        if (total>=0) snprintf(b,sizeof b,"HOST LIBRARY   %d / %d",link_remote_library_count(),total);
        else snprintf(b,sizeof b,"HOST LIBRARY");
        text(F_BOLD,15,14,55,DIM,b);
        if (!g_touch) text_r(F_SEMI, 15, W - 14, 55, DIM, "LEFT  UP A FOLDER    RIGHT  OPEN / LOAD");
    }
    int n = brow_count(remote);
    if (n == 0) { draw_empty(remote, H / 2 - 60); if (!g_touch) draw_hints(bot); if (g_bd.open == BD_KEYS) draw_keys_dlg(); else if (g_bd.open) draw_menu_dlg(); return; }
    int v = remote ? VIEW_FOLDER : library_view();
    int numbered = v == VIEW_PL || v == VIEW_PREP;
    int first_num = !remote && g_lib.n && g_lib.e[0].kind == LIB_UP ? 1 : 0;
    /* big rows: Text size on a screen too short to scale */
    int big = g_touch ? 2 : !table && g_set.text_size > 0 && screen_text_pct(g_set.text_size) <= 100 ? g_set.text_size : 0;
    int top, rh;
    Colm cols[NCO]; int nc = 0;
    if (table) {
        nc = table_cols(cols, x0, W - 10, numbered);
        top = 108; rh = 32;
        if (STYLE == STYLE_FLAT) { col(PANEL); fill(x0, 80, W - x0, 26); } else surface(x0, 80, W - x0, 26);
        int cur = v == VIEW_PLS ? -9 : (v == VIEW_PL || v == VIEW_PREP || v == VIEW_HIST) ? (g_set.list_sort ? g_set.list_sort - 1 : -2) : g_set.sort;
        int on_bpm = cur == SORT_BPM || cur == SORT_BPM_DESC;
        for (int i = 0; i < nc; i++) {
            const Colm *c = &cols[i];
            int on = c->sort != -1 && (c->sort == cur || (c->id == CO_BPM && on_bpm));
            if (c->h[0]) {
                float lw = text_w(F_BOLD, 13, c->h);
                float lx = c->right ? c->x + c->wd - lw : c->x;
                text(F_BOLD, 13, lx, 85, on ? TEXT : FAINT, c->h);
                if (on) sort_tri(c->right ? (int)(lx - 9) : (int)(lx + lw + 9), 89, 6, !(c->id == CO_BPM && cur == SORT_BPM_DESC), TEXT);
            }
            if (c->sort != -1 && !remote) hit((int)c->x, 80, (int)c->wd + 10, 26, HIT_HDR, c->sort);
        }
    } else { top = 80; rh = big == 2 ? 64 : big == 1 ? 58 : 50; }
    int rows = (bot - top) / rh; if (rows < 1) rows = 1;
    g_brows[screen_index] = rows;
    if (g_ui.sel < 0) g_ui.sel = 0;
    if (g_ui.sel >= n) g_ui.sel = n - 1;
    if (g_ui.sel < g_ui.scroll) g_ui.scroll = g_ui.sel;
    if (g_ui.sel >= g_ui.scroll + rows) g_ui.scroll = g_ui.sel - rows + 1;
    if (g_ui.scroll > n - rows) g_ui.scroll = n - rows > 0 ? n - rows : 0;
    float s = rh / 50.f;
    int f1 = big ? 24 : 20, f2 = big == 2 ? 17 : 15, fb = big == 2 ? 30 : 24;
    for (int r = 0; r < rows; r++) {
        int i = g_ui.scroll + r;
        if (i >= n) break;
        BRow e; brow_get(remote, i, &e);
        int y = top + r * rh, sel = i == g_ui.sel;
        if (sel) { selbar(x0, y, W - x0 - 8, rh - 2); col(TEXT); fill(x0, y, 4, rh - 2); }
        else { col(PANEL); fill(x0, y + rh - 2, W - x0 - 8, 1); }
        if (e.kind == LIB_TRACK && e.damaged) {                  /* damaged or gone: a red row */
            static const Col RED_ = { 210, 40, 40, 255 };
            if (sel) { cola(RED_, 120); fill(x0 + 4, y, W - x0 - 12, rh - 2); }
            else { col(mixc(BG, RED_, lum(BG) > 0.55f ? 0.35f : 0.45f)); fill(x0, y, W - x0 - 8, rh - 2); }
        }
        if (i == g_bd.move) { col(LOOPC); frame(x0, y, W - x0 - 8, rh - 2); frame(x0 + 1, y + 1, W - x0 - 10, rh - 4); }
        hit(x0, y, W - x0 - 8, rh, HIT_ROW, i);
        Col ic = sel ? TEXT : DIM, inner = sel ? SELC : BG;
        int dimmed = e.played && !sel && v != VIEW_HIST;
        if (table) {
            for (int k = 0; k < nc; k++) {
                const Colm *c = &cols[k]; int cx = (int)c->x, cwd = (int)c->wd, ty = y + 6;
                switch (c->id) {
                case CO_ST:
                    if (e.kind == LIB_UP) icon_up(cx + 6, y - 6, 0.75f, ic);
                    else if (e.kind == LIB_DIR) {
                        if (e.special == SP_NEW) icon_plus(cx + 6, y - 8, 0.8f, GOOD);
                        else if (e.special == SP_PREP) icon_list(cx + 6, y - 7, 0.8f, LOOPC);
                        else if (e.special == SP_HIST) icon_list(cx + 6, y - 7, 0.8f, GOOD);
                        else if (e.special == SP_LIST || e.special == SP_XML) icon_list(cx + 6, y - 7, 0.8f, e.special == SP_XML ? FAINT : ic);
                        else icon_folder(cx + 6, y - 9, 0.8f, ic, inner);
                    } else if (e.loaded) {
                        for (int d = 0; d < 2; d++) if (e.loaded & (1 << d)) {
                            int bx = cx + 2 + d * 24; col(DECKC[d]); fill(bx, y + 5, 20, 21);
                            char L[2] = { (char)('A' + d), 0 }; text_c(F_BOLD, 17, bx + 10, y + 6, BG, L);
                        }
                    } else if (e.played) { tickmark(cx + 4, y + 13, 3, GOOD); snprintf(b, sizeof b, "#%d", e.played); text(F_BOLD, 13, cx + 24, y + 9, GOOD, b); }
                    break;
                case CO_FAV: if (e.fav) star(cx + 10, y + 15, 8, LOOPC); break;
                case CO_NUM: if (e.kind == LIB_TRACK) { snprintf(b, sizeof b, "%d", i - first_num + 1); text_r(F_BOLD, 15, cx + cwd, ty + 1, sel ? TEXT : FAINT, b); } break;
                case CO_TITLE: text_fit(F_SEMI, 17, cx, ty, cwd, e.kind == LIB_DIR && e.special == SP_NEW ? GOOD : dimmed ? DIM : TEXT, e.title); break;
                case CO_ARTIST: if (e.artist[0]) text_fit(F_SEMI, 15, cx, ty + 2, cwd, dimmed ? FAINT : DIM, e.artist); break;
                case CO_ALBUM: if (e.album && e.album[0]) text_fit(F_SEMI, 15, cx, ty + 2, cwd, DIM, e.album); break;
                case CO_GENRE: if (e.genre && e.genre[0]) text_fit(F_SEMI, 15, cx, ty + 2, cwd, DIM, e.genre); break;
                case CO_FILE: if (e.kind == LIB_TRACK) text_fit(F_SEMI, 15, cx, ty + 2, cwd, FAINT, e.rel); break;
                case CO_BPM:
                    if (e.kind != LIB_TRACK) break;
                    if (e.analysed) { snprintf(b, sizeof b, "%.2f", e.bpm); text_r(F_BOLD, 20, cx + cwd, ty - 2, TEXT, b); }
                    else text_r(F_SEMI, 15, cx + cwd, ty + 2, FAINT, e.pending ? "\xE2\x80\xA6" : "no tempo");
                    break;
                case CO_KEY: if (e.key[0]) text_r(F_SEMI, 15, cx + cwd, ty + 2, DIM, e.key); break;
                case CO_TIME: if (e.dur > 0) { snprintf(b, sizeof b, "%d:%02d", (int)(e.dur / 60), (int)e.dur % 60); text_r(F_SEMI, 15, cx + cwd, ty + 2, DIM, b); } break;
                case CO_LUFS: if (e.lufs < 0) { snprintf(b, sizeof b, "%.1f", e.lufs); text_r(F_SEMI, 15, cx + cwd, ty + 2, DIM, b); } break;
                case CO_TAGS: {
                    float tx = (float)cx;
                    if (e.special == SP_XML) { text(F_BOLD, 13, tx, ty + 3, FAINT, "XML"); break; }
                    if (e.stems) { text(F_BOLD, 13, tx, ty + 3, LOOPC, "STEMS"); tx += text_w(F_BOLD, 13, "STEMS") + 8; }
                    if (e.grid) { text(F_BOLD, 13, tx, ty + 3, HPFC, "GRID"); tx += text_w(F_BOLD, 13, "GRID") + 8; }
                    if (e.damaged) text(F_BOLD, 13, tx, ty + 3, TEXT, "DAMAGED");
                    break;
                }
                }
            }
            continue;
        }
        /* two-line rows */
        int ix = x0 + 20;
        if (e.kind == LIB_UP) icon_up(x0 + 22, y + (int)((rh - 50) / 2), 1, ic);
        else if (e.kind == LIB_DIR) {
            int iy = y + (rh - 50) / 2;
            if (e.special == SP_NEW) icon_plus(ix, iy, 1, GOOD);
            else if (e.special == SP_PREP) icon_list(ix, iy, 1, LOOPC);
            else if (e.special == SP_HIST) icon_list(ix, iy, 1, GOOD);
            else if (e.special == SP_LIST || e.special == SP_XML) icon_list(ix, iy, 1, e.special == SP_XML ? FAINT : ic);
            else icon_folder(ix, iy, 1, ic, inner);
        }
        if (e.kind != LIB_TRACK) {
            int tright = W - 30 - (e.fav ? 30 : 0) - (e.special == SP_XML ? 50 : 0);
            text_fit(F_SEMI, f1, x0 + 62, y + 4 * s, tright - x0 - 62, e.special == SP_NEW ? GOOD : TEXT, e.title);
            if (e.artist[0]) text_fit(F_SEMI, f2, x0 + 62, y + 28 * s, tright - x0 - 62, DIM, e.artist);
            if (e.fav) star(W - 40, y + rh / 2 - 1, 11 * s, LOOPC);
            if (e.special == SP_XML) text_r(F_BOLD, 13, W - 24, y + rh / 2 - 8, FAINT, "XML");
            continue;
        }
        if (e.loaded) {
            for (int d = 0; d < 2; d++) if (e.loaded & (1 << d)) {
                int bx = x0 + 10 + d * 24; col(DECKC[d]); fill(bx, y + (int)(13 * s), 20, 22);
                char L[2] = { (char)('A' + d), 0 }; text_c(F_BOLD, 17, bx + 10, y + (int)(14 * s), BG, L);
            }
        } else if (numbered) {
            snprintf(b, sizeof b, "%d", i - first_num + 1);
            text_c(F_BOLD, big ? 20 : 17, x0 + 31, y + (rh - 2) / 2 - (big ? 12 : 10), sel ? TEXT : FAINT, b);
        } else if (e.played) {
            tickmark(x0 + 16, y + (int)(16 * s), 3, GOOD);
            snprintf(b, sizeof b, "#%d", e.played); text_c(F_BOLD, 13, x0 + 27, y + (int)(27 * s), GOOD, b);
        }
        int bc = g_set.bcols, rb = (bc & (BC_BPM | BC_KEY | BC_TIME)) ? (big ? 150 : 134) : 26;
        int tmax = W - x0 - 62 - rb - (e.fav ? 26 : 0);
        text_fit(F_SEMI, f1, x0 + 62, y + 4 * s, tmax, dimmed ? DIM : TEXT, e.title);
        if (bc & BC_ARTIST) text_fit(F_SEMI, f2, x0 + 62, y + 28 * s, W - x0 - 62 - rb - 70, dimmed ? FAINT : DIM, e.artist);
        if (e.fav) star(W - rb - 14, y + 17 * s, 9 * s, LOOPC);
        if (bc & BC_BPM) {
            if (e.analysed) { snprintf(b, sizeof b, "%.2f", e.bpm); text_r(F_BOLD, fb, W - 20, y + 4 * s, TEXT, b); }
            else text_r(F_SEMI, 17, W - 20, y + 8 * s, FAINT, e.pending ? "\xE2\x80\xA6" : "no tempo");
        }
        float lx = W - 20;
        if ((bc & BC_TIME) && e.dur > 0) { snprintf(b, sizeof b, "%d:%02d", (int)(e.dur / 60), (int)e.dur % 60); text_r(F_SEMI, f2, lx, y + 30 * s, DIM, b); }
        if (bc & BC_TIME) lx = W - (big ? 80 : 74);
        if ((bc & BC_KEY) && e.key[0]) { text_r(F_SEMI, f2, lx, y + 30 * s, DIM, e.key); lx -= text_w(F_SEMI, f2, e.key) + 8; }
        else if (bc & BC_KEY) lx -= 8;
        if (bc & BC_TAGS) {
            float gx = lx < W - rb - 2 ? lx : W - rb - 2;
            if (e.damaged) { text_r(F_BOLD, 13, gx, y + 31 * s, TEXT, "DAMAGED"); gx -= text_w(F_BOLD, 13, "DAMAGED") + 8; }
            if (e.grid) { text_r(F_BOLD, 13, gx, y + 31 * s, HPFC, "GRID"); gx -= text_w(F_BOLD, 13, "GRID") + 8; }
            if (e.stems) text_r(F_BOLD, 13, gx, y + 31 * s, LOOPC, "STEMS");
        }
    }
    /* scrollbar */
    if (n > rows) {
        int th = bot - top, bh = th * rows / n; if (bh < 20) bh = 20;
        int by = top + (th - bh) * g_ui.scroll / (n - rows);
        col(LINE); fill(W - 6, top, 4, th);
        col(DIM); fill(W - 6, by, 4, bh);
    }
    if (g_touch) {
        surface(0,bot,W,44);
        text(F_BOLD,17,14,bot+12,DIM,"PREV");
        text_r(F_BOLD,17,W-14,bot+12,DIM,"NEXT");
        text_c(F_SEMI,17,W/2,bot+12,TEXT,layout_single_deck()
            ? (g_set.single==1 ? "Tap left to load   /   Tap right for reference" : "Tap a track to load")
            : "Tap left to load A   /   Tap right to load B");
    } else draw_hints(bot);
    hit(0, bot, W / 2, 44, HIT_PAGE, 0); hit(W / 2, bot, W - W / 2, 44, HIT_PAGE, 1);
    if (g_bd.open == BD_KEYS) draw_keys_dlg();
    else if (g_bd.open) draw_menu_dlg();
}

/* ---- grid editor ------------------------------------------------------- */

/* three small fixed windows across the track (20 / 50 / 80 %): if the BPM is
 * right, the grid lines sit on the hits in all three */
#define DW g_dw                 /* 228 at 720 */
#define DWMAX 640
#define DH 120
#define DSPAN 1.5                 /* seconds across a window */
typedef struct { SDL_Texture *tex; Uint32 px[DWMAX * DH]; const Track *t; unsigned serial; int gen, cols; double c; } DriftTex;
static DriftTex drift_textures[2][3];
#define g_dt drift_textures[screen_index]
static void clear_second_drift(void) { memset(drift_textures[1],0,sizeof drift_textures[1]); }
static void draw_editor_hotcue_row(int y, int h);

/* Window centres: near 20 / 50 / 80 % of the track, moved (within 20 s) to
 * the stretch with the strongest kick attacks, so a breakdown never fills a
 * window. Low-band rises are summed from the cached waveform columns. */
static struct { const Track *t; unsigned serial; int cols; double len; double c[3]; } g_dc;
static void drift_centres(const Track *t, double len) {
    int cols = atomic_load_explicit(&((Track *)t)->wave_cols, memory_order_acquire);
    if (g_dc.t == t && g_dc.serial == t->serial && g_dc.cols == cols && fabs(g_dc.len - len) < 0.5) return;
    g_dc.t = t; g_dc.serial = t->serial; g_dc.cols = cols; g_dc.len = len;
    static const double FR[3] = { 0.2, 0.5, 0.8 };
    const int half = (int)(DSPAN / 2 * WAVE_CPS), reach = (int)(20 * WAVE_CPS);
    static double pre[150 * 42 + 8];             /* 41 s of columns at WAVE_CPS 150 */
    for (int i = 0; i < 3; i++) {
        int tc = (int)(len * FR[i] * WAVE_CPS);
        int lo = tc - reach - half, hi = tc + reach + half;
        if (lo < 1) lo = 1; if (hi > cols - 1) hi = cols - 1;
        g_dc.c[i] = len * FR[i];
        if (hi - lo < 2 * half + 2) continue;
        pre[0] = 0;
        for (int c = lo; c < hi; c++) {
            int d = (int)t->wave[c * NBANDS] - (int)t->wave[(c - 1) * NBANDS];
            pre[c - lo + 1] = pre[c - lo] + (d > 0 ? d : 0);
        }
        double best = -1; int bc = tc;
        for (int c = lo + half; c < hi - half; c += 5) {
            double sc = pre[c + half - lo] - pre[c - half - lo];
            sc *= 1.0 - 0.3 * fabs((double)(c - tc)) / reach;        /* prefer the mark itself */
            if (sc > best) { best = sc; bc = c; }
        }
        g_dc.c[i] = bc / WAVE_CPS;
    }
}

static void drift_window(int i, const Track *t, double len, int x0, int y0) {
    DriftTex *w = &g_dt[i];
    if (!w->tex) {
        w->tex = SDL_CreateTexture(R, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, DW, DH);
        if (w->tex) SDL_SetTextureBlendMode(w->tex, SDL_BLENDMODE_NONE);
    }
    double c = g_dc.c[i];
    int cols = atomic_load_explicit(&((Track *)t)->wave_cols, memory_order_acquire);
    if (w->t != t || w->serial != t->serial || w->gen != g_skin_gen || fabs(w->c - c) > 0.01 || (w->cols != cols && cols < (c + DSPAN) * WAVE_CPS + 2)) {
        double spp = DSPAN / DW;
        for (int x = 0; x < DW; x++) {
            double t0 = c + (x - DW / 2) * spp;
            int c0 = (int)floor(t0 * WAVE_CPS), c1 = (int)floor((t0 + spp) * WAVE_CPS); if (c1 <= c0) c1 = c0 + 1;
            uint8_t m[NBANDS] = { 0, 0, 0 };
            for (int k = c0 < 0 ? 0 : c0; k < c1 && k < cols; k++)
                for (int b = 0; b < NBANDS; b++) if (t->wave[k * NBANDS + b] > m[b]) m[b] = t->wave[k * NBANDS + b];
            wave_column(w->px + x, DW, DH, DH / 2, DH / 2 - 2, m, t->wave_gain);
        }
        if (w->tex) SDL_UpdateTexture(w->tex, NULL, w->px, DW * 4);
        w->t = t; w->serial = t->serial; w->gen = g_skin_gen; w->c = c; w->cols = cols;
    }
    SDL_Rect dst = { x0, y0, DW, DH };
    if (w->tex) SDL_RenderCopy(R, w->tex, NULL, &dst);
    if (atomic_load(&((Track *)t)->analysed) == 1 && t->bpm > 0) {
        double per = 60.0 / t->bpm, fb = t->first_beat;
        long k0 = (long)ceil((c - DSPAN / 2 - fb) / per), k1 = (long)floor((c + DSPAN / 2 - fb) / per);
        for (long k = k0; k <= k1; k++) {
            float x = (float)(x0 + DW / 2 + (fb + k * per - c) * DW / DSPAN);
            int bar = grid_beat_in_bar(k, t->bar_phase) == 0;
            if (bar) { col(BARC); SDL_FRect l = { x - 1, (float)y0, 2, DH }; SDL_RenderFillRectF(R, &l); }
            else { cola(TEXT, 110); SDL_FRect l = { x - 0.5f, (float)y0, 1, DH }; SDL_RenderFillRectF(R, &l); }
        }
    }
    col(LINE); frame(x0 - 1, y0 - 1, DW + 2, DH + 2);
    char b[48], tm[16];
    fmt_time(tm, sizeof tm, c, 0);
    snprintf(b, sizeof b, "%d%%  %s", (int)lround(c / len * 100), tm);
    text(F_SEMI, 13, x0, y0 - 18, DIM, b);
}

static void draw_editor(void) {
    Track *t = g_ed.t;
    char b[256], tm[24], tl[24];
    backdrop();
    surface(0, 0, SCREEN_W, 62);
    text(F_BOLD, 24, 14, 4, TEXT, "GRID EDITOR");
    int route=g_eng.preview_route;
    if (!remote_library_client() && split_decks(g_eng.out_mode) && !g_eng.dev && !g_eng.offline) route=4;
    if (route) {
        const char *warning=route==1?"PREVIEW ON DECK A":route==2?"PREVIEW ON DECK B":
            route==3?"PREVIEW PAUSED - PAUSE A DECK":"CHECK SPLIT OUTPUTS";
        text_fit(F_BOLD,16,184,9,SCREEN_W-325,LOOPC,warning);
    }
    if (!t) { draw_hints(SCREEN_H - 44); return; }
    if (t->artist[0]) snprintf(b, sizeof b, "%s - %s", t->artist, t->title); else snprintf(b, sizeof b, "%s", t->title);
    text_fit(F_SEMI, 17, 14, 36, SCREEN_W - 250, DIM, b);
    int an = atomic_load(&t->analysed);
    int grid = an == 1 && t->bpm > 0;
    if (grid) snprintf(b, sizeof b, "%.2f", t->bpm); else snprintf(b, sizeof b, an == 0 ? "..." : "--");
    text_r(F_BOLD, 30, SCREEN_W - 14, 0, TEXT, b);
    text_r(F_SEMI, 13, SCREEN_W - 14, 40, FAINT, "BPM");
    if (g_ed.user_grid) pill(SCREEN_W - 160, 40, "EDITED GRID", HPFC, BG);
    else if (grid) pill(SCREEN_W - 140, 40, "AUTO GRID", LINE, DIM);

    /* position, bar.beat, first beat */
    double pos = editor_pos(), len = (double)atomic_load(&t->frames_ready) / t->rate;
    { double wl = atomic_load(&t->wave_cols) / WAVE_CPS; if (an != 0 && wl > len) len = wl; }
    int bar, beat;
    if (editor_bar_beat(pos, &bar, &beat)) snprintf(b, sizeof b, "BAR %d . %d", bar, beat);
    else snprintf(b, sizeof b, grid ? "BEFORE BAR 1" : an == 0 ? "ANALYSING..." : "NO GRID YET");
    text(F_BOLD, 24, 14, 68, TEXT, b);
    if (grid) {
        int beat_in_bar = 0; double ph = 0;
        if (editor_bar_beat(pos, &bar, &beat)) { beat_in_bar = beat; ph = (pos - t->first_beat) * t->bpm / 60.0; ph -= floor(ph); }
        for (int i = 0; i < 4; i++) {                 /* beat lamps */
            int on = i + 1 == beat_in_bar;
            Col lc = on ? (i == 0 ? BARC : TEXT) : LINE;
            cola(lc, on ? (Uint8)(255 - 150 * ph) : 255); fill(200 + i * 26, 74, 20, 20);
        }
        snprintf(b, sizeof b, "FIRST BEAT %.3f s", t->first_beat);
        text_c(F_SEMI, 15, SCREEN_W / 2 + 80, 74, DIM, b);
    }
    fmt_time(tm, sizeof tm, pos, 0); fmt_time(tl, sizeof tl, len, 0);
    snprintf(b, sizeof b, "%s / %s", tm, tl);
    text_r(F_SEMI, 17, SCREEN_W - 14, 72, DIM, b);
    text_r(F_SEMI, 13, SCREEN_W - 14, 92, g_eng.ed_metro ? LOOPC : FAINT, g_eng.ed_metro ? "METRONOME ON" : "METRONOME OFF");

    /* main waveform */
    const int wy = 112, wh = ED_WAVE_H, cx = SCREEN_W / 2;
    if (atomic_load(&t->wave_cols) > 0) ring_draw(&g_wr[2], t, pos, g_ed.zoom, 1.0, wy, -1);
    else { surface(0, wy, SCREEN_W, wh); text_c(F_SEMI, 17, cx, wy + wh / 2 - 10, DIM, "Loading..."); }
    double pps = SCREEN_W / g_ed.zoom;
    if (grid) {
        double per = 60.0 / t->bpm, fb = t->first_beat;
        long k0 = (long)ceil((pos - cx / pps - fb) / per), k1 = (long)floor((pos + (SCREEN_W - cx) / pps - fb) / per);
        for (long k = k0; k <= k1; k++) {
            double bt = fb + k * per;
            if (bt < 0) continue;
            float x = (float)(cx + (bt - pos) * pps);
            int bi = grid_beat_in_bar(k, t->bar_phase);
            if (bi == 0) {
                col(BARC); SDL_FRect l = { x - 1, (float)wy, 2, (float)wh }; SDL_RenderFillRectF(R, &l);
                snprintf(b, sizeof b, "%ld", (k + t->bar_phase) / 4 + 1);
                float w = text_w(F_BOLD, 15, b) + 8;
                col(BARC); fill((int)(x + 1), wy, (int)w, 18);
                text(F_BOLD, 15, x + 5, wy, BG, b);
            } else {
                cola(TEXT, 100); SDL_FRect l = { x - 0.5f, (float)wy, 1, (float)wh }; SDL_RenderFillRectF(R, &l);
                if (pps * per > 28) { snprintf(b, sizeof b, "%d", bi + 1); text(F_SEMI, 13, x + 4, wy + 2, DIM, b); }
            }
        }
        if (g_ed.anchor >= 0) {                       /* BPM pivot */
            float ax = (float)(cx + (g_ed.anchor - pos) * pps);
            if (ax > -10 && ax < SCREEN_W + 10) {
                tri(ax - 7, wy + wh, ax + 7, wy + wh, ax, wy + wh - 10, LOOPC);
                text(F_SEMI, 13, ax + 8, wy + wh - 18, LOOPC, "PIVOT");
            }
        }
    }
    col(TEXT); fill(cx - 1, wy, 2, wh);
    tri(cx - 8, wy, cx + 8, wy, cx, wy + 9, TEXT);
    snprintf(b, sizeof b, "ZOOM %g s", g_ed.zoom);
    text_r(F_SEMI, 13, SCREEN_W - 8, wy + wh - 18, FAINT, b);
    if (!g_eng.ed_playing) text(F_BOLD, 15, 8, wy + wh - 20, DIM, "PAUSED");

    /* whole track */
    const int dy = SCREEN_H - 720;                 /* below the waveform, rows follow its height */
    const int oy = wy + wh + 10;                   /* 392 at 720 */
    double l2 = overview_strip(2, t, len, oy);
    if (len > 2) drift_centres(t, len);
    if (l2 > 0) {
        draw_cue_regions(&g_ed.cues, l2, oy);
        int px = 8 + (int)(pos / l2 * OVW);
        cola(BG, 150); fill(8, oy, px - 8, 32);
        for (int i = 0; i < 3; i++) { int x = 8 + (int)(g_dc.c[i] / l2 * OVW); col(LOOPC); fill(x - 1, oy + 24, 3, 8); }
        col(TEXT); fill(px - 1, oy, 2, 32);
    }
    if (g_compact) { draw_hints(SCREEN_H - 44); return; }   /* no room for the drift check */

    text(F_SEMI, 13, 8, 432 + dy, FAINT, "DRIFT CHECK -- early, middle and late in the track: the lines should sit on the kicks in all three");
    if (len > 2) for (int i = 0; i < 3; i++) drift_window(i, t, len, 8 + i * (DW + 10), 472 + dy);

    /* tips */
    const char *tip = !grid ? (an == 0 ? "Analysing the track... the grid appears when it is done."
                                       : "No tempo found. Put the playhead on a kick and press Y, then set the BPM with UP / DOWN.")
                            : "Playhead on a kick + Y   \xC2\xB7   on a bar start + A   \xC2\xB7   UP / DOWN until all three line up";
    text_c(F_SEMI, 15, SCREEN_W / 2, 612 + dy, DIM, tip);
    snprintf(b, sizeof b, "Saved by itself for this track only. Other tracks are not touched.");
    text_c(F_SEMI, 13, SCREEN_W / 2, 640 + dy, FAINT, b);
    /* START is an editor transport modifier, not the deck performance panel.
     * Keep the entire editor play area available while START is held; the
     * input path still commits START alone on release and maps START+hotcue. */
    draw_hints(SCREEN_H - 44);
}

/* little plot of a crossfader curve: deck A and deck B gain across the travel */
static void draw_curve(int x, int y, int w, int h, int curve) {
    col(BG); fill(x, y, w, h); col(LINE); frame(x, y, w, h);
    SDL_FPoint pa[49], pb[49];
    for (int i = 0; i <= 48; i++) {
        float t = i / 48.f, a, b; xfade_gains(curve, t, &a, &b);
        pa[i] = (SDL_FPoint){ x + 2 + t * (w - 4), y + h - 2 - a * (h - 4) };
        pb[i] = (SDL_FPoint){ x + 2 + t * (w - 4), y + h - 2 - b * (h - 4) };
    }
    col(DECKC[0]); SDL_RenderDrawLinesF(R, pa, 49);
    col(DECKC[1]); SDL_RenderDrawLinesF(R, pb, 49);
    /* thicken */
    for (int i = 0; i <= 48; i++) { pa[i].y += 1; pb[i].y += 1; }
    col(DECKC[0]); SDL_RenderDrawLinesF(R, pa, 49);
    col(DECKC[1]); SDL_RenderDrawLinesF(R, pb, 49);
}

/* ---- settings ---------------------------------------------------------- */

/* ---- settings submenus ----------------------------------------------------- */
static void list_window(int sel, int n, int rows, int *scroll) {
    if (sel < *scroll) *scroll = sel;
    if (sel >= *scroll + rows) *scroll = sel - rows + 1;
    if (*scroll > n - rows) *scroll = n - rows;
    if (*scroll < 0) *scroll = 0;
}
static void scrollbar(int top, int rows, int row_h, int n, int scroll) {
    if (n <= rows) return;
    int th = rows * row_h - 3, bh = th * rows / n, by = top + (th - bh) * scroll / (n - rows);
    col(LINE); fill(SCREEN_W - 6, top, 4, th);
    col(DIM); fill(SCREEN_W - 6, by, 4, bh);
}

static void draw_mapping(void) {
    char b[200], pb[48], mb[48];
    backdrop();
    surface(0, 0, SCREEN_W, 74);
    text(F_BOLD, 24, 14, 6, TEXT, "BUTTON & MIDI MAPPING");
    const char *md = mapping_midi_device();
    if (md) { snprintf(b, sizeof b, "MIDI: %s", md); text_r(F_SEMI, 15, SCREEN_W - 14, 12, GOOD, b); }
    else text_r(F_SEMI, 15, SCREEN_W - 14, 12, FAINT, "MIDI: none (plug a controller into the OTG port)");
    text(F_BOLD, 16, 22, 46, map_single ? DIM : DECKC[0], "DOUBLE DECK");
    text(F_BOLD, 16, 124, 46, map_single ? DECKC[0] : DIM, "SINGLE DECK");
    text(F_SEMI, 14, 222, 47, DIM, "LEFT / RIGHT");
    text_r(F_SEMI, 13, SCREEN_W - 200, 50, FAINT, "PAD BUTTON");
    text_r(F_SEMI, 13, SCREEN_W - 20, 50, FAINT, "MIDI");
    const int top = 78, row_h = 42, hint_y = SCREEN_H - 44, bottom = hint_y - 20;
    int rows = (bottom - top) / row_h; if (rows > NACT) rows = NACT;
    list_window(g_ui.sub_sel, NACT, rows, &g_ui.sub_scroll);
    for (int r = 0; r < rows; r++) {
        int a = g_ui.sub_scroll + r, y = top + r * row_h, sel = a == g_ui.sub_sel;
        if (sel) { selbar(0, y, SCREEN_W - 8, row_h - 3); col(TEXT); fill(0, y, 4, row_h - 3); }
        else { col(PANEL); fill(0, y + row_h - 3, SCREEN_W - 8, 1); }
        int ty = y + (row_h - 3 - 20) / 2;
        if (a == 0) {
            text(F_BOLD, 17, 22, ty, sel ? TEXT : DIM, "RESTORE THE DEFAULT MAPPING");
            text_r(F_SEMI, 15, SCREEN_W - 20, ty + 1, g_ui.map_confirm ? BARC : FAINT, g_ui.map_confirm ? "press A again to confirm" : "A, then A again");
            continue;
        }
        int dk = action_deck(a);
        if (dk >= 0) { col(DECKC[dk]); fill(10, y + 9, 4, row_h - 21); }
        text_fit(F_SEMI, 17, 22, ty, SCREEN_W - 390, sel ? TEXT : DIM, action_name(a));
        int l, bt;
        if (action_continuous(a)) snprintf(pb, sizeof pb, "MIDI only");
        else if (mapping_pad_of(a, &l, &bt)) snprintf(pb, sizeof pb, "%s%s", LAYER_PREFIX[l], BNAME[bt]);
        else snprintf(pb, sizeof pb, "--");
        text_r(F_BOLD, 17, SCREEN_W - 200, ty, action_continuous(a) ? FAINT : sel ? DECKC[dk >= 0 ? dk : 0] : TEXT, pb);
        midi_bind_text(&g_midi_map[a], mb, sizeof mb);
        text_r(F_SEMI, 15, SCREEN_W - 20, ty + 1, g_midi_map[a].type ? TEXT : FAINT, mb);
    }
    scrollbar(top, rows, row_h, NACT, g_ui.sub_scroll);
    snprintf(b, sizeof b, "%d / %d   \xC2\xB7   saved to data/%s   \xC2\xB7   SELECT + START always quits", g_ui.sub_sel + 1, NACT,map_single?"mapping-single.conf":"mapping.conf");
    text_c(F_SEMI, 13, SCREEN_W / 2, bottom + 2, FAINT, b);
    /* waiting for a button / a MIDI control */
    int learn = mapping_midi_learning();
    if (g_ui.map_wait || learn > 0) {
        int a = g_ui.map_wait ? g_ui.sub_sel : learn;
        const int py = SCREEN_H / 2 - 110;          /* 250 at 720 */
        cola(BG, 235); fill(40, py, SCREEN_W - 80, 170);
        col(DECKC[action_deck(a) >= 0 ? action_deck(a) : 0]); frame(40, py, SCREEN_W - 80, 170);
        text_c(F_BOLD, 24, SCREEN_W / 2, py + 20, TEXT, action_name(a));
        if (g_ui.map_wait) {
            int left = (int)(g_ui.map_wait_until - SDL_GetTicks()) / 1000 + 1;
            text_c(F_SEMI, 20, SCREEN_W / 2, py + 64, LOOPC, "Press the pad button for it");
            if (g_ui.fn_key) snprintf(b, sizeof b, "hold SELECT, START or FN for that layer   \xC2\xB7   %d s", left);
            else snprintf(b, sizeof b, "hold SELECT for the SELECT layer   \xC2\xB7   %d s", left);
            text_c(F_SEMI, 15, SCREEN_W / 2, py + 100, DIM, b);
        } else {
            snprintf(b, sizeof b, "Move a control on %s", md ? md : "your MIDI device");
            text_c(F_SEMI, 20, SCREEN_W / 2, py + 64, LOOPC, b);
            text_c(F_SEMI, 15, SCREEN_W / 2, py + 100, DIM, "a key / pad (note) or a fader / knob (CC)   \xC2\xB7   any pad button cancels");
        }
    }
    draw_hints(hint_y);
}

/* Settings > Gain & loudness: rows, then what each deck and the master are doing now */
static void draw_gain(void) {
    char b[300];
    backdrop();
    surface(0, 0, SCREEN_W, 50);
    text(F_BOLD, 24, 14, 10, TEXT, "GAIN & LOUDNESS");
    const int top = 56, panel = 92;
    int avail = (SCREEN_H - 44 - 8 - panel - top) / NGAINROWS, row_h = avail > 40 ? 40 : avail < 26 ? 26 : avail;
    int fs = row_h >= 34 ? 18 : 15;
    /* short screens: the rows scroll above the readout */
    int rows = (SCREEN_H - 44 - 8 - panel - top) / row_h; if (rows > NGAINROWS) rows = NGAINROWS;
    static int scroll; list_window(g_ui.sub_sel, NGAINROWS, rows, &scroll);
    for (int r = 0; r < rows; r++) {
        int i = scroll + r, y = top + r * row_h, sel = i == g_ui.sub_sel;
        if (sel) { selbar(0, y, SCREEN_W, row_h - 2); col(TEXT); fill(0, y, 4, row_h - 2); }
        else { col(PANEL); fill(0, y + row_h - 2, SCREEN_W, 1); }
        if (i == 7 && r > 0) { col(LINE); fill(0, y - 1, SCREEN_W, 2); }  /* deck rows | master rows */
        int ty = y + (row_h - 2 - fs - 4) / 2;
        text(F_SEMI, fs, 22, ty, sel ? TEXT : DIM, gain_row_name(i));
        gain_row_value(i, b, sizeof b);
        float vx = SCREEN_W - 50, mw = SCREEN_W - 50 - 330;
        float w = text_w(F_BOLD, fs - 2, b); if (w > mw) w = mw;
        text_fit(F_BOLD, fs - 2, (int)(vx - w), ty + 2, (int)mw, sel ? DECKC[0] : TEXT, b);
        if (sel) { text(F_BOLD, fs, (int)(vx - w) - 22, ty, DIM, "<"); text(F_BOLD, fs, (int)vx + 14, ty, DIM, ">"); }
    }
    if (rows < NGAINROWS) scrollbar(top, rows, row_h, NGAINROWS, scroll);
    int y = top + rows * row_h + 6;
    surface(8, y, SCREEN_W - 16, SCREEN_H - 44 - y - 6);
    for (int k = 0; k < 2; k++) {
        const Deck *d = &g_eng.deck[k];
        const Track *t = d->track;
        if (!t) snprintf(b, sizeof b, "DECK %c  empty", 'A' + k);
        else if (atomic_load(&((Track *)t)->loud_ok) != 1) snprintf(b, sizeof b, "DECK %c  measuring...   manual %+.1f dB", 'A' + k, d->trim_db);
        else snprintf(b, sizeof b, "DECK %c  track %.1f LUFS (whole %.1f, peak %.1f dBFS)   auto %+.1f   manual %+.1f   =  %+.1f dB",
                      'A' + k, t->lufs_top[1], t->lufs, t->peak_db, autogain_db(t), d->trim_db, autogain_db(t) + d->trim_db);
        text_fit(F_SEMI, 15, 20, y + 6 + k * 22, SCREEN_W - 40, DECKC[k], b);
    }
    if (g_eng.mg_lufs > -60) snprintf(b, sizeof b, "MASTER  now %.1f LUFS (3 s)   auto %+.1f   manual %+.1f dB", g_eng.mg_lufs, g_eng.mg_auto, g_eng.master_db);
    else snprintf(b, sizeof b, "MASTER  silent   auto %+.1f   manual %+.1f dB", g_eng.mg_auto, g_eng.master_db);
    text_fit(F_SEMI, 15, 20, y + 50, SCREEN_W - 40, TEXT, b);
}

int audio_row_height(void) {
    int avail=(SCREEN_H-44-8-100-56)/audio_row_count();
    return avail<36?36:avail>50?50:avail;
}
static void draw_audio(void) {
    char b[300];
    backdrop();
    surface(0, 0, SCREEN_W, 50);
    text(F_BOLD, 24, 14, 10, TEXT, "AUDIO ROUTING & HEADPHONE CUE");
    /* rows shrink on short screens so the status panel (~100 px) still fits */
    const int top=56, row_h=audio_row_height(), count=audio_row_count();
    for (int i = 0; i < count; i++) {
        int y = top + i * row_h, sel = i == g_ui.sub_sel;
        if (sel) { selbar(0, y, SCREEN_W, row_h - 3); col(TEXT); fill(0, y, 4, row_h - 3); }
        else { col(PANEL); fill(0, y + row_h - 3, SCREEN_W, 1); }
        int first=count==NAUDIO?3:count-2;
        if (i==first || i==first+1) { col(DECKC[i-first]); fill(10, y + 10, 4, row_h - 23); }
        int ty = y + (row_h - 3 - 24) / 2;
        text(F_SEMI, 20, 22, ty, sel ? TEXT : DIM, audio_row_name(i));
        audio_row_value(i, b, sizeof b);
        float vx = SCREEN_W - 50;
        text_fit(F_BOLD, 17, vx - text_w(F_BOLD, 17, b) < 300 ? 300 : vx - text_w(F_BOLD, 17, b), ty + 2, vx - 300, sel ? DECKC[0] : TEXT, b);
        if (sel) { text(F_BOLD, 20, 278, ty, DIM, "<"); text(F_BOLD, 20, vx + 14, ty, DIM, ">"); }
    }
    /* what is actually open, and what the mode means */
    int y = top + count * row_h + 8;
    surface(8, y, SCREEN_W - 16, SCREEN_H - 44 - y - 8);
    if (split_decks(g_set.out_mode)) {
        int two=g_set.out_mode==OUT_DECK_TWO;
        const char *status=two?"Choose two different stereo devices.":"Choose an interface with at least four output channels.";
        if (g_eng.dev) status=two?"Both stereo outputs are open.":"Interface open. Changing either pair swaps both decks.";
        else if (two && *g_set.deck_dev[0] && *g_set.deck_dev[1] && strcmp(g_set.deck_dev[0],g_set.deck_dev[1]))
            status="Output unavailable. Check both devices.";
        else if (!two && !g_eng.offline) status="Output unavailable. Check the four-channel interface.";
        text_fit(F_BOLD,17,20,y+10,SCREEN_W-40,g_eng.dev?GOOD:LOOPC,status);
        text_fit(F_SEMI,16,20,y+40,SCREEN_W-40,TEXT,"Independent stereo feeds with deck volume, EQ and FX. Crossfader bypassed.");
        text_fit(F_SEMI,16,20,y+66,SCREEN_W-40,TEXT,"Grid preview uses a paused deck. Pause one deck if both are playing.");
        draw_hints(SCREEN_H-44);
        return;
    }
    if (g_eng.dev) snprintf(b, sizeof b, "Master now on: %s  \xC2\xB7  %d ch  \xC2\xB7  %d Hz", g_eng.dev_name[0] ? g_eng.dev_name : "system default", g_eng.out_channels, g_eng.rate);
    else snprintf(b, sizeof b, "No audio output open -- check log.txt");
    text_fit(F_SEMI, 15, 20, y + 8, SCREEN_W - 40, g_eng.dev ? GOOD : BARC, b);
    static const char *EXPL[NOUTMODES] = {
        "One output, as before. The headphone cue is not sent anywhere.",
        "One jack + a stereo-to-two-mono splitter: left = master (speakers), right = headphones.",
        "A 4-channel DJ interface on the OTG port: outputs 1-2 master, 3-4 headphones.",
        "Master on one output, headphones on another -- e.g. the jack and a USB DAC.",
    };
    text_fit(F_SEMI, 15, 20, y + 30, SCREEN_W - 40, TEXT, EXPL[g_eng.out_mode]);
    if (g_eng.out_mode != OUT_STEREO) {
        /* what the headphones hear right now: master until a deck cue is pressed */
        const char *hear = !g_eng.pfl[0] && !g_eng.pfl[1] ? (g_eng.hp_auto ? "MASTER (no deck cue on)" : "nothing (no deck cue on)")
                         : g_eng.pfl[0] && g_eng.pfl[1] ? "CUE A + B" : g_eng.pfl[0] ? "CUE A" : "CUE B";
        if (g_eng.out_mode == OUT_TWO && !g_eng.cue_dev) snprintf(b, sizeof b, "Headphone output not open -- pick a second device above");
        else if (g_eng.out_mode == OUT_TWO) {
            CueRingStats st; cuering_stats(&st);
            snprintf(b, sizeof b, "Headphones on %s  \xC2\xB7  hearing %s  \xC2\xB7  buffer %.0f ms, drift %+d ppm, %d dropout%s",
                     g_eng.cue_name[0] ? g_eng.cue_name : "system default", hear, st.fill_ms, st.ppm, st.underruns, st.underruns == 1 ? "" : "s");
        }
        else snprintf(b, sizeof b, "Headphones hearing %s", hear);
        text_fit(F_SEMI, 15, 20, y + 52, SCREEN_W - 40, g_eng.out_mode == OUT_TWO && !g_eng.cue_dev ? LOOPC : GOOD, b);
    }
    static char devs[300]; static Uint32 devs_at;        /* the device list, refreshed once a second */
    if (!devs_at || SDL_GetTicks() - devs_at > 1000) {
        int n = SDL_GetNumAudioDevices(0);
        snprintf(devs, sizeof devs, "%d output%s found", n, n == 1 ? "" : "s");
        for (int k = 0; k < n && k < 3; k++) { const char *nm = SDL_GetAudioDeviceName(k, 0); if (nm) { strncat(devs, k ? ", " : ": ", sizeof devs - strlen(devs) - 1); strncat(devs, nm, sizeof devs - strlen(devs) - 1); } }
        devs_at = SDL_GetTicks();
    }
    text_fit(F_SEMI, 13, 20, y + 76, SCREEN_W - 40, FAINT, devs);
    draw_hints(SCREEN_H - 44);
}

/* ---- Stems and Layout pages: rows, then an info panel ----------------------------- */
int settings_row_height(int n) {
    int h=SCREEN_H<560?40:50, available=(SCREEN_H-112)/n;
    return h<available?h:available;
}
/* lead: how many of the info lines are bright */
static void draw_rows_page_lead(const char *title, int n, const char *(*name)(int), void (*value)(int, char *, size_t),
                                const char *const *info, int ninfo, int lead) {
    char b[300];
    backdrop();
    surface(0, 0, SCREEN_W, 50);
    text(F_BOLD, 24, 14, 10, TEXT, title);
    const int top = 56, row_h = settings_row_height(n);
    for (int i = 0; i < n; i++) {
        int y = top + i * row_h, sel = i == g_ui.sub_sel;
        if (sel) { selbar(0, y, SCREEN_W, row_h - 3); col(TEXT); fill(0, y, 4, row_h - 3); }
        else { col(PANEL); fill(0, y + row_h - 3, SCREEN_W, 1); }
        int ty = y + (row_h - 3 - 24) / 2;
        text(F_SEMI, 20, 22, ty, sel ? TEXT : DIM, name(i));
        value(i, b, sizeof b);
        float vx = SCREEN_W - 50, w = text_w(F_BOLD, 17, b);
        float mw = vx - 22 - text_w(F_SEMI, 20, name(i)) - 30;   /* room for "<" behind the label */
        if (w > mw) w = mw;                                      /* a long file name: cut */
        text_fit(F_BOLD, 17, (int)(vx - w), ty + 2, mw, sel ? DECKC[0] : TEXT, b);
        if (sel) { text(F_BOLD, 20, vx - w - 22, ty, DIM, "<"); text(F_BOLD, 20, vx + 14, ty, DIM, ">"); }
        if (!strcmp(title, "LAYOUT") && (i == 9 || i == 10)) {
            /* Keep the theme preview swatches with the controls in Layout,
             * matching the former look screen without exposing a second set
             * of theme rows in the main settings list. */
            if (i == 9) {
                Col sw[4] = { DECKC[0], DECKC[1], BG, PANEL };
                for (int k = 0; k < 4; k++) { int sx = 300 + k * 22; col(sw[k]); fill(sx, y + 14, 18, 18); col(LINE); frame(sx, y + 14, 18, 18); }
            } else {
                Col sw[3] = { W_LOW, W_MID, W_HIGH };
                for (int k = 0; k < 3; k++) { int sx = 300 + k * 22; col(BG); fill(sx, y + 14, 18, 18); col(sw[k]); fill(sx + 3, y + 17, 12, 12); col(LINE); frame(sx, y + 14, 18, 18); }
            }
        }
    }
    int y = top + n * row_h + 8;
    surface(8, y, SCREEN_W - 16, SCREEN_H - 44 - y - 8);
    for (int i = 0; i < ninfo && y + 8 + i * 22 + 18 < SCREEN_H - 52; i++)
        text_fit(F_SEMI, 15, 20, y + 8 + i * 22, SCREEN_W - 40, i < lead ? TEXT : DIM, info[i]);
    draw_hints(SCREEN_H - 44);
}
static void draw_rows_page(const char *title, int n, const char *(*name)(int), void (*value)(int, char *, size_t),
                           const char *const *info, int ninfo) {
    draw_rows_page_lead(title, n, name, value, info, ninfo, 1);
}

/* Effect settings: the texts are broken between words to the width of the page.
 * A text that does not fit as a whole is left out, with all behind it. */
static void draw_fx_page(void) {
    enum { LINES = 16, LEN = 200 };
    static char line[LINES][LEN];
    const char *info[LINES], *s;
    int n = fx_page_rows(), y = 56 + n * settings_row_height(n) + 8, room = 0, used = 0, lead = 0;
    while (room < LINES && y + 8 + room * 22 + 18 < SCREEN_H - 52) room++;    /* as draw_rows_page_lead */
    for (int k = 0; (s = fxparam_help(g_ui.fx_page, k)); k++) {
        int at = used;
        while (*s && at < room) {
            char *b = line[at];
            size_t len = 0, fits = 0;                 /* up to the last word that fits */
            while (s[len] && len < LEN - 1) {
                size_t e = len; while (s[e] == ' ') e++;
                while (s[e] && s[e] != ' ') e++;
                if (e >= LEN) break;
                memcpy(b, s, e); b[e] = 0;
                if (fits && text_w(F_SEMI, 15, b) > SCREEN_W - 40) break;
                len = fits = e;
            }
            if (!fits) break;                         /* never: a word of 200 letters */
            b[fits] = 0; info[at++] = b;
            s += fits; while (*s == ' ') s++;
        }
        if (*s) break;
        used = at;
        if (!k) lead = used;
    }
    draw_rows_page_lead("EFFECT SETTINGS", n, fx_page_row_name, fx_page_row_value, info, used, lead);
}
static void draw_stems_page(void) {
    static char mem[160], use[160];
    long av = mem_available_mb();
    long long pcm = atomic_load(&g_pcm_bytes) >> 20;
    if (av >= 0) snprintf(mem, sizeof mem, "Memory: %lld MB of decoded audio in use, %ld MB free. Stems use 4x a track (~42 MB a minute).", pcm, av);
    else snprintf(mem, sizeof mem, "Memory: %lld MB of decoded audio in use (limit %d MB). Stems use 4x a track (~42 MB a minute).", pcm, STEM_MEM_MAX_MB);
    snprintf(use, sizeof use, "Mute them with START held: Y X L1 L2 deck A, B A R1 R2 deck B, L3 / R3 all back on (Settings > mapping).");
    const char *info[] = {
        "Split tracks on a computer (Demucs, UVR, Logic ...), then put the stems next to the track:",
        "  Track.mp3 + folder Track.stems/ with vocals, drums, bass, other (.wav / .flac / .mp3)",
        "  or files named Track (Vocals).wav, Track - Drums.wav, Track_bass.wav ...",
        use, mem,
    };
    draw_rows_page("STEMS", NSTEMROWS, stem_row_name, stem_row_value, info, 5);
}
static void draw_layout_page(void) {
    const char *info[] = {
        "Single deck unloads deck B. Stop B before switching. Mixer controls stay mapped when hidden.",
        "Hiding the hint lines gives the waveforms their room.",
        "On a deck with stems, the stem faders take the EQ's place (the EQ still works if mapped).",
        "Text size: bigger text and controls on sharp screens; the waveforms get shorter.",
    };
    draw_rows_page("LAYOUT", NLAYOUTROWS, layout_row_name, layout_row_value, info, 4);
}

/* ---- credits (Settings > Credits) ----------------------------------------------
 * One entry per line: 'H' heading, 'T' title line, 'L' library name, 'D' detail.
 * Keep this list in step with THIRD_PARTY.md when a library is added. */
static const char *const CREDITS[] = {
    "Tdecks4all " OD2_VERSION,
    "DTwo-deck DJ player for handhelds and computers",
    "H",
    "HCREATED BY",
    "LKim Schultz",
    "D@kimschultz.jpg  \xC2\xB7  kimschultz.com.br",
    "H",
    "HLIBRARIES",
    "LSDL2 -- Simple DirectMedia Layer",
    "DSam Lantinga and the SDL contributors  \xC2\xB7  zlib licence",
    "DWindow, graphics, audio output, gamepads, keyboard",
    "Lxwax 1.9 timecode decoder",
    "DMark Hills / GPL version 3",
    "Lyxml",
    "DYoran Heling / MIT",
    "Ldr_mp3, dr_flac, dr_wav  (dr_libs)",
    "DDavid Reid  \xC2\xB7  public domain (Unlicense) or MIT-0",
    "DMP3, FLAC, WAV and AIFF decoding",
    "LFAAD2 2.11.4 / minimp4",
    "DM. Bakker, Nero AG and contributors / GPL v2 or later  \xC2\xB7  lieff / CC0",
    "DM4A (AAC) decoding",
    "LApple Lossless (ALAC) decoder",
    "DApple Inc.  \xC2\xB7  Apache License 2.0",
    "DM4A (Apple Lossless) decoding",
    "LLAME 3.100",
    "DThe LAME Project  \xC2\xB7  LGPL v2 or later",
    "DRecording to MP3",
    "LlibFLAC 1.5.0",
    "DJosh Coalson, Xiph.Org Foundation  \xC2\xB7  BSD (Xiph)",
    "DRecording to FLAC",
    "Lstb_truetype",
    "DSean Barrett  \xC2\xB7  public domain or MIT",
    "DFont rendering",
    "Lstb_image / album covers",
    "DSean Barrett and contributors / public domain or MIT",
    "Lstb_image_write",
    "DSean Barrett  \xC2\xB7  public domain or MIT",
    "DScreenshots in the offline test mode",
    "H",
    "HFONT",
    "LBarlow Condensed",
    "DJeremy Tribby  \xC2\xB7  SIL Open Font License 1.1",
    "H",
    "HSOUNDS",
    "LSonic Palimpsest Impulse Response library",
    "D\xC2\xA9 2022 by Sonic Palimpsest team, University of Kent  \xC2\xB7  CC BY 4.0",
    "DRESPONSE: Air Raid Shelter, HMS Ocelot, House Cellar, Ropery (renamed)",
    "Dresearch.kent.ac.uk/sonic-palimpsest  \xC2\xB7  creativecommons.org/licenses/by/4.0",
    "H",
    "HPLATFORM",
    "LPortMaster",
    "DThe PortMaster team  \xC2\xB7  launcher and gptokeyb on handhelds",
    "LALSA raw MIDI  \xC2\xB7  Windows MIDI (WinMM)  \xC2\xB7  CoreMIDI",
    "DThe operating systems' own MIDI input, no extra libraries",
    "H",
    "DFull licence texts: THIRD_PARTY.md and LICENSE.font-barlow.txt",
};
#define NCREDITS ((int)(sizeof CREDITS / sizeof CREDITS[0]))

static void draw_credits(void) {
    backdrop();
    surface(0, 0, SCREEN_W, 48);
    text(F_BOLD, 24, 14, 10, TEXT, "CREDITS");
    const int top = 64, bottom = SCREEN_H - 52, lh = 30;
    int rows = (bottom - top) / lh, maxs = NCREDITS - rows; if (maxs < 0) maxs = 0;
    if (g_ui.sub_scroll > maxs) g_ui.sub_scroll = maxs;
    for (int i = 0; i < rows && g_ui.sub_scroll + i < NCREDITS; i++) {
        const char *c = CREDITS[g_ui.sub_scroll + i];
        int y = top + i * lh;
        switch (c[0]) {
        case 'T': text(F_BOLD, 24, 22, y, TEXT, c + 1); break;
        case 'H': if (c[1]) { text(F_BOLD, 15, 22, y + 8, LOOPC, c + 1); col(LINE); fill(22, y + 27, SCREEN_W - 44, 1); } break;
        case 'L': text(F_SEMI, 20, 22, y + 2, TEXT, c + 1); break;
        default:  text_fit(F_SEMI, 15, 34, y + 5, SCREEN_W - 56, DIM, c + 1); break;
        }
    }
    if (maxs > 0) {
        int th = rows * lh, bh = th * rows / NCREDITS, by = top + (th - bh) * g_ui.sub_scroll / maxs;
        col(LINE); fill(SCREEN_W - 6, top, 4, th); col(DIM); fill(SCREEN_W - 6, by, 4, bh);
    }
    draw_hints(SCREEN_H - 44);
}

/* Settings > Recording directory, or RESPONSE's Sound folder (recui.c) */
static void draw_recdir(void) {
    char b[1100];
    backdrop();
    surface(0, 0, SCREEN_W, 48);
    text(F_BOLD, 24, 14, 10, TEXT, g_rd.use == RDF_IMPULSES ? "SOUND FOLDER" : "RECORDING DIRECTORY");
    int imp = g_rd.use == RDF_IMPULSES, ro = g_rd.read_only && !imp;
    if (imp) snprintf(b, sizeof b, g_rd.path[0] ? "%d WAV file%s here" : "", g_rd.wavs, g_rd.wavs == 1 ? "" : "s");
    else if (g_rd.read_only) snprintf(b, sizeof b, "READ ONLY");
    else if (g_rd.free >= 0) snprintf(b, sizeof b, g_rd.free >= 10LL << 30 ? "%.0f GB free" : "%.1f GB free", g_rd.free / 1073741824.0);
    else b[0] = 0;
    text_r(F_SEMI, 17, SCREEN_W - 14, 15, ro ? MTC : DIM, b);
    const char *p = g_rd.path;                            /* the end of a long path matters most */
    if (!p[0]) p = "THIS COMPUTER";
    while (text_w(F_SEMI, 17, p) > SCREEN_W - 60 && strchr(p + 1, '/')) p = strchr(p + 1, '/');
    snprintf(b, sizeof b, "%s%s", p == g_rd.path || p[0] == 'T' ? "" : "...", p);
    text_fit(F_SEMI, 17, 14, 56, SCREEN_W - 28, LOOPC, b);
    const int top = 86, row_h = SCREEN_H >= 700 ? 48 : 40, rows = (SCREEN_H - 52 - top) / row_h;
    if (g_rd.sel < g_rd.scroll) g_rd.scroll = g_rd.sel;
    if (g_rd.sel >= g_rd.scroll + rows) g_rd.scroll = g_rd.sel - rows + 1;
    for (int r = 0; r < rows && g_rd.scroll + r < g_rd.n; r++) {
        int i = g_rd.scroll + r, y = top + r * row_h, sel = i == g_rd.sel;
        const RecDirItem *it = &g_rd.it[i];
        if (sel) { selbar(0, y, SCREEN_W, row_h - 3); col(TEXT); fill(0, y, 4, row_h - 3); }
        else { col(PANEL); fill(0, y + row_h - 3, SCREEN_W, 1); }
        int ty = y + (row_h - 3 - 24) / 2, off = g_rd.read_only && it->kind <= RD_NEW && !(imp && it->kind == RD_USE);
        Col c = off ? FAINT : it->kind <= RD_NEW ? GOOD : it->kind == RD_PLACE ? DECKC[0] : sel ? TEXT : DIM;
        text_fit(it->kind == RD_DIR ? F_SEMI : F_BOLD, 20, 22, ty, SCREEN_W - 80, c, it->name);
        if (it->kind >= RD_PLACE) text_r(F_BOLD, 20, SCREEN_W - 22, ty, FAINT, ">");
        hit(0, y, SCREEN_W, row_h, HIT_ITEM, i);
    }
    if (g_rd.n > rows) {
        int th = rows * row_h, bh = th * rows / g_rd.n, by = top + (th - bh) * g_rd.scroll / (g_rd.n - rows);
        col(LINE); fill(SCREEN_W - 6, top, 4, th); col(DIM); fill(SCREEN_W - 6, by, 4, bh);
    }
    draw_hints(SCREEN_H - 44);
}

static void draw_settings_page(void);
static void draw_settings(void) {
    g_nhits[screen_index] = 0;
    draw_settings_page();
    if (g_bd.open == BD_KEYS) draw_keys_dlg();
}
static void draw_settings_page(void) {
    if (g_ui.sub == SUB_RECDIR) { draw_recdir(); return; }
    if (g_ui.sub == 1) { draw_mapping(); return; }
    if (g_ui.sub == 2) { draw_audio(); return; }
    if (g_ui.sub == 4) { draw_gain(); return; }
    if (g_ui.sub == 5) { draw_stems_page(); return; }
    if (g_ui.sub == SUB_FX) { draw_fx_page(); return; }
    if (g_ui.sub == 8) {
        const char *info[]={"Connect stereo line-level timecode to inputs 1 and 2. Turn direct monitoring off.",
          "Relative controls speed and direction. Absolute also follows needle position.",
          "Select START to enable capture. Changing any option stops decoding."};
        draw_rows_page("DVS DECODER",DVS_ROWS,dvs_name,dvs_value,info,3); return;
    }
    if (g_ui.sub == 7) {
        const char *info[] = {
            "NETWORK: Wi-Fi SSID is managed by the handheld OS, not decks4all. Put every device on the same SSID / network first.",
            "SESSION: choose the same Session ID on every device, then choose the correct role / device.",
            "LIBRARY SHARING: the host owns the master. A client downloads a temporary track copy for CUE and grid preview; load the track, wait for CUE COPY, then press CUE B.",
            "CONNECTION: CONNECT starts the decks4all link. Peer status and Network drops show whether the link is usable."
        };
        draw_rows_page("SYNC OVER WIFI",LINK_ROWS,link_name,link_value,info,4); return;
    }
    if (g_ui.sub == 6) { draw_layout_page(); return; }
    if (g_ui.sub == 3) { draw_credits(); return; }
    backdrop();
    surface(0, 0, SCREEN_W, 96);
    text(F_BOLD, SCREEN_W >= 900 ? 24 : 20, 14, 8, TEXT, "SETTINGS");
    text_r(F_SEMI, 13, SCREEN_W - 14, 12, DIM, "decks4all " OD2_VERSION);
    /* Browser-style category tabs. They stay on one compact strip on handhelds
     * and gain generous spacing on desktop resolutions. */
    int tab_cols = SCREEN_W >= 1100 ? settings_tab_count() : 7;
    int tab_rows = (settings_tab_count() + tab_cols - 1) / tab_cols;
    int tabs_y = 42, tabs_h = 28, tabs_w = SCREEN_W / tab_cols;
    for (int t = 0; t < settings_tab_count(); t++) {
        int tr = t / tab_cols, tc = t % tab_cols;
        int x = tc * tabs_w, w = tc == tab_cols - 1 ? SCREEN_W - x : tabs_w;
        int y = tabs_y + tr * tabs_h, active = t == g_ui.set_tab;
        if (active) { col(LOOPC); fill(x + 4, y + tabs_h - 3, w - 8, 3); }
        text_c(F_BOLD, SCREEN_W >= 1100 ? 14 : 10,
               x + w / 2, y + 5, active ? TEXT : DIM, settings_tab_name(t));
    }
    /* A scrolling list: the visible row count comes from the screen height,
     * so other resolutions only change how many rows show at once. */
    const int top = 42 + tab_rows * 28 + 8, row_h = SCREEN_H >= 700 ? 52 : SCREEN_H >= 500 ? 46 : 40, hint_y = SCREEN_H - 44;
    const int help_h = SCREEN_H >= 600 ? 104 : 76, help_y = hint_y - help_h, bottom = help_y - 8;
    int nsettings = settings_visible_count();
    int rows = (bottom - top) / row_h; if (rows < 1) rows = 1; if (rows > nsettings) rows = nsettings;
    if (g_ui.set_sel < g_ui.set_scroll) g_ui.set_scroll = g_ui.set_sel;
    if (g_ui.set_sel >= g_ui.set_scroll + rows) g_ui.set_scroll = g_ui.set_sel - rows + 1;
    if (g_ui.set_scroll > nsettings - rows) g_ui.set_scroll = nsettings - rows;
    if (g_ui.set_scroll < 0) g_ui.set_scroll = 0;
    char b[64];
    for (int r = 0; r < rows; r++) {
        int row = g_ui.set_scroll + r;
        int i = settings_row_at(row);
        int y = top + r * row_h, sel = row == g_ui.set_sel;
        if (sel) { selbar(0, y, SCREEN_W, row_h - 3); col(TEXT); fill(0, y, 4, row_h - 3); }
        else { col(PANEL); fill(0, y + row_h - 3, SCREEN_W, 1); }
        int fxrow = i >= SET_FX_AU && i <= SET_FX_BD;
        if (fxrow) {                                    /* FX rows: deck colour tab */
            col(DECKC[(i - SET_FX_AU) / 2]); fill(10, y + 10, 4, row_h - 23);
        }
        int ty = y + (row_h - 3 - 24) / 2;
        text(F_SEMI, 20, 22, ty, sel ? TEXT : DIM, settings_name(i));
        settings_value(i, b, sizeof b);
        float vw = text_w(F_BOLD, 20, b);
        Col vc = sel ? DECKC[fxrow ? (i - SET_FX_AU) / 2 : 0] : TEXT;
        int vx = SCREEN_W - 50;
        text_r(F_BOLD, 20, vx, ty, vc, b);
        if (sel) { text(F_BOLD, 20, vx - vw - 26, ty, DIM, "<"); text(F_BOLD, 20, vx + 14, ty, DIM, ">"); }
        if (i == SET_PALETTE || i == SET_WAVE) {        /* swatches: decks + background + panel / the three bands */
            Col sw[4] = { DECKC[0], DECKC[1], BG, PANEL }, ww[3] = { W_LOW, W_MID, W_HIGH };
            int n = i == SET_PALETTE ? 4 : 3;
            for (int k = 0; k < n; k++) {
                int sx = 300 + k * 22;
                if (i == SET_WAVE) { col(BG); fill(sx, y + 14, 18, 18); }
                col(i == SET_PALETTE ? sw[k] : ww[k]); if (i == SET_PALETTE) fill(sx, y + 14, 18, 18); else fill(sx + 3, y + 17, 12, 12);
                col(LINE); frame(sx, y + 14, 18, 18);
            }
        }
        if (i == SET_XCURVE) draw_curve(300, y + 5, 110, row_h - 12, g_set.xcurve);
        if (i == SET_MAPPING || i == SET_AUDIO || i == SET_CREDITS || i == SET_GAIN) { col(LINE); fill(10, y + 10, 4, row_h - 23); }
    }
    /* scrollbar + position */
    if (nsettings > rows) {
        int th = rows * row_h - 3, bh = th * rows / nsettings;
        int by = top + (th - bh) * g_ui.set_scroll / (nsettings - rows);
        col(LINE); fill(SCREEN_W - 6, top, 4, th);
        col(DIM); fill(SCREEN_W - 6, by, 4, bh);
    }
    snprintf(b, sizeof b, "%d / %d   \xC2\xB7   saved to data/settings.conf", g_ui.set_sel + 1, nsettings);
    text_c(F_SEMI, 13, SCREEN_W / 2, bottom - 10, FAINT, b);
    surface(8, help_y, SCREEN_W - 16, help_h);
    col(LOOPC); fill(8, help_y, SCREEN_W - 16, 3);
    int rec_row = settings_rec_row(settings_row_at(g_ui.set_sel));
    const char *help = "Choose a setting with UP / DOWN. LEFT / RIGHT changes it immediately.";
    switch (g_ui.set_tab) {
    case 0: help = "Multiplayer controls role, session, sharing and peer status. Wi-Fi association stays in the handheld OS; client cue copies play through the selected physical output."; break;
    case 1: help = rec_row >= 0 ? rec_row_help(rec_row) : "Audio Outputs selects the physical master device, output mode, cue devices, the library-client cue output, and records the set."; break;
    case 2: help = "Cue & Headphones controls cue buttons, cue mix, level, and master-in-headphones behavior."; break;
    case 3: help = "Gain & Safety controls auto-gain, manual trim, the leveler and the soft limiter."; break;
    case 4: help = "Decks controls the deck mode, screen arrangement and per-deck display options."; break;
    case 5: help = "Playback controls beat grids, quantization, pitch range, key lock and sync behavior."; break;
    case 6: help = "Controls includes pad / MIDI mapping, the FX actions, the effect settings and the stick dead zone."; break;
    case 7: help = "Library controls played marks, key display source and the BPM analysis range for this folder."; break;
    case 8: help = "Stems settings apply when a track has a Stems folder or sibling stem files."; break;
    case 9: help = "DVS decodes line-level timecode. Connect inputs, disable direct monitoring, then enable capture."; break;
    case 10: help = "Advanced settings affect DSP locks, master trim, crossfader behavior and diagnostics."; break;
    case 11: help = "Appearance controls the skin, colours, waveform, background and readable text sizing."; break;
    case 12: help = "decks4all 1.6.3 · Kim Schultz · @kimschultz.jpg · kimschultz.com.br"; break;
    }
    text_fit(F_SEMI, 15, 20, help_y + 14, SCREEN_W - 40, TEXT, help);
    char st[300];
    if (rec_row >= 0) { rec_status_line(st, sizeof st); text_fit(F_SEMI, 13, 20, help_y + (help_h > 90 ? 64 : 39), SCREEN_W - 40, GOOD, st); }
    if (rec_row < 0 || help_h > 90) text(F_SEMI, 13, 20, help_y + 39, DIM, "A / RIGHT changes the selected row · B backs out and saves · L1 / R1 changes tab");
    draw_hints(hint_y);
}

/* the recording, on a screen without a crossfader */
static void draw_rec_badge(int player) {
    int shown = g_rec_shown, blink; g_rec_shown = 0;
    char b[32];
    if (screen_index || shown || !rec_label(b, sizeof b, &blink)) return;
    int w = (int)text_w(F_BOLD, 15, b) + 34, x, y;
    if (g_ui.settings || g_ui.browser || g_ed.open) { x = SCREEN_W - w - 8; y = SCREEN_H - 44 - 26; }
    else if (player) { x = (SCREEN_W - w) / 2; y = 4; }
    else { x = SCREEN_W * 2 / 3 - w; y = HDR_H - 24; }     /* deck A's header, between the marks and the times */
    cola(PANEL, 230); fill(x, y, w, 22);
    col(MTC); frame(x, y, w, 22);
    if (blink) fill(x + 8, y + 7, 9, 9);
    text(F_BOLD, 15, x + 24, y + 2, TEXT, b);
    text_flush();
}

/* ---- frame --------------------------------------------------------------- */

/* Single player. Drawing records the same bounds used for pointer events. */
enum { OPEN_HOT = NACT, OPEN_PERFORMANCE, MIX_FADER };
static struct { SDL_Rect rect; int action; } hitboxes[2][32];
static int counts[2], pointers[2];
#define pointer_action pointers[screen_index]
#define player_keys hitboxes[screen_index]
#define player_count counts[screen_index]
static int player_unit(void) { return SCREEN_H < 560 ? 46 : SCREEN_H > 740 ? 66 : 56; }

static void player_key(int x, int y, int w, int h, const char *title, const char *hint, Col accent, int act) {
    if (player_count >= 32) return;
    player_keys[player_count].rect = (SDL_Rect){x,y,w,h};
    player_keys[player_count++].action = act;
    int held = mapping_action_held(act);
    surface(x+2,y+2,w-4,h-4);
    if (held) { Col pc = accent; pc.a = 210; col(pc); fill(x+3, y+3, w-6, h-7); }
    col(held ? TEXT : LINE); frame(x+2,y+2,w-4,h-4);
    col(accent); fill(x+3,y+h-6,w-6,3);
    int fs = h < 36 || w<76 ? 14 : h > 74 ? 23 : 19;
    text_c(F_BOLD,fs,x+w/2,y+(h-fs-(hint ? 17 : 0))/2-3,held ? BG : TEXT,title);
    if (hint) text_c(F_SEMI,14,x+w/2,y+h/2+1,DIM,hint);
}

/* The upper half of the single-deck MIXER tile is deliberately display-only.
 * It mirrors the compact channel strip in the full mixer without stealing a
 * click from the actual MIXER button below it. */
static void draw_single_mixer_status(int x, int y, int w, int h, const Deck *d, int side, int hpf_lock) {
    surface(x + 2, y + 2, w - 4, h - 4);
    col(LINE); frame(x + 2, y + 2, w - 4, h - 4);
    char b[96], fx[80];
    int cw = (w - 6) / 2, rh = (h - 6) / 2;
    int cx[2] = { x + 3 + cw / 2, x + 3 + cw + (w - 6 - cw) / 2 };
    int cy[2] = { y + 3 + rh / 2 - 5, y + 3 + rh + (h - 6 - rh) / 2 - 5 };
    /* Keep each label inside its own cell; this prevents long FX names from
     * drifting into the neighboring column on 480x320 and portrait layouts. */
    #define STATUS_CELL(font,px,col_,colidx,rowidx,str_) do { \
        float _mw = (float)cw - 6, _tw = text_w((font),(px),(str_)); \
        text_fit((font),(px),cx[(colidx)] - fminf(_tw,_mw) / 2.f,cy[(rowidx)],_mw,(col_), (str_)); \
    } while (0)
    snprintf(b, sizeof b, "CH %c %d%%", 'A' + side, (int)lroundf(d->volume * 100));
    STATUS_CELL(F_BOLD, 10, DECKC[side], 0, 0, b);
    fx_label(fx, sizeof fx, 0, d->fx_amt);
    STATUS_CELL(F_SEMI, 9, DIM, 1, 0, fx);
    snprintf(b, sizeof b, "HPF LOCK %s", hpf_lock ? "ON" : "OFF");
    STATUS_CELL(F_SEMI, 9, hpf_lock ? GOOD : DIM, 0, 1, b);
    snprintf(b, sizeof b, "EQ LOW CUT %s", d->eq_kill[2] ? "ON" : "OFF");
    STATUS_CELL(F_SEMI, 9, d->eq_kill[2] ? BARC : DIM, 1, 1, b);
    #undef STATUS_CELL
    col(LINE); vline(x + 3 + cw, y + 5, y + h - 5); SDL_RenderDrawLine(R, x + 5, y + 3 + rh, x + w - 5, y + 3 + rh);
}

int ui_settings_row_at(int y) {
    int tab_cols = SCREEN_W >= 1100 ? settings_tab_count() : 7;
    int tab_rows = (settings_tab_count() + tab_cols - 1) / tab_cols;
    const int top = 42 + tab_rows * 28 + 8, row_h = SCREEN_H >= 700 ? 52 : SCREEN_H >= 500 ? 46 : 40, hint_y = SCREEN_H - 44;
    const int help_h = SCREEN_H >= 600 ? 104 : 76, bottom = hint_y - help_h - 8;
    int rows = (bottom - top) / row_h;
    if (rows < 1) rows = 1;
    if (rows > settings_visible_count()) rows = settings_visible_count();
    if (y < top || y >= top + rows * row_h) return -1;
    int row = g_ui.set_scroll + (y - top) / row_h;
    return row >= 0 && row < settings_visible_count() ? row : -1;
}

void ui_settings_hover(int y) {
    int row = ui_settings_row_at(y);
    if (row >= 0) g_ui.set_sel = row;
}

static int editor_hotcue_held(int slot) {
    if (!g_ui.start_held) return 0;
    for (int b = 0; b < B_COUNT; b++)
        if (g_ui.pad_held[b] && mapping_hotcue_slot(LAYER_START, b) == slot) return 1;
    return 0;
}

static void draw_editor_hotcue_row(int y, int h) {
    for (int i = 0; i < 9; i++) {
        int x = i * SCREEN_W / 9, w = SCREEN_W / 9;
        if (i == 8) {
            int held = g_ui.start_held && g_ui.pad_held[B_L3];
            surface(x + 2, y + 2, w - 4, h - 4);
            if (held) { Col pc = BARC; pc.a = 210; col(pc); fill(x + 3, y + 3, w - 6, h - 7); }
            col(held ? TEXT : BARC); frame(x + 2, y + 2, w - 4, h - 4);
            col(BARC); fill(x + 3, y + h - 6, w - 6, 3);
            text_c(F_BOLD, 14, x + w / 2, y + h / 2 - 10, held ? BG : TEXT, "CLEAR ALL");
            text_c(F_SEMI, 11, x + w / 2, y + h / 2 + 9, held ? BG : BARC, "START+L3");
            continue;
        }
        int held = editor_hotcue_held(i);
        Col ac = hotcue_color(i);
        surface(x + 2, y + 2, w - 4, h - 4);
        if (held) { Col pc = ac; pc.a = 210; col(pc); fill(x + 3, y + 3, w - 6, h - 7); }
        col(held ? TEXT : LINE); frame(x + 2, y + 2, w - 4, h - 4);
        col(ac); fill(x + 3, y + h - 6, w - 6, 3);
        char b[16]; snprintf(b, sizeof b, "HOT CUE %d", i + 1);
        text_c(F_BOLD, h > 40 ? 17 : 14, x + w / 2, y + h / 2 - 10, held ? BG : TEXT, b);
        text_c(F_SEMI, 12, x + w / 2, y + h / 2 + 9, held ? BG : DIM, i < 4 ? "D-PAD" : "FACE");
    }
}

void player_drag(int x) {
    if (!cross_drag || !cross_area.w || g_ui.browser || g_ui.settings || g_ed.open) return;
    float v = (float)(x - cross_area.x) / cross_area.w;
    g_eng.xfade = fabsf(v - .5f) < .02f ? .5f : fminf(1, fmaxf(0,v));
}

void player_click(int x, int y, int down) {
    if (!down) {
        if (!screen_index) cross_drag = 0;
        if (pointer_action) mapping_action(pointer_action,0);
        pointer_action = 0;
        return;
    }
    if ((!g_touch && !layout_single_deck() && g_set.dual!=1) || (!screen_index && (g_ui.settings || g_ui.browser || g_ed.open))) return;
    SDL_Point pt = {x,y};
    if (g_touch && !screen_index && SDL_PointInRect(&pt, &cross_area)) {
        cross_drag = 1;
        player_drag(x);
        return;
    }
    for (int i=0; i<player_count; i++) {
        SDL_Rect r = player_keys[i].rect;
        if (!SDL_PointInRect(&pt,&r)) continue;
        int a = player_keys[i].action;
        if (g_set.dual==1 && a==ACT_MIXER) { g_set.placement ^= 1<<screen_index; return; }
        if (screen_index) {
            if (a>=ACT_A_CUE && a<=ACT_A_PFL) a+=ACT_B_CUE-ACT_A_CUE;
            else if (a==ACT_PITCH_DOWN || a==ACT_PITCH_UP) {
                deck_tempo_nudge(&g_eng.deck[1],a==ACT_PITCH_UP?.0005:-.0005); return;
            } else if (a>=ACT_HOT1 && a<=ACT_HOT8) {
                deck_hot(&g_eng.deck[1],4*g_ui.bank+a-ACT_HOT1); return;
            }
        }
        if (a == OPEN_HOT || a==OPEN_PERFORMANCE) {
            int page=a==OPEN_HOT?1:2;
            if (page==2 && g_ui.hot_open==2) g_ui.hot_open=3;
            else if (page==2 && g_ui.hot_open==3) g_ui.hot_open=0;
            else g_ui.hot_open=g_ui.hot_open==page?0:page;
            g_ui.mixer_open=0;
        }
        else if (a >= MIX_FADER) {
            float v = fminf(1,fmaxf(0,1.f-(y-r.y-8.f)/(r.h-36)));
            g_ui.mix_sel=a-MIX_FADER;
            mixer_set(g_ui.mix_sel,v);
        } else { pointer_action = a; mapping_action(a,1); }
        return;
    }
}

static AnalysisResult reference;
static char reference_title[256],reference_artist[256],reference_key[16];
static CoverArt reference_cover;
static double reference_start;
void guide_clear(void) {
    free(reference.wave); reference=(AnalysisResult){0};
}
void guide_select(const char *path,const char *name) {
    AnalysisResult r={0};
    if (cache_load(g_lib.cache,path,&r) || !r.wave || r.wave_cols<=0) {
        free(r.wave); ui_toast("Wait for track analysis before choosing a reference"); return;
    }
    guide_clear(); reference=r; reference_start=now_seconds();
    library_tags(path,reference_title,sizeof reference_title,reference_artist,sizeof reference_artist,
              reference_key,sizeof reference_key);
    if (!reference_title[0]) snprintf(reference_title,sizeof reference_title,"%s",name);
    cover_load(&reference_cover,path);
    if (getenv("OD2_TEST")) reference_start-=8;
    else ui_toast("Reference running at %.2f BPM",r.bpm);
}
static int guide_height(void) {
    if (layout_single_deck() || g_set.dual==1) return (int)fmax(28,fmin(72,SCREEN_H*.086));
    return 0;
}
static void draw_guide(int y,int h,int other) {
    int width=SCREEN_W,cx=width/2,cy=y+h/2;
    double now=now_seconds(),bpm=0,phase=0,pos=0,speed=1,age=0;
    const unsigned char *wave=NULL;
    const char *title=NULL;
    int cols=0,remote=0;
    if (remote_library_client()) {
        Deck *d=&remote_decks[other];
        if(d->track) {
            wave=d->track->wave; cols=d->track->wave_cols;
            pos=remote_seconds(other); speed=deck_view_speed(d);
            bpm=deck_bpm(d); phase=(pos-d->track->first_beat)*d->track->bpm/60;
            title=d->track->title;
        }
    } else if (serves_library() && g_set.single==2 && g_eng.deck[other].track) {
        /* The two-device library host owns Deck B locally. Its controller
         * packet is occupied by the shared-library cache, so peer_guide is
         * intentionally unavailable; draw the host's real Deck B instead. */
        Deck *d=&g_eng.deck[other];
        wave=d->track->wave; cols=atomic_load(&d->track->wave_cols);
        speed=deck_view_speed(d); pos=g_disp[other]; bpm=deck_bpm(d);
        phase=(pos-d->track->first_beat)*d->track->bpm/60;
        title=d->track->title;
    } else if (layout_single_multiplayer() && peer_guide.valid) {
        remote=1; title=peer_guide.title; bpm=peer_guide.bpm;
        age=peer_guide.playing?fmax(0,now-peer_guide.when):0;
        phase=peer_guide.phase+age*bpm/60;
    } else if (g_set.single==1 && reference.wave) {
        wave=reference.wave; cols=reference.wave_cols; bpm=reference.bpm;
        pos=fmod(reference.default_cue+now-reference_start,cols/WAVE_CPS);
        phase=(pos-reference.first_beat)*bpm/60;
        title=reference_title;
    } else if (g_set.dual==1 && g_eng.deck[other].track) {
        Deck *d=&g_eng.deck[other];
        wave=d->track->wave; cols=atomic_load(&d->track->wave_cols);
        speed=deck_view_speed(d); pos=g_disp[other]; bpm=deck_bpm(d);
        phase=(pos-d->track->first_beat)*d->track->bpm/60;
        title=d->track->title;
    }
    surface(0,y,width,h);
    col(LINE); fill(0,cy,width,1); fill(0,y+h-1,width,1);
    if (!title) {
        text_c(F_SEMI,14,cx,cy-8,DIM,g_set.single==1?"B IN BROWSER  /  SELECT REFERENCE":other?"DECK B  /  WAITING FOR TRACK":"DECK A  /  WAITING FOR TRACK");
        return;
    }
    if (wave && remote_library_client()) {
        /* Batch the reference strip by band, even on software renderers. */
        const Col colors[NBANDS]={W_LOW,W_MID,W_HIGH};
        float gain=remote_decks[other].track->wave_gain;
        double step=g_ui.zoom*speed*WAVE_CPS/width;
        for(int base=0;base<width;base+=512) {
            SDL_Rect spans[NBANDS][256];
            int counts[NBANDS]={0};
            for(int x=base;x<width && x<base+512;x+=2) {
                int start=(int)floor(pos*WAVE_CPS+(x-cx)*step);
                int end=start+1+(int)(2*step);
                uint8_t peak[NBANDS]={0};
                for(int i=start<0?0:start;i<cols && i<end;i++)
                    for(int b=0;b<NBANDS;b++)
                        if(wave[i*NBANDS+b]>peak[b]) peak[b]=wave[i*NBANDS+b];
                for(int b=0;b<NBANDS;b++) {
                    int a=band_h(peak[b],gain*BANDG[b],h/2-2);
                    if(a) spans[b][counts[b]++]=(SDL_Rect){x,cy-a,2,a*2};
                }
            }
            for(int b=0;b<NBANDS;b++) if(counts[b]) {
                col(colors[b]); SDL_RenderFillRects(R,spans[b],counts[b]);
            }
        }
    } else {
    col(DECKC[other]);
    for (int x=0;x<width;x+=2) {
        double dt=(x-cx)*g_ui.zoom/width;
        int peak=0;
        if (remote) {
            int k=(int)floor(GUIDE_BINS/2+(dt+age)*50);
            if ((unsigned)k<GUIDE_BINS) peak=peer_guide.wave[k];
        } else if (wave) {
            int k=(int)floor((pos+dt*speed)*WAVE_CPS);
            int end=k+1+(int)(2*g_ui.zoom*speed*WAVE_CPS/width);
            for (;k<end;k++) if ((unsigned)k<(unsigned)cols)
                for (int j=0;j<NBANDS;j++) if (wave[k*NBANDS+j]>peak) peak=wave[k*NBANDS+j];
        }
        int a=peak*(h-6)/400; if (a>h/2-2) a=h/2-2;
        if (a) fill(x,cy-a,2,2*a);
    }
    }
    if (bpm>0) {
        double step=60.*width/(bpm*g_ui.zoom);
        col(DIM);
        for (double x=cx+(ceil(phase)-phase)*step; x<width; x+=step) fill((int)x,y+1,1,h-2);
        for (double x=cx+(ceil(phase)-phase-1)*step; x>=0; x-=step) fill((int)x,y+1,1,h-2);
    }
    char caption[300];
    snprintf(caption,sizeof caption,"%s  %.2f   %s",g_set.single==1?"REF":other?"B":"A",bpm,title);
    col(PANEL); fill(0,y,cx-14,18);
    text_fit(F_SEMI,14,5,y,cx-20,TEXT,caption);
    col(TEXT); fill(cx-1,y,2,h);
}

/* Two equal track headers. Letter and color stay with the physical player
 * when tempo control moves. Only the current screen's transport is active. */
static void header_cover(int side,int x,int y,int n,const CoverArt *art) {
    CoverTexture *cache=&covers[screen_index][side];
    if (art && art->valid) {
        if (!cache->texture)
            cache->texture=SDL_CreateTexture(R,SDL_PIXELFORMAT_RGB565,SDL_TEXTUREACCESS_STATIC,COVER_SIDE,COVER_SIDE);
        if (cache->texture && (!cache->last.valid || memcmp(art->pixels,cache->last.pixels,sizeof art->pixels))) {
            if (SDL_UpdateTexture(cache->texture,NULL,art->pixels,2*COVER_SIDE)==0) cache->last=*art;
            else cache->last.valid=0;
        }
        if (cache->texture && cache->last.valid) {
            SDL_Rect dst={x,y,n,n};
            SDL_RenderCopy(R,cache->texture,NULL,&dst);
            return;
        }
    }
    /* Empty sleeve and record for untagged tracks. */
    Col accent=DECKC[side];
    col(mixc(PANEL,accent,.15f)); fill(x,y,n,n);
    float r=n*.44f,cx=x+n*.5f,cy=y+n*.5f;
    ball(cx,cy,r,r,-.45f,-.45f,rgba(66,70,78,255),rgba(9,9,12,255));
    ball(cx,cy,r*.36f,r*.36f,0,0,accent,accent);
    ball(cx,cy,1.5f,1.5f,0,0,BLACK_,BLACK_);
}

static void track_header(int side,int role,int height) {
    /* Each title gets a quarter of the header. The four transport controls
     * share the remaining half, including in paired play. */
    int x=side*SCREEN_W/4,end=(side+1)*SCREEN_W/4;
    int local=side==role, badge=height*2/5, square=height-12;
    const Deck *deck=remote_library_client()?&remote_decks[side]:local?&g_eng.deck[screen_index]:(serves_library() && g_set.single==2)?&g_eng.deck[side]:g_set.dual==1?&g_eng.deck[side]:NULL;
    const Track *track=deck?deck->track:NULL;
    const CoverArt *art=NULL;
    const char *title="No track",*artist="Open BROWSE";
    int key=-1, shift=0;
    if (track) {
        title=track->title; artist=track->artist;
        int ready=atomic_load_explicit(&track->analysed,memory_order_acquire);
        key=key_resolve(track->key,ready?track->key_det:-1);
        shift=deck->key_shift;
        if (atomic_load_explicit(&track->cover_ready,memory_order_acquire)) art=&track->cover;
    } else if (!local && g_set.single==1) {
        if (reference.wave) {
            title=reference_title; artist=reference_artist; art=&reference_cover;
            key=key_resolve(reference_key,reference.key);
        } else { title="Reference"; artist="B in browser"; }
    } else if (!local && g_set.single==2) {
        if (peer_guide.valid) {
            title=peer_guide.title; artist=peer_guide.artist; art=&peer_guide.cover;
            key=key_resolve(peer_guide.key,peer_guide.detected_key); shift=peer_guide.key_shift;
        } else artist=link_connected()?"Waiting for track":"Waiting for link";
    }
    Col dc=DECKC[side];
    col(local?dc:mixc(PANEL,dc,.15f)); fill(x,0,badge,height);
    text_c(F_BOLD,20,x+badge/2,(height-20)/2,
           local?(lum(dc)>.51f?BLACK_:WHITE_):dc,side?"B":"A");
    header_cover(side,x+badge+5,6,square,art);
    int left=x+badge+square+11,width=end-left-5;
    text_fit(F_BOLD,height<52?17:20,left,height/2-22,width,TEXT,title);
    if (track || art) {
        char short_key[12]="--";
        if (key>=0) key_short((key/12)*12+(key+shift+12)%12,short_key,sizeof short_key);
        if (shift) snprintf(short_key+strlen(short_key),sizeof short_key-strlen(short_key)," %+d",shift);
        int pad=(int)ceilf(text(F_BOLD,15,left,height/2+2,dc,short_key))+7;
        left+=pad; width-=pad;
    }
    if (width>12) text_fit(F_SEMI,15,left,height/2+2,width,DIM,artist);
    if (layout_single_multiplayer() && link_connected() && !link_external() && local!=link_master()) {
        player_keys[player_count].rect=(SDL_Rect){x,0,end-x,height};
        player_keys[player_count++].action=ACT_SYNC_MASTER;
    }
    col(local?dc:LINE); fill(x,height-2,end-x,2);
}

static void draw_player(void) {
    int side=assigned_deck_b(), remote=remote_library_client();
    Deck *d=remote?&remote_decks[side]:&g_eng.deck[screen_index];
    const Deck *status_d=remote?&g_eng.deck[0]:d;
    int status_hpf=remote?remote_decks[side].hpf_lock:d->hpf_lock;
    Track *t=d->track;
    if(remote) g_disp[side]=remote_seconds(side);
    int u = player_unit(), w = SCREEN_W, h = SCREEN_H;
    int top = 2*u+28+guide_height(), bottom = h-3*u;
    int strip = g_set.dual && mixer_visible() ? MIX_H : 0;
    if (strip) draw_mixer(bottom-strip);
    char b[64], bpm[24] = "--.--", remain[24] = "--:--.-";
    int role = screen_index || assigned_deck_b();
    Col dc = DECKC[role];
    player_count = 0;
    draw_guide(2*u+28,guide_height(),!role);
    surface(0,0,w,u);
    track_header(0,role,u);
    track_header(1,role,u);
    if (t) {
        fmt_time(remain,sizeof remain,deck_length(d)-g_disp[d->id],1);
        if (deck_bpm(d)>0) snprintf(bpm,sizeof bpm,"%.2f",deck_bpm(d));
    }
    const char *buttons[]={"MT","SYNC","PFL","BROWSE"};
    const int actions[]={ACT_A_KEYLOCK,ACT_A_SYNC,ACT_A_PFL,ACT_BROWSER};
    Col accents[]={d->keylock?dc:LINE,d->sync?dc:LINE,g_eng.pfl[d->id]?LOOPC:LINE,dc};
    for (int i=0;i<4;i++) {
        int x=w*(4+i)/8, end=w*(5+i)/8;
        player_key(x,0,end-x,u,buttons[i],NULL,accents[i],actions[i]);
    }
    snprintf(b,sizeof b,"%+.2f%%",100*d->tempo);
    const char *labels[] = {"REMAIN","QUANTIZE","PLAYER","TEMPO","BPM"};
    char grid[12]="ON";
    if (!g_eng.quantize) strcpy(grid,"OFF");
    else if (g_set.quant_div>1) snprintf(grid,sizeof grid,"1/%d",g_set.quant_div);
    const char *values[] = {remain,grid,d->reverse?"REV":d->slipping?"SLIP":d->vinyl?"VINYL":d->slip?"SLIP ON":d->playing?"PLAYING":d->play_wait?"WAIT":"READY",b,bpm};
    int centers[] = {9,29,47,66,89};
    if (STYLE==STYLE_BEVEL || fabsf(lum(TEXT)-lum(BG))<.4f) surface(0,u,w,u);
    for (int i=0;i<5;i++) {
        int x=w*centers[i]/100;
        text_c(F_SEMI,14,x,u+2,DIM,labels[i]);
        Col c=i==1?LOOPC:i==2?dc:TEXT;
        if (fabsf(lum(c)-lum(PANEL))<.35f) c=mixc(c,TEXT,.65f);
        text_c(F_BOLD,22,x,u+19,c,values[i]);
    }
    for (int i=0;i<10;i++) {
        col(g_ui.vu[d->id]*10>i ? (i>7?BARC:GOOD) : LINE);
        fill(w-19,2*u-(i+1)*(u/10),13,u/10-1);
    }
    if (!g_ui.mixer_open || !mixer_visible()) draw_phase(2*u);
    if (!g_set.dual && g_ui.mixer_open && mixer_visible()) {
        const char *labs[] = {"GAIN","HI","MID","LOW","VOL"};
        int count=mixer_count();
        for (int i=0;i<count;i++) {
            int x = w*i/count, width = w*(i+1)/count-x, height = WAVE_H;
            float v = mixer_value(i);
            Col accent = !mixer_allowed(i) ? FAINT : i<10 ? DECKC[i/5] : LOOPC;
            player_keys[player_count].rect = (SDL_Rect){x,top,width,height};
            player_keys[player_count++].action = MIX_FADER+i;
            int y = top+8+(int)((height-36)*(1-v));
            if (i==g_ui.mix_sel) { col(accent); frame(x+1,top,width-2,height); }
            col(LINE); fill(x+width/2-2,top+8,4,height-36);
            col(accent); fill(x+width/2-16,y-3,32,6);
            if (i<10) snprintf(b,sizeof b,"%c %s",'A'+i/5,labs[i%5]);
            else snprintf(b,sizeof b,"%s",i==10?"CROSS":"MAIN");
            text_c(F_BOLD,14,x+width/2,top+height-21,TEXT,b);
            if (i==g_ui.mix_sel) {
                if (i==0 || i==5) snprintf(b,sizeof b,"GAIN %+.1f dB",24*v-12);
                else if (i==11) snprintf(b,sizeof b,"MASTER %+.1f dB",18*v-12);
                else snprintf(b,sizeof b,"%.1f%%",100*v);
                col(PANEL); fill(w/2-90,top-27,180,25);
                text_c(F_BOLD,16,w/2,top-24,accent,mixer_allowed(i)?b:"LOCKED");
            }
        }
    } else draw_wave(d,top,WAVE_H);
    draw_overview(d,bottom-strip-36);
    int edge[] = {0,12,24,34,52,62,74,88,100};
    int acts[] = {ACT_A_JUMP_BACK,ACT_A_JUMP_FWD,ACT_A_LOOP_HALF,ACT_A_LOOP,ACT_A_LOOP_X2,ACT_PITCH_DOWN,ACT_A_TEMPO0,ACT_PITCH_UP};
    char back[16],fwd[16],loop[16];
    double jump = g_set.dual ? 16 : g_set.jump_beats;
    snprintf(back,sizeof back,"-%g",jump);
    snprintf(fwd,sizeof fwd,"+%g",jump);
    if (d->loop_beats<=0) snprintf(loop,sizeof loop,"4");
    else if (d->loop_beats<1) snprintf(loop,sizeof loop,"1/%g",1/d->loop_beats);
    else snprintf(loop,sizeof loop,"%g",d->loop_beats);
    const char *titles[] = {back,fwd,"1/2",loop,"x2","-","0%","+"};
    const char *hints[] = {"JUMP","JUMP",NULL,d->loop_on?"EXIT":"LOOP",NULL,"TEMPO","RESET","TEMPO"};
    if (g_ui.start_held) {
        for (int i = 0; i < 8; i++) {
            char hb[8]; snprintf(hb, sizeof hb, "HOT %d", i + 1);
            player_key(i * w / 8, bottom, w / 8, u, hb, i < 4 ? "D-PAD" : "FACE", hotcue_color(i), ACT_HOT1 + i);
        }
    } else if (g_ui.hot_open==3 && layout_single_deck()) {
        int actions[]={ACT_SHIFT_DOWN,ACT_SHIFT_RESET,ACT_SHIFT_UP,ACT_REV_TOGGLE,ACT_SLIP_REV,ACT_JUMP_SMALL,ACT_JUMP_BIG,ACT_QUANTIZE};
        const char *labels[]={"-1","RESET","+1","REV","SLIP","1/2","x2",grid};
        const char *hint[]={"KEY","KEY","KEY","TOGGLE","REV","JUMP","JUMP","GRID"};
        for (int i=0;i<8;i++)
            player_key(i*w/8,bottom,w/8,u,labels[i],hint[i],i==3 && d->reverse?GOOD:i<3?LOOPC:dc,actions[i]);
    } else if (g_ui.hot_open==2 && layout_single_deck()) {
        int actions[]={ACT_LOOP_IN,ACT_LOOP_OUT,ACT_ROLL,ACT_SLIP,ACT_VINYL,ACT_MEM_PREV,ACT_MEM_SAVE,ACT_MEM_NEXT};
        const char *label[]={"IN","OUT","ROLL","SLIP","VINYL","PREV","SAVE","NEXT"};
        for (int i=0;i<8;i++)
            player_key(i*w/8,bottom,w/8,u,label[i],i>=5?"MEMORY":NULL,
                i==3 && d->slip?GOOD:i==4 && d->vinyl?GOOD:i<3?LOOPC:dc,actions[i]);
    } else if (g_ui.hot_open==1) {
        for (int i=0;i<5;i++) {
            int slot = 4*g_ui.bank+i;
            snprintf(b,sizeof b,"%c",'A'+slot);
            int set = d->cues.mask & (1u<<slot);
            player_key(i*w/5,bottom,w/5,u,i==4?"BANK":b,i==4?(g_ui.bank?"E-H":"A-D"):set?"CALL":"STORE",
                       set?dc:LINE,i==4?ACT_BANK:ACT_HOT1+i);
        }
    } else for (int i=0;i<8;i++) {
        int x=w*edge[i]/100;
        player_key(x,bottom,w*edge[i+1]/100-x,u,titles[i],hints[i],i<2?dc:i<5?LOOPC:FAINT,acts[i]);
    }
    int n = g_set.dual || mixer_visible() ? 4 : 3;
    player_key(0,bottom+u,w/n,2*u,"CUE",NULL,CUEC,ACT_A_CUE);
    player_key(w/n,bottom+u,w/n,2*u,d->playing?"PAUSE":"PLAY",NULL,GOOD,ACT_A_PLAY);
    if (layout_single_deck()) {
        player_key(2*w/n,bottom+u,w/n,u,"HOT CUE",NULL,g_ui.hot_open==1?GOOD:LOOPC,OPEN_HOT);
        player_key(2*w/n,bottom+2*u,w/n,u,g_ui.hot_open==2?"PERFORM 1/2":g_ui.hot_open==3?"PERFORM 2/2":"PERFORM",NULL,g_ui.hot_open>=2?GOOD:dc,OPEN_PERFORMANCE);
    } else player_key(2*w/n,bottom+u,w/n,2*u,"HOT CUE",NULL,LOOPC,OPEN_HOT);
    if (n==4) {
        int mx = 3*w/n, mw = w/n;
        if (layout_single_deck()) {
            draw_single_mixer_status(mx, bottom + u, mw, u, status_d, role, status_hpf);
            player_key(mx, bottom + 2*u, mw, u, "MIXER", NULL, dc, ACT_MIXER);
        } else player_key(mx, bottom+u,mw,2*u,"MIXER",NULL,dc,ACT_MIXER);
    }
}

static int touch_bar(void) { return g_touch && !g_set.dual; }
#define TOUCH_BAR_H 60
static void draw_double_deck(void) {
    int dm = layout_double_multiplayer();
    Deck *da = dm ? &remote_decks[0] : &g_eng.deck[0];
    Deck *db = dm ? &remote_decks[1] : &g_eng.deck[1];
    const int hh = HDR_H + 2, wy = hh + 36;
    const int wh = WAVE_H, yp = wy + wh + 2, yb = yp + 28, yo = yb + wh + 4;
    draw_header(da, 0);
    draw_overview(da, hh);
    draw_wave(da, wy, wh);
    draw_phase(yp);
    draw_wave(db, yb, wh);
    draw_overview(db, yo);
    draw_header(db, yo + 34);
    int mix = mixer_visible() ? MIX_H : 0;
    if (mix) draw_mixer(yo + 34 + HDR_H + 4);
    if (touch_bar()) {
        int y = SCREEN_H - TOUCH_BAR_H;
        const char *titles[] = {"CUE A", da->playing ? "PAUSE A" : "PLAY A", "SYNC A",
                                "BROWSE", "SYNC B", db->playing ? "PAUSE B" : "PLAY B", "CUE B"};
        const int actions[] = {ACT_A_CUE, ACT_A_PLAY, ACT_A_SYNC, ACT_BROWSER, ACT_B_SYNC, ACT_B_PLAY, ACT_B_CUE};
        Col accents[] = {CUEC, DECKC[0], da->sync ? GOOD : LINE, TEXT, db->sync ? GOOD : LINE, DECKC[1], CUEC};
        for (int i=0; i<7; i++) {
            int x = SCREEN_W*i/7;
            player_key(x, y, SCREEN_W*(i+1)/7-x, TOUCH_BAR_H, titles[i], NULL, accents[i], actions[i]);
        }
    } else if (g_hints_on) draw_pane_hints(yo + 34 + HDR_H + 4 + mix + 2, 0);
}

void ui_draw(SDL_Renderer *r) {
    if (R != r) { R = r; }
    if (!screen_index) {
        memset(wave_area, 0, sizeof wave_area);
        cross_area = (SDL_Rect){0};
    }
    player_count = 0;
    if (draw_splash()) return;
    double now = now_seconds();
    for (int k = 0; k < 2; k++) {
        if (layout_double_multiplayer()) {
            g_disp[k] = remote_seconds(k);
        } else {
            const Deck *d = &g_eng.deck[k];
            g_disp[k] = d->track ? deck_display_pos(k, now) / d->track->rate : 0;
        }
    }
    g_hints_on = g_set.lay_hints;
    int mix = mixer_visible() ? MIX_H : 0;
    int player = layout_single_deck() || g_set.dual==1;
    int footer = touch_bar() ? TOUCH_BAR_H : g_hints_on ? 46 : 0;
    int height = player ? SCREEN_H - 5*player_unit() - 64 - guide_height() - (g_set.dual ? mix : 0) :
        (SCREEN_H - (HDR_H + 2) - 36 - 2 - 28 - 4 - 34 - (HDR_H + 4) - mix - footer) / 2;
    if (height != g_wave_h || (!layout_single_deck() && !g_wr[1].px)) {
        g_wave_h = height; textures_reset();
    }
    col(BG); SDL_RenderClear(R);
    g_halo = 0;                                     /* backdrop() turns it on for the busy scenes */
    if (!screen_index && g_ui.settings) { draw_settings(); }
    else if (screen_index && g_set.dual==2) {
        if (g_ed.open && !g_ed.remote) draw_editor();
        else {
            g_sh -= mix;
            draw_browser();
            g_sh += mix;
            if (mix) draw_mixer(g_sh-mix);
        }
    }
    else if (!screen_index && g_set.dual!=2 && g_ed.open && !g_ed.remote) { draw_editor(); }
    else if (!screen_index && g_set.dual!=2 && g_ui.browser) { draw_browser(); }
    else if (player) draw_player();
    else draw_double_deck();
    text_flush();                                   /* everything above lies over text */
    draw_rec_badge(player);
    if (g_ui.toast[0] && SDL_GetTicks() < g_ui.toast_until) {
        float w = text_w(F_SEMI, 20, g_ui.toast) + 40;
        int x = (int)((SCREEN_W - w) / 2), y = player ? SCREEN_H/2-25 : HDR_H + 38 + WAVE_H - 10;   /* over the phase row (252 at 720) */
        cola(PANEL, 240); fill(x, y, (int)w, 50);
        col(LINE); frame(x, y, (int)w, 50);
        text_c(F_SEMI, 20, SCREEN_W / 2, y + 12, TEXT, g_ui.toast);
    }
    text_flush();
    if (g_ui.show_pad_debug && g_ui.pad_debug[0]) {
        cola(BG, 220); fill(0, 0, SCREEN_W, 22);
        text(F_SEMI, 15, 6, 2, LOOPC, g_ui.pad_debug);
    }
    text_flush();
}
