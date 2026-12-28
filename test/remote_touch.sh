#!/bin/sh
set -eu
mkdir -p build
root=$(mktemp -d build/remote-touch.XXXXXX)
echo "Remote touch test output in $root"
flags=""
if [ "$(uname -s)" = Darwin ]; then flags="-framework CoreMIDI -framework CoreFoundation"; fi
# Force the browser to recover every row from the ordinary sync replies.
cc -O1 -std=gnu11 -DOD2_LOOPBACK_TEST -DOD2_LINK_PORT=48726 -DOD2_TEST_DROP_ROWS \
    -I"$(sdl2-config --prefix)/include" $(sdl2-config --cflags) test/remote_touch.c \
    $(make -s print-src | sed 's@src/main.c @@') -o "$root/check" \
    $(sdl2-config --libs) $flags -lm -lpthread
export OD2_TEST=1 SDL_VIDEODRIVER=dummy
cd "$root"
mkdir -p music/set empty
ffmpeg -loglevel error -f lavfi -i 'sine=frequency=440:duration=20' music/set/Tone.wav
for config in '3 0' '3 1' '4 0' '4 1' '2 1'; do
    ./check $config
done
cd ../..
[ -n "${OD2_KEEP:-}" ] || rm -rf "$root"
