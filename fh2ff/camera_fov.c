#include "fh2ff/internal.h"
#include "fh2ff/settings.h"

/* Camera FOV sliders: the field of view of each driving camera, as Extra Options' (fh2/camera_fov.c) in FH2.

   Each driving camera's FOV getter is its vtable's slot +0x70, float (camera): the chase cameras'
   game+0x1059BD0 (CCamFollow 0x2EC0690, CCamFollowLow 0x2EC0900, CCamFollowHigh 0x2EC0B70) and the cockpit
   ones' game+0x1059BA0 (CCamDriver 0x2EC0410, CCamHood 0x2EC0198, CCamBumperHigh 0x2EB8690); both are FH2's
   0x1034120 / 0x10340F0, instruction for instruction. Each slot is hooked; the game's answer is scaled by the
   setting's degrees over the camera's own base: a chase camera's in degrees at [camera+0x180]+0x1C
   (CameraSettings.ini's), a cockpit camera's in radians at camera+0x1D0. At its default
   (CameraSettings.ini's, the same in both games) a setting leaves the game's answer as it is; the
   split-screen halving inside the getters is kept.

   FH2FF_ExtraOptions.ini [CameraFOV]: Chase=48.5 (Follow and Near), FarChase=58, Driver=48, Hood=66,
   Bumper=48. */

enum { CHASE_FOV = 0x1059bd0, MOUNTED_FOV = 0x1059ba0 };
/* cmp byte [rcx+0x188], 0 / mov rax, [rcx+0x180]; cmp byte [rcx+0x218], 0 / je +0x11 */
static const unsigned char chase_start[] = {0x80, 0xb9, 0x88, 0x01, 0x00, 0x00, 0x00,
                                            0x48, 0x8b, 0x81, 0x80, 0x01, 0x00, 0x00};
static const unsigned char mounted_start[] = {0x80, 0xb9, 0x18, 0x02, 0x00, 0x00, 0x00, 0x74, 0x11};

enum { CHASE, FAR_CHASE, DRIVER, HOOD, BUMPER, SETTINGS };

typedef float (*FovFn)(void *camera);
typedef struct {
    unsigned vtable;
    int setting, chase;
    FovFn original; /* the slot's own (or the next hook's) */
} Camera;
static Camera cameras[] = {
    {0x2ec0690, CHASE, 1, NULL},     /* CCamFollow */
    {0x2ec0900, CHASE, 1, NULL},     /* CCamFollowLow (near) */
    {0x2ec0b70, FAR_CHASE, 1, NULL}, /* CCamFollowHigh (far) */
    {0x2ec0410, DRIVER, 0, NULL},    /* CCamDriver */
    {0x2ec0198, HOOD, 0, NULL},      /* CCamHood */
    {0x2eb8690, BUMPER, 0, NULL},    /* CCamBumperHigh */
};

static float scaled(const Camera *c, void *camera, float result) {
    int half = fh2ff_setting(FH2FF_FOV_CHASE + c->setting); /* as it is now: the HUD page changes it */
    float wanted = half * 0.5f, base;
    if (half == fh2ff_setting_default(FH2FF_FOV_CHASE + c->setting) || !float_is_finite(result))
        return result;
    if (c->chase) {
        void *settings;
        if (!memory_read_pointer((unsigned char *)camera + 0x180, &settings) || !settings ||
            !memory_read((unsigned char *)settings + 0x1c, &base, sizeof(base)))
            return result;
        return float_is_finite(base) && base > 0 ? result * (wanted / base) : result;
    }
    if (!memory_read((unsigned char *)camera + 0x1d0, &base, sizeof(base))) return result;
    return float_is_finite(base) && base > 0 ? result * (wanted * 0.017453292519943295f / base) : result;
}

static float on_fov(void *camera) {
    void *vtable;
    if (memory_read_pointer(camera, &vtable)) {
        unsigned rva = (unsigned)((unsigned char *)vtable - fh2ff_game);
        for (unsigned i = 0; i < ARRAY_COUNT(cameras); ++i)
            if (cameras[i].vtable == rva) return scaled(&cameras[i], camera, cameras[i].original(camera));
    }
    /* not one of ours (a camera sharing the function through another slot): the game's own */
    return ((FovFn)(fh2ff_game + CHASE_FOV))(camera);
}

static int start(void) {
    if (!fh2ff_code_is(CHASE_FOV, chase_start, sizeof(chase_start)) ||
        !fh2ff_code_is(MOUNTED_FOV, mounted_start, sizeof(mounted_start))) {
        fh2ff_log("CAMERA: the cameras' FOV code isn't the 27 Jul 2015 exe's; the game's FOVs stay.\r\n");
        return 0;
    }
    int hooked = 0;
    for (unsigned i = 0; i < ARRAY_COUNT(cameras); ++i) {
        Camera *c = &cameras[i];
        void *slot;
        if (!memory_read_pointer(fh2ff_game + c->vtable + 0x70, &slot) ||
            slot != fh2ff_game + (c->chase ? CHASE_FOV : MOUNTED_FOV)) {
            fh2ff_log_hex("CAMERA: the FOV slot isn't the game's; that camera keeps its FOV: vtable ",
                          c->vtable);
            continue;
        }
        hooked += fh2ff_hook_pointer(c->vtable + 0x70, (void *)on_fov, (void **)&c->original);
    }
    if (hooked) fh2ff_log("CAMERA: custom field of view applied.\r\n");
    return hooked > 0;
}

const Fh2ffFeature fh2ff_camera_fov = {"camera FOV", start};
