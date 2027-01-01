# Load order and caches

Each game owns a folder under `mods/`. Edit its UTF-8 `loadorder.txt` with the game closed. Earlier packages load first. Later replacements take precedence. Prefix an exact folder name with `#` to disable it. New folders are discovered on startup. Keep dependencies above dependents.

Set `DatabaseCache=1` under `[Mods]` for automatic merged database reuse. The database cache is separate from media routing and original game files.

| Profile | Database directory under `mods/Cache/` |
|---|---|
| FH2 | `fh2-db` |
| FH2FF | `fh2ff-db` |
| FM5 | `fm5-db` |
| FM6 | `fm6-db` |
| FH3 | `fh3-db` |

Restart after edits. Compare two consecutive title logs with the same enabled packages. A first merge can be normal. For persistent misses, check package edits, order, base database changes, permissions and merge errors. To isolate database reuse, set `DatabaseCache=0`, restart and restore the setting after testing.

FH3 also verifies its own media mirrors under `Mount/__eo_fh3_media__`. Never edit those files directly. Hard links may point to package originals. Unsupported SQLite entry points leave the in-memory merge active.

[Author a package](modding/README.md) · [Detailed loader rules](MODS.md)
