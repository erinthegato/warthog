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
/* the targeting pod's picture: lay the fine ground out around x, z (where it looks) instead of
   around the eye, and push the fog out by fog_add metres. Clear it after drawing that picture. */
void scene_set_focus(double x, double z, float fog_add);
void scene_clear_focus(void);
/* where things are drawn in full detail: the pod's spot, or else the eye */
void scene_detail_point(double *x, double *z);
/* is a world-space box (x0..x1, y0..y1, z0..z1) wholly outside the view? Cheap test for the
   things drawn on their own (parked jets, traffic, other aircraft): skip what the camera cannot see */
int scene_hidden_box(double x0, double y0, double z0, double x1, double y1, double z1);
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
/* rooms you can walk into (rooms.c): those in mask (1 << BB_*) are left out of the airport drawing,
 * and rooms.c draws them wall by wall in the airport's own space (x across, z along, y up) */
void scene_open_buildings(int64_t cell, unsigned mask);
void scene_airport_frame(const Airport *a);
void scene_box(float across, float y, float along, float wide, float h, float len, int wall_tex, int roof_tex, u32 col, float tex_m, int indoor);
void scene_flat(float x0, float z0, float x1, float z1, float y, u32 col, int down);   /* a floor, or a ceiling (down) */
/* how many town buildings the last picture drew (the tests check towns show up) */
int scene_town_buildings_drawn(void);
/* forget cached terrain (after the world seed changes) */
void scene_reset(void);

#endif
