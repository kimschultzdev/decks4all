/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Impulses take milliseconds to calculate and need memory, so the audio
 * callback only says what it wants (impport.h) and one thread of low priority
 * makes it. The audio thread never wakes this one: waking takes a lock. It
 * looks by itself, every 20 ms while a slot wants something and every 200 ms
 * otherwise. Each look goes round all slots and makes at most one impulse for
 * each, so none waits behind another's work.
 *
 * An offline render runs faster or slower than time, so it has no thread: the
 * render thread looks before each block (impbank_render), and the wait between
 * two swells is counted in rendered frames. That is as close to the live app as
 * a render that repeats exactly can be: there too an impulse arrives a moment
 * after it is asked for, here one block.
 *
 * A tempo that moves asks SWELL for a new length with nearly every block; a
 * slot gets a new one at most every 250 ms, always for what it wants then.
 *
 * RESPONSE's file: the audio thread knows only its sound key. Which file
 * that is, the interface thread puts here under a mutex, which nobody holds
 * while reading or calculating and the audio thread never takes. A slot that
 * asks for another file's key is passed over: it asks again, or for the new
 * one a moment later. A newly chosen file is also looked at when no slot asks
 * for it (RESPONSE on no deck), so that the page can say it cannot be played: one
 * look after the choice, by when a slot with RESPONSE has asked, and what is made
 * for that slot is the look.
 *
 * The waits are SDL_Delay in short steps, not a timed semaphore: SDL times that
 * one by the wall clock, and the handheld's clock can be set while it runs
 * (sysclock.c), which would leave the thread asleep for the hours it was off. */
#include "od2.h"
#include "impbank.h"
#include "impulse.h"
#include "fxparam.h"
#include <dirent.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#endif

#define LOOK_MS   20
#define IDLE_MS  200
#define SWELL_MS 250
#define PATH_LEN (1100 + FXP_NAME)

/* a file as last seen; size -1: not there */
typedef struct { long long size, sec; long nsec; } Seen;

static struct {
    SDL_mutex *lock;                     /* for key and path, and the file's state */
    int key;                             /* the chosen file's sound key, 0: none */
    char path[PATH_LEN];
    /* the interface thread's own */
    char dir[1100], name[FXP_NAME];
    Seen seen;
} g_own;

static struct {
    SDL_Thread *thread;
    atomic_int quit;
    ImpPort *port[IMPBANK_PORTS];
    int n, rate, offline;
    uint64_t frames;                     /* offline: rendered so far */
    Uint32 due[IMPBANK_PORTS];           /* no new swell for the slot before this */
    int noticed, checked;                /* file keys: seen chosen, state reported */
} g_bank;

static Seen look(const char *path) {
    struct stat st;
    if (stat(path, &st)) return (Seen){ -1, 0, 0 };
    Seen s = { (long long)st.st_size, (long long)st.st_mtime, 0 };
#ifdef __linux__
    s.nsec = st.st_mtim.tv_nsec;         /* replaced within the same second */
#endif
    return s;
}

static void chosen_path(char *path, const char *name) { snprintf(path, PATH_LEN, "%s/%s", g_own.dir, name); }

static void own_lock(void) {
    if (!g_own.lock) g_own.lock = SDL_CreateMutex();      /* first from the interface thread */
    SDL_LockMutex(g_own.lock);
}

void impbank_file_sync(void) {
    int key = fxparam_sound_key();
    if (key == g_own.key) return;        /* only this thread writes it */
    char path[PATH_LEN] = "";
    snprintf(g_own.name, sizeof g_own.name, "%s", key ? fxparam_file() : "");
    if (key) chosen_path(path, g_own.name);
    g_own.seen = look(path);
    own_lock();
    g_own.key = key;
    memcpy(g_own.path, path, sizeof path);
    /* the new file's state: under the lock, so that a late answer for the old
     * one is not written over it */
    fxparam_file_state(key && g_own.seen.size < 0);
    SDL_UnlockMutex(g_own.lock);
}

static int by_name(const char *a, const char *b) {
    int c = SDL_strcasecmp(a, b);
    return c ? c : strcmp(a, b);
}

int impbank_scan(const char *dir, int make) {
    static char names[FXP_FILES][FXP_NAME];
    const char *list[FXP_FILES];
    int n = 0;
    int moved = strcmp(g_own.dir, dir) != 0;
    snprintf(g_own.dir, sizeof g_own.dir, "%s", dir);
    if (make)
#ifdef _WIN32
        _mkdir(dir);
#else
        mkdir(dir, 0755);
#endif
    DIR *d = opendir(dir);               /* not there, or nothing can be written: no files */
    int there = d != NULL;
    struct dirent *de;
    while (d && (de = readdir(d))) {
        char path[PATH_LEN];
        struct stat st;
        if (!fxparam_file_name(de->d_name)) continue;
        chosen_path(path, de->d_name);
        if (stat(path, &st) || !S_ISREG(st.st_mode)) continue;
        int i = n;                       /* the first FXP_FILES by name, in order */
        while (i && by_name(de->d_name, names[i - 1]) < 0) i--;
        if (i == FXP_FILES) continue;
        if (n < FXP_FILES) n++;
        memmove(names[i + 1], names[i], (size_t)(n - 1 - i) * sizeof *names);
        snprintf(names[i], FXP_NAME, "%s", de->d_name);
    }
    if (d) closedir(d);
    for (int i = 0; i < n; i++) list[i] = names[i];
    fxparam_files(list, n);
    if (g_own.key && g_own.key == fxparam_sound_key()) {
        char path[PATH_LEN];
        chosen_path(path, g_own.name);
        Seen now = look(path);
        if (moved || now.size != g_own.seen.size || now.sec != g_own.seen.sec || now.nsec != g_own.seen.nsec)
            fxparam_file_touch();        /* changed, gone, back or elsewhere: a new key */
    }
    impbank_file_sync();
    return there ? n : -1;
}

static int quitting(void) { return atomic_load_explicit(&g_bank.quit, memory_order_relaxed); }

/* unless a newer file has been chosen meanwhile */
static void report(int key, int state) {
    SDL_LockMutex(g_own.lock);
    if (key == g_own.key) fxparam_file_state(state);
    SDL_UnlockMutex(g_own.lock);
}

/* the chosen file, if no slot has had it made; 1 if that is still to come */
static int check_own(void) {
    char path[PATH_LEN];
    SDL_LockMutex(g_own.lock);
    int key = g_own.key;
    memcpy(path, g_own.path, sizeof path);
    SDL_UnlockMutex(g_own.lock);
    if (!key || key == g_bank.checked) return 0;
    if (key != g_bank.noticed) { g_bank.noticed = key; return 1; }
    Impulse m;
    int r = imp_wav(&m, g_bank.rate, path);
    if (r > 0) imp_free(&m);             /* made again when a slot asks */
    g_bank.checked = key;
    report(key, r > 0 ? 0 : r ? 2 : 1);
    return 0;
}

/* one slot, at `now` in ms; 1 if it wants something */
static int serve(int i, Uint32 now) {
    ImpPort *p = g_bank.port[i];
    imp_drop(p);                         /* also when the slot has to wait */
    uint64_t want = atomic_load_explicit(&p->want, memory_order_relaxed);
    if (!want) return 0;
    if (imp_unpack(want).type == FX_SWELL && !SDL_TICKS_PASSED(now, g_bank.due[i])) return 1;
    if (want == p->made) return 1;
    ImpKey k = imp_unpack(want);
    char path[PATH_LEN];
    const char *file = NULL;
    if (k.type == FX_OBJECT) {
        SDL_LockMutex(g_own.lock);
        int current = k.arg == g_own.key;
        if (current) memcpy(path, g_own.path, sizeof path);
        SDL_UnlockMutex(g_own.lock);
        if (!current) return 1;
        file = path;
    }
    int state = -1;
    /* the want that was checked, not a newer one */
    if (imp_make(p, want, g_bank.rate, file, &state) && k.type == FX_SWELL) g_bank.due[i] = now + SWELL_MS;
    if (state >= 0) { g_bank.checked = k.arg; report(k.arg, state); }
    return 1;
}

static int bank_main(void *unused) {
    (void)unused;
    SDL_SetThreadPriority(SDL_THREAD_PRIORITY_LOW);
    while (!quitting()) {
        int busy = 0;
        for (int i = 0; i < g_bank.n && !quitting(); i++) busy |= serve(i, SDL_GetTicks());
        if (!quitting()) busy |= check_own();
        for (int ms = busy ? LOOK_MS : IDLE_MS; ms > 0 && !quitting(); ms -= LOOK_MS) SDL_Delay(LOOK_MS);
    }
    return 0;
}

void impbank_render(int frames) {
    if (!g_bank.offline) return;
    Uint32 now = (Uint32)(g_bank.frames * 1000 / (uint64_t)g_bank.rate);
    for (int i = 0; i < g_bank.n; i++) serve(i, now);
    check_own();
    g_bank.frames += (uint64_t)frames;
}

void impbank_start_ports(ImpPort **p, int n, int rate, int offline) {
    impbank_stop();
    g_bank.n = n < IMPBANK_PORTS ? n : IMPBANK_PORTS;
    g_bank.rate = rate;
    g_bank.offline = offline;
    g_bank.frames = 0;
    g_bank.noticed = g_bank.checked = 0;
    own_lock();                          /* made here, before there is a second thread */
    SDL_UnlockMutex(g_own.lock);
    Uint32 now = offline ? 0 : SDL_GetTicks();
    for (int i = 0; i < g_bank.n; i++) { g_bank.port[i] = p[i]; g_bank.due[i] = now; }
    if (offline) return;
    atomic_store(&g_bank.quit, 0);
    g_bank.thread = SDL_CreateThread(bank_main, "od2-impulses", NULL);
    /* without it SWELL and RESPONSE leave the track as it is */
    if (!g_bank.thread) od2_log("impulses: no thread: %s", SDL_GetError());
}

void impbank_start(int rate, int offline) {
    ImpPort *p[IMPBANK_PORTS];
    for (int i = 0; i < IMPBANK_PORTS; i++) p[i] = &g_eng.deck[i / 2].fx[i % 2].imp;
    impbank_start_ports(p, IMPBANK_PORTS, rate, offline);
}

void impbank_stop(void) {
    if (g_bank.thread) {
        atomic_store(&g_bank.quit, 1);
        SDL_WaitThread(g_bank.thread, NULL);
        g_bank.thread = NULL;
    }
    for (int i = 0; i < g_bank.n; i++) {
        ImpPort *p = g_bank.port[i];
        imp_item_free(atomic_exchange(&p->ready, NULL));
        imp_drop(p);
        p->made = 0;                     /* after a new start: make it again */
    }
    g_bank.n = 0;
    g_bank.offline = 0;
}
