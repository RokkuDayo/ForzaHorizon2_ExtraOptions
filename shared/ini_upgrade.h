#pragma once
#include "shared/extra_options.h"
enum { INI_FH2, INI_FM5, INI_FH3, INI_FM6, INI_FH2FF };
void ini_upgrade(const wchar_t *path, unsigned game, void (*log)(const char *));
