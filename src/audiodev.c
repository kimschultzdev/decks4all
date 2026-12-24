/* decks4all -- Copyright (C) 2026 Kim Schultz (@kimschultz.jpg, kimschultz.com.br)
 * SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
#include "audiodev.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/* length of the name without a trailing " (N)", N a number of SDL's */
static size_t base_len(const char *s) {
    size_t n = strlen(s);
    if (n < 4 || s[n - 1] != ')') return n;
    size_t i = n - 2;
    while (i > 0 && isdigit((unsigned char)s[i])) i--;
    if (i == n - 2 || s[i] != '(' || i < 1 || s[i - 1] != ' ') return n;
    return i - 1;
}

int audiodev_same(const char *a, const char *b) {
    if (!a || !b || !*a || !*b) return 0;
    if (!strcmp(a, b)) return 1;
    size_t la = base_len(a), lb = base_len(b);
    return la == lb && !strncmp(a, b, la);
}

int audiodev_pick(const char *want, const char *const *names, int n) {
    if (!want || !*want) return -1;
    for (int i = 0; i < n; i++) if (names[i] && !strcmp(names[i], want)) return i;
    for (int i = 0; i < n; i++) if (audiodev_same(names[i], want)) return i;
    return -1;
}

int audiodev_usb_card(const char *cards, const char *name) {
    if (!cards || !name || !*name) return -1;
    for (const char *l = cards; *l; ) {
        const char *end = strchr(l, '\n');
        size_t len = end ? (size_t)(end - l) : strlen(l);
        /* " 1 [KMHIFI384KHZ   ]: USB-Audio - KM-HIFI-384KHZ" */
        char *after;
        long num = strtol(l, &after, 10);
        const char *drv = after != l ? memchr(l, ']', len) : NULL;
        if (drv && drv + 3 < l + len && !strncmp(drv, "]: ", 3) && !strncmp(drv + 3, "USB-Audio - ", 12)) {
            const char *card = drv + 15;
            size_t cl = (size_t)(l + len - card);
            if (cl && !strncmp(name, card, cl) && !strncmp(name + cl, ", ", 2)) return (int)num;
        }
        if (!end) break;
        l = end + 1;
    }
    return -1;
}
