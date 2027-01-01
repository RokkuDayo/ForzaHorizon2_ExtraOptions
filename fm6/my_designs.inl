// The tabbed Design Catalog overrides the load/save popup's list binding,
// update and lifetime callbacks. Its New Design insertion slot is a no-op.
static int my_catalog(void *page) {
    return *(void **)page == image + 0x1b84cb8;
}

static void *my_active;
static void **my_failed;
static unsigned my_failed_count, my_failed_capacity;
static int my_ordinal, my_waiting, my_dirty, my_abandon, my_bound_once;
static ULONGLONG my_started;

static void my_report(unsigned car, unsigned total, unsigned matching, int prefix, int force) {
    char message[160], *out = message;
    const char *labels[] = {"DESIGNS: car ID=", "; headers=", "; matching=", "; new slot="};
    unsigned values[] = {car, total, matching, (unsigned)prefix};
    for (unsigned i = 0; i < ARRAY_COUNT(values); i++) {
        const char *label = labels[i];
        while (*label)
            *out++ = *label++;
        char digits[10];
        unsigned n = 0, value = values[i];
        do {
            digits[n++] = (char)('0' + value % 10);
            value /= 10;
        } while (value);
        while (n)
            *out++ = digits[--n];
    }
    const char *end = force ? "; incomplete headers retained.\r\n" : ".\r\n";
    while (*end)
        *out++ = *end++;
    *out = 0;
    log_append(message);
}

static void my_reset(void) {
    if (my_failed) HeapFree(GetProcessHeap(), 0, my_failed);
    my_failed = NULL;
    my_failed_count = my_failed_capacity = 0;
    my_active = NULL;
    my_waiting = my_dirty = my_abandon = my_bound_once = 0;
}

static int my_header_failed(void *item) {
    for (unsigned i = 0; i < my_failed_count; i++)
        if (my_failed[i] == item) return 1;
    return 0;
}

static void my_header_complete(void *item) {
    ((void (*)(void *))(image + 0xb14ad0))(item);
    if (!my_active) return;
    my_dirty = 1;
    /* The native callback runs for failed headers too, but only successful
       reads set the item's IsLoaded byte. Remember failures so a damaged
       design cannot keep the catalogue waiting forever. */
    unsigned char loaded = 0;
    if (!memory_read((unsigned char *)item + 0xb4, &loaded, 1) || loaded || my_header_failed(item)) return;
    if (my_failed_count == my_failed_capacity) {
        unsigned capacity = my_failed_capacity ? my_failed_capacity * 2 : 16;
        void **next = HeapAlloc(GetProcessHeap(), 0, (size_t)capacity * sizeof(void *));
        if (!next) {
            my_abandon = 1;
            return;
        }
        if (my_failed) {
            memory_copy(next, my_failed, my_failed_count * sizeof(void *));
            HeapFree(GetProcessHeap(), 0, my_failed);
        }
        my_failed = next;
        my_failed_capacity = capacity;
    }
    my_failed[my_failed_count++] = item;
}

static int my_current_car(void) {
    void *car = NULL, *record = NULL, *vt = NULL, *get = NULL, *release = NULL;
    int ordinal = -1;
    ((void *(*)(void **))(image + 0x260ad8))(&car);
    if (car && memory_read_pointer(car, &vt) && vt &&
        memory_read_pointer((unsigned char *)vt + 0x110, &get) && get &&
        memory_read_pointer((unsigned char *)vt + 0x10, &release) && release) {
        record = ((void *(*)(void *))get)(car);
        // Follow the tuning-save model lookup at 0xc4caba, including release.
        void *record_vt = NULL, *get_ordinal = NULL, *value = NULL;
        if (record && memory_read_pointer(record, &record_vt) && record_vt &&
            memory_read_pointer((unsigned char *)record_vt + 0x218, &get_ordinal) && get_ordinal) {
            value = ((void *(*)(void *))get_ordinal)(record);
            if (value) memory_read(value, &ordinal, sizeof(ordinal));
        }
        ((void (*)(void *))release)(car);
    }
    return ordinal;
}

/* PopupLoadSaveLivery calls slot 0x650 after enumerating the local files,
   before attaching its collection to ItemList. Partition the owned item
   pointers at this boundary: thumbnails, SavedFile handles and metadata stay
   together, and no file/texture work is added to the UI's update loop. */
static int my_prioritize(void *page, int force, int ordinal) {
    unsigned char *list = NULL, *storage = NULL, *array = NULL;
    void **items = NULL;
    int count = 0, selected = -1;
    if (ordinal < 0 || !memory_read_pointer((unsigned char *)page + 0x440, (void **)&list) || !list ||
        !memory_read_pointer(list + 0x50, (void **)&storage) || !storage ||
        !memory_read(storage + 0x30, &count, sizeof(count)) || count < 2 || count > 65536 ||
        !memory_read_pointer(storage + 0x28, (void **)&array) || !array ||
        !memory_read_pointer(array + 0x28, (void **)&items) || !items)
        return 1;
    size_t bytes = (size_t)count * sizeof(void *);
    if (!memory_is_writable(items, bytes)) return 1;
    // PopupLoadSaveLivery::slot_658 (0xc07e40) prepends New Design
    // only when the save context is present.
    void *save = NULL;
    if (!memory_read((Byte *)page + 0x550, &save, sizeof(save))) return 1;
    int prefix = save != NULL && !my_catalog(page);
    if (!force)
        for (int i = prefix; i < count; i++) {
            unsigned char loaded = 0;
            if (!items[i]) continue;
            memory_read((unsigned char *)items[i] + 0xb4, &loaded, 1);
            if (!loaded && !my_header_failed(items[i])) return 0;
        }
    unsigned char *scratch = HeapAlloc(GetProcessHeap(), 0, bytes + (size_t)count);
    if (!scratch) return 1;
    void **ordered = (void **)scratch;
    unsigned char *matches = scratch + bytes;
    unsigned matching = 0;
    for (int i = prefix; i < count; i++) {
        void *metadata = NULL;
        int car = -1;
        unsigned char loaded = 0;
        if (items[i]) memory_read((unsigned char *)items[i] + 0xb4, &loaded, 1);
        if (loaded && memory_read_pointer((unsigned char *)items[i] + 0xe8, &metadata) && metadata)
            memory_read((unsigned char *)metadata + 0xa4, &car, sizeof(car));
        matches[i] = car == ordinal;
        matching += matches[i];
    }
    if (matching && matching < (unsigned)(count - prefix)) {
        if (my_bound_once) memory_read((unsigned char *)page + 0x600, &selected, sizeof(selected));
        if (prefix) ordered[0] = items[0];
        unsigned first = (unsigned)prefix, rest = prefix + matching;
        for (int i = prefix; i < count; i++) {
            unsigned position = matches[i] ? first++ : rest++;
            ordered[position] = items[i];
            if (i == selected) {
                int index = (int)position;
                if (memory_is_writable((unsigned char *)page + 0x600, sizeof(index)))
                    memory_copy((unsigned char *)page + 0x600, &index, sizeof(index));
            }
        }
        memory_copy(items, ordered, bytes);
        /* A fresh visit opens at the prioritized group, rather than scrolling
           down to a remembered alphabetical slot from the original order. */
        if (!my_bound_once && memory_is_writable((unsigned char *)page + 0x600, sizeof(int))) {
            int first = 0;
            memory_copy((unsigned char *)page + 0x600, &first, sizeof(first));
        }
    }
    my_report((unsigned)ordinal, (unsigned)(count - prefix), matching, prefix, force);
    HeapFree(GetProcessHeap(), 0, scratch);
    return 1;
}

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) int fm6_test_design_order(void *page, int force, int ordinal, int bound) {
    my_bound_once = bound;
    int result = my_prioritize(page, force, ordinal);
    my_bound_once = 0;
    return result;
}
#endif

static void my_finish(void *page, int force) {
    my_dirty = 0;
    if (!my_prioritize(page, force, my_ordinal)) return;
    my_waiting = 0;
    my_bound_once = 1;
    if (my_failed) HeapFree(GetProcessHeap(), 0, my_failed);
    my_failed = NULL;
    my_failed_count = my_failed_capacity = 0;
    ((void (*)(void *))(image + (my_catalog(page) ? 0xc2b00c : 0xc2aef8)))(page);
}
static void my_list_ready(void *page) {
    if (my_active != page) {
        my_reset();
        my_active = page;
    }
    log_append(my_catalog(page) ? "DESIGNS: tabbed catalog.\r\n" : "DESIGNS: load/save popup.\r\n");
    my_ordinal = my_current_car();
    if (my_ordinal < 0) log_append("DESIGNS: current car unavailable.\r\n");
    my_waiting = 1;
    my_started = GetTickCount64();
    my_finish(page, 0);
}
static void my_initialize(void *page) {
    my_reset();
    my_active = page;
    ((void (*)(void *))(image + (my_catalog(page) ? 0xc1cedc : 0xc1cdc0)))(page);
}
static void my_update(void *page) {
    ((void (*)(void *))(image + (my_catalog(page) ? 0xc28f54 : 0xc28d74)))(page);
    if (my_active == page && my_waiting) {
        int force = my_abandon || GetTickCount64() - my_started >= 5000;
        if (my_dirty || force) my_finish(page, force);
    }
}
static void *my_destroy(void *page, unsigned flags) {
    if (my_active == page) my_reset();
    return ((void *(*)(void *, unsigned))(image + (my_catalog(page) ? 0xc071f0 : 0xc071bc)))(page, flags);
}

static int setup_my_designs(void) {
    static const unsigned tables[] = {0x1b7eea8, 0x1b84cb8};
    static const unsigned slots[] = {0x650, 0x590, 0x4c8, 0};
    static const unsigned native[][4] = {{0xc2aef8, 0xc1cdc0, 0xc28d74, 0xc071bc},
                                         {0xc2b00c, 0xc1cedc, 0xc28f54, 0xc071f0}};
    void *callbacks[] = {my_list_ready, my_initialize, my_update, my_destroy};
    for (unsigned t = 0; t < ARRAY_COUNT(tables); t++) {
        for (unsigned i = 0; i < ARRAY_COUNT(slots); i++) {
            unsigned slot = tables[t] + slots[i];
            void *original = image + native[t][i];
            if (!matches(slot, &original, 8) || !stage(slot, callbacks + i, 8)) return 0;
        }
    }
    void *original = image + 0xb14ad0, *callback = my_header_complete;
    unsigned slot = 0x1b4c2a0 + 0x98;
    return matches(slot, &original, 8) && stage(slot, &callback, 8);
}
