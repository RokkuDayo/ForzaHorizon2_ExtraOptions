#include "shared/favorites.h"
#include "shared/ingame.h"
#include "shared/support.h"
#include "shared/logging.h"

static SRWLOCK lock = SRWLOCK_INIT;
static wchar_t ini_path[PATH_CAPACITY];
static FavoriteCar *cars;
static unsigned count, capacity;
static int enabled_at_startup = 1;

int favorites_enabled(void) {
    return enabled_at_startup;
}

static int reserve(unsigned n) {
    if (n <= capacity) return 1;
    if (n > 65536) return 0;
    unsigned size = 32;
    while (size < n)
        size *= 2;
    FavoriteCar *p = HeapAlloc(GetProcessHeap(), 0, size * sizeof(*p));
    if (!p) return 0;
    if (cars) {
        memory_copy(p, cars, count * sizeof(*p));
        HeapFree(GetProcessHeap(), 0, cars);
    }
    cars = p;
    capacity = size;
    return 1;
}

static int before(FavoriteCar a, FavoriteCar b) {
    return a.slot == b.slot ? a.id < b.id : a.slot < b.slot;
}

static unsigned locate(FavoriteCar key) {
    unsigned lo = 0, hi = count;
    while (lo < hi) {
        unsigned mid = lo + (hi - lo) / 2;
        if (before(cars[mid], key))
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

static int favorite_row(const char *key, const char *value, void *context) {
    (void)context;
    if (text_equal_ignore_case(key, "FavoritesVersion")) {
        if (value) {
            if (!text_equal_ignore_case(value, "1")) return -1;
        }
        return 1;
    }
    const char *prefix = "favorite.";
    while (*prefix) {
        char c = *key++;
        if (c >= 'A' && c <= 'Z') c += 32;
        if (c != *prefix++) return 0;
    }
    if (!value) return 1;
    FavoriteCar car;
    if (!ini_number(&key, &car.slot) || *key++ != '.' || !ini_number(&key, &car.id) || *key ||
        !ini_number(&value, &car.model) || *value || !car.id || !car.model || !reserve(count + 1))
        return -1;
    unsigned i = locate(car);
    if (i < count && !before(car, cars[i])) return -1;
    for (unsigned j = count; j > i; --j)
        cars[j] = cars[j - 1];
    cars[i] = car;
    ++count;
    return 1;
}
static int write_cars(IniOutput *out, void *unused) {
    (void)unused;
    if (!ini_string(out, "FavoritesVersion=1\r\n")) return 0;
    for (unsigned i = 0; i < count; ++i) {
        if (!ini_string(out, "Favorite.") || !ini_uint(out, cars[i].slot) || !ini_string(out, ".") ||
            !ini_uint(out, cars[i].id) || !ini_string(out, "=") || !ini_uint(out, cars[i].model) ||
            !ini_string(out, "\r\n"))
            return 0;
    }
    return 1;
}
static int persist(void) {
    return favorites_section(ini_path, favorite_row, write_cars, NULL, NULL);
}
void favorites_open_ini(const wchar_t *directory, const wchar_t *ini) {
    AcquireSRWLockExclusive(&lock);
    int mixed = 0;
    count = 0;
    ini_path[0] = 0;
    int valid_path = directory && path_join(ini_path, directory, ini);
    enabled_at_startup = !valid_path || GetPrivateProfileIntW(L"Favorites", L"Enabled", 1, ini_path) != 0;
    if (!enabled_at_startup) {
        ini_path[0] = 0;
        ReleaseSRWLockExclusive(&lock);
        return;
    }
    if (!valid_path || !favorites_section(ini_path, favorite_row, NULL, NULL, &mixed)) {
        count = 0;
        ini_path[0] = 0;
        log_append("FAVORITES: invalid INI entries. Files retained.\r\n");
    } else if (mixed && !persist()) {
        log_append("FAVORITES: could not move entries into [Favorites].\r\n");
    }
    ReleaseSRWLockExclusive(&lock);
}

int favorites_contains(FavoriteCar car) {
    AcquireSRWLockShared(&lock);
    unsigned i = locate(car);
    int found = i < count && !before(car, cars[i]) && car.model == cars[i].model;
    ReleaseSRWLockShared(&lock);
    return found;
}

int favorites_set(FavoriteCar car, int enabled) {
    if (!car.id || (enabled && !car.model)) return 0;
    AcquireSRWLockExclusive(&lock);
    int changed = 0;
    unsigned i = locate(car);
    int exists = i < count && !before(car, cars[i]);
    if (!ini_path[0]) goto done;
    if (enabled) {
        if (!exists) {
            if (count == capacity && !reserve(capacity ? capacity * 2 : 32)) goto done;
            for (unsigned j = count; j > i; --j)
                cars[j] = cars[j - 1];
            ++count;
        }
        cars[i] = car;
    } else {
        if (!exists || (car.model && car.model != cars[i].model)) goto done;
        for (unsigned j = i + 1; j < count; ++j)
            cars[j - 1] = cars[j];
        --count;
    }
    changed = 1;
    if (!persist()) log_append("FAVORITES: save failed, changes active in memory.\r\n");
done:
    ReleaseSRWLockExclusive(&lock);
    return changed;
}
