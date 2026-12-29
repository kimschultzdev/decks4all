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

# RESPONSE's files: its Sound row is the fourth, the files stand there by name,
# without .wav. fxsound: the row, the key and the line under the page.
wavfile() {   # wavfile <path> <seconds> <Hz>
  ffmpeg -loglevel error -y -f lavfi -i "sine=frequency=$3:duration=$2" -ac 1 -ar 44100 "$1"
}
sound() {     # sound <N> <sed expression>: from the Nth fxsound line
  grep '] fxsound:' "$base/$name.log" | sed -n "$1p" | sed -n "$2"
}
own() {       # own <name>: an impulses folder with two files for the next run
  mkdir -p "$base/$1/impulses"
  wavfile "$base/$1/impulses/Zz long name of a recording in a very big empty stairwell, take 14 (stereo).wav" 0.3 300
  wavfile "$base/$1/impulses/bell.wav" 0.3 600
}
prekeys() {   # like run, with the folder made first
  name=$1; own "$name"; conf="$base/$name/settings.conf"; printf '%b' "$2" > "$conf"; shift 2
  keys "$@"
  env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy OD2_TEST=1 OD2_PACE=1 OD2_DATA="$base/$name" OD2_MUSIC="$base/music" \
    OD2_SECONDS=$secs OD2_SCRIPT="$script" build/decks4all.host >"$base/$name.log" 2>&1 || fail "exit"
}
row() { sound "$1" 's/.*fxsound: \(.*\) | key .*/\1/p'; }
key() { sound "$1" 's/.*| key \([0-9]*\) |.*/\1/p'; }
helpline() { sound "$1" 's/.*| help //p'; }
is() { [ "$2" = "$3" ] || fail "$1: expected '$3', got '$2'"; echo "fx_page: $name: $1 = $2"; }

# choose it, leave: saved by name and read back
prekeys own 'fx_au = 14\n' s5 A DOWN DOWN DOWN RIGHT RIGHT '~5' =fxsound B
saved fxp_object_file bell.wav; saved fxp_object_1 0
is row "$(row 1)" bell
[ "$(key 1)" -ge 1 ] || fail "key of a file: $(key 1)"
keys s5 A =fxsound B
env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy OD2_TEST=1 OD2_PACE=1 OD2_DATA="$base/$name" OD2_MUSIC="$base/music" \
  OD2_SECONDS=$secs OD2_SCRIPT="$script" build/decks4all.host >"$base/$name.log" 2>&1 || fail "exit"
is "row after a restart" "$(row 1)" bell
saved fxp_object_file bell.wav
# LEFT from the first is the last file; a long name is saved and loaded whole
long="Zz long name of a recording in a very big empty stairwell, take 14 (stereo)"
prekeys longname 'fx_au = 14\n' s5 A DOWN DOWN DOWN LEFT =fxsound B
saved fxp_object_file "$long.wav"; is row "$(row 1)" "$long"
# Reset goes back to the first file, or to Spring.wav where there is one
prekeys reset "fx_au = 14\nfxp_object_file = $long.wav\n" s5 A DOWN DOWN DOWN DOWN DOWN DOWN A =fxsound B
saved fxp_object_file bell.wav; is row "$(row 1)" bell
mkdir -p "$base/spring/impulses"; wavfile "$base/spring/impulses/Spring.wav" 0.3 500
prekeys spring 'fx_au = 14\n' s5 A =fxsound B
saved fxp_object_file Spring.wav; is row "$(row 1)" Spring
# no file at all: the page says what to do
name=empty; mkdir -p "$base/$name/impulses"; conf="$base/$name/settings.conf"; printf 'fx_au = 14\n' >"$conf"
keys s5 A DOWN DOWN DOWN RIGHT =fxsound B
env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy OD2_TEST=1 OD2_PACE=1 OD2_DATA="$base/$name" OD2_MUSIC="$base/music" \
  OD2_SECONDS=$secs OD2_SCRIPT="$script" build/decks4all.host >"$base/$name.log" 2>&1 || fail "exit"
is row "$(row 1)" NONE; is key "$(key 1)" 0; saved fxp_object_file ""
is help "$(helpline 1)" "No sound: put WAV files into the Sound folder and open this page again."
prekeys slash 'fx_au = 14\nfxp_object_file = ../x.wav\n' s5 A =fxsound B
saved fxp_object_file bell.wav

# file_replaced: replaced while the app runs; reopening the page finds it, and
# the key goes up. Then deleted: the line under the page says so. Then a broken
# one. The files are changed here as soon as the app has logged where it is.
name=replaced; own $name; conf="$base/$name/settings.conf"; printf 'fx_au = 14\nfxp_object_file = bell.wav\n' >"$conf"
keys s5 A =fxsound B '~3' s5 A =fxsound B '~30' s5 A '~3' =fxsound B '~30' s5 A '~5' =fxsound B '~30' s5 A '~5' =fxsound B
: >"$base/$name.log"
after() {     # after <N> <command>...: runs it once the app has logged N fxsound lines
  n=$1; shift
  i=0; while [ "$(grep -c '] fxsound:' "$base/replaced.log")" -lt "$n" ]; do
    i=$((i + 1)); [ $i -lt 400 ] || return 1; sleep 0.05
  done
  "$@"
}
bell="$base/$name/impulses/bell.wav"
env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy OD2_TEST=1 OD2_PACE=1 OD2_DATA="$base/$name" OD2_MUSIC="$base/music" \
  OD2_SECONDS=$secs OD2_SCRIPT="$script" build/decks4all.host >"$base/$name.log" 2>&1 &
app=$!
after 2 wavfile "$bell" 0.5 800 || fail "no second fxsound line"
after 3 rm "$bell" || fail "no third fxsound line"
after 4 sh -c ': >"$1"' sh "$bell" || fail "no fourth fxsound line"
wait $app || fail "exit"
is "key, nothing changed" "$(key 2)" "$(key 1)"
[ "$(key 3)" -gt "$(key 2)" ] || fail "replaced file: key $(key 2), then $(key 3)"
echo "fx_page: $name: replaced: key $(key 2) -> $(key 3)"
is "help, replaced" "$(helpline 3 | cut -c1-27)" "Makes the track sound as if"
[ "$(key 4)" -gt "$(key 3)" ] || fail "deleted file: key $(key 3), then $(key 4)"
is "help, deleted" "$(helpline 4)" "bell.wav not found: the track plays unchanged."
is "row, deleted" "$(row 4)" bell
is "help, broken" "$(helpline 5)" "bell.wav cannot be read: the track plays unchanged."
saved fxp_object_file bell.wav

# a broken file that no deck would play (RESPONSE is on none): still reported
name=unasked; own $name; conf="$base/$name/settings.conf"; printf 'fx_au = 2\nfxp_object_file = broken.wav\n' >"$conf"
: >"$base/$name/impulses/broken.wav"
keys s5 A '~10' =fxsound B
env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy OD2_TEST=1 OD2_PACE=1 OD2_DATA="$base/$name" OD2_MUSIC="$base/music" \
  OD2_SECONDS=$secs OD2_SCRIPT="$script" build/decks4all.host >"$base/$name.log" 2>&1 || fail "exit"
is "help, on no deck" "$(helpline 1)" "broken.wav cannot be read: the track plays unchanged."

# the test command
prekeys cmd 'fx_au = 14\n' '=fxp_object_file=bell.wav' s5 A =fxsound B
is row "$(row 1)" bell; saved fxp_object_file bell.wav

echo "fx_page: passed"
rm -rf "$base"
