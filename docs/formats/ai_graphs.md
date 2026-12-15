# AI graphs (`.ain`, `.loc`)

NPC navigation graphs, one per map, at `maps/graphs/<map>.ain` (100 files in the Steam release; every one has a matching `.bsp`). Unlike later Source games, Bloodlines stores them as text. Parser: `openbl/formats/ain.hpp`.

## Layout

The file is a stream of whitespace-separated tokens (line endings are `\r\r\n`). Lines carry no meaning: the writer wraps node records across lines and repeats a `Nodes:` label every 32 nodes, which readers skip.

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
| `ZoneCount:` | Z, then Z integers (meaning unverified) |
| `NumNodes:` | N, then N node records |
| `TotalNumLinks` | L, then L link records |
| `WCLookup:` | N integers: the editor's id for each node |

**Node record** (4 + H + ⌈N/32⌉ + 2 tokens):

| Field | Notes |
|---|---|
| origin | one token, `x,y,z` |
| yaw | degrees |
| H hull offsets | vertical offset per hull; typically one negative value, the rest 0.10 |
| type | 2 for almost every node, 1 for a few |
| info | 0 in every shipped graph |
| ⌈N/32⌉ mask words | signed 32-bit integers forming a bit set with one bit per node. A node never has its own bit set. Meaning unverified; possibly visibility or reachability. |
| zone | index into the zone list |
| link count | number of links that start or end at this node (always matches the link list) |

**Link record** (3 + H tokens): source node, destination node, flags (0, or 8192 on a few links), then one value per hull: the move types by which that hull can take the link, 0 for none, 1 walked, 2 jumped. The pathfinder takes a link when the NPC's capabilities hold its move type for the NPC's hull (`vampire.dll` `0x102fd658`; the capabilities are `CapabilitiesGet`'s, `0x1026db30`: the NPC's own and its weapon's). No NPC has the jump: `CapabilitiesAdd` (`0x1026dc00`) is never given it (its 62 calls add walk, climb and others), and nothing else sets the capabilities. So every NPC takes the links it walks, and none it could only jump (`game::NavGraph`). The Tzimisce runners (hull 13) are one case ([andrei_blood.md](../scripting/andrei_blood.md#ways)).

Steam release totals: 11,305 nodes and 29,075 links. Some maps have zero nodes.

## `.loc`

`maps/graphs/<map>.loc` holds a single decimal integer followed by a line break. It is neither the BSP's map revision nor a CRC32 of the `.bsp`; its meaning is unknown. It is probably used to detect a graph that is out of date with its map.

## Pathfinding

OpenBL's NPCs fighting the player find their way by the graph (code: `game::NavGraph`; test: `tests/test_melee.cpp`, a thug in sm_warehouse_1). Links count for a human when their first hull's value is not 0, both ways, at their lengths. A way runs from the node nearest the NPC that its hull can walk to in a straight line (of the 12 nearest within 1024 units: the hull swept from floor to floor, from where it rests at the start to the floor under the end, lifted a step (18) or as far as there is room above it, against brushes and props but not NPCs; and a floor under the line every 32 units no more than a step above the last one's, ending on the floor the node stands on. Nodes hover 25 to 40 units above their floors: swept between the points themselves, a hull goes clear through the air up to a mezzanine's node from the floor below it, and a rat climbing to a node meets the low, curving roof of a sewer it walks under; a box can rest on a ledge's corner with a drop under its middle, so the start is where the hull rests, not the floor under its centre) to the one nearest the player likewise, by A*, then to the player. The NPC heads for the way's first node, passing it once within 16 units or once the next is in a straight line; it keeps the way for 5 seconds while it makes progress (looked for again sooner, the nearest start node changes with each step and the NPC turns back and forth), and looks for it again at once when the player has moved 64 units or when it has not moved for 1.5 s, then with the link it was stuck on kept off its ways for 30 s (`NavGraph::Avoid`): the shipped graphs link across edges a human cannot step up (the warehouse's mezzanine, `hull 0` 1 where hull 7 says 2). While it can go straight at the player it does.

*Lead, not traced:* in that test the thug spends about 12 s at the foot of `sm_warehouse_1`'s stairs (near 147, 1778) before he climbs them, so his detour takes some 30 s. Whether he is stuck on a link there, finding the same way again, or held by the stairs' steps was not looked into, nor whether the original's thug waits there too.

The other walkers (interesting places, patrols, zombies, rats, reactions; `game::npc_walk_to`) find a way once and follow it, as Source's navigator keeps its route, and look for it again only when they have none or, a second at most after the last, when the goal has moved 32 units (OpenBL's). Found afresh every second, a way could start each time at the node just behind the walker and send it back there, from where the next node was in sight again, without end: a rat in the Santa Monica sewer (`sm_hub_1`) went back and forth a few units short of its node. Each step ends where the hull rests on the floor (`game::npc_step`); it was set a unit into it, from where a rat under the sewer's curving wall could trace nowhere and failed every walk at once, again and again (`rat_4 can't reach intersting_place`). Test: `tests/test_rats.cpp`, the hub's sewer. A closed door in the way it opens, when the door opens on use and is not locked (`Entity::open_for`); another NPC in its way it steps around, 60° or 90° aside. Not read: the node mask, zones, hull offsets and move types (jumps, climbs); the original's own route smoothing and avoidance.

The tactical searches built on the graph (`game::NavGraph`):
- **Cover:** `cover_node` (`FindLateralCover`, `FindCoverNode`).
- **Where the player was heading:** `directed_point`.
- **Backing away:** `back_away_node` (`FindBackAwayNode`).
- **A node to shoot from:** `los_node` (`FindLosNode`, `0x10302e50`). It searches outward from the node nearest the NPC, nearest it first, over the links it takes, skipping that node and any locked one. It takes the first within the weapon's ranges of the threat whose shot from there is clear. Used by Ming Xiao's chase ([scripting/ming_xiao.md](../scripting/ming_xiao.md#her-fight)).
- **Hulls:** a graph for another hull walks that hull's links: the rats' (`sim::kRatHull`) and Ming Xiao's once she has changed (`sim::kMingXiaoHull`, 15).
