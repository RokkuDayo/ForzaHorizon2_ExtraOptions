#ifndef FH2_PLUGINS_H
#define FH2_PLUGINS_H
#include "shared/extra_options.h"
void plugins_configure(unsigned char *game_image, const wchar_t *game_executable, int enabled);
wchar_t *plugins_media_file(unsigned addon, const char *relative, size_t length);
int plugins_scan_media(unsigned addon, int (*scan)(unsigned, const wchar_t *, const wchar_t *, unsigned));
int plugins_configured(void);
void plugins_start(void);
void plugins_audio_tick(unsigned muted);
void plugins_database_ready(void *database);
void plugins_vehicle_update(void *car, float dt);
int plugins_frame_pending(void);
void plugins_vehicle_frame(void *car, float dt, int enabled, unsigned buttons);
#endif
