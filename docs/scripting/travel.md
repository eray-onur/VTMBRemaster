# Travel

Going between Los Angeles' hubs: the cab driver's world map, the sewers' map, and the loading screen as a level loads. Code: `openbl/game/travel.hpp` (the destinations, the tips), `ui::TravelMap`, `ui::LoadingScreen`, `World::request_map_screen` and `World::map_transition`; tests: `tests/test_session.cpp` ("Travel: ...").

## The maps

The cab driver's dialogue (`dlg/generic/cabbie.dlg`) runs `npc.WorldMap(G.WorldMap_State)`; the sewers' (`cabbiesewer.dlg`) `__main__.FindPlayer().SewerMap(G.WorldMap_State)`. `vampire.dll`'s `WorldMap` (`0x10199520`) offers a destination for each of twelve variables of `G` that is set (`0x1058f668`): `Santamonica_Open`, `Museum_Open`, `Hollywood_Open`, `Mansion_Open`, `Griffith_Open`, `Giovanni_Open`, `Downtown_Open`, `Dane_Open`, `Chinatown_Open`, `Society_Open`, `Kingsway_Open`, `Ninesintro_Open`, a bit each, and sends the client `showmapscreen <bits>`. The story sets them (the Prince's dialogue opens the museum and the mansion, Gary Chinatown and the Giovanni mansion, Beckett the Society and the Nines' intro, `downtown.py` Downtown, ...). No shipped script sets `Santamonica_Open` or `Dane_Open`, and `G.WorldMap_State` is never set (it is passed and not used): on the Steam data those two are never offered.

`client.dll`'s map screen (`0x10187400`) draws `interface/WorldMap/MapBack` (the top 1024×768 of its texture) and a button for each destination offered, in a 1024×768 layout from two tables (the cab's at `0x102d25d0`, the sewers' at `0x102d24b0`, which differ only in the 609's place): its picture (`interface/WorldMap/<name>` or `interface/SewerMap/<name>`, lit `<name>HL` under the pointer) at its place, the part of its texture its size covers:

| | Destination | Picture | Map | Place (x, y, w, h) |
|---|---|---|---|---|
| 0 | Santa Monica | santamonica | `sm_hub_1` | 264, 526, 171, 171 |
| 1 | the museum | museum | `la_museum_1` | 509, 512, 117, 80 |
| 2 | Hollywood | hollywood | `hw_hub_1` | 481, 314, 171, 171 |
| 3 | the Grout mansion | groutmansion (sewers: grout) | `la_malkavian_1` | 819, 122, 189, 84 |
| 4 | Griffith Park | griffith | `sp_observatory_1` | 595, 226, 156, 81 |
| 5 | the Giovanni mansion | giovanni | `sp_giovanni_1` | 330, 93, 234, 128 |
| 6 | Downtown | downtown | `la_hub_1` | 690, 402, 171, 171 |
| 7 | the Dane | dane | `la_dane_1` | 77, 682, 179, 81 |
| 8 | Chinatown | chinatown | `ch_hub_1` | 804, 226, 171, 171 |
| 9 | the Society of Leopold | society | `sp_soc_1` | 2, 433, 203, 79 |
| 10 | the 609 | 609 | `hw_609_1` | 386, 226, 165, 85 (sewers: 377, 222, 169, 85) |
| 11 | the Nines' intro | downtown | `sp_ninesintro` | 690, 402, 171, 171 |

The map the player is on cannot be picked (`0x10187b20`). A pick runs `worldmap_transition <landmark> <trigger> <map>` (`0x10187150`): `taxi_landmark taxi_trigger` from the cab's, `sewer_map_landmark sewer_map_trigger` from the sewers'. The server's handler (`0x100d3270`) points the map's `trigger_changelevel` of that name at the map and changes level there, at that landmark; every hub has them (`taxi_trigger` and `sewer_map_trigger` with the placeholder maps `taxi` and `sewer_map`, and both landmarks). The original lays the screen out stretched to the window (x by its width / 1024, y by its height / 768); OpenBL scales it by the height and centres it, so the map keeps its shape. Escape closes it.

A level change to `taxi` or `sewer_map` itself (one of those triggers used as a door) brings the map up as the scripts do: OpenBL's, as those are not maps.

## The loading screen

As a level changes, the server sends `vloadtips "<map>" <G.Story_State> ...` (`0x101c79dd`), and `client.dll`'s `CLoadingDiscPanel` (`0x101670d0`) shows `interface/TipInfoScreen/Background_Default`, a tip in its frame and the loading bar (`LoadingBar_Empty`, `LoadingBar_Full`). The tips are `vdata/system/loadingtips.txt`'s (299): each a `Type` (`Game`, how to play, or `World`, the setting), the `StoryState` it shows at, a `Size` and optionally a `CharTemplate` (`Player_Brujah`); one fitting the story state and the player's clan is picked at random. If no tip fits the story state, the client asks again for state 0 (`0x10151c9e`). Without a `vloadtips`, as at New Game's `map sp_genesisdevice_1`, the panel picks for story state −6 and no clan (`0x101674b2`): the one tip of that state, "The World of Darkness…". OpenBL frames `Game` tips in `Overlay_Tip` (a lightbulb) and `World` ones in `Overlay_Info`, the text in the frame's panel, Small tips in a larger hand than Large ones; these places and sizes are OpenBL's, from the art, not measured against the original. It shows for one frame before the next map loads (the load is not spread over frames), the bar half full.
