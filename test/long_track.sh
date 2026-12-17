#!/bin/sh
# Long tracks: a 70-minute MP3 with a 2-minute decoding window plays in
# full length without holding the whole track in memory, follows the
# playhead forwards, through a loop longer than the window and in reverse,
# without a single silent block, and its analysis is cached.
set -eu
export LC_ALL=C          # awk reads decimal points
base=$(mktemp -d build/long-track.XXXXXX)
mkdir "$base/music" "$base/data"
song="$base/music/long mix.mp3"
# 70 min: pink noise with a 125 BPM kick (0.48 s), mono 64 kbps
ffmpeg -loglevel error -f lavfi -i "anoisesrc=d=4200:c=pink:r=44100:a=0.2:seed=42" \
  -f lavfi -i "sine=f=60:r=44100:d=4200,volume='if(lt(mod(t,0.48),0.06),1,0)':eval=frame" \
  -filter_complex amix=inputs=2 -ac 1 -b:a 64k "$song"
cat >"$base/data/settings.conf" <<EOF
acache_pre_s = 5
acache_window_s = 120
acache_lowres = 0
EOF
run() {  # name seconds script [extra env...]
  name=$1 secs=$2 script=$3; shift 3
  env SDL_VIDEODRIVER=dummy OD2_TEST=1 OD2_DATA="$base/data" OD2_MUSIC="$base/music" OD2_LOAD_A="$song" \
    OD2_WAIT_ANALYSIS=1 OD2_PACE=5 OD2_SECONDS="$secs" OD2_SCRIPT="$script" "$@" build/decks4all.host >"$base/$name.log" 2>&1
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

# Jumps to positions that are not decoded: the deck keeps playing and lands
# late at target + elapsed time (late join), never silent. Two jumps in one
# block: the last wins. A hot cue is pre-decoded: no join. Jumps past the
# end clamp; PLAY right after a jump on a stopped deck waits for the audio.
# A second long file keeps the library busy: it pauses during the jumps.
ln "$song" "$base/music/long mix copy.mp3"
run jumps 40 "0:A.play,2:A.seek=2000,6:A.seek=3500,6:A.seek=500,10:A.seek=1200,12:A.hc=1,14:A.seek=3000,18:A.hc=1,22:A.seek=4195,29:A.seek=4100,29.5:A.seek=5000,31:A.seek=100,31:A.play"
log="$base/jumps.log"
grep -q 'test: [0-9]* playing blocks, 0 silent' "$log" || { grep -E 'test:|silent:' "$log" | head; fail "silent blocks around jumps"; }
targets=$(sed -n 's/.*join: target \([0-9]*\)\.[0-9]* s landed.*/\1/p' "$log" | tr '\n' ' ')
[ "$targets" = "2000 500 1200 3000 4195 " ] || fail "late joins at [$targets], want [2000 500 1200 3000 4195 ]"
# each landed at target + its lateness (within one block, 12 ms)
sed -n 's/.*join: target \([0-9.]*\) s landed at \([0-9.]*\) s, \([0-9.]*\) ms late.*/\1 \2 \3/p' "$log" |
  awk '{ d = ($2 - $1) - $3 / 1000; if (d < -0.012 || d > 0.012) { print "join off by " d " s"; bad = 1 } } END { exit bad }' || fail "late join not at target + elapsed"
grep -q 'library: paused for a jump' "$log" || fail "library did not pause for the jumps"
grep -qE 't= 28\.0  A 4200\.00s +[0-9.]+ BPM {6}' "$log" || { grep -E 't= 2[78]\.0' "$log"; fail "did not stop at the end"; }
grep -qE 't= 30\.0  A 4200\.00s' "$log" || { grep -E 't= (29|30)\.0' "$log"; fail "a jump past the end did not clamp"; }
grep -qE 't= 34\.0  A +10[1-3]\.[0-9]+s [0-9.]+ BPM PLAY' "$log" || { grep -E 't= 3[2-4]\.0' "$log"; fail "PLAY after a jump on a stopped deck"; }

# a slow first seek (the R36 needs ~10 s to build a 2 h MP3's seek table;
# simulated with 1.5 s, 7.5 s at the test's 5x pace): the join still lands at target + elapsed
find "$base/data" -name '*.seek' -delete
run slowseek 14 "0:A.play,2:A.seek=2000" OD2_TEST_SEEK_DELAY_MS=1500
log="$base/slowseek.log"
grep -q 'join: target 2000\.[0-9]* s landed' "$log" || { grep -E 'join:|acache:|t= *(2|6|8|10|12)\.0 ' "$log"; fail "after a slow first seek the jump never landed"; }
grep -q 'test: [0-9]* playing blocks, 0 silent' "$log" || fail "slow seek: silent blocks"

# cached: a restart takes the analysis from the cache (deck and library)
run again 1 ""
grep -qE "2 tracks \([12] already analysed\)" "$base/again.log" || { grep 'library:' "$base/again.log"; fail "analysis not cached"; }
if grep -q 'analysis: long mix' "$base/again.log"; then fail "deck analysed again"; fi
# low-res backup audio for all long tracks: the same jumps land on time
# (low-res first, then full quality), no late joins, no silent block
sed -i 's/^acache_lowres = .*/acache_lowres = 2/' "$base/data/settings.conf"
run lowres 24 "0:A.play,2:A.seek=2000,6:A.seek=3500,6:A.seek=500,10:A.seek=1200,14:A.seek=3000,18:A.seek=4195"
log="$base/lowres.log"
grep -q 'test: [0-9]* playing blocks, 0 silent' "$log" || { grep -E 'test:|silent:' "$log" | head; fail "low-res: silent blocks"; }
if grep -q 'join: target' "$log"; then grep 'join:' "$log"; fail "low-res: jumps joined late"; fi
[ "$(grep -c 'lowres: bridged' "$log")" -ge 4 ] || { grep -E 'lowres' "$log"; fail "low-res audio did not bridge the jumps"; }
grep -qE 't=  3\.0  A 2001\.0[0-9]s' "$log" || { grep 't=  3\.0' "$log"; fail "low-res: jump not on time"; }
sed -i 's/^acache_lowres = .*/acache_lowres = 0/' "$base/data/settings.conf"

# memory guard: the same long track on both decks with only 260 MB free (the files play from the disk)
# trims the windows (5 s message, logged); both play without a gap. Then,
# while both play, the window is lowered to 2:00 in the settings.
sed -i "s/^acache_window_s = .*/acache_window_s = 300/" "$base/data/settings.conf"
lefts=$(awk 'BEGIN { for (i = 0; i < 14; i++) printf "%s%.1f:press=LEFT,%.1f:release=LEFT", i ? "," : "", 20.2 + i * 0.6, 20.4 + i * 0.6 }')
SDL_VIDEODRIVER=dummy OD2_TEST=1 OD2_DATA="$base/data" OD2_MUSIC="$base/music" OD2_LOAD_A="$song" OD2_LOAD_B="$song" \
  OD2_MEMAVAIL_MB=260 OD2_WAIT_ANALYSIS=1 OD2_PACE=5 OD2_SECONDS=40 \
  OD2_SCRIPT="0:A.play,0:B.play,8:B.seek=2500,20:settings=1,20:sub=9,20:subsel=1,$lefts,30.5:press=B,30.5:release=B" \
  build/decks4all.host >"$base/guard.log" 2>&1
log="$base/guard.log"
grep -q 'Audio cache trimmed to [0-9]*:[0-9][0-9] per deck (low memory)' "$log" || { grep -E 'acache|trim' "$log" | head; fail "no trim message with 260 MB free"; }
grep -q 'test: [0-9]* playing blocks, 0 silent' "$log" || { grep -E 'test:|silent:' "$log" | head; fail "guard: silent blocks"; }
grep -q '^acache_window_s = 120$' "$base/data/settings.conf" || fail "window not lowered to 2:00 while playing"
now=$(sed -n 's/.*pcm: now \([0-9]*\) MB.*/\1/p' "$log" | tail -1)
[ -n "$now" ] && [ "$now" -le 60 ] || fail "decoded audio after lowering the window: ${now:-?} MB (want <= 60)"

# disc play: with 200 MB free the file is too big to hold in RAM; it plays
# from the disk, jumps join late without a gap, and the browser shows its
# row in yellow with "large file: disc play only"
SDL_VIDEODRIVER=dummy OD2_TEST=1 OD2_DATA="$base/data" OD2_MUSIC="$base/music" OD2_LOAD_A="$song" \
  OD2_MEMAVAIL_MB=200 OD2_WAIT_ANALYSIS=1 OD2_PACE=5 OD2_SECONDS=14 \
  OD2_SCRIPT="0:A.play,2:A.seek=2000,6:A.seek=3000,10:browser=1,12:shot=$base/disc.png" \
  build/decks4all.host >"$base/disc.log" 2>&1
log="$base/disc.log"
grep -q 'load: long mix windowed: 4200\.0 s, window [0-9:]*, disc play' "$log" || { grep 'load:' "$log"; fail "not disc play with 200 MB free"; }
grep -q 'test: [0-9]* playing blocks, 0 silent' "$log" || { grep -E 'test:|silent:' "$log" | head; fail "disc play: silent blocks"; }
[ "$(grep -c 'join: target' "$log")" -eq 2 ] || fail "disc play: jumps did not join"
ffmpeg -loglevel error -i "$base/disc.png" -f rawvideo -pix_fmt rgb24 -y "$base/disc.rgb"
python3 - "$base/disc.rgb" <<'PY' || fail "no yellow disc-play rows in the browser"
import sys
b = open(sys.argv[1], 'rb').read()
yellow = sum(1 for i in range(0, len(b), 3) if b[i] > 70 and b[i + 1] > 60 and b[i + 2] < 0.5 * b[i + 1])
print('yellow pixels', yellow)
sys.exit(0 if yellow > 10000 else 1)
PY

# review fixes ---------------------------------------------------------------
# C1: a late join into the last 3 s, then PLAY from the cue: the window
# behind the cue must refill (the cache manager must not stay stuck at the end)
run endjump 30 "0:A.play,2:A.seek=4198,6:A.play,25:A.hc=8"
grep -q 'test: [0-9]* playing blocks, 0 silent' "$base/endjump.log" || { grep -E 'test:|silent:' "$base/endjump.log" | head -3; fail "after a jump into the last 3 s: silent blocks"; }
# M6: PLAY latched within 4096 frames of the end starts (and stops at the end)
run latchend 6 "0:A.seek=4199.95,1:A.play"
grep -qE 't=  [3-5]\.0  A 4200\.00s' "$base/latchend.log" || { grep -E 't=  [2-5]\.0' "$base/latchend.log"; fail "PLAY near the end never started"; }
# I3: two decks, files in RAM are already spent: with 380 MB (fake) a 5:00
# window fits without trimming (counting the files twice trimmed it)
sed -i "s/^acache_window_s = .*/acache_window_s = 300/" "$base/data/settings.conf"
SDL_VIDEODRIVER=dummy OD2_TEST=1 OD2_DATA="$base/data" OD2_MUSIC="$base/music" OD2_LOAD_A="$song" OD2_LOAD_B="$song" \
  OD2_MEMAVAIL_MB=380 OD2_WAIT_ANALYSIS=1 OD2_PACE=5 OD2_SECONDS=20 OD2_SCRIPT="0:A.play,0:B.play" \
  build/decks4all.host >"$base/fit.log" 2>&1
if grep -q 'trimmed' "$base/fit.log"; then grep 'acache:' "$base/fit.log" | head -3; fail "guard trimmed although 5:00 windows fit"; fi
sed -i "s/^acache_window_s = .*/acache_window_s = 120/" "$base/data/settings.conf"
# I4: an on-time (low-res) jump fades in like every jump: no hard cut
sed -i 's/^acache_lowres = .*/acache_lowres = 2/' "$base/data/settings.conf"
SDL_VIDEODRIVER=dummy OD2_TEST=1 OD2_DATA="$base/data" OD2_MUSIC="$base/music" OD2_LOAD_A="$song" OD2_WAV="$base/lr.wav" \
  OD2_WAIT_ANALYSIS=1 OD2_PACE=5 OD2_SECONDS=8 OD2_SCRIPT="0:A.play,2:A.seek=2000,5:A.seek=3500" build/decks4all.host >"$base/lrcut.log" 2>&1
sed -i 's/^acache_lowres = .*/acache_lowres = 0/' "$base/data/settings.conf"
starts=$(sed -n 's/.*lowres: start at frame \([0-9]*\).*/\1/p' "$base/lrcut.log" | tr '\n' ' ')
[ -n "$starts" ] || fail "no low-res jump logged"
python3 - "$base/lr.wav" $starts <<'PY' || fail "low-res jump is a hard cut"
import sys, wave, array
w = wave.open(sys.argv[1], 'rb'); d = array.array('h', w.readframes(w.getnframes()))
for s in map(int, sys.argv[2:]):
    first = max(abs(d[2 * (s + i)]) for i in range(3))
    print('low-res jump at', s, 'first samples', first)
    if first > 1000: sys.exit(1)
PY

# caching off (enough memory on this host): the whole track is decoded into RAM
printf 'acache_off = 1\n' >>"$base/data/settings.conf"
run full 3 "0:A.play"
grep -q 'load: long mix decoded 4200\.0 s' "$base/full.log" || { grep 'load:' "$base/full.log"; fail "caching off: not decoded in full"; }
if grep -q 'windowed' "$base/full.log"; then fail "caching off: still windowed"; fi
# caching off without the memory for it: windowed after all, and a file too
# big to hold in RAM plays from the disk (as with caching on)
SDL_VIDEODRIVER=dummy OD2_TEST=1 OD2_DATA="$base/data" OD2_MUSIC="$base/music" OD2_LOAD_A="$song" \
  OD2_MEMAVAIL_MB=200 OD2_WAIT_ANALYSIS=1 OD2_PACE=5 OD2_SECONDS=3 OD2_SCRIPT="0:A.play" \
  build/decks4all.host >"$base/offdisc.log" 2>&1
grep -q 'windowed despite caching off' "$base/offdisc.log" || { grep 'load:' "$base/offdisc.log"; fail "caching off, 200 MB: not windowed"; }
grep -q 'load: long mix windowed: 4200\.0 s, window [0-9:]*, disc play' "$base/offdisc.log" || { grep 'load:' "$base/offdisc.log"; fail "caching off, 200 MB: file held in RAM instead of disc play"; }
echo "long_track: ok (peak $peak MB)"
rm -rf "$base"
