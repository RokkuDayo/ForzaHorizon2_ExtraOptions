#include "fh2ff/fh2ff_internal.h"

/* Photo Mode: the camera without its limits, and the driver hidden with RB, as Extra Options' (patch group
   PHOTO_CAMERA; fh2/driver_options.c's photo visibility) in FH2, at Fast & Furious's sites.

    - Unrestricted camera: the world photo camera's update (CCamPhotoMode, game+0x39CE30) skips its collision and
      bounds (the jne at game+0x39CEC8 always taken to its end), and the photo UI's restrictions (game+0xADACD0) skip
      their collision (game+0xADAD31) and height clamp (game+0xADADAB), so the camera goes through walls and as high
      and low as you like. The bounds pass (game+0x39D300) is also what works out the ALTITUDE Photo Mode shows (the
      camera's +0x28C: its height over the ground, at most its maximum, +0x290), so skipped it leaves the number
      stuck: it's still run, from the end of the update (game+0x39CF62), with its own clamp of the camera skipped
      (its jbe at game+0x39D4F4 always taken) and the height stored as it is (game+0x39D5C0 stores xmm4, the height,
      not the clamped xmm1).
    - Hide the driver: RB flips it: the car's driver drawing checks the photo flag (cmp byte [r15+0x538], 0 at
      game+0x13C2B25) and the je after it (game+0x13C2B2D) becomes a jmp. RB is read from the current player's pad in
      Photo Mode's update (game+0xDE75FD); the driver's shown again whenever Photo Mode starts or ends (PhotoModeScene's
      vtable slots game+0x2E5DB58 and game+0x2E5DBC8). Unlike the Mod Platform version there's no "RB Hide driver" on
      Photo Mode's help bar: that needs a copy of A_PhotoMode.xaml.

   FH2FF_ExtraOptions.ini [PhotoMode]: FreeCamera=1, DriverButton=1. */

typedef struct {
    unsigned at, size;
    unsigned char original[8], patched[8];
} Patch;
static const Patch camera_patches[] = {
    {0x39cec8, 6, {0x0f, 0x85, 0x94, 0x00, 0x00, 0x00}, {0xe9, 0x95, 0x00, 0x00, 0x00, 0x90}},                    /* world camera: to its end */
    {0xadad31, 2, {0x75, 0x78}, {0xeb, 0x78}},                                                                    /* UI: no collision */
    {0xadadab, 6, {0xc5, 0xfa, 0x10, 0x54, 0x24, 0x74}, {0xe9, 0x53, 0x00, 0x00, 0x00, 0x90}},                    /* UI: no height clamp */
    {0x39d4f4, 6, {0x0f, 0x86, 0x80, 0x00, 0x00, 0x00}, {0xe9, 0x81, 0x00, 0x00, 0x00, 0x90}},                    /* bounds: no camera clamp */
    {0x39d5c0, 8, {0xc5, 0xfa, 0x11, 0x8f, 0x8c, 0x02, 0x00, 0x00}, {0xc5, 0xfa, 0x11, 0xa7, 0x8c, 0x02, 0x00, 0x00}}, /* the real height */
};
static const Patch driver_patch = {0x13c2b2d, 2, {0x74, 0x2d}, {0xeb, 0x2d}};
static const unsigned char driver_test[] = {0x41, 0x80, 0xbf, 0x38, 0x05, 0x00, 0x00, 0x00}; /* cmp byte [r15+0x538], 0 at game+0x13C2B25 */

enum {
    UPDATE_END = 0x39cf62, BOUNDS = 0x39d300, SCENE_UPDATE = 0xde75fd, DRIVER_TEST = 0x13c2b25, SCENE_START_SLOT = 0x2e5db58,
    SCENE_START = 0xde3cc0, SCENE_END_SLOT = 0x2e5dbc8, SCENE_END = 0xde5dd0, INPUTS = 0x36c6fd8, CURRENT_INPUT = 0xb8a8,
    RB = 0x0200 /* XInput's */
};
static const unsigned char update_end_bytes[] = {0xc5, 0xf8, 0x28, 0xb4, 0x24, 0x80, 0x00, 0x00, 0x00}; /* vmovaps xmm6, [rsp+0x80]: rbx is the camera */
static const unsigned char scene_bytes[] = {0x8b, 0x89, 0x94, 0x11, 0x00, 0x00};                         /* mov ecx, [rcx+0x1194] */

static int hidden;

/* ---- the altitude ---- */
static void on_update_end(Fh2ffContext *context) {
    if (!context->rbx) return;
    ((void (*)(void *))(fh2ff_game + BOUNDS))((void *)(uintptr_t)context->rbx);
}

/* ---- the driver ---- */
static void show_driver(int want_hidden) {
    if (hidden == want_hidden) return;
    hidden = want_hidden;
    fh2ff_write_bytes(driver_patch.at, want_hidden ? driver_patch.patched : driver_patch.original, driver_patch.size);
}

static unsigned pad_buttons(void) {
    unsigned char *all, *input;
    unsigned short buttons;
    if (!memory_read_pointer(fh2ff_game + INPUTS, (void **)&all) || !all || !memory_read_pointer(all + CURRENT_INPUT, (void **)&input) ||
        !input || !memory_read(input + 0x70 + 0x50, &buttons, sizeof(buttons)))
        return 0; /* this frame's XInput wButtons */
    return buttons;
}

static void on_scene_update(Fh2ffContext *context) {
    static int was = 1; /* held as Photo Mode opened: let go first */
    (void)context;
    int down = (pad_buttons() & RB) != 0;
    if (down && !was) show_driver(!hidden);
    was = down;
}

typedef void *(*SceneFn)(void *scene, void *a, void *b, void *c);
static SceneFn scene_start, scene_end;
static void *on_scene_start(void *scene, void *a, void *b, void *c) {
    show_driver(0);
    return scene_start(scene, a, b, c);
}
static void *on_scene_end(void *scene, void *a, void *b, void *c) {
    show_driver(0);
    return scene_end(scene, a, b, c);
}

static int camera_unrestricted(void) {
    for (unsigned i = 0; i < ARRAY_COUNT(camera_patches); ++i)
        if (!fh2ff_code_is(camera_patches[i].at, camera_patches[i].original, camera_patches[i].size)) return 0;
    if (!fh2ff_code_is(UPDATE_END, update_end_bytes, sizeof(update_end_bytes))) return 0;
    for (unsigned i = 0; i < ARRAY_COUNT(camera_patches); ++i)
        if (!fh2ff_patch_bytes(camera_patches[i].at, camera_patches[i].original, camera_patches[i].patched, camera_patches[i].size)) return 0;
    return fh2ff_hook_instruction(UPDATE_END, update_end_bytes, sizeof(update_end_bytes), -1, on_update_end);
}

static int driver_button(void) {
    void *start_slot, *end_slot;
    if (!fh2ff_code_is(DRIVER_TEST, driver_test, sizeof(driver_test)) ||
        !fh2ff_code_is(driver_patch.at, driver_patch.original, driver_patch.size) ||
        !memory_read_pointer(fh2ff_game + SCENE_START_SLOT, &start_slot) || start_slot != fh2ff_game + SCENE_START ||
        !memory_read_pointer(fh2ff_game + SCENE_END_SLOT, &end_slot) || end_slot != fh2ff_game + SCENE_END)
        return 0;
    return fh2ff_hook_instruction(SCENE_UPDATE, scene_bytes, sizeof(scene_bytes), -1, on_scene_update) &&
           fh2ff_hook_pointer(SCENE_START_SLOT, (void *)on_scene_start, (void **)&scene_start) &&
           fh2ff_hook_pointer(SCENE_END_SLOT, (void *)on_scene_end, (void **)&scene_end);
}

static int start(void) {
    int ok = 1;
    if (fh2ff_ini_int(L"PhotoMode", L"FreeCamera", 1)) {
        if (camera_unrestricted()) fh2ff_log("PHOTO MODE: the camera is unrestricted.\r\n");
        else {
            fh2ff_log("PHOTO MODE: the photo camera's code isn't the 27 Jul 2015 exe's; its limits stay.\r\n");
            ok = 0;
        }
    }
    if (fh2ff_ini_int(L"PhotoMode", L"DriverButton", 1)) {
        if (driver_button()) fh2ff_log("PHOTO MODE: RB hides and shows the driver.\r\n");
        else {
            fh2ff_log("PHOTO MODE: the driver drawing isn't the 27 Jul 2015 exe's; RB doesn't hide it.\r\n");
            ok = 0;
        }
    }
    return ok;
}

const Fh2ffFeature fh2ff_photo_mode = {"photo mode", start};
