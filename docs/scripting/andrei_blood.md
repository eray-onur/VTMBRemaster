# Andrei in 609 King's Way

The fight in the basement of `hw_609_1`: Andrei in his own shape (`npc_VAndreiBlood`, `vampire.dll`'s `CNPC_VAndreiBlood` on `CNPC_VVampireBoss`), the runners he summons (`npc_VTzimisceRunner`, `CNPC_VTzimisceRunner`) and the flesh piles they come out of (`npc_maker_fleshpile`, `CNPCMaker_Fleshpile`). His beast form, fought later in `la_bradbury_3`, is another class: [andrei.md](andrei.md).

Read from the DLL: `SelectSchedule` `0x1035d010`, `StartTask` `0x1035d1b0`, `RunTask` `0x1035d8b0`, `SelectTeleportNode` `0x1035ddd0`, `PositionClearForTeleport` `0x1035e030`, the summon test `0x1035e920`, `RunAI` `0x1035e980`, `OnTakeDamage_Alive` `0x1035e6d0`, `InputTriggerCombat` `0x1035dd00`, `StartBloodEmitter` `0x1035e1a0`, `StartSummonEmitter` `0x1035e3c0`, `FacePlayerAdvance` `0x1035e5f0`, `Spawn` `0x1035cc20`, `Activate` `0x1035dc30`; the runner's `Spawn` `0x103c3b30`, `Precache` `0x103c31e0`, `GatherConditions` `0x103c35a0`, `SelectSchedule` `0x103c3310`, `SelectScheduleMeleeCombat` `0x103c4430`, `TranslateSchedule` `0x103c3560`, `StartTask` `0x103c35d0`, `RunTask` `0x103c3870`, `HandleAnimEvent` `0x103c32c0`, its footstep `0x103c4160` and exertion `0x103c3ff0`, its knockbacks `0x103c43b0` and `0x103c43f0`, `NotifyChangeSizeSmall` `0x103c3cd0` and `NotifyChangeSizeNormal` `0x103c3d10`, `SetActivity` `0x103c3d80`, `NPC_EarlyTranslateActivity` `0x103c3e10`; `trigger_small_hull`'s touches `0x101cbda0` and `0x101cbde0`; `SetDefaultEyeOffset` `0x10274ca0`; `ResolveActivityToSequence` `0x10272130`; the pathfinder's link test `0x102fd658`; the pile's `MakeNPC` and `DeathNotice`. Code: `game::AndreiBlood` (his schedules), `sim::NpcMaker` (the piles), `sim::Npc` (the runners' forced keys and size, his `BloodBoss` state), `World::hurt_npc` (his damage); the runners fight in `game::NpcCombat` ([melee.md](melee.md); their own choice in `npc_brawl.cpp`), find their ways in `game::NavGraph`, and crawl in `game::NpcActions`. Tests: `tests/test_andrei_blood.cpp`, `tests/test_runners.cpp`.

Not yet checked against footage of the original fight.

## What he is

- **Template** `AndreiBlood` (`npctemplate001.txt`): "The Tzimisce", 450 health, damage filters bashing 0.8, lethal 0.6, aggravated 1.0, flame 0.35, `Disallow_Knockbacks` 1, `HasTrueSight` 1. Its kit is `NPCGeneric`'s, which is empty, and the map gives him no weapon.
- **Model** `models/character/npc/unique/Hollywood/Andrei/Andrei.mdl`: `Andrei_Tele-OUT` (`ACT_ANDREI_TELEPORT_OUT`, 61 frames, 2 s), `Andrei_Tele-IN` (`ACT_ANDREI_TELEPORT_IN`, 71, 2.33 s), `Andrei_SUMMON` (`ACT_ANDREI_SUMMON`, 91, 3 s), `Andrei_Idle`.
- **He never strikes.** His `SelectSchedule` offers five schedules of his own and never the base's, and none of them attacks. The fight's danger is the runners.
- The map's keys `MaxLiveHeadrunners`, `SummonPercentage`, `TeleportTime`, `SummonTime`, `KillToPause` and `AndreiPauseTime` are read by no code.

## Before the fight

Until `TriggerCombat` he is kept neutral to the player (`RunAI`: `D_NU`, priority 10) and every blow's damage is zeroed. `Activate` puts him in `SCHED_TROIKA_IDLE_DISPOSITION` until the player can see where he stands (`TASK_WAIT_PVS`), then `SCHED_VANDREIBLOOD_WAIT_FOR_ACTIVATION`: he faces the player and keeps turning to them.

His conversation's end (`OnDialogEnd`) lights the fire across the stairs (`flames` `TurnOn`, `flames_blockade` `ScriptUnhide`), locks the garage door, sends him `SetRelationship player D_HT 10` and `SetBossMonster 1`, and 0.3 s later `TriggerCombat`. `TriggerCombat` sets him activated, makes him hate the player and starts `WAIT_TO_TELEPORT`.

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
2. Its end: the node he will come back at, randomly the nearest the player or the farthest, of the map's `info_node_bach_teleport_1` and `_2` (hint types 17000 and 17001; eight and eight in `hw_609_1`) that are 100 units or more from the player, from him and from the node he last came back at (`PositionClearForTeleport`; no trace, no room asked for). Of equals the first.
3. Hidden for 1.2 s, then moved to the node.
4. He faces the player there and plays `ACT_ANDREI_TELEPORT_IN` with `TeleportIn.wav` and `Andrei_Teleport_In-Emitter` (which removes the vanishing's). On its first tick he is seen again, takes damage again, and his blow count starts over; he turns to the player (yaw speed 10) until it ends.

The sounds are `character/boss/andrei/*.wav` on his voice channel at 75 dB. A new emitter of a kind removes the last (the vanishing's and the coming back's share one handle; the summon's has its own); they follow his origin, the summon's his right hand. The program starts them as the original does and moves them with him.

**Under the Unofficial Patch** his model (`andrei.mdl`) has other names for the bones of his hands and fingers (`Bip01 RxHand` for `Bip01 R Hand`, `Fingex` for `Finger`), all others as in vanilla. The original gives an effect whose bone it cannot find the model's first bone (`0x100fafa0`), here his hips. OpenBL put the summon's rings at his feet (the owner's report, 2027-01-02). *OpenBL's:* a bone not found by its name is looked for with any letter where the name has a space, so they are in his hand there too (`formats::mdl_bone_named`; test in `tests/test_mdl.cpp`).

## The summon, the piles, the runners

**The piles** (`npc_maker_fleshpile`, four in `hw_609_1`, one in each pipe mouth; others in `hw_jewelry_1` and `hw_warrens_3` and `_4`, where there is no Andrei, so they never make anything): makers without a body, a model, AI or damage. They have no think of their own: they make a runner only when Andrei's summon asks. A pile without a model removes itself.

**The summon** (`sim::summon_from_fleshpile`): the pile nearest him (3D) within 1024 units, which makes a runner only while Andrei lives, fewer than two of the piles' runners are alive, and no player or NPC stands within 34 units of where it would put it (a box at the pile's height, down to the floor when it may drop). The runner gets the pile's copied keys (model, template, reaction, perception, the `pl_*` keys, `additionalequipment`, `squadname`, …), its place and facing, no name but `NPCTargetname`, spawnflags 4 and 0x200 when it fades; `OnSpawnNPC` fires. A runner that dies frees its place.

**The runners** (`npc_VTzimisceRunner`: these and the 69 the maps place in `hw_609_1`'s house, `hw_netcafe_1`, `hw_jewelry_1` and the warrens). Their `Spawn` forces the template `TzimisceCreation3`, hatred of the player (`D_HT 10`, whatever the map says) and every occlusion level to "chase". Hull 13: 24 by 24 by 24 (small: 6 by 6 by 24). Their weapon is their template's starting kit, `item_w_tzimisce3_claw` alone (`1 Aggravated Close_Combat_Brawl DMG_SUPERCLAWBITE`, `BaseLethality` 12, `Attack_Rate` 0.9); its `Excluded_Equipment` table requires `ClawedForm`, so they may hold nothing else, not even empty hands. OpenBL puts the claws in their `additionalequipment` (no map gives a runner one). They have no attack code of their own: they fight the Troika melee ([melee.md](melee.md)), with the model's plain `ACT_MELEE_ATTACK` sequences (the claws name no `anim_prefix`): bites and jumps from up to 173 units, and the long leaps (`Rocket1` to `Rocket3`) from 136 to 677 units, so a runner leaves its pipe in one bound at the player. The melee's room and attack traces use their own hull. Their choice in the melee is their own (below).

## The runners

### Their choice in the melee

The Troika melee's, less what a runner never does (`GatherConditions`, `SelectSchedule`, `SelectScheduleMeleeCombat`, `TranslateSchedule`, `StartTask`, `RunTask`):

- No kick and no step back (`GatherConditions` clears `COND_SHOULD_KICK` and `COND_SHOULD_STEPBACK`), and it never leaves the melee (it never asks `MustLeaveMelee`).
- Taking a place asks the manager alone: no frenzy, no timers.
- No place: from more than 200 units beyond the combat-move distance it runs up to that distance plus up to 128 units (its own `SCHED_VTZIMISCERUNNER_WAIT_FOR_MELEE_ADVANCE`); else it waits 1 to 3 s.
- In reach with nothing to strike with: always the standing idle (`SCHED_TROIKA_MELEE_IDLE` is translated to `..._STAND_STILL`), half a second facing the player; no combat moves.
- Where the Troika schedules circle (the waits, the way round a friend), it stands in its idle, turned to face the player, for the wait: 1 to 3 s waiting for a place, twice 0.5 to 1 s round a friend (cut short when it can strike).
- About to wait or idle more than 256 units over the ground from the player, it runs at them instead, to within 256, uninterrupted, then faces them and plays its idle once (`SCHED_VTZIMISCERUNNER_ADVANCE_ON_POTENTIAL_ENEMY`).
- Every knockback is its uppercut, `ACT_KNOCKBACK_BIGUPPERCUT`, whatever the blow's hit record names: all knockbacks go through the NPC's `+0x500`, and the runner's swaps it in.

### Running

The model tags both its walk and its run `ACT_WALK` (425 units/s) and has no `ACT_RUN`; asked to run, a runner walks, as any NPC asked for an `ACT_RUN` its model lacks (`ResolveActivityToSequence` falls back to `ACT_WALK`).

### The pipes

`trigger_small_hull`: five in `hw_609_1`, others in `hw_jewelry_1`, `hw_netcafe_1`, `hw_warrens_1` and `_2`. Its touch tells every NPC, whatever the spawnflags (they only say whose touch fires its outputs: `hw_609_1`'s trigger in the upstairs pipe is the player's alone, and shrinks runners all the same).

- A runner touching one is made small: hull 6 by 6 by 24, and its idle, fidget, walk and run are its crawling ones (`ACT_TZ_IDLE2`, `ACT_TZ_FIDGET2`, `ACT_TZ_WALK2`, `ACT_TZ_RUN2`; 402 units/s).
- Leaving one it is made normal again, unless it was made small at that very time (one pipe's trigger left as the next is entered), or is being removed. Other NPCs make nothing of it.
- NPCs touch triggers by their own hull, a small runner by its 6 by 6.
- The basement's piles stand in the pipes' mouths, inside the triggers: a runner is small as it is made, and grows as it comes out.

### Eyes and body

Their eyes are 18 units up: their model has no eye position, so `SetDefaultEyeOffset` puts them three quarters of the way up the hull. A runner in a pipe sees out of it. Traces meet a runner's own hull, 24 units high: it stops neither sight lines nor shots above it.

### Ways

Hull 13 in the maps' node graphs: a link is the pathfinder's when the NPC's capabilities hold the link's move type for its hull. A runner's are the Troika walk and climb and a squad's, no jump (no NPC has it: [ai_graphs.md](../formats/ai_graphs.md)), so it takes the graph's walked links for hull 13. `hw_609_1`'s basement has three walked links for runners alone, and eleven they could only jump; `hw_netcafe_1` has 21 links for runners alone, walked or jumped. OpenBL's graph for humans keeps the runners' walked links beside its own (`NavGraph::links_for`).

### Sounds

`character/monster/TC_Runner/`, volume 1, 75 dB, all on their body channel, 4:

- On animation event 2050 a step (`foot_steps_3` or `_4`), on 2051 another (`_1` or `_2`), then at once a breath (`Breath1` to `4`). The engine gives an entity one sound a channel, and a new one stops the last, so the breath cuts the step short at once: what is heard is the breath. Events 2052 and 2053, heavy steps, are anyone's.
- As it begins an attack, a grunt (`Exert_Heavy_1` to `3`), which cuts short the breath, as the next breath cuts it.
- Their pain and death are their sound scheme's, `TC_Runner`.

### Its death

**A runner is always blown apart.** `CBaseCombatCharacter::OnTakeDamage` (`0x1032ef60`) kills a character through `Event_Killed` (its outputs, the act), then asks the class's `ShouldGib` (vtable `0x63c`, at `0x1032f198`). The runner's says yes, always (`0x103c3040`). So `Event_Gibbed` (`CAI_BaseNPC`, `0x102658f0`) runs in place of `Event_Dying`, which is what makes a corpse. It calls `CorpseGib` (`0x10327a90`): a head gib (`models/gibs/hgibs.mdl`) thrown from 64 units up, the template's `DeathGib` (`TzimisceCreation3`: `models/gibs/hgibs_TZ3_Runner.mdl`, `GibsCollide 0`) placed where it stood and broken at once into the pieces its `.phy` lists (`runner_l_arm`, `runner_l_arm01`, `runner_r_arm`, `runner_head`: no torso), one time in twenty a severed arm to pick up. No corpse is made, so its template's `Has_Burning_Death` never comes into play, and nothing burns.

Its gibs are explosive (`HasExplosiveGibs`, vtable `0x638`, `0x10348a60`: yes for every class), so `Event_Gibbed` does not remove the runner. Instead:
1. `CreateSecondaryDiscParticles` (`0x100544f0`) by the character's `+0xfd0`, which is 2 for every class but `npc_VGargoyle` (3, nothing played). Type 2 sets the misc flag `Allow_Thaum_Exp` and plays the table's third entry (`0x1053e4c8`): a `disc_particle` of `D_Thaum_Bld_Cauldron_Explode_Tgt_Emitter` at `Bip01 Spine2` (attach type 2), for 5 s. That is Blood Boil's burst: a red spray, ten blood clouds, and 400 drops that stain the walls and floor ([disciplines.md](disciplines.md#blood-boil)).
2. Its `ScriptHide` (vtable `0x134`; an NPC's is `0x102c1ce0`, which ends a conversation it is in, hides it by the entity's own `0x100a8710`, whose effects, `0xe0`, have `EF_NODRAW` in them, and hides its weapon). So **the body is not seen again**: only the pieces are.
3. `CorpseFade` (`0x10326040`). The body, unseen, stops where it is, frozen in its pose (`StopAnimation`), with no motion, and stops nothing. After 10 s it fades out (`SUB_StartFadeOut`, `0x102695d0`; `SUB_FadeOut`, `0x10269960`): its alpha drops by 7 every tenth of a second, goes to 0 once it is 7 or less (3.6 s), and the body is removed 0.2 s later.

So the head and arms fly off in a cloud of blood and nothing else is left. (Until 2026-12-28 this page took the second step for `UpdateOnRemove`, and OpenBL drew the whole body standing among its pieces for those ten seconds.)

**`glenn`, behind the bedroom door.** The first runner's (`delgadp`'s) `OnDeath` fires `beddoor-logic_relay`. That relay shows the door's gibs, starts `glenn`'s scripted roll (`glenn_first_move`) and, 0.03 s on, sets off the `env_physexplosion` `boom` (magnitude 600, radius 128). `Explode` hurts every NPC it reaches but not the player ([physics.md](physics.md#env_physexplosion)), and `glenn` stands some 100 units off (113 in the test). He takes about 560 plain points against his 56 and is blown apart before he can roll. *Inferred from the code;* not seen in the running game. Test: "the bedroom door's env_physexplosion reaches the runner glenn behind it" in `tests/test_runners.cpp`.

The base's `ShouldGib` says no (`0x1014fa30`), and the other Tzimisce creations keep it. Any NPC is blown apart the same way when the killing damage carries `DMG_ALWAYSGIB` (`0x2000`) without `DMG_NEVERGIB` (`0x1000`, `0x1032f1b5`).

OpenBL: `sim::gibs_on_death` holds the rule, and `World::die` blows the NPC apart (`sim::gib_corpse`, as for zombies and Blood Boil) in place of the body and its burning. It asks for the burst (`World::take_bone_particles`, which the program plays at the bone) hides the body and has it fade and go (`Npc::corpse_fade`: `Npc::alpha`, frozen through `EntityState::frozen`, never a ragdoll). Until 2026-12-19 a runner fell limp and burned to a skeleton like any Kindred. Until 2026-12-20 it was removed as it was blown apart, with no burst. Test: `tests/test_runners.cpp`.

## Damage and death

In the fight a blow counts toward his share and does its damage, except the one that would bring his `Health` (damage taken) to `Max_Health`: that one is zeroed and marks him dying (`OnTakeDamage_Alive`). His running schedule finishes (no interrupts); the next is `DEATH`: he faces the player and vanishes as in the teleport, and when the animation ends `OnDeath` fires (the player its activator) and he is removed: no death animation, no body. `hw_609_1`'s `OnDeath` puts out the fire (`flame_sounds` `Kill`, `flames` `TurnOff`, `flames_blockade` `ScriptHide`), calls `andreiDead()` (the quest "Kings Way" to its next state) and unlocks `andrei_door*`. The runners still alive fight on; the piles make no more.

## The program

`combat: Andrei starts TELEPORT`, `… vanishes`, `… comes back at X Y Z`, `… summons a runner`, `… is gone for good`, and the runners' melee lines (`combat: npc_VTzimisceRunner attacks from 479 units (Rocket1)`). The fight starts as his conversation ends; to start it without the conversation: `--input "flames,TurnOn" --input "flames_blockade,ScriptUnhide" --input "Andrei,TriggerCombat,,0.3" --input "Andrei,SetRelationship,player D_HT 10" --input "Andrei,SetBossMonster,1"`, standing in the basement at `--walk --pos -100 -100 -190`.

## Where OpenBL differs

- *OpenBL's:* hidden he is not solid; the original keeps him solid where he vanished until he comes back.
- *OpenBL's:* with no node far enough from the player, him and his last, he comes back where he went. The original's `SelectTeleportNode` dereferences NULL then, a crash. With `hw_609_1`'s sixteen nodes spread round the basement it does not come to that.
- *OpenBL's:* the blow that would kill him is found by the points it deals. The original tests its raw damage, before soak and filters.
- *OpenBL's:* a loaded game rolls his share of blows anew, and he is never untouchable just after a load; whether he is activated or dying, and his blow count, are saved.
- The original's runner that dies after Andrei is gone writes into freed memory (`DeathNotice` through the pile's stale pointer to him). OpenBL counts the piles' living runners instead.
- *OpenBL's:* a runner made normal where its small hull rested low in a pipe's curved floor is set on the floor its normal hull rests on, up to a step higher. The original sets the size where it stands (`SetHullSizeNormal` `0x10273070`) and leaves the rest to its movement; OpenBL's stepping cannot move a hull that starts in the pipe's sides.
- *OpenBL's:* the run at a player more than 256 units off gives up after 6 s; the original's has no end but its arrival. It runs at where the player is, not where they were when it began.
- *OpenBL's:* its idle at the end of that run is the model's first `ACT_IDLE`, not one picked by the weights.
- The runner's choice has its own ways for an enemy out of sight (`COND_ENEMY_OCCLUDED`: it runs at where it last saw them), out of reach (`COND_ENEMY_UNREACHABLE`) and a dodge (`COND_SHOULD_DODGE`; the template's dodge is 0). OpenBL's runner does there what its human fighters do ([melee.md](melee.md#out-of-sight-out-of-reach)): out of sight it runs to where it last knew them, and out of reach in its sight it takes cover.

## Not built

- The runners in the original's other maps (`hw_netcafe_1`, the warrens, `hw_jewelry_1`) are not yet watched in the program. In runs of the game's logic without it (2027-01-02) those of the warrens go about the map's [interesting places](interesting_places.md#where-openbl-differs) and those of the net café walk their patrols.
- The one of `hw_netcafe_1`'s editing room (`BobDeathInEditing`, `tzim3_test.mdl`) has no walk: that model holds a single sequence, `scripted_running_attack`. Sent along a path he slides in a still pose. The data's; left as it is.
