#!/usr/bin/env bash
# Build the Nintendo Switch homebrew .NRO with devkitPro's official image.
# Requires Docker and a devkitpro/devkita64 image.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
VERSION=$(sed -n 's/^#define OD2_VERSION "\(.*\)"/\1/p' "$ROOT/src/od2.h")
IMAGE=${DEVKITPRO_SWITCH_IMAGE:-devkitpro/devkita64:latest}
WORK=$(mktemp -d "${HOME}/.hermes/cache/scratch/decks4all-switch-build.XXXXXX")
cleanup() { rm -rf "$WORK"; }
trap cleanup EXIT
rsync -a --delete --exclude build --exclude dist --exclude .git "$ROOT/" "$WORK/src/"

mkdir -p "$ROOT/build/switch" "$ROOT/dist"

# ARCH is what devkitPro uses, and none of it is optional:
#   -fPIE       the .nro is relocated when it starts. Without it, tables of
#               pointers land in read-only memory and the app dies before main().
#               Never silence the linker about that with -z notext.
#   -mtp=soft   thread-local variables go through libnx; the hardware register
#               that is used otherwise is not set up for homebrew.
docker run --rm -v "$WORK/src:/src" -w /src "$IMAGE" bash -ec '
  . /opt/devkitpro/switchvars.sh
  mkdir -p build/switch
  ARCH="-march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE -ftls-model=local-exec"
  aarch64-none-elf-gcc $ARCH -O3 -fomit-frame-pointer -std=gnu11 \
    -D__SWITCH__ -D_REENTRANT \
    -I/opt/devkitpro/portlibs/switch/include -I/opt/devkitpro/libnx/include -Isrc \
    $(make -s print-src) \
    -L/opt/devkitpro/portlibs/switch/lib -L/opt/devkitpro/libnx/lib \
    -specs=/opt/devkitpro/libnx/switch.specs \
    -lSDL2 -lEGL -lGLESv2 -ldrm_nouveau -lglapi -lnx -lstdc++ -lm \
    -o build/switch/decks4all.elf
  # Both mistakes give a valid-looking .nro that crashes on the console.
  aarch64-none-elf-readelf -dW build/switch/decks4all.elf > build/switch/dynamic.txt
  aarch64-none-elf-objdump -d build/switch/decks4all.elf > build/switch/code.txt
  if grep -q TEXTREL build/switch/dynamic.txt; then
    echo "The .nro would write to read-only memory at start"; exit 1
  fi
  if grep -qw tpidr_el0 build/switch/code.txt; then
    echo "The .nro uses the thread register that homebrew does not have"; exit 1
  fi
  /opt/devkitpro/tools/bin/elf2nro build/switch/decks4all.elf \
    build/switch/decks4all.nro
'
cp "$WORK/src/build/switch/decks4all.nro" "$WORK/src/build/switch/decks4all.elf" "$ROOT/build/switch/"
cp "$ROOT/build/switch/decks4all.nro" "$ROOT/dist/decks4all-$VERSION-Switch.nro"
printf 'dist/decks4all-%s-Switch.nro\n' "$VERSION"
