#!/bin/sh
set -eu
base=$(mktemp -d build/features.XXXXXX)
mkdir "$base/data"
printf 'single_deck = 1\n' > "$base/data/settings.conf"
echo "Test outputs $base"
ffmpeg -loglevel error -f lavfi -i 'aevalsrc=0.8*sin(2*PI*66*t)*exp(-9*mod(t\,0.5)):d=24' "$base/One & Two.wav"
cat > "$base/rekordbox.xml" <<'XML'
<?xml version="1.0" encoding="UTF-8"?>
<DJ_PLAYLISTS Version="1.0.0"><COLLECTION Entries="2">
 <TRACK TrackID="15" Name="Signal &amp; Noise" Artist="Test DJ" Tonality="Am" Location="file://localhost/Volumes/Media/Music/One%20&amp;%20Two.wav" AverageBpm="120">
 <TEMPO Inizio="0.125" Bpm="120" Metro="4/4" Battito="1"/>
 <POSITION_MARK Type="0" Start="2.125" Num="0"/>
 <POSITION_MARK Type="4" Start="3.125" End="5.125" Num="-1"/>
 </TRACK>
 <TRACK TrackID="16" Location="https://invalid.example/other.wav" />
</COLLECTION><PLAYLISTS><NODE Type="0" Name="ROOT"><NODE Type="1" Name="Test playlist">
<TRACK Key="15"/><TRACK Key="16"/></NODE></NODE></PLAYLISTS></DJ_PLAYLISTS>
XML
export SDL_VIDEODRIVER=dummy OD2_DATA="$base/data" OD2_MUSIC="$base/rekordbox.xml" OD2_TEST=1 OD2_WAIT_LIBRARY=1 OD2_WAIT_ANALYSIS=1 OD2_LOAD_A="$base/One & Two.wav" OD2_SECONDS=7
OD2_SCRIPT="0:tags,0:bankstate,0:A.hot=0,0:bankstate,1:A.slip,1:A.roll,2:bankstate,3:A.rollup,3:bankstate,4:A.hot=2,5:A.mem,6:bankstate" build/decks4all.host >"$base/test.log" 2>&1
grep -q 'Deck tags Signal & Noise / Test DJ / Am' "$base/test.log"
grep -q "rekordbox XML loaded: 1 available" "$base/test.log"
grep -q 'mask=1 memory=1 bpm=120.00 grid=0.125' "$base/test.log"
grep -q 'loop=1 slip=1' "$base/test.log"
grep -q 'mask=5 memory=2' "$base/test.log"
OD2_MUSIC="$base/rekordbox.xml/@playlist-2" OD2_SCRIPT="0:bankstate,0:A.seek=6,0:A.in,1:A.seek=8,1:A.out,2:bankstate,3:A.loop,4:A.prev,5:bankstate" build/decks4all.host >"$base/second.log" 2>&1
grep -q 'mask=5 memory=2' "$base/second.log"
grep -q '1 playlist entries\|2 playlist entries' "$base/second.log"
grep -q 'loop=1' "$base/second.log"
grep 'mask=' "$base/"*.log
cc -O2 -I"$(sdl2-config --prefix)/include" $(sdl2-config --cflags) test/dvs_test.c third_party/xwax/timecoder.c third_party/xwax/lut.c -o build/dvs_test $(sdl2-config --libs) -lm
build/dvs_test

# Measure rendered audio as well as transport time. (+12, -12, +7 and reset
# must still advance at the original tempo through each WSOLA grain boundary.)
ffmpeg -loglevel error -f lavfi -i 'sine=frequency=440:duration=16' "$base/Tone.wav"
# Isolate B in the actual stereo mix. Moving A must leave it intact, then
# each full B filter must cut it and centering the stick must restore it.
mkdir "$base/dual"
OD2_DATA="$base/dual" OD2_MUSIC="$base/dual" OD2_LOAD_B="$base/Tone.wav" \
OD2_WAV="$base/deck-b.wav" OD2_SECONDS=5 \
OD2_SCRIPT="0:mautogain=0,0:autogain=0,0:xfade=1,0:B.play,1:stickAy=-1,2:stickBy=-1,3:stickBy=1,4:stickBy=0" build/decks4all.host >"$base/deck-b.log" 2>&1
python3 - "$base/deck-b.wav" <<'PY'
import array, sys, wave
with wave.open(sys.argv[1], 'rb') as audio:
    rate = audio.getframerate()
    samples = array.array('h', audio.readframes(audio.getnframes()))[::2]
peaks = [max(map(abs, samples[i*rate+rate//2:(i+1)*rate])) for i in range(5)]
print('B peaks (dry, A cut, B up, B down, restored)', peaks)
assert peaks[0] > 100 and max(peaks[2:4]) < peaks[0]*.01
assert all(abs(peaks[i]-peaks[0]) < peaks[0]*.02 for i in (1,4))
PY
OD2_MUSIC="$base" OD2_LOAD_A="$base/Tone.wav" OD2_WAV="$base/keys.wav" OD2_SECONDS=9 \
OD2_SCRIPT="0:A.play,0:A.shift=12,2:A.shift=-12,4:A.shift=7,6:A.shift=0,8:bankstate" build/decks4all.host >"$base/keys.log" 2>&1
grep -q 'pos=8.0' "$base/keys.log"
python3 - "$base/keys.wav" <<'PY'
import array,sys,wave
with wave.open(sys.argv[1],'rb') as f:
    rate=f.getframerate()
    data=array.array('h',f.readframes(f.getnframes()))[::2]
for sec,hz in [(0,880),(2,220),(4,659.255),(6,440)]:
    block=data[sec*rate+rate//2:sec*rate+rate//2+rate]
    count=sum(a<=0<b for a,b in zip(block,block[1:]))
    print('Key shift expected %.2f Hz, measured %d cycles/s' % (hz,count))
    assert abs(count-hz)<2
PY
OD2_SCRIPT="0:A.seek=8,0:A.play,1:A.sliprev=1,2:bankstate,3:A.sliprev=0,4:bankstate,4:A.rev,5:bankstate,5:A.rev,6:bankstate" build/decks4all.host > "$base/reverse.log" 2>&1
python3 - "$base/reverse.log" <<'PY'
import sys,re
points=[float(p) for p in re.findall(r'pos=(\d+\.\d+)',open(sys.argv[1]).read())]
print('Slip reverse and latched reverse positions',points)
assert len(points)==4 and all(abs(p-q)<.08 for p,q in zip(points,[8,12,11,12]))
PY
# Settings > Layout > Text size: LARGE and LARGEST lay a 1024x768 screen out at
# fewer lines (scaled up on the device), the choice is saved, and the next start uses it.
mkdir "$base/text"
OD2_DATA="$base/text" OD2_RES=1024x768 OD2_SECONDS=3 \
OD2_SCRIPT="0:settings=1,0:sub=6,0:subsel=12,1:press=RIGHT,1:release=RIGHT,2:press=RIGHT,2:release=RIGHT,2.5:settings=0" build/decks4all.host >"$base/text.log" 2>&1
grep -q 'text size 1: layout 912x684' "$base/text.log"
grep -q 'text size 2: layout 800x600' "$base/text.log"
grep -qx 'text_size = 2' "$base/text/settings.conf"
OD2_DATA="$base/text" OD2_RES=1024x768 OD2_SECONDS=1 OD2_SCRIPT="" build/decks4all.host >"$base/text-restart.log" 2>&1
grep -q 'text size 2: layout 800x600' "$base/text-restart.log"
echo "Text size: LARGE 912x684, LARGEST 800x600, saved and restored"
# Settings > Layout > Deck B's EQ / stem fader order: off by default, MIRRORED
# is saved, and the next start keeps it.
mkdir "$base/mirror"
OD2_DATA="$base/mirror" OD2_SECONDS=2 OD2_SCRIPT="0:settings=1,0.5:settings=0" build/decks4all.host >"$base/mirror-default.log" 2>&1
grep -qx 'layout_mirror_strip = 0' "$base/mirror/settings.conf"
OD2_DATA="$base/mirror" OD2_SECONDS=2 \
OD2_SCRIPT="0:settings=1,0:sub=6,0:subsel=13,0.5:press=RIGHT,0.5:release=RIGHT,1:settings=0" build/decks4all.host >"$base/mirror.log" 2>&1
grep -qx 'layout_mirror_strip = 1' "$base/mirror/settings.conf"
OD2_DATA="$base/mirror" OD2_SECONDS=2 OD2_SCRIPT="0:settings=1,0.5:settings=0" build/decks4all.host >"$base/mirror-restart.log" 2>&1
grep -qx 'layout_mirror_strip = 1' "$base/mirror/settings.conf"
echo "Mirrored mixer strip: off by default, saved and restored"
[ -n "${OD2_KEEP:-}" ] || rm -rf "$base"
