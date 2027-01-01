// Retail offsets and native adapters are provided by each title.
static unsigned auto_pad, auto_key;
enum DrivePhase { WAIT_FOR_CAMERA, FADE_INTO_CAMERA, CINEMATIC, FADE_OUT_OF_CAMERA };
static struct {
    void *car, *driver;
    int held;
    volatile LONG active;
    int neutral, return_control;
    enum DrivePhase phase;
    DWORD started;
} drive;

// Only veto new rewind requests while the AI has control.
static unsigned char drive_rewind_blocked(void) {
    if (InterlockedCompareExchange(&drive.active, 0, 0)) return 1;
    return ((unsigned char (*)(void))(image + REWIND_VETO))();
}
static volatile LONG fade_start;
static void *volatile notice_car;
static volatile LONG pause_requested, notice_active, notice_serial, notice_time;

#ifdef EO_RUNTIME_DIAGNOSTICS
static volatile LONG trace_flags;
static void drive_trace_once(LONG flag, const char *label, int value) {
    if (!(InterlockedOr(&trace_flags, flag) & flag)) log_append_value(label, value);
}
#endif

// Borrow the next damage slot only while the native queue is empty.
// Never insert a damage record or advance the game's own rotation.
static void damage_update(unsigned char *hud) {
    typedef struct {
        void *hud, *slot, *text;
        LONG serial;
    } Notice;
    static Notice views[8];
    static unsigned next;
    ((void (*)(void *))(image + HUD_DAMAGE_UPDATE))(hud);
    void *car = *(void **)(hud + HUD_CAR);
    if (!car) return;
    LONG serial = InterlockedCompareExchange(&notice_serial, 0, 0);
    DWORD age = (DWORD)GetTickCount64() - (DWORD)InterlockedCompareExchange(&notice_time, 0, 0);
    int pending = InterlockedCompareExchangePointer(&notice_car, NULL, NULL) == car &&
                  InterlockedCompareExchange(&notice_active, 0, 0) && age < 2500;
    Notice *view = NULL;
    for (unsigned i = 0; i < ARRAY_COUNT(views); ++i)
        if (views[i].hud == hud) {
            view = &views[i];
            break;
        }
    if (!pending && (!view || !view->text)) return;
    unsigned index = *(unsigned *)(hud + HUD_NEXT_SLOT);
    if (index >= 3) return;
    unsigned char *slot = ((unsigned char **)(hud + HUD_SLOTS))[index];
    if (!slot || *(void **)slot != image + DAMAGE_VTABLE) return;
    void *scene = *(void **)(slot + 0x70);
    if (!scene) return;
    if (view && view->text) {
        if (view->slot != slot || *(void **)(slot + 0x118) != view->text) {
            view->text = NULL; // Real damage took over.
        } else if (!pending || view->serial != serial) {
            void *name = slot + 0xb8;
            if (*(size_t *)(slot + 0xd0) >= 8) name = *(void **)name;
            if (name) ((void (*)(void *, void *))(*(void ***)scene)[SCENE_ANIMATE / 8])(scene, name);
            view->text = NULL;
        }
    }
    // Multiple HUD view models may reference the same player. Dispatch
    // once to each ready instance instead of consuming the first match.
    if (!pending || (view && view->serial == serial) || *(size_t *)(hud + HUD_QUEUE_SIZE)) return;
    if (!view) view = &views[next++ % ARRAY_COUNT(views)];
    void *text = NULL;
    ((void **(*)(void **, const wchar_t *))(image + NOTICE_STRING))(&text, DRIVE_NOTICE);
    if (!text) return;
    // Native setter consumes the string and starts ShowDamagedNotification.
    show_drive_notice(slot, &text);
    *view = (Notice){hud, slot, *(void **)(slot + 0x118), serial};
#ifdef EO_RUNTIME_DIAGNOSTICS
    log_append_value("AUTODRIVE: damage HUD player ", *(int *)(hud + HUD_PLAYER));
    log_append_value("AUTODRIVE: native damage notification slot ", index + 1);
#endif
}

enum { FADE_MS = 220, EXIT_MS = 75, BLACK_MS = 60, EXIT_BLACK_MS = 35, CINEMA_DELAY = 3000, HOLD_MS = 350 };
static volatile LONG quick_fade;

static float black_amount(DWORD elapsed) {
    int quick = InterlockedCompareExchange(&quick_fade, 0, 0);
    DWORD fade = quick ? EXIT_MS : FADE_MS, hold = quick ? EXIT_BLACK_MS : BLACK_MS;
    if (elapsed < fade) return elapsed / (float)fade;
    if (elapsed < fade + hold) return 1;
    if (elapsed >= 2 * fade + hold) return 0;
    return (2 * fade + hold - elapsed) / (float)fade;
}

// Blend into the camera's own CombineFade color. Never retain a render pointer.
static void combine_fade(void *renderer, const float *color) {
    DWORD stamp = (DWORD)InterlockedCompareExchange(&fade_start, 0, 0);
    float amount = stamp ? black_amount((DWORD)GetTickCount64() - stamp) : 0;
    _Alignas(16) float combined[4];
    if (amount > 0) {
        for (int i = 0; i < 3; ++i)
            combined[i] = color[i] * (1 - amount);
        combined[3] = color[3] + (1 - color[3]) * amount;
        color = combined;
    }
    ((void (*)(void *, const float *))(image + FADE_NATIVE))(renderer, color);
}

// The HUD owns the tap/hold decision. Only pass a short release to physics.
static volatile LONG tap_time, telemetry_time, close_telemetry;
static void *volatile cinema_car;
static DWORD down_since;
static unsigned last_pad;

static int telemetry_gesture(unsigned pad, int mapped, DWORD now, int visible) {
    unsigned previous = last_pad;
    last_pad = pad;
    if (!drive_enabled()) {
        down_since = 0;
        InterlockedExchange(&tap_time, 0);
        return mapped;
    }
    if (visible || (pad & 1)) {
        down_since = 0;
        return !visible && (mapped || !(previous & 1));
    }
    if (pad & 2) {
        if (!(previous & 2)) down_since = now;
        if (!down_since || now - down_since < HOLD_MS) return 0;
        down_since = 0;
        return 1;
    }
    if (previous & 2) {
        DWORD start = down_since;
        down_since = 0;
        if (start && now - start >= HOLD_MS) return 1;
        if (start && auto_pad == 2) InterlockedExchange(&tap_time, now);
        return 0;
    }
    return mapped;
}

static int telemetry_visible(DWORD now) {
    DWORD stamp = InterlockedCompareExchange(&telemetry_time, 0, 0);
    return stamp && (LONG)(now - stamp) < 150;
}

typedef unsigned char (*TelemetryAction)(void *, int, int, int);
static unsigned char telemetry_open(void *controller, int player, int action, int repeat) {
    int mapped = ((TelemetryAction)(image + TELEMETRY_ACTION))(controller, player, action, repeat);
    DWORD now = (DWORD)GetTickCount64();
    int open = telemetry_gesture(drive_buttons(), mapped, now, telemetry_visible(now));
    if (open) {
        InterlockedExchange(&close_telemetry, 0);
        InterlockedExchange(&telemetry_time, now);
    }
    return (unsigned char)open;
}

static unsigned char telemetry_page(void *controller, int player, int action, int repeat) {
    DWORD now = (DWORD)GetTickCount64();
    InterlockedExchange(&telemetry_time, (LONG)now);
    down_since = 0;
    last_pad = drive_buttons();
    unsigned char mapped = ((TelemetryAction)(image + TELEMETRY_ACTION))(controller, player, action, repeat);
    // Feed the close action only to the current telemetry page. Motorsport owns
    // the scene stack and its transition. Never replay this on a later open.
    DWORD request = InterlockedExchange(&close_telemetry, 0);
    return mapped || (request && (LONG)(now - request) < 150 &&
                      InterlockedCompareExchangePointer(&cinema_car, NULL, NULL));
}

// Motorsport group 13 uses title-specific tags for slow spins and other
// cinematic shots. Only animated entries have a last keyframe.
typedef struct {
    unsigned current, spin, cut;
} ShotCycle;

static size_t relative_entries(unsigned char *lens, unsigned char **entries) {
    unsigned char *data = *(unsigned char **)(lens + SHOT_DATA);
    if (!data) return 0;
    uintptr_t first = *(uintptr_t *)(data + 8), last = *(uintptr_t *)(data + 16);
    if (!first || last <= first || last - first > 4096 * SHOT_STRIDE || (last - first) % SHOT_STRIDE)
        return 0;
    *entries = (unsigned char *)first;
    return (last - first) / SHOT_STRIDE;
}

static int select_shot(unsigned char *lens, ShotCycle *cycle, unsigned tag) {
    unsigned char *entries;
    size_t count = relative_entries(lens, &entries);
    unsigned *cursor = tag == SPIN_TAG ? &cycle->spin : &cycle->cut;
    for (unsigned i = 0; i < count; ++i) {
        unsigned index = (*cursor + i) % count;
        unsigned char *entry = entries + index * SHOT_STRIDE;
        if (entry[0x20] != tag || *(unsigned *)(entry + 0x24) != 0) continue;
        *cursor = index + 1;
        cycle->current = index;
        *(double *)(lens + SHOT_SELECTION) = (double)index;
        return 1;
    }
    return 0;
}

static void cycle_shot(unsigned char *lens, ShotCycle *cycle) {
    unsigned char *entries;
    if (cycle->current != *(unsigned *)(lens + SHOT_ACTIVE) ||
        *(double *)(lens + SHOT_SELECTION) != (double)cycle->current ||
        relative_entries(lens, &entries) <= cycle->current)
        return;
    unsigned char *entry = entries + cycle->current * SHOT_STRIDE;
    if (*(unsigned *)(entry + 0x24) || *(void **)(lens + SHOT_CONFIG) != entry + 0x80) return;
    uintptr_t keys = *(uintptr_t *)(lens + SHOT_KEYS), end = *(uintptr_t *)(lens + SHOT_END);
    if (!keys || end <= keys || (end - keys) % 64 || end - keys > 4096 * 64) return;
    float elapsed = *(float *)(lens + SHOT_TIME), last = *(float *)(end - 64);
    if (!(last > 0 && last <= 600 && elapsed >= last - .001f)) return;
    // Motorsport's relative camera update detects a changed selection and starts
    // the new shot itself. Do not re-enter the group or touch the HUD.
    if (select_shot(lens, cycle, entry[0x20] == SPIN_TAG ? CUT_TAG : SPIN_TAG)) {
#ifdef EO_RUNTIME_DIAGNOSTICS
        log_append_value("AUTODRIVE: next relative shot ", cycle->current);
#endif
    }
}

static int slow_spin(unsigned char *cam, unsigned char *relative, ShotCycle *cycle) {
    uintptr_t groups = *(uintptr_t *)(cam + CAM_GROUPS);
    uintptr_t end = *(uintptr_t *)(cam + CAM_END);
    if (!groups || end < groups + 14 * 64 || *(void **)(groups + 13 * 64 + 0x30) != relative) return 0;
    *cycle = (ShotCycle){0};
    if (!select_shot(relative, cycle, SPIN_TAG)) return 0;
    ((void (*)(void *, int))(image + GROUP_SWITCH))(cam, 13);
    return current_group(cam) == 13;
}

static void cinema_update(unsigned char *cam, float dt) {
    static void *owner, *target, *lens;
    static double previous;
    static ShotCycle cycle;
    static int saved;
    ((void (*)(void *, float))(image + CAMERA_UPDATE))(cam, dt);
    void *wanted = InterlockedCompareExchangePointer(&cinema_car, NULL, NULL);
    if (InterlockedCompareExchange(&pause_requested, 0, 0)) wanted = NULL;
    if (!wanted && !owner) return;
    void *car = *(void **)(cam + CAM_TARGET);
    unsigned char *relative = *(unsigned char **)(cam + CAM_RELATIVE);
    if (owner == cam && (target != car || relative != lens)) {
        drive_hud(0);
        owner = NULL;
    }
#ifdef EO_RUNTIME_DIAGNOSTICS
    if (wanted) drive_trace_once(8, "AUTODRIVE: camera target matches car ", wanted == car);
#endif
    if (!relative || !*(size_t *)(cam + CAM_COUNT)) return;
    if (owner == cam && target != wanted) {
        owner = NULL;
        drive_hud(0);
        if (current_group(cam) == 13) {
            ((void (*)(void *, int))(image + GROUP_SWITCH))(cam, saved);
            *(double *)(relative + SHOT_SELECTION) = previous;
#ifdef EO_RUNTIME_DIAGNOSTICS
            log_append("AUTODRIVE: camera restored.\r\n");
#endif
        }
        return;
    }
    if (owner == cam) {
        int active = wanted == car && !drive_photo() && current_group(cam) == 13;
        drive_hud(active);
        if (active && *(void **)(cam + CAM_ACTIVE) == relative) cycle_shot(relative, &cycle);
        return;
    }
    if (!wanted || wanted != car || drive_photo()) return;
    if (!drive_focused() && !telemetry_visible((DWORD)GetTickCount64())) return;
    int group = current_group(cam);
#ifdef EO_RUNTIME_DIAGNOSTICS
    drive_trace_once(16, "AUTODRIVE: current view group ", group);
#endif
    if (group < 0 || group >= 12) return;
    saved = group;
    previous = *(double *)(relative + SHOT_SELECTION);
    if (!slow_spin(cam, relative, &cycle)) {
        *(double *)(relative + SHOT_SELECTION) = previous;
        InterlockedCompareExchangePointer(&cinema_car, NULL, wanted);
        log_append("AUTODRIVE: slow spin unavailable.\r\n");
        return;
    }
    owner = cam;
    target = car;
    lens = relative;
    DWORD now = (DWORD)GetTickCount64();
    if (telemetry_visible(now)) InterlockedExchange(&close_telemetry, (LONG)now);
    drive_hud(1);
#ifdef EO_RUNTIME_DIAGNOSTICS
    log_append_value("AUTODRIVE: entered group 13 from ", saved);
#endif
}

// UI may pause before another simulation tick. Clear visual state now,
// then release driver ownership only in the live local car callback.
static void cancel_drive(void) {
    InterlockedExchange(&pause_requested, 1);
    InterlockedExchange(&close_telemetry, 0);
    InterlockedExchange(&notice_active, 0);
    InterlockedExchangePointer(&notice_car, NULL);
    InterlockedExchangePointer(&cinema_car, NULL);
    InterlockedExchange(&fade_start, 0);
    InterlockedExchange(&tap_time, 0);
}
static void end_drive(int keep_fade) {
    InterlockedExchange(&close_telemetry, 0);
    InterlockedExchange(&notice_active, 0);
    InterlockedExchangePointer(&notice_car, NULL);
    InterlockedExchangePointer(&cinema_car, NULL);
    if (!keep_fade) {
        drive_hud(0);
        InterlockedExchange(&fade_start, 0);
    }
    drive.neutral = 0;
    InterlockedExchange(&drive.active, 0);
    drive.phase = WAIT_FOR_CAMERA;
}

static void drive_tick(unsigned char *car, void *driver, int allowed, int down, int manual, DWORD now) {
    if (car != drive.car || driver != drive.driver) {
        end_drive(0);
        drive.car = car;
        drive.driver = driver;
        drive.held = 1;
    }
    if (!drive_enabled()) allowed = 0;
    int pressed = down && !drive.held;
    drive.held = !allowed || down;
    if (!driver || *(int *)(car + CAR_MODE) != !drive.active) {
        end_drive(0);
        return;
    }
    if (InterlockedExchange(&pause_requested, 0)) {
        drive.held = down;
        allowed = 0;
    }
    int cinematic = drive_cinematic();
    int takeover = drive.active && drive.neutral && manual;
    if (!allowed || (takeover && drive.phase != CINEMATIC && drive.phase != FADE_OUT_OF_CAMERA)) {
        if (!drive.active || change_driver(car, driver, 0)) end_drive(0);
        return;
    }
    if (!drive.active) {
        if (pressed && change_driver(car, driver, 1)) {
            log_append("AUTODRIVE: AI engaged.\r\n");
#ifdef EO_RUNTIME_DIAGNOSTICS
            InterlockedExchange(&trace_flags, 0);
#endif
            InterlockedExchange(&drive.active, 1);
            drive.started = now;
            InterlockedExchange(&fade_start, 0);
            InterlockedExchange(&notice_time, (LONG)GetTickCount64());
            InterlockedIncrement(&notice_serial);
            InterlockedExchange(&notice_active, 1);
            InterlockedExchangePointer(&notice_car, car);
        }
        return;
    }
    if (!manual) drive.neutral = 1;
    if (!cinematic && drive.phase == FADE_INTO_CAMERA) {
        drive.phase = WAIT_FOR_CAMERA;
        InterlockedExchange(&fade_start, 0);
    }
    if ((pressed || takeover || (!cinematic && drive.phase == CINEMATIC)) &&
        drive.phase != FADE_OUT_OF_CAMERA) {
        if (drive.phase != CINEMATIC) {
            if (change_driver(car, driver, 0)) end_drive(0);
            return;
        }
        drive.return_control = pressed || takeover;
        drive.phase = FADE_OUT_OF_CAMERA;
        InterlockedExchange(&quick_fade, 1);
        drive.started = now;
        InterlockedExchange(&fade_start, now);
    }
    if (cinematic && drive.phase == WAIT_FOR_CAMERA && now - drive.started >= CINEMA_DELAY) {
        drive.phase = FADE_INTO_CAMERA;
        InterlockedExchange(&quick_fade, 0);
        drive.started = now;
        InterlockedExchange(&fade_start, now);
    }
    // Switch on the first tick at or beyond the centre of full black.
    // Round the half millisecond on the short exit up to the next tick.
    DWORD midpoint =
        drive.phase == FADE_OUT_OF_CAMERA ? EXIT_MS + (EXIT_BLACK_MS + 1) / 2 : FADE_MS + BLACK_MS / 2;
    if (now - drive.started < midpoint) return;
    if (drive.phase == FADE_INTO_CAMERA) {
#ifdef EO_RUNTIME_DIAGNOSTICS
        log_append("AUTODRIVE: requesting cinematic view.\r\n");
#endif
        drive.phase = CINEMATIC;
        InterlockedExchangePointer(&cinema_car, car);
    } else if (drive.phase == FADE_OUT_OF_CAMERA) {
        if (drive.return_control || takeover || pressed) {
            if (change_driver(car, driver, 0)) end_drive(1);
        } else {
            InterlockedExchangePointer(&cinema_car, NULL);
            drive.phase = WAIT_FOR_CAMERA;
            drive.started = now;
        }
    }
}
