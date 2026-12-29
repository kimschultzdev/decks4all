#!/bin/bash
# Produce native Intel and Apple Silicon bundles and a combined Mac app.
set -euo pipefail
cd "$(dirname "$0")/../.."
version=$(sed -n 's/^#define OD2_VERSION "\(.*\)"/\1/p' src/od2.h)
out="build/mac/$version"
work="${MAC_SDL_BUILD:-build/mac/sdl-universal}"
source_dir="${SDL_SOURCE:-build/android/SDL2-2.32.10}"
if [ ! -f "$source_dir/CMakeLists.txt" ]; then
    mkdir -p build/mac
    archive=build/mac/SDL2-2.32.10.tar.gz
    curl -fL --retry 3 https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-2.32.10.tar.gz -o "$archive"
    echo "5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165  $archive" | shasum -a 256 -c -
    tar xzf "$archive" -C build/mac
    source_dir=build/mac/SDL2-2.32.10
fi
cmake -S "$source_dir" -B "$work" '-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64' \
    -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
    -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST=OFF -DSDL_TESTS=OFF -DSDL_HIDAPI_LIBUSB=OFF \
    -DSDL_JACK=OFF -DSDL_X11=OFF -DSDL_WAYLAND=OFF -DSDL_PIPEWIRE=OFF -DSDL_PULSEAUDIO=OFF
cmake --build "$work" --target SDL2 -j6
mkdir -p "$out" dist
lib=libSDL2-2.0.0.dylib
clang -arch arm64 -arch x86_64 -mmacosx-version-min=11.0 -O3 -fno-math-errno -std=gnu11 \
    -I"$work/include-config-release/SDL2" -I"$work/include" -I"$work/include/SDL2" \
    $(make -s print-src) "$work/$lib" -Wl,-rpath,@executable_path/../Frameworks \
    -framework CoreMIDI -framework CoreFoundation -lm -o "$out/decks4all"
for arch in universal arm64 x86_64; do
    app="$out/$arch/decks4all.app"
    c="$app/Contents"
    mkdir -p "$c/MacOS" "$c/Resources" "$c/Frameworks"
    cp platform/macos/Info.plist "$c/"
    plutil -replace LSMinimumSystemVersion -string 11.0 "$c/Info.plist"
    cp platform/icons/decks4all.icns assets/decks4all-splash.png port/decks4all/CONTROLS.md \
       LICENSE THIRD_PARTY.md cross/LICENSE-SDL2.txt port/decks4all/LICENSE.font-barlow.txt "$c/Resources/"
    cp -R assets/impulses "$c/Resources/"
    if [ "$arch" = universal ]; then
        cp "$out/decks4all" "$c/MacOS/"
        cp "$work/$lib" "$c/Frameworks/"
    else
        lipo "$out/decks4all" -thin "$arch" -output "$c/MacOS/decks4all"
        lipo "$work/$lib" -thin "$arch" -output "$c/Frameworks/$lib"
    fi
    codesign --force -s - "$c/Frameworks/$lib"
    codesign --force -s - "$app"
    codesign --verify --deep --strict "$app"
    ditto -c -k --keepParent "$app" "dist/decks4all-$version-macOS-$arch.zip"
done
