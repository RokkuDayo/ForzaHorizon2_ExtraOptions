#include "fh2ff/internal.h"
#include "fh2/photo_environment.h"
#include "fh2/photo_audio.h"

/* Photo Mode camera and Effects menu.
    - Unrestricted camera: the world photo camera's update (CCamPhotoMode, game+0x39CE30) skips its collision
   and bounds (the jne at game+0x39CEC8 always taken to its end), and the photo UI's restrictions
   (game+0xADACD0) skip their collision (game+0xADAD31) and height clamp (game+0xADADAB), so the camera goes
   through walls and as high and low as you like. The bounds pass (game+0x39D300) is also what works out the
   ALTITUDE Photo Mode shows (the camera's +0x28C: its height over the ground, at most its maximum, +0x290),
   so skipped it leaves the number stuck: it's still run, from the end of the update (game+0x39CF62), with its
   own clamp of the camera skipped (its jbe at game+0x39D4F4 always taken) and the height stored as it is
   (game+0x39D5C0 stores xmm4, the height, not the clamped xmm1).
    - The Effects menu controls driver visibility only during this scene. */

typedef struct {
    unsigned at, size;
    unsigned char original[8], patched[8];
} Patch;
static const Patch camera_patches[] = {
    {0x39cec8,
     6,
     {0x0f, 0x85, 0x94, 0x00, 0x00, 0x00},
     {0xe9, 0x95, 0x00, 0x00, 0x00, 0x90}},    /* world camera: to its end */
    {0xadad31, 2, {0x75, 0x78}, {0xeb, 0x78}}, /* UI: no collision */
    {0xadadab,
     6,
     {0xc5, 0xfa, 0x10, 0x54, 0x24, 0x74},
     {0xe9, 0x53, 0x00, 0x00, 0x00, 0x90}}, /* UI: no height clamp */
    {0x39d4f4,
     6,
     {0x0f, 0x86, 0x80, 0x00, 0x00, 0x00},
     {0xe9, 0x81, 0x00, 0x00, 0x00, 0x90}}, /* bounds: no camera clamp */
    {0x39d5c0,
     8,
     {0xc5, 0xfa, 0x11, 0x8f, 0x8c, 0x02, 0x00, 0x00},
     {0xc5, 0xfa, 0x11, 0xa7, 0x8c, 0x02, 0x00, 0x00}}, /* the real height */
};
static const Patch driver_patch = {0x13c2b2d, 2, {0x74, 0x2d}, {0xeb, 0x2d}};
static const unsigned char driver_test[] = {0x41, 0x80, 0xbf, 0x38, 0x05,
                                            0x00, 0x00, 0x00}; /* cmp byte [r15+0x538], 0 at game+0x13C2B25 */

enum {
    UPDATE_END = 0x39cf62,
    BOUNDS = 0x39d300,
    DRIVER_TEST = 0x13c2b25,
    SCENE_START_SLOT = 0x2e5db58,
    SCENE_START = 0xde3cc0,
    SCENE_END_SLOT = 0x2e5dbc8,
    SCENE_END = 0xde5dd0
};
static const unsigned char update_end_bytes[] = {
    0xc5, 0xf8, 0x28, 0xb4, 0x24, 0x80, 0x00, 0x00, 0x00}; /* vmovaps xmm6, [rsp+0x80]: rbx is the camera */

static int hidden;

/* ---- the altitude ---- */
static void on_update_end(Fh2ffContext *context) {
    if (!context->rbx) return;
    ((void (*)(void *))(fh2ff_game + BOUNDS))((void *)(uintptr_t)context->rbx);
}

/* ---- the driver ---- */
static int ready;
static void *active_scene;
int fh2ff_photo_ready(void) {
    return ready;
}
int fh2ff_photo_hidden(void) {
    return hidden;
}
int fh2ff_photo_hide(int hide) {
    if (!active_scene || (unsigned)hide > 1 || hidden == hide) return 0;
    if (!fh2ff_patch_bytes(driver_patch.at, hidden ? driver_patch.patched : driver_patch.original,
                           hide ? driver_patch.patched : driver_patch.original, driver_patch.size))
        return 0;
    hidden = hide;
    return 1;
}

static unsigned char *light_car;
static unsigned char light_state[2];
static int light_value;
static void begin_lights(void) {
    light_value = 0;
    light_car = fh2ff_player_car();
    if (light_car && !memory_read(light_car + 0x51a1, light_state, 2)) light_car = NULL;
}
static int get_lights(void) {
    return light_value;
}
static int set_lights(int value) {
    if (!light_car || (unsigned)value > 2 || value == light_value || light_car != fh2ff_player_car())
        return 0;
    typedef void (*Setter)(void *, unsigned char);
    ((Setter)(fh2ff_game + 0xf9b280))(light_car, value ? value == 2 : light_state[1]);
    ((Setter)(fh2ff_game + 0xf9b270))(light_car, value ? 1 : light_state[0]);
    light_value = value;
    fh2ff_manual_beams(light_car, light_car[0x51a1] && light_car[0x51a2]);
    void *presentation, *controllers, *first;
    if (memory_read_pointer(light_car + 0x4d38, &presentation) && presentation &&
        memory_read_pointer(light_car + 0x51c0, &controllers) && controllers &&
        memory_read_pointer(controllers, &first) && first)
        ((void (*)(void *, float))(fh2ff_game + 0xf82d40))(light_car, 1.0f);
    return 1;
}
static void end_lights(void) {
    set_lights(0);
    light_car = NULL;
    light_value = 0;
}

// Restart settled sampling as in PhotoModeScene's update at 0xde7871.
static void invalidate(void *page) {
    unsigned state;
    void *manager;
    if (page != active_scene || !memory_read((unsigned char *)page + 0x1194, &state, 4) ||
        (state >= 3 && state <= 6) || !memory_read_pointer(fh2ff_game + 0x3515e60, &manager) || !manager)
        return;
    void *renderer = ((void *(*)(void *))(fh2ff_game + 0x1ad1a30))(manager);
    void *sampling = ((void *(*)(void))(fh2ff_game + 0x11b7af0))();
    if (!renderer || !sampling) return;
    unsigned count = ((unsigned (*)(void *))(fh2ff_game + 0x11b8fb0))(sampling);
    ((void (*)(void *, unsigned, unsigned, unsigned char))(fh2ff_game + 0x353610))(renderer, count, 5, 0);
    ((unsigned char *)page)[0x11c5] = 0;
}
const LocalizedText *fh2ff_photo_text(void);
static const PhotoEnvironmentApi effects = {0x3515e60,  0x225080,   0x19aab60,       0x19ae5c0,  0x19af100,
                                            0x19a3850,  0xdd17f0,   0x36cc1b0,       0x1263930,  0x1263770,
                                            0x19a3e90,  0x19aaec0,  begin_lights,    end_lights, invalidate,
                                            get_lights, set_lights, fh2ff_photo_text};

typedef void *(*SceneFn)(void *scene, void *a, void *b, void *c);
static SceneFn scene_start, scene_end;
static void begin_effects(void *scene) {
    fh2ff_photo_hide(0);
    active_scene = scene;
    photo_environment_begin(scene);
}
static void end_effects(void *scene) {
    if (active_scene != scene) return;
    fh2ff_photo_hide(0);
    photo_environment_end(scene);
    active_scene = NULL;
}
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) int FfTestDriver(void *scene, int hide) {
    if (hide < 0)
        end_effects(scene);
    else {
        if (!active_scene) begin_effects(scene);
        fh2ff_photo_hide(hide);
    }
    return hidden;
}
#endif
static void *on_scene_start(void *scene, void *a, void *b, void *c) {
    begin_effects(scene);
    void *result = scene_start(scene, a, b, c);
    fh2ff_photo_refresh(scene);
    return result;
}
static void *on_scene_end(void *scene, void *a, void *b, void *c) {
    end_effects(scene);
    return scene_end(scene, a, b, c);
}

static int camera_unrestricted(void) {
    for (unsigned i = 0; i < ARRAY_COUNT(camera_patches); ++i)
        if (!fh2ff_code_is(camera_patches[i].at, camera_patches[i].original, camera_patches[i].size))
            return 0;
    if (!fh2ff_code_is(UPDATE_END, update_end_bytes, sizeof(update_end_bytes))) return 0;
    for (unsigned i = 0; i < ARRAY_COUNT(camera_patches); ++i)
        if (!fh2ff_patch_bytes(camera_patches[i].at, camera_patches[i].original, camera_patches[i].patched,
                               camera_patches[i].size))
            return 0;
    return fh2ff_hook_instruction(UPDATE_END, update_end_bytes, sizeof(update_end_bytes), -1, on_update_end);
}

static void on_key_audio(void *page, unsigned key, unsigned flags, unsigned char accepted) {
    if (!suppress_photo_zoom(page, key, accepted))
        ((void (*)(void *, unsigned, unsigned, unsigned char))(fh2ff_game + 0xde8710))(page, key, flags,
                                                                                       accepted);
}
static int install_effects(void) {
    void *start_slot, *end_slot;
    if (!fh2ff_calls(0xdec14e, 0xdfc2e0) || !fh2ff_calls(0xdec16f, 0x1586070) ||
        !fh2ff_code_is(0xdec168, "\x48\x8d\x0d\x31\x9f\x7a\x02", 7) || !fh2ff_calls(0xde7878, 0x1ad1a30) ||
        !fh2ff_calls(0xde7880, 0x11b7af0) || !fh2ff_calls(0xde7888, 0x11b8fb0) ||
        !fh2ff_calls(0xde789a, 0x353610) || !fh2ff_code_is(0xf9b270, "\x88\x91\xa1\x51\x00\x00\xc3", 7) ||
        !fh2ff_code_is(0xf9b280, "\x88\x91\xa2\x51\x00\x00\xc3", 7) ||
        !fh2ff_code_is(DRIVER_TEST, driver_test, sizeof(driver_test)) ||
        !fh2ff_code_is(driver_patch.at, driver_patch.original, driver_patch.size) ||
        !memory_read_pointer(fh2ff_game + SCENE_START_SLOT, &start_slot) ||
        start_slot != fh2ff_game + SCENE_START ||
        !memory_read_pointer(fh2ff_game + SCENE_END_SLOT, &end_slot) || end_slot != fh2ff_game + SCENE_END)
        return 0;
    photo_environment_bind(fh2ff_game, &effects);
    void *audio;
    if (!memory_read_pointer(fh2ff_game + 0x2e5dc40, &audio) || audio != fh2ff_game + 0xde8710 ||
        !fh2ff_hook_pointer(0x2e5dc40, (void *)on_key_audio, NULL))
        fh2ff_log("PHOTO MODE: keeping original key sounds.\r\n");
    return fh2ff_hook_pointer(SCENE_START_SLOT, (void *)on_scene_start, (void **)&scene_start) &&
           fh2ff_hook_pointer(SCENE_END_SLOT, (void *)on_scene_end, (void **)&scene_end);
}

static int start(void) {
    int ok = 1;
    if (fh2ff_ini_int(L"PhotoMode", L"FreeCamera", 1)) {
        if (camera_unrestricted())
            fh2ff_log("PHOTO MODE: unrestricted camera.\r\n");
        else {
            fh2ff_log(
                "PHOTO MODE: the photo camera's code isn't the 27 Jul 2015 exe's; its limits stay.\r\n");
            ok = 0;
        }
    }
    ready = install_effects();
    if (!ready) fh2ff_log("PHOTO MODE: Effects hooks unavailable.\r\n");
    return ok && ready;
}

const Fh2ffFeature fh2ff_photo_mode = {"photo mode", start};
