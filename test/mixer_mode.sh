#!/bin/sh
# Mixer mode (double deck): the shoulders pick each deck's strip control, the
# sticks set it, EQ stops at 0 dB, left / right still jogs, and the shoulders
# get their own functions back afterwards. Run from the project root after
# make host. Needs ffmpeg.
set -eu
root=$(mktemp -d build/mixer-mode.XXXXXX)
echo "Test output in $root"
mkdir "$root/music" "$root/double" "$root/single"
ffmpeg -loglevel error -f lavfi -i 'aevalsrc=0.7*sin(2*PI*60*t)*exp(-16*mod(t\,0.46875)):d=40' "$root/music/Beat.wav"
export SDL_VIDEODRIVER=dummy OD2_TEST=1 OD2_MUSIC="$root/music" OD2_WAIT_LIBRARY=1 OD2_WAIT_ANALYSIS=1 \
       OD2_LOAD_A="$root/music/Beat.wav" OD2_LOAD_B="$root/music/Beat.wav" OD2_SECONDS=5

fail() { echo "FAIL: $1"; exit 1; }
check() { awk "BEGIN { exit !($1) }" || fail "$2 ($1)"; }   # check 'EXPR' WHAT
get() {                                                     # get N FIELD: from the Nth mixstate line
    grep 'mixstate:' "$log" | sed -n "$1p" | sed 's/.*mixstate: //' | awk -v k="$2" '{
        v["mode"]=$2; v["selA"]=$4; v["selB"]=$5; v["Avol"]=$9; v["Ahi"]=$11; v["Blow"]=$21; v["Bvol"]=$17; v["mixer"]=$24
        print v[k] }'
}
# the mixer-mode toggle needs a button: START + UP, which every pad has
printf 'pad plain L1 A_SYNC\npad plain L2 A_LOOP\npad plain R1 B_SYNC\npad plain R2 B_LOOP\npad plain START BROWSER\npad start UP MIX_MODE\nstart_layer_saved 1\n' > "$root/double/mapping.conf"

log="$root/double.log"
OD2_DATA="$root/double" OD2_SCRIPT="0:browser=0,0:mixstate,\
0.1:press=START,0.1:press=UP,0.1:release=UP,0.1:release=START,0.1:mixstate,\
0.2:stickAy=1,0.7:stickAy=0,0.7:mixstate,\
0.8:press=L2,0.8:release=L2,0.8:state,0.8:mixstate,\
0.9:press=L1,0.9:release=L1,0.9:mixstate,\
1.0:press=L1,1.0:release=L1,1.0:press=L1,1.0:release=L1,1.0:press=L1,1.0:release=L1,1.0:mixstate,\
1.1:stickAy=-1,1.4:stickAy=0,1.4:mixstate,\
1.5:stickAy=1,2.5:mixstate,2.5:stickAy=0,\
2.6:stickAy=1,2.8:stickAy=0,2.8:mixstate,\
3.0:stickAx=1,3.1:controlstate,3.1:stickAx=0,3.1:mixstate,\
3.2:press=R1,3.2:release=R1,3.2:stickBy=1,3.5:stickBy=0,3.5:mixstate,\
3.6:press=START,3.6:press=UP,3.6:release=UP,3.6:release=START,3.6:mixstate,\
3.7:press=L2,3.7:release=L2,3.7:state" build/decks4all.host >"$log" 2>&1

test "$(get 1 mode)" = 0 || fail "starts off"
test "$(get 2 mode)" = 1 || fail "START + UP turns it on"
test "$(get 2 selA) $(get 2 selB)" = "7 7" || fail "both decks start on VOL"
check "$(get 3 Avol) < 0.7 && $(get 3 Avol) > 0.3" "stick down lowers A's fader"
check "$(get 3 Bvol) == 1" "B's fader is left alone"
grep -q 'state: A play [01] .* loop 0 ' "$log" || fail "L2 picks in mixer mode, it does not loop"
test "$(get 4 selA)" = 0 || fail "L2 from VOL goes round to HI"
test "$(get 5 selA)" = 7 || fail "L1 from HI goes round to VOL"
test "$(get 6 selA)" = 0 || fail "L1 three times: up from VOL to HI"
check "$(get 7 Ahi) > 0.6" "stick up raises A's HI"
check "$(get 8 Ahi) == 0.5" "held down, HI stops at 0 dB"
check "$(get 9 Ahi) < 0.45" "pushed again, HI goes past 0 dB"
grep -q 'controls: jog 1.00' "$log" || fail "left / right still jogs"
check "$(get 10 Ahi) == $(get 9 Ahi)" "jogging leaves the EQ alone"
check "$(get 11 Blow) < 0.45" "R1 then the right stick: B's LOW"
test "$(get 12 mode)" = 0 || fail "START + UP turns it off"
grep -q 'state: A play [01] .* loop 1 ' "$log" || fail "after mixer mode L2 loops again"

# single deck: the same button opens the deck's MIXER panel
printf 'single_deck = 1\n' > "$root/single/settings.conf"
printf 'pad plain Y MIX_MODE\npad plain START BROWSER\nstart_layer_saved 1\nperformance_layer_saved 1\nsingle_controls 2\n' > "$root/single/mapping-single.conf"
log="$root/single.log"
OD2_DATA="$root/single" OD2_SCRIPT="0:browser=0,0.1:press=Y,0.1:release=Y,0.2:mixstate" build/decks4all.host >"$log" 2>&1
test "$(get 1 mode) $(get 1 mixer)" = "0 1" || fail "single deck: opens the MIXER panel"

echo 'Mixer mode checks passed'
[ -n "${OD2_KEEP:-}" ] || rm -rf "$root"
