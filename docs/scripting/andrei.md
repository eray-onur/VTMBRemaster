# Andrei's beast

The boss fight of `la_bradbury_3`: Andrei (`npc_VSabbatLeader`, `vampire.dll`'s `CNPC_VSabbatLeader` on `CNPC_VVampireBoss`) after his change into the beast. His first fight, in his own shape in `hw_609_1`'s basement, is another class: [andrei_blood.md](andrei_blood.md). The change itself, from his conversation's end to the beast's model, is in [disciplines.md](disciplines.md#the-bosses-change). This page is the fight that follows: his own moves round the arena, and how they take turns with his hand-to-hand fighting.

Read from the DLL: `SelectSchedule` `0x103a70c0`, `SelectScheduleMeleeCombat` `0x103aa060`, `StartTask` `0x103a78c0`, `RunTask` `0x103a8990`, `TaskFail` `0x103a9400`, the selectors (`SelectTeleportArchway` `0x103a9540`, `SelectDiveInPoint` `0x103a9760`, `SelectDiveOutPoint` `0x103a9ad0`), `CheckForJumpCondition` `0x103a9d90`, `PlayerInNoJumpZone` `0x103a9e70`, `SetJumpVelocityTowardPlayer` `0x103aad40`, `PlayerIsFacingMe` `0x103aaf50`, `CheckStuck` `0x103ab580`, `OnVictimHitByMe` `0x103ab4a0`, `UpdateBloodSplash` `0x103aa960`, the boss's `CausePlayerAOEDamage` `0x103c7230` and body emitters (`0x103c6f40`, `0x103c7150`), and the 14 schedules' texts. Code: `game::Andrei`; tests: `tests/test_andrei.cpp`.

Not yet checked against footage of the original fight.

## What he is

- **Template** `VampireSabbatLeader`: 450 health, `Disallow_Knockbacks` 1, `HasTrueSight` 1 (he sees through Obfuscate), `SpecialMoveADamage` 17 (his blast's dice), sounds `Andrei_Transformed`.
- **Weapon** `item_w_sabbatleader_attack`: `1 Aggravated Close_Combat_Brawl DMG_SUPERCLAWBITE`, `BaseLethality` 26, `knockback_chance` 0.3, `anim_prefix` `fist`.
- **Model** `models/character/monster/Andrei/andrei.mdl`, 82 sequences. His six blows are plain `ACT_MELEE_ATTACK` (`andrei_rAttack`, `_rAttack_combo`, `_lAttack`, `_clawFar`, `_rAttack2`, `_rAttack3`): the model has no `ACT_MELEE_ATTACK_FISTS`. The dive out (`JumpFromBlood_Attack`) and the landing (`andrei_LandingAttack`) carry hit records of their own.
- He is immune to Presence.

## The arena

The map marks it with hint nodes (`hinttype`):

| Entity | Hint type | Count | Where |
|---|---|---|---|
| `info_node_sabbat_bottom` | 16000 | 11 | The pit's floor, about 330 units down |
| `info_node_sabbat_top` | 16001 | 12 | The walkway round the pit, about 180 down |
| `info_node_sabbat_arch` | 16002 | 15 | The archways off the walkway |
| `info_node_sabbat_hide` | 16003 | 5 | Corners out of the way |
| `info_node_sabbat_nojump` | 16004 | 3 | Strips with no leap across them, each along its node's facing |
| `info_node_sabbat_dive` | 16005 | 6 | The blood pool |

He looks for the nearest node of a kind within 5000 units (in 3D; of two as near, the later in the map). The run to the bottom after a failure takes one at random.

## His moves

Each is a schedule. The next is named by the one before, so his moves run in chains:

| Schedule | What he does | Then | If it fails |
|---|---|---|---|
| `RUN_TO_TOP` | Runs to the nearest top node | `JUMP_DOWN` | `RUN_TO_BOTTOM_RANDOM` |
| `JUMP_DOWN` | Faces the player and leaps at them | `IDLE` | `RUN_TO_HIDE` |
| `RUN_TO_BOTTOM` | Runs to the nearest bottom node (`_RANDOM`: any) | `JUMP_UP` | `RUN_TO_ARCH` |
| `JUMP_UP` | Leaps up to the nearest top node | `RUN_TO_ARCH` | `RUN_TO_BOTTOM_RANDOM` |
| `RUN_TO_ARCH` | Runs to the nearest arch, `ambient_run` looping | `RUN_TO_HIDE` | `RUN_TO_HIDE` |
| `RUN_TO_HIDE` | Runs to the nearest hiding place | `TELEPORT` | `RUN_TO_TOP` |
| `TELEPORT` | Vanishes, and appears in the arch behind the player | `RUN_TO_TOP` | `RUN_TO_TOP` |
| `DIVE_IN` | Dives into the pool, and bursts out at the player | `IDLE` | `RUN_TO_BOTTOM_RANDOM` |
| `CHARGE_ATTACK` | Charges his hands and releases a blast | his choice | `RUN_TO_BOTTOM_RANDOM` |
| `ROAR` | Roars | his choice | `RUN_TO_BOTTOM_RANDOM` |
| `IDLE` | Stands 0.1 s | his choice | |

So the run to the bottom ends, by way of the leap up, the arches and the hiding place, in a teleport behind the player and a leap down at them. Only `IDLE` and the runs to the bottom can be cut short: the runs only by his being hurt, `IDLE` (0.1 s) also by a new or seen enemy, fear, a provocation, a smell or a sound (in OpenBL by his being hurt alone). Then he chooses again.

**Failures.** A run with no way to its node, or one that gets nowhere, fails with "no route". From the sixth such failure since he last leapt or dived, each of them is a leap instead: `JUMP_DOWN`, then `JUMP_UP`, in turn (`TaskFail`). A failure of any other kind is never one; until 2027-01-02 it was in OpenBL.

## His choice

At the end of each of his own chains (`IDLE`, the charge, the roar) and of each of the melee's schedules, he chooses (`SelectSchedule`):

1. **Out of the player.** Standing in the player, he is put beside them (`CheckStuck`).
2. **The roar**, after every third blow of his that reaches the player. Every blow counts, blocked or not: `MeleeHit` calls `OnVictimHitByMe` after its impact (`0x10258048`).
3. **A move of his own**, when it is time (`CheckForJumpCondition`): 8 s since his last attack, or a fifteenth of his health lost since the last record, or the player hurt 2 points more. After a charge he dives or runs to the bottom, half and half. Otherwise he dives, runs to the bottom or charges, a third each. Each ordinary blow starts the 8 s again, so he leaves a melee he is winning only when the player has taken 2 points of damage. The records are taken anew as he lands from a leap and as he finishes a dive.
4. **The melee**, as any NPC fights ([melee.md](melee.md#npcs-fighting-back)). A player he has no way to sends him to the bottom (`SelectScheduleMeleeCombat`).

## The leaps

- **Down** (`JUMP_DOWN`): at a point 25 units short of the player, thrown to rise 35 units (`Leap_Down_Attack_1`). There is no leap if he and the player both stand within 100 units of a nojump node's line. In flight it is aimed again each tenth of a second while the player is not facing him (within 70 degrees of their facing). He lands hard (`ACT_LAND_HARD`, the landing's blows), turning to the player and sliding at them at 100 units a second.
- **Up** (`JUMP_UP`): turning to the node, `ACT_PRE_JUMP` with `jump_retreat` at its end, then a leap rising 200 units onto it, and `ACT_LAND`.
- The leaps fly as thrown under 800 units/s²: up at `sqrt(2 g rise)`, across at the speed that brings him down onto the target.

## The teleport

- He vanishes at once (no animation) and is gone 1.5 to 3 s.
- He comes back in the arch most directly behind the player: of the arches 24 units or more from them, the least angle between their facing and the way from the arch to them.
- He keeps the facing he had, and stands a second before running to the top.

## The dive

1. **The node:** none with him within 45 units of the player. Else, of the dive nodes 40 units or more from the player and on his side away from them, the lowest score: the degrees between the player's facing and the way from the node to them, plus the node's distance from them.
2. He turns to it and dives (`ACT_ANDREI_DIVE_IN`, 2 s): 1.1 s across to the node in a low arc, at a tenth of the gravity.
3. At the animation's 0.55, the splash at the pool's surface: `bloodsplash_emitter`, `andrei_splash_huge-emitter` and `dive_in_splash`.
4. At its end he is gone, for 1.5 s.
5. **The node to come out of** is scored the same way, without the side. He is moved there unseen, and `splash_warning` plays for a second.
6. He bursts out (`ACT_ANDREI_DIVE_OUT`, its blows), facing the player: `dive_out_splash`, `andrei_splash_dive_out-emitter`.

## The charge

1. `ACT_ANDREI_CHARGE_INTO` (0.83 s), `Andrei_powerup_emitter` glowing in each hand (`Bip01 L Hand`, `Bip01 R Hand`).
2. `ACT_ANDREI_CHARGE_IDLE` until 1 s after the schedule began. That is timed from the schedule's start, not the idle's own (`0x103a9055`), so he holds it only about 0.17 s.
3. **The release** (`ACT_ANDREI_CHARGE_RELEASE`): the glow goes out and `Andrei_blast_emitter` bursts 80 units over him. A player whose feet are within 350 units of that point takes 17 lethal dice of `DMG_BLAST`. No wall shields them. They are always knocked back, by the side the blast comes from as they face (`ACT_KNOCKBACK_BIGUPPERCUT`, or its `LEFT` or `RIGHT`). The 8 s start again.

## Sounds and splashes

- The moves' sounds are on his voice (`sound/character/monster/andrei_transformed/`): `roar_1`, `jump_retreat`, `leap_down_attack_1`, `ambient_run` (stopped at the end of the run to the top, if still playing), `dive_in_splash`, `splash_warning`, `dive_out_splash`.
- Each ordinary blow plays one of `exert_heavy_1` to `_3`, and each footstep one of `step1` to `step7`.
- **Wading:** in the pool, except in a dive, `bloodsplash_emitter` at the surface every quarter second, and `bloodbigsplash_emitter` as he steps in.

## Where OpenBL differs

- **A run's end:** within 16 units of the node. A run that gets nowhere for 2 s fails as having no route. *OpenBL's.*
- **No way to the player** is looked for once a second, by the node graph. The original's `COND_ENEMY_UNREACHABLE` comes from base code that was not read.
- **The leaps** stop at walls and land on floors; one that never comes down ends after 6 s.
- **Hidden** (teleported, in the pool) he does not collide. The original keeps a small solid hull while he is teleported away.
- **In the dive** he stays solid. The original makes him non-solid and shadowless until he is out.
- **The roar** is not cut short by a dodge. The original lets a player's blow landing during it end it so.
- **The melee's other ways out** are not built: a melee with no place within 200 units, and the cheer schedules, send the original to `RUN_TO_TOP`.
- **Facing him** takes no account of the player's pitch. Whether the original's does was not read.
- **No node to come out of** (the player within 40 units of every dive node) crashes the original ([ORIGINAL_ISSUES.md](../ORIGINAL_ISSUES.md)). OpenBL brings him out where he went in. It cannot happen in `la_bradbury_3`, whose dive nodes lie hundreds of units apart.
- **The blast's impact sound** is his weapon's. *OpenBL's.*
- **The exertions** play on a channel of their own, not his body's.
- **Untargetable** (`TASK_VSABBATLEADER_SET_UNTARGETABLE`, flags `0x80000800`): nothing found reads the flags, and OpenBL leaves them out.
- **A game loaded mid-fight** starts him again at the run to the top.
