# Particle effects (`particles/*.txt`)

Bloodlines uses its own particle system, unrelated to Valve's later `.pcf` format. Each of the 1,594 files describes one effect in KeyValues syntax. Parser: `openbl/formats/particle.hpp`; tests: `tests/test_particle.cpp`.

## Files

| Root block | Files | Notes |
|---|---|---|
| `Particle` | 1,583 | effects |
| `` `Particle ``, `aParticle`, `bParticle` | 6 | renamed roots, probably to disable an effect or keep an old version |
| `spawn` | 1 | an emitter with no particle of its own |
| (no name) | 4 | `deform_normal`, `furball_normal`, `furball2_normal`, `suck_normal`: settings for normal-map effects, not particles |

Sprites are images in the same folder: `"sprite" "Dominatedots"` is `particles/dominatedots.tga`. Of 1,033 sprite references, 6 name a missing image; such a particle is not drawn ([PARTICLES.md](../PARTICLES.md#drawing), "A missing image"). Child emitters name other effect files: 1,371 references, 40 to files that are not shipped. Effects are referenced from entities, disciplines (`D_*`), impacts and other effects.

## Structure

```
Particle {
    "sprite" "dominatedots"  "frames" "30"  "size" "1,20~40"  "color" "0,200(10),0(60)"  ...
    spawn   { "particle" "child_effect"  "rate" "40"  "burst" "1"  "loop" "1"  "theta" "0~360"  "radius" "1" }
    collide { self { "bounce" ".2~.8"  "gravity" "200~300"  "friction" "1~1.5" }
              decal { "particle" "..."  "vdecal_first" "decals/stains/blood1"  "vdecal_last" "..." }
              spawn { ... } }
}
```

Keys are case-insensitive in practice (`Radius_speed` and `radius_speed` both occur), so lookups ignore case.

## Values

Numeric values are **keyframe curves**: comma-separated keys, each written as

- `n`, a number, or `min~max`, a random range;
- optionally followed by `(t)`, the key's time in frames;
- optionally followed by `!`: the value steps to this key at its time, where it would blend toward it from the key before.

Examples: `"0,200(10),0(60)"`, `"0~360"`, `"-4,-4,4"`, `"255!,0!,255!,0!"`, `"40,0(15)!"`. One shipped value ends with a stray comma. Two are typos, both reported as diagnostics: `smoke2` `"Rotation" "0,~180~180,360"` and `d_potence_1bp_bodyglow2-normal` `"refract" "0,~1,0"`.

How a curve is read, from `engine.dll` (the parser `0x200c9460`, the definition's loader that calls it for each property at `0x200c8e80` and `0x200c9050`, the stepper `0x200ce380`, a child's birth `0x200cde50`); read in the code, not seen running:

- **Key times** are shares of the particle's `frames`. The first key is at the start, and the last, without a time, at the end. `(t)` is t over the frames, and a t under 0 counts back from the end (`0x200c959e`). The keys between two that have times lie evenly between them (`0x200c9850`): in `"0,155(5),155,0"` over 45 frames the keys are at 0, 5, 25 and 45. A curve with a time past the frames is refused whole (`0x200c9736`) and its property keeps its default: two shipped curves, `flameblur`'s and `flametrailup2`'s `z_speed`, with a key at frame 70 of 60, so those flames do not rise.
- **Blending.** The value goes in a straight line from one key's to the next's between their two times. A key with `!` is stepped to at its own time, the value keeping the key before's until then (`0x200c994c`): Blood Healing's ring, `size` `"0,15~30(20)!,0(25)"`, is nothing for 20 frames, comes whole and shrinks away in 5; its second ring's `"0,0(20)!,15~30(25)"` uses the stepped key to keep the growth from starting before frame 20. The key after a stepped one blends from it.
- **Ranges.** A key's value is drawn inside its range as the particle comes to the key (`RandomFloat` at `0x200ce5f2`): every key has its own draw, and so has every property. A curve of several ranged keys therefore wanders: the stars of the 3D skyboxes (`StaryNight_Stars`: `color` `"255~100"` fifteen times, over a loop of 30 frames) go to a new brightness between 100 and 255 fifteen times a second, each on its own, which is their twinkle. 1,133 of the 3,742 shipped curves of several keys have a range, in 539 of the 1,594 files.
- **Looping particles** (`loop`). A curve of several keys that does not end at the end gets its first key again there, drawn anew (`0x200c97ed`), and each pass goes through the keys again from the first with new draws. A curve of one key is drawn at birth and kept through the passes: the loader keeps those apart (`0x200c9160`) and a new pass starts past them (`0x200ce415`).
- **Angles.** `rotation`, and a spawn block's `theta` and `phi`, blend the shorter way round (the flag in the property tables `0x201a83d0` and `0x201a84a8`, the arithmetic at `0x200ce66c`): `"350,10"` goes on through 360, and `"0,360"` or `"0,1000"` do not spin a sprite: the first turns nothing, the second goes 80 degrees back. 69 shipped curves have a step of more than half a turn between two keys.
- **A spawn block's values** (where its children start, and the scales and `timescale` it gives them) are ranges whose two ends blend each on its own over the parent's life; each child takes a draw between the ends as they are when it is born (`0x200cdfe0` to `0x200ce09a`). `rate` is drawn key by key as a particle's own values are. `burst` adds its draw at each of its keys' times (`0x200ce8c6`); no shipped burst has several keys.

OpenBL: `formats::ParticleCurve::at` with `formats::ParticleDraws`, `ParticleCurve::between` for a spawn block's ranges, `particles::ParticleSystem::value`, `spawn_value` and `spawn_rate`. *OpenBL's:* no value is kept from frame to frame. A key's draw is worked out from the particle, the property, the pass and the key, so a particle reads the same value again within a frame and the sequence does not depend on the frame rate; the original's draws come from the engine's one random stream. A time past the frames aside, a curve the original's parser would refuse (a time on the first key, times out of order) is read as written. Tests: `tests/test_particle.cpp`, `tests/test_particle_system.cpp`.

Until 2026-12-28 OpenBL read curves by rules inferred from the data: one draw a particle chose within every range of every property (so a star kept its brightness, and the larger a star the dimmer it was), a `!` key kept its own value until the next key's time, keys without times were spread over the whole life whatever times stood between them, a looping particle's curve jumped back to its first key, angles blended the long way, a spawn block's placement was read at the parent's birth and its other ranges with one draw for all of a parent's children.

## Properties

The most common keys, with their probable meaning from names and values. All unconfirmed.

| Key | Uses | Probable meaning |
|---|---|---|
| `frames`, `fps`, `min_frames`, `max_frames` | 1,277, 205, 93, 155 | lifetime in frames, and frame rate |
| `sprite`, `normal` | 1,034, 33 | image; normal map for refracting effects |
| `size`, `width`, `height` | 1,034, 317, 377 | billboard size over life (`width`/`height` override it) |
| `color` / `red`, `green`, `blue`, `mask` | 995 / 877 / 1,008 | tint and opacity over life |
| `rotation` | 799 | roll over life, in degrees |
| `x_speed`, `y_speed`, `z_speed` | ~520 | Cartesian velocity over life |
| `radius_speed`, `theta_speed`, `phi_speed`, `elevation_speed` | ~500 | spherical velocity relative to the emitter |
| `parent_speed` | 662 | how much of the parent's motion is inherited |
| `loop` | 427 | repeat the effect |
| `depth_offset`, `sortfront`, `no_z_test` | 594, 191, 25 | draw order and depth testing |
| `flat`, `movealign` | 108, 368 | orientation: lie flat, or align with motion |
| `refract` | 34 | how far a particle with a `normal` bends what is behind it: 1 unless given, none under 0.01 ([PARTICLES.md](../PARTICLES.md#refracting)) |
| `spawn`: `particle`, `rate`, `burst`, `loop`, `x`/`y`/`z`, `radius`, `theta`, `phi`, `timescale` | | child emitter: which effect, emission rate and burst, position in Cartesian or spherical coordinates |
| `collide`/`self`: `bounce`, `gravity`, `friction` | 54 | physics on collision |
| `collide`/`decal`: `vdecal_first`, `vdecal_last` | 81 | decals left where particles hit |

<a id="decals"></a>
## Decals

A `collide` block's `decal` declaration is either a `particle` (a sprite started on the surface where the particle lands, which lives and fades as its own keys say) or a real decal, `vdecal_first` and `vdecal_last` (and `vdecal_angle_spread`), never both: `engine.dll` warns "Can't load a particle and a vdecal in the same decal declaration" (`0x200c8859`). The two names are registered in the engine's decal list (`0x2004ac10`) and one decal between their places is put on the surface; it stays as the map's other decals do, until the map is loaded again (4,096 at most, the oldest giving way: `r_decals`). Four effects use them: `ImpactFX_BloodSpatter_Back` (`decals/stains/blooddripa` to `d`; four invisible drops thrown back from a gun's hit on flesh, by `ImpactFX_BloodSpatter_Base`, the MAC-10's and the shotguns' flesh impacts), `BloodExplosion_Spatter` (`decals/stains/blooda` to `g`: 400 drops in `D_Thaum_Bld_Cauldron_Explode_Tgt_Emitter`, [Blood Boil's burst](../scripting/disciplines.md#blood-boil)), `VomitBlood_Spatters` (`blooda` to `g`) and a test effect. Every other blood drop's decal is a particle: the blows' `ImpactFX_BloodSpatter_Out` lays `D_thaum_bloodtrail`, a stain that fades over 60 frames.

OpenBL: `particles::Definition::collide_vdecals`, `particles::decal_range` (*inferred:* the names from one's last letter to the other's, the stains having been registered in order: `blooda` to `bloodg` is seven), `particles::ParticleWorld::decal` (the program's puts them with `render::WorldRenderer::add_decal`). `vdecal_angle_spread` is read nowhere yet. Until 2026-12-07 an effect started at a point and never placed again (an impact, a burst) was given no map to collide with, so its drops went through the world: no splash and no stain, the blows' fading ones included. Tests: `tests/test_particle_system.cpp`.

## Still open

- **Simulation and rendering** in OpenBL: done, see [PARTICLES.md](../PARTICLES.md).
- **Confirming the semantics** against captures from the original: units of the speeds, blending (additive or alpha), and sorting. The curves' timing and draws are read from the code ([above](#values)) and not seen running.
