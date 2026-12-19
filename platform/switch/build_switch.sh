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

docker run --rm -v "$WORK/src:/src" -w /src "$IMAGE" bash -lc '
  . /opt/devkitpro/switchvars.sh
  mkdir -p build/switch
  aarch64-none-elf-gcc -O3 -fomit-frame-pointer -fno-pic -fno-pie -std=gnu11 \
    -D__SWITCH__ -D_REENTRANT \
    -I/opt/devkitpro/portlibs/switch/include -I/opt/devkitpro/libnx/include -Isrc \
    $(make -s print-src) \
    -L/opt/devkitpro/portlibs/switch/lib -L/opt/devkitpro/libnx/lib \
    -specs=/opt/devkitpro/libnx/switch.specs \
    -lSDL2 -lEGL -lGLESv2 -ldrm_nouveau -lglapi -lnx -lstdc++ -lm \
    -Wl,-z,notext -o build/switch/decks4all.elf
  /opt/devkitpro/tools/bin/elf2nro build/switch/decks4all.elf \
    build/switch/decks4all.nro
'
cp "$WORK/src/build/switch/decks4all.nro" "$ROOT/build/switch/decks4all.nro"
cp "$ROOT/build/switch/decks4all.nro" "$ROOT/dist/decks4all-$VERSION-Switch.nro"
printf 'dist/decks4all-%s-Switch.nro\n' "$VERSION"
