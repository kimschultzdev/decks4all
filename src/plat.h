/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* plat.h -- the small set of things that differ per operating system.
 * See plat.c for what each backend does. */
#pragma once
#include <stddef.h>
#include <stdint.h>

int  plat_desktop(void);                          /* 1 = desktop app, 0 = PortMaster handheld */
int  plat_mkdir(const char *path);
int  plat_replace_file(const char *tmp, const char *dst);   /* atomic save: tmp -> dst */
void plat_data_dir(char *out, size_t n);          /* per-user settings folder (desktop) */
void plat_music_dir(char *out, size_t n);         /* the user's Music folder (desktop) */
void plat_lower_thread(int niceness);             /* background worker threads */
int  plat_drives(char (*out)[8], int max);          /* Windows: "C:/", "D:/" ...; elsewhere 0 */

/* MIDI input. open: 1 if a device was opened (its name in name).
 * read: bytes copied (0 = nothing new), -1 = device gone: close and reopen later. */
int  plat_midi_open(char *name, size_t n);
int  plat_midi_read(uint8_t *buf, int max);
void plat_midi_close(void);
