#pragma once
#include "shared/extra_options.h"

typedef struct {
    unsigned char original[18], code[18];
    unsigned size;
} GarageCall;

void garage_thunk(unsigned char *code, unsigned slot);
int garage_call(GarageCall *call, unsigned slot, unsigned output, intptr_t distance);
