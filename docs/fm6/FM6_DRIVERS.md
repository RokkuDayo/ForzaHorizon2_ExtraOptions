# FM6 Change Driver mods

Extra Options builds the Change Driver menu at startup from the merged GameDB and active media files. Install each package under `mods/Forza Motorsport 6` and restart the game after changing the mod list.

## Adding a driver

Declare the database patch and media directory in the package's mod.json. Insert a DriverModels row using a free ID from 3 through 255. FM6 passes the ID as a byte. Use a unique MediaName with up to 127 ASCII letters, numbers, spaces, underscores or hyphens. For example, for MediaName `test_driver` the package can contain the following files.

- `media/drivers/test_driver.zip` is required. Use an FM6-compatible archive with driver.modelbin, driver.gr2 and driver.gsf at its root. Detection checks archive presence only.
- [driver.json](../common/DRIVER_NAMES.md) in the mod root supplies localized names. Missing translations fall back to EN, then the exact database MediaName.
- `media/ui/textures/Data_Bound/MainMenu/DriverSelect_test_driver.swatchbin` is an optional PNG portrait with a suggested size of 546 by 650 pixels. A .png extension also works. Without a portrait the menu uses the male tile image.

The Stig package uses FM6's built-in row and archive. Its driver.json entry opts that reserved driver into the menu. Disabling the package removes the tile without changing GameDB.

## Selection and fallback

The game retains a stock profile choice. Custom selections use the male profile as a fallback and store the MediaName in [In-game] PlayerCharacter in FM6_ExtraOptions.ini. Selecting either stock tile clears this override. If the selected package is missing, the game uses its stock choice. Re-enabling the package restores the custom choice unless another selection was saved.

The override applies to primary player configuration. It does not add separate cinematic models or change AI assignments.
