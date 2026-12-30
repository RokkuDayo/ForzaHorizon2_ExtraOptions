"""How far the power model agrees with the game's own graph limits.

    python tools/check_graph_limits.py /path/to/gamedbRC.slt
    python tools/check_graph_limits.py gamedbRC.slt --list
    python tools/check_graph_limits.py gamedbRC.slt --stock-induction

Data_Engine keeps EngineGraphingMaxPower (kW) and EngineGraphingMaxTorque (N*m),
the limits of the game's engine graph. For some engines one of them equals what
the model gives for one induction option; for most engines they do not, and
nothing here says which side is right. For every induction option this counts
the engines whose game limit is within 0.3 % of the model's peak torque or peak
power for that option. docs/ENGINE_POWER_MODEL.md explains how to read it.

With --stock-induction the model uses each engine's own stock turbo or supercharger and stock
intercooler instead of the highest-level ones, with every other part at its highest level, and an engine
is compared under its own stock aspiration only (an engine that comes with a single turbo, under the
single-turbo option, and so on).

The database is opened read-only in a private in-memory copy.
Needs Python 3.10 or newer and Zig 0.17.1 (see engine_power.py).
"""
import argparse
import sqlite3
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_sim_peaks as sim  # noqa: E402  (its names for the aspirations)
import engine_power  # noqa: E402

OPTIONS = {0: 'No forced induction', 1: 'Single turbo', 2: 'Twin turbo', 3: 'Quad turbo',
           4: 'Centrifugal supercharger (CSC)', 5: 'Displacement supercharger (DSC)'}


def report(engines, matches, per_option, tolerance=engine_power.GRAPH_TOLERANCE, list_engines=False,
           out=sys.stdout):
    print('Engines with a model result and both game limits: %d' % engines, file=out)
    print("Agreement with the game's own graph limits (within %.1f %%), by induction option:"
          % (tolerance * 100), file=out)
    print('  %-34s %7s %7s %7s %6s' % ('option', 'engines', 'torque', 'power', 'both'), file=out)
    for option in sorted(OPTIONS):
        if not per_option.get(option):
            continue
        found = matches.get(option, [])
        print('  %-34s %7d %7d %7d %6d' % (OPTIONS[option], per_option[option], sum(1 for m in found if m[1]),
                                          sum(1 for m in found if m[2]), sum(1 for m in found if m[1] and m[2])),
              file=out)
    unused = [OPTIONS[option] for option in sorted(OPTIONS) if not per_option.get(option)]
    if unused:
        print('No engine has: %s.' % ', '.join(unused), file=out)
    print('(An engine can agree under several options. The other engines disagree; this does not\n'
          'show which side is right for them.)', file=out)
    if list_engines:
        for option in sorted(matches):
            print('\n%s' % OPTIONS.get(option, 'option %d' % option), file=out)
            for media, torque_agrees, power_agrees, limit_nm, nm, limit_kw, kw in matches[option]:
                what = 'torque+power' if torque_agrees and power_agrees else 'torque' if torque_agrees else 'power'
                print('  %-26s %-12s game %7.0f hp %7.0f N*m | model %7.0f hp %7.0f N*m' % (
                    media, what, limit_kw * engine_power.KW_TO_HP, limit_nm, kw * engine_power.KW_TO_HP, nm), file=out)


def stock_induction_agreement(con, tolerance=engine_power.GRAPH_TOLERANCE):
    """{stock aspiration id: [engines, torque agrees, power agrees, both agree]}.

    Changes `con`: it drops the induction and intercooler rows that are not stock and runs the model, so the
    option of an engine's own stock aspiration is made from its stock turbo or supercharger, with the
    highest-level version of every other part. Each engine is compared under that option only.
    """
    sim.keep_stock_rows(con, sim.INDUCTION_TABLES)
    engine_power.compute(con)
    try:
        rows = con.execute(
            'SELECT E.AspirationID_Stock, E.EngineGraphingMaxPower, E.EngineGraphingMaxTorque, O.Hp, O.Nm '
            'FROM Data_Engine E JOIN FH2_EnginePowerOption O ON O.EngineID = E.EngineID AND O.OptId = '
            '  (CASE E.AspirationID_Stock WHEN 1 THEN 0 WHEN 2 THEN 1 WHEN 3 THEN 2 WHEN 4 THEN 3 '
            '   WHEN 5 THEN 5 WHEN 6 THEN 4 END) '
            'WHERE E.EngineGraphingMaxPower IS NOT NULL AND E.EngineGraphingMaxTorque IS NOT NULL').fetchall()
    except sqlite3.Error as error:
        raise engine_power.ToolError('Data_Engine has no graph limit or stock aspiration columns (%s).' % error)
    counts = {}
    for aspiration, limit_kw, limit_nm, hp, nm in rows:
        row = counts.setdefault(aspiration, [0, 0, 0, 0])
        torque = engine_power._agrees(limit_nm, nm, tolerance)
        power = engine_power._agrees(limit_kw, hp / engine_power.KW_TO_HP if hp is not None else None, tolerance)
        row[0] += 1
        row[1] += torque
        row[2] += power
        row[3] += torque and power
    return counts


def report_stock_induction(counts, tolerance=engine_power.GRAPH_TOLERANCE, out=sys.stdout):
    print("The model with each engine's stock turbo or supercharger and stock intercooler (every other part at",
          file=out)
    print("its highest level), against the game's own graph limits (within %.1f %%), under the stock aspiration "
          "only:" % (tolerance * 100), file=out)
    print('  %-28s %7s %7s %7s %6s' % ('stock aspiration', 'engines', 'torque', 'power', 'both'), file=out)
    for aspiration in sorted(counts):
        engines, torque, power, both = counts[aspiration]
        print('  %-28s %7d %7d %7d %6d' % (sim.CLASSES.get(aspiration, 'aspiration %s' % aspiration),
                                          engines, torque, power, both), file=out)
    print('(The other engines disagree; this does not show which side is right for them.)', file=out)


def main(argv=None, out=sys.stdout):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('database', type=Path, help='gamedbRC.slt (opened read-only)')
    parser.add_argument('--list', action='store_true', help='also list every agreeing engine')
    parser.add_argument('--stock-induction', action='store_true',
                        help="use each engine's stock turbo or supercharger and intercooler, "
                             "and compare it under its stock aspiration only")
    args = parser.parse_args(argv)
    try:
        con = engine_power.open_database(args.database)
        try:
            if args.stock_induction:
                counts = stock_induction_agreement(con)
            else:
                engine_power.compute(con)
                engines, matches = engine_power.graph_limit_agreement(con)
                per_option = engine_power.engines_per_option(con)
        finally:
            con.close()
    except engine_power.ToolError as error:
        print('error: %s' % error, file=sys.stderr)
        return 1
    if args.stock_induction:
        report_stock_induction(counts, out=out)
    else:
        report(engines, matches, per_option, list_engines=args.list, out=out)
    return 0


if __name__ == '__main__':
    sys.exit(main())
