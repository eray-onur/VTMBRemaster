# Map classes not built yet

These are the entity classes the Steam maps place that no OpenBL code handles yet. The list comes from the census of 2026-12-21: each map run a second in `openbl-cli sim`, its "classes without behaviour yet" line, each class then looked for in `src/`. All of them are registered in `vampire.dll` (each name has a factory there), so each does something in the original. What is written here comes from the maps' own keys and I/O, and from the factory and the files the class names. It is a starting point for each class's work, not a reading of its code; anything marked *lead* is unconfirmed.

Built since the census: `trigger_electric_bugaloo`, the dance floors ([triggers.md](triggers.md#dance-floors)); `prop_destructable`, props that break by stages ([props.md](props.md#destructable-props-prop_destructable)); `inspection_node` and `inspection_brush`, the glints on things worth a look ([inspection.md](inspection.md)); `light_dynamic`, the moving lamps ([RENDERING.md](../RENDERING.md#moving-lights)); `logic_visibility_test`, whether someone sees someone, `trigger_checkvolume`, who is inside, `trigger_autosave`, and `game_text`, the info window ([triggers.md](triggers.md)); `env_particle_hud`, effects on the screen ([PARTICLES.md](../PARTICLES.md#screen-effects-env_particle_hud)); `env_spark`, which in vanilla never sparks (below).

Counts are entities in the Steam install's 101 maps. "Inputs sent" are the inputs other entities' outputs send to them, by name.

| Class | Entities | Maps | Its factory (`vampire.dll`, where it names the class) |
|---|---|---|---|
| [`prop_physics_contested`](#prop_physics_contested) | 3 | 2 | `0x1019298a` |
| [`trigger_impact`](#trigger_impact) | 1 | 1 | `0x101cb076` |
| [`game_ui`](#game_ui) | 1 | 1 | `0x10118ab8` |
| [`env_floating_camera`](#env_floating_camera) | 1 | 1 | `0x10103696` |

## `prop_physics_contested`

3 in 2 maps: rusted handrails (`handrailrustedbar.mdl`) in `sm_hub_1` (`breakable_rail`) and `la_abandoned_building_1`. Keys: `required_strength` 2, `health` 0, `physdamagescale`, `override_mass`, `break_sound`, `npc_kickable`. Outputs: `OnBreakConstraint` (2). *Lead:* a physics prop held in place until someone strong enough pulls it free.

## `trigger_impact`

1, in `la_malkavian_4`: `teleport_explosion_impact`. Keys: `Magnitude` 500, `noise` 0.1, `viewkick` 0.05, `angles`. Inputs sent: `Impact` (1). Source's `trigger_impact` pushes the physics objects inside along its angles, and kicks the player's view.

## `game_ui`

1, in `la_hub_1`: `pc_control`, spawnflags 96. Its `PlayerOn` opens a `popup` window and `PressedAttack` closes it. Inputs sent: `Activate` (1). Source's `game_ui` takes the player's controls while it is active.

## `env_floating_camera`

1, in `la_dane_1` (the Elizabeth Dane): `Ship_Float`. Keys: `amplitude` 3, `duration` 2, `frequency` 3. Inputs sent: `StartWaves` (1). *Lead:* the view rocks as on a ship's deck.

## Read and left inert

**`env_spark`** (1, `sm_warehouse_1`'s `forky_spark` on the forklift `forky2`). `CEnvSpark`'s Spawn (`0x10103e00`) starts it sparking only with spawnflag 64 (start on). This one has 256 (silent) alone, and no output sends it `StartSpark`, so it never sparks. OpenBL registers it (`EnvSpark` in `src/sim/env_particle.cpp`), keeps whether it is on, and draws no sparks.
