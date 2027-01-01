#include "fm5/ui.h"
#include "fm5/vehicle.h"
#include "shared/support.h"

static unsigned char *image;
static unsigned keyboard = VK_F1, pad;
static int held, blocked = 1;
static volatile LONG hidden, driving_focus, cinematic;
int fm5_driving_focus(void) {
    return InterlockedCompareExchange(&driving_focus, 0, 0) != 0;
}
static HWND(WINAPI *foreground_window)(void);
static DWORD(WINAPI *window_process)(HWND, DWORD *);
static SHORT(WINAPI *key_state)(int);

#include "shared/menu_binding.h"
unsigned fm5_read_binding(const wchar_t *ini, const wchar_t *key, int controller, const wchar_t *fallback) {
    return menu_read_binding(ini, key, controller, fallback);
}

int fm5_keyboard_down(unsigned key) {
    if (!key || !key_state || !foreground_window || !window_process) return 0;
    HWND window = foreground_window();
    DWORD process = 0;
    if (!window || !window_process(window, &process) || process != GetCurrentProcessId()) return 0;
    return (key_state((int)key) & 0x8000) != 0;
}
static void toggle_tick(int focused, int gameplay, int down) {
    /* Never leave the pause menu or another menu invisible. Releasing the
       binding is required after a focus/context change before it can toggle. */
    if (!focused || !gameplay) {
        InterlockedExchange(&hidden, 0);
        blocked = 1;
    } else if (!down)
        blocked = 0;
    if (focused && gameplay && down && !held && !blocked) InterlockedXor(&hidden, 1);
    held = down;
}
void fm5_pause_ui(void) {
    fm5_cancel_autodrive();
    InterlockedExchange(&cinematic, 0);
    InterlockedExchange(&hidden, 0);
    blocked = 1;
}
static void application_update(void *app) {
    ((void (*)(void *))(image + 0xa59ba0))(app);
    DWORD process = 0;
    HWND window = foreground_window ? foreground_window() : NULL;
    if (window && window_process) window_process(window, &process);
    int focused = window && process == GetCurrentProcessId();
    unsigned short buttons_down = 0;
    int gameplay = fm5_vehicle_input(&buttons_down, keyboard != 0);
    int down = focused && ((keyboard && key_state && (key_state((int)keyboard) & 0x8000)) ||
                           (pad && (buttons_down & pad) == pad));
    InterlockedExchange(&driving_focus, focused && gameplay);
    toggle_tick(focused, gameplay, down);
    // Also cover reopening an already bound pause page while physics is stopped.
    if (focused && ((buttons_down & 0x10) || (key_state && (key_state(VK_ESCAPE) & 0x8000)))) fm5_pause_ui();
}
void fm5_cinematic_hud(int active) {
    InterlockedExchange(&cinematic, active);
}
static int hud_hidden(void) {
    return InterlockedCompareExchange(&hidden, 0, 0) ||
           (InterlockedCompareExchange(&cinematic, 0, 0) && fm5_driving_focus());
}
static void present(void *app, void *transform) {
    if (!hud_hidden()) ((void (*)(void *, void *))(image + 0xa59ce0))(app, transform);
}
static void draw_screen(void *app, void *screen, void *transform, uintptr_t caller) {
    unsigned char *root = *(unsigned char **)screen;
    uintptr_t caller_rva = caller - (uintptr_t)image;
    /* UserInterface's shared render loop submits both the gameplay overlay
       (kind 1) and texture-backed screens (kinds 2 and 3) at the same site.
       The loop has already read the screen kind at +0x258 before calling us. */
    int hide = hud_hidden();
    unsigned kind = hide && root && caller_rva == 0x8e5dfe ? *(unsigned *)(root + 0x258) : 0;
    if (!hide || caller_rva == 0x8e57b2 || kind == 2 || kind == 3 ||
        (root && *(void **)root == image + 0x2272bc0)) {
        ((void (*)(void *, void *, void *))(image + 0xa59d50))(app, screen, transform);
        return;
    }
    /* The native draw consumes exactly one owned AVUI reference, also when
       drawing is suppressed. Do not suspend UI updates or input handling. */
    if (root && InterlockedDecrement((volatile LONG *)(root + 0x10)) == 0)
        ((void (*)(void *))(image + 0x137710))(root);
}
__declspec(noinline) static void draw(void *app, void *screen, void *transform) {
    draw_screen(app, screen, transform, (uintptr_t)__builtin_return_address(0));
}
unsigned fm5_ui_prepare(unsigned char *game, Fm5Site *sites, const wchar_t *ini) {
    image = game;
    HMODULE user = GetModuleHandleW(L"user32.dll");
    foreground_window = (void *)GetProcAddress(user, "GetForegroundWindow");
    window_process = (void *)GetProcAddress(user, "GetWindowThreadProcessId");
    key_state = (void *)GetProcAddress(user, "GetAsyncKeyState");
    keyboard = fm5_read_binding(ini, L"ToggleUIKeyboard", 0, L"F1");
    pad = fm5_read_binding(ini, L"ToggleUIXbox", 1, L"None");
    held = 0;
    blocked = 1;
    InterlockedExchange(&hidden, 0);
    static const unsigned tables[] = {0x23193d0, 0x22d8f00};
    static const unsigned offsets[] = {0x40, 0x48, 0x50}, originals[] = {0xa59ba0, 0xa59ce0, 0xa59d50};
    void *callbacks[] = {(void *)application_update, (void *)present, (void *)draw};
    for (unsigned t = 0; t < 2; ++t)
        for (unsigned i = 0; i < 3; ++i) {
            Fm5Site *s = &sites[t * 3 + i];
            *s = (Fm5Site){.rva = tables[t] + offsets[i], .size = 8};
            void *original = image + originals[i];
            memory_copy(s->original, &original, 8);
            memory_copy(s->replacement, &callbacks[i], 8);
        }
    return 6;
}
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) unsigned Fm5TestUiPrepare(unsigned char *game, Fm5Site *sites, const wchar_t *ini) {
    return fm5_ui_prepare(game, sites, ini);
}
__declspec(dllexport) int Fm5TestUiParse(const wchar_t *s, int controller, unsigned *out) {
    return menu_parse(s, controller, out);
}
__declspec(dllexport) int Fm5TestUiTick(int focus, int gameplay, int down) {
    InterlockedExchange(&driving_focus, focus && gameplay);
    toggle_tick(focus, gameplay, down);
    return hud_hidden();
}
__declspec(dllexport) void Fm5TestUiDraw(void *app, void *screen, void *transform) {
    draw_screen(app, screen, transform, 0);
}
__declspec(dllexport) void Fm5TestUiDrawFrom(void *app, void *screen, void *transform, unsigned rva) {
    draw_screen(app, screen, transform, (uintptr_t)image + rva);
}
__declspec(dllexport) void Fm5TestUiPresent(void *app, void *transform) {
    present(app, transform);
}
#endif
