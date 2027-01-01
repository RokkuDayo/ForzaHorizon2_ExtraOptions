#include "fh2/camera_views.h"
#include "fh2/features.h"
#include "shared/support.h"
#include "fh2/video_settings.h"
#include <xmmintrin.h>

#define HEADING_THUNK_RVA 0x103b261u
#define CHASE_THUNK_RVA 0x103b281u

enum {
    FOLLOW = 0x2e783a0,
    FOLLOW_NEAR = 0x2e78610,
    FOLLOW_FAR = 0x2e78880,
    DRIVER = 0x2e78120,
    HOOD = 0x2e77ea8,
    BUMPER = 0x2e703b0
};

enum {
    TARGET_PREDICTED_VTABLE = 0x2e79540,
    TARGET_CAR_VTABLE = 0x2c5ce28,
    TARGET_PLAYER_CAR_VTABLE = 0x2e6b348,
    CAR_BODY_OFFSET = 0x4be8,
    NATIVE_CAR_VELOCITY = 0xf646b0,
    NATIVE_CAR_AXIS = 0xf62220,
    CAMERA_SPRING_OFFSET = 0x180,
    CAMERA_HEADING_OFFSET = 0x1c0,
    CAMERA_VIEW_DIRTY_OFFSET = 0x21a,
    NATIVE_ATAN2 = 0xf17d52,
    NATIVE_HEADING_UPDATE = 0x1036920,
    NATIVE_ATTACHED_UPDATE = 0x103c590,
    NATIVE_SIN_COS = 0x1251ce0,
};

static const unsigned camera_vtables[] = {FOLLOW, FOLLOW_NEAR, FOLLOW_FAR, DRIVER, HOOD, BUMPER};

typedef float (*ArcTangent)(float, float);
typedef void *(*VectorGetter)(void *, float *);
typedef void *(*AxisGetter)(void *, float *, int);
typedef void (*CameraUpdate)(void *, float, unsigned char);
typedef void (*SinCos)(float, float *, float *);

typedef struct {
    void *vtable, *target;
    unsigned char unused[0x170];
    float *spring;
    unsigned char unused_after_spring[0x38];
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
static ArcTangent native_atan2;
static CameraUpdate native_heading_update, native_attached_update;
static SinCos sin_cos;
static DriftOffset driver_offset;
static void *chase_cameras[3];
static float chase_slide_blend[3];
static unsigned char heading_thunk[15];
static const unsigned char unused_thunk[15] = {0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc,
                                               0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc};
static const unsigned char *const accepted_thunk[] = {unused_thunk, heading_thunk};
static unsigned char chase_thunk[12], original_update[8], attached_callback[8];
static const unsigned char unused_chase_thunk[12] = {0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc,
                                                     0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc};
static const unsigned char *const accepted_chase_thunk[] = {unused_chase_thunk, chase_thunk};
static const unsigned char *const accepted_update[] = {original_update, attached_callback};

#include "shared/horizon_drift_vehicle.inl"

static int camera_eye(void *camera, float origin[4]) {
    // FH2 stores a direction vector.
    (void)camera;
    (void)origin;
    return 1;
}

#include "shared/drift_camera.inl"

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) float fh2_test_transition(DriftTransition *state, float x, float z, float dt) {
    float motion[4] = {x, 0, z, 0};
    return motion_response(-1, 0, motion, state, dt);
}

__declspec(dllexport) float fh2_test_slide(float x, float z, float axis_x, float axis_z) {
    float motion[4] = {x, 0, z, 0};
    return drift_motion_weight(-axis_z, -axis_x, motion);
}
#endif

PatchDefinition drift_camera_hook_patch = {HEADING_THUNK_RVA,
                                           0,
                                           sizeof(heading_thunk),
                                           GROUP_DRIFT_CAMERA,
                                           "drift_camera_heading_thunk",
                                           unused_thunk,
                                           heading_thunk,
                                           heading_thunk,
                                           accepted_thunk,
                                           2};

#define ATTACHED_HOOK(table, name)                                                                 \
    {table + 0x20,                                                                                 \
     0,                                                                                            \
     8,                                                                                            \
     GROUP_DRIFT_CAMERA,                                                                           \
     name,                                                                                         \
     original_update,                                                                              \
     attached_callback,                                                                            \
     attached_callback,                                                                            \
     accepted_update,                                                                              \
     2}

PatchDefinition drift_camera_view_hook_patches[4] = {
    {CHASE_THUNK_RVA, 0, sizeof(chase_thunk), GROUP_DRIFT_CAMERA, "drift_camera_chase_spring_thunk",
     unused_chase_thunk, chase_thunk, chase_thunk, accepted_chase_thunk, 2},
    ATTACHED_HOOK(DRIVER, "drift_camera_driver_update"),
    ATTACHED_HOOK(HOOD, "drift_camera_hood_update"),
    ATTACHED_HOOK(BUMPER, "drift_camera_bumper_update")};

void drift_camera_prepare_hook(unsigned char *game_image) {
    image = game_image;
    native_atan2 = (ArcTangent)(image + NATIVE_ATAN2);
    native_heading_update = (CameraUpdate)(image + NATIVE_HEADING_UPDATE);
    native_attached_update = (CameraUpdate)(image + NATIVE_ATTACHED_UPDATE);
    sin_cos = (SinCos)(image + NATIVE_SIN_COS);
    // Forward the native heading call's RSI camera as its third argument.
    static const unsigned char code[15] = {0x49, 0x89, 0xf0, 0x48, 0xb8, 0,    0,   0,
                                           0,    0,    0,    0,    0,    0xff, 0xe0};
    memory_copy(heading_thunk, code, sizeof(code));
    uintptr_t callback = (uintptr_t)momentum_heading;
    memory_copy(heading_thunk + 5, &callback, sizeof(callback));
    static const unsigned char chase_code[12] = {0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0};
    memory_copy(chase_thunk, chase_code, sizeof(chase_code));
    callback = (uintptr_t)update_chase_heading;
    memory_copy(chase_thunk + 2, &callback, sizeof(callback));
    callback = (uintptr_t)native_attached_update;
    memory_copy(original_update, &callback, sizeof(callback));
    callback = (uintptr_t)update_mounted_camera;
    memory_copy(attached_callback, &callback, sizeof(callback));
}

void drift_camera_commit_options(const ModOptions *options) {
    (void)options;
    driver_offset = (DriftOffset){0};
    for (unsigned view = 0; view < ARRAY_COUNT(chase_cameras); ++view) {
        chase_cameras[view] = NULL;
        chase_slide_blend[view] = 0;
    }
}

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) void *Fh2TestDriftCameraHookAddress(void) {
    return (void *)momentum_heading;
}

__declspec(dllexport) void *Fh2TestDriftViewHookAddress(unsigned index) {
    return index ? (void *)update_mounted_camera : (void *)update_chase_heading;
}
#endif
