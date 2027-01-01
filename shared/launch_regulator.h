#ifndef EO_LAUNCH_REGULATOR_H
#define EO_LAUNCH_REGULATOR_H
// PI regulator with 100 ms of anticipation, adapted from pavankumar-dss (PR #127).
typedef struct {
    float integral, previous, rate;
} LaunchRegulator;
static inline float launch_unit(float x) {
    return x < 0 ? 0 : x > 1 ? 1 : x;
}
static inline float launch_regulate(LaunchRegulator *r, int first, float spin, float redline, float share,
                                    float dt) {
    if (first) *r = (LaunchRegulator){0.05f, spin, 0};
    r->rate += ((spin - r->previous) / dt - r->rate) * launch_unit(dt / 0.05f);
    r->previous = spin;
    float error = (share * redline - spin) / redline;
    r->integral = launch_unit(r->integral + error * 2.0f * dt);
    return launch_unit(r->integral + (error - r->rate * 0.1f / redline) * 6.0f);
}

// Wheel angular velocity is in rad/s. Use a conservative effective radius
// and a speed margin to tolerate different tire sizes and cornering.
typedef struct {
    LaunchRegulator regulator;
    void *body;
    int holding, spent, automatic, armed;
    float elapsed, reduction;
} LaunchState;

static inline float launch_step_layout(LaunchState *s, unsigned char *body, float dt, float gas, float speed,
                                       int automatic, int handbrake, float share, unsigned wheel_offset,
                                       unsigned stride, unsigned redline_offset) {
    if (body != s->body || automatic != s->automatic)
        *s = (LaunchState){.body = body, .automatic = automatic};
    if (!(dt > 0 && dt <= 1 && speed >= 0 && speed < 500)) {
        s->armed = 0;
        s->holding = 0;
        s->elapsed = 0;
        return gas;
    }
    // The grid arms the launch independently of pedal position. A lift
    // must neither cancel traction control nor extend its time limit.
    if (automatic && !s->spent) {
        if (speed <= 0.5f)
            s->armed = 1;
        else
            s->spent = 1;
    }
    if (automatic ? !s->spent : handbrake) {
        if (speed <= (s->holding ? 1.0f : 0.5f)) {
            if (!(gas >= 0.5f)) {
                s->holding = 0;
                return gas;
            }
            float spin = *(float *)(body + 0x148), red = *(float *)(body + redline_offset),
                  limit = *(float *)(body + redline_offset + 4);
            if (!(red > 0 && red < 3000 && limit >= red && spin >= 0 && spin < 5000)) {
                s->armed = 0;
                s->holding = 0;
                s->elapsed = 0;
                return gas;
            }
            int first = !s->holding;
            s->holding = 1;
            s->elapsed = 0;
            s->reduction = 0;
            float output = launch_regulate(&s->regulator, first, spin > limit ? limit : spin, red, share, dt);
            return output < gas ? output : gas;
        }
    }
    if (s->holding || s->armed) {
        s->armed = 0;
        s->holding = 0;
        s->elapsed = dt;
    } else if (s->elapsed > 0)
        s->elapsed += dt;
    else
        return gas;
    if (s->elapsed > 2.5f || speed >= 22 || handbrake) {
        s->elapsed = 0;
        return gas;
    }
    float fastest = 0;
    for (unsigned i = 0; i < 4; ++i) {
        float omega = *(float *)(body + wheel_offset + i * stride);
        if (omega < 0) omega = -omega;
        if (omega > fastest && omega < 2000) fastest = omega;
    }
    float slip = fastest * 0.30f - speed * 1.12f - 1.5f;
    float target = 0.65f * launch_unit(slip / 6.0f);
    s->reduction += (target - s->reduction) * launch_unit(dt * (target > s->reduction ? 20 : 6));
    return gas *
           (1 - s->reduction * launch_unit((2.5f - s->elapsed) * 2) * launch_unit((22 - speed) * 0.25f));
}
static inline float launch_step(LaunchState *s, unsigned char *body, float dt, float gas, float speed,
                                int automatic, int handbrake, float share, unsigned wheel_offset,
                                unsigned stride) {
    return launch_step_layout(s, body, dt, gas, speed, automatic, handbrake, share, wheel_offset, stride,
                              0x1c8);
}
// Motorsport gets one automatic grid launch per body. Switch to manual
// only on a stationary handbrake start, preserving grid traction on release.
typedef float (*LaunchAction)(void *, int, int);
static inline float motorsport_launch(LaunchState *s, unsigned char *body, float dt, float gas, float speed,
                                      void *manager, LaunchAction action, float share, unsigned wheel_offset,
                                      unsigned stride, unsigned redline_offset) {
    if (speed < 0) speed = -speed;
    int automatic = s->body != body || s->automatic;
    int handbrake = 0;
    if (s->body == body && (!automatic || s->spent)) {
        if (action && gas >= 0.5f && speed <= (s->holding ? 1.0f : 0.5f))
            handbrake = action(manager, 0, 3) > 0.5f;
        if (handbrake) automatic = 0;
        if (!handbrake && !s->holding && !s->elapsed && !s->armed) return gas;
    }
    return launch_step_layout(s, body, dt, gas, speed, automatic, handbrake, share, wheel_offset, stride,
                              redline_offset);
}
#endif
