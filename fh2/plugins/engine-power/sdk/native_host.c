// The Windows functions that the plugin uses, for the library that
// "build.py --native" makes for the computer that runs it. The tests and
// tools/engine_power.py load that library. The game DLL does not use this file.
//
// Environment variables change the behavior, for the tests only:
//   EP_TEST_<Key>       the value of an [EnginePower] INI key
//   EP_TEST_TICKMS      a clock that moves this many ms at each call
//   EP_TEST_FAILALLOC   the number of the allocation that fails, after ep_host_reset
#define _POSIX_C_SOURCE 200809L
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>

uint32_t GetPrivateProfileStringW(const uint16_t *section, const uint16_t *key, const uint16_t *fallback,
                                  uint16_t *value, uint32_t size, const uint16_t *file) {
    char name[64] = "EP_TEST_";
    size_t used = 8;
    uint32_t length = 0;
    (void)section;
    (void)file;
    for (size_t i = 0; key[i] && used < sizeof name - 1; ++i) {
        name[used++] = (char)key[i];
    }
    name[used] = 0;
    const char *text = getenv(name);
    if (size == 0) {
        return 0;
    }
    if (text) {
        for (; text[length] && length + 1 < size; ++length) {
            value[length] = (unsigned char)text[length];
        }
    } else {
        for (; fallback[length] && length + 1 < size; ++length) {
            value[length] = fallback[length];
        }
    }
    value[length] = 0;
    return length;
}

uint64_t GetTickCount64(void) {
    static uint64_t fake;
    const char *tick = getenv("EP_TEST_TICKMS");
    struct timespec now;
    if (tick && *tick) {
        fake += (uint64_t)atoll(tick);
        return fake;
    }
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000u + (uint64_t)now.tv_nsec / 1000000u;
}

static long long allocations; // since ep_host_reset
static long long live;        // not freed yet

void *GetProcessHeap(void) {
    static int heap;
    return &heap;
}

void *HeapAlloc(void *heap, uint32_t flags, size_t size) {
    const char *fail = getenv("EP_TEST_FAILALLOC");
    (void)heap;
    (void)flags;
    ++allocations;
    if (fail && allocations == atoll(fail)) {
        return NULL;
    }
    void *memory = malloc(size ? size : 1);
    live += memory != NULL;
    return memory;
}

int HeapFree(void *heap, uint32_t flags, void *memory) {
    (void)heap;
    (void)flags;
    live -= memory != NULL;
    free(memory);
    return 1;
}

void ep_host_reset(void) { allocations = 0; }

long long ep_host_live_allocations(void) { return live; }
