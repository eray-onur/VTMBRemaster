# Map classes the census found unbuilt

These were the entity classes the Steam maps place that no OpenBL code handled, found by the census of 2026-12-21: each map run a second in `openbl-cli sim`, its "classes without behaviour yet" line, each class then looked for in `src/`. All of them are registered in `vampire.dll`, so each does something in the original; each was read from there before it was built.

Built since the census: `trigger_electric_bugaloo`, the dance floors ([triggers.md](triggers.md#dance-floors)); `prop_destructable`, props that break by stages ([props.md](props.md#destructable-props-prop_destructable)); `inspection_node` and `inspection_brush`, the glints on things worth a look ([inspection.md](inspection.md)); `light_dynamic`, the moving lamps ([RENDERING.md](../RENDERING.md#moving-lights)); `logic_visibility_test`, whether someone sees someone, `trigger_checkvolume`, who is inside, `trigger_autosave`, and `game_text`, the info window ([triggers.md](triggers.md)); `env_particle_hud`, effects on the screen ([PARTICLES.md](../PARTICLES.md#screen-effects-env_particle_hud)); `trigger_impact`, the blast that kicks the view, and `game_ui`, the player's buttons as outputs ([triggers.md](triggers.md)); `env_floating_camera`, the ship's waves ([props.md](props.md#the-ships-waves-env_floating_camera)); `prop_physics_contested`, the rails held until pulled free ([physics.md](physics.md#rails-held-until-pulled-free-prop_physics_contested)); `env_spark`, which in vanilla never sparks (below).

Every class the census found is now built or read.

## Read and left inert

**`env_spark`** (1, `sm_warehouse_1`'s `forky_spark` on the forklift `forky2`). `CEnvSpark`'s Spawn (`0x10103e00`) starts it sparking only with spawnflag 64 (start on). This one has 256 (silent) alone, and no output sends it `StartSpark`, so it never sparks. OpenBL registers it (`EnvSpark` in `src/sim/env_particle.cpp`), keeps whether it is on, and draws no sparks.
