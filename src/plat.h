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

/* USB audio fix (Linux). Some USB interfaces (e.g. the EP-136 Sidekick) report a wrong
 * rate on their feedback endpoint and glitch on Linux; the kernel's quirk flag 0x20000
 * (implicit feedback) cures that. Needs root; elsewhere these do nothing.
 *   plat_usb_audio   lists the USB audio cards: usbid "vvvv:pppp" and the card's name
 *   plat_usb_fix_can 1 if the kernel setting can be changed (Linux and root)
 *   plat_usb_fix_on  1 if that device is already using implicit feedback
 *   plat_usb_fix_set sets / clears the flag for a device and replugs it in software */
int  plat_usb_audio(char (*usbid)[16], char (*name)[64], int max);
int  plat_usb_fix_can(void);
int  plat_usb_fix_on(const char *usbid);
int  plat_usb_fix_set(const char *usbid, int on);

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
