#pragma once
#include "shared/extra_options.h"

// Each garage entry identifies one owned copy. A model check also guards
// against an ID reused by a different model after a save change.
typedef struct {
    unsigned slot, id, model;
} FavoriteCar;
int favorites_enabled(void);
void favorites_open_ini(const wchar_t *directory, const wchar_t *ini);
int favorites_contains(FavoriteCar car);
int favorites_set(FavoriteCar car, int enabled);
