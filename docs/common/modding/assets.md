# Media and patch files

Mirror the virtual path under the package's `media/`. An entry `Scenes/Example.xaml` inside `media/UI.zip` becomes `media/UI/Scenes/Example.xaml`. Keep the original spelling. Test the title's native lookup before relying on a new filename. Some lists come from database rows or archive manifests.

## XML

Run from the source root with Python 3.10 or later. Create destination directories first.

```text
python tools/mod_diff.py xml original/ThumbnailCamSettings.xml edited/ThumbnailCamSettings.xml my-camera/media/ThumbnailCamSettings.xml.patch
```

Leave the patch loose. A full replacement resets the base for subsequent edits. Check for ambiguous matches and higher-priority overrides if a change disappears. See [XML rules](../XML_PATCHES.md) for keys and supported operations.

## Carbin

```text
python tools/mod_diff.py carbin diff stock.carbin edited.carbin my-kit/media/cars/SUB_BRZ_13/SUB_BRZ_13.carbin.json
python tools/mod_diff.py carbin apply stock.carbin my-kit/media/cars/SUB_BRZ_13/SUB_BRZ_13.carbin.json preview.carbin
```

Use the target game's car name and model version. Check the preview, include any new referenced assets and add matching [database rows](data.md) for selectable parts. Test stock and upgraded cars in the garage and on track. See [record reference](../CARBIN.md).
