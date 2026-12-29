/* training.c - the flying lessons (see training.h) */
#include <math.h>
#include <string.h>
#include <stdio.h>
#include "training.h"
#include "game.h"
#include "weapons.h"
#include "migs.h"
#include "eject.h"
#include "campaign.h"
#include "cockpit.h"
#include "audio.h"
#include "world.h"
#include "r3d.h"
#include "tanker.h"
#include "emerg.h"
#include "panels.h"

#define TRAIN_MAGIC 0x4E525457u   /* "WTRN" */
#define KT 1.94384f               /* knots per m/s */

typedef struct {
    const char *text;             /* what to do (a '\n' splits it into two lines) */
    int (*done)(void);            /* 1 once it is done */
    void (*enter)(void);          /* run when the step starts (may be NULL) */
} Step;

typedef struct {
    const char *name, *about;
    void (*setup)(void);
    const Step *steps;
    int n;
} Lesson;

static struct {
    int loaded;
    unsigned passed;              /* a bit for each lesson */
    int lesson, step;             /* lesson -1: none */
    float step_t;                 /* seconds on this step */
    float done_t;                 /* > 0: the lesson is over, the "passed" box shows this long */
    int failed;
    unsigned char alive[MAX_TARGETS];   /* range targets standing, to count kills */
    int kills;                    /* range targets destroyed since the lesson began */
    int mig_kills0;
    int lock_i;                   /* the target locked when the step began, and how hurt it was */
    float lock_hp0;
} T = {0, 0, -1, 0, 0, 0, 0, {0}, 0, 0, -1, 0};

static void path(char *out, int n) { snprintf(out, n, "%straining.bin", plat_data_dir()); }

static void load(void)
{
    if (T.loaded) return;
    T.loaded = 1;
    char p[256];
    path(p, sizeof p);
    FILE *f = load_open(p);
    if (!f) return;
    unsigned head[2] = {0, 0};
    if (fread(head, sizeof head, 1, f) == 1 && head[0] == TRAIN_MAGIC) T.passed = head[1];
    fclose(f);
}

static void save(void)
{
    char p[256];
    plat_make_data_dir();
    path(p, sizeof p);
    FILE *f = save_open(p);
    if (!f) return;
    unsigned head[2] = {TRAIN_MAGIC, T.passed};
    fwrite(head, sizeof head, 1, f);
    save_close(f, p);
}

/* ---- putting the jet in place ---- */

static int home(Airport *ap)
{
    if (airport_by_id(G.home_cell, ap)) return 1;
    return world_start_airport(ap);
}

/* in the air at (x, z), this high above the ground, flying along hdg, gear and flaps up */
static void put_in_air(double x, double z, float agl, float hdg, float pitch, float spd)
{
    Aircraft *a = &G.ac;
    a->x = x; a->z = z; a->y = world_height(x, z) + agl;
    a->on_ground = 0; a->park_brake = 0; a->gear = 0; a->gear_down = 0; a->flaps = 0;
    a->canopy_open = 0; a->canopy = 0; a->ap_on = 0;
    rot_from_hpb(a->rot, hdg, pitch, 0);
    memset(a->rate, 0, sizeof a->rate);
    for (int k = 0; k < 3; k++) a->vel[k] = a->rot[6 + k] * spd;
    a->throttle = 0.75f;
    G.chase_hdg = hdg;
}

/* the jet flying in towards the practice range from the home airport's side, 6 km out */
static void near_range(int loadout, float agl)
{
    game_place_at_base(0);
    loadout_apply(&G.ac, loadout);
    weapons_rearm();
    weapons_set_armed(0);
    Airport ap;
    double rx, rz;
    weapons_range_pos(&rx, &rz);
    float b = home(&ap) ? world_bearing(ap.x, ap.z, rx, rz) : 0;
    put_in_air(rx - sinf(b) * 6500, rz - cosf(b) * 6500, agl, b, 0, 140);
    weapons_range_refill();
}

static void setup_cold(void) { game_place_at_base(1); }
static void setup_runway(void) { game_place_at_base(0); G.ac.canopy_open = 0; G.ac.canopy = 0; G.ac.flaps = 0; }
static void setup_approach(void)
{
    game_place_at_base(0);
    Airport ap;
    if (!home(&ap)) return;
    double out = 7000, x, z;
    airport_point(&ap, -ap.len / 2 + 300 - out, 0, &x, &z);
    float slope = 3.0f * 3.14159f / 180.0f;
    put_in_air(x, z, 0, ap.hdg, -slope, 82);
    G.ac.y = ap.elev + out * tanf(slope) + 3;
    G.ac.throttle = 0.45f;
}
/* further out on the approach and faster, with time for things to go wrong */
static void setup_emergency(void)
{
    game_place_at_base(0);
    Airport ap;
    if (!home(&ap)) return;
    double out = 16000, x, z;
    airport_point(&ap, -ap.len / 2 + 300 - out, 0, &x, &z);
    float slope = 3.0f * 3.14159f / 180.0f;
    put_in_air(x, z, 0, ap.hdg, -slope * 0.5f, 115);
    G.ac.y = ap.elev + out * tanf(slope) + 3;
    G.ac.throttle = 0.6f;
    emerg_reset();
}
static void setup_guns(void) { near_range(LO_ROCKETS, 700); }
static void setup_mav(void) { near_range(LO_TANK, 1500); }
static void setup_gbu(void) { near_range(LO_LASER, 2200); }
static void setup_air(void)
{
    game_place_at_base(0);
    loadout_apply(&G.ac, LO_STANDARD);
    weapons_rearm();
    weapons_set_armed(0);
    Airport ap;
    double rx, rz;
    weapons_range_pos(&rx, &rz);
    float b = home(&ap) ? world_bearing(ap.x, ap.z, rx, rz) : 0;
    put_in_air(G.ac.x + sinf(b) * 4000, G.ac.z + cosf(b) * 4000, 2500, b, 0, 150);
}

static void setup_tanker(void)
{
    game_place_at_base(0);
    loadout_apply(&G.ac, LO_STANDARD);
    weapons_rearm();
    weapons_set_armed(0);
    Airport ap;
    float b = home(&ap) ? ap.hdg : 0;
    put_in_air(G.ac.x + sinf(b) * 4000, G.ac.z + cosf(b) * 4000, 2500, b, 0, 128);
    G.ac.fuel = 2000;
    G.ac.throttle = 0.62f;
    /* Shell 1 a little under a kilometre ahead, just above you */
    tanker_place(G.ac.x + sinf(b) * 900, G.ac.y + 11, G.ac.z + cosf(b) * 900, b);
}

/* ---- the checks ---- */

static const Aircraft *ac(void) { return &G.ac; }
static int up_flying(void) { return !ac()->on_ground && !ac()->crashed; }

static int c_fuel(void) { return ac()->pump[0] && ac()->pump[1]; }
static int c_apu(void) { return ac()->apu_sw; }
static int c_apu_ready(void) { return ac()->apu_state == SYS_RUN || ac()->eng_state[0] == SYS_RUN; }
static int c_start_l(void) { return ac()->eng_state[0] != SYS_OFF; }
static int c_run_l(void) { return ac()->eng_state[0] == SYS_RUN; }
static int c_run_r(void) { return ac()->eng_state[1] == SYS_RUN; }
static int c_apu_off(void) { return !ac()->apu_sw; }
static int c_canopy(void) { return !ac()->canopy_open && ac()->canopy < 0.05f; }

static int c_flaps_mvr(void) { return ac()->flaps == 1; }
static int c_power(void) { return ac()->throttle > 0.9f && !ac()->park_brake; }
static int c_rotate(void) { return up_flying() && ac()->agl > 5; }
static int c_gear_up(void) { return up_flying() && !ac()->gear_down; }
static int c_climb(void) { return up_flying() && ac()->flaps == 0 && ac()->agl > 457; }

static int c_gear_down(void) { return ac()->gear_down; }
static int c_flaps_dn(void) { return ac()->flaps == 2; }
static int c_slow(void) { return ac()->ias * KT < 150; }
static int c_touch(void)
{
    if (!ac()->on_ground || ac()->crashed) return 0;
    Airport ap;
    if (!airport_nearest(ac()->x, ac()->z, 1, &ap)) return 0;
    double along, across;
    airport_local(&ap, ac()->x, ac()->z, &along, &across);
    return fabs(along) < ap.len / 2 + 50 && fabs(across) < ap.width / 2 + 20;
}
static int c_stop(void) { return ac()->on_ground && !ac()->crashed && ac()->gs < 1.5f; }

static int c_armed(void) { return weapons_armed(); }
static int c_rockets(void) { return weapons_selected() == WPN_ROCKETS; }
static int c_kill1(void) { return T.kills >= 1; }
static int c_kill2(void) { return T.kills >= 2; }
static int c_mav(void) { return weapons_selected() == WPN_MAVERICK; }
static int c_gbu(void) { return weapons_selected() == WPN_GBU12; }
static int c_pod(void) { return cockpit_tgp_live(NULL, NULL, NULL); }
static int c_lock(void) { return weapons_lock() >= 0; }
/* the locked target was hit (a bunker may take more than one), or something went down */
static int c_struck(void)
{
    if (T.kills >= 1) return 1;
    const Target *t;
    int n = weapons_targets(&t);
    return T.lock_i >= 0 && T.lock_i < n && (!t[T.lock_i].alive || t[T.lock_i].hp < T.lock_hp0 - 1);
}
static int c_gbu_away(void) { return weapons_gbu_falling() > 0 || T.kills >= 1; }
static int c_aim9(void) { return weapons_selected() == WPN_AIM9; }
static int c_tone(void) { return migs_seeker() == 2 || migs_kills() > T.mig_kills0; }
static int c_mig1(void) { return migs_kills() >= T.mig_kills0 + 1; }
static int c_mig2(void) { return migs_kills() >= T.mig_kills0 + 2 || (migs_kills() > T.mig_kills0 && !migs_alive()); }

static void e_migs(void) { if (!migs_alive()) migs_practice(); }
static int c_tk_near(void) { int s = tanker_state(); return s >= TK_NEAR; }
static int c_tk_contact(void) { return tanker_contacts() > 0; }
static int c_tk_fuel(void) { return tanker_given() >= 500 || (tanker_contacts() > 0 && tanker_state() != TK_CONTACT && tanker_given() > 0); }
static int c_tk_off(void) { return tanker_disconnects() > 0 && tanker_state() != TK_CONTACT; }

static void e_fire_l(void) { if (!weapons_engine_fire(0)) weapons_engine_fire_start(0); }
static int c_handle_l(void) { return panels_get(SW_FIRE_L); }
static int c_lhyd_out(void) { return emerg_hyd_out() & 1; }
static void e_leak_r(void) { if (!emerg_leaking(1)) emerg_fail(EM_HYD_R); }
static int c_man_rev(void) { return panels_get(SW_MRFCS); }
static int c_slow200(void) { return ac()->ias * KT < 200; }
static int c_emer_gear(void) { return panels_get(SW_GEAR_EMER) && ac()->gear_down && ac()->gear > 0.99f; }

/* ---- the lessons ---- */

static const Step S_START[] = {
    {"Switch on FUEL L and FUEL R\n(left console, behind the throttles)", c_fuel, NULL},
    {"Switch the APU on", c_apu, NULL},
    {"Wait for the APU READY light", c_apu_ready, NULL},
    {"Press START L", c_start_l, NULL},
    {"When engine L spins up, set throttle L to IDLE\n(left console, or D-pad up)", c_run_l, NULL},
    {"Now the right one: START R, then throttle R to IDLE", c_run_r, NULL},
    {"Engines running: switch the APU off", c_apu_off, NULL},
    {"Close the canopy (Square)", c_canopy, NULL},
};
static const Step S_TAKEOFF[] = {
    {"Set the flaps to MVR: D-pad right once", c_flaps_mvr, NULL},
    {"Full power: hold D-pad up\n(the parking brake lets go by itself)", c_power, NULL},
    {"Keep straight with L and R. At 120 knots,\npull back gently on the left stick", c_rotate, NULL},
    {"Climbing: gear up (Circle)", c_gear_up, NULL},
    {"Flaps up (D-pad left) and climb to 1,500 feet", c_climb, NULL},
};
static const Step S_LANDING[] = {
    {"The runway is ahead. Gear down (Circle)", c_gear_down, NULL},
    {"Flaps DN: D-pad right twice", c_flaps_dn, NULL},
    {"Slow to about 140 knots: D-pad down for less power", c_slow, NULL},
    {"Follow the slope down to the runway,\nnose a little up, and touch down", c_touch, NULL},
    {"Power to idle and hold X to brake to a stop", c_stop, NULL},
};
static const Step S_GUNS[] = {
    {"Arm the weapons: press L and R together, or tap ARM", c_armed, NULL},
    {"Press Triangle until ROCKETS is chosen", c_rockets, NULL},
    {"Dive at a vehicle on the range, put the rocket dot on it\nand press Circle", c_kill1, NULL},
    {"Now the gun: put the gun circle on another vehicle\nand hold X", c_kill2, NULL},
};
static const Step S_MAV[] = {
    {"Arm the weapons: press L and R together, or tap ARM", c_armed, NULL},
    {"Press Triangle until MAVERICK is chosen", c_mav, NULL},
    {"In the cockpit view, tap the left screen, then TGP,\nthen ZOOM: the pod's live picture", c_pod, NULL},
    {"Tap a vehicle in the picture to lock it\n(or press Square)", c_lock, NULL},
    {"Press Circle to fire, and watch it hit", c_struck, NULL},
};
static const Step S_GBU[] = {
    {"Arm the weapons: press L and R together, or tap ARM", c_armed, NULL},
    {"Press Triangle until GBU-12 is chosen", c_gbu, NULL},
    {"Open the pod's live picture: left screen, TGP, ZOOM", c_pod, NULL},
    {"Tap a vehicle in the picture to lock it", c_lock, NULL},
    {"Fly towards it and press Circle when the HUD\nsays IN RANGE. The pod's laser steers the bomb", c_gbu_away, NULL},
    {"Keep the pod on the target until the bomb hits", c_struck, NULL},
};
static const Step S_AIR[] = {
    {"Arm the weapons: press L and R together, or tap ARM", c_armed, NULL},
    {"Press Triangle until AIM-9 is chosen", c_aim9, NULL},
    {"Two MiGs are coming. Turn to put one in the big circle\nand wait for the steady tone", c_tone, e_migs},
    {"Tone! Press Circle to fire", c_mig1, NULL},
    {"Get the other one: AIM-9, or the gun's small ring", c_mig2, NULL},
};
static const Step S_TANKER[] = {
    {"Shell 1, the tanker, is just ahead. Close in behind it\nand ease off the throttle to match its speed", c_tk_near, NULL},
    {"Fly into the box under the boom: the HUD says UP or DOWN,\nFWD or BACK. Hold still there and the boom goes in", c_tk_contact, NULL},
    {"Contact! Stay on the boom while the fuel flows", c_tk_fuel, NULL},
    {"Ease the throttle back a little to come off the boom", c_tk_off, NULL},
};

static const Step S_EMERG[] = {
    {"FIRE in the left engine! Pull the left fire handle\n(glareshield, top left)", c_handle_l, e_fire_l},
    {"The fire is out, but the left engine is off. Watch the\ncaution panel: L HYD lights as its pressure runs down", c_lhyd_out, NULL},
    {"Now the right hydraulics are leaking too. When the\ncontrols stick, flip MAN REV (left console)", c_man_rev, e_leak_r},
    {"The controls are slow now: small, gentle moves.\nLess power and slow below 200 knots", c_slow200, NULL},
    {"No hydraulics for the gear: pull EMER by the gear\nhandle and let it fall down", c_emer_gear, NULL},
    {"Fly it down gently and touch down on the runway", c_touch, NULL},
    {"Power to idle and hold X: the brakes are weak\n(only the spare tank), so it takes longer", c_stop, NULL},
};

#define N(a) (int)(sizeof a / sizeof a[0])
static const Lesson LESSONS[TRAIN_LESSONS] = {
    {"Starting the jet", "Bring the cold A-10 to life: fuel, the APU, both engines and the canopy.", setup_cold, S_START, N(S_START)},
    {"Take-off", "Flaps, full power, rotate at 120 knots, gear and flaps up, climb out.", setup_runway, S_TAKEOFF, N(S_TAKEOFF)},
    {"Landing", "From 7 km out on the approach: gear, flaps, speed, touch down and stop.", setup_approach, S_LANDING, N(S_LANDING)},
    {"Gun and rockets", "Arm up and hit vehicles on the practice range with rockets and the gun.", setup_guns, S_GUNS, N(S_GUNS)},
    {"Mavericks and the pod", "Find a tank in the targeting pod's live picture, lock it and fire.", setup_mav, S_MAV, N(S_MAV)},
    {"GBU-12 laser bombs", "Lock a target with the pod, drop the bomb and keep the laser on it.", setup_gbu, S_GBU, N(S_GBU)},
    {"MiGs and AIM-9s", "Two practice MiGs come at you. Get a tone, fire, and finish the job.", setup_air, S_AIR, N(S_AIR)},
    {"Air refueling", "Join on Shell 1, the tanker: fly into the box under the boom, hold still and take on fuel.", setup_tanker, S_TANKER, N(S_TANKER)},
    {"Emergencies", "An engine fire, then both hydraulics: fire handle, manual reversion, emergency gear, and land.", setup_emergency, S_EMERG, N(S_EMERG)},
};

const char *training_name(int i) { return i >= 0 && i < TRAIN_LESSONS ? LESSONS[i].name : ""; }
const char *training_about(int i) { return i >= 0 && i < TRAIN_LESSONS ? LESSONS[i].about : ""; }
int training_passed(int i) { load(); return i >= 0 && i < TRAIN_LESSONS && (T.passed >> i & 1); }
int training_active(void) { return T.lesson >= 0; }
int training_lesson(void) { return T.lesson; }
int training_step(void) { return T.step; }
int training_steps(void) { return T.lesson >= 0 ? LESSONS[T.lesson].n : 0; }
void training_reset_progress(void) { load(); T.passed = 0; save(); }

static void snap_targets(void)
{
    const Target *t;
    int n = weapons_targets(&t);
    for (int i = 0; i < MAX_TARGETS; i++) T.alive[i] = i < n && t[i].alive && t[i].group == 0 && !t[i].hidden;
}

static void enter_step(void)
{
    T.step_t = 0;
    const Lesson *l = &LESSONS[T.lesson];
    const Target *t;
    int n = weapons_targets(&t);
    T.lock_i = weapons_lock();
    T.lock_hp0 = T.lock_i >= 0 && T.lock_i < n ? t[T.lock_i].hp : 0;
    if (T.step < l->n && l->steps[T.step].enter) l->steps[T.step].enter();
}

void training_start(int i)
{
    if (i < 0 || i >= TRAIN_LESSONS) return;
    load();
    if (CAMP.state != CS_NONE) campaign_abort();
    migs_reset();
    tanker_reset();
    weapons_set_lock(-1);
    G.autostart = 0;
    LESSONS[i].setup();
    G.mode = M_FLY;
    T.lesson = i;
    T.step = 0;
    T.done_t = 0;
    T.failed = 0;
    T.kills = 0;
    T.mig_kills0 = migs_kills();
    snap_targets();
    for (int k = 0; k < MAX_TOASTS; k++) G.toast[k].t = 0;
    audio_play(SND_RADIO_ON, 0.6f, 1.0f);
    enter_step();
}

void training_stop(void)
{
    T.lesson = -1;
    T.done_t = 0;
}

void training_update(float dt)
{
    if (T.lesson < 0) return;
    const Lesson *l = &LESSONS[T.lesson];
    if (T.done_t > 0) {
        T.done_t -= dt;
        if (T.done_t <= 0) training_stop();
        return;
    }
    /* the jet was lost, or a war sortie took over */
    if (G.ac.crashed || eject_active() || CAMP.state != CS_NONE) {
        T.failed = 1;
        T.done_t = 8;
        return;
    }
    if (G.mode != M_FLY) return;
    /* count range vehicles going down */
    const Target *t;
    int n = weapons_targets(&t);
    for (int i = 0; i < MAX_TARGETS && i < n; i++) {
        if (T.alive[i] && !t[i].alive) T.kills++;
        T.alive[i] = t[i].alive && t[i].group == 0 && !t[i].hidden;
    }
    T.step_t += dt;
    /* half a second on a step first, so each one is seen */
    if (T.step_t < 0.5f || !l->steps[T.step].done()) return;
    audio_play(SND_CLICK_BUTTON, 0.7f, 1.3f);
    T.step++;
    if (T.step >= l->n) {
        T.passed |= 1u << T.lesson;
        save();
        T.done_t = 8;
        audio_play(SND_RADIO_OFF, 0.6f, 1.0f);
        return;
    }
    enter_step();
}

static float box_y0, box_y1, box_t = -10;

int training_box(float *y0, float *y1)
{
    if (T.lesson < 0 || G.time_real - box_t > 0.5f) return 0;
    *y0 = box_y0; *y1 = box_y1;
    return 1;
}

void training_hud(int cockpit)
{
    if (T.lesson < 0) return;
    const Lesson *l = &LESSONS[T.lesson];
    char head[96], l1[96], l2[96];
    const char *text;
    u32 col = RGB(150, 230, 160);
    if (T.done_t > 0 && T.failed) {
        text = "The jet was lost. Pause > Training lessons\nto try this lesson again";
        col = RGB(255, 140, 120);
        snprintf(head, sizeof head, "LESSON %d  %s  -  STOPPED", T.lesson + 1, l->name);
    } else if (T.done_t > 0) {
        text = T.lesson + 1 < TRAIN_LESSONS ? "Well done! Pause > Training lessons\nfor the next one" : "Well done! That's every lesson.\nPause > Missions at base for the war";
        snprintf(head, sizeof head, "LESSON %d  %s  -  PASSED", T.lesson + 1, l->name);
    } else {
        text = l->steps[T.step].text;
        snprintf(head, sizeof head, "LESSON %d  %s   step %d of %d", T.lesson + 1, l->name, T.step + 1, l->n);
    }
    const char *nl = strchr(text, '\n');
    if (nl) {
        int k = (int)(nl - text);
        if (k > 95) k = 95;
        memcpy(l1, text, k); l1[k] = 0;
        snprintf(l2, sizeof l2, "%s", nl + 1);
    } else { snprintf(l1, sizeof l1, "%s", text); l2[0] = 0; }
    float ts = 17, w = gfx_text_width(ts, l1);
    if (l2[0] && gfx_text_width(ts, l2) > w) w = gfx_text_width(ts, l2);
    if (w > 620) { ts *= 620 / w; w = 620; }   /* keep clear of the panels in the top corners */
    if (gfx_text_width(12, head) > w) w = gfx_text_width(12, head);
    w += 32;
    float h = l2[0] ? 70 : 48, x = SCREEN_W / 2 - w / 2, y = cockpit ? 62 : 66;
    if (cockpit && cockpit_mfd_zoomed() >= 0) y = SCREEN_H - h - 6;   /* a zoomed screen fills the top */
    box_y0 = y; box_y1 = y + h; box_t = G.time_real;
    gfx_rect(x, y, w, h, RGBA(8, 24, 14, 215));
    gfx_frame(x, y, w, h, 1.5f, col);
    gfx_text_c(SCREEN_W / 2, y + 5, 12, RGBA(170, 220, 180, 220), head);
    gfx_text_c(SCREEN_W / 2, y + 22, ts, col, l1);
    if (l2[0]) gfx_text_c(SCREEN_W / 2, y + 44, ts, col, l2);
}
