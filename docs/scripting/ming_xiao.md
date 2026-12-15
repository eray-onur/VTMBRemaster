# Ming Xiao (`ch_temple_4`)

In the temple the player finds Ming Xiao. Once she has talked, she changes into a monster with six tentacles and fights. A severed tentacle turns into a grub, and a grub can rise as a smaller copy of her (a proxy). The tentacles grow back. Her death unlocks the way out.

`npc_VMingXiao` is `CNPC_VMingXiao` in vampire.dll, a boss (`CNPC_VBaseBoss`, on the troika NPC). Her proxies are the same class. Her severed tentacles are `npc_VMingXiaoTentacle`. Everything here was read from vampire.dll unless it says otherwise. In OpenBL:
- `sim::Npc` keeps what the simulation needs of her (her change);
- `game::MingXiao` runs the rest (`src/game/ming_xiao.cpp`);
- tests: `tests/test_ming_xiao.cpp`.

This page is being written as the fight is built. Built so far: [her change](#her-change), [her body groups](#her-body-groups) and [her state](#her-state). None of it has been playtested yet.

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

OpenBL draws body groups as the original does ([RENDERING.md](../RENDERING.md#body-groups)): `sim::Entity::body` carries the value, the frame's snapshot hands it to the renderer, and it is saved. Nothing sets her mask yet: that comes with the severing, below. Test: "Ming Xiao's monster: bit i of the body value hides tentacle i" in `tests/test_ming_xiao.cpp`.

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

## Not built yet

Her fight after the change, in the order it will be built: the damage routing to her tentacles, her choice and attacks (the four front and middle tentacles, the spit, the charge, holding her distance), the severed tentacle and the grub, the proxies, the regrowth, the throws, her death, her health bar, and the rest (screen shakes, slime trails, her movement sound, Blood Boil's boss schedules). Until then, after her change OpenBL's generic NPC combat takes her.
