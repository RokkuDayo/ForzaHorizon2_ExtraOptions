#include "fh2/blinkers.h"
#include "fh2/autodrive_game.h"
#include "fh2/video_settings.h"
#include "fh2ff/settings.h"
#include "fh2ff/internal.h"
#include "fh2/bindings.h"
#include "fh2/game_input.h"

enum {
    CONTROLLERS = 0x36c6fd8,
    CONTROLLERS_VTABLE = 0x2ec25d8,
    CURRENT_PAD = 0xb8a8,
    PAD_STRIDE = 0x1480,
};

unsigned fh2ff_pad_buttons(unsigned char **selected) {
    *selected = NULL;
    unsigned char *manager = *(unsigned char **)(fh2ff_game + CONTROLLERS);
    if (!manager || *(void **)manager != fh2ff_game + CONTROLLERS_VTABLE) return 0;
    unsigned char *pad = *(unsigned char **)(manager + CURRENT_PAD);
    uintptr_t first = (uintptr_t)manager + 0x10, current = (uintptr_t)pad;
    if (current < first || current >= first + 8 * PAD_STRIDE || (current - first) % PAD_STRIDE || pad[4] != 1)
        return 0;
    *selected = pad;
    return *(unsigned short *)(pad + 0xc0);
}

typedef struct {
    const wchar_t *xbox, *keyboard;
    unsigned default_pad;
} BindingKeys;

static const BindingKeys keys[FF_ACTIONS] = {
    {L"ShowroomPhotoXbox", L"ShowroomPhotoKeyboard", 0x20},
    {L"ReturnToGarageXbox", L"ReturnToGarageKeyboard", 0x4000},
    {L"LaunchControlXbox", L"LaunchControlKeyboard", 0},
    {L"HeadlightsXbox", L"HeadlightsKeyboard", 0x80},
    {L"SignalLeftXbox", L"SignalLeftKeyboard", 4},
    {L"SignalRightXbox", L"SignalRightKeyboard", 8},
    {L"HazardsXbox", L"HazardsKeyboard", 1},
    {L"PhotoModeXbox", L"PhotoModeKeyboard", 1},
};
static unsigned buttons[FF_ACTIONS], keyboard[FF_ACTIONS];

static unsigned read_binding(const wchar_t *key, int xbox, unsigned fallback) {
    wchar_t text[128];
    char ascii[ARRAY_COUNT(text)];
    unsigned n = GetPrivateProfileStringW(L"Bindings", key, L"", text, ARRAY_COUNT(text), fh2ff_ini_path());
    if (!n) return fallback;
    unsigned value;
    if (n < ARRAY_COUNT(text) - 1) {
        for (unsigned i = 0; i <= n; ++i)
            ascii[i] = text[i] <= 127 ? (char)text[i] : '?';
        if (xbox ? binding_parse_xbox(ascii, &value) : binding_parse_keyboard(ascii, &value)) return value;
    }
    fh2ff_log("INPUT: invalid binding, using default.\r\n");
    return fallback;
}

void fh2ff_bindings_load(void) {
    for (unsigned i = 0; i < FF_ACTIONS; ++i) {
        buttons[i] = read_binding(keys[i].xbox, 1, keys[i].default_pad);
        keyboard[i] = read_binding(keys[i].keyboard, 0, i == FF_LIGHTS ? 0x72 : 0);
    }
}

unsigned fh2ff_xbox(FfAction action) {
    return buttons[action];
}

static unsigned pad_state(unsigned mask, unsigned char **selected) {
    unsigned char *pad;
    unsigned state = fh2ff_pad_buttons(&pad);
    if (pad && (mask & 0x30000)) {
        if (pad[0x70]) state |= 0x10000;
        if (pad[0x71]) state |= 0x20000;
    }
    *selected = pad;
    return state;
}

int fh2ff_launch_down(void) {
    unsigned mask = buttons[FF_LAUNCH];
    unsigned char *pad;
    return game_key_down(keyboard[FF_LAUNCH]) || (mask && (pad_state(mask, &pad) & mask) == mask);
}

/* Keep keyboard input independent of pad connection changes. Native Help handles
   plain X on the pause page, so only poll custom combinations there. */
int fh2ff_pressed(FfAction action, FfHeld *held, void *page, int first) {
    unsigned mask = buttons[action];
    if (action == FF_RETURN_GARAGE && mask == 0x4000) mask = 0;
    unsigned char *pad = NULL;
    unsigned state = mask ? pad_state(mask, &pad) : 0;
    int key = game_key_down(keyboard[action]);
    int down = key || (mask && (state & mask) == mask);
    int pressed = !first && page == held->page && !held->down && down && (key || pad == held->pad);
    *held = (FfHeld){page, pad, down};
    return pressed;
}

static int selected_buttons(void **selected, unsigned short *physical) {
    unsigned char *pad;
    *physical = (unsigned short)fh2ff_pad_buttons(&pad);
    *selected = pad;
    return pad ? 0 : -1;
}
static int light_down(GameAction action, unsigned physical) {
    FfAction id = action == BIND_HEADLIGHTS     ? FF_LIGHTS
                  : action == BIND_SIGNAL_LEFT  ? FF_LEFT
                  : action == BIND_SIGNAL_RIGHT ? FF_RIGHT
                  : action == BIND_HAZARDS      ? FF_HAZARDS
                                                : FF_PHOTO;
    unsigned mask = buttons[id];
    if (mask & 0x30000) {
        unsigned char *pad;
        physical = pad_state(mask, &pad);
    }
    return game_key_down(keyboard[id]) || (mask && (physical & mask) == mask);
}
static int swap_input(unsigned index) {
    return fh2ff_setting(index == SWITCH_HAZARDS_PHOTO ? FH2FF_SWAP_PHOTO : FH2FF_SWAP_RADIO);
}
static void borrowed_car(void *car) {
    (void)car;
}
static uint64_t now_ms(void) {
    return GetTickCount64();
}
static int lighting_ready;
enum { LIGHTS_MANUAL = 0xF9B270, LIGHTS_ENABLED = 0xF9B280 };
typedef void (*HeadlightSetter)(void *, unsigned char);
static void *last_car, *last_pad, *last_graph;
static int armed, pressed, manual, enabled, maintain;
static void *light_graph(unsigned char *car) {
    void *animator, *graph;
    if (!car || !memory_read_pointer(car + 0x4d40, &animator) || !animator ||
        !memory_read_pointer((unsigned char *)animator + 0x1c8, &graph))
        return NULL;
    return graph;
}

void fh2ff_lights_maintain(unsigned char *car) {
    if (!maintain || !car || car != last_car || light_graph(car) != last_graph) return;
#ifdef FH2_TWEAKS_TEST
    /* The smoke test maps a non-executable image. Mirror the two native stores. */
    car[0x51a2] = (unsigned char)enabled;
    car[0x51a1] = 1;
#else
    ((HeadlightSetter)(fh2ff_game + LIGHTS_ENABLED))(car, (unsigned char)enabled);
    ((HeadlightSetter)(fh2ff_game + LIGHTS_MANUAL))(car, 1);
#endif
}
static uint64_t last_tick;
static void update_headlights(unsigned char *car, void *pad, int driving, int down, uint64_t now) {
    void *graph = light_graph(car);
    if (car != last_car || graph != last_graph) {
        last_car = car;
        last_graph = graph;
        manual = armed = pressed = 0;
    }
    if (!car || !pad || pad != last_pad || !driving || now - last_tick > 250) {
        armed = pressed = 0;
    } else if (!down) {
        if (pressed && memory_is_writable(car + 0x51a1, 2)) {
            enabled = !(manual ? enabled : car[0x51a1] ? car[0x51a2] : car[0x51b4]);
            manual = 1;
        }
        armed = 1;
        pressed = 0;
    } else if (armed)
        pressed = 1;
    last_pad = pad;
    last_tick = now;
    maintain = manual && driving;
    fh2ff_lights_maintain(car);
    if (driving || !car) fh2ff_manual_beams(car, manual && enabled);
}
void fh2ff_lights_tick(void *car) {
    if (!lighting_ready) return;
    uint64_t now = now_ms();
    int focused = autodrive_game_window_focused();
    blinkers_tick(car, focused, now);
    unsigned char *pad;
    unsigned physical = fh2ff_pad_buttons(&pad);
    int down = light_down(BIND_HEADLIGHTS, physical);
    update_headlights(car, pad, focused && (down || pressed || manual ? fh2ff_can_drive(pad) : 1), down, now);
}
#ifdef FH2_TWEAKS_TEST
static int test_driving;
__declspec(dllexport) void FfTestLightInput(void *car, unsigned now) {
    unsigned char *pad;
    unsigned physical = fh2ff_pad_buttons(&pad);
    test_driving = 1;
    blinkers_tick(car, 1, now);
    update_headlights(car, pad, 1, light_down(BIND_HEADLIGHTS, physical), now);
    test_driving = 0;
}
#endif
static int driving(void *pad) {
#ifdef FH2_TWEAKS_TEST
    if (test_driving) return 1;
#endif
    return fh2ff_can_drive(pad);
}
static int install_lighting(void) {
    static const unsigned char manual_setter[] = {0x88, 0x91, 0xa1, 0x51, 0, 0, 0xc3};
    static const unsigned char enabled_setter[] = {0x88, 0x91, 0xa2, 0x51, 0, 0, 0xc3};
    if (!fh2ff_code_is(LIGHTS_MANUAL, manual_setter, sizeof manual_setter) ||
        !fh2ff_code_is(LIGHTS_ENABLED, enabled_setter, sizeof enabled_setter))
        return 0;
    static const BlinkerApi api = {selected_buttons, light_down, driving,   swap_input, fh2ff_player_car,
                                   borrowed_car,     0x10988f0,  0x1095250, 0x9a7040};
    if (!fh2ff_calls(0x9a8b0d, api.radio) || !fh2ff_calls(0x9a8b3d, api.radio) ||
        !fh2ff_calls(0x9a8a0b, api.photo) || !fh2ff_calls(0x9a7269, api.ready))
        return 0;
    void *radio, *photo, *ready;
    blinkers_bind(fh2ff_game, now_ms);
    blinkers_configure(&api, &radio, &photo, &ready);
    lighting_ready = fh2ff_hook_call(0x9a8b0d, radio, NULL) && fh2ff_hook_call(0x9a8b3d, radio, NULL) &&
                     fh2ff_hook_call(0x9a8a0b, photo, NULL) && fh2ff_hook_call(0x9a7269, ready, NULL);
    return lighting_ready;
}
const Fh2ffFeature fh2ff_lighting = {"vehicle lights", install_lighting};
