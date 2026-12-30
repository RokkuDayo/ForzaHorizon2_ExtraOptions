EO Engine Power 0.0.1 (experimental)

WHAT IT DOES
The plugin estimates the power and torque of each fully upgraded engine. It reads the game
database when the game loads. It also puts the engine swap list of Extra Options in power
order, with the strongest engine first.

The plugin writes nothing to disk. It does the work
again at each start. The figures are estimates. They are not the numbers that the game
shows. See CHECKING THE NUMBERS and ENGINE_POWER_MODEL.md.

STATUS
This is a test build. Version 0.0.1 has not run in the game.

An earlier build, written in C and SQL, ran once in the game on SQLite 3.6.19. Its log
shows no error. It built the power table for 355 engines and ordered 124,494 engine swap
rows. It finished in 6,156 ms. Version 0.0.1 gives the same values as that code on random
test databases. On SQLite 3.6.19 on Linux, it is about 1.8 times faster.

Nobody has checked three things in the game. The first is whether the engine swap list is
in power order. The second is whether a saved swap keeps its engine. The third is whether
the numbers agree with the upgrade screen. Back up your save before you test.

CHANGES IN VERSION 0.0.1
1. The plugin is now Zig 0.17.1 code. py2many makes the model formulas from Python.
2. The model phase uses no SQL joins. The plugin joins the data in its own code.
3. The plugin checks for Level collisions before it changes the swap list.
4. If an undo fails, the plugin no longer commits the incomplete changes.
5. The INI settings accept words such as yes and off.

INSTALLATION
1. Close Azimuth.
2. Copy the Engine Power folder into Azimuth/mods/Forza Horizon 2.
3. In FH2_ExtraOptions.ini, set AllEngineSwaps=1.
4. Start the game.

The Engine Power folder holds plugins/EO_EnginePower.dll and the INI file. The DLL must be
in this place:
  Azimuth/mods/Forza Horizon 2/Engine Power/plugins/EO_EnginePower.dll

The loader does not load a DLL from another place. On the first start, the loader adds the
folder to the loadorder.txt file in the Forza Horizon 2 folder. Keep it enabled there.

WHY AllEngineSwaps=1 MATTERS
Extra Options gives the game database to plugins only when it makes its own merged copy of
the database.

It makes that copy in three cases. The first case is AllEngineSwaps=1. The
second case is transmission swaps. The third case is a mod that has a database.

In all other
cases, the plugin does not get the database. It then writes only its first log line. The
engine swap order needs AllEngineSwaps=1.

FILES
Engine Power/plugins/EO_EnginePower.dll
Engine Power/plugins/EO_EnginePower.ini

SETTINGS
Edit the INI file next to the DLL. Then start the game again.
[EnginePower]
Enabled=1          1 = build the power table when the database loads, 0 = do nothing
SortSwaps=1        1 = put the engine swap list in power order, 0 = do not change it
StrongestFirst=1   1 = strongest first, 0 = weakest first

Use 1, yes, true or on to turn a setting on. Use 0, no, false or off to turn it off. Text
after a semicolon or a # sign is a comment. For an unknown value, the plugin writes a log line and
uses the default. Engines that the model cannot estimate go last (first with
StrongestFirst=0). The plugin breaks a tie by the engine ID.

LOGGING
Extra Options writes these lines to FH2_ExtraOptions.log at a normal start:
ENGINE POWER: Version 0.0.1 is ready. It builds the power table and orders the engine swaps.
ENGINE POWER: The power table is ready. Engines: <number>.
ENGINE POWER: The engine swaps are in order, strongest first. Rows: <number>.
ENGINE POWER: The work is complete. Time: <number> ms.

A step that takes 100 ms or more gets one more line:
ENGINE POWER: The step '<name>' took <number> ms.

If a check or a statement fails, the log names the step. The plugin then undoes that phase
(the power table or the sort). For a failed statement, the next line shows how the statement
starts.

Extra Options also writes a line of its own:
PLUGINS: <path>\EO_EnginePower.dll | in-memory database callback complete

The line can end with "database callback failed". If the log has the line "Version 0.0.1 is
ready" and no later ENGINE POWER line, the plugin did not get the database. See WHY
AllEngineSwaps=1 MATTERS.

WHAT THE SORT CHANGES
Each engine swap row has a Level. The plugin only moves the Levels that are already in use
from one engine to another. It adds, removes and copies no Level.

Nobody knows whether the
saves of the game record a swap by its Id or by its Level. If a save records the Id, the car
keeps its engine. If it records the Level, the engine of the car changes. Until someone
tests this, do not use cars that you want to keep. A car that you swapped under another
order (or with SortSwaps=0) can show a different engine.

A FIRST TEST
1. Install the plugin with SortSwaps=0.
2. Start the game. Find the ENGINE POWER lines in FH2_ExtraOptions.log.
3. Swap the engine of a car that you do not need. Save and quit.
4. Set SortSwaps=1 and start the game again.
5. Open the engine swap list. Check the power order and find which end is strong.
6. Make sure that the car from step 3 shows the same engine and power.
7. Write down how long the game takes to load.
8. Report what you saw, with the log lines.

The game may not finish loading after a few minutes. Then close it and set Enabled=0 in the
INI file, or delete the Engine Power folder. Keep the log. It shows how far the plugin got.

CHECKING THE NUMBERS
On stock parts, the model agrees with the stock power and torque of nearly every stock car.
ENGINE_POWER_MODEL.md has the counts. For fully upgraded engines, the graph limits of the
game agree with the model for only some engines. Real values from the game would answer the
remaining questions.

Fit each car below with every engine upgrade in the setup shown. Compare the power and
torque on the upgrade screen with the model. The game may show torque in lb ft. To convert,
multiply N*m by 0.7376. A tool in the source package prints the figures for any engine:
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

The Miura, the second Miata and the Bentley should agree within a few percent. The first
Miata shows which of the two power figures is correct. The last two cars show whether
the boost model is too high. The GT3 RS is the case where the model is far above the graph
limit. Please report the numbers that you see in the game. A difference of more than a few
percent helps to correct the model.

COMPATIBILITY
The plugin works with Azimuth and with the mod folder DLL loader of Extra Options (FH2
only). It needs no other software. It does not replace an Extra Options DLL, INI file or
save.

LIMITS
The model does not include four things. The first is restrictor plates. The second is the
loss of torque above 9000 rpm. The third is hybrid assist. The fourth is the way the boost
of a small turbo increases with rpm.

Because of the fourth, the torque of a small turbo
engine can be too high. On stock parts, the power does not change.

The effect of an intercooler depends on very few engines. It changes the power of a turbo
by up to 4.6 %. It changes the power of a supercharger by up to 9 %.

The table of the game for quad turbos has no rows. The game stores the W16 of the Bugatti
Veyron as a twin turbo. So no engine gets a quad turbo setup. The model gives 1,353 hp for
that engine. This is about 7 % below the graph limit of the game, 1,450 hp. The data does
not say why.

The plugin does not put power into the text of the swap menu. The engine names come from
the text tables of the game, and the plugin does not change them. The plugin has no search
in the game. To search by name, layout or power, use the catalog tool
(tools/engine_power.py in the source package).

THE DLL
The DLL is unsigned. Zig 0.17.1 built it on Linux from the source package. It has 153,600
bytes. The README.md file of the source package has the build steps. No antivirus program
has checked it.
