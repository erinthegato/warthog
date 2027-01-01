/* war.h - the campaign's bases, enemy airfields, tank factories and supply lines.
 *
 * Three friendly airbases (the main base and two more), three Pact airfields that can be
 * captured, three Pact factories that build tanks for the front, and six supply routes
 * (factory to airfield, factory to front). The player strikes them with campaign targets or
 * from the world map, and can sabotage a route by landing near it. Kept in campaign.bin. */
#ifndef WAR_H
#define WAR_H

#include <stdio.h>
#include "platform.h"
#include "world.h"

#define WAR_FIELDS 6        /* 0 the main base, 1-2 friendly bases, 3-5 enemy airfields */
#define WAR_ENEMY0 3
#define WAR_FACTORIES 3
#define WAR_ROUTES 6        /* 0-2 factory to airfield, 3-5 factory to front */

typedef struct {
    int active, is_main, enemy;
    float damage;           /* 0..100 for an enemy airfield */
    int strikes;            /* how many times it has been hit */
    char name[28], code[5];
    double x, z;
    float hdg;
    int64_t cell;
} WarField;

typedef struct {
    int active;
    float damage;
    int destroyed, made, sent;   /* destroyed: 0 working, 1 destroyed; tanks made and sent */
    char name[28];
    double x, z;
} WarFactory;

typedef struct {
    int active;
    int from_field, from_fac, to_field, to_front;   /* -1 if not that kind */
    int carries;                /* 0 fuel, 1 ammo, 2 tanks */
    float cut_days;             /* days still cut (0 = open) */
    int cut_kind;               /* 0 open, 1 struck, 2 sabotaged */
    double x, z;                /* depot / middle of the route */
    double fx, fz, tx, tz;      /* endpoints */
    float road;
} WarRoute;

void war_new(void);             /* a new war: place the bases, fields, factories and routes */
int war_save(FILE *f);          /* after the campaign data in campaign.bin */
int war_load(FILE *f);          /* rebuilds the world airports; 0 if the data is bad */
void war_advance_day(void);     /* factories build tanks, cut routes heal a little */
int war_friendly_base(const Airport *ap);       /* 1 for any friendly airbase, captured ones too */
int war_field_of_airport(const Airport *ap);    /* index 0..5, or -1 */
int war_cell_used(int64_t cell);                /* a campaign airfield is in this square */
int war_mig_site(double px, double pz, double *x, double *z, float *hdg, const char **name);
/* 0 airfield (enemy index 0..2), 1 factory, 2 route. result: 0 failed, 1 partial, 2 done */
int war_apply_sortie(int kind, int id, int result, char *msg, int n);
int war_sabotage_near(double x, double z);      /* route in reach on the ground, or -1 */
int war_sabotage(int route, char *msg, int n);
void war_map_draw(void (*to_screen)(double x, double z, float *px, float *py));
void war_airport_state(const Airport *ap, char *out, int n, u32 *col);
/* the next useful target: kind/id, or -1 for none */
int war_next_target(char *out, int n, int *kind, int *id);
const char *war_carry_name(int c);
const char *war_route_state(const WarRoute *r, char *out, int n);
int war_field_count(void);
const WarField *war_field(int i);
int war_factory_count(void);
const WarFactory *war_factory(int i);
int war_route_count(void);
const WarRoute *war_route(int i);
int war_route_can_strike(int i);     /* 1 if open and worth striking */
const char *war_captured_message(void);

#endif
