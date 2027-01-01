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
  src/b1b.c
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
  src/radio_voice.c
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
  src/war.c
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
  FILE snd/rv_anvil_goodluck.ogg snd/rv_anvil_goodluck.ogg
  FILE snd/rv_anvil_welcome.ogg snd/rv_anvil_welcome.ogg
  FILE snd/rv_atis_runway.ogg snd/rv_atis_runway.ogg
  FILE snd/rv_atis_weather_clear.ogg snd/rv_atis_weather_clear.ogg
  FILE snd/rv_atis_weather_fog.ogg snd/rv_atis_weather_fog.ogg
  FILE snd/rv_atis_weather_rain.ogg snd/rv_atis_weather_rain.ogg
  FILE snd/rv_flares.ogg snd/rv_flares.ogg
  FILE snd/rv_hawg_eyes.ogg snd/rv_hawg_eyes.ogg
  FILE snd/rv_hawg_hot.ogg snd/rv_hawg_hot.ogg
  FILE snd/rv_hawg_hot_away.ogg snd/rv_hawg_hot_away.ogg
  FILE snd/rv_hawg_near_troops.ogg snd/rv_hawg_near_troops.ogg
  FILE snd/rv_hawg_nothing.ogg snd/rv_hawg_nothing.ogg
  FILE snd/rv_hawg_ready.ogg snd/rv_hawg_ready.ogg
  FILE snd/rv_jolly_going.ogg snd/rv_jolly_going.ogg
  FILE snd/rv_jolly_holding.ogg snd/rv_jolly_holding.ogg
  FILE snd/rv_jolly_onboard.ogg snd/rv_jolly_onboard.ogg
  FILE snd/rv_jolly_onway.ogg snd/rv_jolly_onway.ogg
  FILE snd/rv_jtac_cease.ogg snd/rv_jtac_cease.ogg
  FILE snd/rv_jtac_contact.ogg snd/rv_jtac_contact.ogg
  FILE snd/rv_jtac_done.ogg snd/rv_jtac_done.ogg
  FILE snd/rv_jtac_good0.ogg snd/rv_jtac_good0.ogg
  FILE snd/rv_jtac_good1.ogg snd/rv_jtac_good1.ogg
  FILE snd/rv_jtac_good2.ogg snd/rv_jtac_good2.ogg
  FILE snd/rv_jtac_good3.ogg snd/rv_jtac_good3.ogg
  FILE snd/rv_jtac_green.ogg snd/rv_jtac_green.ogg
  FILE snd/rv_jtac_marking.ogg snd/rv_jtac_marking.ogg
  FILE snd/rv_jtac_missile.ogg snd/rv_jtac_missile.ogg
  FILE snd/rv_jtac_standing.ogg snd/rv_jtac_standing.ogg
  FILE snd/rv_jtac_still.ogg snd/rv_jtac_still.ogg
  FILE snd/rv_jtac_tanks.ogg snd/rv_jtac_tanks.ogg
  FILE snd/rv_lift_clear.ogg snd/rv_lift_clear.ogg
  FILE snd/rv_lift_down.ogg snd/rv_lift_down.ogg
  FILE snd/rv_lift_going.ogg snd/rv_lift_going.ogg
  FILE snd/rv_lift_hit_bad.ogg snd/rv_lift_hit_bad.ogg
  FILE snd/rv_lift_holding.ogg snd/rv_lift_holding.ogg
  FILE snd/rv_lift_lifting.ogg snd/rv_lift_lifting.ogg
  FILE snd/rv_lift_lz_hot.ogg snd/rv_lift_lz_hot.ogg
  FILE snd/rv_lift_ready.ogg snd/rv_lift_ready.ogg
  FILE snd/rv_lift_taking_fire.ogg snd/rv_lift_taking_fire.ogg
  FILE snd/rv_lift_touchdown.ogg snd/rv_lift_touchdown.ogg
  FILE snd/rv_lion_bingo.ogg snd/rv_lion_bingo.ogg
  FILE snd/rv_lion_cover.ogg snd/rv_lion_cover.ogg
  FILE snd/rv_lion_fox.ogg snd/rv_lion_fox.ogg
  FILE snd/rv_lion_overhead.ogg snd/rv_lion_overhead.ogg
  FILE snd/rv_lion_splash.ogg snd/rv_lion_splash.ogg
  FILE snd/rv_lion_splash2.ogg snd/rv_lion_splash2.ogg
  FILE snd/rv_lion_unable.ogg snd/rv_lion_unable.ogg
  FILE snd/rv_magic_bandit1.ogg snd/rv_magic_bandit1.ogg
  FILE snd/rv_magic_bandits.ogg snd/rv_magic_bandits.ogg
  FILE snd/rv_magic_bingo.ogg snd/rv_magic_bingo.ogg
  FILE snd/rv_magic_bunkers.ogg snd/rv_magic_bunkers.ogg
  FILE snd/rv_magic_bunkers_done.ogg snd/rv_magic_bunkers_done.ogg
  FILE snd/rv_magic_cease.ogg snd/rv_magic_cease.ogg
  FILE snd/rv_magic_clean.ogg snd/rv_magic_clean.ogg
  FILE snd/rv_magic_closed.ogg snd/rv_magic_closed.ogg
  FILE snd/rv_magic_convoy.ogg snd/rv_magic_convoy.ogg
  FILE snd/rv_magic_convoy_done.ogg snd/rv_magic_convoy_done.ogg
  FILE snd/rv_magic_convoy_road.ogg snd/rv_magic_convoy_road.ogg
  FILE snd/rv_magic_csar.ogg snd/rv_magic_csar.ogg
  FILE snd/rv_magic_dustoff.ogg snd/rv_magic_dustoff.ogg
  FILE snd/rv_magic_fob_trucks.ogg snd/rv_magic_fob_trucks.ogg
  FILE snd/rv_magic_grid.ogg snd/rv_magic_grid.ogg
  FILE snd/rv_magic_hawg_done.ogg snd/rv_magic_hawg_done.ogg
  FILE snd/rv_magic_helos1.ogg snd/rv_magic_helos1.ogg
  FILE snd/rv_magic_helos2.ogg snd/rv_magic_helos2.ogg
  FILE snd/rv_magic_helos_you1.ogg snd/rv_magic_helos_you1.ogg
  FILE snd/rv_magic_helos_you2.ogg snd/rv_magic_helos_you2.ogg
  FILE snd/rv_magic_home.ogg snd/rv_magic_home.ogg
  FILE snd/rv_magic_hq.ogg snd/rv_magic_hq.ogg
  FILE snd/rv_magic_launchers.ogg snd/rv_magic_launchers.ogg
  FILE snd/rv_magic_lion.ogg snd/rv_magic_lion.ogg
  FILE snd/rv_magic_lost.ogg snd/rv_magic_lost.ogg
  FILE snd/rv_magic_mig_fast1.ogg snd/rv_magic_mig_fast1.ogg
  FILE snd/rv_magic_mig_fast2.ogg snd/rv_magic_mig_fast2.ogg
  FILE snd/rv_magic_mig_helo1.ogg snd/rv_magic_mig_helo1.ogg
  FILE snd/rv_magic_mig_helo2.ogg snd/rv_magic_mig_helo2.ogg
  FILE snd/rv_magic_missile.ogg snd/rv_magic_missile.ogg
  FILE snd/rv_magic_missile_team.ogg snd/rv_magic_missile_team.ogg
  FILE snd/rv_magic_nail.ogg snd/rv_magic_nail.ogg
  FILE snd/rv_magic_no_airfield.ogg snd/rv_magic_no_airfield.ogg
  FILE snd/rv_magic_no_tanker.ogg snd/rv_magic_no_tanker.ogg
  FILE snd/rv_magic_radar.ogg snd/rv_magic_radar.ogg
  FILE snd/rv_magic_sam.ogg snd/rv_magic_sam.ogg
  FILE snd/rv_magic_sam_done.ogg snd/rv_magic_sam_done.ogg
  FILE snd/rv_magic_sam_moved.ogg snd/rv_magic_sam_moved.ogg
  FILE snd/rv_magic_spot_armour.ogg snd/rv_magic_spot_armour.ogg
  FILE snd/rv_magic_spot_done.ogg snd/rv_magic_spot_done.ogg
  FILE snd/rv_magic_strip_dir.ogg snd/rv_magic_strip_dir.ogg
  FILE snd/rv_magic_tanker.ogg snd/rv_magic_tanker.ogg
  FILE snd/rv_magic_winchester.ogg snd/rv_magic_winchester.ogg
  FILE snd/rv_mig_bingo.ogg snd/rv_mig_bingo.ogg
  FILE snd/rv_mig_carrier.ogg snd/rv_mig_carrier.ogg
  FILE snd/rv_mig_helo_down.ogg snd/rv_mig_helo_down.ogg
  FILE snd/rv_mig_helo_trailing.ogg snd/rv_mig_helo_trailing.ogg
  FILE snd/rv_mig_helos_back.ogg snd/rv_mig_helos_back.ogg
  FILE snd/rv_mig_practice.ogg snd/rv_mig_practice.ogg
  FILE snd/rv_mig_practice_helo.ogg snd/rv_mig_practice_helo.ogg
  FILE snd/rv_mig_raid.ogg snd/rv_mig_raid.ogg
  FILE snd/rv_mig_splash.ogg snd/rv_mig_splash.ogg
  FILE snd/rv_mig_splash2.ogg snd/rv_mig_splash2.ogg
  FILE snd/rv_mig_spotted.ogg snd/rv_mig_spotted.ogg
  FILE snd/rv_mig_trailing.ogg snd/rv_mig_trailing.ogg
  FILE snd/rv_nail_nothing.ogg snd/rv_nail_nothing.ogg
  FILE snd/rv_nail_smoke.ogg snd/rv_nail_smoke.ogg
  FILE snd/rv_next_ahead.ogg snd/rv_next_ahead.ogg
  FILE snd/rv_next_aim.ogg snd/rv_next_aim.ogg
  FILE snd/rv_next_bombs.ogg snd/rv_next_bombs.ogg
  FILE snd/rv_next_bunkers.ogg snd/rv_next_bunkers.ogg
  FILE snd/rv_next_convoy.ogg snd/rv_next_convoy.ogg
  FILE snd/rv_next_cover.ogg snd/rv_next_cover.ogg
  FILE snd/rv_next_done.ogg snd/rv_next_done.ogg
  FILE snd/rv_next_finish.ogg snd/rv_next_finish.ogg
  FILE snd/rv_next_fuel.ogg snd/rv_next_fuel.ogg
  FILE snd/rv_next_green.ogg snd/rv_next_green.ogg
  FILE snd/rv_next_hud.ogg snd/rv_next_hud.ogg
  FILE snd/rv_next_jolly.ogg snd/rv_next_jolly.ogg
  FILE snd/rv_next_last.ogg snd/rv_next_last.ogg
  FILE snd/rv_next_lift.ogg snd/rv_next_lift.ogg
  FILE snd/rv_next_lost.ogg snd/rv_next_lost.ogg
  FILE snd/rv_next_low.ogg snd/rv_next_low.ogg
  FILE snd/rv_next_lz.ogg snd/rv_next_lz.ogg
  FILE snd/rv_next_mark.ogg snd/rv_next_mark.ogg
  FILE snd/rv_next_pilot.ogg snd/rv_next_pilot.ogg
  FILE snd/rv_next_rearm.ogg snd/rv_next_rearm.ogg
  FILE snd/rv_next_red.ogg snd/rv_next_red.ogg
  FILE snd/rv_next_refuel.ogg snd/rv_next_refuel.ogg
  FILE snd/rv_next_sam.ogg snd/rv_next_sam.ogg
  FILE snd/rv_next_search.ogg snd/rv_next_search.ogg
  FILE snd/rv_pilot_found.ogg snd/rv_pilot_found.ogg
  FILE snd/rv_pilot_smoke.ogg snd/rv_pilot_smoke.ogg
  FILE snd/rv_pilot_thanks.ogg snd/rv_pilot_thanks.ogg
  FILE snd/rv_shell_contact.ogg snd/rv_shell_contact.ogg
  FILE snd/rv_shell_contact2.ogg snd/rv_shell_contact2.ogg
  FILE snd/rv_shell_full.ogg snd/rv_shell_full.ogg
  FILE snd/rv_shell_movement.ogg snd/rv_shell_movement.ogg
  FILE snd/rv_shell_outside.ogg snd/rv_shell_outside.ogg
  FILE snd/rv_shell_precontact.ogg snd/rv_shell_precontact.ogg
  FILE snd/rv_shell_stabilized.ogg snd/rv_shell_stabilized.ogg
  FILE snd/rv_tw_airborne.ogg snd/rv_tw_airborne.ogg
  FILE snd/rv_tw_cancel.ogg snd/rv_tw_cancel.ogg
  FILE snd/rv_tw_check_gear.ogg snd/rv_tw_check_gear.ogg
  FILE snd/rv_tw_climbing.ogg snd/rv_tw_climbing.ogg
  FILE snd/rv_tw_continue.ogg snd/rv_tw_continue.ogg
  FILE snd/rv_tw_decision.ogg snd/rv_tw_decision.ogg
  FILE snd/rv_tw_four_busy.ogg snd/rv_tw_four_busy.ogg
  FILE snd/rv_tw_four_cleared.ogg snd/rv_tw_four_cleared.ogg
  FILE snd/rv_tw_four_nogear.ogg snd/rv_tw_four_nogear.ogg
  FILE snd/rv_tw_go_busy.ogg snd/rv_tw_go_busy.ogg
  FILE snd/rv_tw_go_gear.ogg snd/rv_tw_go_gear.ogg
  FILE snd/rv_tw_hold.ogg snd/rv_tw_hold.ogg
  FILE snd/rv_tw_inbound.ogg snd/rv_tw_inbound.ogg
  FILE snd/rv_tw_land.ogg snd/rv_tw_land.ogg
  FILE snd/rv_tw_lineup.ogg snd/rv_tw_lineup.ogg
  FILE snd/rv_tw_lineup_go.ogg snd/rv_tw_lineup_go.ogg
  FILE snd/rv_tw_mayday.ogg snd/rv_tw_mayday.ogg
  FILE snd/rv_tw_no_clearance.ogg snd/rv_tw_no_clearance.ogg
  FILE snd/rv_tw_radar.ogg snd/rv_tw_radar.ogg
  FILE snd/rv_tw_start.ogg snd/rv_tw_start.ogg
  FILE snd/rv_tw_takeoff.ogg snd/rv_tw_takeoff.ogg
  FILE snd/rv_tw_takeoff_clear.ogg snd/rv_tw_takeoff_clear.ogg
  FILE snd/rv_tw_talk.ogg snd/rv_tw_talk.ogg
  FILE snd/rv_tw_taxi.ogg snd/rv_tw_taxi.ogg
  FILE snd/rv_tw_taxi_ready.ogg snd/rv_tw_taxi_ready.ogg
  FILE snd/rv_tw_traffic_go.ogg snd/rv_tw_traffic_go.ogg
  FILE snd/rv_tw_traffic_land.ogg snd/rv_tw_traffic_land.ogg
  FILE snd/rv_tw_traffic_push.ogg snd/rv_tw_traffic_push.ogg
  FILE snd/rv_tw_traffic_takeoff.ogg snd/rv_tw_traffic_takeoff.ogg
  FILE snd/rv_tw_weather.ogg snd/rv_tw_weather.ogg
  FILE snd/rv_tw_welcome.ogg snd/rv_tw_welcome.ogg
  FILE snd/rv_wing_clear.ogg snd/rv_wing_clear.ogg
  FILE snd/rv_wing_eject.ogg snd/rv_wing_eject.ogg
  FILE snd/rv_wing_going.ogg snd/rv_wing_going.ogg
  FILE snd/rv_wing_hit.ogg snd/rv_wing_hit.ogg
  FILE snd/rv_wing_home.ogg snd/rv_wing_home.ogg
  FILE snd/rv_wing_landing.ogg snd/rv_wing_landing.ogg
  FILE snd/rv_wing_next.ogg snd/rv_wing_next.ogg
  FILE snd/rv_wing_no_targets.ogg snd/rv_wing_no_targets.ogg
  FILE snd/rv_wing_rejoin.ogg snd/rv_wing_rejoin.ogg
  FILE snd/rv_wing_rounds.ogg snd/rv_wing_rounds.ogg
  FILE snd/rv_wing_up.ogg snd/rv_wing_up.ogg
  FILE snd/rv_wing_winch.ogg snd/rv_wing_winch.ogg
  FILE snd/rv_wing_winch_stay.ogg snd/rv_wing_winch_stay.ogg
  FILE snd/rv_wing_winchester.ogg snd/rv_wing_winchester.ogg
  FILE snd/rv_you_again_tw.ogg snd/rv_you_again_tw.ogg
  FILE snd/rv_you_guided_cancel_tw.ogg snd/rv_you_guided_cancel_tw.ogg
  FILE snd/rv_you_guided_tw.ogg snd/rv_you_guided_tw.ogg
  FILE snd/rv_you_inbound_tw.ogg snd/rv_you_inbound_tw.ogg
  FILE snd/rv_you_next_tw.ogg snd/rv_you_next_tw.ogg
  FILE snd/rv_you_start_tw.ogg snd/rv_you_start_tw.ogg
  FILE snd/rv_you_takeoff_tw.ogg snd/rv_you_takeoff_tw.ogg
  FILE snd/rv_you_taxi_tw.ogg snd/rv_you_taxi_tw.ogg
  FILE snd/eject.ogg snd/eject.ogg
  FILE snd/chute.ogg snd/chute.ogg
  FILE snd/ah_rotor.ogg snd/ah_rotor.ogg
  FILE snd/chaingun.ogg snd/chaingun.ogg
  FILE snd/hellfire.ogg snd/hellfire.ogg
)
