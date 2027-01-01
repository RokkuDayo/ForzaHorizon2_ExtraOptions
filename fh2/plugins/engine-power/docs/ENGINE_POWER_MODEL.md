ENGINE POWER MODEL

EO Engine Power estimates the highest power and torque of each engine with every upgrade. The numbers are estimates. The plugin computes them from the tables of the game. It does not read them from the game.

This page shows the method, the checks and the gaps. `model.py` holds the formulas. `src/power.zig` says which rows the plugin reads.

RESULT TABLES

The plugin makes two tables in the game database in memory. The tool `tools/engine_power.py` makes them too. Other plugins can read them.

1. `FH2_EnginePowerOption(EngineID, OptId, Hp, HpRpm, Nm, NmRpm)` has one row for each engine and induction option.
2. `FH2_EnginePower(EngineID, Kw, Hp, HpRpm, HpOpt, Nm, NmRpm, NaHp, NaNm, Redline, RankHp)` has one row for each engine.

The `OptId` values are: 0 no forced induction, 1 single turbo, 2 twin turbo, 3 quad turbo, 4 centrifugal supercharger (CSC), 5 displacement supercharger (DSC).

The quad turbo table of the game has no rows, so no engine has option 3. `Hp` is horsepower (kW times 1.34102). `Nm` is newton meters. The rpm columns give the peak on a grid of 50 rpm. A tie goes to the lowest rpm.

`FH2_EnginePower` takes the option with the most power (`HpOpt`). A tie goes to the lowest `OptId`. `Nm` and `NmRpm` are the torque peak of that option.

`NaHp` and `NaNm` are the peaks of option 0. `Redline` is the redline of the highest camshaft. `RankHp` 1 is the most powerful engine, and a tie goes to the lower `EngineID`. An engine without a usable camshaft, torque curve or redline has no row.

THE MODEL

All units are N*m and kW. A torque curve has one value for each 100 rpm.

1. PARTS. For Displacement, Exhaust, FuelSystem, Ignition, Intake, OilCooling, PistonsCompression, Valves and Manifold, take the row with the highest Level. `A` is 1 plus the sum of `TorqueScale - 1` of those rows. The gains add and do not multiply.

   If several rows share the highest Level, the largest `TorqueScale` counts. The camshaft and each induction table use the highest Level too. There, the lowest `Id` counts.
2. CURVE. At each rpm, `Tv` is the `TorqueScale` of the curve times `v(rpm)`. `v` is the torque curve of the highest camshaft, with linear interpolation between its entries. The last entry of a curve is an end marker, and the model does not use it. Above the last valid entry, the torque stays flat up to the redline.

   The model takes a sample each 50 rpm from 1000 rpm to the redline. An engine with no usable curve value has no result.
3. INDUCTION. `torque = Tv * (A + C + S * rpm / redline)`. Each scale adds its own gain to `A`.
   1. No forced induction: `C = 0` and `S = 0`.
   2. Single, twin and quad turbo: the boost is flat. `C = (MaxScale - 1) * IC + (RobScale - 1)` and `S = 0`. The model does not use `MinScale`, `PowerMinScale` or `PowerMaxScale`.
   3. CSC and DSC: the boost increases with rpm. `C = IC * ZeroRPMScale + RobScale - 2` and `S = IC * (RedlineRPMScale - ZeroRPMScale)`.
   4. `IC` is `MaxScaleScale` of the highest intercooler, and the largest value counts if rows share that Level. `IC` is 1 without an intercooler. A missing `RobScale` counts as 1. A turbo row without `MaxScale` gives no option. A supercharger row without `ZeroRPMScale` or `RedlineRPMScale` gives no option.
4. RESULT. `power = torque * rpm * 2 * pi / 60000`. The highest samples give the result of the option. The best option is the one with the most power.

The model does not include restrictor plates, the loss of torque above 9000 rpm or hybrid assist. For example, it shows the Porsche 918 as its engine only. It gives a turbo its full boost from the first sample. So the torque peak of a small turbo engine can be too high (see KNOWN GAPS). The model does not use drivetrain loss or car weight.

WHAT THE TESTS SHOW

The tests compare the plugin with a second model in Python (`tests/reference_model.py`). They use invented engines with unusual cases, such as short curves, tied Levels and missing parts. They also compare with engines that have hand calculations. With `FH2_ENGINE_EXPORT` set, they compare on a real export. This shows that the plugin does what this page says. It does not show that the model agrees with the game.

THE STOCK FIGURES OF THE GAME

`Data_Car.SimPeakPower` (tenths of a kW) and `SimPeakTorque` (hundreds of N*m) hold the peaks of each stock car. `tools/check_sim_peaks.py` runs the plugin code on the stock parts only. The stock turbo or supercharger of each car counts. The figures below come from the real `gamedbRC.slt`, for 353 cars. The earlier SQL version computed them. Version 0.0.1 gives the same values as that version on random test databases, but this check did not run again.

Each line gives the cars, then torque within 0.1 %, power within 0.1 %, torque within 1 % and power within 1 %.

1. Natural: 211 cars, 211, 210, 211, 211.
2. Single turbo: 70 cars, 63, 69, 65, 69.
3. Twin turbo: 51 cars, 50, 49, 51, 51.
4. Displacement supercharger: 20 cars, 20, 20, 20, 20.
5. Centrifugal supercharger: 1 car, 1, 1, 1, 1.

This supports the units, the torque curves, the camshaft choice, the flat turbo boost and the supercharger increase, all for stock parts. It says nothing about how the part gains combine, or about the intercooler. Every stock part has a `TorqueScale` of 1.0, and every stock intercooler has a `MaxScaleScale` of 1.0.

Eleven cars are off by 0.1 % or more:

1. Five turbo cars have a torque peak above the game, with correct power: `FOR_Transit_11` 26.8 %, `AUD_S1_15` 13.1 %, `ALF_4C_14` 8.5 %, `FOR_FocusRS_09` 2.0 % and `VW_GolfR_10` 1.4 %. In the game, the boost of a small turbo increases with rpm. So its torque peak is lower.
2. Three cars (`LOT_Carlton_89`, `OLD_442_69` and `KOE_Agera_11`) have a power peak between two samples. They are 0.6 to 0.74 % low.
3. Three turbo cars are off by 0.15 to 0.5 % on torque or power.

THE GRAPH LIMITS OF THE GAME

`Data_Engine.EngineGraphingMaxPower` and `EngineGraphingMaxTorque` are the only reference with upgraded parts. They are the limits of the engine graph. The earlier SQL version computed the figures below for all 355 engines, with a tolerance of 0.3 %. Each line gives the engines, then torque agrees, power agrees and both agree.

1. No forced induction: 355, 65, 6, 4.
2. Single turbo: 156, 7, 9, 7.
3. Twin turbo: 174, 6, 5, 3.
4. Centrifugal supercharger: 83, 0, 2, 0.
5. Displacement supercharger: 133, 6, 3, 2.

An engine can agree with more than one option. In total, 93 of the 355 engines agree on at least one limit, and 16 on both. No engine has a quad turbo option.

With `--stock-induction`, each engine keeps its stock turbo or supercharger and its stock intercooler. All other parts are fully upgraded. Each engine counts only under its stock aspiration. The torque limit agrees for 65 of 212 engines without boost and 22 of 71 single turbo engines. It agrees for 14 of 51 twin turbo, 8 of 20 DSC and 0 of 1 CSC engines. The power limit agrees for 5, 1, 1 and 1 of them.

WHAT THE LIMITS SUPPORT

1. The way the parts combine. The sum of the gains agrees with the torque limit on 65 engines without boost. The product of the same scales agrees on 2.

   With a stock turbo or supercharger, the sum agrees on the 22, 14 and 8 engines above. An earlier form multiplied the part gains with the boost. It agreed on 0 of 71 single turbo, 1 of 51 twin turbo and 1 of 20 DSC engines. That check is not part of the package.
2. The torque curve, its scale and the camshaft choice, at the torque peak, for the 65 engines.
3. The boost formulas, weakly. Twelve boosted setups (7 single turbo, 3 twin turbo and 2 DSC) agree on both limits at the same time. One is the W12 Bentley (engine 2169, twin turbo). The model gives 1,074 hp and 1,241 N*m. The limits are 1,071 hp and 1,240 N*m.
4. The intercooler term, very weakly. Ten turbo engines agree on both limits with `(MaxScale - 1) * IC`. With `MaxScale * IC - 1`, only one engine does. That engine, `MAZ_Mazdaspeed3_10`, has round limits (550 hp and 670 N*m) and is not one of the ten. Two DSC engines agree on both limits with the supercharger formula above.

WHAT THE LIMITS DO NOT SUPPORT

1. The power peak for most engines. Among the 65 engines without boost, the power limit is below the model for 63, by a median of 42 %. No tried rule explains the limit. Stock parts or all parts, at the stock or the highest redline, each explain only 3 to 6 engines. The game may set these limits by hand.
2. Most engines. The limits of 262 engines agree with no option. For 134 engines, the best power of the model is within 5 % of the power limit. For 116 engines it is more than 20 % above, and for 19 more than 20 % below.

   For 104 of the 116, the power limit is within 1 % of the stock power of a car with that engine. So it looks like the stock power. `POR_911GT3RS_12` is one example: its limit is 500 hp, its stock power. The model gives 1,099 hp for its twin turbo, and nothing shows which figure is correct.
3. The highest figures. No engine is above 1,500 hp in the model (`TOY_SupraFast7_98` has 1,464 hp). Nothing compares these figures with the game.

Nobody has compared the model with the numbers that the game shows. `docs/README.txt` lists cars to compare.

KNOWN GAPS

1. There is no quad turbo option. The game has the table `List_UpgradeEngineTurboQuad`, but it has no rows. The game stores the W16 of the Bugatti Veyron (engine 788) as a twin turbo.

   The model gives it 1,353 hp and 1,613 N*m. The graph limits are 1,450 hp and 1,721 N*m. A `MaxScale` of about 1.86 instead of 1.748 would explain both. The data does not show where such a boost comes from.
2. The boost of a small turbo increases with rpm in the game, but not in the model. Torque figures of small turbo engines can be too high, by about 27 % on the stock Ford Transit. Power figures of stock parts are correct.
3. The intercooler term depends on very few engines. It changes the power of a turbo engine by up to 4.6 %. It changes a supercharged engine by up to 9 %. The largest `MaxScaleScale` is 1.09.
4. The 50 rpm grid can miss a peak between two samples. Without forced induction, the largest loss on the 355 engines is 0.013 %, against samples each 1 rpm. Three stock cars are 0.6 to 0.74 % low for this reason.
5. The model picks the best option by power only.

ENGINE SWAP ORDER

With `AllEngineSwaps=1`, Extra Options gives each car one swap row for each engine. The row has `Id = 1073741824 + Ordinal * 32768 + EngineID`. Its `Level` is `EngineID + 16`. The second phase of the plugin ranks the engines by `Hp`.

The strongest engine gets the smallest `Level` that is in use, and the next engine gets the next one. Engines without a result go last, in the order of `EngineID`. `StrongestFirst=0` reverses the order.

So the plugin only moves the Levels between engines. The set of Levels does not change. Before the phase changes the table, it checks that no car gets two rows with one `Level`. If a car would get two such rows, the phase changes nothing.

On the real database, Extra Options adds 124,494 swap rows on 353 cars. They share 355 Levels, one for each engine. With the earlier SQL version, every swap list was in power order after the sort, and a second run changed nothing.

Nobody knows two things, because nobody ran this in the game:

1. Whether the engine list of the game uses `Level` for its order.
2. Whether a saved car stores its swap by `Id` or by `Level`.

WHEN THE PLUGIN RUNS

Extra Options gives the database to plugins after it makes its merged copy. It does that with `AllEngineSwaps=1`, with transmission swaps or with a mod that has a database. Otherwise the plugin does not run. The call comes after the swap rows exist. So Extra Options does not store the results, and the plugin does the work again at each start.

If the initializer of a plugin takes more than 5 seconds, Extra Options calls the plugin at the next car update. It then runs on that thread. The plugin works inside a SAVEPOINT. The source of Extra Options does not say that no other thread uses the connection at that time. This comes from a reading of `shared/plugins.c`.

SQLITE 3.6.19

The game has SQLite 3.6.19 (2009). The tests ran on SQLite 3.6.19, built from source on Linux, and on SQLite 3.55.0. The DLL also ran under Wine with SQLite 3.6.19, and gave the same values as the Linux build.

The model phase uses no SQL joins. The plugin joins the data in its own code. The source of Extra Options warns that the planner of the game can drop rows in a reordered join. The only join is in the sort phase, and `CROSS JOIN` keeps its order. `tests/lint_sql.py` rejects newer syntax, long statements and newer functions.

The database interface of the plugin reads and writes whole numbers only. So the plugin reads each real number as three whole numbers, and writes it as an exact expression. This keeps every bit of the value.

COST

On SQLite 3.6.19 on Linux, a test database with 355 engines and 124,256 swap rows takes 1.1 s. The earlier SQL version takes 2.0 s on the same computer. The update of the swap rows uses most of this time. Version 0.0.1 has not run in the game.

REPRODUCE

Run the first command from the plugin folder.

```text
python -I -W error::ResourceWarning -m unittest discover -s tests
python tools/check_sim_peaks.py /path/to/gamedbRC.slt
python tools/check_graph_limits.py /path/to/gamedbRC.slt
python tools/check_graph_limits.py /path/to/gamedbRC.slt --stock-induction
python tools/engine_power.py /path/to/gamedbRC.slt --search w12
```

`FH2_ENGINE_EXPORT` adds the checks on a real export. `FH2_GAMEDB` runs both phases on a real database. The tools open the database read only.
