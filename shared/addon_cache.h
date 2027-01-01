#pragma once
#include "shared/addons.h"
#include "shared/sha256.h"
#include "shared/addon_database.h"
// Cache hits always return a private in-memory connection, never a writable
// persistent game database. Keys include the actual incoming SQLite snapshot.
void addon_cache_hash_json(Sha256Context *hash, const JsonValue *value);
int addon_cache_base(void *source, const char *disk_digest, const wchar_t *directory, unsigned settings,
                     Sha256Context *out);
int addon_cache_key(void *source, const char *disk_digest, const wchar_t *directory, unsigned settings,
                    unsigned char key[32]);
void *addon_cache_load(const wchar_t *directory, const unsigned char key[32], unsigned count,
                       unsigned char active[MAX_ADDONS], unsigned char excluded[MAX_ADDONS]);
void addon_cache_store(const wchar_t *directory, const unsigned char key[32], void *merged, unsigned count,
                       const unsigned char active[MAX_ADDONS], const unsigned char excluded[MAX_ADDONS]);
