"""Adds cars and the engine-swap rows that fh2/engine_swaps.c creates.

The SQL below mirrors engine_swaps_expand() (same ids, levels, collision rule and
indexes) so the sort phase can be tested against the same row layout the game
database has when the plugin runs. Keep it in step with fh2/engine_swaps.c.
"""
import random

CAR_DDL = ('CREATE TABLE Data_Car (Id INTEGER PRIMARY KEY, CurbWeight REAL, EnginePlacementID INT, '
           'BaseCost INT, DisplayName TEXT, MediaName TEXT)')
SWAP_DDL = ('CREATE TABLE List_UpgradeEngine (Id INTEGER PRIMARY KEY, Ordinal INT, Level INT, '
            'EngineID INT, IsStock INT, ManufacturerID INT, Price INT, MassDiff REAL, '
            'WeightDistDiff REAL, DragScale REAL, WindInstabilityScale REAL)')

SOURCES = (
    "CREATE TABLE FH2_EngineSwapSources AS SELECT E.EngineID,E.[EngineMass-kg], "
    "COALESCE((SELECT MIN(Price) FROM List_UpgradeEngine P WHERE P.EngineID=E.EngineID "
    "AND P.IsStock=0 AND P.Price>0), MAX(5000,MIN(75000,ROUND(COALESCE((SELECT MIN(D.BaseCost) "
    "FROM List_UpgradeEngine P JOIN Data_Car D ON D.Id=P.Ordinal WHERE P.EngineID=E.EngineID "
    "AND P.IsStock=1 AND D.BaseCost>0),25000)*0.2/1000)*1000))) AS Price "
    "FROM Data_Engine E WHERE E.EngineID BETWEEN 1 AND 32767 AND E.[EngineMass-kg]>0 "
    "AND COALESCE(E.MediaName,'')<>'' "
    "AND EXISTS(SELECT 1 FROM List_UpgradeEngineCamshaft P WHERE P.EngineID=E.EngineID AND "
    "P.IsStock=1) "
    "AND EXISTS(SELECT 1 FROM List_UpgradeEngineDisplacement P WHERE P.EngineID=E.EngineID AND "
    "P.IsStock=1)")
CREATE = (
    "CREATE TABLE FH2_EngineSwapCatalog AS SELECT "
    "1073741824 + S.Ordinal*32768 + E.EngineID AS Id, S.Ordinal AS Ordinal, "
    "E.EngineID+16 AS Level, E.EngineID, 0 AS IsStock, S.ManufacturerID, E.Price, "
    "E.[EngineMass-kg]-B.[EngineMass-kg] AS MassDiff, "
    "(E.[EngineMass-kg]-B.[EngineMass-kg])*(CASE WHEN C.EnginePlacementID=1 THEN 0.3 ELSE -0.3 END)"
    "/(C.CurbWeight*100.0) AS WeightDistDiff, 1.0 AS DragScale, 1.0 AS WindInstabilityScale "
    "FROM List_UpgradeEngine S JOIN Data_Car C ON C.Id=S.Ordinal "
    "JOIN Data_Engine B ON B.EngineID=S.EngineID CROSS JOIN FH2_EngineSwapSources E "
    "WHERE S.IsStock=1 AND S.Ordinal BETWEEN 1 AND 32767 "
    "AND C.CurbWeight>0 AND B.[EngineMass-kg]>0 "
    "AND NOT EXISTS(SELECT 1 FROM List_UpgradeEngine P WHERE P.Ordinal=S.Ordinal AND "
    "P.EngineID=E.EngineID)")
INSERT = (
    "INSERT INTO List_UpgradeEngine(Id,Ordinal,Level,EngineID,IsStock,ManufacturerID,Price,"
    "MassDiff,WeightDistDiff,DragScale,WindInstabilityScale) "
    "SELECT Id,Ordinal,Level,EngineID,IsStock,ManufacturerID,Price,MassDiff,WeightDistDiff,"
    "DragScale,WindInstabilityScale FROM FH2_EngineSwapCatalog ORDER BY Id")
FINISH = [
    "CREATE INDEX FH2_EngineOrdinal ON List_UpgradeEngine(Ordinal,IsStock,Level,EngineID)",
    "CREATE INDEX FH2_EngineOrdinalLevel ON List_UpgradeEngine(Ordinal,Level)",
    "CREATE INDEX FH2_EngineDonor ON List_UpgradeEngine(EngineID,IsStock)",
    "CREATE INDEX FH2_EngineStock ON List_UpgradeEngine(IsStock,EngineID)",
    "CREATE TABLE FH2_EngineSwapReady AS SELECT 1 AS Version,COUNT(*) AS AddedRows "
    "FROM FH2_EngineSwapCatalog",
    "DROP TABLE FH2_EngineSwapCatalog",
    "DROP TABLE FH2_EngineSwapSources",
]


PARTS = ('Camshaft', 'CSC', 'Displacement', 'DSC', 'Exhaust', 'Flywheel', 'FuelSystem', 'Ignition', 'Intake',
         'Intercooler', 'Manifold', 'OilCooling', 'PistonsCompression', 'RestrictorPlate', 'TurboQuad',
         'TurboSingle', 'TurboTwin', 'Valves')


def index_parts(con):
    """index_engine_parts() in fh2/engine_swaps.c: (EngineID, IsStock, Level) on every part table that exists."""
    for part in PARTS:
        table = 'List_UpgradeEngine' + part
        if con.execute('SELECT COUNT(*) FROM sqlite_master WHERE name = ?', (table,)).fetchone()[0]:
            con.execute('CREATE INDEX IF NOT EXISTS FH2_Engine_%s ON %s(EngineID,IsStock,Level)' % (part, table))


def add_cars(con, engine_ids, cars=60, swaps_per_car=2, seed=7):
    """Cars with one stock engine and a few authored swaps (small Levels)."""
    rng = random.Random(seed)
    con.execute(CAR_DDL)
    con.execute(SWAP_DDL)
    next_id = 1000
    for ordinal in range(1, cars + 1):
        con.execute('INSERT INTO Data_Car VALUES(?,?,?,?,?,?)',
                    (ordinal, rng.choice([1100, 1450, 1800]), rng.choice([1, 2]),
                     rng.choice([30000, 60000, 120000]), '_&%d' % (4000000000 + ordinal), 'CAR_%d' % ordinal))
        chosen = rng.sample(list(engine_ids), 1 + swaps_per_car)
        for level, engine in enumerate(chosen, start=1):
            con.execute('INSERT INTO List_UpgradeEngine VALUES(?,?,?,?,?,?,?,?,?,?,?)',
                        (next_id, ordinal, level, engine, 1 if level == 1 else 0, 1,
                         0 if level == 1 else 15000, 0.0, 0.0, 1.0, 1.0))
            next_id += 1


def expand(con):
    """Create the swap rows exactly as the mod does; returns how many were added."""
    index_parts(con)
    for sql in (SOURCES, CREATE):
        con.execute(sql)
    con.execute(INSERT)
    added = con.execute('SELECT COUNT(*) FROM FH2_EngineSwapCatalog').fetchone()[0]
    for sql in FINISH:
        con.execute(sql)
    return added
