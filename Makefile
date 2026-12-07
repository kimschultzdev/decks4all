# decks4all 1.1 -- a two-deck DJ player (C11 + SDL2)
# Made for 720x720 Linux handhelds (PortMaster); also runs on Linux, Windows
# and macOS desktops. See BUILDING.md for the long version.
#
#   make host       quick desktop build for this machine (needs sdl2-config)
#   make test       offline smoke test of the host build (screenshots, no audio device)
#
#   make aarch64    handheld binary   build/decks4all.aarch64        (aarch64-linux-gnu-gcc, SDL2 in cross/)
#   make port       PortMaster zip    dist/decks4all-1.1-PortMaster.zip
#   make linux      Linux x86_64      dist/decks4all-1.1-Linux-x86_64.tar.gz
#                   (built with `zig cc` against glibc 2.27 when zig is available, else gcc)
#   make windows    Windows x64       dist/decks4all-1.1-Windows.zip
#                   (x86_64-w64-mingw32-gcc; run `make fetch-sdl-windows` once first)
#   make macos      run ON A MAC:     build/mac/decks4all.app + build/mac/decks4all-1.1-macOS-<arch>.zip
#   make source     source archives   dist/decks4all-1.1-source.zip / .tar.gz, and the Mac build kit
#                                     dist/decks4all-1.1-macOS.zip (source + "Build on Mac.command")
#   make dist       port + linux + windows + source
#   make clean

VERSION = 1.1
SRC = src/main.c src/engine.c src/track.c src/analysis.c src/library.c src/ui.c \
      src/settings.c src/fx.c src/editor.c src/mapping.c src/fonts.c src/third.c src/plat.c src/key.c
HDR = src/od2.h src/plat.h

CFLAGS  ?= -O2
CFLAGS  += -fno-math-errno -std=gnu11 -Wall -Wno-misleading-indentation -Wno-unused-function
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
MUSIC   ?= $(HOME)/Music
NAME    = decks4all-$(VERSION)

.PHONY: host aarch64 port linux windows macos source dist test clean fetch-sdl-windows print-src

print-src:                     # used by platform/macos/build_macos.sh
	@echo $(SRC)

# ---- this machine ------------------------------------------------------------------
host: build/decks4all.host
build/decks4all.host: $(SRC) $(HDR)
	mkdir -p build
	$(CC) $(CFLAGS) -o $@ $(SRC) $$(sdl2-config --cflags --libs) -lm -lpthread

test: build/decks4all.host
	OD2_TEST=1 OD2_MUSIC="$(MUSIC)" OD2_DATA=build/testdata OD2_WAIT_LIBRARY=1 OD2_SECONDS=8 \
	  OD2_SCRIPT="0:browser=1,1:shot=build/browser.png" SDL_VIDEODRIVER=dummy ./build/decks4all.host

# ---- handheld (PortMaster) ---------------------------------------------------------
aarch64: build/decks4all.aarch64
build/decks4all.aarch64: $(SRC) $(HDR)
	mkdir -p build
	ln -sf libSDL2-2.0.so.0 $(ARM_LIB)/libSDL2.so
	$(CC_ARM) $(CFLAGS) -mcpu=cortex-a35 -I$(ARM_INC) -I$(ARM_INC)/SDL2 -D_REENTRANT \
	  -o $@ $(SRC) -L$(ARM_LIB) -lSDL2 -lm -lpthread -Wl,--as-needed
	$(STRIP_ARM) $@

port: build/decks4all.aarch64
	rm -rf build/port && mkdir -p build/port dist
	cp -r port/. build/port/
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
	  cp -L $$(ls /usr/lib/x86_64-linux-gnu/libSDL2-2.0.so.0 /usr/lib64/libSDL2-2.0.so.0 /usr/lib/libSDL2-2.0.so.0 2>/dev/null | head -1) build/linux/sdl/libSDL2-2.0.so.0 && \
	  ln -sf libSDL2-2.0.so.0 build/linux/sdl/libSDL2.so && \
	  echo "zig cc (glibc 2.27)" && \
	  $(ZIG) cc -target x86_64-linux-gnu.2.27 $(CFLAGS) -I$(ARM_INC) -I$(ARM_INC)/SDL2 -D_REENTRANT \
	    -o $@ $(SRC) -Lbuild/linux/sdl -lSDL2 -lm -lpthread; \
	else \
	  echo "zig not found: gcc build, needs this machine's glibc or newer"; \
	  $(CC) $(CFLAGS) -o $@ $(SRC) $$(sdl2-config --cflags --libs) -lm -lpthread; \
	fi
	strip $@

linux: build/linux/decks4all.x86_64
	rm -rf build/linux/pkg && mkdir -p "build/linux/pkg/decks4all" dist
	cp build/linux/decks4all.x86_64 "build/linux/pkg/decks4all/decks4all"
	cp platform/linux/decks4all.sh platform/linux/install-desktop-entry.sh platform/linux/README-Linux.txt \
	   platform/icons/decks4all.png port/decks4all/CONTROLS.md THIRD_PARTY.md "build/linux/pkg/decks4all/"
	cp port/decks4all/LICENSE.font-barlow.txt cross/LICENSE-SDL2.txt "build/linux/pkg/decks4all/"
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
	  -lsetupapi -lversion -luuid -static-libgcc
	$(STRIP_WIN) $@

windows: build/win/decks4all.exe
	rm -rf build/win/pkg && mkdir -p "build/win/pkg/decks4all" dist
	cp build/win/decks4all.exe "build/win/pkg/decks4all/decks4all.exe"
	cp platform/windows/README-Windows.txt port/decks4all/CONTROLS.md THIRD_PARTY.md \
	   port/decks4all/LICENSE.font-barlow.txt cross/LICENSE-SDL2.txt "build/win/pkg/decks4all/"
	cd build/win/pkg && rm -f ../../../dist/$(NAME)-Windows.zip && zip -qrX ../../../dist/$(NAME)-Windows.zip "decks4all"
	@echo "dist/$(NAME)-Windows.zip"

# ---- macOS (run on a Mac) ----------------------------------------------------------
macos:
	bash ./platform/macos/build_macos.sh

# ---- source archives + the Mac build kit ----------------------------------------
# Everything needed to build, without build output or downloaded SDL2 for Windows.
source:
	rm -rf build/src && mkdir -p build/src/$(NAME) dist
	tar --exclude=./.git --exclude=./build --exclude=./dist --exclude=./cross/windows --exclude=./cross/lib/libSDL2.so -cf - . | (cd build/src/$(NAME) && tar xf -)
	cd build/src && rm -f ../../dist/$(NAME)-source.tar.gz ../../dist/$(NAME)-source.zip ../../dist/$(NAME)-macOS.zip && \
	  tar --owner=0 --group=0 -czf ../../dist/$(NAME)-source.tar.gz $(NAME) && \
	  zip -qrX ../../dist/$(NAME)-source.zip $(NAME) && \
	  mv $(NAME) $(NAME)-macOS && zip -qrX ../../dist/$(NAME)-macOS.zip $(NAME)-macOS
	@echo "dist/$(NAME)-source.tar.gz, dist/$(NAME)-source.zip, dist/$(NAME)-macOS.zip"

dist: port linux windows source

clean:
	rm -rf build dist
