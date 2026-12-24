#!/bin/sh
# Stick lights while playing: the modes written to the LED mode file
# (OD2_LED_DIR stands in for /sys/class/leds/joyled), and the start mode
# restored at the end and when the feature is switched off.
set -eu
export LC_ALL=C
mkdir -p build
base=$(mktemp -d build/sticklight-run.XXXXXX)
mkdir "$base/data" "$base/music" "$base/led"
# 24 s at 120 BPM (as test/features.sh): every track here ends within 30 s
ffmpeg -loglevel error -f lavfi -i 'aevalsrc=0.8*sin(2*PI*66*t)*exp(-9*mod(t\,0.5)):d=24' "$base/music/beat.wav"
run() {   # run <settings.conf lines> <script> <log name>
  printf 'current: red\n\navailable modes:\n  off\n  red\n' > "$base/led/mode"
  printf '%b' "$1" > "$base/data/settings.conf"
  env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy OD2_TEST=1 OD2_PACE=1 OD2_WAIT_ANALYSIS=1 \
    OD2_DATA="$base/data" OD2_MUSIC="$base/music" OD2_LOAD_A="$base/music/beat.wav" OD2_LED_DIR="$base/led" OD2_LED_LOG=1 \
    OD2_SECONDS=3 OD2_SCRIPT="$2" build/decks4all.host >"$base/$3.log" 2>&1
}
fail() { echo "sticklight_run: $1"; grep "sticklight:" "$base/$2.log" | head -20; exit 1; }
has() { grep -q "] sticklight: $2\$" "$base/$1.log"; }
last() { grep "] sticklight: " "$base/$1.log" | tail -1 | sed 's/.*sticklight: //'; }

run 'led_end = 0\n' "0:A.play" plays
has plays blue || fail "plays: no blue while deck A plays" plays
has plays red_green_blue && fail "plays: a white change while playing (no beat any more)" plays
[ "$(cat "$base/led/mode")" = red ] || fail "plays: the start mode was not restored (file: $(cat "$base/led/mode"))" plays
echo "sticklight_run: plays ok"

run '' "0:A.play" end
has end red && has end off || fail "end: no red / dark blink for a track ending within 30 s" end
has end blue && fail "end: the track-end blink should cover the playing colour" end
echo "sticklight_run: end ok"

run 'led_stop = 3\nled_idle = 2\n' "0:state" decks-off
has decks-off green || fail "decks-off: no green with a track loaded and nothing playing" decks-off
has decks-off blue && fail "decks-off: blue without playing" decks-off
echo "sticklight_run: decks-off ok"

run 'led_stop = 0\nled_idle = 0\nled_end = 0\n' "1:A.hot=0,2:A.hot=0" hot
has hot red_green_blue || fail "hot: no flash on a hot cue press" hot
echo "sticklight_run: hot ok"

run 'led_end = 0\n' "0:A.play,1.5:settings=1,1.5:sub=10,1.5:subsel=0,1.6:press=RIGHT,1.7:release=RIGHT" toggle
[ "$(last toggle)" = red ] || fail "toggle-off: the last write is $(last toggle), not the start mode" toggle
n=$(grep -c "] sticklight: red\$" "$base/toggle.log")
[ "$n" = 1 ] || fail "toggle-off: wrote the start mode $n times" toggle
echo "sticklight_run: toggle-off ok"

printf 'current: red\n' > "$base/led/mode"; chmod 444 "$base/led/mode"
printf 'led_end = 0\n' > "$base/data/settings.conf"
env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy OD2_TEST=1 OD2_PACE=1 OD2_WAIT_ANALYSIS=1 \
  OD2_DATA="$base/data" OD2_MUSIC="$base/music" OD2_LOAD_A="$base/music/beat.wav" OD2_LED_DIR="$base/led" OD2_LED_LOG=1 \
  OD2_SECONDS=2 OD2_SCRIPT="0:A.play" build/decks4all.host >"$base/ro.log" 2>&1 || fail "read-only: the run failed" ro
n=$(grep -c "] sticklight:" "$base/ro.log" || true)
[ "$n" = 1 ] || fail "read-only: $n sticklight log lines, expected one" ro
grep -q "] sticklight: cannot write" "$base/ro.log" || fail "read-only: no 'cannot write' line" ro
echo "sticklight_run: read-only ok"
chmod 644 "$base/led/mode"
# without OD2_LED_LOG: one line, not one per change
printf 'current: red\n' > "$base/led/mode"
printf 'led_end = 0\n' > "$base/data/settings.conf"
env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy OD2_TEST=1 OD2_PACE=1 OD2_WAIT_ANALYSIS=1 \
  OD2_DATA="$base/data" OD2_MUSIC="$base/music" OD2_LOAD_A="$base/music/beat.wav" OD2_LED_DIR="$base/led" \
  OD2_SECONDS=3 OD2_SCRIPT="0:A.play" build/decks4all.host >"$base/quiet.log" 2>&1
n=$(grep -c "] sticklight:" "$base/quiet.log" || true)
[ "$n" = 1 ] || fail "quiet: $n sticklight log lines without OD2_LED_LOG, expected one" quiet
[ "$(cat "$base/led/mode")" = red ] || fail "quiet: the start mode was not restored" quiet
echo "sticklight_run: quiet ok"
echo "sticklight_run: ok"
rm -rf "$base"
