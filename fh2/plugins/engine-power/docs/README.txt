EO Engine Power 1.1.0 (experimental)

WHAT IT DOES
Works out each engine's fully upgraded power and torque from the game database
when it loads, and puts the Extra Options engine swap list in power order, the
strongest engine first. Nothing is written to disk; the work is redone at every
launch. The figures are estimates, not the numbers the game will show: see
CHECKING THE NUMBERS below and ENGINE_POWER_MODEL.md.

STATUS
Not yet tried in the game. The SQL has run on a copy of the real game database, but
only on a modern SQLite, not on the game's own SQLite 3.6.19. Treat it as a test
build: back up your save first.

Version 1.1.0 changes how a turbo's or supercharger's boost is worked out (the gains
now add to the part gains instead of multiplying them) and agrees with the game's own
stock power and torque for nearly every stock car. Details: ENGINE_POWER_MODEL.md.

INSTALLATION
Close Azimuth. Put the Engine Power folder (it holds plugins/EO_EnginePower.dll and
the INI) in Azimuth/mods/Forza Horizon 2, so that the DLL ends up at
  Azimuth/mods/Forza Horizon 2/Engine Power/plugins/EO_EnginePower.dll
A DLL anywhere else (the Azimuth folder itself, fh2/plugins, a source folder) is never
loaded. The loader adds the folder to that directory's loadorder.txt on the first start;
keep it enabled there. In FH2_ExtraOptions.ini set AllEngineSwaps=1, then restart the game.

Why AllEngineSwaps=1 matters: Extra Options only offers the game database to
plugins when it builds its merged copy of it, which it does for AllEngineSwaps=1,
for transmission swaps, or when some mod ships a database. With none of those,
this plugin is never given the database: it does nothing and logs nothing after
its first line. The engine swap order needs AllEngineSwaps=1 in any case.

FILES
Engine Power/plugins/EO_EnginePower.dll
Engine Power/plugins/EO_EnginePower.ini

SETTINGS
Edit the INI beside the DLL, then restart the game:
[EnginePower]
Enabled=1          1 = build the power table at database load, 0 = do nothing
SortSwaps=1        1 = put the engine swap list in power order, 0 = leave it alone
StrongestFirst=1   1 = strongest first, 0 = weakest first
Use 0 or 1. Any other text (yes, true, on) counts as 0 and turns the setting off.

Engines the model cannot work out go last (first with StrongestFirst=0). Ties
are broken by engine ID.

LOGGING
Extra Options writes these lines to FH2_ExtraOptions.log:
ENGINE POWER: ready (power table and engine swap order).
ENGINE POWER: power table built for <number> engines.
ENGINE POWER: engine swaps ordered strongest first, rows: <number>.
ENGINE POWER: finished in <number> ms.
If a statement or a sanity check fails the plugin says which step, undoes that
step and leaves the database as it was. The plugin has no log file of its own.
When Extra Options hands over the database it also writes a line of its own:
PLUGINS: <path>\EO_EnginePower.dll | in-memory database callback complete
(or "database callback failed"). If the log has the DLL's "initialized" line and
ENGINE POWER: ready but nothing after them, Extra Options never offered the
database: see INSTALLATION.

WHAT THE SORT CHANGES
Each engine swap row has a Level. The plugin only hands the Levels already in use
from one engine to another, so no Level is added, removed or duplicated. It is not
known whether the game's saves record a swap by its Id (the engine stays the same)
or by its Level (the engine would change). Until that is tested, do not use cars
you want to keep unchanged, and expect swapped cars saved under another order
(or with SortSwaps=0) to need checking.

A FIRST TEST
1. Install with SortSwaps=0. Start the game and check FH2_ExtraOptions.log for the
   ENGINE POWER lines. Swap a throwaway car to an engine you will recognise, save, quit.
2. Set SortSwaps=1 and start again. Open the Engine Swap list: is it in power order,
   and which end is the strong one? Does the throwaway car still show the same
   engine and power? Note how long the game takes to load.
3. Report what you saw, with the log lines.
If the game has not finished loading after a few minutes, close it, set Enabled=0 in the
INI (or delete the Engine Power folder) and keep the log: the plugin may be too slow on
the game's old SQLite, and the log says which step it was in.

CHECKING THE NUMBERS
On stock parts the model agrees with the game's own stock power and torque for nearly
every stock car (ENGINE_POWER_MODEL.md has the counts). For fully upgraded engines the
game's graph limits agree with the model for only some engines, so real in-game values
would settle the rest. Fit each car below with every engine upgrade in the setup shown,
and compare the Power and Torque on the upgrade screen with the model (the game may show
lb-ft: N*m x 0.7376). In the source package, python tools/engine_power.py gamedbRC.slt
--search <code> prints the model's figures for any engine.

  LAM_MiuraP400_67      no forced induction  model  531 hp,  509 N*m (graph limits  531 hp,  509 N*m)
  MAZ_Miata_90          no forced induction  model  371 hp,  373 N*m (graph limits  116 hp,  373 N*m)
  MAZ_Miata_94          supercharger (DSC)   model  468 hp,  470 N*m (graph limits  469 hp,  471 N*m)
  BEN_ContinentalGTS_13 twin turbo (W12)     model 1074 hp, 1241 N*m (graph limits 1071 hp, 1240 N*m)
  POR_911GT3RS_12       twin turbo           model 1099 hp,  968 N*m (graph limits  500 hp,  624 N*m)
  TOY_SupraFF_95        single turbo         model 1459 hp, 1558 N*m (graph limits 1489 hp, 1510 N*m)

The Miura, the second Miata and the Bentley should match within a few percent. The first
Miata shows which of the two power figures is right (the model's or the graph limit's).
The last two show whether the boost model overshoots: the GT3 RS is the case where the
model is far above the graph limit. Please report the in-game numbers; a difference of
more than a few percent is how the model gets fixed.

COMPATIBILITY
Azimuth with Extra Options' mod-folder DLL loader (FH2 only). Needs nothing else.
No Extra Options DLL, INI or save replacement is required.

LIMITS
The model leaves out restrictor plates, the torque fall-off above 9000 rpm, hybrid
assist and the way the boost of a small turbo builds up with rpm (so the torque it gives
for a small turbo engine can be too high; on stock parts the power is not affected). The effect of an
intercooler rests on very few engines (it changes a turbo's power by up to 4.6 %, a
supercharger's by up to 9 %). The game's quad-turbo table has no rows, and the W16
of the Bugatti Veyron is stored as a twin turbo, so no engine gets a quad-turbo setup. The
model's figure for that engine, 1,353 hp, is about 7 % under the game's own graph limit of
1,450 hp; the data does not say why. The plugin does not put power into the swap menu's
text: engine names come from the game's text tables, which it does not touch. There is
no in-game search either. Use the catalog tool (tools/engine_power.py in the source
package) to search by name, layout or power.

THE DLL
The DLL is unsigned and was built from the source package with Zig 0.15.2; its README.md
has the build steps.
This is not a claim of a clean antivirus verdict.
