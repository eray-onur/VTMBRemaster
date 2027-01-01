# Inspection glints

Things worth a closer look glint: small stars rise from them while the player is close enough and their Inspection is high enough. Inspection is the feat made of Perception plus Investigation (`feats.txt`). Two map classes make glints. Every item lying about makes one too.

- **`inspection_node`:** a point entity that glints over what it is parented to. There are 128 in 56 maps. Examples: `sm_pawnshop_1`'s `watch_inspection` on the watch behind the toilet, and `ch_fishmarket_1`'s on the `cash`.
- **`inspection_brush`:** a brush volume that glints over itself. There are 31 in 11 maps, on walls and panels: `ch_temple_2`'s `Panel_1_Inspect`, `ch_temple_3`'s secret doors, and nine in each Giovanni mansion map. It is not solid (`CFuncParticle`'s Spawn, `0x100fca60`, sets `SOLID_NONE`).
- **Items:** every item of the classes under `CWeaponIGeneric` spawns a node on itself at rating 0 (`0x103f4400`, their Spawn). Those are `item_g_*`, `item_k_*`, `item_m_*` and `item_p_*`, except `item_g_warrens4_passkey`. A weapon or armour lying about from the map's start does not glint. A weapon gets a node when it is dropped (`CBaseCombatWeapon`'s Drop, `0x10252a90`), as does an item the player was given but could not carry (`0x101720c6`).

Their keys are `inspection` (the rating: the Inspection the player needs) and `start_enabled`. In the maps, ratings run from 0 to 10, most of them 1 to 7. They have no inputs of their own: they take env_particle's and every entity's. Scripts `Kill` them (40 nodes and 29 brushes are killed so), and hide and show them with `ScriptHide` and `ScriptUnhide` (`sm_pawnshop_1`'s `murietta_key_sparklies` starts hidden). One map sends `Disable`, which neither class has; the original ignores it too.

## The rule

`CInspectionNode` is an env_particle and `CInspectionBrush` a func_particle. The server switches each one on and off for the player every time it is sent (`ShouldTransmit`; the node's update is `0x100fc1e0`, the brush's `0x100fd270`):

1. A node whose parent has gone, or that never had one, removes itself.
2. One hidden by `ScriptHide` is off.
3. The distance is measured from the middle of the box to the player's eye. For a node the box is its parent's (`WorldSpaceCenter`); for a brush it is the brush's own. From 600 units on a node is off; a brush is off from 800 units.
4. Nearer, the rate its stars come at is scaled by `1 - distance / range`, held within 0.05 and 1 (`SetRateScale`, `0x100fb980`).
5. The player's Inspection must be at least its rating, or it is off.
6. A Malkavian player (clan template `Player_Malkavian`) gets the Insight emitter; anyone else gets the regular one.

`start_enabled` sets `m_bActive` at spawn, but step 6 sets it again on the first update, so the key changes nothing anyone sees.

## The effects

| Who | Emitter | Its stars |
|---|---|---|
| node, item | `Inspection_Emitter` (60 a second) | `Inspection_Stars`: cyan, rising |
| node, item, Malkavian | `Inspection_Insight_Emitter` (50 a second) | `Inspection_Insight_Stars` |
| brush | `Inspection_Brush_Emitter` (2000 a second) | `Inspection_Stars` |
| brush, Malkavian | `Inspection_Brush_Insight_Emitter` (100 a second) | `Inspection_Insight_Stars` |

A node's stars start inside its parent's box: attach type 9, `EntityBox`, which client.dll fills from the parent's render bounds as posed (`0x100b01a0`). A brush's stars start in its volume, and its rate goes by its volume, as a func_particle's do ([PARTICLES.md](../PARTICLES.md#where-effects-come-from)): a secret door's 64 by 16 by 128 units give 125 a second at most, not 2000, and a small brush such as the phone on Prelude I's oil rig (12 by 6 by 20) 20. Until 2026-12-25 OpenBL left the volume out, so such a brush was a solid cloud of stars, and took the distance to scale the stars' size. A glint that goes off stops emitting, and its stars finish their lives.

## In OpenBL

- **`sim::InspectionNode`** ([env_particle.hpp](../../src/sim/include/openbl/sim/env_particle.hpp)) is both classes. It removes itself when its parent is gone.
- **`sim::inspection_glints`** works out the rule each frame for the player. It covers the nodes, the brushes and the items (`sim::item_glints`). `World::drop_item` and `World::lay_item` (a dropped weapon, an item the player could not carry) mark what they make `glints`.
- **The program** (`update_inspection_glints`) runs each glint's emitter, its stars starting in the glint's box, as many as its distance and a brush's volume give.

**Where OpenBL differs** (each one is *OpenBL's*):
- An item glints on its own, with no node entity of its own. Nothing can name that node, and it lives exactly as long as the item, so this changes nothing anyone sees.
- A hidden item does not glint. The original's node checks only its own hiding, so a hidden item's node would give it away.
- The box is the posed box's bounds along the world's axes, not the posed box itself.
- The box is the model's hull, the same one the use search measures to. The original uses the render bounds.
