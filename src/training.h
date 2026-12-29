/* training.h - flying lessons. An instructor walks you through one thing at a time: starting the
 * jet, taking off, landing, the gun and rockets, Mavericks with the targeting pod, GBU-12 laser
 * bombs and AIM-9s against MiGs. Each lesson puts the jet where it needs to be, shows one step at
 * a time at the top of the screen and moves on by itself when you have done it.
 * Open the lessons from the pause menu (Training lessons). Passed lessons get a tick (training.bin). */
#ifndef TRAINING_H
#define TRAINING_H

#define TRAIN_LESSONS 9

const char *training_name(int i);       /* "Take-off" */
const char *training_about(int i);      /* one or two lines on what the lesson teaches */
int training_passed(int i);             /* 1 = passed once */
void training_start(int i);             /* put the jet in place and begin lesson i */
void training_stop(void);               /* leave the lesson (the jet stays where it is) */
int training_active(void);              /* a lesson is running (or just finished, still showing) */
int training_lesson(void);              /* the lesson running, or -1 */
int training_step(void);                /* its step, from 0 (the tests use it) */
int training_steps(void);               /* how many steps it has */
void training_update(float dt);         /* every frame while flying */
void training_hud(int cockpit);         /* the instructor's box at the top */
int training_box(float *y0, float *y1); /* where that box was drawn (1 if it is showing) */
void training_reset_progress(void);     /* forget the ticks (the tests use it) */

#endif
