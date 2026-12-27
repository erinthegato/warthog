/* env.c - day/night cycle and weather that drifts across the world */
#include <math.h>
#include "env.h"
#include "noise.h"
#include "world.h"

void env_init(Env *e, double start_time)
{
    e->time = start_time;
    e->mode = WX_DYNAMIC;
    e->flash = 0;
    e->rng = 12345u;
}

static float frand(Env *e)
{
    e->rng = e->rng * 1664525u + 1013904223u;
    return (e->rng >> 8) * (1.0f / 16777216.0f);
}

void env_update(Env *e, float game_dt, float real_dt, double x, double z)
{
    e->time += game_dt;
    float storm = env_storm(e, x, z);
    e->flash -= real_dt * 3.0f;
    if (e->flash < 0) e->flash = 0;
    if (storm > 0.05f && frand(e) < storm * real_dt * 0.25f) e->flash = 0.6f + 0.4f * frand(e);
}

float env_cover(const Env *e, double x, double z)
{
    switch (e->mode) {
    case WX_CLEAR: return 0.08f;
    case WX_CLOUDY: return 0.62f;
    case WX_RAIN: return 0.84f;
    case WX_STORM: return 0.97f;
    case WX_FOG: return 0.5f;
    default: break;
    }
    uint32_t s = world_seed() ^ 0xC10Du;
    double drift = e->time * 0.35;      /* weather fronts move slowly across the map */
    double v = 0.45 + 0.85 * fbm2((x - drift) / 160000.0, (z - drift * 0.4) / 160000.0, s, 3) + 0.25 * vnoise(e->time / 40000.0, s + 5);
    if (v < 0) v = 0;
    if (v > 1) v = 1;
    return (float)v;
}

float env_rain(const Env *e, double x, double z) { return (float)smoothstep(0.72, 0.86, env_cover(e, x, z)); }
float env_storm(const Env *e, double x, double z) { return (float)smoothstep(0.90, 0.97, env_cover(e, x, z)); }

float env_fog(const Env *e, double x, double z)
{
    if (e->mode == WX_CLEAR || e->mode == WX_STORM) return 0;
    if (e->mode == WX_FOG) return 0.85f;
    float sun = env_sun(e);
    double morning = smoothstep(-0.3, -0.05, sun) * (1.0 - smoothstep(0.15, 0.45, sun));
    double n = smoothstep(0.35, 0.9, vnoise2(x / 70000.0 + e->time / 50000.0, z / 70000.0, world_seed() ^ 0xF06u));
    return (float)(n * (0.35 + 0.65 * morning) * 0.75);
}

void env_wind(const Env *e, double x, double z, double alt, double agl, float *wx, float *wz)
{
    uint32_t s = world_seed() ^ 0x3A1Du;
    double base = 4.0 + 6.0 * vnoise(e->time / 25000.0, s) + 4.0 * vnoise2(x / 350000.0, z / 350000.0, s + 1);
    base *= 1.0 + (alt > 0 ? alt : 0) / 4500.0;           /* stronger up high */
    double ground = agl / 250.0;                           /* calm near the ground */
    if (ground > 1) ground = 1;
    if (ground < 0) ground = 0;
    double sp = base * (0.45 + 0.55 * ground);
    double dir = 6.2831853 * vnoise2(e->time / 60000.0, x / 900000.0 + z / 1300000.0, s + 2) * 1.6;
    *wx = (float)(sp * sin(dir));
    *wz = (float)(sp * cos(dir));
}

float env_turbulence(const Env *e, double x, double z, double agl)
{
    float c = env_cover(e, x, z);
    float low = agl < 1500 ? 1.0f : 0.5f;
    return (0.15f + c * 0.8f + env_storm(e, x, z) * 2.5f) * low;
}

float env_hour(const Env *e)
{
    double d = fmod(e->time, 86400.0);
    if (d < 0) d += 86400.0;
    return (float)(d / 3600.0);
}

int env_day(const Env *e) { return (int)floor(e->time / 86400.0); }

float env_sun(const Env *e)
{
    float h = env_hour(e);
    return sinf((h - 6.0f) / 12.0f * 3.14159265f);
}

void env_sun_dir(const Env *e, float *d)
{
    float h = env_hour(e);
    float a = (h - 6.0f) / 12.0f * 3.14159265f;      /* 0 at sunrise in the east, pi at sunset */
    if (sinf(a) < -0.1f) a += 3.14159265f;           /* at night the moon gives a little light */
    d[0] = cosf(a);
    d[1] = sinf(a) * 0.85f;
    d[2] = -sinf(a) * 0.45f;                         /* a little to the south */
    float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    d[0] /= l; d[1] /= l; d[2] /= l;
}

float env_light(const Env *e, double x, double z)
{
    float s = env_sun(e);
    float l = 0.16f + 0.84f * (float)smoothstep(-0.18, 0.3, s);
    l *= 1.0f - 0.3f * env_cover(e, x, z);
    l += e->flash * 0.8f;
    if (l > 1.2f) l = 1.2f;
    return l;
}

void env_tint(const Env *e, float *r, float *g, float *b)
{
    float s = env_sun(e);
    float warm = (float)(1.0 - smoothstep(0.0, 0.35, fabs(s - 0.08)));   /* sunrise / sunset glow */
    float night = (float)(1.0 - smoothstep(-0.2, 0.1, s));
    *r = 1.0f + 0.15f * warm - 0.25f * night;
    *g = 1.0f - 0.05f * warm - 0.12f * night;
    *b = 1.0f - 0.2f * warm + 0.05f * night;
}

void env_sky(const Env *e, double x, double z, double alt, u32 *top, u32 *bottom)
{
    float s = env_sun(e);
    u32 nt = RGB(6, 10, 28), nb = RGB(20, 30, 62);
    u32 tt = RGB(40, 55, 115), tb = RGB(245, 140, 80);
    u32 dt = RGB(55, 125, 220), db = RGB(165, 208, 245);
    u32 t, b;
    if (s < -0.15f) { t = nt; b = nb; }
    else if (s < 0.05f) { float k = (s + 0.15f) / 0.2f; t = col_lerp(nt, tt, k); b = col_lerp(nb, tb, k); }
    else if (s < 0.35f) { float k = (s - 0.05f) / 0.3f; t = col_lerp(tt, dt, k); b = col_lerp(tb, db, k); }
    else { t = dt; b = db; }
    float c = env_cover(e, x, z);
    float light = env_light(e, x, z);
    u32 grey = col_mul(RGB(130, 136, 148), light, light, light);
    t = col_lerp(t, grey, c * 0.75f);
    b = col_lerp(b, col_mul(RGB(170, 174, 182), light, light, light), c * 0.7f);
    float fog = env_fog(e, x, z);   /* fog turns the horizon a pale grey */
    if (fog > 0) b = col_lerp(b, col_mul(RGB(196, 198, 202), light, light, light), fog * 0.65f);
    float hi = (float)(alt / 14000.0);
    if (hi > 1) hi = 1;
    if (hi > 0) t = col_lerp(t, col_mul(RGB(10, 25, 80), light, light, light), hi * 0.7f);
    if (e->flash > 0) {
        t = col_lerp(t, RGB(230, 230, 255), e->flash * 0.6f);
        b = col_lerp(b, RGB(230, 230, 255), e->flash * 0.6f);
    }
    *top = t;
    *bottom = b;
}

const char *env_weather_name(const Env *e, double x, double z)
{
    float c = env_cover(e, x, z);
    if (env_storm(e, x, z) > 0.3f) return "Thunderstorm";
    if (env_rain(e, x, z) > 0.3f) return "Rain";
    if (env_fog(e, x, z) > 0.35f) return "Fog";
    if (c > 0.55f) return "Cloudy";
    if (c > 0.3f) return "Partly cloudy";
    return "Clear";
}

const char *env_mode_name(int mode)
{
    static const char *n[] = {"Dynamic", "Always clear", "Always cloudy", "Always rain", "Always storms", "Always fog"};
    return n[mode < 0 || mode >= WX_COUNT ? 0 : mode];
}
