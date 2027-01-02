# AI graphs (`.ain`, `.loc`)

NPC navigation graphs, one per map, at `maps/graphs/<map>.ain` (100 files in the Steam release; every one has a matching `.bsp`). Unlike later Source games, Bloodlines stores them as text. Parser and writer: `openbl/formats/ain.hpp` (`parse_ain`, `write_ain`).

## Layout

The file is a stream of whitespace-separated tokens (line endings are `\r\n`). Lines carry no meaning: the writer breaks each node record before its last two numbers and repeats a `Nodes:` label every 32 nodes, which readers skip. `write_ain` writes as the original does: each of the 100 shipped graphs, read and written, is the same file byte for byte (`tests/test_nav_build.cpp`).

```
Version	30
NumHulls:         22
UsedHullBits:     1
ZoneCount:        8
0 2 0 0 26 65 3 7
NumNodes:         102

Nodes:            3790.39,-756.67,-295.00 0.000000 -8.87 0.10 … 2 0 92274690 0 0 0
4 4 4022.39,-716.67,-295.00 …
…
TotalNumLinks      187
0 1 0 1 0 0 …
…
WCLookup:         0 1 2 3 …
```

| Part | Contents |
|---|---|
| `Version` | 30 |
| `NumHulls:` | H, the number of hull sizes (22) |
| `UsedHullBits:` | bit mask of the hulls in use |
| `ZoneCount:` | Z, then Z integers: how many nodes each zone has (below) |
| `NumNodes:` | N, then N node records |
| `TotalNumLinks` | L, then L link records |
| `WCLookup:` | N integers: the editor's id for each node (its entity's `nodeid`; not unique: 2,137 are had by several nodes of one map) |

**Node record** (4 + H + ⌈N/32⌉ + 2 tokens):

| Field | Notes |
|---|---|
| origin | one token, `x,y,z`, two decimals: the node entity's origin |
| yaw | degrees: the entity's `angles`, the second |
| H hull offsets | per hull, where the hull comes to rest under the node, from the node, and a tenth: -8.87 for a node 9 units over its floor (the trace ends 1/32 short). 0.10 for the hulls the graph is not used with. |
| type | 2 (on the ground) for 11,266 nodes; 1 for 35 (Source's deleted node: the builder gave it up); 4 for the 4 `info_node_climb` |
| info | 0 but for the 4 climb nodes (1) |
| ⌈N/32⌉ mask words | signed 32-bit integers forming a bit set with one bit per node. A node never has its own bit set, none set is further than 800 units, and every link's source has its destination's bit: 48,332 bits for 29,075 links. They are the node's neighbours that it has a link with ([How the original builds one](#how-the-original-builds-one)). OpenBL does not read them. |
| zone | index into the zone list: the nodes joined by links of any hull share one, numbered from 4 in the order of their first nodes; a node without links is in zone 1. The list has each zone's node count, zone 1's twice its nodes (so in all 100 graphs; `game::count_nav_zones`). |
| link count | number of links that start or end at this node (always matches the link list) |

**Link record** (3 + H tokens): source node, destination node, flags (0, or 8192 on 1,320 links), then one value per hull: the move types by which that hull can take the link, 0 for none, 1 walked, 2 jumped. The pathfinder takes a link when the NPC's capabilities hold its move type for the NPC's hull (`vampire.dll` `0x102fd658`; the capabilities are `CapabilitiesGet`'s, `0x1026db30`: the NPC's own and its weapon's). No NPC has the jump: `CapabilitiesAdd` (`0x1026dc00`) is never given it (its 62 calls add walk, climb and others), and nothing else sets the capabilities. So every NPC takes the links it walks, and none it could only jump (`game::NavGraph`). The Tzimisce runners (hull 13) are one case ([andrei_blood.md](../scripting/andrei_blood.md#ways)).

Steam release totals: 11,305 nodes and 29,075 links, none longer than 800 units. Some maps have zero nodes.

**The nodes are the map's node entities**, in the map's order, at their origins: the `info_node` classes (`info_node`, `info_node_cover_corner`, `info_node_patrol_point`, `info_node_cover_med`, `info_node_cover_low`, the bosses' `info_node_chang_ledge`, `info_node_bach_teleport_1` and so on), but for `info_node_shoot_at`, `info_node_link` and `info_node_kick_over`; not `info_hint`. So in all 100 maps (`game::nav_nodes`; test: `tests/test_nav_build.cpp`).

**The hulls** are `vampire.dll`'s 22 (its table at `0x1060a750`, each filled by a function from `0x102d4440` on; width, depth, height; the small size it has besides is not listed):

| | | | | | |
| --- | --- | --- | --- | --- | --- |
| 0 `HUMAN_HULL` | 26 × 26 × 72 | 8 `LARGE_HULL` | 80 × 80 × 100 | 16 `MING_XIAO_PATHING_HULL` | 160 × 160 × 120 |
| 1 `HUMAN_PATHING_HULL` | 16 × 16 × 72 | 9 `LARGE_CENTERED_HULL` | 76 × 76 × 76, about its middle | 17 `MING_XIAO_TENTACLE_HULL` | 26 × 26 × 30 |
| 2 `SMALL_CENTERED_HULL` | 40 × 40 × 40, about its middle | 10 `TZIMISCE1_HULL` | 70 × 70 × 100 | 18 `HENGEYOKAI_HULL` | 60 × 60 × 100 |
| 3 `WIDE_HUMAN_HULL` | 35 × 30 × 72 | 11 `TZIMISCE2_HULL` | 50 × 50 × 100 | 19 `RAT_HULL` | 12 × 12 × 10 |
| 4 `TINY_HULL` | 24 × 24 × 24 | 12 `WEREWOLF_HULL` | 80 × 80 × 110 | 20 `MANBAT_HULL` | 80 × 80 × 160 |
| 5 `WIDE_SHORT_HULL` | 70 × 70 × 32 | 13 `TZIMISCERUNNER_HULL` | 24 × 24 × 24 | 21 `SHERIFF_HULL` | 40 × 40 × 100 |
| 6 `WIDE_TALL_HULL` | 50 × 50 × 100 | 14 `GARGOYLE_HULL` | 30 × 30 × 100 | | |
| 7 `TINY_CENTERED_HULL` | 16 × 16 × 8, about its middle | 15 `MING_XIAO_HULL` | 68 × 68 × 120 | | |

The shipped graphs use hulls 0, 7 and 10 to 21 (`UsedHullBits`; 62 of the 100 only hull 0). Code: `game::nav_hulls`.

## How the original builds one

Read in `vampire.dll`; the builder is Source's of 2003 with the game's own numbers.

**A node's neighbours** (`CAI_Node::InitNeighbors`, `0x102fac00`) are the nodes it may be linked to:

1. Those it sees (`InitVisibility`, `0x102fa630`). A line from its place to the other's gets all the way; or one between both places 70 units up; or one from either place 70 units up to the other. The traces stop at solids, windows, grates and monster clip (mask `0x2000b`). A ground node's place is its origin and its offset for hull 2. A node at the very place of another makes that one a deleted node (type 1), unless it is a climb node: the 35 of the shipped graphs.
2. No further than 800 units (2048 for an air node; the maps have none).
3. Not behind a nearer one: of two neighbours whose directions from the node have a dot product of 0.9 or more (within some 26°), the farther is dropped. A climb node is never dropped. The loop goes through the nodes in order, and one already dropped still drops those behind it.

The shipped graphs bear the third rule out: of 105,265 pairs of links from one node, 5 are that close in direction, 4 of them with a climb node.

**The links** (`CAI_Node::InitLinks`, `0x102fb4e0`): each node in turn, to each neighbour it has no link with yet (the other may have made it already: neighbours are not mutual), and for each hull some NPC class of the map uses (`UsedHullBits`). The hull must fit and stand at both nodes (`"Cannot fit at node"`, `"Failed to stand at"`) and walk from the node to the neighbour, each at its place for that hull (`0x102e4f50`; one way only). Then the link has move type 1 for the hull. If not, a jump is tried (2); climb nodes are tried for climbing and air nodes for flying. A link is made if any hull has a move type. For a human's hull another test (`0x102e7e80`) sets the link's flag 8192; what it tests is not read.

A node's mask in the file is its neighbours that it has a link with: every link's source has its destination's bit, and the destination has the source's where the source is its neighbour too.

The game itself can rebuild a graph (`"Node Graph out of Date. Rebuilding..."`, `"Doing partial rebuild of Node Graph..."`, the cvar `ai_norebuildgraph`), as Source does when a map is newer than its graph.

## Rebuilding

*OpenBL's.* A mod that [changes a map's entities](../MODS.md#maps) can add, move or remove node entities, and two mods can both do so to one map, so no shipped graph fits. As the game loads a map that mods patch, it compares the map's node entities with the graph the files have (`game::follow_nav_nodes`); if they are not the same nodes in the same order, or the mods changed what is solid in the map, it makes the graph again and reads that one from then on (`GameFileSystem::set_derived`). A map nobody patches is never looked at.

- **A node that stands as it did** (same place, same editor's number) keeps all it had, and a link between two such nodes is kept as it is, jumps and other hulls' moves included. So what the original's builder found stays.
- **A node that is gone** takes its links with it. A moved node is one gone and one new.
- **A new node** gets its offsets (where each hull in use comes to rest under it), type 2, or 4 for an `info_node_climb`, and its links: from it and from each node within 800 units, to their neighbours by the original's three rules above (`game::nav_neighbours`), where the hull walks from the one to the other (`NavGraph::clear`, below). The new links follow the kept ones in the file.
- **Where the map's solid shape changed** (a mod [moved, removed or added a solid static prop](../MODS.md#static-props); the map file lists the boxes, `BspFile::changed_boxes`), what goes through the place is tried again though its nodes stand as they did. A kept link whose line crosses a changed box (widened by 24 units, and let down by 72: a hull's half width and height) is walked again by each hull that walked it: it loses the hulls that no longer can, and goes when none is left (its jumps and other moves stay as they were). Two kept nodes without a link whose line crosses a changed box are tried as a new node's are. The graph is made again for this even where no node changed, and left alone if nothing through the changed places comes or goes.
- **Zones** are counted again.
- **Not made:** jump links (no NPC of the original's takes one), links of climb nodes, the flag 8192.

Links are tested against the map's brushes, clip brushes and static props, without its entities (`game::NavBuildWorld`): doors and prop entities in the way hide links the shipped graphs have.

**How well it fits the shipped graphs.** `openbl-cli nav check <map>` looks for every link of a map anew and compares. Over the 100 maps (2026-12-28): the neighbours are the original's where checked link by link (`ch_glaze_1`, `la_bradbury_2`, `sm_warehouse_1`: each of their 1,840 shipped walked links is between neighbours here, and every miss is the walk's). The walk is OpenBL's own, not the original's move probe, and is where they differ: for a human's hull 22,733 of the 23,925 shipped walked links are found (95.0%), and 372 are made that the original does not have (103 of them it has as jumps). All hulls together: 38,904 of 40,828 (95.3%). The offsets are the shipped ones for 18,716 of 19,461. Where it misses, a static prop stands in the hull's way here and not in the original's: without the props all of a map's links may be found (`la_bradbury_2`: 310 of 310) but three times as many wrong ones are made, so the props stay. A smaller hull (the table's second size) does not explain it. Open, but for one part of it, the props that are boxes.

**Props that are boxes.** A static prop is solid as a box where its lump says so (solid 2), or says a collision model (6) of a model that has none, which the original makes a box (`CStaticProp`, `engine.dll` `0x200e8234`). The engine's box for such a collideable is a brush whose contents are `CONTENTS_MONSTER` (`CM_InitBoxHull`, `0x2002f943`). So the mask a graph is built with (`MASK_NPCWORLDSTATIC`, `0x2000b`) passes through such a prop, and what an NPC or the player moves with does not: the shipped graphs link straight through them (`hw_hub_1`'s pavement by the bums' fire, nodes at -1904 -1920 and -1888 -1510, through their barrel). Read in the code, not seen running. OpenBL's builder leaves them out too (`contents::SkipBoxProps`, a bit of the mask and not contents; `CollisionWorld::add_hull`'s `box`): until 2026-12-28 it found 38,712 of the 40,828 and made 1,079 the original has not, now 38,904 and 1,080. Its walkers meet them as before; what follows for a way is under [Pathfinding](#pathfinding). Not built: such a prop is the world's box round its drawn bounds in the original, and is one here only where the model has no collision model at all; and a line of sight, whose mask has no `CONTENTS_MONSTER` either, passes through them there and not here.

`openbl-cli nav rebuild <map> [--all] [--out FILE]` writes the graph the game would make (`--all`: every link looked for anew). Code: `src/game/nav_build.cpp`. Tests: `tests/test_nav_build.cpp`.

## `.loc`

`maps/graphs/<map>.loc` holds a single decimal integer followed by a line break. It is the loading bar's total: how many bytes the file system had read when the map last finished loading. The engine reads it as a load begins (`engine.dll` `0x200871d0`), draws the bytes read so far as a share of it (`0x20087110`), and writes the new count back at the end (`0x20087460`). It is neither the BSP's map revision nor a CRC32 of the `.bsp`. A graph out of date with its map is told by the file times of the `.bsp` and the `.ain` (`vampire.dll` `0x102f67a0`).

## Pathfinding

OpenBL's NPCs fighting the player find their way by the graph (code: `game::NavGraph`; test: `tests/test_melee.cpp`, a thug in sm_warehouse_1). Links count for a human when their first hull's value has the walk bit (1), both ways, at their lengths. A way runs from the node nearest the NPC that its hull can walk to in a straight line (of the 12 nearest within 1024 units: the hull swept from floor to floor, from where it rests at the start to the floor under the end, lifted a step (18) or as far as there is room above it, against brushes and props but not NPCs; and a floor under the line every 32 units no more than a step above the last one's, ending on the floor the node stands on. Nodes hover 25 to 40 units above their floors: swept between the points themselves, a hull goes clear through the air up to a mezzanine's node from the floor below it, and a rat climbing to a node meets the low, curving roof of a sewer it walks under; a box can rest on a ledge's corner with a drop under its middle, so the start is where the hull rests, not the floor under its centre) to the one nearest the player likewise, by A*, then to the player. The NPC heads for the way's first node, passing it once within 16 units or once the next is in a straight line; it keeps the way for 5 seconds while it makes progress (looked for again sooner, the nearest start node changes with each step and the NPC turns back and forth), and looks for it again at once when the player has moved 64 units or when it has not moved for 1.5 s, then with the link it was stuck on kept off its ways for 30 s (`NavGraph::Avoid`): the shipped graphs link across edges a human cannot step up (the warehouse's mezzanine, `hull 0` 1 where hull 7 says 2). While it can go straight at the player it does.

**A link through a prop.** A link of the graph that a [prop solid as a box](#rebuilding) stands in the way of, for the NPC's hull, counts as 384 units longer than it is (`NavGraph::kBoxedLink`, `NavGraph::boxed`: the link is not clear for the hull as the world is, and clear without those props; asked once for a hull's size, the first time a way is looked for over the link). So a way round that is not much longer is taken, by people and by rats, and with no other way the link is walked all the same, round the prop by the walker's own means ([the walk](../scripting/scripted_sequences.md#the-walk)). Not asked of the Tzimisce runners' own links. *OpenBL's.* The original's walkers have these links and meet the props too; what its navigator does there was not traced. Hollywood's pedestrians and rats walked into the bums' barrel from both sides, and a rat stood against it for as long as its place lay beyond. Test: "Walkers integration: a link through a prop the graph's builder passes through counts as longer, ..." in `tests/test_places.cpp`.

**Links it cannot walk, found as it comes to them.** At a node (within 24 units of the one it passed), the link on to the next is looked along once: if its hull cannot walk it straight (`NavGraph::clear`) and nothing but the world stops it (a door is opened instead), it is kept off its ways at once, as one it got stuck on, and another way is looked for (up to 4 in one update). *OpenBL's*, after Source's navigator, which marks a link it fails to move along stale at once; not traced in `vampire.dll`. By `sm_warehouse_1`'s stairs the graph links nodes 104 and 105 on the floor (453, 1867 and 278, 1933) straight to 107 on the landing (104, 1778) and 109 halfway up (104, 1840), across the stairs' side; only 105, 106 at their foot (104, 1930), 109 and 107 is walked. Until 2026-12-20 the thug walked into each such link until he was stuck (1.5 s without moving, sliding along the stairs' side to the corner at 147, 1778), three in turn: some 12 s at the stairs, 28 s to reach the player.

**`clear` along stairs and ramps.** Its floor samples (every 32 units) are halved, down to 4 units, where the next floor seems more than a step higher (the sample starts inside what rises) or more than a step lower; only then is it a wall or a drop. Stairs rise more than a step in 32 units (these 13.5 in 20), and a sample started a step over the last floor already under a hollow ramp rising faster (the second flight's clip ramp, 0.9 up for 1 along) fell through to the floor below it. And where the one straight sweep from floor to floor is stopped, the hull is swept again from sample to sample along the floors found: a ramp that starts a way on rises more steeply than that line, which cut into it. Before, both flights were taken for walls. Test: "Melee integration: an NPC finds its way to the player by the node graph" in `tests/test_melee.cpp`, which now asks for the player's floor within 15 s.

The other walkers (interesting places, patrols, zombies, rats, reactions; `game::npc_walk_to`) find a way once and follow it, as Source's navigator keeps its route, and look for it again only when they have none or, a second at most after the last, when the goal has moved 32 units (OpenBL's). Found afresh every second, a way could start each time at the node just behind the walker and send it back there, from where the next node was in sight again, without end: a rat in the Santa Monica sewer (`sm_hub_1`) went back and forth a few units short of its node. Each step ends where the hull rests on the floor (`game::npc_step`); it was set a unit into it, from where a rat under the sewer's curving wall could trace nowhere and failed every walk at once, again and again (`rat_4 can't reach intersting_place`). Test: `tests/test_rats.cpp`, the hub's sewer. A closed door in the way it opens, when the door opens on use and is not locked (`Entity::open_for`); another NPC in its way it steps around. A node of its way it comes by at the node itself, unless the next is straight ahead from where it is: [scripting/scripted_sequences.md](../scripting/scripted_sequences.md#the-walk) has the walk's rules. Not read when finding a way: the node mask and the hull offsets, which the graph builder writes ([Rebuilding](#rebuilding)). Not traced: the original's own route smoothing and avoidance.

The tactical searches built on the graph (`game::NavGraph`):
- **Cover:** `cover_node` (`FindLateralCover`, `FindCoverNode`).
- **Where the player was heading:** `directed_point`.
- **Backing away:** `back_away_node` (`FindBackAwayNode`).
- **A node to shoot from:** `los_node` (`FindLosNode`, `0x10302e50`). It searches outward from the node nearest the NPC, nearest it first, over the links it takes, skipping that node and any locked one. It takes the first within the weapon's ranges of the threat whose shot from there is clear. Used by Ming Xiao's chase ([scripting/ming_xiao.md](../scripting/ming_xiao.md#her-fight)).
- **Hulls:** a graph for another hull walks that hull's links: the rats' (`sim::kRatHull`) and Ming Xiao's once she has changed (`sim::kMingXiaoHull`, 15).
