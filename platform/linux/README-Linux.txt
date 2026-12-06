decks4all 1.0 -- Linux x86_64
by Kim Schultz  ·  @kimschultz.jpg  ·  kimschultz.com.br

RUN
  ./decks4all.sh                     plays music from ~/Music
  ./decks4all.sh ~/DJ/sets           another music folder
  ./decks4all.sh --fullscreen
  ./decks4all.sh --size 1280x720     window size (the layout follows it)

  Or drop a music folder (or a track) onto the window: it becomes the music
  folder and is remembered.
  In the browser, D-pad / arrow RIGHT opens a folder and LEFT goes up a
  folder, so you can reach music anywhere on your disks.

  ./install-desktop-entry.sh adds it to your applications menu.

NEEDS
  SDL2 2.0.18 or newer (libsdl2-2.0-0 / SDL2 / sdl2 package) and glibc 2.27+
  (Ubuntu 18.04, Debian 10, Fedora 28 or newer).

CONTROLS
  Gamepad: any standard pad, buttons by position like the handheld
  (right = A, bottom = B, top = X, left = Y; Back = SELECT).
  Keyboard: L = A, K = B, S = X, A = Y, Q / W = L1 / L2, O / P = R1 / R2,
  Z / M = L3 / R3, arrows = D-pad, Enter = START, Left Shift = SELECT,
  F11 fullscreen, Esc quit. The sticks (jog, FX) need a gamepad or MIDI.
  MIDI controllers: plug in, then map them in Settings > Button & MIDI mapping.
  Full list: CONTROLS.md

BUGS & IDEAS
  Found a bug, or have an idea? I'd love to hear it: send me a message on
  Instagram, @kimschultz.jpg, with what you were doing and the log.txt from
  the folder below. Thank you!

FILES
  Settings, mapping, analysis cache and log.txt:
  ~/.local/share/decks4all/
