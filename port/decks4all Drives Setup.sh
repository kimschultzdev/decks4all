#!/bin/bash
# decks4all -- USB sticks that mount by themselves and a read-only Samba share
# on ArkOS-style systems (the R36 Ultra). See decks4all/drives/setup.sh.
for d in "$(dirname "$0")" /roms/ports /roms2/ports; do
  [ -f "$d/decks4all/drives/setup.sh" ] && exec bash "$d/decks4all/drives/setup.sh" "$@"
done
echo "decks4all/drives/setup.sh not found" >&2
exit 1
