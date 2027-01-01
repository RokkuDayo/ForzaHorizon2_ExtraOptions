#include "fh2/blinkers.h"
#include "shared/shutter.h"
#include "fh2/photo_environment.h"
#include "fh2/driver_options.h"
#include "fh2ff/internal.h"
#include "fh2ff/settings.h"
#include "shared/localization.h"
#include <stddef.h>
#include "shared/ingame.h"

/* Extra Options' rows in the game's own Settings pages, as in FH2 (fh2/video_options.c, fh2/video_options_xaml.c,
   docs/fh2/VIDEO_OPTIONS_NOTES.md): Fast & Furious's Video, HUD, Difficulty and Audio pages are FH2's, byte for byte (Audio has no
   Radio DJ row), so the rows and their markup are FH2's, for the features Fast & Furious has.

    - The pages' XAML comes through the renderer's LoadComponent resource call (game+0x1712D47, to game+0xC795C0; FH2's
      0x16EBB37 / 0xAABEC0). That call is hooked: the game's resource is read first, and for A_VideoOptions,
      A_HudOptions A_AudioOptions and A_AssistOptions a copy with our rows is handed back instead (the game's reference-counted
      resource, allocated with the game's allocator), with a UTF-8 byte-order mark, which the game's XML reader needs.
    - The rows bind to properties of ours, laid out like the game's int, float and collection properties (their
      factories game+0xEF8AC0, 0xEF6B00, 0xEF7AA0), registered on the four pages' types (their type set-up
      game+0xEE4CA0, 0xD57630, 0xCA5F70, 0xCA59D0 and registries 0x35ADF70, 0x358C4B0, 0x357A460, 0x3579F50) with game+0x1586070.
    - Each page's reset (vtable slots 0x2EA7E58, 0x2E3ADA0, 0x2E03ED0, 0x2E02928) is hooked: the game's reset, then ours.
   The values are FH2FF_ExtraOptions.ini's, written back on each change. */

typedef struct {
    const wchar_t *section, *key;
    int fallback, low, high;
    int half; /* stored in half units (the FOVs), written as a decimal */
} SettingInfo;

static const SettingInfo info[FH2FF_SETTING_COUNT] = {
    {L"DriftCamera", L"Mode", 1, 0, 2, 0},
    {L"DriftCamera", L"ChaseSensitivity", 35, 0, 100, 0},
    {L"DriftCamera", L"ChaseSpeed", 70, 0, 100, 0},
    {L"DriftCamera", L"ChaseRange", 80, 0, 100, 0},
    {L"DriftCamera", L"DriverSensitivity", 70, 0, 100, 0},
    {L"DriftCamera", L"DriverSpeed", 55, 0, 100, 0},
    {L"DriftCamera", L"DriverRange", 65, 0, 100, 0},
    {L"CameraFOV", L"Chase", 97, 40, 240, 1},
    {L"CameraFOV", L"FarChase", 116, 40, 240, 1},
    {L"CameraFOV", L"Driver", 96, 40, 240, 1},
    {L"CameraFOV", L"Hood", 132, 40, 240, 1},
    {L"CameraFOV", L"Bumper", 96, 40, 240, 1},
    {L"SunShadows", L"Shadows", 0, 0, 1, 0},
    {L"In-game", L"PhotoSamplesPreset", 0, 0, 5, 0},
    {L"MinimapCamera", L"On", 1, 0, 1, 0},
    {L"Audio", L"MasterVolume", 100, 0, 100, 0},
    {L"Units", L"Power", 0, 0, 3, 0},
    {L"Presentation", L"SkillShake", 1, 0, 1, 0},
    {L"Presentation", L"SpeedZoneVignette", 1, 0, 1, 0},
    {L"Presentation", L"Vignette", 1, 0, 1, 0},
    {L"Driver", L"Model", 0, 0, 2147483647, 0},
    {L"Nitrous", L"On", 0, 0, 1, 0},
    {L"Nitrous", L"Refill", 40, 0, 300, 0},
    {L"In-game", L"LaunchControlEnabled", 0, 0, 1, 0},
    {L"In-game", L"HeadlightShadows", 1, 0, 1, 0},
    {L"In-game", L"SpringUnits", 0, 0, 3, 0},
    {L"In-game", L"SwitchHazardsPhoto", 1, 0, 1, 0},
    {L"In-game", L"SwitchRadioSignals", 0, 0, 1, 0},
    {L"In-game", L"CheckpointSound", 1, 0, 1, 0},
    {L"In-game", L"MotionBlurShutter", 1, 0, 2, 0},
};
static volatile LONG values[FH2FF_SETTING_COUNT];

static const char *const menu_keys[FH2FF_SETTING_COUNT] = {"DriftMode",
                                                           "DriftChaseSensitivity",
                                                           "DriftChaseSpeed",
                                                           "DriftChaseRange",
                                                           "DriftDriverSensitivity",
                                                           "DriftDriverSpeed",
                                                           "DriftDriverRange",
                                                           "FOVChase",
                                                           "FOVFarChase",
                                                           "FOVDriver",
                                                           "FOVHood",
                                                           "FOVBumper",
                                                           "RealtimeShadows",
                                                           "PhotoSamplesPreset",
                                                           "MinimapOrientation",
                                                           "MasterVolume",
                                                           "PowerUnits",
                                                           "SkillCounterShake",
                                                           "SpeedZoneVignette",
                                                           "VignetteEffect",
                                                           "PlayerCharacter",
                                                           "NitrousOn",
                                                           "NitrousRefill",
                                                           "LaunchControlEnabled",
                                                           "HeadlightShadows",
                                                           "SpringUnits",
                                                           "SwitchHazardsPhoto",
                                                           "SwitchRadioSignals",
                                                           "CheckpointSound",
                                                           "MotionBlurShutter"};

typedef struct {
    unsigned count;
    int seen[FH2FF_SETTING_COUNT], value[FH2FF_SETTING_COUNT];
} MenuSettings;
static int can_save;

static int menu_row(const char *key, const char *text, void *context) {
    MenuSettings *menu = context;
    for (unsigned i = 0; i < FH2FF_SETTING_COUNT; ++i) {
        if (!text_equal_ignore_case(key, menu_keys[i])) continue;
        if (!text) return 1;
        unsigned n;
        if (menu->seen[i] || !ini_number(&text, &n) || *text || n < (unsigned)info[i].low ||
            (n > (unsigned)info[i].high && !(i == FH2FF_SHADOWS && n == 2) &&
             !(i == FH2FF_SHUTTER && n == 250)))
            return -1;
        menu->seen[i] = 1;
        // INI 2 remains On. Retired Off (1) inherits the translation layer.
        menu->value[i] = i == FH2FF_SHADOWS ? n == 2 : (int)n;
        ++menu->count;
        return 1;
    }
    return 0;
}

static int emit_menu(IniOutput *out, void *context) {
    (void)context;
    for (unsigned i = 0; i < FH2FF_SETTING_COUNT; ++i)
        if (!ini_string(out, menu_keys[i]) || !ini_string(out, "=") ||
            !ini_uint(out, i == FH2FF_SHADOWS ? 2u * values[i] : (unsigned)values[i]) ||
            !ini_string(out, "\r\n"))
            return 0;
    return 1;
}

static void save_menu(void) {
    if (can_save && !ingame_only(fh2ff_ini_path(), menu_row, emit_menu, NULL))
        fh2ff_log("INI: could not save Fast & Furious menu settings.\r\n");
}

void fh2ff_settings_load(void) {
    MenuSettings menu = {0};
    can_save = ingame_only(fh2ff_ini_path(), menu_row, NULL, &menu);
    if (!can_save) fh2ff_log("INI: invalid menu settings, preserving original file.\r\n");
    // Import the original per-feature sections only before the first managed save.
    if (!can_save || menu.count) {
        for (unsigned i = 0; i < FH2FF_SETTING_COUNT; ++i)
            values[i] = can_save && menu.seen[i] ? menu.value[i] : info[i].fallback;
        if (menu.count < FH2FF_SETTING_COUNT) save_menu();
        return;
    }
    for (unsigned i = 0; i < FH2FF_SETTING_COUNT; ++i) {
        const SettingInfo *s = &info[i];
        int value;
        if (s->half) {
            float degrees = fh2ff_ini_float(s->section, s->key, (float)s->fallback * 0.5f);
            value = (int)(degrees * 2.0f + 0.5f);
        } else if (i == FH2FF_MASTER_VOLUME || i == FH2FF_NITROUS_REFILL) {
            value = (int)(fh2ff_ini_float(s->section, s->key, (float)s->fallback) + 0.5f);
        } else {
            value = fh2ff_ini_int(s->section, s->key, s->fallback);
        }
        if (i == FH2FF_SHADOWS) value = value == 2;
        values[i] = value >= s->low && value <= s->high ? value : s->fallback;
    }
    save_menu();
}

int fh2ff_setting(unsigned id) {
    return id < FH2FF_SETTING_COUNT ? (int)values[id] : 0;
}
int fh2ff_setting_default(unsigned id) {
    return id < FH2FF_SETTING_COUNT ? info[id].fallback : 0;
}

static int apply_setting(unsigned id, int value) {
    if (id >= FH2FF_SETTING_COUNT || value < info[id].low || value > info[id].high) return 0;
    if (id == FH2FF_SHUTTER && value == shutter_index(values[id])) return 0;
    if (InterlockedExchange(&values[id], value) == value) return 0;
    if (id == FH2FF_SHUTTER) shutter_set(value);
    if (id == FH2FF_SWAP_PHOTO || id == FH2FF_SWAP_RADIO) blinkers_cancel_input();
    if (id == FH2FF_POWER_UNITS || id == FH2FF_SPRING_UNITS)
        fh2ff_units_changed();
    else if (id == FH2FF_MASTER_VOLUME)
        fh2ff_audio_changed();
    return 1;
}

int fh2ff_setting_set(unsigned id, int value) {
    if (!apply_setting(id, value)) return 0;
    save_menu();
    return 1;
}

/* ---- the game's UI ---------------------------------------------------------------------------------------------- */

enum {
    LOAD_COMPONENT_CALL = 0x1712d47,
    GET_RESOURCE = 0xc795c0,
    DELETE_OBJECT = 0x25ed30,
    COLLECTION_TYPE = 0x1499af0,
    ALLOCATE_TYPED = 0x14695f0,
    COLLECTION_INIT = 0xb2a7d0,
    MAKE_STRING = 0x1425a40,
    INSERT_ITEM = 0xb8afc0,
    INT_PROPERTY = 0xef8ac0,
    COLLECTION_PROPERTY = 0xef7aa0,
    FLOAT_PROPERTY = 0xef6b00,
    REGISTER_PROPERTY = 0x1586070,
    ALLOCATE = 0x3286d0,
    FREE = 0x322a70,
    OBJECT_INIT = 0x1465c90,
    OBJECT_CLEANUP = 0x1469160,
    BOX_INT = 0x479fa0,
    BOX_FLOAT = 0x402860,
    PROPERTY_CHANGED = 0xd51ae0,
    TEXT_TABLES = 0x36cc1b0
};
enum { VIDEO_PAGE, HUD_PAGE, AUDIO_PAGE, DIFFICULTY_PAGE, CONTROLS_PAGE, PHOTO_PAGE, PAGES };
static const unsigned type_setup[PAGES] = {0xee4ca0, 0xd57630, 0xca5f70, 0xca59d0, 0xd23660, 0xdec070};
static const unsigned registries[PAGES] = {0x35adf70, 0x358c4b0, 0x357a460, 0x3579f50, 0x35848f0, 0x35960a0};
static const unsigned reset_slots[PAGES] = {0x2ea7e58, 0x2e3ada0, 0x2e03ed0, 0x2e02928, 0x2e29fb8};
static const unsigned reset_functions[PAGES] = {0xed43a0, 0xd4b420, 0xca1110, 0xca0e90, 0xd149f0};
/* The game's collection (the OnOff data source's): its vtables and where they go. */
static const unsigned collection_vtables[] = {0x2dffcf8, 0x2dffd70, 0x2dffdd0, 0x2dffde8, 0x2dffe08};
static const unsigned collection_offsets[] = {0, 0x30, 0x38, 0x40, 0x48};

/* The functions' first bytes, the same in both games: checked before anything is used. */
typedef struct {
    unsigned rva;
    unsigned char bytes[8];
} Code;
static const Code code_checks[] = {
    {GET_RESOURCE, {0x48, 0x83, 0xec, 0x18, 0x48, 0x8b, 0x41, 0x38}},
    {MAKE_STRING, {0x40, 0x57, 0x48, 0x83, 0xec, 0x30, 0x48, 0xc7}},
    {OBJECT_INIT, {0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83}},
    {ALLOCATE_TYPED, {0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83}},
    {REGISTER_PROPERTY, {0x48, 0x8b, 0x41, 0x40, 0x48, 0x89, 0x42, 0x08}},
    {ALLOCATE, {0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83}},
    {FREE, {0x48, 0x85, 0xc9, 0x74, 0x1d, 0x53, 0x48, 0x83}},
    {BOX_INT, {0x40, 0x53, 0x48, 0x83, 0xec, 0x30, 0x48, 0x8b}},
    {BOX_FLOAT, {0x40, 0x53, 0x48, 0x83, 0xec, 0x30, 0x48, 0x8b}},
    {COLLECTION_INIT, {0x48, 0x89, 0x4c, 0x24, 0x08, 0x55, 0x56, 0x57}},
    {INSERT_ITEM, {0x48, 0x8b, 0xc4, 0x57, 0x48, 0x81, 0xec, 0x80}},
    {INT_PROPERTY, {0x40, 0x57, 0x48, 0x83, 0xec, 0x30, 0x48, 0xc7}},
    {FLOAT_PROPERTY, {0x40, 0x57, 0x48, 0x83, 0xec, 0x30, 0x48, 0xc7}},
    {COLLECTION_PROPERTY, {0x40, 0x57, 0x48, 0x83, 0xec, 0x30, 0x48, 0xc7}},
    {PROPERTY_CHANGED, {0x40, 0x57, 0x48, 0x83, 0xec, 0x60, 0x48, 0xc7}},
    {0xd23660, {0x40, 0x53, 0x48, 0x81, 0xec, 0xd0, 0, 0}},
    {0xee4ca0, {0x40, 0x53, 0x48, 0x81, 0xec, 0xd0, 0x00, 0x00}},
    {0xd57630, {0x40, 0x53, 0x48, 0x81, 0xec, 0xd0, 0x00, 0x00}},
    {0xca59d0, {0x40, 0x53, 0x48, 0x81, 0xec, 0xd0, 0x00, 0x00}},
    {0xca5f70, {0x40, 0x53, 0x48, 0x81, 0xec, 0xd0, 0x00, 0x00}},
};

typedef struct {
    void **vtable;
    unsigned char header[0x20];
    void *getter, *setter, *unused;
    const char *name;
    void *type;
    unsigned long long flags;
} NativeProperty;
typedef struct NativePropertyLink {
    NativeProperty *property;
    struct NativePropertyLink *next;
} NativePropertyLink;
typedef struct {
    void **vtable;
    unsigned char header[0x20];
    char *bytes;
    int length;
    int capacity;
} NativeResource;
_Static_assert(sizeof(NativeProperty) == 0x58, "the game's property descriptor");
_Static_assert(offsetof(NativeResource, bytes) == 0x28, "the game's resource buffer");

#define GRID_HORIZON
#include "shared/photo_grid_ui.inl"
#include "fh2/photo_grid_viewport.inl"
enum {
    C_DRIFT,
    C_TOGGLE,
    C_SHADOWS,
    C_PHOTO,
    C_MINIMAP,
    C_POWER,
    C_CHARACTER,
    C_SPRING,
    C_SHUTTER,
    C_DRIVER,
    C_TIME,
    C_WEATHER,
    C_LIGHTS,
    C_GRID,
    COLLECTIONS
};
static const unsigned choice_counts[COLLECTIONS] = {3, 2, 2, 6, 2, 4, 0, 4, 3, 2, 2, 0, 3, GRID_VARIANTS + 1};
static const char *const collection_names[COLLECTIONS] = {
    "DriftModes",         "ToggleChoices",      "ShadowChoices",          "PhotoChoices",
    "MinimapChoices",     "PowerUnitChoices",   "PlayerCharacterChoices", "SpringUnitChoices",
    "ShutterChoices",     "PhotoDriverChoices", "PhotoTimeChoices",       "PhotoWeatherChoices",
    "PhotoLightsChoices", "PhotoGridChoices"};
enum {
    DRIVER = FH2FF_SETTING_COUNT + COLLECTIONS,
    LIGHTS,
    TIME_MODE,
    WEATHER,
    HOUR,
    POSITION,
    GRID_INDEX,
    PROPERTY_COUNT
};
static const char *const effect_names[] = {"PhotoDriver",  "PhotoLights", "PhotoTimeOfDay",
                                           "PhotoWeather", "PhotoHour",   "PhotoHourPosition",
                                           "PhotoGrid"};
static const char *const property_names[FH2FF_SETTING_COUNT] = {"DriftMode",
                                                                "DriftChaseSensitivity",
                                                                "DriftChaseSpeed",
                                                                "DriftChaseRange",
                                                                "DriftDriverSensitivity",
                                                                "DriftDriverSpeed",
                                                                "DriftDriverRange",
                                                                "FovChase",
                                                                "FovFarChase",
                                                                "FovDriver",
                                                                "FovHood",
                                                                "FovBumper",
                                                                "RealtimeShadows",
                                                                "PhotoSamplesPreset",
                                                                "MinimapOrientation",
                                                                "MasterVolume",
                                                                "PowerUnits",
                                                                "SkillCounterShake",
                                                                "SpeedZoneVignette",
                                                                "VignetteEffect",
                                                                "PlayerCharacter",
                                                                "NitrousOn",
                                                                "NitrousRefill",
                                                                "LaunchControlEnabled",
                                                                "HeadlightShadows",
                                                                "SpringUnits",
                                                                "SwitchHazardsPhoto",
                                                                "SwitchRadioSignals",
                                                                "CheckpointSound",
                                                                "MotionBlurShutter"};

static NativeProperty properties[PROPERTY_COUNT];
static NativePropertyLink links[PAGES][PROPERTY_COUNT];
static void *choices[COLLECTIONS];
static int registered[PAGES], initialized;
static void *resource_vtable[7];

typedef void **(*BoxFn)(void **, const void *);
typedef void **(*GetResourceFn)(void *, void **);
typedef void (*ResetFn)(void *);
static GetResourceFn game_resource;
static ResetFn game_reset[PAGES];

#define GAME(type, rva) ((type)(fh2ff_game + (rva)))

static int is_float(unsigned id) {
    return (id >= FH2FF_DRIFT_CHASE_SENSITIVITY && id <= FH2FF_FOV_BUMPER) || id == FH2FF_MASTER_VOLUME ||
           id == FH2FF_NITROUS_REFILL || id == HOUR || id == POSITION;
}

static unsigned page_of(unsigned id) {
    if (id == FH2FF_SWAP_PHOTO || id == FH2FF_SWAP_RADIO) return CONTROLS_PAGE;
    if (id == FH2FF_LAUNCH || id == FH2FF_NITROUS || id == FH2FF_NITROUS_REFILL) return DIFFICULTY_PAGE;
    return id == FH2FF_SHUTTER || id == FH2FF_NIGHT || id == FH2FF_SHADOWS || id == FH2FF_PHOTO_SAMPLES
               ? VIDEO_PAGE
           : (id == FH2FF_MASTER_VOLUME || id == FH2FF_CHECKPOINT) ? AUDIO_PAGE
                                                                   : HUD_PAGE;
}

static void release(void *object) {
    if (object && InterlockedDecrement((volatile LONG *)((unsigned char *)object + 0x10)) == 0)
        GAME(void (*)(void *), DELETE_OBJECT)(object);
}

static unsigned property_index(const NativeProperty *property) {
    uintptr_t at = (uintptr_t)property, first = (uintptr_t)properties;
    if (at < first || at - first >= sizeof(properties) || (at - first) % sizeof(*properties))
        return PROPERTY_COUNT;
    return (unsigned)((at - first) / sizeof(*properties));
}

static void **get_value(void **out, NativeProperty *property, void *page) {
    (void)page;
    unsigned index = property_index(property);
    *out = NULL;
    if (index == GRID_INDEX) return GAME(BoxFn, BOX_INT)(out, &grid_selection);
    if (index >= DRIVER && index < PROPERTY_COUNT) {
        if (index >= HOUR) {
            float hour = photo_environment_get(3) * (index == HOUR ? 0.25f : 1.0f / 95.0f);
            return GAME(BoxFn, BOX_FLOAT)(out, &hour);
        }
        int setting = index == DRIVER ? fh2ff_photo_hidden()
                                      : photo_environment_get(index == LIGHTS ? 2 : index - TIME_MODE);
        return GAME(BoxFn, BOX_INT)(out, &setting);
    }
    if (index >= FH2FF_SETTING_COUNT && index < DRIVER) {
        *out = choices[index - FH2FF_SETTING_COUNT];
        if (*out) InterlockedIncrement((volatile LONG *)((unsigned char *)*out + 0x10));
        return out;
    }
    if (index >= FH2FF_SETTING_COUNT) return out;
    int value = fh2ff_setting(index);
    if (index == FH2FF_PLAYER_CHARACTER) value = driver_model_index(value);
    if (index == FH2FF_SHUTTER) value = shutter_index(value);
    if (!is_float(index)) return GAME(BoxFn, BOX_INT)(out, &value);
    float number = info[index].half                ? value * 0.5f
                   : index == FH2FF_NITROUS_REFILL ? (float)value
                                                   : value / 100.0f;
    return GAME(BoxFn, BOX_FLOAT)(out, &number);
}

static void set_value(NativeProperty *property, void *page, void *boxed) {
    unsigned index = property_index(property);
    if (boxed && index == GRID_INDEX) {
        unsigned v;
        if (memory_read((unsigned char *)boxed + 0x28, &v, 4) && v <= GRID_VARIANTS &&
            v != (unsigned)grid_selection) {
            grid_selection = (int)v;
            GAME(void (*)(void *, void *), PROPERTY_CHANGED)(page, property);
        }
        return;
    }
    if (boxed && index >= DRIVER && index < PROPERTY_COUNT) {
        int v;
        if (index >= HOUR) {
            float f;
            if (!memory_read((unsigned char *)boxed + 0x28, &f, 4) ||
                !(f >= 0 && f <= (index == HOUR ? 23.75f : 1.0f)))
                return;
            v = (int)(f * (index == HOUR ? 4.0f : 95.0f) + 0.5f);
        } else if (!memory_read((unsigned char *)boxed + 0x28, &v, 4))
            return;
        if (index == DRIVER ? fh2ff_photo_hide(v)
                            : photo_environment_set(index >= HOUR     ? 3
                                                    : index == LIGHTS ? 2
                                                                      : index - TIME_MODE,
                                                    v)) {
            photo_environment_invalidate(page);
            GAME(void (*)(void *, void *), PROPERTY_CHANGED)(page, property);
            if (index >= HOUR)
                GAME(void (*)(void *, void *),
                     PROPERTY_CHANGED)(page, &properties[index == HOUR ? POSITION : HOUR]);
        }
        return;
    }
    if (!boxed || index >= FH2FF_SETTING_COUNT) return;
    int value;
    if (is_float(index)) {
        float number;
        if (!memory_read((unsigned char *)boxed + 0x28, &number, sizeof(number)) || !float_is_finite(number))
            return;
        if (info[index].half) {
            if (!(number >= 20.0f && number <= 120.0f)) return;
            value = (int)(number * 2.0f + 0.5f);
        } else if (index == FH2FF_NITROUS_REFILL) {
            if (!(number >= 0.0f && number <= 300.0f)) return;
            value = (int)(number + 0.5f);
        } else {
            if (!(number >= 0.0f && number <= 1.0f)) return;
            value = (int)(number * 100.0f + 0.5f);
        }
    } else if (!memory_read((unsigned char *)boxed + 0x28, &value, sizeof(value))) {
        return;
    }
    if (index == FH2FF_PLAYER_CHARACTER) value = driver_model_id((unsigned)value);
    if (fh2ff_setting_set(index, value)) GAME(void (*)(void *, void *), PROPERTY_CHANGED)(page, property);
}

/* The game's language, as Extra Options reads it in FH2 (shared/localization.c), at Fast & Furious's offset. */
static const LocalizedText *text(void) {
    return localized_text_from_tables(fh2ff_game ? fh2ff_game + TEXT_TABLES : NULL);
}

const LocalizedText *fh2ff_photo_text(void) {
    return text();
}

static const wchar_t *choice_text(unsigned collection, unsigned index, wchar_t driver[128]) {
    const LocalizedText *t = text();
    static const wchar_t *const samples[] = {NULL, L"256", L"512", L"1024", L"2048", L"4096"};
    static const wchar_t *const spring[] = {NULL, L"N/mm", L"lb/in", L"kgf/mm"};
    static const wchar_t *const power[] = {NULL, L"hp", L"PS", L"kW"};
    switch (collection) {
    case C_GRID:
        return index ? t->grid->labels[index - 1] : t->choices[2];
    case C_DRIVER:
        return index ? t->choices[2] : t->default_choice;
    case C_WEATHER:
        return index ? photo_environment_label(1, index) : t->default_choice;
    case C_LIGHTS:
        return photo_environment_label(2, index);
    case C_TIME:
        return photo_environment_label(0, index);
    case C_DRIFT:
        return t->choices[index];
    case C_TOGGLE:
        return t->choices[index ? 0 : 2];
    case C_SHUTTER:
        return t->motion_choices[index];
    case C_SHADOWS:
        return index ? t->choices[0] : t->default_choice;
    case C_PHOTO:
        return index ? samples[index] : t->default_choice;
    case C_MINIMAP:
        return t->minimap_choices[index];
    case C_SPRING:
        return index ? spring[index] : t->default_choice;
    case C_POWER:
        return index ? power[index] : t->default_choice;
    case C_CHARACTER:
        if (!index) return t->default_choice;
        driver_model_label_at(index, fh2ff_game + TEXT_TABLES, driver);
        return driver;
    }
    return NULL;
}

static unsigned character_revision;
static int make_choices(unsigned collection) {
    void *type = GAME(void *(*)(void *), COLLECTION_TYPE)(NULL);
    void *items = GAME(void *(*)(size_t, void *), ALLOCATE_TYPED)(0x58, type);
    if (!items) return 0;
    GAME(void (*)(void *), COLLECTION_INIT)(items);
    for (unsigned i = 0; i < ARRAY_COUNT(collection_vtables); ++i)
        *(void **)((unsigned char *)items + collection_offsets[i]) = fh2ff_game + collection_vtables[i];
    for (unsigned index = 0; index < (collection == C_WEATHER     ? photo_environment_count(1)
                                      : collection == C_CHARACTER ? driver_model_count()
                                                                  : choice_counts[collection]);
         ++index) {
        wchar_t driver[128];
        void *label = NULL;
        GAME(void **(*)(void **, const wchar_t *), MAKE_STRING)(&label,
                                                                choice_text(collection, index, driver));
        if (!label) {
            release(items);
            return 0;
        }
        GAME(void (*)(void *, int, void *), INSERT_ITEM)(items, (int)index, label);
        release(label);
    }
    if (collection == C_CHARACTER) character_revision = driver_model_revision();
    choices[collection] = items;
    return 1;
}

void fh2ff_photo_refresh(void *page) {
    grid_selection = 0;
    if (!registered[PHOTO_PAGE]) return;
    void *old = choices[C_WEATHER];
    if (make_choices(C_WEATHER)) {
        GAME(void (*)(void *, void *), PROPERTY_CHANGED)(page, &properties[FH2FF_SETTING_COUNT + C_WEATHER]);
        release(old);
    }
    for (unsigned i = DRIVER; i < PROPERTY_COUNT; ++i)
        GAME(void (*)(void *, void *), PROPERTY_CHANGED)(page, &properties[i]);
}

static int register_properties(unsigned page) {
    if (page == HUD_PAGE && initialized && character_revision != driver_model_revision()) {
        void *old = choices[C_CHARACTER];
        if (make_choices(C_CHARACTER)) release(old);
    }
    if (registered[page]) return 1;
    GAME(void (*)(void), type_setup[page])();
    if (!initialized) {
        for (unsigned i = 0; i < COLLECTIONS; ++i) {
            if (!make_choices(i)) {
                for (unsigned j = 0; j < i; ++j)
                    release(choices[j]), choices[j] = NULL;
                return 0;
            }
        }
        for (unsigned index = 0; index < PROPERTY_COUNT; ++index) {
            int collection = index >= FH2FF_SETTING_COUNT && index < DRIVER;
            unsigned factory = collection        ? COLLECTION_PROPERTY
                               : is_float(index) ? FLOAT_PROPERTY
                                                 : INT_PROPERTY;
            NativeProperty *property = &properties[index],
                           *model = GAME(NativeProperty * (*)(void), factory)();
            GAME(void (*)(void *), OBJECT_INIT)(property);
            property->vtable = model->vtable;
            memory_copy((unsigned char *)property + 0x28, (unsigned char *)model + 0x28, 0x30);
            property->name = index >= DRIVER ? effect_names[index - DRIVER]
                             : collection    ? collection_names[index - FH2FF_SETTING_COUNT]
                                             : property_names[index];
            property->getter = (void *)get_value;
            property->setter = collection ? NULL : (void *)set_value;
        }
        initialized = 1;
    }
    for (unsigned index = 0; index < PROPERTY_COUNT; ++index) {
        if ((page == CONTROLS_PAGE) != (index == FH2FF_SWAP_PHOTO || index == FH2FF_SWAP_RADIO)) continue;
        if (page == PHOTO_PAGE) {
            if (index < FH2FF_SETTING_COUNT + C_DRIVER) continue;
        } else if (index >= FH2FF_SETTING_COUNT + C_DRIVER)
            continue;
        links[page][index].property = &properties[index];
        GAME(void (*)(void *, NativePropertyLink *), REGISTER_PROPERTY)(fh2ff_game + registries[page],
                                                                        &links[page][index]);
    }
    registered[page] = 1;
    fh2ff_log(
        page == CONTROLS_PAGE     ? "CONTROLS: lighting switches registered.\r\n"
        : page == PHOTO_PAGE      ? "PHOTO MODE: Effects controls registered.\r\n"
        : page == VIDEO_PAGE      ? "SETTINGS: shadows and photo samples added to the Video page.\r\n"
        : page == DIFFICULTY_PAGE ? "SETTINGS: Launch Control added to Difficulty.\r\n"
        : page == HUD_PAGE
            ? "SETTINGS: HUD updated.\r\n"
            : "SETTINGS: master volume added to the Audio page.\r\n");
    return 1;
}

/* The game's page reset (Y), then its rows of ours back to their defaults. */
static void reset_page(void *page, unsigned which) {
    game_reset[which](page);
    int changed = 0;
    for (unsigned id = 0; id < FH2FF_SETTING_COUNT; ++id) {
        if (page_of(id) != which) continue;
        changed |= apply_setting(id, info[id].fallback);
        if (registered[which]) GAME(void (*)(void *, void *), PROPERTY_CHANGED)(page, &properties[id]);
    }
    if (changed) save_menu();
}
static void reset_video(void *page) {
    reset_page(page, VIDEO_PAGE);
}
static void reset_hud(void *page) {
    reset_page(page, HUD_PAGE);
}
static void reset_difficulty(void *page) {
    reset_page(page, DIFFICULTY_PAGE);
}
static void reset_controls(void *page) {
    reset_page(page, CONTROLS_PAGE);
}
static void reset_audio(void *page) {
    reset_page(page, AUDIO_PAGE);
}

/* ---- the pages' XAML (FH2's rows: fh2/video_options_xaml.c) ------------------------------------------------------ */

#define XAML_LIMIT 131072u

typedef struct {
    char *bytes;
    size_t length, capacity;
    int valid;
} Xaml;

static void put_bytes(Xaml *x, const char *bytes, size_t length) {
    if (!x->valid || length >= x->capacity - x->length) {
        x->valid = 0;
        return;
    }
    memory_copy(x->bytes + x->length, bytes, length);
    x->length += length;
}
static void put(Xaml *x, const char *text) {
    put_bytes(x, text, text_length(text));
}
static void put_attribute(Xaml *x, const char *text) {
    for (; text && *text; ++text) {
        const char *escaped = *text == '&'   ? "&amp;"
                              : *text == '<' ? "&lt;"
                              : *text == '>' ? "&gt;"
                              : *text == '"' ? "&quot;"
                                             : NULL;
        if (escaped)
            put(x, escaped);
        else
            put_bytes(x, text, 1);
    }
}

static void put_item(Xaml *x, const char *key, const char *heading, const char *heading_suffix,
                     const char *description) {
    put(x, "<local:TileMenuDataItem x:Key=\"");
    put(x, key);
    put(x, "\" Heading=\"");
    put_attribute(x, heading);
    if (heading_suffix) put_attribute(x, heading_suffix);
    put(x, "\" Description=\"");
    put_attribute(x, description);
    put(x, "\"/>");
}

static void put_spinner(Xaml *x, const char *key, const char *label, const char *property,
                        const char *collection) {
    put(x, "<local:SpinnerControl Tag=\"{StaticResource ");
    put(x, key);
    put(x, "}\" Style=\"{StaticResource A_Style_SpinnerControl_Default}\" Label=\"");
    put_attribute(x, label);
    put(x, "\" SelectedIndex=\"{Binding ");
    put(x, property);
    put(x, "}\" ItemsSource=\"{Binding ");
    put(x, collection);
    put(x, "}\"/>");
}

static void put_slider(Xaml *x, const char *key, const char *property, const char *style) {
    put(x, "<Slider Value=\"{Binding ");
    put(x, property);
    put(x, "}\" Tag=\"{StaticResource ");
    put(x, key);
    put(x, "}\" Style=\"{StaticResource ");
    put(x, style);
    put(x, "}\"/>");
}

static const char *const drift_keys[] = {"EO_DriftMode",  "EO_ChaseSensitivity",  "EO_ChaseSpeed",
                                         "EO_ChaseRange", "EO_DriverSensitivity", "EO_DriverSpeed",
                                         "EO_DriverRange"};
static const char *const fov_keys[] = {"EO_FovChase", "EO_FovFarChase", "EO_FovDriver", "EO_FovHood",
                                       "EO_FovBumper"};

static const char fov_style[] =
    "<local:NumUnitConverter x:Key=\"EO_FovDegrees\" FractionDigits=\"1\" ShowUnit=\"False\"/>"
    "<Style x:Key=\"EO_FovSlider\" TargetType=\"Slider\" BasedOn=\"{StaticResource A_Style_Slider_Options}\">"
    "<Setter Property=\"Minimum\" Value=\"20\"/><Setter Property=\"Maximum\" Value=\"120\"/>"
    "<Setter Property=\"SmallChange\" Value=\"0.5\"/>"
    "<Setter Property=\"Template\"><Setter.Value><ControlTemplate TargetType=\"Slider\">"
    "<Grid FocusManager.IsFocusScope=\"True\"><Grid.ColumnDefinitions><ColumnDefinition/><ColumnDefinition/></Grid.ColumnDefinitions>"
    "<local:FZTextBlock x:Name=\"PART_Label\" Text=\"{Binding Tag.Heading, RelativeSource={RelativeSource TemplatedParent}}\" "
    "Style=\"{StaticResource A_Style_SliderControlText}\" HorizontalAlignment=\"Left\"/>"
    "<DockPanel Grid.Column=\"1\">"
    "<local:FZTextBlock DockPanel.Dock=\"Right\" Width=\"64\" TextAlignment=\"Right\" HorizontalAlignment=\"Right\" "
    "Text=\"{Binding Value, RelativeSource={RelativeSource TemplatedParent}, Converter={StaticResource EO_FovDegrees}}\" "
    "Style=\"{StaticResource A_Style_SliderControlText}\"/>"
    "<Grid Margin=\"32, 0, 8, 0\" Height=\"22\"><local:FZMaterial x:Name=\"PART_SliderMaterial\" "
    "Color=\"{StaticResource A_Color_MediumGreyText}\"/>"
    "<Track x:Name=\"PART_Track\"><Track.DecreaseRepeatButton><RepeatButton x:Name=\"Left\" "
    "Style=\"{StaticResource A_Style_RepeatButton_Left_Unfocused}\"/></Track.DecreaseRepeatButton></Track>"
    "</Grid></DockPanel></Grid>"
    "<ControlTemplate.Triggers>"
    "<DataTrigger Binding=\"{Binding RelativeSource={RelativeSource Mode=FindAncestor, AncestorType=ListBoxItem}, "
    "Path=IsKeyboardFocusWithin}\" Value=\"True\">"
    "<Setter TargetName=\"PART_SliderMaterial\" Property=\"Color\" Value=\"{StaticResource A_Color_Header_Background}\"/>"
    "<Setter TargetName=\"Left\" Property=\"Style\" Value=\"{StaticResource A_Style_RepeatButton_Left_Focused}\"/>"
    "</DataTrigger></ControlTemplate.Triggers>"
    "</ControlTemplate></Setter.Value></Setter></Style>";

/* The refill slider: the FOV slider's look, 0 to 300 seconds in steps of 5, shown as a whole number. */
static void put_refill_style(Xaml *x, const char *label) {
    const char *style = fov_style;
    size_t length = text_length(style);
    /* the same template with its own keys, range and digits */
    static const char *const from[] = {
        "EO_FovDegrees",
        "EO_FovSlider",
        "FractionDigits=\"1\"",
        "Value=\"20\"",
        "Value=\"120\"",
        "Value=\"0.5\"",
        "{Binding Tag.Heading, RelativeSource={RelativeSource TemplatedParent}}"};
    static const char *const to[] = {"EO_RefillSeconds", "EO_RefillSlider", "FractionDigits=\"0\"",
                                     "Value=\"0\"",      "Value=\"300\"",   "Value=\"5\""};
    for (size_t i = 0; i < length && x->valid;) {
        unsigned j = 0;
        for (; j < ARRAY_COUNT(from); ++j) {
            size_t n = text_length(from[j]);
            if (length - i >= n && memory_equal(style + i, from[j], n)) break;
        }
        if (j < ARRAY_COUNT(from)) {
            if (j == ARRAY_COUNT(to))
                put_attribute(x, label);
            else
                put(x, to[j]);
            i += text_length(from[j]);
        } else {
            put_bytes(x, style + i, 1);
            ++i;
        }
    }
}

static void hud_resources(Xaml *x, const LocalizedText *t) {
    for (unsigned i = 0; i < ARRAY_COUNT(drift_keys); ++i) {
        put(x, "<local:TileMenuDataItem x:Key=\"");
        put(x, drift_keys[i]);
        put(x, "\" Heading=\"");
        put_attribute(x, t->camera);
        if (i) {
            if (i > 3) {
                put(x, " (");
                put_attribute(x, t->driver);
                put(x, ")");
            }
            put(x, " - ");
            put_attribute(x, t->parameters[(i - 1) % 3]);
        }
        put(x, "\" Description=\"");
        put_attribute(x, t->descriptions[i ? 1 + (i - 1) % 3 : 0]);
        put(x, "\"/>");
    }
    put(x, fov_style);
    for (unsigned i = 0; i < ARRAY_COUNT(fov_keys); ++i) {
        put(x, "<local:TileMenuDataItem x:Key=\"");
        put(x, fov_keys[i]);
        put(x, "\" Heading=\"");
        put_attribute(x, t->fov_label);
        put(x, " - ");
        put_attribute(x, t->fov_views[i]);
        put(x, "\" Description=\"");
        put_attribute(x, t->fov_description);
        put(x, "\"/>");
    }
    put_item(x, "EO_MinimapOrientation", t->settings_names[4], NULL, t->settings_descriptions[4]);
    put_item(x, "EO_PowerUnits", t->unit_names[0], NULL, t->unit_descriptions[0]);
    put_item(x, "EO_SpringUnits", t->unit_names[1], NULL, t->unit_descriptions[1]);
    put_item(x, "EO_SkillCounterShake", t->skill_counter_shake, NULL, t->skill_counter_shake_description);
    put_item(x, "EO_VignetteEffect", t->vignette_effect, NULL, t->vignette_effect_description);
    put_item(x, "EO_SpeedZoneVignette", t->speed_zone_vignette, NULL, t->speed_zone_vignette_description);
    put_item(x, "EO_PlayerCharacter", t->player_character, NULL, t->player_character_description);
}

static void hud_rows(Xaml *x, const LocalizedText *t) {
    put_spinner(x, "EO_DriftMode", t->camera, "DriftMode", "DriftModes");
    for (unsigned i = 1; i < ARRAY_COUNT(drift_keys); ++i)
        put_slider(x, drift_keys[i], property_names[FH2FF_DRIFT_MODE + i], "A_Style_Slider_Options");
    for (unsigned i = 0; i < ARRAY_COUNT(fov_keys); ++i)
        put_slider(x, fov_keys[i], property_names[FH2FF_FOV_CHASE + i], "EO_FovSlider");
    put_spinner(x, "EO_MinimapOrientation", t->settings_names[4], "MinimapOrientation", "MinimapChoices");
    put_spinner(x, "EO_SkillCounterShake", t->skill_counter_shake, "SkillCounterShake", "ToggleChoices");
    put_spinner(x, "EO_VignetteEffect", t->vignette_effect, "VignetteEffect", "ToggleChoices");
    put_spinner(x, "EO_SpeedZoneVignette", t->speed_zone_vignette, "SpeedZoneVignette", "ToggleChoices");
    put_spinner(x, "EO_PlayerCharacter", t->player_character, "PlayerCharacter", "PlayerCharacterChoices");
}

static void start_xaml(Xaml *x, const char *source, size_t length) {
    if (length < 3 || !memory_equal(source, "\xef\xbb\xbf", 3)) put_bytes(x, "\xef\xbb\xbf", 3);
}

/* HUD and Audio: rows at the end of the options list (and power units after the game's Units row). */
static size_t extend_list(unsigned page, const char *source, size_t length, char *out, size_t capacity) {
    if (page == CONTROLS_PAGE) {
        const char *list =
            text_find_unique(source, length, "<local:CommonListBox x:Name=\"BasicOptionsList\"");
        const char *tail =
            list ? text_find(list, length - (size_t)(list - source), "</local:CommonListBox>") : NULL;
        if (!tail || text_find(source, length, "SwitchHazardsPhoto")) return 0;
        Xaml x = {out, 0, capacity, 1};
        start_xaml(&x, source, length);
        put_bytes(&x, source, (size_t)(tail - source));
        for (unsigned i = 0; i < 2; ++i) {
            put(&x,
                "<local:SpinnerControl Style=\"{StaticResource A_Style_SpinnerControl_Default}\" Label=\"");
            put_attribute(&x, text()->control_switches[i]);
            put(&x, "\" SelectedIndex=\"{Binding ");
            put(&x, property_names[FH2FF_SWAP_PHOTO + i]);
            put(&x, "}\" ItemsSource=\"{Binding OnOffOptions}\"/>");
        }
        put_bytes(&x, tail, length - (size_t)(tail - source));
        return x.valid ? x.length : 0;
    }
    if (page == DIFFICULTY_PAGE) {
        const char *list = text_find_unique(source, length, "<local:CommonListBox x:Name=\"OptionsList\"");
        const char *tail =
            list ? text_find(list, length - (size_t)(list - source), "</local:CommonListBox>") : NULL;
        if (!tail || !text_find(list, (size_t)(tail - list), "x:Name=\"DrivatarDifficulty\"") ||
            text_find(source, length, "EO_LaunchControl"))
            return 0;
        Xaml x = {out, 0, capacity, 1};
        start_xaml(&x, source, length);
        const char *resources = text_find_unique(source, (size_t)(list - source), "</ResourceDictionary>");
        if (!resources) return 0;
        const NitrousText *r = &text()->nitrous_options;
        put_bytes(&x, source, (size_t)(resources - source));
        put_refill_style(&x, r->refill);
        put_bytes(&x, resources, (size_t)(tail - resources));
        put(&x,
            "<local:SpinnerControl x:Name=\"EO_LaunchControl\" Label=\"@eo:launch@\" "
            "ItemsSource=\"{Binding ToggleChoices}\" Style=\"{StaticResource A_Style_SpinnerControl_Default}\" "
            "SelectedIndex=\"{Binding LaunchControlEnabled}\" "
            "Tag=\"@eo:launchHelp@\"/>");
        /* Difficulty reads help text directly from Tag. */
        put(&x, "<local:SpinnerControl x:Name=\"EO_Nitrous\" Label=\"");
        put_attribute(&x, r->nitrous);
        put(&x,
            "\" ItemsSource=\"{Binding ToggleChoices}\" Style=\"{StaticResource A_Style_SpinnerControl_Default}\" "
            "SelectedIndex=\"{Binding NitrousOn}\" Tag=\"");
        put_attribute(&x, r->nitrous_description);
        put(&x, "\"/><Slider x:Name=\"EO_NitrousRefill\" Value=\"{Binding NitrousRefill}\" "
                "Style=\"{StaticResource EO_RefillSlider}\" Tag=\"");
        put_attribute(&x, r->refill_description);
        put(&x, "\"/>");
        put_bytes(&x, tail, length - (size_t)(tail - source));
        if (!x.valid || x.length >= capacity) return 0;
        out[x.length] = 0;
        return localize_markup(out, x.length, capacity, text());
    }
    const char *resources = text_find(source, length, "</ResourceDictionary>");
    const char *list = text_find(source, length, "<local:CommonListBox x:Name=\"OptionsList\"");
    const char *end =
        list ? text_find(list, length - (size_t)(list - source), "</local:CommonListBox>") : NULL;
    static const char width_688[] = "Width=\"688\"";
    const char *opening_end = list && end ? text_find(list, (size_t)(end - list), ">") : NULL;
    const char *width = opening_end ? text_find(list, (size_t)(opening_end - list), width_688) : NULL;
    if (!resources || !end || !width || resources >= width || width >= end ||
        text_find(source, length, page == HUD_PAGE ? "EO_MinimapOrientation" : "EO_MasterVolume"))
        return 0;
    static const char radio_tag[] = "<Slider Value=\"{Binding RadioVolume}\"";
    const char *radio = page == AUDIO_PAGE ? text_find_unique(list, (size_t)(end - list), radio_tag) : NULL;
    if (page == AUDIO_PAGE && !radio) return 0;
    static const char units_tag[] = "Tag=\"{StaticResource A_DataItem_Units}\"";
    const char *units = page == HUD_PAGE ? text_find_unique(list, (size_t)(end - list), units_tag) : NULL;
    const char *units_end = units ? text_find(units, (size_t)(end - units), "/>") : NULL;
    if (page == HUD_PAGE && !units_end) return 0;
    if (units_end) units_end += 2;
    const LocalizedText *t = text();
    Xaml x = {out, 0, capacity, 1};
    start_xaml(&x, source, length);
    static const char audio_style[] = "A_Style_Slider_Options_Audio_Min1";
    for (size_t i = 0; i < length && x.valid;) {
        const char *at = source + i;
        if (at == resources) {
            if (page == HUD_PAGE)
                hud_resources(&x, t);
            else {
                put_item(&x, "EO_CheckpointSound", t->settings_names[18], NULL, t->settings_descriptions[18]);
                put(&x, "<local:TileMenuDataItem x:Key=\"EO_MasterVolume\" Heading=\"");
                put_attribute(&x, t->master_volume);
                put(&x,
                    "\" Description=\"{local:Loc MyProfile.IDS_MasterGameVolumeDescription}\"/>"
                    "<Style x:Key=\"EO_AudioSlider\" TargetType=\"Slider\" "
                    "BasedOn=\"{StaticResource A_Style_Slider_Options_Audio_Min1}\"><Setter Property=\"Minimum\" Value=\"0\"/></Style>");
            }
        }
        if (at == radio) put_slider(&x, "EO_MasterVolume", "MasterVolume", "EO_AudioSlider");
        if (at == units_end) {
            put_spinner(&x, "EO_PowerUnits", t->unit_names[0], "PowerUnits", "PowerUnitChoices");
            put_spinner(&x, "EO_SpringUnits", t->unit_names[1], "SpringUnits", "SpringUnitChoices");
        }
        if (at == end && page == AUDIO_PAGE)
            put_spinner(&x, "EO_CheckpointSound", t->settings_names[18], "CheckpointSound", "ToggleChoices");
        if (at == end && page == HUD_PAGE) hud_rows(&x, t);
        if (page == AUDIO_PAGE && length - i >= sizeof(audio_style) - 1 &&
            memory_equal(at, audio_style, sizeof(audio_style) - 1)) {
            /* the game's audio sliders go down to 0, which the audio feature makes silent */
            put(&x, "EO_AudioSlider");
            i += sizeof(audio_style) - 1;
        } else if (at == width) {
            put(&x, page == HUD_PAGE ? "Width=\"1000\"" : width_688);
            i += sizeof(width_688) - 1;
        } else {
            put_bytes(&x, at, 1);
            ++i;
        }
    }
    if (!x.valid) return 0;
    out[x.length] = 0;
    return x.length;
}

/* Match the FH2 Video list and description panel. */
static size_t extend_video(const char *source, size_t length, char *out, size_t capacity) {
    const char *resources = text_find(source, length, "</ResourceDictionary>");
    const char *list = text_find(source, length, "<local:CommonListBox x:Name=\"OptionsList\"");
    const char *rows =
        list ? text_find(list, length - (size_t)(list - source), "</local:CommonListBox>") : NULL;
    const char *height = list && rows ? text_find(list, (size_t)(rows - list), "Height=\"110\"") : NULL;
    const char *description = text_find(
        source, length,
        "Height=\"100\" Width=\"806\" Template=\"{StaticResource A_ControlTemplate_DescriptionPanelContent}\"");
    if (!resources || !height || !rows || resources >= height || height >= rows ||
        text_find(source, length, "EO_RealtimeShadows"))
        return 0;
    const LocalizedText *t = text();
    Xaml x = {out, 0, capacity, 1};
    start_xaml(&x, source, length);
    for (size_t i = 0; i < length && x.valid;) {
        const char *at = source + i;
        if (at == resources) {
            put_item(&x, "EO_HeadlightShadows", t->settings_names[1], NULL, t->settings_descriptions[1]);
            put_item(&x, "EO_RealtimeShadows", t->settings_names[0], NULL, t->settings_descriptions[0]);
            put_item(&x, "EO_MotionBlurShutter", t->motion_label, NULL, t->motion_description);
            put_item(&x, "EO_PhotoSamplesPreset", t->settings_names[2], NULL, t->settings_descriptions[2]);
        }
        if (at == rows) {
            put_spinner(&x, "EO_HeadlightShadows", t->settings_names[1], "HeadlightShadows", "ToggleChoices");
            put_spinner(&x, "EO_MotionBlurShutter", t->motion_label, "MotionBlurShutter", "ShutterChoices");
            put_spinner(&x, "EO_PhotoSamplesPreset", t->settings_names[2], "PhotoSamplesPreset",
                        "PhotoChoices");
            put_spinner(&x, "EO_RealtimeShadows", t->settings_names[0], "RealtimeShadows", "ShadowChoices");
        }
        if (at == height) {
            put(&x, "Height=\"385\"");
            i += sizeof("Height=\"110\"") - 1;
        } else if (at == description) {
            put(&x, "Height=\"125\"");
            i += sizeof("Height=\"100\"") - 1;
        } else {
            put_bytes(&x, at, 1);
            ++i;
        }
    }
    if (!x.valid) return 0;
    out[x.length] = 0;
    return x.length;
}

static size_t ff_grid_layout(const char *src, size_t len, char *out, size_t cap) {
    size_t n = driver_photo_grid_xaml(src, len, out, cap, text()->grid->title);
    size_t extra = sizeof(grid_overlay) + sizeof(grid_gate) + 8;
    if (!n || n + extra >= cap) return 0;
    n = effects_viewport(out, n, cap - extra);
    const char *bar = text_find_unique(out, n, "<ContentControl x:Name=\"BottomBar\"");
    const char *panel = text_find_unique(out, n, "<StackPanel x:Name=\"StackPanel_CameraTelemetry\"");
    const char *end = text_find_unique(out, n, "<Canvas x:Name=\"Canvas_Watermark\"");
    if (!bar || !panel || !end || bar >= panel || panel >= end) return 0;
    size_t offsets[] = {end - out, panel - out, bar - out};
    const char *chunks[] = {"</Grid>", grid_gate, grid_overlay};
    size_t sizes[] = {7, sizeof(grid_gate) - 1, sizeof(grid_overlay) - 1};
    for (unsigned i = 0; i < 3; i++) {
        for (size_t j = n + 1; j > offsets[i]; --j)
            out[j - 1 + sizes[i]] = out[j - 1];
        memory_copy(out + offsets[i], chunks[i], sizes[i]);
        n += sizes[i];
    }
    return n;
}

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) size_t FfTestGrid(const char *src, size_t len, char *out, size_t cap) {
    return ff_grid_layout(src, len, out, cap);
}
static int page_kind(const char *bytes, size_t length);
__declspec(dllexport) size_t FfTestOptions(unsigned page, const char *source, size_t length, char *out) {
    if (page_kind(source, length) != (int)page || page_of(FH2FF_LAUNCH) != DIFFICULTY_PAGE) return 0;
    if (page == PHOTO_PAGE) return ff_grid_layout(source, length, out, XAML_LIMIT);
    return page == VIDEO_PAGE ? extend_video(source, length, out, XAML_LIMIT)
                              : extend_list(page, source, length, out, XAML_LIMIT);
}
#endif

static int page_kind(const char *bytes, size_t length) {
    if (text_find(bytes, length, "x:Class=\"ForzaUI.A_ControllerOptions\"")) return CONTROLS_PAGE;
    if (fh2ff_photo_ready() && driver_photo_is_xaml(bytes, length)) return PHOTO_PAGE;
    if (text_find(bytes, length, "<!-- EO:StandaloneOptionsPage -->")) return -1;
    if (text_find(bytes, length, "x:Class=\"ForzaUI.Scenes.Anthem.A_AssistOptions\"")) return DIFFICULTY_PAGE;
    if (text_find(bytes, length, "x:Class=\"ForzaUI.A_VideoOptions\"")) return VIDEO_PAGE;
    if (text_find(bytes, length, "x:Class=\"ForzaUI.A_HudOptions\"")) return HUD_PAGE;
    if (text_find(bytes, length, "x:Class=\"ForzaUI.A_AudioOptions\"")) return AUDIO_PAGE;
    return -1;
}

static void *delete_resource(NativeResource *resource, unsigned flags) {
    GAME(void (*)(void *), OBJECT_CLEANUP)(resource);
    if (flags & 1) GAME(void (*)(void *), FREE)(resource);
    return resource;
}

/* The changed copy handed to the parser instead of the game's resource. */
static void **hand_over(NativeResource *original, NativeResource *replacement, char *bytes, size_t length,
                        void **out) {
    /* the parser's stream owns the buffer through the game's reference count */
    GAME(void (*)(void *), OBJECT_INIT)(replacement);
    memory_copy(resource_vtable, original->vtable - 1, sizeof(resource_vtable));
    resource_vtable[1] = (void *)delete_resource;
    replacement->vtable = resource_vtable + 1;
    replacement->bytes = bytes;
    replacement->length = (int)length;
    replacement->capacity = (int)XAML_LIMIT;
    *out = replacement;
    release(original);
    return out;
}

static void **on_resource(void *reader, void **out) {
    fh2ff_start_plugins(); /* the game is set up: its first UI page (once; plugins_start returns at once after) */
    game_resource(reader, out);
    NativeResource *original = *out;
    if (!original || !original->bytes || original->length <= 0 || original->length > (int)(XAML_LIMIT / 2))
        return out;
    int page = page_kind(original->bytes, (size_t)original->length);
    if (page < 0) return out;
    NativeResource *replacement = GAME(void *(*)(size_t), ALLOCATE)(sizeof(NativeResource) + XAML_LIMIT);
    if (!replacement) return out;
    char *bytes = (char *)(replacement + 1);
    size_t length =
        page == PHOTO_PAGE ? ff_grid_layout(original->bytes, (size_t)original->length, bytes, XAML_LIMIT)
        : page == VIDEO_PAGE
            ? extend_video(original->bytes, (size_t)original->length, bytes, XAML_LIMIT)
            : extend_list((unsigned)page, original->bytes, (size_t)original->length, bytes, XAML_LIMIT);
    if (!length || !register_properties((unsigned)page)) {
        GAME(void (*)(void *), FREE)(replacement);
        fh2ff_log("SETTINGS: the page's layout isn't as expected; the game's page stays as it is.\r\n");
        return out;
    }
    return hand_over(original, replacement, bytes, length, out);
}

static int start(void) {
    static const unsigned char shutter_signature[] = {
        0xc4, 0xe3, 0x79, 0x21, 0x86, 0x00, 0x27, 0x00, 0x00, 0x20, 0xc4, 0xe3, 0x79, 0x21,
        0x86, 0x04, 0x27, 0x00, 0x00, 0x30, 0xc5, 0xf8, 0x29, 0x86, 0x20, 0x24, 0x00, 0x00};
    if (!shutter_install(fh2ff_game + 0x10e8ed9, shutter_signature, sizeof(shutter_signature) - 20,
                         fh2ff_setting(FH2FF_SHUTTER)))
        fh2ff_log("VIDEO: motion blur shutter unavailable.\r\n");
    int ok = fh2ff_calls(LOAD_COMPONENT_CALL, GET_RESOURCE);
    for (unsigned i = 0; ok && i < ARRAY_COUNT(code_checks); ++i)
        ok = fh2ff_code_is(code_checks[i].rva, code_checks[i].bytes, sizeof(code_checks[i].bytes));
    for (unsigned i = 0; ok && i < PHOTO_PAGE; ++i) {
        void *slot;
        ok = memory_read_pointer(fh2ff_game + reset_slots[i], &slot) &&
             slot == fh2ff_game + reset_functions[i];
    }
    if (!ok) {
        fh2ff_log(
            "SETTINGS: page signature mismatch. INI only.\r\n");
        return 0;
    }
    static void *const resets[PAGES] = {(void *)reset_video, (void *)reset_hud, (void *)reset_audio,
                                        (void *)reset_difficulty, (void *)reset_controls};
    for (unsigned i = 0; i < PHOTO_PAGE; ++i)
        if (!fh2ff_hook_pointer(reset_slots[i], resets[i], (void **)&game_reset[i])) return 0;
    if (!fh2ff_hook_call(LOAD_COMPONENT_CALL, (void *)on_resource, (void **)&game_resource)) return 0;
    fh2ff_settings_hooked();
    fh2ff_log(
        "SETTINGS: menu hooks installed.\r\n");
    return 1;
}

const Fh2ffFeature fh2ff_settings = {"settings", start};
