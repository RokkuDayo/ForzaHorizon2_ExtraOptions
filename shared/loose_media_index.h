#pragma once
#include "shared/support.h"

int loose_media_relative(const char *text, size_t length);

typedef struct LooseMediaIndex LooseMediaIndex;

LooseMediaIndex *loose_media_index_create(const wchar_t *folder);
// Mutable folders fall back to disk after a name change. Parent covers absent roots.
LooseMediaIndex *loose_media_index_watch(const wchar_t *folder, const wchar_t *parent);
void loose_media_index_destroy(LooseMediaIndex *index);
// A false result proves the path was absent at mount time.
int loose_media_xml_patch(const LooseMediaIndex *index, const char *path, size_t length);
int loose_media_may_exist(const LooseMediaIndex *index, const char *path, size_t length);
