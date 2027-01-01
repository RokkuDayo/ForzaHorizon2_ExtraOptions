#pragma once
#include "shared/extra_options.h"
extern PatchDefinition garage_favorite_patches[13];
void garage_favorites_enter(void);
void garage_favorites_prepare(unsigned char *base);
size_t garage_star(const char *text, size_t length, char *out, size_t capacity);
