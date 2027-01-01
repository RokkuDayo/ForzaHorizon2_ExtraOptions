#include "fh2/runtime.h"
#ifdef EO_ENABLE_FM6
#include "fm6/fm6.h"
#endif
#include "shared/support.h"

__declspec(dllexport) const char *Fh2TweaksStatus(void) {
    return status_get();
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved) {
    (void)reserved;
#ifdef EO_ENABLE_FM6
    if (reason == DLL_PROCESS_DETACH && reserved) fm6_shutdown();
#endif
    if (reason == DLL_PROCESS_ATTACH) {
        adapter_process_attach(instance);
    }
    return TRUE;
}
