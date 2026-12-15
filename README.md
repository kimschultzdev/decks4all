# decks4all 1.420

A single- or double-deck DJ player written in C11 on SDL2.

See [setup and controls](port/decks4all/CONTROLS.md) for two-player
WiFi control/library sync, beat master handoff, reference waveform, DVS and XML import.
[release notes](docs/CHANGELOG.md) and the [goal status audit](docs/GOAL_STATUS.md)
include compatibility and test limits.
Use a trusted private LAN. Control and library metadata are unencrypted; audio always stays local.
Build Android on Apple Silicon with `make android-tools` followed by
`make android`. Both ABIs use the same engine and SDL2. See
[Android packaging](platform/android/README.md).

- Made for 720x720 (should adapt to others) Linux handhelds and tuned on the Anbernic R36 Ultra
  (RK3326, 4x Cortex-A35, Mali-G31, ROCKNIX). Packaged for PortMaster.
- Also runs on Windows, macOS and Linux desktops.

The PortMaster build uses Cortex-A35 `-O3` scheduling and omits the frame
pointer. Desktop and Android builds retain the portable `-O2` profile.

Created by **Kim Schultz** · @kimschultz.jpg · kimschultz.com.br

## Contact & bug reports
decks4all is made by **Kim Schultz** · Instagram [@kimschultz.jpg](https://instagram.com/kimschultz.jpg) · [kimschultz.com.br](https://kimschultz.com.br)

Found a bug, or something that doesn't feel right? I'd really love to hear
about it. Please send me a message on Instagram,
**[@kimschultz.jpg](https://instagram.com/kimschultz.jpg)**. It helps a lot if
you tell me:

- which device or computer you're on (and the screen size, if it's a handheld),
- what you were doing when it happened,
- and, if you can, the `log.txt` file:
  - handhelds: `roms/ports/decks4all/log.txt`
  - Windows: `%APPDATA%\decks4all\log.txt`
  - macOS: `~/Library/Application Support/decks4all/log.txt`
  - Linux: `~/.local/share/decks4all/log.txt`

Ideas and feature wishes are welcome too. Thank you for playing with it!

## What it does
- **Decks and analysis:**
  - Two decks playing MP3, FLAC, WAV and AIFF.
  - Each track is analysed once (BPM from 60 to 260, beat grid, auto cue, key, loudness) and the result is cached.
  - Scrolling 3-band waveforms are drawn at each deck's tempo, so synced beats line up across the screen.
  - Each deck also shows an overview of the whole track.
- **Sync and tempo:**
  - SYNC uses a phase-locked loop.
  - Key lock uses a WSOLA time-stretch, with NEON on ARM.
  - Cue, loops and beat jumps are quantized; PLAY can be quantized too (optional).
- **CDJ controls:** CDJ-style CUE, loops (x2 / ÷2), beat jump, and pitch ranges ±6 / ±10 / ±16 / WIDE.
- **Stick FX**, set per deck and per direction:
  - low-pass and high-pass (both go all the way to silence)
  - beat-synced echo and roll
  - reverb, gate, crush, flanger, noise
- **3-band isolator EQ per deck**, for DJ controllers:
  - Linkwitz-Riley crossovers at 250 Hz and 2.5 kHz
  - full kill, up to +6 dB, no clicks
  - it isn't on the gamepad by default; map it to buttons or MIDI
- **Stems:** tracks split on a computer (Demucs, UVR, Logic ...) play as vocals, drums, bass and other; mute them with START held or ride them with MIDI faders. Stem lanes in the waveform, stem faders on the mixer; stems are lined up with the track automatically. Built to fit in 1 GB of RAM.
- **Auto-gain:** every track is levelled to a loudness target (-14 LUFS by default) from its loudest parts; manual GAIN per deck (remembered per track) and a master gain, both also automatic; everything in Settings > Gain & loudness.
- **Keys:** detected key shown as Camelot and note name (8A · A min).
- **Mixer:** HPF lock, FX lock and backspin (stick + SELECT), five crossfader curves; three skins (REGULAR, DESKTOP 95, FRUTIGER AERO) with 17 colour palettes and 8 waveform colour sets, chosen separately.
- **Beat grid editor** for each track: bar count, offset, BPM, metronome and a drift check.
- **Folder browser:** browse the whole storage (other SD cards, USB sticks, any disk); sort by name, artist, BPM, key, length or not-played; tracks played in this set are ticked; BPM range per folder.
- **Button & MIDI mapping:** three pad layers (plain, hold SELECT, hold START) and MIDI learn. MIDI works on Linux, Windows and macOS.
- **Audio routing:**
  - stereo, split cue, a 4-channel interface, or two devices
  - per-deck headphone cue, and the headphones play the master while no cue is on (optional)
  - devices can be plugged in and out while playing
- **Any screen size:** 720x720 is the reference, and other screens get the same layout fitted to them. Settings > Layout hides the hint lines, EQ bars or stem faders for more waveform room.
- **Dual-screen desktop workspace:** use Settings > Layout > Double screen to choose twin decks or a deck with browser/grid editor. The dual-screen options keep the mixer placement configurable on either display.
- **Light on the handheld:**
  - idle and deep-idle frame throttling
  - batched text rendering and cached waveform textures
  - streaming decode, so playback starts right away

## Get it running
| Platform | Download | How to start |
|---|---|---|
| Handheld | [PortMaster ZIP](https://github.com/kimschultzdev/decks4all/releases/download/1.420/decks4all-1.420-PortMaster.zip) | Extract into `roms/ports/` |
| Mac with Apple Silicon | [Mac app ZIP](https://github.com/kimschultzdev/decks4all/releases/download/1.420/decks4all-1.420-macOS-arm64.zip) | Extract and open decks4all.app. The app is ad hoc signed and unnotarized. |
| Windows x64 | [Windows ZIP](https://github.com/kimschultzdev/decks4all/releases/download/1.420/decks4all-1.420-Windows.zip) | Extract and run decks4all.exe |
| Linux x86_64 | [Linux archive](https://github.com/kimschultzdev/decks4all/releases/download/1.420/decks4all-1.420-Linux-x86_64.tar.gz) | Extract and run decks4all.sh |
| Android | [Debug APK](https://github.com/kimschultzdev/decks4all/releases/download/1.420/decks4all-1.420-Android-debug.apk) | Test build for arm64-v8a and x86_64 |
| Mac build kit | [Source and build script](https://github.com/kimschultzdev/decks4all/releases/download/1.420/decks4all-1.420-macOS.zip) | Extract and open Build on Mac.command |
| Source | [ZIP](https://github.com/kimschultzdev/decks4all/releases/download/1.420/decks4all-1.420-source.zip) or [tar.gz](https://github.com/kimschultzdev/decks4all/releases/download/1.420/decks4all-1.420-source.tar.gz) | Build instructions are in docs/BUILDING.md |

On EmuELEC-based firmware (the stock system of the R36 Ultra X, for one) the
Ports menu lists launchers from their own folder: keep the `decks4all` folder
in `roms/ports/` and put `decks4all.sh` in `roms/ports_scripts/`.

How to play: [`port/decks4all/CONTROLS.md`](port/decks4all/CONTROLS.md).

## For developers
| Document | What it covers |
|--|--|
| [`docs/BUILDING.md`](docs/BUILDING.md) | every platform's build, step by step |
| [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) | source map, threads, audio path, screen layout, platform layer, how to add actions / settings / skins / FX, testing |
| [`docs/CHANGELOG.md`](docs/CHANGELOG.md) | what changed |
| [`docs/GOAL_STATUS.md`](docs/GOAL_STATUS.md) | implementation audit and remaining hardware validation |
| [`THIRD_PARTY.md`](THIRD_PARTY.md) | libraries, fonts and their licences |
| [`CONTRIBUTING.md`](CONTRIBUTING.md) | reporting bugs, sending changes |

Quick start:

    sudo apt install build-essential libsdl2-dev
    make host && ./build/decks4all.host ~/Music

## Licence
decks4all is free software: you can redistribute it and/or modify it under
the terms of the **GNU General Public License version 3** (or any later
version) as published by the Free Software Foundation. See [`LICENSE`](LICENSE).
It comes with no warranty.

Copyright (C) 2026 Kim Schultz · [@kimschultz.jpg](https://instagram.com/kimschultz.jpg) · [kimschultz.com.br](https://kimschultz.com.br)

The third-party parts keep their own licences (all compatible with the GPL);
they are listed in [`THIRD_PARTY.md`](THIRD_PARTY.md) and in the app under
Settings > Credits.
