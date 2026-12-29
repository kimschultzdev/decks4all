/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* plat.h -- the small set of things that differ per operating system.
 * See plat.c for what each backend does. */
#pragma once
#include <stddef.h>
#include <stdint.h>

int  plat_desktop(void);                          /* 1 = desktop app, 0 = PortMaster handheld */
#ifdef __SWITCH__
void plat_start(void);                            /* before SDL_Init: network, thread size */
#endif
int  plat_mkdir(const char *path);
int  plat_replace_file(const char *tmp, const char *dst);   /* atomic save: tmp -> dst */
long long plat_free_bytes(const char *path);       /* room on the disk that holds path; -1: unknown */
void plat_data_dir(char *out, size_t n);          /* per-user settings folder (desktop) */
void plat_music_dir(char *out, size_t n);         /* the user's Music folder (desktop) */
void plat_lower_thread(int niceness);             /* background worker threads */
int  plat_drives(char (*out)[8], int max);          /* Windows: "C:/", "D:/" ...; elsewhere 0 */

/* mounted USB sticks and network folders, full paths: the folders in /media on
 * a handheld (OD2_MEDIA: another one, for tests); 0 on desktops */
int  plat_media(char (*out)[1024], int max);
int  plat_network(const char *path);                /* on the mounted network share */

/* MIDI input. open: 1 if a device was opened (its name in name).
 * read: bytes copied (0 = nothing new), -1 = device gone: close and reopen later. */
int  plat_midi_open(char *name, size_t n);
int  plat_midi_read(uint8_t *buf, int max);
void plat_midi_close(void);

/* MIDI output for clock send. out_open returns 1 on success (name filled).
 * out_write sends raw bytes (returns bytes written or -1). Thread-safe on
 * callback-based backends; on Linux it is a plain write(). */
int  plat_midi_out_open(char *name, size_t n);
int  plat_midi_out_write(const uint8_t *buf, int len);
void plat_midi_out_close(void);

/* The FN key some handhelds have (the R36 Ultra's): Linux reports it as
 * KEY_FN on an input device of its own, which SDL does not pass on.
 * open: how many such devices were found (Linux handhelds; 0 elsewhere).
 * poll: every frame, without blocking: -1 = no change, else 1 down / 0 up. */
int  plat_fn_open(void);
int  plat_fn_poll(void);
