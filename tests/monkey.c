#define _POSIX_C_SOURCE 199309L
/* monkey.c - the "monkey" robot: plays the game with random buttons, sticks and taps, and jumps into
 * random situations (every mission type, walking, the truck, boarding, menus, saving and loading,
 * night, crashes). After every frame it checks that nothing went wrong: no impossible numbers,
 * no broken triangles, a menu it can always get out of. Best run with the memory checkers on:
 *   make -C tests monkey_asan && ./tests/monkey_asan 120 4
 * Arguments: game seconds per run, number of runs, first random seed. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/game.h"
#include "../src/audio.h"
#include "../src/cockpit.h"
#include "../src/weapons.h"
#include "../src/eject.h"
#include "../src/campaign.h"
#ifdef R3D_GPU
#include "../src/r3d_gpu.h"
#endif

extern int soft_draw;
extern long soft_bad;
static Input in;
static unsigned rng = 1;
static double t_game;
static int problems;
static const char *chapter = "start";

static unsigned rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
static float frand(void) { return (rnd() & 0xffffff) / 16777216.0f; }
static float frand2(void) { return frand() * 2 - 1; }

#define BAD(...) do { problems++; if (problems <= 40) { printf("PROBLEM (seed %u, %.1f s, %s, mode %d): ", rng_seed, t_game, chapter, G.mode); printf(__VA_ARGS__); printf("\n"); } } while (0)
static unsigned rng_seed;

static int fin(double v) { return isfinite(v); }

/* the things that must always be true */
static void check(void)
{
    Aircraft *a = &G.ac;
    if (G.mode < M_TITLE || G.mode > M_WAREND) BAD("unknown mode");
    if (!fin(a->x) || !fin(a->y) || !fin(a->z)) BAD("jet position is not a number");
    for (int k = 0; k < 3; k++) if (!fin(a->vel[k]) || !fin(a->rate[k])) { BAD("jet speed or turn rate is not a number"); break; }
    for (int k = 0; k < 9; k++) if (!fin(a->rot[k])) { BAD("jet attitude is not a number"); break; }
    if (!fin(a->fuel) || a->fuel < -1) BAD("fuel %.1f", a->fuel);
    if (!fin(a->throttle) || !fin(a->ias)) BAD("throttle or speed is not a number");
    if (a->type < 0 || a->type >= NUM_PLANES) BAD("plane type %d", a->type);
    if (!fin(G.walk_x) || !fin(G.walk_y) || !fin(G.walk_z) || !fin(G.walk_yaw)) BAD("walking position is not a number");
    if (!fin(G.car_x) || !fin(G.car_y) || !fin(G.car_z) || !fin(G.car_yaw) || !fin(G.car_speed)) BAD("truck position is not a number");
    if (!fin(G.look_yaw) || !fin(G.look_pitch)) BAD("look direction is not a number");
    if (!fin(G.env.time)) BAD("clock is not a number");
    if (CAMP.state < CS_NONE || CAMP.state > CS_LOST) BAD("sortie state %d", CAMP.state);
    if (CAMP.state != CS_NONE && (CAMP.m.type < 0 || CAMP.m.type >= MIS_TYPES)) BAD("mission type %d", CAMP.m.type);
    if (!fin(CAMP.front_km)) BAD("front line is not a number");
    for (int k = 0; k < CAMP_SECTORS; k++) if (!fin(CAMP.sector[k])) { BAD("front sector is not a number"); break; }
    for (int i = 0; i < MAX_TOASTS; i++) if (!memchr(G.toast[i].text, 0, sizeof G.toast[i].text)) BAD("message text not ended");
    if (!memchr(G.walk_prompt, 0, sizeof G.walk_prompt)) BAD("walking prompt not ended");
    if (soft_bad) { BAD("%ld broken triangles drawn", soft_bad); soft_bad = 0; }
}

static int draw_every = 7;
static long frames;
static void frame(void)
{
    soft_draw = (frames++ % draw_every) == 0;
    Input use = in;
    game_frame(&use, 1.0f / 60.0f);
    in.pressed = 0;
    in.tapped = 0;
    t_game += 1.0 / 60.0;
    check();
}
static void run(float secs) { for (int i = 0; i < (int)(secs * 60); i++) frame(); }
static void press(unsigned b) { in.pressed |= b; in.held |= b; frame(); in.held &= ~b; frame(); }

static const unsigned ALL_BTN[] = {BTN_UP, BTN_DOWN, BTN_LEFT, BTN_RIGHT, BTN_CROSS, BTN_CIRCLE, BTN_SQUARE, BTN_TRIANGLE, BTN_L, BTN_R, BTN_START, BTN_SELECT};

/* a burst of random play: buttons, sticks and touches */
static void random_play(float secs, int allow_start)
{
    int n = (int)(secs * 60);
    for (int i = 0; i < n; i++) {
        if (rnd() % 12 == 0) {
            in.lx = frand2(); in.ly = frand2(); in.rx = frand2() * (rnd() % 3 == 0); in.ry = frand2() * (rnd() % 3 == 0);
            in.zoom = rnd() % 4 == 0 ? 1.0f + frand2() * 0.15f : 0;   /* swipe zoom on the rear touchpad */
            in.held = 0;
            for (int b = 0; b < 12; b++) if (rnd() % 9 == 0) in.held |= ALL_BTN[b];
            if (!allow_start) in.held &= ~BTN_START;
        }
        if (rnd() % 25 == 0) {
            unsigned b = ALL_BTN[rnd() % 12];
            if (b != BTN_START || allow_start) { in.pressed |= b; in.held |= b; }
        }
        if (rnd() % 40 == 0) { in.tapped = 1; in.touching = 1; in.tx = frand() * SCREEN_W; in.ty = frand() * SCREEN_H; }
        else if (in.touching && rnd() % 6 == 0) in.touching = 0;
        else if (in.touching) { in.tx += frand2() * 12; in.ty += frand2() * 12; }
        frame();
    }
    memset(&in, 0, sizeof in);
}

static int playable(int m) { return m == M_FLY || m == M_WALK || m == M_DRIVE; }

/* from wherever we are, the usual buttons must get back to playing within a few presses */
static void escape(void)
{
    static const unsigned seq[] = {BTN_CIRCLE, BTN_CIRCLE, BTN_CROSS, BTN_START, BTN_CIRCLE, BTN_CROSS};
    memset(&in, 0, sizeof in);
    int trail[40], nt = 0;
    for (int k = 0; k < 36 && !playable(G.mode); k++) {
        trail[nt++] = G.mode;
        if (G.mode == M_BOARD) { run(0.5f); continue; }   /* boarding finishes by itself */
        if (G.mode == M_EJECT) { for (int i = 0; i < 60 * 240 && G.mode == M_EJECT; i++) frame(); continue; }   /* so does the chute */
        if (G.mode == M_TITLE) { for (int i = 0; i < 5; i++) press(BTN_UP); press(BTN_CROSS); }   /* Continue or New game */
        else if (G.mode == M_CRASH || G.mode == M_DEBRIEF || G.mode == M_WAREND) press(BTN_CROSS);
        else press(seq[k % 6]);
        run(0.2f);
    }
    if (!playable(G.mode)) {
        char t[200] = "";
        for (int i = 0; i < nt; i++) { char b[8]; snprintf(b, sizeof b, " %d", trail[i]); strncat(t, b, sizeof t - strlen(t) - 1); }
        BAD("stuck: the usual buttons don't get back to playing (modes:%s)", t);
        game_new();
    }
}

static void teleport_air(double x, double z, double agl, float hdg, float spd)
{
    Aircraft *a = &G.ac;
    a->x = x; a->z = z; a->y = world_height(x, z) + agl;
    a->on_ground = 0; a->park_brake = 0; a->gear = 0; a->gear_down = 0; a->flaps = 0; a->canopy_open = 0; a->canopy = 0;
    rot_from_hpb(a->rot, hdg, 0, 0);
    memset(a->rate, 0, sizeof a->rate);
    for (int k = 0; k < 3; k++) a->vel[k] = a->rot[6 + k] * spd;
    a->throttle = 0.8f;
    G.chase_hdg = hdg;
}

static int base_airport(Airport *ap) { return world_start_airport(ap); }

static void park_at_base(void)
{
    Airport ap;
    if (!base_airport(&ap)) return;
    double x, z;
    airport_point(&ap, -ap.len / 2 + 40, 0, &x, &z);
    ac_init(&G.ac, PLANE_A10, x, z, ap.hdg);
    G.ac.park_brake = 1; G.ac.throttle = 0;
    G.mode = M_FLY;
    run(1.0f);
}

/* ---- the situations the monkey jumps into ---- */

static void sc_sortie(void)
{
    int type = rnd() % MIS_TYPES;
    chapter = campaign_type_name(type);
    if (CAMP.state != CS_NONE) campaign_abort();
    park_at_base();
    campaign_set_offer(0, type);
    G.back_mode = M_FLY; G.mode = M_BRIEF; G.cursor2 = 0;
    run(0.2f);
    press(BTN_CROSS);   /* take the first offer: the loadout screen */
    run(0.2f);
    for (int i = rnd() % 4; i > 0; i--) press(rnd() & 1 ? BTN_RIGHT : BTN_LEFT);
    press(BTN_CIRCLE);  /* close the loadout: fly */
    run(0.3f);
    if (CAMP.state != CS_ACTIVE) { BAD("the briefing and loadout didn't start the sortie (state %d)", CAMP.state); return; }
    /* fly in from somewhere 3 to 9 km out */
    float hdg = frand() * 6.283f;
    double d = 3000 + frand() * 6000;
    double x = CAMP.m.x - sinf(hdg) * d, z = CAMP.m.z - cosf(hdg) * d;
    teleport_air(x, z, 150 + frand() * 1200, world_bearing(x, z, CAMP.m.x, CAMP.m.z), 110 + frand() * 60);
    if (rnd() % 2) weapons_set_armed(1);
    random_play(6 + frand() * 14, 0);
    /* sometimes finish it: everything in the target area destroyed, then home */
    if (rnd() % 2 && G.mode == M_FLY && !G.ac.crashed) {
        const Target *t;
        int n = weapons_targets(&t);
        for (int i = 0; i < n; i++) if (t[i].group == 1 && t[i].side == 0 && t[i].alive) weapons_hit_target(i, 9999);
        run(1 + frand() * 3);
        /* now and then this sortie ends the war, one way or the other */
        if (rnd() % 5 == 0) {
            float f = rnd() % 2 ? CAMP_HQ_KM - 0.5f : CAMP_BASE_FALLS + 0.5f;
            for (int k = 0; k < CAMP_SECTORS; k++) CAMP.sector[k] = f;
        }
        park_at_base();
        run(0.5f);
        if (CAMP.state != CS_NONE && CAMP.airborne && G.mode != M_DEBRIEF) BAD("parked at base after a sortie but no debrief (state %d)", CAMP.state);
        if (G.mode == M_DEBRIEF) { run(0.3f); random_play(0.5f, 0); }
        if (CAMP.over && G.mode != M_WAREND && G.mode != M_TITLE && G.mode != M_DEBRIEF) BAD("the war is over but the end screen is not up (mode %d)", G.mode);
    }
}

static void sc_walk_and_truck(void)
{
    chapter = "walk/truck";
    park_at_base();
    G.ac.eng_state[0] = G.ac.eng_state[1] = SYS_OFF;
    if (!game_can_walk()) return;
    game_start_walk();
    run(0.5f);
    if (G.car_placed && rnd() % 2) {
        float sy = sinf(G.car_yaw), cy = cosf(G.car_yaw);
        G.walk_x = G.car_x - cy * 1.45 - sy * 0.3; G.walk_z = G.car_z + sy * 1.45 - cy * 0.3;
        G.walk_yaw = G.car_yaw + 1.57f;
        run(0.3f);
        press(BTN_CROSS);
        if (G.mode == M_DRIVE) {
            chapter = "truck";
            in.held = BTN_R; in.lx = frand2() * 0.6f; run(2 + frand() * 6); memset(&in, 0, sizeof in);
        }
    }
    random_play(4 + frand() * 8, 0);
    if (rnd() % 3 == 0 && G.mode == M_WALK) { chapter = "boarding"; game_start_board(); random_play(frand() * 3, 0); run(12); }
}

static void sc_menus(void)
{
    static const int modes[] = {M_PAUSE, M_MAP, M_SETTINGS, M_HELP, M_BRIEF, M_LOADOUT, M_JOBS, M_FUEL, M_HANGAR};
    int m = modes[rnd() % 9];
    chapter = "menus";
    if (m == M_LOADOUT || m == M_BRIEF || m == M_FUEL || m == M_HANGAR || m == M_JOBS) park_at_base();
    G.back_mode = rnd() % 3 ? M_FLY : M_WALK;
    if (G.back_mode == M_WALK && !game_can_walk()) G.back_mode = M_FLY;
    if (G.back_mode == M_WALK) game_start_walk();
    G.mode = m; G.cursor = G.cursor2 = 0;
    random_play(2 + frand() * 6, 1);
}

static void sc_save_load(void)
{
    chapter = "save/load";
    game_save();
    random_play(frand() * 2, 0);
    if (!game_load()) BAD("a save just made would not load");
    if (G.ac.type != PLANE_A10) BAD("the loaded save is not the A-10 (%d)", G.ac.type);
    random_play(1 + frand() * 3, 0);
}

static void sc_night(void)
{
    chapter = "night";
    G.env.time = env_day(&G.env) * 86400.0 + frand() * 86400.0;
    if (rnd() % 2) G.nvg = !G.nvg;
    random_play(2 + frand() * 5, 0);
}

static void a_belly(const Airport *ap)
{
    Aircraft *a = &G.ac;
    double x, z;
    airport_point(ap, -ap->len / 2 + 200 + frand() * 600, frand2() * 10, &x, &z);
    ac_init(a, PLANE_A10, x, z, ap->hdg + frand2() * 0.1f);
    a->on_ground = 0; a->park_brake = 0; a->gear = 0; a->gear_down = 0;
    a->y = world_height(x, z) + PLANES[PLANE_A10].fus_h * 0.5f + frand() * 1.5f;
    rot_from_hpb(a->rot, a->heading, 0.04f, frand2() * 0.1f);
    float sp = 50 + frand() * 80;
    for (int k = 0; k < 3; k++) a->vel[k] = a->rot[6 + k] * sp;
    a->vel[1] = -frand() * 3;
}

static void sc_crash(void)
{
    chapter = "crash";
    /* the robot jumps straight into the air: a wrecked jet, or a walk after an ejection, is put
     * right first, as the game does when a new jet is fetched */
    if (G.ac.crashed || eject_active()) game_recover();
    Airport ap;
    if (!base_airport(&ap)) return;
    double x, z;
    airport_point(&ap, -15000 + frand() * 5000, frand2() * 3000, &x, &z);
    teleport_air(x, z, 400 + frand() * 400, frand() * 6.283f, 130);
    G.mode = M_FLY;
    int how = rnd() % 3;
    if (how == 1) {
        /* eject: random stick under the chute, maybe the pause menu, then the helicopter or a walk */
        game_action(ACT_EJECT, 0); game_action(ACT_EJECT, 0);
        if (G.mode != M_EJECT) BAD("two pulls of the handle didn't eject (mode %d)", G.mode);
        random_play(3 + frand() * 6, 0);
        for (int i = 0; i < 60 * 240 && G.mode == M_EJECT; i++) { in.lx = frand2(); in.rx = frand2() * 0.5f; frame(); }
        memset(&in, 0, sizeof in);
        if (G.mode == M_EJECT) BAD("still under the chute after 4 minutes");
        random_play(2 + frand() * 6, 0);
        return;
    }
    if (how == 2) {
        /* gear up onto the ground: a belly slide (or a crash), then the crash landing screen */
        a_belly(&ap);
        for (int i = 0; i < 60 * 60 && G.mode == M_FLY; i++) frame();
        if (G.mode == M_CRASH && G.ac.crashed == CRASH_LANDED && rnd() % 2) { press(BTN_SQUARE); random_play(2 + frand() * 4, 0); }
        return;
    }
    for (int i = 0; i < 60 * 90 && G.mode != M_CRASH; i++) { in.ly = 1; in.lx = 0.3f; frame(); }
    memset(&in, 0, sizeof in);
    if (G.mode != M_CRASH) BAD("a dive into the ground didn't crash");
    run(1);
}

/* the clickable cockpit: look somewhere, tap the switches that can be seen, zoom a side screen and
 * press the buttons round it (the targeting pod page among them), the HUD buttons (WING, ARM, NVG) */
static void sc_cockpit(void)
{
    chapter = "cockpit";
    if (G.mode != M_FLY) return;
    G.cam = G.cam_shown = CAM_COCKPIT;
    for (int k = 0; k < 12 && G.mode == M_FLY; k++) {
        G.look_yaw = frand2() * 2.8f; G.look_pitch = frand2() * 0.9f;
        soft_draw = 1; frame();
        CockpitTag t[40];
        int n = cockpit_tags(&G.ac, t, 40);
        if (n > 0) { int i = rnd() % n; in.tapped = 1; in.touching = 1; in.tx = t[i].x; in.ty = t[i].y; frame(); in.touching = 0; frame(); }
        float x, y;
        G.look_yaw = 0; G.look_pitch = 0;
        soft_draw = 1; frame();
        if (rnd() % 2 && cockpit_find_action(rnd() & 1 ? ACT_MFD_L : ACT_MFD_R, &x, &y)) {
            in.tapped = 1; in.touching = 1; in.tx = x; in.ty = y; frame(); in.touching = 0; frame();
            for (int b = 0; b < 4; b++) {   /* a button round the zoomed screen */
                float p = 12 + (rnd() % 5) * 9 + 2, ox, oy;
                switch (rnd() % 4) { case 0: ox = p; oy = 2.5f; break; case 1: ox = 61.5f; oy = p; break; case 2: ox = p; oy = 61.5f; break; default: ox = 2.5f; oy = p; }
                in.tapped = 1; in.touching = 1; in.tx = 264 + ox * 6.75f; in.ty = 56 + oy * 6.75f; frame(); in.touching = 0; frame();
                if (rnd() % 3 == 0) { in.tapped = 1; in.touching = 1; in.tx = 264 + frand() * 432; in.ty = 56 + frand() * 432; frame(); in.touching = 0; frame(); }
            }
            run(0.5f);
        }
        if (rnd() % 3 == 0) { int h = 5 + rnd() % 3; in.tapped = 1; in.touching = 1; in.tx = 566 + h * 55 + 26; in.ty = 27; frame(); in.touching = 0; frame(); }
        random_play(0.3f + frand(), 0);
    }
}

static void sc_free(void)
{
    chapter = "free play";
    random_play(4 + frand() * 10, rnd() % 4 == 0);
}

/* ---- damaged save files: cut short (the Vita switched off while saving) or with bytes changed ---- */

static long read_all(const char *name, unsigned char *buf, long max)
{
    char p[300];
    snprintf(p, sizeof p, "%s%s", plat_data_dir(), name);
    FILE *f = fopen(p, "rb");
    if (!f) return -1;
    long n = (long)fread(buf, 1, max, f);
    fclose(f);
    return n;
}

static void write_all(const char *name, const unsigned char *buf, long n)
{
    char p[300];
    snprintf(p, sizeof p, "%s%s", plat_data_dir(), name);
    FILE *f = fopen(p, "wb");
    if (!f) return;
    fwrite(buf, 1, n, f);
    fclose(f);
}

static void damage_files(int rounds)
{
    static const char *names[] = {"save.bin", "settings.bin", "campaign.bin"};
    static unsigned char good[3][65536], bad[65536];
    long len[3];
    game_new();
    game_save();
    settings_save();
    for (int k = 0; k < 3; k++) len[k] = read_all(names[k], good[k], sizeof good[k]);
    for (int r = 0; r < rounds; r++) {
        int k = rnd() % 3;
        if (len[k] <= 8) continue;
        long n = len[k];
        memcpy(bad, good[k], n);
        switch (rnd() % 4) {
        case 0: n = rnd() % n; break;                                                /* cut short */
        case 1: for (int i = 0; i < 1 + (int)(rnd() % 8); i++) bad[8 + rnd() % (n - 8)] = (unsigned char)rnd(); break;
        case 2: for (long i = 8; i < n; i++) bad[i] = (unsigned char)rnd(); break;   /* the header kept, the rest junk */
        default: for (long i = 8; i < n; i += 4) { float v = (rnd() & 1) ? NAN : 1e30f; memcpy(bad + i, &v, 4); } break;
        }
        write_all(names[k], bad, n);
        chapter = names[k];
        game_init();                 /* reads the settings */
        G.back_mode = M_TITLE; ui_settings_open(M_TITLE);
        soft_draw = 1;
        press(BTN_CROSS); for (int i = 0; i < 13; i++) { press(BTN_DOWN); }
        press(BTN_CIRCLE); press(BTN_DOWN); press(BTN_CROSS); for (int i = 0; i < 12; i++) { press(BTN_DOWN); }
        press(BTN_CIRCLE); press(BTN_CIRCLE);
        if (game_load()) { G.mode = M_FLY; run(0.5f); G.back_mode = M_FLY; G.mode = M_BRIEF; G.cursor2 = 0; run(0.2f); press(BTN_DOWN); press(BTN_DOWN); press(BTN_CROSS); run(0.2f); press(BTN_CIRCLE); run(1); }
        else { campaign_load(); G.back_mode = M_FLY; G.mode = M_BRIEF; run(0.2f); }
        escape();
        write_all(names[k], good[k], len[k]);
    }
    game_init();
}

/* memory in use now (kB, Linux only): it must not keep growing the longer the game runs */
static long mem_kb(void)
{
    FILE *f = fopen("/proc/self/status", "r");
    char line[128];
    long kb = -1;
    while (f && fgets(line, sizeof line, f)) if (strncmp(line, "VmRSS:", 6) == 0) kb = atol(line + 6);
    if (f) fclose(f);
    return kb;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    float secs = argc > 1 ? (float)atof(argv[1]) : 120;
    int runs = argc > 2 ? atoi(argv[2]) : 3;
    unsigned seed0 = argc > 3 ? (unsigned)atoi(argv[3]) : 1;
    if (getenv("MONKEY_DRAW")) draw_every = atoi(getenv("MONKEY_DRAW"));
    if (draw_every < 1) draw_every = 1;
#ifdef R3D_GPU
    r3dg_init();
#endif
    game_init();
    btn_reset();
    if (getenv("MONKEY_FILES")) {
        rng_seed = 99; rng = 99;
        damage_files(atoi(getenv("MONKEY_FILES")));
        printf("damaged files: %d problem(s)\n", problems);
    }
    for (int r = 0; r < runs; r++) {
        rng_seed = seed0 + r;
        rng = rng_seed * 2654435761u | 1;
        t_game = 0;
        G.time_real = 1.25f + r;
        G.set.start_in = rnd() & 1;
        game_new();
        if (G.mode == M_WALK) { run(2); game_back_to_cockpit(); }   /* woke in the barracks: straight to the jet */
        G.set.assist = rnd() & 1;
        game_autostart();
        run(60);
        int before = problems;
        long mem0 = mem_kb(), mem_half = -1;
        while (t_game < secs) {
            if (mem_half < 0 && t_game > secs / 2) mem_half = mem_kb();
            switch (rnd() % 10) {
            case 0: case 1: case 2: sc_sortie(); break;
            case 3: sc_walk_and_truck(); break;
            case 4: sc_menus(); break;
            case 5: sc_save_load(); break;
            case 6: sc_night(); break;
            case 7: sc_crash(); break;
            case 8: if (rnd() & 1) { sc_sortie(); sc_cockpit(); } else sc_cockpit(); break;
            default: sc_free(); break;
            }
            escape();
        }
        printf("run %d (seed %u): %.0f game seconds, %ld frames, %d problem(s), memory %ld -> %ld -> %ld kB\n", r, rng_seed, t_game, frames, problems - before, mem0, mem_half, mem_kb());
    }
    btn_reset();
    printf(problems ? "\n%d problem(s)\n" : "\nno problems\n", problems);
    return problems ? 1 : 0;
}
