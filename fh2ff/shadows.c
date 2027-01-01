#include "fh2ff/internal.h"
#include "fh2ff/settings.h"

#define image fh2ff_game
static void *volatile player;
static int ready;
typedef struct {
    unsigned count, index[4];
} Projectors;
static void *shadow_system, *shadow_generator;
static void *renderer(void *car) {
    void *proxy = NULL, *actual = NULL, *vtable = NULL;
    if (car && memory_read_pointer((unsigned char *)car + 0x4d38, &proxy) &&
        memory_read_pointer((unsigned char *)proxy + 8, &actual) && memory_read_pointer(actual, &vtable) &&
        (vtable == image + 0x2f097a0 || vtable == image + 0x2f0aec0)) {
        return actual;
    }
    return NULL;
}
static void *volatile manual;
void fh2ff_manual_beams(void *car, int on) {
    InterlockedExchangePointer(&manual, on ? renderer(car) : NULL);
}
void fh2ff_shadow_car(void *car) {
    InterlockedExchangePointer(&player, fh2ff_setting(FH2FF_NIGHT) ? renderer(car) : NULL);
}

static unsigned char *record(unsigned char *owner, unsigned offset, unsigned index, size_t stride,
                             unsigned limit) {
    uintptr_t begin = 0, end = 0;
    if (!owner || !memory_read(owner + offset, &begin, 8) || !memory_read(owner + offset + 8, &end, 8) ||
        !begin || end < begin || (end - begin) % stride || (end - begin) / stride > limit ||
        index >= (end - begin) / stride)
        return NULL;
    return (unsigned char *)(begin + index * stride);
}

typedef struct {
    unsigned char *at;
    float original[2];
} Threshold;
static Threshold saved[32], previous[32];
static unsigned count, previous_count;
static void *previous_system;
static void collect(void *system, Projectors *beams, int glow) {
    unsigned char *car = InterlockedCompareExchangePointer(beams ? &player : &manual, NULL, NULL);
    void *vtable = NULL;
    unsigned char *context = NULL, *manager = NULL, *backing = NULL, *asset = NULL;
    uintptr_t begin = 0, end = 0;
    if (!car || !memory_read_pointer(car, &vtable) ||
        (vtable != image + 0x2f097a0 && vtable != image + 0x2f0aec0) ||
        !memory_read_pointer(car + 0x10, (void **)&context) ||
        !memory_read_pointer(context + 0x380, (void **)&manager) ||
        !memory_read_pointer(manager + (glow ? 0x18 : 8), (void **)&backing) || backing != system ||
        !memory_read_pointer(car + 0x1278, (void **)&asset) || !memory_read(asset + 0x4be0, &begin, 8) ||
        !memory_read(asset + 0x4be8, &end, 8) || !begin || end < begin || (end - begin) % 8 ||
        (end - begin) / 8 > 512)
        return;
    for (uintptr_t at = begin; at < end; at += 8) {
        unsigned char *instance = NULL, data[0x54];
        if (!memory_read_pointer((void *)at, (void **)&instance) ||
            !memory_read(instance, data, sizeof(data)))
            continue;
        unsigned amount = *(unsigned short *)(data + 4);
        if (amount != 13 && amount != 17) continue;
        unsigned char *mapping = record(manager, 0x28, *(unsigned *)(data + 0x50), 24, 100000);
        unsigned index = ~0u;
        if (!mapping || !memory_read(mapping + (glow ? 4 : 0), &index, 4)) continue;
        unsigned char *light = record(backing, glow ? 0x678 : 0, index, 64, 100000);
        unsigned preset = ~0u;
        if (!light || !memory_read(light + (glow ? 0xc : 0x30), &preset, 4)) continue;
        if (glow) preset &= 0xffff;
        unsigned char *definition = record(backing, glow ? 0x6b0 : 0x38, preset, glow ? 0x120 : 0xc0, 100000);
        if (!beams) {
            if (!definition) continue;
            unsigned char *at_value = definition + (glow ? 0x44 : 0x9c);
            unsigned i = 0;
            while (i < count && saved[i].at != at_value)
                ++i;
            if (i < count || !memory_is_writable(at_value, 8)) continue;
            saved[count].at = at_value;
            memory_copy(saved[count].original, at_value, 8);
            if (++count == ARRAY_COUNT(saved)) break;
            continue;
        }
        float intensity, range, cone;
        if (!definition || !memory_read(light + 0x10, &intensity, 4) || !(intensity > 0) ||
            !memory_read(definition + 0x60, &range, 4) || !(range > 0 && range < 10000) ||
            !memory_read(definition + 0x6c, &cone, 4) || !(cone > 0 && cone < 180))
            continue;
        // Native submission dereferences the preset after checking both pool links.
        unsigned char *pool = record(backing, 0x38, 0, 0xc0, 100000);
        uintptr_t links[2], end;
        if (!pool || !memory_read(definition, links, 16) || !memory_read(backing + 0x40, &end, 8) ||
            links[0] < (uintptr_t)pool || links[1] < (uintptr_t)pool || links[0] > end - 0xc0 ||
            links[1] > end - 0xc0)
            continue;
        unsigned slot = 0;
        while (slot < beams->count && beams->index[slot] != index)
            ++slot;
        if (slot == beams->count) beams->index[beams->count++] = index;
        if (beams->count == 4) break;
    }
}

// Match the depth views queued by our player submission. The generator retains
// the views, so keep only their identities and never modify persistent flags.
static void *player_depth[4];
static void *player_generator;

static void remember_depths(unsigned char *system, void *generator, unsigned count) {
    player_generator = generator;
    for (unsigned i = 0; i < 4; ++i)
        player_depth[i] = i < count ? *(void **)(system + 0x388 + i * 16) : NULL;
}

static unsigned caster_mask(unsigned char *generator, unsigned view, unsigned mask) {
    if (generator != player_generator || view < 13 || view > 16) return mask;
    void *depth = *(void **)(generator + 0x1f28 + (view - 13) * 0xd0);
    for (unsigned i = 0; depth && i < 4; ++i) {
        if (depth == player_depth[i]) {
            player_depth[i] = NULL;
            // Match the scene passes requested by the scene renderer while retaining cars.
            return mask | 0xau;
        }
    }
    return mask;
}

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) unsigned FfTestCaster(unsigned char *generator, void *depth, unsigned view) {
    player_generator = generator;
    player_depth[0] = depth;
    unsigned mask = caster_mask(generator, view, 1);
    player_generator = NULL;
    player_depth[0] = NULL;
    return mask;
}
#endif

// The player upload runs after track visibility. Publish only the camera
// values copied by the visibility job, never depth handles or render objects.
typedef struct {
    float matrix[16], fov, aspect, near_z, far_z;
} SpotCamera;
_Static_assert(sizeof(SpotCamera) == 0x50, "spot camera stride");
static SRWLOCK camera_lock = SRWLOCK_INIT;
static SpotCamera cameras[4];
static unsigned camera_count;

static void publish_views(unsigned char *gen, unsigned count) {
    SpotCamera next[4];
    unsigned n = 0;
    for (; n < count && n < 4; ++n) {
        unsigned char *slot = gen + 0x1e70 + n * 0xd0;
        if (!slot[0xb0] || !player_depth[n] || *(void **)(slot + 0xb8) != player_depth[n]) break;
        unsigned w = *(unsigned *)(slot + 0xc0), h = *(unsigned *)(slot + 0xc4);
        if (!w || !h) break;
        memory_copy(next[n].matrix, slot + 0x70, 64);
        next[n].fov = *(float *)(slot + 0x20);
        next[n].aspect = (float)w / (float)h;
        next[n].near_z = *(float *)(slot + 0x24);
        next[n].far_z = *(float *)(slot + 0x28);
    }
    AcquireSRWLockExclusive(&camera_lock);
    camera_count = n;
    if (n) memory_copy(cameras, next, n * sizeof(*next));
    ReleaseSRWLockExclusive(&camera_lock);
}

static void fill_views(unsigned char *job) {
    unsigned *count = (unsigned *)(job + 0x3580);
    if (*count) return; // Native views own the slots whenever present.
    AcquireSRWLockShared(&camera_lock);
    if (camera_count) {
        memory_copy(job + 0x3440, cameras, camera_count * sizeof(*cameras));
        *count = camera_count;
    }
    ReleaseSRWLockShared(&camera_lock);
}
static void prepare_views(unsigned char *job) {
    if (fh2ff_setting(FH2FF_NIGHT)) fill_views(job);
    ((void (*)(void *))(image + 0x137e100))(job);
}
typedef void (*DrawDepth)(void *, void *, void *, void *, unsigned, unsigned, unsigned, void *, void *, float,
                          void *);
static void draw_spotlight(void *generator, void *context, void *projection, void *view_matrix, unsigned mask,
                           unsigned view, unsigned mode, void *a, void *b, float distance, void *extra) {
    unsigned requested = caster_mask(generator, view, mask);
    ((DrawDepth)(image + 0x1155810))(generator, context, projection, view_matrix, requested, view, mode, a, b,
                                     distance, extra);
}

// The scene calls configure, select, upload and submit in order on the render thread.
// Keep the native allocation alive between frames, including when the lamps cycle.
static void configure_shadows(unsigned char *system, unsigned char native) {
    player_generator = NULL;
    shadow_system = NULL;
    void *generator = NULL, *vt = NULL;
    unsigned char *owner = InterlockedCompareExchangePointer(&player, NULL, NULL);
    unsigned char *context = NULL, *manager = NULL;
    void *backing = NULL;
    int custom = ready && fh2ff_setting(FH2FF_NIGHT) && !native && !system[0x3e4] && owner &&
                 memory_read_pointer(owner + 0x10, (void **)&context) &&
                 memory_read_pointer(context + 0x380, (void **)&manager) &&
                 memory_read_pointer(manager + 8, &backing) && backing == system &&
                 memory_read_pointer(image + 0x36ca1b0, &generator) && memory_read_pointer(generator, &vt) &&
                 vt == image + 0x2ecaea8 && *(unsigned *)(system + 0x3e0) == 4;
    ((void (*)(void *, unsigned char))(image + 0x1119180))(system, native || custom);
    if (custom && system[0x3d0] && *(void **)(system + 0x1a8)) {
        shadow_system = system;
        shadow_generator = generator;
    }
}

// Replace the distance-ranked list only on frames where vanilla requested no maps.
// Each ID must agree with its depth slice, even for cars with shared light presets.
static unsigned select_player(unsigned char *system, const Projectors *beams) {
    for (unsigned slot = 0; slot < 4; ++slot) {
        unsigned *entry = (unsigned *)(system + 0x380 + 16 * slot);
        unsigned char *old = record(system, 0, *entry, 64, 100000);
        if (old && *(unsigned *)(old + 0x3c) == slot) *(unsigned *)(old + 0x3c) = ~0u;
        *entry = ~0u;
    }
    unsigned count = 0;
    for (unsigned i = 0; i < beams->count; ++i) {
        unsigned char *light = record(system, 0, beams->index[i], 64, 100000);
        if (!light || !*(void **)(system + 0x388 + 16 * count)) continue;
        uintptr_t *links = (uintptr_t *)light;
        uintptr_t start = *(uintptr_t *)system, last = *(uintptr_t *)(system + 8) - 64;
        if (links[0] < start || links[0] > last || links[1] < start || links[1] > last) continue;
        *(unsigned *)(system + 0x380 + 16 * count) = beams->index[i];
        *(unsigned *)(light + 0x3c) = count++;
    }
    return count;
}

// Leave the native upload call available for the Forzavista plugin.
// Scope daylight overrides to the native upload, keeping Forzavista's calls intact.
static void restore_thresholds(void) {
    for (unsigned i = 0; i < count; ++i)
        memory_copy(saved[i].at, saved[i].original, 8);
    count = 0;
}
static void override_thresholds(unsigned char *system, int glow) {
    if (!ready || !system) return;
    collect(system, NULL, glow);
    if (!glow) {
        if ((count || previous_count) && (system != previous_system || count != previous_count ||
                                          !memory_equal(previous, saved, count * sizeof(*saved))))
            system[0x100] = 1;
        previous_system = system;
        previous_count = count;
        if (count) memory_copy(previous, saved, count * sizeof(*saved));
    }
    const float zero[2] = {0, 0};
    for (unsigned i = 0; i < count; ++i)
        memory_copy(saved[i].at, zero, 8);
}
static void after_glows(Fh2ffContext *ctx) {
    (void)ctx;
    restore_thresholds();
}
static unsigned selected;
static void before_upload(Fh2ffContext *ctx) {
    selected = 0;
    unsigned char *system = *(unsigned char **)(ctx->rdi + 0x360);
    override_thresholds(system, 0);
    if (!ready || !system || system != shadow_system || shadow_generator != *(void **)(image + 0x36ca1b0))
        return;
    Projectors beams = {0};
    collect(system, &beams, 0);
    selected = select_player(system, &beams);
}
static void after_upload(Fh2ffContext *ctx) {
    restore_thresholds();
    unsigned char *system = *(unsigned char **)(ctx->rdi + 0x360);
    if (selected && system && system == shadow_system) {
        remember_depths(system, shadow_generator, selected);
        ((void (*)(void *, void *))(image + 0x1110fe0))(system, shadow_generator);
        publish_views(shadow_generator, selected);
        Projectors empty = {0};
        select_player(system, &empty);
    } else
        publish_views(NULL, 0);
    selected = 0;
    shadow_system = NULL;
    override_thresholds(*(unsigned char **)(ctx->rdi + 0x370), 1);
}

static int start(void) {
    void *original;
    // R14 holds the generator and R12B is zero. Check the queued spotlight
    // instead of requiring the debug-light flag, as in FH2.
    if (!fh2ff_calls(0x132f5cb, 0x1119180) || !fh2ff_calls(0x132f601, 0x1110fe0) ||
        !fh2ff_calls(0x1158488, 0x1155810) || !fh2ff_calls(0x13826ea, 0x137e100) ||
        !fh2ff_code_is(0x11582ef, "\x80\xbd\x58\x03\x00\x00\x00", 7))
        return 0;
    ready = fh2ff_hook_instruction(0x132f61e, "\x48\x8b\x5c\x24\x60", 5, -1, after_glows) &&
            fh2ff_hook_instruction(0x132f5dc, "\x48\x8b\x97\xd8\x29\x00\x00", 7, -1, before_upload) &&
            fh2ff_hook_instruction(0x132f606, "\x48\x8b\x8f\x70\x03\x00\x00", 7, -1, after_upload) &&
            fh2ff_hook_call(0x1158488, (void *)draw_spotlight, &original) &&
            fh2ff_hook_call(0x13826ea, (void *)prepare_views, &original) &&
            fh2ff_hook_call(0x132f5cb, (void *)configure_shadows, &original) &&
            fh2ff_patch_bytes(0x11582ef, "\x80\xbd\x58\x03\x00\x00\x00", "\x45\x38\xa6\x20\x1f\x00\x00", 7);
    return ready;
}

const Fh2ffFeature fh2ff_shadows = {"Night Shadows", start};
