//! The model phase. It reads each engine table once, runs the model (model.zig)
//! and writes FH2_EnginePower and FH2_EnginePowerOption. It joins no tables, so
//! it does not depend on any index of the game database.
//!
//! Model (N*m and kW, hp = kW * 1.34102, curve entry i = i * 100 rpm):
//!   torque = TorqueScale(curve) * v(rpm) * (A + C + S * rpm / redline)
//!   A      = 1 + sum(TorqueScale - 1) of the highest Level part of each kind
//!   C, S   = the gain of one induction option (none, a turbo, a supercharger)
//! Samples are every 50 rpm from 1000 rpm to the redline of the highest Level
//! camshaft. The best option by power wins. A tie goes to the lower option.
const std = @import("std");
const db_zig = @import("db.zig");
const run = @import("run.zig");
const model = @import("model.zig");

const Db = db_zig.Db;
const Error = db_zig.Error;
const Sql = db_zig.Sql;
const intColumn = db_zig.intColumn;
const realColumn = db_zig.realColumn;
const nan = std.math.nan(f64);

/// The curve table has the columns v0 to v245. The model uses v0 to v244.
const curve_columns = 245;
/// One query reads this many curve entries. Every statement stays below 4000
/// characters, for any number of engines.
const curve_chunk = 12;
/// Longer than the highest entry that the rpm grid can ask for.
const curve_length = 512;
const first_rpm = 1000;
/// The grid has at most 1000 samples.
const last_rpm = 50950;

/// The tables whose highest Level part adds (TorqueScale - 1) to A, in the order of the sum.
const gain_parts = .{
    "Displacement", "Exhaust",            "FuelSystem", "Ignition", "Intake",
    "OilCooling",   "PistonsCompression", "Valves",     "Manifold",
};

/// One row of FH2_EnginePower.
pub const Result = struct {
    id: i64,
    redline: f64,
    kw: f64,
    hp: f64,
    hp_rpm: i64,
    option: usize,
    nm: f64,
    nm_rpm: i64,
    /// The figures without forced induction. NaN when there are none.
    na_hp: f64 = nan,
    na_nm: f64 = nan,
    rank: usize = 0,
};

pub const Output = struct {
    /// In the order of EngineID.
    results: []const Result = &.{},
};

/// One row of FH2_EnginePowerOption.
const OptionRow = struct { id: i64, option: usize, hp: f64, hp_rpm: i64, nm: f64, nm_rpm: i64 };

/// The gain of one induction option: C + S * rpm / redline.
const Induction = struct { c: f64, s: f64 };

const Engine = struct {
    id: i64,
    curve_id: ?i64,
    redline: f64,
    curve: usize = 0,
    /// sum(TorqueScale - 1) of the parts
    parts: f64 = 0.0,
    /// MaxScaleScale of the intercooler
    cooler: f64 = 1.0,
    options: [6]?Induction = @splat(null),
};

const Curve = struct {
    id: i64,
    found: bool = false,
    /// NumTorqueValues and TorqueScale. NaN when the database has no value.
    values: f64 = nan,
    scale: f64 = nan,
    /// One bit for each chunk of entries that was read.
    chunks: u32 = 0,
    /// NaN where the database has no value.
    entries: [curve_length]f64 = @splat(nan),
};

pub fn build(p: *run.Phase, output: *Output) Error!void {
    const db = p.db;

    p.step("engine data");
    const camshafts = try readCamshafts(db);
    const curves = try readCurves(db, camshafts);
    var usable: usize = 0;
    for (camshafts) |engine| {
        const curve = findCurve(curves, engine.curve_id orelse continue) orelse continue;
        if (!curves[curve].found or !model.engine_usable(curves[curve].values, curves[curve].scale, engine.redline)) continue;
        camshafts[usable] = engine;
        camshafts[usable].curve = curve;
        usable += 1;
    }
    const engines = camshafts[0..usable];
    if (engines.len == 0) return p.refuse("no engine has a usable torque curve");

    p.step("part gains");
    inline for (gain_parts) |part| {
        const table = "List_UpgradeEngine" ++ part;
        if (try db.tableExists(table)) {
            const best = try topMaximum(db, engines, topSql(table, realColumn("TorqueScale"), false));
            for (engines, best) |*engine, scale| {
                if (!std.math.isNan(scale)) engine.parts = model.add_part_gain(engine.parts, scale);
            }
        }
    }

    p.step("induction options");
    if (try db.tableExists("List_UpgradeEngineIntercooler")) {
        const best = try topMaximum(db, engines, topSql("List_UpgradeEngineIntercooler", realColumn("MaxScaleScale"), false));
        for (engines, best) |*engine, scale| {
            if (!std.math.isNan(scale)) engine.cooler = scale;
        }
    }
    for (engines) |*engine| engine.options[0] = .{ .c = 0.0, .s = 0.0 };
    inline for (.{ .{ "TurboSingle", 1 }, .{ "TurboTwin", 2 }, .{ "TurboQuad", 3 } }) |turbo| {
        const table = "List_UpgradeEngine" ++ turbo[0];
        if (try db.tableExists(table)) try addTurbo(db, engines, turbo[1], table);
    }
    inline for (.{ .{ "CSC", 4 }, .{ "DSC", 5 } }) |charger| {
        const table = "List_UpgradeEngine" ++ charger[0];
        if (try db.tableExists(table)) try addSupercharger(db, engines, charger[1], table);
    }

    p.step("power model");
    var results: std.ArrayList(Result) = .empty;
    var rows: std.ArrayList(OptionRow) = .empty;
    for (engines) |*engine| {
        const curve = &curves[engine.curve];
        // the model holds the curve flat after the last valid entry
        const last: u32 = @intFromFloat(@min(curve.values - 2.0, curve_length - 1));
        const a = model.total_gain(engine.parts);
        var best: ?Result = null;
        var na_hp: f64 = nan;
        var na_nm: f64 = nan;
        for (engine.options, 0..) |maybe, option| {
            const induction = maybe orelse continue;
            var peak: [4]f64 = undefined; // kW, rpm, N*m, rpm
            model.sample_peaks(&curve.entries, last, first_rpm, last_rpm, engine.redline, curve.scale, a, induction.c, induction.s, &peak);
            if (peak[1] == 0.0) continue; // no sample has a value
            const row: OptionRow = .{
                .id = engine.id,
                .option = option,
                .hp = model.to_hp(peak[0]),
                .hp_rpm = @intFromFloat(peak[1]),
                .nm = peak[2],
                .nm_rpm = @intFromFloat(peak[3]),
            };
            try rows.append(db.gpa, row);
            if (option == 0) {
                na_hp = row.hp;
                na_nm = row.nm;
            }
            if (best == null or peak[0] > best.?.kw) best = .{
                .id = engine.id,
                .redline = engine.redline,
                .kw = peak[0],
                .hp = row.hp,
                .hp_rpm = row.hp_rpm,
                .option = option,
                .nm = row.nm,
                .nm_rpm = row.nm_rpm,
            };
        }
        if (best) |result| {
            var complete = result;
            complete.na_hp = na_hp;
            complete.na_nm = na_nm;
            try results.append(db.gpa, complete);
        }
    }
    if (results.items.len == 0) return p.refuse("no engine has a result");
    try rank(db.gpa, results.items);

    p.step("result tables");
    try writeTables(db, rows.items, results.items);
    output.results = results.items;
}

/// The highest Level camshaft of each engine (the lowest Id on a tie), in the order of EngineID.
fn readCamshafts(db: *Db) Error![]Engine {
    var engines: std.ArrayList(Engine) = .empty;
    var statement = try db.query("SELECT EngineID,Level," ++ intColumn("TorqueCurveFullThrottleID") ++ "," ++
        realColumn("RedlineRPM") ++ " FROM List_UpgradeEngineCamshaft" ++
        " WHERE EngineID IS NOT NULL AND Level IS NOT NULL ORDER BY EngineID,Level DESC,Id");
    errdefer statement.discard();
    while (try statement.next()) {
        const id = statement.int(0);
        if (engines.items.len > 0 and engines.items[engines.items.len - 1].id == id) continue;
        try engines.append(db.gpa, .{ .id = id, .curve_id = statement.optionalInt(2), .redline = statement.real(3) });
    }
    try statement.close();
    return engines.items;
}

/// The curves that the camshafts name, in the order of TorqueCurveID.
fn readCurves(db: *Db, engines: []const Engine) Error![]Curve {
    var ids: std.ArrayList(i64) = .empty;
    for (engines) |engine| {
        if (engine.curve_id) |id| try ids.append(db.gpa, id);
    }
    std.sort.heap(i64, ids.items, {}, std.sort.asc(i64));
    var count: usize = 0;
    for (ids.items) |id| {
        if (count > 0 and ids.items[count - 1] == id) continue;
        ids.items[count] = id;
        count += 1;
    }
    const curves = try db.gpa.alloc(Curve, count);
    for (curves, ids.items[0..count]) |*curve, id| curve.* = .{ .id = id };
    if (count == 0) return curves;

    // A range and not a list: the list would grow with the database.
    var from: Sql = .{ .gpa = db.gpa };
    try from.print(" FROM List_TorqueCurve WHERE TorqueCurveID BETWEEN {d} AND {d}", .{
        curves[0].id, curves[count - 1].id,
    });

    var sql: Sql = .{ .gpa = db.gpa };
    try sql.add("SELECT TorqueCurveID," ++ intColumn("NumTorqueValues") ++ "," ++ realColumn("TorqueScale"));
    try sql.add(from.text.items);
    var statement = try db.query(try sql.finish());
    errdefer statement.discard();
    while (try statement.next()) {
        const curve = &curves[findCurve(curves, statement.int(0)) orelse continue];
        if (curve.found) continue; // the first row of an id counts
        curve.found = true;
        if (statement.optionalInt(1)) |values| curve.values = @floatFromInt(values);
        curve.scale = statement.real(2);
    }
    try statement.close();

    var chunk: usize = 0;
    while (chunk * curve_chunk < curve_columns) : (chunk += 1) try readEntries(db, curves, from.text.items, chunk);
    return curves;
}

fn readEntries(db: *Db, curves: []Curve, from: []const u8, chunk: usize) Error!void {
    const first = chunk * curve_chunk;
    const length = @min(curve_chunk, curve_columns - first);
    var sql: Sql = .{ .gpa = db.gpa };
    try sql.add("SELECT TorqueCurveID");
    for (first..first + length) |entry| {
        var name: [8]u8 = undefined;
        try sql.add(",");
        try sql.realColumnNamed(std.fmt.bufPrint(&name, "v{d}", .{entry}) catch unreachable);
    }
    try sql.add(from);
    var statement = try db.query(try sql.finish());
    errdefer statement.discard();
    const bit = @as(u32, 1) << @intCast(chunk);
    while (try statement.next()) {
        const curve = &curves[findCurve(curves, statement.int(0)) orelse continue];
        if (curve.chunks & bit != 0) continue; // the first row of an id counts
        curve.chunks |= bit;
        for (0..length) |offset| {
            const entry = first + offset;
            // entry i counts only while i <= NumTorqueValues - 2
            if (@as(f64, @floatFromInt(entry)) <= curve.values - 2.0) {
                curve.entries[entry] = statement.real(@intCast(1 + 3 * offset));
            }
        }
    }
    try statement.close();
}

/// The statement for TopRows: EngineID, Level and then `columns`.
fn topSql(comptime table: []const u8, comptime columns: []const u8, comptime by_id: bool) [:0]const u8 {
    return "SELECT EngineID,Level," ++ columns ++ " FROM " ++ table ++
        " WHERE EngineID IS NOT NULL AND Level IS NOT NULL ORDER BY EngineID,Level DESC" ++
        (if (by_id) ",Id" else "");
}

/// The rows at the highest Level of their engine.
const TopRows = struct {
    statement: db_zig.Statement,
    engines: []const Engine,
    current: ?i64 = null,
    top: i64 = 0,

    /// The next such row, as the index of its engine.
    fn next(self: *TopRows) Error!?usize {
        while (try self.statement.next()) {
            const id = self.statement.int(0);
            const level = self.statement.int(1);
            if (self.current == null or self.current.? != id) {
                self.current = id;
                self.top = level;
            }
            if (level != self.top) continue;
            if (findEngine(self.engines, id)) |index| return index;
        }
        return null;
    }
};

/// The largest value of the third column in the top rows of each engine. NaN without one.
fn topMaximum(db: *Db, engines: []const Engine, sql: [:0]const u8) Error![]f64 {
    const best = try db.gpa.alloc(f64, engines.len);
    @memset(best, nan);
    var rows: TopRows = .{ .statement = try db.query(sql), .engines = engines };
    errdefer rows.statement.discard();
    while (try rows.next()) |index| {
        const value = rows.statement.real(2);
        if (!std.math.isNan(value) and !(value <= best[index])) best[index] = value;
    }
    try rows.statement.close();
    return best;
}

fn orOne(value: f64) f64 {
    return if (std.math.isNan(value)) 1.0 else value;
}

/// The highest Level turbo of one kind (the lowest Id that has a MaxScale) is one option.
fn addTurbo(db: *Db, engines: []Engine, option: usize, comptime table: []const u8) Error!void {
    var rows: TopRows = .{
        .statement = try db.query(topSql(table, realColumn("MaxScale") ++ "," ++ realColumn("RobScale"), true)),
        .engines = engines,
    };
    errdefer rows.statement.discard();
    while (try rows.next()) |index| {
        const engine = &engines[index];
        const max_scale = rows.statement.real(2);
        if (engine.options[option] != null or std.math.isNan(max_scale)) continue;
        const rob = orOne(rows.statement.real(5));
        engine.options[option] = .{ .c = model.turbo_gain(max_scale, engine.cooler, rob), .s = 0.0 };
    }
    try rows.statement.close();
}

/// The same for a supercharger. It needs both scales of its boost line.
fn addSupercharger(db: *Db, engines: []Engine, option: usize, comptime table: []const u8) Error!void {
    var rows: TopRows = .{
        .statement = try db.query(topSql(table, realColumn("ZeroRPMScale") ++ "," ++
            realColumn("RedlineRPMScale") ++ "," ++ realColumn("RobScale"), true)),
        .engines = engines,
    };
    errdefer rows.statement.discard();
    while (try rows.next()) |index| {
        const engine = &engines[index];
        const zero_scale = rows.statement.real(2);
        const redline_scale = rows.statement.real(5);
        if (engine.options[option] != null or std.math.isNan(zero_scale) or std.math.isNan(redline_scale)) continue;
        const rob = orOne(rows.statement.real(8));
        engine.options[option] = .{
            .c = model.charger_gain(engine.cooler, zero_scale, rob),
            .s = model.charger_slope(engine.cooler, zero_scale, redline_scale),
        };
    }
    try rows.statement.close();
}

/// Rank 1 is the most powerful engine. A tie goes to the lower EngineID.
fn rank(gpa: std.mem.Allocator, results: []Result) Error!void {
    const order = try gpa.alloc(usize, results.len);
    for (order, 0..) |*slot, index| slot.* = index;
    std.sort.heap(usize, order, results, rankedBefore);
    for (order, 1..) |index, place| results[index].rank = place;
}

fn rankedBefore(results: []Result, a: usize, b: usize) bool {
    return model.outranks(results[a].hp, @floatFromInt(results[a].id), results[b].hp, @floatFromInt(results[b].id));
}

/// The public result tables. Other plugins can read them.
fn writeTables(db: *Db, rows: []const OptionRow, results: []const Result) Error!void {
    var sql: Sql = .{ .gpa = db.gpa };
    try db.exec("CREATE TABLE FH2_EnginePowerOption(EngineID INTEGER, OptId INTEGER, Hp REAL, HpRpm INTEGER, " ++
        "Nm REAL, NmRpm INTEGER, PRIMARY KEY(EngineID, OptId))");
    for (rows) |row| {
        sql.clear();
        try sql.print("INSERT INTO FH2_EnginePowerOption VALUES({d},{d},", .{ row.id, row.option });
        try sql.number(row.hp);
        try sql.print(",{d},", .{row.hp_rpm});
        try sql.number(row.nm);
        try sql.print(",{d})", .{row.nm_rpm});
        try db.exec(try sql.finish());
    }
    try db.exec("CREATE TABLE FH2_EnginePower(EngineID INTEGER PRIMARY KEY, Kw REAL, Hp REAL, HpRpm INTEGER, " ++
        "HpOpt INTEGER, Nm REAL, NmRpm INTEGER, NaHp REAL, NaNm REAL, Redline INTEGER, RankHp INTEGER)");
    for (results) |result| {
        sql.clear();
        try sql.print("INSERT INTO FH2_EnginePower VALUES({d},", .{result.id});
        try sql.number(result.kw);
        try sql.add(",");
        try sql.number(result.hp);
        try sql.print(",{d},{d},", .{ result.hp_rpm, result.option });
        try sql.number(result.nm);
        try sql.print(",{d},", .{result.nm_rpm});
        try sql.number(result.na_hp);
        try sql.add(",");
        try sql.number(result.na_nm);
        try sql.add(",");
        try sql.number(result.redline);
        try sql.print(",{d})", .{result.rank});
        try db.exec(try sql.finish());
    }
}

fn findEngine(engines: []const Engine, id: i64) ?usize {
    return findById(Engine, engines, id);
}

fn findCurve(curves: []const Curve, id: i64) ?usize {
    return findById(Curve, curves, id);
}

/// Binary search in a slice that is in the order of its `id` field.
pub fn findById(comptime T: type, items: []const T, id: i64) ?usize {
    var low: usize = 0;
    var high: usize = items.len;
    while (low < high) {
        const middle = low + (high - low) / 2;
        if (items[middle].id == id) return middle;
        if (items[middle].id < id) low = middle + 1 else high = middle;
    }
    return null;
}
