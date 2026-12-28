#!/bin/sh
# A client's copy keeps the host's place, on a simulated clock: see test/follow.c.
set -eu
mkdir -p build
root=$(mktemp -d build/follow.XXXXXX)
flags=""
if [ "$(uname -s)" = Darwin ]; then flags="-framework CoreMIDI -framework CoreFoundation"; fi
cc -O1 -g -std=gnu11 ${CHECK_CFLAGS:-} -I"$(sdl2-config --prefix)/include" $(sdl2-config --cflags) test/follow.c \
    $(make -s print-src | sed 's@src/main.c @@') -o "$root/check" $(sdl2-config --libs) $flags -lm -lpthread
cd "$root"
ffmpeg -loglevel error -f lavfi -i 'sine=frequency=440:duration=200' tone.wav
./check tone.wav
cd ../..
[ -n "${OD2_KEEP:-}" ] || rm -rf "$root"
