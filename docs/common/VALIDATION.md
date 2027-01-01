# Release checks

Run [the automated suite](BUILD.md) first. A mapped executable fixture checks data and patch locations. It cannot establish live gameplay behavior.

| Check | Expected result |
|---|---|
| Boot with EO disabled, then enabled | Clean fallback, correct title log and preserved settings |
| Launch twice with the same packages | Identical content and a database cache hit where applicable |
| Change load order, remove one package, restart | Correct winner, no stale files or rows |
| Garage, rims and tuning | Stock and upgraded cars load, prices and unit labels remain correct |
| Race and free roam where available | Launch control, camera, steering, lighting and telemetry behave normally |
| Photo Mode | Open and close Parts repeatedly, cycle grids, take a photo and exit with vehicle state restored |
| Settings and audio | Change a value, restart, verify persistence, mute and restore each sound category |

For FH3, separately check native mounts, ZIP manifest reuse and the database cache on a supported installation. Save the title log, build hash, enabled packages and exact reproduction steps for regressions.
