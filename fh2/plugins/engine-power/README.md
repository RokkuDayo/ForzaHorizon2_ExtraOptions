# EO Engine Power 1.1.0 — standalone source

Estimates every engine's fully upgraded power and torque from the game database
and, when `AllEngineSwaps=1`, puts the engine swap list in power order. It also
ships an offline tool that turns `gamedbRC.slt` into a searchable catalog (CSV,
JSON and one HTML page).

This source package is independent of the Extra Options source tree. It includes
the plugin source, its API header, import definitions, INI, version resources,
the tests and the catalog tool. No game files, compiler or prebuilt DLL are bundled.

**Status: experimental.** The power figures are estimates: see
docs/ENGINE_POWER_MODEL.md for what has and has not been checked. On stock parts the model
agrees with the game's own stock power and torque for nearly every stock car; for fully
upgraded engines the evidence is thinner. The SQL has run on a real `gamedbRC.slt`, but
only on a modern SQLite, not on the game's own SQLite 3.6.19, and nothing has been tried
in the game yet.

## What it does

- Builds `FH2_EnginePower` (one row per engine, best induction option, rank) and
  `FH2_EnginePowerOption` (one row per engine and option) in the in-memory game
  database. Nothing is written to disk.
- With `AllEngineSwaps=1` it hands the Levels of the engine swap rows around so
  the strongest engine comes first (or last, with `StrongestFirst=0`). Only the
  owner of each Level changes; the set of Levels does not.
- Every phase runs in a SAVEPOINT. A failed statement or a failed sanity check
  undoes that phase and leaves the database as it was.

## Build

Install Python 3.10+ and download Zig 0.15.2 from https://ziglang.org/download/.
From this extracted folder run:

```text
python build.py "C:/path/to/zig-x86_64-windows-0.15.2/zig.exe"
```

The DLL is written to `dist/EO_EnginePower.dll`. Intermediates stay in `build/`.
The same command works on a Linux host (the only one tried). With `--clang` the
build uses `clang`, `lld-link` and `llvm-dlltool` from `PATH` and
`tests/winstub/windows.h` instead of Zig and the Windows headers. Both builds are
reproducible (`/Brepro`): building twice gives identical bytes.

`engine_power.sql` is the single source of truth. `sql_expand.py` turns it into
plain statements, `build.py` embeds them in the DLL, and the tests and the
catalog tool run the same statements through `runner.py`.

## Install

Extra Options and Azimuth are required at runtime. Close the game, then place
the DLL and INI in `mods/Forza Horizon 2/Engine Power/plugins/`; the loader appends
the folder to `mods/Forza Horizon 2/loadorder.txt`, where it must stay enabled. Also
set `AllEngineSwaps=1` in `FH2_ExtraOptions.ini`: Extra Options only offers the
database to plugins when it builds its merged copy (that setting, transmission swaps,
or a mod that ships a database), and the swap order needs it anyway. See docs/README.txt.

## Tests

```text
python -I -W error::ResourceWarning -m unittest discover -s tests
```

run from this folder. The tests cover the SQL (a lint for SQLite features newer
than 3.6.19, the model against an independent Python reference, sort and rollback
behaviour), the catalog tool and the plugin's own C code, which a small native
host drives with a real SQLite. Some tests skip when a tool is missing and say so:

- the native host needs a C compiler and the SQLite 3 development files;
- the clang build test needs `clang`, `lld-link` and `llvm-dlltool` on `PATH`;
- the Zig build test needs `FH2_ZIG=/path/to/zig`;
- `FH2_ENGINE_EXPORT=/path/to/fh2_engine_upgrade_details.json` adds a comparison
  on a real engine export;
- `FH2_GAMEDB=/path/to/gamedbRC.slt` runs both phases on a real database after the
  swap rows are added (about 10 s).

The tests run on a modern SQLite. They cannot show that the SQL runs on the
game's SQLite 3.6.19: the lint is a pattern check for known newer features, not a
3.6.19 parser.

## Catalog tool

```text
python tools/engine_power.py /path/to/gamedbRC.slt
python tools/engine_power.py gamedbRC.slt --search w12
```

The database is opened read-only in a private in-memory copy. See `--help`.

## Checking the model against the game's own numbers

```text
python tools/check_sim_peaks.py /path/to/gamedbRC.slt
python tools/check_graph_limits.py /path/to/gamedbRC.slt
python tools/check_graph_limits.py /path/to/gamedbRC.slt --stock-induction
```

The first compares the model on the stock parts with the stock power and torque the game
keeps for every car (`Data_Car.SimPeakPower`, `SimPeakTorque`). The other two compare it
with the limits of the game's engine graph (`Data_Engine.EngineGraphingMax*`), the second
with each engine's stock turbo or supercharger. docs/ENGINE_POWER_MODEL.md says how to read the
results. All three open the database read-only.

## Release notes

The DLL is unsigned and was built from this source with the commands above. No
antivirus review has been done for it.

## AI assistance

The C, SQL, Python and documentation in this folder were written with Claude
(Anthropic), working through Claude Code from the contributor's request and game data
files. A second Claude agent reviewed the code and the findings were fixed. No person has
reviewed the code line by line yet. The DLL was cross-compiled from this source on Linux
with Zig and has not been run, and nothing has been tried in the game.
