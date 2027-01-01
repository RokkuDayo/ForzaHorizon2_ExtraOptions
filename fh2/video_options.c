#include "fh2/garage_favorites.h"
#include "shared/shutter.h"
#include "fh2/features.h"
#include "shared/logging.h"
#include "shared/support.h"
#include "shared/localization.h"
#include "fh2/video_options_xaml.h"
#include "fh2/video_settings.h"
#include "fh2/manufacturer_jump.h"
#include "fh2/pause_menu.h"
#include "fh2/driver_options.h"
#include "fh2/photo_environment.h"
#include "fh2/offline_events.h"
#include "fh2/bindings.h"
#include "fh2/photo_parts.h"

#define RESOURCE_THUNK_RVA 0x13fe354u
#define RESET_SLOT_RVA (0x2e60370u + 0x590u)
#define XAML_LIMIT 131072u

enum {
    NATIVE_DELETE_OBJECT = 0x257730,
    NATIVE_COLLECTION_TYPE = 0x1476110,
    NATIVE_ALLOCATE_TYPED = 0x14424e0,
    NATIVE_COLLECTION_INIT = 0xaefd60,
    NATIVE_MAKE_STRING = 0x13fe8e0,
    NATIVE_INSERT_ITEM = 0xb52170,
    NATIVE_REGISTER_VIDEO_TYPE = 0xeca710,
    NATIVE_REGISTER_HUD_TYPE = 0xd453d0,
    HUD_TYPE_REGISTRY = 0x35235e0,
    NATIVE_RESET_HUD = 0xd33ae0,
    NATIVE_INT_PROPERTY = 0xed81f0,
    NATIVE_COLLECTION_PROPERTY = 0xed77d0,
    NATIVE_FLOAT_PROPERTY = 0xed6e90,
    NATIVE_REGISTER_PROPERTY = 0x155ee30,
    VIDEO_TYPE_REGISTRY = 0x35470d0,
    NATIVE_ALLOCATE = 0x3229c0,
    NATIVE_FREE = 0x31c7b0,
    NATIVE_GET_RESOURCE = 0xaabec0,
    NATIVE_RESET_VIDEO = 0xebf060,
    NATIVE_OBJECT_INIT = 0x143eb80,
    NATIVE_OBJECT_CLEANUP = 0x1442050,
    NATIVE_BOX_INT = 0x4702d0,
    NATIVE_BOX_FLOAT = 0x3f5990,
    NATIVE_PROPERTY_CHANGED = 0xcf9c60,
};

typedef struct {
    void **vtable;
    unsigned char header[0x20];
    void *getter, *setter, *unused;
    const char *name;
    void *type;
    uint64_t flags;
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

_Static_assert(sizeof(NativeProperty) == 0x58, "Native property descriptor");
_Static_assert(offsetof(NativeResource, bytes) == 0x28, "Native resource buffer");

typedef void *(*Allocate)(size_t);
typedef void (*Free)(void *);
typedef void (*ObjectInitialize)(void *);
typedef void *(*PropertyFactory)(void);
typedef void *(*TypeFactory)(void *);
typedef void **(*BoxValue)(void **, const void *);
typedef void **(*GetResource)(void *, void **);
typedef void (*PropertyChanged)(void *, void *);
typedef void (*ResetOptions)(void *);
typedef void **(*MakeString)(void **, const wchar_t *);
typedef void (*InsertItem)(void *, int, void *);

enum {
    CHOICES_DRIFT,
    CHOICES_TOGGLE,
    CHOICES_PHOTO,
    CHOICES_MINIMAP,
    CHOICES_SPAWN,
    CHOICES_CAR_POSITION,
    CHOICES_SHADOWS,
    CHOICES_LIVERY_RESOLUTION,
    CHOICES_LIVERY_MSAA,
    CHOICES_LIVERY_SAMPLING,
    CHOICES_POWER_UNITS,
    CHOICES_SPRING_UNITS,
    CHOICES_CHARACTER,
    CHOICES_DRIVER_VISIBILITY,
    CHOICES_AUTODRIVE,
    CHOICES_SHUTTER,
    CHOICES_PHOTO_TIME,
    CHOICES_PHOTO_WEATHER,
    CHOICES_PHOTO_LIGHTS,
    CHOICES_PHOTO_GRID,
    CHOICE_COLLECTION_COUNT
};

enum {
    PHOTO_DRIVER_PROPERTY = VIDEO_SETTING_COUNT + CHOICE_COLLECTION_COUNT,
    PHOTO_TIME_PROPERTY,
    PHOTO_WEATHER_PROPERTY,
    PHOTO_LIGHTS_PROPERTY,
    PHOTO_HOUR_PROPERTY,
    PHOTO_HOUR_POSITION_PROPERTY,
    PHOTO_GRID_PROPERTY,
    GRID_FLAGS,
    PART_PROPERTY = GRID_FLAGS + 1 + GRID_VARIANTS,
    PROPERTY_COUNT = PART_PROPERTY + 2 + 3 * PART_COUNT
};

static unsigned char *image;
static int photo_grid;
static Allocate allocate;
static Free free_object;
static GetResource native_resource;
static ResetOptions native_reset, native_hud_reset, native_audio_reset, native_difficulty_reset,
    native_controls_reset;
static ObjectInitialize object_initialize, object_cleanup;
static BoxValue box_int, box_float;
static PropertyChanged property_changed;
static NativeProperty properties[PROPERTY_COUNT];
static NativePropertyLink links[SETTINGS_PAGE_COUNT][PROPERTY_COUNT];
static void *choices[CHOICE_COLLECTION_COUNT];
static const unsigned choice_counts[] = {3, 2, 6, 2, 3, 2, 2, 2, 2, 2,
                                         4, 4, 0, 2, 3, 3, 5, 1, 3, GRID_VARIANTS + 1};
static void *registered_image[SETTINGS_PAGE_COUNT], *initialized_image;
static void *resource_vtable[7];
static unsigned char resource_thunk[12], reset_original[8], reset_callback[8], hud_reset_original[8],
    hud_reset_callback[8], audio_reset_original[8], audio_reset_callback[8], difficulty_reset_original[8],
    difficulty_reset_callback[8], controls_reset_original[8], controls_reset_callback[8];
static const unsigned char unused_thunk[12] = {0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc,
                                               0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc};
static const unsigned char *const accepted_thunk[] = {unused_thunk, resource_thunk};
static const unsigned char *const accepted_reset[] = {reset_original, reset_callback};
static const unsigned char *const accepted_hud_reset[] = {hud_reset_original, hud_reset_callback};

static const unsigned native_type_initializers[] = {
    NATIVE_REGISTER_VIDEO_TYPE, NATIVE_REGISTER_HUD_TYPE, 0xc803c0, 0xe63410, 0xc7fe20, 0xdd3de0, 0xd012e0};
static const unsigned type_registries[] = {VIDEO_TYPE_REGISTRY, HUD_TYPE_REGISTRY, 0x35107b0, 0x353c200,
                                           0x3510180,           0x352d360,         0x351bbb0};
static const unsigned char *const accepted_controls_reset[] = {controls_reset_original,
                                                               controls_reset_callback};
static const unsigned char *const accepted_audio_reset[] = {audio_reset_original, audio_reset_callback};

static const unsigned char *const accepted_difficulty_reset[] = {difficulty_reset_original,
                                                                 difficulty_reset_callback};

static const char *const property_names[] = {"DriftMode",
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
                                             NULL,
                                             "PhotoSamplesPreset",
                                             NULL,
                                             "MinimapOrientation",
                                             "AutodriveCinematic",
                                             "IneligibleCarDialogue",
                                             "SpawnLocation",
                                             "CarChangePosition",
                                             "LiveryResolution",
                                             "LiveryMsaa",
                                             "LiverySampling",
                                             "ShowAllEvents",
                                             NULL,
                                             "CustomShowcases",
                                             "BenPhotoDialogue",
                                             "AshleyGarageDialogue",
                                             "WheelspinNotification",
                                             "CheckpointSound",
                                             "MasterVolume",
                                             "OpenWorldDrivatars",
                                             "SkillPointNotification",
                                             "PowerUnits",
                                             "SpringUnits",
                                             "SkillCounterShake",
                                             "PlayerCharacter",
                                             "SpeedZoneVignette",
                                             "VignetteEffect",
                                             "SwitchHazardsPhoto",
                                             "SwitchRadioSignals",
                                             "RecommendedCars",
                                             "HeadToHeadDialogue",
                                             "AutodriveMode",
                                             "LaunchControlEnabled",
                                             "HeadlightShadows",
                                             "MotionBlurShutter",
                                             "DriftModes",
                                             "ToggleChoices",
                                             "PhotoChoices",
                                             "MinimapChoices",
                                             "SpawnChoices",
                                             "CarPositionChoices",
                                             "ShadowChoices",
                                             "LiveryResolutionChoices",
                                             "LiveryMsaaChoices",
                                             "LiverySamplingChoices",
                                             "PowerUnitChoices",
                                             "SpringUnitChoices",
                                             "PlayerCharacterChoices",
                                             "PhotoDriverChoices",
                                             "AutodriveChoices",
                                             "ShutterChoices",
                                             "PhotoTimeChoices",
                                             "PhotoWeatherChoices",
                                             "PhotoLightsChoices",
                                             "PhotoGridChoices",
                                             "PhotoDriver",
                                             "PhotoTimeOfDay",
                                             "PhotoWeather",
                                             "PhotoLights",
                                             "PhotoHour",
                                             "PhotoHourPosition",
                                             "PhotoGrid",
                                             "EOGridOff",
                                             "EOGrid1White",
                                             "EOGrid1Black",
                                             "EOGrid1HWhite",
                                             "EOGrid1HBlack",
                                             "EOGrid2White",
                                             "EOGrid2Black",
                                             "EOGrid2HWhite",
                                             "EOGrid2HBlack",
                                             "EOGrid2VWhite",
                                             "EOGrid2VBlack",
                                             "EOGrid2HVWhite",
                                             "EOGrid2HVBlack",
                                             "EOGrid3White",
                                             "EOGrid3Black",
                                             "EOGrid3HWhite",
                                             "EOGrid3HBlack",
                                             "EOGrid4White",
                                             "EOGrid4Black",
                                             "EOGrid5White",
                                             "EOGrid5Black",
                                             "EOGrid6White",
                                             "EOGrid6Black",
                                             "EOGrid6HWhite",
                                             "EOGrid6HBlack",
                                             "EOGrid6VWhite",
                                             "EOGrid6VBlack",
                                             "EOGrid6HVWhite",
                                             "EOGrid6HVBlack",
                                             "EOGrid7White",
                                             "EOGrid7Black",
                                             "EOGrid7HWhite",
                                             "EOGrid7HBlack",
                                             "EOGrid7VWhite",
                                             "EOGrid7VBlack",
                                             "EOGrid7HVWhite",
                                             "EOGrid7HVBlack",
                                             "EOVehicleParts",
                                             "EOPartsPrompt",
#define PART_NAMES(id, label) "EOHas" #id, "EOSelect" #id, "EOOpen" #id,
                                             PHOTO_PARTS(PART_NAMES)
#undef PART_NAMES
};
#include "fh2/photo_parts_ui.inl"

static void release_object(void *object) {
    if (object && InterlockedDecrement((volatile LONG *)((unsigned char *)object + 0x10)) == 0) {
        ((void (*)(void *))(image + NATIVE_DELETE_OBJECT))(object);
    }
}

static unsigned property_index(const NativeProperty *property) {
    uintptr_t address = (uintptr_t)property;
    uintptr_t first = (uintptr_t)properties;
    size_t offset = address - first;
    if (address < first || offset >= sizeof(properties) || offset % sizeof(*properties)) {
        return ARRAY_COUNT(properties);
    }
    return (unsigned)(offset / sizeof(*properties));
}

static int make_choices(unsigned collection);
static unsigned character_revision;

static void **get_value(void **output, NativeProperty *property, void *page) {
    (void)page;
    unsigned index = property_index(property);
    *output = NULL;
    if (index == PHOTO_GRID_PROPERTY) return box_int(output, &photo_grid);
    if (index >= GRID_FLAGS && index < PROPERTY_COUNT) {
        unsigned char value = index < PART_PROPERTY ? (unsigned)photo_grid == index - GRID_FLAGS
                                                    : photo_parts_flag(index - PART_PROPERTY);
        return ((void **(*)(void **, unsigned char *))(image + 0x4702f0))(output, &value);
    }
    if (index == PHOTO_HOUR_POSITION_PROPERTY) {
        float value = photo_environment_get(3) / 95.0f;
        return box_float(output, &value);
    }
    if (index == PHOTO_HOUR_PROPERTY) {
        float value = photo_environment_get(3) * 0.25f;
        return box_float(output, &value);
    }
    if (index >= PHOTO_DRIVER_PROPERTY && index < ARRAY_COUNT(properties)) {
        int value = index == PHOTO_DRIVER_PROPERTY ? driver_photo_get()
                                                   : photo_environment_get(index - PHOTO_TIME_PROPERTY);
        return box_int(output, &value);
    }
    if (index == VIDEO_SETTING_COUNT + CHOICES_CHARACTER && character_revision != driver_model_revision()) {
        void *old = choices[CHOICES_CHARACTER];
        if (make_choices(CHOICES_CHARACTER)) release_object(old);
    }
    if (index >= VIDEO_SETTING_COUNT && index < PHOTO_DRIVER_PROPERTY) {
        *output = choices[index - VIDEO_SETTING_COUNT];
        if (*output) {
            InterlockedIncrement((volatile LONG *)((unsigned char *)*output + 0x10));
        }
    } else if (index == DRIFT_MODE || (index >= CAMERA_SETTING_COUNT && index != MASTER_VOLUME)) {
        int value = video_setting_get(index);
        if (index == SKIP_CHAMPIONSHIP_DIALOGUE) value = !value;
        if (index == MOTION_BLUR_SHUTTER) value = shutter_index(value);
        if (index == PLAYER_CHARACTER) value = driver_model_index(value);
        box_int(output, &value);
    } else if (index < VIDEO_SETTING_COUNT) {
        float value = index == MASTER_VOLUME          ? video_setting_get(index) / 100.0f
                      : (index < DRIFT_SETTING_COUNT) ? video_setting_get(index) / 100.0f
                                                      : video_setting_get(index) * 0.5f;
        box_float(output, &value);
    }
    return output;
}

static void set_value(NativeProperty *property, void *page, void *boxed) {
    unsigned index = property_index(property);
    if (!boxed || index >= ARRAY_COUNT(properties) ||
        (index >= VIDEO_SETTING_COUNT && index < PHOTO_DRIVER_PROPERTY)) {
        return;
    }
    if (index == PHOTO_HOUR_PROPERTY || index == PHOTO_HOUR_POSITION_PROPERTY) {
        float value;
        int position = index == PHOTO_HOUR_POSITION_PROPERTY;
        if (!memory_read((unsigned char *)boxed + 0x28, &value, 4) || !float_is_finite(value) || value < 0 ||
            value > (position ? 1.0f : 23.75f))
            return;
        if (photo_environment_set(3, (int)(value * (position ? 95.0f : 4.0f) + 0.5f))) {
            photo_environment_invalidate(page);
            property_changed(page, &properties[PHOTO_HOUR_PROPERTY]);
            property_changed(page, &properties[PHOTO_HOUR_POSITION_PROPERTY]);
        }
        return;
    }
    int value;
    if (index == DRIFT_MODE || (index >= CAMERA_SETTING_COUNT && index != MASTER_VOLUME)) {
        if (!memory_read((unsigned char *)boxed + 0x28, &value, sizeof(value))) {
            return;
        }
    } else {
        float number;
        if (!memory_read((unsigned char *)boxed + 0x28, &number, sizeof(number)) ||
            !float_is_finite(number)) {
            return;
        }
        if (index < DRIFT_SETTING_COUNT || index == MASTER_VOLUME) {
            if (!(number >= 0 && number <= 1)) {
                return;
            }
            value = (int)(number * 100 + 0.5f);
        } else {
            if (!(number >= FOV_MIN_DEGREES && number <= FOV_MAX_DEGREES)) {
                return;
            }
            value = (int)(number * 2 + 0.5f);
        }
    }
    if (index == PHOTO_GRID_PROPERTY) {
        if ((unsigned)value >= choice_counts[CHOICES_PHOTO_GRID] || value == photo_grid) return;
        int old = photo_grid;
        photo_grid = value;
        property_changed(page, &properties[GRID_FLAGS + old]);
        property_changed(page, &properties[GRID_FLAGS + value]);
        property_changed(page, property);
        return;
    }
    if (index == SKIP_CHAMPIONSHIP_DIALOGUE) value = !value;
    if (index == MOTION_BLUR_SHUTTER && value == shutter_index(video_setting_get(index))) return;
    if (index == PLAYER_CHARACTER) {
        value = driver_model_id((unsigned)value);
        if (value < 0) return;
    }
    if (index == PHOTO_DRIVER_PROPERTY ? driver_photo_set(value)
        : index >= PHOTO_TIME_PROPERTY ? photo_environment_set(index - PHOTO_TIME_PROPERTY, value)
                                       : video_setting_set(index, value)) {
        if (index >= PHOTO_DRIVER_PROPERTY) photo_environment_invalidate(page);
        property_changed(page, property);
    }
}

static const wchar_t *choice_text(unsigned collection, unsigned index) {
    const LocalizedText *text = fh2_localized_text(image);
    static const wchar_t *const photo_samples[] = {NULL, L"256", L"512", L"1024", L"2048", L"4096"};
    switch (collection) {
    case CHOICES_CHARACTER: {
        static wchar_t label[128];
        if (!index) return text->default_choice;
        driver_model_label(index, label);
        return label;
    }
    case CHOICES_PHOTO_GRID:
        return index ? text->grid->labels[index - 1] : text->choices[2];
    case CHOICES_PHOTO_LIGHTS:
        return index ? text->choices[index == 1 ? 2 : 0] : text->default_choice;
    case CHOICES_PHOTO_TIME:
        return text->choices[index ? 0 : 2];
    case CHOICES_PHOTO_WEATHER:
        return index ? NULL : text->default_choice;
    case CHOICES_DRIVER_VISIBILITY:
        return index ? text->choices[2] : text->default_choice;
    case CHOICES_POWER_UNITS: {
        static const wchar_t *const names[] = {NULL, L"hp", L"PS", L"kW"};
        return index ? names[index] : text->default_choice;
    }
    case CHOICES_SPRING_UNITS: {
        static const wchar_t *const names[] = {NULL, L"N/mm", L"lb/in", L"kgf/mm"};
        return index ? names[index] : text->default_choice;
    }
    case CHOICES_DRIFT:
        return text->choices[index];
    case CHOICES_TOGGLE:
        return text->choices[index ? 0 : 2];
    case CHOICES_AUTODRIVE:
        return index == 1 ? text->open_world_only : text->choices[index ? 0 : 2];
    case CHOICES_SHUTTER:
        return text->motion_choices[index];
    case CHOICES_SHADOWS:
        return index ? text->choices[0] : text->default_choice;
    case CHOICES_LIVERY_RESOLUTION:
        return index ? text->choices[0] : text->default_choice;
    case CHOICES_LIVERY_MSAA:
        return index ? L"4x MSAA" : text->default_choice;
    case CHOICES_LIVERY_SAMPLING:
        return index ? L"2x" : text->default_choice;
    case CHOICES_PHOTO:
        return index ? photo_samples[index] : text->default_choice;
    case CHOICES_MINIMAP:
        return text->minimap_choices[index];
    case CHOICES_SPAWN:
        return index ? text->spawn_choices[index - 1] : text->default_choice;
    case CHOICES_CAR_POSITION:
        return text->car_position_choices[index];
    }
    return NULL;
}

static int make_choices(unsigned collection) {
    void *type = ((TypeFactory)(image + NATIVE_COLLECTION_TYPE))(NULL);
    void *items = ((void *(*)(size_t, void *))(image + NATIVE_ALLOCATE_TYPED))(0x58, type);
    if (!items) {
        return 0;
    }
    ((ObjectInitialize)(image + NATIVE_COLLECTION_INIT))(items);
    static const unsigned vtables[] = {0x2db73f8, 0x2db7470, 0x2db74d0, 0x2db74e8, 0x2db7508};
    static const unsigned offsets[] = {0, 0x30, 0x38, 0x40, 0x48};
    for (unsigned i = 0; i < ARRAY_COUNT(vtables); ++i) {
        *(void **)((unsigned char *)items + offsets[i]) = image + vtables[i];
    }
    unsigned count = collection == CHOICES_CHARACTER ? driver_model_count()
                     : collection >= CHOICES_PHOTO_TIME && collection < CHOICES_PHOTO_GRID
                         ? photo_environment_count(collection - CHOICES_PHOTO_TIME)
                         : choice_counts[collection];
    for (unsigned index = 0; index < count; ++index) {
        void *label = NULL;
        if (collection >= CHOICES_PHOTO_TIME && collection < CHOICES_PHOTO_GRID && index) {
            ((MakeString)(image + NATIVE_MAKE_STRING))(
                &label, photo_environment_label(collection - CHOICES_PHOTO_TIME, index));
        } else
            ((MakeString)(image + NATIVE_MAKE_STRING))(&label, choice_text(collection, index));
        if (!label) {
            release_object(items);
            return 0;
        }
        ((InsertItem)(image + NATIVE_INSERT_ITEM))(items, (int)index, label);
        release_object(label);
    }
    choices[collection] = items;
    if (collection == CHOICES_CHARACTER) character_revision = driver_model_revision();
    return 1;
}

static int register_properties(unsigned page) {
    if (registered_image[page] == image) {
        return 1;
    }
    ((void (*)(void))(image + native_type_initializers[page]))();
    if (initialized_image != image) {
        for (unsigned i = 0; i < ARRAY_COUNT(choices); ++i) {
            if (!make_choices(i)) {
                for (unsigned j = 0; j < i; ++j) {
                    release_object(choices[j]);
                    choices[j] = NULL;
                }
                return 0;
            }
        }
    }
    for (unsigned index = 0; index < ARRAY_COUNT(properties); ++index) {
        if (!property_names[index] ||
            ((index >= PHOTO_GRID_PROPERTY || index == VIDEO_SETTING_COUNT + CHOICES_PHOTO_GRID) &&
             page != PHOTO_PAGE)) {
            continue;
        }
        unsigned factory =
            index >= GRID_FLAGS                                             ? 0xc483a0
            : index >= VIDEO_SETTING_COUNT && index < PHOTO_DRIVER_PROPERTY ? NATIVE_COLLECTION_PROPERTY
            : index == DRIFT_MODE || (index >= CAMERA_SETTING_COUNT && index != MASTER_VOLUME &&
                                      index != PHOTO_HOUR_PROPERTY && index != PHOTO_HOUR_POSITION_PROPERTY)
                ? NATIVE_INT_PROPERTY
                : NATIVE_FLOAT_PROPERTY;
        NativeProperty *property = &properties[index];
        if (!properties[index].vtable || initialized_image != image) {
            NativeProperty *original = ((PropertyFactory)(image + factory))();
            object_initialize(property);
            property->vtable = original->vtable;
            memory_copy((unsigned char *)property + 0x28, (unsigned char *)original + 0x28, 0x30);
            property->name = property_names[index];
            property->getter = (void *)get_value;
            property->setter =
                index >= GRID_FLAGS || (index >= VIDEO_SETTING_COUNT && index < PHOTO_DRIVER_PROPERTY)
                    ? NULL
                    : (void *)set_value;
        }
        links[page][index].property = property;
        ((void (*)(void *, NativePropertyLink *))(image + NATIVE_REGISTER_PROPERTY))(
            image + type_registries[page], &links[page][index]);
    }
    initialized_image = image;
    registered_image[page] = image;
    if (page == CONTROLS_PAGE) {
        log_append("CONTROLS: hazard/photo and radio/turn signal switches added.\r\n");
        return 1;
    }
    if (page == AUDIO_PAGE) {
        log_append("AUDIO: master volume, dialogue and checkpoint controls added.\r\n");
        return 1;
    }
    log_append(page == HUD_PAGE ? "HUD: drift, FOV and extra controls added to the native HUD "
                                  "menu.\r\n"
                                : "VIDEO: graphics controls added to the native Video menu.\r\n");
    return 1;
}

static void reset_page(void *page, unsigned kind) {
    (kind == CONTROLS_PAGE     ? native_controls_reset
     : kind == DIFFICULTY_PAGE ? native_difficulty_reset
     : kind == AUDIO_PAGE      ? native_audio_reset
     : kind == HUD_PAGE        ? native_hud_reset
                               : native_reset)(page);
    video_settings_reset_page(kind);
    if (registered_image[kind] == image) {
        for (unsigned index = 0; index < VIDEO_SETTING_COUNT; ++index) {
            if (property_names[index] && video_setting_page(index) == kind) {
                property_changed(page, &properties[index]);
            }
        }
    }
}

void video_options_photo_refresh(void *page) {
    photo_grid = 0;
    if (registered_image[PHOTO_PAGE] == image) {
        void *old = choices[CHOICES_PHOTO_WEATHER];
        if (make_choices(CHOICES_PHOTO_WEATHER)) release_object(old);
        property_changed(page, &properties[VIDEO_SETTING_COUNT + CHOICES_PHOTO_WEATHER]);
        for (unsigned i = PHOTO_DRIVER_PROPERTY; i < ARRAY_COUNT(properties); ++i)
            property_changed(page, &properties[i]);
    }
}

static void reset_options(void *page) {
    reset_page(page, VIDEO_PAGE);
}

static void reset_hud_options(void *page) {
    reset_page(page, HUD_PAGE);
}

static void reset_difficulty_options(void *page) {
    reset_page(page, DIFFICULTY_PAGE);
}

static void reset_audio_options(void *page) {
    reset_page(page, AUDIO_PAGE);
}
static void reset_controls_options(void *page) {
    reset_page(page, CONTROLS_PAGE);
}

static void *delete_resource(NativeResource *resource, unsigned flags) {
    object_cleanup(resource);
    if (flags & 1) {
        free_object(resource);
    }
    return resource;
}

static void **get_resource(void *reader, void **output) {
    native_resource(reader, output);
    NativeResource *original = *output;
    if (!original || !original->bytes || original->length <= 0 || original->length > 262144) {
        return output;
    }
    const char *minor_icon = text_find(original->bytes, original->length,
                                       "<DataTrigger Binding=\"{Binding IconName}\" Value=\"RewardBoards\">");
    int garage_layout =
        text_find(original->bytes, original->length, "/Textures/Anthem/A_Garage.png") &&
        text_find(original->bytes, original->length, "A_Style_FZMaterial_CarSelectCarouselItem_StatusIcon");
    int results_layout =
        text_find(original->bytes, original->length, "x:Class=\"ForzaUI.A_PostRaceEventResults\"") != NULL;
    int photo_layout = driver_photo_is_xaml(original->bytes, (size_t)original->length);
    int pause_layout = pause_menu_is_xaml(original->bytes, (size_t)original->length);
    const char *logo =
        original && original->bytes && original->length > 0 && original->length < (int)(XAML_LIMIT / 2)
            ? text_find_unique(original->bytes, (size_t)original->length,
                               "<local:FZMaterial ImageSource=\"{Binding "
                               "SelectedItem.LogoPath, "
                               "ElementName=UpgradePartList}\"")
            : NULL;
    int meet_preview = original && original->bytes && original->length > 0 &&
                       text_find(original->bytes, original->length,
                                 "x:Class=\"ForzaUI.Scenes.Anthem.A_CarMeetCarDetails\"") != NULL;
    int preview =
        original && original->bytes && original->length > 0 &&
        (text_find(original->bytes, original->length, "x:Class=\"ForzaUI.A_ViewCar\"") ||
         text_find(original->bytes, original->length, "x:Class=\"ForzaUI.A_ColorSelect\"") || meet_preview);
    const char *footer =
        preview ? text_find_unique(original->bytes, original->length, "x:Name=\"DefaultHelpPanel\"") : NULL;
    int make_grid = original && original->bytes && original->length > 0 &&
                    manufacturer_jump_is_xaml(original->bytes, original->length);
    if (!original || original->length <= 0 ||
        (original->length > (int)(XAML_LIMIT / 2) && !pause_layout && !results_layout) || !original->bytes ||
        (!minor_icon && !garage_layout && !results_layout && !photo_layout && !pause_layout && !make_grid &&
         !logo && !footer && !video_options_is_xaml(original->bytes, original->length))) {
        return output;
    }
    size_t capacity = pause_layout ? (size_t)original->length + 1 : photo_layout ? 196608u : XAML_LIMIT;
    NativeResource *replacement = allocate(sizeof(NativeResource) + capacity);
    if (!replacement) {
        return output;
    }
    char *bytes = (char *)(replacement + 1);
    size_t length;
    if (minor_icon) {
        static const char trigger[] =
            "<DataTrigger Binding=\"{Binding IconName}\" Value=\"Autodrive\">"
            "<Setter TargetName=\"Icon\" Property=\"ImageSource\" "
            "Value=\"/ForzaUI;component/Textures/Data_Bound/UI_Symbols/SteeringWheel.png\" />"
            "</DataTrigger>";
        size_t at = (size_t)(minor_icon - original->bytes);
        memory_copy(bytes, original->bytes, at);
        memory_copy(bytes + at, trigger, sizeof(trigger) - 1);
        memory_copy(bytes + at + sizeof(trigger) - 1, minor_icon, original->length - at);
        length = original->length + sizeof(trigger) - 1;
        bytes[length] = 0;
    } else if (garage_layout) {
        length = garage_star(original->bytes, original->length, bytes, capacity);
    } else if (results_layout) {
        length = offline_results_xaml(original->bytes, original->length, bytes, capacity);
    } else if (photo_layout) {
        length = photo_parts_xaml(original->bytes, original->length, bytes, capacity);
    } else if (pause_layout) {
        length = pause_menu_reorder(original->bytes, original->length, bytes, capacity);
    } else if (make_grid) {
        length = manufacturer_jump_xaml(original->bytes, original->length, bytes, XAML_LIMIT);
    } else if (footer) {
        size_t at = (size_t)(footer - original->bytes) + text_length("x:Name=\"DefaultHelpPanel\"");
        const char *prompt =
            " local:ControllerButtonPanel.BackDescription=\"{local:Loc HelpButtons.IDS_TakePhoto}\"";
        if (meet_preview) {
            switch (binding_xbox(BIND_CAR_MEET_PHOTO)) {
            case 0x1000:
                prompt =
                    " local:ControllerButtonPanel.ADescription=\"{local:Loc HelpButtons.IDS_TakePhoto}\"";
                break;
            case 0x2000:
                prompt = "";
                break; // B already belongs to Back.
            case 0x4000:
                prompt =
                    " local:ControllerButtonPanel.XDescription=\"{local:Loc HelpButtons.IDS_TakePhoto}\"";
                break;
            case 0x8000:
                prompt =
                    " local:ControllerButtonPanel.YDescription=\"{local:Loc HelpButtons.IDS_TakePhoto}\"";
                break;
            default:
                prompt = "";
                break;
            }
        }
        size_t prompt_length = text_length(prompt);
        memory_copy(bytes, original->bytes, at);
        memory_copy(bytes + at, prompt, prompt_length);
        memory_copy(bytes + at + prompt_length, original->bytes + at, original->length - at);
        length = original->length + prompt_length;
        bytes[length] = 0;
    } else if (logo) {
        size_t at = (size_t)(logo - original->bytes) + text_length("<local:FZMaterial");
        const char uniform[] = " Stretch=\"Uniform\"";
        memory_copy(bytes, original->bytes, at);
        memory_copy(bytes + at, uniform, sizeof(uniform) - 1);
        memory_copy(bytes + at + sizeof(uniform) - 1, original->bytes + at, original->length - at);
        length = original->length + sizeof(uniform) - 1;
        bytes[length] = 0;
    } else {
        length = video_options_extend_xaml(image, original->bytes, original->length, bytes, XAML_LIMIT);
    }
    unsigned page = photo_layout ? PHOTO_PAGE : video_options_page(original->bytes, original->length);
    if (!length || ((photo_layout || (!minor_icon && !garage_layout && !results_layout && !pause_layout &&
                                      !make_grid && !logo && !footer)) &&
                    !register_properties(page))) {
        free_object(replacement);
        log_append("SETTINGS: menu layout did not match; original menu retained.\r\n");
        return output;
    }
    // The parser's stream owns this buffer through the native AVUI reference
    // count.
    object_initialize(replacement);
    memory_copy(resource_vtable, original->vtable - 1, sizeof(resource_vtable));
    resource_vtable[1] = (void *)delete_resource;
    replacement->vtable = resource_vtable + 1;
    replacement->bytes = bytes;
    replacement->length = (int)length;
    replacement->capacity = (int)capacity;
    *output = replacement;
    release_object(original);
    return output;
}

PatchDefinition video_options_hook_patches[6] = {
    {RESOURCE_THUNK_RVA, 0, 12, GROUP_VIDEO_OPTIONS, "drift_video_resource_thunk", unused_thunk,
     resource_thunk, resource_thunk, accepted_thunk, 2},
    {RESET_SLOT_RVA, 0, 8, GROUP_VIDEO_OPTIONS, "drift_video_reset_options", reset_original, reset_callback,
     reset_callback, accepted_reset, 2},
    {0x2df07c8, 0, 8, GROUP_VIDEO_OPTIONS, "hud_reset_options", hud_reset_original, hud_reset_callback,
     hud_reset_callback, accepted_hud_reset, 2},
    {0x2dbabf0, 0, 8, GROUP_VIDEO_OPTIONS, "audio_reset_options", audio_reset_original, audio_reset_callback,
     audio_reset_callback, accepted_audio_reset, 2},
    {0x2db9780, 0, 8, GROUP_VIDEO_OPTIONS, "difficulty_reset_options", difficulty_reset_original,
     difficulty_reset_callback, difficulty_reset_callback, accepted_difficulty_reset, 2},
    {0x2de30d0, 0, 8, GROUP_VIDEO_OPTIONS, "controls_reset_options", controls_reset_original,
     controls_reset_callback, controls_reset_callback, accepted_controls_reset, 2}};

void video_options_prepare_hooks(unsigned char *game_image) {
    image = game_image;
    allocate = (Allocate)(image + NATIVE_ALLOCATE);
    free_object = (Free)(image + NATIVE_FREE);
    native_resource = (GetResource)(image + NATIVE_GET_RESOURCE);
    native_reset = (ResetOptions)(image + NATIVE_RESET_VIDEO);
    native_hud_reset = (ResetOptions)(image + NATIVE_RESET_HUD);
    native_difficulty_reset = (ResetOptions)(image + 0xc78800);
    native_audio_reset = (ResetOptions)(image + 0xc78a80);
    native_controls_reset = (ResetOptions)(image + 0xcf3cf0);
    object_initialize = (ObjectInitialize)(image + NATIVE_OBJECT_INIT);
    object_cleanup = (ObjectInitialize)(image + NATIVE_OBJECT_CLEANUP);
    box_int = (BoxValue)(image + NATIVE_BOX_INT);
    box_float = (BoxValue)(image + NATIVE_BOX_FLOAT);
    property_changed = (PropertyChanged)(image + NATIVE_PROPERTY_CHANGED);
    static const unsigned char code[12] = {0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0};
    memory_copy(resource_thunk, code, sizeof(code));
    uintptr_t callback = (uintptr_t)get_resource;
    memory_copy(resource_thunk + 2, &callback, 8);
    callback = (uintptr_t)native_reset;
    memory_copy(reset_original, &callback, 8);
    callback = (uintptr_t)reset_options;
    memory_copy(reset_callback, &callback, 8);
    callback = (uintptr_t)native_hud_reset;
    memory_copy(hud_reset_original, &callback, 8);
    callback = (uintptr_t)reset_hud_options;
    memory_copy(hud_reset_callback, &callback, 8);
    callback = (uintptr_t)native_audio_reset;
    memory_copy(audio_reset_original, &callback, 8);
    callback = (uintptr_t)reset_audio_options;
    memory_copy(audio_reset_callback, &callback, 8);
    callback = (uintptr_t)native_difficulty_reset;
    memory_copy(difficulty_reset_original, &callback, 8);
    callback = (uintptr_t)reset_difficulty_options;
    memory_copy(difficulty_reset_callback, &callback, 8);
    callback = (uintptr_t)native_controls_reset;
    memory_copy(controls_reset_original, &callback, 8);
    callback = (uintptr_t)reset_controls_options;
    memory_copy(controls_reset_callback, &callback, 8);
}

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) const wchar_t *Fh2TestSettingChoice(unsigned collection, unsigned index) {
    return collection < ARRAY_COUNT(choice_counts) &&
                   index <
                       (collection == CHOICES_CHARACTER ? driver_model_count() : choice_counts[collection])
               ? choice_text(collection, index)
               : NULL;
}

__declspec(dllexport) void *Fh2TestVideoResourceHookAddress(void) {
    return (void *)get_resource;
}

__declspec(dllexport) size_t Fh2TestVideoXaml(const char *text, size_t length, char *out, size_t capacity) {
    return video_options_extend_xaml(image, text, length, out, capacity);
}

__declspec(dllexport) void *Fh2TestVideoProperty(unsigned index) {
    return index < ARRAY_COUNT(properties) && property_names[index] ? &properties[index] : NULL;
}

__declspec(dllexport) const wchar_t *Fh2TestVideoChoiceText(unsigned index) {
    return index < 3 ? choice_text(0, index) : NULL;
}
#endif
