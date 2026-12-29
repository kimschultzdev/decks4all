/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* A temporary name next to a cache file, unique per call: two decks (or a
 * deck and the library) writing the same file at the same time each write
 * their own temporary file and rename it into place, instead of writing
 * into one another's. Ends in ".tmp" (stale ones are removed by the cache
 * cleanup, library.c). */
#ifndef OD2_TMPNAME_H
#define OD2_TMPNAME_H
#include <stdatomic.h>
#include <stdio.h>
#ifdef _WIN32
#include <process.h>
#define od2_getpid _getpid
#else
#include <unistd.h>
#define od2_getpid getpid
#endif

static inline void tmp_name(const char *file, char *out, size_t n) {
    static _Atomic unsigned seq;
    snprintf(out, n, "%s.%d-%u.tmp", file, (int)od2_getpid(), atomic_fetch_add(&seq, 1));
}
#endif
