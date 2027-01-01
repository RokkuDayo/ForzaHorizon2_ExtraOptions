#pragma once
#include "shared/extra_options.h"
#define FM6_TITLE_ID 0x64f9397eu
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport)
#endif
int fm6_initialize(unsigned title, unsigned char *game, const wchar_t *exe, const wchar_t *directory);

void fm6_shutdown(void);
