#include "fh2ff/internal.h"
#include "fh2ff/settings.h"

/* Three of Extra Options' presentation switches (fh2/presentation_controls.c), each On by default (the game's
   way):

    - Skill counter shake: HUDSkillControl's TopBounds transform reads its noise (angle, x, y) and scale
   through getters that box the float with game+0x402860 (FH2's 0x3F5990). The five calls to it are hooked;
   Off boxes 0 for the noise (game+0xB0934A, 0xB093FA, 0xB094AA: fields +0x144, +0x13C, +0x140) and 1 for the
   scale (game+0xB0997A, 0xB09A2A: +0x148, +0x14C), so the counter stays still. The score and its noise go on
   as usual.
    - Speed zone vignette: SpeedZoneActivationComponent sets its post effect's weight with
   game+0x11D8D90(manager, name, weight) (FH2's 0x11B35B0); its fade update's call (game+0x6FC114) and its
   activation's (game+0x6FB5D7) are hooked, and Off gives weight 0. The zone's timers are the game's.
    - Vignette: ConstantBuffer<ImageProcPostProcessConstBuffer>'s upload (its vtable 0x2EC76F8's slot +8,
   game+0x13D07E0) is hooked; Off zeroes the vignette's upper and lower alpha (the parameters' +0xAC and
   +0xDC) for the upload and puts them back after, so only the GPU sees no vignette.

   All of them are hooked; each one's switch is read as it runs (the HUD page changes them).
   FH2FF_ExtraOptions.ini [Presentation]: SkillShake=1, SpeedZoneVignette=1, Vignette=1. */

enum { BOX_FLOAT = 0x402860, SET_WEIGHT = 0x11d8d90, UPLOAD_SLOT = 0x2ec7700, UPLOAD = 0x13d07e0 };
static const unsigned shake_sites[] = {0xb0934a, 0xb093fa, 0xb094aa, 0xb0997a,
                                       0xb09a2a};          /* noise x3, scale x2 */
static const unsigned zone_sites[] = {0x6fc114, 0x6fb5d7}; /* the fade update's, the activation's */

typedef void **(*BoxFn)(void **out, const float *value);
typedef void (*WeightFn)(void *manager, const void *name, float weight);
typedef void (*UploadFn)(void *buffer, void *graphics, void *parameters);
static BoxFn box[5];
static WeightFn weight[2];
static UploadFn upload;

/* Off: the noise is boxed as 0, the scale as 1. */
#define BOX_DETOUR(i)                                                                                        \
    static void **on_box##i(void **out, const float *value) {                                                \
        static const float still = (i) < 3 ? 0.0f : 1.0f;                                                    \
        return box[i](out, fh2ff_setting(FH2FF_SKILL_SHAKE) ? value : &still);                               \
    }
BOX_DETOUR(0)
BOX_DETOUR(1)
BOX_DETOUR(2) BOX_DETOUR(3) BOX_DETOUR(4) static void *const box_detours[5] = {
    (void *)on_box0, (void *)on_box1, (void *)on_box2, (void *)on_box3, (void *)on_box4};

#define WEIGHT_DETOUR(i)                                                                                     \
    static void on_weight##i(void *manager, const void *name, float value) {                                 \
        weight[i](manager, name, fh2ff_setting(FH2FF_SPEED_ZONE_VIGNETTE) ? value : 0.0f);                   \
    }
WEIGHT_DETOUR(0)
WEIGHT_DETOUR(1) static void *const weight_detours[2] = {(void *)on_weight0, (void *)on_weight1};

static void on_upload(void *buffer, void *graphics, void *parameters) {
    if (!parameters || fh2ff_setting(FH2FF_VIGNETTE)) return upload(buffer, graphics, parameters);
    float *upper = (float *)((unsigned char *)parameters + 0xac),
          *lower = (float *)((unsigned char *)parameters + 0xdc);
    float u, l;
    if (!memory_read(upper, &u, sizeof(u)) || !memory_read(lower, &l, sizeof(l)))
        return upload(buffer, graphics, parameters);
    *upper = *lower = 0.0f;
    upload(buffer, graphics, parameters);
    *upper = u, *lower = l;
}

static int start(void) {
    /* All three hooked whatever the settings: each passes the game's own value while its switch is On. */
    int hooked = 0, wanted = 3;
    {
        for (int i = 0; i < 5; ++i) {
            if (!fh2ff_calls(shake_sites[i], BOX_FLOAT)) {
                fh2ff_log_hex("PRESENTATION: the call isn't the game's; the counter shakes as usual: game+",
                              shake_sites[i]);
                break;
            }
            hooked += fh2ff_hook_call(shake_sites[i], box_detours[i], (void **)&box[i]);
        }
    }
    {
        for (int i = 0; i < 2; ++i) {
            if (!fh2ff_calls(zone_sites[i], SET_WEIGHT)) {
                fh2ff_log_hex("PRESENTATION: the call isn't the game's; the zone's vignette stays: game+",
                              zone_sites[i]);
                break;
            }
            hooked += fh2ff_hook_call(zone_sites[i], weight_detours[i], (void **)&weight[i]);
        }
    }
    {
        void *slot;
        if (!memory_read_pointer(fh2ff_game + UPLOAD_SLOT, &slot) || slot != fh2ff_game + UPLOAD)
            fh2ff_log("PRESENTATION: the post effect's upload isn't the game's; the vignette stays.\r\n");
        else
            hooked += fh2ff_hook_pointer(UPLOAD_SLOT, (void *)on_upload, (void **)&upload);
    }
    if (hooked) fh2ff_log_int("PRESENTATION: hooks=", hooked);
    return !wanted || hooked > 0;
}

const Fh2ffFeature fh2ff_presentation = {"presentation", start};
