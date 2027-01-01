#include "shared/logging.h"
#include "fh2/features.h"
#include "fh2/settings.h"
#include "shared/support.h"

static wchar_t runtime_log_path[PATH_CAPACITY];
static wchar_t startup_log_path[PATH_CAPACITY];

void log_reset(void) {
    runtime_log_path[0] = 0;
}

void log_set_named(const wchar_t *directory, const wchar_t *name) {
    path_join(runtime_log_path, directory, name);
}

void log_set_directory(const wchar_t *directory) {
    if (!path_join(runtime_log_path, directory, MOD_LOG_NAME)) {
        runtime_log_path[0] = 0;
    }
}

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) void Fh2TestLogDirectory(const wchar_t *directory) {
    log_set_directory(directory);
}
#endif

void log_append(const char *message) {
    if (!runtime_log_path[0]) {
        return;
    }
    HANDLE file = CreateFileW(runtime_log_path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                              OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        return;
    }
    DWORD bytes_written;
    WriteFile(file, message, (DWORD)text_length(message), &bytes_written, NULL);
    CloseHandle(file);
}

static void write_text(HANDLE file, const char *text) {
    DWORD bytes_written;
    WriteFile(file, text, (DWORD)text_length(text), &bytes_written, NULL);
}

int log_title_start(const wchar_t *directory, const wchar_t *name, const char *title) {
    if (!path_join(runtime_log_path, directory, name)) return 0;
    HANDLE file = CreateFileW(runtime_log_path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    if (file != INVALID_HANDLE_VALUE) {
        write_text(file, title);
        write_text(file, " Extra Options " MOD_VERSION "\r\n" EO_LOG_RULE);
        CloseHandle(file);
    }
    return 1;
}

static void log_settings_sections(const wchar_t *ini, const wchar_t *const *sections, unsigned count,
                                  int grouped);

void log_title_settings(const wchar_t *ini) {
    static const wchar_t *const sections[] = {L"Global",      L"Content", L"Frontend", L"LaunchControl",
                                              L"Bindings",    L"Mods",    L"Files",    L"Compatibility",
                                              L"Experiments", L"In-game"};
    log_settings_sections(ini, sections, ARRAY_COUNT(sections), 0);
}

void log_fh2ff_settings(const wchar_t *ini) {
    static const wchar_t *const sections[] = {
        L"Global", L"Frontend",      L"Compatibility", L"PhotoMode", L"ReturnGarage", L"GaragePhoto",
        L"Files",  L"LaunchControl", L"Bindings",      L"Mods",      L"In-game"};
    log_settings_sections(ini, sections, ARRAY_COUNT(sections), 1);
}

static void log_settings_sections(const wchar_t *ini, const wchar_t *const *sections, unsigned count,
                                  int grouped) {
    HANDLE file = CreateFileW(runtime_log_path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                              OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return;
    write_text(file, EO_LOG_SECTION("SETTINGS"));
    for (unsigned i = 0; i < count; i++) {
        static wchar_t rows[4096];
        DWORD n = GetPrivateProfileSectionW(sections[i], rows, ARRAY_COUNT(rows), ini);
        if (!n || n >= ARRAY_COUNT(rows) - 2) continue;
        // FH2FF uses identical keys such as On in several sections.
        if (grouped) {
            char name[64];
            if (WideCharToMultiByte(CP_UTF8, 0, sections[i], -1, name, sizeof(name), NULL, NULL)) {
                write_text(file, "[");
                write_text(file, name);
                write_text(file, "]\r\n");
            }
        }
        for (const wchar_t *row = rows; *row; row += lstrlenW(row) + 1) {
            char text[512];
            if (WideCharToMultiByte(CP_UTF8, 0, row, -1, text, sizeof(text), NULL, NULL)) {
                write_text(file, text);
                write_text(file, "\r\n");
            }
        }
    }
    CloseHandle(file);
}

static void write_number(HANDLE file, int value) {
    char number[12];
    char *cursor = number + sizeof(number) - 1;
    unsigned magnitude = value < 0 ? 0u - (unsigned)value : (unsigned)value;
    *cursor = 0;
    do {
        *--cursor = (char)('0' + magnitude % 10);
        magnitude /= 10;
    } while (magnitude);
    if (value < 0) {
        *--cursor = '-';
    }
    write_text(file, cursor);
}

void log_append_value(const char *label, int value) {
    if (!runtime_log_path[0]) {
        return;
    }
    HANDLE file = CreateFileW(runtime_log_path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                              OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file != INVALID_HANDLE_VALUE) {
        write_text(file, label);
        write_number(file, value);
        write_text(file, "\r\n");
        CloseHandle(file);
    }
}

void log_start(const wchar_t *directory, const ModOptions *options) {
    if (!path_join(startup_log_path, directory, MOD_LOG_NAME)) {
        return;
    }
    HANDLE file = CreateFileW(startup_log_path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        return;
    }
#ifdef FH2_AZIMUTH
    write_text(file, MOD_NAME " " MOD_VERSION "\r\n");
#else
    write_text(file, MOD_NAME " " MOD_VERSION " - xg.dll hook\r\n");
#endif
    write_text(file, EO_LOG_RULE);
    write_text(file, status_get());
    write_text(file, "\r\n" EO_LOG_SECTION("SETTINGS"));
    for (size_t index = 0; index < setting_count; ++index) {
        const SettingDefinition *definition = &setting_definitions[index];
        int value = settings_value(options, definition);
        write_text(file, definition->log_name);
        write_text(file, "=");
        write_number(file, value);
        write_text(file, "\r\n");
    }
    CloseHandle(file);
}
