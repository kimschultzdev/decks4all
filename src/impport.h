/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* The exchange between one effect slot (audio thread, fx.c) and the thread
 * that makes impulses (imp_serve), without locks. The audio thread says what
 * it wants as one number; a finished impulse comes back through `ready`, and
 * what the audio no longer plays goes out through `done` to be freed. Each
 * pointer has one place to be, so each item has one owner at any time. */
#ifndef IMPPORT_H
#define IMPPORT_H
#include "convolve.h"
#include <stdatomic.h>
#include <stdint.h>

typedef struct { int type, arg, frames; } ImpKey;    /* FX_*; object sound key; length (SWELL) */
typedef struct { ImpKey key; CvKernel *k; } ImpItem;
typedef struct ImpPort {
    _Atomic uint64_t want;                /* packed ImpKey, written by the audio thread; 0: nothing */
    _Atomic(ImpItem *) ready;             /* background thread -> audio */
    _Atomic(ImpItem *) done;              /* audio -> background thread, to be freed */
    uint64_t made;                        /* background thread only: the last want served */
} ImpPort;

/* `want`: frames 24 bits, arg 24, type 8 and, on top, a count of 8 bits that
 * the slot steps when it has given its impulses away: the same key is then a
 * new number, and is made again. */
static inline uint64_t imp_pack(ImpKey k, unsigned seq) {
    return (uint64_t)(k.frames & 0xffffff) | (uint64_t)(k.arg & 0xffffff) << 24 |
           (uint64_t)(k.type & 0xff) << 48 | (uint64_t)(seq & 0xff) << 56;
}
static inline ImpKey imp_unpack(uint64_t w) {
    return (ImpKey){ (int)(w >> 48 & 0xff), (int)(w >> 24 & 0xffffff), (int)(w & 0xffffff) };
}

#endif
