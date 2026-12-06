/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Platform layer: everything that differs between Linux handhelds, Linux
 * desktops, Windows and macOS lives here, so the rest of the code is plain C
 * plus SDL2.
 *
 *   folders        plat_mkdir, plat_replace_file, plat_data_dir, plat_music_dir
 *   threads        plat_lower_thread (background analysis / library scan)
 *   mode           plat_desktop: 0 when started by the PortMaster launcher
 *   MIDI input     plat_midi_open / plat_midi_read / plat_midi_close
 *                    Linux   ALSA raw-MIDI device files (/dev/snd/midiC*D*)
 *                    Windows WinMM (midiIn*), bytes queued from its callback
 *                    macOS   CoreMIDI, every source connected to one port
 *
 * MIDI backends only deliver raw MIDI bytes; parsing, learning and actions
 * are in mapping.c. To add a platform, implement the four plat_midi_*
 * functions (or leave the stubs at the bottom: the app then simply has no
 * MIDI) and the folder helpers.
 */
#define _GNU_SOURCE
#include "od2.h"
#include "plat.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32)
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#  include <mmsystem.h>
#  include <direct.h>
#elif defined(__APPLE__)
#  if !defined(OD2_NO_MIDI)
#    include <CoreMIDI/CoreMIDI.h>
#  endif
#  include <unistd.h>
#else
#  include <fcntl.h>
#  include <glob.h>
#  include <unistd.h>
#  include <sys/resource.h>
#  include <sys/syscall.h>
#endif

/* ---- mode ----------------------------------------------------------------------- */
int plat_desktop(void) {
    /* The PortMaster launcher always exports OD2_DATA (and the pad layout);
     * started any other way we behave like a desktop app. OD2_DESKTOP=0/1 forces it. */
    const char *f = getenv("OD2_DESKTOP");
    if (f && *f) return atoi(f) != 0;
    return getenv("OD2_DATA") == NULL;
}

/* ---- folders -------------------------------------------------------------------- */
int plat_mkdir(const char *path) {
#if defined(_WIN32)
    return _mkdir(path);
#else
    return mkdir(path, 0755);
#endif
}

int plat_replace_file(const char *tmp, const char *dst) {
#if defined(_WIN32)
    /* rename() refuses to overwrite on Windows */
    if (MoveFileExA(tmp, dst, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return 0;
    remove(tmp); return -1;
#else
    if (rename(tmp, dst) == 0) return 0;
    unlink(tmp); return -1;
#endif
}

void plat_data_dir(char *out, size_t n) {
    /* desktop: the per-user app folder
     *   Windows  %APPDATA%\decks4all
     *   macOS    ~/Library/Application Support/decks4all
     *   Linux    ~/.local/share/decks4all  */
    char *p = SDL_GetPrefPath("", "decks4all");
    if (!p) { snprintf(out, n, "./data"); return; }
    size_t l = strlen(p);
    while (l && (p[l - 1] == '/' || p[l - 1] == '\\')) p[--l] = 0;
    snprintf(out, n, "%s", p); SDL_free(p);

    /* builds before the rename kept their files in decks4all/OpenDeck 2 Tracks:
     * move settings, mapping, music folder and analysis cache up one level */
    char old[1100], a[1200], b[1200]; struct stat st;
    snprintf(old, sizeof old, "%s/OpenDeck 2 Tracks", out);
    snprintf(a, sizeof a, "%s/settings.conf", out);
    if (stat(old, &st) != 0 || stat(a, &st) == 0) return;
    static const char *const keep[] = { "settings.conf", "mapping.conf", "music_dir.txt", "cache" };
    for (int i = 0; i < 4; i++) {
        snprintf(a, sizeof a, "%s/%s", old, keep[i]);
        snprintf(b, sizeof b, "%s/%s", out, keep[i]);
        if (stat(a, &st) == 0 && stat(b, &st) != 0) rename(a, b);
    }
}

void plat_music_dir(char *out, size_t n) {
#if defined(_WIN32)
    const char *h = getenv("USERPROFILE");
    snprintf(out, n, "%s\\Music", h && *h ? h : ".");
#else
    const char *h = getenv("HOME");
    snprintf(out, n, "%s/Music", h && *h ? h : ".");
#endif
}

/* the top of the folder tree on Windows: one entry per drive letter */
int plat_drives(char (*out)[8], int max) {
#if defined(_WIN32)
    DWORD m = GetLogicalDrives(); int n = 0;
    for (int i = 0; i < 26 && n < max; i++) if (m & (1u << i)) snprintf(out[n++], 8, "%c:/", 'A' + i);
    return n;
#else
    (void)out; (void)max; return 0;
#endif
}

/* ---- threads -------------------------------------------------------------------- */
void plat_lower_thread(int niceness) {
    SDL_SetThreadPriority(SDL_THREAD_PRIORITY_LOW);
#if defined(__linux__)
    /* SDL's LOW is not enough on 4 small cores: also renice this thread so
     * analysis never competes with the audio and render threads */
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), niceness);
#else
    (void)niceness;
#endif
}

/* ---- MIDI: byte queue shared by the callback-based backends ------------------- */
#if defined(OD2_NO_MIDI)
#  define OD2_MIDI_NONE 1                           /* build without MIDI (any platform) */
#endif

#if !defined(OD2_MIDI_NONE) && (defined(_WIN32) || defined(__APPLE__))
#define MQ 4096                                      /* power of two */
static uint8_t g_mq[MQ];
static _Atomic unsigned g_mq_w, g_mq_r;
static _Atomic int g_m_gone;
static void mq_push(const uint8_t *b, int n) {        /* MIDI thread (single producer) */
    unsigned w = atomic_load_explicit(&g_mq_w, memory_order_relaxed);
    unsigned r = atomic_load_explicit(&g_mq_r, memory_order_acquire);
    for (int i = 0; i < n && w - r < MQ; i++) g_mq[w++ & (MQ - 1)] = b[i];
    atomic_store_explicit(&g_mq_w, w, memory_order_release);
}
static int mq_pop(uint8_t *b, int max) {               /* UI thread (single consumer) */
    unsigned r = atomic_load_explicit(&g_mq_r, memory_order_relaxed);
    unsigned w = atomic_load_explicit(&g_mq_w, memory_order_acquire);
    int n = 0;
    while (r != w && n < max) b[n++] = g_mq[r++ & (MQ - 1)];
    atomic_store_explicit(&g_mq_r, r, memory_order_release);
    return n;
}
static int wants(const char *name) {                  /* OD2_MIDI_DEV: part of a device name */
    const char *f = getenv("OD2_MIDI_DEV");
    return !f || !*f || (name && strstr(name, f));
}
#endif

#if defined(OD2_MIDI_NONE)
int  plat_midi_open(char *name, size_t n) { (void)name; (void)n; return 0; }
int  plat_midi_read(uint8_t *buf, int max) { (void)buf; (void)max; return -1; }
void plat_midi_close(void) {}

#elif defined(_WIN32)
/* ---- MIDI: Windows (WinMM) ------------------------------------------------------- */
static HMIDIIN g_hin;
static UINT g_ndev;
static void CALLBACK win_midi_cb(HMIDIIN h, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR p2) {
    (void)h; (void)inst; (void)p2;
    if (msg == MIM_DATA) {
        uint8_t b[3] = { (uint8_t)p1, (uint8_t)(p1 >> 8), (uint8_t)(p1 >> 16) };
        int st = b[0], n = st >= 0xF8 ? 1 : (st & 0xE0) == 0xC0 ? 2 : 3;
        if (st >= 0xF0 && st < 0xF8) n = 1;
        mq_push(b, n);
    } else if (msg == MIM_CLOSE) atomic_store(&g_m_gone, 1);
}
int plat_midi_open(char *name, size_t n) {
    UINT cnt = midiInGetNumDevs();
    g_ndev = cnt;
    for (UINT i = 0; i < cnt; i++) {
        MIDIINCAPSA caps;
        if (midiInGetDevCapsA(i, &caps, sizeof caps) != MMSYSERR_NOERROR || !wants(caps.szPname)) continue;
        atomic_store(&g_m_gone, 0);
        if (midiInOpen(&g_hin, i, (DWORD_PTR)win_midi_cb, 0, CALLBACK_FUNCTION) != MMSYSERR_NOERROR) { g_hin = NULL; continue; }
        midiInStart(g_hin);
        snprintf(name, n, "%s", caps.szPname);
        return 1;
    }
    return 0;
}
int plat_midi_read(uint8_t *buf, int max) {
    if (!g_hin) return -1;
    if (atomic_load(&g_m_gone) || midiInGetNumDevs() < g_ndev) return -1;   /* unplugged */
    return mq_pop(buf, max);
}
void plat_midi_close(void) {
    if (g_hin) { midiInStop(g_hin); midiInReset(g_hin); midiInClose(g_hin); g_hin = NULL; }
}

#elif defined(__APPLE__)
/* ---- MIDI: macOS (CoreMIDI) ------------------------------------------------------ */
static MIDIClientRef g_mc;
static MIDIPortRef g_mp;
static int g_mopen;
static void mac_notify(const MIDINotification *m, void *ref) {
    (void)ref;
    if (m->messageID == kMIDIMsgSetupChanged) atomic_store(&g_m_gone, 1);  /* reconnect */
}
static void mac_read(const MIDIPacketList *pl, void *ref, void *src) {
    (void)ref; (void)src;
    const MIDIPacket *p = &pl->packet[0];
    for (UInt32 i = 0; i < pl->numPackets; i++) { mq_push(p->data, p->length); p = MIDIPacketNext(p); }
}
int plat_midi_open(char *name, size_t n) {
    if (!g_mc) {
        if (MIDIClientCreate(CFSTR("decks4all"), mac_notify, NULL, &g_mc) != noErr) return 0;
        if (MIDIInputPortCreate(g_mc, CFSTR("in"), mac_read, NULL, &g_mp) != noErr) return 0;
    }
    atomic_store(&g_m_gone, 0);
    int got = 0;
    ItemCount cnt = MIDIGetNumberOfSources();
    for (ItemCount i = 0; i < cnt; i++) {
        MIDIEndpointRef src = MIDIGetSource(i);
        char nm[128] = "MIDI";
        CFStringRef s = NULL;
        if (MIDIObjectGetStringProperty(src, kMIDIPropertyDisplayName, &s) == noErr && s) {
            CFStringGetCString(s, nm, sizeof nm, kCFStringEncodingUTF8); CFRelease(s);
        }
        if (!wants(nm)) continue;
        if (MIDIPortConnectSource(g_mp, src, NULL) == noErr) {
            if (!got) snprintf(name, n, "%s", nm);
            got++;
        }
    }
    g_mopen = got > 0;
    return g_mopen;
}
int plat_midi_read(uint8_t *buf, int max) {
    if (!g_mopen || atomic_load(&g_m_gone)) return -1;
    return mq_pop(buf, max);
}
void plat_midi_close(void) {
    if (g_mopen) {
        ItemCount cnt = MIDIGetNumberOfSources();
        for (ItemCount i = 0; i < cnt; i++) MIDIPortDisconnectSource(g_mp, MIDIGetSource(i));
    }
    g_mopen = 0;
}

#elif defined(__linux__)
/* ---- MIDI: Linux (ALSA raw-MIDI device files, no libraries needed) --------------- */
static int g_mfd = -1;
int plat_midi_open(char *name, size_t n) {
    const char *forced = getenv("OD2_MIDI_DEV");
    glob_t gl; memset(&gl, 0, sizeof gl);
    const char *path = NULL;
    if (forced && *forced) path = forced;
    else if (glob("/dev/snd/midiC*D*", 0, NULL, &gl) == 0 && gl.gl_pathc > 0) path = gl.gl_pathv[0];
    int ok = 0;
    if (path) {
        int fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd >= 0) {
            g_mfd = fd; ok = 1;
            snprintf(name, n, "%s", path);
            int card = -1; sscanf(path, "/dev/snd/midiC%d", &card);
            if (card >= 0) {                          /* friendly name from the sound card id */
                char p[64], id[96] = ""; snprintf(p, sizeof p, "/proc/asound/card%d/id", card);
                FILE *f = fopen(p, "r");
                if (f) { if (fgets(id, sizeof id, f)) { id[strcspn(id, "\n")] = 0; snprintf(name, n, "%s", id); } fclose(f); }
            }
        }
    }
    globfree(&gl);
    return ok;
}
int plat_midi_read(uint8_t *buf, int max) {
    if (g_mfd < 0) return -1;
    ssize_t r = read(g_mfd, buf, (size_t)max);
    if (r < 0) return errno == EAGAIN || errno == EINTR ? 0 : -1;
    if (r == 0) return getenv("OD2_MIDI_DEV") ? 0 : -1;  /* EOF: device went away */
    return (int)r;
}
void plat_midi_close(void) { if (g_mfd >= 0) close(g_mfd); g_mfd = -1; }

#else
/* ---- MIDI: no backend on this platform ------------------------------------------- */
int  plat_midi_open(char *name, size_t n) { (void)name; (void)n; return 0; }
int  plat_midi_read(uint8_t *buf, int max) { (void)buf; (void)max; return -1; }
void plat_midi_close(void) {}
#endif
