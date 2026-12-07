# Collision models (`.phy`)

Every model with physics has a `.phy` next to its `.mdl` (2,854 in the Steam release). It holds one or more **solids**, each made of convex pieces, followed by a KeyValues text block. Props have one solid; ragdolls have one per bone. Parser: `openbl/formats/phy.hpp`. The layout was worked out from the shipped files; all 2,854 parse.

All integers are little-endian. Offsets marked "rel" are relative to the start of the structure that holds them, and always stay inside their solid.

## Header (16 bytes)

| Offset | Field |
|---|---|
| 0 | `i32` header size, 16 |
| 4 | `i32` 0 |
| 8 | `i32` solid count |
| 12 | `i32` checksum: equals the model's checksum, except in 35 stale files |

## Solids

Each solid is an `i32` byte size followed by that many bytes:

| Offset | Field |
|---|---|
| +0 | `f32[3]` mass centre (physics space) |
| +12 | `f32[3]` rotational inertia |
| +24 | `f32` bounding radius |
| +28 | `i32` packed byte size and maximum deviation |
| +32 | `i32` offset (rel) of the bounding tree |
| +36 | 8 unused bytes |
| +44 | `"IVPS"`, or zero in ragdoll solids |
| +48 | convex pieces, then the bounding tree |

**Bounding tree.** 28-byte nodes: `i32 right child (rel)`, `i32 piece (rel)`, `f32 centre[3]`, `f32 radius`, `u8 box sizes[3]`, `u8`. A node with a right child is internal, and its left child follows it immediately. A node without one is a leaf that points at a convex piece. Walk the tree to find the pieces. Walking the pieces in sequence does not work, because some solids keep their points in a shared pool and the size field in the piece header then does not give the stride.

**Convex piece** (16-byte header): `i32 points offset (rel)`, `i32` client data, `u32` flags (bits 8–31: size ÷ 16 when the points follow the piece), `u16 triangle count`, `u16`. It is followed by 16-byte triangles: `u32` index and flags, then three `u32` edges whose low 16 bits are the edge's start point. Points are `f32[4]`, in metres.

**Coordinates.** Physics space is metres with different axes. Model space (inches) is `(x, z, −y) / 0.0254`. For single-solid props with float vertices, the collision bounds then match the model's vertex bounds to a median of 0.4%. Props with quantized vertices match to a median of 6%: their hulls may be coarser, or the quantized positions slightly off. Ragdoll solids are in their bone's space; this is unverified.

Totals: 6,785 solids, 7,889 convex pieces, 301,216 triangles.

**MOPP solids** (map collision only, tag `MOPP` at +44): pieces of two triangles follow the header back to back, each sized exactly 16 + 16 × triangles, up to a shared point pool. The tree offset points at compiled MOPP code after the pool.

## Text block

After the last solid comes KeyValues text, ending in a zero byte:

```
solid {
"index" "0"
"name" "ac1_r"
"mass" "999.999939"
"surfaceprop" ""
"damping" "0.000000"
"rotdamping" "0.000000"
"inertia" "1.000000"
"volume" "1644600.250000"
}
editparams {
"rootname" ""
"totalmass" "1000.000000"
"concave" "1"
}
```

Ragdolls have one `solid` block per bone (its `name` is the bone name) plus constraint blocks between them. Two files produce KeyValues diagnostics. `PhyFile` reads the four block types into typed members.

| Block | Count | Keys |
|---|---|---|
| `solid` | 6,785 | `index`, `name`, `parent` (ragdolls: parent bone), `origin`, `angles`, `mass`, `massbias` (2,218), `surfaceprop`, `damping`, `rotdamping`, `inertia`, `volume` |
| `ragdollconstraint` | 3,929 | `parent`, `child` (solid indices), then `xmin`, `xmax`, `xfriction` and the same for `y` and `z` |
| `editparams` | 2,854 | `rootname`, `totalmass`, `concave` (922), `jointmerge` (283: two comma-separated bones merged into one solid) |
| `break` | 737 | `model` (a gib), `health`, `fadetime`, `offset` |

### Ragdoll limits

Limits are in degrees, and min ≤ max on every axis of every constraint. The question is which rotation they bound. To test it, each child solid's rotation relative to its parent solid was sampled from the animations of 286 character models and checked against the limits under several conventions (±10° margin):

| Convention | All three axes inside the limits |
|---|---|
| child's own axes, measured from the bind pose (rotation vector) | **69.3%** |
| child's own axes, measured from the bind pose (Euler angles) | 68.8–69.0% |
| parent's axes, measured from the bind pose | 65.2–65.6% |
| relative rotation without subtracting the bind pose | 45.5% |
| the best other mapping of x, y, z with any signs | at most 68.3% |

So limits bound the rotation about the **child bone's own x, y and z axes, measured from the bind pose**. The Euler order can't be told apart. In the Biped skeletons x runs along the bone, so the x limits bound twist. That axis is also where animations leave the limits most often (78% inside, against 87% for y and z), which suggests twist is limited deliberately tightly. Ragdolls don't need animations to stay inside the limits, so a 69% match is a ranking of the conventions, not a failure.

## Static props

OpenBL makes the map's static props solid (`World::load_prop_collision`, called as a map's world is made; test: `tests/test_sim.cpp`). The static prop lump's `solid` decides how: 0 is not solid; 6 (VPhysics) is each convex piece of every solid in the model's `.phy`; 2, or a model without a `.phy`, is the model's box (`hull_min`, `hull_max`): the engine itself makes a VPhysics static prop with no `.phy` a box (`engine.dll` `0x200e8234`, "SOLID_VPHYSICS static prop with no vphysics model!", solid set to 2). Each piece is placed as the map places the prop (Source's angles: yaw about Z, pitch about Y, roll about X) and becomes a convex hull of planes (its triangles' faces turned outwards, with its bounds' axial planes as bevels) that traces of the world with `Solid` in their mask stop at as at a brush: the player, NPCs, thrown bodies and the third-person camera. In the tutorial, all 337 solid static props load (the warehouse's shelving among them, which thrown players flew into before). Prop entities (`prop_physics`, `prop_dynamic`, `prop_button` and the other `prop_*` with a model; not `"solid" "0"`, not `prop_doorknob`) are made solid the same way (`solid` 2: the box; otherwise the `.phy`), except that **one with `solid` 6 whose model has no `.phy` is not solid at all**: the original's traces skip it (`engine.dll`'s ClipRayToCollideable, `0x20069730`: its VPhysics test, `0x20069390`, finds no collision model and hits nothing, and only `SOLID_OBB` falls back to a box) and it has no physics object. 474 prop entities in the shipped maps are such (ceiling lights, door knobs placed as `prop_dynamic`, laser emitters, the tutorial's raid wolves, whose `Wolf_Form.mdl` hull is 670 units across and would wall off the alley); `prop_switch` and `prop_sign` ones are still used by their use radius. They are made solid in their own space (`Collision::add_group`): each trace poses them where they are now (their origin and angles, then any motion, as a door carries what is parented to it) and sweeps the box into that space as moving brush models are swept; hidden and removed ones let traces through. In the tutorial, a drop onto 28 of the 32 shown stops on them; the 14 of `solid` 6 without a `.phy` let it through. Not yet: props moved by physics (`prop_physics` stays where the map puts it), and the edge bevels Source adds between faces (a box can catch slightly on a hull's edges).
