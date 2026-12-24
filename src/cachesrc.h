/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Low-res backup audio and MP3 seek tables end with the path of the track
 * they were made from: the path, its length (uint32) and "OD2P". Their
 * readers stop before it; the cache cleanup (library.c) reads it to tell
 * copies of changed or deleted tracks. */
#ifndef OD2_CACHESRC_H
#define OD2_CACHESRC_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static inline int cache_src_write(FILE *f, const char *src) {
    uint32_t n = (uint32_t)strlen(src);
    return fwrite(src, 1, n, f) == n && fwrite(&n, 4, 1, f) == 1 && fwrite("OD2P", 4, 1, f) == 1;
}

/* 0 and the path in out, or -1 (no trailer: made before it existed) */
static inline int cache_src_read(const char *file, char *out, size_t cap) {
    FILE *f = fopen(file, "rb");
    if (!f) return -1;
    uint32_t n = 0; char m[4];
    int ok = fseek(f, -8, SEEK_END) == 0 && fread(&n, 4, 1, f) == 1 && fread(m, 4, 1, f) == 1 && !memcmp(m, "OD2P", 4) &&
             n > 0 && n < cap && fseek(f, -8 - (long)n, SEEK_END) == 0 && fread(out, 1, n, f) == n;
    fclose(f);
    if (!ok) return -1;
    out[n] = 0;
    return 0;
}
#endif
