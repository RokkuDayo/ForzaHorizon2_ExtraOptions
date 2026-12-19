/* Adapted from byzyn4ik, Extra Options PR #104. */
#include "fh2/photo_scan.h"
#include "fh2/autodrive_game.h"
#include "shared/logging.h"
#include "shared/support.h"

/* Free roam delegates detection and rewards to PhotoAnalysis. Other flows
   skip that scene, so only those need the native detection and credit callbacks.
   The trigger is the photo mode page's own RB (UI key 0x14) handler, the
   std::function registered by 0xdb4c40 (vtable 0x2e21b80, _Do_call
   0xde8070 -> 0xdb1640). Page state [page+0x1194]: 0 camera, 1 effects
   panel, 2 hidden UI, 3 pre-save. The game uses RB only in states 1
   (cycle vignette) and 3 (watermark position); in 0 and 2 it is unbound
   (empty RB help text, handler returns false). The scan answers RB in
   states 0 and 2 only and leaves the others to the game. */
#define RB_FUNCTOR_SLOT 0x2e21b90u
#define RB_DO_CALL 0xde8070u
#define RB_HANDLER 0xdb1640u
#define PAGE_STATE 0x1194
#define STATE_CAMERA 0
#define STATE_HIDDEN_UI 2
/* The native result: a real photo (A) goes to PreSave (0xdd0990), which
   pushes the PhotoAnalysis scene through 0xddf250 (page): when
   [page+0x1128] is 0 it creates scene kind 5 (0xde06a0 -> 0xda1820,
   PhotoAnalysis), sets its delay and registers the page's "may close"
   check (0xdd0a70: waits only while a capture is pending). PhotoAnalysis
   runs the detection and credit itself (0xdb5b50 -> 0x5dc4d0) and shows the
   game's own result: processing, each new car with its name, the cars
   photographed count, the payment and the next-bonus progress, or no new
   cars. RB calls 0xddf250 directly in the camera view, without PreSave and
   without the capture request (0x32ac90), so no picture is taken or saved
   and the page stays in its camera state. */
#define SHOW_ANALYSIS 0xddf250u
#define PAGE_OTHER_FLOW 0x1128
#define DETECT_CAR 0x5d39c0u
#define CREDIT_CARS 0x5d8a00u
#define PHOTO_ENTITIES 0xcbdcd0u
#define PHOTO_COMPONENT 0xcbdd30u
#define CAR_ENTITIES 0x499930u
#define REGISTRY_COPY 0x5584e0u
#define LOCK_SCENE 0x2dd410u
#define CAMERA_SHARED 0x26ed00u
#define VIEW_TABLE 0xf9e6e0u
#define GAME_FREE 0x31c7b0u
#define GAME_GLOBALS 0x34aba60u
#define ENTITY_REGISTRY 0x34c0f40u
#define PHOTO_COMPONENT_VTABLE 0x2caace0u
/* Help text: the photo mode button-bar update (0xde35c0, run when the page
   is built and when it enters or leaves the Effects panel) sets RB's text
   [page+0x418] to an empty string (call 0x140be20 at 0xde3735) outside the
   Effects panel; other states hide it anyway (FullScreenMode hides the help
   panel, PreSaveMode blanks RB in XAML). That call is routed through an int3
   cave to build the text with 0x140af10 (UI string from a loc string, as for
   every other label there) from a static literal loc string (vtable
   0x2eb0ea0: text +8, freed only when capacity +0x10 is non-zero, references
   +0x14). */
#define RB_TEXT_CALL 0xde3735u
#define RB_TEXT_CAVE 0xdf2f92u
#define EMPTY_UI_STRING 0x140be20u
#define UI_STRING_FROM_LOC 0x140af10u
#define LITERAL_VTABLE 0x2eb0ea0u
#define ENTITY_MAP 0xa0
#define MAX_ENTITIES 4096u
#define DEBOUNCE_MS 400u

typedef struct {
    uint32_t rva;
    unsigned size;
    unsigned char bytes[24];
} Expected;

static const Expected expected[] = {
    /* RB _Do_call: mov edx,[rdx]; add rcx,8; jmp 0xdb1640 */
    {RB_DO_CALL, 11, {0x8b, 0x12, 0x48, 0x83, 0xc1, 0x08, 0xe9, 0xc5, 0x95, 0xfc, 0xff}},
    /* RB handler reads the page state [[rcx]+0x1194] */
    {RB_HANDLER, 18, {0x40, 0x53, 0x48, 0x83, 0xec, 0x20, 0x48, 0x8b, 0xd9, 0x48, 0x8b, 0x09, 0x8b,
                      0x91, 0x94, 0x11, 0x00, 0x00}},
    {DETECT_CAR, 16, {0x48, 0x89, 0x54, 0x24, 0x10, 0x55, 0x56, 0x57, 0x41, 0x56, 0x41, 0x57, 0x48,
                      0x8d, 0xac, 0x24}},
    /* lambda reads CarDetectionSphereRadius [component+0xb0] */
    {0x5d3be2, 8, {0xc5, 0xfa, 0x10, 0x80, 0xb0, 0x00, 0x00, 0x00}},
    {CREDIT_CARS, 16, {0x48, 0x8b, 0xc4, 0x4c, 0x89, 0x40, 0x18, 0x48, 0x89, 0x50, 0x10, 0x55, 0x56,
                       0x57, 0x41, 0x54}},
    /* 0x5dc4d0 builds the closure {r14 camera, rbx component, &ordinals} */
    {0x5dc57b, 16, {0x4c, 0x89, 0x75, 0xbf, 0x48, 0x89, 0x5d, 0xc7, 0x48, 0x8d, 0x45, 0xe7, 0x48, 0x89,
                    0x45, 0xcf}},
    /* its invoker: lea rdx,[rsp+0x20]; add rcx,8; call 0x5d39c0 */
    {0x5ee4f3, 14, {0x48, 0x8d, 0x54, 0x24, 0x20, 0x48, 0x83, 0xc1, 0x08, 0xe8, 0xbf, 0x54, 0xfe,
                    0xff}},
    {PHOTO_ENTITIES, 16, {0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83, 0xec, 0x30, 0x8b, 0x05, 0xa8,
                          0x07, 0x80, 0x02}},
    {PHOTO_COMPONENT, 16, {0x40, 0x53, 0x48, 0x83, 0xec, 0x30, 0x48, 0x83, 0xc1, 0x68, 0x48, 0x8b,
                           0xda, 0xc7, 0x44, 0x24}},
    {CAR_ENTITIES, 16, {0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83, 0xec, 0x30, 0x8b, 0x05, 0x10,
                        0xa1, 0x01, 0x03}},
    {REGISTRY_COPY, 16, {0x40, 0x53, 0x48, 0x83, 0xec, 0x30, 0x33, 0xc0, 0x48, 0x8b, 0xda, 0x48, 0x89,
                         0x02, 0x48, 0x89}},
    {LOCK_SCENE, 16, {0x48, 0x89, 0x54, 0x24, 0x10, 0x57, 0x48, 0x83, 0xec, 0x40, 0x48, 0xc7, 0x44,
                      0x24, 0x28, 0xfe}},
    {CAMERA_SHARED, 16, {0x40, 0x53, 0x48, 0x83, 0xec, 0x30, 0x33, 0xc0, 0x48, 0x8b, 0xda, 0x48, 0x89,
                         0x02, 0x48, 0x89}},
    {VIEW_TABLE, 14, {0x48, 0x8b, 0x81, 0xd0, 0x02, 0x00, 0x00, 0x8b, 0xd2, 0x48, 0x8b, 0x04, 0xd0,
                      0xc3}},
    {GAME_FREE, 13, {0x48, 0x85, 0xc9, 0x74, 0x1d, 0x53, 0x48, 0x83, 0xec, 0x20, 0x48, 0x8b, 0xd9}},
    /* world [[0x34aba60]+0x48]+0x98 and the scene owner [[0x34aba60]+0x50] */
    {0x21dfc0, 5, {0x48, 0x8b, 0x41, 0x48, 0xc3}},
    {0x13f0ec0, 5, {0x48, 0x8b, 0x41, 0x50, 0xc3}},
    {0x2e1520, 8, {0x48, 0x8b, 0x81, 0x98, 0x00, 0x00, 0x00, 0xc3}},
    {UI_STRING_FROM_LOC, 16, {0x48, 0x89, 0x4c, 0x24, 0x08, 0x57, 0x48, 0x83, 0xec, 0x30, 0x48, 0xc7,
                              0x44, 0x24, 0x28, 0xfe}},
    {EMPTY_UI_STRING, 16, {0x40, 0x57, 0x48, 0x83, 0xec, 0x30, 0x48, 0xc7, 0x44, 0x24, 0x28, 0xfe,
                           0xff, 0xff, 0xff, 0x48}},
    /* lea rcx,[rbp-0x21]; call 0x140be20; mov r14,rax; mov rcx,[rbx+0x418] */
    {RB_TEXT_CALL - 4, 18, {0x48, 0x8d, 0x4d, 0xdf, 0xe8, 0xe6, 0x86, 0x62, 0x00, 0x4c, 0x8b, 0xf0,
                            0x48, 0x8b, 0x8b, 0x18, 0x04, 0x00}},
    /* 0xddf250: cmp [rcx+0x1128],0; jne; mov r8d,5 (PhotoAnalysis kind) */
    {SHOW_ANALYSIS, 15, {0x40, 0x57, 0x48, 0x83, 0xec, 0x50, 0x48, 0xc7, 0x44, 0x24, 0x20, 0xfe, 0xff,
                         0xff, 0xff}},
    {SHOW_ANALYSIS + 0x17, 18, {0x83, 0xb9, 0x28, 0x11, 0x00, 0x00, 0x00, 0x0f, 0x85, 0x9d, 0x00,
                                0x00, 0x00, 0x41, 0xb8, 0x05, 0x00, 0x00}},
    /* 0xde06a0: cmp edi,5; jne; call 0xda1820 (create PhotoAnalysis) */
    {0xde06b8, 10, {0x83, 0xff, 0x05, 0x75, 0x07, 0xe8, 0x5e, 0x11, 0xfc, 0xff}},
    /* literal loc string text getter: mov rax,[rcx+8]; ret */
    {0x1d9ca0, 5, {0x48, 0x8b, 0x41, 0x08, 0xc3}},
};

/* Code pointers that must sit in game vtables: {slot rva, target rva}. */
static const uint32_t expected_slots[][2] = {
    {LITERAL_VTABLE, 0x1239e50},
    {LITERAL_VTABLE + 0x10, 0x74afa0},
    {LITERAL_VTABLE + 0x18, 0x7446a0},
    {LITERAL_VTABLE + 0x38, 0x1d9ca0},
};

/* A loc string the game reads like any other but never frees: capacity 0
   keeps its destructor from freeing the text, and the reference count never
   reaches zero. */
typedef struct {
    void *vtable;
    const wchar_t *text;
    uint32_t capacity;
    volatile LONG references;
} LiteralLocString;

static LiteralLocString scan_text = {0, L"Promo Quickshot", 0, 0x10000000};

typedef struct {
    int32_t *begin, *end, *capacity;
} OrdinalVector;

typedef struct {
    GameShared *camera;
    void *component;
    OrdinalVector *ordinals;
} DetectClosure;

typedef unsigned char (*DoCall)(void *functor, int *argument);
typedef unsigned char (*DetectCar)(DetectClosure *closure, GameShared *entity);
typedef OrdinalVector *(*CreditCars)(void *component, OrdinalVector *fresh,
                                     const OrdinalVector *detected);
typedef GameShared *(*SharedQuery)(void *object, GameShared *out);
typedef void *(*ViewCamera)(void *view);
typedef void (*GameFree)(void *memory);
static unsigned char *image;
static ULONGLONG last_scan;
static int faulted;

static void *function(unsigned rva) {
    return image + rva;
}

static int in_text(uintptr_t address) {
    return address >= (uintptr_t)image + 0x1000 && address < (uintptr_t)image + 0x1dcc000;
}

static int has_vtable(const void *object, unsigned rva) {
    void *table;
    return memory_read_pointer(object, &table) && table == image + rva;
}

static void *read_pointer(const void *address) {
    void *value = NULL;
    return memory_read_pointer(address, &value) ? value : NULL;
}

static void free_ordinals(OrdinalVector *vector) {
    if (vector->begin) {
        ((GameFree)function(GAME_FREE))(vector->begin);
    }
    *vector = (OrdinalVector){0};
}

/* ---- entity maps ---- */

/* Calls visit for each value of the entity std::map at collection+0xa0, in
   the order the game's ForEach (0x19070d0) visits them. Stops when visit
   returns 0. */
typedef int (*Visit)(void *context, unsigned char *node);

static void walk_entities(void *collection, Visit visit, void *context) {
    unsigned char *head = read_pointer((unsigned char *)collection + ENTITY_MAP);
    unsigned char *node = head ? read_pointer(head) : NULL;
    unsigned char nil = 1;
    unsigned remaining = MAX_ENTITIES * 2;
    for (unsigned count = 0; node && node != head && count < MAX_ENTITIES; ++count) {
        if (!memory_read(node + 0x19, &nil, 1) || nil || !visit(context, node)) {
            return;
        }
        unsigned char *right = read_pointer(node + 0x10);
        if (right && memory_read(right + 0x19, &nil, 1) && !nil) {
            node = right;
            for (unsigned char *left; (left = read_pointer(node)) &&
                                      memory_read(left + 0x19, &nil, 1) && !nil;) {
                if (!remaining--) return;
                node = left;
            }
        } else {
            unsigned char *parent = read_pointer(node + 8);
            while (parent && memory_read(parent + 0x19, &nil, 1) && !nil &&
                   node == read_pointer(parent + 0x10)) {
                if (!remaining--) return;
                node = parent;
                parent = read_pointer(node + 8);
            }
            node = parent;
        }
    }
}

static int find_component(void *context, unsigned char *node) {
    GameShared *component = context;
    void *entity = read_pointer(node + 0x30);
    if (!entity) {
        return 1;
    }
    GameShared found = {0};
    ((SharedQuery)function(PHOTO_COMPONENT))(entity, &found);
    if (found.object && has_vtable(found.object, PHOTO_COMPONENT_VTABLE)) {
        *component = found;
        return 0;
    }
    autodrive_game_release_shared(&found);
    return 1;
}

static int detect_car(void *context, unsigned char *node) {
    GameShared entity = {0};
    if (!memory_read(node + 0x30, &entity, sizeof(entity)) || !entity.object) {
        return 1;
    }
    // The lambda releases the entity reference it is given, as the game's
    // invoker hands it one moved out of ForEach's copy.
    if (entity.counter) {
        InterlockedIncrement((volatile LONG *)((unsigned char *)entity.counter + 8));
    }
    ((DetectCar)function(DETECT_CAR))(context, &entity);
    return 1;
}

/* The view-0 camera, as PhotoAnalysis takes it (0xdb5b50). */
static int photo_camera(GameShared *camera) {
    *camera = (GameShared){0};
    unsigned char *globals = read_pointer(image + GAME_GLOBALS);
    void *owner = globals ? read_pointer(globals + 0x50) : NULL;
    if (!owner) {
        return 0;
    }
    GameShared scene = {0};
    ((SharedQuery)function(LOCK_SCENE))(owner, &scene);
    unsigned char *views = scene.object ? read_pointer((unsigned char *)scene.object + 0x2d0) : NULL;
    void *view = views ? read_pointer(views) : NULL;
    void *table = view ? read_pointer(view) : NULL;
    uintptr_t getter = 0;
    void *holder = NULL;
    if (table && memory_read((unsigned char *)table + 0x38, &getter, sizeof(getter)) &&
        in_text(getter)) {
        holder = ((ViewCamera)getter)(view);
    }
    if (holder) {
        ((SharedQuery)function(CAMERA_SHARED))(holder, camera);
    }
    autodrive_game_release_shared(&scene);
    return camera->object != NULL;
}

static void scan(void) {
    unsigned char *globals = read_pointer(image + GAME_GLOBALS);
    unsigned char *world = globals ? read_pointer(globals + 0x48) : NULL;
    if (!world || !read_pointer(world + 0x98)) {
        log_append("PHOTO: RB scan skipped; no open world.\r\n");
        return;
    }
    void *registry_holder = read_pointer(image + ENTITY_REGISTRY);
    GameShared registry = {0}, photo_entities = {0}, component = {0}, cars = {0}, camera = {0};
    if (registry_holder) {
        ((SharedQuery)function(REGISTRY_COPY))(registry_holder, &registry);
    }
    if (registry.object) {
        ((SharedQuery)function(PHOTO_ENTITIES))(registry.object, &photo_entities);
    }
    if (photo_entities.object) {
        walk_entities(photo_entities.object, find_component, &component);
    }
    if (!component.object) {
        log_append("PHOTO: RB scan skipped; photo collection is not loaded.\r\n");
    } else if (!photo_camera(&camera)) {
        log_append("PHOTO: RB scan skipped; no photo camera.\r\n");
    } else {
        ((SharedQuery)function(CAR_ENTITIES))(registry.object, &cars);
        OrdinalVector detected = {0}, fresh = {0};
        DetectClosure closure = {&camera, component.object, &detected};
        if (cars.object) {
            walk_entities(cars.object, detect_car, &closure);
        }
        if (detected.begin && detected.end != detected.begin)
            ((CreditCars)function(CREDIT_CARS))(component.object, &fresh, &detected);
        free_ordinals(&fresh);
        free_ordinals(&detected);
    }
    autodrive_game_release_shared(&camera);
    autodrive_game_release_shared(&cars);
    autodrive_game_release_shared(&component);
    autodrive_game_release_shared(&photo_entities);
    autodrive_game_release_shared(&registry);
}

static int scan_fault(EXCEPTION_POINTERS *exception) {
    return exception->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION
               ? EXCEPTION_EXECUTE_HANDLER
               : EXCEPTION_CONTINUE_SEARCH;
}

static void show_analysis(unsigned char *page, int other_flow) {
    __try {
        if (other_flow) scan();
        else ((void (*)(void *))function(SHOW_ANALYSIS))(page);
    } __except (scan_fault(GetExceptionInformation())) {
        faulted = 1;
        log_append("PHOTO: opening the photo analysis faulted; disabled until the game restarts.\r\n");
    }
}

/* Replaces the RB functor's _Do_call (rcx functor, rdx argument). The page
   is the functor's capture at +8. */
static unsigned char rb_pressed(void *functor, int *argument) {
    unsigned char *page = read_pointer((unsigned char *)functor + 8);
    int state = -1;
    if (!faulted && page && memory_read(page + PAGE_STATE, &state, sizeof(state)) &&
        (state == STATE_CAMERA || state == STATE_HIDDEN_UI)) {
        ULONGLONG now = GetTickCount64();
        if (now - last_scan >= DEBOUNCE_MS) {
            int other_flow;
            if (!memory_read(page + PAGE_OTHER_FLOW, &other_flow, sizeof(other_flow)))
                return ((DoCall)function(RB_DO_CALL))(functor, argument);
            last_scan = now;
            show_analysis(page, other_flow);
        }
        return 1;
    }
    return ((DoCall)function(RB_DO_CALL))(functor, argument);
}

/* Replaces 0x140be20 (empty UI string) at the one call that blanks RB's
   help text outside the Effects panel. */
static void *rb_help_text(void *out) {
    if (faulted) return ((void *(*)(void *))function(EMPTY_UI_STRING))(out);
    LiteralLocString *text = &scan_text;
    return ((void *(*)(void *, LiteralLocString **))function(UI_STRING_FROM_LOC))(out, &text);
}

static int write_code(unsigned rva, const void *data, size_t size) {
    DWORD previous, ignored;
    if (!VirtualProtect(image + rva, size, PAGE_EXECUTE_READWRITE, &previous)) {
        return 0;
    }
    memory_copy(image + rva, data, size);
    VirtualProtect(image + rva, size, previous, &ignored);
    FlushInstructionCache(GetCurrentProcess(), image + rva, size);
    return 1;
}

static void install_help_text(void) {
    unsigned char cave[14];
    if (!memory_read(image + RB_TEXT_CAVE - 1, cave, sizeof(cave))) {
        return;
    }
    for (unsigned i = 0; i < sizeof(cave); ++i) {
        if (cave[i] != 0xcc) {
            log_append("PHOTO: RB help text cave is in use; help text not added.\r\n");
            return;
        }
    }
    scan_text.vtable = image + LITERAL_VTABLE;
    unsigned char thunk[12] = {0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0};
    uintptr_t target = (uintptr_t)rb_help_text;
    memory_copy(thunk + 2, &target, sizeof(target));
    int32_t displacement = (int32_t)(RB_TEXT_CAVE - (RB_TEXT_CALL + 5));
    unsigned char call[5] = {0xe8, 0, 0, 0, 0};
    memory_copy(call + 1, &displacement, 4);
    if (!write_code(RB_TEXT_CAVE, thunk, sizeof(thunk)) ||
        !write_code(RB_TEXT_CALL, call, sizeof(call))) {
        log_append("PHOTO: RB help text could not be written.\r\n");
        return;
    }
    log_append("PHOTO: RB help text added (Promo Quickshot).\r\n");
}

void photo_scan_install(unsigned char *game_image) {
    image = game_image;
    for (unsigned i = 0; i < ARRAY_COUNT(expected); ++i) {
        unsigned char actual[24];
        if (!memory_read(image + expected[i].rva, actual, expected[i].size) ||
            !memory_equal(actual, expected[i].bytes, expected[i].size)) {
            log_append_value("PHOTO: game code did not match; RB car scan not installed. RVA ",
                             (int)expected[i].rva);
            return;
        }
    }
    for (unsigned i = 0; i < ARRAY_COUNT(expected_slots); ++i) {
        uintptr_t value = 0;
        if (!memory_read(image + expected_slots[i][0], &value, sizeof(value)) ||
            value != (uintptr_t)(image + expected_slots[i][1])) {
            log_append_value("PHOTO: game tables did not match; RB car scan not installed. RVA ",
                             (int)expected_slots[i][0]);
            return;
        }
    }
    uintptr_t slot = 0, replacement = (uintptr_t)rb_pressed;
    if (!memory_read(image + RB_FUNCTOR_SLOT, &slot, sizeof(slot)) ||
        slot != (uintptr_t)(image + RB_DO_CALL)) {
        log_append("PHOTO: RB handler slot not as expected; RB car scan not installed.\r\n");
        return;
    }
    DWORD previous, ignored;
    if (!VirtualProtect(image + RB_FUNCTOR_SLOT, sizeof(slot), PAGE_READWRITE, &previous)) {
        log_append("PHOTO: RB handler slot not writable; RB car scan not installed.\r\n");
        return;
    }
    void *prior = InterlockedCompareExchangePointer((void *volatile *)(image + RB_FUNCTOR_SLOT),
                                                    (void *)replacement, (void *)slot);
    VirtualProtect(image + RB_FUNCTOR_SLOT, sizeof(slot), previous, &ignored);
    if (prior != (void *)slot) return;
    install_help_text();
    log_append("PHOTO: RB car scan installed; RB in photo mode (camera or hidden-UI view) "
               "runs the photo collection detection.\r\n");
}
