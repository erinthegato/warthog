/* world.h - the endless world seen from above: continents, oceans, mountains and airports.
 * Coordinates are metres: x goes east, z goes north, y is height above sea level. */
#ifndef WORLD_H
#define WORLD_H

#include <stdint.h>

#define AIRPORT_CELL 25000.0   /* at most one airport in each 25 x 25 km square */

enum { AP_STRIP, AP_REGIONAL, AP_INTERNATIONAL };

typedef struct {
    int valid;
    int64_t cell;      /* the square it's in, both numbers packed together */
    int32_t cx, cz;    /* the square's column and row */
    double x, z;       /* middle of the runway */
    float hdg;         /* runway direction in radians (0 = north, pi/2 = east) */
    double elev;       /* height of the runway above sea level (m) */
    double len;        /* runway length (m) */
    float width;       /* runway width (m) */
    int size;          /* AP_STRIP / AP_REGIONAL / AP_INTERNATIONAL */
    int island;        /* on a small island in the ocean */
    char name[28];
    char code[5];
} Airport;

/* the maps: the same war, a different land. Each has its own main base. */
enum { MAP_PLAINS, MAP_COAST, WORLD_MAPS };
void world_set_map(int map);                  /* MAP_*; takes the forward strip away like world_set_seed */
int world_map(void);
const char *world_map_name(int map);          /* "Talon Plains", "Gull Coast" */
const char *world_map_about(int map);         /* one line on what the land is like */
unsigned world_gen(void);                     /* goes up whenever the land changes (seed, map, strip) */
void world_set_seed(uint32_t seed);
uint32_t world_seed(void);

double world_continent(double x, double z);   /* above 0 = land, below 0 = ocean */
double world_height(double x, double z);      /* ground height (m), negative = sea floor */
double world_surface(double x, double z);     /* ground, or 0 over water */
int world_is_water(double x, double z);
double world_height_raw(double x, double z);  /* the land before airports flatten it */
/* one more airport the game places itself (the forward strip): x, z, hdg, size, len, width, name
 * and code from in; its cell and height are worked out here. NULL takes it away. 0 if it can't go
 * there (in the main base's square). world_set_seed takes it away too. */
int world_set_extra_airport(const Airport *in);
int world_extra_airport(Airport *out);
/* more airports the campaign places itself (friendly bases and enemy airfields). They stay
 * until world_clear_extra_airports(), world_set_seed() or world_set_map(). */
#define WORLD_EXTRA_MAX 12
int world_add_extra_airport(const Airport *in);
void world_clear_extra_airports(void);

int64_t world_cell_id(int32_t cx, int32_t cz);
void world_cell_of(double x, double z, int32_t *cx, int32_t *cz);
int airport_in_cell(int32_t cx, int32_t cz, Airport *out);
int airport_by_id(int64_t cell, Airport *out);
/* airport whose flat area contains the point (runway, apron and buildings) */
int airport_at(double x, double z, Airport *out);
/* nearest airport within max_cells squares */
int airport_nearest(double x, double z, int max_cells, Airport *out);
/* up to max airports within radius metres, nearest first */
int airport_list(double x, double z, double radius, Airport *out, int max);

/* an airport's own directions: along the runway, and across it (to the right) */
void airport_axes(const Airport *a, double *ax, double *az, double *cx, double *cz);
/* a point given along/across the runway, in world x, z */
void airport_point(const Airport *a, double along, double across, double *x, double *z);
/* where a point is, along/across the runway */
void airport_local(const Airport *a, double x, double z, double *along, double *across);

/* the buildings, along/across the runway (the apron is on the right side of the runway start) */
typedef struct { double along, across; } AirportSpot;
AirportSpot airport_spot_fuel(const Airport *a);
AirportSpot airport_spot_terminal(const Airport *a);
AirportSpot airport_spot_hangar(const Airport *a);
AirportSpot airport_spot_tower(const Airport *a);
double airport_apron_far(const Airport *a);   /* how far the apron reaches across (m) */
double airport_apron_len(const Airport *a);   /* how far the apron reaches along (m) */
const char *airport_size_name(int size);

/* the main base: a cluster of buildings past the far side of the apron, reached by a road
 * (only the big air base has one). Each building is a box on the ground, along/across the runway. */
enum { BB_TERMINAL, BB_HANGAR, BB_TOWER, BB_FUEL_HUT, BB_FUEL_TANK,   /* the airfield's own */
       BB_HQ, BB_HQ_PORCH, BB_BARRACKS, BB_MESS, BB_MOTOR_POOL, BB_WATER_TOWER, BB_FLAGPOLE,
       BB_BARRACKS_B,     /* BB_BARRACKS: yours, with a room inside; BB_BARRACKS_B: the other one, a plain box */
       BB_STORE };        /* the Base Exchange: helmets and nose art (store.c) */
typedef struct { float along, across, len, wide, h; int kind; } AirportBuilding;
int airport_has_base(const Airport *a);
/* every building you can bump into (walking or driving); returns how many */
int airport_buildings(const Airport *a, AirportBuilding *out, int max);
/* the road and the base's paved square, along/across: [along0, along1] x [across0, across1] */
void airport_base_road(const Airport *a, double r[4]);
void airport_base_square(const Airport *a, double r[4]);
AirportSpot airport_spot_hq_door(const Airport *a);    /* the ops building's door */
AirportSpot airport_spot_ramp(const Airport *a);       /* where your aircraft waits cold and dark, facing the runway */
AirportSpot airport_spot_car(const Airport *a);        /* where the base car waits at the start */

/* the airport the game starts at */
int world_start_airport(Airport *out);

double world_dist(double x0, double z0, double x1, double z1);
/* compass bearing from one point to another, radians 0..2pi (0 = north) */
float world_bearing(double x0, double z0, double x1, double z1);

/* several cores building terrain at once: 1 stops the shared caches being written, 0 lets them again */
void world_cache_freeze(int on);
int world_cache_frozen(void);

#endif
