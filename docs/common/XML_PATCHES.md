# XML patches for FH2, FH2FF, FM5 and FM6

Put a UTF-8 patch next to where a full XML override would go. For example, use
`media/ThumbnailCamSettings.xml.patch` or `media/audio/AudioGlobals.xml.patch`.
No manifest key is required. Restart after editing a mod.

## Generate a patch

Drop the original and edited XML files onto **Addon JSON Generator.cmd**.
Confirm the input order. The default output beside the edited file uses the
original filename plus `.patch`. The equivalent command is

```bat
python tools\mod_diff.py xml original\ThumbnailCamSettings.xml edited\ThumbnailCamSettings.xml MyCar\media\ThumbnailCamSettings.xml.patch
```

Keep the car ID from your mod's database.json. EO looks up the final
`Data_Car.Id` for that mod when merging each `Thumb`. Under `nearest`, a
reassigned car keeps its own camera. Under `last_wins`, shared IDs refer to
the same camera and later edits win per attribute. Under `error`, a rejected
package contributes no thumbnail edits. Ordinal -1 remains the default.

## Camera examples

```xml
<Thumbnails xmlns:eo="urn:extra-options">
  <Thumb ordinal="5000" size="big" eo:copyFrom="-1" fov="20.0"/>
  <Thumb ordinal="5000" size="small" eo:copyFrom="-1"/>
  <Thumb ordinal="247" size="big" fov="22.0" eo:op="update"/>
</Thumbnails>
```

The key is `ordinal,size`. A new camera needs posx, posy, posz, facex,
facey, facez, fov and roll. CopyFrom takes a literal donor ordinal in the
current merged document and selects the same size. Explicit values override
the donor. Remapping is specific to the destination Thumb ordinal. It does
not rewrite arbitrary numbers, source XML files or full replacements.

## Audio example

```xml
<AudioGlobals>
  <CarsWithSoftTop>
    <CarWithSoftTop EngineName="MER_SLRSMOSS_09"/>
  </CarsWithSoftTop>
  <CarsWithNoWipers>
    <CarWithNoWipers EngineName="MER_SLRSMOSS_09"/>
  </CarsWithNoWipers>
</AudioGlobals>
```

GlobalEvent uses ReferenceName. Both car lists use EngineName.
A full AudioGlobals.xml still works. This particular file may load before
database validation. Validated manifests awaiting a database merge may
supply it at startup. An already consumed audio configuration cannot be
undone if a package later fails.

## Other XML

Use the original root and hierarchy. Declare `xmlns:eo="urn:extra-options"`
on the root when using directives. Match repeated siblings with `eo:key`
(one or more comma-separated attribute names, no spaces). A tag without a
key must have at most one matching sibling unless appending.

```xml
<Settings xmlns:eo="urn:extra-options">
  <Channels>
    <Channel eo:key="name" name="Music" volume="0.5"/>
    <Channel eo:key="name" name="Old" eo:op="remove"/>
    <Channel eo:key="name" name="New" eo:op="insertAfter" eo:target="Music"/>
  </Channels>
</Settings>
```

| eo:op | Result |
|---|---|
| upsert (default) | Merge supplied attributes, leaf text and children, creating missing nodes |
| append | Always add another node at the end |
| update | Merge an existing match only |
| replace | Substitute a complete element for an existing match |
| remove | Delete the match if present |
| insertBefore / insertAfter | Insert beside an existing sibling of the same tag using literal eo:target values in key order |

The generator handles keyed edits and additions. New elements go at the end.
Use explicit insert directives for order-sensitive changes. Use full overrides
for changes to mixed text, game namespaces, root attribute removal or reordering.
The base may be a loose file, a vanilla ZIP member, or an earlier full mod
override. Use the virtual path and leave the patch loose. For example,
`Mount/media/Camera.zip` containing `321Cams.xml` takes a patch at
`media/Camera/321Cams.xml.patch`. Keep any subfolders inside the ZIP.
A loose base takes precedence over the ZIP. EO looks for the closest archive
first and reads only its directory and the requested member on demand.

Standard single-volume ZIPs with stored or Deflate entries are supported.
Encrypted archives, ZIP64 and central directories over 32 MiB are unsupported.
Inputs and outputs are limited to 16 MiB each. DTDs and external entities are disabled.

EO merges in load order. A complete file starts a new base. A patch in the
same mod applies after that file. Native mediaoverride and mediapc retain
priority. Malformed patches and ambiguous matches are logged and skipped as
a unit. Merged files are generated on demand under mods/Cache/fh2-xml or
mods/Cache/fm5-xml. EO leaves the original files alone.
