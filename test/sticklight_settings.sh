#!/bin/sh
# Settings > Stick lights: a choice per scenario (OFF, BLACK, then 7 colours),
# saved in settings.conf; the page only where the LED mode file exists
# (OD2_LED_DIR stands in for /sys/class/leds/joyled).
set -eu
export LC_ALL=C
mkdir -p build
base=$(mktemp -d build/sticklight-settings.XXXXXX)
mkdir "$base/data" "$base/music" "$base/led"
printf 'current: red\n\navailable modes:\n  off\n  red\n  red_green\n  green\n  green_blue\n  blue\n  blue_red\n  red_green_blue\n  breathing\n  scrolling\n' > "$base/led/mode"
run() {   # run <led dir> <script> <log name>
  env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy OD2_TEST=1 OD2_DATA="$base/data" OD2_MUSIC="$base/music" \
    OD2_LED_DIR="$1" OD2_SECONDS=1 OD2_SCRIPT="0:settings=1,$2,0.8:press=B,0.8:release=B" build/decks4all.host >"$base/$3.log" 2>&1
}
key() { sed -n "s/^$1 = //p" "$base/data/settings.conf"; }
check() {  # check <key> <expected> <what>
  got=$(key "$1")
  [ "$got" = "$2" ] || { echo "sticklight_settings: $3: expected $1 = $2, got ${got:-nothing}"; exit 1; }
  echo "sticklight_settings: $3: $1 = $got"
}
page() {   # page <settings.conf lines> <row> <button> <log name>
  printf '%b' "$1" > "$base/data/settings.conf"
  run "$base/led" "0:sub=10,0:subsel=$2,0.2:press=$3,0.3:release=$3" "$4"
}
page 'led_b_play = 2\n' 2 RIGHT b-row;     check led_b_play 3 b-row          # deck B is row 2
page 'led_a_play = 4\n' 1 RIGHT rows-up;   check led_a_play 5 rows-up        # BLUE -> YELLOW
page 'led_a_play = 4\n' 1 LEFT rows-down;  check led_a_play 3 rows-down      # BLUE -> GREEN
page 'led_a_play = 8\n' 1 RIGHT breathing; check led_a_play 9 breathing     # WHITE -> BREATHING
page 'led_a_play = 9\n' 1 RIGHT scrolling; check led_a_play 10 scrolling    # BREATHING -> SCROLLING
page 'led_a_play = 10\n' 1 RIGHT wrap-up;  check led_a_play 0 wrap-up        # SCROLLING -> OFF
page 'led_a_play = 0\n' 1 LEFT wrap-down;  check led_a_play 10 wrap-down     # OFF -> SCROLLING
page 'led_hot = 1\n' 7 RIGHT last-row;    check led_hot 2 last-row          # BLACK -> RED
page 'led_stop = 2\n' 3 RIGHT decks-off;  check led_stop 3 decks-off        # the Decks off row
grep -q "^led_a_stop\|^led_b_stop\|^led_a_beat\|^led_b_beat" "$base/data/settings.conf" && { echo "sticklight_settings: old stopped / beat keys are still saved"; exit 1; }
page '' 0 RIGHT on-off;                    check led_on 0 on-off
# defaults: an empty settings.conf, the page opened and closed
page '' 0 DOWN defaults
for kv in "led_on 1" "led_a_play 4" "led_b_play 2" \
          "led_stop 0" "led_loop 0" "led_idle 0" "led_end 2" "led_hot 8"; do
  set -- $kv; check "$1" "$2" defaults
done
# out-of-range values are clamped
page 'led_idle = 42\nled_end = -3\n' 0 DOWN clamp; check led_idle 10 clamp; check led_end 0 clamp
# the Stick lights row is the 5th of the APPEARANCE tab (11) only with the LED file
printf '' > "$base/data/settings.conf"
run "$base/led" "0:settab=11,0:setsel=4,0.2:press=A,0.3:release=A,0.4:press=RIGHT,0.5:release=RIGHT" row
check led_on 0 row
printf '' > "$base/data/settings.conf"
run "$base/missing" "0:settab=11,0:setsel=4,0.2:press=A,0.3:release=A,0.4:press=RIGHT,0.5:release=RIGHT" no-led
check led_on 1 no-led
if grep -q "] sticklight:" "$base/no-led.log"; then echo "sticklight_settings: no-led: the log mentions sticklight"; exit 1; fi
echo "sticklight_settings: ok"
rm -rf "$base"
