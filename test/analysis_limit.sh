#!/bin/sh
# Settings > LIBRARY > Analysis limit: a big list is analysed in the background
# only while the card has room; loaded tracks always are.
. test/rec_lib.sh
i=0; while [ $i -lt 104 ]; do i=$((i+1)); f="$base/music/T$(printf %03d $i).wav"; if [ $i = 1 ]; then ffmpeg -loglevel error -f lavfi -i 'aevalsrc=0.8*sin(2*PI*66*t)*exp(-9*mod(t\,0.5)):d=16' "$f"; else ln "$base/music/T001.wav" "$f"; fi; done
A="$base/music/T050.wav"
set_limit() { printf 'analysis_limit = %s\n' "$1" >"$base/data/settings.conf"; rm -rf "$base/data/cache"; }
n() { ls "$base/data/cache" 2>/dev/null | grep -c 'od2$' || true; }
set_limit 100; OD2_FREE_MB=400 OD2_LOAD_A="$A" OD2_WAIT_ANALYSIS=1 OD2_PACE=1 app short "0:libstate,1:libstate" 4
has short "not enough room: 104 of 104 tracks are not analysed"; has short "pending 0, limited 1"; has short "toast NOT ENOUGH ROOM TO ANALYSE 104 TRACKS: ONLY LOADED ONES (5000 ms)"
[ "$(n)" = 1 ] || { echo "FAIL short: $(n) analysed, want the loaded one"; exit 1; }
set_limit 100; OD2_FREE_MB=9000 OD2_WAIT_LIBRARY=1 app room "0:libstate" 1; has room "pending 0, limited 0"; hasnt room "not analysed in"; [ "$(n)" = 104 ] || { echo "FAIL room: $(n)"; exit 1; }
OD2_FREE_MB=400 app known "0:libstate" 2; hasnt known "not analysed in"                 # all done before: nothing to say
set_limit 250; OD2_FREE_MB=400 OD2_WAIT_LIBRARY=1 app under "0:libstate" 1; [ "$(n)" = 104 ] || { echo "FAIL under: $(n)"; exit 1; }
set_limit 0; OD2_FREE_MB=400 OD2_WAIT_LIBRARY=1 app off "0:libstate" 1; [ "$(n)" = 104 ] || { echo "FAIL off: $(n)"; exit 1; }
# raising the limit in Settings starts the analysis (row 4 of LIBRARY)
set_limit 100; OD2_FREE_MB=400 app raise "0.1:settings=1,0.1:settab=7,0.1:setsel=3,0.2:press=RIGHT,0.3:waitlib,1:libstate" 2; conf 'analysis_limit = 100'; has raise "pending 0, limited 0"; [ "$(n)" = 104 ] || { echo "FAIL raise: $(n)"; exit 1; }
ok analysis_limit
