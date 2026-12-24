#!/bin/sh
# A controller sees the host's disc-play rows (see test/remote_discplay.c).
set -eu
export LC_ALL=C
mkdir -p build
root=$(mktemp -d build/remote-discplay.XXXXXX)
flags=""
if [ "$(uname -s)" = Darwin ]; then flags="-framework CoreMIDI -framework CoreFoundation"; fi
cc -O1 -std=gnu11 -DOD2_LOOPBACK_TEST -DOD2_LINK_PORT=48727 \
    -I"$(sdl2-config --prefix)/include" $(sdl2-config --cflags) test/remote_discplay.c \
    $(make -s print-src | sed 's@src/main.c @@') -o "$root/check" \
    $(sdl2-config --libs) $flags -lm -lpthread
cd "$root"
mkdir -p music empty host phone
# 6 min, longer than the window: with 250 MB free (simulated) it fits in RAM
# next to 2:00 windows, not next to 2:45 ones. A 30 s track is decoded in
# full and never disc play.
ffmpeg -loglevel error -f lavfi -i "anoisesrc=d=360:c=pink:r=44100:a=0.2:seed=42" -ac 1 -b:a 64k "music/long mix.mp3"
ffmpeg -loglevel error -f lavfi -i "anoisesrc=d=30:c=pink:r=44100:a=0.2:seed=7" -ac 1 -b:a 64k music/short.mp3
printf 'acache_window_s = 120\nacache_lowres = 0\nacache_lowres_bg = 0\n' > host/settings.conf
OD2_TEST=1 SDL_VIDEODRIVER=dummy OD2_MEMAVAIL_MB=250 OD2_LIB_PAUSE=1 ./check
