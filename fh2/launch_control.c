#include "shared/localization.h"
// Adapted from pavankumar-dss, Extra Options PR #127.
#include "fh2/features.h"
#include "shared/launch_regulator.h"
#include "fh2/video_settings.h"
#include <xmmintrin.h>
#include "fh2/launch_control.h"
#include "fh2/bindings.h"
#include "fh2/game_input.h"
#include "fh2/autodrive_game.h"
#include "fh2/autodrive_notice.h"
#include "shared/logging.h"
#include "shared/support.h"

#define CAR_PHYSICS 0x4c08
#define CAR_TARGET 0x20
#define PHYSICS_VTABLE 0x2eb5e18
#define TARGET_VTABLE 0x2c5ce28
#define VELOCITY_GETTER 0xf646b0
#define ACTION_VALUE 0x106e3e0
#define GAS_CALL 0x2fdb7d
#define GAS_THUNK 0x300bd1

typedef float (*ActionValue)(void *, int, int);
typedef void *(*VelocityGetter)(void *, float *);
static unsigned char *game_image;
static float share;
static LaunchState state;
static int notice, focused;
static float notice_time;
static void *local_car;

void launch_control_reset(void) {
    state = (LaunchState){0};
}

static void *car_physics(void *car) {
    void *physics, *vtable;
    if (!memory_read_pointer((unsigned char *)car + CAR_PHYSICS, &physics) || !physics ||
        !memory_read_pointer(physics, &vtable) || vtable != game_image + PHYSICS_VTABLE) {
        return NULL;
    }
    return physics;
}

// The car's speed squared (m/s), or -1 if it can't be read.
#include "shared/horizon_launch_speed.inl"

static int extra_binding(void) {
    if (binding_keyboard(BIND_LAUNCH_CONTROL) && binding_key_down(BIND_LAUNCH_CONTROL)) return 1;
    void *controller;
    unsigned short buttons;
    return binding_xbox(BIND_LAUNCH_CONTROL) && !autodrive_game_buttons(&controller, &buttons) &&
           binding_pad_down(BIND_LAUNCH_CONTROL, buttons);
}

// RSI points at the local car slot, RDI holds the native action manager.
// Action 3 feeds the handbrake field at input frame +0x10.
static float launch_gas(void *manager, void *car, const unsigned char *frame) {
    ActionValue action = (ActionValue)(game_image + ACTION_VALUE);
    float gas = action(manager, 0, 0);
    if (!video_setting_get(LAUNCH_CONTROL_ENABLED) || !focused || car != local_car || !car ||
        autodrive_active()) {
        state.holding = 0;
        state.elapsed = 0;
        return gas;
    }
    if (state.spent && !state.holding && !state.elapsed) return gas;
    if (gas < 0.5f && state.body && !state.automatic) {
        state.holding = 0;
        state.elapsed = 0;
        return gas;
    }
    int handbrake = 0;
    if (!state.automatic && gas >= 0.5f) handbrake = action(manager, 0, 3) > 0.5f || extra_binding();
    if (state.body && !state.automatic && !handbrake && !state.holding && !state.elapsed) return gas;
    unsigned char *body = car_physics(car);
    if (!body) return gas;
    int automatic = state.automatic;
    if (state.body != body || (!state.automatic && handbrake && !state.holding)) {
        int context = autodrive_game_event_context();
        if (context < 0) return gas;
        automatic = context != 2;
    }
    float squared = speed_squared(car);
    if (!(squared >= 0)) return gas;
    float speed = _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(squared)));
    return launch_step(&state, body, *(const float *)(frame + 0x128), gas, speed, automatic, handbrake, share,
                       0x11bc, 0x4b0);
}

void launch_control_tick(void *car, float dt, int active) {
    if (local_car != car) launch_control_reset();
    local_car = car;
    focused = active;
    if (!active || !video_setting_get(LAUNCH_CONTROL_ENABLED)) {
        state.holding = 0;
        state.elapsed = 0;
    }
    if (state.holding && !notice && !autodrive_active()) {
        char label[256];
        if (localized_upper_utf8(fh2_localized_text(game_image)->ui[UI_launch], label, sizeof(label)))
            notice = autodrive_notice_show_label(label);
        notice_time = 0;
    }
    if (notice && (!state.holding || autodrive_active())) {
        if (!autodrive_active()) autodrive_notice_clear();
        notice = 0;
    }
    if (notice && dt > 0 && dt <= 1) {
        notice_time += dt;
        autodrive_notice_update(notice_time);
    }
}

static unsigned char thunk[15] = {0x49, 0x89, 0xe8, 0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0};
static unsigned char call[13] = {0x48, 0x8b, 0x16, 0x48, 0x8b, 0xcf, 0x90, 0x90, 0xe8};
static const unsigned char padding[15] = {0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc,
                                          0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc};
static const unsigned char original_call[13] = {0x45, 0x33, 0xc0, 0x33, 0xd2, 0x48, 0x8b,
                                                0xcf, 0xe8, 0x56, 0x08, 0xd7, 0};
static const unsigned char *const accepted_thunk[] = {padding, thunk};
static const unsigned char *const accepted_call[] = {original_call, call};
PatchDefinition launch_control_hook_patches[2] = {
    {GAS_THUNK, 0, 15, GROUP_LAUNCH_CONTROL, "launch_control_gas_thunk", padding, thunk, thunk,
     accepted_thunk, 2},
    {GAS_CALL, 0, 13, GROUP_LAUNCH_CONTROL, "launch_control_gas_read", original_call, call, call,
     accepted_call, 2},
};

void launch_control_bind(unsigned char *image, const ModOptions *options) {
    game_image = image;
    share = options->launch_control_rpm * 0.01f;
    launch_control_reset();
    uintptr_t callback = (uintptr_t)launch_gas;
    memory_copy(thunk + 5, &callback, 8);
    int32_t displacement = GAS_THUNK - GAS_CALL - 13;
    memory_copy(call + 9, &displacement, 4);
}
