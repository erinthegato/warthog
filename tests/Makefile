# builds the game for a normal computer, to run the automatic test
SRC = ../src/gfx.c ../src/world.c ../src/planes.c ../src/env.c ../src/sim.c ../src/game.c ../src/view.c ../src/ui.c ../src/audio.c \
      ../src/r3d.c ../src/tex.c ../src/mesh.c ../src/scene.c ../src/model.c ../src/cockpit.c ../src/a10_data.c plat_soft.c test_main.c
warthog_test: $(SRC) ../src/*.h
	$(CC) -std=c99 -O2 -g -Wall -Wextra -Wno-format-truncation -I../src -DASSET_DIR='"$(abspath ..)/"' -o $@ $(SRC) -lm -lpthread
clean:
	rm -f warthog_test
