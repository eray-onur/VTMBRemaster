# The Tzimisce's creations (the Hollywood warrens)

Under Hollywood the player fights the Tzimisce's fleshcrafted creations. There are three classes, each with AI of its own in `vampire.dll`:

| class | template | model | where | page |
|---|---|---|---|---|
| `npc_VTzimisce` (the first creation) | `TzimisceCreation1` | `creation1/creation1_full.mdl` | hw_warrens_3 (1), hw_warrens_4 (6) | here |
| `npc_VTzimisceHeadClaw` (the second) | `TzimisceCreation2` | `creation2/creation2_full.mdl` | hw_warrens_3, hw_warrens_4 | here (not built) |
| `npc_VTzimisceRunner` (the third) | `TzimisceCreation3` | `creation3/tzim3.mdl` | hw_warrens_3, hw_warrens_4, hw_609_1 | [andrei_blood.md](andrei_blood.md#the-summon-the-piles-the-runners) |

Done so far: the first creation's fight, chase, hiding, hunt, bodies, voice and steps. Not built: the first creation's [obstruction push and face](#not-built), and the [second creation](#the-second-creation-not-built).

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

1. **The player out of reach** (no way led to them, and they have not moved 120 units since): it looks for a claw hint (`info_node_tzimisce_claw_left` and `_right`, hint types 14000 and 14001). No vanilla map places one, so the search always fails, and it goes to the chase's failure (below).
2. **The player out of sight** (`COND_ENEMY_OCCLUDED`): it chases where it last saw them (`SCHED_VTZIMISCE_CHASE_ENEMY_LKP`): run, run, then walk, a second's pause between each, then it waits.
3. **The pounce** (`tzimisce_pounce` 1, `CanPounce` `0x103bf660`): the player's last known place is 200 to 600 units off (in three dimensions), and its hull swept toward them meets nothing first. It faces them and plays its three pounce sequences one after another. `Whole_Biped_Scaled_pounce1` is the run-up (223 units a second), `pounce2` the leap (740), `pounce3` the landing (45). Each carries it by its own movement, and each has hit records. Then it runs at the player and swings (`SCHED_VTZIMISCE_MELEE_ATTACK1`). While it chases (`CHASE_ENEMY_TIMED`), the pounce is looked at every 2.5 s and cuts the chase short.
4. **Too far for the melee** (farther than its longest attack's reach by a fifth, and than 256 units): it chases, timed if it sees the player (`SCHED_VTZIMISCE_CHASE_ENEMY_TIMED`), else to where it last saw them.
5. **The melee.** After a swing, a pounce or a chase it waits a quarter second (`SCHED_VTZIMISCE_MELEE_IDLE`). Then `MeleeAttackChoice` (`0x103bc820`) decides:
   - an attack it can make now (it sees and faces the player, and one of its attacks reaches them from where it stands): swung at once;
   - a walk cut short by its time (2 to 3 s, `TASK_SET_INTERRUPT_TIME`): the run;
   - beyond 400 units: the run seven times in ten, else the walk;
   - beyond 200 units: the run four times in ten, else the walk;
   - nearer: the walk.
   The run (`ACT_RUN`, 227 units a second) or the walk (`ACT_WALK`, 65) goes to the player, then it faces them and swings. The swing is the troika melee's choice among its two attacks, `Whole_Attack01` (weight 60) and `Whole_Attack02` (40): those made from this distance whose swing passes through where the player stands, by their weights.

**The chase's failure** (`SCHED_VTZIMISCE_CHASE_ENEMY_FAILED`): it stops, then runs to cover from the player and waits there 15 to 20 s. With no cover it stands off, facing the player, 2 s at a time. *OpenBL's:* the cover is the nearest node within 1024 units that the player cannot see from their eyes and that a way leads to (the original's cover search was not read).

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

In combat it picks up the dead and throws them at the player. Code: `Tzimisce::select_find_body` and the body schedules; the viewer holds and throws the ragdolls.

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

### Not built

- **Its obstruction push** (`RunAI`, `0x103bdef0`). A physics object within 24 units ahead of its hull is pushed aside, across its way: its own velocity × 5 (`tzimisce_obstruction_scalar`), and 75 up (`tzimisce_obstruction_z`). OpenBL's NPCs push no physics objects yet.
- **Its face** (`OnStateChange`, `0x103ba2c0`): the expression `normal` when idle, `angry` in combat, alert or hunting, `dead` at its death. OpenBL's faces are set by dispositions, not by expressions by name.

## The second creation (not built)

`npc_VTzimisceHeadClaw`: a head it fires that slows the player, a charge, and its claw. Not built yet.
