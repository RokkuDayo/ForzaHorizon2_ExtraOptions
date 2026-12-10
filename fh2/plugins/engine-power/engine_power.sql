-- ============================================================================
-- EO Engine Power: fully upgraded power model for every engine in the FH2 DB.
--
-- This file is the single source of truth. It is read by
--   * sql_expand.py   (expands the directives below into plain statements),
--   * build.py        (embeds the statements in the plugin DLL),
--   * tools/engine_power.py and the tests (run the same statements offline).
--
-- The game ships SQLite 3.6.19 (2009). Everything here is limited to what that
-- version parses: no WITH/CTE, no window functions, no printf(), no multi-row
-- VALUES, no UPDATE ... FROM, no automatic indexes. tests/lint_sql.py checks it.
--
-- File format
--   Statements end with ';' at the end of a line. No ';' inside string literals.
--   Directives are comments that start with '-- @':
--     @phase <name>           model | sort; applies to the statements below it
--     @step <text>            label shown in the log if a statement fails
--     @requires <Table>       next statement runs only if the table exists
--     @expect 0 | >0          next statement is a SELECT returning one integer;
--                             any other value aborts the phase (changes undone)
--     @when reverse           next statement runs only for StrongestFirst=0
--     @for v[,w] in A B C     repeat the lines up to '-- @end' for each item;
--     @for i in 0..244        items may be 'a,b' tuples; {v} {w} are replaced
--
-- Model (all units: N*m, kW; hp = kW * 1.34102; curve index i = i * 100 rpm)
--   A      = 1 + sum(TorqueScale - 1) of the highest Level row of
--            Displacement, Exhaust, FuelSystem, Ignition, Intake, OilCooling,
--            PistonsCompression, Valves and Manifold (gains add, not multiply)
--   torque = TorqueScale(curve) * v(rpm) * F(rpm)      v() = highest camshaft curve
--   F      = A + C + S * rpm / redline                  every scale adds its own gain
--     no forced induction:  C = 0, S = 0
--     single/twin/quad turbo (highest Level row): flat boost
--                           C = (MaxScale - 1) * IC + (RobScale - 1), S = 0
--                           MinScale, PowerMinScale and PowerMaxScale are not used
--     CSC/DSC (highest Level row): the boost climbs with rpm
--                           C = IC * ZeroRPMScale + RobScale - 2
--                           S = IC * (RedlineRPMScale - ZeroRPMScale)
--     IC = MaxScaleScale of the highest Level Intercooler (1 without one)
--   power  = torque * rpm * 2pi/60000; samples every 50 rpm from 1000 rpm to the
--   highest camshaft's redline.
--   "Fully upgraded" is the best of: no forced induction (as shipped for the
--   engine), single/twin/quad turbo, CSC, DSC, each at its highest Level.
--   Not modelled: RestrictorPlate, TorqueDropOff*, the low-rpm boost build-up of
--   small turbo engines (so their torque peak can be too high; the power peak is not).
--   Checked against the game's own stock figures: see docs/ENGINE_POWER_MODEL.md.
-- ============================================================================

-- @phase model

-- @step indexes
-- (same names and columns as fh2/engine_swaps.c; no-ops when it made them)
-- @for t in Camshaft Displacement Exhaust FuelSystem Ignition Intake Intercooler Manifold OilCooling PistonsCompression Valves TurboSingle TurboTwin TurboQuad CSC DSC
-- @requires List_UpgradeEngine{t}
CREATE INDEX IF NOT EXISTS FH2_Engine_{t} ON List_UpgradeEngine{t}(EngineID,IsStock,Level);
-- @end

-- @step engine constants
CREATE TABLE FH2_EP_Eng(EngineID INTEGER PRIMARY KEY, Redline REAL, CurveID INTEGER, NumVals INTEGER, TS REAL, A REAL, IC REAL);
INSERT OR IGNORE INTO FH2_EP_Eng(EngineID, Redline, CurveID, A, IC) SELECT C.EngineID, C.RedlineRPM, C.TorqueCurveFullThrottleID, 1.0, 1.0 FROM List_UpgradeEngineCamshaft C WHERE C.Level = (SELECT MAX(Q.Level) FROM List_UpgradeEngineCamshaft Q WHERE Q.EngineID = C.EngineID) ORDER BY C.Id;
UPDATE FH2_EP_Eng SET NumVals = (SELECT T.NumTorqueValues FROM List_TorqueCurve T WHERE T.TorqueCurveID = FH2_EP_Eng.CurveID), TS = (SELECT T.TorqueScale FROM List_TorqueCurve T WHERE T.TorqueCurveID = FH2_EP_Eng.CurveID);
DELETE FROM FH2_EP_Eng WHERE NumVals IS NULL OR NumVals < 3 OR TS IS NULL OR TS <= 0.0 OR Redline IS NULL OR Redline < 1000.0;
-- @expect >0
SELECT COUNT(*) FROM FH2_EP_Eng;

-- @step part gains
CREATE TABLE FH2_EP_Gain(EngineID INTEGER, Gain REAL);
-- @for t in Displacement Exhaust FuelSystem Ignition Intake OilCooling PistonsCompression Valves Manifold
-- @requires List_UpgradeEngine{t}
INSERT INTO FH2_EP_Gain SELECT P.EngineID, MAX(P.TorqueScale) - 1.0 FROM List_UpgradeEngine{t} P WHERE P.Level = (SELECT MAX(Q.Level) FROM List_UpgradeEngine{t} Q WHERE Q.EngineID = P.EngineID) GROUP BY P.EngineID;
-- @end
CREATE INDEX FH2_EP_GainIdx ON FH2_EP_Gain(EngineID);
UPDATE FH2_EP_Eng SET A = 1.0 + COALESCE((SELECT SUM(G.Gain) FROM FH2_EP_Gain G WHERE G.EngineID = FH2_EP_Eng.EngineID), 0.0);
-- @requires List_UpgradeEngineIntercooler
UPDATE FH2_EP_Eng SET IC = COALESCE((SELECT MAX(P.MaxScaleScale) FROM List_UpgradeEngineIntercooler P WHERE P.EngineID = FH2_EP_Eng.EngineID AND P.Level = (SELECT MAX(Q.Level) FROM List_UpgradeEngineIntercooler Q WHERE Q.EngineID = FH2_EP_Eng.EngineID)), 1.0);

-- @step induction options
-- OptId 0 = none, 1/2/3 = single/twin/quad turbo, 4 = CSC, 5 = DSC.
-- The gain of an option is C + S * rpm / redline (see the model above); it is
-- added to A, not multiplied with it.
CREATE TABLE FH2_EP_Opt(EngineID INTEGER, OptId INTEGER, C REAL, S REAL, PRIMARY KEY(EngineID, OptId));
INSERT INTO FH2_EP_Opt SELECT EngineID, 0, 0.0, 0.0 FROM FH2_EP_Eng;
-- @for t,id in Single,1 Twin,2 Quad,3
-- @requires List_UpgradeEngineTurbo{t}
INSERT OR IGNORE INTO FH2_EP_Opt SELECT P.EngineID, {id}, (P.MaxScale - 1.0) * E.IC + (COALESCE(P.RobScale, 1.0) - 1.0), 0.0 FROM List_UpgradeEngineTurbo{t} P JOIN FH2_EP_Eng E ON E.EngineID = P.EngineID WHERE P.Level = (SELECT MAX(Q.Level) FROM List_UpgradeEngineTurbo{t} Q WHERE Q.EngineID = P.EngineID) AND P.MaxScale IS NOT NULL ORDER BY P.Id;
-- @end
-- @for t,id in CSC,4 DSC,5
-- @requires List_UpgradeEngine{t}
INSERT OR IGNORE INTO FH2_EP_Opt SELECT P.EngineID, {id}, E.IC * P.ZeroRPMScale + COALESCE(P.RobScale, 1.0) - 2.0, E.IC * (P.RedlineRPMScale - P.ZeroRPMScale) FROM List_UpgradeEngine{t} P JOIN FH2_EP_Eng E ON E.EngineID = P.EngineID WHERE P.Level = (SELECT MAX(Q.Level) FROM List_UpgradeEngine{t} Q WHERE Q.EngineID = P.EngineID) AND P.ZeroRPMScale IS NOT NULL AND P.RedlineRPMScale IS NOT NULL ORDER BY P.Id;
-- @end

-- @step rpm grid
CREATE TABLE FH2_EP_Digit(N INTEGER PRIMARY KEY);
INSERT INTO FH2_EP_Digit SELECT 0 UNION ALL SELECT 1 UNION ALL SELECT 2 UNION ALL SELECT 3 UNION ALL SELECT 4 UNION ALL SELECT 5 UNION ALL SELECT 6 UNION ALL SELECT 7 UNION ALL SELECT 8 UNION ALL SELECT 9;
CREATE TABLE FH2_EP_Rpm(Rpm INTEGER PRIMARY KEY);
INSERT INTO FH2_EP_Rpm SELECT 1000 + 50 * (X.N * 100 + Y.N * 10 + Z.N) FROM FH2_EP_Digit X, FH2_EP_Digit Y, FH2_EP_Digit Z WHERE 1000 + 50 * (X.N * 100 + Y.N * 10 + Z.N) <= (SELECT MAX(Redline) FROM FH2_EP_Eng);

-- @step torque curves
-- List_TorqueCurve keeps one column per 100 rpm (v0..v245). Valid samples are
-- v0..v(NumTorqueValues-2); the last entry is a negative end marker.
CREATE TABLE FH2_EP_Curve(CurveID INTEGER, Idx INTEGER, Val REAL, PRIMARY KEY(CurveID, Idx));
-- @for i in 0..244
INSERT OR IGNORE INTO FH2_EP_Curve SELECT T.TorqueCurveID, {i}, T.v{i} FROM FH2_EP_Eng E JOIN List_TorqueCurve T ON T.TorqueCurveID = E.CurveID WHERE {i} <= T.NumTorqueValues - 2;
-- @end

-- @step curve samples
-- Tv is the curve alone: TorqueScale * v(rpm), before any part or induction gain.
CREATE TABLE FH2_EP_Sample(EngineID INTEGER, Rpm INTEGER, Tv REAL, PRIMARY KEY(EngineID, Rpm));
INSERT INTO FH2_EP_Sample(EngineID, Rpm, Tv) SELECT E.EngineID, R.Rpm, E.TS * (V0.Val + (V1.Val - V0.Val) * ((R.Rpm % 100) / 100.0)) FROM FH2_EP_Eng E JOIN FH2_EP_Rpm R ON R.Rpm <= E.Redline JOIN FH2_EP_Curve V0 ON V0.CurveID = E.CurveID AND V0.Idx = MIN(R.Rpm / 100, E.NumVals - 2) JOIN FH2_EP_Curve V1 ON V1.CurveID = E.CurveID AND V1.Idx = MIN(R.Rpm / 100 + 1, E.NumVals - 2);

-- @step torque and power per option
CREATE TABLE FH2_EP_Perf(EngineID INTEGER, OptId INTEGER, Rpm INTEGER, Tq REAL, Pw REAL, PRIMARY KEY(EngineID, OptId, Rpm));
INSERT INTO FH2_EP_Perf(EngineID, OptId, Rpm, Tq) SELECT S.EngineID, O.OptId, S.Rpm, S.Tv * (E.A + O.C + O.S * (S.Rpm * 1.0 / E.Redline)) FROM FH2_EP_Sample S JOIN FH2_EP_Opt O ON O.EngineID = S.EngineID JOIN FH2_EP_Eng E ON E.EngineID = S.EngineID;
UPDATE FH2_EP_Perf SET Pw = Tq * Rpm * 0.00010471975511965977;

-- @step peaks
CREATE TABLE FH2_EP_Peak(EngineID INTEGER, OptId INTEGER, Kw REAL, Nm REAL, KwRpm INTEGER, NmRpm INTEGER, PRIMARY KEY(EngineID, OptId));
INSERT INTO FH2_EP_Peak(EngineID, OptId, Kw, Nm) SELECT EngineID, OptId, MAX(Pw), MAX(Tq) FROM FH2_EP_Perf GROUP BY EngineID, OptId;
UPDATE FH2_EP_Peak SET KwRpm = (SELECT MIN(F.Rpm) FROM FH2_EP_Perf F WHERE F.EngineID = FH2_EP_Peak.EngineID AND F.OptId = FH2_EP_Peak.OptId AND F.Pw = FH2_EP_Peak.Kw), NmRpm = (SELECT MIN(F.Rpm) FROM FH2_EP_Perf F WHERE F.EngineID = FH2_EP_Peak.EngineID AND F.OptId = FH2_EP_Peak.OptId AND F.Tq = FH2_EP_Peak.Nm);

-- @step result tables
-- Public result tables (other plugins may read them):
--   FH2_EnginePowerOption  one row per engine and induction option
--   FH2_EnginePower        one row per engine: the best option, plus its rank
CREATE TABLE FH2_EnginePowerOption(EngineID INTEGER, OptId INTEGER, Hp REAL, HpRpm INTEGER, Nm REAL, NmRpm INTEGER, PRIMARY KEY(EngineID, OptId));
-- an engine whose samples are all NULL has no result: it gets no row in either table
INSERT INTO FH2_EnginePowerOption SELECT EngineID, OptId, Kw * 1.34102, KwRpm, Nm, NmRpm FROM FH2_EP_Peak WHERE Kw IS NOT NULL;
CREATE TABLE FH2_EnginePower(EngineID INTEGER PRIMARY KEY, Kw REAL, Hp REAL, HpRpm INTEGER, HpOpt INTEGER, Nm REAL, NmRpm INTEGER, NaHp REAL, NaNm REAL, Redline INTEGER, RankHp INTEGER);
INSERT INTO FH2_EnginePower(EngineID, Kw) SELECT EngineID, MAX(Kw) FROM FH2_EP_Peak WHERE Kw IS NOT NULL GROUP BY EngineID;
UPDATE FH2_EnginePower SET Hp = Kw * 1.34102, HpOpt = (SELECT MIN(X.OptId) FROM FH2_EP_Peak X WHERE X.EngineID = FH2_EnginePower.EngineID AND X.Kw = FH2_EnginePower.Kw);
UPDATE FH2_EnginePower SET HpRpm = (SELECT X.KwRpm FROM FH2_EP_Peak X WHERE X.EngineID = FH2_EnginePower.EngineID AND X.OptId = FH2_EnginePower.HpOpt), Nm = (SELECT X.Nm FROM FH2_EP_Peak X WHERE X.EngineID = FH2_EnginePower.EngineID AND X.OptId = FH2_EnginePower.HpOpt), NmRpm = (SELECT X.NmRpm FROM FH2_EP_Peak X WHERE X.EngineID = FH2_EnginePower.EngineID AND X.OptId = FH2_EnginePower.HpOpt), NaHp = (SELECT X.Kw * 1.34102 FROM FH2_EP_Peak X WHERE X.EngineID = FH2_EnginePower.EngineID AND X.OptId = 0), NaNm = (SELECT X.Nm FROM FH2_EP_Peak X WHERE X.EngineID = FH2_EnginePower.EngineID AND X.OptId = 0), Redline = (SELECT E.Redline FROM FH2_EP_Eng E WHERE E.EngineID = FH2_EnginePower.EngineID);
UPDATE FH2_EnginePower SET RankHp = 1 + (SELECT COUNT(*) FROM FH2_EnginePower X WHERE X.Hp > FH2_EnginePower.Hp OR (X.Hp = FH2_EnginePower.Hp AND X.EngineID < FH2_EnginePower.EngineID));
-- @expect >0
SELECT COUNT(*) FROM FH2_EnginePower;

-- @step cleanup
DROP TABLE FH2_EP_Perf;
DROP TABLE FH2_EP_Sample;
DROP TABLE FH2_EP_Curve;
DROP TABLE FH2_EP_Rpm;
DROP TABLE FH2_EP_Digit;
DROP TABLE FH2_EP_Opt;
DROP TABLE FH2_EP_Gain;
DROP TABLE FH2_EP_Peak;
DROP TABLE FH2_EP_Eng;

-- ============================================================================
-- Engine-swap order. Runs after fh2/engine_swaps.c has added its swap rows
-- (List_UpgradeEngine Id = 1073741824 + Ordinal*32768 + EngineID, one Level per
-- engine). The Levels already in use are only handed around between engines,
-- so the set of Level values, their range and their uniqueness stay as they
-- were; only which engine owns which Level changes.
-- ============================================================================

-- @phase sort

-- @step sort domain
CREATE INDEX IF NOT EXISTS FH2_EngineOrdinalLevel ON List_UpgradeEngine(Ordinal,Level);
CREATE TABLE FH2_EP_Dom(EngineID INTEGER PRIMARY KEY, OldLevel INTEGER, Pos INTEGER, SortKey REAL, Rnk INTEGER, NewLevel INTEGER);
INSERT INTO FH2_EP_Dom(EngineID, OldLevel) SELECT EngineID, MIN(Level) FROM List_UpgradeEngine WHERE Id = 1073741824 + Ordinal * 32768 + EngineID GROUP BY EngineID;
-- @expect >0
SELECT COUNT(*) FROM FH2_EP_Dom;
-- every swap row of an engine must carry the same Level, one Level per engine
-- @expect 0
SELECT COUNT(*) FROM List_UpgradeEngine L JOIN FH2_EP_Dom D ON D.EngineID = L.EngineID WHERE L.Id = 1073741824 + L.Ordinal * 32768 + L.EngineID AND L.Level <> D.OldLevel;
-- @expect 0
SELECT COUNT(*) FROM FH2_EP_Dom A JOIN FH2_EP_Dom B ON B.OldLevel = A.OldLevel AND B.EngineID <> A.EngineID;

-- @step sort ranks
UPDATE FH2_EP_Dom SET Pos = 1 + (SELECT COUNT(*) FROM FH2_EP_Dom X WHERE X.OldLevel < FH2_EP_Dom.OldLevel);
UPDATE FH2_EP_Dom SET SortKey = COALESCE((SELECT P.Hp FROM FH2_EnginePower P WHERE P.EngineID = FH2_EP_Dom.EngineID), -1.0);
UPDATE FH2_EP_Dom SET Rnk = 1 + (SELECT COUNT(*) FROM FH2_EP_Dom X WHERE X.SortKey > FH2_EP_Dom.SortKey OR (X.SortKey = FH2_EP_Dom.SortKey AND X.EngineID < FH2_EP_Dom.EngineID));
-- @when reverse
UPDATE FH2_EP_Dom SET Rnk = (SELECT COUNT(*) FROM FH2_EP_Dom) + 1 - Rnk;
CREATE INDEX FH2_EP_DomPos ON FH2_EP_Dom(Pos);
UPDATE FH2_EP_Dom SET NewLevel = (SELECT X.OldLevel FROM FH2_EP_Dom X WHERE X.Pos = FH2_EP_Dom.Rnk);
-- @expect 0
SELECT COUNT(*) FROM FH2_EP_Dom WHERE NewLevel IS NULL;

-- @step apply order
UPDATE List_UpgradeEngine SET Level = (SELECT D.NewLevel FROM FH2_EP_Dom D WHERE D.EngineID = List_UpgradeEngine.EngineID) WHERE Id = 1073741824 + Ordinal * 32768 + EngineID AND EngineID IN (SELECT EngineID FROM FH2_EP_Dom);
-- no swap row may now share (Ordinal, Level) with any other row
-- @expect 0
SELECT COUNT(*) FROM List_UpgradeEngine N JOIN List_UpgradeEngine P ON P.Ordinal = N.Ordinal AND P.Level = N.Level AND P.Id <> N.Id WHERE N.Id = 1073741824 + N.Ordinal * 32768 + N.EngineID;

-- @step cleanup
DROP TABLE FH2_EP_Dom;
