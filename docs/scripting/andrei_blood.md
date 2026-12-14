# Andrei in 609 King's Way

The fight in the basement of `hw_609_1`: Andrei in his own shape (`npc_VAndreiBlood`, `vampire.dll`'s `CNPC_VAndreiBlood` on `CNPC_VVampireBoss`), the runners he summons (`npc_VTzimisceRunner`, `CNPC_VTzimisceRunner`) and the flesh piles they come out of (`npc_maker_fleshpile`, `CNPCMaker_Fleshpile`). His beast form, fought later in `la_bradbury_3`, is another class: [andrei.md](andrei.md).

Read from the DLL: `SelectSchedule` `0x1035d010`, `StartTask` `0x1035d1b0`, `RunTask` `0x1035d8b0`, `SelectTeleportNode` `0x1035ddd0`, `PositionClearForTeleport` `0x1035e030`, the summon test `0x1035e920`, `RunAI` `0x1035e980`, `OnTakeDamage_Alive` `0x1035e6d0`, `InputTriggerCombat` `0x1035dd00`, `StartBloodEmitter` `0x1035e1a0`, `StartSummonEmitter` `0x1035e3c0`, `FacePlayerAdvance` `0x1035e5f0`, `Spawn` `0x1035cc20`, `Activate` `0x1035dc30`; the runner's `Spawn` `0x103c3b30`, `Precache` `0x103c31e0`, `SelectSchedule` `0x103c3310` and `SelectScheduleMeleeCombat` `0x103c4430`; the pile's `MakeNPC` and `DeathNotice`. Code: `game::AndreiBlood` (his schedules), `sim::NpcMaker` (the piles), `sim::Npc` (the runners' forced keys, his `BloodBoss` state), `World::hurt_npc` (his damage); the runners fight in `game::NpcCombat` ([melee.md](melee.md)). Tests: `tests/test_andrei_blood.cpp`.

Not yet checked against footage of the original fight.

## What he is

- **Template** `AndreiBlood` (`npctemplate001.txt`): "The Tzimisce", 450 health, damage filters bashing 0.8, lethal 0.6, aggravated 1.0, flame 0.35, `Disallow_Knockbacks` 1, `HasTrueSight` 1. Its kit is `NPCGeneric`'s, which is empty, and the map gives him no weapon.
- **Model** `models/character/npc/unique/Hollywood/Andrei/Andrei.mdl`: `Andrei_Tele-OUT` (`ACT_ANDREI_TELEPORT_OUT`, 61 frames, 2 s), `Andrei_Tele-IN` (`ACT_ANDREI_TELEPORT_IN`, 71, 2.33 s), `Andrei_SUMMON` (`ACT_ANDREI_SUMMON`, 91, 3 s), `Andrei_Idle`.
- **He never strikes.** His `SelectSchedule` offers five schedules of his own and never the base's, and none of them attacks. The fight's danger is the runners.
- The map's keys `MaxLiveHeadrunners`, `SummonPercentage`, `TeleportTime`, `SummonTime`, `KillToPause` and `AndreiPauseTime` are read by no code.

## Before the fight

Until `TriggerCombat` he is kept neutral to the player (`RunAI`: `D_NU`, priority 10) and every blow's damage is zeroed. `Activate` puts him in `SCHED_TROIKA_IDLE_DISPOSITION` until the player can see where he stands (`TASK_WAIT_PVS`), then `SCHED_VANDREIBLOOD_WAIT_FOR_ACTIVATION`: he faces the player and keeps turning to them.

His conversation's end (`OnDialogEnd`) lights the fire across the stairs (`flames` `TurnOn`, `flames_blockade` `ScriptUnhide`), locks the garage door, and 0.3 s later sends him `TriggerCombat`, `SetRelationship player D_HT 10` and `SetBossMonster 1`. `TriggerCombat` sets him activated, makes him hate the player and starts `WAIT_TO_TELEPORT`.

## His schedules

| Schedule | What he does |
|---|---|
| `WAIT_TO_TELEPORT` | Faces the player, stands (`ACT_IDLE`) until he is forced to teleport, has taken his share of blows, or 5 s have passed; then `TELEPORT` (directly, not a new choice) |
| `TELEPORT` | Vanishes and comes back at a node (below) |
| `SUMMON_HEADRUNNER` | Faces the player, plays `ACT_ANDREI_SUMMON` with `Summon.wav` and `Andrei_Summon-Emitter` in his right hand; a runner comes from the pile nearest him at once. At its end he must teleport |
| `DEATH` | The vanishing once more, then `OnDeath` and he is gone |

His choice (`SelectSchedule`): not yet activated, `WAIT_FOR_ACTIVATION`; marked dying, `DEATH`; forced to teleport (he is at the start and after each summon), or his share of blows taken, `TELEPORT`; else, with fewer than two of the piles' runners alive (the summon test: under 2.0), `SUMMON_HEADRUNNER`, otherwise `WAIT_TO_TELEPORT`. His share of blows (`m_iHitMax`) is 2 to 4, rolled once at `Spawn`; the count starts over each time he comes back. The schedules have no interrupts: nothing else moves, turns or fights him while one runs.

## The teleport

1. He faces the player and plays `ACT_ANDREI_TELEPORT_OUT` with `TeleportOut.wav` and `Andrei_Teleport_Out-Emitter` at his feet. From its half way he takes no damage.
2. Its end: the node he will come back at, randomly the nearest the player or the farthest, of the map's `info_node_bach_teleport_1` and `_2` (hint types 17000 and 17001; nine and seven in `hw_609_1`) that are 100 units or more from the player, from him and from the node he last came back at (`PositionClearForTeleport`; no trace, no room asked for). Of equals the first.
3. Hidden for 1.2 s, then moved to the node.
4. He faces the player there and plays `ACT_ANDREI_TELEPORT_IN` with `TeleportIn.wav` and `Andrei_Teleport_In-Emitter` (which removes the vanishing's). On its first tick he is seen again, takes damage again, and his blow count starts over; he turns to the player (yaw speed 10) until it ends.

The sounds are `character/boss/andrei/*.wav` on his voice channel at 75 dB. A new emitter of a kind removes the last (the vanishing's and the coming back's share one handle; the summon's has its own); they follow his origin, the summon's his right hand. The viewer starts them as the original does and moves them with him.

## The summon, the piles, the runners

**The piles** (`npc_maker_fleshpile`, four in `hw_609_1`, one in each pipe mouth; others in `hw_jewelry_1` and `hw_warrens_3` and `_4`, where there is no Andrei, so they never make anything): makers without a body, a model, AI or damage. They have no think of their own: they make a runner only when Andrei's summon asks. A pile without a model removes itself.

**The summon** (`sim::summon_from_fleshpile`): the pile nearest him (3D) within 1024 units, which makes a runner only while Andrei lives, fewer than two of the piles' runners are alive, and no player or NPC stands within 34 units of where it would put it (a box at the pile's height, down to the floor when it may drop). The runner gets the pile's copied keys (model, template, reaction, perception, the `pl_*` keys, `additionalequipment`, `squadname`, …), its place and facing, no name but `NPCTargetname`, spawnflags 4 and 0x200 when it fades; `OnSpawnNPC` fires. A runner that dies frees its place.

**The runners** (`npc_VTzimisceRunner`: these and the 69 the maps place in `hw_609_1`'s house, `hw_netcafe_1` and the warrens). Their `Spawn` forces the template `TzimisceCreation3`, hatred of the player (`D_HT 10`, whatever the map says) and every occlusion level to "chase". Hull 13: 24 by 24 by 24 (small: 6 by 6 by 24). Their weapon is their template's starting kit, `item_w_tzimisce3_claw` alone (`1 Aggravated Close_Combat_Brawl DMG_SUPERCLAWBITE`, `BaseLethality` 12, `Attack_Rate` 0.9); its `Excluded_Equipment` table requires `ClawedForm`, so they may hold nothing else, not even empty hands. OpenBL puts the claws in their `additionalequipment` (no map gives a runner one). They have no attack code of their own: they fight the Troika melee ([melee.md](melee.md)), with the model's plain `ACT_MELEE_ATTACK` sequences (the claws name no `anim_prefix`): bites and jumps from up to 173 units, and the long leaps (`Rocket1` to `Rocket3`) from 136 to 677 units, so a runner leaves its pipe in one bound at the player. The melee's room and attack traces use their own hull.

## Damage and death

In the fight a blow counts toward his share and does its damage, except the one that would bring his `Health` (damage taken) to `Max_Health`: that one is zeroed and marks him dying (`OnTakeDamage_Alive`). His running schedule finishes (no interrupts); the next is `DEATH`: he faces the player and vanishes as in the teleport, and when the animation ends `OnDeath` fires (the player its activator) and he is removed: no death animation, no body. `hw_609_1`'s `OnDeath` puts out the fire (`flame_sounds` `Kill`, `flames` `TurnOff`, `flames_blockade` `ScriptHide`), calls `andreiDead()` (the quest "Kings Way" to its next state) and unlocks `andrei_door*`. The runners still alive fight on; the piles make no more.

## The viewer

`combat: Andrei starts TELEPORT`, `… vanishes`, `… comes back at X Y Z`, `… summons a runner`, `… is gone for good`, and the runners' melee lines (`combat: npc_VTzimisceRunner attacks from 479 units (Rocket1)`). The fight starts as his conversation ends; to start it without the conversation: `--input "flames,TurnOn" --input "flames_blockade,ScriptUnhide" --input "Andrei,TriggerCombat,,0.3" --input "Andrei,SetRelationship,player D_HT 10" --input "Andrei,SetBossMonster,1"`, standing in the basement at `--walk --pos -100 -100 -190`.

## Where OpenBL differs

- *OpenBL's:* hidden he is not solid; the original keeps him solid where he vanished until he comes back.
- *OpenBL's:* with no node far enough from the player, him and his last, he comes back where he went. The original's `SelectTeleportNode` dereferences NULL then, a crash. With `hw_609_1`'s sixteen nodes spread round the basement it does not come to that.
- *OpenBL's:* the blow that would kill him is found by the points it deals. The original tests its raw damage, before soak and filters.
- *OpenBL's:* a loaded game rolls his share of blows anew, and he is never untouchable just after a load; whether he is activated or dying, and his blow count, are saved.
- The original's runner that dies after Andrei is gone writes into freed memory (`DeathNotice` through the pile's stale pointer to him). OpenBL counts the piles' living runners instead.

## Not built

- `trigger_small_hull`: the pipes' triggers shrink a runner to its small hull and switch it to its crawling activities (`ACT_TZ_WALK2`, `ACT_TZ_RUN2`, `ACT_TZ_IDLE2`). The runners come out of the basement's pipes without it.
- The runner's own melee choice (`SelectSchedule` `0x103c3310`, `SelectScheduleMeleeCombat` `0x103c4430`): its run at an enemy more than 256 units off (`ADVANCE_ON_POTENTIAL_ENEMY`), no kick or step back, every knockback the big uppercut (`0x103c43b0`). OpenBL runs the Troika melee as for others.
- The runners' footsteps and breath (animation events 2050 and 2051, `HandleAnimEvent` `0x103c32c0`) and their exertion sounds.
- The runners' own node graph (hull 13): they find their ways on the human one.
