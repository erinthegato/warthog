/* replay.h - watch your last sortie back from outside cameras.
 *
 * While a campaign sortie flies, the jet is written down ten times a second: where it is, which way
 * it points, the gear, flaps, speed brakes, canopy, what still hangs on the pylons and whether the
 * gun is firing. So are the things flying around it (bombs, rockets, missiles, MiGs, your wingman,
 * the helicopters) and the moments that matter (blasts, kills, hits on you). A long sortie keeps
 * fitting: when the record fills up, every second sample is dropped and it goes on at half the rate.
 *
 * The debrief (Square) and the pause menu (parked, between sorties) play it back: X pauses,
 * left and right jump 10 seconds, up and down change the speed, Square changes the camera,
 * the right stick turns the orbit camera, and Circle goes back. The record lives until the next
 * sortie starts or the game closes; it isn't saved. */
#ifndef REPLAY_H
#define REPLAY_H

#include "platform.h"
#include "sim.h"

/* something flying, as written down and drawn back */
enum { RO_MIG, RO_AIM9, RO_MK82, RO_GBU12, RO_ROCKET, RO_MAVERICK, RO_ENEMY_MISSILE, RO_WINGMAN, RO_HELO, RO_STRIKE, RO_SEAT, RO_TANKER, RO_KINDS };
typedef struct {
    int kind, id;
    double x, y, z;
    float hdg, pitch, bank;
} RObj;

/* the moments: a blast (what: the weapon), a kill (what: the target kind, or RK_MIG), a hit on you */
enum { RE_BOOM, RE_KILL, RE_HIT };
#define RK_MIG 100
#define RK_HELO 101

void replay_begin(void);               /* a sortie starts: forget the old record and start a new one */
void replay_end(void);                 /* stop writing (the debrief, a lost jet, a sortie called off) */
void replay_tick(float dt);            /* while flying: write a sample when it's time */
void replay_event(int kind, int what, double x, double y, double z);
int replay_recording(void);
int replay_available(void);            /* there is a sortie to watch */
float replay_length(void);             /* seconds */

/* watching: back is the mode to go back to (M_DEBRIEF or M_PAUSE) */
void replay_play(int back);
void replay_update(const Input *in, float dt);
void replay_seek(float t);
float replay_time(void);
int replay_paused(void);
float replay_speed(void);
Aircraft *replay_plane(void);          /* the jet as it was at the replay's time (drawn and followed) */
int replay_watching(void);             /* the 3D view shows the replay */
void replay_draw(void);                /* the things flying, the blasts, the gun */
void replay_ui(void);                  /* the time bar and the buttons */
int replay_alive_then(double x, double z);   /* a target here was still whole at this point of the replay */

/* filled in by weapons.c and migs.c: what's in the air now, and how to draw it back */
int weapons_replay_objs(RObj *out, int max);
void weapons_replay_draw(const RObj *o, float time);
int migs_replay_objs(RObj *out, int max);
void migs_replay_draw(const RObj *o, float time);

/* the tests */
int replay_frames(void);
float replay_step(void);
int replay_objects_at(float t, RObj *out, int max);
int replay_events(void);
int replay_kills(void);

#endif
