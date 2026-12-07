# Changelog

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
