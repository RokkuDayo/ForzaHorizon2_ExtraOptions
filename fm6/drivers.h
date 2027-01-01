#pragma once
// FM6 passes a byte from Main/DriverModelId into its driver model query.
typedef struct {
    char media[128], button[16];
    int portrait, enabled;
} Fm6Driver;
extern Fm6Driver fm6_drivers[256];
extern unsigned fm6_driver_count;
LONG fm6_profile_language(void);
const char *fm6_driver_label(unsigned id);
