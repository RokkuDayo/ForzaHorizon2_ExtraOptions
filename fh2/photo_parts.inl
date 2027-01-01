#include "fh2/photo_parts.h"
#include "shared/logging.h"
#include "fh2/photo_environment.h"

typedef struct {
    char open[32], close[32];
} PartEvents;
#define PART_EVENTS(id, label) {#id ":open", #id ":close"},
static const PartEvents part_events[] = {PHOTO_PARTS(PART_EVENTS)};
#undef PART_EVENTS

static struct {
    void *page, *car, *graph, *meet_car;
    unsigned available, initial, current, cursor, previous;
    int preview, focused, visible, consuming, prompt, stick;
    uint64_t repeat, retry_until, next_scan;
} parts;
static PartEvents events[PART_COUNT];

// PhotoModeScene's one-shot player takes ownership of the native string.
// No storyboard timeout or alternating AudioEvent targets.
#define PART_SOUND(name) "/Master/UI/PopUpMenu/HZ2_SFX_HUD_PopUpMenu_" name "_01"
static void parts_sound(const char *path) {
    if (!game_image || parts.page == &parts) return;
    void *audio = *(void **)(game_image + 0x365a298);
    if (!audio) return;
    AnimationName name;
    ((void *(*)(void *, const char *))(game_image + 0x215c20))(&name, path);
    ((void (*)(void *, void *))(*(void ***)audio)[1])(audio, &name);
}

// The garage camera owns a UI presentation. Its body animator lives on
// the render asset (11a2299), independently of the parked gameplay car.
static unsigned char *part_ptr(void *base, unsigned offset) {
    void *value = NULL;
    return base && memory_read_pointer((unsigned char *)base + offset, &value) ? value : NULL;
}

// B4FE90 passes the car's camera interface (+0x20) to A94CC0.
static unsigned char *garage_target(unsigned char *target) {
    if (part_ptr(target, 0) == game_image + 0x2e79540) target = part_ptr(target, 8);
    // The derived car (288160) replaces both vtables after F514A0.
    unsigned char *type = part_ptr(target, 0);
    if (type != game_image + 0x2e6b348 && type != game_image + 0x2c5ce28) return NULL;
    unsigned char *car = target - 0x20;
    if (part_ptr(car, 0) != game_image + (type == game_image + 0x2c5ce28 ? 0x2c5cb80 : 0x2e6b0a0))
        return NULL;
    return car;
}

static unsigned char *garage_body(unsigned char *target) {
    unsigned char *body = part_ptr(garage_target(target), 0x4d40);
    return part_ptr(body, 0) == game_image + 0x2f31e40 ? body : NULL;
}
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) void *Fh2TestGarageBody(unsigned char *target) {
    return garage_body(target);
}
#endif

#include "fh2/photo_lods.inl"

static unsigned char *preview_animator(void) {
    unsigned char *camera = part_ptr(part_ptr(game_image, 0x34e4588), 8);
    unsigned char *type = part_ptr(camera, 0);
    if (type != game_image + 0x2d50700 && type != game_image + 0x2d50900) return NULL;
    unsigned char *body = garage_body(part_ptr(camera, 0x10));
    if (body) return body;
    // The preview also registers the direct renderer with the UI4 manager
    // (a9c64c). Accept that fallback only for an unambiguous single view.
    unsigned char *manager = part_ptr(game_image, 0x34d9488);
    unsigned char *first = part_ptr(manager, 0x18);
    unsigned char *targets[] = {part_ptr(camera, 8), part_ptr(camera, 16),
                                first && part_ptr(manager, 0x20) == first + 8 ? part_ptr(first, 0) : NULL};
    for (unsigned i = 0; i < ARRAY_COUNT(targets); i++) {
        unsigned char *ui = targets[i];
        type = part_ptr(ui, 0);
        if (type == game_image + 0x2d50c10 || type == game_image + 0x2d50dd0) {
            ui = part_ptr(ui, 0x18);
            type = part_ptr(ui, 0);
        }
        if (type != game_image + 0x2d50a08 && type != game_image + 0x2d50cf8) continue;
        unsigned char *renderer = part_ptr(ui, 0x10);
        type = part_ptr(renderer, 0);
        if (type == game_image + 0x2ebe7e0 || type == game_image + 0x2ebef68) {
            renderer = part_ptr(renderer, 8);
            type = part_ptr(renderer, 0);
        }
        if (type != game_image + 0x2ec1450 && type != game_image + 0x2ec2b70) continue;
        unsigned char *a = part_ptr(part_ptr(renderer, 0x1278), 0x2c8);
        if (part_ptr(a, 0) == game_image + 0x2f31e40) return a;
    }
    return NULL;
}

// Compare the camera interface, not the model ID (duplicate cars are common).
static int local_target(unsigned char *target, unsigned char *local) {
    if (!local || !target) return 0;
    if (part_ptr(target, 0) == game_image + 0x2e79540) target = part_ptr(target, 8);
    return target == local + 0x20;
}

static int world_focus(void *page) {
    unsigned char *camera = part_ptr(page, 0x1160);
    if (part_ptr(camera, 0) != game_image + 0x2c6c578) return 0;
    unsigned char *local = autodrive_game_get_car();
    int own = local_target(part_ptr(camera, 8), local);
    if (local) autodrive_game_release_car(local);
    return own;
}

// Capture the orbit selection before the meet switches to its photo camera.
// Never take a reference to another participant's car.
static unsigned char *retain_meet_target(void) {
    unsigned char *camera = part_ptr(part_ptr(game_image, 0x34e4588), 8);
    if (part_ptr(camera, 0) != game_image + 0x2d50700) return NULL;
    unsigned char *local = autodrive_game_get_car();
    if (local_target(part_ptr(camera, 0x10), local)) return local;
    if (local) autodrive_game_release_car(local);
    return NULL;
}

static unsigned char *parts_car(void) {
    if (parts.preview == 2) return parts.meet_car;
    return parts.preview == 1 ? preview_animator() : autodrive_game_get_car();
}

static void discover_photo_parts(void) {
    unsigned char *car = parts_car();
    if (!car) return;
    void *graph = parts.preview == 1 ? part_ptr(car, 0x1c8) : car_animation(car);
    if (graph && (parts.preview == 1 || (!roof.pending_event && roof_transition.phase == ROOF_FADE_IDLE))) {
        // The gameplay roof lock includes a cooldown which freezes on pause.
        // Keep the other controls available and leave a moving roof alone.
        int moving = roof_lock.car == car && roof_lock.remaining > 0.5f;
        parts.car = car;
        parts.graph = graph;
        for (unsigned i = 0; i < PART_COUNT; i++) {
            if (moving && i == PART_roof) continue;
            PartEvents *e = &events[i];
            *e = part_events[i];
            if (!has_animation_event(graph, e->open)) {
                e->open[0] -= 32;
                e->close[0] -= 32;
            }
            if (!has_animation_event(graph, e->open) || !has_animation_event(graph, e->close)) continue;
            parts.available |= 1u << i;
            if (parts.cursor == PART_COUNT) parts.cursor = i;
        }
        if (roof.car == car && roof.animation == graph && roof.open) parts.initial |= 1u << PART_roof;
        if (parts.preview != 1 && (car[0x51a1] ? car[0x51a2] : car[0x51b4]))
            parts.initial |= (1u << PART_headlightL) | (1u << PART_headlightR);
        parts.initial &= parts.available;
        parts.current = parts.initial;
        parts.prompt = parts.available != 0;
    }
    if (!parts.preview) autodrive_game_release_car(car);
}

void photo_parts_begin(void *page, int preview) {
    if (parts.page == page) return;
    if (parts.page) photo_parts_end(parts.page);
    uint64_t now = clock_milliseconds();
    parts = (__typeof__(parts)){.page = page,
                                .preview = preview,
                                .previous = 0xffff,
                                .cursor = PART_COUNT,
                                .retry_until = now + 3000,
                                .next_scan = now + 200};
    if (preview == 2) {
        parts.meet_car = retain_meet_target();
        if (!parts.meet_car) {
            parts.page = NULL;
            return;
        }
    }
    parts.focused = preview || world_focus(page);
    if (!parts.focused) return;
    photo_lod_tick();
    discover_photo_parts();
}

// Run just the body graph. The normal animator job (1703070) also signals
// a worker fence, so use its graph step, sample and completion separately.
static void step_parts(void *graph, float seconds, int detail) {
    float time = 0;
    uint64_t scratch = 0;
    ((void (*)(void *, float, int, float *, uint64_t *, int))(game_image + 0x16fc3a0))(graph, seconds, detail,
                                                                                       &time, &scratch, 1);
}

static void apply_parts(unsigned target) {
    unsigned changed = parts.current ^ target;
    if (!changed) return;
#ifdef FH2_TWEAKS_TEST
    if (parts.page == &parts) {
        parts.current = target;
        return;
    }
#endif
    unsigned char *car = parts_car();
    if (!car) return;
    unsigned char *a = parts.preview == 1 ? car : part_ptr(car, 0x4d40), *g = parts.graph;
    if (car == parts.car && a && g && part_ptr(a, 0x1c8) == g && !*(void **)(a + 0x48) &&
        *(void **)(g + 0xf0)) {
        unsigned detail = *(unsigned *)(g + 0x10);
        int animated = *(int *)(a + 0x14) != -1;
        void *context = ((void *(*)(void))(game_image + 0x1da580))();
        AnimationDetail set_detail = (AnimationDetail)(game_image + 0x16fbe90);
        set_detail(g, 0);
        step_parts(g, 0.016f, animated);
        for (unsigned i = 0; i < PART_COUNT; i++) {
            if (!(changed & (1u << i))) continue;
            PartEvents *e = &events[i];
            ((AnimationEvent)(game_image + 0x16fb540))(g, (target & (1u << i)) ? e->open : e->close);
        }
        // Consume the event, pass the longest roof clip, then resolve the end state.
        step_parts(g, 0.016f, animated);
        step_parts(g, 30.0f, animated);
        step_parts(g, 0.016f, animated);
        ((void (*)(void *, float, void *, int))(game_image + 0x1702fb0))(a, 0.0f, context, 1);
        ((void (*)(void *))(game_image + 0x1703180))(a);
        if (detail) set_detail(g, detail);
        parts.current = target;
        if (parts.visible) photo_environment_invalidate(parts.page);
    }
    if (!parts.preview) autodrive_game_release_car(car);
}

void photo_parts_end(void *page) {
    if (parts.page != page) return;
    if (parts.preview && !parts.available)
        log_append(parts.graph ? "SHOWROOM: No supported part events.\r\n"
                               : "SHOWROOM: No parts animation graph.\r\n");
    parts.visible = 0;
    apply_parts(parts.initial);
    photo_lod_finish();
    if (parts.meet_car) autodrive_game_release_car(parts.meet_car);
    parts = (__typeof__(parts)){0};
}

unsigned char photo_parts_flag(unsigned index) {
    if (!index) return parts.visible;
    if (index == 1) return parts.prompt;
    index -= 1;
    unsigned row = (index - 1) / 3, bit = 1u << row;
    switch ((index - 1) % 3) {
    case 0:
        return !!(parts.available & bit);
    case 1:
        return row == parts.cursor;
    default:
        return !!(parts.current & bit);
    }
}

int photo_parts_blocked(void) {
    return parts.visible || parts.consuming;
}

static int parts_buttons(void *page, unsigned buttons, int state);

int photo_parts_input(void *page) {
    if (page != parts.page) return 0;
    if (!parts.preview) {
        int focused = world_focus(page);
        if (focused != parts.focused) {
            parts.visible = 0;
            apply_parts(parts.initial);
            photo_lod_finish();
            parts = (__typeof__(parts)){.page = page,
                                        .focused = focused,
                                        .previous = 0xffff,
                                        .cursor = PART_COUNT,
                                        .retry_until = clock_milliseconds() + 3000};
            photo_parts_refresh(page);
        }
        if (!focused) return 0;
    }
    photo_lod_tick();
    if (!parts.available) {
        uint64_t now = clock_milliseconds();
        if (now < parts.next_scan || (parts.preview != 1 && now > parts.retry_until)) return 0;
        parts.next_scan = now + (now > parts.retry_until ? 1000 : 200);
        discover_photo_parts();
        if (!parts.available) return 0;
        parts.prompt = *(int *)((unsigned char *)page + 0x1194) == 0;
        photo_parts_refresh(page);
    }
    void *controller;
    unsigned short buttons;
    if (autodrive_game_buttons(&controller, &buttons) || !autodrive_game_window_focused()) {
        parts.previous = 0xffff;
        return parts.visible;
    }
    float y = 0;
    memory_read((unsigned char *)controller + 0xa4, &y, sizeof(y));
    if (y > 0.55f)
        parts.stick = 1;
    else if (y < -0.55f)
        parts.stick = 2;
    else if (y > -0.32f && y < 0.32f)
        parts.stick = 0;
    if (!(buttons & 3)) buttons |= parts.stick;
    return parts_buttons(page, buttons, *(int *)((unsigned char *)page + 0x1194));
}

static int parts_buttons(void *page, unsigned buttons, int state) {
    unsigned pressed = buttons & ~parts.previous;
    parts.previous = buttons;
    if (parts.consuming && !(buttons & 0x2083)) parts.consuming = 0;
    if (parts.prompt != (state == 0)) {
        parts.prompt = state == 0;
        photo_parts_refresh(page);
    }
    if (parts.visible && (buttons & 3)) {
        uint64_t now = clock_milliseconds();
        if (pressed & 3)
            parts.repeat = now + 350;
        else if (now >= parts.repeat) {
            pressed |= buttons & 3;
            parts.repeat = now + 115;
        }
    } else
        parts.repeat = 0;
    if (state != 0) {
        if (parts.visible) {
            parts.visible = 0;
            photo_parts_refresh(page);
        }
        return 0;
    }
    if (!parts.visible) {
        if (!(pressed & 0x80)) return 0;
        parts.visible = 1;
        parts_sound(PART_SOUND("Open"));
        parts.repeat = clock_milliseconds() + 350;
    } else if (pressed & 0x2080) {
        parts.visible = 0;
        parts.consuming = 1;
        parts_sound(PART_SOUND("Close"));
    } else if (pressed & 3) {
        unsigned old = parts.cursor;
        unsigned step = pressed & 1 ? PART_COUNT - 1 : 1;
        do {
            parts.cursor = (parts.cursor + step) % PART_COUNT;
        } while (!(parts.available & (1u << parts.cursor)));
        if (old != parts.cursor) parts_sound(PART_SOUND("Move"));
    } else if (pressed & 0x5000) {
        apply_parts(pressed & 0x4000 ? parts.initial : parts.current ^ (1u << parts.cursor));
        parts_sound("/Master/UI/Generic/HZ2_SFX_UI_Generic_Select_01");
    } else
        return 1;
    photo_parts_refresh(page);
    return 1;
}

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) int Fh2TestPartsOwner(unsigned char *target, unsigned char *local) {
    return local_target(target, local);
}
__declspec(dllexport) unsigned Fh2TestPartsInput(unsigned buttons, unsigned state) {
    if (buttons == 0x10000) {
        parts = (__typeof__(parts)){.page = &parts, .available = 65, .initial = 64, .current = 64};
        return 0;
    }
    if (buttons == 0x20000) {
        photo_parts_end(&parts);
        return !parts.page;
    }
    parts_buttons(&parts, buttons, state);
    return parts.current | (parts.cursor << 20) | (parts.visible << 28) | (parts.consuming << 29);
}
#endif
