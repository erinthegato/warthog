/* hmcs.h - the helmet sight (HMCS): a small sight on the visor, drawn wherever the pilot looks.
 * It boxes the enemy vehicles it knows about, and lets the pilot hand a vehicle or a spot on the
 * ground to the targeting pod and the weapons just by looking at it and pressing MARK (the thumb
 * menu, or square / the lock button while armed).
 * It is switched on and off on the HMCS panel at the back of the right console, next to the night
 * vision switch. Like the real one it blanks while the pilot looks down into the cockpit, and
 * while the pilot looks at the front HUD, so it never covers the HUD's symbols. */
#ifndef HMCS_H
#define HMCS_H

void hmcs_reset(void);
int hmcs_power(void);          /* the switch is on and there is DC power (in the A-10) */
int hmcs_on(void);             /* powered, in the cockpit view and looking out: it draws */
void hmcs_update(float dt);    /* what the sight is on */
int hmcs_aim(void);            /* the enemy under the sight, or -1 */
int hmcs_off_nose(void);       /* the pilot looks well away from where the nose points */
/* hand what the sight is on to the pod and the weapons; 1 if it marked something */
int hmcs_mark(void);
void hmcs_draw(void);          /* the visor's symbols (960 x 544 screen) */

#endif
