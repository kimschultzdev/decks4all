#!/bin/sh
# A long track that decodes shorter than its header says (a FLAC whose
# STREAMINFO claims 70 min but holds 20): playing across the real end stops
# there, without silent blocks and without the cache manager spinning.
set -eu
export LC_ALL=C
base=$(mktemp -d build/short-decode.XXXXXX)
mkdir "$base/music" "$base/data"
f="$base/music/liar.flac"
ffmpeg -loglevel error -f lavfi -i "anoisesrc=d=1200:c=pink:r=22050:a=0.2:seed=42" -ac 1 -c:a flac "$f"
python3 - "$f" <<'PY'
import sys
b = bytearray(open(sys.argv[1], 'rb').read())
assert b[:4] == b'fLaC'
si = 8                                   # STREAMINFO data after the block header
total = 70 * 60 * 22050
v = int.from_bytes(b[si + 10:si + 18], 'big')
v = (v & ~((1 << 36) - 1)) | total       # the low 36 bits of these 8 bytes: total samples
b[si + 10:si + 18] = v.to_bytes(8, 'big')
open(sys.argv[1], 'wb').write(b)
PY
printf 'acache_pre_s = 5\nacache_window_s = 120\nacache_lowres = 0\n' >"$base/data/settings.conf"
SDL_VIDEODRIVER=dummy OD2_TEST=1 OD2_DATA="$base/data" OD2_MUSIC="$base/music" OD2_LOAD_A="$f" OD2_WAIT_ANALYSIS=1 \
  OD2_PACE=5 OD2_SECONDS=30 OD2_SCRIPT="0:A.play,2:A.seek=1185" build/decks4all.host >"$base/run.log" 2>&1
grep -q 'windowed: 4200\.0 s' "$base/run.log" || { grep 'load:' "$base/run.log"; echo "short_decode: not windowed from the header"; exit 1; }
grep -q 'test: [0-9]* playing blocks, 0 silent' "$base/run.log" || { grep -E 'test:|silent:' "$base/run.log" | head -3; echo "short_decode: silent blocks past the real end"; exit 1; }
grep -qE 't= 2[0-9]\.0  A 1200\.[0-9]+s +[0-9.]+ BPM {6}' "$base/run.log" || { grep -E 't= 2[0-4]\.0' "$base/run.log"; echo "short_decode: did not stop at the real end"; exit 1; }
echo "short_decode: ok"
rm -rf "$base"
