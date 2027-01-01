//! The log and the phases. Each phase runs in a SAVEPOINT of its own.
const std = @import("std");
const db_zig = @import("db.zig");
const Db = db_zig.Db;
const Error = db_zig.Error;

pub extern fn GetTickCount64() callconv(.c) u64;

/// The log function of the plugin context. FH2PluginInitialize sets it.
pub var sink: ?*const fn ([*:0]const u8) callconv(.c) void = null;

/// Writes one line. A line that is too long is cut.
pub fn say(comptime format: []const u8, args: anytype) void {
    var buffer: [360]u8 = undefined;
    var writer: std.Io.Writer = .fixed(buffer[0 .. buffer.len - 3]);
    writer.print("ENGINE POWER: " ++ format, args) catch {};
    const length = writer.buffered().len;
    buffer[length] = '\r';
    buffer[length + 1] = '\n';
    buffer[length + 2] = 0;
    if (sink) |send| send(buffer[0 .. length + 2 :0]);
}

/// A step or a commit that takes at least this long gets a log line.
const slow_milliseconds = 100;

fn noteSlow(name: []const u8, milliseconds: u64) void {
    if (milliseconds >= slow_milliseconds) say("The step '{s}' took {d} ms.", .{ name, milliseconds });
}

pub const Phase = struct {
    db: *Db,
    name: []const u8 = "",
    started: u64 = 0,
    reason: []const u8 = "",

    /// Starts the next step. The log names the step when it fails or is slow.
    pub fn step(self: *Phase, name: []const u8) void {
        const now = GetTickCount64();
        self.end(now);
        self.name = name;
        self.started = now;
    }

    fn end(self: *Phase, now: u64) void {
        if (self.name.len > 0) noteSlow(self.name, now - self.started);
    }

    /// A check does not hold. The phase is undone, but this is not an error.
    pub fn refuse(self: *Phase, reason: []const u8) Error {
        self.reason = reason;
        return error.Check;
    }
};

/// done: the changes are in. aborted: a check did not hold. failed: an error.
/// In both of the last cases the phase is undone. stuck: the undo failed too.
pub const Outcome = enum { done, aborted, failed, stuck };

/// Runs `body` in a SAVEPOINT. A check or an error undoes every change of the body.
pub fn phase(
    db: *Db,
    comptime savepoint: []const u8,
    context: anytype,
    comptime body: fn (*Phase, @TypeOf(context)) Error!void,
) Outcome {
    db.exec("SAVEPOINT " ++ savepoint) catch {
        say("The plugin could not start a phase. The database did not change.", .{});
        return .failed;
    };
    var current: Phase = .{ .db = db };
    var outcome: Outcome = .done;
    body(&current, context) catch |failure| {
        outcome = if (failure == error.Check) .aborted else .failed;
        switch (failure) {
            error.Check => say("A check failed in the step '{s}': {s}. The plugin undid the phase.", .{ current.name, current.reason }),
            error.OutOfMemory => say("There is not enough memory for the step '{s}'. The plugin undid the phase.", .{current.name}),
            error.Sql => {
                say("A database statement failed in the step '{s}'. The plugin undid the phase.", .{current.name});
                say("The statement starts with: {s}", .{db.failedSql()});
            },
        }
    };
    current.end(GetTickCount64());
    if (outcome == .done) {
        const started = GetTickCount64();
        if (db.exec("RELEASE " ++ savepoint)) |_| {
            noteSlow("commit", GetTickCount64() - started);
            return .done;
        } else |_| {
            say("The plugin could not commit the phase. It undid the phase.", .{});
            outcome = .failed;
        }
    }
    // SQLite 3.6.19 refuses ROLLBACK TO while another statement is active, but
    // it can still accept RELEASE then, and that keeps the half-done changes.
    // So release only after a rollback that worked.
    const closed = blk: {
        db.exec("ROLLBACK TO " ++ savepoint) catch break :blk false;
        db.exec("RELEASE " ++ savepoint) catch break :blk false;
        break :blk true;
    };
    if (!closed) {
        say("The plugin could not close the phase. The database can still be inside it.", .{});
        outcome = .stuck;
    }
    return outcome;
}
