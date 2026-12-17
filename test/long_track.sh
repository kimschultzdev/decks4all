#!/bin/sh
# Long tracks: a 70-minute MP3 with a 2-minute decoding window plays in
# full length without holding the whole track in memory, follows the
# playhead forwards, through a loop longer than the window and in reverse,
# without a single silent block, and its analysis is cached.
set -eu
base=$(mktemp -d build/long-track.XXXXXX)
mkdir "$base/music" "$base/data"
song="$base/music/long mix.mp3"
# 70 min: pink noise with a 125 BPM kick (0.48 s), mono 64 kbps
ffmpeg -loglevel error -f lavfi -i "anoisesrc=d=4200:c=pink:r=44100:a=0.2" \
  -f lavfi -i "sine=f=60:r=44100:d=4200,volume='if(lt(mod(t,0.48),0.06),1,0)':eval=frame" \
  -filter_complex amix=inputs=2 -ac 1 -b:a 64k "$song"
cat >"$base/data/settings.conf" <<EOF
acache_pre_s = 5
acache_window_s = 120
acache_lowres = 0
EOF
run() {  # name seconds script [extra env]
  SDL_VIDEODRIVER=dummy OD2_TEST=1 OD2_DATA="$base/data" OD2_MUSIC="$base/music" OD2_LOAD_A="$song" \
    OD2_WAIT_ANALYSIS=1 OD2_PACE=5 OD2_SECONDS="$2" OD2_SCRIPT="$3" build/decks4all.host >"$base/$1.log" 2>&1
}
fail() { echo "long_track: $*"; exit 1; }

# play 0 -> 200 s, loop 20 .. 200 s (180 s, longer than the window) for 40 s,
# leave the loop, reverse for 30 s
run play 290 "0:A.play,20:A.in,200:A.out,240:A.loop,245:A.rev,275:A.rev"
log="$base/play.log"
grep -q 'load: long mix windowed: 4200\.0 s' "$log" || { grep 'load:' "$log"; fail "not windowed at full length"; }
grep -q 'test: [0-9]* playing blocks, 0 silent' "$log" || { grep 'test:' "$log"; fail "silent blocks while playing"; }
peak=$(sed -n 's/.*pcm: peak \([0-9]*\) MB.*/\1/p' "$log" | tail -1)
[ -n "$peak" ] && [ "$peak" -le 40 ] || fail "decoded audio peak ${peak:-?} MB (want <= 40 MB; the whole track is 740 MB)"
# the loop really looped (position went back to ~20 s after 200 s) and reverse ran backwards
grep -qE 't=2[23][0-9]\.0  A +(2[0-9]|[3-9][0-9]|1[0-9][0-9])\.[0-9]+s' "$log" || fail "loop did not wrap"
a=$(sed -n 's/.*t=250\.0  A *\([0-9.]*\)s.*/\1/p' "$log"); b=$(sed -n 's/.*t=270\.0  A *\([0-9.]*\)s.*/\1/p' "$log")
awk -v a="$a" -v b="$b" 'BEGIN { exit !(b < a - 15) }' || fail "reverse did not go backwards ($a -> $b)"

# cached: a restart takes the analysis from the cache (deck and library)
run again 1 ""
grep -q '1 tracks (1 already analysed)' "$base/again.log" || { grep 'library:' "$base/again.log"; fail "analysis not cached"; }
if grep -q 'analysis: long mix' "$base/again.log"; then fail "deck analysed again"; fi
echo "long_track: ok (peak $peak MB)"
rm -rf "$base"
