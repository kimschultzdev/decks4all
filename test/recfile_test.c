/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* src/recfile.c: file names, and WAV / FLAC / MP3 files read back with the
 * app's own decoders. Argument: an empty folder to work in. */
#include "../src/recfile.h"
#include "../third_party/dr_mp3.h"
#include "../third_party/dr_flac.h"
#include "../third_party/dr_wav.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int bad;
#define CHECK(c, ...) do { if (!(c)) { bad++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static char dir[600], P[1200];
static void touch(const char *n) { char p[1300]; snprintf(p, sizeof p, "%s/%s", dir, n); FILE *f = fopen(p, "w"); if (f) fclose(f); }
static const char *base(const char *p) { return strrchr(p, '/') + 1; }
static void is(const char *got, const char *want) { CHECK(!strcmp(got, want), "got '%s', want '%s'", got, want); }

static void names(void) {
    char b[64];
    rec_clean_name("  My/Set: *live*?  ", b, sizeof b, "SET"); is(b, "MySet live");
    rec_clean_name("...", b, sizeof b, "SET"); is(b, "SET");
    rec_clean_name("/..", b, sizeof b, "SET"); is(b, "SET");
    rec_clean_name("?.hidden", b, sizeof b, "SET"); is(b, "hidden");
    rec_clean_name("abc\xC3\xBC", b, 5, "SET"); is(b, "abc");            /* never half an umlaut */
    rec_clean_name("abc\xC3\xBC", b, 6, "SET"); is(b, "abc\xC3\xBC");

    rec_next_path(dir, "SET", 0, REC_WAV, 0, P, sizeof P); is(base(P), "SET_001.wav");
    touch("SET_007.mp3"); touch("set_009.FLAC"); touch("SET_050.txt"); touch("SETS_080.wav"); touch("SET_2026-12-24_21-30-05.wav"); touch("SET_12.wav");
    rec_next_path(dir, "SET", 0, REC_FLAC, 0, P, sizeof P); is(base(P), "SET_010.flac");
    touch("SET_010_part2.wav"); touch("SET_2025_001.wav"); touch("SET_300_part.wav");
    rec_next_path(dir, "SET", 0, REC_MP3_160, 0, P, sizeof P); is(base(P), "SET_011.mp3");
    touch("SET_999.wav");
    rec_next_path(dir, "SET", 0, REC_WAV, 0, P, sizeof P); is(base(P), "SET_1000.wav");
    struct tm tm = { .tm_year = 126, .tm_mon = 11, .tm_mday = 24, .tm_hour = 21, .tm_min = 30, .tm_sec = 5, .tm_isdst = -1 };
    time_t t = mktime(&tm);
    rec_next_path(dir, "SET", 1, REC_WAV, t, P, sizeof P); is(base(P), "SET_2026-12-24_21-30-05_2.wav");
    /* a base name that ends in - or _ is not given another _ */
    rec_next_path(dir, "REC-", 0, REC_WAV, 0, P, sizeof P); is(base(P), "REC-001.wav");
    touch("REC-004.mp3"); touch("REC-2026-12-24_21-30-05.wav"); touch("REC_070.wav"); touch("REC-004_part2.mp3");
    rec_next_path(dir, "REC-", 0, REC_FLAC, 0, P, sizeof P); is(base(P), "REC-005.flac");
    rec_next_path(dir, "REC-", 1, REC_WAV, t, P, sizeof P); is(base(P), "REC-2026-12-24_21-30-05_2.wav");
    rec_next_path(dir, "REC_", 0, REC_WAV, 0, P, sizeof P); is(base(P), "REC_071.wav");
    rec_part_path("/a.b/SET_001.wav", 2, P, sizeof P); is(P, "/a.b/SET_001_part2.wav");
    snprintf(P, sizeof P, "%s/SET_010.wav", dir); char q[1300];
    rec_part_path(P, 2, q, sizeof q); is(base(q), "SET_010_part2_2.wav");
}

#define SECS 5
static int16_t *music(int rate, int n) {
    int16_t *s = malloc(sizeof(int16_t) * 2 * (size_t)n); unsigned r = 1;
    for (int i = 0; i < n; i++) {
        r = r * 1103515245 + 12345;
        s[2 * i] = (int16_t)(12000 * sin(2 * M_PI * 1000.0 * i / rate) + (int)(r >> 16 & 1023) - 512);
        s[2 * i + 1] = (int16_t)(8000 * sin(2 * M_PI * 440.0 * i / rate));
    }
    return s;
}
static int16_t *readback(const char *p, int fmt, int *n, int *rate) {
    unsigned ch = 0, sr = 0; int16_t *o = NULL; *n = 0; *rate = 0;
    if (fmt == REC_WAV) { drwav_uint64 k = 0; o = drwav_open_file_and_read_pcm_frames_s16(p, &ch, &sr, &k, NULL); *n = (int)k; }
    else if (fmt == REC_FLAC) { drflac_uint64 k = 0; o = drflac_open_file_and_read_pcm_frames_s16(p, &ch, &sr, &k, NULL); *n = (int)k; }
    else { drmp3_config c = { 0, 0 }; drmp3_uint64 k = 0; o = drmp3_open_file_and_read_pcm_frames_s16(p, &c, &k, NULL); *n = (int)k; ch = c.channels; sr = c.sampleRate; }
    CHECK(o && ch == 2, "%s: not readable (%u channels)", p, ch);
    *rate = (int)sr;
    return o;
}
/* level of one frequency in a channel, 0..32768 */
static double tone(const int16_t *s, int from, int n, int ch, double f, int rate) {
    double a = 0, b = 0;
    for (int i = 0; i < n; i++) { double w = 0.5 - 0.5 * cos(2 * M_PI * i / n), x = s[2 * (from + i) + ch] * w; a += x * cos(2 * M_PI * f * i / rate); b += x * sin(2 * M_PI * f * i / rate); }
    return 4 * sqrt(a * a + b * b) / n;
}

static void files(int fmt, int in, int out) {
    int n = in * SECS + 777; int16_t *s = music(in, n);
    snprintf(P, sizeof P, "%s/f%d_%d_%d.%s", dir, fmt, in, out, rec_suffix(fmt));
    RecFile *f = recfile_open(P, fmt, in, out);
    CHECK(f, "%s: cannot open", P); if (!f) return;
    CHECK(!recfile_open(P, fmt, in, out), "an existing file was opened again");
    int synced = 0, half = 0;
    for (int i = 0; i < n; ) {                                    /* uneven pieces, larger and smaller than a block */
        int k = (i * 7 + 13) % 6000 + 1; if (k > n - i) k = n - i;
        CHECK(!recfile_write(f, s + 2 * i, k), "write");
        i += k;
        if (!synced && i > n / 2) {                               /* cut off here (power gone): still a playable file */
            synced = 1; CHECK(!recfile_sync(f), "sync");
            int r; int16_t *o = readback(P, fmt, &half, &r);
            double want = (double)i * out / in;
            CHECK(half > want - 6000 && half <= want + 3000, "unfinished %s: %d frames, wrote %.0f", rec_suffix(fmt), half, want);
            if (o && fmt == REC_FLAC && in == out) CHECK(!memcmp(o, s, (size_t)half * 4), "unfinished flac differs");
            free(o);
        }
    }
    CHECK(recfile_bytes(f) > 1000, "size");
    CHECK(!recfile_close(f), "close");
    int m, r; int16_t *o = readback(P, fmt, &m, &r); if (!o) return;
    int want = (int)(((int64_t)n * out + in / 2) / in);
    CHECK(r == out, "rate %d, want %d", r, out);
    CHECK(m == want, "%s %d->%d: %d frames, want %d", rec_suffix(fmt), in, out, m, want);
    if (in == out && fmt <= REC_FLAC) CHECK(m == n && !memcmp(o, s, (size_t)n * 4), "%s is not exact", rec_suffix(fmt));
    if (m == want) {
        double a = tone(o, out, out * 2, 0, 1000, out), b = tone(o, out, out * 2, 1, 440, out), x = tone(o, out, out * 2, 1, 1000, out);
        double g = fmt == REC_MP3_160 ? 0.95 : 1;                 /* LAME keeps 0.45 dB free at this bit rate, so that players do not clip */
        CHECK(fabs(a - 12000 * g) < 150 && fabs(b - 8000 * g) < 100, "levels %.0f %.0f", a, b);
        CHECK(x < 60, "channels mixed: %.1f", x);
    }
    free(o); free(s);
}

/* nothing audible may come from the change of rate: aliases below -80 dB, no
 * loss up to 16 kHz, no time shift */
static void resampler(int in, int out) {
    static const double F[] = { 60, 1000, 10000, 16000 };
    for (int k = 0; k < 4; k++) {
        int n = in * 2; int16_t *s = malloc(sizeof(int16_t) * 2 * (size_t)n);
        for (int i = 0; i < n; i++) s[2 * i] = s[2 * i + 1] = (int16_t)lrint(20000 * sin(2 * M_PI * F[k] * i / in));
        snprintf(P, sizeof P, "%s/rs%d_%d.wav", dir, out, k);
        RecFile *f = recfile_open(P, REC_WAV, in, out); recfile_write(f, s, n); recfile_close(f);
        int m, r; int16_t *o = readback(P, REC_WAV, &m, &r);
        double err = 0; int c = 0;
        for (int i = 4000; i < m - 4000; i++, c++) { double d = o[2 * i] - 20000 * sin(2 * M_PI * F[k] * i / out); err += d * d; }
        err = 20 * log10(sqrt(err / c) / 14142);
        printf("  %d -> %d, %5.0f Hz: difference %.1f dB\n", in, out, F[k], err);
        CHECK(err < -80, "%.0f Hz: %.1f dB", F[k], err);
        free(o); free(s);
    }
    if (out < in) {                                               /* above the new limit: must be gone, not folded back */
        int n = in; int16_t *s = malloc(sizeof(int16_t) * 2 * (size_t)n);
        for (int i = 0; i < n; i++) s[2 * i] = s[2 * i + 1] = (int16_t)lrint(20000 * sin(2 * M_PI * 23000.0 * i / in));
        snprintf(P, sizeof P, "%s/alias.wav", dir);
        RecFile *f = recfile_open(P, REC_WAV, in, out); recfile_write(f, s, n); recfile_close(f);
        int m, r; int16_t *o = readback(P, REC_WAV, &m, &r); double e = 0;
        for (int i = 4000; i < m - 4000; i++) e += (double)o[2 * i] * o[2 * i];
        e = 20 * log10(sqrt(e / (m - 8000)) / 14142 + 1e-9);
        printf("  %d -> %d, 23000 Hz: left over %.1f dB\n", in, out, e); CHECK(e < -70, "alias %.1f dB", e);
        free(o); free(s);
    }
}

int main(int c, char **v) {
    snprintf(dir, sizeof dir, "%s", c > 1 ? v[1] : ".");
    names();
    for (int f = 0; f < NRECFMT; f++) { files(f, 44100, 44100); files(f, 48000, 48000); files(f, 44100, 48000); }
    files(REC_WAV, 48000, 44100); files(REC_WAV, 96000, 48000);
    resampler(44100, 48000); resampler(48000, 44100);
    CHECK(!recfile_open("/nonexistent/x.wav", REC_WAV, 44100, 44100), "opened in a missing folder");
#ifdef __linux__
    if (access("/dev/full", W_OK) == 0) for (int f = 0; f < NRECFMT; f++) {    /* a full disk is reported */
        char l[1300]; snprintf(l, sizeof l, "%s/full%d", dir, f);
        if (symlink("/dev/full", l)) continue;
        (void)l;                                                 /* an existing name: refused */
        CHECK(!recfile_open(l, f, 44100, 44100), "went over an existing name");
    }
#endif
    printf(bad ? "%d FAILED\n" : "recfile: all passed\n", bad);
    return bad != 0;
}
