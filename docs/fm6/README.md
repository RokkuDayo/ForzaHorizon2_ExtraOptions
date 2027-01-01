# Forza Motorsport 6

Conversion > Body Kit uses the Aero shop layout to preview kits on the car.

Azimuth title 64F9397E supports Monument 1.0.0.44. Build with
`--azimuth --fm5 --fm6 --fh3` and place the combined winmm.dll and
FM6_ExtraOptions.ini next to Azimuth. No companion DLL is loaded.
Keep [LICENSE-Victor.txt](../../licenses/LICENSE-Victor.txt) with redistributed builds. Adapted from
[PR 150](https://github.com/RokkuDayo/ForzaHorizon2_ExtraOptions/pull/150).

The proxy checks the executable SHA-256, mapped PE and enabled sites before
writing. See FM6_ExtraOptions.log for results. Global Enabled=0 disables
all FM6 patches. Startup switches require a restart.

## Mods

Place one folder per mod under `mods/Forza Motorsport 6` next to Azimuth.
The loader adds new folders to `loadorder.txt` in that directory. Later entries
take priority. Prefix a folder name with `#` to disable it and restart the game.
The shared loader handles mod.json dependencies and database.json transactions.
Target `media/db/gamedb.slt` and use the hash of the unmodified FM6 database.
Windows SQLite prepares GameDB.slt alongside the reusable snapshots in mods/Cache/fm6-db on launch.
Generated manifests and merged XML use mods/Cache/fm6-xml. Temporary patched carbins use mods/Cache/fm6-carbins.

Use media paths relative to the game's media directory. Place loose archive
members under the archive name without .zip or supply complete ZIPs.
For example, a custom rim icon goes under
`media/ui/textures/data_bound/upgrade_parts/tire_rims/licensed_rims/`.
Existing ZIP contents keep their native compression. XML sidecars use the
shared .xml.patch format. FM6 strings.json uses decimal 32-bit keys within
each named table, with language fallback for the 20 playable locales.
The LOC development archive is left alone. The file hooks apply only to
FM6. See FM6_ExtraOptions.log for database, manifest and media opens.
FM5 native plugins and carbin-specific patches are game-specific.

## Gamerpic badge

The Milestone category includes the local Xbox profile picture as a selectable
badge. The game uses its regular badge selection and save system. The badge
uses ID 64888 in a temporary GameDB view. Existing rows take priority. Like
FM5, it requests the picture from the translation layer at startup and leaves
the original list intact if no picture is available.

## Controls

Press the right stick or F3 while driving to toggle the player's headlights.
Press F1 while driving to hide or restore the UI. Pausing, leaving gameplay or
losing focus restores it. Cockpit displays keep rendering. Set ToggleUIKeyboard
and ToggleUIXbox in [Bindings] to change the defaults (F1 and None).

Use HeadlightsXbox and HeadlightsKeyboard in [Bindings] to rebind or disable.

Press X or Tab to jump by manufacturer, class or year using the current sort order.
Year uses the same decades as the car selector. Both display 2060s for the Chryslus Rocket 69.
In Rim Style, the same shortcut jumps to the first rim from a manufacturer
in the current category, including All Rim Styles and Stock Rim Styles.
Use the D-pad to move, LB/RB to change pages, A to jump and B to cancel.
View still opens Sort/Filter. Change JumpToFeatureXbox and JumpToFeatureKeyboard
under [Bindings] to remap the shortcut. Set either to None to disable that input.

Recommended Cars in HUD defaults to On (`RecommendedCars=1` under `[In-game]`). Enabling it adds a leading group in Buy Cars while keeping cars under their manufacturers.

The HUD page contains five FOV sliders. Set any FOV key to zero to use the
native field of view. Video contains Brightness calibration, Motion Blur and Cockpit Blur.
Short, Default and Long scale the stock shutter by 50%, 100% and 200%.
Cancel restores both blur settings to their values on entry. Back from
Brightness returns to the list. The Video reset action restores 100% and enables cockpit blur. Manual values
from 0 to 400 remain intact until a different preset is chosen or reset.
4K Resolution Liveries at the bottom of Video sets both livery texture sizes to 4096 on restart. Default leaves native resolution unchanged. Both modes preserve native sampling.

Audio, HUD and Video save their Extra Options settings on Accept. Normal exit also retries unsaved changes.

The shared loader, configuration upgrade, status, logging, diagnostics and
verification are integrated. FM6 does not use FH2/FM5 game-specific media
mounts, plugins, save fixes, entitlement changes or controller bindings.
The PR's experimental UI probe is omitted.

For offline tests build with --test and run
`python tests/test_fm6.py ../.build/fh2-extra-options-test.dll PATH_TO_EXE [HUD_XAML]`.
The optional page is Scenes/WPF/F863_HudOptions.xaml from media/UI.zip.
For live testing open HUD options, adjust each view and blur preset, restart
and confirm persistence. Test split screen and a stock camera with override zero.

[Frontend] AllRimsCategory=1 adds All Rim Styles and Stock Rim Styles to Rim Style. The stock list uses the 623 real car donors in Monument and their original wheel models and AO textures. Set the option to 0 to restore the original categories and diameter restrictions.

## Photo Mode

In gameplay, open Effects and set Driver to Off to hide the driver.
Default restores the original visibility, as does leaving Photo Mode.
The camera can pass through scenery and move beyond the usual height
limits. The ground probe remains active for the altitude display.
Gameplay and showroom Photo Mode allow a field of view from 5 to 120 degrees.

## Local Drivatar liveries

With Drivatar Designs enabled, offline opponents can use matching liveries
from player-1's My Designs library. Under [Experiments], LocalDrivatarLiveries
enables the feature and MaxDrivatarLiveries caps opponents per lineup
(default 5, range 0–16). A zero cap disables the hook. Check LOCAL DESIGNS
in FM6_ExtraOptions.log for matching and application counts.

## Automatic content registration

FM6 registers new media/cars/Name.zip archives as Car entries named Name.
ZIPs below media/tracks/Name/ share one Environment entry named Name, regardless
of ribbon count. Use letters, digits, underscores, spaces or hyphens in names.
The loader matches names case-insensitively and preserves existing catalog entries.

Local additions reuse stock chunk 3239 for cars and Rio
chunks for environments. An explicit media/ContentManifest.xml.patch takes
precedence. Use eo:key="Type,MediaName" on Content. Registration only covers
the install catalog. Supply the required track assets and database records separately.
