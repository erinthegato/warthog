/* demo.c - "warthog --shots folder": plays a few scenes by itself and saves screenshots, so the
 * PC build can be checked without anyone at the keyboard (the build machine does this). */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <SDL.h>
#include "pc.h"
#include "game.h"
#include "world.h"
#include "sim.h"

void pc_shot_next_frame(const char *path);
static char g_dir[900];
static Input g_in;

static void frames(int n)
{
    for (int i = 0; i < n; i++) {
        game_frame(&g_in, 1.0f / 60.0f);
        g_in.pressed = 0;
        g_in.tapped = 0;
        g_in.ext_pressed = 0;
    }
}

static void shot(const char *name)
{
    static char path[1000];
    snprintf(path, sizeof path, "%s/%s.bmp", g_dir, name);
    pc_shot_next_frame(path);
    frames(1);
}

static void fly_at(const Airport *ap, double along, double across, double agl, float speed)
{
    Aircraft *a = &G.ac;
    double x, z;
    airport_point(ap, along, across, &x, &z);
    a->x = x; a->z = z; a->y = world_height(x, z) + agl;
    a->on_ground = 0; a->park_brake = 0; a->gear = 0; a->gear_down = 0; a->flaps = 0;
    a->canopy_open = 0; a->canopy = 0;
    a->eng_state[0] = a->eng_state[1] = SYS_RUN;
    a->eng_n[0] = a->eng_n[1] = 0.9f;
    a->thr_cut[0] = a->thr_cut[1] = 0;
    a->pump[0] = a->pump[1] = 1;
    a->engine_on = 1;
    a->engine_rpm = 0.9f;
    rot_from_hpb(a->rot, ap->hdg, 0, 0);
    memset(a->rate, 0, sizeof a->rate);
    for (int k = 0; k < 3; k++) a->vel[k] = a->rot[6 + k] * speed;
    a->throttle = 0.8f;
    a->ap_on = 0;
    G.chase_hdg = ap->hdg;
}

int pc_demo_run(const char *dir)
{
    snprintf(g_dir, sizeof g_dir, "%s", dir);
    memset(&g_in, 0, sizeof g_in);
    frames(120);
    shot("01_title");
    game_new();
    G.set.crew = 0;
    frames(60);
    shot("02_cockpit_parked");
    /* the parked jet from outside, close to the nose: the PC's finer model (round wheels, the gun's barrels) */
    {
        int cam = G.cam, shown = G.cam_shown;
        G.cam = CAM_ORBIT; G.cam_shown = CAM_ORBIT;
        G.orbit_dist = 16; G.orbit_pitch = 0.10f; G.orbit_yaw = G.ac.heading + 0.75f;
        frames(3);
        shot("09_plane_close");
        G.orbit_yaw = G.ac.heading + 2.6f;
        frames(3);
        shot("10_plane_rear");
        /* how long a frame takes with the finer plane and with the Vita's (a slow software GPU here) */
        double ms[2];
        int keep = PC.plane_hi;
        for (int k = 0; k < 2; k++) {
            PC.plane_hi = !k;
            frames(10);
            Uint64 t0 = SDL_GetPerformanceCounter();
            frames(60);
            ms[k] = (double)(SDL_GetPerformanceCounter() - t0) * 1000.0 / SDL_GetPerformanceFrequency() / 60;
        }
        PC.plane_hi = keep;
        printf("plane detail: %.1f ms a frame with the PC model close by, %.1f ms with the Vita's\n", ms[0], ms[1]);
        G.cam = cam; G.cam_shown = shown; G.orbit_dist = 0;
        frames(5);
    }
    Airport ap;
    world_start_airport(&ap);
    fly_at(&ap, -6000, 0, 300, 140);
    G.mode = M_FLY; G.cam = CAM_COCKPIT; G.cam_shown = CAM_COCKPIT;
    frames(30);
    shot("03_cockpit_flying");
    G.cam = CAM_CHASE; G.cam_shown = CAM_CHASE;
    frames(60);
    shot("04_chase");
    /* the flight stick's axes: full right roll for a second */
    g_in.ext_axes = EXT_AX_STICK | EXT_AX_THROTTLE;
    g_in.ext_roll = 1;
    g_in.ext_throttle = 1;
    frames(60);
    float bank0 = G.ac.bank;
    printf("stick test: bank %.0f degrees after a second of full right stick, throttle %.2f\n", bank0 * 57.3f, G.ac.throttle);
    g_in.ext_roll = 0;
    shot("05_rolling");
    /* hands off for ten seconds: the jet should stay in the air and not run away */
    fly_at(&ap, -6000, 0, 600, 150);
    g_in.ext_roll = 0; g_in.ext_pitch = 0; g_in.ext_yaw = 0;
    frames(600);
    printf("hands off: bank %.0f, pitch %.0f degrees, %.0f m up, crashed %d\n", G.ac.bank * 57.3f, G.ac.pitch * 57.3f, G.ac.agl, G.ac.crashed);
    if (G.ac.crashed) { printf("the jet crashed with hands off\n"); return 1; }
    /* rudder alone: the nose swings and the slip banks the jet the same way */
    fly_at(&ap, -6000, 0, 600, 150);
    g_in.ext_axes = EXT_AX_STICK | EXT_AX_THROTTLE | EXT_AX_RUDDER;
    g_in.ext_yaw = 1;
    frames(120);
    float rb = G.ac.bank;
    printf("rudder test: bank %.0f degrees after two seconds of full right rudder\n", rb * 57.3f);
    g_in.ext_yaw = 0;
    if (rb < 3 / 57.3f) { printf("the rudder did not bank the jet\n"); return 1; }
    /* a stall: slow, stick right back and right rudder, then stick forward to fly out of it */
    fly_at(&ap, -6000, 0, 1500, 75);
    g_in.ext_throttle = 0;
    g_in.ext_pitch = 1; g_in.ext_yaw = 1;
    int stalled = 0;
    for (int i = 0; i < 300; i++) { frames(1); stalled |= G.ac.stall; }
    printf("stall test: stalled %d, bank %.0f, yaw rate %.0f deg/s\n", stalled, G.ac.bank * 57.3f, G.ac.rate[2] * 57.3f);
    g_in.ext_pitch = -0.6f; g_in.ext_yaw = 0; g_in.ext_throttle = 1;
    frames(240);
    printf("recovery: stalled %d, %.0f m up, crashed %d\n", G.ac.stall, G.ac.agl, G.ac.crashed);
    if (G.ac.crashed || G.ac.stall) { printf("the jet did not fly out of the stall\n"); return 1; }
    g_in.ext_pitch = 0;
    g_in.ext_axes = EXT_AX_STICK | EXT_AX_THROTTLE;
    /* the PC settings screens, over the pause menu */
    memset(&g_in, 0, sizeof g_in);
    G.mode = M_PAUSE;
    pc_menu_open(0);
    frames(10);
    shot("06_pc_display");
    pc_menu_open(1);
    frames(10);
    shot("07_flight_stick");
    pc_menu_open(2);
    frames(10);
    shot("08_stick_buttons");
    pc_menu_input(&(Input){.pressed = BTN_START});
    pc_menu_input(&(Input){.pressed = BTN_START});
    if (pc_menu_active()) { printf("the PC settings did not close\n"); return 1; }
    if (fabsf(bank0) < 20 / 57.3f) { printf("the stick did not roll the jet\n"); return 1; }
    return 0;
}
