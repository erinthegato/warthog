/* migs.h - enemy fighters (MiGs of the made-up Kessar Pact) and your AIM-9 heat-seekers.
 *
 * A pair of MiGs flies in from the enemy side, closes on you, fires heat-seeking missiles from a
 * few kilometres out and its cannon from close behind, then runs out of fuel and goes home.
 * You fight back with the gun or the AIM-9s on the wing-tip rails: choose AIM-9 with Triangle,
 * put the MiG inside the seeker circle until the growl turns into a steady tone, and press O.
 * MiGs drop flares against your missiles; your own flares go out by themselves against theirs.
 * A pair splits to come at you from two sides, and a MiG with you on its tail breaks hard.
 * Enemy attack helicopters fly low over the battle and turn to shoot at you when you come in low. */
#ifndef MIGS_H
#define MIGS_H

#define MAX_MIGS 6              /* MiGs and enemy helicopters together */

void migs_seed(uint32_t s);          /* the robot tests: the same dice every run */
void migs_reset(void);                 /* none in the air (a new game, a new jet) */
/* n MiGs in a loose pair at (x, z), flying on heading hdg (radians, 0 = north). Returns how many */
int migs_spawn(int n, double x, double z, float hdg);
/* n enemy attack helicopters at (x, z), low, heading for the spot (hx, hz) to hunt there. Returns how many */
int migs_spawn_helos(int n, double x, double z, double hx, double hz);
int migs_helos_alive(void);            /* enemy helicopters still flying (and not leaving) */
int migs_is_helo(int i);               /* the tests: MiG slot i is a helicopter */
int migs_state(int i);                 /* the tests: MG_* state of slot i (2 attack, 4 breaking) */
int migs_test_rounds(int i);           /* the tests: cannon rounds slot i has left */
/* practice: two MiGs about 14 km in front of you, coming at you. Returns how many */
int migs_practice(void);
void migs_update(float dt);
void migs_draw(void);
void migs_hud(int cockpit);
void migs_sounds(float *want, float *pitch);   /* the MiGs' engines and the AIM-9's growl and tone */

int migs_alive(void);                  /* MiGs still flying (and not leaving) */
int migs_active(void);                 /* MiGs in the air at all, leaving or not */
int migs_kills(void);                  /* MiGs you shot down since migs_kills_reset */
void migs_kills_reset(void);
/* where MiG i is (p: x, y, z) and how fast it moves; its state (0 off). For the tests */
int migs_friend_kill(int i, const char *by);   /* Lion flight shot it down (not your kill); 0 if it wasn't flying */
int migs_info(int i, double *p, float *v);
/* the tests: put MiG i here, flying on heading hdg, in a state (1 inbound, 2 attacking, 3 running out, 5 leaving) */
void migs_test_place(int i, double x, double y, double z, float hdg, int state);
void migs_test_flares(int i, int n);
const char *migs_msg(void);            /* a new radio call about the MiGs, or NULL */
const char *migs_callsign(void);       /* what Magic calls you: Warthog (A-10), Rhino (F/A-18E), Gunfighter (Apache) */
int migs_sees(int i);                  /* MiG i has you in sight (always, unless you fly the Apache) */

/* your gun: a batch of n rounds flying from p0 to p1 this step. Returns 1 if it hit a MiG */
int migs_gun_hit(const double *p0, const double *p1, int n);
/* the AIM-9 seeker: 0 not looking (no AIM-9 chosen, safe), 1 growling (searching), 2 tone (locked) */
int migs_seeker(void);
/* fire an AIM-9 from (x, y, z) at the MiG the seeker has. Returns 1 if it went */
int migs_fire_aim9(double x, double y, double z);
int migs_aim9_flying(void);            /* your AIM-9s in the air */

#endif
