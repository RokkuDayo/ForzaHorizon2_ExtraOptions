// EO Engine Power: fully upgraded power for every engine, and an engine-swap
// list ordered by it.
//
// Runs engine_power.sql (embedded by build.py as engine_power_sql.h) on the
// merged in-memory game database. Nothing is written to disk. Each phase runs
// inside its own SAVEPOINT: if any statement fails, or a sanity check in the SQL
// does not hold, the phase is rolled back and the database is left exactly as
// the previous phase left it.
#include "fh2_plugin.h"
#include "engine_power_sql.h"

enum { EP_OK = 0, EP_ABORTED = 1, EP_FAILED = 2 };

static void (*g_log)(const char *message);
static int g_enabled = 1, g_sort = 1, g_strongest_first = 1;

// ---- log lines (the DLL links without a C runtime, so no printf) -------------

typedef struct Line {
    char text[360];
    int length;
} Line;

static void line_text(Line *line, const char *text) {
    while (*text && line->length < (int)sizeof line->text - 3) {
        line->text[line->length++] = *text++;
    }
    line->text[line->length] = 0;
}

static void line_number(Line *line, unsigned long long value) {
    char digits[24];
    int count = 0;
    do {
        digits[count++] = (char)('0' + value % 10);
        value /= 10;
    } while (value && count < 24);
    while (count) {
        char one[2];
        one[0] = digits[--count];
        one[1] = 0;
        line_text(line, one);
    }
}

static void line_begin(Line *line, const char *text) {
    line->length = 0;
    line->text[0] = 0;
    line_text(line, "ENGINE POWER: ");
    line_text(line, text);
}

static void line_send(Line *line) {
    line_text(line, "\r\n");
    if (g_log) {
        g_log(line->text);
    }
}

static void say(const char *text) {
    Line line;
    line_begin(&line, text);
    line_send(&line);
}

static void say_count(const char *before, unsigned long long number, const char *after) {
    Line line;
    line_begin(&line, before);
    line_number(&line, number);
    line_text(&line, after);
    line_send(&line);
}

// A step that takes this many milliseconds or more gets a log line, so a log shows
// where the time goes on a slow machine. The tests use a fake clock to reach it.
#ifndef EP_SLOW_STEP_MS
#define EP_SLOW_STEP_MS 100
#endif

static void note_step(int phase, const char *name, ULONGLONG elapsed) {
    Line line;
    if (elapsed < EP_SLOW_STEP_MS) {
        return;
    }
    line_begin(&line, phase == EP_PHASE_MODEL ? "model step '" : "sort step '");
    line_text(&line, name);
    line_text(&line, "' took ");
    line_number(&line, elapsed);
    line_text(&line, " ms.");
    line_send(&line);
}

// ---- database access --------------------------------------------------------

// Runs one statement. If it returns a row, the first column is stored in
// *value. Returns 1 on success (SQLITE_DONE), 0 otherwise.
static int run_sql(const FH2PluginDatabaseFrame *frame, const char *sql, int64_t *value,
                   int *had_row) {
    void *statement = NULL;
    int result, finalized;
    if (frame->prepare(frame->database, sql, -1, &statement, NULL) != 0 || !statement) {
        return 0;
    }
    result = frame->step(statement);
    if (result == 100) { // SQLITE_ROW
        if (value) {
            *value = frame->column_int64(statement, 0);
        }
        if (had_row) {
            *had_row = 1;
        }
        do {
            result = frame->step(statement);
        } while (result == 100);
    }
    finalized = frame->finalize(statement);
    return result == 101 && finalized == 0; // SQLITE_DONE
}

// 1 = the table exists, 0 = it does not, -1 = the question could not be asked.
// SQLite matches table names without regard to case, so this does too.
static int table_exists(const FH2PluginDatabaseFrame *frame, const char *name) {
    Line sql;
    int had_row = 0;
    int64_t count = 0;
    sql.length = 0;
    sql.text[0] = 0;
    line_text(&sql, "SELECT COUNT(*) FROM sqlite_master WHERE name='");
    line_text(&sql, name);
    line_text(&sql, "' COLLATE NOCASE");
    if (!run_sql(frame, sql.text, &count, &had_row) || !had_row) {
        return -1;
    }
    return count > 0;
}

static void report_failure(int status, const EpStatement *statement, unsigned index) {
    Line line;
    line_begin(&line, status == EP_ABORTED ? "a check failed in step '" : "a statement failed in step '");
    line_text(&line, ep_step_names[statement->step]);
    line_text(&line, "' (statement ");
    line_number(&line, index);
    line_text(&line, "); that phase was undone.");
    line_send(&line);
}

// Runs every statement of one phase inside a SAVEPOINT.
static int run_phase(const FH2PluginDatabaseFrame *frame, int phase, int reverse) {
    unsigned i;
    int status = EP_OK;
    const int model = phase == EP_PHASE_MODEL;
    const char *begin = model ? "SAVEPOINT fh2_engine_power" : "SAVEPOINT fh2_engine_power_sort";
    const char *undo = model ? "ROLLBACK TO fh2_engine_power" : "ROLLBACK TO fh2_engine_power_sort";
    const char *end = model ? "RELEASE fh2_engine_power" : "RELEASE fh2_engine_power_sort";
    int current = -1; // step of the statement being run, -1 before the first one
    ULONGLONG step_started = 0;
    if (!run_sql(frame, begin, NULL, NULL)) {
        return EP_FAILED;
    }
    for (i = 0; i < EP_STATEMENT_COUNT && status == EP_OK; ++i) {
        const EpStatement *statement = &ep_statements[i];
        if (statement->phase != phase) {
            continue;
        }
        if (statement->needs) {
            const int exists = table_exists(frame, statement->needs);
            if (exists < 0) { // a failed question must not read as "no such table"
                status = EP_FAILED;
                report_failure(status, statement, i);
                continue;
            }
            if (!exists) {
                continue;
            }
        }
        if (statement->when == EP_WHEN_REVERSE && !reverse) {
            continue;
        }
        if ((int)statement->step != current) {
            const ULONGLONG now = GetTickCount64();
            if (current >= 0) {
                note_step(phase, ep_step_names[current], now - step_started);
            }
            current = statement->step;
            step_started = now;
        }
        if (statement->expect) {
            int64_t value = 0;
            int had_row = 0;
            if (!run_sql(frame, statement->sql, &value, &had_row) || !had_row) {
                status = EP_FAILED;
            } else if ((statement->expect == EP_EXPECT_ZERO && value != 0) ||
                       (statement->expect == EP_EXPECT_POSITIVE && value <= 0)) {
                status = EP_ABORTED;
            }
        } else if (!run_sql(frame, statement->sql, NULL, NULL)) {
            status = EP_FAILED;
        }
        if (status != EP_OK) {
            report_failure(status, statement, i);
        }
    }
    if (current >= 0) {
        note_step(phase, ep_step_names[current], GetTickCount64() - step_started);
    }
    if (status == EP_OK) {
        const ULONGLONG commit_started = GetTickCount64();
        if (run_sql(frame, end, NULL, NULL)) {
            note_step(phase, "commit", GetTickCount64() - commit_started);
        } else {
            say("could not commit a phase; it was undone.");
            status = EP_FAILED;
        }
    }
    if (status != EP_OK) {
        const int undone = run_sql(frame, undo, NULL, NULL);
        const int closed = run_sql(frame, end, NULL, NULL);
        if (!undone || !closed) {
            say("could not close the phase cleanly; the database may still be inside it.");
            status = EP_FAILED;
        }
    }
    return status;
}

// ---- plugin exports ------------------------------------------------------------

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID reserved) {
    (void)module;
    (void)reason;
    (void)reserved;
    return TRUE;
}

// The INI sits beside the DLL and has the same base name.
static void read_settings(const FH2PluginContext *context) {
    wchar_t path[520];
    const wchar_t *source = context->plugin_path;
    int length = 0, dot = -1;
    if (!source) {
        return;
    }
    while (source[length] && length < 512) {
        if (source[length] == L'.') {
            dot = length;
        } else if (source[length] == L'\\' || source[length] == L'/') {
            dot = -1;
        }
        path[length] = source[length];
        ++length;
    }
    if (source[length]) {
        return; // path too long to handle: keep the defaults
    }
    if (dot >= 0) {
        length = dot;
    }
    path[length++] = L'.';
    path[length++] = L'i';
    path[length++] = L'n';
    path[length++] = L'i';
    path[length] = 0;
    g_enabled = GetPrivateProfileIntW(L"EnginePower", L"Enabled", 1, path) != 0;
    g_sort = GetPrivateProfileIntW(L"EnginePower", L"SortSwaps", 1, path) != 0;
    g_strongest_first = GetPrivateProfileIntW(L"EnginePower", L"StrongestFirst", 1, path) != 0;
}

__declspec(dllexport) BOOL WINAPI FH2PluginInitialize(const FH2PluginContext *context) {
    if (!context || context->api_version != FH2_PLUGIN_API_VERSION ||
        context->size < sizeof(*context)) {
        return FALSE;
    }
    g_log = context->log_utf8;
    read_settings(context);
    say(!g_enabled ? "disabled in the INI."
                   : g_sort ? "ready (power table and engine swap order)."
                            : "ready (power table only).");
    return TRUE;
}

__declspec(dllexport) BOOL WINAPI FH2PluginDatabaseUpdate(const FH2PluginDatabaseFrame *frame) {
    ULONGLONG started;
    int64_t engines = 0, ordered = 0;
    int had_row = 0, status, processed, camshaft, curves;
    if (!g_enabled) {
        return TRUE;
    }
    if (!frame || frame->size < sizeof(*frame) || frame->api_version != FH2_PLUGIN_API_VERSION ||
        !frame->database || !frame->prepare || !frame->step || !frame->finalize ||
        !frame->column_int64) {
        return FALSE;
    }
    processed = table_exists(frame, "FH2_EnginePower");
    camshaft = table_exists(frame, "List_UpgradeEngineCamshaft");
    curves = table_exists(frame, "List_TorqueCurve");
    if (processed < 0 || camshaft < 0 || curves < 0) {
        say("could not read the database's table list; nothing was changed.");
        return FALSE;
    }
    if (processed) {
        return TRUE; // this database was already processed
    }
    if (!camshaft || !curves) {
        say("this database has no engine tables; nothing to do.");
        return TRUE;
    }
    started = GetTickCount64();
    status = run_phase(frame, EP_PHASE_MODEL, 0);
    if (status != EP_OK) {
        say("power table not created; the database is unchanged.");
        return status == EP_ABORTED; // a failed check means "nothing to do", not an error
    }
    if (run_sql(frame, "SELECT COUNT(*) FROM FH2_EnginePower", &engines, &had_row) && had_row) {
        say_count("power table built for ", (unsigned long long)engines, " engines.");
    }
    if (g_sort) {
        const int ready = table_exists(frame, "FH2_EngineSwapReady");
        const int swaps = table_exists(frame, "List_UpgradeEngine");
        if (ready < 0 || swaps < 0) {
            say("could not read the database's table list; engine swap order left as it was.");
            return FALSE;
        }
        if (!ready || !swaps) {
            say("no engine swap rows (AllEngineSwaps is off), so there is nothing to order.");
            say_count("finished in ", (unsigned long long)(GetTickCount64() - started), " ms.");
            return TRUE;
        }
        status = run_phase(frame, EP_PHASE_SORT, !g_strongest_first);
        had_row = 0;
        if (status == EP_OK &&
            run_sql(frame,
                    "SELECT COUNT(*) FROM List_UpgradeEngine WHERE "
                    "Id=1073741824+Ordinal*32768+EngineID",
                    &ordered, &had_row) &&
            had_row) {
            say_count(g_strongest_first ? "engine swaps ordered strongest first, rows: "
                                        : "engine swaps ordered weakest first, rows: ",
                      (unsigned long long)ordered, ".");
        } else if (status != EP_OK) {
            say("engine swap order left as it was.");
        }
    }
    say_count("finished in ", (unsigned long long)(GetTickCount64() - started), " ms.");
    return TRUE;
}
