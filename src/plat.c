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
 *   FN key         plat_fn_open / plat_fn_poll
 *                    Linux   evdev devices that report KEY_FN (not grabbed,
 *                            so the system's own FN shortcuts keep working)
 *                    others  none
 *
 * MIDI backends only deliver raw MIDI bytes; parsing, learning and actions
 * are in mapping.c. To add a platform, implement the four plat_midi_*
 * functions (or leave the stubs at the bottom: the app then simply has no
 * MIDI) and the folder helpers.
 */
#define _GNU_SOURCE
#include "od2.h"
#include "plat.h"
#include <dirent.h>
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
#elif defined(__SWITCH__)
#  include <fcntl.h>
#  include <unistd.h>
#  include <switch.h>
#else
#  include <fcntl.h>
#  include <glob.h>
#  include <unistd.h>
#  include <sys/resource.h>
#  include <sys/syscall.h>
#endif

/* ---- mode ----------------------------------------------------------------------- */
#if defined(__SWITCH__)
void plat_start(void) {
    /* libnx gives a thread 128 KB; decoding and analysis use most of that */
    SDL_SetHint(SDL_HINT_THREAD_STACK_SIZE, "1048576");
    if (socketInitializeDefault() == 0) atexit(socketExit);
    else od2_log("network: not available");
}
#endif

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
#if defined(__SWITCH__)
    /* SDL would give the folder the .nro is in, often the one with all the others */
    mkdir("sdmc:/switch", 0755); snprintf(out, n, "sdmc:/switch/decks4all"); return;
#endif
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
#elif defined(__SWITCH__)
    snprintf(out, n, "sdmc:/Music"); mkdir(out, 0755);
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

static int by_text(const void *a, const void *b) { return strcmp(a, b); }
int plat_media(char (*out)[1024], int max) {
    const char *m = getenv("OD2_MEDIA");
    int n = 0;
#if defined(__linux__) && !defined(__SWITCH__)
    if ((!m || !*m) && !plat_desktop()) {                 /* only what is mounted (or is on use): not a folder a failed attempt left */
        FILE *f = fopen("/proc/self/mounts", "r");
        char l[2400], at[1024];
        while (f && fgets(l, sizeof l, f)) {
            if (n >= max || sscanf(l, "%*s %1023s", at) != 1) continue;
            char *w = at;                                 /* a space is \040 there */
            for (char *r = at; *r; r++)
                if (r[0] == '\\' && r[1] >= '0' && r[1] <= '3' && r[2] >= '0' && r[2] <= '7' && r[3] >= '0' && r[3] <= '7') { *w++ = (char)((r[1] - '0') << 6 | (r[2] - '0') << 3 | (r[3] - '0')); r += 3; }
                else *w++ = *r;
            *w = 0;
            if (strncmp(at, "/media/", 7) || !at[7] || strchr(at + 7, '/')) continue;
            int known = 0;                                /* a stick in use is there twice */
            for (int i = 0; i < n; i++) known |= !strcmp(out[i], at);
            if (!known) snprintf(out[n++], sizeof out[0], "%s", at);
        }
        if (f) fclose(f);
        qsort(out, (size_t)n, sizeof out[0], by_text);
        return n;
    }
#endif
#if !defined(_WIN32) && !defined(__SWITCH__)
    if (!m || !*m) m = plat_desktop() ? NULL : "/media";
    DIR *d = m ? opendir(m) : NULL;                       /* the names only: looking inside would wake a stick */
    if (!d) return 0;
    struct dirent *e;
    while (n < max && (e = readdir(d)))
        if (e->d_name[0] != '.' && e->d_type == DT_DIR) snprintf(out[n++], sizeof out[0], "%s/%s", m, e->d_name);
    closedir(d);
    qsort(out, (size_t)n, sizeof out[0], by_text);
#else
    (void)m; (void)out; (void)max; (void)by_text;
#endif
    return n;
}

/* on the network share of the handheld (decks4all-samba): may stop answering */
int plat_network(const char *path) {
    const char *m = getenv("OD2_MEDIA");
    if (!m || !*m) m = plat_desktop() ? NULL : "/media";
    size_t l = m ? strlen(m) : 0;
    return l && !strncmp(path, m, l) && !strncmp(path + l, "/samba", 6) && (!path[l + 6] || path[l + 6] == '/');
}

/* does a folder answer within ms? Asked by a thread of its own, which may stay
 * stuck; while it is, everything else there counts as not answering. */
static atomic_int g_probe;                                /* 0 none, 1 asking, 2 answered */
static char g_probe_path[1024];
static int probe(void *u) { (void)u; DIR *d = opendir(g_probe_path); if (d) { (void)readdir(d); closedir(d); } atomic_store(&g_probe, 2); return 0; }
int plat_answers(const char *path, int ms) {
    if (getenv("OD2_TEST") && getenv("OD2_TEST_DEAD_SHARE")) return 0;
    if (atomic_load(&g_probe) == 1) return 0;
    snprintf(g_probe_path, sizeof g_probe_path, "%s", path);
    atomic_store(&g_probe, 1);
    SDL_Thread *t = SDL_CreateThread(probe, "probe", NULL);
    if (!t) { atomic_store(&g_probe, 0); return 1; }
    SDL_DetachThread(t);
    for (Uint32 t0 = SDL_GetTicks(); atomic_load(&g_probe) == 1; SDL_Delay(5)) if (SDL_GetTicks() - t0 > (Uint32)ms) return 0;
    atomic_store(&g_probe, 0);
    return 1;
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

#if !defined(OD2_MIDI_NONE) && (defined(_WIN32) || defined(__APPLE__) || defined(__ANDROID__))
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
int  plat_midi_out_open(char *name, size_t n) { (void)name; (void)n; return 0; }
int  plat_midi_out_write(const uint8_t *buf, int len) { (void)buf; (void)len; return -1; }
void plat_midi_out_close(void) {}

#elif defined(__ANDROID__)
#include <jni.h>
static atomic_int usb_ready;
JNIEXPORT void JNICALL Java_br_com_decks4all_alpha_Player_midiReady(JNIEnv *env,jclass c,jboolean ready) {
    (void)env; (void)c;
    atomic_store(&usb_ready,ready);
}
JNIEXPORT void JNICALL Java_br_com_decks4all_alpha_Player_midiInput(JNIEnv *env,jclass c,jbyteArray a,jint offset,jint count) {
    (void)c;
    if (offset<0 || count<=0 || offset>(*env)->GetArrayLength(env,a)-count) return;
    jbyte bytes[256];
    while (count>0) {
        int n=count>256?256:count;
        (*env)->GetByteArrayRegion(env,a,offset,n,bytes);
        mq_push((const uint8_t *)bytes,n);
        offset+=n; count-=n;
    }
}
int plat_midi_open(char *name,size_t n) {
    if (!atomic_load(&usb_ready)) return 0;
    snprintf(name,n,"Android USB MIDI"); return 1;
}
int plat_midi_read(uint8_t *buf,int max) { return atomic_load(&usb_ready)?mq_pop(buf,max):-1; }
void plat_midi_close(void) { atomic_store(&g_mq_r,atomic_load(&g_mq_w)); }
int  plat_midi_out_open(char *name, size_t n) { (void)name; (void)n; return 0; }
int  plat_midi_out_write(const uint8_t *buf, int len) { (void)buf; (void)len; return -1; }
void plat_midi_out_close(void) {}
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
static HMIDIOUT g_hout;
int plat_midi_out_open(char *name, size_t n) {
    UINT cnt = midiOutGetNumDevs();
    for (UINT i = 0; i < cnt; i++) {
        MIDIOUTCAPSA caps;
        if (midiOutGetDevCapsA(i, &caps, sizeof caps) != MMSYSERR_NOERROR) continue;
        if (midiOutOpen(&g_hout, i, 0, 0, CALLBACK_NULL) == MMSYSERR_NOERROR) {
            snprintf(name, n, "%s", caps.szPname);
            return 1;
        }
    }
    /* fall back to MIDI Mapper (device -1) */
    if (midiOutOpen(&g_hout, MIDI_MAPPER, 0, 0, CALLBACK_NULL) == MMSYSERR_NOERROR) {
        snprintf(name, n, "MIDI Mapper"); return 1;
    }
    return 0;
}
int plat_midi_out_write(const uint8_t *buf, int len) {
    if (!g_hout) return -1;
    for (int i = 0; i < len; i++) midiOutShortMsg(g_hout, buf[i]);
    return len;
}
void plat_midi_out_close(void) {
    if (g_hout) { midiOutReset(g_hout); midiOutClose(g_hout); g_hout = NULL; }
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
static MIDIEndpointRef g_mo;
int plat_midi_out_open(char *name, size_t n) {
    if (!g_mc && MIDIClientCreate(CFSTR("decks4all"), mac_notify, NULL, &g_mc) != noErr) return 0;
    if (MIDISourceCreate(g_mc, CFSTR("decks4all clock"), &g_mo) != noErr) return 0;
    snprintf(name, n, "decks4all clock");
    return 1;
}
int plat_midi_out_write(const uint8_t *buf, int len) {
    if (!g_mo) return -1;
    uint8_t storage[512];
    MIDIPacketList *pl = (MIDIPacketList *)storage;
    MIDIPacket *p = MIDIPacketListInit(pl);
    p = MIDIPacketListAdd(pl, sizeof storage, p, 0, len, buf);
    if (!p) return -1;
    MIDIReceived(g_mo, pl);
    return len;
}
void plat_midi_out_close(void) {
    if (g_mo) { MIDIEndpointDispose(g_mo); g_mo = 0; }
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
static int g_mfd_out = -1;
int plat_midi_out_open(char *name, size_t n) {
    glob_t gl; memset(&gl, 0, sizeof gl);
    int ok = 0;
    if (glob("/dev/snd/midiC*D*", 0, NULL, &gl) == 0) {
        for (size_t i = 0; i < gl.gl_pathc && !ok; i++) {
            int fd = open(gl.gl_pathv[i], O_WRONLY | O_NONBLOCK);
            if (fd >= 0) { g_mfd_out = fd; ok = 1; snprintf(name, n, "%s", gl.gl_pathv[i]); }
        }
    }
    globfree(&gl);
    return ok;
}
int plat_midi_out_write(const uint8_t *buf, int len) {
    if (g_mfd_out < 0) return -1;
    ssize_t r = write(g_mfd_out, buf, (size_t)len);
    return r < 0 ? (errno == EAGAIN ? 0 : -1) : (int)r;
}
void plat_midi_out_close(void) { if (g_mfd_out >= 0) close(g_mfd_out); g_mfd_out = -1; }

#else
/* ---- MIDI: no backend on this platform ------------------------------------------- */
int  plat_midi_open(char *name, size_t n) { (void)name; (void)n; return 0; }
int  plat_midi_read(uint8_t *buf, int max) { (void)buf; (void)max; return -1; }
void plat_midi_close(void) {}
int  plat_midi_out_open(char *name, size_t n) { (void)name; (void)n; return 0; }
int  plat_midi_out_write(const uint8_t *buf, int len) { (void)buf; (void)len; return -1; }
void plat_midi_out_close(void) {}
#endif

/* ---- FN key ------------------------------------------------------------------------ */
#if defined(__linux__) && !defined(__ANDROID__)
#include <linux/input.h>
#include <sys/ioctl.h>
#define FN_MAX 4
static int g_fn_fd[FN_MAX], g_fn_n;
int plat_fn_open(void) {
    glob_t gl; memset(&gl, 0, sizeof gl);
    if (glob("/dev/input/event*", 0, NULL, &gl) == 0) {
        for (size_t i = 0; i < gl.gl_pathc && g_fn_n < FN_MAX; i++) {
            int fd = open(gl.gl_pathv[i], O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0) continue;
            unsigned long bits[KEY_MAX / (8 * sizeof(long)) + 1];
            memset(bits, 0, sizeof bits);
            const size_t w = 8 * sizeof(long);
            if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof bits), bits) >= 0 && (bits[KEY_FN / w] >> (KEY_FN % w) & 1)) {
                char nm[96] = "?"; ioctl(fd, EVIOCGNAME(sizeof nm), nm); nm[sizeof nm - 1] = 0;
                od2_log("pad: FN key on %s (%s)", gl.gl_pathv[i], nm);
                g_fn_fd[g_fn_n++] = fd;
            } else close(fd);
        }
    }
    globfree(&gl);
    return g_fn_n;
}
int plat_fn_poll(void) {
    int state = -1;
    for (int i = 0; i < g_fn_n; i++) {
        struct input_event ev[16];
        ssize_t r;
        while ((r = read(g_fn_fd[i], ev, sizeof ev)) > 0)
            for (size_t j = 0; j < (size_t)r / sizeof ev[0]; j++)
                if (ev[j].type == EV_KEY && ev[j].code == KEY_FN && ev[j].value != 2) state = ev[j].value != 0;
        if (r < 0 && errno != EAGAIN && errno != EINTR) {          /* gone: let go of the layer */
            close(g_fn_fd[i]); g_fn_fd[i--] = g_fn_fd[--g_fn_n]; state = 0;
        }
    }
    return state;
}
#else
int plat_fn_open(void) { return 0; }
int plat_fn_poll(void) { return -1; }
#endif
