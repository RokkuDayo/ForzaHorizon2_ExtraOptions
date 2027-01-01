#include "fh2/garage_favorites.h"
#include "shared/favorites.h"
#include "shared/localization.h"
#include "shared/support.h"

typedef unsigned char Byte;
typedef void (*Action)(void *);
static Byte *game;
// The native garage manager owns its SQL table name at +0x10.
// Use the same profile slot for a deletion even if another page is active.
static unsigned active_slot;
static unsigned garage_slot(Byte *manager) {
    if (!manager) return 0;
    Byte *s = manager + 0x10;
    size_t n = *(size_t *)(s + 16);
    const char *name = *(size_t *)(s + 24) < 16 ? (char *)s : *(char **)s;
    if (n >= 9 && name && memory_equal(name, "Profile", 7) && name[8] == '_' && name[7] >= '0' &&
        name[7] <= '9')
        return (unsigned)(name[7] - '0');
    return 0;
}

void garage_favorites_enter(void) {
    if (!favorites_enabled()) return;
    active_slot = garage_slot(((Byte * (*)(void))(game + 0xced510))());
}

static const char column[] = "EOGarageFavorite";
enum { FAVORITE_ACTION = 0x454f };
typedef struct {
    void **vt;
    Byte header[0x20];
    void *getter, *setter, *unused;
    const char *name;
    void *type;
    uint64_t flags;
} Property;
static Property star;
static struct {
    Property *property;
    void *next;
} link;

static int field(void *row, const char *name) {
    return ((int (*)(void *, const char *))(*(void ***)row)[7])(row, name);
}

// Only real garage records carry per-copy IDs. The Autoshow and its
// synthetic entries share the same carousel template.
static int garage_record(Byte *row) {
    if (!row || *(Byte **)row != game + 0x2daf738) return 0;
    Byte *source = *(Byte **)(row + 0x40);
    if (!source) return 0;
    Byte *type = *(Byte **)source;
    // Both the regular and career queries read Garage.* from the player's
    // garage. Other CarRecord sources can reuse the same numeric IDs.
    return type == game + 0x2dafcb0 || type == game + 0x2dd2840;
}

static FavoriteCar key(Byte *row) {
    if (!garage_record(row)) return (FavoriteCar){0};
    return (FavoriteCar){active_slot, (unsigned)field(row, "Id"), (unsigned)field(row, "ModelId")};
}

// Test the actual eligible rows once during native filter construction.
// A Buy Car shortcut or rental can precede the first owned car.
static int has_garage_cars(Byte *page) {
    Byte *collection = *(Byte **)(page + 0x428);
    Byte *storage = collection ? *(Byte **)(collection + 0x50) : NULL;
    unsigned count = storage ? *(unsigned *)(storage + 0x30) : 0;
    if (!count || count > 32768) return 0;
    Byte *array = *(Byte **)(storage + 0x28);
    Byte **items = array ? *(Byte ***)(array + 0x28) : NULL;
    if (!items) return 0;
    for (unsigned i = 0; i < count; ++i)
        if (garage_record(items[i])) return 1;
    return 0;
}

static void **read_star(void **out, Property *property, void *row) {
    (void)property;
    FavoriteCar car = key(row);
    Byte value = car.id && favorites_contains(car);
    return ((void **(*)(void **, Byte *))(game + 0x4702f0))(out, &value);
}

size_t garage_star(const char *text, size_t length, char *out, size_t capacity) {
    if (!favorites_enabled()) return 0;
    const char *at = text_find_unique(
        text, length, "<local:FZMaterial ImageSource=\"/ForzaUI;component/Textures/Anthem/A_Garage.png\"");
    static const char icon[] =
        "<local:FZMaterial ImageSource=\"/ForzaUI;component/Textures/Anthem/A_Star.png\" "
        "Style=\"{StaticResource A_Style_FZMaterial_CarSelectCarouselItem_StatusIcon}\" "
        "Visibility=\"{Binding EOGarageFavorite, Converter={StaticResource A_FZBooleanToVisibilityConverter}, FallbackValue={x:Static Visibility.Collapsed}}\" />";
    if (!at || !game || length + sizeof(icon) > capacity) return 0;
    if (!link.property) {
        ((void (*)(void))(game + 0xc348b0))();
        Property *base = ((Property * (*)(void))(game + 0xc483a0))();
        if (!base) return 0;
        ((Action)(game + 0x143eb80))(&star);
        star.vt = base->vt;
        memory_copy((Byte *)&star + 0x28, (Byte *)base + 0x28, 0x30);
        star.name = column;
        star.getter = (void *)read_star;
        star.setter = NULL;
        link.property = &star;
        ((void (*)(void *, void *))(game + 0x155ee30))(game + 0x3501660, &link);
    }
    size_t offset = at - text;
    memory_copy(out, text, offset);
    memory_copy(out + offset, icon, sizeof(icon) - 1);
    memory_copy(out + offset + sizeof(icon) - 1, at, length - offset);
    out[length + sizeof(icon) - 1] = 0;
    return length + sizeof(icon) - 1;
}

static void *literal(const wchar_t *s) {
    void *value = NULL;
    // Filter rows and popup actions retain native localized strings via
    // vtable +0x10. A boxed AVUI string has a different interface there.
    ((void **(*)(void **, const wchar_t *, int))(game + 0x291780))(&value, s, -1);
    return value;
}

static void release(void *s) {
    if (s) ((Action)(*(void ***)s)[3])(s);
}

// Called once after the standard actions have been assembled.
static void *menu(void *out, Byte *list, void *row) {
    FavoriteCar car = key(row);
    if (car.id && car.model) {
        const LocalizedText *text = fh2_localized_text(game);
        wchar_t upper[128];
        const wchar_t *action_text = favorites_contains(car) ? text->favorite_remove : text->favorite_add;
        void *label = literal(localized_upper(action_text, upper, 128));
        if (label) {
            int action = FAVORITE_ACTION;
            void *item = NULL;
            ((void **(*)(void **, int *, void **))(game + 0xcbe780))(&item, &action, &label);
            release(label);
            if (item) {
                ((void (*)(void *, int, void *))(*(void ***)list)[8])(list, 0, item);
                if (!InterlockedDecrement((volatile LONG *)((Byte *)item + 0x10)))
                    ((Action)(game + 0x257730))(item);
            }
        }
    }
    return ((void *(*)(void *))(game + 0x123ae10))(out);
}

typedef struct {
    void *label;
    int category;
    Byte hidden, checked, pad[2];
    const char *name;
    int value;
} Filter;
typedef struct {
    Filter *first, *end, *limit;
} Filters;
typedef struct {
    Byte *page, *available;
} Context;
_Static_assert(sizeof(Filter) == 32, "FH2 filter layout");

static void filters(Filters *rows, void *unused, Context *ctx) {
    (void)unused;
    ((void (*)(Filter *, Filter *, Context *))(game + 0xc967a0))(rows->first, rows->end, ctx);
    if (!has_garage_cars(ctx->page)) return;
    garage_favorites_enter();
    Filter f = {
        .label = literal(fh2_localized_text(game)->favorites), .category = 3, .name = column, .value = 1};
    if (!f.label) return;
    ((void (*)(Filters *, Filter *))(game + 0xdf06c0))(rows, &f);
    release(f.label);
    // Keep the general filters together, ahead of class and manufacturer.
    Filter *last = rows->end - 1;
    if (last->name == column) {
        Filter saved = *last;
        Filter *at = rows->first;
        while (at < last && at->category == 3)
            ++at;
        for (Filter *p = last; p > at; --p)
            *p = p[-1];
        *at = saved;
    }
    *ctx->available = 1;
}

static int filter_value(void *row, const char *name) {
    if (name == column) return favorites_contains(key(row));
    return field(row, name);
}

static void select_action(Byte *page, int action, void *row) {
    if (action != FAVORITE_ACTION) {
        ((void (*)(void *, int, void *))(game + 0xccc370))(page, action, row);
        return;
    }
    FavoriteCar car = key(row);
    if (!car.id || !favorites_set(car, !favorites_contains(car))) return;
    if (link.property) ((void (*)(void *, Property *))(game + 0xbc8210))(row, &star);
    Filters *rows = *(Filters **)(page + 0xa28);
    if (!rows) return;
    for (Filter *f = rows->first; f != rows->end; ++f) {
        if (f->name != column || !f->checked) continue;
        // Leaving an empty carousel would also remove access to its actions.
        Byte *collection = *(Byte **)(page + 0x428);
        Byte *storage = collection ? *(Byte **)(collection + 0x50) : NULL;
        if (!storage) return;
        unsigned count = *(unsigned *)(storage + 0x30);
        if (count <= 1) f->checked = 0;
        // Like native Remove Car, select a surviving neighbor before the
        // collection change invalidates the selected record and its preview.
        if (count > 1 && *(void **)(page + 0xa08)) {
            int current = ((int (*)(void *))(game + 0xca2900))(page);
            int neighbor = current > 0 ? current - 1 : 1;
            if ((unsigned)neighbor >= count) neighbor = (int)count - 1;
            ((void (*)(void *, int))(game + 0xcb2ab0))(page, neighbor);
        }
        // Use the same predicate and disposal path as returning from Filter.
        void *predicate[4] = {0};
        ((void *(*)(void *, void *))(game + 0xdb7720))(rows, predicate);
        ((void (*)(void *, void *))(game + 0x140c670))(*(void **)(page + 0x428), predicate);
        void *p = predicate[3];
        if (p) ((void (*)(void *, Byte))(*(void ***)p)[4])(p, p != predicate);
        // Recheck after filtering, including when the last favorite restores
        // the full list. Index 1 can become 0 when the first car disappears.
        collection = *(Byte **)(page + 0x428);
        storage = collection ? *(Byte **)(collection + 0x50) : NULL;
        count = storage ? *(unsigned *)(storage + 0x30) : 0;
        if (count && *(void **)(page + 0xa08)) {
            int current = ((int (*)(void *))(game + 0xca2900))(page);
            if ((unsigned)current >= count)
                ((void (*)(void *, int))(game + 0xcb2ab0))(page, current < 0 ? 0 : (int)count - 1);
        }
        break;
    }
}

static uintptr_t remove_car(void *garage, unsigned id) {
    unsigned slot = garage_slot(garage);
    uintptr_t result = ((uintptr_t (*)(void *, unsigned))(game + 0x2f0870))(garage, id);
    favorites_set((FavoriteCar){slot, id, 0}, 0);
    return result;
}

// Checked rel32 sites. The menu bridge forwards the live list (RBX)
// and selected CarRecord (R14) alongside the original output argument.
PatchDefinition garage_favorite_patches[13];
static Byte old[13][20], code[13][20];
static const Byte *accepted[13][2];
static void patch(unsigned i, unsigned rva, unsigned n) {
    accepted[i][0] = old[i];
    accepted[i][1] = code[i];
    garage_favorite_patches[i] = (PatchDefinition){
        rva, 0, n, GROUP_FAVORITES, "garage_favorites", old[i], code[i], code[i], accepted[i], 2};
}

void garage_favorites_prepare(Byte *base) {
    game = base;
    static const unsigned caves[] = {0x7e44b, 0xc72df0, 0xc72c90, 0xc72be0, 0xc72b30};
    uintptr_t callbacks[] = {(uintptr_t)menu, (uintptr_t)select_action, (uintptr_t)filters,
                             (uintptr_t)filter_value, (uintptr_t)remove_car};
    for (unsigned i = 0; i < 5; ++i) {
        unsigned k = 0;
        if (!i) {
            static const Byte args[] = {0x48, 0x89, 0xda, 0x4d, 0x89, 0xf0};
            memory_copy(code[i], args, 6);
            k = 6;
        }
        code[i][k++] = 0x48;
        code[i][k++] = 0xb8;
        memory_copy(code[i] + k, &callbacks[i], 8);
        k += 8;
        code[i][k++] = 0xff;
        code[i][k++] = 0xe0;
        for (unsigned j = 0; j < k; ++j)
            old[i][j] = 0xcc;
        patch(i, caves[i], k);
    }
    static const struct {
        unsigned site, size, bridge;
        Byte bytes[13];
    } sites[] = {
        {0xccf848, 5, 0, {0xe8, 0xc3, 0xb5, 0x56, 0}},
        {0xcc354b, 5, 1, {0xe8, 0x20, 0x8e, 0, 0}},
        {0xca5dcd, 12, 2, {0x48, 0x8b, 0x51, 8, 0x48, 0x8b, 9, 0xe8, 0xc7, 9, 0xff, 0xff}},
        {0xdb1150, 13, 3, {0x48, 0x8b, 6, 0x48, 0x8b, 0x53, 0x20, 0x48, 0x8b, 0xce, 0xff, 0x50, 0x38}},
        {0x2f409f, 5, 4, {0xe8, 0xcc, 0xc7, 0xff, 0xff}},
        {0x32610c, 5, 4, {0xe8, 0x5f, 0xa7, 0xfc, 0xff}},
        {0x560f9a, 5, 4, {0xe8, 0xd1, 0xf8, 0xd8, 0xff}},
        {0x9ee252, 5, 4, {0xe8, 0x19, 0x26, 0x90, 0xff}},
    };
    for (unsigned j = 0; j < ARRAY_COUNT(sites); ++j) {
        unsigned i = 5 + j, n = sites[j].size, rva = sites[j].site;
        memory_copy(old[i], sites[j].bytes, n);
        for (unsigned k = 0; k < n - 5; ++k)
            code[i][k] = 0x90;
        if (sites[j].bridge == 3) memory_copy(code[i] + 1, old[i] + 3, 7);
        code[i][n - 5] = 0xe8;
        int32_t rel = (int32_t)(caves[sites[j].bridge] - rva - n);
        memory_copy(code[i] + n - 4, &rel, 4);
        patch(i, rva, n);
    }
}
