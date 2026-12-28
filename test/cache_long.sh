#!/bin/sh
# Tracks longer than MAX_WAVE_COLS (50 min before the long-track work) must
# be cached by the library's background analysis and not analysed again on
# every start; an older cache file holding more waveform columns than
# MAX_WAVE_COLS is accepted (truncated), not rejected.
set -eu
base=$(mktemp -d build/cache-long.XXXXXX)
mkdir "$base/music" "$base/data"
# 55 min: longer than the old 50 min cap. Pink noise with a 125 BPM kick.
ffmpeg -loglevel error -f lavfi -i "anoisesrc=d=3300:c=pink:r=44100:a=0.2:seed=42" \
  -f lavfi -i "sine=f=60:r=44100:d=3300,volume='if(lt(mod(t,0.48),0.06),1,0)':eval=frame" \
  -filter_complex amix=inputs=2 -ac 1 -b:a 64k "$base/music/long mix.mp3"
run() {
  SDL_VIDEODRIVER=dummy OD2_TEST=1 OD2_DATA="$base/data" OD2_MUSIC="$base/music" \
  OD2_WAIT_LIBRARY=1 OD2_SECONDS=1 OD2_SCRIPT="" build/decks4all.host >"$base/$1.log" 2>&1
}
run first
grep -q 'long mix.mp3 -> ' "$base/first.log" || { echo "first run did not analyse"; exit 1; }
run second
grep -q '1 tracks (1 already analysed)' "$base/second.log" || { echo "second run: not cached"; grep 'library:' "$base/second.log"; exit 1; }
if grep -q 'long mix.mp3 -> ' "$base/second.log"; then echo "second run analysed again"; exit 1; fi
# an oversized cache from older versions: more columns than MAX_WAVE_COLS
python3 - "$base/data/cache" <<'PY'
import glob, struct, sys
f = [p for p in glob.glob(sys.argv[1] + '/*.od2')][0]
b = bytearray(open(f, 'rb').read())
cols = struct.unpack_from('<I', b, 60)[0]
extra = 45000                                    # 5 min more at 150 columns/s
struct.pack_into('<I', b, 60, cols + extra)
b += bytes(3 * extra)
open(f, 'wb').write(b)
print('cache_long: oversized cache', cols, '->', cols + extra, 'columns')
PY
run third
grep -q '1 tracks (1 already analysed)' "$base/third.log" || { echo "oversized cache rejected"; grep 'library:' "$base/third.log"; exit 1; }
SDL_VIDEODRIVER=dummy OD2_TEST=1 OD2_DATA="$base/data" OD2_MUSIC="$base/music" OD2_LOAD_A="$base/music/long mix.mp3" \
  OD2_SECONDS=1 OD2_SCRIPT="" build/decks4all.host >"$base/deck.log" 2>&1
if grep -q '^.*analysis: long mix' "$base/deck.log"; then echo "deck load analysed again"; exit 1; fi
echo "cache_long: ok"
[ -n "${OD2_KEEP:-}" ] || rm -rf "$base"
