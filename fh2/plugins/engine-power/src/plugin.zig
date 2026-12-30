//! EO Engine Power for Forza Horizon 2: the fully upgraded power of every
//! engine, and an engine swap list in power order. Extra Options calls the two
//! exports below. Nothing is written to disk.
//!
//! The math is in model.zig, which py2many makes from ../model.py.
const std = @import("std");
const builtin = @import("builtin");
const db_zig = @import("db.zig");
const run = @import("run.zig");
const power = @import("power.zig");
const order = @import("order.zig");

pub const version = "0.0.1";

/// A bug must stop the game with a log line, not write into its memory.
pub const panic = std.debug.FullPanic(onPanic);

fn onPanic(message: []const u8, _: ?usize) noreturn {
    run.say("An internal error occurred: {s}", .{message});
    @trap();
}

// ---- the plugin ABI (see sdk/fh2_plugin.h) ----------------------------------

const api_version = 1;

const Context = extern struct {
    size: u32,
    api_version: u32,
    adapter: u32,
    game_image_size: u32,
    game_image: ?*anyopaque,
    plugin_module: ?*anyopaque,
    plugins_directory: ?[*:0]const u16,
    plugin_path: ?[*:0]const u16,
    extra_options_version: ?[*:0]const u8,
    log_utf8: ?*const fn ([*:0]const u8) callconv(.c) void,
};

const Frame = extern struct {
    size: u32,
    api_version: u32,
    database: ?*anyopaque,
    prepare: ?*const fn (?*anyopaque, [*]const u8, c_int, *?*anyopaque, ?*?[*]const u8) callconv(.c) c_int,
    step: ?*const fn (?*anyopaque) callconv(.c) c_int,
    finalize: ?*const fn (?*anyopaque) callconv(.c) c_int,
    column_int64: ?*const fn (?*anyopaque, c_int) callconv(.c) i64,
};

comptime {
    if (@sizeOf(Context) != 64 or @offsetOf(Context, "plugin_path") != 40 or @offsetOf(Context, "log_utf8") != 56)
        @compileError("FH2PluginContext does not match the SDK header");
    if (@sizeOf(Frame) != 48 or @offsetOf(Frame, "prepare") != 16)
        @compileError("FH2PluginDatabaseFrame does not match the SDK header");
}

// ---- Windows --------------------------------------------------------------
// build.py links kernel32. The host library for the tests and the catalog tool
// defines these functions in sdk/native_host.c.

extern fn GetPrivateProfileStringW(
    section: [*:0]const u16,
    key: [*:0]const u16,
    fallback: [*:0]const u16,
    value: [*]u16,
    size: u32,
    file: [*:0]const u16,
) callconv(.c) u32;
extern fn GetProcessHeap() callconv(.c) ?*anyopaque;
extern fn HeapAlloc(heap: ?*anyopaque, flags: u32, size: usize) callconv(.c) ?[*]u8;
extern fn HeapFree(heap: ?*anyopaque, flags: u32, memory: ?*anyopaque) callconv(.c) c_int;

// The DLL has an entry point but does not export it. Zig would export its own.
fn entry(_: ?*anyopaque, _: u32, _: ?*anyopaque) callconv(.c) c_int {
    return 1;
}
comptime {
    if (builtin.os.tag == .windows) @export(&entry, .{ .name = "DllMainCRTStartup", .visibility = .hidden });
}
pub const DllMainCRTStartup = {};

fn heapAlloc(_: *anyopaque, length: usize, alignment: std.mem.Alignment, _: usize) ?[*]u8 {
    // HeapAlloc aligns to 16 bytes on 64-bit Windows, which is enough here
    if (alignment.toByteUnits() > 16) return null;
    return HeapAlloc(GetProcessHeap(), 0, length);
}

fn heapResize(_: *anyopaque, _: []u8, _: std.mem.Alignment, _: usize, _: usize) bool {
    return false;
}

fn heapRemap(_: *anyopaque, _: []u8, _: std.mem.Alignment, _: usize, _: usize) ?[*]u8 {
    return null;
}

fn heapFree(_: *anyopaque, memory: []u8, _: std.mem.Alignment, _: usize) void {
    _ = HeapFree(GetProcessHeap(), 0, memory.ptr);
}

const process_heap: std.mem.Allocator = .{
    .ptr = undefined,
    .vtable = &.{ .alloc = heapAlloc, .resize = heapResize, .remap = heapRemap, .free = heapFree },
};

// ---- settings -------------------------------------------------------------

const Settings = struct {
    enabled: bool = true,
    sort: bool = true,
    strongest_first: bool = true,
};

var settings: Settings = .{};

const L = std.unicode.utf8ToUtf16LeStringLiteral;

/// One switch of the [EnginePower] section. It accepts 1, 0, yes, no, true,
/// false, on, off and other whole numbers. Text after ";" or "#" is a comment.
fn readSwitch(file: [*:0]const u16, comptime key: []const u8, fallback: bool) bool {
    var value: [64]u16 = undefined;
    const length = GetPrivateProfileStringW(L("EnginePower"), L(key), L(""), &value, value.len, file);
    var text: [value.len]u8 = undefined;
    var used: usize = 0;
    for (value[0..@min(length, value.len)]) |unit| {
        if (unit == ';' or unit == '#') break;
        text[used] = if (unit < 128) std.ascii.toLower(@intCast(unit)) else '?';
        used += 1;
    }
    const word = std.mem.trim(u8, text[0..used], " \t");
    if (word.len == 0) return fallback;
    for ([_][]const u8{ "yes", "true", "on" }) |yes| {
        if (std.mem.eql(u8, word, yes)) return true;
    }
    for ([_][]const u8{ "no", "false", "off" }) |no| {
        if (std.mem.eql(u8, word, no)) return false;
    }
    if (std.fmt.parseInt(i64, word, 0)) |number| return number != 0 else |_| {}
    run.say("The INI value of " ++ key ++ " is unknown. The plugin uses the default.", .{});
    return fallback;
}

/// The INI file is beside the DLL and has the same base name.
fn readSettings(plugin_path: ?[*:0]const u16) void {
    settings = .{};
    const source = plugin_path orelse return;
    var path: [520]u16 = undefined;
    var length: usize = 0;
    var dot: ?usize = null;
    while (source[length] != 0) : (length += 1) {
        if (length == 512) {
            run.say("The plugin path is too long. The plugin uses the default settings.", .{});
            return;
        }
        const unit = source[length];
        if (unit == '.') dot = length else if (unit == '\\' or unit == '/') dot = null;
        path[length] = unit;
    }
    var end = dot orelse length;
    for (".ini") |character| {
        path[end] = character;
        end += 1;
    }
    path[end] = 0;
    const file = path[0..end :0];
    settings.enabled = readSwitch(file, "Enabled", true);
    settings.sort = readSwitch(file, "SortSwaps", true);
    settings.strongest_first = readSwitch(file, "StrongestFirst", true);
}

// ---- exports ----------------------------------------------------------------

export fn FH2PluginInitialize(context: ?*const Context) callconv(.c) c_int {
    const c = context orelse return 0;
    if (c.api_version != api_version or c.size < @sizeOf(Context)) return 0;
    run.sink = c.log_utf8;
    readSettings(c.plugin_path);
    if (!settings.enabled) {
        run.say("Version " ++ version ++ ". The INI file disables the plugin.", .{});
    } else if (settings.sort) {
        run.say("Version " ++ version ++ " is ready. It builds the power table and orders the engine swaps.", .{});
    } else {
        run.say("Version " ++ version ++ " is ready. It builds the power table only.", .{});
    }
    return 1;
}

export fn FH2PluginDatabaseUpdate(frame: ?*const Frame) callconv(.c) c_int {
    if (!settings.enabled) return 1;
    const f = frame orelse return 0;
    if (f.size < @sizeOf(Frame) or f.api_version != api_version or f.database == null) return 0;
    const functions: db_zig.Functions = .{
        .database = f.database,
        .prepare = f.prepare orelse return 0,
        .step = f.step orelse return 0,
        .finalize = f.finalize orelse return 0,
        .column_int64 = f.column_int64 orelse return 0,
    };
    return @intFromBool(update(functions));
}

/// False means an error. A database that the plugin cannot use is not an error.
fn update(functions: db_zig.Functions) bool {
    var arena: std.heap.ArenaAllocator = .init(process_heap);
    defer arena.deinit();
    var db: db_zig.Db = .{ .functions = functions, .gpa = arena.allocator() };

    const state = readState(&db) catch {
        run.say("The plugin could not read the table list. The database did not change.", .{});
        return false;
    };
    if (state.processed) return true; // this database was already done
    if (!state.has_engines) {
        run.say("The database has no engine tables. There is nothing to do.", .{});
        return true;
    }

    const started = run.GetTickCount64();
    var table: power.Output = .{};
    switch (run.phase(&db, "fh2_engine_power", &table, power.build)) {
        .done => run.say("The power table is ready. Engines: {d}.", .{table.results.len}),
        .aborted => { // a failed check means "nothing to do", not an error
            run.say("The plugin did not create the power table. The database did not change.", .{});
            return true;
        },
        .failed => {
            run.say("The plugin did not create the power table. The database did not change.", .{});
            return false;
        },
        .stuck => return false,
    }
    if (settings.sort and !sortSwaps(&db, table.results)) return false;
    run.say("The work is complete. Time: {d} ms.", .{run.GetTickCount64() - started});
    return true;
}

const State = struct { processed: bool, has_engines: bool };

fn readState(db: *db_zig.Db) db_zig.Error!State {
    const processed = try db.tableExists("FH2_EnginePower");
    const camshafts = try db.tableExists("List_UpgradeEngineCamshaft");
    const curves = try db.tableExists("List_TorqueCurve");
    return .{ .processed = processed, .has_engines = camshafts and curves };
}

/// False means an error. The power table stays in place in every case.
fn sortSwaps(db: *db_zig.Db, results: []const power.Result) bool {
    const ready = db.tableExists("FH2_EngineSwapReady");
    const swaps = db.tableExists("List_UpgradeEngine");
    if (std.meta.isError(ready) or std.meta.isError(swaps)) {
        run.say("The plugin could not read the table list. The engine swap order did not change.", .{});
        return false;
    }
    if (!(ready catch false) or !(swaps catch false)) {
        run.say("The database has no engine swap rows, so there is nothing to order. Check AllEngineSwaps.", .{});
        return true;
    }
    var input: order.Input = .{ .results = results, .strongest_first = settings.strongest_first };
    switch (run.phase(db, "fh2_engine_power_sort", &input, order.apply)) {
        .done => run.say("The engine swaps are in order, {s} first. Rows: {d}.", .{
            if (settings.strongest_first) "strongest" else "weakest", input.rows,
        }),
        .aborted, .failed => run.say("The engine swap order did not change.", .{}),
        .stuck => return false,
    }
    return true;
}
