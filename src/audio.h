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
    SND_RUSH,           /* air tearing past at high speed */
    SND_GEAR_AIR,       /* the wheels hanging out in the airflow */
    SND_HYDRAULIC,      /* the hydraulic pump while the gear moves */
    SND_RADIO,          /* radio hiss while someone talks */
    SND_SCRAPE,         /* the jet's belly grinding along in a belly landing */
    SND_ROTOR,          /* the rescue helicopter's blades */
    SND_MIG,            /* an enemy fighter's engine */
    SND_GROWL,          /* the AIM-9 seeker searching */
    SND_TONE,           /* the AIM-9 seeker locked on */
    SND_PUMP,           /* the fuel truck's pump while fuel flows */
    SND_VOICE_CALM,     /* radio chatter under a message: a steady voice (made-up syllables, not words) */
    SND_VOICE_URGENT,   /* a quick voice with battle noise behind it */
    SND_VOICE_DEEP,     /* a low, smooth voice */
    SND_AH_ROTOR,       /* inside the Apache: blade slap, turbines and gearbox */
    SND_CHAINGUN,       /* the Apache's M230 30 mm chain gun firing */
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
    SND_GEAR_LOCK,      /* the gear locking up or down */
    SND_RADIO_ON, SND_RADIO_OFF,   /* the radio squelch opening and closing */
    SND_EJECT,          /* the canopy blowing off and the seat's rocket */
    SND_CHUTE,          /* the parachute snapping open */
    SND_HELLFIRE,       /* a Hellfire leaving the Apache's rail */
    SND_COUNT
};

/* loads every sound; returns how many loaded (missing files are skipped quietly) */
int audio_init(void);
/* 1 once every sound effect is decoded (they load on their own thread at start-up) */
int audio_ready(void);
/* how loud a looping sound should be right now (0 = silent) and its speed (1 = normal) */
void audio_loop(int id, float vol, float pitch);
/* plays a sound once */
void audio_play(int id, float vol, float pitch);
/* title music on or off (it fades) */
void audio_music(int on);
/* plays the recorded voice clip snd/<name>.ogg once (the radio voices: the file is decoded the first
 * time it is used, then kept). A name that does not exist is skipped quietly. */
void audio_clip(const char *name, float vol);
/* 1 if the clip was loaded and started, 0 if there is no such sound (then the caller uses a fallback) */
int audio_clip_play(const char *name, float vol);
/* for the robot test: how often a voice clip was asked to play */
int audio_clip_count(const char *name);
/* master volumes, 0..1 */
void audio_volumes(float effects, float music);
/* for the robot test: how loud the game last asked a loop to be, and how often a sound was played */
float audio_loop_level(int id);
float audio_loop_pitch(int id);   /* the speed a looping sound was last asked for (1 = normal) */
/* how bright a looping sound is: 1 as recorded (the default), down to 0 for muffled, as if heard
 * through a wall (a low-pass filter). It eases there, so a canopy closing sounds smooth. */
void audio_loop_tone(int id, float tone);
int audio_play_count(int id);
/* fills frames of interleaved stereo 16-bit samples at AUDIO_RATE */
void audio_mix(int16_t *out, int frames);

#endif
