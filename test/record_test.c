/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* src/record.c: the real ring and writing thread, fed like the audio thread
 * does. Argument: an empty folder to work in. */
#include "../src/record.h"
#include "../src/plat.h"
#include "../third_party/dr_wav.h"
#include <SDL2/SDL.h>
#include <dirent.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static long long g_free = -1;
long long plat_free_bytes(const char *p) { (void)p; return g_free; }
int plat_mkdir(const char *p) { return mkdir(p, 0755); }
void plat_lower_thread(int n) { (void)n; }
void od2_log(const char *f, ...) { (void)f; }

/* fwrite as the recorder's file layer sees it: fails while this is set */
int rec_test_break;
size_t __real_fwrite(const void *, size_t, size_t, FILE *);
size_t __wrap_fwrite(const void *p, size_t a, size_t b, FILE *f) { if (rec_test_break == 1) { rec_test_break = 2; return 0; } return __real_fwrite(p, a, b, f); }

int __wrap_fsync(int f) { (void)f; return 0; }     /* a slow card is not what is tested here */

static int bad;
#define CHECK(c, ...) do { if (!(c)) { bad++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
#define SR 8000                                    /* a low rate: an hour goes by quickly */
static char root[600]; static int sub; static RecConfig c;

static void fresh(int start) {                     /* a new folder and a running recorder */
    rec_close(); g_free = -1;
    memset(&c, 0, sizeof c);
    c.on = 1; c.start = start; c.rate = SR; c.offline = 1;
    snprintf(c.dir, sizeof c.dir, "%s/t%d", root, ++sub); mkdir(c.dir, 0755);
    snprintf(c.alt, sizeof c.alt, "%s/alt%d", root, sub);
    snprintf(c.base, sizeof c.base, "SET");
    rec_config(&c);
}
static int g_n;                                    /* running number: every loud frame is unique */
static void feed_at(double s, float v, int rate) {
    static float b[2 * 256];
    for (long n = lround(s * rate); n > 0; ) {
        int k = n > 256 ? 256 : (int)n;
        for (int i = 0; i < k; i++) { b[2 * i] = v > .01f ? (float)(1000 + g_n++ % 20000) / 32767 : 0; b[2 * i + 1] = v; }
        rec_feed(b, k, rate); n -= k;
    }
}
static void feed(double s, float v) { feed_at(s, v, SR); }
static void settle(void) { SDL_Delay(30); }        /* the writing thread looks every ms in this mode */
static int nfiles(const char *d) { int n = 0; DIR *x = opendir(d); struct dirent *e; if (!x) return -1; while ((e = readdir(x))) n += e->d_name[0] != '.'; closedir(x); return n; }
static int16_t *file(const char *d, const char *name, int *n) {
    char p[1300]; snprintf(p, sizeof p, "%s/%s", d, name); unsigned ch, sr; drwav_uint64 k = 0;
    int16_t *o = drwav_open_file_and_read_pcm_frames_s16(p, &ch, &sr, &k, NULL); *n = o ? (int)k : -1; return o;
}
static double secs(const char *d, const char *name) { int n; free(file(d, name, &n)); return n < 0 ? -1 : (double)n / SR; }
static int told(const char *what) { char m[200]; int y = 0; settle(); while (rec_message(m, sizeof m)) if (strstr(m, what)) y = 1; return y; }
#define SECS(name, want) do { double s_ = secs(c.dir, name); CHECK(fabs(s_ - (want)) < 1e-9, "%s: %.4f s, want %.4f", name, s_, (double)(want)); } while (0)

int main(int argc, char **v) {
    snprintf(root, sizeof root, "%s", argc > 1 ? v[1] : ".");
    int n; int16_t *s;

    /* by button: exactly from click to click, silence included */
    fresh(REC_START_BUTTON); feed(1, .5f); rec_click(); int from = g_n; feed(2, .5f); settle();
    CHECK(rec_active(), "not recording"); CHECK(told("REC SET_001.wav"), "no start message");
    feed(100, 0); feed(1, .5f); rec_click(); feed(1, .5f); settle();
    CHECK(!rec_active(), "still recording"); CHECK(told("SAVED SET_001.wav  0:01:43"), "no saved message");
    SECS("SET_001.wav", 103);
    s = file(c.dir, "SET_001.wav", &n);
    if (n > 0) { CHECK(s[0] == 1000 + from % 20000, "first frame %d, want %d", s[0], 1000 + from % 20000);
        int ok = 1; for (int i = 0; i < 2 * SR; i++) ok &= s[2 * i] == 1000 + (from + i) % 20000 && s[2 * i + 1] == 16384; CHECK(ok, "contents differ"); }
    free(s);
    rec_click(); feed(1, .5f); rec_close(); SECS("SET_002.wav", 1);     /* quitting finishes the file */

    rec_close(); fresh(REC_START_BUTTON); feed(1, .5f); rec_click(); rec_click(); rec_close(); CHECK(nfiles(c.dir) == 0, "an empty file");

    /* with the audio: starts at the first loud frame, ends 2 s after the last one */
    fresh(REC_START_AUDIO); feed(10, 0); feed(5, .0009f); settle(); CHECK(!rec_active(), "started on silence");
    feed(3, .5f); feed(59, 0); settle(); CHECK(rec_active(), "gave up in a pause");
    feed(3, .5f); feed(1.5, 0); feed(1, .5f); feed(60, 0); settle(); CHECK(!rec_active(), "did not stop after the set");
    SECS("SET_001.wav", 3 + 59 + 3 + 1.5 + 1 + 2);
    feed(30, 0); feed(1, .5f); feed(61, 0); settle(); SECS("SET_002.wav", 3);
    rec_click(); CHECK(told("WITH THE AUDIO"), "no answer to a click"); CHECK(!rec_active(), "a click started it");

    /* limits: exact, and with the audio no new file before a pause */
    fresh(REC_START_AUDIO); c.limit_s = 10; rec_config(&c); SDL_Delay(5); feed(35, .5f); settle();
    CHECK(told("TIME LIMIT"), "no limit message"); CHECK(nfiles(c.dir) == 1, "%d files", nfiles(c.dir)); SECS("SET_001.wav", 10);
    feed(61, 0); feed(1, .5f); settle(); CHECK(rec_active(), "no new set after a pause");
    fresh(REC_START_BUTTON); c.limit_s = 10; rec_config(&c); rec_click(); feed(25, .5f); settle(); CHECK(nfiles(c.dir) == 1, "files"); SECS("SET_001.wav", 10);
    rec_click(); feed(1, .5f); settle(); CHECK(rec_active(), "no second recording by hand");
    c.limit_s = 3; rec_config(&c); SDL_Delay(5); feed(5, .5f); settle(); SECS("SET_002.wav", 3);    /* takes effect at once */

    /* switched off: finished and kept; other settings: for the next file */
    fresh(REC_START_BUTTON); rec_click(); feed(1, .5f); settle(); c.fmt = REC_FLAC; snprintf(c.base, sizeof c.base, "LIVE"); rec_config(&c); SDL_Delay(5); feed(1, .5f);
    settle(); CHECK(nfiles(c.dir) == 1, "new file too early"); rec_click(); feed(1, .5f); settle(); SECS("SET_001.wav", 2);
    rec_click(); feed(1, .5f); settle(); c.on = 0; rec_config(&c); SDL_Delay(250); CHECK(!rec_active(), "on"); CHECK(told("SAVED LIVE_001.flac"), "not saved");
    feed(1, .5f); rec_click(); settle(); CHECK(!rec_active() && nfiles(c.dir) == 2, "recorded while off");
    c.on = 1; rec_config(&c); rec_click(); feed(1, .5f); SDL_Delay(250); CHECK(rec_active(), "on again and clicked at once");
    c.blocked = 1; rec_config(&c); settle(); CHECK(!rec_active(), "blocked"); rec_click(); CHECK(told("NO MASTER"), "message");

    fresh(REC_START_BUTTON); rec_click(); settle(); feed(1, .5f); rec_close(); SECS("SET_001.wav", 1);      /* clicked before the first audio came */

    /* parts: no frame lost between them */
    fresh(REC_START_BUTTON); c.part_bytes = 64 * 1024 + 100000; rec_config(&c); rec_click(); from = g_n; feed(10, .5f); rec_close();
    { char name[40]; int at = 0, k = 1;
      for (;; k++) { snprintf(name, sizeof name, k == 1 ? "SET_001.wav" : "SET_001_part%d.wav", k); s = file(c.dir, name, &n); if (n < 0) break;
        for (int i = 0; i < n; i++, at++) if (s[2 * i] != 1000 + (from + at) % 20000) { CHECK(0, "%s frame %d", name, i); break; }
        free(s); }
      CHECK(at == 10 * SR && k > 3, "%d frames in %d parts", at, k - 1); }

    /* another format chosen meanwhile: the parts of this recording stay what they are */
    fresh(REC_START_BUTTON); c.part_bytes = 64 * 1024 + 100000; rec_config(&c); rec_click(); feed(1, .5f); settle(); c.fmt = REC_FLAC; c.rate = 48000; rec_config(&c); SDL_Delay(5); feed(9, .5f); rec_close();
    s = file(c.dir, "SET_001_part2.wav", &n); CHECK(n > 0, "part 2 is not a WAV file"); free(s);

    /* the folder: missing -> the default one; goes away while recording -> the same */
    fresh(REC_START_BUTTON); rmdir(c.dir); rec_click(); feed(1, .5f); rec_close();
    CHECK(told("FOLDER NOT USABLE"), "message"); CHECK(nfiles(c.alt) == 1 && nfiles(c.dir) == -1, "missing folder");
    {                                                  /* a write error */
        fresh(REC_START_BUTTON); rec_click(); feed(4, .5f); settle(); rec_test_break = 1; feed(4, .5f); settle(); rec_test_break = 0; feed(2, .5f); rec_close();
        CHECK(told("WRITE ERROR: GOING ON"), "message"); CHECK(nfiles(c.alt) >= 1, "no file in the default folder"); 
        double a = secs(c.alt, "SET_001.wav"); CHECK(a > 1.9, "went on for %.2f s", a);
    }
    /* no room */
    fresh(REC_START_AUDIO); g_free = 50 << 20; feed(3, .5f); CHECK(told("LESS THAN 100 MB"), "message"); CHECK(!rec_active(), "no room"); feed(3, .5f); CHECK(!told("LESS THAN"), "told again and again");

    /* the output's rate changes: a new file, nothing at the wrong speed */
    fresh(REC_START_BUTTON); rec_click(); feed(2, .5f); feed_at(2, .5f, 2 * SR); rec_close(); SECS("SET_001.wav", 2); SECS("SET_002.wav", 2);

    /* the disk stands still for longer than the ring holds: silence of the same length */
    fresh(REC_START_BUTTON); c.offline = 0; rec_config(&c); rec_click(); from = g_n;
    double total = 3.0 * (1 << 20) / SR; feed(total, .5f);                   /* at once: more than fits */
    for (int i = 0; i < 100; i++) { SDL_Delay(5); feed(.1, .5f); total += .1; }
    rec_close(); s = file(c.dir, "SET_001.wav", &n);
    CHECK(abs(n - (int)lround(total * SR)) <= 256, "%d frames, want %.0f", n, total * SR);
    if (n > 0) { int lost = 0, wrong = 0; for (int i = 0; i < n; i++) { if (!s[2 * i]) lost++; else if (s[2 * i] != 1000 + (from + i) % 20000) wrong++; }
        CHECK(lost > 1 << 20 && !wrong, "%d lost, %d at the wrong place", lost, wrong); printf("  overflow: %d of %d frames silent, none out of place\n", lost, n); }
    free(s);
    printf(bad ? "%d FAILED\n" : "record: all passed\n", bad);
    return bad != 0;
}
