# Scripted sequences

A `scripted_sequence` is a mark in the map that takes hold of an NPC: it has the NPC come to the mark, wait in a pre-idle, play an action and idle after. Chained, they are the maps' routes and scenes: Romero leaving his couch for the cemetery gate, Doris running to her corner to cower, the sitters at the bars. 606 of them and 14 `aiscripted_sequence`s stand in 61 of the Steam maps.

Read from `vampire.dll`: the class is Half-Life's `CCineMonster` kept as `CCineNPC` (vtable `0x104771e4`), with a queue and a few flags of Troika's. Spawn `0x101a6f10`, `BeginSequence` `0x101a7390`, the search `0x101a7600`, `PossessEntity` `0x101a7880`, `DelayStart` `0x101a8cf0`, `SequenceDone` `0x101a8460`, `PostIdleDone` `0x101a8640`, `CanPlaySequence` `0x10278090`, the NPC's script tasks `0x102868f2`–`0x102894e2`.

Code: `sim::ScriptedSequence` decides who is taken, when, and in what order; `game::ScriptedSequences` walks and plays the NPC and reports back; `game::npc_walk_to` is the walk it shares with the patrols.

## Keys

| Key | Meaning |
|---|---|
| `m_iszEntity` | The NPC: a targetname, else a classname; `!activator` |
| `m_flRadius` | Only NPCs within this of the mark (0: anywhere) |
| `m_fMoveTo` | 0 stay; 1 walk to the mark; 2 run; 3 the custom move; 4 put on the mark at once; 5 turn as the mark faces |
| `m_iszIdle` | The pre-idle, shown until the action starts |
| `m_iszPlay` | The action: a sequence label or an activity |
| `m_iszPostIdle` | Shown after the action |
| `m_iszCustomMove` | The gait of `m_fMoveTo` 3 |
| `m_iszNextScript` | The script that takes the NPC when this one ends |

`m_flRepeat` and `m_iszLinkedSequence` do nothing in the shipped maps.

| Spawnflag | Meaning |
|---|---|
| 4 | Repeatable. Without it the script is removed 0.1 s after it ends |
| 16 | Starts when the map does |
| 32 | Cannot be interrupted |
| 64 | Takes an NPC whatever it is doing |
| 256 | The post-idle loops |
| 512 | Priority: cannot be put out of an NPC's queue |
| 4096 | No NPC stops its NPC on the way to the mark, nor the player ([the walk](#the-walk)) |

Inputs: `BeginSequence`, `MoveToPosition` (no map uses it), `CancelSequence`. Outputs: `OnBeginSequence` as the action starts, `OnEndSequence` as it ends; the NPC is their activator.

## Taking an NPC

- **When.** `BeginSequence` sets the action's time to 0.05 s on and looks for the NPC. An unnamed script, or one with spawnflag 16, looks a second after the map starts; a named one then holds its NPC in the pre-idle until `BeginSequence` comes.
- **Who.** The first NPC `m_iszEntity` names, within the radius, that can play: not dead, and not busy (fighting, fleeing, talking, held) unless spawnflag 64 overrides. An `aiscripted_sequence` always overrides.
- **Nobody.** It looks again every second. Each failed look also makes every script of the same name let its NPC go, as the original's `CineThink` does.
- **An NPC already in a script** is not taken: the new script waits its turn as that script's next. It puts out one that waited before it, unless that one has priority or is the map's own `m_iszNextScript`; then the new script is refused. An `aiscripted_sequence` does not wait.
- **Begun again in its own post-idle**, a script waits its own turn, and starts over if it is repeatable.

## The phases

1. **To the mark** (`m_fMoveTo` 1, 2, 3): the NPC walks (`ACT_WALK`), runs (`ACT_RUN`) or moves with the custom gait to within 2 units of the mark, is planted on it, and turns to the mark's facing. Mode 4 puts it there at once; mode 5 only turns it.
   - **A mark down a drop.** The script leaves the NPC's move type alone (`PossessEntity`, `0x101a9160`, saves it to restore it), so an NPC over its mark with no floor under it falls to it, still in its gait (Bloodlines Prelude II's `bp_sewer_1`: `Falling`, to marks 167 units below). OpenBL: `ScriptedSequences::falls_to`, at `sv_gravity` (800). *OpenBL's:* within 32 units of such a mark it steps straight out over the edge, since the way finder wants a floor; and a custom gait that goes nowhere (`repel_loop`), within 32 units of a mark at its height, puts it there at once.
2. **The pre-idle**, until the script's time has come. With none, the NPC idles (or keeps the custom gait it arrived in).
3. **The action**, once, with its root motion. `OnBeginSequence` fires at its start, `OnEndSequence` at its end. An empty action ends at once: that is how the walking legs of a route work.
4. **The post-idle**, once; looping with spawnflag 256, until another script wants the NPC. A script with something waiting skips it. So do the map's chains: their next script is known from the start.
5. **To its body**, with spawnflag `0x2000`: the NPC is put where the action took its body (`CineCleanup`, `0x1027d4c5`: `MoveToBoneOriginAngles("Bip01")`, `0x103281b0`, then half its hull down from the bone; `EF_NOINTERP` set, so nothing is blended across the jump). For actions that move the body in the animation and not the NPC: `repel_loop` lowers it some 370 units with no root motion, and that is how the SWAT of `la_ventruetower_1b` (and of Prelude's `bp_chase_1`) come down their ropes. 20 scripts in the shipped maps have the flag. OpenBL: `ScriptedSequences::move_to_body`; *OpenBL's:* the feet are set on a floor within 18 units, and the NPC turns by as much as the action turned the bone (the original takes the bone's own yaw). Until 2026-12-24 the flag was not read, and they snapped back up to the skylight. Test: "Ventrue Tower's SWAT come down their ropes to the floor" in `tests/test_scripted.cpp`.
   - **Not built:** without the flag (and without spawnflag `0x80`) `CineCleanup` moves the NPC over the ground to its first bone if that is 8 units or more away, dropped to the floor (`0x1027d52f`). OpenBL leaves it where the root motion took it.
6. **The end.** The NPC is let go, or taken by the next script. A script may be its own next only if it is repeatable (Doris's cower: a loop that never ends).

**A sequence the model lacks**, as pre-idle, action or post-idle, plays the model's sequence 0 (`StartSequence`, `0x101a82d0`: it warns "unknown scripted sequence" and sets sequence 0; the lookup, `0x10428470`, takes a label, then an activity, by `_stricmp`; that the pre-idle and post-idle go through it too is Source's, not traced). 24 scripts in the shipped maps name 27 such sequences. Most play by it in the original: Grout's library ghoul (`la_malkavian_2`), told `lever_pull`, has only `lever_pull_idle`, whose event 1003 pulls the sconce (`OnScriptEvent01`), so that two pulls ready the lamp puzzle and let the player go; Santa Monica's arena vampire is told `pre_fight_bow` and bows by `prefight_bow`; the Ocean House ghosts' `dance` is their `walk_0`; the burning ghouls of `la_malkavian_4` (`ACT_BURNING_IDLE`) pull the lever in their post-idle.

**Scripts of one name start together.** Each NPC on its way to a mark is counted over all scripts of that name; when the last has arrived, all their actions start 0.05 s later. A named script that started on spawn and was never begun still plays on arrival, for the same reason.

## The player's puppet

52 scripts in 23 maps name `!playercontroller`: the NPC a scene puts in the player's place, so that scripts can walk and pose the player. `events_player`'s `CreateControllerNPC` makes it (72 connections in 40 maps) and `RemoveControllerNPC` takes it away.

Read from `vampire.dll`: `CBasePlayer::GetControllerNPC` `0x10161a70`, `RemoveControllerNPC` `0x101618e0`, the NPC's Spawn `0x103a4510`, the player following it `0x1016c5be`, the commands dropped `0x10351090`, the name's lookup `0x100f7460`.

- **The NPC** is an `npc_VPlayerController` named `playercontroller`, made where the player stands, facing as the player faces, with the player's model. It is never drawn.
- **While there is one** the player's commands are dropped whole (keys, buttons, mouse), and every frame the player is put where the NPC is, facing as it faces, playing what it plays. What is seen is the player's own body. A player caught running stands still at once.
- **The held player still touches triggers.** The commands are zeroed, not skipped: `CBasePlayer::PhysicsSimulate` (`0x10155fb0`) still runs every tick and ends in `PhysicsTouchTriggers` (`0x10156286`), so the player touches what it stands in even while the NPC stands still. A trigger shown round it (`ScriptUnhide`, `CBaseEntity::ScriptUnhide` `0x100a8990`, restores the model, solid type, size and solid flags and touches nothing itself) is touched at the next tick. The trial in `sp_theatre` ends so: its last camera key, `walk_out_cam_k`, unhides `tutorial_change` 21 s after it is reached, a `trigger_changelevel` to `sp_tutorial_1` whose brush covers the whole map, while `courtroom_scene_relay`'s controller still holds the player. Until 2026-12-14 OpenBL checked the held player's touches only when the NPC moved, so the trial never led to the tutorial (`Player::move`; test "Scenes integration: the trial ends in the tutorial, the player held by its controller").
- **`!playercontroller`** names that NPC and nothing else. With no controller it names nobody, never the player: a script for it finds no one and looks again each second, a `point_teleport` of it does nothing.
- **A script takes it as any NPC.** The Chang brothers' `player_perch` (move-to 4, no action) puts it on the balcony's mark, and the player with it.
- **Removed,** the player stays where the NPC stood and has the controls back. The view's direction is not changed.
- **`RemoveDisciplinesNow`** takes a controller away too; `RemoveDisciplines` only ends the disciplines.

`ImmobilizePlayer` and `MobilizePlayer` (13 connections each) stop and free the player's legs without a controller; the view still turns.

Where OpenBL differs:

- The player is lifted clear of the floor when the controller is removed. `sp_giovanni_5`'s mark is a hair inside it.
- Whether the original forces a third-person view while a controller has the player was not determined; OpenBL keeps the view as it is and draws the body whenever the view is away from the eyes.

The `LookAtEntityEye`, `LookAtEntityCenter` and `LookAtEntityDefault` inputs are built ([ANIMATION.md](../ANIMATION.md#eyes)). Not built: the Protean wolf, which is a controller NPC of another class.

**`TeleportToEntity`** (an NPC's, `InputTeleportToEntity`, `0x102c24a0`) puts it where the first entity of that name stands, facing as it faces: its origin and angles are taken over and it is relinked. Nothing else changes; it carries on with what it was doing from there. A name that finds nobody does nothing. The tutorial moves Jack ahead of the player so, 8 times, to `info_teleport_destination`s. The input does not ground the NPC: a destination over the floor is left to its step physics, under which it falls (`teleport_3` hangs in the air over the yard by the chop shop). *OpenBL's:* it is put on the floor under its hull at once, from any height, as an NPC marked to fall at spawn is (`Npc::settle`). Until 2026-12-08 Jack stayed where the destination was, in the air. A `point_teleport` whose target is an NPC puts it on the floor the same way (`Npc::land`): `sm_warehouse_1`'s `teleport_wolf_land` sets Beckett 9 units over the platform for the wolf's landing, and until 2026-12-13 he hung there.

## Interruptions

- `CancelSequence` makes every script of that name let its NPC go, with no `OnEndSequence`. `Kill` lets the script's own NPC go first.
- An NPC that dies is let go.
- A script that can be interrupted lets its NPC go when the NPC starts to fight, flees, cowers, is held, or is talked to. Zygaena's stool script is begun again by her `OnDialogEnd` for this reason.
- A script with spawnflag 32 keeps its NPC: it does not hear noises, react to the player's acts or fight. Talked to, it talks as the script has it and does not turn (the Prince at his desk). From the take (on its way to the mark too) until the script lets it go, the NPC is [oblivious](squads.md#oblivious) (`m_interruptable` false, `0x101a7082`; `PossessEntity` `0x101a916b` to `CineCleanup` `0x1027d1c8`): it senses nothing, is out of its squad, and a stealth kill may come from any side. Saves keep it so.

## The walk

`game::npc_walk_to`, used by scripts and patrols alike:

- Straight where the way is clear, else by the map's node graph, at the gait's ground speed. A way is clear (`NavGraph::clear`) if the NPC's hull sweeps through it lifted a step, so steps and slopes do not stop it, or else along the floor. The second sweep is for something low further on, such as the Ocean House basement's pipes, which a running ghost's head passes under. Source's probe steps up only where there is room at each step (`CAI_MoveProbe::TestGroundMove`); the two sweeps are OpenBL's stand-in. Test: "Ocean House integration: the basement ghost ..." in `tests/test_scripted.cpp`. An NPC that stands against something (the sweep stopped within a unit of its start by a side, not by a floor or a step) is asked from a unit and a half off that side, if its hull can step there: pressed against a barrel or a wall's corner, every line that leaned into it at all was not clear, the nearest node's among them, and the NPC had no way from where it stood. *OpenBL's.*
- A door in the way is opened, and waited for.
- **Its way's nodes.** It walks to a node of its way, and turns for the next one there (within 2 units of it; a step never carries it past one). It leaves a node out, from anywhere, once the next is straight ahead with nothing between (looked at ten times a second; with a crossing next, only from within 16 units of the crossing's near end, where it waits for the light). Held up for half a second within 40 units of a node, with someone between it and the node or on it, it goes on to the next from where it is; so too after a second within 16 units of a node, whatever holds it there. *OpenBL's.* Source's navigator moves to a waypoint itself. Of `vampire.dll`'s this much was read, and not seen running: `CAI_Navigator::OnObstructionPreSteer` (`0x102ef1a0`) lets a move go on with something in its way only where the waypoint is the goal and within its tolerance, or where the waypoint is nearer than half the hull's width and what is in the way lies half a hull beyond it; else it puts a way round before the waypoint (`PrependLocalAvoidance`, `0x102ede30`). Until 2026-12-28 a node counted as passed from 16 units whatever lay ahead, and a link that passes a corner closely was begun from beside its node, into the corner. Prelude II's gas station clerk (`bp_gas_station_1`, Stephen) has his place behind the counter, and one link leads there: from node 24 before the counter's end (488, -344) round the end to node 4 (396, -325). Left outside after the fight, he turned for node 4 16 units short of node 24, walked into the counter's front and slid along it away from the gap, found no way after 3 s (`Stephen can't reach intersting_place`), and did the same at every try. That link is not clear in a straight line for a hull 26 units across even from its node (it cuts 8 units into the counter's end); walked from the node, the hull meets the end's face and slides past it.
- **Getting on.** A step gets the NPC on if it leaves less of its way than it has had left yet (to where it heads, and on along its nodes), by a tenth of the step at least. Towards a goal that moves, and at a way's first step, it is less than before the step. Two things neither count nor are held against it: nearing the point it goes round something by (below), and a step that brings it nearer without leaving less than it has had yet (making up what a way round cost). Not getting on for half a second, it looks for a way round; for 3 seconds, it has no way (`npc_walk_to` returns nothing, and its caller decides: a script tries again and then plants its NPC on the mark), unless it is one that gets on all the same ("Held up for good", below). *OpenBL's.* Until 2026-12-28 a step got it on if it moved it at all, by a quarter of the step: two who stepped aside before each other and back at every step were getting on by that, and never looked for a way round or gave up.
- **Something in the way** for half a second (a door's open leaf, a chair, someone standing): the NPC goes by a point to its side. The points are 24, 48, 72 and 96 units to either side, 32 units on or level with it, nearer ones first, the side it is already stepping round someone by before the other. One is taken if it is clear from where the NPC stands and clear on to where it heads (`NavGraph::clear`, which does not see characters), with nobody standing at it or within 96 units on from it. This stands in for Source's local navigation. (Until 2026-12-28 the points were not looked at for characters.) Whether someone stands at a point is asked with the hull let down onto it from above (`game::npc_standing_at`): a sweep along the floor that starts inside a character's box does not meet that character (below), so the sweep on from a point inside the one in the way found nobody, the point was taken, and the NPC walked at them again. Chinatown's beat cop (`ch_hub_1`) stood so before a pedestrian at the waiting place by the bus stop's bench and had no way at every try of his patrol.
- **Another character in the way:** a step along the side of them that was met (`game::npc_step`). Which way along it: met at a slant (the heading more than 30 degrees off square to that side), the way the heading leans, so that it slides by; met squarely, away from the other's middle, the short way round, which sends two who meet head-on to opposite sides; middle to middle, by its right. A walker keeps the choice while the same one is in its way and for a second after (`NpcPass`), until its heading is 45 degrees off square the other way. If that way along the side is not clear, the other way (met squarely); then a step turned 60 or 90 degrees to the left or the right, whichever is clear. *OpenBL's.* Until 2026-12-13 only the turned steps were tried, and an NPC shook from side to side for about two seconds before it got past one standing in its way. Until 2026-12-28 the lean decided from 3 degrees off square and nothing was kept: with the point an NPC headed for close behind the other, the lean pulled it back before the other's middle and the middle sent it out again, at every other step. In Prelude II's hub (`bp_hub_1`) `sprayer1` and `pedestrian2` met on a pavement so and stood face to face for the rest of a run of three minutes, a third queued behind them. A walker turns to the other side once, the first not clear; with no room on either it stands before them, where it went from wall to wall along them for as long as they stood.
- **Standing.** A walker whose steps have not moved it for a quarter of a second stands (its gait stopped) until one does, where it walked on the spot against what held it. *OpenBL's*, as Source's navigator sets the stopped activity when a move is blocked.
- **Held up for good** (not getting on for 3 seconds), an NPC on its way to an interesting place gets on all the same (`NpcWalk::reroute`, set by `game::NpcPlaces` for all but rats; the other walkers have no way then, as before). *OpenBL's*, all of it:
  - **Who holds it up** is the first character its hull meets within 64 units on its way; with nobody there, one it stands against (within 8 units of its hull, asked with the hull let down from above, `game::npc_standing_at`; until 2026-12-28 by a sweep of no length, which sees nobody the hull is in, so the rule never held): stepping round them has brought it up against a wall or a pole beside them. A character's place is where it stands: an NPC's origin, the player's feet (`game::npc_stands`; the player entity's origin is the map's start point and does not move).
  - **Sooner, before one who stands.** At each look for a way round that finds none (every half second), who holds it up is noted, and where. The same one, within 4 units of where they stood at the last look, at two looks running: the NPC does not wait its 3 seconds out and goes on to the steps below at once, about a second after it was stopped. Held up by the world it waits the 3 seconds, since a door it has opened may still be swinging. And held up by one who stands where it is going, with no node left to come by, it has no way at once and picks another place, where it went round and round them for as long as each point to their side brought it a little nearer.
  - **Another way round by the graph**, no part of which comes within its own width and 4 units of where they stand (`NavGraph::Avoid::spots`, `NavGraph::into_spot`); held up by the world, a way without the link it was on. Held up by a character, only a way no more than 384 units longer than the one it is on is taken (`NpcWalk::round_about`); by the world, any. What it found no way past is kept off its ways for 30 seconds, and until then it goes by the graph though its goal is straight ahead; three such at most. The place's log: `X goes another way to Y`.
  - **Through them**, with no such way: no character stops its steps until it is 8 units clear of the one who held it up, or for 6 seconds (`NpcPass::through`, `game::npc_step`), and the points it goes round something by (above) are not looked at for characters, since the way round a pole beside them is through where they stand. Not through the player, who stops it where the player is the first in its way; not through one who stands where it is going (it has no way then). The log: `X goes through Z to Y`.
  - **What the original does** was read in `vampire.dll` and not seen running. Its walkers are solid to each other. What a move's trace leaves out is asked of the mover and of what it meets (slot `0x110` of both, in the trace filters at `0x102e33ca` and `0x102f3897`; an NPC's is `0x1029afc0`): an NPC whose flags (`+0x14b8`) hold `NAV_IGNORE_NPC` (`0x40`) leaves out every NPC and the player, and any NPC leaves out one that is `SLEEPING` (`0x20000`, set by `SCHED_TROIKA_DO_SLEEP_ACTIVITY`). `NAV_IGNORE_NPC` is set in one place only, as a scripted sequence with spawnflag 4096 takes its NPC (`0x101a7ce3`, `0x101a91f9`; the name is in no schedule's text). Nothing asks one who stands in the way to move: the schedule `GIVE_WAY` (id `0x38`) and the condition that would start it (`COND_GIVE_WAY`, `0x68`, which interrupts nearly every idle schedule of Troika's) are there, but no call sets the condition. So the original's pedestrian whose move fails fails its schedule and picks again, and a crowd before one who stands in a narrow place can stand there in the original too.
  - **Why.** In Prelude II's hub (`bp_hub_1`) two waiting places of the map's (`ip_pedestrian_shared`, on nodes 128 and 129) lie on the pavement between a bus shelter and a telephone pole, a gap one hull wide, and node 128 is the graph's only link between its east part (34 nodes) and the rest. A pedestrian at the place stood in the gap, three more came up against him from both sides, each found no way every few seconds (`can't reach`), and he, done, could not leave between them: five stood there for the rest of the run.
- **In another character** (one it went through and stopped in, two put on one spot) an NPC is not stopped by that one: a character's box stops only a hull that starts outside it (`World::trace`, `sweep_box`). The boxes lie along the map's axes, so two NPCs 30 units apart on a diagonal are in each other.
- **Spawnflag 4096:** no character stops the script's NPC on its way to the mark (`script_flags::ThroughOthers`, `NpcPass::through_all`), the original's `NAV_IGNORE_NPC` as above. The original sets the flag as the script takes the NPC, having put the NPC's flags as they were by in the script (`+0x5f8c`); their giving back at the script's end was not read. OpenBL's NPC is moved by nothing but that walk while a script holds it.
- An NPC that finds itself inside something that moved against it steps out of it (`game::npc_step`).
- Blocked, it steps up (18 units) and on, but only onto what it can stand on, a floor at least 0.7 upward as the player's, or off a ledge; otherwise it slides along what it met (`game::npc_step`): along the side's level line, the part of the step that goes into the side taken out by the side's normal laid flat and made a unit long. *OpenBL's*, after Source's rule; not traced in `vampire.dll`. Until 2026-12-28 the normal was used as it came: off a side that leans (a newspaper's page on a bench, a car's wing) a part of the step into it was left, the slide's own sweep met the side again, and the NPC stood against it until it had no way. Test: "Walkers integration: a sign stops nobody who walks, a walker slides along a side that leans, ..." in `tests/test_places.cpp`. Until 2026-12-20 any step up that got further was taken. Against a tapering pole the step up got a hair further, the sweep down stopped at once on the pole's side, and the NPC stood a step higher; with each move it climbed again. Hollywood's pedestrians went up its telephone poles and street lights to the wires. Test: "Interesting places integration: a pedestrian walking into a pole does not climb it" in `tests/test_places.cpp`.

## `OnScriptEvent`

The maps connect `OnScriptEvent01` to `03` on three scripts:

- **The Gargoyle's entrance** in `hw_chinese_1` (the skylight breaking, its shakes and roar): `gargoyle_unconceal` carries event 1003 with options 1, 2 and 3.
- **Mercurio opening and closing his door** in `sm_hub_1`: `enter_apt`, options 1 to 3 at its very end.
- **A sconce** in `la_malkavian_2`: the stalker's lever pull, option 1.

Animation event 1003 in what an NPC plays is `CAI_BaseNPC::HandleAnimEvent`'s (`0x10274e30`), its option n from 1 to 8. It goes to the NPC's scripted sequence if it has one: `CCineNPC::FireScriptEvent` (`0x101a7230`) fires `OnScriptEvent0n` (the outputs at `+0x5fcc`), the NPC the activator. Failing that it goes to the NPC's hint (`0x102d09b0`, its `OnAnimEventn`: only the werewolf's hints in `sp_observatory_2` connect it; not built), else to its interesting place ([interesting_places.md](interesting_places.md)). Animated cameras answer the event for themselves (`CCameraAnimated`, `0x10071900`). Code: the routing in `game::NpcPlaces::update`; test: "Animation event 1003: an NPC's scripted_sequence's OnScriptEvent before its interesting place's OnAnimEvent" in `tests/test_zombies.cpp`.

(An earlier reading here held that no code fires these outputs; `FireScriptEvent` does.)

## `aiscripted_schedule`

23 in 8 maps: the beach house's ambush, the diner's assassins, the warehouse's thugs running at the player, the clinic's guards, and people walking somewhere (Hollywood's hooker and her client to the Lucky Star, Santa Monica's blue blood to the alley). Code: `AiScriptedSchedule` in `src/sim/scripted.cpp`, carried out by `game::ScriptedSequences`. Test: "Scripted schedules integration: the beach house's ambush walk, alert; the diner's assassins turn on the player" in `tests/test_scripted.cpp`. It is `vampire.dll`'s `CAI_ScriptedSchedule` (vtable `0x10478854`).

- **Finding the NPC.** `StartSchedule` (`0x101a9b30`) looks for its NPC at once, then every second until it finds one (`0x101a8070`). It wants `m_iszEntity`, a targetname (then a classname), within `m_flRadius` of itself (0: anywhere). OpenBL also wants it alive and shown.
  - The original warns about one that starts hidden and is scripted at once ("Put at least a .1 second delay between ScriptUnhide and starting the scripted sequence").
  - Some radii are tight: the beach house's pizza surfer looks within 64 units, and finds nobody while Mike sits on his stool 185 units off.
- **The order** (`0x101a98c0`). First the goal (`goalent`; `!player` is the player). Without one nothing happens ("... can't find goal entity"). Then:
  - **The state** (`forcestate`): 1 idle, 2 alert, 3 combat. Bloodlines numbers the NPC states the old way (combat 2, alert 3); the order maps them. *OpenBL's:* combat with no enemy is alert.
  - **The schedule:**
    - 1 and 2 walk (`ACT_WALK`) or run (`ACT_RUN`) to the goal entity (`ScheduledMoveToGoalEntity`). *OpenBL's:* to within 16 units of it, by the node graph's way.
    - 4 and 5 walk or run along the path from the goal (`ScheduledFollowPath`). OpenBL goes to the goal, then on through its `target` chain.
    - 3 makes the goal the NPC's enemy (`SetEnemy`, its place known; `0x101a9a59`). With the player as goal, OpenBL hands the NPC to the fight (`NpcCombat::provoke`): the diner's assassins, neutral until then, attack. NPCs fighting each other are not built.
  - The schedule is the NPC's until it gets there, finds no way, dies, is taken by something stronger (a fight), or a `scripted_sequence` takes it. Then it is its own again.

## Where OpenBL differs

- **A mark no way leads to.** After three tries the NPC is put on the mark, so that what waits for the script goes on. The original keeps trying.
- **A sequence the model lacks, where sequence 0 is the ragdoll pose** (`ACT_DIERAGDOLL`), plays nothing: the phase ends at once. The original plays the pose: Giovanni's guards and Nadia at the secret doors (`open_secret_door_Male`, `_female`), Yukie (`Idle`, `Yuki_Jump`), the Lotus tub guy (`idle`) and the Vesuvius patron (`lap_dance_02_idle`).
- **A looping pre-idle that is also the action** loops. The original holds its first frame.
- **Planted on the mark, the NPC keeps the height it stands at.**
- **It turns at 360 degrees a second**, as OpenBL's other walkers.
- **A script that waited its turn is forgotten once it has had it.** Whether the original keeps it as the script's next for later runs is not read.
- **`BeginSequence` for a script holding its NPC** just sets the action's time. The original's code path there is not fully read.
- **After a load** a script starts its current phase again: the state is saved, not the animation's place.

## Not built

- **Where the action leaves the NPC** when its animation moves the skeleton without root motion, without spawnflag `0x2000` (see [the phases](#the-phases)).
- **Spawnflag 8** (leave the corpse).
- The scenes many scripts are combined with are in [choreographed_scenes.md](choreographed_scenes.md); the cutscene camera is in [camera_tracks.md](camera_tracks.md).
- **What begins some scripts:** the NPC outputs `OnHearCombat` (Doris's cower) and `OnFoundPlayer`.
