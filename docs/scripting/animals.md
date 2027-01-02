# Rats and other animals

A rat never attacks. It goes about its interesting places, or fidgets where it stands. It runs from the player when they come near and it notices them, and from whoever fires a shot whose impact it hears. That is all `vampire.dll` gives it.

There are three classes: `CNPC_VAnimal`, the base; `CNPC_VScurrying` (`npc_VScurrying`), which every rat runs; and `CNPC_VRat` (`npc_VRat`), which adds a few changes. The dog (`npc_VDog`) is in no shipped map, but it is built, for maps that have one ([below](#the-dog)).

Code: `game::Rats` (`src/game/rats.cpp`) runs every `npc_VRat` and `npc_VScurrying`. `game::NpcPlaces` takes them to their places. `game::NpcCombat` and `game::NpcReactions`' hearing leave them alone. The program prints what they do ("rat: Splinter runs from the player"). Tests: `tests/test_rats.cpp`.

## In the maps

- **Placed:** 92 rats in `ch_temple_1`, `hw_hub_1`, the warrens (`hw_warrens_1`, `_3`, `_4`), `la_crackhouse_1`, `la_hub_1`, the Malkavian maps and `sp_tutorial_1`. All are `rat.mdl`, 86 with `use_interesting 1`.
- **Made:** 56 `npc_maker`s make rats (`NPCType npc_VRat`, `StatTemplate Rat`), 53 of them `rat_swimming.mdl`. `la_hub_1` spawns its rat makers on load. In `sp_tutorial_1` the rat maker's `OnDeath` sets `G.Tut_Ratfeed`, and the bum's `OnFedUponEnd` makes a new rat.
- **Inputs** the maps use on rats: `Kill`, `ScriptHide`, `ScriptUnhide`. The classes have no outputs of their own.
- **The one `npc_VScurrying`** is `la_hub_1`'s `CabbieSewer`: hidden, with a dialogue, and `detection_distance 0`, so the player never frightens it.

## The rat

`CNPC_VRat`'s and `CNPC_VScurrying`'s spawn and constructor (`0x103ad630`, `0x103ac430`, `0x103abb00`):

- **Its template is always `Rat`**, whatever the map says: six placed rats name `NPCGeneric` and still get `Rat`. The template gives 1 health, so any hit kills it, and one point of blood ([feeding.md](feeding.md#rats)).
- **Its hull** is `RAT_HULL`, 12 by 12 by 10 units (hull 19). It finds its way by the node graph's links for that hull, which the shipped graphs carry (`UsedHullBits` has bit 19 on the rats' maps). Code: `sim::npc_hull`, `NavGraph::load(..., sim::kRatHull)`.
- **The player never blocks it** (the rat's slot `0x110`, `0x103ad6d0`): it runs through them. Stepping on a rat does nothing.
- **It never dodges, blocks or reacts to a blow**: the rat empties the troika's melee hooks. It does not turn its head apart from its body. It cannot be talked to.
- **The models:** `rat.mdl` walks and runs at 84.9 units a second; `rat_swimming.mdl` has the same sequences at 16.4. Nothing in the code tells them apart. Neither has a death sequence or a `.phy`.
- **Its voice** is the `Rat` sound group's (`sound/character/animal/rat/`), played by the generic voice slots: `death`, `pain` and the feed's `fed_upon` sounds as for any NPC. Its idle lines come as any NPC's do ([voices.md](voices.md#idle-lines)).

### Its keys

| Key | Default | |
|---|---|---|
| `detection_distance` | 256 | How near the player frightens it |
| `ignore_nosferatu` | 1 | A Nosferatu does not frighten it |
| `must_detect` | 1 | Only while it sees or hears the player |
| `fright_distance` | 128 | How far it runs from a shot |
| `fright_duration` | 5 | Seconds a shot frightens it for |

Every placed rat has these defaults. A maker's rat gets the constructor's, which are the same.

## What frightens it

Each think (`GatherConditions`, `0x103ac500`), the player is its threat when:

- they are within `detection_distance`, from origin to origin, measured in 3D;
- with `ignore_nosferatu`, they are not a Nosferatu (`GetCharTemplate` is `Player_Nosferatu`; OpenBL asks the clan);
- with `must_detect`, it sees them or hears them this think (`COND_SEE_PLAYER`, `COND_HEAR_PLAYER`: [perception.md](perception.md)).

The original meant to look again only now and then, but its timer (`+0x6678`) is never set, so it looks every think.

Then `SelectSchedule` (`0x103ac610`) picks, in this order:

1. Still frightened by a shot: it runs.
2. The player is its threat: it runs.
3. It heard a bullet's impact (`COND_HEAR_BULLET_IMPACT`): it is frightened for `fright_duration` seconds, from the shooter's place (`GetSoundReactOrigin`, `0x101b99d0`: the noise's owner, else the noise itself). Then it runs.
4. Otherwise it is idle: its places if it has `use_interesting`, else it fidgets ([below](#idle)).

## The run

`SCHED_VSCURRYING_EVADE`. The point it runs to (`TASK_VSCURRYING_FIND_EVADE_PATH`, `FindEvadePoint` `0x103acba0`) is either twice `detection_distance` from the player (512), or `fright_distance` (128) from the shot.

1. **A node to back away to** (`FindBackAwayNode`, `0x103008f0`). It walks the graph depth first from the node nearest the rat. Each step goes to a node not yet visited, farther from the threat than the node it comes from, and nearer the rat than the threat. It takes the first node at least that far away where the rat can stand. Code: `NavGraph::back_away_node`.
2. **Round that node**, up to five points are tried, and the first clear one is kept, else the node itself:
   - along the axis on which the threat lies farther off: 0 to 60 units *toward* the threat;
   - along the other axis: −80 to 80 units;
   - half a step (9) up.
3. **With no node:** a straight line away from the threat. When the line hits something, the direction turns half along the hit's normal and the distance halves, until a line is clear or the distance falls to 1. A rat in a corner makes short runs this way.

It runs there (`ACT_RUN`, within 12 units). Only `COND_LOST_ENEMY` interrupts the run, so it always finishes, and then picks again: it runs again while the player is still its threat.

**The weave** (`CAI_RatPlaneSolver`, `0x103ad270`): the rat's steering gets an extra heading, swinging 20° either side of its own every 1.5 s, begun again when the heading has moved more than 45°. *OpenBL's reading:* how that suggestion weighs against the way's was not read, so OpenBL turns the rat's steps by it.

**No point found**, or no way there: `SCHED_VSCURRYING_EVADE_FAILED`. It stands idle for 0.25 s plus 0 to 0.5 s, then 0.25 s plus 0 to 0.75 s, and picks again. Nothing interrupts it.

## Idle

- **With `use_interesting`:** its places, by the rats' own copies of the schedules (`SCHED_VSCURRYING_…`; [interesting_places.md](interesting_places.md#where-openbl-differs)). Unlike a person, it does not turn as the place faces, and a walk that fails goes straight back to the search, with no 5 to 10 second pause: at its next think, a tenth of a second on in the player's sight (OpenBL: always a tenth, so a rat stranded where no node is in reach, as one of `ch_temple_1`'s, does not search for ways every frame). The rats' places are of type `Idle`, which plays only `ACT_IDLE`. Seeing or hearing the player, or a bullet's impact, cuts its walk or its stay short.
- **Without it:** the troika's idle stance becomes `SCHED_VSCURRYING_LOITER`. It stops, fidgets (`ACT_FIDGET`) and waits until the player could see it, then picks again. While it waits, only its threat breaks in; a shot's impact does not.

## Not built

- **The troika's state machine on rats.** A rat whose `pl_criminal_flee` a crime reaches flees as a person does (`game::NpcReactions`; one of `hw_hub_1`'s has 1), but tells nobody ([reactions.md](reactions.md#animals)). Its alert investigations of sounds are not built.
- Whether a full stealth kill works on a rat. `IsValidStealthKillTarget` is always true for one (`0x103ad680`).

<a id="dead"></a>
## Dead

Everybody else falls limp as they die, by their model's `.phy` ([melee.md](melee.md#ragdolls)). The rats (`rat.mdl`, `rat_swimming.mdl`) and the cat (`cat.mdl`) ship none, and have no death sequence either.

**The original** (`vampire.dll`, read, not seen running): `BecomeClientRagdoll` finds no collision model and refuses (`0x1009032f`), so the schedule is `DIE` and not `SCHED_DIE_RAGDOLL` (`0x1028a8ec`). Its `TASK_DIE` plays the death activity to its end and stops the animation there (`0x10288fc4`): with none in the model, the animal should be left standing, stock-still. Only the feed shows a dead rat: its release has the rat dropped and lying on its side from frame 42 on, sunk halfway into the floor.

***OpenBL's:*** they fall over and lie there. `game::hitbox_ragdoll` makes the missing `.phy` from the model's hitboxes, a body to each bone that has some: the cat's trunk, head and legs; the rat's trunk and head, its legs and tail staying as they were and counting for its shape. `game::topple_spin` turns one that dies on its feet about its length with a small hop, so that it comes down on its side or its back and not on its feet; a rat drained falls from the player's hand as it lies there. A pack of rats in one model (`rat_crowd.mdl`, the Unofficial Patch's in `hw_warrens_1`) is no body and is held still. The classes: `sim::animal_npc_class`. Test: "a dead rat or cat falls over and lies there" in `tests/test_rats.cpp`.

Until 2026-12-30 nothing made them fall, and they went on with what they played, alive to look at (the owner's report). The dead of older saves fall as the game is loaded.

## Dead or unfinished in the original

None of this does anything in the shipped game:

- **The startle.** `SCHED_VANIMAL_STARTLED` runs on the NPC flag `DO_STARTLED`, which nothing sets: no code, no schedule, no template.
- **`SCHED_VANIMAL_FLEE`, `_LOITER`, `_INTERACT` and `_WAIT_AT_CROSSWALK`** are never chosen.
- **`TASK_VSCURRYING_MARK_EVADE_FAIL`** marks nothing.
- **`friendship_level`, `warn_range` and `conflict_range`** (every rat has 1, 200, 100) and the "player attacked me" flag are unused by the rats. They are the dog's ([below](#the-dog)).

## Original oddities

These look like developer slips. OpenBL keeps them, as they change little:

1. **The threat timer is never set,** so the threat is looked for every think, where a rescan was meant.
2. **The evade point leans toward the threat:** its 0 to 60 units go in the sign of threat minus node (*intent inferred*).
3. **`fright_duration` is saved as a time,** so loading a save re-bases it like a timestamp. That is harmless when the save is loaded at the time it was made.
4. **`CNPC_VAnimal::SelectIdealState`** (`0x1035fe80`), with no enemy in combat, tests `COND_SEE_ENEMY`, which cannot hold then. It prints its warning even when it handles the case.

## The dog

`CNPC_VDog` (`npc_VDog`, `0x10373400` to `0x103757f0`) is in no shipped map, though the junkyard's scripts still send three by name: `bitey_to_car`, `duke_to_stack`, `spike_to_front`. The game ships its two models (`dog_feral.mdl`, `dog_guard.mdl`) and its template (`Doggie`). The Unofficial Patch puts dogs back on two maps: Butch behind the beach house (`sm_beachhouse_1`) and one in the junkyard (`sm_junkyard_1`). Clan Quest Mod has five in East Los Angeles (`el_hub_1`): two beside Jesse, neutral, and three that attack on sight. The patch also uses the class for a pack of rats in `hw_warrens_1`, which OpenBL leaves as it was: a dog is one whose model is (`sim::dog`).

What follows was read from `vampire.dll`, not seen running.

- **Its keys.** `warn_range`, `conflict_range` and `friendship_level`, all 0 when the map gives none. Distances are from origin to origin.
- **The snarl** (`GatherConditions`, `0x10374b00`; `SCHED_VDOG_SNARL`). It sees or hears the player within `warn_range`: it stops, faces them and snarls (`ACT_SNARL`), waits 2 to 7 s, and again while they stay. Out of that range or its sight, it lets them be.
- **Too close.** The player within `conflict_range` while the snarl plays: the player becomes its enemy, in the same think (`COND_VDOG_PLAYER_TOOCLOSE`, `SetEnemy` at `0x10374e50`), whatever it thinks of them. Nothing asks whether it hates them, and the enemy stays: `ChooseEnemy` (`0x10279dd0`) looks for another only when it sees somebody it hates or this one is dead or lost (`0x10279d00`). The patch counts on it: Butch is neutral until his `OnFoundPlayer` turns him to hate. (OpenBL takes one think more, 0.1 s.)
- **What it does then:** it runs up to within 64 units of its enemy and stands by them, again and again (`SCHED_TROIKA_ATTEMPT_TO_CLOSE_WITH_ENEMY`, `0x102b0142`). It never plays an attack: the condition for one comes from the weapon in hand (`0x1026df6d`), and it has none.
- **Hurt by the player** (`0x103601a0`), it goes for them at once.
- **A friend.** `friendship_level` 5: it sits before the player (`SCHED_VDOG_MADEFRIEND`: `ACT_SIT`, 3 to 5 s, again while it notices them) and never snarls. 6: it takes no notice of them.
- **Enemies.** One it is told to hate it attacks on sight, one time in two after a snarl. One it is told to fear it runs from.
- **Idle.** It goes to its interesting places, or fidgets (`ACT_FIDGET`).
- **The bite** (`0x10374f40`, at the attack's event 3001). Nothing between its eyes and its enemy's, its weapon's melee hit lands. It neither dodges nor blocks.
- **Never chosen:** the schedules for scavenging, tipping bins and playing in trash.

**The original's dog cannot hurt anyone.** Its attack and its bite both ask for an active weapon, and its template's starting kit, `Civilian`, has the fists commented out ("only giving this on-demand"). The patch's Butch bites by a `trigger_hurt` the map ties to him, whose `OnHurtPlayer` plays the bite.

**The two by Jesse** (Clan Quest Mod, `el_hub_1`; the mod's own doing, the same in the original): hurting either turns Jesse, whose guards they are. Each has `OnDamaged ,,,0,-1,angerJesse(),`, as he has, and an NPC's `OnDamaged` fires for any hurt (`0x10265f1c`). `angerJesse` (`python/eastla/eastla.py`) makes him the boss of a fight, turns the dogs to hate and enables their bites, which are off until then. While the player infiltrates the Sabbat it does nothing.

Code: `game::Dogs` (`src/game/dogs.cpp`), its fight `game::NpcCombat`'s; `ChangeSchedule` takes the two schedules' names. The program prints what they do ("dog: plus_butch snarls at the player"). Tests: `tests/test_dogs.cpp`.

*OpenBL's:*

- A dog has the fists its kit leaves out, so it bites, for what a person of its Strength does with a punch, within 72 units of its enemy.
- One with a `trigger_hurt` tied to it (`parentname`, at any remove) bites by that alone, and attacks only while one of them is on (enabled, not hidden). With them off it does as the original's: it runs up and stands by (`Dogs::harmless`, `NpcCombat::set_harmless`). Until 2026-12-29 it lunged at the player all the same, without harm.
- Struck by somebody else than the player, it goes for them.
- The snarl a fight begins with is played once, and ends when the dog is struck or its enemy is within 64 units (or `conflict_range`).
- A dog that sits stays seated until its wait is over. In the original it sits down for a second and is on its feet again.
- Nobody feeds on a dog or kills it by stealth: both are animations for two people.
- It has no voice of its own: the game ships none, and without one it would have had a man's cries. The patch's recordings (`sound/character/animal/dog`) are used where they are found.
- What it makes of the player is not kept in a save.
