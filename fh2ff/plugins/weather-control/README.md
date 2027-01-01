# FH2FF Weather Control 1.0.9

Extra Options' Weather Control plugin (`fh2/plugins/weather-control`) for Forza Horizon 2 Presents Fast & Furious (the
27 Jul 2015 exe), adapted from *Set Time & Weather FH2* by Pantsedit. GPL-3.0 (see `LICENSE` and `CREDITS.md`).

## Install

Put `FH2FFWeatherControl.dll` in `mods\Forza Horizon 2 Presents Fast & Furious\Weather Control\plugins\` next to
`azimuth.exe` (the mod folder can have any name). Extra Options loads the plugins of the mods enabled in that folder's
`loadorder.txt` once the game has loaded its first menu (`[Mods] Enabled=1` in `FH2FF_ExtraOptions.ini`); a `#` in front
of the mod's line turns it off.

## Use

In free roam, press **Y** in the pause menu (the footer shows the prompt, as in FH2) to open the Weather Control page:

- **Time of Day Lock**: holds the free-roam clock at the Locked Hour.
- **Locked Hour**: 00:00 to 23:45, in 15-minute steps.
- **Weather**: Current (the game's dynamic weather), Sunny, Wet, Rain or Storm. Foggy, Heavy Fog and Foggy Storm are
  offered too when the map's weather preset table has all three (FH2's Storm Island has them; the list is the game's
  own, chosen at run time as in FH2).

Y on the page resets it. As in FH2, Time of Day Lock starts Off and Weather on Current every launch; the Locked Hour is
saved for next time. Races, missions and cutscenes keep their own time and weather. The page is in every language
Extra Options has.

The lock holds a freely running clock by passing zero elapsed time to that clock's update only; native stopped, fixed,
stop-locked clocks and timed transitions keep their own update.

## Settings

`plugins\FH2FFWeatherControl.ini` (FH2's `EO_WeatherControl.ini`; the same keys):

```
[TimeLock]
Hour=12          ; saved by the page: 0-23.99, "18:30", or a preset name
[Presets]
Dawn=5:45        ; optional overrides of the built-in Dawn, Noon, Sunset, Night
[Bindings]
; None, A, B, X, Y, RightStick or View
ChangeTimeXbox=Y
; When Game Party takes Y, use RightStick (click), View, X, A, B or None.
ChangeTimeXboxSecondary=RightStick
; Windows virtual-key code, 0 for none
ChangeTimeKeyboard=0
[Logging]
Enabled=0        ; 1: the plugin's lines go to FH2FF_ExtraOptions.log (FH2 writes its own log file)
```

## Automatic startup recovery

As in FH2: once per launch, after three continuous seconds of ordinary offline free roam with gameplay input and Time
Lock Off, a stopped free-roam clock is set running again (its stopped byte only), and weather left pinned from an
earlier session is released through the game's weather manager. FH2 also switches automatic weather transitions back
on (WeatherManager+0x211); Fast & Furious's weather code uses that flag differently, so that step isn't here.

## How it differs from FH2's

- The page's XAML is compiled into the DLL and handed to the game's XAML loader when it asks for the page's file and
  none was found (the loader's file read, game+0x1714B90, called at game+0x1712C56; the path is matched without
  regard to case, as the game lowercases it). FH2 writes it to the plugin's media folder instead. Fast & Furious's
  Extra Options mounts mods' media folders now too, but the page stays in the DLL, so the plugin needs no media folder.
- The startup recovery check runs from the clock hook (the world update) rather than Extra Options' vehicle callback,
  which Fast & Furious's Extra Options doesn't have; it reads the same conditions from the game.
- FH2's diagnostics collector and offline tests read FH2's addresses, so they aren't here.

## Build

`python build.py <path to zig.exe>` writes `dist/FH2FFWeatherControl.dll` (and `translations.h`, the pages, from
`shared/locales/weather.json` and `weather_page.template.xaml`). It uses only Windows' own DLLs. The main Extra Options build
does not compile it.
