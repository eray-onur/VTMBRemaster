# Travel

Going between Los Angeles' hubs: the cab driver's world map, the sewers' map, and the loading screen as a level loads. Code: `openbl/game/travel.hpp` (the destinations, the tips), `openbl/game/travel_maps.hpp` (the screen), `ui::LoadingScreen`, `World::request_map_screen` and `World::map_transition`; tests: `tests/test_session.cpp` ("Travel: ..."), `tests/test_travel_maps.cpp`, `tests/test_load_progress.cpp`.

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

<a id="mods"></a>

### With mods

In the original the list is closed on both sides: `vampire.dll` goes over exactly twelve names of flags (`cmp esi, 0xc`), and `client.dll` holds twelve pictures, places and whole commands. Only the server's handler of `worldmap_transition` takes any map. So no mod looked into adds a destination to it (Clan Quest Mod, The Final Nights, Antitribu, the two Preludes and the Unofficial Patch; their `client.dll`s are the original's or differ in up to 28 bytes, none of them in these tables). Mods repaint the pictures. Clan Quest Mod's East L.A. is reached by a reply of the cab driver's and a button in the sewers, with a trigger and a landmark for it in the hubs.

*OpenBL's:* a mod adds places and maps with `openbl/travel.txt` ([MODS.md](../MODS.md#travel)). Where one is played, a pick also works in a map without the `taxi_trigger` or `sewer_map_trigger` (Clan Quest Mod's `el_hub_1`), and arrives at the landmark itself. Without one, such a pick does nothing, as before.

## The loading screen

As a level changes, the server sends `vloadtips "<map>" <G.Story_State> ...` (`0x101c79dd`), and `client.dll`'s `CLoadingDiscPanel` (`0x101670d0`) shows `interface/TipInfoScreen/Background_Default`, a tip in its frame and the loading bar (`LoadingBar_Empty`, `LoadingBar_Full`). The tips are `vdata/system/loadingtips.txt`'s (299): each a `Type` (`Game`, how to play, or `World`, the setting), the `StoryState` it shows at, a `Size` and optionally a `CharTemplate` (`Player_Brujah`); one fitting the story state and the player's clan is picked at random. If no tip fits the story state, the client asks again for state 0 (`0x10151c9e`). Without a `vloadtips`, as at New Game's `map sp_genesisdevice_1` or a save's load, the panel picks for story state −6 and no clan (`0x101674b2`): the one tip of that state, "The World of Darkness…".

The panel's layout (its constructor and its paint, `0x10167460`), for a screen 1024 by 768 and stretched over the window's width and height:

| What | Where |
|---|---|
| `Background_Default`, then `Overlay_Tip` (a `Game` tip) or `Overlay_Info` (a `World` one) | the whole screen, each the whole texture |
| The tip | in a rich text box at 217, 191, 595 by 323: from its top left, 3 pixels in and 2 down, its line breaks kept, a row the font's height and one pixel; `BaseText` (216 222 211). A `Game` tip in `Dlg_Base`, a `World` one in `PercolatorSmall`: the font goes by the `Type`, not the `Size` |
| `LoadingBar_Empty` | from 152 to 869 across, at 650, the same columns of its texture |
| `LoadingBar_Full` | from 190 on, 640 wide when full, cut at the progress |

As the load ends the panel stays a second, then fades out over two, the game running under it (`0x101679c0`). OpenBL draws all this in the same places, with two differences: the bar's height grows with a screen taller than 768 (the original keeps the texture's 64 rows, a thread on a large screen), and the fade starts at once and takes one second. New Game's gives way to the creation's first question with no fade, as in footage.

### The bar

OpenBL's bar follows the load itself (`core::LoadProgress`): New Game, `map`, a save and a level change all say which stage they are at, and each stage has the share of the bar that its time takes. The screen is drawn from inside the load, at most thirty times a second, so the bar moves while the map's textures are read, not only between stages. The program prints each load's stages (`load: 1.04 s: session 0.12, map 0.08, ...`), which is what the shares were set from.

`--loading-screenshot FILE[,PROGRESS]` writes the screen once the bar has got that far (half by default). Other capture runs show no loading screen.
