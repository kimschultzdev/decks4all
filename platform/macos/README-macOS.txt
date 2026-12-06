decks4all 1.0 -- macOS
by Kim Schultz  ·  @kimschultz.jpg  ·  kimschultz.com.br

BUILD (once, on your Mac)
  Double-click "Build on Mac.command" in the decks4all folder, or in Terminal:
    ./platform/macos/build_macos.sh
  It installs SDL2 with Homebrew if needed (https://brew.sh must be
  installed) and makes build/mac/decks4all.app plus a zip of it.
  If macOS says the .command file can't be opened: right-click it > Open.

RUN
  Open the app. Music comes from ~/Music; drop another folder (or a track)
  onto the window to switch -- it is remembered. F11 fullscreen.

SHARE
  Send the zip from build/mac/. On the other Mac: unzip, right-click the
  app > Open the first time (it is not notarized by Apple). It runs on Macs
  with the same kind of processor it was built on (Apple Silicon or Intel).

CONTROLS
  Gamepad by position like the handheld, keyboard (L = A, K = B, S = X,
  A = Y, arrows, Enter = START, Left Shift = SELECT), MIDI controllers via
  CoreMIDI. Full list: port/decks4all/CONTROLS.md

BUGS & IDEAS
  Found a bug, or have an idea? I'd love to hear it: send me a message on
  Instagram, @kimschultz.jpg, with what you were doing and the log.txt from
  the folder below. Thank you!

FILES
  ~/Library/Application Support/decks4all/
