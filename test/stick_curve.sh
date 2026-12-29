#!/bin/sh
# Stick effects: the response curve, the maximum strength and the dead zone
# between the stick and the effect amount, and how they are saved. Deck A's up
# effect is HIGH-PASS and its down effect LOW-PASS. The learned reach starts at
# 0.72 and grows with the furthest push, so smaller pushes come first. Run from
# the project root after make host.
set -eu
export LC_ALL=C
mkdir -p build
base=$(mktemp -d build/stick-curve.XXXXXX)
echo "Test output in $base"
mkdir "$base/music"
unset OD2_DEADZONE

fail() { echo "stick_curve: $name: $1" >&2; exit 1; }
run() {   # run <name> <settings.conf lines> <script> [VAR=value]
  name=$1; mkdir "$base/$name"; log="$base/$name.log"; conf="$base/$name/settings.conf"
  [ -z "$2" ] || printf '%b' "$2" > "$conf"
  env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy OD2_TEST=1 OD2_DATA="$base/$name" OD2_MUSIC="$base/music" \
    OD2_SECONDS=2 OD2_SCRIPT="0:browser=0,$3" ${4:-} build/decks4all.host >"$log" 2>&1
}
expect() {   # expect <tag> <N> <text>: the Nth "<tag>:" log line ends in <text>
  got=$(grep "] $1:" "$log" | sed -n "$2p" | sed "s/.*] $1: //")
  [ "$got" = "$3" ] || fail "$1 line $2: expected '$3', got '${got:-nothing}'"
  echo "stick_curve: $name: $got"
}
up() {       # up <N> <amount> <lock>: deck A's up effect in the Nth fxstate line
  got=$(grep '] fxstate:' "$log" | sed -n "$1p" | sed 's/.*fxstate: A up \([0-9.]*\) dn [0-9.]* lock \([01]\).*/\1 lock \2/')
  [ "$got" = "$2 lock $3" ] || fail "fxstate line $1: expected A up $2 lock $3, got ${got:-nothing}"
  echo "stick_curve: $name: A up $got"
}
saved() {    # saved <key> <value>
  got=$(sed -n "s/^$1 = //p" "$conf")
  [ "$got" = "$2" ] || fail "saved $1: expected $2, got ${got:-nothing}"
}

push='0.1:stickAy=-0.36,0.7:fxstate,0.8:stickAy=-1,1.4:fxstate,1.5:stickAy=0'
full='0.1:stickAy=-1,0.7:fxstate'
lock='0.1:stickAy=-1,0.2:press=SELECT,0.3:release=SELECT,0.4:stickAy=0,1.0:fxstate'

run default '' "$push"
up 1 0.50 0; up 2 1.00 0
run soft 'fxp_hpf_curve = 1\n' "$push"
up 1 0.25 0; up 2 1.00 0
run hard 'fxp_hpf_curve = 2\n' "$push"
up 1 0.75 0
run limit 'fxp_hpf_max = 70\n' "$full"
up 1 0.70 0
run lock 'fxp_hpf_max = 70\n' "$lock"
up 1 0.70 1
# a lock keeps the push, not the amount: curve and maximum of the effect shape it
# live, and it still unlocks. 0.36 of the 0.72 reach is half a push
half='0.1:stickAy=-0.36,0.5:press=SELECT,0.6:release=SELECT,0.7:stickAy=0,1.2:fxstate'
run relock '' "$half,\
1.3:fxp_hpf_max=70,1.8:fxstate,1.9:fxp_hpf_max=100,2.4:fxstate,\
2.5:fxp_hpf_curve=1,3.0:fxstate,3.1:fxp_hpf_curve=2,3.6:fxstate,\
3.7:stickAy=-1,3.8:press=SELECT,3.9:release=SELECT,4.0:stickAy=0,4.6:fxstate" OD2_SECONDS=5
up 1 0.50 1; up 2 0.35 1; up 3 0.50 1; up 4 0.25 1; up 5 0.75 1; up 6 0.00 0
# a lock made while SWITCH is on stays on, also in the 40..50 % band
run lock-switch 'fxp_hpf_curve = 3\n' "0.1:stickAy=-0.5,0.5:stickAy=-0.33,0.9:press=SELECT,1.0:release=SELECT,\
1.1:stickAy=0,1.6:fxstate,1.7:fxp_hpf_max=70,2.2:fxstate" OD2_SECONDS=3
up 1 1.00 1; up 2 0.70 1
# another effect on the locked stick action: that effect's maximum
run lock-effect 'fxp_echo_max = 60\n' "$lock,1.1:fxAu=3,1.6:fxstate" OD2_SECONDS=2
up 1 1.00 1; up 2 0.60 1
# settings that give 0 under a lock do not keep it from unlocking
run unlock-silent '' "0.1:stickAy=-0.26,0.5:press=SELECT,0.6:release=SELECT,0.7:stickAy=0,0.8:fxp_hpf_curve=3,\
1.3:fxstate,1.4:stickAy=-0.26,1.5:press=SELECT,1.6:release=SELECT,1.7:stickAy=0,2.3:fxstate" OD2_SECONDS=3
up 1 0.00 1; up 2 0.00 0
# the learned reach starts again when the dead zone changes: its scale changed
run reach '' "0.1:stickAy=-1,0.3:stickAy=-0.36,0.8:fxstate,0.9:stickAy=0,\
1.0:settings=1,1.0:settab=6,1.0:setsel=6,1.1:press=RIGHT,1.1:release=RIGHT,1.2:press=B,1.3:release=B,\
1.4:settings=0,1.5:stickAy=-0.36,2.0:fxstate" OD2_SECONDS=3
up 1 0.36 0; up 2 0.50 0
grep -q '^deadzone = 15' "$conf" || fail "the dead zone did not change"
# SWITCH: a push below half gives nothing and does not lock
run lock-zero 'fxp_hpf_curve = 3\n' "0.1:stickAy=-0.3,0.2:press=SELECT,0.3:release=SELECT,0.9:fxstate,1.0:stickAy=0,1.5:fxstate" OD2_SECONDS=2
up 1 0.00 0; up 2 0.00 0
# ... while such a push still unlocks
run unlock-zero '' "0.1:stickAy=-1,0.2:press=SELECT,0.3:release=SELECT,0.4:stickAy=0,0.5:fxp_hpf_curve=3,\
0.6:stickAy=-0.3,0.7:press=SELECT,0.8:release=SELECT,0.9:stickAy=0,1.5:fxstate" OD2_SECONDS=2
up 1 0.00 0
# SWITCH holds between 40 and 50 %; back in the centre it is off again, and
# each direction has its own state
run switch 'fxp_hpf_curve = 3\nfxp_lpf_curve = 3\n' "0.1:stickAy=-0.5,0.7:fxstate,\
0.8:stickAy=-0.33,1.4:fxstate,1.5:stickAy=0,1.6:stickAy=-0.33,2.2:fxstate,\
2.3:stickAy=-0.5,2.9:stickAy=0.33,3.5:fxstate,3.6:stickAy=-0.33,4.2:fxstate" OD2_SECONDS=5
up 1 1.00 0; up 2 1.00 0; up 3 0.00 0; up 4 0.00 0; up 5 0.00 0
grep '] fxstate:' "$log" | sed -n 4p | grep -q 'dn 0.00' || fail "down is off between 40 and 50 %"
# at rest both directions are off again, also when the curve was changed while
# the stick was pushed (the curve comes back in the same frame as the next half
# push): that push does not come on by itself
run switch-stale 'fxp_hpf_curve = 3\n' "0.1:stickAy=-0.5,0.7:fxstate,0.8:fxp_hpf_curve=0,\
0.9:stickAy=0,1.1:fxp_hpf_curve=3,1.1:stickAy=-0.33,1.7:fxstate" OD2_SECONDS=2
up 1 1.00 0; up 2 0.00 0
# a MIDI FX knob: the maximum, no curve; both effects, stick deck and mixer mode
midi='0.1:stickAy=0,0.1:midifxA=1,0.7:fxstate,0.8:midifxA=0.5,1.4:fxstate,1.5:midifxA=-1,2.1:fxstate'
midiconf='fxp_hpf_curve = 1\nfxp_hpf_max = 50\nfxp_lpf_max = 60\n'
run midi "$midiconf" "$midi" OD2_SECONDS=3
up 1 0.50 0; up 2 0.25 0
grep '] fxstate:' "$log" | sed -n 3p | grep -q 'dn 0.60' || fail "the down effect has its own maximum"
# a stick that SWITCH keeps off is still not at rest: the knob waits
run midi-switch 'fxp_hpf_curve = 3\n' "0.1:midifxA=1,0.1:stickAy=-0.3,0.7:fxstate"
up 1 0.00 0
# mixer mode: the stick sets the fader, the effect settings do not reach it
printf 'pad plain START BROWSER\npad start UP MIX_MODE\nstart_layer_saved 1\n' > "$base/mapping.conf"
mix='0.1:press=START,0.1:press=UP,0.1:release=UP,0.1:release=START,0.1:A.vol=0.2,0.2:stickAy=-1,0.7:stickAy=0,0.8:vols,0.8:mixstate'
mixrun() {   # mixrun <name> <settings.conf lines>
  name=$1; mkdir "$base/$name"; log="$base/$name.log"
  cp "$base/mapping.conf" "$base/$name/"; printf '%b' "$2" > "$base/$name/settings.conf"
  env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy OD2_TEST=1 OD2_DATA="$base/$name" OD2_MUSIC="$base/music" \
    OD2_SECONDS=1 OD2_SCRIPT="0:browser=0,$mix" build/decks4all.host >"$log" 2>&1
  grep -q '] mixstate: mode 1 ' "$log" || fail "mixer mode is not on"
  grep '] vols:' "$log" | sed 's/.*] vols: \(A [0-9.]*\).*/\1/'
}
plain=$(mixrun mixer '')
limited=$(mixrun mixer-limit 'fxp_hpf_max = 10\nfxp_hpf_curve = 1\n')
name=mixer
[ "$plain" != "A 0.200" ] || fail "the stick did not move the fader"
[ "$plain" = "$limited" ] || fail "fader differs with effect settings: $plain / $limited"
echo "stick_curve: $name: $plain with and without effect settings"
# the MIDI knob keeps its maximum there too
mix='0.1:press=START,0.1:press=UP,0.1:release=UP,0.1:release=START,0.1:stickAy=0,0.1:midifxA=1,0.7:fxstate,0.8:mixstate'
mixrun mixer-midi 'fxp_hpf_curve = 1\nfxp_hpf_max = 40\n' >/dev/null
up 1 0.40 0

# the dead zone of the raw axis
dz='0.1:rawdz=0.25,0.1:rawdz=-1'
run dz-default '' "$dz"
expect rawdz 1 '0.25 -> 0.13 (dead zone 14 %)'
expect rawdz 2 '-1.00 -> -1.00 (dead zone 14 %)'
run dz-30 'deadzone = 30\n' "$dz"
expect rawdz 1 '0.25 -> 0.00 (dead zone 30 %)'
run dz-env '' "$dz" OD2_DEADZONE=0.2
expect rawdz 1 '0.25 -> 0.06 (dead zone 20 %)'
run dz-env-row 'deadzone = 5\n' "$dz" OD2_DEADZONE=0.2
expect rawdz 1 '0.25 -> 0.21 (dead zone 5 %)'
run dz-env-high '' "$dz" OD2_DEADZONE=9
expect rawdz 1 '0.25 -> 0.00 (dead zone 30 %)'
run dz-env-bad '' "$dz" OD2_DEADZONE=junk
expect rawdz 1 '0.25 -> 0.21 (dead zone 5 %)'

# saving: an out-of-range dead zone is unset; an old file gives the defaults
save='0:settings=1,0.2:press=B,0.3:release=B'
run dz-99 'deadzone = 99\n' "$dz,$save"
expect rawdz 1 '0.25 -> 0.13 (dead zone 14 %)'
saved deadzone 0
run dz-4 'deadzone = 4\n' "$save"
saved deadzone 0
run old 'fps = 60\n' "$save"
saved deadzone 0
saved fxp_hpf_curve 0; saved fxp_hpf_max 100; saved fxp_hpf_1 1
saved fxp_echo_1 7; saved fxp_echo_2 10; saved fxp_freeze_curve 3
for fx in lpf:1 hpf:1 echo:2 reverb:2 roll:1 gate:2 crush:1 flanger:2 noise:4 freeze:3 swell:2 object:2; do
  for k in curve max $(seq "${fx#*:}"); do
    grep -q "^fxp_${fx%:*}_$k = " "$conf" || fail "fxp_${fx%:*}_$k is not saved"
  done
done
grep -q "^fxp_object_file = $" "$conf" || fail "fxp_object_file is not saved"
# what was saved is what is loaded again
run keep 'deadzone = 22\nfxp_hpf_curve = 2\nfxp_hpf_max = 35\nfxp_hpf_1 = 2\nfxp_freeze_2 = 0\n' "$save"
saved deadzone 22; saved fxp_hpf_curve 2; saved fxp_hpf_max 35; saved fxp_hpf_1 2; saved fxp_freeze_2 0

echo "stick_curve: ok"
rm -rf "$base"
