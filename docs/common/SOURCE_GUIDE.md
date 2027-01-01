# Source map

Start with [build.py](../../build.py) for profile selection and [Azimuth dispatch](../../shared/adapters/azimuth.c) for runtime selection.

| Directory | Entry or responsibility |
|---|---|
| [fh2](../../fh2) | `runtime.c`, patch engine, Horizon UI and world features |
| [fh2ff](../../fh2ff) | `fh2ff.c`, feature registration and title-specific bindings |
| [fm5](../../fm5) | `fm5.c`, compiled modules and UI templates |
| [fm6](../../fm6) | `fm6.c` with included feature implementations, plus `mods.c` |
| [fh3](../../fh3) | `fh3.c`, native media mirrors and package translation |
| [shared](../../shared) | Common loader, SQLite, settings, logging and feature algorithms |
| [config](../../config) | Default INIs embedded by the build |
| [tests](../../tests) | Windows fixtures and independent C checks |

## Where to make changes

Keep title-specific addresses, calling conventions and UI layouts with their game. Put reusable functions with explicit parameters in shared modules. Use an included implementation when the same logic must bind to private types or callbacks, as in `rim_query.inl` and `horizon_drift_vehicle.inl`. Weather Control shares configuration, compatibility helpers and entry hooks under `shared/weather-control/`.

Internal filenames use the feature name under the title directory. Keep game prefixes on exported symbols and public plugin headers. FH3 keeps its existing file layout. Include from the source root and register new translation units in `build.py`. Object names include the directory to avoid collisions.

Edit `fh2/patches.json` and regenerate with `generate_data.py`. Edit XAML and translation sources instead of generated arrays. Apply the repository [format rules](../../.clang-format) to handwritten C. Keep native data and generated output separate from formatting changes.

## Workflow

1. Find the owning profile in the [source map](SOURCE_GUIDE.md).
2. Check the equivalent features in other titles before adding a new implementation.
3. Keep executable checks and unmodified fallbacks in the title adapter. Test the shared behavior and every affected adapter.
4. [Build](BUILD.md) a test DLL and run the relevant fixtures. Use [boot diagnostics](BOOT_DIAGNOSTICS.md) for startup performance.
5. Run the [release checks](VALIDATION.md) with a production build.

The source root contains the five game directories, `shared/`, `config/`, `docs/`, `tools/`, `examples/`, `tests/` and the release files. The default build places intermediates in `../.build/` and the Azimuth DLL in `../azimuth/`. Installed packages live beside Azimuth under `mods/<game>/`. Keep personal settings, saves, extracted assets and generated caches outside source control.

See [localization](LOCALIZATION.md).
