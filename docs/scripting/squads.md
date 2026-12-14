# Squads

NPCs that share a `squadname` fight as one. A squad shares one memory of its enemies, as `vampire.dll`'s `CAI_Squad` does: where an enemy was last seen, and when, belong to the squad, whoever saw them. When one member sees the player, the rest come. OpenBL builds this in `sim::Squads` (`openbl/sim/squads.hpp`), which `World` owns. The human fighters and runners (`game::NpcCombat`), the second Tzimisce creation (`game::TzimisceHeadClaw`) and the zombies read and write it.

## Who is in one

Across the shipped maps, 944 entities name a squad. Most of them are:

- 393 `npc_VHumanCombatant` (the Chinatown temple and Lotus Blossom, the Hollywood hub, Bradbury, the Ash sewer).
- 153 `npc_maker` and 114 `npc_maker_zombie`. A maker gives what it makes its own keyvalues, `squadname` among them, so what it makes joins the maker's squad. Its `NPCSquadname` is never read.
- 84 `npc_VCamera` and 5 `npc_VCameraSecurity`.
- 45 `npc_VZombie`, 44 `npc_VGhoulCroucher`, 18 `npc_VSabbatGunman` and 16 `npc_VVampire`.
- In the Hollywood warrens, the Tzimisce creations with the runners:
  - `hw_warrens_3`: the second creation in `tz` and `tz4`, with runners.
  - `hw_warrens_4`: the second creation in `tz4`, with runners. The first creations in `final_squad` (with two flesh piles), `tz3` (with a runner) and `tz5`.
  - `la_bradbury_2`: a second creation in `fatguysteam`.

### Joining

- **When made.** `ReadyNPC` puts an NPC in its `squadname`'s squad and makes the squad if there is none. Only classes whose `Spawn` adds `bits_CAP_SQUAD` (0x4000000) join:
  - `CNPC_VHuman`'s `Spawn` (`0x10384690`) adds the flag for every class built on it.
  - The animals, the cameras, the dogs, Ming Xiao and his tentacle, the second Tzimisce creation, the runners and the zombies add it themselves.
  - **Never join:** the pedestrians (`npc_VPedestrian`, `npc_VDialogPedestrian`), the first Tzimisce creation (`npc_VTzimisce`), werewolves, `CNPC_VGuard1`, hunters, rats, bat swarms, frenzy shadows, molemen, the Sheriff's swarm and the bosses' base. So the first creations in `hw_warrens_4`'s `final_squad`, `tz3` and `tz5` each fight alone.
  - `sim::squad_class` lists the joining classes.
- **Names** match without case. A squad keeps the name it was made with.
- **16 listed.** A squad lists 16 members. The 17th to join takes the last listed place ("Error!! Squad %s is too big!!! Replacing last member"). The member it replaces stays in the squad and keeps sharing its memory, but is no longer listed, so `logic_squad_condition` does not ask it. Three shipped squads are bigger: `ch_fulab_1`'s `guards` (19), `ch_zhaos_1`'s `tong_squad` (17) and `sp_giovanni_4`'s `squad_zombie` (31).
- **`TweakParam`** `SQUAD <name>` (`ProcessTweakParam`, `0x1029aa10`; the key at `0x1029a930`) takes an NPC out of its squad and puts it in the one named, of any class. Its text is cut at spaces and commas; a text with fewer than two words is refused with the original's error.
- **Leaving.** A member leaves its squad at its death (`0x10265d5c`). OpenBL also drops one that is removed.
- **Followers** may not be in squads. `SetFollowerBoss` on an NPC in a squad is refused (`0x102c4580`) with the original's warning: "%s - Followers can not be in squads.  This functionality not implemented."

## What a squad shares

- **One enemy memory.** A member's `GetEnemies` (vt+0x874, `0x10273e10`) returns the memory at +0x5d88. For a squad member that is the squad's own memory (`CAI_Squad` +8). `BestEnemy` picks from that memory, so a member takes for its enemy anyone a squadmate saw that it hates, however far off it stands.
  - A sighting moves where an enemy is known to be only when it is 12 units or more away from the last place. When the enemy was last seen is updated with every sighting.
  - For 2.5 s after a sighting, the memory follows where the enemy truly is (`AI_DEF_FREE_KNOWLEDGE_DURATION`).
  - An enemy unseen for 60 s is forgotten (`AI_DEF_ENEMY_DISCARD_TIME`), and so is a dead one.
- **Cut off.** A member cut off from its squad (`m_iSquadDisconnected`, +0x5bb0, above 0) has no squad and an empty memory. The count goes up at `0x1026d050` and down at `0x1026d0c0`, so each cut needs its own reconnect. What cuts a member off:
  - Mesmerize and Forgetful Mind: `TASK_DISCONNECT_FROM_SQUAD`, `0x102a5370`.
  - Possession: `DoPossession`, `0x102c5200`.
  - In each case the hit's end reconnects it (`0x101def94`, on flag 0x800000).
- **A squadmate is never an enemy.** `UpdateEnemyMemory` (`0x102709c0`) refuses an entity in the NPC's own squad. OpenBL's `NpcCombat` never takes a squadmate for a foe, and the Dominate and Presence target rules count one as a friend (`sim::discipline_targets`).
- **`COND_SQUAD_SEE_ENEMY`** (0x31; set at `0x102b2787`, in `0x102b2730`): the NPC is in a squad and has an enemy, and the squad's memory saw that enemy within the last 0.2 s.
  - Schedules use it to break off a lone search: the troika's `_CHASE_ENEMY_LKP` and `_MELEE_ADVANCE_NR_LKP` interrupts.
  - The occluded choice (`0x102b8320`) then takes `SCHED_TROIKA_CHASE_ENEMY_SQUAD`. That is a run straight at the enemy (`TASK_GET_PATH_TO_ENEMY`, `TASK_RUN_PATH`, relaxed animations).
- **A new enemy passed on** (`CAI_Squad::SquadNewEnemy`, `0x103161a0`). Each member still in the squad that has another enemy (or none), does not see its own, and uses the squad's memory is given the enemy and `COND_NEW_ENEMY`.
  - For NPCs on the plain base, the ideal-state choice (`0x1026f590`, vt+0x730) passes it on.
  - The troika NPCs override that slot (`0x102ad340`), which passes nothing on. Their combat `SelectSchedule` (`0x102ae920`) passes it on only when NPC flag 0x2000 of +0x14bc is set.
  - Since the shared memory already gives every member the enemy through `BestEnemy`, OpenBL builds the memory and not the passing-on (below).

## How OpenBL builds it

Squads follow [decision 7 of the architecture](../ARCHITECTURE.md): the result does not depend on thread scheduling or on the order NPCs update in.

- **Read-only during updates.** While the NPCs update, a squad's memory is only read, as it stood when the world's step began.
- **Own report slot.** What an NPC sees, it writes into a report slot that belongs to it alone (`Squads::report_seen`).
- **Merge between steps.** At the start of each `World::advance`, `Squads::advance` does the following, in id order:
  - NPCs met for the first time join their squads.
  - The dead and the removed leave.
  - The reports are merged into the memories.
  - The memories are refreshed: the 2.5 s of true positions, and the 60 s and death discards.

  No NPC's update writes what another's reads.
- **One step behind.** A member learns of a squadmate's sighting at the next step, 1/60 s later. That is well inside the original's own think intervals.

What each controller does with it:

- **Human fighters and runners** (`game::NpcCombat`):
  - The player, or an NPC it hates, is a foe candidate once its squad remembers them, however far off.
  - It reports what it sees.
  - Not seeing its foe, it takes the squad's newer news of where they are.
  - While its squad sees them, it gives up a lone search and chases (OpenBL's fighters always chase, see [melee](melee.md)).
  - Once it has given up a hunt, only news newer than that brings it back.
- **The second Tzimisce creation** (`game::TzimisceHeadClaw`):
  - It reports what it sees and where the player is when they strike it.
  - Its squad's news makes the player its new enemy ("learns of the player from its squad").
  - `COND_SQUAD_SEE_ENEMY` interrupts its idle, alert, last-known-place chase and waits.
  - Its occluded choice takes `ChaseSquad` (`SCHED_TROIKA_CHASE_ENEMY_SQUAD`: tolerance 24, a run at the player; failing, `ChaseFailed`).
- **Zombies:** a hating zombie takes the player for its enemy when its squad remembers them, reports what it sees, and reports a strike.
- **Not in squads:** the first creation, `game::Tzimisce` (its class never joins).

### Entities and script

- **`logic_squad_condition`** (`CLogicSquadCondition`, `la_ventruetower_1b`'s `floor_2_vis_check`). `Test` asks whether any listed member of `squad_name` has `condition` now (`0x10135c10`). The conditions are `COND_SEE_PLAYER` and `COND_HEAR_PLAYER`, as `logic_npc_condition` reads them. It fires `OnTrue`, else `OnFalse` (`0x10135d00`). An unknown condition ("%s has invalid condition %s!") or an unknown squad ("%s was unable to find squad: %s") is reported and counts as false.
- **`SquadSeesPlayer(name)`** (Python, `0x10196f30`): 1 if an NPC within 4096 units of the player, in the squad of that name (without case), has the player in its view cone. No line of sight is asked for (`FInViewCone`). No shipped script calls it. The original reads the squad name of every NPC near the player and would crash at one in no squad; OpenBL passes over those (*OpenBL's*).
- **Saves** keep the squads, their lists, their memories and who is cut off. A save from before squads has none, and every NPC joins at the next step as when made.

## Differences from the original

- **No memory wipe on `TweakParam`.** In the original, `TweakParam SQUAD` gives the NPC the new squad's memory in place of its own. OpenBL's controllers keep their own memory beside the squad's, so what the NPC knew stays. In the shipped uses the NPC either sees the player at that moment or is not fighting (*OpenBL's*).
- **Squad sounds wait for nothing.** The squad's sound wait (`m_flSquadSoundWaitTime`, squad +0x60) is dead in the original. The troika's `FOkToMakeSound` (`0x102b4c10`) tests a function pointer instead of calling it, so it always says yes unless the NPC is busy. OpenBL has no wait either.
- **Slots** (`SQUAD_SLOT_ATTACK1`, `_ATTACK2`, `m_iMySquadSlot`) are registered but never read in the original, so nothing is built.

## Leads not built

- **`SquadNewEnemy` paths.** Where the plain base's path does more than the shared memory: the cameras (`npc_VCamera`, `npc_VCameraSecurity`), the ghoul croucher, the dogs and Ming Xiao. Also, what sets the troika flag 0x2000 (+0x14bc) that lets their `SelectSchedule` pass a new enemy on. The base path sets it on the NPC at +0x98 (`0x1026f5eb`), and a general flag setter (`0x101de6e9`) can.
- **Doors and comfort.** Other readers of the squad pointer (+0x5da4) were not read: the door and comfort uses, and vt+0x908, which leaving a squad calls on each member.
- **Other disconnect callers.** `0x1038fc80` (class not read) and `0x102c5310` also call the disconnect and reconnect functions.
- **Humans' occluded shares.** Whether the human classes' occluded choice takes the squad chase as the troika's does. OpenBL's fighters always chase.
- **Hearing.** Hearing (`0x10265ed0`) updating the memory and when an enemy was last seen.
- **`TweakParam`'s other keys.** `VISION` and `HEARING` account for 196 of the 213 uses in the maps. `NPCPERCEPTION`, `CAPABILITIES`, `GOALS`, `IPGROUPS`, `HINTGROUPS`, `TPMOVETIMER`, `IGNOREATTACK` and `NOALERTSTATE` are the rest. OpenBL prints "not built" for them.
