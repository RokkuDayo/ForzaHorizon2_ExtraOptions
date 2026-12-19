// Drives the real plugin code on Linux with a real SQLite connection, the way
// the Extra Options loader does on Windows.
// Usage: host_main DATABASE [twice] [badsize] [badversion] [badcontext]
//   twice       call the database callback two times on the same database
//   badsize     hand the plugin a frame whose size field is too small
//   badversion  hand the plugin a frame with an unknown api_version
//   badcontext  hand the plugin an initialization context with an unknown api_version
// Settings come from environment variables EP_TEST_<Key> instead of the INI.
// EP_TEST_FAILSQL=text makes the host refuse to prepare any statement that contains the text.
#define _POSIX_C_SOURCE 200809L
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "fh2_plugin.h"

BOOL FH2PluginInitialize(const FH2PluginContext *context);
BOOL FH2PluginDatabaseUpdate(const FH2PluginDatabaseFrame *frame);

static void host_log(const char *message) { fputs(message, stdout); }
static int host_prepare(void *db, const char *sql, int length, void **statement, const char **tail) {
    const char *fail = getenv("EP_TEST_FAILSQL"); // refuse every statement containing this text
    if (fail && *fail && strstr(sql, fail)) {
        *statement = NULL;
        return SQLITE_ERROR;
    }
    return sqlite3_prepare_v2((sqlite3 *)db, sql, length, (sqlite3_stmt **)statement, tail);
}
static int host_step(void *statement) { return sqlite3_step((sqlite3_stmt *)statement); }
static int host_finalize(void *statement) { return sqlite3_finalize((sqlite3_stmt *)statement); }
static int64_t host_column(void *statement, int column) {
    return sqlite3_column_int64((sqlite3_stmt *)statement, column);
}

UINT GetPrivateProfileIntW(const wchar_t *section, const wchar_t *key, int fallback,
                           const wchar_t *file) {
    char name[64] = "EP_TEST_";
    int n = 8;
    const char *value;
    (void)section;
    (void)file;
    for (int i = 0; key[i] && n < 60; ++i) {
        name[n++] = (char)key[i];
    }
    name[n] = 0;
    value = getenv(name);
    return value ? (UINT)atoi(value) : (UINT)fallback;
}

ULONGLONG GetTickCount64(void) {
    static ULONGLONG fake;
    const char *tick = getenv("EP_TEST_TICKMS"); // a fake clock that moves this many ms per call
    struct timespec now;
    if (tick && *tick) {
        fake += (ULONGLONG)atoi(tick);
        return fake;
    }
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (ULONGLONG)now.tv_sec * 1000u + (ULONGLONG)now.tv_nsec / 1000000u;
}

int main(int argc, char **argv) {
    sqlite3 *db = NULL;
    FH2PluginContext context;
    FH2PluginDatabaseFrame frame;
    int rounds = 1, result = 0, bad_size = 0, bad_version = 0, bad_context = 0;
    for (int i = 2; i < argc; ++i) {
        rounds = !strcmp(argv[i], "twice") ? 2 : rounds;
        bad_size |= !strcmp(argv[i], "badsize");
        bad_version |= !strcmp(argv[i], "badversion");
        bad_context |= !strcmp(argv[i], "badcontext");
    }
    if (argc < 2 || sqlite3_open(argv[1], &db) != SQLITE_OK) {
        fprintf(stderr, "usage: host_main DATABASE [twice] [badsize] [badversion] [badcontext]\n");
        return 2;
    }
    memset(&context, 0, sizeof context);
    context.size = sizeof context;
    context.api_version = bad_context ? FH2_PLUGIN_API_VERSION + 1 : FH2_PLUGIN_API_VERSION;
    context.log_utf8 = host_log;
    context.plugin_path = L"/mods/Engine Power/plugins/EO_EnginePower.dll";
    if (!FH2PluginInitialize(&context)) {
        return 3;
    }
    memset(&frame, 0, sizeof frame);
    frame.size = bad_size ? sizeof frame - 1 : sizeof frame;
    frame.api_version = bad_version ? FH2_PLUGIN_API_VERSION + 1 : FH2_PLUGIN_API_VERSION;
    frame.database = db;
    frame.prepare = host_prepare;
    frame.step = host_step;
    frame.finalize = host_finalize;
    frame.column_int64 = host_column;
    for (int i = 0; i < rounds; ++i) {
        BOOL ok = FH2PluginDatabaseUpdate(&frame);
        printf("host: update #%d returned %d\n", i + 1, ok);
        if (!ok) {
            result = 4;
        }
    }
    sqlite3_close(db);
    return result;
}
