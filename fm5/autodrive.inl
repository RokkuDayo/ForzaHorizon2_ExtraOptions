#include "shared/localization.h"
#include "shared/logging.h"
enum {
    SPIN_TAG = 16,
    CUT_TAG = 18,
    HUD_DAMAGE_UPDATE = 0x3cce00,
    HUD_CAR = 0xb8,
    HUD_NEXT_SLOT = 0x41c,
    HUD_SLOTS = 0x3b0,
    DAMAGE_VTABLE = 0x227dbd8,
    SCENE_ANIMATE = 0x518,
    HUD_QUEUE_SIZE = 0x760,
    NOTICE_STRING = 0x8e38d0,
    HUD_PLAYER = 0xcc,
    FADE_NATIVE = 0x59d8a0,
    TELEMETRY_ACTION = 0x6785f0,
    SHOT_STRIDE = 0x4c0,
    SHOT_SELECTION = 0x638,
    SHOT_ACTIVE = 0x630,
    SHOT_CONFIG = 0x238,
    SHOT_END = 0x248,
    SHOT_TIME = 0x318,
    GROUP_SWITCH = 0x5daee0,
    CAMERA_UPDATE = 0x1631f0,
    CAM_TARGET = 0x170,
    CAM_COUNT = 0x160,
    CAM_ACTIVE = 0x190,
    CAR_MODE = 0x4c10,
    CAM_GROUPS = 0x118,
    CAM_END = 0x120,
    CAM_RELATIVE = 0x240,
    SHOT_DATA = 0x118,
    SHOT_KEYS = 0x240,
};
static int drive_enabled(void) {
    return fm5_settings_values()[FM5_AUTODRIVE];
}
static int drive_cinematic(void) {
    return fm5_settings_values()[FM5_AUTODRIVE_CINEMATIC];
}
static unsigned drive_buttons(void) {
    return fm5_menu_buttons();
}
static int drive_focused(void) {
    return fm5_driving_focus();
}
static int drive_photo(void) {
    return photo.page != NULL;
}
static void drive_hud(int on) {
    fm5_cinematic_hud(on);
}
static void show_drive_notice(void *slot, void **text) {
    ((void (*)(void *, void **))(image + 0x3c7d90))(slot, text);
}
// Run after FM5 resolves its view and before it updates the active lens.
static int current_group(unsigned char *cam) {
    return *((int *(*)(void *))(image + 0x1634b0))(cam + 0x140);
}

// Mirror FM5's own takeover and return paths at 1c31b6 and 1c3366.
static int change_driver(unsigned char *car, void *driver, int enable) {
    int *mode = (int *)(car + 0x4c10);
    void *vt = NULL, *fn = NULL;
    if (*mode != enable || !memory_read_pointer(driver, &vt) ||
        !memory_read_pointer((unsigned char *)vt + 0x68, &fn) ||
        (uintptr_t)fn - (uintptr_t)image - 0x1000 >= 0x1000600)
        return 0;
    *mode = !enable;
    ((void (*)(void *, int))fn)(driver, !enable);
    return *mode == !enable;
}

enum { REWIND_VETO = 0x505a60 };
#define DRIVE_NOTICE localized_text_from_tables(image ? image + 0x25e7ae8 : NULL)->driveEnabled
#include "shared/motorsport_autodrive.inl"
#undef DRIVE_NOTICE
void fm5_cancel_autodrive(void) {
    cancel_drive();
}
static void driver_update(unsigned char *car, float dt) {
    if (fm5_vehicle_local_car(car)) {
        unsigned short buttons = 0;
        void *controller = NULL;
        int allowed = fm5_driving_focus() && !photo.page && !car[0x3d4] &&
                      driving_input(&buttons, auto_key != 0, &controller);
        DWORD now = (DWORD)GetTickCount64();
        DWORD tap = InterlockedExchange(&tap_time, 0);
        int visible = telemetry_visible(now);
        int down = allowed && ((tap && now - tap < 150) ||
                               (auto_pad && auto_pad != 2 && (buttons & auto_pad) == auto_pad) ||
                               fm5_keyboard_down(auto_key));
        int manual = 0;
        if (allowed && drive.active && car == drive.car) {
            LaunchAction action = (LaunchAction)(image + 0x678ab0);
            float steer = ((LaunchAction)(image + 0x678bf0))(controller, 0, 2);
            manual = steer < -.15f || steer > .15f || action(controller, 0, 0) > .1f ||
                     action(controller, 0, 1) > .1f || action(controller, 0, 3) > .5f;
        }
        if (visible && drive.active && car == drive.car && !photo.page && !car[0x3d4]) {
            allowed = 1;
            manual = 0;
        }
        drive_tick(car, *(void **)(car + 0x4c08), allowed, !visible && down, manual, now);
        if (visible) drive.held = 1;
    }
    ((void (*)(void *, float))(image + 0x1799c0))(car, dt);
}

static unsigned prepare_autodrive(Fm5Site *sites, const wchar_t *ini) {
    auto_pad = fm5_read_binding(ini, L"AutodriveXbox", 1, L"DPadDown");
    auto_key = fm5_read_binding(ini, L"AutodriveKeyboard", 0, L"F2");
    void *originals[] = {image + 0x1799c0, image + 0x59d8a0};
    void *callbacks[] = {(void *)driver_update, (void *)combine_fade};
    for (unsigned i = 0; i < 2; ++i) {
        sites[i] = (Fm5Site){.rva = i ? 0x22b5a20 : 0x21e4d78, .size = 8};
        memory_copy(sites[i].original, &originals[i], 8);
        memory_copy(sites[i].replacement, &callbacks[i], 8);
    }
    void *camera = image + 0x1631f0, *update = (void *)cinema_update;
    sites[2] = (Fm5Site){.rva = 0x21e4778, .size = 8};
    memory_copy(sites[2].original, &camera, 8);
    memory_copy(sites[2].replacement, &update, 8);
    const struct {
        int stub, call, original;
        void *hook;
    } hooks[] = {{0x3c1642, 0x3c9563, 0x3cce00, (void *)damage_update},
                 {0x3c1664, 0x3c69f1, 0x6785f0, (void *)telemetry_open},
                 {0x3c1794, 0x479dfe, 0x6785f0, (void *)telemetry_page},
                 {0x505081, 0x504f44, REWIND_VETO, (void *)drive_rewind_blocked}};
    for (unsigned i = 0; i < sizeof(hooks) / sizeof(hooks[0]); ++i) {
        Fm5Site *stub = sites + 3 + i * 2, *call = stub + 1;
        *stub = (Fm5Site){.rva = hooks[i].stub,
                          .size = 12,
                          .replacement = {0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0}};
        for (unsigned j = 0; j < 12; ++j)
            stub->original[j] = 0xcc;
        memory_copy(stub->replacement + 2, &hooks[i].hook, 8);
        *call = (Fm5Site){.rva = hooks[i].call, .size = 5, .original = {0xe8}, .replacement = {0xe8}};
        int32_t before = hooks[i].original - hooks[i].call - 5, after = hooks[i].stub - hooks[i].call - 5;
        memory_copy(call->original + 1, &before, 4);
        memory_copy(call->replacement + 1, &after, 4);
    }
    return 3 + 2 * (sizeof(hooks) / sizeof(hooks[0]));
}

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) int Fm5TestGesture(unsigned pad, int mapped, DWORD now, int visible) {
    auto_pad = 2;
    int open = telemetry_gesture(pad, mapped, now, visible);
    return open ? 1 : InterlockedExchange(&tap_time, 0) ? 2 : 0;
}
__declspec(dllexport) float Fm5TestDrive(unsigned char *car, void *driver, int allowed, int down, int manual,
                                         DWORD now) {
    drive_tick(car, driver, allowed, down, manual, now);
    return fade_start ? black_amount(now - (DWORD)fade_start) : 0;
}
#endif
