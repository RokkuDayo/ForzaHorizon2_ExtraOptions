#include "fh2/camera_views.h"
#include "fm5/camera.h"
#include "fm5/settings.h"
#include "shared/support.h"

#include <xmmintrin.h>

#define HEADING_THUNK_RVA 0x63e3d1u
#define CHASE_THUNK_RVA 0x63e402u

enum {
    FOLLOW = 0x22bca50,
    FOLLOW_NEAR = 0x22bc4f0,
    FOLLOW_FAR = 0x22bc6a8,
    DRIVER = 0x22bc190,
    HOOD = 0x22bd268,
    BUMPER = 0x22b6f70
};

enum {
    WORLD_VELOCITY_SLOT = 0x248,
    NATIVE_WORLD_VELOCITY = 0x7fbcd0,
    CAMERA_SPRING_OFFSET = 0x110,
    CAMERA_HEADING_OFFSET = 0x140,
    CAMERA_VIEW_DIRTY_OFFSET = 0x192,
    NATIVE_ATAN2 = 0xe79e6a,
    NATIVE_HEADING_UPDATE = 0x63edb0,
    NATIVE_ATTACHED_UPDATE = 0x637150,
};

static const unsigned camera_vtables[] = {FOLLOW, FOLLOW_NEAR, FOLLOW_FAR, DRIVER, HOOD, BUMPER};

typedef float (*ArcTangent)(float, float);
typedef void *(*VectorGetter)(void *, float *);
typedef void *(*AxisGetter)(void *, float *, int);
typedef void (*CameraUpdate)(void *, float, unsigned char);

typedef struct {
    void *vtable, *target;
    unsigned char unused[0x100];
    float *spring;
    unsigned char unused_after_spring[0x28];
    float yaw, yaw_speed;
} HeadingFrame;

typedef struct {
    void *camera, *target;
    float angle, angular_speed, body_heading, slide;
} DriftOffset;

typedef struct {
    float stiffness, damping;
} DriftSpring;

_Static_assert(offsetof(HeadingFrame, spring) == CAMERA_SPRING_OFFSET, "Native spring offset");
_Static_assert(offsetof(HeadingFrame, yaw) == CAMERA_HEADING_OFFSET, "Native yaw offset");

static unsigned char *image;
static void (*log_message)(const char *);
static unsigned reported;
static void report_once(unsigned bit, const char *message) {
    if (!(reported & bit) && log_message) log_message(message);
    reported |= bit;
}
static ArcTangent native_atan2;
static CameraUpdate native_heading_update, native_attached_update;
/* Drift rotation is bounded to +/-45 degrees. This polynomial stays within
   0.000001 of the native sine/cosine in that interval, without CRT imports. */
static void sin_cos(float a, float *sine, float *cosine) {
    float x = a * a;
    *sine = a * (1 + x * (-1.0f / 6 + x * (1.0f / 120 + x * (-1.0f / 5040 + x / 362880))));
    *cosine = 1 + x * (-.5f + x * (1.0f / 24 + x * (-1.0f / 720 + x / 40320)));
}
static DriftOffset driver_offset;
static void *chase_cameras[3];
static float chase_slide_blend[3];

/* Independent from FH2 settings. HUD edits take effect immediately, like FH2. */
static const int defaults[FM5_CAMERA_SETTING_COUNT] = {FM5_CAMERA_DEFAULTS};
#define values (fm5_settings_values())
static int valid(unsigned index, int value) {
    if (index == FM5_COCKPIT_BLUR) return value == 0 || value == 1;
    return index < FM5_CAMERA_SETTING_COUNT && value >= (index >= FM5_FOV_CHASE ? 40 : 0) &&
           value <= (index == FM5_DRIFT_MODE  ? 2
                     : index >= FM5_FOV_CHASE ? 240
                                              : 100);
}
static void save(void) {
    fm5_settings_save();
}
static void load(const wchar_t *directory) {
    fm5_settings_load(directory);
}
int fm5_camera_get(unsigned index) {
    return index < FM5_CAMERA_SETTING_COUNT ? values[index] : 0;
}
int fm5_camera_set(unsigned index, int value) {
    if (!valid(index, value) || values[index] == value) return 0;
    values[index] = value;
    save();
    return 1;
}
void fm5_camera_reset(void) {
    memory_copy(values, defaults, sizeof(defaults));
    save();
}

#define DRIFT_VALUES values
#include "shared/motorsport_drift.inl"
#undef DRIFT_VALUES

static CameraView camera_type(void *camera) {
    void *vtable;
    if (!memory_read_pointer(camera, &vtable)) {
        return 0;
    }
    for (unsigned index = 0; index < ARRAY_COUNT(camera_vtables); ++index) {
        if (vtable == image + camera_vtables[index]) {
            return (CameraView)(index + 1);
        }
    }
    return 0;
}

static void *car_body(void *camera, float velocity[4], float axis[4]) {
    void *target, *vtable, *getter, *body, *body_vtable;
    if (!memory_read_pointer((unsigned char *)camera + 8, &target) || !target ||
        !memory_read_pointer(target, &vtable) ||
        !memory_read_pointer((unsigned char *)vtable + 0x48, &getter))
        return NULL;
    /* These are the same camera-target interface calls made by the native
       heading update. Race/player targets may wrap the car; do not assume its
       concrete vtable or a private car+physics pointer offset. */
    body = ((void *(*)(void *))getter)(target);
    if (!body || !memory_read_pointer(body, &body_vtable)) return NULL;
    /* Slot 260 is scalar speed in FM5. Slot 248 returns the world velocity
       vector, as confirmed by the paired native velocity setter at 250. */
    if (!memory_read_pointer((unsigned char *)body_vtable + WORLD_VELOCITY_SLOT, &getter) ||
        getter != image + NATIVE_WORLD_VELOCITY)
        return NULL;
    ((VectorGetter)getter)(body, velocity);
    if (!float_is_finite(velocity[0]) || !float_is_finite(velocity[1]) || !float_is_finite(velocity[2]))
        return NULL;
    if (axis) {
        if (!memory_read_pointer((unsigned char *)vtable + 0x18, &getter)) return NULL;
        ((AxisGetter)getter)(target, axis, 2);
        if (!float_is_finite(axis[0]) || !float_is_finite(axis[1]) || !float_is_finite(axis[2])) return NULL;
    }
    return body;
}

static int camera_eye(void *camera, float origin[4]) {
    // FM5 stores an absolute look-at point.
    return memory_read((unsigned char *)camera + 0x130, origin, 4 * sizeof(float)) &&
           float_is_finite(origin[0]) && float_is_finite(origin[2]);
}

#include "shared/drift_camera.inl"

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) float fm5_test_transition(DriftTransition *state, float x, float z, float dt) {
    float motion[4] = {x, 0, z, 0};
    return motion_response(-1, 0, motion, state, dt);
}

__declspec(dllexport) float fm5_test_slide(float x, float z, float axis_x, float axis_z) {
    float motion[4] = {x, 0, z, 0};
    return drift_motion_weight(-axis_z, -axis_x, motion);
}
#endif

typedef float (*GetFov)(void *);
static GetFov native_chase, native_mounted;
static float get_fov(void *camera) {
    report_once(64, "CAMERA: native FOV callback reached.\r\n");
    void *vtable;
    if (!memory_read_pointer(camera, &vtable)) {
        return 0;
    }
    unsigned view = CAMERA_UNKNOWN;
    for (unsigned index = 0; index < ARRAY_COUNT(camera_vtables); ++index) {
        if (vtable == image + camera_vtables[index]) {
            view = index + CAMERA_CHASE;
            break;
        }
    }
    if (!view) {
        return 0;
    }
    int chase = view <= CAMERA_CHASE_FAR;
    float result = (chase ? native_chase : native_mounted)(camera);
    unsigned setting = view <= CAMERA_CHASE_NEAR ? FM5_FOV_CHASE : FM5_FOV_FAR + view - CAMERA_CHASE_FAR;
    float degrees = values[setting] * .5f;
    if (degrees == 48 || !float_is_finite(result)) {
        return result;
    }
    float base;
    if (chase) {
        void *settings;
        if (!memory_read_pointer((unsigned char *)camera + 0x110, &settings) ||
            !memory_read((unsigned char *)settings + 0x1c, &base, sizeof(base))) {
            return result;
        }
        if (!float_is_finite(base) || base <= 0) {
            return result;
        }
        return result * (degrees / base);
    }
    if (!memory_read((unsigned char *)camera + 0x150, &base, sizeof(base)) || !float_is_finite(base) ||
        base <= 0) {
        return result;
    }
    return result * (degrees * 0.017453292519943295f / base);
}

/* Render-scene setup copies IsInCockpit into the global blur-pass veto.
   Override only that one consumer: lighting, cockpit shadows, exposure and
   the presentation camera's real IsInCockpit value remain native. */
static unsigned char cockpit_blur(void *camera) {
    unsigned char cockpit = ((unsigned char (*)(void *))(*(void ***)camera)[0xd8 / 8])(camera);
    return cockpit && !values[FM5_COCKPIT_BLUR];
}

static void pointer_site(Fm5Site *site, unsigned rva, void *original, void *replacement) {
    *site = (Fm5Site){.rva = rva, .size = 8};
    memory_copy(site->original, &original, 8);
    memory_copy(site->replacement, &replacement, 8);
}
static void call_site(Fm5Site *site, unsigned rva, unsigned original, unsigned replacement) {
    *site = (Fm5Site){.rva = rva, .size = 5, .original = {0xe8}, .replacement = {0xe8}};
    int32_t a = (int32_t)(original - rva - 5), b = (int32_t)(replacement - rva - 5);
    memory_copy(site->original + 1, &a, 4);
    memory_copy(site->replacement + 1, &b, 4);
}
static void thunk_site(Fm5Site *site, unsigned rva, void *callback, int camera_argument) {
    *site = (Fm5Site){.rva = rva, .size = camera_argument ? 15 : 12};
    for (unsigned i = 0; i < site->size; ++i)
        site->original[i] = 0xcc;
    unsigned shift = camera_argument ? 3 : 0;
    if (shift) {
        site->replacement[0] = 0x49;
        site->replacement[1] = 0x89;
        site->replacement[2] = 0xf0;
    }
    site->replacement[shift] = 0x48;
    site->replacement[shift + 1] = 0xb8;
    memory_copy(site->replacement + shift + 2, &callback, 8);
    site->replacement[shift + 10] = 0xff;
    site->replacement[shift + 11] = 0xe0;
}
unsigned fm5_camera_prepare(unsigned char *game, Fm5Site *sites, const wchar_t *directory, int drift, int fov,
                            void (*log)(const char *)) {
    image = game;
    log_message = log;
    reported = 0;
    load(directory);
    unsigned count = 0;
    thunk_site(sites + count++, 0x84fae1, (void *)cockpit_blur, 0);
    Fm5Site *blur_site = sites + count++;
    *blur_site = (Fm5Site){.rva = 0x84fb73,
                           .size = 6,
                           .original = {0xff, 0x90, 0xd8, 0, 0, 0},
                           .replacement = {0xe8, 0, 0, 0, 0, 0x90}};
    int32_t blur_jump = (int32_t)(0x84fae1 - 0x84fb73 - 5);
    memory_copy(blur_site->replacement + 1, &blur_jump, 4);
    native_atan2 = (ArcTangent)(image + NATIVE_ATAN2);
    native_heading_update = (CameraUpdate)(image + NATIVE_HEADING_UPDATE);
    native_attached_update = (CameraUpdate)(image + NATIVE_ATTACHED_UPDATE);
    driver_offset = (DriftOffset){0};
    for (unsigned i = 0; i < 3; ++i) {
        chase_cameras[i] = NULL;
        chase_slide_blend[i] = 0;
    }
    if (drift) {
        thunk_site(sites + count++, HEADING_THUNK_RVA, (void *)momentum_heading, 1);
        call_site(sites + count++, 0x63ee55, NATIVE_ATAN2, HEADING_THUNK_RVA);
        thunk_site(sites + count++, CHASE_THUNK_RVA, (void *)update_chase_heading, 0);
        call_site(sites + count++, 0x63e6de, NATIVE_HEADING_UPDATE, CHASE_THUNK_RVA);
        pointer_site(sites + count++, DRIVER + 0x18, (void *)native_attached_update,
                     (void *)update_mounted_camera);
    }
    native_chase = (GetFov)(image + 0x63ec40);
    native_mounted = (GetFov)(image + 0x637490);
    if (fov)
        for (unsigned i = 0; i < ARRAY_COUNT(camera_vtables); ++i)
            pointer_site(sites + count++, camera_vtables[i] + 0x58,
                         (void *)(i < 3 ? native_chase : native_mounted), (void *)get_fov);
    return count;
}
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) void *Fm5TestCameraCallback(unsigned index) {
    void *callbacks[] = {(void *)momentum_heading, (void *)update_chase_heading,
                         (void *)update_mounted_camera, (void *)get_fov, (void *)cockpit_blur};
    return index < ARRAY_COUNT(callbacks) ? callbacks[index] : NULL;
}
__declspec(dllexport) int Fm5TestCameraGet(unsigned index) {
    return fm5_camera_get(index);
}
__declspec(dllexport) int Fm5TestCameraSet(unsigned index, int value) {
    return fm5_camera_set(index, value);
}
__declspec(dllexport) void Fm5TestCameraReset(void) {
    fm5_camera_reset();
}
#endif
