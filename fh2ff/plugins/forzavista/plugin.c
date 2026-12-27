/* Forzavista for Forza Horizon 2 Presents Fast & Furious: the plugin's entry and what forzavista.c needs from it.
   A Furious Garage port (FH2-FuriousGarage, MIT: LICENSE).

    - Loaded by Extra Options from mods\Forza Horizon 2 Presents Fast & Furious\Forzavista\plugins as the game shows its
      first UI page (FH2PluginInitialize, on the loader's thread); the 27 Jul 2015 exe only (its image size).
    - The pins: the garage car page's XAML (A_InWorldCarSelectConfirm) gets their canvas as the game loads it, through
      the renderer's LoadComponent resource call (game+0x1712D47, to game+0xC795C0 or whatever hooks it before us:
      Extra Options' settings pages), with a copy of the game's resource object around the changed text, as Extra
      Options hands its pages over. Their pictures are in the mod's own media folder (media\UI\Textures\Forzavista),
      which Extra Options mounts over game:\media\ with every mod's; without it, the pins are drawn shapes.
    - Photo Mode from the driver's seat is Extra Options' garage Photo Mode: its winmm.dll exports
      FH2FFGaragePhotoStart(page) and FH2FFGaragePhotoActive(); without them View in the seat does nothing. */
#include "plugin.h"
#include <tlhelp32.h>

typedef struct {
    uint32_t size, api_version, adapter, game_image_size;
    void *game_image;
    HMODULE plugin_module;
    const wchar_t *plugins_directory, *plugin_path;
    const char *extra_options_version;
    void (*log_utf8)(const char *message);
} PluginContext; /* Extra Options' FH2PluginContext (version 1) */

unsigned char *fv_game;
static void (*context_log)(const char *message);

/* ---- the log ---- */
void fv_log(const char *text) {
    if (context_log && text) context_log(text);
}
static void put_number(char *out, unsigned *n, unsigned long long v, unsigned base) {
    char d[24];
    unsigned k = 0;
    do d[k++] = "0123456789abcdef"[v % base]; while (v /= base);
    while (k) out[(*n)++] = d[--k];
}
static void log_number(const char *label, unsigned long long v, int negative, unsigned base) {
    char line[256];
    unsigned n = 0;
    for (const char *p = label; p && *p && n < 200; ++p) line[n++] = *p;
    if (negative) line[n++] = '-';
    if (base == 16) line[n++] = '0', line[n++] = 'x';
    put_number(line, &n, v, base);
    line[n++] = '\r', line[n++] = '\n', line[n] = 0;
    fv_log(line);
}
void fv_log_int(const char *label, long long value) {
    log_number(label, value < 0 ? 0ull - (unsigned long long)value : (unsigned long long)value, value < 0, 10);
}
void fv_log_hex(const char *label, unsigned long long value) { log_number(label, value, 0, 16); }

/* ---- memory and text ---- */
int memory_read(const void *address, void *output, size_t size) {
    if (!address) return 0;
    __try {
        memory_copy(output, address, size);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return 1;
}
int memory_read_pointer(const void *address, void **value) { return memory_read(address, value, sizeof *value); }
void memory_copy(void *to, const void *from, size_t size) {
    volatile unsigned char *d = to;
    const volatile unsigned char *s = from;
    while (size--) *d++ = *s++;
}
int memory_equal(const void *a, const void *b, size_t size) {
    const unsigned char *x = a, *y = b;
    for (size_t i = 0; i < size; ++i)
        if (x[i] != y[i]) return 0;
    return 1;
}
size_t text_length(const char *text) {
    size_t n = 0;
    while (text && text[n]) ++n;
    return n;
}
const char *text_find(const char *text, size_t length, const char *what) {
    size_t n = text_length(what);
    if (!n || n > length) return NULL;
    for (size_t i = 0; i + n <= length; ++i)
        if (memory_equal(text + i, what, n)) return text + i;
    return NULL;
}
const char *text_find_unique(const char *text, size_t length, const char *what) {
    const char *at = text_find(text, length, what);
    if (!at) return NULL;
    size_t from = (size_t)(at - text) + 1;
    return text_find(text + from, length - from, what) ? NULL : at;
}
int text_equal_ignore_case(const char *a, const char *b) {
    for (;; ++a, ++b) {
        char x = *a >= 'A' && *a <= 'Z' ? (char)(*a + 32) : *a, y = *b >= 'A' && *b <= 'Z' ? (char)(*b + 32) : *b;
        if (x != y) return 0;
        if (!x) return 1;
    }
}
int float_is_finite(float value) {
    uint32_t bits;
    memory_copy(&bits, &value, 4);
    return (bits & 0x7f800000u) != 0x7f800000u;
}

/* ---- the garage car page's XAML ---- */
enum {
    LOAD_COMPONENT_CALL = 0x1712d47, GET_RESOURCE = 0xc795c0, ALLOCATE = 0x3286d0, FREE = 0x322a70,
    OBJECT_INIT = 0x1465c90, OBJECT_CLEANUP = 0x1469160, DELETE_OBJECT = 0x25ed30
};
#define XAML_LIMIT 131072u
typedef struct {
    void **vtable;
    unsigned char header[0x20];
    char *bytes;
    int length, capacity;
} Resource;
_Static_assert(offsetof(Resource, bytes) == 0x28, "the game's resource buffer");
static void *resource_vtable[7];
static FvXamlEdit xaml_edit;
static void **(*resource_next)(void *reader, void **out);

static void release(void *object) {
    if (object && InterlockedDecrement((volatile LONG *)((unsigned char *)object + 0x10)) == 0)
        ((void (*)(void *))(fv_game + DELETE_OBJECT))(object);
}
static void *delete_resource(Resource *resource, unsigned flags) {
    ((void (*)(void *))(fv_game + OBJECT_CLEANUP))(resource);
    if (flags & 1) ((void (*)(void *))(fv_game + FREE))(resource);
    return resource;
}
static void **on_resource(void *reader, void **out) {
    resource_next(reader, out);
    Resource *original = *out;
    if (!xaml_edit || !original || !original->bytes || original->length <= 0 || original->length > (int)(XAML_LIMIT / 2) ||
        !text_find(original->bytes, (size_t)original->length, "A_InWorldCarSelectConfirm")) /* (only the garage car page) */
        return out;
    Resource *replacement = ((void *(*)(size_t))(fv_game + ALLOCATE))(sizeof(Resource) + XAML_LIMIT);
    if (!replacement) return out;
    char *bytes = (char *)(replacement + 1);
    size_t length = 0;
    __try {
        length = xaml_edit(original->bytes, (size_t)original->length, bytes, XAML_LIMIT);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        length = 0;
    }
    if (!length) {
        ((void (*)(void *))(fv_game + FREE))(replacement);
        return out;
    }
    /* the parser's stream owns the buffer through the game's reference count */
    ((void (*)(void *))(fv_game + OBJECT_INIT))(replacement);
    memory_copy(resource_vtable, original->vtable - 1, sizeof resource_vtable);
    resource_vtable[1] = (void *)delete_resource;
    replacement->vtable = resource_vtable + 1;
    replacement->bytes = bytes;
    replacement->length = (int)length;
    replacement->capacity = (int)XAML_LIMIT;
    *out = replacement;
    release(original);
    return out;
}
int fv_xaml_edit(FvXamlEdit edit) {
    static const unsigned char object_init[] = {0x48, 0x89, 0x5c, 0x24, 0x08}; /* (their first bytes: still the game's) */
    if (xaml_edit) return 1;
    if (!fv_code_is(OBJECT_INIT, object_init, 5) || fv_game[LOAD_COMPONENT_CALL] != 0xe8) {
        fv_log("FORZAVISTA: the game's page loading isn't the 27 Jul 2015 exe's; no pins.\r\n");
        return 0;
    }
    xaml_edit = edit;
    if (!fv_hook_call(LOAD_COMPONENT_CALL, (void *)on_resource, (void **)&resource_next)) {
        xaml_edit = NULL;
        fv_log("FORZAVISTA: the game's page loading couldn't be hooked; no pins.\r\n");
        return 0;
    }
    return 1;
}

/* ---- the mod's media ---- */
static int pins_in_media;
int fv_pins_media(void) { return pins_in_media; }
static void find_media(const wchar_t *plugin_path) {
    wchar_t path[MAX_PATH + 64];
    unsigned n = 0, cut[2] = {0, 0};
    for (const wchar_t *p = plugin_path; p && *p && n < MAX_PATH; ++p) {
        path[n] = *p;
        if (*p == L'\\' || *p == L'/') cut[0] = cut[1], cut[1] = n;
        ++n;
    }
    if (!cut[0]) return; /* <mod>\plugins\<this>.dll: the mod's folder before "plugins" */
    n = cut[0];
    static const wchar_t rest[] = L"\\media\\UI\\Textures\\Forzavista\\pin_dot.swatchbin";
    for (unsigned i = 0; rest[i]; ++i) path[n++] = rest[i];
    path[n] = 0;
    DWORD attributes = GetFileAttributesW(path);
    pins_in_media = attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

/* ---- Extra Options' garage Photo Mode ---- */
static int (*photo_start)(void *page);
static int (*photo_active)(void);
static void find_photo(void) {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
    if (snapshot == INVALID_HANDLE_VALUE) return;
    MODULEENTRY32W entry;
    entry.dwSize = sizeof entry;
    for (BOOL more = Module32FirstW(snapshot, &entry); more && !photo_start; more = Module32NextW(snapshot, &entry)) {
        FARPROC start = GetProcAddress(entry.hModule, "FH2FFGaragePhotoStart");
        FARPROC active = GetProcAddress(entry.hModule, "FH2FFGaragePhotoActive");
        if (start && active) photo_start = (int (*)(void *))(void *)start, photo_active = (int (*)(void))(void *)active;
    }
    CloseHandle(snapshot);
}
int fv_garage_photo_start(void *page) { return photo_start ? photo_start(page) : 0; }
int fv_garage_photo_active(void) { return photo_active ? photo_active() : 0; }
int fv_garage_photo_available(void) { return photo_start != NULL; }

/* ---- entry ---- */
__declspec(dllexport) BOOL WINAPI FH2PluginInitialize(const PluginContext *context);
__declspec(dllexport) BOOL WINAPI FH2PluginInitialize(const PluginContext *context) {
    if (!context || context->size < sizeof(*context) || context->api_version < 1 || !context->game_image ||
        context->game_image_size != FV_IMAGE_SIZE)
        return FALSE; /* (not Fast & Furious's 27 Jul 2015 exe) */
    fv_game = context->game_image;
    context_log = context->log_utf8;
    find_media(context->plugin_path);
    find_photo();
    if (!forzavista_start()) return FALSE;
    fv_log(pins_in_media ? "FORZAVISTA: ready (Y on the garage's car; pins from the mod's media).\r\n"
                         : "FORZAVISTA: ready (Y on the garage's car; the mod's pin pictures aren't there: drawn pins).\r\n");
    if (!photo_start) fv_log("FORZAVISTA: Extra Options' garage Photo Mode isn't there; no photos from the seat.\r\n");
    return TRUE;
}

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID reserved);
BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(module);
    return TRUE;
}
