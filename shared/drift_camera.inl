// Game adapters supply their native offsets, car accessors and view settings.
#include "shared/drift_blend.h"

// Horizontal sideslip measures the camera correction independently of tire surfaces.
typedef struct {
    float peak, remaining;
} DriftTransition;

static DriftTransition chase_transition[3], driver_transition;

// Retain only the strength of a slide. The signed heading always comes from
// this frame, so a left-to-right transition can cross zero without a dead band.
static float transition_weight(DriftTransition *state, float strength, float dt) {
    if (!state) return strength;
    // Refresh through sustained corners even when the angle falls below its peak.
    if (strength >= 0.5f) state->remaining = 0.55f;
    if (strength >= state->peak) {
        state->peak = strength;
    } else if (strength < 0.5f) {
        float step = dt;
        if (state->remaining > 0) {
            float held = step < state->remaining ? step : state->remaining;
            state->remaining -= held;
            step -= held;
        }
        if (step > 0) {
            state->peak -= step * 3.0f;
            if (state->peak < strength) state->peak = strength;
        }
    }
    return state->peak;
}

static float motion_response(float body_z, float body_x, const float velocity[4], DriftTransition *state,
                             float dt) {
    float speed_squared = velocity[0] * velocity[0] + velocity[2] * velocity[2];
    float body_squared = body_x * body_x + body_z * body_z;
    if (!(speed_squared > 4 && speed_squared < 1000000 && body_squared > 0.5f && body_squared < 1.5f)) {
        if (state) *state = (DriftTransition){0};
        return 0;
    }
    float inverse = 1 / _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(speed_squared * body_squared)));
    float x = -velocity[0], z = -velocity[2];
    float alignment = (x * body_x + z * body_z) * inverse;
    if (alignment <= -0.5f) {
        if (state) *state = (DriftTransition){0};
        return 0;
    }
    float blend = drift_curve(speed_squared, 4, 16);
    if (alignment < 0) {
        blend *= (alignment + 0.5f) * 2;
    }
    // Smoothly engage between sin(6 degrees) and sin(20 degrees).
    float lateral = (body_z * x - body_x * z) * inverse;
    float strength = drift_curve(lateral < 0 ? -lateral : lateral, 0.10452846f, 0.34202014f);
    return blend * transition_weight(state, strength, dt);
}

static float drift_motion_weight(float body_z, float body_x, const float velocity[4]) {
    return motion_response(body_z, body_x, velocity, NULL, 0);
}

// The native spring calls momentum_heading with the temporary HeadingFrame.
// Match that exact call so independent cameras never consume a stale sample.
typedef struct {
    void *frame;
    const float *velocity;
    float weight;
} MotionSample;
static MotionSample motion_samples[CAMERA_DRIVER + 1];

static void update_with_motion(CameraView view, void *frame, float dt, unsigned char reset,
                               const float velocity[4], float weight) {
    MotionSample saved = motion_samples[view];
    motion_samples[view] = (MotionSample){frame, velocity, weight};
    native_heading_update(frame, dt, reset);
    motion_samples[view] = saved;
}

static void *chase_bodies[3];

static float smooth_chase(float previous, float target, float dt) {
    if (previous == target || dt == 0) return previous;
    // [3/3] Pade approximation of exp(-dt/tau), scaled by four then
    // squared twice. The freestanding DLL has no libm dependency.
    float x = dt / (4 * (target > previous ? 0.16f : 0.18f));
    float even = 120 + 12 * x * x;
    float odd = x * (60 + x * x);
    float decay = (even - odd) / (even + odd);
    decay *= decay;
    float weight = target + (previous - target) * decay * decay;
    return target == 0 && weight < 0.0001f ? 0 : weight;
}

static float momentum_heading(float body_z, float body_x, void *camera) {
    _Alignas(16) float velocity[4] = {0};
    CameraView view = camera_type(camera);
    float body_heading = native_atan2(body_z, body_x);
    float fallback = view >= CAMERA_DRIVER ? 0 : body_heading;
    if (!float_is_finite(body_x) || !float_is_finite(body_z) || !view || !drift_view_enabled(view))
        return fallback;
    MotionSample *sample = &motion_samples[view];
    float blend;
    const float *motion = velocity;
    if (sample->frame == camera) {
        blend = sample->weight;
        motion = sample->velocity;
    } else {
        if (!car_body(camera, velocity, NULL)) return fallback;
        blend = drift_motion_weight(body_z, body_x, velocity);
    }
    if (!blend) return fallback;
    float heading = native_atan2(-motion[2], -motion[0]);
    float offset = blend * drift_angle(view, heading_difference(heading, body_heading));
    return view >= CAMERA_DRIVER ? offset : body_heading + offset;
}

static DriftSpring drift_spring_tuning(CameraView view) {
    float look_speed = drift_look_speed(view);
    if (view >= CAMERA_DRIVER) {
        return (DriftSpring){look_speed * look_speed / 4.5f, 2 * look_speed / 4.4f};
    }
    float damping_scale = _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(look_speed)));
    return (DriftSpring){0.55f * look_speed, 0.5f * damping_scale};
}

static void tune_drift_spring(float spring[12], float slide, const DriftSpring *tuning) {
    spring[8] *= 1 + (tuning->stiffness - 1) * slide;
    spring[9] *= 1 + (tuning->damping - 1) * slide;
    spring[10] *= 1 - slide;
}

static void update_chase_heading(void *camera, float dt, unsigned char reset) {
    CameraView view = camera_type(camera);
    HeadingFrame frame;
    float spring[12];
    _Alignas(16) float velocity[4] = {0}, axis[4];
    if (!view || view > CAMERA_CHASE_FAR) {
        native_heading_update(camera, dt, reset);
        return;
    }
    unsigned index = view - CAMERA_CHASE;
    void *body = drift_view_enabled(view) ? car_body(camera, velocity, axis) : NULL;
    int continuous = body && !reset && chase_cameras[index] == camera && chase_bodies[index] == body &&
                     dt >= 0 && dt < 0.25f;
    DriftTransition *transition = &chase_transition[index];
    if (!continuous) *transition = (DriftTransition){0};
    float raw = body ? motion_response(-axis[2], -axis[0], velocity, transition, continuous ? dt : 0) : 0;
    float slide = raw;
    if (continuous) {
        slide = smooth_chase(chase_slide_blend[index], slide, dt);
    }
    chase_cameras[index] = camera;
    chase_bodies[index] = body;
    chase_slide_blend[index] = slide;

    // Let the spring settle gradually without steering toward stale or reversed motion.
    float weight = raw < slide ? raw : slide;
    void *settings;
    if (!slide || !float_is_finite(dt) ||
        !memory_read_pointer((unsigned char *)camera + CAMERA_SPRING_OFFSET, &settings) ||
        !memory_read(settings, spring, sizeof(spring)) ||
        !memory_read(camera, &frame.vtable, offsetof(HeadingFrame, target) + sizeof(void *)) ||
        !memory_read((unsigned char *)camera + CAMERA_HEADING_OFFSET, &frame.yaw, 2 * sizeof(float)) ||
        !float_is_finite(spring[8]) || !float_is_finite(spring[9]) || !float_is_finite(spring[10]) ||
        !float_is_finite(spring[11])) {
        update_with_motion(view, camera, dt, reset, velocity, weight);
        return;
    }
    DriftSpring tuning = drift_spring_tuning(view);
    tune_drift_spring(spring, slide, &tuning);
    frame.spring = spring;
    update_with_motion(view, &frame, dt, reset, velocity, weight);
    memory_copy((unsigned char *)camera + CAMERA_HEADING_OFFSET, &frame.yaw, 2 * sizeof(float));
}

static void update_mounted_camera(void *camera, float dt, unsigned char reset) {
    native_attached_update(camera, dt, reset);
    CameraView view = camera_type(camera);
    _Alignas(16) float forward[4], origin[4] = {0}, velocity[4], axis[4];
    void *target;
    if (view != CAMERA_DRIVER) {
        return;
    }
    DriftOffset *state = &driver_offset;
    if (!drift_view_enabled(view) || !float_is_finite(dt) || dt < 0 || dt >= 0.25f) {
        *state = (DriftOffset){0};
        return;
    }
    void *body = car_body(camera, velocity, axis);
    if (!body || !memory_read_pointer((unsigned char *)camera + offsetof(HeadingFrame, target), &target)) {
        *state = (DriftOffset){0};
        return;
    }
    int initialize = reset || state->camera != camera || state->target != target;
    if (initialize) driver_transition = (DriftTransition){0};
    float slide = motion_response(-axis[2], -axis[0], velocity, &driver_transition, dt);
    if (!slide && (!state->camera || (state->angle > -0.00001f && state->angle < 0.00001f &&
                                      state->angular_speed > -0.0001f && state->angular_speed < 0.0001f))) {
        *state = (DriftOffset){0};
        return;
    }
    if (!camera_eye(camera, origin) ||
        !memory_read((unsigned char *)camera + CAMERA_HEADING_OFFSET, forward, sizeof(forward))) {
        *state = (DriftOffset){0};
        return;
    }
    if (!float_is_finite(forward[0]) || !float_is_finite(forward[1]) || !float_is_finite(forward[2])) {
        return;
    }
    float body_heading = native_atan2(-axis[2], -axis[0]);
    if (initialize) {
        *state =
            (DriftOffset){.camera = camera, .target = target, .body_heading = body_heading, .slide = slide};
        return;
    }
    state->slide = recover_slide(state->slide, slide, dt);
    if (clamp_drift_angle(view, 1) > 0) {
        float body_turn = heading_difference(body_heading, state->body_heading);
        float correction = body_turn * state->slide * drift_sensitivity(view);
        state->angle = heading_difference(state->angle - correction, 0);
    }
    state->body_heading = body_heading;
    float spring[12] = {0, 0, 0, 0, 0, 0, 0, 0, 4.5f, 4.4f, 0.67f, 2};
    DriftSpring tuning = drift_spring_tuning(view);
    tune_drift_spring(spring, 1, &tuning);
    HeadingFrame frame;
    frame.vtable = image + camera_vtables[view - CAMERA_CHASE];
    frame.target = target;
    frame.spring = spring;
    frame.yaw = state->angle;
    frame.yaw_speed = state->angular_speed;
    // Rebase the offset as the body turns so the spring smooths world heading.
    update_with_motion(view, &frame, dt, 0, velocity, slide);
    if (!float_is_finite(frame.yaw) || !float_is_finite(frame.yaw_speed)) {
        *state = (DriftOffset){0};
        return;
    }
    state->angle = clamp_drift_angle(view, frame.yaw);
    if ((frame.yaw - state->angle) * frame.yaw_speed > 0) {
        frame.yaw_speed = 0;
    }
    state->angular_speed = frame.yaw_speed;
    float sine, cosine;
    sin_cos(-state->angle, &sine, &cosine);
    float x = forward[0] - origin[0], z = forward[2] - origin[2];
    forward[0] = origin[0] + cosine * x + sine * z;
    forward[2] = origin[2] + cosine * z - sine * x;
    memory_copy((unsigned char *)camera + CAMERA_HEADING_OFFSET, forward, sizeof(forward));
    *((unsigned char *)camera + CAMERA_VIEW_DIRTY_OFFSET) = 1;
}
