# Map classes not built yet

These are the entity classes the Steam maps place that no OpenBL code handles yet. The list comes from the census of 2026-12-21: each map run a second in `openbl-cli sim`, its "classes without behaviour yet" line, each class then looked for in `src/`. All of them are registered in `vampire.dll` (each name has a factory there), so each does something in the original. What is written here comes from the maps' own keys and I/O, and from the factory and the files the class names. It is a starting point for each class's work, not a reading of its code; anything marked *lead* is unconfirmed.

Counts are entities in the Steam install's 101 maps. "Inputs sent" are the inputs other entities' outputs send to them, by name.

| Class | Entities | Maps | Its factory (`vampire.dll`, where it names the class) |
|---|---|---|---|
| [`inspection_node`](#inspection_node-and-inspection_brush) | 128 | 56 | `0x100fbf14` |
| [`inspection_brush`](#inspection_node-and-inspection_brush) | 31 | 11 | `0x100fd024` |
| [`light_dynamic`](#light_dynamic) | 34 | 8 | `0x10056416` |
| [`prop_destructable`](#prop_destructable) | 32 | 8 | `0x101938ec` |
| [`trigger_electric_bugaloo`](#trigger_electric_bugaloo) | 3 | 3 | `0x102311ac` |
| [`game_text`](#game_text) | 3 | 2 | `0x1020e196` |
| [`env_particle_hud`](#env_particle_hud) | 3 | 2 | `0x100fc4b4` |
| [`prop_physics_contested`](#prop_physics_contested) | 3 | 2 | `0x1019298a` |
| [`trigger_autosave`](#trigger_autosave) | 2 | 2 | `0x101c9784` |
| [`logic_visibility_test`](#logic_visibility_test) | 2 | 2 | `0x1020f7fc` |
| [`env_spark`](#env_spark) | 1 | 1 | `0x10103d1c` |
| [`trigger_impact`](#trigger_impact) | 1 | 1 | `0x101cb076` |
| [`trigger_checkvolume`](#trigger_checkvolume) | 1 | 1 | `0x101cb785` |
| [`game_ui`](#game_ui) | 1 | 1 | `0x10118ab8` |
| [`env_floating_camera`](#env_floating_camera) | 1 | 1 | `0x10103696` |

## `inspection_node` and `inspection_brush`

The biggest gap by maps.
- **`inspection_node`:** 128 in 56 maps, almost all parented (`parentname`) to an item or prop: `ch_dragon_1`'s `normal_watch`, `ch_fishmarket_1`'s `cash`. Keys: `start_enabled` and `inspection`, a number (5, 8...). Three have `OnPlayerPickup`. Inputs sent: `Kill` (40), `ScriptUnhide` (8), `ScriptHide` (4), `Disable` (1).
- **`inspection_brush`:** 31 in 11 maps, brush volumes on walls and panels (`ch_temple_2`'s `Panel_1_Inspect`, `ch_temple_3`'s `secretdoor1_inspect`; nine in each Giovanni mansion map). Keys: `start_enabled` and `inspection`. Inputs sent: `Kill` (29).
- **Lead:** these are the glints on things worth a look. The game ships `particles/inspection_emitter.txt`, `inspection_insight_emitter.txt`, `inspection_stars.txt`, `inspection_brush_emitter.txt` and `inspection_brush_insight_emitter.txt`. The `inspection` key would be the level of the player's Inspection feat it needs, and "insight" the stronger form. Neither the feat check nor the emitters are read yet.

## `light_dynamic`

34 in 8 maps: spotlights that move with what they are parented to (33 have `parentname`). Examples: the elevator lights of `ch_dragon_1` and the Ventrue tower, `sm_oceanhouse_1`, `hw_warrens_3`, `sm_warehouse_1`. Keys: `_light` (colour and brightness), `brightness`, `distance`, `_inner_cone`, `_cone`, `spotlight_radius`, `pitch`, `style` (19), `target` (2), `spawnflags` (11). No I/O. A renderer feature: a moving light the baked lighting does not hold.

## `prop_destructable`

32 in 8 maps: `ch_fulab_1` (10), `sp_soc_3` (6), `ch_zhaos_1` (5), `hw_ash_sewer_1` (4), and two or one in `hw_cemetery_1`, `hw_netcafe_1`, `la_dane_1` and `hw_metalhead_1`. `CPropDestructable`, a class of its own (vtable `0x10476094`, 0x88c bytes): a prop that goes through damage stages. Keys: `health`, `damage_absorption`, `physics_level`, `break_on_end`, `dmg_model_1` to `dmg_model_3` (the models of the stages; the datadesc holds `m_DmgModels`, `dmg_model_0` and up, at +0x794), `collideable_gibs`, `crossfade_skin_time`, `only_dmg_on_input` (`m_bOnlyDmgOnInput`), `dmg_filter_name`. Outputs: `OnBreakLevel1` to `OnBreakLevel4`, `OnBreakLastLevel`, `OnHealthChanged`. Its datadesc has `RemoveHealth` and `PlayAnimation` inputs.

## `trigger_electric_bugaloo`

3 in 3 maps, all named `player_dance_trigger`: the dance floors of the Asylum (`sm_asylum_1`), the Asp Hole (`hw_asphole_1`) and Confession (`la_confession_1`). Keys: `StartDisabled`, `spawnflags` 1. Outputs: `OnUseBegin` and `OnUseEnd` (two each). *Lead:* using it makes the player dance.

## `game_text`

3 in 2 maps: `sm_pawnshop_1`'s `answering_machine_message` ("placeholder text: sound not recorded yet") and `message_part_2` ("return to bail bondsman"), and one in `sm_warehouse_1`. Keys: Source's `game_text` (`message`, `x`, `y`, `effect`, `color`, `color2`, `fadein`, `fadeout`, `holdtime`, `fxtime`, `channel`). Inputs sent: `DisplayWindow` (1), not Source's `Display`. Developer text: whether the shipped game shows it is to be found out.

## `env_particle_hud`

3 in 2 maps: `sm_oceanhouse_2`'s `Teleport_Effect` and `Teleport_Effect2`, and one in `sm_warehouse_1`. Keys: `particle_definition` (`particles/Ethereal_HUD_boom-emitter.txt`), `attach_type` 14, `hud_draw_third`. Inputs sent: `TurnOn` (10). A particle effect drawn on the screen, as the disciplines' HUD emitters are.

## `prop_physics_contested`

3 in 2 maps: rusted handrails (`handrailrustedbar.mdl`) in `sm_hub_1` (`breakable_rail`) and `la_abandoned_building_1`. Keys: `required_strength` 2, `health` 0, `physdamagescale`, `override_mass`, `break_sound`, `npc_kickable`. Outputs: `OnBreakConstraint` (2). *Lead:* a physics prop held in place until someone strong enough pulls it free.

## `trigger_autosave`

2 in 2 maps: `sm_pawnshop_1` and `sp_tutorial_1` (`trig_autosave`). No keys beyond the model. Saves the game when the player enters.

## `logic_visibility_test`

2 in 2 maps: `ch_glaze_1`'s `logic_see_ricky` (`gangster_bodyguard` to `pt_ricky`) and `sm_medical_1`'s `guard_sees_player` (`clinic_guard` to `!player`). Keys: `source_ent`, `target_ent`, `radius` 768. Inputs sent: `CheckVisibility` (2). Outputs: `OnCanSeeTarget` (4).

## `env_spark`

1, in `sm_warehouse_1`: `forky_spark`, parented to the forklift `forky2`. Keys: Source's `env_spark` (`MaxDelay`, `Magnitude`, `TrailLength`, spawnflags 256). `vampire.dll` plays `environmental/machines/sparks01.wav` to `sparks04.wav` near its factory.

## `trigger_impact`

1, in `la_malkavian_4`: `teleport_explosion_impact`. Keys: `Magnitude` 500, `noise` 0.1, `viewkick` 0.05, `angles`. Inputs sent: `Impact` (1). Source's `trigger_impact` pushes the physics objects inside along its angles, and kicks the player's view.

## `trigger_checkvolume`

1, in `sm_warehouse_1`: `explosion_playervolume`. Inputs sent: `CheckNow` (1). Outputs: `OnEntityInVolume` (3). *Lead:* the explosion's check whether the player is inside.

## `game_ui`

1, in `la_hub_1`: `pc_control`, spawnflags 96. Its `PlayerOn` opens a `popup` window and `PressedAttack` closes it. Inputs sent: `Activate` (1). Source's `game_ui` takes the player's controls while it is active.

## `env_floating_camera`

1, in `la_dane_1` (the Elizabeth Dane): `Ship_Float`. Keys: `amplitude` 3, `duration` 2, `frequency` 3. Inputs sent: `StartWaves` (1). *Lead:* the view rocks as on a ship's deck.
