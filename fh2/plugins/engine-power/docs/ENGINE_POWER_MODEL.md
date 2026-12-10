# Engine power model

EO Engine Power estimates the most power and torque each engine can make with
every upgrade fitted. The numbers are **estimates**: they are computed from the
game's tables, not read from the game. This page says how, what has been
compared with what, and what is missing. The model is `engine_power.sql`; the
comments at the top of that file are the exact definition.

## Result tables

Built in the in-memory game database when the plugin runs (and by
`tools/engine_power.py` offline). Other plugins may read them.

`FH2_EnginePowerOption(EngineID, OptId, Hp, HpRpm, Nm, NmRpm)` has one row per
engine and induction option. `OptId`: 0 no forced induction, 1 single turbo,
2 twin turbo, 3 quad turbo, 4 centrifugal supercharger (CSC), 5 displacement
supercharger (DSC). The game's quad-turbo table has no rows, so no engine has option 3.
`Hp` is horsepower (kW × 1.34102), `Nm` is N·m, and the rpm columns give where the peak
is on the 50 rpm grid (the lowest rpm on a tie).

`FH2_EnginePower(EngineID, Kw, Hp, HpRpm, HpOpt, Nm, NmRpm, NaHp, NaNm, Redline, RankHp)`
has one row per engine: the option with the most power (`HpOpt`, the lowest
`OptId` on a tie). `Nm` and `NmRpm` are the torque peak of that option, not the
highest torque of any option. `NaHp` and `NaNm` are the option 0 peaks. `Redline`
is the highest camshaft's redline. `RankHp` 1 is the most powerful engine; ties go
to the lower `EngineID`. Engines without a usable camshaft, torque curve or
redline have no row.

## The model

All units are N·m and kW. A torque curve has one value per 100 rpm.

1. **Parts.** For each of Displacement, Exhaust, FuelSystem, Ignition, Intake,
   OilCooling, PistonsCompression, Valves and Manifold take the row with the
   highest Level. `A = 1 + Σ(TorqueScale − 1)` over those rows: the gains add up,
   they are not multiplied. Where several rows share the top Level, the largest
   `TorqueScale` counts. The camshaft and each induction table use the row with
   the highest Level too, and the lowest `Id` among rows that share it.
2. **Curve.** At each rpm, `Tv = TorqueScale(curve) × v(rpm)`. `v` is the torque
   curve of the highest-Level camshaft, interpolated linearly between its 100 rpm
   entries. The last entry of a curve is an end marker and is not used; between the
   last valid entry and the redline the torque stays flat at that entry's value.
   Samples run every 50 rpm from 1000 rpm to that camshaft's redline. An engine with
   no usable curve value gets no result.
3. **Induction.** `torque = Tv × (A + C + S × rpm / redline)`. Every scale adds its own
   gain to `A`; nothing is multiplied with it.
   - No forced induction: `C = 0`, `S = 0`.
   - Single, twin and quad turbo: the boost is flat,
     `C = (MaxScale − 1) × IC + (RobScale − 1)` and `S = 0`.
     MinScale, PowerMinScale and PowerMaxScale are not used.
   - Centrifugal (CSC) and displacement (DSC) superchargers: the boost climbs with rpm,
     `C = IC × ZeroRPMScale + RobScale − 2` and `S = IC × (RedlineRPMScale − ZeroRPMScale)`,
     that is `IC × (ZeroRPMScale + (RedlineRPMScale − ZeroRPMScale) × rpm / redline) − 1`
     plus the `RobScale − 1`.
   - `IC` is `MaxScaleScale` of the highest-Level intercooler (the largest where several
     share the Level; 1 without one). A missing `RobScale` counts as 1. A turbo row without
     a `MaxScale`, or a supercharger row without `ZeroRPMScale` or `RedlineRPMScale`, gives
     no option.
4. **Result.** `power = torque × rpm × 2π/60000`. The peaks over the samples are the
   result for that option. The best option is the one with the most power.

Not modelled: restrictor plates, the torque fall-off above 9000 rpm, the way the boost
of a small turbo engine builds up with rpm (the model has the full boost from the
first sample, so such an engine's torque peak can come out too high; see Known gaps)
and hybrid assist (the Porsche 918, for one, is shown as its engine alone). No
drivetrain loss is applied, and the car's weight plays no part.

## What has been compared with what

**Tests.** The SQL is tested against an independent Python implementation
(`tests/reference_model.py`) on invented engines that cover the odd cases (short
curves, redlines off the 50 rpm grid, tied Levels, missing parts), against
engines worked out by hand, and, when `FH2_ENGINE_EXPORT` is set, on a real
export. That shows the SQL does what this page says. It does not show the model
matches the game.

**The game's stock figures.** `Data_Car.SimPeakPower` (tenths of a kW) and
`SimPeakTorque` (hundreds of N·m) hold the peak power and torque of each stock car.
`python tools/check_sim_peaks.py gamedbRC.slt` runs the same SQL on the stock parts
only (each car's stock turbo or supercharger included) and compares. On the real
`gamedbRC.slt`, for the 353 cars that have a stock engine and SimPeak figures:

| Stock aspiration | Cars | Torque within 0.1 % | Power within 0.1 % | Torque within 1 % | Power within 1 % |
|---|---:|---:|---:|---:|---:|
| Natural | 211 | 211 | 210 | 211 | 211 |
| Single turbo | 70 | 63 | 69 | 65 | 69 |
| Twin turbo | 51 | 50 | 49 | 51 | 51 |
| Displacement supercharger | 20 | 20 | 20 | 20 | 20 |
| Centrifugal supercharger | 1 | 1 | 1 | 1 | 1 |

This supports the units, the torque curves and their scales, the camshaft choice, the
flat turbo boost and the supercharger's climb with rpm, all for stock parts. It says
**nothing** about how the part gains combine or about the intercooler: every stock part
has a `TorqueScale` of 1.0 and every stock intercooler a `MaxScaleScale` of 1.0.
The 11 cars that are off by 0.1 % or more:

- five turbo cars have a torque peak above the game's, with the power right:
  `FOR_Transit_11` by 26.8 %, `AUD_S1_15` 13.1 %, `ALF_4C_14` 8.5 %, `FOR_FocusRS_09` 2.0 %
  and `VW_GolfR_10` 1.4 %. In the game the boost of a small turbo builds up with rpm, so
  its torque peak sits lower; the model has no build-up;
- three cars (`LOT_Carlton_89`, `OLD_442_69`, `KOE_Agera_11`) have their power peak between two
  50 rpm samples and come out 0.6 to 0.74 % low;
- three turbo cars are off by 0.15 to 0.5 % on torque or power.

**The game's graph limits.** The only reference that involves upgraded parts is
`Data_Engine.EngineGraphingMaxPower` and `EngineGraphingMaxTorque`, the limits of the game's
engine graph. On all 355 engines (the JSON export and the real `gamedbRC.slt` give the same
figures, and `python tools/check_graph_limits.py gamedbRC.slt` repeats them; the tolerance is
0.3 %), with the model's fully upgraded setup for each induction option:

| Option | Engines | Torque agrees | Power agrees | Both |
|---|---:|---:|---:|---:|
| No forced induction | 355 | 65 | 6 | 4 |
| Single turbo | 156 | 7 | 9 | 7 |
| Twin turbo | 174 | 6 | 5 | 3 |
| Centrifugal supercharger | 83 | 0 | 2 | 0 |
| Displacement supercharger | 133 | 6 | 3 | 2 |

(An engine can agree under more than one option; 93 of the 355 agree on at least one limit
under at least one option, 16 on both. No engine has a quad-turbo option.) A second view,
`--stock-induction`, uses each engine's own stock turbo or supercharger and stock intercooler with
every other part fully upgraded, and looks at each engine under its stock aspiration only. The
torque limit agrees for 65 of 212 no-boost engines, 22 of 71 single-turbo, 14 of 51 twin-turbo and
8 of 20 DSC engines (0 of the 1 CSC), and the power limit for 5, 1, 1 and 1 of them.

What this supports:

- The way the parts combine. The additive form agrees with the game's torque limit on 65
  no-boost engines; multiplying the same scales agrees on 2. With a stock turbo or
  supercharger on top of the fully upgraded parts, the additive form agrees on the 22, 14 and
  8 engines above. The earlier form of this model, which multiplied the part gains with the
  boost, agreed on none of the 71 single-turbo engines, one of the 51 twin-turbo and one of the
  20 DSC engines (a throwaway check that is not part of the package).
- The torque curve, its scale and the camshaft choice, at the torque peak, for the
  65 engines whose limit agrees with the no-forced-induction option.
- The boost formulas, weakly: 12 boosted setups (7 single turbo, 3 twin turbo, 2 DSC) agree
  on both limits at once, within 0.3 %. One of them is the W12 Bentley (engine 2169, twin turbo):
  the model gives 1,074 hp and 1,241 N·m against limits of 1,071 hp and 1,240 N·m.
- The intercooler term, very weakly. Ten turbo engines agree on both limits with
  `(MaxScale − 1) × IC`; with the alternative `MaxScale × IC − 1` only one does
  (`MAZ_Mazdaspeed3_10`, whose limits, 550 hp and 670 N·m, are round numbers) and it is not
  among the ten. Two DSC engines agree on both limits with the supercharger form above.

What it does not support:

- The power peak for most engines. Among the 65 no-boost engines whose torque limit agrees, the
  power limit is below the model's no-forced-induction power for 63, by a median of
  42 %. The power limit follows no rule I tried: from stock parts or from all parts,
  at the stock or the highest redline, each reproduces it for only 3 to 6 engines.
  The limits may be hand-set or computed some other way; the data does not say.
- Everything for the engines whose limits agree under no option, which is most of them
  (262 of the 355). For 134 engines the model's best power is within 5 % of the graph's power
  limit, for 116 it is more than 20 % above it and for 19 more than 20 % below. For 104 of
  the 116 the power limit is within 1 % of the stock power of a car that has the engine, so
  it looks like the stock power and not the fully upgraded one. `POR_911GT3RS_12` is one: a
  limit of 500 hp, its stock power, against 1,099 hp for the twin-turbo option, while its
  torque limit equals the no-boost torque. Nothing here says whether the model or the limit
  is right.
- The highest power: no engine is above 1,500 hp in the model (the top is
  `TOY_SupraFast7_98` at 1,464 hp), and nothing compares those figures with the game.

**In the game.** Nothing has been compared with the numbers the game shows, so
the model has not been confirmed there. `docs/README.txt` lists a few cars to
compare, chosen to show where the model could be wrong.

## Known gaps

- There is no quad-turbo option. The game defines `List_UpgradeEngineTurboQuad` but it has no
  rows, and no engine has quad turbo as its stock aspiration. The W16 of the Bugatti Veyron
  (engine 788, named "8.0L W16 - Quad Turbo") is stored as a twin turbo with a single row, so it
  gets the no-forced-induction and twin-turbo options. The model gives it 1,353 hp and 1,613 N·m,
  about 6 to 7 % under the game's graph limits of 1,450 hp and 1,721 N·m. A twin-turbo `MaxScale`
  of about 1.86 instead of its row's 1.748 would match both limits, but the data does not say
  where such a boost would come from.
- The boost of a small turbo engine builds up with rpm in the game, and the model's does not
  (see the five cars above). Torque figures of small turbo engines can be too high, by up to
  about 27 % on the stock Ford Transit; their power figures are not affected on stock parts.
- The intercooler term rests on very few engines (see above). It changes a turbo engine's
  power by up to 4.6 % and a supercharged engine's by up to 9 % (the largest `MaxScaleScale`
  is 1.09; on a supercharger it scales the whole boost, not only its gain).
- The 50 rpm grid can miss a power peak that falls between two samples. For the
  no-forced-induction option the largest shortfall on any of the 355 engines,
  against samples every 1 rpm, is 0.013 %; the stock check, which uses the stock camshafts,
  has three cars 0.6 to 0.74 % low for this reason.
- The best option is judged on power alone.

## Engine swap order

With `AllEngineSwaps=1` Extra Options gives every car one swap row per engine, with
`Id = 1073741824 + Ordinal × 32768 + EngineID` and a `Level` of `EngineID + 16`. The
plugin's second phase ranks the engines by `Hp` (strongest first, ties and engines
without a result by `EngineID`) and gives the *r*-th strongest engine the *r*-th
smallest of the Levels already in use. So the Levels are only handed around: the set
of Levels, its range and its uniqueness are unchanged, and the check that no swap row
shares an (`Ordinal`, `Level`) pair with another row of its car still holds (the
phase checks it and undoes itself if it does not). `StrongestFirst=0` reverses the
order.

On the real database, Extra Options' expansion adds 124,494 swap rows on 353 cars. They share
355 Levels, one per engine, so the sort hands 355 Levels around. After it every car's swap
list is in power order, and a second run changes nothing.

Not known, because nothing has been run in the game:

- whether the native engine selector lists upgrades by `Level`, which is what this
  relies on;
- whether a saved car stores its swap by `Id` (the engine would stay the same when
  the order changes) or by `Level` (it would change).

## When the plugin runs

Extra Options hands the database to plugins after it has built its merged copy, so
only when that happens: with `AllEngineSwaps=1`, with transmission swaps, or with a mod
that ships a database. Otherwise the plugin is never called. The call comes after the swap
rows have been expanded and cached, so what the plugin writes is not cached and is done
again at every launch. The plugin's mod folder has to be active in the load order.

If a plugin's initializer has not finished within 5 seconds, Extra Options defers the
call to the next local-car update, and it then runs on that thread. The plugin works inside
a SAVEPOINT, but nothing in the Extra Options source says that no other thread is using the
same connection at that moment. This was read in `shared/plugins.c`; it has not been run.

## SQLite 3.6.19

The game ships SQLite 3.6.19 (2009). The SQL has not been run on that version. It avoids
what that version lacks: no `WITH`, window functions, `printf`, `instr`, `iif`, multi-row
`VALUES`, `UPDATE ... FROM` or automatic indexes (the SQL creates the keys and indexes its
joins need). `tests/lint_sql.py` rejects newer syntax by pattern, and any function outside
a short list of old ones (the functions come from SQLite's authorizer hook). It is not a
3.6.19 parser. Query plans differ too: the Extra Options loader's own source warns that
the game's SQLite can drop rows when it reorders an ordinary join, and the model has
joins of three and four tables that would lose samples silently if that happened. Run
the plugin on SQLite 3.6.19 and compare the row counts of the `FH2_EP_*` tables before
trusting it. The tests ran on SQLite 3.53.1.

Both phases have run on a real `gamedbRC.slt` (SQLite 3.53.1), so the table and column names
the SQL uses exist there. That database has 288 tables, no indexes and no UNIQUE
constraints; the Extra Options swap code adds the indexes the sort relies on.

Cost, on SQLite 3.53.1 and the real database after Extra Options' expansion (124,494 swap
rows): the model phase takes 0.3 s and the sort phase 0.4 s. Neither has been timed
in the game or on SQLite 3.6.19.

## Reproducing

```text
python -I -W error::ResourceWarning -m unittest discover -s tests
python tools/check_sim_peaks.py /path/to/gamedbRC.slt
python tools/check_graph_limits.py /path/to/gamedbRC.slt
python tools/check_graph_limits.py /path/to/gamedbRC.slt --stock-induction
python tools/engine_power.py /path/to/gamedbRC.slt --search w12
```

Run the first from the plugin folder. `FH2_ENGINE_EXPORT=/path/to/fh2_engine_upgrade_details.json`
adds the checks on a real export, and `FH2_GAMEDB=/path/to/gamedbRC.slt` runs both phases
on a real database after the swap rows are added. The database file is only ever opened read-only.
