/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Stems: four parts of a track (vocals, drums, bass, other) split on a
 * computer beforehand -- the handheld only plays them.
 *
 * Where they are found, for "Track.mp3":
 *   Track.stems/vocals.wav, drums.wav, bass.wav, other.wav   (what Demucs writes)
 *   Track (Vocals).wav, Track - Drums.flac, Track_bass.mp3 ... (UVR, Logic and others)
 * mp3 / flac / wav, any mix. Two stems are enough (vocals + instrumental from
 * a 2-stem split: "instrumental" counts as the other stem).
 *
 * Memory: every device is treated as a 1 GB one. The stems replace the track
 * in memory (4x a plain track), all decoded audio together stays under
 * STEM_MEM_MAX_MB, and where Linux tells us how much memory is free, loading
 * never leaves the system less than STEM_MEM_RESERVE_MB.
 *
 * Alignment: a stem file can start a little earlier or later than the track
 * file (MP3 encoder delay, padding from the splitter). The offset is measured
 * once by correlating the first 30 s of both and cached; stems that do not
 * match the track at all are not used. */
#define _GNU_SOURCE
#include "od2.h"
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>

const char *STEM_SHORT[NSTEMS] = { "VOC", "DRM", "BAS", "INS" };
const char *STEM_LONG[NSTEMS]  = { "vocals", "drums", "bass", "other" };
_Atomic long long g_pcm_bytes;
_Atomic long long g_pcm_peak;
_Atomic long long g_acache_spent;

/* names a stem goes by (lower case), per stem */
static const char *const SYN[NSTEMS][7] = {
    { "vocals", "vocal", "vox", "voice", "acapella", "a cappella", NULL },
    { "drums", "drum", "percussion", "beat", NULL },
    { "bass", NULL },
    { "other", "instrumental", "inst", "melody", "music", "instruments", NULL },
};

static int syn_match(const char *s, size_t n) {
    for (int k = 0; k < NSTEMS; k++)
        for (int j = 0; SYN[k][j]; j++)
            if (strlen(SYN[k][j]) == n && !strncasecmp(s, SYN[k][j], n)) return k;
    return -1;
}

static size_t stem_noext(const char *name) {
    const char *dot = strrchr(name, '.');
    return dot && dot != name ? (size_t)(dot - name) : strlen(name);
}

int stems_is_folder(const char *name) {
    size_t l = strlen(name);
    return l > 6 && !strcasecmp(name + l - 6, ".stems");
}

int stems_suffix(const char *name, size_t *base_len) {
    if (!is_audio_file(name)) return -1;
    size_t n = stem_noext(name);
    /* strip a closing bracket, then find the word before it */
    size_t e = n;
    while (e > 0 && (name[e - 1] == ')' || name[e - 1] == ']' || name[e - 1] == ' ')) e--;
    size_t s = e;
    while (s > 0 && (isalpha((unsigned char)name[s - 1]) || name[s - 1] == ' ')) s--;
    /* the word may contain a space ("a cappella"); try the longest first */
    for (size_t st = s; st < e; st++) {
        if (st > s && name[st - 1] != ' ') continue;
        int k = syn_match(name + st, e - st);
        if (k < 0) continue;
        size_t b = st;                                   /* separators before the word */
        while (b > 0 && strchr(" -_.([", name[b - 1])) b--;
        if (b == st || b == 0) continue;                 /* no separator, or nothing before */
        if (base_len) *base_len = b;
        return k;
    }
    return -1;
}

int stems_find(const char *track_path, char out[NSTEMS][1024]) {
    if (!out) return 0;
    for (int k = 0; k < NSTEMS; k++) out[k][0] = 0;
    char dir[1024]; snprintf(dir, sizeof dir, "%s", track_path);
    char *sl = strrchr(dir, '/'), *bs = strrchr(dir, '\\'); if (bs > sl) sl = bs;
    const char *file = sl ? sl + 1 : dir;
    char base[512]; snprintf(base, sizeof base, "%s", track_path + (file - dir));
    base[stem_noext(base)] = 0;
    if (sl) *sl = 0; else snprintf(dir, sizeof dir, ".");
    int mask = 0;

    /* 1: <base>.stems/<stem>.<ext> */
    char sd[1100]; snprintf(sd, sizeof sd, "%s/%s.stems", dir, base);
    DIR *d = opendir(sd);
    if (d) {
        struct dirent *de;
        while ((de = readdir(d))) {
            if (de->d_name[0] == '.' || !is_audio_file(de->d_name)) continue;
            size_t n = stem_noext(de->d_name);
            int k = syn_match(de->d_name, n);
            if (k < 0) { size_t bl; k = stems_suffix(de->d_name, &bl); }   /* "Track (Vocals).wav" inside it */
            if (k < 0 || (mask & 1 << k)) continue;
            snprintf(out[k], 1024, "%s/%s", sd, de->d_name);
            mask |= 1 << k;
        }
        closedir(d);
    }
    /* 2: <base><sep><stem>.<ext> next to the track */
    d = opendir(dir);
    if (d) {
        size_t blen = strlen(base);
        struct dirent *de;
        while ((de = readdir(d))) {
            if (de->d_name[0] == '.') continue;
            size_t bl; int k = stems_suffix(de->d_name, &bl);
            if (k < 0 || (mask & 1 << k) || bl != blen || strncasecmp(de->d_name, base, blen)) continue;
            snprintf(out[k], 1024, "%s/%s", dir, de->d_name);
            mask |= 1 << k;
        }
        closedir(d);
    }
    int count = 0; for (int k = 0; k < NSTEMS; k++) count += mask >> k & 1;
    return count >= 2 ? mask : 0;
}

long mem_available_mb(void) {
    const char *fake = getenv("OD2_MEMAVAIL_MB");      /* tests: a small device (minus the audio decoded so far) */
    if (fake && *fake) return atol(fake) - (long)((atomic_load(&g_pcm_bytes) + atomic_load(&g_acache_spent)) >> 20);
#if defined(__linux__)
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f) return -1;
    char line[128]; long kb = -1;
    while (fgets(line, sizeof line, f)) if (sscanf(line, "MemAvailable: %ld kB", &kb) == 1) break;
    fclose(f);
    return kb < 0 ? -1 : kb / 1024;
#else
    return -1;
#endif
}

float stems_mix_sample(const Track *t, int64_t f, int ch) {
    int ci = (int)(f >> CHUNK_SHIFT), off = (int)((f & CHUNK_MASK) << 1) + ch;
    int s = 0;
    for (int k = 0; k < NSTEMS; k++) { const int16_t *c = t->stem[k][ci]; if (c) s += c[off]; }
    return s * (1.0f / 32768.0f);
}

/* ---- alignment ------------------------------------------------------------------ */
#define ALIGN_SECONDS 30
#define ALIGN_DEC     32               /* coarse search on 32x decimated audio */
#define ALIGN_MAXLAG  0.5              /* seconds either way */

/* first n frames as mono floats; returns frames read */
static int read_mono_head(const char *path, int rate, float *out, int n, float gain) {
    Decoder *d = decoder_open(path, rate);
    if (!d) return -1;
    int16_t buf[4096 * 2]; int got = 0;
    while (got < n) {
        int want = n - got < 4096 ? n - got : 4096;
        int r = decoder_read(d, buf, want);
        if (r <= 0) break;
        for (int i = 0; i < r; i++) out[got + i] += (buf[2 * i] + buf[2 * i + 1]) * (0.5f / 32768.f) * gain;
        got += r;
    }
    decoder_close(d);
    return got;
}

/* offset: stem frame (f + offset) plays with track frame f. Returns 1 when
 * the stems match the track, 0 when they do not, -1 on a read error. */
int stems_offset(const char *track_path, char sp[NSTEMS][1024], int mask, int rate, int *offset) {
    *offset = 0;
    int n = ALIGN_SECONDS * rate;
    float *a = calloc((size_t)n, sizeof(float)), *b = calloc((size_t)n, sizeof(float));
    if (!a || !b) { free(a); free(b); return -1; }
    int na = read_mono_head(track_path, rate, a, n, 1.f), nb = 0;
    for (int k = 0; k < NSTEMS; k++) if (mask >> k & 1) { int r = read_mono_head(sp[k], rate, b, n, 1.f); if (r > nb) nb = r; }
    int m = na < nb ? na : nb, res = -1;
    if (na <= 0 || nb <= 0 || m < rate * 2) goto out;
    /* coarse: box-filtered, decimated */
    int nd = m / ALIGN_DEC, ml = (int)(ALIGN_MAXLAG * rate / ALIGN_DEC);
    float *ad = malloc(sizeof(float) * nd), *bd = malloc(sizeof(float) * nd);
    for (int i = 0; i < nd; i++) {
        float sa = 0, sb = 0;
        for (int j = 0; j < ALIGN_DEC; j++) { sa += a[i * ALIGN_DEC + j]; sb += b[i * ALIGN_DEC + j]; }
        ad[i] = sa; bd[i] = sb;
    }
    double best = -1e30; int bl = 0;
    for (int L = -ml; L <= ml; L++) {
        int i0 = L < 0 ? -L : 0, i1 = L > 0 ? nd - L : nd;
        double s = 0;
        for (int i = i0; i < i1; i++) s += ad[i] * bd[i + L];
        if (s > best) { best = s; bl = L; }
    }
    free(ad); free(bd);
    /* fine: full rate around the coarse lag, over the loudest 4 s */
    int c = bl * ALIGN_DEC, win = 4 * rate, st = 0; double le = -1;
    for (int s0 = ALIGN_DEC * 2 + abs(c); s0 + win + abs(c) + ALIGN_DEC * 2 < m; s0 += rate) {
        double e = 0; for (int i = s0; i < s0 + win; i += 8) e += a[i] * a[i];
        if (e > le) { le = e; st = s0; }
    }
    if (le < 0) { st = abs(c) + ALIGN_DEC * 2; win = m - 2 * st; if (win < rate / 2) goto out; }
    double fb = -1e30, ea = 0, eb = 0; int fl = c;
    for (int L = c - ALIGN_DEC * 2; L <= c + ALIGN_DEC * 2; L++) {
        double s = 0;
        for (int i = st; i < st + win; i++) s += a[i] * b[i + L];
        if (s > fb) { fb = s; fl = L; }
    }
    for (int i = st; i < st + win; i++) { ea += a[i] * a[i]; eb += (double)b[i + fl] * b[i + fl]; }
    double r = ea > 0 && eb > 0 ? fb / sqrt(ea * eb) : 0;
    *offset = fl;
    res = r > 0.6;
    od2_log("stems: offset %d frames (%.1f ms), match %.2f%s", fl, 1000.0 * fl / rate, r, res ? "" : " -- not used");
out:
    free(a); free(b);
    return res;
}
