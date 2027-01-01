# Weather Control 1.0.9

Time of Day Lock starts Off and Weather starts on Current (Dynamic) on every launch. Weather presets and the time lock last for the current session. Locked Hour is saved for next time.

The lock holds a freely running clock by passing zero elapsed time to that clock's update only. It does not set the native stopped flag. Native stopped/fixed/stop-locked clocks and timed transitions retain their original update.

Storm Island adds Foggy, Heavy Fog, and Foggy Storm to the Weather row. The same choices are available on the mainland when its active weather preset table contains all three. Travel to a map without those presets and its normal dynamic weather takes over until you return or choose another preset.

## Pause menu shortcut

Edit `plugins/EO_WeatherControl.ini` beside the DLL. Y can also open Game Party online.

```ini
[Bindings]
; Pause menu shortcut: Y, RightStick, View, X, A, B or None. Restart the game to update.
; Y can also open Game Party online. X can return to the garage.
; Native actions still work. Use None for keyboard only.
ChangeTimeXbox=Y
; When Game Party takes Y, use RightStick (click), View, X, A, B or None.
ChangeTimeXboxSecondary=RightStick
; Optional Windows virtual-key code (0 = disabled, 117 = F6).
ChangeTimeKeyboard=0
```

## Automatic startup recovery

Once per launch, the plugin checks the clock after three continuous seconds of ordinary offline free roam with gameplay input enabled and Time Lock Off. It waits through menus, loading, Photo Mode and events. The check also requires an unpaused simulation, positive clock speed, and no native fixed/stop-lock/target flags.

If the clock is stopped at that point, recovery clears its stopped byte and preserves the time and speed. The weather check uses the same free-roam conditions and waits until the prologue is complete and weather scripts are enabled. It restores automatic transitions and releases pinned weather through the native weather manager. Each check runs once per launch. The game can preserve the resumed state during its normal save process.

Recovery runs automatically with either logging setting. Old `[Recovery] ResumeStoppedFreeRoamClock` entries can be removed.

## Read-only diagnosis

With the affected save loaded in offline free roam, run diagnostics/CollectClockState.cmd. Return focus to the game during the five-second lead-in, then remain driving or idle in free roam for 20 seconds. Do not pause or use Photo Mode. The collector reads process memory, plugin settings and existing logs; it never calls game routines, changes memory, edits settings or touches saved games. Its clock-state.json is written beside the script. An optional first argument selects another Azimuth installation path. Python 3 is required.

The isolated regression test covers session-only controls, the native recovery guards, the three-second delay, and one-shot recovery with logging disabled. The affected save still needs an in-game test.
