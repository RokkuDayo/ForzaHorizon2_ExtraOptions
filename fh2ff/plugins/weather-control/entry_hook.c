#include "entry_hook.h"
#include "../../../shared/weather-control/entry_hook.inl"


// A rel32 call (E8) at game+rva goes to `handler` (through a stub next to the image) instead; returns what it called
// before (the game's function, or another mod's redirect, which then still runs: the handler calls it), or NULL.
void *call_hook_install(unsigned char *image, size_t image_size, uint32_t rva, void *handler) {
    unsigned char *site = image + rva;
    if (rva + 5 > image_size || site[0] != 0xe8) return NULL;
    int32_t rel;
    memcpy(&rel, site + 1, 4);
    void *previous = site + 5 + rel;
    unsigned char *stub = near_executable(image, image_size, 16);
    if (!stub) return NULL;
    write_abs_jump(stub, handler);
    FlushInstructionCache(GetCurrentProcess(), stub, 16);
    int32_t now = (int32_t)((intptr_t)stub - (intptr_t)(site + 5));
    DWORD old;
    if (!VirtualProtect(site + 1, 4, PAGE_EXECUTE_READWRITE, &old)) return NULL;
    int count = -1;
    for (int tries = 0; tries < 20 && count < 0; ++tries) {
        count = suspend_others((uintptr_t)site, (uintptr_t)(site + 5));
        if (count < 0) Sleep(1);
    }
    if (count < 0) {
        VirtualProtect(site + 1, 4, old, &old);
        return NULL;
    }
    memcpy(site + 1, &now, 4);
    FlushInstructionCache(GetCurrentProcess(), site, 5);
    while (count-- > 0) { ResumeThread(suspended[count]); CloseHandle(suspended[count]); }
    VirtualProtect(site + 1, 4, old, &old);
    return previous;
}
