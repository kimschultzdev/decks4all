#!/bin/sh
# Copies of tracks from a library host to its client: see test/remote_copy.c.
set -eu
mkdir -p build
root=$(mktemp -d build/remote-copy.XXXXXX)
cc -O1 -g -std=gnu11 ${CHECK_CFLAGS:-} -DOD2_LINK_PORT=48766 \
    -I"$(sdl2-config --prefix)/include" $(sdl2-config --cflags) test/remote_copy.c -o "$root/check" \
    $(sdl2-config --libs) -lpthread
cd "$root"
./check
cd ../..
[ -n "${OD2_KEEP:-}" ] || rm -rf "$root"
