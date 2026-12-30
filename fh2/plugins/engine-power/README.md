EO ENGINE POWER 0.0.1

This folder has the source of EO Engine Power, a plugin for Extra Options. The plugin estimates the power and torque of each fully upgraded engine. With `AllEngineSwaps=1`, it also puts the engine swap list in power order. The folder also has a tool that makes a catalog from `gamedbRC.slt`.

STATUS

This version is experimental. The power figures are estimates. Version 0.0.1 has not run in the game. `docs/ENGINE_POWER_MODEL.md` says what is checked and what is not.

WHAT THE PLUGIN DOES

1. It makes `FH2_EnginePower` and `FH2_EnginePowerOption` in the game database in memory.
2. With `AllEngineSwaps=1`, it moves the swap Levels between engines. The strongest engine comes first.
3. It does each phase in a SAVEPOINT. A failed check or statement undoes the changes of that phase.
4. It writes nothing to disk.

SOURCE FILES

1. `model.py` holds the formulas of the model.
2. `src/model.zig` is the Zig translation of `model.py`. py2many makes it.
3. `src/power.zig` reads the game tables and writes the result tables.
4. `src/order.zig` changes the order of the engine swaps.
5. `src/plugin.zig` holds the plugin interface and the INI settings.
6. `src/db.zig` calls the database. `src/run.zig` runs the phases and writes the log.
7. `sdk/native_host.c` replaces the Windows functions in the library for your computer.

BUILD

You need Python 3.10 or newer and Zig 0.17.1 from https://ziglang.org/download/. Run this command from this folder:

```text
python build.py /path/to/zig
```

The command writes `dist/EO_EnginePower.dll`. The build is reproducible. The build ran on Linux only. Intermediate files go to `build/`.

CHANGE THE MODEL

Change `model.py`. Then make `src/model.zig` again with py2many 0.9:

```text
pip install py2many==0.9
python gen_model.py /path/to/zig
```

py2many translates a small part of Python. The comment at the top of `model.py` gives the rules. Do not edit `src/model.zig` by hand.

INSTALL

The game needs Extra Options and Azimuth. Close the game. Put the DLL and the INI in `mods/Forza Horizon 2/Engine Power/plugins/`. Set `AllEngineSwaps=1` in `FH2_ExtraOptions.ini`. See `docs/README.txt` for more information.

TESTS

Run this command from this folder:

```text
python -I -W error::ResourceWarning -m unittest discover -s tests
```

The tests run the plugin code in a library for your computer. They build that library with the Zig that `FH2_ZIG` or `PATH` names. Some tests need more:

1. `FH2_ZIG=/path/to/zig` adds the test of the game DLL.
2. py2many 0.9 adds a test that compares `src/model.zig` with `model.py`.
3. `FH2_SQLITE_LIB=/path/to/libsqlite3.so` runs the plugin on that SQLite, for example 3.6.19.
4. `FH2_ENGINE_EXPORT=/path/to/fh2_engine_upgrade_details.json` compares the model on a real export.
5. `FH2_GAMEDB=/path/to/gamedbRC.slt` runs both phases on a real database.

CATALOG TOOL

```text
python tools/engine_power.py /path/to/gamedbRC.slt
python tools/engine_power.py gamedbRC.slt --search w12
```

The tool needs Zig 0.17.1 one time, to build the library. It opens the database read only and works on a copy in memory. See `--help`.

CHECK THE MODEL AGAINST THE FIGURES OF THE GAME

```text
python tools/check_sim_peaks.py /path/to/gamedbRC.slt
python tools/check_graph_limits.py /path/to/gamedbRC.slt
python tools/check_graph_limits.py /path/to/gamedbRC.slt --stock-induction
```

The first command compares the model with the stock power and torque that the game keeps for each car. The other commands compare it with the limits of the engine graph in the game. `docs/ENGINE_POWER_MODEL.md` explains the results. All three commands open the database read only.

RELEASE NOTES

The DLL is unsigned. No antivirus program has checked it.

AI ASSISTANCE

Claude Sonnet 5.6 wrote version 0.0.1 with Claude Code, from the request of the contributor. Claude also wrote the earlier C and SQL version. A second Claude agent reviewed that earlier version. No second reviewer checked version 0.0.1. No person has reviewed the code line by line.
