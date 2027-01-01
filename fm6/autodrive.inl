enum {
    SPIN_TAG = 17,
    CUT_TAG = 19,
    HUD_DAMAGE_UPDATE = 0xaee02c,
    HUD_CAR = 0x128,
    HUD_NEXT_SLOT = 0x598,
    HUD_SLOTS = 0x528,
    DAMAGE_VTABLE = 0x1994cc0,
    SCENE_ANIMATE = 0x520,
    HUD_QUEUE_SIZE = 0x8d8,
    NOTICE_STRING = 0x27f7a8,
    HUD_PLAYER = 0x13c,
    FADE_NATIVE = 0x1fff9c,
    TELEMETRY_ACTION = 0x25fd80,
    SHOT_STRIDE = 0x4d0,
    SHOT_SELECTION = 0x790,
    SHOT_ACTIVE = 0x788,
    SHOT_CONFIG = 0x398,
    SHOT_END = 0x3a8,
    SHOT_TIME = 0x478,
    GROUP_SWITCH = 0x5c58b0,
    CAMERA_UPDATE = 0x1a5cc8,
    CAM_TARGET = 0x1e0,
    CAM_COUNT = 0x1c8,
    CAM_ACTIVE = 0x200,
    CAR_MODE = 0x4df8,
    CAM_GROUPS = 0x180,
    CAM_END = 0x188,
    CAM_RELATIVE = 0x2d0,
    SHOT_DATA = 0x208,
    SHOT_KEYS = 0x3a0,
};
static int drive_enabled(void) {
    return values[AUTO_SETTING];
}
static int drive_cinematic(void) {
    return values[CINEMA_SETTING];
}
static int drive_photo(void) {
    return hidden_driver.page != NULL;
}
static int drive_focused(void) {
    return drive_focus;
}
static void drive_hud(int on) {
    InterlockedExchange(&cinema_hidden, on);
}
static unsigned drive_buttons(void) {
    MakePad pad;
    return make_controller && !make_controller(0, &pad) ? pad.buttons : 0;
}
static void show_drive_notice(void *slot, void **text) {
    ((void (*)(void *, void **, Byte))(image + 0xaeb84c))(slot, text, 0);
}
// The back of MultiCam's group deque is the active view (1A5D21).
static int current_group(Byte *cam) {
    struct {
        void *proxy;
        int **blocks;
        size_t capacity, first, count;
    } q;
    memory_copy(&q, cam + 0x1a8, sizeof(q));
    if (!q.blocks || !q.count || !q.capacity || (q.capacity & (q.capacity - 1))) return -1;
    size_t n = q.first + q.count - 1;
    return q.blocks[(n / 4) & (q.capacity - 1)][n % 4];
}
static int change_driver(Byte *car, void *driver, int enable) {
    if (*(void **)(car + 0x4df0) != driver || *(int *)(car + CAR_MODE) != enable) return 0;
    ((void (*)(void *, Byte))(image + 0xd44d58))(car, (Byte)enable);
    return *(int *)(car + CAR_MODE) == !enable;
}
enum { REWIND_VETO = 0xce6410 };
#define DRIVE_NOTICE fm6_localized_text()->driveEnabled
#include "shared/motorsport_autodrive.inl"
#undef DRIVE_NOTICE
static void pause_autodrive(void) {
    cancel_drive();
    drive_hud(0);
    InterlockedExchange(&ui_hidden, 0);
    InterlockedExchange(&drive_focus, 0);
}
static void driver_update(Byte *car, float dt) {
    void *sim = pointer(pointer(pointer(image, 0x1ddace0), 0x48), 0xd0);
    void *drivers = pointer(sim, 0x370);
    if (drivers && drivers != pointer(sim, 0x378) && pointer(pointer(drivers, 0), 0x28) == car) {
        DWORD now = (DWORD)GetTickCount64(), tap = InterlockedExchange(&tap_time, 0);
        int visible = telemetry_visible(now);
        void *controller = pointer(pointer(image, 0x1dfa130), 0xf998);
        int allowed = controller && !drive_photo() && !car[0x43d] &&
                      (drive_focused() || (visible && drive.active && drive.car == car));
        int down = allowed && !visible &&
                   ((tap && now - tap < 150) || binding_down(auto_pad == 2 ? 0 : auto_pad, auto_key));
        int manual = 0;
        if (allowed && !visible && drive.active && drive.car == car) {
            LaunchAction action = (LaunchAction)(image + 0x2603a8);
            float steer = ((LaunchAction)(image + 0x25f8f4))(controller, 0, 2);
            manual = steer < -.15f || steer > .15f || action(controller, 0, 0) > .1f ||
                     action(controller, 0, 1) > .1f || action(controller, 0, 3) > .5f;
        }
        drive_tick(car, *(void **)(car + 0x4df0), allowed, down, manual, now);
        if (visible) drive.held = 1;
    }
    ((void (*)(Byte *, float))(image + 0xa3f1a4))(car, dt);
}
static int setup_autodrive(void) {
    auto_pad = menu_read_binding(ini, L"AutodriveXbox", 1, L"DPadDown");
    auto_key = menu_read_binding(ini, L"AutodriveKeyboard", 0, L"F2");
    const struct {
        unsigned slot, original;
        void *hook;
    } hooks[] = {{0x1962098, 0xa3f1a4, driver_update},
                 {0x19e8530, FADE_NATIVE, combine_fade},
                 {0x1961de8, CAMERA_UPDATE, cinema_update}};
    for (unsigned i = 0; i < ARRAY_COUNT(hooks); ++i) {
        void *original = image + hooks[i].original;
        if (!matches(hooks[i].slot, &original, 8) || !stage(hooks[i].slot, &hooks[i].hook, 8)) return 0;
    }
    const struct {
        unsigned site, target;
        void *hook;
    } calls[] = {{0x5a35b3, HUD_DAMAGE_UPDATE, damage_update},
                 {0x260955, TELEMETRY_ACTION, telemetry_open},
                 {0xc94b66, TELEMETRY_ACTION, telemetry_page},
                 {0x1eb3bc, REWIND_VETO, drive_rewind_blocked}};
    for (unsigned i = 0; i < ARRAY_COUNT(calls); ++i) {
        unsigned site = calls[i].site;
        int32_t delta = calls[i].target - site - 5;
        if (!matches(site, "\xe8", 1) || !matches(site + 1, &delta, 4) ||
            !drift_call(site, relay + 2112 + 32 * i, calls[i].hook, 0))
            return 0;
    }
    return 1;
}
