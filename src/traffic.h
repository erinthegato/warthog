/* traffic.h - a busier main base. Other A-10s are pushed back, taxi out, take off, come back on a
 * long final, land and park again, one movement on the runway at a time. Trucks drive between the
 * apron, the hangar and the base square, a patrol jeep runs along the far side of the runway, and
 * people walk between the buildings of the base and stand by the parked jets.
 *
 * Everything works in the airport's own frame (along and across the runway, see world.h). Nothing
 * here can hurt you: the jets and trucks stop when you are in their way, and the jets wait for the
 * runway while you are on it or close to it in the air. Settings > Gameplay > Base traffic. */
#ifndef TRAFFIC_H
#define TRAFFIC_H

#include "world.h"

#define TRAFFIC_JETS 5

void traffic_reset(void);          /* a new game or a new map: everyone back to the start */
void traffic_update(float dt);
void traffic_draw(void);
void traffic_sounds(float *want, float *pitch);

/* the base the traffic is at (the main base nearest you, within about 15 km); 0 when none */
int traffic_base(Airport *out);
/* which way the runway is used now, into the wind: +1 toward the runway's heading, -1 the other way */
int traffic_runway_dir(const Airport *ap);

/* what the other jets are doing, for the tower radio */
enum { TJ_AWAY, TJ_PARKED, TJ_PUSH, TJ_TAXI_OUT, TJ_HOLD, TJ_ROLL, TJ_CLIMB, TJ_FINAL, TJ_ROLLOUT, TJ_TAXI_IN };
typedef struct {
    int state;                    /* TJ_* */
    char call[12];                /* "Hawg 31" */
    double x, y, z;               /* world */
    float hdg, speed;             /* world heading (radians), m/s */
    float dist_td;                /* on final: metres to touchdown */
    int go_around;                /* climbing away after a go-around */
} TrafficJet;
int traffic_jet(int i, TrafficJet *out);   /* 0 when that jet isn't there */
/* the jet using the runway (taking off, on final or rolling out), or -1 */
int traffic_runway_user(void);
/* the tower gives you the runway: the others hold short and arrivals wait for secs */
void traffic_give_way(float secs);
float traffic_giving_way(void);

/* for the tests: how many jets, trucks and people are out now */
int traffic_count_jets(int state);        /* -1: all that are drawn */
int traffic_count_trucks(void);
int traffic_count_people(void);
/* truck i (0..4): where it is and how fast it goes; 0 if there is none */
int traffic_truck(int i, double *x, double *z, float *speed);
/* jump everything forward (seconds) in quick steps, for the tests */
void traffic_skip(float secs);
/* for the tests: send jet i straight into a state now (TJ_FINAL, TJ_ROLL, TJ_TAXI_IN ...) */
void traffic_force(int i, int state);
/* where the turn-offs from the runway to the taxiway are, along the runway (m), for a runway this long */
int traffic_exits(float len, float *out, int max);

#endif
