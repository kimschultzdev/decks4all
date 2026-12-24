/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Audio cache planning for long ("windowed") tracks: how much memory the
 * decoding window, the pre-decoded jump points, the compressed file and the
 * low-res backup audio need, how large a window the device allows, how to
 * trim when memory runs short, and which regions of a track to keep
 * decoded. Plain functions: no globals, no I/O, no allocation except in
 * acache_evict_order(). Sizes in bytes; memory available in MiB, as
 * mem_available_mb() reports it. */
#ifndef OD2_ACACHE_H
#define OD2_ACACHE_H
#include <stdint.h>

#define ACACHE_RESERVE_MB   160      /* kept free for the library analysis and the system */
#define ACACHE_WINDOW_MIN_S 120
#define ACACHE_WINDOW_STEP  15
#define ACACHE_REF_POINTS   10       /* jump points assumed per deck when none are known */

enum { ACACHE_LOWRES_OFF = 0, ACACHE_LOWRES_DISC = 1, ACACHE_LOWRES_ALL = 2 };

typedef struct { int pre_s; int window_s; int lowres_mode; } AcacheSettings;
typedef struct { long long window, points, files, lowres, total; } AcacheBytes;   /* one deck */
typedef struct { int64_t from, to; int prio; } AcacheRegion;                       /* frames [from, to) */

long long acache_pcm_bytes(double seconds, int rate);              /* stereo int16 */
long long acache_lowres_bytes(double seconds);                     /* low-res backup audio of that length */
AcacheBytes acache_need(const AcacheSettings *s, int rate, int npoints, long long file_bytes,
                        double length_s, int lowres_on);
/* largest window (seconds, 15 s steps, >= 2:00) with both decks' other needs */
int  acache_max_window_s(long avail_mb, long long held_bytes, const AcacheBytes deck[2], int rate);
/* a track decoded completely: it fits the window, has stems, or cannot seek */
int  acache_is_full_track(double length_s, int window_s, int has_stems, int seekable);
/* bytes one deck may spend on a compressed file in RAM: with the window set,
 * reference jump points and 2 h of low-res audio on both decks. Larger
 * files play from the SD card ("disc play"), so a smaller window keeps
 * larger files in RAM. */
long long acache_file_budget(long avail_mb, long long held_bytes, const AcacheSettings *s, int rate);
/* Fit the decks into memory (a deck with deck[k].window == 0 holds no long
 * track and takes no share of the room): *window_s_out is the window to use (the
 * setting, or less). Never touches the jump points of a playing deck; an
 * idle deck's points may be dropped (deck[k].points = 0). Returns 0 when
 * nothing was trimmed, 1 trimmed, 2 does not fit even then. */
int  acache_trim(const AcacheSettings *s, long avail_mb, long long held_bytes, int rate,
                 AcacheBytes deck[2], const int playing[2], int *window_s_out);
/* regions to keep decoded: the playhead window (1/3 behind, 2/3 ahead,
 * prio 0), each jump point +- pre (prio 1), the loop (whole when not
 * longer than the window, else +- pre at both ends, prio 1), the slip
 * position +- pre (prio 1). Negative points/slip are skipped; clipped to
 * [0, length). Returns how many. */
int  acache_regions(int64_t playhead, int64_t slip_pos, const int64_t *points, int npoints,
                    int64_t loop_in, int64_t loop_out, const AcacheSettings *s, int rate, int64_t length,
                    AcacheRegion *out, int max);
/* resident chunks (64k frames, chunks[i] != NULL) outside every region,
 * furthest from the playhead first; returns how many written to out */
int  acache_evict_order(const int16_t *const *chunks, int nchunks, const AcacheRegion *r, int nr,
                        int64_t playhead, int *out);

/* the SD card test (sdtest.c): sequential read speed, typical and worst seek
 * (64 KB random reads) */
typedef struct { int done; double read_mbs, seek_typ_ms, seek_worst_ms; } SdResult;
/* delay of a jump to an uncached point: one audio block + decode, plus for
 * disc play a seek (typical or worst) and a 64 KB read */
double acache_jump_delay_ms(int disc, int worst, const SdResult *r, int block_frames, int rate, double decode_ms);
int    acache_jump_warn(double ms);    /* worth a hint to switch low-res backup audio on (> 100 ms) */
#endif
