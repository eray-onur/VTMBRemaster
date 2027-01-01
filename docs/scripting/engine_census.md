# What the engine takes: the census of 2026-12-25

Prelude I's funeral never ended because OpenBL had no `camera_kill`, a console command of the original's that the mod's map runs. This page is the search that followed: everything the original takes from content, set against what the content uses and what OpenBL does with it. Three lists were made and crossed:

- **What the original has.** The console commands and cvars registered in `engine.dll`, `vampire.dll` and `client.dll` (1,704 names); the Python API's methods (`vampire.dll`'s method tables); every entity class's inputs, outputs and keys (the datamaps of `vampire.dll`, walked up each class's chain of base classes).
- **What the content uses.** The Steam game's maps, scripts, dialogues and config files, and those of the Unofficial Patch, Bloodlines Prelude I and II and the Antitribu mod: each map's connections (class, input) and outputs, each `ccmd`, `cvar` and console line of a script or a dialogue, each key binding, each method called on an entity.
- **What OpenBL does.** Each (class, input) pair the maps send was sent to one such entity in a run of its map (`openbl-cli sim MAP --input`), which says whether anything took it; console names were looked up in the program; outputs and methods were searched for in `src/`.

A name the content uses and the original does not take is the content's own mistake, and OpenBL does nothing with it either ([below](#the-original-takes-none-of-these-either)).

A second round, on 2026-12-25 and 26, built what the first left for gameplay that was missing ([below](#built-in-the-second-round)). A third, on 2026-12-26, went through what was still left ([below](#built-in-the-third-round)) and found a list the census had not crossed: the render keys the maps give their models.

## Counts

| | The content uses | OpenBL lacked | Built in this round | Left |
|---|---|---|---|---|
| Entity inputs, by class | 883 pairs | 92 (21 more could not be sent: `!activator` targets and the like) | 32, then 11 | 46: 43 the original does not take, 3 it takes to no effect |
| Entity outputs | | | 26 names nothing fired, then `OnUnknownVisionPlayer` | those of fights not built |
| Console commands and cvars | 722 names | 259, of them some 40 run by scripts, keys or maps, the rest cvars of config files | 21, then 15 and `hidehud`'s 1 | below |
| Python methods | | 3 (`React`, `SetGesture`, `DialogDiscipline`; the content calls the second alone) | `SetGesture`, then `DialogDiscipline` | none: `React` is taken and does nothing, as in the original |
| Render keys on models | 48 entities of the mods' maps | all | all but effects no content uses | [RENDERING.md](../RENDERING.md#render-keys) |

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

Every entity takes them (`CBaseEntity`, `vampire.dll` `0x100ad030`, `0x100ad100`). `SetParent NAME` has it ride the entity named (the procedural names too: `!activator`, `!player`), from where it is at that moment; a name nothing has changes nothing and says "has bad parent" on the console, as the original does. `ClearParent` leaves it where it is, free. OpenBL keeps the parent's name with the entity, so a save finds it again; a parent with no name is lost in a save (OpenBL's). Classes with their own reading of `SetParent` keep it (an ornament's, an `env_particle`'s). The player carries what is given them for a parent by where they stand and face (`World::player_pose`; since 2027-01-01, before which it stayed where it was). *OpenBL's:* an NPC that rides the player is in nobody's way, the player's and bullets' included. Code: `World::send_input`. Test: "Parents: SetParent has an entity ride another", "Parents: what is given the player for a parent goes and turns with them" (`tests/test_sim.cpp`).

### `Color` and `Alpha`

Every entity takes them (`CBaseEntity`, `vampire.dll` `0x100ac920`, `0x100ac810`): `Color R G B` sets the three bytes of its render colour, `Alpha N` the fourth, held to 0 to 255. OpenBL keeps them as the entity's `rendercolor` and `renderamt`, which a save holds, and draws a sprite by them from then on (`World::recolored`, `render::EntityState::tint`). A model is drawn by them too, with its `rendermode` and `renderfx` ([RENDERING.md](../RENDERING.md#render-keys); since the third round), and a beam takes a new colour (`sim::EnvBeam::view`). Classes with a `Color` of their own keep it.

## Built in the second round

What the first round left for gameplay that was not built, each read at its place in the original first.

| What | Used by | Page |
|---|---|---|
| `Faint` on an NPC: the knockout (`SCHED_TROIKA_KNOCKOUT`) | Doris (`sm_diner_1`), Shu (`chinatown.py`), Prelude I's hunter | [reactions.md](reactions.md#the-knockout) |
| `AllowOpenDoors` on an NPC | Nadia (`sp_giovanni_4`) | [reactions.md](reactions.md#schedules-from-scripts) |
| `info_node_crosswalk`'s `Walk`, `DontWalk`: pedestrians wait at a crossing | the hubs' crossings | [interesting_places.md](interesting_places.md#crossings) |
| `info_node_hint`'s `EnableHint`, `DisableHint`, hidden hints, and shooting at a hint | `sp_observatory_1`'s and the mods' `shoot_at_me` hints | [melee.md](melee.md#shooting-at-a-hint) |
| `keyframe_rope`'s `Break` | `la_ventruetower_1b`'s commandos' ropes | [RENDERING.md](../RENDERING.md#ropes-and-cables) |
| `phys_thruster` | `sp_soc_3`'s hanging cages | [physics.md](physics.md#thrusters) |
| `OnUnknownVisionPlayer`, and the sighting behind it: the player seen from far off is an unknown an NPC looks into or lets be | `sm_warehouse_1`; every hostile NPC's first sight of the player | [reactions.md](reactions.md#an-unknown-seen) |
| `prop_dynamic`'s `SetDebris` | the Antitribu mod's urn (`sm_gallery_1`) | [props.md](props.md#breaking) |
| `ai_changetarget`'s `Activate` | the Unofficial Patch's `la_bradbury_1` | [patrols.md](patrols.md#ai_changetarget) |
| Python's `SetGesture` | the Antitribu mod, 81 calls | [ANIMATION.md](../ANIMATION.md#conversation-stances) |
| Console: `npc_freeze`, `picker`, `ai_show_interesting`, `snapshot`; a model's `playbackrate` in scripts | the Antitribu mod's search for what the crosshair is on | [UI.md](../UI.md#the-games-commands) |
| `npc_VSheriffMan`'s `StartAttacking`, `StartTransformation` and `OnFinishTransformation`; `npc_VManBat`'s `ManBatStun`: the Sheriff's fight, both of his classes | `la_ventruetower_3` | [sheriff.md](sheriff.md) |
| Console keys: `slot1`, `slot4`, `toggleuiside`, `cancelselect`; `hidehud`'s 1 | the Unofficial Patch's keys, the Antitribu mod's weapon changes | [UI.md](../UI.md#the-other-two-menus-and-the-wheels-side) |
| Console: `+camin`, `+camout`, `+lookup`, `+lookdown`, `cam_idealdist`, `cam_targetangle`, `cam_yaw` | the Unofficial Patch's keys, the Antitribu mod's companions | [CAMERA.md](../CAMERA.md#the-cameras-cvars-and-keys) |

Three of the inputs the content sends turned out to change nothing in the original either, and OpenBL takes them to no effect: `SetFallToGround` (`0x102c3470` sets two flags nothing in the game's play reads; `Bach_2`, `sp_soc_4`), `DisableHint` to `ch_zhaos_1`'s `shoot_at_me` (the hints are hidden, and a hidden hint hears neither input), and the urn's `SetDebris` (above).

## Built in the third round

What the second round's Left table still held, each read at its place in the original first, and what turned up on the way.

| What | Used by | Page |
|---|---|---|
| A model's `rendermode`, `renderfx`, `renderamt` and `rendercolor`, and with them `Color` and `Alpha` on models and beams | 51 props and NPCs of the Unofficial Patch's maps (ten never to be seen: the Golden Temple's gong switch, the Warrens' tables, Grout's wife's stand-in; black plates and papers that stand for holes; flickering bulbs; tinted knobs and CD cases), the bell of each Prelude's chateau. The census had crossed inputs, outputs and console names, not keys, so the first two rounds found no user for this | [RENDERING.md](../RENDERING.md#render-keys) |
| The shot at a shoot-at hint from behind cover (`SCHED_TROIKA_TAKE_COVER_HINT_SHOOT_AT_HINT`) | no map of the game or the mods read has both kinds of hint in one fight | [melee.md](melee.md#shooting-at-a-hint) |
| Python's `DialogDiscipline`; `React` taken to no effect | nothing calls them | [characters.md](characters.md) |
| Maps a later compiler or a slip of the hand made unreadable: a detail props lump of another version, words without quotes in the entity lump | the Antitribu mod's `la_library_1`, `la_library_2` and `la_malkavian_3b`, which did not load and now run | [formats/maps.md](../formats/maps.md) |
| `LoopSequence` of a sequence that is in one of the model's include files | Prelude I's funeral: its mourners are props that pray | [props.md](props.md) |
| Another mod's `cfg/config.cfg` read by a script: the settings of the set that plays that mod | Prelude II's import copies Prelude I's key bindings | [README.md](README.md) |

`hidehud` was looked at again: in the original only its 4 does anything, since every part of the HUD is made with no bits of its own to hide by (`CHudElement`'s hidden bits are 0 in each constructor). The 1 that hides the weapon selection is OpenBL's ([UI.md](../UI.md)); there is nothing else to build.

## The original takes none of these either

The content sends these, and the class that gets them has no such input in `vampire.dll`, so nothing happens in the original; OpenBL leaves them. The maps' authors seem to have written most of them for other classes or earlier builds.

- `item_container_one_item_filtered`: `Lock`, `Unlock` (`ch_temple_3`'s pedestals). `prop_dynamic`: `Lock`, `Unlock`, `Press`, `SetCausesImpactDamage`. `prop_ragdoll`: `TakeDamage`.
- `func_door`: `SetSpeed`. `func_brush`: `Wake`. `func_areaportal`: `Lock`, `Unlock`. `trigger_once`: `Trigger`. `logic_timer`: `RefireTimer`.
- `camera_cinematic`: `StartShota` (a typing slip in `la_empire_2`), `PlayAsCameraPosition`. `camera_keyframe`: `PlayAsCameraPosition`, `PlayAsCameraTarget`.
- `env_particle`: `JetLength`, `Speed`, `AttachToPlayerViewmodel`. `point_explosion`: `Disable`. `ambient_soundscheme`: `Enable`, `Disable`. `inspection_node`: `Enable`, `Disable`.
- `npc_payphone`: `FadeOutKill` (Prelude II's `bp_chase_1`; a payphone is an NPC class, `CPayphone` over `CAI_BaseNPCTroika`, no breakable prop).
- `events_world`: `ClearDialogCombatTimers`. `npc_maker`: `TweakParam`; `npc_maker_zombie`: `DisableThink` (a maker takes `Spawn`, `Enable`, `Disable` and `Toggle` alone; its children, which have its name, take these).
- `npc_VSheriffMan`: `CampEnter`, `CampExit`, `StairsEnter` (the 14 triggers of `la_ventruetower_3` that send them do nothing). The first round listed his `StartAttacking` and `StartTransformation` here too, by mistake: `CNPC_VSheriffMan` takes both (`0x103b1470`, `0x103b15e0`), and both are built now ([above](#built-in-the-second-round)).
- The Antitribu mod's: an NPC's `Holster`, `SetAnimation`, `SetExpression` and `FadeToPattern`, a boss's `GrenadeEnter`, `GrenadeExit` and `SignalVulnerable` (Bach's own class has them, `npc_VVampireBoss` not), an ornament's `TweakParam` and `SetZombieAIType`, a container's `BarterBegin`.
- A landmark's `OnDelaySpawnOneCopCar` and `OnDelaySpawnTwoCopCars`, and a lock's `OnSkillBotch`, which the original never fires ([ORIGINAL_ISSUES.md](../ORIGINAL_ISSUES.md)).
- `trigger_discipline_context`'s `Enable` and `Disable` are taken by the original and change nothing there: the trigger is a cut feature ([triggers.md](triggers.md#discipline-contexts-trigger_discipline_context)).
- `inspection_node`'s `TurnOn` and `TurnOff` are its emitter's (`CEnvParticle`), and the node's own rule turns the emitter on or off again at its next update (`0x100fc1e0`: `0x100fc3d2`, `0x100fc3f1`), so they last a frame. OpenBL's glints follow that rule alone ([inspection.md](inspection.md)).

## Left

Each of these the original takes and OpenBL does not.

| What | Used by | What it needs |
|---|---|---|
| `renderfx` 15, 16 and 30 to 35 on models; brush entities' `renderfx` | none in the content read | The effects' rules, which were not read |
| The grenade's throw | `slot4`'s menu lists it; no map of the game gives one | Thrown weapons that are no shots |
| The debug overlays' "selected NPCs" for `npc_freeze`, and what `picker` and `ai_show_interesting` draw | the Antitribu mod's debug function | The original's debug overlays |
| Some 220 cvars of the mods' config files | `cfg/config.cfg`, `autoexec.cfg` | The original renderer's, network's and sound card's settings; a script that sets one gets "Unknown command" |
