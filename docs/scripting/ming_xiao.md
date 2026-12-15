# Ming Xiao (`ch_temple_4`)

In the temple the player finds Ming Xiao. Once she has talked, she changes into a monster with six tentacles and fights. A severed tentacle turns into a grub, and a grub can rise as a smaller copy of her (a proxy). The tentacles grow back. Her death unlocks the way out.

`npc_VMingXiao` is `CNPC_VMingXiao` in vampire.dll, a boss (`CNPC_VBaseBoss`, on the troika NPC). Her proxies are the same class. Her severed tentacles are `npc_VMingXiaoTentacle`. Everything here was read from vampire.dll unless it says otherwise. In OpenBL:
- `sim::Npc` keeps what the simulation needs of her (her change);
- `game::MingXiao` runs the rest (`src/game/ming_xiao.cpp`);
- tests: `tests/test_ming_xiao.cpp`.

This page is being written as the fight is built. Built so far: [her change](#her-change), [her body groups](#her-body-groups), [her state](#her-state) and [her damage](#her-damage). None of it has been playtested yet.

## The map

`ch_temple_4` (level script `temple`):

- **Ming Xiao** (`MingXiao2`): the human model (`models/character/npc/unique/Chinatown/Ming_Xiao/MingXiao.mdl`), template `MingXiao`, `is_bossmonster` 1, squad and team `MingXiao`. Her `OnDeath` runs `OnMingXiaoDead()` and triggers `logic_key_spawn`; her `OnDialogEnd` triggers `logic_switch_mx`.
- **The sequence:** 3 s into the map, `logic_auto` sends her `StartPlayerDialogRemote`. As her conversation ends, `logic_switch_mx` sends her `StartTransformation` 0.5 s later.
- **Two makers:** `ProxyGenerator` (`npc_VMingXiao`, template `MingXiaoProxy`, at most 6, disabled at the start) and `TentacleGenerator` (`npc_VMingXiaoTentacle`, template `MingXiaoTentacle`). She uses them herself.
- **What she throws:** nine `prop_physics` named `Pedestal1`. The jars are not named `Pedestal*`, so they are never thrown.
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

OpenBL does the change: `sim::Npc` takes the input (the relationship, the double, the model, the heal, `Npc::ming_transformed`), the viewer draws the fade (`render::CharacterRenderer::set_shape_change`), and `game::MingXiao` plays the two effects. Test: "Ming Xiao: StartTransformation changes her..." in `tests/test_ming_xiao.cpp`.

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

- Not carried over: `debug_tentacle_mask`, which overrides her body value when 0 or more (OpenBL has no console variables), and her `+0x1574` of −0.5 (*guess*: her field of view), set by the same `Spawn`.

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

**What it does** (`0x10395750`). The blow's number is a weapon's points after soak, or plain damage's amount (a melee weapon's times `MeleeDamageScalar`).
- **A tentacle still on:**
  - it loses that many hit points; at 0 or less it is severed (below);
  - `Ming_xiao_tentacle_damage_emitter` plays where the blow landed, facing as she does;
  - the number floats over her ([UI.md](../UI.md#damage-floaters)) in place of the base's floater;
  - the blow's own damage becomes 0.
- **A severed tentacle's group, her body, or her head while more than two tentacles are on:** her health takes a share, the number's whole points over `NohitDamageDivide` (3), made whole, at least 1.
- **Her head with two tentacles on or fewer:**
  - `SCHED_HIT_IN_HEAD` (`0x16b`);
  - the prop she carries is dropped;
  - the whole blow lands.
- **Then the base.** It applies a weapon's damage again from the sheet (`CVDmg_t::Apply` at `0x10330687`), whatever her code made of it.
  - So **every weapon's blow takes its whole points from her health**, wherever it lands. Only plain damage (a thrown prop, a power) gets the shares above.
  - OpenBL keeps this as the original plays it ([ORIGINAL_ISSUES.md](../ORIGINAL_ISSUES.md)). Applying her number instead is a one-line change.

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
- Not built yet:
  - her dying (`+0x63d8`, set as her death starts), which keeps her floater off;
  - the two schedules and the props dropped (her choice and her throws);
  - the severed tentacle's own life, and her enemy handed to it (next).

## Not built yet

Her fight after the change, in the order it will be built: her choice and attacks (the four front and middle tentacles, the spit, the charge, holding her distance), the severed tentacle's life and the grub, the proxies, the regrowth, the throws, her death, her health bar, and the rest (screen shakes, slime trails, her movement sound, Blood Boil's boss schedules). Until then, after her change OpenBL's generic NPC combat takes her.
