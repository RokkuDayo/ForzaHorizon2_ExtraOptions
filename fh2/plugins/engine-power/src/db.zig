//! Database access through the four SQLite functions that the plugin frame gives.
//! The frame cannot bind values, and it reads only 64-bit integers. So this file
//! reads a real number as three integers and writes one as an integer expression.
const std = @import("std");

pub const Error = error{ Check, Sql, OutOfMemory };

/// The four function pointers of FH2PluginDatabaseFrame.
pub const Functions = struct {
    database: ?*anyopaque,
    prepare: *const fn (?*anyopaque, [*]const u8, c_int, *?*anyopaque, ?*?[*]const u8) callconv(.c) c_int,
    step: *const fn (?*anyopaque) callconv(.c) c_int,
    finalize: *const fn (?*anyopaque) callconv(.c) c_int,
    column_int64: *const fn (?*anyopaque, c_int) callconv(.c) i64,
};

const sqlite_ok = 0;
const sqlite_row = 100;
const sqlite_done = 101;

/// Marks a NULL value in a column that int_column or real_column makes.
const null_mark: i64 = -4611686018427387904;
const null_text = std.fmt.comptimePrint("{d}", .{null_mark});

/// Select list entry for a whole number that can be NULL. It gives one column.
pub inline fn intColumn(comptime name: []const u8) []const u8 {
    return "IFNULL(CAST(" ++ name ++ " AS INTEGER)," ++ null_text ++ ")";
}

const scale62 = "2147483648.0*2147483648.0"; // 2 to the power 62, in parts that parse exactly
const fraction = "({0s}-CAST({0s} AS INTEGER))*" ++ scale62;

/// The three columns of a real number that can be NULL: the whole part, and the
/// fraction in two steps of 62 bits. The plugin gets the same bits that the
/// database holds, for zero and for each magnitude of 2 to the power -70 or more.
const real_columns = "IFNULL(CAST({0s} AS INTEGER)," ++ null_text ++ ")," ++
    "CAST(" ++ fraction ++ " AS INTEGER)," ++
    "CAST((" ++ fraction ++ "-CAST(" ++ fraction ++ " AS INTEGER))*" ++ scale62 ++ " AS INTEGER)";

pub inline fn realColumn(comptime name: []const u8) []const u8 {
    return std.fmt.comptimePrint(real_columns, .{name});
}

pub const Db = struct {
    functions: Functions,
    gpa: std.mem.Allocator,
    /// The start of the last statement that failed, for the log.
    failed: [96]u8 = undefined,
    failed_length: usize = 0,

    fn remember(self: *Db, sql: []const u8) void {
        self.failed_length = @min(sql.len, self.failed.len);
        @memcpy(self.failed[0..self.failed_length], sql[0..self.failed_length]);
    }

    pub fn failedSql(self: *const Db) []const u8 {
        return self.failed[0..self.failed_length];
    }

    pub fn query(self: *Db, sql: [:0]const u8) Error!Statement {
        var handle: ?*anyopaque = null;
        const result = self.functions.prepare(self.functions.database, sql.ptr, -1, &handle, null);
        if (result != sqlite_ok or handle == null) {
            if (handle != null) _ = self.functions.finalize(handle);
            self.remember(sql);
            return error.Sql;
        }
        return .{ .db = self, .handle = handle, .sql = sql };
    }

    /// Runs a statement to its end. Rows that it returns are dropped.
    pub fn exec(self: *Db, sql: [:0]const u8) Error!void {
        var statement = try self.query(sql);
        errdefer statement.discard();
        while (try statement.next()) {}
        try statement.close();
    }

    /// The first column of the first row.
    pub fn scalar(self: *Db, sql: [:0]const u8) Error!i64 {
        var statement = try self.query(sql);
        errdefer statement.discard();
        if (!try statement.next()) {
            self.remember(sql);
            return error.Sql;
        }
        const value = statement.int(0);
        while (try statement.next()) {}
        try statement.close();
        return value;
    }

    /// SQLite matches table names without regard to case, so this does too.
    pub fn tableExists(self: *Db, comptime name: []const u8) Error!bool {
        return try self.scalar("SELECT COUNT(*) FROM sqlite_master WHERE name='" ++ name ++ "' COLLATE NOCASE") > 0;
    }
};

pub const Statement = struct {
    db: *Db,
    handle: ?*anyopaque,
    sql: [:0]const u8,

    /// True when a row is ready. False at the end.
    pub fn next(self: *Statement) Error!bool {
        return switch (self.db.functions.step(self.handle)) {
            sqlite_row => true,
            sqlite_done => false,
            else => {
                self.db.remember(self.sql);
                return error.Sql;
            },
        };
    }

    pub fn int(self: *const Statement, column: c_int) i64 {
        return self.db.functions.column_int64(self.handle, column);
    }

    /// A column that intColumn made.
    pub fn optionalInt(self: *const Statement, column: c_int) ?i64 {
        const value = self.int(column);
        return if (value == null_mark) null else value;
    }

    /// Three columns that realColumn made. NULL gives NaN.
    pub fn real(self: *const Statement, column: c_int) f64 {
        const whole = self.int(column);
        if (whole == null_mark) return std.math.nan(f64);
        const high: f64 = @floatFromInt(self.int(column + 1));
        const low: f64 = @floatFromInt(self.int(column + 2));
        return @as(f64, @floatFromInt(whole)) + (high * 0x1p-62 + low * 0x1p-124);
    }

    /// Ends the statement and reports an error that SQLite kept until now.
    pub fn close(self: *Statement) Error!void {
        const handle = self.handle;
        self.handle = null;
        if (self.db.functions.finalize(handle) != sqlite_ok) {
            self.db.remember(self.sql);
            return error.Sql;
        }
    }

    /// Ends the statement after an error.
    pub fn discard(self: *Statement) void {
        if (self.handle != null) _ = self.db.functions.finalize(self.handle);
        self.handle = null;
    }
};

/// Builds one statement at a time in a growing buffer.
pub const Sql = struct {
    gpa: std.mem.Allocator,
    text: std.ArrayList(u8) = .empty,

    pub fn clear(self: *Sql) void {
        self.text.clearRetainingCapacity();
    }

    pub fn add(self: *Sql, part: []const u8) Error!void {
        try self.text.appendSlice(self.gpa, part);
    }

    pub fn print(self: *Sql, comptime format: []const u8, args: anytype) Error!void {
        try self.text.print(self.gpa, format, args);
    }

    /// The same three columns as realColumn, for a name that is made at run time.
    pub fn realColumnNamed(self: *Sql, name: []const u8) Error!void {
        try self.print(real_columns, .{name});
    }

    /// Adds a real number as an expression that gives exactly the same bits.
    /// The text parser of SQLite 3.6.19 does not always round correctly, so
    /// this does not write decimal digits.
    pub fn number(self: *Sql, value: f64) Error!void {
        if (std.math.isNan(value)) return self.add("NULL");
        if (std.math.isInf(value)) return self.add(if (value > 0) "9e999" else "-9e999");
        if (value == 0) return self.add("0.0");
        const parts = std.math.frexp(value);
        var mantissa: i64 = @intFromFloat(parts.significand * 0x1p53);
        var exponent: i32 = parts.exponent - 53;
        while (@rem(mantissa, 2) == 0) {
            mantissa = @divExact(mantissa, 2);
            exponent += 1;
        }
        try self.print("{d}*1.0", .{mantissa});
        while (exponent != 0) {
            const bits: u6 = @intCast(@min(@abs(exponent), 62));
            try self.print("{s}{d}", .{ if (exponent > 0) "*" else "/", @as(i64, 1) << bits });
            exponent += if (exponent > 0) -@as(i32, bits) else @as(i32, bits);
        }
    }

    /// The finished statement. It is valid until the next change.
    pub fn finish(self: *Sql) Error![:0]const u8 {
        try self.text.append(self.gpa, 0);
        return self.text.items[0 .. self.text.items.len - 1 :0];
    }
};
