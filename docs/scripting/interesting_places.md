# Interesting places

An NPC with `use_interesting` goes about the map's interesting places: it picks one of its groups, walks there, turns as the place faces, acts as the place's type has it for a while, and goes on to another. Doris works her register, the cook stands at his stove, Jack leans on a wall. 1,242 places in 58 maps; 730 NPCs with `use_interesting` 1.

Code: `sim::InterestingPlace` (the entity), `sim::PlaceConversation` (a conversation at a set of places), `game::PlaceTypes` (the type list), `game::NpcPlaces` (the going there); tests: `tests/test_places.cpp`. The program prints each step ("place: Doris goes to register_spot (operate_panel)").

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
| `holster_weapon` | 1: it puts its weapon away there ([below](#the-weapon-put-away)) |

- **Inputs:** `Enable`, `Disable`. Disabled, a place sends off whoever it has (`0x102daac0`): an NPC on its way gives it up, and looks again in 5 to 10 s; one at its activity is done there as if its time were up, by the way out if the type has one.
- **Outputs:** `OnNPCArrived` and `OnNPCLeft`, the NPC the activator; `OnAnimEvent1` to `8` (four uses of `OnAnimEvent1`, the zombies at the cemetery gates): animation event 1003 in what the NPC plays there, its option n from 1 to 8, fires `OnAnimEventn` (`0x102db3e0`), unless the NPC has a scripted sequence ([zombies.md](zombies.md#the-gates), [scripted_sequences.md](scripted_sequences.md#onscriptevent)).
- **Hidden or not:** 84 places have `StartHidden` 1, Doris's coffee and soda spots among them. Nothing in the place's code looks at it: enabled, they are gone to. But a hidden entity takes no input but `ScriptUnhide` (`CBaseEntity::AcceptInput`, [maps.md](../formats/maps.md#hidden-entities)), so one that starts hidden and disabled is enabled only once unhidden. No shipped map or script does that for Doris's spots: she keeps to her register.

## The NPC

- `use_interesting` 1: it goes about its places whenever it has nothing else to do. The input `UseInteresting` (0 or 1) turns that off and on.
- `interesting_place_groups`: numbers from 1 to 32, as "1 10". "0", which 998 NPCs have, is no group at all.
- Its outputs `OnInterestingPlaceArrived` and `OnInterestingPlaceLeft` fire with the place.

**When.** In the idle state, after a patrol and before the disposition's stances (`CAI_BaseNPCTroika::SelectSchedule`): a fight, a fright, a script or a patrol takes the NPC from its place, which is free again at once, and it picks anew after. A conversation leaves it its place (OpenBL: it goes on with what it was at when let go). What it plays there is cut short: the way into a place (raising the can, lighting the cigarette) holds its last frame until the next thing plays, and until 2026-12-25 an NPC that saw its enemy during it stood holding it for good and never fought (`tests/test_places.cpp`).

## Going there

1. **The pick** (`SCHED_TROIKA_WALK_TO_INTERESTING_PLACE_SETUP`). Of the places that are enabled, hold fewer than `max_npcs`, share a group with the NPC and lie within 10,000 units, those of the best rating any has, the place it was last at left out; one of them at random (*OpenBL's:* [not one somebody stands on](#where-openbl-differs), while another is to be had). With none but the last, the last again. With none at all it stands 5 to 10 s and looks again.
2. **The walk** (`..._WALK_TO_INTERESTING_PLACE`): `ACT_WALK` by the node graph to its spot. No way there: it stands 5 to 10 s and picks again (that place counted as its last). Held up by someone standing in a narrow part of its way (for about a second by one who stands, for 3 s by what moves), it first takes another way that is not much longer, or goes through them (*OpenBL's*: [the walk](scripted_sequences.md#the-walk), "Held up for good").
3. **The turn** (`TASK_FACE_INTEREST`): to the place's yaw, if `match_orientation`.
4. **The stay** (`..._DO_INTEREST_ACTIVITY`): `OnNPCArrived` and `OnInterestingPlaceArrived` fire, and its time there, between `min_time` and `max_time`, runs from now.
   - A type with `Into_Activities` plays one first (sitting down, leaning back).
   - Then one of its `Activities`, picked again each time a sequence that does not loop ends, and every 2 to 10 s while one loops.
   - Its time up, a type with a way in plays one of its `Outof_Activities`.
   - `OnNPCLeft` and `OnInterestingPlaceLeft` fire and the place is free.
5. **The wait** (`TASK_WAIT_PVS`): it sets off again only once the player could see where it stands (the player's potentially visible set).

### Crossings

`info_node_crosswalk` (22 in four maps: `sm_hub_1`, `sm_hub_2`, `hw_hub_1`, `sp_theatre`) is a node of the map's graph at a kerb, with a hint of type 11000. An NPC walking to a place waits there while the street's lights say so. Read from `vampire.dll`: the hint's inputs (`0x102d0a50`, `0x102d0a80`), the node's setter (`0x102f97c0`), the test for a crosswalk node (`0x102f98d0`), the check as an NPC comes to a node (`0x102a0bc0`, from the navigator's `AdvancePath`, `0x102f0488`), the conditions (`0x102a0da8`), the idle selection (`0x102af75f`) and the schedule's text.

- **The inputs `Walk` and `DontWalk`** go to every link of the node whose other end is a crosswalk node too: `DontWalk` sets the high four bits of the link's flags, `Walk` clears them. So a crossing, the link between two crosswalk nodes, is as the last told of its two ends was told; one never told is walked. The maps tell them from the timers of the street lights (`hw_hub_1`'s `streetlight_timer_2`: `xwalk_3` and `xwalk_4` turn about every 20 s); `sm_hub_2` and `sp_theatre` have the nodes and tell them nothing.
- **The four bits are four turns of 16 seconds** of the map's clock (bit `0x10 << ((seconds / 16) mod 4)`), so a link could be shut for some turns only. Nothing sets them apart: the inputs write all four, and no shipped graph has any. OpenBL keeps what each node was told, not the bits.
- **The wait.** Only a way to an interesting place stops (the navigator's goal of type 8, which `TASK_GET_PATH_TO_INTERESTING_PLACE` alone makes, `0x102a1fc3`): as the NPC comes to a node of its way whose link to the next is shut, it is marked `AT_CROSSWALK`; from then, once a second, the link is looked at again, and while it is shut the NPC's idle selection gives `SCHED_TROIKA_WAIT_AT_CROSSWALK`: it stops, turns to the next node (`TASK_FACE_NEXT_NODE`) and waits, until the link opens, or it is hurt, afraid, has an enemy, or hears or sees something to look into. One already past the near end walks on.
- **OpenBL's walkers** (`game::npc_walk_to`) go straight to what they can walk straight to and leave out nodes they can pass by; one on its way to a place does not leave out the near end of a crossing, and stands there facing across while it is shut (`NpcWalk::crosswalks`, `waiting`; the place's log: `X waits at a crossing`, `X crosses`). It looks again every frame rather than once a second. An NPC with a straight way to its place takes that, crossing or not, as the original's does by its local route.
- Not built: an NPC stopped by another that waits at a crossing waits behind it, if its own way goes over a shut crossing next (`0x10298340`). Rats do not wait.

Code: `sim::Crosswalk`, `sim::crosswalk_at`, `sim::crossing_shut` (`src/sim/cover_hint.cpp`), saved with what each node was told. Test: "Crossings integration" in `tests/test_places.cpp`.

## The types

`vdata/system/interestingplacetypelist.txt` has 47: `Idle` (610 places), `conversation_normal` (107), `Citizen_Idle` (85), `Dance` (69), `cigarette` (49), `arms_crossed`, `wall_lean`, the two weapon readies, `bum_idle`, `Doorknock`, `bum_rest`, `piss`, `payphone`, the diner booths, the barstool and more. Each lists activities with a frequency:

| Section | |
|---|---|
| `Into_Activities` (27 types) | the way in: `ACT_WALL_LEAN_INTO` |
| `Activities` | what it does there: `ACT_WALL_LEAN_IDLE` |
| `Outof_Activities` (26) | the way out |
| `Death_Activities` (10) | how one struck there dies ([below](#deaths-at-a-place)) |
| `Talker_Activities`, `Listener_Activities` (4) | the two parts of a conversation ([below](#conversations)) |
| `AcceptedClasses` (18) | the classes that go there; not looked at by the choice above |

**The frequencies are weights.** As the file is read, each list's are scaled to add up to a hundred (`0x102dcf70`: the sum, then each times 100 / sum, `0x102dd021`), at most eight to a list ("has too many activities. Ignoring the rest."). The pick (`0x102dd470`) then takes a number from 0 to 100, which each brings down in turn, and the first to bring it under 0 is played. Only an empty list leaves nothing (an empty name, `0x102dd4b2`), which an activity list takes as `ACT_IDLE` and a death list as [death at once](#deaths-at-a-place). `Doorknock` (`ACT_IDLE` 5, `ACT_DOORKNOCK` 1) knocks one time in six; `Dance` (`ACT_DANCE` 1, alone) always dances; `bum_idle` (4 and 1) is a bum one time in five.

Until 2027-01-01 OpenBL took the numbers as they stand for hundredths and the rest for idling: the clubs' dancers danced one pick in a hundred, and the cemetery's zombies hardly ever banged a gate ([zombies.md](zombies.md#the-gates)).

`ACT_IDLE` and `ACT_DISPOSITION` are the NPC's own standing about: OpenBL plays nothing of the place's then, and the NPC idles as it would anywhere.

## The weapon put away

At a place with `holster_weapon` 1 (170 places: idles, crossed arms, cigarettes, conversations, payphones, the card tables), an armed NPC puts its weapon away as it turns to the place, and brings it out again as it leaves, for whatever reason: its time up, a fight, the place switched off (`UpdateWeaponHolster`, `vampire.dll` `0x102ae310`, called by `TASK_FACE_INTEREST`'s start `0x102a634a` and by the leaving `0x102b5554`). Holstered, its weapon is out of its hand and what it plays is plain (`ACT_IDLE`, not `ACT_IDLE_KNIFE`).

The place's flag is one case of a rule for every armed NPC (`CAI_BaseNPCTroika`, all its classes), which the same function applies:

1. An NPC with an enemy (`GetEnemy`) has its weapon out.
2. Else, at a place with `holster_weapon` (or its patrol stop's place, `+0x6300`), put away.
3. Else, put away if its state (`m_NPCState`) is idle (1), scripted (4), in a dialogue (12) or oblivious (13), it has a closest player (`m_hClosestPlayer`, `+0x628c`, the nearest player within 20000 units: in single player, the player) and it does not hate that player (`IRelationType`, `0x10299da0`, not 1, `D_HT`).
4. Anything else (alert, in a fight, hunting, fleeing, suspicious, cowering) has it out.

So a neutral armed NPC stands about with its weapon away anywhere, and draws it as it is alarmed. The flag matters for those who hate the player and idle at places: gang guards, the warehouse's thugs, temple guards. The function runs at three moments only: as the NPC turns to its place, as it leaves one, and on every change of its state (`OnStateChange`, `0x102ae140`).

- Holster (`0x10253ca0`) hides the weapon (`EF_NODRAW`); it stays the NPC's, not dropped. Deploy (`0x10253c50`) shows it again. No NPC animation is played for either. Each plays the weapon's sound `put_away_npc` or `deploy_npc`; no shipped weapon has them.
- A patrol's stop does not holster as it stops (`TASK_FACE_PATROL_INTEREST` does not call it), only on a state change while there.
- Code: `game::npc_weapon_away` is the rule; the program's `check_weapon` gathers its facts (the state from OpenBL's fight, conversation, script, fright and obliviousness pieces; the relation from `game::NpcCombat::hates_player`) and logs `weapon: X puts it away` / `draws it`. Test: "the weapon put away, and the types that prefer a death of their own".
- *OpenBL's:* the first look at each NPC's state is taken once the player is in the map, so neutral armed NPCs have their weapons away from the first frame.

## Deaths at a place

What makes a place deadly is its type's **`InstantDeathPreference`** (`Flags`, `0x102dd0a0`; type `+0x19c`). Without `Flags` or without the key, it is whether the type has a way in (`Into_Activities`, `0x102dd450`). So wall leans, payphones, pissing, couches, barstools, the booths and the card tables are deadly unless the type says `"InstantDeathPreference" "0"`; plain `Idle`, `conversation_normal` and the other types with no way in are not.

Ten types have `Death_Activities`, each a single activity at 100: the diner booths' and the card tables' `ACT_SITBACK_UPFAST_*` and `ACT_SITFORWARD_UPFAST_*`, springing up from the seat. The card tables are used (`ch_lotus_1`, `ch_temple_2`, `sm_beachhouse_1`, `sm_warehouse_1`); no map places a booth. Every other deadly type has no list, and one struck there dies on the spot.

**A blow there is death** (`CAI_BaseNPCTroika::OnTakeDamage_Alive`, `0x102beda0`). A blow of any damage, before soak, that leaves the NPC alive:

1. its face for pain (`AddExpressionForEvent`);
2. with the NPC flag `ONE_HIT_KILL` (`0x40000000`: one [knocked out](reactions.md#the-knockout)), killed at once (`0x102bee93`);
3. else, at a place whose type prefers an instant death (`0x102beeb2`), one of its death activities is picked (by the frequencies; nothing when it has none) and `SCHED_TROIKA_DO_INTERESTING_PLACE_DEATH` set: `TASK_DO_INTEREST_DEATH_ACTIVITY` plays it to its end (`0x102a650b`, `0x102abb50`), then `TASK_DIE_IMMEDIATE` (`0x102abc76`) is `CBaseCombatCharacter::Die`. The schedule has no interrupts. No activity, or one the model lacks: "Can not find interest death activity '…' in the activity list.  Dying immediately." (`Event_Killed`, `0x102bef13`).

A killing blow kills it as anywhere. So a card player, or Larry at his wall in `la_hub_1`, dies of one punch, soaked or not, as the original has it. The death counts as the striker's: the criminal act and the Humanity of a kill, its `OnDeath`.

Code: `World::hurt_npc` marks the NPC struck (`sim::Npc::strike_place_death`) while `game::NpcPlaces` says it is at such a place (`sim::Npc::place_death`); `NpcPlaces` plays the activity (its stage `Dying`) and then calls `World::kill_npc`. Dying there, the program counts it dead for every other system. With no activity it calls `kill_npc` at its next update (the place's log: `X dies at Y at once`). Tests: "a card player puts its weapon away, and a blow is its death there" and "struck at a place with no death of its own, Jack dies at once" in `tests/test_places.cpp`.

- Only once it is there (its way in, its stay, its way out). The original's place handle (`+0x62ec`) is held from the pick, but its death block is passed over unless `m_iInterestingDeathActivity` (`+0x6308`) is -1. That is set only as the activity at a place starts (`0x102a6454`) and is never put back on leaving. So the first walk to a place is safe in both. *OpenBL's:* later walks are safe too, where the original's stale -1 would let a blow on the way kill or spring the NPC up from a seat it is not in.

## Conversations

`intersting_place_conversation` (`CAI_InterestingPlaceConverstation`; 47 in 17 maps) makes a conversation of the NPCs at a set of places: the gang members of the parking garage, the warehouse's thugs and card players, the Society's guards, the party guests at the Giovanni mansion. It is where the lines the player overhears come from.

Read from `vampire.dll`: its wait and talk thinks (`0x102dc180`, `0x102dbfb0`), the count of its places (`0x102dc8f0`), the pick of a talker (`0x102dca60`), its start and end (`0x102dc420`, `0x102dc490`), its sounds (`0x102dc6a0`, `0x102dc520`), its places looked up (`0x102dbde0`), and the NPC's side in `TASK_DO_INTEREST_ACTIVITY`'s run (`0x102aa2e9`).

| Key | |
|---|---|
| `interesting_places` | the name its places share. Only places of one slot (`max_npcs` 1) count |
| `enabled` | 0: it does nothing until enabled |
| `min_time`, `max_time` | how long one NPC talks before another does |
| `turn_towards_talker` | 1: the listeners turn to whoever talks |
| `player_dist` | the player this near ends it |
| `sound_loop` | what plays while it runs: a murmur of voices |
| `sound_once` | what `PlayOneOffSound` plays: the lines overheard (`Character/CONVERSATIONS/Parking Garage/Elevator1.wav`, 45 s) |
| `audible_dist` | how far its sounds carry (a sound level by `sim::soundlevel_for_radius`) |
| `sound_occluded` | 0 sets a flag (0x200) on its sounds: by the name, not muffled by walls. Not built (OpenBL muffles no sound by walls) |

- **Inputs:** `Enable`, `Disable` (which ends it, and fires `OnConversationEnd` whether it ran or not), `PlayOneOffSound`.
- **Outputs:** `OnConversationStart`, `OnNewTalker`, `OnConversationEnd`, `OnPlayerTooClose`, `OnOneOffSoundComplete`, `OnPlayerLeftRadius`.

**How it runs.**

1. **Waiting**, it looks every half second: with an NPC arrived at two or more of its places it starts. `OnConversationStart` fires and `sound_loop` plays from the entity (or `sound_once`, if `PlayOneOffSound` came first).
2. **Talking**, it looks every tenth of a second.
   - **The talker.** When the talker's time is up, every place listens and one of the occupied places other than the last talker's, at random, talks for `min_time` to `max_time`; `OnNewTalker` fires. The first is picked at once.
   - **The parts.** The NPC at the talker's place plays from its type's `Talker_Activities` (`ACT_CONVERSE_NORMAL_TALK`), the others from `Listener_Activities` (`ACT_CONVERSE_NORMAL_LISTEN`); a type with neither (`Idle`, `cellphone`) plays its `Activities` in both. The talker is each listener's target: its eyes go to them, and with `turn_towards_talker` its body turns to them at three quarters of its turning speed. The talker does not turn, so the first to talk faces as it stood where its place sets no facing (the garage's).
   - **The one-off.** `PlayOneOffSound` (a trigger the player crosses) stops the loop and plays `sound_once`. At its end `OnOneOffSoundComplete` fires and the loop plays again. The maps use the output to end things: the garage switches the places off, the Society's maps bring on the places the guards go to next.
   - **Too few.** With fewer than two places occupied it ends (`OnConversationEnd`, no place has a part, the sounds stop) and waits again.
3. **The player too close** (within `player_dist` of the entity, by their eyes): `OnPlayerTooClose` fires, it ends, and its places are disabled, so the NPCs leave them. Once the player is 120 units further away than that the places are enabled again (`OnPlayerLeftRadius`), the NPCs come back and it starts anew. Chinatown's four talkers by the dragon break up at 400 units; most others set a distance so small (0 to 20) that the player never gets that close.

**Where OpenBL differs here.**

- **The part's activity** is picked when the part changes hands, and after that as any activity is (below). The original compares a fresh pick from the list with what plays on every think, and picks again on any difference: no matter for a list of one (the 93 `conversation_normal` places), but the card games' listeners (two activities, each half the time) would by that reading change ten times a second. Not checked against footage.
- A conversation does not go on where it was after a load: it starts again from its wait, its loop anew, and a one-off that was playing is not taken up. Whether it and its places are enabled is saved.

## Where OpenBL differs

- **Who.** The classes whose idle is `CAI_BaseNPCTroika`'s (humans, pedestrians, vampires, cops: `game::disposition_idle_class`; and the three Tzimisce creations, whose `SelectSchedule`, `0x103bb7c0`, `0x103c1610` and `0x103c3310`, leaves their idle to the troika's `0x102af660`: the ones with `use_interesting` 1 in `hw_warrens_1` to `_4` roam the map's places; until 2027-01-02 they stood for good. Test: "Interesting places integration: Andrei's szlachta go about the warrens' places"). The zombies go about theirs too, by their own copies of the schedules (`SCHED_VZOMBIE_…`), which seeing the player does not interrupt and which have no wait for the player's view ([zombies.md](zombies.md#the-gates)). The rats go about theirs by their own copies (`SCHED_VSCURRYING_…`): no turn to the place's yaw, a failed walk straight back to the search, and the player near or a bullet's impact cutting them short ([animals.md](animals.md#idle)). The dog's are not built (no map has one).
- **The spot** is taken as the walk ends within 4 units of it, or, where the world or a prop lets the NPC no nearer, within its hull's width (26 units for a person), the original's tolerance ([the walk](scripted_sequences.md#the-walk)). Two of `sm_hub_1`'s bus stops have their place inside their bench; whether another NPC already stands on a spot of the same place is not looked at.
- **A place somebody stands on.** A place for one (`max_npcs` 1) that another character stands on, the player too, is left out of the pick while another place of its rating is to be had (`NpcPlaces::find_place`, `game::npc_standing_at`). The original counts a place free from the moment its visitor's time is up, and that visitor stands on it until the player could see them go (`TASK_WAIT_PVS`); its pick (`0x102db470`) asks only what step 1 lists. So one sent there meanwhile walked up to the one standing on it and had no way: in the hubs most of the pedestrians who stood before each other were that. Test: "Interesting places integration: a place someone stands on is left out while another is to be had" in `tests/test_places.cpp`.
- **Walking where nothing shows it** (since 2026-12-31): where neither the player nor the view could see it, a visitor walks a tenth of a second at a time, the original's think, and as far as in steps a frame ([ARCHITECTURE.md](../ARCHITECTURE.md), decision 9). Test: "Walkers integration: one that no picture shows walks a think at a time, and as far" in `tests/test_places.cpp`.
- **A place it cannot get to** is picked all the same, as in the original, whose pick has no test of whether a way leads there: the walk fails, the NPC stands and picks again. Seen in runs of the three vanilla hubs without the player moving (2026-12-28), none of it changed: places that share a group between the street and the sewer under it, so that a pedestrian is sent to a rats' corner (`ch_hub_1`'s `ip_1`); places with no node of the graph in reach (`la_hub_1`'s three `couch_sit`, a `bum_rest` and a `Citizen_Idle`; `ch_hub_1`'s `Idle` and `bum_rest`); `ch_hub_1`'s sewer rats `rat_4`, `rat_5`, `rat_8` and `rat_10`, which start inside the world; and in Prelude II's hub (`bp_hub_1`) a rats' place on a node the mod's graph links only by jumps (node 189, at -2040 4898): no NPC takes a jump link ([ai_graphs.md](../formats/ai_graphs.md#pathfinding)), and no straight line to it from the other rat places or from where the map makes its rats was clear in the runs. A rat picks again at its next think, a tenth of a second on, so with every other place taken it tries such a place ten times a second (the place's log fills with `can't reach`).
- **A looping activity** is changed at its pick, not at its loop's end.
- The stops at patrol points are built ([patrols.md](patrols.md#stops-at-points)): a stop is played here as a stay, without a slot.
- The dead go to no place, whatever the caller says of who has them.
- Of all this only whether a place is enabled is saved: an NPC picks anew after a load.
