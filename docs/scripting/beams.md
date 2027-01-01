# Beams (`env_beam`)

46 in 4 maps, all drawn with `sprites/beama`:

- **`la_malkavian_2`, 21:** the bluish arcs that hold the body up in the Malkavian mansion's hall. The puzzle's relays turn them on and off.
- **`ch_fulab_1`, 12:** seven red lasers doing 600 damage a second, moved along tracks (`func_movelinear`). The level script (`fusyndicate.py`'s `LaserRoomBeams`) thins them to 1 unit with `Width` and toggles each one a tenth of a second after its track stops. Also five sparking arcs (`impact_particle`), struck by `StrikeOnce` and killed when their power nodes break.
- **`la_museum_1`, 8:** red lasers on tracks that do no damage, run by the same kind of script (`museum.py`), which toggles a trigger with each (`beam_trig_N`).
- **`sp_soc_2`, 5:** thin lasers that the map recolours (`Color`), turns off and on, and hides.

Read from `vampire.dll`'s `CEnvBeam`: `Strike` (`0x100ff310`, reached by the `StrikeOnce` input, `0x100fef30`), `StrikeThink` (`0x100ff090`), `UpdateThink` (`0x100ffce0`); and its base `CBeam`'s `Width` (`0x100bc080`) and `Noise` (`0x100bc0f0`) inputs. Code: `EnvBeam` in `src/sim/beam.cpp`; `render::BeamRenderer` (`src/render/beam_renderer.cpp`, `shaders/beam.hlsl`), drawn by the program. Tests: "Beams: on, struck for its life again and again, switched off; its damage to the player crossing it" and "Beams integration: the Malkavian mansion's beams shine; the Fu lab's lasers hurt the player crossing them" in `tests/test_sim.cpp`.

## What it does

A beam runs from its `LightningStart` entity to its `LightningEnd` entity. If either is missing, it shows nothing and does nothing.

- **On or off:**
  - Spawnflag 1 ("Start on") turns it on as the map starts (`Activate`). Otherwise it waits for `TurnOn`.
  - `TurnOff` stops it, and `Toggle` turns it the other way.
  - `Color "r g b"` recolours it. `ScriptHide`, `ScriptUnhide`, `StartHidden` and `Kill` act as on any entity.
  - `Width` sets how wide a beam on for good is drawn (at both ends), and `Noise` how jagged. A strike keeps its `BoltWidth` and `NoiseAmplitude`.
- **A beam with a `life`** (`StrikeThink`): while on, it strikes. Each strike shows for `life` seconds, and the next comes `life` + `StrikeTime` seconds later. With spawnflag 4, the wait after `life` is a random part of `StrikeTime`.
- **A beam with `life` 0** stays shown while it is on. `UpdateThink` runs ten times a second and hurts whatever crosses it: its `damage` times the seconds since it last hurt. What it does is rolled: those points are so many dice, one at least, of bashing damage, which the soak is taken from (`BeamDamage`, `0x100bbef0`). The time before it was turned on is not counted (`0x100fefc3`). Until 2027-01-02 OpenBL took the points whole, 60 a look in the Fu lab, and after a pause the seconds it had been off as well, so a touch killed (the owner's report). A tenth of a second in one of its lasers is now 60 dice less the soak: still deadly to stand in.
- **A strike** (`Strike`):
  - It shows the beam for its `life`, even on a beam that is off: the Fu lab's arcs are never turned on and are struck only by `StrikeOnce`. Turning a beam off does not cut short a strike already showing, as the original's strike is a temporary beam.
  - Its damage lands at once, one second's worth (`BeamDamageInstant`; Source's, not read in `vampire.dll`).
  - Its `impact_particle` (Bloodlines' own key) plays where it ends.
- **Damage** follows the line from start to end as far as the world lets it through (`MASK_SOLID`). It is energy-beam damage (`DMG_ENERGYBEAM`) to the player when the line passes through the player's box.

Saved: whether it is on, how long its strike still shows, its colour, and its `Width` and `Noise`.

## How it is drawn

The client draws a beam as a strip from end to end, turned about the beam to face the camera:

- `BoltWidth` units wide, or what `Width` set on a beam on for good.
- Coloured by `rendercolor`, with `renderamt` as its strength.
- Added to what is behind it (the beam materials are `$additive`).
- Faded to nothing at its start with spawnflag 128, and at its end with spawnflag 256.

The client's beam drawing (`DrawSegs` in `client.dll`) was not read, so these are OpenBL's choices:

- **Noise:** `NoiseAmplitude` jags the beam. It is cut into one segment every 16 units (2 to 64 segments), and each point between the ends moves up to a tenth of a unit per point of amplitude, newly every frame. A beam with no noise is one segment.
- **Texture:** tiled once per 100 units along the beam, scrolling a tenth of `TextureScroll` a second.
- **Order:** beams are drawn after the opaque world and before the translucent pass, depth-tested but not written. The original sorts them with the other translucent entities.

## Where OpenBL differs

- **NPCs crossing a beam are not hurt.** The original hurts whatever its trace hits.
- **Several entities with an end's name:** OpenBL takes the first. The original picks one at random (`RandomTargetname`). No map's beam names more than one.

## Not built

- `Radius` (beams that pick random ends around them), `framerate` and `framestart` (animated beam textures; `sprites/beama` has one frame), `renderfx`, `faces_player`.
- The Toggle spawnflag (2), and the beam decal and spark spawnflags. No map sets them.
