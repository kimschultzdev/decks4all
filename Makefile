# decks4all 1.5 -- a DJ player (C11 + SDL2)
# Made for 720x720 Linux handhelds (PortMaster); also runs on Linux, Windows
# and macOS desktops. See BUILDING.md for the long version.
#
#   make host       quick desktop build for this machine (needs sdl2-config)
#   make test       offline smoke test of the host build (screenshots, no audio device)
#   make drawcount  host build that logs draw calls and overdraw per frame (test/drawcount.h)
#
#   make aarch64    handheld binary   build/decks4all.aarch64        (aarch64-linux-gnu-gcc, SDL2 in cross/)
#   make port       PortMaster zip    dist/decks4all-1.43-PortMaster.zip
#   make linux      Linux x86_64      dist/decks4all-1.43-Linux-x86_64.tar.gz
#                   (built with `zig cc` against glibc 2.27 when zig is available, else gcc)
#   make windows    Windows x64       dist/decks4all-1.43-Windows.zip
#                   (x86_64-w64-mingw32-gcc; run `make fetch-sdl-windows` once first)
#   make macos      run ON A MAC:     build/mac/decks4all.app + build/mac/decks4all-1.43-macOS-<arch>.zip
#   make source     source archives   dist/decks4all-1.43-source.zip / .tar.gz, and the Mac build kit
#                                     dist/decks4all-1.43-macOS.zip (source + "Build on Mac.command")
#   make dist       port + linux + windows + source + switch + android
#   make switch     Nintendo Switch homebrew .NRO (Docker + devkitPro)

VERSION = 1.6.3
SRC = src/main.c src/engine.c src/track.c src/decoder.c src/analysis.c src/library.c src/ui.c \
      src/settings.c src/fx.c src/editor.c src/mapping.c src/fonts.c src/third.c src/plat.c src/key.c \
      src/stems.c src/cover.c src/link.c src/dvs.c src/rekordbox.c src/playlist.c third_party/yxml/yxml.c third_party/xwax/lut.c third_party/xwax/timecoder.c \
      src/m4a.c $(wildcard third_party/faad2/libfaad/*.c) \
      src/recfile.c src/record.c src/recui.c $(wildcard third_party/lame/*.c) $(wildcard third_party/flac/src/*.c) \
      third_party/alac/alac_dec.c third_party/alac/ag_dec.c third_party/alac/dp_dec.c \
      third_party/alac/matrix_dec.c third_party/alac/ALACBitUtilities.c \
      src/cuering.c src/remote_copy.c src/fxparam.c src/convolve.c src/impulse.c src/impbank.c
HDR = src/link_cache.inc third_party/stb_image.h src/od2.h src/plat.h src/m4a.h src/cuering.h src/fxparam.h src/convolve.h src/impport.h src/impulse.h src/impbank.h third_party/minimp4.h $(wildcard third_party/faad2/libfaad/*.h) $(wildcard third_party/alac/*.h) third_party/yxml/yxml.h $(wildcard third_party/xwax/*.h) \
      src/recfile.h src/record.h $(wildcard third_party/lame/*.h) third_party/flac/flac_config.h $(wildcard third_party/flac/include/*/*.h) $(wildcard third_party/flac/src/include/*/*.h) $(wildcard third_party/flac/src/deduplication/*.c)

CFLAGS  ?= -O3
CFLAGS  += -fno-math-errno -std=gnu11 -Wall -Wno-misleading-indentation -Wno-unused-function
ARM_CFLAGS ?= $(CFLAGS) -O3 -fomit-frame-pointer
CC      ?= gcc
CC_ARM  ?= aarch64-linux-gnu-gcc
STRIP_ARM ?= aarch64-linux-gnu-strip
CC_WIN  ?= x86_64-w64-mingw32-gcc
WINDRES ?= x86_64-w64-mingw32-windres
STRIP_WIN ?= x86_64-w64-mingw32-strip
ARM_INC ?= cross/include
ARM_LIB ?= cross/lib
WIN_SDL ?= cross/windows/SDL2-2.32.10/x86_64-w64-mingw32
WIN_SDL_URL = https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-devel-2.32.10-mingw.tar.gz
ZIG     ?= $(shell command -v zig 2>/dev/null || (python3 -c "import ziglang" 2>/dev/null && echo "python3 -m ziglang"))
# No mingw here (a Mac): build the Windows exe with zig instead -- its own
# mingw libraries, `zig rc` for the resources, -s strips, GUI subsystem.
ifeq ($(shell command -v $(word 1,$(CC_WIN)) 2>/dev/null),)
ifneq ($(ZIG),)
CC_WIN    = $(ZIG) cc -target x86_64-windows-gnu -s -Wl,--subsystem,windows
WINDRES   = sh platform/windows/zig-windres.sh '$(ZIG)'
STRIP_WIN = true
endif
endif
MUSIC   ?= $(HOME)/Music
NAME    = decks4all-$(VERSION)

.PHONY: host drawcount aarch64 port linux windows macos source switch dist test clean fetch-sdl-windows print-src sd

print-src:                     # used by platform/macos/build_macos.sh
	@echo $(SRC)

# ---- this machine ------------------------------------------------------------------
# On a Mac (Homebrew SDL2) the code's <SDL2/SDL.h> needs the prefix's include
# folder, and MIDI needs CoreMIDI.
UNAME := $(shell uname -s)
ifeq ($(UNAME),Darwin)
HOST_FLAGS = -I$$(sdl2-config --prefix)/include -framework CoreMIDI -framework CoreFoundation
endif
HDR += src/link_bonjour.inc
host: build/decks4all.host
build/decks4all.host: $(SRC) $(HDR)
	mkdir -p build
	$(CC) $(CFLAGS) -o $@ $(SRC) $$(sdl2-config --cflags --libs) $(HOST_FLAGS) -lm -lpthread

# developer tool: counts draw calls and overdraw (screens of pixels per frame)
# in ui.c -- see test/drawcount.h. Log line "drawcount:" after a bench=N.
DC_FLAGS = $(CFLAGS) -DOD2_DRAWCOUNT $$(sdl2-config --cflags)
ifeq ($(UNAME),Darwin)
DC_FLAGS += -I$$(sdl2-config --prefix)/include
endif
drawcount: build/decks4all.drawcount
build/decks4all.drawcount: $(SRC) $(HDR) test/drawcount.h
	mkdir -p build
	$(CC) $(DC_FLAGS) -include test/drawcount.h -c src/ui.c -o build/dc_ui.o
	$(CC) $(CFLAGS) -DOD2_DRAWCOUNT -o $@ $(filter-out src/ui.c,$(SRC)) build/dc_ui.o $$(sdl2-config --cflags --libs) $(HOST_FLAGS) -lm -lpthread

test: build/decks4all.host
	OD2_TEST=1 OD2_MUSIC="$(MUSIC)" OD2_DATA=build/testdata OD2_WAIT_LIBRARY=1 OD2_SECONDS=8 \
	  OD2_SCRIPT="0:browser=1,1:shot=build/browser.png" SDL_VIDEODRIVER=dummy ./build/decks4all.host

# ---- handheld (PortMaster) ---------------------------------------------------------
# aarch64-linux-gnu-gcc when installed, else zig cc (glibc 2.29: runs on
# ROCKNIX, Knulli, muOS, ArkOS, AmberELEC ...) -- `pip3 install --user ziglang`
HAVE_GCC_ARM := $(shell command -v $(CC_ARM) 2>/dev/null)
aarch64: build/decks4all.aarch64
build/decks4all.aarch64: $(SRC) $(HDR)
	mkdir -p build
	ln -sf libSDL2-2.0.so.0 $(ARM_LIB)/libSDL2.so
ifneq ($(HAVE_GCC_ARM),)
	$(CC_ARM) $(ARM_CFLAGS) -mcpu=cortex-a35 -I$(ARM_INC) -I$(ARM_INC)/SDL2 -D_REENTRANT \
	  -o $@ $(SRC) -L$(ARM_LIB) -lSDL2 -lm -lpthread -Wl,--as-needed
	$(STRIP_ARM) $@
else
	$(ZIG) cc -target aarch64-linux-gnu.2.29 -mcpu=cortex_a35 $(ARM_CFLAGS) -I$(ARM_INC) -I$(ARM_INC)/SDL2 -D_REENTRANT \
	  -o $@ $(SRC) -L$(ARM_LIB) -lSDL2 -lm -lpthread -Wl,--as-needed -s
endif

# copy the handheld build onto the SD card (mounted on this computer)
SDCARD ?= /Volumes/STORAGE/games-internal/roms/ports
sd: build/decks4all.aarch64
	@test -d "$(SDCARD)/decks4all" || (echo "SD card not found at $(SDCARD)"; exit 1)
	cp build/decks4all.aarch64 port/decks4all/CONTROLS.md port/decks4all/port.json "$(SDCARD)/decks4all/"
	cp -r assets/impulses "$(SDCARD)/decks4all/"
	cp port/decks4all.sh "$(SDCARD)/"
	@echo "installed on the SD card: $(SDCARD)/decks4all"

port: build/decks4all.aarch64
	rm -rf build/port && mkdir -p build/port dist
	cp -r port/. build/port/
	cp LICENSE THIRD_PARTY.md assets/decks4all-splash.png build/port/decks4all/
	cp -r assets/impulses build/port/decks4all/
	cp build/decks4all.aarch64 build/port/decks4all/
	chmod 755 "build/port/decks4all.sh" build/port/decks4all/decks4all.aarch64
	cd build/port && rm -f ../../dist/$(NAME)-PortMaster.zip && zip -qrX ../../dist/$(NAME)-PortMaster.zip "decks4all.sh" decks4all
	@echo "dist/$(NAME)-PortMaster.zip -- unzip into roms/ports/ (or install with PortMaster)"

# ---- Linux desktop x86_64 ----------------------------------------------------------
# zig cc targets an old glibc (2.27) so the binary runs on most distributions.
# It links against the system's libSDL2-2.0.so.0 (only to resolve names; the
# user's own SDL2 is loaded at run time).
build/linux/decks4all.x86_64: $(SRC) $(HDR)
	mkdir -p build/linux/sdl
	@if [ -n "$(ZIG)" ]; then \
	  lib=$$(ls /usr/lib/x86_64-linux-gnu/libSDL2-2.0.so.0 /usr/lib64/libSDL2-2.0.so.0 /usr/lib/libSDL2-2.0.so.0 2>/dev/null | head -1); \
	  if [ -n "$$lib" ]; then cp -L $$lib build/linux/sdl/libSDL2-2.0.so.0; \
	  else sh platform/linux/sdl-link-stub.sh "$(ZIG)" build/linux/sdl/libSDL2-2.0.so.0 $(CFLAGS) -I$(ARM_INC) -I$(ARM_INC)/SDL2 -D_REENTRANT -- $(SRC) || exit 1; fi && \
	  ln -sf libSDL2-2.0.so.0 build/linux/sdl/libSDL2.so && \
	  echo "zig cc (glibc 2.27)" && \
	  $(ZIG) cc -target x86_64-linux-gnu.2.27 -s $(CFLAGS) -I$(ARM_INC) -I$(ARM_INC)/SDL2 -D_REENTRANT \
	    -o $@ $(SRC) -Lbuild/linux/sdl -lSDL2 -lm -lpthread; \
	else \
	  echo "zig not found: gcc build, needs this machine's glibc or newer"; \
	  $(CC) $(CFLAGS) -o $@ $(SRC) $$(sdl2-config --cflags --libs) -lm -lpthread; \
	fi
	if [ "$(UNAME)" != Darwin ]; then strip $@; fi

linux: build/linux/decks4all.x86_64
	rm -rf build/linux/pkg && mkdir -p "build/linux/pkg/decks4all" dist
	cp build/linux/decks4all.x86_64 "build/linux/pkg/decks4all/decks4all"
	cp platform/linux/decks4all.sh platform/linux/install-desktop-entry.sh platform/linux/README-Linux.txt \
	   platform/icons/decks4all.png port/decks4all/CONTROLS.md LICENSE THIRD_PARTY.md assets/decks4all-splash.png "build/linux/pkg/decks4all/"
	cp port/decks4all/LICENSE.font-barlow.txt cross/LICENSE-SDL2.txt "build/linux/pkg/decks4all/"
	cp -r assets/impulses "build/linux/pkg/decks4all/"
	chmod 755 "build/linux/pkg/decks4all/decks4all" "build/linux/pkg/decks4all/"*.sh
	cd build/linux/pkg && tar --owner=0 --group=0 -czf ../../../dist/$(NAME)-Linux-x86_64.tar.gz decks4all
	@echo "dist/$(NAME)-Linux-x86_64.tar.gz"

# ---- Windows x64 -------------------------------------------------------------------
# One self-contained .exe: SDL2 linked statically, only Windows' own DLLs needed.
fetch-sdl-windows:
	mkdir -p cross/windows && cd cross/windows && curl -fsSLo sdl2-mingw.tar.gz $(WIN_SDL_URL) && tar xzf sdl2-mingw.tar.gz && rm sdl2-mingw.tar.gz

build/win/decks4all.exe: $(SRC) $(HDR) platform/windows/decks4all.rc platform/windows/decks4all.manifest
	@[ -d "$(WIN_SDL)" ] || { echo "SDL2 for Windows missing: run 'make fetch-sdl-windows'"; exit 1; }
	mkdir -p build/win
	$(WINDRES) platform/windows/decks4all.rc -O coff -o build/win/decks4all-res.o
	$(CC_WIN) $(CFLAGS) -I$(WIN_SDL)/include -I$(WIN_SDL)/include/SDL2 -o $@ $(SRC) build/win/decks4all-res.o \
	  -L$(WIN_SDL)/lib -lmingw32 -lSDL2main -Wl,-Bstatic -lSDL2 -Wl,-Bdynamic -mwindows -lm \
	  -ldinput8 -ldxguid -ldxerr8 -luser32 -lgdi32 -lwinmm -limm32 -lole32 -loleaut32 -lshell32 \
	  -lsetupapi -lversion -luuid -lws2_32 -static-libgcc
	$(STRIP_WIN) $@

windows: build/win/decks4all.exe
	rm -rf build/win/pkg && mkdir -p "build/win/pkg/decks4all" dist
	cp build/win/decks4all.exe "build/win/pkg/decks4all/decks4all.exe"
	cp platform/windows/README-Windows.txt port/decks4all/CONTROLS.md LICENSE THIRD_PARTY.md assets/decks4all-splash.png \
	   port/decks4all/LICENSE.font-barlow.txt cross/LICENSE-SDL2.txt "build/win/pkg/decks4all/"
	cp -r assets/impulses "build/win/pkg/decks4all/"
	cd build/win/pkg && rm -f ../../../dist/$(NAME)-Windows.zip && zip -qrX ../../../dist/$(NAME)-Windows.zip "decks4all"
	@echo "dist/$(NAME)-Windows.zip"

# ---- macOS (run on a Mac) ----------------------------------------------------------
macos:
	bash ./platform/macos/build_macos.sh

# ---- Nintendo Switch homebrew ------------------------------------------------------
switch:
	bash platform/switch/build_switch.sh

# ---- source archives + the Mac build kit ----------------------------------------
# Everything needed to build, without build output or downloaded SDL2 for Windows.
source:
	@test "$$(git rev-parse refs/tags/$(VERSION))" = "$$(git rev-parse HEAD)" || { echo "Check out tag $(VERSION) first"; exit 1; }
	mkdir -p dist
	git archive --prefix=$(NAME)/ -o dist/$(NAME)-source.tar.gz refs/tags/$(VERSION)
	git archive --prefix=$(NAME)/ -o dist/$(NAME)-source.zip refs/tags/$(VERSION)
	git archive --prefix=$(NAME)-macOS/ -o dist/$(NAME)-macOS.zip refs/tags/$(VERSION)

dist: port linux windows source switch android

clean:
	rm -rf build dist

.PHONY: ios ios-project android android-tools checks
ios-project:
	sh platform/ios/prepare.sh
ios: ios-project
	xcodebuild -project build/ios/decks4all.xcodeproj -scheme decks4all -configuration Release \
	  -destination 'generic/platform=iOS' -derivedDataPath build/ios/DerivedData CODE_SIGNING_ALLOWED=NO build

android-tools:
	sh platform/android/prepare.sh
android:
	sh platform/android/package.sh
checks: host tempo-test fxparam-test fx-test convolve-test impulse-test impbank-test record-test
	sh test/touch.sh
	sh test/split_deck.sh
	sh test/player_test.sh
	sh test/features.sh
	sh test/cover_test.sh
	sh test/sync_test.sh
	sh test/remote_touch.sh
	sh test/remote_copy.sh
	sh test/follow.sh
	sh test/client_deck.sh
	sh test/fn_layer.sh
	sh test/mixer_mode.sh
	sh test/cache_long.sh
	sh test/seek_test.sh
	sh test/cue_level.sh
	sh test/stick_curve.sh
	sh test/fx_page.sh
	sh test/impulse_render.sh
	sh test/impulse_dir.sh
	sh test/record.sh
	sh test/record_settings.sh

.PHONY: fxparam-test
fxparam-test: build/fxparam_test
	./build/fxparam_test
build/fxparam_test: test/fxparam_test.c src/fxparam.c src/fxparam.h
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ test/fxparam_test.c src/fxparam.c -lm

.PHONY: fx-test
fx-test: build/fx_test
	./build/fx_test
# no fused multiply-add: equal arithmetic then gives equal bits (same_sound)
build/fx_test: test/fx_test.c test/fx_reference.inc src/fx.c src/fxparam.c src/fxparam.h src/od2.h \
		src/impulse.c src/impulse.h src/impport.h src/convolve.c src/convolve.h test/dr_wav_impl.c
	@mkdir -p build
	$(CC) $(CFLAGS) -O2 -ffp-contract=off -DIMP_AFTER_GIVE=fx_test_race -DIMP_ON_RUN=fx_test_run $$(sdl2-config --cflags) -Isrc -o $@ test/fx_test.c src/fx.c src/fxparam.c src/impulse.c src/convolve.c test/dr_wav_impl.c -lm

.PHONY: convolve-test convolve-bench convolve-bench-arm
convolve-test: build/convolve_test build/convolve_test_c
	./build/convolve_test
	./build/convolve_test_c
build/convolve_test: test/convolve_test.c src/convolve.c src/convolve.h
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ test/convolve_test.c src/convolve.c -lm
# the plain C path, which the handheld does not use
build/convolve_test_c: test/convolve_test.c src/convolve.c src/convolve.h
	@mkdir -p build
	$(CC) $(CFLAGS) -DCV_NO_NEON -o $@ test/convolve_test.c src/convolve.c -lm
.PHONY: impulse-test
impulse-test: build/impulse_test
	./build/impulse_test
build/impulse_test: test/impulse_test.c src/impulse.c src/impulse.h src/impport.h src/fxparam.h src/convolve.c src/convolve.h test/dr_wav_impl.c
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ test/impulse_test.c src/impulse.c src/convolve.c test/dr_wav_impl.c -lm
# the thread that makes impulses, against a stand-in for the audio thread
.PHONY: impbank-test
impbank-test: build/impbank_test
	./build/impbank_test
build/impbank_test: test/impbank_test.c src/impbank.c src/impbank.h src/impulse.c src/impulse.h src/impport.h src/convolve.c src/convolve.h src/od2.h src/fxparam.c src/fxparam.h test/dr_wav_impl.c
	@mkdir -p build
	$(CC) $(CFLAGS) $$(sdl2-config --cflags) -Isrc -o $@ test/impbank_test.c src/impbank.c src/impulse.c src/convolve.c src/fxparam.c test/dr_wav_impl.c $$(sdl2-config --libs) -lm -lpthread
# computing time of the convolution: build/convolve_bench[.aarch64] convolvers frames seconds
convolve-bench: build/convolve_bench
build/convolve_bench: test/convolve_bench.c src/convolve.c src/convolve.h
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ test/convolve_bench.c src/convolve.c -lm
# for the handheld, built like the aarch64 target; needs no SDL
convolve-bench-arm: build/convolve_bench.aarch64
build/convolve_bench.aarch64: test/convolve_bench.c src/convolve.c src/convolve.h
	@mkdir -p build
ifneq ($(HAVE_GCC_ARM),)
	$(CC_ARM) $(ARM_CFLAGS) -mcpu=cortex-a35 -o $@ test/convolve_bench.c src/convolve.c -lm
	$(STRIP_ARM) $@
else
	$(ZIG) cc -target aarch64-linux-gnu.2.29 -mcpu=cortex_a35 $(ARM_CFLAGS) -o $@ test/convolve_bench.c src/convolve.c -lm -s
endif

# the recorder: file formats and names; ring, start / stop, limits, errors
REC_LIB = src/recfile.c src/third.c $(wildcard third_party/lame/*.c) $(wildcard third_party/flac/src/*.c)
.PHONY: record-test
record-test: build/recfile_test build/record_test
	rm -rf build/rec_test && mkdir -p build/rec_test/a build/rec_test/b
	./build/recfile_test build/rec_test/a
	./build/record_test build/rec_test/b
	rm -rf build/rec_test
build/recfile_test: test/recfile_test.c $(REC_LIB) src/recfile.h
	mkdir -p build
	$(CC) $(CFLAGS) $$(sdl2-config --cflags) -o $@ test/recfile_test.c $(REC_LIB) -lm
build/record_test: test/record_test.c src/record.c src/record.h $(REC_LIB) src/recfile.h
	mkdir -p build
	$(CC) $(CFLAGS) $$(sdl2-config --cflags) -Wl,--wrap=fwrite,--wrap=fsync -o $@ test/record_test.c src/record.c $(REC_LIB) $$(sdl2-config --libs) -lm

.PHONY: tempo-test
tempo-test: build/tempo_test
	./build/tempo_test
build/tempo_test: test/tempo_test.c src/analysis.c src/key.c src/od2.h
	mkdir -p build
	$(CC) $(CFLAGS) -o $@ test/tempo_test.c src/analysis.c src/key.c $$(sdl2-config --cflags --libs) $(HOST_FLAGS) -lm
