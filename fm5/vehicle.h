#ifndef EO_FM5_VEHICLE_H
#define EO_FM5_VEHICLE_H
#include "fm5/patch.h"
unsigned fm5_vehicle_prepare(unsigned char *, Fm5Site *, const wchar_t *);
void fm5_vehicle_photo_begin(void *);
void fm5_vehicle_photo_end(void *);
int fm5_vehicle_photo_get(unsigned);
int fm5_vehicle_photo_set(void *, unsigned, int);
int fm5_vehicle_photo_tick(void *);
unsigned fm5_menu_buttons(void);
void *fm5_parts_target(void *page, void **proxy, void **actual);
unsigned fm5_parts_buttons(float *vertical);
int fm5_vehicle_input(unsigned short *, int allow_keyboard);
void fm5_pause_ui(void);
void fm5_cancel_autodrive(void);
int fm5_vehicle_local_car(void *);
#endif
