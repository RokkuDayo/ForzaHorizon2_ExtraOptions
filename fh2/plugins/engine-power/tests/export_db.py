"""Builds an in-memory SQLite database from an engine "export" dict.

The export layout is the one make_fixture.py produces (and the JSON export of a
real gamedbRC.slt has): one entry per engine with its Data_Engine row and the
rows of each List_UpgradeEngine* table.
"""
import sqlite3

DETAIL_TABLES = ['Camshaft', 'Displacement', 'Exhaust', 'Flywheel', 'FuelSystem', 'Ignition',
                 'Intake', 'Intercooler', 'Manifold', 'OilCooling', 'PistonsCompression',
                 'RestrictorPlate', 'TurboSingle', 'TurboTwin', 'TurboQuad', 'CSC', 'DSC', 'Valves']
CURVE_VALUES = 246


def _column_type(name, values, key):
    kinds = {type(v) for v in values if v is not None}
    if name == key and not kinds - {int}:
        return 'INTEGER PRIMARY KEY'
    if float in kinds:
        return 'REAL'
    if kinds == {int}:
        return 'INT'
    return 'TEXT'


def _create(con, table, rows, key='Id'):
    columns = list(rows[0].keys())
    ddl = ', '.join('[%s] %s' % (c, _column_type(c, [r.get(c) for r in rows], key)) for c in columns)
    con.execute('CREATE TABLE %s (%s)' % (table, ddl))
    for row in rows:
        con.execute('INSERT INTO %s(%s) VALUES(%s)' % (
            table, ','.join('[%s]' % c for c in columns), ','.join('?' * len(columns))),
            [row.get(c) for c in columns])


def build_db(export, absent=()):
    """`absent` names List_UpgradeEngine tables to leave out (like a minimal database)."""
    con = sqlite3.connect(':memory:')
    engines = export['engines']
    _create(con, 'Data_Engine', [e['engine'] for e in engines], key='EngineID')
    curves, seen = [], set()
    for e in engines:
        curve = e['upgrade_details'].get('selected_full_throttle_torque_curve')
        if curve and curve['TorqueCurveID'] not in seen:
            seen.add(curve['TorqueCurveID'])
            row = {'TorqueCurveID': curve['TorqueCurveID'], 'TorqueScale': curve['TorqueScale'],
                   'NumTorqueValues': curve['NumTorqueValues']}
            for i in range(CURVE_VALUES):
                row['v%d' % i] = curve.get('v%d' % i, 0.0)
            row['ZeroThrottleTorqueScale'] = curve.get('ZeroThrottleTorqueScale', 0.0)
            curves.append(row)
    _create(con, 'List_TorqueCurve', curves, key='TorqueCurveID')
    for table in DETAIL_TABLES:
        if table in absent:
            continue
        rows = []
        for e in engines:
            detail = e['upgrade_details'].get('List_UpgradeEngine' + table)
            if detail:
                rows.extend(detail['all_rows'])
        if rows:
            _create(con, 'List_UpgradeEngine' + table, rows)
    con.commit()
    return con
