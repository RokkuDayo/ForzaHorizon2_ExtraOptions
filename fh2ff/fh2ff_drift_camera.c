#include "fh2ff/fh2ff_internal.h"
#include "fh2ff/fh2ff_settings.h"
#include <stddef.h>
#include <windows.h>
#include <xmmintrin.h>

/* Drift camera: in a slide the camera looks where the car is going rather than where its nose points, as in Forza
   Horizon 4 and later; Extra Options' (fh2/drift_camera.c, docs/DRIFT_CAMERA_NOTES.md) for FH2, with Fast & Furious's
   addresses. The same code runs in both games:
    - The chase cameras (CCamFollow 0x2EC0690, CCamFollowLow 0x2EC0900, CCamFollowHigh 0x2EC0B70) turn with a heading
      spring, game+0x105C390(camera, dt, reset), called from their update at game+0x106243D. That call is hooked: in a
      slide the spring runs on a copy of the camera's frame with its settings (CameraSettings.ini's, [camera+0x180]
      [8..11]) retuned by how much the car slides, and its yaw (+0x1C0, +0x1C4) is written back.
    - Inside the spring, its heading comes from atan2f(-axis.z, -axis.x) (the call at game+0x105C439): hooked to give
      the car's heading turned towards its momentum, by how much it slides.
    - The driver's view (CCamDriver's update, vtable slot +0x20, game+0x1062150) is hooked: after the game's update,
      its look direction (+0x1C0) is turned by an offset that follows the slide through the same spring, and the view
      marked to be made again (+0x21A).
   How much it slides: the car body's (target +0x4BE8; CCarDynamics, vtable 0x2EFCED8) lateral slip on the grounded
   wheels, its slot +0x1D8 (game+0x12ECD30) and wheel contact slot +0x4F8 (game+0x130F0E0; +0x4E0 in FH2, as F&F's
   CCarDynamics has 3 more virtual functions before it), and the car's velocity against its heading (the target's
   +0x10, game+0xF8AAD0, and +0x20, game+0xF88650).

   Extra Options has the camera reach its callback through stubs in padding between FH2's functions; Fast & Furious has
   none there, so the camera (or frame) the spring is given is kept in a global by the two hooks that call the spring,
   and the atan2f hook reads it. (It was thread_local in the platform's version; there is no TLS here, so it is a
   plain volatile global: the cameras update on the one game thread.)

   FH2FF_ExtraOptions.ini [DriftCamera]: Mode=1 (0 on, 1 driver's view only, 2 off); ChaseSensitivity=35, ChaseSpeed=70,
   ChaseRange=80, DriverSensitivity=70, DriverSpeed=55, DriverRange=65 (0 to 100). */

enum { UNKNOWN, CHASE, CHASE_NEAR, CHASE_FAR, DRIVER, HOOD, BUMPER };
typedef int View;
static const unsigned vtables[] = {0x2EC0690, 0x2EC0900, 0x2EC0B70, 0x2EC0410, 0x2EC0198, 0x2EB8690};
enum {
    PREDICTED_TARGET = 0x2EC1830,
    CAR_TARGET = 0x2C9CCD8,
    PLAYER_CAR_TARGET = 0x2EB3618,
    CAR_VELOCITY = 0xF8AAD0,
    CAR_AXIS = 0xF88650,
    WHEEL_SLIP = 0x12ECD30,
    WHEEL_CONTACT = 0x130F0E0,
    WHEEL_SLIP_SLOT = 0x1D8,
    WHEEL_CONTACT_SLOT = 0x4F8,
    BODY = 0x4BE8,
    SPRING = 0x180,
    HEADING = 0x1C0,
    VIEW_DIRTY = 0x21A,
    ATAN2_CALL = 0x105C439,
    ATAN2 = 0xF3E062, /* call [MSVCR110!atan2f]'s thunk */
    SPRING_CALL = 0x106243D,
    HEADING_SPRING = 0x105C390,
    MOUNTED_UPDATE = 0x1062150,
    SIN_COS = 0x1277ED0
};
static const unsigned char spring_start[] = {0xC5, 0xFA, 0x11, 0x4C, 0x24, 0x10, 0x55, 0x56, 0x48, 0x81, 0xEC, 0xE8};

typedef float (*Atan2Fn)(float y, float x);
typedef void (*CameraUpdateFn)(void *camera, float dt, unsigned char reset);
typedef void *(*VectorFn)(void *target, float *out);
typedef void *(*AxisFn)(void *target, float *out, int axis);
typedef float (*SlipFn)(void *body, int wheel);
typedef void *(*ContactFn)(void *body, int wheel);
typedef void (*SinCosFn)(float angle, float *sine, float *cosine);

static Atan2Fn game_atan2;           /* the hooked call's own target (or the next hook's) */
static CameraUpdateFn game_spring;   /* the heading spring, as the chase update's call reaches it */
static CameraUpdateFn game_mounted;  /* the driver view's update slot's own */
static void *volatile spring_frame;  /* the camera (or our frame) the spring is running for */

/* The settings. */
enum { MODE_ON, MODE_DRIVER_ONLY, MODE_OFF };
enum { CHASE_SENSITIVITY, CHASE_SPEED, CHASE_RANGE, DRIVER_SENSITIVITY, DRIVER_SPEED, DRIVER_RANGE, VALUES };
/* As they are now (the HUD page changes them as the game runs). */
#define mode fh2ff_setting(FH2FF_DRIFT_MODE)
#define values(i) fh2ff_setting(FH2FF_DRIFT_CHASE_SENSITIVITY + (i))

static float absolute(float value) { return value < 0 ? -value : value; }
static float square_root(float value) { return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(value))); }

#define AT(type, pointer, offset) (*(type *)((unsigned char *)(pointer) + (offset)))

static int view_on(View v) {
    return (mode == MODE_ON && v >= CHASE && v <= DRIVER) || (mode == MODE_DRIVER_ONLY && v == DRIVER);
}
static float look_speed(View v) {
    int s = values(v >= DRIVER ? DRIVER_SPEED : CHASE_SPEED);
    if (v >= DRIVER) return 2 + s * 0.1f;
    return s <= 50 ? 0.25f + s * 0.015f : 1.0f + (s - 50) * 0.06f;
}
static float sensitivity(View v) {
    int s = values(v >= DRIVER ? DRIVER_SENSITIVITY : CHASE_SENSITIVITY);
    return v >= DRIVER ? s * s / 10000.0f : s / 50.0f;
}
static float clamp_angle(View v, float angle) {
    float range = values(v >= DRIVER ? DRIVER_RANGE : CHASE_RANGE) *
                  (v >= DRIVER ? 0.7853981633974483f : 2.09439510239f) / 100;
    return angle < -range ? -range : angle > range ? range : angle;
}
static float drift_angle(View v, float angle) {
    angle *= sensitivity(v);
    if (v >= DRIVER) {
        float range = clamp_angle(v, 1);
        float magnitude = absolute(angle);
        float start = range * 0.75f, shoulder = range * 0.25f;
        if (shoulder > 0 && magnitude > start) {
            float excess = magnitude - start;
            magnitude = start + shoulder * excess / (shoulder + excess);
            return angle < 0 ? -magnitude : magnitude;
        }
    }
    return clamp_angle(v, angle);
}

/* A frame the spring can run on: the camera's vtable and target, the spring settings' pointer and its yaw. */
typedef struct {
    void *vtable, *target;
    unsigned char unused[0x170];
    float *spring;
    unsigned char unused_after_spring[0x38];
    float yaw, yaw_speed;
} HeadingFrame;
_Static_assert(offsetof(HeadingFrame, spring) == SPRING, "the spring settings' place");
_Static_assert(offsetof(HeadingFrame, yaw) == HEADING, "the yaw's place");

typedef struct {
    void *camera, *target;
    float angle, angular_speed, body_heading, slide;
} DriftOffset;
static DriftOffset mounted_offset;
static void *chase_cameras[3];
static float chase_slide[3];

typedef struct {
    float stiffness, damping;
} Tuning;

static View view_of(const void *camera) {
    long long vt = (long long)AT(unsigned char *, camera, 0) - (long long)fh2ff_game;
    for (int i = 0; i < 6; ++i)
        if (vt == (long long)vtables[i]) return i + 1;
    return UNKNOWN;
}

static int finite3(const float *v) { return float_is_finite(v[0]) && float_is_finite(v[1]) && float_is_finite(v[2]); }

/* The car body the camera follows, its velocity and (if asked) its heading axis; null if it isn't a car as known. */
static void *car_body(void *camera, float velocity[4], float axis[4]) {
    void *target = AT(void *, camera, 8);
    for (int depth = 0; depth < 3 && target; ++depth) {
        unsigned char *vt = AT(unsigned char *, target, 0);
        void *body;
        if (vt == fh2ff_game + PREDICTED_TARGET) {
            target = AT(void *, target, 8);
            continue;
        }
        body = (vt == fh2ff_game + CAR_TARGET || vt == fh2ff_game + PLAYER_CAR_TARGET) ? AT(void *, target, BODY) : NULL;
        if (!body || AT(unsigned char *, vt, 0x10) != fh2ff_game + CAR_VELOCITY) return NULL;
        ((VectorFn)(fh2ff_game + CAR_VELOCITY))(target, velocity);
        if (!finite3(velocity)) return NULL;
        if (axis) {
            if (AT(unsigned char *, vt, 0x20) != fh2ff_game + CAR_AXIS) return NULL;
            ((AxisFn)(fh2ff_game + CAR_AXIS))(target, axis, 2);
            if (!finite3(axis)) return NULL;
        }
        return body;
    }
    return NULL;
}

/* How much the car slides, 0 to 1, from its grounded wheels' lateral slip. */
static float slide_weight(void *body) {
    unsigned char *vt;
    SlipFn slip_of = (SlipFn)(fh2ff_game + WHEEL_SLIP);
    ContactFn contact = (ContactFn)(fh2ff_game + WHEEL_CONTACT);
    float slip = 0, blend;
    unsigned contacts = 0;
    if (!body) return 0;
    vt = AT(unsigned char *, body, 0);
    if (AT(unsigned char *, vt, WHEEL_SLIP_SLOT) != fh2ff_game + WHEEL_SLIP ||
        AT(unsigned char *, vt, WHEEL_CONTACT_SLOT) != fh2ff_game + WHEEL_CONTACT)
        return 0;
    for (int axle = 0; axle < 2; ++axle) {
        float total = 0;
        unsigned grounded = 0;
        for (int wheel = axle * 2; wheel < axle * 2 + 2; ++wheel) {
            float lateral;
            if (!contact(body, wheel)) continue;
            lateral = slip_of(body, wheel);
            if (!float_is_finite(lateral)) return 0;
            total += absolute(lateral);
            ++grounded, ++contacts;
        }
        if (grounded && total / grounded > slip) slip = total / grounded;
    }
    if (!contacts) return 1; /* in the air: keep following its momentum */
    if (slip <= 1) return 0; /* within the tyres' grip */
    if (slip >= 1.35f) return 1;
    blend = (slip - 1) / 0.35f;
    return blend * blend * (3 - 2 * blend);
}

static float heading_difference(float heading, float reference) {
    float d = heading - reference;
    if (d > 3.141592653589793f) d -= 6.283185307179586f;
    else if (d < -3.141592653589793f) d += 6.283185307179586f;
    return d;
}

static float momentum_weight(float body_z, float body_x, const float velocity[4], float direction[2]) {
    float speed2 = velocity[0] * velocity[0] + velocity[2] * velocity[2];
    float body2 = body_x * body_x + body_z * body_z;
    float inverse, x, z, alignment, blend;
    if (!(speed2 > 4 && speed2 < 1000000 && body2 > 0.5f && body2 < 1.5f)) return 0;
    inverse = 1 / square_root(speed2);
    x = -velocity[0] * inverse, z = -velocity[2] * inverse;
    alignment = x * body_x + z * body_z;
    if (alignment <= -0.5f) return 0;
    blend = speed2 >= 16 ? 1 : (speed2 - 4) / 12;
    blend = blend * blend * (3 - 2 * blend);
    if (alignment < 0) blend *= (alignment + 0.5f) * 2;
    direction[0] = x, direction[1] = z;
    return blend;
}

/* The spring's heading for `frame`: the car's, turned towards its momentum in a slide (chase); for the driver's
   frame, the offset alone. */
static float momentum_heading(float body_z, float body_x, void *frame) {
    _Alignas(16) float velocity[4] = {0, 0, 0, 0};
    View v = view_of(frame);
    float body_heading = game_atan2(body_z, body_x);
    float fallback = v >= DRIVER ? 0 : body_heading;
    void *body = NULL;
    float direction[2], blend, heading, offset;
    if (!float_is_finite(body_x) || !float_is_finite(body_z) || !v || !view_on(v) ||
        !(body = car_body(frame, velocity, NULL)))
        return fallback;
    blend = slide_weight(body) * momentum_weight(body_z, body_x, velocity, direction);
    if (!blend) return fallback;
    heading = game_atan2(body_z + (direction[1] - body_z) * blend, body_x + (direction[0] - body_x) * blend);
    offset = drift_angle(v, heading_difference(heading, body_heading));
    return v >= DRIVER ? offset : body_heading + offset;
}

static float on_atan2(float y, float x) {
    void *frame = spring_frame;
    if (!frame) return game_atan2(y, x);
    __try {
        return momentum_heading(y, x, frame);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return game_atan2(y, x);
    }
}

static Tuning spring_tuning(View v) {
    float speed = look_speed(v);
    Tuning t;
    if (v >= DRIVER) {
        t.stiffness = speed * speed / 4.5f, t.damping = 2 * speed / 4.4f;
    } else {
        t.stiffness = 0.55f * speed, t.damping = 0.5f * square_root(speed);
    }
    return t;
}
static void tune(float spring[12], float slide, const Tuning *t) {
    spring[8] *= 1 + (t->stiffness - 1) * slide;
    spring[9] *= 1 + (t->damping - 1) * slide;
    spring[10] *= 1 - slide;
}
static float recover_slide(float previous, float slide, float dt) {
    if (slide < previous && dt > 0 && dt < 0.25f) {
        float decay = dt * 4 / (1 + dt * 4);
        slide = previous + (slide - previous) * decay;
        if (slide < 0.0001f) slide = 0;
    }
    return slide;
}

static void run_spring(void *frame, float dt, unsigned char reset) {
    void *was = spring_frame;
    spring_frame = frame;
    game_spring(frame, dt, reset);
    spring_frame = was;
}

/* The chase cameras' heading spring, with its settings retuned in a slide. False: run the game's as it is. */
static int chase_spring(void *camera, float dt, unsigned char reset) {
    View v = view_of(camera);
    _Alignas(16) float velocity[4];
    float slide = view_on(v) ? slide_weight(car_body(camera, velocity, NULL)) : 0;
    const float *settings;
    float spring[12];
    HeadingFrame frame;
    Tuning tuning;
    float *out;
    if (v && v <= CHASE_FAR && float_is_finite(dt) && dt > 0 && dt < 0.25f) {
        int i = v - CHASE;
        if (chase_cameras[i] != camera || reset) chase_cameras[i] = camera, chase_slide[i] = slide;
        slide = recover_slide(chase_slide[i], slide, dt);
        chase_slide[i] = slide;
    }
    settings = v && v <= CHASE_FAR ? AT(float *, camera, SPRING) : NULL;
    if (!slide || !settings || !float_is_finite(dt)) return 0;
    memory_copy(spring, settings, sizeof(spring));
    if (!float_is_finite(spring[8]) || !float_is_finite(spring[9]) || !float_is_finite(spring[11])) return 0;
    frame.vtable = AT(void *, camera, 0);
    frame.target = AT(void *, camera, 8);
    frame.yaw = AT(float, camera, HEADING);
    frame.yaw_speed = AT(float, camera, HEADING + 4);
    tuning = spring_tuning(v);
    tune(spring, slide, &tuning);
    frame.spring = spring;
    run_spring(&frame, dt, reset);
    out = (float *)((unsigned char *)camera + HEADING);
    out[0] = frame.yaw, out[1] = frame.yaw_speed;
    return 1;
}

static int chase_spring_guarded(void *camera, float dt, unsigned char reset) {
    __try {
        return chase_spring(camera, dt, reset);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static void on_chase_spring(void *camera, float dt, unsigned char reset) {
    if (!chase_spring_guarded(camera, dt, reset)) run_spring(camera, dt, reset);
}

static void clear_offset(void) {
    DriftOffset none = {0, 0, 0, 0, 0, 0};
    mounted_offset = none;
}

/* The driver's view: its look direction turned by the slide's offset, after the game's update. */
static void driver_offset(void *camera, float dt) {
    DriftOffset *state = &mounted_offset;
    _Alignas(16) float forward[4], velocity[4], axis[4];
    void *body, *target;
    float direction[2], slide, body_heading, spring[12] = {0, 0, 0, 0, 0, 0, 0, 0, 4.5f, 4.4f, 0.67f, 2};
    float sine, cosine, x, z;
    HeadingFrame frame;
    Tuning tuning;
    if (view_of(camera) != DRIVER) return;
    body = car_body(camera, velocity, axis);
    slide = body && view_on(DRIVER) ? slide_weight(body) * momentum_weight(-axis[2], -axis[0], velocity, direction) : 0;
    target = AT(void *, camera, 8);
    if (!float_is_finite(dt) || dt < 0 || dt >= 0.25f || !body) {
        clear_offset();
        return;
    }
    memory_copy(forward, (unsigned char *)camera + HEADING, sizeof(forward));
    if (!finite3(forward)) return;
    if (!slide && (!state->camera || (absolute(state->angle) < 0.00001f && absolute(state->angular_speed) < 0.0001f))) {
        clear_offset();
        return;
    }
    body_heading = game_atan2(-axis[2], -axis[0]);
    if (state->camera != camera || state->target != target) {
        state->camera = camera, state->target = target;
        state->angle = 0, state->angular_speed = 0;
        state->body_heading = body_heading, state->slide = slide;
        return;
    }
    state->slide = recover_slide(state->slide, slide, dt);
    if (view_on(DRIVER) && clamp_angle(DRIVER, 1) > 0) {
        float correction = heading_difference(body_heading, state->body_heading) * state->slide * sensitivity(DRIVER);
        state->angle = heading_difference(state->angle - correction, 0);
    }
    state->body_heading = body_heading;
    tuning = spring_tuning(DRIVER);
    tune(spring, 1, &tuning);
    frame.vtable = fh2ff_game + vtables[DRIVER - 1];
    frame.target = target;
    frame.spring = spring;
    frame.yaw = state->angle;
    frame.yaw_speed = state->angular_speed;
    run_spring(&frame, dt, 0); /* the offset smoothed as the body turns */
    if (!float_is_finite(frame.yaw) || !float_is_finite(frame.yaw_speed)) {
        clear_offset();
        return;
    }
    state->angle = clamp_angle(DRIVER, frame.yaw);
    if ((frame.yaw - state->angle) * frame.yaw_speed > 0) frame.yaw_speed = 0;
    state->angular_speed = frame.yaw_speed;
    ((SinCosFn)(fh2ff_game + SIN_COS))(-state->angle, &sine, &cosine);
    x = forward[0], z = forward[2];
    forward[0] = cosine * x + sine * z;
    forward[2] = cosine * z - sine * x;
    memory_copy((unsigned char *)camera + HEADING, forward, sizeof(forward));
    ((unsigned char *)camera)[VIEW_DIRTY] = 1;
}

static void on_mounted_update(void *camera, float dt, unsigned char reset) {
    game_mounted(camera, dt, reset);
    if (mode == MODE_OFF) return;
    __try {
        driver_offset(camera, dt);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        clear_offset();
    }
}

static int start(void) {
    {
        unsigned char **driver_slot = (unsigned char **)(fh2ff_game + vtables[DRIVER - 1] + 0x20);
        if (!fh2ff_calls(ATAN2_CALL, ATAN2) || !fh2ff_calls(SPRING_CALL, HEADING_SPRING) ||
            !fh2ff_code_is(HEADING_SPRING, spring_start, sizeof(spring_start)) || *driver_slot != fh2ff_game + MOUNTED_UPDATE) {
            fh2ff_log("DRIFT CAMERA: the cameras' code isn't the 27 Jul 2015 exe's; the cameras stay the game's.\r\n");
            return 0;
        }
    }
    /* the spring and the atan2f first, so the driver's view never runs ours without them */
    if (!fh2ff_hook_call(ATAN2_CALL, (void *)on_atan2, (void **)&game_atan2) ||
        !fh2ff_hook_call(SPRING_CALL, (void *)on_chase_spring, (void **)&game_spring) ||
        !fh2ff_hook_pointer(vtables[DRIVER - 1] + 0x20, (void *)on_mounted_update, (void **)&game_mounted)) {
        fh2ff_log("DRIFT CAMERA: a hook failed.\r\n");
        return 0;
    }
    fh2ff_log("DRIFT CAMERA: drift camera applied.\r\n");
    return 1;
}

const Fh2ffFeature fh2ff_drift_camera = {"drift camera", start};
