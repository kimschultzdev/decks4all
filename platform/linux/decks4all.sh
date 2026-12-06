#!/bin/sh
# Starts decks4all from this folder. Arguments are passed on:
#   ./decks4all.sh [--size WxH] [--fullscreen] [music folder]
cd "$(dirname "$0")" || exit 1
if ! ldconfig -p 2>/dev/null | grep -q libSDL2-2.0.so.0 && [ ! -e /usr/lib/x86_64-linux-gnu/libSDL2-2.0.so.0 ] \
   && [ ! -e /usr/lib64/libSDL2-2.0.so.0 ] && [ ! -e /usr/lib/libSDL2-2.0.so.0 ]; then
  echo "SDL2 is missing. Install it, for example:"
  echo "  Debian/Ubuntu/Mint:  sudo apt install libsdl2-2.0-0"
  echo "  Fedora:              sudo dnf install SDL2"
  echo "  Arch:                sudo pacman -S sdl2"
  exit 1
fi
exec ./decks4all "$@"
