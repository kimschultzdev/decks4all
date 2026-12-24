#!/bin/sh
# SD card test: a few seconds after start the largest files of the music
# folder are read (sequential and random); the result is logged and shown
# in Settings > Audio cache.
set -eu
base=$(mktemp -d build/sdtest.XXXXXX)
mkdir "$base/data" "$base/music"
for i in 1 2; do
  ffmpeg -loglevel error -f lavfi -i "anoisesrc=d=60:c=pink:r=44100:a=0.2" -ac 2 -c:a pcm_s16le "$base/music/noise $i.wav"
done
SDL_VIDEODRIVER=dummy OD2_TEST=1 OD2_DATA="$base/data" OD2_MUSIC="$base/music" OD2_PACE=1 OD2_SECONDS=8 \
  OD2_SCRIPT="7:settings=1,7:sub=9,7.5:shot=$base/page.png" build/decks4all.host >"$base/run.log" 2>&1
grep -qE 'sdtest: read [0-9.]+ MB/s seek [0-9.]+ ms typ [0-9.]+ ms worst \([1-9][0-9]* reads\)' "$base/run.log" || { grep sdtest "$base/run.log"; echo "sdtest: no result"; exit 1; }
test -s "$base/page.png"
# M12: no file can be opened: no crash
chmod 000 "$base/music/noise 1.wav" "$base/music/noise 2.wav"
SDL_VIDEODRIVER=dummy OD2_TEST=1 OD2_DATA="$base/data" OD2_MUSIC="$base/music" OD2_PACE=1 OD2_SECONDS=5 \
  OD2_SCRIPT="" build/decks4all.host >"$base/locked.log" 2>&1 || { tail -3 "$base/locked.log"; echo "sdtest: crashed with unreadable files"; exit 1; }
chmod 644 "$base/music/"*.wav
echo "sdtest: ok ($(sed -n 's/.*sdtest: \(read.*\)/\1/p' "$base/run.log"))"
rm -rf "$base"
