#!/bin/sh
set -eu
base=$(mktemp -d build/cover-test.XXXXXX)
mkdir "$base/sleeve"
ffmpeg -loglevel error -f lavfi -i color=red:s=120x180 -frames:v 1 "$base/red.jpg"
ffmpeg -loglevel error -f lavfi -i color=blue:s=130x90 -frames:v 1 "$base/blue.png"
ffmpeg -loglevel error -f lavfi -i sine=frequency=440:d=1 -i "$base/red.jpg" -map 0:a -map 1:v -c:v copy -disposition:v attached_pic -id3v2_version 3 "$base/embedded.mp3"
ffmpeg -loglevel error -f lavfi -i sine=frequency=440:d=1 -i "$base/blue.png" -map 0:a -map 1:v -c:v copy -disposition:v attached_pic "$base/embedded.flac"
ffmpeg -loglevel error -f lavfi -i sine=frequency=440:d=1 -i "$base/blue.png" -map 0:a -map 1:v -c:a aac -c:v copy -disposition:v attached_pic "$base/embedded.m4a"
cp "$base/red.jpg" "$base/sidecar.jpg"
cp "$base/blue.png" "$base/sleeve/folder.png"
printf 'not a jpeg' > "$base/invalid.jpg"
cc -O2 -I"$(sdl2-config --prefix)/include" $(sdl2-config --cflags) test/cover_test.c src/cover.c src/m4a.c third_party/faad2/libfaad/*.c third_party/alac/*.c -o build/cover_test $(sdl2-config --libs) -lm
build/cover_test "$base/embedded.mp3" "$base/embedded.flac" "$base/sidecar.wav" "$base/sleeve/test.wav" "$base/invalid.wav" "$base/embedded.m4a"
[ -n "${OD2_KEEP:-}" ] || rm -rf "$base"
