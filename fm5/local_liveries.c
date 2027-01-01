#include "fm5/patch.h"
#include "fm5/vehicle.h"
#include "shared/logging.h"
#include "shared/support.h"

static unsigned char *image;
enum { ROSTER_STRIDE = 0x2640 };
#define DESIGN_GAME "FM5"
#define PAINT_ONLY_BYTES 1018
#define DESIGN_TEST_SCAN fm5_test_designs
#include "shared/local_designs.inl"
#undef DESIGN_TEST_SCAN
#undef PAINT_ONLY_BYTES
#undef DESIGN_GAME
static volatile LONG lineup_generation;
static LONG seen_generation;
static void *seen_manager;
static uintptr_t seen_end;
static void release(void *object) {
    if (object) ((void (*)(void *))method(object, 0x10))(object);
}

static void *active_profile(void) {
    void *service = pointer(image, 0x25d4138);
    void *get = method(service, 0x50);
    return get ? ((void *(*)(void *))get)(service) : NULL;
}

static int designs_enabled(void *profile) {
    void *get = method(profile, 0xc0);
    void *options = get ? ((void *(*)(void *))get)(profile) : NULL;
    // This getter returns true when EnableDrivatarLiveries is disabled.
    return pointer(options, 0x20) && !((unsigned char (*)(void *))(image + 0x1a81c0))(options);
}

static void *read_design(void *profile, const WideString *slot) {
    void *manager = pointer(image, 0x25e7a20);
    void *get = method(profile, 0xa0);
    void *context = get ? pointer(((void *(*)(void *))get)(profile), 0) : NULL;
    if (!manager || !context) return NULL;

    // The native caller at 0x1db34a prepends its compression prefix, "C_",
    // before requesting the blob. The request consumes context.
    WideString blob = borrow_wide(L"C_livery");
    void *container = NULL;
    struct {
        void *vtable;
        void **output;
        void *reserved;
        void *target;
    } callback = {image + 0x22806e0, &container, NULL, &callback};
    void *future[2] = {0};
    ((void (*)(void *))method(context, 8))(context);
    ((void (*)(void *, void **, const WideString *, const WideString *, void **, void *, unsigned char,
               void *))(image + 0x772540))(manager, future, slot, &blob, &context, &callback, 0, NULL);
    unsigned char *control = future[1];
    if (control && InterlockedDecrement((volatile LONG *)(control + 8)) == 0) {
        ((void (*)(void *))method(control, 0))(control);
        if (InterlockedDecrement((volatile LONG *)(control + 12)) == 0)
            ((void (*)(void *))method(control, 8))(control);
    }
    if (callback.target)
        ((void (*)(void *, unsigned char))method(callback.target, 0x20))(callback.target,
                                                                         callback.target != &callback);
    return container;
}

static void clear_pool(void) {
    retire_library_scan();
    for (unsigned i = 0; i < resident_count; ++i) {
        Livery *livery = &residents[i].livery;
        release(livery->owner);
        if (livery->name.capacity >= 8) ((void (*)(const void *))(image + 0x1cdc30))(livery->name.data);
        DeleteCriticalSection(&livery->lock);
    }
    resident_count = assignment_count = applied_count = 0;
    seen_candidate_count = 0;
}

static int appearance_ready(const void *owner) {
    // CarPresentation uses the blocking native resource acquire. Check its
    // ready conditions here so a partially loaded design cannot stall it.
    return field(owner, 0x34) == 4 && field(owner, 0x38) == 4 && !field(owner, 0x4c);
}

static Resident *load_design(void *profile, const wchar_t *name, unsigned ordinal) {
    WideString slot = borrow_wide(name);
    void *container = read_design(profile, &slot);
    if (!container) return NULL;
    Resident *resident = &residents[resident_count];
    Livery *livery = &resident->livery;
    *livery = (Livery){0};
    if (!InitializeCriticalSectionAndSpinCount(&livery->lock, 0x600)) {
        release(container);
        return NULL;
    }
    livery->name.capacity = 7;
    struct {
        void *allocation;
        uintptr_t reserved;
        size_t length, capacity;
    } narrow = {0};
    ((void (*)(void *, const wchar_t *))(image + 0x686a30))(&narrow, name);
    ((void (*)(Livery *, const void *, void **))(image + 0x7bff30))(livery, &narrow, &container);
    if (narrow.capacity >= 16 && narrow.allocation) ((void (*)(void *))(image + 0x1cdc30))(narrow.allocation);
    if (!livery->owner) {
        DeleteCriticalSection(&livery->lock);
        return NULL;
    }
    ((void (*)(WideString *, const WideString *, size_t, size_t))(image + 0x149780))(&livery->name, &slot, 0,
                                                                                     SIZE_MAX);

    lstrcpyW(resident->slot, name);
    resident->ordinal = ordinal;
    resident->render_requested = 0;
    ++resident_count;
    return resident;
}

static void request_render(void) {
    void *manager = pointer(image, 0x25e7ad0);
    if (!manager) return;
    for (unsigned i = 0; i < resident_count; ++i) {
        Resident *design = &residents[i];
        void *owner = design->livery.owner;
        if (design->render_requested || !appearance_ready(owner) || field(owner, 0x104) != design->ordinal)
            continue;
        // Match the opponent setup path's scoped livery-manager flag.
        unsigned char previous = ((unsigned char (*)(void *))(image + 0x182840))(manager);
        ((void (*)(void *, unsigned char))(image + 0x182830))(manager, 1);
        ((void (*)(Livery *, unsigned))(image + 0x7c0b00))(&design->livery, 5);
        ((void (*)(void *, unsigned char))(image + 0x182830))(manager, previous);
        design->render_requested = 1;
        return;
    }
}

static int offline_opponent(void *car) {
    unsigned role;
    unsigned char non_participant;
    // Offline Drivatars use role 1 in FM5. A network-owned proxy uses role 2.
    if (!car || !memory_read((unsigned char *)car + 0x4c00, &role, sizeof(role)) || role != 1 ||
        !memory_read((unsigned char *)car + 0x3d2, &non_participant, 1) || non_participant)
        return 0;

    // The native race setup checks this owner method for player control.
    // The AI controller can be absent even on an offline opponent.
    void *driver = pointer(car, 0x4bf8);
    void *is_player = method(driver, 0x170);
    return !driver || (is_player && !((unsigned char (*)(void *))is_player)(driver));
}

static unsigned collect_candidates(Candidate *candidates, void **cars, unsigned car_count, uintptr_t begin,
                                   unsigned count) {
    unsigned eligible = 0;
    int use_live = !assignment_count || assignments[0].car;
    for (unsigned i = 0; use_live && i < car_count; ++i) {
        void *car = pointer(cars + i, 0);
        unsigned ordinal;
        if (offline_opponent(car) && memory_read((unsigned char *)car + 0x100, &ordinal, sizeof(ordinal)) &&
            ordinal)
            candidates[eligible++] = (Candidate){.car = car, .ordinal = ordinal};
    }
    if (eligible || (assignment_count && assignments[0].car)) return eligible;

    for (unsigned i = 0; i < count; ++i) {
        const unsigned char *entry = (const unsigned char *)(begin + i * ROSTER_STRIDE);
        unsigned char drivatar = 0;
        uint64_t driver;
        unsigned ordinal;
        if (memory_read(entry + 0x20, &drivatar, 1) && drivatar &&
            memory_read(entry + 0x28, &driver, sizeof(driver)) && driver &&
            memory_read(entry + 0x30, &ordinal, sizeof(ordinal)) && ordinal)
            candidates[eligible++] = (Candidate){.driver = driver, .ordinal = ordinal};
    }
    return eligible;
}

static void apply_ready(void **cars, unsigned count, int live) {
    applied_count = 0;
    int attached = 0;
    for (unsigned index = 0; index < count; ++index) {
        void *car = pointer(cars + index, 0);
        void *presentation = pointer(car, 0x4c18);
        void *attach = method(presentation, 0x2a8);
        // The null and default presentations share a stub that discards the
        // design. Wait for native car setup and a working presentation.
        void *base_owner = pointer(car, 0x2d0);
        if (!base_owner || !attach || attach == image + 0x82fb50) continue;
        void *driver = pointer(car, 0x4bf8);
        uint64_t id = 0;
        if (live) {
            if (!offline_opponent(car)) continue;
        } else {
            void *identity = method(driver, 0x38);
            if (!identity || fm5_vehicle_local_car(car)) continue;
            id = ((uint64_t (*)(void *))identity)(driver);
        }
        for (unsigned i = 0; i < assignment_count; ++i) {
            Assignment *assignment = &assignments[i];
            if (assignment->car ? assignment->car != car : !id || assignment->driver != id) continue;
            Livery *livery = &assignment->design->livery;
            if (assignment->presentation == presentation && base_owner == livery->owner) {
                ++applied_count;
                break;
            }
            if (attached || assignment->attempts >= 2 || !assignment->design->render_requested ||
                !appearance_ready(livery->owner) || field(livery->owner, 0x16c) != 13 ||
                !pointer(livery->owner, 0xd8))
                continue;
            // Native Drivatar attachment makes and consumes a copy. The
            // original remains resident until the lineup is retired.
            Livery copy;
            Livery *argument = ((Livery * (*)(Livery *, Livery *))(image + 0x137750))(&copy, livery);
            ((void (*)(void *, Livery *))(image + 0x5e5480))(car, argument);
            attached = 1;
            ++assignment->attempts;
            assignment->presentation = presentation;
            if (pointer(car, 0x2d0) == livery->owner) ++applied_count;
            break;
        }
    }
}

static void lineup_started(void *manager, unsigned char flag) {
    ((void (*)(void *, unsigned char))(image + 0x1fa620))(manager, flag);
    InterlockedIncrement(&lineup_generation);
}

static void lineup_retired(void *manager) {
    ((void (*)(void *))(image + 0x1fe3c0))(manager);
    InterlockedIncrement(&lineup_generation);
}

static void update(void *manager) {
    ((void (*)(void *))(image + 0x1fcd80))(manager);
    ULONGLONG now = GetTickCount64();
    LONG generation = InterlockedCompareExchange(&lineup_generation, 0, 0);
    if (manager == seen_manager && generation == seen_generation && now < next_update) return;
    void *simulation = pointer(pointer(pointer(image, 0x25d0398), 0x48), 0x90);
    if (manager != seen_manager || generation != seen_generation ||
        (seen_simulation && simulation != seen_simulation)) {
        clear_pool();
        seen_manager = manager;
        seen_generation = generation;
        seen_end = 0;
        seen_cars = 0;
        until = next_check = next_lineup_check = lineup_deadline = 0;
    }
    seen_simulation = simulation;
    // Offline Free Play and career opponents are in the simulation's main
    // car array. The download roster can be empty in both modes.
    void **cars = NULL;
    unsigned car_count = car_array(simulation, 0x2c8, &cars);
    uintptr_t begin = (uintptr_t)pointer(manager, 0x2698), end = (uintptr_t)pointer(manager, 0x26a0);
    unsigned count = 0;
    if (begin && end > begin && !((end - begin) % ROSTER_STRIDE) &&
        (end - begin) / ROSTER_STRIDE <= MAX_ROSTER)
        count = (unsigned)((end - begin) / ROSTER_STRIDE);
    if (car_count <= 1 && !count && (seen_cars > 1 || seen_end)) {
        clear_pool();
        seen_cars = 0;
        seen_end = 0;
        until = next_check = next_lineup_check = lineup_deadline = 0;
    }
    if (assignment_count < limit && (car_count > 1 || count) &&
        (car_count != seen_cars || (count ? end : 0) != seen_end)) {
        seen_cars = car_count;
        seen_end = count ? end : 0;
        // Cars can enter the array before their roles are initialized.
        next_lineup_check = count ? now : now + 250;
        lineup_deadline = now + 15000;
    }
    if (assignment_count < limit && lineup_deadline && now >= next_lineup_check) {
        next_lineup_check = now + 250;
        void *profile = active_profile();
        if (profile && !designs_enabled(profile)) {
            lineup_deadline = 0;
            retire_library_scan();
            if (report) report("LOCAL DESIGNS: FM5 Drivatar Designs is disabled in HUD settings.\r\n");
        } else if (profile) {
            // The array can contain all cars before all their roles are set.
            // Keep filling the same pool as eligible opponents appear.
            Candidate candidates[MAX_ROSTER];
            unsigned eligible = collect_candidates(candidates, cars, car_count, begin, count);
            if (!eligible)
                lineup_changed(candidates, 0);
            else if (library_ready() && lineup_changed(candidates, eligible))
                prepare_lineup(profile, candidates, eligible);
        }
        if (lineup_deadline && now >= lineup_deadline) {
            lineup_deadline = 0;
            if (library_scan && !InterlockedCompareExchange(&library_scan->done, 0, 0)) {
                retire_library_scan();
                if (report) report("LOCAL DESIGNS: FM5 library scan exceeded the lineup setup window.\r\n");
            } else if (!seen_candidate_count && report) {
                report(profile ? "LOCAL DESIGNS: FM5 lineup has no eligible Drivatars after setup.\r\n"
                               : "LOCAL DESIGNS: FM5 profile unavailable during lineup setup.\r\n");
            }
        }
    }
    next_update = now + (until ? 100 : 250);
    if (!assignment_count) return;
    if (until && now >= until) {
        until = 0;
        if (applied_count != assignment_count && report) {
            report("LOCAL DESIGNS: FM5 lineup ended its application window with pending designs.\r\n");
            for (unsigned i = 0; i < resident_count; ++i) {
                Resident *design = &residents[i];
                void *owner = design->livery.owner;
                log_append_value("LOCAL DESIGNS: FM5 expected design model=", (int)design->ordinal);
                log_append_value("LOCAL DESIGNS: FM5 decoded design model=", (int)field(owner, 0x104));
                log_append_value("LOCAL DESIGNS: FM5 render state=", (int)field(owner, 0x16c));
            }
        }
    } else if (until && now >= next_check) {
        next_check = now + 100;
        unsigned previous = applied_count;
        request_render();
        if (assignments[0].car)
            apply_ready(cars, car_count, 1);
        else {
            unsigned remote_count = car_array(simulation, 0x460, &cars);
            apply_ready(cars, remote_count, 0);
        }
        if (applied_count == assignment_count) next_check = now + 1000;
        if (previous != assignment_count && applied_count == assignment_count && report)
            report("LOCAL DESIGNS: FM5 native car presentations accepted their local designs.\r\n");
    }
}

static void hook(Fm5Site *site, unsigned at, unsigned native, unsigned cave, void *callback,
                 unsigned char opcode) {
    site[0] = (Fm5Site){.rva = cave,
                        .size = 12,
                        .original = {0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc},
                        .replacement = {0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0}};
    memory_copy(site[0].replacement + 2, &callback, sizeof(callback));
    site[1] = (Fm5Site){.rva = at, .size = 5, .original = {opcode}, .replacement = {opcode}};
    int32_t original = (int32_t)(native - at - 5), replacement = (int32_t)(cave - at - 5);
    memory_copy(site[1].original + 1, &original, 4);
    memory_copy(site[1].replacement + 1, &replacement, 4);
}

unsigned fm5_local_liveries_prepare(unsigned char *game, Fm5Site *sites, const wchar_t *directory,
                                    unsigned maximum, void (*log)(const char *)) {
    if (!maximum || !path_join(library, directory, L"data\\titles\\7B35D917\\saves\\player-1")) return 0;
    image = game;
    report = log;
    limit = maximum < MAX_POOL ? maximum : MAX_POOL;
    hook(sites, 0x14002d, 0x1fcd80, 0x1fa9e2, update, 0xe8);
    hook(sites + 2, 0x48f078, 0x1fa620, 0x48f061, lineup_started, 0xe9);
    hook(sites + 4, 0x1c2452, 0x1fe3c0, 0x1c2471, lineup_retired, 0xe8);
    sites[6] =
        (Fm5Site){.rva = 0x1fe2fe, .size = 5, .original = {0xe9, 0xbd, 0, 0, 0}, .replacement = {0xe9}};
    int32_t delta = 0x1c2471 - 0x1fe2fe - 5;
    memory_copy(sites[6].replacement + 1, &delta, 4);
    return 7;
}
