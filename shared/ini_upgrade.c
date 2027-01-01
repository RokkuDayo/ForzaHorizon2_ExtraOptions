#include "shared/ini_upgrade.h"
#include "shared/ingame.h"
#include "shared/support.h"
#include <eo_ini_defaults.h>

enum { LIMIT = INGAME_LIMIT, MAX_ROWS = 1024 };
typedef struct {
    const char *start, *name, *end;
    unsigned length, section;
    const char *alias;
} Row;
typedef struct {
    Row rows[MAX_ROWS];
    unsigned count;
} File;
typedef struct {
    wchar_t tmp[PATH_CAPACITY];
    unsigned char found[MAX_ROWS];
    File old, defaults;
    char *input, *output;
    unsigned capacity, used;
    int changed;
} Merge;

static int match(const Row *r, const char *name, unsigned n) {
    if (r->length != n) return 0;
    const char *key = r->alias ? r->alias : r->name;
    for (unsigned i = 0; i < n; ++i) {
        char a = key[i], b = name[i];
        if (a >= 'A' && a <= 'Z') a += 32;
        if (b >= 'A' && b <= 'Z') b += 32;
        if (a != b) return 0;
    }
    return 1;
}
#define IS(r, s) match(r, s, sizeof(s) - 1)

static void rename_row(Row *r, const char *name) {
    r->alias = name;
    r->length = (unsigned)text_length(name);
}

// Keep the raw text, including user comments. Each row starts immediately
// after the previous entry and includes any comments above this entry.
static int scan(File *file, const char *text, unsigned game) {
    unsigned section = 0;
    const char *p = text, *start = p;
    if ((unsigned char)p[0] == 0xef && (unsigned char)p[1] == 0xbb && (unsigned char)p[2] == 0xbf) p += 3;
    while (*p) {
        const char *line = p;
        while (*p && *p != '\n')
            ++p;
        const char *end = p;
        if (*p) ++p;
        while (line < end && (*line == ' ' || *line == '\t' || *line == '\r'))
            ++line;
        if (line == end || *line == ';' || *line == '#') continue;
        // Garage copies are dynamic and must not consume the template row budget.
        if (*line != '[' && file->count) {
            Row *header = &file->rows[section];
            if ((game == INI_FH2 || game == INI_FM5) && IS(header, "In-game")) continue;
            if (IS(header, "Favorites") && end - line >= 9 &&
                match(&(Row){.name = line, .length = 9}, "Favorite.", 9)) continue;
        }
        if (file->count >= MAX_ROWS) return 0;
        int header = *line == '[';
        if (header) ++line;
        const char *q = line;
        while (q < end && *q != (header ? ']' : '='))
            ++q;
        if (q == end) return 0;
        while (q > line && (q[-1] == ' ' || q[-1] == '\t'))
            --q;
        while (line < q && (*line == ' ' || *line == '\t'))
            ++line;
        if (line == q || (!header && !file->count)) return 0;
        if (header) section = file->count;
        Row *r = &file->rows[file->count++];
        *r = (Row){start, line, p, (unsigned)(q - line), section, NULL};
        start = p;
        Row *h = &file->rows[section];
        if (game == INI_FM6) continue;
        if (game == INI_FH2FF) {
            if (header && IS(r, "Unlocks"))
                rename_row(r, "Compatibility");
            else if (IS(h, "Compatibility") && IS(r, "Privileges"))
                rename_row(r, "DisableParentalLocks");
            else if (header && IS(r, "SkipIntro"))
                rename_row(r, "Frontend");
            else if (IS(h, "Frontend") && IS(r, "On"))
                rename_row(r, "SkipIntro");
        }
        if (header && game == INI_FH2 && IS(r, "General")) rename_row(r, "Global");
        if (IS(h, "Bindings")) {
            if (IS(r, "JumpToManufacturerXbox")) rename_row(r, "JumpToFeatureXbox");
            if (IS(r, "JumpToManufacturerKeyboard")) rename_row(r, "JumpToFeatureKeyboard");
            if (IS(r, "RimJumpToManufacturerXbox")) rename_row(r, "RimJumpToFeatureXbox");
            if (IS(r, "RimJumpToManufacturerKeyboard")) rename_row(r, "RimJumpToFeatureKeyboard");
        }
        if (IS(h, "Files") && IS(r, "MediaOverrides")) rename_row(r, "EnableMediaOverrides");
        if (game == INI_FH3 && IS(h, "Frontend") && IS(r, "ManufacturerJump"))
            rename_row(r, "JumpToManufacturer");
    }
    return 1;
}

static int put(Merge *m, const char *a, const char *b) {
    size_t n = (size_t)(b - a);
    if (n > m->capacity - m->used) return 0;
    memory_copy(m->output + m->used, a, n);
    m->used += (unsigned)n;
    return 1;
}
static int add_default(Merge *m, const Row *r) {
    m->changed = 1;
    const char *newline = "\r\n";
    if (m->used && m->output[m->used - 1] != '\n' && !put(m, newline, newline + 2)) return 0;
    // Don't repeat the template file header when adding [Global].
    return put(m, r->section == 0 && r->name[-1] == '[' ? r->name - 1 : r->start, r->end);
}

static int merge(Merge *m, unsigned game) {
    File *old = &m->old, *defaults = &m->defaults;
    if (!scan(old, m->input, game)) return 0;
    // Index all existing keys first. Repeated sections must not acquire
    // defaults for keys the user has already supplied in a later block.
    unsigned char *found = m->found;
    for (unsigned i = 0; i < old->count; ++i) {
        Row *r = &old->rows[i], *h = &old->rows[r->section];
        for (unsigned j = 0; j < defaults->count; ++j) {
            Row *d = &defaults->rows[j], *dh = &defaults->rows[d->section];
            if ((i == r->section) == (j == d->section) && match(h, dh->name, dh->length) &&
                match(r, d->name, d->length))
                found[j] = 1;
        }
    }
    const char *cursor = m->input;
    unsigned inserted = 0;
    for (unsigned i = 0; i < old->count; ++i) {
        Row *r = &old->rows[i], *h = &old->rows[r->section];
        if (i == r->section) {
            // Insert absent sections before their next shipped neighbour.
            unsigned next = 0;
            while (next < defaults->count) {
                Row *d = &defaults->rows[next];
                if (next == d->section && match(h, d->name, d->length)) break;
                ++next;
            }
            if (next < defaults->count) {
                const char *header = r->name;
                while (header > r->start && *header != '[')
                    --header;
                // Keep the leading notes with their section. Dynamic garage
                // rows are skipped by scan and must stay in the preceding block.
                if (i && game != INI_FH3) {
                    Row *previous = &old->rows[old->rows[i - 1].section];
                    if (!IS(previous, "In-game") && !IS(previous, "Favorites")) header = r->start;
                }
                while (inserted < next) {
                    Row *d = &defaults->rows[inserted++];
                    if (found[d->section]) continue;
                    if (!put(m, cursor, header) || !add_default(m, d)) return 0;
                    cursor = header;
                }
            }
        }
        const char *note = NULL;
        if (game == INI_FH2FF && i != r->section) {
            if (IS(h, "PhotoSamples") && IS(r, "Keep"))
                note =
                    "; Keep the full picture while it is saved (the game can start over and save the quick preview).";
            if (IS(h, "Audio") && IS(r, "SilentAtZero"))
                note = "; A sound category at 0 in the Audio options is really silent.";
            if (IS(h, "Frontend") && (IS(r, "IntroKeep") || IS(r, "Keep")))
                note = "; How many of the intro's 3 entries are left, 0 to 8 (1 keeps the still screen).";
            if (IS(h, "PhotoMode") && IS(r, "DriverButton"))
                note = "; The ToggleDriver shortcut hides and shows the driver in Photo Mode.";
            if (IS(h, "Bindings") && (IS(r, "ToggleDriverXbox") || IS(r, "ToggleDriverKeyboard")))
                note = "; Show or hide the driver while in Photo Mode.";
        }
        if (note) {
            const char *line = r->name;
            while (line > r->start && line[-1] != '\n')
                --line;
            const char *end = line;
            while (end > r->start && (end[-1] == '\r' || end[-1] == '\n'))
                --end;
            const char *prev = end;
            while (prev > r->start && prev[-1] != '\n')
                --prev;
            if (IS(h, "PhotoMode") &&
                (size_t)(end - prev) == sizeof("; RB hides and shows the driver in Photo Mode.") - 1 &&
                memory_equal(prev, "; RB hides and shows the driver in Photo Mode.", end - prev))
                line = prev;
            if (IS(h, "PhotoSamples") &&
                (size_t)(end - prev) ==
                    sizeof(
                        "; Fixes the glitch where the photo mode sample accumulation resets when saving a photo.") -
                        1 &&
                memory_equal(
                    prev,
                    "; Fixes the glitch where the photo mode sample accumulation resets when saving a photo.",
                    end - prev))
                line = prev;
            if ((size_t)(end - prev) == text_length(note) && memory_equal(prev, note, end - prev))
                line = prev;
            if (!put(m, cursor, line)) return 0;
            cursor = r->end;
            m->changed = 1;
        }
        if (r->alias) {
            const char *after = r->name;
            while (after < r->end && *after != '=' && *after != ']' && *after != ' ' && *after != '\t')
                ++after;
            if (!put(m, cursor, r->name) || !put(m, r->alias, r->alias + r->length)) return 0;
            cursor = after;
            m->changed = 1;
        }
        if (i + 1 < old->count && old->rows[i + 1].section == r->section) continue;
        if (!put(m, cursor, r->end)) return 0;
        cursor = r->end;
        for (unsigned j = 0; j < defaults->count; ++j) {
            Row *d = &defaults->rows[j], *dh = &defaults->rows[d->section];
            if (!found[j] && j != d->section && match(h, dh->name, dh->length)) {
                if (!add_default(m, d)) return 0;
                found[j] = 1;
            }
        }
    }
    if (!put(m, cursor, cursor + text_length(cursor))) return 0;
    for (unsigned j = inserted; j < defaults->count; ++j)
        if (!found[j] && !add_default(m, &defaults->rows[j])) return 0;
    return 1;
}

static void update(Merge *m, const wchar_t *path, unsigned game, void (*log)(const char *)) {
    const char *templates[] = {FH2_ini, FM5_ini, FH3_ini, FM6_ini, FH2FF_ini};
    const char *src = templates[game];
    HANDLE file =
        CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    int exists = file != INVALID_HANDLE_VALUE;
    if (!exists && GetLastError() != ERROR_FILE_NOT_FOUND) return;
    DWORD read = 0;
    LARGE_INTEGER size = {0};
    if (exists && (!GetFileSizeEx(file, &size) ||
                   size.QuadPart > (game == INI_FH2 || game == INI_FM5 ? LIMIT : 65536))) {
        CloseHandle(file);
        return;
    }
    m->capacity = size.LowPart + 65536;
    if (m->capacity > LIMIT) m->capacity = LIMIT;
    m->input = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, size.LowPart + 4);
    m->output = HeapAlloc(GetProcessHeap(), 0, m->capacity);
    if (!m->input || !m->output) {
        if (exists) CloseHandle(file);
        return;
    }
    if (exists) {
        int ok = ReadFile(file, m->input, (DWORD)size.QuadPart, &read, NULL) && read == size.QuadPart;
        CloseHandle(file);
        if (!ok || text_length(m->input) != read) return;
    }
    if (!read) {
        if (!put(m, src, src + text_length(src))) return;
    } else {
        if (!scan(&m->defaults, src, game) || !merge(m, game)) return;
        if (game != INI_FH3) m->changed |= order_menu_rows(m->output, m->used);
        if (!m->changed) return;
    }
    wchar_t *tmp = m->tmp;
    unsigned n = 0;
    while (path[n])
        ++n;
    if (n + 5 > PATH_CAPACITY) return;
    memory_copy(tmp, path, n * sizeof(wchar_t));
    memory_copy(tmp + n, L".tmp", 5 * sizeof(wchar_t));
    file = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    int ok = WriteFile(file, m->output, m->used, &written, NULL) && written == m->used;
    CloseHandle(file);
    if (ok) ok = MoveFileExW(tmp, path, MOVEFILE_WRITE_THROUGH | (exists ? MOVEFILE_REPLACE_EXISTING : 0));
    if (!ok) DeleteFileW(tmp);
    if (log)
        log(ok ? "INI: updated with bundled defaults.\r\n" : "INI: update failed; original retained.\r\n");
}
void ini_upgrade(const wchar_t *path, unsigned game, void (*log)(const char *)) {
    Merge *m = VirtualAlloc(NULL, sizeof(Merge), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!m) return;
    update(m, path, game, log);
    if (m->input) HeapFree(GetProcessHeap(), 0, m->input);
    if (m->output) HeapFree(GetProcessHeap(), 0, m->output);
    VirtualFree(m, 0, MEM_RELEASE);
}

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) void test_ini_upgrade(const wchar_t *path, unsigned game) {
    ini_upgrade(path, game, NULL);
}
#endif
