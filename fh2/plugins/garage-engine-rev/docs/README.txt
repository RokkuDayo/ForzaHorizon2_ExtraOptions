EO Garage Engine Rev 1.0.8

INSTALLATION
Close Azimuth. Remove or disable the previous Garage Rev Test plugin first;
do not load GarageRevProbe.dll together with this replacement.
Extract the Garage Engine Rev folder into Azimuth/mods/Forza Horizon 2 and keep its entry
uncommented in mods/Forza Horizon 2/loadorder.txt. Restart the game.

FILES
Garage Engine Rev/plugins/EO_GarageEngineRev.dll
Garage Engine Rev/plugins/EO_GarageEngineRev.ini

USAGE
In the Engine Swap menu, hold RT to rev the preview engine. The native localized
Gas prompt appears at the end of the button list. Engine Swap temporarily releases the
active garage or outpost preset so you can hear the engine, then restores
its previous level on exit. Entering Engine Swap fades Music and SFX to silence.
They stay muted across previews until you leave Engine Swap. Saved audio
settings are unchanged.

LOGGING
Edit the INI beside the DLL:
[Logging]
Enabled=0

Set Enabled=1 to write EO_GarageEngineRev.log beside the DLL. Default is 0.
Restart the game after changing this setting. When disabled the plugin does
not create, overwrite or append its log. An existing log is left intact.
Extra Options still records its normal plugin loading result in its own log.
Install the matching winmm.dll for mixer updates. Keep your existing INI and save.

COMPATIBILITY
Azimuth with Extra Options' mod-folder DLL loader. This packages the confirmed
working Engine Swap implementation; it does not add other garage menus.

1.0.8 UPDATE
Music and SFX fade out on entry and back to their previous levels on exit.
Festival fades take 3 seconds in and 2 seconds out. Outposts use 1 second in and 0.5 seconds out.
