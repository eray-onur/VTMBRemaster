# Props that do things

Switches, buttons, the props maps animate, the ornaments NPCs hold, radios, and two small neighbours: `point_teleport` and `env_shake`. Read from `vampire.dll`: `CPropSwitch` (vtable `0x104862fc`), `CPropButton` (`0x10489724`), `CDynamicProp` (datadesc `0x1058d53c`) and `COrnamentProp` (`0x1058d7a4`). Code: `src/sim/props.cpp`, `src/sim/effects.cpp`; the client side in `render::PropRenderer::set_entity_pose` and the program.

## Switches (`prop_switch`)

142 in 37 maps: levers, valves, fuse boxes, and every manhole and sewer pipe of the hubs.

- **Used:** `OnUse` fires (`OnLockedUse` if it is locked, and nothing else happens). It then turns on if it was off, off if it was on.
- **Turning** (`SetActive`, `0x1020dce0`): its `on` or `off` sound (`usable/switches/<soundgroup>/`) and its `activate` or `deactivate` sequence start at once. When the sequence has played (`CPropSwitchSwitchThink`, `0x1020dd70`) its skin becomes 1 (on) or 0 (off), **`OnActivate` or `OnDeactivate` fires**, and it rests in `idle_on` or `idle_off`.
- So a manhole's `OnActivate` (the teleport to the sewer) comes a second after the use: its `activate` is 11 frames at 10 a second.
- Its `linkedswitch` turns with it when it is used.
- Inputs: `Toggle` uses it. `Activate` and `Deactivate` turn it if it is not that way already, without `OnUse`. `Lock`, `Unlock`.
- Spawnflag 8192 starts it on, 16384 locked.
- `reset_state`: entered again after a level change, 1 puts it off and 2 on (`0x1020e100`). Medium confidence on when the original calls this.

283 `OnActivate` and 36 `OnDeactivate` connections hang on this.

## Buttons (`prop_button`)

86 in 15 maps: elevator and keypad buttons.

- **Locked** is its `locked` key (not a spawnflag). Pressed locked: `OnPressedLocked` and its `off` sound.
- **Pressed:** `OnPressed`, then the state after its `current_state` (back to the first past `max_states`, which is clamped to 7).
- **A state set** (`0x10215ad0`) fires `OnSetState<state + 1>`, shows as that skin, and plays its `on` sound.
- The original never writes the state it counts from. So a two-state button lights (`OnSetState2`, skin 1) at every press, and the map puts it out again with `SetState 1` when the elevator arrives.
- Inputs: `SetState n` (states from 1, clamped to the button's), `Lock`, `Unlock`, `ToggleLock`, `Use`.

## Animated props (`prop_dynamic`)

- **`LoopSequence`** starts within a second of the map (186 props in 33 maps: palm trees, fans, bats, fish). The sequence may be in one of the model's include files, as a character model's are: Prelude I's funeral (`bp_soc_1`) has its mourners as props with `LoopSequence praying_idle`, which is in `models/character/shared/male/misc.mdl`, the 28th of the 37 files of Bach's model. The drawn prop takes the sequence from the file that has it and lays it on the model's own bones by name (`find_sequence`, `sample_played` in `src/render/prop_renderer.cpp`). Until 2026-12-26 it looked in the model's own file alone, so such a prop stood in its own first sequence's first frame: Bach knelt 125 units from his place, in `Bachs_Dramatic_Death`.
- **`SetAnimation name`** (74 connections in 24 maps) plays a sequence by its label from the start. `OnAnimationBegun` fires at once.
  - A sequence that does not loop fires `OnAnimationDone` at the first tenth of a second past its end, and the prop holds its last frame.
  - One that loops never fires it.
  - A name the model lacks does nothing (`hw_luckystar_1`'s werewolf is sent `dance01`; its model has `dance`).
- A loaded original save puts each prop back in the sequence it was saved in, as far through it ([saves](../formats/saves.md#loading-a-save)).
- Bloodlines has no `DefaultAnim`, `SetDefaultAnimation` or `prop_dynamic_override`. `demo_sequence` is an editor key the game does not read.

### Breaking

A `prop_dynamic` is a breakable prop, as `prop_physics` is. Code: `PropDynamic` in `src/sim/props.cpp`. Test: "Physics integration: la_hospital_1's boarded doorways, prop_dynamics with health, break into their gibs" in `tests/test_physics.cpp`.

- **From the original:** `CDynamicProp` is over `CBreakableProp` (its RTTI). Its `Spawn` (`0x101905e0`) runs `CBreakableProp`'s first (`0x1018f340`), and it keeps `CBreakableProp`'s `OnTakeDamage` (`0x1018f400`), `Event_Killed` (`0x1018f580`) and `Break` (`0x1018fb90`). So it takes damage and breaks as [physics.md](physics.md#damage) tells for the physics props, without the push (its physics object does not move).
- **Health:** one with `health` above 0 loses each blow's, shot's or blast's points, whole. `OnHealthChanged` fires with what is left, and 0 for one without health. At 0 or less it breaks 0.001 s later.
- **Breaking:** `OnBreak` fires, the gibs its model's `.phy` lists are made in its place ([physics.md](physics.md#breaking)), its `explosion_params` explosion goes off at its middle, and it is gone.
- **Inputs:** `Break` breaks one whatever its health. `SetHealth`, `AddHealth` and `RemoveHealth` set its health, fire `OnHealthChanged`, and at 0 or less break it. `FadeOutKill` (`0x1018f890`) fades it out as it does a physics prop ([physics.md](physics.md#breaking)): whole for the delay given, then fading over one to two seconds, then gone (Prelude II's phone mount in `bp_chase_1`). `SetDebris N` (`CBreakableProp`'s, `0x1018f920`) sets its collision group: debris (1), which the player and NPCs pass through, for a number that is not 0, and none (0) for 0 or no number at all; a save keeps it (`PropDynamic::input`, `sim::Physics::set_debris_entity`). The only use read, the Antitribu mod's urn in `sm_gallery_1`, sends it without a number as the urn breaks, so nothing follows there.
- **The maps:** 611 of the 2,449 `prop_dynamic`s in 46 maps have health. They include:
  - `sm_warehouse_1`'s 79 crates (`break_crate.mdl`, `break_crate_small.mdl`);
  - the gallery's and the Ventrue tower's lights;
  - the theatre chairs of `hw_chinese_1`;
  - the Malkavian door handles;
  - `la_hospital_1`'s boarded doorways (`shelfsupport.mdl`, health 1, its gibs the two halves and four splinters).

  209 `OnBreak` connections hang on them. 17 connections send them `Break` or the health inputs: `la_hospital_1`'s button breaks its two named `boards`.
- Until 2026-12-15 OpenBL's `prop_dynamic` took no damage and had none of these inputs, so none of them broke.
- **Impact damage:** one with health left is hurt by a striker that causes impact damage, as a `prop_physics` is (`CBreakableProp`'s `VPhysicsCollision`, `0x1018fe80`, and `ReceivesImpactDamage`, `0x1018fe50`). It does not move, so it is weighed by its `.phy`'s mass alone ([physics.md](physics.md#impact-damage)). `sm_warehouse_1`'s shelves (`phys_shelve`, `phys_shelve2`: `func_physbox`es of 350 and 500 kg, spawnflag 8) break the crates (health 7) they fall on. They start asleep, and no map I/O wakes them.
- **`env_physexplosion`** reaches a solid one (its static physics object) and measures to its middle ([physics.md](physics.md#env_physexplosion)). The one case the maps seemed to hold, `sm_oceanhouse_2`'s elevator top, is reached but too far off to lose anything.
- **Not followed:** the original's swing gathers every breakable prop (`CBreakableProp`'s `Spawn` gives each flag `0x20000000`). OpenBL's gathers only those with health left. A health-less one would only fire `OnHealthChanged` with 0, and no map listens to that. OpenBL's swings never gather an ornament (`prop_dynamic_ornament`, 17 of the 28 with health): its box would be at the map's spot, not on its wearer. `Break` and the health inputs still break an ornament.
- **NPCs' blows and shots** strike it as the player's do ([melee.md](melee.md#a-shots-damage)): a stray shot breaks a board.

**Drawing.** Prop meshes are posed on the CPU, so a playing sequence is shown in steps: 60 a second (the poses between its frames sampled, as the original's renderer blends them) and 256 in all, each step's mesh made once and kept. So a fridge's or a gate's swing is smooth at up to 60 frames a second; sequences longer than about 4 seconds get fewer steps a second. (At 15 a second, as before, the fridge doors visibly stepped.)
- **A model of one bone** moves as a whole, so it is not stepped. Its stored mesh is carried by the bone's pose, sampled each frame at the sequence's exact cycle (`PropRenderer::set_entity_pose`). `sp_ninesintro`'s cab (`ninesintro_part1_taxi.mdl`, 61 s) and part 2's grenade (`ninesintro_part1_grenade.mdl`, 51 s) would otherwise get about four steps a second. Until 2026-12-13 the cab jerked down the street.
- **So does a model whose vertices all follow one bone**, whatever other bones it has. Carried by that bone's pose alone, the mesh is exactly where per-vertex skinning would put it. `sp_theatre`'s courtroom props each play a 157 s `scene` (4701 frames at 30 fps):
  - `Cin_Sheriff_Sword.mdl` has 15 bones, its 436 vertices all on bone 10.
  - `Cin_Stake.mdl` has 12, its 67 vertices on bone 11.
  - `Cin_Cigar.mdl` has 2, its 50 vertices on bone 1.

  Stepped, each got 1.6 poses a second, so the sword, the stake and the cigar hopped between the hands meant to hold them. That was fixed 2026-12-14. Which bones a model's vertices follow: `openbl-cli mdl info`.
- **A model whose vertices each follow one bone, of several** (`formats::mdl_rigid_bones`) is skinned in the shader, so it is not stepped either.
  - It is drawn from its stored mesh. Each vertex's tangent `w` carries the bone it follows (the binormal's sign times 1 + the bone).
  - Each frame, `set_entity_pose` poses the bones at the sequence's exact cycle. Their skinning matrices go in the shader data after the instance's block, padded to whole blocks, and `prop.hlsl` moves each vertex by its bone's matrix (`kSkinned`).
  - Its box is fitted to the posed box around each bone's vertices, refitted when a side moves 4 units, and it is relit each time its centre moves 16.
  - Example: `hw_jewelry_1`'s snuff film doors (`models/cinematic/Hollywood/snuff_door/Snuff_door.mdl`, 21 bones). They play `Snuff_Film` (44 s) or `Half_Snuff` (19 s), and stepped they got about 6 and 13 poses a second, so the doors jerked open and shut.
  - Models whose vertices blend several bones are still stepped.
  - Decals on such a prop stay where the stored mesh had them.
- **Where it is drawn.** A pose can carry the mesh far from the prop's origin: the cab's `move` drives it some 2500 units down the street from the spot where its `idle` parks it. So the box it is culled by and the leaves it is seen from follow the pose, and it is lit where it is now, refitted each time it moves 16 units. Until 2026-12-13 the cab was culled at the scene's spot, where it never is, and the cabbie was seen driving nothing.

## Destructable props (`prop_destructable`)

32 in 8 maps: props that break by stages, each a model more damaged than the last. `vampire.dll`'s `CPropDestructable` (factory `0x101938d0`, vtable `0x10476094`, datadesc `0x1058dc3c`) is over `CBreakableProp`, not `CDynamicProp`. Code: `PropDestructable` in `src/sim/props.cpp`.

| Where | What | Health | Models | `break_on_end` | What its outputs do |
|---|---|---|---|---|---|
| `hw_cemetery_1` | the gates, `gate_north` and `gate_south` | 33 | 4 (`neogate` to `neogate_4`) | 1 | `only_dmg_on_input`: only the zombies' bangs hurt them (`RemoveHealth 1` from the `zombie_bang_gate` places, [zombies.md](zombies.md#the-gates)). Each bang plays `bang` and its sound; the last level opens the way |
| `ch_zhaos_1` (5), `hw_metalhead_1` (1) | crates as cover, `cover_1`... | 1 | 4 (`BoxesBreakable_D0` to `D3`) | 0 | At the last level the tall cover (`med_*`) is hidden and the low cover (`low_*`) shown |
| `ch_fulab_1` | the coils `node_1`, `node_2` | 120 | 2 (the same model twice) | 0 | Level 1 kills their beams, counts `nodes_destroyed` down, hides the coil and shows its broken double |
| `ch_fulab_1` | the blades' power panels | 1, 5, 5 | 2 (`E_panel`, `E_panel_damaged`) | 0 | Level 1 stops the blade, its sound, and counts `blades_disabled` down |
| `ch_fulab_1` | helium tanks `tank_1` to `_4` | 2 | 2 | 0 | Level 1 sets off `boom_N` and stops the flame timers |
| `hw_ash_sewer_1` | cinder blocks | 1 | 3 | 0 | none |
| `sp_soc_3` | crates over the shell boxes | 5 | 1 | 1 | Broken (`Break` from another's `OnBreak` too) |
| `ch_fulab_1`, `hw_netcafe_1`, `la_dane_1` | fire extinguishers | 1 | 1 | 0 | none: killed at its only level, it fires `OnBreakLastLevel` and stays |

How it works:

- **Its models** (`m_DmgModels`): its own model (Spawn `0x10193a50` puts it first), then `dmg_model_1` to `dmg_model_7`. The last level is the last of those given without a gap (Activate `0x10193be0`). Spawn runs `CBreakableProp`'s first (`0x1018f340`) and keeps the starting health as the most it has (`m_iMaxHealth`, +0x780).
- **Damage** (OnTakeDamage `0x10193fb0`):
  - With `only_dmg_on_input` it takes none.
  - Damage of `damage_absorption` or less does nothing; above it, that much comes off.
  - Then `CBreakableProp`'s OnTakeDamage (`0x1018f400`): its damage filter, the health lost (killed at 0), then `OnHealthChanged` with what is left. Killed short of the last level, that is the health given back.
- **Killed** (Event_Killed `0x10194080`):
  - Short of the last level: the next level, and its health back.
  - At the last level: `OnBreakLastLevel`. With `break_on_end` it then breaks as a `prop_dynamic` does: no more damage; at its next think `OnBreak`, its gibs, and it is gone. Without it, it lives on (`m_lifeState` 0, `m_takedamage` 2) with its health at 0 or less, so every blow after kills it again and fires `OnBreakLastLevel` again. Every map's last-level outputs are hides and shows, which come to the same.
- **A level** (SetLevel `0x10193cc0`):
  - The gibs of the model it had (`PropBreakableCreateAll`), moving as it moved.
  - `OnBreakLevelN` for the level it leaves: leaving the first fires `OnBreakLevel1`.
  - The next model.
- **Inputs:**
  - `RemoveHealth n` (`0x10193ea0`): what passes `damage_absorption` comes off whatever `only_dmg_on_input` says; `OnHealthChanged`; at 0 or less, killed, the activator its attacker.
  - `SetToDamageLevel n` (`0x10193c30`): level n − 1, held to 0..7.
  - `PlayAnimation name` (`0x10194160`): the model's sequence of that name, if it has one. Spawn marks it a static prop (`FL_STATICPROP`); this clears it.
  - `CBreakableProp`'s `Break`, `SetHealth` and `AddHealth`, as a `prop_dynamic`'s.
- `physics_level` (`m_nPhysicsMoveOnLevel`) is the level from which it would become a physics object that falls (`VPhysicsInitNormal` in place of a static one, `0x10193de9`). Every map gives 9999, so all stay static.

*OpenBL's:*
- Its collision follows its model (`World::reshape_prop_collision`): a gate's broken stages are solid as they are drawn.
- `SetToDamageLevel` goes no further than its last model. The original takes up to 8, and a level with no model leaves it with none. No map sends it.
- Not built: `physics_level` below 9999; `crossfade_skin_time` (14 have 2.0; it is not in the class's datadesc, so it would be a base class's) and spawnflag 8192 (the helium tanks).

Tests: "Props integration: the cemetery's gate breaks by stages under RemoveHealth alone, and at the last breaks for good" and "Props integration: Zhao's crates break by stages under fire, and at the last uncover the low cover" in `tests/test_props.cpp`. Until 2026-12-21 OpenBL had no such class: the gates never broke, the crates and the Fu lab's panels and coils took no damage.

## Ornaments (`prop_dynamic_ornament`)

28 in 11 maps: Romero's shotgun, the prophet's sign, Jack's knife.

- It is merged onto its `InitialOwner` as the map starts. With no such entity it removes itself.
- `SetAttached name` puts it on someone; `Detach` takes it off. Worn by nobody it is not drawn.
- Hidden (`StartHidden`, `ScriptHide`) it is not drawn either; 15 start so.
- Drawn through the character renderer's ornament slot, one per character. It is seen when its wearer is, as a held weapon is. Until 2026-12-13 it was culled by where its wearer had been, so `sp_ninesintro`'s bat stayed out of sight on `sabbat2`: he waits for his cue out of view, and the cinematic carries him into the shot.

## `prop_mover`

A model that moves to one place, or turns one way, and back: `vampire.dll`'s `CPropMover` (code: `PropMover` in `src/sim/movers.cpp`; test: "Movers: a prop_mover moved to its destination and back, turned on one of its angles" in `tests/test_sim.cpp`). 3 in the maps:
- **The beach house's table** (`sm_beachhouse_1`): a gang member's kick turns it over into cover ([melee.md](melee.md#kick-hints)). Its collision is a `func_brush` parented to it, which turns with it.
- **The falling elevator cage** (`sm_oceanhouse_2`), whose `OnLinearMoveDone` sets off the crash.
- **A car stereo** in `sm_oceanhouse_1`, hidden from the start, which nothing moves.

Its keys are `move_dest`, `move_speed`, `rot_axis`, `rot_dist`, `rot_speed`, and `use_pref` (kept by the original, not read by the moves). Spawn (`0x101c1cb0`) takes where the map puts it as home: its origin, and its angles. Its far angles are those angles with `rot_dist` added to one of them, by `rot_axis` (0 pitch, 1 yaw, 2 roll). The table's `rot_axis` 0 and `rot_dist` 90 turn its top to face where it was facing.

The inputs (`0x101c1b40` on, through `0x101c1bc0`):
- **`MoveToDest`** and **`MoveToHome`** move it to `move_dest` or home at `move_speed` units a second (CBaseToggle's `LinearMove`, `0x101c1520`). Arriving, it lands on its goal and fires `OnLinearMoveDone` (`0x101c1790`); one already there fires it at once.
- **`RotateToDest`** and **`RotateToHome`** turn it to its far angles or home at `rot_speed` degrees a second (`AngularMove`). The time is the length of the turn's three angles over the speed. Its end fires an output the map has no name for.

It moves at a constant speed through whatever is in its way (`MOVETYPE_NOCLIP`), and a move and a turn can run at once. Saves keep where it is and what it is doing; an original save's `m_movementType` carries a move under way on to `m_vecFinalDest` or `m_vecFinalAngle`. *Not built:* the "rebound" fields (`m_flMoveReboundDuration` and the rest), which nothing sets.

## `point_teleport`

`Teleport` puts its `target` where the entity stands, facing as it faces. For the player the view turns too, level. The hubs' manholes and pipes are these: 60 or so, fired by their switches' `OnActivate`.

A `!playercontroller` target (4 of them) moves the player's controller NPC, and the player with it; with no controller it moves nobody ([scripted_sequences.md](scripted_sequences.md#the-players-puppet)).

An NPC put over the floor falls to it in the original, by its own physics; OpenBL's NPCs do not fall, so it is put on the floor under it at once (*OpenBL's*; [scripted_sequences.md](scripted_sequences.md)). `sm_warehouse_1`'s `teleport_wolf_land` sets Beckett 9 units over the platform.

## Shakes (`env_shake`)

`StartShake` shakes the view of a player within its `radius` (anywhere with spawnflag 1) by its `amplitude`, `frequency` and `duration`, less the further off. Spawnflag 4 shakes a player in the air too. `StopShake` ends the shakes; `Amplitude` and `Frequency` set those values. The program plays it with `game::ScreenShake`, as Potence's blows. The shake comes from where the entity is now (`GetAbsOrigin`, vt+`0x364`, at `0x10102e3c`), so one a lift carries goes with it, as the office lift's in `la_ventruetower_2`; until 2027-01-01 OpenBL's stayed where the map put it. This is Source's `CEnvShake`; the rest of the Bloodlines handler was not read.

## The ship's waves (`env_floating_camera`)

1 in the maps (`CEnvFloatingCamera`): `la_dane_1`'s `Ship_Float`, which the map's `logic_auto` starts. It rocks the view on the Elizabeth Dane. Keys: `amplitude` 3, `frequency` 3, `duration` 2, angles `0 195 0`. `StartWaves` (`0x10103800`) enables it and sends the player the `ScreenShake` message with Bloodlines' command 5, its keys and its yaw (`0x10103860`). `StopWaves` (`0x10103830`) clears it and sends command 6.

`client.dll`'s `CViewEffects` keeps the waves beside the shake. `SetWaves` (`0x10196d70`) stores them with the time; `CalcShake` (`0x10196540`) and the view's apply (`0x10196b90`) work out the motion. From t seconds after the start (at least 0.01), at the phase t / `duration` radians:
- The view rises by sin(phase) × `amplitude`.
- It rolls by cos(phase) × `frequency` degrees, times a triangle wave of the view's yaw plus the entity's: 1 at 90°, 0 at 0° and 180°, −1 at 270°.

Any key at 0 or less keeps it still. Ship_Float's view rises and falls 3 units, and rolls up to 3°, over a 12.6 s swell. The program adds this to the shake's offset and roll (`game::floating_camera`). Two things are *OpenBL's*:
- **The entity's yaw is kept.** The original's apply writes the roll it worked out over the stored yaw, so from the second frame on the roll follows the view's yaw plus the last roll.
- **The waves go on after a game is loaded.** The world keeps them, and the entity saves that they run. The original's client clears them at a load, and only a level change's `OnMapLoad` starts them again.

Code: `EnvFloatingCamera` in `src/sim/env_particle.cpp`, `World::floating_camera`. Test: "env_floating_camera: …" in `tests/test_map_classes.cpp`.

## Screen fades (`env_fade`)

66 in 29 maps, set off 89 times (code: `EnvFade` in `src/sim/effects.cpp`, `World::screen_fade`; test: "Screen fades: env_fade out, out and back in, in; colours mixed; the activator's alone" in `tests/test_sim.cpp`).

**The input.** `Fade` (`CEnvFade::InputFade`, `0x10100f90`) fades the screen to its `rendercolor` at `renderamt` over `duration` seconds, held for `holdtime`, then fires `OnBeginFade`. The spawnflags:
- 1 fades from the colour (in); otherwise the fade goes to it (out).
- 8 fades out and back in again: the client's flag `0x20`.
- 2 multiplies the picture.
- 4 fades only the activator's screen, when the activator is the player (`UTIL_ScreenFade`); otherwise every player's (`UTIL_ScreenFadeAll`).

**Under a map's own shot**, which hides the HUD, the fades are drawn all the same: the taxi's ride (`sp_taxiride`) ends with `ChangeMap`'s half second to black under one. Until 2027-01-01 they were left out with the HUD.

**The client** keeps a list of fades (`CViewEffects::Fade`, `0x10196fe0`; `FadeCalculate`, `0x10197195`):
- **Out:** up from nothing to its alpha over the duration, held, then gone at once.
- **Out and back in** (the flag `0x20`, Bloodlines' own; HL2 has no such flag): once its hold is over, the fade turns into a fade in over the same duration (`0x10197259`). This is the usual cutscene fade: 31 of the 66 `env_fade`s have spawnflag 8.
- **Several at once:** the picture takes the fades' colours averaged, the most opaque one's alpha, and multiplies if any of them does.
- A level change clears them. Scripts' `ChangeMap` fades to black over its time and stays so until the map changes.

**OpenBL's own way:**
- **A fade in** (spawnflag 1, five in the maps): the server sends no fade-in flag, so the original's client holds the colour at full strength for the hold and the duration, then drops it at once. OpenBL fades it in as meant: held, then down to nothing over the duration.
- A multiplying fade is drawn as the others; no shipped `env_fade` multiplies.
- The fades run on the world's clock, so they wait while the game is paused.

## Gib shooters (`env_shooter`)

21 in 6 maps, shot 26 times: the subway's and the Ventrue tower's debris, skylight glass as the Gargoyle comes through (`hw_chinese_1`) and in the Ventrue tower, the warehouse's flung body parts, the observatory's stairs. Code: `EnvShooter` and `PointGib` in `src/sim/effects.cpp`. Test: "Gib shooters integration: point gibs fall, rest and fade; physics gibs fly; a repeatable shooter stays" in `tests/test_physics.cpp`.

`Shoot` (`CGibShooter`'s `ShootThink`, `0x100f4ba0`) shoots `m_iGibs` of its `shootmodel`, one every `delay` seconds.
- **Direction:** along its facing, scattered by `m_flVariance`: its forward, right and up each moved by a random −1 to 1 of it.
- **Speed and life:** `m_flVelocity`, living `m_flGibLife`, 5% either way.
- **When done:** with spawnflag 1 it can shoot again; without it, it is removed.

What it shoots (`simulation`):
- **0, a point gib** (`CGib`): it flies under gravity, turning 100 to 200 and 100 to 300 degrees a second, bounces off the world, comes to rest, and fades out when its life is over. *OpenBL's:* how it bounces (half the speed into a surface lost, friction on the ground) and its fade of a second, since Bloodlines' `CGib` was not read.
- **1, a physics gib:** debris (`prop_physics`, spawnflag 4) thrown at that velocity and spun −60 to 60 degrees a second about each axis. When its life is over it fades out (`FadeOutKill`). A model with no collision model is shot as a point gib instead.
- **2, a ragdoll:** used by no map.

Not built: the gibs' bounce sounds (`shootsounds`, the material), as with the physics props' impacts.

## func_breakable

135 in 23 maps: windows, crates, glass, the observatory's stairs (`CBreakable`, `vampire.dll` `0x1010d3a0`). Code: `FuncBreakable` in `src/sim/props.cpp`; test: `tests/test_observatory.cpp`.

- **`material`** 0 to 9: glass, wood, metal, flesh, cinder block, ceiling tile, computer, unbreakable glass, rocks, none. Anything else is wood; no key at all is glass (the handler, `0x1010d590`, sets only what it is given, and the entity starts zeroed). Unbreakable glass (7) never breaks.
- **Health:** each blow, shot or blast takes its points off `health` (a blow's are its dice count, as for the props: [physics.md](physics.md#damage)), truncated to whole points. `OnHealthChanged` fires with what is left. At 0 or less it breaks, so `health 1` (97 of them) breaks at the first hit and `health 0` at any. The original has no hit sound, and no minimum damage.
- **`dmg_filter_name`:** a filter that refuses the attacker leaves it untouched.
- **Spawnflag 1:** only `Break` and the health inputs break it.
- **Inputs:** `Break` breaks it whatever its health. `SetHealth`, `AddHealth` and `RemoveHealth` change its health and break it at 0 or less. `SetDamageable` sets a value nothing reads (OpenBL takes it and does nothing).
- **Breaking** (`Die`, `0x1010e750`): `OnBreak` fires, with the breaker as the activator; its `explosion_params` explosion goes off at its middle; it stops being solid at once (until 2027-01-01 OpenBL's did only as it went), and is gone 0.1 s later. It throws its pieces ([below](#its-pieces)).
- **Touched by the player** (`BreakTouch`, `0x1010d990`, set by `Spawn` unless spawnflag 1; only the player, whose `+0xa8` `CBasePlayer`'s constructor sets to itself):
  - spawnflag 2: if the player's speed (`m_vecVelocity`) × 0.01 is at least its health, that much is taken off it as a crush, and a quarter of it hurts the player (a slash). `sm_oceanhouse_2`'s `vent_door` (health 1, metal) breaks when the player runs into it at 100 units a second.
  - spawnflag 4: if the player's feet are no lower than 2 under its top, it breaks `PressureDelay` seconds later (0 when not given), whatever its health, the player its breaker. `sm_warehouse_1`'s `truckyard_crush_boxes` (health 10000) are the tower's trap: stepped on, they break, the tower's `explosion_params` going off, and break the second boxes.
  - either way it is touched no more.
  - A touch is each move of the player's that runs into it, at the velocity it struck with, before the move slides off (`TryPlayerMove`'s touch list, `ProcessImpacts`: `Entity::player_touch`, from `Player::move`), and each move while the player stands on it. *OpenBL's reading:* the standing touch is Source's `CategorizePosition` noting the ground entity as touched, not read in `vampire.dll`.
  - Tests: "sm_warehouse_1's crush boxes break when stood on, throwing their wood" and "sm_oceanhouse_2's vent cover breaks when the player runs into it at 100 units a second" in `tests/test_props.cpp`.

#### Its pieces

Unless its material is none (9), `Die` sends `te->BreakModel` (`0x1010eb8e`): its middle and box (`WorldAlignSize`), a velocity, its gib model, a scatter of 100, no count, 2.5 s, and its material's break type. The client's `CTempEnts::BreakModel` (`client.dll` `0x1003bca0`) makes temporary models of it. Code: `World::BreakModel`, `game::BreakShards` (`src/game/break_shards.cpp`); the program draws them as prop models. With Realistic Glass on (*OpenBL's*, the default), glass ones throw [pieces of their own glass](../RENDERING.md#breaking-glass) instead. Test: "func_breakable: its pieces …" in `tests/test_props.cpp`.
- **The model:** `gibmodel` if given, else its material's (`Precache`, `0x1010d8c0`): glass and unbreakable glass `models/gibs/glass_shard.mdl`, wood `woodgibs`, metal `metalgibs`, flesh `fleshgibs`, cinder block `concgibs`, ceiling tile `ceilinggibs`, computer `models/computergibs.mdl`, rocks `rockgibs`. The flesh, ceiling and computer ones are not in the game, so those throw nothing ([ORIGINAL_ISSUES.md](../ORIGINAL_ISSUES.md)). Each has three pieces in its one body part.
- **The break type:** glass 1, wood 8, metal and computer 2, flesh 4, cinder block and rocks `0x40`, ceiling tile none.
- **How many:** (x·y + y·z + z·x) of its box over 432, at most 100.
- **Each piece:**
  - somewhere in the box;
  - the first 33 are the model's first piece, the next 33 its second, the rest its third;
  - it falls at half gravity (400), hits the world, fades out;
  - it turns (200 times in 256) at −256 to 255 degrees a second about each axis;
  - glass is drawn half transparent (128);
  - it flies at the break's velocity plus 0 to 100 up and −100 to 100 across. Die never sets that velocity (Troika cut `m_Explosion`'s directed throw and kept the variable), so it is what lay on the stack. *OpenBL's:* none;
  - it lives 2.5 s plus 0 to 2, then fades over 2 s.
- **Moving** (`C_LocalTempEntity::Frame`, `0x1003ab80`):
  - a point trace from where it was to where it goes (solid brushes, windows, grates, moveables, characters);
  - struck, it is set where the trace stopped and its velocity is mirrored off what it struck and halved, its yaw turned about and its angles × 0.9;
  - on a floor (normal z over 0.9), falling no faster than three frames of half gravity, it stops for good: no more turning, falling or striking, its pitch and roll 0.
- **Silent:** the client's strike sound (`CTempEnts::PlaySound`, `0x1003cfe0`) has none for any break type, and the break sounds are not in the game.
- **Keys that do nothing in Bloodlines:** `explosion`, `spawnobject`, `explodemagnitude`, `ExplodeDamage`, `ExplodeRadius`, `collideable_gibs`, `fragility` and `surfacetype` (on a `func_breakable`; `func_breakable_surf` reads the last two), and `minhealthdmg`. Troika cut those features.

*Not built:* the break sound (`debris/bust*.wav` by material, files the game does not ship).

## func_breakable_surf

Breakable glass: 49 in 12 maps, all glass (`surfacetype` 0), with `health` 1, 5, 10 or 50. The Ventrue tower has 11, the beach house 9, and `la_museum_1` 7. One of the museum's is the lab's window (`*68`), between the hall and Pisha's fetish (`item_g_pisha_fetish`), which the player breaks to get in. `vampire.dll`'s `CBreakableSurface` (`Spawn` `0x101134f0`, `TraceAttack` `0x10110da0`, `OnTakeDamage` `0x10110b20`, `Die` `0x10111ba0`) and `CWindowPane`; `client.dll`'s `C_BreakableSurface` and the shatter effect.

Code:
- `FuncBreakableSurf` and `WindowPane`, in `src/sim/breakable_surf.cpp`;
- the pieces and the shards, in `src/game/broken_glass.cpp`;
- the drawing: `WorldRenderer::set_broken_glass` and `render::ShardRenderer`.

Tests: `tests/test_glass.cpp`.

**Whole**, it is solid and drawn as its brush, whose one drawn face is the glass.
- **Blows and shots** (`TraceAttack`) take their points off its health, if `dmg_filter_name` lets the attacker through, and fire `OnHealthChanged`.
- **At 0** it breaks: `Die`. Once broken, each further hit that leaves it at 0 or less fires `OnBreak` again.
- **Other damage** reaches it only through `OnTakeDamage`, which takes blasts alone. A blast strikes as if from where it went off to the glass's middle.
- **Fists** carry no damage bits: they crack it, and shatter nothing.

**Breaking** (`Die`):
- `OnBreak` fires.
- The face is laid out in panes of about 12 units, at most 16 across and 16 up. The museum's lab window is 16 by 6.
- It faces the side it was struck from: struck from behind, its corners move a unit along the normal and the normal turns round.
- It stops being solid (`FSOLID_TRIGGER` and `FSOLID_NOT_SOLID`). From then on shots pass through it; the player and NPCs walk into it; only blows and blasts still reach it. Melee swings gather it by its flag `0x20000000`, set by `Spawn`.
- `error` 1 or 2 (Hammer's "not a quad" and "not flat") removes it at spawn instead: "Unable to create a breakable surface".

**Its sound is the map's.**
- The glass plays none of its own: no code of `CBreakableSurface` or `CWindowPane` names a sound (`vampire.dll` `0x1010f500` to `0x10113700`), and `Die` makes no sound call. Its surface, `glass`, has no break sound in `scripts/surfaceproperties.txt` either.
- The museum's seven windows and the net cafe's four office windows have `OnBreak` play an `ambient_generic` of `environmental/city/glass breaks.wav`, heard to 1250 units. The other 38 break with no sound beyond the blow's or the shot's impact ([damage.md](damage.md#impact-effects)).
- Of the museum's glass ambients, only `sound_glass_06` gives NPCs a noise to hear: a combat noise owned by the player. The lab window's `sound_glass_03` and two others name no `sound_event_owner`, and the original refuses their player noise ([AUDIO.md](../AUDIO.md#its-noise-for-npcs)). So the guards do not hear the lab window go.

**Panes shatter:**
- **Struck** by a club, a blade, a bullet or buckshot (`0x4000086`):
  - the pane hit shatters, flung along the blow at 500;
  - so does each pane beside it, when the hit falls within a fifth of a pane of that edge;
  - by chance (1 in 2) the pane above also shatters, at 1000, and then (1 in 2 again) the one above that.
- **By a blast:** every pane shatters, flung at 3000 along the normal. Under a tenth broken, one spray covers the whole surface; otherwise there is one spray per run of panes left in each column.
- **Walked into** (`SurfaceTouch`, `0x101104c0`, each frame the player or an NPC is inside its brush): the panes behind the toucher's box shatter, flung at five times its velocity from its origin. By chance (1 in 2 each) so do the column before them and the column after the next one.
- **Too little holding them** (`BreakThink`, `0x10112650`): after any pane goes, each frame every pane's support is summed from its neighbours. The one under it counts 1.25; a missing edge counts as a pane. The sum is divided by 6.75. A pane held by less than `fragility` × 0.002 either falls out whole or shatters, at even odds, and the rest are looked at again. The museum's lab window keeps more than half of its panes after the player walks through it.
- **A pane that falls out whole** (`DropPane`, `0x10112d50`) is a `window_pane` (`models/gibs/brokenglass_piece.mdl`) with a spray where it was. It falls under gravity, turns −120 to 120 degrees a second about each axis, and shatters at the first thing it touches. Its material, `models/gibs/glass-gib`, has a `}` for its `{`, so it is drawn plain, untextured and opaque ([formats/materials.md](../formats/materials.md#damaged-and-odd-materials)).

**A save** keeps its health, its panes and their support. Panes falling as it is saved fall on after loading.

**Drawn broken** (the client's `C_BreakableSurface`; with Realistic Glass on, the default, OpenBL draws [its own pieces](../RENDERING.md#breaking-glass) instead):
- **The pieces:** the face's `$crackmaterial` (`glass/breaksurf/break_glass_a_cracked`, `ShatteredGlass`) is drawn in pieces. Each run of panes left up a column is one quad of the solid texture. Around each missing pane, a jagged edge comes from the edge textures: the type follows which neighbours are there, the style is one of three.
- **The shader:** `ShatteredGlass` (`stdshader_dx8.dll` `0x1000e020`, `0x1000e270`) draws piece × crack × (0.7 × lightmap + 0.3) + reflection × piece × tint. The piece texture is also the reflection's mask.
- **The shards** (the shatter effect, `client.dll` `0x10037d60`) are 4-unit squares over the area shattered, `effects/fleck_glass1` or `2`:
  - each is 2 to 6 units across and lives 1 to 10 s, fading as it goes;
  - 3 in 4 are flung at force × 40 / distance² from the force's origin, and all get up to 25 either way;
  - they spin at up to 400 degrees a second;
  - they fall at 500 and collide only with the planes found as the spray starts. `CParticleCollision` probes eight quarter-second steps of a fall along the force and both ways across it.
  - On a plane they bounce, losing 60 to 80% of their speed. On ground they rest once moving down at 48 or less, and then lie flat.

**The original's slips, kept** ([ORIGINAL_ISSUES.md](../ORIGINAL_ISSUES.md)):
- **The probes' speed** counts the force's y twice and its x not at all. Glass facing along x, as the museum's does, is probed straight down: its shards know only the sill under it, and those that fly past the sill fall through the floor.
- **Shards in the bottom row** start on the sill's face, where the probe starts inside it and finds no plane: they fall through it, out of sight.
- **A shard a hair above a known plane** (within 0.01) at the end of a move never crosses it, and falls through.
- **Each shard starts half a shard along the world's x and z**, whatever the glass's axes.
- **A blast flings the shards toward it**, not away.
- **Lying flat**, a shard's yaw becomes half its roll, and its pitch settles at 92, not 90.
- **A touch can take the column after the next**, skipping the one next to it.

**OpenBL's own:**
- **The edge style** of each missing pane comes from a hash of the glass and the pane, not a random roll, so it does not change as the pieces are rebuilt.
- **Decals on the glass** are no longer drawn once it is broken.
- **Shards are drawn before the translucent pass**, unsorted (the original sorts them with the translucent entities).
- **The probes' planes:** OpenBL's traces give no plane distance, so it is taken 1/32 beyond where the trace stopped, as the engine stops short.
- **NPCs walking into the glass** fling it at their speed over the last frame.
- **On load** the original throws every broken pane's shards again (`RecalcThink`, `0x1010ff40`). OpenBL does not.

## Radios (`prop_radio`)

Nine stereos in nine maps play Deb of Night's radio show: `sm_pawnshop_1` and `la_skyline_1` (the havens), `sm_bailbonds_1`, `ch_ramen_1`, `hw_luckystar_1`, `hw_redspot_1`, `la_hub_1`, `la_chantry_1` and `sp_taxiride`. `vampire.dll`'s `CPropRadio` (vtable `0x1048e1c4`, datadesc `0x105b41b0`). Code: `PropRadio` in `src/sim/usables.cpp`. Test: "Props integration: the pawnshop's radio plays Deb of Night's show, on and off, and keeps it in a save" in `tests/test_props.cpp`.

- **The show** is the first `Show` of `vdata/system/Radio_Data.txt` whose `dependency` (Python) holds (`Precache`, `0x1022bd60`): `radio/radio_loop_1.mp3` before `G.Story_State` 10, up to `radio_loop_5.mp3` from 70. It is chosen again whenever the map is loaded or entered.
- **It plays from the start** (`Activate`, `0x1022c4a0`), whether the radio is on or off. Off, it is unheard, by fake silence ([news.md](news.md#fake-silence-and-the-sound-override)), so a radio turned on again is further into the show.
- **Its level:** `volume` clamped to 0.01..1, heard to its `radius` clamped to 1..10000 (`Spawn`, `0x1022c220`).
- **Used** (`0x1022c680`), it turns on if off and off if on. `Activate` and `Deactivate` (`0x1022c860`, `0x1022c920`) turn it if it is not that way already. Spawnflag 1 starts it on.
- **Each turn** (`SetState`, `0x1022c750`; `Use`, `0x1022c680`, does nothing else) plays the switch scheme's `on` or `off` of its `soundgroup` (`m_iszVSoundGroup`). No radio names one, not even in the Unofficial Patch's maps. An unknown or empty group falls back to the scheme's own folder, `sound/usable/switches` (`0x101f42a0`), which has no `on` or `off` in the game, so nothing is heard (`sound/usable/switches/radio/` has a pair no map uses). The Unofficial Patch adds `on.wav` and `off.wav` there, but they are 10 ms of silence. OpenBL looks in the same places, so the radio is silent with the patch too. What is heard as it turns is the show itself, starting or stopping.
- **It glows** `highlights/default` (`0x1022c180`), with no icon: its `use_icon` is 0 in every map.
- A save keeps whether it is on.

*OpenBL's:* the show loops. The files are `radio_loop_N.mp3`, but whether the original's show ends after one play was not read.

## Where OpenBL differs

- **A switch whose model cannot be read** (or lacks the sequence) fires `OnActivate` at once.
- **`LoopSequence` start times** are the same for a prop every run (the original rolls 0.1 to 0.99 s).
- **`SetState` on a button with no states** does nothing. The original reads before its output table.
- **Two quirks of the original's props are not kept:** `OnAnimationDone` arriving early on a prop animated before, and `ScriptUnhide` stopping a hidden prop's animation.

## Not built

- `RandomAnimation` (one prop, `hw_609_1`), `OnAnimationLoop` (no map connects it).
- A prop's collision does not follow its animation.
- An ornament's own skin changes (`FadeToSkin`, Eugene's axes). An entity's own `FadeToSkin` is built: the model takes the skin (`CBaseAnimating`, `0x1008d520`), at once in OpenBL where the original's client fades to it over the `SetSkinFadeTime` (`0x1008d5f0`). Characters take it too (since 2027-01-02): `hw_warrens_5`'s Gary stands in his model's transparent skin until he says "Boo!", and stayed unseen after it.
- Seven ornament owners also carry the same weapon as equipment; both are drawn, one over the other.
- `env_shake`'s physics and rope flags.
