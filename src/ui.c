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
#include "../third_party/stb_truetype.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

UiState g_ui;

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
static const Skin SKINS[NSKINS] = {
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
};
#undef C
const char *SKIN_NAMES[NSKINS] = { "CLASSIC", "NEON", "DAYLIGHT", "CANDY", "RETRO", "BOOTH", "SAKURA", "SKY GLASS", "DESKTOP 95" };
static Col BG, PANEL, LINE, TEXT, DIM, FAINT, DECKC[2], W_LOW, W_MID, W_HIGH, CUEC, LOOPC, BARC, GOOD, MTC, SELC, HPFC;
static int STYLE;
static int g_skin = -1, g_skin_gen;

void ui_apply_skin(int k) {
    if (k < 0 || k >= NSKINS) k = 0;
    if (k == g_skin) return;
    const Skin *s = &SKINS[k];
    BG = s->bg; PANEL = s->panel; LINE = s->line; TEXT = s->text; DIM = s->dim; FAINT = s->faint;
    DECKC[0] = s->deck[0]; DECKC[1] = s->deck[1]; W_LOW = s->wlow; W_MID = s->wmid; W_HIGH = s->whigh;
    CUEC = s->cue; LOOPC = s->loop; BARC = s->bar; GOOD = s->good; MTC = s->mt; SELC = s->sel; HPFC = s->hpf;
    STYLE = s->style;
    g_skin = k; g_skin_gen++;
}
static double g_disp[2];               /* smoothed display position, seconds */
static inline Uint32 argb(Col c) { return 0xFF000000u | (Uint32)c.r << 16 | (Uint32)c.g << 8 | c.b; }

static SDL_Renderer *R;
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
    Col top = mixc(base, WHITE_, 0.55f), bot = base;
    grad(x, y, w, h, top, bot);
    Col s0 = { 255, 255, 255, 120 }, s1 = { 255, 255, 255, 25 };
    grad(x, y, w, h / 2, s0, s1);                                   /* the shine */
    cola(WHITE_, 200); fill(x, y, w, 1);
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
/* a whole-screen background */
static void backdrop(void) {
    if (STYLE == STYLE_GLOSS) {
        Col top = mixc(BG, BLACK_, 0.18f), bot = mixc(BG, WHITE_, 0.55f);
        grad(0, 0, SCREEN_W, SCREEN_H, top, bot);
        /* a few soft bubbles, fixed places */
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
static SDL_Texture *g_atlas;

/* layout sizes that follow the screen (set in ui_init) */
#define RING_MAX 4096           /* wide layouts: 2 x width + 3 columns at +100 % */
static int g_ring = 2048, g_wave_h = 150, g_edwave_h = 270, g_dw = 228;
#define RING      g_ring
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
    g_ring = SCREEN_W * 2 + 3 <= 2048 ? 2048 : RING_MAX;
    g_wave_h = (SCREEN_H - 420) / 2;
    g_edwave_h = 270 + (SCREEN_H - 720);
    g_dw = (SCREEN_W - 36) / 3;
    if (g_ui.zoom <= 0) g_ui.zoom = 6.f;
    if (g_skin < 0) ui_apply_skin(0);
    textures_reset();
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
static float text(int font, int px, float x, float y, Col c, const char *s) {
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

typedef struct {
    Track *t; int cols; int len_key;
    uint8_t ov[OVMAX][NBANDS];
    int ov_w;
} Overview;
static Overview g_ov[3];

static void overview_update(int k, Track *t, double len) {
    Overview *o = &g_ov[k];
    int cols = t ? atomic_load_explicit(&t->wave_cols, memory_order_acquire) : 0;
    int key = (int)(len * 4);
    if (o->t == t && o->cols == cols && o->len_key == key) return;
    o->t = t; o->cols = cols; o->len_key = key; o->ov_w = OVW;
    memset(o->ov, 0, sizeof o->ov);
    if (!t || cols == 0 || len <= 0) return;
    double cps = WAVE_CPS, per = len * cps / o->ov_w;
    for (int x = 0; x < o->ov_w; x++) {
        int c0 = (int)(x * per), c1 = (int)((x + 1) * per);
        if (c1 <= c0) c1 = c0 + 1;
        for (int c = c0; c < c1 && c < cols; c++)
            for (int b = 0; b < NBANDS; b++)
                if (t->wave[c * NBANDS + b] > o->ov[x][b]) o->ov[x][b] = t->wave[c * NBANDS + b];
    }
}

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
    int      h;
    int64_t tag[RING_MAX];
    int     comp[RING_MAX];      /* wave columns available when computed */
    uint8_t dirty[RING_MAX];
    const Track *t; float zoom; int gen;
} WaveRing;
static WaveRing g_wr[3];         /* deck A, deck B, grid editor */

typedef struct {
    SDL_Texture *tex;
    Uint32 px[32 * OVMAX];
    const Track *t; int cols, key, gen; Uint32 at;
} OvTex;
static OvTex g_ovt[3];

static void textures_reset(void) {
    for (int k = 0; k < 3; k++) {
        WaveRing *w = &g_wr[k];
        if (w->tex) SDL_DestroyTexture(w->tex);
        if (g_ovt[k].tex) SDL_DestroyTexture(g_ovt[k].tex);
        w->h = k == 2 ? ED_WAVE_H : WAVE_H;
        if (!w->px) w->px = calloc((size_t)w->h * RING, sizeof(Uint32));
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
static void ring_draw(WaveRing *w, const Track *t, double pos, float zoom, double speed, int y0) {
    const int cx = SCREEN_W / 2, h = w->h, half = h / 2 - 2;
    double spp = zoom / SCREEN_W, pps = SCREEN_W / zoom;
    int cols = atomic_load_explicit(&((Track *)t)->wave_cols, memory_order_acquire);
    float gain = t->wave_gain;
    if (w->t != t || w->zoom != zoom || w->gen != g_skin_gen) {
        for (int s = 0; s < RING; s++) w->tag[s] = INT64_MIN;
        w->t = t; w->zoom = zoom; w->gen = g_skin_gen;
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
        uint8_t m[NBANDS] = { 0, 0, 0 };
        for (int c = c0 < 0 ? 0 : c0; c < c1 && c < cols; c++)
            for (int b = 0; b < NBANDS; b++) if (t->wave[c * NBANDS + b] > m[b]) m[b] = t->wave[c * NBANDS + b];
        wave_column(w->px + s, RING, h, h / 2, half, m, gain);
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
    surface(0, y0, SCREEN_W, 74);
    /* badge */
    col(dc); fill(8, y0 + 12, 46, 46);
    char L[2] = { (char)('A' + d->id), 0 };
    text_c(F_BOLD, 30, 31, y0 + 17, BG, L);

    char b[64];
    if (!t) {
        text(F_SEMI, 24, 64, y0 + 8, FAINT, "No track");
        text(F_SEMI, 17, 64, y0 + 38, FAINT, "START to browse");
        return;
    }
    text_fit(F_SEMI, 24, 64, y0 + 4, SCREEN_W - 370, TEXT, t->title[0] ? t->title : "Untitled");
    text_fit(F_SEMI, 17, 64, y0 + 32, SCREEN_W - 370, DIM, t->artist[0] ? t->artist : "");

    /* pills */
    float px = 64; float py = y0 + 54;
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
    if (d->loop_on) {
        if (d->loop_beats < 1) snprintf(b, sizeof b, "LOOP 1/%g", 1 / d->loop_beats);
        else snprintf(b, sizeof b, "LOOP %g", d->loop_beats);
        px += pill(px, py, b, LOOPC, BG);
    }
    { char kb[48]; key_label(t->key, t->key_det, kb, sizeof kb); if (kb[0]) px += pill(px, py, kb, LINE, TEXT); }
    if (st == 0) px += pill(px, py, "LOADING", LINE, DIM);
    else if (an == 0) px += pill(px, py, "ANALYSING", LINE, DIM);
    else if (an < 0) px += pill(px, py, "NO GRID", LINE, DIM);
    if (st < 0) px += pill(px, py, "LOAD FAILED", MTC, TEXT);

    /* time */
    double len = deck_length(d), pos = g_disp[d->id];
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
    int changed = ot->t != t || ot->gen != g_skin_gen || ot->cols != cols || ot->key != key;
    if (changed && (ot->t != t || ot->gen != g_skin_gen || now - ot->at > 200)) {
        overview_update(slot, (Track *)t, len);
        Overview *o = &g_ov[slot];
        for (int x = 0; x < OVW; x++) wave_column(ot->px + x, OVW, h, half, half - 1, o->ov[x], t->wave_gain);
        if (ot->tex) SDL_UpdateTexture(ot->tex, NULL, ot->px, OVW * 4);
        ot->t = t; ot->gen = g_skin_gen; ot->cols = cols; ot->key = key; ot->at = now;
    }
    SDL_Rect dst = { x0, y0, OVW, h };
    if (ot->tex) SDL_RenderCopy(R, ot->tex, NULL, &dst);
    return len;
}

static void draw_overview(const Deck *d, int y0) {
    const int x0 = 8, h = 32;
    const Track *t = d->track;
    double len = overview_strip(d->id, t, deck_length(d), y0);
    if (len <= 0) return;
    Overview *o = &g_ov[d->id]; o->ov_w = OVW;
    double pos = g_disp[d->id];
    int play_x = (int)(pos / len * o->ov_w);
    /* played part dimmed */
    cola(BG, 150); fill(x0, y0, play_x, h);
    /* minute ticks */
    cola(FAINT, 200);
    for (int m = 1; m * 60 < len; m++) { int x = x0 + (int)(m * 60 / len * o->ov_w); vline(x, y0 + h - 4, y0 + h - 1); }
    /* loop, cue, playhead */
    if (d->loop_on) {
        int a = x0 + (int)(d->loop_start / t->rate / len * o->ov_w), b = x0 + (int)(d->loop_end / t->rate / len * o->ov_w);
        cola(LOOPC, 90); fill(a, y0, b - a + 1, h);
    }
    int cx = x0 + (int)(d->cue / t->rate / len * o->ov_w);
    tri(cx - 4, y0, cx + 4, y0, cx, y0 + 6, CUEC);
    col(TEXT); fill(x0 + play_x - 1, y0, 2, h);
}

static void draw_wave(const Deck *d, int y0, int h) {
    const int cx = SCREEN_W / 2, cy = y0 + h / 2;
    const Track *t = d->track;
    if (!t) { col(BG); fill(0, y0, SCREEN_W, h); col(LINE); SDL_RenderDrawLine(R, 0, cy, SCREEN_W, cy); }
    Col dc = DECKC[d->id];
    char L[2] = { (char)('A' + d->id), 0 };
    if (!t) { text(F_BOLD, 20, 8, y0 + 4, FAINT, L); return; }

    double pos = g_disp[d->id];
    double speed = deck_view_speed(d);
    double spp = g_ui.zoom / SCREEN_W * speed;         /* source seconds per screen pixel */
    double pps = SCREEN_W / g_ui.zoom / speed;         /* screen pixels per source second */
    ring_draw(&g_wr[d->id], t, pos, g_ui.zoom, speed, y0);

    /* beat grid */
    if (deck_has_grid(d)) {
        double per = 60.0 / t->bpm, fb = t->first_beat;
        double tl = pos - cx * spp, tr = pos + (SCREEN_W - cx) * spp;
        long k0 = (long)ceil((tl - fb) / per), k1 = (long)floor((tr - fb) / per);
        for (long k = k0; k <= k1; k++) {
            double bt = fb + k * per;
            if (bt < 0) continue;
            float x = (float)(cx + (bt - pos) * pps);
            int bar = (k % 4 + 4) % 4 == 0;
            if (bar) {
                col(BARC);
                SDL_FRect m1 = { x - 1, (float)y0, 2, 7 }, m2 = { x - 1, (float)(y0 + h - 7), 2, 7 };
                SDL_RenderFillRectF(R, &m1); SDL_RenderFillRectF(R, &m2);
                cola(BARC, 110); SDL_FRect l = { x - 0.5f, (float)(y0 + 7), 1, (float)(h - 14) }; SDL_RenderFillRectF(R, &l);
            } else { cola(TEXT, 70); SDL_FRect l = { x - 0.5f, (float)y0, 1, (float)h }; SDL_RenderFillRectF(R, &l); }
        }
    }
    /* loop region */
    if (d->loop_on) {
        int a = cx + (int)lround((d->loop_start / t->rate - pos) * pps);
        int b = cx + (int)lround((d->loop_end / t->rate - pos) * pps);
        cola(LOOPC, 55); fill(a, y0, b - a, h);
        col(LOOPC); fill(a - 1, y0, 2, h); fill(b - 1, y0, 2, h);
    }
    /* cue */
    int qx = cx + (int)lround((d->cue / t->rate - pos) * pps);
    if (qx > -8 && qx < SCREEN_W + 8) {
        col(CUEC); vline(qx, y0, y0 + h);
        tri(qx - 6, y0, qx + 6, y0, qx, y0 + 9, CUEC);
    }
    /* playhead */
    col(TEXT); fill(cx - 1, y0, 2, h);
    tri(cx - 7, y0, cx + 7, y0, cx, y0 + 8, dc);
    tri(cx - 7, y0 + h, cx + 7, y0 + h, cx, y0 + h - 8, dc);
    /* deck letter */
    col(dc); fill(0, y0, 4, h);
    text(F_BOLD, 20, 10, y0 + 4, dc, L);
    if (!d->playing && d->cue_preview == 0 && d->track) {
        float a = fabsf(d->jog);
        if (a > 0.1f) text(F_SEMI, 13, 10, y0 + h - 20, DIM, a > 0.7f ? "SEARCH >>" : "SCRUB");
    }
}

static void draw_phase(int y0) {
    const int h = 26;
    surface(0, y0, SCREEN_W, h);
    for (int k = 0; k < 2; k++) {
        const Deck *d = &g_eng.deck[k];
        int x0 = k == 0 ? 10 : SCREEN_W - 10 - 4 * 40;
        int lit = -1;
        if (deck_has_grid(d)) {
            double ph = deck_beat_phase(d);
            lit = ((int)floor(ph) % 4 + 4) % 4;
        }
        for (int i = 0; i < 4; i++) {
            Col c = i == lit ? (i == 0 ? BARC : DECKC[k]) : LINE;
            if (i == lit && !d->playing) c.a = 140;
            col(c); fill(x0 + i * 40, y0 + 7, 36, 12);
        }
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
        float dv = fx_division(a);
        snprintf(b, n, "%s 1/%d", FX_SHORT[t], (int)lroundf(1.f / dv));
    } else snprintf(b, n, "%s %d%%", FX_SHORT[t], (int)lroundf(a * 100));
    return 1;
}

/* "UP HPF  DN LPF" at rest; the live effect(s) and depth while in use --
 * both when the up and down effects are on together (one of them locked) */
static int fx_label(char *b, size_t n, int k, const float *amt) {
    int up = g_eng.fx_type[k][0], dn = g_eng.fx_type[k][1];
    int on0 = amt[0] >= 0.05f, on1 = amt[1] >= 0.05f;
    if (!on0 && !on1) { snprintf(b, n, "UP %s  DN %s", FX_SHORT[up], FX_SHORT[dn]); return 0; }
    char b0[40] = "", b1[40] = "";
    int l0 = on0 ? fx_one(b0, sizeof b0, up, amt[0]) : 0, l1 = on1 ? fx_one(b1, sizeof b1, dn, amt[1]) : 0;
    if (on0 && on1) snprintf(b, n, "%s + %s", b0, b1); else snprintf(b, n, "%s", on0 ? b0 : b1);
    return l0 || l1;
}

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
    text_c(F_BOLD, 13, x + w / 2.f, y + h + 1, kill ? BARC : DIM, lab);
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
    text_c(F_BOLD, 13, x + w / 2.f, y + h + 1, knob ? c : DIM, "GAIN");
}

static void draw_mixer(int y0) {
    const int h = 116;
    surface(0, y0, SCREEN_W, h);
    col(LINE); SDL_RenderDrawLine(R, 0, y0, SCREEN_W, y0);
    char b[48];
    for (int k = 0; k < 2; k++) {
        const Deck *d = &g_eng.deck[k];
        Col dc = DECKC[k];
        int left = k == 0;
        /* from the screen edge inwards: VOL, level meter, GAIN, HI MID LOW, labels */
        const int o_fx = 12, o_vx = 32, o_gn = 48, o_eq = 74, o_lab = 140;
        int fx = left ? o_fx : SCREEN_W - o_fx - 14;
        int vx = left ? o_vx : SCREEN_W - o_vx - 6;
        int ty = y0 + 8, th = 82;
        col(BG); fill(fx, ty, 14, th); col(LINE); frame(fx, ty, 14, th);
        int fh = (int)(d->volume * (th - 4));
        col(dc); fill(fx + 2, ty + th - 2 - fh, 10, fh);
        text_c(F_BOLD, 13, fx + 7.f, ty + th + 1, DIM, "VOL");
        {
            int gx = left ? o_gn : SCREEN_W - o_gn - 12;
            gain_bar(gx, ty, 12, th, d->gain_ui, d->ag_ui, g_eng.ag_on && d->track && atomic_load(&d->track->loud_ok) == 1, d->trim_db, dc);
        }
        static const char *BL[3] = { "HI", "MID", "LOW" };
        for (int bnd = 0; bnd < 3; bnd++) {                 /* same HI-MID-LOW order on both sides */
            int slot = left ? bnd : 2 - bnd;
            int ex = left ? o_eq + slot * 22 : SCREEN_W - o_eq - slot * 22 - 12;
            eq_bar(ex, ty, 12, th, d->eq[bnd], d->eq_kill[bnd], dc, BL[bnd]);
        }
        /* vu, decays in the UI */
        float v = g_ui.vu[k];
        float db = v > 1e-5f ? 20 * log10f(v) : -60;
        float lvl = (db + 48) / 48; if (lvl < 0) lvl = 0; if (lvl > 1) lvl = 1;
        col(BG); fill(vx, ty, 6, th);
        int segs = 16;
        for (int s = 0; s < segs; s++) {
            float on = (float)(s + 1) / segs <= lvl;
            Col c = s >= segs - 2 ? BARC : s >= segs - 5 ? LOOPC : GOOD;
            cola(c, on ? 255 : 40);
            fill(vx, ty + th - (s + 1) * (th / segs), 6, th / segs - 1);
        }
        /* labels */
        int lx = left ? o_lab : SCREEN_W - o_lab;
        snprintf(b, sizeof b, "CH %c  %d%%", 'A' + k, (int)lroundf(d->volume * 100));
        if (left) text(F_SEMI, 15, lx, ty, dc, b); else text_r(F_SEMI, 15, lx, ty, dc, b);
        int live = fx_label(b, sizeof b, k, d->fx_amt);
        Col fc = live ? TEXT : FAINT;
        if (d->hpf_lock) {
            char hb[24]; snprintf(hb, sizeof hb, "  +HPF %d", (int)g_eng.hpf_hz);
            if (d->fx_amt[0] < 0.05f && d->fx_amt[1] < 0.05f) snprintf(b, sizeof b, "HPF LOCK %d", (int)g_eng.hpf_hz);
            else strncat(b, hb, sizeof b - strlen(b) - 1);
            fc = HPFC;
        }
        if (left) text(F_SEMI, 15, lx, ty + 22, fc, b); else text_r(F_SEMI, 15, lx, ty + 22, fc, b);
        snprintf(b, sizeof b, "LOOP %s%g", d->loop_beats < 1 ? "1/" : "", d->loop_beats < 1 ? 1 / d->loop_beats : d->loop_beats);
        if (left) text(F_SEMI, 15, lx, ty + 44, d->loop_on ? LOOPC : FAINT, b); else text_r(F_SEMI, 15, lx, ty + 44, d->loop_on ? LOOPC : FAINT, b);
        snprintf(b, sizeof b, "KEY LOCK %s", d->keylock ? "ON" : "OFF");
        if (left) text(F_SEMI, 15, lx, ty + 66, d->keylock ? MTC : FAINT, b); else text_r(F_SEMI, 15, lx, ty + 66, d->keylock ? MTC : FAINT, b);
    }
    /* crossfader */
    int xw = SCREEN_W - 500, xx = (SCREEN_W - xw) / 2, xy = y0 + 64;
    snprintf(b, sizeof b, "CROSSFADER \xC2\xB7 %s", XCURVE_NAMES[g_eng.xcurve]);
    text_c(F_SEMI, 13, SCREEN_W / 2, y0 + 8, FAINT, b);
    snprintf(b, sizeof b, "QUANTIZE %s", g_eng.quantize ? "ON" : "OFF");
    text_c(F_SEMI, 13, SCREEN_W / 2, y0 + 26, g_eng.quantize ? DIM : FAINT, b);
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
        text_c(F_SEMI, 13, SCREEN_W / 2, y0 + 84, fabsf(g_eng.master_db) >= 0.5f ? TEXT : FAINT, b);
    }
    /* load / diagnostics */
    if (g_set.show_stats) {
        snprintf(b, sizeof b, "DSP %d%%  %d Hz  %.0f fps", (int)(g_eng.cb_load * 100), g_eng.rate, g_ui.fps);
        text_c(F_SEMI, 13, SCREEN_W / 2, y0 + h - 15, FAINT, b);
    }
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

static void deck_hints(int layer, char *l1, char *l2, size_t n) {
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
    if (!g_ui.kb_hints) snprintf(g, sizeof g, layer ? "sticks L/R tempo  U/D volume" : "sticks L/R jog  U/D FX  (+SELECT: backspin / FX lock)");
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
    snprintf(l2, n, "%s%s", layer ? (g_ui.kb_hints ? "SHIFT+  " : "SEL+  ") : "", g);
    if (layer) { char t[640]; snprintf(t, sizeof t, "%s%s", g_ui.kb_hints ? "SHIFT+  " : "SEL+  ", l1); snprintf(l1, n, "%s", t); }
}

static void draw_hints(int y0) {
    if (STYLE == STYLE_FLAT) { col(BG); fill(0, y0, SCREEN_W, SCREEN_H - y0); }
    else surface(0, y0, SCREEN_W, SCREEN_H - y0);                 /* glass / a taskbar */
    col(LINE); SDL_RenderDrawLine(R, 0, y0, SCREEN_W, y0);
    /* The two lines only change with the screen, the SELECT layer, the input
     * device or the mapping: build and measure them only then. */
    int screen = g_ed.open && !g_ui.settings ? 1 : g_ui.settings ? 2 + g_ui.sub : g_ui.browser ? 7 : 8;
    uint32_t key = 2166136261u;
    int parts[4] = { screen, g_ui.select_held, g_ui.kb_hints, SCREEN_W };
    for (int i = 0; i < 4; i++) { key ^= (uint32_t)parts[i]; key *= 16777619u; }
    if (screen == 8) for (int i = 0; i < 2 * B_COUNT; i++) { key ^= (uint32_t)g_pad_map[i / B_COUNT][i % B_COUNT]; key *= 16777619u; }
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
    } else if (g_ui.settings && g_ui.sub == 1) {
        t1 = "@UP / @DOWN choose    @A assign a pad button    @X MIDI learn    @Y clear";
        t2 = "@L1 / @R1 page    @B back (saves)    @SELECT + @START quit";
    } else if (g_ui.settings && g_ui.sub == 3) {
        t1 = "@UP / @DOWN scroll";
        t2 = "@B back    @SELECT + @START quit";
    } else if (g_ui.settings && (g_ui.sub == 2 || g_ui.sub == 4)) {
        t1 = "@UP / @DOWN choose    @LEFT / @RIGHT change (applies at once)";
        t2 = "@B back (saves)    @SELECT + @START quit";
    } else if (g_ui.settings) {
        t1 = "@DPAD @UP / @DOWN choose    @LEFT / @RIGHT change (applies live)";
        t2 = "@B or @R2 back to BROWSE (saves)    @SELECT + @START quit";
    } else if (g_ui.browser) {
        t1 = "@DPAD[ / L-STICK] select    @LEFT / @RIGHT folder up / open    @L1 / @R1 page    @Y / @B load A / B";
        t2 = "@X / @A play A / B    @L2 GRID EDITOR    @R2 SETTINGS    @SEL+@UP/@DOWN sort    @START close";
    } else {
        deck_hints(g_ui.select_held ? 1 : 0, l1, l2, sizeof l1);
        t1 = t2 = NULL;
    }
    if (t1) { hint_expand(t1, l1, sizeof l1); hint_expand(t2, l2, sizeof l2); }
    cfs = text_w(F_SEMI, 15, l1) > SCREEN_W - 8 || text_w(F_SEMI, 15, l2) > SCREEN_W - 8 ? 13 : 15;
    cw[0] = text_w(F_SEMI, cfs, l1); cw[1] = text_w(F_SEMI, cfs, l2);
    ckey = key; cvalid = 1;
    }
    int fs = cfs;
    Col c = g_ui.select_held ? LOOPC : DIM;
    for (int k = 0; k < 2; k++) {
        const char *l = k ? l2 : l1; float y = y0 + (k ? 23 : 4);
        float w = cw[k];
        if (w <= SCREEN_W - 8) text_c(F_SEMI, fs, SCREEN_W / 2, y, c, l);
        else text_fit(F_SEMI, fs, 4, y, SCREEN_W - 8, c, l);   /* very long custom mapping: cut */
    }
}

/* ---- browser ----------------------------------------------------------- */

static void draw_browser(void) {
    backdrop();
    surface(0, 0, SCREEN_W, 50);
    text(F_BOLD, 24, 14, 10, TEXT, "BROWSE");
    char b[256];
    int pending = 0;
    for (int i = 0; i < g_lib.n; i++) if (g_lib.e[i].kind == LIB_TRACK && (g_lib.e[i].state == 0 || g_lib.e[i].state == 2)) pending++;
    char nd[40] = "";
    if (g_lib.ndirs) snprintf(nd, sizeof nd, "%d folder%s \xC2\xB7 ", g_lib.ndirs, g_lib.ndirs == 1 ? "" : "s");
    if (pending && !atomic_load(&g_lib.done)) snprintf(b, sizeof b, "%s%d tracks \xC2\xB7 analysing %d", nd, g_lib.ntracks, pending);
    else snprintf(b, sizeof b, "%s%d tracks", nd, g_lib.ntracks);
    text_r(F_SEMI, 17, SCREEN_W - 14, 8, DIM, b);
    snprintf(b, sizeof b, "SORT  %s", SORT_NAMES[g_set.sort]);
    float sw = text_w(F_BOLD, 13, b);
    text_r(F_BOLD, 13, SCREEN_W - 14, 30, g_set.sort ? DIM : FAINT, b);
    text_fit(F_SEMI, 13, 120, 30, SCREEN_W - 150 - (int)sw, FAINT, g_lib.root[0] ? g_lib.root : "all drives");

    if (g_lib.n == 0) {
        text_c(F_SEMI, 20, SCREEN_W / 2, SCREEN_H / 2 - 80, TEXT, "No music found");
        snprintf(b, sizeof b, "Copy MP3, FLAC or WAV files into %s", g_lib.root[0] ? g_lib.root : "a folder");
        text_c(F_SEMI, 15, SCREEN_W / 2, SCREEN_H / 2 - 46, DIM, b);
        draw_hints(SCREEN_H - 44);
        return;
    }
    const int row_h = 50, top = 54, rows = (SCREEN_H - 44 - top) / row_h;
    if (g_ui.sel < 0) g_ui.sel = 0;
    if (g_ui.sel >= g_lib.n) g_ui.sel = g_lib.n - 1;
    if (g_ui.sel < g_ui.scroll) g_ui.scroll = g_ui.sel;
    if (g_ui.sel >= g_ui.scroll + rows) g_ui.scroll = g_ui.sel - rows + 1;
    for (int r = 0; r < rows; r++) {
        int i = g_ui.scroll + r;
        if (i >= g_lib.n) break;
        LibEntry *e = &g_lib.e[i];
        int y = top + r * row_h;
        if (i == g_ui.sel) { selbar(0, y, SCREEN_W - 8, row_h - 2); col(TEXT); fill(0, y, 4, row_h - 2); }
        else { col(PANEL); fill(0, y + row_h - 2, SCREEN_W - 8, 1); }
        if (e->kind != LIB_TRACK) {                      /* the parent folder, or a sub-folder */
            col(i == g_ui.sel ? TEXT : DIM);
            if (e->kind == LIB_UP) {                     /* an arrow pointing up */
                for (int k = 0; k < 11; k++) fill(33 - k, y + 12 + k, 2 * k + 1, 1);
                fill(29, y + 23, 9, 12);
            } else {                                     /* a folder */
                fill(20, y + 15, 12, 4); fill(20, y + 18, 28, 17);
                col(i == g_ui.sel ? SELC : BG); fill(22, y + 21, 24, 12);
            }
            text_fit(F_SEMI, 20, 62, y + 4, SCREEN_W - 90, TEXT, e->title);
            if (e->artist[0]) text_fit(F_SEMI, 15, 62, y + 28, SCREEN_W - 90, DIM, e->artist);
            continue;
        }
        /* played this set: a tick and its place in the set, the title dimmed */
        int played = library_played(e->path), loaded = 0;
        for (int k = 0; k < 2; k++) if (g_eng.deck[k].track && !strcmp(g_eng.deck[k].track->path, e->path)) loaded = 1;
        if (played && !loaded) {
            col(GOOD);
            for (int k = 0; k < 4; k++) fill(16 + k, y + 16 + k, 3, 3);        /* the short stroke */
            for (int k = 0; k < 9; k++) fill(20 + k, y + 19 - k, 3, 3);        /* the long stroke */
            snprintf(b, sizeof b, "#%d", played);
            text_c(F_BOLD, 13, 27, y + 27, GOOD, b);
        }
        /* loaded markers */
        for (int k = 0; k < 2; k++) {
            const Deck *d = &g_eng.deck[k];
            if (d->track && !strcmp(d->track->path, e->path)) {
                int bx = 10 + k * 24;
                col(DECKC[k]); fill(bx, y + 13, 20, 22);
                char L[2] = { (char)('A' + k), 0 };
                text_c(F_BOLD, 17, bx + 10, y + 14, BG, L);
            }
        }
        text_fit(F_SEMI, 20, 62, y + 4, SCREEN_W - 200, played && i != g_ui.sel ? DIM : TEXT, e->title);
        text_fit(F_SEMI, 15, 62, y + 28, SCREEN_W - 200, played && i != g_ui.sel ? FAINT : DIM, e->artist);
        if (e->state == 1) { snprintf(b, sizeof b, "%.2f", e->bpm); text_r(F_BOLD, 24, SCREEN_W - 20, y + 4, TEXT, b); }
        else if (e->state == 0 || e->state == 2) text_r(F_SEMI, 17, SCREEN_W - 20, y + 8, FAINT, "\xE2\x80\xA6");
        else text_r(F_SEMI, 15, SCREEN_W - 20, y + 8, FAINT, "no tempo");
        if (e->duration > 0) {
            snprintf(b, sizeof b, "%d:%02d", (int)(e->duration / 60), (int)e->duration % 60);
            text_r(F_SEMI, 15, SCREEN_W - 20, y + 30, DIM, b);
        }
        char kb[48]; key_label(e->key, e->key_det, kb, sizeof kb);
        if (kb[0]) text_r(F_SEMI, 15, SCREEN_W - 74, y + 30, DIM, kb);
        if (e->user_grid) { float gx = SCREEN_W - 122 - (kb[0] ? text_w(F_SEMI, 15, kb) + 8 : 0); text_r(F_BOLD, 13, gx, y + 31, HPFC, "GRID"); }
    }
    /* scrollbar */
    if (g_lib.n > rows) {
        int th = SCREEN_H - 44 - top, bh = th * rows / g_lib.n; if (bh < 20) bh = 20;
        int by = top + (th - bh) * g_ui.scroll / (g_lib.n - rows);
        col(LINE); fill(SCREEN_W - 6, top, 4, th);
        col(DIM); fill(SCREEN_W - 6, by, 4, bh);
    }
    draw_hints(SCREEN_H - 44);
}

/* ---- grid editor ------------------------------------------------------- */

/* three small fixed windows across the track (20 / 50 / 80 %): if the BPM is
 * right, the grid lines sit on the hits in all three */
#define DW g_dw                 /* 228 at 720 */
#define DWMAX 640
#define DH 120
#define DSPAN 1.5                 /* seconds across a window */
typedef struct { SDL_Texture *tex; Uint32 px[DWMAX * DH]; const Track *t; int gen, cols; double c; } DriftTex;
static DriftTex g_dt[3];

/* Window centres: near 20 / 50 / 80 % of the track, moved (within 20 s) to
 * the stretch with the strongest kick attacks, so a breakdown never fills a
 * window. Low-band rises are summed from the cached waveform columns. */
static struct { const Track *t; int cols; double len; double c[3]; } g_dc;
static void drift_centres(const Track *t, double len) {
    int cols = atomic_load_explicit(&((Track *)t)->wave_cols, memory_order_acquire);
    if (g_dc.t == t && g_dc.cols == cols && fabs(g_dc.len - len) < 0.5) return;
    g_dc.t = t; g_dc.cols = cols; g_dc.len = len;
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
    if (w->t != t || w->gen != g_skin_gen || fabs(w->c - c) > 0.01 || (w->cols != cols && cols < (c + DSPAN) * WAVE_CPS + 2)) {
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
        w->t = t; w->gen = g_skin_gen; w->c = c; w->cols = cols;
    }
    SDL_Rect dst = { x0, y0, DW, DH };
    if (w->tex) SDL_RenderCopy(R, w->tex, NULL, &dst);
    if (atomic_load(&((Track *)t)->analysed) == 1 && t->bpm > 0) {
        double per = 60.0 / t->bpm, fb = t->first_beat;
        long k0 = (long)ceil((c - DSPAN / 2 - fb) / per), k1 = (long)floor((c + DSPAN / 2 - fb) / per);
        for (long k = k0; k <= k1; k++) {
            float x = (float)(x0 + DW / 2 + (fb + k * per - c) * DW / DSPAN);
            int bar = (k % 4 + 4) % 4 == 0;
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
    if (atomic_load(&t->wave_cols) > 0) ring_draw(&g_wr[2], t, pos, g_ed.zoom, 1.0, wy);
    else { surface(0, wy, SCREEN_W, wh); text_c(F_SEMI, 17, cx, wy + wh / 2 - 10, DIM, "Loading..."); }
    double pps = SCREEN_W / g_ed.zoom;
    if (grid) {
        double per = 60.0 / t->bpm, fb = t->first_beat;
        long k0 = (long)ceil((pos - cx / pps - fb) / per), k1 = (long)floor((pos + (SCREEN_W - cx) / pps - fb) / per);
        for (long k = k0; k <= k1; k++) {
            double bt = fb + k * per;
            if (bt < 0) continue;
            float x = (float)(cx + (bt - pos) * pps);
            int bi = (int)((k % 4 + 4) % 4);
            if (bi == 0) {
                col(BARC); SDL_FRect l = { x - 1, (float)wy, 2, (float)wh }; SDL_RenderFillRectF(R, &l);
                snprintf(b, sizeof b, "%ld", k / 4 + 1);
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
    double l2 = overview_strip(2, t, len, 392 + dy);
    if (len > 2) drift_centres(t, len);
    if (l2 > 0) {
        int px = 8 + (int)(pos / l2 * OVW);
        cola(BG, 150); fill(8, 392 + dy, px - 8, 32);
        for (int i = 0; i < 3; i++) { int x = 8 + (int)(g_dc.c[i] / l2 * OVW); col(LOOPC); fill(x - 1, 392 + dy + 24, 3, 8); }
        col(TEXT); fill(px - 1, 392 + dy, 2, 32);
    }

    text(F_SEMI, 13, 8, 432 + dy, FAINT, "DRIFT CHECK -- early, middle and late in the track: the lines should sit on the kicks in all three");
    if (len > 2) for (int i = 0; i < 3; i++) drift_window(i, t, len, 8 + i * (DW + 10), 472 + dy);

    /* tips */
    const char *tip = !grid ? (an == 0 ? "Analysing the track... the grid appears when it is done."
                                       : "No tempo found. Put the playhead on a kick and press Y, then set the BPM with UP / DOWN.")
                            : "Playhead on a kick + Y   \xC2\xB7   on a bar start + A   \xC2\xB7   UP / DOWN until all three line up";
    text_c(F_SEMI, 15, SCREEN_W / 2, 612 + dy, DIM, tip);
    snprintf(b, sizeof b, "Saved by itself for this track only. Other tracks are not touched.");
    text_c(F_SEMI, 13, SCREEN_W / 2, 640 + dy, FAINT, b);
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
    text(F_SEMI, 13, 22, 50, FAINT, "DECK SCREEN ACTION");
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
        else if (mapping_pad_of(a, &l, &bt)) snprintf(pb, sizeof pb, "%s%s", l ? "SELECT + " : "", BNAME[bt]);
        else snprintf(pb, sizeof pb, "--");
        text_r(F_BOLD, 17, SCREEN_W - 200, ty, action_continuous(a) ? FAINT : sel ? DECKC[dk >= 0 ? dk : 0] : TEXT, pb);
        midi_bind_text(&g_midi_map[a], mb, sizeof mb);
        text_r(F_SEMI, 15, SCREEN_W - 20, ty + 1, g_midi_map[a].type ? TEXT : FAINT, mb);
    }
    scrollbar(top, rows, row_h, NACT, g_ui.sub_scroll);
    snprintf(b, sizeof b, "%d / %d   \xC2\xB7   saved to data/mapping.conf   \xC2\xB7   SELECT + START always quits", g_ui.sub_sel + 1, NACT);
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
            snprintf(b, sizeof b, "hold SELECT for the SELECT layer   \xC2\xB7   %d s", left);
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
    for (int i = 0; i < NGAINROWS; i++) {
        int y = top + i * row_h, sel = i == g_ui.sub_sel;
        if (sel) { selbar(0, y, SCREEN_W, row_h - 2); col(TEXT); fill(0, y, 4, row_h - 2); }
        else { col(PANEL); fill(0, y + row_h - 2, SCREEN_W, 1); }
        if (i == 7) { col(LINE); fill(0, y - 1, SCREEN_W, 2); }           /* deck rows | master rows */
        int ty = y + (row_h - 2 - fs - 4) / 2;
        text(F_SEMI, fs, 22, ty, sel ? TEXT : DIM, gain_row_name(i));
        gain_row_value(i, b, sizeof b);
        float vx = SCREEN_W - 50, mw = SCREEN_W - 50 - 330;
        float w = text_w(F_BOLD, fs - 2, b); if (w > mw) w = mw;
        text_fit(F_BOLD, fs - 2, (int)(vx - w), ty + 2, (int)mw, sel ? DECKC[0] : TEXT, b);
        if (sel) { text(F_BOLD, fs, (int)(vx - w) - 22, ty, DIM, "<"); text(F_BOLD, fs, (int)vx + 14, ty, DIM, ">"); }
    }
    int y = top + NGAINROWS * row_h + 6;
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

static void draw_audio(void) {
    char b[300];
    backdrop();
    surface(0, 0, SCREEN_W, 50);
    text(F_BOLD, 24, 14, 10, TEXT, "AUDIO ROUTING & HEADPHONE CUE");
    /* rows shrink on short screens so the status panel (~100 px) still fits */
    const int top = 56, avail = (SCREEN_H - 44 - 8 - 100 - top) / NAUDIO, row_h = avail < 50 ? (avail < 36 ? 36 : avail) : 50;
    for (int i = 0; i < NAUDIO; i++) {
        int y = top + i * row_h, sel = i == g_ui.sub_sel;
        if (sel) { selbar(0, y, SCREEN_W, row_h - 3); col(TEXT); fill(0, y, 4, row_h - 3); }
        else { col(PANEL); fill(0, y + row_h - 3, SCREEN_W, 1); }
        if (i == 3 || i == 4) { col(DECKC[i - 3]); fill(10, y + 10, 4, row_h - 23); }
        int ty = y + (row_h - 3 - 24) / 2;
        text(F_SEMI, 20, 22, ty, sel ? TEXT : DIM, audio_row_name(i));
        audio_row_value(i, b, sizeof b);
        float vx = SCREEN_W - 50;
        text_fit(F_BOLD, 17, vx - text_w(F_BOLD, 17, b) < 300 ? 300 : vx - text_w(F_BOLD, 17, b), ty + 2, vx - 300, sel ? DECKC[0] : TEXT, b);
        if (sel) { text(F_BOLD, 20, 278, ty, DIM, "<"); text(F_BOLD, 20, vx + 14, ty, DIM, ">"); }
    }
    /* what is actually open, and what the mode means */
    int y = top + NAUDIO * row_h + 8;
    surface(8, y, SCREEN_W - 16, SCREEN_H - 44 - y - 8);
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
        else if (g_eng.out_mode == OUT_TWO) snprintf(b, sizeof b, "Headphones on %s  \xC2\xB7  hearing %s", g_eng.cue_name[0] ? g_eng.cue_name : "system default", hear);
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
    "Ldr_mp3, dr_flac, dr_wav  (dr_libs)",
    "DDavid Reid  \xC2\xB7  public domain (Unlicense) or MIT-0",
    "DMP3, FLAC, WAV and AIFF decoding",
    "Lstb_truetype",
    "DSean Barrett  \xC2\xB7  public domain or MIT",
    "DFont rendering",
    "Lstb_image_write",
    "DSean Barrett  \xC2\xB7  public domain or MIT",
    "DScreenshots in the offline test mode",
    "H",
    "HFONT",
    "LBarlow Condensed",
    "DJeremy Tribby  \xC2\xB7  SIL Open Font License 1.1",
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

static void draw_settings(void) {
    if (g_ui.sub == 1) { draw_mapping(); return; }
    if (g_ui.sub == 2) { draw_audio(); return; }
    if (g_ui.sub == 4) { draw_gain(); return; }
    if (g_ui.sub == 3) { draw_credits(); return; }
    backdrop();
    surface(0, 0, SCREEN_W, 50);
    text(F_BOLD, 24, 14, 10, TEXT, "SETTINGS");
    text_r(F_SEMI, 15, SCREEN_W - 14, 16, DIM, "decks4all " OD2_VERSION);
    /* A scrolling list: the visible row count comes from the screen height,
     * so other resolutions only change how many rows show at once. */
    const int top = 56, row_h = 52, hint_y = SCREEN_H - 44, bottom = hint_y - 22;
    int rows = (bottom - top) / row_h; if (rows < 1) rows = 1; if (rows > NSETTINGS) rows = NSETTINGS;
    if (g_ui.set_sel < g_ui.set_scroll) g_ui.set_scroll = g_ui.set_sel;
    if (g_ui.set_sel >= g_ui.set_scroll + rows) g_ui.set_scroll = g_ui.set_sel - rows + 1;
    if (g_ui.set_scroll > NSETTINGS - rows) g_ui.set_scroll = NSETTINGS - rows;
    if (g_ui.set_scroll < 0) g_ui.set_scroll = 0;
    char b[64];
    for (int r = 0; r < rows; r++) {
        int i = g_ui.set_scroll + r;
        int y = top + r * row_h, sel = i == g_ui.set_sel;
        if (sel) { selbar(0, y, SCREEN_W, row_h - 3); col(TEXT); fill(0, y, 4, row_h - 3); }
        else { col(PANEL); fill(0, y + row_h - 3, SCREEN_W, 1); }
        int fxrow = i >= 10 && i <= 13;
        if (fxrow) {                                    /* FX rows: deck colour tab */
            col(DECKC[(i - 10) / 2]); fill(10, y + 10, 4, row_h - 23);
        }
        int ty = y + (row_h - 3 - 24) / 2;
        text(F_SEMI, 20, 22, ty, sel ? TEXT : DIM, settings_name(i));
        settings_value(i, b, sizeof b);
        float vw = text_w(F_BOLD, 20, b);
        Col vc = sel ? DECKC[fxrow ? (i - 10) / 2 : 0] : TEXT;
        int vx = SCREEN_W - 50;
        text_r(F_BOLD, 20, vx, ty, vc, b);
        if (sel) { text(F_BOLD, 20, vx - vw - 26, ty, DIM, "<"); text(F_BOLD, 20, vx + 14, ty, DIM, ">"); }
        if (i == 0) {                                   /* skin swatches */
            const Skin *s = &SKINS[g_set.skin];
            Col sw[5] = { s->deck[0], s->deck[1], s->wlow, s->wmid, s->whigh };
            for (int k = 0; k < 5; k++) { col(sw[k]); fill(300 + k * 22, y + 14, 18, 18); col(LINE); frame(300 + k * 22, y + 14, 18, 18); }
        }
        if (i == 9) draw_curve(300, y + 5, 110, row_h - 12, g_set.xcurve);
        if (i == SET_MAPPING || i == SET_AUDIO || i == SET_CREDITS || i == SET_GAIN) { col(LINE); fill(10, y + 10, 4, row_h - 23); }
    }
    /* scrollbar + position */
    if (NSETTINGS > rows) {
        int th = rows * row_h - 3, bh = th * rows / NSETTINGS;
        int by = top + (th - bh) * g_ui.set_scroll / (NSETTINGS - rows);
        col(LINE); fill(SCREEN_W - 6, top, 4, th);
        col(DIM); fill(SCREEN_W - 6, by, 4, bh);
    }
    snprintf(b, sizeof b, "%d / %d   \xC2\xB7   saved to data/settings.conf", g_ui.set_sel + 1, NSETTINGS);
    text_c(F_SEMI, 13, SCREEN_W / 2, bottom + 3, FAINT, b);
    draw_hints(hint_y);
}

/* ---- frame --------------------------------------------------------------- */

void ui_draw(SDL_Renderer *r) {
    if (R != r) { R = r; }
    double now = now_seconds();
    for (int k = 0; k < 2; k++) {
        const Deck *d = &g_eng.deck[k];
        g_disp[k] = d->track ? deck_display_pos(k, now) / d->track->rate : 0;
    }
    col(BG); SDL_RenderClear(R);
    if (g_ui.settings) { draw_settings(); }
    else if (g_ed.open) { draw_editor(); }
    else if (g_ui.browser) { draw_browser(); }
    else {
        /* rows top to bottom; the two waveforms share the spare height
         * (at 720: 0, 76, 112, 264, 292, 446, 480, 558, 676) */
        const int wh = WAVE_H, yp = 112 + wh + 2, yb = yp + 28, yo = yb + wh + 4;
        draw_header(&g_eng.deck[0], 0);
        draw_overview(&g_eng.deck[0], 76);
        draw_wave(&g_eng.deck[0], 112, wh);
        draw_phase(yp);
        draw_wave(&g_eng.deck[1], yb, wh);
        draw_overview(&g_eng.deck[1], yo);
        draw_header(&g_eng.deck[1], yo + 34);
        draw_mixer(yo + 112);
        draw_hints(yo + 230);
    }
    text_flush();                                   /* everything above lies over text */
    if (g_ui.toast[0] && SDL_GetTicks() < g_ui.toast_until) {
        float w = text_w(F_SEMI, 20, g_ui.toast) + 40;
        int x = (int)((SCREEN_W - w) / 2), y = 112 + WAVE_H - 10;   /* over the phase row (252 at 720) */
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
