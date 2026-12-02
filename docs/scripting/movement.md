# The player's movement

How the player moves (`sim::Player::move`, one `UserCommand` a frame: forward and side, the view's yaw and pitch, jump, crouch, walk), after Source's `CGameMovement` as `vampire.dll` carries it, with Bloodlines' numbers where they are read. Falls and their damage are in [damage.md](damage.md#falling), the footsteps in [AUDIO.md](../AUDIO.md).

## On the ground and in the air

The speeds are provisional (190 running, 90 walking, 70 crouched; `MoveSettings`): not yet measured against the original. Friction, acceleration and the air's small control are Source's (`sv_friction` 4, `sv_stopspeed` 100, `sv_accelerate` 10, `sv_airaccelerate` 10 and the 30-unit air cap), stepping 18 units. The jump is `rules.txt`'s Jumping: `BaseJumpVelocity` 185 for as long as the button is held up to `JumpHoldTime` 0.2 s (`CheckJumpButton`, `0x101226b0`), the fall at three quarters of `sv_gravity` 800 (`JumpGravityMultiplier`). The Jumping feat's tables are not applied yet.

## Water

Fourteen shipped maps have water (`materials/water/...`: the Santa Monica, Hollywood, Downtown and Chinatown hubs, the sewers, the Warrens, the temple). The brushes' contents (`CONTENTS_WATER`, `0x20`; `sim::contents::Water`) say what is in them, and the leaves' water data (`BspLeafWater`: the surface's height and material) what the surface is.

**The level** (Source's `CheckWater`; `Player::check_water`, `water_level()`): a point an inch above the feet in water is level 1, the middle of the hull (36 up) level 2, the eyes level 3. At level 1 the player wades: the footsteps sound of the water's surface material (`surfaceproperties.txt`'s `water`, `slime`, ... by the leaf water's texinfo) instead of the floor's. Landing in water at any level hurts nothing (`Player::land`; the original's `CheckFalling` likewise).

**Swimming** (from level 2; Source's `WaterMove` as the 2003 branch has it, with `vampire.dll`'s `sv_wateraccelerate` 10 and `sv_waterfriction` 1 (`0x1042cc90`, `0x1042cd20`); its own `WaterMove` is not read, so the 60 and the 0.8 below are Source's): the controls move along the view, forward by its pitch as well, so looking down and pressing forward dives; the jump key swims up at the run speed; with no key down the swimmer sinks at 60 units a second; the speed wanted is 0.8 of the run's (of the walk's walking); the water's friction takes the speed times `sv_friction` times `sv_waterfriction` each second; gravity does not apply and the jump does not launch. A swimmer touching the bottom stands on it between strokes. Not built: `sv_wateraccelerate`'s and the swim's own numbers from `vampire.dll`, the water jump out onto an edge (`CheckWaterJump`), the splash and the swimming animations, breathing (vampires need none).

## Ladders

No shipped map has a ladder entity (`func_ladder`, `func_useableladder`). Ladders are `func_brush` entities with `climbable` 1 (33, in `la_parkinggarage_1`, `hw_warrens_2`, `la_empire_1` and `_2`, `la_abandoned_building_1`, `la_museum_1`; 42 doors carry the key too) over ladder models and textures (`OBJECTS/SEWERLADDERA`, `TOOLS/TOOLSINVISIBLELADDER`). Climbing is not built.
