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
| `src/plat.c`, `src/plat.h` | everything per operating system: folders, safe file replace, thread priority, desktop/handheld mode, MIDI backends |
| `src/engine.c` | the audio engine: SDL audio callback, decks, sync PLL, quantized play, key lock (WSOLA, NEON on ARM), 3-band EQ, filters, crossfader, headphone cue, output routing |
| `src/fx.c` | the stick FX (filters, echo, roll, reverb, gate, crush, flanger, noise) |
| `src/track.c` | decoding (dr_mp3 / dr_flac / dr_wav) on a loader thread, chunked PCM storage, analysis cache files, grid override files |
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
| second audio device (TWO DEVICES mode) | plays the headphone cue from a lock-free ring | SDL audio |
| `od2-loader` (one per load) | decodes a track into chunks, publishes `frames_ready`, analyses if not cached | low (+ nice 8 on Linux) |
| `od2-library` | analyses library tracks that have no cache yet; pauses while a deck loads | low (+ nice 15 on Linux) |

Playback starts as soon as the first chunk is decoded; the rest streams in.

## Data flow of one audio block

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
  - Taller than 900 lines: drawn at 720 lines and scaled up
    (1920x1080 -> 1280x720).
  - The width always follows the screen's shape (at least 640, at most 1920).
- `SCREEN_W` / `SCREEN_H` are variables (`g_sw`, `g_sh`). Every position
  in `ui.c` is either from the left/top edge, or written as
  `SCREEN_W - n` / `SCREEN_H - n`, where `n` is chosen so the result is the
  original number at 720.
- The deck screen is a stack of rows. The waveforms get the spare height:
  `WAVE_H = (SCREEN_H - 420) / 2` (150 at 720). The grid editor's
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
1. Bump `NSETTINGS` in `od2.h` (sub-page rows `SET_MAPPING`, `SET_AUDIO`,
   `SET_CREDITS` stay last, or move them along).
2. Add the name to `NAMES[]`, its value text to `settings_value()`, the
   change to `settings_change()` and load/save keys in `settings.c`.
3. The settings list scrolls, so any number of rows fits any screen.

**A new skin:** add a `Skin` (17 colours) to `SKINS[]` and its name to
`SKIN_NAMES[]` in `ui.c`, and bump `NSKINS` in `od2.h`. Only colours: layout
stays shared.

**Stick gestures** (`select_gestures()` in `main.c`) run when SELECT goes down
on the deck screen; the backspin itself is in `deck_render()` (`spin_req` /
`spin`), using the reverse-capable resampling path.

**A new stick FX:** add it to `fx.c` (keep it allocation-free and cheap),
and to the FX name list used by the settings rows.

**A credit:** add lines to `CREDITS[]` in `ui.c` and the library to
`THIRD_PARTY.md`.

## Files the app writes

In the data folder (`OD2_DATA`, the port's `data/` on handhelds, the
per-user folder on desktops):

| File | Content |
|--|--|
| `settings.conf` | `key=value` settings |
| `mapping.conf` | `pad plain|select BUTTON ACTION` and `midi note|cc CHANNEL NUMBER ACTION` lines |
| `cache/*.od2` | analysis per track (BPM, grid, waveform bands), keyed by path + size + mtime |
| `cache/*.grid` | hand-edited beat grids |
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
`xcurve=`, `skin=`, `shot=FILE.png`, `browser=1`, `settings=1`,
`setsel=N`, `subsel=N`, `press=BUTTON`, `release=BUTTON`, `midi=B0_14_7F`,
`outmode=`, `pflA=1`, `pflB=1`, `hpauto=0/1`, `kbhints=0/1`, `select=1` (hold SELECT), `bpmrange=K` (0 AUTO, K = 50+10K .. 2x), `waitlib` (wait for analysis), `stickAx=` / `stickAy=` / `stickBx=` / `stickBy=` (fake stick positions, -1..1), `fxstate`, `map=LBBAA` (layer L, button BB, action AA, e.g. `map=312`), `cuemix=`, `cuelvl=`, `mono`, `pq`,
`fxAu` / `fxAd` / `fxBu` / `fxBd`, `hpfA` / `hpfB`, `editor=N`, `edseek=`,
`edshift=`, `edbpm=`, `edbeat`, `edzoom=`, `edlog`, `edclose`, `state`,
`vols`, `bench=FRAMES`. See `run_cmd()` in `main.c`.

`OD2_RES=WxH` picks the screen size in test mode (default 720x720).
The log ends with `test: N playing blocks, 0 silent (dropouts)`.

### Screenshot regression (do this before every release)
Take the same screenshots with the previous release and your build at
720x720 and compare the pixels (RGB, not alpha); every screen must be
identical unless you meant to change it. Then look at 640x480 and
1280x720.

### Performance
- `bench=300` in a test script draws 300 frames and logs ms per frame.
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
| `OD2_BTN_*`, `OD2_AXIS_*`, `OD2_INVERT_*`, `OD2_DEADZONE` | raw joystick layout (set by the PortMaster launcher) |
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
sharper kick fold at the double). It was tuned on house, tech house, techno,
psytrance, hardstyle, hardcore and frenchcore up to 245, drum & bass, dubstep
and hip-hop. With **Settings > BPM range** set
(`g_bpm_lo` > 0), step 3 instead puts the tempo into `lo .. 2*lo`. The cache
file's version word carries that `lo`, so results for another range count as
not analysed. A change here must keep house results identical; bump
`CACHE_VER` in `track.c` so caches are rebuilt.
