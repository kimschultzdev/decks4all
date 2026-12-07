#!/bin/bash
# Builds "decks4all.app" on a Mac (Apple Silicon or Intel).
#
#   cd decks4all-1.2 && ./platform/macos/build_macos.sh
#
# Needs: Xcode Command Line Tools (the script offers to install them) and
# Homebrew (https://brew.sh) for SDL2. SDL2 is linked statically, so the
# finished app runs on other Macs of the same kind (arm64 or x86_64) with
# nothing else installed. Output: build/mac/decks4all.app and a
# zip of it next to it.
set -e
cd "$(dirname "$0")/../.."
ROOT="$PWD"
APP="build/mac/decks4all.app"

if ! xcode-select -p >/dev/null 2>&1; then
  echo "Installing the Xcode Command Line Tools (a window will open). Run this script again when it is done."
  xcode-select --install || true
  exit 1
fi
if ! command -v brew >/dev/null 2>&1; then
  for b in /opt/homebrew/bin/brew /usr/local/bin/brew; do [ -x "$b" ] && eval "$("$b" shellenv)"; done
fi
if ! command -v brew >/dev/null 2>&1; then
  echo "Homebrew is needed for SDL2. Install it from https://brew.sh then run this script again."
  exit 1
fi
brew list sdl2 >/dev/null 2>&1 || brew install sdl2

SDL_PREFIX="$(brew --prefix sdl2)"
SDL_A="$SDL_PREFIX/lib/libSDL2.a"
CFLAGS="-O2 -fno-math-errno -std=gnu11 -Wall -Wno-misleading-indentation -Wno-unused-function -Wno-deprecated-declarations -mmacosx-version-min=10.13"
SDL_CFLAGS="-I$SDL_PREFIX/include $(sdl2-config --cflags)"           # the code includes <SDL2/SDL.h>
# static SDL2: take sdl2-config's static flags but point at the .a instead of -lSDL2
SDL_LIBS=""
if [ -f "$SDL_A" ]; then
  for w in $(sdl2-config --static-libs); do
    case "$w" in -lSDL2) SDL_LIBS="$SDL_LIBS $SDL_A" ;; -lSDL2main) ;; *) SDL_LIBS="$SDL_LIBS $w" ;; esac
  done
else
  SDL_LIBS="$(sdl2-config --libs)"                          # no static lib: use the dylib
fi
SRC=$(make -s print-src)                                   # the source list from the Makefile

mkdir -p build/mac
build() {
  clang $CFLAGS $SDL_CFLAGS "$@" -o build/mac/decks4all $SRC $SDL_LIBS \
        -framework CoreMIDI -framework CoreFoundation -lm
}
if ! build; then
  echo
  echo "Build with MIDI failed -- building without MIDI controller support instead."
  echo "(Please send the error above to the developers.)"
  build -DOD2_NO_MIDI
fi

rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
cp build/mac/decks4all "$APP/Contents/MacOS/"
cp platform/macos/Info.plist "$APP/Contents/"
cp platform/icons/decks4all.icns "$APP/Contents/Resources/"
cp port/decks4all/CONTROLS.md THIRD_PARTY.md "$APP/Contents/Resources/" 2>/dev/null || true
codesign --force --deep -s - "$APP" >/dev/null 2>&1 || true      # ad-hoc signature
V=$(sed -n 's/^#define OD2_VERSION "\(.*\)"/\1/p' src/od2.h)      # the version, from the source
(cd build/mac && rm -f "decks4all-$V-macOS-$(uname -m).zip" && \
  ditto -c -k --keepParent "decks4all.app" "decks4all-$V-macOS-$(uname -m).zip")

echo
echo "Done: $ROOT/$APP"
echo "Open it from Finder. Music comes from ~/Music, or drop a folder on the window."
echo "Sharing the zip: on another Mac, right-click the app > Open the first time"
echo "(it is not notarized by Apple)."
