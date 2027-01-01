#include "fh2/bindings.h"
#include "fh2/autodrive_game.h"
#include "fh2/launch_control.h"
#include "fh2/game_input.h"
#include "fh2/autodrive_notice.h"
#include "fh2/autodrive_ui.h"
#include "fh2/ui_controls.h"
#include "fh2/features.h"
#include "shared/logging.h"
#include "shared/support.h"
#include "fh2/vehicle_controls.h"
#include "fh2/video_settings.h"

#define CINEMATIC_DELAY 3.0f

typedef void (*UpdateFn)(void *, float);
typedef void (*ActionFn)(void *);
typedef void *(*DestroyFn)(void *, unsigned);
static unsigned char *game_image;
static int cinematic_enabled, autodrive_enabled;
static volatile LONG telemetry_open, reset_telemetry_tap;
static int f2_was_down, key_blocked = 1, pad_was_down, pad_blocked = 1;

static void *previous_controller;
static void *available_tracker;
static void *observed_event_route, *observed_event_car;

typedef struct {
    void *satnav, *tracker, *car, *route;
    float elapsed;
    int cinematic, tried_camera, event;
    AutodriveCamera camera;
} AutodriveState;

static AutodriveState drive;
static volatile LONG rewind_blocked;

int autodrive_active(void) {
    return drive.car != NULL;
}

static void stop_driving(int flash) {
    if (!drive.car) {
        return;
    }
    void *camera = drive.camera.camera;
    autodrive_notice_clear();
    autodrive_ui_set_hidden(0);
    int restored = autodrive_game_restore_camera(&drive.camera);
    autodrive_game_set_ai(drive.car, 0);
    autodrive_game_end_route(drive.tracker);
    autodrive_game_clear_rewind();
    autodrive_game_release_car(drive.car);
    if (flash && restored) {
        autodrive_game_flash(camera);
    }
    drive = (AutodriveState){0};
    InterlockedExchange(&rewind_blocked, 0);
}

void autodrive_set_options(int enabled, int cinematic) {
    cinematic_enabled = cinematic != 0;
    if (autodrive_enabled == enabled) return;
    autodrive_enabled = enabled;
    InterlockedExchange(&telemetry_open, 0);
    InterlockedExchange(&reset_telemetry_tap, 1);
    key_blocked = pad_blocked = 1;
    observed_event_car = observed_event_route = NULL;
    if (!enabled) stop_driving(0);
}

static int allowed_to_drive(void *controller, int event) {
    if (event) {
        return video_setting_get(AUTODRIVE_MODE) == 2 && autodrive_game_can_drive(controller);
    }
    return autodrive_game_can_start(controller) ||
           (video_setting_get(AUTODRIVE_MODE) == 2 && autodrive_game_can_drive(controller));
}

static void start_driving(void *satnav, void *controller, void *event_route) {
    if (!allowed_to_drive(controller, event_route != NULL)) {
        return;
    }
    int arrived;
    void *route = event_route;
    arrived = 0;
    if (!route) {
        route = autodrive_game_route(satnav, &arrived);
    }
    if (!route || arrived) {
        return;
    }
    if (!event_route && !autodrive_game_tracker_matches(available_tracker, satnav)) {
        return;
    }
    void *car = autodrive_game_get_car();
    if (!car) {
        return;
    }
    if (!event_route && autodrive_game_event_route(car)) {
        autodrive_game_release_car(car);
        return; // Event routes are exclusively handled by the opt-in car update.
    }
    if (autodrive_game_driver_mode(car) != 1) {
        autodrive_game_release_car(car);
        return;
    }
    if (!event_route && !autodrive_game_begin_route(available_tracker)) {
        autodrive_game_release_car(car);
        log_append("AUTODRIVE: GPS event-route tracking could not start, or is "
                   "already owned.\r\n");
        return;
    }
    if (!autodrive_game_set_ai(car, 1)) {
        if (!event_route) {
            autodrive_game_end_route(available_tracker);
        }
        autodrive_game_release_car(car);
        log_append("AUTODRIVE: native AI driver handoff failed.\r\n");
        return;
    }
    drive.satnav = satnav;
    drive.tracker = event_route ? NULL : available_tracker;
    InterlockedExchange(&rewind_blocked, 1);
    drive.car = car;
    drive.route = route;
    drive.event = event_route != NULL;
    autodrive_notice_show();
}

static void enter_cinematic(void) {
    drive.tried_camera = 1;
    if (!autodrive_game_slow_spin(&drive.camera)) {
        return;
    }
    drive.cinematic = 1;
    autodrive_ui_set_hidden(1);
    autodrive_game_flash(drive.camera.camera);
}

enum { DOWN_TAP_MS = 350, DPAD_DOWN = 2 };

// Run on the native HUD input path. Leave mapped holds and the actual
// transition (including the sticky telemetry setting) to the game.
static float telemetry_gesture(float mapped, int visible, int down, DWORD now) {
    static int pending, wait_for_release = 1;
    static DWORD start;
    if (!autodrive_enabled) return mapped;
    // Discard a partial press even if the HUD was suspended in Assists.
    if (InterlockedExchange(&reset_telemetry_tap, 0)) {
        pending = 0;
        wait_for_release = 1;
    }
    InterlockedExchange(&telemetry_open, visible);
    // Block opening only after the cinematic camera takes over. A visible
    // telemetry page must still be able to consume its close action.
    if (!visible && drive.cinematic) mapped = 0;
    if (!visible || mapped != 0 || down < 0) {
        pending = 0;
        wait_for_release = 1;
        return mapped;
    }
    // A hold can still be down on the first frame of the telemetry screen.
    if (wait_for_release) {
        wait_for_release = down;
        return 0;
    }
    if (down) {
        if (!pending) start = now;
        pending = 1;
        return 0;
    }
    int close = pending && now - start < DOWN_TAP_MS;
    pending = 0;
    return close ? 1.0f : 0.0f;
}

static float telemetry_action(void *input, int player, int action) {
    float mapped = ((float (*)(void *, int, int))(game_image + 0x106f040))(input, player, action);
    if (!autodrive_enabled) return mapped;
    void *screens = ((void *(*)(void))(game_image + 0x1412fe0))();
    int visible = screens && ((int (*)(void *))(*(void ***)screens)[0x180 / 8])(screens) == 0xb5;
    void *controller;
    unsigned short buttons;
    int down = -1;
    if (visible && autodrive_game_window_focused() && !autodrive_game_buttons(&controller, &buttons))
        down = !!(buttons & DPAD_DOWN);
    return telemetry_gesture(mapped, visible, down, (DWORD)GetTickCount64());
}

// D-pad Down is shared with native telemetry. Only a short release toggles Autodrive.
static int autodrive_pad_toggle(int down, int valid, int shared, DWORD now) {
    static DWORD pressed_at;
    if (!valid || down < 0 || (shared && InterlockedCompareExchange(&telemetry_open, 0, 0))) {
        pad_blocked = 1;
        pad_was_down = 0;
        return 0;
    }
    if (down) {
        if (pad_blocked || pad_was_down) return 0;
        pad_was_down = 1;
        pressed_at = now;
        return !shared;
    }
    int tap = shared && !pad_blocked && pad_was_down && now - pressed_at < DOWN_TAP_MS;
    pad_blocked = pad_was_down = 0;
    return tap;
}

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) void Fh2TestSetAutodrive(int enabled) {
    autodrive_set_options(enabled, 0);
}
__declspec(dllexport) void Fh2TestCinematicCamera(int active) {
    drive.cinematic = active;
}
__declspec(dllexport) float Fh2TestTelemetryGesture(float mapped, int visible, int down, DWORD now) {
    return telemetry_gesture(mapped, visible, down, now);
}
__declspec(dllexport) int Fh2TestAutodrivePad(int down, int valid, int shared, DWORD now) {
    return autodrive_pad_toggle(down, valid, shared, now);
}
#endif

static void autodrive_tick(void *satnav, void *event_route, float dt, int f2, int escape, int focused) {
    if (!focused) {
        key_blocked = 1;
    } else if (!f2) {
        key_blocked = 0;
    }
    int pressed = f2 && !f2_was_down && !key_blocked;
    f2_was_down = f2;
    void *controller;
    int down = autodrive_game_dpad_down(&controller);
    int allowed = allowed_to_drive(controller, event_route != NULL || drive.event);
    if (!allowed) {
        key_blocked = pad_blocked = 1;
        pressed = 0;
    }
    pressed |= autodrive_pad_toggle(down, allowed && focused && !escape && controller == previous_controller,
                                    binding_xbox(BIND_AUTODRIVE) == DPAD_DOWN, (DWORD)GetTickCount64());
    previous_controller = controller;
    if (drive.car) {
        if ((event_route != NULL) != drive.event || (!drive.event && satnav != drive.satnav)) {
            return;
        }
        if (pressed || escape || !focused) {
            stop_driving(pressed && focused && !escape && autodrive_game_is_freeroam());
            return;
        }
        if (!allowed || (drive.event && video_setting_get(AUTODRIVE_MODE) != 2)) {
            stop_driving(0);
            return;
        }
        if (autodrive_game_driving_input(controller)) {
            stop_driving(1);
            return;
        }
        void *current_car = autodrive_game_get_car();
        int same_car = current_car == drive.car;
        autodrive_game_release_car(current_car);
        if (!same_car || autodrive_game_driver_mode(drive.car) != 0) {
            stop_driving(0);
            return;
        }
        int arrived;
        void *route = event_route;
        arrived = 0;
        if (!drive.event) {
            route = autodrive_game_route(satnav, &arrived);
        }
        if (arrived || route != drive.route) {
            stop_driving(1);
            return;
        }
        if (dt > 0.0f && dt <= 1.0f) {
            drive.elapsed += dt;
        }
        autodrive_notice_update(drive.elapsed);
        if (cinematic_enabled && !drive.tried_camera && drive.elapsed >= CINEMATIC_DELAY) {
            enter_cinematic();
        } else if (drive.cinematic) {
            autodrive_game_cycle_camera(&drive.camera);
        }
    } else if (focused && pressed && !escape) {
        start_driving(satnav, controller, event_route);
    }
}

static void satnav_update(void *self, float dt) {
    ((UpdateFn)(game_image + 0x6b4d30))(self, dt);
    if (autodrive_enabled) {
        if (drive.event) {
            return;
        }
        if (!drive.car && video_setting_get(AUTODRIVE_MODE) == 2) {
            void *car = autodrive_game_get_car();
            int event = autodrive_game_event_route(car) != NULL;
            autodrive_game_release_car(car);
            if (event) {
                return; // The local-car update owns event input, even without GPS.
            }
        }
        KeyboardInput input = game_input_read();
        autodrive_tick(self, NULL, dt, input.toggle, input.cancel, input.focused);
    }
}

void autodrive_event_tick(void *car, float dt) {
    if (!autodrive_enabled) {
        return;
    }
    if (!drive.event && video_setting_get(AUTODRIVE_MODE) != 2) {
        observed_event_route = observed_event_car = NULL;
        return;
    }
    // A GPS drive retains its tracker until cancellation or a context change.
    // Its generated route may also be exposed through the native car bindings.
    if (drive.car && !drive.event) {
        return;
    }
    void *route = autodrive_game_event_route(car);
    if (route != observed_event_route || car != observed_event_car) {
        key_blocked = pad_blocked = 1;
        observed_event_route = route;
        observed_event_car = car;
    }
    if (!drive.event && !route) {
        return;
    }
    if (drive.event && (!route || car != drive.car)) {
        stop_driving(0);
        key_blocked = pad_blocked = 1;
        return;
    }
    KeyboardInput input = game_input_read();
    autodrive_tick(NULL, route, dt, input.toggle, input.cancel, input.focused);
}

static void satnav_deactivate(void *self) {
    if (self == drive.satnav) {
        stop_driving(0);
    }
    ((ActionFn)(game_image + 0x6c0c70))(self);
}

static void tracker_update(void *self, float dt) {
    available_tracker = self;
    ((UpdateFn)(game_image + 0x6b4e40))(self, dt);
}

static void *tracker_destroy(void *self, unsigned flags) {
    if (self == drive.tracker) {
        stop_driving(0);
    }
    if (self == available_tracker) {
        available_tracker = 0;
    }
    return ((DestroyFn)(game_image + 0x6a26e0))(self, flags);
}

static void pause_enter(void *self) {
    stop_driving(0);
    autodrive_ui_set_hidden(0);
    ui_controls_restore();
    key_blocked = pad_blocked = 1;
    ((ActionFn)(game_image + 0x8e98e0))(self);
}

static void event_context_enter(void *self) {
    launch_control_reset();
    stop_driving(0);
    key_blocked = pad_blocked = 1;
    ((ActionFn)(game_image + 0x912860))(self);
}

static unsigned char original_pointers[12][8], hook_pointers[12][8];
static const unsigned char *accepted_pointers[12][2];
PatchDefinition autodrive_hook_patches[12];

static unsigned char drive_rewind_blocked(void) {
    if (InterlockedCompareExchange(&rewind_blocked, 0, 0)) return 1;
    return ((unsigned char (*)(void))(game_image + 0x99eb30))();
}

// Redirect only the veto check in CanRewind.
enum { REWIND_CALL = 0x99c2e1, REWIND_THUNK = 0x99c442 };
static const unsigned char thunk_padding[12] = {0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc,
                                                0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc};
static unsigned char rewind_thunk[12] = {0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0};
static const unsigned char rewind_original[5] = {0xe8, 0x4a, 0x28, 0, 0};
static unsigned char rewind_call[5] = {0xe8};
static const unsigned char *const accepted_thunk[] = {thunk_padding, rewind_thunk};
static const unsigned char *const accepted_call[] = {rewind_original, rewind_call};
PatchDefinition autodrive_rewind_patches[2] = {{REWIND_THUNK, 0, 12, GROUP_AUTODRIVE,
                                                "autodrive_rewind_thunk", thunk_padding, rewind_thunk,
                                                rewind_thunk, accepted_thunk, 2},
                                               {REWIND_CALL, 0, 5, GROUP_AUTODRIVE, "autodrive_rewind_call",
                                                rewind_original, rewind_call, rewind_call, accepted_call, 2}};

enum { TELEMETRY_CALL = 0x964c61, TELEMETRY_THUNK = 0x964603 };
static unsigned char telemetry_thunk[12] = {0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0};
static const unsigned char telemetry_original[5] = {0xe8, 0xda, 0xa3, 0x70, 0};
static unsigned char telemetry_call[5] = {0xe8};
static const unsigned char *const telemetry_thunks[] = {thunk_padding, telemetry_thunk};
static const unsigned char *const telemetry_calls[] = {telemetry_original, telemetry_call};
PatchDefinition autodrive_telemetry_patches[2] = {
    {TELEMETRY_THUNK, 0, 12, GROUP_AUTODRIVE, "telemetry_thunk", thunk_padding, telemetry_thunk,
     telemetry_thunk, telemetry_thunks, 2},
    {TELEMETRY_CALL, 0, 5, GROUP_AUTODRIVE, "telemetry_call", telemetry_original, telemetry_call,
     telemetry_call, telemetry_calls, 2}};

void autodrive_prepare_hooks(unsigned char *image, const ModOptions *options) {
    static const unsigned slots[] = {0x2cc3198, 0x2cc31b0, 0x2cc3288, 0x2cc3278, 0x2d16698, 0x2d1ea50,
                                     0x2e7f040, 0x2ecfaa8, 0x2ecfaa0, 0x2e832a8, 0x2f09088, 0x2f09080};
    static const unsigned originals[] = {0x6b4d30,  0x6c0c70,  0x6b4e40,  0x6a26e0,  0x8e98e0,  0x912860,
                                         0x1140ed0, 0x15b51a0, 0x15b5110, 0x1140ed0, 0x15b51a0, 0x15b5110};
    static const char *names[] = {
        "autodrive_gps_update",           "autodrive_gps_deactivation", "autodrive_tracker_update",
        "autodrive_tracker_destruction",  "autodrive_pause_entry",      "autodrive_event_context_entry",
        "autodrive_ui_wait_render",       "autodrive_ui_draw",          "autodrive_ui_present",
        "autodrive_ui_wait_render_plain", "autodrive_ui_draw_base",     "autodrive_ui_present_base"};
    uintptr_t hooks[] = {(uintptr_t)satnav_update,
                         (uintptr_t)satnav_deactivate,
                         (uintptr_t)tracker_update,
                         (uintptr_t)tracker_destroy,
                         (uintptr_t)pause_enter,
                         (uintptr_t)event_context_enter,
                         (uintptr_t)autodrive_ui_wait_render,
                         (uintptr_t)autodrive_ui_draw,
                         (uintptr_t)autodrive_ui_present,
                         (uintptr_t)autodrive_ui_wait_render,
                         (uintptr_t)autodrive_ui_draw,
                         (uintptr_t)autodrive_ui_present};
    game_image = image;
    uintptr_t callback = (uintptr_t)drive_rewind_blocked;
    int32_t displacement = REWIND_THUNK - REWIND_CALL - 5;
    memory_copy(rewind_thunk + 2, &callback, sizeof(callback));
    memory_copy(rewind_call + 1, &displacement, sizeof(displacement));
    callback = (uintptr_t)telemetry_action;
    displacement = TELEMETRY_THUNK - TELEMETRY_CALL - 5;
    memory_copy(telemetry_thunk + 2, &callback, sizeof(callback));
    memory_copy(telemetry_call + 1, &displacement, sizeof(displacement));
    autodrive_game_bind(image);
    vehicle_controls_bind(image);
    autodrive_enabled = options->autodrive;
    autodrive_notice_prepare(image);
    autodrive_ui_prepare(image);
    cinematic_enabled = options->autodrive_cinematic;
    for (unsigned i = 0; i < 12; ++i) {
        uintptr_t original = (uintptr_t)(image + originals[i]);
        memory_copy(original_pointers[i], &original, 8);
        memory_copy(hook_pointers[i], &hooks[i], 8);
        accepted_pointers[i][0] = original_pointers[i];
        accepted_pointers[i][1] = hook_pointers[i];
        autodrive_hook_patches[i] =
            (PatchDefinition){slots[i],
                              0,
                              8,
                              (i == 4 || i >= 6) ? GROUP_VIDEO_OPTIONS : GROUP_AUTODRIVE,
                              names[i],
                              original_pointers[i],
                              hook_pointers[i],
                              hook_pointers[i],
                              accepted_pointers[i],
                              2};
    }
}

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) int Fh2TestAutodriveState(void) {
    return drive.car ? (drive.cinematic ? 2 : 1) : 0;
}

__declspec(dllexport) void Fh2TestAutodriveEventTick(void *car, float dt) {
    autodrive_event_tick(car, dt);
}

__declspec(dllexport) void *Fh2TestAutodriveHookAddress(unsigned index) {
    uintptr_t address = 0;
    if (index < 12) {
        memory_copy(&address, hook_pointers[index], 8);
    }
    return (void *)address;
}
#endif
