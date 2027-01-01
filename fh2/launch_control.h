#ifndef FH2_LAUNCH_CONTROL_H
#define FH2_LAUNCH_CONTROL_H
#include "shared/extra_options.h"

extern PatchDefinition launch_control_hook_patches[2];
void launch_control_bind(unsigned char *image, const ModOptions *options);
void launch_control_reset(void);
void launch_control_tick(void *car, float dt, int focused);
#endif
