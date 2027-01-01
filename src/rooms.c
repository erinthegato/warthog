/* Rooms you can walk into. Far away the ops building, the mess hall and the hangar are the plain
 * boxes scene.c draws; once the camera comes within a few dozen metres they are drawn here instead,
 * as walls (two thin layers: the outside lit by the sun, the inside by the lamps) with a door gap,
 * a floor, a ceiling, furniture and a few people. Everything is a box: a room costs a couple of
 * hundred quads, and only the rooms near you are drawn. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "rooms.h"
#include "game.h"
#include "scene.h"
#include "model.h"
#include "tex.h"
#include "sim.h"
#include "crew.h"
#include "campaign.h"
#include "a10_data.h"

#define WALL 0.3f      /* wall thickness: two layers of 0.15 */

/* the shape of each room: its door on the -across side, its ceiling and its colours */
typedef struct {
    int kind;
    float door_w, door_h, ceil_h;
    int out_tex;          /* outside of the walls (-1 = plain out_col) */
    u32 out_col, front_col;   /* front_col: the face with the door, when it is plain */
    float tex_m;
    int roof;             /* draw a roof slab (the mess hall's comes from scene.c) */
    u32 wall_col, floor_col, ceil_col;
} RoomShape;

static const RoomShape SHAPES[] = {
    {BB_HQ, 2.4f, 2.6f, 4.0f, T_BRICK, 0, 0, 4, 1, RGB(205, 200, 185), RGB(104, 106, 102), RGB(225, 225, 215)},
    {BB_MESS, 2.0f, 2.4f, 3.6f, -1, RGB(196, 186, 160), RGB(196, 186, 160), 4, 0, RGB(226, 214, 178), RGB(150, 118, 88), RGB(232, 230, 220)},
    {BB_HANGAR, 30.0f, 11.0f, 0, T_HANGAR, 0, RGB(150, 155, 160), 8, 1, RGB(168, 170, 172), RGB(140, 140, 135), RGB(118, 120, 124)},
    {BB_BARRACKS, 1.5f, 2.3f, 3.2f, -1, RGB(186, 168, 126), RGB(186, 168, 126), 4, 0, RGB(214, 206, 180), RGB(116, 100, 80), RGB(226, 224, 214)},
    {BB_STORE, 1.8f, 2.4f, 3.4f, -1, RGB(168, 178, 186), RGB(168, 178, 186), 4, 0, RGB(222, 226, 228), RGB(118, 122, 130), RGB(236, 236, 232)},
};
#define NSHAPES (int)(sizeof SHAPES / sizeof SHAPES[0])

/* furniture, in metres from the building's middle (da along, dc across) */
typedef struct {
    int kind;
    float da, dc, la, wc, y0, h;
    u32 col;
    int solid;            /* 1 = in the way when walking, 2 = in the way but not drawn */
} Piece;

#define WOOD RGB(98, 72, 52)
#define STEEL RGB(172, 172, 178)
static const Piece PIECES[] = {
    /* ---- ops building: the briefing room ---- */
    /* the screen on the far wall, with the map of the front on it */
    {BB_HQ, 0, 8.55f, 7.0f, 0.15f, 0.9f, 2.6f, RGB(38, 38, 44), 0},
    {BB_HQ, 0, 8.45f, 6.6f, 0.08f, 1.05f, 2.3f, RGB(58, 96, 140), 0},
    {BB_HQ, -1.6f, 8.40f, 2.6f, 0.04f, 1.3f, 1.4f, RGB(80, 128, 84), 0},
    {BB_HQ, 1.7f, 8.40f, 2.4f, 0.04f, 1.6f, 1.2f, RGB(150, 120, 80), 0},
    {BB_HQ, 0.1f, 8.38f, 0.12f, 0.04f, 1.15f, 2.1f, RGB(220, 60, 50), 0},      /* the front line */
    /* the podium */
    {BB_HQ, -4.5f, 6.3f, 0.8f, 0.6f, 0, 1.15f, WOOD, 1},
    /* benches in two blocks with an aisle up the middle: seats and backs */
#define BENCH(DA, DC) {BB_HQ, DA, DC, 5.0f, 0.45f, 0, 0.45f, WOOD, 1}, {BB_HQ, DA, (DC) - 0.2f, 5.0f, 0.08f, 0.45f, 0.5f, WOOD, 0}
    BENCH(-3.6f, -4.6f), BENCH(3.6f, -4.6f), BENCH(-3.6f, -2.6f), BENCH(3.6f, -2.6f),
    BENCH(-3.6f, -0.6f), BENCH(3.6f, -0.6f), BENCH(-3.6f, 1.4f), BENCH(3.6f, 1.4f),
#undef BENCH
    /* the map table, and the board of the war on the wall behind it */
    {BB_HQ, -12, -0.5f, 3.2f, 2.0f, 0, 0.9f, WOOD, 1},
    {BB_HQ, -12, -0.5f, 3.0f, 1.8f, 0.9f, 0.03f, RGB(96, 140, 92), 0},
    {BB_HQ, -12.4f, -0.2f, 0.8f, 0.6f, 0.93f, 0.02f, RGB(200, 70, 60), 0},
    {BB_HQ, -11.3f, -0.9f, 0.6f, 0.5f, 0.93f, 0.02f, RGB(70, 90, 190), 0},
    {BB_HQ, -17.6f, 0, 0.08f, 5.0f, 1.0f, 1.8f, RGB(84, 118, 150), 0},
    {BB_HQ, -17.55f, 0.4f, 0.04f, 0.1f, 1.1f, 1.6f, RGB(220, 60, 50), 0},
    {BB_HQ, -17.55f, -1.3f, 0.04f, 1.6f, 1.3f, 0.9f, RGB(96, 140, 92), 0},
    /* the duty desk, a filing cabinet and the flags */
    {BB_HQ, 12, 5.0f, 2.4f, 1.0f, 0, 0.8f, WOOD, 1},
    {BB_HQ, 15.5f, 7.8f, 0.8f, 0.7f, 0, 1.4f, RGB(110, 116, 110), 1},
    {BB_HQ, 9.0f, 8.2f, 0.06f, 0.06f, 0, 2.3f, RGB(200, 190, 140), 1},
    {BB_HQ, 9.0f, 8.2f, 0.9f, 0.03f, 1.6f, 0.6f, RGB(60, 90, 160), 0},
    /* ---- mess hall ---- */
    /* the counter with the food on it, the shelves behind */
    {BB_MESS, 0, 9.2f, 10.0f, 0.8f, 0, 1.0f, STEEL, 1},
    {BB_MESS, -3, 9.2f, 1.6f, 0.5f, 1.0f, 0.12f, RGB(200, 140, 60), 0},
    {BB_MESS, -1, 9.2f, 1.6f, 0.5f, 1.0f, 0.12f, RGB(110, 160, 70), 0},
    {BB_MESS, 1, 9.2f, 1.6f, 0.5f, 1.0f, 0.12f, RGB(230, 220, 190), 0},
    {BB_MESS, 3, 9.2f, 1.6f, 0.5f, 1.0f, 0.12f, RGB(180, 70, 50), 0},
    {BB_MESS, 0, 11.4f, 8.0f, 0.5f, 0, 2.0f, RGB(150, 150, 150), 1},
    /* tables with a bench on each side */
#define TABLE(DA, DC) {BB_MESS, DA, DC, 5.0f, 1.0f, 0, 0.75f, STEEL, 1}, \
                      {BB_MESS, DA, (DC) - 0.85f, 5.0f, 0.35f, 0, 0.45f, WOOD, 1}, \
                      {BB_MESS, DA, (DC) + 0.85f, 5.0f, 0.35f, 0, 0.45f, WOOD, 1}
    TABLE(-4.6f, -7.0f), TABLE(4.6f, -7.0f), TABLE(-4.6f, -3.5f), TABLE(4.6f, -3.5f), TABLE(-4.6f, 0), TABLE(4.6f, 0),
#undef TABLE
    /* the news board by the door */
    {BB_MESS, 5.5f, -11.6f, 2.2f, 0.08f, 1.0f, 1.3f, RGB(170, 128, 80), 0},
    {BB_MESS, 4.9f, -11.55f, 0.6f, 0.04f, 1.5f, 0.6f, RGB(240, 240, 230), 0},
    {BB_MESS, 5.9f, -11.55f, 0.7f, 0.04f, 1.2f, 0.8f, RGB(240, 236, 200), 0},
    /* ---- hangar ---- */
    /* the spare jet (drawn as the model; only its body and wings are in the way) */
    {BB_HANGAR, 0, 1.0f, 2.0f, 15.0f, 0, 3.0f, 0, 2},
    {BB_HANGAR, 0, 1.2f, 17.0f, 2.4f, 0, 1.6f, 0, 2},
    /* a workbench, tool chests, the crew chief's desk */
    {BB_HANGAR, -14, 14.8f, 4.0f, 0.9f, 0, 0.95f, WOOD, 1},
    {BB_HANGAR, -18, 14.8f, 1.2f, 0.7f, 0, 1.1f, RGB(190, 50, 40), 1},
    {BB_HANGAR, -10.4f, 14.8f, 1.2f, 0.7f, 0, 1.1f, RGB(190, 50, 40), 1},
    {BB_HANGAR, 15, 12.5f, 2.2f, 1.0f, 0, 0.8f, RGB(110, 116, 110), 1},
    /* bombs on a cart, waiting to go on */
    {BB_HANGAR, 12, -6.0f, 1.2f, 3.0f, 0, 0.5f, RGB(210, 190, 40), 1},
    {BB_HANGAR, 11.8f, -6.0f, 0.36f, 2.4f, 0.5f, 0.36f, RGB(80, 96, 70), 0},
    {BB_HANGAR, 12.3f, -6.0f, 0.36f, 2.4f, 0.5f, 0.36f, RGB(80, 96, 70), 0},
    /* ---- barracks: the bunk bay by the door, your own room at the back ---- */
    /* the wall between them, with a doorway in the middle */
    {BB_BARRACKS, -3.2f, 8.0f, 5.0f, 0.15f, 0, 3.05f, RGB(214, 206, 180), 1},
    {BB_BARRACKS, 3.2f, 8.0f, 5.0f, 0.15f, 0, 3.05f, RGB(214, 206, 180), 1},
    {BB_BARRACKS, 0, 8.0f, 1.4f, 0.15f, 2.2f, 0.85f, RGB(214, 206, 180), 0},
    {BB_BARRACKS, 1.0f, 7.9f, 0.4f, 0.04f, 1.5f, 0.18f, RGB(200, 170, 80), 0},     /* your name plate */
    /* bunk beds along both side walls, each with a foot locker */
#define BUNK(S, DC) {BB_BARRACKS, (S) * 4.75f, DC, 1.9f, 0.9f, 0, 0.45f, RGB(78, 92, 62), 1}, \
                    {BB_BARRACKS, (S) * 4.75f, DC, 1.9f, 0.9f, 1.3f, 0.25f, RGB(78, 92, 62), 0}, \
                    {BB_BARRACKS, (S) * 5.62f, DC, 0.1f, 0.9f, 0, 1.75f, STEEL, 0}, \
                    {BB_BARRACKS, (S) * 3.84f, DC, 0.08f, 0.9f, 0, 1.6f, STEEL, 0}, \
                    {BB_BARRACKS, (S) * 3.5f, DC, 0.5f, 0.7f, 0, 0.42f, RGB(96, 108, 84), 1}
    BUNK(-1, -15.5f), BUNK(1, -15.5f), BUNK(-1, -11.0f), BUNK(1, -11.0f), BUNK(-1, -6.5f), BUNK(1, -6.5f),
    BUNK(-1, -2.0f), BUNK(1, -2.0f), BUNK(-1, 2.5f), BUNK(1, 2.5f),
#undef BUNK
    /* your room: the bed, a pillow, the locker, a desk and chair, a rug and a picture of a Warthog */
    {BB_BARRACKS, -4.75f, 16.5f, 2.0f, 1.0f, 0, 0.5f, RGB(60, 78, 124), 1},
    {BB_BARRACKS, -5.35f, 16.5f, 0.5f, 0.7f, 0.5f, 0.12f, RGB(236, 236, 228), 0},
    {BB_BARRACKS, -5.65f, 16.5f, 0.1f, 1.0f, 0, 1.0f, WOOD, 0},
    {BB_BARRACKS, 5.25f, 18.9f, 0.8f, 1.0f, 0, 1.95f, RGB(96, 108, 90), 1},
    {BB_BARRACKS, 4.83f, 18.9f, 0.04f, 0.04f, 0.9f, 0.3f, RGB(40, 40, 40), 0},
    {BB_BARRACKS, 5.1f, 13.0f, 0.9f, 1.6f, 0, 0.75f, WOOD, 1},
    {BB_BARRACKS, 5.15f, 13.4f, 0.25f, 0.25f, 0.75f, 0.35f, RGB(230, 210, 140), 0},
    {BB_BARRACKS, 4.25f, 12.8f, 0.45f, 0.45f, 0, 0.45f, RGB(70, 70, 76), 1},
    {BB_BARRACKS, -0.5f, 14.5f, 2.6f, 3.2f, 0, 0.02f, RGB(140, 62, 52), 0},
    {BB_BARRACKS, 0, 19.62f, 1.4f, 0.04f, 1.3f, 0.9f, RGB(60, 66, 70), 0},
    {BB_BARRACKS, 0, 19.58f, 1.0f, 0.04f, 1.55f, 0.18f, RGB(120, 124, 120), 0},
    /* ---- the Base Exchange: a counter, helmets on the cabinet behind it, nose art on the walls ---- */
    {BB_STORE, 0, 2.6f, 8.0f, 0.8f, 0, 1.0f, WOOD, 1},
    {BB_STORE, 0, 2.6f, 8.2f, 0.9f, 1.0f, 0.05f, RGB(200, 196, 186), 0},
    {BB_STORE, -2.5f, 2.75f, 0.5f, 0.4f, 1.05f, 0.3f, RGB(50, 50, 56), 0},      /* the till */
    {BB_STORE, 0, 6.35f, 10.0f, 0.6f, 0, 0.9f, WOOD, 1},
    {BB_STORE, 0, 6.5f, 10.0f, 0.3f, 1.75f, 0.05f, WOOD, 0},                   /* a shelf above */
    {BB_STORE, -5.0f, 6.5f, 0.08f, 0.3f, 0.9f, 0.9f, WOOD, 0},
    {BB_STORE, 5.0f, 6.5f, 0.08f, 0.3f, 0.9f, 0.9f, WOOD, 0},
    /* the eight helmets, in the colours on sale (store.c), each with its dark visor */
#define HELM(DA, COL) {BB_STORE, DA, 6.35f, 0.28f, 0.28f, 0.9f, 0.28f, COL, 0}, {BB_STORE, DA, 6.2f, 0.2f, 0.04f, 0.98f, 0.1f, RGB(34, 36, 46), 0}
    HELM(-4.2f, RGB(204, 206, 200)), HELM(-3.0f, RGB(98, 106, 66)), HELM(-1.8f, RGB(196, 172, 124)), HELM(-0.6f, RGB(40, 42, 46)),
    HELM(0.6f, RGB(176, 40, 36)), HELM(1.8f, RGB(86, 146, 206)), HELM(3.0f, RGB(222, 138, 34)), HELM(4.2f, RGB(214, 172, 60)),
#undef HELM
    /* a stand by the door with the gold helmet on it */
    {BB_STORE, 0, -2.2f, 0.6f, 0.6f, 0, 1.1f, STEEL, 1},
    {BB_STORE, 0, -2.2f, 0.28f, 0.28f, 1.1f, 0.28f, RGB(214, 172, 60), 0},
    {BB_STORE, 0, -2.35f, 0.2f, 0.04f, 1.18f, 0.1f, RGB(34, 36, 46), 0},
    /* nose art posters: a shark mouth and a checkered nose on one wall, a lightning bolt and flames on the other */
    {BB_STORE, -8.62f, -2.5f, 0.04f, 2.0f, 1.2f, 1.2f, RGB(150, 156, 160), 0},
    {BB_STORE, -8.6f, -2.5f, 0.04f, 1.6f, 1.45f, 0.5f, RGB(186, 32, 30), 0},
    {BB_STORE, -8.58f, -2.5f, 0.04f, 1.4f, 1.62f, 0.12f, RGB(236, 236, 230), 0},
    {BB_STORE, -8.62f, 1.0f, 0.04f, 2.0f, 1.2f, 1.2f, RGB(236, 196, 36), 0},
    {BB_STORE, -8.6f, 0.6f, 0.04f, 0.4f, 1.3f, 1.0f, RGB(22, 22, 24), 0},
    {BB_STORE, -8.6f, 1.4f, 0.04f, 0.4f, 1.3f, 1.0f, RGB(22, 22, 24), 0},
    {BB_STORE, 8.62f, -2.5f, 0.04f, 2.0f, 1.2f, 1.2f, RGB(30, 58, 140), 0},
    {BB_STORE, 8.6f, -2.5f, 0.04f, 1.5f, 1.65f, 0.2f, RGB(236, 196, 36), 0},
    {BB_STORE, 8.58f, -2.2f, 0.04f, 0.5f, 1.45f, 0.25f, RGB(236, 196, 36), 0},
    {BB_STORE, 8.62f, 1.0f, 0.04f, 2.0f, 1.2f, 1.2f, RGB(60, 62, 66), 0},
    {BB_STORE, 8.6f, 0.8f, 0.04f, 1.4f, 1.3f, 0.4f, RGB(232, 118, 24), 0},
    {BB_STORE, 8.58f, 0.6f, 0.04f, 0.9f, 1.4f, 0.2f, RGB(236, 196, 36), 0},
};
#define NPIECES (int)(sizeof PIECES / sizeof PIECES[0])

/* people: where they stand (or sit, lower), which way they look */
typedef struct {
    int kind;
    float da, dc, sit, face;   /* face: 0 +across, 1 -across, 2 +along, 3 -along */
    u32 shirt;
} Body;
#define BLUE RGB(50, 90, 170)
#define GREEN RGB(60, 140, 80)
#define RED RGB(200, 60, 50)
#define YELLOW RGB(220, 200, 80)
static const Body BODIES[] = {
    {BB_HQ, -4.5f, 7.1f, 0, 1, BLUE},       /* the briefing officer at the podium */
    {BB_HQ, -2.5f, -2.6f, 0.45f, 0, GREEN}, /* pilots waiting for the briefing */
    {BB_HQ, -4.8f, -2.6f, 0.45f, 0, GREEN},
    {BB_HQ, 3.0f, -0.6f, 0.45f, 0, GREEN},
    {BB_HQ, 5.2f, -4.6f, 0.45f, 0, GREEN},
    {BB_HQ, -12, 1.2f, 0, 1, BLUE},         /* at the map table */
    {BB_HQ, -13.8f, -0.5f, 0, 2, GREEN},
    {BB_HQ, 12, 6.2f, 0, 1, BLUE},          /* the duty officer */
    {BB_MESS, 0.5f, 10.6f, 0, 1, YELLOW},   /* the cook */
    {BB_MESS, -3.0f, -7.85f, 0.45f, 0, GREEN},
    {BB_MESS, -5.6f, -6.15f, 0.45f, 1, BLUE},
    {BB_MESS, 4.0f, -3.5f - 0.85f, 0.45f, 0, RED},
    {BB_MESS, 6.0f, -2.65f, 0.45f, 1, GREEN},
    {BB_MESS, -4.0f, 0.85f, 0.45f, 1, GREEN},
    {BB_MESS, 2.6f, 7.4f, 0, 0, BLUE},      /* in line for food */
    {BB_HANGAR, 15, 13.7f, 0, 1, BLUE},     /* the crew chief */
    {BB_HANGAR, 3.0f, -4.5f, 0, 3, BLUE},   /* mechanics at the jet */
    {BB_HANGAR, -7.0f, 3.0f, 0, 2, RED},
    {BB_HANGAR, -14, 13.8f, 0, 0, BLUE},
    {BB_BARRACKS, -4.4f, -6.5f, 0.45f, 2, GREEN},  /* pilots off duty in the bunk bay */
    {BB_BARRACKS, 0.6f, -3.0f, 0, 1, GREEN},
    {BB_BARRACKS, 4.4f, 2.5f, 0.45f, 3, BLUE},
    {BB_STORE, 0.9f, 3.7f, 0, 1, RED},          /* the clerk behind the counter */
    {BB_STORE, 6.4f, -2.0f, 0, 2, GREEN},       /* a pilot looking at the nose art */
};
#define NBODIES (int)(sizeof BODIES / sizeof BODIES[0])

/* what X does in each room, and where you stand for it */
typedef struct {
    int kind;
    float da, dc, reach;
    int target;
    const char *prompt;
} Spot;
static const Spot SPOTS[] = {
    {BB_HQ, 0, 5.0f, 2.8f, WT_HQ, "X: Briefing - missions"},
    {BB_MESS, 0, 7.6f, 2.4f, WT_MEAL, "X: Get a meal"},
    {BB_HANGAR, 15, 10.9f, 2.4f, WT_CHIEF, "X: Crew chief - your jet"},
    {BB_HQ, -12, -2.6f, 2.4f, WT_MAPTABLE, "X: Map table - world map"},
    {BB_MESS, 5.5f, -10.4f, 2.2f, WT_NEWS, "X: News board"},
    {BB_HQ, 12, 3.6f, 2.2f, WT_RECORD, "X: Duty desk - your record"},
    {BB_BARRACKS, -3.3f, 16.5f, 1.8f, WT_BED, "X: Sleep - end the day and save"},
    {BB_STORE, 0, 1.4f, 2.2f, WT_STORE, "X: Base Exchange - helmets and nose art"},
};
#define NSPOTS (int)(sizeof SPOTS / sizeof SPOTS[0])

static const RoomShape *shape_of(int kind)
{
    for (int i = 0; i < NSHAPES; i++) if (SHAPES[i].kind == kind) return &SHAPES[i];
    return NULL;
}

int rooms_kind(int kind) { return shape_of(kind) != NULL; }

static int find_building(const Airport *a, int kind, AirportBuilding *out)
{
    AirportBuilding b[16];
    int n = airport_buildings(a, b, 16);
    for (int i = 0; i < n; i++) if (b[i].kind == kind) { *out = b[i]; return 1; }
    return 0;
}

/* ------------------------------------------------------------------ which rooms are open */

static Airport g_ap;
static int g_have_ap;
static unsigned g_mask;
static AirportBuilding g_open[8];   /* the buildings drawn as rooms now */
static int g_nopen;

void rooms_prepare(double cam_x, double cam_z)
{
    g_mask = 0;
    g_nopen = 0;
    g_have_ap = airport_at(cam_x, cam_z, &g_ap);
    if (g_have_ap) {
        double al, ac;
        airport_local(&g_ap, cam_x, cam_z, &al, &ac);
        AirportBuilding b[16];
        int n = airport_buildings(&g_ap, b, 16);
        for (int i = 0; i < n; i++) {
            if (!rooms_kind(b[i].kind)) continue;
            double da = fabs(al - b[i].along) - b[i].len / 2, dc = fabs(ac - b[i].across) - b[i].wide / 2;
            if (fmax(da, dc) < 45) {
                g_mask |= 1u << b[i].kind;
                if (g_nopen < 8) g_open[g_nopen++] = b[i];
            }
        }
    }
    scene_open_buildings(g_have_ap ? g_ap.cell : -1, g_mask);
}

int rooms_any_open(void) { return g_nopen > 0; }

int rooms_roof_over(double x, double z)
{
    if (!g_nopen) return 0;
    double al, ac;
    airport_local(&g_ap, x, z, &al, &ac);
    for (int i = 0; i < g_nopen; i++)
        if (fabs(al - g_open[i].along) < g_open[i].len / 2 && fabs(ac - g_open[i].across) < g_open[i].wide / 2) return 1;
    return 0;
}

/* ------------------------------------------------------------------ in the way */

int rooms_solid(const Airport *a, const AirportBuilding *b, double al, double ac, float pad, int car)
{
    double da = al - b->along, dc = ac - b->across;
    float hl = b->len / 2, hw = b->wide / 2;
    if (fabs(da) >= hl + pad || fabs(dc) >= hw + pad) return 0;
    if (b->kind == BB_HQ_PORCH) {
        if (car) return 1;   /* the step up to the porch */
        for (int s = -1; s <= 1; s += 2)
            if (fabs(da - s * (hl - 0.2f)) < 0.125f + pad && fabs(dc + hw - 0.2f) < 0.125f + pad) return 1;
        return 0;
    }
    const RoomShape *r = shape_of(b->kind);
    if (!r) return 1;
    if (car && r->door_w < 6) return 1;   /* people doors: the car stays outside */
    (void)a;
    int inside = fabs(da) < hl - WALL - pad && fabs(dc) < hw - WALL - pad;
    if (!inside) {
        /* in the walls, unless in the door gap of the front wall */
        int in_door = dc < -hw + WALL + pad && fabs(da) < r->door_w / 2 - pad;
        if (!in_door) return 1;
    }
    for (int i = 0; i < NPIECES; i++) {
        const Piece *p = &PIECES[i];
        if (p->kind != b->kind || !p->solid) continue;
        if (fabs(da - p->da) < p->la / 2 + pad && fabs(dc - p->dc) < p->wc / 2 + pad) return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ drawing */

static void wall_box(const AirportBuilding *b, float dc, float da, float wc, float la, float y0, float h, int tex, u32 col, float tex_m, int indoor)
{
    if (wc <= 0.01f || la <= 0.01f || h <= 0.01f) return;
    scene_box(b->across + dc, y0, b->along + da, wc, h, la, tex, tex >= 0 ? T_ROOF : -1, col, tex_m, indoor);
}

static void draw_shell(const AirportBuilding *b, const RoomShape *r)
{
    float hl = b->len / 2, hw = b->wide / 2, h = b->h;
    float ch = r->ceil_h > 0 ? r->ceil_h : h - 0.05f;
    float t = WALL / 2;
    for (int layer = 0; layer < 2; layer++) {
        int in = layer == 1;
        float o = in ? t + t / 2 : t / 2;      /* middle of this layer, in from the outside face */
        float top = in ? ch : h;
        int tex = in ? -1 : r->out_tex;
        u32 col = in ? r->wall_col : r->out_col;
        /* back wall (+across) and front wall run the whole length; the two ends (+-along) fit between */
        float span = in ? b->len - WALL : b->len, ends = b->wide - (in ? 2 * WALL : WALL);
        wall_box(b, hw - o, 0, t, span, 0, top, tex, col, r->tex_m, in);
        wall_box(b, 0, hl - o, ends, t, 0, top, tex, col, r->tex_m, in);
        wall_box(b, 0, -hl + o, ends, t, 0, top, tex, col, r->tex_m, in);
        /* the front, with the door in the middle */
        int ftex = in ? -1 : (r->kind == BB_HANGAR ? -1 : r->out_tex);
        u32 fcol = in ? r->wall_col : r->front_col;
        float side = (span - r->door_w) / 2;
        wall_box(b, -hw + o, -(r->door_w / 2 + side / 2), t, side, 0, top, ftex, fcol, r->tex_m, in);
        wall_box(b, -hw + o, r->door_w / 2 + side / 2, t, side, 0, top, ftex, fcol, r->tex_m, in);
        wall_box(b, -hw + o, 0, t, r->door_w, r->door_h, top - r->door_h, ftex, fcol, r->tex_m, in);
    }
    if (r->roof) wall_box(b, 0, 0, b->wide + 0.3f, b->len + 0.3f, h, 0.3f, -1, r->kind == BB_HANGAR ? RGB(120, 122, 128) : RGB(132, 120, 108), 4, 0);
    /* floor and ceiling, inside the walls */
    float x0 = b->across - hw + WALL, x1 = b->across + hw - WALL, z0 = b->along - hl + WALL, z1 = b->along + hl - WALL;
    scene_flat(x0, z0, x1, z1, 0.15f, r->floor_col, 0);
    scene_flat(b->across - hw + 0.02f, b->along - r->door_w / 2, x0, b->along + r->door_w / 2, 0.15f, r->floor_col, 0);   /* the doorstep */
    scene_flat(x0, z0, x1, z1, ch, r->ceil_col, 1);
}

static void draw_pieces(const AirportBuilding *b)
{
    for (int i = 0; i < NPIECES; i++) {
        const Piece *p = &PIECES[i];
        if (p->kind != b->kind || p->solid == 2) continue;
        wall_box(b, p->dc, p->da, p->wc, p->la, p->y0 + 0.15f, p->h, -1, p->col, 4, 1);
    }
}

/* world place of a spot in a building */
static void world_of(const Airport *a, const AirportBuilding *b, float da, float dc, double *x, double *z)
{
    airport_point(a, b->along + da, b->across + dc, x, z);
}

static float face_hdg(const Airport *a, int face)
{
    static const float off[4] = {1.5707963f, -1.5707963f, 0, 3.1415927f};
    return (float)a->hdg + off[face & 3];
}

static Aircraft g_spare;
static int64_t g_spare_cell = -1;

static void draw_spare_jet(const Airport *a, const AirportBuilding *b, float time)
{
    double x, z;
    world_of(a, b, 0, 1.0f, &x, &z);
    if (g_spare_cell != a->cell) {
        ac_init(&g_spare, 0, x, z, face_hdg(a, 1));
        ac_cold(&g_spare);
        memset(g_spare.stores, 0, sizeof g_spare.stores);   /* in for work: nothing hung on it */
        g_spare_cell = a->cell;
    }
    Xform xf;
    xf.x = g_spare.x; xf.y = g_spare.y; xf.z = g_spare.z;
    memcpy(xf.rot, g_spare.rot, sizeof xf.rot);
    int gone = model_canopy_gone();
    model_set_canopy_gone(0);
    model_set_ladder(1);
    model_draw_plane(&g_spare, &xf, 0, time);
    model_set_ladder(G.ladder);
    model_set_canopy_gone(gone);
}

void rooms_draw(float time)
{
    if (!g_have_ap || !g_mask) return;
    AirportBuilding b[16];
    int n = airport_buildings(&g_ap, b, 16);
    for (int i = 0; i < n; i++) {
        if (!(g_mask & (1u << b[i].kind))) continue;
        const RoomShape *r = shape_of(b[i].kind);
        if (!r) continue;
        scene_airport_frame(&g_ap);
        draw_shell(&b[i], r);
        draw_pieces(&b[i]);
    }
    /* the people and the spare jet: lit as if by the lamps, whatever the time of day */
    SceneLight keep = SL;
    SL.sun[0] = 0.3f; SL.sun[1] = 0.9f; SL.sun[2] = 0.3f;
    SL.amb = 0.62f; SL.dif = 0.4f;
    SL.tr = 1.0f; SL.tg = 0.97f; SL.tb = 0.9f;
    double floor_y = g_ap.elev + 0.15;
    for (int i = 0; i < n; i++) {
        if (!(g_mask & (1u << b[i].kind)) || !rooms_kind(b[i].kind)) continue;
        for (int k = 0; k < NBODIES; k++) {
            const Body *p = &BODIES[k];
            if (p->kind != b[i].kind) continue;
            double x, z;
            world_of(&g_ap, &b[i], p->da, p->dc, &x, &z);
            /* a little sway, so the room doesn't look frozen */
            float sway = p->sit > 0 ? 0 : 0.08f * sinf(time * 0.7f + k * 1.9f);
            model_draw_person(x, floor_y - p->sit, z, face_hdg(&g_ap, (int)p->face) + sway, 0, p->shirt);
        }
        if (b[i].kind == BB_HANGAR) draw_spare_jet(&g_ap, &b[i], time);
    }
    SL = keep;
    /* the lamps in the ceiling */
    for (int i = 0; i < n; i++) {
        if (!(g_mask & (1u << b[i].kind))) continue;
        const RoomShape *r = shape_of(b[i].kind);
        if (!r) continue;
        float ch = r->ceil_h > 0 ? r->ceil_h : b[i].h - 0.3f;
        float step = b[i].kind == BB_HANGAR ? 10 : 6;
        for (float da = -b[i].len / 2 + step / 2; da < b[i].len / 2; da += step)
            for (float dc = -b[i].wide / 2 + step / 2; dc < b[i].wide / 2; dc += step) {
                double x, z;
                world_of(&g_ap, &b[i], da, dc, &x, &z);
                model_glow(x, floor_y + ch - 0.12, z, b[i].kind == BB_HANGAR ? 0.5f : 0.22f, 120, 116, 100);
            }
    }
}

/* ------------------------------------------------------------------ using things */

int rooms_target(double x, double z, char *prompt, int size, double *dist)
{
    Airport a;
    if (!airport_at(x, z, &a)) return WT_NONE;
    AirportBuilding b[16];
    int n = airport_buildings(&a, b, 16);
    int best = WT_NONE;
    double bd = 1e9;
    for (int i = 0; i < n; i++)
        for (int k = 0; k < NSPOTS; k++) {
            const Spot *s = &SPOTS[k];
            if (s->kind != b[i].kind) continue;
            double sx, sz;
            world_of(&a, &b[i], s->da, s->dc, &sx, &sz);
            double d = world_dist(x, z, sx, sz);
            if (d < s->reach && d < bd) {
                bd = d;
                best = s->target;
                snprintf(prompt, (size_t)size, "%s", s->prompt);
            }
        }
    *dist = bd;
    return best;
}

void rooms_spot(const Airport *a, int which, double *x, double *z)
{
    *x = a->x; *z = a->z;
    AirportBuilding b;
    if (which == 6) {
        if (find_building(a, BB_HANGAR, &b)) world_of(a, &b, 0, -b.wide / 2 - 4, x, z);
    } else if (which == 7) {
        if (find_building(a, BB_MESS, &b)) world_of(a, &b, 0, -b.wide / 2 - 3, x, z);
    } else if (which == 8) {
        if (find_building(a, BB_BARRACKS, &b)) world_of(a, &b, 0, -b.wide / 2 - 3, x, z);
    } else if (which == 11) {
        if (find_building(a, BB_STORE, &b)) world_of(a, &b, 0, -b.wide / 2 - 3, x, z);
    } else {
        int k = which < 6 ? which : which - 3;   /* 9: the bed, 10: the Base Exchange counter (the spots after the first six) */
        if (k >= 0 && k < NSPOTS && find_building(a, SPOTS[k].kind, &b)) world_of(a, &b, SPOTS[k].da, SPOTS[k].dc, x, z);
    }
}

int rooms_wake_spot(const Airport *a, double *x, double *z, float *yaw, double *car_x, double *car_z, float *car_yaw)
{
    AirportBuilding b;
    if (!airport_has_base(a) || !find_building(a, BB_BARRACKS, &b)) return 0;
    world_of(a, &b, -3.1f, 15.6f, x, z);          /* up out of bed, facing the door */
    *yaw = face_hdg(a, 1);
    world_of(a, &b, 6.0f, -b.wide / 2 - 6.5f, car_x, car_z);   /* the car outside, pointing at the flight line */
    *car_yaw = face_hdg(a, 1);
    return 1;
}

static const char *const MEALS[] = {
    "chili mac and cornbread", "pancakes and bacon", "meatloaf and mashed potatoes", "fried chicken and greens",
    "spaghetti and garlic bread", "shrimp and grits", "fish tacos", "beef stew and biscuits",
};

void rooms_use(int target)
{
    switch (target) {
    case WT_MAPTABLE:
        G.back_mode = M_WALK; G.mode = M_MAP; G.map_cx = G.walk_x; G.map_cz = G.walk_z; G.map_page = 0;
        break;
    case WT_MEAL: {
        int day = CAMP.day > 0 ? CAMP.day : env_day(&G.env) + 1;
        float hr = env_hour(&G.env);
        const char *when = hr < 10.5f ? "Breakfast" : hr < 16 ? "Lunch" : "Supper";
        toast(RGB(255, 230, 160), "Cook: %s today is %s. Eat up, pilot.", when, MEALS[(unsigned)day % (sizeof MEALS / sizeof MEALS[0])]);
        break;
    }
    case WT_NEWS:
        if (CAMP.day <= 0 && CAMP.sorties == 0)
            toast(RGB(220, 230, 255), "News board: the Kessar Pact is massing at the border. Ops has missions.");
        else
            toast(RGB(220, 230, 255), "News: day %d of the war, front %.0f km out. %d sorties, %d won, %d lost.",
                  CAMP.day, CAMP.front_km, CAMP.sorties, CAMP.wins, CAMP.losses);
        break;
    case WT_RECORD: {
        const Pilot *p = &CAMP.rec;
        int kills = 0;
        for (int i = 0; i < 8; i++) kills += p->kills[i];
        toast(RGB(220, 230, 255), "Duty officer: %.1f hours flown, %d kills, %d landings, %d rescues.",
              p->flight_secs / 3600.0f, kills, p->landings, p->rescues);
        break;
    }
    case WT_BED:
        game_sleep();
        break;
    case WT_STORE:
        game_open_store();
        break;
    case WT_CHIEF:
        if (G.ac.crashed)
            toast(RGB(255, 210, 120), "Crew chief: we'll need a new jet for you. Start gets you one.");
        else if (crew_jet_hurt())
            toast(RGB(255, 210, 120), "Crew chief: your jet's hurt. Taxi it in, then Pause > Fix the jet.");
        else
            toast(RGB(200, 255, 200), "Crew chief: your jet's good to go. %.0f kg of fuel aboard.", G.ac.fuel);
        break;
    default: break;
    }
}
