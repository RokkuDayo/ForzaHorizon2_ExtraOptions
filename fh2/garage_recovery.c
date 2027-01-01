#include "fh2/garage_recovery.h"
#include "shared/garage_recovery.h"
#include "shared/support.h"

PatchDefinition garage_recovery_patches[3];

void garage_recovery_prepare(void) {
    static const unsigned sites[] = {0x32aff2, 0x32aa9e, 0x32ab36};
    static const char *names[] = {"garage_recovery_thunk", "garage_current_check", "garage_replacement"};
    static GarageCall calls[3];
    static const unsigned char *accepted[3][2];
    calls[0].size = 12;
    for (unsigned i = 0; i < 12; ++i) calls[0].original[i] = 0xcc;
    garage_thunk(calls[0].code, 0x40);
    for (unsigned i = 0; i < 3; ++i) {
        GarageCall *call = &calls[i];
        if (i) garage_call(call, 0x40, i == 1 ? 0xf0 : 0xf8, sites[0] - sites[i]);
        accepted[i][0] = call->original;
        accepted[i][1] = call->code;
        garage_recovery_patches[i] = (PatchDefinition){
            sites[i], 0, call->size, GROUP_ADDONS, names[i], call->original, call->code, call->code, accepted[i], 2};
    }
}
