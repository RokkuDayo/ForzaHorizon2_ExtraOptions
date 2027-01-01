#include "shared/boot_diagnostics.h"
#include "shared/addons.h"
#include "shared/addon_xml.h"
#ifdef FH2_ENABLE_FM5
#include "fm5/carbin.h"
#endif
#include "shared/plugins.h"
#include "shared/addon_database.h"
#include "shared/addon_cache.h"
#include "fh2/driver_options.h"
#include "shared/addon_strings.h"
#include "shared/addon_wheels.h"
#include "fh2/engine_swaps.h"
#include "fh2/transmission_swaps.h"
#include "shared/logging.h"
#include "shared/sha256.h"
#include "shared/support.h"

#include "shared/load_order.h"

enum { MAX_PLAN_BYTES = 64 * 1024 * 1024 };

typedef struct {
    const char *folder, *id;
    wchar_t *directory, *media;
    JsonDocument manifest, database, strings, drivers;
    JsonValue *dependencies;
    const char *parse_error;
    int invalid_driver, parsed, valid;
    volatile LONG active;
} Addon;

static wchar_t mods_directory[PATH_CAPACITY], content_directory[PATH_CAPACITY];
static Addon *addons;
AddonRuntime *addon_runtime;
unsigned addon_runtime_count;
static unsigned count;
static volatile LONG plan_bytes, budget_exceeded;
static int plan_disabled, loader_requested;
static char *load_order;
static INIT_ONCE discovery = INIT_ONCE_STATIC_INIT;
static SRWLOCK database_lock = SRWLOCK_INIT;
static volatile LONG database_thread;
static int captured_database;
static unsigned char *image;
static char vanilla_hash[65];
static int hash_ready;
static int fm5_mode, fh2ff_mode, cache_enabled;
static wchar_t cache_directory[PATH_CAPACITY], cache_root[PATH_CAPACITY];
static volatile LONG media_revision = 1;

static void report(const Addon *addon, const char *message) {
    log_append("MODS: ");
    if (addon) {
        log_append(addon->id ? addon->id : addon->folder);
        log_append(": ");
    }
    log_append(message);
    log_append("\r\n");
}

#include "shared/addon_layout.h"

static void clear_plan(void) {
    addon_xml_reset();
    layout_reset();
    addon_ids_reset();
    for (unsigned i = 0; i < count; ++i) {
        addon_json_free(&addons[i].manifest);
        addon_json_free(&addons[i].database);
        addon_json_free(&addons[i].strings);
        addon_json_free(&addons[i].drivers);
        if (addons[i].directory) {
            HeapFree(GetProcessHeap(), 0, addons[i].directory);
        }
        if (addons[i].media) {
            HeapFree(GetProcessHeap(), 0, addons[i].media);
        }
    }
    if (addons) HeapFree(GetProcessHeap(), 0, addons);
    if (addon_runtime) HeapFree(GetProcessHeap(), 0, addon_runtime);
    addons = NULL;
    addon_runtime = NULL;
    addon_runtime_count = 0;
    if (load_order) {
        HeapFree(GetProcessHeap(), 0, load_order);
    }
    load_order = NULL;
    count = plan_bytes = 0;
    plan_disabled = loader_requested = 0;
    InterlockedIncrement(&media_revision);
    hash_ready = 0;
    vanilla_hash[0] = 0;
    discovery = (INIT_ONCE)INIT_ONCE_STATIC_INIT;
}

static int parent_directory(wchar_t *output, const wchar_t *file) {
    size_t size = 0, last = 0;
    while (file[size] && size < PATH_CAPACITY - 1) {
        output[size] = file[size];
        if (file[size] == L'\\' || file[size] == L'/') {
            last = size + 1;
        }
        ++size;
    }
    output[last] = 0;
    return last && !file[size];
}

static void check_load_order(void) {
    DWORD attributes = mods_directory[0] ? GetFileAttributesW(mods_directory) : INVALID_FILE_ATTRIBUTES;
    loader_requested = attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
}

void addons_configure(const wchar_t *game_executable) {
    fm5_mode = fh2ff_mode = 0;
    cache_enabled = 0;
    cache_directory[0] = cache_root[0] = 0;
    clear_plan();
    mods_directory[0] = content_directory[0] = 0;
    if (!parent_directory(content_directory, game_executable)) {
        return;
    }
    wchar_t *base = HeapAlloc(GetProcessHeap(), 0, PATH_CAPACITY * sizeof(wchar_t));
    if (!base) {
        return;
    }
#ifdef FH2_AZIMUTH
    DWORD size = GetModuleFileNameW(NULL, base, PATH_CAPACITY);
    if (!size || size >= PATH_CAPACITY || !parent_directory(base, base)) {
        base[0] = 0;
    }
#else
    lstrcpyW(base, content_directory);
#endif
    if (base[0]) {
        layout_configure(base);
    }
    HeapFree(GetProcessHeap(), 0, base);
    check_load_order();
}

// FM6 uses the Motorsport database schema but has no legacy folders to migrate.
int addons_configure_fm6(const wchar_t *exe, const wchar_t *host) {
    clear_plan();
    fh2ff_mode = 0;
    fm5_mode = 2;
    static wchar_t fm6_ini[PATH_CAPACITY];
    cache_enabled = path_join(fm6_ini, host, L"FM6_ExtraOptions.ini") &&
                    GetPrivateProfileIntW(L"Mods", L"DatabaseCache", 1, fm6_ini) == 1;
    loader_requested = 0;
    if (!parent_directory(content_directory, exe) || !path_join(layout_root, host, L"mods") ||
        !layout_directory(layout_root) || !path_join(mods_directory, layout_root, L"Forza Motorsport 6") ||
        !layout_directory(mods_directory) || !path_join(cache_root, layout_root, L"Cache") ||
        !layout_directory(cache_root))
        return 0;
    loader_requested = 1;
    return 1;
}

void addons_configure_fm5(const wchar_t *executable) {
    addons_configure(executable);
    fm5_mode = 1;
    layout_reset();
    static wchar_t host[PATH_CAPACITY];
    DWORD n = GetModuleFileNameW(NULL, host, PATH_CAPACITY);
    mods_directory[0] = 0;
    if (n && n < PATH_CAPACITY && parent_directory(host, host)) layout_configure(host);
    check_load_order();
}
void addons_configure_fh2ff(const wchar_t *exe, const wchar_t *host) {
    clear_plan();
    layout_reset();
    fm5_mode = cache_enabled = loader_requested = 0;
    fh2ff_mode = 1;
    cache_directory[0] = cache_root[0] = mods_directory[0] = content_directory[0] = 0;
    if (parent_directory(content_directory, exe)) layout_configure(host);
}
void addons_cache_configure(const wchar_t *directory, int enabled, int fm5) {
    cache_root[0] = cache_directory[0] = 0;
    static wchar_t parent[PATH_CAPACITY];
    int ready = path_join(parent, directory, L"mods") && path_join(cache_root, parent, L"Cache");
    cache_enabled = enabled && ready &&
                    path_join(cache_directory, cache_root,
                              fm5          ? L"fm5-db"
                              : fh2ff_mode ? L"fh2ff-db"
                                           : L"fh2-db");
}
int addons_cache_folder(wchar_t *out, const wchar_t *leaf) {
    static wchar_t parent[PATH_CAPACITY];
    if (!cache_root[0] || !parent_directory(parent, cache_root) || !layout_directory(parent) ||
        !layout_directory(cache_root) || !path_join(out, cache_root, leaf))
        return 0;
    return layout_directory(out);
}
int addons_is_fm5(void) {
    return fm5_mode == 1;
}
int addons_is_fm6(void) {
    return fm5_mode == 2;
}
int addons_is_fh2ff(void) {
    return fh2ff_mode;
}
void addons_database_profile(unsigned char *base, const AddonSqlite *api) {
    image = base;
    addon_database_bind_profile(api, "media/db/gamedb.slt");
}

int addons_configured(void) {
    return loader_requested;
}

int addons_physical_path(const wchar_t *path) {
#ifdef FH2_ENABLE_FM5
    if (fm5_mode && fm5_carbin_physical(path)) return 1;
#endif
    if (!fm5_mode || !path || !mods_directory[0]) return 0;
    size_t n = (size_t)lstrlenW(mods_directory);
    return (size_t)lstrlenW(path) > n && path[n] == L'\\' &&
           CompareStringOrdinal(path, (int)n, mods_directory, (int)n, TRUE) == CSTR_EQUAL;
}

const wchar_t *addons_content_directory(void) {
    return content_directory;
}

static int reserve_plan_bytes(LONG bytes) {
    LONG used;
    do {
        used = InterlockedCompareExchange(&plan_bytes, 0, 0);
        if (bytes > MAX_PLAN_BYTES - used) {
            InterlockedExchange(&budget_exceeded, 1);
            return 0;
        }
    } while (InterlockedCompareExchange(&plan_bytes, used + bytes, used) != used);
    return 1;
}

static char *read_file(const wchar_t *path, unsigned maximum, size_t *length) {
    *length = 0;
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        return NULL;
    }
    LARGE_INTEGER size;
    char *data = NULL;
    DWORD read = 0;
    if (GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= maximum &&
        reserve_plan_bytes((LONG)size.QuadPart)) {
        data = HeapAlloc(GetProcessHeap(), 0, (size_t)size.QuadPart + 1);
        if (data && ReadFile(file, data, (DWORD)size.QuadPart, &read, NULL) && read == (DWORD)size.QuadPart) {
            data[read] = 0;
            *length = read;
        } else {
            InterlockedExchangeAdd(&plan_bytes, -(LONG)size.QuadPart);
            if (data) {
                HeapFree(GetProcessHeap(), 0, data);
            }
            data = NULL;
        }
    }
    CloseHandle(file);
    return data;
}

static int exists(const wchar_t *path, int directory) {
    DWORD attributes = GetFileAttributesW(path);
    return attributes != INVALID_FILE_ATTRIBUTES && !!(attributes & FILE_ATTRIBUTE_DIRECTORY) == directory;
}

static int relative_path(const char *text, size_t size, int single) {
    if (!size || text_length(text) != size || text[0] == '/' || text[0] == '\\') {
        return 0;
    }
    size_t component = 0;
    for (size_t i = 0; i <= size; ++i) {
        unsigned char ch = (unsigned char)text[i];
        if (i == size || ch == '/' || ch == '\\') {
            if ((single && i != size) || i == component || (i - component == 1 && text[component] == '.') ||
                (i - component == 2 && text[component] == '.' && text[component + 1] == '.') ||
                text[i - 1] == '.' || text[i - 1] == ' ') {
                return 0;
            }
            component = i + 1;
        } else if (ch < 32 || ch == ':' || ch == '<' || ch == '>' || ch == '*' || ch == '?' || ch == '"' ||
                   ch == '|') {
            return 0;
        }
    }
    return 1;
}

static wchar_t *join_utf8(const wchar_t *base, const char *relative, size_t length, int single) {
    if (!relative_path(relative, length, single) || length > 32767) {
        return NULL;
    }
    int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, relative, (int)length, NULL, 0);
    size_t base_length = 0;
    while (base[base_length]) {
        ++base_length;
    }
    if (!size || base_length + (unsigned)size + 2 >= PATH_CAPACITY) {
        return NULL;
    }
    wchar_t *result = HeapAlloc(GetProcessHeap(), 0, (base_length + size + 2) * sizeof(wchar_t));
    if (!result) {
        return NULL;
    }
    memory_copy(result, base, base_length * sizeof(wchar_t));
    if (base_length && base[base_length - 1] != L'\\' && base[base_length - 1] != L'/') {
        result[base_length++] = L'\\';
    }
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, relative, (int)length, result + base_length,
                             size)) {
        HeapFree(GetProcessHeap(), 0, result);
        return NULL;
    }
    result[base_length + size] = 0;
    return result;
}

static int read_document(const wchar_t *path, JsonDocument *document) {
    size_t length;
    char *data = read_file(path, 16 * 1024 * 1024, &length);
    return data && addon_json_parse(document, data, length) && document->root->kind == JSON_OBJECT;
}

static int valid_id(const JsonValue *value) {
    if (!value || value->kind != JSON_STRING || !value->length || value->length > 128) {
        return 0;
    }
    for (size_t i = 0; i < value->length; ++i) {
        char ch = value->text[i];
        if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-') ||
            (ch == '-' && (!i || i == value->length - 1 || value->text[i - 1] == '-'))) {
            return 0;
        }
    }
    return 1;
}

static int dependencies_ready(const Addon *addon, int active) {
    if (!addon->dependencies) {
        return 1;
    }
    if (addon->dependencies->kind != JSON_ARRAY) {
        return 0;
    }
    for (JsonValue *dependency = addon->dependencies->child; dependency; dependency = dependency->next) {
        int found = 0;
        for (const Addon *prior = addons; prior < addon; ++prior) {
            if (prior->valid && addon_json_is(dependency, prior->id) &&
                (!active || InterlockedCompareExchange((volatile LONG *)&prior->active, 0, 0))) {
                found = 1;
                break;
            }
        }
        if (!found) {
            return 0;
        }
    }
    return 1;
}

static int prune_load_order(char *data, DWORD *length, unsigned *removed) {
    DWORD read = *length >= 3 && memory_equal(data, "\xef\xbb\xbf", 3) ? 3 : 0;
    DWORD written = read;
    while (read < *length) {
        DWORD line = read;
        while (read < *length && data[read] != '\r' && data[read] != '\n') {
            ++read;
        }
        DWORD start = line, end = read;
        if (read < *length && data[read++] == '\r' && read < *length && data[read] == '\n') {
            ++read;
        }
        while (start < end && (data[start] == ' ' || data[start] == '\t')) {
            ++start;
        }
        while (end > start && (data[end - 1] == ' ' || data[end - 1] == '\t')) {
            --end;
        }
        int missing = 0;
        if (start < end && data[start] != '#') {
            char saved = data[end];
            data[end] = 0;
            int valid_name = relative_path(data + start, end - start, 1);
            wchar_t *folder = valid_name ? join_utf8(mods_directory, data + start, end - start, 1) : NULL;
            data[end] = saved;
            if (valid_name && !folder) {
                return 0;
            }
            if (folder) {
                DWORD attributes = GetFileAttributesW(folder);
                DWORD error = attributes == INVALID_FILE_ATTRIBUTES ? GetLastError() : 0;
                missing = attributes == INVALID_FILE_ATTRIBUTES
                              ? error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND
                              : !(attributes & FILE_ATTRIBUTE_DIRECTORY);
                HeapFree(GetProcessHeap(), 0, folder);
            }
        }
        if (missing) {
            ++*removed;
        } else {
            memory_copy(data + written, data + line, read - line);
            written += read - line;
        }
    }
    data[written] = 0;
    *length = written;
    return 1;
}

static int write_load_order(const wchar_t *path, const char *data, DWORD length) {
    wchar_t name[64] = L"loadorder.extra-options-";
    unsigned at = ARRAY_COUNT(L"loadorder.extra-options-") - 1;
    uint64_t unique = ((uint64_t)GetCurrentProcessId() << 32) ^ GetTickCount64();
    for (unsigned digit = 16; digit; --digit) {
        name[at++] = L"0123456789abcdef"[(unique >> ((digit - 1) * 4)) & 15];
    }
    lstrcpyW(name + at, L".tmp");
    wchar_t *temporary = HeapAlloc(GetProcessHeap(), 0, PATH_CAPACITY * sizeof(wchar_t));
    if (!temporary) {
        return 0;
    }
    HANDLE file =
        path_join(temporary, mods_directory, name)
            ? CreateFileW(temporary, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL)
            : INVALID_HANDLE_VALUE;
    int valid = file != INVALID_HANDLE_VALUE;
    if (valid) {
        DWORD written = 0;
        valid = WriteFile(file, data, length, &written, NULL) && written == length && FlushFileBuffers(file);
        valid &= CloseHandle(file) != 0;
        if (valid) {
            valid = MoveFileExW(temporary, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
        }
        if (!valid) {
            DeleteFileW(temporary);
        }
    }
    HeapFree(GetProcessHeap(), 0, temporary);
    return valid;
}

static char *refresh_load_order(const wchar_t *path, size_t *length) {
    *length = 0;
    HANDLE file = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        return NULL;
    }
    LARGE_INTEGER size;
    unsigned capacity = 0;
    DWORD bytes = 0;
    int valid = GetFileSizeEx(file, &size) && size.QuadPart >= 0 && size.QuadPart <= MAX_LOAD_ORDER;
    char *data =
        valid ? order_reserve(NULL, &capacity, (unsigned)size.QuadPart + 1, MAX_LOAD_ORDER + 1, 1) : NULL;
    valid = valid && data;
    if (valid && size.QuadPart) {
        valid = ReadFile(file, data, (DWORD)size.QuadPart, &bytes, NULL) && bytes == size.QuadPart &&
                text_length(data) == bytes &&
                MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, data, (int)bytes, NULL, 0);
    }
    unsigned removed = 0, added = 0;
    if (valid) {
        valid = prune_load_order(data, &bytes, &removed);
    }
    wchar_t *search = HeapAlloc(GetProcessHeap(), 0, PATH_CAPACITY * sizeof(wchar_t));
    if (search && !path_join(search, mods_directory, L"*")) {
        HeapFree(GetProcessHeap(), 0, search);
        search = NULL;
    }
    OrderNames *listed = valid ? order_index(data, bytes) : NULL;
    valid = valid && search && listed;
    wchar_t **folders = NULL;
    unsigned folder_capacity = 0;
    unsigned found = 0;
    WIN32_FIND_DATAW entry;
    HANDLE find = valid && search ? FindFirstFileW(search, &entry) : INVALID_HANDLE_VALUE;
    if (find != INVALID_HANDLE_VALUE) {
        do {
            if (!(entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
                (entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || entry.cFileName[0] == L'.') {
                continue;
            }
            if (order_status(listed, entry.cFileName) != ORDER_NEW) continue;
            if (found == MAX_ADDONS) {
                report(NULL, "more than 1024 enabled mods; disable mods in loadorder.txt");
                valid = 0;
                break;
            }
            wchar_t **next =
                order_reserve(folders, &folder_capacity, found + 1, MAX_ADDONS, sizeof(*folders));
            if (!next) {
                valid = 0;
                break;
            }
            folders = next;
            size_t chars = (size_t)lstrlenW(entry.cFileName) + 1;
            wchar_t *name = HeapAlloc(GetProcessHeap(), 0, chars * sizeof(wchar_t));
            if (!name) {
                valid = 0;
                break;
            }
            memory_copy(name, entry.cFileName, chars * sizeof(wchar_t));
            unsigned insert = found++;
            while (insert && lstrcmpiW(folders[insert - 1], name) > 0) {
                folders[insert] = folders[insert - 1];
                --insert;
            }
            folders[insert] = name;
        } while (FindNextFileW(find, &entry));
        FindClose(find);
    }
    if (listed) HeapFree(GetProcessHeap(), 0, listed);
    char name[1024];
    for (unsigned i = 0; valid && i < found; ++i) {
        int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, folders[i], -1, name, sizeof(name),
                                       NULL, NULL);
        if (!size || !relative_path(name, (size_t)size - 1, 1)) {
            valid = 0;
            break;
        }
        unsigned newline = bytes && data[bytes - 1] != '\n' && data[bytes - 1] != '\r' ? 2 : 0;
        char *next =
            order_reserve(data, &capacity, bytes + newline + (unsigned)size + 2, MAX_LOAD_ORDER + 1, 1);
        if (!next) {
            valid = 0;
            break;
        }
        data = next;
        if (newline) {
            data[bytes++] = '\r';
            data[bytes++] = '\n';
        }
        memory_copy(data + bytes, name, (size_t)size - 1);
        bytes += (unsigned)size - 1;
        data[bytes++] = '\r';
        data[bytes++] = '\n';
        data[bytes] = 0;
        ++added;
    }
    CloseHandle(file);
    if (valid && (removed || added)) {
        valid = write_load_order(path, data, bytes);
        if (valid && removed) {
            report(NULL, "missing mod folders removed from loadorder.txt");
        }
        if (valid && added) {
            report(NULL, "new mod folders appended to loadorder.txt");
        }
    }
    if (search) {
        HeapFree(GetProcessHeap(), 0, search);
    }
    if (folders) {
        for (unsigned i = 0; i < found; ++i) {
            HeapFree(GetProcessHeap(), 0, folders[i]);
        }
        HeapFree(GetProcessHeap(), 0, folders);
    }
    if (!valid) {
        if (data) {
            HeapFree(GetProcessHeap(), 0, data);
        }
        return NULL;
    }
    *length = bytes;
    return data;
}

static int parse_addon(Addon *addon) {
    wchar_t *path = join_utf8(addon->directory, "mod.json", 8, 0);
    if (path && !exists(path, 0)) {
        HeapFree(GetProcessHeap(), 0, path);
        path = join_utf8(addon->directory, "addon.json", 10, 0);
    }
    if (!path) {
        return 0;
    }
    int manifest_exists = exists(path, 0);
    int valid = !manifest_exists || read_document(path, &addon->manifest);
    HeapFree(GetProcessHeap(), 0, path);
    if (!valid) {
        addon->parse_error = "invalid mod manifest; addon disabled";
        return 0;
    }
    JsonValue *manifest = addon->manifest.root;
    if (manifest) {
        unsigned version;
        JsonValue *id = addon_json_get(manifest, "id");
        if (!addon_json_uint(addon_json_get(manifest, "format_version"), &version) || version != 1 ||
            !valid_id(id)) {
            addon->parse_error = "unsupported manifest format or invalid ID; addon disabled";
            return 0;
        }
        addon->id = id->text;
        addon->dependencies = addon_json_get(manifest, "dependencies");
    }
    JsonValue *database = addon_json_get(manifest, "database"), *media = addon_json_get(manifest, "media");
    if (database && database->kind != JSON_NULL && database->kind != JSON_STRING) {
        return 0;
    }
    if (media && media->kind != JSON_NULL && media->kind != JSON_STRING) {
        return 0;
    }
    if (!database || database->kind == JSON_STRING) {
        const char *filename = database ? database->text : "database.json";
        path = join_utf8(addon->directory, filename, database ? database->length : 13, 0);
        if (!path) {
            return 0;
        }
        int present = exists(path, 0);
        valid = present ? read_document(path, &addon->database) : !database;
        HeapFree(GetProcessHeap(), 0, path);
        if (!valid) {
            addon->parse_error = "missing/invalid database JSON; addon disabled";
            return 0;
        }
        // The containing folder/manifest owns the database. Legacy addon_id
        // metadata must not reject a file or make two folders duplicate mods.
    }
    JsonValue *strings = addon_json_get(manifest, "strings");
    if (strings && strings->kind != JSON_NULL && strings->kind != JSON_STRING) {
        return 0;
    }
    if (!strings || strings->kind == JSON_STRING) {
        path = join_utf8(addon->directory, strings ? strings->text : "strings.json",
                         strings ? strings->length : 12, 0);
        if (!path) {
            return 0;
        }
        int present = exists(path, 0);
        valid = present ? read_document(path, &addon->strings) : !strings;
        HeapFree(GetProcessHeap(), 0, path);
        if (!valid || (present && !addon_strings_validate(addon->strings.root))) {
            addon->parse_error = "missing/invalid strings JSON; mod disabled";
            return 0;
        }
    }
    path = join_utf8(addon->directory, "driver.json", 11, 0);
    if (path && exists(path, 0)) {
        unsigned version = 0;
        const JsonValue *rows;
        if (!read_document(path, &addon->drivers) ||
            !addon_json_uint(addon_json_get(addon->drivers.root, "format_version"), &version) ||
            version != 1 || !(rows = addon_json_get(addon->drivers.root, "drivers")) ||
            rows->kind != JSON_OBJECT) {
            addon->invalid_driver = 1;
            addon_json_free(&addon->drivers);
            addon->drivers = (JsonDocument){0};
        }
    }
    if (path) HeapFree(GetProcessHeap(), 0, path);
    return 1;
}

static int activate_addon(Addon *addon) {
    if (addon->parse_error) report(addon, addon->parse_error);
    if (addon->invalid_driver) report(addon, "invalid driver.json ignored");
    if (!addon->parsed) return 0;
    JsonValue *media = addon_json_get(addon->manifest.root, "media");
    if (!addon->id) {
        addon->id = addon->folder;
    }
    for (Addon *prior = addons; prior < addon; ++prior) {
        if (prior->id && text_equal_ignore_case(prior->id, addon->id)) {
            report(addon, "duplicate addon ID; addon disabled");
            return 0;
        }
    }
    if (!media || media->kind == JSON_STRING) {
        addon->media =
            join_utf8(addon->directory, media ? media->text : "media", media ? media->length : 5, 0);
        if (!addon->media) {
            return 0;
        }
        if (!exists(addon->media, 1)) {
            HeapFree(GetProcessHeap(), 0, addon->media);
            addon->media = NULL;
        }
    }
    if (!dependencies_ready(addon, 0)) {
        report(addon, "dependency missing, disabled or later in load order; addon disabled");
        return 0;
    }
    addon->valid = 1;
    if (!addon->database.root && dependencies_ready(addon, 1)) {
        InterlockedExchange(&addon->active, 1);
    }
    report(addon,
           addon->database.root ? "database queued" : "media addon ready");
    return 1;
}

static void CALLBACK parse_packages(PTP_CALLBACK_INSTANCE instance, void *context, PTP_WORK work) {
    (void)instance;
    (void)work;
    volatile LONG *next = context;
    for (;;) {
        unsigned i = (unsigned)InterlockedIncrement(next) - 1;
        if (i >= count) return;
        Addon *addon = &addons[i];
        if (!addon->directory) continue;
        uint64_t begin = boot_diag_now();
        addon->parsed = parse_addon(addon);
        boot_diag_end("mods.parse_validate_manifest_db_strings", addon->folder, begin);
    }
}

static void prepare_packages(void) {
    LONG initial_bytes = plan_bytes, next = 0;
    budget_exceeded = 0;
    SYSTEM_INFO system;
    GetSystemInfo(&system);
    unsigned workers = system.dwNumberOfProcessors > 4 ? 4 : system.dwNumberOfProcessors;
    if (workers > count) workers = count;
    PTP_WORK work = workers > 1 ? CreateThreadpoolWork(parse_packages, &next, NULL) : NULL;
    if (work)
        for (unsigned i = 1; i < workers; ++i) SubmitThreadpoolWork(work);
    parse_packages(NULL, &next, NULL);
    if (work) {
        WaitForThreadpoolWorkCallbacks(work, TRUE);
        CloseThreadpoolWork(work);
    }

    // Only load order may decide which files fit the shared byte limit.
    if (workers > 1 && budget_exceeded) {
        for (unsigned i = 0; i < count; ++i) {
            Addon *a = &addons[i];
            addon_json_free(&a->manifest);
            addon_json_free(&a->database);
            addon_json_free(&a->strings);
            addon_json_free(&a->drivers);
            a->id = a->parse_error = NULL;
            a->dependencies = NULL;
            a->invalid_driver = a->parsed = 0;
        }
        plan_bytes = initial_bytes;
        next = 0;
        parse_packages(NULL, &next, NULL);
    }

    // Dependencies, duplicate IDs and diagnostics always follow loadorder.txt.
    for (unsigned i = 0; i < count; ++i) {
        Addon *addon = &addons[i];
        if (!addon->directory) report(addon, "folder missing; addon disabled");
        else if (!activate_addon(addon)) report(addon, "addon rejected; its media will not be used");
    }
}

static BOOL CALLBACK discover_impl(PINIT_ONCE once, void *parameter, void **context) {
    (void)once;
    (void)parameter;
    (void)context;
    if (!mods_directory[0] || (layout_error && !layout_deferred)) {
        return TRUE;
    }
    wchar_t *path = join_utf8(layout_legacy_order() ? layout_root : mods_directory, "loadorder.txt", 13, 0);
    if (!path) {
        return TRUE;
    }
    size_t length;
    uint64_t order_begin = boot_diag_now();
    if (layout_legacy_order()) {
        /* Never prune/rewrite the migration marker: some folders still live
           at the old root, and its exact priority/comments must survive. */
        load_order = read_file(path, MAX_LOAD_ORDER, &length);
        if (load_order &&
            (text_length(load_order) != length ||
             !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, load_order, (int)length, NULL, 0))) {
            HeapFree(GetProcessHeap(), 0, load_order);
            load_order = NULL;
        }
    } else
        load_order = refresh_load_order(path, &length);
    boot_diag_end("mods.scan_refresh_loadorder", NULL, order_begin);
    HeapFree(GetProcessHeap(), 0, path);
    if (!load_order) {
        report(NULL, "cannot read/update UTF-8 loadorder.txt (2 MiB maximum); "
                     "loader disabled");
        return TRUE;
    }
    char *cursor = load_order;
    if (length >= 3 && memory_equal(cursor, "\xef\xbb\xbf", 3)) {
        cursor += 3;
    }
    // Count enabled lines before handing out stable pointers to package records.
    unsigned slots = 0;
    for (const char *p = cursor; *p && slots < MAX_ADDONS;) {
        while (*p == ' ' || *p == '\t')
            ++p;
        if (*p && *p != '#' && *p != '\r' && *p != '\n') ++slots;
        while (*p && *p != '\r' && *p != '\n')
            ++p;
        if (*p) ++p;
    }
    if (!slots) return TRUE;
    addons = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, slots * sizeof(*addons));
    addon_runtime = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, slots * sizeof(*addon_runtime));
    if (!addons || !addon_runtime) {
        report(NULL, "cannot allocate mod records; loader disabled");
        goto invalid;
    }
    addon_runtime_count = slots;
    while (*cursor) {
        char *start = cursor;
        while (*cursor && *cursor != '\r' && *cursor != '\n') {
            ++cursor;
        }
        if (*cursor) {
            *cursor++ = 0;
        }
        while (*start == ' ' || *start == '\t') {
            ++start;
        }
        size_t size = text_length(start);
        while (size && (start[size - 1] == ' ' || start[size - 1] == '\t')) {
            start[--size] = 0;
        }
        if (!size || *start == '#') {
            continue;
        }
        if (count == slots) {
            report(NULL, "more than 1024 enabled mods; loader disabled; disable mods in loadorder.txt");
            goto invalid;
        }
        if (!relative_path(start, size, 1)) {
            report(NULL, "invalid load-order entry; loader disabled");
            goto invalid;
        }
        Addon *addon = &addons[count++];
        addon->folder = start;
        addon->directory = join_utf8(mods_directory, start, size, 1);
        if (!addon->directory || !exists(addon->directory, 1)) {
            if (addon->directory) HeapFree(GetProcessHeap(), 0, addon->directory);
            addon->directory = NULL;
            continue;
        }
        for (Addon *prior = addons; prior < addon; ++prior) {
            if (prior->directory && !lstrcmpiW(prior->directory, addon->directory)) {
                report(NULL, "duplicate folder in loadorder.txt; loader disabled");
                goto invalid;
            }
        }
    }
    prepare_packages();
    return TRUE;
invalid:
    plan_disabled = 1;
    for (unsigned i = 0; i < count; ++i) {
        addons[i].valid = 0;
        InterlockedExchange(&addons[i].active, 0);
    }
    return TRUE;
}

static BOOL CALLBACK discover(PINIT_ONCE once, void *parameter, void **context) {
    uint64_t begin = boot_diag_now();
    BOOL result = discover_impl(once, parameter, context);
    boot_diag_end("mods.discovery_total", NULL, begin);
    return result;
}

unsigned addons_media_revision(void) {
    return (unsigned)InterlockedCompareExchange(&media_revision, 0, 0);
}

unsigned addons_count(void) {
    InitOnceExecuteOnce(&discovery, discover, NULL, NULL);
    return plan_disabled ? 0 : count;
}

const wchar_t *addons_directory(unsigned index) {
    return index < addons_count() && addons[index].valid ? addons[index].directory : NULL;
}

const wchar_t *addons_media_folder(unsigned index) {
    return index < addons_count() && addons[index].valid ? addons[index].media : NULL;
}

int addons_media_active(unsigned index) {
    return index < count && InterlockedCompareExchange(&addons[index].active, 0, 0) != 0;
}

// NULL language probes for any translation (FM6 reserved tile registration).
// Later active mods take priority per language. An exact match anywhere beats an English fallback.
const char *addons_driver_name(const char *media, const char *language) {
    const char *fallback = language ? media : NULL;
    for (unsigned i = count; i-- > 0;) {
        if (!addons_media_active(i) || !addons[i].drivers.root) continue;
        const JsonValue *rows = addon_json_get(addons[i].drivers.root, "drivers");
        for (const JsonValue *row = rows->child; row; row = row->next) {
            if (!text_equal_ignore_case(row->name, media)) continue;
            const JsonValue *names = addon_json_get(row, "localized_name");
            if (!names || names->kind != JSON_OBJECT) continue;
            for (const JsonValue *n = names->child; n; n = n->next) {
                if (n->kind != JSON_STRING || !n->length || n->length >= 128) continue;
                int exact = !language || text_equal_ignore_case(n->name, language);
                if (!exact && (fallback != media || !text_equal_ignore_case(n->name, "EN"))) continue;
                size_t j = 0;
                while (j < n->length && (unsigned char)n->text[j] >= 32)
                    ++j;
                if (j != n->length) continue;
                if (exact) return n->text;
                fallback = n->text;
            }
        }
    }
    return fallback;
}

void addons_driver_label(const char *media, const void *tables, wchar_t out[128]) {
    unsigned char *manager = NULL;
    struct {
        char code[16];
        size_t length, capacity;
    } lang;
    const char *language = "EN";
    if (tables && memory_read(tables, &manager, sizeof(manager)) && manager &&
        memory_read(manager + 0x30, &lang, sizeof(lang)) && lang.capacity == 15 && lang.length >= 2 &&
        lang.length <= 3 && !lang.code[lang.length])
        language = lang.code;
    const char *name = addons_driver_name(media, language);
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name, -1, out, 128)) out[0] = 0;
}

const JsonValue *addons_strings_document(unsigned index) {
    return index < addons_count() && addons[index].valid ? addons[index].strings.root : NULL;
}

const JsonValue *addons_database_document(unsigned index) {
    return index < addons_count() && addons[index].valid ? addons[index].database.root : NULL;
}
const JsonValue *addons_manifest_document(unsigned index) {
    return index < addons_count() && addons[index].valid ? addons[index].manifest.root : NULL;
}
static void hash_vanilla(void) {
    if (hash_ready) {
        return;
    }
    hash_ready = 1;
    const char *database_path = fm5_mode ? "media/db/gamedb.slt" : "media/stripped/gamedbRC.slt";
    wchar_t *path = join_utf8(content_directory, database_path, text_length(database_path), 0);
    if (!path) {
        return;
    }
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    HeapFree(GetProcessHeap(), 0, path);
    if (file == INVALID_HANDLE_VALUE) {
        return;
    }
    Sha256Context hash;
    sha256_initialize(&hash);
    unsigned char *buffer = HeapAlloc(GetProcessHeap(), 0, 65536), digest[32];
    DWORD bytes;
    int valid = buffer != NULL;
    while (valid) {
        valid = ReadFile(file, buffer, 65536, &bytes, NULL) != 0;
        if (!valid || !bytes) {
            break;
        }
        sha256_update(&hash, buffer, bytes);
    }
    CloseHandle(file);
    if (buffer) {
        HeapFree(GetProcessHeap(), 0, buffer);
    }
    if (!valid) {
        return;
    }
    sha256_finalize(&hash, digest);
    static const char hex[] = "0123456789abcdef";
    for (unsigned i = 0; i < 32; ++i) {
        vanilla_hash[i * 2] = hex[digest[i] >> 4];
        vanilla_hash[i * 2 + 1] = hex[digest[i] & 15];
    }
    vanilla_hash[64] = 0;
    report(NULL, "vanilla database SHA-256:");
    report(NULL, vanilla_hash);
}

static void merge_database_impl(void **connection, void **workspace) {
    plugins_database_ready(NULL);
    addon_ids_reset();
    unsigned total = addons_count();
    int needed = 0;
    for (unsigned i = 0; i < total; ++i) {
        needed |= addons[i].valid && addons[i].database.root;
    }
    int want_engines = !fm5_mode && !fh2ff_mode && engine_swaps_enabled(),
        want_transmissions = !fm5_mode && !fh2ff_mode && transmission_swaps_enabled();
    if ((!needed && !want_engines && !want_transmissions) || !*connection) {
        if ((fm5_mode == 1 || fh2ff_mode) && *connection) plugins_database_ready(*connection);
        return;
    }
    const AddonSqlite *api = addon_database_api();
    void *copy = NULL;
    if (needed) {
        if (fm5_mode == 1 || fh2ff_mode) log_append(EO_LOG_SECTION("MOD DATABASE"));
        uint64_t hash_begin = boot_diag_now();
        hash_vanilla();
        boot_diag_end("database.vanilla_file_SHA256", NULL, hash_begin);
    }
    unsigned applied = 0;
    // Engine and transmission swaps can run with no packages installed.
    size_t slots = total ? total : 1;
    *workspace = HeapAlloc(GetProcessHeap(), 0, slots * (sizeof(JsonValue *) + sizeof(const char *)));
    if (!*workspace) {
        report(NULL, "cannot allocate database workspace; database addons disabled");
        return;
    }
    JsonValue **documents = *workspace;
    const char **labels = (const char **)(documents + slots);
    // Fixed-width masks are part of the serialized cache header.
    static const unsigned char empty_flags[MAX_ADDONS];
    unsigned char excluded[MAX_ADDONS], active[MAX_ADDONS];
    memory_copy(excluded, empty_flags, sizeof(excluded));
    memory_copy(active, empty_flags, sizeof(active));
    unsigned char cache_key[32];
    uint64_t key_begin = boot_diag_now();
    int cached = 0,
        cache_ready = cache_enabled &&
                      addons_cache_folder(cache_directory, fm5_mode == 2 ? L"fm6-db"
                                                           : fm5_mode    ? L"fm5-db"
                                                           : fh2ff_mode  ? L"fh2ff-db"
                                                                         : L"fh2-db") &&
                      addon_cache_key(*connection, addons_is_fm6() ? vanilla_hash : NULL, cache_directory,
                                      want_engines | want_transmissions << 1, cache_key);
    boot_diag_end("cache.key_total", cache_enabled ? "enabled" : "disabled", key_begin);
    for (unsigned i = 0; i < total; ++i) {
        documents[i] = addons[i].database.root;
        labels[i] = addons[i].id;
        excluded[i] = !addons[i].valid;
    }
    if (cache_ready) {
        uint64_t load_begin = boot_diag_now();
        copy = addon_cache_load(cache_directory, cache_key, total, active, excluded);
        boot_diag_end("cache.load_total", copy ? "hit" : "miss_or_invalid", load_begin);
        if (copy) {
            // The cache restores the resolved asset-reference mappings as well
            // as the merged database. No conflict planning or JSON rewrite here.
            cached = 1;
            for (unsigned i = 0; cached && i < total; ++i)
                if (active[i] && (!addons[i].valid || excluded[i] || addon_ids_blocked(i))) cached = 0;
            if (!cached) {
                api->close(copy);
                copy = NULL;
                addon_ids_reset();
            } else {
                for (unsigned i = 0; i < total; ++i) {
                    InterlockedExchange(&addons[i].active, active[i]);
                    if (active[i] && addons[i].database.root) ++applied;
                }
                report(NULL,
                       "merged database cache hit");
            }
        }
        if (!cached) report(NULL, "database cache missing/changed; rebuilding");
    }
    if (!cached) addon_database_batch(1);
    if (!copy) copy = addon_database_clone(*connection);
    if (!copy) {
        report(NULL, "cannot create in-memory database; database addons disabled");
        return;
    }
    if (!cached)
        for (unsigned i = 0; i < total; ++i)
            excluded[i] = !addons[i].valid;
    // A valid combined stack pays one baseline scan and one final scan. Explicit
    // FK opt-outs retain their original per-mod policy/attribution behavior.
    // Merge entry points already serialize this shared database/ID state.
    static AddonForeignBaseline foreign_baseline;
    int defer_foreign = !cached && needed;
    for (unsigned i = 0; defer_foreign && i < total; ++i)
        if (!excluded[i] && documents[i]) {
            const JsonValue *policy = addon_json_get(documents[i], "policy");
            if (addon_json_is(addon_json_get(policy, "foreign_keys"), "allow")) defer_foreign = 0;
        }
    if (defer_foreign) defer_foreign = addon_database_foreign_snapshot(*connection, &foreign_baseline);
    if (defer_foreign) report(NULL, "foreign-key validation deferred to completed mod stack");
    // A failed higher-priority transaction must not retain ID reservations.
    // Rebuild from the untouched source until the set of successful mods is stable.
    int stable = cached;
    for (unsigned pass = 0; pass <= total + 1 && !stable; ++pass) {
        for (unsigned i = 0; i < total; ++i) {
            InterlockedExchange(&addons[i].active, 0);
        }
        if (!addon_ids_plan(*connection, documents, labels, excluded, total)) {
            report(NULL, "ID planning failed; original database retained and database mod media disabled");
            api->close(copy);
            addon_ids_reset();
            return;
        }
        stable = 1;
        applied = 0;
        for (unsigned i = 0; i < total; ++i) {
            Addon *addon = &addons[i];
            InterlockedExchange(&addon->active, 0);
            if (!addon->valid || excluded[i] || addon_ids_blocked(i)) {
                if (addon_ids_blocked(i)) {
                    report(addon, "ID conflict or invalid ID policy; mod skipped (use "
                                  "policy.id_conflicts: nearest to opt in)");
                }
                continue;
            }
            if (!dependencies_ready(addon, 1)) {
                report(addon, "dependency did not load; addon skipped");
                continue;
            }
            if (addon->database.root) {
                char error[256];
                if (!addon_database_apply_queued(copy, addon->database.root,
                                                 vanilla_hash[0] ? vanilla_hash : NULL, addon->id, error,
                                                 defer_foreign)) {
                    report(addon, error);
                    report(addon, "transaction rolled back; media disabled");
                    excluded[i] = 1;
                    stable = 0;
                    continue;
                }
                ++applied;
                report(addon, "database transaction committed in memory");
            }
            InterlockedExchange(&addon->active, 1);
        }
        if (stable) {
            for (unsigned i = 0; i < total; ++i) {
                if (!excluded[i] && addons[i].valid && !addons[i].active) {
                    excluded[i] = 1;
                    stable = 0;
                }
            }
        }
        if (stable && defer_foreign && !addon_database_foreign_unchanged(copy, &foreign_baseline)) {
            report(NULL, "combined foreign-key check found new violations; retrying with per-mod validation");
            defer_foreign = 0;
            stable = 0;
            pass = 0; // Give the attribution retry its own bounded rebuild budget.
            // Retry every originally eligible package: a speculative earlier
            // transaction may have affected a later package's guarded operation.
            for (unsigned i = 0; i < total; ++i)
                excluded[i] = !addons[i].valid;
        }
        if (!stable) {
            report(NULL, "skipped/failed mods released ID reservations; rebuilding merge from "
                         "original database");
            api->close(copy);
            copy = addon_database_clone(*connection);
            if (!copy) {
                addon_ids_reset();
                for (unsigned i = 0; i < total; ++i) {
                    InterlockedExchange(&addons[i].active, 0);
                }
                return;
            }
        }
    }
    uint64_t expand_begin = boot_diag_now();
    int engines = cached ? want_engines : (fm5_mode || fh2ff_mode) ? 0 : engine_swaps_expand(copy);
    boot_diag_end("database.experimental_engine_swaps", NULL, expand_begin);
    expand_begin = boot_diag_now();
    int transmissions = cached                     ? want_transmissions
                        : (fm5_mode || fh2ff_mode) ? 0
                                                   : transmission_swaps_expand(copy);
    boot_diag_end("database.experimental_transmission_swaps", NULL, expand_begin);
    if (!cached && !addon_database_check(copy)) {
        report(NULL, "merged database integrity check failed; original retained and mod media disabled");
        api->close(copy);
        addon_ids_reset();
        for (unsigned i = 0; i < total; ++i)
            InterlockedExchange(&addons[i].active, 0);
        return;
    }
    if ((applied || engines || transmissions) && !api->close(*connection)) {
        *connection = copy;
        for (unsigned i = 0; i < total; ++i) {
            if (addons[i].active) {
                addon_ids_committed(i);
            }
        }
        if (cache_ready && !cached) {
            for (unsigned i = 0; i < total; ++i)
                active[i] = (unsigned char)(addons[i].active != 0);
            addon_cache_store(cache_directory, cache_key, copy, total, active, excluded);
        }
        report(NULL, "merged database ready");
    } else {
        api->close(copy);
        if (applied || engines || transmissions) {
            for (unsigned i = 0; i < total; ++i) {
                InterlockedExchange(&addons[i].active, 0);
            }
            report(NULL, "original connection busy; database handoff refused and mod "
                         "media disabled");
        }
    }
    addon_xml_database_ready();
    InterlockedIncrement(&media_revision);
    if (*connection == copy && !addons_is_fm6()) plugins_database_ready(copy);
    if (applied && *connection == copy) {
        uint64_t ready_begin = boot_diag_now();
        if (!fm5_mode && !fh2ff_mode) addon_wheels_register_database(*connection);
        boot_diag_end("assets.register_addon_stock_wheels", NULL, ready_begin);
        ready_begin = boot_diag_now();
        addon_strings_refresh();
        boot_diag_end("strings.refresh_after_database", NULL, ready_begin);
    }
}

static void merge_database(void **connection) {
    uint64_t begin = boot_diag_now();
    void *workspace = NULL;
    merge_database_impl(connection, &workspace);
    addon_database_batch(0);
    if (workspace) HeapFree(GetProcessHeap(), 0, workspace);
    // Early failures also end the AudioGlobals preload exception.
    addon_xml_database_ready();
    boot_diag_end("database.merge_total", NULL, begin);
    boot_diag_summary("database handoff complete");
}

typedef struct {
    char data[16];
    size_t length, capacity;
} GameString;

typedef void **(*OpenDatabase)(void **, const GameString *, unsigned char, unsigned char, void *);

static void **open_database(void **output, const GameString *path, unsigned char a, unsigned char b,
                            void *extra) {
    if (!addons_configured() && !engine_swaps_enabled() && !transmission_swaps_enabled()) {
        return ((OpenDatabase)(image + 0x108e900))(output, path, a, b, extra);
    }
    addons_count();
    uint64_t wait_begin = boot_diag_now();
    AcquireSRWLockExclusive(&database_lock);
    boot_diag_end("database.lock_wait", NULL, wait_begin);
    captured_database = 0;
    InterlockedExchange(&database_thread, (LONG)GetCurrentThreadId());
    uint64_t begin = boot_diag_now();
    void **result = ((OpenDatabase)(image + 0x108e900))(output, path, a, b, extra);
    boot_diag_end("database.native_open_including_merge", NULL, begin);
    InterlockedExchange(&database_thread, 0);
    ReleaseSRWLockExclusive(&database_lock);
    return result;
}

void addons_merge_database(void **connection) {
    merge_database(connection);
}

static int open_sqlite(const char *filename, void **database) {
    int result = addon_database_api()->open(filename, database);
    if (!result && InterlockedCompareExchange(&database_thread, 0, 0) == (LONG)GetCurrentThreadId() &&
        !captured_database) {
        captured_database = 1;
        merge_database(database);
        if (!fm5_mode) driver_models_database(*database);
    }
    return result;
}

static unsigned char original[4][12], replacement[4][12];
static const unsigned char *accepted[4][2];
PatchDefinition addons_hook_patches[4];

void addons_prepare_hooks(unsigned char *base) {
    image = base;
    addon_database_bind(base);
    const unsigned slots[] = {0x108e9d4, 0x108d524, 0xf65322, 0x109312e};
    const unsigned targets[] = {0x108e900, 0x7d6c0};
    const char *names[] = {"addon_database_open_thunk", "addon_sqlite_open_thunk", "addon_database_open",
                           "addon_sqlite_open"};
    const uintptr_t callbacks[] = {(uintptr_t)open_database, (uintptr_t)open_sqlite};
    for (unsigned i = 0; i < 4; ++i) {
        unsigned size = i < 2 ? 12 : 5;
        if (i < 2) {
            for (unsigned j = 0; j < 12; ++j) {
                original[i][j] = 0xcc;
            }
            const unsigned char jump[] = {0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0};
            memory_copy(replacement[i], jump, 12);
            memory_copy(replacement[i] + 2, &callbacks[i], 8);
        } else {
            original[i][0] = replacement[i][0] = 0xe8;
            int32_t old = (int32_t)(targets[i - 2] - slots[i] - 5),
                    next = (int32_t)(slots[i - 2] - slots[i] - 5);
            memory_copy(original[i] + 1, &old, 4);
            memory_copy(replacement[i] + 1, &next, 4);
        }
        accepted[i][0] = original[i];
        accepted[i][1] = replacement[i];
        addons_hook_patches[i] = (PatchDefinition){
            slots[i],       0,           size, GROUP_ADDONS, names[i], original[i], replacement[i],
            replacement[i], accepted[i], 2};
    }
}

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) void Fh2TestAddonLocations(const wchar_t *executable, wchar_t *mods, wchar_t *content) {
    addons_configure(executable);
    lstrcpyW(mods, mods_directory);
    lstrcpyW(content, content_directory);
}

__declspec(dllexport) void Fh2TestAddonPaths(const wchar_t *mods, const wchar_t *content) {
    clear_plan();
    lstrcpyW(mods_directory, mods);
    lstrcpyW(content_directory, content);
    check_load_order();
}

__declspec(dllexport) void Fh2TestAddonCacheConfigure(const wchar_t *directory, int enabled) {
    addons_cache_configure(directory, enabled, 0);
}

__declspec(dllexport) int Fh2TestAddonLayout(const wchar_t *base, int fm5, wchar_t *mods) {
    clear_plan();
    fm5_mode = fm5;
    mods_directory[0] = 0;
    layout_configure(base);
    int result = addons_layout_prepare();
    addons_layout_log();
    lstrcpyW(mods, mods_directory);
    return result;
}
__declspec(dllexport) int Fh2TestAddonCacheFolder(wchar_t *out, const wchar_t *leaf) {
    return addons_cache_folder(out, leaf);
}

__declspec(dllexport) unsigned Fh2TestAddonCount(void) {
    return addons_count();
}

__declspec(dllexport) const wchar_t *Fh2TestAddonDirectory(unsigned i) {
    return addons_directory(i);
}

__declspec(dllexport) int Fh2TestAddonActive(unsigned i) {
    return addons_media_active(i);
}

__declspec(dllexport) void Fh2TestAddonMerge(void **connection) {
    merge_database(connection);
}
#endif
