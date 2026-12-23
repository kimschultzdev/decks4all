/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
#ifndef AUDIODEV_H
#define AUDIODEV_H
/* Output device names as SDL reports them. A device plugged back in can come
 * back renumbered ("DAC" -> "DAC (2)" -> "DAC (3)"): these treat such names as
 * the same device. */
int audiodev_same(const char *a, const char *b);                     /* equal, or equal without SDL's " (N)" */
int audiodev_pick(const char *want, const char *const *names, int n); /* exact match, else a renumbered one; -1 none */
/* The ALSA card number of a USB audio device, from the text of
 * /proc/asound/cards and SDL's name ("<card name>, <output>"); -1 when the
 * device is not a USB card there. */
int audiodev_usb_card(const char *cards, const char *name);
#endif
