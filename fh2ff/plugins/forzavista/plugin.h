/* Forzavista for Forza Horizon 2 Presents Fast & Furious (the 27 Jul 2015 exe): a Furious Garage port, MIT (LICENSE).
   What forzavista.c needs from its plugin: the game's base, the log, memory and text helpers, the hooks (hooks.c),
   the pins' page edit (plugin.c) and Extra Options' garage Photo Mode (looked up in its winmm.dll; optional). */
#ifndef FV_PLUGIN_H
#define FV_PLUGIN_H
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stddef.h>
#include <stdint.h>

#define FV_IMAGE_SIZE 0x3A89000u
#define ARRAY_COUNT(a) (sizeof(a) / sizeof((a)[0]))

/* The game's base. Every offset is an RVA of the 27 Jul 2015 exe. */
extern unsigned char *fv_game;

/* The log (Extra Options' log, through the plugin context). */
void fv_log(const char *text);
void fv_log_int(const char *label, long long value);
void fv_log_hex(const char *label, unsigned long long value);

/* Memory: reads that don't fault (0 if they would), copies, compares; text. */
int memory_read(const void *address, void *output, size_t size);
int memory_read_pointer(const void *address, void **value);
void memory_copy(void *to, const void *from, size_t size);
int memory_equal(const void *a, const void *b, size_t size);
size_t text_length(const char *text);
const char *text_find(const char *text, size_t length, const char *what);
const char *text_find_unique(const char *text, size_t length, const char *what); /* NULL: none, or more than one */
int text_equal_ignore_case(const char *a, const char *b);
int float_is_finite(float value);

/* ---- hooks (hooks.c): put in while the game runs, its other threads held while code changes ---- */
int fv_code_is(unsigned rva, const void *bytes, unsigned size);

/* The CPU's registers at an instruction hook; changes to them are the code's after the hook. */
typedef struct {
    unsigned long long rax, rcx, rdx, rbx, rsp, rbp, rsi, rdi;
    unsigned long long r8, r9, r10, r11, r12, r13, r14, r15;
    unsigned long long rflags;
    unsigned long long reserved;
    unsigned char xmm[16][16];
} FvContext;
typedef void (*FvInstructionFn)(FvContext *context);

/* The `length` instructions at game+rva (5-16 bytes, `expect` what they must be) run after a call to `fn` with the
   registers. `rip_disp`: the offset of a RIP-relative disp32 inside them (fixed in the copy), or -1. */
int fv_hook_instruction(unsigned rva, const void *expect, unsigned length, int rip_disp, FvInstructionFn fn);
/* The rel32 call at game+rva (an E8) goes to `detour`; *original what it called before (the game's, or another
   hook's, which the detour calls on). */
int fv_hook_call(unsigned rva, void *detour, void **original);
/* The pointer at game+slot (a vtable's) becomes `detour`; *original the old one. */
int fv_hook_pointer(unsigned slot_rva, void *detour, void **original);

/* ---- plugin.c ---- */
/* The garage car page's XAML (A_InWorldCarSelectConfirm) goes through this as the game loads it: a changed copy (its
   length) or 0. */
typedef size_t (*FvXamlEdit)(const char *text, size_t length, char *out, size_t capacity);
int fv_xaml_edit(FvXamlEdit edit);
/* The mod's pin pictures are in its media folder (mounted by Extra Options over game:\media\). */
int fv_pins_media(void);
#define FV_PIN_PREFIX "/ForzaUI;component/Textures/Forzavista/pin_"
#define FV_PIN_SUFFIX ".png"
/* Extra Options' garage Photo Mode (FH2FFGaragePhotoStart / FH2FFGaragePhotoActive): 0 when it isn't there. */
int fv_garage_photo_start(void *page);
int fv_garage_photo_active(void);
int fv_garage_photo_available(void);

/* forzavista.c */
int forzavista_start(void);
#endif
