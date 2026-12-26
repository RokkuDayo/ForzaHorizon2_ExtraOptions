#include "fh2ff/fh2ff_internal.h"

/* Garage Photo Mode: View (the Back button) takes Photo Mode in the garage once you've picked a car, as Extra Options'
   (fh2/showroom_photo.c, its stateflow edit in fh2/garage.c) does in FH2's car view, at Fast & Furious's sites. The car
   stays in the garage and Photo Mode's camera looks round it; B goes back to the page. Fast & Furious's garage shows the
   car on InWorldCarSelectConfirm (garage.xml's ui_screens.show_in_world_car_select_confirm); FH2's car view, pause-menu
   car view and paint screen, which Extra Options does, aren't in it.

    - The flow: ui_screens.xml (the platform's own copy, so it's edited as the game reads it: CXML4Resource's parse,
      its vtable slot game+0x2F0D330, game+0x1405900; the resource's name +0xB8, its text +0xE0 and length +0xE8) gets
      Extra Options' edit for that state: show_in_world_car_select_confirm becomes _fh2_<name>, with a _fh2_photo
      transition on its page, and a show_<name> of ours around it goes from that transition to free look on,
      ui_screens.show_photo_mode, free look off and back to the page. Its hook goes in straight after skip_intro's
      (fh2ff_garage_photo_flow): the game reads the file a few seconds after its code is up.
    - The transition: a page takes the transitions registered for its class and the classes it's made from
      (States::ShowUIScreen's constructor, game+0x2498C0, as the flow is read), so _fh2_photo is registered before the
      parse, for CarViewBase (SceneTransition<CarViewBase>, game+0xCE2360), which InWorldCarSelectConfirm is made from.
      Not for InWorldCarSelectConfirm as well: the name twice on its page, and it didn't take it. (The constructor was
      found by the vtable it installs: they're all the same instructions, and the exes' function pairing gave
      ControllerOptions' for CarViewBase's.)
    - The button: the page's set-up and update (game+0x2E3CC40 / 0x2E3CC80) put "Take photo" (HelpButtons 0x8A64) on
      the help bar's View slot (game+0xD44610 the help bar, game+0xB39A50 its label), and View pressed queues the
      _fh2_photo event on the page's behaviour (game+0x1449ED0). The pad's read whether or not the game's window has
      the focus (NoPause feeds it the pad in the background).
    - Photo Mode: its start (PhotoModeScene's slot game+0x2E5DB58, shared with photo mode) sets the page's
      showroom flag (+0x11C9) when the camera is the garage's (CUICarTargetCamera); its source camera (the call at
      game+0xDCD162) stays the garage's orbit camera. The camera (CUIPhotoModeCamera's update, slot game+0x2D99DE8)
      takes the pad's sticks (UICamFree's integration, slot game+0x2D99860, game+0x1065240), keeps its pitch (slot
      game+0x2D99AC0), and skips the world's collision and height pass (the call at game+0xADD3B0), which has no
      world to work with in the garage. The renderer's world camera, dynamic and track effects (CRenderThread,
      RenderThreadBase and RenderThread11, slots +0xD0, +0xD8, +0xE0) are skipped for the main view while it's on.

   Fast & Furious's camera effects free their by-value argument with game+0x2CDCC0, where FH2 frees two strings inline.

   FH2FF_ExtraOptions.ini [GaragePhoto]: On=1. */

/* ---- Fast & Furious's sites ---- */
enum {
    XML_PARSE_SLOT = 0x2F0D330, XML_PARSE = 0x1405900, ALLOCATE = 0x3286D0, FREE = 0x322A70,
    /* SceneTransition<T>'s constructors, each found by the vtable it installs (RTTI): they're all the same
       instructions, so the exes' function pairing can't tell them apart (it paired FH2's CarViewBase one with
       ControllerOptions'). CarViewBase's covers InWorldCarSelectConfirm (pages take their classes' transitions up the
       chain): one of InWorldCarSelectConfirm's own as well made the name twice on its page, and the page didn't take it. */
    TRANSITION_CAR_VIEW_BASE = 0xCE2360,
    FIRE_EVENT = 0x1449ED0,
    HELP_BAR = 0xD44610, HELP_BUTTON = 0xB643E0, PROPERTY = 0x1608370, ATTACHED_PROPERTY = 0x354ED60,
    KEY_PROPERTY = 0xB68300, LABEL_PROPERTY = 0x354ED38, SET_LABEL = 0xB39A50, LOCALIZED = 0x1260550,
    MAKE_STRING = 0x1425A40, RELEASE = 0x25ED30,
    TAKE_PHOTO = 0x8A64, /* HelpButtons IDS_TakePhoto, the same id in FH2 */
    VIEW_SLOT = 5,       /* the help bar's View button */
    SCENE_START_SLOT = 0x2E5DB58, SCENE_END_SLOT = 0x2E5DBC8,
    CAMERAS = 0x3550558, CAR_TARGET_CAMERA = 0x2D99BE0, PHOTO_CAMERA = 0x2D99DE0,
    SOURCE_CALL = 0xDCD162, SOURCE_CALLEE = 0xDC4440, ORBIT_SOURCE = 0x2BB0B0,
    CAMERA_UPDATE_SLOT = 0x2D99DE8, CAMERA_UPDATE = 0xADD370,
    INTEGRATE_SLOT = 0x2D99860, INTEGRATE = 0x1062960, READ_CAMERA_INPUT = 0x1065240, STICK_RATE = 0x1E23B58,
    PITCH_SLOT = 0x2D99AC0, PITCH = 0x39CCF0,
    RESTRICT_CALL = 0xADD3B0, RESTRICT = 0xADACD0,
    INPUTS = 0x36C6FD8, INPUTS_VTABLE = 0x2EC25D8, CURRENT_INPUT = 0xB8A8,
    VIEW_BUTTON = 0x0020, /* XInput's BACK */
    CAMERA_EFFECTS = 0xFB6950, DYNAMIC_EFFECTS = 0xFB6B50, TRACK_EFFECTS = 0xFDA5F0,
    CAMERA_EFFECTS_FREE = 0x2CDCC0, DYNAMIC_EFFECTS_FREE = 0x2CC9F0,
    PAGE_INIT_SLOT = 0x2E3CC40, PAGE_INIT = 0xD4F2C0, PAGE_UPDATE_SLOT = 0x2E3CC80, PAGE_UPDATE = 0xCF2A50 /* InWorldCarSelectConfirm */
};
/* CRenderThread, RenderThreadBase, RenderThread11 */
static const unsigned render_vtables[3] = {0x2CA4AE8, 0x2EB4A80, 0x2EB50D0};

typedef struct {
    char text[16];
    size_t size, capacity;
} GameString;

static int g_ready;                  /* every hook is in: set at the end of start() */
static volatile LONG g_flow_ready;   /* ui_screens.xml has the garage's Photo Mode */
static volatile LONG g_active;       /* Photo Mode from a garage page, with its camera */
static volatile LONG g_requested;
static void *g_photo_page;
static void *g_updating; /* the photo camera in its update (the UI thread) */

/* ---- ui_screens.xml ---- */
#define GARAGE_PHOTO_FLOW(name, exits, routes) \
    "<state id=\"" name "\">" \
    "<entry target=\"_preview\" />" exits \
    "<parameter id=\"free_look_on\" type=\"state\" value=\"global.dummy_state\" />" \
    "<parameter id=\"free_look_off\" type=\"state\" value=\"global.dummy_state\" />" \
    "<node id=\"_preview\" state=\"_fh2_" name "\" free_look_on=\"{free_look_on}\" free_look_off=\"{free_look_off}\">" \
    routes "<exit target=\".exit\" /><exit id=\"_fh2_photo\" target=\"_orbit\" /></node>" \
    "<node id=\"_orbit\" state=\"{free_look_on}\" />" \
    "<node state=\"global.wait_for_next_frame\" />" \
    "<node id=\"_photo\" state=\"ui_screens.show_photo_mode\"><exit id=\"back\" target=\"_restore_camera\" /></node>" \
    "<node id=\"_restore_camera\" state=\"{free_look_off}\"><exit target=\"_preview\" /></node></state>"

#define EDIT_STATE "show_in_world_car_select_confirm"
#define EDIT_BEHAVIOR "UIPageInWorldCarSelectConfirm"

static const char flows[] = GARAGE_PHOTO_FLOW(EDIT_STATE, "<exit id=\"select_car\" /><exit id=\"back\" />",
                                              "<exit id=\"select_car\" target=\".select_car\" /><exit id=\"back\" target=\".back\" />");
#undef GARAGE_PHOTO_FLOW

#define NOT_FOUND ((size_t)-1)

/* The first place of `what` in text[from, to), or NOT_FOUND. */
static size_t find_in(const char *text, size_t length, const char *what, size_t from, size_t to) {
    size_t size = text_length(what);
    if (to > length) to = length;
    if (size == 0 || to < size) return NOT_FOUND;
    for (size_t at = from; at + size <= to; ++at)
        if (memory_equal(text + at, what, size)) return at;
    return NOT_FOUND;
}

/* The only place of `what` that starts at `from` or after and ends by `to`, or NOT_FOUND (none, or two). The first is
   found in the whole text, as the C++ find did: one before `to` that starts earlier than `from` doesn't count. */
static size_t find_unique_in(const char *text, size_t length, const char *what, size_t from, size_t to) {
    size_t size = text_length(what);
    size_t at = find_in(text, length, what, from, length);
    if (at == NOT_FOUND || at + size > to) return NOT_FOUND;
    size_t again = find_in(text, length, what, at + 1, length);
    return again != NOT_FOUND && again + size <= to ? NOT_FOUND : at;
}

typedef struct {
    char *data;
    size_t size, capacity;
} Text;

/* Appends `size` bytes; 0 when it doesn't fit. */
static int text_append(Text *to, const char *from, size_t size) {
    if (to->size + size > to->capacity) return 0;
    memory_copy(to->data + to->size, from, size);
    to->size += size;
    return 1;
}
static int text_append_text(Text *to, const char *from) { return text_append(to, from, text_length(from)); }

/* Extra Options' edit: the page's state renamed _fh2_<name> (its edits from its end back, so each one's place stays
   good), then the show_<name> state of ours, at the end. `from` is the text, `to` the buffer it's built in (its
   capacity is room enough); 0: not as expected, or already edited. */
static int edit_flow(const char *x, size_t length, Text *to) {
    static const char entry[] = "<entry target=\".\" />";
    static const char transition[] = "<transition id=\"_fh2_photo\" target=\"._fh2_photo\" />";
    static const char state[] = "<state id=\"" EDIT_STATE "\">";
    static const char open[] = "<behavior id=\"" EDIT_BEHAVIOR "\">";
    static const char reloading[] = "<behavior id=\"" EDIT_BEHAVIOR "\" force_reload=\"true\">";
    static const char renamed[] = "<state id=\"_fh2_" EDIT_STATE "\"><entry target=\".\" /><exit id=\"_fh2_photo\" />";
    if (find_in(x, length, "_fh2_photo", 0, length) != NOT_FOUND) return 0;
    size_t start = find_unique_in(x, length, state, 0, length);
    if (start == NOT_FOUND) return 0;
    size_t end = find_in(x, length, "</state>", start, length);
    if (end == NOT_FOUND) return 0;
    size_t behavior = find_unique_in(x, length, open, start, end);
    if (behavior == NOT_FOUND) return 0;
    size_t close = find_in(x, length, "</behavior>", behavior, length);
    if (close == NOT_FOUND || close > end) return 0;
    size_t at = find_unique_in(x, length, entry, start, behavior);
    if (at == NOT_FOUND) return 0;
    size_t entry_end = at + sizeof entry - 1, open_size = sizeof open - 1;
    /* the stategroup is looked for in the text after the page's edits: they don't touch it, but the C++ looked there */
    size_t group = find_unique_in(x, length, "</stategroup>", 0, length);
    if (group == NOT_FOUND) return 0;
    /* the pieces, in order: the text up to the state's start, the renamed state, up to the behavior, its reloading
       form, up to the close, the transition, the rest up to the stategroup's close, the flow, the rest */
    to->size = 0;
    if (!text_append(to, x, start) || !text_append_text(to, renamed) || !text_append(to, x + entry_end, behavior - entry_end) ||
        !text_append_text(to, reloading) || !text_append(to, x + behavior + open_size, close - (behavior + open_size)) ||
        !text_append_text(to, transition))
        return 0;
    /* what's after the close: the stategroup's place is in the original text, so up to it, the flow, the rest */
    if (group < close) return 0;
    if (!text_append(to, x + close, group - close) || !text_append(to, flows, sizeof flows - 1) ||
        !text_append(to, x + group, length - group))
        return 0;
    return 1;
}

static int is_ui_screens(const unsigned char *resource) {
    static const char name_text[] = "ui_screens.xml";
    const GameString *name = (const GameString *)(resource + 0xB8);
    if (!name->size || name->size > 4096 || name->capacity < name->size) return 0;
    const char *text = name->capacity >= 16 ? *(const char *const *)name->text : name->text;
    if (!text) return 0;
    size_t base = 0;
    for (size_t i = 0; i < name->size; ++i)
        if (text[i] == '/' || text[i] == '\\') base = i + 1;
    if (name->size - base != sizeof name_text - 1) return 0;
    for (size_t i = 0; i < sizeof name_text - 1; ++i) {
        char c = text[base + i];
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (c != name_text[i]) return 0;
    }
    return 1;
}

/* The SceneTransitions the pages look _fh2_photo up in, made once and kept: their constructors add them to the
   pages' lists. (vtable, flags, a std::string, the mode at +0x30.) */
static unsigned char g_transition[0x40] __attribute__((aligned(16)));
static int g_registered;

static int edit_resource(unsigned char *resource) {
    char **text = (char **)(resource + 0xE0);
    unsigned *length = (unsigned *)(resource + 0xE8);
    if (!*text || !*length || *length > (64u << 20)) return 0;
    /* the edit is built in a scratch buffer: the text, the page's edits and the flow, with room to spare */
    size_t capacity = (size_t)*length + 1024 + sizeof flows;
    Text built = {(char *)HeapAlloc(GetProcessHeap(), 0, capacity), 0, capacity};
    if (!built.data) return 0;
    int ok = edit_flow(*text, *length, &built);
    char *copy = NULL;
    if (ok) {
        copy = ((char *(*)(size_t))(fh2ff_game + ALLOCATE))(built.size + 1);
        if (copy) {
            memory_copy(copy, built.data, built.size);
            copy[built.size] = 0;
            ((void (*)(void *))(fh2ff_game + FREE))(*text);
            *text = copy;
            *length = (unsigned)built.size;
        }
    }
    HeapFree(GetProcessHeap(), 0, built.data);
    return ok && copy != NULL;
}

typedef unsigned char (*ParseFn)(void *resource);
static ParseFn g_parse;
static unsigned char on_parse(void *resource) {
    int ours = 0, edited = 0;
    __try {
        ours = is_ui_screens((unsigned char *)resource);
        if (ours) edited = edit_resource((unsigned char *)resource);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        edited = 0;
    }
    /* The transition's registered before the parse: the pages' <transition>s are looked up as it reads them. */
    if (edited && !g_registered) {
        ((void *(*)(void *, const char *))(fh2ff_game + TRANSITION_CAR_VIEW_BASE))(g_transition, "_fh2_photo");
        g_registered = 1;
    }
    unsigned char r = g_parse(resource);
    if (!ours) return r;
    g_flow_ready = r && edited;
    fh2ff_log(g_flow_ready ? "garage photo: ui_screens.xml has the garage's Photo Mode.\r\n"
                        : "garage photo: ui_screens.xml isn't as expected; View doesn't take photos in the garage.\r\n");
    return r;
}

/* ---- the pages ---- */
static int can_take_photo(unsigned char *page) {
    unsigned char *behavior = *(unsigned char **)(page + 0x310);
    return g_ready && g_flow_ready && behavior && !*(void **)(page + 0x2A0) && behavior[0x78];
}

static void release_value(void *v) {
    if (v && InterlockedDecrement((volatile LONG *)((unsigned char *)v + 0x10)) == 0) ((void (*)(void *))(fh2ff_game + RELEASE))(v);
}

static void *property(void *object, void *which) {
    void *value = NULL;
    if (which) ((void **(*)(void *, void **, void *))(fh2ff_game + PROPERTY))(object, &value, which);
    return value;
}

/* The help bar keeps its XAML's buttons with their labels cleared, so a button there isn't one that shows. */
static int prompt_shown(void *bar) {
    void *button = ((void *(*)(void *, int))(fh2ff_game + HELP_BUTTON))(bar, VIEW_SLOT);
    if (!button) return 0;
    void *attached = property(button, *(void **)(fh2ff_game + ATTACHED_PROPERTY));
    int from_xaml = attached && ((unsigned char *)attached)[0x28];
    release_value(attached);
    void *which = from_xaml ? ((void *(*)(int))(fh2ff_game + KEY_PROPERTY))(VIEW_SLOT) : *(void **)(fh2ff_game + LABEL_PROPERTY);
    void *label = property(from_xaml ? bar : button, which);
    const wchar_t *text = label ? *(const wchar_t **)((unsigned char *)label + 0x28) : NULL;
    int shown = text && *text;
    release_value(label);
    return shown;
}

static void add_prompt(void *page) {
    void *bar = ((void *(*)(void *))(fh2ff_game + HELP_BAR))(page);
    if (!bar || prompt_shown(bar)) return;
    void *localized = NULL, *label = NULL;
    ((void **(*)(void **, const char *, unsigned))(fh2ff_game + LOCALIZED))(&localized, "HelpButtons", TAKE_PHOTO);
    if (!localized) return;
    void **vt = *(void ***)localized;
    const wchar_t *text = ((const wchar_t *(*)(void *))vt[7])(localized);
    if (text && *text) ((void **(*)(void **, const wchar_t *))(fh2ff_game + MAKE_STRING))(&label, text);
    ((void (*)(void *))vt[3])(localized);
    if (label) ((void (*)(void *, int, void **))(fh2ff_game + SET_LABEL))(bar, VIEW_SLOT, &label); /* takes the label */
}

/* The current player's pad: its buttons, or 0 with none. */
static int pad(void **controller, unsigned short *buttons) {
    *controller = NULL;
    *buttons = 0;
    unsigned char *all = *(unsigned char **)(fh2ff_game + INPUTS);
    if (!all || *(void **)all != fh2ff_game + INPUTS_VTABLE) return 0;
    unsigned char *input = *(unsigned char **)(all + CURRENT_INPUT);
    if (!input || input[4] != 1) return 0;
    *controller = input;
    *buttons = *(unsigned short *)(input + 0xC0);
    return 1;
}

typedef struct {
    void *page, *controller;
    int down;
} Held;
static Held g_held;

static void enter_photo(void *page) {
    GameString event = {"_fh2_photo", 10, 15};
    InterlockedExchange(&g_requested, 1);
    ((void (*)(void *, const GameString *))(fh2ff_game + FIRE_EVENT))(page, &event);
    fh2ff_log("garage photo: Photo Mode.\r\n");
}

/* For mods (GetProcAddress on Extra Options' winmm.dll): this Photo Mode from the garage's car page (`page`, the
   InWorldCarSelectConfirm page a mod has from its update), 1 if it's on its way; and whether Photo Mode from a garage
   page is on (a mod taking photos from a camera of its own on that page, say). */
__declspec(dllexport) int FH2FFGaragePhotoStart(void *page);
__declspec(dllexport) int FH2FFGaragePhotoActive(void);
__declspec(dllexport) int FH2FFGaragePhotoStart(void *page) {
    int started = 0;
    __try {
        if (page && can_take_photo((unsigned char *)page)) enter_photo(page), started = 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        started = 0;
    }
    return started;
}
__declspec(dllexport) int FH2FFGaragePhotoActive(void) { return g_active != 0; }

/* View pressed (not held from before) on the same page, with the same pad. (Not only in the game's window, as Extra
   Options': NoPause feeds the pad to the game while it's in the background.) */
static void read_view(void *page, int first) {
    void *controller = NULL;
    unsigned short buttons = 0;
    int have = pad(&controller, &buttons);
    int down = !have || (buttons & VIEW_BUTTON);
    Held was = g_held;
    g_held.page = page;
    g_held.controller = controller;
    g_held.down = down;
    if (first || !down || was.down) return;
    if (!have || was.page != page || was.controller != controller) {
        fh2ff_log("garage photo: View on the garage's car select, but the pad isn't readable.\r\n");
        fh2ff_log_int("garage photo: have ", have);
        fh2ff_log_int("garage photo: same page ", was.page == page);
        fh2ff_log_int("garage photo: same pad ", was.controller == controller);
        return;
    }
    if (can_take_photo((unsigned char *)page)) enter_photo(page);
    else fh2ff_log("garage photo: View on the garage's car select, but the page can't take Photo Mode now.\r\n");
}

typedef void (*PageFn)(void *page);
static PageFn g_init, g_update;

static void on_init(void *page) {
    InterlockedExchange(&g_requested, 0);
    g_init(page);
    __try {
        read_view(page, 1);
        if (g_ready && g_flow_ready) add_prompt(page);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}
static void on_update(void *page) {
    g_update(page);
    __try {
        if (can_take_photo((unsigned char *)page)) add_prompt(page);
        read_view(page, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

/* ---- Photo Mode ---- */
static unsigned char *current_camera(void) {
    unsigned char *cameras = *(unsigned char **)(fh2ff_game + CAMERAS);
    return cameras ? *(unsigned char **)(cameras + 8) : NULL;
}

typedef void *(*SceneFn)(void *scene, void *a, void *b, void *c);
static SceneFn g_scene_start, g_scene_end;
static void *on_scene_start(void *scene, void *a, void *b, void *c) {
    LONG requested = InterlockedExchange(&g_requested, 0);
    if (g_photo_page == scene) {
        g_active = 0;
        g_photo_page = NULL;
    }
    void *r = g_scene_start(scene, a, b, c);
    if (requested) {
        __try {
            unsigned char *camera = current_camera();
            if (camera && *(void **)camera == fh2ff_game + CAR_TARGET_CAMERA) {
                ((unsigned char *)scene)[0x11C9] = 1; /* the showroom's Photo Mode */
                g_photo_page = scene;
                g_active = 1;
            } else {
                fh2ff_log("garage photo: the garage's camera isn't the one in use; Photo Mode as in free roam.\r\n");
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
    return r;
}
static void *on_scene_end(void *scene, void *a, void *b, void *c) {
    if (g_photo_page == scene) {
        g_active = 0;
        g_photo_page = NULL;
    }
    return g_scene_end(scene, a, b, c);
}

/* Photo Mode starts from the orbit camera in use, the garage's, not the world's. */
typedef void *(*SourceFn)(void *cameras, void **out);
static SourceFn g_source;
static void *on_source(void *cameras, void **out) {
    unsigned char *camera = current_camera();
    if (camera && *(void **)camera == fh2ff_game + CAR_TARGET_CAMERA) return ((SourceFn)(fh2ff_game + ORBIT_SOURCE))(cameras, out);
    return g_source(cameras, out);
}

typedef void (*CameraUpdateFn)(void *camera, float elapsed);
static CameraUpdateFn g_camera_update;
static void on_camera_update(void *camera, float elapsed) {
    void *previous = g_updating;
    if (current_camera() == camera) {
        unsigned char *c = (unsigned char *)camera;
        c[0x89] = c[0x88];
        g_updating = camera;
    }
    g_camera_update(camera, elapsed);
    g_updating = previous;
}

/* The sticks, read as the menu's input allows: a copy of the pad with the camera's own input permission. */
typedef struct {
    void *proxy, **blocks;
    size_t capacity, start, count;
} Contexts;

static void read_camera_input(unsigned char *inner) {
    void *controller = NULL;
    unsigned short buttons = 0;
    if (!pad(&controller, &buttons) || *(void **)(inner + 0x10) != controller) return;
    unsigned char snapshot[0xD0] __attribute__((aligned(16)));
    Contexts *contexts = (Contexts *)(snapshot + 0x38);
    unsigned permissions[2] = {0, 1u << (inner[0x22D] ? 2 : 1)};
    void *block = permissions;
    void *owner = contexts;
    memory_copy(snapshot, controller, sizeof snapshot);
    contexts->proxy = &owner;
    contexts->blocks = &block;
    contexts->capacity = 1;
    contexts->start = 0;
    contexts->count = 1;
    *(void **)(inner + 0x10) = snapshot;
    ((void (*)(void *))(fh2ff_game + READ_CAMERA_INPUT))(inner);
    *(void **)(inner + 0x10) = controller;
    inner[0x112] = 1;
}

typedef void (*IntegrateFn)(void *inner, float elapsed, unsigned char mode, unsigned char flags);
static IntegrateFn g_integrate;
static void on_integrate(void *inner, float elapsed, unsigned char mode, unsigned char flags) {
    unsigned char *camera = current_camera();
    if (g_active && camera && *(void **)camera == fh2ff_game + PHOTO_CAMERA && *(void **)(camera + 0x60) == inner) {
        /* the preview camera is also updated outside Photo Mode's tick: only there */
        if (g_updating != camera || !camera[0x88]) return;
        unsigned char *in = (unsigned char *)inner;
        *(float *)(in + 0x230) = *(float *)(fh2ff_game + STICK_RATE);
        __try {
            read_camera_input(in);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
    g_integrate(inner, elapsed, mode, flags);
}

/* Photo Mode's integration already keeps the pitch within +/-85 degrees; the orbit's clamp after it mustn't undo it. */
typedef void (*PitchFn)(void *inner, float pitch);
static PitchFn g_pitch;
static void on_pitch(void *inner, float pitch) {
    unsigned char *camera = (unsigned char *)g_updating;
    if (camera && g_active && *(void **)(camera + 0x78) == inner) return;
    g_pitch(inner, pitch);
}

/* The world's collision and height pass: the garage has no world for it (it reads the camera's +0xA0, unset there). */
typedef void (*RestrictFn)(void *camera);
static RestrictFn g_restrict;
static void on_restrict(void *camera) {
    if (camera == g_updating && g_active) return;
    g_restrict(camera);
}

/* ---- the renderer's world effects, skipped for the main view ---- */
typedef void (*EffectsFn)(void *renderer, void *effects, unsigned view);
static EffectsFn g_effects[9];
static void skip_effects(int i, void *effects) {
    if (i < 3) ((void (*)(void *))(fh2ff_game + CAMERA_EFFECTS_FREE))(effects); /* the by-value argument's own */
    else if (i < 6) ((void (*)(void *))(fh2ff_game + DYNAMIC_EFFECTS_FREE))(effects);
    else {
        void *p = *(void **)effects;
        if (p) ((void (*)(void *))(*(void ***)p)[3])(p);
    }
}
#define EFFECTS_DETOUR(i) \
    static void on_effects##i(void *renderer, void *effects, unsigned view) { \
        if (view == 0 && g_active) { \
            skip_effects(i, effects); \
            return; \
        } \
        g_effects[i](renderer, effects, view); \
    }
EFFECTS_DETOUR(0) EFFECTS_DETOUR(1) EFFECTS_DETOUR(2) EFFECTS_DETOUR(3) EFFECTS_DETOUR(4)
EFFECTS_DETOUR(5) EFFECTS_DETOUR(6) EFFECTS_DETOUR(7) EFFECTS_DETOUR(8)
static void *const effects_detours[9] = {(void *)on_effects0, (void *)on_effects1, (void *)on_effects2,
                                         (void *)on_effects3, (void *)on_effects4, (void *)on_effects5,
                                         (void *)on_effects6, (void *)on_effects7, (void *)on_effects8};

static int slot_is(unsigned slot, unsigned expect) {
    void *value;
    if (memory_read_pointer(fh2ff_game + slot, &value) && value == fh2ff_game + expect) return 1;
    fh2ff_log_hex("garage photo: the game's code isn't the 27 Jul 2015 exe's; it's off. Slot at game+0x", slot);
    return 0;
}

static int call_is(unsigned at, unsigned target) {
    if (fh2ff_calls(at, target)) return 1;
    fh2ff_log_hex("garage photo: the game's code isn't the 27 Jul 2015 exe's; it's off. Call at game+0x", at);
    return 0;
}

static int start(void) {
    if (!fh2ff_ini_int(L"GaragePhoto", L"On", 1)) return 1;
    /* (PhotoModeScene's start and end aren't checked: photo mode hooks them too; it checks them.) */
    static const unsigned effects[3] = {CAMERA_EFFECTS, DYNAMIC_EFFECTS, TRACK_EFFECTS};
    int ok = slot_is(CAMERA_UPDATE_SLOT, CAMERA_UPDATE) && slot_is(INTEGRATE_SLOT, INTEGRATE) && slot_is(PITCH_SLOT, PITCH) &&
             call_is(SOURCE_CALL, SOURCE_CALLEE) && call_is(RESTRICT_CALL, RESTRICT) &&
             slot_is(PAGE_INIT_SLOT, PAGE_INIT) && slot_is(PAGE_UPDATE_SLOT, PAGE_UPDATE);
    for (int i = 0; i < 9 && ok; ++i) ok = slot_is(render_vtables[i % 3] + 0xD0 + 8 * (i / 3), effects[i / 3]);
    if (!ok) return 0;

    ok = fh2ff_hook_pointer(SCENE_START_SLOT, (void *)on_scene_start, (void **)&g_scene_start) &&
         fh2ff_hook_pointer(SCENE_END_SLOT, (void *)on_scene_end, (void **)&g_scene_end) &&
         fh2ff_hook_pointer(CAMERA_UPDATE_SLOT, (void *)on_camera_update, (void **)&g_camera_update) &&
         fh2ff_hook_pointer(INTEGRATE_SLOT, (void *)on_integrate, (void **)&g_integrate) &&
         fh2ff_hook_pointer(PITCH_SLOT, (void *)on_pitch, (void **)&g_pitch) &&
         fh2ff_hook_call(SOURCE_CALL, (void *)on_source, (void **)&g_source) &&
         fh2ff_hook_call(RESTRICT_CALL, (void *)on_restrict, (void **)&g_restrict) &&
         fh2ff_hook_pointer(PAGE_INIT_SLOT, (void *)on_init, (void **)&g_init) &&
         fh2ff_hook_pointer(PAGE_UPDATE_SLOT, (void *)on_update, (void **)&g_update);
    for (int i = 0; i < 9 && ok; ++i)
        ok = fh2ff_hook_pointer(render_vtables[i % 3] + 0xD0 + 8 * (i / 3), effects_detours[i], (void **)&g_effects[i]);
    if (!ok) {
        fh2ff_log("garage photo: a hook didn't go in; View doesn't take photos in the garage.\r\n");
        return 0;
    }
    g_ready = 1; /* until now the pages' hooks don't take Photo Mode, so no half-installed state can start it */
    return 1;
}

/* ui_screens.xml is read a few seconds after the game's code is up: its hook goes in first, before the other
   features' hundreds, or the game has read it already. */
static int start_flow(void) {
    if (!fh2ff_ini_int(L"GaragePhoto", L"On", 1)) return 1;
    if (!slot_is(XML_PARSE_SLOT, XML_PARSE)) return 0;
    if (!fh2ff_hook_pointer(XML_PARSE_SLOT, (void *)on_parse, (void **)&g_parse)) {
        fh2ff_log("garage photo: ui_screens.xml's parse didn't hook.\r\n");
        return 0;
    }
    return 1;
}

const Fh2ffFeature fh2ff_garage_photo_flow = {"garage photo's flow", start_flow};
const Fh2ffFeature fh2ff_garage_photo = {"garage photo", start};
