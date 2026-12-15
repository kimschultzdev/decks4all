/* SPDX-License-Identifier: GPL-3.0-or-later
 * Headphone cue ring for TWO DEVICES: the master callback writes the cue, the
 * cue device's callback reads it. The two devices run on separate clocks, so
 * the reader resamples by a few ppm to hold the fill at a small fixed target:
 * the headphones keep a constant, short delay instead of drifting until the
 * ring over- or underruns. An extra delay (master / headphone sync) is reached
 * the same way, by reading up to 0.5 % slower or faster for a moment. One writer thread, one reader thread. */
#ifndef OD2_CUERING_H
#define OD2_CUERING_H

typedef struct {
    float fill_ms;      /* smoothed fill (the delay the ring adds) */
    float target_ms;
    int   ppm;          /* reader speed - 1, in ppm (+: headphone clock slow) */
    int   underruns;    /* the reader ran dry (a dropout) */
    int   resyncs;      /* the fill was cut back after a stall */
    float low_ms;       /* least spare fill at a read since the last call (diagnostics) */
} CueRingStats;

/* rate: Hz; block_out: the cue device's callback size; margin_ms: extra fill
 * on top of one block against callback jitter. Call while neither callback runs. */
void cuering_reset(int rate, int block_out, float margin_ms);
void cuering_push(const float *stereo, int frames);    /* master callback */
void cuering_pull(float *stereo, int frames);          /* cue callback: always fills all frames */
void cuering_set_extra(float ms);                     /* delay the headphones this much more (any thread) */
void cuering_stats(CueRingStats *s);                   /* any thread */
#endif
