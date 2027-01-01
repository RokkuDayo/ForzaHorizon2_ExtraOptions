# Festival startup

Spawn Location applies on restart. Festival Site uses the active map's hub
after its opening experience. Car Meet Entrance only bypasses mainland
car-meet boot. Default retains both native boot paths.

## Inspected native path

The supported FH2 image is the build recorded in `fh2/patches.json`. Addresses below
are RVAs relative to its loaded image, not absolute addresses.

`DetermineBootType` calls the predicate at `0x87abe0`. Its
`booting_to_island` property selects separate mainland and island branches.
Both read the `boottocarmeet` startup option at configuration offset `0x2e94`.
The mainland conditional branch at `0x87ac66` is changed from `74 18` to
`eb 18`, returning false for mainland car-meet boot. Festival Site alone also changes the island
branch at 0x87ac30 from 74 4e to eb 4e. The outer boot logic
still prioritizes the initial experience and special boot modes.

Skipping car-meet boot alone is insufficient: the free-roam startup restores
the saved car position. The shared CXML4Resource parser hook therefore edits
only the placement node inside `free_roam_start.xml`'s `cold_boot` state. It
leaves the preceding `setup_free_roam_offline` and subsequent streaming wait,
world finalization, input setup and camera handling in their original order.

The added nodes use existing states to select the active track and check
`global.is_ie_complete`. Mainland saves with a completed opening experience
use `global.place_player_car_at_route_locator`, resolving
`festival_locator_garage_exit` from `track_route/route`. This is the actual
named locator in `Tracks/Anthem/trackroutes/Route0.nt`, and it is referenced by
the festival garage exit entity. `fast_travel_festival`, used in 0.2.39, does
not exist in that route file; the map entity instead supplies a fallback
position. A route-locator lookup of that name leaves the car unmoved.
Storm Island checks island_ie.is_island_ie_complete and uses the hub fast-travel
locator destination_car_place_exit_locator_island in Test03 route 0.
Unfinished opening experiences use the original restore point.

No world identifier, save file or fixed world coordinates are overwritten.
Placement runs on the normal loading flow; it adds no thread, timer or hook
descriptor. It shares the existing frontend parser callback.

## Failure and verification

Unexpected or ambiguous cold-boot text is refused. Allocation/parser failures
disable this XML family for the session. The independently requested
car-meet bypass remains enabled.
Garage and race-dialogue changes remain independent. The original parser,
allocation ownership and resource cleanup are retained.

tests/test_fh2_festival.py checks both routes and intro fallbacks.
