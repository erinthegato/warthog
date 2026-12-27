/* scene.h - draws the world in 3D: sky, terrain, sea, airports, trees, clouds */
#ifndef SCENE_H
#define SCENE_H

#include "r3d.h"
#include "env.h"
#include "world.h"

/* the light for this frame, used by everything that is drawn */
typedef struct {
    float sun[3];         /* toward the sun */
    float amb, dif;       /* how bright shadowed and sunlit sides are */
    float tr, tg, tb;     /* colour of the light (warm at sunset, blue at night) */
    float night;          /* 0 day .. 1 night */
    float flash;          /* lightning */
    int fog_r, fog_g, fog_b;
    float fog_start, fog_end;
} SceneLight;
extern SceneLight SL;

typedef struct {
    int view_dist;        /* 0 near (8 km), 1 medium (16 km), 2 far (32 km) */
    int trees;            /* 0 off, 1 some, 2 many */
    int clouds;           /* 0 off, 1 few, 2 many */
    int stars;
    int lights;           /* runway and town lights at night */
} SceneOptions;

/* work out the light and fog for this frame */
void scene_light(const Env *env, double x, double z, double alt);
/* shade a colour for a surface facing direction n (length 1) */
void scene_shade(const float *n, int r, int g, int b, uint8_t *out);
/* draw sky, terrain, sea, airports, trees and clouds */
void scene_draw(const Env *env, const SceneOptions *opt, float time_real);
/* the ground height the renderer actually shows here (sea counts as 0) */
double scene_ground(double x, double z);
/* the base car: where it is, which way it points, how far the front wheels turn */
typedef struct {
    double x, y, z;
    float yaw, pitch, roll, steer;
    int driver;           /* draw someone at the wheel */
    int lights;           /* headlights at night */
} CarPose;
void scene_draw_car(const CarPose *c);
/* forget cached terrain (after the world seed changes) */
void scene_reset(void);

#endif
