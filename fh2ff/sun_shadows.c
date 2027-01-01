#include "fh2ff/internal.h"
#include "fh2ff/settings.h"

/* Smooth sun shadows: the sun's shadow map renders all its cascades every frame and refreshes their
   directions every frame, so shadows don't step as the car and the sun move, as Extra Options' "real-time
   shadows" (fh2/sun_shadows.c) does in FH2. Three patches in ShadowMapGeneratorAnthem11 (vtable 0x2ECAEA8),
   the same bytes as FH2's:
    - its update (game+0x1157760): the cascades a frame, mov eax,[r14+0x21BC], becomes 4 (all of them), at
   0x1157A12;
    - the cascades' directions (game+0x1179670): always refreshed, jne -> jmp at 0x1179C4A;
    - the focus direction (game+0x117B400): always copied to +0x2400, jae -> nops at 0x117B4A5.
   If something else (Azimuth's shadow_redraw) has already made the same changes, they're left as they are.

   FH2FF_ExtraOptions.ini [SunShadows]: On=0. */

typedef struct {
    unsigned at, size;
    unsigned char original[7], patched[7];
} Patch;
static const Patch patches[] = {
    {0x1157a12, 7, {0x41, 0x8b, 0x86, 0xbc, 0x21, 0x00, 0x00}, {0xb8, 0x04, 0x00, 0x00, 0x00, 0x90, 0x90}},
    {0x1179c4a, 2, {0x75, 0x0c}, {0xeb, 0x0c}},
    {0x117b4a5, 2, {0x73, 0x06}, {0x90, 0x90}},
};

/* Default leaves translation-layer patches untouched. */
static int start(void) {
    if (!fh2ff_setting(FH2FF_SHADOWS)) return 1;
    unsigned patched = 0;
    for (unsigned i = 0; i < ARRAY_COUNT(patches); ++i) {
        if (fh2ff_code_is(patches[i].at, patches[i].patched, patches[i].size))
            ++patched;
        else if (!fh2ff_code_is(patches[i].at, patches[i].original, patches[i].size)) {
            fh2ff_log_hex(
                "SUN SHADOWS: the shadow code isn't the 27 Jul 2015 exe's; shadows stay the game's: game+",
                patches[i].at);
            return 0;
        }
    }
    if (patched == ARRAY_COUNT(patches)) {
        fh2ff_log("SUN SHADOWS: already drawn every frame.\r\n");
        return 1;
    }
    for (unsigned i = 0; i < ARRAY_COUNT(patches); ++i) {
        if (fh2ff_code_is(patches[i].at, patches[i].patched, patches[i].size)) continue;
        if (!fh2ff_patch_bytes(patches[i].at, patches[i].original, patches[i].patched, patches[i].size))
            return 0;
    }
    fh2ff_log("SUN SHADOWS: every cascade every frame.\r\n");
    return 1;
}

const Fh2ffFeature fh2ff_sun_shadows = {"sun shadows", start};
