#include "fh2ff/fh2ff_internal.h"
#include "fh2ff/fh2ff_settings.h"
#include <xmmintrin.h>

/* Photo Mode samples: how many samples Photo Mode's final picture takes (its smoothness: depth of field, motion,
   edges), as Extra Options' (fh2/photo_sampling.c, docs/PHOTO_SAMPLING_NOTES.md) in FH2.

    - The samples come from a density the sample generator (game+0x11D28B0) reads at game+0x2ECB804: 295 as the game
      ships, 129 samples a picture. A choice picks a target count; the density giving the nearest count is found by
      counting the generator's own grid (a square grid of `density` points, those within 0.75 of the centre), as
      Extra Options does, and written there. The generator reads it as the game starts.
    - While a picture is saved (PhotoModeScene's state, +0x1194, PreSave to the save's wait: 3 to 6), the scene's
      update (game+0xDE75F0) still restarts the sampling now and then (a preview at game+0xDE783B, a settled one at
      game+0xDE789A, both calling game+0x353610), which would save the quick preview instead of the full picture.
      Those two calls are skipped then. The scene's state is read where the update reads it (game+0xDE75FD).

   FH2FF_ExtraOptions.ini [PhotoSamples]: Samples=0 (0 the game's, 1 256, 2 512, 3 1024, 4 2048, 5 4096), Keep=1 (the full
   picture kept while it's saved). */

enum { DENSITY = 0x2ecb804, GAME_DENSITY = 295, SCENE_UPDATE = 0xde75fd, RESTART = 0x353610 };
static const unsigned char scene_bytes[] = {0x8b, 0x89, 0x94, 0x11, 0x00, 0x00}; /* mov ecx, [rcx+0x1194] */
static const unsigned restart_sites[] = {0xde783b, 0xde789a};                      /* preview, settled */
static const unsigned targets[] = {0, 256, 512, 1024, 2048, 4096};

static float square_root(float value) { return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(value))); }

static unsigned grid_count(unsigned density) {
    float step = 2.0f / square_root((float)density);
    unsigned count = 0;
    for (float y = -1.0f; y < 1.0f; y += step)
        for (float x = -1.0f; x < 1.0f; x += step)
            if (square_root(x * x + y * y) < 0.75f) ++count;
    return count;
}

static unsigned density_for(unsigned target) {
    unsigned centre = (unsigned)((float)target * 2.263537f + 0.5f);
    unsigned best = GAME_DENSITY, smallest = ~0u;
    for (unsigned d = centre > 16 ? centre - 16 : 1; d <= centre + 16; ++d) {
        unsigned n = grid_count(d), error = n > target ? n - target : target - n;
        if (error < smallest) best = d, smallest = error;
        if (!error) break;
    }
    return best;
}

/* The scene whose update ran last: the update and the restarts are on the same thread. */
static const unsigned char *volatile scene;

static void on_scene_update(Fh2ffContext *context) { scene = (const unsigned char *)(uintptr_t)context->rcx; }

typedef void (*RestartFn)(void *renderer, unsigned count, unsigned frames, unsigned char flag);
static RestartFn restart[2];

static int saving(void) {
    const unsigned char *current = scene;
    unsigned state;
    if (!current || !memory_read(current + 0x1194, &state, sizeof(state))) return 0;
    return state >= 3 && state <= 6;
}

static void on_restart0(void *renderer, unsigned count, unsigned frames, unsigned char flag) {
    if (saving()) return;
    restart[0](renderer, count, frames, flag);
}
static void on_restart1(void *renderer, unsigned count, unsigned frames, unsigned char flag) {
    if (saving()) return;
    restart[1](renderer, count, frames, flag);
}

static int start(void) {
    int ok = 1;
    int choice = fh2ff_setting(FH2FF_PHOTO_SAMPLES); /* read as the game starts (Video page: restart required) */
    unsigned target = targets[choice], now = 0;
    if (!memory_read(fh2ff_game + DENSITY, &now, sizeof(now))) return 0;
    if (target) {
        if (now != GAME_DENSITY) {
            /* Something set it before the game started (Azimuth's motion blur setting writes it): theirs stays. */
            fh2ff_log_int("SAMPLES: the density was already ", now);
            fh2ff_log("SAMPLES: (set before the game started: Azimuth's motion blur setting?) it stays as it is.\r\n");
        } else {
            unsigned density = density_for(target);
            if (density != now && !fh2ff_patch_bytes(DENSITY, &now, &density, 4)) ok = 0;
            else {
                fh2ff_log_int("SAMPLES: a picture takes ", grid_count(density));
                fh2ff_log_int("SAMPLES: density ", density);
            }
        }
    }
    if (!fh2ff_ini_int(L"PhotoSamples", L"Keep", 1)) return ok;
    if (!fh2ff_code_is(SCENE_UPDATE, scene_bytes, sizeof(scene_bytes)) || !fh2ff_calls(restart_sites[0], RESTART) ||
        !fh2ff_calls(restart_sites[1], RESTART)) {
        fh2ff_log("SAMPLES: Photo Mode's code isn't the 27 Jul 2015 exe's; the saved picture is the game's.\r\n");
        return 0;
    }
    if (!fh2ff_hook_instruction(SCENE_UPDATE, scene_bytes, sizeof(scene_bytes), -1, on_scene_update) ||
        !fh2ff_hook_call(restart_sites[0], (void *)on_restart0, (void **)&restart[0]) ||
        !fh2ff_hook_call(restart_sites[1], (void *)on_restart1, (void **)&restart[1]))
        return 0;
    fh2ff_log("SAMPLES: the full picture is kept while it's saved.\r\n");
    return ok;
}

const Fh2ffFeature fh2ff_photo_samples = {"photo samples", start};
