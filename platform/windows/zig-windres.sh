#!/bin/sh
# windres stand-in for building the Windows exe with zig (no mingw installed,
# e.g. on a Mac): "zig-windres.sh ZIG in.rc -O coff -o out.o" compiles the
# resources with `zig rc` into a .res file, which zig's linker takes as it is.
ZIG=$1; shift
IN=""; OUT=""
while [ $# -gt 0 ]; do
  case "$1" in
    -o) OUT=$2; shift 2 ;;
    -O) shift 2 ;;
    *) IN=$1; shift ;;
  esac
done
exec $ZIG rc /fo "$OUT" -- "$IN"
