/* b1b.c - the B-1B Lancer's swing wing, weapon bay doors and weapon bay positions: see b1b.h */
#include <math.h>
#include "b1b.h"

static int g_sweep;      /* index into SWEEP_DEG (0 = 15 degrees, forward) */
static int g_bay;        /* 1 = weapon bay doors open */

static const float SWEEP_DEG[B1B_SWEEP_STEPS] = {15.0f, 28.0f, 42.0f, 55.0f, 67.5f};

void b1b_reset(void)
{
    g_sweep = 0;
    g_bay = 0;
}

float b1b_sweep_frac(void) { return g_sweep / (float)(B1B_SWEEP_STEPS - 1); }

float b1b_sweep_deg(void) { return SWEEP_DEG[g_sweep]; }

float b1b_sweep_rad(void) { return SWEEP_DEG[g_sweep] * 0.017453292f; }

void b1b_sweep_step(int delta)
{
    if (delta == 0) delta = 1;
    g_sweep += delta;
    if (g_sweep < 0) g_sweep = 0;
    if (g_sweep > B1B_SWEEP_STEPS - 1) g_sweep = B1B_SWEEP_STEPS - 1;
}

int b1b_bay_open(void) { return g_bay; }
void b1b_bay_set(int on) { g_bay = on ? 1 : 0; }
void b1b_bay_toggle(void) { g_bay = !g_bay; }

/* 11 weapon stations: three internal bays along the belly (two forward, one aft), split left/right */
static const float STATIONS[11][3] = {
    {-0.75f, -1.72f, 5.6f}, {0.75f, -1.72f, 5.6f},
    {-0.75f, -1.75f, 3.0f}, {0.75f, -1.75f, 3.0f},
    {-0.75f, -1.78f, 0.4f}, {0.75f, -1.78f, 0.4f},
    {-0.75f, -1.75f, -2.2f}, {0.75f, -1.75f, -2.2f},
    {-0.75f, -1.72f, -4.8f}, {0.75f, -1.72f, -4.8f},
    {0.0f, -1.70f, -7.2f}
};

const float *b1b_station(int i)
{
    if (i < 0) i = 0;
    if (i > 10) i = 10;
    return STATIONS[i];
}
