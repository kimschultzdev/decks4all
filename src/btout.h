/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Bluetooth output through bluez-alsa, for Linux systems with bare ALSA (the
 * R36 Ultra): SDL does not list the "bluealsa" device, so the routing menu
 * offers it as BLUETOOTH and opens it through AUDIODEV. macOS, Windows and
 * PulseAudio/PipeWire list paired Bluetooth devices themselves. */
#ifndef OD2_BTOUT_H
#define OD2_BTOUT_H
#include <SDL2/SDL.h>

#define BT_DEV_NAME "BLUETOOTH"           /* the device name stored in settings.conf */

int bt_available(void);                   /* Linux with bluealsa's ALSA config installed (OD2_BT_CONF: test path) */
int bt_is(const char *name);              /* the BLUETOOTH entry? */
/* open bluealsa (the headphones that connected last); 0 when unavailable */
SDL_AudioDeviceID bt_open(const SDL_AudioSpec *want, SDL_AudioSpec *have, int flags);

/* Connection watch: SDL sends no hotplug event for bluealsa, so a thread asks
 * bluealsa-cli (OD2_BT_CLI: test stand-in) every 3 s whether headphones are
 * connected and what delay they report. Started while BLUETOOTH is chosen. */
void bt_poll_start(void);
void bt_poll_stop(void);
int  bt_polling(void);
int  bt_ready(void);                      /* the watch has answered at least once */
int  bt_connected(void);                  /* headphones (an A2DP sink) connected */
int  bt_delay_ms(void);                   /* their delay as bluealsa reports it, -1 unknown */
int  bt_take_change(void);                /* 1 once after bt_connected() changed */
/* parse one line of `bluealsa-cli info`: "Delay: 210.0 ms" -> 210 (else -1) */
int  bt_parse_delay(const char *line);

#endif
