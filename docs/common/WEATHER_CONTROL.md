# Weather Control for FH2 and FH2FF

Install the matching Weather Control package under the [game folder](../README.md). Remove older TimeLock plugins before enabling it. In free roam, pause and press **Y** for Change time. Event settings take precedence.

Locked Hour advances in 15-minute steps and persists between sessions. Time of Day Lock starts off. Weather starts at Current, which restores dynamic weather.

Edit `[Bindings]` in `EO_WeatherControl.ini` (FH2) or `FH2FFWeatherControl.ini` (FH2FF) beside the plugin DLL, then restart.

| Key | Default | Purpose |
|---|---|---|
| ChangeTimeXbox | Y | Pause shortcut |
| ChangeTimeXboxSecondary | RightStick | Alternate shortcut when Game Party uses Y |
| ChangeTimeKeyboard | 0 | Optional Windows virtual key, e.g. 117 for F6 |

Controller values are Y, RightStick, View, X, A, B and None. Native actions still work, so avoid assigning a button that already has a prompt.
