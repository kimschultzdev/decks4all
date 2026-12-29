/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Computing time of src/convolve.c, for the handheld (make convolve-bench-arm).
 *
 *   convolve_bench convolvers impulse_frames seconds [pollute]
 *
 * Noise goes through the convolvers in blocks of 512 frames, as fast as the
 * machine can; the time all of them take for one block is given in % of the
 * 11.61 ms that block lasts. Half of the time (at most 20 s in all) is measured
 * steady, half with one convolver changing its impulse all the time.
 *
 * Alone, the convolution has the cache to itself. In the app the decks use it
 * too: with `pollute`, N KB of other memory are read and written between the
 * blocks, not counted in the time (1024 stands for two decks). No SDL. */
#include "../src/convolve.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define BLOCK   512
#define MAXCONV 4
#define NOISE   64                        /* blocks of noise, used in turn */
#define BLOCK_S (BLOCK / 44100.0)
#define MAXKB   65536

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + 1e-9 * t.tv_nsec;
}
static float rnd(void) {                  /* -1 .. 1 */
    static unsigned s = 1;
    s ^= s << 13; s ^= s >> 17; s ^= s << 5;
    return (float)s / 2147483648.f - 1.f;
}
static CvKernel *impulse(int frames) {
    float *l = malloc((size_t)frames * sizeof *l), *r = malloc((size_t)frames * sizeof *r);
    CvKernel *k = NULL;
    if (l && r) {
        for (int i = 0; i < frames; i++) { l[i] = rnd() / 100; r[i] = rnd() / 100; }
        k = cv_kernel(l, r, frames);
    }
    free(l); free(r);
    return k;
}

static void evict(unsigned char *m, size_t bytes) {   /* one touch per cache line */
    for (size_t i = 0; i < bytes; i += 64) m[i]++;
    __asm__ volatile("" : : "r"(m) : "memory");
}

int main(int argc, char **argv) {
    int args = argc == 4 || argc == 5;
    int n = args ? atoi(argv[1]) : 0, frames = args ? atoi(argv[2]) : 0;
    double seconds = args ? atof(argv[3]) : 0;
    int kb = argc == 5 ? atoi(argv[4]) : 0;
    if (n < 1 || n > MAXCONV || frames < 1 || frames > 10 * 44100 || !(seconds > 0) || kb < 0 || kb > MAXKB) {
        fprintf(stderr, "usage: %s convolvers(1..%d) impulse_frames seconds [pollute_KB]\n", argv[0], MAXCONV);
        return 1;
    }
    if (seconds > 20) seconds = 20;

    static float noise[NOISE][BLOCK], out[2 * BLOCK];
    for (int i = 0; i < NOISE; i++) for (int j = 0; j < BLOCK; j++) noise[i][j] = rnd() / 2;
    Conv *c[MAXCONV];
    CvKernel *k[MAXCONV], *other = impulse(frames);
    for (int i = 0; i < n; i++) {
        c[i] = conv_new(frames); k[i] = impulse(frames);
        if (!c[i] || !k[i] || !other) { fputs("no memory\n", stderr); return 1; }
    }

    size_t bytes = (size_t)kb * 1024;
    unsigned char *other_mem = calloc(bytes + 1, 1);
    if (!other_mem) { fputs("no memory\n", stderr); return 1; }

    int b = 0;                            /* fill the histories before timing */
    for (; b < frames / BLOCK + 2; b++)
        for (int i = 0; i < n; i++) conv_run(c[i], k[i], NULL, noise[b % NOISE], out, BLOCK);

    printf("%d convolver%s, %d frames, %d KB of other memory between blocks; time per block in %% of %.2f ms\n",
           n, n > 1 ? "s" : "", frames, kb, 1000 * BLOCK_S);
    CvKernel *from = k[0], *to = other;
    for (int fading = 0; fading < 2; fading++) {
        double sum = 0, worst = 0, start = now(), end = start;
        long blocks = 0;
        while (end - start < seconds / 2) {
            evict(other_mem, bytes);
            double t0 = now();
            for (int i = 0; i < n; i++) {
                const CvKernel *a = i ? k[i] : from, *next = !i && fading ? to : NULL;
                if (conv_run(c[i], a, next, noise[(b + i) % NOISE], out, BLOCK)) {
                    CvKernel *x = from; from = to; to = x;   /* and straight back */
                }
            }
            end = now();
            double t = end - t0;
            sum += t; if (t > worst) worst = t;
            blocks++; b++;
        }
        printf("  %-12s average %6.2f %%   worst %6.2f %%   (%ld blocks)\n", fading ? "cross-fading" : "steady",
               100 * sum / blocks / BLOCK_S, 100 * worst / BLOCK_S, blocks);
    }

    for (int i = 0; i < n; i++) { conv_free(c[i]); cv_kernel_free(i ? k[i] : from); }
    cv_kernel_free(to);
    free(other_mem);
    return 0;
}
