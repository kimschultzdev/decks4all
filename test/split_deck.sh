#!/bin/sh
# Offline four-channel captures expose the two stereo buses together.
set -eu
root=$(mktemp -d build/split-test.XXXXXX)
echo "Split deck captures in $root"
mkdir "$root/music" "$root/data"
export OD2_TEST=1 SDL_VIDEODRIVER=dummy OD2_DATA="$root/data" OD2_MUSIC="$root/music"
export OD2_WAIT_LIBRARY=1 OD2_WAIT_ANALYSIS=1 OD2_SECONDS=6 OD2_ARR_CH=4
export OD2_LOAD_A="$root/a.wav" OD2_LOAD_B="$root/b.wav"
tone() {
    ffmpeg -loglevel error -f lavfi -i "aevalsrc=0.1*sin(2*PI*$1*t)|0.1*sin(2*PI*$2*t):d=14" "$3"
}
tone 220 330 "$OD2_LOAD_A"
tone 440 550 "$OD2_LOAD_B"
tone 660 770 "$root/music/grid.wav"
for mode in 4 5; do
    OD2_WAV_ARR="$root/$mode.wav" OD2_SCRIPT="0:autogain=0,0:outmode=$mode,0:mono=1,0:pflA=1,0:xfade=0,0:A.play,0:B.play,1:xfade=1,1:B.play,1:editor=0,1:press=START,1:release=START,1.5:shot=$root/preview.png,2:B.play,2.5:shot=$root/busy.png,3:A.play,3:press=START,3:release=START,4:edclose,4:B.play,4:editor=0,4:press=START,4:release=START,5:edclose,5:settings=1,5:sub=2,5:shot=$root/mode$mode.png,5:subsel=2,5:press=RIGHT,5:release=RIGHT,5:settings=0,5:A.play,5:B.play" build/decks4all.host
done
python3 - "$root" <<'PY'
import array, sys, wave
for mode in (4, 5):
    with wave.open(f'{sys.argv[1]}/{mode}.wav','rb') as f:
        assert f.getnchannels()==4
        rate=f.getframerate()
        data=array.array('h',f.readframes(f.getnframes()))
    a,b,grid,quiet=[220,330],[440,550],[660,770],[0,0]
    for second,want in enumerate([a+b,a+grid,a+b,grid+b,quiet+grid,b+a if mode==4 else a+b]):
        measured=[]
        for ch in range(4):
            x=data[second*rate*4+rate*2+ch:(second+1)*rate*4:4]
            measured.append(2*sum(l<=0<r for l,r in zip(x,x[1:])))
            if want[ch]==0: assert not any(x)
        print(mode,second,measured)
        assert all(abs(x-y)<=4 for x,y in zip(measured,want)),want
PY
[ -n "${OD2_KEEP:-}" ] || rm -rf "$root"
