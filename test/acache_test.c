/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Audio cache budget and region planning (src/acache.c), with the numbers
 * of the design (docs/superpowers/specs/2026-12-16-long-tracks-audio-cache-design.md). */
#include "../src/acache.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#define R 44100
#define MB (1000LL * 1000LL)

static int covered(const AcacheRegion *r, int n, int64_t f) {
    for (int i = 0; i < n; i++) if (f >= r[i].from && f < r[i].to) return 1;
    return 0;
}

int main(void) {
    /* sizes */
    assert(llabs(acache_pcm_bytes(15 * 60, R) - 158760000LL) < 1000);        /* 15 min ~ 159 MB */
    assert(llabs(acache_pcm_bytes(10, R) - 1764000LL) < 1000);               /* +-5 s point ~ 1.7 MB */

    AcacheSettings s = { 5, 15 * 60, ACACHE_LOWRES_DISC };
    /* the design's example: window 15:00 + 10 points +-5 s + 15 MB file + 2 h low-res, two decks = 462 MB */
    AcacheBytes d = acache_need(&s, R, 10, 15 * MB, 2 * 3600, 1);
    long long two = 2 * d.total;
    printf("acache_test: two decks %.1f MB (window %.1f, points %.1f, file %.1f, low-res %.1f per deck)\n",
           two / 1e6, d.window / 1e6, d.points / 1e6, d.files / 1e6, d.lowres / 1e6);
    assert(llabs(two - 462 * MB) < 5 * MB);
    assert(d.total == d.window + d.points + d.files + d.lowres);
    AcacheBytes nolr = acache_need(&s, R, 10, 15 * MB, 2 * 3600, 0);
    assert(nolr.lowres == 0);

    /* largest window: 15 s steps, at least 2:00, grows with memory, shrinks with held decks' other needs */
    AcacheBytes deck[2] = { d, d };
    int w690 = acache_max_window_s(690, 0, deck, R);
    printf("acache_test: largest window with 690 MB free: %d:%02d\n", w690 / 60, w690 % 60);
    assert(w690 % 15 == 0 && w690 >= 120);
    assert(acache_max_window_s(900, 0, deck, R) > w690);
    assert(acache_max_window_s(690, 300 * MB, deck, R) > w690);              /* memory decks4all already holds counts */
    assert(acache_max_window_s(100, 0, deck, R) == 120);                     /* never below the minimum */
    /* window + rest fits: 2 * (window + points + file + low-res) + reserve <= available + held */
    long long need = 2 * (acache_pcm_bytes(w690, R) + d.points + d.files + d.lowres) + ACACHE_RESERVE_MB * 1048576LL;
    assert(need <= 690LL * 1048576LL);
    assert(need + 2 * acache_pcm_bytes(15, R) > 690LL * 1048576LL);          /* and one more step would not */

    /* full or windowed */
    assert(acache_is_full_track(6 * 60, 900, 0, 1) == 1);
    assert(acache_is_full_track(128 * 60, 900, 0, 1) == 0);
    assert(acache_is_full_track(128 * 60, 900, 1, 1) == 1);                  /* stems: full */
    assert(acache_is_full_track(128 * 60, 900, 0, 0) == 1);                  /* not seekable: full */

    /* file budget, with the window set: with 2:00 windows a 2 h 320 kbps MP3
     * (288 MB) does not fit in 690 MB, a 128 kbps one (123 MB) does; with
     * 15:00 windows the 128 kbps one plays from the disk too, so lowering the
     * window keeps a file in RAM */
    AcacheSettings small = s; small.window_s = 120;
    long long fb = acache_file_budget(690, 0, &small, R);
    printf("acache_test: file budget per deck %.1f MB (2:00 window)\n", fb / 1e6);
    assert(fb > 123 * MB && fb < 288 * MB);
    AcacheSettings w15 = s; w15.window_s = 900;
    long long fb15 = acache_file_budget(690, 0, &w15, R);
    printf("acache_test: file budget per deck %.1f MB (15:00 window)\n", fb15 / 1e6);
    assert(fb15 < 123 * MB && fb15 < fb);

    /* trimming */
    int out = 0;
    int playing[2] = { 1, 1 };
    AcacheBytes dd[2] = { d, d };
    assert(acache_trim(&s, 2000, 0, R, dd, playing, &out) == 0 && out == s.window_s);   /* plenty: untouched */
    assert(acache_trim(&s, 500, 0, R, dd, playing, &out) == 1 && out < s.window_s && out % 15 == 0 && out >= 120);
    assert(dd[0].points == d.points && dd[1].points == d.points);           /* playing decks keep their jump points */
    AcacheBytes no[2] = { d, d };
    assert(acache_trim(&s, 300, 0, R, no, playing, &out) == 2 && out == 120);   /* not even the minimum fits */
    assert(no[0].points == d.points && no[1].points == d.points);           /* playing decks keep their jump points */
    int idle[2] = { 0, 1 };
    AcacheBytes tight[2] = { d, d };
    int r = acache_trim(&s, 120, 0, R, tight, idle, &out);
    assert(out == 120);
    assert(tight[1].points == d.points);                                     /* the playing deck keeps them */
    assert(r == 1 || r == 2);

    /* one long track: the memory is not split between two decks */
    AcacheBytes one[2] = { d, d }; one[1].window = one[1].points = one[1].files = one[1].lowres = one[1].total = 0;
    AcacheBytes both[2] = { d, d };
    int w1 = 0, w2 = 0;
    AcacheSettings big = s; big.window_s = 3600;                             /* a setting that does not cap it */
    acache_trim(&big, 500, 0, R, one, playing, &w1);
    acache_trim(&big, 500, 0, R, both, playing, &w2);
    printf("acache_test: 500 MB, one long track: %d s, two: %d s\n", w1, w2);
    assert(w1 >= 1.8 * w2);                                                 /* all the room for the one deck */

    /* regions */
    AcacheRegion reg[64];
    int64_t len = (int64_t)7200 * R, ph = (int64_t)3000 * R;
    int64_t pts[3] = { (int64_t)100 * R, (int64_t)6000 * R, -1 };
    int n = acache_regions(ph, -1, pts, 3, 0, 0, &s, R, len, reg, 64);
    int64_t W = (int64_t)s.window_s * R;
    assert(covered(reg, n, ph - W / 3 + 1) && !covered(reg, n, ph - W / 3 - R));     /* 1/3 behind */
    assert(covered(reg, n, ph + 2 * W / 3 - 1) && !covered(reg, n, ph + 2 * W / 3 + R)); /* 2/3 ahead */
    assert(covered(reg, n, pts[0] - 5 * R + 1) && covered(reg, n, pts[0] + 5 * R - 1) && !covered(reg, n, pts[0] + 6 * R));
    assert(covered(reg, n, pts[1]));
    for (int i = 0; i < n; i++) assert(reg[i].from >= 0 && reg[i].to <= len && reg[i].from < reg[i].to);
    /* clipping at the start and the end */
    n = acache_regions(R, -1, NULL, 0, 0, 0, &s, R, len, reg, 64);
    for (int i = 0; i < n; i++) assert(reg[i].from >= 0);
    n = acache_regions(len - R, -1, NULL, 0, 0, 0, &s, R, len, reg, 64);
    for (int i = 0; i < n; i++) assert(reg[i].to <= len);
    /* a loop longer than the window keeps only its ends; a short one is whole */
    int64_t li = (int64_t)500 * R, lo = li + 2 * W;
    n = acache_regions(ph, -1, NULL, 0, li, lo, &s, R, len, reg, 64);
    assert(covered(reg, n, li) && covered(reg, n, lo - 1) && !covered(reg, n, li + W));
    lo = li + 30 * R;
    n = acache_regions(ph, -1, NULL, 0, li, lo, &s, R, len, reg, 64);
    assert(covered(reg, n, li + 15 * R));
    /* slip position */
    n = acache_regions(ph, (int64_t)5000 * R, NULL, 0, 0, 0, &s, R, len, reg, 64);
    assert(covered(reg, n, (int64_t)5000 * R + 4 * R));

    /* eviction: never a covered chunk, never the playhead's, furthest first */
    enum { NC = 8000 };
    static int16_t dummy;
    static const int16_t *ch[NC];
    for (int i = 0; i < NC; i++) ch[i] = &dummy;                             /* all resident */
    n = acache_regions(ph, -1, pts, 3, 0, 0, &s, R, len, reg, 64);
    static int ev[NC];
    int ne = acache_evict_order((const int16_t *const *)ch, (int)(len >> 16) + 1, reg, n, ph, ev);
    assert(ne > 0);
    for (int i = 0; i < ne; i++) {
        int64_t a = (int64_t)ev[i] << 16, b = a + 65536;
        for (int k = 0; k < n; k++) assert(!(a < reg[k].to && b > reg[k].from));
        assert(ev[i] != (int)(ph >> 16));
        if (i) assert(llabs(((int64_t)ev[i - 1] << 16) - ph) >= llabs(((int64_t)ev[i] << 16) - ph));
    }
    /* jump delay to an uncached point (Settings > Audio cache info rows) */
    SdResult sd = { 1, 38.0, 2.1, 46.0 };
    double ram = acache_jump_delay_ms(0, 0, &sd, 512, R, 1.0);
    double dt = acache_jump_delay_ms(1, 0, &sd, 512, R, 1.0), dw = acache_jump_delay_ms(1, 1, &sd, 512, R, 1.0);
    printf("acache_test: jump delay RAM %.1f ms, disc %.1f ms typical, %.1f ms worst\n", ram, dt, dw);
    assert(ram > 12.1 && ram < 13.1);                                        /* one block + decode */
    assert(dt > ram + 2.1 + 1.2 && dt < ram + 2.1 + 2.2);                    /* + seek + 64 KB at 38 MB/s */
    assert(dw > ram + 46 + 1.2 && dw < ram + 46 + 2.2);
    assert(!acache_jump_warn(dt) && acache_jump_warn(120.0));                 /* > 100 ms: suggest low-res audio */
    printf("acache_test: ok\n");
    return 0;
}
