/* the A-10's smaller switches and what they do: see panels.h */
#include <string.h>
#include "panels.h"
#include "game.h"

typedef struct {
    const char *name, *tag, *off, *on;
    int steps, normal;       /* how many settings, and the usual one for flying */
} SwInfo;

static const SwInfo INFO[SW_COUNT] = {
    [SW_GUN] = {"Gun arm", "GUN", "SAFE", "ARM", 2, 1},
    [SW_TGP] = {"Targeting pod power", "TGP", "OFF", "ON", 2, 1},
    [SW_ALT_SCE] = {"Altitude source", "ALT", "BARO", "RADAR", 2, 0},
    [SW_HUD_NIGHT] = {"HUD brightness", "HUD", "DAY", "NIGHT", 2, 0},
    [SW_HUD_STBY] = {"HUD mode", "HUD", "NORM", "STBY", 2, 0},
    [SW_CICU] = {"Screen computer (CICU)", "CICU", "OFF", "ON", 2, 1},
    [SW_JTRS] = {"Datalink (JTRS)", "JTRS", "OFF", "ON", 2, 1},
    [SW_IFFCC] = {"Fire control (IFFCC)", "IFFCC", "OFF", "ON", 2, 1},
    [SW_ANTISKID] = {"Anti-skid brakes", "ANTI-SKID", "OFF", "ON", 2, 1},
    [SW_YAW_SAS] = {"Yaw SAS", "YAW SAS", "OFF", "ON", 2, 1},
    [SW_PITCH_SAS] = {"Pitch SAS", "PITCH SAS", "OFF", "ON", 2, 1},
    [SW_EAC] = {"Attitude control (EAC)", "EAC", "OFF", "ARM", 2, 1},
    [SW_CMS] = {"Countermeasures (auto flares)", "CMS", "OFF", "AUTO", 2, 1},
    [SW_MWS] = {"Missile warning", "MWS", "OFF", "ON", 2, 1},
    [SW_JMR] = {"Jammer", "JMR", "OFF", "ON", 2, 1},
    [SW_GEN_L] = {"Left generator", "GEN L", "OFF", "ON", 2, 1},
    [SW_GEN_APU] = {"APU generator", "APU GEN", "OFF", "ON", 2, 1},
    [SW_GEN_R] = {"Right generator", "GEN R", "OFF", "ON", 2, 1},
    [SW_BATT] = {"Battery", "BATT", "OFF", "ON", 2, 1},
    [SW_INV] = {"Standby inverter", "INV", "OFF", "STBY", 2, 1},
    [SW_OXY] = {"Oxygen", "OXY", "OFF", "ON", 2, 1},
    [SW_PITOT] = {"Pitot heat", "PITOT", "OFF", "ON", 2, 1},
    [SW_UHF] = {"Radio (UHF)", "UHF", "OFF", "ON", 2, 1},
    [SW_IFF] = {"IFF", "IFF", "OFF", "NORM", 2, 1},
    [SW_CDU] = {"Keypad screen (CDU)", "CDU", "OFF", "ON", 2, 1},
    [SW_EGI] = {"Navigator (EGI)", "EGI", "OFF", "ON", 2, 1},
    [SW_HMCS] = {"Helmet sight (HMCS)", "HMCS", "OFF", "ON", 2, 1},
    [SW_NVG] = {"Night vision", "NVG", "OFF", "ON", 2, 0},
    [SW_FIRE_L] = {"Left engine fire handle", "FIRE L", "IN", "PULLED", 2, 0},
    [SW_FIRE_APU] = {"APU fire handle", "FIRE APU", "IN", "PULLED", 2, 0},
    [SW_FIRE_R] = {"Right engine fire handle", "FIRE R", "IN", "PULLED", 2, 0},
    [SW_MRFCS] = {"Manual reversion", "MAN REV", "NORM", "MAN REV", 2, 0},
    [SW_GEAR_EMER] = {"Emergency gear handle", "GEAR EMER", "IN", "PULLED", 2, 0},
    [KN_UHF_VOL] = {"Radio volume", "VOL", NULL, NULL, 5, 3},
    [KN_DEFOG] = {"Windscreen defog", "DEFOG", NULL, NULL, 4, 1},
};

static struct {
    int v[SW_COUNT];
    float ice;               /* 0 clear .. 1 the probe is blocked */
    float hyp;               /* 0 .. 1 */
    int warned_ice, warned_oxy;
    int init;
} P;

void panels_reset(void)
{
    memset(&P, 0, sizeof P);
    for (int i = 0; i < SW_COUNT; i++) P.v[i] = INFO[i].normal;
    P.init = 1;
}

void panels_cold(void)
{
    panels_reset();
    for (int i = 0; i < SW_COUNT; i++) if (i != KN_UHF_VOL) P.v[i] = 0;
    G.nvg = 0;
}

void panels_cold_type(int type)
{
    if (type == PLANE_A10) { panels_cold(); return; }
    /* the F/A-18E and the Apache: only the switches their cockpits have go off; the rest (the A-10's
     * own panels) stay where they go for flying, so nothing is left that can't be switched back on */
    panels_all_normal();
    G.nvg = 0;
    static const int ELEC[] = {SW_GEN_L, SW_GEN_APU, SW_GEN_R, SW_BATT, SW_INV};
    for (int i = 0; i < (int)(sizeof ELEC / sizeof ELEC[0]); i++) P.v[ELEC[i]] = 0;
    if (type == PLANE_AH64) {
        /* the Apache also has the flight control, countermeasure, oxygen, radio and helmet panels */
        for (int i = SW_ANTISKID; i <= SW_HMCS; i++) if (i != SW_NVG) P.v[i] = 0;
    }
    if (type == PLANE_B1B) {
        /* the B-1B has a fixed windscreen: no canopy switch, so it starts shut */
        P.v[SW_GEAR_EMER] = 0;
    }
}

void panels_all_normal(void)
{
    if (!P.init) panels_reset();
    for (int i = 0; i < SW_COUNT; i++) if (i != SW_NVG) P.v[i] = INFO[i].normal;
}

/* before the first flight everything is in its usual place too */
static int ok(int id)
{
    if (!P.init) panels_reset();
    return id >= 0 && id < SW_COUNT;
}

int panels_get(int id) { return !ok(id) ? 0 : id == SW_NVG ? G.nvg != 0 : P.v[id]; }
int panels_steps(int id) { return ok(id) ? INFO[id].steps : 2; }
const char *panels_name(int id) { return ok(id) ? INFO[id].name : ""; }
const char *panels_tag(int id) { return ok(id) ? INFO[id].tag : ""; }
int panels_state_good(int id) { return ok(id) && panels_get(id) == INFO[id].normal; }

int panels_set(int id, int v)
{
    if (!ok(id)) return 0;
    int n = INFO[id].steps;
    P.v[id] = v < 0 ? 0 : v >= n ? n - 1 : v;
    if (id == SW_NVG) G.nvg = P.v[id];   /* the switch is the goggles */
    return P.v[id];
}

const char *panels_state(int id)
{
    static char b[8];
    if (!ok(id)) return "";
    if (INFO[id].off) return panels_get(id) ? INFO[id].on : INFO[id].off;
    if (id == KN_DEFOG) { static const char *K[4] = {"OFF", "LOW", "MED", "HIGH"}; return K[P.v[id] & 3]; }
    b[0] = (char)('0' + P.v[id]); b[1] = 0;
    return b;
}

int panels_ac(const Aircraft *a)
{
    if (!P.init) panels_reset();
    return (a->eng_state[0] == SYS_RUN && P.v[SW_GEN_L]) || (a->eng_state[1] == SYS_RUN && P.v[SW_GEN_R]) ||
           (a->apu_state == SYS_RUN && P.v[SW_GEN_APU]);
}

int panels_dc(const Aircraft *a) { return panels_get(SW_BATT) || panels_ac(a); }
int panels_hud_on(const Aircraft *a) { return panels_ac(a); }
int panels_mfd_on(const Aircraft *a) { return panels_ac(a) && panels_get(SW_CICU); }
int panels_tgp_on(const Aircraft *a) { return panels_ac(a) && panels_get(SW_TGP); }

void panels_update(const Aircraft *a, float dt, float wet)
{
    if (!P.init) panels_reset();
    /* the speed probe ices up in rain and cloud without its heat, faster when cold up high */
    int icing = !P.v[SW_PITOT] && !a->on_ground && wet > 0.1f && a->ias > 30;
    if (icing) P.ice += dt / (40.0f - 15.0f * (a->y > 3000)) * wet;
    else P.ice -= dt / (P.v[SW_PITOT] ? 8.0f : 60.0f);
    P.ice = P.ice < 0 ? 0 : P.ice > 1 ? 1 : P.ice;
    if (P.ice > 0.5f && !P.warned_ice) {
        P.warned_ice = 1;
        toast(RGB(255, 200, 90), "Airspeed dropping off: pitot heat is OFF (right console)");
    }
    if (P.ice < 0.05f) P.warned_ice = 0;
    /* no oxygen above 10,000 ft: over a minute or so the edges of the view close in */
    int thin = !P.v[SW_OXY] && a->y > 3048 && !a->crashed;
    if (thin) P.hyp += dt / 70.0f * (a->y > 6000 ? 2.0f : 1.0f);
    else P.hyp -= dt / 8.0f;
    P.hyp = P.hyp < 0 ? 0 : P.hyp > 1 ? 1 : P.hyp;
    if (thin && P.hyp > 0.15f && !P.warned_oxy) {
        P.warned_oxy = 1;
        toast(RGB(255, 120, 90), "Light-headed: oxygen is OFF (right console). Descend or switch it on");
    }
    if (P.hyp < 0.02f) P.warned_oxy = 0;
}

float panels_ias(const Aircraft *a)
{
    float k = P.ice < 0.3f ? 1 : 1 - (P.ice - 0.3f) / 0.7f;
    return a->ias * k;
}

float panels_hypoxia(void) { return P.hyp; }

float panels_radio_volume(void) { if (!P.init) panels_reset(); return P.v[SW_UHF] ? P.v[KN_UHF_VOL] * 0.3125f : 0; }
