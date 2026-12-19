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

void world_set_seed(uint32_t seed);
uint32_t world_seed(void);

double world_continent(double x, double z);   /* above 0 = land, below 0 = ocean */
double world_height(double x, double z);      /* ground height (m), negative = sea floor */
double world_surface(double x, double z);     /* ground, or 0 over water */
int world_is_water(double x, double z);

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

/* the airport the game starts at */
int world_start_airport(Airport *out);

double world_dist(double x0, double z0, double x1, double z1);
/* compass bearing from one point to another, radians 0..2pi (0 = north) */
float world_bearing(double x0, double z0, double x1, double z1);

#endif
