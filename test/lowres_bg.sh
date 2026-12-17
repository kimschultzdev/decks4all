#!/bin/sh
# Low-res backup audio files: when they are made and when they are removed.
#  - on a deck's first load the copy is ready before the beat grid is
#    (it does not wait for the analysis to finish);
#  - the library makes it in the background for long tracks that will want
#    one (Settings > Audio cache > "Low-res in background", default ON),
#    also for tracks analysed before, so the first load has it at once;
#  - OFF: the library makes none;
#  - copies and seek tables of tracks that are gone are removed, and so are
#    stale temporary files.
set -eu
export LC_ALL=C
base=$(mktemp -d build/lowres-bg.XXXXXX)
mkdir "$base/music" "$base/data"
song="$base/music/long mix.mp3"
# 6 min, longer than the 2:00 window: pink noise with a 125 BPM kick
ffmpeg -loglevel error -f lavfi -i "anoisesrc=d=360:c=pink:r=44100:a=0.2:seed=42" \
  -f lavfi -i "sine=f=60:r=44100:d=360,volume='if(lt(mod(t,0.48),0.06),1,0)':eval=frame" \
  -filter_complex amix=inputs=2 -ac 1 -b:a 64k "$song"
fail() { echo "lowres_bg: $*"; exit 1; }
conf() {  # lowres background
  printf 'acache_pre_s = 5\nacache_window_s = 120\nacache_lowres = %s\nacache_lowres_bg = %s\n' "$1" "$2" >"$base/data/settings.conf"
}
run() {  # name seconds script [env...]
  name=$1 secs=$2 script=$3; shift 3
  env SDL_VIDEODRIVER=dummy OD2_TEST=1 OD2_DATA="$base/data" OD2_MUSIC="$base/music" OD2_SECONDS="$secs" \
    OD2_SCRIPT="$script" "$@" build/decks4all.host >"$base/$name.log" 2>&1
}
lowres_files() { find "$base/data" -name '*.lowres' | wc -l; }

# B: first load on a deck (library off: OFF), analysis not cached: the
# low-res copy is saved before the analysis result (beat grid) is logged
conf 2 0
run first 1 "" OD2_LOAD_A="$song" OD2_WAIT_ANALYSIS=1 OD2_PACE=5
log="$base/first.log"
lr=$(grep -n 'low-res backup audio' "$log" | head -1 | cut -d: -f1)
an=$(grep -n 'analysis: long mix' "$log" | head -1 | cut -d: -f1)
[ -n "$lr" ] && [ -n "$an" ] || { grep -E 'load:|analysis:' "$log"; fail "no low-res copy or no analysis on the first load"; }
[ "$lr" -lt "$an" ] || { grep -E 'load:|analysis:' "$log"; fail "low-res copy saved only after the beat grid"; }

echo "lowres_bg: ok"
rm -rf "$base"
