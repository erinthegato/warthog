/* cdu.c - the CDU's pages, keys and steerpoints (see cdu.h). Drawing is in cockpit.c. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cdu.h"
#include "game.h"
#include "fob.h"
#include "panels.h"
#include "world.h"

static struct {
    int page;
    int steer;                 /* ST_* */
    char scratch[8];
    char msg[CDU_COLS + 1];    /* one line for the last key's answer ("NO MISSION") */
    int mark;                  /* a mark point was set */
    double mark_x, mark_z;
    int msn;                   /* the job's airport */
    double msn_x, msn_z;
    char msn_code[6];
    /* lookups that are too slow for every frame */
    Airport nrst, home;
    int nrst_ok, home_ok;
    double nrst_at_x, nrst_at_z;
    int64_t home_cell;
    int looked;
} D;

void cdu_reset(void)
{
    memset(&D, 0, sizeof D);
    D.page = CDU_WP;
    D.steer = ST_AUTO;
}

int cdu_on(const Aircraft *a) { return panels_get(SW_CDU) && panels_dc(a); }
int cdu_page(void) { return D.page; }
const char *cdu_scratch(void) { return D.scratch; }
int cdu_steer_kind(void) { return D.steer; }

static const char *ST_NAME[ST_COUNT] = {"AUTO", "MSN", "HOME", "FWD", "NRST", "MARK"};
const char *cdu_steer_name(int kind) { return kind >= 0 && kind < ST_COUNT ? ST_NAME[kind] : ""; }

const char *cdu_page_name(int pg)
{
    static const char *N[CDU_PAGES] = {"WP", "NAV", "SYS"};
    return pg >= 0 && pg < CDU_PAGES ? N[pg] : "";
}

void cdu_set_mission(int has, double x, double z, const char *code)
{
    D.msn = has;
    D.msn_x = x;
    D.msn_z = z;
    snprintf(D.msn_code, sizeof D.msn_code, "%s", has && code ? code : "");
}

/* the nearest field (looked up again after 2 km) and the home base (after it changes) */
static void look_up(const Aircraft *a)
{
    double dx = a->x - D.nrst_at_x, dz = a->z - D.nrst_at_z;
    if (!D.looked || dx * dx + dz * dz > 2000.0 * 2000.0) {
        D.nrst_ok = airport_nearest(a->x, a->z, 2, &D.nrst);
        D.nrst_at_x = a->x;
        D.nrst_at_z = a->z;
    }
    if (!D.looked || D.home_cell != G.home_cell) {
        D.home_cell = G.home_cell;
        D.home_ok = airport_by_id(G.home_cell, &D.home) || world_start_airport(&D.home);
    }
    D.looked = 1;
}

/* a steerpoint: where it is, its runway (or -1) and its name; 0 if there is none now */
static int point(const Aircraft *a, int kind, double *x, double *z, float *hdg, char code[6])
{
    look_up(a);
    *hdg = -1;
    code[0] = 0;
    Airport fob;
    switch (kind) {
    case ST_AUTO: return point(a, D.msn ? ST_MSN : ST_NRST, x, z, hdg, code);
    case ST_MSN:
        if (!D.msn) return 0;
        *x = D.msn_x; *z = D.msn_z;
        snprintf(code, 6, "%s", D.msn_code);
        return 1;
    case ST_HOME:
        if (!D.home_ok) return 0;
        *x = D.home.x; *z = D.home.z; *hdg = D.home.hdg;
        snprintf(code, 6, "%s", D.home.code);
        return 1;
    case ST_FOB:
        if (!fob_get(&fob)) return 0;
        *x = fob.x; *z = fob.z; *hdg = fob.hdg;
        snprintf(code, 6, "%s", fob.code);
        return 1;
    case ST_NRST:
        if (!D.nrst_ok) return 0;
        *x = D.nrst.x; *z = D.nrst.z; *hdg = D.nrst.hdg;
        snprintf(code, 6, "%s", D.nrst.code);
        return 1;
    case ST_MARK:
        if (!D.mark) return 0;
        *x = D.mark_x; *z = D.mark_z;
        snprintf(code, 6, "MARK");
        return 1;
    }
    return 0;
}

int cdu_steer(const Aircraft *a, double *x, double *z, float *hdg, char code[6])
{
    if (point(a, D.steer, x, z, hdg, code)) return 1;
    return D.steer != ST_AUTO && point(a, ST_AUTO, x, z, hdg, code);   /* the picked one went away */
}

/* the WP page's rows, top to bottom */
static const int WP_ROW[5] = {ST_MSN, ST_HOME, ST_FOB, ST_NRST, ST_MARK};
/* which steerpoint the AUTO pick is using now */
static int auto_is(void) { return D.msn ? ST_MSN : ST_NRST; }

int cdu_press(Aircraft *a, int key, int metric)
{
    if (!cdu_on(a) || key < 0 || key >= CDU_KEY_COUNT) return 0;
    D.msg[0] = 0;
    if (key >= CDU_KEY_0 && key <= CDU_KEY_0 + 9) {
        size_t n = strlen(D.scratch);
        if (n < 6) { D.scratch[n] = (char)('0' + key - CDU_KEY_0); D.scratch[n + 1] = 0; }
        return 1;
    }
    if (key == CDU_KEY_CLR) { D.scratch[0] = 0; return 1; }
    if (key >= CDU_KEY_WP && key <= CDU_KEY_SYS) { D.page = key - CDU_KEY_WP; return 1; }
    if (key >= CDU_KEY_WP) return 0;
    int right = key >= CDU_LSK_R, row = key - (right ? CDU_LSK_R : CDU_LSK_L);
    if (D.page == CDU_WP) {
        int kind = WP_ROW[row];
        if (kind == ST_MARK && right) {
            /* the right key on the MARK row marks where the jet is now */
            D.mark = 1;
            D.mark_x = a->x;
            D.mark_z = a->z;
            snprintf(D.msg, sizeof D.msg, "MARK SET");
            return 1;
        }
        double x, z;
        float h;
        char c[6];
        if (!point(a, kind, &x, &z, &h, c)) {
            snprintf(D.msg, sizeof D.msg, kind == ST_MSN ? "NO MISSION" : kind == ST_FOB ? "NO FWD STRIP" :
                     kind == ST_MARK ? "SET A MARK: KEY R5" : "NONE NEAR");
            return 1;
        }
        /* the picked one again goes back to AUTO */
        D.steer = D.steer == kind ? ST_AUTO : kind;
        return 1;
    }
    if (D.page == CDU_SYS && row == 0) {
        if (!D.scratch[0]) { snprintf(D.msg, sizeof D.msg, "TYPE BINGO, THEN LSK"); return 1; }
        float v = (float)atoi(D.scratch);
        float kg = metric ? v : v / 2.2046f;
        float mx = ac_fuel_max(a);
        if (kg > mx) { snprintf(D.msg, sizeof D.msg, "TOO MUCH: MAX %d", (int)(metric ? mx : mx * 2.2046f)); return 1; }
        a->bingo = kg;
        D.scratch[0] = 0;
        return 1;
    }
    return 0;
}

/* a row with words on the left and on the right (cut so they fit side by side) */
static void put(CduRow *row, const char *l, const char *r)
{
    snprintf(row->l, sizeof row->l, "%s", l);
    size_t nl = strlen(row->l), room = nl + 1 < CDU_COLS ? CDU_COLS - nl - 1 : 0;
    snprintf(row->r, room + 1, "%s", r);
}

static void dist_text(char *b, int n, double d, int metric)
{
    double v = d / (metric ? 1000.0 : 1852.0);
    if (v < 10) snprintf(b, n, "%.1f%s", v, metric ? "KM" : "NM");
    else snprintf(b, n, "%d%s", (int)(v + 0.5), metric ? "KM" : "NM");
}

static int bearing_deg(double x0, double z0, double x1, double z1)
{
    int d = (int)lroundf(world_bearing(x0, z0, x1, z1) * 57.29578f) % 360;
    return d == 0 ? 360 : d;
}

void cdu_lines(const Aircraft *a, int metric, CduRow out[CDU_ROWS])
{
    char l[CDU_COLS + 1], r[CDU_COLS + 1];
    for (int i = 0; i < CDU_ROWS; i++) { put(&out[i], "", ""); out[i].lit = 0; }
    if (!cdu_on(a)) return;
    if (D.page == CDU_WP) {
        snprintf(r, sizeof r, "%s", D.steer == ST_AUTO ? "AUTO" : "");
        put(&out[0], "STEERPOINTS", r);
        int on = D.steer == ST_AUTO ? auto_is() : D.steer;
        for (int k = 0; k < 5; k++) {
            int kind = WP_ROW[k];
            double x, z;
            float h;
            char c[6];
            int have = point(a, kind, &x, &z, &h, c);
            snprintf(l, sizeof l, "%-4s %s", ST_NAME[kind], have ? (kind == ST_MARK ? "" : c) : "----");
            if (have) {
                char d[12];
                dist_text(d, sizeof d, sqrt((x - a->x) * (x - a->x) + (z - a->z) * (z - a->z)), metric);
                snprintf(r, sizeof r, "%03d %s", bearing_deg(a->x, a->z, x, z), d);
            } else r[0] = 0;
            if (kind == ST_MARK) snprintf(r + strlen(r), sizeof r - strlen(r), "%sSET", r[0] ? " " : "");
            put(&out[k + 1], l, r);
            if (have && kind == on) out[k + 1].lit = 1;
        }
    } else if (D.page == CDU_NAV) {
        put(&out[0], "NAV", "");
        double x, z;
        float h;
        char c[6];
        if (!panels_get(SW_EGI)) put(&out[1], "EGI OFF", "NO POSITION");
        else {
            if (cdu_steer(a, &x, &z, &h, c)) {
                char d[12];
                dist_text(d, sizeof d, sqrt((x - a->x) * (x - a->x) + (z - a->z) * (z - a->z)), metric);
                snprintf(l, sizeof l, "TO %s", c);
                snprintf(r, sizeof r, "%03d %s", bearing_deg(a->x, a->z, x, z), d);
                put(&out[1], l, r);
            } else put(&out[1], "TO ----", "");
            snprintf(r, sizeof r, "N%.1f E%.1f", a->z / 1000.0, a->x / 1000.0);
            put(&out[2], "POS KM", r);
        }
        snprintf(r, sizeof r, "%d%s", (int)lround(a->y * (metric ? 1.0 : 3.281)), metric ? "M" : "FT");
        put(&out[3], "ALT", r);
        snprintf(r, sizeof r, "%d%s", (int)lround(ac_speed(a) * (metric ? 3.6 : 1.944)), metric ? "KMH" : "KT");
        put(&out[4], "GS", r);
        int trk = ac_speed(a) > 8 ? (int)lroundf(atan2f(a->vel[0], a->vel[2]) * 57.29578f) : (int)lroundf(a->heading * 57.29578f);
        trk = ((trk % 360) + 360) % 360;
        snprintf(r, sizeof r, "%03d", trk == 0 ? 360 : trk);
        put(&out[5], "TRK", r);
    } else {
        put(&out[0], "SYS", "");
        float k = metric ? 1.0f : 2.2046f;
        const char *u = metric ? "KG" : "LB";
        snprintf(r, sizeof r, "%d%s", (int)lroundf(a->bingo * k), u);
        put(&out[1], "BINGO", r);
        put(&out[2], "EGI", panels_get(SW_EGI) ? "NAV" : "OFF");
        put(&out[3], "IFF", panels_get(SW_IFF) ? "ON" : "OFF");
        put(&out[4], "UHF", panels_get(SW_UHF) ? "ON" : "OFF");
        snprintf(r, sizeof r, "%d%s", (int)lroundf(a->fuel * k), u);
        put(&out[5], "FUEL", r);
    }
    if (D.msg[0]) put(&out[6], D.msg, "");
    snprintf(l, sizeof l, "[%-6s]", D.scratch);
    put(&out[7], l, cdu_page_name(D.page));
}

void cdu_set_mark(double x, double z)
{
    D.mark = 1;
    D.mark_x = x;
    D.mark_z = z;
    snprintf(D.msg, sizeof D.msg, "MARK SET");
}
