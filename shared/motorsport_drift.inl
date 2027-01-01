/* Both Motorsport games use the same mode order and response curves. */
enum {
    DRIFT_IDX_DRIFT_MODE,
    DRIFT_IDX_CHASE_SENSITIVITY,
    DRIFT_IDX_CHASE_SPEED,
    DRIFT_IDX_CHASE_RANGE,
    DRIFT_IDX_DRIVER_SENSITIVITY,
    DRIFT_IDX_DRIVER_SPEED,
    DRIFT_IDX_DRIVER_RANGE
};
static int drift_view_enabled(unsigned view) {
    int mode = DRIFT_VALUES[DRIFT_IDX_DRIFT_MODE];
    return (mode == 0 && view >= CAMERA_CHASE && view <= CAMERA_DRIVER) ||
           (mode == 1 && view == CAMERA_DRIVER);
}

static float drift_look_speed(unsigned view) {
    int speed = DRIFT_VALUES[view >= CAMERA_DRIVER ? DRIFT_IDX_DRIVER_SPEED : DRIFT_IDX_CHASE_SPEED];
    if (view >= CAMERA_DRIVER) {
        return 2 + speed * 0.1f;
    }
    return speed <= 50 ? 0.25f + speed * 0.015f : 1.0f + (speed - 50) * 0.06f;
}

static float drift_sensitivity(unsigned view) {
    int sensitivity =
        DRIFT_VALUES[view >= CAMERA_DRIVER ? DRIFT_IDX_DRIVER_SENSITIVITY : DRIFT_IDX_CHASE_SENSITIVITY];
    return view >= CAMERA_DRIVER ? sensitivity * sensitivity / 10000.0f : sensitivity / 50.0f;
}

static float clamp_drift_angle(unsigned view, float angle) {
    unsigned setting = view >= CAMERA_DRIVER ? DRIFT_IDX_DRIVER_RANGE : DRIFT_IDX_CHASE_RANGE;
    float range =
        DRIFT_VALUES[setting] * (view >= CAMERA_DRIVER ? 0.7853981633974483f : 2.09439510239f) / 100;
    return angle < -range ? -range : angle > range ? range : angle;
}

static float drift_angle(unsigned view, float angle) {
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
