# Database and language edits

Copy the target game's database twice. Edit one copy, keeping the other unchanged. Run these commands from the source root. The first file in each pair is the original.

```text
python tools/mod_diff.py database original.slt edited.slt -o database.json
python tools/mod_diff.py strings diff original/EN.zip edited/EN.zip strings.json --language EN
```

Review the generated operations and target path before moving the JSON files to the package root. Use `database --help` for explicit updates and deletes. Check that the diff contains only intended rows. Keep the game's original database intact.

## IDs and dependencies

Prefer unused IDs. Start with conflict errors. Use `nearest` for supported numeric keys when references can be remapped. Use `last_wins` only for deliberate overrides. Verify the resolved IDs and references in the log. Changing order can change assigned IDs and affect existing saves. Test on a disposable profile.

## Text

Use decimal string keys in the correct table. Set a fallback and include each translation under its game language code. This example illustrates the structure. Replace the sample key with the one referenced by your row.

```json
{
  "format_version": 1,
  "fallback_language": "EN",
  "languages": {
    "EN": {"Data_Car": {"27932": "Example GT"}},
    "BR": {"Data_Car": {"27932": "Exemplo GT"}}
  }
}
```

Test the default language, a translation and a language that relies on fallback. See the [package reference](../MODS.md) and [foreign keys](../DATABASE_FOREIGN_KEYS.md).
