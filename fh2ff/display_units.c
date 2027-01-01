#include "fh2ff/internal.h"
#include "fh2ff/settings.h"

/* The native unit table has seven systems and 45 dimensions. Capture it
   at publication, after the localized format and label IDs are initialized. */
enum { STORE = 0x1263d3a, TABLE_PTR = 0x36cc1b8, SYSTEMS = 7, DIMENSIONS = 45, POWER = 16, SPRING = 26 };
static const unsigned char store_bytes[] = {0x48, 0x89, 0x1d, 0x77,
                                            0x84, 0x46, 0x02}; /* mov [rip+0x2468477], rbx */

typedef struct {
    int dimension, unit, format, label, decimals;
} Row;
typedef struct {
    void *vtable;
    Row rows[SYSTEMS][DIMENSIONS];
    unsigned padding;
} Table;
typedef char table_is_the_games_size[sizeof(Table) == 0x18a8 ? 1 : -1];

/* The unit, and where the game keeps its format and label ids for it. */
typedef struct {
    int unit;
    unsigned format, label;
    int decimals;
} Unit;
static const Unit units[4] = {{0, 0, 0, 0},
                              {25, 0x36cc0ec, 0x36cbfb0, 0},
                              {28, 0x36cbf94, 0x36cc070, 0},
                              {27, 0x36cc120, 0x36cbee0, 0}};

static const Unit springs[4] = {
    {0}, {49, 0x36cbf3c, 0x36cbf98, 2}, {48, 0x36cbedc, 0x36cbf0c, 1}, {50, 0x36cc140, 0x36cbf14, 2}};
static Table snapshots[4][4];
static Table *volatile game_table; /* the game's own table, as it last published it */

static Row row(int dimension, const Unit *unit) {
    Row r = {dimension, unit->unit, 0, 0, unit->decimals};
    memory_copy(&r.format, fh2ff_game + unit->format, 4);
    memory_copy(&r.label, fh2ff_game + unit->label, 4);
    return r;
}

static Table *chosen(Table *table) {
    unsigned power = fh2ff_setting(FH2FF_POWER_UNITS);
    unsigned spring = fh2ff_setting(FH2FF_SPRING_UNITS);
    if (power > 3 || spring > 3 || (!power && !spring)) return table;
    return &snapshots[power][spring];
}

// As in FH2, menu changes swap a pointer without rewriting a table in use.
static Table *capture(Table *table) {
    for (unsigned p = 0; p < 4; ++p) {
        for (unsigned s = 0; s < 4; ++s) {
            if (!p && !s) continue;
            Table *copy = &snapshots[p][s];
            memory_copy(copy, table, sizeof(*table));
            for (unsigned i = 0; i < SYSTEMS; ++i) {
                if (p) copy->rows[i][POWER] = row(POWER, &units[p]);
                if (s) copy->rows[i][SPRING] = row(SPRING, &springs[s]);
            }
        }
    }
    game_table = table;
    return chosen(table);
}

#ifdef FH2_TWEAKS_TEST
__declspec(dllexport) Table *FfTestCaptureUnits(Table *table) {
    return capture(table);
}
#endif

static void on_store(Fh2ffContext *context) {
    Table *table = (Table *)(uintptr_t)context->rbx;
    if (!table) return;
    context->rbx = (unsigned long long)(uintptr_t)capture(
        table); /* the game publishes the copy (rbx isn't read again after) */
}

/* The HUD page changed the unit: publish again from the game's own table. */
void fh2ff_units_changed(void) {
    Table *table = game_table;
    if (table) InterlockedExchangePointer((void *volatile *)(fh2ff_game + TABLE_PTR), chosen(table));
}

static int start(void) {
    if (!fh2ff_code_is(STORE, store_bytes, sizeof(store_bytes))) {
        fh2ff_log("UNITS: the units table's code isn't the 27 Jul 2015 exe's; units stay the game's.\r\n");
        return 0;
    }
    Table *published;
    /* Already made (a late start): take it as it is. */
    if (memory_read_pointer(fh2ff_game + TABLE_PTR, (void **)&published) && published)
        InterlockedExchangePointer((void *volatile *)(fh2ff_game + TABLE_PTR), capture(published));
    if (!fh2ff_hook_instruction(STORE, store_bytes, sizeof(store_bytes), 3, on_store)) return 0;
    fh2ff_log_int("UNITS: power=", fh2ff_setting(FH2FF_POWER_UNITS));
    return 1;
}

const Fh2ffFeature fh2ff_display_units = {"units", start};
