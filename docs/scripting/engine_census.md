# What the engine takes: the census of 2026-12-25

Prelude I's funeral never ended because OpenBL had no `camera_kill`, a console command of the original's that the mod's map runs. This page is the search that followed: everything the original takes from content, set against what the content uses and what OpenBL does with it. Three lists were made and crossed:

- **What the original has.** The console commands and cvars registered in `engine.dll`, `vampire.dll` and `client.dll` (1,704 names); the Python API's methods (`vampire.dll`'s method tables); every entity class's inputs, outputs and keys (the datamaps of `vampire.dll`, walked up each class's chain of base classes).
- **What the content uses.** The Steam game's maps, scripts, dialogues and config files, and those of the Unofficial Patch, Bloodlines Prelude I and II and the Antitribu mod: each map's connections (class, input) and outputs, each `ccmd`, `cvar` and console line of a script or a dialogue, each key binding, each method called on an entity.
- **What OpenBL does.** Each (class, input) pair the maps send was sent to one such entity in a run of its map (`openbl-cli sim MAP --input`), which says whether anything took it; console names were looked up in the program; outputs and methods were searched for in `src/`.

A name the content uses and the original does not take is the content's own mistake, and OpenBL does nothing with it either ([below](#the-original-takes-none-of-these-either)).

## Counts

| | The content uses | OpenBL lacked | Built in this round | Left |
|---|---|---|---|---|
| Entity inputs, by class | 883 pairs | 92 (21 more could not be sent: `!activator` targets and the like) | 32 | 60: 45 the original does not take, 3 it takes to no effect, 12 below |
| Entity outputs | | | 26 names nothing fired | `OnUnknownVisionPlayer`, and those of fights not built |
| Console commands and cvars | 722 names | 259, of them some 40 run by scripts, keys or maps, the rest cvars of config files | 21 | below |
| Python methods | | 3 (`React`, `SetGesture`, `DialogDiscipline`; the content calls the second alone) | 0 | 3 |

## Built in this round

Each was read at its place in the original first; the page named has the addresses.

| What | Used by | Page |
|---|---|---|
| Triggers' `EnableFlagClient`, `DisableFlagClient`, `ToggleFlagClient`, `EnableFlagNPC`, `DisableFlagNPC`, `ToggleFlagNPC` | `sp_soc_2`'s light beams | [triggers.md](triggers.md#map-logic) |
| `trigger_hurt`'s `HurtNow` | `ch_fulab_1`'s lightning, Prelude I's traps | [damage.md](damage.md#trigger_hurt) |
| `func_brush`'s `StartDisabled`, `Enable`, `Disable`, `Toggle` | `sm_warehouse_1`'s braces and windows | [triggers.md](triggers.md#map-logic) |
| `FadeToSkin`, `SetSkinFadeTime` on any model | Eugene and his axe, Gary | [props.md](props.md#not-built) |
| `events_player`'s `EnableOutputs`, `DisableOutputs` | `sm_oceanhouse_2`'s lift | [triggers.md](triggers.md#map-logic) |
| `ChangeMasqueradeLevel`'s outputs (`OnMasqueradeLevel1` to `5`, `OnMasqueradeLevelChanged`) and the fifth violation's ending | every hub's hunters | [reactions.md](reactions.md#the-masquerade) |
| The landmark's `OnSpawnOneCopCar`, `OnSpawnTwoCopCars`, `OnSpawnNoCopCars`, `OnCopsInPursuit`, `OnHeightenedAlert` | every hub's police cars | [reactions.md](reactions.md#cops) |
| `events_world`'s `OnNormalMusicStart`, `OnNormalMusicEnd` | the Unofficial Patch's maps | [reactions.md](reactions.md#cops) |
| NPCs' `OnHearWorld`, `OnHearPlayer`, `OnHearCombat`, `OnLostPlayerLOS`, `OnLostEnemyLOS`, `OnLostPlayer`, `OnLostEnemy`, `OnStateFleeing`, `OnIncapacitatedStart`, `OnIncapacitatedEnd` | the guards' alarms, Doris, the Giovanni mansion | [reactions.md](reactions.md#schedules-from-scripts) |
| NPCs' `SetInvestigateMode`, `SetInvestigateModeCombat` | the parking garage's Tong | [reactions.md](reactions.md#schedules-from-scripts) |
| NPCs' `LookAtEntityEye`, `LookAtEntityCenter`, `LookAtEntityOrigin`, `LookAtEntityDefault` | the end sequences | [ANIMATION.md](../ANIMATION.md#eyes) |
| Locks' and computers' `OnSkillAttemptCycle` on every roll, `OnSkillFail` | the alarms on a bungled lock or hack | [locks.md](locks.md#the-attempt), [computers.md](computers.md) |
| Vendors' `OnBarterClose`, `OnSellWeapon` | the taxi ride's vendors, Larry (`la_hub_1`) | [UI.md](../UI.md#barter) |
| `SetParent` and `ClearParent` on any entity | Prelude II's ropes and valve wheel, Prelude I's bunker | [below](#setparent-and-clearparent) |
| `Color` and `Alpha` on any entity, drawn for sprites | Prelude II's valve light (`bp_sewer_1`) | [below](#color-and-alpha) |
| `prop_dynamic`'s `FadeOutKill` | Prelude II's phone mount (`bp_chase_1`) | [props.md](props.md#animated-props-prop_dynamic) |
| `prop_haunted`'s `Break` | the Unofficial Patch's blood creature (`hw_609_1`) | [physics.md](physics.md#haunted-props) |
| Console: `camera_kill`, `player_immobilize`, `player_mobilize`, `fadeout`, `fadein`, `shake`, `frenzyplayer`, `debug_infinite_ammo`, `draw_hud`, `hidehud`, `sv_gravity`, `pause`, `autosave`, `stopsound`, `play`, `playvol`, `wc_create`; `-condebug`, `-conclearlog` | the mods' scripts, Prelude I's funeral | [UI.md](../UI.md#the-games-commands) |

### `SetParent` and `ClearParent`

Every entity takes them (`CBaseEntity`, `vampire.dll` `0x100ad030`, `0x100ad100`). `SetParent NAME` has it ride the entity named (the procedural names too: `!activator`, `!player`), from where it is at that moment; a name nothing has changes nothing and says "has bad parent" on the console, as the original does. `ClearParent` leaves it where it is, free. OpenBL keeps the parent's name with the entity, so a save finds it again; a parent with no name is lost in a save (OpenBL's). Classes with their own reading of `SetParent` keep it (an ornament's, an `env_particle`'s). Code: `World::send_input`. Test: "Parents: SetParent has an entity ride another" (`tests/test_sim.cpp`).

### `Color` and `Alpha`

Every entity takes them (`CBaseEntity`, `vampire.dll` `0x100ac920`, `0x100ac810`): `Color R G B` sets the three bytes of its render colour, `Alpha N` the fourth, held to 0 to 255. OpenBL keeps them as the entity's `rendercolor` and `renderamt`, which a save holds, and draws a sprite by them from then on (`World::recolored`, `render::EntityState::tint`). Models and beams keep the colour they had: OpenBL draws no model by its render colour. Classes with a `Color` of their own keep it.

## The original takes none of these either

The content sends these, and the class that gets them has no such input in `vampire.dll`, so nothing happens in the original; OpenBL leaves them. The maps' authors seem to have written most of them for other classes or earlier builds.

- `item_container_one_item_filtered`: `Lock`, `Unlock` (`ch_temple_3`'s pedestals). `prop_dynamic`: `Lock`, `Unlock`, `Press`, `SetCausesImpactDamage`. `prop_ragdoll`: `TakeDamage`.
- `func_door`: `SetSpeed`. `func_brush`: `Wake`. `func_areaportal`: `Lock`, `Unlock`. `trigger_once`: `Trigger`. `logic_timer`: `RefireTimer`.
- `camera_cinematic`: `StartShota` (a typing slip in `la_empire_2`), `PlayAsCameraPosition`. `camera_keyframe`: `PlayAsCameraPosition`, `PlayAsCameraTarget`.
- `env_particle`: `JetLength`, `Speed`, `AttachToPlayerViewmodel`. `point_explosion`: `Disable`. `ambient_soundscheme`: `Enable`, `Disable`. `inspection_node`: `Enable`, `Disable`.
- `npc_payphone`: `FadeOutKill` (Prelude II's `bp_chase_1`; a payphone is an NPC class, `CPayphone` over `CAI_BaseNPCTroika`, no breakable prop).
- `events_world`: `ClearDialogCombatTimers`. `npc_maker`: `TweakParam`; `npc_maker_zombie`: `DisableThink` (a maker takes `Spawn`, `Enable`, `Disable` and `Toggle` alone; its children, which have its name, take these).
- `npc_VSheriffMan`: `CampEnter`, `CampExit`, `StairsEnter`, `StartAttacking`, `StartTransformation` (the last is the Hengeyokai's).
- The Antitribu mod's: an NPC's `Holster`, `SetAnimation`, `SetExpression` and `FadeToPattern`, a boss's `GrenadeEnter`, `GrenadeExit` and `SignalVulnerable` (Bach's own class has them, `npc_VVampireBoss` not), an ornament's `TweakParam` and `SetZombieAIType`, a container's `BarterBegin`.
- A landmark's `OnDelaySpawnOneCopCar` and `OnDelaySpawnTwoCopCars`, and a lock's `OnSkillBotch`, which the original never fires ([ORIGINAL_ISSUES.md](../ORIGINAL_ISSUES.md)).
- `trigger_discipline_context`'s `Enable` and `Disable` are taken by the original and change nothing there: the trigger is a cut feature ([triggers.md](triggers.md#discipline-contexts-trigger_discipline_context)).
- `inspection_node`'s `TurnOn` and `TurnOff` are its emitter's (`CEnvParticle`), and the node's own rule turns the emitter on or off again at its next update (`0x100fc1e0`: `0x100fc3d2`, `0x100fc3f1`), so they last a frame. OpenBL's glints follow that rule alone ([inspection.md](inspection.md)).

## Left

Each of these the original takes and OpenBL does not. Most wait for something that is not built.

| What | Used by | What it needs |
|---|---|---|
| `Faint` on an NPC | Doris (`sm_diner_1`), Shu (`chinatown.py`), Prelude I's hunter | `SCHED_TROIKA_KNOCKOUT` (the input sets schedule 250, which is that one, `0x1029f250`, `0x102bc6a2`): oblivious, the knockout animation, `ACT_SLEEP_IDLE` for one to three minutes, up again. The schedule is not built |
| `AllowOpenDoors`, `SetFallToGround` on an NPC | Nadia (`sp_giovanni_4`), `Bach_2` (`sp_soc_4`) | The first adds or removes the capabilities `0xd00` (use, doors; `0x102c3540`), the second sets or clears two flags (`0x102c3470`); neither is read by OpenBL's NPCs |
| `info_node_hint`'s `EnableHint`, `DisableHint`; `info_node_crosswalk`'s `Walk`, `DontWalk` (`CAI_Hint`) | `ch_zhaos_1`'s `shoot_at_me`, the hubs' crossings | Shooting at a hint and waiting at a crossing (`SCHED_TROIKA_RANGE_ATTACK1_SHOOT_AT_HINT`, `SCHED_TROIKA_WAIT_AT_CROSSWALK`), neither built |
| `keyframe_rope`'s `Break` | `la_ventruetower_1b`'s `rope_1` ropes, as their maker's last NPC dies | A rope's ends let go: OpenBL's ropes are fixed at both |
| `phys_thruster`'s `Activate` | `sp_soc_3`'s `cageimpact_1` | The class ([physics.md](physics.md)) |
| `npc_VManBat`'s `ManBatStun` | `la_ventruetower_3` | The Sheriff's fight |
| `OnUnknownVisionPlayer` | `sm_warehouse_1` | A sight of the player an NPC has not made out, which OpenBL's perception does not have |
| `prop_dynamic`'s `SetDebris` (`CBreakableProp`'s) | the Antitribu mod's urn (`sm_gallery_1`) | A collision group for dynamic props; physics props have it |
| `Color` and `Alpha` on models and beams | none in the content read | Models drawn by their render colour |
| `ai_changetarget`'s `Activate` | the Unofficial Patch's `la_bradbury_1` (Evelyn and Mabellene given `!player`) | It gives each entity its `target` names the `target` of its `m_iszNewTarget`, and an NPC forgets the goal it had (`0x101c99c0`). OpenBL's NPCs go to no `target` of their own, so nothing would follow |
| Python: `React`, `SetGesture`, `DialogDiscipline` | 2 uses of `SetGesture` in the game's scripts | Not read yet |
| Console: `npc_freeze`, `picker`, `ai_show_interesting`, `snapshot` as a command | the Antitribu mod finds what the crosshair is on by freezing it and looking for `playbackrate` 0 | A frozen state for NPCs and `playbackrate` in scripts |
| Console keys: `slot1`, `slot4`, `toggleuiside`, `cancelselect`, `+camin`, `+camout`, `+lookup`, `+lookdown`, `cam_idealdist`, `cam_yaw` | the Unofficial Patch's key bindings | The disciplines' and thrown weapons' menus by key, the third person camera's distance and turn |
| `hidehud`'s bits other than 4 | the Antitribu mod's `hidehud 1` | Which parts of the HUD carry which bit (`CHud::IsHidden`, `client.dll` `0x100f10d0`) |
| Some 220 cvars of the mods' config files | `cfg/config.cfg`, `autoexec.cfg` | The original renderer's, network's and sound card's settings; a script that sets one gets "Unknown command" |
