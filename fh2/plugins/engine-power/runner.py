"""Runs the statements of engine_power.sql through Python's sqlite3 module.

It follows the same rules as the plugin (EO_EnginePower.c): a phase runs inside
one SAVEPOINT, '@requires' and '@when' statements are skipped when they do not
apply, an '@expect' check that fails undoes the phase, and so does an SQL error.
Used by the tests and by tools/engine_power.py.
"""
import sqlite3

import sql_expand

OK, ABORTED, FAILED = 'ok', 'aborted', 'failed'


def table_exists(con, name):
    return con.execute('SELECT COUNT(*) FROM sqlite_master WHERE name = ? COLLATE NOCASE', (name,)).fetchone()[0] > 0


def run_phase(con, phase, reverse=False, statements=None):
    """Run one phase. Returns (status, detail); detail is None or (index, step, message).

    The connection is switched to autocommit mode (isolation_level None) so the
    SAVEPOINT below is the only transaction boundary, as it is in the game.
    """
    statements = sql_expand.load() if statements is None else statements
    con.commit()
    con.isolation_level = None
    savepoint = 'ep_' + phase
    con.execute('SAVEPOINT ' + savepoint)
    status, detail = OK, None
    for index, statement in enumerate(statements):
        if statement.phase != phase:
            continue
        if statement.requires and not table_exists(con, statement.requires):
            continue
        if statement.when == 'reverse' and not reverse:
            continue
        try:
            rows = con.execute(statement.sql).fetchall()
        except sqlite3.Error as error:
            status, detail = FAILED, (index, statement.step, str(error))
            break
        if statement.expect:
            value = rows[0][0] if rows else None
            if value is None:
                status, detail = FAILED, (index, statement.step, 'check returned no value')
                break
            if (statement.expect == sql_expand.EXPECT_ZERO and value != 0) or \
                    (statement.expect == sql_expand.EXPECT_POSITIVE and value <= 0):
                status, detail = ABORTED, (index, statement.step, 'check returned %r' % (value,))
                break
    if status != OK:
        con.execute('ROLLBACK TO ' + savepoint)
    con.execute('RELEASE ' + savepoint)
    return status, detail


def run_model(con, statements=None):
    return run_phase(con, 'model', statements=statements)


def run_sort(con, strongest_first=True, statements=None):
    return run_phase(con, 'sort', reverse=not strongest_first, statements=statements)
