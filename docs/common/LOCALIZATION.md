# Translating Extra Options

Edit the UTF-8 [catalogs](../../shared/locales/) for FH2, FH2FF, FM5 and FM6. Use [EN.inl](../../shared/locales/EN.inl) for field order. GB uses English and MX shares the Spanish grid names. Unknown languages fall back to English. FH3 has its own text system.

1. Add a field to [LocalizedText](../../shared/localization.h) and fill it in every catalog. Keep array order and reserved empty slots. Use wide strings for native labels and UTF-8 for XAML.
2. Write natural casing once. Use `localized_upper` or `localized_upper_utf8` at the display site when the menu requires capitals. Preserve symbols like kW. Escape XML when inserting labels into markup.
3. Run `python tests/test_localization.py`, then [build and test](BUILD.md) with `motorsport_samples` and `grid_ports`. Check long labels and non-Latin glyphs in game.

For menu labels, add an entry to [keys.def](../../shared/locales/keys.def) and a matching [UI_key] entry in each catalog. Use `@eo:key@` for natural casing, `@EO:key@` for capitals or `@lo:key@` for lowercase. Finish generated XAML with `localize_markup` or `localize_page` to escape the text and check capacity. Run the `localized_pages` profile to check the FM6 layouts.

Both Weather Control builds read [weather.json](../../shared/locales/weather.json). Keep the prompt, three labels and three descriptions in order. Rebuild both plugins after edits. For package translations see [mod data](modding/data.md) and [driver names](DRIVER_NAMES.md).
