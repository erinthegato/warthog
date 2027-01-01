/* game.c - game rules: flying controls, starting the engines, walking, saving */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include "testlog.h"
#include "game.h"
#include "b1b.h"
#include "career.h"
#include "weapons.h"
#include "heli.h"
#include "gunner.h"
#include "eject.h"
#include "migs.h"
#include "campaign.h"
#include "training.h"
#include "radio.h"
#include "tower.h"
#include "crew.h"
#include "rooms.h"
#include "tanker.h"
#include "carrier.h"
#include "replay.h"
#include "fob.h"
#include "audio.h"
#include "noise.h"
#include "scene.h"
#include "model.h"
#include "cockpit.h"
#include "emerg.h"
#include "panels.h"
#include "cdu.h"
#include "tgp.h"
#include "hmcs.h"
#include "exchange.h"
#include "traffic.h"
#include "flyers.h"

Game G;

static const int TC_LEVELS[] = {1, 2, 4, 8, 16, 32, 64};
#define TC_COUNT 7
#define PI_F 3.14159265f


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
    s->gun_vol = 10;
    s->start_in = 0;
    s->traffic = 1;
    s->flyers = 1;
    s->failures = 1;
    s->look_spring = 1;
    s->assist = 0;
    s->crew = 1;
    s->enemy = 1;
    s->voices = 1;
    s->gpu = 1;
    for (int j = 0; j < NUM_JOBS; j++) s->btn_job[j] = JOB_DEFAULT[j];
}

/* ---- button remapping ---- */

const unsigned char JOB_DEFAULT[NUM_JOBS] = {4, 5, 6, 7, 8, 9, 11};   /* X O square triangle L R SELECT */

const char *btn_label(int bit)
{
    static const char *N[12] = {"Up", "Down", "Left", "Right", "X", "O", "Square", "Triangle", "L", "R", "START", "SELECT"};
    return bit >= 0 && bit < 12 ? N[bit] : "?";
}

/* a map that isn't a reshuffle of the usual buttons (an old or damaged settings file) goes back to normal */
static void btn_check(Settings *s)
{
    unsigned seen = 0, want = 0;
    for (int j = 0; j < NUM_JOBS; j++) {
        want |= 1u << JOB_DEFAULT[j];
        if (s->btn_job[j] < 12) seen |= 1u << s->btn_job[j];
    }
    if (seen != want)
        for (int j = 0; j < NUM_JOBS; j++) s->btn_job[j] = JOB_DEFAULT[j];
}

void btn_assign(int j, int b)
{
    if (j < 0 || j >= NUM_JOBS) return;
    for (int k = 0; k < NUM_JOBS; k++)
        if (G.set.btn_job[k] == b) { G.set.btn_job[k] = G.set.btn_job[j]; break; }
    G.set.btn_job[j] = (unsigned char)b;
    btn_check(&G.set);
}

void btn_reset(void)
{
    for (int j = 0; j < NUM_JOBS; j++) G.set.btn_job[j] = JOB_DEFAULT[j];
}

Input input_remap(const Input *in)
{
    Input o = *in;
    unsigned mask = 0;
    for (int j = 0; j < NUM_JOBS; j++) mask |= 1u << JOB_DEFAULT[j];
    o.held = in->held & ~mask;
    o.pressed = in->pressed & ~mask;
    for (int j = 0; j < NUM_JOBS; j++) {
        unsigned phys = 1u << G.set.btn_job[j], job = 1u << JOB_DEFAULT[j];
        if (in->held & phys) o.held |= job;
        if (in->pressed & phys) o.pressed |= job;
    }
    return o;
}

static void path(char *out, int n, const char *file)
{
    snprintf(out, n, "%s%s", plat_data_dir(), file);
}

/* saving: the new file is written next to the old one as name.tmp and only swapped in once it is
 * whole, so a Vita switched off half way through a save still has a good file to load */
FILE *save_open(const char *path)
{
    char t[300];
    snprintf(t, sizeof t, "%s.tmp", path);
    return fopen(t, "wb");
}

int save_close(FILE *f, const char *path)
{
    char t[300];
    snprintf(t, sizeof t, "%s.tmp", path);
    int ok = !ferror(f);
    if (fclose(f) != 0) ok = 0;
    if (!ok) { remove(t); return 0; }
    remove(path);              /* the Vita won't rename over a file that is there */
    return rename(t, path) == 0;
}

/* the file, or the finished .tmp beside it if the Vita went off between taking the old file away
 * and putting the new one in its place */
FILE *load_open(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f) return f;
    char t[300];
    snprintf(t, sizeof t, "%s.tmp", path);
    return fopen(t, "rb");
}

#define SETTINGS_FILE "settings.bin"

void settings_save(void)
{
    char p[256];
    plat_make_data_dir();
    path(p, sizeof p, SETTINGS_FILE);
    FILE *f = save_open(p);
    if (!f) return;
    unsigned magic = SAVE_MAGIC;
    fwrite(&magic, sizeof magic, 1, f);
    fwrite(&G.set, sizeof G.set, 1, f);
    save_close(f, p);
}

/* each setting back inside its range: a damaged settings file must not pick a choice that isn't there */
float game_enemy(float easy, float normal, float hard)
{
    return G.set.enemy <= 0 ? easy : G.set.enemy >= 2 ? hard : normal;
}

static void settings_check(Settings *s)
{
    Settings d;
    settings_default(&d);
#define FIX(f, hi) if (s->f < 0 || s->f > (hi)) s->f = d.f
    FIX(view_dist, 2); FIX(trees, 2); FIX(clouds, 2); FIX(rain_fx, 2);
    FIX(stars, 1); FIX(lights, 1); FIX(wobble, 1); FIX(jitter, 1); FIX(dither, 1); FIX(show_fps, 1);
    FIX(day_len, 3); FIX(weather, WX_COUNT - 1); FIX(units, 1); FIX(invert_pitch, 1); FIX(hud, 2);
    FIX(sound_vol, 10); FIX(music_vol, 10); FIX(look_spring, 1); FIX(assist, 1); FIX(gpu, 1); FIX(crew, 1); FIX(enemy, 2); FIX(voices, 1); FIX(map, WORLD_MAPS - 1); FIX(gun_vol, 10); FIX(start_in, 1); FIX(traffic, 1); FIX(flyers, 1); FIX(failures, 2);
#undef FIX
}

static void settings_load(void)
{
    char p[256];
    settings_default(&G.set);
    path(p, sizeof p, SETTINGS_FILE);
    FILE *f = load_open(p);
    if (!f) return;
    unsigned magic = 0;
    Settings s;
    settings_default(&s);
    if (fread(&magic, sizeof magic, 1, f) == 1 && magic == SAVE_MAGIC && fread(&s, 1, sizeof s, f) >= offsetof(Settings, assist)) G.set = s;
    settings_check(&G.set);
    btn_check(&G.set);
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
    int map;              /* MAP_*: the war's land (added in v0.57; older saves are Talon Plains) */
} SaveData;

void game_save(void)
{
    if (G.practice) return;   /* Training and Free flight leave the campaign as it was */
    if (G.ac.crashed || G.mode == M_TITLE || eject_active()) return;
    char p[256];
    plat_make_data_dir();
    path(p, sizeof p, "save.bin");
    FILE *f = save_open(p);
    if (!f) { toast(RGB(255, 120, 100), "Couldn't save the game"); return; }
    SaveData d;
    memset(&d, 0, sizeof d);
    d.magic = SAVE_MAGIC; d.version = SAVE_VERSION; d.seed = G.seed; d.ac = G.ac;
    d.env_time = G.env.time; d.money = G.money; d.points = G.points; d.deliveries = G.deliveries;
    d.unlocked = G.unlocked; d.job = G.job; d.home_cell = G.home_cell; d.map = world_map();
    fwrite(&d, sizeof d, 1, f);
    if (!save_close(f, p)) { toast(RGB(255, 120, 100), "Couldn't save the game"); return; }
    campaign_save();
    G.has_save = 1;
}

/* a save whose numbers the game could never have written (a damaged file): treated as no save */
static int in_range(float v, float lo, float hi) { return isfinite(v) && v >= lo && v <= hi; }

static int save_ok(const SaveData *d)
{
    const Aircraft *a = &d->ac;
    if (a->type < 0 || a->type >= NUM_PLANES || !isfinite(d->env_time) || d->env_time < 0) return 0;
    if (!isfinite(a->x) || !isfinite(a->y) || !isfinite(a->z) || fabs(a->x) > 1e8 || fabs(a->z) > 1e8 || fabs(a->y) > 1e6) return 0;
    /* faster than 2 km/s or spinning faster than 20 rad/s is junk, not a jet */
    for (int k = 0; k < 3; k++) if (!isfinite(a->vel[k]) || !isfinite(a->rate[k]) || fabsf(a->vel[k]) > 2000 || fabsf(a->rate[k]) > 20) return 0;
    for (int k = 0; k < 9; k++) if (!isfinite(a->rot[k])) return 0;
    if (!isfinite(a->fuel) || !isfinite(a->throttle) || a->flaps < 0 || a->flaps > 2) return 0;
    if (a->apu_state < SYS_OFF || a->apu_state > SYS_RUN || a->ap_mode < AP_HDG || a->ap_mode > AP_NAV) return 0;
    for (int e = 0; e < 2; e++) if (a->eng_state[e] < SYS_OFF || a->eng_state[e] > SYS_RUN) return 0;
    for (int i = 0; i < AC_STATIONS; i++) if (a->stores[i] >= STORE_ALL) return 0;
    if (a->cockpit_lt < 0 || a->cockpit_lt > 3) return 0;
    /* the jet's moving parts and settings: anything far outside what the game ever writes is a damaged file */
    if (!in_range(a->throttle, 0, 1.5f) || !in_range(a->gear, 0, 1) || !in_range(a->canopy, 0, 1) || !in_range(a->spd_brake, 0, 1)
        || !in_range(a->brake_p, 0, 1) || !in_range(a->skid, 0, 1) || !in_range(a->buffet, 0, 1) || !in_range(a->susp_p, -1, 1)) return 0;
    if (!in_range(a->engine_rpm, 0, 1.5f) || !in_range(a->apu_rpm, 0, 1.5f) || !in_range(a->fuel, 0, 1e5f) || !in_range(a->payload, 0, 1e5f)
        || !in_range(a->ext_hold, 0, 1e5f) || !in_range(a->bingo, 0, 1e5f)) return 0;
    for (int e = 0; e < 2; e++) if (!in_range(a->eng_n[e], 0, 1.5f) || !in_range(a->eng_start_t[e], 0, 1e4f)) return 0;
    if (!in_range(a->elev, -2, 2) || !in_range(a->ail, -2, 2) || !in_range(a->rud, -2, 2) || !in_range(a->prop_spin, -1e5f, 1e5f)) return 0;
    if (!in_range(a->wind_x, -300, 300) || !in_range(a->wind_z, -300, 300)) return 0;
    for (int k = 0; k < 3; k++) if (!in_range(a->gust[k], -300, 300)) return 0;
    if (!in_range(a->ap_alt, -1e5f, 1e6f) || !in_range(a->ap_spd, -1e4f, 1e4f) || !in_range(a->ap_hdg, -100, 100)
        || !in_range(a->ap_thr_i, -1e4f, 1e4f) || !in_range(a->ap_vs_i, -1e4f, 1e4f)) return 0;
    if (!isfinite(a->ap_nav_x) || !isfinite(a->ap_nav_z) || fabs(a->ap_nav_x) > 1e8 || fabs(a->ap_nav_z) > 1e8) return 0;
    return 1;
}

/* 0 = no save, 1 = a save from this version */
static int read_save(SaveData *d)
{
    char p[256];
    path(p, sizeof p, "save.bin");
    FILE *f = load_open(p);
    if (!f) return 0;
    memset(d, 0, sizeof *d);
    size_t n = fread(d, 1, sizeof *d, f);
    fclose(f);
    if (d->magic != SAVE_MAGIC || d->version != SAVE_VERSION) return 0;
    if (n == sizeof *d) return save_ok(d) && d->map >= 0 && d->map < WORLD_MAPS;
    /* a save from before the second map: the same without the map at the end */
    size_t no_map = (offsetof(SaveData, map) + 7) & ~(size_t)7;
    if (n == no_map) { d->map = MAP_PLAINS; return save_ok(d); }
    /* a save from before v0.25, when the jet had no crossfeed, drop tank feed, bingo or cockpit
     * light settings: the same, with a shorter Aircraft in the middle (and no map) */
    size_t old_ac = (AC_SAVE_OLD_END + 7) & ~(size_t)7;
    size_t head = offsetof(SaveData, ac), tail = no_map - offsetof(SaveData, env_time);
    if (n == head + old_ac + tail) {
        unsigned char *b = (unsigned char *)d;
        memmove(b + offsetof(SaveData, env_time), b + head + old_ac, tail);
        memset(b + head + AC_SAVE_OLD_END, 0, sizeof(Aircraft) - AC_SAVE_OLD_END);
        d->map = MAP_PLAINS;
        ac_systems_defaults(&d->ac);
        return save_ok(d);
    }
    return 0;
}

static void reset_view(void)
{
    G.cam_t = 0;
    G.look_yaw = G.look_pitch = 0;
    G.cock_zoom = G.cock_zoom_shown = 1;
    G.orbit_yaw = 0.6f;
    G.orbit_pitch = 0.25f;
    G.orbit_dist = 0;
    G.spot_ok = 0;
    G.chase_hdg = G.ac.heading;
    G.cam_shown = G.cam;
    G.car_placed = 0;     /* the car waits at its usual spot again */
    scene_reset();
}

static int g_park_on;
static void park_partner(const Airport *ap);

int game_load(void)
{
    SaveData d;
    int r = read_save(&d);
    if (!r) return 0;
    G.practice = PR_NONE;
    G.master_caution = 0;   /* a light left on from the last flight doesn't carry over */
    carrier_reset();
    G.seed = d.seed;
    world_set_map(d.map);
    world_set_seed(G.seed);
    G.ac = d.ac;
    env_init(&G.env, d.env_time);
    G.env.mode = G.set.weather;
    G.money = d.money; G.points = d.points; G.deliveries = d.deliveries;
    G.unlocked = d.unlocked | 1u | (1u << PLANE_F18) | (1u << PLANE_AH64) | (1u << PLANE_B1B);   /* the Hornet and the Apache are in the main base's hangar from the start */ G.job = d.job; G.home_cell = d.home_cell;
    G.tc_idx = 0;
    G.mode = M_FLY;
    G.board_n = 0;
    reset_view();
    weapons_reset();
    campaign_load();
    {
        Airport hap;
        g_park_on = 0;
        if (airport_by_id(G.home_cell, &hap)) park_partner(&hap);
    }
    bx_seed(CAMP.score);   /* a war from before the Base Exchange opened: what it has earned so far */
    if (CAMP.over) { G.mode = M_WAREND; G.cursor2 = 0; }   /* a finished war: its end screen, then a new one */
    else game_wake();   /* parked at base with no sortie on: the day starts in your barracks room */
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
    if (G.ac.crashed == CRASH_LANDED) return 1;   /* a crash landing: climb out and look */
    if (G.ac.crashed || eject_active()) return 0;
    if (ac_stopped(&G.ac)) return 1;
    if (s->cabin && G.ac.ap_on && !G.ac.on_ground) return 1;
    return s->sweep && G.ac.ap_on && !G.ac.on_ground;   /* the B-1B: walk its cockpit and cabin in flight */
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

/* planes start at the start of the runway, pointing down it, ready to go (training lessons), or on
 * the ramp beside it, facing the runway (go_cold then makes them cold and dark) */
static void place_at(const Airport *ap, int type, float fuel_frac, int ramp)
{
    const PlaneSpec *s = &PLANES[type];
    double x, z;
    float hdg = ap->hdg;
    if (ramp) {
        AirportSpot r = airport_spot_ramp(ap);
        airport_point(ap, r.along, r.across, &x, &z);
        hdg = wrap_angle(ap->hdg - PI_F / 2);
    } else airport_point(ap, -ap->len / 2 + fmax(25.0, s->length * 0.8), 0, &x, &z);
    ac_init(&G.ac, type, x, z, hdg);
    G.ac.fuel = s->fuel_max * fuel_frac;
    G.ac.payload = 0;
    G.ac.throttle = s->heli && G.set.assist == 0 ? 0.5f : 0;   /* the Apache's collective: easy flying rests it in the middle (hold), else down */
    G.ac.park_brake = 1;
    G.home_cell = ap->cell;
    weapons_set_armed(0);
    weapons_rearm();
    reset_view();
    G.chase_hdg = G.ac.heading;
}

static void place_at_airport(const Airport *ap, int type, float fuel_frac) { place_at(ap, type, fuel_frac, 0); }

/* cold and dark: engines, APU and the cockpit's switches off, canopy open, parking brake on */
static void go_cold(void)
{
    Aircraft *a = &G.ac;
    ac_cold(a);
    panels_cold_type(a->type);
    if (PLANES[a->type].heli && G.set.assist == 0) a->throttle = 0.5f;   /* easy flying: the collective rests at hold */
    a->park_brake = 1;
    G.autostart = 0;
}

/* ------------------------------------------------------------------ the other aircraft on the ramp */

/* at the main base every aircraft you can fly waits on the flight line: yours on the ramp spot, the
 * others cold and dark beside it, further down the line (clear of the AI jets' parking row): the
 * A-10 and the Apache, and on Gull Coast, with the sea next door, the Super Hornet too. Walk up to
 * one and it's yours instead; the one you leave stays parked in its place */
#define MAX_PARK 3
static Aircraft g_park[MAX_PARK];
static int g_walk_park;   /* which one the walk prompt is for */
#define PARK_GAP 34.0     /* metres down the flight line: the A-10's wings and the Apache's rotor clear */

static void park_partner(const Airport *ap)
{
    g_park_on = 0;
    if (!ap || !airport_has_base(ap) || G.practice) return;
    int types[4], nt = 0;
    types[nt++] = PLANE_A10;
    types[nt++] = PLANE_AH64;
    if (world_map() == MAP_COAST) types[nt++] = PLANE_F18;
    types[nt++] = PLANE_B1B;
    AirportSpot r = airport_spot_ramp(ap);
    int slot = 0;
    for (int i = 0; i < nt && g_park_on < MAX_PARK; i++) {
        int type = types[i];
        if (type == G.ac.type) continue;
        double x = 0, z = 0;
        for (; slot < 4; slot++) {   /* the next spot down the line that isn't where you are */
            airport_point(ap, r.along + PARK_GAP * slot, r.across, &x, &z);
            if (world_dist(x, z, G.ac.x, G.ac.z) > 20) break;
        }
        if (slot >= 4) break;
        slot++;
        Aircraft *p = &g_park[g_park_on];
        ac_init(p, type, x, z, wrap_angle(ap->hdg - PI_F / 2));
        p->fuel = PLANES[type].fuel_max * 0.8f;
        ac_cold(p);
        p->park_brake = 1;
        g_park_on++;
    }
}

const Aircraft *game_parked_n(int i) { return i >= 0 && i < g_park_on && !G.practice ? &g_park[i] : NULL; }
const Aircraft *game_parked(void) { return game_parked_n(0); }

void game_draw_parked(void)
{
    if (G.practice) return;
    const R3DCam *cam = r3d_camera();
    const Aircraft *was = model_empty_seat();
    for (int i = 0; i < g_park_on; i++) {
        const Aircraft *p = &g_park[i];
        Xform xf;
        xf.x = p->x; xf.y = p->y; xf.z = p->z;
        memcpy(xf.rot, p->rot, sizeof xf.rot);
        double dx = xf.x - cam->x, dz = xf.z - cam->z;
        if (dx * dx + dz * dz > 9000.0 * 9000.0) continue;
        {
            const PlaneSpec *s = &PLANES[p->type];
            double r = s->length * 0.5 + 2;
            if (scene_hidden_box(xf.x - r, xf.y - s->fus_h - 1, xf.z - r, xf.x + r, xf.y + s->fus_h + 3, xf.z + r)) continue;
        }
        model_set_far_dist(26.0f);   /* the full model only close up: 60 fps on the Vita */
        model_set_empty_seat(p);     /* nobody in it */
        model_draw_plane(p, &xf, 0, G.time_real);
    }
    model_set_empty_seat(was);
    model_set_far_dist(0);
}

/* is (x, z) inside one of the parked aircraft's bodies (with pad metres round it)? */
static int inside_parked(double x, double z, float pad)
{
    if (G.practice) return 0;
    for (int i = 0; i < g_park_on; i++) {
        const Aircraft *a = &g_park[i];
        const PlaneSpec *s = &PLANES[a->type];
        double dx = x - a->x, dz = z - a->z;
        float sh = sinf(a->heading), ch = cosf(a->heading);
        double along = dx * sh + dz * ch, across = dx * ch - dz * sh;
        if (fabs(across) < s->fus_h * 0.55 + pad && fabs(along) < s->length * 0.5 + pad) return 1;
    }
    return 0;
}

static const char *short_name(int type) { return type == PLANE_AH64 ? "Apache" : type == PLANE_F18 ? "Super Hornet" : type == PLANE_B1B ? "B-1B" : PLANES[type].name; }

int game_take_parked(void)
{
    int i = g_walk_park;
    if (i < 0 || i >= g_park_on || G.practice) return 0;
    Aircraft *a = &G.ac;
    if (!a->on_ground || a->crashed || ac_speed(a) > 0.5f) return 0;
    Aircraft mine = *a;
    /* your aircraft as you leave it: everything off, brake on */
    ac_cold(&mine);
    mine.park_brake = 1;
    mine.throttle = 0;
    *a = g_park[i];
    g_park[i] = mine;
    panels_cold_type(a->type);
    if (PLANES[a->type].heli && G.set.assist == 0) a->throttle = 0.5f;   /* easy flying: the collective rests at hold */
    a->park_brake = 1;
    G.autostart = 0;
    weapons_set_armed(0);
    weapons_rearm();
    G.chase_hdg = a->heading;
    toast(RGB(150, 255, 170), "You take the %s. The %s stays on the ramp.", short_name(a->type), short_name(mine.type));
    game_save();
    return 1;
}

/* a fresh aircraft waiting cold and dark on the ramp at that airport */
static void place_cold_on_ramp(const Airport *ap, int type, float fuel_frac)
{
    place_at(ap, type, fuel_frac, 1);
    go_cold();
    park_partner(ap);
}

void game_new(void)
{
    G.practice = PR_NONE;
    G.master_caution = 0;
    carrier_reset();
    G.seed = 0x5EED0000u ^ (uint32_t)(G.time_real * 1000.0f) ^ hash32((uint32_t)(G.time_real * 7919.0f));
    world_set_map(G.set.map);
    world_set_seed(G.seed);
    Airport ap;
    world_start_airport(&ap);
    place_at(&ap, PLANE_A10, 0.8f, 1);    /* on the ramp: go_cold below, once the panels are reset */
    weapons_reset();
    eject_reset();
    campaign_new();
    bx_seed(0);
    training_stop();
    radio_reset();
    crew_reset();
    traffic_reset();
    flyers_reset();
    tanker_reset();
    go_cold();                   /* cold and dark on the ramp: every switch off, battery too; you start it */
    park_partner(&ap);           /* and the Apache beside it */
    env_init(&G.env, 8.0 * 3600.0);
    G.env.mode = G.set.weather;
    G.money = 600;
    G.points = 0;
    G.deliveries = 0;
    G.unlocked = 1 | (1u << PLANE_F18) | (1u << PLANE_AH64) | (1u << PLANE_B1B);
    memset(&G.job, 0, sizeof G.job);
    G.tc_idx = 0;
    G.board_n = 0;
    G.cam = CAM_COCKPIT;
    reset_view();
    G.mode = M_FLY;
    if (game_wake())
        toast(RGB(200, 230, 255), "Welcome to %s. Your car is outside; the jet waits cold and dark on the flight line.", ap.name);
    else
        toast(RGB(200, 230, 255), "Welcome to %s. The jet is cold and dark: battery on, then start it up.", ap.name);
    game_save();
}

/* the war is over: start the next one from the same base, in the same world, with the same jet */
void game_new_war(void)
{
    G.practice = PR_NONE;
    carrier_reset();
    weapons_reset();
    campaign_next_war();
    weapons_repair();
    if (G.ac.on_ground && !G.ac.crashed) go_cold();   /* a new war: the jet starts cold and dark */
    crew_reset();
    traffic_reset();
    flyers_reset();
    tanker_reset();
    G.mode = M_FLY;
    G.cursor = G.cursor2 = 0;
    game_wake();
    toast(RGB(200, 230, 255), "A new war: the Kessar Pact has crossed the border again. Day 1.");
    campaign_save();
    game_save();
}

void game_practice(int kind)
{
    /* the campaign's world if it is on the chosen map, so the bases are where you know them */
    SaveData d;
    int map = kind == PR_CARRIER ? MAP_COAST : G.set.map;   /* the carrier needs the sea: Gull Coast */
    uint32_t seed = read_save(&d) && d.map == map ? d.seed : 0x5EED2027u;
    G.practice = kind;
    G.master_caution = 0;
    G.seed = seed;
    world_set_map(map);
    world_set_seed(G.seed);
    Airport ap;
    world_start_airport(&ap);
    carrier_reset();
    place_at(&ap, kind == PR_CARRIER ? PLANE_F18 : kind == PR_APACHE ? PLANE_AH64 : kind == PR_B1B ? PLANE_B1B : PLANE_A10, 0.8f,
             kind == PR_CARRIER || kind == PR_APACHE || kind == PR_B1B);   /* the Apache, the Hornet and the B-1B wait on the ramp */
    weapons_reset();
    eject_reset();
    campaign_new();              /* a quiet front: no sortie runs, nothing is saved */
    training_stop();
    radio_reset();
    crew_reset();
    traffic_reset();
    flyers_reset();
    tanker_reset();
    replay_end();
    G.autostart = 0;
    env_init(&G.env, 10.0 * 3600.0);
    G.env.mode = G.set.weather;
    G.money = 600;
    G.points = 0;
    memset(&G.job, 0, sizeof G.job);
    G.tc_idx = 0;
    G.board_n = 0;
    G.cam = CAM_COCKPIT;
    reset_view();
    G.mode = M_FLY;
    if (kind == PR_FREE) {
        /* in the air off the end of the runway, engines running, heading out */
        Aircraft *a = &G.ac;
        double x, z;
        airport_point(&ap, ap.len / 2 + 2500, 0, &x, &z);
        a->x = x; a->z = z; a->y = world_height(x, z) + 450;
        a->on_ground = 0; a->park_brake = 0; a->gear = 0; a->gear_down = 0; a->flaps = 0;
        a->canopy_open = 0; a->canopy = 0; a->ap_on = 0;
        rot_from_hpb(a->rot, ap.hdg, 0, 0);
        memset(a->rate, 0, sizeof a->rate);
        for (int k = 0; k < 3; k++) a->vel[k] = a->rot[6 + k] * 140;
        a->throttle = 0.75f;
        G.chase_hdg = ap.hdg;
        toast(RGB(200, 230, 255), "Free flight from %s. Fly anywhere: nothing is saved.", ap.name);
    } else if (kind == PR_APACHE) {
        /* the Apache cold and dark on the ramp; the war's front is quiet */
        go_cold();
        toast(RGB(200, 230, 255), "The Apache is cold and dark on the ramp: battery on (right console), then start it up.");
    } else if (kind == PR_B1B) {
        /* the B-1B cold on the ramp at the main base */
        go_cold();
        toast(RGB(200, 230, 255), "The B-1B is cold and dark on the ramp: battery on (right console), then start its four engines (START L and R).");
    } else if (kind == PR_CARRIER) {
        /* the Super Hornet cold on the carrier's deck, out at sea off the main base */
        if (carrier_place(ap.x, ap.z)) carrier_spawn_deck(&G.ac);
        go_cold();
        G.chase_hdg = G.ac.heading;
        if (carrier_active())
            toast(RGB(200, 230, 255), "Cold and dark on the carrier's deck. Start up, then taxi onto catapult 1 ahead.");
        else
            toast(RGB(255, 210, 120), "No open sea near this base: the F/A-18E waits on the ramp");
    } else {
        G.mode = M_TRAIN;
        G.cursor2 = 0;
    }
}

void game_recover(void)
{
    Airport ap;
    if (!airport_by_id(G.home_cell, &ap)) world_start_airport(&ap);
    if (G.practice == PR_CARRIER) {
        /* a new Super Hornet, cold on the deck */
        place_at(&ap, PLANE_F18, 0.8f, 1);
        replay_end();
        eject_reset();
        radio_reset();
        tanker_reset();
        if (carrier_active()) carrier_spawn_deck(&G.ac);
        go_cold();
        G.chase_hdg = G.ac.heading;
        G.tc_idx = 0;
        G.mode = M_FLY;
        if (carrier_active()) toast(RGB(255, 200, 150), "A new Super Hornet waits cold on the deck.");
        else toast(RGB(255, 200, 150), "A new Super Hornet is waiting at %s.", ap.name);
        return;
    }
    /* the same type you were flying, if it is yours to fly; else the A-10 */
    int type = G.practice == PR_APACHE ? PLANE_AH64 : G.practice == PR_B1B ? PLANE_B1B : G.ac.type;
    if (type < 0 || type >= NUM_PLANES || (!G.practice && !(G.unlocked & (1u << type)))) type = PLANE_A10;
    if (G.practice && G.practice != PR_APACHE && G.practice != PR_B1B) type = PLANE_A10;
    place_cold_on_ramp(&ap, type, 0.8f);
    replay_end();
    eject_reset();
    training_stop();
    radio_reset();
    crew_reset();
    traffic_reset();
    flyers_reset();
    tanker_reset();
    toast(RGB(255, 200, 150), "A new %s waits cold and dark on the ramp at %s.",
          type == PLANE_AH64 ? "Apache" : type == PLANE_F18 ? "Super Hornet" : "jet", ap.name);
    G.tc_idx = 0;
    G.mode = M_FLY;
    game_save();
}

/* on the home runway's start, engines (or rotor) running and every switch set for flying: how a
 * flight began before the cold starts (the tests use it to skip the start-up) */
void game_place_ready(int type)
{
    Airport ap;
    if (!airport_by_id(G.home_cell, &ap)) world_start_airport(&ap);
    place_at_airport(&ap, type, 0.8f);
    panels_all_normal();
    G.ac.canopy_open = 0;
    G.ac.canopy = 0;
    G.autostart = 0;
    G.tc_idx = 0;
    G.mode = M_FLY;
}

void game_place_at_base(int cold)
{
    Airport ap;
    if (!airport_by_id(G.home_cell, &ap)) world_start_airport(&ap);
    place_at_airport(&ap, PLANE_A10, 0.8f);
    eject_reset();
    G.ac.canopy_open = 0;
    G.ac.canopy = 0;
    panels_all_normal();   /* a lesson starts with every switch set for flying */
    if (cold) { ac_cold(&G.ac); G.ac.park_brake = 1; }
    G.autostart = 0;
    G.tc_idx = 0;
    G.mode = M_FLY;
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
    if (G.job.active) { toast(RGB(255, 200, 120), "Finish or cancel your job first."); return; }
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
    float want = ac_fuel_max(&G.ac) * to_frac - G.ac.fuel;
    if (want <= 0.5f) { toast(RGB(200, 230, 255), "Tanks already have that much."); return; }
    if (G.set.crew && crew_start(CREW_FUEL, NULL, G.ac.fuel + want)) {
        toast(RGB(150, 230, 255), "The fuel truck is on its way for %d kg. Tap SKIP to have it done now.", (int)want);
        return;
    }
    G.ac.fuel += want;
    G.ac.fuel_out = 0;
    G.low_fuel_warned = 0;
    G.master_caution = 0;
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
    place_cold_on_ramp(&ap, type, frac);
    G.ac.payload = payload;
    nav_to_job();
    toast(RGB(150, 255, 170), "The %s waits cold and dark on the ramp.", PLANES[type].name);
    if (G.mode == M_WALK || G.back_mode == M_WALK) game_start_walk();
    game_save();
    return 1;
}

/* ------------------------------------------------------------------ cockpit actions (touch and pad) */

/* one of the cockpit's smaller switches (panels.h): flip it, or turn a knob, and do what it does */
static void panel_action(Aircraft *a, int id, int delta)
{
    int steps = panels_steps(id), v = panels_get(id);
    if (id == SW_FIRE_L || id == SW_FIRE_R || id == SW_FIRE_APU) {
        int pulled = panels_set(id, !v);
        const char *what = id == SW_FIRE_L ? "Left engine" : id == SW_FIRE_R ? "Right engine" : "APU";
        if (pulled) {
            /* the handle shuts off that engine's fuel and fires the extinguisher bottle */
            if (id == SW_FIRE_APU) a->apu_sw = 0;
            else {
                int e = id == SW_FIRE_R;
                if (!a->thr_cut[e]) ac_set_cut(a, e, 1);
                weapons_extinguish(e);
            }
            toast(RGB(255, 170, 110), "%s fire handle PULLED: fuel off, bottle fired. Touch it again to push it in", what);
        } else toast(RGB(200, 230, 255), "%s fire handle in", what);
        return;
    }
    if (steps > 2) v = delta == 0 ? (v + 1) % steps : v + delta;
    else v = !v;
    v = panels_set(id, v);
    /* (the big label over the view already says the new position) */
    /* what some of them do at once */
    if (id == SW_GEAR_EMER && v) toast(RGB(255, 200, 120), "Emergency gear handle PULLED: the gear falls down and locks. It can't come up again");
    if (id == SW_MRFCS && v && !emerg_hyd_out()) toast(RGB(255, 210, 120), "Manual reversion on: the controls are slow and weak. Flip it back to NORM");
    if (id == SW_EAC && !v && a->ap_on) { ac_ap_engage(a, 0); toast(RGB(255, 210, 120), "Autopilot off: it needs EAC on (left console)"); }
    if ((id == SW_GEN_L || id == SW_GEN_R || id == SW_GEN_APU) && !panels_ac(a) && (a->engine_on || a->apu_state == SYS_RUN))
        toast(RGB(255, 200, 90), "No AC power: the HUD, screens and pod are off. Generators are on the right console");
    if (id == SW_BATT && !v && !panels_ac(a)) toast(RGB(255, 200, 90), "No power at all: the APU can't start without the battery");
    if (id == SW_NVG) {
        audio_play(SND_CLICK, 0.6f, 1.0f);
        toast(v ? RGB(150, 255, 150) : RGB(200, 230, 255), v ? "Night vision on" : "Night vision off");
    }
    if (id == SW_HMCS && v && !panels_dc(a)) toast(RGB(255, 200, 90), "Helmet sight on, but there's no power yet");
}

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
        if (a->type == PLANE_A10 && panels_get(SW_GEAR_EMER)) { toast(RGB(255, 210, 120), "The emergency handle dropped the gear: it stays down until the ground crew fixes it"); break; }
        if (a->type == PLANE_A10 && (emerg_hyd_out() & 1)) { toast(RGB(255, 170, 70), "No left hydraulics: the gear handle does nothing. Pull EMER by the gear handle"); break; }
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
        if (!a->apu_sw && panels_get(SW_FIRE_APU)) { toast(RGB(255, 210, 120), "The APU fire handle is pulled (glareshield): push it in first"); break; }
        if (!a->apu_sw && !panels_dc(a)) { toast(RGB(255, 210, 120), "No power for the APU: battery is OFF (right console)"); break; }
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
        if (panels_get(act == ACT_START_R ? SW_FIRE_R : SW_FIRE_L)) { toast(RGB(255, 210, 120), "That engine's fire handle is pulled (glareshield): push it in first"); break; }
        ac_engine_start(a, act == ACT_START_R);
        break;
    case ACT_CUT_L: case ACT_CUT_R: {
        int e = act == ACT_CUT_R;
        if (a->thr_cut[e] && panels_get(e ? SW_FIRE_R : SW_FIRE_L)) { toast(RGB(255, 210, 120), "That engine's fire handle is pulled (glareshield): push it in first"); break; }
        ac_set_cut(a, e, !a->thr_cut[e]);
        if (!a->thr_cut[e]) toast(RGB(200, 230, 255), "%s throttle to IDLE", e ? "Right" : "Left");
        break;
    }
    case ACT_EJECT:
        if (a->crashed) break;
        if (a->on_ground && ac_speed(a) < 5) { toast(RGB(255, 210, 120), "Parked: climb out with the WALK button instead"); break; }
        eject_pull();
        break;
    case ACT_CANOPY:
        if (!a->canopy_open && a->ias > 25) { toast(RGB(255, 210, 120), "Too fast to open the canopy"); break; }
        a->canopy_open = !a->canopy_open;
        toast(RGB(200, 230, 255), "Canopy %s", a->canopy_open ? "opening" : "closing");
        break;
    case ACT_LT_NAV: a->lights ^= LT_NAV; break;
    case ACT_LT_BCN: a->lights ^= LT_BEACON; break;
    case ACT_LT_STROBE: a->lights ^= LT_STROBE; break;
    case ACT_LT_LAND: a->lights ^= LT_LANDING; break;
    case ACT_LT_TAXI: a->lights ^= LT_TAXI; break;
    case ACT_LT_CKPT:
        if (delta == 0) a->cockpit_lt = (a->cockpit_lt + 1) % 4;
        else a->cockpit_lt = a->cockpit_lt + delta < 0 ? 0 : a->cockpit_lt + delta > 3 ? 3 : a->cockpit_lt + delta;
        break;
    case ACT_EXT_FEED:
        ac_set_ext_feed(a, !a->ext_feed);
        if (ac_tanks(a) == 0) toast(RGB(200, 230, 255), "Drop tank feed %s (no drop tanks hung)", a->ext_feed ? "on" : "off");
        else toast(RGB(200, 230, 255), a->ext_feed ? "Drop tanks feeding" : "Drop tanks shut off: their fuel is kept");
        break;
    case ACT_XFEED:
        a->xfeed = !a->xfeed;
        toast(RGB(200, 230, 255), a->xfeed ? "Crossfeed on: either pump feeds both engines" : "Crossfeed off");
        break;
    case ACT_BINGO: {
        float step = G.set.units ? 100.0f : 113.398f;     /* 100 kg or 250 lb */
        int d = delta ? delta : 1;
        a->bingo = roundf(a->bingo / step) * step + d * step;
        if (a->bingo < 0) a->bingo = 0;
        if (a->bingo > ac_fuel_max(a)) a->bingo = d > 0 && delta == 0 ? 0 : roundf(ac_fuel_max(a) / step) * step;
        break;
    }
    case ACT_MCAUTION: G.master_caution = 0; break;
    case ACT_MFD_L: case ACT_MFD_R: cockpit_mfd_zoom(act == ACT_MFD_R); break;
    case ACT_MFD_OSB: {
        int d2 = 0, more = cockpit_mfd_osb(delta, &d2);
        if (more != ACT_NONE && more != ACT_MFD_OSB) { game_action(more, d2); return; }
        break;
    }
    case ACT_CDU: cockpit_mfd_zoom(ZOOM_CDU); break;
    case ACT_CDU_KEY: cdu_press(a, delta, G.set.units); break;
    case ACT_HOOK:
        if (a->type != PLANE_F18) break;
        carrier_hook_toggle();
        break;
    case ACT_LAUNCH:
        if (a->type != PLANE_F18) break;
        if (carrier_cat() == CAT_HOLD) carrier_launch(a);
        else toast(RGB(255, 210, 120), "The catapult button works when the jet is hooked to the catapult");
        break;
    case ACT_LAD: cockpit_lad_next(delta); break;
    case ACT_B1_SWEEP:
        b1b_sweep_step(delta ? delta : 1);
        toast(RGB(200, 230, 255), "Wing sweep %d degrees", (int)(b1b_sweep_deg() + 0.5f));
        break;
    case ACT_B1_BAY:
        b1b_bay_toggle();
        toast(RGB(200, 230, 255), "Weapon bay doors %s", b1b_bay_open() ? "opening" : "closing");
        break;
    case ACT_B1_CPFLY:
        if (a->type != PLANE_B1B) break;
        if (b1b_copilot_flying()) {
            b1b_copilot_set_fly(0);
            ac_ap_engage(a, 0);
            if (G.tc_idx > 0) { G.tc_idx = 0; toast(RGB(255, 210, 120), "You have the controls. Time speed-up off."); }
            else toast(RGB(200, 230, 255), "You have the controls.");
        } else if (a->crashed) {
        } else if (a->on_ground) {
            toast(RGB(255, 210, 120), "The copilot flies once you are in the air.");
        } else {
            if (a->ap_alt < 150) a->ap_alt = (float)a->y;
            if (a->ap_spd <= 1) a->ap_spd = ac_default_ap_spd(a->type);
            a->ap_hdg = a->heading;
            a->ap_mode = G.job.active ? AP_NAV : AP_HDG;
            nav_to_job();
            ac_ap_engage(a, 1);
            b1b_copilot_set_fly(1);
            toast(RGB(150, 255, 170), "Copilot flying. TIME speeds up time; press COPILOT FLY again to take the controls.");
        }
        break;
    case ACT_B1_CPFIND:
        if (a->type == PLANE_B1B) {
            int n = b1b_copilot_find_targets();
            if (n > 0) toast(RGB(140, 240, 160), "Copilot: %d target%s marked. Square picks the next mark.", n, n == 1 ? "" : "s");
            else toast(RGB(255, 200, 90), "Copilot: no enemy targets in range");
        }
        break;
    case ACT_B1_CPMARK:
        if (a->type == PLANE_B1B) {
            int i = b1b_copilot_mark_look();
            if (i >= 0) {
                const Target *tt;
                weapons_targets(&tt);
                toast(RGB(140, 240, 160), "Copilot: marked the %s you are looking at.", weapons_target_name(tt[i].kind));
            } else toast(RGB(255, 200, 90), "Copilot: no target in your view");
        }
        break;
    case ACT_WPN_NEXT: weapons_next(); break;
    case ACT_MASTER_ARM: weapons_set_armed(!weapons_armed()); break;
    case ACT_AP:
        if (a->type == PLANE_B1B && b1b_copilot_flying()) { toast(RGB(255, 210, 120), "The copilot is flying. Press COPILOT FLY to take the controls."); break; }
        if (s->heli) { toast(RGB(200, 230, 255), G.set.assist == 0 ? "No autopilot: let go of the stick and collective and it hovers and holds height" : "No autopilot: Easy flying (Settings) holds the hover and height for you"); break; }
        if (a->ap_on) { ac_ap_engage(a, 0); toast(RGB(255, 210, 120), "Autopilot off"); }
        else if (a->on_ground) toast(RGB(255, 210, 120), "Take off first, then switch on the autopilot");
        else if (a->type == PLANE_A10 && !panels_get(SW_EAC)) toast(RGB(255, 210, 120), "The autopilot needs EAC on (left console, in front of the throttles)");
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
        else if (a->type == PLANE_A10 && !panels_get(SW_EGI)) toast(RGB(255, 210, 120), "NAV needs the navigator: EGI is OFF (right console)");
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
    case ACT_LASER:
        tgp_laser_toggle();
        toast(RGB(200, 230, 255), "Laser %s", tgp_laser_armed() ? "ARM: it shines while a GBU-12 falls" : "SAFE");
        break;
    case ACT_FLARE: weapons_flare_button(); break;
    case ACT_TOTRIM: toast(RGB(200, 230, 255), "Trim set for take-off"); break;
    default:
        if (act >= ACT_PANEL0 && act < ACT_COUNT) panel_action(a, act - ACT_PANEL0, delta);
        break;
    }
    /* each kind of control has its own click */
    switch (act) {
    case ACT_ENGINE: case ACT_START_L: case ACT_START_R: case ACT_AP: case ACT_AP_NAV:
    case ACT_MCAUTION: case ACT_MFD_OSB: case ACT_CDU_KEY: case ACT_WPN_NEXT: case ACT_MASTER_ARM: case ACT_FLARE: case ACT_TOTRIM:
    case ACT_LAUNCH: case ACT_LAD: case ACT_B1_BAY: case ACT_B1_CPFLY: case ACT_B1_CPFIND: case ACT_B1_CPMARK:
        audio_play(SND_CLICK_BUTTON, 0.6f, 1.0f); break;
    case ACT_PANEL0 + KN_UHF_VOL: case ACT_PANEL0 + KN_DEFOG:
        audio_play(SND_CLICK_KNOB, 0.5f, 1.0f); break;
    case ACT_MFD_L: case ACT_MFD_R: case ACT_CDU: break;
    case ACT_HDG: case ACT_ALT: case ACT_SPD: case ACT_LT_CKPT: case ACT_BINGO:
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
        if (a->on_ground && a->apu_sw) return a->type == PLANE_B1B ? "Engines running: APU off, then D-pad up for power" : "Engines running: APU off, close the canopy";
        if (a->on_ground && a->canopy_open && a->type != PLANE_B1B) return "Close the canopy (square), then D-pad up for power";
        return NULL;
    }
    if (!a->on_ground) return NULL;
    if (!a->pump[0] || !a->pump[1]) return "Start: turn on FUEL L and R";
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
    /* the switches: power, screens, navigator, oxygen and the rest where they go for flying, the fire handles in */
    panels_all_normal();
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
    if (a->canopy_open && a->type != PLANE_B1B && a->ias < 25) { pad_action(ACT_CANOPY, 0); return; }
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

/* who is flying for the time speed-up: the B-1B's copilot must have the controls; the other
 * aircraft keep their own rule (the autopilot on) */
static int tc_flying_ok(const Aircraft *a)
{
    return a->type == PLANE_B1B ? b1b_copilot_flying() : a->ap_on;
}

void game_tc_next(void)
{
    Aircraft *a = &G.ac;
    if (a->type == PLANE_B1B && !b1b_copilot_flying()) { toast(RGB(255, 210, 120), "The B-1B's time speed-up needs the copilot flying (COPILOT FLY)"); return; }
    if (!a->ap_on) { toast(RGB(255, 210, 120), "Switch on the autopilot (triangle) to speed up time"); return; }
    if (a->on_ground || a->agl < 150) { toast(RGB(255, 210, 120), "Climb higher to speed up time"); return; }
    G.tc_idx = (G.tc_idx + 1) % TC_COUNT;
    toast(RGB(200, 230, 255), "Time x%d", TC_LEVELS[G.tc_idx]);
}

static void tc_check(void)
{
    if (G.tc_idx == 0) return;
    const char *why = NULL;
    if (!tc_flying_ok(&G.ac)) why = G.ac.type == PLANE_B1B ? "Time speed-up needs the copilot flying (COPILOT FLY)" : "Time speed-up needs the autopilot on";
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
    G.cock_zoom = 1;
    G.cam_msg_t = 2.0f;
}

static int hud_button(int b)
{
    switch (b) {
    case HB_CAM: game_cam_next(1); return 1;
    case HB_TIME: game_tc_next(); return 1;
    case HB_B1_CP: game_action(ACT_B1_CPFLY, 0); return 1;
    case HB_B1_FIND: game_action(ACT_B1_CPFIND, 0); return 1;
    case HB_B1_MARK: game_action(ACT_B1_CPMARK, 0); return 1;
    case HB_WALK:
        if (game_can_walk()) game_start_walk();
        else toast(RGB(255, 210, 120), "Stop the plane to walk (or use the autopilot in an airliner)");
        return 1;
    case HB_MAP: G.back_mode = G.mode; G.mode = M_MAP; G.map_cx = G.ac.x; G.map_cz = G.ac.z; G.map_page = 0; return 1;
    case HB_MENU: open_pause(); return 1;
    case HB_NVG:
        G.nvg = !G.nvg;
        audio_play(SND_CLICK, 0.6f, 1.0f);
        toast(G.nvg ? RGB(150, 255, 150) : RGB(200, 230, 255), G.nvg ? "Night vision on" : "Night vision off");
        return 1;
    case HB_ARM: weapons_set_armed(!weapons_armed()); return 1;
    case HB_HOOK: game_action(ACT_HOOK, 0); return 1;
    case HB_LAUNCH: game_action(ACT_LAUNCH, 0); return 1;
    case HB_MARK: hmcs_mark(); return 1;
    case HB_WING:
        if (G.ac.type == PLANE_AH64) { gunner_order(gunner_mode() == GN_HOLD ? GO_FREE : GO_HOLD); return 1; }
        weapons_wing_order(weapons_wing_state() != WG_ATTACK);
        audio_play(SND_CLICK_BUTTON, 0.6f, 1.2f);
        return 1;
    case HB_EJECT:
        eject_pull();
        return 1;
    case HB_RADIO:
        radio_toggle();
        return 1;
    case HB_HUB: return 1;   /* opened or closed the menu's rings */
    }
    return 0;
}

int game_eject_button(void)
{
    const Aircraft *a = &G.ac;
    if (a->crashed || a->on_ground || a->type != PLANE_A10 || eject_active()) return 0;
    return weapons_damage() >= 40 || a->eng_broken[0] || a->eng_broken[1] ||
           (a->eng_state[0] != SYS_RUN && a->eng_state[1] != SYS_RUN);
}

void game_env_step(float dt, double x, double z)
{
    env_update(&G.env, dt * day_rate(), dt, x, z);
}

static float dead(float v, float d) { return fabsf(v) < d ? 0 : (v - (v > 0 ? d : -d)) / (1 - d); }

/* the PC's flight stick and flying keys (Input.ext_*): the Vita never sets them, so this does nothing there */
static void ext_flight(const Input *in, float dt, unsigned used)
{
    Aircraft *a = &G.ac;
    unsigned p = in->ext_pressed, h = in->ext_held;
    (void)used;
    if (in->ext_axes & EXT_AX_STICK) {
        float pitch = in->ext_pitch, roll = in->ext_roll;
        if (G.set.invert_pitch) pitch = -pitch;
        if (a->ap_on && !(a->type == PLANE_B1B && b1b_copilot_flying()) && (fabsf(pitch) > 0.5f || fabsf(roll) > 0.5f)) {
            ac_ap_engage(a, 0);
            toast(RGB(255, 210, 120), "Autopilot off");
        }
        if (fabsf(pitch) > fabsf(G.ctl.pitch)) G.ctl.pitch = pitch;
        if (fabsf(roll) > fabsf(G.ctl.roll)) G.ctl.roll = roll;
    }
    if ((in->ext_axes & EXT_AX_RUDDER) && fabsf(in->ext_yaw) > fabsf(G.ctl.yaw)) G.ctl.yaw = in->ext_yaw;

    /* the throttle lever takes over once it is moved, and keeps the throttles until the keys,
       the D-pad or the autopilot's speed hold move them instead */
    static int thr_follow;
    static float thr_ref = -1;
    int cut = a->thr_cut[0] || a->thr_cut[1];
    if (PLANES[a->type].heli) h &= ~(unsigned)(EXT_THR_UP | EXT_THR_DOWN);   /* (the collective's own code takes them) */
    if (h & (EXT_THR_UP | EXT_THR_DOWN)) {
        thr_follow = 0;
        if ((p & EXT_THR_UP) && cut && a->throttle <= 0.001f) {
            for (int e = 0; e < 2; e++) if (a->thr_cut[e]) ac_set_cut(a, e, 0);
            toast(RGB(200, 230, 255), "Throttles to IDLE");
            audio_play(SND_CLICK, 0.5f, 1.0f);
        } else if (h & EXT_THR_UP) a->throttle = fminf(1, a->throttle + dt * 0.5f);
        if (h & EXT_THR_DOWN) a->throttle = fmaxf(0, a->throttle - dt * 0.5f);
    }
    if (in->ext_axes & EXT_AX_THROTTLE) {
        float t = fminf(1, fmaxf(0, in->ext_throttle));
        if (thr_ref < 0 || a->ap_on || (in->held & (BTN_UP | BTN_DOWN)) || (h & (EXT_THR_UP | EXT_THR_DOWN))) {
            if (thr_follow || thr_ref < 0) thr_ref = t;
            thr_follow = 0;
        }
        if (!thr_follow && fabsf(t - thr_ref) > 0.03f) thr_follow = 1;
        if (thr_follow) {
            /* pushed forward out of OFF: over the detent to IDLE first */
            if (cut && t > 0.04f) {
                for (int e = 0; e < 2; e++) if (a->thr_cut[e]) ac_set_cut(a, e, 0);
                toast(RGB(200, 230, 255), "Throttles to IDLE");
                audio_play(SND_CLICK, 0.5f, 1.0f);
            }
            a->throttle = t;
            thr_ref = t;
        }
    }
    if (((h & EXT_THR_UP) || ((in->ext_axes & EXT_AX_THROTTLE) && thr_follow)) && a->park_brake && a->on_ground && a->throttle > 0.3f) {
        a->park_brake = 0;
        toast(RGB(200, 230, 255), "Parking brake off");
    }

    if (h & EXT_SPDBRK) G.ctl.brakes = 1;
    if (p & EXT_GEAR) pad_action(ACT_GEAR, 0);
    if (p & EXT_FLAPS_UP) pad_action(ACT_FLAPS, -1);
    if (p & EXT_FLAPS_DOWN) pad_action(ACT_FLAPS, 1);
    if (p & EXT_AP) pad_action(ACT_AP, 0);
    if (p & EXT_CANOPY) pad_action(ACT_CANOPY, 0);
    if (p & EXT_PARK) pad_action(ACT_PARK, 0);
    if (p & EXT_CAM) game_cam_next(1);
    if (p & EXT_RADIO) radio_toggle();
    if (p & EXT_NVG) hud_button(HB_NVG);
    if (p & EXT_MAP) hud_button(HB_MAP);
    if (p & EXT_TIME) game_tc_next();
    if (p & EXT_WING) hud_button(HB_WING);
    if (p & EXT_WALK) hud_button(HB_WALK);
    if ((p & EXT_EJECT) && a->type == PLANE_A10 && !a->on_ground && !eject_active()) eject_pull();
    if (p & EXT_LOOK_CENTER) { G.look_yaw = 0; G.look_pitch = 0; G.cock_zoom = 1; }
}

static void fly_input(const Input *in, float dt)
{
    Aircraft *a = &G.ac;
    const PlaneSpec *s = &PLANES[a->type];
    memset(&G.ctl, 0, sizeof G.ctl);
    if (in->pressed & BTN_START) { open_pause(); return; }
    if (in->pressed & BTN_SELECT) game_cam_next(1);
    if (a->crashed) return;

    /* touching: the buttons on the screen first, then the cockpit */
    if (in->tapped && ui_ring_open() && hud_button(ui_hud_touch(in->tx, in->ty))) return;   /* the menu's rings lie over the rest */
    if (in->tapped && radio_touch(in->tx, in->ty)) return;
    if (in->tapped && crew_touch(in->tx, in->ty)) return;
    if (in->tapped && hud_button(ui_hud_touch(in->tx, in->ty))) return;
    if (in->tapped && radio_open()) { radio_toggle(); return; }   /* a tap anywhere else closes the menu */
    view_cockpit_input(in, dt);
    /* armed in the air, X O triangle square fire the weapons instead (L+R together arms) */
    unsigned used = weapons_input(in, dt);
    /* the AH-64's TGP page: D-pad left/right zooms, square locks or unlocks (unarmed) */
    if (a->type == PLANE_AH64 && view_in_cockpit() && cockpit_mfd_zoomed() >= 0 && cockpit_mfd_zoomed() <= 1 &&
        cockpit_mfd_page(cockpit_mfd_zoomed()) == PG_TGP) {
        if (in->pressed & BTN_RIGHT) { tgp_set_fov(tgp_fov_idx() < TGP_FOVS - 1 ? tgp_fov_idx() + 1 : tgp_fov_idx()); used |= BTN_RIGHT; }
        if (in->pressed & BTN_LEFT) { tgp_set_fov(tgp_fov_idx() > 0 ? tgp_fov_idx() - 1 : 0); used |= BTN_LEFT; }
        if (!weapons_armed() && (in->pressed & BTN_SQUARE)) { tgp_track_toggle(); used |= BTN_SQUARE; }
    }

    float pitch = dead(in->ly, 0.1f), roll = dead(in->lx, 0.1f);
    if (G.set.invert_pitch) pitch = -pitch;
    if (a->ap_on && !(a->type == PLANE_B1B && b1b_copilot_flying()) && (fabsf(in->ly) > 0.6f || fabsf(in->lx) > 0.6f)) {
        ac_ap_engage(a, 0);
        toast(RGB(255, 210, 120), "Autopilot off");
    }
    G.ctl.pitch = pitch;
    G.ctl.roll = roll;

    if (a->ap_on) {
        if ((in->pressed & BTN_R) && !(used & BTN_R)) pad_action(ACT_SPD, 1);
        if ((in->pressed & BTN_L) && !(used & BTN_L)) pad_action(ACT_SPD, -1);
        if (in->pressed & BTN_UP) pad_action(ACT_ALT, 1);
        if (in->pressed & BTN_DOWN) pad_action(ACT_ALT, -1);
        if (in->pressed & BTN_RIGHT) pad_action(ACT_HDG, 1);
        if (in->pressed & BTN_LEFT) pad_action(ACT_HDG, -1);
    } else if (s->heli) {
        /* the Apache: D-pad up/down is the collective, L/R the pedals. With easy flying on, the
           collective springs back to the middle (hold height) when you let go, unless a throttle
           lever is plugged in and holds it */
        int lever = (in->ext_axes & EXT_AX_THROTTLE) != 0;
        /* on the PC the throttle keys (W/S) and a stick's throttle buttons work like the D-pad */
        int up = (in->held & BTN_UP) || (in->ext_held & EXT_THR_UP), down = (in->held & BTN_DOWN) || (in->ext_held & EXT_THR_DOWN);
        if (a->assist && !lever) {
            if (up) a->throttle = fminf(1, fmaxf(a->throttle, 0.5f) + dt * 1.2f);
            else if (down) a->throttle = fmaxf(0, fminf(a->throttle, 0.5f) - dt * 1.2f);
            else a->throttle += (0.5f - a->throttle) * fminf(1, dt * 6);
        } else {
            if (up) a->throttle = fminf(1, a->throttle + dt * 0.35f);
            if (down) a->throttle = fmaxf(0, a->throttle - dt * 0.35f);
        }
        if ((in->held & BTN_L) && !(used & BTN_L)) G.ctl.yaw = -1;
        if ((in->held & BTN_R) && !(used & BTN_R)) G.ctl.yaw = 1;
        if (up && a->park_brake && a->on_ground) a->park_brake = 0;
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
        if ((in->held & BTN_L) && !(used & BTN_L)) G.ctl.yaw = -1;
        if ((in->held & BTN_R) && !(used & BTN_R)) G.ctl.yaw = 1;
        if ((in->held & BTN_UP) && a->park_brake && a->on_ground && a->throttle > 0.3f) {
            a->park_brake = 0;
            toast(RGB(200, 230, 255), "Parking brake off");
        }
    }
    unsigned btn = in->pressed & ~used;
    G.ctl.brakes = (in->held & BTN_CROSS & ~used) != 0;
    /* the stick's trigger works the wheel brakes when the gun can't fire (on the ground, master arm off) */
    if (weapons_ext_input(in)) G.ctl.brakes = 1;
    ext_flight(in, dt, used);
    if (btn & BTN_SQUARE) pad_action(ACT_CANOPY, 0);
    if (btn & BTN_CIRCLE) pad_action(ACT_GEAR, 0);
    if (btn & BTN_TRIANGLE) pad_action(ACT_AP, 0);
    (void)s;
}

static void sim_run(float dt_real)
{
    float tc = game_tc();
    float total = dt_real * tc;
#ifdef WARTHOG_PC
    const float step = 1.0f / 240.0f;   /* the PC works the flight out in finer steps: smoother and steadier */
    const int nmax = 800;
#else
    const float step = 1.0f / 60.0f;
    const int nmax = 200;
#endif
    int n = (int)ceilf(total / step);
    if (n < 1) n = 1;
    if (n > nmax) n = nmax;
    float h = total / n;
    G.ac.assist = G.set.assist == 0;
    /* the cockpit's stability and anti-skid switches (they work with power on) */
    if (G.ac.type == PLANE_A10) {
        int dc = panels_dc(&G.ac);
        G.ctl.hyd_out = emerg_hyd_out();
        G.ctl.man_rev = panels_get(SW_MRFCS);
        G.ctl.gear_emer = panels_get(SW_GEAR_EMER);
        /* the stability system works through the hydraulics too */
        int hyd_sas = G.ctl.man_rev || G.ctl.hyd_out == 3;
        G.ctl.sas_off = (!panels_get(SW_YAW_SAS) || !dc || hyd_sas ? 1 : 0) | (!panels_get(SW_PITCH_SAS) || !dc || hyd_sas ? 2 : 0);
        G.ctl.no_antiskid = !panels_get(SW_ANTISKID) || !dc;
        if (G.ac.ap_on && hyd_sas) { ac_ap_engage(&G.ac, 0); toast(RGB(255, 210, 120), "Autopilot off: it can't fly without the hydraulics"); }
    } else G.ctl.hyd_out = G.ctl.man_rev = G.ctl.gear_emer = 0;
    for (int i = 0; i < n; i++) {
        ac_step(&G.ac, h, &G.ctl, &G.env);
        carrier_step(&G.ac, h);   /* the catapult and the wires */
        if (G.ac.touchdown) break;
        if (G.ac.crashed && G.ac.crashed != CRASH_SLIDE) break;
        if (G.tc_idx > 0) { tc_check(); if (G.tc_idx == 0) break; }
    }
    env_update(&G.env, total * day_rate(), dt_real, G.ac.x, G.ac.z);
    emerg_update(&G.ac, total);
    if (G.ac.type == PLANE_A10)
        panels_update(&G.ac, total, fmaxf(env_rain(&G.env, G.ac.x, G.ac.z), env_fog(&G.env, G.ac.x, G.ac.z)));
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
        if (carrier_on_deck(a->x, a->z)) {
            /* a carrier jet is flown onto the deck without a flare: firm is how it's done */
            if (vs < 6.0f) toast(RGB(150, 255, 170), "On the deck (%.1f m/s)", vs);
            else toast(RGB(255, 220, 120), "Hard deck landing (%.1f m/s)", vs);
        } else if (vs < 0.6f) toast(RGB(150, 255, 170), "Butter! Perfect landing (%.1f m/s)", vs);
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
    float frac = a->fuel / ac_fuel_max(a);
    if (frac < 0.1f && a->engine_on && !G.low_fuel_warned && !a->on_ground) {
        G.low_fuel_warned = 1;
        toast(RGB(255, 180, 90), "Low fuel: about %d km left", (int)ac_range_km(a));
        G.tc_idx = 0;
    }
    if (a->crashed == CRASH_SLIDE && !G.slide_msg) {
        G.slide_msg = 1;
        audio_play(SND_TOUCHDOWN, 1.0f, 0.6f);
        toast(RGB(255, 180, 90), "Belly landing! Hold on while it slides to a stop.");
        G.tc_idx = 0;
    }
    if (!a->crashed) G.slide_msg = 0;
    if (a->crashed && a->crashed != CRASH_SLIDE && G.mode != M_CRASH && G.mode != M_TITLE) {
        if (a->crashed == CRASH_DEAD) audio_play(SND_CRASH, 1.0f, 1.0f);
        G.mode = M_CRASH;
        G.tc_idx = 0;
    }
    Airport ap;
    if (game_at_airport(&ap) && G.home_cell != ap.cell && !fob_is(&ap)) {   /* the forward strip is only a stop */
        G.home_cell = ap.cell;
        game_save();
    }
    if (G.tc_idx > 0) tc_check();
}

/* ------------------------------------------------------------------ walking */

/* send the boarding ladder down (1) or back up (0); its motor whirs as it moves */
static void set_ladder(int out)
{
    if (G.ladder_out == out) return;
    G.ladder_out = out;
    float d = G.mode == M_WALK || G.mode == M_BOARD ? 1.0f : 0.5f;
    audio_play(SND_FLAPS, 0.5f * d, 1.3f);
}

static void ladder_update(float dt)
{
    float want = G.ladder_out ? 1.0f : 0.0f;
    float step = dt * 0.5f;   /* two seconds all the way */
    if (G.ladder < want) G.ladder = fminf(want, G.ladder + step);
    else if (G.ladder > want) G.ladder = fmaxf(want, G.ladder - step);
    model_set_ladder(G.ladder);
}

/* ------------------------------------------------------------------ the base car */

/* the car waits on the apron by the runway start, pointing down the flight line */
static void car_place(void)
{
    Airport ap;
    if (!airport_nearest(G.ac.x, G.ac.z, 1, &ap)) {
        /* no airfield: leave it beside the jet */
        G.car_yaw = G.ac.heading;
        G.car_x = G.ac.x + cosf(G.ac.heading) * 14;
        G.car_z = G.ac.z - sinf(G.ac.heading) * 14;
    } else {
        AirportSpot sp = airport_spot_car(&ap);
        airport_point(&ap, sp.along, sp.across, &G.car_x, &G.car_z);
        G.car_yaw = ap.hdg;
    }
    G.car_y = scene_ground(G.car_x, G.car_z);
    G.car_speed = G.car_steer = G.car_pitch = G.car_roll = 0;
    G.car_placed = 1;
}

/* the driver's door, on the car's left */
static void car_door(double *x, double *z)
{
    float sy = sinf(G.car_yaw), cy = cosf(G.car_yaw);
    *x = G.car_x - cy * 1.45 - sy * 0.3;
    *z = G.car_z + sy * 1.45 - cy * 0.3;
}

/* is (x, z) inside one of the airfield's buildings (grown by pad metres)? */
/* car = 1: for the car, which can't go through the people doors or up the porch step */
static int in_building(double x, double z, float pad, int car)
{
    Airport ap;
    if (!airport_at(x, z, &ap)) return 0;
    AirportBuilding b[16];
    int n = airport_buildings(&ap, b, 16);
    double al, ac;
    airport_local(&ap, x, z, &al, &ac);
    for (int i = 0; i < n; i++) {
        if (fabs(al - b[i].along) >= b[i].len / 2 + pad || fabs(ac - b[i].across) >= b[i].wide / 2 + pad) continue;
        /* the rooms you can walk into: only their walls and furniture are in the way */
        if (rooms_kind(b[i].kind) || b[i].kind == BB_HQ_PORCH) {
            if (rooms_solid(&ap, &b[i], al, ac, pad, car)) return 1;
            continue;
        }
        return 1;
    }
    return 0;
}

int game_in_building(double x, double z) { return in_building(x, z, 0.3f, 1); }

/* is (x, z) inside the parked car? */
static int in_car(double x, double z, float pad)
{
    if (!G.car_placed) return 0;
    double dx = x - G.car_x, dz = z - G.car_z;
    float sy = sinf(G.car_yaw), cy = cosf(G.car_yaw);
    double along = dx * sy + dz * cy, across = dx * cy - dz * sy;
    return fabs(across) < 0.95 + pad && fabs(along) < 2.2 + pad;
}

void game_start_walk(void)
{
    Aircraft *a = &G.ac;
    const PlaneSpec *s = &PLANES[a->type];
    G.look_yaw = G.look_pitch = 0;
    if (!(a->type == PLANE_B1B && b1b_copilot_flying())) G.tc_idx = 0;
    if (a->on_ground) {
        /* climb down the ladder on the left side and step away from it, facing away from the
         * plane; the ladder goes back up behind you */
        double x, y, z;
        BoardRoute r;
        model_board_route(a->type, &r);
        ac_to_world(a, r.foot[0] + r.out[0] * 1.1f, 0, r.foot[2], &x, &y, &z);
        if (world_is_water(x, z)) {
            float side = s->fus_h * 0.5f + 1.8f;
            ac_to_world(a, side, 0, s->length * 0.12f, &x, &y, &z);
        }
        if (a->crashed) {
            /* off a jet lying on its belly: you climb down over the nose and stand in front of it */
            ac_to_world(a, -2.5f, 0, s->length * 0.5f + 3.0f, &x, &y, &z);
        }
        G.walk_x = x; G.walk_z = z;
        G.walk_y = scene_ground(x, z);
        G.walk_yaw = a->crashed ? a->heading + PI_F * 0.85f : a->heading + r.side * PI_F / 2;
        G.walk_jump = 0; G.walk_vy = 0;
        G.ladder = 1;
        set_ladder(0);
        if (!G.car_placed || world_dist(G.car_x, G.car_z, a->x, a->z) > 3000) car_place();
        a->throttle = 0;
        a->park_brake = 1;
        a->canopy_open = 1;   /* climbing out: the canopy goes up */
        a->canopy = 1;
        G.autostart = 0;
        G.mode = M_WALK;
    } else {
        if (a->type == PLANE_B1B) {   /* start in the pilot's seat, looking forward */
            G.cab_x = B1B_EYE_X;
            G.cab_z = B1B_EYE_Z - 0.12f;
            G.cab_yaw = 0;
        } else {
            G.cab_x = 0;
            G.cab_z = s->cabin_front - 1.0f;
            G.cab_yaw = PI_F;
        }
        G.mode = M_CABIN;
    }
}

void game_back_to_cockpit(void)
{
    G.mode = M_FLY;
    set_ladder(0);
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
    if (eject_walk_target(G.walk_prompt, sizeof G.walk_prompt)) { G.walk_target = WT_HELO; return; }
    if (G.ac.crashed) {
        /* the wreck: nothing to climb into */
        if (world_dist(G.walk_x, G.walk_z, G.ac.x, G.ac.z) < 14)
            snprintf(G.walk_prompt, sizeof G.walk_prompt, eject_down() ? "This jet won't fly again" : "This jet won't fly again. Start: new jet");
        return;
    }
    const PlaneSpec *s = &PLANES[G.ac.type];
    double best = 1e9;
    double dp = world_dist(G.walk_x, G.walk_z, G.ac.x, G.ac.z);
    if (dp < fmax(s->length * 0.6, 6.0) + 3) {
        G.walk_target = WT_PLANE;
        best = dp;
        /* standing at the ladder: open it, or climb it once it is down */
        BoardRoute r;
        double fx, fy, fz;
        model_board_route(G.ac.type, &r);
        ac_to_world(&G.ac, r.foot[0] + r.out[0] * 0.6f, 0, r.foot[2], &fx, &fy, &fz);
        if (world_dist(G.walk_x, G.walk_z, fx, fz) < 2.2) {
            if (!r.lowered) snprintf(G.walk_prompt, sizeof G.walk_prompt, "X: Climb up to the door");
            else snprintf(G.walk_prompt, sizeof G.walk_prompt, G.ladder > 0.5f ? "X: Climb the ladder" : "X: Open the boarding ladder");
        }
        else
            snprintf(G.walk_prompt, sizeof G.walk_prompt, "X: Climb into the %s", s->name);
    }
    for (int i = 0; i < g_park_on && G.ac.on_ground && !G.practice; i++) {
        const Aircraft *p = &g_park[i];
        double d = world_dist(G.walk_x, G.walk_z, p->x, p->z);
        if (d < fmax(PLANES[p->type].length * 0.6, 6.0) + 3 && d < best) {
            best = d;
            G.walk_target = WT_OTHER;
            g_walk_park = i;
            snprintf(G.walk_prompt, sizeof G.walk_prompt, "X: Fly the %s instead", short_name(p->type));
        }
    }
    if (G.car_placed) {
        double dx, dz;
        car_door(&dx, &dz);
        double d = world_dist(G.walk_x, G.walk_z, dx, dz);
        if (d < 2.6 && d < best) {
            best = d;
            G.walk_target = WT_CAR;
            snprintf(G.walk_prompt, sizeof G.walk_prompt, "X: Drive the car");
        }
    }
    /* inside the rooms: the briefing, the map table, the cook, the crew chief... */
    char rp[sizeof G.walk_prompt];
    double rd;
    int rt = rooms_target(G.walk_x, G.walk_z, rp, sizeof rp, &rd);
    if (rt != WT_NONE && rd < best) {
        best = rd;
        G.walk_target = rt;
        snprintf(G.walk_prompt, sizeof G.walk_prompt, "%s", rp);
    }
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

static void car_get_in(void)
{
    G.mode = M_DRIVE;
    G.car_speed = 0;
    G.car_look = 0;
    G.look_pitch = 0;
    audio_play(SND_CLICK, 0.5f, 0.7f);   /* the door */
}

static void car_get_out(void)
{
    /* out of the driver's door, or the other side if that is blocked */
    float sy = sinf(G.car_yaw), cy = cosf(G.car_yaw);
    for (int side = -1; side <= 1; side += 2) {
        double x = G.car_x + side * cy * 1.6, z = G.car_z - side * sy * 1.6;
        if (world_is_water(x, z) || in_building(x, z, 0.3f, 0) || inside_plane(x, z, 0.3f) || inside_parked(x, z, 0.3f)) continue;
        G.walk_x = x; G.walk_z = z;
        break;
    }
    G.walk_y = scene_ground(G.walk_x, G.walk_z);
    G.walk_yaw = G.car_yaw;
    G.walk_jump = G.walk_vy = 0;
    G.look_pitch = 0;
    G.car_speed = 0;
    G.mode = M_WALK;
    audio_play(SND_CLICK, 0.5f, 0.7f);
}

/* the ops building: the briefing, when the war has missions for you */
static void hq_open(void)
{
    if (CAMP.state != CS_NONE) { toast(RGB(255, 210, 120), "You're on a sortie already: go and fly it"); return; }
    if (!G.ac.on_ground || G.ac.crashed || !campaign_at_base()) {
        toast(RGB(255, 210, 120), "Bring an A-10 back to this base to take missions");
        return;
    }
    G.back_mode = M_WALK;
    G.mode = M_BRIEF;
    G.cursor2 = 0;
    for (int i = 0; i < MAX_TOASTS; i++) G.toast[i].t = 0;
}

/* would the car fit here? its corners and middle must be on the airfield, clear of everything */
static int car_fits(double x, double z, float yaw)
{
    Airport ap;
    if (!airport_at(x, z, &ap)) return 0;
    float sy = sinf(yaw), cy = cosf(yaw);
    static const float P[5][2] = {{0, 0}, {-0.9f, 2.15f}, {0.9f, 2.15f}, {-0.9f, -2.15f}, {0.9f, -2.15f}};
    for (int i = 0; i < 5; i++) {
        double px = x + cy * P[i][0] + sy * P[i][1], pz = z - sy * P[i][0] + cy * P[i][1];
        if (world_is_water(px, pz) || in_building(px, pz, 0.1f, 1) || inside_plane(px, pz, 0.4f) || inside_parked(px, pz, 0.4f)) return 0;
    }
    return 1;
}

static void drive_update(const Input *in, float dt)
{
    if (in->pressed & BTN_START) { open_pause(); return; }
    if (in->tapped) {
        int b = ui_hud_touch(in->tx, in->ty);
        if (b == HB_HUB || b == HB_MAP || b == HB_MENU || b == HB_NVG) { hud_button(b); return; }
        if (b == HB_WALK) {
            if (fabsf(G.car_speed) < 3) { car_get_out(); return; }
            toast(RGB(255, 210, 120), "Slow down to get out");
        }
    }
    if (in->pressed & BTN_CROSS) {
        if (fabsf(G.car_speed) < 3) { car_get_out(); return; }
        toast(RGB(255, 210, 120), "Slow down to get out");
    }
    if (in->pressed & BTN_TRIANGLE) G.car_cam = !G.car_cam;
    if (in->pressed & BTN_SQUARE) {
        G.car_lights = !G.car_lights;
        audio_play(SND_CLICK, 0.4f, 1.2f);
    }
    /* pedals and wheel */
    float gas = -dead(in->ly, 0.15f);
    if ((in->held & BTN_R) || (in->held & BTN_UP)) gas = 1;
    if ((in->held & BTN_L) || (in->held & BTN_DOWN)) gas = -1;
    float wheel = dead(in->lx, 0.12f);
    if (in->held & BTN_LEFT) wheel = -1;
    if (in->held & BTN_RIGHT) wheel = 1;
    float v = G.car_speed;
    const float vmax = 24, vrev = 6;
    if (gas > 0) {
        if (v < -0.3f) v += 9 * gas * dt;                         /* braking out of reverse */
        else v += 4.2f * gas * (1 - v / vmax) * dt;
    } else if (gas < 0) {
        if (v > 0.3f) v += 9 * gas * dt;                          /* braking */
        else v += 2.5f * gas * (1 + v / vrev) * dt;               /* reverse */
    }
    float roll = (0.25f + fabsf(v) * 0.012f) * dt;                /* tyres and air */
    if (fabsf(v) <= roll && gas == 0) v = 0;
    else if (gas == 0) v -= v > 0 ? roll : -roll;
    /* the wheel turns less at speed, so the car stays easy to hold */
    float lock = 0.55f / (1 + fabsf(v) / 12);
    float want = wheel * lock;
    G.car_steer += (want - G.car_steer) * fminf(1, dt * 6);
    float yaw = wrap_angle(G.car_yaw + v / 2.7f * tanf(G.car_steer) * dt);
    double nx = G.car_x + sinf(yaw) * v * dt, nz = G.car_z + cosf(yaw) * v * dt;
    if (car_fits(nx, nz, yaw)) {
        G.car_x = nx; G.car_z = nz; G.car_yaw = yaw;
    } else if (fabsf(v) > 0.5f) {
        if (fabsf(v) > 4) audio_play(SND_TOUCHDOWN, fminf(0.8f, fabsf(v) * 0.05f), 0.7f);   /* a bump */
        v = -v * 0.2f;
    } else v = 0;
    G.car_speed = v;
    /* sit on the ground: lean with it front to back and side to side */
    float sy = sinf(G.car_yaw), cy = cosf(G.car_yaw);
    double hf = scene_ground(G.car_x + sy * 1.4, G.car_z + cy * 1.4), hb = scene_ground(G.car_x - sy * 1.4, G.car_z - cy * 1.4);
    double hr = scene_ground(G.car_x + cy * 0.8, G.car_z - sy * 0.8), hl = scene_ground(G.car_x - cy * 0.8, G.car_z + sy * 0.8);
    G.car_y += ((hf + hb) / 2 - G.car_y) * fminf(1, dt * 10);
    G.car_pitch = atanf((float)(hf - hb) / 2.8f);   /* nose up going uphill */
    G.car_roll = atanf((float)(hl - hr) / 1.6f);    /* right side down when the right is lower */
    /* looking around: the right stick turns your head (chase camera: swings round the car) */
    G.car_look = fmaxf(-2.6f, fminf(2.6f, G.car_look + dead(in->rx, 0.15f) * 2.2f * dt));
    if (fabsf(in->rx) < 0.15f) G.car_look *= 1 - fminf(1, dt * 1.5f);
    G.look_pitch = fmaxf(-0.9f, fminf(0.6f, G.look_pitch - dead(in->ry, 0.15f) * 1.5f * dt));
    /* you ride along in the driver's seat */
    G.walk_x = G.car_x - cy * 0.42; G.walk_z = G.car_z + sy * 0.42;
    G.walk_y = G.car_y;
    G.walk_yaw = G.car_yaw;
    env_update(&G.env, dt * day_rate(), dt, G.walk_x, G.walk_z);
}

static void walk_update(const Input *in, float dt)
{
    if (in->pressed & BTN_START) { open_pause(); return; }
    if (in->tapped) {
        int b = ui_hud_touch(in->tx, in->ty);
        if (b == HB_HUB || b == HB_MAP || b == HB_MENU || b == HB_NVG) { hud_button(b); return; }
        if (b == HB_WALK) {
            if (G.walk_target == WT_PLANE) game_start_board();
            else if (G.walk_target == WT_OTHER) { if (game_take_parked()) game_start_board(); }
            else if (G.walk_target == WT_HELO) eject_board();
            else if (G.walk_target == WT_CAR) car_get_in();
            else if (G.walk_target == WT_HQ) hq_open();
            else if (G.walk_target >= WT_MAPTABLE) rooms_use(G.walk_target);
            else if (eject_down()) toast(RGB(255, 210, 120), "Walk to the helicopter once it lands");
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
    G.look_pitch = fmaxf(-1.4f, fminf(1.2f, G.look_pitch - dead(in->ry, 0.12f) * 1.8f * dt));
    float speed = (in->held & BTN_R) ? 8.0f : 3.5f;
    float sy = sinf(G.walk_yaw), cy = cosf(G.walk_yaw);
    double mx = (sy * fwd + cy * side) * speed * dt, mz = (cy * fwd - sy * side) * speed * dt;
    double lim = 700;
    /* try the whole step, then sliding along x or z (so you can walk along the plane) */
    double tries[3][2] = {{mx, mz}, {mx, 0}, {0, mz}};
    for (int i = 0; i < 3; i++) {
        double nx = G.walk_x + tries[i][0], nz = G.walk_z + tries[i][1];
        if (world_is_water(nx, nz) || inside_plane(nx, nz, 0.3f) || inside_parked(nx, nz, 0.3f)) continue;
        if (in_building(nx, nz, 0.3f, 0) || in_car(nx, nz, 0.25f)) continue;
        /* on the airfield and at the main base you can go anywhere; elsewhere stay near the jet */
        Airport near;
        double ax = G.ac.x, az = G.ac.z;
        eject_walk_anchor(&ax, &az);   /* after ejecting: stay near where you came down */
        if (world_dist(nx, nz, ax, az) > lim && !airport_at(nx, nz, &near)) continue;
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
        case WT_PLANE: game_start_board(); break;
        case WT_OTHER: if (game_take_parked()) game_start_board(); break;
        case WT_HELO: eject_board(); return;
        case WT_CAR: car_get_in(); break;
        case WT_HQ: hq_open(); break;
        case WT_MAPTABLE: case WT_MEAL: case WT_NEWS: case WT_CHIEF: case WT_RECORD: case WT_BED: case WT_STORE: rooms_use(G.walk_target); break;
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

/* ------------------------------------------------------------------ the barracks: the day starts and ends here */

/* back in your barracks room at the main base, with the car parked outside. Only in the war, with
 * the jet parked on its wheels at a base that has barracks, no sortie on, and Settings > Start the day
 * in > Barracks. 1 if you are there now. */
int game_wake(void)
{
    Aircraft *a = &G.ac;
    Airport ap;
    if (G.practice || G.set.start_in || CAMP.state != CS_NONE || CAMP.over) return 0;
    if (!a->on_ground || a->crashed || eject_active() || !ac_stopped(a)) return 0;
    if (!airport_at(a->x, a->z, &ap)) return 0;
    double x, z, cx, cz;
    float yaw, cyaw;
    if (!rooms_wake_spot(&ap, &x, &z, &yaw, &cx, &cz, &cyaw)) return 0;
    G.walk_x = x; G.walk_z = z;
    G.walk_y = scene_ground(x, z);
    G.walk_yaw = wrap_angle(yaw);
    G.walk_jump = G.walk_vy = 0;
    G.walk_phase = 0;
    G.look_yaw = 0; G.look_pitch = -0.1f;
    G.car_x = cx; G.car_z = cz; G.car_yaw = wrap_angle(cyaw);
    G.car_y = scene_ground(cx, cz);
    G.car_speed = G.car_steer = G.car_pitch = G.car_roll = 0;
    G.car_placed = 1;
    G.ladder = 0;
    set_ladder(0);
    a->throttle = 0;
    a->park_brake = 1;
    G.autostart = 0;
    G.tc_idx = 0;
    G.mode = M_WALK;
    G.back_mode = M_FLY;
    G.day_card_t = 4.5f;
    G.day_card_day = CAMP.day > 0 ? CAMP.day : 1;
    return 1;
}

void game_sleep(void)
{
    if (CAMP.state != CS_NONE && !G.practice) {
        toast(RGB(255, 210, 120), "Not yet: you have a sortie on. Fly it, or give it up at ops, then sleep.");
        return;
    }
    /* the next morning, early enough for a dawn mission */
    double day = floor(G.env.time / 86400.0), wake = day * 86400.0 + 5.5 * 3600.0;
    if (G.env.time > wake - 1800) wake += 86400.0;
    env_init(&G.env, wake);
    G.env.mode = campaign_weather(G.set.weather);
    int rest = campaign_sleep();
    /* overnight the jet goes cold and dark, wherever it was left with its engines running */
    Aircraft *a = &G.ac;
    if (a->on_ground && !a->crashed && ac_stopped(a)) go_cold();
    for (int i = 0; i < MAX_TOASTS; i++) G.toast[i].t = 0;
    G.day_card_t = 4.5f;
    G.day_card_day = !G.practice && CAMP.day > 0 ? CAMP.day : env_day(&G.env) + 1;
    G.walk_jump = G.walk_vy = 0;
    if (G.practice)
        toast(RGB(200, 230, 255), "Good morning. (Training and free flight are not saved.)");
    else if (CAMP.over)
        toast(RGB(200, 230, 255), "Good morning. The war is over; ops can start a new one.");
    else if (rest)
        toast(RGB(200, 230, 255), "A day off. The war went on without you: ops has new missions. Game saved.");
    else
        toast(RGB(200, 230, 255), "Good morning, pilot. Ops has today's missions. Game saved.");
    game_save();
}

void game_open_store(void)
{
    G.mode = M_STORE;
    G.back_mode = M_WALK;
    G.cursor2 = 0;
    G.store_tab = 0;
    G.store_msg[0] = 0;
    for (int i = 0; i < MAX_TOASTS; i++) G.toast[i].t = 0;   /* the shop shows its own messages */
}

/* ------------------------------------------------------------------ boarding */

#define CLIMB_TIME 3.4f
#define CLIMB_STEPS 9
#define STEPIN_TIME 1.9f
#define STRAP_TIME 4.6f
#define STRAP_FROM 0.5f      /* the straps go on from here ... */
#define STRAP_FOR 3.5f       /* ... and take this long */
#define SETTLE_TIME 0.8f

static float ease(float t) { t = t < 0 ? 0 : t > 1 ? 1 : t; return t * t * (3 - 2 * t); }

static void world_to_plane(const Aircraft *a, double wx, double wy, double wz, float *o)
{
    double d[3] = {wx - a->x, wy - a->y, wz - a->z};
    for (int i = 0; i < 3; i++) o[i] = (float)(d[0] * a->rot[i * 3] + d[1] * a->rot[i * 3 + 1] + d[2] * a->rot[i * 3 + 2]);
}

/* the way up into this aircraft (model.c knows where its ladder or footholds are) */
static const BoardRoute *board_route(void)
{
    static BoardRoute r;
    static int type = -1;
    if (type != G.ac.type) { model_board_route(G.ac.type, &r); type = G.ac.type; }
    return &r;
}

static void route_point(const BoardRoute *r, float s, float *p)
{
    for (int i = 0; i < 3; i++) p[i] = r->foot[i] + r->up[i] * s;
}

/* where you stand at the bottom of the ladder (plane space, on the ground) */
static void ladder_stand(float *p)
{
    const BoardRoute *r = board_route();
    memcpy(p, r->foot, sizeof r->foot);
    p[0] += r->out[0] * 0.9f;   /* a step back, so you can watch the ladder come down */
}

/* the climb: the A-10's long ladder takes 3.4 s in 9 steps, a shorter one less */
static float climb_time(void) { return fmaxf(2.2f, CLIMB_TIME * board_route()->len / 2.68f); }
static int climb_steps(void) { return (int)fmaxf(5.0f, roundf(CLIMB_STEPS * board_route()->len / 2.68f)); }

/* stepping in, from the top of the climb into the seat: key poses with the time to reach each */
typedef struct { float p[3], yaw, lean, arm[2], leg[2], dur; int walk; } BoardKey;

static int stepin_keys(BoardKey *k)
{
    const BoardRoute *r = board_route();
    float side = r->side, face = -side * PI_F / 2, tilt = asinf(fabsf(r->up[0]));
    PilotPose seat;
    if (G.ac.type == PLANE_A10) model_seated_pose(&seat);
    else {
        float e[3];
        ac_eye(G.ac.type, e);
        model_seated_pose_at(&seat, e);
    }
    int n = 0;
    BoardKey *q = &k[n++];
    memset(q, 0, sizeof *q);
    route_point(r, r->len, q->p);
    q->p[0] += r->out[0] * 0.22f; q->p[2] += r->out[2] * 0.22f;
    q->yaw = face; q->lean = -tilt;
    q->arm[0] = q->arm[1] = 2.75f; q->leg[0] = q->leg[1] = 0.45f;
    /* the F-18: off the ladder onto the LEX, and along it to the cockpit */
    for (int i = 0; i < r->nwalk; i++) {
        BoardKey *b = &k[n - 1];
        q = &k[n++];
        memset(q, 0, sizeof *q);
        memcpy(q->p, r->walk[i], sizeof q->p);
        float dx = q->p[0] - b->p[0], dz = q->p[2] - b->p[2], d = sqrtf(dx * dx + dz * dz);
        q->yaw = i == 0 ? face * 0.6f : atan2f(dx, dz);
        q->lean = i == 0 ? -0.4f : -0.15f;
        q->arm[0] = i == 0 ? 1.4f : 0.25f; q->arm[1] = i == 0 ? 1.1f : 0.25f;
        q->leg[0] = i == 0 ? 1.0f : 0.15f; q->leg[1] = i == 0 ? 0.3f : 0.15f;
        q->dur = (i == 0 ? 0.6f : 0.25f) + d / 1.2f;
        q->walk = i > 0;
    }
    /* a foot on the sill, stand in the seat, sit (the A-10's numbers, moved to each seat) */
    static const float OFF[3][3] = {{0.6f, 1.08f, 0.08f}, {0.1f, 0.8f, 0.11f}, {0, 0, 0}};
    /* the Apache's door is low under its roof: duck through it and crouch over the seat */
    static const float OFF_AH[3][3] = {{0.6f, 0.98f, 0.0f}, {0.22f, 0.34f, 0.06f}, {0, 0, 0}};
    int duck = G.ac.type == PLANE_AH64;
    float yaw[3] = {face, -side * 0.35f, 0}, lean[3] = {-0.35f, -0.1f, 0.08f};
    if (duck) { lean[0] = -0.95f; lean[1] = -0.55f; }
    const float arm[3][2] = {{1.3f, 1.6f}, {0.7f, 0.9f}, {0.75f, 0.75f}};
    const float leg[3][2] = {{0.2f, 1.1f}, {0.1f, 0.3f}, {1.45f, 1.45f}};
    const float dur[3] = {0.35f * STEPIN_TIME, 0.35f * STEPIN_TIME, 0.3f * STEPIN_TIME};
    for (int i = 0; i < 3; i++) {
        q = &k[n++];
        memset(q, 0, sizeof *q);
        const float *o = duck ? OFF_AH[i] : OFF[i];
        q->p[0] = seat.pos[0] + o[0] * -side;
        q->p[1] = seat.pos[1] + o[1];
        q->p[2] = seat.pos[2] + o[2];
        q->yaw = yaw[i]; q->lean = lean[i];
        memcpy(q->arm, arm[i], sizeof q->arm);
        memcpy(q->leg, leg[i], sizeof q->leg);
        q->dur = dur[i];
    }
    return n;
}

void game_board_times(float *climb, float *walk, float *stepin)
{
    BoardKey k[8];
    int n = stepin_keys(k);
    float w = 0, t = 0;
    for (int i = 1; i < n; i++) {
        t += k[i].dur;
        if (i <= board_route()->nwalk) w = t;
    }
    if (climb) *climb = climb_time();
    if (walk) *walk = w;
    if (stepin) *stepin = t;
}

int game_board_has_ladder(void) { return board_route()->lowered; }

float game_strap_t(void)
{
    if (G.mode != M_BOARD || G.board_phase < B_STRAP) return 0;
    if (G.board_phase > B_STRAP) return 1;
    return fminf(1.0f, fmaxf(0.0f, (G.board_t - STRAP_FROM) / STRAP_FOR));
}

void game_start_board(void)
{
    Aircraft *a = &G.ac;
    float stand[3], me[3];
    ladder_stand(stand);
    world_to_plane(a, G.walk_x, G.walk_y, G.walk_z, me);
    float dx = stand[0] - me[0], dz = stand[2] - me[2], d = sqrtf(dx * dx + dz * dz);
    PilotPose *p = &G.pilot;
    memset(p, 0, sizeof *p);
    p->pos[1] = stand[1];
    G.board_t = 0;
    G.look_yaw = 0;   /* the look up or down you had while walking carries on, then eases back */
    G.autostart = 0;
    a->canopy_open = 1;
    const BoardRoute *r = board_route();
    if (d > 0.05f && d < 5.0f && me[0] * r->side > 0.4f) {
        /* walk the last few steps to the ladder */
        G.board_phase = B_APPROACH;
        G.board_len = d / 1.5f + 0.4f;
        G.board_from[0] = me[0]; G.board_from[1] = stand[1]; G.board_from[2] = me[2];
        G.board_from_yaw = wrap_angle(G.walk_yaw - a->heading);
    } else {
        /* too far round the plane: start at the ladder */
        G.board_phase = B_APPROACH;
        G.board_len = 0;
        memcpy(G.board_from, stand, sizeof stand);
        G.board_from_yaw = -r->side * PI_F / 2;
    }
    G.mode = M_BOARD;
}

static void board_finish(void)
{
    Aircraft *a = &G.ac;
    set_ladder(0);
    G.mode = M_FLY;
    G.cam = G.cam_shown = CAM_COCKPIT;
    G.look_yaw = G.look_pitch = 0;
    G.chat_t = 0;
    if (a->eng_state[0] == SYS_RUN || a->eng_state[1] == SYS_RUN) toast(RGB(200, 230, 255), "Strapped in.");
    else toast(RGB(200, 230, 255), "Strapped in and ready to start the engines.");
}

static void board_next(int phase)
{
    G.board_phase = phase;
    G.board_t = 0;
    if (phase == B_LADDER) set_ladder(1);
    /* the crew chief puts the ladder away while you strap in */
    if (phase == B_STRAP) set_ladder(0);
}

static void lerpv(float *o, const float *a, const float *b, float t)
{
    for (int i = 0; i < 3; i++) o[i] = a[i] + (b[i] - a[i]) * t;
}

static void board_update(const Input *in, float dt)
{
    Aircraft *a = &G.ac;
    PilotPose *p = &G.pilot;
    /* circle, START or a tap skips straight to the seat */
    if ((in->pressed & (BTN_CIRCLE | BTN_START)) || in->tapped) { board_finish(); return; }
    /* the right stick looks around; let go and your eyes go back to what you're doing */
    float lx = dead(in->rx, 0.12f), ly = dead(in->ry, 0.12f);
    if (lx != 0) G.look_yaw = fmaxf(-1.3f, fminf(1.3f, G.look_yaw + lx * 1.8f * dt));
    else G.look_yaw -= G.look_yaw * fminf(1.0f, dt * 2.0f);
    if (ly != 0) G.look_pitch = fmaxf(-1.1f, fminf(1.1f, G.look_pitch - ly * 1.8f * dt));
    else G.look_pitch -= G.look_pitch * fminf(1.0f, dt * 2.0f);
    float prev_t = G.board_t;
    G.board_t += dt;
    float t = G.board_t;
    float stand[3];
    const BoardRoute *r = board_route();
    const float *out = r->out;
    ladder_stand(stand);
    float tilt = asinf(fabsf(r->up[0]));
    float face = -r->side * PI_F / 2;   /* facing the plane */
    float s_top = r->len;
    float ctime = climb_time();
    int csteps = climb_steps();
    int up_next = !r->lowered ? B_CLIMB : G.ladder > 0.99f ? B_CLIMB : B_LADDER;
    p->lean = 0;
    p->arm[0] = p->arm[1] = 0;
    p->leg[0] = p->leg[1] = 0;

    switch (G.board_phase) {
    case B_APPROACH: {
        float walk = G.board_len - 0.4f;
        if (G.board_len <= 0) { board_next(up_next); break; }
        float k = walk > 0 ? fminf(1.0f, t / walk) : 1.0f;
        lerpv(p->pos, G.board_from, stand, k);
        float dx = stand[0] - G.board_from[0], dz = stand[2] - G.board_from[2];
        float go = atan2f(dx, dz);
        if (k < 1) {
            /* turn toward the ladder in the first moment, then walk */
            float tk = ease(t / 0.3f);
            p->yaw = G.board_from_yaw + wrap_angle(go - G.board_from_yaw) * tk;
            float sw = sinf(t * 7.0f) * 0.5f;
            p->leg[0] = sw; p->leg[1] = -sw;
            p->arm[0] = -sw * 0.6f; p->arm[1] = sw * 0.6f;
            if ((int)(prev_t * 7.0f / PI_F) != (int)(t * 7.0f / PI_F)) audio_play(SND_FOOTSTEP, 0.5f, 1.0f);
        } else {
            /* face the plane */
            float tk = ease((t - walk) / 0.4f);
            p->yaw = go + wrap_angle(face - go) * tk;
        }
        if (t >= G.board_len) board_next(up_next);
        break;
    }
    case B_LADDER:
        /* press the button on the side of the nose; the door opens and the ladder comes down */
        memcpy(p->pos, stand, sizeof stand);
        p->yaw = face;
        p->arm[1] = 1.7f * ease(t / 0.3f) * (1 - ease((t - 0.7f) / 0.3f));
        if (t > 0.25f && prev_t <= 0.25f) audio_play(SND_CLICK_BUTTON, 0.5f, 0.8f);
        if (G.ladder >= 1 && t > 1.0f) board_next(B_CLIMB);
        break;
    case B_CLIMB: {
        float k = fminf(1.0f, t / ctime);
        float ph = k * csteps * PI_F;
        /* up one rung at a time: quick lift, short pause */
        float stepk = k * csteps, whole = floorf(stepk), part = stepk - whole;
        float s = (whole + ease(part * 1.4f)) / csteps * s_top;
        float off = 0.9f + (0.3f - 0.9f) * ease(k * 7);   /* step in close to the ladder */
        float base[3];
        route_point(r, s, base);
        for (int i = 0; i < 3; i++) p->pos[i] = base[i] + out[i] * off;
        p->pos[1] = base[1];
        p->yaw = face;
        p->lean = -tilt;
        float sw = sinf(ph);
        p->arm[0] = 2.75f + 0.3f * sw; p->arm[1] = 2.75f - 0.3f * sw;
        p->leg[0] = 0.45f + 0.45f * sw; p->leg[1] = 0.45f - 0.45f * sw;
        if ((int)(prev_t / ctime * csteps) != (int)(t / ctime * csteps) && k < 1)
            audio_play(SND_FOOTSTEP, 0.6f, r->lowered ? 1.45f : 1.15f);   /* boots on the metal rungs */
        if (t >= ctime) board_next(B_STEPIN);
        break;
    }
    case B_STEPIN: {
        /* over the side and into the seat: from the top of the climb (along the F-18's LEX),
         * a foot on the sill, stand in the seat, sit */
        BoardKey k[8];
        int n = stepin_keys(k), i = 0;
        float t0 = 0;
        while (i < n - 2 && t >= t0 + k[i + 1].dur) { t0 += k[i + 1].dur; i++; }
        float u = ease((t - t0) / k[i + 1].dur);
        const BoardKey *a0 = &k[i], *a1 = &k[i + 1];
        lerpv(p->pos, a0->p, a1->p, u);
        p->yaw = a0->yaw + wrap_angle(a1->yaw - a0->yaw) * u;
        p->lean = a0->lean + (a1->lean - a0->lean) * u;
        for (int j = 0; j < 2; j++) {
            p->arm[j] = a0->arm[j] + (a1->arm[j] - a0->arm[j]) * u;
            p->leg[j] = a0->leg[j] + (a1->leg[j] - a0->leg[j]) * u;
        }
        if (a1->walk) {
            /* steps along the LEX */
            float sw = sinf((t - t0) * 7.0f) * 0.45f;
            p->leg[0] += sw; p->leg[1] -= sw;
            p->arm[0] -= sw * 0.5f; p->arm[1] += sw * 0.5f;
        }
        float total = t0;
        for (int j = i + 1; j < n; j++) total += k[j].dur;
        /* a step lands at the end of each part */
        float tend = t0 + k[i + 1].dur;
        if (prev_t < tend - 0.1f && t >= tend - 0.1f) audio_play(SND_FOOTSTEP, 0.45f, i + 1 == n - 1 ? 0.8f : 1.2f);
        if (t >= total) board_next(B_STRAP);
        break;
    }
    case B_STRAP: {
        /* each strap clicks into the buckle; then a last pull to tighten them */
        float s0 = (prev_t - STRAP_FROM) / STRAP_FOR, s1 = (t - STRAP_FROM) / STRAP_FOR;
        for (int i = 0; i < 4; i++) {
            float at = (i + 0.8f) / 4;
            if (s0 < at && s1 >= at) audio_play(SND_CLICK_BUTTON, 0.65f, 0.7f);
        }
        if (s0 < 1.03f && s1 >= 1.03f) audio_play(SND_CLICK, 0.6f, 0.6f);
        if (t >= STRAP_TIME) board_next(B_SETTLE);
        break;
    }
    case B_SETTLE:
        if (t >= SETTLE_TIME) { board_finish(); return; }
        break;
    }
    /* keep the "you are here" point on the pilot, for sounds, weather and the map */
    double wx, wy, wz;
    ac_to_world(a, p->pos[0], p->pos[1], p->pos[2], &wx, &wy, &wz);
    G.walk_x = wx; G.walk_z = wz; G.walk_y = wy;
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
        if (b == HB_HUB || b == HB_TIME || b == HB_MAP || b == HB_MENU || b == HB_NVG ||
            b == HB_B1_CP || b == HB_B1_FIND || b == HB_B1_MARK) { hud_button(b); return; }
        if (b == HB_WALK) { game_back_to_cockpit(); return; }
    }
    int b1 = G.ac.type == PLANE_B1B;
    if (b1) view_cockpit_input(in, dt);   /* touching the B-1B's switches works while walking too */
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
    float front = s->cabin_front - 0.4f, back = s->cabin_back + 0.6f;
    if (b1) { hw = B1B_CAB_HALF_W - 0.38f; front = B1B_CAB_FRONT - 0.12f; back = B1B_CAB_BACK + 0.25f; }
    if (G.cab_x > hw) G.cab_x = hw;
    if (G.cab_x < -hw) G.cab_x = -hw;
    if (G.cab_z > front) G.cab_z = front;
    if (G.cab_z < back) G.cab_z = back;
    if (b1 && G.cab_z > 15.45f) {
        /* in the cockpit part: keep to the aisle between the pilot's and co-pilot's seats */
        if (G.cab_x > 0.17f) G.cab_x = 0.17f;
        if (G.cab_x < -0.17f) G.cab_x = -0.17f;
    }
    if (fwd != 0 || side != 0) G.walk_phase += dt * 6;
    else G.walk_phase = 0;
    G.walk_target = WT_NONE;
    G.walk_prompt[0] = 0;
    if (G.cab_z > (b1 ? 15.9f : s->cabin_front - 1.3f)) {
        G.walk_target = WT_PLANE;
        snprintf(G.walk_prompt, sizeof G.walk_prompt, "X: Back to the cockpit");
    } else if (!b1 && G.job.active && G.job.kind == JOB_PAX) {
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
    world_set_map(G.set.map);   /* the title flies over the map that's chosen */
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
/* how much higher a sound is when its source comes toward you at this speed (m/s, negative going
 * away): the speed of sound over the speed the sound waves close on you */
float sound_doppler(float toward)
{
    const float c = 343.0f;
    if (toward > c * 0.7f) toward = c * 0.7f;
    return c / (c - toward);
}

/* Settings > Gun volume, 0..1 (the sound effects volume still applies on top) */
float gun_volume(void) { return G.set.gun_vol / 10.0f; }

static void sounds_update(float dt)
{
    static int prev_ap, prev_gear, prev_type = -1, prev_mode = -1, prev_eng[2];
    static float prev_spdbrk, prev_skid; static int prev_sb_dir;
    static float prev_gear_pos = 1; static int prev_gear_moving, prev_talk;
    static float prev_flash, run, thr;
    static int prev_step, prev_stall, prev_low_fuel, voice_q = -1;
    static unsigned prev_cau;
    static float voice_t, stall_t, pull_t;
    Aircraft *a = &G.ac;
    const PlaneSpec *s = &PLANES[a->type];
    float want[SND_NUM_LOOPS], pitch[SND_NUM_LOOPS], tone[SND_NUM_LOOPS];
    for (int i = 0; i < SND_NUM_LOOPS; i++) { want[i] = 0; pitch[i] = 1; tone[i] = 1; }

    audio_volumes(G.set.sound_vol / 10.0f, G.set.music_vol / 10.0f);
    int title = ui_in_title_menus();
    audio_music(title);
    int m = G.mode;
    int world = m == M_FLY || m == M_CABIN || m == M_WALK || m == M_CRASH || m == M_BOARD || m == M_DRIVE || m == M_EJECT;
    int on_foot = m == M_WALK || m == M_DRIVE || (m == M_BOARD && G.board_phase < B_STRAP);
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

        double x = on_foot ? G.walk_x : a->x, z = on_foot ? G.walk_z : a->z;
        float rain = env_rain(&G.env, x, z);
        float w = a->on_ground ? 0 : fminf(1.0f, fmaxf(0.0f, (a->ias - 15.0f) / 110.0f));
        float gust = sqrtf(a->gust[0] * a->gust[0] + a->gust[1] * a->gust[1] + a->gust[2] * a->gust[2]);
        Airport ap;
        int at_airport = airport_at(x, z, &ap);
        int outside = m == M_FLY && G.cam_shown != CAM_COCKPIT;

        if (on_foot) {
            float d = (float)world_dist(G.walk_x, G.walk_z, a->x, a->z);
            want[SND_ENGINE_EXT] = ev / (1.0f + d / 25.0f);
            float wx, wz;
            env_wind(&G.env, x, z, G.walk_y + 2, 2, &wx, &wz);
            want[SND_WIND] = fminf(0.3f, 0.06f + sqrtf(wx * wx + wz * wz) * 0.02f);
            pitch[SND_WIND] = 0.8f;
            want[SND_RAIN] = rain * 0.7f;
            if (at_airport) want[SND_AIRFIELD] = 0.45f;
            if (m == M_DRIVE) {
                /* the pickup's diesel revs with speed; the wind and the airfield are softer inside */
                float rev = fminf(1.0f, fabsf(G.car_speed) / 24.0f);
                want[SND_CAR] = 0.45f + 0.35f * rev;
                pitch[SND_CAR] = 1.0f + 1.5f * rev + 0.2f * fabsf(G.car_steer);
                want[SND_WIND] *= 0.6f + rev;
                want[SND_AIRFIELD] *= 0.6f;
            }
        } else if (m == M_CABIN) {
            want[eng] = ev * 0.5f;
            want[SND_WIND] = w * 0.15f;
            pitch[SND_WIND] = 0.8f + 0.3f * w;
            want[SND_RAIN] = rain * 0.25f;
            want[SND_CABIN] = 0.5f;
        } else {
            if (outside) want[SND_ENGINE_EXT] = ev * 0.8f;
            else {
                /* in the cockpit the closed canopy muffles the engines behind you: quieter and duller,
                 * blending as the canopy moves, so with it open they sound as they always have */
                float shut = 1.0f - fminf(1.0f, fmaxf(0.0f, a->canopy));
                want[eng] = ev * (1.0f - 0.4f * shut);
                tone[eng] = 1.0f - 0.75f * shut;
            }
            /* fast air: a hiss that grows with speed, the buffet and an open canopy */
            {
                float r = fminf(1.0f, fmaxf(0.0f, (a->ias - 105.0f) / 110.0f));
                want[SND_RUSH] = r * r * (outside ? 0.55f : 0.3f) + a->buffet * w * 0.18f + a->canopy * w * 0.4f;
                pitch[SND_RUSH] = 0.85f + 0.3f * r;
                /* the Hornet's afterburners: a deep tearing roar on top of the engines */
                if (ac_ab_lit(a)) {
                    float ab = fminf(1.0f, (a->throttle - AB_DETENT) / (1 - AB_DETENT) * 0.6f + 0.4f);
                    float rv = ab * (outside ? 0.6f : 0.32f);
                    if (rv > want[SND_RUSH]) { want[SND_RUSH] = rv; pitch[SND_RUSH] = 0.5f + 0.12f * ab; }
                    want[eng] *= 1.15f;
                    if (outside) want[SND_ENGINE_EXT] *= 1.2f;
                }
                /* the wheels hanging out roar in the airflow */
                if (s->retract) {
                    want[SND_GEAR_AIR] = a->gear * w * (outside ? 0.45f : 0.3f);
                    pitch[SND_GEAR_AIR] = 0.8f + 0.35f * w;
                }
            }
            want[SND_WIND] = w * (outside ? 0.65f : 0.5f) + fminf(0.15f, gust * 0.03f) * w;
            pitch[SND_WIND] = 0.8f + 0.4f * w;
            want[SND_RAIN] = rain * 0.55f;
            if (a->on_ground && at_airport && a->ias < 30) want[SND_AIRFIELD] = 0.3f;
            /* the wheel brakes: a low rumbling squeal from the main wheels while they slow the jet */
            if (a->on_ground && !a->crashed && a->brake_p > 0.1f && a->gs > 2) {
                float bv = a->brake_p * fminf(a->gs / 30.0f, 1);
                want[SND_SCRAPE] = fmaxf(want[SND_SCRAPE], bv * (outside ? 0.28f : 0.2f));
                pitch[SND_SCRAPE] = 1.5f + 0.4f * fminf(a->gs / 40.0f, 1);
            }
            /* the stall warning tone starts in the buffet, a little before the stall itself */
            if (!a->on_ground && !a->crashed && (a->stall || a->buffet > 0.3f)) want[SND_STALL] = a->stall ? 0.55f : 0.35f;
        }
        /* the Apache: the rotor's slap, the turbines and the gearbox instead of jet engines. The blade
         * rate and the whine follow the rotor's speed; pulling more collective (more torque) makes the
         * blades bite harder and louder. Outside, the rescue helicopter's deeper thump carries further. */
        if (a->type == PLANE_AH64 && (m == M_FLY || on_foot) && !a->crashed) {
            float nr = heli_nr(), tq = fminf(1.2f, heli_torque());
            float rv = fminf(1.0f, nr * 1.1f) * (0.55f + 0.4f * tq);
            want[SND_ENGINE] = 0;
            want[SND_ENGINE_EXT] *= 0.25f;            /* only a little turbine whine from outside */
            float d = on_foot ? 1.0f / (1.0f + (float)world_dist(G.walk_x, G.walk_z, a->x, a->z) / 30.0f) : 1.0f;
            if (on_foot || outside) {
                float o = rv * (on_foot ? 0.9f : 0.75f) * d;
                if (o > want[SND_ROTOR]) { want[SND_ROTOR] = o; pitch[SND_ROTOR] = 0.75f + 0.25f * nr * 1.8f; }
                want[SND_AH_ROTOR] = rv * 0.35f * d;
            } else {
                float shut = 1.0f - fminf(1.0f, fmaxf(0.0f, a->canopy));
                want[SND_AH_ROTOR] = rv * (1.0f - 0.25f * shut);
                tone[SND_AH_ROTOR] = 1.0f - 0.45f * shut;
            }
            pitch[SND_AH_ROTOR] = 0.35f + 0.65f * nr;
        }
        if (m == M_CRASH || m == M_EJECT || eject_active()) { want[SND_WIND] = 0; want[SND_STALL] = 0; want[SND_RUSH] = 0; want[SND_GEAR_AIR] = 0; }
        if (world) { eject_sounds(want, pitch); migs_sounds(want, pitch); crew_sounds(want, pitch); tanker_sounds(want, pitch); traffic_sounds(want, pitch); flyers_sounds(want, pitch); }

        /* the radio: a quiet hiss while a message is being spoken, then the squelch closes.
         * A message takes about a second for every 16 letters. */
        {
            int talk = world && m != M_CRASH && campaign_talking();
            if (talk) {
                /* the radio's volume knob and power switch (right console) */
                float rk = G.ac.type == PLANE_A10 ? panels_radio_volume() / 0.9375f : 1.0f;
                want[SND_RADIO] = 0.25f * rk; pitch[SND_RADIO] = 1.0f;
                /* the speaker's voice under the words: made-up radio chatter, not real speech */
                if (G.set.voices && !campaign_radio_spoken(0)) {
                    float vp;
                    int v = campaign_voice(CAMP.radio[0].who, &vp);
                    want[v] = fminf(1, 0.7f * rk); pitch[v] = vp;
                }
            }
            if (prev_talk && !talk && world) audio_play(SND_RADIO_OFF, 0.5f, 1.0f);
            prev_talk = talk;
        }
        /* the APU: a small turbine whine that rises as it spins up */
        if (a->apu_rpm > 0.02f && !a->crashed) {
            float d = on_foot ? 1.0f / (1.0f + (float)world_dist(G.walk_x, G.walk_z, a->x, a->z) / 25.0f) : 1.0f;
            want[SND_APU] = a->apu_rpm * 0.35f * d;
            pitch[SND_APU] = 0.45f + 0.55f * a->apu_rpm;
            /* in the cockpit the closed canopy muffles the APU the same way as the engines */
            if (m == M_FLY && G.cam_shown == CAM_COCKPIT) {
                float shut = 1.0f - fminf(1.0f, fmaxf(0.0f, a->canopy));
                want[SND_APU] *= 1.0f - 0.4f * shut;
                tone[SND_APU] = 1.0f - 0.75f * shut;
            }
        }

        /* thunder when lightning flashes */
        if (G.env.flash > prev_flash + 0.3f && world) {
            float storm = env_storm(&G.env, x, z);
            audio_play(SND_THUNDER, (0.5f + 0.5f * storm) * (m == M_CABIN ? 0.6f : 1.0f), 0.85f + 0.25f * (hash32((uint32_t)(G.time_real * 100)) % 100) / 100.0f);
        }

        /* gear motor and autopilot chime, but not when a plane is first set up */
        if (prev_type == a->type && prev_mode != M_TITLE && !a->crashed) {
            if (a->gear_down != prev_gear && s->retract) audio_play(SND_GEAR, 0.6f, 1.0f);
            /* the tyres chirp when they start to slide sideways */
            if (a->on_ground && !a->crashed && a->skid > 0.5f && prev_skid <= 0.5f && m == M_FLY) audio_play(SND_TOUCHDOWN, 0.35f, 1.25f);
            prev_skid = a->on_ground ? a->skid : 0;
            /* the speed brakes: a hydraulic whoosh as they start to open or close */
            {
                int sb_dir = a->spd_brake > prev_spdbrk + 1e-4f ? 1 : a->spd_brake < prev_spdbrk - 1e-4f ? -1 : 0;
                if (sb_dir && sb_dir != prev_sb_dir && m == M_FLY) audio_play(SND_SPD_BRAKE, 0.5f, sb_dir > 0 ? 1.0f : 0.92f);
                prev_sb_dir = sb_dir;
            }
            /* the gear: the hydraulic pump whines while the legs move, then they lock with a clunk */
            if (s->retract) {
                float gd = on_foot ? 1.0f / (1.0f + (float)world_dist(G.walk_x, G.walk_z, a->x, a->z) / 20.0f) : 1.0f;
                float dg = fabsf(a->gear - prev_gear_pos);
                int moving = dg > 1e-5f && dg < dt * 0.5f + 1e-4f;   /* a jump (a new plane set up) isn't the gear moving */
                if (moving) { want[SND_HYDRAULIC] = (m == M_FLY && G.cam_shown != CAM_COCKPIT ? 0.2f : 0.3f) * gd; pitch[SND_HYDRAULIC] = 1.0f; }
                if (!moving && prev_gear_moving && (a->gear < 0.001f || a->gear > 0.999f))
                    audio_play(SND_GEAR_LOCK, 0.7f * gd, a->gear > 0.5f ? 1.0f : 0.9f);
                prev_gear_moving = moving;
            }
            if (prev_ap && !a->ap_on) audio_play(SND_AP_OFF, 0.6f, 1.0f);
            /* engine starter and shutdown, heard less from outside */
            float ed = on_foot ? 1.0f / (1.0f + (float)world_dist(G.walk_x, G.walk_z, a->x, a->z) / 25.0f) : 1.0f;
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
                int beeped = 0;
                if (eng_out) { audio_play(SND_CAUTION, 0.5f, 1.0f); voice_q = SND_V_ENGINE_OUT; voice_t = 0.6f; beeped = 1; }
                else if (G.low_fuel_warned && !prev_low_fuel) { audio_play(SND_CAUTION, 0.5f, 1.0f); voice_q = SND_V_LOW_FUEL; voice_t = 0.6f; beeped = 1; }
                /* a new caution light in the air lights the master caution (the ones that only say
                 * how a switch is set do not) */
                {
                    unsigned cau = cockpit_cautions(a);
                    unsigned quiet = (1u << CAU_APU) | (1u << CAU_PARK) | (1u << CAU_CANOPY) | (1u << CAU_SPD_BRK);
                    if ((cau & ~prev_cau & ~quiet) && !a->on_ground && !G.master_caution) {
                        G.master_caution = 1;
                        if (!beeped) audio_play(SND_CAUTION, 0.5f, 1.0f);
                    }
                    prev_cau = cau;
                }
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
        /* the gun: a loud deep buzz while it fires. Its sound is as loud as it can be without
           crackling, so the other loops (engines, wind, air rush) drop to under a third meanwhile
           (about 10 dB down): the BRRRT stands out about 8 dB more than it first did */
        /* the closed canopy also muffles the world outside: the airfield and other aircraft get quieter
         * and duller, the wind and the air rush duller */
        if (m == M_FLY && G.cam_shown == CAM_COCKPIT) {
            float shut = 1.0f - fminf(1.0f, fmaxf(0.0f, a->canopy));
            static const int OUTSIDE[] = {SND_AIRFIELD, SND_WIND, SND_RUSH, SND_GEAR_AIR, SND_ROTOR, SND_MIG};
            for (int k = 0; k < 6; k++) {
                int i = OUTSIDE[k];
                if (k < 1 || k > 3) want[i] *= 1.0f - 0.45f * shut;   /* the air's own sounds keep their level */
                if (tone[i] > 1.0f - 0.6f * shut) tone[i] = 1.0f - 0.6f * shut;
            }
        }
        if (weapons_firing() && weapons_gun_spin() > 0.9f && m == M_FLY && G.set.gun_vol > 0) {
            /* the gun drowns out everything else: the engines, wind and cabin drop to a fifth while it
             * fires. Its sound is already loud, so more than about 1.2 would only squash it in the limiter. */
            if (a->type == PLANE_AH64) {
                /* the Apache's chain gun is slower and lets the rotor through between its rounds */
                for (int i = 0; i < SND_NUM_LOOPS; i++) if (i != SND_CHAINGUN && i != SND_STALL) want[i] *= 0.5f;
                want[SND_CHAINGUN] = (view_in_cockpit() ? 1.0f : 1.15f) * gun_volume();
                pitch[SND_CHAINGUN] = 1.0f;
            } else {
            for (int i = 0; i < SND_NUM_LOOPS; i++) if (i != SND_GUN && i != SND_STALL) want[i] *= 0.2f;
            want[SND_GUN] = (view_in_cockpit() ? 1.1f : 1.2f) * gun_volume();
            pitch[SND_GUN] = 1.0f;
            }
        }
        /* standing still by the jet's path (the flyby and tower cameras): its sounds rise in pitch as
         * it comes and drop as it goes past (the Doppler effect), get quieter with distance and lose
         * their top far away, as the air soaks up the high notes */
        if (m == M_FLY && (G.cam_shown == CAM_FLYBY || G.cam_shown == CAM_TOWER)) {
            float d[3] = {(float)(G.view.x - a->x), (float)(G.view.y - a->y), (float)(G.view.z - a->z)};
            float dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            float toward = dist > 1 ? (a->vel[0] * d[0] + a->vel[1] * d[1] + a->vel[2] * d[2]) / dist : 0;
            float dop = fminf(1.9f, fmaxf(0.6f, sound_doppler(toward)));
            float near = fminf(1.0f, 80.0f / (dist + 40.0f));
            float far_tone = fminf(1.0f, fmaxf(0.35f, 1.0f - dist / 3000.0f));
            /* the camera stands in still air: only a breeze, not the jet's own wind */
            want[SND_WIND] = fminf(want[SND_WIND], 0.05f);
            pitch[SND_WIND] = 0.8f;
            static const int JET[] = {SND_ENGINE_EXT, SND_GUN, SND_RUSH, SND_GEAR_AIR, SND_AH_ROTOR, SND_CHAINGUN};
            for (int k = 0; k < 6; k++) {
                int i = JET[k];
                pitch[i] *= dop;
                want[i] *= near;
                if (tone[i] > far_tone) tone[i] = far_tone;
            }
        }
    } else {
        run = 0; thr = 0;
    }

    for (int i = 0; i < SND_NUM_LOOPS; i++) { audio_loop(i, want[i] * muffle, pitch[i]); audio_loop_tone(i, tone[i]); }
    prev_flash = G.env.flash;
    prev_ap = a->ap_on;
    prev_stall = a->stall;
    prev_low_fuel = G.low_fuel_warned;
    if (m != M_FLY || a->crashed) prev_cau = cockpit_cautions(a);
    prev_gear = a->gear_down;
    prev_gear_pos = a->gear;
    prev_spdbrk = a->spd_brake;
    prev_eng[0] = a->eng_state[0];
    prev_eng[1] = a->eng_state[1];
    prev_type = a->type;
    prev_mode = title ? M_TITLE : m;
}

/* ------------------------------------------------------------------ main */

void game_init(void)
{
    memset(&G, 0, sizeof G);
    testlog_init();
    settings_load();
    bx_init();
    career_load();
    audio_init();
    campaign_radio_settle();
    SaveData d;
    G.has_save = read_save(&d) != 0;
    G.mode = M_TITLE;
    G.title_cursor = 0;
    G.map_zoom = 1;
    G.map_page = 0;
    title_demo_setup();
}

int game_save_map(void)
{
    SaveData d;
    return read_save(&d) ? d.map : -1;
}

void game_title_map(int map)
{
    G.set.map = (map % WORLD_MAPS + WORLD_MAPS) % WORLD_MAPS;
    settings_save();
    title_demo_setup();
}

void game_enter_title(void)
{
    if (G.mode != M_TITLE) game_save();
    G.practice = PR_NONE;
    carrier_reset();
    training_stop();
    radio_reset();
    crew_reset();
    traffic_reset();
    flyers_reset();
    tanker_reset();
    G.mode = M_TITLE;
    G.title_cursor = 0;
    SaveData d;
    G.has_save = read_save(&d) != 0;
    title_demo_setup();
}

/* the B-1B's copilot, each frame in flight: follow the job waypoint, then keep the autopilot
 * flying safely. If he lets go (touched down or crashed), stop time speed-up too. */
static void copilot_update(float dt)
{
    Aircraft *a = &G.ac;
    if (a->type != PLANE_B1B || !b1b_copilot_flying()) return;
    if (a->ap_mode == AP_NAV && a->ap_nav_valid && world_dist(a->x, a->z, a->ap_nav_x, a->ap_nav_z) < 1500.0) {
        a->ap_mode = AP_HDG;
        a->ap_hdg = a->heading;
        toast(RGB(200, 230, 255), "Copilot: at the waypoint, holding heading.");
    }
    b1b_copilot_update(a, dt);
    if (!b1b_copilot_flying()) { G.tc_idx = 0; ac_ap_engage(a, 0); }
}

void game_frame(const Input *in, float dt)
{
    double work_start = plat_seconds();
    float frame_ms = dt * 1000.0f;   /* before the cap: the test log wants the real time */
    if (dt > 0.1f) dt = 0.1f;
    G.time_real += dt;
    G.fps_acc += dt;
    G.fps_frames++;
    if (G.fps_acc >= 0.5f) {
        G.fps = G.fps_frames / G.fps_acc;
        G.work_ms = G.work_acc * 1000.0f / G.fps_frames;
        G.d3_ms = G.d3_acc * 1000.0f / G.fps_frames;
        G.fps_acc = 0; G.fps_frames = 0; G.work_acc = 0; G.d3_acc = 0;
    }
    /* messages are hidden in the pause menu, settings and controls, so their time stops there too */
    if (G.mode != M_PAUSE && G.mode != M_SETTINGS && G.mode != M_HELP)
        for (int i = 0; i < MAX_TOASTS; i++) if (G.toast[i].t > 0) G.toast[i].t -= dt;
    if (G.tc_msg_t > 0) G.tc_msg_t -= dt;
    if (G.cam_msg_t > 0) G.cam_msg_t -= dt;
    if (G.day_card_t > 0 && G.mode != M_PAUSE) G.day_card_t -= dt;
    G.env.mode = G.mode == M_TITLE ? WX_DYNAMIC : campaign_weather(G.set.weather);   /* a sortie flies in its own weather */
    /* while you fly, walk or drive, the buttons do the jobs set in Settings > Buttons; menus keep the usual ones */
    Input pin = input_remap(in);

    switch (G.mode) {
    case M_TITLE:
        title_update(dt);
        ui_input(in);
        break;
    case M_FLY:
        fly_input(&pin, dt);
        autostart_update(dt);
        if (G.mode == M_FLY || G.mode == M_CABIN) {
            copilot_update(dt);
            sim_run(dt);
            flight_events();
        }
        break;
    case M_CABIN:
        cabin_update(&pin, dt);
        if (G.mode == M_CABIN || G.mode == M_FLY) {
            copilot_update(dt);
            sim_run(dt);
            flight_events();
        }
        break;
    case M_WALK:
        walk_update(&pin, dt);
        break;
    case M_DRIVE:
        drive_update(&pin, dt);
        break;
    case M_BOARD:
        board_update(in, dt);
        break;
    case M_EJECT:
        break;   /* eject_update below moves you */
    case M_REPLAY:
        replay_update(in, dt);
        break;
    default:
        ui_input(in);
        /* a menu opened in flight pauses the game */
        break;
    }
    {
        int m = G.mode;
        if (m == M_FLY || m == M_CABIN || m == M_WALK || m == M_BOARD || m == M_CRASH || m == M_DRIVE || m == M_EJECT)
            eject_update(m == M_EJECT ? &pin : NULL, dt);
        m = G.mode;
        if (m == M_FLY || m == M_CABIN || m == M_WALK || m == M_BOARD || m == M_CRASH || m == M_DRIVE || m == M_EJECT) {
            gunner_update(dt * game_tc());
            weapons_update(dt * game_tc());
            campaign_update(dt * game_tc());
            training_update(dt * game_tc());
            radio_update(dt);
            tower_update(dt * game_tc());
            crew_update(dt);
            traffic_update(dt);
            flyers_update(dt);
            tanker_update(dt * game_tc());
            replay_tick(dt * game_tc());   /* the sortie, written down for the replay */
        }
        /* back at base after a sortie (or given a new jet after losing one): the debrief */
        if (m == M_FLY && !G.ac.crashed && (campaign_want_debrief() || CAMP.state == CS_FAILED)) {
            campaign_debrief_begin();
            for (int i = 0; i < MAX_TOASTS; i++) G.toast[i].t = 0;   /* the debrief says it all */
            G.mode = M_DEBRIEF;
            audio_play(SND_CLICK_BUTTON, 0.6f, 1.0f);
        }
    }
    ladder_update(dt);
    view_update(in, dt);
    sounds_update(dt);

    if (plat_want_picture()) game_draw();
    /* time spent on this frame before showing it: under 16.7 ms leaves room for 60 fps */
    float work = (float)(plat_seconds() - work_start);
    G.work_acc += work;
    testlog_frame(frame_ms, work * 1000.0f);
    gfx_end();
}

/* draws one picture of the game as it is now (the speed test calls it on its own) */
void game_draw(void)
{
    double t0 = plat_seconds();
    if (ui_wants_map()) ui_map_image();
    else view_draw();
    double t1 = plat_seconds();
    G.d3_acc += (float)(t1 - t0);
    ui_hud();
    ui_draw_mode();
    testlog_part((float)((t1 - t0) * 1000.0), (float)((plat_seconds() - t1) * 1000.0));
}
