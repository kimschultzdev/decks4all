# Changelog

## Unreleased

- Added mixer mode for Double Deck: ride the EQ and channel faders of both
  decks at once on the sticks. Map "Mixer mode" to a button in Settings >
  Button & MIDI mapping (it has no default button; START + a D-pad direction
  is free in the default mapping), then press it to start and again to stop.
  While it is on, L1 / L2 move deck A's selection up and down its strip (HI,
  MID, LOW, VOL; the stems when the strip shows stem faders), round from one
  end to the other, so L2 from VOL goes to HI; R1 / R2 do the same for deck B; each stick's up / down sets its deck's control and
  left / right still jogs. An EQ band stops at 0 dB until the stick has come
  back, so flat is easy to find. The mixer strip grows while it is on
  (faders half as big again, the waveforms a little shorter but still in
  view): the selected control is framed, and both decks' selected controls
  and values are shown large over the crossfader. In Single Deck the same
  button opens the deck's MIXER panel.

## 1.43

- Improved octave detection for tempo analysis: added harmonic comb filter
  evidence from kick and all-onset bands to resolve half-time / double-time
  ambiguity. Tracks with weak kicks but clear rhythmic onsets now read at the
  correct double tempo. Refreshed the analysis cache.
- Fixed BPM (tempo) control in multiplayer double deck mode. The stick tempo
  nudge was applied locally instead of being sent to the host.
- Added per-deck tempo nudge actions (A/B tempo +/-) to button mapping so
  tempo can be mapped to any button in any layout including multiplayer.

## 1.420

- Kept fractional tempos when rounding would cause drift. Removed an octave
  change during whole-BPM rounding and tightened double-time detection.
- Checked repeated bass attacks across sections and located the start of
  each bar relative to the final grid, including pickup beats.
- Aligned waveform bars, phase lights, grid editor and metronome accents.
  Preserved manual downbeats across fresh analysis and cached loads.
- Refreshed the automatic analysis cache and added timing and remote grid tests.

## 1.414

- Added independent stereo deck outputs on a four-channel interface or two
  devices. Saved pair assignments and device choices separately from cue mode.
- Routed grid preview and metronome to an idle deck with a header warning
  on the host and remote editor. Preview pauses when both decks are busy.

## 1.413

- Double Deck Multiplayer carries both sticks and their selected effects.
  Either controller slot can address A and B independently.
- Corrected Deck B load confirmation, touch targeting, cue regions, headphone
  cue and mixer status. Protect playing Deck B when switching layouts.
- Skip redundant mixing on connected dual controllers. Let echo and reverb
  decay when the host restores its own FX selection.
- Added two-device loopback and rendered filter checks. Restored the WiFi
  test harness for control-only sync and included three-device coverage.

## 1.412 patch

- Rebuilt the 1.41 analysis changes with a versioned cache format so existing
  analysis files are safely re-created instead of being read with the wrong
  header layout.
- Completed bar-phase propagation to the grid editor, phase meter and remote
  deck views. Manual grid edits explicitly become bar 1.

## 1.41

- Added harmonic mid-band onset energy for melodic and ambient intros.
- Added drift-aware tempo selection for tracks whose attacks move against a
  single global BPM.
- Added automatic four-beat downbeat detection and bar-aware grid reporting.
- Added a sync tempo-match setting that can lock synchronization to 1:1 BPM.
- Added double-deck multiplayer support for remote host control.

## 1.34

- Fixed the three-device multiplayer host waveform guide so Deck A and Deck B
  handheld clients receive the full peak waveform, not only beat markers.
- Made individual beat-grid lines opaque so all four beats in each bar remain
  visible on handheld GLES renderers.

## 1.33

- Fixed FX settings selection so all four deck/direction slots address the
  correct runtime effect and status panels show the active slot configuration.
- Added settings hover and mouse-wheel navigation, including lower rows such
  as Play button quantization on desktop/macOS and touch-capable builds.
- Updated release metadata and package names to 1.33.

## 1.33

- Fixed FX settings selection so all four deck/direction slots address the
  correct runtime effect and status panels show the active slot configuration.
- Added settings hover and mouse-wheel navigation, including lower rows such
  as Play button quantization on desktop/macOS and touch-capable builds.
- Updated release metadata and package names to 1.33.

## 1.3 local-audio update (December 2026)

- Removed the experimental Audio over WiFi/250 ms PCM transport from the
  settings and runtime. WiFi is now reserved for control, beat synchronization,
  artwork and library metadata; every device renders to its own local output.
- Legacy `wifi_master_audio` settings are ignored and are not written back.
- Removed the audio callback handoff, reducing network/audio coupling on all
  desktop, Android and PortMaster builds.
- Added Share Library three-instance roles: one desktop Host plus independent
  Deck A and Deck B handheld clients. The host fans out control/library
  metadata and applies mixer changes from either client; audio remains local.

## 1.3 alpha 2 (December 2026)

- Added a dedicated UDP worker, lock-free audio queues, 250 ms timestamped
  playout, redundant packets, clock drift compensation and gap counters.
  Both units must use alpha 2. The larger control packets include waveform peaks.
- Either player can be beat master. MASTER transfers control without moving the
  mix output. The other playing deck takes over on master pause or track change.
- Single Deck shows both titles, keys, artists and covers in the upper left.
  MT, SYNC, PFL and BROWSE share four equal buttons on the right. Paired players
  exchange small thumbnails outside the audio stream.
- Added a small comparison waveform on single-player screens, live over WiFi,
  from the other local deck on two screens or from a silent reference track.
- Added slip, vinyl jog, momentary reverse and beat roll, manual loop in/out,
  persistent hot cues and ten memory cues or loops per track.
- Added key shift, reverse toggle, slip reverse and a second performance page.
  Cue and loop quantize can use half, quarter or eighth beats.
- Rekordbox XML exports retain track title, artist and tonality metadata and can
  relocate absolute Music paths under `OD2_REKORDBOX_MUSIC`.
- Grid Editor now uses tap START for play/pause and hold START for hotcue
  editing. The default layer assigns D-pad left/up/down/right to cues 1–4 and
  Y/X/B/A to cues 5–8, while custom START-layer mappings remain respected.
- Holding START now exposes the same eight hotcue buttons in every performance
  mode, with theme-colored overview regions and live pressed feedback from
  gamepad or mapped MIDI input.
- Added opt-in stereo DVS decoding, exported rekordbox XML browsing and
  receive-only DJ LINK beat following. Includes a debug Android APK build.
- Wireless master remains experimental. Test with music before relying on it.
  No physical timecode media or CDJ hardware was available for validation.

## 1.3 alpha 1 (December 2026)

- Added Single Deck and Single Deck Multiplayer with an APK-inspired player,
  optional mixer, per-track trim, eight temporary hot cues and two independent
  gamepad/MIDI mapping profiles. Single mode unloads the second track and
  skips its DSP and waveform allocation.
- Added quantized auto loops from 1/32 to 64 beats, reloop and single-player
  beat jumps from 1/2 to 128 beats.
- Added explicit two-player LAN pairing, BPM and phase follow, three mixer
  sharing modes, local outputs and an experimental wireless master on A.
- Added a second SDL window with twin players or browser/grid view and
  configurable mixer placement. The two screens use one audio engine.
- See port/decks4all/CONTROLS.md for setup and testing limitations.
  Android, DVS, rekordbox and branded network integrations are outside this alpha.

## 1.2 (December 2026)
- **Stems.** A track with stems split on a computer (Demucs, UVR, Logic ...)
  in a `Track.stems/` folder or as `Track (Vocals).wav`-style files plays as
  its four parts: vocals, drums, bass, other. Mute and bring them back with
  START held (Y X L1 L2 deck A, B A R1 R2 deck B, L3 / R3 all back on), or
  ride them with MIDI faders. Stems are lined up with the track on their
  own; ones that don't match it are not used.
- Stem decks show **stem lanes** in the waveform and **stem faders** where
  the EQ was (the EQ still works when mapped); the crossfader got shorter to
  make room.
- **Memory guard for 1 GB devices:** all decoded audio stays under 700 MB and
  leaves room for the system; when stems don't fit the deck plays the plain
  track and says so.
- **START layer:** a third pad layer (hold START), mappable for any function
  in Settings > Button & MIDI mapping. START tapped alone still opens BROWSE.
  1.1 mappings get the stem layer added where the buttons are free.
- **Settings > Stems:** load stems on / off, mute fade (15 ms up to 2 beats),
  mutes kept or reset on a new track.
- **Settings > Layout:** show or hide the stem faders, the EQ bars, the hint
  lines (more room for the waveforms) and the stem lanes. Functions keep
  working; only the screen changes.
- **Skins, colours and waveform colours are three separate choices.**
  Skins: REGULAR (flat), DESKTOP 95, FRUTIGER AERO (the former SKY GLASS).
  Each has its own palettes, 17 in all; new: DESKTOP 95 PLUM, SLATE, NEON,
  CANDY and AERO OCEAN, MEADOW, NEON NIGHT (dark glass), CANDY BUBBLE.
  Eight waveform colour sets work with any palette and stay readable on
  light backgrounds. Every 1.1 skin looks exactly the same as before, and a
  1.1 setting carries over.
- **Backgrounds for FRUTIGER AERO** (Settings > Background): GRADIENT,
  BUBBLES, PILLS, BEACH, UNDERWATER, SMILEY -- the last three in the
  style's own look (sun and lens flare, glass bubbles, glossy jelly shapes),
  all drawn in code. Drawn once into a texture, so the browser and settings
  draw half as many calls per frame as before.
- **Faster track analysis:** the tempo search does the same sums without a
  slow maths call per sample -- about a quarter less time per track (BPM,
  grid, key and loudness bit-identical on 41 test tracks), so a library is
  analysed sooner and the handheld runs cooler meanwhile.
- **Stems use less CPU:** a small per-deck cache of mixed frames means each
  frame is mixed once instead of four to five times (key lock re-reads
  audio); about 20 % less audio CPU with stems, the sound bit-identical.
- **Sharper text on 480x320 screens:** drawn at 720x480 with slimmer deck
  headers instead of being shrunk from 900x600. The Gain page scrolls there.
- `make host` builds on macOS with current Homebrew SDL2; `make aarch64`
  works without a cross gcc (falls back to zig); `make sd` copies the
  handheld build onto a mounted SD card. Test mode: `OD2_WAIT_ANALYSIS=1`
  waits for the decks' analysis before the script runs; `make drawcount`
  logs draw calls and overdraw per frame. Settings rows are named
  (`SET_...`), and the code says how to add settings, scenes, formats and
  engine stages.

## 1.1
- **Beat 1 is beat 1.** Tracks that start right on the kick no longer get a
  grid that starts on beat 2.
- **Whole-number BPM first.** When the analysis lands between whole numbers,
  nearby whole tempos (and their halves / doubles) are tried; one is taken
  only if the grid stays locked to the kicks over the whole track.
- **Fast tracks, half-time readings.** 88-116 BPM readings of 176-232 BPM
  tracks (hardcore, frenchcore, D&B, breakcore) are doubled when the drums
  say so; 128 house with an off-beat kick stays 128.
- **BPM range per folder.** Settings > BPM range sets it for the folder on
  screen; sub-folders follow unless they have their own.
- **Key detection.** Every track gets a key, shown as Camelot and note name
  (8A · A min) in the browser and on the deck. Tags (Mixed In Key, rekordbox,
  Traktor) are shown first when present, or always the detected key
  (Settings > Key shown).
- **Auto-gain.** Each track's loudness (ITU BS.1770, its loudest 30 % by
  default) sets a fixed gain to the target (-14 LUFS by default): loud
  masters are turned down, quiet ones lifted only a little and never past
  their peak. Nothing reacts live, so it cannot pump.
- **GAIN per deck** (manual, remembered per track) with a GAIN meter next to
  the EQ, mappable to pad buttons or a MIDI knob (not mapped by default).
- **Master gain**, manual and automatic (a slow, gated leveler), and a
  tunable soft limiter. Settings > Gain & loudness has every setting and a
  live readout.
- **Grid editor plays in the headphones** when a headphone output exists.
- **Browser:** sorting (SELECT + UP / DOWN: name, title, artist, BPM, key,
  length, not played first) and played-this-set marks (a tick and the play
  order, after 30 s on the master; kept across restarts for 8 h).
- **Two new skins:** SKY GLASS (glossy glass, sky and bubbles) and DESKTOP 95
  (grey 3D panels on a teal desk). Every skin's waveform now uses three
  clearly different colours for low / mid / high.
- **Other handhelds:** away from ROCKNIX the pad is read through PortMaster's
  controller mapping for the device, by position, so buttons are right on
  the first try on Knulli, muOS, ArkOS, AmberELEC, CrossMix and others.
- The analysis cache version went up: every track is analysed once more, in
  the background. Hand-edited grids are kept.

## 1.0
- **Stick + SELECT tricks:** FX lock (stick up / down + SELECT holds that
  FX, the same again releases it; up and down lock independently, so the
  other one stays playable) and backspin (stick 75 % left / right +
  SELECT: the deck spins back, slows down and stops).
- **SAKURA**, a seventh theme: light blush background with pink details.
- **BPM range setting** (Settings > BPM range): AUTO, or a one-octave range
  from 60 - 120 up to 130 - 260 BPM that every analysed track is put into.
  Changing it re-analyses the folder on screen when Settings closes; other
  folders follow when opened (the cache remembers which range a result is for).
- **Grid editor BPM hold** is steadier: 0.01 steps at ~0.25 BPM a second for
  3 s, then whole BPM numbers at ~10 a second, independent of the frame rate.
- **Browse the whole storage.** The browser is a folder browser: UP A FOLDER,
  sub-folders, then tracks (D-pad RIGHT opens, LEFT goes up), on every
  version: other SD cards and USB sticks on handhelds, any disk on computers
  (the drive list on Windows). The last folder is remembered.
- **Clear package names:** `decks4all-1.0-PortMaster.zip`, `-Windows.zip`,
  `-Linux-x86_64.tar.gz`, `-macOS.zip` (build kit), `-source.zip / .tar.gz`.
- **The hint bar follows the mapping.** The deck screen's two hint lines are
  built from the live button mapping (normal and SELECT layers), so remapped
  buttons show up there. They show gamepad buttons, or keyboard keys when the
  keyboard was used last (computers).
- **Fast tracks get the right BPM.** Tempo detection now covers 60-260 BPM.
  A new octave check (is there a full kick on the off-beat?) and a choice of
  the sharpest-lining beat family fix fast tracks that came out at half or
  2/3 speed (psytrance, hardstyle, hardcore, frenchcore, drum & bass). House
  and techno results are unchanged. The analysis cache version went up, so
  every track is re-analysed once, in the background. Hand-edited grids are
  kept.
- **Headphones play the master when no deck cue is on** (two-output modes).
  Pressing a deck cue switches to cue listening. It's an option in Settings >
  Audio routing ("Master in headphones when no cue", default ON).
- **Grid editor:** holding UP / DOWN fine-tunes the BPM in 0.01 steps for
  3 s, then runs through whole BPM numbers fast. BPM limit raised to 300.
- **New name: decks4all** (it was "OpenDeck 2 Tracks"). The handheld port now
  lives in `roms/ports/decks4all/`; on first start it copies the settings,
  mapping and analysis cache from the old `opendeck-2tracks` folder. Desktop
  builds move their files from `decks4all/OpenDeck 2 Tracks` up to `decks4all/`.
- **New platforms:** Windows (x64), macOS (app bundle, built on the Mac)
  and Linux desktops (x86_64), next to the PortMaster handheld build. On a
  computer:
  - the window is resizable, and F11 switches fullscreen
  - standard gamepads work by button position, and the keyboard works too
  - MIDI controllers work through each system's own MIDI support
  - the music folder can come from the command line or be dropped onto the window
- **Any screen size:** the layout fits other resolutions (rows stretch to
  the width, the waveforms take the spare height). 720x720 is unchanged,
  pixel for pixel.
- **3-band isolator EQ per deck**, for DJ controllers. Linkwitz-Riley
  crossovers at 250 Hz and 2.5 kHz, full kill, up to +6 dB, no clicks.
  It isn't on the gamepad by default; map it to buttons or MIDI.
- **Settings > Credits** lists the author and every library used.
- **Deeper idle:** with nothing playing or touched for 5 s, the screen
  redraws about 4 times a second instead of 15, so the battery lasts
  longer. Any input wakes it at once.
- Platform code (folders, MIDI, file saving, thread priority) has moved to
  `src/plat.c`.

## 0.4.0
Button & MIDI mapping, audio routing and headphone cue, six skins, grid
editor improvements, play button quantization, echo and roll FX.
# 1.3-alpha2 sync/control follow-up

- WiFi master handoff now performs the same one-time phase snap and ongoing
  PLL correction as local dual-deck SYNC.
- Added multiplayer `LIBRARY SHARING` mode to the Sync settings model.
- Single-deck right stick defaults to tempo minus/plus horizontally and deck
  level down/up vertically.
- Single-deck BROWSE control now exposes FX-slot and HPF-lock status above the
  browser action.
- Added a baked-in Quick playlist: SELECT+L2 adds the selected track and
  SELECT+R2 exports portable M3U8, JSON and rekordbox XML files.
