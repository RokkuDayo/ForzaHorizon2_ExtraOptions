#include "fh2ff/fh2ff_internal.h"
#include "shared/addons.h"
#include "shared/addon_database.h"
#include "shared/addon_strings.h"
#include "shared/plugins.h"
#include "fh2/autodrive_game.h"

/* Mods' data in Fast & Furious, as FH2's (docs/MODS.md): database.json merged into the game's database, strings.json
   into its string tables, and the plugins' database and vehicle callbacks. The shared loader does the work
   (shared/addons.c, addon_database.c, addon_strings.c, plugins.c); these are Fast & Furious's sites for it, FH2's
   (24 Nov 2015) code at other addresses:

    - The database: the game's database factory (game+0x10B4880, FH2 0x108E900) is called at game+0xF8B742 (FH2
      0xF65322); while it runs on that thread, its SQLite open (game+0x7D6C0, called at game+0x10B90AE; FH2 0x109312E)
      hands the new connection to addons_merge_database, which replaces it with the merged in-memory copy (each mod
      one transaction; the original gamedbRC.slt untouched). SQLite itself is at FH2's addresses (open 0x7D6C0 ... the
      cache's VFS 0x9FF0 and open_v2 0x7D700: the same library, linked first), so addon_database_bind works as it is;
      the merged database is cached in mods\Cache\fh2ff-db beside the settings ([Mods] DatabaseCache=1).
    - The strings: each string table the game reads (game+0x126CF10, FH2 0x1246F30, called at game+0x126B411; FH2
      0x1245441) goes through the loader's merge (addon_strings_bind_fh2ff: allocation game+0x10B62A0, free
      0x102EF90 / 0x1285570, table ids 0x1263930, the string manager 0x36CC1B0).
    - The plugins' vehicle callback: from the cars' update (ForzaCar's slot game+0x2C9CAB0, FH2 0x2C5CC00, after the
      nitrous feature's), for the player's car, with this game's pad (the controller manager 0x36C6FD8: the slot in
      use +0xB8A8, its raw buttons +0xC0) and "input enabled" as FH2's (a pad in use, the game's window in front, the
      input context's gameplay permission and a driving presentation: 3, 4, 6, 9 or 12). The database callback comes
      with it (plugins here load at the first UI page, after the merge). */

enum {
    FACTORY = 0x10b4880, FACTORY_CALL = 0xf8b742, SQLITE_OPEN = 0x7d6c0, SQLITE_OPEN_CALL = 0x10b90ae,
    READ_TABLE = 0x126cf10, READ_TABLE_CALL = 0x126b411,
    CAR_UPDATE_SLOT = 0x2c9cab0, PLAYER_MANAGER = 0x3515e60, LOCAL_PLAYER = 0x225080, PLAYER_CAR = 0x2e0bb0,
    CONTROLLERS = 0x36c6fd8, CONTROLLERS_VTABLE = 0x2ec25d8, CURRENT_PAD = 0xb8a8, PAD_STRIDE = 0x1480,
    PRESENTATIONS = 0x35b8d08, PRESENTATION = 0xfc09c0
};

typedef struct {
    char data[16];
    size_t length, capacity;
} GameString;
typedef void **(*FactoryFn)(void **, const GameString *, unsigned char, unsigned char, void *);
typedef int (*OpenFn)(const char *, void **);
typedef uintptr_t (*CarUpdateFn)(void *car, float dt, float frame_dt, unsigned frame);

static FactoryFn factory;
static OpenFn sqlite_open;
static CarUpdateFn car_update;
static SRWLOCK database_lock = SRWLOCK_INIT;
static volatile LONG database_thread;
static int captured;

/* ---- the database ---- */
static void **on_factory(void **output, const GameString *path, unsigned char a, unsigned char b, void *extra) {
    AcquireSRWLockExclusive(&database_lock);
    captured = 0;
    InterlockedExchange(&database_thread, (LONG)GetCurrentThreadId());
    void **result = factory(output, path, a, b, extra);
    InterlockedExchange(&database_thread, 0);
    ReleaseSRWLockExclusive(&database_lock);
    return result;
}
static int on_sqlite_open(const char *filename, void **database) {
    int result = sqlite_open(filename, database);
    if (!result && database && *database && !captured &&
        InterlockedCompareExchange(&database_thread, 0, 0) == (LONG)GetCurrentThreadId()) {
        captured = 1;
        addons_merge_database(database);
    }
    return result;
}

/* ---- the plugins' vehicle callback ---- */
static void *player_car(void) {
    void *manager;
    if (!memory_read_pointer(fh2ff_game + PLAYER_MANAGER, &manager) || !manager) return NULL;
    void *player = ((void *(*)(void *, int))(fh2ff_game + LOCAL_PLAYER))(manager, 0);
    if (!player) return NULL;
    void *car = NULL;
    ((void (*)(void *, void **))(fh2ff_game + PLAYER_CAR))(player, &car);
    if (car) ((void (*)(void *))(*(void ***)car)[3])(car); /* the game keeps its own reference */
    return car;
}
static unsigned pad_buttons(unsigned char **selected) {
    *selected = NULL;
    unsigned char *manager = *(unsigned char **)(fh2ff_game + CONTROLLERS);
    if (!manager || *(void **)manager != fh2ff_game + CONTROLLERS_VTABLE) return 0;
    unsigned char *pad = *(unsigned char **)(manager + CURRENT_PAD);
    uintptr_t first = (uintptr_t)manager + 0x10, current = (uintptr_t)pad;
    if (current < first || current >= first + 8 * PAD_STRIDE || (current - first) % PAD_STRIDE || pad[4] != 1) return 0;
    *selected = pad;
    return *(unsigned short *)(pad + 0xc0);
}
typedef struct {
    void *object, *counter;
} Shared;
static void release_shared(Shared *s) {
    if (s->counter && InterlockedDecrement((volatile LONG *)((unsigned char *)s->counter + 8)) == 0) {
        ((void (*)(void *))(*(void ***)s->counter)[0])(s->counter);
        if (InterlockedDecrement((volatile LONG *)((unsigned char *)s->counter + 12)) == 0)
            ((void (*)(void *))(*(void ***)s->counter)[1])(s->counter);
    }
}
static int input_enabled(unsigned char *pad) {
    if (!pad || !autodrive_game_window_focused()) return 0; /* (user32's, loaded by it: no game code) */
    struct {
        void *proxy, **blocks;
        size_t capacity, start, count;
    } q;
    memory_copy(&q, pad + 0x38, sizeof q);
    if (!q.count || !q.blocks || !q.capacity || q.capacity > 4096 || (q.capacity & (q.capacity - 1)) || q.count > q.capacity * 2)
        return 0;
    unsigned char *block = q.blocks[(q.start / 2) & (q.capacity - 1)];
    if (!block || !(*(unsigned *)(block + (q.start % 2) * 8 + 4) & 1)) return 0;
    unsigned char *services = *(unsigned char **)(fh2ff_game + PRESENTATIONS);
    unsigned char *presents = services ? *(unsigned char **)(services + 0x50) : NULL;
    if (!presents || !*(void **)(presents + 8)) return 0;
    Shared p = {0, 0};
    ((void *(*)(void *, Shared *))(fh2ff_game + PRESENTATION))(presents, &p);
    int mode = p.object ? *(int *)((unsigned char *)p.object + 0x3cc) : -1;
    release_shared(&p);
    return mode == 3 || mode == 4 || mode == 6 || mode == 9 || mode == 12;
}
static uintptr_t on_car_update(void *car, float dt, float frame_dt, unsigned frame) {
    __try {
        if (car && car == player_car()) {
            unsigned char *pad = NULL;
            unsigned buttons = pad_buttons(&pad);
            plugins_vehicle_frame(car, dt, input_enabled(pad), buttons);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return car_update(car, dt, frame_dt, frame);
}

/* After the loader is configured (fh2ff.c): 1 if the database and strings hooks are in. */
int fh2ff_mods_start(const wchar_t *directory) {
    static const unsigned char factory_bytes[] = {0x40, 0x56, 0x57, 0x41, 0x56, 0x48, 0x83, 0xec, 0x40, 0x48, 0xc7, 0x44};
    static const unsigned char read_bytes[] = {0x40, 0x55, 0x56, 0x48, 0x83, 0xec, 0x48, 0x48, 0x8b, 0xf1, 0x48, 0x8b};
    static const unsigned char open_bytes[] = {0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4c, 0x24, 0x08, 0x48, 0x83};
    int data = fh2ff_code_is(FACTORY, factory_bytes, sizeof factory_bytes) && fh2ff_code_is(SQLITE_OPEN, open_bytes, sizeof open_bytes) &&
               fh2ff_calls(FACTORY_CALL, FACTORY) && fh2ff_calls(SQLITE_OPEN_CALL, SQLITE_OPEN);
    int strings = fh2ff_code_is(READ_TABLE, read_bytes, sizeof read_bytes) && fh2ff_calls(READ_TABLE_CALL, READ_TABLE);
    if (data) {
        addon_database_bind(fh2ff_game); /* (SQLite at FH2's addresses; target media/stripped/gamedbRC.slt) */
        addons_cache_configure(directory, fh2ff_ini_int(L"Mods", L"DatabaseCache", 1) != 0, 0);
        data = fh2ff_hook_call(FACTORY_CALL, (void *)on_factory, (void **)&factory) &&
               fh2ff_hook_call(SQLITE_OPEN_CALL, (void *)on_sqlite_open, (void **)&sqlite_open);
    }
    if (strings) {
        addon_strings_bind_fh2ff(fh2ff_game);
        void *ignored;
        strings = fh2ff_hook_call(READ_TABLE_CALL, (void *)addon_strings_fm5_load, &ignored);
    }
    int vehicle = fh2ff_hook_pointer(CAR_UPDATE_SLOT, (void *)on_car_update, (void **)&car_update);
    fh2ff_log(data ? "MODS: database.json edits are merged into the game's database as it opens.\r\n"
                   : "MODS: the game's database code isn't the 27 Jul 2015 exe's; database.json mods stay inactive.\r\n");
    fh2ff_log(strings ? "MODS: strings.json entries go into the game's string tables.\r\n"
                      : "MODS: the game's string tables code isn't the 27 Jul 2015 exe's; strings.json isn't read.\r\n");
    if (!vehicle) fh2ff_log("MODS: the cars' update couldn't be hooked; plugins get no vehicle callback.\r\n");
    return data && strings;
}
