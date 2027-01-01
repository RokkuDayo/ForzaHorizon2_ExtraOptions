#ifndef FH2_PHOTO_ENVIRONMENT_H
#define FH2_PHOTO_ENVIRONMENT_H
#include <stddef.h>
#include "shared/localization.h"
typedef struct {
    unsigned root, world, set_weather, blend, refresh, seconds, option, tables, table_id, lookup, hour, pause;
    void (*lights_begin)(void), (*lights_end)(void), (*invalidate)(void *);
    int (*lights_get)(void), (*lights_set)(int);
    const LocalizedText *(*text)(void);
} PhotoEnvironmentApi;
void photo_environment_bind(unsigned char *base, const PhotoEnvironmentApi *api);
const char *photo_driver_title(void);
void photo_environment_prepare(unsigned char *image);
void photo_environment_begin(void *page);
void photo_environment_end(void *page);
void photo_environment_invalidate(void *page);
int photo_environment_get(unsigned setting);
int photo_environment_set(unsigned setting, int value);
unsigned photo_environment_count(unsigned setting);
const wchar_t *photo_environment_label(unsigned setting, unsigned index);
const wchar_t *photo_environment_title(unsigned setting);
#endif
