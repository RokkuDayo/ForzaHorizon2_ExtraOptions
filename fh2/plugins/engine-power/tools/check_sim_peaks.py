"""How far the power model agrees with the game's own stock power and torque figures.

    python tools/check_sim_peaks.py /path/to/gamedbRC.slt
    python tools/check_sim_peaks.py gamedbRC.slt --list

Data_Car keeps SimPeakPower (tenths of a kW) and SimPeakTorque (hundreds of N*m) for the
stock car. This runs the same code as the plugin, but on the stock parts only (rows with
IsStock = 1), and compares the peak power and peak torque of each car's stock engine with
those two columns. The stock engine of a turbo car is run with its stock turbo, and so on.
docs/ENGINE_POWER_MODEL.md says what the result shows and what it does not.

The database is opened read-only in a private in-memory copy.
Needs Python 3.10 or newer and Zig 0.17.1 (see engine_power.py).
"""
import argparse
import sqlite3
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import engine_power  # noqa: E402

PLUGIN = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(PLUGIN))
import runner  # noqa: E402

# the part tables that the plugin reads
STOCK_TABLES = ('Camshaft', 'Displacement', 'Exhaust', 'FuelSystem', 'Ignition', 'Intake', 'Intercooler',
                'Manifold', 'OilCooling', 'PistonsCompression', 'Valves', 'TurboSingle', 'TurboTwin',
                'TurboQuad', 'CSC', 'DSC')
# List_Aspiration id of the stock engine -> the model's induction option (OptId)
OPTION_OF_ASPIRATION = {1: 0, 2: 1, 3: 2, 4: 3, 5: 5, 6: 4}
CLASSES = {1: 'Natural', 2: 'Single turbo', 3: 'Twin turbo', 4: 'Quad turbo',
           5: 'Displacement supercharger', 6: 'Centrifugal supercharger'}
# the tables of the induction hardware: the stock rows of these are the car's turbo or supercharger
INDUCTION_TABLES = ('Intercooler', 'TurboSingle', 'TurboTwin', 'TurboQuad', 'CSC', 'DSC')
TIGHT, LOOSE = 0.001, 0.01
POWER_UNIT = 10.0     # SimPeakPower / 10 = kW
TORQUE_UNIT = 100.0   # SimPeakTorque * 100 = N*m


def keep_stock_rows(con, tables=STOCK_TABLES):
    """Drop the upgrade rows of `tables` that are not stock; for every table the model sees the car as shipped."""
    for table in tables:
        name = 'List_UpgradeEngine' + table
        if runner.table_exists(con, name):
            con.execute('DELETE FROM %s WHERE IsStock IS NULL OR IsStock <> 1' % name)
    con.commit()


def stock_peaks(con):
    """[(car media name, aspiration id, game kW, game N*m, model kW, model N*m)], one per car.

    Changes `con`: it keeps the stock rows only and runs the model. Cars are skipped when they have
    no SimPeak figures, more or fewer than one stock engine, or no model result for the stock engine.
    """
    keep_stock_rows(con)
    engine_power.compute(con)
    try:
        rows = con.execute(
            'SELECT C.MediaName, E.AspirationID_Stock, C.SimPeakPower, C.SimPeakTorque, O.Hp, O.Nm '
            'FROM Data_Car C '
            'JOIN List_UpgradeEngine U ON U.Ordinal = C.Id AND U.IsStock = 1 '
            'JOIN Data_Engine E ON E.EngineID = U.EngineID '
            'JOIN FH2_EnginePowerOption O ON O.EngineID = U.EngineID AND O.OptId = '
            '  (CASE E.AspirationID_Stock WHEN 1 THEN 0 WHEN 2 THEN 1 WHEN 3 THEN 2 WHEN 4 THEN 3 '
            '   WHEN 5 THEN 5 WHEN 6 THEN 4 END) '
            'WHERE C.SimPeakPower > 0 AND C.SimPeakTorque > 0 '
            '  AND (SELECT COUNT(*) FROM List_UpgradeEngine X WHERE X.Ordinal = C.Id AND X.IsStock = 1) = 1 '
            'ORDER BY C.Id').fetchall()
    except sqlite3.Error as error:
        raise engine_power.ToolError('the database lacks Data_Car.SimPeakPower or SimPeakTorque (%s).' % error)
    return [(media or '?', asp, power / POWER_UNIT, torque * TORQUE_UNIT, hp / engine_power.KW_TO_HP, nm)
            for media, asp, power, torque, hp, nm in rows]


def summarize(records):
    """{aspiration id: counts}; the counts say how many cars are within TIGHT and LOOSE of the game."""
    out = {}
    for _media, asp, game_kw, game_nm, kw, nm in records:
        row = out.setdefault(asp, dict(cars=0, torque_tight=0, power_tight=0, torque_loose=0, power_loose=0))
        row['cars'] += 1
        torque_error, power_error = abs(nm / game_nm - 1), abs(kw / game_kw - 1)
        row['torque_tight'] += torque_error < TIGHT
        row['power_tight'] += power_error < TIGHT
        row['torque_loose'] += torque_error < LOOSE
        row['power_loose'] += power_error < LOOSE
    return out


def report(records, list_cars=False, out=sys.stdout):
    summary = summarize(records)
    print('Cars with a stock engine, SimPeak figures and a model result: %d' % len(records), file=out)
    print("The model on the stock parts only, against the game's stock peak power and torque:", file=out)
    print('  %-28s %5s %12s %11s %10s %9s' % ('stock aspiration', 'cars', 'torque 0.1%', 'power 0.1%', 'torque 1%',
                                              'power 1%'), file=out)
    for asp in sorted(summary):
        row = summary[asp]
        print('  %-28s %5d %12d %11d %10d %9d' % (CLASSES.get(asp, 'aspiration %s' % asp), row['cars'],
                                                  row['torque_tight'], row['power_tight'],
                                                  row['torque_loose'], row['power_loose']), file=out)
    print('(Turbo cars are run with flat boost. Some small turbo engines peak lower in the game, at low rpm,\n'
          'because the boost builds up there; the model does not have that.)', file=out)
    if list_cars:
        off = [r for r in records if abs(r[5] / r[3] - 1) >= TIGHT or abs(r[4] / r[2] - 1) >= TIGHT]
        print('\nCars off by 0.1 %% or more on torque or power (%d):' % len(off), file=out)
        for media, asp, game_kw, game_nm, kw, nm in off:
            print('  %-26s %-26s game %7.1f kW %7.1f N*m | model %7.1f kW %7.1f N*m (%+.2f %% / %+.2f %%)' % (
                media, CLASSES.get(asp, str(asp)), game_kw, game_nm, kw, nm,
                100 * (kw / game_kw - 1), 100 * (nm / game_nm - 1)), file=out)


def main(argv=None, out=sys.stdout):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('database', type=Path, help='gamedbRC.slt (opened read-only)')
    parser.add_argument('--list', action='store_true', help='also list the cars that are off by 0.1 %% or more')
    args = parser.parse_args(argv)
    try:
        con = engine_power.open_database(args.database)
        try:
            records = stock_peaks(con)
        finally:
            con.close()
    except engine_power.ToolError as error:
        print('error: %s' % error, file=sys.stderr)
        return 1
    if not records:
        print('error: no car has stock SimPeak figures and a model result.', file=sys.stderr)
        return 1
    report(records, list_cars=args.list, out=out)
    return 0


if __name__ == '__main__':
    sys.exit(main())
