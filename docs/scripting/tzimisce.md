# The Tzimisce's creations (the Hollywood warrens)

Under Hollywood the player fights the Tzimisce's fleshcrafted creations. There are three classes, each with AI of its own in `vampire.dll`:

| class | template | model | where | page |
|---|---|---|---|---|
| `npc_VTzimisce` (the first creation) | `TzimisceCreation1` | `creation1/creation1_full.mdl` | hw_warrens_3 (1), hw_warrens_4 (6) | here |
| `npc_VTzimisceHeadClaw` (the second) | `TzimisceCreation2` | `creation2/creation2_full.mdl` | hw_warrens_3 (3), hw_warrens_4 (4), la_bradbury_2 (1) | [here](#the-second-creation) |
| `npc_VTzimisceRunner` (the third) | `TzimisceCreation3` | `creation3/tzim3.mdl` | hw_warrens_3, hw_warrens_4, hw_609_1 | [andrei_blood.md](andrei_blood.md#the-summon-the-piles-the-runners) |

Done so far: the first creation's fight, chase, hiding, hunt, bodies, voice and steps; the second creation's head and claw, its slow, its charge, its backing off, its hunt for the player, its squad and its steps. Neither has been played against the original yet.

## The first creation

`CNPC_VTzimisce` (vtable `0x104cb934`), built on `CNPC_VBaseBoss` and the troika NPC. It picks and runs its own schedules: `SelectIdealState` `0x103bd690`, `GatherConditions` `0x103bce40`, `SelectSchedule` `0x103bb7c0`, `StartTask` `0x103ba7c0`, `RunTask` `0x103bb1e0`. Code: `game::Tzimisce` (`src/game/tzimisce.cpp`); test: `tests/test_tzimisce.cpp`.

- **Its keys are the map's.** Its `Spawn` (`0x103b9060`) forces no template, relationship or occlusion shares (the second creation and the runners force theirs). The six in hw_warrens_4 hate the player from the start (`player_reaction` `D_HT 10`). The one in hw_warrens_3 (`tzimisce`) is neutral (`D_NU 0`) until its drop ends: the `scripted_sequence` `tz_ai_seq` plays `Whole_drop` on it, held by the script meanwhile, and its end (`Shot1_End`) sends it `SetRelationship player D_HT 5`. Its `Spawn` also puts it in the melee for good (`+0x6078` 1), so the melee's distances are always its own.
- **Its template**, `TzimisceCreation1`: 270 health, a burning death, the spider chick's sound group (`SPIDERCHICK`). Its claws are its template's starting kit (`StartingEquip TzimisceCreation1`: `item_w_tzimisce_melee`, one aggravated die at lethality 15, `DMG_SUPERCLAWBITE`, impacts of the fist group). The map gives it `item_w_unarmed`, which the troika's `Activate` passes over for the kit. OpenBL reads the kit for its dice and impacts, as for the runners.
- **Its hull** is `TZIMISCE1_HULL`, 70 by 70 by 100 (hull 10; its `GetUsedHullBits` adds 0x400). It walks the node graph's links for that hull.
- **It turns** (`MaxYawSpeed`, `0x103ba020`) at 50 degrees a second idling, 300 running, and 110 otherwise.
- **Its eyes** are its model's eye position, 100 units up (`creation1_full.mdl`). It sees from there, and its throws are aimed from there.
- **It cannot dodge, block, flinch or be knocked back.** Its model has none of those sequences, though its template allows knockbacks. Struck while unarmed (by `additionalequipment`), it does not flee as other unarmed NPCs do.

### Its states

`SelectIdealState`, ten times a second:

- **Idle**: a new enemy sends it to combat. A blow, or a noise, sends it to alert, turned to where it came from.
- **Alert**: an enemy seen sends it to combat; a noise sends it hunting. *OpenBL's:* a minute without news ends it (the original's test, `vt+0x738`, was not read).
- **Combat**: a lost enemy (`COND_LOST_ENEMY`) sends it hunting. With the enemy dead or gone, it goes to alert if it sees them, else hunting.
- **Hunting**: an enemy seen sends it back to combat. *OpenBL's:* a minute without news ends it.

The player is its enemy when it hates them and sees them (its perception, or touching them), or once they strike it. Its memory of the player is OpenBL's, as `game::NpcCombat` has it: their true place for 2.5 s after it last saw them, then where it last heard them; lost after a minute unseen.

### In combat

The combat branch of `SelectSchedule` (`0x103bbb21`), in order:

1. **The player out of reach** ([below](#out-of-reach)): it looks for a claw hint (`info_node_tzimisce_claw_left` and `_right`, hint types 14000 and 14001). No vanilla map places one, so the search always fails, and it goes to the chase's failure (below).
2. **The player out of sight** (`COND_ENEMY_OCCLUDED`): it chases where it last saw them (`SCHED_VTZIMISCE_CHASE_ENEMY_LKP`) in three goes: run, run, then walk, a second's pause between each, then it waits. Each goes on where the player was going (`TASK_GET_DIRECTED_PATH_TO_ENEMY_LKP` 1, 3 and 5: their speed when last seen times that many seconds, along the node graph; the second creation's chase to where it last saw them works the same way, [below](#in-combat-1)). With no way there, the player is out of its reach.
3. **The pounce** (`tzimisce_pounce` 1, `CanPounce` `0x103bf660`): the player's last known place is 200 to 600 units off (in three dimensions), and its hull swept toward them meets nothing first. It faces them and plays its three pounce sequences one after another. `Whole_Biped_Scaled_pounce1` is the run-up (223 units a second), `pounce2` the leap (740), `pounce3` the landing (45). Each carries it by its own movement, and each has hit records. Then it runs at the player and swings (`SCHED_VTZIMISCE_MELEE_ATTACK1`). While it chases (`CHASE_ENEMY_TIMED`), the pounce is looked at every 2.5 s and cuts the chase short.
4. **Too far for the melee** (farther than its longest attack's reach by a fifth, and than 256 units): it chases, timed if it sees the player (`SCHED_VTZIMISCE_CHASE_ENEMY_TIMED`), else to where it last saw them.
5. **The melee.** After a swing, a pounce or a chase it waits a quarter second (`SCHED_VTZIMISCE_MELEE_IDLE`). Then `MeleeAttackChoice` (`0x103bc820`) decides:
   - an attack it can make now (it sees and faces the player, and one of its attacks reaches them from where it stands): swung at once;
   - a walk cut short by its time (2 to 3 s, `TASK_SET_INTERRUPT_TIME`): the run;
   - beyond 400 units: the run seven times in ten, else the walk;
   - beyond 200 units: the run four times in ten, else the walk;
   - nearer: the walk.
   The run (`ACT_RUN`, 227 units a second) or the walk (`ACT_WALK`, 65) goes to the player, then it faces them and swings. The swing is the troika melee's choice among its two attacks, `Whole_Attack01` (weight 60) and `Whole_Attack02` (40): those made from this distance whose swing passes through where the player stands, by their weights.

*OpenBL's* (`Creation::room_near`, 2027-01-02, the owner's report): it goes to where its wide box (70 units) fits nearest the player, within 48 units. No way leads to a place the box does not fit at, so a player who kept along the walls and pillars was out of its reach by every way, and it ran for cover for 20 s, over and over, and never attacked. Measured: a player standing against a wall is now struck nearly as often as one in the open. Test: "a player who stands against a wall can be got at" in `tests/test_tzimisce.cpp`.

**The chase's failure** (`SCHED_VTZIMISCE_CHASE_ENEMY_FAILED`): it stops, then runs to cover from the player and waits there 15 to 20 s. With no cover it stands off, facing the player, 2 s at a time. The cover is the base's ([below](#cover)).

### Out of reach

`COND_ENEMY_UNREACHABLE`, for both creations. When its way to the player, or to where it last saw them, cannot be found, it remembers them as out of its reach (`RememberUnreachable`; the failures at `0x10285208`, `0x102a3567`, `0x1028449f`, `0x102a3f25`). The memory holds for 3 s, or until the player is 120 units from where they were then (`IsUnreachable`, `0x102741e0`). The condition is gathered at each think while it holds, so it lasts no longer than that. While it holds, a path to the player or to where it last saw them fails at once, without renewing it (`0x102a3406`, `0x1028435a`); the walk on to where they were going (the directed path) does not check. *OpenBL's:* a walk that gets stuck for 3 s counts as no way.

### Cover

`TASK_FIND_COVER_FROM_ENEMY` (the base's `StartTask`, `0x10283558`; `NavGraph::cover_node`), for both creations. A place is cover if the player's eyes cannot see the creature's eyes there (its model's eye height). The search goes in two parts:

1. **To its side** (`FindLateralCover`, `0x102784a0`): where it stands, then 48 to 240 units to either side, across the line from the player, left before right at each step. It must be able to walk there straight.
2. **A node** (`FindCoverNode`, `0x10301720`): outward over the links it can take from the node nearest it, nearest first, within 1024 units (`CoverRadius`). At a node the player's eyes must not see its sides either: 1.4 times its half-width to either side, at its eyes. The search does not go on past a node whose squared distance to the player, times 1.5, is no more than its squared distance to the creature.

The sight traces pass through characters (the sight mask, `0x2804091`, without `CONTENTS_MONSTER`).

### Hunting

Each time it chooses while hunting: a noise sends it to the noise (`HUNT_INVESTIGATE`: it walks there and plays its idle once). Otherwise, one time in five it turns 60 degrees left, one in five right, one in twenty it roars (`ACT_ROAR_LONG`); else it walks to where it last saw the player (`HUNT_SETUP`) and from there about (`HUNT`). *OpenBL's:* the hunt's next point is a node at random within 600 units of where the player was, that a way leads to (`TASK_FIND_HUNT_PATROL_TARGET` was not read).

### Its voice and steps

Its voice is the spider chick's sentences (`scripts/sentences.txt`, `SPI_*`), played on its voice channel at volume 1, sound level 65 (`tzimisce_voice_volume`, `tzimisce_voice_attn`). The one played is chosen at random from the group.

- Half the times it chooses a schedule: `SPI_FIDGET`.
- A blow: `SPI_TAKE_DAMAGE`. Its death: `SPI_DIES`.
- Its model's events (`HandleAnimEvent`, `0x103ba410`):
  - 2 and 3 (its idles' starts), only while idle: `SPI_IDLE`, `SPI_FIDGET`;
  - 4 `SPI_RUNNING`, 5 `SPI_LAND_HARD`, 6 `SPI_ATTACK_HIT`, 7 `SPI_ATTACK_HIT_MASSIVE`, 8 `SPI_JUMP_ATTACK`, 9 `SPI_AGGRO`;
  - 2050 and 2051 (its steps): the screen shakes within 1024 units (amplitude 2, frequency 0.2, 0.2 s), and one of its six `spi_footstep_indiv_N` on its body channel at 75 dB;
  - 3003: one of its three `spi_attack_swish_N` on its weapon channel at 75 dB.

### Its death

It dies as any NPC with a burning death: limp, then burnt to a skeleton, and gone 10 s later ([melee.md](melee.md#ragdolls)). Its own `Event_Killed` only drops the body it carries and removes every ragdoll within 150 units ([Bodies](#bodies)), the one it carried included.

Its model has two death-split sequences (`DeathSplit_Part1`, `DeathSplit_Part2Upper`: `ACT_TZIM_DEATH_SPLIT1` and `2`). Nothing in the class's code uses those activities; their names are only registered. They are cut content, and OpenBL leaves them out.

### Bodies

In combat it picks up the dead and throws them at the player. Code: `Tzimisce::select_find_body` and the body schedules; the program holds and throws the ragdolls.

**Which bodies.** `FindBody` (`0x103be180`, `tzimisce_pickup` 1): the nearest within 1024 units that is at rest (each part of its velocity within 0.1) and not passed over. Then `ChooseGrabBone` (`0x103be3d0`): of its left and right forearms and feet, the one nearest the creation. Only a ragdoll has those bones, and a piece without any of them cannot be picked up. The maps' bodies are hw_warrens_3's ten `prop_ragdoll`s: security guards' corpses, whole or in pieces. hw_warrens_4 places none. *OpenBL's:* only the maps' `prop_ragdoll`s are offered, and at rest is their ragdoll asleep. Whether the original's own dead count (their ragdolls are client-side) was not read.

**When it looks for one** (`SelectFindBodySchedule`, `0x103bc4e0`, the first thing the combat branch looks at, after what it carries):
- If a way leads to the player, it looks only when they are too far for its melee, it has not just failed a search, and a roll of 0 to 99 is below 85. After a body found, the roll must be below 55.
- A body farther from it than the player is refused. So is one more than 120 degrees off the way to the player, when its distance squared is under a fifth of theirs.
- A body within 300 units is walked to (`FIND_BODY_WALK`); a farther one is run to (`FIND_BODY`).
- A failed search (no body, or the roll) waits out two schedule changes before the next. The wait ends every 10 s, at a pounce, and at each melee choice.

**The pickup.** It goes to within 80 units of the grab bone, turns to the body, and plays `Whole_Pickup_L` (`ACT_PICKUP_BODY_NORMAL_L`). Its event 2040 (`PickupBody`, `0x103bef20`) takes the body if it lies within 160 units. A `phys_animlink` holds the grab bone's body to the creation's right hand (`Bip01 R Finger1`), and the rest hangs from it. A body it cannot reach (a task failed on the way) is passed over for 20 s (`ShunBody`). An attack it can make, or the player too close for its claws, cuts the search short for the melee. *OpenBL's:* the ragdoll's grab bone is held only by its place, not its turn. It moves there over the frame's substeps, and it pins the rest through the joints.

**Carrying**, it idles and walks with the light carry (`ACT_IDLE_BODY_L`, `ACT_WALK_BODY_L`: `Whole_Idle_L`, `Whole_Carry_L` at 32 units a second), even where it would run. It has 7.5 to 10 s to throw. Each choice while carrying:
- The player dead, or the body pulled more than 160 units off: it lets go (`DROP_BODY`).
- Its time up: it turns to the player and throws (`FACE_THROW_TARGET_FORCED`).
- The player out of sight with no clear throw: it goes to where it last saw them, for at most 3 s (`CHASE_ENEMY_LKP_BODY`).
- The player too close for its claws: it lets go.
- A clear throw (`HasThrowLOS`, `0x103be630`): a line from 80 units right of its eyes to the player's eyes, through no wall (`tzimisce_throw_pos_y` -80). Facing them (within 20 degrees of the aim) it throws (`THROW_BODY`); else it turns first (`FACE_THROW_TARGET`). Once, the first time, with a roll under 5, it only feints (`ACT_THROW_BODY_FAKE`), then turns and throws for real.

**The throw** (`Whole_Throw_H`, `ACT_THROW_BODY`). It turns to the player at 200 degrees a second as it throws. Its event 3005 (`ThrowBody`, `0x103bea90`) lets the body go:
- **The aim** is where it remembers the player, plus half a second of their way over the ground, 48 units up.
- **The direction** is turned to within 20 degrees of its facing.
- **The speed** is `tzimisce_throw_power` (0.007) times the distance squared, at most 1000. The upward speed gains `tzimisce_throw_hds` (0.0008) times the distance squared. At 300 units: 630 forward and 72 more upward.
- **The velocity** is given to every part of the ragdoll.

A thrown body does no damage of its own: `ThrowBody` hurts no one, and a ragdoll's impacts are not damage in OpenBL. Then it waits a quarter second or a little more.

**Its death** lets go of what it carries and removes every ragdoll within 150 units (`Event_Killed`, `0x103be010`). A hunt that begins while it carries drops the body too.

### What is in its way

Each think, before its AI, it pushes aside the physics prop in its way (`RunAI`, `0x103bdef0`; `game::Tzimisce::push_obstruction`):

- **The prop** (`FindObstruction`, `0x103c0160`): its own box, 4 units up, swept 24 units along its facing (`tzimisce_obstruction_lookahead`, `MASK_NPCSOLID`). What the sweep meets first counts if it is not the world, passes a check of the creature's (`vt+0x114`, not read through) and has a physics object. *OpenBL's:* only a physics prop counts, and not debris, which lets NPCs through anyway. Its thrown ragdolls are not pushed, since OpenBL's ragdolls are not physics props.
- **The push** (`PushObstruction`, `0x103c05e0`): its velocity (`CBaseAnimating::GetVelocity`) turned to its right, at the same speed. If a line that long from the prop's origin meets something, the push goes to its left instead. The direction × 5 (`tzimisce_obstruction_scalar`), plus 75 up (`tzimisce_obstruction_z`), is added to the prop's velocity (`IPhysicsObject`'s `AddVelocity`, `vt+0xa4`). Walking at 150 units a second, it flings a prop sideways at 750.
- **Standing still** facing a prop, it only lifts it, by 75 a think, against gravity's 80.
- *OpenBL's:* its velocity is its move since its last think. That slot is `AddVelocity` by its other use (a thrown object's spin, as in HL2's grenade code), not read in `vphysics.dll`.
- No map has a loose prop near a first creation: `hw_warrens_4`, where all six stand, has none.

### Its face

Its face never changes, in the original as in OpenBL. Its `OnStateChange` (`0x103ba2c0`) pulls an expression on each change of state: `normal` for idle, `angry` for alert, combat or hunting (state 11), `dead` at its death. That goes through `CBaseCombatCharacter::SetExpression` (`0x10106580`): 0.15 s in, held 0.7 s, 0.15 s out, at full strength. But `AddScriptedExpression` (`0x101067e0`) skips a name its character's table lacks (`0x101068ed`), and this one's table lacks all three:

- A character's table is filled from two files (`ReloadExpressionsForMyModel`, `0x10106c40`): `expressions/<model>_expressions.vfe`, the model's name stripped of its folders and extension (`Q_FileBase`, `0x100b6510`), then the shared `expressions/expressions.vfe`.
- For `creation1_full.mdl` the first is `creation1_full_expressions.vfe`, which does not ship. Its expressions ship as `expressions/creation1_full.vfe`, which nothing loads ([CONTENT_ISSUES.md](../CONTENT_ISSUES.md#6-models-and-particle-effects-referenced-by-maps)).
- The shared set has no `normal`, `angry` or `dead` (its nearest are `Neutral` and `Anger`).

OpenBL loads faces from the same two files, and pulls nothing either.

## The second creation

`CNPC_VTzimisceHeadClaw` (vtable `0x104cc564`), built on `CNPC_VBaseBoss` and the troika NPC. Unlike the first creation it has little AI of its own: its `SelectSchedule` (`0x103c1610`) picks between its two weapons and hands the rest to the troika's melee and ranged selectors (`0x102b6c30`, `0x102b7fc0`), with three schedules of its own. Code: `game::TzimisceHeadClaw` (`src/game/tzimisce_headclaw.cpp`); test: `tests/test_tzimisce.cpp`.

- **Its Spawn** (`0x103c1b90`) forces its template (`TzimisceCreation2`), its relationship to the player (`D_HT 10`: it hates the player whatever the map says) and its occlusion shares (all to the chase).
- **Its template**, `TzimisceCreation2`: a burning death, the `TC_FatGuy` sound group (its pain and death), Brawl 1, Dodge 3.
- **Its two weapons** are its template's starting kit (`StartingEquip TzimisceCreation2`). The head is `item_w_tzimisce2_head`: two lethal dice at lethality 12 (`Ranged_Combat`, `DMG_BULLET`), and it fires a projectile. The claw is `item_w_tzimisce2_claw`: one lethal die at lethality 12 (`Close_Combat_Brawl`, `DMG_SUPERCLAWBITE`). It starts with the head out. A blow lands with the dice of the weapon out: the head's for its bolts and for the charge, the claw's for its swings.
- **Its hull** is `TZIMISCE2_HULL`, 50 by 50 by 100 (hull 11; `GetUsedHullBits` adds 0x800). It walks the node graph's links for that hull.
- **Its eyes** are its model's eye position, 65 units up (`creation2_full.mdl`).
- **It walks.** Its model has no `ACT_WALK` or `ACT_RUN`. Its `SetActivity` (`0x103c1cd0`) turns `ACT_WALK` into `ACT_TZ_WALK2` while it has an enemy (`Walk` and `WalkAggressive`). OpenBL also uses that walk for its runs (*inferred*: how the original finds a run on this model was not traced).
- **It never dodges or blocks** (its `vt+0x510` says no), and it never flees. It is knocked back by the model's own `TC2_KnockBack_*` sequences, and a knockback cuts short what it was doing.

### Its states

The base's states (not read), as for the first creation but without the hunt:

- **Idle**: a new enemy sends it to combat. A blow or a noise sends it to alert, turned to where it came from.
- **Combat**: lasts while the player is its enemy. With the player lost (a minute unseen) or dead, it goes to alert.
- **Alert**: seeing the enemy sends it back to combat. *OpenBL's:* a minute without news ends it.

The player is its enemy once it sees them or touches them. Its memory of the player is `game::NpcCombat`'s.

### In combat

`SelectSchedule` in combat:

1. **Struck by its own bolt from 240 units off or farther** (`COND_SHOULD_CHARGE`): the charge. That condition cuts short every one of its schedules (`BuildScheduleTestBits`, `0x103c16f0`).
2. **The claw out**: the troika's melee selector (below).
3. **The head out**: while its slow is on the player, it walks at them (`SCHED_TROIKA_MELEE_ADVANCE`), the head still out. It does so four times in ten besides (`RandomInt(0, 100) < 40`). Otherwise, the troika's ranged selector.

**The ranged selector, with the head out** (`0x102b7fc0`, as it goes for this creature):

- Still holding a place in the melee: the claw.
- The player within 100 units (`COND_TOO_CLOSE_FOR_RANGED`) and a place in the melee to be had: the claw.
- Its shots spent: to cover, to fake a reload ([below](#its-head)).
- Within 150 units (the head's least range, `COND_TOO_CLOSE_TO_ATTACK`), its next shot due: three times in four the step back and shot (`SCHED_TROIKA_STEP_BACK_RANGE_ATTACK1`), which its `TranslateSchedule` turns into its plain shot. The step back's test (`0x102b7f40`) turns down only a model whose `ACT_WALKB` is sequence 0, and this one has none at all (-1), so the test lets it by. (It would turn it down under `COND_STOP_BACKUP`, `0x2c`, too, but nothing in `vampire.dll` sets that: the troika's gather, `0x102b2bec`, only keeps it, once set, while the player is within 45 degrees of its facing.) Otherwise, a quarter of the time it takes out the claw and goes at the player (`SCHED_TROIKA_ADVANCE_FOR_MELEE`); else it shoots all the same.
- Within 150 units, its next shot not yet due (`COND_WAITING_ATTACK_TIME`: the head's `CanAttack`) or another character in its [line of fire](#its-line-of-fire) (`COND_WEAPON_BLOCKED_BY_FRIEND`): three times in four it backs away. Otherwise the claw and up to the player, if a place in the melee is to be had; else it runs away. In a fight its shot's schedule waits out its next shot, and only the player's death cuts that short, so it chooses while waiting only rarely.
- Unseen: to where it last saw them (`SCHED_TROIKA_CHASE_ENEMY_LKP`), its occlusion shares being all chase. Unseen and [out of reach](#out-of-reach): it waits for them to show (below).
- Another character in its [line of fire](#its-line-of-fire) for 2.5 s (`COND_EXTENDED_BLOCKED_BY_FRIEND`): it waits for a clear shot (`SCHED_TROIKA_MOVE_FOR_CLEAR_SHOT_NOEX`).
- Farther than 1024 units (the head's greatest range): after them (`SCHED_TROIKA_CHASE_ENEMY`).
- Otherwise: a shot (`SCHED_TROIKA_FORCED_RANGE_ATTACK1`, which nothing but the player's death or the charge cuts short).

The near ranges count only while it sees the player (Source gathers attack conditions under `COND_SEE_ENEMY`).

**Backing away** (`SCHED_TROIKA_BACK_AWAY_FROM_ENEMY`): it stops and faces the player, then steps back for 1.5 to 3 s (`TASK_WAIT_FINISH_SET`, `_ADD_RANDOM`). With no `ACT_WALKB`, the step back (`0x102a68df`) turns it about and walks it away from them. A step it cannot take fails to running away. A new enemy, or a shot or swing it can make, cuts it short. *Inferred:* OpenBL walks it 40 units for each second of the step, straight away from the player, and checks at the start that it can walk that far.

**Running away** (`SCHED_TROIKA_RUN_AWAY_FROM_ENEMY`): it stops and notes where the player is. Then it walks (its run) to a node at least 64 units from there, found over links that lead ever farther from the player (`FindBackAwayNode`, `0x103008f0`). Only a new enemy cuts it short. With no such node, it stands off.

**Standing off** (`SCHED_TROIKA_STANDOFF`): it idles 2 s, facing the player.

**The chase to where it last saw them** (`SCHED_TROIKA_CHASE_ENEMY_LKP`): it walks there. Then it walks on to where the player would be by now (`TASK_GET_DIRECTED_PATH_TO_ENEMY_LKP_RND` 2.5, `0x102a3d48`; `TASK_WALK_PATH_HUNT`). That is their speed when last seen, times 1.25 to 2.5 s, spent along the node graph from the node nearest where they were. Each step goes to the neighbour that lies most along the way they were going, if any lies along it at all. The way back to a first node behind that place, and on past it again, is not counted. A player only heard, or standing still, leaves it where it is. Its hunting walk is its walk (its model has no `ACT_HUNT_WALK`). Then it looks about (its idle: its model has no `ACT_ALERT_FIDGET_AGRO_LOOKAROUND`) 3 to 6 s, idles up to 1 s more, and waits 10 to 30 s. With no node near, the chase fails.

**Waiting for them to show** (`SCHED_TROIKA_WAIT_FOR_OCCLUDED_ENEMY`), facing where it last saw them throughout but in the step back: it idles 3 to 7 s, looks about 1 to 4 s (its idle: no `ACT_ALERT_FIDGET_AGRO_LOOKAROUND` in its model), idles up to 1 s more, steps back 0.5 to 1 s, and waits up to 4 s. Then `_LOOK`, which a step back that fails goes to as well: it looks about 3 to 6 s, idles up to 1 s and waits 3 s, then again with a wait of 2 s, then `_LOOK_DONE` waits 0.1 s and it chooses anew. Seeing the player, an attack it can make, the player dead or lost, or the player out of reach cuts either short. It is chosen only while the player is out of reach, so it is chosen again at every think until that is forgotten; only then does it run on. Its walks at the player, four times in ten that it chooses, renew the memory once it is forgotten, so the wait runs through only when it was the schedule under way then.

**The chase's failure** (`SCHED_TROIKA_CHASE_ENEMY_FAILED`, after a chase or the claw's advance fails): it stops and waits 0.2 s. Then it walks to [cover](#cover) from the player, faces them, idles and waits 1 s. With no cover, or a way it cannot walk, it stands off. A new enemy, the player dead or lost, or a shot or swing it can make, cuts it short.

**The melee selector, with the claw out** (`0x102b6c30`): first it holds or takes one of the melee's two places, shared with the NPCs that fight the player ([melee.md](melee.md#places)). Its own `EnterMelee` (`0x103c19e0`) takes a place whatever the distance; its `MustLeaveMelee` (`0x103c1b10`) leaves when it is 200 units off with the places full, or when its place was taken. Then:

- With no place to be had: it waits 1 to 3 s.
- The player unseen: it leaves the melee and takes out its head (`SCHED_TROIKA_SWITCH_TO_RANGED`: the head, then a wait of 1 to 2 s).
- A swing it can make (`COND_CAN_MELEE_ATTACK1`: facing the player and one of `Attack1` or `Attack2` reaching them, as the troika chooses): it turns to them and swings. Each swing grunts (`Exert_Heavy_1` to `3`, body channel, 75 dB).
- The player more than 64 units above it for 3 to 4 s, farther than its longest swing by a fifth and 256 units, out of reach, or its walk's 2 to 3 s up: it leaves the melee and takes out the head.
- Within its swings' reach: it stands half a second, facing them.
- Otherwise: it walks at them, to within 100 less up to 64 units, for 2 to 3 s.

### Its head

**The shot** (`HeadHandFullAttack`, 2.53 s): it turns to the player and plays the attack. Its event 3031, at about half way, fires the head (`CWeaponRanged`'s fire, `0x102387b0`):

- the sound `Fire_Sluge.wav` (`attack_npc`);
- one bolt, aimed at where it thinks the player is, at their chest (no lead), off by up to 0.026 each way (Source's spread);
- the bolt leaves 56 units up (*OpenBL's*, `game::NpcCombat`'s muzzle height);
- no muzzle light. The fire marks it `EF_MUZZLEFLASH` (the head names no `muzzleflash_particle`), but `client.dll` lights a flash only from a model's first attachment (`0x100933d1` checks the attachment count), and `creation2_full.mdl` has none.

Then it idles up to a second more. It waits for its next shot, which may come 0.25 s after the last (the head's rate), plus a pause of 0.25 to 0.5 s times the square root of the distance over 120 (`0x102c5730`). Its clip is never emptied, so it never truly reloads.

**The fake reload.** Like every troika NPC, it fakes a reload now and then (`debug_allow_fake_reload`, 1). It counts its shots down (`m_iFakeReloadCount`, +0x65f0) from a number set at its spawn (`0x1029a556`) and anew at each fake reload (`0x102c54c0`). That number is drawn from its template's `NpcFakeReloadCountMin` to `NpcFakeReloadCountMax`. `TzimisceCreation2` has `NPCGeneric`'s 8 and no max, so it is 8. Each shot takes one off (`FireBullets`, `0x10268919`). With none left, the ranged selector's check (`0x102b8620`) comes after the melee's two choices and before the rest:

- `SCHED_TROIKA_HIDE_AND_FAKE_RELOAD1`: it stops, finds cover from the player and walks there (its walk: it has no run).
- `_RELOAD2`: it faces the player and plays `ACT_RELOAD_FAST`. Its model has none, so the reload is over at once (*inferred*: how the original's task ends without the sequence was not read).
- With no cover to be had, it reloads where it stands (`_RELOAD1`'s fail schedule). A heavy blow cuts either short.
- The cover is the base's [search](#cover), from where it stands.
- In `hw_warrens_4` it can reach only four nodes, all in view of a player in its arena, so there it fakes the reload where it stands. A player outside the arena can leave it a node to hide at.

**The bolt** (`CVampireProjectile`, `0x101ee850`) flies straight at 1150 units a second, with no gravity, trailing `Tzim2_launch_emitter`. The program draws its `projectile_model`, `bolt.mdl`, along it, nose first. While the player's Celerity is 3 or more it is slower, as other shots are ([disciplines.md](disciplines.md#celerity)). Meeting the world, it is gone, with the impact and hole of the `bullet` group. Meeting the player's box, the player's hitboxes decide its damage, as for any shot ([melee.md](melee.md#a-shots-damage)). Then it tells its creature, which slows them. Meeting another character's box first, it stops there too (its `Touch`, `0x101eec30`, takes any entity but a trigger or another projectile), and its damage is theirs, as an NPC's shot on an NPC. Its creature is told, but slows only the player (`OnProjectileImpact` returns at once for anyone else).

### Its line of fire

While it sees the player with the head out, the player within the head's ranges (150 to 1024 units) and within 60 degrees of its facing, it checks its line of fire (`CheckAttacks`, `0x1026dfd0`; the head's `WeaponLOSCondition`, `0x1024f3d0`). That is a line from its muzzle to the player's chest, through what stops a shot (`MASK_SHOT`), past itself:

- Another character on it, one it does not hate, blocks it (`COND_WEAPON_BLOCKED_BY_FRIEND`). *Not built:* telling them apart. In OpenBL any NPC blocks it, one it hates too.
- Blocked, it stays so 1.5 s after the last blocked look. Its shot's and swing's conditions are cleared meanwhile.
- Blocked without a break for 2.5 s from the first blocked look, it is blocked long (`COND_EXTENDED_BLOCKED_BY_FRIEND`) until the 1.5 s are out.

What it does about it:

- Within 150 units: as while its next shot is not yet due (backing away, the claw, or running away).
- Farther, before the 2.5 s: it shoots all the same. The selector returns nothing, the base's `SCHED_TROIKA_RANGE_ATTACK1` becomes the forced shot, and the head strikes whoever is in the way.
- After the 2.5 s: `SCHED_TROIKA_MOVE_FOR_CLEAR_SHOT_NOEX`. Its circling there (`TASK_CIRCLE_ENEMY_FULLCYCLE`) is `TASK_SET_ACTIVITY ACT_IDLE` for this creature (its `StartTask`, `0x103c1820`), so it idles and chooses again at its next think. It stands while the way stays blocked.

Its eyes (65 units up) and its muzzle (56) are close, and characters stop its sight (`FVisible`'s mask), so one standing between it and the player usually hides the player from it altogether. Then none of this applies. Only one partly in the way, lower than its eyes' line (on a lower step, or a smaller body), blocks the shot alone.

**The slow** (`OnProjectileImpact`, `0x103c1d80`):

- The player takes 500 Encumbrance from that creature (`BeginSlowEntity`), unless it already slows them.
- It lasts 5 to 8 s from this hit; each hit starts it again.
- `CPlayerMove::SetupMove` (`0x10186120`) divides the player's move by the Encumbrance over the `encumbranceMod` of their Strength (rules.txt's `Physics_Hand`: 50, 60, 70 ... 140). The quotient is a whole number. With one creature's 500, the player moves at a tenth of their speed at Strength 1 and a third at Strength 9 or 10. It does not apply while the physics hand holds something, which has its own slow.
- Two creatures slow twice over.
- Each hit plays `Sluge_Hit.wav` on the player's body channel and `Sluge_Affected.wav` on their channel 3, 75 dB.
- While the slow holds, `Tzim2_player_emitter` runs along the player's spine and `HUD_Tzim2_emitter` runs in the middle of the screen.
- At its end (`ClearSlow`, `0x103c2230`, each think), or at the creature's death, the Encumbrance comes off, the affected sound stops, and both particles are removed at once.
- *OpenBL's:* a new map or a loaded game starts with no Encumbrance, since the creatures' slow is not saved with them. A creature removed from the world takes its slow with it. (As read, the original's removal leaves the slow on.)

### The charge

`SCHED_TZIMISCEHEADCLAW_CHARGE`. It turns to the player and walks to within 240 units of them. Then it plays `ChargeAttack` (`ACT_TZHC_CHARGE`, 1.85 s), whose own movement carries it about 370 units, but only up to the player: it runs into them and stops there, as Source's `AutoMovement` stops at whoever it meets (*inferred from the Source SDK*; OpenBL's walking steps aside instead). The charge's blow (0.4 to 0.52 of the sequence) strikes with the head's dice, the weapon still out, and knocks the player back (`ACT_KNOCKBACK_BIGUPPERCUTRIGHT`). Then it takes out its claw. The player's death, or being too far for the melee while it holds a place, cuts the charge short. If there is no way to the player, it stands half a second.

### Its steps

Its walk's events 2050 and 2051 (`HandleAnimEvent`, `0x103c1540`) shake the screen within 1024 units: amplitude 1.3, frequency 0.2, 0.2 s. They also play its `Footstep` (`0x103c2640`) on its body channel, volume 1, 75 dB: for 2050 one of `Foot_Step3` and `4`, for 2051 one of `Foot_Step1` and `2` (`character/monster/TC_FatGuy/`).

### Its death

The base's: its slow ends (`Event_Killed`, `0x103c1d50`), and it gives up its place in the melee. Then the template's burning death, or a body gone limp.

### Its squad

The second creation joins its `squadname` (`hw_warrens_3`'s `tz` and `tz4`, `hw_warrens_4`'s `tz4`, with runners; `la_bradbury_2`'s `fatguysteam`), and its memory of the player is its squad's ([squads.md](squads.md)):

- What it sees, and where the player is when they strike it, goes into the squad's memory.
- A squadmate's sighting it had not known of makes the player its new enemy ("learns of the player from its squad"), wherever it stands. The place and time are the squad's.
- While its squad sees the player (`COND_SQUAD_SEE_ENEMY`), its idle, alert, last-known-place chase and waits are interrupted, and the occluded choice takes `SCHED_TROIKA_CHASE_ENEMY_SQUAD` over the chase to where it last saw them: tolerance 24, a run at the player, `ChaseFailed` if no way is found. Out of reach, it still waits.

The first creation's class never joins a squad (its `Spawn` gives it no `bits_CAP_SQUAD`), so `hw_warrens_4`'s first creations in `final_squad`, `tz3` and `tz5` fight alone, as in the original.
