#!/bin/sh
# Settings > CONTROLS: the Effect settings page and the Stick dead zone row.
# Every change is read back from settings.conf. OD2_PACE: in real time, and a
# stick at rest (which makes test mode run the held buttons), so a held button
# repeats as on the handheld. Run from the project root after
# make host.
set -eu
export LC_ALL=C
mkdir -p build
base=$(mktemp -d build/fx-page.XXXXXX)
echo "Test output in $base"
mkdir "$base/music"
unset OD2_DEADZONE

fail() { echo "fx_page: $name: $1" >&2; exit 1; }
# keys <key>...: BUTTON is a tap, BUTTON+N is held N tenths of a second, sN
# selects settings list row N, =CMD is a test command, ~N waits N tenths. Sets $script (CONTROLS tab open) and $secs.
keys() {
  t=1; script='0:stickAy=0,0:browser=0,0:settings=1,0:settab=6'
  for k; do
    case $k in
      =*) script="$script,$(at $t):${k#=}";;
      ~*) t=$((t + ${k#'~'}));;
      s*) script="$script,$(at $t):setsel=${k#s}";;
      *+*) script="$script,$(at $t):press=${k%+*},$(at $((t + ${k#*+}))):release=${k%+*}"; t=$((t + ${k#*+}));;
      *) script="$script,$(at $t):press=$k,$(at $t):release=$k";;
    esac
    t=$((t + 1))
  done
  secs=$((t / 10 + 1))
}
at() { echo "$(($1 / 10)).$(($1 % 10))"; }
run() {   # run <name> <settings.conf lines> <key>...
  name=$1; mkdir "$base/$name"; conf="$base/$name/settings.conf"; printf '%b' "$2" > "$conf"; shift 2
  keys "$@"
  env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy OD2_TEST=1 OD2_PACE=1 OD2_DATA="$base/$name" OD2_MUSIC="$base/music" \
    OD2_SECONDS=$secs OD2_SCRIPT="$script" build/decks4all.host >"$base/$name.log" 2>&1 || fail "exit"
}
up() {       # up <N> <amount>: deck A's up effect in the Nth fxstate line
  got=$(grep '] fxstate:' "$base/$name.log" | sed -n "$1p" | sed 's/.*fxstate: A up \([0-9.]*\) .*/\1/')
  [ "$got" = "$2" ] || fail "fxstate line $1: expected A up $2, got ${got:-nothing}"
  echo "fx_page: $name: A up $got"
}
saved() {   # saved <key> <value>
  got=$(sed -n "s/^$1 = //p" "$conf")
  [ "$got" = "$2" ] || fail "saved $1: expected $2, got ${got:-nothing}"
  echo "fx_page: $name: $1 = $got"
}

# the CONTROLS tab: mapping, four stick actions, Effect settings (row 5), dead
# zone (row 6). The page opens on deck A's up effect (HIGH-PASS); RIGHT on the
# Effect row is ECHO. curve SOFT, maximum 95 %, repeats one up (55 -> 60 %).
echo_keys="s5 A RIGHT DOWN RIGHT DOWN LEFT DOWN RIGHT"
run echo '' $echo_keys B
saved fxp_echo_curve 1; saved fxp_echo_max 95; saved fxp_echo_1 8; saved fxp_echo_2 10
saved fxp_hpf_curve 0; saved fxp_hpf_max 100
saved fx_au 2                      # the page does not change the deck's effect
# Reset (the last row): all of ECHO back, HIGH-PASS untouched; LEFT there does nothing
hpf='fxp_hpf_curve = 2\nfxp_hpf_max = 60\n'
all="$echo_keys DOWN RIGHT DOWN"
run noreset "$hpf" $all LEFT B
saved fxp_echo_max 95; saved fxp_echo_2 11
run reset "$hpf" $all A B
saved fxp_echo_curve 0; saved fxp_echo_max 100; saved fxp_echo_1 7; saved fxp_echo_2 10
saved fxp_hpf_curve 2; saved fxp_hpf_max 60
# ... and A only: RIGHT there does nothing either
run noreset-right "$hpf" $all RIGHT B
saved fxp_echo_max 95; saved fxp_echo_2 11

# tuning by ear: a held stick keeps sounding on this page (and does not move its
# cursor), a lower maximum is heard at once; other settings pages drop it
run held-stick '' s5 A =stickAy=-1 '~5' =fxstate DOWN DOWN LEFT '~5' =fxstate B '~5' =fxstate \
  s0 A '~5' =fxstate
up 1 1.00; up 2 0.95; up 3 0.00; up 4 0.00
saved fxp_hpf_max 95
# held: the maximum and the percentages repeat, the curve and the Effect row do not
run held-max '' s5 A DOWN DOWN LEFT+30 B
saved fxp_hpf_max 10
run held-pct 'fx_au = 3\n' s5 A DOWN DOWN DOWN LEFT+8 B
got=$(sed -n 's/^fxp_echo_1 = //p' "$conf"); [ "$got" -lt 6 ] || fail "held LEFT did not repeat on Repeats: $got"
echo "fx_page: $name: fxp_echo_1 = $got (from 7)"
run held-curve '' s5 A DOWN RIGHT+15 B
saved fxp_hpf_curve 1
run held-effect '' s5 A RIGHT+15 DOWN RIGHT B
saved fxp_echo_curve 1
# the effect the page opens on: deck A's up effect, LOW-PASS when that is OFF
run open-crush 'fx_au = 7\n' s5 A DOWN RIGHT B
saved fxp_crush_curve 1
run open-off 'fx_au = 0\n' s5 A DOWN RIGHT B
saved fxp_lpf_curve 1; saved fxp_hpf_curve 0

# FREEZE has three rows of its own: Repeat time is the last, 100 -> 200 ms
run freeze-repeat 'fx_au = 11\n' s5 A DOWN DOWN DOWN DOWN DOWN RIGHT B
saved fxp_freeze_1 0; saved fxp_freeze_2 1; saved fxp_freeze_3 3

# the dead zone: from the one in use, 1 % a step, 5 to 30
run dz '' s6 RIGHT B
saved deadzone 15
run dz-low '' s6 RIGHT LEFT+30 B
saved deadzone 5
run dz-high 'deadzone = 28\n' s6 RIGHT+15 B
saved deadzone 30

# single deck: two stick action rows are hidden, both new rows are there
run single 'single_deck = 1\n' s4 RIGHT s3 A DOWN RIGHT B
saved deadzone 15; saved fxp_hpf_curve 1
# ... and the page opens on the assigned deck's up effect (here deck B's)
run single-b 'single_deck = 2\nwifi_role = 1\nfx_bu = 7\n' s3 A DOWN RIGHT B
saved fxp_crush_curve 1; saved fxp_hpf_curve 0

echo "fx_page: passed"
rm -rf "$base"
