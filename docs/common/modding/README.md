# Create an Extra Options mod

Start with one change on one game. Work against a copy of the original asset and keep a backup of the save you use for testing.

See the [sample packages](../../../examples/mods/) and [BRZ wing](../../../examples/carbin/brz-sample-wing/).

## First package

1. Open the folder beside `azimuth.exe`. Under `mods`, use the exact [game folder](../../README.md).
2. Create `my-camera/media`. Copy the game's `media/ThumbnailCamSettings.xml` into it and edit one existing camera value. If your build uses a different path, mirror that path instead.
3. Launch the game and look for `my-camera` in `loadorder.txt` and the title log. View the affected car thumbnail. Disable the folder with `# my-camera`, restart and compare.
4. For distribution, replace the full override with a [patch](assets.md) so other mods can edit the same file.

## Package layout

```text
my-camera/
  mod.json
  database.json
  strings.json
  media/
  plugins/
```

Include only what you use. A loose replacement needs only `media/`. Add a manifest for a stable ID or dependencies. This media-only example requires a package with ID `my-car` earlier in the list.

```json
{"format_version":1,"id":"my-camera","database":null,"dependencies":["my-car"]}
```

Use lowercase ASCII letters, digits and single hyphens in IDs. List dependencies by ID and folders in load order. Omit missing optional files. Use UTF-8 and keep paths relative to the package.

## Choose a method

- [Media, XML and carbin](assets.md) for assets and targeted edits.
- [Databases and localized strings](data.md) for rows, IDs and names.
- [Native plugins](plugins.md) for behavior that data alone cannot express.
- [FH3 conversion](../../fh3/FH3-car-conversion.md) for Horizon 3. Its native mirrors and car ZIP declarations differ from the other loaders. FH2FF's garage does not support an expanded car roster.

## Before publishing

Test the package alone, with its dependencies, twice unchanged and once disabled. Check the log after each restart. Test with another mod editing the same asset. Document the required title, build, dependencies, load order, conflicts and save implications. Ship one package folder, your changes and required credits. Exclude game originals, saves, caches, logs and your personal load order.
