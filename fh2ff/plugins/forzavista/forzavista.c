/* Forzavista for Forza Horizon 2 Presents Fast & Furious: a Furious Garage port (FH2-FuriousGarage, MIT: LICENSE). */
#include "plugin.h"
#include "forzavista_data.h"
#include <xmmintrin.h>

/* Forzavista: Y on the garage's car (InWorldCarSelectConfirm, the page with Get In Car) walks round it, as Furious
   Garage's Forzavista (FH2-FuriousGarage, src/furiousgarage.cpp) does in FH2, at Fast & Furious's addresses. The car is
   the garage's own, the sticky UICar (0x5A) the car select sets.

    - Y enters garage free look, then selects CUINatalCarWalkaroundCamera (factory 0xB50210, type 3).
      The game handles walking and collision.
    - The left stick walks round the car, the right stick looks round. The part in the middle of
      the screen on the camera's side of the car (Furious Garage's spots, made from Fast & Furious's own car zips: its
      .avpins, Locators.xml and Animations, keyed by the car's model, car +0x118) is the one A works: the car events
      "<part>:open|close" (game+0xF83740), the headlights (the driver's lights +0x51A2 game+0xF9B280, own +0x51A1
      0xF9B270, daytime and rear 0xF9B670, pop-ups' events), and the driver's seat with its front door open.
    - The same camera runs the door spline, interior look and return. Photo Mode
      only receives a copy of the seated view when the player requests a photo.
    - The weather's per-car loop switches each car's lights by daylight every frame (game+0xF9B280 called at
      game+0x30713C): the car viewed gets the player's choice there instead.
    - The pad: the controller manager (game+0x36C6FD8, its slot in use +0xB8A8) builds each slot's reading, then calls
      game+0x109CDF0 (at game+0x109BF95 and 0x109C3D2), which releases the slot's taken controls; there, while
      Forzavista is up, its buttons are taken out of the reading (+0x78, the raw word +0xC0) and marked taken (+0x1E8),
      as the Mod Platform's pad layer does, so the page doesn't act on them. The sticks are read with XInput.
    - The help bar (game+0xD44610, labels game+0xB39A50): Y Forzavista on the page; in Forzavista A the part ("Open
      right door"), B Back, LS Walk, RS Look; in the seat A Start/Stop engine, B Get out, X Lights, Y Wipers, RB Hazard
      lights, RT Gas, View Take photo. Furious Garage's words in its 15 languages.

    - Also: the pins on the parts (Furious Garage's pictures, from the mod's media folder; drawn shapes without it),
      the showroom (Autovista) models loaded on the car shown, headlights shown by day, the digital dash in the seat,
      and View in the seat: Extra Options' garage Photo Mode from the seat's eye, back in the seat after it.
   A mod of its own (mods\Forza Horizon 2 Presents Fast & Furious\Forzavista): on or off in loadorder.txt. */

enum {
    WALK_VTABLE = 0x2D996E0, WALK_UPDATE = 0xADC8F0,
    UI_CAMERAS = 0x3550558, ORBIT_VTABLE = 0x2D99BE0,
    PHOTO_VTABLE = 0x2D99DE0, PHOTO_UPDATE_SLOT = 0x2D99DE8, FREE_VTABLE = 0x2D99840, ACTIVATE_CAMERA = 0xB393C0,
    GRAPH_DETAIL = 0x1722B20, STICKY = 0x3550388, GET_STICKY = 0xDC44A0, UI_CAR = 0x5A,
    CAR_EVENT = 0xF83740, LIGHTS_OWN = 0xF9B270, LIGHTS_ON = 0xF9B280, DAYTIME_RL = 0xF9B670, HAZARDS = 0xF9B950,
    ENGINE = 0xF9B8D0, ENGINE_SLOT = 0x188,
    VIEW = 0x36E3FD0, GRAPH_INPUT = 0x1721CC0, GRAPH_SET = 0x1722C70,
    WIPE_STORE = 0x307127, LIGHTS_CALL = 0x307139,
    INPUTS = 0x36C6FD8, INPUTS_VTABLE = 0x2EC25D8, CURRENT_INPUT = 0xB8A8, RELEASE = 0x109CDF0,
    RELEASE_CALL_A = 0x109BF95, RELEASE_CALL_B = 0x109C3D2,
    PAGE_UPDATE_SLOT = 0x2E3CC80, PAGE_UPDATE = 0xCF2A50,
    HELP_BAR = 0xD44610, HELP_BUTTON = 0xB643E0, PROPERTY = 0x1608370, ATTACHED_PROPERTY = 0x354ED60,
    KEY_PROPERTY = 0xB68300, LABEL_PROPERTY = 0x354ED38, SET_LABEL = 0xB39A50, MAKE_STRING = 0x1425A40,
    RELEASE_VALUE = 0x25ED30, TEXT_TABLES = 0x36CC1B0
};
/* the help bar's slots (game+0xB68300's table: ADescription ... RThumbDescription) */
enum { SLOT_A = 0, SLOT_B = 1, SLOT_X = 2, SLOT_Y = 3, SLOT_VIEW = 5, SLOT_RB = 7, SLOT_RT = 9, SLOT_LS = 18, SLOT_RS = 20, SLOTS = 21 };
/* XInput's buttons; the reading's controls are numbered as their bits, the right trigger 11 */
enum { PAD_BACK = 0x20, PAD_RB = 0x200, PAD_A = 0x1000, PAD_B = 0x2000, PAD_X = 0x4000, PAD_Y = 0x8000 };
#define POLLED (PAD_A | PAD_B | PAD_X | PAD_Y | PAD_RB | PAD_BACK)
#define CONTROL_RT (1ull << 11)

/* ---- math (no libc) ---- */
#define PI 3.14159265f
#define TAU 6.28318531f
static float absf(float v) { return v < 0 ? -v : v; }
static float minf(float a, float b) { return a < b ? a : b; }
static float maxf(float a, float b) { return a > b ? a : b; }
static float sqrtf_(float v) { return v > 0 ? _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(v))) : 0.0f; }
static float wrap(float a) { /* to -pi..pi */
    if (!float_is_finite(a)) return 0;
    while (a > PI) a -= TAU;
    while (a < -PI) a += TAU;
    return a;
}
static float sinf_(float x) {
    x = wrap(x);
    if (x > PI * 0.5f) x = PI - x;
    else if (x < -PI * 0.5f) x = -PI - x;
    float x2 = x * x;
    return x * (1 - x2 / 6 * (1 - x2 / 20 * (1 - x2 / 42 * (1 - x2 / 72))));
}
static float cosf_(float x) { return sinf_(x + PI * 0.5f); }
static float atan2f_(float y, float x) {
    float ax = absf(x), ay = absf(y);
    if (ax < 1e-12f && ay < 1e-12f) return 0;
    float a = minf(ax, ay) / maxf(ax, ay), s = a * a;
    float r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (ay > ax) r = PI * 0.5f - r;
    if (x < 0) r = PI - r;
    return y < 0 ? -r : r;
}
static float asinf_(float v) { v = maxf(-1, minf(1, v)); return atan2f_(v, sqrtf_(1 - v * v)); }
static float hypotf_(float a, float b) { return sqrtf_(a * a + b * b); }


static void zero(void *p, size_t n) {
    volatile unsigned char *b = p;
    while (n--) *b++ = 0;
}

typedef struct {
    union {
        char text[16];
        const char *pointer;
    } u;
    size_t size, capacity;
} MsvcString;

/* ---- the game's objects ---- */
#define GAME(type, rva) ((type)(fv_game + (rva)))
static unsigned char *current_camera(void) {
    unsigned char *cameras = *(unsigned char **)(fv_game + UI_CAMERAS);
    return cameras ? *(unsigned char **)(cameras + 8) : NULL;
}
static int camera_is(const unsigned char *camera, unsigned vtable) {
    return camera && *(void *const *)camera == fv_game + vtable;
}
static void *viewed_car(void) { /* the garage's car (sticky UICar), a reference released with car_release */
    void *car = NULL;
    void *sticky = *(void **)(fv_game + STICKY);
    if (sticky) GAME(void *(*)(void *, void **, int), GET_STICKY)(sticky, &car, UI_CAR);
    return car;
}
static void car_release(void *car) {
    if (car) ((void (*)(void *))(*(void ***)car)[3])(car);
}
/* the car's place (its dynamics: centre of mass, forward) and its model's origin from there (car-local) */
static int car_place(void *car, float pos[3], float *heading, float off[3]) {
    unsigned char *body = *(unsigned char **)((unsigned char *)car + 0x4C08);
    if (!body) return 0;
    const float *p = (const float *)(body - 0x3A0 + 0x10), *f = (const float *)(body - 0x3A0 + 0x40),
                *o = (const float *)(body - 0x3A0 + 0x160);
    for (int i = 0; i < 3; ++i) pos[i] = p[i];
    *heading = atan2f_(f[0], f[2]);
    off[0] = o[0], off[1] = o[1], off[2] = o[2];
    if (!float_is_finite(off[0]) || !float_is_finite(off[1]) || !float_is_finite(off[2]) || absf(off[0]) > 2 ||
        absf(off[1]) > 2 || absf(off[2]) > 2)
        off[0] = 0, off[1] = -0.28f, off[2] = -0.19f;
    return float_is_finite(pos[0]) && float_is_finite(pos[1]) && float_is_finite(pos[2]) && float_is_finite(*heading);
}

/* ---- the car's spots ---- */
#define MAX_SPOTS 24
static const FvSpot *spots[MAX_SPOTS];
static unsigned spot_count;
static float door_phase[MAX_SPOTS];
static ULONGLONG door_action[MAX_SPOTS];
/* The 160 authored door clips run for 967-1000 ms. Keep the pin at
   the old endpoint while fading out, then reveal only the new endpoint. */
static float pin_alpha(unsigned i, ULONGLONG now) {
    if (!door_action[i]) return 1.f;
    ULONGLONG ms = now - door_action[i];
    float t = ms < 100 ? 1.f - (float)ms / 100.f :
              ms < 1000 ? 0.f : minf(1.f, (float)(ms - 1000) / 160.f);
    return t * t * (3.f - 2.f * t);
}
static unsigned char spot_open[MAX_SPOTS];
static int engine_on, lights_on, hazards_on, wipers_on;

static int lower_is(const char *a, const char *b) {
    for (;; ++a, ++b) {
        char x = *a >= 'A' && *a <= 'Z' ? (char)(*a + 32) : *a, y = *b;
        if (x != y) return 0;
        if (!x) return 1;
    }
}
static int lower_starts(const char *a, const char *b) {
    for (; *b; ++a, ++b) {
        char x = *a >= 'A' && *a <= 'Z' ? (char)(*a + 32) : *a;
        if (x != *b) return 0;
    }
    return 1;
}
enum { K_DOOR, K_WINDOW, K_HOOD, K_BOOT, K_STORAGE, K_ROOF, K_WING, K_VENTS, K_HEADLIGHTS, K_ENGINE, K_SEAT };
static int kind_of(const char *part) {
    if (lower_is(part, "headlights")) return K_HEADLIGHTS;
    if (lower_is(part, "engine")) return K_ENGINE;
    if (lower_is(part, "seat")) return K_SEAT;
    if (lower_starts(part, "door")) return K_DOOR;
    if (lower_starts(part, "window") || lower_starts(part, "glass")) return K_WINDOW;
    if (lower_is(part, "hood") || lower_is(part, "customhood")) return K_HOOD;
    if (lower_is(part, "trunk")) return K_BOOT;
    if (lower_starts(part, "storage")) return K_STORAGE;
    if (lower_is(part, "roof")) return K_ROOF;
    if (lower_starts(part, "wing") || lower_starts(part, "airbrake") || lower_starts(part, "aero")) return K_WING;
    return K_VENTS;
}
static void load_spots(void *car) {
    int id = *(int *)((unsigned char *)car + 0x118);
    zero(door_phase, sizeof door_phase);
    zero(door_action, sizeof door_action);
    spot_count = 0;
    for (unsigned i = 0; i < ARRAY_COUNT(fv_spots) && spot_count < MAX_SPOTS; ++i) {
        const FvSpot *spot = &fv_spots[i];
        if (spot->car != id) continue;
        /* a spot at the very place of the car's "wing" (the Veyron's airBrake) is left out: the wing's is the one A works */
        int shadowed = 0;
        for (unsigned j = 0; j < ARRAY_COUNT(fv_spots) && !shadowed; ++j) {
            const FvSpot *other = &fv_spots[j];
            shadowed = j != i && other->car == id && text_equal_ignore_case(other->part, "wing") &&
                       !text_equal_ignore_case(spot->part, "wing") && other->x == spot->x && other->y == spot->y &&
                       other->z == spot->z;
        }
        if (!shadowed) spots[spot_count] = spot, spot_open[spot_count++] = 0;
    }
}

/* The car's events go to its animation graph (game+0xF83740: *(car+0x4D40)+0x1C8, then game+0x17221D0), which looks
   the name up in the graph's event map (+0x268, an MSVC std::map<std::string, ...>, game+0x12CC820) and does nothing
   when it isn't there. */
enum { EVENT_FIND = 0x12CC820 };
static volatile LONG active; /* Forzavista up (walking round or seated) */
static unsigned char *car_graph(void *car) {
    unsigned char *animator = *(unsigned char **)((unsigned char *)car + 0x4D40);
    return animator ? *(unsigned char **)(animator + 0x1C8) : NULL;
}
static void string_of(MsvcString *key, const char *name) {
    zero(key, sizeof *key);
    key->size = text_length(name);
    if (key->size < 16) memory_copy(key->u.text, name, key->size), key->capacity = 15;
    else key->u.pointer = name, key->capacity = key->size;
}
static int event_known(unsigned char *graph, const char *name) {
    if (!graph) return 0;
    MsvcString key;
    string_of(&key, name);
    void *found = NULL, *head = *(void **)(graph + 0x268);
    GAME(void *(*)(void *, void **, const void *), EVENT_FIND)(graph + 0x268, &found, &key);
    return found && found != head;
}
/* The car's animation rate: its animator's +0x20 (game+0xF9B190(car, rate), FH2's 0xF74E00, the same code). The game
   sets the UI car's to 1 (game+0x8B3361) and to 100 to snap a door shut (CloseUICarDoor, game+0x8B1F41); the garage's
   cutscenes set their cars' each frame (game+0x17640FE), and paused, a car's parts don't move. Forzavista holds it at 1
   while it's up and puts it back after. */
enum { SET_RATE = 0xF9B190 };
/* The animation manager ticks only the animators that ask for it: its frame's schedule (game+0x171C980, FH2's
   0x16F5990) queues an animator when game+0x172A8D0 (FH2's 0x1703D00, the same code) finds its +0x25 set, and a car
   clears its three animators' (+0x4D40, +0x4D50, +0x4D60) each frame (game+0xFA0010). The garage's cars sit in their
   paused cutscene, so nothing asks for theirs: Forzavista asks for the viewed car's main one each page update, and the
   game's own manager ticks it with its own frame time (and the rate above), as a live car's. */
static void wants_tick(void *car) {
    unsigned char *animator = *(unsigned char **)((unsigned char *)car + 0x4D40);
    if (animator) animator[0x25] = 1;
}
static void *rate_car;
static float rate_saved = -1.0f;
static void hold_rate(void *car) {
    unsigned char *animator = *(unsigned char **)((unsigned char *)car + 0x4D40);
    if (!animator) return;
    if (rate_car != car) rate_car = car, rate_saved = *(float *)(animator + 0x20);
    if (*(float *)(animator + 0x20) != 1.0f) GAME(void (*)(void *, float), SET_RATE)(car, 1.0f);
}
static void release_rate(void *car) {
    if (car && car == rate_car && rate_saved >= 0.0f) GAME(void (*)(void *, float), SET_RATE)(car, rate_saved);
    rate_car = NULL, rate_saved = -1.0f;
}
/* The garage's cutscenes animate their cars through car proxies: each frame a proxy (game+0x1763FC0) finds its car with
   game+0xFC0870 in its scene's car list (+0x2B0..+0x2B8, matched by the id at car+0x110+0x234 to the proxy's +0x3C8)
   and then sends it the cinematic's AnimEvent (game+0xF83740) and rate (game+0xF9B190). An instruction hook straight
   after (game+0x1764015, cmp qword [rbp+0x77], 0) notes each proxy's car, so Forzavista can tell whether the car it
   works (sticky UICar) is the one the cutscene draws, and send the same events to that car when it isn't. */
enum { PROXY_CAR = 0x1764015 };
typedef struct {
    void *proxy, *car;
    ULONGLONG seen;
} ProxyCar;
static ProxyCar proxies[16];
static void on_proxy_car(FvContext *c) {
    void *car = *(void **)(uintptr_t)(c->rbp + 0x77), *proxy = (void *)(uintptr_t)c->rsi;
    if (!car) return;
    /* While Forzavista has the car (and while its parts shut after), the paused cutscene's proxy would put its own pose
       and rate on it each frame, over our events: it finds no car instead (its own null test, just here), so skips it. */
    if (car == rate_car) {
        *(void **)(uintptr_t)(c->rbp + 0x77) = NULL;
        return;
    }
    ULONGLONG now = GetTickCount64();
    unsigned oldest = 0;
    for (unsigned i = 0; i < ARRAY_COUNT(proxies); ++i) {
        if (proxies[i].proxy == proxy) {
            proxies[i].car = car, proxies[i].seen = now;
            return;
        }
        if (proxies[i].seen < proxies[oldest].seen) oldest = i;
    }
    proxies[oldest].proxy = proxy, proxies[oldest].car = car, proxies[oldest].seen = now;
}
static int model_of(void *car, int *model) { return car && memory_read((unsigned char *)car + 0x118, model, sizeof *model); }
/* the cutscenes' cars of the viewed car's model other than it (seen in the last minute) */
static unsigned twins_of(void *car, void **out, unsigned capacity) {
    int model, other;
    unsigned n = 0;
    ULONGLONG now = GetTickCount64();
    if (!model_of(car, &model)) return 0;
    for (unsigned i = 0; i < ARRAY_COUNT(proxies) && n < capacity; ++i) {
        void *c = proxies[i].car;
        if (!c || c == car || now - proxies[i].seen > 60000 || !model_of(c, &other) || other != model) continue;
        unsigned k = 0;
        while (k < n && out[k] != c) ++k;
        if (k == n) out[n++] = c;
    }
    return n;
}
static void car_event_named(void *car, const char *part, int open);
/* Spoilers raised by speed: the Bugatti Veyron's, Audi R8's and Lexus LFA's graphs raise the wing on the speed input
   (scalar compares on speedmphlongitudinal: wingUp, and the Veyron's midSpeedUp / highSpeedUp, its airbrake on
   brakeinput), and their active aero event alone doesn't move it. While open, those inputs are held each page update:
   150 mph (the thresholds aren't readable from the graph's file; over the wing's, under the Veyron's top-speed mode)
   and no brake; 0 when shut. */
static const int speed_wings[] = {2286, 2010, 1260}; /* BUG_VeyronFast7_12, AUD_R8Plus_13, LEX_LFA_10 */
#define WING_SPEED 150.0f
static void *aero_car;
static int aero_open;
static void *graph_input(void *car, const char *name);
static void aero_inputs(void *car, float speed) {
    static const char *const speeds[] = {"dynamics:speedmphlongitudinal", "speedmphlongitudinal"};
    static const char *const brakes[] = {"dynamics:brakeinput", "brakeinput"};
    void *in_speed = NULL, *in_brake = NULL;
    for (unsigned i = 0; i < 2 && !in_speed; ++i) in_speed = graph_input(car, speeds[i]);
    for (unsigned i = 0; i < 2 && !in_brake; ++i) in_brake = graph_input(car, brakes[i]);
    static int told;
    if (!in_speed && !told) told = 1, fv_log("FORZAVISTA: the car's graph has no speed input; its spoiler stays as it is.\r\n");
    if (in_speed) GAME(void (*)(void *, float), GRAPH_SET)(in_speed, speed);
    if (in_brake) GAME(void (*)(void *, float), GRAPH_SET)(in_brake, 0.0f);
}
static int event_known(unsigned char *graph, const char *name);
static void aero_set(void *car, int open) {
    int model = 0, speed_wing = 0;
    memory_read((unsigned char *)car + 0x118, &model, 4);
    for (unsigned i = 0; i < ARRAY_COUNT(speed_wings); ++i) speed_wing |= speed_wings[i] == model;
    if (!speed_wing) return;
    __try {
        aero_inputs(car, open ? WING_SPEED : 0.0f);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    aero_car = open ? car : NULL, aero_open = open;
}
static void aero_tick(void *car) { /* (each page update: the car's own update may set its inputs back) */
    if (!aero_open || car != aero_car) return;
    aero_inputs(car, WING_SPEED);
}
/* A spoiler's events are named per car: "wing" (the spots' name), "active aero" (the McLaren P1's graph, with a space),
   "active_aero" (FH2ANNA's name): the first the car's graph has. */
static void car_event(void *car, const char *part, int open) {
    if (part[0] == 'w' && part[1] == 'i' && part[2] == 'n' && part[3] == 'g' && !part[4]) {
        static const char *const names[] = {"wing", "active aero", "active_aero"};
        unsigned char *graph = NULL;
        __try {
            graph = car_graph(car);
            static const char *const actions[] = {":open", ":toggle", ":close"};
            for (unsigned i = 0, found = 0; graph && !found && i < ARRAY_COUNT(names); ++i) {
                for (unsigned a = 0; !found && a < ARRAY_COUNT(actions); ++a) {
                    char probe[32];
                    unsigned n = 0;
                    for (const char *p = names[i]; *p; ++p) probe[n++] = *p;
                    for (const char *p = actions[a]; *p; ++p) probe[n++] = *p;
                    probe[n] = 0;
                    if (event_known(graph, probe)) part = names[i], found = 1;
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
        aero_set(car, open);
    }
    car_event_named(car, part, open);
}
static void car_event_named(void *car, const char *part, int open) {
    char name[48];
    unsigned n = 0;
    for (const char *p = part; *p && n < 32; ++p) name[n++] = *p;
    for (const char *p = open ? ":open" : ":close"; *p; ++p) name[n++] = *p;
    name[n] = 0;
    unsigned char *graph = NULL;
    int known = 0;
    __try {
        graph = car_graph(car);
        known = event_known(graph, name);
        if (!known && name[0]) { /* the other case of its first letter (doorLF / DoorLF) */
            name[0] = (char)(name[0] >= 'a' && name[0] <= 'z' ? name[0] - 32 : name[0] >= 'A' && name[0] <= 'Z' ? name[0] + 32 : name[0]);
            known = event_known(graph, name);
            if (!known) name[0] = (char)(name[0] >= 'a' && name[0] <= 'z' ? name[0] - 32 : name[0] + 32);
        }
        if (!known) { /* as ANNA: a car with only part:toggle */
            unsigned m = 0;
            for (const char *p = part; *p && m < 32; ++p) name[m++] = *p;
            for (const char *p = ":toggle"; *p; ++p) name[m++] = *p;
            name[m] = 0;
            if (!event_known(graph, name)) { /* back to part:open / part:close */
                m = 0;
                for (const char *p = part; *p && m < 32; ++p) name[m++] = *p;
                for (const char *p = open ? ":open" : ":close"; *p; ++p) name[m++] = *p;
                name[m] = 0;
            }
        }
        /* as ANNA (FH2ANNA car.cpp): the graph at full detail first (game+0x1722B20, FH2's 0x16FBE90, the same bytes),
           so a part the graph's level of detail leaves still moves */
        if (graph) GAME(void (*)(void *, int), GRAPH_DETAIL)(graph, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    if (active) {
        __try {
            hold_rate(car);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
    GAME(void (*)(void *, const char *), CAR_EVENT)(car, name);
    if (active) { /* the cutscene's drawn car of this model, when it isn't the viewed one: the same event */
        void *twins[4];
        __try {
            unsigned n = twins_of(car, twins, 4);
            for (unsigned i = 0; i < n; ++i) {
                unsigned char *twin_graph = car_graph(twins[i]);
                if (twin_graph) GAME(void (*)(void *, int), GRAPH_DETAIL)(twin_graph, 0);
                GAME(void (*)(void *, float), SET_RATE)(twins[i], 1.0f);
                wants_tick(twins[i]);
                GAME(void (*)(void *, const char *), CAR_EVENT)(twins[i], name);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
}
static void set_engine(void *car, int on) {
    ((void (*)(void *, unsigned char))(*(void ***)car)[ENGINE_SLOT / 8])(car, (unsigned char)on);
    engine_on = on;
}
static volatile LONG64 lights_car; /* the car whose lights are the player's in the weather's loop */
static volatile LONG lights_want;
static volatile LONG64 day_renderer;
static uintptr_t renderer_of(void *car);
static void lights_scan(void *car);
static void set_lights(void *car, int on) {
    if (on) lights_scan(car);
    GAME(void (*)(void *, unsigned char), LIGHTS_ON)(car, (unsigned char)on);
    GAME(void (*)(void *, unsigned char), LIGHTS_OWN)(car, 1);
    GAME(void (*)(void *, unsigned char), DAYTIME_RL)(car, (unsigned char)on);
    static const char *const popups[] = {"headlights", "headlightL", "headlightR"};
    for (unsigned i = 0; i < 3; ++i) car_event(car, popups[i], on);
    lights_on = on;
    lights_want = on;
    lights_car = (LONG64)(uintptr_t)car;
    day_renderer = on ? (LONG64)renderer_of(car) : 0;
}
static void set_hazards(void *car, int on) {
    GAME(void (*)(void *, unsigned char), HAZARDS)(car, (unsigned char)on);
    hazards_on = on;
}
/* The hazards only blink through the car's lights update (game+0xF82D40(car, time step), FH2's 0xF5C900, the same code:
   it reads +0x51BB and runs the light sets' blink timers), which the garage's paused car doesn't get with any time:
   while they're on, Forzavista runs it with the frame's time, as Furious Garage does for FH2's UI car. */
enum { LIGHTS_UPDATE = 0xF82D40 };
/* The game clears the hazards each frame (the user: on, then off by the next press): its indicator logic switches them
   with the same setter at game+0x879810, 0x87982A, 0x879839, 0x879C96, 0x879CBC and 0x879CCB (0 with no driver input).
   Those calls are redirected: for the viewed car while Forzavista has its hazards on, the setter gets 1. */
static const unsigned hazard_calls[] = {0x879810, 0x87982A, 0x879839, 0x879C96, 0x879CBC, 0x879CCB};
static volatile LONG64 hazard_car;
static void on_hazard_set(void *car, unsigned char on) {
    if (car && (LONG64)(uintptr_t)car == hazard_car) on = 1;
    GAME(void (*)(void *, unsigned char), HAZARDS)(car, on);
}
/* Every light type's level comes from that update too (the light sets -> the presentation's slot 0x250, +0x1100 a float
   per type), so with the garage's car paused none would be sent: it runs every frame while Forzavista is up (and the
   500 ms after, so the levels go back down). The weather's loops switch +0x51A2 off by day (see on_lights_day): held
   here too while Forzavista's headlights are on. */
static void hazards_tick(void *car, float dt) {
    hazard_car = active && hazards_on ? (LONG64)(uintptr_t)car : 0;
    if (active && hazards_on) *((unsigned char *)car + 0x51BB) = 1; /* (as the lights update reads it) */
    if (active && lights_on && (LONG64)(uintptr_t)car == lights_car) {
        unsigned char *sw = (unsigned char *)car + 0x51A1; /* (the update reads +0x51A2 when +0x51A1 is set) */
        sw[0] = 1, sw[1] = 1;
    }
    if (dt > 0.0f) GAME(void (*)(void *, float), LIGHTS_UPDATE)(car, dt);
}

/* The digital dash (the McLaren P1's cluster: blank in the garage, shown in free roam). A car's digital gauge is a UI
   page drawn into a 640x360 texture ("DigitalGaugeTexture", car +0x5A30), made at its load (game+0x29CFA0, FH2
   0x296610: only for a car with +0x340 set or of kind +0x598 6, which the garage row's cars aren't; the page's name at
   +0x5BB8). The page is drawn while the car is listed by the UI manager (*(game+0x3550550) +0x40: entries {car, texture
   handle, name}): game+0xB50520(manager, &car, &handle, &name) (FH2 0xB16DC0) adds it, ForzaCar's slot 0xC0
   (game+0x297C30, FH2 0x291190) as a car comes in, its slot 0x40 (game+0x2AD9B0) takes it out (game+0xB95B60(manager,
   &car), FH2 0xB5E8D0: its entries' car cleared). In the driver's seat the viewed car's set-up is done if its load
   skipped it, as the load does it (game+0x29CFA0(car, &media name, 1), +0x340 set for the call: it looks for
   game:\media\cars\<name>\UI\<name>.xaml, makes the texture, binds it to the car's presentation and lists it), else
   the car listed; taken out of the list at the end (the texture and page stay the car's, freed with it). The media name
   is fv_media's (every car of Fast & Furious's database by Data_Car Id, car +0x118): the load's own lookup
   (game+0xF86BA0) goes on to make a car it can't place the null car. */
enum { GAUGE_MANAGER = 0x3550550, GAUGE_ADD = 0xB50520, GAUGE_REMOVE = 0xB95B60, HANDLE_COPY = 0x289EF0,
       GAME_SETTINGS = 0x29C450, GAUGE_TEXTURE = 0x5A30, GAUGE_NAME = 0x5BB8, GAUGE_SETUP = 0x29CFA0, NULL_CAR_ID = 0x4BF };
static int gauge_ok;      /* the code is the 27 Jul 2015 exe's */
static void *gauge_car;   /* the car we listed */
static int gauge_listed(void *manager, void *car) {
    uintptr_t at = 0, end = 0;
    if (!memory_read((unsigned char *)manager + 0x40, &at, 8) || !memory_read((unsigned char *)manager + 0x48, &end, 8) || !at ||
        end < at || (end - at) / 8 > 4096)
        return -1;
    for (; at < end; at += 8) {
        uintptr_t entry = 0, who = 0;
        if (memory_read((void *)at, &entry, 8) && entry && memory_read((void *)entry, &who, 8) && who == (uintptr_t)car) return 1;
    }
    return 0;
}
static void gauge_setup(void *car) {
    unsigned char *c = car;
    const char *media = NULL;
    int id = 0;
    memory_read(c + 0x118, &id, 4);
    if (id == NULL_CAR_ID) return;
    for (unsigned i = 0; i < ARRAY_COUNT(fv_media) && !media; ++i)
        if (fv_media[i].car == id) media = fv_media[i].media;
    if (!media) return;
    MsvcString name;
    string_of(&name, media);
    unsigned char before = c[0x340];
    __try {
        c[0x340] = 1;
        GAME(void (*)(void *, MsvcString *, unsigned char), GAUGE_SETUP)(car, &name, 1);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        fv_log("FORZAVISTA: the dash's set-up faulted.\r\n");
    }
    c[0x340] = before;
}
static void gauge_on(void *car) {
    if (!gauge_ok || !car || gauge_car) return;
    void *manager = NULL;
    memory_read_pointer(fv_game + GAUGE_MANAGER, &manager);
    unsigned char *c = car, off = 1;
    uintptr_t texture = 0;
    MsvcString name;
    zero(&name, sizeof name);
    memory_read(c + GAUGE_TEXTURE + 0x28, &texture, 8), memory_read(c + GAUGE_NAME, &name, sizeof name);
    unsigned char *settings = GAME(unsigned char *(*)(void), GAME_SETTINGS)();
    if (settings) memory_read(settings + 0x3145, &off, 1);
    if (!manager || off || gauge_listed(manager, car) != 0) return;
    if (!texture && !name.size) { /* (the row car's load skipped it) */
        gauge_setup(car);
        if (gauge_listed(manager, car) == 1) gauge_car = car; /* (the set-up lists it itself) */
        return;
    }
    if (!texture || !name.size) return;
    __try {
        unsigned char handle[0x40];
        zero(handle, sizeof handle);
        GAME(void *(*)(void *, void *), HANDLE_COPY)(handle, c + GAUGE_TEXTURE);
        void *ref = car;
        GAME(void (*)(void *, void **, void *, void *), GAUGE_ADD)(manager, &ref, handle, c + GAUGE_NAME); /* (takes the handle) */
        gauge_car = car;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        fv_log("FORZAVISTA: listing the car's dash faulted.\r\n");
    }
}
static void gauge_off(void) {
    if (!gauge_car) return;
    void *manager = NULL, *ref = gauge_car;
    if (memory_read_pointer(fv_game + GAUGE_MANAGER, &manager) && manager) {
        __try {
            GAME(void (*)(void *, void **), GAUGE_REMOVE)(manager, &ref);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
    gauge_car = NULL;
}

/* Headlights by day (Furious Garage's, from FH2 ANNA's): each light preset has a daylight threshold and headlights only
   show in the dark (the user: only the daytime running lights came on). While the renderer uploads the lights (beams
   game+0x111D5D0 at game+0x132F5EA, glows game+0x111D300 at game+0x132F619; FH2's 0x10F6C40 / 0x10F6970, the same
   code), the viewed car's headlight presets (its light types the headlights switch: see lights_scan) get a threshold of
   0, put back after.
   The car's renderer: car +0x4D38 (a proxy, vtable 0x2F072B8: its +8), a CarPresentation (vtable 0x2F097A0 or
   0x2F0AEC0); its context +0x10 -> +0x380 the light manager (+8 beams, +0x18 glows: the system uploaded); its asset
   +0x1278 -> +0x4BE0 its light instances (type +4, mapping +0x50); the manager's mappings +0x28 (24 each: beam, glow);
   a system's lights +0 / +0x678 (64 each; preset +0x30 / +0xC, low 16 bits), its presets +0x38 / +0x6B0 (0xC0 / 0x120
   each; the threshold +0x9C / +0x44). The beams' presets are cached for the GPU: their +0x100 set uploads them again. */
enum { UPLOAD_BEAMS = 0x111D5D0, UPLOAD_BEAMS_CALL = 0x132F5EA, UPLOAD_GLOWS = 0x111D300, UPLOAD_GLOWS_CALL = 0x132F619,
       PRESENTATION_PROXY = 0x2F072B8, PRESENTATION_A = 0x2F097A0, PRESENTATION_B = 0x2F0AEC0 };
typedef void (*UploadFn)(void *system, void *graphics);
static UploadFn upload_beams, upload_glows;
/* (day_renderer: the viewed car's renderer while its headlights are on in Forzavista) */
typedef struct {
    uintptr_t begin, end, capacity;
} GameVector;
static uintptr_t record_of(uintptr_t owner, unsigned at, unsigned index, unsigned stride) {
    GameVector v;
    if (!memory_read((void *)(owner + at), &v, sizeof v) || !v.begin || v.end < v.begin || (v.end - v.begin) % stride ||
        index >= (v.end - v.begin) / stride)
        return 0;
    return v.begin + (uintptr_t)index * stride;
}
static uintptr_t renderer_of(void *car) {
    void *r = NULL, *vt = NULL;
    if (!memory_read_pointer((unsigned char *)car + 0x4D38, &r) || !r || !memory_read_pointer(r, &vt)) return 0;
    if (vt == fv_game + PRESENTATION_PROXY && (!memory_read_pointer((unsigned char *)r + 8, &r) || !r || !memory_read_pointer(r, &vt)))
        return 0;
    return vt == fv_game + PRESENTATION_A || vt == fv_game + PRESENTATION_B ? (uintptr_t)r : 0;
}

/* ---- The showroom models (the user: "load the autovista layer": the high-quality models, on the car already there) ----
   A car's models come in layers, a word mask on its presentation's asset (+0x1278): +0xA0 loaded, +0xA2 wanted, +0xA4
   what a wish is cut to once the asset is read (+0x81 its state); bit 1 the showroom (Autovista) models, 2 LOD0, 0x7C
   LOD1-5. game+0x11D95B0(asset, layers, replace) asks (FH2 0x11B3DD0). A presentation's set-up (game+0x13B5BCB, FH2
   0x138EFCB) wants 1 only for a car whose load flags (+0xB60) have 0x20 (the player's car / the UI car), 2 for 0x40,
   else 0x7C: the garage row's cars never get 1, so they have no showroom models to draw. The garage's
   LoadLOD0ForCarSelect (game+0x8EFD70, FH2 0x8AE2A0) adds 2 with slot 0x3B0 (game+0x13B8500: 0x11D95B0(asset, 2, 0);
   FH2 0x1391910) and takes it away with slot 0x3B8 (game+0x13D8BD0: wanted & ~2, replace; FH2 0x13B2050); the drawn
   constraint is slot 0x180 (game+0x13D4420 +0x1B64, FH2 0x13AD840; the garage's 2).
   The car's +0x4D38 is mostly the render thread's proxy (vtable 0x2F072B8, the presentation its +8): its calls are
   queued (slot 0x180, game+0x13762C0: a 16-byte CParams1 (vtable 0x2F06AE8, the word at +8) from game+0x1283930(
   *(proxy-8), 16), queued by game+0x10A5EE0(proxy-0x10, fn, presentation, 16, params, 1), fn(presentation, params)
   run there; FH2 0x125D740 / 0x107FD70). Our layer request goes the same way (our fn; +0xA the replace flag).
   The drawn constraint isn't a set of layers drawn together: the presentation's setter (slot 0x180) puts it on the
   asset (game+0x11DC390: +0x4B92; FH2 0x11B6BB0) and keeps its own copy (+0x1B64); the asset draws ONE level (its
   +0xA6/+0xA7: level = bit index - 1, so the showroom -1 (0xFF), LOD0 0), picked by distance and moved to the nearest
   one the constraint allows (game+0x11B31A4, 0x11C7C67, 0x11DC34A -> 0x1417C20). 3 (LOD0 and the showroom) let
   the distance pick LOD0; 1 allows only the showroom level. The garage's ShowLOD0ForSelected (game+0x85C0E0) calls slot 0x188 (dl 1: game+0x13D4400 ->
   0x11DC380, asset +0x4B90; FH2 0x11B6BA0) before slot 0x180: so do we.
   Y: layer 1 asked for on the viewed car; once loaded, the constraint 1 (kept: set again if the game changes it);
   B: 1 taken away again (only if we added it: the car driven in shares the player's car's models) and the constraint
   back. */
enum { LAYER_REQUEST = 0x11D95B0, PRESENTATION_SET_LOD = 0x13D4420, PROXY_SET_LOD = 0x13762C0, DEFERRED_ALLOC = 0x1283930,
       DEFERRED_QUEUE = 0x10A5EE0, LOD_PARAMS_VTABLE = 0x2F06AE8, PRESENTATION_LOD_ON = 0x13D4400, PROXY_LOD_ON = 0x1376240,
       ASSET_LOD_ON = 0x11DC380, ASSET_SET_LOD = 0x11DC390, SHOWROOM_LAYER = 1, SHOWROOM_LOD = 1 };
typedef void (*LayerFn)(void *asset, unsigned short layers, unsigned char replace);
static int showroom_ok;     /* the code above is the 27 Jul 2015 exe's */
static void *sr_pres;       /* the viewed car's +0x4D38 while we hold its showroom layer */
static uintptr_t sr_renderer;
static int sr_added, sr_shown;
static unsigned short sr_lod_before;
static ULONGLONG sr_set_at;

static void *asset_of(uintptr_t r) {
    void *a = NULL;
    return r && memory_read_pointer((void *)(r + 0x1278), &a) ? a : NULL;
}
static void *pres_of(void *car) {
    void *p = NULL;
    return car && memory_read_pointer((unsigned char *)car + 0x4D38, &p) ? p : NULL;
}
static int layers_read(uintptr_t r, unsigned short w[3], unsigned short *lod) {
    unsigned char *a = asset_of(r);
    return a && memory_read(a + 0xA0, w, 6) && memory_read((void *)(r + 0x1B64), lod, 2);
}
/* on the render thread (the proxy's queue): the presentation's asset asked for params +8, replacing if +0xA */
static void deferred_layers(void *presentation, unsigned char *params) {
    void *a = asset_of((uintptr_t)presentation);
    if (a) GAME(LayerFn, LAYER_REQUEST)(a, *(unsigned short *)(params + 8), params[0xA]);
}
static int layers_ask(void *car, unsigned short layers, int replace) {
    void *p = pres_of(car), *vt = NULL;
    if (!p || !memory_read_pointer(p, &vt)) return 0;
    if (vt == fv_game + PRESENTATION_A || vt == fv_game + PRESENTATION_B) { /* (no proxy: the game calls it so) */
        void *a = asset_of((uintptr_t)p);
        if (!a) return 0;
        GAME(LayerFn, LAYER_REQUEST)(a, layers, (unsigned char)replace);
        return 1;
    }
    if (vt != fv_game + PRESENTATION_PROXY) return 0;
    unsigned char *base = (unsigned char *)p - 0x10;
    void *target = *(void **)((unsigned char *)p + 8);
    if (!target) return 0;
    unsigned char *params = GAME(unsigned char *(*)(void *, unsigned), DEFERRED_ALLOC)(*(void **)(base + 8), 0x10);
    if (!params) return 0;
    *(void **)params = fv_game + LOD_PARAMS_VTABLE;
    *(unsigned short *)(params + 8) = layers;
    params[0xA] = (unsigned char)(replace != 0);
    GAME(void (*)(void *, void *, void *, unsigned, void *, unsigned char), DEFERRED_QUEUE)(base, (void *)deferred_layers,
                                                                                            target, 0x10, params, 1);
    return 1;
}
static int lod_set(void *car, unsigned short mask) { /* slots 0x188 (1) and 0x180, as the garage calls them */
    void *p = pres_of(car), **vt = NULL, *fn = NULL, *on = NULL;
    if (!p || !memory_read_pointer(p, (void **)&vt) || !vt || !memory_read_pointer(vt + 0x180 / 8, &fn) ||
        !memory_read_pointer(vt + 0x188 / 8, &on))
        return 0;
    if (!(fn == fv_game + PROXY_SET_LOD && on == fv_game + PROXY_LOD_ON) &&
        !(fn == fv_game + PRESENTATION_SET_LOD && on == fv_game + PRESENTATION_LOD_ON))
        return 0;
    ((void (*)(void *, unsigned char))on)(p, 1);
    ((void (*)(void *, unsigned short))fn)(p, mask);
    sr_set_at = GetTickCount64();
    return 1;
}
static void showroom_on(void *car) {
    sr_pres = NULL, sr_renderer = 0, sr_added = sr_shown = 0;
    uintptr_t r = showroom_ok ? renderer_of(car) : 0;
    unsigned short w[3], lod;
    if (!r || !layers_read(r, w, &lod)) return;
    sr_pres = pres_of(car), sr_renderer = r, sr_lod_before = lod;
    if (w[1] & SHOWROOM_LAYER) return; /* (wanted already: the player's car's models; only the constraint) */
    int asked = 0;
    __try {
        asked = layers_ask(car, SHOWROOM_LAYER, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        asked = 0;
    }
    if (asked) sr_added = 1;
    else sr_pres = NULL, sr_renderer = 0;
}
static void showroom_tick(void *car) {
    if (!sr_renderer || renderer_of(car) != sr_renderer || pres_of(car) != sr_pres) return;
    unsigned short w[3], lod;
    if (!layers_read(sr_renderer, w, &lod) || !(w[0] & SHOWROOM_LAYER)) return;
    /* (300 ms: our queued set has run by then; a different value is the game's) */
    if (!sr_shown ? lod_set(car, SHOWROOM_LOD) : lod != SHOWROOM_LOD && GetTickCount64() - sr_set_at > 300 && lod_set(car, SHOWROOM_LOD))
        sr_shown = 1;
}
static void showroom_off(void *car) {
    if (!sr_renderer) return;
    if (car && renderer_of(car) == sr_renderer && pres_of(car) == sr_pres) {
        __try {
            if (sr_shown) lod_set(car, sr_lod_before);
            unsigned short w[3], lod;
            if (sr_added && layers_read(sr_renderer, w, &lod) && (w[1] & SHOWROOM_LAYER))
                layers_ask(car, (unsigned short)(w[1] & ~SHOWROOM_LAYER), 1);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
    sr_pres = NULL, sr_renderer = 0, sr_added = sr_shown = 0;
}
typedef struct {
    float *at, saved[2];
} DayThreshold;
/* Which lights: a car's light types are its own (its lights file): the car's light sets (car +0x51C0, a list; a set's
   +0 its type, its inputs +0x18, an input's conditions +8: +0x10 the channel read, +0x14 the level) read the channels
   the lights update (game+0xF82D40) fills from the car (1 brake, 2-4 +0x51A8/AC/B0, 5 the headlights (+0x51A2 when
   +0x51A1, else +0x51B4), 6 +0x51B5 or the headlights, 7 the daytime lights +0x51B6, 8-11 +0x51B7-BA, 12 the hazards,
   13-14 the indicators), and send each type's level to the presentation (slot 0x250, game+0x13D1080: +0x1100, a float
   per type, types under 0x50). Not types 13 and 17 alone (not every car's headlights came on): the types
   whose sets read channel 5 or 6 (the Charger's 49-52; 13 and 17 kept) while Forzavista's headlights are on. */
enum { LIGHT_SETS = 0x51C0 };
/* the headlight types of the viewed car (bits; read by the uploads on the render thread) */
static volatile LONG64 day_heads[2];
static void lights_scan(void *car) {
    unsigned long long heads[2] = {0, 0};
    __try {
        uintptr_t head = 0, node = 0;
        if (memory_read((unsigned char *)car + LIGHT_SETS, &head, 8) && head && memory_read((void *)head, &node, 8))
            for (unsigned i = 0; node && node != head && i < 64; ++i) {
                uintptr_t set = 0, ih = 0, in = 0;
                int type = -1;
                if (memory_read((void *)(node + 0x10), &set, 8) && set && memory_read((void *)set, &type, 4) && type >= 0 &&
                    type < 128 && memory_read((void *)(set + 0x18), &ih, 8) && ih && memory_read((void *)ih, &in, 8))
                    for (unsigned j = 0; in && in != ih && j < 16; ++j) {
                        uintptr_t input = 0, ch = 0, cn = 0;
                        if (memory_read((void *)(in + 0x10), &input, 8) && input && memory_read((void *)(input + 8), &ch, 8) && ch &&
                            memory_read((void *)ch, &cn, 8))
                            for (unsigned k = 0; cn && cn != ch && k < 8; ++k) {
                                int channel = -1;
                                memory_read((void *)(cn + 0x10), &channel, 4);
                                if (channel == 5 || channel == 6) heads[type >> 6] |= 1ull << (type & 63);
                                if (!memory_read((void *)cn, &cn, 8)) break;
                            }
                        if (!memory_read((void *)in, &in, 8)) break;
                    }
                if (!memory_read((void *)node, &node, 8)) break;
            }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    day_heads[0] = (LONG64)heads[0], day_heads[1] = (LONG64)heads[1];
}
static unsigned day_collect(uintptr_t system, int glow, DayThreshold out[64]) {
    uintptr_t r = (uintptr_t)day_renderer, context = 0, mgr = 0, asset = 0, sys = 0;
    if (!r || !memory_read((void *)(r + 0x10), &context, 8) || !context || !memory_read((void *)(context + 0x380), &mgr, 8) || !mgr ||
        !memory_read((void *)(mgr + (glow ? 0x18 : 8)), &sys, 8) || sys != system || !memory_read((void *)(r + 0x1278), &asset, 8) || !asset)
        return 0;
    GameVector inst;
    if (!memory_read((void *)(asset + 0x4BE0), &inst, sizeof inst) || !inst.begin || inst.end < inst.begin || (inst.end - inst.begin) / 8 > 512)
        return 0;
    unsigned n = 0;
    for (uintptr_t a = inst.begin; a < inst.end && n < 64; a += 8) {
        uintptr_t in = 0;
        unsigned short type = 0;
        unsigned handle = ~0u, index = ~0u, preset = ~0u;
        if (!memory_read((void *)a, &in, 8) || !in || !memory_read((void *)(in + 4), &type, 2)) continue;
        int lit = type == 13 || type == 17 || (type < 128 && ((unsigned long long)day_heads[type >> 6] >> (type & 63) & 1));
        if (!lit) continue;
        if (!memory_read((void *)(in + 0x50), &handle, 4)) continue;
        uintptr_t map = record_of(mgr, 0x28, handle, 24);
        if (!map || !memory_read((void *)(map + (glow ? 4 : 0)), &index, 4)) continue;
        uintptr_t light = record_of(system, glow ? 0x678 : 0, index, 64);
        if (!light || !memory_read((void *)(light + (glow ? 0xC : 0x30)), &preset, 4)) continue;
        if (glow) preset &= 0xFFFF;
        uintptr_t def = record_of(system, glow ? 0x6B0 : 0x38, preset, glow ? 0x120 : 0xC0);
        if (!def) continue;
        float *t = (float *)(def + (glow ? 0x44 : 0x9C)), v[2];
        if (!memory_read(t, v, sizeof v) || !float_is_finite(v[0]) || !float_is_finite(v[1])) continue;
        int seen = 0;
        for (unsigned k = 0; k < n; ++k) seen |= out[k].at == t;
        if (!seen) out[n].at = t, out[n].saved[0] = v[0], out[n].saved[1] = v[1], ++n;
    }
    return n;
}
static void day_upload(void *system, void *graphics, int glow) {
    DayThreshold t[64];
    unsigned n = 0;
    static unsigned beams_before;
    static void *beams_system;
    __try {
        n = day_collect((uintptr_t)system, glow, t);
        if (!glow && (n != beams_before || system != beams_system)) {
            if (n || beams_before) ((unsigned char *)system)[0x100] = 1; /* the presets uploaded again */
            beams_before = n, beams_system = system;
        }
        for (unsigned k = 0; k < n; ++k) t[k].at[0] = t[k].at[1] = 0.0f;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        n = 0;
    }
    (glow ? upload_glows : upload_beams)(system, graphics);
    for (unsigned k = 0; k < n; ++k) t[k].at[0] = t[k].saved[0], t[k].at[1] = t[k].saved[1];
}
static void on_upload_beams(void *system, void *graphics) { day_upload(system, graphics, 0); }
static void on_upload_glows(void *system, void *graphics) { day_upload(system, graphics, 1); }

/* the wipers: the car's graph inputs, and the wipe the weather stores for it */
static void *graph_input(void *car, const char *name) {
    unsigned char *animator = *(unsigned char **)((unsigned char *)car + 0x4D40);
    unsigned char *graph = animator ? *(unsigned char **)(animator + 0x1C8) : NULL;
    if (!graph) return NULL;
    MsvcString key;
    zero(&key, sizeof key);
    key.size = text_length(name);
    if (key.size < 16) memory_copy(key.u.text, name, key.size), key.capacity = 15;
    else key.u.pointer = name, key.capacity = key.size;
    return GAME(void *(*)(void *, const void *), GRAPH_INPUT)(graph, &key);
}
static int has_wipers(void *car) {
    return graph_input(car, "dynamics:wiperFront") || graph_input(car, "dynamics:wiperRear");
}
static volatile LONG64 wipe_car;
static volatile LONG wipe_bits; /* the wipe, a float */
static float wipe_t;
static void wipers_tick(void *car, float dt) {
    if (!engine_on) wipers_on = 0;
    if (!wipers_on && wipe_t == 0) {
        wipe_car = 0;
        return;
    }
    wipe_t += dt / 1.1f;
    if (wipe_t >= 1.0f) wipe_t = wipers_on ? wipe_t - 1.0f : 0.0f;
    LONG bits;
    memory_copy(&bits, &wipe_t, 4);
    wipe_bits = bits;
    wipe_car = wipe_t > 0 || wipers_on ? (LONG64)(uintptr_t)car : 0;
    *(float *)((unsigned char *)car + 0x50D4) = wipe_t;
    static const char *const inputs[] = {"dynamics:wiperFront", "dynamics:wiperRear"};
    for (unsigned i = 0; i < 2; ++i) {
        void *handle = graph_input(car, inputs[i]);
        if (handle) GAME(void (*)(void *, float), GRAPH_SET)(handle, wipe_t);
    }
}
static void on_wipe_store(FvContext *c) {
    if (c->rdi && (LONG64)c->rdi == wipe_car) memory_copy(c->xmm[7], (const void *)&wipe_bits, 4);
}
static void on_lights_call(FvContext *c) {
    if (c->rdi && (LONG64)c->rdi == lights_car) c->rdx = (c->rdx & ~0xFFull) | (lights_want ? 1 : 0);
}
/* The weather's loop has a second per-car switch (game+0x307263, the branch with r12b 0: on when the ambient level
   (rbp+0x400) is over the car's +0x51A4, so off by day): for the viewed car it
   gets Forzavista's choice too (else the headlamps stay off by day, +0x51A2 0 each frame). */
enum { LIGHTS_CALL_DAY = 0x307263 };
typedef void (*LightsFn)(void *car, unsigned char on);
static LightsFn lights_day_original;
static void on_lights_day(void *car, unsigned char on) {
    if (car && (LONG64)(uintptr_t)car == lights_car) on = lights_want ? 1 : 0;
    lights_day_original(car, on);
}

/* ---- the pad ---- */
typedef struct {
    unsigned short buttons;
    unsigned char lt, rt;
    short lx, ly, rx, ry;
} XPad;
typedef struct {
    unsigned packet;
    XPad pad;
} XState;
typedef unsigned (__stdcall *XInputGetStateFn)(unsigned, XState *);
static XInputGetStateFn xinput;
static int xinput_tried;
static void sticks(float *lx, float *ly, float *rx, float *ry) {
    *lx = *ly = *rx = *ry = 0;
    if (!xinput_tried) {
        xinput_tried = 1;
        HMODULE m = LoadLibraryExW(L"xinput1_4.dll", NULL, 0);
        if (!m) m = LoadLibraryExW(L"xinput1_3.dll", NULL, 0);
        if (m) xinput = (XInputGetStateFn)(void *)GetProcAddress(m, "XInputGetState");
        if (!xinput) fv_log("FORZAVISTA: XInput isn't there; the sticks don't move Forzavista's camera.\r\n");
    }
    for (unsigned i = 0; xinput && i < 4; ++i) {
        XState s;
        zero(&s, sizeof s);
        if (xinput(i, &s)) continue;
        float v[4] = {s.pad.lx / 32767.0f, s.pad.ly / 32767.0f, s.pad.rx / 32767.0f, s.pad.ry / 32767.0f};
        float *o[4] = {lx, ly, rx, ry};
        for (int k = 0; k < 4; ++k)
            if (absf(v[k]) > absf(*o[k])) *o[k] = v[k];
    }
    float *o[4] = {lx, ly, rx, ry};
    for (int k = 0; k < 4; ++k)
        *o[k] = (*o[k] < 0 ? -1.0f : 1.0f) * minf(1.0f, maxf(0.0f, (absf(*o[k]) - 0.24f) / 0.76f));
}

/* ---- the state ---- */
static volatile LONG seated;   /* in the native walkaround interior */
static volatile LONG pressed;  /* buttons pressed since the page's last update (the slot in use's raw word) */
static volatile LONG want_free_look; /* waiting for the orbit camera after the page's free_look_on */
static ULONGLONG want_until;
static int we_turned_free_look;
static int near_spot = -1;
static void *page_now;
static volatile LONG page_new; /* a new instance of the garage's car page (on_page_init) */
/* Photo Mode from the driver's seat (View): Extra Options' garage Photo Mode (plugin.c), its camera put at the seat's eye for
   its first updates; back in the seat after it. */
/* (also from walking round: Photo Mode from the orbit camera where it stands, back walking round after it) */
enum { PHOTO_NONE, PHOTO_ASKED, PHOTO_ON, PHOTO_BACK, PHOTO_RETURN };
static volatile LONG photo_state;
static ULONGLONG photo_t;
static int photo_step;       /* PHOTO_RETURN: 0 the page back, 1 its free look asked for (X), 2 done */
static volatile LONG photo_place; /* photo mode camera updates left to put at the seat */
enum { EXTERIOR, ENTERING, INTERIOR, EXITING };
static volatile LONG glide;
static ULONGLONG transition_deadline;
static float seat_pose[6];
typedef struct {
    int car;
    float x, y, z, door_x, door_y, door_z;
    float min_yaw, max_yaw, min_pitch, max_pitch, width, yaw;
} SeatView;
#include "seat_views.h"

/* The world's handedness, from the drawn view's own basis (rows right, up, forward): +1 when right = up x forward,
   -1 when it's forward x up. The car's right is (cos h, 0, -sin h) times it (Furious Garage's FH2 frame is +1). */
/* The car's frame is Furious Garage's FH2 one (FF_RIGHT +1), and the spots' x from the car files is in it as it is
   (checked in game 2026-12-24 on the Ghibli: doorLF's event opens the door on the spot's side). */
#define FF_RIGHT (1.0f)
static float hand = FF_RIGHT;
static void measure_hand(const float *m) {
    float cx = m[5] * m[10] - m[6] * m[9], cy = m[6] * m[8] - m[4] * m[10], cz = m[4] * m[9] - m[5] * m[8];
    float h = cx * m[0] + cy * m[1] + cz * m[2];
    if (h > 0.5f) hand = FF_RIGHT;
    else if (h < -0.5f) hand = -FF_RIGHT;
}

/* The pins (Furious Garage's, FH3's look): each spot's place on the page (1920 x 1080; the pin's 96 x 160 box, its dot
   136 px down the middle), worked out each walkaround update, shown by page_tick; -5000: not shown. */
#define PIN_SLOTS 12
static int pin_x[PIN_SLOTS], pin_y[PIN_SLOTS];
static ULONGLONG pin_frame;
static void pins_hidden(void) {
    for (unsigned i = 0; i < PIN_SLOTS; ++i) pin_x[i] = pin_y[i] = -5000;
}

static void garage_camera(int type) {
    unsigned char *manager = *(unsigned char **)(fv_game + UI_CAMERAS);
    if (manager) GAME(void (*)(void *, int, unsigned char, void *), ACTIVATE_CAMERA)(manager, type, 1, NULL);
}

static const struct { int car; const char *part; float x, z; } hinges[] = {
#include "door_hinges.h"
};
static float swing(const FvSpot *s, float phase) {
    return phase * (PI / 3.f) * ((s->car == 1397 || s->car == 2042) ? 0.55f : 1.f);
}
static void door_handle(FvSpot *p, float phase) {
    for (unsigned j = 0; j < ARRAY_COUNT(hinges); ++j) {
        if (hinges[j].car != p->car || !text_equal_ignore_case(p->part, hinges[j].part)) continue;
        float x = hinges[j].x, z = hinges[j].z;
        float angle = swing(p, phase) * (x < 0 ? -1.f : 1.f) * (z < p->z ? -1.f : 1.f);
        float dx = p->x - x, dz = p->z - z;
        p->x = x + dx * cosf_(angle) - dz * sinf_(angle);
        p->z = z + dx * sinf_(angle) + dz * cosf_(angle);
        if (p->car == 1397 || p->car == 2042) p->y += phase * 0.65f;
        return;
    }
}

/* FLOW_SpireGarage attenuates Weather. Play only the interior sweeps
   through Core's default group. The page publishes timing and the mixer
   owns the compressed bank handle for the duration of a Forzavista session. */
static volatile LONG sweep_serial;
static volatile LONG64 sweep_until;
static void (*previous_mixer)(void *);

static void *open_wiper_bank(void *core) {
    static const char bank[] = "GAME:\\Media\\Audio\\FmodAnthem\\DURANGO\\HZ2_SFX_Weather.bank";
    /* FH2FF FMOD_CREATESOUNDEXINFO: cbsize at +0, embedded FSB5 offset at +8. */
    unsigned long long info[0xD8 / 8] = {sizeof info, 123872};
    void *sound = NULL;
    /* LOOP_OFF | 2D | CREATECOMPRESSEDSAMPLE */
    int rc = GAME(int (*)(void *, const char *, unsigned, void *, void **), 0x19C0A60)
        (core, bank, 0x10A, info, &sound);
    return rc ? NULL : sound;
}

static void stop_wiper_channel(void *channel) {
    GAME(int (*)(void *), 0x19BD490)(channel);
}

static void *play_wiper_sweep(void *core, void *sound, unsigned serial) {
    /* HZ2_SFX_RAIN_Wipers_Int_01 through _06 in the shipped FF bank. */
    static const int sweeps[] = {4, 13, 47, 38, 26, 36};
    int index = sweeps[(serial - 1) % ARRAY_COUNT(sweeps)];
    void *sample = NULL, *channel = NULL;
    if (GAME(int (*)(void *, int, void **), 0x19C8830)(sound, index, &sample) || !sample)
        return NULL;
    if (GAME(int (*)(void *, void *, void *, int, void **), 0x19C4410)
            (core, sample, NULL, 0, &channel) || !channel)
        return NULL;
    if (GAME(int (*)(void *, float), 0x19BD460)(channel, 0.25f)) {
        stop_wiper_channel(channel);
        return NULL;
    }
    return channel;
}

static void garage_audio(void *manager) {
    static void *sound, *owner, *core, *channel;
    static ULONGLONG retry;
    static LONG played;
    previous_mixer(manager);
    if (!sound && !active) return;
    ULONGLONG now = GetTickCount64();
    if (!sound && now < retry) return;
    unsigned char *engine = *(unsigned char **)(fv_game + 0x36C6BE8);
    void *studio = engine && *(void **)engine == fv_game + 0x2EBBB78 ? *(void **)(engine + 0x7F0) : NULL;
    /* Handles from a previous audio system are no longer safe to release. */
    if (owner != studio) sound = channel = NULL;
    if (!studio) return;

    LONG serial = sweep_serial;
    int live = active && seated && !glide && photo_state == PHOTO_NONE &&
               now < (ULONGLONG)sweep_until;
    if (channel && (!live || played != serial)) {
        stop_wiper_channel(channel);
        channel = NULL;
    }
    if (!active) {
        if (sound) GAME(int (*)(void *), 0x19C9360)(sound);
        sound = NULL;
        return;
    }
    if (!sound) {
        owner = studio;
        core = NULL;
        if (!GAME(int (*)(void *, void **), 0x1AC1460)(studio, &core) && core)
            sound = open_wiper_bank(core);
        retry = sound ? 0 : now + 3000;
        return; /* Recheck sweep state after synchronous loading. */
    }
    if (!live || played == serial) return;
    played = serial;
    channel = play_wiper_sweep(core, sound, (unsigned)serial);
}

static ULONGLONG push_start, last_push;
static int seat_request;
static void check_push(const FvSpot *seat, float ex, float ez, float right, float forward, ULONGLONG now) {
    if (absf(ex) > 1.85f || absf(ez - seat->z) > 0.72f) return;
    for (unsigned i = 0; i < spot_count; ++i) {
        const FvSpot *door = spots[i];
        if (!spot_open[i] || door_phase[i] < 0.8f || kind_of(door->part) != K_DOOR ||
            (!lower_is(door->part, "doorlf") && !lower_is(door->part, "doorrf")) || door->x * ex <= 0 ||
            (absf(seat->x) >= 0.15f && seat->x * ex <= 0)) continue;
        float lx, ly, rx, ry;
        sticks(&lx, &ly, &rx, &ry);
        if (lx * right + ly * forward < 0.65f * hypotf_(right, forward)) return;
        if (!last_push || now - last_push > 120) push_start = now;
        last_push = now;
        if (now - push_start >= 350) seat_request = 1;
        return;
    }
}

static void update_walk_pins(ULONGLONG now) {
    /* the part in front: the view as the game draws it (rows right, up, forward, position) */
    unsigned char *view = *(unsigned char **)(fv_game + VIEW);
    float m[16], cpos[3], heading = 0, off[3];
    void *car = viewed_car();
    int have = view && car && car_place(car, cpos, &heading, off);
    car_release(car);
    if (!have) return;
    memory_copy(m, view + 0x1D0, sizeof m);
    measure_hand(m);
    /* the car's frame in the world: right (rxv, 0, rzv), forward (cfx, 0, cfz) */
    float cfx = sinf_(heading), cfz = cosf_(heading), rxv = hand * cfz, rzv = -hand * cfx;
    cpos[0] += rxv * off[0] + cfx * off[2], cpos[1] += off[1], cpos[2] += rzv * off[0] + cfz * off[2];
    float dx = m[12] - cpos[0], dz = m[14] - cpos[2];
    float ex = dx * rxv + dz * rzv, ey = m[13] - cpos[1], ez = dx * cfx + dz * cfz;
    int best = -1;
    float best_d = 0.6f;
    float half = 45.0f * 0.5f * PI / 180.0f; /* WalkaroundCamera.ini, both exterior FOVs */
    float scale = 540.0f * cosf_(half) / maxf(0.01f, sinf_(half)); /* page pixels per unit over depth */
    pins_hidden();
    pin_frame = now;
    for (unsigned i = 0; i < spot_count; ++i) {
        const FvSpot *v = spots[i];
        int kind = kind_of(v->part);
        const char *why = NULL;
        if (kind == K_ENGINE) continue;
        if (kind == K_SEAT) {
            float x = rxv * (v->x - ex) + cfx * (v->z - ez);
            float z = rzv * (v->x - ex) + cfz * (v->z - ez);
            int doors = 0, open = 0;
            for (unsigned j = 0; j < spot_count; ++j) {
                const FvSpot *door = spots[j];
                if (!lower_is(door->part, "doorlf") && !lower_is(door->part, "doorrf")) continue;
                if (absf(v->x) >= 0.15f && door->x * v->x <= 0) continue;
                doors = 1;
                if (spot_open[j] && door->x * ex > 0) open = 1;
            }
            if (doors && !open) continue;
            check_push(v, ex, ez, x * m[0] + z * m[2], x * m[8] + z * m[10], now);
        }
        FvSpot moving;
        int moving_pin = door_action[i] && now - door_action[i] < 1000;
        if (kind == K_DOOR && (moving_pin ? !spot_open[i] : spot_open[i])) {
            if (ex * v->x <= 0) continue;
            moving = *v;
            door_handle(&moving, 1.f);
            v = &moving;
        } else if (kind != K_SEAT) {
            int side = absf(v->x) > 0.5f && absf(v->z) < 1.7f, front = !side && v->z > 1.0f, rear = !side && v->z < -1.0f;
            float out = v->x > 0 ? ex - v->x : v->x - ex;
            if (side && ey < 2.0f && out < 0.3f) why = "not-out-to-its-side";
            else if (side && ey < 2.0f && out < 0.6f * absf(ez - v->z)) why = "not-square-on";
            else if (kind == K_HEADLIGHTS && ez < v->z - 0.3f) why = "behind-lights";
            else if (front && ez < 0.6f && ey < 2.0f) why = "not-in-front";
            else if (rear && ez > -0.6f && ey < 2.0f) why = "not-behind";
            else if (absf(v->x) < 0.5f && v->y > 0.8f && absf(v->z) > 0.8f && ey < v->y + 0.1f) why = "top-not-above";
        }
        /* (a side part seen from far round still gets its dot, as on your side of the car; it just can't be aimed at) */
        int dot_only = why && why[0] == 'n' && why[4] == 's' && why[5] == 'q'; /* "not-square-on" */
        if (why && !dot_only) continue;
        float wx = cpos[0] + rxv * v->x + cfx * v->z - m[12], wy = cpos[1] + v->y - m[13], wz = cpos[2] + rzv * v->x + cfz * v->z - m[14];
        float depth = wx * m[8] + wy * m[9] + wz * m[10];
        if (i < PIN_SLOTS && depth > 0.25f && depth < 6.0f) { /* its pin, when on the page */
            float px = 960.0f + (wx * m[0] + wy * m[1] + wz * m[2]) / depth * scale;
            float py = 540.0f - (wx * m[4] + wy * m[5] + wz * m[6]) / depth * scale;
            if (px > 20.0f && px < 1900.0f && py > 130.0f && py < 1060.0f) pin_x[i] = (int)px - 48, pin_y[i] = (int)py - 136;
        }
        if (moving_pin || dot_only || depth < 0.25f || depth > 4.6f) continue;
        float sx = (wx * m[0] + wy * m[1] + wz * m[2]) / depth, sy = (wx * m[4] + wy * m[5] + wz * m[6]) / depth;
        float d = hypotf_(sx, sy * 1.3f);
        if ((int)i == near_spot) d *= 0.8f;
        if (d < best_d) best_d = d, best = (int)i;
    }
    near_spot = best;
}

/* FM5 534810 and 534A30 prepare these fields 16 bytes earlier in the object.
   FF ADC8F0 advances both legs using ACD750, and chooses the live endpoint. */
static void transition(unsigned char *cam, int state) {
    memory_copy(cam + 0x1B0, cam + 0x1D0, 16); /* current eye */
    *(float *)(cam + 0x1C0) = 1.0f;
    *(float *)(cam + 0x1C4) = 0.0f;
    zero(cam + 0x110, 20);
    /* AE4840 filters walk input at +124..+138. AD9160 adds that
       lateral displacement to the eye even during the entry spline. */
    if (state == ENTERING) zero(cam + 0x124, 6 * sizeof(float));
    near_spot = -1;
    pins_hidden();
    transition_deadline = GetTickCount64() + 4000;
    glide = state;
    *(int *)(cam + 0x74) = state;
}
static float seat_lean[4];
static void enter_seat(void *car, int id) {
    unsigned char *cam = current_camera();
    float origin[3], heading, off[3];
    if (!camera_is(cam, WALK_VTABLE) || *(int *)(cam + 0x74) != EXTERIOR ||
        !car_place(car, origin, &heading, off)) return;
    for (unsigned i = 0; i < ARRAY_COUNT(seat_views); ++i) {
        const SeatView *v = &seat_views[i];
        if (v->car != id) continue;
        float angle = v->yaw * PI / 180.0f;
        float x = v->x + off[0], y = v->y + off[1], z = v->z + off[2];
        float data[] = {
            x, y, z, 0,
            sinf_(angle), 0, cosf_(angle), 0, /* AE4BEB adds the eye */
            v->width * cosf_(angle), 0, -v->width * sinf_(angle), 0,
            v->min_yaw, v->max_yaw, v->min_pitch, v->max_pitch,
            v->door_x + off[0], v->door_y + off[1], v->door_z + off[2], 0
        };
        memory_copy(cam + 0x160, data, sizeof data);
        /* Keep the spline and first seated frame on the authored eye.
           Restore the car's lean range once native input is in seat mode. */
        memory_copy(seat_lean, cam + 0x180, sizeof seat_lean);
        zero(cam + 0x180, sizeof seat_lean);
        transition(cam, ENTERING);
        return;
    }
}
static void check_transition(void) {
    unsigned char *cam = current_camera();
    if (!camera_is(cam, WALK_VTABLE)) return;
    int state = *(int *)(cam + 0x74);
    if (glide == ENTERING && state == INTERIOR) {
        memory_copy(cam + 0x180, seat_lean, sizeof seat_lean);
        seated = 1;
        glide = 0;
        void *car = viewed_car();
        if (car) gauge_on(car);
        car_release(car);
    } else if (glide == EXITING && state == EXTERIOR) {
        seated = glide = 0;
        gauge_off();
    }
}

/* ---- the camera updates ---- */
typedef void (*CameraUpdateFn)(void *camera, float elapsed);
static CameraUpdateFn photo_update, walk_update;
/* FM5's Autovista scene feeds the controller (0x52FF40) independently of the
   camera tick (0x2D3111). Its controller block at +0x100 is +0x110 in FF. */
/* The collision collector expects an owned ForzaCar reference and releases it
   at B98780. The FF garage has a sticky UICar but no Autovista scene. */
static void **(*scene_car)(void *, void **);
static void **(*car_shapes)(void *, void **);
static void **collision_car(void *scene, void **out) {
    if (scene) return scene_car(scene, out);
    *out = viewed_car();
    return out;
}
static void **collision_shapes(void *car, void **out) {
    if (car) return car_shapes(car, out);
    /* Same empty vector as F86B7A during a garage car change. */
    out[0] = out[1] = out[2] = NULL;
    return out;
}
/* The garage drives door events without an Autovista scene. Supply the
   moving panel to FF's own convex solver in model space. The hinge is
   authored, the sweep and panel margins are estimates. */
static void (*collect_shapes)(unsigned char *);
static void collect_walk_shapes(unsigned char *collector) {
    collect_shapes(collector);
    if (!active || glide || seated || photo_state != PHOTO_NONE) return;
    for (unsigned i = 0; i < spot_count; ++i) {
        const FvSpot *s = spots[i];
        if (door_phase[i] <= 0 || kind_of(s->part) != K_DOOR) continue;
        for (unsigned j = 0; j < ARRAY_COUNT(hinges); ++j) {
            if (hinges[j].car != s->car || !text_equal_ignore_case(s->part, hinges[j].part)) continue;
            float x = hinges[j].x, z = hinges[j].z;
            float side = x < 0 ? -1.f : 1.f;
            float reach = z - s->z;
            /* Raptor rear doors are rear hinged. Agera and Veneno lift. */
            float length = absf(reach) + 0.18f;
            float angle = swing(s, door_phase[i]);
            if (s->car == 1397 || s->car == 2042) {
                length = 0.53f;
            } else if (reach < 0) length = 0.68f;
            float dx = side * sinf_(angle), dz = (reach < 0 ? 1.f : -1.f) * cosf_(angle);
            float half = length * 0.5f;
            __declspec(align(16)) float box[20] = {
                x + half * dx, s->y + 0.16f, z + half * dz, 1,
                dx, 0, dz, 0, 0, 1, 0, 0, -dz, 0, dx, 0,
                half, 0.70f, 0.09f, 0
            };
            __declspec(align(16)) unsigned char shape[0x200] = {0};
            GAME(void *(*)(void *, const void *), 0xB2CDC0)(shape, box);
            GAME(void (*)(void *, const void *), 0xBA9A40)(collector + 8, shape);
            break;
        }
    }
}
static void walk_controls(unsigned char *camera) {
    float lx, ly, rx, ry;
    sticks(&lx, &ly, &rx, &ry);
    float axes[5] = {lx, ly, 0.0f, rx, ry};
    memory_copy(camera + 0x110, axes, sizeof axes);
}
static void on_walk_update(void *camera, float elapsed) {
    if (active && !glide && photo_state == PHOTO_NONE && camera == current_camera()) {
        for (unsigned i = 0; i < spot_count; ++i) {
            if (kind_of(spots[i]->part) != K_DOOR) continue;
            float step = elapsed / 0.6f;
            door_phase[i] = spot_open[i] ? minf(1.f, door_phase[i] + step) : maxf(0.f, door_phase[i] - step);
        }
        walk_controls(camera);
    }
    walk_update(camera, elapsed);
}
static void walk_page(int entering, ULONGLONG now) {
    unsigned char *camera = current_camera();
    if (!camera_is(camera, WALK_VTABLE)) return;
    /* FF consumes this once to initialize the exterior perimeter. The
       garage already dispatches the camera update at BA0EF7. */
    if (entering) {
        /* Camera manager caches the last state even across garage page changes. */
        *(int *)(camera + 0x74) = EXTERIOR;
        camera[0x291] = 1;
    }
    update_walk_pins(now);
}
/* Photo Mode's camera from the seat: its inner camera at the seat's eye, looking where the seat looked */
static void photo_at_seat(unsigned char *cam) {
    unsigned char *inner = *(unsigned char **)(cam + 0x78);
    if (!inner || *(void **)inner != fv_game + FREE_VTABLE) return;
    float angles[2] = {atan2f_(seat_pose[5], seat_pose[3]), asinf_(seat_pose[4])};
    memory_copy(inner + 0x190, seat_pose, 12);
    memory_copy(inner + 0x100, seat_pose, 12);
    memory_copy(inner + 0x1A0, seat_pose + 3, 12);
    memory_copy(inner + 0x1B4, angles, 8);
}
static void on_photo_update(void *camera, float elapsed) {
    if (active && photo_state != PHOTO_NONE && photo_state != PHOTO_RETURN) { /* (Photo Mode's camera: the game's) */
        if (photo_state == PHOTO_ASKED && fv_garage_photo_active()) photo_state = PHOTO_ON;
        photo_update(camera, elapsed);
        if (photo_state == PHOTO_ON && photo_place > 0 && camera == current_camera()) {
            __try {
                photo_at_seat((unsigned char *)camera);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
            }
            InterlockedDecrement(&photo_place);
        }
        return;
    }
    photo_update(camera, elapsed);
}

/* ---- the pad's reading ---- */
typedef void (*ReleaseFn)(void *slot);
static ReleaseFn release_a, release_b;
static volatile LONG synth_x; /* frames left to hold a press of X of ours */
/* What hide() took out of a slot's raw word this frame (polled_down still sees our presses), and when. */
/* The manager's pad slots (9 of 0x1480 bytes from +0x10, before the slot in use at +0xB8A8: FH2's 9 of 0x1300, +0xAB28)
   and what hide() took from each one's raw word, for our own reader (every pad: the player's may not be the one the
   game uses, with a second pad connected). */
enum { PAD_SLOTS = 9, PAD_FIRST = 0x10, PAD_STRIDE = 0x1480 };
static volatile LONG hidden_raw[PAD_SLOTS];
static volatile ULONGLONG hidden_at[PAD_SLOTS];
static int pad_slot_index(unsigned char *all, unsigned char *slot) {
    uintptr_t first = (uintptr_t)all + PAD_FIRST, at = (uintptr_t)slot;
    if (at < first || (at - first) % PAD_STRIDE || (at - first) / PAD_STRIDE >= PAD_SLOTS) return -1;
    return (int)((at - first) / PAD_STRIDE);
}
static void hide(unsigned char *slot) {
    if (photo_state == PHOTO_ON && !fv_garage_photo_active()) photo_state = PHOTO_BACK, photo_t = GetTickCount64();
    unsigned char *all = *(unsigned char **)(fv_game + INPUTS);
    if (!all || *(void **)all != fv_game + INPUTS_VTABLE) return;
    /* Every slot the manager updates, not only the one in use: the page may read the pad from another (the user: with
       RT held in the seat, X still changed the page's camera). The buttons are taken out of the reading (+0x78), its raw
       word (+0xC0) and marked taken (+0x1E8), as the Mod Platform's pad layer does. */
    unsigned long long controls = 0;
    if (active && photo_state != PHOTO_ON) { /* (Photo Mode has the pad) */
        controls = PAD_A | PAD_B | PAD_X | PAD_Y | PAD_BACK;
        if (photo_state == PHOTO_RETURN) controls &= ~(unsigned long long)PAD_X; /* (our X for the page's free look) */
        if (seated) controls |= PAD_RB;
        else controls |= CONTROL_RT; /* RT revs only in the seat */
    }
    /* (outside Forzavista nothing is hidden: the page has no use for Y, and our reader needs it as it is) */
    if (controls) {
        unsigned short raw = *(unsigned short *)(slot + 0xC0), taken = (unsigned short)(raw & controls);
        int k = pad_slot_index(all, slot);
        if (k >= 0 && taken) InterlockedOr(&hidden_raw[k], taken), hidden_at[k] = GetTickCount64();
        *(unsigned long long *)(slot + 0x78) &= ~controls;
        *(unsigned short *)(slot + 0xC0) &= (unsigned short)~controls;
        *(unsigned long long *)(slot + 0x1E8) |= controls;
    }
    if (synth_x > 0 && (!active || photo_state == PHOTO_RETURN) && *(unsigned char **)(all + CURRENT_INPUT) == slot) { /* our X: the page's Change Camera, for a frame */
        LONG left = InterlockedDecrement(&synth_x);
        if (left == 1) *(unsigned long long *)(slot + 0x78) |= PAD_X, *(unsigned short *)(slot + 0xC0) |= PAD_X;
    }
}
/* The controller's press query (game+0x1095100(slot, control), FH2's 0x106EEF0, the same code: 0 not pressed, as it
   answers for a taken control), called by the input's event builders at game+0x1094A00 and 0x10989E0: Forzavista's
   buttons answer 0 there while it's up, whatever else is held, so no page or handler acts on them (the user: A opened
   the page's Get In Car, X with RT held in the seat its Change Camera). */
enum { PRESS_QUERY = 0x1095100, PRESS_CALL_A = 0x1094A00, PRESS_CALL_B = 0x10989E0 };
typedef int (*PressFn)(void *slot, int control);
static PressFn press_a, press_b;
static int blocked(int control) {
    if (control < 0 || control > 63) return 0;
    unsigned long long bit = 1ull << control, controls = 0;
    if (active && photo_state != PHOTO_ON) controls = PAD_A | PAD_B | PAD_X | PAD_Y | PAD_BACK | (seated ? PAD_RB : CONTROL_RT);
    if (photo_state == PHOTO_RETURN) controls &= ~(unsigned long long)PAD_X;
    return (controls & bit) != 0;
}
static int on_press_a(void *slot, int control) { return blocked(control) ? 0 : press_a(slot, control); }
static int on_press_b(void *slot, int control) { return blocked(control) ? 0 : press_b(slot, control); }

static void on_release_a(void *slot) {
    release_a(slot);
    __try {
        if (slot) hide((unsigned char *)slot);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}
static void on_release_b(void *slot) {
    release_b(slot);
    __try {
        if (slot) hide((unsigned char *)slot);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

/* ---- the help bar ---- */
static const FvLanguage *language(void) {
    void *manager;
    unsigned char code[32];
    size_t length, capacity;
    if (memory_read(fv_game + TEXT_TABLES, &manager, sizeof(manager)) && manager &&
        memory_read((unsigned char *)manager + 0x30, code, sizeof(code))) {
        memory_copy(&length, code + 16, sizeof(length));
        memory_copy(&capacity, code + 24, sizeof(capacity));
        if (capacity == 15 && length >= 2 && length <= 3 && code[length] == 0)
            for (unsigned i = 0; i < ARRAY_COUNT(fv_languages); ++i)
                if (text_equal_ignore_case((const char *)code, fv_languages[i].code)) return &fv_languages[i];
    }
    return &fv_languages[0];
}
static void release_value(void *v) {
    if (v && InterlockedDecrement((volatile LONG *)((unsigned char *)v + 0x10)) == 0) GAME(void (*)(void *), RELEASE_VALUE)(v);
}
static void *property(void *object, void *which) {
    void *value = NULL;
    if (object && which) GAME(void **(*)(void *, void **, void *), PROPERTY)(object, &value, which);
    return value;
}
/* the label a slot has now (a reference), as the help bar keeps it: its XAML's on the bar, else the button's */
static void *label_of(void *bar, int slot) {
    void *button = GAME(void *(*)(void *, int), HELP_BUTTON)(bar, slot);
    if (!button) return NULL;
    void *attached = property(button, *(void **)(fv_game + ATTACHED_PROPERTY));
    int from_xaml = attached && ((unsigned char *)attached)[0x28];
    release_value(attached);
    void *which = from_xaml ? GAME(void *(*)(int), KEY_PROPERTY)(slot) : *(void **)(fv_game + LABEL_PROPERTY);
    return property(from_xaml ? bar : button, which);
}
/* A label is kept as its text. SET_LABEL (game+0xB39A50) sets a slot the page's XAML has on the bar (game+0xB98680);
   for any other slot it adds a new button (game+0xB23FA0) each call, so an existing button of ours gets its label
   property set instead (game+0x161FEA0, LABEL_PROPERTY). The page's own words come back from its XAML's, or by their
   HelpButtons ids (HelpButtons.str: IDS_GetInCar 0xC471, IDS_Back 0x8170, IDS_ChangeCamera 0x54EB, IDS_Gas 0xE9C9;
   IDS_TakePhoto 0x8A64 as garage photo's). */
enum { SET_PROPERTY = 0x161FEA0, LOCALIZED = 0x1260550 };
static wchar_t saved_text[SLOTS][64];
static unsigned char saved_have[SLOTS];
static void *saved_page;
static wchar_t shown[SLOTS][64];
static int from_xaml(void *bar, int slot, void **button_out) {
    void *button = GAME(void *(*)(void *, int), HELP_BUTTON)(bar, slot);
    *button_out = button;
    if (!button) return 0;
    void *attached = property(button, *(void **)(fv_game + ATTACHED_PROPERTY));
    int xaml = attached && ((unsigned char *)attached)[0x28];
    release_value(attached);
    return xaml;
}

/* ---- the pins on the page ----
   The garage's car page (A_InWorldCarSelectConfirm) gets a Canvas of 12 pin slots before its help panel, through the
   page's XAML as the game loads it (plugin.c). Furious Garage's pictures (FH3's look) when the mod's media folder has
   them; else the same pins drawn with the game's own shapes (Ellipse, Border, Path, as its pages use them): a white dot on a dark backing for every part in view, and for the one aimed at its
   icon on a dark rounded backing pointing down to a cyan dot, with an arrow for open / close. Each slot and its parts
   are found by x:Name (FrameworkElement.FindName, game+0xC923D0: it takes the name and gives the element unreferenced)
   and moved and switched with the game's property setter (game+0x161FEA0): Canvas.Left / Canvas.Top (game+0x3716848 /
   0x3716358, registered as "Left" / "Top"), UIElement.Opacity (0x370F228), Visibility (0x370DFD0); a value boxed by
   game+0x33C350 (float) / 0x33C2A0 (int). */
enum { FIND_NAME = 0xC923D0, CANVAS_LEFT = 0x3716848, CANVAS_TOP = 0x3716358, OPACITY = 0x370F228, VISIBILITY = 0x370DFD0,
       BOX_FLOAT = 0x33C350, BOX_INT = 0x33C2A0 };
enum { ICON_DOOR, ICON_HOOD, ICON_BOOT, ICON_ROOF, ICON_WING, ICON_LIGHTS, ICON_ENGINE, ICON_ENTER, ICONS };
/* in the pin's own place (96 x 160): FG's 56 x 56 icon box at (20, 38) on the backing */
static const char *const icon_paths[ICONS] = {
    "M31.9,84.1 L31.9,58.0 L44.0,47.9 L64.1,47.9 L64.1,84.1 L31.9,84.1 M52.0,66.0 L60.1,66.0",
    "M23.9,82.1 L72.1,82.1 M27.9,82.1 L27.9,72.0 L68.1,72.0 L68.1,82.1 M27.9,72.0 L46.0,53.9",
    "M23.9,82.1 L72.1,82.1 M27.9,82.1 L27.9,72.0 L68.1,72.0 L68.1,82.1 M68.1,72.0 L50.0,53.9",
    "M23.9,80.1 L72.1,80.1 M29.9,80.1 L35.9,68.0 L60.1,68.0 L66.1,80.1 M33.9,60.0 L62.1,60.0",
    "M25.9,64.0 L70.1,64.0 M25.9,70.0 L70.1,70.0 M35.9,70.0 L35.9,82.1 M60.1,70.0 L60.1,82.1",
    "M29.9,51.9 L42.0,51.9 L46.0,66.0 L42.0,80.1 L29.9,80.1 L29.9,51.9 M52.0,55.9 L70.1,49.9 M52.0,66.0 L72.1,66.0 M52.0,76.1 L70.1,82.1",
    "M48.0,45.9 L48.0,64.0 M37.9,51.9 L33.9,58.0 L31.9,66.0 L33.9,74.1 L40.0,82.1 L48.0,84.1 L56.1,82.1 L62.1,74.1 L64.1,66.0 L62.1,58.0 L58.1,51.9",
    "M31.9,74.1 L48.0,55.9 L64.1,74.1 M48.0,55.9 L48.0,86.1"};
static int icon_of(int kind) {
    return kind == K_DOOR || kind == K_WINDOW ? ICON_DOOR : kind == K_HOOD || kind == K_VENTS ? ICON_HOOD
         : kind == K_BOOT || kind == K_STORAGE ? ICON_BOOT : kind == K_ROOF ? ICON_ROOF : kind == K_WING ? ICON_WING
         : kind == K_HEADLIGHTS ? ICON_LIGHTS : kind == K_SEAT ? ICON_ENTER : ICON_ENGINE;
}

typedef struct {
    char *out;
    size_t n, cap;
    int ok;
} Text;
static void tput_n(Text *t, const char *s, size_t n) {
    if (!t->ok || n >= t->cap - t->n) { t->ok = 0; return; }
    memory_copy(t->out + t->n, s, n);
    t->n += n;
}
static void tput(Text *t, const char *s) { tput_n(t, s, text_length(s)); }
static void tnum(Text *t, unsigned v) {
    char d[12];
    unsigned k = 0;
    do d[k++] = (char)('0' + v % 10); while (v /= 10);
    while (k) tput_n(t, &d[--k], 1);
}
static void tname(Text *t, unsigned slot, const char *part) {
    tput(t, " x:Name=\"EOFV"), tnum(t, slot), tput(t, part), tput(t, "\"");
}
/* Furious Garage's pictures (tools/garage/vista_icons.py, FH3's), in its order (VISTA_PINS): a part's picture is its
   kind's, the closing one once it's open; the dot for the parts not aimed at. Each slot has all of them, one shown by
   opacity (a picture swapped on aim reloaded and blinked in Furious Garage). Without Extra Options' media, the drawn
   pins below. */
enum { PIN_DOT = 12, PIN_PICTURES = 14 };
static const char *const pin_names[PIN_PICTURES] = {"door_open", "door_close", "hood_open", "hood_close", "boot_open", "boot_close",
                                                    "roof_open", "roof_close", "wing_open", "wing_close", "lights", "engine",
                                                    "dot", "enter"};
static int pin_picture(unsigned spot) {
    int kind = kind_of(spots[spot]->part), open = spot_open[spot] != 0;
    if (kind == K_SEAT) return 13;
    if (kind == K_ENGINE) return 11;
    if (kind == K_HEADLIGHTS) return 10;
    int base = kind == K_HOOD || kind == K_VENTS ? 2 : kind == K_BOOT || kind == K_STORAGE ? 4 : kind == K_ROOF ? 6 : kind == K_WING ? 8 : 0;
    return base + open;
}
/* Last child of LayoutRoot covers the scene and the help panel together. */
static void finish_page(Text *t, const char *at, size_t length) {
    const char *close = text_find_unique(at, length, "</Grid>");
    if (close) {
        tput_n(t, at, (size_t)(close - at));
        tput(t, "<Border x:Name=\"EOFVBlack\" Background=\"#FF000000\" Opacity=\"0\" IsHitTestVisible=\"False\"/>");
        length -= (size_t)(close - at);
        at = close;
    }
    tput_n(t, at, length);
}
static size_t pins_xaml(const char *text, size_t length, char *out, size_t capacity) {
    static const char anchor[] = "<!-- Help Panel -->";
    if (!text_find(text, length, "x:Class=\"ForzaUI.Scenes.Anthem.A_InWorldCarSelectConfirm\""))
        return 0;
    if (text_find(text, length, "EOFV0")) return 0; /* the game's copy of the page is ours already */
    const char *at = text_find_unique(text, length, anchor);
    if (!at) return 0;
    Text t = {out, 0, capacity, 1};
    /* The page up to its help panel, the car's make logo and name (top left) and its stats (top right) in a Grid of
       ours (EOFVCarInfo), which Forzavista collapses while it's up (car_info_hide), as Furious Garage hides them. The
       two keep their own fade-in styles, untouched: a value set on them fought their transitions (shown in
       Forzavista, hidden outside it). They're the page's Grid's first two children, over each other, so a Grid of
       their own lays them out as before. */
    static const char name_tag[] =
        "<StackPanel Orientation=\"Horizontal\" Style=\"{StaticResource A_Style_FrameworkElement_DefaultTransition_0}\"";
    static const char stats_tag[] = "<Control Template=\"{StaticResource A_ControlTemplate_Control_GarageCarStatsBlock}\"";
    const char *name_at = text_find_unique(text, (size_t)(at - text), name_tag);
    const char *stats_at = text_find_unique(text, (size_t)(at - text), stats_tag);
    const char *stats_end = stats_at ? text_find(stats_at, (size_t)(at - stats_at), "/>") : NULL;
    if (name_at && stats_at && stats_end && name_at < stats_at) {
        stats_end += 2;
        tput_n(&t, text, (size_t)(name_at - text));
        tput(&t, "<Grid x:Name=\"EOFVCarInfo\">");
        tput_n(&t, name_at, (size_t)(stats_end - name_at));
        tput(&t, "</Grid>");
        tput_n(&t, stats_end, (size_t)(at - stats_end));
    } else {
        tput_n(&t, text, (size_t)(at - text));
    }
    if (fv_pins_media()) { /* Furious Garage's pictures (FH3's look), in the mod's media */
        tput(&t, "<!-- EO: Forzavista's pins --><Canvas IsHitTestVisible=\"False\">");
        for (unsigned i = 0; i < PIN_SLOTS; ++i) {
            tput(&t, "<Canvas"), tname(&t, i, ""), tput(&t, " IsHitTestVisible=\"False\" Canvas.Left=\"-5000\" Canvas.Top=\"-5000\">");
            for (unsigned k = 0; k < PIN_PICTURES; ++k) {
                char part[4] = {'P', (char)('0' + k / 10), (char)('0' + k % 10), 0};
                tput(&t, "<local:FZMaterial"), tname(&t, i, part), tput(&t, " ImageSource=\"" FV_PIN_PREFIX);
                /* the aimed part's picture as Furious Garage's (96x160); the dot picture (the parts not aimed at) a quarter of
                   its area (the user's ask): 48x80 with its centre (48, 136) kept on the part, so at (24, 68) */
                tput(&t, pin_names[k]), tput(&t, FV_PIN_SUFFIX "\"");
                tput(&t, k == PIN_DOT ? " Canvas.Left=\"24\" Canvas.Top=\"68\" Width=\"48\" Height=\"80\"" : " Width=\"96\" Height=\"160\"");
                tput(&t, " Opacity=\"");
                tput(&t, k == PIN_DOT ? "1" : "0"), tput(&t, "\"/>");
            }
            tput(&t, "</Canvas>");
        }
        tput(&t, "</Canvas>");
        finish_page(&t, at, length - (size_t)(at - text));
        if (!t.ok) return 0;
        out[t.n] = 0;
        return t.n;
    }
    tput(&t, "<!-- EO: Forzavista's pins --><Canvas IsHitTestVisible=\"False\">");
    for (unsigned i = 0; i < PIN_SLOTS; ++i) {
        tput(&t, "<Canvas"), tname(&t, i, ""), tput(&t, " Canvas.Left=\"-5000\" Canvas.Top=\"-5000\" Width=\"96\" Height=\"160\">");
        /* the part's dot (FG's pin_dot: a dark 40 disc, a white 22 one, at (48, 136)) */
        tput(&t, "<Canvas"), tname(&t, i, "D"), tput(&t, ">"
                  "<Ellipse Canvas.Left=\"28\" Canvas.Top=\"116\" Width=\"40\" Height=\"40\" Fill=\"#FF2E2E32\"/>"
                  "<Ellipse Canvas.Left=\"37\" Canvas.Top=\"125\" Width=\"22\" Height=\"22\" Fill=\"#FFFFFFFF\"/></Canvas>");
        /* the aimed one (FG's pin_<icon>: an 80 x 80 backing at (8, 26), corners of 12, its point 24 wide and 14 down,
           the cyan dot (18, its light middle 8) at (48, 136)); opaque shapes only: translucent ones showed as squares */
        tput(&t, "<Canvas"), tname(&t, i, "A"), tput(&t, " Opacity=\"0\">"
                  "<local:FZMaterial Canvas.Left=\"20\" Canvas.Top=\"26\" Width=\"56\" Height=\"80\" Color=\"#FF2A2A2E\"/>"
                  "<local:FZMaterial Canvas.Left=\"8\" Canvas.Top=\"38\" Width=\"80\" Height=\"56\" Color=\"#FF2A2A2E\"/>"
                  "<Ellipse Canvas.Left=\"8\" Canvas.Top=\"26\" Width=\"24\" Height=\"24\" Fill=\"#FF2A2A2E\"/>"
                  "<Ellipse Canvas.Left=\"64\" Canvas.Top=\"26\" Width=\"24\" Height=\"24\" Fill=\"#FF2A2A2E\"/>"
                  "<Ellipse Canvas.Left=\"8\" Canvas.Top=\"82\" Width=\"24\" Height=\"24\" Fill=\"#FF2A2A2E\"/>"
                  "<Ellipse Canvas.Left=\"64\" Canvas.Top=\"82\" Width=\"24\" Height=\"24\" Fill=\"#FF2A2A2E\"/>"
                  "<local:FZMaterial Canvas.Left=\"36\" Canvas.Top=\"106\" Width=\"24\" Height=\"3\" Color=\"#FF2A2A2E\"/>"
                  "<local:FZMaterial Canvas.Left=\"38\" Canvas.Top=\"109\" Width=\"20\" Height=\"3\" Color=\"#FF2A2A2E\"/>"
                  "<local:FZMaterial Canvas.Left=\"41\" Canvas.Top=\"112\" Width=\"14\" Height=\"3\" Color=\"#FF2A2A2E\"/>"
                  "<local:FZMaterial Canvas.Left=\"44\" Canvas.Top=\"115\" Width=\"8\" Height=\"3\" Color=\"#FF2A2A2E\"/>"
                  "<local:FZMaterial Canvas.Left=\"46\" Canvas.Top=\"118\" Width=\"4\" Height=\"2\" Color=\"#FF2A2A2E\"/>"
                  "<Ellipse Canvas.Left=\"39\" Canvas.Top=\"127\" Width=\"18\" Height=\"18\" Fill=\"#FF14C8FF\"/>"
                  "<Ellipse Canvas.Left=\"44\" Canvas.Top=\"132\" Width=\"8\" Height=\"8\" Fill=\"#FFBEF5FF\"/>");
        for (unsigned k = 0; k < ICONS; ++k) {
            char part[4] = {'K', (char)('0' + k), 0, 0};
            tput(&t, "<Canvas"), tname(&t, i, part), tput(&t, " Opacity=\"0\"><Path Stroke=\"#FFFFFFFF\" StrokeThickness=\"4\" Data=\"");
            tput(&t, icon_paths[k]), tput(&t, "\"/></Canvas>");
        }
        /* open / close: a cyan arrow at the backing's top right */
        tput(&t, "<Canvas"), tname(&t, i, "O"), tput(&t, " Opacity=\"0\"><Path Stroke=\"#FF14C8FF\" StrokeThickness=\"3\" Data=\"M76,44 L76,32 M71,37 L76,32 L81,37\"/></Canvas>");
        tput(&t, "<Canvas"), tname(&t, i, "C"), tput(&t, " Opacity=\"0\"><Path Stroke=\"#FF14C8FF\" StrokeThickness=\"3\" Data=\"M76,32 L76,44 M71,39 L76,44 L81,39\"/></Canvas>");
        tput(&t, "</Canvas></Canvas>");
    }
    tput(&t, "</Canvas>");
    finish_page(&t, at, length - (size_t)(at - text));
    if (!t.ok) return 0;
    out[t.n] = 0;
    return t.n;
}

/* a slot's elements: the slot, its dot, its aimed group, its icons, its open / close arrows */
enum { E_SLOT, E_DOT, E_AIMED, E_ICON, E_OPEN = E_ICON + ICONS, E_CLOSE, E_COUNT };
static void *pin_el[PIN_SLOTS][E_COUNT];
static void *pin_page;
static int pin_set[PIN_SLOTS][6]; /* x, y, aimed, icon, arrow (-1 none, 0 open, 1 close) as set, opacity */
static void set_number(void *el, unsigned prop, float v) {
    void *key = *(void **)(fv_game + prop), *box = NULL;
    if (!el || !key) return;
    GAME(void **(*)(void **, const float *), BOX_FLOAT)(&box, &v);
    if (!box) return;
    GAME(void (*)(void *, void *, void *), SET_PROPERTY)(el, key, box);
    release_value(box);
}
static void set_visibility(void *el, int collapsed) {
    void *key = *(void **)(fv_game + VISIBILITY), *box = NULL;
    int v = collapsed ? 2 : 0;
    if (!el || !key) return;
    GAME(void **(*)(void **, const int *), BOX_INT)(&box, &v);
    if (!box) return;
    GAME(void (*)(void *, void *, void *), SET_PROPERTY)(el, key, box);
    release_value(box);
}
static void *pic_el[PIN_SLOTS][PIN_PICTURES]; /* the pictures' (a page with Furious Garage's) */
static int pins_pictures;                      /* the page found has the pictures */
static void pins_forget(void) {
    for (unsigned i = 0; i < PIN_SLOTS; ++i) {
        for (unsigned e = 0; e < E_COUNT; ++e) release_value(pin_el[i][e]), pin_el[i][e] = NULL;
        for (unsigned k = 0; k < PIN_PICTURES; ++k) release_value(pic_el[i][k]), pic_el[i][k] = NULL;
    }
    pin_page = NULL, pins_pictures = 0;
}
static void *find_named(void *page, unsigned slot, const char *part) {
    wchar_t name[16];
    unsigned n = 0;
    for (const char *c = "EOFV"; *c; ++c) name[n++] = (wchar_t)*c;
    if (slot >= 10) name[n++] = (wchar_t)(L'0' + slot / 10);
    name[n++] = (wchar_t)(L'0' + slot % 10);
    for (const char *c = part; *c; ++c) name[n++] = (wchar_t)*c;
    name[n] = 0;
    void *string = NULL;
    GAME(void **(*)(void **, const wchar_t *), MAKE_STRING)(&string, name);
    void *el = string ? GAME(void *(*)(void **, void *), FIND_NAME)(&string, page) : NULL; /* takes the name */
    if (el) InterlockedIncrement((volatile LONG *)((unsigned char *)el + 0x10));
    return el;
}
/* Found again whenever the page changes, on every Forzavista start (pins_refind: a car's page may be made again at the
   same address), and, while not found, every half second: a page ticked before its tree is built finds nothing, and
   that wasn't tried again (the user: pins only on the first car). */
static volatile LONG pins_refind = 1, info_refind = 1;
static ULONGLONG pins_tried;
static int pins_find(void *page) {
    ULONGLONG now = GetTickCount64();
    int found = pin_page == page && pin_el[0][E_SLOT] != NULL;
    if (pin_page == page && !InterlockedExchange(&pins_refind, 0) && (found || now - pins_tried < 500)) return found;
    pins_tried = now;
    pins_forget();
    pin_page = page;
    static const char *const parts[E_COUNT] = {"", "D", "A", "K0", "K1", "K2", "K3", "K4", "K5", "K6", "K7", "O", "C"};
    for (unsigned i = 0; i < PIN_SLOTS; ++i) {
        for (unsigned e = 0; e < E_COUNT; ++e) {
            wchar_t name[16];
            unsigned n = 0;
            for (const char *c = "EOFV"; *c; ++c) name[n++] = (wchar_t)*c;
            if (i >= 10) name[n++] = (wchar_t)(L'0' + i / 10);
            name[n++] = (wchar_t)(L'0' + i % 10);
            for (const char *c = parts[e]; *c; ++c) name[n++] = (wchar_t)*c;
            name[n] = 0;
            void *string = NULL;
            GAME(void **(*)(void **, const wchar_t *), MAKE_STRING)(&string, name);
            void *el = string ? GAME(void *(*)(void **, void *), FIND_NAME)(&string, page) : NULL; /* takes the name */
            if (el) InterlockedIncrement((volatile LONG *)((unsigned char *)el + 0x10));
            pin_el[i][e] = el;
        }
        for (unsigned k = 0; k < 6; ++k) pin_set[i][k] = -9999;
        if (pin_el[i][E_SLOT] && !pin_el[i][E_DOT]) /* no drawn dot: the pictures */
            for (unsigned k = 0; k < PIN_PICTURES; ++k) {
                char part[4] = {'P', (char)('0' + k / 10), (char)('0' + k % 10), 0};
                pic_el[i][k] = find_named(page, i, part);
            }
    }
    pins_pictures = pic_el[0][PIN_DOT] != NULL;
    return pin_el[0][E_SLOT] != NULL;
}
/* The car's make logo and name, and its stats (our unstyled Grid EOFVCarInfo around them): Opacity 0 while Forzavista
   is up, 1 otherwise (Opacity only: their own transition styles animate the two inside, not our Grid; a parent's
   Opacity multiplies theirs). More than one instance of the page can be updated at once (its free look's transition
   makes a new one while the old one goes), so each page has its own Grid and what was last written to it: written
   again only when it differs. */
#define INFO_PAGES 4
static struct { void *page, *el; int written; ULONGLONG tried; } info[INFO_PAGES];
static unsigned info_next;
static void car_info_hide(void *page, ULONGLONG now) {
    unsigned k = 0;
    while (k < INFO_PAGES && info[k].page != page) ++k;
    if (k == INFO_PAGES || InterlockedExchange(&info_refind, 0)) {
        if (k == INFO_PAGES) k = info_next++ % INFO_PAGES;
        release_value(info[k].el);
        info[k].page = page, info[k].el = NULL, info[k].written = -1, info[k].tried = 0;
    }
    if (!info[k].el && now - info[k].tried > 500) {
        info[k].tried = now;
        void *string = NULL;
        GAME(void **(*)(void **, const wchar_t *), MAKE_STRING)(&string, L"EOFVCarInfo");
        void *el = string ? GAME(void *(*)(void **, void *), FIND_NAME)(&string, page) : NULL; /* takes the name */
        if (el) InterlockedIncrement((volatile LONG *)((unsigned char *)el + 0x10));
        info[k].el = el, info[k].written = -1;
    }
    int want = active ? 0 : 1;
    if (!info[k].el || info[k].written == want || (info[k].written < 0 && want)) return; /* (never touched until hidden) */
    set_number(info[k].el, OPACITY, (float)want);
    info[k].written = want;
}
static void pins_tick(void *page, ULONGLONG now) {
    if (!pins_find(page)) return;
    int show = active && !seated && !glide && now - pin_frame < 300;
    for (unsigned i = 0; i < PIN_SLOTS; ++i) {
        int *set = pin_set[i];
        int x = show && i < spot_count ? pin_x[i] : -5000, y = show && i < spot_count ? pin_y[i] : -5000;
        if (x != set[0] || y != set[1]) {
            set_number(pin_el[i][E_SLOT], CANVAS_LEFT, (float)x);
            set_number(pin_el[i][E_SLOT], CANVAS_TOP, (float)y);
            set[0] = x, set[1] = y;
        }
        if (x <= -5000) continue;
        int opacity = (int)(255.f * pin_alpha(i, now));
        if (set[5] != opacity) {
            set_number(pin_el[i][E_SLOT], OPACITY, (float)opacity / 255.f);
            set[5] = opacity;
        }
        if (door_action[i] && now - door_action[i] < 1000) continue;
        if (pins_pictures) { /* the dot, or (aimed) the part's picture */
            int aimed = (int)i == near_spot, picture = aimed ? pin_picture(i) : PIN_DOT;
            if (picture != set[3]) {
                if (set[3] >= 0 && set[3] < PIN_PICTURES) set_number(pic_el[i][set[3]], OPACITY, 0.0f);
                else
                    for (unsigned k = 0; k < PIN_PICTURES; ++k) set_number(pic_el[i][k], OPACITY, 0.0f);
                set_number(pic_el[i][picture], OPACITY, 1.0f);
                set[3] = picture;
            }
            continue;
        }
        int kind = kind_of(spots[i]->part), aimed = (int)i == near_spot, icon = icon_of(kind);
        int arrow = kind == K_SEAT ? -1 : kind == K_HEADLIGHTS ? (lights_on ? 1 : 0) : (spot_open[i] ? 1 : 0);
        if (aimed != set[2]) {
            set_number(pin_el[i][E_DOT], OPACITY, aimed ? 0.0f : 1.0f);
            set_number(pin_el[i][E_AIMED], OPACITY, aimed ? 1.0f : 0.0f);
            set[2] = aimed;
        }
        if (icon != set[3]) {
            for (unsigned k = 0; k < ICONS; ++k) set_number(pin_el[i][E_ICON + k], OPACITY, (int)k == icon ? 1.0f : 0.0f);
            set[3] = icon;
        }
        if (arrow != set[4]) {
            set_number(pin_el[i][E_OPEN], OPACITY, arrow == 0 ? 1.0f : 0.0f);
            set_number(pin_el[i][E_CLOSE], OPACITY, arrow == 1 ? 1.0f : 0.0f);
            set[4] = arrow;
        }
    }
}

static void put_label(void *bar, int slot, const wchar_t *text) {
    void *button = NULL;
    int xaml = from_xaml(bar, slot, &button);
    if (!button && !text[0]) return; /* nothing to hide */
    void *label = NULL;
    GAME(void **(*)(void **, const wchar_t *), MAKE_STRING)(&label, text);
    if (!label) return;
    if (button && !xaml) {
        GAME(void (*)(void *, void *, void *), SET_PROPERTY)(button, *(void **)(fv_game + LABEL_PROPERTY), label);
        release_value(label);
        set_visibility(button, !text[0]); /* an empty one of ours: its button hidden, not a bare icon */
    } else {
        GAME(void (*)(void *, int, void **), SET_LABEL)(bar, slot, &label); /* takes the label */
    }
}
static void set_label(void *bar, int slot, const wchar_t *text) {
    unsigned n = 0;
    while (text[n] && n < 63) ++n;
    if (n == (unsigned)lstrlenW(shown[slot]) && memory_equal(shown[slot], text, n * sizeof(wchar_t)) && shown[slot][0] != 1) return;
    put_label(bar, slot, text);
    memory_copy(shown[slot], text, n * sizeof(wchar_t));
    shown[slot][n] = 0;
}
static void forget_labels(void) {
    for (int i = 0; i < SLOTS; ++i) saved_have[i] = 0, shown[i][0] = 1, shown[i][1] = 0;
    saved_page = NULL;
}
static const int ours[] = {SLOT_A, SLOT_B, SLOT_X, SLOT_Y, SLOT_VIEW, SLOT_RB, SLOT_RT, SLOT_LS, SLOT_RS};
static void save_labels(void *page, void *bar) {
    if (saved_page == page) return;
    forget_labels();
    for (unsigned i = 0; i < ARRAY_COUNT(ours); ++i) {
        int s = ours[i];
        void *label = label_of(bar, s);
        const wchar_t *text = label ? *(const wchar_t **)((unsigned char *)label + 0x28) : NULL;
        unsigned n = 0;
        while (text && text[n] && n < 63) saved_text[s][n] = text[n], ++n;
        saved_text[s][n] = 0;
        saved_have[s] = 1;
        release_value(label);
    }
    saved_page = page;
}
static int localized(unsigned id, wchar_t out[64]) {
    void *loc = NULL;
    out[0] = 0;
    GAME(void **(*)(void **, const char *, unsigned), LOCALIZED)(&loc, "HelpButtons", id);
    if (!loc) return 0;
    void **vt = *(void ***)loc;
    const wchar_t *text = ((const wchar_t *(*)(void *))vt[7])(loc);
    unsigned n = 0;
    while (text && text[n] && n < 63) out[n] = text[n], ++n;
    out[n] = 0;
    ((void (*)(void *))vt[3])(loc);
    return n > 0;
}
static void restore_labels(void *page) {
    void *bar = page ? GAME(void *(*)(void *), HELP_BAR)(page) : NULL;
    if (bar) {
        static const struct { int slot; unsigned id; } page_words[] = {
            {SLOT_A, 0xC471}, {SLOT_B, 0x8170}, {SLOT_X, 0x54EB}, {SLOT_RT, 0xE9C9}};
        for (unsigned i = 0; i < ARRAY_COUNT(ours); ++i) {
            int s = ours[i];
            if (s == SLOT_Y) continue; /* Forzavista's own prompt: labels() */
            wchar_t text[64];
            text[0] = 0;
            if (saved_page == page && saved_have[s]) memory_copy(text, saved_text[s], sizeof text);
            for (unsigned k = 0; !text[0] && k < ARRAY_COUNT(page_words); ++k)
                if (page_words[k].slot == s) localized(page_words[k].id, text);
            put_label(bar, s, text);
        }
    }
    forget_labels();
}
static void part_label(wchar_t *out, unsigned capacity, const FvLanguage *l, int spot) {
    const FvSpot *v = spots[spot];
    int kind = kind_of(v->part), open = spot_open[spot];
    const wchar_t *text;
    if (kind == K_SEAT) text = l->words[FV_GET_IN];
    else if (kind == K_HEADLIGHTS) text = l->words[lights_on ? FV_LIGHTS_OFF : FV_LIGHTS_ON];
    else text = NULL;
    unsigned n = 0;
    if (text) {
        while (text[n] && n + 1 < capacity) out[n] = text[n], ++n;
        out[n] = 0;
        return;
    }
    unsigned len = (unsigned)text_length(v->part);
    char a = len >= 2 ? v->part[len - 2] : 0, b = len >= 1 ? v->part[len - 1] : 0;
    a = a >= 'A' && a <= 'Z' ? (char)(a + 32) : a, b = b >= 'A' && b <= 'Z' ? (char)(b + 32) : b;
    int left = (a == 'l' && (b == 'f' || b == 'r')), rear = (b == 'r' && (a == 'l' || a == 'r'));
    int word = kind == K_DOOR ? (rear ? (left ? FV_PART_DOORLR : FV_PART_DOORRR) : left ? FV_PART_DOORLF : FV_PART_DOORRF)
             : kind == K_WINDOW ? FV_PART_WINDOW : kind == K_HOOD ? FV_PART_HOOD : kind == K_BOOT ? FV_PART_TRUNK
             : kind == K_ROOF ? FV_PART_ROOF : kind == K_WING ? FV_PART_AERO : kind == K_STORAGE ? FV_PART_STORAGE : FV_PART_VENTS;
    const wchar_t *form = l->words[open ? FV_CLOSE : FV_OPEN], *name = l->words[word];
    int put = 0;
    for (const wchar_t *f = form; *f && n + 1 < capacity;) {
        if (f[0] == L'{' && f[1] == L'p' && f[2] == L'a' && f[3] == L'r' && f[4] == L't' && f[5] == L'}') {
            for (const wchar_t *p = name; *p && n + 1 < capacity; ++p) out[n++] = *p;
            f += 6, put = 1;
        } else {
            out[n++] = *f++;
        }
    }
    if (!put) {
        if (n + 1 < capacity) out[n++] = L' ';
        for (const wchar_t *p = name; *p && n + 1 < capacity; ++p) out[n++] = *p;
    }
    out[n] = 0;
}
static ULONGLONG y_again_until, labels_again_until;
static const wchar_t *take_photo_text(void) { /* HelpButtons IDS_TakePhoto, when Extra Options' garage Photo Mode is there */
    static wchar_t text[64];
    if (!text[0] && fv_garage_photo_available()) localized(0x8A64, text);
    return text;
}
static void labels(void *page) {
    void *bar = GAME(void *(*)(void *), HELP_BAR)(page);
    if (!bar) return;
    const FvLanguage *l = language();
    if (!active) {
        if (saved_page) restore_labels(page);
        {
            /* put again on every update for a second after Forzavista (both ways out, the seat's B then walking round's,
               may leave the page made again by its free-look transition or our button collapsed); then only on a change */
            if (page != page_now || GetTickCount64() < y_again_until) shown[SLOT_Y][0] = 1;
            set_label(bar, SLOT_Y, l->words[FV_FORZAVISTA]);
        }
        return;
    }
    save_labels(page, bar);
    if (GetTickCount64() < labels_again_until) /* (every slot of ours put again, whatever the page did) */
        for (unsigned i = 0; i < ARRAY_COUNT(ours); ++i) shown[ours[i]][0] = 1, shown[ours[i]][1] = 0;
    static wchar_t a[64];
    if (seated) {
        set_label(bar, SLOT_A, l->words[engine_on ? FV_ENGINE_OFF : FV_ENGINE_ON]);
        set_label(bar, SLOT_B, l->words[FV_GET_OUT]);
        set_label(bar, SLOT_X, l->words[lights_on ? FV_LIGHTS_OFF : FV_LIGHTS_ON]);
        void *car = viewed_car();
        int wipers = car && engine_on && has_wipers(car);
        car_release(car);
        set_label(bar, SLOT_Y, wipers ? l->words[wipers_on ? FV_WIPERS_OFF : FV_WIPERS_ON] : L"");
        set_label(bar, SLOT_RB, l->words[FV_HAZARDS]);
        set_label(bar, SLOT_RT, l->words[FV_GAS]);
        set_label(bar, SLOT_LS, L"");
        set_label(bar, SLOT_VIEW, take_photo_text());
    } else {
        a[0] = 0;
        if (near_spot >= 0 && near_spot < (int)spot_count && !glide) part_label(a, 64, l, near_spot);
        set_label(bar, SLOT_A, a);
        set_label(bar, SLOT_B, l->words[FV_BACK]);
        set_label(bar, SLOT_X, L"");
        set_label(bar, SLOT_Y, L"");
        set_label(bar, SLOT_RB, L"");
        set_label(bar, SLOT_RT, L"");
        set_label(bar, SLOT_LS, l->words[FV_WALK]);
        set_label(bar, SLOT_VIEW, glide ? L"" : take_photo_text());
    }
    set_label(bar, SLOT_RS, l->words[FV_LOOK]);
}

/* ---- Forzavista on and off, A and the seat (the page's update: the game's UI thread) ---- */
static ULONGLONG rate_restore_at;
static void begin(void) {
    void *car = viewed_car();
    if (!car) {
        fv_log("FORZAVISTA: no car on the garage's page.\r\n");
        return;
    }
    load_spots(car);
    showroom_on(car); /* (its own __try) */
    hold_rate(car); /* (the garage's cutscene, paused for free look, may have left it at 0) */
    for (unsigned i = 0; i < spot_count; ++i)
        if (kind_of(spots[i]->part) < K_HEADLIGHTS) car_event(car, spots[i]->part, 0); /* closed, as we think */
    engine_on = 1, hazards_on = 0, wipers_on = 0, wipe_t = 0;
    set_lights(car, 0);
    car_release(car);
    glide = 0, near_spot = -1, seated = 0, photo_state = PHOTO_NONE;
    InterlockedExchange(&pins_refind, 1);
    InterlockedExchange(&active, 1);
#ifdef EO_RUNTIME_DIAGNOSTICS
    fv_log("FORZAVISTA: on.\r\n");
#endif
}
static void end(void *page) {
    InterlockedExchange64(&sweep_until, 0);
    void *car = viewed_car();
    showroom_off(car);
    gauge_off();
    if (car) {
        /* shut at once, as the game's CloseUICarDoor does (rate 100); the car's own rate back a moment later */
        if (rate_car == car) GAME(void (*)(void *, float), SET_RATE)(car, 100.0f);
        rate_restore_at = GetTickCount64() + 500;
        for (unsigned i = 0; i < spot_count; ++i)
            if (spot_open[i] && kind_of(spots[i]->part) < K_HEADLIGHTS) car_event(car, spots[i]->part, 0), spot_open[i] = 0;
        if (hazards_on) set_hazards(car, 0);
        if (!engine_on) set_engine(car, 1); /* the page's: running */
        GAME(void (*)(void *, unsigned char), LIGHTS_OWN)(car, 0);
        car_release(car);
    }
    lights_car = 0, wipe_car = 0, wipers_on = 0, day_renderer = 0, hazard_car = 0;
    aero_car = NULL, aero_open = 0;
    if (page && camera_is(current_camera(), WALK_VTABLE)) garage_camera(1);
    InterlockedExchange(&active, 0);
    seated = 0, glide = 0, photo_state = PHOTO_NONE, photo_place = 0;
    if (page) {
        restore_labels(page);
        if (we_turned_free_look) InterlockedExchange(&synth_x, 3); /* back to the page's cutscene camera, as X does */
    }
    we_turned_free_look = 0;
    y_again_until = GetTickCount64() + 1000;
#ifdef EO_RUNTIME_DIAGNOSTICS
    fv_log("FORZAVISTA: off.\r\n");
#endif
}
static void act(void *page, int spot) {
    void *car = viewed_car();
    if (!car) return;
    const FvSpot *v = spots[spot];
    int kind = kind_of(v->part);
    if (kind == K_SEAT) {
        enter_seat(car, v->car);
    } else if (kind == K_HEADLIGHTS) {
        set_lights(car, !lights_on);
    } else {
        if (kind == K_DOOR) door_action[spot] = pin_frame;
        spot_open[spot] = !spot_open[spot];
        car_event(car, v->part, spot_open[spot]);
    }
    (void)page;
    car_release(car);
}
static void seat_buttons(void *page, unsigned down) {
    void *car = viewed_car();
    if (!car) return;
    if (down & PAD_A) set_engine(car, !engine_on);
    if (down & PAD_X) set_lights(car, !lights_on);
    if (down & PAD_RB) set_hazards(car, !hazards_on);
    if ((down & PAD_Y) && engine_on && has_wipers(car)) {
        wipers_on = !wipers_on;
    }
    car_release(car);
    if (down & PAD_B) {
        unsigned char *cam = current_camera();
        if (camera_is(cam, WALK_VTABLE) && *(int *)(cam + 0x74) == INTERIOR)
            transition(cam, EXITING);
    } else if (down & PAD_BACK) {
        unsigned char *view = *(unsigned char **)(fv_game + VIEW);
        if (!view) return;
        memory_copy(seat_pose, view + 0x1D0 + 48, 12);
        memory_copy(seat_pose + 3, view + 0x1D0 + 32, 12);
        if (fv_garage_photo_start(page))
            photo_state = PHOTO_ASKED, photo_t = GetTickCount64(), photo_place = 30;
    }
}
/* The buttons, read from the current pad's word each page update (as garage photo reads View): the game only takes a
   button through the release above when the page uses it, and a taken one leaves its reading, so neither would do. */
/* Our buttons, pressed since the last page update: held on any of the manager's pad slots (their raw words, with what
   hide() took from them) or any XInput pad, a press counted once on the whole (one pad sits in more than one slot). */
static unsigned polled_down(void) {
    static unsigned short was;
    unsigned short held = 0;
    unsigned char *all = *(unsigned char **)(fv_game + INPUTS);
    ULONGLONG now = GetTickCount64();
    if (all && *(void **)all == fv_game + INPUTS_VTABLE) {
        for (unsigned k = 0; k < PAD_SLOTS; ++k) {
            unsigned short raw = *(unsigned short *)(all + PAD_FIRST + k * PAD_STRIDE + 0xC0);
            LONG taken = InterlockedExchange(&hidden_raw[k], 0);
            if (now - hidden_at[k] < 100) raw |= (unsigned short)taken;
            held |= raw;
        }
    }
    float lx, ly, rx, ry;
    sticks(&lx, &ly, &rx, &ry); /* (loads XInput once) */
    for (unsigned i = 0; xinput && i < 4; ++i) {
        XState st;
        zero(&st, sizeof st);
        if (!xinput(i, &st)) held |= st.pad.buttons;
    }
    held &= POLLED;
    unsigned short down = (unsigned short)(held & ~was);
    was = held;
    return down;
}

static int page_ready(unsigned char *page) {
    unsigned char *behavior = *(unsigned char **)(page + 0x310);
    return behavior && !*(void **)(page + 0x2A0) && behavior[0x78];
}
/* The garage normally animates a page change. Walkaround reuses the
   page, so fade its LayoutRoot across the camera and label swap. */
static unsigned pending_button;
static ULONGLONG swap_at, reveal_at;
static int fading;
static void *pending_page;

static unsigned transition_buttons(void *page, unsigned down, ULONGLONG now) {
    if (pending_button) {
        if (page != pending_page || now > swap_at + 500) {
            pending_button = 0;
            reveal_at = now;
            return 0;
        }
        if (now < swap_at) return 0;
        unsigned button = pending_button;
        pending_button = 0;
        reveal_at = now + 40;
        return button;
    }
    if (fading && now < reveal_at) return 0;
    if (!want_free_look && !synth_x && !glide && !seated && photo_state == PHOTO_NONE) {
        if (!active && (down & PAD_Y) && page_ready(page)) pending_button = PAD_Y;
        else if (active && (down & PAD_B)) pending_button = PAD_B;
        if (pending_button) {
            pending_page = page;
            swap_at = now + 130;
            fading = 1;
            return 0;
        }
    }
    return down;
}
static void fade_page(void *page, ULONGLONG now) {
    if (!fading) return;
    float t;
    if (pending_button) t = (float)(swap_at - now) / 130.f;
    else if (want_free_look && now < want_until) {
        reveal_at = now + 40;
        t = 0;
    } else if (now <= reveal_at) t = 0;
    else t = minf(1.f, (float)(now - reveal_at) / 220.f);
    /* Free look can rebuild the page. Resolve the live element each tick. */
    float alpha = t * t * (3.f - 2.f * t);
    for (int black = 1; black >= 0; --black) {
        void *name = NULL;
        GAME(void **(*)(void **, const wchar_t *), MAKE_STRING)(&name, black ? L"EOFVBlack" : L"LayoutRoot");
        void *el = name ? GAME(void *(*)(void **, void *), FIND_NAME)(&name, page) : NULL;
        if (!el) continue;
        set_number(el, OPACITY, black ? 1.f - alpha : alpha);
        break;
    }
    if (!pending_button && t >= 1.f) fading = 0;
}
static void page_tick(void *page) {
    ULONGLONG now = GetTickCount64();
    int fresh = InterlockedExchange(&page_new, 0);
    if (fresh) { /* (a new page: as if never seen) */
        forget_labels();
        InterlockedExchange(&pins_refind, 1), InterlockedExchange(&info_refind, 1);
        page_now = NULL;
    }
    if (page != page_now && saved_page && saved_page != page) forget_labels(); /* a new page: its own labels */
    unsigned down = (unsigned)InterlockedExchange(&pressed, 0);
    down |= polled_down();
    down = transition_buttons(page, down, now);
    if (!active && rate_car && now > rate_restore_at) { /* after Forzavista: the car's own animation rate */
        void *car = viewed_car();
        if (car == rate_car) release_rate(car);
        else rate_car = NULL, rate_saved = -1.0f;
        car_release(car);
    }
    if (active || (rate_car && now <= rate_restore_at)) { /* the car's animation kept running (see wants_tick) */
        void *car = viewed_car();
        if (car) {
            __try {
                if (active && !seated) hold_rate(car);
                if (active) showroom_tick(car), aero_tick(car);
                wants_tick(car);
                static ULONGLONG lit;
                hazards_tick(car, lit ? minf(0.1f, (float)(now - lit) / 1000.0f) : 0.0f); /* (also the 500 ms after) */
                lit = now;
                void *twins[4];
                unsigned n = twins_of(car, twins, 4);
                for (unsigned i = 0; i < n; ++i) {
                    if (active) GAME(void (*)(void *, float), SET_RATE)(twins[i], 1.0f);
                    wants_tick(twins[i]);
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {
            }
        }
        car_release(car);
    }
    if (!active) {
        if (want_free_look) {
            if (camera_is(current_camera(), ORBIT_VTABLE)) want_free_look = 0, begin();
            else if (now > want_until) want_free_look = 0, fv_log("FORZAVISTA: the garage's orbit camera didn't come.\r\n");
        } else if (down & PAD_Y) {
            int ready = page_ready((unsigned char *)page);
            if (ready && camera_is(current_camera(), ORBIT_VTABLE)) begin();
            else if (ready) { /* the page's free look first: X pressed for the player, so the page's own toggle agrees */
                InterlockedExchange(&synth_x, 3);
                we_turned_free_look = 1;
                want_free_look = 1, want_until = now + 3000;
            }
        }
    } else if (photo_state != PHOTO_NONE) { /* Photo Mode from the seat or walking round, or back from it */
        if (photo_state == PHOTO_ASKED && now - photo_t > 5000) photo_state = PHOTO_BACK, photo_t = now; /* (it didn't come) */
        /* Back: Extra Options' garage Photo Mode is a flow from the car page and back to it, a new instance of the page
           with the page's own camera (its free look off). Forzavista goes on there as it began: once the page is ready,
           X for the page's free look (the orbit camera), then the cached walkaround camera again
           including its interior state. If the orbit camera doesn't come within 3 s, Forzavista ends (the page as it is). */
        if (photo_state == PHOTO_BACK && now - photo_t > 400 && (page_ready((unsigned char *)page) || now - photo_t > 3000)) {
            photo_state = PHOTO_RETURN, photo_t = now, photo_step = 0;
        }
        if (photo_state == PHOTO_RETURN) {
            if (photo_step == 0 && page_ready((unsigned char *)page)) {
                if (camera_is(current_camera(), ORBIT_VTABLE)) photo_step = 2;
                else InterlockedExchange(&synth_x, 3), photo_step = 1, photo_t = now;
            } else if (photo_step == 1 && camera_is(current_camera(), ORBIT_VTABLE)) {
                photo_step = 2;
            } else if (photo_step < 2 && now - photo_t > 3000) {
                fv_log("FORZAVISTA: after Photo Mode the orbit camera didn't come; Forzavista ended.\r\n");
                photo_state = PHOTO_NONE;
                we_turned_free_look = 0; /* (the page's free look is off: no X on the way out) */
                end(page);
            }
            if (photo_state == PHOTO_RETURN && photo_step == 2) {
                InterlockedExchange(&pins_refind, 1);
                if (seated) {
                    garage_camera(3);
                    unsigned char *cam = current_camera();
                    if (!camera_is(cam, WALK_VTABLE) || *(int *)(cam + 0x74) != INTERIOR) {
                        gauge_off();
                        seated = 0;
                    }
                }
                labels_again_until = now + 1500; /* (the page sets its own words as its free look comes: ours again) */
                we_turned_free_look = 1; /* (our X turned it on: one again on the way out) */
                photo_state = PHOTO_NONE;
            }
        }
    } else if (glide) {
        check_transition();
        if (glide && now >= transition_deadline) {
            fv_log("FORZAVISTA: interrupted seat transition, returning to the garage.\r\n");
            end(page);
        }
    } else if (seated) {
        if (down) seat_buttons(page, down);
        void *car = viewed_car();
        static ULONGLONG last;
        float before = wipe_t;
        if (car) wipers_tick(car, last ? minf(0.1f, (float)(now - last) / 1000.0f) : 0.0f);
        if (car && wipe_car && !glide && photo_state == PHOTO_NONE) {
            if (!sweep_until || wipe_t < before)
                InterlockedIncrement(&sweep_serial);
            /* A slow frame must not cut off a 1.2 second sample. */
            InterlockedExchange64(&sweep_until, now + 1250);
        } else InterlockedExchange64(&sweep_until, 0);
        last = now;
        car_release(car);
    } else {
        int entering = camera_is(current_camera(), ORBIT_VTABLE);
        if (entering) {
            garage_camera(3);
            if (!camera_is(current_camera(), WALK_VTABLE)) {
                fv_log("FORZAVISTA: native walkaround unavailable.\r\n");
                end(page);
                return;
            }
        }
        seat_request = 0;
        walk_page(entering, now);
        if (last_push != now || down) last_push = 0;
        if (down & PAD_B) {
            end(page);
        } else if ((down & PAD_BACK) && fv_garage_photo_start(page)) { /* Photo Mode from where we stand */
            photo_state = PHOTO_ASKED, photo_t = now, photo_place = 0;
        } else if ((down & PAD_A) && near_spot >= 0 && near_spot < (int)spot_count) {
            act(page, near_spot);
        } else if (!down && seat_request && spot_count) {
            last_push = 0;
            void *car = viewed_car();
            if (car) enter_seat(car, spots[0]->car);
            car_release(car);
        }
    }
    labels(page);
    __try {
        pins_tick(page, now);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    __try {
        car_info_hide(page, now);
        fade_page(page, now);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    page_now = page;
}

typedef void (*PageFn)(void *page);
static PageFn page_update, page_init;
/* A new instance of the page (each car viewed: its set-up, vtable slot game+0x2E3CC40, shared with garage photo, chained):
   its help bar and pins are its own, found and set again (the user: Y Forzavista and the pins only on the first car;
   a later page can sit at the same address, so the page pointer alone didn't tell). */
static void on_page_init(void *page) {
    page_init(page);
    InterlockedExchange(&page_new, 1);
}
static void on_page_update(void *page) {
    page_update(page);
    __try {
        page_tick(page);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

/* ---- start ---- */
static int slot_is(unsigned slot, unsigned expect) {
    void *value;
    return memory_read_pointer(fv_game + slot, &value) && value == fv_game + expect;
}
static int slot_set(unsigned slot) {
    void *value;
    return memory_read_pointer(fv_game + slot, &value) && value;
}
/* the rel32 call or jump at `at` goes to game+target */
static int branches_to(const unsigned char *at, unsigned target) {
    unsigned char code[5];
    int rel;
    if (!memory_read(at, code, 5) || (code[0] != 0xE8 && code[0] != 0xE9)) return 0;
    memory_copy(&rel, code + 1, 4);
    return at + 5 + rel == fv_game + target;
}
typedef struct {
    unsigned rva;
    unsigned char size, bytes[20];
} Code;
static const Code code[] = {
    {WIPE_STORE, 8, {0xC5, 0xFA, 0x11, 0xBF, 0xD4, 0x50, 0x00, 0x00}},                              /* vmovss [rdi+0x50D4], xmm7 */
    {LIGHTS_CALL, 4, {0x48, 0x8B, 0xCF, 0xE8}},                                                       /* mov rcx, rdi; call */
    {ENGINE, 14, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x80, 0xB9, 0xD6, 0x51}}, /* cmp byte [rcx+0x51D6] */
    {CAR_EVENT, 13, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x89, 0x40, 0x4D, 0x00, 0x00}},    /* mov rcx, [rcx+0x4D40] */
    {LIGHTS_OWN, 7, {0x88, 0x91, 0xA1, 0x51, 0x00, 0x00, 0xC3}},
    {LIGHTS_ON, 7, {0x88, 0x91, 0xA2, 0x51, 0x00, 0x00, 0xC3}},
    {DAYTIME_RL, 7, {0x88, 0x91, 0xB6, 0x51, 0x00, 0x00, 0xC3}},
    {HAZARDS, 7, {0x88, 0x91, 0xBB, 0x51, 0x00, 0x00, 0xC3}},
    {GRAPH_INPUT, 13, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8D, 0x99, 0x28, 0x02, 0x00, 0x00}},
    {GRAPH_SET, 11, {0x48, 0x85, 0xC9, 0x74, 0x0F, 0x8B, 0x51, 0x08, 0x48, 0x8B, 0x09}},
    {FIND_NAME, 12, {0x48, 0x89, 0x4C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x48, 0xC7}},
    {BOX_FLOAT, 12, {0x40, 0x57, 0x48, 0x83, 0xEC, 0x40, 0x48, 0xC7, 0x44, 0x24, 0x28, 0xFE}},
    {BOX_INT, 12, {0x40, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x48, 0xC7, 0x44, 0x24, 0x28, 0xFE}},
    {LIGHTS_UPDATE, 12, {0x48, 0x8B, 0xC4, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8D, 0xA8, 0x28}},
    {SET_RATE, 14, {0x48, 0x8B, 0x81, 0x40, 0x4D, 0x00, 0x00, 0x48, 0x85, 0xC0, 0x74, 0x05, 0xC5, 0xFA}}, /* animator +0x20 */
    {GRAPH_DETAIL, 9, {0x8B, 0xC2, 0xC5, 0xE8, 0x57, 0xD2, 0x89, 0x51, 0x10}}, /* mov eax, edx; vxorps; mov [rcx+0x10], edx */
    {ACTIVATE_CAMERA, 12, {0x48, 0x8B, 0xC4, 0x56, 0x57, 0x41, 0x54, 0x41, 0x56, 0x41, 0x57, 0x48}},
    {GET_STICKY, 12, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x44, 0x89}},
    {RELEASE + 0x40, 6, {0x48, 0x85, 0x73, 0x78, 0x0F, 0x85}},  /* test [rbx+0x78], rsi; jne: the reading's mask */
    {RELEASE + 0x4A, 7, {0x48, 0x85, 0xB3, 0xE8, 0x01, 0x00, 0x00}}, /* test [rbx+0x1E8], rsi: the taken controls */
};
static int start(void) {
    int ok = 1;
    for (unsigned i = 0; ok && i < ARRAY_COUNT(code); ++i) {
        ok = fv_code_is(code[i].rva, code[i].bytes, code[i].size);
        if (!ok) fv_log_hex("FORZAVISTA: the game's code isn't the 27 Jul 2015 exe's at game+", code[i].rva);
    }
    void *engine_slot = NULL;
    /* ForzaCar's (vtable 0x2C9CA30) slot 0x188: a jump to the engine switch */
    ok = ok && memory_read_pointer(fv_game + 0x2C9CA30 + ENGINE_SLOT, &engine_slot) && branches_to(engine_slot, ENGINE) &&
         branches_to(fv_game + LIGHTS_CALL + 3, LIGHTS_ON) && branches_to(fv_game + RELEASE_CALL_A, RELEASE) &&
         slot_is(WALK_VTABLE + 8, WALK_UPDATE) && branches_to(fv_game + RELEASE_CALL_B, RELEASE) &&
         slot_set(PHOTO_UPDATE_SLOT) && slot_set(PAGE_UPDATE_SLOT);
    if (!ok) {
        fv_log("FORZAVISTA: the game's code isn't the 27 Jul 2015 exe's; Forzavista is off.\r\n");
        return 0;
    }
    /* (the photo camera's update, the page's update and the restrict call may be garage photo's already: chained) */
    if (!branches_to(fv_game + 0xB9875C, 0xB66690) || !branches_to(fv_game + 0xB9876A, 0xF86AB0) ||
        !branches_to(fv_game + 0xADE5F3, 0xB98700) ||
        !branches_to(fv_game + 0xB987C8, 0xB2CDC0) || !branches_to(fv_game + 0xB987D3, 0xBA9A40) ||
        !fv_hook_call(0xADE5F3, (void *)collect_walk_shapes, (void **)&collect_shapes) ||
        !fv_hook_call(0xB9876A, (void *)collision_shapes, (void **)&car_shapes) ||
        !fv_hook_call(0xB9875C, (void *)collision_car, (void **)&scene_car) ||
        !fv_hook_call(RELEASE_CALL_A, (void *)on_release_a, (void **)&release_a) ||
        !fv_hook_call(RELEASE_CALL_B, (void *)on_release_b, (void **)&release_b) ||
        !fv_hook_pointer(WALK_VTABLE + 8, (void *)on_walk_update, (void **)&walk_update) ||
        !fv_hook_pointer(PHOTO_UPDATE_SLOT, (void *)on_photo_update, (void **)&photo_update) ||
        !fv_hook_instruction(WIPE_STORE, code[0].bytes, 8, -1, on_wipe_store) ||
        !fv_hook_pointer(PAGE_UPDATE_SLOT, (void *)on_page_update, (void **)&page_update)) {
        fv_log("FORZAVISTA: a hook failed; Forzavista is off.\r\n");
        return 1; /* (some hooks may be in: the DLL stays loaded) */
    }
    if (slot_set(0x2EBE788) && branches_to(fv_game + 0x103AD09, 0x1AC1460) &&
        branches_to(fv_game + 0x103AD46, 0x19C0A60) && branches_to(fv_game + 0x1039D0A, 0x19C8830) &&
        branches_to(fv_game + 0x103E8B0, 0x19C9360) && branches_to(fv_game + 0x103AD65, 0x19C4410))
        fv_hook_pointer(0x2EBE788, (void *)garage_audio, (void **)&previous_mixer);
    fv_xaml_edit(pins_xaml);
    { /* the showroom layer's code (see "The showroom models") */
        static const Code layer_code[] = {
            {LAYER_REQUEST, 16, {0x40, 0x55, 0x56, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x41, 0x0F, 0xB6, 0xE8, 0x48, 0x8B, 0xF1, 0x45}},
            {LAYER_REQUEST + 0x1B, 7, {0x0F, 0xB7, 0x81, 0xA2, 0x00, 0x00, 0x00}}, /* movzx eax, word [rcx+0xA2]: wanted */
            {PRESENTATION_SET_LOD, 20, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xF9, 0x48, 0x8B,
                                        0x89, 0x78, 0x12, 0x00, 0x00}},            /* mov rcx, [rcx+0x1278]: the asset */
            {PRESENTATION_SET_LOD + 0x21, 7, {0x66, 0x89, 0x9F, 0x64, 0x1B, 0x00, 0x00}}, /* mov [rdi+0x1B64], bx */
            {PROXY_SET_LOD, 20, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x48,
                                 0x8B, 0xD9, 0x48, 0x83}},
            {PROXY_SET_LOD + 0x30, 7, {0x48, 0x8D, 0x0D, 0xF1, 0x07, 0xB9, 0x01}}, /* lea rcx, the params' vtable 0x2F06AE8 */
            {DEFERRED_ALLOC, 12, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48}},
            {DEFERRED_QUEUE, 13, {0x0F, 0xB6, 0x44, 0x24, 0x30, 0x48, 0x8B, 0x49, 0x08, 0x88, 0x44, 0x24, 0x30}},
            {0x10A5BBE, 9, {0x48, 0x8B, 0xD1, 0x49, 0x8B, 0xC8, 0x41, 0xFF, 0xD1}}, /* fn(target, params) */
            {PRESENTATION_LOD_ON, 10, {0x48, 0x8B, 0x89, 0x78, 0x12, 0x00, 0x00, 0x48, 0x85, 0xC9}},
            {PROXY_LOD_ON + 0x12, 4, {0x48, 0x83, 0xC1, 0xF0}}, /* add rcx, -0x10: queued, as slot 0x180 */
            {ASSET_LOD_ON, 7, {0x88, 0x91, 0x90, 0x4B, 0x00, 0x00, 0xC3}},  /* mov [rcx+0x4B90], dl */
            {ASSET_SET_LOD, 8, {0x66, 0x89, 0x91, 0x92, 0x4B, 0x00, 0x00, 0xC3}}, /* mov [rcx+0x4B92], dx */
        };
        static const Code gauge_code[] = {
            {GAUGE_ADD, 16, {0x4C, 0x89, 0x44, 0x24, 0x18, 0x56, 0x57, 0x41, 0x54, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xEC}},
            {GAUGE_ADD + 0x24, 12, {0x4D, 0x8B, 0xF1, 0x49, 0x8B, 0xE8, 0x4C, 0x8B, 0xE2, 0x4C, 0x8B, 0xF9}}, /* r9 r8 rdx rcx */
            {GAUGE_REMOVE, 16, {0x40, 0x53, 0x55, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x59, 0x40, 0x4C, 0x8B, 0xF2}},
            {HANDLE_COPY, 16, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48}},
            {GAME_SETTINGS, 12, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x48, 0xC7, 0x44, 0x24, 0x20, 0xFE}},
            /* ForzaCar's slot 0xC0: name at +0x5BB8 (its size +0x5BC8), texture +0x5A30, the manager */
            {0x297C44, 7, {0x48, 0x39, 0x83, 0xC8, 0x5B, 0x00, 0x00}},
            {0x297C57, 7, {0x80, 0xB8, 0x45, 0x31, 0x00, 0x00, 0x00}},
            {0x297C60, 7, {0x48, 0x8D, 0x93, 0x30, 0x5A, 0x00, 0x00}},
            {0x297C71, 7, {0x48, 0x8B, 0x0D, 0xD8, 0x88, 0x2B, 0x03}}, /* mov rcx, [game+0x3550550] */
            {0x297C8C, 5, {0xE8, 0x8F, 0x88, 0x8B, 0x00}},              /* call game+0xB50520 */
            /* the set-up and how the load calls it */
            {GAUGE_SETUP, 16, {0x40, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8D, 0xAC, 0x24}},
            {GAUGE_SETUP + 0x35, 16, {0x80, 0xB9, 0x40, 0x03, 0x00, 0x00, 0x00, 0x75, 0x0D, 0x83, 0xB9, 0x98, 0x05, 0x00, 0x00,
                                      0x06}}, /* the gate: +0x340, or kind 6 */
            {0x29B484, 17, {0x45, 0x0F, 0xB6, 0xC6, 0x48, 0x8D, 0x54, 0x24, 0x40, 0x48, 0x8B, 0xCE, 0xE8, 0x0B, 0x1B, 0x00, 0x00}},
        };
        gauge_ok = 1;
        for (unsigned i = 0; gauge_ok && i < ARRAY_COUNT(gauge_code); ++i)
            if (!fv_code_is(gauge_code[i].rva, gauge_code[i].bytes, gauge_code[i].size)) {
                gauge_ok = 0;
                fv_log_hex("FORZAVISTA: the dash's code isn't the 27 Jul 2015 exe's (no dash in the seat) at game+", gauge_code[i].rva);
            }
        showroom_ok = 1;
        for (unsigned i = 0; showroom_ok && i < ARRAY_COUNT(layer_code); ++i)
            if (!fv_code_is(layer_code[i].rva, layer_code[i].bytes, layer_code[i].size)) {
                showroom_ok = 0;
                fv_log_hex("FORZAVISTA: the showroom models' code isn't the 27 Jul 2015 exe's (none loaded) at game+", layer_code[i].rva);
            }
    }
    {
        void *ignored;
        unsigned hooked = 0;
        for (unsigned i = 0; i < ARRAY_COUNT(hazard_calls); ++i)
            if (branches_to(fv_game + hazard_calls[i], HAZARDS) && fv_hook_call(hazard_calls[i], (void *)on_hazard_set, &ignored)) ++hooked;
        if (hooked != ARRAY_COUNT(hazard_calls)) fv_log_int("FORZAVISTA: the game's hazard switches held (of 6): ", hooked);
        static const unsigned char upload_beams_bytes[] = {0x40, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57};
        static const unsigned char upload_glows_bytes[] = {0x4C, 0x8B, 0xDC, 0x49, 0x89, 0x5B, 0x20, 0x49, 0x89, 0x53, 0x10, 0x55};
        if (!fv_code_is(UPLOAD_BEAMS, upload_beams_bytes, 12) || !fv_code_is(UPLOAD_GLOWS, upload_glows_bytes, 12) ||
            !branches_to(fv_game + UPLOAD_BEAMS_CALL, UPLOAD_BEAMS) || !branches_to(fv_game + UPLOAD_GLOWS_CALL, UPLOAD_GLOWS) ||
            !fv_hook_call(UPLOAD_BEAMS_CALL, (void *)on_upload_beams, (void **)&upload_beams) ||
            !fv_hook_call(UPLOAD_GLOWS_CALL, (void *)on_upload_glows, (void **)&upload_glows))
            fv_log("FORZAVISTA: the lights' upload isn't the 27 Jul 2015 exe's; headlights show only in the dark.\r\n");
        if (!slot_set(0x2E3CC40) || !fv_hook_pointer(0x2E3CC40, (void *)on_page_init, (void **)&page_init))
            fv_log("FORZAVISTA: the page's set-up can't be followed; labels and pins may not follow a new car's page.\r\n");
    }
    static const unsigned char press_bytes[] = {0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x63, 0xF2};
    if (!fv_code_is(PRESS_QUERY, press_bytes, sizeof press_bytes) || !branches_to(fv_game + PRESS_CALL_A, PRESS_QUERY) ||
        !branches_to(fv_game + PRESS_CALL_B, PRESS_QUERY) ||
        !fv_hook_call(PRESS_CALL_A, (void *)on_press_a, (void **)&press_a) ||
        !fv_hook_call(PRESS_CALL_B, (void *)on_press_b, (void **)&press_b))
        fv_log("FORZAVISTA: the pad's press query isn't the 27 Jul 2015 exe's; buttons are hidden from the reading only.\r\n");
    static const unsigned char proxy_bytes[] = {0x48, 0x83, 0x7D, 0x77, 0x00}; /* cmp qword [rbp+0x77], 0 */
    if (!fv_code_is(PROXY_CAR, proxy_bytes, 5) || !fv_hook_instruction(PROXY_CAR, proxy_bytes, 5, -1, on_proxy_car))
        fv_log("FORZAVISTA: the cutscenes' car proxies can't be followed; parts move only on the viewed car.\r\n");
    unsigned char site[8];
    if (!memory_read(fv_game + LIGHTS_CALL, site, 8) || !fv_hook_instruction(LIGHTS_CALL, site, 8, 4, on_lights_call))
        fv_log("FORZAVISTA: the lights' hook failed; the game switches the car's lights by daylight.\r\n");
    if (!branches_to(fv_game + LIGHTS_CALL_DAY, LIGHTS_ON) ||
        !fv_hook_call(LIGHTS_CALL_DAY, (void *)on_lights_day, (void **)&lights_day_original))
        fv_log("FORZAVISTA: the lights' second switch can't be followed; by day the headlights may stay off.\r\n");
    return 1;
}

int forzavista_start(void) { return start(); }
