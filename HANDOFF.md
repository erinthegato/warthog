# Warthog handoff

Read this first if you are a coding agent (Freebuff or anyone else) picking up this project.
It says what the game is, how the repo works, what is already built, what to do next, and the
rules the owner (Odie) has set. Written 2026-12-31, when the latest releases were **v0.90** (Vita)
and **pc-v0.36** (PC). Check `git log` for anything newer.

Odie is a beginner coder. Explain what you changed in plain words, and keep pull request
descriptions short: a "Before:" paragraph, an "After:" paragraph, then a short "How".

---

## 1. The hard rules

Break none of these. Each one is something Odie asked for.

1. **Keep 60 fps on the PS Vita.** Odie confirmed 60 fps on a real Vita at v0.48. The robot tests fail any
   scene that sends 32,000 triangles or more (see "Speed guard" below). Don't raise that limit.
2. **Never use ElevenLabs** (no credits left, Odie said 2026-12-27). New sounds are made with synth code in
   Python under `tools/make_*_sounds.py`, written to `snd/*.ogg`. The older ElevenLabs sounds already in
   `snd/` stay.
3. **The A-10 model is bohmerang's**, "A-10 Thunderbolt II - Free" (https://skfb.ly/oLXBn), licensed
   CC BY-NC-SA 4.0. Keep the credit in `README.md`, `pc/README-PC.txt` and `models/a10/LICENSE.md`,
   keep the model under the same license, and **never sell the game** or add anything paid.
4. **Base Exchange points are earned in the game only, never bought.** No real-money purchases of any kind.
5. **Back-touchpad zoom (Vita) is a swipe up or down only.** A hand resting on the back pad must never zoom.
   (Code: `src/backswipe.c`, test `test_back_swipe` in `tests/test_main.c`.)
6. **Not wanted** (Odie said no on 2026-12-29): a mission maker or a bigger free-flight mode, and a snowy
   third map. The small "Free flight" entry already in the main menu stays as it is.
7. **Merge and release after each change.** Odie's standing rule: once CI is green on your pull request,
   merge it to `main` yourself. Merging to `main` makes the release by itself (see section 4).
8. **Watch the version numbers.** Every push to `main` makes a new Vita release (v0.x goes up by one), even a
   docs-only change. Pushes that touch `src/`, `pc/` or `snd/` also make a PC release (pc-v0.x). If two
   changes land close together, check the Releases page afterwards so no number is skipped or doubled.
9. **Don't delete branches, releases or files Odie didn't ask about.** Suggest it instead (see section 6).

---

## 2. What the game is

**Warthog** is an A-10C Warthog flight sim for the **PS Vita**, written in plain **C99** with **VitaSDK**.
The same code also builds a **PC version for Windows** (SDL2 + OpenGL 3.3, 1920x1080, Saitek/Logitech X52
flight stick and gamepads). Odie installs Vita builds by downloading `warthog.vpk` from the GitHub release,
sending it with their own VitaDrop app, and installing it with VitaShell.

The full player guide is in `README.md` (training, radio, weather, ground crew, war map, career, squadron,
tower, busy base, other aircraft, buildings, air refueling, forward strip, terrain, replay, emergencies,
ejecting, MiGs, targeting pod, the model, credits). Read it before changing a feature.

---

## 3. How the repo is laid out

| Path | What is in it |
|---|---|
| `src/*.c, src/*.h` | The game (about 56,000 lines). Shared by the Vita, PC and test builds. |
| `src/plat_vita.c`, `src/r3d_gxm.c` | Vita only: buttons, touch, files, sound, and drawing on the Vita's graphics chip. |
| `src/pc/` | PC only: SDL2 window, OpenGL drawing (`r3d_gl.c`), X52/gamepad (`hotas.c`), PC settings and menus, finer PC plane models. |
| `tests/` | Robot tests: `test_main.c` (a robot pilot flies every plane and saves screenshots), `monkey.c` (random play with memory checkers), `plat_soft.c` (a software stand-in for the Vita), `gpu_emul.c` (a stand-in for the Vita's graphics chip). |
| `tools/` | Python scripts that make the sounds and music (`make_*.py`), the icons, and `tools/blender/` scripts that build, export and render the A-10, F-18 and Apache models. |
| `models/` | Blender files (`a10/a10.blend`, `f18/`, `ah64/`), preview pictures, and `models/README.md` on how to change a model and put it back in the game. |
| `snd/` | All sounds as `.ogg`. |
| `sce_sys/` | Vita app icon and LiveArea pictures. |
| `pc/` | PC `Makefile`, `README-PC.txt` (keys and X52 buttons, goes in the zip), font. |
| `CMakeLists.txt` | The Vita build. |
| `.github/workflows/build.yml` | Vita build + robot tests + Vita release. |
| `.github/workflows/pc.yml` | Windows build + Linux screenshot run + PC release. |

Main game files worth knowing: `game.c` (the main loop and game states), `ui.c` (menus, settings, HUD
buttons), `campaign.c` (missions, war map, war ending), `sim.c` (flight physics), `cockpit.c` and
`panels.c` (the clickable cockpit and its switch panels), `weapons.c`, `tgp.c` (targeting pod),
`hmcs.c` (helmet sight), `world.c` and `towns.c` (land, roads, towns), `heli.c` and `gunner.c` (Apache),
`carrier.c` (F-18 carrier), `migs.c`, `traffic.c` (busy base), `flyers.c` (other aircraft),
`tower.c`, `radio.c`, `roster.c` (squadron), `career.c`, `exchange.c` (Base Exchange), `emerg.c`,
`rooms.c` (building insides), `testlog.c` (the test log for the real Vita).

**Radio voices:** each spoken radio line has a recorded clip `snd/rv_<name>.ogg` (mono, 22050 Hz Vorbis,
played with `audio_clip_play()`, no chatter loop under it; a message that has no clip keeps the old
chatter loop). The line list and the words each voice says are in `tools/radio_lines.py` (it writes
`src/radio_voices_gen.h`); `src/radio_voice.c` matches the text on the radio box to a line and
`tools/make_radio_tts.py` makes the clips with Piper (`norman`, `hfc`, `lessac`) and the Deepgram
API (`cole`, `colin` for the wingman, needs `DEEPGRAM_API_KEY`). The ATIS clips are made with
Deepgram too: `tools/make_atis_tts.py` (voice `aura-2-electra-en`, Deepgram's IVR voice, with a
radio filter; needs `DEEPGRAM_API_KEY`). They are not in the repo yet; without them those messages
stay silent. Settings > Radio voices turns the recorded voices off.

**Adding a new `src/*.c` file:** add it to **both** `CMakeLists.txt` (Vita) and the `SRC =` list in
`tests/Makefile`. The PC build reads its list from `tests/Makefile`, so that covers the PC too.
PC-only files go in `src/pc/` and in the `PC =` list in `pc/Makefile`.

Save files and logs on the Vita are in `ux0:data/Warthog/` (`gpu_log.txt`, `test_log.txt`, `career.bin`,
`exchange.bin` and others). GPU drawing needs `ur0:data/libshacccg.suprx`; without it the game draws on the
CPU. On the PC they are in `%APPDATA%\erinthegato\Warthog\`.

---

## 4. How to build, test and release

### Robot tests (do these before every pull request)

On Linux with gcc:

```sh
make -C tests                     # builds tests/warthog_test
./tests/warthog_test shots        # robot flight, screenshots go in shots/
make -C tests warthog_test_gpu
./tests/warthog_test_gpu shots_gpu
make -C tests monkey_asan monkey_gpu_asan
MONKEY_FILES=120 FS2D_DATA_DIR=/tmp/monkey_cpu/ ./tests/monkey_asan 300 2 1
FS2D_DATA_DIR=/tmp/monkey_gpu/ ./tests/monkey_gpu_asan 150 1 50
```

- **Two test runs at the same time** must each have their own `FS2D_DATA_DIR`, or they share save files and
  fail each other. The default is `/tmp/fs2d_test/`.
- **GitHub's compiler is newer** (gcc 15 on the `ubuntu-latest` runner) and has caught things an older gcc
  didn't. To test with the same one: `docker run --rm -v $PWD:/w -w /w ubuntu:26.04 sh -c "apt-get update && apt-get install -y build-essential && make -C tests && ./tests/warthog_test shots"`.
- **Flaky tests:** tests that check a mission turn off the random MiG raids, the parked-aircraft tests put the
  save files back afterwards, and the Apache MiG test sets `migs_seed` / `weapons_seed`. Keep doing the same
  in new tests, so one test can't change the next one's result.

### Speed guard

Every screenshot in the robot test prints `TIME ... (N triangles sent)` and fails at 32,000 triangles
(`tests/test_main.c`, around line 124). On 2026-12-30 **`10_takeoff_roll` was about 31,900**, almost no
room left. Since 2026-12-31 it is about **24,500**: traffic jets, parked aircraft, other aircraft, trucks
and people that are wholly outside the view are no longer drawn (`scene_hidden_box()` in `scene.h`, used
by `traffic.c`, `flyers.c` and `game_draw_parked()` in `game.c`). The busiest picture is now
**`99_belly_wreck_walk`, about 27,100**. The screenshots of the robot test did not change (357 of 358
are pixel-for-pixel the same; the last one is the test log page). Anything new near the main base runway
(more buildings, parked jets, traffic) still has to be cheap, or something else has to get cheaper.

### Vita build (by hand)

Needs VitaSDK (`VITASDK` set). CI uses the `vitasdk/vitasdk` Docker image.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4               # makes build/warthog.vpk
```

If `vita-elf-create` fails, add `-DFS2D_PAD=3000` (or 9000, 20000): CI tries these by itself.

### PC build (by hand)

```sh
make -C pc                            # Linux build (needs libsdl2-dev), for trying it here
make -C pc win SDL2_MINGW=/path/to/SDL2-2.30.10/x86_64-w64-mingw32   # Warthog.exe with MinGW
```

### Releases (automatic)

- Push a branch and open a pull request. CI runs the Vita build, the robot tests and the PC build.
  Branches also replace one **"preview"** pre-release on GitHub, so a build can be tried before merging.
- When CI is green, merge to `main`. `build.yml` then publishes **Warthog v0.N** (marked "latest", with
  `warthog.vpk`), and `pc.yml` publishes **pc-v0.N** (with `Warthog-PC.zip`) when the change touched
  `src/`, `pc/` or `snd/`. Release notes come from the commit titles, so write clear ones.
- Odie views pictures in the chat, not on GitHub, so if you make preview pictures, mention where they are.

---

## 5. What is already built

Releases v0.1 to v0.90 (Vita) and pc-v0.1 to pc-v0.36 (PC), from 2026-12-19 to 2026-12-31:

- **Core flying (v0.1 to v0.48):** low-poly A-10 from bohmerang's model, boarding ladder, flight physics,
  ground handling and brakes, drawing on the Vita's graphics chip at 60 fps using all three CPU cores.
- **Weapons:** GAU-8 gun (louder than the engines, own volume slider), bombs, rockets, Mavericks, GBU-12s,
  AIM-9s, loadout screen, ground crew who refuel and rearm while you watch.
- **Cockpit:** close to the real A-10C, every switch clickable (armament, flight controls, countermeasures,
  electrics, oxygen, radio, fire handles, HMCS/NVG panel), CDU you can press, side screens, targeting pod
  with a live heat picture and gimbal limits, helmet sight (HMCS) to lock what you look at, night vision,
  rain on the canopy, canopy muffles engines and APU, round thumb menu, back-touchpad swipe zoom.
- **Campaign:** fictional Cold War gone hot against the Kessar Pact. Missions: close air support with a JTAC
  and smoke, helicopter escort, deep strike, combat rescue, convoy hunt, SAM hunt, airborne spotter, wingman
  rescue. Briefing, loadout, fly, land, debrief. A bending front line, war map with nine sectors and Pact
  attacks, the war can be won or lost, weather and time of day, forward airstrip, mission replay.
- **Life on base:** wake in the barracks, walk the base, drive the airfield car to the main base, walk into
  the briefing room, mess hall, hangar and Base Exchange (helmet colours and nose art for points). A busy
  base with other A-10s, trucks and people. Tower radio with clearances and a guided approach.
- **People and progress:** squadron of six named wingmen who level up and can go missing, pilot career with
  ranks, medals and a logbook across wars, nine training lessons.
- **Other aircraft:** flyable **F/A-18E Super Hornet** (with a supercarrier, its own digital cockpit and
  campaign sorties as Rhino 1) and flyable **AH-64D Apache** (AI front-seat gunner, campaign callsign
  Gunfighter 1). Both are parked at the main base: walk up and press X. Friendly AWACS, Hornets, Bronco,
  Black Hawks and a C-130 fly their own sorties; enemy MiGs attack all three of your aircraft.
- **World:** two maps, Talon Plains (main base Fort Talon) and Gull Coast (main base Gull Point Air Base),
  with hills, mountains, roads, villages, towns and cities.
- **Emergencies:** engine fires, two hydraulic systems, manual reversion, emergency gear, ejection and
  rescue, belly landings, visible damage.
- **Every aircraft starts cold and dark** on the ramp.
- **PC version:** Windows build with X52 and gamepad support, display settings, button remapping, finer
  PC models.
- **Testing aids:** Settings > Test log on the Vita (frame times, memory, crashes, back-pad lines) written to
  `ux0:data/Warthog/test_log.txt`.

---

## 6. Next steps and known issues

Pick from the top. Ask Odie before starting anything big that isn't on this list.

1. **Nothing has been tried on a real Vita since v0.72.** The back-touchpad swipe zoom fix (v0.72) has never
   been checked on hardware, and v0.73 to v0.90 added a lot (F-18, Apache, towns, busy base). Ask Odie to try
   the newest release and send the Settings > Test log page or `test_log.txt`. Fix what it shows first.
2. **Frame rate margin is back, but keep watching it.** Off-screen traffic and aircraft are culled since
   2026-12-31, so `10_takeoff_roll` fell from about 31,900 to about 24,500 triangles. The busiest picture is
   now `99_belly_wreck_walk` at about 27,100 of 32,000. Check the top of the `TIME` list before adding
   anything to the main base.
3. **The PC version has never run on real Windows or a real X52.** It is only tested in CI (Linux screenshots
   and a cross-compiled .exe). Ask Odie to try the newest `Warthog-PC.zip` and report what breaks.
4. **Your wingman is always an A-10**, even when you fly the F-18 or the Apache. A matching wingman (a second
   Hornet or Apache) would fit better.
5. **The README's first lines are out of date** ("The first flyable version is being built on a branch").
   Replace them with a short summary of the game and how to install it.
6. **A stray test program is in the repo:** `tests/fs2d_test` (a Linux binary from the first commit, not
   rebuilt since). It could be removed and added to `.gitignore`. Ask Odie first.
7. **Old branches and the preview release are still on GitHub.** About 100 feature branches remain, most
   already merged. These were named safe to delete: `tmp-fetch-sounds`, `a10-blocky` (and the "preview"
   pre-release it made), `hmcs-from-first-thread`, `self-hosted-runner` (closed draft PR #94). Don't delete
   anything without Odie's OK.
8. **Test flakiness:** see "Flaky tests" in section 4. If a test passes on your machine and fails in CI,
   suspect test order, random seeds, or the newer gcc first.

There were no open issues or pull requests on GitHub when this was written.

---

## 7. Prompt to paste into Freebuff

Odie can paste this to start a new session:

```text
You are picking up my PS Vita flight sim, Warthog, in the GitHub repo erinthegato/warthog.
Before you change anything, read HANDOFF.md at the top of the repo, then README.md.
Follow every rule in section 1 of HANDOFF.md (60 fps on the Vita, no ElevenLabs, keep the
bohmerang model credit and never sell the game, no paid items, merge and release when CI is green).
Then tell me in plain words, for a beginner, which next step from section 6 you will do first
and why, and wait for my OK before you start.
```
