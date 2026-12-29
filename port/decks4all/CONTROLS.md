# decks4all — 1.6.3

One or two decks with WiFi control/library sync. Runs on PortMaster handhelds
and on Windows, macOS and Linux computers (see *On a computer*).

When browsing a shared host library from Deck A or Deck B, highlight a track
and press L2 to open its grid editor. Edits, BPM, first beat, and hot cues are
saved on the host. The handheld receives a temporary waveform preview. The
left stick scrubs, the right stick fine scrubs, A sets the downbeat, and Start
toggles preview on the host. Press B to close the editor. Hold Start with a
hot cue button to set it. Holding the hot cue button for 650 ms deletes it.

By Kim Schultz · @kimschultz.jpg · kimschultz.com.br

## Single Deck

Open BROWSE with START, then press R2 for Settings. Open Layout, choose
Single Deck and return with B. Switching unloads the second deck. Stop it
first. Use Y to load your local track. B selects a silent reference track after analysis. Press START to
switch between the player and browser.

| On the player | Action |
|---|---|
| A / B | Play or pause / cue |
| X / Y | Master Tempo (key lock) / open or close mixer |
| L3 / R3 | Headphone cue (PFL) / sync |
| SELECT + R3 | Reset tempo |
| Left stick left / right | Jog |
| Left stick up / down | FX 1 / FX 2. Push first, then tap SELECT to lock or unlock that slot. |
| Right stick left / right | Decrease / increase tempo |
| Right stick up / down | Raise / lower channel level |
| SELECT + Y | Auto beat loop, press again to exit |
| L2 / R2 | Halve / double the loop |
| SELECT + X | Reloop or exit |
| L1 / R1 | Beat jump back / forward |
| SELECT + L1 / R1 | Halve / double jump size |
| D-pad left / right | Move crossfader |
| D-pad up / down | Zoom waveform |
| SELECT + up / down | Toggle quantize / center crossfader |
| SELECT + left / right | Crossfader fully A / B |
| Hold START + D-pad LEFT / UP / DOWN / RIGHT | Hot cues 1 / 2 / 3 / 4 |
| Hold START + Y / X / B / A | Hot cues 5 / 6 / 7 / 8 |
| START + L1 | Switch A–D / E–H banks |
| SELECT + B | Open or close mixer |
| D-pad in mixer | Left/right select a fader, up/down adjust it |
| START + R1 | Switch the beat master between players |
| START + L2 / R2 | Manual loop in / out |
| START + L3 / R3 | Slip / vinyl jog |
| PERFORM 2/2 | Key shift ±1 semitone, reset, reverse, slip reverse and quantize grid |

For a physical MIDI jog wheel, open Button & MIDI mapping. Choose a jog
wheel row, press X, and turn the wheel. Use 1/127 for two’s complement
relative CC or 65/63 for a wheel centered at 64. Use the Deck A row for
the local player in Single Deck, including on the Deck B handheld.
A wheel nudges during playback and scrubs while paused or in Vinyl mode.

Both titles and covers share the upper left. A stays left, B stays right,
and the filled letter indicates the local player. The key appears below each
title, before the artist. Tap the follower’s header to give it beat master
control. The four equal buttons are MT, SYNC, PFL and BROWSE. Album art comes from
embedded JPEG or PNG pictures (MP3 ID3, FLAC, WAV/AIFF ID3 or M4A covr), a same-name
image such as Track.jpg, or a folder cover such as cover.jpg or folder.png.
The record icon marks a missing cover. Paired players share artist names
and 48 × 48 thumbnails with the waveform on your private LAN.

PERFORM has two pages in Single Deck. The second page provides key shift from
-12 to +12 semitones, reverse toggle, momentary slip reverse, jump-size controls
and the cue/loop quantize grid. Key shift is carried in the paired guide.

The upper strip shows the other player at the same time scale. The center
line marks both playheads. In standalone mode B starts a looping visual
reference from its analyzed cue. It makes no sound and uses no second decoder.
In multiplayer, the remote peaks and track title replace this reference.

Hot cues A–H, their loops and ten memory points are saved in the analysis
cache. Store an empty hot cue to set it and trigger it again to play. A memory
call pauses and sets the cue. Slip resumes the underlying beat after a held
hot cue, loop, scratch or reverse. Vinyl changes the jog stick from pitch bend
to scratch. Reverse, delete last hot cue and delete memory are assignable
in Button & MIDI mapping. PERFORM exposes the main controls on touchscreens.

 Single and multiplayer use the same profile.
In Button & MIDI mapping, LEFT and RIGHT switch profiles. The original
double-deck file stays in mapping.conf. Single uses mapping-single.conf.
Local transport is mapped to Deck A even on network player B.

## Split Deck audio routing

On the computer or device playing the audio, open Settings → Audio routing.
Use a double-deck layout for independent A and B playback.

- **SPLIT DECK / 4 OUT** uses one interface. Select it, then change either
  stereo pair to swap A and B between outputs 1–2 and 3–4.
- **SPLIT DECK / 2 DEVICES** uses separate stereo outputs. Choose a different
  named output for each deck. Both devices must open before sound starts.

Set up before playing. Opening devices interrupts audio. Two independent
devices can have different latency. For closely matched timing, use one
four-output interface. Each deck keeps trim, EQ, FX and channel volume.
Manual master gain and limiting remain active. The internal crossfader,
automatic master leveling, mono sum and headphone mix are bypassed.

The Grid Editor header shows which paused deck carries preview and metronome.
If both decks are idle, a new preview defaults to B. If both are busy, preview
pauses. Free a deck and tap START to resume. Check the external mixer before
previewing because audio goes directly to that pair regardless of deck volume.

## Two handhelds

1. Use the same alpha 2 build on both units. Join the same trusted private LAN and select Single Deck Multiplayer
   on both. In Settings → Sync over WiFi choose A on one, B on the other.
2. Match session, mixer sharing and audio routing. Choose CONNECT on both.
   The status should show the peer IP. UDP broadcast and ports 46820 and
   46821 must be available. Session numbers separate groups but provide
   no authentication. Disconnect before changing options.
3. Load separate tracks and wait for analysis. The first playing deck leads.
   A wins a simultaneous start. The follower locks BPM and beat phase within
   its pitch range. Use START + R1, the other track header or the Beat master
   row to transfer control. Pausing or changing tracks on the master passes
   control to the other playing deck. Turn SYNC off to adjust follower tempo. Transport and headphone cue stay local.
   Both Players shares both channels. Own Channel shares crossfader and
   master while each player adjusts their own channel. A Controls Mix
   gives A control of both channels.
4. Local Outputs is the default. Combine the two physical outputs externally.
   Mix on A (experimental) sends B's post-fader stereo PCM unencrypted to A.
   Use only A for the master feed. B keeps a local monitor. Use the same
   sample rate on both devices. The host adds a 250 ms buffer and B repeats packets once for loss recovery. Expect
   possible gaps on packet loss and a transition when connecting or dropping
   a peer. Switching beat master keeps audio output on A. Check Audio gaps / drops on A for remote starvation and queue overflow.
   Counters reset when you reconnect. Monitor your audio on A during this test.

## WiFi hotspot (no router)

Two handhelds can connect directly without a router. One device creates a
WiFi hotspot and the other joins it. decks4all's UDP broadcast discovery
works automatically on the hotspot subnet.

**On the HOST device** (the one with the music):

Option A — automatic: add `D4A_HOTSPOT=1` to `pad.conf`. The launcher
creates the hotspot before starting decks4all and tears it down on exit.

Option B — manual: run the script from a terminal or SSH session:
```
./d4a-hotspot.sh start
```

The default network name is `Decks4All` with password `djset2026`.
Customise with `D4A_HOTSPOT_SSID` and `D4A_HOTSPOT_PASS` in `pad.conf`.

**On the OTHER device**: connect to the `Decks4All` WiFi network in your
system settings, then start decks4all normally and select the matching role.

**Requirements**: the host device needs `nmcli` (NetworkManager, used by
ROCKNIX and ArkOS) or `connmanctl`. Not all WiFi chipsets support AP mode;
if `d4a-hotspot.sh start` fails, your adapter may not support it.

To stop the hotspot manually:
```
./d4a-hotspot.sh stop
```

## DVS, XML and external beats

* In Settings → DVS decoder, select the stereo input, timecode format,
  deck and relative or absolute mode. Select START to enable capture.
  Use a line-level stereo signal from a compatible preamp or player.
  On a Zoom U-24 use inputs 1 and 2 and disable input monitoring.
  Relative mode tracks speed and direction. Absolute also follows the needle.
  Stop decoding to return to internal control. Capture is off at launch.
* Put a rekordbox collection XML export in a browsable folder and open the
  XML as a folder. The app reads available audio files and TrackID playlists,
  the first constant grid and hot and memory cues or loops. Local edits win.
  Mount network music through your OS first. If absolute locations differ,
  preserve paths below Music next to the XML or place tracks beside the XML.
  Use unique filenames for that fallback. Nested playlists are listed flat.
  Private databases, cloud services and live rekordbox sharing are unsupported.
* To listen for external beat broadcasts select Single Deck, then Sync over
  WiFi → Beat source → DJ LINK IN and the player's number (1–6). Connect and
  play an analyzed track on that unit. UDP 50001 must reach this device.
  This mode receives timing only. Select DECKS4ALL again for multiplayer.

## Double screen

Choose Double Deck first, then Layout → Double screen. Single A + Single B
uses the same engine and audio device for both windows. Use SYNC on the
following player after loading. Double + Browser / Grid keeps the decks on
A while B shows the browser or L2 grid editor. START changes input focus
between player and browser. Mixer on screens selects both, A, B or neither.
The grid editor occupies the entire second view while editing. Dual windows
use double-deck gamepad mappings. Handheld support requires two SDL displays.

## Double Deck reference

## Screens
Made for 720x720 (R36 Ultra, RGB30 and alike) -- there it looks exactly as
designed. Other screens get the same layout fitted to them: every row
stretches to the screen's width and the waveforms take the spare height.
Short screens (640x480, 854x480...) are drawn at 600 lines and scaled down a
little; very short ones (480x320 and alike) at 480 lines with slimmer deck
headers, so the text stays sharp; big ones (1080p and up) at 720 lines and
scaled up. The size used is
in `log.txt` (`screen:` line). Text too small on a sharp screen? Settings >
Layout > Text size makes it bigger.

## Getting started
Opens on BROWSE, in the folder you browsed last (at first: the music
folder). D-pad picks a track, **Y** loads it to deck A, **B** to deck B.
**START** closes / reopens the browser.

**Folders:** the browser shows the folder you are in: **UP A FOLDER** first,
then its folders, then its tracks. **D-pad RIGHT** (or Y / B on a folder)
opens a folder, **D-pad LEFT** goes up one. You can go anywhere on the
storage: another SD card, a USB stick, other folders (on Windows, up to
the list of drives).

**Damaged tracks** are shown on a red row marked **DAMAGED**: files that
will not open, or that hold frames the decoder could not read (they play
with clicks or gaps). Tracks analysed before this check are checked once
in the background. MP3s are only marked when they will not open.

**Analysis:** new tracks in the folder you are in are analysed (BPM, beat
grid, key, loudness) in the background once — ~10 s each — then cached.
Tempos from 60 to 260 BPM are found (house and techno through hardstyle,
hardcore and frenchcore), whole numbers first. If a folder holds tempos you
know, set **Settings > BPM range for this folder** (e.g. 90 - 180 for D&B,
130 - 260 for hardcore): every track in it — and in its sub-folders — then
lands inside that range. The folder is re-analysed as soon as you leave
Settings. A single track at the wrong octave is fixed in the grid editor
with SELECT + L2 / R2 (÷2 / ×2).

**Sorting:** SELECT + UP / DOWN in BROWSE: file name, title, artist, BPM
(low-high / high-low), key (Camelot), length, not played first. Playlists
and PREPARE keep your order until you pick a sort.

## Browser tabs, favorites and playlists
Tabs: **FOLDERS**, **FAVORITES**, **PLAYLISTS**, **PREPARE** (the tracks you
line up for the set) and **HISTORY** (played this set, in order).

Hold **SELECT** in BROWSE for the second layer (the hints change while held):

| SELECT + | |
|---|---|
| L1 / R1 | previous / next tab |
| UP / DOWN | sort |
| LEFT / RIGHT | jump to the previous / next letter, BPM or key group |
| Y | favorite / unfavorite (folder or track) |
| L2 | add to PREPARE (a folder adds all its tracks) |
| B | add to a playlist (or a new one) |
| A | menu: every action for the highlighted row |
| X | remove from this list (playlist, PREPARE or FAVORITES) |
| R2 | export this list (JSON + rekordbox XML) |

Without SELECT: **L1 / R1** page up / down, **D-pad LEFT** goes up a folder
(back to FAVORITES from a favorite folder), **R2** Settings, **L2** grid editor.

**Playlists:** PLAYLISTS > **+ NEW PLAYLIST**, or SELECT + B on a track.
Names are typed on the on-screen keyboard: D-pad moves, **A** types,
**Y** space, **X** deletes, **START** done, **B** cancels. The menu on a
playlist renames, duplicates, moves it up / down, exports and deletes it
(it asks first; the music files are never touched). The PREPARE menu can
remove tracks once played. **MOVE** (menu on a track in a
playlist or PREPARE): UP / DOWN moves the track, L1 / R1 by 10, A drops it.
Lists are saved as M3U8 in `data/playlists/`, favorites in
`data/favorites.txt`.

**Columns:** on wide screens the browser is a table. Menu > COLUMNS turns
artist, BPM, key, length, album, genre, loudness, tags and file name on or
off (LEFT / RIGHT).

**Mouse and keyboard (desktop):** click selects, double-click loads (left
half of the screen to deck A, right half to deck B), right-click opens the
menu, the wheel scrolls, click a column header to sort. `/` or Ctrl+F
searches, `f` favorites, Delete removes, Page Up / Down, Ctrl+1..5 tabs,
Esc closes a dialog.

**Played this set:** a track that has been on the master for 30 s (deck
playing, fader and crossfader open) gets a green tick and its place in the
set (#1, #2, ...). The marks survive a restart; they are dropped when the
app starts more than 8 h after the last one (a new gig), or from Settings.

**Keys** are shown as Camelot and note name: `8A · A min`. A key tag
(Mixed In Key, rekordbox, Traktor) is shown first; Settings > Key shown can
show only the detected key.

## Pad
| | Deck A | Deck B |
|---|---|---|
| CUE | **Y** | **B** |
| PLAY / PAUSE | **X** | **A** |
| JOG (stick left/right) | left stick | right stick |
| STICK FX (up / down, springs back) | left stick | right stick |
| SYNC | L1 | R1 |
| LOOP on/off | L2 | R2 |
| BEAT JUMP +16 | L3 (click) | R3 |

Jog: while playing it bends the pitch to nudge; while paused it scrubs, and
pushed fully it fast-searches through the track.

Stick FX: pushing a stick up plays that deck's UP effect, down its DOWN
effect; the push depth is the amount. Defaults: up = HIGH-PASS, down =
LOW-PASS, and both filters go all the way to silence at full push. The stick's
real reach is learned, so a full push is always full effect.

Waveforms are drawn at each deck's tempo: with two synced decks the beat
lines match across the whole screen, not only under the playhead.

D-pad: ◀ ▶ crossfader (hold to slide) · ▲ ▼ waveform zoom.

The two lines at the bottom of the screen always show the current mapping:
remap a button and its hint changes too. On a computer they show keyboard
keys after you press a key, and gamepad buttons after you press a button.

## Hold SELECT
| | Deck A | Deck B |
|---|---|---|
| KEY LOCK | Y | B |
| HPF LOCK (600 Hz, on/off) | X | A |
| TEMPO (stick left/right) | left stick | right stick |
| VOLUME (stick up/down) | left stick | right stick |
| LOOP x2 / ÷2 | L1 / L2 | R1 / R2 |
| TEMPO to 0 | L3 | R3 |

SELECT + D-pad: ◀ ▶ crossfader hard A / B · ▼ centre · ▲ quantize.
**SELECT + START quits.**

## Hold START: hotcue layer
In every play mode, holding START replaces the lower performance controls with
eight colored hotcue buttons. The colors match the corresponding regions in the
full-track overview. A physical pad or mapped MIDI control lights its on-screen
button while held. The same START-layer assignments are used by the grid editor.

Stem controls remain available on their mapped MIDI actions or on any buttons
assigned through Settings > Button & MIDI mapping.

## Hold START: stems
| | Deck A | Deck B |
|---|---|---|
| VOCALS mute / back | Y | B |
| DRUMS mute / back | X | A |
| BASS mute / back | L1 | R1 |
| OTHER (instruments) mute / back | L2 | R2 |
| all stems back on | L3 | R3 |

START tapped alone still opens BROWSE (on release). While START is held the
performance buttons show the hotcue layer. Every function can go on the START layer
(Settings > Button & MIDI mapping), not only stems.

## Stems
A track with stems plays as the sum of its four parts -- vocals, drums,
bass, other -- each one muted or brought back on the fly. decks4all doesn't
split tracks itself (a handheld is far too slow for that): split them on a
computer with Demucs, Ultimate Vocal Remover, Logic, FL Studio and alike,
then put the stems next to the track, either way:

```
music/
  Track.mp3
  Track.stems/           a folder named after the track
    vocals.wav  drums.wav  bass.wav  other.wav
```
or files next to the track: `Track (Vocals).wav`, `Track - Drums.flac`,
`Track_bass.mp3` ... Names understood: vocals / vocal / vox / acapella,
drums / drum / percussion, bass, other / instrumental / inst / melody.
Two stems are enough (e.g. vocals + instrumental). WAV, FLAC or MP3.

- The browser hides the stem files and marks the track **STEMS**.
- Stems are lined up with the track by themselves (a split that starts a
  bit early or late is fine). Stems that don't match the track are not used
  (**STEMS DON'T MATCH** on the deck) and the track plays normally.
- On a stem deck the waveform shows four lanes (VOC, DRM, BAS, INS; a muted
  lane goes grey) and the mixer shows four stem faders where the EQ was. The
  EQ keeps working from MIDI or a mapped button.
- **Memory:** stems take four times a track's memory: about 42 MB per
  minute of music (a 7-minute track = ~300 MB, so two 7-minute stem tracks
  fit at once). decks4all keeps all
  decoded audio under 700 MB and leaves room for the system; if a track's
  stems don't fit it plays the normal track and the deck says
  **STEMS: NO MEMORY**. Settings > Stems shows what is in use.

## Stick + SELECT tricks
Push a deck's stick first, then press SELECT:

- **FX lock** -- stick up or down (an FX playing) + SELECT: that FX stays at
  that amount after you let go of the stick (the deck shows **UP LOCK** or
  **DN LOCK**). The two directions are independent: with the down FX locked
  the stick still plays the up FX, and the other way round -- you can lock
  both. To unlock one, push the stick that way again and press SELECT.
- **Backspin** -- stick at least 75 % left or right + SELECT: the deck spins
  backwards like a flicked record, slows down and stops (about 1.4 s); press
  PLAY to start it again.

After a trick that stick does nothing until it is back in the centre, so the
SELECT layer's tempo / volume don't move by accident.

## Hot cues
Each deck has 8 hot cues, saved with the track (they are back when you load
it again).

**Switch a deck's stick to HOT CUE mode:** push that deck's stick (any
direction) and press **START**. Do the same to go back to FX. The deck shows
a **HOT CUE** pill and the choice is remembered. In HOT CUE mode stick up /
down plays no FX; left / right is still the jog.

| | Y | X | B | A |
|---|---|---|---|---|
| stick **up** + | 1 | 2 | 3 | 4 |
| stick **down** + | 5 | 6 | 7 | 8 |

- **Tap** an empty cue: it is set at the playhead (on the beat with quantize on).
- **Tap** a set cue: the deck jumps there and plays. A playing deck with
  quantize on keeps its place in the beat.
- **Hold** the button 1 s: that cue is cleared.

The left stick works deck A's cues, the right stick deck B's -- all four
letter buttons belong to that deck while its stick is pushed. To place a cue
exactly: pause, scrub with the stick left / right, then stick up / down + a
letter. While a stick is pushed the hint bar shows which letter is which cue.

## Settings (from BROWSE, press R2)
A scrolling list: **Skin**, **Colours**, **Waveform colours** and **Background** (see below), frame rate (60 / 30),
HPF lock frequency (300–1500 Hz, default 600), master gain (manual, -12 to
+6 dB), key lock on new decks, pitch range (±6 / ±10 / ±16 / WIDE ±100 %),
quantize, DSP/FPS readout, default waveform zoom, crossfader curve, and the
four stick FX: **Deck A stick UP / DOWN, Deck B stick UP / DOWN**,
**Effect settings** (see Stick FX), **Stick dead zone**,
**Play button quantization**, **Gain & loudness** (a page of its own, see
below), **Played-track marks** (RIGHT clears them), **Key shown**, **BPM range
for this folder** (AUTO, or one octave from 60 - 120 up to 130 - 260 BPM:
track analysis puts every BPM inside it),
**Stems** and **Layout** (pages of their own, see below), two submenus:
**Button & MIDI mapping** and **Audio routing & headphone cue**, and **Credits** (author and libraries). D-pad
up/down chooses, left/right changes (live), B or R2 goes back and saves to
`data/settings.conf`.

### Skin, colours, waveform colours
Three separate choices:
- **Skin** -- the drawing style: **REGULAR** (flat), **DESKTOP 95** (grey 3D
  windows on a desk), **FRUTIGER AERO** (glossy glass, sky and bubbles).
- **Colours** -- each skin has its own palettes:
  REGULAR: CLASSIC, NEON, DAYLIGHT, CANDY, RETRO, BOOTH, SAKURA ·
  DESKTOP 95: TEAL, PLUM, SLATE, NEON, CANDY ·
  FRUTIGER AERO: SKY, OCEAN, MEADOW, NEON NIGHT, CANDY BUBBLE.
  Switching skin keeps NEON or CANDY when the new skin has one.
- **Waveform colours** -- MATCH THE COLOURS (the palette's own), BLUE / AMBER /
  WHITE, NEON, CANDY, RGB, OCEAN, SUNSET, FIRE & ICE. Always three clearly
  different colours for low / mid / high; on a light background they are
  darkened (white turns into the text colour) so they stay readable.

- **Background** (shows on FRUTIGER AERO) -- GRADIENT (plain), BUBBLES (1.1's
  look), PILLS, BEACH (a lagoon with a palm and a lens flare), UNDERWATER
  (a bright reef: dolphin, tropical fish, glass bubbles), SMILEY (a glossy
  smiley in sunglasses on a green hill). These three take on the palette's
  mood (NEON NIGHT makes them a night scene), and text on them gets a soft
  glow so it stays readable. Painted once,
  then free: no extra work per frame, and they never move, so the screen
  still idles down to save battery.

Your 1.1 skin carries over: SKY GLASS is now FRUTIGER AERO · SKY and DESKTOP
95 is DESKTOP 95 · TEAL.

### Stick FX (all light on the CPU)
- **LOW-PASS / HIGH-PASS** 24 dB/oct sweep; the last part of the push fades to silence.
- **ECHO** ping-pong repeats at 1/2, 1/4, 1/8 or 1/16 of a beat (deeper push =
  shorter), locked to that deck's BPM; repeats ring out after you let go, keeping
  the division you chose.
- **REVERB** small room-to-hall wash; also rings out after you let go.
- **ROLL** loops a beat slice from the next grid line (1/2, 1/4, 1/8, 1/16 beat
  as you push deeper); the track keeps running underneath and comes back in time.
- **GATE** tempo-synced chop, same divisions as ROLL, deeper push = harder chop.
- **CRUSH** bit depth and sample-rate reduction.
- **FLANGER** slow sweep over 8 beats.
- **NOISE** a white-noise riser laid over the track. With **Track underneath**
  below 100 % the push also fades the track out; at 0 % only the noise is left at a
  full push. **Noise type** chooses its colour and **Width** spreads it from the
  centre to both sides (see Effect settings).
- **FREEZE** catches the first moment after the push (a quarter of a second, up
  to 0.7 s with a long Repeat time) and holds it as a steady drone while the push
  or the lock lasts. New sound no longer enters it. With SWITCH, its default, it starts at the switch point and lets
  go when the push falls below 40 %; with the other curves it starts as
  soon as the strength passes 4 % and lets go below half of the highest strength it
  reached. Easing the stick back less than that does not lower the drone;
  letting go fades it out (Fade-out).
- **SWELL** each hit swells up behind itself, like a reversed reverb, and stops
  dead on the beat, one **Length** later. It follows the deck's tempo (120 BPM
  when none is known).
- **RESPONSE** the track played through a room or a thing, from a WAV file: a spring,
  a metal plate, a pipe, a tin can and a large church come with the app, others you add.
- **OFF** that direction does nothing.

For SWELL and RESPONSE the first half of the push brings the effect in,
and the second half fades the track down to **Track underneath** (at 100 % it
does not fade). Letting go brings the track back, and what is inside the effect
rings out: SWELL for a second at most, RESPONSE for the length of its file, at
most 4 s. The sound of each is made in the
background: after a change of Length or Sound the old one plays until the new
one is ready, a moment later. Just after the effect is first chosen, the track
may pass unchanged for that moment. On linked devices, when the other device
pushes SWELL or RESPONSE and this deck's own choice for that direction is a
different effect, the sound is made at each push, so it comes in a moment late.

**One of the two per deck:** SWELL and RESPONSE sound one at a time on
each deck. The newest push wins; the other fades out in 30 ms, also when it is
only ringing out. A locked one stays locked and comes back when the newest is
released (after about a third of a second, because a released stick fades out
softly). All other effects combine freely, and the decks do not affect each
other. The reason is the load on the handheld.


#### Effect settings (Settings > CONTROLS)
**Effect settings** (its value shows EDIT) opens a page for one effect at a time.
The first row chooses the effect (it never goes to OFF); the rows below belong to it. Last
is **Reset this effect** (press A). Changes are heard at once, so a held or
locked effect can be adjusted by ear (a held stick keeps sounding on this
page). The lines under the rows describe the effect, how it sounds, and the
settings that do not explain themselves; a small screen shows the first of them.

With a maximum of 85 % or less a filter never mutes the deck. ECHO, ROLL
and GATE pick the beat division from the strength (1/2, then 1/4 from 35 %, 1/8
from 60 %, 1/16 from 85 %), so a lower maximum also leaves out the shortest ones. With a maximum
of 50 % SWELL and RESPONSE never fade the track.

Rows on every effect:

| Row | Choices | Default |
|--|--|--|
| Stick curve | LINEAR, SOFT, HARD, SWITCH | LINEAR (FREEZE: SWITCH) |
| Maximum strength | 10 % to 100 %, steps of 5 | 100 % |

- **LINEAR** is the push as it is. **SOFT** is the push squared, so small
  pushes give little. **HARD** is 1 - (1 - push) squared, so small pushes give
  a lot. **SWITCH** is on above 50 % of the push and off below 40 %, so it does
  not flutter in between.
- **Maximum strength** scales the whole travel: at 70 % a full push gives 70 %
  and half a push 35 % (LINEAR). The effect does not stop part of the way
  through the push. It applies to both decks and both directions.
- The order is: dead zone, learned reach, stick curve, maximum strength.
- A MIDI FX knob follows the maximum strength of its effect, not the stick
  curve.

Rows of each effect:

| Effect | Row | Choices | Default |
|--|--|--|--|
| LOW-PASS, HIGH-PASS | Resonance | SOFT, NORMAL, SHARP | NORMAL |
| ECHO | Repeats | 20 % to 85 %, steps of 5 | 55 % |
| ECHO | Loudness | 25 % to 100 %, steps of 5 | 75 % |
| REVERB | Length | SHORT, NORMAL, LONG | NORMAL |
| REVERB | Brightness | DARK, NORMAL, BRIGHT | NORMAL |
| ROLL | Beat length | FROM THE STICK, 1/2 BEAT, 1/4 BEAT, 1/8 BEAT, 1/16 BEAT | FROM THE STICK |
| GATE | Beat length | as ROLL | FROM THE STICK |
| GATE | Open time | 25 %, 50 %, 75 % | 50 % |
| CRUSH | Type | BOTH, BITS ONLY, SAMPLE RATE ONLY | BOTH |
| FLANGER | Sweep | 2 BEATS, 4 BEATS, 8 BEATS, 16 BEATS | 8 BEATS |
| FLANGER | Feedback | LOW, NORMAL, HIGH | NORMAL |
| NOISE | Loudness | 25 % to 200 %, steps of 25 | 100 % |
| NOISE | Track underneath | 0 %, 50 %, 100 % | 100 % |
| NOISE | Noise type | WHITE (hiss), PURPLE (thinner, sharper hiss), BROWN (deep rumble that opens up), PERLIN (soft, wavering tone that rises) | WHITE |
| NOISE | Width | 0 % (centre) to 100 % (each side has its own noise), steps of 25 | 0 % |
| FREEZE | Track underneath | 0 %, 50 %, 100 % | 0 % |
| FREEZE | Fade-out | 0.2 s, 1 s, 4 s | 1 s |
| FREEZE | Repeat time | 25, 50, 100, 200, 350, 500 ms | 100 ms |
| SWELL | Length | 1/2 BEAT, 1 BEAT, 2 BEATS | 1 BEAT |
| SWELL | Track underneath | 0 %, 50 %, 100 % | 50 % |
| RESPONSE | Sound | the WAV files in the Sound folder | Spring, or the first file |
| RESPONSE | Sound folder | any folder (press A) | **impulses** in the app's data folder |
| RESPONSE | Track underneath | 0 %, 50 %, 100 % | 0 % |

A SWELL is at most 1 s long: a longer Length is halved until it fits, so it
still ends on a beat division (at 100 BPM, 2 BEATS would be 1.2 s and becomes
1 beat). A few thousandths of a second over still count as 1 s, so 2 BEATS at
120 BPM stays 2 beats also when the deck runs at 119.99.

**Repeat time** is how long the caught sound takes, on average, to come round
again: FREEZE repeats it through eight delays of different length (0.6 to 1.3
times the set value), so the repeats blur into each other. Short times turn the
drone into a buzzing tone, long ones let you hear the caught sound come back.
Changed while FREEZE sounds, it catches the track anew with the new time.

#### Your own sounds for RESPONSE
RESPONSE plays WAV files only. Spring, Metal Plate, Pipe, Tin Can, Large Church,
three Burst and four Wash-Out files and four recorded rooms (Air Raid Shelter,
HMS Ocelot, House Cellar, Ropery; Sonic Palimpsest team, CC BY 4.0) come with the app, in the folder **impulses** beside the program. They are copied to the data
folder once, when its own **impulses** folder is first made. Delete there what
you do not need; it does not come back. With no file at all the row says
**NONE** and the track plays unchanged.

Put your WAV files into the folder **impulses** in the app's data folder, next to
`settings.conf` (on the handheld `data/impulses`). The app makes the folder if
it is missing, and reads it at start and each time Effect settings is opened.

**Sound folder**, the row under Sound, takes another folder, for example on a
USB stick: A opens the same folder list as Recording directory. The number of
WAV files in the folder shown is at the top right, **USE THIS FOLDER** takes
it, **STANDARD FOLDER** leads back to `impulses`, B leaves without a change.
A folder that can only be read will do; network shares are not listed. Only
the standard folder is made when it is missing: if a chosen one is not there
(the stick is not in), the row says **NOT FOUND**, and opening Effect settings
again looks for it once more. **Reset this effect** does not change the folder.

- WAV at any sample rate, 16, 24 or 32 bit, mono or stereo; of a file with more
  channels the first two are used.
- Up to 32 files, sorted by name, in the **Sound** row
  shown without `.wav`.
- A quiet start (below -60 dB of the loudest point) is skipped; it is looked
  for in the first 10 s. From there the first 4 s are used, and a cut end
  fades out over half a second. Long files load the handheld more than short ones.
- All files are brought to the same loudness. A file with a strong ringing
  tone, or a long one, may come out quieter.
- The choice is saved by file name. If the file is missing or cannot be read
  (a silent file counts as that), the track plays unchanged, the line under the
  page says **<name> not found: the track plays unchanged.** or **<name> cannot
  be read: the track plays unchanged.**, and the choice is kept for when the file is back.

With the settings untouched the older effects sound exactly as before.
Echo with Repeats above 55 % can ring out longer than the usual 6 s, at most 25 s.

**Stick dead zone** (below the four stick action rows) is 5 % to 30 % in steps
of 1, 14 % by default, for both sticks. Until it is changed, `OD2_DEADZONE` in
`pad.conf` sets it.

With two linked devices, the curve and the maximum come from the controller
that is pushed; the sound settings, and your own files, come from the device
that plays. A version without FREEZE, SWELL or RESPONSE ignores those choices.

### Crossfader curves
- **SMOOTH** equal power: constant loudness all the way across (default).
- **BLEND** straight linear fade, a gentle dip in the middle.
- **FULL** dipless: both decks stay at full until the centre, for long blends.
- **SLOPE** both full over the outer thirds, the whole change in the middle third.
- **CUT** scratch: the other deck opens in the last 4 % of travel.

Every curve is rounded at its corners and the fader is smoothed (~12 ms) and
ramped per sample, so even an instant D-pad slam never clicks. The tempo
stick moves through the same share of the fader at every pitch range, so
±6 % is finer, like a CDJ.

## Gain & loudness (Settings > Gain & loudness)
- **Deck auto-gain** (ON): every track gets a fixed gain from its measured
  loudness (ITU BS.1770 LUFS) to the **target** (-14 LUFS). It measures the
  **loudest 30 %** of the track by default (or 50 / 20 / 10 %, or the whole
  track): the drops and choruses, not the peaks. Loud masters are turned
  down (up to the **max cut**, -18 dB); quiet ones are lifted at most the
  **max boost** (+3 dB) and never past their own peak. Nothing is measured
  live, so the level cannot pump. If a measurement arrives while the deck
  is playing, it **glides** at 3 dB/s (or waits until the deck stops).
- **Manual deck GAIN** (±12 dB): pad buttons or a MIDI knob (map them in
  Button & MIDI mapping; nothing is mapped by default). It is **remembered
  per track** (or back to 0 dB on load, or stays on the deck). The GAIN
  meter next to the EQ shows the total; its white tick is the auto part.
- **Master auto-gain** (ON): a slow leveler on the summed decks, to -14 LUFS,
  between -6 and +2 dB, 0.15 dB/s. It only lifts on full-level music (never
  a breakdown or silence) and ignores changes under 1 dB.
- **Master gain (manual)**, -12 to +6 dB, and where the soft **limiter**
  starts (-1 / -2 / -3 / -6 dBFS; it never clips).
- The bottom of the page shows each deck's loudness and gains, and the
  master's, live. The deck screen shows MASTER and AUTO under the crossfader.

## Stems (Settings > Stems)
- **Load stems when a track has them** -- ON / OFF (off: tracks play as
  usual and use a quarter of the memory).
- **Stem mute fade** -- how fast a stem goes out and back in: QUICK (15 ms,
  no click), 1/4 BEAT, 1/2 BEAT, 1 BEAT, 2 BEATS (at the deck's tempo).
- **Stem mutes on a new track** -- ALL STEMS BACK ON, or STAY AS THEY WERE.

## Layout (Settings > Layout)
Only what the deck screen shows; hidden controls keep working from the pad
and MIDI.
- **Stem faders** (in place of the EQ on a stem deck) -- SHOWN / HIDDEN.
- **EQ bars (HI / MID / LOW)** -- SHOWN / HIDDEN.
- **Hint lines at the bottom (cheat sheet)** -- SHOWN / HIDDEN: hidden, the
  waveforms get the room.
- **Stem lanes in the waveform** -- SHOWN / HIDDEN (hidden: the usual
  3-colour waveform on a stem deck too).
- **Text size** -- NORMAL / LARGE / LARGEST: for sharp screens where the text
  comes out small (1024x768 on a handheld, for one). The screen is drawn at
  fewer lines and scaled up, so text and controls get bigger and the
  waveforms shorter; the value shows how much bigger (LARGEST is +28 % on
  1024x768). Applies at once. Screens already drawn at 600 lines or fewer
  have no room for it.

## Button & MIDI mapping (Settings > Button & MIDI mapping)
Every deck-screen function is listed with its pad button and MIDI control.
The default is exactly the layout above.

| | |
|--|--|
| UP / DOWN, L1 / R1 | choose / page |
| **A** | assign a pad button: press the button you want (hold SELECT while pressing it for the SELECT layer, hold START for the START layer; START tapped alone takes START itself) |
| **X** | MIDI learn: press a key / pad or move a fader / knob on your controller |
| **Y** | clear that function |
| first row, A twice | **restore the default mapping** |
| B | back (saved to `data/mapping.conf`) |

Extra functions with no button by default: beat jump -16, headphone cue per
deck, EQ HI / MID / LOW kill and EQ reset per deck. MIDI-only: crossfader,
channel volumes, 3-band EQ knobs, stem levels (one fader per stem and deck), stick-FX amount (centre = off), tempo
faders, headphone mix and level. Pads and keys send notes, knobs and
faders send CCs; a CC can also work as a button (pressed above half).
Fixed so you can never lock yourself out: SELECT and START are the layer
keys, SELECT + START quits, and BROWSE always keeps a pad button. A
`mapping.conf` from 1.1 gets the START stem layer added where those buttons
are free. Deleting `mapping.conf`
also brings the default back. USB MIDI controllers on the OTG port are found
on their own (and when plugged in later).

## 3-band EQ (for DJ controllers)
Each deck has a HI / MID / LOW isolator EQ, like a club mixer channel. On the
deck screen each side of the mixer shows, from the screen edge inwards:
**VOL** (channel fader), the level meter, then **HI MID LOW** (same order on
both sides).

- The white line is 0 dB. A bar going up is a boost (up to +6 dB), going down
  is a cut. A killed band shows an empty bar with a red cap and red label.
- Bands split at 250 Hz and 2.5 kHz. A full cut or kill takes the band out
  completely (about -30 to -40 dB), and the three bands add back up flat.
- MIDI knob: fully left = kill, centre = 0 dB (snaps to centre), fully right
  = +6 dB. Changes glide over a few ms, so fast twists and kill taps don't click.
- **Not on the gamepad by default** -- the playing buttons stay as they are.
  Map them in Settings > Button & MIDI mapping: per deck *EQ HI / MID / LOW
  kill* and *EQ reset (flat)* (buttons or MIDI pads), and *EQ HI / MID / LOW
  (MIDI knob)*.
- While all three bands sit at 0 dB the EQ is switched out and costs no CPU;
  the sound is exactly the same as without it.

## Audio routing & headphone cue (Settings > Audio routing & headphone cue)
- **Output mode**
  - **STEREO MASTER** -- one output, as before.
  - **SPLIT CUE** -- one jack + a stereo-to-two-mono splitter: left = master
    (speakers), right = headphones.
  - **4-CHANNEL INTERFACE** -- a USB DJ interface on the OTG port: outputs
    1-2 master, 3-4 headphones.
  - **TWO DEVICES** -- master on one output, headphones on another (e.g. the
    jack and a USB DAC).
- **Master output / Headphone cue output** -- system default, or any output
  the system sees: built-in, USB DAC or DJ interface on the OTG port, ...
  Changes apply at once. If the chosen device is unplugged, sound falls back
  to what is there; plug it back and it is picked up again.
- **Deck A / Deck B headphone cue** -- which decks you hear in the headphones
  (after the stick FX, before the channel fader). Also mappable to buttons.
- **Headphone cue / master mix** -- what you hear while a deck cue is on
  (cue only ... master only), **Cue level** (1 % steps; hold LEFT or
  RIGHT and after half a second it keeps going, one step every 0.1 s),
  **Master channel** (stereo / mono).
- **Master in headphones when no cue** (default **ON**, for the three
  two-output modes) -- with no deck cue pressed the headphones play the
  master; press either deck's cue and they switch to cue listening (one or
  both decks); release both and the master comes back. The switch glides over
  20 ms, so it never clicks. **OFF**: the headphones stay silent until you cue.

A deck in the headphones shows **HP CUE**. The bottom of the page shows the
device that is actually in use and what the headphones are hearing right now
(and `log.txt` has it too).

## Recording the set (Settings > AUDIO OUTPUTS)

Records what the audience hears, after the master limiter, to a file. The
headphone cue is never in it. **Master output recording** is OFF at first:
switch it ON before the record button does anything (until then a double click
only says that recording is off).

| Row | Choices |
|---|---|
| Master output recording | OFF / ON |
| Start / stop recording | DOUBLE CLICK BUTTON (the record button), or SYNC TO AUDIO OUTPUT: starts with the first sound and ends after 60 s of silence |
| Recording format | WAV, FLAC, MP3 160 KBIT, MP3 320 KBIT |
| Recording sampling rate | 44.1 / 48 KHZ |
| Recording directory | A opens a folder list: USB sticks first, any folder, "+ NEW FOLDER" |
| Base filename | `REC-` by default; A opens the keyboard (L1 small letters, R1 suggestions). The number or date follows with a `_`, unless the name ends in `-` or `_` |
| Filename extension | 3 DIGIT NUMBER (`REC-001.wav`) or DATE / TIME (`REC-2026-12-24_22-15-00.wav`) |
| Record limit | OFF, 1, 2, 3 or 4 hours |

The record button is **SELECT, pressed twice quickly** on the deck screen or in
BROWSE. Holding SELECT for its layer works as before. Another button can be
chosen in Settings > Button & MIDI mapping ("Record start / stop"). While
recording, a red dot and the time are shown.

Changes to format, rate, directory and name count from the next file. If the
directory is missing or a write fails, the recording goes on in RECORDINGS in
the music folder. It does not start with less than 100 MB free.
There is nothing to record in the SPLIT DECK modes, which have no master.

## Grid editor (from BROWSE, press L2)
Fixes the beat grid of **one track** (the selected one) — the automatic
analysis is good, but like on any DJ software some tracks come out with the
beat missed or the bar count off. The track plays on its own with a click on
every grid beat (high click = bar start).

| | |
|--|--|
| START | play / pause |
| Hold START + D-pad LEFT / UP / DOWN / RIGHT | Set hot cues 1 / 2 / 3 / 4 at the playhead |
| Hold START + Y / X / B / A | Set hot cues 5 / 6 / 7 / 8 at the playhead |
| Hold START + a hotcue button | Hold for 650 ms to delete that hot cue |
| Hold START + L3 twice | Confirm **CLEAR ALL** and delete every hot cue |
| Left stick / right stick | scrub (fast / fine) |
| L1 / R1 | back / forward 1 bar · L2 / R2: 16 bars |
| **Y** | **beat on the playhead**: the nearest grid line moves exactly onto the playhead (BPM and bar count stay) |
| **A** | **beat 1 here**: the grid line nearest the playhead becomes the start of a bar |
| D-pad LEFT / RIGHT | move the whole grid 1 ms earlier / later (hold: faster) |
| D-pad UP / DOWN | BPM +/- 0.01. Hold: fine-tunes in 0.01 steps (~0.25 BPM a second) for 3 s, then runs through whole BPM numbers (~10 a second, landing on round values). The beat marked PIVOT stays put |
| X | metronome on / off |
| B | back to the browser |
| SELECT + Y | snap the grid onto the kicks (finds them over 32 beats; says so if it can't) |
| SELECT + A | round the BPM (127.98 -> 128) |
| SELECT + L2 / R2 | BPM ÷2 / ×2 |
| SELECT + UP / DOWN | zoom |
| SELECT + B | undo every change since you opened the track |
| SELECT + X | back to the automatic grid |

The grid-editor START action is tap-sensitive. A tap starts or pauses the
preview. Holding START exposes the hotcue layer. The hotcue positions are saved
with the track and use the current START-layer assignments, so a mapping change
also changes the cheat-sheet actions on desktop and handheld builds.

Typical fix: zoom in, put the playhead on a kick, **Y**; put it on a bar
start, **A**; then check the three DRIFT CHECK windows (early, middle and late
in the track) and nudge **UP / DOWN** until the lines sit on the kicks in all
three. Edits are saved by themselves for that track only (a small `.grid`
file beside the analysis cache), work at once on a deck holding the track,
and survive re-analysis. Edited tracks show **GRID** in the browser.

### Play button quantization
- **NOT QUANTIZED** (default): PLAY starts at once, as before; SYNC then pulls
  the deck into phase.
- **QUANTIZED (with SYNC)**: on a deck with SYNC on, PLAY arms the deck
  (**WAIT BEAT** blinks) and it starts on the exact sample where the other
  deck's beat lines up with it -- already in phase. Press PLAY again to cancel.
  With SYNC off, or the other deck stopped, PLAY starts at once.

## CDJ behaviour
- CUE while playing: back to the cue point and stop.
- CUE while stopped somewhere new: sets the cue there (snapped to the beat).
- Hold CUE: plays from the cue until you let go. Press PLAY while holding to keep going.
- SYNC matches tempo and locks the beat phase; moving that deck's tempo turns it off.
- A deck that is playing will not accept a new track (pause it first).
- HPF LOCK is a fixed high-pass latched on top of the stick FX; it fades
  in and out over 15 ms, so you can punch it on the beat without clicks.

## On a computer (Windows, macOS, Linux)
- **Window:** it opens as a 720x720 window. Resize it as you like, and
  press **F11** for fullscreen. `--size 1280x720` picks the layout shape.
- **Music:** comes from your Music folder. Drop another folder (or a track
  in it) onto the window to switch, and the app remembers it. You can also
  start it with the folder as the argument.
- **Gamepad:** any standard pad (Xbox, PlayStation, most USB pads). Buttons
  work by position, like the handheld: right = **A**, bottom = **B**,
  top = **X**, left = **Y**, Back / View / Share = **SELECT**.
  The triggers are L2 / R2.
- **Keyboard:**

  | Key | Button | Key | Button |
  |--|--|--|--|
  | L | A | Q / W | L1 / L2 |
  | K | B | O / P | R1 / R2 |
  | S | X | Z / M | L3 / R3 |
  | A | Y | arrows | D-pad |
  | Enter | START | Left Shift | SELECT |
  | F11 | fullscreen | Esc | quit |

  The sticks (jog, stick FX) need a gamepad or a MIDI controller.
- **MIDI controllers:** plug one in, then map it in Settings > Button & MIDI
  mapping (MIDI learn).
- **Where settings live:** settings, mapping, the analysis cache and
  `log.txt` are in `%APPDATA%\decks4all` (Windows),
  `~/Library/Application Support/decks4all` (macOS) or
  `~/.local/share/decks4all` (Linux).

## Performance notes
When nothing plays and nothing is touched for 2 s the screen drops to ~15
fps, and after 3 more quiet seconds to ~4 fps. Any button wakes it
instantly. The handheld stays cool, so it doesn't throttle when it
matters. (With a MIDI controller connected it stays at ~15 fps, so knobs
answer at once.) All text is drawn in one GPU batch, and the key
lock search runs on NEON (about half the audio CPU of 0.2).

## If something is wrong
Found a bug? Please tell me on Instagram, **@kimschultz.jpg**. I'd love to
hear about it. Say what you were doing and, if you can, send the `log.txt`
from this folder. Thank you!

`log.txt` next to this file has everything: audio driver and rate, pad
name, analysis results, `[mem]` and `status` lines every 15 s.
Buttons feel swapped? On ROCKNIX the firmware's own button map is used;
on other firmwares (Knulli, muOS, ArkOS, AmberELEC, CrossMix, ...) the pad
is read through PortMaster's mapping for your device, by position. If it is
still wrong: in `pad.conf` set `OD2_PAD=native` and `OD2_PAD_DEBUG=1`, press
the buttons, read the raw index at the top of the screen and set the
`OD2_BTN_*` lines. `log.txt` names the pad and the mapping in use.

Credits and licences: Settings > Credits. SDL2 (zlib licence), dr_libs
(public domain / MIT-0), stb_truetype and stb_image_write (public domain /
MIT), Barlow Condensed font (SIL Open Font License).
