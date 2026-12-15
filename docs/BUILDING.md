# Building decks4all

Everything builds from one `Makefile`. The handheld, Linux and Windows
packages are made on Linux (Debian/Ubuntu commands shown); the macOS app is
made on a Mac.

## Quick desktop build (any Linux, for development)

    sudo apt install build-essential libsdl2-dev
    make host
    ./build/decks4all.host ~/Music          # or: OD2_LOG_STDERR=1 ./build/decks4all.host
    make test                         # offline smoke test, writes build/browser.png

## Handheld (PortMaster, aarch64)

    sudo apt install gcc-aarch64-linux-gnu binutils-aarch64-linux-gnu zip
    make port                         # -> dist/decks4all-1.0-PortMaster.zip

`cross/` holds the SDL2 headers and an aarch64 `libSDL2-2.0.so.0` to link
against; at run time the handheld's own SDL2 is used. Use your own sysroot
with `make aarch64 ARM_INC=... ARM_LIB=...`.

Install: copy the zip's contents into `roms/ports/` (or install the zip with
PortMaster). On EmuELEC-based firmware the launcher `decks4all.sh` goes in
`roms/ports_scripts/` instead; the `decks4all` folder stays in `roms/ports/`.
The launcher passes the device's button layout in as `OD2_BTN_*` variables
and sets the music and data folders.

## Linux desktop (x86_64)

    pip install ziglang               # optional, recommended: old-glibc build
    make linux                        # -> dist/decks4all-1.0-Linux-x86_64.tar.gz

With zig available, the binary is built against glibc 2.27, so it runs on
Ubuntu 18.04 / Debian 10 / Fedora 28 and newer. Without zig it is built
with gcc for this machine's glibc. Users need their distribution's SDL2
package (2.0.18 or newer).

## Windows (x64), cross-compiled on Linux

    sudo apt install gcc-mingw-w64-x86-64 zip
    make fetch-sdl-windows            # once: SDL2 MinGW development files into cross/windows/
    make windows                      # -> dist/decks4all-1.0-Windows.zip

The result is one self-contained `.exe` (SDL2 linked statically; only
Windows' own DLLs are used). `platform/windows/decks4all.rc` adds the icon,
version info and a manifest that makes file paths UTF-8 (music files with
accents work on Windows 10 1903+) and the window DPI-aware.

Building on Windows itself works too with MSYS2 (MinGW-w64 UCRT64):
`pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-SDL2 make`, then
use the `windows` target with `WIN_SDL=/ucrt64 CC_WIN=gcc WINDRES=windres
STRIP_WIN=strip`.

## macOS (on a Mac, Apple Silicon or Intel)

    bash ./platform/macos/build_macos.sh   # or double-click "Build on Mac.command"

Needs the Xcode Command Line Tools (the script offers to install them) and
Homebrew for SDL2. SDL2 is linked statically, so the app runs on other Macs
of the same processor type with nothing installed. Output:
`build/mac/decks4all.app` and a zip next to it.

The app is ad-hoc signed, not notarized: on another Mac, right-click >
Open the first time. If the CoreMIDI part fails to compile on an unusual
SDK, the script rebuilds without MIDI and says so.

## Everything at once

    make dist                         # port + linux + windows + source into dist/

## Source archives and the Mac kit

    make source                       # -> dist/decks4all-1.0-source.zip / .tar.gz
                                      #    dist/decks4all-1.0-macOS.zip (the same, as a Mac build kit)

Package names: `decks4all-<version>-<platform>`. The PortMaster zip keeps
`"name": "decks4all.zip"` in `port.json` (PortMaster's id for the port).

## Changing the fonts

The fonts are embedded in `src/fonts.c`, generated from `assets/` with
`tools/embed.py`.
