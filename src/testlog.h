/* testlog.h - a test log for trying the game on a real Vita.
 *
 * While the game runs it keeps count of how long each frame takes in each place (the cockpit,
 * outside cameras, flying in rain or fog, walking, inside buildings, the truck, the replay, menus),
 * how much memory is free, how long the game took to start and what happened (missions, crashes,
 * slow frames). Every 15 seconds it writes all of that, in plain words, to
 * ux0:data/Warthog/test_log.txt. The same page shows in Settings > Test log, ready to photograph.
 *
 * At the next start the old log is kept as test_log_prev.txt, and the new one says how the last run
 * ended: where you were, how long you had played, and whether a new crash dump (a .psp2dmp file the
 * Vita writes in ux0:data when a game crashes) appeared since. */
#ifndef TESTLOG_H
#define TESTLOG_H

void testlog_init(void);                      /* first thing in game_init */
void testlog_part(float pic_ms, float hud_ms);        /* how much of this frame went on the picture and the screen */
void testlog_frame(float frame_ms, float work_ms);   /* end of every frame */
void testlog_event(const char *fmt, ...);     /* something worth writing down */
void testlog_write(void);                     /* write the file now */
/* the log as lines of text (for the Test log page); returns how many */
#define TESTLOG_LINES 40
#define TESTLOG_COLS 120
/* table rows have their columns split by tabs ('\t'): the page puts each column at its own place */
int testlog_lines(char out[][TESTLOG_COLS], int max);
/* for the tests */
float testlog_start_seconds(void);
int testlog_frames(void);

#endif
