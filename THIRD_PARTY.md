# Third-party components

Everything below is also listed in the app under Settings > Credits.

| Component | Used for | Where | Licence |
|--|--|--|--|
| SDL2 (Sam Lantinga and contributors) | window, graphics, audio, gamepads, keyboard | handheld and Linux: the system's SDL2 at run time; Windows uses static linking, macOS and Android bundle shared libraries; headers + aarch64 library to link against in `cross/` | zlib licence (`cross/LICENSE-SDL2.txt`) |
| [xwax 1.9](https://xwax.org/releases/xwax-1.9.tar.gz) by Mark Hills | stereo timecode decoding | `third_party/xwax/`, with signed shifts changed to multiplication | GPL version 3 only, see COPYING |
| [yxml](https://github.com/getdnsapi/yxml) by Yoran Heling | streaming XML parsing | `third_party/yxml/`, changed to a relative include | MIT, reproduced below |
| dr_mp3, dr_flac, dr_wav (dr_libs, David Reid) | MP3 / FLAC / WAV / AIFF decoding | `third_party/dr_*.h` | public domain (Unlicense) or MIT-0, see the end of each file |
| [FAAD2 2.11.4](https://github.com/knik0/faad2) (M. Bakker, Nero AG and contributors) | AAC decoding for M4A (AAC-LC, HE-AAC, HE-AACv2) | `third_party/faad2/`; build settings in `faad_config.h` instead of CMake's generated `config.h`, `common.h` includes it, `codebook/hcb.h` uses same-folder includes, `neaacdec.h` moved into `libfaad/`; `NeAACDecSetPnsSeed()` added (`decoder.c`, `structs.h`, `neaacdec.h`): seeds the PNS noise generator from the access unit's index, so audio decoded after a seek is identical to audio decoded from the start | GPL version 2 or later (`third_party/faad2/COPYING`) |
| [Apple Lossless (ALAC) decoder](https://github.com/macosforge/alac) (Apple Inc., commit c38887c) | ALAC decoding for M4A | `third_party/alac/`: the C decoder files, `ALACDecoder.cpp` ported to C as `alac_dec.c` / `alac_dec.h` (config read byte by byte, bounds checks for damaged frames), `ag_dec.c` bounds its reads by the bits left, the integer arithmetic wraps through `uint32_t` (`alac_wrap.h`) instead of overflowing `int32_t`, `-Wmultichar` silenced in `ALACAudioTypes.h` | Apache License 2.0 (`third_party/alac/LICENSE`) |
| [minimp4](https://github.com/lieff/minimp4) (commit 67a67d0) | MP4/M4A demuxing | `third_party/minimp4.h` | CC0 1.0 (public domain) |
| stb_truetype (Sean Barrett) | font rendering | `third_party/stb_truetype.h` | public domain or MIT, see the end of the file |
| stb_image v2.34 (Sean Barrett and contributors) | JPEG and PNG cover decoding | `third_party/stb_image.h` | public domain or MIT, see the end of the file |
| stb_image_write (Sean Barrett) | screenshots in the offline test mode | `third_party/stb_image_write.h` | public domain or MIT, see the end of the file |
| Barlow Condensed font (Jeremy Tribby) | all text | `assets/*.ttf`, embedded in `src/fonts.c` | SIL Open Font License 1.1 (`assets/OFL.txt`, `port/decks4all/LICENSE.font-barlow.txt`) |
| PortMaster (the PortMaster team) | launcher conventions, gptokeyb on handhelds | not shipped; the port uses the handheld's PortMaster | MIT |

Bundled with the handheld package only, not part of the app: the Debian 13
(trixie) arm64 binary packages that *decks4all Bluetooth Setup* installs
(`decks4all/bluetooth/debs/`, downloaded by `make port`, checksums in
`port/bt-debs.sha256`). Their source code is in the Debian archive at
https://deb.debian.org/debian/pool/main/ (`b/bluez-alsa/bluez-alsa_4.3.1-3*`,
`s/spandsp/spandsp_0.0.6+dfsg-2.2*`) and at https://sources.debian.org/;
each package's licence is in `/usr/share/doc/<package>/copyright` once
installed.

| Package | Used for | Licence |
|--|--|--|
| bluez-alsa-utils 4.3.1-3, libasound2-plugin-bluez 4.3.1-3 ([bluez-alsa](https://github.com/arkq/bluez-alsa), Arkadiusz Bokowy and contributors) | Bluetooth audio over ALSA (the `bluealsa` device) | MIT |
| libspandsp2t64 0.0.6+dfsg-2.2 ([spandsp](https://github.com/freeswitch/spandsp), Steve Underwood) | a dependency of bluez-alsa-utils | LGPL version 2.1 |

Operating system interfaces used directly (no extra libraries): ALSA raw
MIDI device files on Linux, WinMM on Windows, CoreMIDI on macOS.

Build tools (not shipped): GCC, the MinGW-w64 cross compiler, zig (for the
old-glibc Linux build), Apple clang.

The app icon (`platform/icons/`) was made for this project.


The combined executable with xwax is distributed under GPL version 3.
The individual Decks4All source files retain their existing licence terms.
Android uses the SDL2 2.32.10 Java bridge with an Android 14 receiver flag
adjustment during packaging.

## yxml licence

Copyright (c) 2013-2014 Yoran Heling

  Permission is hereby granted, free of charge, to any person obtaining
  a copy of this software and associated documentation files (the
  "Software"), to deal in the Software without restriction, including
  without limitation the rights to use, copy, modify, merge, publish,
  distribute, sublicense, and/or sell copies of the Software, and to
  permit persons to whom the Software is furnished to do so, subject to
  the following conditions:

  The above copyright notice and this permission notice shall be included
  in all copies or substantial portions of the Software.

  THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
  EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
  MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
  IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
  CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
  TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
  SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
