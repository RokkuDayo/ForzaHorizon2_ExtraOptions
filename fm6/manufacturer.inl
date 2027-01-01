// FM6 F111 uses an existing group list and a separate, filtered model list.
// Keep the cursor independent until the player accepts a group.
#include "shared/menu_binding.h"
enum { MAKE_ROWS = 4, MAKE_TILES = 24 };
enum {
    MAKE_OPEN,
    MAKE_ACTIVE,
    MAKE_HINT,
    CLASS_HINT,
    YEAR_HINT,
    MAKE_CURSOR,
    MAKE_TILE = MAKE_CURSOR + MAKE_TILES,
    MAKE_CAR = MAKE_TILE + MAKE_TILES,
    MAKE_LOGO = MAKE_CAR + MAKE_TILES,
    MAKE_BLACK = MAKE_LOGO + MAKE_TILES,
    WHEEL_STYLE = MAKE_BLACK + MAKE_TILES,
    MAKE_PROPERTIES
};
#include "fm6/rim_jump.inl"
static Property make_props[3][MAKE_PROPERTIES];
static Link make_links[3][MAKE_PROPERTIES];
static unsigned make_pad = 0x4000, make_key = VK_TAB;
static int make_ready[3];
static struct {
    Byte *page;
    void *groups;
    int cursor, total;
    unsigned sort;
    ULONGLONG close_at;
} picker;
// F113 SortBy_0..2 map to MakeId, ClassId and Year (decades).
static unsigned make_sort(Byte *page) {
    return wheel_kind(page) ? 0 : *(unsigned *)(page + 0x994);
}
static int make_supported(Byte *page) {
    return make_sort(page) <= 2;
}
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) int fm6_jump_supported(Byte *page) {
    return make_supported(page);
}
#endif
// CarSelectCarDivision clears ShowGroups just before common initialization.
// Its visual state dispatcher (B57C60) uses 30 for CareerGarage and 2F for Buy.
static unsigned career_mode(Byte *page) {
    return *(void **)page == image + 0x1b55030 ? *(unsigned *)(page + 0x200) : 0;
}
static int career_flat_list(Byte *page) {
    unsigned mode = career_mode(page);
    return mode == 0x30 || mode == 0x2f;
}
// Each career selector binds one continuous list. Index the displayed rows,
// including the positions occupied by commands, without changing ShowGroups.
typedef struct {
    int key, row;
} CareerJump;
static CareerJump career_jumps[4096];
static int career_rows, career_total;
static Byte **selector_rows(Byte *page, int *count) {
    Byte *list = *(Byte **)(page + 0x9a0);
    Byte *store = list ? *(Byte **)(list + 0x50) : NULL;
    Byte *array = store ? *(Byte **)(store + 0x28) : NULL;
    *count = store ? *(int *)(store + 0x30) : 0;
    return array && *count > 0 && *count <= 32768 ? *(Byte ***)(array + 0x28) : NULL;
}
static int car_group_key(Byte *car, unsigned sort) {
    static const char *fields[] = {"MakeId", "ClassId", "Year"};
    if (!car || sort > 2 || ((Byte (*)(void *))(*(void ***)car)[0x98 / 8])(car)) return -1;
    int key = ((int (*)(void *, const char *))(*(void ***)car)[7])(car, fields[sort]);
    return key < 0 ? -1 : sort == 2 ? key / 10 * 10 : key;
}
static int career_index(Byte *page) {
    Byte **items = selector_rows(page, &career_rows);
    career_total = 0;
    if (!items) return 0;
    unsigned sort = make_sort(page);
    for (int row = 0; row < career_rows; row++) {
        int key = car_group_key(items[row], sort);
        if (key < 0) continue;
        int i = career_total;
        while (i && career_jumps[i - 1].key != key)
            --i;
        if (i) continue;
        if (career_total == 4096) return 0;
        career_jumps[career_total++] = (CareerJump){key, row};
    }
    return career_total;
}
static Byte *career_target(Byte *page, int index) {
    int n;
    Byte **items = selector_rows(page, &n);
    if (!items || n != career_rows || index < 0 || index >= career_total) return NULL;
    CareerJump jump = career_jumps[index];
    Byte *car = items[jump.row];
    return car_group_key(car, make_sort(page)) == jump.key ? car : NULL;
}
static void **career_tile(void **out, Byte *page, unsigned id, int index, int visible) {
    Byte *car = visible ? career_target(page, index) : NULL;
    Byte logo = car && picker.sort == 0;
    if (id >= MAKE_LOGO) return ((void **(*)(void **, Byte *))(image + 0x34b164))(out, &logo);
    if (id >= MAKE_CAR) return ((void **(*)(void **, void *))(image + 0x178a60))(out, logo ? car : NULL);
    *out = NULL;
    if (car) {
        // B8456C reads only ShowGroups and Sort for these three label formats.
        // Give the native localized formatter its own context, never the live page.
        static const Byte context[3][0x998] = {
            {[0x3ba] = 1}, {[0x3ba] = 1, [0x994] = 1}, {[0x3ba] = 1, [0x994] = 2}};
        void *label = NULL;
        ((void **(*)(const Byte *, void **, int))(image + 0xb8456c))(context[picker.sort], &label,
                                                                     career_jumps[index].key);
        if (label) {
            ((void **(*)(void **, void **))(image + 0x142bc0))(out, &label);
            ((void (*)(void **))(image + 0xeee94))(&label);
        }
    }
    return out;
}
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) int fm6_career_jump(Byte *page, int i) {
    if (!career_flat_list(page)) return -1;
    if (i < 0) return career_index(page);
    return career_target(page, i) ? career_jumps[i].row : -1;
}
#endif
static void *make_source(Byte *page) {
    if (career_flat_list(page)) return *(void **)(page + 0x9a0);
    return wheel_kind(page) ? wheel_list(page) : *(void **)(page + 0x9a8);
}
static int make_count(Byte *page) {
    if (wheel_kind(page)) {
        int n = wheel_count(page);
        return picker.page == page ? (n == wheel_rows ? wheel_total : 0) : n;
    }
    if (career_flat_list(page)) {
        if (!make_supported(page) || !*(void **)(page + 0x988)) return 0;
        if (picker.page != page) return make_source(page) != NULL;
        int n;
        return selector_rows(page, &n) && n == career_rows ? career_total : 0;
    }
    if (!page[0x3ba] || !make_supported(page) || !*(void **)(page + 0x988) || !*(void **)(page + 0x998) ||
        !*(void **)(page + 0x9a0))
        return 0;
    Byte *groups = *(Byte **)(page + 0x9a8);
    if (!groups) return 0;
    void *list = groups + 0x30;
    int n = ((int (*)(void *))(*(void ***)list)[9])(list);
    return n > 1 && n <= 4096 ? n : 0;
}
static void **make_get(void **out, Property *property, Byte *page) {
    // F532 and F552 also render ordinary upgrades. Only the two concrete
    // WheelStyles pages may show a manufacturer, even when other rows have one.
    if (property == &make_props[1][WHEEL_STYLE] || property == &make_props[2][WHEEL_STYLE]) {
        Byte show = wheel_kind(page) != 0;
        return ((void **(*)(void **, Byte *))(image + 0x34b164))(out, &show);
    }
    unsigned id = (unsigned)(property - make_props[wheel_kind(page)]) + MAKE_OPEN;
    int open = picker.page == page;
    if (id >= MAKE_TILE) {
        void *item = NULL;
        int index = picker.cursor - picker.cursor % MAKE_TILES + (int)((id - MAKE_TILE) % MAKE_TILES);
        if (wheel_kind(page))
            return wheel_tile(out, page, id, index,
                              open && picker.groups == wheel_list(page) && wheel_count(page) == wheel_rows);
        if (career_flat_list(page))
            return career_tile(out, page, id, index,
                               open && picker.groups == make_source(page) && picker.sort == make_sort(page));
        if (open && (id < MAKE_CAR || picker.sort == 0) && index < picker.total &&
            picker.groups == *(void **)(page + 0x9a8)) {
            Byte *storage = *(Byte **)((Byte *)picker.groups + 0x50);
            Byte *array = storage ? *(Byte **)(storage + 0x28) : NULL;
            void **items = array ? *(void ***)(array + 0x28) : NULL;
            if (items && index < *(int *)(storage + 0x30)) item = items[index];
        }
        if (id >= MAKE_LOGO) {
            Byte logo = item && *(int *)((Byte *)item + 0x60) >= 0;
            return ((void **(*)(void **, Byte *))(image + 0x34b164))(out, &logo);
        }
        if (id >= MAKE_CAR && item) {
            // F111's native group filter (372447) matches the model and group
            // keys at +60. Use the full filtered list, not the active tab.
            int key = *(int *)((Byte *)item + 0x60);
            item = NULL;
            Byte *models = *(Byte **)(page + 0x998);
            Byte *store = models ? *(Byte **)(models + 0x50) : NULL;
            Byte *array = store ? *(Byte **)(store + 0x28) : NULL;
            Byte **cars = array ? *(Byte ***)(array + 0x28) : NULL;
            if (cars && key >= 0) {
                int count = *(int *)(store + 0x30);
                for (int i = 0; i < count; ++i) {
                    Byte *car = cars[i];
                    if (car && *(int *)(car + 0x60) == key &&
                        !((Byte (*)(void *))(*(void ***)car)[0x98 / 8])(car)) {
                        item = car;
                        break;
                    }
                }
            }
        }
        return ((void **(*)(void **, void *))(image + 0x178a60))(out, item);
    }
    // Match F111 ShowGroups (0xb888e8) and its BoolVisConverter.
    // Bind with the other footer controls, independently of the picker and
    // asynchronous car population. make_open still validates the live list.
    Byte value = id >= MAKE_CURSOR   ? (open && picker.cursor % MAKE_TILES == (int)(id - MAKE_CURSOR))
                 : id == MAKE_ACTIVE ? (open && !picker.close_at)
                 : id >= MAKE_HINT   ? (make_sort(page) == id - MAKE_HINT)
                                     : open;
    return ((void **(*)(void **, Byte *))(image + 0x34b164))(out, &value);
}
static int register_makes(unsigned kind) {
    if (make_ready[kind]) return 1;
    static const char *const labels[] = {
        "EoMakeOpen", "EoActive",  "EoMakeHint", "EoClassHint", "EoYearHint", "EoFocus00", "EoFocus01",
        "EoFocus02",  "EoFocus03", "EoFocus04",  "EoFocus05",   "EoFocus06",  "EoFocus07", "EoFocus08",
        "EoFocus09",  "EoFocus10", "EoFocus11",  "EoFocus12",   "EoFocus13",  "EoFocus14", "EoFocus15",
        "EoFocus16",  "EoFocus17", "EoFocus18",  "EoFocus19",   "EoFocus20",  "EoFocus21", "EoFocus22",
        "EoFocus23",  "EoMake00",  "EoMake01",   "EoMake02",    "EoMake03",   "EoMake04",  "EoMake05",
        "EoMake06",   "EoMake07",  "EoMake08",   "EoMake09",    "EoMake10",   "EoMake11",  "EoMake12",
        "EoMake13",   "EoMake14",  "EoMake15",   "EoMake16",    "EoMake17",   "EoMake18",  "EoMake19",
        "EoMake20",   "EoMake21",  "EoMake22",   "EoMake23",    "EoCar00",    "EoCar01",   "EoCar02",
        "EoCar03",    "EoCar04",   "EoCar05",    "EoCar06",     "EoCar07",    "EoCar08",   "EoCar09",
        "EoCar10",    "EoCar11",   "EoCar12",    "EoCar13",     "EoCar14",    "EoCar15",   "EoCar16",
        "EoCar17",    "EoCar18",   "EoCar19",    "EoCar20",     "EoCar21",    "EoCar22",   "EoCar23",
        "EoLogo00",   "EoLogo01",  "EoLogo02",   "EoLogo03",    "EoLogo04",   "EoLogo05",  "EoLogo06",
        "EoLogo07",   "EoLogo08",  "EoLogo09",   "EoLogo10",    "EoLogo11",   "EoLogo12",  "EoLogo13",
        "EoLogo14",   "EoLogo15",  "EoLogo16",   "EoLogo17",    "EoLogo18",   "EoLogo19",  "EoLogo20",
        "EoLogo21",   "EoLogo22",  "EoLogo23",   "EoBlack00",   "EoBlack01",  "EoBlack02", "EoBlack03",
        "EoBlack04",  "EoBlack05", "EoBlack06",  "EoBlack07",   "EoBlack08",  "EoBlack09", "EoBlack10",
        "EoBlack11",  "EoBlack12", "EoBlack13",  "EoBlack14",   "EoBlack15",  "EoBlack16", "EoBlack17",
        "EoBlack18",  "EoBlack19", "EoBlack20",  "EoBlack21",   "EoBlack22",  "EoBlack23", "EoWheelStyle"};
    _Static_assert(ARRAY_COUNT(labels) == MAKE_PROPERTIES, "manufacturer bindings");
    static const unsigned owners[] = {0x1d6a0d0, 0x1d75710, 0x1d74a40};
    Byte *owner = image + owners[kind];
    Link **list = (Link **)(owner + 0x40);
    if (!memory_is_writable(list, 8)) return 0;
    Link *head = *list;
    void *boolean = ((void *(*)(int))(image + 0x4140e4))(0);
    typedef void *(*Ctor)(Property *, void *, const char *, void *, void *, void *, void *);
    for (unsigned i = 0; i < (kind ? MAKE_PROPERTIES : MAKE_BLACK); ++i) {
        Property *p = make_props[kind] + i;
        void *type = i >= MAKE_LOGO   ? boolean
                     : i >= MAKE_CAR  ? image + 0x1d69160
                     : i >= MAKE_TILE ? image + 0x1d64900
                                      : boolean;
        if (kind && i >= MAKE_TILE && i < MAKE_LOGO) type = image + 0x1d90260;
        ((Ctor)(image + 0x2e19cc))(p, owner, labels[i], type, NULL, make_get, NULL);
        if (p->vtable != image + 0x1998728 || p->owner != owner || p->getter != make_get) return 0;
        make_links[kind][i] = (Link){p, head};
        head = make_links[kind] + i;
    }
    *list = head;
    make_ready[kind] = 1;
    return 1;
}
static void make_notify(Byte *page, int id) {
    ((void (*)(void *, Property *))(image + 0x2e200c))(page, &make_props[wheel_kind(page)][id - MAKE_OPEN]);
}
// FM6 routes View to UI_Nav_Sort, A to Accept and B to Back.
static void make_sound(Byte *page, unsigned action) {
    if (*(void **)(image + 0x1dfafb0)) ((void (*)(void *, unsigned))(image + 0x371ed0))(page, action);
}
static void make_close(Byte *page) {
    picker.close_at = 0;
    picker.page = NULL;
    picker.groups = NULL;
    if (page) {
        make_notify(page, MAKE_OPEN);
        make_notify(page, MAKE_CURSOR + picker.cursor % MAKE_TILES);
        for (int id = MAKE_TILE; id < (wheel_kind(page) ? WHEEL_STYLE : MAKE_BLACK); ++id)
            make_notify(page, id);
    }
}
// Keep the bindings alive through F113's exit animation.
static void make_fade(Byte *page, unsigned action) {
    make_sound(page, action);
    picker.close_at = GetTickCount64() + 233;
    make_notify(page, MAKE_ACTIVE);
}
static int make_show(Byte *page, int index, int n) {
    if (index < 0 || index >= n) return 0;
    int opening = !picker.page;
    int old = picker.cursor % MAKE_TILES;
    if (opening || index / MAKE_TILES != picker.cursor / MAKE_TILES) {
        Byte *groups = make_source(page);
        if (!wheel_kind(page) && !career_flat_list(page)) {
            Byte *storage = *(Byte **)(groups + 0x50);
            Byte *array = storage ? *(Byte **)(storage + 0x28) : NULL;
            void **items = array ? *(void ***)(array + 0x28) : NULL;
            if (!items || *(int *)(storage + 0x30) < n) return 0;
        }
        picker.page = page;
        picker.groups = groups;
        picker.total = n;
        picker.sort = make_sort(page);
        picker.cursor = index;
        if (opening) log_append("FM6: binding group tiles.\r\n");
        for (int id = MAKE_TILE; id < (wheel_kind(page) ? WHEEL_STYLE : MAKE_BLACK); ++id)
            make_notify(page, id);
        if (opening) {
            make_sound(page, 0xd);
            make_notify(page, MAKE_OPEN);
            make_notify(page, MAKE_ACTIVE);
        }
    }
    picker.cursor = index;
    if (old != index % MAKE_TILES) make_notify(page, MAKE_CURSOR + old);
    make_notify(page, MAKE_CURSOR + index % MAKE_TILES);
    if (opening) log_append("FM6: group picker opened.\r\n");
    return 1;
}
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport)
#else
static
#endif
int fm6_make_move(int i, int n, unsigned action) {
    int next = i;
    switch (action) {
    case 23:
        if (i >= MAKE_ROWS) next -= MAKE_ROWS;
        break;
    case 25:
        if (i / MAKE_ROWS < (n - 1) / MAKE_ROWS) next += MAKE_ROWS;
        break;
    case 24:
        if (i % MAKE_ROWS) --next;
        break;
    case 26:
        if (i % MAKE_ROWS < MAKE_ROWS - 1) ++next;
        break;
    case 19:
        next -= MAKE_TILES;
        break;
    case 20:
        next += MAKE_TILES;
        break;
    }
    return next < 0 ? 0 : next >= n ? n - 1 : next;
}
static const struct {
    unsigned table, tick;
} make_pages[] = {{0x1b9b0b8, 0xcb1db4}, {0x1b659c8, 0xcb1db4}, {0x19b3c78, 0xb98a58}, {0x1b697a0, 0xb98a58},
                  {0x1b74fe0, 0xb98a58}, {0x1b619c0, 0xb98a58}, {0x1b55030, 0xb5cca8}, {0x19b1c10, 0xb98a58},
                  {0x1b64c10, 0xb98a58}, {0x19b0490, 0xb98a9c}, {0x19b4c98, 0xb98a58}, {0x1b67fb8, 0xb98a58},
                  {0x1b5e478, 0xb98a74}};
// F113 binds X at C21188. The popup can detach before the controller
// releases X, so keep that press owned by Apply through the next neutral tick.
static int make_wait_release;
static Byte make_apply_filters(void *callback, uintptr_t arg) {
    make_wait_release = 1;
    return ((Byte (*)(void *, uintptr_t))(image + 0xc3d000))(callback, arg);
}
// The selected row can belong to a pinned tab or a flat career list.
// Match its actual sort key, keeping the native tab for non-car rows.
static int initial_car_group(Byte *page, int count) {
    int flat = career_flat_list(page);
    int tab = flat ? 0 : *(int *)(page + 0x9b0);
    int fallback = tab >= 0 && tab < count ? tab : 0;
    void *selector = *(void **)(page + 0x988);
    if (!selector || count <= 0) return fallback;
    int selected = ((int (*)(void *))(image + 0xeb718))(selector);
    int rows;
    Byte **cars = selector_rows(page, &rows);
    if (!cars || selected < 0 || selected >= rows) return fallback;
    int key = car_group_key(cars[selected], make_sort(page));
    if (key < 0) return fallback;
    if (flat) {
        for (int i = 0; i < count && i < career_total; i++)
            if (career_jumps[i].key == key) return i;
    } else {
        Byte *groups = *(Byte **)(page + 0x9a8);
        Byte *store = groups ? *(Byte **)(groups + 0x50) : NULL;
        Byte *array = store ? *(Byte **)(store + 0x28) : NULL;
        Byte **items = array ? *(Byte ***)(array + 0x28) : NULL;
        if (items && count <= *(int *)(store + 0x30))
            for (int i = 0; i < count; i++)
                if (items[i] && *(int *)(items[i] + 0x60) == key) return i;
    }
    return fallback;
}
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) int fm6_initial_group(Byte *page, int count) {
    return initial_car_group(page, count);
}
#endif
static int make_open(Byte *page) {
    // AttachPopup (374b24) sets the parent page's child for the lifetime
    // of Sort/Filter and other dialogs. Gate both dispatch and raw bindings.
    if (!make_ready[wheel_kind(page)] || picker.page || make_wait_release || *(void **)(page + 0x278))
        return 0;
    int n = make_count(page);
    if (!n || !find_control(page, "EoMakePanel")) return 0;
    int i = 0;
    if (wheel_kind(page))
        n = wheel_index(page, n, &i);
    else {
        if (career_flat_list(page)) n = career_index(page);
        i = initial_car_group(page, n);
    }
    return make_show(page, i >= 0 && i < n ? i : 0, n);
}
static unsigned make_action_id(void) {
    switch (make_pad) {
    case 0x4000:
        return 0x43;
    case 0x8000:
        return 0x44;
    case 0x1000:
        return 0x12;
    case 0x2000:
        return 0x2d;
    case 0x20:
        return 0xd;
    case 0x100:
        return 19;
    case 0x200:
        return 20;
    case 1:
        return 24;
    case 2:
        return 26;
    case 4:
        return 23;
    case 8:
        return 25;
    default:
        return 0;
    }
}
static Byte make_action(Byte *page, unsigned action, Byte down) {
    if (make_ready[wheel_kind(page)] && picker.page == page) {
        if (!down || picker.close_at) return 1;
        int i = picker.cursor, n = make_count(page);
        if (!n || picker.sort != make_sort(page) || picker.total != n || picker.groups != make_source(page)) {
            make_close(page);
        } else if (action == 0x2d) {
            make_fade(page, action);
        } else if (action == 0x12) {
            make_fade(page, action);
            if (wheel_kind(page)) {
                wheel_select(page, i);
                return 1;
            }
            if (career_flat_list(page)) {
                if (career_target(page, i))
                    ((void (*)(void *, int))(image + 0x3721e0))(*(void **)(page + 0x988),
                                                                career_jumps[i].row);
                return 1;
            }
            // Same pair as native previous/next manufacturer at ba1b70.
            ((void (*)(void *, int))(image + 0x372328))(page, i);
            ((void (*)(void *))(image + 0x3722a0))(page);
        } else {
            int next = fm6_make_move(i, n, action);
            // Native navigation dispatch chooses UI_Nav_Move or UI_Nav_Bumper.
            if (next != i && make_show(page, next, n)) make_sound(page, action);
        }
        return 1;
    }
    if (down && action && action == make_action_id() && make_open(page)) return 1;
    return ((Byte (*)(void *, unsigned, Byte))(image + 0x17b0a4))(page, action, down);
}

static SHORT(WINAPI *make_state)(int);
static HWND(WINAPI *make_foreground)(void);
static DWORD(WINAPI *make_process)(HWND, DWORD *);
typedef struct {
    DWORD packet;
    WORD buttons;
    Byte rest[10];
} MakePad;
static DWORD(WINAPI *make_controller)(DWORD, MakePad *);
static unsigned lights_pad, lights_key;
static unsigned ui_key, ui_pad;
static int binding_focused(void) {
    DWORD pid = 0;
    HWND hwnd = make_foreground ? make_foreground() : NULL;
    return hwnd && make_process && make_process(hwnd, &pid) && pid == GetCurrentProcessId();
}
static int binding_down(unsigned buttons, unsigned key) {
    if (key && make_state && (make_state(key) & 0x8000)) return 1;
    if (buttons && make_controller) {
        MakePad pad;
        if (!make_controller(0, &pad) && (pad.buttons & buttons) == buttons) return 1;
    }
    return 0;
}
static int binding_pressed(unsigned buttons, unsigned key) {
    return binding_focused() && binding_down(buttons, key);
}
static Property recommendations_visible;
static Link recommendations_link;
static void **recommendations_get(void **out, Property *p, Byte *page) {
    (void)p;
    Byte show = !page || *(void **)page != image + 0x1b74fe0 || values[RECOMMENDED];
    return ((void **(*)(void **, Byte *))(image + 0x34b164))(out, &show);
}
static int register_recommendations(void) {
    if (recommendations_link.property) return 1;
    Byte *owner = image + 0x1d6a0d0;
    Link **head = (Link **)(owner + 0x40);
    if (!memory_is_writable(head, 8)) return 0;
    void *boolean = ((void *(*)(int))(image + 0x4140e4))(0);
    typedef void *(*Ctor)(Property *, void *, const char *, void *, void *, void *, void *);
    Property *p = &recommendations_visible;
    ((Ctor)(image + 0x2e19cc))(p, owner, "EoShowRecommendations", boolean, NULL, recommendations_get, NULL);
    if (p->vtable != image + 0x1998728 || p->owner != owner || p->getter != recommendations_get) return 0;
    recommendations_link = (Link){p, *head};
    *head = &recommendations_link;
    return 1;
}
// Rebuilding Groups resets CurrentGroupIndex to -1. Both sort paths
// can fail to restore the requested Id (filtered car or command row).
// Mirror the initial population fallback at B834AE for grouped selectors.
static Byte restore_sorted_car(Byte *page, int id) {
    Byte found = ((Byte (*)(Byte *, int))(image + 0xba3264))(page, id);
    if (found || !page[0x3ba] || !*(void **)(page + 0x988) || !*(void **)(page + 0x9a0)) return found;
    Byte *groups = *(Byte **)(page + 0x9a8);
    if (!groups) return found;
    void *list = groups + 0x30;
    int n = ((int (*)(void *))(*(void ***)list)[9])(list);
    if (n > 0 && *(unsigned *)(page + 0x9b0) >= (unsigned)n) {
        ((void (*)(void *, int))(image + 0x372328))(page, 0);
        ((void (*)(void *))(image + 0x3722a0))(page);
    }
    return found;
}
// CarSelectBuy sets the request at BE1174. B83402 tests it before
// BA2DF8 marks cars, leaving the full source list at +998 intact.
static void buy_options(Byte *page) {
    ((void (*)(Byte *))(image + 0xbe115c))(page);
    if (!values[RECOMMENDED]) page[0x3b9] = 0;
}
#include "shared/recommended_rows.h"
// 14286C rebuilds the filtered working list from the source collections.
// Only the first sort prioritizes +64. Add unmarked rows before that sort,
// never to the sources, so filter changes cannot accumulate copies.
static void buy_filter(Byte *page, void *filter) {
    Byte *list = *(Byte **)(page + 0x998);
    ((void (*)(void *, void *))(image + 0x14286c))(list, filter);
    if (*(void **)page != image + 0x1b74fe0 || !page[0x3b9] || page[0x3ba] || !values[RECOMMENDED]) return;
    Byte *storage = *(Byte **)(list + 0x50);
    catalog_append(storage, image + 0x199c300, (CatalogFactory)(image + 0x142a34),
                   (void (*)(void *, void *))(image + 0x142934), release_ui);
}
static void make_tick(Byte *page) {
    static Byte *previous;
    static int held;
    static unsigned hint;
    for (unsigned i = 0; i < ARRAY_COUNT(make_pages); ++i)
        if (*(void **)page == image + make_pages[i].table) {
            ((void (*)(void *))(image + make_pages[i].tick))(page);
            break;
        }
    if (!make_ready[wheel_kind(page)]) return;
    if (picker.page && picker.page != page) make_close(NULL);
    // Mapped buttons already arrive via make_action. Poll only custom
    // chords and keyboard bindings, including while a popup has focus.
    int n = make_count(page);
    int down = binding_pressed(make_action_id() ? 0 : make_pad, make_key);
    if (make_wait_release && !*(void **)(page + 0x278) && !down && !binding_pressed(0x4000, 0))
        make_wait_release = 0;
    if (picker.page &&
        (picker.sort != make_sort(page) || picker.groups != make_source(page) || n != picker.total))
        make_close(page);
    ULONGLONG now = GetTickCount64();
    if (picker.close_at && now >= picker.close_at) make_close(page);
    unsigned sort = make_sort(page);
    if (previous != page || hint != sort) {
        hint = sort;
        for (int id = MAKE_HINT; id <= YEAR_HINT; ++id)
            make_notify(page, id);
    }
    if (previous == page && down && !held && !picker.page && n) make_open(page);
    previous = page;
    held = down || picker.page != NULL;
}
static void load_make_binding(void) {
    make_pad = menu_read_binding(ini, L"JumpToFeatureXbox", 1, L"X");
    make_key = menu_read_binding(ini, L"JumpToFeatureKeyboard", 0, L"Tab");
    ui_key = menu_read_binding(ini, L"ToggleUIKeyboard", 0, L"F1");
    ui_pad = menu_read_binding(ini, L"ToggleUIXbox", 1, L"None");
    lights_pad = menu_read_binding(ini, L"HeadlightsXbox", 1, L"RightStick");
    lights_key = menu_read_binding(ini, L"HeadlightsKeyboard", 0, L"F3");
    HMODULE user = GetModuleHandleW(L"user32.dll");
    make_state = (void *)GetProcAddress(user, "GetAsyncKeyState");
    make_foreground = (void *)GetProcAddress(user, "GetForegroundWindow");
    make_process = (void *)GetProcAddress(user, "GetWindowThreadProcessId");
    HMODULE pad = GetModuleHandleW(L"xinput1_4.dll");
    if (!pad) pad = GetModuleHandleW(L"xinput1_3.dll");
    if (!pad) pad = LoadLibraryExW(L"xinput1_4.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (pad) make_controller = (void *)GetProcAddress(pad, "XInputGetState");
}
static const char *make_glyph(void) {
    switch (make_pad) {
    case 1:
        return "DPadUp";
    case 2:
        return "DPadDown";
    case 4:
        return "DPadLeft";
    case 8:
        return "DPadRight";
    case 16:
        return "Start";
    case 32:
        return "Back";
    case 64:
        return "L3";
    case 128:
        return "R3";
    case 256:
        return "LBumper";
    case 512:
        return "RBumper";
    case 4096:
        return "A";
    case 8192:
        return "B";
    case 16384:
        return "X";
    case 32768:
        return "Y";
    default:
        return NULL;
    }
}
static int make_layout(char *src, size_t len, const char *dst, size_t used) {
    int rims = !text_find(dst, used, "ForzaUI.Scenes.F111_ModelSelect");
    const char *help = text_find_unique(dst, used, "</local:ControllerButtonPanel>");
    const char *end = text_find_unique(dst, used, "</local:ZPanel></Page>");
    if (!help || !end || help >= end) return 0;
    const char *glyph = make_glyph();
#define FM6_FILTER_FADE                                                                                      \
    "<Grid.Style><Style TargetType=\"Grid\"><Style.Triggers>"                                                \
    "<Trigger Property=\"IsHitTestVisible\" Value=\"True\"><Trigger.EnterActions>"                           \
    "<BeginStoryboard HandoffBehavior=\"SnapshotAndReplace\"><Storyboard>"                                   \
    "<DoubleAnimationUsingKeyFrames Storyboard.TargetProperty=\"(UIElement.Opacity)\">"                      \
    "<EasingDoubleKeyFrame KeyTime=\"0\" Value=\"0\"/>"                                                      \
    "<EasingDoubleKeyFrame KeyTime=\"0:0:0.084\" Value=\"0\"/>"                                              \
    "<EasingDoubleKeyFrame KeyTime=\"0:0:0.251\" Value=\"1\"/>"                                              \
    "</DoubleAnimationUsingKeyFrames></Storyboard></BeginStoryboard>"                                        \
    "</Trigger.EnterActions><Trigger.ExitActions>"                                                           \
    "<BeginStoryboard HandoffBehavior=\"SnapshotAndReplace\"><Storyboard FillBehavior=\"Stop\">"             \
    "<DoubleAnimationUsingKeyFrames Storyboard.TargetProperty=\"(UIElement.Opacity)\">"                      \
    "<EasingDoubleKeyFrame KeyTime=\"0\" Value=\"1\"/>"                                                      \
    "<EasingDoubleKeyFrame KeyTime=\"0:0:0.167\" Value=\"0\"/>"                                              \
    "<EasingDoubleKeyFrame KeyTime=\"0:0:0.350\" Value=\"0\"/>"                                              \
    "</DoubleAnimationUsingKeyFrames></Storyboard></BeginStoryboard>"                                        \
    "</Trigger.ExitActions></Trigger></Style.Triggers></Style></Grid.Style>"
    const LocalizedText *language = fm6_localized_text();
    const wchar_t *jump[] = {language->manufacturer_jump, language->sort_jump[0], language->sort_jump[1]};
    char prompts[3][512], headings[3][512];
    for (unsigned i = 0; i < ARRAY_COUNT(jump); ++i) {
        wchar_t upper[256];
        if (!WideCharToMultiByte(CP_UTF8, 0, jump[i], -1, prompts[i], sizeof(prompts[i]), NULL, NULL) ||
            !WideCharToMultiByte(CP_UTF8, 0, localized_upper(jump[i], upper, 256), -1, headings[i],
                                 sizeof(headings[i]), NULL, NULL))
            return 0;
    }
    const char *panel[] = {
        "<Grid x:Name=\"EoMakePanel\" Width=\"1920\" Height=\"1080\" IsHitTestVisible=\"{Binding EoActive, ElementName=Page, FallbackValue=False}\" Panel.ZIndex=\"50\" "
        "Visibility=\"{Binding EoMakeOpen, ElementName=Page, Converter={StaticResource BoolVisConverter}, FallbackValue=Collapsed}\">" FM6_FILTER_FADE
        "<local:FZMaterialGlassCapture/>"
        "<local:FZMaterial Style=\"{StaticResource LightGlassMed_FZMaterialStyle}\" Width=\"1920\" Height=\"1080\"/>"
        "<StackPanel HorizontalAlignment=\"Center\" VerticalAlignment=\"Center\" Width=\"1740\">"
        "<Border Background=\"#FF18232A\" BorderBrush=\"{StaticResource ForzaFocusBrush}\" BorderThickness=\"4,0,0,0\" Padding=\"22,16\">"
        "<Grid>"
        "<TextBlock Text=\"", headings[0], "\" Visibility=\"{Binding EoMakeHint, ElementName=Page, Converter={StaticResource BoolVisConverter}}\" Foreground=\"White\" FontSize=\"32\"/>"
        "<TextBlock Text=\"", headings[1], "\" Visibility=\"{Binding EoClassHint, ElementName=Page, Converter={StaticResource BoolVisConverter}}\" Foreground=\"White\" FontSize=\"32\"/>"
        "<TextBlock Text=\"", headings[2], "\" Visibility=\"{Binding EoYearHint, ElementName=Page, Converter={StaticResource BoolVisConverter}}\" Foreground=\"White\" FontSize=\"32\"/>"
        "</Grid></Border>"
        "<StackPanel Orientation=\"Horizontal\">"};
    // Bind each native group as the text context, like F111's manufacturer tabs.
    // A second virtualized selector can fault during container creation.
    static const char column[] = "<StackPanel>";
    static const char finish[] = "</StackPanel>";
    static const char tile_top[] =
        "<Grid Width=\"282\" Height=\"196\" Margin=\"4\" Background=\"#FF18232A\" ClipToBounds=\"True\">"
        "<Canvas Width=\"282\" Height=\"196\" Style=\"{StaticResource ModalBoxBgCanvasStyle}\"/>";
    static const char wheel_focus[] =
        "<Border Background=\"Black\" Visibility=\"{Binding EoBlack@@, ElementName=Page, Converter={StaticResource BoolVisConverter}, FallbackValue=Collapsed}\"/>"
        "<Border BorderThickness=\"3,3,3,5\" BorderBrush=\"{StaticResource ForzaFocusBrush}\" ";
    static const char car_focus[] =
        "<Border Background=\"#6600A8DE\" BorderThickness=\"2,2,2,4\" BorderBrush=\"{StaticResource ForzaFocusBrush}\" ";
    static const char tile[] =
        "Visibility=\"{Binding EoFocus@@, ElementName=Page, Converter={StaticResource BoolVisConverter}, FallbackValue=Collapsed}\"/>"
        "<StackPanel VerticalAlignment=\"Center\">"
        "<Image Visibility=\"{Binding EoLogo@@, ElementName=Page, Converter={StaticResource BoolVisConverter}}\" Source=\"{Binding EoCar@@.ManufacturerIcon, ElementName=Page}\" Width=\"218\" Height=\"134\" "
        "Stretch=\"Uniform\" HorizontalAlignment=\"Center\" VerticalAlignment=\"Center\" Margin=\"0,0,0,12\"/>"
        "<TextBlock DataContext=\"{Binding EoMake@@, ElementName=Page}\" Text=\"{Binding}\" Margin=\"8,0\" HorizontalAlignment=\"Center\" "
        "VerticalAlignment=\"Bottom\" Foreground=\"White\" FontSize=\"22\" TextWrapping=\"Wrap\" TextAlignment=\"Center\"/>"
        "</StackPanel></Grid>";
    static const char footer[] =
        "</StackPanel>"
        "<Border Background=\"#FF18232A\" Padding=\"20,12\"><StackPanel Orientation=\"Horizontal\" HorizontalAlignment=\"Right\">"
        "<local:ControllerButtonControl Button=\"LBumper\" Description=\"@eo:previous@\"/>"
        "<local:ControllerButtonControl Button=\"RBumper\" Description=\"@eo:next@\"/>"
        "<local:ControllerButtonControl Button=\"A\" Description=\"{local:Loc HelpButtons.IDS_Select}\"/>"
        "<local:ControllerButtonControl Button=\"B\" Description=\"{local:Loc HelpButtons.IDS_Back}\"/>"
        "</StackPanel></Border></StackPanel></Grid>";
    const char *button = "<local:ControllerButtonControl Button=\"";
    const char *parts[] = {
        button,
        glyph,
        "\" Description=\"", prompts[0], "\" Visibility=\"{Binding EoMakeHint, ElementName=Page, Converter={StaticResource BoolVisConverter}, FallbackValue=Visible}\"/>",
        button,
        glyph,
        "\" Description=\"", prompts[1], "\" Visibility=\"{Binding EoClassHint, ElementName=Page, Converter={StaticResource BoolVisConverter}, FallbackValue=Collapsed}\"/>",
        button,
        glyph,
        "\" Description=\"", prompts[2], "\" Visibility=\"{Binding EoYearHint, ElementName=Page, Converter={StaticResource BoolVisConverter}, FallbackValue=Collapsed}\"/>"};
    // The game clears HelpPanel when it rebuilds the upgrade commands.
    // Keep the shortcut in a sibling and offset the panel's 95px end padding.
    static const char wrap[] =
        "<StackPanel Orientation=\"Horizontal\" HorizontalAlignment=\"Right\" VerticalAlignment=\"Top\">";
    const char *start = rims && glyph
                            ? text_find_unique(dst, used, "<local:ControllerButtonPanel x:Name=\"HelpPanel\"")
                            : NULL;
    if (rims && glyph && (!start || start >= help)) return 0;
    if (start) help += sizeof("</local:ControllerButtonPanel>") - 1;
    const char *rim_help[] = {
        "<local:ControllerButtonControl Button=\"", glyph,
        "\" Description=\"", prompts[0], "\" Visibility=\"{Binding EoMakeHint, ElementName=Page, Converter={StaticResource BoolVisConverter}, FallbackValue=Collapsed}\" Margin=\"-95,10,95,0\"/></StackPanel>"};
    const char **pieces = rims ? rim_help : parts;
    unsigned piece_count = rims ? ARRAY_COUNT(rim_help) : ARRAY_COUNT(parts);
    size_t need = used + sizeof(footer) - 1 +
                  (MAKE_TILES / MAKE_ROWS) * (sizeof(column) + sizeof(finish) - 2) +
                  MAKE_TILES * (sizeof(tile_top) - 1 + (rims ? sizeof(wheel_focus) : sizeof(car_focus)) - 1 +
                                sizeof(tile) - 1);
    for (unsigned i = 0; i < ARRAY_COUNT(panel); ++i) need += text_length(panel[i]);
    if (start) need += sizeof(wrap) - 1;
    if (glyph)
        for (unsigned i = 0; i < piece_count; ++i)
            need += text_length(pieces[i]);
    if (need > len) return 0;
    size_t pos = help - dst;
    if (start) {
        memory_copy(src, dst, start - dst);
        memory_copy(src + (start - dst), wrap, sizeof(wrap) - 1);
        memory_copy(src + (start - dst) + sizeof(wrap) - 1, start, help - start);
        pos += sizeof(wrap) - 1;
    } else
        memory_copy(src, dst, pos);
    if (glyph)
        for (unsigned i = 0; i < piece_count; ++i) {
            size_t size = text_length(pieces[i]);
            memory_copy(src + pos, pieces[i], size);
            pos += size;
        }
    memory_copy(src + pos, help, end - help);
    pos += end - help;
    for (unsigned i = 0; i < ARRAY_COUNT(panel); ++i) {
        size_t size = text_length(panel[i]);
        memory_copy(src + pos, panel[i], size);
        pos += size;
    }
    for (int i = 0; i < MAKE_TILES; ++i) {
        if (!(i % MAKE_ROWS)) {
            memory_copy(src + pos, column, sizeof(column) - 1);
            pos += sizeof(column) - 1;
        }
        const char *segments[] = {tile_top, rims ? wheel_focus : car_focus, tile};
        for (unsigned k = 0; k < ARRAY_COUNT(segments); ++k)
            for (const char *t = segments[k]; *t; ++t) {
                if (rims && *t == '.' &&
                    memory_equal(t, ".ManufacturerIcon", sizeof(".ManufacturerIcon") - 1)) {
                    t += sizeof(".ManufacturerIcon") - 2;
                    continue;
                }
                if (*t != '@') {
                    src[pos++] = *t;
                    continue;
                }
                ++t;
                src[pos++] = (char)('0' + i / 10);
                src[pos++] = (char)('0' + i % 10);
            }
        if (i % MAKE_ROWS == MAKE_ROWS - 1) {
            memory_copy(src + pos, finish, sizeof(finish) - 1);
            pos += sizeof(finish) - 1;
        }
    }
    memory_copy(src + pos, footer, sizeof(footer) - 1);
    pos += sizeof(footer) - 1;
    memory_copy(src + pos, end, used - (end - dst));
    need = pos + used - (end - dst);
    if (rims) {
        // F552's price panel grows horizontally. F532's sidebar has a fixed
        // width, so put the manufacturer on its own line there.
        static const char title[] =
            "<TextBlock Margin=\"15,10\" Text=\"{Binding Name}\" Style=\"{StaticResource InfoPanelDisplayNameTextBlockStyle}\"/>";
        static const char sidebar[] = "<TextBlock x:Name=\"TextBlock_UpgradePart\"";
        static const char brand[] =
            "<TextBlock Visibility=\"{Binding EoWheelStyle, ElementName=Page, Converter={StaticResource BoolVisConverter}, FallbackValue=Collapsed}\" Text=\"{Binding SelectedItem.ManufacturerName, ElementName=UpgradePartList, FallbackValue=''}\" ";
        static const char side_style[] = "Style=\"{StaticResource EventInfoTitleTextBlockStyle}\"/>";
        static const char row[] = "<StackPanel Orientation=\"Horizontal\" Margin=\"15,10\">";
        static const char brand_style[] =
            "Margin=\"0,0,6,0\" Style=\"{StaticResource InfoPanelDisplayNameTextBlockStyle}\"/>";
        static const char row_style[] = "Style=\"{StaticResource InfoPanelDisplayNameTextBlockStyle}\"/>";
        static const char model[] = "<TextBlock Margin=\"0\" Text=\"{Binding Name}\" ";
        static const char close[] = "</StackPanel>";
        const char *at = text_find_unique(src, need, title);
        int horizontal = at != NULL;
        if (!at) at = text_find_unique(src, need, sidebar);
        if (at) {
            const char *end_title = text_find(at, need - (at - src), "/>");
            if (!end_title) return 0;
            size_t original = end_title + 2 - at;
            char saved[256];
            if (original >= sizeof(saved)) return 0;
            memory_copy(saved, at, original);
            saved[original] = 0;
            const char *parts[] = {horizontal ? row : "<StackPanel>",     brand,
                                   horizontal ? brand_style : side_style, horizontal ? model : saved,
                                   horizontal ? row_style : "",           close};
            size_t offset = at - src, skip = original, added = 0;
            for (unsigned i = 0; i < ARRAY_COUNT(parts); i++)
                added += text_length(parts[i]);
            if (need - skip + added > len) return 0;
            for (size_t i = need; i > offset + skip; i--)
                src[i - 1 + added - skip] = src[i - 1];
            for (unsigned i = 0; i < ARRAY_COUNT(parts); i++) {
                size_t size = text_length(parts[i]);
                memory_copy(src + offset, parts[i], size);
                offset += size;
            }
            need += added - skip;
        }
    }
    return localize_page(src, need, len, language);
}
