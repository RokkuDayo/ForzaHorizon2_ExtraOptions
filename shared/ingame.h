#pragma once
#include "shared/extra_options.h"

// Room for the full 65,536-copy garage plus ordinary INI sections.
#define INGAME_LIMIT (4u * 1024 * 1024)
typedef struct {
    char *data;
    unsigned used, capacity;
} IniOutput;
// Return 1 for a managed key, 0 to preserve it, -1 for invalid input.
// During writes value is NULL and the visitor only identifies managed keys.
typedef int (*IniVisit)(const char *name, const char *value, void *context);
typedef int (*IniEmit)(IniOutput *out, void *context);
int ingame_section(const wchar_t *path, IniVisit visit, IniEmit emit, void *context);
// Also reads the original FH2 favorites embedded in [In-game].
int ingame_only(const wchar_t *path, IniVisit visit, IniEmit emit, void *context);
int favorites_section(const wchar_t *path, IniVisit visit, IniEmit emit, void *context, int *legacy);
int order_menu_rows(char *data, unsigned size);
int ini_string(IniOutput *out, const char *s);
int ini_uint(IniOutput *out, unsigned value);
int ini_number(const char **s, unsigned *value);
void recycle_import(const wchar_t *path, const void *header, unsigned header_size, const void *data,
                    unsigned bytes);
