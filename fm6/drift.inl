/* FM6 Monument. The chase heading update takes a camera target at +0x10.
   Attached cameras store an absolute look-at point at the same yaw offset. */
#include "fh2/camera_views.h"
#include <xmmintrin.h>
enum {
    WORLD_VELOCITY_SLOT = 0x2a0,
    NATIVE_WORLD_VELOCITY = 0x84e450,
    CAMERA_SPRING_OFFSET = 0x180,
    CAMERA_HEADING_OFFSET = 0x1b0,
    CAMERA_VIEW_DIRTY_OFFSET = 0x20a
};
static const unsigned camera_vtables[] = {0x19eeb70, 0x19eedb0, 0x19eeff0, 0x19ee660};
typedef float (*ArcTangent)(float, float);
typedef void *(*VectorGetter)(void *, float *);
typedef void *(*AxisGetter)(void *, float *, int);
typedef void (*CameraUpdate)(void *, float, unsigned char);

typedef struct {
    void *vtable, *reserved, *target;
    unsigned char unused[0x168];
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

#define DRIFT_VALUES (values + DRIFT_FIRST)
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
    if (!memory_read_pointer((unsigned char *)camera + offsetof(HeadingFrame, target), &target) || !target ||
        !memory_read_pointer(target, &vtable) ||
        !memory_read_pointer((unsigned char *)vtable + 0x48, &getter))
        return NULL;
    /* These are the same camera-target interface calls made by the native
       heading update. Race/player targets may wrap the car; do not assume its
       concrete vtable or a private car+physics pointer offset. */
    body = ((void *(*)(void *))getter)(target);
    if (!body || !memory_read_pointer(body, &body_vtable)) return NULL;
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
    // FM6 stores an absolute look-at point.
    return memory_read((unsigned char *)camera + 0x1a0, origin, 4 * sizeof(float)) &&
           float_is_finite(origin[0]) && float_is_finite(origin[2]);
}

#include "shared/drift_camera.inl"

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) float fm6_test_transition(DriftTransition *state, float x, float z, float dt) {
    float motion[4] = {x, 0, z, 0};
    return motion_response(-1, 0, motion, state, dt);
}

__declspec(dllexport) float fm6_test_slide(float x, float z, float axis_x, float axis_z) {
    float motion[4] = {x, 0, z, 0};
    return drift_motion_weight(-axis_z, -axis_x, motion);
}
#endif

static int drift_call(unsigned site, Byte *stub, void *fn, int pass_camera) {
    /* At the native atan2 call RSI holds the heading frame. Pass it as R8. */
    if (pass_camera) memory_copy(stub, "\x49\x89\xf0", 3);
    jump(stub + (pass_camera ? 3 : 0), fn);
    intptr_t delta = (intptr_t)stub - (intptr_t)(image + site + 5);
    if (delta != (int32_t)delta) return 0;
    Byte call[5] = {0xe8};
    memory_copy(call + 1, &delta, 4);
    return stage(site, call, 5);
}
static int setup_drift(void) {
    native_atan2 = (ArcTangent)(image + 0x83106e);
    native_heading_update = (CameraUpdate)(image + 0x1ed618);
    native_attached_update = (CameraUpdate)(image + 0x1ee720);
    CameraUpdate driver_update = update_mounted_camera;
    unsigned slot = camera_vtables[CAMERA_DRIVER - 1] + 0x18;
    return matches(slot, &native_attached_update, 8) && matches(0x1ed6a4, "\xe8\xc5\x39\x64\x00", 5) &&
           matches(0x1eda76, "\xe8\x9d\xfb\xff\xff", 5) &&
           drift_call(0x1ed6a4, relay + 256, momentum_heading, 1) &&
           drift_call(0x1eda76, relay + 288, update_chase_heading, 0) && stage(slot, &driver_update, 8);
}
