/* game.h - the whole game state, shared by game.c (rules), view.c (3D cameras and drawing) and ui.c (menus, HUD) */
#ifndef GAME_H
#define GAME_H

#include "platform.h"
#include "world.h"
#include "env.h"
#include "sim.h"
#include "r3d.h"
#include "model.h"

#ifndef GAME_VERSION
#define GAME_VERSION "dev"
#endif
#define SAVE_MAGIC 0x57524831u   /* "WRH1" */
#define SAVE_VERSION 1

typedef struct {
    int view_dist;        /* 0 near, 1 medium, 2 far */
    int trees;            /* 0 off, 1 some, 2 many */
    int clouds;           /* 0 off, 1 few, 2 many */
    int rain_fx;          /* 0 off, 1 light, 2 heavy */
    int stars;            /* 0/1 */
    int lights;           /* 0/1: runway and town lights at night */
    int wobble;           /* 0/1: PS1 wobbly textures */
    int jitter;           /* 0/1: PS1 corners that snap to pixels */
    int dither;           /* 0/1 */
    int show_fps;         /* 0/1 */
    int day_len;          /* 0 = 12 min, 1 = 24 min, 2 = 48 min, 3 = 96 min per game day */
    int weather;          /* WX_* */
    int units;            /* 0 knots/feet, 1 km/h/metres */
    int invert_pitch;     /* 0/1 */
    int hud;              /* 0 full, 1 minimal, 2 off */
    int sound_vol;        /* 0..10 */
    int music_vol;        /* 0..10 */
    int look_spring;      /* 0/1: the view in the cockpit goes back to the front when you let go */
    int assist;           /* 0 Easy (the plane won't stall, start hints), 1 Normal */
    int gpu;              /* 0/1: draw the 3D on the graphics chip (Vita) */
    /* button remapping: for each job (the X, O, square, triangle, L, R and SELECT jobs), the bit number
     * of the button that does it now. Always a reshuffle of the usual buttons, so no job is lost. */
    unsigned char btn_job[8];
    int crew;             /* 0/1: the ground crew rearm, refuel and fix the jet while you watch (0: at once) */
    int enemy;            /* 0 Easy, 1 Normal, 2 Hard: how well the enemy fights */
    int voices;           /* 0/1: radio chatter voices under the radio messages */
    int map;              /* MAP_*: where a new campaign, training and free flight happen */
    int gun_vol;          /* 0..10: the gun's own volume, on top of the sound effects volume */
    int start_in;         /* 0: each campaign day starts in your barracks room, 1: in the cockpit */
    int traffic;          /* 1: other jets, trucks and people at the main base (traffic.c) */
    int flyers;           /* 1: other friendly aircraft in the sky (flyers.c) */
    int failures;         /* 0 off, 1 rare, 2 often: things break by themselves in flight (emerg.h) */
} Settings;

/* the jobs that can move to another button (Start stays put, so the pause menu can't be lost) */
#define NUM_JOBS 7
extern const unsigned char JOB_DEFAULT[NUM_JOBS];   /* each job's usual button, as a bit number */
const char *btn_label(int bit);                      /* "X", "O", "Square", ... */
/* swaps two jobs' buttons so job j is done by the button with bit number b */
void btn_assign(int j, int b);
void btn_reset(void);
float gun_volume(void);                              /* Settings > Gun volume, 0..1 */
float sound_doppler(float toward);                   /* pitch change for a source coming toward you (m/s) */

enum { JOB_PAX, JOB_CARGO, JOB_MAIL };

typedef struct {
    int active;
    int kind;
    int64_t from_cell, to_cell;
    double to_x, to_z;
    char to_name[28], to_code[5], from_code[5];
    int pax;
    float cargo_kg;
    int reward, points;
    float dist_km;
    float to_len;         /* destination runway length */
    int plane_tier;       /* the smallest plane this job is meant for */
} Job;

enum {
    M_TITLE, M_FLY, M_WALK, M_CABIN, M_PAUSE, M_JOBS, M_FUEL, M_HANGAR,
    M_MAP, M_SETTINGS, M_HELP, M_CRASH, M_CONFIRM_NEW,
    M_BOARD,              /* getting into the A-10: the ladder, the climb, strapping in */
    M_LOADOUT,            /* choosing what hangs on the hardpoints */
    M_BRIEF,              /* the campaign briefing: pick a mission */
    M_DEBRIEF,            /* the campaign debrief after landing */
    M_DRIVE,              /* driving the base car around the airfield */
    M_EJECT,              /* ejected: in the seat or under the parachute (eject.c) */
    M_TRAIN,              /* the list of flying lessons (training.c) */
    M_REPLAY,             /* watching the last sortie again (replay.c) */
    M_WAREND,             /* the war is over: won or lost, and a new one to start */
    M_STORE,              /* the Base Exchange: helmets and nose art (store.c, ui.c) */
    M_TARGETS             /* the campaign targets page: airfields, factories and supply lines */
};

/* what X would use while walking (G.walk_target) */
enum { WT_NONE, WT_PLANE, WT_FUEL, WT_TERMINAL, WT_HANGAR, WT_TALK, WT_CAR, WT_HQ, WT_HELO,
       WT_OTHER,   /* the other aircraft parked on the ramp at the main base: fly it instead */
       WT_MAPTABLE, WT_MEAL, WT_NEWS, WT_CHIEF, WT_RECORD, WT_BED, WT_STORE };   /* the last seven: inside the rooms (rooms.c) */

/* the steps of boarding (G.board_phase) */
enum { B_APPROACH, B_LADDER, B_CLIMB, B_STEPIN, B_STRAP, B_SETTLE };

/* cameras (SELECT changes them while flying) */
enum { CAM_COCKPIT, CAM_CHASE, CAM_WING, CAM_TOWER, CAM_FLYBY, CAM_ORBIT, CAM_CINEMA, CAM_COUNT };

#define MAX_TOASTS 4
#define BOARD_SIZE 6

typedef struct {
    /* ---- saved ---- */
    uint32_t seed;
    Aircraft ac;
    double env_time;
    int money, points, deliveries;
    unsigned unlocked;    /* bit per plane */
    Job job;
    int64_t home_cell;    /* last airport you parked at; crash recovery goes here */
    /* ---- not saved ---- */
    Env env;
    Settings set;
    int mode, back_mode;
    int tc_idx;           /* time compression level */
    int nvg;              /* 1 = night vision goggles down */
    Controls ctl;         /* what the pilot asks for this frame */
    /* cameras */
    int cam;              /* CAM_* picked */
    int cam_shown;        /* the one in use (differs in cinematic mode) */
    float cam_t;          /* time on this shot (cinematic mode) */
    float look_yaw, look_pitch;     /* looking around (cockpit, walking, cabin) */
    float cock_zoom, cock_zoom_shown; /* the cockpit view's zoom, 1..3 (swipe on the rear touchpad,
                                         the mouse wheel on the PC), and where it has eased to */
    float orbit_yaw, orbit_pitch, orbit_dist;
    double spot_x, spot_y, spot_z;  /* where the tower or fly-by camera stands */
    int spot_ok;
    float chase_hdg;
    R3DCam view;          /* the camera this frame */
    /* walking on the ground: feet position and which way you face */
    double walk_x, walk_y, walk_z;
    float walk_yaw;
    float walk_phase;
    float walk_vy, walk_jump;
    /* the base car: where it is, its speed (m/s, minus is reverse) and steering (radians) */
    int car_placed;
    double car_x, car_y, car_z;
    float car_yaw, car_pitch, car_roll, car_speed, car_steer;
    int car_cam;          /* 0 behind the car, 1 from the driver's seat */
    int car_lights;
    float car_look;       /* looking around while driving (right stick) */
    /* in the cabin: plane's own space */
    float cab_x, cab_z, cab_yaw;
    /* menus */
    int cursor, cursor2;
    int title_cursor;
    Job board[BOARD_SIZE];
    int board_n;
    int64_t board_cell;
    int board_day;
    double map_cx, map_cz;
    int map_zoom;
    int map_page;         /* 0 = world map, 1 = airport map */
    int fuel_choice;
    /* effects */
    float time_real;
    float fps, fps_acc;
    int fps_frames;
    float work_ms, work_acc;
    float d3_ms, d3_acc;     /* the part of work_ms spent on the 3D picture */ /* how long the Vita spends working on each frame (Show FPS) */
    struct { char text[96]; float t; u32 col; } toast[MAX_TOASTS];
    int has_save;
    int practice;           /* PR_*: Training or Free flight from the main menu, which never touch the campaign save */
    float chat_t;
    char chat[64];
    int low_fuel_warned;
    int master_caution;   /* the master caution light is on (a new caution light came on in the air) */
    int unlock_flash;
    int walk_target;      /* what X would use while walking */
    char walk_prompt[48];
    float ap_warn_t;
    float tc_msg_t;
    float cam_msg_t;
    int autostart;        /* step of the automatic engine start (0 = not running) */
    float autostart_t;
    /* boarding */
    float ladder;         /* the boarding ladder: 0 put away .. 1 down */
    int ladder_out;       /* where the ladder is going */
    int slide_msg;        /* the belly landing toast was shown */
    int board_phase;      /* B_* */
    float board_t;        /* time in this step */
    float board_len;      /* how long the walk to the ladder takes */
    float board_from[3], board_from_yaw;  /* where the walk to the ladder started (plane space) */
    PilotPose pilot;      /* the pilot's pose (plane space) while boarding */
    float day_card_t;     /* the "Day N" card after waking up (seconds left) */
    int day_card_day;
    int store_tab;        /* the Base Exchange screen: 0 helmets, 1 nose art */
    char store_msg[160];  /* what the clerk last said there */
    u32 store_msg_col;
} Game;

extern Game G;

/* game.c */
void game_init(void);
void game_frame(const Input *in, float dt);
void game_draw(void);   /* only the picture, without moving the game on */
void game_enter_title(void);
void toast(u32 col, const char *fmt, ...);
int game_at_airport(Airport *ap);            /* parked and stopped at an airport */
int game_can_walk(void);
void game_start_walk(void);
int game_in_building(double x, double z);    /* inside one of the airfield's buildings (cameras stay out) */
void game_back_to_cockpit(void);
void game_sleep(void);                       /* the bed in your barracks room: end the day and save */
void game_open_store(void);                  /* the Base Exchange counter: the shop screen */
int game_wake(void);                         /* start the day in your barracks room, if you can; 1 if you did */
/* at the main base the aircraft you're not flying (the Apache beside your A-10, the A-10 beside your
 * Apache, and on Gull Coast the Super Hornet too) wait cold on the ramp next to yours; NULL past the last */
const Aircraft *game_parked_n(int i);
const Aircraft *game_parked(void);   /* the first of them */
void game_draw_parked(void);
int game_take_parked(void);   /* swap: fly the parked one, leave yours in its place (0: none) */
void game_start_board(void);                 /* walk to the ladder, climb up and strap in */
/* how long this aircraft's boarding takes: the climb, the walk along the F-18's LEX before the
 * cockpit, and all of stepping in (the walk included); and whether a ladder comes down first */
void game_board_times(float *climb, float *walk, float *stepin);
int game_board_has_ladder(void);
float game_strap_t(void);                    /* 0..1 through strapping in */
float game_tc(void);
void game_tc_next(void);
void game_cam_next(int dir);
const char *game_cam_name(int cam);
void game_action(int act, int delta);        /* a cockpit control used (ACT_* from cockpit.h) */
void game_refuel(float to_frac);
const char *game_start_hint(void);         /* the next step to start the engines, or NULL */
void game_autostart(void);                  /* start the engines by itself, step by step */
int game_switch_plane(int type);
void game_accept_job(int i);
void game_cancel_job(void);
void game_make_board(const Airport *ap);
int job_check(const Job *j, int type, char *why, int why_len);  /* 1 = this plane can do it */
void game_save(void);
int game_load(void);
int game_save_map(void);       /* the saved war's map (MAP_*), or -1 with no save */
void game_title_map(int map);  /* the main menu's Map row: choose the map and fly the title over it */
void settings_save(void);
/* safe saving (game.c): write to name.tmp with save_open, then save_close swaps it in for the old file;
 * load_open finds the file (or a whole .tmp left by a save cut short) */
#include <stdio.h>
FILE *save_open(const char *path);
int save_close(FILE *f, const char *path);
FILE *load_open(const char *path);
/* the pad as the game sees it while you play: the buttons swapped as set in Settings > Gameplay > Buttons */
Input input_remap(const Input *in);
void game_new(void);
void game_new_war(void);   /* the war is over: a new one from the same base, same world */
/* Training, Free flight or Carrier from the main menu: the same world as the campaign, no war and nothing saved */
enum { PR_NONE, PR_TRAIN, PR_FREE, PR_CARRIER, PR_APACHE, PR_B1B };   /* PR_CARRIER: the F/A-18E on the carrier; PR_APACHE: the AH-64D */
void game_practice(int kind);
void game_recover(void);
/* a fresh jet at the start of the home runway, engines running (cold = 1: everything off) */
void game_place_at_base(int cold);
void game_place_ready(int type);   /* on the runway's start, engines running, switches set (the tests skip the start-up) */
/* the weather and the time of day move on (eject.c, while you hang under the chute) */
void game_env_step(float dt, double x, double z);
/* the EJECT button shows: the jet is hurt or an engine is out, in the air */
int game_eject_button(void);
float fuel_price(const Airport *ap);
int repair_cost(void);

/* view.c */
void view_update(const Input *in, float dt);   /* move the cameras */
void view_draw(void);                        /* draw the 3D picture for this frame */
void view_cockpit_input(const Input *in, float dt); /* touching the cockpit */
int view_in_cockpit(void);
extern float view_test_board_outside[3];   /* tests: watch the boarding from here (plane space; all 0: from your eyes) */

/* ui.c */
void ui_hud(void);
void ui_draw_mode(void);
void ui_input(const Input *in);
const char *ui_pause_label(int i);         /* a pause menu line, for the tests */
int ui_title_row(const char *label);
/* the enemy setting: picks the easy, normal or hard number */
float game_enemy(float easy, float normal, float hard);
int ui_help_page(void);                     /* the controls page showing, for the tests */
int ui_help_pages(void);        /* the main menu row with this label, or -1, for the tests */
int ui_wants_map(void);                      /* the map is on screen: no 3D picture needed */
int ui_map_page(void);                       /* 0 = world map, 1 = airport map (tests) */
void ui_map_image(void);                     /* draw the map picture (instead of the 3D one) */
const uint16_t *ui_map_pixels(void);         /* tests: the map picture, 240 x 136 pixels (MAP_W x MAP_H) */
void fmt_speed(char *buf, int n, float ms);
void fmt_alt(char *buf, int n, float m);
void fmt_vs(char *buf, int n, float ms);
void fmt_money(char *buf, int n, int money);
int ui_hud_touch(float x, float y);   /* one of HB_* or 0 */
void ui_settings_open(int from);   /* opens Settings at its top page (Graphics / Gameplay), O goes back to mode from */
int ui_in_title_menus(void);          /* the title screen or a menu opened from it */
enum { HB_NONE, HB_CAM, HB_TIME, HB_WALK, HB_MAP, HB_MENU, HB_NVG, HB_ARM, HB_WING, HB_EJECT, HB_RADIO,
       HB_HUB, HB_MARK, HB_HOOK, HB_LAUNCH, HB_B1_CP, HB_B1_FIND, HB_B1_MARK };   /* HB_MARK: the helmet sight marks what the pilot looks at */   /* HB_HUB: the corner button itself, or a tap that only closed its rings */
void ui_hub_pos(float *x, float *y);             /* the round menu button in the bottom right corner */
int ui_hub_hit(float x, float y);
int ui_ring_open(void);                          /* its rings of buttons are showing */
void ui_ring_close(void);
int ui_hud_item_pos(int id, float *x, float *y); /* where button HB_* sits while the rings show, 0: not on this screen */
void ui_eject_pos(float *x, float *y);           /* the middle of the EJECT button, when it shows */

#endif
