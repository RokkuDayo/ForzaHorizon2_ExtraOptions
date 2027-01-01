/* Shared offline design selection. The worker owns only filesystem data.
   Each title provides load_design and runs native resource calls on its game thread. */
enum { MAX_POOL = 16, MAX_ROSTER = 32 };
typedef struct {
    union {
        wchar_t small[8];
        const wchar_t *data;
    };
    size_t length, capacity;
} WideString;
typedef struct {
    CRITICAL_SECTION lock;
    void *owner;
    WideString name;
} Livery;
_Static_assert(sizeof(Livery) == 0x50, "Native livery layout");

typedef struct {
    uint64_t driver;
    void *car;
    unsigned ordinal;
} Candidate;
typedef struct {
    wchar_t name[MAX_PATH];
    unsigned ordinal;
} DesignSlot;
typedef struct {
    volatile LONG references, cancelled, done;
    DesignSlot *slots;
    size_t count;
    wchar_t pattern[PATH_CAPACITY], path[PATH_CAPACITY], revisions[PATH_CAPACITY],
        revision_pattern[PATH_CAPACITY];
} LineupScan;
typedef struct {
    wchar_t slot[MAX_PATH];
    Livery livery;
    unsigned ordinal;
    int render_requested;
} Resident;
typedef struct {
    uint64_t driver;
    void *car;
    Resident *design;
    void *presentation;
    unsigned attempts;
} Assignment;

static wchar_t library[PATH_CAPACITY];
static void (*report)(const char *);
static unsigned limit, resident_count, assignment_count, applied_count;
static Resident residents[MAX_POOL];
static Assignment assignments[MAX_POOL];
static LineupScan *library_scan;
static void *seen_simulation;
static unsigned seen_cars;
static Candidate seen_candidates[MAX_ROSTER];
static unsigned seen_candidate_count;
static ULONGLONG until, next_update, next_check, next_lineup_check, lineup_deadline;

static void *pointer(const void *object, size_t offset) {
    void *result = NULL;
    if (object) memory_read_pointer((const unsigned char *)object + offset, &result);
    return result;
}

static void *method(void *object, size_t offset) {
    return pointer(pointer(object, 0), offset);
}

static void release_scan(LineupScan *scan) {
    if (InterlockedDecrement(&scan->references) != 0) return;
    if (scan->slots) HeapFree(GetProcessHeap(), 0, scan->slots);
    HeapFree(GetProcessHeap(), 0, scan);
}

static WideString borrow_wide(const wchar_t *text) {
    WideString string = {0};
    string.length = (size_t)lstrlenW(text);
    string.capacity = string.length < 8 ? 7 : string.length;
    if (string.length < 8)
        memory_copy(string.small, text, (string.length + 1) * sizeof(wchar_t));
    else
        string.data = text;
    return string;
}

static void retire_library_scan(void) {
    if (!library_scan) return;
    InterlockedExchange(&library_scan->cancelled, 1);
    release_scan(library_scan);
    library_scan = NULL;
}

static unsigned field(const void *object, size_t offset) {
    unsigned value = 0;
    if (object) memory_read((const unsigned char *)object + offset, &value, sizeof(value));
    return value;
}

static Resident *resident_design(const wchar_t *name) {
    for (unsigned i = 0; i < resident_count; ++i)
        if (CompareStringOrdinal(name, -1, residents[i].slot, -1, TRUE) == CSTR_EQUAL) return &residents[i];
    return NULL;
}

static unsigned read_ordinal(LineupScan *scan, const wchar_t *slot, int *empty) {
    wchar_t *path = scan->path, *revisions = scan->revisions, *pattern = scan->revision_pattern;
    if (!path_join(path, library, slot) || !path_join(revisions, path, L"revisions") ||
        !path_join(pattern, revisions, L"*"))
        return 0;

    wchar_t latest[17] = {0};
    WIN32_FIND_DATAW data;
    HANDLE find = FindFirstFileW(pattern, &data);
    if (find == INVALID_HANDLE_VALUE) return 0;
    do {
        if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || lstrlenW(data.cFileName) != 16 ||
            CompareStringOrdinal(data.cFileName, -1, latest, -1, TRUE) != CSTR_GREATER_THAN ||
            !path_join(path, revisions, data.cFileName) || !path_join(pattern, path, L"commit"))
            continue;
        DWORD attrs = GetFileAttributesW(pattern);
        if (attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY))
            lstrcpyW(latest, data.cFileName);
    } while (FindNextFileW(find, &data));
    FindClose(find);
    if (!latest[0] || !path_join(path, revisions, latest)) return 0;

    // C_livery starts with compressed and decoded byte counts. A paint-only
    // design contains just the title's fixed record, even for shared paints.
    int known = 0;
    if (path_join(pattern, path, L"data\\C_livery")) {
        HANDLE blob =
            CreateFileW(pattern, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (blob != INVALID_HANDLE_VALUE) {
            unsigned sizes[2];
            LARGE_INTEGER length;
            DWORD bytes;
            if (ReadFile(blob, sizes, sizeof(sizes), &bytes, NULL) && bytes == sizeof(sizes) &&
                GetFileSizeEx(blob, &length) && length.QuadPart == (LONGLONG)sizes[0] + 8 && sizes[0]) {
                known = 1;
                *empty = sizes[1] == PAINT_ONLY_BYTES;
            }
            CloseHandle(blob);
        }
    }
    if (*empty || !path_join(pattern, path, L"data\\header")) return 0;
    unsigned ordinal = 0;
    HANDLE file = CreateFileW(pattern, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file != INVALID_HANDLE_VALUE) {
        LARGE_INTEGER size, tail = {.QuadPart = -20};
        unsigned info[3];
        DWORD read;
        if (!GetFileSizeEx(file, &size) || size.QuadPart < 32 ||
            !SetFilePointerEx(file, tail, NULL, FILE_END) ||
            !ReadFile(file, info, sizeof(info), &read, NULL) || read != sizeof(info)) {
            ordinal = 0;
        } else {
            ordinal = info[2];
            if (!known) *empty = info[0] == 0xffffffffu && info[1] == 0;
        }
        CloseHandle(file);
    }
    return ordinal;
}

// The worker only reads save headers. Native save and render calls remain on
// the game thread, and no native objects are retained by the worker.
// Fall back to the filename if a slot has no readable header.
static unsigned slot_model(const wchar_t *name) {
    unsigned n = 0;
    const wchar_t *p = name + 7;
    while (*p >= L'0' && *p <= L'9' && p - name < 13)
        n = n * 10 + (*p++ - L'0');
    if (p - name < 11 || *p++ != L'_') return 0;
    for (int i = 0; i < 14; ++i)
        if (p[i] < L'0' || p[i] > L'9') return 0;
    return p[14] ? 0 : n;
}

static DWORD WINAPI scan_library(void *context) {
    LineupScan *scan = context;
    size_t capacity = 0;
    WIN32_FIND_DATAW data;
    HANDLE find = FindFirstFileW(scan->pattern, &data);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            if (InterlockedCompareExchange(&scan->cancelled, 0, 0)) break;
            if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
                (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
                continue;
            unsigned ordinal = slot_model(data.cFileName);
            int empty = 0;
            unsigned decoded = read_ordinal(scan, data.cFileName, &empty);
            if (empty) continue;
            if (decoded) ordinal = decoded;
            if (!ordinal) continue;
            if (scan->count == capacity) {
                if (capacity > SIZE_MAX / sizeof(DesignSlot) / 2) break;
                size_t next = capacity ? capacity * 2 : 32;
                HANDLE heap = GetProcessHeap();
                DesignSlot *slots = scan->slots ? HeapReAlloc(heap, 0, scan->slots, next * sizeof(*slots))
                                                : HeapAlloc(heap, 0, next * sizeof(*slots));
                if (!slots) break;
                scan->slots = slots;
                capacity = next;
            }
            DesignSlot *slot = &scan->slots[scan->count++];
            slot->ordinal = ordinal;
            lstrcpyW(slot->name, data.cFileName);
        } while (FindNextFileW(find, &data));
        FindClose(find);
    }
    InterlockedExchange(&scan->done, 1);
    release_scan(scan);
    return 0;
}

static int library_ready(void) {
    if (library_scan) return InterlockedCompareExchange(&library_scan->done, 0, 0) != 0;
    LineupScan *scan = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*scan));
    if (!scan) return 0;
    if (!path_join(scan->pattern, library, L"Livery_*")) {
        HeapFree(GetProcessHeap(), 0, scan);
        return 0;
    }
    scan->references = 2;
    HANDLE worker = CreateThread(NULL, 0, scan_library, scan, 0, NULL);
    if (!worker) {
        HeapFree(GetProcessHeap(), 0, scan);
        return 0;
    }
    CloseHandle(worker);
    library_scan = scan;
    return 0;
}

static unsigned random_next(unsigned *state) {
    *state ^= *state << 13;
    *state ^= *state >> 17;
    *state ^= *state << 5;
    return *state;
}

static unsigned car_array(void *simulation, size_t offset, void ***cars) {
    uintptr_t begin = (uintptr_t)pointer(simulation, offset);
    uintptr_t end = (uintptr_t)pointer(simulation, offset + sizeof(void *));
    if (!begin || end <= begin || (end - begin) % sizeof(void *) || end - begin > MAX_ROSTER * sizeof(void *))
        return 0;
    *cars = (void **)begin;
    return (unsigned)((end - begin) / sizeof(void *));
}

static Resident *load_design(void *profile, const wchar_t *name, unsigned ordinal);

static void prepare_lineup(void *profile, const Candidate *candidates, unsigned eligible) {
    // Group unassigned cars by model. Each group samples up to one unique
    // design per car in a single pass over the library.
    unsigned group[MAX_ROSTER], order[MAX_ROSTER], size[MAX_ROSTER] = {0};
    unsigned models = 0, leaders[MAX_ROSTER], group_of[MAX_ROSTER], found[MAX_ROSTER] = {0}, pending = 0;
    for (unsigned i = 0; i < eligible; ++i) {
        const Candidate *candidate = &candidates[i];
        unsigned j;
        for (j = 0; j < assignment_count; ++j) {
            const Assignment *assignment = &assignments[j];
            if (candidate->car ? candidate->car == assignment->car : candidate->driver == assignment->driver)
                break;
        }
        if (j < assignment_count) continue;
        for (j = 0; j < models && leaders[j] != candidate->ordinal; ++j) {
        }
        if (j == models) leaders[models++] = candidate->ordinal;
        group_of[pending] = j;
        ++size[j];
        order[pending++] = i;
    }
    if (!pending) return;
    unsigned offset = 0;
    for (unsigned i = 0; i < models; ++i) {
        group[i] = offset;
        offset += size[i];
    }
    if (!library_scan->count) {
        if (report)
            report("LOCAL DESIGNS: " DESIGN_GAME " local design library is empty or unavailable.\r\n");
        return;
    }
    const DesignSlot *slots[MAX_ROSTER];
    unsigned random = (unsigned)GetTickCount64() | 1;
    for (size_t index = 0; index < library_scan->count; ++index) {
        const DesignSlot *design = &library_scan->slots[index];
        for (unsigned i = 0; i < models; ++i) {
            if (design->ordinal == leaders[i]) {
                if (!resident_design(design->name)) {
                    unsigned n = found[i]++;
                    unsigned slot = n < size[i] ? n : random_next(&random) % (n + 1);
                    if (slot < size[i]) slots[group[i] + slot] = design;
                }
                break;
            }
        }
    }

    // Sample without replacement so a fixed starting-grid position is not favored.
    unsigned used[MAX_ROSTER] = {0}, cars_order[MAX_ROSTER];
    unsigned matched = eligible - pending;
    unsigned previous = assignment_count;
    for (unsigned i = 0; i < pending; ++i) {
        cars_order[i] = i;
        unsigned ordinal = candidates[order[i]].ordinal;
        if (found[group_of[i]]) {
            ++matched;
            continue;
        }
        for (unsigned j = 0; j < resident_count; ++j) {
            if (residents[j].ordinal != ordinal) continue;
            ++matched;
            break;
        }
    }
    for (unsigned i = 0; i < pending && assignment_count < limit; ++i) {
        unsigned j = i + random_next(&random) % (pending - i);
        unsigned entry = cars_order[j], model = group_of[entry];
        const Candidate *candidate = &candidates[order[entry]];
        cars_order[j] = cars_order[i];
        Resident *design = NULL;
        while (!design && used[model] < size[model] && used[model] < found[model]) {
            const wchar_t *slot = slots[group[model] + used[model]++]->name;
            design = load_design(profile, slot, candidate->ordinal);
        }
        if (!design) {
            unsigned choices = 0;
            for (unsigned k = 0; k < resident_count; ++k)
                if (residents[k].ordinal == candidate->ordinal && random_next(&random) % ++choices == 0)
                    design = &residents[k];
        }
        if (design)
            assignments[assignment_count++] =
                (Assignment){.driver = candidate->driver, .car = candidate->car, .design = design};
    }
    if (report) {
        char line[] = EO_LOG_SECTION("Race loading") "LOCAL DESIGNS: " DESIGN_GAME
                                                     " lineup eligible=## matched=## queued=##.\r\n";
        const unsigned counts[] = {eligible, matched, assignment_count};
        unsigned i = 0;
        for (char *p = line; *p; ++p) {
            if (*p != '#') continue;
            unsigned value = counts[i++];
            *p++ = (char)('0' + value / 10);
            *p = (char)('0' + value % 10);
        }
        report(line);
    }
    if (assignment_count > previous) until = GetTickCount64() + 15000;
}

static int lineup_changed(const Candidate *candidates, unsigned count) {
    int changed = count != seen_candidate_count;
    for (unsigned i = 0; !changed && i < count; ++i) {
        const Candidate *old = &seen_candidates[i], *current = &candidates[i];
        changed =
            old->car != current->car || old->driver != current->driver || old->ordinal != current->ordinal;
    }
    if (changed) {
        memory_copy(seen_candidates, candidates, count * sizeof(*candidates));
        seen_candidate_count = count;
    }
    return changed;
}

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) int DESIGN_TEST_SCAN(const wchar_t *path, unsigned *models, unsigned capacity) {
    if (library_scan || lstrlenW(path) >= PATH_CAPACITY) return -1;
    lstrcpyW(library, path);
    library_ready();
    if (!library_scan) return -1;
    for (unsigned i = 0; i < 5000 && !library_ready(); ++i)
        Sleep(1);
    int n = -1;
    if (library_ready() && library_scan->count <= capacity) {
        n = (int)library_scan->count;
        for (int i = 0; i < n; ++i)
            models[i] = library_scan->slots[i].ordinal;
    }
    retire_library_scan();
    return n;
}
#endif
