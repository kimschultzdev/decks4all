/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* decoder_seek() against a linear decode, for every file given:
 *   seek_test OUT_RATE FILE...
 * For every chunk start (k << 16) and 40 random targets, a decoder opened
 * from memory seeks there and reads 8192 frames. They must sit at the same
 * sample position as the linear decode (cross-correlation peak at lag 0)
 * and differ from it by less than -90 dBFS. MP3 is also checked with a
 * seek table saved to a file and loaded into a fresh decoder. */
#include "../src/od2.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <unistd.h>

#define SPAN 8192

static double secs(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec + ts.tv_nsec * 1e-9; }

static int16_t *read_all(Decoder *d, int64_t *frames) {
    size_t cap = 1 << 20, n = 0;
    int16_t *b = malloc(cap * 2 * sizeof *b);
    for (;;) {
        if (n + 4096 > cap) { cap *= 2; b = realloc(b, cap * 2 * sizeof *b); }
        int got = decoder_read(d, b + n * 2, 4096);
        if (got <= 0) break;
        n += (size_t)got;
    }
    *frames = (int64_t)n;
    return b;
}

static int read_span(Decoder *d, int16_t *out, int want) {
    int n = 0;
    while (n < want) {
        int got = decoder_read(d, out + n * 2, want - n > 4096 ? 4096 : want - n);
        if (got <= 0) break;
        n += got;
    }
    return n;
}

/* lag (-64..64) where the mono cross-correlation of a against b peaks */
static int lag_of_max_xcorr(const int16_t *a, const int16_t *b, int n) {
    double best = -1e300; int bl = 0;
    for (int lag = -64; lag <= 64; lag++) {
        double s = 0;
        for (int i = 64; i < n - 64; i++) s += (double)(a[2 * i] + a[2 * i + 1]) * (b[2 * (i + lag)] + b[2 * (i + lag) + 1]);
        if (s > best) { best = s; bl = lag; }
    }
    return bl;
}

static double max_abs_diff_db(const int16_t *a, const int16_t *b, int n) {
    int m = 0;
    for (int i = 0; i < 2 * n; i++) { int d = abs(a[i] - b[i]); if (d > m) m = d; }
    return m ? 20.0 * log10(m / 32768.0) : -200.0;
}

static unsigned char *slurp(const char *path, size_t *size) {
    FILE *f = fopen(path, "rb"); assert(f);
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *b = malloc((size_t)n); assert(fread(b, 1, (size_t)n, f) == (size_t)n);
    fclose(f); *size = (size_t)n;
    return b;
}

static void check(Decoder *s, const int16_t *lin, int64_t total, const char *name, int64_t target, int16_t *buf) {
    assert(decoder_seek(s, target) == 0);
    int n = read_span(s, buf, SPAN);
    int want = total - target < SPAN ? (int)(total - target) : SPAN;
    if (n != want) { fprintf(stderr, "%s: at %lld read %d, want %d\n", name, (long long)target, n, want); exit(1); }
    if (n < 256) return;
    int lag = lag_of_max_xcorr(buf, lin + 2 * target, n);
    double db = max_abs_diff_db(buf, lin + 2 * target, n);
    if (lag != 0 || db >= -90.0) {
        fprintf(stderr, "%s: at frame %lld lag %d, difference %.1f dBFS\n", name, (long long)target, lag, db);
        exit(1);
    }
}

int main(int argc, char **argv) {
    assert(argc >= 3);
    int rate = atoi(argv[1]);
    int16_t *buf = malloc(SPAN * 2 * sizeof *buf);
    for (int a = 2; a < argc; a++) {
        const char *path = argv[a];
        Decoder *d = decoder_open(path, rate); assert(d);
        int64_t total; int16_t *lin = read_all(d, &total);
        decoder_close(d);
        assert(total > 10 * rate);

        size_t size; unsigned char *data = slurp(path, &size);
        {   /* length from the file's header / size, without decoding (browser, before the analysis) */
            double est = decoder_estimate_seconds(path, (long long)size), real = (double)total / rate;
            printf("seek_test: %s estimated %.2f s, real %.2f s\n", path, est, real);
            if (!(fabs(est - real) < real * 0.05)) { fprintf(stderr, "%s: length estimate %.2f s, real %.2f s\n", path, est, real); exit(1); }
        }
        Decoder *s = decoder_open_mem(data, size, path, rate); assert(s);
        int64_t len = decoder_length(s);
        if (len >= 0 && llabs(len - total) > 2) {
            fprintf(stderr, "%s: decoder_length %lld, linear decode %lld\n", path, (long long)len, (long long)total);
            exit(1);
        }
        srand(12345);
        for (int64_t k = 0; (k << 16) < total; k++) check(s, lin, total, path, k << 16, buf);
        for (int i = 0; i < 40; i++) check(s, lin, total, path, (int64_t)((double)rand() / RAND_MAX * (total - 1)), buf);
        check(s, lin, total, path, total - 100, buf);            /* the very end */
        DecoderCaps c = decoder_caps(s);
        assert(c.seekable);

        /* MP3: a stop request ends the seek table scan at once: the seek
         * fails, nothing is saved, and once the flag is clear the table is
         * built in full (no half table left behind) */
        if (strstr(path, ".mp3")) {
            _Atomic int stop = 1;
            Decoder *c3 = decoder_open_mem(data, size, path, rate); assert(c3);
            decoder_set_cancel(c3, &stop);
            char cf[1100]; snprintf(cf, sizeof cf, "%s.cancel.seek", path);
            double tc0 = secs();
            if (decoder_seek(c3, total / 2) == 0) { fprintf(stderr, "%s: seek with a stop request did not fail\n", path); exit(1); }
            double tcancel = secs() - tc0;
            Decoder *c4 = decoder_open_mem(data, size, path, rate); assert(c4);
            double tf0 = secs(); assert(decoder_seek(c4, total / 2) == 0); double tfull = secs() - tf0;
            decoder_close(c4);
            if (tcancel > tfull / 10) { fprintf(stderr, "%s: stopped scan took %.2f ms, a full one %.2f ms\n", path, tcancel * 1e3, tfull * 1e3); exit(1); }
            if (decoder_seek_table_save(c3, cf) == 0 || fopen(cf, "rb")) { fprintf(stderr, "%s: seek table saved although stopped\n", path); exit(1); }
            stop = 0;
            for (int i = 0; i < 10; i++) check(c3, lin, total, path, (int64_t)((double)rand() / RAND_MAX * (total - 1)), buf);
            decoder_close(c3);
        }
        /* MP3: a saved seek table gives the same results in a fresh decoder */
        if (strstr(path, ".mp3")) {
            char tf[1100]; snprintf(tf, sizeof tf, "%s.seek", path);
            char shared[1200]; snprintf(shared, sizeof shared, "%s.tmp", tf);
            assert(mkdir(shared, 0755) == 0);             /* in the way under the old shared temporary name */
            int sv = decoder_seek_table_save(s, tf);
            rmdir(shared);
            if (sv) { fprintf(stderr, "%s: seek table save blocked by another writer's %s\n", path, shared); exit(1); }
            Decoder *s2 = decoder_open_mem(data, size, path, rate); assert(s2);
            assert(decoder_seek_table_load(s2, tf) == 0);
            for (int i = 0; i < 20; i++) check(s2, lin, total, path, (int64_t)((double)rand() / RAND_MAX * (total - 1)), buf);
            decoder_close(s2);
        }
        printf("seek_test: %s ok preroll=%d lowres=%d length=%lld\n", path, c.preroll_frames, c.needs_lowres, (long long)total);
        decoder_close(s); free(data); free(lin);
    }
    free(buf);
    return 0;
}
