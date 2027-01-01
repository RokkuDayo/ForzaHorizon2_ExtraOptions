#pragma once
#include "fm5/patch.h"
unsigned fm5_carbin_prepare(unsigned char *base, Fm5Site *sites, const wchar_t *directory);
void fm5_index_override(void *volume, const wchar_t *parent, unsigned pc);
int fm5_carbin_physical(const wchar_t *path);
void fm5_carbin_owner(void *volume, unsigned addon);
