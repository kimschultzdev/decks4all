#!/bin/sh
# Exercise the same normalized SDL finger input and rendered hit areas as iPhone.
set -eu
root=$(mktemp -d build/touch.XXXXXX)
echo "Touch test output in $root"
mkdir "$root/music" "$root/data"
export OD2_MUSIC="$root/music" OD2_DATA="$root/data" OD2_TEST=1 OD2_TEST_TOUCH=1
export SDL_VIDEODRIVER=dummy OD2_WAIT_LIBRARY=1 OD2_WAIT_ANALYSIS=1 OD2_SECONDS=1
export OD2_LOAD_A="$root/music/Tone.wav" OD2_LOAD_B="$root/music/Tone.wav"
ffmpeg -loglevel error -f lavfi -i 'sine=frequency=440:duration=30' "$OD2_LOAD_A"
export OD2_RES=844x390
echo 'zoom_default = 6' > "$OD2_DATA/settings.conf"
# Simultaneous drags. Cross the decks vertically, lift, try an unrelated motion,
# then play with the transport buttons and bend in opposite directions.
OD2_SCRIPT="0:A.seek=10,0:B.seek=15,0:shot=$root/double.png,0:finger=1_d_.5_.25,0:finger=2_d_.5_.47,0:finger=1_m_.25_.47,0:finger=2_m_.75_.25,0:finger=1_u_.25_.47,0:finger=1_m_.1_.2,0:finger=2_u_.75_.25,0:click=2220450,0:click=8160450,0:finger=3_d_.5_.25,0:finger=4_d_.5_.47,0:finger=3_m_.25_.25,0:finger=4_m_.75_.47,0:finger=3_u_.25_.25,0:finger=4_u_.75_.47,0:click=5200450,0:shot=$root/browser.png,0:finger=5_d_.5_.25,0:finger=5_m_.2_.25,0:state" build/decks4all.host >"$root/double.log" 2>&1
grep -q 'touch 2m A 11.500 jog 0.00 B 13.500 jog 0.00' "$root/double.log"
grep -q 'touch 4m A 11.500 jog 1.00 B 13.500 jog -1.00' "$root/double.log"
grep -q 'touch 3u A 11.500 jog 0.00 B 13.500 jog -1.00' "$root/double.log"
grep -q 'touch 4u A 11.500 jog 0.00 B 13.500 jog 0.00' "$root/double.log"
grep -q 'touch 5m A 11.500 jog 0.00 B 13.500 jog 0.00' "$root/double.log"
grep -q 'browser 1' "$root/double.log"
grep -q '0 silent (dropouts)' "$root/double.log"
echo 'single_deck = 1
zoom_default = 4' > "$OD2_DATA/settings.conf"
OD2_SCRIPT="0:A.seek=10,0:A.tempo=0.05,0:shot=$root/single.png,0:finger=1_d_.5_.45,0:finger=1_m_.25_.45,0:finger=1_u_.25_.45,0:A.seek=0.1,0:finger=2_d_.5_.45,0:finger=2_m_.8_.45,0:finger=2_u_.8_.45,0:A.seek=29.9,0:finger=3_d_.5_.45,0:finger=3_m_.2_.45,0:finger=3_u_.2_.45,0:A.seek=5,0:finger=4_d_.5_.45,0:A.play,0:finger=4_m_.1_.45" build/decks4all.host >"$root/single.log" 2>&1
grep -q 'touch 1m A 11.050 jog 0.00' "$root/single.log"
grep -q 'touch 2m A 0.000 jog 0.00' "$root/single.log"
grep -q 'touch 3m A 30.000 jog 0.00' "$root/single.log"
grep -q 'touch 4m A 5.000 jog 0.00' "$root/single.log"
echo 'Waveform touch checks passed'

# A real audio render under jog should advance A faster, leave B paused,
# and return to neutral even if a finger stops moving without lifting.
echo 'zoom_default = 6' > "$OD2_DATA/settings.conf"
export OD2_RES=667x375
OD2_SCRIPT="0:A.seek=10,0:B.seek=12,0:A.play,0:shot=$root/small.png,0:finger=6_d_.6_.25,0:finger=7_d_.6_.47,0:finger=6_m_.3_.25,0:finger=7_m_.4_.47,0.2:wait=100,0.2:controlstate,0.2:finger=6_u_.3_.25" build/decks4all.host >"$root/bend.log" 2>&1
grep -q 'touch 7m A 10.000 jog 1.00 B 13.200 jog 0.00' "$root/bend.log"
grep -q 'controls: jog 0.00' "$root/bend.log"
awk '/touch 6u/ { if ($(NF-6) > 10.22 && $(NF-6) < 10.24 && $(NF-2) == 13.2) bent=1 } END {exit !bent}' "$root/bend.log"
echo 'Jog audio and idle release passed'
[ -n "${OD2_KEEP:-}" ] || rm -rf "$root"
