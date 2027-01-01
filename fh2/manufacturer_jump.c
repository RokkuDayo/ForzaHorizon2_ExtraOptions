#include "fh2/manufacturer_jump.h"
#include "fh2/garage_favorites.h"
#include "fh2/speed_zone.h"
#include "fh2/video_settings.h"
#include "shared/support.h"
#include "shared/logging.h"
#include "fh2/bindings.h"
#include "fh2/autodrive_game.h"
#include "shared/localization.h"
#include "shared/car_jump.h"

typedef void (*Action)(void *);

typedef struct {
    unsigned type, initialize;
} CarPage;

// Primary vtables for the complete native CarSelect hierarchy. Each page keeps
// its own initializer, eligibility/filter rules and eventual selection action.
static const CarPage car_pages[] = {
    {0x2d68dd0, 0xcab570}, // Buy
    {0x2d6cb90, 0xccd450}, // Garage
    {0x2dd4c78, 0xccd710}, // LiveryGarage
    {0x2dd5540, 0xccd6f0}, // LiveryAllCars
    {0x2d6a848, 0xcab570}, // DestinationBuy
    {0x2d6b9e8, 0xcaafe0}, // DestinationGarage
    {0x2d6c2c0, 0xcab690}, // CareerBuy
    {0x2d696a0, 0xcab690}, // BuyHorizonRecommends
    {0x2d69f70, 0xcaafe0}, // GarageHorizonRecommends
    {0x2d6b118, 0xccd470}, // IEBuy
    {0x2d6d458, 0xccd7c0}, // MiniCareer
    {0x2dce9e8, 0xcab390}, // BarnFinds
    {0x2dcf2d0, 0xcab6a0}, // BuyManufacturer
    {0x2dcdf88, 0xcaafe0}, // CarSelect base
    {0x2dd1f68, 0xcaafe0}, // CareerGarage
    {0x2dd6700, 0xccd930}, // OnlineFreeRoam
    {0x2dd81a8, 0xccd9d0}, // PhotoCollection
    {0x2dd6fd8, 0xccdf60}, // RoadTrip
    {0x2dd78b0, 0xccd730}, // CarMeet
    {0x2dd8a70, 0xccdb90}, // Rivals
    {0x2dd4390, 0xcaafe0}, // LiveryBase
    {0x2dd5e28, 0xccd730}, // Lobby
    {0x2e00d98, 0xcaafe0}, // MarketplaceCarSelect
};

enum { RIM_INPUT_INDEX = ARRAY_COUNT(car_pages) };

typedef struct {
    void **vtable;
    unsigned char header[0x20];
    void *getter, *setter, *unused;
    const char *name;
    void *type;
    uint64_t flags;
} NativeProperty;

typedef struct {
    NativeProperty *property;
    void *next;
} PropertyLink;

typedef struct {
    void *vtable, *page, *dialog;
} PickCallback;

typedef struct {
    PickCallback storage;
    void *target;
} NativeFunction;

typedef struct {
    int make;
    void *item, *car;
    void *logo, *group_label;
    unsigned rim_index;
    int aftermarket;
    char rim_name[256];
} MakeEntry;

typedef struct {
    void *page, *controller;
    int pressed;
} PageInput;

static unsigned char *image;
static NativeProperty properties[8];
static PropertyLink links[8];
static int registered;
static MakeEntry entries[1024];
static unsigned entry_count;
static void *parent_page, *parent_behavior, *dialog, *buttons;
static int pending_make;
static PageInput inputs[ARRAY_COUNT(car_pages) + 1];
static int parent_rims, parent_category;
static unsigned parent_sort;
static void *parent_collection;

static void release_ui(void *value) {
    if (value && InterlockedDecrement((volatile LONG *)((unsigned char *)value + 0x10)) == 0) {
        ((Action)(image + 0x257730))(value);
    }
}

static void release_text(void *value) {
    if (value) {
        ((Action)(*(void ***)value)[3])(value);
    }
}

static void clear_picker(void) {
    unsigned count = entry_count;
    void *owned_buttons = buttons;
    // Invalidate getters/callbacks before releasing native objects, whose
    // destructors can notify UI bindings synchronously.
    buttons = NULL;
    entry_count = 0;
    parent_page = parent_behavior = dialog = NULL;
    pending_make = 0;
    parent_sort = 0;
    parent_rims = parent_category = 0;
    parent_collection = NULL;
    for (unsigned i = 0; i < count; ++i) {
        release_ui(entries[i].car);
        release_ui(entries[i].logo);
        entries[i].logo = NULL;
        release_ui(entries[i].group_label);
        entries[i].group_label = NULL;
        entries[i].car = entries[i].item = NULL;
    }
    release_ui(owned_buttons);
}

static void **get_property(void **out, NativeProperty *property, void *object) {
    *out = NULL;
    if (property == &properties[0]) {
        unsigned char active = object == dialog && dialog != NULL;
        return ((void **(*)(void **, const unsigned char *))(image + 0x4702f0))(out, &active);
    }
    for (unsigned i = 0; i < entry_count; ++i) {
        if (entries[i].item == object) {
            if (property == &properties[4] || property == &properties[5]) {
                unsigned char rims =
                    (unsigned char)(property == &properties[5] ? entries[i].aftermarket
                                                               : (parent_rims || entries[i].logo != NULL));
                return ((void **(*)(void **, const unsigned char *))(image + 0x4702f0))(out, &rims);
            }
            int text_only = entries[i].group_label && !entries[i].logo;
            if (property == properties + 6 || property == properties + 7) {
                unsigned char active =
                    (unsigned char)(property == properties + 6 ? text_only
                                                               : entries[i].make == JUMP_RECOMMENDED);
                return ((void **(*)(void **, const unsigned char *))(image + 0x4702f0))(out, &active);
            }
            if (entries[i].group_label && property == &properties[2]) {
                *out = entries[i].group_label;
            } else if (!text_only) {
                *out = property == &properties[1]   ? entries[i].car
                       : property == &properties[3] ? entries[i].logo
                                                    : *(void **)((unsigned char *)object + 0x70);
            }
            if (*out) {
                InterlockedIncrement((volatile LONG *)((unsigned char *)*out + 0x10));
            }
            break;
        }
    }
    return out;
}

static int register_properties(void) {
    if (registered) {
        return 1;
    }
    // PopupVerticalMenu uses the PopupMenu type (3534c90), not the
    // similarly named PopupLoadSavePhoto type (3535c50).
    // Initialize the original descriptors first; their lazy registration resets
    // the type's property links and must not discard our added properties.
    ((Action)(image + 0xbcf4d0))(NULL);
    ((Action)(image + 0xe15db0))(NULL);
    static const unsigned factories[] = {0xe249d0, 0xe25e70, 0xe25e70, 0xe25e70,
                                         0xe249d0, 0xe249d0, 0xe249d0, 0xe249d0};
    static const unsigned types[] = {0x3534c90, 0x34f1720, 0x34f1720, 0x34f1720,
                                     0x34f1720, 0x34f1720, 0x34f1720, 0x34f1720};
    static const char *const names[] = {"EOMakeGrid",  "EOMakeCar",        "EOMakeLabel",
                                        "EOMakeLogo",  "EOMakeRim",        "EOMakeAftermarket",
                                        "EOTextGroup", "EORecommendedTile"};
    for (unsigned i = 0; i < ARRAY_COUNT(properties); ++i) {
        NativeProperty *source = ((NativeProperty * (*)(void))(image + factories[i]))();
        if (!source) {
            return 0;
        }
        ((Action)(image + 0x143eb80))(&properties[i]);
        properties[i].vtable = source->vtable;
        memory_copy((unsigned char *)&properties[i] + 0x28, (unsigned char *)source + 0x28, 0x30);
        // Keep the native car record for image binding. ManufacturerIcon is a
        // binding; avoid converting its texture source to localized display text.
        if (i == 1) {
            properties[i].type = image + 0x3501660; // CarRecord
        }
        properties[i].getter = (void *)get_property;
        properties[i].setter = NULL;
        properties[i].name = names[i];
        links[i].property = &properties[i];
        ((void (*)(void *, PropertyLink *))(image + 0x155ee30))(image + types[i], &links[i]);
    }
    registered = 1;
    return 1;
}

static int ready(void *page) {
    unsigned char *behavior = *(void **)((unsigned char *)page + 0x310);
    return image && behavior && behavior[0x78] && !*(void **)((unsigned char *)page + 0x2a0);
}

static int is_rim_page(void *page) {
    if (!image || !page) return 0;
    void *table = *(void **)page;
    // WheelStyles derives from UpgradeCarPartsBase but has its own vtable.
    return table == image + 0x2e5e958 || table == image + 0x2d820d8;
}
typedef struct {
    char data[16];
    size_t length, capacity;
} RimString;
static void *rim_collection(void *page) {
    return *(void **)((unsigned char *)page + 0x420);
}
static unsigned rim_count(void *page) {
    unsigned char *collection = rim_collection(page);
    if (!collection) return 0;
    void *list = collection + 0x30;
    int count = ((int (*)(void *))(*(void ***)list)[9])(list);
    return count >= 0 && count <= 32768 ? (unsigned)count : 0;
}
static const RimString *rim_field(void *page, unsigned index, const char *name) {
    unsigned char *collection = rim_collection(page);
    void *rows = collection ? *(void **)(collection + 0xa0) : NULL;
    if (!rows) return NULL;
    RimString field = {0};
    size_t length = text_length(name);
    field.length = length;
    field.capacity = length < 16 ? 15 : length;
    if (length < 16)
        memory_copy(field.data, name, length + 1);
    else
        memory_copy(field.data, &name, sizeof(name));
    return ((const RimString *(*)(void *, int, const RimString *, int))(*(void ***)rows)[16])(
        rows, (int)index, &field, 0);
}
static const char *rim_text(const RimString *s) {
    return s ? (s->capacity < 16 ? s->data : *(const char *const *)s->data) : NULL;
}
static int rim_name(void *page, unsigned index, char out[256]) {
    const RimString *s = rim_field(page, index, "ManufacturerName");
    const char *name = rim_text(s);
    if (!name || !s->length || s->length >= 256) return 0;
    memory_copy(out, name, s->length);
    out[s->length] = 0;
    return 1;
}
static int same_wide(const wchar_t *a, const wchar_t *b) {
    if (!a || !b) return a == b;
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}
static int append_rim_make(void *page, unsigned index, const char *raw) {
    void *localized = NULL, *item = NULL, *logo = NULL;
    // The literal-string constructor does not resolve database _& references.
    // Use the recordset's localized field accessor, as native upgrade UI does.
    unsigned char *collection = rim_collection(page);
    void *rows = collection ? *(void **)(collection + 0xa0) : NULL;
    if (!rows) return 0;
    const char *column = "ManufacturerName";
    RimString field = {0};
    field.length = 16;
    field.capacity = 16;
    memory_copy(field.data, &column, sizeof(column));
    if (raw[0] == '_' && raw[1] == '&') {
        ((void **(*)(void *, void **, int, const RimString *, unsigned char))(*(void ***)rows)[18])(
            rows, &localized, (int)index, &field, 0);
    } else {
        // Synthetic stock-rim names are literal text, not localization keys.
        ((void **(*)(void **, const char *, int))(image + 0x323310))(&localized, raw, -1);
    }
    if (!localized) return 0;
    int value = (int)entry_count;
    ((void **(*)(void **, const int *, void **))(image + 0xc65ab0))(&item, &value, &localized);
    release_text(localized);
    if (!item) return 0;
    const RimString *path = rim_field(page, index, "LogoPath");
    if (path && path->length && path->length < 1024) {
        wchar_t wide[1024];
        int n =
            MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, rim_text(path), (int)path->length, wide, 1023);
        if (n > 0) {
            wide[n] = 0;
            ((void **(*)(void **, const wchar_t *))(image + 0x13fe8e0))(&logo, wide);
        }
    }
    MakeEntry *entry = &entries[entry_count++];
    entry->aftermarket = (raw[0] == '_' && raw[1] == '&') ||
                         (path && (text_find(rim_text(path), path->length, "Aftermarket") ||
                                   text_find(rim_text(path), path->length, "aftermarket")));
    entry->make = value + 1;
    entry->item = item;
    entry->car = NULL;
    entry->logo = logo;
    entry->rim_index = index;
    memory_copy(entry->rim_name, raw, text_length(raw) + 1);
    ((void (*)(void *, int, void *))(*(void ***)buttons)[8])(buttons, value, item);
    release_ui(item);
    return 1;
}
static void *page_selector(void *page) {
    return *(void **)((unsigned char *)page + (is_rim_page(page) ? 0x438 : 0xa08));
}

static void *car_at(void *page, unsigned index, unsigned *count) {
    unsigned char *collection = *(void **)((unsigned char *)page + 0x428);
    unsigned char *storage = collection ? *(void **)(collection + 0x50) : NULL;
    unsigned n = storage ? *(unsigned *)(storage + 0x30) : 0;
    *count = n;
    if (n > 32768 || index >= n) {
        return NULL;
    }
    unsigned char *array = *(void **)(storage + 0x28);
    void **data = array ? *(void ***)(array + 0x28) : NULL;
    return data ? data[index] : NULL;
}

static int car_int(void *car, const char *column) {
    return car ? ((int (*)(void *, const char *))(*(void ***)car)[0x38 / 8])(car, column) : 0;
}

static int make_id(void *car) {
    return car_int(car, "MakeId");
}

static void *car_text(void *car, const char *column) {
    void *text = NULL;
    ((void **(*)(void *, void **, const char *))(*(void ***)car)[0x60 / 8])(car, &text, column);
    return text;
}

static int append_make(void *car, int make) {
    void *name = car_text(car, "ManufacturerMakeName"), *item = NULL;
    if (!name) {
        return 0;
    }
    int value = (int)entry_count;
    ((void **(*)(void **, const int *, void **))(image + 0xc65ab0))(&item, &value, &name);
    release_text(name);
    if (!item) {
        return 0;
    }
    InterlockedIncrement((volatile LONG *)((unsigned char *)car + 0x10));
    MakeEntry *entry = &entries[entry_count++];
    entry->aftermarket = 0;
    entry->make = make;
    entry->item = item;
    entry->car = car;
    entry->logo = NULL;
    entry->rim_index = 0;
    entry->rim_name[0] = 0;
    ((void (*)(void *, int, void *))(*(void ***)buttons)[8])(buttons, value, item);
    release_ui(item);
    return 1;
}

static void *clone_callback(PickCallback *source, void *destination) {
    if (!destination) {
        destination = ((void *(*)(size_t))(image + 0x3229c0))(sizeof(*source));
    }
    if (destination) {
        memory_copy(destination, source, sizeof(*source));
    }
    return destination;
}

static void destroy_callback(PickCallback *self, unsigned char free_object) {
    if (free_object) {
        ((Action)(image + 0x31c7b0))(self);
    }
}

static void *callback_type(void *self) {
    (void)self;
    return NULL;
}

static void accept_make(PickCallback *self) {
    if (self->page != parent_page || self->dialog != dialog || !dialog) {
        return;
    }
    void *item = ((void *(*)(void *))(image + 0xe01a60))(dialog);
    for (unsigned i = 0; i < entry_count; ++i) {
        if (item == entries[i].item) {
            pending_make = entries[i].make;
            log_append_value("MANUFACTURERS: chosen make", pending_make);
            return;
        }
    }
}

static void *callback_vtable[] = {(void *)clone_callback, (void *)clone_callback, (void *)accept_make,
                                  (void *)callback_type, (void *)destroy_callback};

static int selected_index(void *selector) {
    void *value = NULL;
    if (!selector) {
        return -1;
    }
    ((void **(*)(void *, void **, void *))(image + 0x15e0f10))(selector, &value,
                                                               *(void **)(image + 0x36d1dd8));
    int index = value ? *(int *)((unsigned char *)value + 0x28) : -1;
    release_ui(value);
    return index;
}

// Keep the popup's native accept/cancel and key repeat, but navigate our fixed
// four-row grid explicitly (shoulders skip three columns). CommonListBox's text-menu page commands
// otherwise treat bumpers as top/bottom movement even when its items host is a grid.
static void grid_key_down(void *selector, void *event) {
    int key = *(int *)((unsigned char *)event + 0x64);
    int own = dialog && parent_page && *(void **)((unsigned char *)parent_page + 0x2a0) == dialog &&
              *(void **)((unsigned char *)dialog + 0x4a0) == selector;
    if (!own || !((key >= 23 && key <= 26) || key == 19 || key == 20)) {
        ((void (*)(void *, void *))(image + 0x1417e20))(selector, event);
        return;
    }
    if (*((unsigned char *)event + 0x32)) {
        return;
    }
    int index = selected_index(selector), target = index;
    if (index >= 0 && (unsigned)index < entry_count) {
        if (key == 19 || key == 20) {
            int column = index / 4 + (key == 19 ? -3 : 3);
            int last_column = ((int)entry_count - 1) / 4;
            if (column < 0) {
                column = 0;
            } else if (column > last_column) {
                column = last_column;
            }
            target = column * 4 + index % 4;
            if ((unsigned)target >= entry_count) {
                target = (int)entry_count - 1;
            }
        } else if (key == 23 && index >= 4) {
            target -= 4;
        } else if (key == 25 && (unsigned)((index / 4 + 1) * 4) < entry_count) {
            target += 4;
            if ((unsigned)target >= entry_count) {
                target = (int)entry_count - 1;
            }
        } else if (key == 24 && index % 4) {
            --target;
        } else if (key == 26 && index % 4 != 3 && (unsigned)(index + 1) < entry_count) {
            ++target;
        }
        if (target != index) {
            void *boxed = NULL;
            ((void **(*)(void **, const int *))(image + 0x336a10))(&boxed, &target);
            if (boxed) {
                ((void (*)(void *, void *, void *))(image + 0x15f8a70))(selector,
                                                                        *(void **)(image + 0x36d1dd8), boxed);
                ((void (*)(void *, int))(image + 0x140caf0))(selector, target);
                ((void (*)(void *, void *))(image + 0x14232f0))(selector, entries[target].item);
            }
            release_ui(boxed);
        }
    }
    *((unsigned char *)event + 0x32) = 1;
}

static int sort_manufacturers(void) {
    // All pickers use the same localized, case-insensitive alphabetical order.
    // The carousel order (recommended/current cars included) does not participate.
    unsigned first = entry_count && entries[0].make == JUMP_RECOMMENDED;
    for (unsigned i = first + 1; i < entry_count; ++i) {
        MakeEntry entry;
        memory_copy(&entry, &entries[i], sizeof(entry));
        unsigned at = i;
        void *label = *(void **)((unsigned char *)entry.item + 0x70);
        const wchar_t *name = label ? *(const wchar_t **)((unsigned char *)label + 0x28) : L"";
        while (at > first) {
            void *other = *(void **)((unsigned char *)entries[at - 1].item + 0x70);
            const wchar_t *previous = other ? *(const wchar_t **)((unsigned char *)other + 0x28) : L"";
            if (CompareStringOrdinal(previous, -1, name, -1, TRUE) != CSTR_GREATER_THAN) break;
            memory_copy(&entries[at], &entries[at - 1], sizeof(entry));
            --at;
        }
        memory_copy(&entries[at], &entry, sizeof(entry));
    }
    void *sorted = NULL;
    ((void **(*)(void **))(image + 0xc65230))(&sorted);
    if (!sorted) return 0;
    for (unsigned i = 0; i < entry_count; ++i) {
        *(int *)((unsigned char *)entries[i].item + 0x68) = (int)i;
        ((void (*)(void *, int, void *))(*(void ***)sorted)[8])(sorted, (int)i, entries[i].item);
    }
    release_ui(buttons);
    buttons = sorted;
    return 1;
}

// CarSelect.SortedBy (cbb620) reads CarSortFields here. Wheel Styles
// has a different page layout and no car sort field.
static unsigned car_sort(void *page) {
    return *(unsigned *)((unsigned char *)page + 0xa14);
}

static void *division_logo(int id) {
    // Use the campaign artwork for buckets without a dedicated Island icon.
    if (id < 1 || id > 40) return NULL;
    // The Island's monochrome logos use different IDs for these two divisions.
    if (id == 18)
        id = 2; // Sports Cars
    else if (id == 40)
        id = 10; // Offroad
    int icon = id == 2 || (id >= 10 && id <= 39 && id != 15 && id != 18 && id != 27);
    const wchar_t *base = icon ? L"GAME:\\Media\\UI\\Textures\\Data_Bound\\The_Island\\CarBucketIcons\\"
                               : L"GAME:\\Media\\UI\\Textures\\Data_Bound\\Anthem\\CarBucketCampaigns\\";
    wchar_t path[96], *dst = path;
    while (*base)
        *dst++ = *base++;
    if (id >= 10) *dst++ = (wchar_t)(L'0' + id / 10);
    *dst++ = (wchar_t)(L'0' + id % 10);
    const wchar_t *suffix = L".swatchbin";
    while ((*dst++ = *suffix++) != 0) {
    }
    void *logo = NULL;
    ((void **(*)(void **, const wchar_t *))(image + 0x13fe8e0))(&logo, path);
    return logo;
}

// Manual sorting removes the recommendation group but leaves the row flag set.
static int recommended_row(void *page, void *car) {
    return car && !*((unsigned char *)page + 0x430) && *((unsigned char *)car + 0x6c);
}

static const wchar_t *group_name(void *page, void *car, wchar_t year[5]) {
    return jump_group_name(car, parent_sort, 0x60, recommended_row(page, car), year);
}

static int autoshow_type(unsigned type) {
    return type == 0x2d68dd0 || type == 0x2d6a848;
}

static int has_recommendations(void *page, void *first) {
    return recommended_row(page, first) && video_setting_get(RECOMMENDED_CARS) &&
           autoshow_type((unsigned)(*(unsigned char **)page - image));
}

static int append_group(void *page, void *car, unsigned index) {
    wchar_t year[5];
    const wchar_t *name =
        parent_sort ? group_name(page, car, year) : fh2_localized_text(image)->recommended_jump;
    if (!name) return 1;
    for (unsigned j = entry_count; j; --j) {
        void *label = entries[j - 1].group_label;
        if (label && same_wide(name, *(const wchar_t **)((unsigned char *)label + 0x28))) return 1;
    }
    if (entry_count == ARRAY_COUNT(entries)) return 0;
    void *label = NULL;
    ((void **(*)(void **, const wchar_t *))(image + 0x13fe8e0))(&label, name);
    if (!label) return 0;
    if (!append_make(car, parent_sort ? (int)index + 1 : JUMP_RECOMMENDED)) {
        release_ui(label);
        return 0;
    }
    entries[entry_count - 1].group_label = label;
    if (parent_sort == 6) entries[entry_count - 1].logo = division_logo(car_int(car, "CarBucket"));
    return 1;
}

static void show_picker(void *page) {
    if (!ready(page) || (!is_rim_page(page) && car_sort(page) > 6) || parent_page || !register_properties()) {
        return;
    }
    clear_picker();
    ((void **(*)(void **))(image + 0xc65230))(&buttons);
    if (!buttons) {
        return;
    }
    unsigned count = 0;
    int complete = 1;
    int rims = is_rim_page(page);
    parent_sort = rims ? 0 : car_sort(page);
    if (rims) {
        count = rim_count(page);
        for (unsigned i = 0; i < count && complete; ++i) {
            char name[256];
            if (!rim_name(page, i, name)) continue;
            int found = 0;
            for (unsigned j = 0; j < entry_count && !found; ++j)
                found = text_equal_ignore_case(entries[j].rim_name, name);
            if (!found && (entry_count == ARRAY_COUNT(entries) || !append_rim_make(page, i, name)))
                complete = 0;
        }
    }
    if (complete && !rims) {
        for (unsigned i = 0;; ++i) {
            void *car = car_at(page, i, &count);
            if (i >= count || count > 32768) {
                break;
            }
            if (parent_sort) {
                if (!append_group(page, car, i)) {
                    complete = 0;
                    break;
                }
                continue;
            }
            if (!i && has_recommendations(page, car) && !append_group(page, car, 0)) {
                complete = 0;
                break;
            }
            int make = make_id(car), found = make <= 0;
            for (unsigned j = 0; j < entry_count && !found; ++j) {
                found = entries[j].make == make;
            }
            if (!found && (entry_count == ARRAY_COUNT(entries) || !append_make(car, make))) {
                complete = 0;
                break;
            }
        }
    }
    if (!entry_count || !complete || count > 32768 || (!parent_sort && !sort_manufacturers())) {
        clear_picker();
        return;
    }
    unsigned selected_count = 0;
    int current = selected_index(page_selector(page));
    void *current_car = !rims && current >= 0 ? car_at(page, (unsigned)current, &selected_count) : NULL;
    wchar_t year[5];
    const wchar_t *group = parent_sort ? group_name(page, current_car, year) : NULL;
    int current_make =
        !parent_sort && current_car && (unsigned)current < selected_count ? make_id(current_car) : 0;
    if (current_car && entries[0].make == JUMP_RECOMMENDED && *((unsigned char *)current_car + 0x6c))
        current_make = JUMP_RECOMMENDED;
    char current_rim[256];
    current_rim[0] = 0;
    if (rims && current >= 0 && (unsigned)current < count) rim_name(page, (unsigned)current, current_rim);
    int initial = 0;
    for (unsigned i = 0; i < entry_count; ++i) {
        if (parent_sort) {
            if (group &&
                same_wide(group, *(const wchar_t **)((unsigned char *)entries[i].group_label + 0x28))) {
                initial = (int)i;
                break;
            }
            continue;
        }
        if ((rims && text_equal_ignore_case(entries[i].rim_name, current_rim)) ||
            (!rims && entries[i].make == current_make)) {
            initial = (int)i;
            break;
        }
    }
    parent_rims = rims;
    parent_category = rims ? *(int *)((unsigned char *)page + 0x500) : 0;
    parent_collection = rims ? rim_collection(page) : *(void **)((unsigned char *)page + 0x428);
    parent_page = page;
    parent_behavior = *(void **)((unsigned char *)page + 0x310);
    dialog = ((void *(*)(void *))(image + 0xce2ca0))(page);
    if (!dialog) {
        clear_picker();
        return;
    }
    // PopupMenu's native initialize routine consumes this field after the XAML
    // Menu has been constructed. Set it before assigning the collection.
    *(int *)((unsigned char *)dialog + 0x4b0) = initial;
    void **title = (void **)((unsigned char *)dialog + 0x460);
    void **body = (void **)((unsigned char *)dialog + 0x468);
    release_ui(*title);
    release_ui(*body);
    *title = *body = NULL;
    ((void **(*)(void **, const wchar_t *))(image + 0x13fe8e0))(
        title, jump_heading(fh2_localized_text(image), parent_sort));
    ((void (*)(void *, void *))(image + 0xe1b5a0))(dialog, (unsigned char *)buttons + 0x38);
    ((void (*)(void *, void *))(image + 0xcf9c60))(dialog, &properties[0]);
    ((void (*)(void *, int))(image + 0xdd8820))(dialog, 6);
    NativeFunction function = {{callback_vtable, page, dialog}, NULL};
    function.target = &function.storage;
    ((void (*)(void *, int, NativeFunction *, unsigned char))(image + 0xdd8340))(dialog, 0, &function, 1);
    log_append_value("MANUFACTURERS: native tile picker entries", entry_count);
}

static void finish_picker(void *page) {
    if (parent_page != page) {
        return;
    }
    if (*(void **)((unsigned char *)page + 0x310) != parent_behavior) {
        clear_picker();
        return;
    }
    if (*(void **)((unsigned char *)page + 0x2a0)) {
        return;
    }
    if (parent_rims) {
        if (!is_rim_page(page) || rim_collection(page) != parent_collection ||
            *(int *)((unsigned char *)page + 0x500) != parent_category) {
            clear_picker();
            return;
        }
        if (pending_make && ready(page)) {
            for (unsigned i = 0; i < entry_count; ++i)
                if (entries[i].make == pending_make) {
                    char name[256];
                    unsigned target = entries[i].rim_index;
                    if (target < rim_count(page) && rim_name(page, target, name) &&
                        text_equal_ignore_case(name, entries[i].rim_name)) {
                        void *selector = page_selector(page), *boxed = NULL, *selected = NULL;
                        int index = (int)target;
                        ((void **(*)(void **, const int *))(image + 0x336a10))(&boxed, &index);
                        if (boxed && selector) {
                            ((void (*)(void *, void *, void *))(image + 0x15f8a70))(
                                selector, *(void **)(image + 0x36d1dd8), boxed);
                            ((void **(*)(void *, void **))(image + 0xe25a80))(selector, &selected);
                            if (selected) ((void (*)(void *, void *))(image + 0x14232f0))(selector, selected);
                        }
                        release_ui(selected);
                        release_ui(boxed);
                    }
                    break;
                }
        }
        clear_picker();
        return;
    }
    if (pending_make && car_sort(page) == parent_sort && ready(page) &&
        parent_collection == *(void **)((unsigned char *)page + 0x428)) {
        unsigned count = 0, target = 0;
        void *selected = NULL;
        if (pending_make == JUMP_RECOMMENDED) {
            void *first = car_at(page, 0, &count);
            if (has_recommendations(page, first)) selected = first;
        } else if (parent_sort) {
            target = (unsigned)pending_make - 1;
            void *car = car_at(page, target, &count);
            for (unsigned j = 0; j < entry_count; ++j)
                if (entries[j].make == pending_make && entries[j].car == car) selected = car;
        } else
            for (unsigned i = 0;; ++i) {
                void *car = car_at(page, i, &count);
                if (i >= count || count > 32768) {
                    break;
                }
                if (make_id(car) != pending_make) {
                    continue;
                }
                // Native IsRecommended getter c2b4d0 reads the per-entry byte at
                // +6c. This is separate from the shared car/database identity:
                // only its recommended carousel copy must be skipped.
                if (recommended_row(page, car)) {
                    continue;
                }
                if (!selected || !car_int(car, "IsCurrent")) {
                    selected = car;
                    target = i;
                }
                if (!car_int(car, "IsCurrent")) {
                    break;
                }
            }
        void *selector = *(void **)((unsigned char *)page + 0xa08), *boxed = NULL;
        if (selected && selector) {
            int index = (int)target;
            ((void **(*)(void **, const int *))(image + 0x336a10))(&boxed, &index);
            if (boxed) {
                ((void (*)(void *, void *, void *))(image + 0x15f8a70))(selector,
                                                                        *(void **)(image + 0x36d1dd8), boxed);
                ((void (*)(void *, int))(image + 0x140caf0))(selector, index);
                ((void (*)(void *, void *))(image + 0x14232f0))(selector, selected);
                log_append_value("MANUFACTURERS: jumped to visible car index", index);
            }
            release_ui(boxed);
        }
    }
    clear_picker();
}

static void prompt(void *page, int rims, int show) {
    void *panel = ((void *(*)(void *))(image + 0xced910))(page), *label = NULL;
    if (!panel) {
        return;
    }
    const LocalizedText *strings = fh2_localized_text(image);
    const wchar_t *heading = jump_heading(strings, rims ? 0 : car_sort(page));
    int key = rims ? 3 : 5; // Native footer IDs: Y / View.
    void *button = ((void *(*)(void *, int))(image + 0xb2aae0))(panel, key);
    if (button) {
        void *attached = NULL, *description = NULL;
        ((void **(*)(void *, void **, void *))(image + 0x15e0f10))(button, &attached,
                                                                   *(void **)(image + 0x34e2ce8));
        int xaml = attached && *((unsigned char *)attached + 0x28);
        release_ui(attached);
        void *property = xaml ? ((void *(*)(int))(image + 0xb2e040))(key) : *(void **)(image + 0x34e2c18);
        ((void **(*)(void *, void **, void *))(image + 0x15e0f10))(xaml ? panel : button, &description,
                                                                   property);
        const wchar_t *text = description ? *(const wchar_t **)((unsigned char *)description + 0x28) : NULL;
        int visible = text && *text;
        int matches = visible && same_wide(text, heading);
        int own = matches;
        if (visible && !matches && !rims)
            for (unsigned i = 0; i <= 6 && !own; ++i)
                own = same_wide(text, jump_heading(strings, i));
        release_ui(description);
        if (show && matches) {
            jump_footer_last(((void *(*)(void *))(image + 0x14a8e60))(panel), button, release_ui);
            return;
        }
        if (visible && !rims && !own) return;
        if (own) ((void (*)(void *, int))(image + 0xb5f0a0))(panel, key);
    }
    if (!show) return;
    ((void **(*)(void **, const wchar_t *))(image + 0x13fe8e0))(&label, heading);
    // Native AddHelpButton consumes this reference, without clearing the pointer.
    if (label) {
        ((void (*)(void *, int, void **))(image + 0xb00010))(panel, key, &label);
        if (button)
            jump_footer_last(((void *(*)(void *))(image + 0x14a8e60))(panel),
                             ((void *(*)(void *, int))(image + 0xb2aae0))(panel, key), release_ui);
    }
}

static void read_input(unsigned index, void *page, int initialize) {
    void *controller = NULL;
    unsigned short buttons_down = 0;
    GameAction action = is_rim_page(page) ? BIND_RIM_MANUFACTURER_JUMP : BIND_MANUFACTURER_JUMP;
    int available = autodrive_game_buttons(&controller, &buttons_down) == 0 || binding_keyboard(action);
    int pressed = !available || !autodrive_game_window_focused() || binding_down(action, buttons_down);
    PageInput *input = &inputs[index];
    if (!initialize && input->page == page && input->controller == controller && !input->pressed && pressed &&
        available && autodrive_game_window_focused()) {
        show_picker(page);
    }
    *input = (PageInput){page, controller, pressed};
}

static void refresh_car_jump(void *page, unsigned index, int initializing) {
    PageInput *input = inputs + index;
    if (car_sort(page) > 6) {
        if (initializing || input->page == page) {
            prompt(page, 0, 0);
            *input = (PageInput){0};
        }
        return;
    }
    if (initializing || ready(page)) prompt(page, 0, 1);
    // Sample held buttons on re-entry so changing sort cannot open the picker.
    read_input(index, page, initializing || input->page != page);
}

static unsigned car_page_index(void *page) {
    for (unsigned i = 0; i < ARRAY_COUNT(car_pages); ++i) {
        if (*(void **)page == image + car_pages[i].type) {
            return i;
        }
    }
    return ARRAY_COUNT(car_pages);
}

// Buy and DestinationBuy use the standard Autoshow initializer. Native
// cb4f80 consumes +422 on first population (during init or a later update)
// and after a refresh. Skip the recommendation pass before it moves cars.
static void apply_autoshow_options(void *page, unsigned index) {
    unsigned type = car_pages[index].type;
    if (autoshow_type(type) && !video_setting_get(RECOMMENDED_CARS)) *((unsigned char *)page + 0x422) = 0;
}

static void initialize_car(void *page) {
    unsigned index = car_page_index(page);
    if (index == ARRAY_COUNT(car_pages)) return;
    if (car_pages[index].type == 0x2d6cb90) {
        garage_favorites_enter();
        speed_zone_car_selection(page);
    }
    apply_autoshow_options(page, index);
    clear_picker();
    ((Action)(image + car_pages[index].initialize))(page);
    refresh_car_jump(page, index, 1);
}

static void update_car(void *page) {
    unsigned index = car_page_index(page);
    if (index >= ARRAY_COUNT(car_pages)) return;
    apply_autoshow_options(page, index);
    ((Action)(image + 0xcae2d0))(page);
    finish_picker(page);
    refresh_car_jump(page, index, 0);
}

static void initialize_parts(void *page) {
    ((Action)(image + 0xec2af0))(page);
    if (is_rim_page(page)) {
        clear_picker();
        read_input(RIM_INPUT_INDEX, page, 1);
        prompt(page, 1, 1);
    }
}
static void update_parts(void *page) {
    ((Action)(image + 0xec7170))(page);
    finish_picker(page);
    if (is_rim_page(page)) {
        if (ready(page)) prompt(page, 1, 1);
        read_input(RIM_INPUT_INDEX, page, 0);
    }
}
// Route the rim-specific binding before native Scene input; View stays native.
int manufacturer_jump_menu_key(void *root, unsigned char up) {
    if (up || !is_rim_page(root) || !ready(root) || !autodrive_game_window_focused()) return 0;
    void *controller = NULL;
    unsigned short down = 0;
    if (autodrive_game_buttons(&controller, &down) != 0 && !binding_keyboard(BIND_RIM_MANUFACTURER_JUMP))
        return 0;
    if (!binding_down(BIND_RIM_MANUFACTURER_JUMP, down)) return 0;
    show_picker(root);
    return parent_page == root && dialog != NULL;
}

#include "fh2/manufacturer_jump_xaml.h"

_Static_assert(MANUFACTURER_JUMP_PATCH_COUNT == ARRAY_COUNT(car_pages) * 2 + 7,
               "Register every manufacturer page patch");
PatchDefinition manufacturer_jump_hook_patches[MANUFACTURER_JUMP_PATCH_COUNT];
static unsigned char originals[MANUFACTURER_JUMP_PATCH_COUNT][12];
static unsigned char replacements[MANUFACTURER_JUMP_PATCH_COUNT][12];
static const unsigned char *accepted[MANUFACTURER_JUMP_PATCH_COUNT][2];

static void prepare_hook(unsigned index, unsigned slot, unsigned native, uintptr_t callback) {
    uintptr_t target = (uintptr_t)(image + native);
    memory_copy(originals[index], &target, 8);
    memory_copy(replacements[index], &callback, 8);
    accepted[index][0] = originals[index];
    accepted[index][1] = replacements[index];
    manufacturer_jump_hook_patches[index] = (PatchDefinition){slot,
                                                              0,
                                                              8,
                                                              GROUP_VIDEO_OPTIONS,
                                                              "manufacturer_jump",
                                                              originals[index],
                                                              replacements[index],
                                                              replacements[index],
                                                              accepted[index],
                                                              2};
}

#include "shared/recommended_rows.h"
static void recommend_autoshow(void *list) {
    catalog_recommend(list, list, (Action)(image + 0xb003d0), image + 0x2daf738,
                      (CatalogFactory)(image + 0x907d30), 0x58, release_ui);
}
void manufacturer_jump_prepare_hooks(unsigned char *base) {
    if (image && image != base) {
        clear_picker();
        registered = 0;
    }
    image = base;
    unsigned index = 0;
    for (unsigned i = 0; i < ARRAY_COUNT(car_pages); ++i) {
        prepare_hook(index++, car_pages[i].type + 0x488, car_pages[i].initialize, (uintptr_t)initialize_car);
        prepare_hook(index++, car_pages[i].type + 0x4c8, 0xcae2d0, (uintptr_t)update_car);
    }
    prepare_hook(index++, 0x2ec9008, 0x1417e20, (uintptr_t)grid_key_down);
    prepare_hook(index++, 0x2d82560, 0xec2af0, (uintptr_t)initialize_parts);
    prepare_hook(index++, 0x2e5ede0, 0xec2af0, (uintptr_t)initialize_parts);
    prepare_hook(index++, 0x2d825a0, 0xec7170, (uintptr_t)update_parts);
    prepare_hook(index++, 0x2e5ee20, 0xec7170, (uintptr_t)update_parts);
    // Only the Autoshow caller uses this relay. Other lists retain native behavior.
    unsigned slot = 0x200402, at = 0xcb2919;
    prepare_hook(index, slot, 0, 0);
    manufacturer_jump_hook_patches[index].size = 12;
    for (unsigned j = 0; j < 12; ++j)
        originals[index][j] = 0xcc;
    uintptr_t fn = (uintptr_t)recommend_autoshow;
    memory_copy(replacements[index], "\x48\xb8", 2);
    memory_copy(replacements[index] + 2, &fn, 8);
    memory_copy(replacements[index] + 10, "\xff\xe0", 2);
    ++index;
    prepare_hook(index, at, 0, 0);
    manufacturer_jump_hook_patches[index].size = 5;
    originals[index][0] = replacements[index][0] = 0xe8;
    unsigned from = 0xb003d0 - at - 5, to = slot - at - 5;
    memory_copy(originals[index] + 1, &from, 4);
    memory_copy(replacements[index] + 1, &to, 4);
}
#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) void Fh2TestManufacturerOpen(void *page) {
    show_picker(page);
}

__declspec(dllexport) void Fh2TestManufacturerFinish(void *page) {
    finish_picker(page);
}

__declspec(dllexport) NativeProperty *Fh2TestManufacturerProperty(unsigned i) {
    return i < ARRAY_COUNT(properties) ? &properties[i] : NULL;
}

__declspec(dllexport) void Fh2TestManufacturerReset(void) {
    clear_picker();
}
#endif
