#include "fh2ff/internal.h"
#include "fh2ff/settings.h"

/* The minimap follows the camera: it turns as the camera does, looking round with the right stick or looking back, as
   Extra Options' "minimap follows the orbit camera" (fh2/minimap.c) does in FH2.

   The minimap's tracking update (MapViewControllerTrackingMiniMap, game+0xBDE9F0; FH2's 0xBAAEC0, the same code) calls
   game+0xBE0370(controller, position, direction, speed, zoom) at game+0xBDEB26 to work out the map's matrices, with
   the car's heading as the direction. That call is hooked and given the camera's heading instead: the look direction
   of the camera shown, from the camera director's cached view matrix (director +0x260, its third column; the director
   is the primary view's +0xC0, from the player manager [game+0x3515E60] +0x48, +0x98, +0x2D0). Only when the map
   turns at all (game+0xBE2DA0, the controller's rotation setting: a north-up map stays north up), and with the car's
   own heading whenever the camera can't be read or looks straight up or down. The map's position, speed and zoom, and
   the icons on it, are the game's.

   FH2FF_ExtraOptions.ini [MinimapCamera]: On=1. */

enum {
    MAP_CALL = 0xbdeb26,
    MAP_MATRICES = 0xbe0370,
    MAP_ROTATES = 0xbe2da0,
    PLAYER_MANAGER = 0x3515e60,
    VIEW_A = 0x2ca5c48,
    VIEW_B = 0x2eb6b70,
    DIRECTOR = 0x2cac2e8
};
static const unsigned char matrices_start[] = {0x48, 0x8b, 0xc4, 0x55, 0x53, 0x56};
static const unsigned char rotates_start[] = {0x40, 0x53, 0x48, 0x83, 0xec, 0x20};

typedef void (*MatricesFn)(void *controller, const float *position, const float *direction, float speed,
                           float zoom);
typedef unsigned char (*RotatesFn)(void *controller);
static MatricesFn matrices;

static int pointer_at(const void *base, unsigned offset, void **value) {
    return memory_read_pointer((const unsigned char *)base + offset, value);
}

/* The camera's heading on the ground (x, 0, z, 0), or 0. Every read is guarded: the game's objects come and go. */
static int camera_heading(float out[4]) {
    void *manager, *sim, *views, *list, *view, *table, *director, *vtable;
    if (!pointer_at(fh2ff_game, PLAYER_MANAGER, &manager) || !manager || !pointer_at(manager, 0x48, &sim) ||
        !sim || !pointer_at(sim, 0x98, &views) || !views || !pointer_at(views, 0x2d0, &list) || !list ||
        !memory_read_pointer(list, &view) || !view || !memory_read_pointer(view, &vtable) ||
        (vtable != fh2ff_game + VIEW_A && vtable != fh2ff_game + VIEW_B) ||
        !pointer_at(view, 0xc0, &director) || !director || !memory_read_pointer(director, &table) ||
        table != fh2ff_game + DIRECTOR)
        return 0;
    float m[16];
    if (!memory_read((unsigned char *)director + 0x260, m, sizeof(m))) return 0;
    float x = m[2], y = m[6], z = m[10]; /* the view matrix's third column is where it looks */
    if (!float_is_finite(x) || !float_is_finite(y) || !float_is_finite(z)) return 0;
    float ground = x * x + z * z, length = ground + y * y;
    if (!(ground > 0.000001f && length > 0.5f && length < 1.5f)) return 0;
    out[0] = x, out[1] = 0, out[2] = z, out[3] = 0;
    return 1;
}

static void on_matrices(void *controller, const float *position, const float *direction, float speed,
                        float zoom) {
    __attribute__((aligned(16))) float heading[4];
    if (fh2ff_setting(FH2FF_MINIMAP) && ((RotatesFn)(fh2ff_game + MAP_ROTATES))(controller) &&
        camera_heading(heading))
        direction = heading;
    matrices(controller, position, direction, speed, zoom);
}

static int start(void) {
    if (!fh2ff_calls(MAP_CALL, MAP_MATRICES) ||
        !fh2ff_code_is(MAP_MATRICES, matrices_start, sizeof(matrices_start)) ||
        !fh2ff_code_is(MAP_ROTATES, rotates_start, sizeof(rotates_start)) ||
        !fh2ff_hook_call(MAP_CALL, (void *)on_matrices, (void **)&matrices)) {
        fh2ff_log(
            "MINIMAP: the game's minimap code isn't the 27 Jul 2015 exe's; the minimap follows the car as usual.\r\n");
        return 0;
    }
    fh2ff_log("MINIMAP: camera heading enabled.\r\n");
    return 1;
}

const Fh2ffFeature fh2ff_minimap_camera = {"minimap camera", start};
