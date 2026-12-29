/* decks4all -- SPDX-License-Identifier: GPL-3.0-or-later -- see LICENSE */
/* Settings > ADVANCED > System time (sysclock.c), g_ui.sub == SUB_CLOCK */
#pragma once
#include <stddef.h>

enum { CLK_AUTO, CLK_YEAR, CLK_MONTH, CLK_DAY, CLK_HOUR, CLK_MINUTE, CLK_SET, NCLOCKROWS };
#define SUB_CLOCK 12
int  sysclock_can_set(void);                       /* a handheld whose clock decks4all may set */
void sysclock_open(void);                          /* the page opens: start from the time now */
void sysclock_tick(void);                          /* every frame: says how a change ended */
void sysclock_now(char *b, size_t n);              /* "2026-12-24 22:15" */
void sysclock_status(char *b, size_t n, int *good);/* the page's first info line */
const char *clock_row_name(int i);
void clock_row_value(int i, char *b, size_t n);
void clock_row_change(int i, int dir);
int  sysclock_main(int argc, char **argv);         /* --set-clock SECONDS, run as root: exit code, or -1 for anything else */
