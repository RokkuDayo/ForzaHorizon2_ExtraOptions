#include "fm5/settings.h"
#include "fm5/camera.h"
#include "shared/support.h"
#include "shared/ingame.h"
#include "shared/logging.h"
typedef struct {
    unsigned magic, version;
    int values[FM5_SAVED_COUNT];
} Settings;
static int values[FM5_SAVED_COUNT];
/* Camera slot 12 is cockpit motion blur: enabled for a fresh settings file.
   A saved user choice remains authoritative. */
static const int defaults[FM5_SAVED_COUNT] = {FM5_CAMERA_DEFAULTS,
                                              0,
                                              0,
                                              0,
                                              100,
                                              100,
                                              100,
                                              100,
                                              100,
                                              100,
                                              100,
                                              100,
                                              100,
                                              100,
                                              100,
                                              100,
                                              100,
                                              100,
                                              1,
                                              0,
                                              1,
                                              1,
                                              1};
static wchar_t path[PATH_CAPACITY], ini[PATH_CAPACITY];
static const char *const names[] = {"DriftMode",
                                    "DriftChaseSensitivity",
                                    "DriftChaseSpeed",
                                    "DriftChaseRange",
                                    "DriftDriverSensitivity",
                                    "DriftDriverSpeed",
                                    "DriftDriverRange",
                                    "FOVChase",
                                    "FOVFarChase",
                                    "FOVDriver",
                                    "FOVHood",
                                    "FOVBumper",
                                    "CockpitMotionBlur",
                                    "LiveryResolution",
                                    "LiveryMSAA",
                                    "PlayerCharacter",
                                    "MusicVolume",
                                    "VoiceoverVolume",
                                    "CarVolume",
                                    "TyresVolume",
                                    "CollisionVolume",
                                    "CockpitSoundsVolume",
                                    "TrackAmbienceVolume",
                                    "CrowdVolume",
                                    "GarageAmbienceVolume",
                                    "WorldObjectsVolume",
                                    "EnvironmentReverbVolume",
                                    "WindVolume",
                                    "InterfaceSoundsVolume",
                                    "ForzavistaEffectsVolume",
                                    "RecommendedCars",
                                    "LaunchControlEnabled",
                                    "MotionBlurShutter",
                                    "AutodriveCinematic",
                                    "AutodriveMode",
                                    "PhotoSamplesPreset",
                                    "PowerUnits",
                                    "SpringUnits"};
_Static_assert(ARRAY_COUNT(names) == FM5_SAVED_COUNT, "FM5 menu keys");
typedef struct {
    uint64_t seen;
    unsigned count;
    int data[FM5_SAVED_COUNT];
} Parsed;
int *fm5_settings_values(void) {
    return values;
}
static int valid(unsigned i, int v) {
    if (i == FM5_POWER_UNITS || i == FM5_SPRING_UNITS) return (unsigned)v <= 3;
    if (i == FM5_PHOTO_SAMPLES) return v >= 0 && v <= 5;
    if (i == FM5_SHUTTER && v == 250) return 1;
    if (i == 0 || i == FM5_SHUTTER) return v >= 0 && v <= 2;
    if (i < 7) return v >= 0 && v <= 100;
    if (i < 12) return v >= 40 && v <= 240;
    if (i < 15 || i == FM5_RECOMMENDED_CARS || i == FM5_AUTODRIVE || i == FM5_AUTODRIVE_CINEMATIC ||
        i == FM5_LAUNCH_CONTROL)
        return v == 0 || v == 1;
    if (i == 15) return v >= 0;
    return v >= 0 && v <= 100;
}
static int setting_row(const char *key, const char *value, void *context) {
    Parsed *parsed = context;
    for (unsigned i = 0; i < ARRAY_COUNT(names); ++i) {
        if (!text_equal_ignore_case(key, names[i])) continue;
        if (!value) return 1;
        unsigned v;
        if ((parsed->seen & (1ull << i)) || !ini_number(&value, &v) || *value || v > INT32_MAX ||
            !valid(i, (int)v))
            return -1;
        parsed->seen |= 1ull << i;
        parsed->data[i] = (int)v;
        ++parsed->count;
        return 1;
    }
    return 0;
}
static int write_values(IniOutput *out, void *unused) {
    (void)unused;
    for (unsigned i = 0; i < ARRAY_COUNT(names); ++i) {
        if (!ini_string(out, names[i]) || !ini_string(out, "=") || !ini_uint(out, (unsigned)values[i]) ||
            !ini_string(out, "\r\n"))
            return 0;
    }
    return 1;
}
static int persist(void) {
    if (ingame_section(ini, setting_row, write_values, NULL)) return 1;
    log_append("INI: failed to save FM5 menu settings. Original DAT retained if present.\r\n");
    return 0;
}
void fm5_settings_save(void) {
    if (ini[0]) persist();
}
void fm5_settings_load(const wchar_t *directory) {
    memory_copy(values, defaults, sizeof(values));
    ini[0] = 0;
    Parsed parsed = {0};
    memory_copy(parsed.data, defaults, sizeof(defaults));
    if (!directory || !path_join(path, directory, L"FM5_ExtraOptions.dat") ||
        !path_join(ini, directory, L"FM5_ExtraOptions.ini") ||
        !ingame_section(ini, setting_row, NULL, &parsed)) {
        ini[0] = 0;
        log_append("INI: invalid or unreadable FM5 menu settings. Files retained.\r\n");
        return;
    }
    if (parsed.count) {
        memory_copy(values, parsed.data, sizeof(values));
        if (parsed.count < FM5_SAVED_COUNT) persist();
        return;
    }
    HANDLE file =
        CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        if (GetLastError() == ERROR_FILE_NOT_FOUND)
            persist();
        else
            ini[0] = 0;
        return;
    }
    Settings state = {0};
    DWORD read = 0;
    LARGE_INTEGER size;
    static const unsigned sizes[] = {72, 128, 132, 136};
    int ok = GetFileSizeEx(file, &size) && size.QuadPart <= (LONGLONG)sizeof(state) &&
             ReadFile(file, &state, sizeof(state), &read, NULL) && read == size.QuadPart &&
             state.magic == 0x35434f45 && state.version >= 3 && state.version <= 6 &&
             read == sizes[state.version - 3];
    CloseHandle(file);
    unsigned count = ok ? (read - 8) / 4 : 0;
    for (unsigned i = 0; i < count; ++i)
        if (!valid(i, state.values[i])) ok = 0;
    if (!ok) {
        ini[0] = 0;
        log_append("INI: invalid FM5 settings DAT retained. Saving disabled for this session.\r\n");
        return;
    }
    memory_copy(values, state.values, count * sizeof(int));
    if (persist()) recycle_import(path, &state, read, NULL, 0);
}
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) void Fm5TestSettingsLoad(const wchar_t *d) {
    fm5_settings_load(d);
}
__declspec(dllexport) void Fm5TestSettingsSave(void) {
    fm5_settings_save();
}
__declspec(dllexport) int *Fm5TestSettingsValues(void) {
    return values;
}
#endif
