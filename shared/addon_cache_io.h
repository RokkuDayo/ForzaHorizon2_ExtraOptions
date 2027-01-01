#pragma once
#include "shared/extra_options.h"
void addon_cache_io_bind(unsigned char *image, int fm5);
void *addon_cache_io_open(const wchar_t *path);
