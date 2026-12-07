#!/bin/bash
# Double-click in Finder to build "decks4all.app" (see docs/BUILDING.md).
cd "$(dirname "$0")" && bash ./platform/macos/build_macos.sh
echo; read -n 1 -s -r -p "Press any key to close this window"
