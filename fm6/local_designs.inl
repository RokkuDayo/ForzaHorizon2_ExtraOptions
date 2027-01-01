#define DESIGN_GAME "FM6"
#define PAINT_ONLY_BYTES 1434
#define DESIGN_TEST_SCAN fm6_test_designs
#include "shared/local_designs.inl"
#undef DESIGN_TEST_SCAN
#undef PAINT_ONLY_BYTES
#undef DESIGN_GAME

static void discard_designs(void) {
    retire_library_scan();
    for (unsigned i = 0; i < resident_count; ++i)
        ((void (*)(Livery *))(image + 0x185bd4))(&residents[i].livery);
    resident_count = assignment_count = applied_count = seen_candidate_count = 0;
    until = next_check = next_lineup_check = lineup_deadline = 0;
}

static void *design_profile(void) {
    void *service = pointer(image, 0x1ddedf8), *get = method(service, 0x58);
    void *profile = get ? ((void *(*)(void *))get)(service) : NULL;
    get = method(profile, 0xe0);
    void *settings = get ? ((void *(*)(void *))get)(profile) : NULL;
    if (!pointer(settings, 0x20) || ((Byte (*)(void *))(image + 0xa4e1e0))(settings)) return NULL;
    return profile;
}

static Resident *load_design(void *profile, const wchar_t *name, unsigned ordinal) {
    (void)profile;
    WideString slot = borrow_wide(name);
    void *blob = NULL;
    // The native local loader handles C_livery and compression.
    ((Byte (*)(WideString *, void **))(image + 0x43b274))(&slot, &blob);
    if (!blob) {
        log_append_value("LOCAL DESIGNS: FM6 could not read model=", ordinal);
        return NULL;
    }
    Resident *design = residents + resident_count;
    Livery *livery = &design->livery;
    ((void (*)(Livery *))(image + 0x14e99c))(livery);
    WideString narrow; /* Both native string types occupy 32 bytes. */
    ((void (*)(void *, const wchar_t *))(image + 0x244388))(&narrow, name);
    // 43b750 consumes one reference. Transfer the load result directly.
    ((void (*)(Livery *, void *, void **))(image + 0x43b750))(livery, &narrow, &blob);
    ((void (*)(void *, Byte, unsigned))(image + 0x12c344))(&narrow, 1, 0);
    if (!livery->owner) {
        ((void (*)(Livery *))(image + 0x185bd4))(livery);
        return NULL;
    }
    ((void (*)(WideString *, WideString *))(image + 0x23a56c))(&livery->name, &slot);
    lstrcpyW(design->slot, name);
    design->ordinal = ordinal;
    design->render_requested = 0;
    ++resident_count;
    return design;
}

static int design_ready(Resident *design) {
    Byte *owner = design->livery.owner;
    return owner && owner[0x46] == 4 && owner[0x47] == 4 && !field(owner, 0x3c) &&
           field(owner, 0x14c) == design->ordinal;
}

static void render_designs(const Candidate *cars, unsigned n) {
    for (unsigned i = 0; i < resident_count; ++i) {
        Resident *d = residents + i;
        if (d->render_requested || !design_ready(d)) continue;
        Byte *manager = pointer(image, 0x1dfa658);
        if (!manager) break;
        // Local design render + car setter pair at c18882..c188a3.
        const unsigned mode = 1;
        // Scope the manager switch to the request, as in FM5.
        void (*set_render)(void *, Byte) = (void (*)(void *, Byte))(image + 0x847ac0);
        int scoped = method(manager, 0xf8) == image + 0x847ac0;
        Byte previous = scoped ? manager[0x80] : 0;
        if (scoped) set_render(manager, 1);
        ((void (*)(Livery *, unsigned))(image + 0x3469f4))(&d->livery, mode);
        if (scoped) set_render(manager, previous);
        log_append_value("LOCAL DESIGNS: FM6 requested model=", d->ordinal);
        log_append_value("LOCAL DESIGNS: FM6 initial render state=", field(d->livery.owner, 0x1b4));
        d->render_requested = 1;
        break;
    }
    applied_count = 0;
    int sent = 0;
    for (unsigned i = 0; i < assignment_count; ++i) {
        Assignment *a = assignments + i;
        Resident *d = a->design;
        unsigned j = 0;
        while (j < n && (cars[j].car != a->car || cars[j].ordinal != d->ordinal))
            ++j;
        if (j == n) continue;
        void *view = pointer(a->car, 0x4e00);
        if (method(view, 0x330) != image + 0x34a2c0 || !pointer(a->car, 0x328)) continue;
        // The deferred wrapper can survive replacement of its target.
        // Compare identities only. The renderer owns the target's lifetime.
        void *target = pointer(view, 8);
        if (!target) target = view;
        if (pointer(a->car, 0x328) != d->livery.owner || a->presentation != target) {
            if (sent || a->attempts >= 2 || !d->render_requested || !design_ready(d) ||
                field(d->livery.owner, 0x1b4) != 13)
                continue;
            // State 13 can also mean paint only. The presentation setter
            // takes its texture from owner + 0xc8 + 0xb8 + 0x28.
            log_append_value("LOCAL DESIGNS: FM6 attaching model=", d->ordinal);
            log_append_value("LOCAL DESIGNS: FM6 wrap resource=", pointer(d->livery.owner, 0x1a8) != NULL);
            Livery copy;
            ((void (*)(Livery *, Livery *))(image + 0x185a50))(&copy, &d->livery);
            // Native setter consumes the copy and checks the decoded car ID.
            ((void (*)(void *, Livery *))(image + 0xd465fc))(a->car, &copy);
            a->presentation = target;
            ++a->attempts;
            sent = 1;
        }
        if (a->presentation == target && pointer(a->car, 0x328) == d->livery.owner) ++applied_count;
    }
}

// Called on the game thread from the Drivatar Livery Finder update.
static void update_designs(void *manager) {
    ((void (*)(void *))(image + 0x40be88))(manager);
    ULONGLONG now = GetTickCount64();
    if (now < next_update) return;
    next_update = now + 250;
    void *sim = pointer(pointer(pointer(image, 0x1ddace0), 0x48), 0xd0);
    void **cars = NULL;
    unsigned n = car_array(sim, 0x320, &cars);
    if (n <= 1) n = car_array(sim, 0x518, &cars);
    if (sim != seen_simulation || (n <= 1 && seen_cars > 1)) {
        discard_designs();
        seen_simulation = sim;
        seen_cars = 0;
    }
    if (n <= 1) return;
    if (n != seen_cars) {
        seen_cars = n;
        lineup_deadline = now + 15000;
    }
    if (lineup_deadline && now >= lineup_deadline) {
        lineup_deadline = 0;
        retire_library_scan();
    }
    if (!until && !lineup_deadline) return;
    Candidate candidates[MAX_ROSTER];
    unsigned eligible = 0;
    for (unsigned i = 0; i < n; ++i) {
        Byte *car = pointer(cars + i, 0);
        if (pointer(car, 0) != image + 0x1962010 || field(car, 0x4de8) != 1 || car[0x433]) continue;
        unsigned model = field(car, 0x150);
        if (model) candidates[eligible++] = (Candidate){.car = car, .ordinal = model};
    }
    if (eligible && lineup_deadline && assignment_count < limit && now >= next_lineup_check) {
        next_lineup_check = now + 250;
        void *profile = design_profile();
        if (profile && library_ready() && lineup_changed(candidates, eligible)) {
            prepare_lineup(profile, candidates, eligible);
            next_check = 0;
        }
    }
    if (!until) return;
    if (now >= until) {
        if (applied_count < assignment_count) {
            log_append_value("LOCAL DESIGNS: FM6 applied=", applied_count);
            for (unsigned i = 0; i < resident_count; ++i) {
                log_append_value("LOCAL DESIGNS: FM6 decoded model=",
                                 field(residents[i].livery.owner, 0x14c));
                log_append_value("LOCAL DESIGNS: FM6 render state=", field(residents[i].livery.owner, 0x1b4));
            }
        }
        until = 0;
        return;
    }
    if (now < next_check) return;
    render_designs(candidates, eligible);
    if (applied_count == assignment_count) {
        if (!next_check) log_append_value("LOCAL DESIGNS: FM6 applied=", applied_count);
        next_check = now + 1000;
    } else {
        next_update = now + 100;
        next_check = 0;
    }
}

static int setup_local_designs(void) {
    if (!limit) return 1;
    if (!matches(0xc18882, "\xba\x01\x00\x00\x00", 5)) return 0;
    Byte call[5] = {0xe8};
    jump(relay + 896, update_designs);
    int32_t delta = (int32_t)((intptr_t)(relay + 896) - (intptr_t)(image + 0x18fae8));
    memory_copy(call + 1, &delta, 4);
    return matches(0x18fae3, "\xe8\xa0\xc3\x27\x00", 5) && stage(0x18fae3, call, 5);
}
