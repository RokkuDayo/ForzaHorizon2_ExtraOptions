#ifndef EO_FH2FF_H
#define EO_FH2FF_H
#include "shared/extra_options.h"

/* Forza Horizon 2 Presents Fast & Furious: the 27 Jul 2015 forza_durango_release_final.exe. */
#define FH2FF_TITLE_ID 0x5a9771a4u
#define FH2FF_IMAGE_SIZE 0x3a89000u
#define FH2FF_TIMESTAMP 0x55b62fdeu

/* Independent title profile for Fast & Furious. Never initializes FH2 settings, hooks, plugins or save
   compatibility. */
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport)
#endif
int fh2ff_initialize(unsigned title_id, unsigned char *game, const wchar_t *executable,
                     const wchar_t *directory);
#endif
