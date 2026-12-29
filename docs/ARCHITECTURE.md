# How decks4all is built

A guide for people who want to change, extend or port the code. Read it
together with the comments at the top of each source file.

## Ground rules

These keep the app what it is. Please keep them when you contribute.

1. **720x720 is the reference screen.** On a 720x720 display every screen
   must look exactly as it does now, pixel for pixel. Other sizes adapt
   (see *Screen layout*). Check with the screenshot test below.
2. **The default pad mapping is fixed.** New functions get *no* default
   button; users map them in Settings > Button & MIDI mapping.
   `mapping_defaults()` must keep reproducing the original layout.
3. **The audio thread never waits.** No locks, no allocation, no file or
   log I/O, no system calls in `engine_render()` and what it calls. The UI
   talks to it through atomics, the display seqlock and small command
   fields.
4. **Cheap on a Cortex-A35.** The target is a 1.3 GHz quad A35 with a
   Mali-G31. Measure before and after (see *Performance*).
5. **Plain C11 + SDL2.** No other runtime dependencies. Anything
   operating-system specific goes in `src/plat.c`.

## Names
The app, its window, packages, launcher and folders are all called
**decks4all**. Inside the code the short prefix `od2` / `OD2_` is kept
(`od2.h`, `od2_log`, the `OD2_*` environment variables, `.od2` cache
files), so existing setups, `pad.conf` files and analysis caches keep
working. Please use it for new internal names too.

## Source map

| File | What lives there |
|--|--|
| `src/od2.h` | shared types: `Track`, `Deck`, `Engine`, `UiState`, `Settings`, action ids, settings rows |
| `src/main.c` | `main()`, command line, pad/keyboard/gamepad input, button repeat, the frame loop and idle logic, `screen_pick()`, the offline test mode (`run_test`, `run_cmd`) |
| `src/plat.c`, `src/plat.h` | everything per operating system: folders, safe file replace, thread priority, desktop/handheld mode, MIDI backends, the handheld FN key |
| `src/engine.c` | the audio engine: SDL audio callback, decks, sync PLL, quantized play, key lock (WSOLA, NEON on ARM), 3-band EQ, filters, crossfader, headphone cue, output routing |
| `src/fx.c` | the stick FX (filters, echo, roll, reverb, gate, crush, flanger, noise, freeze, and the playing of swell and response) |
| `src/fxparam.c`, `src/fxparam.h` | stick effect settings: the rows, choices and defaults of Settings > CONTROLS > Effect settings, stick curves, maximum strength, saving (no SDL, so the unit test builds without it) |
| `src/convolve.c`, `src/convolve.h` | partitioned convolution of a mono input with a stereo impulse, NEON on ARM; parts of 512 frames (the output delay), 4096 after the first 8192 (no SDL, no threads) |
| `src/impulse.c`, `src/impulse.h` | the impulses of SWELL (calculated) and RESPONSE (read from a WAV file), levelled (no SDL, no threads) |
| `src/impport.h` | the lock-free exchange between one effect slot and the thread that makes impulses |
| `src/impbank.c`, `src/impbank.h` | the thread that makes impulses, and RESPONSE's folder of WAV files |
| `src/record.c`, `src/recfile.c`, `src/recui.c` | set recording: the audio callback only copies the limited master into a ring (22 s at 48 kHz), a writer thread does the rest (start / stop, limits, 4 GB parts, falling back to another folder: `record.c`); file formats, names and the resampler (`recfile.c`, no SDL, no `od2.h`); settings rows, folder chooser, button (`recui.c`) |
| `src/track.c` | decoding (dr_mp3 / dr_flac / dr_wav, M4A in `src/m4a.c`: minimp4 demuxing, FAAD2 for AAC, Apple's ALAC decoder for Apple Lossless) on a loader thread, chunked PCM storage, analysis cache files, grid override files, stem loading (`load_stems`: the stems replace the track's PCM, memory budget `pcm_budget`, falls back to the plain track) |
| `src/stems.c` | stems: finding them next to a track (`stems_find`, name synonyms), lining them up with the track (`stems_offset`, correlation of the first 30 s), free memory (`mem_available_mb`), summing them (`stems_mix_sample`) |
| `src/analysis.c` | BPM, beat grid, first beat, waveform bands |
| `src/library.c` | the browser's folder: parent / sub-folders / tracks (`library_reopen`, `library_parent`), tags, background analysis of that folder's tracks |
| `src/ui.c` | all drawing: deck screen, browser, settings and its sub-pages (mapping, audio routing, credits), grid editor screen, skins, text batching |
| `src/editor.c` | grid editor logic (its own preview player) |
| `src/mapping.c` | actions, pad layers, MIDI parsing and learn, `mapping.conf` |
| `src/settings.c` | settings rows, `settings.conf`, audio routing page logic |
| `src/fonts.c` | the two Barlow Condensed fonts, embedded (`tools/embed.py`) |
| `src/third.c` | the single-header libraries' implementations |
| `port/` | PortMaster launcher, `port.json`, `CONTROLS.md`, gptokeyb kill-switch file |
| `platform/` | Windows resources, macOS app bundle + build script, Linux launcher, icons |
| `test/` | small stand-alone analysis tools |

## Threads

| Thread | Job | Priority |
|--|--|--|
| main (UI) | input, `continuous()`, MIDI polling, drawing, frame pacing | normal |
| SDL audio callback | `engine_render()`: decks -> EQ -> FX -> filter -> cue tap -> faders -> crossfader -> soft clip -> routing | SDL audio (high) |
| second audio device (TWO DEVICES mode) | plays the headphone cue from a lock-free ring (`cuering.c`) in 256-frame blocks; the reader resamples by a few hundred ppm to hold a constant delay | SDL audio |
| `od2-loader` (one per load) | decodes a track into chunks, publishes `frames_ready`, analyses if not cached | low (+ nice 8 on Linux) |
| `od2-library` | analyses library tracks that have no cache yet; pauses while a deck loads | low (+ nice 15 on Linux) |
| `od2-impulses` | makes and frees the impulses of SWELL and RESPONSE (`impbank.c`); not started in an offline render | low |

Playback starts as soon as the first chunk is decoded; the rest streams in.

## Data flow of one audio block

### Impulse effects: audio thread and background thread

Each of the four effect slots has an `ImpPort` (`impport.h`) of three atomics:

- `want` (audio -> background): type, sound and length packed into one number,
  written on every block, also at rest, so the impulse is ready before the push.
- `ready` (background -> audio): a finished `ImpItem` (the impulse's spectra).
- `done` (audio -> background): an item the audio no longer plays, to be freed.

Each pointer has one owner at a time. The audio thread takes a new item and
cross-fades to it (`conv_run` with `next`), or swaps at once when the slot is
at rest. It never wakes the background thread (that takes a lock): the thread
looks by itself, every 20 ms while a slot wants something, else every 200 ms.
A SWELL, whose length follows the tempo, is made at most every 250 ms per slot.
The name of the user's chosen file reaches the thread under a mutex which the
audio thread never takes; the audio thread knows only a number for it
(`fxparam_sound_key()`). In the offline test mode there is no thread: the render calls
`impbank_render()` before each block, so a script gives the same bytes again.

`fx_one_impulse()` (`fx.c`, called before the two `fx_process()` of a deck)
lets only the newest impulse effect of a deck sound.

## Data flow of one audio block

### WiFi control and beat sync

The network worker owns UDP receive for control, beat timing, artwork fragments
and library metadata. Audio is never transported over WiFi: every instance
renders locally to its selected output. This keeps the audio callback
independent of network timing and removes the former 250 ms PCM jitter path.

In three-device mode (host + two controllers), each controller has an
independent library view (`ClientLib` in `link_cache.inc`).  The host builds
a `RemoteLibEntry` snapshot per controller using `library_scan_remote()` in
`library.c` — a lightweight folder scan that does not touch `g_lib`.  When a
controller navigates to a folder or switches tabs, only its own snapshot is
rebuilt; the host's browser and the other controller are unaffected.  The grid
editor is similarly scoped: `g_ed.remote` prevents the host from rendering an
editor opened by a controller, and `grid_owner` limits state packets to the
requesting controller.

A one-deck client has a copy of the track it LOADed on the host
(`remote_copy.c`, over TCP) for its own headphones. The host stays the only
master. The copy is asked for when the host's state shows the new track, so a
LOAD the host refuses changes nothing. `deck_follow()` then plays it from that
state alone: the host's speed carries it, small position errors are steered
away with at most 2 % of speed, and larger ones are a jump. Do not repeat button
presses on the copy; they would run twice. A position from a packet that was
held up counts only when the deck stands still or the step is larger than the
delay explains. The grid editor on the copy sends its edits to the host
(`LINK_CMD_EDIT_*`), which owns the file. `test/follow.c` checks the following
on a simulated clock, `test/client_deck.c` the whole client next to a real host.

```
engine_render (64-frame sub-blocks)
  for each deck:
    deck_render      read PCM at the deck's rate (key lock: WSOLA), loops, jumps
    eq_run           3-band isolator; switched out (bit-exact bypass) while flat
    fx_process       stick FX up / down
    hpf_run          HPF lock / filter knob
    PFL tap          headphone cue
    channel fader, crossfader curve
  soft clip, master headroom
  engine_arrange     stereo / split cue / 4 channels / two devices
```

The UI reads deck positions through a seqlock (`ui_seq`) so the waveforms
never tear, and sends commands by writing deck fields that the audio
thread picks up at the next sub-block.

## Screen layout (any resolution)

- `screen_pick(w, h)` in `main.c` turns the physical screen (or desktop
  window) into the logical layout size `SCREEN_W` x `SCREEN_H`:
  - 720x720 stays 720x720, drawn 1:1.
  - Shorter than 600 lines: drawn at 600 lines and scaled down
    (640x480 -> 800x600).
  - Shorter than 400 lines: drawn at 480 lines with the *compact* deck
    rows (`g_compact`: `HDR_H` 56 instead of 74, `MIX_H` 92 instead of 116)
    (480x320 -> 720x480).
  - Taller than 900 lines: drawn at 720 lines and scaled up
    (1920x1080 -> 1280x720).
  - The width always follows the screen's shape (at least 640, at most 1920).
  - Settings > Layout > Text size (`g_set.text_size`) draws fewer lines
    and scales them up, for sharp screens: LARGE halfway to 600 lines,
    LARGEST at 600 (1024x768 -> 912x684 / 800x600). Screens already at
    600 lines or fewer keep their size. A change applies at once
    (`g_ui.relayout`, `text_size_apply()`: the same steps as a desktop
    window resize).
- `SCREEN_W` / `SCREEN_H` are variables (`g_sw`, `g_sh`). Every position
  in `ui.c` is either from the left/top edge, or written as
  `SCREEN_W - n` / `SCREEN_H - n`, where `n` is chosen so the result is the
  original number at 720.
- The deck screen is a stack of rows. The waveforms get the spare height:
  `WAVE_H = (SCREEN_H - 420) / 2` (150 at 720), computed from `HDR_H`,
  `MIX_H` and the hint lines (46 px, Settings > Layout can hide them). The grid editor's
  waveform gets `270 + (SCREEN_H - 720)`.
- Overview strips are `OVW = SCREEN_W - 16` wide. Waveform ring textures
  grow to 4096 columns when the screen is wider than about 1020.

**Adding something to the screen:** anchor it to the nearest edge, use
`SCREEN_W` / `SCREEN_H` / `WAVE_H` instead of fixed numbers, then run the
screenshot test at 720x720 (must be identical) and at 640x480 and
1280x720 (must look right).

## The platform layer (`src/plat.c`)

| Function | Linux | Windows | macOS |
|--|--|--|--|
| `plat_desktop()` | 0 under the PortMaster launcher (it sets `OD2_DATA`), else 1 | 1 | 1 |
| `plat_data_dir()` | `~/.local/share/decks4all` | `%APPDATA%\decks4all` | `~/Library/Application Support/decks4all` |
| `plat_music_dir()` | `~/Music` | `%USERPROFILE%\Music` | `~/Music` |
| `plat_replace_file()` | `rename()` | `MoveFileEx(REPLACE_EXISTING)` | `rename()` |
| `plat_lower_thread()` | SDL low priority + `setpriority` | SDL low priority | SDL low priority |
| MIDI | ALSA raw MIDI files `/dev/snd/midiC*D*` | WinMM `midiIn*`, callback -> byte queue | CoreMIDI, all sources -> one input port -> byte queue |
| `plat_fn_open()`, `plat_fn_poll()` | evdev devices that report `KEY_FN` (`/dev/input/event*`, not grabbed) | none | none |

The FN key of handhelds such as the R36 Ultra is `KEY_FN` on an input
device of its own, which SDL does not pass on, so it is read here and
drives the FN layer in `main.c` (TAB on a keyboard does the same).

The MIDI backends only deliver raw bytes (`plat_midi_read`). Parsing
(running status, sysex, real-time bytes), MIDI learn and actions are in
`mapping.c`. Build with `-DOD2_NO_MIDI` to leave MIDI out entirely.

**Porting to a new system:** implement the folder helpers and the four
`plat_midi_*` functions (or use the no-MIDI stubs), add a build target to
the Makefile, and check `now_seconds()` in `main.c` (it uses
`clock_gettime`, or the SDL performance counter on Windows).

Desktop mode (`g_desktop` in `main.c`) adds a resizable window (F11
fullscreen), the mouse cursor, standard gamepads by position through
`SDL_GameController`, a music folder from the command line or dropped
on the window (`music_dir.txt` in the data folder), and the log in the
data folder. Handheld mode is unchanged by all of this.

## How to add things

**A new pad / MIDI function (action)**
1. Add an `ACT_...` id in `od2.h`: per-deck actions after their deck's
   group, continuous (knob/fader) ones in the continuous block.
2. Add its row to the `ACT[]` table in `mapping.c` (key for
   `mapping.conf`, display name, deck, continuous flag).
3. Handle it in `action_down()` / `action_up()` or `action_value()`.
4. Do **not** give it a default button.
5. Give it a short hint name in `HINT_DECK` (deck functions) or `HINT_GLOB`
   (others) in `ui.c`, so the hint bar can show it when it is mapped.

**The hint bar** (`draw_hints()` in `ui.c`): the deck screen's lines are built
from `g_pad_map` by `deck_hints()`; the other screens use templates in which
`@Y`, `@L1`, `@SEL`, `@START`, `@DPAD`, ... become gamepad button names or
keyboard keys (`KB_KEY[]`, keep it in step with the keys in `main.c`), and
`[ ... ]` is shown on a gamepad only. `g_ui.kb_hints` follows the last input
device.

**A new setting**
1. Put a `SET_...` name in the enum in `od2.h` where the row should appear
   (rows are named, never numbered: nothing else moves).
2. In `settings.c`: its label in `NAMES[]`, its value text in
   `settings_value()`, LEFT / RIGHT in `settings_change()`, a load and a save
   key, and its default at the end of `g_set` (with a field at the end of
   `Settings` in `od2.h`).
3. Anything the engine or the UI must pick up: `apply()`.
4. The settings list scrolls, so any number of rows fits any screen.

**Skins, palettes, waveform colours** (`ui.c`): a *skin* is a drawing style
(`STYLE_FLAT` REGULAR, `STYLE_BEVEL` DESKTOP 95, `STYLE_GLOSS` FRUTIGER AERO);
a *palette* is a `Skin` entry (17 colours + its style) in `PAL[]`;
`SKIN_PAL[skin]` lists a skin's palettes in Settings order. The first nine
`PAL[]` entries are 1.1's nine skins in their old order, so a 1.1
`skin = n` maps straight on (`ui_legacy_skin`). Waveform colour sets
(`WAVES[]`, 0 = the palette's own) replace the palette's three bands;
`wave_fit()` keeps them readable on light or dark backgrounds.
- A new palette: add it to the end of `PAL[]` and `PAL_NAMES[]`, bump `NPAL`,
  put its index in a `SKIN_PAL` row. Only colours: layout stays shared.
- A new waveform set: add it to `WAVES[]` and bump `NWAVESETS` in `od2.h`.
- Settings keys: `look_skin`, `look_palette`, `wave_colors` (plus `skin`,
  1.1's number, kept for going back to 1.1).

**A background (FRUTIGER AERO)** (`ui.c`, "backgrounds" section): a
`BACKDROP_` name in `od2.h`, its label in `BACKDROP_NAMES` (`settings.c`), a
`scene_*()` drawn with the helpers there (`fan`, `ball`, `blob`, `ribbon`,
and the "Aero kit": `radial`, `glow`, `sun`, `flare`, `sparkle`,
`aero_bubble`, `cloud`, `hill`, `fish`, `dolphin`, `coral`) and a case in
`backdrop_paint()`. Scenes are painted once into a texture and copied each
frame, so detail costs nothing per frame; keep them still (a moving scene
stops the idle frame drop). A busy scene (`>= BACKDROP_BEACH`) turns on the
text halo (`g_halo`, set in `backdrop()`): four offset copies of each string
in the palette's background colour, in the same text batch.

**Stems** (`stems.c`, `track.c` `load_stems()`, `engine.c` stem readers): a
new stem name is a synonym in `stems.c`'s tables; the engine sums the stems
through a small per-deck cache of mixed frames (`StemMix`), so a change to
how stems are mixed must keep `stem_frame()` the only place that mixes.

**Stick gestures** (`select_gestures()` in `main.c`) run when SELECT goes down
on the deck screen; the backspin itself is in `deck_render()` (`spin_req` /
`spin`), using the reverse-capable resampling path.

**A new stick FX:** add it to `fx.c` (keep it allocation-free and cheap),
give it a number and a name in `fxparam.h` / `fxparam.c`, and there its own
rows, their defaults and its description.

**A credit:** add lines to `CREDITS[]` in `ui.c` and the library to
`THIRD_PARTY.md`.

## Files the app writes

In the data folder (`OD2_DATA`, the port's `data/` on handhelds, the
per-user folder on desktops):

| File | Content |
|--|--|
| `settings.conf` | `key=value` settings; per stick effect `fxp_<effect>_curve`, `_max` and `_1` .. `_4` (its own rows), and `fxp_object_file` (the name of RESPONSE's WAV file, empty if there is none) and `fxp_object_dir` (its folder, empty for `impulses/`) |
| `impulses/` | WAV files for RESPONSE, only read. Made if missing, unless `fxp_object_dir` names another folder, and filled that one time from `impulses/` beside the program (`assets/impulses` in the source; in the PortMaster, Linux, Windows and Mac packages) |
| `mapping.conf` | `pad plain|select|start BUTTON ACTION`, `fn BUTTON ACTION` (the FN layer: a line of its own, so versions before it skip it) and `midi note|cc CHANNEL NUMBER ACTION` lines |
| `cache/*.od2` | analysis per track (BPM, grid, waveform bands), keyed by path + size + mtime |
| `cache/*.grid` | hand-edited beat grids |
| `cache/*.stemoff` | stems' offset against their track (seconds), the match, the track's hash |
| `music_dir.txt` | the folder browsed last (all versions) |
| `log.txt` | desktop log (handheld: the launcher writes `log.txt` in the port folder) |

All saves write a temporary file and then replace the old one, so a crash
or power loss never leaves a half-written file.

## Testing

### Offline test mode
No audio or video hardware needed; runs faster than real time.

    OD2_TEST=1 SDL_VIDEODRIVER=dummy OD2_MUSIC=~/Music OD2_DATA=/tmp/od2 \
    OD2_LOAD_A=a.mp3 OD2_LOAD_B=b.mp3 OD2_SECONDS=20 \
    OD2_SCRIPT="0:A.play,0:B.play,1:B.sync,5:A.eqlow=0,10:shot=/tmp/s.png" \
    OD2_WAV=/tmp/out.wav ./build/decks4all.host

`OD2_SCRIPT` is `time:command,...`. Deck commands start with `A.` or `B.`
(`play`, `cue`, `sync`, `seek=`, `tempo=`, `vol=`, `filter=`, `loop`,
`loopx=`, `jump=`, `keylock`, `range=`, `zoom=`, `eqhi=` / `eqmid=` /
`eqlow=`, `killhi` / `killmid` / `killlow`, `jog=`). Others: `xfade=`,
`xcurve=`, `skin=` (1.1 numbers), `look=`, `pal=`, `wave=`, `shot=FILE.png`, `browser=1`, `settings=1`,
`setsel=N`, `subsel=N`, `press=BUTTON`, `release=BUTTON`, `midi=B0_14_7F`,
`outmode=`, `pflA=1`, `pflB=1`, `hpauto=0/1`, `kbhints=0/1`, `select=1` (hold SELECT), `start=1` (show the START layer), `fn=1` (hold FN), `eqstate` (log the EQ kills), `bpmrange=K` (0 AUTO, K = 50+10K .. 2x), `waitlib` (wait for analysis), `stickAx=` / `stickAy=` / `stickBx=` / `stickBy=` (fake stick positions, -1..1), `fxstate`, `map=LBBAA` (layer L: 0 plain, 1 SELECT, 2 START, 3 FN; button BB, action AA, e.g. `map=312`), `cuemix=`, `cuelvl=`, `mono`, `pq`,
`fxAu` / `fxAd` / `fxBu` / `fxBd`, `hpfA` / `hpfB`, `editor=N`, `edseek=`,
`edshift=`, `edbpm=`, `edbeat`, `edzoom=`, `edlog`, `edclose`, `state`, `mixstate` (mixer mode, its selections, faders and EQ),
`vols`, `bench=FRAMES`. See `run_cmd()` in `main.c`.

`OD2_RES=WxH` picks the screen size in test mode (default 720x720).
The log ends with `test: N playing blocks, 0 silent (dropouts)`.

### Stick effects
`make fxparam-test`, `fx-test`, `convolve-test`, `impulse-test` and
`impbank-test` are unit tests; `test/stick_curve.sh`, `test/impulse_render.sh`,
`test/fx_page.sh` and `test/impulse_dir.sh` run the host build. All are part of `make checks`.
`make convolve-bench` (`convolve-bench-arm` for the handheld) builds a program
that times the convolution: `convolve_bench convolvers frames seconds`.

`fx-test` compares the untouched settings bit for bit with the effect code of
1.6.3 (`test/fx_reference.inc`). Test commands: `fxp_<effect>_<what>=N` (`what`
is `curve`, `max`, `1` to `4`, e.g. `fxp_echo_max=80`; RESPONSE is `object`),
`fxp_object_file=NAME` (choose RESPONSE's file), `fxsound` (log its Sound row,
sound key and help line), `midifxA=N` (deck A's MIDI FX knob), `rawdz=V` (logs
the dead zone's result for a raw stick value V), `cbload` (log the average and
highest audio callback load since the last `cbload`).

### Screenshot regression (do this before every release)
Take the same screenshots with the previous release and your build at
720x720 and compare the pixels (RGB, not alpha); every screen must be
identical unless you meant to change it. Then look at 640x480 and
1280x720.

### Performance
- `bench=300` in a test script draws 300 frames and logs ms per frame (put a
  `shot=` before it: that creates the offscreen renderer).
- `make drawcount` builds a host binary that also logs, after a `bench=`,
  draw calls and **overdraw** per frame (screens of pixels painted: 1.0 =
  every pixel once). The handheld's GPU pays per pixel, so this is the number
  to keep low (Dec 2026: deck screen ~1.2-1.4, browser / settings ~1.3).
- Audio cost: render a long script with `OD2_WAV=` and time it
  (`/usr/bin/time -p`); macOS `sample <pid>` or `perf` show where it goes.
  Compare the WAV byte for byte with the build before: an optimisation must
  not change one sample.
- `OD2_WAIT_ANALYSIS=1` waits for both decks' analysis before the script,
  for screenshots of finished decks.
- On the device, `log.txt` prints a status line every 15 s with the audio
  callback load (`dsp`), frame rate and CPU ms per frame.
- `valgrind --tool=callgrind` on the host build is a good guide to where
  instructions go; MP3 decoding dominates loading, `engine_render`
  playback.

## Other useful environment variables

| Variable | Effect |
|--|--|
| `OD2_MUSIC`, `OD2_DATA` | music and data folders (handheld: set by the launcher) |
| `OD2_DESKTOP=0/1` | force handheld or desktop behaviour |
| `OD2_RES=WxH` | screen / window size |
| `OD2_FULLSCREEN=0/1` | fullscreen (handheld default 1, desktop 0) |
| `OD2_FPS` | frame rate cap (normally from Settings) |
| `OD2_RATE`, `OD2_BLOCK` | audio sample rate and block size |
| `OD2_MIDI_DEV` | MIDI device: a path on Linux, part of the name on Windows/macOS |
| `OD2_BTN_*`, `OD2_AXIS_*`, `OD2_INVERT_*` | raw joystick layout (set by the PortMaster launcher) |
| `OD2_DEADZONE` | stick dead zone as a fraction, 0.05 to 0.30 (default 0.14); the Settings > CONTROLS row is used once it was changed |
| `OD2_PAD_DEBUG=1` | shows raw button numbers on screen |
| `OD2_LOG_STDERR=1` | desktop: log to the terminal instead of `log.txt` |
| `OD2_DEBUG_TEMPO=1` | prints the tempo decisions (octave check) for each analysed track |
| `OD2_DUMP_ONSET=FILE` | writes the onset curves of the analysed track (research tool) |

## Tempo detection, in short
`analyzer_finish()` in `analysis.c`: onset curves at 100 Hz (kick band +
high band) -> autocorrelation peaks between 60 and 260 BPM, plus their
doubles and halves -> each refined to the tempo whose beats fold sharpest
over the whole track -> candidates an octave apart form a family, and the
sharpest family wins (this rejects the 2/3 and 4/3 tempos that off-beat hats
create) -> start in 88-176 BPM and double while the off-beat holds the same
kick (kick-band onsets on the half beat >= 70 % of the beat and >= 1.2x
sharper kick fold at the double; to go above 233 the half beat must also
carry >= 30 % of the beat's kick-band energy, so an off-beat bass note is
not taken for a kick). It was tuned on house, tech house, techno,
psytrance, hardstyle, hardcore and frenchcore up to 245, drum & bass, dubstep
and hip-hop. With **Settings > BPM range** set
(`g_bpm_lo` > 0), step 3 instead puts the tempo into `lo .. 2*lo`. The cache
file's version word carries that `lo`, so results for another range count as
not analysed. A change here must keep house results identical; bump
`CACHE_VER` in `track.c` so caches are rebuilt.
