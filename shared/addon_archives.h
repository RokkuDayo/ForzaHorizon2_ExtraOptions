#pragma once
#include "shared/support.h"

void addon_archives_bind(unsigned char *image);
void addon_archives_reset(void);
int addon_archives_mount(void *filesystem);
void addon_archives_log_lookup(const char *path, size_t length, int found, void *volume);

int addon_archives_prepare_io(void);
int addon_archives_volume_addon(void *volume);

void addon_archives_bind_fm5(unsigned char *image);
// Fast & Furious: zip volume constructor 0x1205C20, operator new 0x3286D0, imports 0x1DF8150/0x1DF81B0.
void addon_archives_bind_fh2ff(unsigned char *image);
