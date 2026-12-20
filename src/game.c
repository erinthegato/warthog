/* game.c - game rules: flying controls, starting the engines, walking, saving */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include "game.h"
#include "audio.h"
#include "noise.h"
#include "scene.h"
#include "model.h"
#include "cockpit.h"

Game G;

static const int TC_LEVELS[] = {1, 2, 4, 8, 16, 32, 64};
#define TC_COUNT 7
#define PI_F 3.14159265f

enum { WT_NONE, WT_PLANE, WT_FUEL, WT_TERMINAL, WT_HANGAR, WT_TALK };

/* ------------------------------------------------------------------ messages */

void toast(u32 col, const char *fmt, ...)
{
    char text[sizeof G.toast[0].text];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    /* the same message again only restarts its timer */
    int same = MAX_TOASTS - 1;
    for (int i = 0; i < MAX_TOASTS; i++)
        if (G.toast[i].t > 0 && strcmp(G.toast[i].text, text) == 0) { same = i; break; }
    for (int i = same; i > 0; i--) G.toast[i] = G.toast[i - 1];
    memcpy(G.toast[0].text, text, sizeof text);
    G.toast[0].t = 4.0f;
    G.toast[0].col = col;
}

/* ------------------------------------------------------------------ settings and saving */

static void settings_default(Settings *s)
{
    memset(s, 0, sizeof *s);
    s->view_dist = 1;
    s->trees = 1;
    s->clouds = 1;
    s->rain_fx = 1;
    s->stars = 1;
    s->lights = 1;
    s->wobble = 1;
    s->jitter = 1;
    s->dither = 1;
    s->day_len = 1;
    s->weather = WX_DYNAMIC;
    s->sound_vol = 8;
    s->music_vol = 6;
    s->look_spring = 1;
    s->assist = 0;
}

static void path(char *out, int n, const char *file)
{
    snprintf(out, n, "%s%s", plat_data_dir(), file);
}

#define SETTINGS_FILE "settings.bin"

void settings_save(void)
{
    char p[256];
    plat_make_data_dir();
    path(p, sizeof p, SETTINGS_FILE);
    FILE *f = fopen(p, "wb");
    if (!f) return;
    unsigned magic = SAVE_MAGIC;
    fwrite(&magic, sizeof magic, 1, f);
    fwrite(&G.set, sizeof G.set, 1, f);
    fclose(f);
}

static void settings_load(void)
{
    char p[256];
    settings_default(&G.set);
    path(p, sizeof p, SETTINGS_FILE);
    FILE *f = fopen(p, "rb");
    if (!f) return;
    unsigned magic = 0;
    Settings s;
    settings_default(&s);
    if (fread(&magic, sizeof magic, 1, f) == 1 && magic == SAVE_MAGIC && fread(&s, 1, sizeof s, f) >= offsetof(Settings, assist)) G.set = s;
    fclose(f);
}

typedef struct {
    unsigned magic, version;
    uint32_t seed;
    Aircraft ac;
    double env_time;
    int money, points, deliveries;
    unsigned unlocked;
    Job job;
    int64_t home_cell;
} SaveData;

void game_save(void)
{
    if (G.ac.crashed || G.mode == M_TITLE) return;
    char p[256];
    plat_make_data_dir();
    path(p, sizeof p, "save.bin");
    FILE *f = fopen(p, "wb");
    if (!f) { toast(RGB(255, 120, 100), "Could not save the game"); return; }
    SaveData d;
    memset(&d, 0, sizeof d);
    d.magic = SAVE_MAGIC; d.version = SAVE_VERSION; d.seed = G.seed; d.ac = G.ac;
    d.env_time = G.env.time; d.money = G.money; d.points = G.points; d.deliveries = G.deliveries;
    d.unlocked = G.unlocked; d.job = G.job; d.home_cell = G.home_cell;
    fwrite(&d, sizeof d, 1, f);
    fclose(f);
    G.has_save = 1;
}

/* 0 = no save, 1 = a save from this version */
static int read_save(SaveData *d)
{
    char p[256];
    path(p, sizeof p, "save.bin");
    FILE *f = fopen(p, "rb");
    if (!f) return 0;
    memset(d, 0, sizeof *d);
    size_t n = fread(d, 1, sizeof *d, f);
    fclose(f);
    return n == sizeof *d && d->magic == SAVE_MAGIC && d->version == SAVE_VERSION;
}

static void reset_view(void)
{
    G.cam_t = 0;
    G.look_yaw = G.look_pitch = 0;
    G.orbit_yaw = 0.6f;
    G.orbit_pitch = 0.25f;
    G.orbit_dist = 0;
    G.spot_ok = 0;
    G.chase_hdg = G.ac.heading;
    G.cam_shown = G.cam;
    scene_reset();
}

int game_load(void)
{
    SaveData d;
    int r = read_save(&d);
    if (!r) return 0;
    G.seed = d.seed;
    world_set_seed(G.seed);
    G.ac = d.ac;
    env_init(&G.env, d.env_time);
    G.env.mode = G.set.weather;
    G.money = d.money; G.points = d.points; G.deliveries = d.deliveries;
    G.unlocked = d.unlocked | 1u; G.job = d.job; G.home_cell = d.home_cell;
    G.tc_idx = 0;
    G.mode = M_FLY;
    G.board_n = 0;
    reset_view();
    return 1;
}

/* ------------------------------------------------------------------ helpers */

static void open_pause(void)
{
    G.back_mode = G.mode;
    G.mode = M_PAUSE;
    G.cursor = 0;
}

float game_tc(void) { return (float)TC_LEVELS[G.tc_idx]; }

int game_at_airport(Airport *ap)
{
    if (!ac_stopped(&G.ac) || G.ac.crashed) return 0;
    return airport_at(G.ac.x, G.ac.z, ap);
}

int game_can_walk(void)
{
    const PlaneSpec *s = &PLANES[G.ac.type];
    if (G.ac.crashed) return 0;
    if (ac_stopped(&G.ac)) return 1;
    return s->cabin && G.ac.ap_on && !G.ac.on_ground;
}

float fuel_price(const Airport *ap)
{
    float p = 1.0f + 0.5f * hashf(ap->cell, world_seed() ^ 0xF0E1u);
    if (ap->size == AP_STRIP) p += 0.25f;
    if (ap->island) p += 0.4f;
    return p;
}

int repair_cost(void)
{
    return (int)(250 + PLANES[G.ac.type].value * 0.0006f);
}

static float day_rate(void)
{
    static const float minutes[] = {12, 24, 48, 96};
    int i = G.set.day_len < 0 || G.set.day_len > 3 ? 1 : G.set.day_len;
    return 86400.0f / (minutes[i] * 60.0f);
}

static int best_unlocked(void)
{
    int b = 0;
    for (int i = 0; i < NUM_PLANES; i++) if (G.unlocked & (1u << i)) b = i;
    return b;
}

static float wrap_angle(float a)
{
    while (a < 0) a += 2 * PI_F;
    while (a >= 2 * PI_F) a -= 2 * PI_F;
    return a;
}

/* ------------------------------------------------------------------ starting, crashing */

/* planes start at the start of the runway, pointing down it, ready to go */
static void place_at_airport(const Airport *ap, int type, float fuel_frac)
{
    const PlaneSpec *s = &PLANES[type];
    double x, z;
    airport_point(ap, -ap->len / 2 + fmax(25.0, s->length * 0.8), 0, &x, &z);
    ac_init(&G.ac, type, x, z, ap->hdg);
    G.ac.fuel = s->fuel_max * fuel_frac;
    G.ac.payload = 0;
    G.ac.throttle = 0;
    G.ac.park_brake = 1;
    G.home_cell = ap->cell;
    reset_view();
}

void game_new(void)
{
    G.seed = 0x5EED0000u ^ (uint32_t)(G.time_real * 1000.0f) ^ hash32((uint32_t)(G.time_real * 7919.0f));
    world_set_seed(G.seed);
    Airport ap;
    world_start_airport(&ap);
    place_at_airport(&ap, PLANE_A10, 0.8f);
    ac_cold(&G.ac);              /* everything off: you start the jet yourself */
    G.ac.park_brake = 1;
    G.autostart = 0;
    env_init(&G.env, 8.0 * 3600.0);
    G.env.mode = G.set.weather;
    G.money = 600;
    G.points = 0;
    G.deliveries = 0;
    G.unlocked = 1;
    memset(&G.job, 0, sizeof G.job);
    G.tc_idx = 0;
    G.board_n = 0;
    G.cam = CAM_COCKPIT;
    reset_view();
    G.mode = M_FLY;
    toast(RGB(200, 230, 255), "Welcome to %s. The jet is cold: start the engines.", ap.name);
    game_save();
}

void game_recover(void)
{
    Airport ap;
    if (!airport_by_id(G.home_cell, &ap)) world_start_airport(&ap);
    place_at_airport(&ap, PLANE_A10, 0.8f);
    G.ac.canopy_open = 0;
    G.ac.canopy = 0;
    G.autostart = 0;
    toast(RGB(255, 200, 150), "A new jet is waiting at %s, engines running.", ap.name);
    G.tc_idx = 0;
    G.mode = M_FLY;
    game_save();
}

/* ------------------------------------------------------------------ jobs */

int job_check(const Job *j, int type, char *why, int why_len)
{
    const PlaneSpec *s = &PLANES[type];
    float weight = j->kind == JOB_PAX ? j->pax * 90.0f : j->cargo_kg;
    if (j->kind == JOB_PAX && j->pax > s->seats) { snprintf(why, why_len, "Needs %d seats", j->pax); return 0; }
    if (weight > s->payload_max) { snprintf(why, why_len, "Too heavy (%d kg)", (int)weight); return 0; }
    if (j->to_len < s->runway_need) { snprintf(why, why_len, "Runway there too short"); return 0; }
    if (j->dist_km > s->range_km * 0.9f) { snprintf(why, why_len, "Long trip: plan fuel stops"); return 1; }
    snprintf(why, why_len, "Ready");
    return 1;
}

/* look in random directions and distances for an airport the plane can use */
static int pick_destination(const Airport *from, int tier, uint32_t h, Airport *out)
{
    const PlaneSpec *s = &PLANES[tier];
    double dmin = tier >= 3 ? 200000.0 : tier >= 2 ? 40000.0 : 12000.0;
    double dmax = s->range_km * 1000.0 * 0.7;
    if (dmax > 7000000.0) dmax = 7000000.0;
    if (dmax < dmin * 2) dmax = dmin * 2;
    for (int i = 0; i < 24; i++) {
        uint32_t r = hash2(h, (uint32_t)i * 977u + 13u);
        float ang = (r & 0xFFFF) / 65536.0f * 2 * PI_F;
        float f = ((r >> 16) & 0xFFFF) / 65536.0f;
        double d = dmin + (dmax - dmin) * f * f;   /* nearer ones more often */
        double x = from->x + sin(ang) * d, z = from->z + cos(ang) * d;
        Airport a;
        if (!airport_nearest(x, z, 2, &a)) continue;
        double real = world_dist(from->x, from->z, a.x, a.z);
        if (a.cell == from->cell || real < dmin * 0.8 || real > dmax * 1.1) continue;
        if (a.len < s->runway_need) continue;
        *out = a;
        return 1;
    }
    return 0;
}

void game_make_board(const Airport *ap)
{
    int day = env_day(&G.env);
    if (G.board_n > 0 && G.board_cell == ap->cell && G.board_day == day) return;
    G.board_cell = ap->cell;
    G.board_day = day;
    G.board_n = 0;
    int best = best_unlocked();
    int top = best + 1 < NUM_PLANES ? best + 1 : best;
    for (int i = 0; i < BOARD_SIZE * 2 && G.board_n < BOARD_SIZE; i++) {
        uint32_t h = hash2((uint32_t)ap->cell * 31u + (uint32_t)day, world_seed() ^ (uint32_t)(i * 2654435761u));
        int tier;
        /* most jobs suit your best plane, some suit smaller ones, one hints at the next plane */
        unsigned r = h % 10;
        if (G.board_n == BOARD_SIZE - 1 && top > best) tier = top;
        else if (r < 6) tier = best;
        else tier = (int)((h >> 12) % (unsigned)(best + 1));
        while (tier > 0 && PLANES[tier].runway_need > ap->len) tier--;
        Airport dest;
        if (!pick_destination(ap, tier, h >> 3, &dest)) continue;
        const PlaneSpec *s = &PLANES[tier];
        Job *j = &G.board[G.board_n];
        memset(j, 0, sizeof *j);
        float f = ((h >> 20) & 255) / 255.0f;
        unsigned k = (h >> 9) % 10;
        if (s->seats > 0 && k < 5) {
            j->kind = JOB_PAX;
            j->pax = (int)(s->seats * (0.35f + 0.65f * f) + 0.5f);
            if (j->pax < 1) j->pax = 1;
            if (j->pax * 90.0f > s->payload_max) j->pax = (int)(s->payload_max / 90.0f);
        } else if (k < 7) {
            j->kind = JOB_MAIL;
            j->cargo_kg = floorf(s->payload_max * (0.15f + 0.2f * f));
        } else {
            j->kind = JOB_CARGO;
            j->cargo_kg = floorf(s->payload_max * (0.35f + 0.6f * f) / 5.0f) * 5.0f;
        }
        j->from_cell = ap->cell;
        j->to_cell = dest.cell;
        j->to_x = dest.x;
        j->to_z = dest.z;
        j->to_len = (float)dest.len;
        snprintf(j->to_name, sizeof j->to_name, "%s", dest.name);
        snprintf(j->to_code, sizeof j->to_code, "%s", dest.code);
        snprintf(j->from_code, sizeof j->from_code, "%s", ap->code);
        j->dist_km = (float)(world_dist(ap->x, ap->z, dest.x, dest.z) / 1000.0);
        float load = j->kind == JOB_PAX ? (float)j->pax : j->cargo_kg / 100.0f;
        float d = j->dist_km;
        j->points = (int)(5 + d * 0.05f + sqrtf(load) * d * 0.02f);
        j->reward = (int)(60 + d * (2.0f + load * 1.2f));
        if (j->kind == JOB_MAIL) j->reward = (int)(j->reward * 1.3f);
        j->plane_tier = tier;
        G.board_n++;
    }
}

static void nav_to_job(void)
{
    if (G.job.active) {
        G.ac.ap_nav_x = G.job.to_x;
        G.ac.ap_nav_z = G.job.to_z;
        G.ac.ap_nav_valid = 1;
    } else {
        G.ac.ap_nav_valid = 0;
        if (G.ac.ap_mode == AP_NAV) G.ac.ap_mode = AP_HDG;
    }
}

void game_accept_job(int i)
{
    if (i < 0 || i >= G.board_n) return;
    if (G.job.active) { toast(RGB(255, 200, 120), "Finish or cancel your current job first."); return; }
    char why[48];
    if (!job_check(&G.board[i], G.ac.type, why, sizeof why)) { toast(RGB(255, 150, 120), "Can't take it: %s", why); return; }
    G.job = G.board[i];
    G.job.active = 1;
    G.ac.payload = G.job.kind == JOB_PAX ? G.job.pax * 90.0f : G.job.cargo_kg;
    for (int k = i; k < G.board_n - 1; k++) G.board[k] = G.board[k + 1];
    G.board_n--;
    nav_to_job();
    if (G.job.kind == JOB_PAX) toast(RGB(150, 255, 170), "%d passenger%s boarded for %s.", G.job.pax, G.job.pax == 1 ? "" : "s", G.job.to_code);
    else toast(RGB(150, 255, 170), "%d kg loaded for %s.", (int)G.job.cargo_kg, G.job.to_code);
}

void game_cancel_job(void)
{
    if (!G.job.active) return;
    memset(&G.job, 0, sizeof G.job);
    G.ac.payload = 0;
    nav_to_job();
    toast(RGB(255, 200, 120), "Job cancelled.");
}

void game_refuel(float to_frac)
{
    Airport ap;
    if (!game_at_airport(&ap)) return;
    const PlaneSpec *s = &PLANES[G.ac.type];
    float want = s->fuel_max * to_frac - G.ac.fuel;
    if (want <= 0.5f) { toast(RGB(200, 230, 255), "Tanks already have that much."); return; }
    G.ac.fuel += want;
    G.ac.fuel_out = 0;
    G.low_fuel_warned = 0;
    toast(RGB(150, 230, 255), "The fuel truck added %d kg of fuel.", (int)want);
}

int game_switch_plane(int type)
{
    Airport ap;
    if (!game_at_airport(&ap)) return 0;
    if (!(G.unlocked & (1u << type))) { toast(RGB(255, 150, 120), "Not unlocked yet."); return 0; }
    if (PLANES[type].runway_need > ap.len) { toast(RGB(255, 150, 120), "This runway is too short for the %s.", PLANES[type].name); return 0; }
    if (G.job.active) {
        char why[48];
        if (!job_check(&G.job, type, why, sizeof why)) { toast(RGB(255, 150, 120), "Your job won't fit: %s", why); return 0; }
    }
    float frac = G.ac.fuel / PLANES[G.ac.type].fuel_max;
    float payload = G.ac.payload;
    place_at_airport(&ap, type, frac);
    G.ac.payload = payload;
    nav_to_job();
    toast(RGB(150, 255, 170), "Now flying the %s.", PLANES[type].name);
    if (G.mode == M_WALK || G.back_mode == M_WALK) game_start_walk();
    game_save();
    return 1;
}

/* ------------------------------------------------------------------ cockpit actions (touch and pad) */

static void pad_action(int act, int delta);
void game_action(int act, int delta)
{
    Aircraft *a = &G.ac;
    const PlaneSpec *s = &PLANES[a->type];
    int flaps_before = a->flaps, canopy_before = a->canopy_open;
    switch (act) {
    case ACT_THROTTLE:
        a->throttle = fminf(1, fmaxf(0, a->throttle + delta * 0.05f));
        if (a->ap_on) a->ap_thr_i = a->throttle;
        break;
    case ACT_FLAPS: {
        static const char *FL[FLAP_STEPS + 1] = {"UP", "MANEUVER", "DOWN"};
        if (delta == 0) a->flaps = (a->flaps + 1) % (FLAP_STEPS + 1);
        else a->flaps = a->flaps + delta < 0 ? 0 : a->flaps + delta > FLAP_STEPS ? FLAP_STEPS : a->flaps + delta;
        toast(RGB(200, 230, 255), "Flaps %s", FL[a->flaps]);
        break;
    }
    case ACT_GEAR:
        if (!s->retract) { toast(RGB(200, 230, 255), "The %s's wheels don't fold up", s->name); break; }
        if (a->gear_down && a->on_ground) { toast(RGB(255, 210, 120), "Not on the ground!"); break; }
        a->gear_down = !a->gear_down;
        toast(RGB(200, 230, 255), "Gear %s", a->gear_down ? "down" : "up");
        break;
    case ACT_PARK:
        a->park_brake = !a->park_brake;
        toast(RGB(200, 230, 255), "Parking brake %s", a->park_brake ? "on" : "off");
        break;
    case ACT_ENGINE:
        game_autostart();
        break;
    case ACT_APU:
        a->apu_sw = !a->apu_sw;
        toast(RGB(200, 230, 255), "APU %s", a->apu_sw ? "on: wait for APU READY" : "off");
        break;
    case ACT_PUMP_L: case ACT_PUMP_R: {
        int e = act == ACT_PUMP_R;
        a->pump[e] = !a->pump[e];
        toast(RGB(200, 230, 255), "%s fuel pump %s", e ? "Right" : "Left", a->pump[e] ? "on" : "off");
        break;
    }
    case ACT_START_L: case ACT_START_R:
        ac_engine_start(a, act == ACT_START_R);
        break;
    case ACT_CUT_L: case ACT_CUT_R: {
        int e = act == ACT_CUT_R;
        ac_set_cut(a, e, !a->thr_cut[e]);
        if (!a->thr_cut[e]) toast(RGB(200, 230, 255), "%s throttle to IDLE", e ? "Right" : "Left");
        break;
    }
    case ACT_CANOPY:
        if (!a->canopy_open && a->ias > 25) { toast(RGB(255, 210, 120), "Too fast to open the canopy"); break; }
        a->canopy_open = !a->canopy_open;
        toast(RGB(200, 230, 255), "Canopy %s", a->canopy_open ? "opening" : "closing");
        break;
    case ACT_LT_NAV: a->lights ^= LT_NAV; break;
    case ACT_LT_BCN: a->lights ^= LT_BEACON; break;
    case ACT_LT_STROBE: a->lights ^= LT_STROBE; break;
    case ACT_LT_LAND: a->lights ^= LT_LANDING; break;
    case ACT_AP:
        if (a->ap_on) { ac_ap_engage(a, 0); toast(RGB(255, 210, 120), "Autopilot off"); }
        else if (a->on_ground) toast(RGB(255, 210, 120), "Take off first, then switch on the autopilot");
        else {
            int mode = a->ap_mode;
            if (a->ap_alt < 150) a->ap_alt = (float)a->y;
            ac_ap_engage(a, 1);
            a->ap_mode = mode;
            nav_to_job();
            toast(RGB(150, 255, 170), "Autopilot on");
        }
        break;
    case ACT_AP_NAV:
        if (a->ap_mode == AP_NAV) { a->ap_mode = AP_HDG; a->ap_hdg = a->heading; toast(RGB(200, 230, 255), "Autopilot: hold heading"); }
        else if (!G.job.active) toast(RGB(255, 210, 120), "NAV flies to your job's airport. Take a job first.");
        else { a->ap_mode = AP_NAV; nav_to_job(); toast(RGB(150, 255, 170), "Autopilot: fly to %s", G.job.to_code); }
        break;
    case ACT_HDG:
        if (delta == 0) a->ap_hdg = a->heading;
        else a->ap_hdg = wrap_angle(a->ap_hdg + delta * 5.0f * PI_F / 180.0f);
        if (a->ap_mode == AP_NAV && delta) a->ap_mode = AP_HDG;
        break;
    case ACT_ALT: {
        float step = G.set.units ? 100.0f : 152.4f;
        if (delta == 0) a->ap_alt = roundf((float)a->y / step) * step;
        else a->ap_alt = roundf(a->ap_alt / step) * step + delta * step;
        if (a->ap_alt < 150) a->ap_alt = 150;
        if (a->ap_alt > 13500) a->ap_alt = 13500;
        break;
    }
    case ACT_SPD: {
        float step = G.set.units ? 2.7778f : 2.572f;   /* 10 km/h or 5 knots */
        if (delta == 0) a->ap_spd = ac_default_ap_spd(a->type);
        else a->ap_spd = fmaxf(s->vr, a->ap_spd + delta * step);
        break;
    }
    }
    /* each kind of control has its own click */
    switch (act) {
    case ACT_ENGINE: case ACT_START_L: case ACT_START_R: case ACT_AP: case ACT_AP_NAV:
        audio_play(SND_CLICK_BUTTON, 0.6f, 1.0f); break;
    case ACT_HDG: case ACT_ALT: case ACT_SPD:
        audio_play(SND_CLICK_KNOB, 0.5f, 1.0f); break;
    case ACT_THROTTLE:
        audio_play(SND_CLICK_KNOB, 0.25f, 0.8f); break;
    default:
        audio_play(SND_CLICK, 0.5f, 1.0f); break;
    }
    /* the flap motor and the canopy motor run when they actually move */
    if (a->flaps != flaps_before) audio_play(SND_FLAPS, 0.5f, 1.0f);
    if (a->canopy_open != canopy_before) audio_play(SND_CANOPY, 0.6f, 1.0f);
}

/* ------------------------------------------------------------------ starting the engines */

/* the next thing to do to get both engines running (for the Easy mode hint) */
const char *game_start_hint(void)
{
    const Aircraft *a = &G.ac;
    if (a->crashed || G.autostart) return NULL;
    if (a->eng_state[0] == SYS_RUN && a->eng_state[1] == SYS_RUN) {
        if (a->on_ground && a->apu_sw) return "Engines running: switch the APU off and close the canopy";
        if (a->on_ground && a->canopy_open) return "Close the canopy (square), then D-pad up for power";
        return NULL;
    }
    if (!a->on_ground) return NULL;
    if (!a->pump[0] || !a->pump[1]) return "Start: switch on FUEL L and FUEL R";
    if (!a->apu_sw) return "Start: switch the APU on";
    if (a->apu_state != SYS_RUN && a->eng_state[0] != SYS_RUN && a->eng_state[1] != SYS_RUN) return "Start: wait for the APU READY light";
    for (int e = 0; e < 2; e++) {
        const char *side = e ? "R" : "L";
        static char buf[64];
        if (a->eng_state[e] == SYS_OFF) { snprintf(buf, sizeof buf, "Start: press START %s", side); return buf; }
        if (a->eng_state[e] == SYS_STARTING) {
            if (a->thr_cut[e] && a->eng_n[e] >= 0.18f) { snprintf(buf, sizeof buf, "Start: set throttle %s to IDLE (left console, or D-pad up)", side); return buf; }
            snprintf(buf, sizeof buf, "Start: engine %s spinning up...", side);
            return buf;
        }
    }
    return NULL;
}

/* Easy mode helper: does the start one step at a time, so you see each switch move */
void game_autostart(void)
{
    Aircraft *a = &G.ac;
    if (a->crashed) return;
    if (a->eng_state[0] == SYS_RUN && a->eng_state[1] == SYS_RUN) { toast(RGB(200, 230, 255), "Both engines are already running"); return; }
    if (a->fuel <= 0) { toast(RGB(255, 150, 120), "No fuel!"); return; }
    G.autostart = 1;
    G.autostart_t = 0;
    toast(RGB(150, 255, 170), "Starting the engines for you. Watch the switches.");
}

static void autostart_update(float dt)
{
    Aircraft *a = &G.ac;
    if (!G.autostart) return;
    if (a->crashed) { G.autostart = 0; return; }
    G.autostart_t += dt;
    if (G.autostart_t < 0.8f) return;      /* a short pause between steps */
    G.autostart_t = 0;
    for (int e = 0; e < 2; e++) if (!a->pump[e]) { pad_action(e ? ACT_PUMP_R : ACT_PUMP_L, 0); return; }
    int both = a->eng_state[0] == SYS_RUN && a->eng_state[1] == SYS_RUN;
    if (!both && !a->apu_sw) { pad_action(ACT_APU, 0); return; }
    if (!both && a->apu_state != SYS_RUN) return;
    for (int e = 0; e < 2; e++) {
        if (a->eng_state[e] == SYS_RUN) continue;
        if (a->eng_state[e] == SYS_OFF) { pad_action(e ? ACT_START_R : ACT_START_L, 0); return; }
        if (a->thr_cut[e] && a->eng_n[e] >= 0.2f) { pad_action(e ? ACT_CUT_R : ACT_CUT_L, 0); return; }
        return;   /* this one is still spinning up */
    }
    if (a->apu_sw) { pad_action(ACT_APU, 0); return; }
    if (a->canopy_open && a->ias < 25) { pad_action(ACT_CANOPY, 0); return; }
    G.autostart = 0;
    toast(RGB(150, 255, 170), "Ready to taxi: D-pad up for power");
}

/* the pad does the same things as the cockpit, and the cockpit control moves too */
static void pad_action(int act, int delta)
{
    game_action(act, delta);
    cockpit_pressed(act);
}

/* ------------------------------------------------------------------ flying */

void game_tc_next(void)
{
    Aircraft *a = &G.ac;
    if (!a->ap_on) { toast(RGB(255, 210, 120), "Switch on the autopilot (triangle) to speed up time"); return; }
    if (a->on_ground || a->agl < 150) { toast(RGB(255, 210, 120), "Climb higher to speed up time"); return; }
    G.tc_idx = (G.tc_idx + 1) % TC_COUNT;
    toast(RGB(200, 230, 255), "Time x%d", TC_LEVELS[G.tc_idx]);
}

static void tc_check(void)
{
    if (G.tc_idx == 0) return;
    const char *why = NULL;
    if (!G.ac.ap_on) why = "Time speed-up needs the autopilot on";
    else if (G.ac.on_ground) why = "Time speed-up is for cruising";
    else if (G.ac.agl < 150) why = "Too close to the ground for time speed-up";
    if (why) {
        G.tc_idx = 0;
        if (G.tc_msg_t <= 0) toast(RGB(255, 210, 120), "%s", why), G.tc_msg_t = 3;
    }
}

static const char *CAM_NAMES[CAM_COUNT] = {"Cockpit", "Chase", "Wing", "Tower", "Fly-by", "Orbit", "Cinematic"};
const char *game_cam_name(int cam) { return cam >= 0 && cam < CAM_COUNT ? CAM_NAMES[cam] : ""; }

void game_cam_next(int dir)
{
    G.cam = (G.cam + dir + CAM_COUNT) % CAM_COUNT;
    G.cam_shown = G.cam == CAM_CINEMA ? CAM_CHASE : G.cam;
    G.cam_t = 0;
    G.spot_ok = 0;
    G.look_yaw = G.look_pitch = 0;
    G.cam_msg_t = 2.0f;
}

static int hud_button(int b)
{
    switch (b) {
    case HB_CAM: game_cam_next(1); return 1;
    case HB_TIME: game_tc_next(); return 1;
    case HB_WALK:
        if (game_can_walk()) game_start_walk();
        else toast(RGB(255, 210, 120), "Stop the plane, or turn on the autopilot in an airliner, to walk");
        return 1;
    case HB_MAP: G.back_mode = G.mode; G.mode = M_MAP; G.map_cx = G.ac.x; G.map_cz = G.ac.z; return 1;
    case HB_MENU: open_pause(); return 1;
    }
    return 0;
}

static float dead(float v, float d) { return fabsf(v) < d ? 0 : (v - (v > 0 ? d : -d)) / (1 - d); }

static void fly_input(const Input *in, float dt)
{
    Aircraft *a = &G.ac;
    const PlaneSpec *s = &PLANES[a->type];
    memset(&G.ctl, 0, sizeof G.ctl);
    if (in->pressed & BTN_START) { open_pause(); return; }
    if (in->pressed & BTN_SELECT) game_cam_next(1);
    if (a->crashed) return;

    /* touching: the buttons on the screen first, then the cockpit */
    if (in->tapped && hud_button(ui_hud_touch(in->tx, in->ty))) return;
    view_cockpit_input(in, dt);

    float pitch = dead(in->ly, 0.1f), roll = dead(in->lx, 0.1f);
    if (G.set.invert_pitch) pitch = -pitch;
    if (a->ap_on && (fabsf(in->ly) > 0.6f || fabsf(in->lx) > 0.6f)) {
        ac_ap_engage(a, 0);
        toast(RGB(255, 210, 120), "Autopilot off");
    }
    G.ctl.pitch = pitch;
    G.ctl.roll = roll;

    if (a->ap_on) {
        if (in->pressed & BTN_R) pad_action(ACT_SPD, 1);
        if (in->pressed & BTN_L) pad_action(ACT_SPD, -1);
        if (in->pressed & BTN_UP) pad_action(ACT_ALT, 1);
        if (in->pressed & BTN_DOWN) pad_action(ACT_ALT, -1);
        if (in->pressed & BTN_RIGHT) pad_action(ACT_HDG, 1);
        if (in->pressed & BTN_LEFT) pad_action(ACT_HDG, -1);
    } else {
        /* D-pad up/down: both throttles. From OFF, the first push up moves them to IDLE */
        int cut = a->thr_cut[0] || a->thr_cut[1];
        if ((in->pressed & BTN_UP) && cut && a->throttle <= 0.001f) {
            for (int e = 0; e < 2; e++) if (a->thr_cut[e]) ac_set_cut(a, e, 0);
            toast(RGB(200, 230, 255), "Throttles to IDLE");
            audio_play(SND_CLICK, 0.5f, 1.0f);
        } else if (in->held & BTN_UP) a->throttle = fminf(1, a->throttle + dt * 0.5f);
        if (in->held & BTN_DOWN) a->throttle = fmaxf(0, a->throttle - dt * 0.5f);
        if (in->pressed & BTN_LEFT) pad_action(ACT_FLAPS, -1);
        if (in->pressed & BTN_RIGHT) pad_action(ACT_FLAPS, 1);
        if (in->held & BTN_L) G.ctl.yaw = -1;
        if (in->held & BTN_R) G.ctl.yaw = 1;
        if ((in->held & BTN_UP) && a->park_brake && a->on_ground && a->throttle > 0.3f) {
            a->park_brake = 0;
            toast(RGB(200, 230, 255), "Parking brake off");
        }
    }
    G.ctl.brakes = (in->held & BTN_CROSS) != 0;
    if (in->pressed & BTN_SQUARE) pad_action(ACT_CANOPY, 0);
    if (in->pressed & BTN_CIRCLE) pad_action(ACT_GEAR, 0);
    if (in->pressed & BTN_TRIANGLE) pad_action(ACT_AP, 0);
    (void)s;
}

static void sim_run(float dt_real)
{
    float tc = game_tc();
    float total = dt_real * tc;
    int n = (int)ceilf(total / (1.0f / 60.0f));
    if (n < 1) n = 1;
    if (n > 200) n = 200;
    float h = total / n;
    G.ac.assist = G.set.assist == 0;
    for (int i = 0; i < n; i++) {
        ac_step(&G.ac, h, &G.ctl, &G.env);
        if (G.ac.touchdown) break;
        if (G.ac.crashed) break;
        if (G.tc_idx > 0) { tc_check(); if (G.tc_idx == 0) break; }
    }
    env_update(&G.env, total * day_rate(), dt_real, G.ac.x, G.ac.z);
}

static void flight_events(void)
{
    Aircraft *a = &G.ac;
    if (a->eng_msg[0]) {
        toast(RGB(200, 230, 255), "%s", a->eng_msg);
        a->eng_msg[0] = 0;
    }
    if (a->canopy > 0.05f && a->ias > 60 && !a->crashed && G.tc_msg_t <= 0) {
        toast(RGB(255, 180, 90), "Canopy open! Close it (square)");
        G.tc_msg_t = 4;
    }
    if (a->touchdown) {
        float vs = -a->touchdown_vs;
        if (vs < 0.6f) toast(RGB(150, 255, 170), "Butter! Perfect landing (%.1f m/s)", vs);
        else if (vs < 1.6f) toast(RGB(150, 255, 170), "Nice landing (%.1f m/s)", vs);
        else toast(RGB(255, 220, 120), "Firm landing (%.1f m/s)", vs);
        audio_play(SND_TOUCHDOWN, fminf(1.0f, 0.35f + vs * 0.25f), 1.0f);
        G.tc_idx = 0;
    }
    if (a->fuel_out) {
        a->fuel_out = 0;
        toast(RGB(255, 100, 100), "Out of fuel! Both engines stopped. Glide back to the base.");
        G.tc_idx = 0;
    }
    float frac = a->fuel / PLANES[a->type].fuel_max;
    if (frac < 0.1f && a->engine_on && !G.low_fuel_warned && !a->on_ground) {
        G.low_fuel_warned = 1;
        toast(RGB(255, 180, 90), "Low fuel: about %d km left", (int)ac_range_km(a));
        G.tc_idx = 0;
    }
    if (a->crashed && G.mode != M_CRASH && G.mode != M_TITLE) {
        audio_play(SND_CRASH, 1.0f, 1.0f);
        G.mode = M_CRASH;
        G.tc_idx = 0;
    }
    Airport ap;
    if (game_at_airport(&ap) && G.home_cell != ap.cell) {
        G.home_cell = ap.cell;
        game_save();
    }
    if (G.tc_idx > 0) tc_check();
}

/* ------------------------------------------------------------------ walking */

void game_start_walk(void)
{
    Aircraft *a = &G.ac;
    const PlaneSpec *s = &PLANES[a->type];
    G.look_yaw = G.look_pitch = 0;
    G.tc_idx = 0;
    if (a->on_ground) {
        /* climb out on the left side, facing away from the plane */
        double x, y, z;
        float side = s->fus_h * 0.5f + 1.8f;
        ac_to_world(a, -side, 0, s->length * 0.12f, &x, &y, &z);
        if (world_is_water(x, z)) ac_to_world(a, side, 0, s->length * 0.12f, &x, &y, &z);
        G.walk_x = x; G.walk_z = z;
        G.walk_y = scene_ground(x, z);
        G.walk_yaw = a->heading - PI_F / 2;
        G.walk_jump = 0; G.walk_vy = 0;
        a->throttle = 0;
        a->park_brake = 1;
        a->canopy_open = 1;   /* climbing out: the canopy goes up */
        a->canopy = 1;
        G.autostart = 0;
        G.mode = M_WALK;
    } else {
        G.cab_x = 0;
        G.cab_z = s->cabin_front - 1.0f;
        G.cab_yaw = PI_F;
        G.mode = M_CABIN;
    }
}

void game_back_to_cockpit(void)
{
    G.mode = M_FLY;
    G.chat_t = 0;
    G.look_yaw = G.look_pitch = 0;
    G.cam_shown = G.cam == CAM_CINEMA ? CAM_CHASE : G.cam;
}

static int inside_plane(double x, double z, float pad)
{
    const Aircraft *a = &G.ac;
    const PlaneSpec *s = &PLANES[a->type];
    double dx = x - a->x, dz = z - a->z;
    float sh = sinf(a->heading), ch = cosf(a->heading);
    double along = dx * sh + dz * ch, across = dx * ch - dz * sh;
    return fabs(across) < s->fus_h * 0.55 + pad && fabs(along) < s->length * 0.5 + pad;
}

static void walk_targets(void)
{
    G.walk_target = WT_NONE;
    G.walk_prompt[0] = 0;
    const PlaneSpec *s = &PLANES[G.ac.type];
    double best = 1e9;
    double dp = world_dist(G.walk_x, G.walk_z, G.ac.x, G.ac.z);
    if (dp < fmax(s->length * 0.6, 6.0) + 3) {
        G.walk_target = WT_PLANE;
        best = dp;
        snprintf(G.walk_prompt, sizeof G.walk_prompt, "X: Climb into the %s", s->name);
    }
    (void)best;
    return;
    Airport ap;
    if (!airport_at(G.walk_x, G.walk_z, &ap)) return;
    AirportSpot sp[3] = {airport_spot_fuel(&ap), airport_spot_terminal(&ap), airport_spot_hangar(&ap)};
    static const int types[3] = {WT_FUEL, WT_TERMINAL, WT_HANGAR};
    static const char *txt[3] = {"X: Fuel pump", "X: Terminal - job board", "X: Hangar - change plane"};
    static const double reach[3] = {9, 26, 26};
    for (int i = 0; i < 3; i++) {
        double x, z;
        airport_point(&ap, sp[i].along, sp[i].across, &x, &z);
        double d = world_dist(G.walk_x, G.walk_z, x, z);
        if (d < reach[i] && d < best) {
            best = d;
            G.walk_target = types[i];
            snprintf(G.walk_prompt, sizeof G.walk_prompt, "%s", txt[i]);
        }
    }
}

static void walk_update(const Input *in, float dt)
{
    if (in->pressed & BTN_START) { open_pause(); return; }
    if (in->tapped) {
        int b = ui_hud_touch(in->tx, in->ty);
        if (b == HB_MAP || b == HB_MENU) { hud_button(b); return; }
        if (b == HB_WALK) {
            if (G.walk_target == WT_PLANE) game_back_to_cockpit();
            else toast(RGB(255, 210, 120), "Walk back to your plane to get in");
            return;
        }
    }
    float fwd = -dead(in->ly, 0.15f), side = dead(in->lx, 0.15f);
    if (in->held & BTN_UP) fwd = 1;
    if (in->held & BTN_DOWN) fwd = -1;
    float turn = dead(in->rx, 0.12f) * 2.4f;
    if (in->held & BTN_LEFT) turn = -1.8f;
    if (in->held & BTN_RIGHT) turn = 1.8f;
    G.walk_yaw = wrap_angle(G.walk_yaw + turn * dt);
    G.look_pitch = fmaxf(-1.2f, fminf(1.2f, G.look_pitch - dead(in->ry, 0.12f) * 1.8f * dt));
    float speed = (in->held & BTN_R) ? 8.0f : 3.5f;
    float sy = sinf(G.walk_yaw), cy = cosf(G.walk_yaw);
    double mx = (sy * fwd + cy * side) * speed * dt, mz = (cy * fwd - sy * side) * speed * dt;
    double lim = 700;
    /* try the whole step, then sliding along x or z (so you can walk along the plane) */
    double tries[3][2] = {{mx, mz}, {mx, 0}, {0, mz}};
    for (int i = 0; i < 3; i++) {
        double nx = G.walk_x + tries[i][0], nz = G.walk_z + tries[i][1];
        if (world_is_water(nx, nz) || inside_plane(nx, nz, 0.3f)) continue;
        if (world_dist(nx, nz, G.ac.x, G.ac.z) > lim) continue;
        G.walk_x = nx; G.walk_z = nz;
        break;
    }
    if (fwd != 0 || side != 0) G.walk_phase += dt * speed * 1.8f;
    else G.walk_phase = 0;
    if ((in->pressed & BTN_CIRCLE) && G.walk_jump <= 0) G.walk_vy = 3.6f;
    G.walk_jump += G.walk_vy * dt;
    G.walk_vy -= 9.81f * dt;
    if (G.walk_jump <= 0) { G.walk_jump = 0; G.walk_vy = 0; }
    double g = scene_ground(G.walk_x, G.walk_z);
    G.walk_y += (g - G.walk_y) * fminf(1, dt * 12);
    walk_targets();
    Airport ap;
    if (in->pressed & BTN_CROSS) {
        switch (G.walk_target) {
        case WT_PLANE: game_back_to_cockpit(); toast(RGB(200, 230, 255), "In the cockpit. D-pad up = more power, X = brakes."); break;
        case WT_FUEL: G.mode = M_FUEL; G.back_mode = M_WALK; G.fuel_choice = 3; break;
        case WT_TERMINAL:
            if (airport_at(G.walk_x, G.walk_z, &ap)) game_make_board(&ap);
            G.mode = M_JOBS; G.back_mode = M_WALK; G.cursor2 = 0; break;
        case WT_HANGAR: G.mode = M_HANGAR; G.back_mode = M_WALK; G.cursor2 = G.ac.type; break;
        default: break;
        }
    }
    env_update(&G.env, dt * day_rate(), dt, G.walk_x, G.walk_z);
}

static const char *CHAT_LINES[] = {
    "Lovely view today, captain!", "Are we there yet?", "Smooth flight so far.",
    "Could I get some peanuts?", "My first time flying!", "Is that a storm out there?",
    "Who's flying the plane?!", "I can see my house from here.", "Nice landing last time!",
    "How long until we land?",
};

static void cabin_update(const Input *in, float dt)
{
    const PlaneSpec *s = &PLANES[G.ac.type];
    const PlaneModel *pm = model_plane(G.ac.type);
    if (in->pressed & BTN_START) { open_pause(); return; }
    if (in->tapped) {
        int b = ui_hud_touch(in->tx, in->ty);
        if (b == HB_TIME || b == HB_MAP || b == HB_MENU) { hud_button(b); return; }
        if (b == HB_WALK) { game_back_to_cockpit(); return; }
    }
    float fwd = -dead(in->ly, 0.15f), side = dead(in->lx, 0.15f);
    if (in->held & BTN_UP) fwd = 1;
    if (in->held & BTN_DOWN) fwd = -1;
    float turn = dead(in->rx, 0.12f) * 2.4f;
    if (in->held & BTN_LEFT) turn = -1.8f;
    if (in->held & BTN_RIGHT) turn = 1.8f;
    G.cab_yaw = wrap_angle(G.cab_yaw + turn * dt);
    G.look_pitch = fmaxf(-1.1f, fminf(1.1f, G.look_pitch - dead(in->ry, 0.12f) * 1.8f * dt));
    float sy = sinf(G.cab_yaw), cy = cosf(G.cab_yaw);
    float speed = 1.8f;
    G.cab_x += (cy * side + sy * fwd) * speed * dt;
    G.cab_z += (cy * fwd - sy * side) * speed * dt;
    float hw = pm->cab_half_w - 0.35f;
    if (G.cab_x > hw) G.cab_x = hw;
    if (G.cab_x < -hw) G.cab_x = -hw;
    if (G.cab_z > s->cabin_front - 0.4f) G.cab_z = s->cabin_front - 0.4f;
    if (G.cab_z < s->cabin_back + 0.6f) G.cab_z = s->cabin_back + 0.6f;
    if (fwd != 0 || side != 0) G.walk_phase += dt * 6;
    else G.walk_phase = 0;
    G.walk_target = WT_NONE;
    G.walk_prompt[0] = 0;
    if (G.cab_z > s->cabin_front - 1.3f) {
        G.walk_target = WT_PLANE;
        snprintf(G.walk_prompt, sizeof G.walk_prompt, "X: Back to the cockpit");
    } else if (G.job.active && G.job.kind == JOB_PAX) {
        G.walk_target = WT_TALK;
        snprintf(G.walk_prompt, sizeof G.walk_prompt, "X: Talk to a passenger");
    }
    if (in->pressed & BTN_CROSS) {
        if (G.walk_target == WT_PLANE) game_back_to_cockpit();
        else if (G.walk_target == WT_TALK) {
            int i = (int)(G.time_real * 3) % (int)(sizeof CHAT_LINES / sizeof CHAT_LINES[0]);
            float gust = sqrtf(G.ac.gust[0] * G.ac.gust[0] + G.ac.gust[1] * G.ac.gust[1] + G.ac.gust[2] * G.ac.gust[2]);
            snprintf(G.chat, sizeof G.chat, "%s", gust > 1.5f ? "Bit bumpy, isn't it?" : CHAT_LINES[i]);
            G.chat_t = 3.0f;
        }
    }
    if (G.chat_t > 0) G.chat_t -= dt;
    if (in->pressed & BTN_SELECT) game_tc_next();
    if (!G.ac.ap_on && !G.ac.crashed) {
        G.ap_warn_t += dt;
        if (G.ap_warn_t > 3) { toast(RGB(255, 90, 90), "Autopilot is OFF! Get back to the cockpit!"); G.ap_warn_t = 0; }
        G.tc_idx = 0;
    }
    memset(&G.ctl, 0, sizeof G.ctl);
}

/* ------------------------------------------------------------------ title screen demo */

static void title_demo_setup(void)
{
    world_set_seed(0xF1A9u);
    Airport ap;
    world_start_airport(&ap);
    double x, z;
    airport_point(&ap, ap.len * 0.5 + 2500, 0, &x, &z);
    ac_init(&G.ac, PLANE_A10, x, z, ap.hdg);
    Aircraft *a = &G.ac;
    a->on_ground = 0;
    a->gear_down = 0; a->gear = 0;
    a->park_brake = 0;
    a->y = world_surface(x, z) + 600;
    float spd = ac_default_ap_spd(PLANE_A10) * 1.05f;
    for (int i = 0; i < 3; i++) a->vel[i] = a->rot[6 + i] * spd;
    a->throttle = 0.6f;
    a->fuel = PLANES[PLANE_A10].fuel_max;
    a->canopy_open = 0; a->canopy = 0;
    a->lights = LT_NAV | LT_BEACON | LT_STROBE;
    ac_ap_engage(a, 1);
    env_init(&G.env, 17.2 * 3600.0);
    G.env.mode = WX_DYNAMIC;
    G.cam = CAM_CINEMA;
    reset_view();
}

static void title_update(float dt)
{
    Aircraft *a = &G.ac;
    double ahead = 0;
    for (int i = 0; i < 8; i++) {
        double g = world_surface(a->x + a->rot[6] * i * 1500.0, a->z + a->rot[8] * i * 1500.0);
        if (g > ahead) ahead = g;
    }
    a->ap_alt = (float)(ahead + 700);
    a->fuel = PLANES[a->type].fuel_max;
    if (!a->ap_on) ac_ap_engage(a, 1);
    /* turn gently now and then so the views change */
    a->ap_hdg = wrap_angle(a->ap_hdg + dt * 0.02f);
    Controls c = {0};
    ac_step(a, dt, &c, &G.env);
    if (a->crashed) title_demo_setup();
    env_update(&G.env, dt * 300.0f, dt, a->x, a->z);
}

/* ------------------------------------------------------------------ sound */

/* every frame: say how loud each looping sound should be, and spot moments that make a noise */
static void sounds_update(float dt)
{
    static int prev_ap, prev_gear, prev_type = -1, prev_mode = -1, prev_eng[2];
    static float prev_flash, run, thr;
    static int prev_step, prev_stall, prev_low_fuel, voice_q = -1;
    static float voice_t, stall_t, pull_t;
    Aircraft *a = &G.ac;
    const PlaneSpec *s = &PLANES[a->type];
    float want[SND_NUM_LOOPS], pitch[SND_NUM_LOOPS];
    for (int i = 0; i < SND_NUM_LOOPS; i++) { want[i] = 0; pitch[i] = 1; }

    audio_volumes(G.set.sound_vol / 10.0f, G.set.music_vol / 10.0f);
    int title = ui_in_title_menus();
    audio_music(title);
    int m = G.mode;
    int world = m == M_FLY || m == M_CABIN || m == M_WALK || m == M_CRASH;
    float muffle = world ? 1.0f : 0.25f;          /* menus over the game keep things quiet */

    if (!title) {
        /* engine: spins up and down instead of jumping */
        int jet = s->engines == ENG_TAIL_JETS || s->engines == ENG_WING_JETS || s->engines == ENG_REAR_PODS;
        if (s->engines == ENG_REAR_PODS) {
            /* the A-10's engines: the sound follows how fast the cores turn, also while starting */
            run = a->crashed ? 0 : fminf(1.0f, a->engine_rpm / ENG_IDLE_N);
            thr = fmaxf(0.0f, (a->engine_rpm - ENG_IDLE_N) / (1 - ENG_IDLE_N));
        } else {
            float on = a->engine_on && !a->crashed ? 1.0f : 0.0f;
            run += (on - run) * fminf(1.0f, dt * (jet ? 0.7f : 2.0f));
            thr += (a->throttle * on - thr) * fminf(1.0f, dt * (jet ? 0.8f : 3.0f));
        }
        /* one engine loop (both TF34s at idle), played faster as the cores speed up */
        int eng = SND_ENGINE;
        float ev = run * (0.25f + 0.55f * thr);
        float spd = fminf(1.0f, a->ias / 250.0f);
        pitch[eng] = (0.85f + 0.4f * thr + 0.05f * spd) * (0.3f + 0.7f * run);
        pitch[SND_ENGINE_EXT] = pitch[eng];

        double x = m == M_WALK ? G.walk_x : a->x, z = m == M_WALK ? G.walk_z : a->z;
        float rain = env_rain(&G.env, x, z);
        float w = a->on_ground ? 0 : fminf(1.0f, fmaxf(0.0f, (a->ias - 15.0f) / 110.0f));
        float gust = sqrtf(a->gust[0] * a->gust[0] + a->gust[1] * a->gust[1] + a->gust[2] * a->gust[2]);
        Airport ap;
        int at_airport = airport_at(x, z, &ap);
        int outside = m == M_FLY && G.cam_shown != CAM_COCKPIT;

        if (m == M_WALK) {
            float d = (float)world_dist(G.walk_x, G.walk_z, a->x, a->z);
            want[SND_ENGINE_EXT] = ev / (1.0f + d / 25.0f);
            float wx, wz;
            env_wind(&G.env, x, z, G.walk_y + 2, 2, &wx, &wz);
            want[SND_WIND] = fminf(0.3f, 0.06f + sqrtf(wx * wx + wz * wz) * 0.02f);
            pitch[SND_WIND] = 0.8f;
            want[SND_RAIN] = rain * 0.7f;
            if (at_airport) want[SND_AIRFIELD] = 0.45f;
        } else if (m == M_CABIN) {
            want[eng] = ev * 0.5f;
            want[SND_WIND] = w * 0.15f;
            pitch[SND_WIND] = 0.8f + 0.3f * w;
            want[SND_RAIN] = rain * 0.25f;
            want[SND_CABIN] = 0.5f;
        } else {
            if (outside) want[SND_ENGINE_EXT] = ev * 0.8f;
            else want[eng] = ev;
            want[SND_WIND] = w * (outside ? 0.65f : 0.5f) + fminf(0.15f, gust * 0.03f) * w;
            pitch[SND_WIND] = 0.8f + 0.4f * w;
            want[SND_RAIN] = rain * 0.55f;
            if (a->on_ground && at_airport && a->ias < 30) want[SND_AIRFIELD] = 0.3f;
            if (a->stall && !a->on_ground && !a->crashed) want[SND_STALL] = 0.55f;
        }
        if (m == M_CRASH) { want[SND_WIND] = 0; want[SND_STALL] = 0; }
        /* the APU: a small turbine whine that rises as it spins up */
        if (a->apu_rpm > 0.02f && !a->crashed) {
            float d = m == M_WALK ? 1.0f / (1.0f + (float)world_dist(G.walk_x, G.walk_z, a->x, a->z) / 25.0f) : 1.0f;
            want[SND_APU] = a->apu_rpm * 0.35f * d;
            pitch[SND_APU] = 0.45f + 0.55f * a->apu_rpm;
        }

        /* thunder when lightning flashes */
        if (G.env.flash > prev_flash + 0.3f && world) {
            float storm = env_storm(&G.env, x, z);
            audio_play(SND_THUNDER, (0.5f + 0.5f * storm) * (m == M_CABIN ? 0.6f : 1.0f), 0.85f + 0.25f * (hash32((uint32_t)(G.time_real * 100)) % 100) / 100.0f);
        }

        /* gear motor and autopilot chime, but not when a plane is first set up */
        if (prev_type == a->type && prev_mode != M_TITLE && !a->crashed) {
            if (a->gear_down != prev_gear && s->retract) audio_play(SND_GEAR, 0.6f, 1.0f);
            if (prev_ap && !a->ap_on) audio_play(SND_AP_OFF, 0.6f, 1.0f);
            /* engine starter and shutdown, heard less from outside */
            float ed = m == M_WALK ? 1.0f / (1.0f + (float)world_dist(G.walk_x, G.walk_z, a->x, a->z) / 25.0f) : 1.0f;
            int eng_out = 0;
            for (int e = 0; e < 2; e++) {
                if (a->eng_state[e] == SYS_STARTING && prev_eng[e] == SYS_OFF) audio_play(SND_ENG_START, 0.55f * ed, 1.0f);
                if (a->eng_state[e] == SYS_OFF && prev_eng[e] == SYS_RUN) {
                    audio_play(SND_ENG_STOP, 0.55f * ed, 1.0f);
                    if (!a->on_ground) eng_out = 1;
                }
            }
            /* warnings in flight: the master caution tone, then the voice */
            if (m == M_FLY) {
                if (eng_out) { audio_play(SND_CAUTION, 0.5f, 1.0f); voice_q = SND_V_ENGINE_OUT; voice_t = 0.6f; }
                else if (G.low_fuel_warned && !prev_low_fuel) { audio_play(SND_CAUTION, 0.5f, 1.0f); voice_q = SND_V_LOW_FUEL; voice_t = 0.6f; }
                if (a->stall && !prev_stall && !a->on_ground && stall_t <= 0) { voice_q = SND_V_STALL; voice_t = 0; stall_t = 5; }
                int sink = !a->on_ground && a->vs < -4 && a->agl + a->vs * 6 < 0 &&
                           !(a->gear > 0.9f && a->vs > -s->crash_vs && a->ias < s->vr * 1.6f);
                if (sink && pull_t <= 0 && voice_q < 0) { voice_q = SND_V_PULL_UP; voice_t = 0; pull_t = 2.5f; }
            }
        }
        stall_t -= dt; pull_t -= dt;
        if (voice_q >= 0 && (voice_t -= dt) <= 0) {
            if (m == M_FLY && !a->crashed) audio_play(voice_q, 0.8f, 1.0f);
            voice_q = -1;
        }

        /* footsteps: one for each half swing of the legs */
        int step = (int)floorf(G.walk_phase / 3.14159f);
        if ((m == M_WALK || m == M_CABIN) && step != prev_step && G.walk_phase > 0 && (m == M_CABIN || G.walk_jump <= 0))
            audio_play(SND_FOOTSTEP, m == M_CABIN ? 0.35f : 0.5f, (step & 1) ? 0.95f : 1.05f);
        prev_step = step;
    } else {
        run = 0; thr = 0;
    }

    for (int i = 0; i < SND_NUM_LOOPS; i++) audio_loop(i, want[i] * muffle, pitch[i]);
    prev_flash = G.env.flash;
    prev_ap = a->ap_on;
    prev_stall = a->stall;
    prev_low_fuel = G.low_fuel_warned;
    prev_gear = a->gear_down;
    prev_eng[0] = a->eng_state[0];
    prev_eng[1] = a->eng_state[1];
    prev_type = a->type;
    prev_mode = title ? M_TITLE : m;
}

/* ------------------------------------------------------------------ main */

void game_init(void)
{
    memset(&G, 0, sizeof G);
    settings_load();
    audio_init();
    SaveData d;
    G.has_save = read_save(&d) != 0;
    G.mode = M_TITLE;
    G.title_cursor = 0;
    G.map_zoom = 1;
    for (int i = 0; i < MAX_RAIN; i++) {
        G.rain_x[i] = (float)(hash32(i * 3 + 1) % SCREEN_W);
        G.rain_y[i] = (float)(hash32(i * 7 + 2) % SCREEN_H);
    }
    title_demo_setup();
}

void game_enter_title(void)
{
    if (G.mode != M_TITLE) game_save();
    G.mode = M_TITLE;
    G.title_cursor = 0;
    SaveData d;
    G.has_save = read_save(&d) != 0;
    title_demo_setup();
}

void game_frame(const Input *in, float dt)
{
    if (dt > 0.1f) dt = 0.1f;
    G.time_real += dt;
    G.fps_acc += dt;
    G.fps_frames++;
    if (G.fps_acc >= 0.5f) { G.fps = G.fps_frames / G.fps_acc; G.fps_acc = 0; G.fps_frames = 0; }
    for (int i = 0; i < MAX_TOASTS; i++) if (G.toast[i].t > 0) G.toast[i].t -= dt;
    if (G.tc_msg_t > 0) G.tc_msg_t -= dt;
    if (G.cam_msg_t > 0) G.cam_msg_t -= dt;
    G.env.mode = G.mode == M_TITLE ? WX_DYNAMIC : G.set.weather;

    switch (G.mode) {
    case M_TITLE:
        title_update(dt);
        ui_input(in);
        break;
    case M_FLY:
        fly_input(in, dt);
        autostart_update(dt);
        if (G.mode == M_FLY || G.mode == M_CABIN) {
            sim_run(dt);
            flight_events();
        }
        break;
    case M_CABIN:
        cabin_update(in, dt);
        if (G.mode == M_CABIN || G.mode == M_FLY) {
            sim_run(dt);
            flight_events();
        }
        break;
    case M_WALK:
        walk_update(in, dt);
        break;
    default:
        ui_input(in);
        /* a menu opened in flight pauses the game */
        break;
    }
    view_update(in, dt);
    sounds_update(dt);

    if (plat_want_picture()) {
        if (ui_wants_map()) ui_map_image();
        else view_draw();
        ui_hud();
        ui_draw_mode();
    }
    gfx_end();
}
