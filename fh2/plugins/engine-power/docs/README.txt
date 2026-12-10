EO Engine Power 1.1.1 (experimental)

WHAT IT DOES
The plugin works out the fully upgraded power and torque of each engine. It reads the game
database when the game loads. It also puts the Extra Options engine swap list in power
order, with the strongest engine first. The plugin writes nothing to disk. It repeats the
work at every launch. The figures are estimates. They are not the numbers that the game
will show. See CHECKING THE NUMBERS below and ENGINE_POWER_MODEL.md.

STATUS
This is a test build. Version 1.1.0 ran once in the game, which uses SQLite 3.6.19. The
log shows no error. The plugin built the power table for 355 engines and ordered 124,494
engine swap rows. It finished in 6,156 ms.

Nobody has yet checked three things in the game. The first is whether the engine swap list
is in power order. The second is whether a saved swap keeps its engine. The third is
whether the numbers of the plugin match the upgrade screen. Back up your save before you
test.

CHANGES
- Version 1.1.1 adds log lines that name the slow steps (see LOGGING). The model and the
  sort did not change.
- Version 1.1.0 changes how the plugin works out the boost of a turbo or a supercharger.
  The boost gains now add to the part gains. They no longer multiply them. The model now
  agrees with the game's own stock power and torque for nearly every stock car.
  ENGINE_POWER_MODEL.md has the details.

INSTALLATION
1. Close Azimuth.
2. Copy the Engine Power folder into Azimuth/mods/Forza Horizon 2.
3. In FH2_ExtraOptions.ini, set AllEngineSwaps=1.
4. Start the game.

The Engine Power folder holds plugins/EO_EnginePower.dll and the INI. The DLL must end up
here:
  Azimuth/mods/Forza Horizon 2/Engine Power/plugins/EO_EnginePower.dll

The loader never loads a DLL from any other place. This includes the Azimuth folder,
fh2/plugins and a source folder. On the first start, the loader adds the folder to the
loadorder.txt file in the Forza Horizon 2 folder. Keep it enabled there.

WHY AllEngineSwaps=1 MATTERS
Extra Options gives the game database to plugins only when it builds its merged copy of
the database. It builds that copy in three cases. The first case is AllEngineSwaps=1. The
second is transmission swaps. The third is a mod that ships a database. In any other case
the plugin never gets the database. It then does nothing and logs nothing after its first
line. The engine swap order needs AllEngineSwaps=1 in any case.

FILES
Engine Power/plugins/EO_EnginePower.dll
Engine Power/plugins/EO_EnginePower.ini

SETTINGS
Edit the INI beside the DLL. Then restart the game.
[EnginePower]
Enabled=1          1 = build the power table at database load, 0 = do nothing
SortSwaps=1        1 = put the engine swap list in power order, 0 = leave it alone
StrongestFirst=1   1 = strongest first, 0 = weakest first

Use 0 or 1. The plugin reads any other text (yes, true, on) as 0 and turns the setting
off. Engines that the model cannot work out go last (first with StrongestFirst=0). The
plugin breaks ties by engine ID.

LOGGING
Extra Options writes these lines to FH2_ExtraOptions.log:
ENGINE POWER: ready (power table and engine swap order).
ENGINE POWER: power table built for <number> engines.
ENGINE POWER: engine swaps ordered strongest first, rows: <number>.
ENGINE POWER: finished in <number> ms.

Version 1.1.1 times each step of the work. It writes one more line for each step that
takes 100 ms or more:
ENGINE POWER: model step '<name>' took <number> ms.
ENGINE POWER: sort step '<name>' took <number> ms.

The name commit stands for the closing of a phase. A fast computer may write none of these
lines. The lines show which step uses the time.

If a statement or a sanity check fails, the plugin says which step failed. It undoes that
whole phase (the model or the sort) and leaves the database as it was. The plugin has no
log file of its own.

When Extra Options hands over the database, it also writes a line of its own:
PLUGINS: <path>\EO_EnginePower.dll | in-memory database callback complete

The line may end with "database callback failed" instead. Suppose the log has the
"initialized" line of the DLL and ENGINE POWER: ready, but nothing after them. Then Extra
Options never offered the database. See INSTALLATION.

WHAT THE SORT CHANGES
Each engine swap row has a Level. The plugin only hands the Levels that are already in use
from one engine to another. It adds, removes or duplicates no Level. Nobody knows yet
whether the saves of the game record a swap by its Id or by its Level. If a save records
the Id, the engine stays the same. If it records the Level, the engine changes. Until
someone tests this, do not use cars that you want to keep unchanged. A car that you
swapped under another order (or with SortSwaps=0) may show a different engine.

A FIRST TEST
1. Install the plugin with SortSwaps=0.
2. Start the game. Look for the ENGINE POWER lines in FH2_ExtraOptions.log.
3. Swap a throwaway car to an engine that you know. Save and quit.
4. Set SortSwaps=1 and start the game again.
5. Open the Engine Swap list. Check if it is in power order and which end is the strong
   one.
6. Check that the throwaway car still shows the same engine and power.
7. Note how long the game takes to load.
8. Report what you saw, with the log lines.

The game may not finish loading after a few minutes. Then close it and set Enabled=0 in
the INI (or delete the Engine Power folder). Keep the log. It shows how far the plugin
got.

CHECKING THE NUMBERS
On stock parts, the model agrees with the game's own stock power and torque for nearly
every stock car. ENGINE_POWER_MODEL.md has the counts. For fully upgraded engines, the
graph limits of the game agree with the model for only some engines. Real values from the
game would settle the rest.

Fit each car below with every engine upgrade in the setup shown. Compare the Power and
Torque on the upgrade screen with the model. The game may show torque in lb-ft. To
convert, multiply N*m by 0.7376. The source package has a tool that prints the figures of
the model for any engine:
  python tools/engine_power.py gamedbRC.slt --search <code>

1. LAM_MiuraP400_67, no forced induction. Model: 531 hp, 509 N*m. Graph limits: 531 hp,
   509 N*m.
2. MAZ_Miata_90, no forced induction. Model: 371 hp, 373 N*m. Graph limits: 116 hp, 373
   N*m.
3. MAZ_Miata_94, supercharger (DSC). Model: 468 hp, 470 N*m. Graph limits: 469 hp, 471
   N*m.
4. BEN_ContinentalGTS_13, twin turbo (W12). Model: 1074 hp, 1241 N*m. Graph limits: 1071
   hp, 1240 N*m.
5. POR_911GT3RS_12, twin turbo. Model: 1099 hp, 968 N*m. Graph limits: 500 hp, 624 N*m.
6. TOY_SupraFF_95, single turbo. Model: 1459 hp, 1558 N*m. Graph limits: 1489 hp, 1510
   N*m.

The Miura, the second Miata and the Bentley should match within a few percent. The first
Miata shows which of the two power figures is right, the one of the model or the one of
the graph limits. The last two cars show whether the boost model overshoots. The GT3 RS is
the case where the model is far above the graph limit. Please report the numbers that you
see in the game. A difference of more than a few percent helps to fix the model.

COMPATIBILITY
The plugin works with Azimuth and with the mod-folder DLL loader of Extra Options (FH2
only). It needs nothing else. It does not need an Extra Options DLL, INI or save
replacement.

LIMITS
The model leaves out four things. The first is restrictor plates. The second is the torque
fall-off above 9000 rpm. The third is hybrid assist. The fourth is the way the boost of a
small turbo builds up with rpm. Because of the fourth, the torque of a small turbo engine
can be too high. On stock parts the power is not affected.

The effect of an intercooler rests on very few engines. It changes the power of a turbo by
up to 4.6 %. It changes the power of a supercharger by up to 9 %.

The quad-turbo table of the game has no rows. The game stores the W16 of the Bugatti
Veyron as a twin turbo. So no engine gets a quad-turbo setup. The model gives 1,353 hp for
that engine. This is about 7 % under the graph limit of the game, 1,450 hp. The data does
not say why.

The plugin does not put power into the text of the swap menu. The engine names come from
the text tables of the game, and the plugin does not touch them. The plugin has no search
in the game. To search by name, layout or power, use the catalog tool
(tools/engine_power.py in the source package).

THE DLL
The DLL is unsigned. Zig 0.15.2 built it from the source package. The README.md of the
source package has the build steps. This is not a claim of a clean antivirus verdict.
