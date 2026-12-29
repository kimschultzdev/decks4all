/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Per-chunk valid ranges (od2.h): track_publish / track_run / track_has /
 * track_sample on a sparse chunk table. */
#include "../src/od2.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

/* track_sample() refers to the stems mixer; this test has no stems */
float stems_mix_sample(const Track *t, int64_t f, int ch) { (void)t; (void)f; (void)ch; abort(); }

int main(void) {
    static Track t;                                    /* zeroed: nothing valid */
    assert(MAX_CHUNKS >= 10000);
    assert(!track_has(&t, 0) && track_run(&t, 0, 100) == 0);

    /* chunk 3 holds frames [1000, 5000) of its 65536 */
    int16_t *c = calloc((size_t)CHUNK_FRAMES * 2, sizeof *c);
    for (int i = 0; i < CHUNK_FRAMES; i++) { c[2 * i] = (int16_t)(i & 0x7fff); c[2 * i + 1] = (int16_t)-(i & 0x7fff); }
    t.chunk[3] = c;
    track_publish(&t, 3, 1000, 5000);
    int64_t base = (int64_t)3 << CHUNK_SHIFT;
    assert(!track_has(&t, base + 999));
    assert(track_has(&t, base + 1000) && track_has(&t, base + 4999));
    assert(!track_has(&t, base + 5000));
    assert(track_run(&t, base + 1000, 100000) == 4000);       /* to the end of the valid range */
    assert(track_run(&t, base + 4990, 4) == 4);               /* limited by max */
    assert(track_run(&t, base + 4998, 4) == 2);
    assert(track_run(&t, -5, 4) == 0);
    assert(track_run(&t, (int64_t)MAX_CHUNKS << CHUNK_SHIFT, 4) == 0);   /* past the table */

    /* track_sample reads valid frames and gives silence elsewhere */
    atomic_store(&t.frames_ready, (int64_t)MAX_CHUNKS << CHUNK_SHIFT);   /* addressable, as for a windowed track */
    assert(track_sample(&t, base + 1234, 0) == 1234 / 32768.0f);
    assert(track_sample(&t, base + 1234, 1) == -1234 / 32768.0f);
    assert(track_sample(&t, base + 500, 0) == 0.f);
    assert(track_sample(&t, ((int64_t)7 << CHUNK_SHIFT) + 10, 0) == 0.f);   /* a chunk that is not there */

    /* growing a range (a full track filling its chunk) and retiring it */
    track_publish(&t, 3, 0, 65536);
    assert(track_run(&t, base, 1 << 20) == 65536);
    track_publish(&t, 3, 0, 0);
    assert(!track_has(&t, base + 10));
    free(c);
    printf("track_valid_test: ok\n");
    return 0;
}
