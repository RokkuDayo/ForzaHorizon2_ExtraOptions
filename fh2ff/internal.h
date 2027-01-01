#ifndef EO_FH2FF_INTERNAL_H
#define EO_FH2FF_INTERNAL_H
#include "fh2ff/fh2ff.h"
#include "shared/logging.h"
#include "shared/support.h"

/* The game's base. Every feature's offsets are RVAs of the 27 Jul 2015 exe. */
extern unsigned char *fh2ff_game;
void *fh2ff_player_car(void);
int fh2ff_photo_ready(void);
int fh2ff_photo_hidden(void);
int fh2ff_photo_hide(int hide);
void fh2ff_photo_refresh(void *page);

/* FH2FF_ExtraOptions.ini: [section] key. Settings with a row in the game's Settings pages are in settings.h. */
int fh2ff_ini_int(const wchar_t *section, const wchar_t *key, int fallback);
float fh2ff_ini_float(const wchar_t *section, const wchar_t *key, float fallback);
const wchar_t *fh2ff_ini_path(void);

typedef enum {
    FF_SHOWROOM_PHOTO,
    FF_RETURN_GARAGE,
    FF_LAUNCH,
    FF_LIGHTS,
    FF_LEFT,
    FF_RIGHT,
    FF_HAZARDS,
    FF_PHOTO,
    FF_ACTIONS
} FfAction;
typedef struct {
    void *page, *pad;
    int down;
} FfHeld;
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport)
#endif
void fh2ff_bindings_load(void);
unsigned fh2ff_pad_buttons(unsigned char **selected);
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport)
#endif
unsigned fh2ff_xbox(FfAction action);
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport)
#endif
int fh2ff_pressed(FfAction action, FfHeld *held, void *page, int first);

int fh2ff_launch_down(void);
int fh2ff_event_context(void);
void fh2ff_player_update(void *car);
int fh2ff_can_drive(void *pad);
void fh2ff_lights_tick(void *car);
void fh2ff_lights_maintain(unsigned char *car);
void fh2ff_manual_beams(void *car, int on);
void fh2ff_shadow_car(void *car);

/* Mods' data (mods.c): the database and strings hooks, the plugins' vehicle callback, once the loader is
   configured. */
int fh2ff_mods_start(const wchar_t *directory);

/* Plugins: started by the first UI page the game loads (settings.c says its hook is in). */
void fh2ff_start_plugins(void);
void fh2ff_settings_hooked(void);

/* "name: " plus a number or a hex value, on the log. */
void fh2ff_log(const char *text);
void fh2ff_log_int(const char *label, long long value);
void fh2ff_log_hex(const char *label, unsigned long long value);

/* The bytes at game+rva are these; a rel32 call at game+rva goes to game+target. */
int fh2ff_code_is(unsigned rva, const void *bytes, unsigned size);
int fh2ff_calls(unsigned rva, unsigned target);

/* The CPU's registers at an instruction hook; changes to them are the code's after the hook. */
typedef struct {
    unsigned long long rax, rcx, rdx, rbx, rsp, rbp, rsi, rdi;
    unsigned long long r8, r9, r10, r11, r12, r13, r14, r15;
    unsigned long long rflags;
    unsigned long long reserved;
    unsigned char xmm[16][16];
} Fh2ffContext;
typedef void (*Fh2ffInstructionFn)(Fh2ffContext *context);

/* Replace the `length` bytes of instructions at game+rva (at least 5; `expect` is what they must be) with a call to
   `fn` with the registers, then the replaced instructions. `rip_disp` is the offset of a RIP-relative disp32 inside
   them (the code that runs them from a copy fixes it), or -1. Hooks at the same site run in the order they were put in. */
int fh2ff_hook_instruction(unsigned rva, const void *expect, unsigned length, int rip_disp,
                           Fh2ffInstructionFn fn);

/* The rel32 call at game+rva (it must be an E8) goes to `detour`; *original is what it called before. */
int fh2ff_hook_call(unsigned rva, void *detour, void **original);

/* The pointer at `slot` (a vtable's, say) becomes `detour`; *original is the old one. */
int fh2ff_hook_pointer(unsigned slot_rva, void *detour, void **original);

/* The `size` bytes at game+rva, which must be `expect`, become `bytes`. */
int fh2ff_patch_bytes(unsigned rva, const void *expect, const void *bytes, unsigned size);

/* The `size` bytes at game+rva become `bytes`, whatever they are (a patch put in and taken out while the game runs). */
int fh2ff_write_bytes(unsigned rva, const void *bytes, unsigned size);

void fh2ff_plugin_update(void *car, float dt);

/* A feature: `start` runs once at the start, after the executable is verified; it returns 0 when the game's code
   isn't what it needs (the feature stays off) and has said why. */
typedef struct {
    const char *name;
    int (*start)(void);
} Fh2ffFeature;
#endif
