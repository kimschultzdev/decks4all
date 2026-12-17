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

# A: the library makes the copy in the background (no deck loaded) for a
# long track, not for a short one; then a deck's first load has it at once
ffmpeg -loglevel error -f lavfi -i "anoisesrc=d=30:c=pink:r=44100:a=0.2:seed=7" -ac 1 -b:a 64k "$base/music/short.mp3"
rm -rf "$base/data"; mkdir "$base/data"
conf 2 1
run lib 30 "0:waitlib"
[ "$(lowres_files)" -eq 1 ] || { grep 'library:' "$base/lib.log"; fail "library made $(lowres_files) low-res copies, want 1 (the long track only)"; }
grep -q 'library: long mix.mp3 low-res backup audio' "$base/lib.log" || { grep 'library:' "$base/lib.log"; fail "library did not log its low-res copy"; }
run deck 1 "" OD2_LOAD_A="$song" OD2_WAIT_ANALYSIS=1 OD2_PACE=5
if grep -q 'made low-res audio for' "$base/deck.log"; then fail "deck made the copy again"; fi
# A: tracks analysed before (cache, no copy yet) get one too
find "$base/data" -name '*.lowres' -delete
run again 30 "0:waitlib"
[ "$(lowres_files)" -eq 1 ] || { grep 'library:' "$base/again.log"; fail "no copy for a track analysed before"; }
# A: "Low-res in background" OFF: the library makes none
find "$base/data" -name '*.lowres' -delete
conf 2 0
run off 30 "0:waitlib"
[ "$(lowres_files)" -eq 0 ] || fail "library made a copy with background OFF"
# A: nor with low-res backup audio OFF, nor for a file held in RAM with DISC PLAY ONLY
conf 0 1
run lroff 30 "0:waitlib"
[ "$(lowres_files)" -eq 0 ] || fail "library made a copy with low-res backup audio OFF"
conf 1 1
run disconly 30 "0:waitlib"
[ "$(lowres_files)" -eq 0 ] || fail "library made a copy for a file that is held in RAM (DISC PLAY ONLY)"
# ... but with DISC PLAY ONLY for a file too big to hold in RAM (165 MB free)
run discbig 30 "0:waitlib" OD2_MEMAVAIL_MB=165
[ "$(lowres_files)" -eq 1 ] || { grep 'library:' "$base/discbig.log"; fail "no copy for a disc play file"; }

# C: cleanup when the library starts. Each copy and seek table names its
# track. Removed: the copy of a track that changed (at once), of a track
# that is gone and was not used for 30 days, temporary files older than an
# hour. Kept: copies in use, a gone track's copy used recently (the track
# may be on a drive that is not plugged in, or moved: same name, same copy).
conf 2 1
run seekmk 4 "0:A.play,1:A.seek=200,2:A.seek=20" OD2_LOAD_A="$song" OD2_WAIT_ANALYSIS=1 OD2_PACE=5
cdir=$(dirname "$(find "$base/data" -name '*.lowres' | head -1)")
seekf=$(find "$cdir" -name '*.seek' | head -1)
[ -n "$seekf" ] || fail "no seek table made (test setup)"
keep_lr=$(find "$cdir" -name '*.lowres' | head -1)
ln "$song" "$base/music/gone mix.mp3"
run gone 30 "0:waitlib"
gone_lr=$(ls -t "$cdir"/*.lowres | grep -v -e "$keep_lr" -e 0000000000000001 | head -1)
[ -n "$gone_lr" ] || fail "no copy for the second track (test setup)"
rm "$base/music/gone mix.mp3"
cp "$keep_lr" "$cdir/0000000000000001.lowres"           # names an existing track, but not this one: changed
cp "$seekf" "$cdir/0000000000000002.seek"
touch -d '2 hours ago' "$cdir/x.lowres.1-1.tmp"; touch "$cdir/y.lowres.1-2.tmp"
run clean1 2 "0:waitlib"
[ ! -e "$cdir/0000000000000001.lowres" ] || fail "copy of a changed track not removed"
[ ! -e "$cdir/0000000000000002.seek" ] || fail "seek table of a changed track not removed"
[ ! -e "$cdir/x.lowres.1-1.tmp" ] || fail "old temporary file not removed"
[ -e "$cdir/y.lowres.1-2.tmp" ] || fail "fresh temporary file removed (another writer's)"
[ -e "$gone_lr" ] || fail "copy of a gone track removed although used recently"
[ -e "$keep_lr" ] && [ -e "$seekf" ] || fail "copy or seek table in use removed"
grep -q 'library: removed 3 old cache files' "$base/clean1.log" || { grep 'library:' "$base/clean1.log"; fail "cleanup not logged"; }
touch -d '40 days ago' "$gone_lr"
run clean2 2 "0:waitlib"
[ ! -e "$gone_lr" ] || fail "copy of a gone track unused for 40 days not removed"
[ -e "$keep_lr" ] || fail "copy in use removed"
# a load marks a copy as used
touch -d '40 days ago' "$keep_lr"
run touch 1 "" OD2_LOAD_A="$song" OD2_WAIT_ANALYSIS=1
find "$keep_lr" -mtime -1 | grep -q . || fail "loading did not mark the copy as used"

# Settings > Audio cache figures: a deck with a long track loaded shows
# that track (its file, its low-res copy); the empty deck the 2 h reference
run status 3 "2:acachestatus" OD2_LOAD_A="$song" OD2_WAIT_ANALYSIS=1
line=$(grep 'acache status:' "$base/status.log" | tail -1)
fs=$(stat -c %s "$song")
echo "$line" | awk -v fs="$fs" '{
  for (i = 1; i <= NF; i++) { split($i, kv, "="); v[kv[1] (seen[kv[1]]++ ? "B" : "A")] = kv[2] }
  ok = v["refA"] == 0 && v["refB"] == 1 && v["filesA"] == fs && v["lowresA"] > 1000000 && v["lowresA"] < 3000000 && v["filesB"] > 100000000
  exit !ok }' || fail "page figures not from the loaded track: $line (file $fs bytes)"

# disc play follows the window set: with 250 MB free the 6-minute file is
# held in RAM with a 2:00 window, played from the disk with 5:00
printf 'acache_pre_s = 5\nacache_window_s = 120\nacache_lowres = 0\nacache_lowres_bg = 0\n' >"$base/data/settings.conf"
run win2 1 "" OD2_LOAD_A="$song" OD2_MEMAVAIL_MB=250
grep -q 'load: long mix windowed: .*in RAM' "$base/win2.log" || { grep 'load:' "$base/win2.log"; fail "2:00 window, 250 MB: not held in RAM"; }
sed -i 's/^acache_window_s = .*/acache_window_s = 300/' "$base/data/settings.conf"
run win5 1 "" OD2_LOAD_A="$song" OD2_MEMAVAIL_MB=250
grep -q 'load: long mix windowed: .*disc play' "$base/win5.log" || { grep 'load:' "$base/win5.log"; fail "5:00 window, 250 MB: not disc play"; }

# ... and the browser shows it at once: raising the window in Settings >
# Audio cache turns the long track's row yellow ("large file: disc play only")
printf 'acache_pre_s = 5\nacache_window_s = 120\nacache_lowres = 0\nacache_lowres_bg = 0\n' >"$base/data/settings.conf"
rights=$(awk 'BEGIN { for (i = 0; i < 8; i++) printf ",%.2f:press=RIGHT,%.2f:release=RIGHT", 2.1 + i * 0.05, 2.12 + i * 0.05 }')
run rows 6 "0:waitlib,0.5:browser=1,1:shot=$base/before.png,1.5:browser=0,2:settings=1,2:sub=9,2:subsel=1$rights,4.2:settings=0,4.4:browser=1,5.5:shot=$base/after.png" OD2_MEMAVAIL_MB=250
grep -q '^acache_window_s = 165$' "$base/data/settings.conf" || { grep acache_window "$base/data/settings.conf"; fail "window not raised to 2:45, the most 250 MB allow (test setup)"; }
yellow() {
  ffmpeg -loglevel error -i "$1" -f rawvideo -pix_fmt rgb24 -y "$1.rgb"
  python3 -c "import sys; b = open(sys.argv[1], 'rb').read(); print(sum(1 for i in range(0, len(b), 3) if b[i] > 70 and b[i + 1] > 60 and b[i + 2] < 0.5 * b[i + 1]))" "$1.rgb"
}
[ "$(yellow "$base/before.png")" -lt 1000 ] || fail "yellow disc-play row with a 2:00 window"
[ "$(yellow "$base/after.png")" -gt 10000 ] || fail "no yellow disc-play row after raising the window"

# before the analysis (library held back, nothing cached): the row is
# flagged from the length in the file's header
rm -rf "$base/data2"; mkdir "$base/data2"
printf 'acache_pre_s = 5\nacache_window_s = 120\nacache_lowres = 0\nacache_lowres_bg = 0\n' >"$base/data2/settings.conf"
env SDL_VIDEODRIVER=dummy OD2_TEST=1 OD2_DATA="$base/data2" OD2_MUSIC="$base/music" OD2_LIB_PAUSE=1 OD2_MEMAVAIL_MB=170 OD2_SECONDS=2 \
  OD2_SCRIPT="0.5:browser=1,1.5:shot=$base/unanalysed.png" build/decks4all.host >"$base/unanalysed.log" 2>&1
grep -q '(0 already analysed)' "$base/unanalysed.log" || fail "test setup: tracks already analysed"
if grep -q 'library: long mix.mp3 ->' "$base/unanalysed.log"; then fail "test setup: library analysed although held back"; fi
[ "$(yellow "$base/unanalysed.png")" -gt 10000 ] || fail "no yellow disc-play row for a long track not analysed yet"

echo "lowres_bg: ok"
rm -rf "$base"
