#!/bin/sh
# A library client next to its host: see test/client_deck.c.
# Arguments: "LAYOUT DECK [live]" ... (default: every layout with a one-deck client).
set -eu
mkdir -p build
root=$(mktemp -d build/client-deck.XXXXXX)
flags=""
if [ "$(uname -s)" = Darwin ]; then flags="-framework CoreMIDI -framework CoreFoundation"; fi
cc -O1 -g -std=gnu11 ${CHECK_CFLAGS:-} -DOD2_LOOPBACK_TEST -DOD2_LINK_PORT=48756 \
    -I"$(sdl2-config --prefix)/include" $(sdl2-config --cflags) test/client_deck.c \
    $(make -s print-src | sed 's@src/main.c @@') -o "$root/check" \
    $(sdl2-config --libs) $flags -lm -lpthread
export OD2_TEST=1 SDL_VIDEODRIVER=dummy
cd "$root"
mkdir -p music empty
kick() { ffmpeg -loglevel error -f lavfi -i "aevalsrc='0.7*sin(2*PI*55*t)*exp(-14*mod(t,60/$1))':s=44100:d=60" "music/$2.wav"; }
kick 120 Kick; kick 130 Other
ffmpeg -loglevel error -f lavfi -i 'sine=frequency=440:duration=60' music/Tone.wav
[ $# -gt 0 ] || set -- '2 1' '3 1' '3 0' '2 1 live'
failed=0
for config in "$@"; do rm -rf host client; ./check $config || failed=1; done
cd ../..
[ $failed = 1 ] || [ -n "${OD2_KEEP:-}" ] || rm -rf "$root"
exit $failed
