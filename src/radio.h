/* radio.h - the radio menu: you call the tower, your wingman, Magic (the AWACS) and the people on
 * your mission, and the other friendly flights up today (flyers.c). Tap RADIO while flying, pick who to call, then what to say. Your call goes out on
 * the radio box at once and the answer comes a moment later, worked out from where you are. */
#ifndef RADIO_H
#define RADIO_H

#include "world.h"

enum { RS_TOWER, RS_WING, RS_AWACS, RS_MISSION, RS_FLIGHTS, RS_ATIS, RS_COUNT };
#define RADIO_ITEMS 6          /* calls on one station's page at most */

void radio_reset(void);        /* close the menu and forget answers still to come */
void radio_toggle(void);       /* the RADIO button */
int radio_open(void);          /* the menu is showing */
int radio_row_pos(int r, float *x, float *y);   /* the middle of row r of the list showing, for the tests */
int radio_page(void);          /* -1 the list of stations, or the station (RS_*) whose calls show */
int radio_touch(float x, float y);   /* a tap while the menu shows: 1 if it was on the menu */
void radio_update(float dt);   /* answers come in; the menu closes when you can't use it */
void radio_draw(int cockpit);

/* for the menu and the tests */
const char *radio_station_name(int st);
int radio_station_ok(int st);                 /* 0 when nobody is there to call (no wingman, no mission) */
int radio_calls(int st);                      /* how many calls the station's page has */
const char *radio_call_name(int st, int i);
int radio_call_ok(int st, int i, const char **why);   /* 0 (and why) when that call makes no sense now */
int radio_send(int st, int i);                /* make the call; 0 if it can't be made now */
int radio_atis_playing(void);                 /* 1 while the ATIS recording is going out on the radio */
int radio_waiting(void);                      /* answers still to come */

/* for the tower (tower.c): an answer that comes in after delay seconds, and the words it is made of */
void radio_answer(float delay, const char *who, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
int radio_tower(Airport *ap, char *name, int n);           /* the airfield whose tower hears you; 0 if none */
void radio_tower_name(const Airport *ap, char *out, int n); /* "Fort Talon Tower" */
void radio_wind_words(const Airport *ap, char *out, int n); /* "wind 270 at 8" */
int radio_runway_number(const Airport *ap);                /* the runway in use, into the wind */
void radio_dist_words(double m, char *out, int n);         /* "4.2 miles" */

#endif
