# Extra Options

Install the Azimuth release beside `azimuth.exe`. Copy `winmm.dll`, the game INIs and the `mods` folder. Keep existing settings when updating. EO fills in missing defaults on startup. Check the active game's `<prefix>_ExtraOptions.log` for startup errors.

| Prefix | Exact package folder under `mods/` | Defaults |
|---|---|---|
| [FH2](fh2/README.md) | Forza Horizon 2 | [INI](../config/FH2_ExtraOptions.ini) |
| [FH2FF](fh2ff/README.md) | Forza Horizon 2 Presents Fast & Furious | [INI](../config/FH2FF_ExtraOptions.ini) |
| [FM5](fm5/README.md) | Forza Motorsport 5 | [INI](../config/FM5_ExtraOptions.ini) |
| [FM6](fm6/README.md) | Forza Motorsport 6 | [INI](../config/FM6_ExtraOptions.ini) |
| [FH3](fh3/README.md) | Forza Horizon 3 | [INI](../config/FH3_ExtraOptions.ini) |

- **Players** · [Weather](common/WEATHER_CONTROL.md) · [Load order and caches](common/Mods-and-Caching.md)
- **Mod authors** · [First package](common/modding/README.md) · [Files and patches](common/modding/assets.md) · [Database and text](common/modding/data.md) · [Plugins](common/modding/plugins.md)
- **Developers** · [Localization](common/LOCALIZATION.md) · [Source map](common/SOURCE_GUIDE.md) · [Build and test](common/BUILD.md) · [Release checks](common/VALIDATION.md) · [Startup profiling](common/BOOT_DIAGNOSTICS.md)

For Wine, use `WINEDLLOVERRIDES="winmm.dll=n,b" %command%`. See [Linux setup](https://github.com/RokkuDayo/ForzaHorizon2_ExtraOptions/pull/35#issuecomment-6233015259).

# AI Usage Disclosure
Codex was used in this project to create the DLL. The actual research was done manually, mostly based on things I already toyed with in the other titles from the series, but I don't yet have the C language knowledge to code something like this fully from scratch (I was initially editing the raw executable). Leaving this here as I believe people have the right to know.
