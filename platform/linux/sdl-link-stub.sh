#!/bin/sh
# Build a link-only libSDL2-2.0.so.0 for the x86_64 Linux build when this
# machine has no x86_64 SDL2 (cross-building on a Mac): every SDL function
# the program calls, as an empty function, with SDL2's soname. It is only
# linked against, never shipped -- at run time the system's SDL2 is used.
# Work files stay in build/linux/stub/ (build/ is not in git).
# usage: sdl-link-stub.sh ZIG OUT.so CFLAGS... -- SOURCES...
ZIG=$1; OUT=$2; shift 2
CF=""; while [ "$1" != "--" ]; do CF="$CF $1"; shift; done; shift
T=build/linux/stub
mkdir -p "$T"
for s in "$@"; do $ZIG cc -target x86_64-linux-gnu.2.27 $CF -c "$s" -o "$T/$(basename "$s").o" || exit 1; done
nm -u "$T"/*.o | sed -n 's/^ *U *_*\(SDL_[A-Za-z0-9_]*\)$/\1/p' | sort -u | sed 's/.*/void &(void) {}/' > "$T/stub.c"
$ZIG cc -target x86_64-linux-gnu.2.27 -shared -Wl,-soname,libSDL2-2.0.so.0 -o "$OUT" "$T/stub.c" || exit 1
echo "link stub: $(wc -l < "$T/stub.c") SDL functions"
