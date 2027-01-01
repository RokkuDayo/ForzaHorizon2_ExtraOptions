#include "fh2ff/internal.h"

/* Unlocks: Extra Options' privilege patches (patch group PARENTAL), with Fast & Furious's sites. (Its VIP
   patches aren't here: what VIP gives in FH2, wheelspins, rewards and the VIP cars' discounts, isn't in Fast
   & Furious.)

    - Privileges: CGamerProfile's multiplayer (game+0x126FD30) and user content (game+0x126FF70) privilege
   requests answer Allowed (4) straight away, for when Azimuth reports them restricted.

   FH2FF_ExtraOptions.ini [Compatibility]: DisableParentalLocks=0. */

typedef struct {
    unsigned at;
    unsigned char original[10], patched[10];
} Patch;
static const Patch privileges[] = {
    {0x126fd30,
     {0x48, 0x89, 0x4c, 0x24, 0x08, 0x57, 0x48, 0x83, 0xec, 0x30},
     {0xc7, 0x41, 0x44, 0x04, 0x00, 0x00, 0x00, 0xc3, 0x90, 0x90}},
    {0x126ff70,
     {0x48, 0x89, 0x4c, 0x24, 0x08, 0x57, 0x48, 0x83, 0xec, 0x30},
     {0xc7, 0x41, 0x48, 0x04, 0x00, 0x00, 0x00, 0xc3, 0x90, 0x90}},
};

static int start(void) {
    if (!fh2ff_ini_int(L"Compatibility", L"DisableParentalLocks", 0)) return 1;
    for (unsigned i = 0; i < ARRAY_COUNT(privileges); ++i)
        if (!fh2ff_code_is(privileges[i].at, privileges[i].original, sizeof(privileges[i].original))) {
            fh2ff_log(
                "UNLOCKS: the code for the privileges isn't the 27 Jul 2015 exe's; it stays the game's.\r\n");
            return 0;
        }
    for (unsigned i = 0; i < ARRAY_COUNT(privileges); ++i)
        if (!fh2ff_patch_bytes(privileges[i].at, privileges[i].original, privileges[i].patched,
                               sizeof(privileges[i].patched)))
            return 0;
    fh2ff_log("PARENTAL: multiplayer and user-content privileges reported allowed.\r\n");
    return 1;
}

const Fh2ffFeature fh2ff_unlocks = {"unlocks", start};
