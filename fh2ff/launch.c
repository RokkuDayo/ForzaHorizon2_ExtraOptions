// FH2 launch regulation, adapted from pavankumar-dss (PR #127).
#include "fh2ff/internal.h"
#include "fh2ff/settings.h"
#include "fh2/autodrive_game.h"
#include "shared/launch_regulator.h"
#include <xmmintrin.h>

#define CAR_PHYSICS 0x4c08
#define CAR_TARGET 0x20
#define NITROUS_GETTER 0x12fd900
#define TARGET_VTABLE 0x2c9ccd8
#define VELOCITY_GETTER 0xf8aad0
#define ACTION_VALUE 0x1094630
typedef float (*ActionValue)(void *, int, int);
typedef void *(*VelocityGetter)(void *, float *);
static unsigned char *game_image;
static float share;
static LaunchState state;

static void *local_car;

static void launch_control_reset(void) {
    state = (LaunchState){0};
}

static void *car_physics(void *car) {
    void *physics, *vtable, *getter;
    if (!memory_read_pointer((unsigned char *)car + CAR_PHYSICS, &physics) || !physics ||
        !memory_read_pointer(physics, &vtable) || !vtable ||
        !memory_read_pointer((unsigned char *)vtable + 0x378, &getter) ||
        getter != game_image + NITROUS_GETTER) {
        return NULL;
    }
    return physics;
}

// The car's speed squared (m/s), or -1 if it can't be read.
#include "shared/horizon_launch_speed.inl"

static float regulate(unsigned char *body, float dt, float gas, float speed, int automatic, int handbrake) {
    return launch_step(&state, body, dt, gas, speed, automatic, handbrake, share, 0x11bc, 0x4b0);
}

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) float FfTestLaunch(unsigned char *body, float gas, float speed, int automatic,
                                         int handbrake) {
    return regulate(body, 1.0f / 60.0f, gas, speed, automatic, handbrake);
}
#endif

// RSI points at the local car slot, RDI holds the native action manager.
// Action 3 feeds the handbrake field at input frame +0x10.
static float launch_gas(void *manager, void *car, const unsigned char *frame, float gas) {
    ActionValue action = (ActionValue)(game_image + ACTION_VALUE);
    if (!car || car != local_car || !autodrive_game_window_focused()) {
        state.holding = 0;
        state.elapsed = 0;
        return gas;
    }
    // A race can reuse the free-roam car. Refresh the mode even when the
    // previous launch was spent, without querying the profile on every frame.
    static ULONGLONG next_check;
    ULONGLONG now = GetTickCount64();
    if (!state.body || now >= next_check) {
        int context = fh2ff_event_context();
        if (context < 0) {
            launch_control_reset();
            return gas;
        }
        if (state.automatic != (context != 2)) launch_control_reset();
        state.automatic = context != 2;
        next_check = now + 150;
    }
    if (state.spent && !state.holding && !state.elapsed) return gas;
    if (gas < 0.5f && state.body && !state.automatic) {
        state.holding = 0;
        state.elapsed = 0;
        return gas;
    }
    int handbrake = 0;
    if (!state.automatic && gas >= 0.5f) handbrake = action(manager, 0, 3) > 0.5f || fh2ff_launch_down();
    if (state.body && !state.automatic && !handbrake && !state.holding && !state.elapsed) return gas;
    unsigned char *body = car_physics(car);
    if (!body) return gas;
    int automatic = state.automatic;
    float squared = speed_squared(car);
    if (!(squared >= 0)) return gas;
    float speed = _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(squared)));
    return regulate(body, *(const float *)(frame + 0x128), gas, speed, automatic, handbrake);
}

void fh2ff_player_update(void *car) {
    if (car != local_car || !fh2ff_setting(FH2FF_LAUNCH)) launch_control_reset();
    local_car = car;
    fh2ff_shadow_car(car);
}

// Intercept the result of action 0 just before the game stores it in the input frame.
static void gas_result(Fh2ffContext *ctx) {
    if (!fh2ff_setting(FH2FF_LAUNCH)) return;
    void *car = *(void **)ctx->rsi;
    if (car != local_car) return;
    float gas;
    memory_copy(&gas, ctx->xmm[0], sizeof(gas));
    gas = launch_gas((void *)ctx->rdi, car, (const unsigned char *)ctx->rbp, gas);
    memory_copy(ctx->xmm[0], &gas, sizeof(gas));
}

static int start(void) {
    int rpm = fh2ff_ini_int(L"LaunchControl", L"RPM", 60);
    share = (rpm >= 20 && rpm <= 95 ? rpm : 60) * 0.01f;
    game_image = fh2ff_game;
    return fh2ff_calls(0x304185, ACTION_VALUE) &&
           fh2ff_code_is(0x30417d, "\x45\x33\xc0\x33\xd2\x48\x8b\xcf", 8) &&
           fh2ff_hook_instruction(0x30418a, "\xc5\xfa\x11\x44\x24\x20", 6, -1, gas_result);
}

const Fh2ffFeature fh2ff_launch = {"Launch Control", start};
