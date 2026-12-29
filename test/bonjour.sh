#!/bin/sh
# Real Apple DNS-SD with a Mac host and two controllers. Neither loopback
# discovery nor the desktop broadcast fallback is enabled in this test.
set -eu
[ "$(uname -s)" = Darwin ] || exit 0
mkdir -p build
cc -O2 -DOD2_LINK_PORT=48716 -DOD2_BONJOUR_TEST -I"$(sdl2-config --prefix)/include" \
    $(sdl2-config --cflags) test/link_test.c src/link.c src/fxparam.c -o build/test_bonjour $(sdl2-config --libs) -lm
build/test_bonjour host
