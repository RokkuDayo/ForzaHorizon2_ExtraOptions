#include "fh2/video_settings.h"
#include "shared/shutter.h"
#include "shared/ingame.h"
#include "fh2/camera_views.h"
#include "fh2/features.h"
#include "shared/logging.h"
#include "shared/support.h"
#include "fh2/audio_volume.h"
#include "fh2/display_units.h"
#include "fh2/blinkers.h"

typedef struct {
    uint32_t magic, version;
    int values[VIDEO_SETTING_COUNT];
} SavedVideoSettings;

#define SETTINGS_MAGIC 0x32444846u
#define SETTINGS_VERSION 27u
#define DEFAULT_SETTING_VALUES                                                                     \
    {[DRIFT_MODE] = DRIFT_DRIVER_ONLY,                                                             \
     [DRIFT_CHASE_SENSITIVITY] = 35,                                                               \
     [DRIFT_CHASE_SPEED] = 70,                                                                     \
     [DRIFT_CHASE_RANGE] = 80,                                                                     \
     [DRIFT_DRIVER_SENSITIVITY] = 70,                                                              \
     [DRIFT_DRIVER_SPEED] = 55,                                                                    \
     [DRIFT_DRIVER_RANGE] = 65,                                                                    \
     [FOV_CHASE] = 97,                                                                             \
     [FOV_FAR_CHASE] = 116,                                                                        \
     [FOV_DRIVER] = 96,                                                                            \
     [FOV_HOOD] = 132,                                                                             \
     [FOV_BUMPER] = 96,                                                                            \
     [PHOTO_SAMPLES_PRESET] = 0,                                                                   \
     [MINIMAP_ORIENTATION] = 1,                                                                    \
     [RECOMMENDED_CARS] = 1, [AUTODRIVE_MODE] = 1, [AUTODRIVE_CINEMATIC] = 1,                                                                    \
     [SPAWN_LOCATION] = SPAWN_DEFAULT,                                                             \
     [CAR_CHANGE_POSITION] = CAR_POSITION_NEAREST_ROAD,                                            \
     [BEN_PHOTO_DIALOGUE] = 1,                                                                     \
     [HEAD_TO_HEAD_DIALOGUE] = 1,                                                                  \
     [ASHLEY_GARAGE_DIALOGUE] = 1,                                                                 \
     [WHEELSPIN_NOTIFICATION] = 1,                                                                 \
     [CHECKPOINT_SOUND] = 1,                                                                       \
     [MASTER_VOLUME] = 100,                                                                        \
     [OPEN_WORLD_DRIVATARS] = 1, [LAUNCH_CONTROL_ENABLED] = 0, [HEADLIGHT_SHADOWS] = 1, [MOTION_BLUR_SHUTTER] = 1,                                                                   \
     [SKILL_POINT_NOTIFICATION] = 1, \
     [SKILL_COUNTER_SHAKE] = 1, \
     [SPEED_ZONE_VIGNETTE] = 1, \
     [VIGNETTE_EFFECT] = 1}

static const SavedVideoSettings defaults = {SETTINGS_MAGIC, SETTINGS_VERSION,
                                            DEFAULT_SETTING_VALUES};
static SavedVideoSettings settings = {SETTINGS_MAGIC, SETTINGS_VERSION, DEFAULT_SETTING_VALUES};
_Static_assert(sizeof(SavedVideoSettings) == 200, "Saved settings ABI");

static wchar_t settings_path[PATH_CAPACITY];
static int import_legacy, import_placement, import_livery;
static const int photo_samples[] = {0, 256, 512, 1024, 2048, 4096};

static int retired_setting(unsigned index) {
    return index == RESERVED_MOTION_SLOT || index == RESERVED_FILTERING_SLOT;
}

static int valid_value(unsigned index, int value) {
    if (index >= VIDEO_SETTING_COUNT || value < 0) {
        return 0;
    }
    if (index == AUTODRIVE_MODE) return value <= 2;
    if (index == MASTER_VOLUME) {
        return value <= 100;
    }
    if (index == POWER_UNITS || index == SPRING_UNITS) return value <= 3;
    if (index == DRIFT_MODE) {
        return value <= DRIFT_OFF;
    }
    if (index < DRIFT_SETTING_COUNT) {
        return value <= 100;
    }
    if (index < CAMERA_SETTING_COUNT) {
        return value >= FOV_MIN_DEGREES * 2 && value <= FOV_MAX_DEGREES * 2;
    }
    if (retired_setting(index)) {
        return value <= 3;
    }
    if (index == PLAYER_CHARACTER) return 1;
    if (index == MOTION_BLUR_SHUTTER) return value <= 2 || value==250;
    if (index == REALTIME_SHADOWS) {
        return value <= SHADOWS_ON;
    }
    if (index == PHOTO_SAMPLES_PRESET) {
        return value <= 5;
    }
    if (index == SPAWN_LOCATION) {
        return value <= SPAWN_FESTIVAL_SITE;
    }
    return value <= 1;
}

static int nearest_driver_setting(unsigned index, float value) {
    int selected = 0;
    float distance = 1e30f;
    for (int percent = 0; percent <= 100; ++percent) {
        float candidate;
        if (index == DRIFT_DRIVER_SENSITIVITY) {
            candidate = percent * percent / 10000.0f;
        } else if (index == DRIFT_DRIVER_SPEED) {
            float frequency = 2 + percent * 0.1f;
            candidate = frequency * frequency;
        } else {
            candidate = percent * 0.45f;
        }
        float error = candidate - value;
        if (error < 0) {
            error = -error;
        }
        if (error < distance) {
            distance = error;
            selected = percent;
        }
    }
    return selected;
}

static void migrate_driver_settings(SavedVideoSettings *saved) {
    int *values = saved->values;
    if (values[DRIFT_DRIVER_SENSITIVITY] == 50 && values[DRIFT_DRIVER_SPEED] == 100 &&
        values[DRIFT_DRIVER_RANGE] == 20) {
        for (unsigned index = DRIFT_DRIVER_SENSITIVITY; index <= DRIFT_DRIVER_RANGE; ++index) {
            values[index] = defaults.values[index];
        }
        return;
    }
    int speed = values[DRIFT_DRIVER_SPEED];
    float scale = speed <= 50 ? 0.25f + speed * 0.015f : 1 + (speed - 50) * 0.06f;
    values[DRIFT_DRIVER_SENSITIVITY] =
        nearest_driver_setting(DRIFT_DRIVER_SENSITIVITY, values[DRIFT_DRIVER_SENSITIVITY] / 50.0f);
    values[DRIFT_DRIVER_SPEED] = nearest_driver_setting(DRIFT_DRIVER_SPEED, 2.475f * scale);
    values[DRIFT_DRIVER_RANGE] =
        nearest_driver_setting(DRIFT_DRIVER_RANGE, values[DRIFT_DRIVER_RANGE] * 1.2f);
}

static const char *const names[VIDEO_SETTING_COUNT]={
    [DRIFT_MODE]="DriftMode",
    [DRIFT_CHASE_SENSITIVITY]="DriftChaseSensitivity",
    [DRIFT_CHASE_SPEED]="DriftChaseSpeed",
    [DRIFT_CHASE_RANGE]="DriftChaseRange",
    [DRIFT_DRIVER_SENSITIVITY]="DriftDriverSensitivity",
    [DRIFT_DRIVER_SPEED]="DriftDriverSpeed",
    [DRIFT_DRIVER_RANGE]="DriftDriverRange",
    [FOV_CHASE]="FOVChase",
    [FOV_FAR_CHASE]="FOVFarChase",
    [FOV_DRIVER]="FOVDriver",
    [FOV_HOOD]="FOVHood",
    [FOV_BUMPER]="FOVBumper",
    [REALTIME_SHADOWS]="RealtimeShadows",
    [RESERVED_MOTION_SLOT]="ReservedMotionSlot",
    [PHOTO_SAMPLES_PRESET]="PhotoSamplesPreset",
    [RESERVED_FILTERING_SLOT]="ReservedFilteringSlot",
    [MINIMAP_ORIENTATION]="MinimapOrientation",
    [AUTODRIVE_CINEMATIC]="AutodriveCinematic",
    [SKIP_CHAMPIONSHIP_DIALOGUE]="SkipChampionshipDialogue",
    [SPAWN_LOCATION]="SpawnLocation",
    [CAR_CHANGE_POSITION]="CarChangePosition",
    [LIVERY_RESOLUTION]="LiveryResolution",
    [LIVERY_MSAA]="LiveryMSAA",
    [LIVERY_SAMPLING]="LiverySampling",
    [SHOW_ALL_EVENTS]="ShowAllEvents",
    [LEGACY_AUTODRIVE_EVENTS]="AutodriveEvents",
    [CUSTOM_SHOWCASES]="CustomShowcases",
    [BEN_PHOTO_DIALOGUE]="BenPhotoDialogue",
    [ASHLEY_GARAGE_DIALOGUE]="AshleyGarageDialogue",
    [WHEELSPIN_NOTIFICATION]="WheelspinNotification",
    [CHECKPOINT_SOUND]="CheckpointSound",
    [MASTER_VOLUME]="MasterVolume",
    [OPEN_WORLD_DRIVATARS]="OpenWorldDrivatars",
    [SKILL_POINT_NOTIFICATION]="SkillPointNotification",
    [POWER_UNITS]="PowerUnits",
    [SPRING_UNITS]="SpringUnits",
    [SKILL_COUNTER_SHAKE]="SkillCounterShake",
    [PLAYER_CHARACTER]="PlayerCharacter",
    [SPEED_ZONE_VIGNETTE]="SpeedZoneVignette",
    [VIGNETTE_EFFECT]="VignetteEffect",
    [SWITCH_HAZARDS_PHOTO]="SwitchHazardsPhoto",
    [SWITCH_RADIO_SIGNALS]="SwitchRadioSignals",
    [RECOMMENDED_CARS]="RecommendedCars",
    [HEAD_TO_HEAD_DIALOGUE]="HeadToHeadDialogue",
    [AUTODRIVE_MODE]="AutodriveMode",
    [LAUNCH_CONTROL_ENABLED]="LaunchControlEnabled",
    [HEADLIGHT_SHADOWS]="HeadlightShadows",
    [MOTION_BLUR_SHUTTER]="MotionBlurShutter",
};

static wchar_t ini[PATH_CAPACITY];
static SavedVideoSettings original;
static unsigned original_size;
static int pending_save,can_save;
typedef struct { SavedVideoSettings values; unsigned count; int old_drive; unsigned char seen[VIDEO_SETTING_COUNT]; } Parsed;
static int setting_row(const char *key,const char *value,void *context){
    Parsed *parsed=context;
    if(text_equal_ignore_case(key,"AutodriveEnabled")){
        if(!value)return 1;
        unsigned v;
        if(!ini_number(&value,&v) || *value || v>1)return -1;
        parsed->old_drive=1+(int)v;
        ++parsed->count;
        return 1;
    }
    for(unsigned i=0;i<VIDEO_SETTING_COUNT;++i){
        if(!text_equal_ignore_case(key,names[i]))continue;
        if(!value)return 1;
        unsigned v;
        if(parsed->seen[i] || !ini_number(&value,&v) || *value || v>INT32_MAX)return -1;
        // Preserve the original INI encoding. Retired Off (1) now inherits the layer.
        if(i==REALTIME_SHADOWS && v<=2)v=(v==2);
        if(!valid_value(i,(int)v))return -1;
        parsed->seen[i]=1;
        parsed->values.values[i]=(int)v;
        ++parsed->count;
        return 1;
    }
    return 0;
}
static int write_values(IniOutput *out,void *unused){
    (void)unused;
    for(unsigned i=0;i<VIDEO_SETTING_COUNT;++i){
        if(i==LEGACY_AUTODRIVE_EVENTS)continue;
        if(!ini_string(out,names[i]) || !ini_string(out,"=") ||
           !ini_uint(out,i==REALTIME_SHADOWS ? 2u*settings.values[i] : (unsigned)settings.values[i]) || !ini_string(out,"\r\n"))return 0;
    }
    return 1;
}
static void save_settings(void){
    if(!can_save)return;
    if(!ingame_section(ini,setting_row,write_values,NULL)){
        log_append("INI: could not save FH2 menu settings. Original DAT retained if present.\r\n");
        return;
    }
    if(original_size){
        recycle_import(settings_path,&original,original_size,NULL,0);
        original_size=0;
    }
}
void video_settings_load(const wchar_t *directory) {
    memory_copy(&settings,&defaults,sizeof(settings));
    display_units_refresh();
    import_legacy=import_placement=import_livery=1;
    can_save=pending_save=original_size=0;
    if(!directory || !path_join(ini,directory,MOD_INI_NAME) ||
       !path_join(settings_path,directory,L"FH2_ExtraOptions.dat"))return;
    Parsed parsed={0};
    memory_copy(&parsed.values,&defaults,sizeof(defaults));
    if(!ingame_section(ini,setting_row,NULL,&parsed)){
        log_append("INI: invalid or unreadable in-game settings, files retained.\r\n");
        return;
    }
    if(parsed.count){
        if(!parsed.seen[AUTODRIVE_MODE])
            parsed.values.values[AUTODRIVE_MODE]=parsed.old_drive==1?0:
                parsed.values.values[LEGACY_AUTODRIVE_EVENTS]?2:1;
        parsed.values.values[LEGACY_AUTODRIVE_EVENTS]=0;
        memory_copy(&settings,&parsed.values,sizeof(settings));
        import_legacy=import_placement=import_livery=0;
        can_save=1;
        pending_save=parsed.old_drive || parsed.seen[LEGACY_AUTODRIVE_EVENTS] || parsed.count<VIDEO_SETTING_COUNT-1;
        display_units_refresh();
        return;
    }
    HANDLE file=CreateFileW(settings_path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if(file==INVALID_HANDLE_VALUE){
        can_save=GetLastError()==ERROR_FILE_NOT_FOUND;
        return;
    }
    SavedVideoSettings saved;
    memory_copy(&saved, &defaults, sizeof(saved));
    LARGE_INTEGER size;
    DWORD read = 0;

    static const struct {
        DWORD bytes;
        unsigned settings;
    } layouts[] = {
        {8 + DRIFT_SETTING_COUNT * sizeof(int), DRIFT_SETTING_COUNT},
        {8 + CAMERA_SETTING_COUNT * sizeof(int), CAMERA_SETTING_COUNT},
        {12 + CAMERA_SETTING_COUNT * sizeof(int), CAMERA_SETTING_COUNT},
        {8 + SPAWN_LOCATION * sizeof(int), SPAWN_LOCATION},
        {92, LIVERY_RESOLUTION},
        {92, LIVERY_RESOLUTION},
        {92, LIVERY_RESOLUTION},
        {104, SHOW_ALL_EVENTS},
        {108, LEGACY_AUTODRIVE_EVENTS},
        {112, CUSTOM_SHOWCASES},
        {116, BEN_PHOTO_DIALOGUE},
        {132, MASTER_VOLUME},
        {136, OPEN_WORLD_DRIVATARS},
        {140, SKILL_POINT_NOTIFICATION},
        {144, POWER_UNITS},
        {152, SKILL_COUNTER_SHAKE},
        {156, PLAYER_CHARACTER},
        {160, SPEED_ZONE_VIGNETTE},
        {164, VIGNETTE_EFFECT},
        {168, SWITCH_HAZARDS_PHOTO},
        {176, RECOMMENDED_CARS},
        {180, HEAD_TO_HEAD_DIALOGUE},
        {184, AUTODRIVE_MODE},
        {188, LAUNCH_CONTROL_ENABLED},
        {192, HEADLIGHT_SHADOWS},
        {196, MOTION_BLUR_SHUTTER},
        {sizeof(SavedVideoSettings), VIDEO_SETTING_COUNT},
    };

    int valid = GetFileSizeEx(file, &size) && size.QuadPart >= 8 &&
                size.QuadPart <= (LONGLONG)sizeof(saved) &&
                ReadFile(file, &saved, (DWORD)size.QuadPart, &read, NULL) && read == size.QuadPart;
    CloseHandle(file);
    unsigned count = 0;
    if (valid && saved.magic == SETTINGS_MAGIC && saved.version >= 1 &&
        saved.version <= ARRAY_COUNT(layouts)) {
        count = layouts[saved.version - 1].settings;
        valid = size.QuadPart == layouts[saved.version - 1].bytes;
    } else {
        valid = 0;
    }
    for (unsigned index = 0; valid && index < count; ++index) {
        valid = index == REALTIME_SHADOWS && saved.version >= 7
                    ? (unsigned)saved.values[index] <= 2
                    : valid_value(index, saved.values[index]);
    }
    if (valid) {
        memory_copy(&original,&saved,sizeof(saved));
        original_size=read;
        pending_save=can_save=1;
        import_livery = saved.version < 8;
        import_legacy = saved.version < 4;
        import_placement = saved.version < 5;
        int driver_migration = saved.version < 6;
        if (saved.version >= 7)
            saved.values[REALTIME_SHADOWS] = saved.values[REALTIME_SHADOWS] == 2;
        if (driver_migration) {
            migrate_driver_settings(&saved);
        }
        if(saved.values[AUTODRIVE_MODE] && saved.values[LEGACY_AUTODRIVE_EVENTS])
            saved.values[AUTODRIVE_MODE]=2;
        saved.values[LEGACY_AUTODRIVE_EVENTS]=0;
        saved.version = defaults.version;
        if (import_legacy) {
            for (unsigned index = REALTIME_SHADOWS; index < SPAWN_LOCATION; ++index) {
                saved.values[index] = defaults.values[index];
            }
        }
        memory_copy(&settings, &saved, sizeof(settings));
        display_units_refresh();
    } else {
        log_append("INI: unrecognized FH2 settings DAT retained. Saving disabled for this session.\r\n");
    }
}

int video_setting_get(unsigned index) {
    return index < VIDEO_SETTING_COUNT ? settings.values[index] : 0;
}

int video_setting_set(unsigned index, int value) {
    if (retired_setting(index) || !valid_value(index, value) || settings.values[index] == value) {
        return 0;
    }
    settings.values[index] = value;
    if(index==MOTION_BLUR_SHUTTER)shutter_set(value);
    if(index==SWITCH_HAZARDS_PHOTO || index==SWITCH_RADIO_SIGNALS)blinkers_cancel_input();
    if (index == AUTODRIVE_MODE || (index >= MINIMAP_ORIENTATION && index <= CAR_CHANGE_POSITION)) {
        video_settings_refresh_hud();
    }
    if (index == MASTER_VOLUME) {
        audio_volume_refresh();
    }
    if (index == POWER_UNITS || index == SPRING_UNITS) display_units_refresh();
    save_settings();
    return 1;
}

void video_settings_reset(void) {
    memory_copy(&settings, &defaults, sizeof(settings));
    video_settings_refresh_hud();
    audio_volume_refresh();
    display_units_refresh();
    save_settings();
}

static int nearest_preset(const int *presets, unsigned count, int value) {
    int selected = 0, distance = 0x7fffffff;
    for (unsigned index = 0; index < count; ++index) {
        int error = presets[index] - value;
        if (error < 0) {
            error = -error;
        }
        if (error < distance) {
            selected = (int)index;
            distance = error;
        }
    }
    return selected;
}

void video_settings_seed(const ModOptions *legacy) {
    if (!pending_save && !import_legacy && !import_placement && !import_livery) {
        return;
    }
    if (import_legacy) {
        settings.values[REALTIME_SHADOWS] = legacy->smooth_sun_shadows > 0 ? SHADOWS_ON : SHADOWS_DEFAULT;
        settings.values[PHOTO_SAMPLES_PRESET] =
            nearest_preset(photo_samples, ARRAY_COUNT(photo_samples), legacy->photo_mode_samples);
        settings.values[MINIMAP_ORIENTATION] = legacy->minimap_follows_camera != 0;
        settings.values[AUTODRIVE_CINEMATIC] = legacy->autodrive_cinematic != 0;
        settings.values[SKIP_CHAMPIONSHIP_DIALOGUE] = legacy->skip_ineligible_car_dialogue != 0;
    }
    if (import_placement) {
        settings.values[SPAWN_LOCATION] = !legacy->skip_car_meet_on_startup ? SPAWN_DEFAULT
                                          : legacy->spawn_at_festival       ? SPAWN_FESTIVAL_SITE
                                                                      : SPAWN_CAR_MEET_ENTRANCE;
        settings.values[CAR_CHANGE_POSITION] =
            legacy->snap_car_to_road ? CAR_POSITION_NEAREST_ROAD : CAR_POSITION_SAME_LOCATION;
    }
    if (import_livery) {
        settings.values[LIVERY_RESOLUTION] = legacy->enable_4k_liveries != 0;
        settings.values[LIVERY_MSAA] = legacy->livery_msaa == 4;
        settings.values[LIVERY_SAMPLING] = legacy->livery_supersampling != 0;
    }
    pending_save = import_legacy = import_placement = import_livery = 0;
    save_settings();
    original_size=0;
}

void video_settings_apply(ModOptions *options) {
    options->enable_4k_liveries = settings.values[LIVERY_RESOLUTION];
    options->livery_msaa = settings.values[LIVERY_MSAA] ? 4 : 2;
    options->livery_supersampling = settings.values[LIVERY_SAMPLING];
    options->drift_camera = 1;
    options->smooth_sun_shadows = settings.values[REALTIME_SHADOWS] == SHADOWS_ON ? 1 : -1;
    options->photo_mode_samples = photo_samples[settings.values[PHOTO_SAMPLES_PRESET]];
    options->minimap_follows_camera = settings.values[MINIMAP_ORIENTATION];
    options->autodrive = settings.values[AUTODRIVE_MODE]!=0;
    options->autodrive_cinematic = settings.values[AUTODRIVE_CINEMATIC];
    options->skip_ineligible_car_dialogue = settings.values[SKIP_CHAMPIONSHIP_DIALOGUE];
    options->skip_car_meet_on_startup = settings.values[SPAWN_LOCATION] != SPAWN_DEFAULT;
    options->spawn_at_festival = settings.values[SPAWN_LOCATION] == SPAWN_FESTIVAL_SITE;
    options->snap_car_to_road = settings.values[CAR_CHANGE_POSITION] == CAR_POSITION_NEAREST_ROAD;
}

void video_settings_refresh_hud(void) {
    display_units_refresh();
    minimap_set_follow_camera(settings.values[MINIMAP_ORIENTATION]);
    autodrive_set_options(settings.values[AUTODRIVE_MODE]!=0, settings.values[AUTODRIVE_CINEMATIC]);
    road_set_enabled(settings.values[CAR_CHANGE_POSITION] == CAR_POSITION_NEAREST_ROAD);
}

unsigned video_setting_page(unsigned index) {
    if(index==SWITCH_HAZARDS_PHOTO || index==SWITCH_RADIO_SIGNALS)return CONTROLS_PAGE;
    if (index == AUTODRIVE_MODE || index == OPEN_WORLD_DRIVATARS || index == LAUNCH_CONTROL_ENABLED) {
        return DIFFICULTY_PAGE;
    }
    if (index == SKIP_CHAMPIONSHIP_DIALOGUE || index == BEN_PHOTO_DIALOGUE || index == ASHLEY_GARAGE_DIALOGUE ||
        index == HEAD_TO_HEAD_DIALOGUE ||
        index == CHECKPOINT_SOUND || index == MASTER_VOLUME) {
        return AUDIO_PAGE;
    }
    return index == RECOMMENDED_CARS || index == SHOW_ALL_EVENTS || index == CUSTOM_SHOWCASES ||
                   index == WHEELSPIN_NOTIFICATION || index == SKILL_POINT_NOTIFICATION ||
                   index == POWER_UNITS || index == SPRING_UNITS || index == SKILL_COUNTER_SHAKE || index == PLAYER_CHARACTER || index == SPEED_ZONE_VIGNETTE ||
                   index == VIGNETTE_EFFECT || index < CAMERA_SETTING_COUNT ||
                   (index >= MINIMAP_ORIENTATION && index <= CAR_CHANGE_POSITION)
               ? HUD_PAGE
               : VIDEO_PAGE;
}

void video_shutter_start(unsigned char *game){
    static const unsigned char shutter_signature[]={0xc4,0xc3,0x79,0x21,0x86,0x00,0x27,0x00,0x00,0x20,0xc4,0xc3,0x79,0x21,0x86,0x04,0x27,0x00,0x00,0x30,0xc4,0xc1,0x78,0x29,0x86,0x20,0x24,0x00,0x00};
    if(!shutter_install(game+0x10c2507,shutter_signature,sizeof(shutter_signature)-20,video_setting_get(MOTION_BLUR_SHUTTER)))
        log_append("VIDEO: motion blur shutter unavailable.\r\n");
}

void video_settings_reset_page(unsigned page) {
    if(page==VIDEO_PAGE)shutter_set(defaults.values[MOTION_BLUR_SHUTTER]);
    if(page==CONTROLS_PAGE)blinkers_cancel_input();
    for (unsigned index = 0; index < VIDEO_SETTING_COUNT; ++index) {
        if (video_setting_page(index) == page) {
            settings.values[index] = defaults.values[index];
        }
    }
    if (page == HUD_PAGE || page == DIFFICULTY_PAGE) {
        video_settings_refresh_hud();
    } else if (page == AUDIO_PAGE) {
        audio_volume_refresh();
    }
    save_settings();
}

static unsigned fov_setting(unsigned view) {
    return view == CAMERA_CHASE || view == CAMERA_CHASE_NEAR ? FOV_CHASE
           : view >= CAMERA_CHASE_FAR && view <= CAMERA_BUMPER
               ? FOV_FAR_CHASE + view - CAMERA_CHASE_FAR
               : CAMERA_SETTING_COUNT;
}

float camera_fov_degrees(unsigned view) {
    unsigned index = fov_setting(view);
    return index < CAMERA_SETTING_COUNT ? video_setting_get(index) * 0.5f : 0;
}

float camera_fov_default(unsigned view) {
    unsigned index = fov_setting(view);
    return index < CAMERA_SETTING_COUNT ? defaults.values[index] * 0.5f : 0;
}

int drift_view_enabled(unsigned view) {
    int mode = settings.values[DRIFT_MODE];
    return (mode == DRIFT_ON && view >= CAMERA_CHASE && view <= CAMERA_DRIVER) ||
           (mode == DRIFT_DRIVER_ONLY && view == CAMERA_DRIVER);
}

float drift_look_speed(unsigned view) {
    int speed = settings.values[view >= CAMERA_DRIVER ? DRIFT_DRIVER_SPEED : DRIFT_CHASE_SPEED];
    if (view >= CAMERA_DRIVER) {
        return 2 + speed * 0.1f;
    }
    return speed <= 50 ? 0.25f + speed * 0.015f : 1.0f + (speed - 50) * 0.06f;
}

float drift_sensitivity(unsigned view) {
    int sensitivity =
        settings.values[view >= CAMERA_DRIVER ? DRIFT_DRIVER_SENSITIVITY : DRIFT_CHASE_SENSITIVITY];
    return view >= CAMERA_DRIVER ? sensitivity * sensitivity / 10000.0f : sensitivity / 50.0f;
}

float clamp_drift_angle(unsigned view, float angle) {
    unsigned setting = view >= CAMERA_DRIVER ? DRIFT_DRIVER_RANGE : DRIFT_CHASE_RANGE;
    float range = settings.values[setting] *
                  (view >= CAMERA_DRIVER ? 0.7853981633974483f : 2.09439510239f) / 100;
    return angle < -range ? -range : angle > range ? range : angle;
}

float drift_angle(unsigned view, float angle) {
    angle *= drift_sensitivity(view);
    if (view >= CAMERA_DRIVER) {
        float range = clamp_drift_angle(view, 1);
        float magnitude = angle < 0 ? -angle : angle;
        float start = range * 0.75f, shoulder = range * 0.25f;
        if (shoulder > 0 && magnitude > start) {
            float excess = magnitude - start;
            magnitude = start + shoulder * excess / (shoulder + excess);
            return angle < 0 ? -magnitude : magnitude;
        }
    }
    return clamp_drift_angle(view, angle);
}

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) int Fh2TestDriftSettingGet(unsigned index) {
    return index < DRIFT_SETTING_COUNT ? video_setting_get(index) : 0;
}

__declspec(dllexport) int Fh2TestDriftSettingSet(unsigned index, int value) {
    return index < DRIFT_SETTING_COUNT && video_setting_set(index, value);
}

__declspec(dllexport) void Fh2TestDriftSettingsLoad(const wchar_t *directory) {
    video_settings_load(directory);
}

__declspec(dllexport) void Fh2TestDriftSettingsReset(void) {
    video_settings_reset();
}

__declspec(dllexport) int Fh2TestCameraSettingGet(unsigned index) {
    return video_setting_get(index);
}

__declspec(dllexport) int Fh2TestCameraSettingSet(unsigned index, int value) {
    return video_setting_set(index, value);
}

__declspec(dllexport) void Fh2TestSettingsSeed(ModOptions *options) {
    video_settings_seed(options);
    video_settings_apply(options);
}
#endif
