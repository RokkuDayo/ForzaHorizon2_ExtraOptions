typedef struct {
    char storage[16];
    size_t length, capacity;
} RimString;

// F532 and F552 share their templates with other upgrade pages. Only the
// two WheelStyles classes get bindings and input handlers.
static unsigned wheel_kind(Byte *page) {
    void *table = *(void **)page;
    return table == image + 0x1b9b0b8 ? 1 : table == image + 0x1b659c8 ? 2 : 0;
}
static Byte *wheel_list(Byte *page) {
    return *(Byte **)(page + 0x3b8);
}
static void *wheel_selector(Byte *page) {
    return *(void **)(page + 0x3d8);
}
static int wheel_count(Byte *page) {
    Byte *list = wheel_list(page);
    if (!list || !wheel_selector(page) || !*(void **)(list + 0xa0)) return 0;
    void *values = list + 0x30;
    int n = ((int (*)(void *))(*(void ***)values)[9])(values);
    return n > 0 && n <= 32768 ? n : 0;
}
static const RimString *wheel_field(Byte *page, int row, int logo) {
    void *rows = *(void **)(wheel_list(page) + 0xa0);
    const char *name = "ManufacturerName";
    RimString field = {"LogoPath", 8, 15};
    if (!logo) {
        field.length = field.capacity = 16;
        memory_copy(field.storage, &name, sizeof(name));
    }
    typedef const RimString *(*Read)(void *, int, const RimString *, int);
    return ((Read)(*(void ***)rows)[0x78 / 8])(rows, row, &field, 0);
}
static const char *wheel_chars(const RimString *s) {
    if (!s || !s->length || s->length > s->capacity || s->length >= 1024) return NULL;
    return s->capacity < 16 ? s->storage : *(const char *const *)s->storage;
}
// Keep row numbers and copied keys only. Database field buffers are borrowed.
typedef struct {
    int row;
    char key[256];
} WheelGroup;
static WheelGroup wheel_groups[512];
static int wheel_total, wheel_rows;
static int wheel_add(const char *name, size_t length, int row) {
    if (!length || length >= sizeof(wheel_groups[0].key)) return -1;
    int i = 0;
    for (; i < wheel_total; ++i) {
        const char *key = wheel_groups[i].key;
        size_t j = 0;
        while (j < length && key[j]) {
            unsigned a = (Byte)key[j], b = (Byte)name[j];
            if (a >= 'A' && a <= 'Z') a += 32;
            if (b >= 'A' && b <= 'Z') b += 32;
            if (a != b) break;
            ++j;
        }
        if (j == length && !key[j]) break;
    }
    if (i == wheel_total) {
        if ((unsigned)i >= ARRAY_COUNT(wheel_groups)) return -1;
        memory_copy(wheel_groups[i].key, name, length);
        wheel_groups[i].key[length] = 0;
        wheel_groups[i].row = row;
        ++wheel_total;
    }
    return i;
}
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) int fm6_wheel_first(const char *key, int row) {
    if (!row) wheel_total = 0;
    int i = wheel_add(key, text_length(key), row);
    return i < 0 ? -1 : wheel_groups[i].row;
}
#endif
static int wheel_index(Byte *page, int count, int *initial) {
    int selected = ((int (*)(void *))(image + 0xeb718))(wheel_selector(page));
    wheel_rows = count;
    wheel_total = 0;
    *initial = 0;
    for (int row = 0; row < count; ++row) {
        const RimString *s = wheel_field(page, row, 0);
        const char *name = wheel_chars(s);
        if (!name || s->length >= sizeof(wheel_groups[0].key)) continue;
        int i = wheel_add(name, s->length, row);
        if (i < 0) return 0;
        if (row == selected) *initial = i;
    }
    return wheel_total;
}
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport)
#else
static
#endif
int fm6_aftermarket_logo(const char *path) {
    static const char folder[] = "aftermarket_logos";
    if (!path) return 0;
    for (const char *p = path; *p; ++p) {
        if (p != path && p[-1] != '/' && p[-1] != '\\') continue;
        unsigned i = 0;
        while (folder[i]) {
            char c = p[i];
            if (c >= 'A' && c <= 'Z') c += 32;
            if (c != folder[i]) break;
            ++i;
        }
        if (!folder[i] && (p[i] == '/' || p[i] == '\\')) return 1;
    }
    return 0;
}
static void **wheel_tile(void **out, Byte *page, unsigned id, int index, int visible) {
    const RimString *field = NULL;
    if (visible && index < wheel_total) field = wheel_field(page, wheel_groups[index].row, id >= MAKE_CAR);
    const char *text = wheel_chars(field);
    if (id >= MAKE_LOGO) {
        Byte show = id >= MAKE_BLACK ? fm6_aftermarket_logo(text) : text != NULL;
        return ((void **(*)(void **, Byte *))(image + 0x34b164))(out, &show);
    }
    *out = NULL;
    if (!text) return out;
    void *display = NULL;
    if (id < MAKE_CAR && text[0] == '_' && text[1] == '&')
        ((void **(*)(void **, const RimString *))(image + 0x186160))(&display, field);
    else
        ((void **(*)(void **, const char *))(image + 0x5687f8))(&display, text);
    if (display) {
        ((void **(*)(void **, void **))(image + 0x142bc0))(out, &display);
        ((void (*)(void **))(image + 0xeee94))(&display);
    }
    return out;
}
static void wheel_select(Byte *page, int index) {
    void *selector = wheel_selector(page);
    int row = wheel_groups[index].row;
    // Same SelectedIndex + reveal pair used by native upgrade initialization.
    ((void (*)(void *, int))(image + 0x3721e0))(selector, row);
    ((void (*)(void *, int))(image + 0x369f80))(selector, row);
}
