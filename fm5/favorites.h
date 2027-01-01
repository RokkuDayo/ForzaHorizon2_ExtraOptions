#pragma once
#include "shared/favorites.h"

// Included by manufacturer.c to share the native selector and binding helpers.
static unsigned favorite_slot;
static unsigned profile_number(const unsigned char *s) {
    const char *name = *(const size_t *)(s + 24) >= 16 ? *(const char *const *)s : (const char *)s;
    if (*(const size_t *)(s + 16) >= 9 && name && memory_equal(name, "Profile", 7) && name[7] >= '0' &&
        name[7] <= '9' && name[8] == '_')
        return name[7] - '0';
    return 0;
}
static void *favorite_query(void *db, void *out, const char *key, const unsigned char *manager) {
    favorite_slot = profile_number(manager + 0x30);
    return ((void *(*)(void *, void *, const char *))(image + 0x1a1570))(db, out, key);
}
static uintptr_t favorite_delete(unsigned char *manager, unsigned id) {
    unsigned slot = profile_number(manager + 0x10);
    uintptr_t result = ((uintptr_t (*)(void *, unsigned))(image + 0x1d67d0))(manager, id);
    favorites_set((FavoriteCar){slot, id, 0}, 0);
    return result;
}
static int favorite_field(void *row, const char *name) {
    return ((int (*)(void *, const char *))(*(void ***)row)[7])(row, name);
}
static FavoriteCar favorite_key(void *row) {
    // Only garage query rows have copy IDs. Skip fake tiles and catalog rows.
    if (row && *(void **)row == image + 0x2235728) {
        void **source = *(void ***)((unsigned char *)row + 0x40);
        if (source && *source == image + 0x223a210)
            return (FavoriteCar){favorite_slot, (unsigned)favorite_field(row, "Id"),
                                 (unsigned)favorite_field(row, "ModelId")};
    }
    return (FavoriteCar){0};
}
static Property star;
static Link star_link;
static void **get_star(void **out, Property *property, void *row) {
    (void)property;
    FavoriteCar car = favorite_key(row);
    unsigned char on = car.id && favorites_contains(car);
    return ((void **(*)(void **, const unsigned char *))(image + 0x296a50))(out, &on);
}
static int register_star(void) {
    if (star_link.property) return 1;
    ((void (*)(void))(image + 0x2b3fd0))();
    Property *base = ((Property * (*)(void))(image + 0x2b3230))();
    if (!base) return 0;
    ((void (*)(void *))(image + 0x9045f0))(&star);
    star.vtable = base->vtable;
    memory_copy((unsigned char *)&star + 0x28, (unsigned char *)base + 0x28, 0x30);
    star.getter = (void *)get_star;
    star.setter = NULL;
    star.name = "EoFavorite";
    Link **head = (Link **)(image + 0x245ec90 + 0x40);
    star_link = (Link){&star, *head};
    *head = &star_link;
    return 1;
}

typedef struct {
    const char *name;
    int value;
    unsigned char locked, checked, pad[2];
} FavoriteFilter;
typedef struct {
    FavoriteFilter *first, *end, *limit;
} FavoriteFilters;
static const char favorite_column[] = "EoFavorite";
static FavoriteFilter *favorite_filter(FavoriteFilters *rows) {
    if (rows)
        for (FavoriteFilter *f = rows->first; f != rows->end; ++f)
            if (f->name == favorite_column) return f;
    return NULL;
}
static int favorite_predicate(void *row, const char *name) {
    if (name != favorite_column) return favorite_field(row, name);
    return favorites_contains(favorite_key(row));
}
static void update_favorite_filter(unsigned char *page) {
    FavoriteFilters *rows = *(FavoriteFilters **)(page + 0x968);
    if (!rows) return;
    FavoriteFilter *f = favorite_filter(rows);
    int available = 0;
    // Buy Cars and initial purchase can include owned models, but never garage copies.
    int purchase = page_kind(page) == 1;
    for (unsigned i = 0, count = 0; !purchase; ++i) {
        void *row = car_at(page, i, &count);
        if (i >= count || count > 32768) break;
        FavoriteCar key = favorite_key(row);
        if (!key.id) continue;
        if (favorites_contains(key)) {
            available = 1;
            break;
        }
    }
    // The shared filter template can leave an unresolved visibility binding visible.
    // Supply a locked, unchecked row even when the selector has no garage source.
    if (!f) {
        if (rows->end == rows->limit) ((void (*)(void *))(image + 0x15d090))(rows);
        f = rows->end++;
        *f = (FavoriteFilter){.name = favorite_column, .value = 1};
    }
    if (purchase) f->checked = 0;
    f->locked = !available && !f->checked;
}
static void favorite_filters(unsigned char *page) {
    ((void (*)(void *))(image + 0x300180))(page);
    update_favorite_filter(page);
}
enum { FAVORITE_ACTION = 0x454f };
static void favorite_menu(void *popup, void *items, void *row) {
    FavoriteCar car = favorite_key(row);
    if (car.id && car.model) {
        void *label = NULL, *item = NULL;
        int action = FAVORITE_ACTION;
        const LocalizedText *t = jump_strings();
        wchar_t upper[128];
        const wchar_t *action_text = favorites_contains(car) ? t->favorite_remove : t->favorite_add;
        sort_text(&label, localized_upper(action_text, upper, 128));
        if (label) {
            ((void **(*)(void **, int *, void **))(image + 0x293540))(&item, &action, &label);
            if (label) ((void (*)(void *))(*(void ***)label)[2])(label);
            if (item) {
                void *list = (unsigned char *)items - 0x38;
                ((void (*)(void *, int, void *))(*(void ***)list)[8])(list, 0, item);
                release(item);
            }
        }
    }
    ((void (*)(void *, void *))(image + 0x442190))(popup, items);
}
static void favorite_action(unsigned char *page, int action, void *row) {
    if (action != FAVORITE_ACTION) {
        ((void (*)(void *, int, void *))(image + 0x3671a0))(page, action, row);
        return;
    }
    FavoriteCar car = favorite_key(row);
    if (!car.id || !car.model) return;
    int remove = favorites_contains(car);
    if (!favorites_set(car, !remove)) return;
    if (star_link.property) ((void (*)(void *, Property *))(image + 0x26e300))(row, &star);
    FavoriteFilter *f = favorite_filter(*(FavoriteFilters **)(page + 0x968));
    if (!remove || !f || !f->checked) return;
    // Move focus off the disappearing row before rebuilding the filtered view.
    int next = -1;
    for (unsigned i = 0, count = 0;; ++i) {
        void *candidate = car_at(page, i, &count);
        if (i >= count || count > 32768) break;
        if (candidate == row && next >= 0) break;
        if (favorites_contains(favorite_key(candidate))) {
            next = (int)i;
            if (i && car_at(page, i - 1, &count) == row) break;
        }
    }
    if (next < 0)
        f->checked = 0;
    else if (selector(page))
        ((void (*)(void *, int))(image + 0x2ae280))(selector(page), next);
    void *owner = page;
    ((void (*)(void **))(image + 0x2fef60))(&owner);
}
// The native filter can leave the selector at -1 when the highlighted
// copy disappears. Resolve against the final sorted view, including other filters.
static void favorite_after_filter(unsigned char *page, int sort) {
    ((void (*)(void *, int))(image + 0x2fec30))(page, sort);
    FavoriteFilter *f = favorite_filter(*(FavoriteFilters **)(page + 0x968));
    if (!f || !f->checked) return;
    void *control = selector(page);
    if (!control) return;
    void *current = selected(control);
    int first = -1;
    for (unsigned i = 0, count = 0;; ++i) {
        void *row = car_at(page, i, &count);
        if (i >= count || count > 32768) break;
        if (row && row == current && favorite_key(row).id) {
            first = -1;
            break;
        }
        if (first < 0 && favorites_contains(favorite_key(row))) first = (int)i;
    }
    release(current);
    if (first >= 0) {
        unsigned count;
        void *target = car_at(page, (unsigned)first, &count);
        if (!target) return;
        ((void (*)(void *, int))(image + 0x2ae280))(control, first);
        ((void (*)(void *, void *))(image + 0x8fd860))(control, target);
    }
}
static unsigned prepare_favorites(Fm5Site *sites) {
    const unsigned slots[] = {0x39a2a0, 0x39a400, 0x39a560, 0x39a6c0, 0x39a820, 0x39a980, 0x39aae0};
    void *hooks[] = {(void *)favorite_menu,        (void *)favorite_action, (void *)favorite_filters,
                     (void *)favorite_predicate,   (void *)favorite_delete, (void *)favorite_query,
                     (void *)favorite_after_filter};
    unsigned n = 0;
    for (unsigned i = 0; i < ARRAY_COUNT(slots); ++i) {
        unsigned prefix = i == 0 ? 4 : i == 5 ? 3 : 0;
        Fm5Site *s = sites + n++;
        *s = (Fm5Site){.rva = slots[i], .size = 12 + prefix};
        for (unsigned j = 0; j < s->size; ++j)
            s->original[j] = 0xcc;
        unsigned char *p = s->replacement;
        if (i == 0) memory_copy(p, "\x4c\x8b\x45\x6f", 4); // r8 = selected record
        if (i == 5) memory_copy(p, "\x49\x89\xe9", 3);     // r9 = garage manager
        p += prefix;
        p[0] = 0x48;
        p[1] = 0xb8;
        memory_copy(p + 2, hooks + i, 8);
        p[10] = 0xff;
        p[11] = 0xe0;
    }
    sites[n++] = sort_call(0x366e95, 0x442190, slots[0]);
    Fm5Site tail = sort_call(0x36704e, 0x3671a0, slots[1]);
    tail.original[0] = tail.replacement[0] = 0xe9;
    sites[n++] = tail;
    sites[n++] = sort_call(0x2fee12, 0x300180, slots[2]);
    Fm5Site read = {.rva = 0x40dfb0,
                    .size = 13,
                    .original = {0x48, 0x8b, 6, 0x48, 0x8b, 0x53, 0x20, 0x48, 0x8b, 0xce, 0xff, 0x50, 0x38},
                    .replacement = {0x90, 0x48, 0x8b, 0x53, 0x20, 0x48, 0x8b, 0xce, 0xe8}};
    unsigned rel = slots[3] - read.rva - read.size;
    memory_copy(read.replacement + 9, &rel, 4);
    sites[n++] = read;
    sites[n++] = sort_call(0x1f2b7b, 0x1d67d0, slots[4]);
    sites[n++] = sort_call(0x367662, 0x1d67d0, slots[4]);
    sites[n++] = sort_call(0x549cd4, 0x1d67d0, slots[4]);
    sites[n++] = sort_call(0x2b58c2, 0x1a1570, slots[5]);
    tail = sort_call(0x2fefcd, 0x2fec30, slots[6]);
    tail.original[0] = tail.replacement[0] = 0xe9;
    sites[n++] = tail;
    return n;
}
