#!/bin/sh
# Bluetooth output (Linux, bluez-alsa) and the +-400 ms master/headphone sync.
set -eu
export LC_ALL=C
mkdir -p build
base=$(mktemp -d build/bt-output.XXXXXX)
mkdir "$base/data" "$base/music"
run() {   # run <seconds> <script> <log name> [VAR=value ...]
  s=$1; sc=$2; name=$3; shift 3
  env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy OD2_TEST=1 OD2_DATA="$base/data" OD2_MUSIC="$base/music" \
    OD2_SECONDS="$s" OD2_SCRIPT="$sc" "$@" build/decks4all.host >"$base/$name.log" 2>&1
}
conf() { printf '%s\n' "$@" > "$base/data/settings.conf"; }
want() { grep -q "^$1\$" "$base/data/settings.conf" || { echo "bt_output: expected '$1' in settings.conf, got: $(grep "^${1%% =*} =" "$base/data/settings.conf" || echo none)"; exit 1; }; }

# ---- sync: +-400 ms (TWO DEVICES = out_mode 3), 2 ms steps, clamped on load
conf "out_mode = 3" "hp_sync_ms = 390"
SAVE="0:settings=1,0:sub=2,0.5:press=B,0.5:release=B"   # open and leave the page: saves
run 3 "0:settings=1,0:sub=2,0:subsel=9,1:press=RIGHT,1:release=RIGHT,1.2:press=RIGHT,1.2:release=RIGHT,1.4:press=RIGHT,1.4:release=RIGHT,1.6:press=RIGHT,1.6:release=RIGHT,1.8:press=RIGHT,1.8:release=RIGHT,2:press=RIGHT,2:release=RIGHT,2.5:press=B,2.5:release=B" sync-steps
want "hp_sync_ms = 400"
conf "out_mode = 3" "hp_sync_ms = 500"
run 1 "$SAVE" sync-load-high
want "hp_sync_ms = 400"
conf "out_mode = 3" "hp_sync_ms = -500"
run 1 "$SAVE" sync-load-low
want "hp_sync_ms = -400"
echo "bt_output: sync ok"

# ---- the BLUETOOTH device: listed (last, so LEFT from SYSTEM DEFAULT) only
# when bluealsa's ALSA config exists, opened through it, saved by name
: > "$base/bt.conf"
LEFT="0:settings=1,0:sub=2,0:subsel=1,1:press=LEFT,1:release=LEFT,2:press=B,2:release=B"
conf "out_mode = 0"
run 3 "$LEFT" bt-pick OD2_BT_CONF="$base/bt.conf"
if [ "$(uname -s)" = Linux ]; then
  want "out_dev = BLUETOOTH"   # (test mode opens no device: bt_test.c checks the open itself)
else
  grep -q "^out_dev = BLUETOOTH$" "$base/data/settings.conf" && { echo "bt_output: BLUETOOTH listed outside Linux"; exit 1; }
fi
conf "out_mode = 0"
run 3 "$LEFT" bt-none OD2_BT_CONF="$base/missing.conf"
grep -q "^out_dev = BLUETOOTH$" "$base/data/settings.conf" && { echo "bt_output: BLUETOOTH listed without bluealsa"; exit 1; }
# from BLUETOOTH, RIGHT wraps back to SYSTEM DEFAULT
conf "out_mode = 0" "out_dev = BLUETOOTH"
run 3 "0:settings=1,0:sub=2,0:subsel=1,1:press=RIGHT,1:release=RIGHT,2:press=B,2:release=B" bt-wrap OD2_BT_CONF="$base/bt.conf"
want "out_dev = "
# the 4-channel output (OUT_DECK_QUAD = 4) never offers BLUETOOTH: bluealsa is stereo
conf "out_mode = 4"
run 3 "$LEFT" bt-quad OD2_BT_CONF="$base/bt.conf"
grep -q "^quad_dev = BLUETOOTH$" "$base/data/settings.conf" && { echo "bt_output: BLUETOOTH offered for the 4-channel output"; exit 1; }
echo "bt_output: device ok"

# ---- connection poll (Linux): headphones come and go while BLUETOOTH is the
# headphone output; the app notices within the 3 s poll and reopens its outputs
if [ "$(uname -s)" = Linux ]; then
  conf "out_mode = 3" "cue_dev = BLUETOOTH"
  ( sleep 2; : > "$base/connected"; sleep 5; rm -f "$base/connected" ) &
  run 12 "11:settings=1,11:sub=2,11.5:shot=$base/routing.png" bt-poll OD2_PACE=1 OD2_BT_CONF="$base/bt.conf" \
    OD2_BT_CLI="sh $PWD/test/fake-bluealsa-cli.sh" BT_FAKE_CONNECTED="$base/connected"
  wait
  grep -q "bluetooth: connected, delay 210 ms" "$base/bt-poll.log" || { echo "bt_output: connection not seen"; grep -i "bluetooth" "$base/bt-poll.log"; exit 1; }
  grep -q "bluetooth: disconnected" "$base/bt-poll.log" || { echo "bt_output: disconnection not seen"; grep -i "bluetooth" "$base/bt-poll.log"; exit 1; }
  # headphone output only: only it opens and closes (test/bt_reconnect.c checks the devices)
  grep -q "reopening the outputs" "$base/bt-poll.log" && { echo "bt_output: all outputs reopened for the headphones"; grep -i "bluetooth" "$base/bt-poll.log"; exit 1; }
  test -s "$base/routing.png" || { echo "bt_output: no routing screenshot"; exit 1; }
  # not chosen: no poll at all
  conf "out_mode = 0"
  run 2 "" bt-idle OD2_PACE=1 OD2_BT_CONF="$base/bt.conf" OD2_BT_CLI="sh $PWD/test/fake-bluealsa-cli.sh" BT_FAKE_CONNECTED="$base/connected"
  grep -q "bluetooth:" "$base/bt-idle.log" && { echo "bt_output: polled although BLUETOOTH is not chosen"; exit 1; }
  echo "bt_output: poll ok"
fi
rm -rf "$base"
