# Localized driver names

FM5, FH2, FH2 Fast & Furious and FM6 read an optional UTF-8 driver.json alongside mod.json in each enabled mod folder. Restart after changing packages. Each key under drivers matches DriverModels.MediaName ignoring ASCII case.

~~~json
{
  "format_version": 1,
  "drivers": {
    "test_driver": {
      "localized_name": {
        "EN": "Test Driver",
        "GB": "Test Driver",
        "FR": "Pilote d’essai"
      }
    },
    "another_driver": {
      "localized_name": { "EN": "Another Driver" }
    }
  }
}
~~~

Use the game's two or three letter string-table codes. The last active mod defining the current language wins. If the current language is missing, the menu uses EN, then the database MediaName. An exact match in any active mod takes priority over an English fallback. Keep names within 127 UTF-8 bytes. The menu may apply uppercase styling.

FM5 and both Horizon titles use the HUD player character selector and save numeric database IDs. ID 0 preserves the game's own choice. The Stig already exists at ID 1, so disabling the name mod leaves stig selectable. A name entry alone does not add a database row or supply model assets.

[FM6 Change Driver](../fm6/FM6_DRIVERS.md) keeps its stock male and female tiles. A valid localized name entry opts the reserved Stig row into the menu. The Stig package also supplies its portrait. Replace legacy .driver files with the JSON above.
