/* model.h - the 3D planes (the A-10 and the F/A-18E), and the people walking around */
#ifndef MODEL_H
#define MODEL_H

#include "mesh.h"
#include "sim.h"

typedef struct {
    int built;
    Mesh fus;          /* fuselage and tail */
    Mesh glass;        /* passenger windows (textured) */
    Mesh wing;         /* wings and engines: also seen from the cockpit */
    Mesh prop;         /* one propeller, centred, turning about z */
    Mesh disc;         /* a spinning propeller blur */
    Mesh gear;         /* wheels that fold away (drawn moved up as they retract) */
    Mesh ail[2], flap[2], elev, rud, rud2;
    float ail_hinge[2][3], flap_hinge[2][3], elev_hinge[3], rud_hinge[3], rud2_hinge[3];
    Mesh canopy;       /* the bubble canopy, hinged at the back (empty if the plane has none) */
    float canopy_hinge[3];
    Mesh gun;          /* the GAU-8's barrels (empty on the simple far-away model) */
    float gun_hinge[3];
    Mesh hook;         /* the F/A-18E's tailhook (empty on other planes) */
    float hook_hinge[3];
    Mesh fus_empty;    /* the Apache without its pilot in the back seat (you're outside, or climbing in) */
    Mesh rotor, trotor, rotor_disc, fus_in;   /* the Apache's main and tail rotors, and the main rotor's blur */
    float rotor_hub[3], trotor_hub[3], gun_pivot[3];
    Mesh pylons;       /* the 11 weapon pylons (on the simple model they are part of the wing) */
    int has_stores;    /* 1 = weapons are drawn on the hardpoints */
    int nprops;
    float prop_pos[4][3];
    float prop_r;
    float span, wing_y;
    float light_tip[2][3], light_tail[3], light_top[3], light_bottom[3], light_land[3];
    /* cabin */
    Mesh cab_floor, cab_wall, cab_plain, cab_seat;
    int nseats;
    float (*seat)[3];  /* where each passenger sits (plane space, hip height) */
    float cab_floor_y, cab_eye_h, cab_half_w;
} PlaneModel;

const PlaneModel *model_plane(int type);
/* the simple model, drawn when the plane is far from the camera */
const PlaneModel *model_plane_far(int type);
/* the mesh of a weapon or pod (STORE_* from a10_data.h), hanging from its (0,0,0) */
const Mesh *model_store(int store);
/* draw the plane; inside = 1 draws only what you see from the cockpit (wings, engines, props) */
void model_draw_plane(const Aircraft *a, const Xform *xf, int inside, float time);
/* outside lights: navigation, beacon, strobes, landing light */
void model_draw_lights(const Aircraft *a, const Xform *xf, float time);
/* past this distance (m) planes use the simple model; 0 puts back the usual 140 m (traffic.c draws its jets simpler) */
void model_set_far_dist(float d);
/* the cabin from inside, with passengers in the first pax seats */
void model_draw_cabin(const Aircraft *a, const Xform *xf, int pax, double eye_z);
/* a little person standing (walk = animation phase) at a world place */
void model_draw_person(double x, double y, double z, float heading, float walk, u32 shirt);
/* a glowing dot at a world place (lights), size in metres */
void model_glow(double x, double y, double z, float size, int r, int g, int b);

/* 1 = the canopy has been blown off (an ejection): it isn't drawn on the jet */
void model_set_canopy_gone(int gone);
int model_canopy_gone(void);
/* where the Apache's 30 mm turret points: turned right (+) and lifted (+), radians from straight ahead */
void model_set_turret(float az, float el);
/* how far the GAU-8's barrels have turned (radians) */
void model_set_gun_spin(float a);

/* ---- boarding the A-10: the ladder, the pilot climbing it, and strapping in ---- */
/* how far the boarding ladder is out: 0 put away in the side of the nose .. 1 all the way down */
void model_set_ladder(float t);
/* the ladder all the way out, in the plane's space: a point s metres up from its foot (on the
 * middle of the rungs), its up direction, and the way it faces (away from the plane) */
void model_ladder_point(float s, float *p);
void model_ladder_dirs(float *up, float *out);
float model_ladder_length(void);

/* the way up into each aircraft (plane space): a climb from foot, along up, len metres to where the
 * feet step off (the A-10's and F-18's ladders, the Apache's footholds), facing the plane (out points
 * away from it); then a few steps across the plane to the cockpit (the F-18's LEX) */
typedef struct {
    float foot[3], up[3], out[3], len;
    float side;               /* -1 the climb is on the left, +1 on the right */
    int nwalk;
    float walk[3][3];         /* where the feet go after the climb, before the sill */
    int lowered;              /* 1: a ladder that comes down first (0: footholds always there) */
} BoardRoute;
void model_board_route(int type, BoardRoute *r);
/* this aircraft is drawn with its pilot's seat empty (the Apache's crew are part of its model) */
void model_set_empty_seat(const Aircraft *a);
const Aircraft *model_empty_seat(void);

/* the pilot, drawn in the plane's space. pos is the feet (the hips are 0.85 m above),
 * yaw turns about up (0 faces forward, + to the right), lean tips the body (- forward),
 * arm and leg swing about the shoulders and hips (0 hanging down, + forward and up) */
typedef struct {
    float pos[3];
    float yaw, lean;
    float arm[2], leg[2];   /* [0] left, [1] right */
    int first_person;       /* leave the head off, because the camera is in it */
} PilotPose;
void model_draw_pilot(const Xform *plane, const PilotPose *p);
/* the pose of the pilot sitting in the seat, strapped in (plane space) */
void model_seated_pose(PilotPose *p);
/* the same, moved so its eyes are at eye (plane space): a seat in another aircraft */
void model_seated_pose_at(PilotPose *p, const float *eye);
/* the helmet's colours, from the Base Exchange (stripe 0 = none) */
void model_set_helmet(u32 shell, u32 stripe);
/* nose art, from the Base Exchange: ART_H rows of ART_W letters (store.h), or NULL for none */
void model_set_nose_art(const char *const *rows);
/* draw the nose art on a jet (your own: the caller decides); nothing far away or with no art chosen */
int model_nose_art_tris(void);   /* the painted nose art last drawn, for the tests (-1: none) */
void model_draw_nose_art(const Aircraft *a, const Xform *xf);
/* where the pilot's eyes are (in the frame the pose is in), fwd metres in front of the face's middle */
void model_pilot_eye(const PilotPose *p, float fwd, float *eye);
#define PILOT_EYE_FWD 0.16f

/* the pilot's own body seen from the seat while strapping in: t goes 0..1 through
 * the left and right lap belts, then the left and right shoulder straps */
void model_draw_harness(const Xform *plane, float t);

#endif
