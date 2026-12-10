"""Checks engine_power.sql against what the game's SQLite 3.6.19 can parse.

Static checks cannot replace running the plugin in the game, but they catch the
usual traps: features added to SQLite after 2009. The functions a statement
really calls are taken from SQLite's own authorizer hook, not from a regex.
"""
import re
import sqlite3
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import sql_expand  # noqa: E402

# Scalar and aggregate functions that exist in SQLite 3.6.19 and are used here.
ALLOWED_FUNCTIONS = {'min', 'max', 'count', 'sum', 'coalesce', 'round', 'abs', 'length', 'nullif',
                     'ifnull'}

FORBIDDEN = [
    (r'\bWITH\b', 'WITH / common table expressions (3.8.3)'),
    (r'\bOVER\s*\(|\bPARTITION\s+BY\b|\bWINDOW\b', 'window functions (3.25)'),
    (r'\bRETURNING\b', 'RETURNING (3.35)'),
    (r'\bFILTER\s*\(', 'aggregate FILTER (3.30)'),
    (r'\bON\s+CONFLICT\b|\bDO\s+NOTHING\b', 'upsert (3.24)'),
    (r'\bIIF\s*\(|\bPRINTF\s*\(|\bFORMAT\s*\(|\bINSTR\s*\(|\bCHAR\s*\(|\bUNICODE\s*\(', 'newer scalar function'),
    (r'\bGENERATED\b|\bSTRICT\b|\bWITHOUT\s+ROWID\b', 'newer table feature'),
    (r'->', 'JSON operators'),
    (r'\bIS\s+(NOT\s+)?DISTINCT\b|\bNULLS\s+(FIRST|LAST)\b|\bMATERIALIZED\b', 'newer syntax'),
    (r'\bVALUES\s*\([^)]*\)\s*,\s*\(', 'multi-row VALUES (3.7.11)'),
    (r'\bALTER\s+TABLE\b|\bRENAME\b|\bDROP\s+COLUMN\b', 'ALTER TABLE changes'),
    (r'\bRIGHT\s+JOIN\b|\bFULL\s+(OUTER\s+)?JOIN\b', 'RIGHT/FULL JOIN (3.39)'),
    (r'\bROW_NUMBER\b|\bRANK\s*\(|\bDENSE_RANK\b|\bNTILE\b|\bLAG\s*\(|\bLEAD\s*\(', 'window function names'),
    (r'["`\[]', 'quoted identifiers (ambiguous in old versions)'),
    (r'[?:@$]\w', 'bound parameters (the plugin API cannot bind)'),
]


def _top_level_from(sql):
    """True if a FROM clause sits outside every parenthesis (UPDATE ... FROM)."""
    depth = 0
    for token in re.finditer(r'\(|\)|\bFROM\b', sql, flags=re.I):
        if token.group() == '(':
            depth += 1
        elif token.group() == ')':
            depth -= 1
        elif depth == 0:
            return True
    return False


def static_problems(statements):
    problems = []
    for index, st in enumerate(statements):
        text = re.sub(r"'[^']*'", "''", st.sql)  # ignore string literals
        where = 'statement %d (%s)' % (index, st.step)
        if not st.sql.isascii():
            problems.append('%s: non-ASCII text' % where)
        for pattern, label in FORBIDDEN:
            if re.search(pattern, text, flags=re.I):
                problems.append('%s: %s' % (where, label))
        if re.match(r'\s*UPDATE\b', text, flags=re.I) and _top_level_from(text):
            problems.append('%s: UPDATE ... FROM (3.33)' % where)
        if re.match(r'\s*DELETE\b', text, flags=re.I) and re.search(r'\bLIMIT\b', text, flags=re.I):
            problems.append('%s: DELETE ... LIMIT' % where)
        for term_count in (len(re.findall(r'\bUNION\b', text, flags=re.I)) + 1,):
            if term_count > 500:
                problems.append('%s: more than 500 compound SELECT terms' % where)
        if len(st.sql) > 4000:
            problems.append('%s: statement longer than 4000 characters' % where)
    return problems


def functions_used(con, statements, phase):
    """Run the phase on `con` while recording every SQL function that gets prepared."""
    seen, recursive = set(), []

    def authorizer(action, arg1, arg2, database, source):
        if action == sqlite3.SQLITE_FUNCTION:
            seen.add(arg2.lower())
        elif action == getattr(sqlite3, 'SQLITE_RECURSIVE', 33):
            recursive.append(arg1)
        return sqlite3.SQLITE_OK

    con.set_authorizer(authorizer)
    try:
        for st in statements:
            if st.phase != phase:
                continue
            if st.when == 'reverse':
                continue
            cur = con.execute(st.sql)
            cur.fetchall()
    finally:
        con.set_authorizer(None)
    return seen, recursive


if __name__ == '__main__':
    found = static_problems(sql_expand.load())
    print('\n'.join(found) if found else 'static lint: no problems')
    sys.exit(1 if found else 0)
