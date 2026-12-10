"""Tests for the EO Engine Power plugin.

    python -m unittest discover -s tests          (from the plugin folder)

* the SQL (engine_power.sql) against an independent Python model, on invented
  engines that cover every odd case (make_fixture.py);
* hand-computed engines, so the formulas are checked from first principles;
* the engine-swap order and everything that must stay untouched;
* failure paths: every error or failed check must leave the database exactly as
  it was;
* the SQLite 3.6.19 lint (the game's SQLite is from 2009);
* the real plugin code (EO_EnginePower.c) driven by a native test host with a
  real SQLite, built with the system C compiler when there is one;
* optional: the model on a real export, FH2_ENGINE_EXPORT=/path/to/export.json;
* optional: both phases on a real database after the engine swap rows are added,
  FH2_GAMEDB=/path/to/gamedbRC.slt.
"""
import copy
import csv
import contextlib
import io
import json
import math
import os
import shutil
import sqlite3
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
PLUGIN = HERE.parent
sys.path.insert(0, str(PLUGIN))
sys.path.insert(0, str(HERE))

sys.path.insert(0, str(PLUGIN / 'tools'))

import check_graph_limits as limits_cli  # noqa: E402
import check_sim_peaks as sim_cli  # noqa: E402
import engine_power as tool  # noqa: E402
import export_db  # noqa: E402
import lint_sql  # noqa: E402
import make_fixture  # noqa: E402
import mod_expansion  # noqa: E402
import pe_info  # noqa: E402
import reference_model as ref  # noqa: E402
import runner  # noqa: E402
import sql_expand  # noqa: E402

KW_TO_HP = ref.KW_TO_HP
K = ref.RAD_PER_RPM_KW
SWAP_ROW = 'Id = 1073741824 + Ordinal * 32768 + EngineID'
EDGE = make_fixture.EDGE

# ---- worlds ------------------------------------------------------------------

_worlds = {}


def _pristine(kind):
    if kind not in _worlds:
        export = make_fixture.build_export()
        con = export_db.build_db(export)
        if kind == 'swaps':
            ids = [e['engine']['EngineID'] for e in export['engines']]
            mod_expansion.add_cars(con, ids, cars=40, swaps_per_car=2, seed=11)
            mod_expansion.expand(con)
        con.commit()
        _worlds[kind] = (export, con)
    return _worlds[kind]


_test_connections = []  # closed after every test


def connect(path=':memory:'):
    con = sqlite3.connect(path)
    _test_connections.append(con)
    return con


def clone(kind):
    """A private copy of a prebuilt in-memory database: 'plain' (engines only) or
    'swaps' (engines, cars and the engine-swap rows the mod adds)."""
    export, source = _pristine(kind)
    copy_ = connect()
    source.backup(copy_)
    return export, copy_


def build(export, absent=()):
    """A database made from an export; closed after the test."""
    con = export_db.build_db(export, absent=absent)
    _test_connections.append(con)
    return con


def class_clone(cls, kind):
    """Like clone(), for setUpClass: the copy lives until the class is done."""
    export, con = clone(kind)
    _test_connections.remove(con)
    cls.addClassCleanup(con.close)
    return export, con


def tearDownModule():
    for _, con in _worlds.values():
        con.close()
    _worlds.clear()


def to_file(con, path):
    disk = sqlite3.connect(str(path))
    con.backup(disk)
    disk.close()


def snapshot(con):
    """All tables and indexes with their rows: what a plugin could have changed."""
    schema = con.execute("SELECT type, name, tbl_name FROM sqlite_master ORDER BY type, name").fetchall()
    data = {}
    for _, name, _ in [row for row in schema if row[0] == 'table']:
        data[name] = con.execute('SELECT * FROM "%s" ORDER BY rowid' % name).fetchall()
    return schema, data


def table_names(con):
    return {r[0] for r in con.execute("SELECT name FROM sqlite_master WHERE type='table'")}


def swap_rows(con):
    return con.execute('SELECT Id, Ordinal, Level, EngineID, IsStock, ManufacturerID, Price, MassDiff, '
                       'WeightDistDiff, DragScale, WindInstabilityScale FROM List_UpgradeEngine WHERE '
                       + SWAP_ROW + ' ORDER BY Id').fetchall()


def other_rows(con):
    return con.execute('SELECT * FROM List_UpgradeEngine WHERE NOT (' + SWAP_ROW + ') ORDER BY Id').fetchall()


def engine_levels(con):
    return {engine: level for _, _, level, engine, *_ in swap_rows(con)}


def hp_keys(con):
    return {eid: hp for eid, hp in con.execute('SELECT EngineID, Hp FROM FH2_EnginePower')}


def expected_global_order(con, strongest_first=True):
    keys = hp_keys(con)
    engines = sorted(engine_levels(con))
    order = sorted(engines, key=lambda e: (-keys.get(e, -1.0), e))
    return order if strongest_first else order[::-1]


def peaks_of(con, engine_id):
    row = con.execute('SELECT Kw, Hp, HpRpm, HpOpt, Nm, NmRpm, NaHp, NaNm, Redline, RankHp '
                      'FROM FH2_EnginePower WHERE EngineID = ?', (engine_id,)).fetchone()
    options = {r[0]: r[1:] for r in con.execute(
        'SELECT OptId, Hp, HpRpm, Nm, NmRpm FROM FH2_EnginePowerOption WHERE EngineID = ?', (engine_id,))}
    return row, options


def levels_by_car(con):
    out = {}
    for _, ordinal, level, *_ in swap_rows(con):
        out.setdefault(ordinal, set()).add(level)
    return out


class Checks(unittest.TestCase):
    """Assertions shared by the Python and the native tests."""

    def tearDown(self):
        while _test_connections:
            _test_connections.pop().close()

    def assert_sorted(self, con, before, strongest_first=True):
        """`before` is the swap-row list taken before the sort ran."""
        after = swap_rows(con)
        self.assertEqual(len(after), len(before))
        columns = lambda rows: [(r[0], r[1], r[3], r[4], r[5], r[6], r[7], r[8], r[9], r[10]) for r in rows]
        self.assertEqual(columns(after), columns(before), 'only Level may change on a swap row')
        old_levels, new_levels = {}, engine_levels(con)
        for _, _, level, engine, *_ in before:
            old_levels[engine] = level
        self.assertEqual(set(old_levels.values()), set(new_levels.values()),
                         'the set of Level values must stay the same')
        self.assertEqual(len(set(new_levels.values())), len(new_levels), 'one Level per engine')
        for _, _, level, engine, *_ in after:
            self.assertEqual(new_levels[engine], level, 'every swap row of an engine shares its Level')
        order = expected_global_order(con, strongest_first)
        per_car = {}
        for _, ordinal, level, engine, *_ in after:
            per_car.setdefault(ordinal, []).append((level, engine))
        for ordinal, rows in per_car.items():
            have = [e for _, e in sorted(rows)]
            want = [e for e in order if e in set(have)]
            self.assertEqual(have, want, 'car %d is not in power order' % ordinal)
        duplicates = con.execute('SELECT COUNT(*) FROM (SELECT 1 FROM List_UpgradeEngine GROUP BY Ordinal, Level '
                                 'HAVING COUNT(*) > 1)').fetchone()[0]
        self.assertEqual(duplicates, 0, 'a car has two rows on one Level')
        self.assertEqual(con.execute('PRAGMA integrity_check').fetchone()[0], 'ok')

    def assert_no_scratch(self, con):
        self.assertEqual([n for n in table_names(con) if n.startswith('FH2_EP_')], [])

    def assert_matches_reference(self, export, con):
        power = {r[0]: r for r in con.execute(
            'SELECT EngineID, Kw, Hp, HpRpm, HpOpt, Nm, NmRpm, NaHp, NaNm, Redline, RankHp FROM FH2_EnginePower')}
        options = {}
        for eid, oid, hp, hp_rpm, nm, nm_rpm in con.execute(
                'SELECT EngineID, OptId, Hp, HpRpm, Nm, NmRpm FROM FH2_EnginePowerOption'):
            options.setdefault(eid, {})[oid] = (nm, nm_rpm, hp, hp_rpm)
        problems = []
        for e in export['engines']:
            eid = e['engine']['EngineID']
            if not ref.usable(e):
                if eid in power or eid in options:
                    problems.append('%d: modelled, but the reference excludes it' % eid)
                continue
            if eid not in power:
                problems.append('%d: excluded, but the reference models it' % eid)
                continue
            result, best = ref.model(e)
            if set(result) != set(options[eid]):
                problems.append('%d: options %s, reference %s' % (eid, sorted(options[eid]), sorted(result)))
                continue
            for opt, (torque, torque_rpm, kw, kw_rpm) in result.items():
                nm, nm_rpm, hp, hp_rpm = options[eid][opt]
                if not (math.isclose(hp, kw * KW_TO_HP, rel_tol=1e-9, abs_tol=1e-9) and
                        math.isclose(nm, torque, rel_tol=1e-9, abs_tol=1e-9) and
                        hp_rpm == kw_rpm and nm_rpm == torque_rpm):
                    problems.append('%d option %d: sql %s, reference %s' % (
                        eid, opt, (nm, nm_rpm, hp, hp_rpm), (torque, torque_rpm, kw * KW_TO_HP, kw_rpm)))
            if power[eid][4] != best:
                problems.append('%d: best option %s, reference %s' % (eid, power[eid][4], best))
            if power[eid][9] != ref.camshaft(e)['RedlineRPM']:
                problems.append('%d: redline %s' % (eid, power[eid][9]))
        self.assertEqual(problems, [])
        return power, options


# ---- the model ---------------------------------------------------------------

class ModelMatchesReference(Checks):
    def test_all_fixture_engines(self):
        export, con = clone('plain')
        self.assertEqual(runner.run_model(con), (runner.OK, None))
        power, _ = self.assert_matches_reference(export, con)
        self.assertGreater(len(power), 40)
        self.assert_no_scratch(con)

    def test_tables_that_a_database_may_lack(self):
        base, _ = _pristine('plain')
        cases = [(t,) for t in make_fixture.PART_TABLES] + [
            ('Intercooler',), ('TurboSingle',), ('TurboTwin',), ('TurboQuad',), ('CSC',), ('DSC',),
            ('TurboSingle', 'TurboTwin', 'TurboQuad', 'CSC', 'DSC'), ('Intercooler', 'Manifold')]
        for absent in cases:
            with self.subTest(absent=absent):
                export = copy.deepcopy(base)
                for e in export['engines']:
                    for table in absent:
                        e['upgrade_details'].pop('List_UpgradeEngine' + table, None)
                con = build(export, absent=absent)
                self.assertEqual(runner.run_model(con), (runner.OK, None))
                self.assert_matches_reference(export, con)

    def test_public_tables(self):
        _, con = clone('plain')
        runner.run_model(con)
        columns = lambda t: [r[1] for r in con.execute('PRAGMA table_info(%s)' % t)]
        self.assertEqual(columns('FH2_EnginePower'), ['EngineID', 'Kw', 'Hp', 'HpRpm', 'HpOpt', 'Nm', 'NmRpm',
                                                      'NaHp', 'NaNm', 'Redline', 'RankHp'])
        self.assertEqual(columns('FH2_EnginePowerOption'), ['EngineID', 'OptId', 'Hp', 'HpRpm', 'Nm', 'NmRpm'])

    def test_ranks(self):
        _, con = clone('plain')
        runner.run_model(con)
        rows = con.execute('SELECT RankHp, Hp, EngineID FROM FH2_EnginePower ORDER BY RankHp').fetchall()
        self.assertEqual([r[0] for r in rows], list(range(1, len(rows) + 1)))
        self.assertEqual([(-r[1], r[2]) for r in rows], sorted((-r[1], r[2]) for r in rows))

    def test_samples_stay_on_the_rpm_grid(self):
        _, con = clone('plain')
        runner.run_model(con)
        for eid, hp_rpm, nm_rpm, redline in con.execute(
                'SELECT EngineID, HpRpm, NmRpm, Redline FROM FH2_EnginePower'):
            self.assertTrue(1000 <= hp_rpm <= redline and hp_rpm % 50 == 0, eid)
            self.assertTrue(1000 <= nm_rpm <= redline and nm_rpm % 50 == 0, eid)
        for eid, opt, hp_rpm, nm_rpm in con.execute('SELECT EngineID, OptId, HpRpm, NmRpm FROM FH2_EnginePowerOption'):
            self.assertTrue(hp_rpm % 50 == 0 and nm_rpm % 50 == 0, (eid, opt))


class HandCheckedEngines(Checks):
    """Numbers worked out on paper from the model, not through the reference code."""

    @classmethod
    def setUpClass(cls):
        _, cls.con = class_clone(cls, 'plain')
        runner.run_model(cls.con)

    def test_naturally_aspirated(self):
        # flat curve 1.0, scale 100 N*m, Intake +0.10 and Exhaust +0.05 add up to x1.15
        row, options = peaks_of(self.con, EDGE['KNOWN_NA'])
        torque = 100.0 * (1 + 0.10 + 0.05)
        self.assertEqual(set(options), {0})
        self.assertAlmostEqual(row[4], torque, places=9)
        self.assertEqual(row[5], 1000)  # a tie goes to the lowest rpm
        self.assertEqual(row[2:4], (6000, 0))
        self.assertAlmostEqual(row[1], torque * 6000 * K * KW_TO_HP, places=9)
        self.assertEqual((row[6], row[7]), (row[1], row[4]))

    def test_turbo_with_intercooler(self):
        # F = A + (Max - 1) * IC + (Rob - 1): the boost is flat and adds to A
        # (no parts here, so A = 1): 1 + (2.0 - 1) * 1.5 + (0.5 - 1) = 2.0
        factor = 1.0 + (2.0 - 1.0) * 1.5 + (0.5 - 1.0)
        row, options = peaks_of(self.con, EDGE['KNOWN_TURBO'])
        self.assertEqual(set(options), {0, 1})
        self.assertAlmostEqual(options[0][2], 100.0, places=9)
        self.assertAlmostEqual(options[1][2], 100.0 * factor, places=9)
        self.assertEqual(options[1][3], 1000)  # flat torque: a tie goes to the lowest rpm
        self.assertEqual(options[1][1], 6000)
        self.assertAlmostEqual(options[1][0], 100.0 * factor * 6000 * K * KW_TO_HP, places=9)
        self.assertEqual(row[3], 1)  # the turbo beats the engine without one
        self.assertAlmostEqual(row[1], options[1][0], places=9)
        self.assertAlmostEqual(row[6], options[0][0], places=9)  # NaHp
        self.assertGreater(row[1], row[6])

    def test_turbo_gain_adds_to_the_part_gains(self):
        # eight parts of +0.04 each: A = 1.32; the top intercooler is 1.08, the turbo row has
        # Max 1.9 and Rob 0.9. Added: 1.32 + 0.9 * 1.08 - 0.1; multiplied it would be 1.32 * 1.972.
        gain = 1.0 + 8 * 0.04
        factor = gain + (1.9 - 1.0) * 1.08 + (0.9 - 1.0)
        for name in ('WINDOW_A', 'WINDOW_B'):
            with self.subTest(name):
                _, options = peaks_of(self.con, EDGE[name])
                self.assertAlmostEqual(options[1][0] / options[0][0], factor / gain, places=9)
                self.assertAlmostEqual(options[1][2] / options[0][2], factor / gain, places=9)

    def test_supercharger(self):
        # F = A + (IC * (Zero + (Redline - Zero) * rpm / redline) - 1) + (Rob - 1); the boost doubles
        # at the redline and the intercooler (x1.5) scales it: 1 + (1.5 * 2 - 1) = 3
        row, options = peaks_of(self.con, EDGE['KNOWN_SC'])
        self.assertEqual(set(options), {0, 4})
        self.assertAlmostEqual(options[4][2], 300.0, places=9)
        self.assertEqual((options[4][1], options[4][3]), (6000, 6000))
        self.assertAlmostEqual(options[4][0], 300.0 * 6000 * K * KW_TO_HP, places=9)
        self.assertEqual(row[3], 4)


class OddCases(Checks):
    @classmethod
    def setUpClass(cls):
        cls.export, cls.con = class_clone(cls, 'plain')
        runner.run_model(cls.con)

    def power(self, name):
        return peaks_of(self.con, EDGE[name])

    def test_naturally_aspirated_only(self):
        row, options = self.power('NA_ONLY')
        self.assertEqual(set(options), {0})
        self.assertEqual((row[3], row[1]), (0, row[6]))

    def test_redline_off_the_grid(self):
        row, options = self.power('ODD_REDLINE')
        self.assertEqual(row[8], 7225)
        self.assertTrue(all(v[1] <= 7225 and v[1] % 50 == 0 for v in options.values()))

    def test_curve_shorter_than_the_redline_stays_flat(self):
        # Valid samples end at 3800 rpm; torque holds its last value up to the 6000 rpm
        # redline, so power keeps rising and peaks at the redline.
        row, options = self.power('SHORT_CURVE')
        self.assertEqual(options[0][1], 6000)

    def test_curve_with_one_valid_sample(self):
        row, options = self.power('MIN_CURVE')
        self.assertEqual((options[0][1], options[0][3]), (3000, 1000))

    def test_equal_torque_everywhere_peaks_at_the_lowest_rpm(self):
        row, options = self.power('FLAT_TORQUE')
        self.assertEqual(options[0][3], 1000)

    def test_tied_top_rows_use_the_lowest_camshaft_id(self):
        row, options = self.power('TIED_TOP')
        self.assertEqual(row[8], 7000)  # the other top row says 9000 rpm and names no curve
        self.assertIn(1, options)  # the usable turbo row at the top Level counts

    def test_engines_without_data_get_no_power_row(self):
        for name in ('NO_CURVE', 'LOW_REDLINE', 'NO_CAMSHAFT'):
            with self.subTest(name):
                row, options = self.power(name)
                self.assertIsNone(row)
                self.assertEqual(options, {})

    def test_unusable_induction_rows_are_ignored(self):
        row, options = self.power('BAD_TURBO')
        self.assertEqual(set(options), {0})

    def test_every_induction_kind(self):
        row, options = self.power('ALL_INDUCTION')
        self.assertEqual(set(options), {0, 1, 2, 3, 4, 5})

    def test_zero_rob_takes_away_a_full_one_but_null_counts_as_one(self):
        # RobScale 0.0 adds (0 - 1) to F; NULL counts as 1.0 and adds nothing. A = 1.32, IC = 1.08.
        gain = 1.0 + 8 * 0.04
        zero_row, zero = self.power('ZERO_ROB')
        turbo_factor = gain + (1.7 - 1.0) * 1.08 + (0.0 - 1.0)
        self.assertAlmostEqual(zero[1][2] / zero[0][2], turbo_factor / gain, places=9)
        self.assertAlmostEqual(zero[1][0] / zero[0][0], turbo_factor / gain, places=9)
        self.assertLess(zero[5][2], zero[0][2])  # the DSC at Rob 0 is weaker than no DSC
        self.assertEqual(zero_row[3], 0)
        null_row, null = self.power('NULL_ROB')
        null_factor = gain + (1.7 - 1.0) * 1.08
        self.assertAlmostEqual(null[1][2] / null[0][2], null_factor / gain, places=9)
        self.assertGreater(null[5][0], null[0][0])

    def test_equal_power_ranks_by_engine_id(self):
        a, _ = self.power('TWIN_A')
        b, _ = self.power('TWIN_B')
        self.assertEqual(a[1], b[1])
        self.assertEqual(b[9], a[9] + 1)

    def test_turbo_window_columns_do_not_matter(self):
        # WINDOW_A and WINDOW_B differ only in MinScale, PowerMinScale and PowerMaxScale
        a_row, a = self.power('WINDOW_A')
        b_row, b = self.power('WINDOW_B')
        self.assertEqual(a, b)
        self.assertEqual(a_row[:-1], b_row[:-1])  # everything but the rank
        self.assertEqual(a_row[3], 1)

    def test_missing_intercooler_counts_as_one(self):
        export, _ = _pristine('plain')
        engine = next(e for e in export['engines'] if e['engine']['EngineID'] == EDGE['NO_INTERCOOLER'])
        self.assertNotIn('List_UpgradeEngineIntercooler', engine['upgrade_details'])
        row, options = self.power('NO_INTERCOOLER')
        self.assertIn(2, options)

    def test_restrictor_plates_do_not_matter(self):
        base, _ = _pristine('plain')
        export = copy.deepcopy(base)
        touched = 0
        for e in export['engines']:
            plates = e['upgrade_details'].get('List_UpgradeEngineRestrictorPlate')
            if plates:
                touched += 1
                for row in plates['all_rows']:
                    row['TorqueScale'] = 99.0
        self.assertGreater(touched, 0)
        con = build(export)
        runner.run_model(con)
        self.assert_matches_reference(export, con)


# ---- the engine-swap order -----------------------------------------------------

class SwapOrder(Checks):
    def sorted_world(self, strongest_first=True):
        export, con = clone('swaps')
        self.assertEqual(runner.run_model(con), (runner.OK, None))
        before, others = swap_rows(con), other_rows(con)
        self.assertGreater(len(before), 1000)
        self.assertEqual(runner.run_sort(con, strongest_first), (runner.OK, None))
        self.assertEqual(other_rows(con), others, 'authored rows must not change')
        return con, before

    def test_strongest_first(self):
        con, before = self.sorted_world(True)
        self.assert_sorted(con, before, True)
        self.assert_no_scratch(con)

    def test_weakest_first(self):
        con, before = self.sorted_world(False)
        self.assert_sorted(con, before, False)

    def test_engines_without_power_data_come_last(self):
        con, _ = self.sorted_world(True)
        levels = engine_levels(con)
        modelled = set(hp_keys(con)) & set(levels)
        unmodelled = [e for e in levels if e not in modelled]
        self.assertTrue(unmodelled)
        self.assertGreater(min(levels[e] for e in unmodelled), max(levels[e] for e in modelled))

    def test_the_level_range_is_kept(self):
        export, con = clone('swaps')
        runner.run_model(con)
        before = engine_levels(con)
        runner.run_sort(con)
        after = engine_levels(con)
        self.assertEqual((min(before.values()), max(before.values())), (min(after.values()), max(after.values())))

    def test_second_run_changes_nothing_more(self):
        con, _ = self.sorted_world(True)
        once = snapshot(con)
        self.assertEqual(runner.run_sort(con), (runner.OK, None))
        self.assertEqual(snapshot(con), once)

    def test_flip_order(self):
        export, con = clone('swaps')
        runner.run_model(con)
        before = swap_rows(con)
        runner.run_sort(con, strongest_first=True)
        runner.run_sort(con, strongest_first=False)
        self.assert_sorted(con, before, False)


# ---- failures must undo everything ----------------------------------------------

class FailureUndo(Checks):
    def test_sql_error_in_the_model_phase(self):
        _, con = clone('plain')
        con.execute('CREATE TABLE FH2_EP_Digit(X)')  # name taken: the 'rpm grid' step fails
        before = snapshot(con)
        status, detail = runner.run_model(con)
        self.assertEqual((status, detail[1]), (runner.FAILED, 'rpm grid'))
        self.assertEqual(snapshot(con), before)

    def test_failed_check_in_the_model_phase(self):
        _, con = clone('plain')
        con.execute('UPDATE List_UpgradeEngineCamshaft SET RedlineRPM = 500')  # nothing left to model
        before = snapshot(con)
        status, detail = runner.run_model(con)
        self.assertEqual((status, detail[1]), (runner.ABORTED, 'engine constants'))
        self.assertEqual(snapshot(con), before)

    def test_second_model_run_is_undone(self):
        _, con = clone('plain')
        runner.run_model(con)
        before = snapshot(con)
        self.assertEqual(runner.run_model(con)[0], runner.FAILED)  # public tables already exist
        self.assertEqual(snapshot(con), before)

    def test_missing_required_table(self):
        _, con = clone('plain')
        con.execute('DROP TABLE List_UpgradeEngineCamshaft')
        before = snapshot(con)
        self.assertEqual(runner.run_model(con)[0], runner.FAILED)
        self.assertEqual(snapshot(con), before)

    def test_engine_with_two_levels_stops_the_sort(self):
        _, con = clone('swaps')
        runner.run_model(con)
        row = swap_rows(con)[0]
        con.execute('UPDATE List_UpgradeEngine SET Level = Level + 1 WHERE Id = ?', (row[0],))
        before = snapshot(con)
        status, detail = runner.run_sort(con)
        self.assertEqual((status, detail[1]), (runner.ABORTED, 'sort domain'))
        self.assertEqual(snapshot(con), before)

    def test_level_collision_stops_the_sort(self):
        _, con = clone('swaps')
        runner.run_model(con)
        trial = connect()
        con.backup(trial)
        runner.run_sort(trial)
        old, new = levels_by_car(con), levels_by_car(trial)
        car, level = next((c, min(new[c] - old[c])) for c in sorted(old) if new[c] - old[c])
        con.execute('INSERT INTO List_UpgradeEngine(Id, Ordinal, Level, EngineID, IsStock) VALUES(777000, ?, ?, 1, 0)',
                    (car, level))
        con.commit()
        before = snapshot(con)
        status, detail = runner.run_sort(con)
        self.assertEqual((status, detail[1]), (runner.ABORTED, 'apply order'))
        self.assertEqual(snapshot(con), before)


# ---- the SQL parser and the SQLite 3.6.19 lint ------------------------------------

class Parser(unittest.TestCase):
    def test_loops_and_directives(self):
        text = ('-- @phase model\n-- @step one\n-- @for a,b in x,1 y,2\n-- @requires T{a}\n'
                'SELECT {b} FROM T{a}\n  WHERE 1;\n-- @end\n-- @expect >0\nSELECT 1;\n')
        got = sql_expand.parse(text)
        self.assertEqual([(s.requires, s.sql) for s in got[:2]],
                         [('Tx', 'SELECT 1 FROM Tx WHERE 1'), ('Ty', 'SELECT 2 FROM Ty WHERE 1')])
        self.assertEqual((got[2].expect, got[2].step, got[2].phase), (sql_expand.EXPECT_POSITIVE, 'one', 'model'))

    def test_ranges(self):
        text = '-- @phase sort\n-- @for i in 0..3\nSELECT {i};\n-- @end\n'
        self.assertEqual([s.sql for s in sql_expand.parse(text)], ['SELECT 0', 'SELECT 1', 'SELECT 2', 'SELECT 3'])

    def test_mistakes_are_rejected(self):
        bad = ['-- @phase model\n-- @bogus\nSELECT 1;\n',
               '-- @phase model\n-- @for i in 1 2\nSELECT {i};\n',
               '-- @phase model\nSELECT 1 -- note\n;\n',
               '-- @phase model\nSELECT 1; SELECT 2;\n',
               '-- @phase nowhere\nSELECT 1;\n',
               '-- @phase model\n-- @expect maybe\nSELECT 1;\n',
               '-- @phase model\nSELECT 1\n',
               'SELECT 1;\n',
               '-- @phase model\n-- @end\n']
        for text in bad:
            with self.subTest(text=text):
                with self.assertRaises(sql_expand.SqlError):
                    sql_expand.parse(text)

    def test_shipped_sql(self):
        statements = sql_expand.load()
        self.assertGreater(len(statements), 100)
        for st in statements:
            self.assertTrue(st.step, st.sql)
        self.assertEqual({s.phase for s in statements}, {'model', 'sort'})

    def test_c_header(self):
        header = sql_expand.c_header(sql_expand.load())
        self.assertIn('EP_STATEMENT_COUNT', header)
        self.assertEqual(header.count('\n    {'), len(sql_expand.load()))


class Lint(Checks):
    def test_shipped_sql_has_no_post_2009_features(self):
        self.assertEqual(lint_sql.static_problems(sql_expand.load()), [])

    def test_functions_are_old_enough(self):
        statements = sql_expand.load()
        export, con = clone('swaps')
        used, recursive = lint_sql.functions_used(con, statements, 'model')
        used_sort, recursive_sort = lint_sql.functions_used(con, statements, 'sort')
        self.assertEqual(recursive + recursive_sort, [])
        unknown = (used | used_sort) - lint_sql.ALLOWED_FUNCTIONS
        self.assertEqual(unknown, set())
        self.assertTrue({'max', 'min', 'count', 'sum', 'coalesce'} <= (used | used_sort))

    def test_the_lint_catches_what_it_should(self):
        def one(sql):
            return lint_sql.static_problems([sql_expand.Statement('model', 'x', None, None, None, sql)])

        bad = ['WITH t AS (SELECT 1) SELECT * FROM t',
               'SELECT ROW_NUMBER() OVER (ORDER BY 1) FROM t',
               'SELECT printf(\'%d\', 1)',
               'SELECT instr(\'a\', \'b\')',
               'INSERT INTO t VALUES (1), (2)',
               'UPDATE t SET a = b.a FROM b WHERE t.id = b.id',
               'INSERT INTO t SELECT 1 ON CONFLICT DO NOTHING',
               'SELECT "quoted" FROM t',
               'SELECT [bracket] FROM t',
               'SELECT ?1',
               'SELECT :name',
               'SELECT a -> b FROM t',
               'ALTER TABLE t ADD COLUMN c',
               'SELECT iif(1, 2, 3)',
               'SELECT * FROM a RIGHT JOIN b ON 1',
               "SELECT 'café'",
               'DELETE FROM t LIMIT 1']
        for sql in bad:
            with self.subTest(sql=sql):
                self.assertTrue(one(sql), 'not flagged: ' + sql)
        for sql in ['SELECT MAX(a, b) FROM t', "SELECT 'a b' FROM t WHERE x IN (SELECT 1)",
                    'UPDATE t SET a = (SELECT b FROM u WHERE u.id = t.id)',
                    'INSERT OR IGNORE INTO t SELECT a FROM u ORDER BY b']:
            with self.subTest(sql=sql):
                self.assertEqual(one(sql), [], 'wrongly flagged: ' + sql)

    def test_the_function_check_sees_newer_functions(self):
        con = connect()
        statement = sql_expand.Statement('model', 'x', None, None, None, "SELECT upper('a'), lower('B'), length('c')")
        used, _ = lint_sql.functions_used(con, [statement], 'model')
        self.assertEqual(used, {'upper', 'lower', 'length'})
        self.assertTrue(used - lint_sql.ALLOWED_FUNCTIONS)


# ---- the real plugin code on a native host -------------------------------------------

def _find_compiler():
    for name in ('cc', 'gcc', 'clang'):
        path = shutil.which(name)
        if path:
            return path
    return None


class NullCurve(Checks):
    """An engine whose torque curve holds only NULLs must not get a rank."""

    def test_engine_with_no_usable_samples_has_no_result_and_no_rank(self):
        export, con = clone('plain')
        victim = EDGE['NA_ONLY']
        curve = con.execute('SELECT TorqueCurveFullThrottleID FROM List_UpgradeEngineCamshaft '
                            'WHERE EngineID = ? ORDER BY Level DESC, Id', (victim,)).fetchone()[0]
        # the curve may be shared; give the victim its own copy that is all NULL
        columns = [r[1] for r in con.execute('PRAGMA table_info(List_TorqueCurve)')]
        new_id = con.execute('SELECT MAX(TorqueCurveID) + 1 FROM List_TorqueCurve').fetchone()[0]
        values = [str(new_id) if c == 'TorqueCurveID' else 'NULL' if c.startswith('v') else c for c in columns]
        con.execute('INSERT INTO List_TorqueCurve(%s) SELECT %s FROM List_TorqueCurve WHERE TorqueCurveID = %d'
                    % (', '.join(columns), ', '.join(values), curve))
        con.execute('UPDATE List_UpgradeEngineCamshaft SET TorqueCurveFullThrottleID = ? WHERE EngineID = ?',
                    (new_id, victim))
        con.commit()
        self.assertEqual(runner.run_model(con), (runner.OK, None))
        self.assertIsNone(con.execute('SELECT 1 FROM FH2_EnginePower WHERE EngineID = ?', (victim,)).fetchone())
        self.assertIsNone(con.execute('SELECT 1 FROM FH2_EnginePowerOption WHERE EngineID = ?', (victim,)).fetchone())
        ranks = sorted(r[0] for r in con.execute('SELECT RankHp FROM FH2_EnginePower'))
        self.assertEqual(ranks, list(range(1, len(ranks) + 1)), 'ranks stay 1..n with no duplicate rank 1')
        self.assertGreater(len(ranks), 3)


class NativePlugin(Checks):
    """Compiles EO_EnginePower.c against a test host with a real libsqlite3."""

    host = None
    skip_reason = None

    @classmethod
    def setUpClass(cls):
        cls.work = Path(tempfile.mkdtemp(prefix='ep_native_'))
        compiler = _find_compiler()
        if not compiler:
            cls.skip_reason = 'no C compiler'
            return
        (cls.work / 'engine_power_sql.h').write_text(sql_expand.c_header(sql_expand.load()),
                                                     encoding='utf-8', newline='\n')
        base = [compiler, '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                '-I', str(PLUGIN / 'sdk'), '-I', str(HERE / 'winstub'), '-I', str(cls.work),
                str(HERE / 'host_main.c'), str(PLUGIN / 'EO_EnginePower.c'), '-lsqlite3']
        failures = []
        for extra in (['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined'], []):
            host = cls.work / 'host_main'
            result = subprocess.run(base + extra + ['-o', str(host)], capture_output=True, text=True)
            if result.returncode == 0:
                cls.host = host
                cls.sanitized = bool(extra)
                return
            failures.append(result.stderr.strip()[-400:])
        cls.skip_reason = 'could not build the native host (is libsqlite3 development installed?): ' + failures[-1]

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.work, ignore_errors=True)

    def setUp(self):
        if self.host is None:
            self.skipTest(self.skip_reason or 'no native host')

    def run_host(self, con, *flags, **settings):
        path = self.work / 'test.db'
        if path.exists():
            path.unlink()
        to_file(con, path)
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0')
        for key, value in settings.items():
            env['EP_TEST_' + key] = str(value)
        result = subprocess.run([str(self.host), str(path)] + list(flags), capture_output=True, text=True,
                                env=env, timeout=600)
        disk = connect(str(path))
        return result, disk

    def lines(self, result):
        return [l for l in result.stdout.replace('\r', '').split('\n') if l]

    def test_full_run_matches_the_python_runner(self):
        export, con = clone('swaps')
        before_swaps = swap_rows(con)
        result, disk = self.run_host(con, 'twice')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        out = self.lines(result)
        self.assertIn('host: update #1 returned 1', out)
        self.assertIn('host: update #2 returned 1', out)
        self.assertEqual(sum('power table built' in l for l in out), 1, 'second call must skip')
        self.assertTrue(any('engine swaps ordered strongest first' in l for l in out), out)
        self.assertTrue(all(l.startswith(('ENGINE POWER: ', 'host: ')) for l in out), out)
        usable = sum(ref.usable(e) for e in export['engines'])
        self.assertIn('ENGINE POWER: power table built for %d engines.' % usable, out)
        self.assert_matches_reference(export, disk)
        self.assert_sorted(disk, before_swaps, True)
        self.assert_no_scratch(disk)
        python_side = clone('swaps')[1]
        runner.run_model(python_side)
        runner.run_sort(python_side)
        self.assertEqual(swap_rows(disk), swap_rows(python_side))
        native = disk.execute('SELECT * FROM FH2_EnginePower ORDER BY EngineID').fetchall()
        python = python_side.execute('SELECT * FROM FH2_EnginePower ORDER BY EngineID').fetchall()
        self.assertEqual(len(native), len(python))
        for a, b in zip(native, python):  # SQLite versions may sum in a different order: ulp differences
            for x, y in zip(a, b):
                self.assertTrue(x == y or math.isclose(x, y, rel_tol=1e-9), (a, b))

    def test_weakest_first_setting(self):
        _, con = clone('swaps')
        before = swap_rows(con)
        result, disk = self.run_host(con, StrongestFirst=0)
        self.assertEqual(result.returncode, 0)
        self.assertTrue(any('weakest first' in l for l in self.lines(result)))
        self.assert_sorted(disk, before, False)

    def test_sort_can_be_switched_off(self):
        _, con = clone('swaps')
        before = swap_rows(con)
        result, disk = self.run_host(con, SortSwaps=0)
        self.assertEqual(result.returncode, 0)
        self.assertEqual(swap_rows(disk), before)
        self.assertIn('FH2_EnginePower', table_names(disk))
        self.assertTrue(any('power table only' in l for l in self.lines(result)))

    def test_disabled_plugin_touches_nothing(self):
        _, con = clone('swaps')
        before = snapshot(con)
        result, disk = self.run_host(con, Enabled=0)
        self.assertEqual(result.returncode, 0)
        self.assertEqual(snapshot(disk), before)
        self.assertTrue(any('disabled in the INI' in l for l in self.lines(result)))

    def test_database_without_swap_rows(self):
        export, con = clone('plain')
        result, disk = self.run_host(con)
        self.assertEqual(result.returncode, 0)
        self.assertTrue(any('nothing to order' in l for l in self.lines(result)))
        self.assert_matches_reference(export, disk)

    def test_database_without_engine_tables(self):
        con = connect()
        con.execute('CREATE TABLE Data_Car(Id INTEGER PRIMARY KEY)')
        before = snapshot(con)
        result, disk = self.run_host(con)
        self.assertEqual(result.returncode, 0)
        self.assertTrue(any('no engine tables' in l for l in self.lines(result)))
        self.assertEqual(snapshot(disk), before)

    def test_sql_error_is_undone_and_reported(self):
        _, con = clone('swaps')
        con.execute('CREATE TABLE FH2_EP_Digit(X)')
        con.commit()
        before = snapshot(con)
        result, disk = self.run_host(con)
        self.assertEqual(result.returncode, 4)  # update returned FALSE
        out = '\n'.join(self.lines(result))
        self.assertIn("a statement failed in step 'rpm grid'", out)
        self.assertIn('that phase was undone', out)
        self.assertIn('the database is unchanged', out)
        self.assertIn('host: update #1 returned 0', out)
        self.assertEqual(snapshot(disk), before)

    def test_failed_check_is_not_an_error(self):
        _, con = clone('swaps')
        con.execute('UPDATE List_UpgradeEngineCamshaft SET RedlineRPM = 500')
        con.commit()
        before = snapshot(con)
        result, disk = self.run_host(con)
        self.assertEqual(result.returncode, 0)  # nothing to model is not a failure
        out = '\n'.join(self.lines(result))
        self.assertIn("a check failed in step 'engine constants'", out)
        self.assertEqual(snapshot(disk), before)

    def test_a_failed_table_lookup_is_a_failure_not_a_missing_table(self):
        _, con = clone('swaps')
        before = snapshot(con)
        result, disk = self.run_host(con, FAILSQL='FROM sqlite_master')
        self.assertEqual(result.returncode, 4)
        out = '\n'.join(self.lines(result))
        self.assertIn("could not read the database's table list; nothing was changed.", out)
        self.assertIn('host: update #1 returned 0', out)
        self.assertEqual(snapshot(disk), before)

    def test_a_failed_lookup_inside_a_phase_undoes_the_phase(self):
        _, con = clone('swaps')
        before = snapshot(con)
        result, disk = self.run_host(con, FAILSQL="name='List_UpgradeEngineDisplacement'")
        self.assertEqual(result.returncode, 4)
        out = '\n'.join(self.lines(result))
        self.assertIn('a statement failed in step', out)
        self.assertIn('power table not created; the database is unchanged.', out)
        self.assertEqual(snapshot(disk), before)

    def test_a_failed_lookup_before_the_sort_leaves_the_order_alone(self):
        _, con = clone('swaps')
        before = swap_rows(con)
        result, disk = self.run_host(con, FAILSQL="name='FH2_EngineSwapReady'")
        self.assertEqual(result.returncode, 4)
        out = '\n'.join(self.lines(result))
        self.assertIn('power table built for', out)
        self.assertIn("engine swap order left as it was.", out)
        self.assertIn('FH2_EnginePower', table_names(disk))
        self.assertEqual(swap_rows(disk), before)

    def test_a_failed_savepoint_release_is_reported(self):
        _, con = clone('swaps')
        before = snapshot(con)
        result, disk = self.run_host(con, FAILSQL='RELEASE fh2_engine_power')
        self.assertEqual(result.returncode, 4)
        out = '\n'.join(self.lines(result))
        self.assertIn('could not commit a phase; it was undone.', out)
        self.assertIn('could not close the phase cleanly', out)
        self.assertIn('host: update #1 returned 0', out)
        self.assertEqual(snapshot(disk), before, 'nothing may reach the file')

    def test_table_names_match_without_regard_to_case(self):
        query = 'SELECT * FROM FH2_EnginePower ORDER BY EngineID'
        _, plain = clone('swaps')
        _, renamed = clone('swaps')
        _, missing = clone('swaps')
        # SQLite refuses a rename that only changes the case, so go through another name
        renamed.execute('ALTER TABLE List_UpgradeEngineIntercooler RENAME TO ep_tmp_intercooler')
        renamed.execute('ALTER TABLE ep_tmp_intercooler RENAME TO list_upgradeengineintercooler')
        renamed.commit()
        self.assertIn('list_upgradeengineintercooler', table_names(renamed))
        missing.execute('DROP TABLE List_UpgradeEngineIntercooler')
        missing.commit()
        results = [self.run_host(con) for con in (plain, renamed, missing)]
        self.assertEqual([r.returncode for r, _ in results], [0, 0, 0])
        rows = [disk.execute(query).fetchall() for _, disk in results]
        self.assertTrue(rows[0])
        self.assertEqual(rows[1], rows[0], 'a lower-case table name must still be found')
        self.assertNotEqual(rows[2], rows[0], 'control: without the intercooler table the result differs')
        # the Python runner follows the same rule
        for con, expected in ((renamed, rows[0]), (missing, rows[2])):
            runner.run_model(con)
            self.assertEqual(con.execute(query).fetchall(), expected)

    def test_sort_collision_leaves_the_order_alone(self):
        _, con = clone('swaps')
        runner.run_model(con)
        trial = connect()
        con.backup(trial)
        runner.run_sort(trial)
        old, new = levels_by_car(con), levels_by_car(trial)
        car, level = next((c, min(new[c] - old[c])) for c in sorted(old) if new[c] - old[c])
        # start again from a database the plugin has not touched, plus the colliding row
        _, fresh = clone('swaps')
        fresh.execute('INSERT INTO List_UpgradeEngine(Id, Ordinal, Level, EngineID, IsStock) '
                      'VALUES(777000, ?, ?, 1, 0)', (car, level))
        fresh.commit()
        swaps_before = swap_rows(fresh)
        result, disk = self.run_host(fresh)
        self.assertEqual(result.returncode, 0)
        out = '\n'.join(self.lines(result))
        self.assertIn("a check failed in step 'apply order'", out)
        self.assertIn('engine swap order left as it was', out)
        self.assertEqual(swap_rows(disk), swaps_before)
        self.assertIn('FH2_EnginePower', table_names(disk))  # the power table is kept
        self.assert_no_scratch(disk)

    def test_rejects_wrong_api_versions_and_sizes(self):
        _, con = clone('swaps')
        before = snapshot(con)
        for flag in ('badsize', 'badversion'):
            with self.subTest(flag):
                result, disk = self.run_host(con, flag)
                self.assertEqual(result.returncode, 4, flag)
                self.assertEqual(snapshot(disk), before)
        result, _ = self.run_host(con, 'badcontext')
        self.assertEqual(result.returncode, 3)

    def test_large_ids_survive(self):
        # The mod gives swap rows Ids above 2**30; they must not be truncated.
        _, con = clone('swaps')
        self.assertGreater(con.execute('SELECT MAX(Id) FROM List_UpgradeEngine').fetchone()[0], 2 ** 30)
        result, disk = self.run_host(con)
        self.assertEqual(result.returncode, 0)
        self.assertEqual(disk.execute('SELECT COUNT(*) FROM List_UpgradeEngine').fetchone()[0],
                         con.execute('SELECT COUNT(*) FROM List_UpgradeEngine').fetchone()[0])



# ---- the offline catalog tool ---------------------------------------------------------

class CatalogTool(Checks):
    def database_file(self, directory, kind='swaps', mutate=None):
        export, con = clone(kind)
        if mutate:
            mutate(con)
            con.commit()
        path = Path(directory) / 'gamedbRC.slt'
        to_file(con, path)
        return export, path

    def test_records_match_the_model_and_the_swap_order(self):
        with tempfile.TemporaryDirectory() as directory:
            export, path = self.database_file(directory)
            before = path.read_bytes()
            con = tool.open_database(path)
            self.addCleanup(con.close)
            tool.compute(con)
            records, meta = tool.collect(con, path)
            self.assertEqual(path.read_bytes(), before, 'the database file must not be touched')
        self.assertEqual(len(records), len(export['engines']))
        self.assertEqual(meta['engines'], len(records))
        by_id = {r['id']: r for r in records}
        for e in export['engines']:
            record = by_id[e['engine']['EngineID']]
            self.assertEqual(record['hp'] is not None, ref.usable(e), record['id'])
        ranked = sorted((r for r in records if r['rank']), key=lambda r: r['rank'])
        self.assertEqual([r['rank'] for r in ranked], list(range(1, len(ranked) + 1)))
        self.assertTrue(all(a['hp'] >= b['hp'] for a, b in zip(ranked, ranked[1:])))
        swaps = sorted((r for r in records if r['swap']), key=lambda r: r['swap'])
        self.assertEqual([r['swap'] for r in swaps], list(range(1, len(swaps) + 1)))
        self.assertTrue(all(a['hp'] is not None for a in swaps[:5]))
        self.assertTrue(all(r['hp'] is None for r in swaps[-2:]), 'engines without data come last')
        # the order matches what the plugin does to a database
        _, plugin_side = clone('swaps')
        runner.run_model(plugin_side)
        runner.run_sort(plugin_side)
        levels = engine_levels(plugin_side)
        by_level = [e for e, _ in sorted(levels.items(), key=lambda item: item[1])]
        self.assertEqual(by_level, [r['id'] for r in swaps])

    def test_layout_labels(self):
        self.assertEqual(tool.layout_of(2, 6), ('W', 12, 'W12'))
        self.assertEqual(tool.layout_of(2, 7), ('W', 16, 'W16'))
        self.assertEqual(tool.layout_of(1, 4), ('V', 8, 'V8'))
        self.assertEqual(tool.layout_of(3, 3), ('Inline', 6, 'I6'))
        self.assertEqual(tool.layout_of(5, 3), ('Flat', 6, 'Flat-6'))
        self.assertEqual(tool.layout_of(4, 8), ('Rotary', None, 'Rotary'))
        self.assertEqual(tool.layout_of(3, 11), ('Inline', None, 'I?'))
        self.assertEqual(tool.layout_of(9, 1), ('Other', 4, '?4'))

    def test_search_words(self):
        record = {'id': 2169, 'media': 'BEN_ContinentalGTS_13', 'name': '', 'label': 'W12', 'layout': 'W',
                  'stock': ['BEN_ContinentalGTS_13'], 'opt': 2}
        self.assertTrue(tool.matches(record, 'w12'))
        self.assertTrue(tool.matches(record, 'continental twin'))
        self.assertTrue(tool.matches(record, '2169'))
        self.assertTrue(tool.matches(record, ''))
        self.assertFalse(tool.matches(record, 'w16'))

    def test_command_line_writes_every_file(self):
        with tempfile.TemporaryDirectory() as directory:
            export, path = self.database_file(directory)
            target = Path(directory) / 'catalog'
            out = io.StringIO()
            self.assertEqual(tool.main([str(path), '--out', str(target), '--search', 'FIX_Engine'], out=out), 0)
            text = out.getvalue()
            self.assertIn('engines read', text)
            self.assertIn('Wrote engine_power.csv, engine_power.html, engine_power.json', text)
            with open(target / 'engine_power.csv', encoding='utf-8', newline='') as handle:
                rows = list(csv.DictReader(handle))
            self.assertEqual(len(rows), len(export['engines']))
            self.assertEqual(rows[0]['rank'], '1')
            data = json.loads((target / 'engine_power.json').read_text(encoding='utf-8'))
            self.assertEqual(len(data['engines']), len(export['engines']))
            page = (target / 'engine_power.html').read_text(encoding='utf-8')
            self.assertTrue(page.startswith('<!doctype html>'))
            self.assertIn('<title>FH2 Engine Power</title>', page.split('</head>')[0])
            self.assertNotIn('__DATA__', page)
            self.assertNotIn('__META__', page)
            inline = page.split('id="engine-data">')[1].split('</script>')[0]
            self.assertEqual(len(json.loads(inline)), len(export['engines']))

    def test_hostile_text_cannot_break_the_page(self):
        evil = '</script><img src=x onerror=alert(1)>&"\''

        def mutate(con):
            con.execute('UPDATE Data_Engine SET EngineName = ? WHERE EngineID = ?', (evil, EDGE['NA_ONLY']))

        with tempfile.TemporaryDirectory() as directory:
            _, path = self.database_file(directory, mutate=mutate)
            con = tool.open_database(path)
            self.addCleanup(con.close)
            tool.compute(con)
            records, meta = tool.collect(con, path)
            html_path = Path(directory) / 'page.html'
            tool.write_html(records, meta, html_path)
            page = html_path.read_text(encoding='utf-8')
        data = page.split('id="engine-data">')[1].split('</script>')[0]
        self.assertNotIn('<', data)
        names = [r['name'] for r in json.loads(data)]
        self.assertIn(evil, names)
        self.assertEqual(page.count('</script>'), 3)

    def test_localisation_keys_are_not_shown_as_names(self):
        def mutate(con):
            con.execute("UPDATE Data_Engine SET EngineName = '_&1234567890' WHERE EngineID = ?", (EDGE['NA_ONLY'],))

        with tempfile.TemporaryDirectory() as directory:
            _, path = self.database_file(directory, mutate=mutate)
            con = tool.open_database(path)
            self.addCleanup(con.close)
            tool.compute(con)
            records, _ = tool.collect(con, path)
        self.assertEqual(next(r for r in records if r['id'] == EDGE['NA_ONLY'])['name'], '')

    def test_clear_errors(self):
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory)
            text = folder / 'gamedbRC.slt.txt'
            text.write_text('this is not a database, it went through a text-mode upload\n' * 50)
            with self.assertRaisesRegex(tool.ToolError, 'not a readable SQLite database'):
                tool.open_database(text)
            with self.assertRaisesRegex(tool.ToolError, 'is not a file'):
                tool.open_database(folder / 'missing.slt')
            other = folder / 'other.db'
            maker = sqlite3.connect(str(other))
            maker.execute('CREATE TABLE Something(x)')
            maker.close()
            with self.assertRaisesRegex(tool.ToolError, 'does not look like the Forza Horizon 2 database'):
                tool.open_database(other)
            err = io.StringIO()
            old = sys.stderr
            sys.stderr = err
            try:
                self.assertEqual(tool.main([str(text), '--format', 'none']), 1)
            finally:
                sys.stderr = old
            self.assertIn('engine_power: ', err.getvalue())

    def test_page_template_is_wellformed(self):
        template = (PLUGIN / 'tools' / 'catalog_template.html').read_text(encoding='utf-8')
        self.assertEqual(template.count('__DATA__'), 1)
        self.assertEqual(template.count('__META__'), 1)
        self.assertEqual(template.count('<!--page-->'), 1)
        self.assertTrue(template.lstrip().startswith('<title>'))
        for token in ('prefers-color-scheme: dark', ':root[data-theme="dark"]', 'color-scheme: dark'):
            self.assertIn(token, template)


# ---- the Windows DLL --------------------------------------------------------------------

class BuildScript(unittest.TestCase):
    """Cross-builds the DLL with clang (and with Zig when FH2_ZIG names it) and inspects it."""

    def build(self, *args):
        directory = Path(tempfile.mkdtemp(prefix='ep_build_'))
        self.addCleanup(shutil.rmtree, directory, True)
        result = subprocess.run([sys.executable, str(PLUGIN / 'build.py')] + list(args) + ['--out', str(directory)],
                                capture_output=True, text=True, cwd=str(PLUGIN))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return directory / 'EO_EnginePower.dll'

    def check_dll(self, dll):
        self.assertLess(dll.stat().st_size, 200 * 1024)
        info = pe_info.read(dll)
        self.assertEqual(info['machine'], 0x8664)
        self.assertEqual(info['exports'], ['FH2PluginDatabaseUpdate', 'FH2PluginInitialize'])
        self.assertEqual({k.lower(): sorted(v) for k, v in info['imports'].items()},
                         {'kernel32.dll': ['GetPrivateProfileIntW', 'GetTickCount64']})
        self.assertEqual(info['dll_characteristics'] & 0x140, 0x140, 'ASLR and DEP must be on')
        self.assertFalse(dll.with_suffix('.lib').exists(), 'no import library next to the DLL')

    def test_clang_build(self):
        if not all(shutil.which(t) for t in ('clang', 'lld-link', 'llvm-dlltool')):
            self.skipTest('clang, lld-link and llvm-dlltool are not all on PATH')
        first = self.build('--clang')
        self.check_dll(first)
        second = self.build('--clang')
        self.assertEqual(first.read_bytes(), second.read_bytes(), 'the build must be reproducible')

    def test_zig_build(self):
        zig = os.environ.get('FH2_ZIG')
        if not zig:
            self.skipTest('set FH2_ZIG to the zig executable to test the Zig build')
        self.check_dll(self.build(zig))

    def test_needs_a_toolchain_argument(self):
        result = subprocess.run([sys.executable, str(PLUGIN / 'build.py')], capture_output=True, text=True,
                                cwd=str(PLUGIN))
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('zig', result.stderr)


class GraphLimits(Checks):
    """The comparison with the game's own graph limits, Data_Engine.EngineGraphingMaxPower (kW) and
    EngineGraphingMaxTorque (N*m)."""

    def modelled(self, kind='plain', columns=True):
        export, con = clone(kind)
        self.assertEqual(runner.run_model(con), (runner.OK, None))
        if columns:
            con.execute('ALTER TABLE Data_Engine ADD COLUMN EngineGraphingMaxPower REAL')
            con.execute('ALTER TABLE Data_Engine ADD COLUMN EngineGraphingMaxTorque REAL')
        return export, con

    def limits(self, con, engine_id, kw, nm):
        con.execute('UPDATE Data_Engine SET EngineGraphingMaxPower = ?, EngineGraphingMaxTorque = ? '
                    'WHERE EngineID = ?', (kw, nm, engine_id))

    def model(self, con, engine_id, option=0):
        hp, _, nm, _ = peaks_of(con, engine_id)[1][option]
        return hp / KW_TO_HP, nm

    def test_agreement_follows_the_tolerance(self):
        _, con = self.modelled()
        engine = EDGE['NA_ONLY']
        kw, nm = self.model(con, engine)
        for factor, torque_agrees, power_agrees in ((1.0, True, True), (1.0029, True, True), (0.9971, True, True),
                                                    (1.0031, False, False), (0.9969, False, False)):
            self.limits(con, engine, kw * factor, nm * factor)
            count, matches = tool.graph_limit_agreement(con)
            self.assertEqual(count, 1, factor)
            if torque_agrees or power_agrees:
                (media, t, p, game_nm, model_nm, game_kw, model_kw), = matches[0]
                self.assertEqual((t, p), (torque_agrees, power_agrees), factor)
                self.assertEqual(set(matches), {0})
                self.assertAlmostEqual(model_nm, nm)
                self.assertAlmostEqual(model_kw, kw)
                self.assertAlmostEqual(game_nm, nm * factor)
                self.assertAlmostEqual(game_kw, kw * factor)
            else:
                self.assertEqual(matches, {}, factor)
        # one limit can agree without the other
        self.limits(con, engine, kw * 1.1, nm)
        (found,), = tool.graph_limit_agreement(con)[1].values()
        self.assertEqual(found[1:3], (True, False))
        self.limits(con, engine, kw, nm * 1.1)
        (found,), = tool.graph_limit_agreement(con)[1].values()
        self.assertEqual(found[1:3], (False, True))

    def test_missing_or_unusable_limits_never_agree(self):
        _, con = self.modelled()
        engine = EDGE['NA_ONLY']
        kw, nm = self.model(con, engine)
        for pair in ((None, None), (None, nm), (kw, None)):
            self.limits(con, engine, *pair)
            self.assertEqual(tool.graph_limit_agreement(con), (0, {}), pair)
        for pair in ((0.0, 0.0), (-kw, -nm)):
            self.limits(con, engine, *pair)
            self.assertEqual(tool.graph_limit_agreement(con), (1, {}), pair)

    def test_options_are_compared_one_by_one(self):
        _, con = self.modelled('plain')
        engine = EDGE['ALL_INDUCTION']
        options = peaks_of(con, engine)[1]
        self.assertEqual(sorted(options), [0, 1, 2, 3, 4, 5])
        for other in (0, 1, 3, 4, 5):  # option 2 must not be within the tolerance of any other option
            self.assertGreater(abs(options[other][0] / options[2][0] - 1), 0.01, other)
            self.assertGreater(abs(options[other][2] / options[2][2] - 1), 0.01, other)
        kw, nm = self.model(con, engine, 2)
        self.limits(con, engine, kw, nm)
        count, matches = tool.graph_limit_agreement(con)
        self.assertEqual((count, sorted(matches)), (1, [2]))
        self.assertEqual(matches[2][0][1:3], (True, True))

    def test_summary(self):
        _, con = self.modelled('plain')
        self.assertIsNone(tool.limit_summary(con), 'no engine has limits yet')
        kw, nm = self.model(con, EDGE['NA_ONLY'])
        self.limits(con, EDGE['NA_ONLY'], kw, nm)
        kw2, nm2 = self.model(con, EDGE['ALL_INDUCTION'], 2)
        self.limits(con, EDGE['ALL_INDUCTION'], kw2 * 1.02, nm2)  # torque agrees, power is 2 % off
        kw3, nm3 = self.model(con, EDGE['SC_ONLY'], 4)
        self.limits(con, EDGE['SC_ONLY'], kw3 * 1.2, nm3 * 1.2)  # neither agrees
        self.assertEqual(tool.limit_summary(con), {'engines': 3, 'naTorque': 1, 'naPower': 1,
                                                   'boosted': 1, 'boostedBoth': 1})
        self.limits(con, EDGE['ALL_INDUCTION'], kw2 * 1.04, nm2)  # power now 4 % off: not "both"
        self.assertEqual(tool.limit_summary(con)['boostedBoth'], 0)

    def test_no_limit_columns(self):
        _, con = self.modelled(columns=False)
        with self.assertRaises(tool.ToolError):
            tool.graph_limit_agreement(con)
        self.assertIsNone(tool.limit_summary(con))
        records, meta = tool.collect(con, 'gamedbRC.slt')
        self.assertIsNone(meta['limits'])
        self.assertTrue(records)

    def test_page_data_carries_the_summary(self):
        _, con = self.modelled('plain')
        kw, nm = self.model(con, EDGE['NA_ONLY'])
        self.limits(con, EDGE['NA_ONLY'], kw, nm)
        records, meta = tool.collect(con, 'gamedbRC.slt')
        self.assertEqual(meta['limits'], {'engines': 1, 'naTorque': 1, 'naPower': 1, 'boosted': 0, 'boostedBoth': 0})
        page = tool.page_fragment(records, meta)
        self.assertIn('"naTorque": 1', page)

    def run_cli(self, *argv):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stderr(err):
            code = limits_cli.main(list(argv), out=out)
        return code, out.getvalue(), err.getvalue()

    def test_command_line(self):
        _, con = self.modelled('plain')
        kw, nm = self.model(con, EDGE['NA_ONLY'])
        self.limits(con, EDGE['NA_ONLY'], kw, nm)
        con.execute('DROP TABLE FH2_EnginePower')  # the tool computes its own
        con.execute('DROP TABLE FH2_EnginePowerOption')
        con.commit()
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'gamedbRC.slt'
            to_file(con, path)
            before = path.read_bytes()
            code, text, error = self.run_cli(str(path))
            self.assertEqual((code, error), (0, ''))
            self.assertIn('Engines with a model result and both game limits: 1', text)
            row = next(line for line in text.splitlines() if line.startswith('  No forced induction'))
            self.assertEqual(row.split()[-4:], ['1', '1', '1', '1'])  # engines, torque, power, both
            self.assertIn('No engine has: Single turbo, Twin turbo, Quad turbo, Centrifugal supercharger (CSC), '
                          'Displacement supercharger (DSC).', text)
            self.assertNotIn('FIX_Engine', text.split('(An engine')[0])
            code, text, error = self.run_cli(str(path), '--list')
            self.assertEqual(code, 0)
            self.assertIn('torque+power', text)
            self.assertEqual(path.read_bytes(), before, 'the database file must not be touched')
            code, text, error = self.run_cli(str(Path(directory) / 'missing.slt'))
            self.assertEqual((code, text), (1, ''))
            self.assertIn('is not a file', error)

    def test_engines_per_option(self):
        _, con = self.modelled('plain')
        self.assertEqual(tool.engines_per_option(con), {}, 'no engine has limits yet')
        for engine in (EDGE['NA_ONLY'], EDGE['ALL_INDUCTION']):
            kw, nm = self.model(con, engine)
            self.limits(con, engine, kw, nm)
        self.assertEqual(tool.engines_per_option(con), {0: 2, 1: 1, 2: 1, 3: 1, 4: 1, 5: 1})
        self.limits(con, EDGE['SC_ONLY'], 100.0, None)  # one limit is not enough
        self.assertEqual(tool.engines_per_option(con)[0], 2)

    def test_engines_per_option_needs_the_limit_columns(self):
        _, con = self.modelled(columns=False)
        with self.assertRaises(tool.ToolError):
            tool.engines_per_option(con)

    def test_command_line_has_a_row_for_every_option_in_use(self):
        _, con = self.modelled('plain')
        for engine in (EDGE['NA_ONLY'], EDGE['ALL_INDUCTION']):
            kw, nm = self.model(con, engine)
            self.limits(con, engine, kw, nm)
        con.execute('DROP TABLE FH2_EnginePower')
        con.execute('DROP TABLE FH2_EnginePowerOption')
        con.commit()
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'gamedbRC.slt'
            to_file(con, path)
            code, text, error = self.run_cli(str(path))
        self.assertEqual((code, error), (0, ''))
        self.assertNotIn('No engine has', text)
        counts = {name: next(line for line in text.splitlines() if line.startswith('  ' + name)).split()[-4]
                  for name in ('No forced induction', 'Single turbo', 'Quad turbo', 'Displacement supercharger')}
        self.assertEqual(counts, {'No forced induction': '2', 'Single turbo': '1', 'Quad turbo': '1',
                                  'Displacement supercharger': '1'})

    def test_command_line_without_limit_columns(self):
        _, con = self.modelled(columns=False)
        con.execute('DROP TABLE FH2_EnginePower')
        con.execute('DROP TABLE FH2_EnginePowerOption')
        con.commit()
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'gamedbRC.slt'
            to_file(con, path)
            code, text, error = self.run_cli(str(path))
        self.assertEqual((code, text), (1, ''))
        self.assertIn('no graph limit columns', error)


# ---- the stock-figure check (tools/check_sim_peaks.py) --------------------------------

def stock_world():
    """KNOWN_NA, KNOWN_TURBO and KNOWN_SC as stock cars (stock Intercooler 1.0, no part gains).

    Returns (connection, {'na': id, 'turbo': id, 'charger': id}); the stock aspirations are set.
    """
    _, con = clone('plain')
    na, turbo, charger = EDGE['KNOWN_NA'], EDGE['KNOWN_TURBO'], EDGE['KNOWN_SC']
    con.execute('UPDATE List_UpgradeEngineTurboSingle SET IsStock = 1 WHERE EngineID = ?', (turbo,))
    con.execute('UPDATE List_UpgradeEngineCSC SET IsStock = 1 WHERE EngineID = ?', (charger,))
    con.execute('UPDATE Data_Engine SET AspirationID_Stock = 1 WHERE EngineID = ?', (na,))
    con.execute('UPDATE Data_Engine SET AspirationID_Stock = 2 WHERE EngineID = ?', (turbo,))
    con.execute('UPDATE Data_Engine SET AspirationID_Stock = 6 WHERE EngineID = ?', (charger,))
    # in the fixture only the top camshaft names a curve; give the stock one the same
    con.execute('UPDATE List_UpgradeEngineCamshaft SET '
                'RedlineRPM = (SELECT T.RedlineRPM FROM List_UpgradeEngineCamshaft T '
                '              WHERE T.EngineID = List_UpgradeEngineCamshaft.EngineID AND T.Level = 3), '
                'TorqueCurveFullThrottleID = (SELECT T.TorqueCurveFullThrottleID FROM List_UpgradeEngineCamshaft T '
                '              WHERE T.EngineID = List_UpgradeEngineCamshaft.EngineID AND T.Level = 3) '
                'WHERE IsStock = 1')
    con.execute('CREATE TABLE Data_Car(Id INTEGER PRIMARY KEY, MediaName TEXT, SimPeakPower REAL, SimPeakTorque REAL)')
    con.execute('CREATE TABLE List_UpgradeEngine(Id INTEGER PRIMARY KEY, Ordinal INTEGER, EngineID INTEGER, IsStock INTEGER)')
    return con, {'na': na, 'turbo': turbo, 'charger': charger}


class StockFigures(Checks):
    """The model on the stock rows against the game's Data_Car.SimPeakPower and SimPeakTorque."""

    def world(self):
        return stock_world()

    def car(self, con, ordinal, engine, nm, kw_factor=1.0, nm_factor=1.0, stock=1):
        """A car whose game figures are `nm` N*m and its power at the 6000 rpm redline."""
        kw = nm * 6000 * K
        con.execute('INSERT INTO Data_Car VALUES(?,?,?,?)', (ordinal, 'CAR_%d' % ordinal,
                                                             kw * 10.0 * kw_factor, nm / 100.0 * nm_factor))
        con.execute('INSERT INTO List_UpgradeEngine VALUES(?,?,?,?)', (ordinal * 10, ordinal, engine, stock))

    def test_stock_cars_by_hand(self):
        # F = A + gain: natural 1.0 -> 100 N*m; turbo 1 + (2.0 - 1) * 1.0 + (0.5 - 1) = 1.5 -> 150 N*m;
        # CSC 1 + (1.0 * (1 + rpm / 6000) - 1) = 2.0 at the redline -> 200 N*m
        con, ids = self.world()
        self.car(con, 1, ids['na'], 100.0)
        self.car(con, 2, ids['turbo'], 150.0)
        self.car(con, 3, ids['charger'], 200.0)
        records = sim_cli.stock_peaks(con)
        self.assertEqual([r[:2] for r in records], [('CAR_1', 1), ('CAR_2', 2), ('CAR_3', 6)])
        for _, _, game_kw, game_nm, kw, nm in records:
            self.assertAlmostEqual(kw / game_kw, 1.0, places=9)
            self.assertAlmostEqual(nm / game_nm, 1.0, places=9)
        self.assertEqual(sim_cli.summarize(records), {
            asp: dict(cars=1, torque_tight=1, power_tight=1, torque_loose=1, power_loose=1) for asp in (1, 2, 6)})

    def test_only_stock_rows_count(self):
        # the same engine with its upgrades must not leak in: the stock parts alone give 100 N*m
        con, ids = self.world()
        self.assertGreater(con.execute('SELECT COUNT(*) FROM List_UpgradeEngineIntake WHERE EngineID = ? AND IsStock = 0',
                                       (ids['na'],)).fetchone()[0], 0)
        self.car(con, 1, ids['na'], 100.0)
        (record,) = sim_cli.stock_peaks(con)
        self.assertAlmostEqual(record[5], 100.0, places=9)

    def test_tolerances(self):
        con, ids = self.world()
        self.car(con, 1, ids['na'], 100.0, nm_factor=1.0005)  # 0.05 % off on torque: tight
        self.car(con, 2, ids['na'], 100.0, nm_factor=1.005)   # 0.5 %: loose only
        self.car(con, 3, ids['na'], 100.0, nm_factor=1.05)    # 5 %: neither
        self.car(con, 4, ids['na'], 100.0, kw_factor=0.99)    # power 1 % off: not even loose
        counts = sim_cli.summarize(sim_cli.stock_peaks(con))[1]
        self.assertEqual(counts, dict(cars=4, torque_tight=2, power_tight=3, torque_loose=3, power_loose=3))

    def test_cars_that_cannot_be_compared_are_left_out(self):
        con, ids = self.world()
        self.car(con, 1, ids['na'], 100.0)
        self.car(con, 2, ids['na'], 100.0, nm_factor=0.0)     # no torque figure
        self.car(con, 3, ids['na'], 100.0)
        con.execute('INSERT INTO List_UpgradeEngine VALUES(999, 3, ?, 1)', (ids['turbo'],))  # two stock engines
        self.car(con, 4, EDGE['NO_CURVE'], 100.0)             # no model result
        self.assertEqual([r[0] for r in sim_cli.stock_peaks(con)], ['CAR_1'])

    def test_database_without_the_columns(self):
        con, ids = self.world()
        con.execute('DROP TABLE Data_Car')
        con.execute('CREATE TABLE Data_Car(Id INTEGER PRIMARY KEY, MediaName TEXT)')
        with self.assertRaises(tool.ToolError):
            sim_cli.stock_peaks(con)

    def run_cli(self, *argv):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stderr(err):
            code = sim_cli.main(list(argv), out=out)
        return code, out.getvalue(), err.getvalue()

    def test_command_line(self):
        con, ids = self.world()
        self.car(con, 1, ids['na'], 100.0)
        self.car(con, 2, ids['turbo'], 150.0, nm_factor=1.05)
        con.commit()
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'gamedbRC.slt'
            to_file(con, path)
            before = path.read_bytes()
            code, text, error = self.run_cli(str(path), '--list')
            self.assertEqual((code, error), (0, ''))
            self.assertEqual(path.read_bytes(), before)  # the file is only read
        self.assertIn('Cars with a stock engine, SimPeak figures and a model result: 2', text)
        natural = next(line for line in text.splitlines() if line.startswith('  Natural'))
        self.assertEqual(natural.split()[-5:], ['1', '1', '1', '1', '1'])
        turbo = next(line for line in text.splitlines() if line.startswith('  Single turbo'))
        self.assertEqual(turbo.split()[-5:], ['1', '0', '1', '0', '1'])  # torque 5 % off, power right
        self.assertIn('CAR_2', text.split('Cars off by')[1])
        self.assertNotIn('CAR_1', text.split('Cars off by')[1])

    def test_command_line_errors(self):
        code, text, error = self.run_cli('/nonexistent/gamedbRC.slt')
        self.assertEqual((code, text), (1, ''))
        self.assertIn('is not a file', error)


class StockInductionLimits(Checks):
    """check_graph_limits.py --stock-induction: every engine under its own stock aspiration, made from its
    stock turbo or supercharger and stock intercooler and the highest-level version of every other part."""

    def world(self):
        con, ids = stock_world()
        for column in ('EngineGraphingMaxPower', 'EngineGraphingMaxTorque'):
            con.execute('ALTER TABLE Data_Engine ADD COLUMN %s REAL' % column)
        # a better turbo above the stock one (the fixture's intercooler already has a 1.5 rung above the stock 1.0)
        con.execute('CREATE TEMP TABLE better AS SELECT * FROM List_UpgradeEngineTurboSingle WHERE EngineID = ?',
                    (ids['turbo'],))
        con.execute('UPDATE better SET Id = Id + 900000, Level = Level + 1, IsStock = 0, MaxScale = 3.0')
        con.execute('INSERT INTO List_UpgradeEngineTurboSingle SELECT * FROM better')
        con.execute('DROP TABLE better')
        return con, ids

    def limit(self, con, engine, nm):
        """Game limits for an engine whose power peaks at its 6000 rpm redline (flat 100 N*m curve)."""
        con.execute('UPDATE Data_Engine SET EngineGraphingMaxPower = ?, EngineGraphingMaxTorque = ? '
                    'WHERE EngineID = ?', (nm * 6000 * K, nm, engine))

    def test_the_stock_turbo_and_intercooler_are_used(self):
        # stock: 1 + (2.0 - 1) * 1.0 + (0.5 - 1) = 1.5 -> 150 N*m; the top turbo and intercooler would
        # give 1 + (3.0 - 1) * 1.5 + (0.5 - 1) = 3.5 -> 350 N*m
        con, ids = self.world()
        self.limit(con, ids['turbo'], 150.0)
        self.assertEqual(limits_cli.stock_induction_agreement(con), {2: [1, 1, 1, 1]})
        # the same limit does not agree with any option of the fully upgraded engine
        _, other = clone('plain')
        other.execute('ALTER TABLE Data_Engine ADD COLUMN EngineGraphingMaxPower REAL')
        other.execute('ALTER TABLE Data_Engine ADD COLUMN EngineGraphingMaxTorque REAL')
        self.assertEqual(runner.run_model(other), (runner.OK, None))
        self.limit(other, ids['turbo'], 150.0)
        self.assertEqual(tool.graph_limit_agreement(other), (1, {}))

    def test_the_upgraded_setup_does_not_agree(self):
        con, ids = self.world()
        self.limit(con, ids['turbo'], 350.0)
        self.assertEqual(limits_cli.stock_induction_agreement(con), {2: [1, 0, 0, 0]})

    def test_other_parts_stay_upgraded(self):
        # Intake +0.10 and Exhaust +0.05 add up to 1.15 on the natural engine: 115 N*m, not 100
        con, ids = self.world()
        self.limit(con, ids['na'], 115.0)
        self.assertEqual(limits_cli.stock_induction_agreement(con), {1: [1, 1, 1, 1]})
        con, ids = self.world()
        self.limit(con, ids['na'], 100.0)
        self.assertEqual(limits_cli.stock_induction_agreement(con), {1: [1, 0, 0, 0]})

    def test_an_engine_is_compared_under_its_stock_aspiration_only(self):
        # the turbo engine's option without a turbo gives 100 N*m, but it is a turbo engine: no agreement
        con, ids = self.world()
        self.limit(con, ids['turbo'], 100.0)
        self.assertEqual(limits_cli.stock_induction_agreement(con), {2: [1, 0, 0, 0]})

    def test_supercharger_and_missing_limits(self):
        # CSC at the redline: 1 + (1.0 * (1 + 6000 / 6000) - 1) = 2.0 -> 200 N*m, stock intercooler 1.0
        con, ids = self.world()
        self.limit(con, ids['charger'], 200.0)
        con.execute('UPDATE Data_Engine SET EngineGraphingMaxTorque = NULL WHERE EngineID = ?', (ids['na'],))
        self.assertEqual(limits_cli.stock_induction_agreement(con), {6: [1, 1, 1, 1]})

    def test_database_without_the_columns(self):
        con, _ = self.world()
        con.execute('DROP TABLE Data_Engine')
        con.execute('CREATE TABLE Data_Engine(EngineID INTEGER PRIMARY KEY, MediaName TEXT)')
        with self.assertRaises(tool.ToolError):
            limits_cli.stock_induction_agreement(con)

    def run_cli(self, *argv):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stderr(err):
            code = limits_cli.main(list(argv), out=out)
        return code, out.getvalue(), err.getvalue()

    def test_command_line(self):
        con, ids = self.world()
        self.limit(con, ids['turbo'], 150.0)
        self.limit(con, ids['na'], 115.0)
        con.commit()
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'gamedbRC.slt'
            to_file(con, path)
            before = path.read_bytes()
            code, text, error = self.run_cli(str(path), '--stock-induction')
            self.assertEqual((code, error), (0, ''))
            self.assertEqual(path.read_bytes(), before, 'the database file must not be touched')
        self.assertIn('stock turbo or supercharger and stock intercooler', text)
        natural = next(line for line in text.splitlines() if line.startswith('  Natural'))
        self.assertEqual(natural.split()[-4:], ['1', '1', '1', '1'])
        turbo = next(line for line in text.splitlines() if line.startswith('  Single turbo'))
        self.assertEqual(turbo.split()[-4:], ['1', '1', '1', '1'])
        self.assertNotIn('Quad turbo', text)


# ---- real data (optional) -----------------------------------------------------------

@unittest.skipUnless(os.environ.get('FH2_ENGINE_EXPORT'),
                     'set FH2_ENGINE_EXPORT to a fh2_engine_upgrade_details.json to compare on real data')
class RealExport(Checks):
    def test_model_matches_reference(self):
        with open(os.environ['FH2_ENGINE_EXPORT'], encoding='utf-8') as handle:
            export = json.load(handle)
        con = build(export)
        self.assertEqual(runner.run_model(con), (runner.OK, None))
        power, _ = self.assert_matches_reference(export, con)
        self.assertGreater(len(power), 100)

    def test_model_reproduces_the_games_torque_limits(self):
        with open(os.environ['FH2_ENGINE_EXPORT'], encoding='utf-8') as handle:
            export = json.load(handle)
        con = build(export)
        self.assertEqual(runner.run_model(con), (runner.OK, None))
        summary = tool.limit_summary(con)
        self.assertIsNotNone(summary, 'the export has no EngineGraphingMax* columns')
        # 65 engines on the export this was written against; a drop means the model changed
        self.assertGreaterEqual(summary['naTorque'], 60, summary)


@unittest.skipUnless(os.environ.get('FH2_GAMEDB'),
                     'set FH2_GAMEDB to a gamedbRC.slt to run the plugin on a real database')
class RealDatabase(Checks):
    """Both phases on a real gamedbRC.slt, after the engine swap rows Extra Options adds to it
    (some 120,000 rows on the database this was written against)."""

    @classmethod
    def setUpClass(cls):
        cls.source = tool.open_database(os.environ['FH2_GAMEDB'])  # a private in-memory copy
        cls.addClassCleanup(cls.source.close)
        cls.added = mod_expansion.expand(cls.source)
        cls.source.commit()

    def world(self):
        con = connect()
        self.source.backup(con)
        return con

    def test_the_swap_rows_were_added(self):
        self.assertGreater(self.added, 10000)

    def test_model_covers_the_engines(self):
        con = self.world()
        self.assertEqual(runner.run_model(con), (runner.OK, None))
        engines = con.execute('SELECT COUNT(*) FROM Data_Engine').fetchone()[0]
        modelled = con.execute('SELECT COUNT(*) FROM FH2_EnginePower').fetchone()[0]
        self.assertGreater(modelled, engines * 0.9)
        self.assert_no_scratch(con)

    def test_sort_both_ways(self):
        for strongest_first in (True, False):
            con = self.world()
            self.assertEqual(runner.run_model(con), (runner.OK, None))
            before, others = swap_rows(con), other_rows(con)
            self.assertEqual(runner.run_sort(con, strongest_first), (runner.OK, None))
            self.assertEqual(other_rows(con), others, 'authored rows must not change')
            self.assert_sorted(con, before, strongest_first)


if __name__ == '__main__':
    unittest.main()
