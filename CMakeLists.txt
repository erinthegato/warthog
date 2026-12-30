cmake_minimum_required(VERSION 3.16)

# Use the VitaSDK compiler instead of your computer's normal one.
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(DEFINED ENV{VITASDK})
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain file")
  else()
    message(FATAL_ERROR "Please install VitaSDK and set the VITASDK environment variable (see README.md).")
  endif()
endif()

project(WARTHOG C)
include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)

set(VITA_APP_NAME "Warthog A-10")
set(VITA_TITLEID  "WRTH00001")
# the app version (like 00.03) comes from the build; plain builds are 00.01
set(FS2D_APP_VER "00.01" CACHE STRING "Vita app version, NN.NN")
set(FS2D_GAME_VER "dev" CACHE STRING "version shown on the title screen")
set(FS2D_PAD "0" CACHE STRING "bytes of padding after the code (works around a vita-elf-create layout error)")
set(VITA_VERSION  "${FS2D_APP_VER}")

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -O2 -ffast-math -Wall -Wno-format-truncation -DGAME_VERSION=\\\"${FS2D_GAME_VER}\\\" -DFS2D_PAD=${FS2D_PAD} -DR3D_GPU")

add_executable(${PROJECT_NAME}
  src/plat_vita.c
  src/gfx.c
  src/world.c
  src/planes.c
  src/env.c
  src/sim.c
  src/game.c
  src/view.c
  src/r3d.c
  src/r3d_gxm.c
  src/tex.c
  src/mesh.c
  src/scene.c
  src/model.c
  src/cockpit.c
  src/ui.c
  src/audio.c
  src/a10_data.c
  src/f18_data.c
  src/ah64_data.c
  src/heli.c
  src/gunner.c
  src/carrier.c
  src/weapons.c
  src/eject.c
  src/migs.c
  src/tgp.c
  src/hmcs.c
  src/backswipe.c
  src/panels.c
  src/cdu.c
  src/campaign.c
  src/training.c
  src/radio.c
  src/tower.c
  src/roster.c
    src/career.c
    src/emerg.c
  src/crew.c
  src/traffic.c
  src/flyers.c
  src/rooms.c
  src/exchange.c
  src/rain.c
  src/damage.c
  src/tanker.c
  src/fob.c
  src/towns.c
  src/replay.c
  src/testlog.c
)

target_include_directories(${PROJECT_NAME} PRIVATE src)

target_link_libraries(${PROJECT_NAME}
  vita2d
  vitashark
  SceShaccCgExt
  taihen_stub_weak
  SceShaccCg_stub_weak
  SceDisplay_stub
  SceGxm_stub
  SceSysmodule_stub
  SceCtrl_stub
  SceTouch_stub
  ScePgf_stub
  ScePvf_stub
  SceCommonDialog_stub
  SceAppMgr_stub
  SceAppUtil_stub
  SceAudio_stub
  ScePower_stub
  SceLibKernel_stub
  freetype
  png
  jpeg
  z
  m
  c
)

vita_create_self(eboot.bin ${PROJECT_NAME} UNSAFE)
vita_create_vpk(warthog.vpk ${VITA_TITLEID} eboot.bin
  VERSION ${VITA_VERSION}
  NAME ${VITA_APP_NAME}
  FILE sce_sys/icon0.png sce_sys/icon0.png
  FILE sce_sys/livearea/contents/bg.png sce_sys/livearea/contents/bg.png
  FILE sce_sys/livearea/contents/startup.png sce_sys/livearea/contents/startup.png
  FILE sce_sys/livearea/contents/template.xml sce_sys/livearea/contents/template.xml
  FILE snd/airfield.ogg snd/airfield.ogg
  FILE snd/gun.ogg snd/gun.ogg
  FILE snd/gun_hit.ogg snd/gun_hit.ogg
  FILE snd/rocket.ogg snd/rocket.ogg
  FILE snd/missile.ogg snd/missile.ogg
  FILE snd/release.ogg snd/release.ogg
  FILE snd/explosion.ogg snd/explosion.ogg
  FILE snd/speed_brake.ogg snd/speed_brake.ogg
  FILE snd/apu.ogg snd/apu.ogg
  FILE snd/canopy.ogg snd/canopy.ogg
  FILE snd/click_button.ogg snd/click_button.ogg
  FILE snd/click_knob.ogg snd/click_knob.ogg
  FILE snd/click_toggle.ogg snd/click_toggle.ogg
  FILE snd/eng_start.ogg snd/eng_start.ogg
  FILE snd/eng_stop.ogg snd/eng_stop.ogg
  FILE snd/engine.ogg snd/engine.ogg
  FILE snd/engine_ext.ogg snd/engine_ext.ogg
  FILE snd/caution.ogg snd/caution.ogg
  FILE snd/v_stall.ogg snd/v_stall.ogg
  FILE snd/v_pull_up.ogg snd/v_pull_up.ogg
  FILE snd/v_low_fuel.ogg snd/v_low_fuel.ogg
  FILE snd/v_engine_out.ogg snd/v_engine_out.ogg
  FILE snd/flaps.ogg snd/flaps.ogg
  FILE snd/ap_off.ogg snd/ap_off.ogg
  FILE snd/cabin.ogg snd/cabin.ogg
  FILE snd/crash.ogg snd/crash.ogg
  FILE snd/footstep.ogg snd/footstep.ogg
  FILE snd/gear.ogg snd/gear.ogg
  FILE snd/music_title.ogg snd/music_title.ogg
  FILE snd/rain.ogg snd/rain.ogg
  FILE snd/stall.ogg snd/stall.ogg
  FILE snd/thunder.ogg snd/thunder.ogg
  FILE snd/touchdown.ogg snd/touchdown.ogg
  FILE snd/wind.ogg snd/wind.ogg
  FILE snd/car.ogg snd/car.ogg
  FILE snd/rush.ogg snd/rush.ogg
  FILE snd/gear_air.ogg snd/gear_air.ogg
  FILE snd/hydraulic.ogg snd/hydraulic.ogg
  FILE snd/gear_lock.ogg snd/gear_lock.ogg
  FILE snd/radio.ogg snd/radio.ogg
  FILE snd/radio_on.ogg snd/radio_on.ogg
  FILE snd/radio_off.ogg snd/radio_off.ogg
  FILE snd/scrape.ogg snd/scrape.ogg
  FILE snd/mig.ogg snd/mig.ogg
  FILE snd/growl.ogg snd/growl.ogg
  FILE snd/tone.ogg snd/tone.ogg
  FILE snd/rotor.ogg snd/rotor.ogg
  FILE snd/pump.ogg snd/pump.ogg
  FILE snd/voice_calm.ogg snd/voice_calm.ogg
  FILE snd/voice_urgent.ogg snd/voice_urgent.ogg
  FILE snd/voice_deep.ogg snd/voice_deep.ogg
  FILE snd/eject.ogg snd/eject.ogg
  FILE snd/chute.ogg snd/chute.ogg
  FILE snd/ah_rotor.ogg snd/ah_rotor.ogg
  FILE snd/chaingun.ogg snd/chaingun.ogg
  FILE snd/hellfire.ogg snd/hellfire.ogg
)
