#!/bin/sh
# Bluetooth headphones reconnecting reopen only the headphone output (see test/bt_reconnect.c).
set -eu
export LC_ALL=C
[ "$(uname -s)" = Linux ] || { echo "bt_reconnect: Linux only (skipped)"; exit 0; }
mkdir -p build
root=$(mktemp -d build/bt-reconnect.XXXXXX)
cc -O1 -std=gnu11 -I"$(sdl2-config --prefix)/include" $(sdl2-config --cflags) test/bt_reconnect.c \
    $(make -s print-src | sed 's@src/main.c @@') -o "$root/check" $(sdl2-config --libs) -lm -lpthread
: > "$root/bt.conf"
OD2_TEST=1 OD2_DATA="$root" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy OD2_BT_CONF="$root/bt.conf" \
  OD2_BT_CLI="sh $PWD/test/fake-bluealsa-cli.sh" BT_FAKE_CONNECTED="$root/connected" \
  "$root/check" "$root/connected" > "$root/log" 2>&1 && rc=0 || rc=$?
grep -E "bt_reconnect|bluetooth:|audio:" "$root/log" || true
# SDL reuses device numbers: count the master opens instead (one, at the start)
if [ $rc = 0 ] && [ "$(grep -c 'audio: master on' "$root/log")" != 1 ]; then
  echo "bt_reconnect: the master was reopened by a headphone change"; rc=1
fi
# the bluealsa plugin runs dry on a short buffer (gaps): BLUETOOTH asks for 2048-frame blocks
if [ $rc = 0 ] && ! grep -q 'audio: cue on BLUETOOTH -- .*block 2048,' "$root/log"; then
  echo "bt_reconnect: the Bluetooth headphones were not opened with 2048-frame blocks"; rc=1
fi
rm -rf "$root"
exit $rc
