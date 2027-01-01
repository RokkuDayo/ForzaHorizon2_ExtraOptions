//! The sort phase. Extra Options adds engine swap rows with one Level for each
//! engine (Id = 1073741824 + Ordinal * 32768 + EngineID). This phase hands those
//! Levels around, so that the engines are in power order. Only the Level of a
//! swap row changes. The set of Levels stays the same.
const std = @import("std");
const db_zig = @import("db.zig");
const run = @import("run.zig");
const model = @import("model.zig");
const power = @import("power.zig");

const Error = db_zig.Error;
const Sql = db_zig.Sql;
const intColumn = db_zig.intColumn;

const swap_row = "Id = 1073741824 + Ordinal * 32768 + EngineID";

pub const Input = struct {
    results: []const power.Result,
    strongest_first: bool,
    /// Set by apply: the number of swap rows.
    rows: i64 = 0,
};

const Engine = struct {
    id: i64,
    level: i64,
    /// -1 for an engine without a result, so that it comes after all others.
    hp: f64 = -1.0,
};

pub fn apply(p: *run.Phase, input: *Input) Error!void {
    const db = p.db;

    p.step("swap rows");
    try db.exec("CREATE INDEX IF NOT EXISTS FH2_EngineOrdinalLevel ON List_UpgradeEngine(Ordinal,Level)");
    var list: std.ArrayList(Engine) = .empty;
    var mixed = false;
    var statement = try db.query("SELECT EngineID," ++ intColumn("MIN(Level)") ++ "," ++ intColumn("MAX(Level)") ++
        ",COUNT(Level),COUNT(*) FROM List_UpgradeEngine WHERE " ++ swap_row ++ " GROUP BY EngineID");
    errdefer statement.discard();
    while (try statement.next()) {
        const lowest = statement.optionalInt(1);
        const highest = statement.optionalInt(2);
        if (lowest == null or highest == null or lowest.? != highest.? or statement.int(3) != statement.int(4)) mixed = true;
        try list.append(db.gpa, .{ .id = statement.int(0), .level = lowest orelse 0 });
        input.rows +%= statement.int(4);
    }
    try statement.close();
    const engines = list.items;
    if (engines.len == 0) return p.refuse("there are no engine swap rows");
    if (mixed) return p.refuse("an engine has swap rows with different Levels");

    p.step("swap order");
    std.sort.heap(Engine, engines, {}, lowerLevel);
    const levels = try db.gpa.alloc(i64, engines.len);
    for (levels, engines, 0..) |*level, engine, index| {
        if (index > 0 and engine.level == engines[index - 1].level) return p.refuse("two engines have the same Level");
        level.* = engine.level;
    }
    for (engines) |*engine| {
        if (power.findById(power.Result, input.results, engine.id)) |index| engine.hp = input.results[index].hp;
    }
    std.sort.heap(Engine, engines, {}, strongerFirst);

    p.step("apply order");
    try db.exec("CREATE TABLE FH2_EP_Dom(EngineID INTEGER PRIMARY KEY, NewLevel INTEGER)");
    var sql: Sql = .{ .gpa = db.gpa };
    for (engines, 0..) |engine, place| {
        // the lowest Level is the first row in the swap list
        const level = levels[if (input.strongest_first) place else engines.len - 1 - place];
        sql.clear();
        try sql.print("INSERT INTO FH2_EP_Dom VALUES({d},{d})", .{ engine.id, level });
        try db.exec(try sql.finish());
    }
    // No swap row may get the Level of another row of its car. Swap rows cannot
    // collide with each other, because each engine gets its own Level. So only
    // the other rows count, and the check can come before the change.
    // CROSS JOIN keeps this join order in every SQLite version.
    if (try db.scalar("SELECT COUNT(*) FROM List_UpgradeEngine N CROSS JOIN FH2_EP_Dom D " ++
        "CROSS JOIN List_UpgradeEngine P WHERE N.Id = 1073741824 + N.Ordinal * 32768 + N.EngineID " ++
        "AND D.EngineID = N.EngineID AND P.Ordinal = N.Ordinal AND P.Level = D.NewLevel " ++
        "AND IFNULL(P.Id = 1073741824 + P.Ordinal * 32768 + P.EngineID, 0) = 0") != 0)
    {
        return p.refuse("a car would have two rows with the same Level");
    }
    try db.exec("UPDATE List_UpgradeEngine SET Level = (SELECT D.NewLevel FROM FH2_EP_Dom D " ++
        "WHERE D.EngineID = List_UpgradeEngine.EngineID) WHERE " ++ swap_row ++
        " AND EngineID IN (SELECT EngineID FROM FH2_EP_Dom)");
    try db.exec("DROP TABLE FH2_EP_Dom");
}

fn lowerLevel(_: void, a: Engine, b: Engine) bool {
    return a.level < b.level;
}

fn strongerFirst(_: void, a: Engine, b: Engine) bool {
    return model.outranks(a.hp, @floatFromInt(a.id), b.hp, @floatFromInt(b.id));
}
