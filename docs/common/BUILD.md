# Build and verify

Run from the source root on Windows with Python 3.10+ and Zig 0.15.2. Replace `zig.exe` with the compiler path. The DLL build needs no game files.

```powershell
python build.py zig.exe --azimuth --fh2ff --fm5 --fm6 --fh3
python build.py zig.exe --azimuth --fh2ff --fm5 --fm6 --fh3 --test --output ../.build/test.dll
python tests/test_localization.py
python tests/run_profiles.py ../.build/test.dll E:/Games
```

Add `--runtime-diagnostics` to trace ZIP mounts, FH2 car lookups and audio banks, Motorsport Autodrive and FM6 resource misses. It also installs three FH2 audio probes. This is independent of `--boot-diagnostics`. Both are off by default.

For Garage Revving, Forzavista and both Weather Control plugins, pass `--runtime-diagnostics` after the Zig path in each plugin build. Existing logging preferences still apply.

The first command writes `../azimuth/winmm.dll`. FH2 is always included. Omit optional profile switches to narrow the build. Omitting `--azimuth` builds the separate FH2 Mezcal target. Use `--rebuild` after toolchain changes and separate `--build-dir` paths for simultaneous builds.

The profile runner uses the four FH2, FH2FF, FM5 and FM6 game directories under the supplied root, each with a `Mount` directory. The FM6 mods test also needs `Azimuth/mods/Forza Motorsport 6/Extra Options - Cut Rims Restored`. Pass test names such as `grid_ports fm6_parts` after the root to select cases. Storm Island adds the festival routing check when its route file is present. Use individual test scripts for isolated fixtures. Compile and run the two standalone C tests in `tests/` separately with `zig cc`.

Build each bundled plugin separately with `python <plugin-folder>/build.py zig.exe`. See [release workflow](../../.github/workflows/build.yml) for packaging. Never ship a test DLL. Keep licenses and credits with the release.

For final checks, follow [validation](VALIDATION.md).
