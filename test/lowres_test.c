/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Low-res backup audio (src/lowres.c): size, random access equal to a
 * sequential read, quality of the low band, and time alignment. */
#include "../src/lowres.h"
#include "../src/tmpname.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define RATE 44100
#define SECS 60

int main(int argc, char **argv) {
    const char *file = argc > 1 ? argv[1] : "build/lowres_test.od2l";
    {   /* two writers of the same file never share a temporary file */
        char a[300], b[300];
        tmp_name(file, a, sizeof a); tmp_name(file, b, sizeof b);
        assert(strcmp(a, b) != 0);
        assert(strlen(a) > 4 && !strcmp(a + strlen(a) - 4, ".tmp"));
    }
    int n = RATE * SECS;
    int16_t *pcm = malloc((size_t)n * 2 * sizeof *pcm);
    float *low = malloc((size_t)n * sizeof *low);
    for (int i = 0; i < n; i++) {
        double t = (double)i / RATE;
        double a = 0.4 * sin(2 * M_PI * 440 * t), b = 0.2 * sin(2 * M_PI * 3000 * t);
        pcm[2 * i] = (int16_t)lrint((a + b) * 32767);
        pcm[2 * i + 1] = (int16_t)lrint((a - b) * 32767);
        low[i] = (float)a;                              /* what survives: the mono 440 Hz part */
    }
    /* another writer's temporary file (here: a folder in its way under the
     * old shared name) does not stop this one */
    char shared[300]; snprintf(shared, sizeof shared, "%s.tmp", file);
    remove(file); rmdir(shared);
    assert(mkdir(shared, 0755) == 0);
    LowresEnc *e = lowres_enc_new(RATE);
    for (int i = 0; i < n; i += 4096) lowres_enc_feed(e, pcm + 2 * i, n - i < 4096 ? n - i : 4096);
    int fin = lowres_enc_finish(e, file);
    rmdir(shared);
    if (fin) { fprintf(stderr, "lowres_test: writing blocked by another writer's %s\n", shared); return 1; }

    /* written to the file as it goes (after 10 s in RAM): the same bytes,
     * nothing left behind; dropped half way: no file, no temporary file */
    {
        char sf[300]; snprintf(sf, sizeof sf, "%s.stream", file);
        remove(sf);
        LowresEnc *s = lowres_enc_new(RATE);
        for (int i = 0; i < n; i += 4096) {
            if (i >= 10 * RATE && i < 10 * RATE + 4096) assert(lowres_enc_stream(s, sf) == 0);
            lowres_enc_feed(s, pcm + 2 * i, n - i < 4096 ? n - i : 4096);
        }
        assert(lowres_enc_finish(s, sf) == 0);
        FILE *a = fopen(file, "rb"), *b = fopen(sf, "rb"); assert(a && b);
        int ca, cb; long at = 0;
        do { ca = fgetc(a); cb = fgetc(b); if (ca != cb) { fprintf(stderr, "lowres_test: streamed file differs at byte %ld\n", at); return 1; } at++; } while (ca != EOF);
        fclose(a); fclose(b); remove(sf);
        s = lowres_enc_new(RATE);
        assert(lowres_enc_stream(s, sf) == 0);
        lowres_enc_feed(s, pcm, 4096);
        lowres_enc_free(s);
        char cmd[400]; snprintf(cmd, sizeof cmd, "ls %s* 2>/dev/null | grep -q .", sf);
        if (fopen(sf, "rb") || system(cmd) == 0) { fprintf(stderr, "lowres_test: a dropped stream left a file\n"); return 1; }
    }

    FILE *f = fopen(file, "rb"); assert(f);
    fseek(f, 0, SEEK_END); long size = ftell(f); fclose(f);
    double want = SECS * 11025 / 2.0;
    printf("lowres_test: %ld bytes for %d s (%.0f expected)\n", size, SECS, want);
    assert(fabs(size - want) < want * 0.05 + 4096);

    Lowres *l = lowres_load(file, RATE); assert(l);
    assert(lowres_bytes(l) >= (size_t)(want * 0.95));

    /* sequential read with one cursor */
    float *seq = malloc((size_t)n * sizeof *seq);
    LowresCursor c; lowres_cursor_reset(&c);
    for (int i = 0; i < n; i++) seq[i] = lowres_read(l, &c, i);

    /* random access with a fresh cursor each time gives the same values */
    srand(7);
    for (int k = 0; k < 1000; k++) {
        int64_t i = (int64_t)((double)rand() / RAND_MAX * (n - 1));
        LowresCursor r; lowres_cursor_reset(&r);
        float v = lowres_read(l, &r, i);
        if (v != seq[i]) { fprintf(stderr, "frame %lld: random %f, sequential %f\n", (long long)i, v, seq[i]); return 1; }
    }
    /* a cursor that jumped to the first sample of a block, then asked for the
     * sample just before it (in the previous block) */
    for (int k = 1; k < 20; k++) {
        /* the output frame that lands exactly on block k's first sample (no fraction) */
        int64_t first = (int64_t)k * 1024 * RATE / 11025;
        assert((first * 11025) % RATE == 0 && (first * 11025) / RATE == (int64_t)k * 1024);
        LowresCursor j; lowres_cursor_reset(&j);
        (void)lowres_read(l, &j, first);
        int64_t before = first - 1;
        while ((before * 11025) / RATE >= (int64_t)k * 1024) before--;
        if (lowres_read(l, &j, before) != seq[before]) { fprintf(stderr, "block %d: sample before the block start wrong\n", k); return 1; }
    }
    /* backwards and jumping reads with one cursor too */
    for (int64_t i = n - 1; i > n - 5000; i -= 7) assert(lowres_read(l, &c, i) == seq[i]);

    /* alignment: cross-correlation with the 440 Hz part peaks at lag 0 (+-2) */
    int best_lag = 0; double best = -1e300;
    for (int lag = -20; lag <= 20; lag++) {
        double s = 0;
        for (int i = RATE; i < 2 * RATE; i++) s += seq[i] * low[i + lag];
        if (s > best) { best = s; best_lag = lag; }
    }
    printf("lowres_test: alignment lag %d\n", best_lag);
    assert(abs(best_lag) <= 2);

    /* quality: the 440 Hz part comes through (3 kHz is cancelled in mono) */
    double sig = 0, err = 0;
    for (int i = RATE; i < SECS * RATE - RATE; i++) { sig += low[i] * low[i]; double d = seq[i] - low[i]; err += d * d; }
    double snr = 10 * log10(sig / err);
    printf("lowres_test: SNR %.1f dB\n", snr);
    assert(snr > 20.0);

    /* past the end reads silence */
    LowresCursor z; lowres_cursor_reset(&z);
    assert(lowres_read(l, &z, (int64_t)n + 100000) == 0.f);
    lowres_free(l);
    free(pcm); free(low); free(seq);
    remove(file);
    printf("lowres_test: ok\n");
    return 0;
}
