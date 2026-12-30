/* panels.h - the A-10's smaller switches: the armament panel (AHCP) under the left screen, the
 * fire handles on the glareshield, the flight control switches (SAS, EAC, take-off trim) and the
 * countermeasures, electrics, environment and radio panels on the side consoles.
 * Each one does something (see panels.c), and they all start in the usual flying position, so a
 * pilot who never touches them flies as before. They reset with each flight (not saved), except
 * the night vision switch, which is the goggles themselves (G.nvg). */
#ifndef PANELS_H
#define PANELS_H

#include "sim.h"

enum {
    /* armament panel (AHCP) */
    SW_GUN,        /* GUN ARM: the gun fires only when armed */
    SW_TGP,        /* targeting pod power */
    SW_ALT_SCE,    /* altitude source: barometric, or radar height over the ground on the HUD */
    SW_HUD_NIGHT,  /* HUD brightness: day or night (dimmer) */
    SW_HUD_STBY,   /* HUD: normal, or standby (only the fixed gun cross) */
    SW_CICU,       /* the computer that feeds the two side screens */
    SW_JTRS,       /* the datalink: friendly and target marks on the map */
    SW_IFFCC,      /* fire control: the gun pipper and the bomb fall line on the HUD */
    /* flight controls */
    SW_ANTISKID,   /* anti-skid brakes */
    SW_YAW_SAS,    /* stability augmentation: damps the nose's wander */
    SW_PITCH_SAS,
    SW_EAC,        /* enhanced attitude control: the autopilot needs it */
    /* countermeasures */
    SW_CMS,        /* flares by themselves when a missile comes */
    SW_MWS,        /* missile warning (the tone) */
    SW_JMR,        /* the jammer pod */
    /* electrics */
    SW_GEN_L, SW_GEN_APU, SW_GEN_R,   /* generators: AC power from an engine or the APU */
    SW_BATT,       /* the battery: DC power to start the APU */
    SW_INV,        /* the standby inverter: the attitude ball keeps working without AC */
    /* environment */
    SW_OXY,        /* oxygen: needed above 10,000 ft */
    SW_PITOT,      /* pitot heat: keeps the speed probe clear in rain and cloud */
    /* radios and navigation */
    SW_UHF,        /* the radio: calls and voices */
    SW_IFF,        /* identification: lets the controllers and the JTAC know who you are */
    SW_CDU,        /* the keypad screen on the centre pedestal */
    SW_EGI,        /* the inertial and GPS navigator: the map's own position and autopilot NAV */
    /* the HMCS panel at the back of the right console */
    SW_HMCS,       /* the helmet sight (hmcs.h) */
    SW_NVG,        /* night vision goggles down (the same as the thumb menu's NVG) */
    /* fire handles (pulled = 1): shut off fuel and fire the bottle */
    SW_FIRE_L, SW_FIRE_APU, SW_FIRE_R,
    /* emergencies (emerg.h) */
    SW_MRFCS,      /* manual reversion: cables and trim tabs move the controls when the hydraulics are gone */
    SW_GEAR_EMER,  /* the emergency gear handle (pulled = 1): the gear falls down by its own weight */
    /* knobs (several steps) */
    KN_UHF_VOL,    /* 0..4 */
    KN_DEFOG,      /* 0..3: the windscreen's warm air */
    SW_COUNT
};

void panels_reset(void);
void panels_cold(void);     /* cold and dark: every switch off, every fire handle in (a new campaign's jet) */
void panels_cold_type(int type);   /* cold and dark for that aircraft: the switches its cockpit has go off */
void panels_all_normal(void);   /* every switch where it goes for flying (the engine autostart), NVG left alone */
int panels_get(int id);
/* flip a switch, or turn a knob by delta (0: one step round); returns the new setting */
int panels_set(int id, int v);
int panels_steps(int id);              /* 2 for a switch */
const char *panels_name(int id);       /* "Gun arm" */
const char *panels_tag(int id);        /* "GUN ARM" on the cockpit's tag */
const char *panels_state(int id);      /* "ARM" / "SAFE" ... */
int panels_state_good(int id);         /* the usual flying position */

/* power: AC from a running engine's or the APU's generator, DC from the battery or from AC */
int panels_ac(const Aircraft *a);
int panels_dc(const Aircraft *a);
/* the HUD, the screens and the pod have power and their switches on */
int panels_hud_on(const Aircraft *a);
int panels_mfd_on(const Aircraft *a);
int panels_tgp_on(const Aircraft *a);

/* each frame: icing of the speed probe, the oxygen, warnings */
void panels_update(const Aircraft *a, float dt, float wet);
/* what the speed probe tells the instruments (0 when it iced up) */
float panels_ias(const Aircraft *a);
/* 0..1: how dark the edges of the view go without oxygen up high */
float panels_hypoxia(void);
/* the radio's loudness, 0..1.25 (the volume knob; 0 with the radio off) */
float panels_radio_volume(void);

#endif
