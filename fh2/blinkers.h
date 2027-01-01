#ifndef FH2_BLINKERS_H
#define FH2_BLINKERS_H
#include "shared/extra_options.h"

#include "fh2/bindings.h"
typedef struct {
    int (*buttons)(void **, unsigned short *);
    int (*down)(GameAction, unsigned);
    int (*drive)(void *);
    int (*setting)(unsigned);
    void *(*car)(void);
    void (*release)(void *);
    unsigned radio, photo, ready;
} BlinkerApi;
void blinkers_configure(const BlinkerApi *api, void **radio, void **photo, void **ready);
void blinkers_bind(unsigned char *image, uint64_t (*clock)(void));
void blinkers_tick(void *car, int focused, uint64_t now);
void blinkers_reset(void);
void blinkers_cancel_input(void);
#endif
