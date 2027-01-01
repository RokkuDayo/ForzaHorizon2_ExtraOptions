#ifndef FH2FF_SETTINGS_H
#define FH2FF_SETTINGS_H
#include <stddef.h>

/* Fast & Furious's Extra Options settings: read from FH2FF_ExtraOptions.ini as the game starts, changed in
   the game's own Settings pages (Video, HUD, Audio) as in FH2, and written back to the INI. Features read
   them as they run. */
enum {
    FH2FF_DRIFT_MODE,              /* 0 on, 1 driver's view only, 2 off */
    FH2FF_DRIFT_CHASE_SENSITIVITY, /* the six drift values: 0 to 100 */
    FH2FF_DRIFT_CHASE_SPEED,
    FH2FF_DRIFT_CHASE_RANGE,
    FH2FF_DRIFT_DRIVER_SENSITIVITY,
    FH2FF_DRIFT_DRIVER_SPEED,
    FH2FF_DRIFT_DRIVER_RANGE,
    FH2FF_FOV_CHASE, /* the five FOVs: half degrees, 40 to 240 */
    FH2FF_FOV_FAR_CHASE,
    FH2FF_FOV_DRIVER,
    FH2FF_FOV_HOOD,
    FH2FF_FOV_BUMPER,
    FH2FF_SHADOWS,             /* 0 default, 1 on (restart) */
    FH2FF_PHOTO_SAMPLES,       /* 0 default, 1-5: 256 to 4096 (restart) */
    FH2FF_MINIMAP,             /* 0 follows the car, 1 the camera */
    FH2FF_MASTER_VOLUME,       /* 0 to 100 */
    FH2FF_POWER_UNITS,         /* 0 the game's, 1 hp, 2 PS, 3 kW */
    FH2FF_SKILL_SHAKE,         /* 0 off, 1 on */
    FH2FF_SPEED_ZONE_VIGNETTE, /* 0 off, 1 on */
    FH2FF_VIGNETTE,            /* 0 off, 1 on */
    FH2FF_PLAYER_CHARACTER,    /* 0 the game's, 1 The Stig */
    FH2FF_NITROUS,             /* 0 the game's (events only), 1 in free roam too */
    FH2FF_NITROUS_REFILL,      /* seconds for an empty tank to fill, 0 to 300 (0 no refill) */
    FH2FF_LAUNCH,
    FH2FF_NIGHT,
    FH2FF_SPRING_UNITS,
    FH2FF_SWAP_PHOTO,
    FH2FF_SWAP_RADIO,
    FH2FF_CHECKPOINT,
    FH2FF_SHUTTER,
    FH2FF_SETTING_COUNT
};

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport)
#endif
void fh2ff_settings_load(void);
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport)
#endif
int fh2ff_setting(unsigned id);
int fh2ff_setting_default(unsigned id);
/* Sets, writes it to the INI and tells the feature; 0 if out of range or unchanged. */
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport)
#endif
int fh2ff_setting_set(unsigned id, int value);

/* What the features do when a setting changes as the game runs. */
void fh2ff_units_changed(void);
void fh2ff_audio_changed(void);

#endif
