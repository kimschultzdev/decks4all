#!/bin/sh
# The impulse effects in an offline render (OD2_WAV): the same script gives the
# same bytes, SWELL held through a tempo change, and it is heard. And the test
# command cbload: average and highest since it was last asked. Run from the
# project root after make host.
. test/rec_lib.sh
export OD2_WAIT_LIBRARY=1 OD2_WAIT_ANALYSIS=1
# noise hits at 120 BPM over a low tone: a grid, so that SWELL follows the tempo
ffmpeg -loglevel error -f lavfi -i "aevalsrc=0.6*(random(0)-0.5)*exp(-30*mod(t\,0.5))+0.1*sin(2*PI*220*t):d=30:s=44100" -ac 2 "$base/music/beat.wav"
export OD2_LOAD_A="$base/music/beat.wav"
render() {   # render <name> <stick from 2 to 6 s>: into <name>.wav
  printf 'fx_au = 12\n' >"$base/data/settings.conf"
  OD2_WAV="$base/$1.wav" app "$1" "0:browser=0,0:stickAy=0,0:A.play,2:stickAy=$2,3:A.tempo=0.06,4:A.tempo=-0.04,5:A.tempo=0.02,6:stickAy=0" 8
}
render one -1
render two -1
render dry 0
has one "BPM PLAY"
hasnt one " 0.00 BPM PLAY"
cmp "$base/one.wav" "$base/two.wav" || { echo "FAIL impulse_render: two renders differ"; exit 1; }
if cmp -s "$base/one.wav" "$base/dry.wav"; then echo "FAIL impulse_render: SWELL is not heard"; exit 1; fi

# RESPONSE playing a file of its own: the same bytes twice, and another sound than
# Spring; when the file is not there the track is left alone
mkdir -p "$base/data/impulses"; cp assets/impulses/Spring.wav "$base/data/impulses/"
ffmpeg -loglevel error -f lavfi -i "aevalsrc=(random(1)-0.5)*exp(-8*t):d=0.6:s=48000" -ac 2 "$base/data/impulses/room.wav"
object() {   # object <name> <file name in the settings> [<stick from 2 to 6 s>]
  printf 'fx_au = 14\nfxp_object_file = %s\n' "$2" >"$base/data/settings.conf"
  OD2_WAV="$base/$1.wav" app "$1" "0:browser=0,0:stickAy=0,0:A.play,2:stickAy=${3:--1},6:stickAy=0" 8
}
object own1 room.wav
object own2 room.wav
object spring Spring.wav
object gone nowhere.wav
object plain nowhere.wav 0
cmp "$base/own1.wav" "$base/own2.wav" || { echo "FAIL impulse_render: two renders with an own file differ"; exit 1; }
if cmp -s "$base/own1.wav" "$base/spring.wav"; then echo "FAIL impulse_render: the own file is not heard"; exit 1; fi
cmp "$base/gone.wav" "$base/plain.wav" || { echo "FAIL impulse_render: with a missing file the track is changed"; exit 1; }
if cmp -s "$base/spring.wav" "$base/plain.wav"; then echo "FAIL impulse_render: RESPONSE is not heard"; exit 1; fi

# two impulse effects on a deck: the engine silences the waiting one in a copy of
# the amounts, so the locked UP keeps its amount while DOWN is held
printf 'fx_au = 12\nfx_ad = 14\n' >"$base/data/settings.conf"
OD2_WAV="$base/two-fx.wav" app locked "0:browser=0,0:stickAy=0,0:A.play,1:stickAy=-1,1.2:press=SELECT,1.3:release=SELECT,1.4:stickAy=0,2:stickAy=1,3:fxstate" 4
has locked 'fxstate: A up 1.00 dn 1.00 lock 1/0'

# cbload: work, then rest, then the first call: its average covers the work (a
# recent average would not). The second call covers rest alone.
export OD2_LOAD_B="$base/music/beat.wav"
printf 'fx_au = 12\nfx_ad = 14\nfx_bu = 12\nfx_bd = 14\n' >"$base/data/settings.conf"
app load "0:browser=0,0:A.play,0:B.play,0:A.tempo=0.06,0:B.tempo=0.06,0:A.filter=0.8,0:B.filter=0.8,4:A.play,4:B.play,4:A.filter=0,4:B.filter=0,7:cbload,10:cbload" 11
avg() { grep '] cbload:' "$base/load.log" | sed -n "$1p" | sed 's/.*avg \([0-9.]*\) %.*/\1/'; }
max() { grep '] cbload:' "$base/load.log" | sed -n "$1p" | sed 's/.*max \([0-9.]*\) %.*/\1/'; }
grep '] cbload:' "$base/load.log" | sed 's/.*] /impulse_render: /'
awk -v a="$(avg 1)" -v b="$(avg 2)" -v m="$(max 1)" 'BEGIN{ exit !(a > 3 * b && a > 0 && m >= a) }' ||
  { echo "FAIL impulse_render: cbload: first average $(avg 1), second $(avg 2)"; exit 1; }
ok impulse_render
