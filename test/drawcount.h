/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Draw-call and overdraw counter for the UI (a developer tool, never in a
 * release build).
 *
 * Why: on the handheld the GPU (Mali-G31 class) is the bottleneck, and what
 * it pays for is pixels filled -- every pixel drawn twice costs twice. A
 * desktop profiler can't show that, so this counts it: each SDL draw call
 * in ui.c goes through a counter that adds up the screen area it covers.
 *
 * Use:  make drawcount   (builds build/decks4all.drawcount)
 *       then a test run with   OD2_SCRIPT="...,2:shot=x.png,3:bench=100"
 *       logs "drawcount: per frame ..." -- calls and screens of pixels.
 * 1.0 screens = every pixel painted once. Lower is better; compare before
 * and after a change on the same screen.
 *
 * How it works: this header is force-included (-include) into ui.c after
 * SDL.h, and turns the draw functions into macros that call dc_*() below
 * (defined once, in main.c, when OD2_DRAWCOUNT is set). */
#ifndef OD2_DRAWCOUNT_H
#define OD2_DRAWCOUNT_H
#include <SDL.h>

typedef struct {
    long calls, fills, blends, copies, geoms;
    double px_fill, px_blend, px_copy, px_geom;    /* pixels covered */
} DrawCount;
extern DrawCount g_drawcount;

static inline double dc_area(SDL_Renderer *r, double x, double y, double w, double h) {
    int sw = 0, sh = 0; SDL_RenderGetLogicalSize(r, &sw, &sh);
    if (sw <= 0) SDL_GetRendererOutputSize(r, &sw, &sh);
    double x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y, x1 = x + w > sw ? sw : x + w, y1 = y + h > sh ? sh : y + h;
    return x1 > x0 && y1 > y0 ? (x1 - x0) * (y1 - y0) : 0;
}
static inline void dc_rect(SDL_Renderer *r, double x, double y, double w, double h) {
    Uint8 cr, cg, cb, ca; SDL_GetRenderDrawColor(r, &cr, &cg, &cb, &ca);
    double a = dc_area(r, x, y, w, h);
    g_drawcount.calls++;
    if (ca < 255) { g_drawcount.blends++; g_drawcount.px_blend += a; } else { g_drawcount.fills++; g_drawcount.px_fill += a; }
}
static inline int dc_fill(SDL_Renderer *r, const SDL_Rect *q) {
    if (q) dc_rect(r, q->x, q->y, q->w, q->h); else dc_rect(r, 0, 0, 1e6, 1e6);
    return SDL_RenderFillRect(r, q);
}
static inline int dc_fillf(SDL_Renderer *r, const SDL_FRect *q) {
    if (q) dc_rect(r, q->x, q->y, q->w, q->h); else dc_rect(r, 0, 0, 1e6, 1e6);
    return SDL_RenderFillRectF(r, q);
}
static inline int dc_copy(SDL_Renderer *r, SDL_Texture *t, const SDL_Rect *s, const SDL_Rect *d) {
    g_drawcount.calls++; g_drawcount.copies++;
    g_drawcount.px_copy += d ? dc_area(r, d->x, d->y, d->w, d->h) : dc_area(r, 0, 0, 1e6, 1e6);
    return SDL_RenderCopy(r, t, s, d);
}
static inline int dc_copyf(SDL_Renderer *r, SDL_Texture *t, const SDL_Rect *s, const SDL_FRect *d) {
    g_drawcount.calls++; g_drawcount.copies++;
    g_drawcount.px_copy += d ? dc_area(r, d->x, d->y, d->w, d->h) : dc_area(r, 0, 0, 1e6, 1e6);
    return SDL_RenderCopyF(r, t, s, d);
}
static inline int dc_geom(SDL_Renderer *r, SDL_Texture *t, const SDL_Vertex *v, int nv, const int *idx, int ni) {
    /* area of the triangles (shoelace), so a text batch or a pill counts what it covers */
    double a = 0; int n = idx ? ni : nv;
    for (int i = 0; i + 2 < n; i += 3) {
        const SDL_Vertex *p = &v[idx ? idx[i] : i], *q = &v[idx ? idx[i + 1] : i + 1], *s = &v[idx ? idx[i + 2] : i + 2];
        double t2 = (q->position.x - p->position.x) * (s->position.y - p->position.y) - (s->position.x - p->position.x) * (q->position.y - p->position.y);
        a += (t2 < 0 ? -t2 : t2) / 2;
    }
    g_drawcount.calls++; g_drawcount.geoms++; g_drawcount.px_geom += a;
    return SDL_RenderGeometry(r, t, v, nv, idx, ni);
}
#define SDL_RenderFillRect(r, q)          dc_fill(r, q)
#define SDL_RenderFillRectF(r, q)         dc_fillf(r, q)
#define SDL_RenderCopy(r, t, s, d)        dc_copy(r, t, s, d)
#define SDL_RenderCopyF(r, t, s, d)       dc_copyf(r, t, s, d)
#define SDL_RenderGeometry(r, t, v, nv, i, ni) dc_geom(r, t, v, nv, i, ni)
#endif
