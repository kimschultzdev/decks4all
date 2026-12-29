#!/bin/sh
set -eu
mkdir -p build
for test in link_test link_stress; do
  cc -O2 -DOD2_LINK_PORT=48710 -DOD2_LOOPBACK_TEST -DOD2_FAULT_TEST -I"$(sdl2-config --prefix)/include" $(sdl2-config --cflags) "test/$test.c" src/link.c src/fxparam.c -o "build/$test" $(sdl2-config --libs) -lm
  "build/$test"
done
build/link_test audio
build/link_test double
build/link_test double B
build/link_test host
