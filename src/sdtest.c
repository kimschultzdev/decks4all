/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* SD card test: a few seconds after start, in the background at the
 * library's low priority, read the largest audio files of the music folder
 * -- sequentially (MB/s), then 64 KB at random offsets (typical and worst
 * seek). The files are dropped from the kernel's page cache first, so the
 * card is measured, not RAM. It pauses while a deck loads or a jump waits
 * for audio. Settings > Audio cache shows the result and the delay of a
 * jump to a point that is not decoded. Not saved: the card may change. */
#define _GNU_SOURCE
#include "od2.h"
#include "plat.h"
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define NFILES 3
#define SEQ_S  1.5
#define RND_S  1.5
#define RND_BYTES 65536

static SdResult g_sd;
static _Atomic int g_sd_done, g_sd_started;
static char g_root[1024];

SdResult sdtest_result(void) { SdResult r = g_sd; r.done = atomic_load(&g_sd_done); return r; }

typedef struct { char path[1024]; long long size; } Big;

static void walk(const char *dir, int depth, Big *big) {
    if (depth > 4) return;
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    char p[1024];
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(p, &st)) continue;
        if (S_ISDIR(st.st_mode)) { walk(p, depth + 1, big); continue; }
        if (!is_audio_file(e->d_name)) continue;
        for (int i = 0; i < NFILES; i++)
            if (st.st_size > big[i].size) {
                memmove(big + i + 1, big + i, sizeof *big * (NFILES - 1 - i));
                snprintf(big[i].path, sizeof big[i].path, "%s", p); big[i].size = st.st_size;
                break;
            }
    }
    closedir(d);
}

static void drop_cache(int fd) {
#if defined(__linux__)
    posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
#else
    (void)fd;
#endif
}

/* wait while decks need the disk; returns seconds spent waiting */
static double yield(void) {
    double t0 = now_seconds(); int told = 0;
    while (atomic_load(&g_loaders) > 0 || atomic_load(&g_urgent) > 0) {
        if (!told) { od2_log("sdtest: paused"); told = 1; }
        SDL_Delay(20);
    }
    return now_seconds() - t0;
}

static int cmp_d(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }

static int sd_main(void *p) {
    (void)p;
    plat_lower_thread(15);
    Big big[NFILES]; memset(big, 0, sizeof big);
    walk(g_root, 0, big);
    if (big[0].size < 4 * RND_BYTES) { od2_log("sdtest: no audio file large enough to test"); atomic_store(&g_sd_done, 1); return 0; }
    int fd[NFILES]; int nf = 0;
    for (int i = 0; i < NFILES; i++) if (big[i].size >= 4 * RND_BYTES && (fd[nf] = open(big[i].path, O_RDONLY)) >= 0) { drop_cache(fd[nf]); nf++; }
    unsigned char *buf = nf ? malloc(1 << 20) : NULL;
    if (!buf) {
        for (int i = 0; i < nf; i++) close(fd[i]);
        od2_log("sdtest: no file could be read");
        atomic_store(&g_sd_done, 1);
        return 0;
    }
    /* sequential */
    double t0 = now_seconds(), paused = 0; long long bytes = 0; off_t off = 0;
    while (now_seconds() - t0 - paused < SEQ_S) {
        paused += yield();
        ssize_t n = pread(fd[0], buf, 1 << 20, off);
        if (n <= 0) break;
        bytes += n; off += n;
    }
    double seq = now_seconds() - t0 - paused;
    g_sd.read_mbs = seq > 0 ? bytes / 1e6 / seq : 0;
    for (int i = 0; i < nf; i++) drop_cache(fd[i]);
    /* random 64 KB reads */
    double lat[4096]; int nl = 0;
    unsigned rnd = 12345;
    t0 = now_seconds(); paused = 0;
    while (now_seconds() - t0 - paused < RND_S && nl < 4096) {
        paused += yield();
        int k = (int)(rnd % (unsigned)nf); rnd = rnd * 1103515245u + 12345u;
        long long span = big[k].size - RND_BYTES;
        off_t o = (off_t)(((unsigned long long)rnd << 16 ^ rnd) % (unsigned long long)span) & ~(off_t)4095;
        rnd = rnd * 1103515245u + 12345u;
        double a = now_seconds();
        if (pread(fd[k], buf, RND_BYTES, o) <= 0) break;
        lat[nl++] = (now_seconds() - a) * 1000.0;
    }
    for (int i = 0; i < nf; i++) close(fd[i]);
    free(buf);
    if (nl) { qsort(lat, (size_t)nl, sizeof *lat, cmp_d); g_sd.seek_typ_ms = lat[nl / 2]; g_sd.seek_worst_ms = lat[nl - 1]; }
    atomic_store(&g_sd_done, 1);
    od2_log("sdtest: read %.1f MB/s seek %.1f ms typ %.1f ms worst (%d reads)", g_sd.read_mbs, g_sd.seek_typ_ms, g_sd.seek_worst_ms, nl);
    return 0;
}

void sdtest_start(const char *music_dir) {
    if (atomic_exchange(&g_sd_started, 1)) return;
    snprintf(g_root, sizeof g_root, "%s", music_dir && *music_dir ? music_dir : ".");
    od2_log("sdtest: measuring the card under %s", g_root);
    SDL_Thread *th = SDL_CreateThread(sd_main, "od2-sdtest", NULL);
    if (th) SDL_DetachThread(th);
}
