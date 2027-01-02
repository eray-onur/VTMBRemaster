# Models (`.mdl` v2531 + `.vtx` v107)

A model is split across several files:

| File | Contents |
|---|---|
| `.mdl` | Header, bones, textures, skins, body parts, models, meshes, **and the vertex data** |
| `.dx80.vtx` | Triangle lists per mesh and level of detail (LOD), for DirectX 8+ hardware |
| `.dx7_2bone.vtx` | The same, regrouped for 2-bone skinning hardware |
| `.phy` | Collision and ragdoll data ([physics.md](physics.md)) |

These are Troika's own versions: `.mdl` version **2531** and `.vtx` version **107**. The structure is related to Valve's 2003-era studio model format, but the sizes and fields differ. There is no `.vvd`: vertices live in the `.mdl`.

Implementation: `src/formats/mdl.cpp` and `src/formats/vtx.cpp`. The layouts below were checked against all 4,255 models and 8,509 `.vtx` files of the Steam release. A model of the cop renders correctly in its bind pose.

All integers are little-endian. "rel" means an offset relative to the start of the struct that contains it.

## `.mdl` header (0x1a8 bytes)

| Offset | Type | Field |
|---|---|---|
| 0x00 | `char[4]` | `"IDST"` |
| 0x04 | `i32` | version (2531) |
| 0x08 | `i32` | checksum (equals the `.vtx` checksum) |
| 0x0c | `char[128]` | name |
| 0x8c | `i32` | file length |
| 0x9c | `f32[3]` | eye position: an NPC's eyes above its origin, zero in models without them (`vampire.dll`'s `SetDefaultEyeOffset`, `0x10274ca0`, reads it through `0x10428310`) |
| 0xb4 | `f32[3]`, `f32[3]` | bounds min/max (see note below) |
| 0xe4 | `i32` | flags |
| 0xe8 | `f32, f32` | lip-sync phoneme filter: the shortest and longest window a phoneme is blended over, in seconds (0.065 and 0.1 on most characters; Doris 0.08 and 0.1) |
| 0xf0 | `i32, i32` | bone count, bone offset (always 0x1a8) |
| 0xf8 | `i32, i32` | bone controller count (0 in every file), offset |
| 0x100 | `i32, i32` | hitbox set count, offset (12-byte sets) |
| 0x108 – 0x120 | | animations and sequences (see Animation) |
| 0x124 | `i32, i32` | texture count, offset |
| 0x12c | `i32, i32` | texture-directory count, offset (to an array of absolute string offsets) |
| 0x134 | `i32, i32, i32` | skin reference count, skin family count, skin table offset (`i16[families][refs]`) |
| 0x140 | `i32, i32` | body part count, offset |
| 0x148 | `i32, i32` | attachment count, offset (60 bytes each) |
| 0x150 | `i32, i32` | a count, always 0, and an offset |
| 0x158 | `i32, i32` | flex count, offset (4 bytes each: name, rel) |
| 0x160 | `i32, i32` | flex controller count, offset (20 bytes each) |
| 0x168 | `i32, i32` | flex rule count, offset (12 bytes each, followed by their ops) |
| 0x170 | `i32, i32` | IK chain count, offset (16 bytes each, followed by their links) |
| 0x178 | `i32, i32` | mouth count, offset (20 bytes each) |
| 0x180 | `i32, i32` | pose parameter count, offset (see Animation) |
| 0x188 | `i32` | surface property: absolute offset of a string (`metal`, `wood`, `flesh`; empty on 2,412 models) |
| 0x18c | `i32, i32` | bone chain count, offset (28 bytes each; 85 models) |
| 0x194 | `i32, i32` | include model count, offset (see Animation) |
| 0x1a4 | `i32` | always 1 |

**Bounds**: for static props (one bone), the box at 0xb4 matches the vertex bounds exactly in most models (1,592 of 1,829 scenery props). For animated models it often does not contain the reference-pose vertices, so it probably describes a posed or movement hull. Use the vertices themselves for rendering bounds.

## Structures

**Bone** (160 bytes): `i32 name (rel)`, `i32 parent` (−1 for root; always lower than the bone's own index), `i32 controllers[6]`, `f32 position[3]` at 0x20, `f32 quaternion[4]` (x, y, z, w) at 0x2c, two `f32[3]` scales at 0x3c and 0x48, one `f32` at 0x54, `f32 pose_to_bone[3][4]` (inverse bind pose) at 0x58, 24 more bytes not yet decoded.

**Texture** (20 bytes): `i32 name (rel)`, then 16 bytes not yet decoded. A mesh's material is a skin reference. The skin table maps it to a texture, and the material is found at `materials/<texture dir>/<texture name>.vmt` for the first directory where the file exists.

**Body part** (16 bytes): `i32 name (rel)`, `i32 model count`, `i32 base`, `i32 model offset (rel)`.

**Model** (224 bytes):

| Offset | Type | Field |
|---|---|---|
| 0x00 | `char[128]` | name (source `.smd`) |
| 0x88 | `i32, i32` | mesh count, mesh offset (rel) |
| 0x90 | `i32, i32` | vertex count, vertex offset (rel) |
| 0x98 | `i32` | tangent offset (rel; `f32[4]` per vertex: the texture u direction, then the handedness ±1, binormal = cross(normal, tangent) × w; in a model compiled as a static prop, one bone named `static_prop`, it is a quarter turn about z off: x, y there are y, −x of the true one) |
| 0x9c | `i32` | **vertex format**: 0, 1 or 2 (see below) |
| 0xa0 | `f32[3]` | quantization origin |
| 0xac | `f32[3]` | quantization scale |

**Mesh** (60 bytes): `i32 material` (skin reference), `i32 model offset (rel, negative)`, `i32 vertex count`, `i32 vertex offset` (into the model's vertices; meshes are consecutive), `i32 flex count`, `i32 flex offset (rel)`, `i32 material type` (1 on 496 meshes), `i32 material parameter`, 16 zero bytes, then three cloth offsets (relative to the mesh) at +48, +52 and +56, set on 74 meshes. See "Cloth" below.

### Cloth

Hair, skirts, coats, fur and a few props (curtains, a lantern, `temple/panel_cloth`) are simulated as particle cloth: 53 models in the release. The parser is `MdlModel::cloth`; `tests/test_mdl.cpp` checks every reference.

**Model fields** (in the 224-byte model, after the quantization scale):

| Offset | Field |
|---|---|
| 0xc0 | eyeball count (0 or 2). Every model with eyes packs its flex vertices and every one without stores them as floats, so the reader also takes the flex vertex format from it (see "Mesh flex") |
| 0xc4 | offset of the eyeballs, 140 bytes each (below) |
| 0xc8 | number of cloth pieces (1, or 2 on `tremere_female_armor_3`) |
| 0xcc | offset of the cloth table |
| 0xd0, 0xd4 | collision capsule count, offset |
| 0xd8, 0xdc | collision sphere count, offset (25 in all) |

All offsets are relative to the model.

**Eyeball** (140 bytes; HL2's `mstudioeyeball_t` up to its lid flexes):

| Offset | Field |
|---|---|
| 0x00 | name offset (0: unnamed) |
| 0x04 | bone |
| 0x08 | origin in the bone's space (3 floats) |
| 0x14 | z offset: the iris turned this much to the side of where it looks (a tangent; 0 on the heads checked) |
| 0x18 | radius (0.5 on the heads checked) |
| 0x1c, 0x28 | up and forward in the bone's space (3 floats each, unit, at right angles). Forward points into the head: the eye rests looking along −forward |
| 0x34, 0x38, 0x3c, 0x40 | texture, iris material, iris scale (the iris texture spans 1 / scale units: 2 on Doris), glint material |
| 0x44 | upper lid: lowerer, neutral and raiser flexes (3 × `i32`, flex indices) |
| 0x50 | lower lid: the same |
| 0x5c | upper lid: the height each of those stands for (3 floats; the killer's −0.244, 0.167, 0.385) |
| 0x68 | lower lid: the same (−0.264, −0.193, −0.09) |
| 0x74, 0x78 | the upper and lower lid flexes (`upper_right`, `lower_right`) |
| 0x7c | unused |

A lid flex has no rule. Its weight is the lid's height, as Source's `R_StudioEyelidFACS` sets it:
- The lid's angle on the eye is a = Σ wᵢ · asin(heightᵢ / radius) over its three posed flexes.
- That angle becomes a direction in the head, d = forward · cos a + up · sin a.
- The height is radius × d · up′, where up′ is the up of the eye as it looks (`R_StudioEyeballPosition`).

Looking ahead, up′ is the eyeball's up and the height is radius × sin a. Looking up by φ, it is radius × sin(a + φ), so the lids rise with the eye. At rest the neutral flex weighs 1, the lid sits at its neutral height and neither of its mesh flexes (−11 −10 −0.244 0.167 lowering, 0.167 0.385 10 11 raising) applies. Left at 0, the lids would close 40%.

**Cloth table:** model-relative `i32` pointers to cloth bodies, ending where the first body starts. A slot holds one piece at one LOD, and 0 marks an LOD without cloth. There are 1, 2, 6 or 7 slots, and slot *p* is piece *p* at LOD 0.

**Cloth body:** a 92-byte header followed by its arrays. Offsets in the header are relative to the body.

| Header field | Contents |
|---|---|
| `f32` | gravity scale (0.3 to 8): the piece falls at 384 × this units/s² |
| `i32 ×4` | particle count, attached count, free count (attached + free = count), array offset (always 92) |
| `i32 ×4` | constraint count, first group size, second group size, offset |
| `i32 ×3` | byte array: first group size, second group size, offset |
| `i32 ×2` | triangle count, offset |
| `i32 ×3` | edge count, first group size, offset |
| `i32 ×2` | edge-triangle count, offset |
| `i32 ×2` | vertex-data count, offset |
| `i32 ×2` | zero, then 0 or an offset on 15 bodies: data for moving the piece between LODs (not decoded) |

The arrays:

- **Particles:** `u16` model vertex indices. The first *attached* particles follow the skeleton; the rest are simulated. Several welded vertices share one particle, so a cloth vertex lies within 0.1 units of its particle.
- **Constraints (16 bytes):** `u16 a`, `u16 b` (particles), `f32 weight_a`, `f32 weight_b`, `f32 rest length squared`.
  - `weight_a` is 0 exactly when *a* is attached. No constraint joins two attached particles.
  - `weight_b` is usually `weight_a − 2`.
  - In the first group, the rest length matches the squared distance between the particles in the bind pose. In the second group it is that squared distance times a constant per piece (0.001, 0.05, 0.2, 0.4, 0.5, 0.7, 0.8 or 1; checked on all 113 pieces). StudioRender holds the second group only as minimum distances ([ANIMATION.md](../ANIMATION.md#cloth)).
- **Bytes:** values 1 to 4: the constraints in file order cut into batches of that many for StudioRender's four-wide SSE solver, the first group's batches and then the second's (each group's sum is its constraint count).
- **Triangles (6 bytes):** three particles. For the collisions; they cover about half the surface.
- **Edges (4 bytes):** two particles.
- **Edge triangles (10 bytes):** two edge indices, then three particles. There are about twice as many as triangles: the whole surface, for the normals ([ANIMATION.md](../ANIMATION.md#cloth)). The edges they name are all in the first group (on the seven models checked).
- **Vertex data (12 bytes):** three floats, one record per cloth mesh vertex. The first float is always 0, and the other two are small. StudioRender reads them only when asked with a flag its draw path never passes, so they go unused.

**Per-mesh arrays** (one entry per mesh vertex):

| Array | Contents |
|---|---|
| `u8` | the vertex's cloth piece, or 255 for an ordinary skinned vertex |
| `u16` | the particle the vertex follows (low 15 bits; bit 15: the vertex faces against its particle's normal, the back of a double-sided piece) |
| `u16` | the particle count plus the vertex's index into the vertex data |

**Collision capsule (36 bytes):** `i32 bone`, `i32 bone` (always the same bone), `f32 radius`, `f32 start[3]`, `f32 end[3]`, in model space. There are 196 in all. For example, on `undead_female` one runs up the spine with a radius of 3.9.

**Collision sphere (20 bytes):** `i32 bone`, `f32 radius`, `f32 centre[3]`, in model space: a pair at the hips on Jeanette, Yukie and Andrei (his thighs), one round the head on the Prince, Misti and the stripper, one on each Chinese lantern.

The layout is fully sized and cross-checked, and what StudioRender does with each field is read from its code ([ANIMATION.md](../ANIMATION.md#cloth)); only the LOD data is left undecoded.

**Hitbox set** (12 bytes): `i32 name (rel)` (`default` on every model but Ming Xiao's, whose seven sets are `Body`, `FrontLeft`, `FrontRight`, `MidLeft`, `MidRight`, `BackLeft` and `BackRight`), `i32 count`, `i32 offset (rel)`. **Hitbox** (32 bytes): `i32 bone`, `i32 group`, `f32 min[3]`, `f32 max[3]` in the bone's space. Groups follow the body: 0 generic, 1 head, 2 chest, 3 stomach, 4/5 left/right arm, 6/7 left/right leg (8 and 9 appear 11 times each). 12,705 hitboxes, all with valid bones and boxes.

**Attachment** (60 bytes): `i32 name (rel)` (`mouth`, `eyes`, `muzzleflash`, `camera_position`, `placementOrigin`, numbers), `i32 flags`, `i32 bone`, `f32 local[3][4]` relative to the bone. 1,137 attachments.

**Flex controller** (20 bytes): `i32 type (rel)` (`eyelid`, `mouth`, `morph`, …), `i32 name (rel)` (`right_lid_raiser`, …), `i32` −1, `f32 min`, `f32 max`. Every key named by the expression sets (see [expressions.md](expressions.md)) is a controller name in some model.

**Flex rule** (12 bytes): `i32 flex`, `i32 op count`, `i32 op offset (rel)`. A rule computes the weight of one flex from the controllers with a small stack program of 8-byte ops, `{i32 op, i32/f32 value}`: 1 pushes a constant, 2 pushes a controller, 3 pushes another flex's weight, 4/5/6 add, subtract and multiply, and 7 is a further two-operand operator (division is assumed, unverified). The value field of operator ops holds leftover bytes. All 9,865 rules leave exactly one value on the stack. Example: `upper_right_raiser = right_lid_raiser × (1 − 0.8 × c4) × (1 − c6)`.

**Mesh flex** (32 bytes): `i32 flex`, `f32 targets[4]`, `i32 vertex count`, `i32 vertex offset (rel)`, `i32 pair`. 15,184 mesh flexes, moving 2,793,996 vertices in all. The targets are a ramp over the flex weight: the morph fades in from `targets[0]` to `targets[1]`, holds until `targets[2]` and fades out by `targets[3]`. Most are `0, 1, 10, 11`. A flex can have several mesh flexes with different ramps. Eyelids, for example, have one mesh flex that closes the lid below the neutral weight and another that raises it above.

**Flex vertex.** The model field at +0xC0 selects one of two record forms:

| +0xC0 | Size | Layout | Used by |
|---|---|---|---|
| 2 | 8 bytes | `u16 index`, `u16 delta direction`, `u16 normal-delta direction`, `u8 delta length`, `u8 normal-delta length` | every flexed model but one |
| 0 | 20 bytes | `i32 index`, `f32 delta[3]`, `u16 normal-delta direction`, `u8 normal-delta length`, `u8` 0 | `mingxiao_transformation.mdl` (deltas up to 121 units, too large for a byte length) |

The index is relative to the mesh. A direction is a code into the 64-step packed normal table used by `Quantized16` vertices (code = 12 × table index; every code in the release is valid). Each length scales its unit direction: the position delta in units of **1/32 inch** (up to about 8 inches), the normal delta in units of **1/128** (up to about 2, the most a unit normal can change). Add the normal delta, then renormalise.

The units were measured, not assumed:

- **Position (1/32):** on 162 heads, scaling the lid-closing delta to make the upper eyelid meet the lower lid gives a median of 1/31.7.
- **Normal (1/128):** keeping morphed normals at unit length, which requires dot(n, d) = −|d|/2, gives 1/119 to 1/134.

`openbl-cli mdl export <model> <out.obj> --flex AU27Z=1` writes a morphed model. Jaw drop, eye closing and smiling all look right on the blood doll.

**Mouth** (20 bytes): `i32 bone`, `f32 forward[3]` (0, −1, 0), `i32 flex`.

**IK chain** (16 bytes): `i32 name (rel)`, `i32 link type` (0), `i32 link count`, `i32 link offset (rel)`. **IK link** (28 bytes): `i32 bone`, two `f32[3]` (zero in every file). 201 models have them: `rhand`, `lhand`, `rfoot` and `lfoot` (twice over in 5 of them), with three links (upper arm, forearm, hand).

**Bone chain** (28 bytes): `i32 bone`, `i32 end bone`, `f32` (60, 30 or 9; `client.dll` never reads it), `f32 gravity`, `f32 damping`, `f32 spring`, `f32 max angle` (degrees). The game's code calls them physics chains. Each is a run of dangling bones that `client.dll` simulates after posing the skeleton ([ANIMATION.md](../ANIMATION.md#bone-chains)). The run starts at its bone and goes on through each bone whose parent is the last one taken. An end bone would instead take the path up from it, but it is −1 in all 474 chains of the 85 models that have them: hair (the male Gangrel's twelve dreads), ears, breasts, coat tails, wings, tentacles, Andrei's spikes, the werewolf's mane. The manbat has the most, 25.

## Vertex formats

| Format | Models | Size | Layout |
|---|---|---|---|
| 0, float | 2,934 | 44 | `u8 weight[3]`, `u8 ?`, `u16 bone[4]`, `f32 position[3]`, `f32 normal[3]`, `f32 uv[2]` |
| 1, 16-bit | 1,081 | 12 | `u16 position[3]`, `u16 packed normal`, `u16 uv[2]` |
| 2, 8-bit | 354 | 8 | `u8 position[3]`, `u8 normal index`, `u16 uv[2]` |

- **Format 1 positions**: `origin + value × scale`, so `origin` is the minimum corner and `scale` is extent ÷ 65535. UV is value ÷ 65535.
- **Format 2 positions**: `origin + scale × value ÷ 255`: `origin` is the box's least corner and `scale` its size. Every one of the 354 models then fills its header's hull (351 fit no other way; `tests/test_mdl.cpp` checks every quantized vertex of the release against its hull). OpenBL first read `origin` as a middle and `scale` as half sizes, which drew these models twice as big from that corner: the 3D skybox's roofs hung over the streets they should crown (`sm_hub_1`'s parking garage), gibs and the hanging corpses' limbs were double size. UV is value ÷ 65535; this is unverified.
- **Bone weights**: a vertex follows up to four bones, but only three weights are stored. The fourth bone (bytes 10–11) weighs what the three leave of 255.
  - `StudioRender.dll` reads the three bytes through its i/255 table (`0x2c06c530`) and the fourth weight as `table[255 − sum]` (`0x2c013d02`). A mesh's strips then take the weights their bone combination names and divide them by their sum (`0x2c013dbf`). With all four taken, as OpenBL does without strips, that sum is 1.
  - In the release, 939 vertices on 41 models have a fourth bone. Their three weights sum to 191–242, and each carries a bone at +10. No vertex whose weights sum to 255 has a bone there, and no sum passes 255. One Ming Xiao vertex sums short with bone 0 at +10.
  - The users include VV (59 vertices: her choker, straps and corset top, blended across `Neck`, `Spine1`, `Spine2`, `Head` and the clavicles), the male citizens, Knox, Heather, Yukie, the Lotus Blossom girls, a stripper, the dogs, Ming Xiao, and female player outfits.
  - Until 2026-12-14 OpenBL skinned only three bones. Each such vertex lost its fourth share, so the skinning pulled it toward the model's origin at the feet: VV's straps hung to her hips and her choker ran down her chest.
  - Unused bone slots are 0, and bone indices fit the bone count. Byte 3 is not understood. It is not a bone count, and StudioRender looks it up in a table at `0x2c06c930` when it checks the weights.
- Quantized formats only occur in models whose vertices all use bone 0.

### Packed normals

Both quantized formats store the normal as an index into a table of unit vectors. The two tables come from one generator with a different number of latitude steps *R*:

- Rings run from −z (index 0) to +z (the last index), at polar angles θⱼ = j·π/R for j = 0…R.
- The poles hold one point. Ring *j* holds n = 4·⌈round(2R·sin θⱼ) / 4⌉ points (round to the nearest integer, then up to a multiple of 4).
- Point *i* of a ring is at azimuth 2π·i/n, starting at +x and running counter-clockwise: (sin θ cos φ, sin θ sin φ, −cos θ).

| Format | Code | *R* | Table size |
|---|---|---|---|
| 1, 16-bit | `u16` = 12 × index | 64 | 5,314 |
| 2, 8-bit | byte 3 = index | 12 | 202 |

**How it was recovered.** For every quantized vertex in the release (592,715 in format 1, 73,729 in format 2), `openbl-cli mdl normal-samples` writes the code and the area-weighted normal of the vertex's LOD 0 triangles. Float-format models show that this geometric normal points exactly opposite to the stored one (mean dot product −0.92), so it is negated. Averaging per code gave a measured table with every entry observed. Reading where the azimuth wraps gave the ring count (*R* = 64); the ring sizes came from a constrained fit, and the rule above reproduces all of them. In 6 rings, 2R·sin θ lies just above a multiple of 4 (60.34, 76.25, 124.16), which is what shows the rounding happens before the round-up.

**Accuracy.** Against each vertex's geometric normal, the formula table's median error is 1.26°, better than the measured averages themselves (1.76°). The 8-bit table fits the data to a median of 1.29°. `mdl_normal_table()` builds both tables, and `MdlVertex::normal` is now filled for every vertex in the release. A vertex without one (a code out of the table's range, which only a mod's model could hold) gets a normal from its triangles (`render::detail::smooth_normals`). The models are wound clockwise seen from the front: over the release's 4,254 models the stored normal lies against (b − a) × (c − a) at 98.5% of the 4.5 million vertices, a mean dot product of −0.92 (`openbl-cli mdl normal-samples`), so the fallback takes (c − a) × (b − a). Until 2026-12-27 it took the other and its normals pointed inward.

## Animation

Verified on every model in the Steam release: 11,039 animations and 10,739 sequences. All 1,368,576 sampled bone rotations are unit quaternions, and all 13,305 animation channels checked in the male stance and conversation files decode to exactly their frame count and byte length. The cop renders correctly in both an "arms crossed" stance and a "hands behind back" stance.

### Header fields

| Offset | Fields |
|---|---|
| 0x108 | animation count, offset (72-byte animation descriptions) |
| 0x110 | sequence count, offset (764-byte sequences) |
| 0x11c, 0x120 | sequence group count, offset (one `default` group in practice) |
| 0x180, 0x184 | **pose parameter** count, offset (20-byte entries) |
| 0x194, 0x198 | **include model** count, offset (116-byte entries; name at +0, relative) |

Characters keep almost no animation of their own. The cop, for example, has only `ragdoll`, and includes `models/character/shared/male/npc_allsequences.mdl`. That file in turn includes `stances.mdl`, `conversations.mdl` and `allsequences.mdl`, which hold the shared animations. Animation bones are matched to model bones by name; across the male skeleton the 53 shared bones have identical names, parents and bind poses.

**A bigger skeleton in the shared moves.** Some characters are a male skeleton scaled up. The Sheriff's is 1.385 times as big: `Bip01` at 53.98 against 38.97, `Spine1` 7.15 against 5.17, the head 5.39 against 3.90. The raid plays the shared `d_thaum_idle` on him.

- A shared animation's positions are offsets from the shared file's bind positions (`CalcBonePosition`, `client.dll` `0x10088ba0`: the bone's +0x20, plus value × scale). OpenBL lays each such offset on the model's own bind position of that bone (`anim::on_own_bone`). Rotations are absolute and taken as they are.
- Laid on the shared file's bind instead, the Sheriff took the male's size: 82 units tall with his feet 17 units under the ground. His over-the-shoulder shot in the raid then showed only the top of his hood. Footage of the original shows him at his full height there.
- *OpenBL's reading:* the original's pose routine (`0x10089b20`) takes its bones from the header passed to it, and how the engine hands it an included sequence (the include search is `engine.dll` `0x2000ca60`) was not followed to the end. The rule above is the one that matches the footage.
- An ordinary male's bind is the shared file's, so nothing changes for it. A delta gesture's positions are added as they are.
- A choreographed scene's own model (its `BaseAnim`, `MaleAnim` or `FemaleAnim`) is not an include: it is posed from its own header, so its positions are taken as they stand ([choreographed_scenes.md](../scripting/choreographed_scenes.md#the-cinematics-animation-models)).

Test: `tests/test_animation.cpp`.

### Structures

**Animation description** (72 bytes): `i32 name (rel)` (e.g. `@Stance_Anger_Idle_1`), `f32 fps`, `i32 flags`, `i32 frame count`, `i32 movement count`, `i32 movement offset (rel)`, `f32 bounds[6]`, `i32 data offset (rel)` at +48. The last 20 bytes are zero apart from two animations.

**Movement piece** (44 bytes; root motion): `i32 end frame`, `i32 flags`, `f32 start speed`, `f32 end speed`, `f32 yaw`, `f32 direction[3]`, `f32 displacement[3]`. A piece runs from the previous piece's end frame (or 0) to its own. End frames always increase, and the last piece ends on the last frame (all 22,873 pieces in 1,362 animations). Within a piece the body moves along `direction` at a speed going evenly from the start speed to the end speed, both in units a piece: a fraction *f* of the way through its frames it has gone *v0 f + (v1 - v0) f² / 2* (`Studio_AnimPosition`, `vampire.dll` `0x100c57e0`), which at the piece's end is (*v0* + *v1*) / 2, its length: the displacement is the sum of those up to it. `claws_attack_far`'s first piece (two frames, 88.8 units) starts at 53.7 and ends at 124: 806 units a second rising to 1,859. `anim::sequence_root_motion`; OpenBL moved evenly through each piece until 2026-12-07. `openbl-cli mdl movement <model> <sequence>` lists a sequence's pieces. The flags name the axes that move, and match the displacement without exception: `0x40` x, `0x80` y, `0x100` z, `0x800` yaw. `0x1000` is set on most pieces; its meaning is unknown.

**Pose parameter** (20 bytes): `i32 name (rel)`, `i32 flags`, `f32 start`, `f32 end`, `f32 wrap` (360 for parameters that loop, else 0). The shipped models use `move_yaw` and `hit_yaw` (−180…180, looping) and `aim_yaw`/`aim_pitch` (−45…45).

**Sequence** (764 bytes):

| Offset | Field |
|---|---|
| +0 | `i32` label (rel) |
| +4 | `i32` activity name (rel) |
| +8 | `i32` flags (bit 0 = looping) |
| +12 | `i32` activity, −1 in every file (resolved by name at load time) |
| +16 | `i32` activity weight |
| +20, +24 | event count, offset (rel) |
| +28 | `f32` bounds[6] |
| +52 | `i32` blend count (= grid[0] × grid[1]) |
| +56 | `i16` animation index[16][16]: the blend grid; entry [i][j] at +56 + 2·(16i + j) |
| +572, +576 | `i32` grid size per axis (1, 2, 3, 5 or 9 × 1 or 3) |
| +580, +584 | `i32` pose parameter per axis, −1 if none |
| +588, +592 | `f32` parameter value at the first grid column/row |
| +596, +600 | `f32` parameter value at the last |
| +612, +616 | `f32` fade-in and fade-out time (0.2 s for most) |
| +620 | `f32` a third time, equal to the fades except on two sledgehammer attacks (0.3 against 0.5); meaning unknown |
| +624…+656, +668 | always 0 |
| +660, +664 | count and offset (rel) of **layer sequences**: `i32` sequence indices overlaid on this one, e.g. `katana_aggressive_walk` → `katana_bobble_layer` (461 sequences, all references valid) |
| +672 | `f32` a second bounding box |
| +696, +728, +736 | always −1 |
| +700, +704 | count, offset (rel) of the **melee sweep boxes** (24 bytes: mins, maxs), what the swing passes through in the attacker's space as the attack starts (x forward, y left) |
| +708, +712 | count, offset (rel) of **melee hits** (188 bytes) |
| +716, +720 | `f32` the **distances an attack is made from**, least and most: the attacker's origin to the victim's middle over the ground (`ChooseMeleeAttackSequence`, `0x10347180`; [scripting/melee.md](../scripting/melee.md#the-attack-an-npc-makes)). They span the sweep boxes' extent ahead. FLT_MIN/FLT_MAX on sequences without melee data |
| +724 | `i32` **attack-direction mask**: the movement buttons (Source's `IN_` bits) an attack answers: 8 forward (`_W` attacks), 16 back (the `attack_jump` sequences), 512 and 1024 strafing left and right, 0 none held (and air attacks); −1 on combo steps and other sequences ([scripting/melee.md](../scripting/melee.md)) |
| +732 | `i32` sequence-relative name of the **dodge activity** (`ACT_DODGE_DUCK`), −1 if none |
| +740 | `i32` sequence-relative name of the **blocked reaction** (`ACT_BLOCKED_REACTION_LEFT`), −1 if none |
| +744 | `i32` sequence-relative label of the **next attack in the combo** (`baseballbat_attack_W1` → `W2` → `heavy_a`), −1 if none |
| +748 | `i32` sequence-relative label of a **follow-up sequence** (`knockback_flying_*` → `knockback_flying_wall_hit`), −1 if none |
| +752…+760 | `f32` **combo window** in cycles: 0, 1, 1 by default, and e.g. 0.5, 0.9, 0.91 on combo attacks. The first value is probably when the next input is accepted; the other two are unconfirmed |

Two combo links in the release point at sequences that don't exist: `Fists_attack_W2` names `Fists_attack_W3`, and the katana's dodge attack names `tireiron_attack_med`. Labels are matched ignoring case.

Blend grids step evenly from the start to the end value. Andrei's `run` blends `run_180`, `run_225` … `run_135`, `run_180` across `move_yaw` −180…180.

**Event** (76 bytes): `f32 cycle` (0–1 through the sequence; all 1,726 events are in range), `i32 event id`, `i32 type` (always 0), `char options[64]`. The ids are game codes (`openbl-cli mdl events` lists every one in the shipped models, with its options and where). What they do, read from `vampire.dll` (`CBaseAnimating::HandleAnimEvent` `0x10091da0`, `CBaseCombatCharacter::HandleAnimEvent` `0x1032e330`, the player's `0x10178a10`, the interesting-places task `0x1029b290`) and `client.dll` (`C_BaseAnimating::FireEvent` `0x10099c00`, its particle events `0x100935a0`):

| Id | Uses | Options | What |
|---|---|---|---|
| 2050–2053 | 567 | — | NPC footsteps: 2050 and 2051 normal, 2052 and 2053 heavy ([AUDIO.md](../AUDIO.md#footsteps); `game::NpcActions`) |
| 4006, 4007 | 376 | — | a feed's beats, on the attacker's side: 4007 the teeth in (`FeedBegin`, its own vtable `0x57c`), 4006 the victim let go (`FeedInterrupt`, `0x584`); people, the seduction and rats ([scripting/feeding.md](../scripting/feeding.md#the-bite); `game::FeedAnimation`) |
| 4050, 4051 | 80 | `Stealth_Kill` | a stealth kill's cinematic camera begins and ends ([scripting/stealth_kills.md](../scripting/stealth_kills.md)) |
| 4100, 4102 | 61 | `models/items/Cigarette/Cigarette` | an ornament in the hand: a `prop_dynamic_ornament` of `<options>.mdl` (4102: `<options>_male.mdl` or `_female.mdl` by the character's sex) bone-merged onto it (cards, a walkie-talkie, a spray can, a bottle, a can, a cellphone, a cigarette, a wine glass); 4101 (4 uses) takes it away. `CharacterRenderer::set_ornament` |
| 4150, 4151, 4154 | 14 | `cel_ring`, `Whistling`, `Cough` | a sound from the character: `sound/Interesting_places/<male|female>/<options>.wav` if there is one, else `Interesting_places/<options>.wav` (4152, 2 uses: a dynamic light with it, not built) |
| 5111–5120 | 111 | `Bip01 Neck;stealth_knife_emitter`, `CigSmoke_CIGINHALE_Emitter` | a particle emitter (`particles/<options>.txt`) on the character (`client.dll`): 5118's options are `<bone>;<emitter>`; 5115 at the `eyes` attachment, 5116 at `mouth`, 5119 `crotch`, 5120 the `slampoint` of the weapon in the hands, nothing without one ([scripting/melee.md](../scripting/melee.md#the-pound)), 5111–5114 at attachments 1–4, 5112 and 5117 at the origin. The stealth kills' blood, the cigarette's glow and smoke, bleeding eyes, vomit, Animalism's beasts, the sledgehammer's pound |
| 5005 | 1 | `Animalism/.../Anm_Lvl4_Activate.wav` | a sound by path |
| 2070, 2071 | 36 | `Bip01 L MainTenticleRoot` | a physics chain (cloth) off and on by its root bone (Ming Xiao's tentacles regrowing: [scripting/ming_xiao.md](../scripting/ming_xiao.md#the-regrowth)) |
| 4005 | — | a number | sets the model's body group (`CBaseAnimating`, `0x6f0`) |
| 4020 | 2 | `Thaumaturgy_Purge` | a targeted power's callback: the victim's hit table's `OnCallback` (`CVTgt_DisciplineFXMgr_t`; [disciplines.md](../scripting/disciplines.md#callbacks)) |
| 1003 | 26 | `1`..`3` | fires the numbered animation output of the entity's script, hint or place (`0x10274e30`; [scripted_sequences.md](../scripting/scripted_sequences.md#onscriptevent)); 1005 (1 use) `MX_CHARGE_ROAR` a sound |
| 1–9 | 35 | — | monsters' own (the Sheriff's bat, the Gargoyle and the first Tzimisce creation among them) |
| 3030–3044 | 105 | — | the weapon in its hands fires (`CBaseCombatCharacter::HandleAnimEvent` passes 3000–3999 to the weapon, `0x1032e2dd`; the guns' `Operator_HandleAnimEvent`, `0x10238160`, fires on these): `submachinegun_attack`'s 3031 at cycle 0. OpenBL fires these only for an NPC that is not fighting (the tutorial raid's scripted gunmen: `NpcCombat::stray_shot`, its gun's `attack_npc` sound and an impact straight ahead); a fighter's shots are `NpcCombat::shoot`'s |
| 2022, 2060, 2100, 2101, 2006, 2021, 2040, other 3001–3200 | 95 | `-22`, `Exhale 1.0 0.25 0.75` | knockback and breathing details, monsters' attack frames (OpenBL's melee uses the hit windows instead) |
| 5001, 5003, 5011, 5013, 5021, 5023 (and 5031, 5033) | 146 | `4`, `0` | a gun's muzzle flash (`client.dll` `0x1009c970`, the weapon's model; `0x10099c00`, the view model's): at the weapon model's first attachment (5001, 5003), its second (5011, 5013), third (5021, 5023) or fourth (5031, 5033), by number (the table at `0x1009ccd0`), with smoke for those ending in 1. The first is the muzzle on every gun held in hand, named `0`, `muzzleflash` or `muzzle`. (Until 2026-12-31 this table had the ids at each other's attachments: 5003 flashed at the second, on the machine pistols the shell port by the hand, and smoked.) The emitters are the item's `muzzleflash_particle` and `muzzlesmoke_particle` (the view model's `viewmuzzleflash_particle`, `viewmuzzlesmoke_particle`; 7 items name them: `W_ThirtyEight_Emitter`, `W_SuperShotgun_Emitter`...), else `MuzzleFlash_Emitter`. The options (`4`) are not read. `CharacterRenderer::attachment_frame`; the program's `muzzle_flash` |
| 6001–6004, 6011–6014 | 57 | `0`, `2 3`, `4` | a weapon's shells and clips thrown out ([below](#shells-and-clips)); 6003, 6004, 6011, 6012 and 6014 are handled but never used |
| 5101, 5102 | 4 | `3` | the model's body group of that number set to its second (5101) or first (5102) model: `CL_EVENT_HIDE_BODYGROUP` and `CL_EVENT_SHOW_BODYGROUP` (`client.dll` `0x10093891`, `0x100938bb`; the names in `vampire.dll`, `0x1008caf0`). Only the Anaconda's two reloads have them, for its speedloader, and its view model has one body part, no fourth: `SetBodygroup` (`0x100965d0`) refuses the number, so they do nothing. Nothing to build |
| 5105 | 3 | `ACT_VM_IDLE2` | the view model goes on to that activity by itself (`0x100938e7`): the pineapple grenade's `pullback` to the hold, the thaumaturgy hands' `charge` and `cast`. OpenBL shows neither model yet; not built |

### Shells and clips

The client throws them out on the events 6001 to 6004 and 6011 to 6014 (`C_BaseViewModel::FireEvent`, `0x100ab530`, for the first-person weapon; `C_BaseCombatWeapon::OnFireEvent`, `0x1009c970`, for a weapon in someone's hands, by its own attachments, when its owner is not the player or the view is third person). Characters' models have no case for them, so the 12 on the shared `move_and_ranged.mdl` (the Anaconda's and the Glock's reloads, the shotguns') do nothing.

- **The event:** 6001 to 6004, options `"<type> <count>"` (1 and 1 if not given), at the attachment numbered id − 6000 (1 the model's first); 6011 to 6014, one of type `options`, at attachment id − 6010. No such attachment: the entity's origin and angles, with the console's "weapon does not have attachment for shell/clip ejection!".
- **The models** (`CTempEnts::EjectBrass`, `0x1003ca30`; nothing with `cl_ejectbrass` or `cl_v_combat_effects` 0), by type, from `models/weapons/ejection/`: 0 `shell`, 1 `shell_rifle`, 2 `shell_shotgun`, 3 `clip_uzi`, 4 `clip_mac10`, 5 `clip_supershotgun`; any other type nothing.
- **The throw:** along the attachment's forward at 150 to 200 units a second plus the entity's own speed; a shell scattered by up to 64 either way across and 0 to 64 up, a clip not. A shell starts turned as the gun is, a clip as the attachment; turning −256 to 255 degrees a second about each axis.
- **The flight** (`C_LocalTempEntity::Frame`, `0x1003ab80`, once a frame): a point trace from where it was to where it goes, against the map's own brushes alone (`CEngineClient::TraceBox`, `engine.dll` `0x2001ad50`: head node 0, mask `0x200400b`). Doors, props, characters, bullets and other shells are not in it. Off what it strikes it is mirrored, at half the speed, its yaw turned about and its angles a tenth less; on a floor (normal over 0.9 upward), falling no faster than three frames of gravity, it comes to rest: a shell level, a clip on its side (pitch −90).
- **The end:** after 5 to 6 s it fades over 2 s (`0x1003aa00`). One out of the view's PVS is gone at once (`0x1003d260`).
- **The sounds** as it strikes (`0x1003cfe0`): `weapons/ejection/drop_shell_1` to `3` at 0.8, `drop_shotgun_shell_` at 0.5, `drop_clip_` at 0.8, times its falling speed over 350 (1 at most); every time at 200 units a second or more, else one time in four; none as it comes to rest; 75 dB.
- **How many:** shells are the client's temporary entities (`CTempEnts`), 500 made once and handed out from a free list (`0x1003cd80`, `0x1003cdd0`). While all are taken nothing more is thrown ("Overflow %d temporary ents!").

| Model | Event | Throws |
|---|---|---|
| Desert Eagle, Glock, Remington, Steyr AUG | 6001 on firing | a shell (the rifles a rifle shell) |
| Ithaca M37 | 6001 at 0.73 of the pump | a shotgun shell |
| Uzi, Mac-10 | 6002 at 0.33 of firing; 6013 on reloading | a shell; a clip |
| Super shotgun | 6002 on firing; 6013 on reloading | shotgun shells; its clip |

**Whose guns throw them.** The models held in hand have none of these events, only the view models. For the player in third person the view model, not drawn, passes them on to the weapon (`0x100ab77a` to `OnFireEvent`, its only caller), which throws from the held model's attachment of the same number (*read from code; that the unseen view model still plays its events there was not seen running*). Other characters' guns throw none in the original.

**OpenBL's shells** (`game::Shells`, `src/game/shells.cpp`; the program's `throw_shells` and `update_shells`) move, rest, sound and fade by the rules above, for the player in both views and for other characters. They are no entities of the simulation, but a pool:

- **256 at most**, in memory taken once. When all are out, the oldest makes way. Until 2026-12-31 each was a full entity with a model of its own, and both stayed until the map changed: every shot made the rest of the map a little slower.
- **Their models are used again.** Each has a slot among those of its type, and the slot's model is moved to the next shell that gets it.
- **At rest they cost nothing** but their drawing: no traces, no change handed to the renderer. One lying on a door or a prop looks four times a second whether it is still there, and falls if not.
- **Steps of 1/60 s**, drawn in between, so a higher frame rate traces no more; at most 6 at once after a hitch.
- **No shadows** are cast by them or worked out for them (`PropRenderer::add_entity_model`'s `small`), and others' are not thrown over 1200 units from the player.
- **Few sounds:** at most 4 begin in a frame, and none quieter than 0.03.

*OpenBL's:*

- **Everyone's guns throw them.** Other characters' shots and reloads throw what the gun's view model would, as long after (`game::sequence_ejections`).
- **Every event of the view model throws** in first person. The original's guard (`0x100ab53d`) lets the code run only on the first pass after a sequence starts, with the carried-over cycle at 0.9 or more, so almost nothing is thrown (*read from code; to compare with the game*).
- **From the breech.** 6001 names the first attachment, on every gun the muzzle, so the original's Glock, Desert Eagle, rifles and Ithaca throw their shells ahead from the barrel's mouth. Where the model has a second attachment, at the breech, OpenBL throws from there, to the right and up, as the Uzi's, the Mac-10's and the super shotgun's ports do. (The Ithaca's view model has none: from the muzzle still.)
- **Props and doors stop them** too. Characters, bullets and other shells do not.
- **Out of sight they stay** until they fade.
- `cl_ejectbrass` (1) and Combat Effects switch them off, as in the original.

**Shells and bullets never meet**, in the original or in OpenBL: the original's trace above has no entities in it. The crash of mods' dragon's breath (16 or 18 burning projectiles a shot) lies elsewhere; what OpenBL does with such volleys is in [melee.md](../scripting/melee.md#volleys).

*Slips, kept:* the Mac-10's reload throws the Uzi's clip and the Uzi's the Mac-10's (types 3 and 4 swapped); the Glock's reload names type 6 (`clip_glock.mdl`, loaded), which `EjectBrass` refuses, so it throws nothing (and its view model has no attachment 3); `v_rem700_bach` and `v_holylight` have no attachments at all, and the Remington and the Steyr throw from their `muzzleflash` attachment.

OpenBL collects the events every character's sequence crosses each frame (`CharacterRenderer::take_anim_events`, `anim::events_between`; a sequence played again counts from its start, so a replayed post-idle's events at cycle 0 fire each time) and `game::anim_event_action` says what each asks: the program starts the emitters, holds the ornaments and plays the sounds. Tests: `tests/test_anim_events.cpp`.

**Melee hit** (188 bytes): `f32 start cycle`, `f32 end cycle`, `i32 bone` (usually a hand), then a segment in the bone's space, `f32[3]` A at +12 (often (15, 0, 0): its x is the "value") and `f32[3]` B at +24 (often the bone, (0, 0, 0); (1, 1, 1) to (−1, −1, −1) is a point), `i32` at +36 (−1), four `i32` counts at +40 (how many activities each reaction slot holds), then four 16-byte **reaction slots** at +120, +136, +152 and +168, by the side of the victim struck (in front, its right, behind, its left): up to four record-relative activity names each, such as `ACT_KNOCKBACK_NORMAL_HIGH_RIGHT` ([scripting/melee.md](../scripting/melee.md#reactions)). There are 1,460 hits in 528 sequences.

**Animation data:** one 32-byte record per bone, `f32` the bone's weight (1 in full animations; layers and gestures weigh only the bones they move, which `SlerpBones` scales by: `MdlFile::bone_weight`) and then seven `u32` channel offsets relative to the record: position x, y, z, rotation x, y, z, w. An offset of 0 means the channel is not stored. Each channel is run-length encoded in 16-bit entries. A header entry holds `valid` and `total` bytes, in that order, followed by `valid` signed values that cover `total` frames; frames past `valid` repeat the last value. Runs follow one another until the frame count is reached.

- **Rotation** components are **absolute**: `value × bone.rotation_scale[c]` (bone +0x48…+0x54, a separate scale per component, chosen to maximise precision).
- **Position** components are **offsets from the bind position**: `bone.position[c] + value × bone.position_scale[c]` (bone +0x3c, 1/256 on characters).
- A channel that is not stored keeps the bind value.

**Bone flags** (bone +0x88). The word is mostly a usage mask: bits `0x4`–`0x8000` mark what uses the bone, and the client's bone cache tests them (`0xfffc`, `client.dll` `0x1008b770`). Typical values are `0xfffc` for the spine and arms, `0x7fc` for a head, and `0x70` or `0x10` for fingers. Bit `0x2` is set on 525 bones, all of them `BipNN Spine1`. Some 250 `Spine1` bones are without it (rats, dogs, Tzimisce creations, Ming Xiao, gibs and some NPCs).

**Bit `0x2`: the rotation is the model's own.** The bone chain (`client.dll` `0x1008a8e0`, the test at `0x1008a9f9`) builds a flagged bone's rotation as the root transform times the bone's local rotation. The root transform is the matrix it also uses for bones with no parent: `AngleMatrix` of the entity's angles and origin. The flagged bone's position still chains through its parent. A second copy of the chain at `0x1008a4d0` (reached only from itself) does the same.

- So `Spine1`'s animated rotation is in the model's space. Neither its parent's rotation nor `Bip01`'s is laid under it.
- Until 2026-12-08 OpenBL laid `Bip01`'s rotation under it (a guess from statistics). Any animation that turns `Bip01` then twisted the spine twice. The claws' heavy attack, the last move of every claw combo and so of the war form's, spins `Bip01` about 160°. Under the old rule that put the spine 175° from the pelvis, wringing the upper body round. The model-space rule gives at most about 72°.
- The *bind* rotation stored for `Spine1` is parent-relative, as for every other bone. The file's inverse bind matrices are the plain parent chain's. So the bind pose must be chained without the flag (`formats::mdl_bind_transforms`); animated poses use it (`formats::mdl_world_transforms`).
- *Kept as the original has it:* a sequence with no `Spine1` rotation channel would put the parent-relative bind value in model space. No shipped character animation lacks the channel.

Test: `tests/test_mdl.cpp`.

**Shipped data issues:** 8 sequences reference animations that the file does not contain. These are models compiled with their animations stripped (`throwtaxi`, `woodbox/lid`, `drknobantique*_static`). OpenBL marks them invalid (`animation = -1`).

**Shipped data issues (blends):** the crooked cop's three walkie-talkie sequences are 2×1 grids of two copies of the same animation, with no pose parameter.

**Facing and movement conventions.** In animation space a character faces **+x**. The root motion of the 8-way `walk` blend on `move_yaw` shows it: `walk_0` moves along +x, `walk_90` along −y, `walk_270` along +y. So `move_yaw` is the heading of the movement relative to facing, positive clockwise seen from above. The cop posed in `walk_180` faces +x (by the direction of his feet) while moving along −x: a backpedal. The *bind* pose faces −y instead, 90° away; that is the offset noted earlier. Every rendered character is animated, so a renderer only rotates model +x to the entity's yaw.

**Not yet decoded:** the meaning of the unknown melee fields.

## `.vtx` layout

| Struct | Size | Fields |
|---|---|---|
| Header | 36 | `i32 version (107)`, `i32 vertex cache size`, `u16 max bones/strip`, `u16 max bones/tri`, `i32 max bones/vertex`, `i32 checksum`, `i32 LOD count`, `i32 material replacement offset`, `i32 body part count`, `i32 body part offset` |
| Body part | 8 | `i32 model count`, `i32 model offset (rel)` |
| Model | 8 | `i32 LOD count`, `i32 LOD offset (rel)` |
| LOD | 12 | `i32 mesh count`, `i32 mesh offset (rel)`, `f32 switch point` |
| Mesh | 8 | **`u16 strip group count`, `u16 flags`**, `i32 strip group offset (rel)` |
| Strip group | 20 | `u16 vertex count`, `u16 index count`, `u16 strip count`, `u8 flags`, `u8 ?`, `i32 vertex offset`, `i32 index offset`, `i32 strip offset` (all rel) |
| Strip | 16 | `u16 index count`, `u16 index offset`, `u16 vertex count`, `u16 vertex offset`, `u8 flags`, `u8 ?`, `u16 bone state change count`, `i32 bone state change offset` |

- **Vertex records**: if strip-group flag bit `0x10` is set, each record is a bare `u16` reference to a mesh vertex (static props). Otherwise records are 12 bytes, and the reference is the **last** `u16`; the preceding bytes hold bone-palette data for hardware skinning.
- **Indices** are `u16` triangle lists into the group's vertex records. Strips split them into contiguous ranges, which also partition the vertices.
- The mesh structure always matches the `.mdl` exactly: the same number of body parts, models and meshes in every LOD.
