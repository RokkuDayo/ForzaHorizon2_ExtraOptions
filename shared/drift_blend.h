#pragma once

// Keep the low-speed fade independent of the slip response.
static inline float drift_curve(float value, float start, float end) {
    if (!(value > start)) return 0;
    if (value >= end) return 1;
    float t = (value - start) / (end - start);
    return t * t * (3 - 2 * t);
}

// One smootherstep with no interior control points. Squaring progress
// delays the strongest response. Slope and curvature vanish at both ends.
static inline float drift_slip_curve(float value, float start, float end) {
    float full = start + 0.72f * (end - start);
    if (!(value > start)) return 0;
    if (value >= full) return 1;
    float t = (value - start) / (full - start);
    float u = t * t;
    // Evaluate the nearer half to avoid rounding past 1 near the plateau.
    float x = u > 0.5f ? 1 - u : u;
    float weight = x * x * x * (10 - x * (15 - 6 * x));
    return u > 0.5f ? 1 - weight : weight;
}

static float heading_difference(float heading, float reference) {
    float difference = heading - reference;
    if (difference > 3.141592653589793f) {
        difference -= 6.283185307179586f;
    } else if (difference < -3.141592653589793f) {
        difference += 6.283185307179586f;
    }
    return difference;
}

static float recover_slide(float previous, float slide, float dt) {
    if (slide < previous && dt > 0 && dt < 0.25f) {
        float decay = dt * 4 / (1 + dt * 4);
        slide = previous + (slide - previous) * decay;
        if (slide < 0.0001f) {
            slide = 0;
        }
    }
    return slide;
}
