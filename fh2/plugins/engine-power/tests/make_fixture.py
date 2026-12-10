"""A fake engine export for the tests. Nothing in it is Forza data.

The layout matches the JSON export of a real gamedbRC.slt as far as the plugin
needs it: {'engines': [{'engine': Data_Engine row, 'upgrade_details': {table: {
'all_rows': [...]}, 'selected_full_throttle_torque_curve': {...}}}]}.

Besides random engines it holds one engine for every odd case the SQL has to
handle (EDGE maps a case name to its EngineID). Invented values only follow
the shape of real ones, e.g. torque curves with a negative end marker.
"""
import random

CURVE_SLOTS = 246
END_MARKER = -2.63
PART_TABLES = ('Displacement', 'Exhaust', 'FuelSystem', 'Ignition', 'Intake', 'OilCooling',
               'PistonsCompression', 'Valves', 'Manifold')

_DROP = dict(TorqueDropOffRPM0=9000.0, TorqueDropOffRPM1=15000.0,
             TorqueDropOffScale0=1.0, TorqueDropOffScale1=0.75)
_TORQUE_PART = dict(ManufacturerID=0, MassDiff=0.0, Price=1000, TorqueScale=1.0)
_AIRFLOW = dict(ManufacturerID=0, PartsStringID=0, MassDiff=0.0, DragScale=1.0,
                WindInstabilityScale=1.0, Price=1000)
TEMPLATES = {
    'Camshaft': dict(ManufacturerID=0, MassDiff=0.0, Price=0, RedlineRPM=7000.0, StallRPM=800.0,
                     StartRPM=2500.0, RedlineWearSpeed=0.01, TorqueCurveMaxRPM=7500.0,
                     NumRPMEntriesArray=76, TorqueCurveFullThrottleID=0),
    'Displacement': dict(ManufacturerID=0, Price=1000, TorqueScale=1.0, Disp=3000),
    'Exhaust': dict(_AIRFLOW, WeightDistDiff=0.0, TorqueScale=1.0),
    'FuelSystem': dict(_AIRFLOW, WeightDistDiff=0.0, TorqueScale=1.0),
    'Ignition': dict(_AIRFLOW, TorqueScale=1.0),
    'Intake': dict(_AIRFLOW, TorqueScale=1.0),
    'Intercooler': dict(_AIRFLOW, WeightDistDiff=0.0, MaxScaleScale=1.0),
    'OilCooling': dict(ManufacturerID=0, MassDiff=0.0, WeightDistDiff=0.0, Price=1000, TorqueScale=1.0),
    'PistonsCompression': dict(_TORQUE_PART),
    'Valves': dict(_TORQUE_PART),
    'Manifold': dict(_TORQUE_PART),
    'RestrictorPlate': dict(_TORQUE_PART),
    'Flywheel': dict(ManufacturerId=0, MassDiff=0.0, Price=1000, MomentInertia=0.3),
}
for _table in ('TurboSingle', 'TurboTwin', 'TurboQuad'):
    TEMPLATES[_table] = dict(ManufacturerID=0, MassDiff=0.0, WeightDistDiff=0.0, Price=5000,
                             MomentInertia=40.0, MaxScale=1.7, PowerMaxScale=200.0, MinScale=0.9,
                             PowerMinScale=10.0, RobScale=0.9, **_DROP)
for _table in ('CSC', 'DSC'):
    TEMPLATES[_table] = dict(ManufacturerID=0, PartsStringID=0, MassDiff=0.0, WeightDistDiff=0.0,
                             DragScale=1.0, WindInstabilityScale=1.0, Price=5000,
                             ZeroRPMScale=0.9, RedlineRPMScale=1.3, RobScale=0.95, **_DROP)

# Case name -> EngineID. Keep the numbers stable: tests refer to them by name.
EDGE = {name: 9001 + i for i, name in enumerate([
    'NA_ONLY', 'ODD_REDLINE', 'SHORT_CURVE', 'TIED_TOP', 'SC_ONLY', 'ALL_INDUCTION',
    'NO_INTERCOOLER', 'NO_CURVE', 'LOW_REDLINE', 'BAD_TURBO', 'ZERO_ROB', 'NULL_ROB',
    'TWIN_A', 'TWIN_B', 'NO_CAMSHAFT', 'FLAT_TORQUE', 'MIN_CURVE', 'WINDOW_A', 'WINDOW_B',
    'KNOWN_NA', 'KNOWN_TURBO', 'KNOWN_SC'])}


def make_curve(curve_id, count, scale, peak=0.6, floor=0.5, flat=False):
    """Torque curve: `count` slots of 100 rpm, the last one a negative end marker."""
    values, span, width = [], max(1, count - 2), max(peak, 1.0 - peak)
    for i in range(count - 1):
        x = i / span
        values.append(1.0 if flat else round(floor + (1.0 - floor) * (1.0 - ((x - peak) / width) ** 2), 6))
    values.append(END_MARKER)
    curve = {'TorqueCurveID': curve_id, 'TorqueScale': scale, 'NumTorqueValues': count}
    for i in range(CURVE_SLOTS):
        curve['v%d' % i] = values[i] if i < count else 0.0
    curve['ZeroThrottleTorqueScale'] = 0.0
    return curve


class Engine:
    """Collects the rows of one engine."""

    def __init__(self, engine_id, media=None, mass=180.0):
        self.engine_id = engine_id
        self.media = 'FIX_Engine%d' % engine_id if media is None else media
        self.mass = mass
        self.tables = {}
        self.curve = None

    def add(self, table, level, stock=0, **columns):
        template = TEMPLATES[table]
        unknown = set(columns) - set(template)
        if unknown:
            raise KeyError('%s has no column %s' % (table, sorted(unknown)))
        rows = self.tables.setdefault(table, [])
        row = {'Id': self.engine_id * 1000 + len(rows), 'EngineID': self.engine_id,
               'Level': level, 'IsStock': stock}
        row.update(template)
        row.update(columns)
        rows.append(row)
        return row

    def ladder(self, table, scales, key='TorqueScale', first_level=1):
        """One row per scale; Levels count up, the first row is the stock part."""
        for step, scale in enumerate(scales):
            self.add(table, first_level + step, 1 if step == 0 else 0, **{key: scale})

    def camshaft(self, redline, curve, levels=((1, 1), (2, 0), (3, 0))):
        """Camshaft rows; only the highest Level may point at the real curve."""
        top = max(level for level, _ in levels)
        for level, stock in levels:
            self.add('Camshaft', level, stock,
                     RedlineRPM=float(redline) if level == top else float(redline) - 500.0,
                     TorqueCurveFullThrottleID=curve['TorqueCurveID'] if level == top else 0)
        self.curve = curve

    def basic_parts(self, gains=None):
        """Every torque part with its default ladder; `gains` maps table -> list of scales."""
        gains = gains or {}
        for table in PART_TABLES:
            if table in gains or table != 'Manifold':
                self.ladder(table, gains.get(table, [1.0, 1.02, 1.04]))
        self.ladder('Flywheel', [0.3, 0.25, 0.2], key='MomentInertia')
        self.ladder('Intercooler', [1.0, 1.04, 1.08], key='MaxScaleScale')

    def export(self):
        details = {'List_UpgradeEngine' + t: {'all_rows': rows} for t, rows in self.tables.items()}
        details['selected_full_throttle_torque_curve'] = self.curve
        engine = {'EngineID': self.engine_id, 'EngineMass-kg': self.mass, 'MediaName': self.media,
                  'ConfigID': 1, 'CylinderID': 4, 'AspirationID_Stock': 1, 'EngineName': ''}
        return {'engine': engine, 'upgrade_details': details}


def _turbo(rng, level):
    return dict(MinScale=round(rng.uniform(0.8, 1.0), 4), MaxScale=round(1.3 + 0.2 * level + rng.uniform(0, 0.3), 4),
                PowerMinScale=10.0, PowerMaxScale=float(rng.randint(40, 260)),
                RobScale=round(rng.uniform(0.85, 0.95), 4))


def random_engine(rng, engine_id):
    redline = rng.randrange(5500, 9501, 50)
    count = redline // 100 + rng.randint(2, 8)
    engine = Engine(engine_id, mass=float(rng.randint(60, 400)))
    curve = make_curve(engine_id * 1000, count, round(rng.uniform(120, 900), 2),
                       peak=rng.uniform(0.35, 0.8), floor=rng.uniform(0.3, 0.7))
    engine.camshaft(redline, curve)
    engine.basic_parts({t: [round(1.0 + rng.uniform(0, 0.03) * k, 6) for k in range(rng.randint(1, 4))]
                        for t in PART_TABLES if t != 'Manifold' or rng.random() < 0.55})
    for table in rng.choice([(), ('TurboSingle',), ('TurboTwin',), ('TurboSingle', 'TurboTwin'),
                             ('TurboTwin', 'TurboQuad')]):
        for level in (1, 2, 3):
            engine.add(table, level, 1 if level == 1 and rng.random() < 0.3 else 0, **_turbo(rng, level))
    for table in ('CSC', 'DSC'):
        if rng.random() < 0.3:
            for level in (1, 2, 3):
                engine.add(table, level, 0, ZeroRPMScale=round(rng.uniform(0.8, 1.6), 4),
                           RedlineRPMScale=round(rng.uniform(1.0, 1.6), 4),
                           RobScale=round(rng.uniform(0.9, 0.97), 4))
    if rng.random() < 0.1:
        engine.ladder('RestrictorPlate', [1.0, 2.0])  # must not change anything
    return engine


def edge_engines(rng):
    """One engine per odd case; see the comments for what each one checks."""
    out = {}

    def new(name, redline=7000, count=None, scale=300.0, **curve_options):
        engine = Engine(EDGE[name])
        count = count or redline // 100 + 5
        engine.camshaft(redline, make_curve(EDGE[name] * 1000, count, scale, **curve_options))
        out[name] = engine
        return engine

    for name, kwargs in (('NA_ONLY', {}), ('ODD_REDLINE', {'redline': 7225}),  # redline off the 50 rpm grid
                         ('SHORT_CURVE', {'redline': 6000, 'count': 40}),  # redline above the curve
                         ('MIN_CURVE', {'redline': 3000, 'count': 3}),  # one valid sample
                         ('FLAT_TORQUE', {'flat': True})):  # torque peak ties on every rpm
        new(name, **kwargs).basic_parts()

    # Rows that share the top Level. Camshaft: the lowest Id decides. Torque parts: the
    # largest TorqueScale counts. Turbo: the lowest Id among the usable rows decides.
    tied = new('TIED_TOP')
    tied.tables['Camshaft'].append(dict(tied.tables['Camshaft'][-1], Id=tied.engine_id * 1000 + 50,
                                        RedlineRPM=9000.0, TorqueCurveFullThrottleID=0))
    tied.basic_parts({'Exhaust': [1.0, 1.02]})
    tied.add('Exhaust', 2, 0, TorqueScale=1.05)
    for level in (1, 2):
        tied.add('TurboSingle', level, 0, **_turbo(rng, level))
    tied.add('TurboSingle', 3, 0, MinScale=None, MaxScale=None)  # lowest Id at the top Level, unusable
    tied.add('TurboSingle', 3, 0, **_turbo(rng, 3))  # next Id, usable: this row counts

    sc = new('SC_ONLY')
    sc.basic_parts()
    sc.ladder('CSC', [0.9, 1.0, 1.1], key='ZeroRPMScale')

    everything = new('ALL_INDUCTION', redline=8000)
    everything.basic_parts()
    for table in ('TurboSingle', 'TurboTwin', 'TurboQuad'):
        for level in (1, 2, 3):
            everything.add(table, level, 0, **_turbo(rng, level))
    for table in ('CSC', 'DSC'):
        for level in (1, 2, 3):
            everything.add(table, level, 0, ZeroRPMScale=0.9 + 0.1 * level, RedlineRPMScale=1.1 + 0.1 * level)

    bare = new('NO_INTERCOOLER')
    bare.basic_parts()
    del bare.tables['Intercooler']
    bare.add('TurboTwin', 1, 0, MaxScale=2.0)

    missing = new('NO_CURVE')
    missing.basic_parts()
    missing.curve = None  # the camshaft names a curve that is not in the table

    new('LOW_REDLINE', redline=900, count=12).basic_parts()  # below the 1000 rpm start

    bad = new('BAD_TURBO')
    bad.basic_parts()
    bad.add('TurboSingle', 1, 0, MaxScale=None)  # missing value
    bad.add('TurboTwin', 1, 0, MaxScale=None)
    bad.add('CSC', 1, 0, ZeroRPMScale=None)

    for name, rob in (('ZERO_ROB', 0.0), ('NULL_ROB', None)):  # 0.0 takes away 1.0, NULL counts as 1.0
        engine = new(name)
        engine.basic_parts()
        engine.add('TurboSingle', 1, 0, RobScale=rob)
        engine.add('DSC', 1, 0, RobScale=rob)

    for name in ('TWIN_A', 'TWIN_B'):  # same data, different EngineID: rank ties go to the lower id
        engine = new(name, scale=410.0, peak=0.5)
        engine.basic_parts()
        engine.add('TurboSingle', 1, 0, **_turbo(random.Random(3), 1))

    out['NO_CAMSHAFT'] = Engine(EDGE['NO_CAMSHAFT'])  # rows in Data_Engine only
    out['NO_CAMSHAFT'].basic_parts()

    # MinScale, PowerMinScale and PowerMaxScale are not part of the model: two turbos that
    # differ only in those columns must give the same result.
    for name, window in (('WINDOW_A', dict(PowerMinScale=0.0, PowerMaxScale=0.001, MinScale=0.8)),
                         ('WINDOW_B', dict(PowerMinScale=1e6, PowerMaxScale=2e6, MinScale=1.5))):
        engine = new(name)
        engine.basic_parts()
        engine.add('TurboSingle', 1, 0, MaxScale=1.9, **window)

    # Hand-checkable engines (tests compute the expected numbers from first principles).
    plain = new('KNOWN_NA', redline=6000, scale=100.0, flat=True)
    plain.ladder('Intake', [1.0, 1.10])
    plain.ladder('Exhaust', [1.0, 1.05])
    turbo = new('KNOWN_TURBO', redline=6000, scale=100.0, flat=True)
    turbo.ladder('Intercooler', [1.0, 1.5], key='MaxScaleScale')
    turbo.add('TurboSingle', 1, 0, PowerMinScale=0.0, PowerMaxScale=40.0, MinScale=1.0, MaxScale=2.0, RobScale=0.5)
    charger = new('KNOWN_SC', redline=6000, scale=100.0, flat=True)
    charger.ladder('Intercooler', [1.0, 1.5], key='MaxScaleScale')
    charger.add('CSC', 1, 0, ZeroRPMScale=1.0, RedlineRPMScale=2.0, RobScale=1.0)
    return out


def build_export(seed=20260101, random_engines=36):
    rng = random.Random(seed)
    engines = [random_engine(rng, 100 + i).export() for i in range(random_engines)]
    engines += [engine.export() for engine in edge_engines(rng).values()]
    return {'source_database': 'fixture', 'candidate_count': len(engines),
            'ranking_note': 'invented data for tests', 'engines': engines}
