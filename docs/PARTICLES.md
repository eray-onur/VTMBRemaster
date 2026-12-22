# Particle simulation and rendering

How OpenBL runs the effects described in [formats/particles.md](formats/particles.md). Code: `src/particles` (`openbl/particles/particle_system.hpp`), drawn by `render::ParticleRenderer` (`shaders/particle.hlsl`); tests: `tests/test_particle_system.cpp`.

**Sources.** The game ships a commented template, `particles/000_template.txt`, written by the developers; it documents most keys, and the rules below follow it where it speaks (summarised here in our own words). The rest is inferred from the definitions and checked against a capture. The original's particle code has not been read.

## Where effects come from

`env_particle` entities (1,121 in the maps) and `func_particle` brushes (83) name a definition (`particle_definition`) and start when `active` is 1 and they are not `StartHidden`; the rest are started by scripts ([below](#scripted-effects); `VTMBRemastered_Viewer --show NAME` starts one by targetname at its place). One that is on from the start but follows a parent (`parentname`) is started as the scripts' are, so it goes where its parent is and takes inputs ([torches](#torches)). Not handled yet: `params_particle` and `params_explosion` (used by scripts), and other `attach_type` values. Entities can have an effect follow them (`World::attach_particle`; a haunted prop's shake): the viewer places it at the entity's middle (a physics prop's body) every frame, and on a detach, or once the entity is gone (5 s, *OpenBL's*), it stops emitting where it is while what it gave off finishes. Disciplines attach effects to characters (`Tree`: children along the body's hitbox skeleton, each following its own point on it; `Bone`: a hitbox's centre; `HitBox`: along a bone's hitboxes; the player's drawn only in the view they belong to; [scripting/disciplines.md](scripting/disciplines.md#particles)).

- **`ramp_scale`** multiplies every emission rate. Santa Monica's rain (`sm_hub_1`, `sm_hub_2`, `sm_oceanhouse_2`) starts at 0: a `logic_timer` fades `GlobalWetness` in 3 to 5 minutes into the map (`FadeGlobalWetness`, Phase 2), so at first the original shows no rain there. `sm_pier_1` and `sp_endsequences_b` start at 1.
- **`func_particle`** (fire walls in `la_malkavian_4`/`_5` and `sp_endsequences_a`, `la_bradbury_3`'s blood rain, and the scripted rain boxes): the root's children start at random points in the brush's bounds (relative to the entity's origin), plus their spawn offsets.
- **Precipitation.** Rain emitters are `env_particle`s with `attach_type` 11 (the player) and `bounds` (256 or 512). The effect follows the player's eyes, not a third-person camera, and its children marked `precipitation` start at random points up to `bounds` away horizontally and up to `bounds` above the player, only where open sky lies straight above. A drop ends where it crosses the first surface below its start.
  - **Outdoor leaves.** The original keeps precipitation to leaves whose contents carry bit 0x800, which the map compiler writes (289 of `sm_pier_1`'s 1655 leaves, 1189 of `hw_hub_1`'s): after placing a `precipitation` particle (`engine.dll` `0x200ced9a`), it looks up the leaf of each of its system's particles and marks those in any other leaf (`0x200d3f10`, testing the leaf's flag word, `test dh, 8`). OpenBL does the same for every particle marked `precipitation` but an effect's root: it is not placed in such a leaf, and it ends on entering one without the bit (indoors, or in solid). So drops no longer fall through roofs the open-sky trace misses (it sees only faces with lightmaps, not `nodraw` tops), nor get carried indoors by the player they follow. The content confirms the rule: the game ships `NoPrecip` copies of its rain-box effects (`Rain_box_NoPrecip_emitter`, `rain_box__NoPrcipemitter`) for rain inside, such as `hw_ash_sewer_1`'s (29 of its 3328 leaves are outdoors).
  - **Following the player.** Until 2026-12-22 the effect followed the viewpoint, which in third person is the camera behind the player. Its drops follow their parent (`parent_speed` 1), so swinging the camera round the player dragged them sideways, and their streaks, lined up with their motion, lay flat. *OpenBL's:* a drop's streak lines up with its own fall, not with the motion it takes from the player it follows (the original's `movealign` drawing was not read). The box's shape is a guess (the template only says precipitation spawns "in a box around the player"), but with `bounds` as its half-width it reproduces the original's streak count; see "Calibration" below.

## Scripted effects

An `env_particle` the map's scripts turn on (code: `sim::EnvParticle`, the viewer's `update_scripted_particles`; test: "the raid's effects" in `tests/test_scripted.cpp`). The tutorial's raid uses three: the gunman's muzzle flash, the Sheriff's hand and the Sabbat's pestilence.

- **The server** (`vampire.dll`'s `CEnvParticle`, datadesc `0x105669d4`). `TurnOn` (`0x100fb7a0`) sets it on and its start time to now, also while it is on. `TurnOff` (`0x100fb7d0`) sets it off. `SetParent` changes whom it follows (a name, or `!player`). `SetAttachType` and `SetRateScale` set those. `SetRampTime` is stored but the ramp is not run.
- **The client** (`client.dll`'s `C_EnvParticle`, `0x100af2cb`). While it is on with a start time it has not acted on, it starts an effect, but only when none of its effects is running. So a `TurnOn` while the last effect runs takes effect once that one ends. The muzzle flash is turned on every 0.2 s by `timer_muzzle_flash` and never turned off, which gives a burst each time the last one is over (`MuzzleFlash_emitter`'s root lives one frame). Turned off, the effect stops emitting and its particles finish. OpenBL reads its rate scale every frame (a burning ghoul croucher's fire changes it by the player's distance), and keeps a hidden one's effect running undrawn: *OpenBL's*, since `C_EnvParticle::ShouldDraw` (`0x100aef40`) asks only about the player's view ([ghoul_crouchers.md](scripting/ghoul_crouchers.md#burning)).
- **Where it is drawn.** It is placed on whom it follows, by its attach type: `Tree` (1, 3) over the body, `Bone` (2) at the bone's hitbox, `HitBox` (4) along it, `Origin` (0) at the entity's place, `Attachment` (6) and `ModelAttachmentNoFollow` (17) at the model attachment its `bone` names, on a character, the model it holds, or a prop or item ([torches](#torches)). Following anything else, it stays at its own place.
- **Held models** (*OpenBL's reading*). The muzzle flash follows `mac10_2`, a `prop_dynamic_ornament` whose only link to the gunman is `parentname` (no `InitialOwner`, so `COrnamentProp`'s Activate, `0x10191090`, leaves it alone). Its bone `flash` is the gun's. OpenBL takes that bone from the model the character holds (`CharacterRenderer::held_bone_position`), which is where the original shows the flash.
- **Content slip, kept.** `logic_particle_setup`'s last output has an empty name. So the Sheriff's hand, turned on 1.25 s into the map, stays on until `logic_shot_7`, on the hidden Sheriff, out of sight.

## Screen effects (`env_particle_hud`)

3 in the maps: `sm_oceanhouse_2`'s `Teleport_Effect` and `Teleport_Effect2`, the flash as the house throws the player into the sun room and back (`Ethereal_HUD_boom-emitter`), and `sm_warehouse_1`'s `Particles_Explosion_Hud`, which the blast's `trigger_hurt`s turn on as they kill. Each is its own class on `CEnvParticle` (vtable `0x1045685c`) with the same keys, its effect named as a file (`particles/….txt`):
- **Spawn** (`0x100fc500`): one whose `attach_type` is not a screen type (`ScreenBorder` 5, `ScreenBottomAndSides` 7, `ScreenCenter` 14, `ScreenRandom` 16) is reported (`%s has an invalid attach type!`) and removed. All three are 14.
- **TurnOn** (vtable `0x3c4`, `0x100fc570`): puts it on the player's view model first, then turns it on as `env_particle` does.
- **Drawing:** in the view model's space, as the disciplines' view effects are ([disciplines.md](scripting/disciplines.md#particles)). Only in first person, unless `hud_draw_third` (`m_bHUDDrawThird`, one of `CEnvParticle`'s keys) is 1, as all three are: `CViewRender::DrawViewModel` (`0x10198fa0`) skips the others in third person.

*OpenBL's:* `ScreenRandom` is drawn as `ScreenCenter` (no shipped one uses it). Seen in the viewer: `sm_oceanhouse_2`, `--input Teleport_Effect,TurnOn,,2`, a pale wash over the hall 0.4 s later. Code: `sim::EnvParticle::hud`, `on_screen`, `hud_draw_third`; the viewer's `start_scripted_particle`. Test: "env_particle_hud: …" in `tests/test_map_classes.cpp`.

## Torches

`la_bradbury_3` hangs five torches over the floor (`item_w_torch`, `falling_torch_1` to `_5`), each held by a `phys_constraint` and a `phys_ballsocket`. Three `env_particle`s follow each one, on its `particle` attachment: `falling_particle_pre_N` (`torch_Emitter`, attach type 6, on from the start), `falling_particle_post_N` (the same, off) and `falling_particle_shower_N` (`Impact_Metal_Emitter`, attach type 17, off). Walking under one fires `falling_trigger_N`. The sparks burst, the first flame goes out and the second starts, and the torch is meant to drop. The map's other seven torch flames are plain `env_particle`s at their own places (attach type 0). Code: the viewer's `update_scripted_particles` and `update_torch_flames`, `World::attachment_frame`, `CharacterRenderer::attachment_frame`.

- **Attach types 6 and 17** (`client.dll`, `C_EnvParticle`'s switch at `0x100af150`). Both place the effect at the followed entity's attachment named by `bone`, read every frame (`GetAttachment`, `0x10091910`, from the geometry builder `0x100b0540`). The effect's forward is the attachment's first column and its left the second, so the sparks spray along the torch's head. 6 (`Attachment`; `0x100b13d0` for the root, `0x100b1aa0` for its children) keeps the effect and its children on the attachment as it moves. 17 (`ModelAttachmentNoFollow`; `0x100b14c0` for both) puts each particle there only as it is born, and it stays where it was born. The engine gives a placement callback its "first time" flag only on a particle's first update (`engine.dll`, near `0x200ccd9c`).
- **Parented from the start.** Until 2026-12-13 OpenBL drew an `env_particle` that is on from the start as a fixed effect at its own origin, even with a parent. It also ignored that effect's inputs. So the first flames burned in the air beside the torches, at their own places, and went on burning after the trap. Such an effect is now started as the scripts' are (`sim::EnvParticle`), so it follows its parent and `TurnOff` and `Kill` reach it.
- **The wielded torch** (`vampire.dll`'s `CWeaponMelee_Torch`). Deploying it (`Deploy`, `0x103e77c0`) starts its fire (`StartFire`, `0x103e7530`) if whoever holds it is alive: `TorchWeaponEmitter` at the wield model's `particle` attachment, attach type 17 (`0x103e77f0`). With it starts `Weapons/Melee/Torch/Fire_Loop.wav` from the holder (volume 1, 75 dB, pitch 100, `0x103e7680`; the file loops itself). Holstering (`0x103e7640`) or dropping it stops both (`StopFire`, `0x103e7580`): the effect stops emitting and what it gave off finishes where it is. The viewer lights one for every character with the torch's wield model in hand (`CharacterRenderer::holders_of`). The player's flame shows only while the body is drawn, in third person (as melee always is). Its particles stay where they are born, so a swing leaves a trail of flame. The game's `torchlight_*` cvars are never read.
- **The red torch.** A torch lying under the crosshair is drawn red: that is the original's highlight on a weapon that can be picked up (`highlights/weapon.vmt`), not a fire effect.
- **Not done:** the hung torches do not fall, because items have no physics bodies in OpenBL yet. After the trap the torch stays where it hung, the second flame burning at its head.

## Simulation

- **Particles and emitters.** The definition is the root particle, placed at the entity. Every particle's `spawn` blocks emit children: `burst` of them when the particle starts (the template says bursts can fire on chosen frames; only the first is handled), then `rate` per second while it lives (per inch of movement with `distance 1`, not handled yet).
- **Frames and lifetime.** `frames` at the particle's `fps` (inherited from the parent; default 30) is the span its keyframes are spread over. The lifetime is `frames`, or a random length between `min_frames` (or `frames`) and `max_frames`. With `loop 1` a particle never dies and its keyframes repeat every `frames`. Without `frames` OpenBL lets it live for ever (emitters), its effect ending it. *Lead:* engine.dll's parser (`0x200c8b65`) gives a definition without `frames` its `fps` in frames (one second at the default 30) and its least and most lifetimes from them (`+0x98`, `+0x94`); whether a root emitter that does not loop dies then was not traced. Ming Xiao's slime trail is timed so ([ming_xiao.md](scripting/ming_xiao.md#her-slime-trail)).
- **System axes.** `x`/`y`/`z` offsets and `x_speed`/`y_speed`/`z_speed` run along the system's axes, which turn with the entity's `angles`; `elevation` and `elevation_speed` are always world up.
- **Placement.** A child starts at its parent's position plus those offsets and a spherical offset of `radius` at azimuth `theta` and elevation `phi` (degrees). Both are measured in the system's axes: cos(phi) (cos(theta) forward + sin(theta) left) + sin(phi) up, where forward, left and up come from the entity's `angles` (`engine.dll` `0x200cc960`; `0x200ceb40` gives each particle `AngleVectors`' forward and the negated right, and up is their cross product). A system without angles uses the world's axes (flag `0x1000`), which is the same thing. So a narrow jet such as `SteamRelease_Constant_Emitter` (theta and phi −10 to 10, `radius_speed` 50 to 100) blows along its `env_particle`'s yaw. OpenBL measured them in world axes until 2026-12-09, which sent every such jet along world x (the Ocean House's steam). Each particle keeps the axes it was born with.
- **Motion, per second.** `radius_speed` moves it out from its spawn point; `theta_speed`/`phi_speed` turn it horizontally/vertically around it. `parent_speed` is the share of the parent's motion it follows (0: stays where emitted, 1: moves with the parent); 1 unless given (`engine.dll`'s key table, `0x201a849c`, whose defaults each new particle starts from, `0x200ce2c1`: `red`/`green`/`blue`/`color`/`mask` 255, `size`/`width`/`height` 1, `parent_speed` 1). OpenBL took it as 0 until 2026-12-07, so a moving particle's children (its trail, its sparks) now go with it unless the definition says 0.
- **Spawn modulation.** A spawn block's `red`/`green`/`blue`/`color`/`mask` (0 to 255) and `size`/`width`/`height` scale its children, and its `rotation` adds to theirs, using the block's values at the parent's current age. `timescale` stretches the children's lifetimes (2: twice as long), e.g. 8 on the moths' wing-beat frames.
- **Curves** ([formats/particles.md](formats/particles.md)) are sampled at the particle's age, with one random draw per particle for ranges.

## Steam jets

`env_steam` (and `env_steamjet`; `vampire.dll`'s `CSteamJet`, Source's) is drawn by the client (`client.dll`'s `C_SteamJet`). Its keys: `Rate`, `Speed`, `SpreadSpeed`, `JetLength`, `StartSize`, `EndSize`, `Type`, `InitialState`, `rendercolor` and `renderamt`. `TurnOn`, `TurnOff` and `Toggle` switch it. Code: `sim::EnvSteam` in `src/sim/env_particle.cpp`, and `update_steam_jet` in the viewer.

- Puffs come at `Rate` a second from its place. Each leaves along its forward at `Speed`, spread up to `SpreadSpeed` across it, and lives `JetLength` / `Speed` seconds. It grows from `StartSize` to `EndSize` and fades in and out, in `rendercolor` at `renderamt`.
- The viewer builds this as a particle definition made from those keys (`ParticleLibrary::define`). A change of key starts a new jet while the old one's puffs finish.
- *OpenBL's:* an input named after one of the keys (`Rate`, `Speed`, `SpreadSpeed`, `JetLength`, `StartSize`, `EndSize`) sets it. The Ocean House's `logic_steamy` sends `JetLength` and `Speed` this way to make its jet die down; whether the original took them is not known.
- *OpenBL's:* the puffs use the `furball` sprite at about `SteamRelease_Constant`'s strength. The original's `particle/particle_steamjet` material is not a particle sprite here.
- Not done: `Type` 1 (a heat wave).

## Collisions

A definition with a `collide` block ends where it meets the world (lightmapped faces, traced each step along its motion; displacements are not traced yet). Its `spawn` block's particle starts at that point (rain and drip splashes), and its `decal` block's particle starts there lying flat on the surface, lifted 0.5 units (ripple rings, stains, scorch marks). Of the active effects, 164 use it: water drips (`WaterDrops_Timer` in 9 maps, `drip_emitter` in `sp_soc_3`/`_4` and `hw_ash_sewer_1`), blood trickles, the temple and lab fires, and rain. Not handled: `self` (bounce, gravity and friction after a hit; none active at map start) and `vdecal_first`/`vdecal_last` (real decals). A few definitions quote names with cp1252 curly quotes (`\x93RainSplashDummy\x94`); the library strips them.

## Drawing

Each particle with a `sprite` (`particles/<sprite>.tga`) is a quad facing the camera, `size` × `width` by `size` × `height` units, rolled by `rotation`; `movealign` stretches it along its motion instead, the texture's bottom leading (`particles/airplane.tga` has its nose at the bottom: drawn top first until 2026-12-22, the skybox's planes in `sm_pier_1` and elsewhere flew tail first), and collision decals lie flat on their surface. The sprite keeps its shape: its larger side spans the size and the other is scaled down (36 of the 309 sprites are not square, such as the rain's 5 × 25 `DropletFast` and the 32 × 64 flames). Sprites get a full mip chain (2 × 2 box filter), so small, distant particles average out instead of sampling their brightest texels. It is drawn with premultiplied blending. Each effect is one item in the translucent queue ([RENDERING.md](RENDERING.md#translucent-order)), placed by the leaves its particles reach, with its particles back to front:

- **added light** = the sprite's colour × (`red`, `green`, `blue`) / 255 × `color` / 255, on gamma-encoded values; none of them is clamped (the main menu's glow is `red 9000`, which its placement scales down to under 1, see [UI.md](UI.md#main-menu)) (the sprites are already dark where transparent, so their alpha is not applied again);
- **darkening** = sprite alpha × `mask` / 255: the background is scaled by one minus that (smoke darkens what is behind it).

Blending happens in gamma space, as in the original (see [RENDERING.md](RENDERING.md)).

Particles are sorted back to front each frame and drawn in batches of up to 1,024 per sprite, with their data in the per-draw shader data.

## Refracting

A definition with a `normal` (`particles/<normal>.tga`; 33 of the 1,594) is a refracting particle: what is behind it shows through it bent, as through uneven glass. Obfuscate's broken cover is one (`d_obfuscate_broken_fx1`: `dominateember` with `bubbles_normal`, forty a second from the player's spine for ten seconds after a break, each following the body by four tenths of its motion, so a runner leaves them behind), as are Dominate's and Dementation's marks on their targets, Potence's body glow, the bullet trails' wake and the flamethrower's haze.

The original (`stdshader_dx8.dll`'s `RefractParticle`, `0x1000ba20`, with `vsh/refractparticle.vcs`) draws it with the sprite, the normal map and a copy of the frame so far, blending one × its result + the frame × its alpha:

- **bend**: the copy is read where the pixel is, moved along the quad's two axes on the screen (a unit of each through the view's projection) by the normal map's red and green, each −1 to 1, times the particle's `refract`. `refract` is 1 unless given (`engine.dll`'s key table, `0x201a849c`) and usually a curve (`"0,1,1,0"`: none, full, none over the particle's life).
- **result** = the sprite's colour × the particle's colour, plus (1 − the sprite's alpha × `mask`) × the bent copy × the normal map's alpha; the frame as it is shows by the rest of the normal map's alpha. So where the normal map is clear the particle is an ordinary one, and where it is solid the frame is replaced by its bent copy.
- **The normal map as the engine keeps it** (its atlas `engine/supertexture_dudv`, signed; the conversion at `engine.dll` `0x200cc239`): where a texel's blue is under 253, red and green less 127 are the bend and alpha is as drawn; where it is 253 or more (the flat blue of a normal map's border) there is no bend and no alpha.
- **Least**: a particle refracts only while its `refract` is over 0.01 in size (`0x200cef5c`); under that it is drawn as an ordinary sprite.
- **Order** (`client.dll`'s `CViewRender`, `0x1019a31f`): the frame is copied once the translucent pass is done, then the particles are drawn, then Obfuscate's highlights.

OpenBL (`ParticleSystem::collect` gives each such quad its `normal_map` and `refract`; `ParticleRenderer::draw_refracting`; `particle_refract.hlsl`): the refracting quads are left out of the translucent pass. When the view last drawn held any, the viewer draws the view into the screen feedback's target, copies it (`ScreenFeedback::copy_scene`) and goes on drawing into it, with its depth (`CommandList::resume_render_target`): the refracting particles, then the highlights that refract the same copy ([RENDERING.md](RENDERING.md#refract)). Test: `tests/test_particle_system.cpp`. `--third-person --clan Nosferatu --discipline Obfuscate,2 --hold W@3.5 --capture-at 4.6` shows the broken cover's haze trailing the runner.

*OpenBL's:* the quad's axes are taken as its own unit axes, rolled with it (where the engine fills the shader's tangent and binormal was not found). The refracting quads show a frame after their effect first has one, and in the main view only (not in water's reflection or a monitor's picture). A spawn block's own `refract` scale is not read.

## Calibration against the original

Capture: the barrel fire among the bums in `sm_hub_1` (`BarrelFireEmitter`, camera 772.13 −2429.87 −53.9, pitch 11.19, yaw 89.05; clip in the git-ignored `docs/gameplay_footages/particle_captures/`). The time-averaged red brightness of a column above the barrel (rows 350 / 370 / 390 / 410 of a 1280 × 720 frame):

| | 350 | 370 | 390 | 410 | Higher up |
|---|---|---|---|---|---|
| Original | 0.09 | 0.50 | 0.75 | 0.12 | background only |
| OpenBL | 0.14 | 0.36 | 0.51 | 0.08 | faint glow |
| Speeds × 0.5, sizes × 2 | 0.09 | 0.35 | 0.62 | 0.20 | less glow |
| Template semantics | 0.10 | 0.29 | 0.48 | 0.08 | faint glow |
| ... with gamma-space blending, alpha only masking | 0.10 | 0.43 | 0.63 | 0.07 | glow about 0.1 (original about 0.04) |

With the template's semantics and gamma-space blending the flames sit in the right place at the right size, the base of the column matches and the core reaches about 0.85 of the original's brightness (from 0.6 with linear blending). The haze above the fire is now too bright (about 0.1 against 0.04), probably the large smoke sprites' added light; more captured effects should show whether smoke is drawn differently.

**Rain** (`sm_pier_1`, camera 3700.13 −699.87 −166, pitch −3.93 game / 3.93 OpenBL, yaw 346.65; 15 frames of the original against renders at 10, 11 and 12 s). Streaks are found against a rain-free background (the median frame; an OpenBL render at time 0) in the sky above the pier (rows 20–330, columns 120–1030), as connected pixels at least 5 levels brighter:

| | Streaks per frame | Mean length (px) | Mean peak (levels) |
|---|---|---|---|
| Original | 179 | 4.1 | 14.7 |
| OpenBL, square quads (first version) | — | — | blobs, not streaks |
| Sprite aspect kept | 183 | 3.6 | 28.1 |
| ... and mipmapped sprites | 202 | 4.0 | 23.2 |
| Box half-width `bounds` / 2 | 113 | 8.2 | 22.1 |
| Box half-width `bounds` / 4 | 42 | 16.6 | 17.0 |

So `bounds` is the box's half-width, and the drops are thin because the sprite keeps its shape. OpenBL's streaks are still about 1.6 times as bright at their peak; side by side the difference is hard to see.

## Not done yet

- Calibration on more effects (steam, smoke, water drops): the smoke above the barrel fire is too bright.
- Bursts on later frames, `distance` emission, `depth_offset` in the world, `no_z_test`, `sortfront`, `lighting` (scaled by scene lighting).
- `width` and `height` scale the sprite along its own axes, before its `rotation` rolls it: Dominate's trance flame (rotation 90, width growing 1 to 3, height 1 to -1 at random) is a narrow flame stretching upward from the victim's head, as in the original's footage. OpenBL rolled first and scaled along the view's axes until 2026-12-07, which made it a wide blob over the face.
- `flat` 1: the particle lies in its effect's own horizontal plane, facing the effect's up axis, instead of facing the eye (Dominate's crown 100 across under an entranced victim, Blood Boil's ground ring); OpenBL drew such particles facing the eye until 2026-12-07. Test: `tests/test_particle_system.cpp`.
- `Depth_offset`: the engine reads it into the definition (`engine.dll` `0x200c8cb0`) and takes it off each particle's depth along the view when it sorts an effect's particles (`0x200cf244`, `0x200cf4e0`, `0x200cf560`), so a negative offset is drawn sooner, behind the rest; OpenBL sorts by the distance less the offset. Effects drawn in the view (`ScreenCenter`, `ScreenBorder`) are also set that much farther ahead, at the same size: measured on the original's footage (`docs/gameplay_footages/`), Dominate's cast crown (15 across at -10) spans 0.87 of the view, as it does 12 units ahead, and Blood Strike's rings (39 at -20) as at 22; two units ahead neither would show. What in `client.dll` does this was not found. (For a few hours on 2026-12-07 OpenBL took the sort for the whole of it and set them two units ahead: Dominate's crown went off the screen.) They draw over the world (no depth test, after every other translucent), as the original draws the view model's space after the world.
- `collide`'s `self` (bounce, gravity, friction) and `vdecal` decals; collisions with displacements and props.
- Rain: the 1.6× brighter streak peaks; the splashes and ripple rings not compared yet.
- The light that fire effects cast (the original lights the bums around the barrel; probably a separate dynamic light).
