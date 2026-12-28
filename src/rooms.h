/* Rooms you can walk into: the ops building's briefing room, the mess hall and your barracks at the main base,
 * and the hangar at the airfield. Up close the solid boxes of those buildings are swapped for
 * walls with a door, a floor, a ceiling, furniture and people. */
#ifndef ROOMS_H
#define ROOMS_H

#include "world.h"

/* before drawing: which buildings are near enough to the camera to be drawn as rooms */
void rooms_prepare(double cam_x, double cam_z);
/* is (x, z) under the roof of a building drawn as a room now (no rain falls there)? */
int rooms_roof_over(double x, double z);
int rooms_any_open(void);
/* after the scene: the walls, the furniture and the people of those buildings */
void rooms_draw(float time);
/* is (along, across) inside a wall or a piece of furniture of building b (BB_HQ, BB_MESS, BB_HANGAR,
 * BB_HQ_PORCH)? car = 1: the car can't use the small doors and the porch is solid for it */
int rooms_solid(const Airport *a, const AirportBuilding *b, double along, double across, float pad, int car);
/* does this building kind have an inside? */
int rooms_kind(int kind);
/* what X would do standing here inside a room: WT_* (WT_NONE if nothing), and the prompt;
 * *dist is how far the spot is */
int rooms_target(double x, double z, char *prompt, int size, double *dist);
/* X on one of those: WT_MAPTABLE, WT_MEAL, WT_NEWS, WT_CHIEF, WT_RECORD, WT_BED, WT_STORE */
void rooms_use(int target);
/* for the robot test: a spot in a room (0 briefing, 1 mess counter, 2 hangar chief, 3 map table,
 * 4 news board, 5 duty desk, 6 the hangar door, 7 the mess door, 8 the barracks door, 9 your bed,
 * 10 the Base Exchange counter, 11 the Base Exchange door) */
void rooms_spot(const Airport *a, int which, double *x, double *z);
/* waking up in your barracks room at the main base: where you stand, and where the car waits
 * outside; 0 if this airport has no barracks */
int rooms_wake_spot(const Airport *a, double *x, double *z, float *yaw, double *car_x, double *car_z, float *car_yaw);

#endif
