/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* bt_open() points SDL at bluealsa through AUDIODEV for its one open call
 * only: the variable is back as it was afterwards (set or unset), so the
 * master and every later open see the user's own setting. */
#include "../src/btout.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int check(const char *before) {
    if (before) setenv("AUDIODEV", before, 1); else unsetenv("AUDIODEV");
    SDL_AudioSpec want, have; SDL_zero(want);
    want.freq = 48000; want.format = AUDIO_S16SYS; want.channels = 2; want.samples = 512;
    SDL_AudioDeviceID d = bt_open(&want, &have, 0);
    if (d) SDL_CloseAudioDevice(d);
    const char *after = getenv("AUDIODEV");
    int ok = before ? after && !strcmp(after, before) : !after;
    printf("bt_test: AUDIODEV %s before, %s after (opened %u)\n", before ? before : "unset", after ? after : "unset", d);
    return ok;
}

int main(void) {
    setenv("SDL_AUDIODRIVER", "dummy", 1);
    setenv("OD2_BT_CONF", "/dev/null", 1);           /* exists: bluealsa "installed" */
    if (SDL_Init(SDL_INIT_AUDIO)) { printf("bt_test: %s\n", SDL_GetError()); return 1; }
    int ok = check("hw:9") & check(NULL);
    ok &= bt_is("BLUETOOTH") && !bt_is("rk817_int") && !bt_is(NULL);
    /* `bluealsa-cli info` delay lines (with unit: ms; without: the D-Bus 1/10 ms) */
    int d1 = bt_parse_delay("Delay: 210.0 ms"), d2 = bt_parse_delay("Delay: 2100"),
        d3 = bt_parse_delay("Codec: SBC"), d4 = bt_parse_delay("DelayAdjustment: 0.0 ms");
    printf("bt_test: delay lines -> %d %d %d %d\n", d1, d2, d3, d4);
    ok &= d1 == 210 && d2 == 210 && d3 == -1 && d4 == -1;
    /* without bluez-alsa nothing opens: engine_routing_apply then falls back to the system default */
    setenv("OD2_BT_CONF", "/nonexistent/20-bluealsa.conf", 1);
    SDL_AudioSpec want, have; SDL_zero(want);
    want.freq = 48000; want.format = AUDIO_S16SYS; want.channels = 2; want.samples = 512;
    SDL_AudioDeviceID d = bt_open(&want, &have, 0);
    printf("bt_test: without bluez-alsa: opened %u (%s)\n", d, SDL_GetError());
    if (d) { SDL_CloseAudioDevice(d); ok = 0; }
#if defined(__linux__) && !defined(__ANDROID__)
    /* headphones already connected when the watch starts: that is the starting
     * state, not a change (the outputs were just opened with them) */
    if (getenv("BT_TEST_CLI")) {
        setenv("OD2_BT_CONF", "/dev/null", 1);
        setenv("OD2_BT_CLI", getenv("BT_TEST_CLI"), 1);
        bt_poll_start();
        for (int i = 0; i < 300 && !bt_connected(); i++) SDL_Delay(10);
        int changed = bt_take_change();
        printf("bt_test: connected at start: connected %d, reported as a change %d\n", bt_connected(), changed);
        ok &= bt_connected() && !changed;
        bt_poll_stop();
    }
#endif
    SDL_Quit();
    puts(ok ? "bt_test: ok" : "bt_test: FAIL");
    return !ok;
}
