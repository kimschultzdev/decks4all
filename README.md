# decks4all 1.6.2

Use 1.6.2 on the host and controllers for client headphone cue and local
grid preview in library sharing.
remote waveform seeking and jog controls. See the [multiplayer setup](platform/ios/README.md#connect-to-a-mac-host).

A single- or double-deck DJ player written in C11 on SDL2.

See [setup and controls](port/decks4all/CONTROLS.md) for two-player
WiFi control/library sync, beat master handoff, reference waveform, DVS and XML import.
[release notes](docs/CHANGELOG.md) and the [goal status audit](docs/GOAL_STATUS.md)
include compatibility and test limits.
Use a trusted private LAN. Control and library metadata are unencrypted; audio always stays local.
Build Android on Apple Silicon with `make android-tools` followed by
`make android`. Both ABIs use the same engine and SDL2. See
[Android packaging](platform/android/README.md).

For the iPhone developer build, run `make ios-project` on a Mac and follow
the [iPhone setup and touch controls](platform/ios/README.md).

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
  - Two decks playing MP3, FLAC, WAV, AIFF and M4A (AAC and Apple Lossless).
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
- **Mixer:** mixer mode to ride both decks' EQ and faders on the sticks (Double Deck); HPF lock, FX lock and backspin (stick + SELECT), five crossfader curves; three skins (REGULAR, DESKTOP 95, FRUTIGER AERO) with 17 colour palettes and 8 waveform colour sets, chosen separately.
- **Beat grid editor** for each track: bar count, offset, BPM, metronome and a drift check.
- **Folder browser:** browse the whole storage (other SD cards, USB sticks, any disk); sort by name, artist, BPM, key, length or not-played; tracks played in this set are ticked; damaged files are marked red; BPM range per folder.
- **Button & MIDI mapping:** three pad layers (plain, hold SELECT, hold START) and MIDI learn. MIDI works on Linux, Windows and macOS.
- **Folder browser:** browse the whole storage (other SD cards, USB sticks, any disk); sort by name, artist, BPM, key, length or not-played; tracks played in this set are ticked; BPM range per folder.
- **Button & MIDI mapping:** three pad layers (plain, hold SELECT, hold START), a fourth on handhelds with an FN key (hold FN), and MIDI learn. MIDI works on Linux, Windows and macOS.
- **Audio routing:**
  - stereo, split cue, a 4-channel interface, or two devices
  - per-deck headphone cue, and the headphones play the master while no cue is on (optional)
  - two devices: the headphones keep a short, constant delay (about 19 ms on the R36 Ultra with a USB DAC), and Master / headphone sync lines the two outputs up
  - devices can be plugged in and out while playing
  - Bluetooth headphones on ArkOS-based firmware (bluez-alsa, no PulseAudio): a BLUETOOTH output for the headphone cue or the master, reopened when the headphones come back; Settings shows the whole delay, and the cue timing offset goes to +/- 400 ms to line it up
- **Any screen size:** 720x720 is the reference, and other screens get the same layout fitted to them. Settings > Layout hides the hint lines, EQ bars or stem faders for more waveform room.
- **Dual-screen desktop workspace:** use Settings > Layout > Double screen to choose twin decks or a deck with browser/grid editor. The dual-screen options keep the mixer placement configurable on either display.
- **Light on the handheld:**
  - idle and deep-idle frame throttling
  - batched text rendering and cached waveform textures
  - streaming decode, so playback starts right away

## Get it running
The [release archive](https://github.com/kimschultzdev/decks4all/releases) contains published versions. For a local 1.6.2 build, use the matching files in the release folder.

| Platform | Package | How to start |
|---|---|---|
| Handheld | PortMaster ZIP | Extract into `roms/ports/` |
| Mac | macOS universal, arm64 or x86_64 ZIP | Open decks4all.app. The universal app supports Intel and Apple Silicon on macOS 11 or later. Builds are ad hoc signed and unnotarized. |
| Windows x64 | Windows ZIP | Extract and run decks4all.exe |
| Linux x86_64 | Linux tar.gz | Extract and run decks4all.sh with SDL2 installed |
| Android | Debug APK | Install on arm64-v8a or x86_64 |
| iPhone | Development build | Use a provisioned device or [sign in Xcode](platform/ios/README.md) |
| Source | Source ZIP or tar.gz | See [build instructions](docs/BUILDING.md) |

On EmuELEC-based firmware (the stock system of the R36 Ultra X, for one) the
Ports menu lists launchers from their own folder: keep the `decks4all` folder
in `roms/ports/` and put `decks4all.sh` in `roms/ports_scripts/`.

Bluetooth headphones on ArkOS-based firmware (dArkOS4Clone on the R36 Ultra,
with a Bluetooth USB dongle): start **Ports > decks4all Bluetooth Setup**
once and pick Install. It installs bluez-alsa (bundled, no network needed on
dArkOS4Clone), an **Options > Bluetooth** menu for pairing and an adapter
watchdog, then restarts EmulationStation; in decks4all pick BLUETOOTH in
Settings > AUDIO OUTPUTS. Run it again to update or uninstall. ROCKNIX and
desktops list Bluetooth devices as ordinary outputs and need none of this.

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
