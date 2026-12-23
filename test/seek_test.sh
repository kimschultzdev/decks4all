#!/bin/sh
# decoder_seek() is sample-exact for every format (see test/seek_test.c).
# HE-AAC / HE-AACv2 are not covered: ffmpeg's built-in AAC encoder makes
# AAC-LC only (HE-AAC needs libfdk_aac).
set -eu
base=$(mktemp -d build/seek-test.XXXXXX)
src="$base/src.wav"
# 90 s: pink noise plus a 1 kHz burst every 0.5 s, stereo, 44.1 kHz
ffmpeg -loglevel error -f lavfi -i "anoisesrc=d=90:c=pink:r=44100:a=0.25" \
  -f lavfi -i "sine=f=1000:r=44100:d=90,volume='if(lt(mod(t,0.5),0.03),0.6,0)':eval=frame" \
  -filter_complex "[0][1]amix=inputs=2,pan=stereo|c0=c0|c1=0.8*c0" "$src"
ffmpeg -loglevel error -i "$src" -c:a libmp3lame -b:a 320k "$base/cbr.mp3"
ffmpeg -loglevel error -i "$src" -c:a libmp3lame -q:a 2 "$base/vbr.mp3"
ffmpeg -loglevel error -i "$src" -ac 1 -c:a libmp3lame -b:a 128k "$base/mono.mp3"
ffmpeg -loglevel error -i "$src" -c:a libmp3lame -b:a 192k -write_xing 0 "$base/noxing.mp3"   # no Xing/Info header: length from the bitrate
ffmpeg -loglevel error -i "$src" -c:a flac "$base/lossless.flac"
ffmpeg -loglevel error -i "$src" -c:a pcm_s16le "$base/plain.wav"
ffmpeg -loglevel error -i "$src" -c:a pcm_s16be "$base/plain.aiff"
ffmpeg -loglevel error -i "$src" -c:a aac -b:a 192k "$base/lc.m4a"
ffmpeg -loglevel error -i "$src" -c:a alac "$base/lossless.m4a"
ffmpeg -loglevel error -i "$src" -ar 48000 -c:a libmp3lame -b:a 256k "$base/at48k.mp3"
ffmpeg -loglevel error -i "$src" -ar 48000 -c:a flac "$base/at48k.flac"
cc -O2 -std=gnu11 $(sdl2-config --cflags) test/seek_test.c src/decoder.c src/third.c src/m4a.c \
   third_party/faad2/libfaad/*.c third_party/alac/*.c -o build/seek_test $(sdl2-config --libs) -lm
build/seek_test 44100 "$base"/*.mp3 "$base"/*.flac "$base"/*.wav "$base"/*.aiff "$base"/*.m4a
rm -rf "$base"
