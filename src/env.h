/* env.h - time of day and weather */
#ifndef ENV_H
#define ENV_H

#include "platform.h"

enum { WX_DYNAMIC, WX_CLEAR, WX_CLOUDY, WX_RAIN, WX_STORM, WX_FOG, WX_COUNT };

typedef struct {
    double time;      /* game seconds since day 0 midnight */
    int mode;         /* WX_* (from settings) */
    float flash;      /* lightning brightness, fades out */
    unsigned rng;
} Env;

void env_init(Env *e, double start_time);
void env_update(Env *e, float game_dt, float real_dt, double x, double z);
float env_cover(const Env *e, double x, double z);          /* cloudiness 0..1 */
float env_rain(const Env *e, double x, double z);           /* 0..1 */
float env_storm(const Env *e, double x, double z);          /* 0..1 */
float env_fog(const Env *e, double x, double z);            /* 0..1 */
/* the wind's speed (m/s) and the way it blows toward, wx east and wz north */
void env_wind(const Env *e, double x, double z, double alt, double agl, float *wx, float *wz);
float env_turbulence(const Env *e, double x, double z, double agl); /* gust size in m/s */
float env_hour(const Env *e);                     /* 0..24 */
int env_day(const Env *e);
float env_sun(const Env *e);                      /* sun height, -1..1 */
float env_light(const Env *e, double x, double z); /* 0.15 night .. 1 day */
/* direction toward the sun (or the moon at night), length 1 */
void env_sun_dir(const Env *e, float *d);
void env_tint(const Env *e, float *r, float *g, float *b);
void env_sky(const Env *e, double x, double z, double alt, u32 *top, u32 *bottom);
const char *env_weather_name(const Env *e, double x, double z);
const char *env_mode_name(int mode);

#endif
