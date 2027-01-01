# FM5 gamerpic badge

The first badge under Forza Profile > Change Badge > Player Status uses the
local Xbox gamerpic. Select it like any other badge. Existing badges keep
their normal unlock conditions.

## Profile picture

FM5 and FM6 request Windows.Xbox.System.User through each title's activation
factory. They use the first local user's profile and request a 208-pixel
gamerpic with GetGamerPicAsync. Neither game reads launcher profile files.

Azimuth fills a Windows IBuffer before returning the operation. Missing
profiles, empty results and invalid PNG signatures leave the stock list intact.
The adapter writes the returned bytes unchanged to a temporary file with
delete-on-close. Restart the game to refresh the picture.

FM5 mounts a manifest-free volume at
`GAME:\Media\UI\Textures\Data_Bound\Achievement_Badges\Player_Status\`.
The alias `__eo_gamerpic__.swatchbin` resolves to that temporary PNG, including
when mods and media overrides are disabled.

## Database and saves

A connection-local SQLite TEMP view adds the badge after the mod merge.
The source database, merged database cache and existing badge rows remain
unchanged. A collision with an existing badge ID takes priority over the addon.

FM5 player-card snapshots store the equipped badge in a 16-bit field. Badge
ID 64888 (0xfd78) preserves the low word of the original ID 2147483000.
The full ID remains a lookup-only alias for existing profiles. It is neither
a selectable badge nor a title. The details panel receives the literal UI
string "Your gamerpic." because the native reader expects localization keys.

## Testing

Run `python tests/test_gamerpic.py TEST_DLL` to check the shared picture
adapter with a mock user and a Windows buffer. In game, check that the badge
can be equipped and remains visible on the player card after relaunch.
The earlier path-based test `python test_fm5_badge.py TEST_DLL FM5_EXE NEW_SCRATCH`
predates the OS picture adapter.
