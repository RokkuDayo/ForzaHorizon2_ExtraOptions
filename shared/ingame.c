#include "shared/ingame.h"
#include "shared/support.h"
#include "shared/logging.h"
#include <shellapi.h>
#include <shobjidl.h>

static SRWLOCK ini_lock = SRWLOCK_INIT;
static int append(IniOutput *o, const char *s, unsigned n) {
    if (n > INGAME_LIMIT - o->used) return 0;
    if (o->used + n > o->capacity) {
        unsigned size = o->capacity ? o->capacity : 8192;
        while (size < o->used + n)
            size *= 2;
        char *p =
            o->data ? HeapReAlloc(GetProcessHeap(), 0, o->data, size) : HeapAlloc(GetProcessHeap(), 0, size);
        if (!p) return 0;
        o->data = p;
        o->capacity = size;
    }
    if (n) memory_copy(o->data + o->used, s, n);
    o->used += n;
    return 1;
}
int ini_string(IniOutput *out, const char *s) {
    return append(out, s, (unsigned)text_length(s));
}
int ini_uint(IniOutput *out, unsigned v) {
    char buf[10];
    unsigned i = 10;
    do {
        buf[--i] = '0' + v % 10;
        v /= 10;
    } while (v);
    return append(out, buf + i, 10 - i);
}
int ini_number(const char **s, unsigned *value) {
    unsigned v = 0;
    const char *p = *s;
    while (*p >= '0' && *p <= '9') {
        unsigned digit = *p++ - '0';
        if (v > (UINT32_MAX - digit) / 10) return 0;
        v = v * 10 + digit;
    }
    if (p == *s) return 0;
    *s = p;
    *value = v;
    return 1;
}
static char *trim(char *s) {
    while (*s == ' ' || *s == '\t')
        ++s;
    char *end = s + text_length(s);
    while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r'))
        *--end = 0;
    return s;
}
static char *read_text(const wchar_t *path, DWORD *size) {
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (file == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER length;
    char *s = NULL;
    if (GetFileSizeEx(file, &length) && length.QuadPart <= INGAME_LIMIT) {
        s = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, length.LowPart + 4);
        if (s && (!ReadFile(file, s, length.LowPart, size, NULL) || *size != length.LowPart ||
                  text_length(s) != *size)) {
            HeapFree(GetProcessHeap(), 0, s);
            s = NULL;
        }
    }
    CloseHandle(file);
    return s;
}
static int same_file(const wchar_t *path, const char *data, unsigned length) {
    DWORD n = 0;
    char *check = read_text(path, &n);
    if (!check) return 0;
    int ok = n == length && memory_equal(check, data, n);
    HeapFree(GetProcessHeap(), 0, check);
    return ok;
}
static int commit(const wchar_t *path, const IniOutput *out, const char *old, unsigned size) {
    static wchar_t tmp[PATH_CAPACITY];
    unsigned n = lstrlenW(path);
    if (n + 9 > PATH_CAPACITY) return 0;
    memory_copy(tmp, path, n * sizeof(*path));
    memory_copy(tmp + n, L".new.tmp", 9 * sizeof(*path));
    HANDLE file = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    DWORD written = 0;
    int ok = WriteFile(file, out->data, out->used, &written, NULL) && written == out->used &&
             FlushFileBuffers(file);
    CloseHandle(file);
    if (!ok || !same_file(path, old, size) ||
        !MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp);
        return 0;
    }
    return same_file(path, out->data, out->used);
}

// Display order follows FH2. Save-data indices and game-specific key names stay independent.
static const char *const menu_order[] = {
    "DriftMode", "DriftChaseSensitivity", "DriftChaseSpeed", "DriftChaseRange",
    "DriftDriverSensitivity", "DriftDriverSpeed", "DriftDriverRange", "FOVChase",
    "FOVFarChase", "FOVDriver", "FOVHood", "FOVBumper",
    "RealtimeShadows", "ReservedMotionSlot", "PhotoSamplesPreset",
    "ReservedFilteringSlot", "MinimapOrientation", "AutodriveCinematic", "SkipChampionshipDialogue",
    "SpawnLocation", "CarChangePosition", "LiveryResolution", "LiveryMSAA",
    "LiverySampling", "ShowAllEvents", "CustomShowcases", "BenPhotoDialogue",
    "AshleyGarageDialogue", "WheelspinNotification", "CheckpointSound", "MasterVolume",
    "MusicVolume", "VoiceoverVolume", "CarVolume", "OtherCarsVolume",
    "TyresVolume", "CollisionVolume", "CockpitSoundsVolume", "TrackAmbienceVolume",
    "CrowdVolume", "GarageAmbienceVolume", "WorldObjectsVolume", "EnvironmentReverbVolume",
    "WindVolume", "RainVolume", "InterfaceSoundsVolume", "ForzavistaEffectsVolume",
    "OpenWorldDrivatars", "SkillPointNotification", "PowerUnits", "SpringUnits",
    "SkillCounterShake", "PlayerCharacter", "SpeedZoneVignette", "VignetteEffect",
    "SwitchHazardsPhoto", "SwitchRadioSignals", "RecommendedCars", "HeadToHeadDialogue",
    "AutodriveMode", "NitrousOn", "NitrousRefill", "LaunchControlEnabled",
    "HeadlightShadows", "CockpitMotionBlur", "MotionBlurShutter", "MotionBlurIntensity",
};

typedef struct {
    unsigned start, end, rank;
} MenuRow;

static int sort_menu(char *data, MenuRow *rows, unsigned count) {
    unsigned sorted[ARRAY_COUNT(menu_order)];
    int changed = 0;
    for (unsigned i = 0; i < count; ++i) {
        unsigned j = i;
        while (j && rows[sorted[j - 1]].rank > rows[i].rank) {
            sorted[j] = sorted[j - 1];
            --j;
            changed = 1;
        }
        sorted[j] = i;
    }
    if (!changed) return 0;
    unsigned first = rows[0].start, end = rows[count - 1].end;
    char *copy = HeapAlloc(GetProcessHeap(), 0, end - first);
    if (!copy) return 0;
    unsigned used = 0;
    for (unsigned i = 0; i < count; ++i) {
        MenuRow row = rows[sorted[i]];
        unsigned n = row.end - row.start;
        memory_copy(copy + used, data + row.start, n);
        used += n;
        // Leave unrecognized entries in their original slots.
        if (i + 1 < count) {
            n = rows[i + 1].start - rows[i].end;
            memory_copy(copy + used, data + rows[i].end, n);
            used += n;
        }
    }
    memory_copy(data + first, copy, used);
    HeapFree(GetProcessHeap(), 0, copy);
    return 1;
}

int order_menu_rows(char *data, unsigned size) {
    MenuRow rows[ARRAY_COUNT(menu_order)];
    unsigned count = 0, block = 0;
    int inside = 0, changed = 0;
    for (unsigned i = size >= 3 && memory_equal(data, "\xef\xbb\xbf", 3) ? 3 : 0; i < size;) {
        unsigned start = i;
        while (i < size && data[i] != '\n') ++i;
        if (i == size) break;
        ++i;
        while (start < i && (data[start] == ' ' || data[start] == '\t')) ++start;
        if (data[start] == '[') {
            changed |= sort_menu(data, rows, count);
            count = 0;
            inside = i - start >= 9 && memory_equal(data + start, "[In-game]", 9);
            block = i;
        } else if (inside && data[start] != ';' && data[start] != '#' &&
                   data[start] != '\r' && data[start] != '\n') {
            unsigned end = start;
            while (end < i && data[end] != '=') ++end;
            if (end < i && count < ARRAY_COUNT(rows)) {
                while (end > start && (data[end - 1] == ' ' || data[end - 1] == '\t')) --end;
                char saved = data[end];
                data[end] = 0;
                for (unsigned k = 0; k < ARRAY_COUNT(menu_order); ++k)
                    if (text_equal_ignore_case(data + start, menu_order[k])) {
                        rows[count++] = (MenuRow){block, i, k};
                        break;
                    }
                data[end] = saved;
            }
            block = i;
        }
    }
    return changed | sort_menu(data, rows, count);
}

// Menu emitters produce one key=value per line. Consume matching rows in
// place so comments, spacing and user-defined keys stay where they were.
static int replace_value(IniOutput *out, IniOutput *pending, const char *key,
                         const char *line, unsigned length, unsigned value_start) {
    size_t n = text_length(key);
    for (unsigned i = 0; i < pending->used;) {
        unsigned start = i;
        while (i < pending->used && pending->data[i] != '\n') ++i;
        unsigned end = i++;
        if (end > start && pending->data[end - 1] == '\r') --end;
        char *row = pending->data + start;
        if (!*row || end - start <= n || row[n] != '=') continue;
        row[n] = 0;
        int match = text_equal_ignore_case(row, key);
        row[n] = '=';
        if (!match) continue;
        *row = 0;
        unsigned suffix = value_start;
        while (suffix < length && line[suffix] != ';' && line[suffix] != '#' &&
               line[suffix] != '\r' && line[suffix] != '\n') ++suffix;
        while (value_start < suffix && (line[value_start] == ' ' || line[value_start] == '\t'))
            ++value_start;
        while (suffix > value_start && (line[suffix - 1] == ' ' || line[suffix - 1] == '\t'))
            --suffix;
        return append(out, line, value_start) && append(out, row + n + 1, end - start - n - 1) &&
               append(out, line + suffix, length - suffix);
    }
    // A retired key or cleared driver selection can still have a user note.
    for (unsigned i = value_start; i < length; ++i)
        if (line[i] == ';' || line[i] == '#') return append(out, line + i, length - i);
    return 1;
}

static int append_missing(IniOutput *out, const IniOutput *pending) {
    for (unsigned i = 0; i < pending->used;) {
        unsigned start = i;
        while (i < pending->used && pending->data[i] != '\n') ++i;
        if (i < pending->used) ++i;
        if (!pending->data[start]) continue;
        if (out->used && out->data[out->used - 1] != '\n' && !ini_string(out, "\r\n")) return 0;
        if (!append(out, pending->data + start, i - start)) return 0;
    }
    return 1;
}

// Re-read on edits so changes to unrelated options survive. The two writers
// share one lock and only replace their own keys, including on menu reset.
enum { GENERAL, MENU, FAVORITES };
static int section(const wchar_t *path, IniVisit visit, IniEmit emit, void *context, int group,
                   int *legacy_keys, int include_favorites) {
    AcquireSRWLockExclusive(&ini_lock);
    IniOutput parts[3] = {0}, pending = {0};
    IniOutput *main = parts;
    DWORD size = 0;
    char *raw = read_text(path, &size), *copy = NULL;
    int ok = 0, inside = 0, emitted = 0;
    if (!raw) goto done;
    if (emit && group == MENU && !emit(&pending, context)) goto done;
    copy = HeapAlloc(GetProcessHeap(), 0, size + 4);
    if (!copy) goto done;
    memory_copy(copy, raw, size + 4);
    char *p = copy;
    if (size >= 3 && memory_equal(p, "\xef\xbb\xbf", 3)) {
        if (emit && !append(main, p, 3)) goto done;
        p += 3;
    }
    while (*p) {
        char *line = p;
        while (*p && *p != '\n')
            ++p;
        if (*p) *p++ = 0;
        const char *original = raw + (line - copy);
        char *q = line;
        while (*q && *q != ';' && *q != '#')
            ++q;
        *q = 0;
        if (emit && *line == ';') {
            char *comment = trim(line);
            if (text_equal_ignore_case(
                    comment,
                    "; Graphics, camera and HUD options are configured in-game and saved to FH2_ExtraOptions.dat.") ||
                text_equal_ignore_case(
                    comment,
                    "; Graphics, camera and HUD options are configured in-game and saved to FM5_ExtraOptions.dat.") ||
                text_equal_ignore_case(
                    comment,
                    "; Menu settings and favorite cars are saved under [In-game] at the end of this file.")) {
                if (!ini_string(main,
                                "; Menu settings and favorite cars are saved in the last two sections.\r\n"))
                    goto done;
                continue;
            }
        }
        char *key = trim(line);
        if (*key == '[') {
            unsigned n = (unsigned)text_length(key);
            if (n < 2 || key[n - 1] != ']') goto done;
            key[n - 1] = 0;
            char *name = trim(key + 1);
            inside = text_equal_ignore_case(name, "In-game")     ? MENU
                     : text_equal_ignore_case(name, "Favorites") ? FAVORITES
                                                                 : GENERAL;
            if (inside) continue;
        } else if (*key && (inside == group || (group == FAVORITES && inside == MENU))) {
            char *eq = key;
            while (*eq && *eq != '=')
                ++eq;
            if (!*eq) goto done;
            *eq++ = 0;
            int result = visit(trim(key), emit ? NULL : trim(eq), context);
            if (result < 0) goto done;
            if (result) {
                if (inside != group && legacy_keys) *legacy_keys = 1;
                if (emit && group == MENU) {
                    if (!replace_value(parts + MENU, &pending, key, original, (unsigned)(p - line),
                                       (unsigned)(eq - line))) goto done;
                } else if (emit && !emitted) {
                    if (!emit(parts + group, context)) goto done;
                    emitted = 1;
                }
                continue;
            }
        }
        if (emit && !append(parts + inside, original, (unsigned)(p - line))) goto done;
    }
    if (!emit) {
        ok = 1;
        goto done;
    }
    for (int i = MENU; i <= FAVORITES; ++i) {
        if (i == FAVORITES && !include_favorites && !parts[i].used) continue;
        if (main->used && main->data[main->used - 1] != '\n' && !ini_string(main, "\r\n")) goto done;
        if (!ini_string(main, i == MENU ? "[In-game]\r\n" : "[Favorites]\r\n") ||
            !append(main, parts[i].data, parts[i].used))
            goto done;
        if (i == group && group == MENU) {
            if (!append_missing(main, &pending)) goto done;
        } else if (i == group && !emitted) {
            if (main->data[main->used - 1] != '\n' && !ini_string(main, "\r\n")) goto done;
            if (!emit(main, context)) goto done;
        }
    }
    order_menu_rows(main->data, main->used);
    ok = commit(path, main, raw, size);
done:
    if (pending.data) HeapFree(GetProcessHeap(), 0, pending.data);
    if (raw) HeapFree(GetProcessHeap(), 0, raw);
    if (copy) HeapFree(GetProcessHeap(), 0, copy);
    for (unsigned i = 0; i < ARRAY_COUNT(parts); ++i)
        if (parts[i].data) HeapFree(GetProcessHeap(), 0, parts[i].data);
    ReleaseSRWLockExclusive(&ini_lock);
    return ok;
}

int ingame_section(const wchar_t *path, IniVisit visit, IniEmit emit, void *context) {
    return section(path, visit, emit, context, MENU, NULL, 1);
}
int ingame_only(const wchar_t *path, IniVisit visit, IniEmit emit, void *context) {
    return section(path, visit, emit, context, MENU, NULL, 0);
}
int favorites_section(const wchar_t *path, IniVisit visit, IniEmit emit, void *context, int *legacy) {
    return section(path, visit, emit, context, FAVORITES, legacy, 1);
}

// Shell work runs on its own STA, outside the game's initialization thread.
// Only recycle the exact bytes that were imported. Never fall back to DeleteFile.
typedef struct {
    wchar_t path[PATH_CAPACITY];
    unsigned size;
    unsigned char bytes[];
} Import;
static int unchanged(Import *job) {
    DWORD attrs = GetFileAttributesW(job->path);
    if (attrs == INVALID_FILE_ATTRIBUTES || attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
        return 0;
    HANDLE h = CreateFileW(job->path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    LARGE_INTEGER size;
    int ok = GetFileSizeEx(h, &size) && size.QuadPart == job->size;
    for (unsigned i = 0; ok && i < job->size;) {
        unsigned char block[1024];
        DWORD n = job->size - i, got = 0;
        if (n > sizeof(block)) n = sizeof(block);
        ok = ReadFile(h, block, n, &got, NULL) && got == n && memory_equal(block, job->bytes + i, n);
        i += n;
    }
    CloseHandle(h);
    return ok;
}
static DWORD WINAPI recycle_worker(void *arg) {
    Import *job = arg;
    static const GUID cls = {0x3ad05575, 0x8857, 0x4850, {0x92, 0x77, 0x11, 0xb8, 0x5b, 0xdb, 0x8e, 0x09}};
    static const GUID iid = {0x947aab5f, 0x0a5c, 0x4c13, {0xb4, 0xd6, 0x4b, 0xf7, 0x83, 0x6f, 0xc9, 0xf8}};
    static const GUID itemid = {0x43826d1e, 0xe718, 0x42ee, {0xbc, 0x55, 0xa1, 0xe2, 0x61, 0xc3, 0x7b, 0xfe}};
    HMODULE ole = LoadLibraryExW(L"ole32.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    HMODULE shell = LoadLibraryExW(L"shell32.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    int ok = 0;
    if (ole && shell) {
        HRESULT(WINAPI * init)(void *, DWORD) = (void *)GetProcAddress(ole, "CoInitializeEx");
        void(WINAPI * end)(void) = (void *)GetProcAddress(ole, "CoUninitialize");
        HRESULT(WINAPI * create)(const GUID *, IUnknown *, DWORD, const GUID *, void **) =
            (void *)GetProcAddress(ole, "CoCreateInstance");
        HRESULT(WINAPI * parse)(LPCWSTR, IBindCtx *, const GUID *, void **) =
            (void *)GetProcAddress(shell, "SHCreateItemFromParsingName");
        if (init && end && create && parse && SUCCEEDED(init(NULL, COINIT_APARTMENTTHREADED))) {
            IFileOperation *op = NULL;
            IShellItem *item = NULL;
            BOOL aborted = TRUE;
            DWORD flags = FOFX_RECYCLEONDELETE | FOFX_EARLYFAILURE | FOF_NOCONFIRMATION | FOF_SILENT |
                          FOF_NOERRORUI | FOF_WANTNUKEWARNING;
            ok = SUCCEEDED(create(&cls, NULL, CLSCTX_INPROC_SERVER, &iid, (void **)&op)) &&
                 SUCCEEDED(parse(job->path, NULL, &itemid, (void **)&item)) &&
                 SUCCEEDED(op->lpVtbl->SetOperationFlags(op, flags)) &&
                 SUCCEEDED(op->lpVtbl->DeleteItem(op, item, NULL)) && unchanged(job) &&
                 SUCCEEDED(op->lpVtbl->PerformOperations(op)) &&
                 SUCCEEDED(op->lpVtbl->GetAnyOperationsAborted(op, &aborted)) && !aborted &&
                 GetFileAttributesW(job->path) == INVALID_FILE_ATTRIBUTES &&
                 GetLastError() == ERROR_FILE_NOT_FOUND;
            if (item) item->lpVtbl->Release(item);
            if (op) op->lpVtbl->Release(op);
            end();
        }
    }
    if (shell) FreeLibrary(shell);
    if (ole) FreeLibrary(ole);
    HeapFree(GetProcessHeap(), 0, job);
    log_append(ok ? "INI: imported DAT moved to Recycle Bin.\r\n"
                  : "INI: could not confirm DAT recycling.\r\n");
    return 0;
}
void recycle_import(const wchar_t *path, const void *header, unsigned header_size, const void *data,
                    unsigned bytes) {
    Import *job = HeapAlloc(GetProcessHeap(), 0, sizeof(*job) + header_size + bytes);
    if (job) {
        lstrcpyW(job->path, path);
        job->size = header_size + bytes;
        memory_copy(job->bytes, header, header_size);
        if (bytes) memory_copy(job->bytes + header_size, data, bytes);
        HANDLE worker = CreateThread(NULL, 0, recycle_worker, job, 0, NULL);
        if (worker) {
            CloseHandle(worker);
            return;
        }
        HeapFree(GetProcessHeap(), 0, job);
    }
    log_append("INI: could not queue DAT recycling. Original retained.\r\n");
}
