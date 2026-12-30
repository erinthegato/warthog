/* towns.h - villages, towns and cities, and the roads between them.
 *
 * Like the land itself nothing is stored: every town and road is worked out from the world seed when
 * it is needed, so the endless world has them everywhere and they are the same on every visit.
 * The world is cut into squares TOWN_CELL across; each square holds at most one place:
 *  - a village: 5 to 20 houses strung along its road
 *  - a town: 30 to 80 buildings on a grid of streets, with a church and a water tower
 *  - a city: one in every few squares, with tall blocks in the middle and houses round them
 * Two-lane roads join each place to its nearest neighbours. They keep off the sea, steep slopes and
 * the main base's runway and apron; one road leaves the main base's square for the nearest town. */
#ifndef TOWNS_H
#define TOWNS_H

#include <stdint.h>

#define TOWN_CELL 6000.0
#define TOWN_REGION 7          /* one city in each 7 x 7 squares (42 km), if there is room for it */

enum { TOWN_NONE, TOWN_VILLAGE, TOWN_TOWN, TOWN_CITY };

typedef struct {
    int valid, kind;           /* TOWN_* */
    int32_t cx, cz;            /* its square */
    double x, z;               /* its middle */
    float hdg;                 /* the way its streets run (radians) */
    float radius;              /* how far the houses reach (m) */
    float elev;                /* ground height in the middle */
    uint32_t seed;
    char name[20];
} Town;

void town_cell_of(double x, double z, int32_t *cx, int32_t *cz);
int town_in_cell(int32_t cx, int32_t cz, Town *out);
/* up to max places within radius metres of x, z, nearest first */
int town_list(double x, double z, double radius, Town *out, int max);
/* the place whose houses reach to within margin metres of x, z (0 if none) */
int town_near(double x, double z, double margin, Town *out);
const char *town_kind_name(int kind);

/* the buildings: each a box (houses, barns and churches get a pitched roof), turned by yaw.
 * x, z are from the town's middle; y is the ground under it (world height) */
enum { TB_HOUSE, TB_SHOP, TB_BARN, TB_CHURCH, TB_WATER_TOWER, TB_BLOCK };
typedef struct {
    float x, z, y, yaw;
    float w, l, h;             /* across, along (the roof's ridge runs along), wall height */
    float roof;                /* the pitched roof's height (0: flat) */
    uint8_t kind, wall, top;   /* TB_*, colour numbers */
} TownBuilding;
#define TOWN_MAX_BUILDINGS 170
/* the town's buildings, worked out the first time and kept; NULL if none. The list stays good until
 * the next call for another town */
const TownBuilding *town_buildings(const Town *t, int *n);
/* 1 if the buildings are already worked out (drawing builds only a couple of new towns each frame) */
int town_built(const Town *t);
/* lamps and lit windows at night (x, z from the middle, y world height) */
typedef struct { float x, z, y; } TownLight;
const TownLight *town_lights(const Town *t, int *n);

/* a straight piece of road; w is its width (two-lane roads 7.5 m, town streets 6 m) */
typedef struct { double x0, z0, x1, z1; float w; uint8_t street; } RoadSeg;
/* every piece of road that touches the box [x0, x1] x [z0, z1]; returns how many (at most max) */
int roads_collect(double x0, double z0, double x1, double z1, RoadSeg *out, int max);
/* how far x, z is from the middle of the nearest road (up to lim; lim if none is closer) */
double road_dist(double x, double z, double lim);
/* the road from the main base's square to the nearest town: its corner points (world x, z);
 * returns how many (0 if there is none) */
int road_base_link(double *px, double *pz, int max);

/* For drawing: the places and roads near (x, z), kept in a list that only changes when you move to
 * another square or the land changes. Call it from one core before the terrain is built; the lists can
 * then be read from every core at once. */
void towns_frame(double x, double z);
const Town *towns_window(int *n);
const RoadSeg *roads_window(int *n);
/* 0..1: how built-up the land is here (the ground turns grey-brown under a town), from the window */
float town_builtup(double x, double z);

#endif
