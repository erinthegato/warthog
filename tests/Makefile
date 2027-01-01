# builds the game for a normal computer, to run the automatic test
SRC = ../src/gfx.c ../src/world.c ../src/planes.c ../src/env.c ../src/sim.c ../src/eject.c ../src/migs.c ../src/game.c ../src/view.c ../src/ui.c ../src/audio.c \
      ../src/r3d.c ../src/tex.c ../src/mesh.c ../src/scene.c ../src/model.c ../src/cockpit.c ../src/a10_data.c ../src/f18_data.c ../src/ah64_data.c ../src/b1b.c ../src/heli.c ../src/gunner.c ../src/carrier.c ../src/weapons.c ../src/tgp.c ../src/hmcs.c ../src/backswipe.c ../src/panels.c ../src/cdu.c ../src/campaign.c ../src/training.c ../src/radio.c ../src/radio_voice.c ../src/tower.c ../src/roster.c ../src/career.c ../src/emerg.c ../src/crew.c ../src/traffic.c ../src/flyers.c ../src/rooms.c ../src/exchange.c ../src/rain.c ../src/damage.c ../src/tanker.c ../src/fob.c ../src/war.c ../src/towns.c ../src/replay.c ../src/testlog.c plat_soft.c test_main.c
warthog_test: $(SRC) ../src/*.h
	$(CC) -std=c99 -O2 -g -Wall -Wextra -Wno-format-truncation -I../src -DASSET_DIR='"$(abspath ..)/"' -o $@ $(SRC) -lm -lpthread
# the same test with gpu_emul.c standing in for the Vita's graphics chip
warthog_test_gpu: $(SRC) gpu_emul.c ../src/*.h
	$(CC) -std=c99 -O2 -g -Wall -Wextra -Wno-format-truncation -I../src -DR3D_GPU -DASSET_DIR='"$(abspath ..)/"' -o $@ $(SRC) gpu_emul.c -lm -lpthread
# the monkey robot (monkey.c): random play in every part of the game, with the memory checkers on
MSRC = $(filter-out test_main.c,$(SRC)) monkey.c
SAN = -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer
monkey_asan: $(MSRC) ../src/*.h
	$(CC) -std=c99 -g $(SAN) -Wall -Wextra -Wno-format-truncation -I../src -DASSET_DIR='"$(abspath ..)/"' -o $@ $(MSRC) -lm -lpthread
monkey_gpu_asan: $(MSRC) gpu_emul.c ../src/*.h
	$(CC) -std=c99 -g $(SAN) -Wall -Wextra -Wno-format-truncation -I../src -DR3D_GPU -DASSET_DIR='"$(abspath ..)/"' -o $@ $(MSRC) gpu_emul.c -lm -lpthread
clean:
	rm -f warthog_test warthog_test_gpu monkey_asan monkey_gpu_asan
