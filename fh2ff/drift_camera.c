#include "fh2ff/internal.h"
#include "fh2ff/settings.h"
#include <stddef.h>
#include <windows.h>
#include <xmmintrin.h>

#include "fh2/camera_views.h"

/* FH2FF, 27 July 2015. The native spring calls atan2f without a camera
   argument, so scope the current frame to the synchronous spring call. */
static const unsigned camera_vtables[] = {0x2EC0690, 0x2EC0900, 0x2EC0B70, 0x2EC0410, 0x2EC0198, 0x2EB8690};
enum {
    TARGET_PREDICTED_VTABLE = 0x2EC1830,
    TARGET_CAR_VTABLE = 0x2C9CCD8,
    TARGET_PLAYER_CAR_VTABLE = 0x2EB3618,
    NATIVE_CAR_VELOCITY = 0xF8AAD0,
    NATIVE_CAR_AXIS = 0xF88650,
    CAR_BODY_OFFSET = 0x4BE8,
    CAMERA_SPRING_OFFSET = 0x180,
    CAMERA_HEADING_OFFSET = 0x1C0,
    CAMERA_VIEW_DIRTY_OFFSET = 0x21A,
    ATAN2_CALL = 0x105C439,
    ATAN2 = 0xF3E062, /* call [MSVCR110!atan2f]'s thunk */
    SPRING_CALL = 0x106243D,
    HEADING_SPRING = 0x105C390,
    MOUNTED_UPDATE = 0x1062150,
    SIN_COS = 0x1277ED0
};
static const unsigned char spring_start[] = {0xC5, 0xFA, 0x11, 0x4C, 0x24, 0x10,
                                             0x55, 0x56, 0x48, 0x81, 0xEC, 0xE8};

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
static CameraUpdate game_spring, native_attached_update;
static SinCos sin_cos;
static DriftOffset driver_offset;
static void *chase_cameras[3];
static float chase_slide_blend[3];
static void *volatile spring_frame;

static void native_heading_update(void *frame, float dt, unsigned char reset) {
    void *previous = spring_frame;
    spring_frame = frame;
    __try {
        game_spring(frame, dt, reset);
    } __finally {
        spring_frame = previous;
    }
}

static int drift_view_enabled(CameraView view) {
    int mode = fh2ff_setting(FH2FF_DRIFT_MODE);
    return (mode == 0 && view >= CAMERA_CHASE && view <= CAMERA_DRIVER) ||
           (mode == 1 && view == CAMERA_DRIVER);
}

static float drift_look_speed(CameraView v) {
    int s = fh2ff_setting(v >= CAMERA_DRIVER ? FH2FF_DRIFT_DRIVER_SPEED : FH2FF_DRIFT_CHASE_SPEED);
    if (v >= CAMERA_DRIVER) return 2 + s * 0.1f;
    return s <= 50 ? 0.25f + s * 0.015f : 1.0f + (s - 50) * 0.06f;
}
static float drift_sensitivity(CameraView v) {
    int s =
        fh2ff_setting(v >= CAMERA_DRIVER ? FH2FF_DRIFT_DRIVER_SENSITIVITY : FH2FF_DRIFT_CHASE_SENSITIVITY);
    return v >= CAMERA_DRIVER ? s * s / 10000.0f : s / 50.0f;
}
static float clamp_drift_angle(CameraView v, float angle) {
    float range = fh2ff_setting(v >= CAMERA_DRIVER ? FH2FF_DRIFT_DRIVER_RANGE : FH2FF_DRIFT_CHASE_RANGE) *
                  (v >= CAMERA_DRIVER ? 0.7853981633974483f : 2.09439510239f) / 100;
    return angle < -range ? -range : angle > range ? range : angle;
}
static float drift_angle(CameraView v, float angle) {
    angle *= drift_sensitivity(v);
    if (v >= CAMERA_DRIVER) {
        float range = clamp_drift_angle(v, 1);
        float magnitude = angle < 0 ? -angle : angle;
        float start = range * 0.75f, shoulder = range * 0.25f;
        if (shoulder > 0 && magnitude > start) {
            float excess = magnitude - start;
            magnitude = start + shoulder * excess / (shoulder + excess);
            return angle < 0 ? -magnitude : magnitude;
        }
    }
    return clamp_drift_angle(v, angle);
}

#include "shared/horizon_drift_vehicle.inl"

static int camera_eye(void *camera, float origin[4]) {
    // FH2FF stores a direction vector.
    (void)camera;
    (void)origin;
    return 1;
}

#include "shared/drift_camera.inl"

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) float fh2ff_test_transition(DriftTransition *state, float x, float z, float dt) {
    float motion[4] = {x, 0, z, 0};
    return motion_response(-1, 0, motion, state, dt);
}

__declspec(dllexport) float fh2ff_test_slide(float x, float z, float axis_x, float axis_z) {
    float motion[4] = {x, 0, z, 0};
    return drift_motion_weight(-axis_z, -axis_x, motion);
}
#endif

static float on_atan2(float y, float x) {
    void *frame = spring_frame;
    if (!frame) return native_atan2(y, x);
    __try {
        return momentum_heading(y, x, frame);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return native_atan2(y, x);
    }
}

static int start(void) {
    image = fh2ff_game;
    sin_cos = (SinCos)(image + SIN_COS);
    {
        unsigned char **driver_slot =
            (unsigned char **)(fh2ff_game + camera_vtables[CAMERA_DRIVER - CAMERA_CHASE] + 0x20);
        if (!fh2ff_calls(ATAN2_CALL, ATAN2) || !fh2ff_calls(SPRING_CALL, HEADING_SPRING) ||
            !fh2ff_code_is(HEADING_SPRING, spring_start, sizeof(spring_start)) ||
            *driver_slot != fh2ff_game + MOUNTED_UPDATE) {
            fh2ff_log(
                "DRIFT CAMERA: the cameras' code isn't the 27 Jul 2015 exe's; the cameras stay the game's.\r\n");
            return 0;
        }
    }
    /* the spring and the atan2f first, so the driver's view never runs ours without them */
    if (!fh2ff_hook_call(ATAN2_CALL, (void *)on_atan2, (void **)&native_atan2) ||
        !fh2ff_hook_call(SPRING_CALL, (void *)update_chase_heading, (void **)&game_spring) ||
        !fh2ff_hook_pointer(camera_vtables[CAMERA_DRIVER - CAMERA_CHASE] + 0x20,
                            (void *)update_mounted_camera, (void **)&native_attached_update)) {
        fh2ff_log("DRIFT CAMERA: a hook failed.\r\n");
        return 0;
    }
    fh2ff_log("DRIFT CAMERA: enabled.\r\n");
    return 1;
}

const Fh2ffFeature fh2ff_drift_camera = {"drift camera", start};
