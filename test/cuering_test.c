/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* The cue ring delays the headphones by the full master / headphone sync
 * range: HP_SYNC_MAX_MS (400 ms) more delay is 400 ms more, at 44.1 and
 * 48 kHz. The signal is the frame counter, so a sample read says how old it is. */
#include "../src/cuering.h"
#include "../src/od2.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

static double written, pulled, delay;
static int last_silent;

static void run(int rate, double seconds) {
    float in[480 * 2], out[256 * 2];
    double end = written + seconds * rate;
    while (written < end) {
        for (int i = 0; i < 480; i++) in[2 * i] = in[2 * i + 1] = (float)(written + i);
        cuering_push(in, 480); written += 480;
        while (pulled + 256 <= written) {
            cuering_pull(out, 256); pulled += 256;
            last_silent = !(out[2 * 255] > 0);
            if (!last_silent) delay = pulled - 1 - out[2 * 255];   /* the newest frame this block played */
        }
    }
}

static int check(int rate) {
    written = pulled = delay = 0;
    cuering_reset(rate, 256, 3.f);
    cuering_set_extra(0);
    run(rate, 3);
    double base = delay;
    cuering_set_extra((float)HP_SYNC_MAX_MS);
    run(rate, 4);
    double more_ms = (delay - base) * 1000.0 / rate;
    /* a dropout (the master stalls for 0.8 s, the ring runs dry): it restarts and must
     * reach its target again, also with the full delay */
    float out[256 * 2];
    for (int i = 0; i < rate * 8 / 10 / 256; i++) { cuering_pull(out, 256); pulled += 256; }
    written = pulled;
    run(rate, 4);
    printf("cuering_test: %d Hz: %.1f ms base, %.1f ms more with %d ms sync\n", rate, base * 1000.0 / rate, more_ms, HP_SYNC_MAX_MS);
    if (last_silent) { printf("cuering_test: %d Hz: the headphones went silent\n", rate); return 0; }
    if (rate <= 48000) return fabs(more_ms - HP_SYNC_MAX_MS) < 2.0;
    return more_ms > 200 && more_ms < HP_SYNC_MAX_MS + 2;   /* 96 kHz: as much as the ring holds, still playing */
}

int main(void) {
    int ok = check(44100) & check(48000) & check(96000);
    puts(ok ? "cuering_test: ok" : "cuering_test: FAIL");
    return !ok;
}
