#!/bin/sh
# Run from project root after make host. Requires ffmpeg for synthetic audio.
set -eu
root=$(mktemp -d build/player-test.XXXXXX)
echo "Test output in $root"
mkdir "$root/music" "$root/data"
export OD2_MUSIC="$root/music" OD2_DATA="$root/data" OD2_TEST=1 SDL_VIDEODRIVER=dummy OD2_WAIT_LIBRARY=1 OD2_WAIT_ANALYSIS=1 OD2_SECONDS=6
export OD2_LOAD_A="$root/music/Night Drive.wav" OD2_LOAD_B="$root/music/Night Drive.wav"
ffmpeg -loglevel error -f lavfi -i 'aevalsrc=0.7*sin(2*PI*60*t)*exp(-16*mod(t\,0.46875))+0.3*sin(2*PI*440*t)*exp(-9*mod(t\,0.3125))+0.18*sin(2*PI*7000*t)*exp(-48*mod(t\,0.1171875)):d=60' "$OD2_LOAD_A"
run() {
    OD2_SCRIPT="$2" build/decks4all.host >"$root/$1.log" 2>&1
    grep -q '0 silent (dropouts)' "$root/$1.log"
    test -s "$root/$1.png"
}
echo 'single_deck = 1' > "$OD2_DATA/settings.conf"
for size in 720x720 640x480 480x320 1280x800; do
    export OD2_RES=$size
    run "$size" "0:xfade=1,0:A.seek=16,0:press=A,0:release=A,2:shot=$root/$size.png,3:press=SELECT,3:press=Y,3:release=Y,3:release=SELECT,3:state,4:press=SELECT,4:press=Y,4:release=Y,4:release=SELECT,4:press=R1,4:release=R1,5:state"
    grep -q 'A play 1 .* loop 1' "$root/$size.log"
    grep -q 'A play 1 .* loop 0' "$root/$size.log"
    grep -q 'JUMP +4' "$root/$size.log"
done
export OD2_RES=720x720
run mixer "0:press=A,1:shot=$root/before.png,1:click=6300660,2:shot=$root/mixer.png,3:click=4500590,3:press=START,3:press=Y,3:release=Y,3:release=START,4:state,4:shot=$root/hot.png"
grep -q 'browser 0' "$root/mixer.log"
echo 'single_deck = 2
wifi_role = 1' > "$OD2_DATA/settings.conf"
run multi "0:A.play,1:press=R3,1:release=R3,2:shot=$root/multi.png,3:settings=1,3:sub=7,4:shot=$root/network.png"
for dual in 1 2; do
    echo "double_screen = $dual
screen_mixers = 2" > "$OD2_DATA/settings.conf"
    run "dual$dual" "0:A.play,0:B.play,0:B.sync,2:shot=$root/dual$dual.png,2:shotB=$root/dual$dual-B.png,3:shot=$root/again.png,4:shotB=$root/again-B.png"
    test -s "$root/dual$dual-B.png"
    grep -q 'B .* PLAY' "$root/dual$dual.log"
done
echo 'Player checks passed'
# Exercise the centers of the four equal header buttons and both PERFORM pages.
for mode in 1 2; do
    echo "single_deck = $mode" > "$OD2_DATA/settings.conf"
    run "header$mode" "0:A.play,1:shot=$root/header$mode.png,1:click=4050028,2:click=4950028,3:click=5850028,4:click=6750042,5:state"
    grep -q 'Connect in Sync over WiFi' "$root/header$mode.log"
    grep -q 'keylock 0 .*browser 1 pfl 1' "$root/header$mode.log"
    run "performance$mode" "0:A.play,1:shot=$root/performance$mode.png,1:click=4500680,2:shot=$root/page1.png,2:click=4500680,3:shot=$root/page2.png,3:click=2250575,4:shot=$root/shift.png"
    grep -q 'KEY SHIFT +1' "$root/performance$mode.log"
done
echo 'Header and performance controls passed'

# Grid editor: START taps play, while START held maps the eight hotcue slots.
rm -f "$OD2_DATA/mapping-single.conf"
echo 'single_deck = 1' > "$OD2_DATA/settings.conf"
OD2_SCRIPT="0:editor=0,1:press=START,1:press=LEFT,1:press=UP,1:press=DOWN,1:press=RIGHT,1:press=Y,1:press=X,1:press=B,1:press=A,2:release=A,2:release=B,2:release=X,2:release=Y,2:release=RIGHT,2:release=DOWN,2:release=UP,2:release=LEFT,2:release=START,3:edclose,4:shot=$root/editor-hotcues.png" build/decks4all.host >"$root/editor_hotcues.log" 2>&1
test -s "$root/editor-hotcues.png"
cue_file=$(find "$OD2_DATA/cache" -name '*.cue' -print -quit)
test -n "$cue_file" && test "$(grep -Ec '^[0-7] ' "$cue_file")" -eq 8
echo 'Grid editor hotcue controls passed'

# Single-deck defaults and independent stick locks.
OD2_SCRIPT="0:stickAx=0.6,0:stickBx=1,0:press=X,0:release=X,0:press=L3,0:release=L3,0:press=LEFT,0:release=LEFT,0:state,1:controlstate,1:stickAx=0,1:stickBx=0,1:stickAy=-1,1:stickBy=0.5,1:press=SELECT,1:press=R3,1:release=R3,1:release=SELECT,1:stickAy=0,2:controlstate,2:fxstate,2:stickAy=1,2:press=SELECT,2:release=SELECT,2:stickAy=0,2:stickBy=0,2:press=Y,2:release=Y,3:controlstate,3:fxstate,3:press=Y,3:release=Y,3:press=SELECT,3:press=RIGHT,3:release=RIGHT,3:release=SELECT,3:state" build/decks4all.host >"$root/controls.log" 2>&1
grep -q 'keylock 0 .*xfade 0.45 .*pfl 1' "$root/controls.log"
grep -q 'jog 0.60 .*tempo 0.040' "$root/controls.log"
grep -q 'tempo 0.000 level 0.55 mixer 1' "$root/controls.log"
grep -q 'lock 1/1' "$root/controls.log"
grep -q 'xfade 1.00' "$root/controls.log"

# Single-deck default: SELECT+X is the HPF lock and must change the engine
# state (the status strip mirrors this value on the performance screen).
echo 'single_deck = 1' > "$OD2_DATA/settings.conf"
OD2_SCRIPT="0:press=SELECT,0:press=X,0:release=X,0:release=SELECT,1:state" build/decks4all.host >"$root/hpf.log" 2>&1
grep -q 'A play 0 .* hpf 1' "$root/hpf.log"

# Migrate the previous face defaults without losing learned wheel CCs.
echo 'midi cc 1 21 A_JOG
midi cc 1 22 A_JOG64
pad plain X A_LOOP
pad plain Y A_SYNC
pad plain L3 BANK
pad plain R3 MIXER
pad select Y A_KEYLOCK
pad plain A A_CUE' > "$OD2_DATA/mapping-single.conf"
OD2_SCRIPT="0:midi=B0_15_01,0:controlstate,0:midi=B0_15_7F,0:controlstate,0:midi=B0_16_41,0:controlstate,0:midi=B0_16_3F,0:controlstate,1:press=X,1:release=X,1:state" build/decks4all.host >"$root/jog.log" 2>&1
test "$(grep -c 'midi 0.16' "$root/jog.log")" -eq 2
test "$(grep -c 'midi -0.16' "$root/jog.log")" -eq 2
grep -q 'keylock 0' "$root/jog.log"
echo 'Stick, face button, D-pad and MIDI jog checks passed'

# An overview first rendered at 720 must cover the same pixels after
# widening as one drawn at full size from the start. Use two fixed positions.
export OD2_DATA="$root/overview" OD2_TEST_DESKTOP=1 OD2_RES=1920x780 OD2_SECONDS=3
mkdir -p "$OD2_DATA"
OD2_SCRIPT="0:A.seek=15,0:B.seek=45,0:settings=1,0:shot=$root/init.png,0:settings=0,0:resize=720x720,1:shot=$root/narrow.png,1:resize=1920x780,2:shot=$root/expanded.png" build/decks4all.host >"$root/resized.log" 2>&1
OD2_SCRIPT="0:A.seek=15,0:B.seek=45,2:shot=$root/wide.png" build/decks4all.host >"$root/wide.log" 2>&1
cmp "$root/expanded.png" "$root/wide.png"
echo 'Overview resize checks passed'
[ -n "${OD2_KEEP:-}" ] || rm -rf "$root"
