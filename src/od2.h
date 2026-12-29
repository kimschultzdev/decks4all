/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* decks4all -- a two-deck DJ player for 720x720 handhelds.
 *
 * Threads:
 *   main      UI, input and rendering
 *   network   UDP control and lock-free audio queues
 *   capture   optional DVS decoding
 *   audio     SDL callback: mixes both decks (engine.c)
 *   loader    one per deck load: decode + analyse (track.c)
 *   library   background analysis of the music folder (library.c)
 *
 * Shared-state rules: discrete deck changes (load, cue, play, seek, loop,
 * sync on/off) happen with the audio device locked. Continuous controls
 * (jog, filter, volume, crossfader, tempo) are plain floats/doubles written
 * by the UI and read by the audio thread; aligned loads/stores are atomic
 * on aarch64 and x86_64, and a torn update would only last one block.
 * Decoded PCM is published by the loader through atomic counters.
 */
#ifndef OD2_H
#define OD2_H

#include "acache.h"
#include "lowres.h"
#include <SDL2/SDL.h>
#include <stdint.h>
#include <stdatomic.h>
struct sockaddr_in;

#ifndef OD2_VERSION
#define OD2_VERSION "1.6.3"
#endif

/* ---- fast math for the audio callback ----------------------------------
 * Inline replacements for libm transcendentals: each library call costs
 * 200–1000 cycles on the A35 with unpredictable timing; these are pure
 * arithmetic (multiply-add + one integer shift) and cost < 20 cycles. */
#include <math.h>
static inline float fast_exp2f(float x) {
    float fl = floorf(x);
    float fr = x - fl;
    float y = 1.f + fr * (0.6931472f + fr * 0.2274112f);
    union { float f; int32_t i; } u = { .i = ((int32_t)fl + 127) << 23 };
    return y * u.f;
}
static inline float fast_db2lin(float db) {
    if (db == 0.f) return 1.f;
    return fast_exp2f(db * 0.16609640474f);
}
static inline float fast_expf(float x) {
    return fast_exp2f(x * 1.4426950409f);
}
static inline float fast_tanpif(float x) {
    float u = 3.14159265f * x, u2 = u * u;
    return u * (15.f - u2) / (15.f - 6.f * u2);
}
static inline float fast_sinf_q(float x) {
    float x2 = x * x;
    return x * (1.f + x2 * (-0.16605f + x2 * 0.00761f));
}
static inline float fast_cosf_q(float x) {
    float x2 = x * x;
    return 1.f + x2 * (-0.49670f + x2 * 0.03679f);
}
static inline float fast_powf(float log2_base, float x) {
    return fast_exp2f(x * log2_base);
}
/* sin(2*pi*phase) for phase in [0,1): full-period LFO */
static inline float fast_sin_full(float phase) {
    float x = phase - floorf(phase);
    float sign = 1.f;
    if (x >= 0.5f) { x -= 0.5f; sign = -1.f; }
    if (x > 0.25f) x = 0.5f - x;
    return sign * fast_sinf_q(x * 6.28318531f);
}

/* ---- layout ------------------------------------------------------------ */
/* The layout is drawn in logical pixels. 720x720 is the reference: there
 * everything is exactly as designed. Other screens get the same rows
 * stretched to their width, and the waveforms take the spare height
 * (screen_pick() in main.c). Settings > Layout > Text size draws fewer
 * lines and scales them up. */
extern int g_sw, g_sh;
#define SCREEN_W g_sw
#define SCREEN_H g_sh
extern int g_desktop;
extern int g_touch;
void screen_pick(int w, int h);
int  screen_text_pct(int level);    /* how much bigger a Text size level draws here, % */

/* ---- PCM storage ------------------------------------------------------- */
/* Decoded audio lives in fixed chunks so the loader can keep appending while
 * the audio thread reads -- no realloc under a reader. Stereo int16 at the
 * output rate: 5.5 min = 58 MB. */
#define CHUNK_SHIFT   16
#define CHUNK_FRAMES  (1 << CHUNK_SHIFT)          /* 65536 frames */
#define CHUNK_MASK    (CHUNK_FRAMES - 1)
#define MAX_CHUNKS    10000                        /* 4:07:40 @ 44.1 kHz; long tracks keep only some chunks
                                                      decoded ("windowed", see track.c), the rest stay NULL */

/* ---- analysis ---------------------------------------------------------- */
#define WAVE_CPS      150.0   /* waveform columns per second */
#define ENV_RATE      100.0   /* onset envelope rate, Hz */
#define FINE_RATE     1000.0  /* fine low-band envelope, Hz (beat refine) */
/* as long as MAX_CHUNKS at 44.1 kHz; the column buffers are calloc'd, so
 * only the columns a track really has take memory */
#define MAX_WAVE_COLS ((int)(WAVE_CPS * ((double)MAX_CHUNKS * CHUNK_FRAMES / 44100.0)))

enum { BAND_LOW, BAND_MID, BAND_HIGH, NBANDS };

#define COVER_SIDE 48
typedef struct {
    uint16_t pixels[COVER_SIDE*COVER_SIDE];
    int valid;
} CoverArt;
void cover_load(CoverArt *out,const char *path);

typedef struct PcmCache PcmCache;
typedef struct Track {
    CoverArt cover;
    atomic_int cover_ready;
    char     path[1024];
    char     title[256];
    char     artist[256];
    char     key[16];
    unsigned serial;                    /* new for every loaded track; caches key on it, not on the address */

    int      rate;                      /* == engine output rate */
    int16_t *chunk[MAX_CHUNKS];
    /* which frames of each chunk hold decoded audio: lo | hi << 32 (frames
     * within the chunk, [lo, hi)). Written after the chunk pointer (release),
     * read with track_run() / track_has() (acquire). A full track's chunks
     * fill from 0 upwards; a windowed track's come and go. */
    _Atomic uint64_t valid[MAX_CHUNKS];
    _Atomic int64_t frames_ready;       /* addressable: decoded so far for a full track, the length for a windowed one */
    _Atomic int     decode_state;       /* 0 running, 1 done, -1 failed */
    int64_t  total_frames;              /* valid once decode_state == 1 */

    uint8_t *wave;                      /* NBANDS bytes per column */
    _Atomic int wave_cols;              /* columns published */

    _Atomic int analysed;               /* bpm / grid valid */
    double   bpm;                       /* native tempo */
    double   first_beat;                /* seconds: a beat on the grid */
    int      bar_phase;                 /* 0-3: which beat in a 4-beat bar first_beat sits on (0 = downbeat) */
    double   audio_start;               /* seconds: first audible sound */
    double   default_cue;               /* seconds */
    float    wave_gain;                 /* display normalisation */
    float    lufs, lufs_loud, peak_db;  /* see AnalysisResult; valid once loud_ok */
    float    lufs_top[4];
    _Atomic int loud_ok;
    int      key_det;                   /* detected key, -1 none (key.c) */

    /* Stems (stems.c): when a track has them, the stems REPLACE chunk[] --
     * the deck plays their sum (each stem with its own level), and the full
     * mix is never kept in memory, so a stem track costs 4x a plain one, not
     * 5x. Stem frame f lines up with frame f of the track file (the offset
     * between them is measured once and cached). */
    int      want_stems;
    double   cached_dur;                /* seconds, from the analysis cache (0 unknown) */
    int16_t *(*stem)[MAX_CHUNKS];       /* NULL, or NSTEMS chunk tables (a missing stem: all NULL) */
    int      stem_mask;                 /* bit s: stem s present */
    _Atomic int stem_state;             /* STEMS_* */
    uint8_t *swave;                     /* NSTEMS bytes per waveform column: each stem's level */
    _Atomic int swave_cols;

    /* Long tracks (acache.h): only a window around the playhead and the jump
     * points are decoded, by a cache manager (pcmcache.c), from the
     * compressed file held in RAM. Decided once at load. */
    int      windowed;
    int      disc;                      /* windowed, and read from the SD card (file too big for RAM) */
    PcmCache *cache;
    unsigned char *file_data;           /* the compressed file (windowed tracks) */
    size_t   file_size;
    void    *sync_rd;                   /* track_read_sync()'s decoder and buffer (UI thread) */
    Lowres  *lowres;                    /* low-res backup audio (set under engine_lock), NULL none */
    _Atomic int lowres_busy;            /* being made or loaded */

    _Atomic int cancel;
    SDL_Thread *thread;
    _Atomic int refs;                   /* freed when it drops to 0 */
} Track;

/* what the cache manager keeps decoded for a track: where its deck plays and jumps to */
typedef struct {
    int64_t playhead;                   /* frames */
    int     playing;
    int64_t slip;                       /* slip position, -1 none */
    int64_t points[48];                 /* cue, hot cues and their loop ends, memory cues and their outs */
    int     npoints;
    int64_t loop_in, loop_out;          /* active loop, 0 0 none */
} PcmHint;
int       engine_track_hint(const Track *t, PcmHint *h);   /* 1: t is on a deck (engine.c) */
PcmCache *pcmcache_start(Track *t, const char *seek_file);
void      pcmcache_stop(PcmCache *c);
void      pcmcache_urgent(PcmCache *c, int64_t frame);      /* decode from frame first (a jump) */
int       pcmcache_ready_at(const PcmCache *c, int64_t frame);
extern _Atomic int g_urgent;            /* jumps waiting for audio: the library analysis pauses */
/* stereo frames [f, f+n) for code outside the audio thread that needs them
 * now (the grid editor): from the chunks when decoded, else decoded on the
 * spot (windowed tracks). UI thread only. Returns frames read. */
int       track_read_sync(Track *t, int64_t f, int16_t *out, int n);
int16_t  *track_pcm_alloc(void);        /* one chunk, counted in g_pcm_bytes */
void      track_pcm_free(int16_t *c);

/* ---- stems (stems.c) ------------------------------------------------------ */
enum { STEM_VOC, STEM_DRM, STEM_BAS, STEM_INS, NSTEMS };
enum { STEMS_NONE, STEMS_ON = 1, STEMS_LOADING = 2, STEMS_NO_MEMORY = -1, STEMS_NO_MATCH = -2 };
extern const char *STEM_SHORT[NSTEMS];          /* VOC DRM BAS INS */
extern const char *STEM_LONG[NSTEMS];           /* vocals drums bass other */
/* the stem files of a track (mask of the ones found; stems need at least two) */
int     stems_find(const char *track_path, char out[NSTEMS][1024]);
/* "Track (Vocals).wav" -> STEM_VOC and the length of "Track"; -1 when the
 * name is not a stem name. Folders named "<track>.stems" are always stems. */
int     stems_suffix(const char *name, size_t *base_len);
int     stems_is_folder(const char *name);
long    mem_available_mb(void);                 /* -1 where the system does not say */
extern _Atomic long long g_pcm_bytes;           /* decoded audio held by all tracks */
extern _Atomic long long g_pcm_peak;            /* the most g_pcm_bytes has been */
extern _Atomic long long g_acache_spent;        /* long tracks' files and low-res audio held in RAM */
#define STEM_MEM_MAX_MB 700                     /* every device is treated as a 1 GB one */
#define STEM_MEM_RESERVE_MB 150                 /* never leave the system less than this */
int     stems_offset(const char *track_path, char stem_paths[NSTEMS][1024], int mask, int rate, int *offset);
float   stems_mix_sample(const Track *t, int64_t frame, int ch);   /* unit levels (editor, analysis) */

/* ---- streaming analyser (analysis.c) ----------------------------------- */
typedef struct Analyzer Analyzer;
Analyzer *analyzer_new(int rate, Track *publish_to);   /* publish_to may be NULL */
void      analyzer_feed(Analyzer *a, const int16_t *stereo, int frames);
/* Finish: tempo, grid, cue. Returns 0 on success. Waveform written to out_wave
 * (malloc'd, NBANDS*ncols) when out_wave != NULL. */
typedef struct {
    double bpm, first_beat, audio_start, default_cue, duration;
    float  wave_gain;
    uint8_t *wave; int wave_cols;
    double confidence;
    int    bar_phase;             /* 0-3: beat within a 4-beat bar that first_beat sits on (0 = downbeat) */
    int    user_grid;             /* bpm / first_beat come from the grid editor */
    float  lufs, lufs_loud;       /* integrated / loud-part (loudest 30 %) loudness, LUFS (LOUD_UNKNOWN: none) */
    float  lufs_top[4];           /* power mean of the loudest 50 / 30 / 20 / 10 % of 3 s windows */
    int    key;                   /* detected key: 0..11 major (root C..B), 12..23 minor, -1 unknown */
    float  key_conf;
    float  peak_db;               /* sample peak, dBFS */
} AnalysisResult;
#define LOUD_UNKNOWN (-200.f)
int       analyzer_finish(Analyzer *a, AnalysisResult *r);
/* key detection (key.c), fed by the analyser */
typedef struct KeyDet KeyDet;
KeyDet *keydet_new(int rate);
void    keydet_feed(KeyDet *k, float mono);
int     keydet_finish(KeyDet *k, float *confidence);
void    keydet_free(KeyDet *k);
int     key_parse(const char *notation);       /* Camelot, Open Key or note names -> key index, -1 */
int     key_camelot(int key);                  /* 1..12 */
void    key_name(int key, char *b, size_t n);  /* "8A  A min" */
void    key_short(int key, char *b, size_t n); /* "8A" */
void    key_music(int key, char *b, size_t n); /* "A minor" */
int     key_resolve(const char *tag, int detected);           /* tag or detected, per Settings */
void    key_label(const char *tag, int detected, char *b, size_t n);   /* "8A \xC2\xB7 A min" */
void      analyzer_free(Analyzer *a);

/* ---- decoding (decoder.c) ---------------------------------------------- */
typedef struct Decoder Decoder;
Decoder *decoder_open(const char *path, int out_rate);
/* the same from a file already in memory (not copied: keep data alive until
 * decoder_close); name only picks the format by its extension */
Decoder *decoder_open_mem(const void *data, size_t size, const char *name, int out_rate);
/* Continue reading at output frame out_frame (at out_rate). The audio that
 * follows sits at exactly the same sample positions as a decode from the
 * start, and differs from it by less than -90 dBFS (the format's pre-roll is
 * decoded and discarded here). 0 on success. */
int      decoder_seek(Decoder *d, int64_t out_frame);
/* output frames in the file, -1 when not known without decoding it */
int64_t  decoder_length(Decoder *d);
typedef struct {
    int seekable;          /* decoder_seek() works */
    int preroll_frames;    /* audio decoded and discarded per seek (output frames) */
    int needs_lowres;      /* pre-roll too long for a quick jump: use low-res backup audio */
} DecoderCaps;
DecoderCaps decoder_caps(const Decoder *d);
/* MP3: the seek table (built on the first seek, or loaded); other formats
 * need none and return 0. 0 on success. */
int      decoder_seek_table_save(Decoder *d, const char *file);
int      decoder_seek_table_load(Decoder *d, const char *file);
/* while *flag is set, a scan of the whole file (MP3 frame count and seek
 * table) stops at once and the seek fails; nothing half-built is kept */
void     decoder_set_cancel(Decoder *d, _Atomic int *flag);
/* a track's length in seconds without decoding it, from its header (MP3:
 * Xing/Info/VBRI frame count or the first frame's bitrate; FLAC: STREAMINFO;
 * M4A: its sample table) or, for WAV/AIFF, its size as 16-bit stereo at
 * 44.1 kHz; -1 when unknown. For the browser before the analysis. */
double   decoder_estimate_seconds(const char *path, long long file_bytes);
/* Reads up to max frames of stereo int16 at out_rate. Returns frames read,
 * 0 at end, -1 on error. */
int      decoder_read(Decoder *d, int16_t *out, int max);
void     decoder_close(Decoder *d);
/* after reading to the end: 1 when the file is damaged (bad frames, or less
 * audio than its header promised; MP3 cannot tell), 0 when it decoded clean */
int      decoder_damaged(const Decoder *d);
int      is_audio_file(const char *name);
void     read_tags(const char *path, char *title, size_t tn, char *artist, size_t an, char *key, size_t kn);
void     library_tags(const char *path, char *title, size_t tn, char *artist, size_t an, char *key, size_t kn);

Track   *track_load(const char *path, int rate, const char *cache_dir, int want_stems);   /* async */
unsigned track_next_serial(void);
void     track_retain(Track *t);
void     track_release(Track *t);

/* decoded frames readable from frame f on, within its chunk (at most max); 0 none */
static inline int track_run(const Track *t, int64_t f, int max) {
    if (f < 0 || (f >> CHUNK_SHIFT) >= MAX_CHUNKS) return 0;
    uint64_t v = atomic_load_explicit(&((Track *)t)->valid[f >> CHUNK_SHIFT], memory_order_acquire);
    int lo = (int)(v & 0xffffffffu), hi = (int)(v >> 32), o = (int)(f & CHUNK_MASK);
    if (o < lo || o >= hi) return 0;
    return hi - o < max ? hi - o : max;
}
static inline int track_has(const Track *t, int64_t f) { return track_run(t, f, 1); }
/* decode thread only: chunk ci holds frames [lo, hi) (set the pointer first) */
static inline void track_publish(Track *t, int ci, int lo, int hi) {
    atomic_store_explicit(&t->valid[ci], (uint64_t)(uint32_t)lo | (uint64_t)(uint32_t)hi << 32, memory_order_release);
}

static inline float track_sample(const Track *t, int64_t frame, int ch) {
    if (frame < 0) return 0.f;
    if (t->stem) {
        int64_t ready = atomic_load_explicit(&((Track *)t)->frames_ready, memory_order_acquire);
        return frame < ready ? stems_mix_sample(t, frame, ch) : 0.f;
    }
    if (!track_has(t, frame)) return 0.f;
    const int16_t *c = t->chunk[frame >> CHUNK_SHIFT];
    return c[((frame & CHUNK_MASK) << 1) + ch] * (1.0f / 32768.0f);
}

/* ---- cache (track.c) --------------------------------------------------- */
/* Grid indices may be negative before the first audible beat. */
static inline int grid_beat_in_bar(long k, int phase) {
    return (int)((k % 4 + phase + 4) % 4);
}
void grid_apply_override(const char *dir, const char *path, AnalysisResult *r);
int  cache_load(const char *cache_dir, const char *path, AnalysisResult *r);   /* applies a grid override */
int  cache_load_raw(const char *cache_dir, const char *path, AnalysisResult *r);
void cache_save(const char *cache_dir, const char *path, const AnalysisResult *r);
/* where a track's low-res backup audio is kept (next to its analysis) */
void cache_lowres_file(const char *cache_dir, const char *path, char *out, size_t n);
void cache_seek_file(const char *cache_dir, const char *path, char *out, size_t n);
void cache_mark_used(const char *file);     /* set its date to now (the cleanup keeps files used lately) */
/* grid editor overrides: <cache>/<hash>.grid, kept apart from the analysis
 * cache so re-analysis never overwrites a hand-made grid */
int  grid_override_load(const char *cache_dir, const char *path, double *bpm, double *first_beat);
void grid_override_save(const char *cache_dir, const char *path, double bpm, double first_beat);
void grid_override_clear(const char *cache_dir, const char *path);
/* decode check: <cache>/<hash>.chk next to the analysis cache;
 * load: -1 not checked yet, 0 clean, 1 damaged */
int  check_mark_load(const char *cache_dir, const char *path);
void check_mark_save(const char *cache_dir, const char *path, int bad);

/* ---- DSP pieces (engine.c) --------------------------------------------- */
typedef struct { float ic1[2], ic2[2]; float cut, cur_cut; int mode; } Svf;

#define WS_N   1024
#define WS_HS  512
#define WS_TOL 384
#define SHIFT_TAPS 16
typedef struct {
    float  tail[WS_HS * 2];       /* overlap from the previous grain */
    float  out[(WS_HS + SHIFT_TAPS) * 2]; /* previous grain tail for key shift */
    double fraction;
    int    out_avail, out_read;
    double in_pos;                /* nominal input position, frames */
    int64_t prev_start;           /* start of the previous grain */
    int    primed;
} Wsola;

/* ---- stick FX (fx.c) ---------------------------------------------------- */
enum { FX_OFF, FX_LPF, FX_HPF, FX_ECHO, FX_REVERB, FX_ROLL, FX_GATE, FX_CRUSH, FX_FLANGER, FX_NOISE, NFX };
extern const char *FX_NAMES[NFX], *FX_SHORT[NFX];
#define FL_MAX 1024
typedef struct FxSlot {
    int    type;                  /* effect the state belongs to */
    float  amt, peak, tail, send;
    int    clear_pos;             /* lazy echo-buffer clear, -1 when done */
    float  f_ic[2][2][2], f_cut, f_fade;                 /* filters */
    float *eb; int ew; float ed, elp[2];                 /* echo */
    float  ed_old, exf, e_div, e_pend, target; int e_cnt;
    float *rb; int rc_len[4], rc_pos[4], ra_len[2][2], ra_pos[2][2]; float rc_lp[4];   /* reverb */
    float *ro; int r_state, r_len, r_pos, r_cap; float r_div, r_xf, r_last[2]; double r_slot;  /* roll */
    double g_ph; float g_env;                            /* gate */
    float  c_hold[2], c_ph;                              /* crush */
    float  fl[2][FL_MAX]; int fw; double lfo;            /* flanger */
    uint32_t rng; float n_ic[2];                         /* noise */
} FxSlot;
void  fx_init(FxSlot *s, int rate);
void  fx_process(FxSlot *s, int type, float amount, float *buf, int n, double bpm, double phase0, int rate);
float fx_filter_hz(int type, float amount);
float fx_division(float amount);

/* ---- decks & mixer (engine.c) ------------------------------------------ */
#define NHOTCUES 8
typedef struct { float b0, b1, b2, a1, a2, z1, z2; } Biquad2;   /* float TDF-II biquad */

typedef struct {
    double hot[8], end[8], memory[10], out[10];
    unsigned mask;
    int count;
} CueBank;
void cues_load(const char *,const char *,CueBank *);
void cues_save(const char *,const char *,const CueBank *,int);
typedef struct Deck {
    int     id;                   /* 0 = A, 1 = B */
    Track  *track;

    double  pos;                  /* frames */
    int     playing;
    double  tempo;                /* pitch fraction, e.g. 0.025 = +2.5 % */
    double  range;                /* 0.08, 0.16, 0.50 */
    int     keylock;

    float   jog;                  /* stick, -1..1 */
    _Atomic int spin_req;         /* UI: bump to start a backspin (playing decks only) */
    int     spin_seen, spin;      /* audio thread: last request handled, spin running */
    float   spin_t, spin_v0;      /* seconds into the spin, speed it started from */
    float   filter;               /* net stick FX for display / idle checks: fx_amt[0] - fx_amt[1] */
    float   fx_amt[2];            /* stick FX amounts 0..1: [0] the UP effect, [1] the DOWN effect
                                     (independent, so one can be locked while the other is played) */
    float   volume;               /* channel fader 0..1 */

    double  cue;                  /* frames */
    int     cue_preview;          /* playing only while CUE is held */
    double  hotcue[NHOTCUES];     /* seconds, < 0 = empty; saved per track (hotcue_save) */

    CueBank cues;
    int last_hot, manual_in, slip, slipping, vinyl, reverse;
    int key_shift;
    double slip_pos;
    int     loop_on;
    double  loop_start, loop_end; /* frames */
    float   loop_beats;           /* length chosen for the next loop */

    int     sync;
    int     play_wait;            /* quantized PLAY armed: starts on the lead deck's beat */
    double  pll;                  /* phase-lock rate correction */
    float   phase_err;            /* beats, for the meter */

    /* dsp state, audio thread only */
    Svf     svf;
    Wsola   ws;
    int     ws_active;
    float   vu;                   /* peak since the UI last read it */
    float   declick;              /* short fade after a jump */
    /* late join (long tracks): a jump to audio that is not decoded yet keeps
     * the old position playing and lands at join_target + the time since
     * join_t0 once it is decoded -- no gap, beat phase kept */
    int     join_pending;
    double  join_target;          /* frames */
    int64_t join_t0;              /* g_eng.clock at the jump */
    int64_t join_ask;             /* g_eng.clock of the last decode request for the landing point */
    double  join_speed;           /* speed the landing point moves at (frames per frame) */
    int     play_latch;           /* PLAY pressed before the position was decoded */
    _Atomic int join_n;           /* landings so far (the log reads the last one) */
    /* low-res backup audio playing while full quality is not decoded */
    int     lr_active;
    LowresCursor lr_cur;
    int64_t lr_t0;                /* g_eng.clock when it started */
    _Atomic int lr_n; double lr_log_ms;
    _Atomic int lr_starts;        /* low-res episodes started (the test log reads lr_t0) */
    double  join_log_target, join_log_pos, join_log_late_ms;
    double  cur_speed;            /* source frames per output frame, 0 when still */

    /* a client's copy of the host's track, kept in its place by deck_follow() */
    int     follow;
    double  follow_err;           /* how far behind it is, averaged, seconds */

    FxSlot  fx[2];                /* 0 stick up, 1 stick down */

    /* 3-band EQ (isolator): knobs 0..1, 0.5 = 0 dB, 0 = kill, 1 = +6 dB */
    float   eq[3];                /* HI, MID, LOW -- written by MIDI / UI */
    int     eq_kill[3];
    float   eq_g[3];              /* smoothed band gains, audio thread */
    float   eq_s[7][2][2];        /* 7 SVF stages x [ch] x [ic1, ic2] */
    float   eq_w;                 /* 0 = untouched input, 1 = EQ path (20 ms fades) */
    int     eq_idle;              /* frames spent flat while active */

    /* HPF lock: a fixed high-pass latched on/off from the pad */
    int     hpf_lock;
    float   hpf_wet;              /* ramps 0..1 so engaging never clicks */
    float   hp_ic1[2], hp_ic2[2];

    /* gain stage (deck input, before the EQ): auto-gain + the GAIN knob */
    float   trim_db;              /* GAIN knob, dB (-12..+12) -- written by pad / MIDI */
    float   ag_cur, trim_cur;     /* audio thread: applied auto dB, smoothed knob dB */
    float   g_lin;                /* audio thread: linear gain at the end of the last block */
    const Track *ag_trk;          /* audio thread: track the auto value belongs to */
    float   ag_ui, gain_ui;       /* published: auto dB, total dB */

    /* stems: level and mute per stem -- written by pad / MIDI; the audio
     * thread glides stem_g towards vol * !mute (Settings > Stems > mute fade) */
    float   stem_vol[NSTEMS];     /* 0..1, 1 = as split */
    int     stem_mute[NSTEMS];
    float   stem_g[NSTEMS];       /* audio thread */

    /* published for the UI after every audio block (seqlock in Engine) */
    double  ui_pos, ui_speed;
    _Atomic int jumps;            /* bumped on every discontinuity */
} Deck;

typedef struct Engine {
    SDL_AudioDeviceID dev;
    int     rate;
    int     block;
    int     float_out;
    Deck    deck[2];
    double peer_bpm, peer_time, peer_phase;
    int peer_playing;
    float   xfade;                /* 0 = A only, 1 = B only */
    int     quantize;
    float   master_vu;
    _Atomic int underruns;
    double  cb_load;              /* callback time / block time */
    /* offline rendering */
    int     offline;
    /* settings */
    float   hpf_hz;               /* HPF lock cutoff */
    float   master_gain;          /* linear, the manual master gain (Settings / mapping) */
    float   master_db;            /* the same in dB */
    /* deck auto-gain (Settings > Gain & loudness) */
    int     ag_on, ag_mode, ag_live, ag_trim_mode;    /* mode: AGM_*; live 0 glide, 1 wait; trim: TRIM_* */
    float   ag_target, ag_boost, ag_cut;              /* LUFS, dB, dB (cut > 0) */
    /* master auto-gain: a slow leveler on the summed decks, gated so quiet
     * passages and silence never pull it up */
    int     mg_on, mg_speed;
    float   mg_target, mg_boost, mg_cut;
    float   mg_auto;              /* audio thread: current auto dB (published) */
    float   mg_lufs;              /* audio thread: master short-term loudness before the master gain (published) */
    float   mg_g;                 /* audio thread: linear master gain at the end of the last block */
    float   lim_knee;             /* soft limiter knee, linear (0.8 = -1.9 dBFS) */
    Biquad2 mg_kw[2][2];          /* audio thread: K-weighting [ch][stage] */
    double  mg_acc; int mg_n;     /* audio thread: 100 ms mean-square accumulator */
    float   mg_ring[30]; int mg_ri, mg_rn;
    int     xcurve;               /* crossfader curve, see XCURVE_NAMES */
    float   xf_s;                 /* smoothed crossfader position (audio thread) */
    _Atomic int fx_type[2][2];    /* UI / remote selection read by audio callback */
    int     play_quant;           /* PLAY quantized while SYNC is on */
    int     stem_fade;            /* STEM_FADE_*: how fast a stem mutes / comes back */
    /* audio routing (see engine_routing_apply) */
    int     out_mode, pair_swap;
    atomic_int preview_route;    /* 0 normal, 1 A, 2 B, 3 busy, 4 unavailable */
    int     out_channels;         /* channels of the master device as opened */
    int     master_mono;
    int     pfl[2];               /* headphone cue per deck */
    float   pfl_g[2];             /* ramped PFL gains (audio thread) */
    float   cue_mix;              /* 0 cue only .. 1 master only */
    int     hp_auto;              /* 1: no deck cue on -> headphones play the master */
    float   hp_mix;               /* headphones: smoothed cue/master blend (1 = master), audio thread */
    float   cue_level;
    int     master_delay_ms;      /* TWO DEVICES: delay the master to line up with the headphones */
    SDL_AudioDeviceID cue_dev;
    int     cue_float;
    char    dev_name[256], cue_name[256];      /* what is actually open ("" = default) */
    /* grid editor preview: plays one track at its own speed with a click on
     * every grid beat (UI writes ed_*, the audio thread plays it) */
    Track  *ed_track;
    double  ed_pos;               /* frames */
    int     ed_playing, ed_metro;
    long    ed_last_beat;
    float   ed_ck_env, ed_ck_ph, ed_ck_inc;
    double  ed_ui_pos;
    _Atomic int ed_jumps;
    /* UI clock: deck ui_pos/ui_speed valid at ui_time (seconds) */
    _Atomic unsigned ui_seq;
    double  ui_time;
    int64_t clock;                /* output frames rendered (audio thread) */
} Engine;

extern Engine g_eng;

enum { OUT_STEREO, OUT_SPLIT, OUT_QUAD, OUT_TWO, OUT_DECK_QUAD, OUT_DECK_TWO, NOUTMODES };
static inline int split_decks(int mode) { return mode==OUT_DECK_QUAD || mode==OUT_DECK_TWO; }
extern const char *OUT_MODE_NAMES[NOUTMODES];
int     engine_open(int want_rate, int block, int offline);
void    engine_set_sync(int ms);  /* TWO DEVICES: > 0 delays the master, < 0 the headphones */
/* (re)open the output device(s) for the routing settings; keeps the rate */
void    engine_routing_apply(const char *master_dev, const char *cue_dev);
const float *engine_cue_buffer(void);               /* cue mix of the last render */
void    engine_arrange(float *dst, const float *m, const float *c, int frames, int ch);
void    engine_close(void);
void    engine_render(float *out, int frames);      /* stereo interleaved */
void    engine_lock(void);
#define NXCURVES 5
extern const char *XCURVE_NAMES[NXCURVES];
void    xfade_gains(int curve, float x, float *a, float *b);
void    engine_unlock(void);

/* deck commands -- call from the UI thread */
void    deck_load(Deck *d, Track *t);
void    deck_play(Deck *d);
void    deck_cue_down(Deck *d);
void    deck_cue_up(Deck *d);
void    deck_sync_toggle(Deck *d);
void    deck_sync_align_remote(void); /* CDJ-style snap when WiFi master changes */
void    deck_loop_toggle(Deck *d);
void    deck_loop_scale(Deck *d, float factor);
void    deck_keylock_toggle(Deck *d);
void    deck_tempo_nudge(Deck *d, double delta);    /* user tempo change */
void    deck_tempo_reset(Deck *d);
void    deck_beat_jump(Deck *d, double beats);
void    deck_seek_seconds(Deck *d, double s);
/* A client's copy of the track on the host's deck: play it where the host is
 * (`host` as in remote_decks, `seconds` its position now). Call it for every
 * state that arrives; without any the copy plays on. `late`: the state was held
 * up, by at most so many seconds, and `seconds` may be that far behind. */
void    deck_follow(Deck *d, const Deck *host, double seconds, double late);
void    deck_follow_stop(Deck *d, int keep_playing);
void    deck_hpf_toggle(Deck *d);
void    deck_hotcue(Deck *d, int i);                /* empty: set it here; set: jump there and play */
void    deck_hotcue_clear(Deck *d, int i);
int     hotcue_load(const char *dir, const char *path, double *cues);   /* NHOTCUES seconds, < 0 empty */
void    hotcue_save(const char *dir, const char *path, const double *cues);
float   eq_band_gain(float knob);                   /* 0..1 knob -> linear gain */
float   autogain_db(const Track *t);                /* auto-gain for this track, dB (0 when off / unknown) */
void    deck_trim(Deck *d, float db);               /* GAIN knob, clamped to +-12 dB */
void    master_manual(float db);                    /* manual master gain, clamped to -12 .. +6 dB */
const char *track_cache_dir(void);
int     gain_override_load(const char *dir, const char *path, float *db);   /* a track's remembered manual GAIN */
void    gain_override_save(const char *dir, const char *path, float db);
/* smooth display position in frames (UI thread only) */
double  deck_display_pos(int k, double now);
double  editor_display_pos(double now);             /* frames */
int     deck_ready(const Deck *d);                  /* has a track with frames */
int     deck_has_grid(const Deck *d);
double  deck_bpm(const Deck *d);                    /* effective, 0 if unknown */
double  deck_seconds(const Deck *d);
double  deck_length(const Deck *d);
double  deck_beat_phase(const Deck *d);             /* beats since grid origin */
const char *deck_message(void);                     /* last command feedback */

/* ---- library (library.c) ----------------------------------------------- */
typedef struct {
    char   path[1024];
    char   rel[512];              /* path under the music dir */
    char   title[256], artist[256], key[16];
    int    key_det;               /* detected key, -1 none */
    double bpm, duration;
    int    state;                 /* 0 pending, 2 being analysed, 1 analysed, -1 failed */
    int    user_grid;             /* grid edited by hand */
    int    kind;                  /* LIB_TRACK, LIB_DIR (a sub-folder), LIB_UP (the parent folder) */
    int    stems;                 /* stems found next to it */
    long long fsize;              /* file size, bytes (disc play: too big to hold in RAM) */
    int    lr_checked;            /* the library looked whether it wants low-res backup audio made */
    double est_dur;               /* length from the file's header or size (seconds, -1 unknown) until the analysis has it */
    int    damaged;               /* 1 would not open or decoded with errors, 0 clean, -1 not checked, -2 being checked */
    char   album[128], genre[64]; /* ID3 TALB / TCON (browser columns) */
    float  lufs;                  /* integrated loudness from the analysis cache, 0 = unknown */
} LibEntry;
enum { LIB_TRACK, LIB_DIR, LIB_UP };

typedef struct {
    char      root[1024];         /* the folder on screen ("" = the drive list on Windows) */
    char      cache[1024];
    LibEntry *e;
    int       n, ntracks, ndirs;
    SDL_mutex *mu;
    SDL_Thread *worker;
    _Atomic int stop;
    _Atomic int pause;            /* set while a deck is loading */
    _Atomic int done;
    int       rate;
} Library;

extern Library g_lib;
/* A host library row for a remote client. bpm100 = BPM x 100 (0 unknown), key = detected
 * key index (-1 none, sent as 0xffffffff), dur = seconds, flags = RL_* | played index << 8.
 * All four are sent in network byte order. */
typedef struct { char title[96], artist[96], rel[256]; int kind; uint32_t bpm100, key, dur, flags; } RemoteLibEntry;
enum { RL_FAV = 1, RL_STEMS = 2, RL_GRID = 4, RL_DAMAGED = 8, RL_NEW = 16, RL_DISCPLAY = 32 };
extern Deck remote_decks[3];
extern unsigned library_revision;
int  library_scan_remote(const char *root, const char *cache, int rate,
                         RemoteLibEntry **out, char (**out_paths)[1024], int *count);
const char *library_played_path(int i);
int  library_row_discplay(const char *path, int duration);
void client_lib_refresh_discplay(void);
double remote_seconds(int side);
int link_remote_total(void);
int link_remote_tab(void);
int link_take_tab_request(void);
void link_remote_seek(int side, double seconds);
int  link_remote_library_count(void);
const RemoteLibEntry *link_remote_library_entry(int i);
void link_remote_library_request(int i, int deck);
int  link_remote_library_request_deck(void);
int  link_remote_library_take_request(void);
void link_remote_command(int command, float argument);
int  link_remote_library_request_client(void);
enum { LINK_CMD_PLAY=1, LINK_CMD_CUE_DOWN, LINK_CMD_CUE_UP, LINK_CMD_JUMP,
       LINK_CMD_SYNC, LINK_CMD_RESET, LINK_CMD_PFL, LINK_CMD_MT, LINK_CMD_HPF, LINK_CMD_HOT,
       LINK_CMD_SCALE, LINK_CMD_TEMPO, LINK_CMD_QUANTIZE, LINK_CMD_LOOP,
       LINK_CMD_GRID_OPEN, LINK_CMD_GRID_BUTTON, LINK_CMD_GRID_CLOSE,
       LINK_CMD_GRID_SEEK, LINK_CMD_GRID_HOT_SET, LINK_CMD_GRID_HOT_DELETE,
       LINK_CMD_SEEK, LINK_CMD_TAB,
       /* what a client edited on its copy, with the number of the track as in
        * SEEK. A grid is its BPM and then its first downbeat; a hot cue is the
        * slot and its seconds, < 0 to delete it. */
       LINK_CMD_EDIT_BPM, LINK_CMD_EDIT_FIRST, LINK_CMD_EDIT_HOT };
void remote_grid_open(const char *path);
int editor_local_preview_active(void);
void remote_grid_button(int encoded);
/* The last track LOADed from here, and whether the host's deck holds it: 1, 0,
 * or -1 when that is not known (no link, or nothing received yet). */
unsigned link_remote_copy_serial(void);
int  link_remote_copy_state(void);
const char *link_remote_copy_rel(void);
unsigned link_remote_copy_track(void);
void link_remote_edit(int command,double v);                    /* for that track */
void link_remote_edit_new(void);                                /* the next one is new, not a repeat */
int  link_remote_edit_answered(void);                           /* the host's state is from after it */
double link_answer_late(double rtt);
int  link_remote_sample(int side,double *seconds,double *late);   /* 1 = a new state, once */
void remote_copy_start(int host);
void remote_copy_stop(void);
void remote_copy_set_cache(const char *cache);
void remote_copy_request(const struct sockaddr_in *peer,int slot,int index,unsigned revision,int deck);
int  remote_copy_take(char *path,size_t n,int *deck);
int  link_remote_copy_path(int slot,int index,unsigned revision,char *out,size_t n);
/* per-client library for multiplayer host */
void client_lib_navigate(int j, const char *path);
void client_lib_tab(int j, int tab);
void client_lib_clear_all(void);
int  client_lib_count(int j);
unsigned client_lib_revision(int j);
const RemoteLibEntry *client_lib_entry(int j, int i);
const char *client_lib_path(int j, int i);
const char *od2_music_dir(void);
float mapping_jog(int k);
void link_sticks(int k, float *jog, float fx[2]);
void imported_grid_save(const char *,const char *,double,double);
int rekordbox_open(const char *,LibEntry *(*)(const char *,const char *,int));
void library_open(const char *root, const char *cache, int rate);
void library_close(void);
/* the low-res settings changed: look again which tracks want a copy made
 * (restarts the background worker when it had finished) */
void library_wake(void);
void library_reopen(const char *root);   /* browse another folder */
/* ---- lists (playlist.c): playlists, PREPARE, favorites ----------------------------
 * Every list is an M3U8 file in data/playlists/. PREPARE is Quick.m3u8 (the 1.5
 * Quick playlist). Favorites (folders and tracks) are data/favorites.txt. */
#define PREP_LIST "Quick"
void playlist_init(const char *data_dir, const char *music_root);
int  playlist_add(const char *path, const char *title);     /* to PREPARE; 0 already there */
int  playlist_export(const char *list);                     /* <list>.json + <list>-rekordbox.xml */
int  plist_count(void);                                     /* user playlists (not PREPARE), in the user's order */
const char *plist_name(int i);
int  plist_find(const char *name);
int  plist_create(const char *want, char *out, size_t n);   /* unique name; index or -1 */
int  plist_rename(int i, const char *name);
int  plist_delete(int i);
int  plist_duplicate(int i);
void plist_move(int i, int dir);                            /* reorder the playlists themselves */
const char *plist_last(void);                               /* last list a track was added to */
int  list_read(const char *list, char ***paths);            /* paths (relocated when moved); free with list_free */
void list_free(char **paths, int n);
int  list_write(const char *list, char **paths, int n);
int  list_add(const char *list, const char *path);          /* 1 added, 0 already there, -1 error */
int  list_remove(const char *list, const char *path);
int  list_contains(const char *list, const char *path);
int  list_count(const char *list);
int  fav_is(const char *path);
int  fav_toggle(const char *path, int folder);              /* 1 now a favorite, 0 not */
int  fav_count(void);
const char *fav_get(int i, int *folder);
void xml_remember(const char *path);                        /* rekordbox XML files opened, for PLAYLISTS */
int  xml_count(void);
const char *xml_get(int i);
/* browser views: g_lib.root is a folder or one of these */
#define VROOT_FAV   "@d4a/favorites"
#define VROOT_PLS   "@d4a/playlists"
#define VROOT_PREP  "@d4a/prepare"
#define VROOT_HIST  "@d4a/history"
#define VROOT_PL    "@d4a/pl/"          /* + playlist name */
#define VROOT_NEW   "@d4a/new"          /* the NEW PLAYLIST row */
enum { VIEW_FOLDER, VIEW_FAV, VIEW_PLS, VIEW_PL, VIEW_PREP, VIEW_HIST };
int  library_view_of(const char *root);
int  library_view(void);                                    /* of g_lib.root */
const char *library_list_name(void);                        /* the list on screen (VIEW_PL / VIEW_PREP), else NULL */
void library_filter(const char *q);                         /* keep only rows matching q (search) */
void library_remove_row(int i);
void library_swap_rows(int i, int j);
int  library_folder_tracks(const char *dir, char ***paths); /* audio files in a folder (not sub-folders) */
void library_tags_ext(const char *path, char *album, size_t an, char *genre, size_t gn);
extern char g_lib_filter[64];
void library_parent(const char *dir, char *out, size_t n);   /* "" at the top */
void library_note(const char *path, const AnalysisResult *r);
void library_set_grid(const char *path, double bpm, int user_grid);
void library_set_damaged(const char *path, int bad);      /* marks the browser row and remembers it */
enum { SORT_NAME, SORT_TITLE, SORT_ARTIST, SORT_BPM, SORT_BPM_DESC, SORT_KEY, SORT_LENGTH, SORT_UNPLAYED, NSORT };
extern const char *SORT_NAMES[NSORT];
void library_sort(int mode);                 /* re-sort the folder on screen (folders stay first) */
void library_data_dir(const char *data);     /* loads per-folder ranges and this set's played tracks */
int  folder_range(const char *dir, char *from, size_t n);   /* BPM range index for a folder; from = folder it comes from */
void folder_range_set(const char *dir, int k);
int  library_played(const char *path);       /* 0, or its place in this set's play order (1 = first) */
int  library_played_count(void);
void library_mark_played(const char *path);
void library_clear_played(void);

/* ---- grid editor (editor.c) -------------------------------------------- */
typedef struct {
    int    open;
    Track *t;
    double orig_bpm, orig_fb;
    int orig_phase;
    int    orig_user, have_orig;
    double anchor;                /* seconds: BPM changes pivot on this beat, <0 none */
    float  zoom;                  /* seconds across the main waveform */
    int    user_grid;             /* current grid is a hand edit */
    int    dirty;                 /* not yet written to disk */
    double dirty_at;
    int    parked;                /* moved to the cue once analysis arrived */
    CueBank cues;
    int    cues_dirty;
    Uint32 hot_clear_until;          /* confirmation window for CLEAR ALL */
    int    remote;                /* opened by a remote client -- hide on host display */
} Editor;
extern Editor g_ed;
void   editor_open(const char *path, const char *cache_dir);
void   editor_close(void);
void   editor_poll(void);         /* every frame */
double editor_pos(void);          /* seconds, as displayed */
void   editor_seek(double seconds);
void   editor_seek_beats(int beats);
void   editor_toggle_play(void);
void   editor_shift_ms(double ms);
void   editor_bpm_set(double bpm);
void   editor_set_downbeat(void);
void   editor_snap_to_hit(void);
void   editor_beat_here(void);
void   editor_round_bpm(void);
void   editor_revert(void);
void   editor_auto(void);
void   editor_hotcue(int slot);
void   editor_hotcue_delete(int slot);
void   editor_hotcue_clear_all(void);
/* a track's grid, for every deck that has it; the editor's own edits go this way too */
void   editor_set_grid(Track *t, double bpm, double first_beat, int bar_phase);
/* host: an edit from a client, for the track on deck d; saved like one made here */
void   editor_client_grid(Deck *d, double bpm, double downbeat);
void   editor_client_hotcue(Deck *d, int slot, double seconds);
/* client: edits on the copy belong to the host's track (main.c sends them) */
void   client_edit_grid(double bpm, double downbeat);
void   client_edit_hotcue(int slot, double seconds);
int    editor_bar_beat(double s, int *bar, int *beat); /* 0 before the grid */

/* ---- pad buttons (named by the label printed on the R36 Ultra) ---------- */
enum { B_A, B_B, B_X, B_Y, B_L1, B_R1, B_L2, B_R2, B_SELECT, B_START, B_L3, B_R3,
       B_UP, B_DOWN, B_LEFT, B_RIGHT, B_COUNT };
extern const char *BNAME[B_COUNT];

/* ---- button & MIDI mapping (mapping.c) ---------------------------------- */
enum {
    ACT_NONE,
    ACT_A_CUE, ACT_A_PLAY, ACT_A_SYNC, ACT_A_LOOP, ACT_A_LOOP_X2, ACT_A_LOOP_HALF,
    ACT_A_KEYLOCK, ACT_A_HPF, ACT_A_TEMPO0, ACT_A_JUMP_FWD, ACT_A_JUMP_BACK, ACT_A_PFL,
    ACT_A_KILL_HI, ACT_A_KILL_MID, ACT_A_KILL_LOW, ACT_A_EQ_RESET,
    ACT_A_GAIN_UP, ACT_A_GAIN_DOWN, ACT_A_GAIN_RESET,
    ACT_B_CUE, ACT_B_PLAY, ACT_B_SYNC, ACT_B_LOOP, ACT_B_LOOP_X2, ACT_B_LOOP_HALF,
    ACT_B_KEYLOCK, ACT_B_HPF, ACT_B_TEMPO0, ACT_B_JUMP_FWD, ACT_B_JUMP_BACK, ACT_B_PFL,
    ACT_B_KILL_HI, ACT_B_KILL_MID, ACT_B_KILL_LOW, ACT_B_EQ_RESET,
    ACT_B_GAIN_UP, ACT_B_GAIN_DOWN, ACT_B_GAIN_RESET,
    ACT_XF_LEFT, ACT_XF_RIGHT, ACT_XF_A, ACT_XF_B, ACT_XF_CENTRE,
    ACT_ZOOM_IN, ACT_ZOOM_OUT, ACT_QUANTIZE, ACT_BROWSER,
    ACT_MASTER_UP, ACT_MASTER_DOWN, ACT_MASTER_RESET,
    /* continuous: MIDI faders / knobs only */
    ACT_XFADER, ACT_A_VOL, ACT_B_VOL, ACT_A_FX, ACT_B_FX, ACT_A_TEMPO, ACT_B_TEMPO, ACT_CUE_MIX, ACT_CUE_VOL,
    ACT_A_EQ_HI, ACT_A_EQ_MID, ACT_A_EQ_LOW, ACT_B_EQ_HI, ACT_B_EQ_MID, ACT_B_EQ_LOW,
    ACT_A_GAIN, ACT_B_GAIN, ACT_MASTER_GAIN,
    /* stems (added in 1.2; buttons, then MIDI faders) */
    ACT_A_STEM_VOC, ACT_A_STEM_DRM, ACT_A_STEM_BAS, ACT_A_STEM_INS, ACT_A_STEMS_ALL,
    ACT_B_STEM_VOC, ACT_B_STEM_DRM, ACT_B_STEM_BAS, ACT_B_STEM_INS, ACT_B_STEMS_ALL,
    ACT_A_STEM_VOC_VOL, ACT_A_STEM_DRM_VOL, ACT_A_STEM_BAS_VOL, ACT_A_STEM_INS_VOL,
    ACT_B_STEM_VOC_VOL, ACT_B_STEM_DRM_VOL, ACT_B_STEM_BAS_VOL, ACT_B_STEM_INS_VOL,
    ACT_JUMP_SMALL, ACT_JUMP_BIG, ACT_RELOOP, ACT_MIXER, ACT_BANK,
    ACT_HOT1, ACT_HOT2, ACT_HOT3, ACT_HOT4, ACT_HOT5, ACT_HOT6, ACT_HOT7, ACT_HOT8, ACT_PITCH_DOWN, ACT_PITCH_UP,
    ACT_A_PITCH_DOWN, ACT_A_PITCH_UP, ACT_B_PITCH_DOWN, ACT_B_PITCH_UP,
    ACT_SYNC_MASTER,
    ACT_SLIP, ACT_VINYL, ACT_ROLL, ACT_REVERSE, ACT_LOOP_IN, ACT_LOOP_OUT, ACT_MEM_SAVE, ACT_MEM_PREV, ACT_MEM_NEXT, ACT_MEM_DELETE, ACT_HOT_CLEAR,
    ACT_SHIFT_DOWN, ACT_SHIFT_UP, ACT_SHIFT_RESET, ACT_REV_TOGGLE, ACT_SLIP_REV,
    ACT_A_JOG, ACT_B_JOG, ACT_A_JOG64, ACT_B_JOG64,
    ACT_MIX_MODE,
    NACT
};
typedef struct { uint8_t type, ch, num; } MidiBind;      /* type 0 none, 1 note, 2 CC */
/* four pad layers: plain, SELECT held, START held, FN held (handhelds with an
 * FN key; TAB on a keyboard) */
enum { LAYER_PLAIN, LAYER_SELECT, LAYER_START, LAYER_FN, NLAYERS };
extern const char *LAYER_PREFIX[NLAYERS];                 /* "", "SELECT + ", "START + ", "FN + " */
extern int      g_pad_map[NLAYERS][B_COUNT];
int         mapping_layer_used(int layer);                /* any button on that layer */
extern MidiBind g_midi_map[NACT];
extern float    g_midi_fx[2];                             /* MIDI FX knobs, -1..1 */
const char *action_name(int act);
int         action_deck(int act);                         /* 0 A, 1 B, -1 neither */
int         action_continuous(int act);
void        mapping_defaults(void);
void        mapping_load(const char *data_dir);
void        mapping_save(void);
void        mapping_pad_press(int btn, int layer);        /* deck screen */
void        mapping_pad_release(int btn);
int         mapping_held_action(int btn);                 /* action a held button triggered */
int         mapping_action_held(int act);                 /* any mapped pad or MIDI source is held */
int         mapping_pad_of(int act, int *layer, int *btn);/* first pad binding, 0 if none */
int         mapping_hotcue_slot(int layer, int btn);
int         mapping_assign_pad(int act, int layer, int btn, char *msg, size_t n);
void        mapping_clear(int act, char *msg, size_t n);
int         mapping_midi_poll(void);                      /* every frame; bytes handled */
const char *mapping_midi_device(void);
void        mapping_midi_learn(int act);                  /* -1 stops */
int         mapping_midi_learning(void);
void        midi_bind_text(const MidiBind *m, char *b, size_t n);
void        mapping_midi_inject(const uint8_t *b, int n);     /* tests */

/* ---- UI (ui.c) --------------------------------------------------------- */
typedef struct {
    int   browser;                /* browser overlay open */
    int   sel;                    /* selected library row */
    int   scroll;
    int   select_held;
    int   start_held;             /* the START layer is in use (START down and another button pressed) */
    int   fn_held;                /* FN is down: the FN layer */
    int   fn_key;                 /* this device has an FN key the app can read */
    int   kb_hints;               /* hint bar shows keyboard keys (last input was the keyboard) */
    int   reanalyse;              /* the BPM range changed: re-analyse when Settings closes */
    int   relayout;               /* Text size changed: lay the screen out again */
    int   fx_lock[2][2];          /* [deck][0 up, 1 down] stick FX locked (stick + SELECT) */
    int   hc_bank[2];             /* HOT CUE mode stick: -1 rest, 0 up (cues 1-4), 1 down (cues 5-8) */
    float fx_lock_val[2][2];      /* the locked amounts, 0..1 */
    float zoom;                   /* seconds visible in the deck waveforms */
    char  toast[160];
    Uint32 toast_until;
    float fps;
    int   show_pad_debug;
    char  pad_debug[96];
    float vu[2], vu_peak[2];
    int   settings;               /* settings page open (from the browser) */
    int   set_sel;
    int   set_scroll;             /* first visible settings row */
    int   set_tab;                /* browser-style settings category tab */
    int   mixer_open, hot_open, bank, mix_sel;
    int   mixmode;                /* double deck: mixer mode (shoulders pick, sticks set) */
    int   mixmode_sel[2];         /* each deck's selected strip control, see mixmode_control() */
    int   sub;                    /* settings submenu: 0 none, 1 mapping, 2 audio */
    int   sub_sel, sub_scroll;
    int   map_wait;               /* waiting for a pad button to assign */
    Uint32 map_wait_until;
    int   map_confirm;
    uint8_t pad_held[20];           /* physical pad state for pressed-button feedback */
    Uint32 splash_until;             /* shared three-second startup splash */
    int   tab;                    /* browser tab: 0 FOLDERS 1 FAVORITES 2 PLAYLISTS 3 PREPARE 4 HISTORY */
    char  fav_base[1024];         /* a favorite folder opened from FAVORITES (LEFT there goes back) */
} UiState;
/* browser dialogs (main.c runs them, ui.c draws them) */
enum { BD_NONE, BD_MENU, BD_PICK, BD_KEYS, BD_CONFIRM, BD_COLS, BD_SORT };
enum { BDF_SUB = 1, BDF_DANGER = 2, BDF_CHECK = 4, BDF_OFF = 8, BDF_ONOFF = 16, BDF_ON = 32, BDF_GOOD = 64 };
typedef struct { char label[96]; char hint[24]; int act, flag; } BdItem;
typedef struct {
    int    open;                  /* BD_* */
    char   title[128], sub[160];
    BdItem it[40]; int n, sel, scroll;
    char   text[64]; int kr, kc;  /* on-screen keyboard: text, key row / column */
    int    purpose;               /* what the keyboard / confirm is for */
    int    move;                  /* MOVE: the held row, -1 none */
    char   move_path[1024];       /* the held track, for B (cancel) */
} BrowserDlg;
extern BrowserDlg g_bd;
#define BD_KEYROWS 4
#define BD_KEYCOLS 10
extern const char *BD_KEYMAP[BD_KEYROWS];
/* mouse hit areas recorded while the browser is drawn */
enum { HIT_NONE, HIT_TAB, HIT_CLOSE, HIT_SETTINGS, HIT_ROW, HIT_HDR, HIT_SIDE, HIT_ITEM, HIT_KEY, HIT_KEYACT, HIT_PAGE, HIT_OUTSIDE };
int  ui_browser_hit(int x, int y, int *arg);
const char *ui_browser_side_path(int i);
int  ui_browser_rows(void);           /* rows on screen (page size) */

/* ---- settings (main.c) -------------------------------------------------- */
typedef struct {
    int skin;                     /* 0 REGULAR, 1 DESKTOP 95, 2 FRUTIGER AERO (palette and wave: at the end) */
    int fps;                      /* 30 / 60 */
    int hpf_hz;
    int headroom_db;              /* manual master gain, dB (-12 .. +6) -- named for the 1.0 setting it replaces */
    int keylock_default;
    int range_pct;                /* 8, 16, 50 */
    int quantize;
    int show_stats;
    int zoom_default;             /* seconds */
    int xcurve;
    int fx[2][2];                 /* [deck][0 stick up, 1 stick down] */
    int play_quant;               /* 0 off, 1 quantized while SYNC is on */
    int sync_lock;                /* 0 AUTO (half/double), 1 LOCK (1:1 only) */
    int out_mode, master_mono, cue_mix, cue_level;      /* percent for mix / level */
    int hp_auto;                  /* headphones play the master while no deck cue is on */
    int hp_sync;                  /* TWO DEVICES, ms: > 0 delays the master, < 0 the headphones */
    int cue_margin;               /* ms of spare headphone buffer (TWO DEVICES) */
    int bpm_range;                /* tempo analysis range: 0 AUTO, k = (50 + 10k) .. 2x that BPM */
    char out_dev[256], cue_dev[256];                    /* "" = system default */
    int ag_on;                    /* deck auto-gain */
    int ag_target;                /* LUFS, -23 .. -8 */
    int ag_mode;                  /* AGM_* */
    int ag_boost;                 /* dB, 0 .. 6 */
    int ag_cut;                   /* dB, 3 .. 24 */
    int ag_live;                  /* 0 glide while playing, 1 wait until the deck stops */
    int ag_trim_mode;             /* TRIM_*: the manual deck GAIN */
    int mg_on, mg_target, mg_boost, mg_cut, mg_speed;   /* master auto-gain: LUFS, dB, dB, 0 slow 1 medium 2 fast */
    int lim_knee_db;              /* soft limiter knee, dBFS: -1, -2, -3, -6 */
    int sort;                     /* browser sort, SORT_* */
    int key_src;                  /* key shown: 0 tag first, else detected; 1 detected only */
    /* stems */
    int stems_on;                 /* load stems when a track has them */
    int stem_fade;                /* STEM_FADE_* */
    int stem_keep;                /* 0 every stem back on for a new track, 1 mutes stay on the deck */
    /* layout: only what is drawn -- every function keeps working */
    int lay_stem_faders;          /* stem faders in place of the EQ on a stem deck */
    int lay_eq;                   /* HI / MID / LOW bars */
    int lay_hints;                /* the two hint lines (cheat sheet) at the bottom of the deck screen */
    int lay_lanes;                /* a stem deck's waveform split into stem lanes */
    /* look: skin (above), its colour palette, the waveform colour set */
    int palette;                  /* index in the skin's list (ui_palette_name) */
    int wave;                     /* 0 match the palette, else a set (ui_wave_name) */
    int backdrop;                 /* FRUTIGER AERO background: BACKDROP_* */
    int single, hide_mixer;
    float jump_beats;
    int role, session, sharing, wireless, dj_player; /* wireless retained for legacy config; always 0 */
    int wifi_topology; /* 0 two-player, 1 host, 2 Deck A client, 3 Deck B client */
    int dvs_format, dvs_abs, dvs_deck;
    int midi_clock_out;     /* MIDI Clock output: 0 off, 1 on */
    int dual, placement;  /* 0 off, 1 twin, 2 library. Placement bitmask of hidden mixers */
    int quant_div;
    /* dual-screen presentation. */
    int dual_view;         /* reserved for the detailed dual-display submenu */
    int pair_swap;
    char deck_dev[2][256], quad_dev[256];
    int text_size;         /* Layout > Text size: 0 normal, 1 large, 2 largest (screen_pick) */
    int lay_mirror;        /* Layout: deck B's EQ / stem faders mirror deck A's (HI next to GAIN on both sides) */
    int hc_mode[2];               /* [deck] stick up / down: 0 FX, 1 HOT CUES (stick + START) */
    int bcols;                    /* browser columns, BC_* bits */
    int list_sort;                /* sort inside playlists / PREPARE / HISTORY: 0 list order, else SORT_* + 1 */
    int prep_autoremove;          /* a played track leaves PREPARE */
    /* Settings > Audio cache (long tracks; acache.h) */
    int acache_pre_s;             /* jump points pre-decoded +- this many seconds (1..30) */
    int acache_window_s;          /* decoding window, seconds (2:00 .. what memory allows, 15 s steps) */
    int acache_lowres;            /* low-res backup audio: ACACHE_LOWRES_OFF / _DISC / _ALL */
    int acache_lowres_bg;         /* the library makes low-res backup audio in the background (default on) */
    int acache_off;               /* caching off: every track decoded into RAM in full (needs ACACHE_OFF_MIN_MB free) */
    int client_cue_output;        /* library-sharing client sends the temporary cue to its selected physical output */
} Settings;
enum { BC_ARTIST = 1, BC_BPM = 2, BC_KEY = 4, BC_TIME = 8, BC_ALBUM = 16, BC_GENRE = 32, BC_LUFS = 64, BC_TAGS = 128, BC_FILE = 256 };
#define BC_DEFAULT (BC_ARTIST | BC_BPM | BC_KEY | BC_TIME | BC_ALBUM | BC_GENRE | BC_TAGS)
#define NBCOLS 9
int settings_row_height(int n);
#define DVS_ROWS 6
void dvs_stop(void);
void dvs_quit(void);
int dvs_render(Deck *,int,double *);
const char *dvs_name(int);
void dvs_value(int,char *,size_t);
void dvs_change(int,int);
#define LINK_ROWS 9
#define GUIDE_BINS 800
typedef struct {
    unsigned char wave[GUIDE_BINS];
    char title[96], artist[96], key[16];
    CoverArt cover;
    double when, bpm, phase;
    int playing, valid, detected_key, key_shift;
} BeatGuide;
extern BeatGuide peer_guide;
void guide_select(const char *path, const char *name);
void guide_clear(void);
int link_master(void);
int link_external(void);
void link_toggle_master(void);
int link_decode_beat(const unsigned char *,int,int,double *);
void link_audio(float *pcm,int frames);
int mixer_count(void);
int mixer_allowed(int i);
float mixer_value(int i);
void mixer_set(int i,float v);
int link_active(void);
int link_connected(void);
void link_stop(void);
void link_tick(double now);
const char *link_name(int i);
void link_value(int i,char *s,size_t n);
void link_change(int i,int dir);

/* ---- MIDI Clock sync (mapping.c) ---------------------------------------- */
double  midi_clock_bpm(void);       /* 0 when no clock running */
int     midi_clock_running(void);   /* clock pulses arriving */
void    midi_clock_reset(void);
void    midi_clock_send_tick(double now);  /* generate outgoing clock */
void    midi_clock_send_open(void);
void    midi_clock_send_close(void);

extern int map_single;
void mapping_action(int a, int down);
void ui_screen(int screen);
void ui_drop_second(void);
void player_click(int x, int y, int down);
void player_drag(int x);
int ui_wave_hit(int x, int y, double *span);
void deck_perform(Deck *,int,int);
void deck_hot(Deck *d, int slot);
void deck_reloop(Deck *d);
extern Settings g_set;
/* Layout mode 3 is double-deck on the host and single-deck on its assigned
 * handheld clients. Mode 4 (DOUBLE DECK MULTIPLAYER) is double-deck on both
 * host and clients: every device sees both decks, clients control remotely. */
static inline void configure_host_layout(void) {
    if (g_set.single!=3 && g_set.single!=4) return;
    g_set.sharing=3;
    g_set.dj_player=0;
    /* iPhone uses the desktop window and storage paths. It is still a
     * controller. Repair HOST saved by earlier phone builds on load. */
    if (g_set.wifi_topology < 2)
        g_set.wifi_topology = g_desktop && !g_touch ? 1 : 2 + g_set.role;
}
static inline int library_host(void) {
    return g_set.sharing==3 && g_set.wifi_topology==1;
}
static inline int remote_library_client(void) {
    return g_set.sharing==3 && !library_host() &&
           (g_set.wifi_topology>=2 || ((!g_desktop || g_touch) && g_set.role));
}
/* True on any device that owns and serves the shared library: the
 * three-device host (topology 1) or, in the legacy two-device mode, the
 * role-0 player (device A).  library_host() alone misses the two-device
 * case, where wifi_topology stays 0 and the deck B device is the only
 * remote client. */
static inline int serves_library(void) {
    return g_set.sharing==3 && !remote_library_client();
}
static inline int layout_single_deck(void) {
    return g_set.single==1 || g_set.single==2 ||
           (g_set.single==3 && g_set.wifi_topology!=1);
}
static inline int layout_single_multiplayer(void) {
    return g_set.single==2 || (g_set.single==3 && g_set.wifi_topology!=1);
}
static inline int layout_double_multiplayer(void) {
    return g_set.single==4 && g_set.wifi_topology!=1;
}
static inline int assigned_deck_b(void) {
    return layout_single_multiplayer() && (g_set.sharing==3 && g_set.wifi_topology ?
        g_set.wifi_topology==3 : g_set.role);
}
enum { STEM_FADE_SHORT, STEM_FADE_QUARTER, STEM_FADE_HALF, STEM_FADE_BEAT, STEM_FADE_2BEATS, NSTEMFADE };
extern const char *STEM_FADE_NAMES[NSTEMFADE];
enum { AGM_WHOLE, AGM_TOP50, AGM_TOP30, AGM_TOP20, AGM_TOP10, NAGM };
enum { TRIM_PER_TRACK, TRIM_RESET, TRIM_STAYS, NTRIM };
/* Settings rows, in the order the list shows them (settings.c draws and
 * changes them by these names). To add a setting:
 *   1. put its SET_ name here where it should appear in the list,
 *   2. settings.c: its label in NAMES[], its value text in settings_value(),
 *      what LEFT / RIGHT do in settings_change(), a load / save key, and a
 *      default at the end of g_set (and a field at the end of Settings),
 *   3. anything the engine or UI must pick up goes in apply().
 * Rows that open a page of their own (Gain, Stems, Layout ...) set g_ui.sub
 * in settings_change() and get a draw_*_page() in ui.c. */
enum {
    /* Pages are intentionally first in the settings screen; Sync is the
     * primary submenu users need when bringing two players together. */
    SET_LINK, SET_LAYOUT, SET_MAPPING, SET_AUDIO, SET_GAIN, SET_STEMS, SET_DVS, SET_CREDITS,
    SET_SKIN, SET_PALETTE, SET_WAVE, SET_BACKDROP,          /* look */
    SET_FPS, SET_HPF, SET_MASTER_GAIN, SET_KEYLOCK, SET_RANGE, SET_QUANTIZE, SET_QUANT_DIV, SET_STATS, SET_ZOOM, SET_XCURVE,
    SET_FX_AU, SET_FX_AD, SET_FX_BU, SET_FX_BD,              /* stick FX: deck A / B, stick up / down -- keep these four together */
    SET_PLAY_QUANT, SET_SYNC_LOCK,
    SET_PLAYED, SET_KEYSRC,
    SET_BPM_RANGE,                     /* the folder on screen (folder_range) */
    SET_ACACHE,                        /* page: Audio cache (long tracks, memory) */
    NSETTINGS
};
/* stems and layout submenu rows (settings.c) */
#define NSTEMROWS 3
#define NLAYOUTROWS 14
const char *stem_row_name(int i);
void        stem_row_value(int i, char *buf, size_t n);
void        stem_row_change(int i, int dir);
const char *layout_row_name(int i);
void        layout_row_value(int i, char *buf, size_t n);
void        layout_row_change(int i, int dir);
int         deck_stem_mode(int k);     /* the deck plays stems (deck has them and they loaded) */
/* Mixer mode (double deck): the shoulders pick one control of each deck's
 * strip, top to bottom like a mixer channel, and the sticks set it (ui.c). */
enum { MIXC_HI, MIXC_MID, MIXC_LOW, MIXC_VOC, MIXC_DRM, MIXC_BAS, MIXC_INS, MIXC_VOL };
int         mixmode_count(int k);      /* deck k's controls: HI MID LOW (or its stems), then VOL */
int         mixmode_control(int k, int i);   /* the i-th (clamped), MIXC_* */
const char *settings_name(int i);
const char *settings_tab_name(int tab);
int         settings_tab_count(void);
int         settings_tab_of(int setting);
int         settings_is_cue_level(int setting);
int         settings_visible_count(void);
int         settings_row_at(int row);
void        settings_value(int i, char *buf, size_t n);
void        settings_change(int i, int dir);
void        settings_save(void);
void        settings_load(const char *data_dir);
int         ui_settings_row_at(int y);
void        ui_settings_hover(int y);
/* audio cache submenu rows (settings.c), g_ui.sub == 9 */
#define NACACHEROWS 5
#define ACACHE_OFF_MIN_MB 3072         /* free memory needed to switch caching off */
const char *acache_row_name(int i);
void        acache_row_value(int i, char *buf, size_t n);
void        acache_row_change(int i, int dir);
void        acache_apply(void);        /* settings changed: tell the loaded tracks' caches */
int         acache_max_window(void);   /* largest window (s) the memory allows now */
AcacheSettings acache_current(void);
void        acache_tick(void);
void        sdtest_start(const char *music_dir);   /* SD card test in the background (sdtest.c), once */
SdResult    sdtest_result(void);
extern _Atomic int g_loaders;           /* decks loading (library.c) */
/* a long track whose file is larger than a deck may hold in RAM plays from the
 * SD card ("disc play"; budget from the last acache_tick) */
int         acache_is_discplay(long long file_bytes, double length_s);
/* the same for a track already known to be windowed (also with caching off,
 * when there is not the memory to decode it in full) */
int         acache_file_too_big(long long file_bytes);
/* a track of this size and length will want low-res backup audio when it is
 * loaded (Settings > Audio cache); needs_lowres from decoder_caps() */
int         acache_wants_lowres(long long file_bytes, double length_s, int needs_lowres);
/* what Settings > Audio cache shows below its rows */
typedef struct {
    AcacheBytes need[2];       /* per deck: its loaded long track, or the reference */
    long free_mb;              /* -1 unknown */
    int  reference[2];         /* need[k] uses the 2 h reference track (no long track loaded on deck k) */
    int  max_window_s;
    long long disc_over;       /* files larger than this play from the SD card (-1: no limit known) */
    char sd_line[128];         /* "SD card  read .. MB/s · seek .." or measuring... */
    char jump_line[3][128];    /* long tracks in RAM / disc play / with low-res audio */
    int  jump_warn[3];         /* show in the warning colour */
} AcacheStatus;
void        acache_status(AcacheStatus *st);
/* gain & loudness submenu rows (settings.c) */
#define NGAINROWS 14
const char *gain_row_name(int i);
void        gain_row_value(int i, char *buf, size_t n);
void        gain_row_change(int i, int dir);
void        gain_apply(void);
/* audio routing submenu rows (settings.c) */
#define NAUDIO 11
int audio_row_count(void);
int audio_row_height(void);
const char *audio_row_name(int i);
void        audio_row_value(int i, char *buf, size_t n);
void        audio_row_change(int i, int dir);
void        audio_apply_routing(void);

extern UiState g_ui;
/* tempo analysis range (analysis.c): 0 = AUTO, else the lowest BPM of a one-octave range
 * (results land in lo .. 2*lo); set from Settings, read by the analysis threads */
extern _Atomic int g_bpm_lo;
#define NBPMRANGES 9
int  ui_init(SDL_Renderer *r);
void ui_draw(SDL_Renderer *r);
void ui_toast(const char *fmt, ...);
void ui_toast_for(Uint32 ms, const char *fmt, ...);   /* the same, shown ms long */
void ui_apply_look(void);                 /* g_set.skin / palette / wave */
void ui_backdrop_lost(void);              /* SDL_RENDER_TARGETS_RESET: repaint the background */
#define NSKINS 3
#define NWAVESETS 8
extern const char *SKIN_NAMES[NSKINS];
int  ui_palette_count(int skin);
const char *ui_palette_name(int skin, int p);
const char *ui_wave_name(int w);
void ui_legacy_skin(int old, int *skin, int *pal);   /* 1.1 "skin = n" */
int  ui_legacy_index(int skin, int pal);             /* -1: no 1.1 equivalent */
int  ui_palette_follow(int from_skin, int from_pal, int to_skin);
enum { BACKDROP_GRADIENT, BACKDROP_BUBBLES, BACKDROP_PILLS, BACKDROP_BEACH, BACKDROP_UNDERWATER, BACKDROP_SMILEY, NBACKDROPS };
extern const char *BACKDROP_NAMES[NBACKDROPS];

/* misc */
double now_seconds(void);
void   od2_log(const char *fmt, ...);

#endif
