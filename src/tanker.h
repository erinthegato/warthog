/* tanker.h - air refuelling from Shell 1, a KC-135-style tanker.
 *
 * Ask Magic for a tanker on the radio (Magic > Request tanker) and Shell 1 turns up a few kilometres
 * in front of you at your height, flying your way. Close in behind it, slow to its speed and fly into
 * the box under the boom: the HUD tells you which way to go (UP, DOWN, FWD, BACK, LEFT, RIGHT) and
 * so do the two light bars under the tanker. Hold still there for a moment and the boom operator
 * flies the boom into the receptacle on your nose. Fuel flows while you stay on the boom; move too
 * far or too fast and it comes out by itself (a disconnect). Nothing here is saved. */
#ifndef TANKER_H
#define TANKER_H

/* how far along you are with the tanker */
enum { TK_OFF, TK_FAR, TK_NEAR, TK_PRE, TK_CONTACT };

void tanker_reset(void);               /* no tanker (a new game, a new jet) */
/* Magic sends a tanker: 0 if it can't (you are on the ground), 1 a new one, 2 it was already up */
int tanker_call(void);
/* the tests and the lesson: Shell 1 at (x, y, z) flying on heading hdg (radians) */
void tanker_place(double x, double y, double z, float hdg);
void tanker_update(float dt);
void tanker_draw(void);
void tanker_draw_at(double x, double y, double z, float hdg);   /* the replay */
void tanker_hud(int cockpit);
void tanker_sounds(float *want, float *pitch);

int tanker_state(void);                /* TK_* */
float tanker_given(void);              /* kg of fuel it has given you since it came */
int tanker_contacts(void);             /* how many times the boom has gone in */
int tanker_disconnects(void);          /* how many times it has come out */
/* where Shell 1 is (p: x, y, z), its velocity and heading. 0 if there is no tanker */
int tanker_info(double *p, float *v, float *hdg);
/* the tests: where the jet's middle should be for contact, with the jet as it is turned now */
int tanker_contact_spot(double *p);

#endif
