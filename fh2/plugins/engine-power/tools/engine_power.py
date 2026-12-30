"""Engine power catalog for Forza Horizon 2, built offline from the game database.

Reads gamedbRC.slt (it is only opened read-only, in a private in-memory copy),
works out every engine's fully upgraded power with the same code as the in-game
plugin, and writes a CSV file, a JSON file and one searchable HTML page.

    python tools/engine_power.py /path/to/gamedbRC.slt
    python tools/engine_power.py gamedbRC.slt --search w12
    python tools/engine_power.py gamedbRC.slt --layout V --top 20 --format none

Needs Python 3.10 or newer (tested on 3.13) and Zig 0.17.1. The first run builds the plugin
library for this computer with the zig that FH2_ZIG or PATH names. The numbers are estimates;
see docs/ENGINE_POWER_MODEL.md for the model and how far it has been checked.
"""
import argparse
import csv
import datetime
import json
from pathlib import Path
import sqlite3
import sys

PLUGIN = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(PLUGIN))
import runner  # noqa: E402

FAMILY = {1: 'V', 2: 'W', 3: 'Inline', 4: 'Rotary', 5: 'Flat'}
LETTER = {'V': 'V', 'W': 'W', 'Inline': 'I', 'Flat': 'Flat-'}
# CylinderID -> cylinders. Read off the engines whose names state their layout
# (V6/V8/V10/V12, W16, I4/I5/I6, F4/F6); the same IDs hold for every layout.
CYLINDERS = {1: 4, 2: 5, 3: 6, 4: 8, 5: 10, 6: 12, 7: 16}
ASPIRATION = {1: 'Natural', 2: 'Turbo', 3: 'Twin turbo', 4: 'Quad turbo',
              5: 'Displacement supercharger', 6: 'Centrifugal supercharger'}
SETUPS = ['No forced induction', 'Single turbo', 'Twin turbo', 'Quad turbo',
          'Centrifugal supercharger (CSC)', 'Displacement supercharger (DSC)']
SYNTHETIC_ID = 1 << 30  # engine-swap rows added by the mod have Ids from here up
KW_TO_HP = 1.34102  # the factor the plugin uses
GRAPH_TOLERANCE = 0.003  # how close the game's graph limit must be to count as agreeing
NEEDED_TABLES = ('Data_Engine', 'List_TorqueCurve', 'List_UpgradeEngineCamshaft')
TEMPLATE = Path(__file__).with_name('catalog_template.html')


class ToolError(Exception):
    """A problem the user can act on; main() prints it without a traceback."""


def layout_of(config_id, cylinder_id):
    """(family, cylinders or None, label) such as ('W', 12, 'W12')."""
    family = FAMILY.get(config_id, 'Other')
    if family == 'Rotary':
        return family, None, 'Rotary'
    count = CYLINDERS.get(cylinder_id)
    return family, count, LETTER.get(family, '?') + (str(count) if count else '?')


def open_database(path):
    """A private in-memory copy of the database; the file is opened read-only."""
    path = Path(path)
    if not path.is_file():
        raise ToolError('%s is not a file.' % path)
    try:
        source = sqlite3.connect(path.resolve().as_uri() + '?mode=ro', uri=True)
        try:
            source.execute('SELECT COUNT(*) FROM sqlite_master').fetchone()
            copy = sqlite3.connect(':memory:')
            source.backup(copy)
        finally:
            source.close()
    except sqlite3.DatabaseError as error:
        raise ToolError('%s is not a readable SQLite database (%s). If it went through a text-mode copy '
                        'or upload, copy the original again as a binary file.' % (path, error))
    missing = [t for t in NEEDED_TABLES if not runner.table_exists(copy, t)]
    if missing:
        copy.close()
        raise ToolError('%s does not look like the Forza Horizon 2 database (missing %s).'
                        % (path.name, ', '.join(missing)))
    return copy


def compute(con):
    """Run the power model; leaves FH2_EnginePower and FH2_EnginePowerOption in `con`, a private copy."""
    for table in ('FH2_EnginePower', 'FH2_EnginePowerOption'):
        con.execute('DROP TABLE IF EXISTS ' + table)  # the plugin does nothing when they exist
    try:
        status, detail = runner.run_model(con)
    except runner.PluginError as error:
        raise ToolError(str(error))
    if status != runner.OK:
        raise ToolError('the power model stopped (%s): %s' % (status, detail[2]))


def _rows(con, sql):
    cursor = con.execute(sql)
    names = [column[0] for column in cursor.description]
    return [dict(zip(names, row)) for row in cursor.fetchall()]


def _round(value):
    return None if value is None else round(value, 1)


def _agrees(limit, model, tolerance):
    return (limit is not None and limit > 0 and model is not None and model > 0
            and abs(limit / model - 1) < tolerance)


def graph_limit_agreement(con, tolerance=GRAPH_TOLERANCE):
    """Compares the model with Data_Engine.EngineGraphingMaxPower (kW) and EngineGraphingMaxTorque (N*m).

    `compute` must have run. Returns (engines, matches): `engines` counts the engines with a model result
    and both game limits; `matches` maps an induction option to a list of
    (media name, torque agrees, power agrees, game N*m, model N*m, game kW, model kW), sorted by media name,
    for the engines whose game limit is within `tolerance` of the model on at least one of the two.
    """
    try:
        rows = con.execute(
            'SELECT E.EngineID, E.MediaName, E.EngineGraphingMaxPower, E.EngineGraphingMaxTorque, '
            'O.OptId, O.Hp, O.Nm FROM Data_Engine E JOIN FH2_EnginePowerOption O ON O.EngineID = E.EngineID '
            'ORDER BY E.EngineID, O.OptId').fetchall()
    except sqlite3.Error as error:
        raise ToolError('Data_Engine has no graph limit columns (%s).' % error)
    matches, engines = {}, set()
    for engine_id, media, limit_kw, limit_nm, option, hp, nm in rows:
        if limit_kw is None or limit_nm is None:
            continue
        engines.add(engine_id)
        kw = hp / KW_TO_HP if hp is not None else None
        torque_agrees = _agrees(limit_nm, nm, tolerance)
        power_agrees = _agrees(limit_kw, kw, tolerance)
        if torque_agrees or power_agrees:
            matches.setdefault(option, []).append(
                (media or str(engine_id), torque_agrees, power_agrees, limit_nm, nm, limit_kw, kw))
    for found in matches.values():
        found.sort()
    return len(engines), matches


def engines_per_option(con):
    """{induction option: number of engines that have it and both game limits}; `compute` must have run."""
    try:
        return dict(con.execute(
            'SELECT O.OptId, COUNT(*) FROM Data_Engine E JOIN FH2_EnginePowerOption O ON O.EngineID = E.EngineID '
            'WHERE E.EngineGraphingMaxPower IS NOT NULL AND E.EngineGraphingMaxTorque IS NOT NULL '
            'GROUP BY O.OptId').fetchall())
    except sqlite3.Error as error:
        raise ToolError('Data_Engine has no graph limit columns (%s).' % error)


def limit_summary(con):
    """The counts the catalog page quotes, or None when the game's limits are not in the database."""
    try:
        engines, matches = graph_limit_agreement(con)
    except ToolError:
        return None
    if not engines:
        return None
    na = matches.get(0, [])
    boosted = [m for option, found in matches.items() if option != 0 for m in found]
    close = [m for m in boosted if abs(m[4] / m[3] - 1) < 0.025 and abs(m[6] / m[5] - 1) < 0.025]
    return {'engines': engines, 'naTorque': sum(1 for m in na if m[1]), 'naPower': sum(1 for m in na if m[2]),
            'boosted': len(boosted), 'boostedBoth': len(close)}


def collect(con, source=''):
    """One record per Data_Engine row, plus a meta dict. `compute` must have run."""
    try:
        return _collect(con, source)
    except sqlite3.Error as error:
        raise ToolError('unexpected database layout: %s' % error)


def _collect(con, source):
    engines = _rows(con, 'SELECT * FROM Data_Engine ORDER BY EngineID')
    power = {r['EngineID']: r for r in _rows(con, 'SELECT * FROM FH2_EnginePower')}
    options = {}
    for r in _rows(con, 'SELECT * FROM FH2_EnginePowerOption ORDER BY EngineID, OptId'):
        options.setdefault(r['EngineID'], []).append(
            [r['OptId'], _round(r['Hp']), r['HpRpm'], _round(r['Nm']), r['NmRpm']])

    stock = {}
    if runner.table_exists(con, 'List_UpgradeEngine') and runner.table_exists(con, 'Data_Car'):
        for r in _rows(con, 'SELECT U.EngineID AS EngineID, C.MediaName AS Media FROM List_UpgradeEngine U '
                            'JOIN Data_Car C ON C.Id = U.Ordinal WHERE U.IsStock = 1 AND U.Id < %d '
                            'ORDER BY C.MediaName' % SYNTHETIC_ID):
            if r['Media']:
                stock.setdefault(r['EngineID'], []).append(r['Media'])

    # The engines the mod offers as swaps (see FH2_EngineSwapSources in fh2/engine_swaps.c), in the
    # order the plugin gives them: strongest first, ties by EngineID.
    sources = []
    if runner.table_exists(con, 'List_UpgradeEngineDisplacement'):
        sources = [row[0] for row in con.execute(
            "SELECT E.EngineID FROM Data_Engine E WHERE E.EngineID BETWEEN 1 AND 32767 "
            "AND E.[EngineMass-kg] > 0 AND COALESCE(E.MediaName, '') <> '' "
            "AND EXISTS (SELECT 1 FROM List_UpgradeEngineCamshaft P WHERE P.EngineID = E.EngineID AND P.IsStock = 1) "
            "AND EXISTS (SELECT 1 FROM List_UpgradeEngineDisplacement P WHERE P.EngineID = E.EngineID AND P.IsStock = 1)")]
    sources.sort(key=lambda e: (-(power[e]['Hp'] if e in power else -1.0), e))
    swap_rank = {engine: place for place, engine in enumerate(sources, start=1)}

    records = []
    for e in engines:
        engine_id = e['EngineID']
        family, count, label = layout_of(e.get('ConfigID'), e.get('CylinderID'))
        name = (e.get('EngineName') or '').strip()
        if name.startswith('_&'):  # a localisation key, not text
            name = ''
        p = power.get(engine_id)
        records.append({
            'id': engine_id, 'media': e.get('MediaName') or '', 'name': name,
            'layout': family, 'cyl': count, 'label': label,
            'asp': ASPIRATION.get(e.get('AspirationID_Stock'), ''), 'mass': e.get('EngineMass-kg'),
            'hp': _round(p['Hp']) if p else None, 'hpRpm': p['HpRpm'] if p else None,
            'opt': p['HpOpt'] if p else None, 'nm': _round(p['Nm']) if p else None,
            'nmRpm': p['NmRpm'] if p else None, 'naHp': _round(p['NaHp']) if p else None,
            'naNm': _round(p['NaNm']) if p else None, 'redline': p['Redline'] if p else None,
            'rank': p['RankHp'] if p else None, 'swap': swap_rank.get(engine_id),
            'stock': stock.get(engine_id, []), 'opts': options.get(engine_id, []),
        })
    meta = {'source': Path(source).name if source else '', 'generated': datetime.date.today().isoformat(),
            'engines': len(records), 'limits': limit_summary(con)}
    return records, meta


def matches(record, words):
    """True if every word appears in the engine's id, names, layout, setup or stock cars."""
    haystack = ' '.join([str(record['id']), record['media'], record['name'], record['label'], record['layout'],
                         ' '.join(record['stock']),
                         SETUPS[record['opt']] if record['opt'] is not None else '']).lower()
    return all(word in haystack for word in words.lower().split())


def setup_name(record):
    return SETUPS[record['opt']] if record['opt'] is not None else ''


def write_csv(records, path):
    columns = [('rank', lambda r: r['rank']), ('engine_id', lambda r: r['id']),
               ('media_name', lambda r: r['media']), ('engine_name', lambda r: r['name']),
               ('layout', lambda r: r['label']), ('stock_aspiration', lambda r: r['asp']),
               ('best_hp', lambda r: r['hp']), ('best_hp_rpm', lambda r: r['hpRpm']),
               ('best_setup', setup_name), ('torque_nm', lambda r: r['nm']),
               ('torque_rpm', lambda r: r['nmRpm']), ('hp_without_boost', lambda r: r['naHp']),
               ('torque_without_boost_nm', lambda r: r['naNm']), ('redline_rpm', lambda r: r['redline']),
               ('swap_rank', lambda r: r['swap']), ('mass_kg', lambda r: r['mass']),
               ('stock_in', lambda r: '; '.join(r['stock']))]
    with open(path, 'w', encoding='utf-8', newline='') as handle:
        writer = csv.writer(handle)
        writer.writerow([name for name, _ in columns])
        for record in sorted(records, key=lambda r: (r['rank'] is None, r['rank'] or 0, r['id'])):
            writer.writerow(['' if get(record) is None else get(record) for _, get in columns])


def write_json(records, meta, path):
    with open(path, 'w', encoding='utf-8', newline='\n') as handle:
        json.dump({'meta': meta, 'engines': records}, handle, indent=1, ensure_ascii=False)
        handle.write('\n')


def records_as_lines(records):
    """A JSON array with one record per line."""
    return '[\n' + ',\n'.join(json.dumps(r, separators=(',', ':'), ensure_ascii=False) for r in records) + '\n]\n'


def _inline_safe(text):
    """Keeps JSON from ending its <script> block early."""
    return text.replace('<', '\\u003c')


def page_fragment(records, meta, with_data=True):
    """The catalog page without the html/head/body wrapper (what an Artifact publish expects)."""
    page = TEMPLATE.read_text(encoding='utf-8')
    data = _inline_safe(records_as_lines(records)) if with_data else ''
    return page.replace('__META__', _inline_safe(json.dumps(meta))).replace('__DATA__', data)


def write_html(records, meta, path):
    head, _, body = page_fragment(records, meta).partition('<!--page-->')
    with open(path, 'w', encoding='utf-8', newline='\n') as handle:
        handle.write('<!doctype html>\n<html lang="en">\n<head>\n<meta charset="utf-8">\n'
                     '<meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover">\n')
        handle.write(head + '</head>\n<body>\n' + body + '</body>\n</html>\n')


def print_table(records, top, out=sys.stdout):
    shown = records[:top] if top else records
    print('%4s  %6s  %-8s  %7s  %6s  %7s  %-32s  %5s  %s' % (
        'rank', 'id', 'layout', 'hp', '@rpm', 'N*m', 'best setup', 'swap#', 'engine'), file=out)
    for r in shown:
        print('%4s  %6d  %-8s  %7s  %6s  %7s  %-32s  %5s  %s' % (
            r['rank'] if r['rank'] is not None else '-', r['id'], r['label'],
            '%.0f' % r['hp'] if r['hp'] is not None else '-', r['hpRpm'] if r['hpRpm'] is not None else '-',
            '%.0f' % r['nm'] if r['nm'] is not None else '-', setup_name(r) or 'no data',
            r['swap'] if r['swap'] is not None else '-', r['media'] + (' - ' + r['name'] if r['name'] else '')),
            file=out)
    if len(records) > len(shown):
        print('... %d more (raise --top, or use the files)' % (len(records) - len(shown)), file=out)


def main(argv=None, out=sys.stdout):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('database', type=Path, help='gamedbRC.slt (opened read-only)')
    parser.add_argument('--out', type=Path, default=Path('engine_power_catalog'),
                        help='folder for the files (default: engine_power_catalog)')
    parser.add_argument('--format', default='csv,json,html',
                        help='files to write: any of csv, json, html, comma separated, or none')
    parser.add_argument('--search', default='', help='list only engines matching these words')
    parser.add_argument('--layout', choices=['V', 'W', 'Inline', 'Flat', 'Rotary'],
                        help='list only this layout')
    parser.add_argument('--top', type=int, default=15, help='rows to list (0 = all; default 15)')
    args = parser.parse_args(argv)
    formats = {f.strip() for f in args.format.split(',') if f.strip() and f.strip() != 'none'}
    unknown = formats - {'csv', 'json', 'html'}
    if unknown:
        parser.error('unknown format: ' + ', '.join(sorted(unknown)))
    try:
        con = open_database(args.database)
        try:
            compute(con)
            records, meta = collect(con, args.database)
        finally:
            con.close()
    except ToolError as error:
        print('engine_power: %s' % error, file=sys.stderr)
        return 1

    modelled = sum(r['hp'] is not None for r in records)
    print('%d engines read, %d with a power estimate.' % (len(records), modelled), file=out)
    listed = sorted((r for r in records if (not args.layout or r['layout'] == args.layout) and
                     matches(r, args.search)), key=lambda r: (r['rank'] is None, r['rank'] or 0, r['id']))
    print_table(listed, args.top, out)
    if formats:
        args.out.mkdir(parents=True, exist_ok=True)
        if 'csv' in formats:
            write_csv(records, args.out / 'engine_power.csv')
        if 'json' in formats:
            write_json(records, meta, args.out / 'engine_power.json')
        if 'html' in formats:
            write_html(records, meta, args.out / 'engine_power.html')
        print('Wrote %s in %s' % (', '.join('engine_power.' + f for f in sorted(formats)), args.out), file=out)
    return 0


if __name__ == '__main__':
    sys.exit(main())
