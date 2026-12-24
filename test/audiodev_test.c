/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* SDL numbers a device again when it is plugged back in ("KM-HIFI-384KHZ,
 * USB Audio" -> "... (2)" -> "... (3)" on the R36 Ultra): the saved name
 * must still find it, and an exact name still wins (two identical DACs). */
#include "../src/audiodev.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    const char *km = "KM-HIFI-384KHZ, USB Audio";
    assert(audiodev_same(km, "KM-HIFI-384KHZ, USB Audio (2)"));
    assert(audiodev_same("KM-HIFI-384KHZ, USB Audio (2)", "KM-HIFI-384KHZ, USB Audio (3)"));
    assert(audiodev_same(km, km));
    assert(!audiodev_same(km, "rk817_int, ff070000.i2s-rk817-hifi rk817-hifi-0"));
    assert(!audiodev_same("Speaker (2)", "Speaker 2"));
    assert(!audiodev_same("Output (Realtek)", "Output"));      /* only a number is SDL's */
    assert(!audiodev_same("", km) && !audiodev_same(NULL, km));

    const char *now[] = { "rk817_int, ff070000.i2s-rk817-hifi rk817-hifi-0", "KM-HIFI-384KHZ, USB Audio (3)" };
    assert(audiodev_pick("KM-HIFI-384KHZ, USB Audio (2)", now, 2) == 1);   /* renumbered */
    assert(audiodev_pick(km, now, 2) == 1);
    assert(audiodev_pick("Something else", now, 2) == -1);
    assert(audiodev_pick(km, now, 0) == -1);
    const char *two[] = { "DAC", "DAC (2)" };                              /* two identical DACs */
    assert(audiodev_pick("DAC (2)", two, 2) == 1);
    assert(audiodev_pick("DAC", two, 2) == 0);
    /* the ALSA card behind a USB device, from /proc/asound/cards (R36 Ultra) */
    const char *cards =
        " 0 [rk817int       ]: simple-card - rk817_int\n"
        "                      rk817_int\n"
        " 1 [KMHIFI384KHZ   ]: USB-Audio - KM-HIFI-384KHZ\n"
        "                      Synaptics KM-HIFI-384KHZ at usb-ff300000.usb-1, high speed\n"
        "12 [Device         ]: USB-Audio - USB Audio Device\n"
        "                      C-Media USB Audio Device at usb-1, full speed\n";
    assert(audiodev_usb_card(cards, km) == 1);
    assert(audiodev_usb_card(cards, "KM-HIFI-384KHZ, USB Audio (3)") == 1);
    assert(audiodev_usb_card(cards, "USB Audio Device, USB Audio") == 12);
    assert(audiodev_usb_card(cards, "rk817_int, ff070000.i2s-rk817-hifi rk817-hifi-0") == -1);  /* not USB */
    assert(audiodev_usb_card(cards, "KM-HIFI") == -1);                  /* the whole card name */
    assert(audiodev_usb_card(cards, "BLUETOOTH") == -1);
    assert(audiodev_usb_card("", km) == -1 && audiodev_usb_card(NULL, km) == -1);
    puts("audiodev_test: ok");
    return 0;
}
