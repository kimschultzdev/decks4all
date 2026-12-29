#!/bin/bash
# Builds "decks4all.app" on a Mac (Apple Silicon or Intel).
#
#   cd decks4all-1.43 && ./platform/macos/build_macos.sh
#
# Needs: Xcode Command Line Tools (the script offers to install them) and
# Homebrew (https://brew.sh) for SDL2. SDL2 is linked statically or bundled so the
# finished app runs on other Macs of the same kind (arm64 or x86_64) with
# nothing else installed. Output: build/mac/decks4all.app and a
# zip of it next to it.
set -e
cd "$(dirname "$0")/../.."
ROOT="$PWD"
APP="build/mac/decks4all.app"
V=${OD2_BUILD_VERSION:-$(sed -n 's/^#define OD2_VERSION "\(.*\)"/\1/p' src/od2.h)}
[[ "$V" =~ ^[0-9]+(\.[0-9]+){0,2}$ ]] || { echo "Invalid build version"; exit 1; }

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
CFLAGS="-O3 -fno-math-errno -std=gnu11 -Wall -Wno-misleading-indentation -Wno-unused-function -Wno-deprecated-declarations -mmacosx-version-min=10.13"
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
# Always derive the bundle icon from the project artwork. Keeping this in the
# packaging step prevents a stale checked-in .icns from surviving a release.
ICONSET="build/mac/decks4all.iconset"
rm -rf "$ICONSET" build/mac/decks4all.icns
mkdir -p "$ICONSET"
for spec in "16 icon_16x16" "32 icon_16x16@2x" "32 icon_32x32" "64 icon_32x32@2x" "128 icon_128x128" "256 icon_128x128@2x" "256 icon_256x256" "512 icon_256x256@2x" "512 icon_512x512" "1024 icon_512x512@2x"; do
  set -- $spec
  sips -z "$1" "$1" "$ROOT/platform/icons/decks4all-1024.png" --out "$ICONSET/$2.png" >/dev/null
done
if ! iconutil -c icns "$ICONSET" -o build/mac/decks4all.icns; then
  # Some macOS SDK/iconutil combinations reject otherwise valid RGB PNG
  # iconsets. Keep packaging deterministic by falling back to the checked-in
  # project icon, which is already a valid .icns container.
  cp "$ROOT/platform/icons/decks4all.icns" build/mac/decks4all.icns
fi
build() {
  clang $CFLAGS $SDL_CFLAGS "-DOD2_VERSION=\"$V\"" "$@" -o build/mac/decks4all $SRC $SDL_LIBS \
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
plutil -replace CFBundleShortVersionString -string "$V" "$APP/Contents/Info.plist"
plutil -replace CFBundleVersion -string "$V" "$APP/Contents/Info.plist"
cp build/mac/decks4all.icns "$APP/Contents/Resources/"
cp port/decks4all/CONTROLS.md LICENSE THIRD_PARTY.md assets/decks4all-splash.png "$APP/Contents/Resources/" 2>/dev/null || true
cp -R assets/impulses "$APP/Contents/Resources/"
# Homebrew's sdl2-compat dynamically loads SDL3 beside its own library.
BIN="$APP/Contents/MacOS/decks4all"
SDL_DYLIB=$(otool -L "$BIN" | awk '/^[[:space:]]*\/.*libSDL2.*dylib/ {print $1;exit}')
if [ -n "$SDL_DYLIB" ]; then
  FRAMEWORKS="$APP/Contents/Frameworks"
  mkdir -p "$FRAMEWORKS"
  cp -L "$SDL_DYLIB" "$FRAMEWORKS/libSDL2.dylib"
  chmod u+w "$FRAMEWORKS/libSDL2.dylib"
  install_name_tool -change "$SDL_DYLIB" '@executable_path/../Frameworks/libSDL2.dylib' "$BIN"
  install_name_tool -id '@rpath/libSDL2.dylib' "$FRAMEWORKS/libSDL2.dylib"
  cp "$SDL_PREFIX/LICENSE.txt" "$APP/Contents/Resources/SDL2-LICENSE.txt"
  if strings "$SDL_DYLIB" | grep -q '@loader_path/libSDL3.dylib'; then
    SDL3_PREFIX=$(brew --prefix sdl3)
    cp -L "$SDL3_PREFIX/lib/libSDL3.dylib" "$FRAMEWORKS/libSDL3.dylib"
    cp "$SDL3_PREFIX/LICENSE.txt" "$APP/Contents/Resources/SDL3-LICENSE.txt"
  fi
fi
codesign --force --deep -s - "$APP"      # ad-hoc signature
(cd build/mac && rm -f "decks4all-$V-macOS-$(uname -m).zip" && \
  ditto -c -k --keepParent "decks4all.app" "decks4all-$V-macOS-$(uname -m).zip")

echo
echo "Done: $ROOT/$APP"
echo "Open it from Finder. Music comes from ~/Music, or drop a folder on the window."
echo "Sharing the zip: on another Mac, right-click the app > Open the first time"
echo "(it is not notarized by Apple)."
