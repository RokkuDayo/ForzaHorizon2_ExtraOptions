![Key art](https://i.imgur.com/v3tGOl7.png)

<div align="center">
A quality-of-life mod for the Forza titles released on the Xbox One.
</div>

## Intro

Extra Options implements several quality-of-life features and tweaks to all 5 Forza titles currently available for play under the [Azimuth](https://almost-there-games.itch.io/azimuth) translation layer. The main goal with this mod is to enhance the vanilla experience by implementing these changes in a way that doesn't stick out and that feel like they belong in their respective game.

Builds for Mezcal's mod system will be released soon.

## Installation

1. Download the [latest release](https://github.com/RokkuDayo/ForzaHorizon2_ExtraOptions/releases/latest) and close Azimuth.
2. Extract `winmm.dll`, the game INIs, and the `mods` folder and move them beside `azimuth.exe`.
3. Launch Azimuth and your game of choice. Most of the new settings can be changed in the game itself through the vanilla setting menus.

If you're updating, keep your existing INIs and merge the `mods` folders. Extra Options adds missing settings on startup and imports older DAT settings.

**Linux / Wine** · Add `WINEDLLOVERRIDES="winmm.dll=n,b" %command%` to your launch options. [Linux setup guide](https://github.com/RokkuDayo/ForzaHorizon2_ExtraOptions/pull/35#issuecomment-6233015259)

## Features overview

All five games support **mod loading, camera FOV adjustments, drift camera, unrestricted Photo Mode and skipping the intro**. Select a game below for its documentation or expand its section for more details.

| Feature | [FH2](docs/fh2/README.md) | [FH2FF](docs/fh2ff/README.md) | [FH3](docs/fh3/README.md) | [FM5](docs/fm5/README.md) | [FM6](docs/fm6/README.md) |
|---|:---:|:---:|:---:|:---:|:---:|
| Autodrive | ✓ | — | ✓ | ✓ | ✓ |
| Launch Control | ✓ | ✓ | — | ✓ | ✓ |
| Garage favorites and filtering | ✓ | — | — | ✓ | ✓ |
| Jump to manufacturer | ✓ | — | ✓ | ✓ | ✓ |
| Photo Mode grids and sample presets | ✓ | ✓ | — | ✓ | ✓ |
| Movable parts in Photo Mode | ✓ | — | — | ✓ | ✓ |
| Time and weather controls | ✓ | ✓ | — | — | — |
| Custom drivers | ✓ | ✓ | — | ✓ | ✓ |
| Local Drivatar liveries | ✓ | — | — | ✓ | ✓ |
| Independent power and spring units | ✓ | ✓ | — | ✓ | ✓ |

### Shared features

- **Photo Mode (FH2, FH2FF, FM5 and FM6)** · Choose white or black composition grids in Effects, including flipped layouts. Grids hide the focus reticle and camera readouts. Set the sample count in Video settings.
- **Driving** · Adjust Chase, Far Chase, Driver, Hood and Bumper FOV independently. In FH2, FM5 and FM6, tap **D-pad Down** for Autodrive, choose a cinematic camera and set motion blur to Short, Default or Long. Rewind is blocked during Autodrive.
- **Car selection** · In FH2, FM5 and FM6, filter My Cars by Favorites. Jump to a manufacturer, class, division, year or value where available, starting at the highlighted car’s group. Recommended cars also appear under their manufacturers. Hide the Recommended section in HUD settings or jump straight to it.
- **Customization** · FH2, FM5 and FM6 offer 4K liveries, local designs for Drivatars, driver selection, headlight controls and separate categories for stock and aftermarket rims.

## Game-specific features

<details>
<summary><strong>Forza Horizon 2</strong> · Free roam, events, lighting and photography</summary>

- **Free roam** · Change cars anywhere, return to the garage from pause, choose a spawn location and let the minimap follow the camera. Toggle roofs on supported cars, turn signals and hazards.
- **Driving** · Choose when Autodrive is available in Difficulty. Hold **D-pad Down** for telemetry and tap again to close it. Telemetry stays hidden during cinematic Autodrive. Disabling Autodrive restores the original controls.
- **Lighting and photos** · Enable Night Shadows for headlight shadows on cars and scenery, or real-time sun shadows in Video. Adjust time, weather, driver visibility and lights in Photo Mode. Take Promo Quickshots or enter Photo Mode at car meets.
- **Events and content** · Play one-off online races offline, customize showcases and toggle free-roam Drivatars. Show All Events and Return to Garage stay out of road trips and introductory drives. Options include DLC, VIP, Treasure Map and Storm Island cars. The island itself requires the mounted expansion.
- **Garage and Autoshow** · Rev engines during swaps with music and ambient sounds muted. Resize stock rims, improve livery sampling and drive away in a newly purchased car when leaving the Autoshow. The Cars tab sits next to Home.
- **HUD and audio** · Adjust notifications, vignette effects, skill counter shake, checkpoint sounds and dialogue from ANNA, Ashley and Ben.
- **Fixes** · Corrected Storm Island spawns, roof animations, Ferrari California interior geometry and the SRT Viper’s left mirror. Fixed Photo Mode freezes at car meets and slow Effects scrolling.

**Experimental** · Enable all engine swaps, all transmission swaps or aero tuning without Forza Aero parts in the INI. These options are disabled by default and may be unstable.

[Settings](config/FH2_ExtraOptions.ini) · [FH2 wiki](https://github.com/RokkuDayo/ForzaHorizon2_ExtraOptions/wiki/1.1.-Features-%E2%80%90-Forza-Horizon-2)

</details>

<details>
<summary><strong>Forza Horizon 2 Presents Fast &amp; Furious</strong> · Nitrous, Forzavista and garage Photo Mode</summary>

- Use refillable nitrous in free roam. Press **X** to return to the garage after its introduction.
- In the garage, press **Y** for a Forzavista walkaround with interactive parts or **View** for Photo Mode.
- Adjust time, weather, driver visibility and headlights in Photo Mode. Customize minimap behavior, HUD effects, audio, real-time shadows and livery quality.
- The garage does not support addon cars.

[Settings](config/FH2FF_ExtraOptions.ini) · [Forzavista controls](fh2ff/plugins/forzavista/README.md)

</details>

**Both Horizon 2 games** · In free roam, pause and press **Y** to change time and weather. When Game Party uses Y, the shortcut moves to **Right Stick Click**. [Both bindings are configurable](docs/common/WEATHER_CONTROL.md). Video settings show more rows, and navigating Photo Mode Effects plays menu sounds instead of zoom sounds.

<details>
<summary><strong>Forza Horizon 3</strong> · Autoshow, Forzathon and performance monitoring</summary>

- Buy hidden Autoshow cars, including Forzathon prizes. Optionally include Horizon Editions or win them through Wheelspins.
- Unlock Forzathon horns, Horn Accelerator, VIP and Treasure Map.
- Use Autodrive and vehicle controls through ANNA, return to the garage and enable a camera-following minimap.
- Display FPS with optional GPU usage and frame time. The NoPause plugin keeps the game running when its window loses focus. Configure 4K liveries, MSAA and supersampling.
- Mod indexing and caching retain FH3’s native mounting system.

[Settings](config/FH3_ExtraOptions.ini) · [FH3 wiki](https://github.com/RokkuDayo/ForzaHorizon2_ExtraOptions/wiki/1.2.-Features-%E2%80%90-Forza-Horizon-3)

</details>

### Forza Motorsport 5 and 6

Both games offer unlocked menu and replay frame rates, cockpit motion blur, individual audio sliders, offline VIP, gamerpic badges and cosmetic damage reset in Photo Mode. Body kits preview directly on the car. The gearing graph scales correctly outside 1080p, and the included model fixes restore missing ambient occlusion.

<details>
<summary><strong>Forza Motorsport 5</strong> · Profile, presentation and vehicle fixes</summary>

- Access Assists from Forza Profile, sort cars by value and choose the E3 start screen.
- Resize stock rims, restore cut Zender and Lorinser rims and enable enhanced livery MSAA.
- Corrected lighting on several cars, including the Celica SS-II’s taillights, and restored shading on the Supra RZ’s Trial front bumper.

[Settings](config/FM5_ExtraOptions.ini)

</details>

<details>
<summary><strong>Forza Motorsport 6</strong> · Career selectors, rims and Photo Mode</summary>

- Start on Home, open Assists from Options and skip presentation videos. My Designs puts the current car’s designs first.
- Jump through career My Cars and Buy Cars lists without tabs. Changing sort order in the livery selector keeps the active tab visible.
- Browse restored rims by manufacturer and style. Fixed the Lancia 037’s blurred wheel mesh.
- Use the wider Photo Mode FOV range, toggle headlights with **LB** and reset cosmetic damage on the focused car with **RB**. Hiding the UI also hides the logo. Saving a photo preserves the sample count.
- Press **F1** to toggle the driving HUD. Interface volume now controls Accept and Back independently of Forzavista effects and race-end music.

[Settings](config/FM6_ExtraOptions.ini)

</details>

## Mods and troubleshooting

The loader supports up to **1024 mods** per game. It indexes installed mods and caches merged data for faster launches. In one test with a large mod collection, loading with an empty cache dropped from 8 seconds to 1.5 seconds.

- **Install mods** in the [folder for your game](docs/README.md). See [load order and caching](docs/common/Mods-and-Caching.md) for priorities and troubleshooting. Check the game’s `*_ExtraOptions.log` beside Azimuth for startup errors.
- **Removing mods** · If your last car or a fitted part is missing in FH2, FH2FF, FM5 or FM6, Extra Options switches to another car at startup and preserves the original garage entry for reinstallation.
- **Create mods** · Learn how to package [media overrides and XML patches](docs/common/modding/assets.md), [database edits and translations](docs/common/modding/data.md), [localized driver names](docs/common/DRIVER_NAMES.md) and [plugins](docs/common/modding/plugins.md). Loose files are also supported through `mediapc` and `mediaoverride`.

[Mod author guide](docs/common/modding/README.md) · [Build instructions](docs/common/BUILD.md) · [All documentation](docs/README.md)

## Credits

Thanks to @qiangqiang101 for the FH3 port and FH2FF support, @Trinculo54 for help with plugin loading, @byzyn4ik for Promo Quickshot and @pavankumar-dss for Launch Control.

The FM6 integration builds on [Victor Alves’ Forza Motorsport Extra Options](https://github.com/victoralvesf/ForzaMotorsport_ExtraOptions). Keep the [MIT license notice](licenses/LICENSE-Victor.txt) with redistributed builds.

# AI Usage Disclosure
Codex was used in this project to create the DLL. The actual research was done manually, mostly based on things I already toyed with in the other titles from the series, but I don't yet have the C language knowledge to code something like this fully from scratch (I was initially editing the raw executable). Leaving this here as I believe people have the right to know.
