/* war.c - the campaign's friendly airbases, capturable enemy airfields, tank factories and
 * supply lines (see war.h). All positions are stored relative to the main base and the front
 * when a war starts; from then on they stay put like towns do. */
#include <math.h>
#include <string.h>
#include <stdio.h>
#include "war.h"
#include "campaign.h"
#include "game.h"
#include "fob.h"

#define WAR_MAGIC 0x57415231u
#define WAR_VERSION 1
#define WAR_AP_LEN 1800.0
#define WAR_AP_W 40.0f

static WarField F[WAR_FIELDS];
static WarFactory FAC[WAR_FACTORIES];
static WarRoute R[WAR_ROUTES];
static char g_event[96];

static double gbx, gbz;

static void wpath(double along_km, double across_km, double *x, double *z)
{
    float s = sinf(CAMP.axis), c = cosf(CAMP.axis);
    *x = gbx + s * along_km * 1000 + c * across_km * 1000;
    *z = gbz + c * along_km * 1000 - s * across_km * 1000;
}

static float wacross(double x, double z)
{
    float s = sinf(CAMP.axis), c = cosf(CAMP.axis);
    return (float)((c * (x - gbx) - s * (z - gbz)) / 1000.0);
}

static int cell_used(int32_t cx, int32_t cz)
{
    if (cx == 0 && cz == 0) return 1;
    for (int i = 0; i < WAR_FIELDS; i++)
        if (F[i].active && ((int32_t)(F[i].cell >> 32)) == cx && ((int32_t)(uint32_t)F[i].cell) == cz) return 1;
    Airport f;
    if (fob_on() && fob_get(&f) && f.cx == cx && f.cz == cz) return 1;
    return 0;
}

static int dry_at(double x, double z)
{
    if (world_is_water(x, z)) return 0;
    return world_height_raw(x, z) > 8;
}

/* find a dry, free cell for an airport near (cx, cz) */
static int find_airport_site(double cx, double cz, float dir, double *ox, double *oz, float *hdg)
{
    float s = sinf(dir), c = cosf(dir);
    for (int j = -4; j <= 4; j++)
        for (int i = -2; i <= 2; i++)
            for (int k = 0; k < 2; k++) {
                double px = cx + s * i * 5000 + c * j * 7000, pz = cz + c * i * 5000 - s * j * 7000;
                float h = dir + k * 1.5708f;
                int32_t qx, qz;
                world_cell_of(px, pz, &qx, &qz);
                if (cell_used(qx, qz)) continue;
                double sn = sinf(h), cs = cosf(h);
                if (!dry_at(px, pz)) continue;
                if (!dry_at(px + sn * 900, pz + cs * 900)) continue;
                if (!dry_at(px - sn * 900, pz - cs * 900)) continue;
                if (!dry_at(px + cs * 120, pz - sn * 120)) continue;
                if (!dry_at(px - cs * 120, pz + sn * 120)) continue;
                if (F[0].active && world_dist(px, pz, F[0].x, F[0].z) < 29000) continue;   /* keep clear of the main base */
                int far = 1;
                for (int f = 0; f < WAR_FIELDS && far; f++)
                    if (F[f].active && world_dist(px, pz, F[f].x, F[f].z) < 10000) far = 0;
                Airport fb;
                if (fob_on() && fob_get(&fb) && world_dist(px, pz, fb.x, fb.z) < 7000) far = 0;
                if (!far) continue;
                *ox = px; *oz = pz; *hdg = h;
                return 1;
            }
    return 0;
}

static void add_field(int idx, const char *name, const char *code, double x, double z, float hdg, int enemy)
{
    WarField *w = &F[idx];
    memset(w, 0, sizeof *w);
    w->active = 1;
    w->enemy = enemy;
    w->x = x; w->z = z; w->hdg = hdg;
    w->damage = 0;
    snprintf(w->name, sizeof w->name, "%s", name);
    snprintf(w->code, sizeof w->code, "%s", code);
    int32_t cx, cz;
    world_cell_of(x, z, &cx, &cz);
    w->cell = world_cell_id(cx, cz);
    Airport a;
    memset(&a, 0, sizeof a);
    a.x = x; a.z = z; a.hdg = hdg;
    a.size = AP_REGIONAL;
    a.len = WAR_AP_LEN;
    a.width = WAR_AP_W;
    snprintf(a.name, sizeof a.name, "%s", name);
    snprintf(a.code, sizeof a.code, "%s", code);
    world_add_extra_airport(&a);
    Airport got;
    if (airport_by_id(w->cell, &got)) { w->x = got.x; w->z = got.z; w->cell = got.cell; }
}

/* find a dry spot for a factory */
static int find_fac_site(double cx, double cz, double *ox, double *oz)
{
    float s = sinf(CAMP.axis), c = cosf(CAMP.axis);
    for (int j = -3; j <= 3; j++)
        for (int i = -2; i <= 2; i++) {
            double px = cx + s * i * 3500 + c * j * 4500, pz = cz + c * i * 3500 - s * j * 4500;
            if (!dry_at(px, pz)) continue;
            if (!dry_at(px + 220, pz) || !dry_at(px - 220, pz) || !dry_at(px, pz + 220) || !dry_at(px, pz - 220)) continue;
            int far = 1;
            for (int f = 0; f < WAR_FIELDS && far; f++)
                if (F[f].active && world_dist(px, pz, F[f].x, F[f].z) < 3500) far = 0;
            for (int f = 0; f < WAR_FACTORIES && far; f++)
                if (FAC[f].active && world_dist(px, pz, FAC[f].x, FAC[f].z) < 6000) far = 0;
            if (!far) continue;
            *ox = px; *oz = pz;
            return 1;
        }
    return 0;
}

static void add_route(int idx, int fac, int to_field, int carries, const WarRoute *src)
{
    WarRoute *r = &R[idx];
    *r = *src;
    r->active = 1;
    r->from_fac = fac;
    r->to_field = to_field;
    r->from_field = -1;
    r->to_front = to_field < 0;
    r->carries = carries;
    r->cut_days = 0;
    r->cut_kind = 0;
    double fx = FAC[fac].x, fz = FAC[fac].z, tx, tz;
    if (to_field >= 0) { tx = F[to_field].x; tz = F[to_field].z; }
    else {
        float ac = wacross(fx, fz);
        double along = campaign_front_at(ac);
        if (along < 4) along = 4;
        wpath(along, ac, &tx, &tz);
        if (world_is_water(tx, tz)) wpath(along - 4, ac, &tx, &tz);
    }
    r->fx = fx; r->fz = fz; r->tx = tx; r->tz = tz;
    r->x = (fx + tx) * 0.5; r->z = (fz + tz) * 0.5;
    if (world_is_water(r->x, r->z)) { r->x = fx + (tx - fx) * 0.35; r->z = fz + (tz - fz) * 0.35; }
    r->road = world_bearing(fx, fz, tx, tz);
}

void war_new(void)
{
    memset(F, 0, sizeof F);
    memset(FAC, 0, sizeof FAC);
    memset(R, 0, sizeof R);
    g_event[0] = 0;
    world_clear_extra_airports();
    Airport main;
    if (!world_start_airport(&main)) return;
    gbx = main.x; gbz = main.z;
    add_field(0, main.name, main.code, main.x, main.z, main.hdg, 0);
    F[0].is_main = 1;
    F[0].active = 1;
    F[0].damage = 0;
    if (G.practice != PR_NONE) return;   /* practice flights keep the old quiet sky */
    float fr = CAMP.front_km;
    static const char *FN[2] = {"Rook Valley AB", "Redlake AB"};
    static const char *FC[2] = {"KRKV", "KRDL"};
    for (int i = 0; i < 2; i++) {
        double cx, cz, x = 0, z = 0;
        wpath(fr - 26.0, i ? 31.0 : -31.0, &cx, &cz);
        float h = CAMP.axis;
        if (find_airport_site(cx, cz, CAMP.axis, &x, &z, &h)) add_field(1 + i, FN[i], FC[i], x, z, h, 0);
    }
    static const char *EN[3] = {"Sable Airfield", "Barrow Airfield", "Kestrel Airfield"};
    static const char *EC[3] = {"KSLD", "KBRW", "KSTL"};
    static const float EA[3] = {-23.0f, 1.0f, 25.0f};
    static const float EL[3] = {15.0f, 19.0f, 16.0f};
    for (int i = 0; i < 3; i++) {
        double cx, cz, x = 0, z = 0;
        wpath(fr + EL[i], EA[i], &cx, &cz);
        float h = CAMP.axis;
        if (find_airport_site(cx, cz, CAMP.axis, &x, &z, &h)) add_field(WAR_ENEMY0 + i, EN[i], EC[i], x, z, h, 1);
    }
    static const char *FAN[3] = {"Sable Works", "Barrow Works", "Kestrel Works"};
    static const float FA[3] = {-11.0f, 13.0f, 34.0f};
    static const float FL[3] = {25.0f, 27.0f, 22.0f};
    for (int i = 0; i < 3; i++) {
        double cx, cz, x = 0, z = 0;
        wpath(fr + FL[i], FA[i], &cx, &cz);
        if (find_fac_site(cx, cz, &x, &z)) {
            FAC[i].active = 1;
            FAC[i].x = x; FAC[i].z = z;
            snprintf(FAC[i].name, sizeof FAC[i].name, "%s", FAN[i]);
        }
    }
    for (int i = 0; i < 3; i++) {
        WarRoute base;
        memset(&base, 0, sizeof base);
        if (FAC[i].active && F[WAR_ENEMY0 + i].active) add_route(i, i, WAR_ENEMY0 + i, i == 1 ? 0 : 1, &base);
        if (FAC[i].active) add_route(3 + i, i, -1, 2, &base);
    }
}

/* ---------------------------------------------------------------- state changes */

void war_advance_day(void)
{
    for (int i = 0; i < WAR_ROUTES; i++) {
        if (!R[i].active || R[i].cut_days <= 0) continue;
        R[i].cut_days -= 1.0f;
        if (R[i].cut_days <= 0) { R[i].cut_days = 0; R[i].cut_kind = 0; }
    }
    for (int i = 0; i < WAR_FACTORIES; i++) {
        if (!FAC[i].active || FAC[i].destroyed) continue;
        FAC[i].made += 4;
        int ti = 3 + i;
        if (R[ti].active && R[ti].cut_days <= 0) FAC[i].sent += 4;
    }
}

int war_apply_sortie(int kind, int id, int result, char *msg, int n)
{
    if (msg && n > 0) msg[0] = 0;
    if (kind == 0) {
        int fi = WAR_ENEMY0 + id;
        if (id < 0 || id >= 3 || !F[fi].active) return 0;
        if (!F[fi].enemy) { if (msg) snprintf(msg, n, "%s is already friendly", F[fi].name); return 0; }
        if (result <= 0) return 0;
        F[fi].strikes += 1;
        F[fi].damage += result >= 2 ? 40.0f : 20.0f;
        if (F[fi].damage >= 100.0f) {
            F[fi].damage = 100.0f;
            F[fi].enemy = 0;
            if (msg) snprintf(msg, n, "%s captured! It is now a friendly base", F[fi].name);
            return 2;
        }
        if (msg) snprintf(msg, n, "%s damaged: %d%%", F[fi].name, (int)F[fi].damage);
        return 1;
    }
    if (kind == 1) {
        if (id < 0 || id >= WAR_FACTORIES || !FAC[id].active) return 0;
        if (FAC[id].destroyed) { if (msg) snprintf(msg, n, "%s is already destroyed", FAC[id].name); return 0; }
        if (result <= 0) return 0;
        FAC[id].damage += result >= 2 ? 100.0f : 50.0f;
        if (FAC[id].damage >= 100.0f) {
            FAC[id].damage = 100.0f;
            FAC[id].destroyed = 1;
            if (msg) snprintf(msg, n, "%s destroyed: no more tanks from there", FAC[id].name);
            return 2;
        }
        if (msg) snprintf(msg, n, "%s damaged: %d%%", FAC[id].name, (int)FAC[id].damage);
        return 1;
    }
    if (kind == 2) {
        if (id < 0 || id >= WAR_ROUTES || !R[id].active) return 0;
        if (result <= 0) return 0;
        R[id].cut_days = result >= 2 ? 3.0f : 2.0f;
        R[id].cut_kind = 1;
        if (msg) snprintf(msg, n, "Supply line cut for %d days", (int)R[id].cut_days);
        return 1;
    }
    return 0;
}

int war_sabotage_near(double x, double z)
{
    int best = -1;
    double bd = 4500.0;
    for (int i = 0; i < WAR_ROUTES; i++) {
        if (!R[i].active || R[i].cut_days > 0) continue;
        double vx = R[i].tx - R[i].fx, vz = R[i].tz - R[i].fz;
        double wx = x - R[i].fx, wz = z - R[i].fz;
        double l2 = vx * vx + vz * vz;
        double t = l2 > 1 ? (wx * vx + wz * vz) / l2 : 0;
        if (t < 0) t = 0;
        if (t > 1) t = 1;
        double px = R[i].fx + vx * t, pz = R[i].fz + vz * t;
        double d = world_dist(x, z, px, pz);
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

int war_sabotage(int route, char *msg, int n)
{
    if (route < 0 || route >= WAR_ROUTES || !R[route].active || R[route].cut_days > 0) return 0;
    R[route].cut_days = 2.0f;
    R[route].cut_kind = 2;
    if (msg) snprintf(msg, n, "Supply line sabotaged: cut for 2 days");
    return 1;
}

int war_mig_site(double px, double pz, double *x, double *z, float *hdg, const char **name)
{
    int best = -1;
    double bd = 1e18;
    for (int i = 0; i < 3; i++) {
        int fi = WAR_ENEMY0 + i;
        if (!F[fi].active || !F[fi].enemy) continue;
        if (R[i].active && R[i].cut_days > 0) continue;   /* its fuel and ammo line is cut */
        double d = world_dist(px, pz, F[fi].x, F[fi].z);
        if (d < bd) { bd = d; best = fi; }
    }
    if (best < 0) return 0;
    if (x) *x = F[best].x;
    if (z) *z = F[best].z;
    if (hdg) *hdg = world_bearing(F[best].x, F[best].z, px, pz);
    if (name) *name = F[best].name;
    return 1;
}

int war_friendly_base(const Airport *ap)
{
    if (!ap) return 0;
    int fi = war_field_of_airport(ap);
    return fi >= 0 && !F[fi].enemy;
}

int war_cell_used(int64_t cell)
{
    for (int i = 0; i < WAR_FIELDS; i++)
        if (F[i].active && F[i].cell == cell) return 1;
    return 0;
}

int war_field_of_airport(const Airport *ap)
{
    if (!ap) return -1;
    for (int i = 0; i < WAR_FIELDS; i++)
        if (F[i].active && F[i].cell == ap->cell) return i;
    return -1;
}

int war_route_can_strike(int i)
{
    if (i < 0 || i >= WAR_ROUTES || !R[i].active) return 0;
    if (R[i].cut_days > 0) return 0;
    return 1;
}

int war_next_target(char *out, int n, int *kind, int *id)
{
    int bk = -1, bi = -1, best = -1;
    /* a damaged enemy airfield first, then a working factory, then a fresh airfield */
    for (int i = 0; i < 3; i++) {
        int fi = WAR_ENEMY0 + i;
        if (!F[fi].active || !F[fi].enemy) continue;
        int score = (int)F[fi].damage;
        if (score > best && score > 0) { best = score; bk = 0; bi = i; }
    }
    if (bk < 0)
        for (int i = 0; i < WAR_FACTORIES; i++)
            if (FAC[i].active && !FAC[i].destroyed) { bk = 1; bi = i; break; }
    if (bk < 0)
        for (int i = 0; i < 3; i++) {
            int fi = WAR_ENEMY0 + i;
            if (F[fi].active && F[fi].enemy) { bk = 0; bi = i; break; }
        }
    if (bk < 0)
        for (int i = 0; i < WAR_ROUTES; i++)
            if (war_route_can_strike(i)) { bk = 2; bi = i; break; }
    if (kind) *kind = bk;
    if (id) *id = bi;
    if (out && n > 0) {
        out[0] = 0;
        if (bk == 0) snprintf(out, n, "%s airfield (%d%% damaged)", F[WAR_ENEMY0 + bi].name, (int)F[WAR_ENEMY0 + bi].damage);
        else if (bk == 1) snprintf(out, n, "%s factory (working)", FAC[bi].name);
        else if (bk == 2) snprintf(out, n, "Supply line %d (open)", bi + 1);
    }
    return bk;
}

/* ---------------------------------------------------------------- save and load */

int war_save(FILE *f)
{
    unsigned head[2] = {WAR_MAGIC, WAR_VERSION};
    if (fwrite(head, sizeof head, 1, f) != 1) return 0;
    fwrite(F, sizeof F, 1, f);
    fwrite(FAC, sizeof FAC, 1, f);
    fwrite(R, sizeof R, 1, f);
    return 1;
}

int war_load(FILE *f)
{
    unsigned head[2] = {0, 0};
    WarField nf[WAR_FIELDS];
    WarFactory nfac[WAR_FACTORIES];
    WarRoute nr[WAR_ROUTES];
    if (fread(head, sizeof head, 1, f) != 1 || head[0] != WAR_MAGIC || head[1] != WAR_VERSION) return 0;
    if (fread(nf, sizeof nf, 1, f) != 1 || fread(nfac, sizeof nfac, 1, f) != 1 || fread(nr, sizeof nr, 1, f) != 1) return 0;
    for (int i = 0; i < WAR_FIELDS; i++)
        if (nf[i].active && (!isfinite(nf[i].x) || !isfinite(nf[i].z) || fabs(nf[i].x) > 1e8 || fabs(nf[i].z) > 1e8)) return 0;
    world_clear_extra_airports();
    for (int i = 0; i < WAR_FIELDS; i++) {
        if (!nf[i].active || nf[i].is_main) continue;
        Airport a;
        memset(&a, 0, sizeof a);
        a.x = nf[i].x; a.z = nf[i].z; a.hdg = nf[i].hdg;
        a.size = AP_REGIONAL;
        a.len = WAR_AP_LEN;
        a.width = WAR_AP_W;
        memcpy(a.name, nf[i].name, sizeof a.name);
        memcpy(a.code, nf[i].code, sizeof a.code);
        if (!world_add_extra_airport(&a)) return 0;
        Airport got;
        if (!airport_by_id(nf[i].cell, &got)) return 0;
        nf[i].x = got.x; nf[i].z = got.z; nf[i].cell = got.cell;
    }
    memcpy(F, nf, sizeof F);
    memcpy(FAC, nfac, sizeof FAC);
    memcpy(R, nr, sizeof R);
    return 1;
}

/* ---------------------------------------------------------------- drawing */

static int field_on_map(int i, float *px, float *py, void (*to_screen)(double, double, float *, float *))
{
    to_screen(F[i].x, F[i].z, px, py);
    return *px > 6 && *px < SCREEN_W - 6 && *py > 46 && *py < SCREEN_H - 70;
}

void war_map_draw(void (*to_screen)(double x, double z, float *px, float *py))
{
    /* supply routes first, under the markers */
    for (int i = 0; i < WAR_ROUTES; i++) {
        if (!R[i].active) continue;
        float ax, ay, bx, by;
        to_screen(R[i].fx, R[i].fz, &ax, &ay);
        to_screen(R[i].tx, R[i].tz, &bx, &by);
        u32 col = R[i].cut_kind == 2 ? RGB(255, 170, 90) : R[i].cut_kind == 1 ? RGB(200, 120, 120) : RGB(100, 210, 130);
        gfx_line(ax, ay, bx, by, R[i].cut_days > 0 ? 1.5f : 2.5f, col);
        if (R[i].cut_days > 0) {
            float mx = (ax + bx) * 0.5f, my = (ay + by) * 0.5f;
            gfx_line(mx - 5, my - 5, mx + 5, my + 5, 2, col);
            gfx_line(mx - 5, my + 5, mx + 5, my - 5, 2, col);
        }
    }
    /* factories */
    for (int i = 0; i < WAR_FACTORIES; i++) {
        if (!FAC[i].active) continue;
        float px, py;
        to_screen(FAC[i].x, FAC[i].z, &px, &py);
        if (px < 6 || px > SCREEN_W - 6 || py < 46 || py > SCREEN_H - 70) continue;
        u32 col = FAC[i].destroyed ? RGB(140, 140, 140) : RGB(255, 165, 70);
        gfx_rect(px - 5, py - 5, 10, 10, RGB(20, 20, 30));
        gfx_rect(px - 3.5f, py - 3.5f, 7, 7, col);
        if (FAC[i].destroyed) {
            gfx_line(px - 5, py - 5, px + 5, py + 5, 2, RGB(255, 80, 70));
            gfx_line(px - 5, py + 5, px + 5, py - 5, 2, RGB(255, 80, 70));
        }
        gfx_text(px - 10, py + 8, 9, col, "FAC");
    }
    /* airbases and enemy airfields: blue for friendly, red for enemy */
    for (int i = 0; i < WAR_FIELDS; i++) {
        float px, py;
        if (!F[i].active || !field_on_map(i, &px, &py, to_screen)) continue;
        u32 col = F[i].enemy ? RGB(255, 80, 70) : RGB(90, 175, 255);
        float r = 5;
        gfx_rect(px - r - 1, py - r - 1, r * 2 + 2, r * 2 + 2, RGB(15, 18, 26));
        gfx_rect(px - r, py - r, r * 2, r * 2, col);
        if (F[i].enemy && F[i].damage > 0) {
            if (F[i].damage >= 60) gfx_ring(px, py, 12, 2, RGB(255, 210, 90));
            else gfx_ring(px, py, 10, 1, RGB(255, 210, 90));
            char t[12];
            snprintf(t, sizeof t, "%d%%", (int)F[i].damage);
            gfx_text_c(px, py - 22, 10, RGB(255, 210, 90), t);
        }
        if (!F[i].is_main) gfx_text(px + 8, py - 6, 10, col, F[i].code);
    }
    /* the next useful target: a yellow ring */
    int k, id;
    if (war_next_target(NULL, 0, &k, &id) >= 0) {
        double x = 0, z = 0;
        if (k == 0) { x = F[WAR_ENEMY0 + id].x; z = F[WAR_ENEMY0 + id].z; }
        else if (k == 1) { x = FAC[id].x; z = FAC[id].z; }
        else if (k == 2) { x = R[id].x; z = R[id].z; }
        float px, py;
        to_screen(x, z, &px, &py);
        gfx_ring(px, py, 15, 2, RGB(255, 220, 110));
    }
}

void war_airport_state(const Airport *ap, char *out, int n, u32 *col)
{
    out[0] = 0;
    int fi = war_field_of_airport(ap);
    if (fi < 0) return;
    if (F[fi].enemy) {
        snprintf(out, n, "ENEMY AIRFIELD  %d%% damaged", (int)F[fi].damage);
        if (col) *col = F[fi].damage >= 60 ? RGB(255, 200, 90) : RGB(255, 90, 80);
    } else if (fi >= WAR_ENEMY0) {
        snprintf(out, n, "CAPTURED - FRIENDLY BASE");
        if (col) *col = RGB(90, 175, 255);
    } else {
        snprintf(out, n, "FRIENDLY BASE");
        if (col) *col = RGB(90, 175, 255);
    }
}

const char *war_carry_name(int c) { return c == 0 ? "fuel" : c == 1 ? "ammo" : "tanks"; }

const char *war_route_state(const WarRoute *r, char *out, int n)
{
    if (!r || !r->active) { snprintf(out, n, "closed"); return out; }
    if (r->cut_days > 0)
        snprintf(out, n, "CUT %d day%s (%s)", (int)ceilf(r->cut_days), r->cut_days > 1.5f ? "s" : "", r->cut_kind == 2 ? "sabotage" : "struck");
    else snprintf(out, n, "open");
    return out;
}

int war_field_count(void) { return WAR_FIELDS; }
const WarField *war_field(int i) { return i >= 0 && i < WAR_FIELDS ? &F[i] : NULL; }
int war_factory_count(void) { return WAR_FACTORIES; }
const WarFactory *war_factory(int i) { return i >= 0 && i < WAR_FACTORIES ? &FAC[i] : NULL; }
int war_route_count(void) { return WAR_ROUTES; }
const WarRoute *war_route(int i) { return i >= 0 && i < WAR_ROUTES ? &R[i] : NULL; }
const char *war_captured_message(void) { return g_event; }
