/* audio.h - sound effects and music.
 * audio.c loads the .ogg files from the snd folder and mixes them into one stereo stream.
 * The platform (plat_vita.c) asks for the next piece of that stream with audio_mix(). */
#ifndef AUDIO_H
#define AUDIO_H

#include <stdint.h>

#define AUDIO_RATE 48000

/* sounds that loop for as long as you keep asking for them */
enum {
    SND_ENGINE,         /* both engines heard in the cockpit */
    SND_ENGINE_EXT,     /* both engines heard from outside */
    SND_APU, SND_WIND, SND_RAIN,
    SND_CABIN, SND_AIRFIELD, SND_STALL,
    SND_GUN,            /* the GAU-8 firing */
    SND_CAR,            /* the base pickup's engine */
    SND_NUM_LOOPS,
    /* sounds that play once */
    SND_THUNDER = SND_NUM_LOOPS, SND_GEAR, SND_TOUCHDOWN, SND_CRASH, SND_FOOTSTEP,
    SND_CLICK,          /* toggle switch */
    SND_CLICK_BUTTON,   /* push button (also the menus) */
    SND_CLICK_KNOB,     /* rotary knob, one step */
    SND_FLAPS, SND_CANOPY, SND_ENG_START, SND_ENG_STOP, SND_AP_OFF,
    SND_CAUTION,        /* master caution tone */
    SND_V_STALL, SND_V_PULL_UP, SND_V_LOW_FUEL, SND_V_ENGINE_OUT,  /* cockpit warning voice */
    SND_GUN_HIT,        /* 30 mm rounds landing */
    SND_ROCKET, SND_MISSILE, SND_RELEASE, SND_EXPLODE,
    SND_SPD_BRAKE,      /* the speed brakes opening or closing */
    SND_COUNT
};

/* loads every sound; returns how many loaded (missing files are skipped quietly) */
int audio_init(void);
/* how loud a looping sound should be right now (0 = silent) and its speed (1 = normal) */
void audio_loop(int id, float vol, float pitch);
/* plays a sound once */
void audio_play(int id, float vol, float pitch);
/* title music on or off (it fades) */
void audio_music(int on);
/* master volumes, 0..1 */
void audio_volumes(float effects, float music);
/* fills frames of interleaved stereo 16-bit samples at AUDIO_RATE */
void audio_mix(int16_t *out, int frames);

#endif
