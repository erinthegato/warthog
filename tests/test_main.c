#define _POSIX_C_SOURCE 200809L
/* test_main.c - plays the game automatically on a computer and saves screenshots.
 * Build and run with:  make -C tests && ./tests/warthog_test out_dir
 * It starts the A-10 by touching the cockpit switches, takes off, flies a circuit and lands. */
#include <math.h>
#include <dirent.h>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../src/testlog.h"
#include "../src/game.h"
#include "../src/heli.h"
#include "../src/gunner.h"
#include "../src/audio.h"
#include "../src/b1b.h"
#include "../src/cockpit.h"
#include "../src/cdu.h"
#include "../src/r3d.h"
#ifdef R3D_GPU
#include "../src/r3d_gpu.h"
#endif
#include "../src/weapons.h"
#include "../src/eject.h"
#include "../src/migs.h"
#include "../src/tgp.h"
#include "../src/hmcs.h"
#include "../src/campaign.h"
#include "../src/training.h"
#include "../src/radio.h"
#include "../src/radio_voice.h"
#include "../src/radio_voices_gen.h"
#include "../src/crew.h"
#include "../src/rooms.h"
#include "../src/tanker.h"
#include "../src/fob.h"
#include "../src/replay.h"
#include "../src/rain.h"
#include "../src/damage.h"
#include "../src/scene.h"
#include "../src/a10_data.h"
#include "../src/backswipe.h"
#include "../src/exchange.h"
#include "../src/carrier.h"
#include "../src/traffic.h"
#include "../src/flyers.h"
#include "../src/tower.h"
#include "../src/roster.h"
#include "../src/career.h"
#include "../src/emerg.h"
#include "../src/towns.h"

void soft_save_ppm(const char *path);
extern int soft_draw, soft_timing;
extern long soft_bad;
static const char *outdir = "/tmp/warthog_shots";
static int failures = 0;
static Input in;
static float sim_time = 0;

#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

static void frame(void)
{
    game_frame(&in, 1.0f / 60.0f);
    in.pressed = 0;
    in.tapped = 0;
    sim_time += 1.0f / 60.0f;
}

static void run(float secs) { for (int i = 0; i < (int)(secs * 60); i++) frame(); }
static void towns_test(void);

/* a new jet after a loss, then straight onto the runway with its engines running, as flights began
 * before the cold starts (cold_start_test checks the cold one on the ramp) */
static void new_jet(void) { game_recover(); game_place_ready(G.ac.type); }
static float wrapf(float a);
static void clear_toasts(void) { for (int i = 0; i < MAX_TOASTS; i++) G.toast[i].t = 0; }
static void press(unsigned b) { in.pressed |= b; in.held |= b; frame(); in.held &= ~b; frame(); }
static void hold(unsigned b, float secs) { in.pressed |= b; in.held |= b; run(secs); in.held &= ~b; }
static void tap(float x, float y) { in.tapped = 1; in.touching = 1; in.tx = x; in.ty = y; frame(); in.touching = 0; frame(); }

/* a button of the round menu in the bottom right corner: open its rings, then tap the button
   (HB_*). One this screen hasn't: the rings just close again */
static void tap_hud_id(int id)
{
    float hx, hy, x, y;
    ui_hub_pos(&hx, &hy);
    if (!ui_ring_open()) tap(hx, hy);
    if (ui_hud_item_pos(id, &x, &y)) tap(x, y);
    else tap(hx, hy);
}
static void tap_hud(int i) { tap_hud_id(i + 1); }   /* 0 CAM 1 TIME 2 WALK 3 MAP 4 MENU 5 NVG 6 ARM */

/* speed test (WARTHOG_TIMING=frames): at every screenshot, draw the same picture this many times
   and print how long one picture takes. It only draws, so the flight goes on the same way. */
static int timing_frames;
static double timing_total;
static int timing_scenes;
static void time_scene(const char *name)
{
    if (timing_frames <= 0) return;
    struct timespec t0, t1;
    soft_draw = 1; soft_timing = 1;
    game_draw(); gfx_end();   /* warm up: terrain pieces get built once */
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (int i = 0; i < timing_frames; i++) { game_draw(); gfx_end(); }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    soft_timing = 0; soft_draw = 0;
    double ms = ((t1.tv_sec - t0.tv_sec) * 1e3 + (t1.tv_nsec - t0.tv_nsec) / 1e6) / timing_frames;
    timing_total += ms; timing_scenes++;
    printf("  TIME %-28s %7.3f ms  (%d triangles sent, %d drawn)\n", name, ms, r3d_stat_tris, r3d_stat_drawn);
}

static void snap(const char *name)
{
    char p[256];
    time_scene(name);
    soft_bad = 0; soft_draw = 1; frame(); soft_draw = 0;
    if (soft_bad) printf("  %s: %ld broken triangles\n", name, soft_bad);
    CHECK(soft_bad == 0, "%s has broken triangles", name);
    /* speed guard: the busiest pictures (rain, fog, rooms, replay, crash) send about 22,000
       triangles and the real Vita holds 60 fps there; stay well under 32,000 */
    CHECK(r3d_stat_tris < 32000, "%s sends too many triangles for 60 fps on the Vita (%d)", name, r3d_stat_tris);
    snprintf(p, sizeof p, "%s/%s.ppm", outdir, name);
    soft_save_ppm(p);
}


/* the AH-64D's flight model on its own (no pictures): lift-off, hover, forward flight, landing */
static float heli_fly(Aircraft *a, Controls *c, float secs, float *max_tq)
{
    for (int i = 0; i < (int)(secs * 60); i++) {
        ac_step(a, 1 / 60.0f, c, &G.env);
        if (max_tq && heli_torque() > *max_tq) *max_tq = heli_torque();
        if (a->crashed) break;
    }
    return (float)(a->y - PLANES[a->type].gear_h - world_height(a->x, a->z));
}

static void heli_physics_test(const Airport *ap)
{
    printf("apache flight model\n");
    static Aircraft h;
    Aircraft *a = &h;
    Controls c = {0};
    ac_init(a, PLANE_AH64, ap->x, ap->z, ap->hdg);
    a->assist = 1;
    a->throttle = 0.5f;
    float agl = heli_fly(a, &c, 3, NULL);
    printf("  on the pad: %.2f m, Nr %.0f%%, torque %.0f%%, pitch %.1f deg\n", agl, heli_nr() * 100, heli_torque() * 100, a->pitch * 57.3f);
    CHECK(a->on_ground && !a->crashed && fabsf(heli_nr() - 1) < 0.02f, "the Apache sits on the pad with the rotor turning");
    /* collective up: off it goes */
    a->throttle = 1.0f;
    float tq = 0;
    agl = heli_fly(a, &c, 4, &tq);
    printf("  lever up 4 s: %.1f m up, climbing %.1f m/s, max torque %.0f%%\n", agl, a->vs, tq * 100);
    CHECK(!a->on_ground && agl > 10 && !a->crashed, "collective up lifts it off (%.1f m)", agl);
    CHECK(tq < 1.02f, "easy flying keeps the torque under 100%% (%.0f%%)", tq * 100);
    /* lever in the middle: it holds the height, stick let go: it hovers */
    a->throttle = 0.5f;
    heli_fly(a, &c, 6, NULL);
    double y0 = a->y;
    agl = heli_fly(a, &c, 6, NULL);
    printf("  hover: %.1f m up, height moved %.2f m in 6 s, ground speed %.2f m/s, torque %.0f%%\n", agl, a->y - y0, ac_speed(a), heli_torque() * 100);
    CHECK(fabs(a->y - y0) < 1.5 && ac_speed(a) < 1.0f, "lever and stick in the middle: it hovers in place");
    CHECK(heli_torque() > 0.5f && heli_torque() < 0.9f, "hovering takes about two thirds torque (%.0f%%)", heli_torque() * 100);
    CHECK(heli_hovering(), "the hover hold says it's holding");
    /* stick forward: it speeds up to cruise */
    c.pitch = -0.6f;
    heli_fly(a, &c, 10, NULL);
    c.pitch = 0;
    float top = 0;
    tq = 0;
    for (int k = 0; k < 20; k++) { heli_fly(a, &c, 1, &tq); if (ac_speed(a) > top) top = ac_speed(a); }
    agl = heli_fly(a, &c, 0, NULL);
    printf("  stick forward: %.0f m/s (%.0f knots), %.0f m up, pitch %.1f deg, torque %.0f%%\n", top, top * 1.944f, agl, a->pitch * 57.3f, heli_torque() * 100);
    CHECK(top > 35 && top < 95 && !a->crashed && agl > 3, "stick forward flies it along at speed (%.0f m/s)", top);
    /* a turn: stick right, it banks and turns */
    float h0 = a->heading;
    c.roll = 0.6f;
    heli_fly(a, &c, 4, NULL);
    c.roll = 0;
    heli_fly(a, &c, 2, NULL);
    float dh = a->heading - h0;
    while (dh > 3.14159f) dh -= 6.28318f;
    while (dh < -3.14159f) dh += 6.28318f;
    printf("  turn: heading moved %.0f deg, bank now %.1f deg\n", dh * 57.3f, a->bank * 57.3f);
    CHECK(dh > 0.3f && fabsf(a->bank) < 0.1f && !a->crashed, "stick right turns it right, and it levels off");
    /* stick back to slow down, then let go: it stops and hovers */
    c.pitch = 0.5f;
    heli_fly(a, &c, 6, NULL);
    c.pitch = 0;
    for (int k = 0; k < 40 && ac_speed(a) > 0.5f; k++) heli_fly(a, &c, 1, NULL);
    printf("  slowed and let go: %.2f m/s, %.1f m up\n", ac_speed(a), heli_fly(a, &c, 0, NULL));
    CHECK(ac_speed(a) < 1.0f && !a->crashed, "let go at low speed, it stops and hovers (%.1f m/s)", ac_speed(a));
    /* collective down: it settles onto the ground gently */
    a->throttle = 0.0f;
    float min_vs = 0;
    for (int i = 0; i < 60 * 60 && !a->on_ground && !a->crashed; i++) {
        ac_step(a, 1 / 60.0f, &c, &G.env);
        if (a->vs < min_vs) min_vs = a->vs;
    }
    printf("  lever down: landed %s, touchdown %.2f m/s, fastest descent %.1f m/s\n", a->on_ground ? "yes" : "no", a->touchdown_vs, min_vs);
    CHECK(a->on_ground && !a->crashed && a->touchdown_vs > -1.5f, "lever down sets it down gently (%.2f m/s)", a->touchdown_vs);
    heli_fly(a, &c, 3, NULL);
    CHECK(a->on_ground && !a->crashed, "it stays down on the ground");

    /* easy flying off: the lever is the collective itself, the stick turns it */
    ac_init(a, PLANE_AH64, ap->x, ap->z, ap->hdg);
    a->assist = 0;
    a->throttle = 0.75f;
    heli_fly(a, &c, 3, NULL);
    agl = heli_fly(a, &c, 0, NULL);
    printf("  realistic, lever 75%%: %.1f m up, torque %.0f%%, Nr %.0f%%, yaw rate %.2f\n", agl, heli_torque() * 100, heli_nr() * 100, a->rate[2]);
    CHECK(!a->on_ground && !a->crashed, "realistic: raising the lever lifts it off");
    /* more pull than the engines can give: the rotor slows */
    a->throttle = 1.0f;
    heli_fly(a, &c, 3, NULL);
    printf("  realistic, lever full: climbing %.1f m/s, ", a->vs);
    printf("torque %.0f%%, Nr %.0f%%, warnings %d\n", heli_torque() * 100, heli_nr() * 100, heli_warn());
    CHECK(heli_warn() & (HW_TORQUE | HW_LOW_RPM), "pulling the lever all the way overtorques the engines");
    /* engines out: lever down, the rotor keeps turning in the descent (autorotation) */
    a->eng_state[0] = a->eng_state[1] = SYS_OFF;
    a->engine_on = 0;
    a->throttle = 0.1f;
    heli_fly(a, &c, 2, NULL);
    printf("  engines out, lever down: Nr %.0f%%, falling %.1f m/s\n", heli_nr() * 100, a->vs);
}


/* the B-1B Lancer from the main menu: cold on the ramp, started, the swing wing and the weapon bay,
 * ready on the main base runway, in flight on autopilot, and the walkable cockpit and cabin */
static int look_tap(int act);
static void look(float yaw, float pit);
static void b1b_test(void)
{
    printf("b1b\n");
    int assist0 = G.set.assist;
    G.set.assist = 0;
    Aircraft *a = &G.ac;
    game_enter_title();
    run(0.2f);
    int r = ui_title_row("B-1B Lancer");
    CHECK(r >= 0, "the main menu should have a B-1B Lancer row");
    if (r < 0) return;
    clear_toasts();
    tap(SCREEN_W / 2, 148 + r * 30 + 15);
    run(0.5f);
    CHECK(G.mode == M_FLY && G.practice == PR_B1B && a->type == PLANE_B1B, "B-1B Lancer puts you in the B-1B (mode %d type %d)", G.mode, a->type);
    if (a->type != PLANE_B1B) return;
    CHECK(a->on_ground && a->eng_state[0] == SYS_OFF && a->eng_state[1] == SYS_OFF && !panels_dc(a),
          "the B-1B waits cold and dark on the ramp");
    G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE; G.chase_hdg = a->heading;
    run(1);
    snap("354_b1b_cold_ramp");
    game_action(ACT_ENGINE, 0);
    float t = 0;
    while (t < 200 && !(a->eng_state[0] == SYS_RUN && a->eng_state[1] == SYS_RUN && !G.autostart)) { frame(); t += 1.0f / 60; }
    printf("  B-1B start-up: %.0f s\n", t);
    CHECK(a->eng_state[0] == SYS_RUN && a->eng_state[1] == SYS_RUN, "START brings the B-1B's engines up (%.0f s)", t);
    CHECK(a->on_ground && ac_speed(a) < 0.5f, "the B-1B stays put on the ramp while it starts");
    /* swing wing and weapon bay */
    float sw0 = b1b_sweep_deg();
    b1b_reset();
    game_action(ACT_B1_SWEEP, 1);
    CHECK(b1b_sweep_deg() > sw0, "the wing sweep lever sweeps the wings (%.1f -> %.1f deg)", sw0, b1b_sweep_deg());
    game_action(ACT_B1_BAY, 0);
    CHECK(b1b_bay_open(), "the weapon bay switch opens the bay doors");
    game_action(ACT_B1_BAY, 0);
    CHECK(!b1b_bay_open(), "and closes them again");
    b1b_reset();
    /* ready on the main base runway */
    game_place_ready(PLANE_B1B);
    run(0.6f);
    Airport ap;
    world_start_airport(&ap);
    double along, across;
    airport_local(&ap, a->x, a->z, &along, &across);
    printf("  B-1B runway: %.0f m long, needs %.0f m, at %.0f along %.0f across\n", ap.len, PLANES[PLANE_B1B].runway_need, along, across);
    CHECK(a->type == PLANE_B1B && a->on_ground && !a->crashed && a->eng_state[0] == SYS_RUN, "the B-1B sits ready on the main base runway");
    CHECK(ap.len >= PLANES[PLANE_B1B].runway_need, "the main base runway is long enough for the B-1B (%.0f m)", ap.len);
    G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE; G.chase_hdg = a->heading;
    run(1);
    snap("354_b1b_runway_chase");
    G.cam = CAM_ORBIT; G.cam_shown = CAM_ORBIT;
    run(0.6f);
    snap("354_b1b_orbit");
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    run(0.4f);
    snap("354_b1b_cockpit");
    /* in flight on autopilot: walk the cockpit and cabin */
    a->on_ground = 0; a->park_brake = 0; a->gear_down = 0; a->gear = 0; a->flaps = 0;
    a->y = world_height(a->x, a->z) + 900;
    rot_from_hpb(a->rot, a->heading, 0, 0);
    memset(a->rate, 0, sizeof a->rate);
    for (int k = 0; k < 3; k++) a->vel[k] = a->rot[6 + k] * 250;
    a->throttle = 0.7f; a->ap_on = 0;
    ac_ap_engage(a, 1);
    run(0.5f);
    CHECK(!a->on_ground && a->ap_on && game_can_walk(), "in flight on autopilot the B-1B can be walked");
    game_start_walk();
    run(0.3f);
    CHECK(G.mode == M_CABIN, "X in flight opens the walkable cockpit (mode %d)", G.mode);
    snap("354_b1b_cabin_pilot");
    G.cab_x = 0; G.cab_z = 12.2f; G.cab_yaw = 0; G.look_pitch = 0;
    run(0.3f);
    snap("354_b1b_cabin_back");
    G.cab_x = 0; G.cab_z = 16.0f; G.cab_yaw = 0;
    run(0.3f);
    CHECK(G.walk_target == WT_PLANE && strstr(G.walk_prompt, "cockpit") != NULL, "near the front of the cabin: '%s'", G.walk_prompt);
    press(BTN_CROSS);
    run(0.3f);
    CHECK(G.mode == M_FLY, "X goes back to the cockpit (mode %d)", G.mode);
    /* the AI copilot: flight control from his seat panel, time skip, find targets, mark what I see */
    {
        b1b_copilot_set_fly(0);
        ac_ap_engage(a, 0);
        a->on_ground = 0; a->park_brake = 0; a->gear_down = 0; a->gear = 0; a->flaps = 0;
        a->y = world_height(a->x, a->z) + 900;
        rot_from_hpb(a->rot, a->heading, 0, 0);
        memset(a->rate, 0, sizeof a->rate);
        for (int k = 0; k < 3; k++) a->vel[k] = a->rot[6 + k] * 250;
        a->throttle = 0.7f; a->ap_alt = (float)a->y; a->ap_spd = 220.0f; a->ap_hdg = a->heading;
        G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT; G.look_yaw = 0; G.look_pitch = 0;
        run(0.3f);
        float cpx, cpy;
        int has_btns = cockpit_find_action(ACT_B1_CPFLY, &cpx, &cpy) && cockpit_find_action(ACT_B1_CPFIND, &cpx, &cpy) && cockpit_find_action(ACT_B1_CPMARK, &cpx, &cpy);
        CHECK(has_btns, "the co-pilot panel has the FLY, FIND and MARK buttons");
        look_tap(ACT_B1_CPFLY);
        run(0.2f);
        CHECK(b1b_copilot_flying() && a->ap_on, "tapping FLY on the co-pilot's panel hands him flight control (%d, %d)", b1b_copilot_flying(), a->ap_on);
        look(0, 0);
        run(0.2f);
        float alt0 = (float)a->y, hdg0 = a->heading;
        run(4.0f);
        CHECK(!a->crashed && fabsf((float)a->y - alt0) < 150.0f && fabsf(wrapf(a->heading - hdg0)) < 0.25f,
              "the copilot holds height and heading (%.0f m, hdg %.0f)", (float)a->y - alt0, a->heading * 57.29578f);
        snap("355_b1b_copilot_flying");
        game_tc_next();
        CHECK(G.tc_idx > 0 && game_tc() > 1.0f, "time speed-up works while the copilot flies (level %d, x%.0f)", G.tc_idx, game_tc());
        float alt1 = (float)a->y;
        run(0.5f);
        CHECK(!a->crashed && a->ap_on && (float)a->y > alt1 - 50.0f, "the B-1B keeps flying safely at speed-up (alt %.0f)", (float)a->y);
        snap("355_b1b_copilot_time_skip");
        game_action(ACT_B1_CPFLY, 0);
        CHECK(!b1b_copilot_flying() && !a->ap_on && G.tc_idx == 0, "taking the controls back is instant, and time speed-up stops (%d, %d, %d)",
              b1b_copilot_flying(), a->ap_on, G.tc_idx);
        game_tc_next();
        CHECK(G.tc_idx == 0, "time speed-up does not work when the player flies the B-1B (%d)", G.tc_idx);
        /* the copilot finds and marks targets, and locks the nearest */
        const Target *tl;
        int n = weapons_targets(&tl);
        for (int i = 0; i < n; i++) if (tl[i].alive && !tl[i].side) weapons_target(i)->marked = 0;
        weapons_set_lock(-1);
        game_action(ACT_B1_CPFIND, 0);
        int marked = 0;
        weapons_targets(&tl);
        for (int i = 0; i < n; i++) if (tl[i].alive && !tl[i].side && tl[i].marked) marked++;
        CHECK(weapons_lock() >= 0 && marked >= 1 && marked <= 3, "the copilot marks up to 3 targets and locks the nearest (lock %d, marked %d)", weapons_lock(), marked);
        snap("355_b1b_copilot_targets");
        /* the copilot marks the target the player is looking at */
        weapons_set_lock(-1);
        int want = -1;
        double bd = 1e18;
        for (int i = 0; i < n; i++) {
            if (!tl[i].alive || tl[i].side || tl[i].hidden) continue;
            double d = world_dist(a->x, a->z, tl[i].x, tl[i].z);
            if (d > 100.0 && d < bd) { bd = d; want = i; }
        }
        if (want >= 0) {
            double dx = tl[want].x - a->x, dy = tl[want].y + 1.0 - a->y, dz = tl[want].z - a->z;
            double l = sqrt(dx * dx + dy * dy + dz * dz);
            G.view.x = a->x; G.view.y = a->y; G.view.z = a->z;
            G.view.fwd[0] = (float)(dx / l); G.view.fwd[1] = (float)(dy / l); G.view.fwd[2] = (float)(dz / l);
            game_action(ACT_B1_CPMARK, 0);
            CHECK(weapons_lock() == want && weapons_target(want)->marked, "the copilot marks the target in the player's view (lock %d, want %d)", weapons_lock(), want);
        }
        /* the copilot buttons are in the round menu too */
        float bx, by;
        CHECK(ui_hud_item_pos(HB_B1_CP, &bx, &by) && ui_hud_item_pos(HB_B1_FIND, &bx, &by) && ui_hud_item_pos(HB_B1_MARK, &bx, &by),
              "the copilot buttons are in the round menu");
        b1b_copilot_set_fly(0);
        ac_ap_engage(a, 0);
        G.tc_idx = 0;
        clear_toasts();
    }
    G.set.assist = assist0;
    clear_toasts();
}

/* the AH-64D from the main menu: on the runway with the rotor turning, lift off, hover, pictures */
static int tap_action(int act);
static void tap_osb(int i);
static void file_gone(const char *name);
static void apache_cockpit_test(void);
static void apache_pod_test(void);
static void apache_gunner_test(void);
static void apache_test(void)
{
    printf("apache\n");
    int assist0 = G.set.assist;
    G.set.assist = 0;   /* easy flying */
    file_gone("save.bin");   /* no old save: the practice world is the fixed one, the same every run */
    G.mode = M_TITLE;
    run(0.2f);
    int r = ui_title_row("Apache (AH-64D)");
    CHECK(r >= 0, "the main menu should have an Apache row");
    if (r < 0) return;
    clear_toasts();
    tap(SCREEN_W / 2, 148 + r * 30 + 15);
    run(0.5f);
    Aircraft *a = &G.ac;
    CHECK(G.mode == M_FLY && G.practice == PR_APACHE && a->type == PLANE_AH64, "Apache should put you in the AH-64D (mode %d type %d)", G.mode, a->type);
    if (a->type != PLANE_AH64) return;
    printf("  start: eng %d %d n %.2f %.2f, Nr %.2f, assist %d, lever %.2f\n", a->eng_state[0], a->eng_state[1], a->eng_n[0], a->eng_n[1], heli_nr(), a->assist, a->throttle);
    {
        /* cold and dark on the ramp beside the runway, facing it */
        Airport hb;
        world_start_airport(&hb);
        AirportSpot rs = airport_spot_ramp(&hb);
        double along, across;
        airport_local(&hb, a->x, a->z, &along, &across);
        CHECK(a->on_ground && fabs(along - rs.along) < 2 && fabs(across - rs.across) < 2, "the Apache waits on the ramp (%.0f, %.0f)", along, across);
        CHECK(fabsf(wrapf(a->heading - (float)(hb.hdg - M_PI / 2))) < 0.05f, "it faces the runway");
        CHECK(a->eng_state[0] == SYS_OFF && a->eng_state[1] == SYS_OFF && heli_nr() < 0.02f && !panels_dc(a) && a->canopy_open,
              "the Apache starts cold and dark: engines off, rotor still, no power (Nr %.2f)", heli_nr());
        G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE; G.chase_hdg = a->heading;
        run(1);
        snap("319_apache_cold_ramp");
        /* the start-up button: battery, APU, both engines, then the rotor comes up to speed */
        game_action(ACT_ENGINE, 0);
        float t = 0;
        while (t < 180 && !(a->eng_state[0] == SYS_RUN && a->eng_state[1] == SYS_RUN && heli_nr() > 0.98f && !G.autostart)) { frame(); t += 1.0f / 60; }
        printf("  Apache start-up: %.0f s, Nr %.2f, still on the ramp %s\n", t, heli_nr(), a->on_ground ? "yes" : "no");
        CHECK(a->eng_state[0] == SYS_RUN && a->eng_state[1] == SYS_RUN && heli_nr() > 0.98f, "START brings both engines up and the rotor to speed (%.0f s)", t);
        CHECK(a->on_ground && ac_speed(a) < 0.5f, "the Apache stays put on the ramp while it starts");
        snap("319b_apache_started");
        /* the rest from the runway, as before */
        game_place_ready(PLANE_AH64);
        run(0.5f);
    }
    CHECK(a->on_ground && heli_nr() > 0.98f, "the Apache is on the ground, rotor turning");
    G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE; G.chase_hdg = a->heading;
    run(1);
    snap("320_apache_chase");
    G.cam = CAM_ORBIT; G.cam_shown = CAM_ORBIT;
    run(0.5f);
    snap("321_apache_orbit");
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    run(0.5f);
    snap("322_apache_cockpit");
    apache_cockpit_test();
    /* D-pad up lifts it off; let go and it holds a hover */
    hold(BTN_UP, 2.5f);
    run(6);
    float agl = (float)(a->y - PLANES[PLANE_AH64].gear_h - world_height(a->x, a->z));
    printf("  after D-pad up and let go: %.1f m up, %.1f m/s, collective lever %.2f\n", agl, ac_speed(a), a->throttle);
    CHECK(!a->on_ground && !a->crashed && agl > 3, "D-pad up lifts the Apache off (%.1f m)", agl);
    CHECK(fabsf(a->throttle - 0.5f) < 0.02f, "let go, the collective springs back to the middle");
    G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE; G.chase_hdg = a->heading;
    run(0.5f);
    snap("323_apache_hover_chase");
    G.cam = CAM_ORBIT; G.cam_shown = CAM_ORBIT;
    run(0.5f);
    snap("324_apache_hover_orbit");
    apache_pod_test();
    apache_gunner_test();
    G.set.assist = assist0;
}

/* the Apache's nose pod on the existing TGP page: zoom the side screen, pick TGP from the
 * page selector, live white-hot picture, zoom, lock the vehicle in the cross, back to the pages */
static void apache_pod_test(void)
{
    int cam = G.cam, shown = G.cam_shown;
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    weapons_set_armed(0);
    weapons_set_lock(-1);
    CHECK(tgp_have(), "the Apache should always have its nose pod (TADS)");
    CHECK(tap_action(ACT_MFD_R), "right screen on view for the Apache's TGP page");
    tap_osb(3);
    CHECK(cockpit_mfd_page(1) == PG_TGP, "the TGP button should select the TGP page (%d)", cockpit_mfd_page(1));
    CHECK(cockpit_tgp_live(NULL, NULL, NULL), "the Apache's TGP page should show the live nose pod view");
    snap("324a_apache_tgp");
    int f0 = tgp_fov_idx();
    press(BTN_RIGHT);
    CHECK(tgp_fov_idx() == (f0 < TGP_FOVS - 1 ? f0 + 1 : f0), "D-pad right should zoom the pod in (%d -> %d)", f0, tgp_fov_idx());
    press(BTN_LEFT);
    CHECK(tgp_fov_idx() == f0, "D-pad left should zoom back out");
    tgp_bore();
    for (int i = 0; i < 3; i++) frame();
    double p[3];
    tgp_point(p);
    int ti = weapons_add_target(TGT_TRUCK, p[0], p[2], 0);
    CHECK(ti >= 0, "a truck at the pod's cross");
    for (int i = 0; i < 3; i++) frame();
    press(BTN_SQUARE);
    CHECK(tgp_track() == ti && weapons_lock() == ti, "square should lock the vehicle in the TGP cross (%d, %d)", tgp_track(), ti);
    snap("324b_apache_tgp_lock");
    press(BTN_SQUARE);
    CHECK(tgp_track() < 0, "square should unlock the vehicle again (%d)", tgp_track());
    if (ti >= 0) { weapons_target(ti)->alive = 0; weapons_target(ti)->hidden = 1; }
    weapons_set_lock(-1);
    tap_osb(2);
    CHECK(cockpit_mfd_page(1) == PG_ENG && !cockpit_tgp_live(NULL, NULL, NULL), "the top-row pages should switch away from TGP (%d)", cockpit_mfd_page(1));
    tap_osb(3);
    CHECK(cockpit_mfd_page(1) == PG_TGP && cockpit_tgp_live(NULL, NULL, NULL), "the TGP top-row button should bring the live view back");
    tap(60, 300);
    CHECK(cockpit_mfd_zoomed() < 0, "tap outside the screen should close it");
    G.cam = cam; G.cam_shown = shown;
}

/* the Apache's gunner: he calls a contact, shoots the gun when weapons free, and fires a Hellfire on
 * your word; the rockets and the turret's gun work from the pilot's buttons too */
static void apache_gunner_test(void)
{
    Aircraft *a = &G.ac;
    float fx = a->rot[6], fz = a->rot[8], fl = sqrtf(fx * fx + fz * fz);
    fx /= fl; fz /= fl;
    float hdg = atan2f(fx, fz);
    printf("  gunner: rounds %d, rockets %d, Hellfires %d\n", weapons_gun_rounds(), weapons_count(WPN_ROCKETS), weapons_count(WPN_MAVERICK));
    CHECK(weapons_gun_rounds() == 1200, "the Apache carries 1,200 rounds of 30 mm (%d)", weapons_gun_rounds());
    CHECK(weapons_count(WPN_MAVERICK) == 8 && weapons_count(WPN_ROCKETS) == 38, "two Hellfire racks and two Hydra pods (%d, %d)",
          weapons_count(WPN_MAVERICK), weapons_count(WPN_ROCKETS));
    CHECK(!strcmp(weapons_name(WPN_MAVERICK), "HELLFIRE"), "the Apache's missile is called the Hellfire");
    {
        /* the loadout screen: Apache racks only on its four pylons, and its own ready-made loadouts */
        unsigned char keep[AC_STATIONS];
        memcpy(keep, a->stores, sizeof keep);
        const int *l0 = loadout_station_stores(0), *l1 = loadout_station_stores(1);
        CHECK(l0[0] == STORE_NONE && l0[1] == -1, "no pylon at the Apache's station 1");
        CHECK(l1[1] == STORE_HF4 && l1[2] == STORE_M261 && l1[3] == -1, "an Apache pylon takes Hellfires or a Hydra pod");
        loadout_apply(a, LO_TANK);
        weapons_reload();
        CHECK(weapons_count(WPN_MAVERICK) == 16 && weapons_count(WPN_ROCKETS) == 0, "tank hunter: 16 Hellfires (%d)", weapons_count(WPN_MAVERICK));
        CHECK(strstr(loadout_name(LO_TANK), "Hellfire") != NULL, "the Apache's loadouts have their own names (%s)", loadout_name(LO_TANK));
        memcpy(a->stores, keep, sizeof keep);
        weapons_reload();
    }
    int truck = weapons_add_target(TGT_TRUCK, a->x + fx * 900, a->z + fz * 900, hdg);
    int tank = weapons_add_target(TGT_TANK, a->x + fx * 3200 + fz * 300, a->z + fz * 3200 - fx * 300, hdg);
    run(3.5f);
    CHECK(gunner_target() == truck, "the gunner watches the nearest enemy (%d, truck %d)", gunner_target(), truck);
    CHECK(gunner_mode() == GN_HOLD, "the gunner starts holding fire");
    int r0 = weapons_gun_rounds();
    run(2);
    CHECK(weapons_gun_rounds() == r0, "holding fire, he doesn't shoot");
    CHECK(radio_station_ok(RS_WING) && !strcmp(radio_station_name(RS_WING), "Front seat (gunner)"), "the radio has a Front seat page in the Apache");
    weapons_set_armed(1);
    CHECK(weapons_armed(), "master arm works in the Apache");
    CHECK(gunner_order(GO_FREE) && gunner_mode() == GN_FREE, "weapons free");
    const Target *tl;
    weapons_targets(&tl);
    for (int i = 0; i < 40 && tl[truck].alive; i++) run(0.5f);
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    printf("  weapons free: %d rounds fired, truck %s, gunner kills %d\n", r0 - weapons_gun_rounds(), tl[truck].alive ? "alive" : "dead", gunner_kills());
    CHECK(weapons_gun_rounds() < r0, "weapons free, he shoots the gun");
    CHECK(!tl[truck].alive, "his 30 mm gets the truck at 900 m");
    CHECK(gunner_kills() >= 1, "and he counts it");
    int hf = weapons_count(WPN_MAVERICK);
    weapons_set_lock(tank);
    CHECK(gunner_order(GO_HELLFIRE), "Hellfire on the locked tank");
    CHECK(weapons_count(WPN_MAVERICK) == hf - 1, "one Hellfire gone (%d)", weapons_count(WPN_MAVERICK));
    run(0.4f);
    snap("330_apache_hellfire");
    for (int i = 0; i < 60 && tl[tank].alive; i++) run(0.5f);   /* it needs about 12 s to fly 3.2 km; a near miss swings round */
    CHECK(!tl[tank].alive, "the Hellfire kills the tank at 3.2 km");
    /* the pilot's rockets: O fires a pair */
    weapons_select(WPN_ROCKETS);
    int rk = weapons_count(WPN_ROCKETS);
    press(BTN_CIRCLE);
    run(0.3f);
    CHECK(weapons_count(WPN_ROCKETS) == rk - 2, "O fires a pair of Hydras (%d)", weapons_count(WPN_ROCKETS));
    gunner_order(GO_HOLD);
    weapons_set_armed(0);
}

/* the F/A-18E and the supercarrier: the main menu's Carrier row, the catapult, the wires */
static void carrier_test(void)
{
    printf("carrier\n");
    G.mode = M_TITLE;
    run(0.2f);
    int cr = ui_title_row("Carrier (F/A-18E)");
    CHECK(cr >= 0, "the main menu should have a Carrier row");
    if (cr < 0) return;
    clear_toasts();
    tap(SCREEN_W / 2, 148 + cr * 30 + 15);
    run(0.5f);
    Aircraft *a = &G.ac;
    CHECK(G.mode == M_FLY && G.practice == PR_CARRIER, "Carrier should put you in the jet (mode %d)", G.mode);
    CHECK(a->type == PLANE_F18, "Carrier should fly the F/A-18E (type %d)", a->type);
    CHECK(carrier_active(), "Carrier should find open sea for the ship");
    if (!carrier_active() || a->type != PLANE_F18) return;
    double cx, cz; float ch;
    carrier_pos(&cx, &cz, &ch);
    printf("  ship at %.0f, %.0f heading %.0f deg, sea floor %.0f m\n", cx, cz, ch * 57.3f, world_height(cx, cz));
    CHECK(carrier_cat() == CAT_NONE && a->on_ground && carrier_on_deck(a->x, a->z), "the jet starts parked on the deck, off the catapult");
    CHECK(fabs(a->y - (CARRIER_DECK_Y + PLANES[PLANE_F18].gear_h)) < 0.5, "the jet sits on the deck (%.1f m)", a->y);
    CHECK(a->eng_state[0] == SYS_OFF && a->eng_state[1] == SYS_OFF && !panels_dc(a) && a->park_brake,
          "the Super Hornet starts cold and dark: engines off, no power, parking brake on");
    float cd = 0;
    CHECK(carrier_cat_distance(a, &cd) && cd > 20 && cd < 80, "catapult 1 is a short taxi ahead (%.0f m)", cd);
    G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE; G.chase_hdg = a->heading;
    run(1);
    snap("299_carrier_cold_deck");
    /* start up with the battery and generators, then taxi onto the shuttle */
    game_action(ACT_ENGINE, 0);
    float t = 0;
    while (t < 180 && (G.autostart || a->eng_state[0] != SYS_RUN || a->eng_state[1] != SYS_RUN)) { frame(); t += 1.0f / 60; }
    printf("  Super Hornet start-up: %.0f s\n", t);
    CHECK(a->eng_state[0] == SYS_RUN && a->eng_state[1] == SYS_RUN && panels_dc(a), "START brings both engines up on the deck (%.0f s)", t);
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    run(0.3f);
    snap("299b_carrier_taxi_hint");
    G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
    if (a->park_brake) game_action(ACT_PARK, 0);
    for (t = 0; t < 90 && carrier_cat() != CAT_HOLD && !a->crashed; t += 1.0f / 60) {
        double tx, tz;
        float sh;
        carrier_pos(&tx, &tz, &sh);
        tx += cosf(sh) * 8 + sinf(sh) * 52;      /* catapult 1's shuttle, in the ship's frame (8, 52) */
        tz += -sinf(sh) * 8 + cosf(sh) * 52;
        float herr = wrapf((float)world_bearing(a->x, a->z, tx, tz) - a->heading);
        float sp = ac_speed(a);
        in.held &= ~(BTN_L | BTN_R | BTN_CROSS);
        if (herr < -0.03f) in.held |= BTN_L;
        if (herr > 0.03f) in.held |= BTN_R;
        if (sp > 4) in.held |= BTN_CROSS;
        a->throttle = sp < 3 ? 0.3f : 0.0f;
        frame();
    }
    in.held &= ~(BTN_L | BTN_R | BTN_CROSS);
    printf("  taxied onto the catapult in %.0f s\n", t);
    CHECK(carrier_cat() == CAT_HOLD && a->on_ground, "taxiing onto catapult 1 hooks the jet up");
    CHECK(carrier_on_deck(a->x, a->z) && !a->crashed, "the jet is still on the deck");
    CHECK(world_is_water(cx + 2000, cz) && !world_is_water(cx, cz), "the deck is not water; the sea around it is");
    G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
    run(1);
    snap("300_carrier_cat_chase");
    G.cam = CAM_ORBIT; G.cam_shown = CAM_ORBIT;
    run(0.5f);
    snap("301_carrier_orbit");
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    run(0.5f);
    snap("302_carrier_cockpit");
    /* idle: the LAUNCH button says power up, and nothing happens */
    game_action(ACT_LAUNCH, 0);
    run(0.5f);
    CHECK(carrier_cat() == CAT_HOLD, "LAUNCH at idle does not fire the catapult");
    /* full power: the catapult fires by itself after a moment (or with LAUNCH) */
    a->throttle = 1.0f;
    run(0.3f);
    CHECK(ac_ab_lit(a), "full throttle lights the afterburners");
    game_action(ACT_LAUNCH, 0);
    frame();
    CHECK(carrier_cat() == CAT_STROKE, "LAUNCH at full power fires the catapult (%d)", carrier_cat());
    G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
    run(1.0f);
    snap("303_carrier_cat_stroke");
    float top = 0;
    for (int i = 0; i < 60 * 3; i++) { frame(); if (ac_speed(a) > top) top = ac_speed(a); }
    CHECK(carrier_cat() == CAT_NONE && !a->on_ground && !a->crashed, "the catapult throws the jet into the air");
    CHECK(top > 75, "off the catapult at flying speed (%.0f m/s)", top);
    run(3);
    float alt = (float)(a->y - world_height(a->x, a->z));
    printf("  5 s after the shot: %.0f m up at %.0f m/s\n", alt, ac_speed(a));
    CHECK(!a->crashed && alt > 25, "the jet climbs away from the deck (%.0f m)", alt);
    snap("304_carrier_climb_out");

    /* the landing: on the glide path, hook down, onto the wires */
    G.ctl.pitch = G.ctl.roll = G.ctl.yaw = 0;
    carrier_set_approach(a, 900);
    G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE; G.chase_hdg = a->heading;
    run(0.5f);
    float ball, lu, dist;
    CHECK(carrier_approach(a, &ball, &lu, &dist) && fabsf(ball) < 1 && fabsf(lu) < 10,
          "on the glide path the lens shows a centred ball (ball %.2f, lineup %.1f m)", ball, lu);
    snap("305_carrier_approach");
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    run(0.1f);
    snap("306_carrier_approach_cockpit");
    carrier_set_approach(a, 110);
    G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
    int traps0 = carrier_traps();
    for (int i = 0; i < 60 * 8 && carrier_trap() != TRAP_HELD && !a->crashed; i++) {
        frame();
        if (carrier_trap() == TRAP_PULLING && i % 20 == 0 && i < 400) { static int shot; if (!shot++) snap("307_carrier_trap"); }
    }
    printf("  trap: wire %d, stopped %s\n", carrier_last_wire(), carrier_trap() == TRAP_HELD ? "yes" : "no");
    CHECK(!a->crashed, "the landing on the deck should not crash");
    CHECK(carrier_trap() == TRAP_HELD && carrier_traps() == traps0 + 1 && carrier_last_wire() > 0,
          "the hook catches a wire and stops the jet (trap %d, wire %d)", carrier_trap(), carrier_last_wire());
    CHECK(carrier_on_deck(a->x, a->z) && a->on_ground, "the jet stops on the deck");
    snap("308_carrier_trapped");
    /* hook up frees it; taxiing about the deck works like ground */
    game_action(ACT_HOOK, 0);
    run(0.2f);
    CHECK(carrier_trap() == TRAP_NONE && !carrier_hook_down(), "raising the hook drops the wire");

    /* no hook: a bolter */
    carrier_set_approach(a, 110);
    game_action(ACT_HOOK, 0);   /* hook up */
    run(0.1f);
    CHECK(!carrier_hook_down(), "the hook can be raised in flight");
    int b0 = carrier_bolters();
    a->throttle = 1.0f;
    for (int i = 0; i < 60 * 8 && carrier_bolters() == b0 && !a->crashed; i++) frame();
    CHECK(carrier_bolters() == b0 + 1 || (!a->crashed && carrier_trap() == TRAP_NONE), "hook up: no wire, the jet goes around");
    CHECK(carrier_trap() == TRAP_NONE, "with the hook up no wire catches");

    /* walking on the deck: the deck is ground to the pilot too */
    double gh = scene_ground(cx, cz);
    CHECK(fabs(gh - CARRIER_DECK_Y) < 0.01, "the deck is solid ground at %.1f m", gh);
    CHECK(carrier_tris() < 9000, "the ship stays small to draw (%d triangles)", carrier_tris());

    G.mode = M_TITLE;
    G.practice = PR_NONE;
    run(0.2f);
}

/* draw the map for a few frames with the picture on */
static void map_fill(void)
{
    soft_draw = 1; for (int i = 0; i < 6; i++) frame(); soft_draw = 0;
}

static void log_ac(const char *tag)
{
    Aircraft *a = &G.ac;
    printf("[%s] t=%.0f alt=%.0f agl=%.0f ias=%.1f vs=%.1f pitch=%.1f bank=%.1f hdg=%.0f thr=%.2f fuel=%.0f flaps=%d gnd=%d stall=%d ap=%d crashed=%d %s\n",
           tag, sim_time, a->y, a->agl, a->ias, a->vs, a->pitch * 57.3f, a->bank * 57.3f, a->heading * 57.3f, a->throttle, a->fuel,
           a->flaps, a->on_ground, a->stall, a->ap_on, a->crashed, a->crashed ? a->crash_reason : "");
}

/* how bright the last sound heard by listen() was: the loudness of its quick changes over its
 * loudness. A muffled sound (its high notes filtered off) scores lower */
static float heard_bright;

/* mixes some sound, saves it as a .wav next to the screenshots, and says how loud it was (0..1) */
static float listen(const char *name, float secs)
{
    int frames = (int)(secs * AUDIO_RATE);
    int16_t *buf = malloc(frames * 4);
    audio_mix(buf, frames);
    double sum = 0;
    for (int i = 0; i < frames * 2; i++) sum += (double)buf[i] * buf[i];
    float rms = (float)sqrt(sum / (frames * 2)) / 32768.0f;
    double dsum = 0;
    for (int i = 2; i < frames * 2; i += 2) { double d = (double)buf[i] - buf[i - 2]; dsum += d * d; }
    heard_bright = sum > 0 ? (float)sqrt(dsum / (frames - 1) / (sum / (frames * 2))) : 0;
    char p[256];
    snprintf(p, sizeof p, "%s/%s.wav", outdir, name);
    FILE *f = fopen(p, "wb");
    if (f) {
        unsigned hdr[11];
        unsigned bytes = frames * 4;
        memcpy(&hdr[0], "RIFF", 4); hdr[1] = 36 + bytes; memcpy(&hdr[2], "WAVE", 4);
        memcpy(&hdr[3], "fmt ", 4); hdr[4] = 16; hdr[5] = 1 | (2 << 16); hdr[6] = AUDIO_RATE;
        hdr[7] = AUDIO_RATE * 4; hdr[8] = 4 | (16 << 16); memcpy(&hdr[9], "data", 4); hdr[10] = bytes;
        fwrite(hdr, 4, 11, f);
        fwrite(buf, 4, frames, f);
        fclose(f);
    }
    free(buf);
    printf("  sound %s: level %.3f\n", name, rms);
    return rms;
}

static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static float wrap_angle_t(float a) { while (a > M_PI) a -= 2 * M_PI; while (a < -M_PI) a += 2 * M_PI; return a; }
static float wrapf(float a) { while (a > M_PI) a -= 2 * M_PI; while (a < -M_PI) a += 2 * M_PI; return a; }

/* the robot pilot: holds a pitch angle and keeps the wings on a wanted bank (stick, like a player) */
static void steer(float want_pitch, float want_bank)
{
    Aircraft *a = &G.ac;
    in.ly = clampf((want_pitch - a->pitch) * 4.0f - a->rate[0] * 0.6f, -1, 1);
    in.lx = clampf((want_bank - a->bank) * 3.0f - a->rate[1] * 0.4f, -1, 1);
}

/* follow the runway line: bank toward it */
static float line_bank(const Airport *ap)
{
    double along, across;
    airport_local(ap, G.ac.x, G.ac.z, &along, &across);
    float he = wrapf(ap->hdg - G.ac.heading);
    float corr = clampf((float)-across * 0.004f, -0.35f, 0.35f);
    return clampf((he + corr) * 2.0f, -0.4f, 0.4f);
}

/* tap the cockpit control whose label starts with these letters; 0 if it can't be seen */
static int tap_tag(const char *prefix)
{
    CockpitTag t[96];
    soft_draw = 1; frame(); soft_draw = 0;
    int n = cockpit_tags(&G.ac, t, 96);
    for (int i = 0; i < n; i++)
        if (strncmp(t[i].text, prefix, strlen(prefix)) == 0) {
            float x = t[i].x, y = t[i].y;
            soft_draw = 1; tap(x, y); soft_draw = 0;
            return 1;
        }
    printf("  no control '%s' on screen (look %.2f %.2f):", prefix, G.look_yaw, G.look_pitch);
    for (int i = 0; i < n; i++) printf(" [%s %.0f,%.0f]", t[i].text, t[i].x, t[i].y);
    printf("\n");
    return 0;
}

static void look(float yaw, float pitch) { G.look_yaw = yaw; G.look_pitch = pitch; }

/* tap the cockpit control for an action (for the ones with no label, like the side screens) */
static int tap_action(int act)
{
    float x, y;
    soft_draw = 1; frame(); soft_draw = 0;
    if (!cockpit_find_action(act, &x, &y)) { printf("  no control for action %d on screen\n", act); return 0; }
    soft_draw = 1; tap(x, y); soft_draw = 0;
    return 1;
}

/* tap button i (0..19) round a zoomed side screen: 0-4 top, 5-9 right, 10-14 bottom, 15-19 left */
static void tap_osb(int i)
{
    float p = 12 + (i % 5) * 9 + 2, x, y;
    switch (i / 5) { case 0: x = p; y = 2.5f; break; case 1: x = 61.5f; y = p; break; case 2: x = p; y = 61.5f; break; default: x = 2.5f; y = p; }
    soft_draw = 1; tap(264 + x * 6.75f, 56 + y * 6.75f); soft_draw = 0;
}

/* turn the head until a control is near the middle of the view, then tap it */
static int look_tap(int act)
{
    float best = 1e9f, by = 0, bp = 0;
    for (float yaw = -2.6f; yaw <= 2.61f; yaw += 0.2f)
        for (float pit = -0.9f; pit <= 0.31f; pit += 0.15f) {
            float x, y;
            look(yaw, pit);
            soft_draw = 1; frame(); soft_draw = 0;
            if (!cockpit_find_action(act, &x, &y)) continue;
            float d = fabsf(x - SCREEN_W / 2) + fabsf(y - SCREEN_H / 2);
            if (d < best) { best = d; by = yaw; bp = pit; }
        }
    if (best > 1e8f) { printf("  control %d never on screen\n", act); return 0; }
    /* then closer, so the control sits in the middle of the picture */
    float cy = by, cp = bp;
    for (int i = -4; i <= 4; i++)
        for (int k = -3; k <= 3; k++) {
            float x, y, yaw = cy + i * 0.05f, pit = cp + k * 0.05f;
            look(yaw, pit);
            soft_draw = 1; frame(); soft_draw = 0;
            if (!cockpit_find_action(act, &x, &y)) continue;
            float d = fabsf(x - SCREEN_W / 2) + fabsf(y - SCREEN_H / 2);
            if (d < best) { best = d; by = yaw; bp = pit; }
        }
    look(by, bp);
    return tap_action(act);
}

/* the Apache's back seat: the panel, the collective and consoles, the master arm, the screens */
static void apache_cockpit_test(void)
{
    Aircraft *a = &G.ac;
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    look(0, -0.2f);
    run(0.5f);
    snap("325_apache_panel");
    look(-0.8f, -0.65f);
    run(0.3f);
    snap("326_apache_left");
    look(0.8f, -0.65f);
    run(0.3f);
    snap("327_apache_right");
    look(0, 0.1f);
    run(0.3f);
    snap("328_apache_ahead");
    look(0, -0.2f);
    run(0.2f);
    int arm = weapons_armed();
    CHECK(tap_action(ACT_MASTER_ARM), "the Apache's master arm switch is on view");
    run(0.2f);
    CHECK(weapons_armed() != arm, "tapping master arm turns it (%d)", weapons_armed());
    if (weapons_armed() != arm) game_action(ACT_MASTER_ARM, 0);
    CHECK(tap_action(ACT_PANEL0 + SW_FIRE_APU), "the APU fire button is on view");
    CHECK(panels_get(SW_FIRE_APU), "pressing the APU fire button sets it");
    game_action(ACT_PANEL0 + SW_FIRE_APU, 0);
    CHECK(tap_action(ACT_MFD_R), "the right screen is on view");
    run(0.3f);
    snap("329_apache_eng_page");
    tap(60, 300);
    CockpitTag t[96];
    soft_draw = 1; frame(); soft_draw = 0;
    int n = cockpit_tags(a, t, 96), coll = 0;
    look(-0.5f, -0.7f);
    soft_draw = 1; frame(); soft_draw = 0;
    n = cockpit_tags(a, t, 96);
    for (int i = 0; i < n; i++) if (!strcmp(t[i].text, "COLLECTIVE")) coll = 1;
    CHECK(coll, "the collective is seen looking down to the left");
    look(0, 0);
}

/* the switch panels: armament, flight controls, countermeasures, electrics, oxygen, radio, fire handles */
static void test_switch_panels(void)
{
    Aircraft *a = &G.ac;
    CHECK(panels_get(SW_GUN) && panels_get(SW_BATT) && panels_get(SW_UHF), "switches start in their usual places");
    CHECK(look_tap(ACT_PANEL0 + SW_GUN), "GUN switch on the armament panel");
    CHECK(!panels_get(SW_GUN), "GUN should go to SAFE");
    snap("06h_armament_panel");
    CHECK(tap_action(ACT_PANEL0 + SW_GUN), "GUN switch again");
    CHECK(panels_get(SW_GUN), "GUN back to ARM");

    CHECK(look_tap(ACT_PANEL0 + SW_YAW_SAS), "yaw SAS switch by the throttles");
    CHECK(!panels_get(SW_YAW_SAS), "yaw SAS off");
    snap("06i_flight_control_panel");
    CHECK(tap_action(ACT_PANEL0 + SW_YAW_SAS), "yaw SAS again");
    CHECK(panels_get(SW_YAW_SAS), "yaw SAS on again");

    CHECK(look_tap(ACT_PANEL0 + SW_UHF), "UHF radio switch on the right console");
    CHECK(!panels_get(SW_UHF), "radio off");
    snap("06j_right_console_panels");
    CHECK(tap_action(ACT_PANEL0 + SW_UHF), "radio switch again");
    CHECK(panels_get(SW_UHF), "radio on again");
    int vol = panels_get(KN_UHF_VOL);
    CHECK(tap_action(ACT_PANEL0 + KN_UHF_VOL), "volume knob");
    CHECK(panels_get(KN_UHF_VOL) != vol, "volume knob should turn (%d)", panels_get(KN_UHF_VOL));
    panels_set(KN_UHF_VOL, vol);

    /* a generator off is fine while the other one runs */
    CHECK(look_tap(ACT_PANEL0 + SW_GEN_L), "left generator switch");
    CHECK(!panels_get(SW_GEN_L) && panels_ac(a), "left generator off, AC still on from the right one");
    CHECK(tap_action(ACT_PANEL0 + SW_GEN_L), "left generator again");

    /* the APU fire handle: pulled, the APU won't start */
    CHECK(look_tap(ACT_PANEL0 + SW_FIRE_APU), "APU fire handle on the glareshield");
    CHECK(panels_get(SW_FIRE_APU), "APU fire handle pulled");
    snap("06k_fire_handles");
    game_action(ACT_APU, 0);
    CHECK(!a->apu_sw, "the APU should not start with its fire handle pulled");
    CHECK(tap_action(ACT_PANEL0 + SW_FIRE_APU), "APU fire handle back in");
    CHECK(!panels_get(SW_FIRE_APU), "APU fire handle in");
    look(0, 0);
}

/* turn the head until a world point is in the middle of the view; the miss in pixels */
static float look_at(double x, double y, double z)
{
    float best = 1e9f, by = 0, bp = 0, step = 0.1f, cy0 = 0, cp0 = -0.1f;
    for (int pass = 0; pass < 3; pass++, step *= 0.2f) {
        float y0 = cy0, p0 = cp0;
        for (int i = -12; i <= 12; i++)
            for (int k = -6; k <= 6; k++) {
                float yaw = y0 + i * step, pit = p0 + k * step;
                if (pit < -0.29f || pit > 0.6f) continue;
                look(yaw, pit);
                soft_draw = 1; frame(); soft_draw = 0;
                float sx, sy, d;
                if (!r3d_project(x, y, z, &sx, &sy, &d)) continue;
                sx *= SCREEN_W / (float)R3D_W; sy *= SCREEN_H / (float)R3D_H;
                float m = fabsf(sx - SCREEN_W / 2) + fabsf(sy - SCREEN_H / 2);
                if (m < best) { best = m; by = yaw; bp = pit; }
            }
        cy0 = by; cp0 = bp;
    }
    look(by, bp);
    /* two frames: the sight works from the view the last frame drew */
    soft_draw = 1; frame(); frame(); soft_draw = 0;
    return best;
}

/* the helmet sight (v0.69): its switch and the night vision switch at the back of the right
 * console, then a truck locked by looking at it, and a spot on the ground marked for the pod */
static void test_hmcs(void)
{
    Aircraft *a = &G.ac;
    int spring = G.set.look_spring;
    G.set.look_spring = 0;   /* the view stays where it's put, for the pictures */
    CHECK(panels_get(SW_HMCS) && hmcs_power(), "the helmet sight starts on, with power");
    CHECK(look_tap(ACT_PANEL0 + SW_HMCS), "HMCS switch at the back of the right console");
    CHECK(!panels_get(SW_HMCS) && !hmcs_power(), "helmet sight off");
    snap("06m_hmcs_panel");
    CHECK(tap_action(ACT_PANEL0 + SW_NVG), "night vision switch beside it");
    CHECK(G.nvg && panels_get(SW_NVG), "night vision on from the switch");
    CHECK(tap_action(ACT_PANEL0 + SW_NVG), "night vision switch again");
    CHECK(!G.nvg, "night vision off from the switch");
    G.nvg = 1;
    CHECK(panels_get(SW_NVG), "the switch follows the thumb menu's NVG");
    G.nvg = 0;
    CHECK(tap_action(ACT_PANEL0 + SW_HMCS), "HMCS switch again");
    CHECK(hmcs_power(), "helmet sight back on");

    /* a truck off to the left, 1.4 km out: look at it and mark it */
    float side = -0.5f, dist = 1400;
    double tx = a->x + (a->rot[6] * cosf(side) + a->rot[0] * sinf(side)) * dist;
    double tz = a->z + (a->rot[8] * cosf(side) + a->rot[2] * sinf(side)) * dist;
    int ti = weapons_add_target(TGT_TRUCK, tx, tz, 0);
    CHECK(ti >= 0, "a truck to look at");
    if (ti < 0) { look(0, 0); G.set.look_spring = spring; return; }
    Target *t = weapons_target(ti);
    float miss = look_at(t->x, t->y + 1, t->z);
    printf("  sight %.0f px off the truck (look %.2f %.2f)\n", miss, G.look_yaw, G.look_pitch);
    CHECK(hmcs_on(), "the sight draws while looking out");
    CHECK(hmcs_aim() == ti, "the truck should be under the sight (aim %d)", hmcs_aim());
    snap("06n_hmcs_on_truck");
    CHECK(hmcs_mark() && weapons_lock() == ti, "MARK should lock the truck (lock %d)", weapons_lock());
    for (int i = 0; i < 5; i++) frame();
    if (tgp_have()) {
        double p[3];
        tgp_point(p);
        CHECK(fabs(p[0] - t->x) < 5 && fabs(p[2] - t->z) < 5, "the pod should follow the truck");
    }
    snap("06o_hmcs_locked");

    /* a spot on the ground, well off the nose to the other side */
    t->alive = 0; t->hidden = 1;
    weapons_set_lock(-1);
    look(0.7f, -0.2f);
    soft_draw = 1; frame(); soft_draw = 0;
    CHECK(hmcs_aim() < 0 && hmcs_off_nose(), "nothing under the sight, looking off the nose");
    CHECK(hmcs_mark(), "MARK on the ground");
    double sx, sz;
    float h;
    char code[6];
    cdu_press(a, CDU_KEY_WP, 0);
    cdu_press(a, CDU_LSK_L + 4, 0);   /* pick the MARK steerpoint */
    CHECK(cdu_steer(a, &sx, &sz, &h, code) && !strcmp(code, "MARK"), "the CDU's MARK steerpoint is the spot");
    if (tgp_have()) {
        double p[3];
        tgp_point(p);
        CHECK(fabs(p[0] - sx) < 10 && fabs(p[2] - sz) < 10, "the pod should look at the marked spot");
    }
    cdu_press(a, CDU_LSK_L + 4, 0);   /* back to AUTO */
    /* looking at the front HUD it blanks, so it never covers the HUD's symbols */
    look(0, 0);
    soft_draw = 1; frame(); soft_draw = 0;
    CHECK(panels_hud_on(a) && !hmcs_on(), "the sight blanks looking at the front HUD");
    snap("06p_hmcs_hud_blank");
    look(0.5f, 0.2f);   /* looking out to the side, the sight is back */
    soft_draw = 1; frame(); soft_draw = 0;
    CHECK(hmcs_on(), "the sight is back looking out to the side");
    /* looking down into the cockpit it blanks */
    look(0, -0.6f);
    soft_draw = 1; frame(); soft_draw = 0;
    CHECK(!hmcs_on(), "the sight blanks looking into the cockpit");
    look(0, 0);
    G.set.look_spring = spring;
}

/* the CDU (v0.65): tap it big, pick a steerpoint, change pages, type BINGO; then the same
 * screen on the left side screen, where its side buttons are the CDU's line select keys */
static void cdu_key(int key)
{
    float x, y;
    if (key < 10) {   /* the line select keys, beside rows 1-5 */
        int right = key >= CDU_LSK_R, row = key % 5;
        x = right ? 292 + 376 + 8 + 20 : 232 + 12 + 20;
        y = 14 + (row + 1) * 29 + 14.5f;
    } else if (key <= CDU_KEY_SYS || key == CDU_KEY_CLR) {
        int i = key == CDU_KEY_CLR ? 3 : key - CDU_KEY_WP;
        x = 292 + i * 96 + 44; y = 282;
    } else {
        int k = (key - CDU_KEY_0 + 9) % 10;   /* 1-5 on the top row, 6-9 and 0 under them */
        x = 292 + (k % 5) * 77 + 34; y = 318 + (k / 5) * 66 + 28;
    }
    soft_draw = 1; tap(x, y); soft_draw = 0;
}

static void test_cdu(void)
{
    Aircraft *a = &G.ac;
    CHECK(cdu_on(a), "the CDU should be on with the engines running");
    CHECK(look_tap(ACT_CDU), "the CDU on the centre pedestal");
    CHECK(cockpit_mfd_zoomed() == ZOOM_CDU, "tapping the CDU should bring it up big (%d)", cockpit_mfd_zoomed());
    snap("06l_cdu_zoom");
    cdu_key(CDU_LSK_L + 1);
    CHECK(cdu_steer_kind() == ST_HOME, "L2 should pick HOME (%d)", cdu_steer_kind());
    double x, z;
    float h;
    char code[6];
    CHECK(cdu_steer(a, &x, &z, &h, code) && code[0], "HOME should be a field with a name");
    printf("  CDU steerpoint HOME: %s, %.1f km away\n", code, sqrt((x - a->x) * (x - a->x) + (z - a->z) * (z - a->z)) / 1000);
    cdu_key(CDU_KEY_NAV);
    CHECK(cdu_page() == CDU_NAV, "NAV key should show the NAV page (%d)", cdu_page());
    snap("06m_cdu_nav");
    cdu_key(CDU_KEY_SYS);
    CHECK(cdu_page() == CDU_SYS, "SYS page");
    float bingo = a->bingo;
    cdu_key(CDU_KEY_0 + 9); cdu_key(CDU_KEY_0 + 0); cdu_key(CDU_KEY_0 + 0);
    CHECK(strcmp(cdu_scratch(), "900") == 0, "typed 900 (%s)", cdu_scratch());
    cdu_key(CDU_LSK_L + 0);
    float want = G.set.units ? 900 : 900 / 2.2046f;
    CHECK(fabsf(a->bingo - want) < 1, "BINGO should be 900 now (%.0f kg, was %.0f)", a->bingo, bingo);
    CHECK(cdu_scratch()[0] == 0, "the scratchpad clears once used");
    snap("06n_cdu_sys");
    a->bingo = bingo;
    cdu_key(CDU_KEY_WP);
    tap(100, 300);
    CHECK(cockpit_mfd_zoomed() < 0, "a tap beside the CDU should close it");
    look(0, -0.75f);
    for (int i = 0; i < 20; i++) frame();   /* (the CDU's own picture is painted 4 times a second) */
    snap("06l2_cdu_pedestal");
    /* the CDU page on the left side screen */
    look(0, 0);
    CHECK(tap_action(ACT_MFD_L), "left screen on view");
    tap_osb(4);
    CHECK(cockpit_mfd_page(0) == PG_CDU, "the CDU button should show the CDU on the screen (%d)", cockpit_mfd_page(0));
    snap("06o_mfd_cdu");
    tap_osb(16);   /* L2 again: HOME picked twice goes back to AUTO */
    CHECK(cdu_steer_kind() == ST_AUTO, "L2 on the side screen should work as the CDU's key (%d)", cdu_steer_kind());
    tap_osb(11);
    CHECK(cdu_page() == CDU_NAV, "the bottom NAV button turns the CDU's page");
    tap_osb(10);
    tap(60, 300);
    snap("06p_mfd_small_cdu");
    CHECK(tap_action(ACT_MFD_L), "left screen again");
    tap_osb(0);
    tap(60, 300);
    CHECK(cockpit_mfd_page(0) == PG_TAD, "left screen back on TAD");
}

/* v0.71: the rear touchpad zooms only with a finger swiped up or down; a hand resting on the back,
 * a finger that creeps, a tap or a sideways rub never zooms. One frame of fingers into the detector */
static BackSwipe bsw;
static float swipe_frame(int n, const int *id, const float *x, const float *y)
{
    in.zoom = backswipe_update(&bsw, n, id, x, y, 1.0f / 60);
    float z = in.zoom;
    frame();
    in.zoom = 0;
    return z;
}

/* a finger (id 9) swiped from y0 to y1 over the given frames, while two fingers rest on the back */
static float swipe(float y0, float y1, int frames)
{
    float most = 1;
    for (int i = 0; i <= frames + 3; i++) {
        int ids[3] = {1, 2, 9};
        float t = i > frames ? 1 : (float)i / frames;
        float xs[3] = {300, 1600, 960}, ys[3] = {700, 690, y0 + (y1 - y0) * t};
        float z = swipe_frame(3, ids, xs, ys);
        if (z > 0) most = y1 < y0 ? fmaxf(most, z) : fminf(most, z);
    }
    swipe_frame(2, (int[]){1, 2}, (float[]){300, 1600}, (float[]){700, 690});   /* the swiping finger lifts */
    return most;
}

static void test_back_swipe(void)
{
    backswipe_reset(&bsw);
    int ids[3] = {1, 2, 3};
    float x[3], y[3];
    float z0 = G.cock_zoom;
    int zoomed = 0;
    /* a whole hand on the back for three seconds, fingers shifting a little */
    for (int i = 0; i < 180; i++) {
        for (int k = 0; k < 3; k++) { x[k] = 400 + k * 500 + sinf(i * 0.1f + k) * 20; y[k] = 600 + cosf(i * 0.07f + k) * 25; }
        zoomed |= swipe_frame(3, ids, x, y) > 0;
    }
    CHECK(!zoomed && G.cock_zoom == z0, "a hand resting on the back should never zoom (%.2f)", G.cock_zoom);
    /* a resting finger that slowly creeps up the pad */
    for (int i = 0; i < 120; i++) { x[0] = 900; y[0] = 800 - i * 3.0f; zoomed |= swipe_frame(1, (int[]){4}, x, y) > 0; }
    CHECK(!zoomed, "a finger creeping up slowly should not zoom");
    /* a tap, and a quick rub sideways */
    for (int i = 0; i < 6; i++) { x[0] = 900; y[0] = 400; zoomed |= swipe_frame(1, (int[]){5}, x, y) > 0; }
    swipe_frame(0, ids, x, y);
    for (int i = 0; i < 15; i++) { x[0] = 500 + i * 40; y[0] = 400 + i * 4; zoomed |= swipe_frame(1, (int[]){6}, x, y) > 0; }
    swipe_frame(0, ids, x, y);
    CHECK(!zoomed && G.cock_zoom == z0, "a tap or a sideways rub should not zoom");
    /* v0.72: one finger rests on the back for a second, then swipes up without lifting first. It
     * zooms, stops, rests again, and the same finger swipes back down */
    {
        int id7[1] = {7};
        float z = 0, zin = 1, zout = 1;
        for (int i = 0; i < 60; i++) { x[0] = 960 + sinf(i * 0.3f) * 4; y[0] = 700 + cosf(i * 0.2f) * 4; z = swipe_frame(1, id7, x, y); if (z > 0) zoomed = 1; }
        CHECK(!zoomed, "a finger resting before its swipe should not zoom yet");
        for (int i = 0; i < 18; i++) { x[0] = 960; y[0] = 700 - i * 16.0f; z = swipe_frame(1, id7, x, y); if (z > 0) zin *= z; }
        printf("  rest then swipe up 290 units in 0.3 s: zoom x%.2f\n", zin);
        for (int i = 0; i < 30; i++) { z = swipe_frame(1, id7, x, y); if (z > 0) zin *= z; }
        float yy = y[0];
        for (int i = 0; i < 18; i++) { x[0] = 960; y[0] = yy + i * 16.0f; z = swipe_frame(1, id7, x, y); if (z > 0) zout *= z; }
        swipe_frame(0, id7, x, y);
        printf("  then swipe down with the same finger: zoom x%.2f\n", zout);
        CHECK(zin > 1.6f, "one finger resting and then swiping up should zoom in (x%.2f)", zin);
        CHECK(zout < 0.7f, "the same finger swiping back down should zoom out (x%.2f)", zout);
        /* a short flick: 120 units in a tenth of a second */
        float zf = 1;
        for (int i = 0; i < 9; i++) { x[0] = 1200; y[0] = 600 - (i < 6 ? i : 6) * 20.0f; z = swipe_frame(1, (int[]){8}, x, y); if (z > 0) zf *= z; }
        swipe_frame(0, id7, x, y);
        CHECK(zf > 1.1f, "a short quick flick up should zoom in a little (x%.2f)", zf);
        /* a hand gripping the back with four fingers: one sliding along doesn't zoom */
        int id4[4] = {11, 12, 13, 14};
        float x4[4] = {300, 700, 1200, 1600}, y4[4] = {600, 600, 600, 600};
        zoomed = 0;
        for (int i = 0; i < 30; i++) { y4[2] = 600 - i * 15.0f; zoomed |= swipe_frame(4, id4, x4, y4) > 0; }
        swipe_frame(0, id7, x, y);
        CHECK(!zoomed, "four fingers on the back (a gripping hand) should not zoom");
        G.cock_zoom = z0;
        run(0.5f);
        char lines[TESTLOG_LINES][TESTLOG_COLS];
        int n = testlog_lines(lines, TESTLOG_LINES), found = 0;
        for (int i = 0; i < n; i++) if (strstr(lines[i], "Back pad:") && strstr(lines[i], "swipes")) { found = 1; printf("  test log: %s\n", lines[i]); }
        CHECK(found, "the test log should count the back touchpad's touches and swipes");
    }
}

/* v0.67: the cockpit view zooms in, and the instruments swap to their sharper pictures. The mouse
 * wheel does it on the PC, a swipe on the rear touchpad on the Vita (since v0.71) */
static void test_cockpit_zoom(void)
{
    int spring = G.set.look_spring;
    G.set.look_spring = 0;
    /* a side screen zoomed takes the swipe away from the view */
    look(0, 0);
    CHECK(tap_action(ACT_MFD_L), "left screen on view");
    backswipe_reset(&bsw);
    swipe(800, 200, 15);
    CHECK(G.cock_zoom == 1, "a swipe while a side screen is up should do nothing (%.2f)", G.cock_zoom);
    tap(60, 300);
    look(0, -0.15f);
    test_back_swipe();
    soft_draw = 1;
    CHECK(swipe(850, 150, 15) > 1.01f, "a swipe up on the back should zoom in");
    swipe(850, 150, 15);
    run(0.5f);
    soft_draw = 0;
    CHECK(fabsf(G.cock_zoom - 3) < 0.01f, "two swipes up should zoom all the way in, 3 times (%.2f)", G.cock_zoom);
    CHECK(G.view.fov_y < 0.45f, "a narrower view when zoomed (%.2f)", G.view.fov_y);
    CHECK(cockpit_sharp(), "zoomed in, the instruments should use their sharper pictures");
    snap("06q_cockpit_zoom");
    /* the right stick looks round slower, so aiming is easier */
    float y0 = G.look_yaw;
    in.rx = 1; run(0.5f); in.rx = 0;
    float slow = G.look_yaw - y0;
    CHECK(slow > 0.2f && slow < 0.5f, "looking round should be 3 times slower at 3x (%.2f in half a second)", slow);
    CHECK(swipe(150, 850, 15) < 0.99f, "a swipe down should zoom out");
    swipe(150, 850, 15);
    soft_draw = 1; run(0.5f); soft_draw = 0;
    CHECK(G.cock_zoom == 1, "two swipes down zoom back out (%.2f)", G.cock_zoom);
    CHECK(!cockpit_sharp(), "and the usual pictures come back");
    CHECK(fabsf(G.view.fov_y - 1.05f) < 0.01f, "the usual view (%.2f)", G.view.fov_y);
    snap("06q2_cockpit_unzoomed");
    /* the PC's mouse wheel goes through the same zoom */
    in.zoom = 1.12f; frame(); in.zoom = 0;
    CHECK(G.cock_zoom > 1.1f, "the mouse wheel should zoom too (%.2f)", G.cock_zoom);
    in.zoom = 1 / 1.12f; frame(); in.zoom = 0;
    G.set.look_spring = spring;
    look(0, 0);
}

/* the v0.25 cockpit systems, parked with both engines running: side screens, lights, fuel */
static void test_cockpit_systems(void)
{
    Aircraft *a = &G.ac;
    look(0, 0);
    CHECK(tap_action(ACT_MFD_L), "left screen on view");
    CHECK(cockpit_mfd_zoomed() == 0, "tapping the left screen should zoom it (%d)", cockpit_mfd_zoomed());
    snap("06d_mfd_zoom_tad");
    tap_osb(6);
    CHECK(cockpit_mfd_page(0) == PG_TAD, "TAD stays on");
    tap_osb(1);
    CHECK(cockpit_mfd_page(0) == PG_WPN, "the WPN button should show the weapons page (%d)", cockpit_mfd_page(0));
    int sel = weapons_selected();
    tap_osb(16);
    CHECK(weapons_selected() != sel || weapons_count(sel) == 0, "NEXT should pick another weapon");
    snap("06e_mfd_zoom_wpn");
    tap(60, 300);
    CHECK(cockpit_mfd_zoomed() < 0, "a tap outside should close the zoomed screen");
    CHECK(tap_action(ACT_MFD_R), "right screen on view");
    tap_osb(2);
    CHECK(cockpit_mfd_page(1) == PG_ENG, "right screen on ENG");
    tap(60, 440);
    CHECK(cockpit_mfd_zoomed() < 0, "closed again");

    /* the lights panel on the right console */
    look(0.6f, -0.5f);
    int lt = a->lights;
    CHECK(tap_tag("NAV LT"), "NAV light switch on screen");
    CHECK((a->lights ^ lt) == LT_NAV, "NAV switch should toggle the nav lights (%d -> %d)", lt, a->lights);
    CHECK(tap_tag("TAXI LT"), "TAXI light switch on screen");
    CHECK(a->lights & LT_TAXI, "taxi light on");
    int clt = a->cockpit_lt;
    CHECK(tap_tag("CKPT LT"), "cockpit lights knob on screen");
    CHECK(a->cockpit_lt != clt, "cockpit lights knob should turn (%d)", a->cockpit_lt);
    snap("06f_lights_panel");

    /* the fuel panel behind the engine start panel: crossfeed lets one pump feed both engines */
    look(-1.45f, -0.8f);
    CHECK(tap_tag("XFEED"), "crossfeed switch on screen");
    CHECK(a->xfeed, "crossfeed on");
    CHECK(tap_tag("FUEL L"), "left pump switch");
    CHECK(!a->pump[0], "left pump off");
    run(1);
    CHECK(!(cockpit_cautions(a) & (1u << CAU_L_PUMP)), "with crossfeed the left engine still gets pumped fuel");
    look(-1.45f, -0.8f);
    CHECK(tap_tag("XFEED"), "crossfeed switch again");
    run(0.5f);
    CHECK(cockpit_cautions(a) & (1u << CAU_L_PUMP), "with the left pump off and no crossfeed, L PUMP should light");
    look(-1.45f, -0.8f);
    snap("06g_fuel_panel");
    CHECK(tap_tag("FUEL L"), "left pump back on");
    CHECK(a->pump[0], "left pump on again");
    /* drop tank feed off: the tanks keep their fuel */
    float b = a->bingo;
    CHECK(tap_tag("BINGO"), "bingo knob on screen");
    CHECK(fabsf(a->bingo - b) > 50, "bingo knob should move the bingo fuel (%.0f -> %.0f)", b, a->bingo);
    a->bingo = b;
    look(0, 0);
    run(0.3f);
}

/* hold a height and speed and turn toward a point, until close to it */
static int fly_to(double x, double z, float alt, float spd, float secs)
{
    Aircraft *a = &G.ac;
    float pb = 0.05f;
    for (int i = 0; i < (int)(secs * 60) && !a->crashed; i++) {
        if (world_dist(a->x, a->z, x, z) < 600) return 1;
        float herr = wrapf(world_bearing(a->x, a->z, x, z) - a->heading);
        float bank = clampf(herr * 1.6f, -0.7f, 0.7f);
        float want_vs = clampf((alt - (float)a->y) * 0.06f, -7, 9);
        pb += (want_vs - a->vs) * 0.0004f;
        pb = clampf(pb, -0.1f, 0.25f);
        steer(clampf(pb + (want_vs - a->vs) * 0.02f, -0.15f, 0.3f), bank);
        a->throttle = clampf(0.55f + (spd - a->ias) * 0.06f, 0.08f, 1);
        frame();
    }
    return 0;
}

/* fly down a 3 degree slope from where the jet is now, land and stop */
static int final_approach(const Airport *ap)
{
    Aircraft *a = &G.ac;
    const PlaneSpec *s = &PLANES[a->type];
    double tan3 = tan(3.0 * M_PI / 180.0);
    double touch = -ap->len / 2 + 300;
    for (int i = 0; i < 60 * 400 && !a->on_ground && !a->crashed; i++) {
        double along, across;
        airport_local(ap, a->x, a->z, &along, &across);
        double dist = touch - along;
        if (dist < -2000) break;
        double want_y = ap->elev + s->gear_h + fmax(dist, 0) * tan3;
        float want_vs = -ac_speed(a) * 0.052f + (float)(want_y - a->y) * 0.15f;
        if (a->agl < 7) want_vs = -0.8f; /* flare */
        float want_pitch = clampf(0.05f + (want_vs - a->vs) * 0.06f, -0.12f, 0.22f);
        steer(want_pitch, line_bank(ap));
        float vref = a->vs_stall * 1.3f;
        a->throttle = clampf(0.4f + (vref - a->ias) * 0.08f, 0, 1);
        if (a->agl < 7) a->throttle = 0;
        frame();
    }
    log_ac("touchdown");
    double along, across;
    airport_local(ap, a->x, a->z, &along, &across);
    printf("  touchdown vs %.2f m/s, %.0f m from the centre line, %.0f m along\n", a->touchdown_vs, across, along);
    in.ly = in.lx = 0;
    in.held = BTN_CROSS;
    for (int i = 0; i < 60 * 90 && !ac_stopped(a) && !a->crashed; i++) { a->throttle = 0; frame(); }
    in.held = 0;
    airport_local(ap, a->x, a->z, &along, &across);
    log_ac("stopped");
    CHECK(fabs(across) < ap->width / 2 && fabs(along) < ap->len / 2, "should stop on the runway (%.0f along, %.0f across)", along, across);
    return !a->crashed;
}


/* ---- weapons: put the jet in the air pointing at a target, and aim like a player ---- */

static float aim_pitch;

static int nearest_target(int kind, double x, double z)
{
    const Target *t;
    int n = weapons_targets(&t), best = -1;
    double bd = 1e18;
    for (int i = 0; i < n; i++) {
        if (!t[i].alive || (kind >= 0 && t[i].kind != kind)) continue;
        double d = (t[i].x - x) * (t[i].x - x) + (t[i].z - z) * (t[i].z - z);
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

/* dist metres back from the target along hdg, height above it, diving at pitch, at speed */
static void setup_run(int ti, float hdg, float dist, float height, float speed)
{
    Aircraft *a = &G.ac;
    const Target *t;
    weapons_targets(&t);
    double x = t[ti].x - sinf(hdg) * dist, z = t[ti].z - cosf(hdg) * dist;
    float pitch = -atan2f(height, dist);
    a->x = x; a->z = z; a->y = t[ti].y + height;
    a->on_ground = 0; a->park_brake = 0; a->gear = 0; a->gear_down = 0; a->flaps = 0;
    a->ap_on = 0; a->canopy_open = 0; a->canopy = 0;
    rot_from_hpb(a->rot, hdg, pitch, 0);
    for (int k = 0; k < 3; k++) a->vel[k] = a->rot[6 + k] * speed;
    a->rate[0] = a->rate[1] = a->rate[2] = 0;
    a->throttle = 0.6f;
    aim_pitch = 0;
    G.chase_hdg = hdg;
}

/* steer like a player: move the gun pipper (or the nose, before there is one) onto the target */
static void aim_with(int ti, float extra_pitch, int drop)
{
    Aircraft *a = &G.ac;
    const Target *t;
    weapons_targets(&t);
    double tx = t[ti].x - a->x, tz = t[ti].z - a->z, ty = t[ti].y + 1.0 - a->y;
    float t_el = atan2f((float)ty, (float)sqrt(tx * tx + tz * tz));
    float herr = wrapf(world_bearing(a->x, a->z, t[ti].x, t[ti].z) - a->heading);
    double p[3];
    float err = 0;
    if (drop ? weapons_drop_point(p) : weapons_gun_point(p)) {
        double px = p[0] - a->x, pz = p[2] - a->z, py = p[1] - a->y;
        float p_el = atan2f((float)py, (float)sqrt(px * px + pz * pz));
        err = t_el - p_el;
        float perr = wrapf(atan2f((float)px, (float)pz) - atan2f((float)tx, (float)tz));
        herr -= perr * 0.5f;
    } else {
        err = t_el - a->pitch;
    }
    aim_pitch += err * (drop ? 0.04f : 0.15f);
    aim_pitch = clampf(aim_pitch, -0.1f, 0.1f);
    steer(a->pitch + err * (drop ? 3.0f : 8.0f) + aim_pitch + extra_pitch, clampf(herr * 6.0f, -0.35f, 0.35f));
}

static void aim_at(int ti, float extra_pitch) { aim_with(ti, extra_pitch, 0); }

static float target_dist(int ti)
{
    const Target *t;
    weapons_targets(&t);
    return (float)world_dist(G.ac.x, G.ac.z, t[ti].x, t[ti].z);
}

static int count_kind(int kind)
{
    const Target *t;
    int n = weapons_targets(&t), c = 0;
    for (int i = 0; i < n; i++) c += t[i].alive && t[i].kind == kind;
    return c;
}

/* the base car: walk to it, drive down the road to the main base, get out, open the ops building,
 * and bump into a building instead of driving through it */
static void car_test(const Airport *ap)
{
    CHECK(G.car_placed, "the base car should be parked once you climb out");
    double dx, dz;
    float sy = sinf(G.car_yaw), cy = cosf(G.car_yaw);
    dx = G.car_x - cy * 1.45 - sy * 0.3; dz = G.car_z + sy * 1.45 - cy * 0.3;
    /* a few steps back and to the front, looking at it */
    G.walk_x = G.car_x - cy * 4.5 + sy * 4.0; G.walk_z = G.car_z + sy * 4.5 + cy * 4.0;
    G.walk_yaw = atan2f((float)(G.car_x - G.walk_x), (float)(G.car_z - G.walk_z)); G.look_pitch = -0.2f;
    run(0.2f);
    snap("20e_car_parked");
    G.look_pitch = 0;
    G.walk_x = dx; G.walk_z = dz; G.walk_yaw = G.car_yaw + 1.57f;
    run(0.3f);
    CHECK(G.walk_target == WT_CAR, "at the car's door X should drive it (target %d, '%s')", G.walk_target, G.walk_prompt);
    press(BTN_CROSS);
    CHECK(G.mode == M_DRIVE, "X at the door should get you in the car (mode %d)", G.mode);
    double x0 = G.car_x, z0 = G.car_z;
    in.held |= BTN_R; run(3); in.held &= ~BTN_R;
    CHECK(G.car_speed > 6, "the car should speed up with R held (%.1f m/s)", G.car_speed);
    CHECK(world_dist(x0, z0, G.car_x, G.car_z) > 15, "the car should move (%.1f m)", world_dist(x0, z0, G.car_x, G.car_z));
    snap("20f_car_driving");
    in.held |= BTN_L;
    for (int i = 0; i < 60 * 4 && G.car_speed > 0.3f; i++) frame();
    in.held &= ~BTN_L;
    CHECK(fabsf(G.car_speed) < 0.5f, "L should stop the car (%.1f m/s)", G.car_speed);
    /* down the road to the main base */
    double rd[4], sq[4], x, z;
    airport_base_road(ap, rd);
    airport_base_square(ap, sq);
    airport_point(ap, (rd[0] + rd[1]) / 2, airport_apron_far(ap) - 30, &x, &z);
    G.car_x = x; G.car_z = z; G.car_yaw = ap->hdg + 1.5708f; G.car_speed = 0;
    in.held |= BTN_R; run(11); in.held &= ~BTN_R;
    in.held |= BTN_L;
    for (int i = 0; i < 60 * 4 && G.car_speed > 0.3f; i++) frame();
    in.held &= ~BTN_L;
    double al, ac;
    airport_local(ap, G.car_x, G.car_z, &al, &ac);
    CHECK(ac > sq[2] && ac < sq[3], "driving down the road should reach the main base (%.0f m across, base from %.0f)", ac, sq[2]);
    snap("20g_car_main_base");
    press(BTN_TRIANGLE); run(0.3f);
    snap("20h_car_seat");
    press(BTN_TRIANGLE);
    /* drive straight at the ops building: the car stops at its wall */
    AirportSpot door = airport_spot_hq_door(ap);
    airport_point(ap, door.along, door.across - 30, &x, &z);
    G.car_x = x; G.car_z = z; G.car_yaw = ap->hdg + 1.5708f; G.car_speed = 0;
    in.held |= BTN_R; run(6); in.held &= ~BTN_R; run(1);
    airport_local(ap, G.car_x, G.car_z, &al, &ac);
    CHECK(ac < door.across + 1.5 - 1.8, "the car should stop at the ops building's porch (%.1f, porch at %.1f)", ac, door.across + 1.5);
    press(BTN_CROSS);
    CHECK(G.mode == M_WALK, "X with the car stopped should get you out (mode %d)", G.mode);
    airport_point(ap, door.along - 14, door.across - 22, &x, &z);
    G.walk_x = x; G.walk_z = z; G.walk_yaw = ap->hdg + 1.5708f - 0.45f; G.look_pitch = 0.05f;
    run(0.3f);
    snap("20i_main_base_ops");
    /* walk in through the door, up the aisle of the briefing room */
    double hq_wall = door.across + 1.5 + 2.4;
    double keep_cx = G.car_x, keep_cz = G.car_z;   /* the car is parked at the porch: move it out of the way */
    airport_point(ap, door.along - 30, door.across - 30, &G.car_x, &G.car_z);
    airport_point(ap, door.along, door.across - 1.0, &x, &z);
    G.walk_x = x; G.walk_z = z; G.walk_yaw = ap->hdg + 1.5708f;
    in.ly = -1; run(3.5f); in.ly = 0;
    airport_local(ap, G.walk_x, G.walk_z, &al, &ac);
    CHECK(ac > hq_wall + 1.0 && fabs(al - door.along) < 1.0, "walking through the ops building's door should take you inside (%.1f across, wall at %.1f)", ac, hq_wall);
    rooms_spot(ap, 0, &x, &z);
    G.walk_x = x; G.walk_z = z;
    run(0.3f);
    CHECK(G.walk_target == WT_HQ, "at the front of the briefing room X should open the briefing (target %d, '%s')", G.walk_target, G.walk_prompt);
    if (CAMP.state == CS_NONE) {
        press(BTN_CROSS);
        CHECK(G.mode == M_BRIEF, "X in the briefing room should open the briefing (mode %d)", G.mode);
        run(0.2f);
        snap("20k_ops_briefing");
        press(BTN_CIRCLE);
        press(BTN_CIRCLE);
        CHECK(G.mode == M_WALK, "backing out of the briefing should leave you walking (mode %d)", G.mode);
    }
    /* the walls beside the door still stop you */
    airport_point(ap, door.along + 6, door.across, &x, &z);
    G.walk_x = x; G.walk_z = z; G.walk_yaw = ap->hdg + 1.5708f;
    in.ly = -1; run(2); in.ly = 0;
    airport_local(ap, G.walk_x, G.walk_z, &al, &ac);
    CHECK(ac < hq_wall, "walking into the ops building's wall should stop you (%.1f, wall at %.1f)", ac, hq_wall);
    G.car_x = keep_cx; G.car_z = keep_cz;
    G.look_pitch = 0;
    /* night: headlights */
    double t0 = G.env.time;
    G.env.time = env_day(&G.env) * 86400.0 + 22.0 * 3600.0;
    G.walk_x = dx; G.walk_z = dz;
    sy = sinf(G.car_yaw); cy = cosf(G.car_yaw);
    G.walk_x = G.car_x - cy * 1.45 - sy * 0.3; G.walk_z = G.car_z + sy * 1.45 - cy * 0.3;
    run(0.2f);
    press(BTN_CROSS);
    press(BTN_SQUARE);
    airport_point(ap, door.along - 40, door.across - 60, &x, &z);
    G.car_x = x; G.car_z = z; G.car_yaw = ap->hdg + 1.5708f + 0.5f;
    run(1.5f);
    snap("20j_car_night_lights");
    press(BTN_SQUARE);
    press(BTN_CROSS);
    G.env.time = t0;
    run(0.2f);
}

static void weapons_test(const Airport *ap)
{
    Aircraft *a = &G.ac;
    (void)ap;
    G.env.time = env_day(&G.env) * 86400.0 + 13.0 * 3600.0;
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;

    /* the loadout screen: a ready-made set, then back to the standard one */
    G.back_mode = M_FLY; G.mode = M_LOADOUT; G.cursor2 = 0;
    run(0.2f);
    press(BTN_RIGHT);
    CHECK(G.ac.stores[2] == STORE_AGM65 && G.ac.stores[3] == STORE_AGM65 && G.ac.stores[7] == STORE_AGM65, "Tank hunter should load four Mavericks");
    snap("60_loadout_screen");
    press(BTN_LEFT);
    press(BTN_CIRCLE);
    CHECK(G.mode == M_FLY && G.ac.stores[4] == STORE_MK82, "closing the loadout screen with the standard set (mode %d)", G.mode);
    CHECK(weapons_gun_rounds() == GUN_ROUNDS, "the gun should be full");

    /* safe on the ground: the buttons keep their jobs */
    in.held |= BTN_L | BTN_R; in.pressed |= BTN_L | BTN_R; frame(); in.held = 0; frame();
    CHECK(weapons_armed(), "L and R together should arm the weapons");
    tap_hud(6);
    CHECK(!weapons_armed(), "the ARM button should make them safe again");
    tap_hud(6);
    CHECK(weapons_armed(), "the ARM button should arm them");

    /* strafe the truck column with the gun */
    double rx, rz;
    weapons_range_pos(&rx, &rz);
    int trucks0 = count_kind(TGT_TRUCK);
    CHECK(trucks0 == 6, "the range should have 6 trucks (%d)", trucks0);
    int shot_cockpit = 0, shot_chase = 0;
    for (int pass = 0; pass < 6 && (pass < 2 || count_kind(TGT_TRUCK) > trucks0 - 2) && !a->crashed; pass++) {
        int ti = nearest_target(TGT_TRUCK, rx, rz);
        if (ti < 0) break;
        const Target *t; weapons_targets(&t);
        float hdg = t[ti].hdg + (pass & 1 ? 1.2f : 0.4f);
        setup_run(ti, hdg, 3200, 520, 150);
        G.cam = pass == 1 ? CAM_CHASE : CAM_COCKPIT; G.cam_shown = G.cam;
        for (int i = 0; i < 60 * 30 && !a->crashed; i++) {
            float d = target_dist(ti);
            aim_at(ti, 0);
            int fire = d < 1700 && d > 450 && weapons_targets(&t) && t[ti].alive;
            if (fire) in.held |= BTN_CROSS; else in.held &= ~BTN_CROSS;
            frame();
            if (fire && weapons_firing() && !shot_cockpit && G.cam == CAM_COCKPIT && d < 800) { snap("61_gun_strafe_cockpit"); shot_cockpit = 1; }
            if (fire && weapons_firing() && !shot_chase && G.cam == CAM_CHASE && d < 900) { snap("62_gun_strafe_chase"); shot_chase = 1; }
            if (d < 450 || !t[ti].alive) break;
        }
        in.held &= ~BTN_CROSS;
        for (int i = 0; i < 60 * 3 && !a->crashed; i++) { steer(0.3f, 0); frame(); }
        printf("  strafing pass %d: %d trucks left, %d rounds left\n", pass + 1, count_kind(TGT_TRUCK), weapons_gun_rounds());
    }
    in.held = 0;
    CHECK(!a->crashed, "strafing: %s", a->crash_reason);
    CHECK(count_kind(TGT_TRUCK) <= trucks0 - 2, "the gun should destroy at least 2 trucks (%d left)", count_kind(TGT_TRUCK));
    CHECK(weapons_gun_rounds() < GUN_ROUNDS, "the gun should use rounds");
    listen("gun", 0.1f);

    /* the gun is louder than the engines: full throttle in the cockpit, then the same while firing.
     * Each level is heard twice and the second time kept, so the sounds have settled. */
    {
        G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
        a->throttle = 1;
        listen("drain_queued_sounds", 4);   /* the strafing's explosions still waiting to be heard */
        int rounds0 = weapons_gun_rounds();
        float lvl[3];
        static const int vols[3] = {10, 5, 0};
        for (int k = 0; k < 3; k++) {
            G.set.gun_vol = vols[k];
            in.held &= ~BTN_CROSS;
            for (int i = 0; i < 60 * 2; i++) { steer(0.05f, 0); a->throttle = 1; frame(); }
            listen("engines_full", 0.5f);
            float eng = listen("engines_full", 0.5f);
            in.held |= BTN_CROSS;
            for (int i = 0; i < 60 && !(weapons_firing() && weapons_gun_spin() > 0.99f); i++) { steer(0.05f, 0); frame(); }
            for (int i = 0; i < 10; i++) { steer(0.05f, 0); frame(); }
            listen("gun_over_engines", 0.25f);
            char nm[40]; snprintf(nm, sizeof nm, "gun_over_engines_vol%d", vols[k]);
            float gun = weapons_firing() ? listen(nm, 0.5f) : 0;
            in.held &= ~BTN_CROSS;
            lvl[k] = gun / (eng + 1e-6f);
            printf("  gun volume %d: engines %.3f, firing %.3f (%.1fx)\n", vols[k], eng, gun, lvl[k]);
        }
        in.held = 0;
        G.set.gun_vol = 10;
        CHECK(weapons_gun_rounds() < rounds0, "the gun should have fired for the loudness check");
        CHECK(lvl[0] > 3.0f, "firing, the gun should be well over the engines (%.1fx)", lvl[0]);
        CHECK(lvl[1] > 1.5f && lvl[1] < lvl[0] * 0.8f, "Gun volume 5 should be quieter than 10 but still over the engines (%.1fx, %.1fx)", lvl[1], lvl[0]);
        CHECK(lvl[2] > 0.7f && lvl[2] < 1.4f, "Gun volume Off should leave the engines as they are (%.1fx)", lvl[2]);
    }

    /* v0.73: the flyby camera stands still by the jet's path: the engines sound higher as the jet
     * comes and lower once it has gone by (Doppler) */
    {
        CHECK(sound_doppler(100) > 1.35f && sound_doppler(-100) < 0.8f && fabsf(sound_doppler(0) - 1) < 1e-4f,
              "Doppler: higher coming, lower going (%.2f, %.2f)", sound_doppler(100), sound_doppler(-100));
        G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
        for (int i = 0; i < 60; i++) { steer(0.05f, 0); a->throttle = 0.8f; frame(); }
        float p_chase = audio_loop_pitch(SND_ENGINE_EXT);
        G.cam = CAM_FLYBY; G.spot_ok = 0;
        float hi = 0, lo = 9, hi_t = -1, lo_t = -1;
        /* the pass is recorded as it happens (flyby_pass.wav beside the screenshots), to listen to */
        int per = AUDIO_RATE / 60;
        int16_t *rec = malloc((size_t)per * 600 * 4);
        for (int i = 0; i < 60 * 10; i++) {
            steer(0.05f, 0); a->throttle = 0.8f; frame();
            if (rec) audio_mix(rec + (size_t)i * per * 2, per);
            float p = audio_loop_pitch(SND_ENGINE_EXT) / p_chase;
            if (p > hi) { hi = p; hi_t = i; }
            if (hi_t >= 0 && p < lo) { lo = p; lo_t = i; }
            if (i == 30) snap("63b_flyby_coming");
        }
        printf("  flyby: engines %.2fx their pitch coming, %.2fx going away (%.0f knots)\n", hi, lo, a->ias * 1.944f);
        if (rec) {
            char path[256];
            snprintf(path, sizeof path, "%s/flyby_pass.wav", outdir);
            FILE *f = fopen(path, "wb");
            if (f) {
                unsigned hdr[11], bytes = (unsigned)per * 600 * 4;
                memcpy(&hdr[0], "RIFF", 4); hdr[1] = 36 + bytes; memcpy(&hdr[2], "WAVE", 4);
                memcpy(&hdr[3], "fmt ", 4); hdr[4] = 16; hdr[5] = 1 | (2 << 16); hdr[6] = AUDIO_RATE;
                hdr[7] = AUDIO_RATE * 4; hdr[8] = 4 | (16 << 16); memcpy(&hdr[9], "data", 4); hdr[10] = bytes;
                fwrite(hdr, 4, 11, f);
                fwrite(rec, 4, (size_t)per * 600, f);
                fclose(f);
            }
            free(rec);
        }
        G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
        run(0.2f);
        CHECK(hi > 1.15f && lo < 0.87f && lo_t > hi_t, "the flyby camera should hear the jet higher coming, lower going (%.2f at %.0f, %.2f at %.0f)", hi, hi_t, lo, lo_t);
    }

    /* burning wrecks, seen from behind the jet flying low over them */
    {
        int ti = -1;
        const Target *t;
        int n = weapons_targets(&t);
        for (int i = 0; i < n; i++) if (!t[i].alive) { ti = i; break; }
        if (ti >= 0) {
            setup_run(ti, t[ti].hdg + 0.5f, 900, 120, 110);
            G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
            for (int i = 0; i < 60 * 4; i++) { aim_at(ti, 0.05f); frame(); }
            snap("65_burning_wrecks");
        }
    }

    /* a Mk-82 on a tank: level at 700 m, let go when the bomb dot is on it */
    while (weapons_selected() != WPN_MK82) press(BTN_TRIANGLE);
    {
        int ti = nearest_target(TGT_TANK, rx, rz);
        int bombs0 = weapons_count(WPN_MK82);
        setup_run(ti, 0.8f, 4500, 700, 160);
        rot_from_hpb(a->rot, 0.8f, 0.02f, 0);
        for (int k = 0; k < 3; k++) a->vel[k] = a->rot[6 + k] * 160;
        a->vel[1] = 0;
        G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
        int dropped = 0;
        const Target *t; weapons_targets(&t);
        for (int i = 0; i < 60 * 40 && !a->crashed && !dropped; i++) {
            float herr = wrapf(world_bearing(a->x, a->z, t[ti].x, t[ti].z) - a->heading);
            double p[3];
            float bank = herr * 4;
            if (weapons_drop_point(p)) {
                double cross = (t[ti].x - p[0]) * cos(a->heading) - (t[ti].z - p[2]) * sin(a->heading);
                bank = (float)cross * 0.012f - a->rate[2] * 0.0f;
            }
            steer(0.06f, clampf(bank, -0.3f, 0.3f));
            a->throttle = 0.7f;
            frame();
            if (weapons_drop_point(p)) {
                /* along the way in: is the dot past the tank yet? */
                double fx = sinf(a->heading), fz = cosf(a->heading);
                double along = (t[ti].x - p[0]) * fx + (t[ti].z - p[2]) * fz;
                if (along < 3 && target_dist(ti) < 3500) {
                    printf("    release: along %.1f m, drop point %.1f m from the tank, %.0f m away, alt %.0f\n", along, world_dist(p[0], p[2], t[ti].x, t[ti].z), target_dist(ti), a->y - t[ti].y);
                    snap("63_bomb_pipper");
                    press(BTN_CIRCLE);
                    dropped = 1;
                }
            }
        }
        CHECK(dropped && weapons_count(WPN_MK82) == bombs0 - 1, "a Mk-82 should drop (%d left of %d)", weapons_count(WPN_MK82), bombs0);
        G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
        float hp0 = t[ti].hp;
        int boom = 0;
        for (int i = 0; i < 60 * 25 && !a->crashed; i++) {
            steer(0.06f, 0);
            frame();
            if (t[ti].hp < hp0 || !t[ti].alive) { boom = 1; break; }
        }
        run(0.25f);
        snap("64_bomb_explosion_from_jet");
        { double bp[3]; weapons_last_blast(bp); printf("    Mk-82 went off %.1f m from the tank\n", world_dist(bp[0], bp[2], t[ti].x, t[ti].z)); }
        CHECK(boom, "the Mk-82 should hit the tank it was aimed at (hp %.0f)", t[ti].hp);
        printf("  Mk-82: tank %s (hp %.0f)\n", t[ti].alive ? "damaged" : "destroyed", t[ti].hp);
    }

    /* a Maverick: lock, fire and forget */
    while (weapons_selected() != WPN_MAVERICK) press(BTN_TRIANGLE);
    {
        int ti = nearest_target(TGT_TANK, rx, rz);
        int m0 = weapons_count(WPN_MAVERICK);
        setup_run(ti, 2.2f, 6000, 900, 150);
        G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
        for (int i = 0; i < 60; i++) { aim_at(ti, 0); frame(); }
        press(BTN_CIRCLE);
        CHECK(weapons_lock() >= 0, "the first O with a Maverick should lock a target");
        snap("66_maverick_lock");
        /* the pod follows the lock: its screen shows the tank live */
        if (tgp_have()) {
            for (int i = 0; i < 5; i++) { aim_at(ti, 0); frame(); }
            CHECK(tgp_track() == weapons_lock(), "the pod should follow the Maverick's lock (%d, %d)", tgp_track(), weapons_lock());
            look(0, 0);
            CHECK(tap_action(ACT_MFD_L), "left screen on view for the pod");
            tap_osb(3);
            tap_osb(7);
            CHECK(cockpit_tgp_live(NULL, NULL, NULL), "with a Maverick picked the zoomed pod screen should be live");
            for (int i = 0; i < 3; i++) { aim_at(ti, 0); frame(); }
            snap("66a_maverick_live");
            tap(60, 300);
            tgp_set_fov(TGP_WIDE);
        }
        int locked = weapons_lock();
        press(BTN_CIRCLE);
        CHECK(weapons_count(WPN_MAVERICK) == m0 - 1, "the second O should fire the Maverick");
        G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
        const Target *t; weapons_targets(&t);
        int shot = 0;
        for (int i = 0; i < 60 * 30 && !a->crashed && t[locked].alive; i++) {
            steer(0.02f, 0.3f);
            frame();
            if (i == 60 * 2 && !shot) { snap("67_maverick_away"); shot = 1; }
        }
        CHECK(!t[locked].alive, "the Maverick should destroy the %s it was locked on", locked >= 0 ? "target" : "?");
    }

    /* the targeting pod: open it on the left screen, tap the tank in its picture to lock it,
     * then a GBU-12 from level flight rides the laser down onto it */
    if (weapons_count(WPN_GBU12) > 0) {
        while (weapons_selected() != WPN_GBU12) press(BTN_TRIANGLE);
        int ti = -1;
        { const Target *t; int n = weapons_targets(&t);
          for (int i = 0; i < n; i++) if (t[i].alive && t[i].group == 0 && (t[i].kind == TGT_TANK || t[i].kind == TGT_TRUCK)) { ti = i; break; } }
        CHECK(ti >= 0, "a range vehicle left for the GBU-12");
        if (ti >= 0) {
            setup_run(ti, 0.6f, 6500, 1500, 150);
            rot_from_hpb(a->rot, 0.6f, 0, 0);
            for (int k = 0; k < 3; k++) a->vel[k] = a->rot[6 + k] * 150;
            G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
            weapons_set_lock(-1);
            look(0, 0);
            for (int i = 0; i < 20; i++) { steer(0, 0); frame(); }
            tgp_bore();
            CHECK(tap_action(ACT_MFD_L), "left screen on view in flight");
            tap_osb(3);
            CHECK(cockpit_mfd_page(0) == PG_TGP, "the TGP button should show the pod page (%d)", cockpit_mfd_page(0));
            const Target *t; weapons_targets(&t);
            /* tap where the tank shows, twice: the first turns the pod there, the second locks it */
            for (int k = 0; k < 3 && tgp_track() != ti; k++) {
                float u, v;
                if (!tgp_project(t[ti].x, t[ti].y + 1, t[ti].z, &u, &v, NULL)) break;
                /* with a GBU-12 picked the pod's screen is its live picture, the whole glass */
                float lx, ly, lw;
                CHECK(cockpit_tgp_live(&lx, &ly, &lw), "with a GBU-12 picked the zoomed pod screen should be live");
                u = clampf(u, -0.9f, 0.9f); v = clampf(v, -0.9f, 0.9f);
                soft_draw = 1; tap(lx + lw / 2 + u * lw / 2, ly + lw / 2 + v * lw / 2); soft_draw = 0;
            }
            CHECK(tgp_track() == ti, "tapping the tank in the pod picture should lock it (%d, want %d)", tgp_track(), ti);
            CHECK(weapons_lock() == ti, "the pod lock should be the weapons lock too");
            tap_osb(7);
            CHECK(tgp_fov_idx() == TGP_ZOOM, "ZOOM should narrow the pod picture");
            snap("66b_tgp_zoom");
            /* the live picture stays up while the bomb falls */
            int g0 = weapons_count(WPN_GBU12), dropped = 0, lased = 0;
            for (int i = 0; i < 60 * 60 && !a->crashed && t[ti].alive; i++) {
                steer(0, 0);
                if (!dropped) {
                    /* keep the tank dead ahead, drop about 3 km out */
                    double dx = t[ti].x - a->x, dz = t[ti].z - a->z;
                    float want = atan2f((float)dx, (float)dz);
                    in.lx = clampf(wrapf(want - a->heading) * 3.0f - a->bank * 2.0f, -0.4f, 0.4f);
                    if (sqrt(dx * dx + dz * dz) < 3000) { press(BTN_CIRCLE); dropped = 1; continue; }
                }
                frame();
                if (tgp_lasing()) lased = lased ? lased : 1;
                if (dropped && i % 120 == 0 && lased == 1) { snap("66c_tgp_lasing"); lased = 2; }
                if (dropped && !t[ti].alive) { for (int k = 0; k < 50; k++) { steer(0, 0); frame(); } snap("66d_tgp_live_hit"); }
            }
            tap(60, 300);
            CHECK(!cockpit_tgp_live(NULL, NULL, NULL), "a tap off the screen should close the live picture");
            CHECK(dropped && weapons_count(WPN_GBU12) == g0 - 1, "a GBU-12 should drop");
            CHECK(lased, "the pod should lase while the GBU-12 falls");
            { double bp[3]; weapons_last_blast(bp); printf("  GBU-12: went off %.1f m from the target\n", world_dist(bp[0], bp[2], t[ti].x, t[ti].z)); }
            CHECK(!t[ti].alive, "the lased GBU-12 should destroy the target (hp %.0f)", t[ti].hp);
        }
    }

    /* rockets: two pairs at an AA gun */
    while (weapons_selected() != WPN_ROCKETS) press(BTN_TRIANGLE);
    {
        int ti = nearest_target(TGT_AAA, rx, rz);
        int r0 = weapons_count(WPN_ROCKETS);
        setup_run(ti, 1.0f, 2600, 500, 140);
        G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
        int fired = 0;
        const Target *t; weapons_targets(&t);
        double dot[3] = {0, 0, 0};
        for (int i = 0; i < 60 * 20 && !a->crashed; i++) {
            /* put the rocket dot on the gun, fire when close enough */
            double p[3];
            if (weapons_drop_point(p) && fired < 2 && i % 15 == 0) {
                float d = target_dist(ti), miss = (float)world_dist(p[0], p[2], t[ti].x, t[ti].z);
                if (d < 1300 && (miss < 8 || d < 1000)) {
                    printf("    rockets away: dot %.1f m from the AA gun, %.0f m out\n", miss, d);
                    memcpy(dot, p, sizeof dot);
                    press(BTN_CIRCLE); fired++;
                    if (fired == 2) snap("68_rockets");
                    continue;
                }
            }
            aim_with(ti, 0, 1);
            frame();
            if (target_dist(ti) < 600) break;
        }
        for (int i = 0; i < 60 * 3; i++) { steer(0.3f, 0); frame(); }
        CHECK(weapons_count(WPN_ROCKETS) == r0 - 4, "two O presses should fire 4 rockets (%d -> %d)", r0, weapons_count(WPN_ROCKETS));
        {
            double bp[3]; weapons_last_blast(bp);
            float off = (float)world_dist(bp[0], bp[2], dot[0], dot[2]);
            printf("  rockets: AA gun %s, last pair went off %.1f m from where the dot showed (hp %.0f)\n", count_kind(TGT_AAA) < 2 ? "destroyed" : "missed", off, t[ti].hp);
            /* rockets scatter on purpose (up to 1.8 m/s each way), and in this shallow dive a little
             * up or down scatter moves the hit a long way along the ground: one rocket can land 40 m
             * from the dot, depending on the random numbers before it */
            CHECK(off < 48, "rockets should land near the rocket dot (%.1f m off)", off);
        }
    }

    /* pictures: a close strafing run and a bomb going off, seen from outside */
    {
        int ti = nearest_target(TGT_TRUCK, rx, rz);
        if (ti >= 0) {
            const Target *t; weapons_targets(&t);
            setup_run(ti, t[ti].hdg + 0.7f, 1300, 200, 120);
            G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
            int fired = 0;
            for (int i = 0; i < 60 * 12 && !a->crashed && t[ti].alive; i++) {
                aim_at(ti, 0);
                float d = target_dist(ti);
                if (d < 900) in.held |= BTN_CROSS;
                frame();
                if (weapons_firing()) fired++;
                if (fired == 70) {
                    G.cam = CAM_ORBIT; G.cam_shown = CAM_ORBIT;
                    G.orbit_yaw = a->heading + 3.14159f - 0.35f; G.orbit_pitch = 0.08f; G.orbit_dist = 32;
                    snap("69_strafe_close");
                    G.orbit_dist = 0;
                    break;
                }
            }
            in.held = 0;
            for (int i = 0; i < 60 * 3; i++) { steer(0.3f, 0); frame(); }
        }
        while (weapons_selected() != WPN_MK82 && weapons_count(WPN_MK82) > 0) press(BTN_TRIANGLE);
        ti = nearest_target(TGT_BUNKER, rx, rz);
        if (ti >= 0 && weapons_count(WPN_MK82) > 0) {
            const Target *t; weapons_targets(&t);
            setup_run(ti, 2.6f, 2500, 300, 140);
            rot_from_hpb(a->rot, 2.6f, 0.03f, 0);
            for (int k = 0; k < 3; k++) a->vel[k] = a->rot[6 + k] * 140;
            a->vel[1] = 0;
            G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
            int dropped = 0;
            for (int i = 0; i < 60 * 30 && !a->crashed && !dropped; i++) {
                double p[3];
                float bank = 0;
                if (weapons_drop_point(p)) {
                    double cross = (t[ti].x - p[0]) * cos(a->heading) - (t[ti].z - p[2]) * sin(a->heading);
                    bank = (float)cross * 0.012f;
                }
                steer(0.05f, clampf(bank, -0.3f, 0.3f));
                frame();
                if (weapons_drop_point(p)) {
                    double along = (t[ti].x - p[0]) * sin(a->heading) + (t[ti].z - p[2]) * cos(a->heading);
                    if (along < 3) { press(BTN_CIRCLE); dropped = 1; }
                }
            }
            G.cam = CAM_ORBIT; G.cam_shown = CAM_ORBIT;
            G.orbit_dist = 60;
            float hp0 = t[ti].hp;
            for (int i = 0; i < 60 * 20 && !a->crashed; i++) {
                steer(0.05f, 0);
                frame();
                {
                    /* the camera beyond the jet, looking past it down at the bunker */
                    double hd = world_dist(a->x, a->z, t[ti].x, t[ti].z);
                    G.orbit_yaw = world_bearing(t[ti].x, t[ti].z, a->x, a->z);
                    G.orbit_pitch = atan2f((float)(a->y - t[ti].y), (float)hd);
                }
                if (t[ti].hp < hp0) { run(0.07f); snap("70_bomb_explosion"); break; }
            }
            run(1.5f);
            snap("71_bomb_smoke");
            G.orbit_dist = 0;
            printf("  bunker after one Mk-82: hp %.0f of 900\n", t[ti].hp);
        }
    }
    CHECK(!a->crashed, "weapons runs: %s", a->crash_reason);
    tap_hud(6);
    CHECK(!weapons_armed(), "safe again");
}

/* the campaign: briefing, loadout with fuel tanks, a CAS sortie with the JTAC, back to base, debrief */
static void park_at(const Airport *ap)
{
    Aircraft *a = &G.ac;
    double x, z;
    airport_point(ap, -ap->len / 2 + 40, 0, &x, &z);
    ac_init(a, PLANE_A10, x, z, ap->hdg);
    panels_all_normal();   /* a jet ready to fly: power on, switches set */
    a->park_brake = 1; a->throttle = 0;
    run(1.0f);
}

static void campaign_test(const Airport *ap)
{
    Aircraft *a = &G.ac;
    G.env.time = env_day(&G.env) * 86400.0 + 14.0 * 3600.0;
    weapons_set_armed(0);
    park_at(ap);
    CHECK(campaign_at_base(), "parked at the start airport should count as the campaign base");
    CHECK(CAMP.day == 1 && CAMP.state == CS_NONE, "a new war starts on day 1 with no sortie (day %d state %d)", CAMP.day, CAMP.state);
    float front0 = CAMP.front_km;

    /* the pause menu has Missions, which opens the briefing */
    G.back_mode = M_FLY; G.mode = M_PAUSE; G.cursor = 0; run(0.2f);
    press(BTN_DOWN); press(BTN_CROSS); run(0.2f);
    CHECK(G.mode == M_BRIEF, "Missions in the pause menu should open the briefing (mode %d)", G.mode);
    snap("80_briefing");
    press(BTN_DOWN); run(0.1f); snap("80b_briefing_strike"); press(BTN_UP);
    CHECK(CAMP.offer[0].type == MIS_CAS, "the first offer should be close air support");

    /* take it: the loadout screen comes up with the suggested set; switch to deep strike to try the tanks */
    press(BTN_CROSS); run(0.2f);
    CHECK(G.mode == M_LOADOUT, "taking a mission should open the loadout screen (mode %d)", G.mode);
    a->fuel = PLANES[PLANE_A10].fuel_max;
    for (int i = 0; i < NUM_LOADOUTS && ac_tanks(a) == 0; i++) press(BTN_RIGHT);
    CHECK(ac_tanks(a) == 2, "the deep strike set should hang two fuel tanks (%d)", ac_tanks(a));
    snap("81_loadout_fuel_tanks");
    press(BTN_CIRCLE); run(0.2f);
    CHECK(G.mode == M_FLY && CAMP.state == CS_ACTIVE, "closing the loadout should start the sortie (mode %d state %d)", G.mode, CAMP.state);
    CHECK(a->fuel > PLANES[PLANE_A10].fuel_max + 3000, "the two tanks should come full (%.0f kg)", a->fuel);
    CHECK(weapons_alive(1, 0) == 6 && weapons_alive(1, 1) == 4, "CAS should put down 6 enemies and 4 friendlies (%d, %d)", weapons_alive(1, 0), weapons_alive(1, 1));
    run(0.5f);
    snap("82_sortie_start");

    /* fly in: put the jet 8 km out, heading for the fight */
    {
        float hdg = world_bearing(a->x, a->z, CAMP.m.x, CAMP.m.z);
        double gy = world_height(CAMP.m.x, CAMP.m.z);
        a->x = CAMP.m.x - sinf(hdg) * 8000; a->z = CAMP.m.z - cosf(hdg) * 8000; a->y = gy + 900;
        a->on_ground = 0; a->park_brake = 0; a->gear = 0; a->gear_down = 0; a->flaps = 0; a->canopy_open = 0; a->canopy = 0;
        rot_from_hpb(a->rot, hdg, 0, 0);
        for (int k = 0; k < 3; k++) a->vel[k] = a->rot[6 + k] * 120;
        a->throttle = 0.7f;
        G.chase_hdg = hdg;
    }
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    int shot = 0;
    for (int i = 0; i < 60 * 24 && CAMP.step < 4 && !a->crashed; i++) {
        float hdg = world_bearing(a->x, a->z, CAMP.m.x, CAMP.m.z);
        steer(0.0f, clampf(wrapf(hdg - a->heading) * 4, -0.4f, 0.4f));
        frame();
        if (CAMP.step == 2 && !shot) { run(0.5f); snap("83_jtac_radio"); shot = 1; }
    }
    CHECK(CAMP.step >= 4, "the JTAC should mark the target and clear us hot (step %d)", CAMP.step);
    /* the wingman joined up after take-off and holds formation on the right */
    CHECK(weapons_wing_up() && weapons_wing_state() == WG_FORM, "Warthog 2 should be flying with us (state %d)", weapons_wing_state());
    {
        double wp[4];
        weapons_wing_where(wp);
        double d = sqrt((wp[0] - a->x) * (wp[0] - a->x) + (wp[1] - a->y) * (wp[1] - a->y) + (wp[2] - a->z) * (wp[2] - a->z));
        printf("  wingman %.0f m away\n", d);
        CHECK(d < 160, "Warthog 2 should have closed up into formation (%.0f m)", d);
        G.look_yaw = 1.8f; G.look_pitch = 0.05f;   /* a look out to the right, a little back */
        snap("83b_wingman_formation");
        G.look_yaw = 0; G.look_pitch = 0;
    }
    {
        const Target *t;
        int n = weapons_targets(&t), marked = 0;
        for (int i = 0; i < n; i++) marked += t[i].group == 1 && t[i].side == 0 && t[i].marked;
        CHECK(marked == 6, "all 6 enemies should be marked (%d)", marked);
    }
    run(0.4f);
    snap("84_cleared_hot");
    /* the fight from the side: green smoke on the friendlies, red on the enemy */
    {
        G.cam = CAM_ORBIT; G.cam_shown = CAM_ORBIT;
        double sx = a->x, sy = a->y, sz = a->z;
        float hdg = CAMP.m.axis;      /* from behind the friendlies, looking at the enemy */
        double fx = CAMP.m.x - sinf(hdg) * 700, fz = CAMP.m.z - cosf(hdg) * 700;
        a->x = fx; a->z = fz; a->y = world_height(fx, fz) + 75;
        rot_from_hpb(a->rot, hdg, -0.05f, 0);
        for (int k = 0; k < 3; k++) a->vel[k] = a->rot[6 + k] * 90;
        G.chase_hdg = hdg;
        G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
        run(0.6f);
        snap("85_cas_smoke");
        G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
        run(0.3f);
        snap("85b_cas_smoke_cockpit");
        a->x = sx; a->y = sy; a->z = sz;
        G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    }

    /* send the wingman in: it makes gun runs on the marked enemies */
    {
        int fr0 = CAMP.fr_lost;
        weapons_wing_order(1);
        run(0.1f);
        CHECK(weapons_wing_state() == WG_ATTACK, "the WING order should send Warthog 2 in (state %d)", weapons_wing_state());
        CHECK(strstr(CAMP.radio[0].text, "going after"), "Warthog 2 should say what it is going after (%s)", CAMP.radio[0].text);
        int shot = 0;
        for (int i = 0; i < 60 * 90 && weapons_wing_kills() < 1 && !a->crashed; i++) {
            steer(0.0f, 0.15f);   /* orbit overhead */
            if (a->y - world_height(a->x, a->z) < 700) steer(0.1f, 0.15f);
            frame();
            if (!shot && weapons_wing_rounds() < 1150) {
                /* a look at it on its gun run, from just behind it */
                double wp[4], sx = a->x, sy = a->y, sz = a->z;
                float sr[9], sv[3];
                memcpy(sr, a->rot, sizeof sr); memcpy(sv, a->vel, sizeof sv);
                weapons_wing_where(wp);
                a->x = wp[0] - sinf((float)wp[3]) * 110 - cosf((float)wp[3]) * 25; a->z = wp[2] - cosf((float)wp[3]) * 110 + sinf((float)wp[3]) * 25; a->y = wp[1] + 25;
                rot_from_hpb(a->rot, (float)wp[3], -0.3f, 0);
                G.chase_hdg = (float)wp[3];
                G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
                snap("85c_wingman_gun_run");
                G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
                a->x = sx; a->y = sy; a->z = sz;
                memcpy(a->rot, sr, sizeof sr); memcpy(a->vel, sv, sizeof sv);
                shot = 1;
            }
        }
        printf("  wingman: %d killed, %d rounds left, hp %.0f\n", weapons_wing_kills(), weapons_wing_rounds(), weapons_wing_hp());
        CHECK(weapons_wing_rounds() < 1150, "Warthog 2 should have fired its gun");
        CHECK(weapons_wing_kills() >= 1, "Warthog 2 should destroy something with its gun runs (%d)", weapons_wing_kills());
        CHECK(CAMP.fr_lost == fr0, "Warthog 2 should not hit friendlies (%d)", CAMP.fr_lost - fr0);
        weapons_wing_order(0);
        run(0.1f);
        CHECK(weapons_wing_state() == WG_FORM, "REJOIN should bring Warthog 2 back (state %d)", weapons_wing_state());
    }

    /* a friendly gets hit: the JTAC calls cease fire */
    {
        const Target *t;
        int n = weapons_targets(&t);
        for (int i = 0; i < n; i++) if (t[i].group == 1 && t[i].side == 1 && t[i].alive) { weapons_hit_target(i, 9999); break; }
        run(0.2f);
        CHECK(CAMP.fr_lost == 1 && strstr(CAMP.radio[0].text, "Cease fire"), "hitting a friendly should bring a cease fire call (%d, %s)", CAMP.fr_lost, CAMP.radio[0].text);
        CHECK(audio_play_count(SND_RADIO_ON) > 0 && audio_loop_level(SND_RADIO) > 0.1f, "a radio call opens the squelch and hisses while it's spoken (%.2f)", audio_loop_level(SND_RADIO));
        CHECK(campaign_radio_spoken(0) ? audio_loop_level(SND_VOICE_URGENT) < 0.01f
              : audio_loop_level(SND_VOICE_URGENT) > 0.1f && audio_loop_level(SND_VOICE_CALM) < 0.01f && audio_loop_level(SND_VOICE_DEEP) < 0.01f,
              "the JTAC's call should carry his quick radio voice, or its recorded clip with no loop under it (%.2f, spoken %d)", audio_loop_level(SND_VOICE_URGENT), campaign_radio_spoken(0));
        CHECK(campaign_radio_spoken(0) ? audio_clip_count("rv_jtac_cease") + audio_clip_count("rv_magic_cease") > 0 : 1,
              "the cease-fire call should be a recorded line (spoken %d)", campaign_radio_spoken(0));
        listen("radio_call", 1.0f);
        n = weapons_targets(&t);
        for (int i = 0; i < n; i++) if (t[i].group == 1 && t[i].side == 0) weapons_hit_target(i, 9999);
        run(0.3f);
    }
    CHECK(CAMP.state == CS_DONE, "destroying every enemy should finish the CAS (state %d)", CAMP.state);
    snap("86_cleared_rtb");
    CHECK(audio_play_count(SND_RADIO_OFF) > 0, "the squelch should close after a radio call");
    /* each speaker has a radio voice of their own, and Settings > Radio voices turns them off */
    {
        float p1, p2;
        CHECK(campaign_voice("Magic (AWACS)", &p1) == SND_VOICE_DEEP && campaign_voice("Fort Talon Tower", &p2) == SND_VOICE_CALM
              && campaign_voice("Hammer (JTAC)", &p2) == SND_VOICE_URGENT, "Magic, the tower and the JTAC should each have their own voice");
        int v1 = campaign_voice("Viper 3", &p1), v2 = campaign_voice("Viper 3", &p2);
        CHECK(v1 == v2 && p1 == p2 && p1 >= 0.9f && p1 <= 1.16f, "anyone else should sound the same every time (%d %.2f)", v1, p1);
        G.set.voices = 0;
        campaign_say("Magic (AWACS)", "Warthog 1, Magic, picture clean. No bandits.");
        run(0.4f);
        CHECK(audio_loop_level(SND_RADIO) > 0.1f && audio_loop_level(SND_VOICE_DEEP) < 0.01f, "with Radio voices off only the hiss plays (%.2f)", audio_loop_level(SND_VOICE_DEEP));
        G.set.voices = 1;
        run(0.1f);
        CHECK(campaign_radio_spoken(0) ? audio_loop_level(SND_VOICE_DEEP) < 0.01f && audio_clip_count("rv_magic_clean") > 0
              : audio_loop_level(SND_VOICE_DEEP) > 0.1f, "Magic should speak in his low voice, or his recorded clip (%.2f)", audio_loop_level(SND_VOICE_DEEP));
        listen("radio_voice_magic", 1.5f);
        run(5.0f);
        CHECK(audio_loop_level(SND_VOICE_DEEP) < 0.01f, "the voice should stop when the message has been spoken");
    }

    /* recorded radio voices: every line has a sound file (snd/rv_<name>.ogg), non-empty; a message with a clip
     * plays the clip and no chatter loop under it, a message without one keeps the loop */
    {
        int n = 0, missing = 0, empty = 0;
        for (int i = 0; i < RV_COUNT; i++) {
            char f[512];
            char nm[64];
            radio_voice_file(i, nm, sizeof nm);
            snprintf(f, sizeof f, "%ssnd/%s.ogg", plat_asset_dir(), nm);
            FILE *fp = fopen(f, "rb");
            long sz = 0;
            if (!fp) missing++;
            else { fseek(fp, 0, SEEK_END); sz = ftell(fp); fclose(fp); if (sz <= 0) empty++; }
            n++;
        }
        printf("  radio voice clips: %d lines, %d missing, %d empty\n", n, missing, empty);
        CHECK(n == 187 && missing == 0 && empty == 0, "every radio line should have a non-empty snd/rv_<name>.ogg (%d lines, %d missing, %d empty)", n, missing, empty);
        G.set.voices = 1;
        campaign_say("Magic (AWACS)", "Warthog 1, Magic, picture clean. No bandits.");
        int before = audio_clip_count("rv_magic_clean");
        run(0.2f);
        CHECK(audio_clip_count("rv_magic_clean") >= before && audio_clip_count("rv_magic_clean") > 0, "Magic's recorded line should play the clip rv_magic_clean (%d)", audio_clip_count("rv_magic_clean"));
        CHECK(campaign_radio_spoken(0) && audio_loop_level(SND_VOICE_DEEP) < 0.01f,
              "Magic's recorded line should play the clip without the chatter loop under it (spoken %d, %.2f)", campaign_radio_spoken(0), audio_loop_level(SND_VOICE_DEEP));
        listen("radio_voice_clip_magic", 1.0f);
        run(1.0f);
        campaign_say("Viper 3", "Viper 3 rocking wings, over.");
        run(0.3f);
        CHECK(!campaign_radio_spoken(0) && audio_loop_level(SND_VOICE_DEEP) + audio_loop_level(SND_VOICE_CALM) + audio_loop_level(SND_VOICE_URGENT) > 0.1f,
              "a message without a clip keeps the chatter loop (spoken %d, %.2f)", campaign_radio_spoken(0),
              audio_loop_level(SND_VOICE_DEEP) + audio_loop_level(SND_VOICE_CALM) + audio_loop_level(SND_VOICE_URGENT));
        run(3.0f);
    }

    /* the map shows the front line */
    G.back_mode = M_FLY; G.mode = M_MAP; G.map_cx = CAMP.m.x; G.map_cz = CAMP.m.z; G.map_zoom = 1; run(0.2f); map_fill(); snap("87_map_front");
    G.mode = M_FLY;

    /* home and stopped: the debrief */
    park_at(ap);
    run(0.3f);
    CHECK(G.mode == M_DEBRIEF, "parking at base after the sortie should open the debrief (mode %d)", G.mode);
    CHECK(CAMP.result == 2 && CAMP.killed == 6, "the debrief should show a finished mission (result %d, %d killed)", CAMP.result, CAMP.killed);
    CHECK(CAMP.wing_kills >= 1 && !CAMP.wing_lost, "the debrief should count the wingman's kills (%d, lost %d)", CAMP.wing_kills, CAMP.wing_lost);
    CHECK(CAMP.rank_up < 0 || CAMP.rank_up == 1, "the first sortie can only promote to first lieutenant (%d)", CAMP.rank_up);
    snap("88_debrief");
    press(BTN_CROSS); run(0.2f);
    CHECK(G.mode == M_FLY && CAMP.state == CS_NONE && CAMP.sorties == 1 && CAMP.day == 2, "after the debrief: day 2, one sortie (mode %d day %d)", G.mode, CAMP.day);
    CHECK(CAMP.front_km > front0, "a good sortie should push the front back (%.1f -> %.1f)", front0, CAMP.front_km);
    float front1 = CAMP.front_km;
    {
        float lo = 1e9f, hi = -1e9f;
        for (int k = 0; k < CAMP_SECTORS; k++) { lo = fminf(lo, CAMP.sector[k]); hi = fmaxf(hi, CAMP.sector[k]); }
        printf("  front %.1f to %.1f km\n", lo, hi);
        CHECK(hi - lo > 0.5f, "the front should bend where the fighting was (%.1f to %.1f km)", lo, hi);
    }
    int my = 0;
    for (int k = 0; k < 8; k++) my += CAMP.rec.kills[k];
    CHECK(CAMP.rec.landings == 1 && my >= 1 && CAMP.rec.flight_secs > 20, "the pilot record should count the sortie (%d landings, %d kills, %.0f s)", CAMP.rec.landings, my, CAMP.rec.flight_secs);
    campaign_load();
    CHECK(CAMP.day == 2 && fabsf(CAMP.front_km - front1) < 0.01f, "the war should be saved and load again (day %d)", CAMP.day);
    CHECK(CAMP.rec.landings == 1, "the pilot record should be saved too (%d)", CAMP.rec.landings);
    /* the briefing's war map shows the bent front; triangle opens the pilot record, square the wingman */
    G.back_mode = M_FLY; G.mode = M_BRIEF; G.cursor2 = 0; run(0.2f);
    snap("88b_briefing_war_map");
    press(BTN_TRIANGLE); run(0.2f);
    snap("88c_pilot_record");
    press(BTN_TRIANGLE); run(0.1f);
    {
        /* square goes through the pilots ready to fly, then nobody */
        int pick0 = roster_pick(), seen = 0;
        CHECK(pick0 >= 0, "a wingman should be picked at the start of the war (%d)", pick0);
        for (int k = 0; k < ROSTER_N + 1 && !CAMP.wing_off; k++) { press(BTN_SQUARE); run(0.1f); seen++; }
        CHECK(CAMP.wing_off == 1 && roster_pick() < 0, "square in the briefing should come to no wingman (%d presses)", seen);
        press(BTN_SQUARE); run(0.1f);
        CHECK(CAMP.wing_off == 0 && roster_pick() >= 0, "square again should bring a wingman back (%d)", roster_pick());
        roster_set_pick(pick0);
        CAMP.wing_off = 0;
    }
    G.mode = M_FLY;

    /* the other two kinds put down what they should */
    for (int k = 0; k < CAMP_OFFERS; k++) {
        if (CAMP.offer[k].type == MIS_CAS) continue;
        campaign_set_conditions(k, WHEN_DAY, SKY_CLEAR);
        campaign_pick(k);
        campaign_start();
        const Target *t;
        int n = weapons_targets(&t), bunkers = 0, moving = 0;
        for (int i = 0; i < n; i++) if (t[i].group == 1) { bunkers += t[i].kind == TGT_BUNKER; moving += t[i].speed > 0; }
        int sams = 0;
        for (int i = 0; i < n; i++) sams += t[i].group == 1 && t[i].kind == TGT_SAM;
        if (CAMP.m.type == MIS_STRIKE) CHECK(bunkers == 3, "a deep strike should have 3 bunkers (%d)", bunkers);
        else if (CAMP.m.type == MIS_SAMHUNT) CHECK(sams == 3, "a SAM hunt should have 3 launchers (%d)", sams);
        else if (CAMP.m.type == MIS_ESCORT) CHECK(weapons_helo_count() == 2, "an escort should have 2 helicopters (%d)", weapons_helo_count());
        else if (CAMP.m.type == MIS_CSAR) CHECK(weapons_helo_count() == 1 && weapons_alive(1, 1) == 1, "a rescue should have a helicopter and a pilot");
        else if (CAMP.m.type == MIS_SPOTTER) CHECK(weapons_alive(1, 0) == 8 && weapons_alive(1, 1) == 2, "a spotter mission should have hidden armour and our troops");
        else CHECK(moving >= 6, "a convoy should be moving (%d)", moving);
        double d = world_dist(ap->x, ap->z, CAMP.m.x, CAMP.m.z);
        printf("  %s at %s, %.0f km from base\n", campaign_type_name(CAMP.m.type), CAMP.m.grid, d / 1000);
        CHECK(!world_is_water(CAMP.m.x, CAMP.m.z), "the %s should be on land", campaign_type_name(CAMP.m.type));
        campaign_abort();
    }
    CHECK(weapons_alive(1, 0) == 0 && weapons_alive(1, 1) == 0, "calling off a sortie should clear its units");
}

/* put the jet in the air at a spot, flying level toward (tx, tz) */
static void fly_at(double x, double z, double agl, double tx, double tz, float speed)
{
    Aircraft *a = &G.ac;
    float hdg = world_bearing(x, z, tx, tz);
    a->x = x; a->z = z; a->y = world_height(x, z) + agl;
    a->on_ground = 0; a->park_brake = 0; a->gear = 0; a->gear_down = 0; a->flaps = 0; a->canopy_open = 0; a->canopy = 0;
    rot_from_hpb(a->rot, hdg, 0, 0);
    memset(a->rate, 0, sizeof a->rate);
    for (int k = 0; k < 3; k++) a->vel[k] = a->rot[6 + k] * speed;
    a->throttle = 0.8f;
    G.chase_hdg = hdg;
}

/* keep the jet flying beside a helicopter: behind it and a little above, same heading */
static void tail_helo(const Helo *h, double back, double up, double side)
{
    float s = sinf(h->hdg), c = cosf(h->hdg);
    double x = h->x - s * back + c * side, z = h->z - c * back - s * side;
    fly_at(x, z, h->y - world_height(x, z) + up, h->x + s * 3000, h->z + c * 3000, 120);
}

static int helo_kind_left(int kind)
{
    const Target *t;
    int n = weapons_targets(&t), k = 0;
    for (int i = 0; i < n; i++) k += t[i].group == 1 && t[i].kind == kind && t[i].alive;
    return k;
}

/* escort two troop helicopters to a landing zone: they hold short while it is hot, land when it is clear */
static void escort_test(const Airport *ap)
{
    Aircraft *a = &G.ac;
    G.env.time = env_day(&G.env) * 86400.0 + 9.0 * 3600.0;   /* daylight for the pictures */
    park_at(ap);
    campaign_set_offer(1, MIS_ESCORT);
    press(BTN_START); run(0.2f);
    if (G.mode == M_PAUSE) { press(BTN_DOWN); press(BTN_CROSS); run(0.2f); }
    CHECK(G.mode == M_BRIEF, "the briefing should open (mode %d)", G.mode);
    press(BTN_DOWN); run(0.3f);
    snap("96_briefing_escort");
    press(BTN_CROSS); run(0.2f);
    press(BTN_CIRCLE); run(0.2f);
    if (G.mode == M_LOADOUT) { press(BTN_CROSS); run(0.2f); }
    CHECK(CAMP.state == CS_ACTIVE && CAMP.m.type == MIS_ESCORT, "the escort should start (state %d type %d)", CAMP.state, CAMP.m.type);
    CAMP.mig_at = -1; CAMP.ehelo_at = -1;   /* no random MiG raid in this mission test (raids have their own tests) */
    CHECK(weapons_helo_count() == 2 && weapons_helos_alive() == 2, "two helicopters wait for you (%d)", weapons_helo_count());
    CHECK(weapons_alive(1, 0) == 6, "six enemies on the way and at the LZ (%d)", weapons_alive(1, 0));
    Helo *h1 = weapons_helo(0);
    run(2);
    CHECK(h1->state == HS_WAIT, "the helicopters wait until you come (state %d)", h1->state);

    /* fly up to them: they lift */
    double hdg = world_bearing(CAMP.hx, CAMP.hz, CAMP.m.x, CAMP.m.z);
    fly_at(CAMP.hx - sin(hdg) * 3500, CAMP.hz - cos(hdg) * 3500, 400, CAMP.m.x, CAMP.m.z, 140);
    run(1);
    CHECK(h1->state == HS_FLY || h1->state == HS_UP, "the helicopters lift when you join them (state %d)", h1->state);
    int shot_fly = 0, shot_flare = 0, held = 0, shot_hold = 0, shot_lz = 0, landed = 0;
    float t = 0;
    for (int i = 0; i < 60 * 600 && CAMP.state == CS_ACTIVE; i++) {
        t += 1.0f / 60;
        tail_helo(h1, 900, 3800, 300);   /* above what their guns and missile teams can reach */
        frame();
        if (!shot_fly && t > 14 && h1->state == HS_FLY) {
            shot_fly = 1;
            G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
            tail_helo(h1, 38, 14, 24);
            snap("97_escort_helicopters");
        }
        /* the missile team on the way shoots at them: flares; then we take it out */
        if (helo_kind_left(TGT_MANPADS) == 2 && (h1->launches || weapons_helo(1)->launches)) {
            if (!shot_flare) {
                shot_flare = 1;
                run(0.5f);
                Helo *hh = h1->launches ? h1 : weapons_helo(1);
                G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
                tail_helo(hh, 45, 16, -26);
                snap("98_helicopter_flares");
            }
            const Target *tt;
            int n = weapons_targets(&tt);
            for (int k = 0; k < n; k++)
                if (tt[k].group == 1 && tt[k].kind == TGT_MANPADS && world_dist(tt[k].x, tt[k].z, CAMP.m.x, CAMP.m.z) > 3000) weapons_hit_target(k, 999);
        }
        if (h1->state == HS_HOLD && !held) {
            held = 1;
            CHECK(weapons_alive(1, 0) >= 4, "they hold short while the LZ is hot (%d enemy)", weapons_alive(1, 0));
            G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
            fly_at(h1->x, h1->z, 500, CAMP.m.x, CAMP.m.z, 140);
            weapons_set_armed(1);
            run(0.3f);
            snap("99_lz_hot_hud");
            shot_hold = 1;
            weapons_set_armed(0);
            /* clear the LZ */
            const Target *tt;
            int n = weapons_targets(&tt);
            for (int k = 0; k < n; k++) if (tt[k].group == 1 && tt[k].side == 0 && tt[k].alive) weapons_hit_target(k, 999);
        }
        if (h1->state == HS_GROUND && !shot_lz) {
            shot_lz = 1; landed = 1;
            G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
            float s2 = sinf(h1->hdg), c2 = cosf(h1->hdg);
            double x = h1->x - s2 * 45 + c2 * 28, z = h1->z - c2 * 45 - s2 * 28;
            fly_at(x, z, 30, h1->x + s2 * 300, h1->z + c2 * 300, 110);
            snap("100_helicopters_at_lz");
        }
    }
    printf("  escort: Lift 1 hp %.0f (%d hits, %d missiles), Lift 2 hp %.0f (%d missiles), %.0f s, state %d, %d fired at the jet\n", h1->hp, h1->hits, h1->launches,
           weapons_helo(1)->hp, weapons_helo(1)->launches, t, CAMP.state, weapons_launches());
    CHECK(shot_fly, "the helicopters should fly");
    CHECK(shot_flare, "the missile team on the route should fire at the helicopters");
    CHECK(held && shot_hold, "the helicopters should hold short of the hot LZ");
    CHECK(landed, "the helicopters should land at the LZ once it is clear");
    CHECK(CAMP.state == CS_DONE, "the escort finishes when the helicopters head home (state %d, %s)", CAMP.state, CAMP.why);
    CHECK(weapons_helos_alive() >= 1, "at least one helicopter makes it (%d)", weapons_helos_alive());
    campaign_debrief_begin();
    G.mode = M_DEBRIEF; run(0.1f);
    snap("101_debrief_escort");
    CHECK(CAMP.result >= 1, "the escort counts as done (result %d)", CAMP.result);
    press(BTN_CROSS); run(0.2f);
    CHECK(CAMP.state == CS_NONE && weapons_helo_count() == 0, "after the debrief the helicopters are cleared");
    (void)a;
}

/* combat rescue: hunters drive at a downed pilot; clear them and the rescue helicopter picks him up */
static void csar_test(const Airport *ap)
{
    G.env.time = env_day(&G.env) * 86400.0 + 9.0 * 3600.0;
    park_at(ap);
    campaign_set_offer(1, MIS_CSAR);
    campaign_pick(1);
    campaign_start();
    CAMP.mig_at = -1; CAMP.ehelo_at = -1;   /* no random MiG raid in this mission test (raids have their own tests) */
    CHECK(CAMP.state == CS_ACTIVE && CAMP.m.type == MIS_CSAR, "the rescue should start (state %d)", CAMP.state);
    Target *p = weapons_target(CAMP.pilot);
    CHECK(p && p->kind == TGT_PILOT && p->side == 1, "a downed pilot is on the ground");
    Helo *j = weapons_helo(0);
    CHECK(j && j->state == HS_WAIT, "Jolly 1 waits behind the lines");
    double hdg = world_bearing(ap->x, ap->z, CAMP.m.x, CAMP.m.z);
    double px = CAMP.m.x, pz = CAMP.m.z;
    fly_at(px - sin(hdg) * 20000, pz - cos(hdg) * 20000, 800, px, pz, 140);
    run(0.5f);
    {
        const Target *tt;
        int n = weapons_targets(&tt), moving = 0;
        for (int k = 0; k < n; k++) moving += tt[k].group == 1 && tt[k].seek && tt[k].speed > 0;
        CHECK(moving == 3, "the three hunters start for the pilot (%d)", moving);
    }
    fly_at(px - sin(hdg) * 7000, pz - cos(hdg) * 7000, 600, px, pz, 140);
    run(0.5f);
    CHECK(j->state != HS_WAIT, "Jolly 1 launches once you are close (state %d)", j->state);
    run(5);
    G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
    {
        double rx = -cos(hdg) * 70, rz = sin(hdg) * 70;   /* off to the side so the jet doesn't hide it */
        fly_at(px - sin(hdg) * 200 + rx, pz - cos(hdg) * 200 + rz, 35, px + sin(hdg) * 3000 + rx, pz + cos(hdg) * 3000 + rz, 110);
    }
    snap("102_csar_orange_smoke");
    /* hold off while the hunters come; then destroy everything near him */
    int shot_pick = 0;
    float t = 0;
    for (int i = 0; i < 60 * 600 && CAMP.state == CS_ACTIVE; i++) {
        t += 1.0f / 60;
        fly_at(px - sin(hdg) * 4000, pz - cos(hdg) * 4000, 3800, px, pz, 140);
        frame();
        if (j->state == HS_HOLD && weapons_alive(1, 0) > 0) {
            const Target *tt;
            int n = weapons_targets(&tt);
            for (int k = 0; k < n; k++) if (tt[k].group == 1 && tt[k].side == 0 && tt[k].alive) weapons_hit_target(k, 999);
        }
        if (j->state == HS_GROUND && !shot_pick) {
            shot_pick = 1;
            float s2 = sinf(j->hdg), c2 = cosf(j->hdg);
            fly_at(j->x - s2 * 45 - c2 * 28, j->z - c2 * 45 + s2 * 28, 22, j->x + s2 * 300, j->z + c2 * 300, 110);
            snap("103_csar_pickup");
        }
    }
    printf("  rescue: Jolly hp %.0f (%d hits), pilot rescued %d, %.0f s, state %d %s\n", j->hp, j->hits, CAMP.rescued, t, CAMP.state, CAMP.why);
    CHECK(shot_pick, "Jolly 1 should land by the pilot");
    CHECK(CAMP.rescued && CAMP.fr_lost == 0, "the pilot is picked up, not counted as hit by you (rescued %d, fr %d)", CAMP.rescued, CAMP.fr_lost);
    CHECK(CAMP.state == CS_DONE, "the rescue finishes when Jolly gets away (state %d)", CAMP.state);
    campaign_debrief_begin();
    G.mode = M_DEBRIEF; run(0.1f);
    snap("104_debrief_rescue");
    CHECK(CAMP.result == 2, "a clean rescue is a full success (result %d)", CAMP.result);
    press(BTN_CROSS); run(0.2f);

    /* too slow: the hunters reach him first */
    park_at(ap);
    campaign_set_offer(1, MIS_CSAR);
    campaign_pick(1);
    campaign_start();
    CAMP.mig_at = -1; CAMP.ehelo_at = -1;   /* no random MiG raid in this mission test (raids have their own tests) */
    hdg = world_bearing(ap->x, ap->z, CAMP.m.x, CAMP.m.z);
    px = CAMP.m.x; pz = CAMP.m.z;
    fly_at(px - sin(hdg) * 20000, pz - cos(hdg) * 20000, 800, px, pz, 140);
    run(0.5f);
    {
        const Target *tt;
        int n = weapons_targets(&tt);
        for (int k = 0; k < n; k++) if (tt[k].group == 1 && tt[k].seek) weapons_target(k)->speed = 60;
    }
    for (int i = 0; i < 60 * 120 && CAMP.state == CS_ACTIVE; i++) {
        fly_at(px - sin(hdg) * 20000, pz - cos(hdg) * 20000, 800, px, pz, 140);
        frame();
    }
    CHECK(CAMP.state == CS_LOST && strstr(CAMP.why, "captured"), "the pilot is captured when the hunters reach him (state %d, %s)", CAMP.state, CAMP.why);
    campaign_abort();
}

/* a rocket run at target ti from about 2.6 km: fly the rocket dot onto it and fire one pair */
static int rocket_run(int ti, float hdg)
{
    Aircraft *a = &G.ac;
    const Target *t; weapons_targets(&t);
    int b0 = weapons_blasts(), fired = 0;
    setup_run(ti, hdg, 2600, 500, 140);
    for (int i = 0; i < 60 * 20 && !a->crashed && !fired; i++) {
        double p[3];
        if (weapons_drop_point(p) && i % 15 == 0) {
            float d = target_dist(ti), miss = (float)world_dist(p[0], p[2], t[ti].x, t[ti].z);
            if (d < 1300 && (miss < 8 || d < 1000)) { press(BTN_CIRCLE); fired = 1; continue; }
        }
        aim_with(ti, 0, 1);
        frame();
    }
    for (int i = 0; i < 60 * 4 && weapons_blasts() == b0; i++) { steer(0.3f, 0); frame(); }
    for (int i = 0; i < 60 * 2; i++) { steer(0.3f, 0); frame(); }
    return weapons_blasts() != b0;
}

/* the airborne spotter: find the armour, mark it with rockets, Hawg flight bombs the marks */
/* ---- the flight model on its own: a test jet away from the game, flown by a simple robot ---- */

#define KT(ms) ((ms) * 1.9438f)
static const unsigned char LIGHT_SET[AC_STATIONS] = {STORE_AIM9X2, 0, 0, 0, 0, 0, 0, 0, 0, STORE_TGP, STORE_ECM};

/* a jet in the air at height alt, at speed spd (m/s), engines at the given power */
static void fm_air(Aircraft *t, const Airport *ap, float alt, float spd, float thr, int light)
{
    double x, z;
    airport_point(ap, 0, 0, &x, &z);
    ac_init(t, PLANE_A10, x, z, ap->hdg);
    if (light) memcpy(t->stores, LIGHT_SET, sizeof t->stores);
    t->on_ground = 0; t->park_brake = 0; t->gear = 0; t->gear_down = 0; t->canopy_open = 0; t->canopy = 0;
    t->y = ap->elev + alt;
    t->vel[0] = sinf(ap->hdg) * spd; t->vel[2] = cosf(ap->hdg) * spd;
    t->throttle = thr;
    t->eng_n[0] = t->eng_n[1] = ENG_IDLE_N + (1 - ENG_IDLE_N) * thr;
}

/* hold a height with the stick (and wings level unless bank is set) */
static void fm_hold(const Aircraft *t, Controls *c, float alt, float bank)
{
    float want_vs = clampf((alt - (float)t->y) * 0.1f, -10, 10);
    c->pitch = clampf((want_vs - t->vs) * 0.12f - t->rate[0] * 0.8f, -1, 1);
    c->roll = clampf((bank - t->bank) * 2.5f - t->rate[1] * 0.6f, -1, 1);
}

/* a jet rolling on the runway at spd m/s, engines at idle */
static void gh_roll(Aircraft *t, const Airport *ap, float spd)
{
    double x, z;
    airport_point(ap, -ap->len / 2 + 300, 0, &x, &z);
    ac_init(t, PLANE_A10, x, z, ap->hdg);
    t->park_brake = 0; t->throttle = 0;
    t->vel[0] = sinf(ap->hdg) * spd; t->vel[2] = cosf(ap->hdg) * spd;
}

static float gh_turned(float h1, float h0)
{
    float d = h1 - h0;
    while (d > 3.1416f) d -= 6.2832f;
    while (d < -3.1416f) d += 6.2832f;
    return d;
}

static void ground_handling_test(const Airport *ap)
{
    Aircraft t;
    Controls c;
    const float dt = 1.0f / 60.0f;

    /* taxiing: full steering at about 8 knots turns tightly, and the jet starts and stops turning smoothly */
    gh_roll(&t, ap, 4);
    t.throttle = 0.12f;
    float h0 = t.heading, rmax = 0, r_first = 0;
    for (int i = 0; i < 60 * 4; i++) {
        memset(&c, 0, sizeof c); c.yaw = 1;
        ac_step(&t, dt, &c, &G.env);
        if (i == 0) r_first = t.rate[2];
        if (t.rate[2] > rmax) rmax = t.rate[2];
    }
    float radius = ac_speed(&t) / fmaxf(t.rate[2], 1e-3f);
    printf("    taxi turn at %.0f knots: radius %.0f m, %.0f degrees in 4 s\n", KT(ac_speed(&t)), radius, gh_turned(t.heading, h0) * 57.3f);
    CHECK(radius > 3 && radius < 25, "full steering while taxiing should turn tightly (radius %.0f m)", radius);
    CHECK(r_first < rmax * 0.5f, "the jet should take a moment to start turning");

    /* at take-off speed full steering only turns gently, and the tyres hold */
    gh_roll(&t, ap, 45);
    h0 = t.heading;
    float skid = 0, alat = 0;
    for (int i = 0; i < 60 * 2; i++) {
        memset(&c, 0, sizeof c); c.yaw = 1;
        ac_step(&t, dt, &c, &G.env);
        if (t.skid > skid) skid = t.skid;
        float a_lat = ac_speed(&t) * t.rate[2] / 9.81f;
        if (a_lat > alat) alat = a_lat;
    }
    printf("    full steering at 87 knots: %.1f degrees in 2 s, %.2f G sideways, skid %.2f\n", gh_turned(t.heading, h0) * 57.3f, alat, skid);
    CHECK(alat < 0.6f && skid < 0.3f, "steering at speed should stay gentle (%.2f G, skid %.2f)", alat, skid);

    /* wheel brakes: holding X stops a taxiing jet within a few metres, with the stick off centre too */
    gh_roll(&t, ap, 10);
    {
        double x0 = t.x, z0 = t.z;
        float p_first = -1;
        int n = 0;
        for (; n < 60 * 10 && !ac_stopped(&t); n++) {
            memset(&c, 0, sizeof c); c.brakes = 1; c.roll = 0.6f;
            ac_step(&t, dt, &c, &G.env);
            if (p_first < 0) p_first = t.brake_p;
        }
        double d = sqrt((t.x - x0) * (t.x - x0) + (t.z - z0) * (t.z - z0));
        printf("    wheel brakes from 19 knots: stopped in %.0f m, %.1f s (pressure %.2f after one frame)\n", d, n * dt, p_first);
        CHECK(d > 6 && d < 25, "the wheel brakes should stop a taxiing jet in about 10-20 m (%.0f)", d);
        CHECK(p_first > 0.05f && p_first < 0.5f, "the brake pressure should build up over a moment (%.2f)", p_first);
        /* and hold the jet still against some power */
        t.throttle = 0.5f;
        for (int i = 0; i < 60 * 5; i++) { memset(&c, 0, sizeof c); c.brakes = 1; ac_step(&t, dt, &c, &G.env); }
        printf("    held on the brakes at half power for 5 s: %.1f m/s\n", ac_speed(&t));
        CHECK(ac_speed(&t) < 0.5f, "the brakes should hold the jet still at half power (%.1f m/s)", ac_speed(&t));
    }

    /* differential braking: rolling slowly with no nose-wheel steering, brake the left wheel */
    gh_roll(&t, ap, 5);
    t.pitch = 0;
    h0 = t.heading;
    for (int i = 0; i < 60 * 2; i++) {
        memset(&c, 0, sizeof c); c.brakes = 1; c.yaw = -1;
        ac_step(&t, dt, &c, &G.env);
    }
    float piv = gh_turned(t.heading, h0) * 57.3f;
    printf("    braking while steering left from 10 knots: %.0f degrees left before stopping\n", -piv);
    CHECK(piv < -8, "braking one wheel should swing the nose that way (%.0f degrees)", piv);

    /* grass: full steering and braking at speed makes the tyres slide */
    {
        double gx, gz;
        airport_point(ap, -ap->len / 2 + 300, 0, &gx, &gz);
        /* step off the side of the runway until we're on grass */
        float rx = cosf(ap->hdg), rz = -sinf(ap->hdg);
        Airport tmp;
        int found = 0;
        for (int k = 1; k < 40 && !found; k++) {
            double px = gx + rx * k * 25, pz = gz + rz * k * 25;
            if (!airport_at(px, pz, &tmp) && !world_is_water(px, pz)) { gx = px; gz = pz; found = 1; }
        }
        if (found) {
            ac_init(&t, PLANE_A10, gx, gz, ap->hdg);
            t.park_brake = 0; t.throttle = 0;
            t.vel[0] = sinf(ap->hdg) * 25; t.vel[2] = cosf(ap->hdg) * 25;
            float sk = 0;
            for (int i = 0; i < 60 * 2 && !t.crashed; i++) {
                memset(&c, 0, sizeof c); c.yaw = 1; c.brakes = 1;
                ac_step(&t, dt, &c, &G.env);
                if (t.skid > sk) sk = t.skid;
            }
            printf("    grass at 50 knots, hard steering on the brakes: skid %.2f%s\n", sk, t.crashed ? " (crashed)" : "");
        }
    }

    /* crosswind: find a windy hour, then roll down the runway hands off; the nose turns into the wind */
    {
        double tsave = G.env.time;
        float best = 0;
        double best_t = tsave;
        for (int k = 0; k < 400; k++) {
            G.env.time = tsave + k * 900.0;
            float wx, wz;
            double x, z;
            airport_point(ap, 0, 0, &x, &z);
            env_wind(&G.env, x, z, ap->elev, 0, &wx, &wz);
            float cross = wx * cosf(ap->hdg) - wz * sinf(ap->hdg);
            if (fabsf(cross) > fabsf(best)) { best = cross; best_t = G.env.time; }
        }
        G.env.time = best_t;
        gh_roll(&t, ap, 35);
        t.throttle = 0.6f;
        h0 = t.heading;
        for (int i = 0; i < 60 * 3; i++) {
            memset(&c, 0, sizeof c);
            ac_step(&t, dt, &c, &G.env);
        }
        float turn = gh_turned(t.heading, h0);
        printf("    crosswind %.1f m/s %s: nose turned %.1f degrees hands off\n", fabsf(best) * 0.6f, best > 0 ? "toward the right" : "toward the left", turn * 57.3f);
        /* wind blowing toward the right means it comes from the left: the nose turns left into it */
        CHECK(fabsf(best) < 1.5f || turn * best < 0, "the tail should turn the nose into the crosswind (%.1f degrees)", turn * 57.3f);
        G.env.time = tsave;
    }
}

static void flight_model_test(const Airport *ap)
{
    Aircraft t;
    Controls c;
    const float dt = 1.0f / 60.0f;
    const float ALT = 1200;
    printf("  flight model:\n");
    /* the same wind every run: late morning on the first day, which these checks were tuned for
     * (campaign missions move the clock on to their time of day before this test runs) */
    double time0 = G.env.time;
    G.env.time = 40025.0;

    /* top speed, light and with the standard bombs and missiles */
    float top[2];
    for (int light = 1; light >= 0; light--) {
        fm_air(&t, ap, ALT, 150, 1, light);
        for (int i = 0; i < 60 * 150 && !t.crashed; i++) { memset(&c, 0, sizeof c); fm_hold(&t, &c, ap->elev + ALT, 0); ac_step(&t, dt, &c, &G.env); }
        top[light] = t.ias;
        printf("    top speed %s: %.0f knots (indicated) at %.0f m\n", light ? "light" : "loaded", KT(t.ias), t.y);
    }
    CHECK(KT(top[1]) > 330 && KT(top[1]) < 410, "light top speed should be near 380 knots (%.0f)", KT(top[1]));
    CHECK(top[1] - top[0] > 8, "bombs and missiles should slow the jet (%.0f vs %.0f knots)", KT(top[0]), KT(top[1]));

    /* the stall: slow down at idle holding height, until the wing gives up */
    fm_air(&t, ap, ALT, 110, 0, 1);
    float buf_before = 0, stall_ias = 0;
    for (int i = 0; i < 60 * 120 && !t.crashed; i++) {
        memset(&c, 0, sizeof c);
        fm_hold(&t, &c, ap->elev + ALT, 0);
        ac_step(&t, dt, &c, &G.env);
        if (t.stall) { stall_ias = t.ias; break; }
        if (t.buffet > buf_before) buf_before = t.buffet;
    }
    printf("    clean stall at %.0f knots, buffet before it %.2f\n", KT(stall_ias), buf_before);
    CHECK(KT(stall_ias) > 95 && KT(stall_ias) < 140, "clean stall speed should be near 120 knots (%.0f)", KT(stall_ias));
    CHECK(buf_before > 0.3f, "the jet should shake before it stalls (%.2f)", buf_before);

    /* engines: idle to full power takes several seconds */
    fm_air(&t, ap, ALT, 130, 0, 1);
    float spool = 0;
    for (int i = 0; i < 60 * 20; i++) {
        memset(&c, 0, sizeof c); fm_hold(&t, &c, ap->elev + ALT, 0);
        t.throttle = 1;
        ac_step(&t, dt, &c, &G.env);
        if (t.eng_n[0] >= 0.97f) { spool = i * dt; break; }
    }
    printf("    engines idle to full power in %.1f s\n", spool);
    CHECK(spool > 3.5f && spool < 10, "the engines should take several seconds to spool up (%.1f s)", spool);

    /* G: full back stick at 380 knots can't go past 7.33 G */
    fm_air(&t, ap, ALT, 195, 1, 1);
    float gmax = 0;
    for (int i = 0; i < 60 * 3 && !t.crashed; i++) {
        memset(&c, 0, sizeof c); c.pitch = 1;
        ac_step(&t, dt, &c, &G.env);
        if (t.g_load > gmax) gmax = t.g_load;
    }
    printf("    full pull at 380 knots: %.1f G\n", gmax);
    CHECK(gmax > 6.8f && gmax < 7.9f, "a full pull should reach about 7 G, no more (%.1f)", gmax);

    /* a hard turn bleeds speed: 75 degrees of bank (about 4 G) at full power against flying straight */
    float spd_turn = 0, spd_straight = 0, hdg0 = 0, turned = 0;
    for (int k = 0; k < 2; k++) {
        fm_air(&t, ap, ALT, 150, 1, 0);
        hdg0 = t.heading;
        float bank = k == 0 ? 1.309f : 0;
        for (int i = 0; i < 60 * 15 && !t.crashed; i++) {
            memset(&c, 0, sizeof c); fm_hold(&t, &c, ap->elev + ALT, bank);
            ac_step(&t, dt, &c, &G.env);
            if (k == 0) { float d = t.heading - hdg0; while (d > 3.1416f) d -= 6.2832f; while (d < -3.1416f) d += 6.2832f; turned += fabsf(d); hdg0 = t.heading; }
        }
        if (k == 0) spd_turn = t.ias; else spd_straight = t.ias;
    }
    printf("    15 s at 75 degrees of bank: %.0f knots and %.0f degrees turned; straight: %.0f knots\n", KT(spd_turn), turned * 57.3f, KT(spd_straight));
    CHECK(KT(spd_straight - spd_turn) > 20, "a hard turn should cost speed (%.0f vs %.0f knots)", KT(spd_turn), KT(spd_straight));
    CHECK(turned * 57.3f > 150, "the jet should turn at least 150 degrees in 15 s at 75 degrees bank (%.0f)", turned * 57.3f);

    /* one engine out: with only the right engine, the nose swings left */
    fm_air(&t, ap, ALT, 110, 1, 1);
    t.eng_state[0] = SYS_OFF; t.eng_n[0] = 0.3f;
    float h0 = t.heading, slip = 0;
    for (int i = 0; i < 60 * 5 && !t.crashed; i++) {
        memset(&c, 0, sizeof c); fm_hold(&t, &c, ap->elev + ALT, 0); c.roll = 0;
        ac_step(&t, dt, &c, &G.env);
        slip = t.slip;
    }
    float swing = t.heading - h0;
    while (swing > 3.1416f) swing -= 6.2832f;
    while (swing < -3.1416f) swing += 6.2832f;
    printf("    left engine out: nose swung %.1f degrees in 5 s, slip %.1f degrees\n", swing * 57.3f, slip * 57.3f);
    CHECK(swing < -0.01f, "with the left engine out the nose should swing left (%.1f degrees)", swing * 57.3f);

    /* speed brakes: idle at 300 knots for 10 s, with and without */
    float with = 0, without = 0;
    for (int k = 0; k < 2; k++) {
        fm_air(&t, ap, ALT, 155, 0, 1);
        for (int i = 0; i < 60 * 10 && !t.crashed; i++) {
            memset(&c, 0, sizeof c); fm_hold(&t, &c, ap->elev + ALT, 0); c.brakes = k == 0;
            ac_step(&t, dt, &c, &G.env);
        }
        if (k == 0) with = t.ias; else without = t.ias;
    }
    printf("    10 s at idle from 300 knots: %.0f knots with the speed brakes, %.0f without\n", KT(with), KT(without));
    CHECK(without - with > 8, "the speed brakes should slow the jet a lot faster (%.0f vs %.0f knots)", KT(with), KT(without));

    /* take-off run with the standard load, and the landing roll on the brakes */
    {
        double x, z, along, across;
        airport_point(ap, -ap->len / 2 + 60, 0, &x, &z);
        ac_init(&t, PLANE_A10, x, z, ap->hdg);
        t.park_brake = 0; t.flaps = 1; t.throttle = 1;
        double x0 = t.x, z0 = t.z, roll = 0;
        for (int i = 0; i < 60 * 90 && t.on_ground && !t.crashed; i++) {
            memset(&c, 0, sizeof c);
            if (t.ias > PLANES[0].vr) c.pitch = 0.6f;
            ac_step(&t, dt, &c, &G.env);
        }
        roll = sqrt((t.x - x0) * (t.x - x0) + (t.z - z0) * (t.z - z0));
        printf("    take-off run %.0f m (%.0f kg), airborne at %.0f knots\n", roll, ac_mass(&t), KT(t.ias));
        CHECK(!t.on_ground && !t.crashed, "the test jet should get airborne");
        CHECK(roll > 500 && roll < 1600, "the take-off run should be about 600-1500 m (%.0f)", roll);

        airport_point(ap, -ap->len / 2 + 300, 0, &x, &z);
        ac_init(&t, PLANE_A10, x, z, ap->hdg);
        t.park_brake = 0; t.flaps = 2; t.throttle = 0;
        t.vel[0] = sinf(ap->hdg) * 65; t.vel[2] = cosf(ap->hdg) * 65;
        x0 = t.x; z0 = t.z;
        for (int i = 0; i < 60 * 60 && !ac_stopped(&t) && !t.crashed; i++) {
            memset(&c, 0, sizeof c); c.brakes = 1;
            ac_step(&t, dt, &c, &G.env);
        }
        roll = sqrt((t.x - x0) * (t.x - x0) + (t.z - z0) * (t.z - z0));
        airport_local(ap, t.x, t.z, &along, &across);
        printf("    landing roll from 126 knots on the brakes: %.0f m, %.1f m off the centre line\n", roll, across);
        CHECK(roll > 300 && roll < 1100, "the landing roll should be about 400-1000 m (%.0f)", roll);

        /* the same roll on a wet runway takes longer */
        int mode0 = G.env.mode;
        G.env.mode = WX_RAIN;
        ac_init(&t, PLANE_A10, x, z, ap->hdg);
        t.park_brake = 0; t.flaps = 2; t.throttle = 0;
        t.vel[0] = sinf(ap->hdg) * 65; t.vel[2] = cosf(ap->hdg) * 65;
        for (int i = 0; i < 60 * 60 && !ac_stopped(&t) && !t.crashed; i++) {
            memset(&c, 0, sizeof c); c.brakes = 1;
            ac_step(&t, dt, &c, &G.env);
        }
        G.env.mode = mode0;
        double wet = sqrt((t.x - x) * (t.x - x) + (t.z - z) * (t.z - z));
        printf("    landing roll in the rain: %.0f m\n", wet);
        CHECK(wet > roll * 1.15, "braking on a wet runway should take longer (%.0f vs %.0f m)", wet, roll);
    }
    ground_handling_test(ap);
    G.env.time = time0;
}

static void spotter_test(const Airport *ap)
{
    G.env.time = env_day(&G.env) * 86400.0 + 9.0 * 3600.0;
    park_at(ap);
    campaign_set_offer(1, MIS_SPOTTER);
    press(BTN_START); run(0.2f);
    if (G.mode == M_PAUSE) { press(BTN_DOWN); press(BTN_CROSS); run(0.2f); }
    CHECK(G.mode == M_BRIEF, "the briefing should open (mode %d)", G.mode);
    press(BTN_DOWN); run(0.3f);
    snap("105_briefing_spotter");
    press(BTN_CROSS); run(0.2f);
    press(BTN_CIRCLE); run(0.2f);
    if (G.mode == M_LOADOUT) { press(BTN_CROSS); run(0.2f); }
    CHECK(CAMP.state == CS_ACTIVE && CAMP.m.type == MIS_SPOTTER, "the spotter mission should start (state %d type %d)", CAMP.state, CAMP.m.type);
    CAMP.mig_at = -1; CAMP.ehelo_at = -1;   /* no random MiG raid in this mission test (raids have their own tests) */
    CHECK(weapons_alive(1, 0) == 8 && weapons_alive(1, 1) == 2, "eight enemies and two of ours (%d, %d)", weapons_alive(1, 0), weapons_alive(1, 1));
    CHECK(CAMP.runs_left == 3, "Hawg flight has three bomb runs (%d)", CAMP.runs_left);
    loadout_apply(&G.ac, LO_ROCKETS);
    weapons_rearm();
    const Target *t;
    int n = weapons_targets(&t), seen = 0;
    for (int i = 0; i < n; i++) seen += t[i].group == 1 && !t[i].side && t[i].marked;
    CHECK(seen == 0, "the armour is hidden until you find it (%d shown)", seen);

    double hdg = world_bearing(ap->x, ap->z, CAMP.m.x, CAMP.m.z);
    double mx = CAMP.m.x, mz = CAMP.m.z;
    fly_at(mx - sin(hdg) * 9000, mz - cos(hdg) * 9000, 800, mx, mz, 140);
    run(0.5f);
    CHECK(CAMP.step == 1, "the search starts near the marker (step %d)", CAMP.step);
    /* the first group: fly near it, then mark the middle tank */
    int f = -1;
    for (int i = 0; i < n && f < 0; i++) if (t[i].group == 1 && !t[i].side) f = i;
    int a0 = f + 1, b0 = f + 4;   /* the middle vehicle of each group */
    CHECK(f >= 0 && t[a0].kind == TGT_TANK && t[b0].group == 1, "two groups of armour");
    fly_at(t[a0].x - sin(hdg) * 2200, t[a0].z - cos(hdg) * 2200, 300, t[a0].x, t[a0].z, 140);
    run(0.3f);
    CHECK(CAMP.found && t[a0].marked, "you spot the armour when you fly near it (found %d)", CAMP.found);
    weapons_set_armed(1);
    while (weapons_selected() != WPN_ROCKETS) press(BTN_TRIANGLE);
    G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
    CHECK(rocket_run(a0, (float)hdg), "the marking rockets go off");
    CHECK(CAMP.runs_called == 1 && weapons_strike_busy(), "a good mark calls in Hawg 2 (runs %d, busy %d)", CAMP.runs_called, weapons_strike_busy());
    /* watch Hawg 2 come in from beside the target */
    double sx = t[a0].x - sin(hdg) * 200 + cos(hdg) * 900, sz = t[a0].z - cos(hdg) * 200 - sin(hdg) * 900;
    double lx = t[a0].x - sin(hdg) * 600, lz = t[a0].z - cos(hdg) * 600;
    int k0 = weapons_strike_kills(), shot_in = 0, shot_boom = 0;
    for (int i = 0; i < 60 * 60 && weapons_strike_busy(); i++) {
        fly_at(sx, sz, 200, lx, lz, 140);
        frame();
        double hp[4];
        if (!shot_in && i == 60 * 11 && weapons_strike_where(hp)) {
            /* beside and a little behind Hawg 2, looking where it is going */
            float s2 = sinf((float)hp[3]), c2 = cosf((float)hp[3]);
            fly_at(hp[0] - s2 * 25 + c2 * 30, hp[2] - c2 * 25 - s2 * 30, hp[1] - world_height(hp[0], hp[2]) + 6, t[a0].x, t[a0].z, 210);
            snap("106_spotter_hawg_inbound");
            shot_in = 1;
        }
        if (!shot_boom && weapons_strike_kills() > k0) { run(0.4f); snap("107_spotter_bombs"); shot_boom = 1; }
    }
    int k1 = weapons_strike_kills();
    printf("  spotter: first run destroyed %d (alive enemies %d)\n", k1, weapons_alive(1, 0));
    CHECK(k1 >= 2, "Hawg 2's bombs should destroy at least two vehicles (%d)", k1);
    CHECK(weapons_alive(1, 1) == 2 && CAMP.fr_lost == 0, "our troops are fine");

    /* the second group (fixed up first: hits from the first group's guns can set an engine on fire) */
    if (weapons_damage() > 0) { printf("  spotter: %.0f%% damage after the first run, repaired\n", weapons_damage()); weapons_repair(); }
    fly_at(t[b0].x - sin(hdg) * 2200, t[b0].z - cos(hdg) * 2200, 300, t[b0].x, t[b0].z, 140);
    run(0.3f);
    int tb = t[b0].alive ? b0 : -1;
    for (int i = 0; i < n && tb < 0; i++) if (t[i].group == 1 && !t[i].side && t[i].alive && t[i].kind != TGT_MANPADS && world_dist(t[i].x, t[i].z, t[b0].x, t[b0].z) < 100) tb = i;
    CHECK(tb >= 0 && rocket_run(tb, (float)hdg), "the second mark goes off (target %d, crashed %d: %s)", tb, G.ac.crashed, G.ac.crash_reason);
    CHECK(CAMP.runs_called == 2, "the second mark calls Hawg 3 (%d)", CAMP.runs_called);
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    fly_at(t[tb].x - sin(hdg) * 3000, t[tb].z - cos(hdg) * 3000, 500, t[tb].x, t[tb].z, 140);
    weapons_set_armed(1);
    run(0.2f);
    snap("108_spotter_cockpit_mark");
    for (int i = 0; i < 60 * 60 && weapons_strike_busy(); i++) {
        fly_at(t[tb].x - sin(hdg) * 3000, t[tb].z - cos(hdg) * 3000, 500, t[tb].x, t[tb].z, 140);
        frame();
    }
    int k2 = weapons_strike_kills();
    printf("  spotter: second run, Hawg kills %d, alive enemies %d, state %d\n", k2, weapons_alive(1, 0), CAMP.state);
    CHECK(k2 > k1, "Hawg 3 destroys more (%d)", k2);
    /* finish off what is left */
    for (int i = 0; i < n && CAMP.state == CS_ACTIVE; i++)
        if (t[i].group == 1 && !t[i].side && t[i].alive) { weapons_hit_target(i, 9999); run(0.1f); }
    CHECK(CAMP.state == CS_DONE, "the mission is done (state %d)", CAMP.state);
    campaign_debrief_begin();
    G.mode = M_DEBRIEF; run(0.1f);
    snap("109_debrief_spotter");
    CHECK(CAMP.result == 2, "a clean spotter mission is a full success (result %d)", CAMP.result);
    press(BTN_CROSS); run(0.2f);
}

/* enemies shoot back: a SAM hunt with radar missiles, flares, flying under the radar, AA guns, damage */
static void threat_test(const Airport *ap)
{
    Aircraft *a = &G.ac;
    park_at(ap);
    campaign_set_offer(1, MIS_SAMHUNT);
    press(BTN_START); run(0.2f);
    if (G.mode == M_PAUSE) { press(BTN_DOWN); press(BTN_CROSS); run(0.2f); }
    CHECK(G.mode == M_BRIEF, "the briefing should open (mode %d)", G.mode);
    press(BTN_DOWN); run(0.3f);
    snap("89_briefing_sam_hunt");
    press(BTN_CROSS); run(0.2f);
    CHECK(G.mode == M_LOADOUT, "taking the SAM hunt opens the loadout (mode %d)", G.mode);
    press(BTN_CIRCLE); run(0.2f);
    if (G.mode == M_LOADOUT) { press(BTN_CROSS); run(0.2f); }
    CHECK(CAMP.state == CS_ACTIVE && CAMP.m.type == MIS_SAMHUNT, "the SAM hunt should start (state %d type %d)", CAMP.state, CAMP.m.type);
    CHECK(weapons_count(WPN_MAVERICK) == 4, "the SAM hunt loadout carries four Mavericks (%d)", weapons_count(WPN_MAVERICK));
    {
        const Target *t;
        int n = weapons_targets(&t), sams = 0;
        for (int i = 0; i < n; i++) sams += t[i].group == 1 && t[i].kind == TGT_SAM;
        CHECK(sams == 3, "three SAM launchers (%d)", sams);
    }
    CHECK(weapons_flares() == FLARES_FULL && weapons_damage() == 0, "the jet starts repaired with full flares");

    /* high and in range: the radar sees us and fires; the flares go out by themselves */
    const Target *t;
    int n = weapons_targets(&t);
    for (int i = 0; i < n; i++) if (t[i].group == 1) weapons_target(i)->cool = 0.5f;
    double hdg = world_bearing(ap->x, ap->z, CAMP.m.x, CAMP.m.z);
    fly_at(CAMP.m.x - sin(hdg) * 7000, CAMP.m.z - cos(hdg) * 7000, 900, CAMP.m.x, CAMP.m.z, 150);
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    int saw_radar = 0, saw_missile = 0, snapped = 0;
    for (int i = 0; i < 60 * 14 && !a->crashed; i++) {
        steer(0.02f, 0);
        frame();
        if (weapons_threat() == 1 && !saw_radar) { saw_radar = 1; run(0.1f); snap("90_sam_radar"); }
        if (weapons_threat() == 2) saw_missile = 1;
        if (saw_missile && !snapped && weapons_flares() < FLARES_FULL) {
            snapped = 1;
            snap("91_missile_warning");
            G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
            run(0.4f);
            snap("92_missile_flares");
            G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
        }
    }
    printf("  SAM site: %d missiles fired, %d hits, damage %.0f%%, %d flares left\n", weapons_launches(), weapons_hits_taken(), weapons_damage(), weapons_flares());
    CHECK(saw_radar, "the SAM radar warning should show");
    CHECK(weapons_launches() >= 1 && saw_missile, "the SAM site should fire at a jet high above it (%d)", weapons_launches());
    CHECK(weapons_flares() < FLARES_FULL, "flares should go out by themselves");
    CHECK(!a->crashed, "one SAM pass shouldn't kill the jet outright: %s", a->crash_reason);

    /* low: under the radar it can't see us */
    weapons_repair();
    for (int i = 0; i < n; i++) if (t[i].group == 1) weapons_target(i)->cool = 0;
    fly_at(CAMP.m.x - sin(hdg) * 6000, CAMP.m.z - cos(hdg) * 6000, 60, CAMP.m.x, CAMP.m.z, 150);
    int warn_low = 0;
    for (int i = 0; i < 60 * 5; i++) {
        double gy = world_height(a->x, a->z);
        a->y = gy + 60; a->vel[1] = 0;     /* hold 60 m above the ground */
        frame();
        warn_low |= weapons_threat() == 1;
    }
    CHECK(weapons_launches() == 0 && !warn_low, "flying at 60 m the SAM radar shouldn't see us (%d fired)", weapons_launches());

    /* kill the launchers: the mission is done */
    run(0.1f);
    CHECK(CAMP.step >= 2, "AWACS should have marked the launchers (step %d)", CAMP.step);
    for (int i = 0; i < n; i++) if (t[i].group == 1 && t[i].kind == TGT_SAM) weapons_hit_target(i, 1000);
    run(0.3f);
    CHECK(CAMP.state == CS_DONE, "destroying the three launchers should finish the SAM hunt (state %d)", CAMP.state);

    /* an AA gun shooting at a jet that stays put: hits, an engine lost, then shot down */
    weapons_repair();
    int gun = -1;
    for (int i = 0; i < n; i++) if (t[i].group == 1 && t[i].kind == TGT_AAA && t[i].alive) gun = i;
    CHECK(gun >= 0, "the SAM site has an AA gun");
    if (gun >= 0) {
        for (int i = 0; i < n; i++) if (t[i].kind == TGT_MANPADS) weapons_hit_target(i, 1000);   /* just the gun */
        double gx = t[gun].x, gz = t[gun].z;
        double px = gx - sin(hdg) * 2600, pz = gz - cos(hdg) * 2600;
        fly_at(px, pz, 300, gx, gz, 120);
        G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
        int traced = 0, lost_engine = 0;
        for (int i = 0; i < 60 * 600 && !a->crashed; i++) {
            /* fly passes at the gun, starting again 2.6 km out each time */
            if (world_dist(a->x, a->z, gx, gz) < 700) fly_at(px, pz, 300, gx, gz, 120);
            double gy = world_height(a->x, a->z);
            a->y = gy + 300; a->vel[1] = 0;
            frame();
            if (!traced && t[gun].burst > 0.4f && t[gun].burst < 0.8f && world_dist(a->x, a->z, gx, gz) < 1300) {
                traced = 1;
                snap("93_aaa_tracers");
            }
            if (!lost_engine && weapons_damage() >= 40) {
                lost_engine = 1;
                run(0.5f);
                CHECK(a->eng_state[0] == SYS_OFF, "40%% damage should stop the left engine");
                ac_engine_start(a, 0); run(1.0f);
                CHECK(a->eng_state[0] == SYS_OFF && a->eng_broken[0], "a shot-up engine shouldn't restart");
                snap("94_damaged_smoke");
            }
        }
        printf("  AA gun: %d hits, damage %.0f%%, %s\n", weapons_hits_taken(), weapons_damage(), a->crash_reason);
        CHECK(lost_engine, "the AA gun should knock out an engine");
        /* (the hits set the engine on fire too, and a fire nobody puts out can finish the jet first) */
        CHECK(a->crashed && (strstr(a->crash_reason, "Shot down") || strstr(a->crash_reason, "engine fire")), "the AA gun should shoot the jet down in the end (%s)", a->crash_reason);
        run(0.3f);
        CHECK(CAMP.state == CS_FAILED, "being shot down fails the sortie (state %d)", CAMP.state);
    }
    /* a new jet at base: the debrief tells what happened, then the jet is repaired */
    run(1.5f);
    CHECK(G.mode == M_CRASH, "being shot down shows the crash screen (mode %d)", G.mode);
    press(BTN_CROSS); run(0.5f);
    CHECK(G.mode == M_DEBRIEF, "after being shot down, the debrief opens at base (mode %d)", G.mode);
    CHECK(CAMP.result == 0 && CAMP.hits_taken > 0, "the debrief shows a failed sortie with hits taken (result %d, hits %d)", CAMP.result, CAMP.hits_taken);
    snap("95_debrief_shot_down");
    press(BTN_CROSS); run(0.2f);
    CHECK(weapons_damage() == 0 && weapons_flares() == FLARES_FULL, "the ground crew should repair the jet");
    CHECK(a->eng_state[0] == SYS_RUN || a->eng_state[0] == SYS_OFF, "engines in a sane state");
}

static int radio_said(const char *who, const char *text);
/* ---- every flyable aircraft starts cold and dark on the ramp; the F/A-18E flies campaign sorties ---- */
/* boarding each aircraft: the A-10's ladder, the F-18's ladder under the LEX and the walk along
 * it, and the Apache's footholds up to its door; seen from beside the plane, then from your eyes */
static void board_types_test(void)
{
    printf("boarding the A-10, the F-18, the Apache and the B-1B\n");
    static const int TYPES[4] = {PLANE_A10, PLANE_F18, PLANE_AH64, PLANE_B1B};
    static const char *NAME[4] = {"a10", "f18", "ah64", "b1b"};
    Aircraft *a = &G.ac;
    G.env.time = env_day(&G.env) * 86400.0 + 10.5 * 3600.0;
    game_new();
    run(0.5f);
    for (int ti = 0; ti < 4; ti++) {
        int type = TYPES[ti];
        if (a->type != type) CHECK(game_switch_plane(type), "%s can be picked at the main base", NAME[ti]);
        run(0.5f);
        BoardRoute r;
        model_board_route(type, &r);
        char nm[64];
        for (int pass = 0; pass < 2; pass++) {
            game_start_walk();
            run(1.2f);
            CHECK(G.mode == M_WALK && G.walk_target == WT_PLANE && (strstr(G.walk_prompt, "Climb") != NULL || strstr(G.walk_prompt, "ladder") != NULL),
                  "%s: at the foot of the way up the prompt says so ('%s')", NAME[ti], G.walk_prompt);
            if (pass == 0) {
                view_test_board_outside[0] = r.side * 4.6f;
                view_test_board_outside[1] = 0.9f;
                view_test_board_outside[2] = r.foot[2] + 4.2f;
            }
            game_start_board();
            CHECK(G.mode == M_BOARD, "%s: boarding starts", NAME[ti]);
            float t_climb, t_walk, t_step;
            game_board_times(&t_climb, &t_walk, &t_step);
            int next = r.lowered ? 0 : 1;   /* the next picture: ladder, climb, LEX, sill, seat */
            float t = 0, bad = 0;
            static const char *SHOT[5] = {"ladder", "climb", "lex", "sill", "seat"};
            while (G.mode == M_BOARD && t < 40) {
                frame();
                t += 1.0f / 60;
                for (int i = 0; i < 3; i++) if (!isfinite(G.pilot.pos[i])) bad = 1;
                int ph = G.board_phase, take = 0;
                if (next == 0 && ph == B_LADDER && G.board_t > 0.9f) take = 1;
                if (next == 1 && ph == B_CLIMB && G.board_t > t_climb * 0.55f) take = 1;
                if (next == 2 && t_walk <= 0) next = 3;
                if (next == 2 && ph == B_STEPIN && G.board_t > t_walk * 0.6f) take = 1;
                if (next == 3 && ph == B_STEPIN && G.board_t > t_walk + (t_step - t_walk) * 0.25f) take = 1;
                if (next == 4 && ph == B_STEPIN && G.board_t > t_walk + (t_step - t_walk) * 0.8f) take = 1;
                if (take) {
                    snprintf(nm, sizeof nm, "352_board_%s_%s_%d%s", NAME[ti], pass == 0 ? "out" : "eyes", next, SHOT[next]);
                    snap(nm);
                    next++;
                }
                if (pass == 0 && ph >= B_STRAP) break;
            }
            CHECK(!bad, "%s: the pilot's path has no holes in it", NAME[ti]);
            if (pass == 0) {
                memset(view_test_board_outside, 0, sizeof view_test_board_outside);
                CHECK(G.mode == M_BOARD && G.board_phase >= B_STRAP, "%s: from the ground to the seat (phase %d after %.1f s)", NAME[ti], G.board_phase, t);
                PilotPose seat;
                float e[3];
                ac_eye(type, e);
                if (type == PLANE_A10) model_seated_pose(&seat);
                else model_seated_pose_at(&seat, e);
                float d = sqrtf((G.pilot.pos[0] - seat.pos[0]) * (G.pilot.pos[0] - seat.pos[0]) +
                                (G.pilot.pos[1] - seat.pos[1]) * (G.pilot.pos[1] - seat.pos[1]) +
                                (G.pilot.pos[2] - seat.pos[2]) * (G.pilot.pos[2] - seat.pos[2]));
                CHECK(d < 0.25f, "%s: stepping in ends in the seat (%.2f m off)", NAME[ti], d);
                printf("  %s: climb %.1f s, along the LEX %.1f s, step in %.1f s, in the seat after %.1f s\n",
                       NAME[ti], t_climb, t_walk, t_step, t);
                press(BTN_CIRCLE);
                run(0.5f);
            } else {
                CHECK(G.mode == M_FLY && G.cam_shown == CAM_COCKPIT, "%s: boarding ends in the cockpit (mode %d, %.1f s)", NAME[ti], G.mode, t);
                run(1.0f);
                snprintf(nm, sizeof nm, "352_board_%s_eyes_9seated", NAME[ti]);
                snap(nm);
            }
        }
    }
    memset(view_test_board_outside, 0, sizeof view_test_board_outside);
}

/* the campaign: the A-10 and the Apache both wait on the flight line; walk to the other one to fly it */
static void two_aircraft_test(const Airport *ap)
{
    printf("the A-10 and the Apache on the ramp\n");
    Aircraft *a = &G.ac;
    G.env.time = env_day(&G.env) * 86400.0 + 9.5 * 3600.0;
    game_new();
    run(0.5f);
    const Aircraft *o = game_parked();
    CHECK(o && o->type == PLANE_AH64 && a->type == PLANE_A10, "a new campaign parks the Apache beside the A-10");
    if (!o) return;
    double d = world_dist(o->x, o->z, a->x, a->z);
    double along, across, al0, ac0;
    airport_local(ap, o->x, o->z, &along, &across);
    airport_local(ap, a->x, a->z, &al0, &ac0);
    printf("  Apache %.0f m from the A-10 (%.0f m along, %.0f m across; the A-10 %.0f, %.0f)\n", d, along, across, al0, ac0);
    CHECK(d > 28 && d < 45, "clear of the A-10's wings, but close by (%.0f m)", d);
    CHECK(fabs(across) > ap->width / 2 + 30, "well off the runway (%.0f m out)", across);
    CHECK(o->eng_state[0] == SYS_OFF && o->park_brake, "the Apache is cold and dark");
    /* walk out in front of the two of them and look back */
    game_start_walk();
    run(0.5f);
    {
        double mx = (a->x + o->x) / 2, mz = (a->z + o->z) / 2;
        G.walk_x = mx + sinf(a->heading) * 30 + cosf(a->heading) * 6;
        G.walk_z = mz + cosf(a->heading) * 30 - sinf(a->heading) * 6;
        G.walk_yaw = (float)atan2(mx - G.walk_x, mz - G.walk_z);
        G.look_pitch = 0.05f;
        run(0.3f);
        snap("353_ramp_a10_and_apache");
    }
    /* walk over to the Apache: X flies it instead */
    float sh = sinf(o->heading), ch = cosf(o->heading);
    G.walk_x = o->x + ch * 5.0; G.walk_z = o->z - sh * 5.0;
    run(0.4f);
    CHECK(G.walk_target == WT_OTHER && strstr(G.walk_prompt, "Apache") != NULL, "beside the Apache: '%s'", G.walk_prompt);
    snap("353b_walk_to_apache");
    double ox = o->x, oz = o->z, ax = a->x, az = a->z;
    press(BTN_CROSS);
    run(0.2f);
    CHECK(a->type == PLANE_AH64 && G.mode == M_BOARD, "X takes the Apache and starts boarding it (type %d mode %d)", a->type, G.mode);
    CHECK(world_dist(a->x, a->z, ox, oz) < 1, "the Apache stays where it was parked");
    o = game_parked();
    CHECK(o && o->type == PLANE_A10 && world_dist(o->x, o->z, ax, az) < 1, "the A-10 stays parked on its spot");
    for (int i = 0; i < 60 * 20 && G.mode == M_BOARD; i++) frame();
    CHECK(G.mode == M_FLY && G.cam_shown == CAM_COCKPIT, "in the Apache's back seat (mode %d)", G.mode);
    CHECK(a->eng_state[0] == SYS_OFF && a->park_brake, "the Apache is cold, ready to start");
    /* walk back and take the A-10 again */
    game_start_walk();
    run(0.5f);
    o = game_parked();
    G.walk_x = o->x + cosf(o->heading) * -5.0; G.walk_z = o->z + sinf(o->heading) * 5.0;
    run(0.4f);
    CHECK(G.walk_target == WT_OTHER && strstr(G.walk_prompt, "A-10") != NULL, "beside the A-10: '%s'", G.walk_prompt);
    press(BTN_CROSS);
    run(0.2f);
    CHECK(a->type == PLANE_A10 && G.mode == M_BOARD && game_parked() && game_parked()->type == PLANE_AH64, "and back to the A-10");
    press(BTN_CIRCLE);
    run(0.5f);
    /* a save and load brings the Apache back beside it */
    game_save();
    CHECK(game_load(), "the game loads");
    run(0.3f);
    CHECK(game_parked() && game_parked()->type == PLANE_AH64, "after loading the Apache is parked beside the A-10 again");
}

/* Gull Coast: the Super Hornet waits at Gull Point beside the A-10 and the Apache; walk to it, board
 * it and fly it off the coast base's runway */
static void gull_f18_test(void)
{
    printf("the Super Hornet at Gull Point\n");
    Aircraft *a = &G.ac;
    int map0 = G.set.map;
    game_title_map(MAP_COAST);
    G.env.time = env_day(&G.env) * 86400.0 + 9.5 * 3600.0;
    game_new();
    run(0.5f);
    Airport ap;
    world_start_airport(&ap);
    const Aircraft *h = NULL, *f = NULL;
    for (int i = 0; game_parked_n(i); i++) {
        if (game_parked_n(i)->type == PLANE_AH64) h = game_parked_n(i);
        if (game_parked_n(i)->type == PLANE_F18) f = game_parked_n(i);
    }
    CHECK(world_map() == MAP_COAST && a->type == PLANE_A10 && h && f, "a new war on Gull Coast parks the Apache and the Super Hornet beside the A-10");
    if (!f || !h) { game_title_map(map0); return; }
    CHECK(world_dist(f->x, f->z, h->x, h->z) > 28 && world_dist(f->x, f->z, a->x, a->z) > 28, "each with room to its neighbours");
    /* the three of them in a row */
    game_start_walk();
    run(0.5f);
    {
        double mx = (a->x + f->x) / 2, mz = (a->z + f->z) / 2;
        const float fd = 25, sd = -50;   /* in front and off to the A-10's side, looking down the row */
        G.walk_x = mx + sinf(a->heading) * fd + cosf(a->heading) * sd;
        G.walk_z = mz + cosf(a->heading) * fd - sinf(a->heading) * sd;
        G.walk_yaw = (float)atan2(mx - G.walk_x, mz - G.walk_z);
        G.look_pitch = 0.05f;
        run(5.0f);   /* let the earlier messages fade */
        snap("354_gull_point_three_aircraft");
    }
    /* walk to the Hornet */
    double fx = f->x, fz = f->z;
    G.walk_x = fx + cosf(f->heading) * -5.0; G.walk_z = fz + sinf(f->heading) * 5.0;
    run(0.4f);
    CHECK(G.walk_target == WT_OTHER && strstr(G.walk_prompt, "Super Hornet") != NULL, "beside the Super Hornet: '%s'", G.walk_prompt);
    press(BTN_CROSS);
    run(0.2f);
    CHECK(a->type == PLANE_F18 && G.mode == M_BOARD && world_dist(a->x, a->z, fx, fz) < 1, "X takes the Super Hornet and starts up its ladder");
    for (int i = 0; i < 60 * 20 && G.mode == M_BOARD; i++) frame();
    CHECK(G.mode == M_FLY && a->type == PLANE_F18 && a->eng_state[0] == SYS_OFF, "in the Hornet's cockpit, cold and ready to start (mode %d)", G.mode);
    snap("354b_gull_point_f18_cockpit");
    /* and it flies from Gull Point */
    game_place_ready(PLANE_F18);
    run(0.3f);
    a->park_brake = 0; a->throttle = 1; a->flaps = 1;
    for (int i = 0; i < 60 * 60 && a->on_ground && !a->crashed; i++) {
        in.ly = a->ias > PLANES[PLANE_F18].vr ? 0.6f : 0;
        in.lx = 0;
        frame();
    }
    in.ly = 0;
    for (int i = 0; i < 60 * 8 && !a->crashed; i++) { steer(0.15f, 0); frame(); }
    in.ly = in.lx = 0;
    printf("  Hornet from Gull Point: %.0f m above the runway at %.0f knots\n", a->y - ap.elev, KT(a->ias));
    CHECK(!a->on_ground && !a->crashed && a->y - ap.elev > 30, "the Super Hornet takes off from Gull Point (%.0f m up)", a->y - ap.elev);
    G.mode = M_TITLE;
    game_title_map(map0);
}

static void cold_ramp_test(const Airport *ap)
{
    printf("cold and dark on the ramp\n");
    Aircraft *a = &G.ac;
    G.env.time = env_day(&G.env) * 86400.0 + 10.0 * 3600.0;
    game_new();
    run(0.5f);
    AirportSpot rs = airport_spot_ramp(ap);
    double along, across;
    airport_local(ap, a->x, a->z, &along, &across);
    printf("  A-10 at %.0f m along, %.0f m across (ramp spot %.0f, %.0f), heading %.0f deg (runway %.0f)\n",
           along, across, rs.along, rs.across, a->heading * 57.3f, ap->hdg * 57.3f);
    CHECK(a->type == PLANE_A10 && a->on_ground && fabs(along - rs.along) < 2 && fabs(across - rs.across) < 2,
          "a new campaign's A-10 waits on the ramp beside the runway, not on it (%.0f, %.0f)", along, across);
    CHECK(fabsf(wrapf(a->heading - (float)(ap->hdg - M_PI / 2))) < 0.05f, "nose toward the runway");
    CHECK(fabs(across) > ap->width / 2 + 30, "well clear of the runway and the taxi lane (%.0f m out)", across);
    CHECK(a->eng_state[0] == SYS_OFF && !panels_dc(a) && a->canopy_open && a->park_brake, "cold and dark");
    G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE; G.chase_hdg = a->heading + 0.6f;
    run(1);
    snap("500_ramp_cold_a10");
    /* start up and taxi straight off the ramp: nothing in the way */
    game_action(ACT_ENGINE, 0);
    for (int i = 0; i < 60 * 120 && G.autostart; i++) frame();
    CHECK(a->eng_state[0] == SYS_RUN && a->eng_state[1] == SYS_RUN, "START brings the A-10's engines up on the ramp");
    if (a->park_brake) game_action(ACT_PARK, 0);
    double x0 = a->x, z0 = a->z;
    for (int i = 0; i < 60 * 20 && world_dist(a->x, a->z, x0, z0) < 30; i++) { a->throttle = ac_speed(a) < 3 ? 0.6f : 0.2f; frame(); }
    a->throttle = 0;
    in.held |= BTN_CROSS; run(3); in.held &= ~BTN_CROSS;
    double moved = world_dist(a->x, a->z, x0, z0);
    airport_local(ap, a->x, a->z, &along, &across);
    printf("  taxied %.0f m off the ramp, now %.0f m from the centre line\n", moved, across);
    CHECK(!a->crashed && moved > 25 && across > ap->width / 2, "the A-10 taxis off the ramp toward the runway without hitting anything (%.0f m)", moved);
    CHECK(across < rs.across - 20, "taxiing forward heads toward the runway");

    /* the Super Hornet: from the pause menu's aircraft list, cold on the same ramp */
    a->throttle = 0; a->park_brake = 1;
    run(0.5f);
    CHECK(game_switch_plane(PLANE_F18), "the F/A-18E can be picked at the main base");
    run(0.5f);
    airport_local(ap, a->x, a->z, &along, &across);
    CHECK(a->type == PLANE_F18 && a->on_ground && fabs(along - rs.along) < 2 && fabs(across - rs.across) < 2,
          "the Super Hornet waits on the ramp too (%.0f, %.0f)", along, across);
    CHECK(a->eng_state[0] == SYS_OFF && a->eng_state[1] == SYS_OFF && !panels_dc(a) && !panels_get(SW_BATT), "and it is cold and dark");
    G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE; G.chase_hdg = a->heading + 0.6f;
    run(1);
    snap("501_ramp_cold_f18");
    /* its battery and generator switches sit on the right console */
    int spring0 = G.set.look_spring;
    G.set.look_spring = 0;   /* the look stays where it is put */
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    look(0.9f, -0.6f);
    run(0.3f);
    clear_toasts();
    snap("502_f18_elec_panel_cold");
    CHECK(tap_tag("BATT"), "the Super Hornet has a BATT switch to tap");
    CHECK(panels_get(SW_BATT) && panels_dc(a), "the battery switch gives it power");
    run(0.3f);
    look(0, 0);
    game_action(ACT_ENGINE, 0);
    float t = 0;
    for (; t < 120 && G.autostart; t += 1.0f / 60) frame();
    CHECK(a->eng_state[0] == SYS_RUN && a->eng_state[1] == SYS_RUN && panels_ac(a), "START brings both F404s up with the generators on (%.0f s)", t);
    look(0.9f, -0.6f);
    run(0.3f);
    clear_toasts();
    snap("503_f18_elec_panel_on");
    look(0, 0);
    G.set.look_spring = spring0;

    /* a campaign sortie in the Super Hornet */
    CHECK(campaign_at_base(), "the Super Hornet is at home at the main base");
    CHECK(strstr(loadout_name(5), "AIM-9") != NULL, "it has an air to air loadout (%s)", loadout_name(5));
    loadout_apply(a, 5);
    weapons_reload();
    CHECK(weapons_count(WPN_AIM9) == 8, "air to air loads the AIM-9s (%d, %s)", weapons_count(WPN_AIM9), loadout_name(5));
    loadout_apply(a, 0);
    weapons_reload();
    campaign_set_offer(1, MIS_CAS);
    campaign_pick(1);
    campaign_start();
    CHECK(CAMP.state == CS_ACTIVE && a->type == PLANE_F18, "a close air support sortie starts in the F/A-18E (state %d)", CAMP.state);
    campaign_say("Warthog 1", "Warthog 1, ready for tasking");
    printf("  radio: %s: %s\n", CAMP.radio[0].who, CAMP.radio[0].text);
    CHECK(radio_said("Rhino 1", "Rhino 1, ready"), "on the radio the Super Hornet is Rhino 1, not Warthog 1 (%s: %s)", CAMP.radio[0].who, CAMP.radio[0].text);
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    run(0.5f);
    snap("504_f18_campaign_radio");
    campaign_abort();
    run(0.2f);
    /* back to the A-10 for whatever comes next */
    game_switch_plane(PLANE_A10);
    run(0.3f);
}

/* ---- v0.33: belly landings with the gear up, and the ejection seat ---- */
static void leave_debrief(void)
{
    for (int i = 0; i < 6 && G.mode != M_FLY; i++) { press(BTN_CROSS); run(0.3f); }
    /* the new jet waits cold on the ramp; the checks after this fly it, so start it */
    if (G.mode == M_FLY && G.ac.on_ground && G.ac.eng_state[0] == SYS_OFF) game_place_ready(G.ac.type);
}

static void eject_test(const Airport *ap)
{
    Aircraft *a = &G.ac;
    /* gear up, gently onto the runway: it slides to a stop on its belly and you walk away */
    {
        double x, z;
        airport_point(ap, -ap->len / 2 + 300, 0, &x, &z);
        ac_init(a, PLANE_A10, x, z, ap->hdg);
        a->on_ground = 0; a->park_brake = 0; a->gear = 0; a->gear_down = 0; a->flaps = 1;
        a->y = world_height(x, z) + PLANES[PLANE_A10].fus_h * 0.5f + 0.3f;
        rot_from_hpb(a->rot, ap->hdg, 0.04f, 0);
        for (int k = 0; k < 3; k++) a->vel[k] = a->rot[6 + k] * 62;
        a->vel[1] = -0.8f;
        a->throttle = 0.25f;
        G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
        G.mode = M_FLY;
    }
    int saw_slide = 0, snapped = 0;
    for (int i = 0; i < 60 * 40 && G.mode == M_FLY; i++) {
        frame();
        if (a->crashed == CRASH_SLIDE) {
            saw_slide = 1;
            if (!snapped && ac_speed(a) < 45) {
                snapped = 1;
                snap("96_belly_slide_cockpit");
                G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
                run(0.6f);
                snap("97_belly_slide_outside");
                listen("scrape", 1);
            }
        }
        if (a->crashed && a->crashed != CRASH_SLIDE) break;
    }
    run(0.5f);
    CHECK(saw_slide, "touching down with the gear up should start a belly slide (crashed %d: %s)", a->crashed, a->crash_reason);
    CHECK(a->crashed == CRASH_LANDED, "a gentle belly landing should end with the jet stopped and you fine (crashed %d: %s)", a->crashed, a->crash_reason);
    CHECK(G.mode == M_CRASH, "after the slide the crash landing screen shows (mode %d)", G.mode);
    snap("98_crash_landing_screen");
    press(BTN_SQUARE); run(0.5f);
    CHECK(G.mode == M_WALK, "Square on the crash landing screen should let you climb out (mode %d)", G.mode);
    run(1.0f);
    G.look_yaw = 0; G.walk_yaw = wrap_angle_t(world_bearing(G.walk_x, G.walk_z, a->x, a->z)); run(0.2f);
    snap("99_belly_wreck_walk");
    new_jet(); run(0.5f);
    leave_debrief();
    CHECK(G.mode == M_FLY && !a->crashed, "a new jet at the base after the crash landing (mode %d)", G.mode);

    /* a hard one: gear up, far too fast */
    {
        double x, z;
        airport_point(ap, -ap->len / 2 + 300, 0, &x, &z);
        ac_init(a, PLANE_A10, x, z, ap->hdg);
        a->on_ground = 0; a->park_brake = 0; a->gear = 0; a->gear_down = 0;
        a->y = world_height(x, z) + PLANES[PLANE_A10].fus_h * 0.5f - 0.05f;
        rot_from_hpb(a->rot, ap->hdg, 0, 0);
        for (int k = 0; k < 3; k++) a->vel[k] = a->rot[6 + k] * 150;
        a->vel[1] = -1.0f;
    }
    for (int i = 0; i < 60 * 10 && !a->crashed; i++) frame();
    CHECK(a->crashed == CRASH_DEAD, "a belly landing far too fast should be a crash (crashed %d)", a->crashed);
    run(0.5f);
    press(BTN_CROSS); run(0.5f);
    leave_debrief();

    /* eject: pull the handle twice; the seat fires, the chute opens, you come down and the helicopter picks you up */
    {
        double x, z;
        airport_point(ap, -9000, 2500, &x, &z);
        fly_at(x, z, 450, ap->x, ap->z, 140);
        a->ap_on = 0;
        G.mode = M_FLY; G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
        run(0.3f);
    }
    CHECK(!game_eject_button(), "no EJECT button while the jet is fine");
    a->eng_state[0] = a->eng_state[1] = SYS_OFF; a->engine_on = 0;   /* both engines out */
    G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
    run(0.4f);
    CHECK(game_eject_button(), "both engines out shows the EJECT button");
    snap("99b_eject_button");
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    run(0.2f);
    G.look_yaw = 0; G.look_pitch = -0.95f; run(0.05f);
    snap("99c_eject_handle");
    G.look_pitch = 0;
    game_action(ACT_EJECT, 0); run(0.2f);
    CHECK(G.mode == M_FLY && !eject_active(), "one pull only arms the handle (mode %d)", G.mode);
    { float ex, ey; ui_eject_pos(&ex, &ey); tap(ex, ey); }
    CHECK(G.mode == M_EJECT && eject_in_air(), "the second pull (a tap on EJECT) fires the seat (mode %d)", G.mode);
    double y0 = 0, px, py, pz;
    eject_pos(&px, &y0, &pz);
    run(0.45f);
    snap("100_eject_seat");
    listen("eject", 1);
    eject_pos(&px, &py, &pz);
    CHECK(py > y0 + 5, "the seat should shoot you up out of the jet (%.1f m)", py - y0);
    run(3.0f);
    snap("101_eject_chute");
    in.lx = 1; run(1.5f); in.lx = 0;
    G.orbit_pitch = -0.3f; run(0.5f);
    snap("102_eject_chute_below");
    int jet_lost = 0;
    for (int i = 0; i < 60 * 200 && G.mode == M_EJECT; i++) { frame(); if (a->crashed) jet_lost = 1; }
    CHECK(G.mode == M_WALK && eject_down(), "under the chute you should come down safe and walk (mode %d, crashed %d: %s)", G.mode, a->crashed, a->crash_reason);
    double hx, hy, hz;
    int hs = eject_helo(&hx, &hy, &hz);
    CHECK(hs == 1, "the rescue helicopter should be on its way (%d)", hs);
    for (int i = 0; i < 60 * 120 && !a->crashed; i++) frame();
    CHECK(jet_lost || a->crashed, "the jet flies on alone and crashes (crashed %d)", a->crashed);
    CHECK(a->crashed == CRASH_DEAD, "the jet is lost (crashed %d: %s)", a->crashed, a->crash_reason);
    for (int i = 0; i < 60 * 150 && eject_helo(&hx, &hy, &hz) != 2; i++) frame();
    CHECK(eject_helo(&hx, &hy, &hz) == 2, "the helicopter should land by you");
    G.walk_yaw = wrap_angle_t(world_bearing(G.walk_x, G.walk_z, hx, hz)); G.look_pitch = 0.05f;
    run(0.3f);
    snap("103_rescue_helo");
    listen("rotor", 1);
    {
        /* walk over to it */
        printf("  helicopter down %.0f m away\n", world_dist(G.walk_x, G.walk_z, hx, hz));
        for (int i = 0; i < 60 * 150 && G.walk_target != WT_HELO; i++) {   /* the helicopter may set down a way off */
            G.walk_yaw = wrap_angle_t(world_bearing(G.walk_x, G.walk_z, hx, hz));
            in.ly = -1; frame();
        }
        in.ly = 0; run(0.1f);
        printf("  walked to the helicopter: %.1f m left, mode %d\n", world_dist(G.walk_x, G.walk_z, hx, hz), G.mode);
    }
    CHECK(G.walk_target == WT_HELO, "walking to the helicopter should offer to climb aboard (target %d '%s')", G.walk_target, G.walk_prompt);
    press(BTN_CROSS); run(0.5f);
    for (int i = 0; i < 6 && G.mode != M_FLY; i++) { press(BTN_CROSS); run(0.3f); }
    CHECK(G.mode == M_FLY && !a->crashed && !eject_active(), "climbing aboard flies you home to a new jet (mode %d)", G.mode);
    CHECK(a->on_ground && a->eng_state[0] == SYS_OFF && a->canopy_open, "the new jet waits cold and dark on the ramp");
    game_place_ready(a->type);
}

/* ---- enemy fighters: MiGs come in, shoot at you, and you shoot them down (v0.36) ---- */
static void point_jet_at(double x, double y, double z, float speed)
{
    Aircraft *a = &G.ac;
    double dx = x - a->x, dy = y - a->y, dz = z - a->z;
    rot_from_hpb(a->rot, world_bearing(a->x, a->z, x, z), atan2f((float)dy, (float)sqrt(dx * dx + dz * dz)), 0);
    memset(a->rate, 0, sizeof a->rate);
    for (int k = 0; k < 3; k++) a->vel[k] = a->rot[6 + k] * speed;
}


/* MiGs on the F/A-18E and the Apache (v0.86): raids on the Super Hornet past 12 km from the ship; for the
 * Apache, MiGs that have to find a low helicopter first, a gunner who calls bandits and shoots helicopters */
static int find_pause(const char *what);
static int toast_has(const char *what);
static int heard_radio(const char *what)
{
    for (int i = 0; i < CAMP_RADIO; i++) if (CAMP.radio[i].t > 0 && strstr(CAMP.radio[i].text, what)) return 1;
    return 0;
}
static double hold_x, hold_z;
static void hold_jet(double agl, float spd)
{
    Aircraft *a = &G.ac;
    float hdg = atan2f(a->rot[6], a->rot[8]);
    a->x = hold_x; a->z = hold_z;   /* stays on its spot: only the distance from the ship matters here */
    a->y = world_height(a->x, a->z) + agl;
    rot_from_hpb(a->rot, hdg, 0, 0);
    memset(a->rate, 0, sizeof a->rate);
    for (int k = 0; k < 3; k++) a->vel[k] = a->rot[6 + k] * spd;
}
static void jet_engines_on(void)
{
    Aircraft *a = &G.ac;
    for (int e = 0; e < 2; e++) { a->eng_state[e] = SYS_RUN; a->eng_n[e] = 0.9f; a->pump[e] = 1; a->thr_cut[e] = 0; }
    a->engine_on = 1;
}
static int mig_nearest(double *d_out)
{
    const Aircraft *a = &G.ac;
    int best = -1;
    double bd = 1e18, p[3];
    for (int i = 0; i < MAX_MIGS; i++) {
        int st = migs_info(i, p, NULL);
        if (st <= 0 || st >= 6) continue;
        double d = sqrt((p[0] - a->x) * (p[0] - a->x) + (p[1] - a->y) * (p[1] - a->y) + (p[2] - a->z) * (p[2] - a->z));
        if (d < bd) { bd = d; best = i; }
    }
    if (d_out) *d_out = bd;
    return best;
}
static int any_sees(void)
{
    for (int i = 0; i < MAX_MIGS; i++) if (migs_sees(i)) return 1;
    return 0;
}

static void mig_f18_test(void)
{
    printf("migs on the F/A-18E\n");
    Aircraft *a = &G.ac;
    G.mode = M_TITLE;
    G.practice = PR_NONE;
    run(0.2f);
    int cr = ui_title_row("Carrier (F/A-18E)");
    CHECK(cr >= 0, "the main menu should have a Carrier row");
    if (cr < 0) return;
    clear_toasts();
    tap(SCREEN_W / 2, 148 + cr * 30 + 15);
    run(0.5f);
    CHECK(a->type == PLANE_F18 && carrier_active(), "Carrier puts you in the Super Hornet at sea (type %d)", a->type);
    if (a->type != PLANE_F18 || !carrier_active()) return;
    CHECK(weapons_count(WPN_AIM9) == 4, "the Super Hornet carries four AIM-9s (%d)", weapons_count(WPN_AIM9));
    double cx, cz;
    float ch;
    carrier_pos(&cx, &cz, &ch);
    migs_reset();
    migs_kills_reset();
    carrier_set_approach(a, 900);   /* off the catapult */
    jet_engines_on();
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;

    /* 6 km from the ship: Magic warns you once, and nothing comes */
    fly_at(cx + 6000, cz, 2500, cx, cz - 30000, 200);
    hold_x = a->x; hold_z = a->z;
    int told = 0;
    for (int i = 0; i < 60 * 150; i++) {
        hold_jet(2500, 200);
        frame();
        if (heard_radio("Past 12 km from the ship")) told = 1;
    }
    CHECK(told, "Magic says MiGs come past 12 km from the ship");
    CHECK(!migs_active(), "close to the ship, no MiGs (%d)", migs_active());

    /* 20 km out: a raid comes inside a couple of minutes */
    fly_at(cx + 20000, cz, 2500, cx + 20000, cz - 30000, 200);
    hold_x = a->x; hold_z = a->z;
    int came = 0, said = 0;
    for (int i = 0; i < 60 * 130 && !came; i++) {
        hold_jet(2500, 200);
        frame();
        if (heard_radio("bandit") || heard_radio("Bandit")) said = 1;
        if (migs_alive()) came = i;
    }
    for (int i = 0; i < 10; i++) { frame(); if (heard_radio("Select AIM-9")) said = 1; }
    printf("  raid after %.0f s past 12 km: %d MiG(s)\n", came / 60.0f, migs_alive());
    CHECK(came && migs_alive() >= 1, "past 12 km from the ship, MiGs come out to meet the Super Hornet");
    CHECK(said, "Magic calls the raid with a direction and AIM-9");

    /* they show on the HUD and the AIM-9 gets its tone */
    double d;
    int t = mig_nearest(&d);
    CHECK(t >= 0, "a MiG to fight");
    if (t < 0) return;
    float hdg = atan2f(a->rot[6], a->rot[8]);
    float s = sinf(hdg), c = cosf(hdg);
    migs_test_place(t, a->x + s * 2500, a->y + 150, a->z + c * 2500, hdg, 3);
    migs_test_flares(t, 0);
    weapons_set_armed(1);
    for (int i = 0; i < 10 && weapons_selected() != WPN_AIM9; i++) press(BTN_TRIANGLE);
    CHECK(weapons_selected() == WPN_AIM9, "Triangle reaches the AIM-9s in the Super Hornet");
    double mp[3];
    for (int i = 0; i < 60 * 3 && migs_seeker() != 2; i++) { migs_info(t, mp, NULL); point_jet_at(mp[0], mp[1], mp[2], 200); frame(); }
    CHECK(migs_seeker() == 2, "the AIM-9 growls on the MiG in the Super Hornet (%d)", migs_seeker());
    for (int i = 0; i < 150; i++) { migs_info(t, mp, NULL); point_jet_at(mp[0], mp[1], mp[2], 200); frame(); }
    clear_toasts(); frame();
    snap("309_f18_aim9_tone");
    press(BTN_CIRCLE);
    for (int i = 0; i < 60 * 20 && migs_kills() == 0 && migs_aim9_flying(); i++) frame();
    CHECK(migs_kills() == 1, "the Super Hornet's AIM-9 shoots the MiG down (kills %d)", migs_kills());

    /* the pause menu's MiG practice is there in the Super Hornet too (once no MiGs are about) */
    migs_reset();
    press(BTN_START); run(0.1f);
    CHECK(G.mode == M_PAUSE && find_pause("MiGs"), "the pause menu offers a MiG practice in the Super Hornet");
    if (G.mode == M_PAUSE) press(BTN_CIRCLE);
    run(0.1f);
    weapons_set_armed(0);
    migs_reset();
    G.mode = M_TITLE;
    G.practice = PR_NONE;
    run(0.2f);
}

static void mig_apache_test(void)
{
    printf("migs on the Apache\n");
    Aircraft *a = &G.ac;
    int assist0 = G.set.assist, enemy0 = G.set.enemy;
    if (getenv("WARTHOG_ENEMY")) G.set.enemy = atoi(getenv("WARTHOG_ENEMY"));   /* try Easy (0) or Hard (2) by hand */
    G.set.assist = 0;
    G.mode = M_TITLE;
    G.practice = PR_NONE;
    run(0.2f);
    int r = ui_title_row("Apache (AH-64D)");
    CHECK(r >= 0, "the main menu should have an Apache row");
    if (r < 0) return;
    clear_toasts();
    tap(SCREEN_W / 2, 148 + r * 30 + 15);
    run(0.5f);
    CHECK(a->type == PLANE_AH64, "Apache puts you in the AH-64D (type %d)", a->type);
    if (a->type != PLANE_AH64) return;
    game_place_ready(PLANE_AH64);   /* skip the start-up (apache_test checks it) */
    run(0.5f);
    hold(BTN_UP, 2.5f);
    run(6);
    CHECK(!a->on_ground && !a->crashed, "the Apache is hovering");
    migs_reset();
    migs_kills_reset();
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;

    /* the pause menu: Practice MiGs works in the Apache, with its own warning */
    press(BTN_START); run(0.1f);
    int found = G.mode == M_PAUSE && find_pause("MiGs");
    CHECK(found, "the pause menu offers a MiG practice in the Apache");
    if (found) press(BTN_CROSS);
    run(0.2f);
    if (G.mode == M_PAUSE) { press(BTN_CIRCLE); migs_practice(); }
    CHECK(migs_alive() == 2, "two MiGs come for the Apache (%d)", migs_alive());
    int warned = 0;
    for (int i = 0; i < 6; i++) { frame(); if (heard_radio("Get low")) warned = 1; }
    CHECK(warned, "Magic tells the Apache to get low");

    /* hovering low, far off, they can't see you; the gunner calls them once they're close */
    gunner_order(GO_FREE);
    weapons_set_armed(1);
    int saw_low = 0, called = 0;
    double d = 1e9;
    for (int i = 0; i < 60 * 40; i++) {
        frame();
        mig_nearest(&d);
        if (d > 3500 && any_sees()) saw_low = 1;
        if (heard_radio("Bandit! MiG")) called = 1;
        if (d < 4500) break;
    }
    printf("  MiGs at %.0f m: seen while low and far %s, gunner called %s\n", d, saw_low ? "yes" : "no", called ? "yes" : "no");
    CHECK(!saw_low, "a hovering Apache 8 m up isn't seen from far off");
    CHECK(called, "the gunner calls the bandits");
    clear_toasts(); frame();
    {
        int t = mig_nearest(NULL);
        double p[3];
        if (t >= 0 && migs_info(t, p, NULL)) {
            float hdg = atan2f(a->rot[6], a->rot[8]);
            look(wrap_angle_t(world_bearing(a->x, a->z, p[0], p[2]) - hdg), 0.15f);
            frame();
            snap("336_apache_mig_bandit");
            look(0, 0);
        }
    }

    /* climb up to 300 m and they see you at once */
    double hx = a->x, hz = a->z, hy = a->y;
    int seen_high = 0;
    for (int i = 0; i < 60 * 3 && !seen_high; i++) {
        a->y = world_height(a->x, a->z) + 300;
        frame();
        seen_high = any_sees();
    }
    CHECK(seen_high, "up at 300 m the MiGs see the Apache");
    a->x = hx; a->z = hz; a->y = hy;
    memset(a->vel, 0, sizeof a->vel);

    /* the fight: stay low; they get shots, the flares and the hill work, the gunner fights back */
    migs_reset();
    {
        float hdg = atan2f(a->rot[6], a->rot[8]);
        migs_spawn(2, a->x + sinf(hdg) * 14000, a->z + cosf(hdg) * 14000, hdg + 3.14159f);
    }
    /* the same dice every run, so the fight doesn't depend on which tests ran before it */
    migs_seed(0x51f15e7u); weapons_seed(0x1234567u);
    int launches0 = weapons_launches(), hits0 = weapons_hits_taken(), rounds0 = weapons_gun_rounds();
    int downs = 0;
    for (int i = 0; i < 60 * 180 && !a->crashed && migs_active(); i++) {
        frame();
        for (int m = 0; m < MAX_MIGS; m++) if (migs_info(m, NULL, NULL) == 6) downs = 1;
    }
    printf("  3 min low against two MiGs: %d missiles at you, %d hits, damage %.0f%%, %s, gunner fired %d rounds, MiG kills %d\n",
           weapons_launches() - launches0, weapons_hits_taken() - hits0, weapons_damage(), a->crashed ? "shot down" : "still flying",
           rounds0 - weapons_gun_rounds(), migs_kills());
    if (G.set.enemy <= 1) CHECK(!a->crashed, "a low Apache can live through a MiG pass (%s)", a->crash_reason);
    if (a->crashed) { G.set.assist = assist0; G.set.enemy = enemy0; G.mode = M_TITLE; G.practice = PR_NONE; run(0.2f); return; }
    CHECK(!downs || migs_kills() > 0, "no MiG flies into the ground chasing a low Apache");
    if (G.set.enemy == 1) CHECK(weapons_launches() > launches0 || weapons_hits_taken() > hits0, "on Normal the MiGs still make it a fight");

    /* an enemy helicopter: the gunner takes it with the 30 mm */
    migs_reset();
    migs_kills_reset();
    weapons_repair();
    {
        float hdg = atan2f(a->rot[6], a->rot[8]);
        migs_spawn_helos(1, a->x + sinf(hdg) * 1500, a->z + cosf(hdg) * 1500, a->x, a->z);
    }
    printf("  after the MiG fight: %.0f m up, %.1f m/s\n", a->agl, ac_speed(a));
    double px = a->x, pz = a->z, py = world_height(a->x, a->z) + PLANES[PLANE_AH64].gear_h + 12;
    int r1 = weapons_gun_rounds(), shot = 0;
    for (int i = 0; i < 60 * 30 && migs_kills() == 0 && !a->crashed; i++) {
        a->x = px; a->z = pz; a->y = py;   /* a steady hover: this is about the gunner */
        memset(a->vel, 0, sizeof a->vel);
        frame();
        if (!shot && weapons_gun_rounds() < r1 - 10) { shot = 1; clear_toasts(); snap("337_apache_gunner_helo"); }
    }
    printf("  enemy helicopter: gunner fired %d rounds, kills %d, %s %s\n", r1 - weapons_gun_rounds(), migs_kills(), a->crashed ? "crashed:" : "flying", a->crashed ? a->crash_reason : "");
    CHECK(weapons_gun_rounds() < r1, "the gunner fires at the enemy helicopter");
    CHECK(migs_kills() == 1, "his 30 mm shoots the helicopter down (%d)", migs_kills());

    gunner_order(GO_HOLD);
    weapons_set_armed(0);
    migs_reset();
    G.set.assist = assist0;
    G.set.enemy = enemy0;
    G.mode = M_TITLE;
    G.practice = PR_NONE;
    run(0.2f);
}

static void mig_test(const Airport *ap)
{
    Aircraft *a = &G.ac;
    double x, z;
    airport_point(ap, -5000, -6000, &x, &z);
    fly_at(x, z, 1800, ap->x, ap->z, 150);
    float hdg = world_bearing(x, z, ap->x, ap->z);
    a->ap_on = 1; a->ap_mode = AP_HDG; a->ap_alt = (float)a->y; a->ap_spd = 150; a->ap_hdg = hdg;
    G.mode = M_FLY; G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    loadout_apply(a, LO_STANDARD);
    weapons_rearm();
    weapons_repair();
    weapons_set_armed(1);
    /* both engines running */
    for (int e = 0; e < 2; e++) { a->eng_state[e] = SYS_RUN; a->eng_n[e] = 0.9f; a->pump[e] = 1; a->thr_cut[e] = 0; }
    a->engine_on = 1;
    migs_reset();
    migs_kills_reset();
    run(0.3f);
    CHECK(weapons_count(WPN_AIM9) == 2, "the standard loadout carries two AIM-9s (%d)", weapons_count(WPN_AIM9));

    /* a picture of a MiG beside you, from the chase camera */
    {
        float s = sinf(hdg), c = cosf(hdg);
        migs_test_place(0, a->x + c * 17 + s * 26, a->y + 4, a->z - s * 17 + c * 26, hdg, 5);
        G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE; G.chase_hdg = hdg;
        run(0.05f);
        migs_test_place(0, a->x + c * 17 + s * 26, a->y + 4, a->z - s * 17 + c * 26, hdg, 5);
        frame();
        snap("104_mig_alongside");
        migs_reset();
    }

    /* practice from the pause menu: two MiGs come at you */
    press(BTN_START); run(0.1f);
    CHECK(G.mode == M_PAUSE, "Start pauses (mode %d)", G.mode);
    {
        int found = 0;
        G.cursor = 0;
        for (int i = 0; i < 16 && !found; i++) {
            if (strstr(ui_pause_label(G.cursor), "MiGs")) found = 1;
            else press(BTN_DOWN);
        }
        if (found) snap("104b_pause_migs");
        CHECK(found, "the pause menu offers a MiG practice");
        if (found) press(BTN_CROSS);
    }
    run(0.2f);
    if (G.mode == M_PAUSE) { press(BTN_CIRCLE); migs_practice(); }
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    CHECK(migs_alive() == 2, "two MiGs should be on the way (%d)", migs_alive());

    /* they close in and fire a heat-seeker; your flares go out by themselves */
    int launches0 = weapons_launches(), flares0 = weapons_flares(), saw_box = 0;
    for (int i = 0; i < 60 * 90 && weapons_launches() == launches0 && !a->crashed; i++) {
        frame();
        double p[3];
        if (!saw_box && migs_info(0, p, NULL) && world_dist(a->x, a->z, p[0], p[2]) < 9000) {
            saw_box = 1;
            G.look_yaw = wrap_angle_t(world_bearing(a->x, a->z, p[0], p[2]) - hdg); G.look_pitch = 0.1f;
            frame();
            snap("105_mig_inbound_hud");
            listen("mig_inbound", 1);
            G.look_yaw = 0; G.look_pitch = 0;
        }
    }
    CHECK(weapons_launches() > launches0, "a MiG should fire a missile at you (launches %d)", weapons_launches());
    printf("  MiG missile: threat %d, flares %d\n", weapons_threat(), weapons_flares());
    for (int i = 0; i < 60 * 12 && !a->crashed && (weapons_threat() == 2 || i < 30); i++) frame();
    CHECK(!a->crashed, "the first MiG missile shouldn't always kill you (%s)", a->crash_reason);
    CHECK(weapons_flares() < flares0, "flares should go out against the MiG's missile (%d left of %d)", weapons_flares(), flares0);
    printf("  MiG fight: damage %.0f%%, %d hits, %d flares left\n", weapons_damage(), weapons_hits_taken(), weapons_flares());
    if (a->crashed) return;

    /* the AIM-9: choose it, point at a MiG, wait for the tone, fire */
    weapons_repair();
    while (weapons_selected() != WPN_AIM9) press(BTN_TRIANGLE);
    CHECK(migs_seeker() >= 1, "the AIM-9 seeker should be looking (%d)", migs_seeker());
    int target = -1;
    for (int i = 0; i < MAX_MIGS; i++) if (migs_info(i, NULL, NULL) > 0 && migs_info(i, NULL, NULL) < 6) { target = i; break; }
    CHECK(target >= 0, "a MiG to shoot at");
    if (target < 0) return;
    /* put it 2.5 km in front of you, flying away */
    {
        float s = sinf(hdg), c = cosf(hdg);
        migs_test_place(target, a->x + s * 2500, a->y + 150, a->z + c * 2500, hdg, 3);
    }
    double mp[3];
    for (int i = 0; i < 60 * 3 && migs_seeker() != 2; i++) {
        migs_info(target, mp, NULL);
        point_jet_at(mp[0], mp[1], mp[2], 150);
        frame();
    }
    CHECK(migs_seeker() == 2, "pointing at the MiG should give the AIM-9 tone (%d)", migs_seeker());
    for (int i = 0; i < 150; i++) { migs_info(target, mp, NULL); point_jet_at(mp[0], mp[1], mp[2], 150); frame(); }   /* the weapon list fades */
    clear_toasts(); frame();
    snap("106_aim9_tone");
    CHECK(listen("aim9_tone", 1) > 0.01f, "the tone should be heard");
    int n0 = weapons_count(WPN_AIM9);
    press(BTN_CIRCLE);
    CHECK(weapons_count(WPN_AIM9) == n0 - 1 && migs_aim9_flying() == 1, "O should fire an AIM-9 (%d left, %d flying)", weapons_count(WPN_AIM9), migs_aim9_flying());
    run(0.6f);
    clear_toasts(); frame();
    snap("107_aim9_away");
    for (int i = 0; i < 60 * 20 && migs_kills() == 0 && migs_aim9_flying(); i++) frame();
    if (migs_kills() == 0 && weapons_count(WPN_AIM9) > 0 && migs_info(target, mp, NULL) > 0 && migs_info(target, mp, NULL) < 6) {
        printf("  the first AIM-9 missed (flares); firing the second at a MiG with no flares left\n");
        float s = sinf(hdg), c = cosf(hdg);
        migs_test_place(target, a->x + s * 2500, a->y + 150, a->z + c * 2500, hdg, 3);
        migs_test_flares(target, 0);
        for (int i = 0; i < 60 * 3 && migs_seeker() != 2; i++) { migs_info(target, mp, NULL); point_jet_at(mp[0], mp[1], mp[2], 150); frame(); }
        press(BTN_CIRCLE);
        for (int i = 0; i < 60 * 20 && migs_kills() == 0 && migs_aim9_flying(); i++) frame();
    }
    CHECK(migs_kills() == 1, "an AIM-9 should shoot the MiG down (kills %d)", migs_kills());
    /* follow the burning wreck down with the nose for a picture */
    for (int i = 0; i < 70 && migs_info(target, mp, NULL) == 6; i++) { point_jet_at(mp[0], mp[1], mp[2], 150); frame(); }
    clear_toasts(); frame();
    snap("108_mig_going_down");

    /* the gun: sit behind the other MiG and fire */
    int other = -1;
    for (int i = 0; i < MAX_MIGS; i++) if (i != target && migs_info(i, NULL, NULL) > 0 && migs_info(i, NULL, NULL) < 6) { other = i; break; }
    CHECK(other >= 0, "the second MiG is still up");
    if (other >= 0) {
        float s = sinf(hdg), c = cosf(hdg);
        migs_test_place(other, a->x + s * 420, a->y + 10, a->z + c * 420, hdg, 3);
        int kills0 = migs_kills();
        in.held |= BTN_CROSS;
        for (int i = 0; i < 60 * 4 && migs_kills() == kills0; i++) {
            float v[3];
            migs_info(other, mp, v);
            /* stay 420 m behind it, nose on it */
            float sp = sqrtf(v[0] * v[0] + v[2] * v[2]) + 1e-3f;
            a->x = mp[0] - v[0] / sp * 420; a->z = mp[2] - v[2] / sp * 420; a->y = mp[1] - 8;
            /* like a player: put the gun pipper on the MiG */
            double aim[3] = {mp[0], mp[1], mp[2]}, gp[3];
            for (int it = 0; it < 3; it++) {
                point_jet_at(aim[0], aim[1], aim[2], sp);
                weapons_gun_air_point(420, gp);
                for (int k = 0; k < 3; k++) aim[k] += mp[k] - gp[k];
            }
            point_jet_at(aim[0], aim[1], aim[2], sp);
            for (int k = 0; k < 3; k++) a->vel[k] = v[k];   /* flying along with it */
            if (i == 0) { weapons_gun_air_point(420, gp); printf("  gun pipper off the MiG by %.1f m\n", sqrt((gp[0]-mp[0])*(gp[0]-mp[0])+(gp[1]-mp[1])*(gp[1]-mp[1])+(gp[2]-mp[2])*(gp[2]-mp[2]))); }
            frame();
            if (i == 40) { clear_toasts(); snap("109_mig_gun_hits"); }
        }
        in.held &= ~BTN_CROSS;
        frame();
        CHECK(migs_kills() == kills0 + 1, "the gun should shoot the MiG down (kills %d)", migs_kills());
    }
    for (int i = 0; i < 60 * 30 && migs_active(); i++) frame();
    CHECK(!migs_active(), "the wrecks should hit the ground and be gone (%d)", migs_active());
    weapons_set_armed(0);
}

/* ---- damaged or half-written save files must never crash the game (bug sweep, v0.31) ---- */
static long file_get(const char *name, unsigned char *buf, long max)
{
    char p[300];
    snprintf(p, sizeof p, "%s%s", plat_data_dir(), name);
    FILE *f = fopen(p, "rb");
    if (!f) return -1;
    long n = (long)fread(buf, 1, max, f);
    fclose(f);
    return n;
}
static void file_put(const char *name, const unsigned char *buf, long n)
{
    char p[300];
    snprintf(p, sizeof p, "%s%s", plat_data_dir(), name);
    FILE *f = fopen(p, "wb");
    if (f) { if (n > 0) fwrite(buf, 1, n, f); fclose(f); }
}
static void file_gone(const char *name)
{
    char p[300];
    snprintf(p, sizeof p, "%s%s", plat_data_dir(), name);
    remove(p);
}

/* the two parked aircraft tests start new wars and save them; put the save files back afterwards,
 * so the next robot run (the GPU one runs right after this one on GitHub) starts from the same place */
static void two_aircraft_tests(const Airport *ap)
{
    static unsigned char sv[65536], cp[16384];
    long ns = file_get("save.bin", sv, sizeof sv), nc = file_get("campaign.bin", cp, sizeof cp);
    two_aircraft_test(ap);
    gull_f18_test();
    if (ns > 0) file_put("save.bin", sv, ns); else file_gone("save.bin");
    if (nc > 0) file_put("campaign.bin", cp, nc); else file_gone("campaign.bin");
}

static void save_files_test(void)
{
    static unsigned char camp[4096], bad[4096], save[65536], set[1024];
    /* a cell west or south of the map's middle has a negative number: its id must still be unique */
    CHECK(world_cell_id(-1, 5) != world_cell_id(1, 5) && world_cell_id(-3, -7) != world_cell_id(-3, 7), "cell ids should differ");

    game_save();
    settings_save();
    long nc = file_get("campaign.bin", camp, sizeof camp), ns = file_get("save.bin", save, sizeof save), nt = file_get("settings.bin", set, sizeof set);
    CHECK(nc > 100 && ns > 100 && nt > 8, "the three save files should be there (%ld %ld %ld)", nc, ns, nt);
    int day = CAMP.day;

    /* saving leaves no .tmp file behind */
    {
        unsigned char x[8];
        CHECK(file_get("save.bin.tmp", x, 8) < 0 && file_get("campaign.bin.tmp", x, 8) < 0, "a finished save should leave no .tmp file");
    }
    /* the Vita went off after the old save was taken away but before the new one was put in its place:
       the whole new one is still there as save.bin.tmp, and it loads */
    file_put("save.bin.tmp", save, ns);
    file_gone("save.bin");
    CHECK(game_load(), "a save left as save.bin.tmp should still load");
    file_put("save.bin", save, ns);
    file_gone("save.bin.tmp");
    /* a save cut short is no save (the title offers a new game), not a crash */
    file_put("save.bin", save, ns / 2);
    CHECK(!game_load(), "half a save should not load");
    /* a save with a jet the game doesn't have */
    {
        size_t at = offsetof(Aircraft, type) + 16;   /* magic, version, seed, then the jet (it starts 8-byte aligned) */
        unsigned char b[65536];
        memcpy(b, save, ns);
        int t = 77;
        memcpy(b + at, &t, sizeof t);
        file_put("save.bin", b, ns);
        CHECK(!game_load(), "a save with an unknown plane should not load");
        file_put("save.bin", save, ns);
    }

    /* campaign.bin with a mission type that doesn't exist: the offers are made again, the war goes on */
    memcpy(bad, camp, nc);
    {
        /* the file: head, day, axis, front, sorties/wins/losses, score, base cell, then the offers (type first) */
        size_t off = 8 + 4 + 4 + 4 + 12 + 4 + 8;
        int t = 1900671690;
        memcpy(bad + off, &t, sizeof t);
    }
    file_put("campaign.bin", bad, nc);
    campaign_load();
    CHECK(CAMP.day == day, "a damaged mission offer should keep the war (day %d, was %d)", CAMP.day, day);
    for (int i = 0; i < CAMP_OFFERS; i++) CHECK(CAMP.offer[i].type >= 0 && CAMP.offer[i].type < MIS_TYPES, "offer %d has type %d", i, CAMP.offer[i].type);
    G.back_mode = M_FLY; G.mode = M_BRIEF; G.cursor2 = 0;
    soft_draw = 1; run(0.1f); press(BTN_DOWN); press(BTN_DOWN); soft_draw = 0;
    G.mode = M_FLY;
    /* a front line that is not a number: a new war */
    memcpy(bad, camp, nc);
    {
        float nan = NAN;
        memcpy(bad + 8 + 4 + 4, &nan, 4);
        size_t sec = 8 + 4 + 4 + 4 + 12 + 4 + 8 + sizeof(Mission) * CAMP_OFFERS;
        for (int k = 0; k < CAMP_SECTORS; k++) memcpy(bad + sec + k * 4, &nan, 4);
    }
    file_put("campaign.bin", bad, nc);
    campaign_load();
    CHECK(CAMP.day == 1 && isfinite(CAMP.front_km), "a damaged front should start a new war (day %d, front %.1f)", CAMP.day, CAMP.front_km);
    file_put("campaign.bin", camp, nc);
    campaign_load();
    CHECK(CAMP.day == day, "the good campaign.bin should load again (day %d)", CAMP.day);

    /* settings out of range: back to normal, the settings screen draws */
    {
        unsigned char b[1024];
        memcpy(b, set, nt);
        for (long i = 4; i + 4 <= nt && i < 4 + (long)offsetof(Settings, btn_job); i += 4) { int v = 1000 + (int)i; memcpy(b + i, &v, 4); }
        file_put("settings.bin", b, nt);
        game_init();
        CHECK(G.set.view_dist >= 0 && G.set.view_dist <= 2 && G.set.hud >= 0 && G.set.hud <= 2 && G.set.sound_vol <= 10 && G.set.weather < WX_COUNT,
              "damaged settings should go back inside their ranges (%d %d %d %d)", G.set.view_dist, G.set.hud, G.set.sound_vol, G.set.weather);
        G.back_mode = M_TITLE; ui_settings_open(M_TITLE);
        soft_draw = 1;
        press(BTN_CROSS); for (int i = 0; i < 14; i++) press(BTN_DOWN);     /* every Graphics row */
        press(BTN_CIRCLE); press(BTN_DOWN); press(BTN_CROSS);
        for (int i = 0; i < 15; i++) press(BTN_DOWN);                        /* every Gameplay row */
        press(BTN_CIRCLE);
        soft_draw = 0;
        file_put("settings.bin", set, nt);
        game_init();
        G.set.start_in = 1;
        CHECK(game_load(), "the good save should load again");
    }
}

/* ---- training lessons: each one sets the jet up, shows its steps and moves on as they're done ---- */
static int find_pause(const char *what)
{
    G.cursor = 0;
    for (int i = 0; i < 18; i++) {
        if (strstr(ui_pause_label(G.cursor), what)) return 1;
        press(BTN_DOWN);
    }
    return 0;
}

/* the rooms: walk into the briefing room, the mess hall and the hangar; use what's inside */
static int toast_has(const char *what)
{
    for (int i = 0; i < MAX_TOASTS; i++) if (G.toast[i].t > 0 && strstr(G.toast[i].text, what)) return 1;
    return 0;
}

static int room_of(const Airport *ap, int kind, AirportBuilding *out)
{
    AirportBuilding b[16];
    int n = airport_buildings(ap, b, 16);
    for (int i = 0; i < n; i++) if (b[i].kind == kind) { *out = b[i]; return 1; }
    return 0;
}

static void walk_at(const Airport *ap, double along, double across, float face, float pitch)
{
    double x, z;
    airport_point(ap, along, across, &x, &z);
    G.mode = M_WALK;
    G.walk_x = x; G.walk_z = z; G.walk_y = scene_ground(x, z);
    G.walk_yaw = (float)ap->hdg + face; G.look_pitch = pitch;
    run(0.3f);
}

static int inside_room(const Airport *ap, const AirportBuilding *b)
{
    double al, ac;
    airport_local(ap, G.walk_x, G.walk_z, &al, &ac);
    return fabs(al - b->along) < b->len / 2 - 0.3 && fabs(ac - b->across) < b->wide / 2 - 0.3;
}

static void rooms_test(const Airport *ap)
{
    campaign_abort();
    crew_reset();
    G.set.weather = WX_CLEAR;
    G.env.mode = WX_CLEAR;
    G.env.time = env_day(&G.env) * 86400.0 + 13.0 * 3600.0;
    park_at(ap);
    for (int i = 0; i < MAX_TOASTS; i++) G.toast[i].t = 0;
    const float FWD = 1.5708f;   /* facing +across, away from the runway */
    AirportBuilding hq, mess, hangar;
    CHECK(room_of(ap, BB_HQ, &hq) && room_of(ap, BB_MESS, &mess) && room_of(ap, BB_HANGAR, &hangar), "the base has its ops building, mess hall and hangar");
    double x, z, al, ac;

    /* the briefing room, from the back by the door */
    walk_at(ap, hq.along + 0.3, hq.across - hq.wide / 2 + 1.2, FWD, -0.08f);
    snap("124_briefing_room");
    walk_at(ap, hq.along - 6, hq.across - 5, FWD + 1.1f, -0.2f);
    snap("125_map_table");
    rooms_spot(ap, 3, &x, &z);
    G.walk_x = x; G.walk_z = z; run(0.3f);
    CHECK(G.walk_target == WT_MAPTABLE, "at the map table X should open the world map (target %d, '%s')", G.walk_target, G.walk_prompt);
    press(BTN_CROSS);
    CHECK(G.mode == M_MAP, "X at the map table opens the map (mode %d)", G.mode);
    press(BTN_CIRCLE);
    CHECK(G.mode == M_WALK, "closing the map leaves you in the briefing room (mode %d)", G.mode);
    rooms_spot(ap, 5, &x, &z);
    G.walk_x = x; G.walk_z = z; run(0.3f);
    CHECK(G.walk_target == WT_RECORD, "at the duty desk X should read out your record (target %d)", G.walk_target);
    press(BTN_CROSS);
    CHECK(toast_has("Duty officer"), "the duty officer tells you your record");
    /* the benches are in the way, the aisle is not */
    walk_at(ap, hq.along + 3.6, hq.across - 6.5, FWD, 0);
    in.ly = -1; run(1.5f); in.ly = 0;
    airport_local(ap, G.walk_x, G.walk_z, &al, &ac);
    CHECK(ac < hq.across - 4.6 - 0.2, "a bench should stop you (%.1f, bench at %.1f)", ac - hq.across, -4.6);

    /* the mess hall: in through its door */
    walk_at(ap, mess.along, mess.across - mess.wide / 2 - 3, FWD, 0);
    in.ly = -1; run(2.0f); in.ly = 0;
    CHECK(inside_room(ap, &mess), "walking through the mess hall door takes you inside");
    walk_at(ap, mess.along - 1.2, mess.across - mess.wide / 2 + 1.0, FWD + 0.15f, -0.1f);
    snap("126_mess_hall");
    rooms_spot(ap, 1, &x, &z);
    G.walk_x = x; G.walk_z = z; run(0.3f);
    CHECK(G.walk_target == WT_MEAL, "at the counter X gets you a meal (target %d)", G.walk_target);
    press(BTN_CROSS);
    CHECK(toast_has("Cook:"), "the cook tells you what's for food");
    rooms_spot(ap, 4, &x, &z);
    G.walk_x = x; G.walk_z = z; run(0.3f);
    CHECK(G.walk_target == WT_NEWS, "at the news board X reads it (target %d)", G.walk_target);
    press(BTN_CROSS);
    CHECK(toast_has("News"), "the news board tells you how the war is going");

    /* the hangar: the spare jet inside, seen through the big door */
    walk_at(ap, hangar.along - 4, hangar.across - hangar.wide / 2 - 14, FWD, 0.05f);
    snap("127_hangar_door");
    walk_at(ap, hangar.along, hangar.across - hangar.wide / 2 - 3, FWD, 0);
    in.ly = -1; run(2.0f); in.ly = 0;
    CHECK(inside_room(ap, &hangar), "walking through the hangar door takes you inside");
    rooms_spot(ap, 2, &x, &z);
    G.walk_x = x; G.walk_z = z; run(0.3f);
    CHECK(G.walk_target == WT_CHIEF, "at the crew chief's desk X asks about your jet (target %d)", G.walk_target);
    press(BTN_CROSS);
    CHECK(toast_has("Crew chief"), "the crew chief tells you how your jet is");
    walk_at(ap, hangar.along + 14, hangar.across + 8, -FWD - 0.7f, -0.1f);
    snap("128_hangar_inside");
    /* the car fits through the hangar's door, but the walls still stop it */
    airport_point(ap, hangar.along, hangar.across - hangar.wide / 2 - 12, &x, &z);
    G.car_placed = 1; G.car_x = x; G.car_z = z; G.car_y = scene_ground(x, z);
    G.car_yaw = (float)ap->hdg + FWD - 0.0f; G.car_speed = 0;
    G.mode = M_DRIVE;
    in.held |= BTN_R; run(3); in.held &= ~BTN_R;
    for (int i = 0; i < 60 * 4 && G.car_speed > 0.3f; i++) frame();
    airport_local(ap, G.car_x, G.car_z, &al, &ac);
    CHECK(ac > hangar.across - hangar.wide / 2 + 2, "the car can drive into the hangar (%.1f, door at %.1f)", ac - hangar.across, -hangar.wide / 2);
    G.mode = M_WALK;
    airport_point(ap, hangar.along - 60, hangar.across - 40, &x, &z);
    G.car_x = x; G.car_z = z;

    /* at night the rooms keep their lamps on */
    G.env.time = env_day(&G.env) * 86400.0 + 22.5 * 3600.0;
    walk_at(ap, hq.along + 0.3, hq.across - hq.wide / 2 + 1.2, FWD, -0.08f);
    snap("129_briefing_night");
    G.env.time = env_day(&G.env) * 86400.0 + 13.0 * 3600.0;
    park_at(ap);
    G.mode = M_FLY;
    run(0.2f);
}

/* the ground crew: a fuel truck, two weapons loaders with a lift cart and the crew chief do the work
 * in front of you, one pylon at a time, and SKIP or taxiing away finishes it at once */
/* ---------------------------------------------------------------- the busier base (traffic.c) */

static int wait_state(int jet, int state, float max_secs)
{
    TrafficJet t;
    for (float s = 0; s < max_secs; s += 0.5f) {
        traffic_skip(0.5f);
        if (traffic_jet(jet, &t) && t.state == state) return 1;
        if (state == TJ_AWAY && !traffic_jet(jet, &t)) return 1;
    }
    return 0;
}

static void place_jet(const Airport *ap, double along, double across, float la)
{
    double x, z;
    airport_point(ap, along, across, &x, &z);
    ac_init(&G.ac, PLANE_A10, x, z, ap->hdg + la);
    G.ac.park_brake = 1; G.ac.throttle = 0;
}

/* a picture from someone standing at (along, across), looking la (airport frame) */
static void traffic_photo(const Airport *ap, double along, double across, float la, float pitch, const char *name)
{
    double x, z;
    airport_point(ap, along, across, &x, &z);
    int keep = G.mode;
    G.mode = M_WALK; G.walk_x = x; G.walk_z = z; G.walk_y = scene_ground(x, z); G.walk_yaw = ap->hdg + la; G.look_pitch = pitch;
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    for (int i = 0; i < MAX_TOASTS; i++) G.toast[i].t = 0;
    frame(); frame();
    snap(name);
    G.mode = keep;
}

/* ... looking at a point (along, across, height above the runway) */
static void traffic_photo_at(const Airport *ap, double wa, double wc, double ta, double tc, double th, const char *name)
{
    float la = atan2f((float)(tc - wc), (float)(ta - wa));
    float d = (float)hypot(ta - wa, tc - wc);
    traffic_photo(ap, wa, wc, la, atan2f((float)th - 1.7f, d) * 0.8f - 0.04f, name);
}

static void traffic_photo_jet(const Airport *ap, int jet, double off_along, double off_across, const char *name)
{
    TrafficJet t;
    if (!traffic_jet(jet, &t)) return;
    double al, ac;
    airport_local(ap, t.x, t.z, &al, &ac);
    traffic_photo_at(ap, al + off_along, ac + off_across, al, ac, t.y - ap->elev, name);
}

static void traffic_test(const Airport *ap)
{
    campaign_abort();
    G.set.traffic = 1;
    G.set.weather = WX_CLEAR;
    G.env.mode = WX_CLEAR;
    G.env.time = env_day(&G.env) * 86400.0 + 14.0 * 3600.0;
    G.mode = M_FLY; G.back_mode = M_FLY;
    CHECK(airport_has_base(ap), "the start airport is the main base");
    double A = -ap->len / 2;
    /* your jet off to the side of the runway, out of everyone's way */
    place_jet(ap, A + 300, -85, 0);
    traffic_reset();
    run(1.5f);
    Airport tb;
    CHECK(traffic_base(&tb) && tb.cell == ap->cell, "the traffic comes alive at the main base");
    CHECK(traffic_count_jets(-1) >= 3, "other jets are at the base (%d)", traffic_count_jets(-1));
    CHECK(traffic_count_jets(TJ_PARKED) >= 2, "some are parked on the apron (%d)", traffic_count_jets(TJ_PARKED));
    CHECK(traffic_count_trucks() == 5, "five trucks drive round the base (%d)", traffic_count_trucks());
    CHECK(traffic_count_people() >= 10, "people are about (%d)", traffic_count_people());
    double tx0[5], tz0[5]; float sp;
    for (int i = 0; i < 4; i++) traffic_truck(i, &tx0[i], &tz0[i], &sp);
    traffic_photo_at(ap, A + 168, 108, A + 215, 140, 0, "150_traffic_apron");
    traffic_skip(40);
    int moved = 0;
    for (int i = 0; i < 4; i++) {
        double x, z;
        if (traffic_truck(i, &x, &z, &sp) && hypot(x - tx0[i], z - tz0[i]) > 20) moved++;
    }
    CHECK(moved >= 3, "the trucks drive about (%d of 4 moved)", moved);

    /* an arrival: down the glide slope, onto the runway, off at a turn-off and back to its spot */
    int dir = traffic_runway_dir(ap);
    traffic_force(2, TJ_FINAL);
    TrafficJet t;
    CHECK(traffic_jet(2, &t) && t.state == TJ_FINAL && t.dist_td > 8000, "jet 3 starts a long final (%.0f m out)", t.dist_td);
    CHECK(traffic_runway_user() == 2, "it has the runway");
    traffic_skip(80);
    CHECK(traffic_jet(2, &t) && t.state == TJ_FINAL && t.dist_td < 4000, "it comes down the approach (%.0f m to go)", t.dist_td);
    double tal, tac;
    airport_local(ap, t.x, t.z, &tal, &tac);
    float glide = (float)(t.y - ap->elev - PLANES[PLANE_A10].gear_h) / t.dist_td;
    CHECK(glide > 0.045f && glide < 0.06f && fabs(tac) < 1, "on a 3 degree glide slope down the middle (%.3f, %.1f m off)", glide, tac);
    /* look at it from your jet, near the end it comes in over */
    for (int k = 0; k < 400 && traffic_jet(2, &t) && t.state == TJ_FINAL && t.dist_td > 420; k++) traffic_skip(0.25f);
    printf("  arrival %.0f m from touchdown, %.0f m up\n", t.dist_td, t.y - ap->elev);
    traffic_photo_jet(ap, 2, dir * 45, -42, "151_traffic_final");
    CHECK(wait_state(2, TJ_ROLLOUT, 60), "it lands");
    int got_in = wait_state(2, TJ_TAXI_IN, 60);
    CHECK(got_in, "it turns off the runway");
    traffic_skip(15);
    traffic_jet(2, &t);
    airport_local(ap, t.x, t.z, &tal, &tac);
    CHECK(tac > ap->width / 2 - 2, "it turns off to the apron side (%.0f m across)", tac);
    CHECK(wait_state(2, TJ_PARKED, 400), "it taxis back to its spot and parks");
    traffic_jet(2, &t);
    airport_local(ap, t.x, t.z, &tal, &tac);
    CHECK(fabs(tac - 140) < 2 && tal > A + 150 && tal < A + 420, "parked in the row on the apron (%.0f, %.0f)", tal, tac);
    CHECK(traffic_runway_user() < 0, "the runway is free again");

    /* a departure: pushed back by the tug, taxis out, waits, rolls and climbs away */
    place_jet(ap, A + 300, -85, 0);
    traffic_force(0, TJ_PUSH);
    traffic_skip(14);
    traffic_photo_jet(ap, 0, 16, 30, "152a_traffic_pushback");
    CHECK(wait_state(0, TJ_TAXI_OUT, 120), "the tug pushes jet 1 back and it taxis out");
    traffic_skip(8);
    traffic_photo_jet(ap, 0, 18, -30, "152_traffic_taxi");
    CHECK(wait_state(0, TJ_ROLL, 300), "it lines up and rolls");
    traffic_jet(0, &t);
    airport_local(ap, t.x, t.z, &tal, &tac);
    CHECK(fabs(tac) < 4, "it rolls down the middle of the runway (%.1f m off)", tac);
    CHECK(dir > 0 ? tal < A + 260 : tal > -A - 260, "from the end the wind wants (%.0f m along, direction %d)", tal, dir);
    traffic_skip(12);
    traffic_jet(0, &t);
    airport_local(ap, t.x, t.z, &tal, &tac);
    traffic_photo_jet(ap, 0, dir * 32, -34, "153_traffic_roll");
    CHECK(wait_state(0, TJ_CLIMB, 60), "it takes off");
    traffic_skip(20);
    CHECK(traffic_jet(0, &t) && t.y > ap->elev + 80, "and climbs away (%.0f m up)", t.y - ap->elev);
    CHECK(wait_state(0, TJ_AWAY, 300), "it flies off out of sight");

    /* you on the runway: a departure waits at the hold line, an arrival goes around */
    place_jet(ap, 0, 0, 0);
    traffic_force(1, TJ_PUSH);
    printf("  you on the runway: on ground %d, y %.1f over %.1f, speed %.1f\n", G.ac.on_ground, G.ac.y, ap->elev, G.ac.gs);
    CHECK(wait_state(1, TJ_HOLD, 300), "with you on the runway, the next jet waits at the hold line");
    traffic_skip(60);
    CHECK(traffic_jet(1, &t) && t.state == TJ_HOLD, "and keeps waiting");
    place_jet(ap, A + 300, -85, 0);
    CHECK(wait_state(1, TJ_ROLL, 60), "once you leave the runway it goes");
    CHECK(wait_state(1, TJ_AWAY, 400), "and flies off");
    place_jet(ap, 0, 0, 0);
    traffic_force(3, TJ_FINAL);
    int around = 0, landed = 0;
    for (float s = 0; s < 220; s += 0.5f) {
        traffic_skip(0.5f);
        if (!traffic_jet(3, &t)) break;
        if (t.state == TJ_ROLLOUT) landed = 1;
        if (t.state == TJ_CLIMB && t.go_around) around = 1;
        if (around) break;
    }
    CHECK(around && !landed, "an arrival goes around when you are on the runway");
    /* the tower can keep the runway for you too */
    place_jet(ap, A + 300, -85, 0);
    wait_state(3, TJ_AWAY, 400);
    traffic_give_way(400);
    CHECK(traffic_giving_way() > 0, "the tower keeps the runway for you");
    traffic_force(4, TJ_FINAL);
    around = landed = 0;
    for (float s = 0; s < 220; s += 0.5f) {
        traffic_skip(0.5f);
        if (!traffic_jet(4, &t)) break;
        if (t.state == TJ_ROLLOUT) landed = 1;
        if (t.state == TJ_CLIMB && t.go_around) { around = 1; break; }
    }
    CHECK(around && !landed, "an arrival goes around while the tower keeps the runway for you");
    traffic_give_way(0);

    /* at night: lights on the moving ones */
    G.env.time = env_day(&G.env) * 86400.0 + 22.0 * 3600.0;
    place_jet(ap, A + 300, -85, 0);
    traffic_force(0, TJ_PUSH);
    wait_state(0, TJ_TAXI_OUT, 120);
    traffic_skip(8);
    traffic_photo_jet(ap, 0, 18, -30, "154_traffic_night");
    G.env.time = env_day(&G.env) * 86400.0 + 14.0 * 3600.0;

    /* a long run of the whole base: nothing stuck, jets always somewhere sensible */
    traffic_reset();
    run(1.2f);
    int seen[TJ_TAXI_IN + 1] = {0};
    int stuck = 0;
    double last_x[TRAFFIC_JETS] = {0}, last_z[TRAFFIC_JETS] = {0};
    int still[TRAFFIC_JETS] = {0};
    for (int k = 0; k < 2400; k++) {
        traffic_skip(1.0f);
        for (int i = 0; i < TRAFFIC_JETS; i++) {
            if (!traffic_jet(i, &t)) { seen[TJ_AWAY]++; still[i] = 0; continue; }
            seen[t.state]++;
            int moving = t.state == TJ_TAXI_OUT || t.state == TJ_TAXI_IN || t.state == TJ_PUSH;
            if (moving && hypot(t.x - last_x[i], t.z - last_z[i]) < 0.05) still[i]++;
            else still[i] = 0;
            if (still[i] > 60) stuck = 1;
            last_x[i] = t.x; last_z[i] = t.z;
        }
    }
    CHECK(!stuck, "no jet gets stuck taxiing in 40 minutes of base traffic");
    CHECK(seen[TJ_ROLL] && seen[TJ_FINAL] && seen[TJ_TAXI_IN] && seen[TJ_PUSH], "40 minutes see take-offs, landings and taxiing (%d %d %d %d)",
          seen[TJ_ROLL], seen[TJ_FINAL], seen[TJ_TAXI_IN], seen[TJ_PUSH]);
    printf("  base traffic: %d jet-seconds rolling, %d on final, %d taxiing in\n", seen[TJ_ROLL], seen[TJ_FINAL], seen[TJ_TAXI_IN]);

    /* walking round the base square: people come and go */
    {
        double sq[4], x, z;
        airport_base_square(ap, sq);
        airport_point(ap, (sq[0] + sq[1]) / 2, sq[2] + 70, &x, &z);
        G.mode = M_WALK; G.walk_x = x; G.walk_z = z; G.walk_y = scene_ground(x, z);
        G.walk_yaw = ap->hdg - 1.5708f + 0.35f; G.look_pitch = -0.05f;
        G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
        run(0.3f);
        snap("155_traffic_base_square");
        G.mode = M_FLY;
    }

    /* Settings > Base traffic Off: all gone */
    G.set.traffic = 0;
    run(0.2f);
    CHECK(!traffic_base(NULL) && traffic_count_jets(-1) == 0 && traffic_count_people() == 0, "Base traffic Off clears the base");
    G.set.traffic = 1;
    /* far from the base: nothing runs */
    {
        double x, z;
        airport_point(ap, 30000, 0, &x, &z);
        G.mode = M_WALK; G.walk_x = x; G.walk_z = z; G.walk_y = scene_ground(x, z);
        run(1.2f);
        G.mode = M_FLY;
    }
    CHECK(!traffic_base(NULL), "the traffic stops when you are far from the base");
    park_at(ap);
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
}

static void crew_cam(float yaw, float pitch, float dist)
{
    G.cam = CAM_ORBIT; G.cam_shown = CAM_ORBIT;
    G.orbit_yaw = G.ac.heading + yaw; G.orbit_pitch = pitch; G.orbit_dist = dist;
}

static void crew_test(const Airport *ap)
{
    Aircraft *a = &G.ac;
    campaign_abort();
    crew_reset();
    G.set.crew = 1;
    G.set.weather = WX_CLEAR;
    G.env.mode = WX_CLEAR;
    G.env.time = env_day(&G.env) * 86400.0 + 13.0 * 3600.0;
    park_at(ap);
    G.mode = M_FLY; G.back_mode = M_FLY;
    run(0.3f);
    CHECK(crew_can_work(), "the crew can work on an A-10 parked at the base");

    /* the jet comes back hurt, light on fuel and with an odd load */
    unsigned char want[AC_STATIONS];
    memcpy(want, A10_DEFAULT_LOADOUT, sizeof want);
    want[2] = STORE_MK82; want[3] = STORE_FUEL; want[7] = STORE_FUEL;
    a->stores[0] = STORE_NONE; a->stores[1] = STORE_NONE;
    a->eng_broken[1] = 1;
    CHECK(crew_jet_hurt(), "a broken engine is work for the crew chief");
    press(BTN_START); run(0.1f);
    CHECK(find_pause("Fix the jet"), "the pause menu offers to fix the jet when it is hurt");
    G.mode = M_FLY;
    a->fuel = ac_fuel_max(a) * 0.3f;
    int changes = 0;
    for (int s = 0; s < AC_STATIONS; s++) changes += a->stores[s] != want[s];
    CHECK(crew_start(CREW_ARM | CREW_FUEL | CREW_FIX, want, 99999.0f), "the crew come out for all three jobs");
    CHECK(crew_jobs() == (CREW_ARM | CREW_FUEL | CREW_FIX) && crew_busy(), "they have all three jobs (%d)", crew_jobs());
    CHECK(a->stores[3] == STORE_GBU12 && a->stores[0] == STORE_NONE, "nothing changes on the jet before they get there");
    double tx0, tz0, cx0, cz0, tx, tz, cx, cz;
    crew_debug(&tx0, &tz0, &cx0, &cz0);
    run(7.0f);
    crew_debug(&tx, &tz, &cx, &cz);
    double td0 = hypot(tx0 - a->x, tz0 - a->z), td = hypot(tx - a->x, tz - a->z), cd = hypot(cx - a->x, cz - a->z);
    CHECK(td < td0 - 15 && td < 16, "the fuel truck drives up beside the jet (%.0f m, was %.0f m)", td, td0);
    CHECK(cd < hypot(cx0 - a->x, cz0 - a->z) - 8, "the weapons cart drives toward the first pylon (%.0f m)", cd);
    crew_cam(0.9f, 0.32f, 30);
    for (int i = 0; i < MAX_TOASTS; i++) G.toast[i].t = 0;
    run(0.05f);
    snap("121_crew_arrive");

    /* the fuel flows, and a store rides up on the lift */
    float f0 = a->fuel;
    int lifted = 0, swapped = 0;
    float max_fuel_seen = 0;
    for (int i = 0; i < 60 * 90 && crew_busy(); i++) {
        frame();
        if (a->fuel > max_fuel_seen) max_fuel_seen = a->fuel;
        if (!lifted && crew_lift() > 0.75f) {
            lifted = 1;
            crew_cam(-1.1f, 0.18f, 16);
            for (int k = 0; k < MAX_TOASTS; k++) G.toast[k].t = 0;
            frame();
            snap("122_crew_loading");
            G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
            frame(); frame();
            snap("123_crew_panel");
        }
        if (a->stores[3] == STORE_FUEL) swapped = 1;
    }
    CHECK(lifted, "the loaders raise a store on the lift");
    CHECK(swapped, "the old bomb comes off and a fuel tank goes on station 4");
    CHECK(!crew_busy(), "the crew finish everything inside 100 seconds (jobs %d)", crew_jobs());
    CHECK(max_fuel_seen > f0 + 500, "fuel flows from the truck (%.0f to %.0f kg)", f0, max_fuel_seen);
    CHECK(!memcmp(a->stores, want, sizeof want), "every pylon ends up with what was asked for");
    CHECK(fabsf(a->fuel - ac_fuel_max(a)) < 20, "the tanks end up full, the new drop tanks too (%.0f of %.0f kg)", a->fuel, ac_fuel_max(a));
    CHECK(!a->eng_broken[1] && !crew_jet_hurt(), "the crew chief fixed the engine");
    CHECK(weapons_gun_rounds() > 1000 && weapons_count(WPN_MK82) == 3, "the gun is full and the bombs count (%d rounds, %d Mk-82)",
          weapons_gun_rounds(), weapons_count(WPN_MK82));
    (void)changes;
    run(20.0f);
    crew_debug(&tx, &tz, &cx, &cz);
    CHECK(hypot(tx - a->x, tz - a->z) > 30, "the truck drives away when they're done (%.0f m)", hypot(tx - a->x, tz - a->z));

    /* the loadout screen hands the work to the loaders */
    a->stores[4] = STORE_NONE;
    press(BTN_START); run(0.1f);
    CHECK(find_pause("Load weapons"), "the pause menu has Load weapons");
    press(BTN_CROSS);
    CHECK(G.mode == M_LOADOUT, "Load weapons opens the loadout (mode %d)", G.mode);
    press(BTN_START);
    CHECK(G.mode == M_FLY && (crew_jobs() & CREW_ARM), "closing the loadout sends the loaders out (mode %d jobs %d)", G.mode, crew_jobs());
    run(0.1f);
    /* SKIP on the panel: done at once */
    tap(SCREEN_W - 500 + 390 - 37 - 4, SCREEN_H - 50 - 50 + 15);
    CHECK(!crew_busy(), "SKIP on the ground crew panel finishes the work (jobs %d)", crew_jobs());

    /* the fuel truck from the pause menu, then the jet rolls away: they hurry and finish */
    a->fuel = ac_fuel_max(a) * 0.4f;
    game_refuel(1.0f);
    CHECK(crew_jobs() == CREW_FUEL, "Refuel sends the fuel truck (jobs %d)", crew_jobs());
    run(2.0f);
    a->x += 12;
    run(0.2f);
    CHECK(!crew_busy() && fabsf(a->fuel - ac_fuel_max(a)) < 1, "moving the jet finishes the fueling at once (%.0f kg)", a->fuel);

    /* with the crew turned off in Settings, it's done at once like before */
    G.set.crew = 0;
    run(25.0f);
    a->fuel = ac_fuel_max(a) * 0.4f;
    game_refuel(1.0f);
    CHECK(!crew_busy() && fabsf(a->fuel - ac_fuel_max(a)) < 1, "with the crew off, refuelling is instant");
    G.set.crew = 1;
    a->eng_broken[0] = 1;
    a->on_ground = 0;
    press(BTN_START); run(0.1f);
    CHECK(!find_pause("Fix the jet"), "no fixing in the air");
    G.mode = M_FLY;
    a->on_ground = 1;
    G.set.crew = 0;
    crew_reset();
    weapons_repair();
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
}

/* the radio menu: who it calls, what makes sense when, and the answers */
static void radio_tap_row(int r) { float x, y; if (radio_row_pos(r, &x, &y)) tap(x, y); }
static int radio_said(const char *who, const char *text)
{
    for (int i = 0; i < 2; i++)
        if (CAMP.radio[i].t > 0 && strstr(CAMP.radio[i].who, who) && strstr(CAMP.radio[i].text, text)) return 1;
    return 0;
}

static void radio_test(const Airport *ap)
{
    Aircraft *a = &G.ac;
    printf("radio menu\n");
    game_place_at_base(1);
    clear_toasts();
    for (int i = 0; i < CAMP_RADIO; i++) CAMP.radio[i].t = 0;
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    look(0, 0);
    run(0.3f);
    /* the round button in the corner opens its rings; RADIO there opens the list of who to call */
    { float hx, hy; ui_hub_pos(&hx, &hy); tap(hx, hy); }
    CHECK(ui_ring_open(), "the corner button opens the menu's rings");
    snap("114_thumb_menu");
    tap_hud_id(HB_RADIO);
    CHECK(!ui_ring_open(), "picking RADIO closes the rings");
    CHECK(radio_open() && radio_page() == -1, "RADIO opens the list of stations (open %d page %d)", radio_open(), radio_page());
    CHECK(radio_station_ok(RS_TOWER) && radio_station_ok(RS_AWACS), "the tower and Magic answer at the base");
    CHECK(!radio_station_ok(RS_WING) && !radio_station_ok(RS_MISSION), "no wingman and no mission at the base");
    CHECK(strstr(radio_station_name(RS_TOWER), "Tower") != NULL, "the tower has a name (%s)", radio_station_name(RS_TOWER));
    snap("115_radio_menu");
    /* the ATIS: a recorded airfield information message, played straight away as a radio call */
    CHECK(radio_station_ok(RS_ATIS) && radio_calls(RS_ATIS) == 2 && !strcmp(radio_call_name(RS_ATIS, 0), "Request ATIS")
          && !strcmp(radio_call_name(RS_ATIS, 1), "Runway in use"),
          "the ATIS station is there with the ATIS and runway calls (%s, %d)", radio_station_name(RS_ATIS), radio_calls(RS_ATIS));
    radio_tap_row(RS_ATIS);
    CHECK(radio_page() == RS_ATIS, "picking the ATIS shows its call (page %d)", radio_page());
    snap("115a_radio_atis");
    { float hx, hy; ui_hub_pos(&hx, &hy); tap(hx, hy); }
    CHECK(radio_open() && radio_page() == -1, "the corner button goes back from the ATIS (%d)", radio_page());
    /* (the ATIS call itself is tried later, when the flight is back in the air; here the menu stays open) */
    radio_tap_row(RS_WING);
    CHECK(radio_page() == -1, "the wingman can't be picked without a wingman");
    radio_tap_row(RS_TOWER);
    CHECK(radio_page() == RS_TOWER, "picking the tower shows its calls (page %d)", radio_page());
    snap("115b_radio_tower");
    { float hx, hy; ui_hub_pos(&hx, &hy); tap(hx, hy); }
    CHECK(radio_open() && radio_page() == -1, "the corner button goes back to the stations (page %d)", radio_page());
    radio_tap_row(RS_TOWER);
    CHECK(radio_call_ok(RS_TOWER, 0, NULL), "start-up can be asked for with the engines off");
    CHECK(!radio_call_ok(RS_TOWER, 2, NULL) && !radio_call_ok(RS_TOWER, 3, NULL), "take-off and landing calls wait");
    /* ask for start-up: your call at once, the tower's answer a moment later */
    radio_tap_row(0);
    CHECK(!radio_open(), "making a call closes the menu");
    CHECK(radio_said("Warthog 1", "start-up"), "your start-up call goes out (%s: %s)", CAMP.radio[0].who, CAMP.radio[0].text);
    CHECK(radio_waiting() == 1, "the tower's answer is on its way");
    run(2.5f);
    CHECK(radio_said("Tower", "start-up approved"), "the tower approves the start-up (%s: %s)", CAMP.radio[0].who, CAMP.radio[0].text);
    snap("116_radio_answer");
    /* a tap outside the menu closes it */
    tap_hud_id(HB_RADIO);
    CHECK(radio_open(), "RADIO opens the menu again");
    tap(300, 300);
    CHECK(!radio_open(), "a tap anywhere else closes it");

    /* with the engines running: taxi and take-off */
    for (int e = 0; e < 2; e++) { a->eng_state[e] = SYS_RUN; a->eng_n[e] = 0.6f; a->pump[e] = 1; a->thr_cut[e] = 0; }
    a->engine_on = 1;
    CHECK(!radio_call_ok(RS_TOWER, 1, NULL), "no taxi call while sitting on the runway");
    CHECK(radio_send(RS_TOWER, 2), "ready for take-off on the runway");
    run(2.5f);
    CHECK(radio_said("Tower", "cleared for take-off"), "on the runway the tower clears you (%s)", CAMP.radio[0].text);
    {   /* over to the apron */
        double px, pz;
        airport_point(ap, 0, ap->width * 0.5 + 90, &px, &pz);
        a->x = px; a->z = pz;
        run(0.1f);
    }
    CHECK(radio_send(RS_TOWER, 1), "taxi can be asked for once an engine runs");
    run(2.5f);
    CHECK(radio_said("Tower", "taxi to runway"), "the tower names the runway (%s)", CAMP.radio[0].text);
    CHECK(radio_send(RS_TOWER, 2), "ready for take-off");
    run(2.5f);
    CHECK(radio_said("Tower", "line up on runway"), "away from the runway the tower says line up (%s)", CAMP.radio[0].text);
    CHECK(!radio_call_ok(RS_TOWER, 4, NULL), "no emergency on the ground");

    /* in the air: landing, Magic's picture and the way home */
    double x, z;
    airport_point(ap, -14000, 3000, &x, &z);
    fly_at(x, z, 1500, ap->x, ap->z, 140);
    G.mode = M_FLY;
    migs_reset();
    run(0.2f);
    CHECK(!a->on_ground && radio_call_ok(RS_TOWER, 3, NULL), "inbound for landing in the air");
    CHECK(!radio_call_ok(RS_TOWER, 0, NULL), "no start-up call in the air");
    radio_send(RS_TOWER, 3);
    run(2.5f);
    CHECK(radio_said("Tower", "of the field") && radio_said("Tower", "Runway"), "the tower says where you are and the runway (%s)", CAMP.radio[0].text);
    radio_send(RS_AWACS, 0);
    run(2.5f);
    CHECK(radio_said("Magic", "picture clean"), "Magic: no MiGs, picture clean (%s)", CAMP.radio[0].text);
    {
        float h = world_bearing(a->x, a->z, ap->x, ap->z);
        migs_test_place(0, a->x + sinf(h) * 20000, 3600, a->z + cosf(h) * 20000, h + 3.14159f, 1);
    }
    radio_send(RS_AWACS, 0);
    run(2.5f);
    CHECK(radio_said("Magic", "one bandit") && radio_said("Magic", "closing"), "Magic calls the MiG coming at you (%s)", CAMP.radio[0].text);
    CHECK(radio_said("Magic", "angels 12"), "and its height in thousands of feet (%s)", CAMP.radio[0].text);
    migs_reset();
    radio_send(RS_AWACS, 1);
    run(2.5f);
    CHECK(radio_said("Magic", "Fort Talon") && radio_said("Magic", "bearing"), "Magic gives the way home (%s)", CAMP.radio[0].text);
    CHECK(!radio_call_ok(RS_AWACS, 2, NULL), "no target vector without a mission");
    /* hit: the emergency call */
    a->eng_broken[1] = 1;
    CHECK(radio_call_ok(RS_TOWER, 4, NULL), "a broken engine lets you declare an emergency");
    radio_send(RS_TOWER, 4);
    run(2.5f);
    CHECK(radio_said("Tower", "mayday"), "the tower answers the mayday (%s)", CAMP.radio[0].text);
    a->eng_broken[1] = 0;
    /* the ATIS: its recording plays straight away as a radio message, with no chatter loop under it */
    {
        int c0 = audio_clip_count("rv_atis_weather_clear") + audio_clip_count("rv_atis_weather_rain") + audio_clip_count("rv_atis_weather_fog");
        CHECK(radio_send(RS_ATIS, 0), "the ATIS call goes out");
        run(0.3f);
        CHECK(radio_said("Warthog 1", "request ATIS"), "in the air your ATIS call goes out (%s: %s)", CAMP.radio[0].who, CAMP.radio[0].text);
        int c1 = audio_clip_count("rv_atis_weather_clear") + audio_clip_count("rv_atis_weather_rain") + audio_clip_count("rv_atis_weather_fog");
        CHECK(c1 > c0 && campaign_radio_spoken(0), "the ATIS recording plays on the radio without the chatter loop (clips %d, spoken %d)", c1 - c0, campaign_radio_spoken(0));
        listen("radio_atis", 1.0f);
        run(12.0f);
        /* the runway call plays the runway information clip */
        int r0 = audio_clip_count("rv_atis_runway");
        CHECK(radio_send(RS_ATIS, 1), "the ATIS runway call goes out");
        run(0.3f);
        CHECK(radio_said("Warthog 1", "runway in use"), "your runway call goes out (%s: %s)", CAMP.radio[0].who, CAMP.radio[0].text);
        CHECK(audio_clip_count("rv_atis_runway") == r0 + 1 && campaign_radio_spoken(0),
              "the runway recording plays on the radio without the chatter loop (clips %d, spoken %d)", audio_clip_count("rv_atis_runway") - r0, campaign_radio_spoken(0));
        run(12.0f);
    }

    /* on a mission: the JTAC repeats its last call */
    campaign_set_offer(0, MIS_CAS);
    campaign_pick(0);
    campaign_start();
    G.mode = M_FLY;
    run(0.5f);
    CHECK(radio_station_ok(RS_MISSION) && radio_call_ok(RS_AWACS, 2, NULL), "on a mission the mission station and the target vector open up");
    CHECK(radio_call_ok(RS_MISSION, 0, NULL), "the JTAC has something to say again (%s)", radio_station_name(RS_MISSION));
    tap_hud_id(HB_RADIO);
    radio_tap_row(RS_MISSION);
    snap("117_radio_mission");
    radio_tap_row(0);
    run(2.5f);
    CHECK(radio_said("Hammer", "I say again"), "the JTAC says it again (%s: %s)", CAMP.radio[0].who, CAMP.radio[0].text);
    radio_send(RS_AWACS, 2);
    run(2.5f);
    CHECK(radio_said("Magic", "target area grid"), "Magic gives the way to the target (%s)", CAMP.radio[0].text);
    campaign_abort();
    /* crashed: the menu can't open */
    tap_hud_id(HB_RADIO);
    CHECK(radio_open(), "the menu opens in flight");
    a->crashed = CRASH_DEAD;
    run(0.1f);
    CHECK(!radio_open(), "a crash closes the radio menu");
    new_jet();
    run(0.5f);
    CHECK(!radio_open() && radio_waiting() == 0, "a new jet starts with the radio menu closed");
}

/* missions at dawn, dusk and night, in rain and fog */
static int brief_has(int offer, const char *what)
{
    char lines[8][96];
    int n = campaign_brief(&CAMP.offer[offer], lines, 8);
    for (int i = 0; i < n; i++) if (strstr(lines[i], what)) return 1;
    return 0;
}

static double hour_now(void)
{
    double d = floor(G.env.time / 86400.0);
    return (G.env.time - d * 86400.0) / 3600.0;
}

/* does an AA gun put there shoot at the jet within three seconds? */
static int aa_fires(double gx, double gz)
{
    weapons_clear_group(1);
    weapons_add_target_ex(TGT_AAA, gx, gz, 0, 0, 1);
    const Target *t;
    int n = weapons_targets(&t);
    Target *g = (Target *)&t[n - 1];
    g->cool = 0;
    int fired = 0;
    for (int i = 0; i < 30 && !fired; i++) { run(0.1f); fired = g->burst > 0; }
    weapons_clear_group(1);
    return fired;
}

/* rain: drops on the canopy glass in the cockpit, falling streaks in the world outside */
static void rain_test(const Airport *ap)
{
    Aircraft *a = &G.ac;
    campaign_abort();
    G.set.weather = WX_RAIN;
    G.set.rain_fx = 1;
    G.env.time = env_day(&G.env) * 86400.0 + 13.0 * 3600.0;
    park_at(ap);
    G.mode = M_FLY;
    a->canopy_open = 0; a->canopy = 0;
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    G.look_yaw = 0; G.look_pitch = 0.12f;
    run(8.0f);
    CHECK(env_rain(&G.env, a->x, a->z) > 0.3f, "it rains with Settings > Weather on Always rain (%.2f)", env_rain(&G.env, a->x, a->z));
    for (int i = 0; i < MAX_TOASTS; i++) G.toast[i].t = 0;
    run(0.05f);
    snap("140_rain_parked_cockpit");
    int parked_drops = rain_glass_drops();
    float parked_speed = rain_glass_speed();
    printf("    parked: %d drops on the glass, %d streaks outside, speed %.3f\n", parked_drops, rain_world_drawn(), parked_speed);
    CHECK(parked_drops > 20, "rain drops sit on the canopy glass when parked in the rain (%d)", parked_drops);
    CHECK(rain_world_drawn() > 0, "rain falls outside the cockpit (%d streaks)", rain_world_drawn());
    G.look_yaw = 1.2f; G.look_pitch = 0.25f;
    run(0.5f);
    snap("141_rain_parked_canopy_side");
    G.look_yaw = 0; G.look_pitch = 0.05f;
    double x, z;
    airport_point(ap, 0, 0, &x, &z);
    fly_at(x + 1500, z + 1500, 300, x + 30000, z + 9000, 130);
    run(1.5f);
    for (int i = 0; i < MAX_TOASTS; i++) G.toast[i].t = 0;
    run(0.05f);
    snap("142_rain_flying_cockpit");
    printf("    flying: %d drops on the glass, %d streaks outside, speed %.3f\n", rain_glass_drops(), rain_world_drawn(), rain_glass_speed());
    CHECK(rain_glass_drops() > 20, "rain drops stay on the glass in flight (%d)", rain_glass_drops());
    CHECK(rain_glass_speed() > parked_speed + 0.2f, "the airflow pushes drops across the glass faster in flight (%.3f vs %.3f parked)", rain_glass_speed(), parked_speed);
    G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
    run(1.0f);
    snap("143_rain_chase");
    CHECK(rain_world_drawn() > 10, "rain streaks fall in the world in the outside view (%d)", rain_world_drawn());
    /* Settings > Rain off: nothing on the glass, nothing in the world */
    G.set.rain_fx = 0;
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    run(0.5f);
    soft_draw = 1; frame(); soft_draw = 0;
    CHECK(rain_glass_drops() == 0 && rain_world_drawn() == 0, "Settings > Rain Off draws no rain (%d drops, %d streaks)", rain_glass_drops(), rain_world_drawn());
    G.set.rain_fx = 1;
    /* clear sky: drops dry off */
    G.set.weather = WX_CLEAR;
    run(25.0f);
    soft_draw = 1; frame(); soft_draw = 0;
    CHECK(rain_glass_drops() < 5 && rain_world_drawn() == 0, "drops run off and stop when the rain stops (%d drops, %d streaks)", rain_glass_drops(), rain_world_drawn());
    G.set.weather = WX_DYNAMIC;
    G.look_yaw = 0; G.look_pitch = 0;
}

static void weather_test(const Airport *ap)
{
    Aircraft *a = &G.ac;
    campaign_abort();
    G.set.weather = WX_DYNAMIC;
    G.env.time = env_day(&G.env) * 86400.0 + 14.0 * 3600.0;
    park_at(ap);
    G.mode = M_FLY;
    run(0.2f);
    /* a fresh war: the first mission is in daylight and clear skies */
    campaign_new();
    CHECK(CAMP.offer_when[0] == WHEN_DAY && CAMP.offer_sky[0] == SKY_CLEAR, "the first mission of the war is in daylight, clear (%d %d)",
          CAMP.offer_when[0], CAMP.offer_sky[0]);
    CHECK(!strcmp(campaign_when_name(WHEN_DUSK), "Dusk") && !strcmp(campaign_sky_name(SKY_FOG), "Fog"), "conditions have names");
    /* the briefing shows them, with a tip */
    campaign_set_offer(0, MIS_CAS);
    campaign_set_offer(1, MIS_CONVOY);
    campaign_set_offer(2, MIS_STRIKE);
    campaign_set_conditions(0, WHEN_DUSK, SKY_RAIN);
    campaign_set_conditions(1, WHEN_DAWN, SKY_FOG);
    campaign_set_conditions(2, WHEN_NIGHT, SKY_CLEAR);
    CHECK(brief_has(0, "Rain:") && brief_has(1, "Fog:") && brief_has(2, "Night:"), "each briefing has a tip for its weather");
    CHECK(brief_has(0, "Suggested loadout"), "the loadout line still fits under the tip");
    G.back_mode = M_FLY; G.mode = M_BRIEF; G.cursor2 = 0;
    for (int i = 0; i < MAX_TOASTS; i++) G.toast[i].t = 0;
    run(0.2f);
    snap("118_brief_weather");
    G.mode = M_FLY;

    /* dusk and rain: the clock jumps to the evening and it rains */
    double day0 = floor(G.env.time / 86400.0);
    campaign_pick(0);
    campaign_start();
    run(0.2f);
    CHECK(G.env.mode == WX_RAIN && env_rain(&G.env, a->x, a->z) > 0.3f, "a rain mission rains (mode %d rain %.2f)", G.env.mode, env_rain(&G.env, a->x, a->z));
    CHECK(fabs(hour_now() - 18.4) < 0.1 && floor(G.env.time / 86400.0) == day0, "a dusk mission takes off at dusk the same day (%.2f h)", hour_now());
    {
        double x, z;
        airport_point(ap, 0, 0, &x, &z);
        fly_at(x + 1500, z + 1500, 350, x + 30000, z + 9000, 150);
        for (int i = 0; i < 8 && G.cam_shown != CAM_CHASE; i++) { tap_hud(0); run(0.1f); }
        run(1.0f);
        for (int i = 0; i < MAX_TOASTS; i++) G.toast[i].t = 0;
        run(0.05f);
        snap("119_dusk_rain");
    }
    campaign_abort();
    run(0.2f);
    CHECK(G.env.mode == WX_DYNAMIC, "after the sortie the sky goes back to the Settings weather (mode %d)", G.env.mode);

    /* dawn and fog: tomorrow morning, and the gunners see the jet later */
    campaign_pick(1);
    campaign_start();
    run(0.2f);
    CHECK(G.env.mode == WX_FOG && env_fog(&G.env, a->x, a->z) > 0.8f, "a fog mission is foggy (%.2f)", env_fog(&G.env, a->x, a->z));
    CHECK(fabs(hour_now() - 6.1) < 0.1 && floor(G.env.time / 86400.0) == day0 + 1, "a dawn mission waits for the next morning (%.2f h)", hour_now());
    {
        double x, z;
        airport_point(ap, 0, 0, &x, &z);
        fly_at(x - 800, z - 1200, 250, x + 20000, z - 20000, 140);
        run(1.0f);
        for (int i = 0; i < MAX_TOASTS; i++) G.toast[i].t = 0;
        run(0.05f);
        snap("120_dawn_fog");
        /* an AA gun 2.3 km away: it would see the jet in clear air, not in this fog */
        float h = world_bearing(a->x, a->z, x, z);
        weapons_clear_group(1);
        double gx = a->x + sinf(h + 1.5708f) * 2300, gz = a->z + cosf(h + 1.5708f) * 2300;
        a->y = world_height(gx, gz) + 250;
        CHECK(!aa_fires(gx, gz), "in thick fog an AA gun 2.3 km away doesn't see the jet");
        campaign_abort();
        G.set.weather = WX_CLEAR;
        run(0.1f);
        CHECK(aa_fires(gx, gz), "in clear air the same gun opens fire");
        G.set.weather = WX_DYNAMIC;
        weapons_clear_group(1);
        weapons_repair();
    }
    for (int i = 0; i < 8 && G.cam_shown != CAM_COCKPIT; i++) { tap_hud(0); run(0.1f); }

    /* night: after dark, and a day mission in the afternoon goes right away */
    campaign_pick(2);
    campaign_start();
    run(0.2f);
    CHECK(fabs(hour_now() - 22.5) < 0.1 && env_sun(&G.env) < 0, "a night mission takes off in the dark (%.2f h)", hour_now());
    campaign_abort();
    G.env.time = floor(G.env.time / 86400.0) * 86400.0 + 13.0 * 3600.0;
    campaign_set_offer(0, MIS_CAS);
    campaign_pick(0);
    campaign_start();
    CHECK(fabs(hour_now() - 13.0) < 0.01 && G.env.mode == WX_CLEAR, "a day mission in the afternoon goes now, clear (%.2f h)", hour_now());
    campaign_abort();

    /* the conditions are saved with the war */
    campaign_set_conditions(1, WHEN_NIGHT, SKY_RAIN);
    campaign_save();
    campaign_set_conditions(1, WHEN_DAY, SKY_CLEAR);
    campaign_load();
    CHECK(CAMP.offer_when[1] == WHEN_NIGHT && CAMP.offer_sky[1] == SKY_RAIN, "the missions' weather is saved with the war (%d %d)", CAMP.offer_when[1], CAMP.offer_sky[1]);
    G.env.time = env_day(&G.env) * 86400.0 + 14.0 * 3600.0;
}

static void training_test(void)
{
    Aircraft *a = &G.ac;
    printf("training lessons\n");
    training_reset_progress();
    new_jet();
    clear_toasts();
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    look(0, 0);
    run(0.5f);
    /* the list, from the pause menu */
    press(BTN_START); run(0.1f);
    CHECK(find_pause("Training lessons"), "the pause menu offers the training lessons");
    snap("110a_pause_training");
    press(BTN_CROSS); run(0.1f);
    CHECK(G.mode == M_TRAIN, "Training lessons opens the list (mode %d)", G.mode);
    press(BTN_DOWN); run(0.05f);
    snap("110_training_list");
    press(BTN_UP); run(0.05f);
    press(BTN_CROSS); run(0.2f);

    /* 1: starting the jet, from cold */
    CHECK(G.mode == M_FLY && training_lesson() == 0, "lesson 1 should start (mode %d, lesson %d)", G.mode, training_lesson());
    CHECK(a->on_ground && a->eng_state[0] == SYS_OFF && a->eng_state[1] == SYS_OFF, "lesson 1 starts with a cold jet");
    snap("111_lesson_start");
    look(-1.45f, -0.8f);
    CHECK(tap_tag("FUEL L") && tap_tag("FUEL R"), "fuel switches on screen");
    run(0.8f);
    CHECK(training_step() == 1, "switching the fuel on moves the lesson on (step %d)", training_step());
    look(0, 0);
    game_autostart();
    for (int i = 0; i < 60 * 120 && training_active() && training_lesson() == 0 && !training_passed(0); i++) {
        if (a->eng_state[1] == SYS_RUN && a->canopy_open && !G.autostart) { a->canopy_open = 0; }
        frame();
    }
    CHECK(training_passed(0), "lesson 1 should pass once the engines run and the canopy is shut (step %d)", training_step());
    snap("111b_lesson_passed");
    run(9);
    CHECK(!training_active(), "the passed box goes away after a while");

    /* 2: take-off, flown like a player with the pad */
    training_start(1);
    run(0.6f);
    CHECK(a->on_ground && a->eng_state[0] == SYS_RUN && a->park_brake, "lesson 2 starts on the runway, engines running");
    press(BTN_RIGHT); run(0.6f);
    CHECK(a->flaps == 1 && training_step() == 1, "flaps MVR is step 1 (flaps %d, step %d)", a->flaps, training_step());
    in.held = BTN_UP;
    for (int i = 0; i < 60 * 4 && a->throttle < 0.95f; i++) frame();
    in.held = 0;
    for (int i = 0; i < 60 * 60 && a->on_ground && !a->crashed; i++) { steer(a->ias * 1.944f > 120 ? 0.2f : 0, 0); frame(); }
    for (int i = 0; i < 60 * 3; i++) { steer(0.15f, 0); frame(); }
    in.ly = in.lx = 0;
    press(BTN_CIRCLE);
    for (int i = 0; i < 60; i++) { steer(0.15f, 0); frame(); }
    press(BTN_LEFT);
    for (int i = 0; i < 60 * 60 && training_active() && !training_passed(1) && !a->crashed; i++) { steer(0.15f, 0); frame(); }
    in.ly = in.lx = 0;
    CHECK(training_passed(1), "lesson 2 should pass after the climb out (step %d, agl %.0f, gear %d, flaps %d)", training_step(), a->agl, a->gear_down, a->flaps);

    /* 3: landing, from 7 km out */
    training_start(2);
    run(0.3f);
    CHECK(!a->on_ground && !a->crashed && a->agl > 200, "lesson 3 starts on the approach (agl %.0f)", a->agl);
    snap("112_lesson_landing");
    press(BTN_CIRCLE); run(0.6f);
    press(BTN_RIGHT); press(BTN_RIGHT); run(0.6f);
    CHECK(a->gear_down && a->flaps == 2 && training_step() >= 2, "gear and flaps steps (step %d)", training_step());
    {
        Airport hap;
        if (!airport_by_id(G.home_cell, &hap)) world_start_airport(&hap);
        final_approach(&hap);
    }
    run(1);
    CHECK(training_passed(2), "lesson 3 should pass after landing and stopping (step %d)", training_step());

    /* 4: gun and rockets on the range */
    training_start(3);
    run(0.3f);
    CHECK(!a->crashed && a->agl > 400 && weapons_count(WPN_ROCKETS) > 0, "lesson 4 starts near the range with rockets");
    tap_hud(6); run(0.6f);
    while (weapons_selected() != WPN_ROCKETS) press(BTN_TRIANGLE);
    run(0.6f);
    CHECK(training_step() == 2, "armed and rockets chosen (step %d)", training_step());
    {
        double rx, rz;
        weapons_range_pos(&rx, &rz);
        for (int k = 0; k < 2; k++) {
            int ti = nearest_target(-1, rx, rz);
            if (ti >= 0) weapons_hit_target(ti, 1e6f);
            run(0.7f);
        }
    }
    CHECK(training_passed(3), "lesson 4 should pass after two range kills (step %d)", training_step());

    /* 5: a Maverick with the pod's live picture */
    training_start(4);
    run(0.3f);
    tap_hud(6); run(0.6f);
    while (weapons_selected() != WPN_MAVERICK) press(BTN_TRIANGLE);
    run(0.6f);
    look(0, 0);
    CHECK(tap_action(ACT_MFD_L), "left screen on view");
    tap_osb(3);
    tap_osb(7);
    run(0.6f);
    CHECK(training_step() == 3, "the live pod picture is step 3 (step %d)", training_step());
    snap("113_lesson_pod");
    press(BTN_SQUARE); run(0.6f);
    CHECK(weapons_lock() >= 0 && training_step() == 4, "Square locks a vehicle (lock %d, step %d)", weapons_lock(), training_step());
    press(BTN_CIRCLE);
    for (int i = 0; i < 60 * 40 && training_active() && !training_passed(4); i++) frame();
    CHECK(training_passed(4), "lesson 5 should pass when the Maverick hits its target (step %d)", training_step());
    tap(60, 300); run(0.1f);   /* close the zoomed screen */

    /* 6: GBU-12 set-up, and 7: the MiGs come when their step starts */
    training_start(5);
    run(0.5f);
    CHECK(!a->crashed && a->agl > 1500 && weapons_count(WPN_GBU12) > 0, "lesson 6 starts high with GBU-12s");
    training_start(6);
    run(0.3f);
    tap_hud(6); run(0.6f);
    while (weapons_selected() != WPN_AIM9) press(BTN_TRIANGLE);
    run(0.8f);
    CHECK(training_step() == 2 && migs_alive() == 2, "the lesson calls in two MiGs (step %d, MiGs %d)", training_step(), migs_alive());
    snap("114_lesson_migs");

    /* losing the jet stops the lesson; the pause menu can stop one too */
    eject_start();
    run(0.5f);
    CHECK(training_active(), "the stopped box shows for a while");
    run(9);
    CHECK(!training_active(), "losing the jet ends the lesson");
    new_jet();
    migs_reset();
    run(0.5f);
    training_start(1);
    press(BTN_START); run(0.1f);
    CHECK(find_pause("Stop this lesson"), "the pause menu can stop a lesson");
    press(BTN_CROSS); run(0.1f);
    CHECK(!training_active() && G.mode == M_FLY, "Stop this lesson ends it");
    {
        unsigned char buf[16];
        long n = file_get("training.bin", buf, sizeof buf);
        unsigned bits = 0;
        if (n == 8) memcpy(&bits, buf + 4, 4);
        CHECK(n == 8 && (bits & 0x1f) == 0x1f, "training.bin keeps the passed lessons (%ld bytes, bits %x)", n, bits);
    }
    weapons_set_armed(0);
}

/* ---- air refueling: Magic sends Shell 1, you join, the boom goes in, fuel flows ---- */
static void tk_put(double back, double down, float closing)
{
    Aircraft *a = &G.ac;
    double p[3];
    float v[3], th;
    if (!tanker_info(p, v, &th)) return;
    float s = sinf(th), c = cosf(th);
    a->x = p[0] - s * back; a->y = p[1] - down; a->z = p[2] - c * back;
    rot_from_hpb(a->rot, th, 0.04f, 0);
    memset(a->rate, 0, sizeof a->rate);
    a->vel[0] = v[0] + s * closing; a->vel[1] = v[1]; a->vel[2] = v[2] + c * closing;
    a->ap_on = 1; a->ap_mode = AP_HDG; a->ap_hdg = th; a->ap_alt = (float)a->y;
    G.chase_hdg = th;
}

/* fly the jet perfectly in the box under the boom for a while */
static void tk_hold_box(float secs)
{
    Aircraft *a = &G.ac;
    for (int i = 0; i < (int)(secs * 60); i++) {
        double p[3];
        float v[3];
        if (!tanker_contact_spot(p) || !tanker_info(NULL, v, NULL)) return;
        a->x = p[0]; a->y = p[1]; a->z = p[2];
        memcpy(a->vel, v, sizeof a->vel);
        frame();
    }
    a->ap_alt = (float)a->y;
    a->ap_spd = a->ias;
}

static void tanker_test(const Airport *ap)
{
    Aircraft *a = &G.ac;
    printf("air refueling\n");
    new_jet();
    migs_reset();
    weapons_set_armed(0);
    clear_toasts();
    for (int i = 0; i < CAMP_RADIO; i++) CAMP.radio[i].t = 0;
    run(0.3f);
    CHECK(tanker_state() == TK_OFF, "no tanker after a new jet");
    CHECK(!radio_call_ok(RS_AWACS, 3, NULL), "no tanker for a jet on the ground");
    double x, z;
    airport_point(ap, 9000, 0, &x, &z);
    fly_at(x, z, 2600, x + sinf(ap->hdg) * 5000, z + cosf(ap->hdg) * 5000, 125);
    for (int e = 0; e < 2; e++) { a->eng_state[e] = SYS_RUN; a->eng_n[e] = 0.85f; a->pump[e] = 1; a->thr_cut[e] = 0; }
    a->engine_on = 1;
    a->ap_on = 1; a->ap_mode = AP_HDG; a->ap_hdg = ap->hdg; a->ap_alt = (float)a->y; a->ap_spd = 120;
    a->fuel = 1800;
    G.mode = M_FLY; G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    look(0, 0);
    run(0.3f);
    CHECK(radio_call_ok(RS_AWACS, 3, NULL) && !strcmp(radio_call_name(RS_AWACS, 3), "Request tanker"), "Magic offers a tanker in the air");
    radio_send(RS_AWACS, 3);
    run(2.5f);
    double p[3];
    float v[3], th;
    CHECK(tanker_state() == TK_FAR && tanker_info(p, v, &th), "Magic sends Shell 1 (state %d)", tanker_state());
    CHECK(radio_said("Magic", "Shell 1") && radio_said("Magic", "bearing") && radio_said("Magic", "angels"), "Magic says where Shell 1 is (%s)", CAMP.radio[0].text);
    double d = world_dist(a->x, a->z, p[0], p[2]);
    CHECK(d > 3500 && d < 7000 && fabs(p[1] - a->y) < 300, "Shell 1 comes up ahead at your height (%.0f m away, %.0f m above)", d, p[1] - a->y);
    float sp = sqrtf(v[0] * v[0] + v[2] * v[2]);
    CHECK(sp > 100 && sp < 140, "Shell 1 flies at a speed an A-10 can keep up with (%.0f m/s)", sp);
    radio_send(RS_AWACS, 3);
    run(2.5f);
    CHECK(radio_said("Magic", "still up"), "asking again points to the same tanker (%s)", CAMP.radio[0].text);
    /* it keeps flying: after a while it has moved on */
    run(2);
    double p2[3];
    tanker_info(p2, NULL, NULL);
    CHECK(world_dist(p[0], p[2], p2[0], p2[2]) > 400, "Shell 1 flies on (%.0f m)", world_dist(p[0], p[2], p2[0], p2[2]));

    /* joining: from behind and below, in the chase view */
    tk_put(90, 16, 3);
    run(0.6f);
    tk_put(70, 15, 2);
    CHECK(tanker_state() == TK_NEAR, "close behind is near (state %d)", tanker_state());
    CHECK(radio_said("Shell 1", "pre-contact"), "Shell 1 clears you to pre-contact (%s)", CAMP.radio[0].text);
    G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
    frame();
    snap("130_tanker_join");
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    look(0, 0.32f);
    frame();
    snap("131_tanker_cockpit_cues");

    /* hold still in the box: the boom goes in */
    tk_hold_box(2.0f);
    CHECK(tanker_state() == TK_CONTACT && tanker_contacts() == 1, "holding still in the box brings the boom in (state %d)", tanker_state());
    CHECK(radio_said("Shell 1", "Contact"), "Shell 1 calls contact (%s)", CAMP.radio[0].text);
    /* then fly it yourself (the autopilot holds speed and height); the fuel flows */
    float f0 = a->fuel, g0 = tanker_given();
    float worst = 0;
    for (int i = 0; i < 60 * 10 && tanker_state() == TK_CONTACT; i++) {
        frame();
        double sp2[3];
        tanker_contact_spot(sp2);
        float e = (float)sqrt((sp2[0] - a->x) * (sp2[0] - a->x) + (sp2[1] - a->y) * (sp2[1] - a->y) + (sp2[2] - a->z) * (sp2[2] - a->z));
        if (e > worst) worst = e;
    }
    CHECK(tanker_state() == TK_CONTACT, "a steady jet stays on the boom for 10 s (state %d, drifted up to %.1f m)", tanker_state(), worst);
    CHECK(tanker_given() - g0 > 250 && a->fuel > f0 + 200, "fuel flows down the boom (%.0f kg given, %.0f -> %.0f)", tanker_given() - g0, f0, a->fuel);
    printf("  in contact the jet drifted up to %.1f m from the middle of the box\n", worst);
    G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
    G.chase_hdg = th - 0.75f;
    frame();
    snap("132_tanker_contact");
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    look(0, 0.35f);
    frame();
    snap("133_contact_cockpit");
    look(0, 0);

    /* dropping back fast: the boom comes out */
    {
        float s = sinf(th), c = cosf(th);
        a->vel[0] -= s * 6; a->vel[2] -= c * 6;
    }
    run(0.2f);
    CHECK(tanker_state() != TK_CONTACT && tanker_disconnects() == 1, "backing off fast disconnects (state %d)", tanker_state());
    CHECK(radio_said("Shell 1", "Disconnect"), "Shell 1 calls the disconnect (%s)", CAMP.radio[0].text);
    /* straight after a disconnect the boom waits a moment before going in again */
    tk_hold_box(1.5f);
    CHECK(tanker_state() != TK_CONTACT, "no contact straight after a disconnect");
    /* filling right up: it says you are full and backs out by itself */
    a->fuel = ac_fuel_max(a) - 40;
    tk_hold_box(4.0f);
    CHECK(tanker_contacts() == 2, "the boom goes in again after a pause (%d contacts)", tanker_contacts());
    run(5);
    CHECK(fabsf(a->fuel - ac_fuel_max(a)) < 5 && tanker_state() != TK_CONTACT, "full tanks end the contact (%.0f of %.0f, state %d)", a->fuel, ac_fuel_max(a), tanker_state());
    CHECK(radio_said("Shell 1", "full"), "Shell 1 says you are full (%s)", CAMP.radio[0].text);
    /* drop tanks fill too, when the jet's own tanks are full */
    {
        a->stores[0] = STORE_FUEL;
        ac_set_ext_feed(a, 0);
        a->ext_hold = 0;
        a->fuel = ac_fuel_max(a) - TANK_FUEL_KG - 300;
        float ext0 = ac_fuel_ext(a);
        tk_hold_box(5.0f);
        run(20);
        CHECK(ac_fuel_ext(a) > ext0 + 200, "the drop tank fills once the jet's own tanks are full (%.0f -> %.0f)", ext0, ac_fuel_ext(a));
        a->stores[0] = 0;
        ac_set_ext_feed(a, 1);
        if (a->fuel > ac_fuel_max(a)) a->fuel = ac_fuel_max(a);
    }

    /* the lesson */
    training_start(7);
    run(0.5f);
    CHECK(training_lesson() == 7 && tanker_state() != TK_OFF && a->fuel < 2100, "the refueling lesson puts you behind Shell 1 short of fuel (lesson %d, state %d, fuel %.0f)", training_lesson(), tanker_state(), a->fuel);
    snap("134_lesson_tanker");
    tk_put(60, 14, 1);
    run(0.5f);
    CHECK(training_step() == 1, "closing in moves the lesson on (step %d)", training_step());
    tk_hold_box(2.0f);
    CHECK(training_step() == 2, "contact moves the lesson on (step %d)", training_step());
    for (int i = 0; i < 60 * 25 && training_step() == 2; i++) frame();
    CHECK(training_step() == 3, "500 kg moves the lesson on (step %d, %.0f kg)", training_step(), tanker_given());
    {
        float s = sinf(th), c = cosf(th);
        tanker_info(NULL, NULL, &th);
        s = sinf(th); c = cosf(th);
        a->vel[0] -= s * 6; a->vel[2] -= c * 6;
    }
    run(1);
    CHECK(training_passed(7), "coming off the boom passes the lesson");
    run(6);
    /* landing sends Shell 1 home */
    /* (set before every frame: the jet's own physics can lift it off again within a frame) */
    for (int i = 0; i < 6 && tanker_state() != TK_OFF; i++) { a->on_ground = 1; frame(); }
    CHECK(tanker_state() == TK_OFF, "Shell 1 goes home once you are down");
    new_jet();
    run(0.3f);
}

/* the forward strip: where it is, Magic's vector, Winchester and bingo calls, landing there to
 * rearm without it counting as used, and the strip moving with the front */
static void strip_engines(Aircraft *a)
{
    for (int e = 0; e < 2; e++) { a->eng_state[e] = SYS_RUN; a->eng_n[e] = 0.85f; a->pump[e] = 1; a->thr_cut[e] = 0; }
    a->engine_on = 1;
}

/* mission replay: fly a sortie with a bomb, the gun, a MiG and a kill; then watch it back */
static void replay_test(const Airport *ap)
{
    Aircraft *a = &G.ac;
    printf("mission replay\n");
    new_jet();
    migs_reset();
    clear_toasts();
    CHECK(!replay_recording(), "nothing is written down before a sortie");
    park_at(ap);
    loadout_apply(a, LO_STANDARD);
    weapons_reload();
    campaign_pick(0);
    campaign_start();
    CAMP.mig_at = -1; CAMP.ehelo_at = -1;
    CAMP.wing_called = 1;
    CHECK(replay_recording() && replay_frames() <= 1, "starting a sortie starts the replay (%d frames)", replay_frames());
    run(3.0f);   /* a few seconds parked */
    /* out in the hills at 700 m, a tank ahead */
    double x, z;
    airport_point(ap, 9000, 3000, &x, &z);
    float hdg = ap->hdg + 0.6f;
    double tx = x + sinf(hdg) * 2600, tz = z + cosf(hdg) * 2600;
    fly_at(x, z, 700, tx, tz, 150);
    strip_engines(a);
    a->ap_on = 1; a->ap_mode = AP_HDG; a->ap_hdg = hdg; a->ap_alt = (float)a->y; a->ap_spd = 150;
    int ti = weapons_add_target_ex(TGT_TANK, tx, tz, 0, 0, 0);
    weapons_set_armed(1);
    run(1.0f);
    /* the gun for a second */
    float gun_t = replay_length();
    for (int i = 0; i < 60; i++) { in.held |= BTN_CROSS; frame(); }
    in.held &= ~BTN_CROSS;
    run(0.5f);
    /* a Mk-82 */
    while (weapons_selected() != WPN_MK82 && weapons_count(WPN_MK82) > 0) press(BTN_TRIANGLE);
    int bombs0 = weapons_count(WPN_MK82);
    press(BTN_CIRCLE);
    float drop_t = replay_length();
    CHECK(weapons_count(WPN_MK82) == bombs0 - 1, "a Mk-82 went (%d of %d)", weapons_count(WPN_MK82), bombs0);
    run(2.0f);
    /* a reference point: where the jet is just as a sample is written, and when */
    for (int f0 = replay_frames(), i = 0; i < 30 && replay_frames() == f0; i++) frame();
    float ref_t = replay_length();
    double rx = a->x, ry = a->y, rz = a->z;
    float rh = a->heading;
    /* a MiG crosses ahead */
    migs_test_place(0, a->x + sinf(hdg) * 900 + cosf(hdg) * 60, a->y + 25, a->z + cosf(hdg) * 900 - sinf(hdg) * 60, hdg + 3.1f, 2);
    for (int b0 = weapons_blasts(), i = 0; i < 60 * 30 && weapons_blasts() == b0; i++) frame();
    run(1.0f);
    /* the tank goes too */
    if (ti >= 0) weapons_hit_target(ti, 9999);
    run(3.0f);
    migs_reset();
    run(2.0f);
    while (replay_length() < 22) run(0.5f);
    float flown = replay_length();
    campaign_abort();
    run(0.5f);
    CHECK(!replay_recording() && replay_available(), "calling off the sortie stops the recording and keeps it");
    CHECK(fabsf(replay_length() - flown) < 0.25f && flown > 15, "the replay is as long as the sortie (%.1f s of %.1f s)", replay_length(), flown);
    CHECK(fabsf(replay_step() - 0.1f) < 1e-4f && replay_frames() > 150, "10 samples a second (%d frames, %.2f s apart)", replay_frames(), replay_step());
    CHECK(replay_events() >= 2 && replay_kills() >= 1, "the bomb's blast and the kill are in it (%d events, %d kills)", replay_events(), replay_kills());
    printf("  replay: %.1f s, %d frames, %d events, %d kills\n", replay_length(), replay_frames(), replay_events(), replay_kills());
    RObj o[64];
    int n = replay_objects_at(drop_t + 1.0f, o, 64), bomb = 0, mig = 0;
    for (int i = 0; i < n; i++) bomb |= o[i].kind == RO_MK82;
    for (float t = ref_t; t < flown && !mig; t += 0.5f) {
        n = replay_objects_at(t, o, 64);
        for (int i = 0; i < n; i++) mig |= o[i].kind == RO_MIG;
    }
    CHECK(bomb, "the falling bomb is in the replay");
    CHECK(mig, "the MiG is in the replay");

    /* watch it from the pause menu, parked */
    park_at(ap);
    G.mode = M_FLY;
    run(0.3f);
    double px = a->x, py = a->y, pz = a->z;
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    press(BTN_START); run(0.1f);
    CHECK(find_pause("Watch the last sortie"), "the pause menu offers the replay when parked");
    press(BTN_CROSS);
    CHECK(G.mode == M_REPLAY && replay_watching() && G.cam_shown != CAM_COCKPIT, "the replay starts, from outside (mode %d, camera %d)", G.mode, G.cam_shown);
    Aircraft *rp = replay_plane();
    replay_seek(ref_t);
    run(0.0f);
    press(BTN_CROSS);
    CHECK(replay_paused(), "X pauses");
    replay_seek(ref_t);
    double err = sqrt((rp->x - rx) * (rp->x - rx) + (rp->y - ry) * (rp->y - ry) + (rp->z - rz) * (rp->z - rz));
    CHECK(err < 3 && fabsf(wrapf(rp->heading - rh)) < 0.03f, "the replay's jet is where it was (%.2f m off, heading %.3f off)", err, wrapf(rp->heading - rh));
    float t0 = replay_time();
    press(BTN_RIGHT);
    CHECK(fabsf(replay_time() - t0 - 10) < 0.01f || replay_time() >= replay_length() - 0.01f, "right skips 10 s (%.1f to %.1f)", t0, replay_time());
    press(BTN_LEFT);
    CHECK(fabsf(replay_time() - t0) < 0.01f, "left goes back 10 s (%.1f)", replay_time());
    press(BTN_UP);
    CHECK(replay_speed() == 2, "up plays it faster (x%.2f)", replay_speed());
    press(BTN_DOWN); press(BTN_DOWN);
    CHECK(replay_speed() == 0.5f, "down plays it slower (x%.2f)", replay_speed());
    press(BTN_UP);
    int c0 = G.cam;
    press(BTN_SQUARE);
    CHECK(G.cam != c0 && G.cam != CAM_COCKPIT, "square changes the camera (%d to %d)", c0, G.cam);
    press(BTN_CROSS);
    CHECK(!replay_paused(), "X plays again");
    t0 = replay_time();
    run(1.0f);
    CHECK(replay_time() > t0 + 0.8f, "it plays (%.1f to %.1f)", t0, replay_time());
    CHECK(a->x == px && a->y == py && a->z == pz, "the real jet stays parked while you watch");

    /* pictures: the gun from the chase camera; the MiG going past in orbit */
    G.set.hud = 2;
    while (G.cam != CAM_CHASE) press(BTN_SQUARE);
    clear_toasts();
    replay_seek(gun_t + 0.6f);
    look(0.35f, 0.1f);
    if (!replay_paused()) press(BTN_CROSS);
    run(1.8f);
    snap("137_replay_gun");
    {
        float best = 1e9f, bt = ref_t;
        for (float t = ref_t; t < flown; t += 0.1f) {
            n = replay_objects_at(t, o, 64);
            replay_seek(t);
            for (int i = 0; i < n; i++) {
                if (o[i].kind != RO_MIG) continue;
                float d = (float)sqrt((o[i].x - rp->x) * (o[i].x - rp->x) + (o[i].y - rp->y) * (o[i].y - rp->y) + (o[i].z - rp->z) * (o[i].z - rp->z));
                if (d < best) { best = d; bt = t; }
            }
        }
        printf("  the MiG came within %.0f m at %.1f s\n", best, bt);
        replay_seek(bt - 0.5f);
    }
    while (G.cam != CAM_CHASE) press(BTN_SQUARE);
    look(-0.15f, 0.06f);
    run(1.8f);
    snap("138_replay_mig");
    G.set.hud = 0;
    press(BTN_CIRCLE);
    CHECK(G.mode == M_PAUSE && !replay_watching(), "circle goes back to the pause menu (%d)", G.mode);
    CHECK(G.cam == CAM_COCKPIT, "the cockpit camera is back after the replay (%d)", G.cam);
    press(BTN_CIRCLE);
    CHECK(G.mode == M_FLY, "and on to the cockpit (%d)", G.mode);

    /* from the debrief: square watches it, circle comes back */
    G.mode = M_DEBRIEF;
    press(BTN_SQUARE);
    CHECK(G.mode == M_REPLAY, "square on the debrief plays the replay (%d)", G.mode);
    run(0.5f);
    press(BTN_CIRCLE);
    CHECK(G.mode == M_DEBRIEF, "back to the debrief after (%d)", G.mode);
    G.mode = M_FLY;

    /* a long sortie: the samples get further apart, the whole length stays */
    replay_begin();
    for (int i = 0; i < 25000; i++) replay_tick(0.1f);
    replay_end();
    CHECK(replay_step() > 0.19f && replay_frames() <= 18000 && fabsf(replay_length() - 2500) < 1.0f,
          "a 42-minute sortie still fits (%.0f s, %d frames, %.1f s apart)", replay_length(), replay_frames(), replay_step());
    new_jet();
    run(0.3f);
}

static void strip_test(const Airport *ap)
{
    Aircraft *a = &G.ac;
    printf("forward strip\n");
    new_jet();
    migs_reset();
    weapons_set_armed(0);
    clear_toasts();
    for (int i = 0; i < CAMP_RADIO; i++) CAMP.radio[i].t = 0;
    run(0.3f);
    int64_t home = G.home_cell;
    Airport fs, t;
    CHECK(fob_on() && CAMP.strip_on && fob_get(&fs), "the war has a forward strip (%d %d)", fob_on(), CAMP.strip_on);
    if (!fob_get(&fs)) return;
    CHECK(fs.size == AP_STRIP && !strcmp(fs.code, "ANVL") && fs.len >= 1100, "Anvil Strip is a dirt strip long enough for an A-10 (%s, %.0f m)", fs.code, fs.len);
    double db = world_dist(ap->x, ap->z, fs.x, fs.z);
    float sn = sinf(CAMP.axis), cs = cosf(CAMP.axis);
    float along = (float)((sn * (fs.x - ap->x) + cs * (fs.z - ap->z)) / 1000), across = (float)((cs * (fs.x - ap->x) - sn * (fs.z - ap->z)) / 1000);
    float gap = campaign_front_at(across) - along;
    printf("  Anvil Strip: %.1f km from base, %.1f km behind the front, runway %03.0f, %.0f m high\n", db / 1000, gap, fs.hdg * 57.3f, fs.elev);
    CHECK(db > 14000 && db < 45000 && along > 5, "the strip is out toward the front (%.1f km from base, %.1f km along)", db / 1000, along);
    CHECK(gap > 4.5f && gap < 19, "the strip is a short way behind the front (%.1f km)", gap);
    CHECK(airport_at(fs.x, fs.z, &t) && fob_is(&t) && airport_by_id(fs.cell, &t) && fob_is(&t), "the strip is an airfield in the world");
    double x0, z0, x1, z1;
    airport_point(&fs, -fs.len / 2, 0, &x0, &z0);
    airport_point(&fs, fs.len / 2, 0, &x1, &z1);
    CHECK(fabs(world_height(fs.x, fs.z) - fs.elev) < 0.5 && fabs(world_height(x0, z0) - fs.elev) < 0.5 && fabs(world_height(x1, z1) - fs.elev) < 0.5,
          "the strip's runway is flat");
    float jump = 0;
    for (int i = 1; i <= 2000; i++) {
        double f0 = (i - 1) / 2000.0, f1 = i / 2000.0;
        double h0 = world_height(ap->x + (fs.x - ap->x) * f0, ap->z + (fs.z - ap->z) * f0);
        double h1 = world_height(ap->x + (fs.x - ap->x) * f1, ap->z + (fs.z - ap->z) * f1);
        if (fabs(h1 - h0) > jump) jump = (float)fabs(h1 - h0);
    }
    CHECK(jump < 0.0006f * db + 2, "no cliffs in the ground between the base and the strip (%.1f m in a step)", jump);
    CHECK(fob_tris() > 100 && fob_tris() < 800, "the strip's camp stays low-poly (%d triangles)", fob_tris());
    Airport list[4];
    CHECK(airport_list(ap->x, ap->z, db + 3000, list, 4) == 2, "the map lists the base and the strip");

    /* Magic's vector to the strip */
    double x, z;
    airport_point(ap, 6000, 0, &x, &z);
    fly_at(x, z, 1200, fs.x, fs.z, 125);
    strip_engines(a);
    a->ap_on = 1; a->ap_mode = AP_HDG; a->ap_hdg = world_bearing(x, z, fs.x, fs.z); a->ap_alt = (float)a->y; a->ap_spd = 125;
    run(0.3f);
    CHECK(radio_call_ok(RS_AWACS, 4, NULL) && !strcmp(radio_call_name(RS_AWACS, 4), "Vector to forward strip"), "Magic offers a vector to the strip");
    radio_send(RS_AWACS, 4);
    run(2.5f);
    CHECK(radio_said("Magic", "Anvil Strip is bearing") && radio_said("Magic", "Dirt runway"), "Magic gives the way to the strip (%s)", CAMP.radio[0].text);

    /* a sortie with only the gun: shoot it dry, and Magic sends you to the strip */
    park_at(ap);
    loadout_apply(a, LO_GUN);
    weapons_reload();
    campaign_pick(0);
    campaign_start();
    CAMP.mig_at = -1; CAMP.ehelo_at = -1;
    CAMP.wing_called = 1;   /* no wingman today */
    double sx, sz;
    airport_point(&fs, -fs.len / 2 - 9000, 0, &sx, &sz);
    fly_at(sx, sz, 1500, fs.x, fs.z, 125);
    strip_engines(a);
    a->ap_on = 1; a->ap_mode = AP_HDG; a->ap_hdg = fs.hdg; a->ap_alt = (float)a->y; a->ap_spd = 125;
    weapons_set_armed(1);
    run(0.5f);
    for (int i = 0; i < 60 * 40 && weapons_gun_rounds() >= 150 && !a->crashed; i++) { in.held |= BTN_CROSS; frame(); }
    in.held &= ~BTN_CROSS;
    int used = CAMP.rounds0 - weapons_gun_rounds();
    run(1.0f);
    CHECK(weapons_gun_rounds() < 150, "the gun is nearly empty (%d rounds)", weapons_gun_rounds());
    CHECK(CAMP.winch_called && CAMP.strip_mark && radio_said("Magic", "Winchester") && radio_said("Magic", "Anvil Strip"),
          "Magic sends you to the strip when you're out of weapons (%s)", CAMP.radio[0].text);
    CHECK(campaign_prompt() && strstr(campaign_prompt(), "ANVL"), "the prompt says to land at the strip (%s)", campaign_prompt() ? campaign_prompt() : "");
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    look(0, -0.12f);
    frame();
    snap("135_strip_winchester");
    look(0, 0);

    /* parked at the strip: Anvil welcomes you, fuel and weapons are on offer, it's not home */
    airport_point(&fs, -fs.len / 2 + 40, 0, &x, &z);
    ac_init(a, PLANE_A10, x, z, fs.hdg);
    a->park_brake = 1; a->throttle = 0;
    run(1.0f);
    CHECK(CAMP.strip_landed && CAMP.strip_stops == 1 && !CAMP.strip_mark, "landing at the strip counts (%d %d)", CAMP.strip_landed, CAMP.strip_stops);
    CHECK(radio_said("Anvil", "Welcome"), "Anvil welcomes you (%s)", CAMP.radio[0].text);
    CHECK(campaign_prompt() && strstr(campaign_prompt(), "Refuel"), "the prompt says to refuel and rearm (%s)", campaign_prompt() ? campaign_prompt() : "");
    CHECK(!campaign_want_debrief() && CAMP.state == CS_ACTIVE, "the strip isn't the end of the sortie (state %d, debrief %d, mode %d)", CAMP.state, campaign_want_debrief(), G.mode);
    CHECK(G.home_cell == home, "the strip doesn't become home");
    press(BTN_START); run(0.1f);
    CHECK(find_pause("Refuel"), "the pause menu offers fuel at the strip");
    CHECK(find_pause("Load weapons"), "the pause menu offers weapons at the strip");
    G.mode = M_FLY;
    a->fuel = 900;
    game_refuel(1.0f);
    loadout_apply(a, LO_STANDARD);
    weapons_reload();
    run(0.5f);
    CHECK(a->fuel > ac_fuel_max(a) - 50, "the strip fills the tanks (%.0f kg)", a->fuel);
    CHECK(CAMP.rounds0 - weapons_gun_rounds() == used, "rounds loaded at the strip don't count as used (%d, not %d)", CAMP.rounds0 - weapons_gun_rounds(), used);
    int extra = 0;
    for (int w = 0; w < WPN_COUNT; w++) extra += abs(CAMP.count0[w] - weapons_count(w));
    CHECK(extra == 0 && weapons_count(WPN_MK82) > 0, "bombs loaded at the strip don't count as used (%d)", extra);
    /* the strip and its camp from a little way off */
    G.cam = CAM_ORBIT; G.cam_shown = CAM_ORBIT;
    G.orbit_dist = 70; G.orbit_pitch = 0.5f; G.orbit_yaw = fs.hdg - 2.07f;
    int hud = G.set.hud;
    G.set.hud = 2;
    clear_toasts();
    for (int i = 0; i < CAMP_RADIO; i++) CAMP.radio[i].t = 0;
    frame();
    snap("136_strip_camp");
    G.set.hud = hud;
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    G.orbit_dist = 0;

    /* off again: back to the job; low fuel sends you to the strip or the tanker */
    airport_point(&fs, fs.len / 2 + 600, 0, &x, &z);
    double fx, fz;
    airport_point(&fs, fs.len / 2 + 9000, 0, &fx, &fz);
    fly_at(x, z, 120, fx, fz, 110);
    strip_engines(a);
    run(0.6f);
    CHECK(!CAMP.strip_landed && radio_said("Anvil", "Good luck") && campaign_prompt() && strstr(campaign_prompt(), "Fly back"),
          "taking off from the strip sends you back to the job (%s)", campaign_prompt() ? campaign_prompt() : "");
    a->fuel = ac_fuel_max(a) * 0.15f;
    run(0.5f);
    CHECK(CAMP.bingo_called && radio_said("Magic", "bingo") && radio_said("Magic", "tanker"), "low fuel: Magic points to the strip or the tanker (%s)", CAMP.radio[0].text);
    /* the strip from the air, on a long final */
    airport_point(&fs, -fs.len / 2 - 2600, 0, &x, &z);
    fly_at(x, z, 260, fs.x, fs.z, 90);
    a->gear = 1; a->gear_down = 1;
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    look(0, -0.1f);
    frame();
    snap("137_strip_final");
    look(0, 0);
    campaign_abort();

    /* the strip follows the front: up when the front moves away, closed when it comes too close */
    float keep[CAMP_SECTORS];
    memcpy(keep, CAMP.sector, sizeof keep);
    double ox = CAMP.strip_x, oz = CAMP.strip_z;
    for (int k = 0; k < CAMP_SECTORS; k++) CAMP.sector[k] = keep[k] + 2;
    CHECK(campaign_place_strip(0) == 0 && fob_on(), "a small move of the front leaves the strip where it is");
    for (int k = 0; k < CAMP_SECTORS; k++) CAMP.sector[k] = keep[k] + 20;
    int r = campaign_place_strip(0);
    CHECK(r == 1 && fob_on() && world_dist(ox, oz, CAMP.strip_x, CAMP.strip_z) > 8000, "the strip moves up behind a front that moved away (%d, %.1f km)",
          r, world_dist(ox, oz, CAMP.strip_x, CAMP.strip_z) / 1000);
    for (int k = 0; k < CAMP_SECTORS; k++) CAMP.sector[k] = 19;
    r = campaign_place_strip(0);
    CHECK(r == 2 && !fob_on() && !CAMP.strip_on, "the strip closes when the front is close to the base (%d)", r);
    fly_at(fs.x, fs.z, 1500, fs.x + 5000, fs.z, 125);
    run(0.2f);
    CHECK(!radio_call_ok(RS_AWACS, 4, NULL) && !airport_at(fs.x, fs.z, &t), "a closed strip is gone, and Magic can't vector you there");
    memcpy(CAMP.sector, keep, sizeof keep);
    r = campaign_place_strip(0);
    CHECK(r == 3 && fob_on() && world_dist(ox, oz, CAMP.strip_x, CAMP.strip_z) < 10, "the strip opens again in the same place (%d)", r);
    /* kept in campaign.bin */
    campaign_save();
    CAMP.strip_x += 4000;
    campaign_load();
    CHECK(CAMP.strip_on && fob_on() && world_dist(ox, oz, CAMP.strip_x, CAMP.strip_z) < 10, "the strip is kept in the save");
    new_jet();
    run(0.3f);
}

/* ---- smarter enemies: a MiG pair splits, a MiG with you behind it breaks, enemy helicopters, SAMs that move ---- */
static void enemy_test(const Airport *ap)
{
    Aircraft *a = &G.ac;
    double x, z;
    airport_point(ap, -5000, -6000, &x, &z);
    int enemy0 = G.set.enemy;
    float spread[2];
    for (int pass = 0; pass < 2; pass++) {
        /* two MiGs 22 km ahead, coming at you: on Normal they split, on Easy they stay together */
        G.set.enemy = pass ? 0 : 1;
        fly_at(x, z, 1800, ap->x, ap->z, 150);
        float hdg = world_bearing(x, z, ap->x, ap->z);
        a->ap_on = 1; a->ap_mode = AP_HDG; a->ap_alt = (float)a->y; a->ap_spd = 150; a->ap_hdg = hdg;
        for (int e = 0; e < 2; e++) { a->eng_state[e] = SYS_RUN; a->eng_n[e] = 0.9f; a->pump[e] = 1; a->thr_cut[e] = 0; }
        a->engine_on = 1;
        G.mode = M_FLY;
        weapons_repair();
        migs_reset();
        migs_spawn(2, a->x + sinf(hdg) * 22000, a->z + cosf(hdg) * 22000, hdg + 3.14159f);
        run(24);
        double p0[3], p1[3];
        migs_info(0, p0, NULL); migs_info(1, p1, NULL);
        spread[pass] = fabsf(wrap_angle_t(world_bearing(a->x, a->z, p0[0], p0[2]) - world_bearing(a->x, a->z, p1[0], p1[2])));
        if (!pass) { G.look_yaw = wrap_angle_t(world_bearing(a->x, a->z, (p0[0] + p1[0]) / 2, (p0[2] + p1[2]) / 2) - hdg); clear_toasts(); frame(); snap("150_mig_pair_splits"); G.look_yaw = 0; }
        CHECK(migs_state(0) == 1 && migs_state(1) == 1, "the MiGs should still be on their way in (%d %d)", migs_state(0), migs_state(1));
    }
    printf("  MiG pair: %.2f rad apart on Normal, %.2f on Easy\n", spread[0], spread[1]);
    CHECK(spread[0] > 0.12f, "on Normal the two MiGs should split to come from two sides (%.2f rad)", spread[0]);
    CHECK(spread[1] < spread[0] * 0.6f, "on Easy they should stay together (%.2f rad)", spread[1]);

    /* a MiG with you sitting on its tail, nose on it, breaks hard (Hard: soon) */
    G.set.enemy = 2;
    migs_reset();
    float hdg = a->heading;
    migs_test_place(0, a->x + sinf(hdg) * 700, a->y + 20, a->z + cosf(hdg) * 700, hdg, 3);
    double mp[3];
    float v0[3];
    migs_info(0, mp, v0);
    int broke = 0;
    for (int i = 0; i < 60 * 5 && !broke; i++) {
        migs_info(0, mp, NULL);
        point_jet_at(mp[0], mp[1], mp[2], 150);
        frame();
        broke = migs_state(0) == 4;
    }
    CHECK(broke, "a MiG with you on its tail should break (state %d)", migs_state(0));
    run(2.0f);
    float v1[3];
    migs_info(0, mp, v1);
    float turned = fabsf(wrap_angle_t(atan2f(v1[0], v1[2]) - atan2f(v0[0], v0[2])));
    CHECK(turned > 0.3f, "breaking, it should turn hard (%.2f rad)", turned);

    /* enemy attack helicopters: low over the ground, they turn and shoot at a jet coming in low */
    G.set.enemy = 1;
    migs_reset();
    fly_at(x, z, 250, ap->x, ap->z, 120);
    hdg = world_bearing(x, z, ap->x, ap->z);
    int n = migs_spawn_helos(2, a->x + sinf(hdg) * 2600, a->z + cosf(hdg) * 2600, a->x, a->z);
    run(0.2f);
    CHECK(n == 2 && migs_helos_alive() == 2 && migs_is_helo(0) && migs_is_helo(1), "two enemy helicopters (%d)", migs_helos_alive());
    migs_info(0, mp, NULL);
    double agl = mp[1] - scene_ground(mp[0], mp[2]);
    CHECK(agl > 10 && agl < 90, "the helicopter should fly low (%.0f m up)", agl);
    int r0 = migs_test_rounds(0);
    for (int i = 0; i < 60 * 15 && migs_test_rounds(0) == r0; i++) {
        /* hang 1200 m off it, 200 m up, crossing slowly */
        migs_info(0, mp, NULL);
        a->x = mp[0] + sinf(hdg) * 1200; a->z = mp[2] + cosf(hdg) * 1200; a->y = scene_ground(a->x, a->z) + 200;
        rot_from_hpb(a->rot, hdg + 1.57f, 0, 0);
        for (int k = 0; k < 3; k++) a->vel[k] = a->rot[6 + k] * 60;
        weapons_repair();
        frame();
    }
    CHECK(migs_test_rounds(0) < r0, "the helicopter should turn and shoot at a jet that comes in low (%d rounds of %d)", migs_test_rounds(0), r0);
    /* a picture from just behind and above it */
    {
        float v[3];
        /* up out of its sight first, so its last rounds are gone */
        a->y = scene_ground(a->x, a->z) + 2500;
        for (int i = 0; i < 150; i++) { weapons_repair(); frame(); }
        migs_info(0, mp, v);
        float h = atan2f(v[0], v[2]);
        a->x = mp[0] - sinf(h) * 38 + cosf(h) * 9; a->z = mp[2] - cosf(h) * 38 - sinf(h) * 9; a->y = mp[1] + 2;
        a->ap_on = 0;
        point_jet_at(mp[0] - cosf(h) * 9, mp[1] + 1, mp[2] + sinf(h) * 9, 60);
        G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
        clear_toasts(); frame(); frame();
        snap("151_enemy_helicopter");
        G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    }
    /* ten rounds through it bring it down */
    {
        int k0 = migs_kills();
        migs_info(0, mp, NULL);
        double p0[3] = {mp[0] - 40, mp[1], mp[2]}, p1[3] = {mp[0] + 40, mp[1], mp[2]};
        CHECK(migs_gun_hit(p0, p1, 10), "rounds through the helicopter should hit it");
        CHECK(migs_kills() == k0 + 1 && migs_helos_alive() == 1, "ten hits should bring the helicopter down (kills %d, %d left)", migs_kills() - k0, migs_helos_alive());
    }
    migs_reset();

    /* a SAM that shoots at you may pack up and drive off (Hard: always), with its radar down */
    G.set.enemy = 2;
    weapons_clear_group(1);
    fly_at(x, z, 2200, ap->x, ap->z, 150);
    hdg = world_bearing(x, z, ap->x, ap->z);
    a->ap_on = 1; a->ap_mode = AP_HDG; a->ap_alt = (float)a->y; a->ap_spd = 150; a->ap_hdg = hdg;
    int si = weapons_add_target_ex(TGT_SAM, a->x + sinf(hdg) * 6000, a->z + cosf(hdg) * 6000, hdg, 0, 1);
    Target *sam = weapons_target(si);
    int l0 = weapons_launches();
    for (int i = 0; i < 60 * 30 && weapons_launches() == l0 && !a->crashed; i++) { weapons_repair(); frame(); }
    CHECK(weapons_launches() > l0, "the SAM should fire (launches %d)", weapons_launches() - l0);
    double sx = sam->x, sz = sam->z;
    /* now land the jet far off, so nothing else happens */
    park_at(ap);
    weapons_repair();
    for (int i = 0; i < 60 * 15 && !sam->moving; i++) frame();
    CHECK(sam->moving, "the SAM should pack up and move after it fired");
    int moved_l = weapons_launches();
    for (int i = 0; i < 60 * 200 && sam->moving; i++) frame();
    double went = world_dist(sx, sz, sam->x, sam->z);
    printf("  SAM moved %.0f m after firing\n", went);
    CHECK(!sam->moving && went > 400 && went < 1000, "the SAM should drive 500 to 900 m and set up again (%.0f m)", went);
    CHECK(weapons_launches() == moved_l, "it doesn't fire while it moves");
    weapons_clear_group(1);
    G.set.enemy = enemy0;
    migs_reset();
}

/* ---- visible damage: holes in the skin where the rounds hit, cracks in the glass, smoke and engine fire ---- */
static void damage_test(const Airport *ap)
{
    Aircraft *a = &G.ac;
    double x, z;
    airport_point(ap, -4000, -5000, &x, &z);
    int enemy0 = G.set.enemy;
    G.set.enemy = 1;
    migs_reset();
    fly_at(x, z, 900, ap->x, ap->z, 140);
    float hdg = a->heading;
    a->ap_on = 1; a->ap_mode = AP_HDG; a->ap_alt = (float)a->y; a->ap_spd = 140; a->ap_hdg = hdg;
    for (int e = 0; e < 2; e++) { a->eng_state[e] = SYS_RUN; a->eng_n[e] = 0.9f; a->pump[e] = 1; a->thr_cut[e] = 0; }
    a->engine_on = 1;
    G.mode = M_FLY;
    weapons_repair();
    CHECK(damage_holes() == 0 && damage_cracks() == 0, "a repaired jet has no holes or cracks");
    /* six cannon rounds into the top of the left wing, from above */
    for (int k = 0; k < 6; k++) {
        double at[3];
        ac_to_world(a, -3 - k, 1.6f, 0.6f, &at[0], &at[1], &at[2]);
        weapons_test_jet_hit(4, at, 0);
    }
    CHECK(damage_holes() == 6, "six rounds make six holes (%d)", damage_holes());
    CHECK(weapons_damage() > 20 && weapons_damage() < 30, "six cannon rounds: about 24%% damage (%.0f)", weapons_damage());
    /* a missile going off close: a spray of holes, and the left engine catches fire */
    {
        double at[3];
        ac_to_world(a, -6, 3, -8, &at[0], &at[1], &at[2]);
        weapons_test_jet_hit(18, at, 1);
    }
    CHECK(damage_holes() >= 11, "the missile's fragments make more holes (%d)", damage_holes());
    CHECK(weapons_engine_fire(0) && !weapons_engine_fire(1), "the left engine should be on fire");
    /* the glass: some rounds crack it (one in four or so from in front), never more than four cracks */
    {
        weapons_repair();
        for (int k = 0; k < 400; k++) {
            double at[3];
            ac_to_world(a, 0, 1.5f, 6, &at[0], &at[1], &at[2]);
            damage_hit(a, 4, at, 0);
        }
        CHECK(damage_cracks() == 4 && damage_holes() == 32, "lots of hits: four cracks at most, and the oldest holes give way to new ones (%d cracks, %d holes)", damage_cracks(), damage_holes());
        weapons_repair();
        for (int k = 0; k < 6; k++) {
            double at[3];
            ac_to_world(a, -3 - k, 1.6f, 0.6f, &at[0], &at[1], &at[2]);
            weapons_test_jet_hit(4, at, 0);
        }
        double at[3];
        ac_to_world(a, -6, 3, -8, &at[0], &at[1], &at[2]);
        weapons_test_jet_hit(18, at, 1);
        damage_test_crack(a);
        damage_test_crack(a);
    }
    double t0 = G.env.time;
    G.env.time = env_day(&G.env) * 86400.0 + 11.0 * 3600.0;
    run(1.5f);
    clear_toasts();
    G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
    run(0.5f); frame();
    snap("152_damage_chase");
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    frame();
    snap("153_damage_cracked_glass");
    /* close round the left side, from behind and above: the holes and the burning engine */
    {
        float oy = G.orbit_yaw, op = G.orbit_pitch, od = G.orbit_dist;
        G.cam = CAM_ORBIT; G.cam_shown = CAM_ORBIT;
        G.orbit_yaw = a->heading - 2.4f; G.orbit_pitch = 0.45f; G.orbit_dist = 17;
        frame();
        snap("154_damage_wing_holes");
        G.orbit_yaw = oy; G.orbit_pitch = op; G.orbit_dist = od;
        G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    }
    G.env.time = t0;
    /* the fire keeps burning until its handle's bottle puts it out; the smoke goes on */
    run(6);
    CHECK(weapons_engine_fire(0), "an engine fire keeps burning until the fire handle is pulled");
    weapons_extinguish(0);
    CHECK(!weapons_engine_fire(0), "the bottle puts the engine fire out");
    CHECK(damage_holes() >= 11, "the holes stay until the jet is repaired");
    weapons_repair();
    CHECK(damage_holes() == 0 && damage_cracks() == 0 && !weapons_engine_fire(0), "repairs patch the holes and the glass");
    G.set.enemy = enemy0;
}

/* emergencies: an engine fire and its handle, the hydraulics running down, both gone, manual
 * reversion, the emergency gear handle, repairs, and Settings > Failures */
#ifndef EM_CAU_YAW
#define EM_CAU_YAW 0.165f
#define EM_CAU_PIT -0.47f
#endif
static void emerg_test(const Airport *ap)
{
    printf("emergencies\n");
    Aircraft *a = &G.ac;
    int fail0 = G.set.failures, assist0 = G.set.assist, spring0 = G.set.look_spring;
    G.set.look_spring = 0;   /* the head stays where it was turned, for the close-up pictures */
    G.set.failures = 0;
    G.set.assist = 1;   /* Normal flying: Easy would flip MAN REV by itself */
    double x, z;
    airport_point(ap, -9000, 0, &x, &z);
    migs_reset();
    fly_at(x, z, 900, ap->x, ap->z, 130);
    for (int e = 0; e < 2; e++) { a->eng_state[e] = SYS_RUN; a->eng_n[e] = 0.9f; a->pump[e] = 1; a->thr_cut[e] = 0; }
    a->engine_on = 1;
    G.mode = M_FLY;
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    weapons_repair();
    panels_all_normal();
    a->ap_on = 1; a->ap_mode = AP_HDG; a->ap_alt = (float)a->y; a->ap_spd = 130; a->ap_hdg = a->heading;
    run(1);
    CHECK(emerg_hyd_out() == 0 && emerg_hyd(0) > 0.9f && emerg_hyd(1) > 0.9f, "both engines running: both hydraulics up (%.2f %.2f)", emerg_hyd(0), emerg_hyd(1));
    CHECK(!(cockpit_cautions(a) & (1u << CAU_L_HYD | 1u << CAU_R_HYD)), "no HYD lights with both systems up");
    CHECK(emerg_advice() == NULL, "nothing to do when all is well");

    CHECK(a->ap_on, "the autopilot stays on after a repair (the hydraulics read as up)");
    /* a fire in the left engine: the warning tone, the advice, and the handle on the glareshield */
    clear_toasts();
    emerg_fail(EM_FIRE_L);
    run(1.6f);
    CHECK(weapons_engine_fire(0) && emerg_failures() == 1, "the left engine should be on fire");
    CHECK(emerg_advice() && strstr(emerg_advice(), "left fire handle"), "the advice should say to pull the left fire handle (%s)", emerg_advice() ? emerg_advice() : "none");
    look(0, 0.05f);
    frame();
    snap("188_emerg_engine_fire");
    clear_toasts();
    CHECK(look_tap(ACT_PANEL0 + SW_FIRE_L), "the left fire handle is on the glareshield");
    CHECK(panels_get(SW_FIRE_L) && !weapons_engine_fire(0) && a->thr_cut[0], "pulling it puts the fire out and shuts that engine (pulled %d, fire %d, cut %d)",
          panels_get(SW_FIRE_L), weapons_engine_fire(0), a->thr_cut[0]);
    look(0, 0);
    a->ap_on = 1; a->ap_mode = AP_HDG; a->ap_alt = (float)a->y; a->ap_hdg = a->heading;

    /* the left engine spins down, and the left system's pressure goes with it */
    run(12);
    CHECK(emerg_hyd_out() == 1, "with the left engine off the left hydraulics run down (%.2f %.2f)", emerg_hyd(0), emerg_hyd(1));
    CHECK(cockpit_cautions(a) & (1u << CAU_L_HYD), "L HYD lights on the caution panel");
    CHECK(!(cockpit_cautions(a) & (1u << CAU_R_HYD)), "R HYD stays dark");
    CHECK(a->ap_on, "one system left: the autopilot still flies");
    {
        float g0 = a->gear;
        clear_toasts();
        press(BTN_CIRCLE);
        CHECK(toast_has("gear handle does nothing"), "the gear handle says why it does nothing");
        run(3);
        CHECK(!a->gear_down && fabsf(a->gear - g0) < 0.01f, "without left hydraulics the gear handle does nothing (gear %.2f)", a->gear);
    }

    /* then the right one leaks: both gone, the controls stick and the autopilot lets go */
    emerg_fail(EM_HYD_R);
    CHECK(emerg_leaking(1), "the right system should be leaking");
    run(12);
    CHECK(emerg_hyd_out() == 3 && G.ctl.hyd_out == 3, "both hydraulics should be out now (%.2f %.2f)", emerg_hyd(0), emerg_hyd(1));
    CHECK(!a->ap_on, "with both systems gone the autopilot lets go");
    CHECK(emerg_advice() && strstr(emerg_advice(), "MAN REV"), "the advice should say MAN REV (%s)", emerg_advice() ? emerg_advice() : "none");
    {
        /* the stick does nothing while the controls are stuck */
        float r0 = a->rate[0];
        for (int i = 0; i < 60; i++) { in.ly = 1; frame(); }
        in.ly = 0;
        CHECK(fabsf(a->rate[0] - r0) < 0.05f, "stuck controls: pulling the stick changes nothing (%.3f -> %.3f)", r0, a->rate[0]);
    }
    look(EM_CAU_YAW, EM_CAU_PIT);
    G.cock_zoom = 3;
    run(0.2f);
    snap("189_emerg_both_hydraulics_out");
    G.cock_zoom = 1;
    clear_toasts();
    CHECK(look_tap(ACT_PANEL0 + SW_MRFCS), "the MAN REV switch is on the flight controls panel");
    CHECK(panels_get(SW_MRFCS) && G.ctl.man_rev, "MAN REV should be on");
    run(0.5f);
    G.cock_zoom = 2.2f;
    run(0.2f);
    snap("190_emerg_man_rev_on");
    G.cock_zoom = 1;
    CHECK(emerg_advice() && strstr(emerg_advice(), "EMER"), "now the advice is the emergency gear (%s)", emerg_advice() ? emerg_advice() : "none");

    /* the emergency gear handle lets the gear fall, and it stays down */
    clear_toasts();
    CHECK(look_tap(ACT_PANEL0 + SW_GEAR_EMER), "the EMER handle is by the gear handle");
    run(4);
    CHECK(panels_get(SW_GEAR_EMER) && a->gear_down && a->gear > 0.99f, "the gear should be down and locked (gear %.2f)", a->gear);
    G.cock_zoom = 2.2f;
    run(0.2f);
    snap("191_emerg_gear_down");
    G.cock_zoom = 1;
    clear_toasts();
    press(BTN_CIRCLE);
    CHECK(toast_has("stays down"), "the gear handle says the gear stays down");
    run(1);
    CHECK(a->gear_down && a->gear > 0.99f, "the gear can't come up again after EMER");
    CHECK(emerg_advice() == NULL, "nothing more to do but land (%s)", emerg_advice() ? emerg_advice() : "none");
    look(0, 0);

    /* the ground crew fixes everything */
    weapons_repair();
    CHECK(!emerg_leaking(0) && !emerg_leaking(1) && emerg_failures() == 0 && !weapons_engine_fire(0), "repairs fix the leaks and the fire");
    CHECK(!panels_get(SW_MRFCS) && !panels_get(SW_GEAR_EMER) && !panels_get(SW_FIRE_L), "and the switches go back");

    /* Settings > Failures: Off never breaks anything by itself, Often does (once a flight) */
    for (int e = 0; e < 2; e++) { a->eng_state[e] = SYS_RUN; a->eng_n[e] = 0.9f; a->pump[e] = 1; a->thr_cut[e] = 0; }
    for (int i = 0; i < 300; i++) emerg_update(a, 60);
    CHECK(emerg_failures() == 0, "Failures Off: nothing breaks by itself (%d)", emerg_failures());
    G.set.failures = 2;
    for (int i = 0; i < 300; i++) emerg_update(a, 60);
    CHECK(emerg_failures() == 1, "Failures Often: one thing breaks in a long flight, and only one (%d)", emerg_failures());
    weapons_repair();
    for (int e = 0; e < 2; e++) weapons_extinguish(e);
    G.set.failures = fail0;
    G.set.assist = assist0;
    G.set.look_spring = spring0;
    clear_toasts();
}

/* the second map, Gull Coast: the main menu's Map row, the land (sea, beaches, mountains), a war on it,
 * and its save remembering the map */
static void map_test(void)
{
    Aircraft *a = &G.ac;
    game_enter_title();
    run(0.3f);
    char lab[64];
    snprintf(lab, sizeof lab, "Map:  <  %s  >", world_map_name(MAP_PLAINS));
    int mr = ui_title_row(lab);
    CHECK(mr >= 0 && G.set.map == MAP_PLAINS, "the main menu should have a Map row showing Talon Plains (%d)", mr);
    G.title_cursor = mr;
    press(BTN_RIGHT);
    CHECK(G.set.map == MAP_COAST && world_map() == MAP_COAST, "right on the Map row should pick Gull Coast (%d %d)", G.set.map, world_map());
    snprintf(lab, sizeof lab, "Map:  <  %s  >", world_map_name(MAP_COAST));
    CHECK(ui_title_row(lab) == mr, "the Map row should now say Gull Coast");
    run(1.5f);
    snap("155_menu_map_coast");

    game_new();
    Airport ap;
    world_start_airport(&ap);
    CHECK(world_map() == MAP_COAST && !strcmp(ap.name, "Gull Point Air Base"), "a new campaign should start at Gull Point (%s)", ap.name);
    CHECK(ap.elev >= 0 && ap.elev < 160, "Gull Point sits low on the coastal plain (%.0f m)", ap.elev);
    /* no water on or near the base, the sea a few km to the west, mountains far to the east */
    int wet = 0;
    for (int i = -3; i <= 3; i++) for (int j = -3; j <= 3; j++) wet += world_is_water(ap.x + i * 600, ap.z + j * 900);
    CHECK(wet == 0, "no water in the base's few km (%d)", wet);
    int sea = 0;
    for (int k = 4; k <= 20; k++) sea += world_is_water(ap.x - k * 1000, ap.z);
    CHECK(sea >= 8, "the sea should be a few km west of the base (%d of 17 points wet)", sea);
    double peak = 0, beach = 0;
    for (int i = 0; i < 40; i++) for (int j = -20; j <= 20; j++) {
        double h = world_height(ap.x + 30000 + i * 500, ap.z + j * 1000);
        if (h > peak) peak = h;
    }
    for (double x = ap.x; x > ap.x - 20000; x -= 20) {   /* west from the base: the last dry ground before the sea is a low beach */
        if (world_is_water(x, ap.z)) break;
        beach = world_height(x, ap.z);
    }
    CHECK(peak > 2500 && peak < 4000, "the mountains in the east should rise above 2500 m, with snow on top (%.0f)", peak);
    CHECK(beach >= 0 && beach < 4, "the shore should be a low beach (%.1f m)", beach);
    CHECK(world_continent(ap.x, ap.z) > 0 && world_continent(ap.x - 25000, ap.z) < 0, "land at the base, sea far west");
    /* the war: the front faces over land, and every target is on dry ground */
    int dry = 0;
    for (int d = 15; d <= 90; d += 5) dry += !world_is_water(ap.x + sinf(CAMP.axis) * d * 1000, ap.z + cosf(CAMP.axis) * d * 1000);
    CHECK(dry >= 14, "the front should lie over land, not out to sea (%d of 16, axis %.0f deg)", dry, CAMP.axis * 57.3f);
    int ok = 1;
    for (int i = 0; i < CAMP_OFFERS; i++) if (world_is_water(CAMP.offer[i].x, CAMP.offer[i].z)) ok = 0;
    CHECK(ok, "every mission on Gull Coast should be over land");
    /* the save remembers the map */
    game_save();
    CHECK(game_save_map() == MAP_COAST, "the save should be on Gull Coast (%d)", game_save_map());
    world_set_map(MAP_PLAINS);
    CHECK(game_load() && world_map() == MAP_COAST, "loading the save should bring Gull Coast back (%d)", world_map());
    {
        static unsigned char save[65536];
        long ns = file_get("save.bin", save, sizeof save);
        file_put("save.bin", save, ns - 8);   /* as an older version wrote it, with no map */
        CHECK(game_save_map() == MAP_PLAINS, "a save from before the second map is on Talon Plains (%d)", game_save_map());
        file_put("save.bin", save, ns);
    }

    /* pictures: the base by the sea, and the mountains */
    G.env.time = env_day(&G.env) * 86400.0 + 11.0 * 3600.0;
    G.env.mode = WX_CLEAR;
    double x, z;
    for (x = ap.x; x > ap.x - 20000 && !world_is_water(x, ap.z); x -= 100) {}
    x += 3500; z = ap.z;                       /* a few km inland from the beach, heading out to sea */
    fly_at(x, z, 350, x - 20000, z - 4000, 130);
    for (int e = 0; e < 2; e++) { a->eng_state[e] = SYS_RUN; a->eng_n[e] = 0.9f; a->pump[e] = 1; a->thr_cut[e] = 0; }
    a->engine_on = 1;
    G.cam = CAM_CHASE; G.mode = M_FLY;
    for (int i = 0; i < MAX_TOASTS; i++) G.toast[i].t = 0;
    a->ap_on = 1; a->ap_mode = AP_HDG; a->ap_alt = (float)a->y; a->ap_spd = 130; a->ap_hdg = a->heading;
    G.cam = CAM_ORBIT; G.cam_shown = CAM_ORBIT;
    G.orbit_yaw = world_bearing(x, z, x - 20000, z - 4000) + 3.14159f + 0.3f; G.orbit_pitch = 0.12f; G.orbit_dist = 40;
    run(1.0f);
    snap("156_coast_shore");
    G.orbit_dist = 0; G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
    /* toward the highest peak in the east, level with its snowy top */
    double px = ap.x + 40000, pz = ap.z, ph = 0;
    for (int i = 0; i < 60; i++) for (int j = -30; j <= 30; j++) {
        double h = world_height(ap.x + 25000 + i * 500, ap.z + j * 500);
        if (h > ph) { ph = h; px = ap.x + 25000 + i * 500; pz = ap.z + j * 500; }
    }
    double cx = px - 6500, cz = pz - 2500;
    fly_at(cx, cz, 0, px, pz, 140);
    a->y = ph + 150;
    if (a->y < world_height(cx, cz) + 300) a->y = world_height(cx, cz) + 300;
    a->ap_alt = (float)a->y; a->ap_hdg = a->heading; a->ap_spd = 140;
    G.chase_hdg = a->heading;
    run(1.0f);
    snap("157_coast_mountains");
    G.cam = CAM_COCKPIT;
    run(0.3f);
    snap("157b_coast_mountains_cockpit");
    /* climb clear and fly over the high peaks for half a minute: the jet and the drawing cope */
    a->y = 4600; a->ap_alt = (float)a->y;   /* well above the highest peaks */
    G.cam = CAM_CHASE;
    run(30.0f);
    CHECK(!a->crashed, "the jet should fly over the mountains without trouble (%s)", a->crash_reason);
    G.back_mode = M_FLY; G.mode = M_MAP; G.map_cx = ap.x + 15000; G.map_cz = ap.z; G.map_zoom = 1; run(0.2f); map_fill(); snap("158_coast_map");
    G.mode = M_FLY;

    /* back to Talon Plains for anything after, and in the saved settings so the next run starts there too */
    G.set.map = MAP_PLAINS;
    settings_save();
    game_new();
    world_start_airport(&ap);
    CHECK(world_map() == MAP_PLAINS && !strcmp(ap.name, "Fort Talon Air Base"), "a new campaign on Talon Plains starts at Fort Talon again (%s)", ap.name);
}


/* ---- towns, roads, hills and mountains on both maps ---- */

/* fly level toward (tx, tz) from back metres short of it, agl up, with the engines running and the
 * autopilot holding it all steady */
static void view_from(double tx, double tz, double back, float bearing, double agl, int cam)
{
    Aircraft *a = &G.ac;
    double x = tx - sinf(bearing) * back, z = tz - cosf(bearing) * back;
    fly_at(x, z, agl, tx, tz, 120);
    double floor_y = world_height(tx, tz) + 120;
    if (a->y < floor_y && back > 1500) a->y = floor_y;   /* see over the near hills */
    for (int e = 0; e < 2; e++) { a->eng_state[e] = SYS_RUN; a->eng_n[e] = 0.9f; a->pump[e] = 1; a->thr_cut[e] = 0; }
    a->engine_on = 1;
    G.mode = M_FLY;
    a->ap_on = 1; a->ap_mode = AP_HDG; a->ap_alt = (float)a->y; a->ap_spd = 120; a->ap_hdg = world_bearing(x, z, tx, tz);
    G.cam = cam; G.cam_shown = cam;
    /* the outside camera hangs behind the jet and a little to one side, so the place it flies toward
       shows beside the jet instead of behind it */
    G.orbit_yaw = world_bearing(x, z, tx, tz) + 3.14159f + 0.55f; G.orbit_pitch = 0.12f; G.orbit_dist = 32;
    clear_toasts();
    run(0.4f);
    clear_toasts();
}

static double seg_len(const RoadSeg *s) { return hypot(s->x1 - s->x0, s->z1 - s->z0); }

static void towns_test(void)
{
    Aircraft *a = &G.ac;
    int keep_lights = G.set.lights;
    for (int pass = 0; pass < 2; pass++) {
        const char *mn = pass ? "Gull Coast" : "Talon Plains";
        G.set.map = pass ? MAP_COAST : MAP_PLAINS;
        game_new();
        Airport ap;
        world_start_airport(&ap);
        ac_init(a, PLANE_A10, ap.x, ap.z, ap.hdg);   /* engines running, for the pictures */
        static Town t[300];
        int n = town_list(ap.x, ap.z, 50000, t, 300), kinds[4] = {0, 0, 0, 0};
        for (int i = 0; i < n; i++) kinds[t[i].kind]++;
        printf("  %s: %d villages, %d towns, %d cities within 50 km of the base\n", mn, kinds[TOWN_VILLAGE], kinds[TOWN_TOWN], kinds[TOWN_CITY]);
        CHECK(kinds[TOWN_VILLAGE] >= 10 && kinds[TOWN_TOWN] >= 2 && kinds[TOWN_CITY] >= 1,
              "%s should have villages, towns and a city near the base (%d %d %d)", mn, kinds[TOWN_VILLAGE], kinds[TOWN_TOWN], kinds[TOWN_CITY]);
        /* every place and every building on dry land, off airfields, out of the base's way */
        int wet = 0, on_field = 0, buildings = 0, big = 0;
        double rd[4], sq[4];
        airport_base_road(&ap, rd);
        airport_base_square(&ap, sq);
        for (int i = 0; i < n && i < 60; i++) {
            if (world_is_water(t[i].x, t[i].z)) wet++;
            CHECK(world_dist(t[i].x, t[i].z, ap.x, ap.z) > 5000, "%s: %s is too close to the main base", mn, t[i].name);
            int nb;
            const TownBuilding *b = town_buildings(&t[i], &nb);
            buildings += nb;
            if (t[i].kind == TOWN_VILLAGE) CHECK(nb >= 5 && nb <= 20, "%s: village %s should have 5 to 20 houses (%d)", mn, t[i].name, nb);
            if (t[i].kind == TOWN_TOWN && nb >= 30) big++;
            for (int k = 0; k < nb; k++) {
                double x = t[i].x + b[k].x, z = t[i].z + b[k].z;
                Airport f;
                if (world_height(x, z) < 1) wet++;
                if (airport_at(x, z, &f)) on_field++;
            }
        }
        CHECK(wet == 0, "%s: no town or building should stand in the water (%d)", mn, wet);
        CHECK(on_field == 0, "%s: no building should stand on an airfield (%d)", mn, on_field);
        CHECK(big >= 1, "%s: at least one town should have 30 or more buildings", mn);
        /* the roads: plenty of them, all on dry land, never across the runway, taxiway or apron */
        static RoadSeg rs[6000];
        int nr = roads_collect(ap.x - 40000, ap.z - 40000, ap.x + 40000, ap.z + 40000, rs, 6000);
        double km = 0;
        int road_wet = 0, road_field = 0;
        for (int i = 0; i < nr; i++) {
            double L = seg_len(&rs[i]);
            km += L / 1000;
            for (double d = 0; d <= L; d += 20) {
                double x = rs[i].x0 + (rs[i].x1 - rs[i].x0) * d / fmax(L, 1), z = rs[i].z0 + (rs[i].z1 - rs[i].z0) * d / fmax(L, 1);
                if (world_height(x, z) < 0.5) road_wet++;
                double al, ac;
                airport_local(&ap, x, z, &al, &ac);
                if (fabs(al) < ap.len / 2 + 60 && ac > -ap.width / 2 - 40 && ac < airport_apron_far(&ap) + 5) road_field++;
            }
        }
        printf("  %s: %d road pieces, %.0f km of road within 40 km; %d buildings in the 60 nearest places\n", mn, nr, km, buildings);
        CHECK(km > 150, "%s should have a network of roads (%.0f km)", mn, km);
        CHECK(road_wet == 0, "%s: roads should stay out of the sea (%d points wet)", mn, road_wet);
        CHECK(road_field == 0, "%s: no road may cross the runway or the apron (%d points)", mn, road_field);
        double bx[40], bz[40];
        int nb = road_base_link(bx, bz, 40);
        CHECK(nb >= 3, "%s: a road should leave the main base for the nearest town (%d corners)", mn, nb);
        if (nb >= 3) {
            double al, ac;
            airport_local(&ap, bx[0], bz[0], &al, &ac);
            CHECK(fabs(ac - sq[3]) < 1 && al > sq[0] && al < sq[1], "%s: the base's road starts at the base square's far edge (%.0f %.0f)", mn, al, ac);
            Town end;
            CHECK(town_near(bx[nb - 1], bz[nb - 1], 1, &end), "%s: the base's road ends in a town", mn);
        }
        /* the war's missions sit on open ground, not in the middle of a town */
        int in_town = 0;
        for (int i = 0; i < CAMP_OFFERS; i++) if (town_near(CAMP.offer[i].x, CAMP.offer[i].z, 0, NULL)) in_town++;
        CHECK(in_town == 0, "%s: missions should be out in the open, not inside towns (%d)", mn, in_town);

        /* pictures: by day, clear */
        G.env.time = env_day(&G.env) * 86400.0 + 11.0 * 3600.0;
        G.env.mode = WX_CLEAR;
        G.set.lights = 1;
        int tw = -1, ci = -1;
        for (int i = 0; i < n; i++) {
            if (tw < 0 && t[i].kind == TOWN_TOWN) tw = i;
            if (ci < 0 && t[i].kind == TOWN_CITY) ci = i;
        }
        char name[64];
        if (tw >= 0) {
            float br = world_bearing(ap.x, ap.z, t[tw].x, t[tw].z);
            view_from(t[tw].x, t[tw].z, 700, br, 70, CAM_ORBIT);
            snprintf(name, sizeof name, "%s_town_chase", pass ? "341_coast" : "340_plains");
            snap(name);
            CHECK(scene_town_buildings_drawn() > 15, "%s: the town %s should show its buildings (%d)", mn, t[tw].name, scene_town_buildings_drawn());
            G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT; run(0.3f);
            snprintf(name, sizeof name, "%s_town_cockpit", pass ? "341_coast" : "340_plains");
            snap(name);
            /* from above: the streets, the church and the water tower */
            view_from(t[tw].x, t[tw].z, 700, br, 300, CAM_ORBIT);
            G.orbit_yaw = br + 3.14159f + 0.5f; G.orbit_pitch = 0.55f; G.orbit_dist = 60;
            run(0.2f);
            snprintf(name, sizeof name, "%s_town_above", pass ? "341_coast" : "340_plains");
            snap(name);
            G.orbit_dist = 0;
        }
        if (ci >= 0) {
            float br = world_bearing(ap.x, ap.z, t[ci].x, t[ci].z) + 0.4f;
            view_from(t[ci].x, t[ci].z, 2400, br, 260, CAM_ORBIT);
            snprintf(name, sizeof name, "%s_city", pass ? "343_coast" : "342_plains");
            snap(name);
            CHECK(scene_town_buildings_drawn() > 40, "%s: the city %s should show its blocks (%d)", mn, t[ci].name, scene_town_buildings_drawn());
            G.orbit_dist = 0;
        }
        /* low along a road, a few km out */
        int best = -1;
        for (int i = 0; i < nr; i++) {
            if (rs[i].street || seg_len(&rs[i]) < 500) continue;
            double mx = (rs[i].x0 + rs[i].x1) / 2, mz = (rs[i].z0 + rs[i].z1) / 2, d = world_dist(mx, mz, ap.x, ap.z);
            if (d < 6000 || d > 25000 || town_near(mx, mz, 400, NULL)) continue;
            best = i;
            break;
        }
        CHECK(best >= 0, "%s: there should be a long stretch of open road", mn);
        if (best >= 0) {
            const RoadSeg *r = &rs[best];
            float br = world_bearing(r->x0, r->z0, r->x1, r->z1);
            double mx = (r->x0 + r->x1) / 2, mz = (r->z0 + r->z1) / 2;
            view_from(mx, mz, 450, br, 45, CAM_CHASE);
            G.orbit_dist = 0;
            snprintf(name, sizeof name, "%s_road_low", pass ? "345_coast" : "344_plains");
            snap(name);
        }
        /* night over a town: porch lights and street lamps */
        if (tw >= 0) {
            G.env.time = env_day(&G.env) * 86400.0 + 23.0 * 3600.0;
            float br = world_bearing(ap.x, ap.z, t[tw].x, t[tw].z);
            view_from(t[tw].x, t[tw].z, 1500, br, 220, CAM_ORBIT);
            snprintf(name, sizeof name, "%s_town_night", pass ? "347_coast" : "346_plains");
            snap(name);
            G.orbit_dist = 0;
            G.env.time = env_day(&G.env) * 86400.0 + 11.0 * 3600.0;
        }
        if (!pass) {
            /* Talon Plains' mountain range: it rises east of the base, well clear of the runway */
            double px = 0, pz = 0, ph = 0;
            for (int i = 0; i < 70; i++) for (int j = -30; j <= 30; j++) {
                double x = ap.x + 20000 + i * 700, z = ap.z + j * 700, h = world_height(x, z);
                if (h > ph) { ph = h; px = x; pz = z; }
            }
            printf("  Talon Plains: highest peak %.0f m, %.0f km east of the base\n", ph, (px - ap.x) / 1000);
            CHECK(ph > 2400 && ph < 4000, "Talon Plains should have a snowy mountain range in the east (%.0f m)", ph);
            double near_hi = 0;
            for (int i = -10; i <= 10; i++) for (int j = -10; j <= 10; j++) {
                double h = world_height(ap.x + i * 800, ap.z + j * 800) - ap.elev;
                if (h > near_hi) near_hi = h;
            }
            CHECK(near_hi < 260, "the base's own 8 km should stay low and gentle (%.0f m above the runway)", near_hi);
            view_from(px, pz, 9000, 1.5708f + 0.2f, 0, CAM_CHASE);
            G.orbit_dist = 0;
            a->y = ph + 100;
            if (a->y < world_height(a->x, a->z) + 300) a->y = world_height(a->x, a->z) + 300;
            a->ap_alt = (float)a->y;
            run(0.5f);
            snap("348_plains_mountains");
            G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT; run(0.3f);
            snap("348b_plains_mountains_cockpit");
            a->y = ph + 1200; a->ap_alt = (float)a->y;
            G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
            run(20.0f);
            CHECK(!a->crashed, "the jet should fly over the plains' mountains (%s)", a->crash_reason);
        } else {
            /* Gull Coast's green hills between the beach and the mountains */
            double hx = 0, hz = 0, hh = 0;
            for (int i = 0; i < 40; i++) for (int j = -25; j <= 25; j++) {
                double x = ap.x + 6000 + i * 400, z = ap.z + j * 800, h = world_height(x, z);
                if (h > hh && x < ap.x + 20000) { hh = h; hx = x; hz = z; }
            }
            printf("  Gull Coast: highest inland hill %.0f m\n", hh);
            CHECK(hh > 200, "Gull Coast should have hills inland, before the mountains (%.0f m)", hh);
            view_from(hx, hz, 4000, 1.5708f - 0.3f, 150, CAM_ORBIT);
            snap("349_coast_hills");
            G.orbit_dist = 0;
        }
    }
    G.set.lights = keep_lights;
    G.set.map = MAP_PLAINS;
    settings_save();
    game_new();
}

/* the war can end: take the Pact headquarters and it is won, let them reach the base and it is lost.
 * The end screen starts a new war, and a war that ended stays ended in the save */
static void mission_point(double along, double across, double *x, double *z)
{
    Airport b;
    double bx = 0, bz = 0;
    if (airport_by_id(CAMP.base_cell, &b)) { bx = b.x; bz = b.z; }
    float s = sinf(CAMP.axis), c = cosf(CAMP.axis);
    *x = bx + s * along * 1000 + c * across * 1000;
    *z = bz + c * along * 1000 - s * across * 1000;
}

static void war_end_test(const Airport *ap)
{
    static unsigned char camp[4096];
    park_at(ap);
    G.env.time = env_day(&G.env) * 86400.0 + 10.0 * 3600.0;
    CHECK(CAMP.over == WAR_ON, "the war is still going on (%d)", CAMP.over);
    float hq = campaign_hq_across();
    CHECK(hq >= -16 && hq <= 16, "the Pact headquarters is near the middle of the front (%.0f km)", hq);
    float keep[CAMP_SECTORS];
    memcpy(keep, CAMP.sector, sizeof keep);
    int day0 = CAMP.day;
    /* the briefing shows the headquarters and how far there is to go */
    for (int k = 0; k < CAMP_SECTORS; k++) CAMP.sector[k] = 47;
    G.mode = M_BRIEF; G.cursor2 = 0; run(0.1f);
    snap("189_briefing_hq");
    CHECK(fabsf(campaign_hq_to_go() - (CAMP_HQ_KM - 47)) < 0.1f, "%.0f km to go to the headquarters", campaign_hq_to_go());
    G.mode = M_FLY;

    /* a won mission next to the headquarters, with the front one km short of it: the war is won */
    for (int k = 0; k < CAMP_SECTORS; k++) CAMP.sector[k] = CAMP_HQ_KM - 1;
    campaign_set_offer(0, MIS_CAS);
    campaign_pick(0);
    campaign_start();
    mission_point(CAMP_HQ_KM - 4, hq, &CAMP.m.x, &CAMP.m.z);
    CAMP.state = CS_DONE;
    campaign_debrief_begin();
    G.mode = M_DEBRIEF; run(0.1f);
    CHECK(CAMP.end_now == WAR_WON, "pushing the front onto the headquarters wins the war (%d)", CAMP.end_now);
    snap("190_debrief_war_won");
    press(BTN_CROSS); run(0.2f);
    CHECK(G.mode == M_WAREND && CAMP.over == WAR_WON, "after the debrief comes the end screen (mode %d, over %d)", G.mode, CAMP.over);
    snap("191_war_won");
    /* kept in the save: loading the game shows the end screen again */
    game_save();
    CHECK(game_load() && G.mode == M_WAREND && CAMP.over == WAR_WON, "a won war loads as won (mode %d, over %d)", G.mode, CAMP.over);
    /* an older campaign.bin (version 4, before the war could end) still loads, as a war going on */
    long n = file_get("campaign.bin", camp, sizeof camp);
    unsigned v4 = 4;
    memcpy(camp + 4, &v4, 4);
    file_put("campaign.bin", camp, n - 4);
    campaign_load();
    CHECK(CAMP.over == WAR_ON && CAMP.day == day0 + 1, "an old war file loads, still going on (over %d, day %d)", CAMP.over, CAMP.day);
    unsigned v5 = 5;
    memcpy(camp + 4, &v5, 4);
    file_put("campaign.bin", camp, n);
    campaign_load();
    CHECK(CAMP.over == WAR_WON, "and the new file is still won (%d)", CAMP.over);
    /* Start a new war: same base and world, day 1 */
    G.mode = M_WAREND; G.cursor2 = 0;
    press(BTN_CROSS); run(0.2f);
    CHECK(G.mode == M_FLY && CAMP.over == WAR_ON && CAMP.day == 1 && CAMP.sorties == 0, "a new war starts on day 1 (mode %d, day %d)", G.mode, CAMP.day);
    CHECK(G.ac.eng_state[0] == SYS_OFF && G.ac.apu_state == SYS_OFF && !panels_dc(&G.ac), "the new war's jet is cold and dark too");
    CHECK(campaign_hq_across() == hq, "the headquarters stays in the same place for the same base");

    /* a failed mission at the base's doorstep, with the Pact one km short of it: the war is lost */
    for (int k = 0; k < CAMP_SECTORS; k++) CAMP.sector[k] = CAMP_BASE_FALLS + 1;
    campaign_set_offer(0, MIS_CAS);
    campaign_pick(0);
    campaign_start();
    mission_point(CAMP_BASE_FALLS + 3, 0, &CAMP.m.x, &CAMP.m.z);
    CAMP.state = CS_FAILED;
    snprintf(CAMP.why, sizeof CAMP.why, "The convoy got through");
    campaign_debrief_begin();
    G.mode = M_DEBRIEF; run(0.1f);
    CHECK(CAMP.end_now == WAR_LOST, "losing the fight in front of the base loses the war (%d)", CAMP.end_now);
    press(BTN_CROSS); run(0.2f);
    CHECK(G.mode == M_WAREND && CAMP.over == WAR_LOST, "the end screen for a lost war (mode %d, over %d)", G.mode, CAMP.over);
    snap("192_war_lost");
    /* Main menu, then Continue: the end screen again; then a new war */
    press(BTN_RIGHT);
    press(BTN_CROSS); run(0.2f);
    CHECK(G.mode == M_TITLE, "Main menu on the end screen goes to the main menu (mode %d)", G.mode);
    CHECK(game_load() && G.mode == M_WAREND, "Continue on a lost war shows the end screen (mode %d)", G.mode);
    tap(SCREEN_W / 2 - 250 + 120, 26 + (SCREEN_H - 52) - 70 + 22);
    run(0.2f);
    CHECK(G.mode == M_FLY && CAMP.over == WAR_ON && CAMP.day == 1, "tapping Start a new war starts one (mode %d, over %d)", G.mode, CAMP.over);
    memcpy(CAMP.sector, keep, sizeof keep);
    campaign_save();
}

/* the barracks: the campaign day starts in your room, and the bed ends it and saves */
static void barracks_test(const Airport *ap)
{
    static unsigned char camp[4096];
    const float FWD = 1.5708f;   /* facing +across, away from the runway */
    AirportBuilding br;
    double x, z, al, ac;
    CHECK(room_of(ap, BB_BARRACKS, &br), "the base has your barracks");
    park_at(ap);
    G.set.weather = WX_CLEAR; G.env.mode = WX_CLEAR;
    G.env.time = env_day(&G.env) * 86400.0 + 14.0 * 3600.0;
    /* a new war starts in your barracks room, with the Day card */
    G.set.start_in = 0;
    game_new_war();
    CHECK(G.mode == M_WALK && inside_room(ap, &br), "a new war starts in your barracks room (mode %d)", G.mode);
    airport_local(ap, G.walk_x, G.walk_z, &al, &ac);
    CHECK(ac > br.across + 8.2, "in your own room at the back, past the bunk bay (%.1f)", ac - br.across);
    CHECK(G.day_card_t > 0 && G.day_card_day == 1, "the Day 1 card shows (%.1f s, day %d)", G.day_card_t, G.day_card_day);
    airport_local(ap, G.car_x, G.car_z, &al, &ac);
    CHECK(G.car_placed && ac < br.across - br.wide / 2 - 2 && fabs(al - br.along) < 12, "the car waits outside the barracks (%.1f, %.1f)", al - br.along, ac - br.across);
    run(2.6f);
    snap("193_day_card");
    run(2.5f);
    walk_at(ap, br.along + 0.6, br.across + 8.6, FWD + 0.15f, -0.22f);
    snap("194_your_room");
    walk_at(ap, br.along + 0.4, br.across - br.wide / 2 + 1.2, FWD, -0.06f);
    snap("195_bunk_bay");
    /* in through the front door, and through the doorway to your room */
    walk_at(ap, br.along, br.across - br.wide / 2 - 3, FWD, 0);
    in.ly = -1; run(2.0f); in.ly = 0;
    CHECK(inside_room(ap, &br), "walking through the barracks door takes you inside");
    walk_at(ap, br.along, br.across + 4, FWD, 0);
    in.ly = -1; run(2.0f); in.ly = 0;
    airport_local(ap, G.walk_x, G.walk_z, &al, &ac);
    CHECK(ac > br.across + 8.2, "through the doorway into your room (%.1f)", ac - br.across);
    walk_at(ap, br.along + 3.5, br.across + 4, FWD, 0);
    in.ly = -1; run(2.0f); in.ly = 0;
    airport_local(ap, G.walk_x, G.walk_z, &al, &ac);
    CHECK(ac < br.across + 7.9, "the wall beside the doorway stops you (%.1f)", ac - br.across);
    /* the bed: not while a sortie is on */
    rooms_spot(ap, 9, &x, &z);
    G.walk_x = x; G.walk_z = z; run(0.3f);
    CHECK(G.walk_target == WT_BED && strstr(G.walk_prompt, "Sleep"), "at the bed X sleeps (target %d, '%s')", G.walk_target, G.walk_prompt);
    for (int i = 0; i < MAX_TOASTS; i++) G.toast[i].t = 0;
    double t0 = G.env.time;
    CAMP.state = CS_ACTIVE;
    press(BTN_CROSS);
    CHECK(toast_has("Not yet") && fabs(G.env.time - t0) < 5, "no sleeping with a sortie on");
    CAMP.state = CS_NONE;
    /* sleep: the next morning, the jet cold and dark, saved */
    G.ac.eng_state[0] = G.ac.eng_state[1] = SYS_RUN;
    panels_all_normal();
    int day = CAMP.day;
    press(BTN_CROSS);
    float hr = env_hour(&G.env);
    CHECK(hr > 5.4f && hr < 5.6f && G.env.time > t0, "sleeping wakes you at 05:30 the next day (%.2f)", hr);
    CHECK(CAMP.day == day && CAMP.slept_day == day, "the first sleep after a new war is still day %d (day %d, slept %d)", day, CAMP.day, CAMP.slept_day);
    CHECK(G.ac.eng_state[0] == SYS_OFF && !panels_dc(&G.ac), "overnight the jet goes cold and dark");
    CHECK(toast_has("Good morning") && G.day_card_t > 4, "good morning, with the Day card");
    run(2.6f);
    snap("196_morning");
    /* sleeping again without flying: a day off, with new missions */
    press(BTN_CROSS);
    CHECK(CAMP.day == day + 1 && CAMP.slept_day == day + 1 && toast_has("A day off"), "a second sleep without flying is a day off (day %d)", CAMP.day);
    CHECK(G.day_card_day == day + 1, "the card says Day %d (%d)", day + 1, G.day_card_day);
    /* Continue puts you back in your room */
    G.mode = M_TITLE;
    CHECK(game_load() && G.mode == M_WALK && inside_room(ap, &br) && CAMP.slept_day == day + 1, "Continue wakes you in the barracks (mode %d)", G.mode);
    /* a campaign.bin from before the barracks (version 5) still loads: not slept yet */
    long n = file_get("campaign.bin", camp, sizeof camp);
    unsigned v5 = 5;
    memcpy(camp + 4, &v5, 4);
    file_put("campaign.bin", camp, n - 4);
    campaign_load();
    CHECK(CAMP.day == day + 1 && CAMP.slept_day == 0, "an older war file loads, not slept yet (day %d, slept %d)", CAMP.day, CAMP.slept_day);
    campaign_save();
    /* the pause menu still skips to the cockpit */
    G.mode = M_WALK; G.back_mode = M_FLY;
    press(BTN_START);
    CHECK(G.mode == M_PAUSE && find_pause("Back to the cockpit"), "the pause menu has Back to the cockpit");
    press(BTN_CROSS); run(0.2f);
    CHECK(G.mode == M_FLY, "Back to the cockpit puts you in the jet (mode %d)", G.mode);
    /* Settings > Start the day in > The cockpit: Continue starts in the jet */
    G.set.start_in = 1;
    G.mode = M_TITLE;
    CHECK(game_load() && G.mode == M_FLY, "with the cockpit setting Continue starts in the jet (mode %d)", G.mode);
    park_at(ap);
    G.mode = M_FLY;
    run(0.2f);
}

/* the Base Exchange: walk in, buy a helmet and nose art with campaign points, see them on the jet */
/* a picture of flyer i from your cockpit: the jet sits back metres behind it, side to its right and
   up above it, flying its way, and you look over at it */
static void flyer_photo(int i, double side, double back, double up, const char *name)
{
    FlyerInfo f;
    if (!flyers_info(i, &f)) return;
    float s = sinf(f.hdg), c = cosf(f.hdg);
    double x = f.x + c * side - s * back, z = f.z - s * side - c * back;
    fly_at(x, z, f.y + up - world_height(x, z), x + s * 3000, z + c * 3000, fmaxf(f.speed, 60));
    G.ac.y = f.y + up;
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    double d = hypot(side, back);
    G.look_yaw = 0;   /* straight out through the front glass, over the HUD */
    G.look_pitch = (float)atan2(-up, d) + 0.1f;   /* the head sits looking a little down over the panel */
    clear_toasts();
    frame(); frame();
    snap(name);
    G.look_yaw = 0; G.look_pitch = 0;
}

/* ---- the tower: hold short, runway warnings, the guided approach in fog, go-arounds ---- */

static char tw_heard[64][120];
static int tw_n;
static char tw_last[120];
/* note every new tower line */
static void tower_listen(void)
{
    if (CAMP.radio[0].t > 0 && strstr(CAMP.radio[0].who, "Tower") && strcmp(CAMP.radio[0].text, tw_last)) {
        snprintf(tw_last, sizeof tw_last, "%s", CAMP.radio[0].text);
        if (tw_n < 64) snprintf(tw_heard[tw_n++], 120, "%s", tw_last);
    }
}
static void tower_forget(void) { tw_n = 0; tw_last[0] = 0; }
static int tower_heard(const char *text)
{
    for (int i = 0; i < tw_n; i++) if (strstr(tw_heard[i], text)) return 1;
    return 0;
}
static void tower_run(float secs) { for (int i = 0; i < (int)(secs * 60); i++) { frame(); tower_listen(); } }

/* hold the jet on a heading, climbing or sinking at vs, at spd (a test pilot that flies exactly) */
static void tower_hold(float hdg, float vs, float spd)
{
    Aircraft *a = &G.ac;
    a->on_ground = 0; a->park_brake = 0; a->crashed = 0;
    rot_from_hpb(a->rot, hdg, 0, 0);
    memset(a->rate, 0, sizeof a->rate);
    a->vel[0] = sinf(hdg) * spd; a->vel[1] = vs; a->vel[2] = cosf(hdg) * spd;
    a->throttle = 0.6f;
}

static void tower_engines(void)
{
    Aircraft *a = &G.ac;
    for (int e = 0; e < 2; e++) { a->eng_state[e] = SYS_RUN; a->eng_n[e] = 0.6f; a->pump[e] = 1; a->thr_cut[e] = 0; }
    a->engine_on = 1;
}

/* in the air at (r before touchdown, c right of the centre line), height above the field */
static void tower_place_air(const Airport *ap, float r, float c, double agl, float hdg_off, int gear)
{
    int dir = tower_dir() ? tower_dir() : traffic_runway_dir(ap);
    double in = fmin(300.0, ap->len * 0.15), td = -dir * (ap->len * 0.5 - in);
    double x, z;
    airport_point(ap, td - dir * r, c * dir, &x, &z);
    float land = ap->hdg + (dir < 0 ? 3.14159265f : 0);
    fly_at(x, z, 0, x + sinf(land) * 1000, z + cosf(land) * 1000, 75);
    G.ac.y = ap->elev + agl;
    G.ac.gear = gear; G.ac.gear_down = gear;
    tower_hold(land + hdg_off, 0, 75);
    G.mode = M_FLY;
}

/* ---- the squadron: named wingmen who level up, go missing and need rescuing ---- */
static int roster_fly_sortie(int offer, double x, double z)
{
    Aircraft *a = &G.ac;
    campaign_pick(offer);
    campaign_start();
    fly_at(x, z, 400, x + 5000, z, 130);
    G.mode = M_FLY;
    for (int i = 0; i < 60 * 3 && !CAMP.wing_called; i++) { fly_at(x, z, 400, x + 5000, z, 130); frame(); }
    (void)a;
    return CAMP.wing_called;
}

static void roster_test(const Airport *ap)
{
    printf("roster\n");
    (void)ap;
    G.practice = PR_NONE;
    campaign_new();
    weapons_repair();
    G.set.weather = WX_CLEAR; G.env.mode = WX_CLEAR;
    CHECK(roster_count(RS_READY) == 6, "the war should start with six pilots ready (%d)", roster_count(RS_READY));
    int vet = roster_pick();
    CHECK(vet >= 0 && roster_get(vet)->level == RL_VETERAN, "the veteran should fly with you first (%d)", vet);
    CHECK(roster_level_for(0) == RL_ROOKIE && roster_level_for(5) == RL_WINGMAN && roster_level_for(14) == RL_VETERAN && roster_level_for(28) == RL_ACE,
          "experience should give the levels in order");

    /* the squadron page from the briefing */
    G.back_mode = M_FLY; G.mode = M_BRIEF; G.cursor2 = 0; run(0.1f);
    press(BTN_SELECT); run(0.1f);
    clear_toasts(); frame();
    snap("175_squadron");
    press(BTN_DOWN); run(0.05f);
    press(BTN_CROSS); run(0.05f);
    CHECK(roster_pick() != vet && roster_pick() >= 0, "X on another pilot should pick them (%d)", roster_pick());
    roster_set_pick(vet);
    press(BTN_CIRCLE); run(0.05f);
    clear_toasts(); frame();
    snap("175b_briefing_wingman");
    G.mode = M_FLY;

    /* the furthest offer is over the enemy's side: the wingman goes down there */
    int far = 0;
    double best = 0;
    for (int k = 0; k < CAMP_OFFERS; k++) {
        double d = world_dist(ap->x, ap->z, CAMP.offer[k].x, CAMP.offer[k].z);
        if (d > best) { best = d; far = k; }
    }
    double dx = CAMP.offer[far].x, dz = CAMP.offer[far].z;
    CHECK(roster_fly_sortie(far, dx, dz), "the wingman should join after take-off");
    {
        int heard = 0;
        for (int k = 0; k < CAMP_RADIO; k++) heard |= strstr(CAMP.radio[k].text, roster_get(vet)->call) != NULL;
        CHECK(heard, "the wingman should give their callsign on the radio (%s | %s | %s)", CAMP.radio[0].text, CAMP.radio[1].text, CAMP.radio[2].text);
    }
    weapons_wing_shot_down();
    run(0.5f);
    campaign_debrief_begin();
    CHECK(CAMP.wing_lost && CAMP.wing_pilot == vet, "the debrief should know the wingman was lost (%d %d)", CAMP.wing_lost, CAMP.wing_pilot);
    G.mode = M_DEBRIEF; run(0.1f);
    clear_toasts(); frame();
    snap("176_debrief_wingman_down");
    campaign_finish();
    G.mode = M_FLY;
    CHECK(roster_get(vet)->state == RS_MISSING, "the lost wingman should be missing (%d)", roster_get(vet)->state);
    CHECK(roster_pick() >= 0 && roster_pick() != vet, "another pilot should take the wingman's place (%d)", roster_pick());
    int slot = -1;
    for (int k = 0; k < CAMP_OFFERS; k++) if (roster_rescue_for(k) == vet) slot = k;
    CHECK(slot >= 0 && CAMP.offer[slot].type == MIS_CSAR, "a rescue for the missing pilot should be on the board (%d)", slot);
    if (slot >= 0) {
        char lines[8][96];
        int n = campaign_brief(&CAMP.offer[slot], lines, 8);
        CHECK(n > 0 && strstr(lines[0], roster_get(vet)->call), "the rescue briefing should name the pilot (%s)", n > 0 ? lines[0] : "");
        CHECK(world_dist(CAMP.offer[slot].x, CAMP.offer[slot].z, dx, dz) < 4000, "the rescue should be where the wingman came down (%.0f m)",
              world_dist(CAMP.offer[slot].x, CAMP.offer[slot].z, dx, dz));
        G.mode = M_BRIEF; G.cursor2 = slot; run(0.1f);
        clear_toasts(); frame();
    snap("177_briefing_rescue");
        G.mode = M_FLY;
        /* fly the rescue and bring the pilot home */
        campaign_pick(slot);
        CHECK(CAMP.rescue_who == vet, "the rescue should be for the missing pilot (%d)", CAMP.rescue_who);
        campaign_start();
        {
            int heard = 0;
            for (int k = 0; k < CAMP_RADIO; k++) heard |= strstr(CAMP.radio[k].text, roster_get(vet)->call) != NULL;
            CHECK(heard, "Magic should name the downed pilot (%s)", CAMP.radio[0].text);
        }
        CAMP.rescued = 1;
        CAMP.state = CS_DONE;
        campaign_debrief_begin();
        campaign_finish();
        CHECK(roster_get(vet)->state == RS_REST, "the rescued pilot should rest (%d)", roster_get(vet)->state);
        for (int k = 0; k < CAMP_OFFERS; k++) CHECK(roster_rescue_for(k) != vet, "no more rescue once they are home");
        int back = 0;
        for (int d = 0; d < 4 && !back; d++) { campaign_sleep(); campaign_sleep(); back = roster_get(vet)->state == RS_READY; }
        CHECK(back, "the rescued pilot should fly again after a couple of days (%d)", roster_get(vet)->state);
    }

    /* a rookie levels up */
    int rook = -1;
    for (int i = 0; i < ROSTER_N; i++) if (roster_get(i) && roster_get(i)->level == RL_ROOKIE && roster_get(i)->state == RS_READY) { rook = i; break; }
    CHECK(rook >= 0, "a rookie should be ready");
    if (rook >= 0) {
        roster_sortie(rook, 0, 0, 0, 0, 0, 0, CAMP.day);   /* one quiet sortie already: 2 */
        roster_set_pick(rook);
        CHECK(roster_fly_sortie(0, dx, dz), "the rookie should join after take-off");
        CAMP.state = CS_DONE;
        campaign_debrief_begin();
        CHECK(CAMP.wing_level_up == RL_WINGMAN, "a done mission brought home should make the rookie a Wingman (%d, xp +%d)", CAMP.wing_level_up, CAMP.wing_xp);
        G.mode = M_DEBRIEF; run(0.1f);
        clear_toasts(); frame();
    snap("178_debrief_level_up");
        campaign_finish();
        G.mode = M_FLY;
        CHECK(roster_get(rook)->level == RL_WINGMAN && roster_get(rook)->sorties == 2, "the rookie should now be a Wingman with 2 sorties (%d, %d)",
              roster_get(rook)->level, roster_get(rook)->sorties);
    }

    /* nobody comes: the Pact captures the missing pilot, and rookies fill the squadron */
    int lost = roster_pick();
    CHECK(roster_fly_sortie(far, dx, dz), "a wingman should join again");
    weapons_wing_shot_down();
    run(0.2f);
    campaign_debrief_begin();
    campaign_finish();
    CHECK(roster_get(lost)->state == RS_MISSING, "shot down again: missing (%d)", roster_get(lost)->state);
    for (int d = 0; d < 4; d++) { campaign_sleep(); campaign_sleep(); }
    CHECK(roster_get(lost)->state == RS_CAPTURED, "no rescue in time: captured (%d)", roster_get(lost)->state);
    for (int k = 0; k < CAMP_OFFERS; k++) CHECK(roster_rescue_for(k) != lost, "no rescue for a captured pilot");
    int able0 = roster_count(RS_READY) + roster_count(RS_REST);
    for (int i = 0; i < ROSTER_N; i++) if (roster_get(i) && roster_get(i)->state == RS_READY && i != lost) { roster_set_pick(i); break; }
    /* lose two more to bring the squadron short */
    for (int r = 0; r < 3 && roster_count(RS_READY) + roster_count(RS_REST) >= 4; r++) {
        if (roster_pick() < 0) break;
        roster_sortie(roster_pick(), 0, 0, 1, 0, dx, dz, CAMP.day);
    }
    int names0 = roster_count(RS_EMPTY);
    campaign_sleep(); campaign_sleep();
    CHECK(roster_count(RS_READY) + roster_count(RS_REST) >= 4 || roster_count(RS_EMPTY) < names0,
          "a rookie should join when the squadron runs short (able %d, was %d)", roster_count(RS_READY) + roster_count(RS_REST), able0);

    /* saved with the war */
    RPilot keep[ROSTER_N];
    for (int i = 0; i < ROSTER_N; i++) { if (roster_get(i)) keep[i] = *roster_get(i); else memset(&keep[i], 0, sizeof keep[i]); }
    int pick = roster_pick();
    campaign_save();
    roster_new(12345);
    campaign_load();
    int same = roster_pick() == pick;
    for (int i = 0; i < ROSTER_N; i++) {
        const RPilot *p = roster_get(i);
        if (!p) { same &= keep[i].state == RS_EMPTY; continue; }
        same &= p->state == keep[i].state && p->xp == keep[i].xp && !strcmp(p->call, keep[i].call) && p->sorties == keep[i].sorties;
    }
    CHECK(same, "the squadron should be saved and load again");

    /* the next war: the captured come home, everyone keeps their level */
    int lvl = roster_get(rook >= 0 ? rook : 0)->level;
    campaign_next_war();
    CHECK(roster_count(RS_CAPTURED) == 0 && roster_count(RS_MISSING) == 0, "a new war should bring the captured home (%d)", roster_count(RS_CAPTURED));
    CHECK(roster_get(rook >= 0 ? rook : 0)->level == lvl, "pilots should keep their level into the next war");
    campaign_new();
    weapons_repair();
    weapons_wing_clear();
    G.mode = M_FLY;
}


/* ---- the pilot's career: rank, medals and logbook carried from war to war ---- */
static void career_sortie(int offer, int state, int when, int sky, int crashed)
{
    CAMP.offer_when[offer] = (unsigned char)when;
    CAMP.offer_sky[offer] = (unsigned char)sky;
    campaign_pick(offer);
    campaign_start();
    run(0.2f);
    CAMP.state = state;
    CAMP.crashed = crashed;
    campaign_debrief_begin();
    campaign_finish();
    G.mode = M_FLY;
}

static void career_test(void)
{
    printf("career\n");
    G.practice = PR_NONE;
    file_gone("career.bin");
    career_clear();
    campaign_new();
    weapons_repair();
    weapons_wing_clear();
    CHECK(CAREER.wars == 0 && career_log_count() == 0 && career_war() == 1, "a new career should be empty (%d wars, %d logged)", CAREER.wars, career_log_count());
    CHECK(!strcmp(campaign_rank_name(7), "Major General") && campaign_rank_score(6) > campaign_rank_score(5), "two general ranks above Colonel");

    /* a night mission in the fog, done: logged, with the two medals for it */
    int day = CAMP.day;
    career_sortie(0, CS_DONE, WHEN_NIGHT, SKY_FOG, 0);
    CHECK(career_log_count() == 1, "the sortie should be in the logbook (%d)", career_log_count());
    const LogEntry *e = career_log_get(0);
    CHECK(e && e->war == 1 && e->day == day && e->result == 2 && e->when == WHEN_NIGHT && e->sky == SKY_FOG && e->type == CAMP.offer[0].type,
          "the logbook line should say what was flown (war %d day %d result %d)", e ? e->war : -1, e ? e->day : -1, e ? e->result : -1);
    CHECK(((CAMP.rec.medals >> 7) & 1) && ((CAMP.rec.medals >> 8) & 1), "night and fog should win the Night Hawk and All Weather medals (%x)", CAMP.rec.medals);
    CHECK(((CAREER.medals >> 7) & 1) && CAREER.medal_war[7] == 1 && CAREER.medal_day[7] == day && CAREER.medal_count[7] == 1,
          "the career should keep when the medal was won (war %d day %d x%d)", CAREER.medal_war[7], CAREER.medal_day[7], CAREER.medal_count[7]);
    /* a failed one with the jet lost */
    career_sortie(1, CS_FAILED, WHEN_DAY, SKY_CLEAR, 1);
    e = career_log_get(0);
    CHECK(career_log_count() == 2 && e && e->result == 0 && e->crashed, "a failed sortie should be logged as failed with the jet lost");
    CHECK(career_log_get(1) && career_log_get(1)->when == WHEN_NIGHT, "the newest sortie should come first");

    /* the logbook and medals are saved apart from the war, and a damaged file starts a new career */
    career_clear();
    career_load();
    CHECK(career_log_count() == 2 && ((CAREER.medals >> 7) & 1), "the career should load again (%d logged)", career_log_count());
    {
        static unsigned char good[sizeof(Career) + 64], bad[sizeof(Career) + 64];
        long n = file_get("career.bin", good, sizeof good);
        CHECK(n > 8, "career.bin should be written (%ld)", n);
        memcpy(bad, good, n > 0 ? n : 0);
        for (long i = 8; i < n; i += 7) bad[i] ^= 0xA5;
        file_put("career.bin", bad, n);
        career_load();
        CHECK(career_log_count() == 0 || career_log_count() == 2, "a damaged career.bin should not load as nonsense (%d)", career_log_count());
        file_put("career.bin", bad, n / 3);
        career_load();
        CHECK(career_log_count() == 0, "a cut-short career.bin should start a new career");
        file_put("career.bin", good, n);
        career_load();
        CHECK(career_log_count() == 2, "the good career.bin should load again");
    }

    /* the next war: the score goes into the career, and the rank goes on */
    int score = CAMP.score, sorties = CAMP.sorties;
    campaign_next_war();
    CHECK(CAREER.wars == 1 && CAREER.score == score && CAREER.sorties == sorties && career_war() == 2,
          "the war should be banked into the career (%d wars, score %d of %d, %d sorties)", CAREER.wars, CAREER.score, score, CAREER.sorties);
    CHECK(CAMP.score == 0 && campaign_career_score() == score, "the new war starts at 0 but the rank keeps the old score");
    CHECK(career_log_count() == 2, "the logbook should go on into the next war");
    /* promotions count the whole career */
    CAREER.score = campaign_rank_score(6) - 100;
    CAMP.offer_when[0] = WHEN_DAY; CAMP.offer_sky[0] = SKY_CLEAR;
    campaign_pick(0);
    campaign_start();
    run(0.2f);
    CAMP.state = CS_DONE;
    campaign_debrief_begin();
    CHECK(CAMP.rank_up == 6, "a done mission over the line should make a Brigadier General (%d)", CAMP.rank_up);
    G.mode = M_DEBRIEF; run(0.1f);
    clear_toasts(); frame();
    snap("179_debrief_general");
    campaign_finish();
    G.mode = M_FLY;
    CHECK(career_log_get(0) && career_log_get(0)->war == 2, "a sortie in the second war should say war 2");
    /* more lines for the logbook picture */
    static const char *wing[6] = {"Hawk", "Bones", "", "Viper", "Rook", "Hawk"};
    for (int i = 0; i < 14; i++) {
        LogEntry l;
        memset(&l, 0, sizeof l);
        l.war = (short)(i < 8 ? 1 : 2); l.day = (short)(2 + i % 8);
        l.type = (unsigned char)(i % MIS_TYPES); l.result = (unsigned char)((i * 5 + 2) % 3); l.when = (unsigned char)(i % WHEN_COUNT); l.sky = (unsigned char)((i / 2) % SKY_COUNT);
        l.kills = (short)(i % 5); l.migs = (short)(i == 4); l.score = (short)(l.result == 2 ? 700 + i * 30 : l.result ? 200 : -300); l.mins = (short)(18 + i);
        snprintf(l.wing, sizeof l.wing, "%s", wing[i % 6]);
        l.wing_state = (unsigned char)(l.wing[0] ? (i == 3 ? LW_LOST : i == 7 ? LW_HURT : LW_HOME) : LW_NONE);
        career_log(&l);
    }
    career_medals(1u << 0 | 1u << 1 | 1u << 7, 4);
    CHECK(CAREER.medal_count[7] == 2 && CAREER.medal_war[7] == 1, "a medal won again should count twice and keep the first date");

    /* the three pages of the pilot record */
    G.back_mode = M_FLY; G.mode = M_BRIEF; G.cursor2 = 0; run(0.1f);
    clear_toasts(); frame();
    snap("180_briefing_rank");
    press(BTN_TRIANGLE); run(0.1f);
    clear_toasts(); frame();
    snap("181_record_this_war");
    press(BTN_R); run(0.05f);
    clear_toasts(); frame();
    snap("182_record_career");
    press(BTN_R); run(0.05f);
    clear_toasts(); frame();
    snap("183_logbook");
    press(BTN_DOWN); run(0.05f);
    press(BTN_DOWN); run(0.05f);
    press(BTN_TRIANGLE); run(0.05f);
    CHECK(G.mode == M_BRIEF, "triangle should close the record (%d)", G.mode);
    press(BTN_TRIANGLE); run(0.05f);
    press(BTN_L); run(0.05f);
    press(BTN_CIRCLE); run(0.05f);
    G.mode = M_FLY;
    /* every rank's insignia draws */
    soft_draw = 1;
    for (int r = 0; r < CAMP_RANKS; r++) campaign_insignia(100, 100, 30, r);
    soft_draw = 0;

    career_clear();
    file_gone("career.bin");
    campaign_new();
    weapons_repair();
    weapons_wing_clear();
}

/* ---- the war map: pick a sector, and the Pact attacks where we are weak ---- */
static void warmap_test(void)
{
    printf("war map\n");
    G.practice = PR_NONE;
    campaign_new();
    weapons_repair();
    weapons_wing_clear();
    CHECK(CAMP.atk_sector >= 1 && CAMP.atk_sector <= CAMP_SECTORS - 2 && (CAMP.atk_day == 2 || CAMP.atk_day == 3) && CAMP.focus == -1,
          "a new war should plan a Pact attack in a middle sector for day 2 or 3 (sector %d, day %d)", CAMP.atk_sector, CAMP.atk_day);

    /* asking ops for one sector puts the missions there */
    campaign_set_focus(6);
    CHECK(CAMP.focus == 6, "the focus should be sector G");
    for (int i = 1; i < CAMP_OFFERS; i++)
        CHECK(campaign_sector_of(&CAMP.offer[i]) == 6, "offer %d should be in sector G (%s)", i + 1, campaign_sector_name(campaign_sector_of(&CAMP.offer[i])));
    Mission keep = CAMP.offer[1];
    campaign_set_focus(2);
    campaign_set_focus(6);
    CHECK(CAMP.offer[1].type == keep.type && fabs(CAMP.offer[1].x - keep.x) < 1 && fabs(CAMP.offer[1].z - keep.z) < 1,
          "going back to a sector should give the same missions");

    /* a day off on the day of an attack: the line falls back there, and the next one goes where we are weakest */
    for (int k = 0; k < CAMP_SECTORS; k++) { CAMP.sector[k] = 32; CAMP.flown_day[k] = CAMP.day; }
    CAMP.sector[2] = 19;
    CAMP.atk_sector = 6; CAMP.atk_day = CAMP.day; CAMP.atk_power = 6;
    float was = CAMP.sector[6];
    int day = CAMP.day;
    campaign_sleep(); campaign_sleep();
    CHECK(CAMP.day == day + 1 && CAMP.sector[6] < was - 5, "an attack nobody stops should push the line back (%.1f -> %.1f)", was, CAMP.sector[6]);
    CHECK(CAMP.sector[5] < 32 && CAMP.sector[3] > 31.9f, "the sectors beside it give a little, the rest hold (%.1f %.1f)", CAMP.sector[5], CAMP.sector[3]);
    CHECK(CAMP.atk_sector == 2 && CAMP.atk_day > CAMP.day, "the next attack should be where our line is furthest back (sector %s, day %d)",
          campaign_sector_name(CAMP.atk_sector), CAMP.atk_day);
    /* a day off never loses the base by itself */
    for (int k = 0; k < CAMP_SECTORS; k++) CAMP.sector[k] = CAMP_BASE_FALLS + 3;
    CAMP.atk_sector = 4; CAMP.atk_day = CAMP.day; CAMP.atk_power = 9;
    campaign_sleep(); campaign_sleep();
    CHECK(CAMP.sector[4] >= CAMP_BASE_FALLS + 1.4f && !CAMP.over, "a day off should not lose the base (%.1f)", CAMP.sector[4]);
    for (int k = 0; k < CAMP_SECTORS; k++) CAMP.sector[k] = 32;
    CAMP.front_km = 32;

    /* the attack is today: close air support goes there, and a done mission stops it */
    CAMP.atk_sector = 3; CAMP.atk_day = CAMP.day; CAMP.atk_power = 7;
    campaign_set_focus(-1);
    CHECK(CAMP.offer[0].type == MIS_CAS && campaign_sector_of(&CAMP.offer[0]) == 3, "the close air support should be where the attack is (%s)",
          campaign_sector_name(campaign_sector_of(&CAMP.offer[0])));
    G.back_mode = M_FLY; G.mode = M_BRIEF; G.cursor2 = 0; run(0.1f);
    clear_toasts(); frame();
    snap("184_briefing_attack_today");
    press(BTN_R); run(0.05f);
    CHECK(CAMP.focus == 0, "R should pick sector A (%d)", CAMP.focus);
    press(BTN_L); press(BTN_L); run(0.05f);
    CHECK(CAMP.focus == CAMP_SECTORS - 1, "L should go round to sector I (%d)", CAMP.focus);
    press(BTN_R); run(0.05f);
    CHECK(CAMP.focus == -1, "R past I should be all sectors again (%d)", CAMP.focus);
    G.mode = M_FLY;
    float before = CAMP.sector[3];
    campaign_pick(0);
    campaign_start();
    run(0.2f);
    CAMP.state = CS_DONE;
    campaign_debrief_begin();
    CHECK(CAMP.atk_result == 1 && CAMP.front_after[3] > before, "a done mission there should stop the attack (%d, %.1f -> %.1f)", CAMP.atk_result, before, CAMP.front_after[3]);
    G.mode = M_DEBRIEF; run(0.1f);
    clear_toasts(); frame();
    snap("185_debrief_attack_stopped");
    campaign_finish();
    G.mode = M_FLY;
    CHECK(CAMP.flown_day[3] == CAMP.day - 1, "the sector should know you flew there (%d)", CAMP.flown_day[3]);
    CHECK(CAMP.atk_sector >= 0 && CAMP.atk_day > CAMP.day - 1, "the Pact should plan the next attack");

    /* flying somewhere else on the day: it breaks through */
    for (int k = 0; k < CAMP_SECTORS; k++) CAMP.sector[k] = 32;
    CAMP.atk_sector = 2; CAMP.atk_day = CAMP.day; CAMP.atk_power = 7;
    campaign_set_focus(6);
    before = CAMP.sector[2];
    campaign_pick(1);
    campaign_start();
    run(0.2f);
    CAMP.state = CS_DONE;
    campaign_debrief_begin();
    CHECK(CAMP.atk_result == 3 && CAMP.front_after[2] < before - 3, "an attack nobody fights should break through (%d, %.1f -> %.1f)",
          CAMP.atk_result, before, CAMP.front_after[2]);
    G.mode = M_DEBRIEF; run(0.1f);
    clear_toasts(); frame();
    snap("186_debrief_breakthrough");
    campaign_finish();
    G.mode = M_FLY;

    /* kept in the save */
    int fo = CAMP.focus, as = CAMP.atk_sector, ad = CAMP.atk_day;
    campaign_save();
    CAMP.focus = -1; CAMP.atk_sector = -1;
    campaign_load();
    CHECK(CAMP.focus == fo && CAMP.atk_sector == as && CAMP.atk_day == ad, "the sector and the next attack should be saved (%d %d %d)", CAMP.focus, CAMP.atk_sector, CAMP.atk_day);
    G.mode = M_BRIEF; G.cursor2 = 1; run(0.1f);
    clear_toasts(); frame();
    snap("187_briefing_sector");
    G.mode = M_FLY;
    campaign_new();
    weapons_repair();
    weapons_wing_clear();
}

static void tower_test(const Airport *ap)
{
    Aircraft *a = &G.ac;
    printf("tower\n");
    campaign_abort();
    weapons_repair();
    migs_reset();
    G.set.weather = WX_CLEAR; G.env.mode = WX_CLEAR;
    G.env.time = env_day(&G.env) * 86400.0 + 14.0 * 3600.0;
    G.set.traffic = 1; G.set.flyers = 0;
    G.mode = M_FLY; G.back_mode = M_FLY;
    double A = -ap->len / 2;
    int dir = traffic_runway_dir(ap);
    /* waiting at the end of the runway you take off from, off to the side */
    place_jet(ap, -dir * (ap->len / 2 - 120), -85, 0);
    panels_all_normal();
    tower_engines();
    traffic_reset();
    radio_reset();
    for (int i = 0; i < CAMP_RADIO; i++) CAMP.radio[i].t = 0;
    tower_forget();
    run(1);
    CHECK(tower_clearance() == TC_NONE, "the tower has told you nothing yet");

    /* another jet on final: hold short, then the tower calls you when it's down and off */
    traffic_force(2, TJ_FINAL);
    TrafficJet t;
    for (int k = 0; k < 200 && traffic_jet(2, &t) && t.dist_td > 7000; k++) traffic_skip(0.5f);
    CHECK(traffic_runway_user() == 2, "jet 3 is coming in to land (%.0f m out)", t.dist_td);
    CHECK(radio_send(RS_TOWER, 2), "ready for take-off");
    tower_run(2.5f);
    CHECK(tower_heard("hold short") && tower_clearance() == TC_HOLD, "the tower makes you hold short for the jet on final (%s)", tw_last);
    {
        int k;
        for (k = 0; k < 240 && tower_clearance() == TC_HOLD; k++) tower_run(1);
        printf("  held short %d s\n", k);
    }
    CHECK(tower_clearance() == TC_TAKEOFF && tower_heard("cleared for take-off"), "once the runway is free the tower clears you (%s)", tw_last);
    CHECK(traffic_runway_user() < 0 || traffic_giving_way() > 0, "and the others give way");
    CHECK(tower_heard("cleared to land"), "you hear the tower clear the other jet to land");

    /* rolling onto the runway without asking while a jet is landing */
    tower_reset();
    traffic_force(3, TJ_FINAL);
    for (int k = 0; k < 200 && traffic_jet(3, &t) && t.dist_td > 6000; k++) traffic_skip(0.5f);
    place_jet(ap, -dir * (ap->len / 2 - 120), -85, 0);
    tower_engines();
    radio_send(RS_TOWER, 1);
    tower_run(2.5f);
    CHECK(tower_clearance() == TC_TAXI && tower_heard("taxi to runway"), "cleared to taxi and hold short (%s)", tw_last);
    tower_forget();
    {
        double x, z;
        airport_point(ap, -dir * (ap->len / 2 - 120), 0, &x, &z);
        a->x = x; a->z = z;
        a->vel[0] = sinf(a->heading) * 5; a->vel[2] = cosf(a->heading) * 5;
        a->park_brake = 0;
    }
    tower_run(1.5f);
    CHECK(tower_heard("without clearance"), "the tower warns you're on the runway without clearance (%s)", tw_last);

    /* in the air, a visual approach in clear weather: cleared to land once lined up on final */
    G.set.traffic = 0;
    traffic_reset();
    tower_reset();
    tower_forget();
    tower_place_air(ap, 8000, 4000, 900, 0.6f, 0);
    tower_run(0.3f);
    CHECK(radio_send(RS_TOWER, 3), "inbound for landing");
    tower_run(5);
    CHECK(tower_clearance() == TC_INBOUND && tower_heard("of the field"), "the tower answers the inbound call (%s)", tw_last);
    CHECK(!tower_heard("guided approach"), "no guided approach offered in clear weather");
    CHECK(!strcmp(radio_call_name(RS_TOWER, 3), "Request guided approach"), "the landing row now asks for a guided approach (%s)", radio_call_name(RS_TOWER, 3));
    tower_place_air(ap, 6000, 20, 330, 0, 1);
    tower_run(1);
    CHECK(tower_clearance() == TC_LAND && tower_heard("cleared to land"), "lined up on final with the gear down: cleared to land (%s)", tw_last);
    /* down on the runway, slowed to a taxi */
    {
        place_jet(ap, -dir * (ap->len / 2 - 900), 0, dir < 0 ? 3.14159265f : 0);
        a->park_brake = 0;
        float h = a->heading;
        a->vel[0] = sinf(h) * 15; a->vel[2] = cosf(h) * 15;
        tower_run(1.5f);
        CHECK(tower_heard("welcome home") && tower_clearance() == TC_NONE, "after landing: welcome home, taxi to parking (%s)", tw_last);
    }

    /* fog: the tower offers a guided approach, then talks you down */
    G.set.weather = WX_FOG; G.env.mode = WX_FOG;
    G.env.time = env_day(&G.env) * 86400.0 + 11.0 * 3600.0;
    tower_reset();
    tower_forget();
    tower_place_air(ap, 8000, 4000, 1200, 0.5f, 0);
    tower_run(0.5f);
    CHECK(tower_bad_weather(), "fog counts as bad weather (fog %.2f)", env_fog(&G.env, a->x, a->z));
    radio_send(RS_TOWER, 3);
    tower_run(6);
    CHECK(tower_heard("guided approach"), "in fog the tower offers a guided approach (%s)", tw_last);
    /* further out, where another field is nearer: the same tower keeps you */
    tower_place_air(ap, 24000, -7000, 1200, 0.5f, 0);
    tower_run(0.2f);
    {
        char nm[32];
        Airport o;
        CHECK(radio_tower(&o, nm, sizeof nm) && o.cell == ap->cell, "the tower bringing you in stays the one you talk to (%s)", nm);
    }
    CHECK(radio_send(RS_TOWER, 3), "ask for the guided approach");
    tower_run(2.5f);
    CHECK(tower_clearance() == TC_GUIDED && tower_heard("radar contact"), "the tower has you on radar (%s)", tw_last);
    TowerGuide g;
    CHECK(tower_guide(&g) && g.dist_td > 20000, "the box knows how far out you are (%.0f m)", g.dist_td);
    {
        float hd = a->heading, vs = 0;
        int geared = 0, shot = 0, k;
        float worst_c = 0;
        for (k = 0; k < 60 * 700 && tower_clearance() == TC_GUIDED; k++) {
            if (!tower_guide(&g)) break;
            /* the test pilot: turn toward the wanted heading at 3 degrees a second, climb or sink toward the wanted height */
            float e = remainderf(g.hdg_want - hd, 6.2831853f);
            hd += fmaxf(-0.0524f / 60, fminf(0.0524f / 60, e));
            float want_vs = (g.on_final ? -75 * 0.05241f : 0) - g.glide * 0.15f;
            want_vs = fmaxf(-10, fminf(10, want_vs));
            vs += fmaxf(-0.05f, fminf(0.05f, want_vs - vs));
            if (!geared && tower_heard("gear")) { a->gear = 1; a->gear_down = 1; geared = 1; }
            tower_hold(hd, vs, 75);
            frame();
            tower_listen();
            if (g.on_final && g.dist_td < 6000 && fabsf(g.course) > worst_c) worst_c = fabsf(g.course);
            if (!shot && g.dist_td < 7000) {
                shot = 1;
                G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT; look(0, 0);
                clear_toasts();
                frame(); frame();
                snap("170_tower_guided_fog");
                G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
                frame(); frame();
                snap("171_tower_guided_chase");
                G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
            }
        }
        printf("  guided approach %.0f s, %d tower lines, worst %.0f m off the centre line on final\n", k / 60.0f, tw_n, worst_c);
        for (int i = 0; i < tw_n; i++) printf("    %s\n", tw_heard[i]);
        CHECK(tower_heard("Turn ") && tower_heard("heading"), "the controller gives headings to fly");
        CHECK(tower_heard("begin descent") && tower_heard("glide path"), "and calls the glide path");
        CHECK(tower_heard("from touchdown"), "and how far to touchdown");
        CHECK(tower_heard("Check your gear"), "with the gear up it reminds you to lower it");
        CHECK(tower_heard("cleared to land"), "the tower clears you to land on the approach");
        CHECK(tower_clearance() == TC_LAND && tower_heard("decision height"), "at decision height: runway ahead, cleared to land (%d: %s)", tower_clearance(), tw_last);
        float r, c, lh;
        {
            double al, ac;
            airport_local(ap, a->x, a->z, &al, &ac);
            dir = tower_dir();
            double in = fmin(300.0, ap->len * 0.15), td = -dir * (ap->len * 0.5 - in);
            r = (float)((td - al) * dir); c = (float)(ac * dir);
            lh = remainderf(a->heading - (ap->hdg + (dir < 0 ? 3.14159265f : 0)), 6.2831853f);
        }
        CHECK(r > -200 && r < 2000 && fabsf(c) < 30 && fabsf(lh) < 0.08f, "the approach brings you to the runway (%.0f m to go, %.0f m off, %.1f deg)", r, c, lh * 57.3f);
        CHECK(a->y - ap->elev < 90 && a->y - ap->elev > 20, "low over the end of the runway (%.0f m up)", a->y - ap->elev);
        /* a few seconds more down the glide path: the runway in the fog */
        for (int k2 = 0; k2 < 60 * 9; k2++) { tower_hold(a->heading, -75 * 0.05241f, 75); frame(); }
        G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT; look(0, 0);
        clear_toasts();
        frame(); frame();
        snap("172_tower_runway_in_fog");
    }

    /* too high on a guided approach: sent around, then asked to try again */
    tower_reset();
    tower_forget();
    tower_place_air(ap, 7000, 0, 760, 0, 1);
    tower_run(0.2f);
    radio_send(RS_TOWER, 3);
    tower_run(3);
    radio_send(RS_TOWER, 3);
    tower_run(2);
    CHECK(tower_clearance() == TC_GUIDED, "a guided approach from 7 km out");
    CHECK(!strcmp(radio_call_name(RS_TOWER, 3), "Stop the guided approach"), "on one the row stops it (%s)", radio_call_name(RS_TOWER, 3));
    {
        float hd = a->heading;
        for (int k = 0; k < 60 * 120 && tower_clearance() == TC_GUIDED; k++) {
            tower_hold(hd, 0, 75);
            frame();
            tower_listen();
        }
    }
    CHECK(tower_heard("above glide path"), "staying high, the controller says you're above the glide path");
    CHECK(tower_clearance() == TC_GOAROUND && tower_heard("go around"), "too high at decision height: go around (%s)", tw_last);
    {
        float hd = a->heading;
        for (int k = 0; k < 60 * 30 && tower_clearance() == TC_GOAROUND; k++) {
            tower_hold(hd, 12, 80);
            frame();
            tower_listen();
        }
    }
    CHECK(tower_clearance() == TC_INBOUND && tower_heard("another guided approach"), "climbing out, you can ask again (%s)", tw_last);
    CHECK(!strcmp(radio_call_name(RS_TOWER, 3), "Request guided approach"), "and the row asks for one again");

    G.set.weather = WX_CLEAR; G.env.mode = WX_CLEAR;
    G.set.traffic = 1; G.set.flyers = 1;
    tower_reset();
    (void)A;
}

static void flyers_test(const Airport *ap)
{
    campaign_abort();
    migs_reset();
    G.set.flyers = 1;
    G.set.weather = WX_CLEAR;
    G.env.mode = WX_CLEAR;
    G.env.time = env_day(&G.env) * 86400.0 + 14.0 * 3600.0;
    G.mode = M_FLY; G.back_mode = M_FLY;
    place_jet(ap, -ap->len / 2 + 60, 0, 0);
    panels_all_normal();
    flyers_reset();
    frame(); frame();
    CHECK(flyers_on(), "the other aircraft should be up at the main base");
    double bx, bz; float axis;
    CHECK(flyers_anchor(&bx, &bz, &axis), "the other aircraft should fly from a base");

    static const int kind_of[FLYERS_N] = { FK_AWACS, FK_HORNET, FK_HORNET, FK_BRONCO, FK_HAWK, FK_HAWK, FK_HERC };
    FlyerInfo f[FLYERS_N], g;
    for (int i = 0; i < FLYERS_N; i++) {
        CHECK(flyers_info(i, &f[i]), "flyer %d should be there", i);
        CHECK(f[i].kind == kind_of[i], "%s should be a %d (%d)", f[i].call, kind_of[i], f[i].kind);
    }
    CHECK(f[FL_DUSTOFF1].state == FS_GROUND && f[FL_DUSTOFF1].at_base, "the Black Hawks should start on their pads");
    {   /* on the pads */
        double pal, pac;
        flyers_pad(0, &pal, &pac);
        double px, pz;
        airport_point(ap, pal, pac, &px, &pz);
        float d = (float)world_dist(px, pz, f[FL_DUSTOFF1].x, f[FL_DUSTOFF1].z);
        CHECK(d < 30, "Dustoff 1 should sit on its pad (%.0f m away)", d);
        CHECK(fabs(f[FL_DUSTOFF1].y - scene_ground(f[FL_DUSTOFF1].x, f[FL_DUSTOFF1].z)) < 3, "Dustoff 1 should sit on the ground (%.1f m up)",
              f[FL_DUSTOFF1].y - scene_ground(f[FL_DUSTOFF1].x, f[FL_DUSTOFF1].z));
        flyers_pad(1, &pal, &pac);
        traffic_photo_at(ap, pal - 10, pac - 24, pal + 25, pac, 2, "160_flyers_blackhawks_on_pads");
    }

    /* they all fly their routes */
    flyers_skip(20);
    for (int i = 0; i < FLYERS_N; i++) {
        flyers_info(i, &g);
        float d = (float)world_dist(g.x, g.z, f[i].x, f[i].z);
        if (g.kind == FK_HAWK) continue;
        CHECK(d > 600, "%s should move on its route (%.0f m in 20 s)", g.call, d);
        double agl = g.y - world_height(g.x, g.z);
        CHECK(agl > 250, "%s should be well up in the air (%.0f m)", g.call, agl);
    }
    flyers_skip(120);
    flyers_info(FL_MAGIC, &g);
    printf("  Magic at %.0f m, %.0f km from base\n", g.y, world_dist(g.x, g.z, bx, bz) / 1000);
    CHECK(g.y > 8000, "Magic should orbit high (%.0f m)", g.y);
    {
        FlyerInfo l1, l2;
        flyers_info(FL_LION1, &l1); flyers_info(FL_LION2, &l2);
        float d = (float)world_dist(l1.x, l1.z, l2.x, l2.z);
        printf("  Lion 11 at %.0f m, Lion 12 %.0f m off its wing\n", l1.y, d);
        CHECK(d < 300 && fabs(l1.y - l2.y) < 100, "Lion 12 should fly on Lion 11's wing (%.0f m, %.0f m up/down)", d, fabs(l1.y - l2.y));
        CHECK(l1.speed > 150, "the Hornets should fly fast (%.0f m/s)", l1.speed);
    }
    flyers_info(FL_NAIL, &g);
    {
        double agl = g.y - world_height(g.x, g.z);
        float d = (float)world_dist(g.x, g.z, bx, bz);
        printf("  Nail 21 %.0f km out, %.0f m above the ground\n", d / 1000, agl);
        CHECK(d > 7000, "Nail 21 should circle out near the front (%.0f km)", d / 1000);
        CHECK(agl > 700 && agl < 2200, "Nail 21 should circle low (%.0f m)", agl);
        CHECK(g.speed < 110, "the Bronco should fly slowly (%.0f m/s)", g.speed);
    }
    flyer_photo(FL_LION1, 6, 45, -9, "161_flyers_hornets");
    flyer_photo(FL_MAGIC, 10, 110, -25, "162_flyers_awacs");
    flyer_photo(FL_NAIL, 4, 30, -6, "163_flyers_bronco");
    flyer_photo(FL_HERKY, 8, 75, -16, "164_flyers_c130");
    /* at night: their lights */
    G.env.time = env_day(&G.env) * 86400.0 + 22.5 * 3600.0;
    flyer_photo(FL_LION1, 6, 45, -9, "166_flyers_hornets_night");
    G.env.time = env_day(&G.env) * 86400.0 + 14.0 * 3600.0;

    /* a Black Hawk round trip: lift off, fly to the landing zone, land, come back */
    {
        flyers_reset();
        place_jet(ap, -ap->len / 2 + 60, 0, 0);
        frame(); frame();
        int seen[6] = {0}, lz = 0, home = 0, low = 1, apart = 0;
        float t = 0;
        double lz_x = 0, lz_z = 0;
        for (; t < 1500 && !home; t += 1) {
            flyers_skip(1);
            flyers_info(FL_DUSTOFF1, &g);
            if (!seen[g.state]) printf("    %4.0f s: Dustoff 1 state %d, %.0f m up, %.1f km from base\n", t, g.state, g.y - world_height(g.x, g.z), world_dist(g.x, g.z, bx, bz) / 1000);
            seen[g.state] = 1;
            if (g.state == FS_CRUISE) {
                double agl = g.y - world_height(g.x, g.z);
                if (agl > 250) low = 0;
                FlyerInfo w;
                flyers_info(FL_DUSTOFF2, &w);
                if (world_dist(g.x, g.z, w.x, w.z) > 200) apart = 1;
                if (seen[FS_CRUISE] && !lz && world_dist(g.x, g.z, bx, bz) > 6000 && !seen[5]) {
                    seen[5] = 1;
                    flyer_photo(FL_DUSTOFF1, 4, 35, -3, "165_flyers_blackhawks_flying");
                }
            }
            if (g.state == FS_GROUND && !g.at_base && !lz) { lz = 1; lz_x = g.x; lz_z = g.z; }
            if (g.state == FS_GROUND && g.at_base && lz) home = 1;
        }
        printf("  Dustoff round trip: %.0f s, landing zone %.1f km from base\n", t, world_dist(lz_x, lz_z, bx, bz) / 1000);
        CHECK(seen[FS_LIFT] && seen[FS_CRUISE] && seen[FS_LAND], "the Black Hawks should lift off, fly and land");
        CHECK(lz, "the Black Hawks should set down at their landing zone");
        CHECK(lz && world_dist(lz_x, lz_z, bx, bz) > 5000, "the landing zone should be out toward the front");
        CHECK(home, "the Black Hawks should come home to their pads (%.0f s)", t);
        CHECK(low, "the Black Hawks should fly low");
        CHECK(!apart, "Dustoff 2 should stay with Dustoff 1");
        if (home) {
            double pal, pac, px, pz;
            flyers_pad(0, &pal, &pac);
            airport_point(ap, pal, pac, &px, &pz);
            flyers_info(FL_DUSTOFF1, &g);
            CHECK(world_dist(px, pz, g.x, g.z) < 30, "Dustoff 1 should land back on its pad (%.0f m off)", world_dist(px, pz, g.x, g.z));
        }
    }

    /* the radio */
    {
        double x, z;
        airport_point(ap, 8000, 0, &x, &z);
        double tx, tz;
        airport_point(ap, 20000, 0, &tx, &tz);
        fly_at(x, z, 1500, tx, tz, 150);
        G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
        panels_all_normal();
        frame();
        CHECK(radio_station_ok(RS_FLIGHTS), "you should be able to call the other flights");
        CHECK(radio_send(RS_FLIGHTS, 0), "the who-else-is-up call should go out");
        run(2.6f);
        CHECK(radio_said("Magic", "Lion 11"), "Magic should say where Lion flight is (%s: %s)", CAMP.radio[0].who, CAMP.radio[0].text);
        run(3);
        CHECK(radio_said("Magic", "Dustoff"), "Magic should say where the Black Hawks are");

        /* Nail 21 finds a truck 3 km off and marks it */
        int k = weapons_add_target_ex(TGT_TRUCK, G.ac.x + 2000, G.ac.z + 2200, 0, 0, 7);
        CHECK(k >= 0 && radio_send(RS_FLIGHTS, 1), "the spotter call should go out");
        run(4);
        CHECK(k >= 0 && weapons_target(k)->marked, "Nail 21 should mark the truck");
        CHECK(radio_said("Nail 21", "smoke is down"), "Nail 21 should say the smoke is down (%s: %s)", CAMP.radio[0].who, CAMP.radio[0].text);
        weapons_clear_group(7);
        weapons_clear_smoke();

        /* Lion flight covers you and shoots down a MiG */
        CHECK(radio_send(RS_FLIGHTS, 2), "the cover call should go out");
        run(3);
        flyers_info(FL_LION1, &g);
        CHECK(g.state == FS_COVER && flyers_cover() == 2, "Lion flight should come to cover you (state %d)", g.state);
        CHECK(radio_said("Lion 11", "on the way"), "Lion 11 should answer (%s: %s)", CAMP.radio[0].who, CAMP.radio[0].text);
        CHECK(!radio_send(RS_FLIGHTS, 2), "you can't ask for cover twice");
        float h = (float)atan2(tx - x, tz - z);
        flyers_place(FL_LION1, G.ac.x - sinf(h) * 3000, G.ac.y + 1000, G.ac.z - cosf(h) * 3000, h);
        migs_reset();
        migs_test_place(0, G.ac.x + sinf(h) * 6000, G.ac.y + 500, G.ac.z + cosf(h) * 6000, h + 3.14159f, 1);
        int kills = flyers_lion_kills();
        for (int i = 0; i < 60 * 25 && migs_info(0, NULL, NULL) != 6; i++) frame();
        printf("  Lion flight: %d MiG down, %.0f s of cover left\n", flyers_lion_kills() - kills, flyers_cover_left());
        CHECK(migs_info(0, NULL, NULL) == 6 && flyers_lion_kills() == kills + 1, "Lion flight should shoot down the MiG (state %d)", migs_info(0, NULL, NULL));
        CHECK(radio_said("Lion 11", "Fox two"), "Lion 11 should call the shot");
        migs_reset();
        flyers_skip(300);
        flyers_info(FL_LION1, &g);
        CHECK(g.state == FS_FLY && flyers_cover_left() <= 0, "Lion flight should go back to its patrol after a few minutes (state %d)", g.state);
    }


    /* the setting */
    G.set.flyers = 0;
    frame();
    CHECK(!flyers_on() && !flyers_info(0, &g), "turning Other aircraft off should clear the sky");
    G.set.flyers = 1;
    G.env.time = env_day(&G.env) * 86400.0 + 14.0 * 3600.0;
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    campaign_abort();
}

static void exchange_test(const Airport *ap)
{
    const float FWD = 1.5708f;
    AirportBuilding bx;
    double x, z;
    CHECK(room_of(ap, BB_STORE, &bx), "the main base has the Base Exchange");
    park_at(ap);
    G.set.weather = WX_CLEAR; G.env.mode = WX_CLEAR;
    G.env.time = env_day(&G.env) * 86400.0 + 14.0 * 3600.0;
    bx_reset();
    CHECK(bx_points() == 0 && bx_chosen(BX_HELMET) == 0 && bx_chosen(BX_ART) == 0, "a fresh exchange.bin: no points, standard helmet, no nose art");
    /* in through the door, the clerk's counter */
    G.mode = M_WALK; G.back_mode = M_FLY;
    rooms_spot(ap, 11, &x, &z);
    G.walk_x = x; G.walk_z = z;
    walk_at(ap, bx.along, bx.across - bx.wide / 2 - 3, FWD, 0);
    in.ly = -1; run(2.0f); in.ly = 0;
    CHECK(inside_room(ap, &bx), "walking through the door takes you into the Base Exchange");
    walk_at(ap, bx.along + 5.5, bx.across - bx.wide / 2 + 0.9, FWD + 0.55f, -0.1f);
    snap("197_exchange_inside");
    rooms_spot(ap, 10, &x, &z);
    G.walk_x = x; G.walk_z = z; run(0.3f);
    CHECK(G.walk_target == WT_STORE && strstr(G.walk_prompt, "Base Exchange"), "at the counter X opens the shop ('%s')", G.walk_prompt);
    press(BTN_CROSS);
    CHECK(G.mode == M_STORE, "X at the counter opens the Base Exchange (mode %d)", G.mode);
    /* not enough points: nothing bought */
    for (int i = 0; i < MAX_TOASTS; i++) G.toast[i].t = 0;
    press(BTN_DOWN);
    press(BTN_CROSS);
    CHECK(!bx_owned(BX_HELMET, 1) && strstr(G.store_msg, "Campaign sorties"), "with no points the clerk says how to earn them");
    /* a campaign sortie earns points; a practice flight does not */
    CAMP.gained = 0;
    bx_earn(4000);
    CHECK(bx_points() == 4000, "a sortie's score becomes points (%d)", bx_points());
    bx_earn(-300);
    CHECK(bx_points() == 4000, "a sortie that loses score takes no points away (%d)", bx_points());
    /* buy the squadron red helmet: row 4 */
    for (int i = 0; i < 3; i++) press(BTN_DOWN);
    CHECK(G.cursor2 == 4, "cursor on the squadron red helmet (%d)", G.cursor2);
    press(BTN_CROSS);
    CHECK(bx_owned(BX_HELMET, 4) && bx_chosen(BX_HELMET) == 4 && bx_points() == 4000 - bx_price(BX_HELMET, 4), "bought and wearing the red helmet (%d points left)", bx_points());
    run(0.4f);
    snap("198_exchange_helmets");
    /* the nose art tab: the shark mouth */
    press(BTN_R);
    CHECK(G.store_tab == 1 && G.cursor2 == 0, "R shows the nose art");
    int shark = -1;
    for (int i = 0; i < bx_count(BX_ART); i++) if (!strcmp(bx_name(BX_ART, i), "Shark mouth")) shark = i;
    CHECK(shark > 0, "the shop sells a shark mouth");
    for (int i = 0; i < shark; i++) press(BTN_DOWN);
    press(BTN_CROSS);
    CHECK(bx_owned(BX_ART, shark) && bx_chosen(BX_ART) == shark && bx_points() == 4000 - bx_price(BX_HELMET, 4) - bx_price(BX_ART, shark),
          "bought the shark mouth (%d points left)", bx_points());
    run(0.4f);
    snap("199_exchange_nose_art");
    /* wearing an owned one again costs nothing */
    press(BTN_L);
    press(BTN_UP); press(BTN_UP); press(BTN_UP); press(BTN_UP);
    int p0 = bx_points();
    press(BTN_CROSS);
    CHECK(bx_chosen(BX_HELMET) == 0 && bx_points() == p0, "back to the standard helmet, free");
    press(BTN_DOWN); press(BTN_DOWN); press(BTN_DOWN); press(BTN_DOWN);
    press(BTN_CROSS);
    CHECK(bx_chosen(BX_HELMET) == 4 && bx_points() == p0, "the red one again, free (it's yours)");
    press(BTN_CIRCLE);
    CHECK(G.mode == M_WALK, "O leaves the shop (mode %d)", G.mode);
    /* kept in exchange.bin */
    bx_init();
    CHECK(bx_chosen(BX_HELMET) == 4 && bx_chosen(BX_ART) == shark && bx_points() == p0, "exchange.bin keeps points and what you wear");
    /* the debrief's score goes into the points, practice does not */
    int before = bx_points();
    G.practice = 1; CAMP.gained = 500; bx_earn(G.practice ? 0 : CAMP.gained);
    CHECK(bx_points() == before, "practice earns nothing");
    G.practice = 0;
    /* on the jet: the nose art and the pilot in the red helmet, seen from outside */
    park_at(ap);
    G.mode = M_FLY;
    G.cam = CAM_ORBIT; G.cam_shown = CAM_ORBIT;
    G.orbit_yaw = G.ac.heading + 0.35f; G.orbit_pitch = 0.2f; G.orbit_dist = 15;
    run(1.0f);
    snap("19a_jet_shark_red_helmet");
    G.orbit_dist = 0;
    int tris = model_nose_art_tris();
    CHECK(tris > 20 && tris < 1500, "the nose art is drawn, and small (%d triangles)", tris);
    G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    /* leave the shop's choices as they were for the rest of the tests */
    bx_reset();
    G.mode = M_FLY;
    run(0.2f);
}

/* the cockpit survey (WARTHOG_ONLY=pits, and part of the full run): in each aircraft, look all round the
 * cockpit and find any control that something else in the cockpit covers in every view it shows in
 * (a switch sunk inside its panel, or behind a console's edge). Pictures of each cockpit too. */
static int pits_hidden(int type, int verbose)
{
    enum { MAXC = 400 };
    static int seen[MAXC], clear[MAXC], act[MAXC], kind[MAXC];
    memset(seen, 0, sizeof seen); memset(clear, 0, sizeof clear);
    int n = 0;
    for (float yaw = -1.5f; yaw <= 1.51f; yaw += 0.25f)
        for (float pit = -1.1f; pit <= 0.41f; pit += 0.25f) {
            look(yaw, pit);
            cockpit_test_no_ctls = 1;
            soft_draw = 1; frame(); soft_draw = 0;
            cockpit_test_no_ctls = 0;
            n = cockpit_ctl_count();
            if (n > MAXC) n = MAXC;
            for (int i = 0; i < n; i++) {
                float sx, sy, d;
                if (!cockpit_ctl_info(i, &act[i], &kind[i], &sx, &sy, &d)) continue;
                if (sx < 20 || sy < 20 || sx > SCREEN_W - 20 || sy > SCREEN_H - 20) continue;
                int px = (int)(sx * R3D_W / SCREEN_W), py = (int)(sy * R3D_H / SCREEN_H), open = 0;
                for (int oy = -1; oy <= 1; oy++)
                    for (int ox = -1; ox <= 1; ox++) {
                        float z = r3d_depth_at(px + ox, py + oy);
                        if (z < 0) return 0;   /* drawn on the GPU: can't tell */
                        if (z > d - 0.012f) open = 1;
                    }
                seen[i]++;
                if (open) clear[i]++;
            }
        }
    int bad = 0;
    for (int i = 0; i < n; i++) {
        if (kind[i] == 8) continue;   /* K_HOT: a touch area on a screen, not a part */
        if (seen[i] && !clear[i]) {
            bad++;
            if (verbose) printf("  %s: %s (control %d) is covered in all %d views it is in\n", PLANES[type].name, cockpit_action_name(act[i]), i, seen[i]);
        } else if (!seen[i] && verbose) printf("  %s: %s (control %d) is never on the screen\n", PLANES[type].name, cockpit_action_name(act[i]), i);
    }
    return bad;
}

static void pits_survey(void)
{
    static const char *TN[NUM_PLANES] = {"a10", "f18", "ah64", "b1b"};
    static const struct { float yaw, pit; const char *what; } V[] = {
        {0, -0.15f, "front"}, {0, -0.55f, "panel"}, {-0.75f, -0.7f, "left_console"}, {0.75f, -0.7f, "right_console"},
        {-1.35f, -0.45f, "left_back"}, {1.35f, -0.45f, "right_back"}, {0, 0.35f, "up"}, {0, -0.95f, "low"}};
    for (int t = 0; t < NUM_PLANES; t++) {
        game_recover();
        game_place_ready(t);
        G.cam = G.cam_shown = CAM_COCKPIT;
        run(1.0f);
        for (int v = 0; v < (int)(sizeof V / sizeof V[0]); v++) {
            look(V[v].yaw, V[v].pit);
            run(0.05f);
            char nm[64];
            snprintf(nm, sizeof nm, "350_pit_%s_%s", TN[t], V[v].what);
            clear_toasts();
            snap(nm);
        }
        if (getenv("WARTHOG_PITZOOM")) {
            /* close-ups all round, to look for parts out of line */
            G.cock_zoom = G.cock_zoom_shown = 2.2f;
            cockpit_test_no_ctls = getenv("WARTHOG_PITNOCTL") != NULL;   /* (a look at the fixed parts alone) */
            for (float yaw = -1.4f; yaw <= 1.41f; yaw += 0.35f)
                for (float pit = -1.0f; pit <= 0.01f; pit += 0.25f) {
                    look(yaw, pit); clear_toasts(); run(0.05f);
                    char nm[64];
                    snprintf(nm, sizeof nm, "351_zoom_%s_%+03d_%+03d", TN[t], (int)(yaw * 100), (int)(pit * 100));
                    snap(nm);
                }
            G.cock_zoom = G.cock_zoom_shown = 1; cockpit_test_no_ctls = 0;
        }
        int bad = pits_hidden(t, 1);
        CHECK(bad == 0, "%s: %d cockpit control(s) are hidden behind other parts", PLANES[t].name, bad);
    }
    look(0, 0);
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    if (getenv("WARTHOG_TIMING")) timing_frames = atoi(getenv("WARTHOG_TIMING"));
    soft_draw = 0;
    if (argc > 1) outdir = argv[1];
    char cmd[300];
    snprintf(cmd, sizeof cmd, "mkdir -p %s", outdir);
    if (system(cmd)) return 1;
    Aircraft *a = &G.ac;

#ifdef R3D_GPU
    r3dg_init();   /* the graphics-chip stand-in (gpu_emul.c) draws the 3D */
#endif
    game_init();
    btn_reset();   /* a run that stopped half way may have saved swapped buttons */
    file_gone("career.bin");   /* a career from an earlier run would change the ranks */
    career_clear();
    G.set.failures = 0;   /* nothing breaks by itself in the tests unless a test asks */
    G.set.start_in = 1;   /* the tests start in the cockpit; the barracks test turns the barracks on */
    run(3);
    snap("01_title");
    CHECK(listen("title_music", 3) > 0.02f, "the title music should play");
    /* every sound in the snd folder goes into the Vita package (CMakeLists.txt lists them one by one) */
    {
        char p[512];
        snprintf(p, sizeof p, "%sCMakeLists.txt", plat_asset_dir());
        FILE *f = fopen(p, "rb");
        static char cm[65536];
        size_t n = f ? fread(cm, 1, sizeof cm - 1, f) : 0;
        if (f) fclose(f);
        cm[n] = 0;
        snprintf(p, sizeof p, "%ssnd", plat_asset_dir());
        DIR *d = opendir(p);
        int files = 0;
        struct dirent *e;
        while (d && (e = readdir(d))) {
            size_t l = strlen(e->d_name);
            if (l < 5 || strcmp(e->d_name + l - 4, ".ogg")) continue;
            char want[300];
            snprintf(want, sizeof want, "FILE snd/%s ", e->d_name);
            CHECK(strstr(cm, want) != NULL, "snd/%s is missing from the Vita package list in CMakeLists.txt", e->d_name);
            files++;
        }
        if (d) closedir(d);
        CHECK(files >= SND_COUNT, "only %d sound files found", files);
    }

    /* the main menu: Training and Free flight start from here and never touch the campaign save */
    {
        int had_save = G.has_save;
        int tr = ui_title_row("Training"), fr = ui_title_row("Free flight");
        CHECK(tr >= 0 && fr >= 0 && ui_title_row("Settings") >= 0 && ui_title_row("Controls") >= 0,
              "the main menu should list Training, Free flight, Settings and Controls");
        CHECK(ui_title_row(had_save ? "New campaign" : "Campaign") >= 0, "the main menu should start a campaign");
        tap(SCREEN_W / 2, 148 + tr * 30 + 15);
        CHECK(G.mode == M_TRAIN && G.practice == PR_TRAIN, "Training on the main menu should open the lesson list (mode %d)", G.mode);
        snap("01b_training_from_menu");
        press(BTN_CIRCLE);
        CHECK(G.mode == M_TITLE && G.practice == PR_NONE, "O on the lesson list should go back to the main menu (mode %d)", G.mode);
        tap(SCREEN_W / 2, 148 + fr * 30 + 15);
        run(2);
        CHECK(G.mode == M_FLY && G.practice == PR_FREE, "Free flight should put you in the jet (mode %d)", G.mode);
        CHECK(!G.ac.on_ground && G.ac.y - world_height(G.ac.x, G.ac.z) > 200, "Free flight should start in the air");
        CHECK(G.ac.eng_state[0] == SYS_RUN && G.ac.eng_state[1] == SYS_RUN, "Free flight should start with the engines running");
        snap("01c_free_flight");
        press(BTN_START);
        int quit = -1;
        for (int i = 0; i < 22; i++) {
            if (!strcmp(ui_pause_label(i), "Quit to main menu")) quit = i;
            CHECK(strcmp(ui_pause_label(i), "Save game") && strcmp(ui_pause_label(i), "Missions"),
                  "Free flight's pause menu should not offer %s", ui_pause_label(i));
        }
        CHECK(quit >= 0, "Free flight's pause menu should offer Quit to main menu");
        G.cursor = quit;
        press(BTN_CROSS);
        CHECK(G.mode == M_TITLE && G.practice == PR_NONE, "Quit should go back to the main menu (mode %d)", G.mode);
        CHECK(G.has_save == had_save, "Free flight should not write a campaign save");
    }

    if (!getenv("WARTHOG_ONLY") || !strcmp(getenv("WARTHOG_ONLY"), "carrier")) carrier_test();
    if (!getenv("WARTHOG_ONLY")) {
        apache_test();
        Airport hap;
        world_start_airport(&hap);
        heli_physics_test(&hap);
    }
    if (!getenv("WARTHOG_ONLY") || !strcmp(getenv("WARTHOG_ONLY"), "migtypes")) {
        mig_f18_test();
        mig_apache_test();
    }
    if (getenv("WARTHOG_ONLY") && (!strcmp(getenv("WARTHOG_ONLY"), "carrier") || !strcmp(getenv("WARTHOG_ONLY"), "migtypes"))) {
        printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
        return failures ? 1 : 0;
    }

    /* a new game: same world every run. The jet starts cold, canopy open */
    G.time_real = 1.25f;
    game_new();
    run(1);
    G.set.crew = 0;   /* the older checks want the loadout and fuel done at once; crew_test turns the crew on */
    if (getenv("WARTHOG_ONLY") && !strcmp(getenv("WARTHOG_ONLY"), "apache")) {
        apache_test();
        printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
        return failures ? 1 : 0;
    }
    if (getenv("WARTHOG_ONLY") && !strcmp(getenv("WARTHOG_ONLY"), "b1b")) {
        b1b_test();
        printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
        return failures ? 1 : 0;
    }
    if (getenv("WARTHOG_ONLY") && !strcmp(getenv("WARTHOG_ONLY"), "pits")) {
        pits_survey();
        printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
        return failures ? 1 : 0;
    }
    if (getenv("WARTHOG_ONLY") && !strcmp(getenv("WARTHOG_ONLY"), "heli")) {
        Airport sap;
        world_start_airport(&sap);
        heli_physics_test(&sap);
        printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
        return failures ? 1 : 0;
    }
    if (getenv("WARTHOG_ONLY") && !strcmp(getenv("WARTHOG_ONLY"), "cold")) {
        Airport sap;
        world_start_airport(&sap);
        cold_ramp_test(&sap);
        printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
        return failures ? 1 : 0;
    }
    if (getenv("WARTHOG_ONLY") && !strcmp(getenv("WARTHOG_ONLY"), "board")) {
        board_types_test();
        printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
        return failures ? 1 : 0;
    }
    if (getenv("WARTHOG_ONLY") && !strcmp(getenv("WARTHOG_ONLY"), "two")) {
        Airport sap;
        world_start_airport(&sap);
        two_aircraft_tests(&sap);
        printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
        return failures ? 1 : 0;
    }
    if (getenv("WARTHOG_ONLY") && !strcmp(getenv("WARTHOG_ONLY"), "eject")) {
        /* a quick run of just the ejection and crash landing checks */
        Airport sap;
        world_start_airport(&sap);
        eject_test(&sap);
        printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
        return failures ? 1 : 0;
    }
    if (getenv("WARTHOG_ONLY") && !strcmp(getenv("WARTHOG_ONLY"), "radio")) {
        Airport sap;
        world_start_airport(&sap);
        panels_all_normal();
        radio_test(&sap);
        printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
        return failures ? 1 : 0;
    }
    if (getenv("WARTHOG_ONLY") && !strcmp(getenv("WARTHOG_ONLY"), "tanker")) {
        Airport sap;
        world_start_airport(&sap);
        tanker_test(&sap);
        printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
        return failures ? 1 : 0;
    }
    if (getenv("WARTHOG_ONLY") && !strcmp(getenv("WARTHOG_ONLY"), "strip")) {
        Airport sap;
        world_start_airport(&sap);
        strip_test(&sap);
        printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
        return failures ? 1 : 0;
    }
    if (getenv("WARTHOG_ONLY") && !strcmp(getenv("WARTHOG_ONLY"), "replay")) {
        Airport sap;
        world_start_airport(&sap);
        replay_test(&sap);
        printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
        return failures ? 1 : 0;
    }
    if (getenv("WARTHOG_ONLY") && !strcmp(getenv("WARTHOG_ONLY"), "rooms")) {
        Airport sap;
        world_start_airport(&sap);
        rooms_test(&sap);
        printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
        return failures ? 1 : 0;
    }
    if (getenv("WARTHOG_ONLY") && !strcmp(getenv("WARTHOG_ONLY"), "tower")) {
        Airport sap;
        world_start_airport(&sap);
        tower_test(&sap);
        printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
        return failures ? 1 : 0;
    }
    if (getenv("WARTHOG_ONLY") && !strcmp(getenv("WARTHOG_ONLY"), "emerg")) {
        Airport sap;
        world_start_airport(&sap);
        emerg_test(&sap);
        printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
        return failures ? 1 : 0;
    }
    if (getenv("WARTHOG_ONLY") && !strcmp(getenv("WARTHOG_ONLY"), "warmap")) {
        warmap_test();
        printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
        return failures ? 1 : 0;
    }
    if (getenv("WARTHOG_ONLY") && !strcmp(getenv("WARTHOG_ONLY"), "career")) {
        career_test();
        printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
        return failures ? 1 : 0;
    }
    if (getenv("WARTHOG_ONLY") && !strcmp(getenv("WARTHOG_ONLY"), "roster")) {
        Airport sap;
        world_start_airport(&sap);
        roster_test(&sap);
        printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
        return failures ? 1 : 0;
    }
    if (getenv("WARTHOG_ONLY") && !strcmp(getenv("WARTHOG_ONLY"), "flyers")) {
        Airport sap;
        world_start_airport(&sap);
        flyers_test(&sap);
        printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
        return failures ? 1 : 0;
    }
    if (getenv("WARTHOG_ONLY") && !strcmp(getenv("WARTHOG_ONLY"), "traffic")) {
        Airport sap;
        world_start_airport(&sap);
        traffic_test(&sap);
        printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
        return failures ? 1 : 0;
    }
    if (getenv("WARTHOG_ONLY") && !strcmp(getenv("WARTHOG_ONLY"), "crew")) {
        Airport sap;
        world_start_airport(&sap);
        crew_test(&sap);
        printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
        return failures ? 1 : 0;
    }
    if (getenv("WARTHOG_ONLY") && !strcmp(getenv("WARTHOG_ONLY"), "rain")) {
        Airport sap;
        world_start_airport(&sap);
        rain_test(&sap);
        printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
        return failures ? 1 : 0;
    }
    if (getenv("WARTHOG_ONLY") && !strcmp(getenv("WARTHOG_ONLY"), "weather")) {
        Airport sap;
        world_start_airport(&sap);
        weather_test(&sap);
        printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
        return failures ? 1 : 0;
    }
    if (getenv("WARTHOG_ONLY") && !strcmp(getenv("WARTHOG_ONLY"), "training")) {
        training_test();
        printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
        return failures ? 1 : 0;
    }
    if (getenv("WARTHOG_ONLY") && !strcmp(getenv("WARTHOG_ONLY"), "migs")) {
        Airport sap;
        world_start_airport(&sap);
        mig_test(&sap);
        printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
        return failures ? 1 : 0;
    }
    snap("02_cockpit_cold");
    log_ac("start");
    CHECK(G.mode == M_FLY && a->on_ground, "should start parked in the jet");
    CHECK(a->park_brake, "should start with the parking brake on");
    CHECK(!a->engine_on && a->eng_state[0] == SYS_OFF && a->eng_state[1] == SYS_OFF, "engines should start off");
    CHECK(a->canopy_open, "canopy should start open");
    look(-0.7f, -0.55f); run(0.01f); snap("03_left_console");
    look(0.6f, -0.5f); run(0.01f); snap("03b_right_side");
    look(0, 0.6f); run(0.01f); snap("03c_canopy_frame");
    /* the engine start panel is on the left console, just behind the throttles */
    look(-1.45f, -0.8f); run(0.01f); snap("03d_engine_panel");

    /* cold and dark: the battery first (right console), then the rest of the switches */
    CHECK(!panels_dc(a), "a new campaign's jet has no power until the battery goes on");
    CHECK(look_tap(ACT_PANEL0 + SW_BATT), "battery switch on the right console");
    CHECK(panels_get(SW_BATT) && panels_dc(a), "battery on by touch");
    panels_all_normal();
    look(-1.45f, -0.8f); run(0.01f);
    /* start both engines by touching the switches, like a player */
    CHECK(tap_tag("FUEL L"), "FUEL L switch on screen");
    CHECK(tap_tag("FUEL R"), "FUEL R switch on screen");
    CHECK(a->pump[0] && a->pump[1], "fuel pumps on by touch");
    CHECK(tap_tag("APU"), "APU switch on screen");
    CHECK(a->apu_sw, "APU switch on by touch");
    run(4);
    snap("04_apu_spinning");
    for (int i = 0; i < 60 * 15 && a->apu_state != SYS_RUN; i++) frame();
    CHECK(a->apu_state == SYS_RUN, "APU should be ready");
    printf("  APU ready at %.0f s\n", sim_time);
    for (int e = 0; e < 2; e++) {
        look(-1.45f, -0.8f);
        CHECK(tap_tag(e ? "START R" : "START L"), "start button on screen");
        CHECK(a->eng_state[e] == SYS_STARTING, "engine %d should be starting", e);
        for (int i = 0; i < 60 * 15 && a->eng_n[e] < 0.21f; i++) frame();
        if (e == 0) snap("05_engine_spinning");
        look(-0.7f, -0.55f);
        CHECK(tap_tag(e ? "R OFF" : "L OFF"), "throttle cutoff on the console");
        CHECK(!a->thr_cut[e], "throttle %d to IDLE by touch", e);
        if (e == 0) snap("05b_console_idle");
        look(-1.45f, -0.8f);
        for (int i = 0; i < 60 * 40 && a->eng_state[e] != SYS_RUN; i++) frame();
        CHECK(a->eng_state[e] == SYS_RUN, "engine %d should be running (%s)", e, a->eng_msg);
        printf("  engine %d running at %.0f s, N %.2f\n", e, sim_time, a->eng_n[e]);
    }
    look(-1.45f, -0.8f);
    CHECK(tap_tag("APU"), "APU switch");
    look(0, 0);
    look(0.85f, 0.3f); run(0.01f); snap("05e_canopy_open_side");
    look(0, 0);
    CHECK(tap_tag("CANOPY"), "canopy switch");
    /* the canopy frame in the cockpit swings down with the jet's canopy (it takes about 4 s) */
    for (int i = 0; i < 96; i++) { look(0.85f, 0.3f); frame(); }
    CHECK(a->canopy > 0.3f && a->canopy < 0.8f, "canopy should be halfway down (%.2f)", a->canopy);
    snap("05f_canopy_closing_side");
    for (int i = 0; i < 204; i++) { look(0.85f, 0.3f); frame(); }
    snap("05g_canopy_shut_side");
    look(0, 0.6f); run(0.01f); snap("05h_canopy_shut_up");
    look(0, 0);
    CHECK(!a->apu_sw && !a->canopy_open && a->canopy < 0.01f, "APU off and canopy closed");
    {
        /* v0.73: the engines behind you, heard with the canopy open, then through the closed canopy
         * (the canopy is put straight up and down here, so the engines run the same both times) */
        run(2.0f);
        a->canopy_open = 1; a->canopy = 1; run(0.5f);
        /* only the engines: the airfield's noise is quieted for this, and the switch clicks and the
         * engine start the tests above set going (they play out when the sound is next mixed) finish first */
        for (int i = 0; i < SND_NUM_LOOPS; i++) if (i != SND_ENGINE) audio_loop(i, 0, 1);
        listen("drain_queued_sounds", 12.0f);
        listen("engines_canopy_open", 0.6f);
        float eng_open = listen("engines_canopy_open", 1.0f), bright_open = heard_bright;
        a->canopy_open = 0; a->canopy = 0; run(0.5f);
        for (int i = 0; i < SND_NUM_LOOPS; i++) if (i != SND_ENGINE) audio_loop(i, 0, 1);
        listen("engines_canopy_shut", 0.6f);
        float eng_shut = listen("engines_canopy_shut", 1.0f), bright_shut = heard_bright;
        printf("  engines in the cockpit: canopy open level %.3f brightness %.3f, shut %.3f %.3f\n", eng_open, bright_open, eng_shut, bright_shut);
        CHECK(eng_shut < eng_open * 0.8f, "the closed canopy should make the engines quieter (%.3f open, %.3f shut)", eng_open, eng_shut);
        CHECK(bright_shut < bright_open * 0.75f, "and duller: muffled (%.3f open, %.3f shut)", bright_open, bright_shut);
    }
    {
        /* the APU too: its whine through the open canopy, then through the closed one */
        int apu0 = a->apu_sw; float rpm0 = a->apu_rpm; int st0 = a->apu_state;
        a->apu_sw = 1; a->apu_rpm = 1; a->apu_state = SYS_RUN;
        a->canopy_open = 1; a->canopy = 1; run(0.5f);
        for (int i = 0; i < SND_NUM_LOOPS; i++) if (i != SND_APU) audio_loop(i, 0, 1);
        listen("apu_canopy_open", 0.6f);
        float apu_open = listen("apu_canopy_open", 1.0f), abright_open = heard_bright;
        a->canopy_open = 0; a->canopy = 0; run(0.5f);
        for (int i = 0; i < SND_NUM_LOOPS; i++) if (i != SND_APU) audio_loop(i, 0, 1);
        listen("apu_canopy_shut", 0.6f);
        float apu_shut = listen("apu_canopy_shut", 1.0f), abright_shut = heard_bright;
        printf("  APU in the cockpit: canopy open level %.3f brightness %.3f, shut %.3f %.3f\n", apu_open, abright_open, apu_shut, abright_shut);
        CHECK(apu_open > 0.005f, "the APU should be heard with the canopy open (%.3f)", apu_open);
        CHECK(apu_shut < apu_open * 0.8f, "the closed canopy should make the APU quieter (%.3f open, %.3f shut)", apu_open, apu_shut);
        CHECK(abright_shut < abright_open * 0.75f, "and duller: muffled like the engines (%.3f open, %.3f shut)", abright_open, abright_shut);
        a->apu_sw = apu0; a->apu_rpm = rpm0; a->apu_state = st0;
        run(0.3f);
    }
    snap("06_cockpit_running");
    test_cockpit_systems();
    test_cdu();
    test_cockpit_zoom();
    test_switch_panels();
    test_hmcs();
    /* looking back over each shoulder: no holes behind the seat */
    look(-2.6f, 0.1f);
    snap("06b_look_back_left");
    look(2.6f, 0.1f);
    snap("06c_look_back_right");
    look(0, 0);
    CHECK(listen("engines_idle", 1.5f) > 0.01f, "the engines should be heard");

    /* every camera, parked */
    for (int c = 1; c < CAM_COUNT; c++) {
        tap_hud(0);
        run(c == CAM_CINEMA ? 3 : 1);
        char nm[48];
        snprintf(nm, sizeof nm, "07_cam_%d_%s", c, game_cam_name(c));
        CHECK(G.cam == c, "CAM button should go to camera %d (is %d)", c, G.cam);
        snap(nm);
    }
    /* the weapons on the 11 hardpoints: taking them off should take them off the model */
    {
        int loaded = 0;
        for (int i = 0; i < AC_STATIONS; i++) loaded += G.ac.stores[i] != 0;
        CHECK(loaded == 10, "the starting loadout should fill 10 of the 11 hardpoints (has %d)", loaded);
        G.cam = CAM_ORBIT; G.cam_shown = CAM_ORBIT; run(0.5f);
        snap("08_loadout");
        int with = r3d_stat_tris;
        unsigned char keep[AC_STATIONS];
        memcpy(keep, G.ac.stores, sizeof keep);
        memset(G.ac.stores, 0, sizeof G.ac.stores);
        snap("08b_no_weapons");
        int without = r3d_stat_tris;
        printf("  triangles drawn: %d with weapons, %d without\n", with, without);
        CHECK(without < with, "unloading the weapons should draw fewer triangles (%d, %d)", with, without);
        memcpy(G.ac.stores, keep, sizeof keep);
        G.cam = CAM_CINEMA; G.cam_shown = CAM_CINEMA;
    }
    press(BTN_SELECT);
    CHECK(G.cam == CAM_COCKPIT, "SELECT should go round to the cockpit");

    /* take off with the D-pad: power up (lets the parking brake go), flaps MVR */
    Airport ap;
    CHECK(game_at_airport(&ap), "should be at the air base");
    press(BTN_RIGHT);
    CHECK(a->flaps == 1, "D-pad right should set flaps MVR");
    in.held = BTN_UP; run(2.5f); in.held = 0;
    CHECK(a->throttle > 0.9f && !a->park_brake, "D-pad up: full power and brake off (thr %.2f)", a->throttle);
    for (int i = 0; i < 60 * 90 && a->ias < PLANES[0].vr && !a->crashed; i++) { steer(0, 0); in.ly = 0; in.lx = 0; frame(); }
    log_ac("rotate");
    snap("10_takeoff_roll");
    for (int i = 0; i < 60 * 90 && a->agl < 150 && !a->crashed; i++) {
        steer(a->ias < PLANES[0].vr * 1.05f ? 0.04f : 0.14f, a->agl > 30 ? line_bank(&ap) : 0);
        a->throttle = 1;
        frame();
    }
    log_ac("climbing");
    press(BTN_CIRCLE);
    press(BTN_LEFT);
    CHECK(!a->gear_down && a->flaps == 0, "gear and flaps up after take-off");
    CHECK(!a->crashed && a->agl > 100, "take-off: %s", a->crash_reason);

    /* a circuit around the air base */
    {
        double wp[5][2] = {{3200, 0}, {3200, -2600}, {-4500, -2600}, {-8500, -2600}, {-9500, -700}};
        float alt[5] = {350, 450, 450, 400, 330};
        for (int w = 0; w < 5 && !a->crashed; w++) {
            double x, z;
            airport_point(&ap, wp[w][0], wp[w][1], &x, &z);
            int ok = fly_to(x, z, (float)ap.elev + alt[w], w < 3 ? 95 : 82, 240);
            char nm[32];
            snprintf(nm, sizeof nm, "circuit wp%d", w + 1);
            log_ac(nm);
            CHECK(ok, "should reach circuit point %d", w + 1);
            if (w == 1) {
                snap("11_circuit_hud");
                G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE; run(1.5f);
                snap("11b_circuit_chase");
                G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
            }
            if (w == 3) { press(BTN_CIRCLE); press(BTN_RIGHT); press(BTN_RIGHT); }
        }
        CHECK(a->gear_down && a->flaps == 2, "gear down and flaps DN for landing");
        run(0.1f);
        snap("12_final");
        int ok = final_approach(&ap);
        CHECK(ok, "landing: %s (vs %.2f)", a->crash_reason, a->touchdown_vs);
        G.cam = CAM_TOWER; G.cam_shown = CAM_TOWER; G.spot_ok = 0; run(0.3f);
        snap("13_landed");
        G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    }

    /* the far end of the runway, close up: the painted lines, stripes and number must stay straight */
    {
        double x, z;
        airport_point(&ap, ap.len / 2 - 90, 0, &x, &z);
        ac_init(a, PLANE_A10, x, z, ap.hdg);
        run(0.2f);
        G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE; run(1.5f);
        snap("13b_runway_far_end");
        airport_point(&ap, ap.len / 2 - 400, 0, &x, &z);
        ac_init(a, PLANE_A10, x, z, ap.hdg);
        run(0.2f);
        G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT; run(0.5f);
        snap("13c_runway_far_end_cockpit");
    }

    /* the autopilot holds height and heading */
    {
        double x, z;
        airport_point(&ap, -ap.len / 2 - 15000, 0, &x, &z);
        ac_init(a, PLANE_A10, x, z, ap.hdg);
        a->on_ground = 0; a->y = ap.elev + 1500; a->park_brake = 0;
        a->vel[0] = sinf(ap.hdg) * 120; a->vel[2] = cosf(ap.hdg) * 120;
        a->gear = 0; a->gear_down = 0; a->throttle = 0.6f;
        a->canopy_open = 0; a->canopy = 0;
        press(BTN_TRIANGLE);
        CHECK(a->ap_on, "autopilot on");
        a->ap_alt = (float)ap.elev + 2000;
        a->ap_hdg = wrapf(ap.hdg + 0.8f);
        run(120);
        log_ac("autopilot");
        CHECK(!a->crashed && fabsf((float)a->y - a->ap_alt) < 60, "autopilot height off by %.0f m", (float)a->y - a->ap_alt);
        CHECK(fabsf(wrapf(a->ap_hdg - a->heading)) < 0.1f, "autopilot heading off");
        snap("14_autopilot_cockpit");
        /* the flying sounds: the gear pump runs while the legs move, they lock with a clunk,
         * the wheels roar in the airflow, and a fast dive adds the rush of air */
        {
            int locks = audio_play_count(SND_GEAR_LOCK);
            CHECK(audio_loop_level(SND_GEAR_AIR) < 0.01f && audio_loop_level(SND_HYDRAULIC) < 0.01f, "gear up and still: no gear sounds");
            a->gear_down = 1;
            run(1);
            CHECK(audio_loop_level(SND_HYDRAULIC) > 0.1f, "the hydraulic pump should whine while the gear comes down (%.2f)", audio_loop_level(SND_HYDRAULIC));
            run(4);
            CHECK(audio_play_count(SND_GEAR_LOCK) == locks + 1, "the gear should lock down with one clunk (%d)", audio_play_count(SND_GEAR_LOCK) - locks);
            CHECK(audio_loop_level(SND_HYDRAULIC) < 0.01f, "the pump stops once the gear is down");
            CHECK(audio_loop_level(SND_GEAR_AIR) > 0.1f, "the lowered wheels should roar in the airflow (%.2f)", audio_loop_level(SND_GEAR_AIR));
            listen("gear_down_in_flight", 1.5f);
            a->gear_down = 0;
            run(4.5f);
            CHECK(audio_play_count(SND_GEAR_LOCK) == locks + 2 && audio_loop_level(SND_GEAR_AIR) < 0.01f, "the gear should lock up again, quietly");
            float slow = audio_loop_level(SND_RUSH);
            float sp = 200 / sqrtf(a->vel[0] * a->vel[0] + a->vel[2] * a->vel[2] + 1);
            a->vel[0] *= sp; a->vel[2] *= sp;
            run(0.3f);
            CHECK(audio_loop_level(SND_RUSH) > slow + 0.1f, "air rush should grow at high speed (%.2f, was %.2f)", audio_loop_level(SND_RUSH), slow);
            listen("fast_air_rush", 1.5f);
            a->vel[0] /= sp; a->vel[2] /= sp;
            run(1);
        }
        /* dragging a finger across the windscreen no longer moves the view (only the right stick does) */
        {
            G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
            G.look_yaw = 0; G.look_pitch = 0;
            in.touching = 1; in.tapped = 1; in.tx = 640; in.ty = 150;
            frame();
            CHECK(!cockpit_touch_held(), "the windscreen has no switch to hold");
            for (int i = 0; i < 20; i++) { in.tx -= 8; in.ty += 2; frame(); }
            float yaw = G.look_yaw, pit = G.look_pitch;
            in.touching = 0;
            frame();
            CHECK(fabsf(yaw) < 0.01f && fabsf(pit) < 0.01f, "dragging a finger should not turn the view (yaw %.2f, pitch %.2f)", yaw, pit);
            in.rx = 1;
            run(0.4f);
            in.rx = 0;
            CHECK(G.look_yaw > 0.3f, "the right stick should still look around (%.2f)", G.look_yaw);
            G.look_yaw = 0; G.look_pitch = 0;
        }
        /* bingo fuel reached in the air: the BINGO light and the master caution come on */
        {
            float b = a->bingo;
            CHECK(!G.master_caution, "no master caution in quiet flight");
            a->bingo = a->fuel + 50;
            run(0.5f);
            CHECK(cockpit_cautions(a) & (1u << CAU_BINGO), "BINGO light at bingo fuel");
            CHECK(G.master_caution, "a new caution in the air should light the master caution");
            snap("14b_master_caution");
            CHECK(tap_action(ACT_MCAUTION), "master caution light on view");
            CHECK(!G.master_caution, "pressing the master caution should reset it");
            a->bingo = b;
        }
        press(BTN_TRIANGLE);
    }

    /* a cold jet started by the AUTO START button */
    G.time_real = 1.25f;
    game_new();
    run(0.5f);
    /* a new campaign's jet is cold and dark: engines, APU, battery and every switch off, canopy open */
    {
        int on = 0;
        for (int i = 0; i < SW_COUNT; i++) if (i != KN_UHF_VOL && panels_get(i)) on++;
        CHECK(on == 0 && !panels_dc(a) && a->apu_state == SYS_OFF && a->eng_state[0] == SYS_OFF && a->eng_state[1] == SYS_OFF && a->canopy_open,
              "a new campaign starts cold and dark (%d switches on, power %d)", on, panels_dc(a));
        snap("19c_cold_and_dark");
    }
    look(-1.45f, -0.8f);
    CHECK(tap_tag("AUTO START"), "AUTO START button on screen");
    CHECK(G.autostart, "auto start should run");
    look(0, 0);
    for (int i = 0; i < 60 * 90 && G.autostart; i++) frame();
    log_ac("autostart");
    CHECK(a->eng_state[0] == SYS_RUN && a->eng_state[1] == SYS_RUN && !a->apu_sw && !a->canopy_open, "auto start should finish with both engines running");
    CHECK(panels_mfd_on(a) && panels_get(SW_EGI) && panels_get(SW_OXY), "auto start also sets the screens, navigator and oxygen switches");

    /* walking */
    tap_hud(2); /* WALK */
    run(0.5f);
    CHECK(G.mode == M_WALK, "WALK button should get you out (mode %d)", G.mode);
    in.ly = -1; run(1.0f); in.ly = 0; run(0.3f);
    snap("20_walking");
    G.look_pitch = -1.4f; snap("20d_walking_look_feet"); G.look_pitch = 0;
    G.walk_yaw += 3.14159f; run(0.1f);
    snap("20b_walking_jet");
    listen("walking", 2);
    car_test(&ap);

    G.back_mode = M_FLY; G.mode = M_PAUSE; G.cursor = 0; run(0.2f);
    snap("30_pause");
    G.mode = M_MAP; G.map_cx = G.walk_x; G.map_cz = G.walk_z; G.map_zoom = 2; run(0.2f); map_fill(); snap("33_map");
    /* moving the map moves the old picture by whole map pixels and paints only the new edge: no
       row of the picture is left over from the old place */
    {
        double step = 10000.0;   /* one picture pixel at zoom 3 (2400 km across) */
        G.map_cx = floor(G.map_cx / step) * step + 3 * step;
        G.map_cz = floor(G.map_cz / step) * step - 2 * step;
        G.map_zoom = 3; run(0.1f); map_fill();
        static uint16_t ref[240 * 136];
        memcpy(ref, ui_map_pixels(), sizeof ref);
        G.map_cx += 3 * step; G.map_cz -= 2 * step; run(0.1f); map_fill();
        const uint16_t *b = ui_map_pixels();
        int bad = 0;
        for (int y = 0; y < 134; y++) for (int x = 0; x < 237; x++)
            if (b[y * 240 + x] != ref[(y + 2) * 240 + x + 3]) bad++;
        CHECK(bad == 0, "a moved map picture should be the old one shifted (%d pixels differ)", bad);
        /* painted from scratch at the new place (other zoom, then back) it is the same picture */
        G.map_zoom = 2; run(0.1f); map_fill();
        G.map_zoom = 3; run(0.1f); map_fill();
        const uint16_t *c = ui_map_pixels();
        bad = 0;
        for (int i = 0; i < 240 * 136; i++) if (c[i] != b[i]) bad++;
        CHECK(bad == 0, "a moved map picture should match one painted from scratch (%d pixels differ)", bad);
    }
    ui_settings_open(M_PAUSE); run(0.2f); snap("35_settings");
    /* the top page only picks Graphics or Gameplay */
    {
        Settings before = G.set;
        press(BTN_CROSS); run(0.2f); snap("35d_settings_graphics");
        CHECK(G.mode == M_SETTINGS, "X on Graphics should open the Graphics page (mode %d)", G.mode);
        G.cursor2 = 0; press(BTN_RIGHT);
        CHECK(G.set.gpu != before.gpu, "the first Graphics row should be the graphics chip (%d)", G.set.gpu);
        press(BTN_LEFT);
        CHECK(G.set.gpu == before.gpu, "left should put the graphics chip back (%d)", G.set.gpu);
        press(BTN_CIRCLE);
        CHECK(G.mode == M_SETTINGS, "O on the Graphics page should go back to the top page, not leave Settings");
        press(BTN_DOWN); press(BTN_CROSS); run(0.2f); snap("35e_settings_gameplay");
        G.cursor2 = 0; press(BTN_RIGHT);
        CHECK(G.set.assist != before.assist, "the first Gameplay row should be the flying assist (%d)", G.set.assist);
        press(BTN_LEFT);
        G.cursor2 = 1; press(BTN_RIGHT);
        CHECK(G.set.enemy == 2 && game_enemy(1, 2, 3) == 3, "the second Gameplay row should be the enemies, Normal to Hard (%d)", G.set.enemy);
        press(BTN_LEFT); press(BTN_LEFT);
        CHECK(G.set.enemy == 0 && game_enemy(1, 2, 3) == 1, "two steps left should make the enemies Easy (%d)", G.set.enemy);
        press(BTN_RIGHT);
        G.cursor2 = 10; press(BTN_LEFT);
        CHECK(G.set.gun_vol == 9, "the row after the music volume should turn the gun down (%d)", G.set.gun_vol);
        press(BTN_LEFT); press(BTN_LEFT); press(BTN_LEFT); press(BTN_LEFT); run(0.2f); snap("35g_settings_gun_volume");
        for (int i = 0; i < 5; i++) press(BTN_RIGHT);
        CHECK(G.set.gun_vol == 10, "the gun volume should go back up to 10 (%d)", G.set.gun_vol);
        G.cursor2 = 11; press(BTN_RIGHT);
        CHECK(G.set.voices == 0, "the row after the volumes should turn the radio voices off (%d)", G.set.voices);
        press(BTN_LEFT);
        CHECK(memcmp(&G.set, &before, sizeof before) == 0, "the settings should be as they were after going there and back");
    }
    /* Settings > Gameplay > Buttons: give the X jobs to O. The two swap, so O's jobs land on X */
    G.cursor2 = 12; press(BTN_CROSS);
    press(BTN_RIGHT);
    CHECK(G.set.btn_job[0] == 5 && G.set.btn_job[1] == 4, "X's jobs should move to O and O's to X (%d %d)", G.set.btn_job[0], G.set.btn_job[1]);
    {
        Input t = {0};
        t.held = t.pressed = BTN_CIRCLE | BTN_UP;
        Input r = input_remap(&t);
        CHECK(r.pressed == (BTN_CROSS | BTN_UP) && r.held == (BTN_CROSS | BTN_UP), "pressing O should now do the X job, the d-pad untouched (%x)", r.pressed);
    }
    run(0.2f); snap("35b_settings_buttons");
    press(BTN_CIRCLE);
    CHECK(G.mode == M_SETTINGS, "O should go back from Buttons to the settings, not leave them");
    run(0.2f); snap("35c_settings_buttons_changed");
    press(BTN_CIRCLE);
    CHECK(G.mode == M_SETTINGS, "O on the Gameplay page should go back to the top page");
    press(BTN_CIRCLE);
    CHECK(G.mode != M_SETTINGS, "O on the top page should leave Settings (mode %d)", G.mode);
    /* Settings > Test log: the page to photograph, and the file beside the saves */
    {
        ui_settings_open(M_PAUSE);
        press(BTN_DOWN); press(BTN_DOWN); press(BTN_CROSS); run(0.2f); snap("35f_test_log");
        CHECK(audio_ready(), "the sounds should have finished loading");
        char lines[TESTLOG_LINES][TESTLOG_COLS];
        int n = testlog_lines(lines, TESTLOG_LINES);
        CHECK(n > 10 && strstr(lines[0], "test log"), "the test log should have its lines (%d)", n);
        CHECK(testlog_frames() > 1000 && testlog_start_seconds() > 0, "the test log should count frames (%d) and the start (%.2f s)", testlog_frames(), testlog_start_seconds());
        int has_cockpit = 0, has_outside = 0;
        for (int i = 0; i < n; i++) { if (strstr(lines[i], "cockpit view")) has_cockpit = 1; if (strstr(lines[i], "outside view")) has_outside = 1; }
        CHECK(has_cockpit && has_outside, "frames in the cockpit and outside should be counted apart (%d %d)", has_cockpit, has_outside);
        char p[300]; snprintf(p, sizeof p, "%stest_log.txt", plat_data_dir());
        FILE *f = fopen(p, "r"); char first[200] = "";
        if (f) { if (!fgets(first, sizeof first, f)) first[0] = 0; fclose(f); }
        CHECK(strstr(first, "test log") != NULL, "test_log.txt should be written ('%s')", first);
        press(BTN_CIRCLE);
        CHECK(G.mode == M_SETTINGS, "O on the test log should go back to the Settings top page");
        press(BTN_CIRCLE);
        /* the next start tells about a crash: a new crash dump appeared since the last run */
        testlog_write();
        setenv("WARTHOG_FAKE_DUMPS", "2", 1);
        testlog_init();
        n = testlog_lines(lines, TESTLOG_LINES);
        int crashed = 0;
        for (int i = 0; i < n; i++) if (strstr(lines[i], "CRASHED")) crashed = 1;
        CHECK(crashed, "a new crash dump should show as a crash of the last run");
        printf("  test log: %s\n  %s\n", lines[1], lines[2]);
        unsetenv("WARTHOG_FAKE_DUMPS");
        testlog_init();
        n = testlog_lines(lines, TESTLOG_LINES);
        crashed = 0;
        for (int i = 0; i < n; i++) if (strstr(lines[i], "CRASHED")) crashed = 1;
        CHECK(!crashed, "with no new crash dumps the last run should not show as a crash");
    }
    G.mode = M_HELP; run(0.2f); snap("36_help");
    {
        /* the controls come in pages: R turns forward, L back, a tap on a tab jumps there */
        int n = ui_help_pages(), p0 = ui_help_page();
        press(BTN_R); run(0.1f);
        CHECK(ui_help_page() == (p0 + 1) % n && G.mode == M_HELP, "R should turn the controls page (%d)", ui_help_page());
        snap("36b_help_engines");
        press(BTN_L); run(0.1f);
        CHECK(ui_help_page() == p0, "L should turn back (%d)", ui_help_page());
        float tw = (SCREEN_W - 80) / (float)n;
        tap(40 + tw * (n - 1) + tw / 2, 58 + 22); run(0.1f);
        CHECK(ui_help_page() == n - 1 && G.mode == M_HELP, "a tap on the last tab should show the credits (%d)", ui_help_page());
        snap("36c_help_credits");
        tap(40 + tw * 2 + tw / 2, 58 + 22); run(0.1f);
        snap("36d_help_weapons");
        /* the controls tabs are back to how they were: no MAP tab (plus the B-1B page = 8) */
        CHECK(n == 8, "the controls should have their usual pages again (%d)", n);
        /* the airport diagram is page 2 of the world map (MAP button in the radial menu): L / R switch pages, never zoom */
        {
            Airport mapap;
            world_start_airport(&mapap);
            double ox = G.ac.x, oz = G.ac.z;
            float ohdg = G.ac.heading;
            G.ac.x = mapap.x; G.ac.z = mapap.z; G.ac.heading = mapap.hdg;
            G.back_mode = M_FLY; G.mode = M_MAP; G.map_cx = mapap.x; G.map_cz = mapap.z; G.map_zoom = 1; G.map_page = 0;
            run(0.1f);
            int z0 = G.map_zoom;
            press(BTN_R); run(0.1f);
            CHECK(ui_map_page() == 1 && G.mode == M_MAP, "R in the world map should show the airport map (%d)", ui_map_page());
            CHECK(G.map_zoom == z0, "R should not zoom the map (%d)", G.map_zoom);
            snap("36e_map_airport");
            press(BTN_L); run(0.1f);
            CHECK(ui_map_page() == 0 && G.mode == M_MAP, "L should turn back to the world map (%d)", ui_map_page());
            CHECK(G.map_zoom == z0, "L should not zoom the map (%d)", G.map_zoom);
            press(BTN_DOWN); run(0.1f);
            CHECK(G.map_zoom == z0 + 1, "up/down should still zoom the world map (%d)", G.map_zoom);
            press(BTN_UP); run(0.1f);
            press(BTN_R); run(0.1f);
            /* away from the field: the mark clamps to the edge and the distance is shown */
            G.ac.x = mapap.x + 9000; G.ac.z = mapap.z;
            run(0.05f);
            snap("36f_map_airport_away");
            press(BTN_CIRCLE); run(0.1f);
            CHECK(G.mode == M_FLY, "O should leave the airport map back to flying (%d)", G.mode);
            G.ac.x = ox; G.ac.z = oz; G.ac.heading = ohdg;
            G.mode = M_HELP;
        }
        press(BTN_CIRCLE); run(0.1f);
        CHECK(G.mode != M_HELP, "O should close the controls");
        int back = G.mode;
        G.mode = M_HELP; tap(40 + tw / 2, 58 + 22); run(0.1f);
        /* the round menu button (on foot here): a thumb a little off it still opens it, a tap on nothing closes it */
        G.mode = M_WALK;
        float hx, hy, mx, my;
        ui_hub_pos(&hx, &hy);
        CHECK(ui_hud_touch(hx - 40, hy) == HB_HUB && ui_ring_open(), "a tap just off the corner button opens the menu");
        CHECK(ui_hud_item_pos(HB_MAP, &mx, &my), "MAP is in the menu");
        CHECK(ui_hud_touch(mx + 14, my - 10) == HB_MAP && !ui_ring_open(), "a tap a little off MAP counts, and closes the menu");
        ui_hud_touch(hx, hy);
        CHECK(ui_hud_touch(300, 200) == HB_HUB && !ui_ring_open(), "a tap away from the buttons only closes the menu");
        CHECK(ui_hud_touch(300, 200) == 0, "with the menu shut, a tap away hits nothing");
        G.mode = back;
    }
    game_start_walk();   /* back at the foot of the ladder */
    run(2.5f);
    CHECK(G.ladder == 0, "the ladder should go back up after climbing down (%.2f)", G.ladder);
    CHECK(strstr(G.walk_prompt, "Open the boarding ladder") != NULL, "at the ladder: '%s'", G.walk_prompt);

    /* boarding: open the ladder, climb up, strap in. With the buttons swapped above, O does X's job */
    press(BTN_CIRCLE);
    btn_reset();
    settings_save();
    CHECK(G.mode == M_BOARD, "X at the ladder should start boarding (mode %d)", G.mode);
    for (int i = 0; i < 60 * 3 && G.mode == M_BOARD && G.board_phase < B_LADDER; i++) frame();
    run(0.9f); snap("21_board_ladder_opening");
    for (int i = 0; i < 60 * 4 && G.mode == M_BOARD && G.board_phase < B_CLIMB; i++) frame();
    CHECK(G.ladder >= 1, "the ladder should be all the way down before the climb (%.2f)", G.ladder);
    run(0.3f); snap("22_board_ladder_down");
    run(1.4f); snap("23_board_climbing");
    for (int i = 0; i < 60 * 4 && G.mode == M_BOARD && G.board_phase < B_STEPIN; i++) frame();
    run(0.75f); snap("24_board_step_in");
    for (int i = 0; i < 60 * 4 && G.mode == M_BOARD && G.board_phase < B_STRAP; i++) frame();
    run(0.6f); snap("25_board_strap_lap");
    run(1.9f); snap("26_board_strap_shoulder");
    run(1.5f); snap("27_board_strapped");
    for (int i = 0; i < 60 * 10 && G.mode == M_BOARD; i++) frame();
    CHECK(G.mode == M_FLY && G.cam_shown == CAM_COCKPIT, "boarding should end in the cockpit view (mode %d cam %d)", G.mode, G.cam_shown);
    run(2.5f);
    CHECK(G.ladder == 0, "the ladder should be put away once you are in (%.2f)", G.ladder);
    snap("28_board_in_seat");

    /* the PLANE button from the far side of the jet boards too, and circle skips it */
    tap_hud(2); run(0.5f);
    G.walk_x = a->x + a->rot[0] * 3.0f; G.walk_z = a->z + a->rot[2] * 3.0f;
    run(0.2f);
    tap_hud(2);
    run(0.2f);
    CHECK(G.mode == M_BOARD, "PLANE button should start boarding (mode %d)", G.mode);
    run(0.5f);
    G.cam = CAM_CHASE;
    press(BTN_CIRCLE);
    CHECK(G.mode == M_FLY && G.cam_shown == CAM_COCKPIT, "circle should skip to the seat (mode %d)", G.mode);
    run(2.5f);

    /* night and the crash screen */
    G.env.time = env_day(&G.env) * 86400.0 + 22.5 * 3600.0;
    run(1);
    snap("40_night_cockpit");
    /* night vision */
    tap_hud(5);
    run(0.3f);
    CHECK(G.nvg, "NVG button should switch night vision on");
    snap("41_nvg_cockpit");
    for (int i = 0; i < 8 && G.cam_shown != CAM_CHASE; i++) { tap_hud(0); run(0.1f); }
    run(1.5f);
    snap("42_nvg_outside");
    for (int i = 0; i < 8 && G.cam_shown != CAM_COCKPIT; i++) { tap_hud(0); run(0.1f); }
    tap_hud(5);
    run(0.3f);
    CHECK(!G.nvg, "NVG button should switch night vision off again");
    weapons_test(&ap);
    campaign_test(&ap);
    threat_test(&ap);
    escort_test(&ap);
    csar_test(&ap);
    spotter_test(&ap);
    flight_model_test(&ap);
    eject_test(&ap);
    mig_test(&ap);
    training_test();
    radio_test(&ap);
    rain_test(&ap);
    weather_test(&ap);
    crew_test(&ap);
    traffic_test(&ap);
    flyers_test(&ap);
    tower_test(&ap);
    roster_test(&ap);
    career_test();
    warmap_test();
    emerg_test(&ap);
    rooms_test(&ap);
    tanker_test(&ap);
    strip_test(&ap);
    replay_test(&ap);
    enemy_test(&ap);
    damage_test(&ap);
    war_end_test(&ap);
    barracks_test(&ap);
    exchange_test(&ap);
    {
        double x, z;
        airport_point(&ap, -20000, 0, &x, &z);
        ac_init(a, PLANE_A10, x, z, ap.hdg);
        a->on_ground = 0; a->y = ap.elev + 800; a->park_brake = 0;
        a->vel[0] = sinf(ap.hdg) * 120; a->vel[2] = cosf(ap.hdg) * 120;
        a->gear = 0; a->gear_down = 0; a->throttle = 1;
        G.set.assist = 1;
    }
    for (int i = 0; i < 60 * 180 && G.mode != M_CRASH; i++) { in.ly = -1; frame(); }
    in.ly = 0;
    run(2);
    snap("50_crash");
    listen("crash", 2);
    CHECK(G.mode == M_CRASH, "a dive should end in a crash");
    press(BTN_CROSS); run(0.5f);
    CHECK(G.mode == M_FLY && !a->crashed && a->on_ground && a->eng_state[0] == SYS_OFF, "after a crash a new jet waits cold and dark on the ramp");
    snap("51_recovered");
    save_files_test();
    map_test();
    towns_test();
    cold_ramp_test(&ap);
    pits_survey();
    board_types_test();
    b1b_test();
    two_aircraft_tests(&ap);

    if (timing_scenes) printf("  TIME average over %d pictures: %.3f ms\n", timing_scenes, timing_total / timing_scenes);
    printf(failures ? "\n%d problem(s)\n" : "\nall checks passed\n", failures);
    return failures ? 1 : 0;
}
