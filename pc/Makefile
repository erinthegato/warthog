# builds the PC version of Warthog.
#   make           Linux (needs libsdl2-dev), for trying it here and for the screenshot test
#   make win       Windows .exe with MinGW (SDL2 for MinGW unpacked in SDL2_MINGW)
# the game's own files: the same list the robot tests use (tests/Makefile), so a new file is never missed
GAME = $(filter ../src/%.c,$(subst \\, ,$(shell sed -n '/^SRC *=/,/[^\\]$$/p' ../tests/Makefile)))
PC = ../src/pc/plat_pc.c ../src/pc/r3d_gl.c ../src/pc/font.c ../src/pc/hotas.c ../src/pc/pc_settings.c ../src/pc/demo.c ../src/pc/pc_menu.c ../src/pc/a10_pc_data.c ../src/pc/f18_pc_data.c ../src/pc/ah64_pc_data.c
SRC = $(GAME) $(PC)
VERSION ?= dev
FLAGS = -DGAME_VERSION='"$(VERSION)"' -std=c99 -O2 -Wall -Wextra -Wno-format-truncation -Wno-missing-field-initializers -I../src -I../src/pc -DR3D_GPU -DWARTHOG_PC

warthog: $(SRC) ../src/*.h ../src/pc/*.h
	$(CC) $(FLAGS) -g -DASSET_DIR='"$(abspath ..)/"' $(shell sdl2-config --cflags) -o $@ $(SRC) $(shell sdl2-config --libs) -lGL -lm -lpthread

SDL2_MINGW ?= SDL2-mingw/x86_64-w64-mingw32
WINCC ?= x86_64-w64-mingw32-gcc
WINDRES ?= x86_64-w64-mingw32-windres
win: Warthog.exe
Warthog.exe: $(SRC) ../src/*.h ../src/pc/*.h
	$(WINCC) $(FLAGS) -I$(SDL2_MINGW)/include/SDL2 -Dmain=SDL_main -o $@ $(SRC) -L$(SDL2_MINGW)/lib -lmingw32 -lSDL2main -lSDL2 -lopengl32 -lm -mwindows -static-libgcc

clean:
	rm -f warthog Warthog.exe
