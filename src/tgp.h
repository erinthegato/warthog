/* the targeting pod (Litening style) under the right wing: a zoomable heat camera on a side screen,
 * its eye on the pod itself, turning on a gimbal with stops (not above the wing, not far behind).
 * It looks at a point on the ground (it stays on that spot as the jet flies), can lock onto a
 * vehicle and follow it, finds hidden targets it looks at closely, and shines the laser that
 * guides GBU-12s (by itself while a bomb falls). */
#ifndef TGP_H
#define TGP_H

#include "r3d.h"

enum { TGP_WIDE, TGP_NAR, TGP_ZOOM, TGP_FOVS };

void tgp_reset(void);               /* a new flight */
void tgp_update(float dt);
int tgp_have(void);                 /* the jet carries a pod */
void tgp_slew(float dx, float dy);  /* turn it: fractions of the picture's width (+x right, +y down) */
void tgp_tap(float u, float v);     /* tapped the picture at u, v (-1..1 across, the same scale down) */
void tgp_track_toggle(void);        /* lock the vehicle in the cross, or let go (looks at the ground) */
void tgp_bore(void);                /* look where the nose points again */
void tgp_cue_point(const double *p); /* look at this spot on the ground (the helmet sight's mark) */
void tgp_set_fov(int f);
int tgp_fov_idx(void);
float tgp_fov(void);                /* across the picture, radians */
void tgp_laser_toggle(void);
int tgp_laser_armed(void);
int tgp_lasing(void);               /* the laser is on now */
int tgp_masked(void);               /* the wing or the ground is in the way */
int tgp_track(void);                /* vehicle it follows, or -1 */
void tgp_point(double *p);          /* where it looks (x y z) */
float tgp_range(void);              /* metres from the jet to that point */
int tgp_spot(double *p);            /* the laser spot (for a GBU-12), or 0 when there is none */
/* the live picture: with a Maverick or a GBU-12 picked, the pod's screen shows the real view */
int tgp_live_weapon(void);
/* the camera for the live picture. frac: how much of the screen's width the picture fills */
void tgp_camera(R3DCam *c, float frac);
/* where the fine ground is laid out for the pod's picture (the spot it looks at), and how far to
   push the fog out (see scene_set_focus) */
void tgp_focus(double *x, double *z, float *fog_add);
/* where the pod points on the jet: az right of the nose, el above the wing (radians); 1 at a stop */
int tgp_gimbal(float *az, float *el);
int tgp_at_limit(void);
/* where a point shows in the picture: u, v in -1..1 across (the same scale down); 0 if behind */
int tgp_project(double x, double y, double z, float *u, float *v, float *dist);

#endif
