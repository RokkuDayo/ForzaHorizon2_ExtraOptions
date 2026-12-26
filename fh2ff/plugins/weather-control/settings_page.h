#ifndef TIMELOCK_SETTINGS_PAGE_H
#define TIMELOCK_SETTINGS_PAGE_H
#include <stddef.h>

#include "config.h"

// Registers TimeLockEnabled / TimeLockHour (and, with `weather`, TimeLockWeather and its list) on the game's
// VideoOptions type, for the plugin's own page. Returns 1 when they're registered. `dump_path` is unused (FH2's).
int settings_page_install(unsigned char *image, size_t image_size, LogFn log, const wchar_t *dump_path, int weather);

// The guard checks on their own.
int settings_page_verify(const unsigned char *image, size_t image_size, LogFn log);

void settings_page_test_bind(void *base);
void settings_page_refresh(void *page);

#endif
