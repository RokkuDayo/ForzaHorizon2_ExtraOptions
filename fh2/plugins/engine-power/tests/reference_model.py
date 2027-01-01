"""Reference implementation of the fully upgraded power model, in plain Python.

It follows the model in docs/ENGINE_POWER_MODEL.md but shares no code with the plugin
with the SQL, so agreement between the two is a real cross-check. It works on
an "export": a dict {'engines': [{'engine': {...}, 'upgrade_details': {...}}]}
(see make_fixture.py for the exact layout).

Where the SQL has a rule that is only a matter of SQL semantics (MAX ignores
NULL, COALESCE keeps 0.0, ties go to the lowest Id) the same rule is written
out here, so that odd rows give the same answer in both.
"""
import math

PART_TABLES = ['Displacement', 'Exhaust', 'FuelSystem', 'Ignition', 'Intake',
               'OilCooling', 'PistonsCompression', 'Valves', 'Manifold']
OPTION_NAMES = {0: 'none', 1: 'single turbo', 2: 'twin turbo', 3: 'quad turbo', 4: 'CSC', 5: 'DSC'}
KW_TO_HP = 1.34102
RAD_PER_RPM_KW = 2 * math.pi / 60000


def _rows(engine, table):
    detail = engine['upgrade_details'].get('List_UpgradeEngine' + table)
    return detail['all_rows'] if detail else []


def _highest(rows):
    """Rows that share the highest Level, lowest Id first (like ORDER BY Id)."""
    if not rows:
        return []
    top = max(r['Level'] for r in rows)
    return sorted((r for r in rows if r['Level'] == top), key=lambda r: r['Id'])


def _max_ignoring_none(values):
    values = [v for v in values if v is not None]
    return max(values) if values else None


def additive_gain(engine):
    total = 0.0
    for table in PART_TABLES:
        best = _max_ignoring_none(r['TorqueScale'] for r in _highest(_rows(engine, table)))
        if best is not None:
            total += best - 1.0
    return 1.0 + total


def intercooler(engine):
    best = _max_ignoring_none(r['MaxScaleScale'] for r in _highest(_rows(engine, 'Intercooler')))
    return 1.0 if best is None else best


def _rob(row):
    return 1.0 if row['RobScale'] is None else row['RobScale']


def _valid_turbo(row):
    return row['MaxScale'] is not None


def _valid_supercharger(row):
    return row['ZeroRPMScale'] is not None and row['RedlineRPMScale'] is not None


def options(engine):
    """[(OptId, kind, row)]: highest Level row of each induction table that is usable."""
    found = [(0, 'none', None)]
    for opt_id, table in ((1, 'TurboSingle'), (2, 'TurboTwin'), (3, 'TurboQuad')):
        usable_rows = [r for r in _highest(_rows(engine, table)) if _valid_turbo(r)]
        if usable_rows:
            found.append((opt_id, 'turbo', usable_rows[0]))
    for opt_id, table in ((4, 'CSC'), (5, 'DSC')):
        usable_rows = [r for r in _highest(_rows(engine, table)) if _valid_supercharger(r)]
        if usable_rows:
            found.append((opt_id, 'supercharger', usable_rows[0]))
    return found


def camshaft(engine):
    rows = _highest(_rows(engine, 'Camshaft'))
    return rows[0] if rows else None


def curve_of(engine):
    return engine['upgrade_details'].get('selected_full_throttle_torque_curve')


def curve_value(values, count, rpm):
    """Linear interpolation, 100 rpm per entry, flat after the last valid entry."""
    x = rpm / 100.0
    i = int(x)
    if i >= count - 2:
        return values[count - 2]
    return values[i] + (values[i + 1] - values[i]) * (x - i)


def usable(engine):
    """True if the SQL is expected to model this engine."""
    curve, cam = curve_of(engine), camshaft(engine)
    return bool(curve and cam and curve['NumTorqueValues'] >= 3 and curve['TorqueScale'] > 0
                and cam['RedlineRPM'] is not None and cam['RedlineRPM'] >= 1000)


def peaks(engine, kind, row):
    """(torque Nm, rpm, power kW, rpm) of the best sample for one induction option."""
    curve = curve_of(engine)
    count = curve['NumTorqueValues']
    values = [curve['v%d' % i] for i in range(count)]
    redline = camshaft(engine)['RedlineRPM']
    gain, cooler = additive_gain(engine), intercooler(engine)
    best_t, best_t_rpm, best_p, best_p_rpm = 0.0, None, 0.0, None
    rpm = 1000
    while rpm <= redline:
        # every scale adds its own gain to A: nothing is multiplied with A
        if kind == 'none':
            factor = gain
        elif kind == 'turbo':
            factor = gain + (row['MaxScale'] - 1.0) * cooler + (_rob(row) - 1.0)
        else:
            boost = row['ZeroRPMScale'] + (row['RedlineRPMScale'] - row['ZeroRPMScale']) * (rpm / redline)
            factor = gain + (boost * cooler - 1.0) + (_rob(row) - 1.0)
        torque = curve['TorqueScale'] * curve_value(values, count, rpm) * factor
        power = torque * rpm * RAD_PER_RPM_KW
        if best_t_rpm is None or torque > best_t:
            best_t, best_t_rpm = torque, rpm
        if best_p_rpm is None or power > best_p:
            best_p, best_p_rpm = power, rpm
        rpm += 50
    return best_t, best_t_rpm, best_p, best_p_rpm


def model(engine):
    """({OptId: (Nm, rpm, kW, rpm)}, best OptId by power; ties go to the lower id)."""
    result = {opt_id: peaks(engine, kind, row) for opt_id, kind, row in options(engine)}
    best = max(result, key=lambda o: (result[o][2], -o))
    return result, best
