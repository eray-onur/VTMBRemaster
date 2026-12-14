# The Tzimisce's creations (the Hollywood warrens)

Under Hollywood the player fights the Tzimisce's fleshcrafted creations. There are three classes, each with AI of its own in `vampire.dll`:

| class | template | model | where | page |
|---|---|---|---|---|
| `npc_VTzimisce` (the first creation) | `TzimisceCreation1` | `creation1/creation1_full.mdl` | hw_warrens_3 (1), hw_warrens_4 (6) | here |
| `npc_VTzimisceHeadClaw` (the second) | `TzimisceCreation2` | `creation2/creation2_full.mdl` | hw_warrens_3, hw_warrens_4 | here (not built) |
| `npc_VTzimisceRunner` (the third) | `TzimisceCreation3` | `creation3/tzim3.mdl` | hw_warrens_3, hw_warrens_4, hw_609_1 | [andrei_blood.md](andrei_blood.md#the-summon-the-piles-the-runners) |

Done so far: the first creation's fight, chase, hiding, hunt, voice and steps. Not built: the first creation's [bodies](#bodies-not-built), and the [second creation](#the-second-creation-not-built).

## The first creation

`CNPC_VTzimisce` (vtable `0x104cb934`), built on `CNPC_VBaseBoss` and the troika NPC. It picks and runs its own schedules: `SelectIdealState` `0x103bd690`, `GatherConditions` `0x103bce40`, `SelectSchedule` `0x103bb7c0`, `StartTask` `0x103ba7c0`, `RunTask` `0x103bb1e0`. Code: `game::Tzimisce` (`src/game/tzimisce.cpp`); test: `tests/test_tzimisce.cpp`.

- **Its keys are the map's.** Its `Spawn` (`0x103b9060`) forces no template, relationship or occlusion shares (the second creation and the runners force theirs). The six in hw_warrens_4 hate the player from the start (`player_reaction` `D_HT 10`). The one in hw_warrens_3 (`tzimisce`) is neutral (`D_NU 0`) until its drop ends: the `scripted_sequence` `tz_ai_seq` plays `Whole_drop` on it, held by the script meanwhile, and its end (`Shot1_End`) sends it `SetRelationship player D_HT 5`. Its `Spawn` also puts it in the melee for good (`+0x6078` 1), so the melee's distances are always its own.
- **Its template**, `TzimisceCreation1`: 270 health, a burning death, the spider chick's sound group (`SPIDERCHICK`). Its claws are its template's starting kit (`StartingEquip TzimisceCreation1`: `item_w_tzimisce_melee`, one aggravated die at lethality 15, `DMG_SUPERCLAWBITE`, impacts of the fist group). The map gives it `item_w_unarmed`, which the troika's `Activate` passes over for the kit. OpenBL reads the kit for its dice and impacts, as for the runners.
- **Its hull** is `TZIMISCE1_HULL`, 70 by 70 by 100 (hull 10; its `GetUsedHullBits` adds 0x400). It walks the node graph's links for that hull.
- **It turns** (`MaxYawSpeed`, `0x103ba020`) at 50 degrees a second idling, 300 running, and 110 otherwise.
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

It dies as any NPC with a burning death: limp, then burnt to a skeleton, and gone 10 s later ([melee.md](melee.md#ragdolls)). Its own `Event_Killed` only drops the body it carries and removes every ragdoll within 150 units ([Bodies](#bodies-not-built)).

Its model has two death-split sequences (`DeathSplit_Part1`, `DeathSplit_Part2Upper`: `ACT_TZIM_DEATH_SPLIT1` and `2`). Nothing in the class's code uses those activities; their names are only registered. They are cut content, and OpenBL leaves them out.

### Bodies (not built)

In combat, with the player farther than 160 units, it looks for a resting `prop_ragdoll` within 1024 units, picks it up (`Whole_Pickup_L`), carries it, and throws it at the player (`Whole_Throw_H`, aimed ahead of them by half their speed). One throw in twenty is a feint. A thrown body does no damage: it is a show, and an obstacle. Not built yet.

## The second creation (not built)

`npc_VTzimisceHeadClaw`: a head it fires that slows the player, a charge, and its claw. Not built yet.
