#pragma once
#include "shared/support.h"
#include "shared/mod_limits.h"

// Grow only while discovering folders, before publishing any pointers.
static inline void *order_reserve(void *old, unsigned *capacity, unsigned needed, unsigned limit,
                                  size_t stride) {
    if (needed > limit) return NULL;
    if (needed <= *capacity) return old;
    unsigned n = *capacity ? *capacity : 8;
    while (n < needed)
        n = n > limit / 2 ? limit : n * 2;
    void *p = old ? HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, old, n * stride)
                  : HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n * stride);
    if (p) *capacity = n;
    return p;
}

// Decode once per refresh. Disabled names must be remembered to avoid
// auto-enabling them, but need no slot in the runtime package arrays.
typedef struct OrderName {
    struct OrderName *next;
    const wchar_t *name;
    int enabled;
} OrderName;
typedef struct {
    OrderName *by_length[MAX_PATH];
    OrderName entries[];
} OrderNames;

static OrderNames *order_index(const char *text, unsigned bytes) {
    unsigned lines = 1;
    for (unsigned i = 0; i < bytes; ++i)
        if (text[i] == '\n' || text[i] == '\r') ++lines;
    size_t size = sizeof(OrderNames) + lines * sizeof(OrderName) + (bytes + 1) * sizeof(wchar_t);
    OrderNames *index = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, size);
    if (!index) return NULL;
    OrderName *entry = index->entries;
    wchar_t *name = (wchar_t *)(entry + lines);
    unsigned at = bytes >= 3 && memory_equal(text, "\xef\xbb\xbf", 3) ? 3 : 0;
    while (at < bytes) {
        unsigned begin = at;
        while (at < bytes && text[at] != '\r' && text[at] != '\n')
            ++at;
        unsigned end = at++;
        while (begin < end && (text[begin] == ' ' || text[begin] == '\t'))
            ++begin;
        int enabled = begin < end && text[begin] != '#';
        if (!enabled && begin < end) ++begin;
        while (begin < end && (text[begin] == ' ' || text[begin] == '\t'))
            ++begin;
        while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t'))
            --end;
        if (begin == end) continue;
        int n =
            MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text + begin, end - begin, name, end - begin);
        if (n <= 0 || n >= MAX_PATH) continue;
        entry->name = name;
        entry->enabled = enabled;
        entry->next = index->by_length[n];
        index->by_length[n] = entry++;
        name += n;
    }
    return index;
}

enum { ORDER_NEW, ORDER_DISABLED, ORDER_ENABLED };
static int order_status(const OrderNames *index, const wchar_t *name) {
    int length = lstrlenW(name), result = ORDER_NEW;
    if (length >= MAX_PATH) return result;
    for (OrderName *e = index->by_length[length]; e; e = e->next) {
        if (CompareStringOrdinal(e->name, length, name, length, TRUE) != CSTR_EQUAL) continue;
        if (e->enabled) return ORDER_ENABLED;
        result = ORDER_DISABLED;
    }
    return result;
}
