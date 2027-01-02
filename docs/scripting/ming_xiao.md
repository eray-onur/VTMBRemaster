# Ming Xiao (`ch_temple_4`)

In the temple the player finds Ming Xiao. Once she has talked, she changes into a monster with six tentacles and fights. A severed tentacle turns into a grub, and a grub can rise as a smaller copy of her (a proxy). The tentacles grow back. Her death unlocks the way out.

`npc_VMingXiao` is `CNPC_VMingXiao` in vampire.dll, a boss (`CNPC_VBaseBoss`, on the troika NPC). Her proxies are the same class. Her severed tentacles are `npc_VMingXiaoTentacle`. Everything here was read from vampire.dll unless it says otherwise. In OpenBL:
- `sim::Npc` keeps what the simulation needs of her (her change);
- `game::MingXiao` runs the rest (`src/game/ming_xiao.cpp`);
- tests: `tests/test_ming_xiao.cpp`.

This page is being written as the fight is built. Built so far: [her change](#her-change), [her body groups](#her-body-groups), [her state](#her-state), [her damage](#her-damage), [her fight's first part](#her-fight) (her choice, her tentacles' blows, the charge, holding her distance, the chase, the spit), [the severed tentacle](#the-severed-tentacle), [the proxies](#the-proxies), [the regrowth](#the-regrowth), [her throws](#her-throws), [her death](#her-death), [her health bar](#her-health-bar), [her slime trail](#her-slime-trail) and [Blood Boil](#blood-boil): the whole fight. None of it has been playtested yet.

## The map

`ch_temple_4` (level script `temple`):

- **Ming Xiao** (`MingXiao2`): the human model (`models/character/npc/unique/Chinatown/Ming_Xiao/MingXiao.mdl`), template `MingXiao`, `is_bossmonster` 1, squad and team `MingXiao`. Her `OnDeath` runs `OnMingXiaoDead()` and triggers `logic_key_spawn`; her `OnDialogEnd` triggers `logic_switch_mx`.
- **The sequence:** 3 s into the map, `logic_auto` sends her `StartPlayerDialogRemote`. As her conversation ends, `logic_switch_mx` sends her `StartTransformation` 0.5 s later.
- **Two makers:** `ProxyGenerator` (`npc_VMingXiao`, template `MingXiaoProxy`, at most 6, disabled at the start) and `TentacleGenerator` (`npc_VMingXiaoTentacle`, template `MingXiaoTentacle`). She uses them herself.
- **What she throws:** eight `prop_physics` named `Pedestal1` (`models/scenery/misc/pedestal/pedestal.mdl`, no spawnflags), in two rows at x 290 and −162. The jars are not named `Pedestal*`, so they are never thrown.
- **The way out:** `logic_key_spawn` shows the key. Taking it leads through a `logic_teleporter` and a `trigger_transition` to `ExitTemple()`. `OnMingXiaoDead()` sets `G.Ming_Dead` and the quest `Ming` to 5 (when `Story_State` is 110) or 6.

## Her change

`StartTransformation` (`0x1039a700`), her only input:

1. She hates the player: `AddClassRelationship(CLASS_PLAYER, D_HT, 10)`.
2. `SCHED_VMING_XIAO_TRANSFORM`, which nothing interrupts:
   1. `TASK_SET_NPC_FLAG DISALLOW_TGT_DISCIPLINE` (no power can target her).
   2. The change's start (`0x1039a750`). She casts no shadow from now on and her render fx and mode are cleared. A double of the monster (an `npc_VMingXiao`, spawnflags 4, `models/character/monster/MingXiao/MingXiao.mdl`) is made where she stands, facing as she does, with render fx 31 to her 30, both see-through (render mode 2). The client fades the one out and the other in over two seconds and changes their skeletons one into the other, as for the other bosses ([disciplines.md](disciplines.md#the-bosses-change)). Two effects play on her: `Ming_xiao_transform_emitter` and `Ming_xiao_transform_emitter2`.
   3. The wait (`0x1039aa20`): two seconds from the start. As it ends she is healed whole: `CVStatList_t::Set` (`0x10200be0`) sets her Health (stat 15, the damage taken) to 0. It fires nothing.
   4. `SET_AS_MONSTER`: the monster's model, and she is changed (`m_bHasTransformed`). The double's own wait ends with it, and it removes itself.
   5. `ACT_IDLE` for 0.1 s. She has no pose of her own for the change: she stands as she was.

OpenBL does the change: `sim::Npc` takes the input (the relationship, the double, the model, the heal, `Npc::ming_transformed`), the program draws the fade (`render::CharacterRenderer::set_shape_change`), and `game::MingXiao` plays the two effects. Test: "Ming Xiao: StartTransformation changes her..." in `tests/test_ming_xiao.cpp`.

- **The two effects are not in the game's files.** Neither `particles/ming_xiao_transform_emitter.txt` nor `_emitter2.txt` ships, so the original shows nothing. OpenBL asks for them all the same, so a mod that adds them is shown. They are played through the troika NPC's particle call (`0x102c4310`) with 1 for the first and 0 for the second, read as the attach type (Tree, Origin).
- *OpenBL's:* a second input while the change lasts is not taken, as for the other bosses. The double goes at once.
- Not carried over: her lost shadow and the untargetable flag (OpenBL models neither), and the ten values copied to the double from her `+0x6348` and `+0x6420` (not identified).

## Her body groups

The monster (`models/character/monster/MingXiao/MingXiao.mdl`) has seven body parts: `Body`, then one per tentacle, `tentacle_right_front`, `_Left_front`, `_right_mid`, `_left_mid`, `_right_back` and `_left_back`. Each tentacle part has two models, the tentacle and an empty one, so the parts' bases are 1, 2, 4 … 32 and bit *i* of her body value (`m_nBody`) shows tentacle *i*'s empty model. The order is her tentacle indices'. She keeps her body value equal to her mask of severed tentacles (`0x10398800`); `debug_tentacle_mask`, when 0 or more, overrides it.

OpenBL draws body groups as the original does ([RENDERING.md](../RENDERING.md#body-groups)): `sim::Entity::body` carries the value, the frame's snapshot hands it to the renderer, and it is saved. Her mask changes as her tentacles are [severed](#her-damage). Test: "Ming Xiao's monster: bit i of the body value hides tentacle i" in `tests/test_ming_xiao.cpp`.

## Her state

Her own fields (the datadesc at `0x10642e88`) as her `Spawn` (`0x103927a0`) sets them, before her change:

- **Her tentacles**, numbered 0 front right, 1 front left, 2 middle right, 3 middle left, 4 back right, 5 back left. Each has `TentacleHPInitial` hit points, no attack timer and no regrowth due (`FLT_MAX`). All six are connected, the severed mask is 0, and her body value follows the mask.
- **Her first spit** is not before her spit delay (`0x10397f70`): `SpitAttackTime`, its base plus its delta for each tentacle lost, at least 0. A proxy uses `ProxySpitAttackTime`.
- **Her ideal range** (`0x103986b0`), at which `HOLD_DISTANCE` circles the player: 400 for each front tentacle still on and 300 for each middle one, divided by twice their number (175 with all four); 300 with none.
- No proxy, no parent, no proxy due; mode, charge time and her "blocked by a friend" all cleared.

**`Ming_Xiao_Info`** in `rules.txt` (read at `0x101e72dd`) sets her numbers. The code's defaults are mostly the values the shipped file has commented out (`TentacleHPInitial` 200, `ThrowChance` 60, `NohitDamageDivide` 4…); the file sets 100, 30, 3 and so on. Each `TentacleCountDependent` value is a base plus its delta times the tentacles she has lost.

**Her tentacles' times** (`GetAttackDelay`, `0x103983d0`), by the player's distance (the troika's distance to the closest player, `+0x6264`):

| Tentacles | Over the split | Within it | Then |
|---|---|---|---|
| Front (0, 1) | `FrontAttackTimeMediumRange` (over 150) | `FrontAttackTimeShortRange` | × max(0, `AttackTimeScalar`) |
| Middle (2, 3) | `MiddleAttackTimeMediumRange` (over 150) | `MiddleAttackTimeShortRange` | × max(0, `AttackTimeScalar`) |
| Back (4, 5) | `ThrowAttackTimeFar` (over 200) | `ThrowAttackTimeNear` | at least 0 |

Any other tentacle gets 20. For the front tentacles the original also reads `FrontAttackTimeLongRange` when the player is over 200, and throws it away, so the long range time is never used.

OpenBL keeps all of this on her `sim::Npc` (`Npc::ming_xiao`, `sim::MingXiaoState`), saved with her. A regrowth not due is written as -1. Tests: "Ming Xiao: her tentacles' times…" and "Ming Xiao: she spawns with six tentacles…" in `tests/test_ming_xiao.cpp`.

- Not carried over: `debug_tentacle_mask`, which overrides her body value when 0 or more (a debugging variable OpenBL's console does not have), and her `+0x1574` of −0.5 (*guess*: her field of view), set by the same `Spawn`.

## Her damage

`OnTakeDamage_Alive` (`0x10395ae0`) passes a proxy's damage to the base as it is. Ming's own goes through three steps first, before her change as after it.

**Her hitboxes** (`TestHitboxes`, `0x10399fe0`). The monster has seven hitbox sets: `Body` (her body, head and arm roots, hit groups 1 to 9), then one per tentacle: `FrontRight` (group 5), `FrontLeft` (4), `MidRight` (9), `MidLeft` (8), `BackRight` (7) and `BackLeft` (6). Once she has changed, a shot is traced against the `Body` set, then against the set of each tentacle still on. The first set it meets wins, and a shot that meets none passes her by. Before her change, or with a model of fewer than seven sets, her box takes the shot, with no hit group.

**Which tentacle** (`0x10395650`) goes by the hit group the blow's trace met (`m_LastHitGroup`). Damage that traces nothing keeps the last group.
- **Not a melee weapon's blow** (a shot, or any other damage):
  - group 1: her head;
  - groups 2 and 3: her body;
  - groups 4 to 9: tentacles 1, 0, 5, 4, 3, 2, on or not;
  - any other group: her body.
- **A melee weapon's blow** (the weapon's flags `0x18000`; `0x103952b0`):
  - group 1: her head;
  - an arm's group: the first tentacle still on, going back along that side (4: 1, 3, 5; 5: 0, 2, 4; 8: 3, 5; 9: 2, 4; 6 and 7 only their own), else her body;
  - her body or no group: a roll of 0 to 99 under `MeleeTentacleHitPercent` (35) strikes the first still on of 1, 0, 3, 2, 5, 4, else her body.
  - A swing traces no hitboxes, so its group is 0 and about a third of the blows land on a tentacle.

**What it does** (`0x10395750`). The blow's number is the damage that reaches her, all of it plain: a blow's, a shot's and a blast's points are worked out before (`ApplyMultiDamage`, `0x101c2c60`, with no `CVDmg_t`), a melee weapon's times `MeleeDamageScalar` (1).
- **A tentacle still on:**
  - it loses that many hit points; at 0 or less it is severed (below);
  - `Ming_xiao_tentacle_damage_emitter` plays where the blow landed, facing as she does;
  - the number floats over her ([UI.md](../UI.md#damage-floaters)) in place of the base's floater;
  - the blow's own damage becomes 0: nothing comes off her health.
- **A severed tentacle's group, her body, or her head while more than two tentacles are on:** her health takes a share, the number's whole points over `NohitDamageDivide` (3), made whole, at least 1.
- **Her head with two tentacles on or fewer:**
  - `SCHED_HIT_IN_HEAD` (`0x16b`);
  - the prop she carries is dropped;
  - the whole blow lands.
- **Then the base** takes what her code left of it.
  - Until 2027-01-01 OpenBL took a weapon's whole points from her health wherever a blow landed, in the belief that the base worked a weapon's damage out again from its `CVDmg_t` (`0x10330687`). It does so only for damage that carries one, and no blow or shot does ([melee.md](melee.md#resolution)). Cutting the tentacles off now matters: her body takes a third, her head the whole once two are left.

**Sever** (`0x10397410`):
1. She has lost that tentacle last. `SCHED_HIT_IN_TENTACLE` (`0x16c`) starts, and the prop the tentacle carries is dropped.
2. `Ming_xiao_tentacle_burst_emitter` plays at the tentacle's bone (attach type 2), for tentacles 0 to 5:
   - `Bip01 R Forearm`, `Bip01 L Forearm`;
   - `Bip01 R ForearmPiercing`, `Bip01 L ForearmPiercing`;
   - `Bip01 R ForearmThrowing`, `Bip01 L ForearmThrowing`.
3. A place is found for the severed tentacle. The bone where it is now, if `MING_XIAO_TENTACLE_HULL` (hull 17, 26 × 26 × 30) is clear of brushes and props there (`IsAreaClear`, `MASK_NPCSOLID_BRUSHONLY`). Otherwise eight points round it at its height, 20 units out, then 40 and so on: +x+y, +x, +x−y, −y, −x−y, −x, −x+y, +y.
4. `TentacleGenerator` makes it (`MakeNPC`, forced), put there facing as she does. It is tossed away from her middle at a tenth of 100 units a second, plus −10 to 10 across and 5 to 20 up. It is told its tentacle, its Ming and her enemy.
5. Only then is the tentacle gone: her severed list, mask, count, body value (so its model is hidden) and ideal range change. If the maker makes nothing, the tentacle stays on with no hit points left, and the next blow on it severs it again.

OpenBL's code:
- `sim::ming_xiao_take_damage` (called by `World::hurt_npc`, which is told how the damage came as `sim::HurtFrom`) picks the tentacle, works out the numbers and marks the loss.
- `game::MingXiao` plays the effects and makes the severed tentacle by her bone as last drawn.
- The shots' hitboxes: `game::trace_ming_xiao_hitboxes`.
- Tests: "Ming Xiao: which tentacle a blow strikes…" and "Ming Xiao: blows on her tentacles…" in `tests/test_ming_xiao.cpp`.

Where OpenBL differs, and what is not built yet:
- *OpenBL's:* the loss is marked as the blow lands, but the severed tentacle is made when `game::MingXiao` next runs (the same frame or the next). The damage arrives from inside the explosions' and the physics' loops, where making an entity is not safe. The loss is marked only when the map has the maker, as the original's outcome has it.
- *OpenBL's:* the severed tentacle stands on the floor under its place at once, as OpenBL's NPCs that are put somewhere do (`Npc::land`). It is not tossed, and it does not fall.
- *OpenBL's:* the place is looked for 1,024 times at most. The original looks for ever, with a warning after 32 tries.
- *OpenBL's:* only a melee weapon's blow counts as melee. The original asks what the attacker holds, so an explosion or a thrown prop of the player's counts as melee while a melee weapon is in hand.
- A blow that severs the tentacle holding a prop, or that strikes her head, makes her drop it ([her throws](#her-throws)).
- Her floater is also kept off while she is invincible (`+0x63d8`, `m_bInvincible`). That never happens there: the troika's `OnTakeDamage` refuses an invincible NPC's damage before it reaches her code ([damage.md](damage.md#invincible)).

## Her fight

Once she is the monster, `game::MingXiao` runs her fight: her own conditions, states and schedules on the troika's. Before her change, OpenBL's conversation and scripts keep her. The double of her change is left out; her proxies fight as she does ([the proxies](#the-proxies)). Nothing else fights for her: `game::NpcCombat` and `game::NpcReactions` leave the class alone.

**Each think** (0.1 s), as `CAI_BaseNPC` runs it:
1. **Her conditions.** The player is her enemy once she hates them (her change's `D_HT`) or they strike her. She sees them as `sim::Perception` does, or when they touch her. `COND_ENEMY_OCCLUDED` is set when the line from her eyes to the player's (the sight mask, past her) is not clear and does not meet them (`FVisible`, whatever her facing). Then her own (`GatherConditions`, `0x10394e40`), outside the idle state: for each tentacle, `CAN_ATTACK_*` when it can strike at all and one of its blows is made from where she stands. When none can strike at all, `MELEE_HELPLESS`, which nothing clears. Then `CAN_ATTACK_SPIT` when she can spit (below).
2. **Her state** (`SelectIdealState`, `0x103945a0`): combat with an enemy, else idle. A new state picks a schedule.
3. **Her schedule's interrupts** (below). One met picks a schedule. A schedule over picks the next at once.

**Can a tentacle strike** (`CanTentacleAttack`, `0x10398030`):
- The tentacle is on, its timer is out (`m_rflAttackTimers`), and no proxy is in her way (`m_bBlockedByFriend`, for all six).
- The player's distance, origin to origin, is in its reach: the front two from 100 to under 300, the middle two from 100 to under 200.
- The back two (150 or more) also need a prop she has gone for (`m_hThrowObject`) and to be the tentacle taking it (`m_eThrowingTentacle`). They have no blow, so nothing more is asked ([her throws](#her-throws)).
- "One of its blows is made from where she stands" is the troika melee's choice (`ChooseMeleeAttackSequence`, `0x10347180`) of the tentacle's activity, as `game::NpcCombat` makes it. A blow is made from the distance over the ground. Its own movement must not be stopped by anything but the victim. Its swing must pass through where the victim stands straight ahead.

**Her choice in combat** (`SelectSchedule`, `0x103941e0`), the first that applies:
1. A back tentacle's throw of a prop she carries ([her throws](#her-throws)).
2. The first tentacle, 0 to 5, that can strike: `TENTACLE_ATTACK_*` (for the back two, the throw's `TENTACLE_ATTACK_BACK_*`, whatever she holds).
3. She can spit: `ATTACK_SPIT`.
4. The player occluded: `CHASE_ENEMY_LKP`.
5. A prop to pick up (`PICKUP_THROWABLE_OBJECT`); a proxy closes in ([the proxies](#the-proxies)).
6. Cornered (`ming_xiao_charge`, 1): the player within 120 units.
   - If the charge is due (`m_flChargeReadyTime`): it is next due `ChargeResetTimeNormal` on (`Desperate` with fewer than three tentacles), and she `CHARGE_ATTACK`s.
   - If it is not due and she is helpless: it is due at once, and the first of the middle right, middle left, front right and front left that can strike at all strikes.
7. Else `HOLD_DISTANCE`. When idle: `SCHED_IDLE_STAND` (5 s).

**Her schedules** (`0x10646218` and on):

| Schedule | What she does | Cut short by |
|---|---|---|
| `TENTACLE_ATTACK_*` | Faces the player, then the tentacle's blow (below). | nothing |
| `CHARGE_ATTACK` | Faces the player; `ACT_ROAR_SHORT` (`Rear_Up`, moving as it plays; its event 1005 is the sentence `MX_CHARGE_ROAR`); then three passes of `ACT_CHARGE_ATTACK` (`charge_attack`, carried by its own movement, its strikes landing). | nothing |
| `HOLD_DISTANCE` | Her ideal range plus up to 50 (`TASK_ADD_SPECIAL_DISTANCE_ACCUM_RND`). She circles the player (`TASK_CIRCLE_ENEMY`, `0x102a6c6c`) for 1 to 3 s. | any tentacle's blow, the spit |
| `HOLD_DISTANCE_FAILED`, `CHASE_ENEMY_LKP_FAILED` | Faces the player, `ACT_IDLE`, 0.5 to 1 s. | any tentacle's blow, the spit |
| `CHASE_ENEMY_LKP` | Runs (tolerance 24) to a node she could shoot the player from. None: `_FAILED`. Then she runs on to where they were heading (`TASK_GET_DIRECTED_PATH_TO_ENEMY_LKP` 2.0; a failure just ends it). | seeing the player, any blow, the spit |
| `ATTACK_SPIT` | Faces the player, then [her spit](#her-spit). | nothing |
| `PICKUP_THROWABLE_OBJECT` | Walks to the spot beside the prop, keeping her facing, then takes it ([her throws](#her-throws)). Its failure: `PICKUP_THROWABLE_OBJECT_FAILED`, mode none, `ACT_IDLE`. | nothing |
| `TENTACLE_ATTACK_BACK_*` | Faces the player, then the throw (`ACT_THROW_RIGHT` / `_LEFT`). Its failure: `THROW_THROWABLE_OBJECT_FAILED`, as the pickup's. | nothing |
| `HIT_IN_HEAD`, `HIT_IN_TENTACLE` | Forced by [her damage](#her-damage) whatever she was doing. One pass of `ACT_HIT_HEAD` (`hit_yaw` −90 to 90) or `ACT_HIT_TORSO`. Then she faces the player, idle for 0.5 to 1.5 s or 0.25 to 0.75 s. | nothing |

**`hit_yaw` for the tentacle's hit** (`0x1039332c`) is the yaw from the lost tentacle's bone to her origin in the world (`UTIL_VecToYaw`, 0 to 360), negated, −15 to 15 off. It is not taken against her facing, so the reel's direction is wrong for most facings. Kept ([ORIGINAL_ISSUES.md](../ORIGINAL_ISSUES.md)).

**A tentacle's blow** (`TASK_VMING_XIAO_ATTACK_*`, `0x103937d0`):
- Her melee weapon (`item_w_mingxiao_melee`, from her template's starting kit) becomes active. The melee choice picks the blow; with none, one of the activity's sequences by weight.
- The tentacle's next blow is due `GetAttackDelay` from now.
- While it plays (`0x10393930`) she keeps turning to the player. Once it is over, her spit (`item_w_mingxiao_spit`) is active again.

**One blow a charge.** The charge's hit records strike over the whole of `charge_attack` (0 to 1), and a record forgets whom it struck only while it is out of its stretch (`MeleeSwingStep`, `vampire.dll` `0x103443d8`; the lists are emptied nowhere else), not as the sequence starts over. So whoever is struck in one of the three passes is not struck again in the next ones, and a charge knocks the player down (`ACT_KNOCKBACK_BIGUPPERCUT`) once at most. Read, not seen running. Until 2027-01-01 each of OpenBL's passes began afresh, so a charge could knock the player down three times (the owner's report). Code: `MeleeFighter::go_on`; test: "charges the near" in `tests/test_ming_xiao.cpp`.

**Her weapons.** A tentacle's blow lands with her melee weapon's dice. The charge's blows land with the spit's, since she holds the spit then. Kept ([ORIGINAL_ISSUES.md](../ORIGINAL_ISSUES.md)).

**Her shoot position.** Her weapon's lines and shots leave from 55 units above the place in question (`Weapon_ShootPosition`, `0x103338c0`). It would use the active weapon's `muzzleflash` attachment, but her spit's `w_null.mdl` has no bones. So it falls back on `m_HackedGunPos`, which `NPCInit` sets to 0 0 55 (`0x10298e18`). Her ranged weapon's `WeaponLOSCondition` (`CWeaponRanged`, `0x1024f330`) takes the place she would stand, adds that, and traces from there (`0x1024f3d0`).

**Blocking** (`WasMeleeBlocked`, [melee.md](melee.md)). She may dodge or block only while she holds her melee weapon, during a tentacle's blow. Her vt+0x510 is the troika's (`0x1014f7f0`), which always says yes. The blow must come from in front of her, and her reaction must say so. Her model has nothing to play for it. She has no flinch, knockback or flight either: her damage forces her own hits.

**Her pace** (her `SetActivity` hook, `0x103947b0`), set as the activity changes:
- **Playback rate:** `ACT_WALK` and `ACT_RUN` at `MingXiaoSpeedXMovement`; `ACT_MELEE_ATTACK` at `MingXiaoSpeedXAttack`; any other at `MingXiaoSpeedXGeneral`. Her tentacles' own `ACT_MELEE_ATTACK_*` count as other. Each rate goes by the tentacles she has, and is at least 0.1. A gait's ground speed goes with its rate.
- **Movement sound:** the gaits and the charge start `character/monster/ming xiao/movement.wav` (`0x1039ab30`: `CHAN_BODY`, volume 1, attenuation 0.8). Any other activity stops it (`0x1039aca0`).
- **Turning** (`MaxYawSpeed`, `0x10394930`; degrees a second are ten times these): `TurnSpeedAttack` during her tentacles' blows, else `TurnSpeedNormal`.

**Her hull** is `MING_XIAO_HULL` (hull 15, 68 × 68 × 100, `0x102d5800`) once she has changed (`sim::npc_hull`). She walks hull 15's links of the map's node graph.

**Circling** (`TASK_CIRCLE_ENEMY`):
- Her walk, at an angle to her facing (`0x102b59e0`): 30 to 45° when the player is over 32 units beyond the wanted distance; 170 to 179° when they are as much within it; 80 to 120° otherwise; either side.
- It is tried twice, each where there is room (`0x102a1650`): 40 units a second ahead and 64 to the side for the wait, with a floor there. She has no `ACT_COMBATMOVE`, so she walks with `ACT_WALK` blended by `move_yaw`, and faces the player.

**The chase's node** (`TASK_GET_PATH_TO_ENEMY_LKP_LOS`, `0x102844d1`, through `FindLos`):
- `FindLosNode` (`0x10302e50`) searches outward from the node nearest her, nearest her first, over the links she takes, skipping her own node. Locked nodes are skipped too.
- A node qualifies when it is more than 65 and less than 1024 from where she last knew the player. Those are the least and the most of her spit's ranges (65 to 300, 150 to 1024), within `m_flDistTooFar` (1024).
- From the node, her weapon's line must be clear (`TestShootPosition`, `0x1026fbe0`, with the node's place, `0x102fb0d0`): `MASK_SHOT`, past her, from her shoot position on the node to the player's eyes over their last known place. Clear, or meeting the player.
- She holds no hint, so any node is a valid shoot position (`IsValidShootPosition`, `0x1028b0b0`).
- The node found is locked for a second.

### Her spit

**Can she spit** (`COND_VMING_XIAO_CAN_ATTACK_SPIT`, `GatherConditions` after her tentacles, `0x10394ef5`):
- The player is more than 200 units off, origin to origin, and no proxy of hers is in the way.
- She has her ranged weapon and an enemy. Its next shot is due (`0x10252450`; *inferred:* `Attack_Rate`, 0.25 s, after the last, the weapon's write not read). Her spit's time has come (`m_flSpitAttackTimer`).
- Two lines of her weapon, from her place, are clear to the player's body target moved 0.3 of the player's width to either side, across the way from her. The body target (`BodyTarget`, `0x10174e60`) is their place raised by their view's height times 0.5 to 1.

**The attack** (`TASK_VMING_XIAO_ATTACK_SPIT`):
- Her ranged weapon becomes active, and `ACT_RANGE_ATTACK1` (`Spit Attack`) plays at her general rate.
- Her next spit is due her spit delay from now ([her state](#her-state)).
- She keeps turning to the player while it plays, and the schedule ends with it.

**Its event 3031** (`0x10392a70`): `Ming_xiao_vomit_emitter` at `Bip01 MouthRoot` (attach type 2), then the base's. The base hands it to her ranged weapon (`CWeaponRanged`, `0x102387b0`): its `attack_npc` sound (`spit_ball.wav`) and one projectile.
- It leaves from her shoot position.
- Her aim is her own (`0x10395d00`): the base's target, 20 units higher. The base's target (`0x10278650`) is where she last knew the player, raised as their body target is above their place.
- So a still, standing player is aimed at 52 to 84 units above their feet. Aimed above their box's 72, about three spits in eight, it passes over them (worked out from the figures, not seen in play).
- Its spread (`SpreadAngle` 3) is as other shots'.

**The projectile** (`vampireprojectile_mingxiaospit`, `CVampireProjectile_MingXiaoSpit`, vtable `0x104e3284`):
- It flies straight at `projectile_velocity` (750 units a second), with no gravity. It trails `Ming_xiao_vomit_projectile_emitter` (`projectile_particles`), and its `w_null.mdl` draws nothing. The player's Celerity slows it, as it does other shots ([disciplines.md](disciplines.md#celerity)).
- Meeting the player's box, or another character's hull first, it strikes them. The player's hitboxes decide its damage, as for any shot ([melee.md](melee.md#a-shots-damage)), with the spit's dice.
- Its `Touch` (`0x103f1950`) then sticks it on them (`projectile_sticks`), and it goes where they go.
- That `Touch` also slows them for 7 s: `BeginSlowEntity` (`0x103326b0`) adds 500 to their `Encumbrance`, which divides the player's moves ([tzimisce.md](tzimisce.md#its-line-of-fire)).
- It plays `Ming_xiao_vomit_player_emitter` over their body (`0x101d26b0`, attach type 1). On the player it also plays `Ming_xiao_hud_vomit_emitter` in the middle of their view (`0x101d2780`, attach type 14). Both give off for their 210 frames, 7 s.
- At 7 s its `Think` (`0x103f1b60`) takes the 500 off (`EndSlowEntity`, `0x103327f0`) and removes it. Each spit slows on its own, so two stuck spits take 1000.
- Meeting the world first, it plays `Ming_xiao_vomit_impact_emitter` where it is, with the impact and hole of its `bullet` group (`impact_snd_group`).

### In OpenBL

OpenBL's code:
- `game::MingXiao::update`, called by the program each frame. It returns her blows, resolved as other NPCs' are.
- `game::NavGraph::los_node`; `sim::kMingXiaoHull`; `game::NpcActions::set_pose`, which carries `hit_yaw` to the renderer (`render::EntityState::poses`).
- Her spit: `game::MingXiao::spits` (in flight, or stuck on whom it struck), `take_world_hits`, `spit_weapon` and `spit_item`. The program draws the trails, resolves the spits' blows as shots, and shows their impacts on the world. Her 3031 is hers alone: the program's shot for a scripted gunman's 3030 to 3044 passes her by.
- Tests: "Ming Xiao's fight: her rates…", "…once the monster she strikes…", "…the line-of-sight node…" and "…she spits at the player…" in `tests/test_ming_xiao.cpp`.

Where OpenBL differs:
- *OpenBL's,* as `game::Tzimisce`:
  - her memory of the player: their true place for 2.5 s after sight, then where she last heard them; lost after a minute unseen;
  - a run that gets nowhere for 3 s fails;
  - circling turns to its new way at 270° a second.
- *OpenBL's:* a schedule's failure with no fail schedule of its own picks again (the base's `SCHED_FAIL`).
- *OpenBL's:* a spit meeting the world is gone at once. The base's `Touch` (`0x101eec30`) leaves a sticking projectile there until a removal time not read. It draws nothing there.
- *OpenBL's:* the vomit effects are taken away 9 s after they start, what they gave off faded.
- *OpenBL's,* as `game::TzimisceHeadClaw`: a new map or a loaded game starts with the player's `Encumbrance` at 0. Her spits are not saved.
- *Inferred:* a spit takes its weapon's dice and impact whatever she holds when it lands. The base's damage path for a projectile was not read through.
- *Inferred:* the 1005 sentence plays at volume 1, `SNDLVL_TALKING` (80). The base's handler was not read through.

Leads not acted on:
- Event 1005 (`SCRIPT_EVENT_SENTENCE`) for the other NPCs. OpenBL plays it only for her.
- The nodes' hull offsets, which `FindLosNode` may add to a node's place for her hull. OpenBL uses the node's own place.
- The links' runtime flag `0x1000` and the search's `nSearchRandomizer`. OpenBL takes neither.
- `WeaponLOSCondition`'s look through a breakable in the way. OpenBL counts it as blocking.
- `spit_ball_loop_in_air.wav` is not named in vampire.dll at all.
- Whether a slowed NPC moves slower. `BeginSlowEntity` also adds to the character's float at `+0x10a8`, and OpenBL's NPCs do not read `Encumbrance`.
- The base's target is 30 units lower for a player whose stat 11 of their stat block 3 is 5 (`0x102787a8`). Which stat that is was not found: the blocks' numbering is not stats.txt's order (`BeginSlowEntity`'s `Encumbrance` is stat 26 of block 0, the 34th of `Attributes`). If block 3 is `Active_Disciplines` in order, it is `Active_Protean` 5, the war form on all fours. OpenBL never lowers it.
- The spit weapon's magazine (1, reload 2.5 s) for an NPC. Her 9 s or more between spits leave it moot.

## The severed tentacle

`npc_VMingXiaoTentacle` is `CNPC_VMingXiaoTentacle`, a troika NPC. `TentacleGenerator` makes one as she loses a tentacle ([Sever](#her-damage)), from the template `MingXiaoTentacle`: 10 health (`Max_Health`), Dodge 4, the equipment `MingXiaoTentacle` (`item_w_mingxiao_tentacle`), squad and team `MingXiao`, and hating the player (`D_HT` 5). The maker names it `Tentacle` and gives it `MingXiao_tenticle.mdl`, which has one idle.

**Its life** goes in phases. Each phase's time is set as the phase is first chosen in (`SelectSchedule`, `0x1039de20`): 4 s, 0.5 s, 10 s and 9999 s.

| Phase | What it does | Its time over |
|---|---|---|
| 0, the tentacle | flops where it fell (`WRIGGLE`: `ACT_IDLE`, until its time is over) | `TRANSFORM_TO_GRUB` |
| 1, turning into a grub | waits (`TRANSFORM_TO_GRUB_IDLE`) | `START_GRUB` |
| 2, the grub | keeps away from the player (below) | it asks her to rise as a proxy ([the proxies](#the-proxies)) |
| 3, rising into a proxy | morphs, and she makes the proxy in its place | |

- **`CHANGE_MODEL`** (`StartTask`, `0x1039c4c0`): for phases 0 to 2, `MingXiao_baby.mdl` and `MING_XIAO_TENTACLE_HULL` (17). Turning into a grub, `Ming_xiao_tentacle_transform_emitter` plays at its place. For phase 3, `MingXiao_transformation.mdl`, her hull (15) and `Ming_xiao_baby_transform_emitter`.
- **`CHANGE_PHASE`**: its flopping loop stops (`0x1039f310`, `SND_STOP` on its channel), and the new phase's time is set when it next chooses. It is invincible in every phase but the grub's.
- **Its landing.** Its first think on the ground (`RunAI`, `0x1039e3d0`) plays `tentacle_hit_ground.wav` on `CHAN_BODY` and starts `tentacle_flopping_loop.wav` on `CHAN_WEAPON`, both at volume 1, attenuation 0.8.
- **Invincible from the start.** Its `Spawn` sets `m_bInvincible`, phase 0 and no times. So the tentacle can be struck only as a grub.

**The grub's choice** (`SelectSchedule`, with `SelectIdealState`, `0x1039e310`: alert with an enemy, else idle):
- **Idle:** its phase over and her leave given, it rises ([the proxies](#the-proxies)); else `GRUB_IDLE` (`ACT_IDLE` for 5 to 10 s).
- **Alert**, in order:
  1. Told to scatter (below): `SCATTER`.
  2. Its phase over and her leave given: it rises.
  3. Its failed-evade time not out: `WANDER`. Nothing sets that time (`MARK_EVADE_FAIL` completes and sets nothing), so this is never chosen.
  4. The player within 256 units of where it thinks they are: `EVADE`.
  5. Its hide time out and a roll of 0 to 99 under 50: `HIDE`.
  6. Else `TAUNT`: it faces the player for 1 to 3 s.

**Its conditions** (`GatherConditions`, `0x1039ec10`): `FLEE` with the player within 256 and its failed-evade time out; `PHASE_EXPIRED` with its phase's time over. They interrupt as `scheds.txt` has it: `WRIGGLE` and its wait on `PHASE_EXPIRED`; `GRUB_IDLE` on a new enemy, the sight of them, or `SCATTER`; `EVADE` on the enemy lost or `SCATTER`; `TAUNT` on those or `FLEE`.

**Its schedules:**
- **`EVADE`**: `FIND_EVADE_PATH` (`0x1039c4c0`, case `0x14f`). `FindBackAwayPos` (`0x102edae0`) finds a node to back away to, 512 units from the player, where its hull can stand. Then five points round the node are tried as for the rats: along the axis where the player lies farther off, 0 to 60 units toward them; along the other, −80 to 80; half its step height (9) up. The first where its hull is clear (`IsAreaClear`, `0x102a0fb0`) is kept, else the node itself. It runs there (`ACT_RUN`, tolerance 12).
  - While it runs, `RunAI` re-aims the run every 1 to 2 s with the player within 256: `FindBackAwayPos` again, without the jitter.
  - Its fail schedule is `EVADE_FAILED`: facing the player, `ACT_SMALL_FLINCH` for 0.25 to 0.75 s, then `ACT_IDLE` for 0.25 to 1 s.
- **`HIDE`**: after a 0.2 to 0.6 s wait, `FIND_HIDE_PATH` (case `0x151`): 200 units past her from the player, −20 to 20 off each way. Not clear there, it fails to `TAUNT`. Found, its next hide is not before 5 to 15 s from now. At the end it faces the player for 0.25 to 0.75 s.
- **`SCATTER`**: after the same wait, `FIND_SCATTER_PATH` (case `0x152`): with the player within 512, backing away from a point a quarter of the way from them to her; else (or none so) from her place. It fails to `SCATTER_RANDOM`: a random way of 256 units on along its facing (`TASK_GET_PATH_TO_RANDOM_NODE`, the navigator's `FindShortRandomPath`, `0x102ff3e0`). That fails to `SCATTER_FAILED`, which starts `SCATTER` again.
- **`TAKE_HIT`**: any damage it takes clears its hide time and sets this (`OnTakeDamage_Alive`, `0x1039e890`). `ACT_SMALL_FLINCH` plays to its end, then it faces the player for 0.25 to 0.75 s.

**Her `CoordinateTroops`** looks at one severed tentacle a think, by turns, in her severed list's order (`0x103998d0`). A grub not hiding nor scattering, within 128 units of her and ahead of her is told to scatter from her place (`0x1039ef90`: `COND_VMING_XIAO_TENTACLE_SCATTER`). Ahead means its way from her, made unit length, is at least 0.25 along her facing.

**Her enemy is handed over** as each tentacle is severed (`0x10397380`): it knows where the player is (`UpdateEnemyMemory`), takes them as its enemy and gets `COND_NEW_ENEMY`.

### Its death

The troika's `OnTakeDamage` (`0x102bed30`) refuses its damage while it is invincible. As a grub, the killing blow (`Event_Killed`, `0x1039e900`) starts its death (`Die`, `0x1039e970`) and leaves it alive, dying and invincible:
- the tentacle, or one turning into a grub: its flopping stops and `EXPLODE_DIE`;
- the grub: `DELAYED_DIE`;
- one rising into a proxy: `DELAYED_DIE` if its model has `ACT_DIESIMPLE`, else `SIMPLE_DIE`.

Each death schedule waits 1 to 4 s in `ACT_IDLE`. `DELAYED_DIE` then plays `ACT_DIESIMPLE` (the grub's `Death`, 46 frames) and holds its end. Then `Ming_xiao_baby_death_emitter` plays at its place (`PARTICLE_EXPLODE`, case `0x155`), and `TASK_DIE` kills it again. This second `Event_Killed` tells her (`OnSeveredTentacleDied`, `0x103979d0`). If the severed tentacle she has for it is this one, **she has lost it for good** (`0x10397930`):
- its place in her severed list, its proxy and its registration are cleared;
- its hit points are `TentacleHPRegrown`;
- its next blow is not before 10 s;
- its regrowth is due in 1 s;
- its regrowth gesture plays ([the regrowth](#the-regrowth)).

Then the base's `Event_Killed` kills it.

### In OpenBL

OpenBL's code:
- `sim::Npc` keeps its state (`sim::MingXiaoTentacleState`) and saves it. Its `MakeInvincible` input sets `invincible` from its parameter, for every NPC.
- `World::hurt_npc` refuses an invincible NPC's damage ([damage.md](damage.md#invincible)) and starts the tentacle's death (`sim::ming_xiao_tentacle_take_damage`).
- `sim::ming_xiao_tentacle_lost` is her side of its death.
- `game::MingXiaoTentacle` (`src/game/ming_xiao_tentacle.cpp`) runs its schedules on the simulation thread, called by the program after `game::MingXiao`. Her `CoordinateTroops` is `game::MingXiao::coordinate`.
- `game::NavGraph::short_random_path` is `FindShortRandomPath`. `NavGraph::back_away_node` is shared with the rats.
- `game::NpcCombat` and `game::NpcReactions` leave the class alone. The program's blows on it make it neither dodge nor react: its damage forces its flinch.
- Tests: "Invincible NPCs refuse all damage…", "The pathfinder's short random path…", "Ming Xiao's severed tentacle flops for 4 s…" and "Ming Xiao's fight hands her enemy to each severed tentacle…" in `tests/test_ming_xiao.cpp`.

Where OpenBL differs:
- *OpenBL's:* the dying tentacle keeps 1 hit point until its death schedule ends. The original's is at 0 or less, its life state dying. The killing blow's points still float.
- *OpenBL's,* as `game::MingXiao`: its memory of the player, a run that gets nowhere for 3 s failing, and a failure with no fail schedule picking again.
- *OpenBL's:* a schedule ends and the next is chosen in the same step.
- *OpenBL's:* `FindShortRandomPath` ends its way at a node with no neighbour that scores better than −1 (each exactly back along the way).
- *OpenBL's:* the node locks its random way keeps off are hers alone. The original's locks are on the graph's nodes, shared by every NPC.
- *Inferred:* her facing is `m_vecForward`, which `CoordinateTroops` reads. Where the field is written was not read.
- *Inferred:* the ideal state is taken as a schedule is chosen (Source's `MaintainSchedule`).
- The flopping tentacle keeps the human hull until it turns (the constructors set 0; `CHANGE_MODEL` is the only other writer found). *Not built:* its 5 s of ignored collisions. In OpenBL another character in its way stops it from the start.

Leads not acted on:
- The troika's `OnTakeDamage` fires an output of its own when it refuses damage, at most once a frame (`+0x5e0c`). Its name was not found.
- The grub's model has no dodge or block sequence. `MELEE_DODGE` (`ACT_STEPBACK`) and `MELEE_BLOCK` (`ACT_BLOCK`) would play nothing.
- `TASK_DIE` and `TASK_DIE_IMMEDIATE` beyond `Event_Killed` were not read. OpenBL kills it through `World::kill_npc`. It has no `.phy`, so no ragdoll.
- Spectral Wolves make their victim invincible for a while. That is not modelled.
- `SelectSchedule` clears the field `+0x5b80` with an enemy. Its use was not found.
- `SquadNewEnemy` at the handover. OpenBL's handover covers each severed tentacle on its own.

## The proxies

A proxy is another `npc_VMingXiao`, made by her `ProxyGenerator` from a grub of hers. It is a smaller copy of her: template `MingXiaoProxy` (325 health, the sound group `Ming Xiao Proxy`, her equipment), named `Proxy`, `models/character/monster/MIngXiao/MingXiao.mdl`, hating the player (`D_HT` 5), squad and team `MingXiao`. Its tentacle (`m_iTentacleID`) is the grub's, and its `m_hParentMingZhao` is her; she has −1 and none.

**Her leave** (`RequestProxy`, `0x10397b40`, asked through the grub's `0x1039eee0`). She gives it only:
- once her proxy time (`m_flProxyReadyTimer`) has come;
- to her severed tentacle for its tentacle.

A tentacle already registered for a proxy (`m_rbProxyRegistered`) is let at once. Otherwise she counts her tentacles with a proxy alive or registered: with any, no; with none, it is registered and let. So **one proxy at a time**: while one is registered or alive, every other grub is refused.

**The rise.** The grub asks as it chooses, its phase over (idle first thing; alert after a scatter it was told). Given leave, it rises where it is if there is room for her (`0x1039ee20`: `IsAreaClear`, mask `0x202400b`, past itself, for her hull with its x and y doubled: 136 by 136 by 100). Without room it goes first where there is:
- **`TRANSFORM_TO_PROXY_PRE`** (fail schedule `_FAILED`): `TASK_SET_TOLERANCE_DISTANCE` 0; then `FIND_TRANSFORM_PATH` (`RunTask` `0x1039d750`, case `0x150`), one hint a think. A cursor all grubs share (a static, `0x1093bd34`) walks the hint list (head `0x10925450`, next `+0x5d8`; each new hint is put first, `0x102d2e84`, so the map's last comes first) to the next of type 19000 (`+0x5dc`). There is none from the cursor on: the cursor goes back to the head, and the task neither completes nor fails. Otherwise, if that hint has room for her and the navigator finds a way there (`SetGoal`: `GOALTYPE_LOCATION`, `ACT_RUN`, tolerance −1), the task is done. Either way the cursor moves past it. `ch_temple_4` has twelve: `info_hint` `TransformHint`, type 19000, all at z −503. Then `TASK_RUN_PATH` and `TASK_WAIT_FOR_MOVEMENT`, and it chooses again.
- **`TRANSFORM_TO_PROXY_FAILED`** (its run failing): `ACT_IDLE` played, a 0.5 s wait; then `SCATTER_GRUBS` (her `0x10397e00`) tells each other severed tentacle of hers still alive to scatter from this one's place (`0x1039ef90`, whatever its phase); then 2 to 3 s.
- **`TRANSFORM_TO_PROXY`** (its own fail schedule, no interrupts):
  1. `CHANGE_MODEL`: `MingXiao_transformation.mdl`, her hull (15), attack extents 64 by 64 by 32, and `Ming_xiao_baby_transform_emitter`.
  2. `CHANGE_PHASE`: phase 3, invincible.
  3. `MORPH` (case `0x14c`). Its `StartTask` makes it think every frame (`m_bForceFrequentThink`). Its `RunTask` sweeps the model's flex controllers in turn. The model has 20: `F01` to `F20`, each driving a flex `frame01` to `frame20` of one mesh. Controller *i* (from 0) is 1 at *i* × 4/(*n* − 1) seconds into the task and falls to 0 that far either side, set by name (`SetFlexWeight`). At 4 s the task is done. A model with at most one controller is done at once.
  4. `SPAWN_PROXY` (case `0x14e`, `0x1039ef10`): her `SpawnProxy`, then `UTIL_Remove` on the grub, which goes with or without her.

Chosen in phase 3 again, it rises again where it stands if there is room, else `_PRE`. That happens only when the morph is cut short.

**`SpawnProxy`** (`0x10397c70`) needs the grub to be her severed tentacle for its tentacle, and registered. Her `ProxyGenerator` (found once, `0x1093bc54`) makes an NPC at the grub's place, forced (`0x10310cf0`: `MakeNPC(true)`, past its limits). She keeps it as that tentacle's proxy. It faces as the grub did, takes the tentacle and her as its parent, and is changed (`+0x6678`). All its think timers are set to now (`0x102c23f0`), so it thinks at once. Then she hands it her enemy (`0x10397380`), as to a severed tentacle. Its own `Spawn` ran before the tentacle was set, so its first spit is not before her `SpitAttackTime`, not the proxy's.

**A proxy's fight** is hers (`IsProxy`, `0x10398870`, tells them apart), but:
- **Closing in.** Its `SelectSchedule` (`0x103942b9`), after the chase where it cannot see the player and the pickup (step 9), closes in on them: `CLOSE_DISTANCE`. It neither charges nor keeps its distance.
  - `CLOSE_DISTANCE`: tolerance 30, `FORCE_RELAXED_ANIMS`, `TASK_GET_DIRECTED_PATH_TO_ENEMY_LKP` 1.0, the run. It fails to `_DIRECT`.
  - `_DIRECT`: the same to where it last knew the player (`TASK_GET_PATH_TO_ENEMY_LKP`). It fails to `_FAILED`.
  - `_FAILED`: it faces the player, `ACT_IDLE` for 0.5 to 1 s.
  - Each is interrupted by her six `CAN_ATTACK` conditions and the spit's.
- **Its rates** (her `SetActivity` hook, `0x103947b8`): `ProxySpeedXMovement` for `ACT_WALK` and `ACT_RUN`, `ProxySpeedXAttack` for `ACT_MELEE_ATTACK`, `ProxySpeedXGeneral` for the rest, as they are: no 0.1 floor, no tentacle count. Its `movement.wav` starts and stops as hers.
- **Its spit** waits `ProxySpitAttackTime` (`0x10397f76`).
- **Its damage** goes to the base as it comes (`0x10395ae6`): it has no tentacles to sever.
- **Only she** regrows tentacles and coordinates her troops (`NPCThink`, `0x10394bcf` and `0x10394c3e`).

**Blocked by a friend.** `CoordinateTroops`, at her turn for a tentacle with a proxy, looks at that proxy (`0x103999f0`), she having an enemy. It clears her flag and the proxy's (`SetBlockedByFriend`, `0x1039aaf0`, `+0x6750`). Then it takes three ways by their origins, each made unit length with its length kept: d1 from her to the proxy, d2 from her to the player, d3 from the proxy to the player.
- She is blocked if |d1| < |d2| and d1 · d2 > 0.965: the proxy stands between her and the player.
- The proxy is blocked if |d1| < |d3| and d1 · d3 < −0.965: she stands between it and the player.

A blocked one's tentacles cannot strike (`CanTentacleAttack`) and it cannot spit. Nothing else writes the flag but her `Spawn`, so a proxy dying while it blocks her leaves her blocked until the next proxy rises ([ORIGINAL_ISSUES.md](../ORIGINAL_ISSUES.md)).

### A proxy's death

Its killing blow (`Event_Killed`, `0x10395ba0`, its death not begun) calls `Die` (`0x10395c70`). That sets `DIE_PROXY` (hers would be `DIE`), its life state, its death begun (`m_bPlayedDeathAnim`) and `m_bInvincible`. `DIE_PROXY`:
1. `DONT_INVESTIGATE`, `NO_DIALOG`, `TASK_SET_DYING`;
2. `PARTICLE_DEATH_PROXY` (her `StartTask`, case `0x15f`): `Ming_xiao_death_proxy_emitter` over its body (`0x102c4310`, attach type 1), and `Ming_xiao_death_proxy_emitter2` at `Bip01 Spine6` (`0x102c42a0`), which does not ship;
3. `ACT_DIESIMPLE` played (`mingXiao_death`, 71 frames), at its general rate;
4. `TASK_DIE`, which kills it again.

This second `Event_Killed` tells her (`OnProxyKilled`, `0x10397a50`, through `0x1000be6f`). Her next proxy is not before `ProxyRespawnTime` (by the tentacles she has, at least 0) from now. If the proxy she has for its tentacle is this one, **she has lost that tentacle for good** (`0x10397930`, as for [a severed tentacle's death](#its-death)). Then the base's `Event_Killed` kills it. (Hers, with `ming_xiao_grub_death` set, also begins her severed tentacles' and proxies' deaths: [her death](#her-death).)

### In OpenBL

OpenBL's code:
- `sim::ming_xiao_request_proxy`, `ming_xiao_spawn_proxy`, `ming_xiao_proxy_killed` and `ming_xiao_take_killing_blow` (`src/sim/ming_xiao.cpp`). `World::hurt_npc` starts a proxy's death. The proxy's state (its `dying` and killer too) is saved with it.
- `game::MingXiaoTentacle` runs the rise: its leave, the room, the hints, the morph and the grub's going. `game::MingXiao::spawn_proxy` makes the proxy and hands it her enemy.
- `game::MingXiao` fights each proxy as her, with `CLOSE_DISTANCE` and `DIE_PROXY`. Its `coordinate` is `CoordinateTroops` with the proxy look.
- The morph's weights go from the simulation to the renderer as poses do: `game::NpcActions::set_flex`, `NpcActions::Playing::flexes`, `render::EntityState::flexes`, under the face's controllers in `render::CharacterRenderer`.
- Tests: "Ming Xiao's fight: her rates…", "Ming Xiao's proxies: one at a time…" and "Ming Xiao's grub rises into a proxy…" in `tests/test_ming_xiao.cpp`.

Where OpenBL differs:
- *OpenBL's,* as the severed tentacle's: the dying proxy keeps 1 hit point and holds its death's last frame until `TASK_DIE`, then `World::kill_npc` kills it. The model has no `.phy`, so no ragdoll.
- *OpenBL's:* the proxy stands on the floor under the grub's place at once (`Npc::land`).
- *OpenBL's:* the transformation model's one sequence (`idle`) loops while it morphs.
- *OpenBL's:* the hint cursor goes back to the head with each new map (the original's static lasts the game) and is not saved.
- *Inferred:* the hint list is every entity with a hint type, the map's last first.
- *Inferred:* the run to a hint takes the schedule's tolerance of 0. What the navigator makes of `SetGoal`'s −1 was not read.
- *Inferred:* the proxy look takes her enemy's place as the player's feet (their origin).

Leads not acted on:
- Attack extents (`SetAttackExtents`, `CBaseEntity`'s `vt+0x3c`): OpenBL keeps none, for any NPC.
- `Ming_xiao_baby_transform_emitter` and `Ming_xiao_death_proxy_emitter2` are not in the shipped `particles/`. OpenBL asks for them, so a mod that adds them is shown.
- The static at `0x1093bd30` next to the hint cursor, in the navigator goal `FIND_TRANSFORM_PATH` builds. Its use was not read.
- `TASK_SET_DYING` and `TASK_DIE` beyond `Event_Killed`, as for the severed tentacle.
- The other `IsProxy` call (`0x1039a2b1`) is the developer command `ming_xiao_particle`, which shows one of her effects and passes proxies by. OpenBL's console does not have it.
- A proxy goes for props as she does: the pickup comes before its `CLOSE_DISTANCE`.

## The regrowth

A tentacle she has lost for good grows back. Its grub died, or the proxy that rose from it (`0x10397930`, [above](#its-death) and [a proxy's death](#a-proxys-death)).

**The gesture.** As the tentacle is lost, she plays `ACT_TENTACLE_REGROW_FRONT_RIGHT` plus its number (`0x1124` + *i*) as a gesture over whatever she is doing: `CBaseAnimatingOverlay::AddGesture` (`0x100991b0`), autokilled.
- If that gesture is still playing, it starts over (`vt+0x438`, `vt+0x43c`).
- Otherwise it takes the first free one of her four overlay layers (`vt+0x440`, `0x10099470`). With none free it does not play.
- The layer (`0x10099020`) plays at rate 1, with blends of 0.2 of its cycle in and out (none for a snapping sequence).
- Each regrowth sequence (`Tenticle Regrow Front Right` and so on) is 39 frames at 4 fps, so it lasts 9.5 s (38 frames on).
- Its two events turn the tentacle's physics chain over to the animation and back ([ANIMATION.md](../ANIMATION.md#bone-chains)):
  - `EVENT_PHYSICSCHAIN_OFF` (2070) at cycle 0;
  - `EVENT_PHYSICSCHAIN_ON` (2071) at 0.79, 7.5 s in.
  - Each names the tentacle's root bone (`Bip01 R MainTenticleRoot`, `… PiercingTenticleRoot`, `… ThrowingTenticleRoot`, and the left ones).
- The overlay's `DispatchAnimEvents` (`0x10098c80`) runs each layer's events after the sequence's (`CAnimationLayer`'s, `0x10098cd0`). A layer's event fires as the layer's cycle passes it, so one at cycle 0 fires as the layer begins. Only events under 5000 fire there (`0x10098d49`), the server's.

**Back on.** Each think of hers, not a proxy's (`NPCThink`, `0x10394bd8`, before `CoordinateTroops`), a tentacle whose regrowth time has passed (strictly) is on again:
- its severed bit is cleared, so her body value shows it again;
- its regrowth is no longer due (`FLT_MAX`);
- her count goes up, and her ideal range is worked out again.

So the tentacle shows again a second after it was lost, while its gesture plays on. It takes `TentacleHPRegrown` hit points (80), and its first blow comes no sooner than 10 s on.

OpenBL's code:
- `sim::ming_xiao_tentacle_lost` notes the gesture's start (`MingXiaoState::regrow_gestures`, saved). `sim::ming_xiao_regrow` puts the tentacle back on, and `game::MingXiao::regrow` calls it each think. That function also forgets a gesture once its sequence is over.
- The program hands her gestures to the renderer as `render::EntityState::layers`, each with its age. The renderer adds each one once, as far along as it is (`anim::AnimationPlayer::add_gesture`, four layers at most).
- The renderer runs every NPC's gesture events under 5000 as the original does, so the regrowth's turn the chain off and on. Gestures from a choreographed scene's lines fire theirs too, as the original's do; until now OpenBL fired only the events of the sequence.
- Tests: "Ming Xiao's tentacle lost for good grows back a second on…" in `tests/test_ming_xiao.cpp`, and "Animation integration: gestures added over the sequence…" in `tests/test_animation.cpp`.

Where OpenBL differs:
- *OpenBL's:* `gesture()`, the single gesture of a scene's line or the player's reload, still replaces the one before it. It counts as one of the four layers when a gesture is added.
- *OpenBL's:* a gesture seen first part-way (she came into view, or a game was loaded) begins as far along as it is. Every event it has passed fires then, so the chain ends where it should.

## Her throws

Her back tentacles (4 and 5, the throwing ones) have no blow of their own. Instead they pick up a pedestal beside her and throw it at the player.

Her fields:
- `m_hThrowObject` (`+0x6718`);
- `m_eThrowingTentacle` (`+0x671c`);
- `m_vecPickupTargetPos` (`+0x6720`);
- `m_vecPickupSavedForward` (`+0x672c`);
- `m_hPhysicsAnimlink` (`+0x6738`);
- `m_eThrowableObjectMode` (`+0x673c`: 0 none, 1 pathing, 2 grabbing, 3 carrying, 4 throwing).

**Going for one** (`0x10396bc0`, the fifth item in her choice, before a proxy's `CLOSE_DISTANCE`):
- She must not be going for a prop already, and both back tentacles' timers must be out (`m_rflAttackTimers` 4 and 5).
- A roll of 0 to 99 must come under `ThrowChance` (30). Then `FindThrowable` (`0x10398b20`) looks for a prop:
  - The player must be 150 units off or more (`m_flPlayerDistance`), a back tentacle must be on, and `ming_xiao_pickup` must be 1.
  - It searches every entity within 257 units of her origin. Each time it takes one, the search sphere shrinks to that one's distance.
  - An entity is taken when it is not shunned, its name starts with `Pedestal` (`strncmp`, 8 characters), it is at rest (each part of its velocity within 0.1), and a back tentacle can take it (`0x103989b0`).
  - That last test: the prop is within 64 units of her height. Over the ground, the cosine of its angle from her facing is −0.17 to 0.5, which is 60° to 100° off on either side. On her right, tentacle 4 takes it, else tentacle 5, if that tentacle is on.
  - The last one taken wins, with its tentacle. The spot to take it from (`0x10398890`) is the prop's place plus 15 units along her facing and 70 to the side away from it. Her facing is saved.
- When one is found:
  - she shuns it for 20 s (`0x103662d0`);
  - she passes through it from now on (`StartIgnoringCollision`, `0x102c4380`, with no stop time);
  - mode becomes pathing and she runs `PICKUP_THROWABLE_OBJECT`.

**The pickup** (`SCHED_VMING_XIAO_PICKUP_THROWABLE_OBJECT`):
- Tolerance 2. She gets a way to the spot (`TASK_VMING_XIAO_PATH_TO_THROWABLE`, `0x10393183`), then `TASK_WALK_PATH`, so she walks.
- In pathing and grabbing modes her think (`0x10394990`) keeps her facing the saved way (`AddFacingTarget`). So she may walk to the spot sideways or backwards.
- At the spot: mode becomes grabbing, and she plays `ACT_PICKUP_RIGHT` (`tenticle_R_Pickup`) for tentacle 4, else `ACT_PICKUP_LEFT` (`tenticle_L_Pickup`) (`0x1039321f`).
- The animation's event 2040 takes the prop in grabbing mode (at cycle 0.625 on the right, 0.278 on the left). When the animation ends, the task takes it unless she carries it already (`0x10393cf2`). Then mode becomes carrying.
- **Taking it** (`0x10398db0`): a `phys_animlink` (`0x1014f210`) holds the prop's origin at `Bip01 R ThrowingTenticle5` (tentacle 4) or `Bip01 L ThrowingTenticle5`. There is no offset or turn, and a shadow controller does the holding (speed 1e8). The prop follows the tentacle's tip as she moves and plays.

**The throw.** While she carries a prop and has `COND_CAN_ATTACK_BACK_RIGHT` or `_LEFT` for the tentacle holding it, the first item in her choice (`0x10396dc0`) is `TENTACLE_ATTACK_BACK_*`:
- Mode becomes throwing and she faces the player. She plays `ACT_THROW_RIGHT` (`tenticle_R_Throw`) or `ACT_THROW_LEFT` (`tenticle_L_Throw`) at yaw speed 20, turning to the player as it plays.
- The animation's event 3005 throws the prop in throwing mode (at cycle 0.507 on the right, 0.463 on the left). When the animation ends, the task throws it if the event has not. Both back tentacles' next throw is then due `GetAttackDelay` of the throwing tentacle from now, at yaw speed 180.
- **Throwing it** (`0x103990c0`): the animlink is removed. If she has an enemy, the prop is set moving, without spin:
  - It is aimed from its origin at the lead (`0x102c36d0`): where she knows the player is, plus half a second of their way over the ground, raised by half their height.
  - The aim's yaw is held within 20° of hers. When it is held, the two ground parts become a unit vector while the height part is kept, and then the whole vector is made a unit. So a target well above or below her makes the throw steep (kept, [ORIGINAL_ISSUES.md](../ORIGINAL_ISSUES.md)).
  - Its speed is `ming_xiao_throw_base` 150 plus `ming_xiao_throw_power` 0.004 × the distance squared, at most 1,000. Then `ming_xiao_throw_hds` 0.0005 × the distance squared is added upward.
- Then she holds nothing, passes through the prop for 0.75 s more (`0x102c43b0`), and mode becomes none.

**What a throw does.** A thrown prop deals impact damage only if it has spawnflag 2 (`CPhysicsProp`, `vt+0x124`, `0x10191770`). The pedestals have no spawnflags, so her throws do no damage in the original: the pedestal flies at the player, bumps them and falls.

*OpenBL's* (since 2026-12-24): a throw hurts, as Zygaena's do ([zygaena.md](zygaena.md#openbls)). The pedestal strikes the player once a throw, within 3 s and while it goes at least 150 units a second (her slowest throw is 240): 24 dice of bashing damage, soaked as any, and a knockback by the side it comes from. In the program that is 12 damage to a starting character, where her tentacles and her charge do 22 to 28. Code: `game::ThrownObject`, `MingXiao::thrown`.

Until 2026-12-24 most of her throws met her own hull and fell at her feet: `World::trace` passed by a second entity to ignore only if it was not a character.

**Dropping it** (`0x10398fd0`): the animlink is removed, she holds nothing, she passes through the prop for 0.75 s more, and mode becomes none. She drops a prop when:
- a blow severs a tentacle while she is going for the prop or grabbing it, or severs the tentacle carrying it (`0x10397410`);
- a blow strikes her head, in any mode but none (`0x10395956`);
- she is removed (`UpdateOnRemove`, `0x10391230`, in any mode but none). Her death does not drop it: her body stays, with no ragdoll, and the prop stays held at its tentacle ([her death](#her-death)).

When a task fails (`TaskFail`, `0x10394090`) in pathing or grabbing mode, she only forgets the prop and sets mode none. Her passing through it is never stopped (kept, [ORIGINAL_ISSUES.md](../ORIGINAL_ISSUES.md)).

`SCHED_VMING_XIAO_THROW_THROWABLE_OBJECT` is registered but never chosen.

OpenBL's code:
- `game::MingXiao::pickup_select`, `find_throwable`, `attach`, `hold`, `throw_prop`, `thrown` and `drop`; and `ming_xiao_throw_tentacle`, `ming_xiao_pickup_spot` and `ming_xiao_throw_velocity`. Her throw fields are in `sim::MingXiaoState`, and they are saved.
- `sim::PhysicsProps::link` is the animlink. Each substep it moves the body so that its origin reaches the place, working against gravity and damping its spin, and the body never falls asleep. `ignore_collisions` lets her pass through the prop until a given time.
- `game::NpcWalk::facing` makes an NPC walk while facing one way, its gait blended by `move_yaw`.
- `game::MingXiao::update` holds the prop at the tentacle's bone each frame, using the program's bone positions, and handles events 2040 and 3005. It keeps holding it on her body after her death, and drops it as she is removed.
- Tests: "Ming Xiao's throws: which back tentacle takes a prop…" and "Ming Xiao's throws integration: she takes a pedestal at her side…" in `tests/test_ming_xiao.cpp`.

Where OpenBL differs:
- *OpenBL's:* a prop counts as within the sphere when its origin is. The original's sphere search takes any prop whose bounds reach it.
- *OpenBL's:* a prop with no physics body is passed over. The original would go for it and carry nothing. Every `Pedestal1` has a body.
- *OpenBL's:* when no bone position is available (her model is not drawn), the prop is held where she took it, carried with her.
- *OpenBL's:* the lead uses the Tzimisce's reading of `0x102c36d0` ([tzimisce.md](tzimisce.md)): where she knows the player is, plus half a second of their ground velocity.

Leads not acted on:
- The animlink's shadow controller in full. OpenBL moves the body to the bone within one substep, with no speed limit, which is what a speed of 1e8 amounts to.
- A ragdoll prop's `Bone01` for the animlink. No `Pedestal` is a ragdoll.

## Her death

Her death goes the way a proxy's does ([a proxy's death](#a-proxys-death)), with effects of her own and the end of her brood.

**The killing blow** (`Event_Killed`, `0x10395ba0`, her death not yet begun) sets the life state and calls `Die` (`0x10395c70`). `Die` does the following:
- it sets her schedule to `SCHED_VMING_XIAO_DIE` whatever she was doing (`DIE_PROXY` for a proxy);
- it sets her life state, `m_bPlayedDeathAnim`, and `m_bInvincible`, so nothing hurts her again.

**`SCHED_VMING_XIAO_DIE`:**
1. `DONT_INVESTIGATE`, `NO_DIALOG`, `TASK_SET_DYING`.
2. `TASK_VMING_XIAO_PARTICLE_DEATH` (her `StartTask`, case `0x15e`) plays two effects:
   - `Ming_xiao_death_emitter` over her body (`0x102c4310`, attach type 1; 190 frames);
   - `Ming_xiao_death_emitter2` at `Bip01 Spine6` (`0x102c42a0`; 240 frames, 8 s).
   
   Both ship, unlike the proxy's second effect.
3. `ACT_DIESIMPLE` plays (`mingXiao_death`, 71 frames at 30 fps), at her general rate. Its events shake the screen (`HandleAnimEvent`, `0x10392acc` and `0x10392afc`, `UTIL_ScreenShake` at her origin, started, not in the air):
   - 2100 at cycle 0.886: amplitude 5, frequency 0.6, 0.2 s, within 512 units;
   - 2101 at cycle 0.986: amplitude 15, frequency 1, 1.5 s, within 1,024 units.
4. `TASK_DIE` calls `Event_Killed` a second time, now with her death begun:
   - a proxy's parent is told (`OnProxyKilled`). She has no parent;
   - with `ming_xiao_grub_death` (1), and only for her, not a proxy, her brood begins to die:
     - each severed tentacle whose death has not begun begins it (`0x10397e90`, each one's `0x1039ea60`: its `Die`);
     - each proxy whose death has not begun does the same (`0x10397f00`, each one's `0x10395ce0`: `Die`).
     
     Each one's death then plays out as usual ([its death](#its-death), [a proxy's death](#a-proxys-death)). A grub waits 1 to 4 s, plays its death and bursts;
   - then the base's `Event_Killed` runs. Her `OnDeath` fires `OnMingXiaoDead()` and `logic_key_spawn`, which shows the key ([the map](#the-map)).

**Her body.** Her model has no `.phy`, so no ragdoll is made and her body stays where she died. A prop she holds stays held at her tentacle on the body. Only her `UpdateOnRemove` (`0x10391230`) drops it, when she is removed ([her throws](#her-throws)).

OpenBL's code:
- `sim::ming_xiao_take_killing_blow` (for her too now), `ming_xiao_die` and `ming_xiao_kill_brood`. `sim::kMingGrubDeath` stands in for the console variable.
- `game::MingXiao`'s `Sched::Die` and `second_death`. The shakes go to the program through `World::request_shake`.
- Test: "Ming Xiao's death: her killing blow plays her death…" in `tests/test_ming_xiao.cpp`.

Where OpenBL differs:
- *OpenBL's,* as for a proxy: while she dies she keeps 1 hit point and holds her death's last frame until `TASK_DIE`. Then `World::kill_npc` kills her.
- *OpenBL's:* a death begins this way only once she has changed into the monster. Before that, OpenBL's usual death of an NPC takes her; the original's `Die` would play her human model's `ACT_DIESIMPLE`. Her conversation and change leave no moment for it.
- *OpenBL's:* `ming_xiao_grub_death` is always on: OpenBL's console does not have the variable.
- *OpenBL's:* the last shake may be handled a frame after her death ends, since OpenBL's model events arrive after the frame that passed them.

## Her health bar

She is a boss (`is_bossmonster` 1), so her bar shows as she enters combat, as any boss's does ([UI.md](../UI.md#boss-health-bars)). Her proxies are not bosses: the maker sets no flag.

**What it shows** is her own `HealthToPercent` (vtable `+0x570`, `0x103970d0`), which counts her tentacles as well as her body. The base's (`0x1032fe60`) is H × (M − S) / M, in whole numbers, where:
- M is her `Max_Health` (stat 17 of her template's block);
- S is her `Health` (stat 15, the damage taken);
- H is `m_iMaxHealth` (`+0x208`), the bar's scale of 100.

Hers works it out as follows:
- B = int(`TentacleHPInitial` × 6 × 0.25), the whole of her tentacles' quarters. `TentacleHPInitial` is `Ming_Xiao_Info`'s first field (the info at `+0x2bc`, `0x101e8da0`);
- q is the sum of int(0.25 × hit points) over her connected tentacles (`m_rflHitPoints`, `0x10398000`). It is counted as B less each one's int(−0.25 × hit points), truncated toward zero;
- X = H × (M − S) / M, her body's share;
- Y = H × ((M − S) + q) / (M + B), her body and tentacles together. X and Y are whole numbers;
- r = (M − S) / M;
- the bar is int(X × (1 − r) + Y × r).

So while her body is whole, her lost and hurt tentacles lower the bar. As her body's health runs out, the bar comes to show her body alone and ends at 0 with it.

OpenBL's code: `sim::ming_xiao_health_percent`. `game::BossBars` uses it for her, and the program counts her combat (`game::MingXiao::fighting`) as a boss's. Tests: "Ming Xiao's health bar: her body's share and her tentacles'…", and her bar in "Ming Xiao's death…", in `tests/test_ming_xiao.cpp`.

Where OpenBL differs:
- *OpenBL's:* while she dies her bar shows nothing. OpenBL keeps her a hit point until her death schedule ends; the original's health is gone by then.

## Her slime trail

Each think of hers (`NPCThink`, `0x10394b15`, after her facing; a proxy's too) rolls 0 to 99. Under 10 (a tenth of her thinks, about one a second), slime comes off her tail: `Ming_xiao_slimetrail_emitter` at `Bip01 TailRoot` and `Ming_xiao_slimetrail_emitter2` at each of `Bip01 Tail1` to `Tail6` (`0x102c42a0`, attach type 2: each bone as one point).
- `_emitter` gives off flat `mingxiaoslime` sprites (`_fx1`, 5 a second) and `mingxiaobubble` bubbles (`_fx3`, 70 a second, 60 frames).
- `_emitter2` gives off the same sprites and bursts of three `mingxiaosperm` (`_fx1-1`, 100 frames).
- Neither gives `frames`, and neither loops. engine.dll's particle parser (`0x200c8b65`) gives a definition without `frames` its `fps` in frames, one second, so each gives off for a second.

OpenBL's code: `game::MingXiao::slime`, by her think (`kThink`), dying or not; the program plays the effects at the bones for `kSlimeSeconds`. Test: "Ming Xiao's Blood Boil: …" in `tests/test_ming_xiao.cpp`.

Where OpenBL differs:
- *OpenBL's:* the roll has its own random sequence, so what shows does not move the fight's.
- *OpenBL's:* nothing shows where her model has no such bone (her human model, before her change). What the original's client does then was not looked at.

## Blood Boil

Blood Boil ([disciplines.md](disciplines.md#blood-boil)) picks its hit table by the victim's template (`disciplinetgt_004`), trying the strata tables before `Boss`:
- Ming herself (`MingXiao`: `Supernatural` 1, `DisciplineStrata` 6) gets `Hit_Strata_6`: 5 to 7% of her health (that hit's `Hit_Supernatural_Partial`, 3 s) and no schedule. It hurts her as any blow on her body does.
- A proxy (`MingXiaoProxy`, strata 4) and a severed tentacle (`MingXiaoTentacle`, strata 1) get the human's hit, `SCHED_TROIKA_D_BLOODBOIL_EXPLODE`. Their `TranslateSchedule` makes it their own.

**A proxy's** (`0x10394570`: `SCHED_VMING_XIAO_D_BLOODBOIL_EXPLODE`, `0x16f`): `TASK_MAKE_OBLIVIOUS`, `D_IS_BUSY`, `DONT_INVESTIGATE`, `NO_DIALOG`, `NOT_FEEDABLE`, `SET_DYING`, `PRESERVE_PATH`, `STOP_MOVING`, `SUPERNATURAL_ACT 2`, `TASK_WAIT 3`, `TASK_WAIT_RANDOM 2`. Then `VMING_XIAO_FORCED_DEATH` (task `0x14e`, `0x10395ce0`) calls `Die` unless the death has begun, and her death or a proxy's plays ([her death](#her-death), [a proxy's death](#a-proxys-death)). There is no burst and no blast: her schedule replaces the troika's, whose end casts them.

**A severed tentacle's** (`SCHED_VMING_XIAO_TENTACLE_D_BLOODBOIL_EXPLODE`, `0x16d`): the same, with no wait. `TENTACLE_FORCED_DEATH` (task `0x156`, `0x1039ea60`) calls its `Die` unless begun, and its own death plays out ([its death](#its-death)).

OpenBL's code:
- `game::DisciplineVictims` hands the schedule on, in place of the troika's chain: `sim::ming_xiao_blood_boil`.
- For a tentacle, the act and its death are at once (`sim::ming_xiao_tentacle_die`).
- For her or a proxy, `MingXiaoState::blood_boil` (saved) starts `game::MingXiao`'s `Sched::BloodBoil`, which ends in `sim::ming_xiao_die`.

Test: "Ming Xiao's Blood Boil: a severed tentacle dies its own death at once; on her or a proxy she waits 3 to 5 s, then dies hers…" in `tests/test_ming_xiao.cpp`.

Where OpenBL differs:
- *OpenBL's:* the hits her damage forces while she boils are let go, and the boil plays out. Whether the original's `SetSchedule` from her damage cuts it short was not read.
- *OpenBL's:* a game loaded while she boils starts the wait again.
- `SET_DYING` is listed and not modelled, as in her death.
