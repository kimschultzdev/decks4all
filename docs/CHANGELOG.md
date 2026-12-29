# Changelog

## Unreleased

- **Stick effect settings** (Settings > CONTROLS): Effect settings opens a
  page with the rows of each stick effect: a stick curve (LINEAR, SOFT, HARD,
  SWITCH), a maximum strength (10-100 %) and the effect's own rows, with a
  description of the effect under them. Stick dead zone (5-30 %, default 14 %)
  for both sticks; `OD2_DEADZONE` is the default until it is changed. With the
  settings untouched the older effects sound exactly as before. NOISE can fade
  the track with the push (Track underneath, 100 % by default), has four noise
  types (WHITE, PURPLE, BROWN, PERLIN) and a Width from the centre to both
  sides. A push that gives no effect does not lock; a locked effect follows
  changes of its curve and maximum. A held stick keeps sounding on the Effect
  settings page. Saved in `settings.conf` (`src/fxparam.c`, `src/fxparam.h`).
- **FREEZE** stick effect, after NOISE: holds the first moment after the push as a
  drone, with a Repeat time of 25 to 500 ms. ECHO with Repeats above 55 % can ring out
  up to 25 s instead of the usual 6 s. A linked version without the effect
  ignores the choice.
- **SWELL and RESPONSE** stick effects, after FREEZE: a reverse-reverb-like
  swell that lands on the beat, and the track played
  through a room or a thing: the first 4 s of a WAV file. Spring, Metal Plate, Pipe,
  Tin Can, Large Church, Burst and Wash-Out files and four recordings of the
  Sonic Palimpsest library (CC BY 4.0, see THIRD_PARTY.md) come with the app and can be deleted (folder `impulses` in the data folder, or another one chosen with RESPONSE's
  Sound folder row, in the folder chooser of the recorder). Of the two, one sounds per deck at a
  time; the newest push wins. They use partitioned convolution, with the
  impulses made on a background thread (`src/convolve.c`, `src/impulse.c`,
  `src/impbank.c`). A long value in a settings row is now cut to fit. A linked
  version without these effects ignores the choice.
- **Set recording:** Settings > AUDIO OUTPUTS records the master to WAV,
  FLAC, MP3 160 or 320 kbit/s at 44.1 or 48 kHz, started by a double click
  (SELECT, can be changed) or with the audio. Directory chooser with new
  folders, base name, number or date, limit of 1-4 hours (`src/record.c`,
  `src/recfile.c`, `src/recui.c`). LAME and libFLAC are built from bundled
  source on every platform.

## 1.6.3

- **Exact seeking** for every decoder (`decoder_seek`), the base for playing
  long tracks without decoding them whole; nothing calls it yet. FAAD2 seeds
  its PNS noise per access unit (THIRD_PARTY.md).
- **Cue level** (Settings > CUE & HEADPHONES) in 1 % steps instead of 5;
  held LEFT/RIGHT keeps going after 500 ms, one step every 100 ms
  (`test/cue_level.sh`).
- **Nintendo Switch: the `.nro` starts.** Those of 1.6.0 to 1.6.2 crashed
  before their first line of code, because of wrong compiler flags. It also
  fills the screen without stretching, WiFi is switched on, settings are in
  `/switch/decks4all` and music in `/Music` on the SD card.
- Android is part of the release again.

## 1.6.2

Fixes for library sharing with a one-deck client, and one for every grid editor.

- **The client's headphone cue follows the host's deck.** It repeated only PLAY
  and CUE, so a beat jump, loop or tempo change left it seconds off, and with a
  double-deck host it never played. It plays on through short WiFi dropouts.
- Loading a track on a client no longer resets the GAIN of a deck on the host.
- The cue of Deck B uses Deck B's EQ and GAIN, not those of Deck A.
- LOAD on a deck that is playing no longer stops the client's cue. The host
  refuses that LOAD.
- **The client's grid editor works on its own playhead.** Hot cues and beat 1
  landed at 0:00, jumps moved only once, the preview was silent, and holding a
  hot cue did not delete it.
- **Grid and hot cue edits made on a client are saved on the host.** They were
  lost. This needs the new version on both; with an older host the client says
  that the edit was not saved.
- L2 on a track that is not the loaded one opens that track, not the loaded one.
- **Deleting hot cues 1 to 4 in the grid editor no longer moves the grid.** In
  single-deck layouts, holding START + D-pad also nudged beat 1 or the tempo.
- A track copy that fails is tried again. It blocked every later one until the
  next connection. A connection that stalls can no longer freeze the app when
  WiFi sync stops or on quit.
- Windows: a track copy replaces one of the same name from an earlier session.
- `make checks` runs again (`sync_test.sh` did not compile), and has new tests
  for all of the above.

## 1.6.1

- Fixed the Deck B client grid editor in single-deck library sharing. The client now opens the temporary local track copy instead of forwarding the editor to the host.
- Restored local editor controls on that client, including START tap-to-play and the START-plus-hotcue hold behavior.
- Added an offline regression covering the Deck B client topology and local editor playback.

## 1.6.0

- **Client headphone cue for library sharing.** The host remains the only
  master-audio renderer. When a controller loads a track, the host transfers a
  temporary source copy to the client so its headphone cue can be rendered
  locally without duplicating the master output.
- **Local grid preview.** In two-device single-deck mode, the controller opens
  the temporary copy in its own grid editor preview. Host deck transport and
  grid ownership remain authoritative.
- Added loopback coverage for temporary transfer, cue-only output, and local
  grid preview.

## 1.5.9

- **Fixed two-device library sharing.** In single-deck multiplayer with
  library sharing, device B's buttons did not work: its library view was
  empty, folder navigation corrupted the path being scanned, and — most
  visibly — its transport and jog controls did nothing because the host's
  engine never rendered deck B.
  - The controller's per-client library is now seeded on first contact,
    mirroring the three-device host behaviour.
  - `client_lib_navigate()` no longer frees the path it was just given — a
    use-after-free that made folder opens read garbage and, at random, open
    the wrong entry or an empty folder.
  - The grid editor opens for the two-device host as well as the three-device
    host.
  - A single-deck library host now renders deck B (audio, crossfader, sync
    and the controller's jog/FX) even though its screen shows only deck A.
    Deck B's play, cue, sync, jog and FX now actually reach the audio thread.

## 1.5.8

- **Independent browsing** in three-device multiplayer. Each controller now
  has its own library view: changing a folder or tab on one device no longer
  affects the other devices. The host's own browser is never disturbed by
  controller navigation. Supported tabs: FOLDERS, FAVORITES, PLAYLISTS,
  PREPARE, HISTORY — each fully independent per controller.
- **Independent grid editor**: opening the grid editor on one controller no
  longer shows it on the host screen or the other controller.

## 1.5.7

- **Shared browser** keeps the five tabs and FN shortcuts from 1.5.6. A
  controller can choose a host tab, open a folder and load a host track.
  The host and its controllers share the current view. Editing lists stays
  on the host. The row count shows transfer progress. Sync replies also
  carry the next missing row to recover from lost Wi-Fi packets.
- **Touch controls** work on host waveforms in both multiplayer layouts.
  Drag left while paused to seek forward, or right to go back. During
  playback, drag left to speed up or right to slow down. Lift to release.
- **Apple devices** use Bonjour to find sessions. An iPhone can also tap
  the status row while searching to enter an address for an older host.
- **Layout** has separate controls for text size and Deck B fader order.

- **macOS** packages include a universal app and separate Intel and Apple Silicon builds for macOS 11 or later.

Use 1.5.7 on both the host and controllers for shared tabs and remote seek.

## 1.5.6

- **FN layer** (double deck): holding the FN key now gives instant access to
  hot cues — face buttons and d-pad are HOT1–8, shoulders are BANK / SYNC
  MASTER / LOOP IN / LOOP OUT, sticks are SLIP / VINYL. Existing
  `mapping.conf` files are upgraded automatically on first run.
- **Browser**: FN + L1 / R1 now switches tabs (FOLDERS › FAVORITES ›
  PLAYLISTS › PREPARE › HISTORY). SELECT + L1 / R1 still works too.

## 1.5.5

New library browser.

- **Five tabs:** FOLDERS, FAVORITES, PLAYLISTS, PREPARE and HISTORY.
  SELECT + L1 / R1 changes tab; on wide screens a sidebar lists them all.
- **Columns.** On wide screens (900+ px of layout) the browser is a table:
  title, artist, album, genre, BPM, key, length, loudness, tags, file name.
  Choose them from the menu (COLUMNS) or with a right-click on the header;
  click a header to sort. Smaller screens keep two-line rows.
- **Favorites** for folders and tracks: SELECT + Y (or `f` on a keyboard).
  A star marks them everywhere. D-pad LEFT at the top of a folder opened
  from FAVORITES goes back to FAVORITES.
- **Playlists:** create (on-screen keyboard, named for today by default),
  rename, duplicate, delete (asks first, music files are never touched),
  move up / down, add and remove tracks, and reorder tracks (MOVE).
  Saved as M3U8 in `data/playlists/`, so other players can open them.
  Files moved inside the music folder are found again by name.
  Export a list as JSON and rekordbox XML with SELECT + R2.
- **PREPARE:** a queue for the set. SELECT + L2 adds the highlighted track
  (or a whole folder). Its menu can drop tracks from it once played
  (REMOVE TRACKS ONCE PLAYED).
- **HISTORY:** the tracks played this set, in order. Its menu saves it as a
  playlist.
- **Menu** with SELECT + A: every action of the highlighted row, with its
  shortcut. SELECT + B adds to a playlist. SELECT + X removes from a list.
- **Search** in any list (menu > SEARCH THIS LIST, or `/` / Ctrl+F).
- **Jump:** SELECT + LEFT / RIGHT jumps to the previous / next letter
  (or BPM / key group when sorted by them). L1 / R1 page up / down.
- **Mouse and keyboard on desktop:** click selects, double-click loads (left
  half of the screen to deck A, right half to deck B), wheel scrolls,
  right-click opens the menu. Typing works in the name and search boxes.
- **Text size** now also makes the browser rows bigger on 640x480 screens.
- Opened rekordbox XML files are listed under PLAYLISTS.
- The shared host library (multiplayer) shows BPM, key, length, favorites
  and tags too. **Every device in a multiplayer session needs 1.5.5**: an
  older host still works with a 1.5.5 client, but a 1.5.2 client shows no
  tracks from a 1.5.5 host.

## 1.5.2

- Fixed multiplayer clients (double-deck and single-deck library sharing)
  showing the previous track's waveform after loading a new track from the
  host, until the view was scrolled or zoomed. A mirrored track reuses the
  same slot in memory, and the waveform caches recognised a new track by its
  address. Every loaded track now carries its own serial number and all
  waveform caches (scrolling waveform, overview strip, grid editor) key on it,
  so every layout redraws as soon as a new track arrives.

## 1.5.1

- Fixed multiplayer library sharing (LIBRARY SHARING mode): loading a new
  track on the host while the client's library browser was open caused the
  client waveform to show a few beats of the previous track until the user
  zoomed in or out. The waveform ring-buffer texture cache was always
  invalidated at index 0; it now uses the correct deck index (0 for player A,
  1 for player B).
- Fixed waveform scrolling in the same mode: the display position used for
  scrolling the waveform was written to index 0 regardless of which player
  the client is, so player-B clients saw the scroll position snap to position
  zero every frame, producing the skip-and-jump effect.

## 1.5

- Fixed tempo analysis reading some 125 BPM house and indie dance tracks at
  250. A bass note on every off-beat no longer counts as a kick: doubling to
  233 BPM or more now also needs real kick-band energy on the off-beat.
  Refreshed the analysis cache.
- Fixed SELECT doing nothing on EmuELEC-style firmware (stock system of the
  R36 Ultra X): its controller mapping puts the hotkey ("guide") and SELECT
  ("back") on one button and SDL then reports only guide, which was ignored.
  Guide is read as SELECT when both share a button, so the SELECT layer and
  SELECT + START work there. Other pads are unchanged.
- Fixed the PortMaster launcher on older PortMaster releases (stock EmuELEC
  on the R36 Ultra X): it defaults `DEVICE_ARCH` to aarch64 and no longer
  fails when `pm_platform_helper`, `pm_finish` or gptokeyb2 are missing.
  Documented the `roms/ports_scripts/` launcher folder of EmuELEC-based firmware.
- Added M4A playback: AAC-LC, HE-AAC and HE-AACv2 through FAAD2 2.11.4, and
  Apple Lossless through Apple's reference decoder (ported to C). MP4 demux
  with minimp4. iTunes title, artist, key and cover art are read. More
  than two channels are downmixed to stereo; 20 to 32-bit ALAC plays at
  16 bits.
- Hardened the ALAC decoder against damaged files (bounded bit reads,
  frame and config checks, defined 32-bit arithmetic). 304 fuzzed files
  pass AddressSanitizer and UndefinedBehaviorSanitizer.
- The browser marks damaged tracks: a red row and a DAMAGED tag for files
  that will not open, decode no audio, have M4A frames that cannot be
  decoded, or end before the length in their FLAC header. The result is
  kept in a small .chk file next to the analysis cache; tracks analysed
  before are checked once in the background.
- TWO DEVICES: the headphone cue now holds a short, constant latency. The
  second device is resampled within 0.5 % by a PI controller that follows
  the clock drift between the two outputs, instead of a free-running FIFO
  whose delay wandered between about 40 and 130 ms and could run dry. The
  headphone device runs 256-frame blocks (about 19 ms in total with a USB
  DAC on the R36 Ultra). DECK TWO uses the same path for deck B.
- Added Settings > Audio routing > Master / headphone sync: delays the
  master or the headphones by up to 150 ms in 2 ms steps, crossfaded.
  The routing screen shows the buffer, drift and dropouts.
- Added Settings > Layout > Text size (NORMAL / LARGE / LARGEST) for sharp
  screens where the text comes out small, such as 1024x768 handhelds. The
  screen is drawn at fewer lines and scaled up, so text and controls get up
  to 28 % bigger there. Applies at once and is saved.
- Added an FN layer for handhelds with an FN key, such as the R36 Ultra
  (TAB on a keyboard). Hold FN and every other button, START included, can
  take a function of its own: in Settings > Button & MIDI mapping, press A on
  a function, then hold FN and press the button. The layer starts empty, so
  the default mapping is unchanged; the hint bar lists what is on it while FN
  is held. FN-layer lines in `mapping.conf` are written so older versions
  skip them.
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
- Added Settings > Layout > Deck B's EQ / stem fader order: MIRRORED makes the
  Double Deck mixer strip a mirror image, deck B's EQ bars (or stem faders)
  running from its edge inwards like deck A's, HI next to GAIN on both sides.
  The default, SAME AS DECK A, is the strip as before.

## 1.43

- Improved octave detection for tempo analysis: added harmonic comb filter
  evidence from kick and all-onset bands to resolve half-time / double-time
  ambiguity. Tracks with weak kicks but clear rhythmic onsets now read at the
  correct double tempo. Refreshed the analysis cache.
- Fixed BPM (tempo) control in multiplayer double deck mode. The stick tempo
  nudge was applied locally instead of being sent to the host.
- Added per-deck tempo nudge actions (A/B tempo +/-) to button mapping so
  tempo can be mapped to any button in any layout including multiplayer.
- Fixed: tapping START in the grid editor did nothing when the editor was opened from
  the browser (the browser flag stayed on and blocked the tap), so the preview could not be played.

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
- **Hot cues: 8 per deck**, saved with the track (`.cues` next to its cache
  file). Push a deck's stick and press START to switch that stick between FX
  and HOT CUE mode (remembered in settings). In HOT CUE mode: stick up +
  Y X B A = cues 1-4, stick down + Y X B A = cues 5-8; tap sets an empty cue
  (on the beat with quantize on) or plays from a set one (keeping the beat
  phase when playing with quantize on); hold 1 s clears it. Coloured, numbered
  flags in the waveform and ticks in the overview. Off by default: with both
  decks in FX mode every screen and the audio are unchanged. Not on the START
  layer, so stem mutes still work.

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
