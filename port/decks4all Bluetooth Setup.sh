#!/bin/bash
# decks4all -- Bluetooth headphones on ArkOS-style systems (the R36 Ultra):
# installs or removes bluez-alsa, the Options > Bluetooth menu and the
# adapter watchdog. See decks4all/bluetooth/setup.sh.
for d in "$(dirname "$0")" /roms/ports /roms2/ports; do
  [ -f "$d/decks4all/bluetooth/setup.sh" ] && exec bash "$d/decks4all/bluetooth/setup.sh" "$@"
done
echo "decks4all/bluetooth/setup.sh not found" >&2
exit 1
