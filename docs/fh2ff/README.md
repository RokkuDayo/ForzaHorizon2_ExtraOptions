# Forza Horizon 2 Presents Fast & Furious on Azimuth

Build with `--azimuth --fh2ff` (combinable with `--fm5`, `--fm6` and `--fh3`). The adapter reads the launched package's Title ID;
only `5A9771A4` reaches the Fast & Furious profile (`fh2ff/`), which verifies the 27 Jul 2015 `forza_durango_release_final.exe`
(TimeDateStamp `0x55B62FDE`, SizeOfImage `0x3A89000`) before it changes anything. It never enters FH2's runtime, settings
or save adapter. Settings are in `FH2FF_ExtraOptions.ini` (created automatically beside Azimuth on first launch); the
log is `FH2FF_ExtraOptions.log`. As in FH2, most of them are also rows in the game's own Settings pages (see below).

Fast & Furious is a build of the same game as Forza Horizon 2, four months older, so most of FH2's code is there at other
addresses. Each feature is its FH2 counterpart with Fast & Furious's addresses; before it hooks or patches anything it checks
the game's bytes, and a feature that finds other code stays off and says so in the log.

Menu keys without a section belong to `[In-game]`. As in FH2, FOV uses half degrees (97 means 48.5°). The first launch imports older per-feature menu values. Once saved, the managed section takes precedence.

| Feature | `FH2FF_ExtraOptions.ini` |
|---|---|
| Skip the startup disclaimer and intro videos | `[Frontend] SkipIntro=1` |
| Minimap follows the camera | `MinimapOrientation=1` |
| FOV for the chase, far chase, driver, hood and bumper cameras | `FOVChase, FOVFarChase, FOVDriver, FOVHood, FOVBumper` |
| Drift camera | `DriftMode=1`, sliders |
| Skill counter shake, speed zone vignette, vignette off | `SkillCounterShake, SpeedZoneVignette, VignetteEffect` |
| Smooth sun shadows | `RealtimeShadows=0` (0 Default, 1 Off, 2 On) |
| Photo Mode samples, full picture kept while saving | `PhotoSamplesPreset` |
| The Stig drives your car | `PlayerCharacter=0` |
| Multiplayer / user-content privileges | `[Compatibility] DisableParentalLocks=0` |
| Photo Mode: unrestricted camera, Effects controls for driver visibility, headlights, custom time, hour and weather | `[PhotoMode]` |
| Spring rates in N/mm, lb/in or kgf/mm where displayed | `SpringUnits=0` (game default) |
| Power in hp, PS or kW | `PowerUnits=0` |
| Master volume, checkpoint sound toggle (default on), audio sliders silent at 0 | `MasterVolume` |
| Nitrous in free roam, with a refilling tank | `NitrousOn, NitrousRefill` |
| Return to garage (X in free roam after the Fast & Furious garage introduction) | `[ReturnGarage] On=1` |
| Photo Mode in the garage (View) | `[GaragePhoto] On=1` |
| Loose files in mediaoverride / mediapc, mods' media folders (see Media) | `[Files] EnableMediaOverrides=1` |

Not in this game, so not here: the upgrade shop, the Autoshow, festivals and Storm Island, DLC and Marketplace unlocks,
clubs and rivals, tuning and VIP.

Photo Mode Samples preserves the launcher density on Default. An explicit preset overrides the stock density and known Azimuth densities (587 and 1170) on restart. Unknown overrides are preserved.

Night Shadows defaults to On and uses the player's headlights to cast shadows from other cars and selected world geometry.
Launch Control defaults to Off. Enable it in Difficulty settings for automatic race starts. In free roam, hold the handbrake
and throttle at a standstill, then release the handbrake. The optional LaunchControlXbox and LaunchControlKeyboard
bindings provide an additional hold input. Set RPM under [LaunchControl] to 20–95 percent of redline (default 60).
The shared FH2 regulator tapers wheelspin control over the first 2.5 seconds or up to 22 m/s.

The [Bindings] section uses FH2's button combinations and keyboard names. ShowroomPhoto (View),
ReturnToGarage (X) and LaunchControl (None) each accept Xbox and Keyboard suffixes. For example, set
ReturnToGarageXbox=LB+X and ReturnToGarageKeyboard=F6. None disables one input. Restart after editing.
The native View and X hints are only installed for the default buttons. Avoid combinations that conflict
with existing game or plugin actions. The feature switches still apply.

Photo Mode changes are temporary and reset when the scene closes.

Headlights default to Right Stick click or F3. Tap D-pad Up for Photo Mode or hold it for hazards.
Tap D-pad Left or Right for the radio or hold for turn signals. Controls can reverse each pair.
Headlights, Hazards, PhotoMode, SignalLeft and SignalRight each support Xbox and Keyboard bindings.

## In-game settings

As in FH2, Extra Options adds rows to the game's own Settings pages (Pause > Settings), in every language FH2 has:

| Page | Rows |
|---|---|
| Video | Night Shadows, Real-time Shadows, Photo Mode Samples (the last two take effect when the game next starts) |
| Difficulty | Launch Control, Open World Nitrous (Off by default), Open World Nitrous Refill |
| HUD | Power Units and Spring Units (after Units), Drift Camera and its six sliders, the five FOVs, Minimap Orientation, Skill Counter Shake, Vignette Effect, Speed Zone Vignette, Player Character |
| Audio | Master Volume and automatic muting at zero |
| Controls | Switch Hazards / Photo Mode and Switch Radio / Turn Signals |

A change applies at once and is written to `FH2FF_ExtraOptions.ini`; each page's Y (Reset to default) resets its rows too.
Fast & Furious's Video and HUD pages are FH2's byte for byte (Audio has no Radio DJ row), so the rows and their markup are
FH2's. The pages' XAML is edited as the game loads it (the renderer's LoadComponent resource call, game+0x1712D47), and the
rows bind to properties registered on the pages' types (Video game+0xEE4CA0 / registry 0x35ADF70, HUD 0xD57630 /
0x358C4B0, Audio 0xCA5F70 / 0x357A460, Difficulty 0xCA59D0 / 0x3579F50).

## Forzavista (a mod)

Forzavista is a mod of its own, not part of Extra Options: `fh2ff/plugins/forzavista` (Furious Garage's port, MIT
licensed; see its README). Y on the garage's car (the page with Get In Car) walks round it with Furious Garage's pins:
open its doors, bonnet, boot and spoiler, switch its headlights (by day too), and sit in the driver's seat to start the
engine, rev it, switch the wipers, headlights and hazards, read its digital dash and take a photo (View). The car
viewed is drawn with its showroom (Autovista) models while Forzavista is up. It's installed
as `mods\Forza Horizon 2 Presents Fast & Furious\Forzavista\` (`plugins\FH2FFForzavista.dll` and its pin pictures in
`media\UI\Textures\Forzavista`), loaded and mounted like any mod, and turned off with a `#` in `loadorder.txt`.

Extra Options' side is one small API for it, exported by `winmm.dll` (`garage_photo.c`):
`int FH2FFGaragePhotoStart(void *page)` starts the garage's Photo Mode from the InWorldCarSelectConfirm page (1 if it's
on its way), `int FH2FFGaragePhotoActive(void)` says whether it's on. A mod finds them with `GetProcAddress`.

## Mods

Mods go in `mods\Forza Horizon 2 Presents Fast & Furious\<ModName>` next to `azimuth.exe` and are loaded by FH2's mod
loader (see [MODS.md](../common/MODS.md)). `loadorder.txt` in that folder is created and kept up to date on startup: new folders
are added at the end, missing ones are removed, and a line starting with `#` disables that mod. `[Mods] Enabled=0`
turns the loader off. Add-on cars aren't supported, as Fast & Furious has no car buying.

A mod's data works as in FH2 (`fh2ff/mods.c`, the shared loader's code at Fast & Furious's sites):

- `database.json`: merged into the game's database as it opens, each mod one transaction on an in-memory copy (the
  original `media/stripped/gamedbRC.slt` is never written); a mod that fails is rolled back with its media, strings and
  plugins, and the mods that depend on it. The game's database factory (`game+0x10B4880`, FH2 `0x108E900`) is called at
  `game+0xF8B742` (FH2 `0xF65322`); its SQLite open (`game+0x7D6C0`, called at `game+0x10B90AE`, FH2 `0x109312E`) hands
  the new connection to the merge. SQLite is at FH2's addresses (the same library, linked first). The merged database
  is cached in `mods\Cache\fh2ff-db` and reused while the mods and the game's database are unchanged
  (`[Mods] DatabaseCache=1`; 0 rebuilds it each start).
- `strings.json`: each string table the game reads (`game+0x126CF10`, FH2 `0x1246F30`, called at `game+0x126B411`, FH2
  `0x1245441`) gets the mods' entries, and the tables already loaded are refreshed after the database merge (the
  string manager `game+0x36CC1B0`, table ids `0x1263930`, allocation `0x10B62A0`, free `0x102EF90` / `0x1285570`).
- `mod.json` dependencies: the shared loader's, unchanged. A mod waits for the mods it depends on, including a
  database mod's merge.
- Plugins' callbacks: `FH2PluginVehicleUpdate` from the cars' update (ForzaCar's slot `game+0x2C9CAB0`, FH2
  `0x2C5CC00`) for the player's car, with this game's pad (the controller manager `0x36C6FD8`, the slot in use
  `+0xB8A8`, its buttons `+0xC0`); `input_enabled` as FH2's (a pad, the game's window in front, the input context's
  gameplay permission, a driving presentation); `flash` returns 0 (no flash here). `FH2PluginDatabaseUpdate` comes
  with the first vehicle update after the database is ready (plugins load at the first UI page, after it), with or
  without database mods.

A mod's `plugins\*.dll` are loaded by the same code as FH2's plugins (`FH2PluginInitialize`, the same context, with
Fast & Furious's image size), when the game loads its first UI page: a plugin calling into the game's UI code needs it
set up, and loading them as Extra Options starts crashed the game. Two plugins are in this repository, each built
separately (see their READMEs): `fh2ff/plugins/weather-control` (Y in the free-roam pause menu: time of day lock and
weather, GPL-3.0) and `fh2ff/plugins/forzavista` (above, MIT).

## Media

`fh2ff/media.c`, as FH2's media overrides: loose files in `Mount\mediaoverride` and `Mount\mediapc` stand for the
game's own (`mediaoverride\UI\Scenes\X.xaml` for `media\UI.zip`'s `Scenes\X.xaml`; `[Files] EnableMediaOverrides=1`),
then each enabled mod's `media` folder (later `loadorder.txt` entries win), then the game's. Each is one of the game's folder volumes mounted over `game:\media\` by the file system's own mount (no
hash-manifest check) when the game first looks a file up; restart the game after adding files.

Priorities (the file system sorts its volumes by them, highest first, as unsigned numbers):

| Volume | Priority |
|---|---|
| Mod Platform: its layer / car packs / mediaoverride / mediapc | `0x7FFFFFFE` / `0x7FFFFFF0` down / `0x7FFFFF00` / `0x7FFFFEFF` (without its layer: mediaoverride `0x7FFFFFFE`, mediapc `0x7FFFFFFD`) |
| mediaoverride | `0x7FFFFE00` |
| mediapc | `0x7FFFFDFF` |
| patched carbins (`game:\__fh2ff_carbin__\`) | `0x7FFFFDFE` |
| mod *n*'s loose files (0 the first line of `loadorder.txt`) | `0x70000001 + 2n` |
| mod *n*'s zips | `0x70000000 + 2n` |
| the game's own volumes | small numbers (5 to 150 where its mount's priority is a constant) |

The Mod Platform (DWrite.dll) mounts mediaoverride, mediapc, its layer and its car packs in Fast & Furious itself, and it
takes the file system's lookup (`CFileSys` vtable `+0x210`, `game+0x2EB7208`) when the game is mapped only if the slot,
the lookup's code (`0x121A7A0`), operator new (`0x3286D0`), the folder volume's constructor (`0x1206420`) and the
folder volume's vtable (`0x2EF3C38`) are the game's own. Extra Options changes none of them: it takes the moment of the
first lookup from the file system's other lookups (13 `CFileSys` vtable slots, `+0x38` to `+0x1A0`: a thunk that mounts
once, then goes straight on), and its volumes have their own copy of the folder volume's vtable. Every Extra Options
volume is below every platform volume, so the platform's order stays as it is, and a second mediaoverride below the
platform's is the same folder; the mount refuses only the same volume twice (`0x121CFD0`).

Mods' folders are outside `Mount`, which the game can't read (Azimuth's file functions take `game:\` paths), so as
in FM5 each is mounted as a `game:\` name that isn't on disk (`game:\__fh2ff_mods__\NNN\`) and the game's imports a folder volume reads with (`GetFileAttributesExA` `0x1DF7F18`,
`FindFirstFileExA` `0x1DF8128`, `CreateFile2` `0x1DF8150`, `CreateFileA` `0x1DF81B0`, FMOD's banks) map those names to
the real folders; every other path goes on to Azimuth. A mod's folder is indexed when it is mounted, so a file it
doesn't have never reaches the disk. Mods' files are read only, and a folder listing finds nothing in them (as in FH2).

As in FH2 ([MODS.md](../common/MODS.md), [CARBIN.md](../common/CARBIN.md)), also:

- **Zips.** A `.zip` anywhere in a mod's `media` folder is mounted with the game's own zip volume (`0x1205C20`, FH2
  `0x11DFDA0`; `shared/addon_archives.c`), no `zipmanifest.xml` needed: `media\UI\Textures\Data_Bound\ControllerIcons.zip`
  stands for `game:\media\UI\Textures\Data_Bound\ControllerIcons\`, just below the same mod's loose files. A mod with
  a database has its zips mounted once its database is merged. As in FH2 (the same code), a mod zip with the same path
  and name as one of the game's (`media\UI\Textures\Data_Bound\ControllerIcons.zip`) takes that game zip's place as
  a whole: the game's other members aren't found. To change some of a game zip's files, use loose files in its
  folder (`media\UI\Textures\Data_Bound\ControllerIcons\Controller_A.swatchbin`) or a zip one folder up
  (`media\UI\Textures.zip` with `Data_Bound/ControllerIcons/Controller_A.swatchbin` in it).
- **Videos.** The Bink video system's open (`BinkVideoSystem` vtable `+0x8`, slot `0x2EF0968`, `0x11C5EC0`; FH2
  `0x2EA8650`, `0x11A0710`) is given `mediaoverride`'s, `mediapc`'s or the last mod's file of the same name instead:
  `mods\...\<Mod>\media\UI\Videos\press_start.bk2` for the title screen's.
- **Carbin patches.** A mod's `media\cars\<Car>\<Car>.carbin.json` (`fh2-carbin-patch`, made with
  `tools/mod_diff.py carbin diff`) is applied to the carbin the game would read without it: the car's own zip, or a
  later mod's complete carbin (which replaces earlier mods' patches). The patched copy is written to
  `mods\Cache\fh2ff-carbins` (temporary files deleted after the last handle closes) and read from a volume just below mediapc, whose "does a file
  exist" builds it the first time the game asks (under the file system's lock, reading the volume list at `+0x30`).
  `MODS CARBIN:` lines in the log say what was applied or why not. As in FH2, our volumes pass full
  `game:\media\` paths (a car's models, asked of the volume its carbin came from) to the whole file system.

A mod's pictures are read from its media folder as the game's own: Forzavista's pins, for one, are
`mods\...\Forzavista\media\UI\Textures\Forzavista\pin_<name>.swatchbin`, which its XAML names
`/ForzaUI;component/Textures/Forzavista/pin_<name>.png` (the game reads `game:\media\UI\Textures\Forzavista\pin_<name>.swatchbin`).

FH2's addresses for the same code (24 Nov 2015 exe): operator new `0x3229C0`, folder volume constructor `0x11E05A0`,
its vtable `0x2EAB910`, `CFileSys` vtable `0x2E6ED18` (mount `+0x1E8` `0x11F82B0`, sort `+0x1F8` `0x12039D0`), imports
`0x1DD0F28`, `0x1DD1120`, `0x1DD1148`, `0x1DD11B0`.

## Hooks

`fh2ff/hook.c` replaces the instructions at a site with a jump to a stub near the image that saves the registers and calls the
feature (`fh2ff_hook_instruction`), redirects a `call` (`fh2ff_hook_call`), swaps a vtable slot (`fh2ff_hook_pointer`) or patches bytes
(`fh2ff_patch_bytes`). They are installed once at start and stay in.
