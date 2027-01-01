#include "fh2/headlight_beams.h"
#include "fh2/video_settings.h"
#include "shared/support.h"

// Daylight activation belongs to each light preset, separately from the car's
// emissive amount. HeadlightAmount (13) and HighBeamAmount (17) both respond
// to the native Headlight input. Some cars (e.g. Rabbit GTI) author their
// ordinary projectors on 17. Override only these player-owned presets during
// upload; never change the global night-light factor or force light intensity.
static unsigned char *image;
static void *volatile renderer, *volatile player;
typedef struct {
    unsigned count, index[4];
} Projectors;
static void *shadow_system, *shadow_generator;
typedef struct {
    unsigned char *address;
    float saved[2];
} Override;
typedef struct {
    unsigned char *address;
    float original[2];
} Key;
static Key previous[32];
static unsigned previous_count;
static void *previous_system;
PatchDefinition headlight_beam_patches[11];
static unsigned char originals[11][12], replacements[11][12];
static const unsigned char *accepted[11][2];

void headlight_beams_set_car(void *car, int enabled) {
    void *proxy = NULL, *actual = NULL, *vtable = NULL;
    if (car && memory_read_pointer((unsigned char *)car + 0x4d38, &proxy) &&
        memory_read_pointer((unsigned char *)proxy + 8, &actual) && memory_read_pointer(actual, &vtable) &&
        (vtable == image + 0x2ec1450 || vtable == image + 0x2ec2b70)) {
        InterlockedExchangePointer(&player, actual);
        InterlockedExchangePointer(&renderer, enabled ? actual : NULL);
    } else {
        InterlockedExchangePointer(&player, NULL);
        InterlockedExchangePointer(&renderer, NULL);
    }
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

static unsigned collect(void *system, int glow, Override out[32], Projectors *beams) {
    unsigned char *car = InterlockedCompareExchangePointer(beams ? &player : &renderer, NULL, NULL);
    void *vtable = NULL;
    unsigned char *context = NULL, *manager = NULL, *backing = NULL, *asset = NULL;
    uintptr_t begin = 0, end = 0;
    if (!car || !memory_read_pointer(car, &vtable) ||
        (vtable != image + 0x2ec1450 && vtable != image + 0x2ec2b70) ||
        !memory_read_pointer(car + 0x10, (void **)&context) ||
        !memory_read_pointer(context + 0x380, (void **)&manager) ||
        !memory_read_pointer(manager + (glow ? 0x18 : 8), (void **)&backing) || backing != system ||
        !memory_read_pointer(car + 0x1278, (void **)&asset) || !memory_read(asset + 0x4be0, &begin, 8) ||
        !memory_read(asset + 0x4be8, &end, 8) || !begin || end < begin || (end - begin) % 8 ||
        (end - begin) / 8 > 512)
        return 0;
    unsigned count = 0;
    for (uintptr_t at = begin; at < end && count < 32; at += 8) {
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
        if (beams) {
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
            continue;
        }
        unsigned char *threshold = definition ? definition + (glow ? 0x44 : 0x9c) : NULL;
        if (!threshold || !memory_is_writable(threshold, 8)) continue;
        unsigned i = 0;
        for (; i < count; ++i)
            if (out[i].address == threshold) break;
        if (i < count) continue;
        float values[2];
        if (!memory_read(threshold, values, 8) || !float_is_finite(values[0]) || !float_is_finite(values[1]))
            continue;
        out[count].address = threshold;
        memory_copy(out[count].saved, values, 8);
        ++count;
    }
    return count;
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
            // Match the scene passes requested at 0x1131f16 while retaining cars.
            return mask | 0xau;
        }
    }
    return mask;
}

// The player upload runs after track visibility. Publish only the camera
// values copied by FH2 at 0x1335fc5, never depth handles or render objects.
typedef struct {
    float matrix[16], fov, aspect, near_z, far_z;
} SpotCamera;
_Static_assert(sizeof(SpotCamera) == 0x50, "spot camera stride");
static SRWLOCK camera_lock = SRWLOCK_INIT;
static SpotCamera cameras[4];
static unsigned camera_count;
static void *camera_owner;

// Match FH2's spotlight setup (0x1143b00). Build only the visibility matrix,
// leaving depth allocation, projection and the render queue on the render thread.
typedef float SpotVector __attribute__((vector_size(16)));
typedef SpotVector(__vectorcall *RotateAxis)(SpotVector, SpotVector);
typedef void *(__vectorcall *MakeView)(void *, SpotVector, SpotVector, SpotVector);

static int refresh_camera(SpotCamera *camera, unsigned char *light) {
    float pose[7];
    if (!light || !memory_read(light + 0x14, pose, sizeof(pose))) return 0;
    for (unsigned i = 0; i < 7; ++i)
        if (!float_is_finite(pose[i])) return 0;
    float norm = 0;
    for (unsigned i = 3; i < 7; ++i)
        norm += pose[i] * pose[i];
    if (norm < 0.99f || norm > 1.01f) return 0;

    SpotVector position = {pose[0], pose[1], pose[2], 0};
    SpotVector rotation = {pose[3], pose[4], pose[5], pose[6]};
    RotateAxis rotate = (RotateAxis)(image + 0x1156e30);
    SpotVector up = rotate((SpotVector){0, 1, 0, 0}, rotation);
    SpotVector forward = rotate((SpotVector){0, 0, 1, 0}, rotation);
    SpotVector matrix[4];
    ((MakeView)(image + 0x9a8280))(matrix, position, forward, up);
    memory_copy(camera->matrix, matrix, sizeof(matrix));
    return 1;
}

static void refresh_views(SpotCamera *views, unsigned count, void *owner) {
    unsigned char *context = NULL, *manager = NULL, *system = NULL;
    if (!owner || owner != InterlockedCompareExchangePointer(&player, NULL, NULL) ||
        !memory_read_pointer((unsigned char *)owner + 0x10, (void **)&context) ||
        !memory_read_pointer(context + 0x380, (void **)&manager) ||
        !memory_read_pointer(manager + 8, (void **)&system))
        return;
    Projectors beams = {0};
    collect(system, 0, NULL, &beams);
    if (beams.count != count) return;
    for (unsigned i = 0; i < count; ++i)
        refresh_camera(views + i, record(system, 0, beams.index[i], 64, 100000));
}

static void publish_views(unsigned char *gen, unsigned count) {
    SpotCamera next[4];
    unsigned n = 0;
    for (; n < count && n < 4; ++n) {
        unsigned char *slot = gen + 0x1e70 + n * 0xd0;
        if (!slot[0xb0] || !player_depth[n] || *(void **)(slot + 0xb8) != player_depth[n]) break;
        unsigned w = *(unsigned *)(slot + 0xc0), h = *(unsigned *)(slot + 0xc4);
        if (!w || !h) break;
        memory_copy(next[n].matrix, slot + 0x70, 64);
        // 0x10ea7fb stores radians for the depth projection. Both visibility
        // (0x1254e19) and LOD (0x132cee3) take degrees and convert internally.
        const float radians = *(float *)(slot + 0x20);
        if (!(radians > 0 && radians < 3.14159265f)) break;
        next[n].fov = radians * 57.295779513f;
        next[n].aspect = (float)w / (float)h;
        next[n].near_z = *(float *)(slot + 0x24);
        next[n].far_z = *(float *)(slot + 0x28);
    }
    AcquireSRWLockExclusive(&camera_lock);
    camera_owner = InterlockedCompareExchangePointer(&player, NULL, NULL);
    camera_count = n;
    if (n) memory_copy(cameras, next, n * sizeof(*next));
    ReleaseSRWLockExclusive(&camera_lock);
}

static void fill_views(unsigned char *job) {
    unsigned *count = (unsigned *)(job + 0x3580);
    if (*count) return; // Native views own the slots whenever present.
    SpotCamera views[4];
    AcquireSRWLockShared(&camera_lock);
    unsigned n = camera_count;
    void *owner = camera_owner;
    if (n) memory_copy(views, cameras, n * sizeof(*views));
    ReleaseSRWLockShared(&camera_lock);
    if (!n || owner != InterlockedCompareExchangePointer(&player, NULL, NULL)) return;
    refresh_views(views, n, owner);
    memory_copy(job + 0x3440, views, n * sizeof(*views));
    *count = n;
}
static void prepare_views(unsigned char *job) {
    if (video_setting_get(HEADLIGHT_SHADOWS)) fill_views(job);
    ((void (*)(void *))(image + 0x1357160))(job);
}
typedef void (*DrawDepth)(void *, void *, void *, void *, unsigned, unsigned, unsigned, void *, void *, float,
                          void *);
static void draw_spotlight(void *generator, void *context, void *projection, void *view_matrix, unsigned mask,
                           unsigned view, unsigned mode, void *a, void *b, float distance, void *extra) {
    unsigned requested = caster_mask(generator, view, mask);
    ((DrawDepth)(image + 0x112fa00))(generator, context, projection, view_matrix, requested, view, mode, a, b,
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
    int custom = video_setting_get(HEADLIGHT_SHADOWS) && !native && !system[0x3e4] && owner &&
                 memory_read_pointer(owner + 0x10, (void **)&context) &&
                 memory_read_pointer(context + 0x380, (void **)&manager) &&
                 memory_read_pointer(manager + 8, &backing) && backing == system &&
                 memory_read_pointer(image + 0x36609a0, &generator) && memory_read_pointer(generator, &vt) &&
                 vt == image + 0x2e82b88 && *(unsigned *)(system + 0x3e0) == 4;
    ((void (*)(void *, unsigned char))(image + 0x10f27d0))(system, native || custom);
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

static void upload(void *system, void *graphics, int glow) {
    Override overrides[32];
    unsigned count = collect(system, glow, overrides, NULL);
    unsigned shadows = 0;
    if (!glow && system == shadow_system && shadow_generator == *(void **)(image + 0x36609a0)) {
        Projectors beams = {0};
        collect(system, 0, NULL, &beams);
        shadows = select_player(system, &beams);
        shadow_system = NULL;
    }
    if (!glow) {
        int changed = system != previous_system || count != previous_count;
        for (unsigned i = 0; !changed && i < count; ++i)
            changed = previous[i].address != overrides[i].address ||
                      !memory_equal(previous[i].original, overrides[i].saved, 8);
        // ForwardPlus caches its preset GPU buffer. Invalidate only on a change
        // of ownership/preset values, including On -> Default/Off and car swaps.
        if (changed && (count || previous_count)) {
            unsigned char *dirty = (unsigned char *)system + 0x100;
            if (memory_is_writable(dirty, 1)) *dirty = 1;
        }
        previous_system = system;
        previous_count = count;
        for (unsigned i = 0; i < count; ++i) {
            previous[i].address = overrides[i].address;
            memory_copy(previous[i].original, overrides[i].saved, 8);
        }
    }
    const float always_on[2] = {0, 0};
    for (unsigned i = 0; i < count; ++i)
        memory_copy(overrides[i].address, always_on, 8);
    ((void (*)(void *, void *))(image + (glow ? 0x10f6970 : 0x10f6c40)))(system, graphics);
    for (unsigned i = 0; i < count; ++i)
        memory_copy(overrides[i].address, overrides[i].saved, 8);
    if (shadows) {
        remember_depths(system, shadow_generator, shadows);
        ((void (*)(void *, void *))(image + 0x10ea660))(system, shadow_generator);
        publish_views(shadow_generator, shadows);
        Projectors empty = {0};
        select_player(system, &empty);
    } else if (!glow)
        publish_views(NULL, 0);
}
static void upload_beams(void *system, void *graphics) {
    upload(system, graphics, 0);
}
static void upload_glows(void *system, void *graphics) {
    upload(system, graphics, 1);
}

void headlight_beams_bind(unsigned char *game_image) {
    if (image != game_image) {
        renderer = NULL;
        player = NULL;
        shadow_system = NULL;
        previous_count = 0;
        previous_system = NULL;
    }
    if (image != game_image) publish_views(NULL, 0);
    image = game_image;
    const unsigned sites[5] = {0x130839e, 0x13083cd, 0x130837f, 0x1132678, 0x135b77a};
    const unsigned pads[5] = {0x13084a1, 0x13084e1, 0x1308204, 0x1130c32, 0x135b241};
    const unsigned targets[5] = {0x10f6c40, 0x10f6970, 0x10f27d0, 0x112fa00, 0x1357160};
    const uintptr_t hooks[5] = {(uintptr_t)upload_beams, (uintptr_t)upload_glows,
                                (uintptr_t)configure_shadows, (uintptr_t)draw_spotlight,
                                (uintptr_t)prepare_views};
    const char *names[10] = {"player_headlight_upload_bridge",
                             "player_headlight_upload",
                             "player_headlight_glow_bridge",
                             "player_headlight_glow",
                             "player_shadow_bridge",
                             "player_shadow_configure",
                             "player_track_shadow_bridge",
                             "player_track_shadow_draw",
                             "shadow_views_bridge",
                             "shadow_views"};
    for (unsigned i = 0; i < 5; ++i) {
        unsigned p = i * 2 + (i >= 4), c = p + 1;
        for (unsigned j = 0; j < 12; ++j)
            originals[p][j] = 0xcc;
        replacements[p][0] = 0x48;
        replacements[p][1] = 0xb8;
        memory_copy(replacements[p] + 2, &hooks[i], 8);
        replacements[p][10] = 0xff;
        replacements[p][11] = 0xe0;
        originals[c][0] = replacements[c][0] = 0xe8;
        int32_t delta = targets[i] - (sites[i] + 5);
        memory_copy(originals[c] + 1, &delta, 4);
        delta = pads[i] - (sites[i] + 5);
        memory_copy(replacements[c] + 1, &delta, 4);
        for (unsigned j = p; j <= c; ++j) {
            accepted[j][0] = originals[j];
            accepted[j][1] = replacements[j];
            headlight_beam_patches[j] = (PatchDefinition){j == p ? pads[i] : sites[i],
                                                          0,
                                                          j == p ? 12 : 5,
                                                          GROUP_VEHICLE_CONTROLS,
                                                          names[j],
                                                          originals[j],
                                                          replacements[j],
                                                          replacements[j],
                                                          accepted[j],
                                                          2};
        }
    }
    // Test the first queued spotlight instead of the view's debug-light flag.
    // R14 is the generator, R12B is zero. The loop clears each slot after use.
    memory_copy(originals[8], "\x80\xbd\x58\x03\x00\x00\x00", 7);
    memory_copy(replacements[8], "\x45\x38\xa6\x20\x1f\x00\x00", 7);
    accepted[8][0] = originals[8];
    accepted[8][1] = replacements[8];
    headlight_beam_patches[8] = (PatchDefinition){0x11324df,
                                                  0,
                                                  7,
                                                  GROUP_VEHICLE_CONTROLS,
                                                  "player_shadow_draw",
                                                  originals[8],
                                                  replacements[8],
                                                  replacements[8],
                                                  accepted[8],
                                                  2};
}
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) void Fh2TestRememberDepths(void *system, void *generator, unsigned count) {
    remember_depths(system, generator, count);
}
__declspec(dllexport) void Fh2TestViews(unsigned char *gen, unsigned n, unsigned char *job) {
    publish_views(gen, n);
    fill_views(job);
}
__declspec(dllexport) unsigned Fh2TestCasterMask(void *generator, unsigned view, unsigned mask) {
    return caster_mask(generator, view, mask);
}
__declspec(dllexport) unsigned Fh2TestShadowSelect(void *system, void *car) {
    Projectors beams = {0};
    player = car;
    collect(system, 0, NULL, &beams);
    return select_player(system, &beams);
}
__declspec(dllexport) void Fh2TestHeadlightBind(void *value) {
    headlight_beams_bind(value);
}
__declspec(dllexport) void Fh2TestHeadlightRenderer(void *value) {
    InterlockedExchangePointer(&renderer, value);
}
__declspec(dllexport) void Fh2TestHeadlightUpload(void *system, void *graphics, int glow) {
    upload(system, graphics, glow);
}
#endif
