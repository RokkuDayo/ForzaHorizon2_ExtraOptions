#include "fh2ff/internal.h"
#include "fh2ff/settings.h"

/* Nitrous in free roam: Fast & Furious's own nitrous, which its missions switch on per event
   (MissionEvents.Nitrous), on in free roam too, with its tank refilling over time.

   What's known: the car's physics body (car +0x4C08, CCarDynamics, vtable 0x2EFCED8) holds the nitrous:
   enabled at +0xA0C (its vtable +0x378, NitrousEnabled), firing at +0x15C (+0x388, IsNitrousOn), used so far
   at +0x160 of the tank at +0xA20 (+0x3B0), the buildup at +0x164 of +0xA1C (+0x3A0). The global
   NitrousPrototype component (the "nitrous" entity: TorqueScale 1.6, Duration 20, BuildupTime 0.5) reads its
   state from there each update (game+0x5EE060), and the body already has the tank and buildup the component
   gives it: only "enabled" is off outside a mission that has nitrous. From the car's update (its vtable slot
   game+0x2C9CAB0), for the player's car: it's switched on, and while it isn't firing, after a moment, what's
   been used of the tank (+0x160) goes back down, so the tank refills (the game's own refill is per event, or
   for skills in an event).

   FH2FF_ExtraOptions.ini [In-game]: NitrousOn=0, NitrousRefill=40 (seconds for an empty tank to fill; 0: no
   refill). */

enum { CAR_UPDATE_SLOT = 0x2c9cab0, NITROUS_ENABLED = 0x12fd900 };

typedef uintptr_t (*CarUpdateFn)(void *car, float dt, float frame_dt, unsigned frame);
static CarUpdateFn car_update;
static unsigned char *forced; /* the body whose nitrous we turned on (the game had it off) */
static ULONGLONG fired_at;

static void nitrous_on(void *car, float dt) {
    unsigned char *body = *(unsigned char **)((unsigned char *)car + 0x4c08);
    /* CCarDynamics (0x2EFCED8), or as the game makes it, TRefCountedObjectThreadSafe<CCarDynamics>
       (0x2EFE150): its NitrousEnabled getter (vtable +0x378) is game+0x12FD900 in both */
    if (!body || (*(unsigned char ***)body)[0x378 / 8] != fh2ff_game + NITROUS_ENABLED) return;
    int *enabled = (int *)(body + 0xa0c), *firing = (int *)(body + 0x15c);
    float *tank = (float *)(body + 0xa20), *buildup = (float *)(body + 0xa1c),
          *used = (float *)(body + 0x160);
    if (!fh2ff_setting(FH2FF_NITROUS)) {
        /* switched off on the Difficulty page: the game's own again (off outside events) */
        if (forced == body) *enabled = 0, forced = NULL;
        return;
    }
    if (!*enabled) *enabled = 1, forced = body;
    if (!(*tank > 0)) *tank = 20.0f;
    if (!(*buildup > 0)) *buildup = 0.5f;
    /* the refill: not while it fires, nor for 2 s after */
    ULONGLONG now = GetTickCount64();
    if (*firing) {
        fired_at = now;
        return;
    }
    float refill = (float)fh2ff_setting(FH2FF_NITROUS_REFILL); /* seconds from empty to full, as it is now */
    if (refill <= 0 || !(dt > 0 && dt < 0.25f) || !(*used > 0) || now - fired_at < 2000) return;
    *used -= dt * *tank / refill;
    if (*used < 0) *used = 0;
}

static uintptr_t on_car_update(void *car, float dt, float frame_dt, unsigned frame) {
    __try {
        void *local = fh2ff_player_car();
        if (!local || car == local) {
            fh2ff_player_update(local);
            fh2ff_lights_tick(local);
        }
        if (car && car == local) {
            fh2ff_plugin_update(car, dt);
            nitrous_on(car, dt);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    uintptr_t result = car_update(car, dt, frame_dt, frame);
    fh2ff_lights_maintain(car);
    return result;
}

extern uintptr_t fh2ff_garage_car_update(void *, float, float, unsigned);
static int start(void) {
    void *current;
    if (!memory_read_pointer(fh2ff_game + CAR_UPDATE_SLOT, &current) ||
        (current != fh2ff_game + 0x2af960 && current != (void *)fh2ff_garage_car_update)) {
        fh2ff_log("CAR UPDATE: unexpected handler, skipping nitrous and plugin vehicle callbacks.\r\n");
        return 0;
    }
    if (!fh2ff_hook_pointer(CAR_UPDATE_SLOT, (void *)on_car_update, (void **)&car_update)) return 0;
    fh2ff_log(fh2ff_setting(FH2FF_NITROUS)
                  ? "NITROUS: enabled.\r\n"
                  : "NITROUS: default.\r\n");
    return 1;
}

const Fh2ffFeature fh2ff_nitrous = {"nitrous", start};
