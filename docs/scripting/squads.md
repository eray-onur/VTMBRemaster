# Squads (not built)

NPCs that share a `squadname` fight as one in the original. OpenBL has no squads yet: each NPC knows of the player only through its own eyes, ears and blows. This page holds what was read of the original so far, as leads for building them.

## Who is in one

Across the shipped maps, 944 entities name a squad (`squadname`, or `NPCSquadname` on a maker). Most of them are:

- 393 `npc_VHumanCombatant` (the Chinatown temple and Lotus Blossom, the Hollywood hub, Bradbury, the Ash sewer).
- 153 `npc_maker` and 114 `npc_maker_zombie`, whose made NPCs join the maker's squad (*inferred* from Source's `CNPCMaker`; Bloodlines' maker was not read).
- 84 `npc_VCamera` and 5 `npc_VCameraSecurity`.
- 45 `npc_VZombie`, 44 `npc_VGhoulCroucher`, 18 `npc_VSabbatGunman` and 16 `npc_VVampire`.
- In the Hollywood warrens, the Tzimisce creations with the runners:
  - `hw_warrens_3`: the second creation in `tz` and `tz4`, with runners.
  - `hw_warrens_4`: the second creation in `tz4`, with runners. The first creations in `final_squad` (with two flesh piles), `tz3` (with a runner) and `tz5`.
  - `la_bradbury_2`: a second creation in `fatguysteam`.

## What a squad shares (`vampire.dll`)

- **One enemy memory.** A member's `GetEnemies` (vt+0x874, `0x10273e10`) returns the memory at +0x5d88, and for a squad member that is the squad's own (`CAI_Squad` +8: `SquadNewEnemy` checks a member's `GetEnemies()` against it, `0x10316239`). So where the player was last seen, when, and the rest of the memory are the squad's, whoever saw them. A member cut off from its squad (`m_iSquadDisconnected`, +0x5bb0, above 0) gets an empty memory instead. The squad pointer is +0x5da4.
- **A squadmate is never an enemy.** `UpdateEnemyMemory` (`0x102709c0`) refuses an entity in its own squad.
- **`COND_SQUAD_SEE_ENEMY`** (0x31; set at `0x102b2787`, in `0x102b2730`): in a squad, with an enemy, and the squad's memory saw that enemy within the last 0.2 s. With `COND_HAVE_ENEMY_LOS` too, `COND_SQUAD_LOS_ENEMY` (0x32). Schedules use it to break off a lone search (the troika's `_CHASE_ENEMY_LKP` and `_MELEE_ADVANCE_NR_LKP` interrupts), and the occluded choice (`0x102b8320`) then takes `SCHED_TROIKA_CHASE_ENEMY_SQUAD`: a run straight at the enemy (`TASK_GET_PATH_TO_ENEMY`, `TASK_RUN_PATH`, relaxed animations).
- **A new enemy is passed on** (`CAI_Squad::SquadNewEnemy`, `0x103161a0`). Each member still in the squad that has another enemy (or none), does not see its own (`COND_SEE_ENEMY`), and uses the squad's memory is given the enemy (`SetEnemy`). Its +0x5d9c is cleared, and it gets `COND_NEW_ENEMY` (0x54).
  - For NPCs on the plain base, `0x1026f590` (vt+0x730, the ideal-state choice) passes it on at once. That is when one is idle or alert, has `COND_NEW_ENEMY` and an enemy.
  - The troika NPCs (every class above) override that slot (`0x102ad340`), which passes nothing on. Their combat `SelectSchedule` (`0x102ae920`, vt+0x6d4, which all of them keep) passes it on instead, when NPC flag 0x2000 of the upper word (+0x14bc) is set; it clears the flag. *Not settled:* what sets that flag for a troika NPC. The base's path sets it on the NPC at +0x98 (`0x1026f5eb`), and a general flag setter (`0x101de6e9`) can.
- **Squad sounds** (`m_flSquadSoundWaitTime`, squad +0x60): a member's spoken alert holds the squad's next one back 0.25 to 0.75 s (`0x102b4c40`).
- **Slots** (`SQUAD_SLOT_ATTACK1`, `_ATTACK2`, `m_iMySquadSlot`): registered, not read.
- **Leaving.** A member leaves its squad at its death (`0x10265d5c`).

Not read yet: joining at spawn (`squadname`'s datadesc, `0x1027abd4`, and the squad pointer's writers, `0x10273d91`, `0x1029a984`, `0x10315a11`); the maker's `NPCSquadname`; `logic_squad_condition`; Python's `SquadSeesPlayer` ("Returns 1 if NPCs in the squad can see the player."); followers, which may not be in squads (the warning at `0x10601240`).

## What building them takes

Every controller that fights the player keeps its own memory of them today: `game::NpcCombat` (humans and runners), the zombies', `game::Tzimisce` and `game::TzimisceHeadClaw`. What the cameras in squads do for theirs was not read. Squads need one memory per squad that all of them read and write, the new enemy passed on to each, and the squad chase. That is a change across NPC combat as a whole, not one creature's.
