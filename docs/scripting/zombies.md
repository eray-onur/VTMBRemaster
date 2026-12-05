# Zombies

`npc_VZombie` (48 placed in 4 maps) and the makers that spawn them, `npc_maker_zombie` (114 in 6 maps): the Hollywood cemetery's risen dead, the crackhouse's plague victims, the hospital's, and the Giovanni crypt's.

Read from `vampire.dll`: `CNPC_VZombie` (`NPC_VZombie.cpp`, vtable `0x104d1d3c`), `CNPCMaker` (vtable `0x1049f404`) and `CNPCMaker_Zombie` (`0x104a0bbc`). Tests: `tests/test_zombies.cpp`.

## The makers

`npc_maker` and `npc_maker_zombie` make the NPC whose keys they carry: of class `NPCType`, named `NPCTargetname`, where the maker stands. In the original the maker is itself an NPC entity that parses every child key, and it builds each child by parsing its own key block again. Code: `NpcMaker` in `src/sim/logic.cpp`.

### When it makes one

- **Enabled** (not `Flag_StartDisabled`, or the `Enable` input), it thinks. `Enable` makes one at once (`0x1034b490`). `Disable` stops it and `Toggle` turns it the other way.
- **The think** (`0x1034bbf0`) makes one, then thinks again:
  - after `SpawnFrequency` seconds, when it made one or already has `MaxLiveChildren` alive;
  - after one to two seconds, when something else held it up.
- **`MaxNPCCount`** is how many the think makes in all. With `Flag_InfChild` it never runs out. Once it has run out (`IsDepleted`, `0x1034b430`) the think stops and `Enable` does nothing.
- **The `Spawn` input** makes one now. It asks every check below, but not `MaxNPCCount` (`0x1034b500`).
- **A map start:** an enabled maker first thinks after `SpawnFrequency`; a zombie maker adds one to two seconds (`0x1034cc60`).

### What can hold it up

`CanMakeNPC` (`0x1034b580`), in this order:

1. **`MaxLiveChildren`** of its children are alive. 0 or less means any number.
2. **A cutscene hides what is in its way** (`events_world`'s `HideCutsceneInterferingEntities`, until `Unhide…`).
3. **`Flag_NPCClip`:** the maker is within the player's potentially visible set. Despite its name, it means "only where the player cannot see".
4. **`Flag_ViewCone`:** the maker is in the player's view cone: ahead of the eyes, and within a cone of 0.5 from a point 40 units behind them. No line of sight is asked. The maker's own cone factor is 0 until it has made one, so its first child may appear in view.
5. **`MinPCDistance`:** the player is nearer than this. It is 0 in every shipped map.
6. **Someone stands on the spot:** the player or a living NPC within a flat box 34 units each way at the maker's height.

A zombie maker asks one thing first (`0x1034d0a0`): the player must be within its `remove_distance` (1024 if not given). The measure is the three distances along the axes added up, times 0.9.

### What the child gets

- Every key of the maker but the maker's own.
- `spawnflags` 4 (it falls to the ground), or 516 with `Flag_Fade`. `Flag_InfChild` sets `Flag_Fade` too.
- `OnSpawnNPC` fires with the maker as the activator.
- A zombie maker's child (`0x1034d140`) also gets:
  - `item_w_zombie_fists`, whatever `additionalequipment` says (58 makers name `item_w_fists_zombie`, which is no item);
  - its AI type from `Flag_ZombieAIType` ([below](#ai-types));
  - a burst of earth, `Zombies_spawning_emitter`, at the maker for 15 seconds;
  - shown and thinking, whatever `StartHidden` says.

### When a child goes

`DeathNotice` (`0x1034bc90`):

- **Killed:** `OnNPCDied` fires, then `OnLastNPCDied` if the maker has run out.
- **Removed while alive:** the maker gets that one back to make again.

### Keys the original never reads

`Flag_IsGlobalSpawner`, `Flag_UseGlobalSpawnerSettings` and `NPCSquadname` are in the maps and not in the DLL. `Flag_NoDrop` is read only by the flesh-pile maker.

### Where OpenBL differs

- **The PVS test** uses the middle of where the NPC would stand; the original tests the maker's bounds.
- **The child's name:** the original spawns it under the maker's name and renames it after. OpenBL names it first.
- **The corpse fade** (`spawnflags` 0x200) is not built.
- **A think never runs twice in a tick.** With `SpawnFrequency` 0 the original thinks again the next frame.
- **Not built:** removing a maker that has no model.

## Two NPC inputs the zombie maps use

- **`TakeDamage N`** (`0x102c29a0`): N points of plain damage from the activator. The cemetery's three shot zombies take 500 so.
- **`DisableThink 1`** (`0x1029f2a0`): the NPC's think is skipped. It does nothing and keeps what it plays, until `DisableThink 0`. The Giovanni crypt's two zombies wait this way for their doors. OpenBL: no system takes an NPC held so.
