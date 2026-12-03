# Interesting places

An NPC with `use_interesting` goes about the map's interesting places: it picks one of its groups, walks there, turns as the place faces, acts as the place's type has it for a while, and goes on to another. Doris works her register, the cook stands at his stove, Jack leans on a wall. 1,242 places in 58 maps; 730 NPCs with `use_interesting` 1.

Code: `sim::InterestingPlace` (the entity), `game::PlaceTypes` (the type list), `game::NpcPlaces` (the going there); tests: `tests/test_places.cpp`. The viewer prints each step ("place: Doris goes to register_spot (operate_panel)").

Read from `vampire.dll`: the entity `CAI_InterestingPlace` (its spawn `0x102d9c20`, `0x102dad60`, `0x102da0d0`, `0x102da600`), the choice (`0x102db470`, `0x102db590`), the idle selection (`0x102af6eb`), the tasks `TASK_FIND_INTERESTING_PLACE`, `TASK_GET_PATH_TO_INTERESTING_PLACE`, `TASK_FACE_INTEREST` and `TASK_DO_INTEREST_ACTIVITY` (`0x102a1f23`, `0x102a1fc3`, `0x102a634a`, `0x102a644e`; its start `0x102a9f40` and run `0x102aa210`), the leaving (`0x102b53d0`), and the schedules' texts.

## The place (`intersting_place`, as the maps spell it)

| Key | |
|---|---|
| `type` | a type of `interestingplacetypelist.txt` (below); a place of an unknown type is removed |
| `group_id` | 1 to 32 (anything else counts as 1): the NPCs whose `interesting_place_groups` list it may come |
| `rating` | 0 to 5: the best rated places an NPC may use are the only ones it picks from |
| `enabled` | 0: no one comes until it is enabled |
| `max_npcs` | how many it holds at once |
| `min_time`, `max_time` | how long an NPC stays, in seconds, somewhere between the two |
| `min_bounds`, `max_bounds` | the room there is: an NPC's spot is within them less its own width (a 16-unit hull grown by one), so the usual 32-unit square puts it within a unit of the middle |
| `match_orientation` | 1: the NPC turns to the place's `angles` before it acts |
| `holster_weapon` | 1: it puts its weapon away there (not built) |

- **Inputs:** `Enable`, `Disable`.
- **Outputs:** `OnNPCArrived` and `OnNPCLeft`, the NPC the activator; `OnAnimEvent1` (four uses, the zombies at the cemetery gates; not built).
- **Hidden or not:** 84 places have `StartHidden` 1, Doris's coffee and soda spots among them. Nothing in the place's code looks at it: enabled, they are gone to.

## The NPC

- `use_interesting` 1: it goes about its places whenever it has nothing else to do. The input `UseInteresting` (0 or 1) turns that off and on.
- `interesting_place_groups`: numbers from 1 to 32, as "1 10". "0", which 998 NPCs have, is no group at all.
- Its outputs `OnInterestingPlaceArrived` and `OnInterestingPlaceLeft` fire with the place.

**When.** In the idle state, after a patrol and before the disposition's stances (`CAI_BaseNPCTroika::SelectSchedule`): a fight, a fright, a script or a patrol takes the NPC from its place, which is free again at once, and it picks anew after. A conversation leaves it its place (OpenBL: it goes on with what it was at when let go).

## Going there

1. **The pick** (`SCHED_TROIKA_WALK_TO_INTERESTING_PLACE_SETUP`). Of the places that are enabled, hold fewer than `max_npcs`, share a group with the NPC and lie within 10,000 units, those of the best rating any has, the place it was last at left out; one of them at random. With none but the last, the last again. With none at all it stands 5 to 10 s and looks again.
2. **The walk** (`..._WALK_TO_INTERESTING_PLACE`): `ACT_WALK` by the node graph to its spot. No way there: it stands 5 to 10 s and picks again (that place counted as its last).
3. **The turn** (`TASK_FACE_INTEREST`): to the place's yaw, if `match_orientation`.
4. **The stay** (`..._DO_INTEREST_ACTIVITY`): `OnNPCArrived` and `OnInterestingPlaceArrived` fire, and its time there, between `min_time` and `max_time`, runs from now.
   - A type with `Into_Activities` plays one first (sitting down, leaning back).
   - Then one of its `Activities`, picked again each time a sequence that does not loop ends, and every 2 to 10 s while one loops.
   - Its time up, a type with a way in plays one of its `Outof_Activities`.
   - `OnNPCLeft` and `OnInterestingPlaceLeft` fire and the place is free.
5. **The wait** (`TASK_WAIT_PVS`): it sets off again only once the player could see where it stands (the player's potentially visible set).

## The types

`vdata/system/interestingplacetypelist.txt` has 47: `Idle` (610 places), `conversation_normal` (107), `Citizen_Idle` (85), `Dance` (69), `cigarette` (49), `arms_crossed`, `wall_lean`, the two weapon readies, `bum_idle`, `Doorknock`, `bum_rest`, `piss`, `payphone`, the diner booths, the barstool and more. Each lists activities with a frequency:

| Section | |
|---|---|
| `Into_Activities` (27 types) | the way in: `ACT_WALL_LEAN_INTO` |
| `Activities` | what it does there: `ACT_WALL_LEAN_IDLE` |
| `Outof_Activities` (26) | the way out |
| `Death_Activities` (10) | how one killed there dies (the booths: not built) |
| `Talker_Activities`, `Listener_Activities` (4) | the conversation types' two parts (not built) |
| `AcceptedClasses` (18) | the classes that go there; not looked at by the choice above |

**The frequencies are out of a hundred** (`0x102dd470`): a number from 0 to 100 is taken off by each in turn, and the first to bring it under 0 is played. They need not add up: what they leave over is `ACT_IDLE`. `Doorknock` (`ACT_IDLE` 5, `ACT_DOORKNOCK` 1) knocks one time in a hundred.

`ACT_IDLE` and `ACT_DISPOSITION` are the NPC's own standing about: OpenBL plays nothing of the place's then, and the NPC idles as it would anywhere.

## Where OpenBL differs

- **Who.** The classes whose idle is `CAI_BaseNPCTroika`'s (humans, pedestrians, vampires, cops: `game::disposition_idle_class`). The rats', dogs' and zombies' own versions of the schedules (`SCHED_VSCURRYING_…`, `SCHED_VZOMBIE_…`) are not built: 86 rats and the cemetery's zombies stay where they are.
- **The spot** is taken as the walk ends within 4 units of it; whether another NPC already stands on a spot of the same place is not looked at.
- **A looping activity** is changed at its pick, not at its loop's end.
- **Conversations** (`conversation_normal`, `conversation_wine`: the thugs talking in a ring, the party guests): the places take turns as talker and listener (`CAI_InterestingPlaceConverstation`); OpenBL's NPCs go there and play the type's plain `Activities`.
- Not built: the weapon put away, deaths at a place, `OnAnimEvent1`, the stops at patrol points ([patrols.md](patrols.md)), and none of it is saved (an NPC picks anew after a load).
