# Native Video and HUD settings

## FH2 headlight shadows

Video > Night Shadows defaults to On. The in-game INI key is
`HeadlightShadows`. Switching it off stops Extra Options from requesting
spotlight maps on the next scene update. The headlight hotkey and sun shadows
remain independent. Change **Real-time Shadows** separately for sunlight.

The player renderer supplies light handles for HeadlightAmount (13) and
HighBeamAmount (17). On full scenes where FH2 would skip spotlight shadows,
the mod requests the native depth array, pairs up to four active projectors
with its slices during Forward+ upload, and queues each view using FH2's
light transform and projection. The native draw loop tests the first queued
view. The pixel shader compares projected depth against the corresponding
slice of t101. The native request is four 1024 x 1024 D16 slices (8 MiB of
raw depth data). The mod does not read Azimuth quality presets. Vehicle and prop shadows work in game. Some foliage still does not cast headlight shadows.

## Menu integration

[Localization](../common/LOCALIZATION.md) covers shared labels and language fallback. The XAML adapter keeps native controls and inserts Photo Mode Samples immediately above Real-time Shadows.

| Menu | XAML class | Native registration / registry | Reset implementation / slot |
| --- | --- | --- | --- |
| Video | ForzaUI.A_VideoOptions | 0xeca710 / 0x35470d0 | 0xebf060 / 0x2e60900 |
| HUD | ForzaUI.A_HudOptions | 0xd453d0 / 0x35235e0 | 0xd33ae0 / 0x2df07c8 |

All addresses are RVAs in the supported FH2 executable. Both classes use the
existing renderer LoadComponent resource call at 0x16ebb37, redirected through
the verified unused thunk at 0x13fe354. The original resource getter runs first.
The returned bytes, rather than the URI, identify the menu. Other resources,
changed layouts, allocation failures and already-extended resources keep their
original bytes. A native reference-counted resource owns the replacement buffer.
Its destructor calls the original cleanup and releases that single allocation.

The native integer, float and collection descriptor factories are 0xed81f0,
0xed6e90 and 0xed77d0. Property registration uses 0x155ee30, change notification
uses 0xcf9c60, boxing uses 0x4702d0 / 0x3f5990. The game creates descriptors and choice collections once per image. Native strings are made by 0x13fe8e0 and inserted by 0xb52170.

The original page reset runs first. Mod reset changes only that page's values
and notifies the matching bindings.

Generated resources include exactly one UTF-8 byte-order mark. The native XML
reader at 0x15581c0 sets its UTF-8 flag only when that mark is present; without
it, 0x152f960 widens each byte and corrupts non-ASCII text. Attributes are XML
escaped. Choices are native UTF-16 strings. All sixteen locales are tested
through the game's character reader, including Portuguese accents and CJK.

## Saved choices

The game stores menu values under `[In-game]` and garage favorites under `[Favorites]`. FOV uses half degrees. Favorites use `Favorite.<profile>.<garage ID>=<model ID>`. `FavoritesVersion=1` also records an
empty list, so removing the last favorite survives a restart.
