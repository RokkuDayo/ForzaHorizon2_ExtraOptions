#include "fh2ff/internal.h"

/* Return to garage: the pause menu's X becomes "Return to garage" in free roam (it's Help on PC, which does nothing
   useful), as Extra Options' (fh2/return_garage.c) in FH2: X asks Yes / No with the game's own dialog, and Yes closes
   the pause menu and takes you and your car to your garage. Fast & Furious has its own fast travel to the garage (the
   state machine fast_travel_to_garage_state_machine, TargetFlow garage.fast_travel_to_garage_flow, on the
   mission_notifications entity), with its loading screen: that's what's started, so no game file is changed.

    - The prompt: PauseMenuTiled's set-up (its vtable slot game+0x2E5B960, game+0xDE1D00) is hooked; after it, in free
      roam, the footer's third button (game+0xD44610 the footer, game+0xB39A50 its label) reads "Return to garage".
    - X: the footer's Help action (a std::function's call, its vtable slot game+0x2E626D8, game+0xDF7900) is hooked;
      in free roam it shows the game's Yes / No dialog (game+0xD3A850; its title +0x460 and text +0x468; its buttons,
      game+0xC93240 / 0xC93850 with the game's own HelpButtons Yes / No; game+0xE37030, 0xDEF300, 0xDEEE40) instead of
      the help, and anywhere else it's the help as before.
    - Yes: once the dialog has gone (the page's +0x2A0 clear), the pause menu is closed as B closes it (PauseMenuTiled's
      Back, game+0xDD1E60), from its update (slot game+0x2E5B9A0, game+0xDE68B0).
    - The trip: GameStateMachineComponent's activation (its vtable slot game+0x2CE1370, game+0x5A1040) is hooked; the
      component whose TargetFlow (+0xB0) is garage.fast_travel_to_garage_flow is kept by a weak reference (+0x30, to
      +0x28). Once you're driving in free roam again (the simulation running; the event context free roam; not a car
      meet; the game taking driving input; its location activation not blocked, game+0x9E2D90; the flow not running,
      game+0x5A1830), the flow is started with game+0x5ABC10(component), from the car's update (slot game+0x2C9CAB0).

   FH2FF_ExtraOptions.ini [ReturnGarage]: On=1. */

enum {
    ACTIVATE_SLOT = 0x2ce1370,
    ACTIVATE = 0x5a1040,
    CAR_UPDATE_SLOT = 0x2c9cab0,
    CAR_UPDATE = 0x2af960,
    PAUSE_INIT_SLOT = 0x2e5b960,
    PAUSE_INIT = 0xde1d00,
    PAUSE_UPDATE_SLOT = 0x2e5b9a0,
    PAUSE_UPDATE = 0xde68b0,
    HELP_SLOT = 0x2e626d8,
    HELP = 0xdf7900,
    START_FLOW = 0x5abc10,
    FLOW_RUNNING = 0x5a1830,
    ACTIVATION_BLOCKED = 0x9e2d90,
    PLAYER_MANAGER = 0x3515e60,
    CONTEXT_HOLDER = 0x352b3b0,
    EVENT_CONTEXT = 0x219530,
    PRESENTATIONS = 0x35b8d08,
    PRESENTATION = 0xfc09c0,
    INPUTS = 0x36c6fd8,
    CURRENT_INPUT = 0xb8a8,
    FOOTER = 0xd44610,
    FOOTER_LABEL = 0xb39a50,
    MAKE_STRING = 0x1425a40,
    RELEASE = 0x25ed30,
    BUTTONS = 0xc93240,
    BUTTON = 0xc93850,
    LOCALIZED = 0x1260550,
    YES_KEY = 0x35b3d98,
    NO_KEY = 0x35b33a4,
    DIALOG = 0xd3a850,
    DIALOG_BUTTONS = 0xe37030,
    DIALOG_KIND = 0xdef300,
    DIALOG_CALLBACK = 0xdeee40,
    DIALOG_CHOSEN = 0xe18610,
    BACK = 0xdd1e60,
    ALLOCATE = 0x3286d0,
    FREE = 0x322a70
};
static const char target_flow[] = "garage.fast_travel_to_garage_flow";
#include "shared/localization.h"
const LocalizedText *fh2ff_photo_text(void);


typedef struct {
    void *object;
    unsigned char *
        counter; /* std::shared_ptr's control block: uses at +8, weak at +0xC; vtable [0] destroy, [1] delete */
} Shared;
typedef struct {
    union {
        char text[16];
        const char *pointer;
    };
    size_t size, capacity;
} GameString;

static SRWLOCK lock = SRWLOCK_INIT;
static Shared location;       /* weak */
static volatile LONG pending; /* the trip, once driving */
static volatile ULONGLONG deadline;
static const char *waiting = "";
/* The dialog and the pause menu's closing (the UI thread) */
static void *asking;  /* the page whose dialog is up */
static void *closing; /* the page to close once the dialog's gone */
static ULONGLONG close_at;

typedef void (*OneFn)(void *self);
typedef unsigned char (*HelpFn)(void *delegate, void *args);
typedef uintptr_t (*CarUpdateFn)(void *car, float dt, float frame_dt, unsigned frame);
static OneFn activate_original, pause_init_original, pause_update_original;
static HelpFn help_original;
static CarUpdateFn car_update_original;

#define FN(type, rva) ((type)(fh2ff_game + (rva)))

static void release_weak(Shared s) {
    if (s.counter && InterlockedDecrement((volatile LONG *)(s.counter + 0xc)) == 0)
        ((void (*)(void *))(*(void ***)s.counter)[1])(s.counter);
}
static void release_strong(Shared s) {
    if (!s.counter) return;
    if (InterlockedDecrement((volatile LONG *)(s.counter + 8)) == 0) {
        ((void (*)(void *))(*(void ***)s.counter)[0])(s.counter);
        release_weak(s);
    }
}
static void release_object(void *o) { /* an AVUI object: its count at +0x10 */
    if (o && InterlockedDecrement((volatile LONG *)((unsigned char *)o + 0x10)) == 0) FN(OneFn, RELEASE)(o);
}
static void *make_string(const wchar_t *text) {
    void *s = NULL;
    FN(void **(*)(void **, const wchar_t *), MAKE_STRING)(&s, text);
    return s;
}

/* ---- the state machine and the trip ---- */
static int is_target(const unsigned char *component) {
    const GameString *flow = (const GameString *)(component + 0xb0);
    if (flow->size != sizeof(target_flow) - 1) return 0;
    const char *text = flow->capacity >= 16 ? flow->pointer : flow->text;
    return memory_equal(text, target_flow, flow->size);
}

static void keep(unsigned char *component) {
    Shared ref;
    memory_copy(&ref, component + 0x30, sizeof(ref));
    if (ref.object != component + 0x28 || !ref.counter) return;
    InterlockedIncrement((volatile LONG *)(ref.counter + 0xc));
    AcquireSRWLockExclusive(&lock);
    Shared previous = location;
    location = ref;
    ReleaseSRWLockExclusive(&lock);
    release_weak(previous);
}

static void on_activate(void *component) {
    activate_original(component);
    __try {
        if (is_target(component)) keep(component);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

static int have_location(void) {
    AcquireSRWLockShared(&lock);
    int have = location.counter && *(volatile LONG *)(location.counter + 8) > 0;
    ReleaseSRWLockShared(&lock);
    return have;
}

static int lock_location(Shared *out) {
    out->object = NULL;
    out->counter = NULL;
    AcquireSRWLockShared(&lock);
    Shared ref = location;
    if (ref.counter) {
        volatile LONG *uses = (volatile LONG *)(ref.counter + 8);
        for (LONG n = InterlockedCompareExchange(uses, 0, 0); n > 0 && n < 0x7fffffff;) {
            LONG seen = InterlockedCompareExchange(uses, n + 1, n);
            if (seen == n) {
                out->object = (unsigned char *)ref.object - 0x28;
                out->counter = ref.counter;
                break;
            }
            n = seen;
        }
    }
    ReleaseSRWLockShared(&lock);
    return out->object != NULL;
}

static int presentation_mode(void) {
    unsigned char *services = *(unsigned char **)(fh2ff_game + PRESENTATIONS);
    unsigned char *presents = services ? *(unsigned char **)(services + 0x50) : NULL;
    if (presents && *(void **)(presents + 8)) {
        Shared p = {NULL, NULL};
        FN(void *(*)(void *, Shared *), PRESENTATION)(presents, &p);
        int mode = p.object ? *(int *)((unsigned char *)p.object + 0x3cc) : -1;
        release_strong(p);
        return mode;
    }
    return -1;
}

/* Free roam (the event context's type 2), not a car meet (presentation 11); `running`: and the simulation not paused. */
int fh2ff_event_context(void) {
    void *holder = *(void **)(fh2ff_game + CONTEXT_HOLDER);
    if (!holder || !*(void **)((unsigned char *)holder + 8)) return -1;
    Shared sh = {NULL, NULL};
    FN(void *(*)(void *, Shared *), EVENT_CONTEXT)(holder, &sh);
    int type = sh.object ? *(int *)((unsigned char *)sh.object + 0x60) : -1;
    release_strong(sh);
    return type;
}

// FH2FF checks spireiestate, not FH2's iestate. Scripted ReturnToGarage
// and Garage are stages 3 and 4. Only Complete (5) allows optional travel.
enum { CAREER_PROLOGUE = 0xaaba60 };
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport)
#endif
int fh2ff_stage_complete(unsigned char *record) {
    unsigned stage;
    return record && memory_read(record + 8, &stage, sizeof(stage)) && stage == 5;
}

static int prologue_complete(void) {
    return fh2ff_stage_complete(FN(unsigned char *(*)(void), CAREER_PROLOGUE)());
}

static int free_roam(int running) {
    if (running) {
        unsigned char *manager = *(unsigned char **)(fh2ff_game + PLAYER_MANAGER);
        unsigned char *sim = manager ? *(unsigned char **)(manager + 0x48) : NULL;
        if (!sim || sim[0x28]) return 0;
    }
    int type = fh2ff_event_context();
    if (type != 2) return 0;
    return presentation_mode() != 11;
}

static int driving_input(void) {
    unsigned char *all = *(unsigned char **)(fh2ff_game + INPUTS);
    unsigned char *input = all ? *(unsigned char **)(all + CURRENT_INPUT) : NULL;
    if (!input) return 0;
    struct {
        void *proxy;
        unsigned char **blocks;
        size_t capacity, start, count;
    } q;
    memory_copy(&q, input + 0x38, sizeof(q));
    if (!q.count || !q.blocks || !q.capacity || q.capacity > 4096 || (q.capacity & (q.capacity - 1)))
        return 0;
    unsigned char *block = q.blocks[(q.start / 2) & (q.capacity - 1)];
    return block && (*(unsigned *)(block + (q.start % 2) * 8 + 4) & 1);
}

static void travel_tick(void) {
    if (GetTickCount64() > deadline) {
        pending = 0;
        fh2ff_log("RETURN TO GARAGE: not done in time (");
        fh2ff_log(waiting);
        fh2ff_log(").\r\n");
        return;
    }
    if (!prologue_complete()) {
        pending = 0;
        return;
    }
    if (!free_roam(1)) {
        waiting = "not driving in free roam";
        return;
    }
    if (!driving_input()) {
        waiting = "the game isn't taking driving input";
        return;
    }
    if (FN(unsigned char (*)(void), ACTIVATION_BLOCKED)()) {
        waiting = "the game's travel is blocked";
        return;
    }
    Shared found;
    if (!lock_location(&found)) {
        waiting = "the garage's travel isn't loaded";
        return;
    }
    pending = 0;
    if (FN(unsigned char (*)(void *), FLOW_RUNNING)(found.object))
        fh2ff_log("RETURN TO GARAGE: already pending.\r\n");
    else if (FN(unsigned char (*)(void *), START_FLOW)(found.object))
        fh2ff_log("RETURN TO GARAGE: requested.\r\n");
    else
        fh2ff_log("RETURN TO GARAGE: request declined.\r\n");
    release_strong(found);
}

uintptr_t fh2ff_garage_car_update(void *car, float dt, float frame_dt, unsigned frame) {
    uintptr_t r = car_update_original(car, dt, frame_dt, frame);
    if (pending) {
        __try {
            travel_tick();
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            pending = 0;
        }
    }
    return r;
}

/* ---- the pause menu ---- */
static int available(void *page) {
    return page && *(void **)((unsigned char *)page + 0x310) && have_location() && free_roam(0) &&
           prologue_complete();
}

static int available_guarded(void *page) {
    __try {
        return available(page);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static void label_footer(void *page) {
    void *footer = FN(void *(*)(void *), FOOTER)(page);
    void *label = make_string(fh2ff_photo_text()->garage_label);
    if (footer && label) {
        FN(void (*)(void *, int, void **), FOOTER_LABEL)(footer, 2, &label); /* takes the label */
        label = NULL;
    }
    release_object(label);
}

static FfHeld return_held;
static void ask_guarded(void *page);
static void on_pause_init(void *page) {
    if (asking != page) asking = NULL;
    if (closing != page) closing = NULL;
    pause_init_original(page);
    fh2ff_pressed(FF_RETURN_GARAGE, &return_held, page, 1);
    if (fh2ff_xbox(FF_RETURN_GARAGE) != 0x4000) return;
    if (!available_guarded(page)) return;
    __try {
        label_footer(page);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

static void on_pause_update(void *page) {
    pause_update_original(page);
    if (fh2ff_pressed(FF_RETURN_GARAGE, &return_held, page, 0) &&
        !*(void **)((unsigned char *)page + 0x2a0) && available_guarded(page))
        ask_guarded(page);
    if (closing != page) return;
    if (GetTickCount64() > close_at + 5000) {
        closing = NULL;
        fh2ff_log("RETURN TO GARAGE: pause exit timed out.\r\n");
        return;
    }
    /* the dialog gone, and a moment for the page to settle */
    if (*(void **)((unsigned char *)page + 0x2a0) || GetTickCount64() < close_at) return;
    closing = NULL;
    if (!available_guarded(page)) return;
    deadline = GetTickCount64() + 15000;
    waiting = "the pause menu is closing";
    pending = 1;
    FN(OneFn, BACK)(page);
}

/* The dialog's answer: a std::function the dialog keeps, called with no arguments when a button's chosen. */
typedef struct {
    void **vtable;
    void *page, *dialog;
} Confirmation;
static void *clone(Confirmation *self, void *to) {
    if (!to) to = FN(void *(*)(size_t), ALLOCATE)(sizeof(*self));
    if (to) memory_copy(to, self, sizeof(*self));
    return to;
}
static void answered(Confirmation *self) {
    if (asking != self->page) return;
    asking = NULL;
    void *button = FN(void *(*)(void *), DIALOG_CHOSEN)(self->dialog);
    if (!button || *(int *)((unsigned char *)button + 0x68) != 0) return; /* 0: Yes */
    closing = self->page;
    close_at = GetTickCount64() + 300;
    fh2ff_log("RETURN TO GARAGE: confirmed.\r\n");
}
static void *type_of(void *self) {
    (void)self;
    return NULL;
}
static void destroy(Confirmation *self, unsigned char free_it) {
    if (free_it) FN(OneFn, FREE)(self);
}
static void *confirmation_vtable[] = {(void *)clone, (void *)clone, (void *)answered, (void *)type_of,
                                      (void *)destroy};
typedef struct {
    Confirmation storage;
    Confirmation *target;
} Function;

static int add_button(void *buttons, int value, unsigned key) {
    void *label = NULL, *button = NULL;
    FN(void **(*)(void **, const char *, unsigned), LOCALIZED)(&label, "HelpButtons",
                                                               *(unsigned *)(fh2ff_game + key));
    if (!label) return 0;
    FN(void **(*)(void **, const int *, void **), BUTTON)(&button, &value, &label);
    ((void (*)(void *))(*(void ***)label)[3])(label);
    if (!button) return 0;
    void *items = *(void **)((unsigned char *)buttons + 0x50);
    int count = *(int *)((unsigned char *)items + 0x30);
    ((void (*)(void *, int, void *))(*(void ***)buttons)[8])(buttons, count, button);
    release_object(button);
    return 1;
}

static void ask(void *page) {
    if (asking || closing || pending) return;
    void *buttons = NULL;
    FN(void **(*)(void **), BUTTONS)(&buttons);
    if (!buttons) return;
    void *dialog = add_button(buttons, 0, YES_KEY) && add_button(buttons, 1, NO_KEY)
                       ? FN(void *(*)(void *), DIALOG)(page)
                       : NULL;
    if (dialog) {
        void **title = (void **)((unsigned char *)dialog + 0x460),
             **body = (void **)((unsigned char *)dialog + 0x468);
        release_object(*title);
        release_object(*body);
        *title = make_string(fh2ff_photo_text()->garage_label);
        *body = make_string(fh2ff_photo_text()->garageConfirm);
        FN(void (*)(void *, void *), DIALOG_BUTTONS)(dialog, (unsigned char *)buttons + 0x38);
        FN(void (*)(void *, int), DIALOG_KIND)(dialog, 5);
        Function f;
        f.storage.vtable = confirmation_vtable;
        f.storage.page = page;
        f.storage.dialog = dialog;
        f.target = &f.storage;
        asking = page;
        FN(void (*)(void *, int, Function *, unsigned char), DIALOG_CALLBACK)(dialog, 0, &f, 1);
    }
    release_object(buttons);
}

static void ask_guarded(void *page) {
    __try {
        ask(page);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        asking = NULL;
        fh2ff_log("RETURN TO GARAGE: dialog failed.\r\n");
    }
}

static unsigned char on_help(void *delegate, void *args) {
    void *page = *(void **)((unsigned char *)delegate + 8);
    if (fh2ff_xbox(FF_RETURN_GARAGE) != 0x4000 || !available_guarded(page))
        return help_original(delegate, args);
    ask_guarded(page);
    return 1;
}

static int start(void) {
    if (!fh2ff_ini_int(L"ReturnGarage", L"On", 1)) return 1;
    if (!fh2ff_calls(0x957c1e, CAREER_PROLOGUE) ||
        !fh2ff_code_is(0x957c23, "\x83\x78\x08\x05\x0f\x94\xc0", 7) ||
        !fh2ff_code_is(CAREER_PROLOGUE, "\x40\x53\x48\x83\xec\x70\x48\xc7\x44\x24\x30\xfe\xff\xff\xff", 15))
        return 0;
    static const struct {
        unsigned slot, expect;
    } slots[] = {{ACTIVATE_SLOT, ACTIVATE},
                 {CAR_UPDATE_SLOT, CAR_UPDATE},
                 {PAUSE_INIT_SLOT, PAUSE_INIT},
                 {PAUSE_UPDATE_SLOT, PAUSE_UPDATE},
                 {HELP_SLOT, HELP}};
    for (unsigned i = 0; i < ARRAY_COUNT(slots); ++i) {
        void *now;
        if (!memory_read_pointer(fh2ff_game + slots[i].slot, &now) || now != fh2ff_game + slots[i].expect) {
            fh2ff_log_hex("RETURN TO GARAGE: the game's code isn't the 27 Jul 2015 exe's; it's off: game+",
                          slots[i].slot);
            return 0;
        }
    }
    if (!fh2ff_hook_pointer(ACTIVATE_SLOT, (void *)on_activate, (void **)&activate_original) ||
        !fh2ff_hook_pointer(CAR_UPDATE_SLOT, (void *)fh2ff_garage_car_update,
                            (void **)&car_update_original) ||
        !fh2ff_hook_pointer(PAUSE_INIT_SLOT, (void *)on_pause_init, (void **)&pause_init_original) ||
        !fh2ff_hook_pointer(PAUSE_UPDATE_SLOT, (void *)on_pause_update, (void **)&pause_update_original) ||
        !fh2ff_hook_pointer(HELP_SLOT, (void *)on_help, (void **)&help_original))
        return 0;
    fh2ff_log("RETURN TO GARAGE: enabled.\r\n");
    return 1;
}

const Fh2ffFeature fh2ff_return_garage = {"return to garage", start};

int fh2ff_can_drive(void *pad) {
    unsigned char *manager = *(unsigned char **)(fh2ff_game + PLAYER_MANAGER);
    unsigned char *sim = manager ? *(unsigned char **)(manager + 0x48) : NULL;
    if (!pad || !sim || sim[0x28] || !driving_input()) return 0;
    int mode = presentation_mode();
    return mode == 3 || mode == 4 || mode == 6 || mode == 9 || mode == 12;
}
