/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Bluetooth headphones as the headphone cue (TWO DEVICES) come and go: only
 * the headphone output opens and closes, the master device stays open the
 * whole time (no dropout on the speakers). Real devices on SDL's dummy
 * driver; bluealsa-cli is test/fake-bluealsa-cli.sh. See test/bt_reconnect.sh. */
#define main decks4all_main
#include "../src/main.c"
#undef main
#include <unistd.h>

static void run_for(double s) {
    double end = now_seconds() + s;
    while (now_seconds() < end) { bt_tick(); SDL_Delay(20); }
}

static int fail(const char *what) { fprintf(stderr, "bt_reconnect: %s\n", what); return 1; }

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    const char *flag = argv[1];                       /* exists = headphones connected */
    SDL_Init(SDL_INIT_AUDIO);
    setup_paths(NULL);
    if (engine_open(48000, 512, 0)) return fail("no audio (dummy driver)");
    g_set.out_mode = OUT_TWO; g_set.out_dev[0] = 0;
    snprintf(g_set.cue_dev, sizeof g_set.cue_dev, "%s", BT_DEV_NAME);
    audio_apply_routing();
    SDL_AudioDeviceID master = g_eng.dev;
    if (!master) return fail("master not open");
    /* phase 1: the dummy driver opens one device only, so the headphones
     * cannot open here -- what counts is that the master is never reopened */
    unlink(flag);
    run_for(4);
    FILE *f = fopen(flag, "w"); fclose(f);
    run_for(4);
    unlink(flag);
    run_for(4);
    if (g_eng.dev != master) return fail("the master device was reopened (a dropout on the speakers)");
    /* phase 2: with the dummy device free, the headphone output itself
     * opens when they connect and closes when they leave */
    SDL_CloseAudioDevice(g_eng.dev); g_eng.dev = 0;
    f = fopen(flag, "w"); fclose(f);
    run_for(4);
    if (!g_eng.cue_dev || strcmp(g_eng.cue_name, BT_DEV_NAME)) return fail("headphone output not opened when the headphones connected");
    /* what decks4all itself adds on the Bluetooth side: the ring plus two
     * 2048-frame periods (85 ms at 48 kHz) -- shown with bluealsa's delay */
    int add = engine_bt_buffer_ms();
    fprintf(stderr, "bt_reconnect: Bluetooth buffering %d ms\n", add);
    if (add < 100 || add > 200) return fail("the Bluetooth buffering is not the ring plus two periods");
    unlink(flag);
    run_for(4);
    if (g_eng.cue_dev) return fail("headphone output not closed when the headphones left");
    if (engine_bt_buffer_ms() != 0) return fail("Bluetooth buffering reported with no Bluetooth output open");
    if (g_eng.dev) return fail("the master was opened by the headphone change");
    fprintf(stderr, "bt_reconnect: ok (master device %u kept open)\n", (unsigned)master);
    engine_close();
    return 0;
}
