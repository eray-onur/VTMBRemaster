# Patrols

NPCs walk patrol paths in 31 of the Steam maps: the Santa Monica cops' beats, guards' rounds, the tutorial's Sabbat. Read from `vampire.dll`: the inputs (`0x1029eb30`, `0x1029ed90`, `0x1029ef60`), the path type table (`0x1049df20`), the point lookup (`0x102d2840`) and the three schedules' texts. Code: `sim::PatrolPath`, `sim::Npc`'s inputs, `game::NpcPatrols`.

## Inputs

Maps fire them as inputs (159 `SetupPatrolType` and 159 `FollowPatrolPath` connections, 87 `ClearPatrolPath`), and level scripts call them as methods (`npc.SetupPatrolType("9999 2 FOLLOW_PATROL_PATH_WALK")`). The dead take none of them.

- **`SetupPatrolType "RepeatCount PathType Schedule"`** (split at spaces or commas) starts a path anew, without points.
  - A negative repeat count drops the input ("Could not get repeat type").
  - A path type other than 0–3 counts as 0 ("Invalid Path Type String").
  - The schedule is found as `NAME`, `SCHED_NAME` or `SCHED_TROIKA_NAME`, in any case.
- **`FollowPatrolPath "Group Group …"`** adds patrol points to the path and starts it from its first point.
  - A point is the last entity made whose `hinttype` is 10000 or 800 and whose `Group` is exactly the name (case matters): the 526 `info_node_patrol_point`s, and 31 `info_node_hint`s.
  - One name that finds nothing drops the whole call ("Could not find node with id …").
  - A path holds at most 64 points.
  - With no path yet, it makes one of type 0 with no schedule; such a path is cleared when it is first walked ("Patrol path for '…' has no schedule").
- **`ClearPatrolPath`** ends the patrol; the NPC stands where it is.

So the order matters: Setup, then Follow. Follow then Setup leaves a path without points.

## Path types

| Type | Walks |
|---|---|
| 0 | forward, then round again from the first point |
| 1 | backward, then round again from the last |
| 2 | forward, then back (the end point heads the way back) |
| 3 | backward, then forward |

`RepeatCount` counts the passes after the first: 0 is one pass; 9999, 1000 and 255 are forever for all purposes. A finished patrol clears itself.

## Walking

| Schedule | Gait |
|---|---|
| `FOLLOW_PATROL_PATH` | `ACT_RUN` |
| `FOLLOW_PATROL_PATH_WALK` | `ACT_WALK` |
| `FOLLOW_PATROL_PATH_HUNT` | `ACT_HUNT_WALK` where the model has it, else `ACT_WALK` |

- The NPC walks to the point the path is at, by the map's node graph (every patrol point is a graph node), at its sequence's ground speed. The Santa Monica cop's forward walk is 53.8 units a second.
- It opens the doors in its way, and steps round what stands in it (`game::npc_walk_to`, shared with the [scripted sequences](scripted_sequences.md#the-walk)).
- Within 20 units of the point (`TASK_SET_TOLERANCE_DISTANCE 20`) the path moves on. There is no stop at a point by default.
- Only an NPC nothing else has patrols (`game::NpcOwner`; a scripted sequence comes first): the original picks the patrol in its Idle state's branch, before the disposition's stances. One that fights, reacts or talks keeps its place in the path and heads for the same point after.
- An NPC with a patrol does not roll to look around.
- While it walks, its eyes look at where it goes next.
- **Where it starts or ends inside monster clip** (code: `game::NavGraph::clear`; test: "Dialogue integration: Nines walks down the Grout mansion's path to the player before he talks" in `tests/test_dialogue.cpp`). Monster clip, the brushes that stop NPCs alone, does not cut such a place off the graph.
  - The original's nearest node to a place (`CAI_Network::NearestNodeToNPCAtPoint`, vampire.dll 0x102f3c10) is one that a line from the place reaches whole (0x102f39a0: mask 0x202400b, fraction 1). A Source trace that starts inside a brush and gets out of it reports start solid with its fraction whole, and the test reads only the fraction.
  - OpenBL's way (`NavGraph::clear`) sweeps a hull. A sweep that starts solid where its start is inside clip is taken again without the clip, and the floors under it are found through that clip. It is stopped only by what it meets on the way, or by starting inside anything else.
  - `la_malkavian_1` relies on this. `MingDialogPlayerTeleport` puts the player inside the clip across the Grout mansion's gate, and Nines walks down the path to them (`MingXiao2`, `StartPlayerDialog 9999`). Until 2026-12-18 OpenBL found no node from there, so he talked from the porch as the map began.

## Where OpenBL differs

- It turns at 360 degrees a second, as OpenBL's other walkers do.
- A point no way leads to (or one it cannot get on towards for 3 seconds): the NPC stands and tries again every 2 seconds. The original's failure schedule is not read.
- Weapon gaits (`ACT_WALK_<weapon>`, the relaxed runs) are not picked.
- A walking NPC keeps the lighting of where it stood at the map's start.

## Not built

- **Stops at points.** A point's `ip_percent` rolls for its `target_name`, an interesting place, where the NPC would act a while. These stops are not built (51 in 15 maps); the places themselves are ([interesting_places.md](interesting_places.md)).
- Ten patrols are broken in the shipped maps and stay so. Among them `la_malkavian_3`'s `malk3_MapLoad`, which names a ghoul that does not exist (the Python error OpenBL prints is the original's too).
