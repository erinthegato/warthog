/* hotas.c - flight sticks on the PC, made with the Saitek/Logitech X52 in mind.
 *
 * Gamepads (Xbox, PlayStation) are read in plat_pc.c as a Vita pad. Everything else that SDL calls a
 * joystick is a flight stick here: its axes fly the plane directly (stick, twist rudder, throttle lever),
 * its buttons give the commands set in PC.btn, and its first hat looks around the cockpit.
 * The X52 has its own default buttons; any other stick gets a plain set. All of it can be changed
 * on the Controls screen. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <SDL.h>
#include "pc.h"

static SDL_Joystick *g_js;
static SDL_JoystickID g_id = -1;
static char g_name[64];
static unsigned g_prev;

static const char *const CMD_NAMES[EXT_COUNT] = {
    "Gun (wheel brakes on the ground)", "Release weapon", "Next weapon", "Lock target", "Master arm",
    "Gear", "Flaps up", "Flaps down", "Speed brakes (held)", "Autopilot", "Canopy", "Parking brake",
    "Camera", "Radio", "Night vision", "Eject (hold with Ctrl on keys)", "Map", "Time faster",
    "Look ahead", "Pause", "Wingman", "Walk around", "Throttle up (held)", "Throttle down (held)"
};

const char *ext_cmd_name(int bit) { return bit >= 0 && bit < EXT_COUNT ? CMD_NAMES[bit] : "Nothing"; }

int hotas_count(void) { return g_js ? 1 : 0; }
const char *hotas_name(void) { return g_js ? g_name : ""; }
int hotas_axes(void) { return g_js ? SDL_JoystickNumAxes(g_js) : 0; }
int hotas_buttons(void) { return g_js ? SDL_JoystickNumButtons(g_js) : 0; }
int hotas_hats(void) { return g_js ? SDL_JoystickNumHats(g_js) : 0; }

float hotas_axis_raw(int i)
{
    if (!g_js || i < 0 || i >= SDL_JoystickNumAxes(g_js)) return 0;
    float v = SDL_JoystickGetAxis(g_js, i) / 32767.0f;
    return v < -1 ? -1 : v > 1 ? 1 : v;
}

int hotas_button_raw(int i)
{
    if (!g_js || i < 0 || i >= SDL_JoystickNumButtons(g_js)) return 0;
    return SDL_JoystickGetButton(g_js, i);
}

int hotas_hat_raw(int i)
{
    if (!g_js || i < 0 || i >= SDL_JoystickNumHats(g_js)) return 0;
    return SDL_JoystickGetHat(g_js, i);
}

/* a stick is anything SDL sees that is not a gamepad; the X52 is picked over others */
static void pick(void)
{
    int best = -1, best_x52 = 0;
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        if (SDL_IsGameController(i)) continue;
        const char *n = SDL_JoystickNameForIndex(i);
        int x52 = n && (strstr(n, "X52") || strstr(n, "x52"));
        if (best < 0 || (x52 && !best_x52)) { best = i; best_x52 = x52; }
    }
    if (g_js) { SDL_JoystickClose(g_js); g_js = NULL; g_id = -1; }
    g_name[0] = 0;
    if (best < 0) return;
    g_js = SDL_JoystickOpen(best);
    if (!g_js) return;
    g_id = SDL_JoystickInstanceID(g_js);
    const char *n = SDL_JoystickName(g_js);
    snprintf(g_name, sizeof g_name, "%s", n ? n : "Flight stick");
    g_prev = 0;
    /* a different stick from last time: its own default buttons */
    if (strcmp(PC.stick_name, g_name) != 0) {
        pc_stick_defaults(g_name);
        pc_settings_save();
    }
    printf("flight stick: %s (%d axes, %d buttons, %d hats)\n", g_name, SDL_JoystickNumAxes(g_js),
           SDL_JoystickNumButtons(g_js), SDL_JoystickNumHats(g_js));
}

void hotas_init(void)
{
    SDL_JoystickEventState(SDL_ENABLE);
    pick();
}

void hotas_event(const void *ev)
{
    const SDL_Event *e = ev;
    if (e->type == SDL_JOYDEVICEADDED) {
        if (!g_js) pick();
    } else if (e->type == SDL_JOYDEVICEREMOVED) {
        if (g_js && e->jdevice.which == g_id) pick();
    }
}

/* dead zone in the middle, then a softer middle if asked */
static float shape(float v, int dead_pct, int curve_pct)
{
    float d = dead_pct / 100.0f, c = curve_pct / 100.0f;
    float a = fabsf(v);
    if (a <= d) return 0;
    a = (a - d) / (1 - d);
    if (a > 1) a = 1;
    a = (1 - c) * a + c * a * a * a;
    return v < 0 ? -a : a;
}

float pc_axis_value(int which)
{
    if (!g_js || which < 0 || which >= PA_COUNT || PC.axis[which] < 0 || PC.axis[which] >= hotas_axes()) return 0;
    float v = hotas_axis_raw(PC.axis[which]);
    if (PC.axis_inv[which]) v = -v;
    if (which == PA_THROTTLE) {
        float t = (v + 1) * 0.5f;
        float d = PC.dead_pct[which] / 100.0f;   /* a little room at both ends */
        t = (t - d) / (1 - 2 * d);
        return t < 0 ? 0 : t > 1 ? 1 : t;
    }
    return shape(v, PC.dead_pct[which], PC.curve_pct[which]);
}

void hotas_read(Input *in)
{
    if (!g_js) return;
    int nax = hotas_axes();
    if (PC.axis[PA_ROLL] >= 0 && PC.axis[PA_ROLL] < nax && PC.axis[PA_PITCH] >= 0 && PC.axis[PA_PITCH] < nax) {
        in->ext_axes |= EXT_AX_STICK;
        in->ext_roll = pc_axis_value(PA_ROLL);
        in->ext_pitch = pc_axis_value(PA_PITCH);
    }
    if (PC.axis[PA_YAW] >= 0 && PC.axis[PA_YAW] < nax) {
        in->ext_axes |= EXT_AX_RUDDER;
        in->ext_yaw = pc_axis_value(PA_YAW);
    }
    if (PC.axis[PA_THROTTLE] >= 0 && PC.axis[PA_THROTTLE] < nax) {
        in->ext_axes |= EXT_AX_THROTTLE;
        in->ext_throttle = pc_axis_value(PA_THROTTLE);
    }
    unsigned held = 0;
    int nb = hotas_buttons();
    for (int i = 0; i < nb && i < PC_MAX_BTN; i++)
        if (PC.btn[i] >= 0 && PC.btn[i] < EXT_COUNT && SDL_JoystickGetButton(g_js, i)) held |= 1u << PC.btn[i];
    in->ext_held |= held;
    in->ext_pressed |= held & ~g_prev;
    g_prev = held;
    /* the first hat looks around (or slews the targeting pod), like the Vita's right stick */
    if (PC.hat_look && hotas_hats() > 0) {
        int h = SDL_JoystickGetHat(g_js, 0);
        if (h & SDL_HAT_LEFT) in->rx = -1;
        if (h & SDL_HAT_RIGHT) in->rx = 1;
        if (h & SDL_HAT_UP) in->ry = -1;
        if (h & SDL_HAT_DOWN) in->ry = 1;
    }
}
