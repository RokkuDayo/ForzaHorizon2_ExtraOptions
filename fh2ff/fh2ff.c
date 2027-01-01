#include "shared/garage_recovery.h"
#include "fh2ff/internal.h"
#include "shared/plugins.h"
#include "shared/addons.h"
#include "fh2ff/settings.h"

/* Extra Options for Forza Horizon 2 Presents Fast & Furious. Each feature is the FH2 one's, with this game's
   code: the same game, four months older, so most of FH2's code is here at other addresses. Every feature
   checks the bytes it changes before it changes them; one that finds other code stays off and says so in
   FH2FF_ExtraOptions.log. Settings are in FH2FF_ExtraOptions.ini, read when the game starts. */

unsigned char *fh2ff_game;
static wchar_t ini_path[PATH_CAPACITY];
static int plugins_wanted, settings_ready;

/* Plugins load once the game is set up, as FH2's do (after its host setup): when the game first loads a UI
   page (settings.c's resource hook), not as Extra Options starts, when a plugin calling into the game's UI
   code would find it not made yet. */
void fh2ff_start_plugins(void) {
    if (plugins_wanted) plugins_start();
}
void fh2ff_settings_hooked(void) {
    settings_ready = 1;
}

extern const Fh2ffFeature fh2ff_skip_intro;
extern const Fh2ffFeature fh2ff_garage_photo_flow;
extern const Fh2ffFeature fh2ff_minimap_camera;
extern const Fh2ffFeature fh2ff_camera_fov;
extern const Fh2ffFeature fh2ff_presentation;
extern const Fh2ffFeature fh2ff_sun_shadows;
extern const Fh2ffFeature fh2ff_drift_camera;
extern const Fh2ffFeature fh2ff_photo_samples;
extern const Fh2ffFeature fh2ff_driver_model;
extern const Fh2ffFeature fh2ff_unlocks;
extern const Fh2ffFeature fh2ff_photo_mode;
extern const Fh2ffFeature fh2ff_display_units;
extern const Fh2ffFeature fh2ff_audio_volume;
extern const Fh2ffFeature fh2ff_return_garage;
extern const Fh2ffFeature fh2ff_lighting, fh2ff_nitrous, fh2ff_launch, fh2ff_shadows;
extern const Fh2ffFeature fh2ff_garage_photo;
extern const Fh2ffFeature fh2ff_media;
extern const Fh2ffFeature fh2ff_settings;

/* In the order they start: the garage photo's flow is first after the intro, as ui_screens.xml is read early;
   the garage photo itself last, as it hooks Photo Mode's start and end after the photo mode feature has. */
static const Fh2ffFeature *const features[] = {
    &fh2ff_skip_intro,    &fh2ff_garage_photo_flow, &fh2ff_minimap_camera,
    &fh2ff_camera_fov,    &fh2ff_presentation,      &fh2ff_sun_shadows,
    &fh2ff_drift_camera,  &fh2ff_photo_mode, /* validate the native restart call before photo_samples hooks it
                                              */
    &fh2ff_photo_samples, &fh2ff_driver_model,      &fh2ff_unlocks,
    &fh2ff_display_units, &fh2ff_audio_volume,      &fh2ff_return_garage,
    &fh2ff_lighting,      &fh2ff_nitrous,           &fh2ff_launch,
    &fh2ff_shadows,       &fh2ff_garage_photo,      &fh2ff_media,
    &fh2ff_settings,
};

void fh2ff_log(const char *text) {
    log_append(text);
}

void fh2ff_log_int(const char *label, long long value) {
    char digits[24];
    unsigned length = 0;
    unsigned long long magnitude = value < 0 ? 0ull - (unsigned long long)value : (unsigned long long)value;
    do
        digits[length++] = (char)('0' + magnitude % 10);
    while (magnitude /= 10);
    char text[256];
    unsigned at = 0;
    while (at < sizeof(text) - 24 && label[at]) {
        text[at] = label[at];
        ++at;
    }
    if (value < 0) text[at++] = '-';
    while (length)
        text[at++] = digits[--length];
    text[at++] = '\r';
    text[at++] = '\n';
    text[at] = 0;
    log_append(text);
}

void fh2ff_log_hex(const char *label, unsigned long long value) {
    char text[256];
    unsigned at = 0;
    while (at < sizeof(text) - 24 && label[at]) {
        text[at] = label[at];
        ++at;
    }
    text[at++] = '0';
    text[at++] = 'x';
    unsigned digits = 1;
    for (unsigned long long rest = value >> 4; rest; rest >>= 4)
        ++digits;
    for (unsigned i = digits; i; --i)
        text[at++] = "0123456789abcdef"[(value >> ((i - 1) * 4)) & 15];
    text[at++] = '\r';
    text[at++] = '\n';
    text[at] = 0;
    log_append(text);
}

const wchar_t *fh2ff_ini_path(void) {
    return ini_path;
}

int fh2ff_ini_int(const wchar_t *section, const wchar_t *key, int fallback) {
    wchar_t value[32];
    if (GetPrivateProfileStringW(section, key, L"", value, ARRAY_COUNT(value), ini_path) >=
        ARRAY_COUNT(value) - 1)
        return fallback;
    if (!value[0]) return fallback;
    int sign = 1, result = 0;
    const wchar_t *p = value;
    if (*p == L'-') {
        sign = -1;
        ++p;
    }
    if (!*p) return fallback;
    for (; *p; ++p) {
        if (*p < L'0' || *p > L'9') return fallback;
        int digit = *p - L'0';
        if (result > (2147483647 - digit) / 10) return fallback;
        result = result * 10 + digit;
    }
    return sign * result;
}

float fh2ff_ini_float(const wchar_t *section, const wchar_t *key, float fallback) {
    wchar_t value[32];
    if (GetPrivateProfileStringW(section, key, L"", value, ARRAY_COUNT(value), ini_path) >=
        ARRAY_COUNT(value) - 1)
        return fallback;
    const wchar_t *p = value;
    if (!*p) return fallback;
    int negative = 0;
    if (*p == L'-') {
        negative = 1;
        ++p;
    }
    float result = 0.0f, scale = 0.1f;
    int digits = 0;
    for (; *p >= L'0' && *p <= L'9'; ++p, ++digits)
        result = result * 10.0f + (float)(*p - L'0');
    if (*p == L'.' || *p == L',') {
        for (++p; *p >= L'0' && *p <= L'9'; ++p, ++digits, scale *= 0.1f)
            result += (float)(*p - L'0') * scale;
    }
    if (*p || !digits || result > 1000000.0f) return fallback;
    return negative ? -result : result;
}

int fh2ff_code_is(unsigned rva, const void *bytes, unsigned size) {
    unsigned char actual[64];
    return fh2ff_game && size <= sizeof(actual) && memory_read(fh2ff_game + rva, actual, size) &&
           memory_equal(actual, bytes, size);
}

int fh2ff_calls(unsigned rva, unsigned target) {
    unsigned char code[5];
    int distance;
    if (!fh2ff_game || !memory_read(fh2ff_game + rva, code, 5) || code[0] != 0xe8) return 0;
    memory_copy(&distance, code + 1, 4);
    return rva + 5 + (unsigned)distance == target;
}

static int rejected(const char *reason) {
    status_set(reason);
    log_append(reason);
    log_append("\r\n");
    return 0;
}

static int readable_image(unsigned char *base) {
    uintptr_t cursor = (uintptr_t)base, end = cursor + FH2FF_IMAGE_SIZE;
    if (!base || end < cursor) return 0;
    while (cursor < end) {
        MEMORY_BASIC_INFORMATION region;
        if (VirtualQuery((void *)cursor, &region, sizeof(region)) != sizeof(region) ||
            region.State != MEM_COMMIT || region.AllocationBase != base ||
            (region.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
            return 0;
        DWORD protection = region.Protect & 0xff;
        if (protection != PAGE_READONLY && protection != PAGE_READWRITE && protection != PAGE_WRITECOPY &&
            protection != PAGE_EXECUTE_READ && protection != PAGE_EXECUTE_READWRITE &&
            protection != PAGE_EXECUTE_WRITECOPY)
            return 0;
        uintptr_t next = (uintptr_t)region.BaseAddress + region.RegionSize;
        if (next <= cursor) return 0;
        cursor = next;
    }
    return 1;
}

#include "shared/ini_upgrade.h"
int fh2ff_initialize(unsigned title_id, unsigned char *game, const wchar_t *executable,
                     const wchar_t *directory) {
    if (title_id != FH2FF_TITLE_ID) return 0;
    if (!directory || !directory[0] || !path_join(ini_path, directory, L"FH2FF_ExtraOptions.ini"))
        return rejected("REFUSED: cannot resolve the Fast & Furious settings path. No patches applied.");
    log_title_start(directory, L"FH2FF_ExtraOptions.log", "Forza Horizon 2 Presents Fast & Furious");
    IMAGE_DOS_HEADER dos;
    IMAGE_NT_HEADERS64 nt;
    if (!memory_read(game, &dos, sizeof(dos)) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 64 ||
        dos.e_lfanew > 4096 || !memory_read(game + dos.e_lfanew, &nt, sizeof(nt)) ||
        nt.Signature != IMAGE_NT_SIGNATURE || nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        nt.FileHeader.TimeDateStamp != FH2FF_TIMESTAMP || nt.OptionalHeader.SizeOfImage != FH2FF_IMAGE_SIZE ||
        !readable_image(game))
        return rejected(
            "REFUSED: unsupported or modified Fast & Furious executable; only the 27 Jul 2015 build "
            "is supported. No patches applied.");
    ini_upgrade(ini_path, INI_FH2FF, log_append);
    log_fh2ff_settings(ini_path);
    if (!fh2ff_ini_int(L"Global", L"Enabled", 1)) {
        status_set("OK: Fast & Furious Extra Options disabled in FH2FF_ExtraOptions.ini.");
        log_append(status_get());
        log_append("\r\n");
        return 1;
    }
    log_append(EO_LOG_SECTION("FEATURES") "TITLE: Fast & Furious (5A9771A4).\r\n");
    fh2ff_game = game;
    fh2ff_bindings_load();
    fh2ff_settings_load();
    for (unsigned i = 0; i < ARRAY_COUNT(features); ++i) {
        if (!features[i]->start()) {
            log_append(features[i]->name);
            log_append(": off this session.\r\n");
        }
    }
    // Install even when the last mod folder has been removed.
    const unsigned stub = 0x3309f2, current = 0x33049e, fallback = 0x330536;
    unsigned char thunk[12], padding[12];
    for (unsigned j = 0; j < 12; ++j) padding[j] = 0xcc;
    garage_thunk(thunk, 0x40);
    GarageCall check, replace;
    garage_call(&check, 0x40, 0xf0, stub - current);
    garage_call(&replace, 0x40, 0xf8, stub - fallback);
    if (!fh2ff_code_is(current, check.original, check.size) ||
        !fh2ff_code_is(fallback, replace.original, replace.size) ||
        !fh2ff_patch_bytes(stub, padding, thunk, sizeof(thunk)) ||
        !fh2ff_patch_bytes(fallback, replace.original, replace.code, replace.size) ||
        !fh2ff_patch_bytes(current, check.original, check.code, check.size))
        log_append("GARAGE: startup recovery could not be fully installed.\r\n");
    /* Mods: FH2's loader, with mods\Forza Horizon 2 Presents Fast & Furious and its loadorder.txt. */
    if (fh2ff_ini_int(L"Mods", L"Enabled", 1)) {
        addons_configure_fh2ff(executable, directory);
        addons_layout_prepare();
        addons_layout_log();
        if (addons_configured()) {
            fh2ff_mods_start(directory); /* database.json, strings.json, the plugins' vehicle callback */
            plugins_configure(game, executable, 1);
            plugins_wanted = 1;
        }
    } else
        log_append(EO_LOG_SECTION("MOD LOADER") "MODS: disabled in FH2FF_ExtraOptions.ini.\r\n");
    log_append(EO_LOG_SECTION("INITIALIZATION"));
    /* without the resource hook (the game's pages not as expected), plugins load now, as before */
    if (plugins_wanted && !settings_ready) plugins_start();
    status_set("OK: Fast & Furious Extra Options initialized (5A9771A4).");
    log_append(status_get());
    log_append("\r\n");
    return 1;
}
