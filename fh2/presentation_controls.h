#ifndef FH2_PRESENTATION_CONTROLS_H
#define FH2_PRESENTATION_CONTROLS_H
#include "shared/extra_options.h"
enum { PRESENTATION_PATCH_COUNT = 44 };
extern PatchDefinition presentation_controls_hook_patches[PRESENTATION_PATCH_COUNT];
void presentation_controls_prepare_hooks(unsigned char *base);
#endif
