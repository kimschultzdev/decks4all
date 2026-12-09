/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* decks4all -- a two-deck DJ player for 720x720 handhelds.
 *
 * Threads:
 *   main      UI, input, rendering (30 fps)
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

#include <SDL2/SDL.h>
#include <stdint.h>
#include <stdatomic.h>

#define OD2_VERSION "1.2"

/* ---- layout ------------------------------------------------------------ */
/* The layout is drawn in logical pixels. 720x720 is the reference: there
 * everything is exactly as designed. Other screens get the same rows
 * stretched to their width, and the waveforms take the spare height
 * (screen_pick() in main.c). */
extern int g_sw, g_sh;
#define SCREEN_W g_sw
#define SCREEN_H g_sh
void screen_pick(int w, int h);

/* ---- PCM storage ------------------------------------------------------- */
/* Decoded audio lives in fixed chunks so the loader can keep appending while
 * the audio thread reads -- no realloc under a reader. Stereo int16 at the
 * output rate: 5.5 min = 58 MB. */
#define CHUNK_SHIFT   16
#define CHUNK_FRAMES  (1 << CHUNK_SHIFT)          /* 65536 frames */
#define CHUNK_MASK    (CHUNK_FRAMES - 1)
#define MAX_CHUNKS    2048                         /* ~50 min @ 44.1 kHz */

/* ---- analysis ---------------------------------------------------------- */
#define WAVE_CPS      150.0   /* waveform columns per second */
#define ENV_RATE      100.0   /* onset envelope rate, Hz */
#define FINE_RATE     1000.0  /* fine low-band envelope, Hz (beat refine) */
#define MAX_WAVE_COLS ((int)(WAVE_CPS * 60 * 50))

enum { BAND_LOW, BAND_MID, BAND_HIGH, NBANDS };

typedef struct Track {
    char     path[1024];
    char     title[256];
    char     artist[256];
    char     key[16];

    int      rate;                      /* == engine output rate */
    int16_t *chunk[MAX_CHUNKS];
    _Atomic int64_t frames_ready;       /* decoded, readable */
    _Atomic int     decode_state;       /* 0 running, 1 done, -1 failed */
    int64_t  total_frames;              /* valid once decode_state == 1 */

    uint8_t *wave;                      /* NBANDS bytes per column */
    _Atomic int wave_cols;              /* columns published */

    _Atomic int analysed;               /* bpm / grid valid */
    double   bpm;                       /* native tempo */
    double   first_beat;                /* seconds: a beat on the grid */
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

    _Atomic int cancel;
    SDL_Thread *thread;
    _Atomic int refs;                   /* freed when it drops to 0 */
} Track;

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

/* ---- decoding (track.c) ------------------------------------------------ */
typedef struct Decoder Decoder;
Decoder *decoder_open(const char *path, int out_rate);
/* Reads up to max frames of stereo int16 at out_rate. Returns frames read,
 * 0 at end, -1 on error. */
int      decoder_read(Decoder *d, int16_t *out, int max);
void     decoder_close(Decoder *d);
int      is_audio_file(const char *name);
void     read_tags(const char *path, char *title, size_t tn, char *artist, size_t an, char *key, size_t kn);

Track   *track_load(const char *path, int rate, const char *cache_dir, int want_stems);   /* async */
void     track_retain(Track *t);
void     track_release(Track *t);

static inline float track_sample(const Track *t, int64_t frame, int ch) {
    if (frame < 0) return 0.f;
    int64_t ready = atomic_load_explicit(&((Track *)t)->frames_ready, memory_order_acquire);
    if (frame >= ready) return 0.f;
    if (t->stem) return stems_mix_sample(t, frame, ch);
    const int16_t *c = t->chunk[frame >> CHUNK_SHIFT];
    return c[((frame & CHUNK_MASK) << 1) + ch] * (1.0f / 32768.0f);
}

/* ---- cache (track.c) --------------------------------------------------- */
int  cache_load(const char *cache_dir, const char *path, AnalysisResult *r);   /* applies a grid override */
int  cache_load_raw(const char *cache_dir, const char *path, AnalysisResult *r);
void cache_save(const char *cache_dir, const char *path, const AnalysisResult *r);
/* grid editor overrides: <cache>/<hash>.grid, kept apart from the analysis
 * cache so re-analysis never overwrites a hand-made grid */
int  grid_override_load(const char *cache_dir, const char *path, double *bpm, double *first_beat);
void grid_override_save(const char *cache_dir, const char *path, double bpm, double first_beat);
void grid_override_clear(const char *cache_dir, const char *path);

/* ---- DSP pieces (engine.c) --------------------------------------------- */
typedef struct { float ic1[2], ic2[2]; float cut, cur_cut; int mode; } Svf;

#define WS_N   1024
#define WS_HS  512
#define WS_TOL 384
typedef struct {
    float  tail[WS_HS * 2];       /* overlap from the previous grain */
    float  out[WS_HS * 2];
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
    double  cur_speed;            /* source frames per output frame, 0 when still */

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
    int     fx_type[2][2];        /* [deck][0 up, 1 down] */
    int     play_quant;           /* PLAY quantized while SYNC is on */
    int     stem_fade;            /* STEM_FADE_*: how fast a stem mutes / comes back */
    /* audio routing (see engine_routing_apply) */
    int     out_mode;             /* OUT_STEREO, OUT_SPLIT, OUT_QUAD, OUT_TWO */
    int     out_channels;         /* channels of the master device as opened */
    int     master_mono;
    int     pfl[2];               /* headphone cue per deck */
    float   pfl_g[2];             /* ramped PFL gains (audio thread) */
    float   cue_mix;              /* 0 cue only .. 1 master only */
    int     hp_auto;              /* 1: no deck cue on -> headphones play the master */
    float   hp_mix;               /* headphones: smoothed cue/master blend (1 = master), audio thread */
    float   cue_level;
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
} Engine;

extern Engine g_eng;

enum { OUT_STEREO, OUT_SPLIT, OUT_QUAD, OUT_TWO, NOUTMODES };
extern const char *OUT_MODE_NAMES[NOUTMODES];
int     engine_open(int want_rate, int block, int offline);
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
void    deck_loop_toggle(Deck *d);
void    deck_loop_scale(Deck *d, float factor);
void    deck_keylock_toggle(Deck *d);
void    deck_tempo_nudge(Deck *d, double delta);    /* user tempo change */
void    deck_tempo_reset(Deck *d);
void    deck_beat_jump(Deck *d, int beats);
void    deck_seek_seconds(Deck *d, double s);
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
void library_open(const char *root, const char *cache, int rate);
void library_close(void);
void library_reopen(const char *root);   /* browse another folder */
void library_parent(const char *dir, char *out, size_t n);   /* "" at the top */
void library_note(const char *path, const AnalysisResult *r);
void library_set_grid(const char *path, double bpm, int user_grid);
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
    int    orig_user, have_orig;
    double anchor;                /* seconds: BPM changes pivot on this beat, <0 none */
    float  zoom;                  /* seconds across the main waveform */
    int    user_grid;             /* current grid is a hand edit */
    int    dirty;                 /* not yet written to disk */
    double dirty_at;
    int    parked;                /* moved to the cue once analysis arrived */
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
    NACT
};
typedef struct { uint8_t type, ch, num; } MidiBind;      /* type 0 none, 1 note, 2 CC */
/* three pad layers: plain, SELECT held, START held */
enum { LAYER_PLAIN, LAYER_SELECT, LAYER_START, NLAYERS };
extern const char *LAYER_PREFIX[NLAYERS];                 /* "", "SELECT + ", "START + " */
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
int         mapping_pad_of(int act, int *layer, int *btn);/* first pad binding, 0 if none */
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
    int   kb_hints;               /* hint bar shows keyboard keys (last input was the keyboard) */
    int   reanalyse;              /* the BPM range changed: re-analyse when Settings closes */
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
    int   sub;                    /* settings submenu: 0 none, 1 mapping, 2 audio */
    int   sub_sel, sub_scroll;
    int   map_wait;               /* waiting for a pad button to assign */
    Uint32 map_wait_until;
    int   map_confirm;
} UiState;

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
    int out_mode, master_mono, cue_mix, cue_level;      /* percent for mix / level */
    int hp_auto;                  /* headphones play the master while no deck cue is on */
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
    int hc_mode[2];               /* [deck] stick up / down: 0 FX, 1 HOT CUES (stick + START) */
} Settings;
extern Settings g_set;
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
    SET_SKIN, SET_PALETTE, SET_WAVE, SET_BACKDROP,          /* look */
    SET_FPS, SET_HPF, SET_MASTER_GAIN, SET_KEYLOCK, SET_RANGE, SET_QUANTIZE, SET_STATS, SET_ZOOM, SET_XCURVE,
    SET_FX_AU, SET_FX_AD, SET_FX_BU, SET_FX_BD,              /* stick FX: deck A / B, stick up / down -- keep these four together */
    SET_PLAY_QUANT,
    SET_GAIN,                          /* opens Gain & loudness (g_ui.sub 4) */
    SET_PLAYED, SET_KEYSRC,
    SET_BPM_RANGE,                     /* the folder on screen (folder_range) */
    SET_STEMS,                         /* g_ui.sub 5 */
    SET_LAYOUT,                        /* g_ui.sub 6 */
    SET_MAPPING, SET_AUDIO, SET_CREDITS,                     /* g_ui.sub 1, 2, 3 */
    NSETTINGS
};
/* stems and layout submenu rows (settings.c) */
#define NSTEMROWS 3
#define NLAYOUTROWS 4
const char *stem_row_name(int i);
void        stem_row_value(int i, char *buf, size_t n);
void        stem_row_change(int i, int dir);
const char *layout_row_name(int i);
void        layout_row_value(int i, char *buf, size_t n);
void        layout_row_change(int i, int dir);
int         deck_stem_mode(int k);     /* the deck plays stems (deck has them and they loaded) */
const char *settings_name(int i);
void        settings_value(int i, char *buf, size_t n);
void        settings_change(int i, int dir);
void        settings_save(void);
void        settings_load(const char *data_dir);
/* gain & loudness submenu rows (settings.c) */
#define NGAINROWS 14
const char *gain_row_name(int i);
void        gain_row_value(int i, char *buf, size_t n);
void        gain_row_change(int i, int dir);
void        gain_apply(void);
/* audio routing submenu rows (settings.c) */
#define NAUDIO 9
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
