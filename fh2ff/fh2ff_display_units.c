#include "fh2ff/fh2ff_internal.h"
#include "fh2ff/fh2ff_settings.h"

/* Display units: power in hp, PS or kW, whatever the units setting, as Extra Options' (fh2/display_units.c) in FH2: in
   Fast & Furious, the car select's power. (Extra Options' spring rates aren't here: they're only shown in tuning, which
   Fast & Furious doesn't have.)

   The game builds its units table (0x18A8 bytes: a vtable, then 7 unit systems x 45 dimensions of {dimension, unit,
   format, label, decimals}) with game+0x12670F0 and publishes it at game+0x36CC1B8 (mov [rip], rbx at
   game+0x1263D3A); everything that shows a value reads it from there. That store is hooked: a copy of the table is
   made with the power (dimension 16) row of every system set to the chosen unit, from the game's own formats and
   labels, and the copy is the one published.

   FH2FF_ExtraOptions.ini [Units]: Power=0 (0 the game's, 1 hp, 2 PS, 3 kW). */

enum { STORE = 0x1263d3a, TABLE_PTR = 0x36cc1b8, SYSTEMS = 7, DIMENSIONS = 45, POWER = 16 };
static const unsigned char store_bytes[] = {0x48, 0x89, 0x1d, 0x77, 0x84, 0x46, 0x02}; /* mov [rip+0x2468477], rbx */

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
static const Unit units[4] = {{0, 0, 0, 0}, {25, 0x36cc0ec, 0x36cbfb0, 0}, {28, 0x36cbf94, 0x36cc070, 0}, {27, 0x36cc120, 0x36cbee0, 0}};

static Table copy;
static Table *volatile game_table; /* the game's own table, as it last published it */

static Row row(int dimension, const Unit *unit) {
    Row r = {dimension, unit->unit, 0, 0, unit->decimals};
    memory_copy(&r.format, fh2ff_game + unit->format, 4);
    memory_copy(&r.label, fh2ff_game + unit->label, 4);
    return r;
}

/* The table to publish: the game's own, or a copy with the chosen power unit. */
static Table *chosen(Table *table) {
    int power = fh2ff_setting(FH2FF_POWER_UNITS);
    game_table = table;
    if (power <= 0 || power > 3) return table;
    memory_copy(&copy, table, sizeof(copy));
    for (int system = 0; system < SYSTEMS; ++system) copy.rows[system][POWER] = row(POWER, &units[power]);
    return &copy;
}

static void on_store(Fh2ffContext *context) {
    Table *table = (Table *)(uintptr_t)context->rbx;
    if (!table) return;
    context->rbx = (unsigned long long)(uintptr_t)chosen(table); /* the game publishes the copy (rbx isn't read again after) */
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
    if (memory_read_pointer(fh2ff_game + TABLE_PTR, (void **)&published) && published && published != &copy)
        InterlockedExchangePointer((void *volatile *)(fh2ff_game + TABLE_PTR), chosen(published));
    if (!fh2ff_hook_instruction(STORE, store_bytes, sizeof(store_bytes), 3, on_store)) return 0;
    fh2ff_log_int("UNITS: power shown in unit (0 the game's) ", fh2ff_setting(FH2FF_POWER_UNITS));
    return 1;
}

const Fh2ffFeature fh2ff_display_units = {"units", start};
