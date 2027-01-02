# The player's movement

How the player moves (`sim::Player::move`, one `UserCommand` a frame: forward and side, the view's yaw and pitch, jump, the sneak key, walk), after Source's `CGameMovement` as `vampire.dll` carries it, with Bloodlines' numbers where they are read. Falls and their damage are in [damage.md](damage.md#falls), the footsteps in [AUDIO.md](../AUDIO.md).

## On the ground and in the air

The speeds are the body's own animations' ([below](#speeds)). Friction and acceleration are `vampire.dll`'s: `sv_friction` 4, `sv_accelerate` 10, and `sv_stopspeed` **16**, not Source's 100 (`0x1042c8a0`). Under 100 no pace slower than 40 units a second could be reached: friction took more than acceleration gave. The air's small control is Source's (`sv_airaccelerate` 10 and the 30-unit air cap), stepping 18 units. The jump is `rules.txt`'s Jumping: `BaseJumpVelocity` 185 for as long as the button is held up to `JumpHoldTime` 0.2 s (`CheckJumpButton`, `0x101226b0`), the fall at three quarters of `sv_gravity` 800 (`JumpGravityMultiplier`). The Jumping feat's tables are not applied yet.

**On the ground** is `vampire.dll`'s `CategorizePosition` (`0x101257b0`, vtable slot `0x58` of `CGameMovement`; `Player::categorize_moving`), at the start and the end of each move. Rising faster than three quarters of `BaseJumpVelocity` (138.75), or at all on a ladder, the player is off the ground. Otherwise the hull is traced down from a little above the feet, by the air state: on the ground or falling outside a jump (state None) from 3 above to 9 below; rising in a jump faster than 50 from vz/25 above (at most 12) to 1 below; else from 6 above to 2 below. (The original's other cases never come about: one is for an air state that is never set, one for a flag `FullWalkMove` clears.) Starting in something, it is traced again from the feet. A floor (normal z 0.7 or more) is the ground, and out of deep water the player is set down on it where the trace stopped. So walking over a crest or down a slope keeps the ground up to 9 units below, where OpenBL's own trace had looked 2 units down and lost the ground for a move at bumps. Walking into a steep face (a kerb's bevel, a wall's foot steeper than the floor's 0.7) still turns the speed up it and leaves the ground for a move or two, as Source's `StepMove` keeps the slide's rise (`0x10121a93`); the footsteps take that into account ([AUDIO.md](../AUDIO.md#footsteps)). Teleports, shoves and followed paths look 2 units down only, and set nothing down.

## Speeds

The player walks, runs and creeps at its body's own pace, the way `vampire.dll` reads them. `CVampirePlayer` keeps three tables of eight entries each, a forward and a side speed for each of the eight ways the keys move. They are filled from the body model (`0x10350620`):

| Table | Activity | Scale (cvar, default) | Offsets |
|---|---|---|---|
| Walk | `ACT_WALK` | `sv_walkscale` 1.0 | `m_flWalkForwardSpeeds`, `m_flWalkSideSpeeds` |
| Run | `ACT_RUN` | `sv_runscale` 1.0, times the player's speed multiplier | `m_flRunForwardSpeeds`, `m_flRunSideSpeeds` |
| Sneak | `ACT_SNEAK` | `sv_sneakscale` 2.3, times the multiplier | `m_flSneakForwardSpeeds`, `m_flSneakSideSpeeds` |

The activity's sequence must be a move blend of nine columns (`move_yaw` −180 to 180, the last the first again). Entry *k* is column *k*: back, back-left, left, forward-left, forward, forward-right, right, back-right. Its speeds are that animation's root motion over its pass, times its fps over its frames less one: the forward speed along the facing, the side speed to its right. The largest of them all is the most any wish may be (`maxspeed`).

`client.dll`'s `CreateMove` (`0x10102a50`) turns the held keys into a column (its table at `0x102352c0`; `sim::PlayerPaces::column`). It sets the command's forward and side move to that column's speeds: the walk table while the walk key is held, the run table otherwise, the sneak table while crouched. So the player moves exactly as fast as the animation for that way steps.

| Male Brujah (armor 0) | Forward | Back | Left | Right | Forward-left |
|---|---|---|---|---|---|
| Walk (`move_and_ranged`) | 53.8 | 34.9 | 38.2 | 23.9 | 25.1 + 23.9 |
| Run (its own `runbrujah_pcidles`) | 188.5 | 205.5 | 208.0 | 208.0 | 147.6 + 142.0 |
| Sneak, × 2.3 | 65.3 | 63.1 | 69.9 | 68.5 | 52.9 + 38.7 |

The female walk is 39.9 forward and the female run 193.4 forward (but 126.6 back, its back run being slower).

**OpenBL** (`sim::read_paces`, `Player::update_paces`): the tables are read from the player's `model` (the body the program gives it) whenever it changes, and the ground move takes the column's speeds, scaled by how far a stick is pushed. `MoveSettings::walk_speed`, `run_speed` and `crouch_speed` become the forward speeds, for the body's walk and run choice and for swimming. Without a body model that has the three blends (the tests' bare player), the old single speeds remain (90 walking, 190 running, 70 crouched, 0.6 backing).

**The item in hand.** Before it looks a blend up, `0x10350620` runs `ACT_WALK`, `ACT_RUN` and `ACT_SNEAK` through the player's activity translation (slots `0x5dc`, `0x5f4`, `0x5e0`), so the paces are the wielded weapon's own animations': `ACT_WALK_CLAWS` with the claws, `ACT_RUN_GLOCK` with a pistol readied. OpenBL gives the player the same translation the body animates by (`sim::PaceActivities`, `Player::set_pace_activities`; the program's `game::player_weapon_activities` for the readied gun, the melee weapon in hand, or `item_w_unarmed` holstered), each tried in order until the model has a nine-column blend, the plain one last, and re-reads the tables when the item changes. On the male Brujah most weapons share the body's blends; the claws walk at 67.8 and run at 175.9 (unarmed: 53.8 and 188.5), and the guns' fastest way is 204.8 against 208.0.

The body's legs play at the body's speed over the ground speed of the way they step at that moment ([ANIMATION.md](../ANIMATION.md#sampling-a-sequence)). Walking forward at a walk that is 53.8 over 53.8: as authored. Before, the walk was 90 against the backward walk's 34.9, the first column, so it played 2.6 times too fast.

Not built:

- The player's speed multiplier on the run and sneak tables (the field at `+0x1488`; OpenBL's Celerity is its own).
- The flag that makes the run table the walk's (`+0x2544`).

Tested: `tests/test_sim.cpp`, "Player: walks, runs and creeps at its body's paces" and "Player: the item in hand's walk, run and sneak give the paces"; `tests/test_animation.cpp`, "a move blend's pace is the way it steps".

## Sneak mode

The sneak key is a toggle, not a hold (`CGameMovement::Duck`, `vampire.dll` `0x10126fd0`; `sim::Player::update_stance`). `client.dll` sends the key as a plain held button (`+duck`, `IN_DUCK`); the movement acts on its press only, the frame the button goes down.

- **Going down.** A press while standing starts the change: the eyes ease from 64 units above the feet to 28 over 0.4 s (`0x1044a2bc`; Source's `SimpleSpline`, 3x² − 2x³). At its end the player is in sneak mode: the hull 36 tall instead of 72, `FL_DUCKING` set. The sneaking pace, the body's `ACT_SNEAK` and `ACT_CROUCH`, the stealth tables, the quiet footsteps and Obfuscate's "crouching" all go by that flag, so they start 0.4 s after the press.
- **Standing up.** A press in sneak mode starts the change back, if the standing hull has room; without room the press is dropped (not remembered). The eyes ease up over 0.2 s (`0x10449198`), and the player stays in sneak mode until the end. Passing under something low meanwhile starts the 0.2 s over once clear.
- **A press while the stance changes is dropped.** Holding the key, or letting it go, does nothing.
- **In the air** there is no wait either way. Going down draws the legs up 18 units (half the hulls' difference, `FinishDuck` `0x10126cb0`); standing lets them down again, where there is room for it (`CanUnduck` `0x101265d0`, `FinishUnDuck` `0x101269e0`).
- **Jumping** does not leave sneak mode: the jump (`0x101226b0`) tests neither the flag nor the change.
- **Water.** Under water (level 3), or in water off the ground outside a jump (`m_VAirMovement` 0), the player stands at once where there is room, and the key does nothing.
- **Dead**, the player is stood up at once, room or not.
- **Held.** While the player is frozen (`+0x19f7`, set by `ImmobilizePlayer`, a bomb site and a computer's screen among others), the server drops the sneak, jump and attack buttons from the command (`0x10186201`, mask `0x807`), so the stance stays as it is. A key held down through the hold reads as a press when it ends, in the original too.
- **Kept.** Where the game sets a player up again (`0x1016ed3a`), one with `FL_DUCKING` gets the short hull back; whether a save's load or a level change calls it was not read. OpenBL's saves keep the stance, and a change under way. Over a level change (*OpenBL's* choice, since the original's was not read; the owner's wish, 2027-01-01) who leaves crouched, or going down, arrives crouched (`World::arrive`).

Nothing else changes the stance: the two `Finish` calls have no other caller, and no code clears the flag. The base player class's think before the move (`0x1016b130`) also flips `FL_DUCKING` on the key's press, with no change of hull or eyes, but the game's player class (`CHL2_Player`, `0x10350830`) replaces it without calling it, so it never runs.

*OpenBL's:* the program held the key to crouch, and the change was instant, until 2026-12-12.

## Along what is in the way

A move that meets something goes on along it, up to four times a frame, as Source's does (`CGameMovement::TryPlayerMove`, `vampire.dll` `0x10122cd0`; `sim::Player::slide`). Two rules of the original's decide whether a player rubbing along rubble or under a low rim gets on or stops dead. Both were read from the binaries:

- **What the move is clipped from.** Each time a part of the move covers any distance, the planes met so far are forgotten and the velocity to clip from becomes the current one (`0x10122f72`). Only the test against bouncing back uses the velocity the frame began with.
- **A box in front of a side at both ends misses it**, however near the side it ends (`CM_ClipBoxToBrush`, `engine.dll` `0x20030725`: `d1 > 0` and `d2 > 0`). One that crosses a side stops 1/32 unit short of it, and never behind where it began (the fraction's numerator is held at 0).

Until 2026-12-13 OpenBL clipped every bump from the velocity the frame began with, and used Quake 3's test, which takes an end within 1/32 unit of a side for a crossing. A box resting that near a face and moved along it then met the face again at once, every time, and stayed where it was.

That stopped the sneaking player on `sm_warehouse_1`'s way in: the tunnel's dirt ramp, over rubble and round a fallen toilet, under the rim of the broken vault into the station's ladies' room. Under that rim there is less than 48 units of room, so the passage needs sneak mode by the map's own data; a standing player stops at the rim in the original too (test: `tests/test_sim.cpp`, "Movement: sneaking up sm_warehouse_1's tunnel ramp into the station").

**A face the move already goes along.** The 1/32 unit kept before a side can be used up. A step nearly along a slanted face ends in front of it, so it counts as a miss, but nearer than 1/32: on the walkway outside the beach house (`sm_beachhouse_1`; the railing's clip brush is 7 degrees off the way along it) one frame took the gap from 0.031 to 0.00015 unit. Each slide along the face then ends a hair on either side of it by rounding, and one that ends behind it stops where it began. Four of those and the frame is over with no way made, the same each frame: a player holding forward stood still. *OpenBL's,* as in Quake 3's `PM_SlideMove`: a face met again whose direction the move already goes along (within 2.6 degrees) pushes the velocity one unit a second away from it. Nothing like it was found in the part of the original's `TryPlayerMove` and `ClipVelocity` (`0x10124120`) that was read; how it gets by there is not known (its sums are done in the processor's longer x87 numbers). Fixed 2026-12-31, the owner's report (test: `tests/test_sim.cpp`, "Movement: along sm_beachhouse_1's slanted railing, and into its vent under the open cover").

## Brush entities in the way

A brush entity blocks unless it is a volume: triggers, `func_illusionary`, the area portals, `func_particle`, `func_dustmotes`, `func_precipitation`, `func_ladder`, `func_monitor`, `func_occluder`, a `func_brush` with `Solidity` 1, a `func_rotating` with spawnflag 64, or one that is hidden (`World::start`). A `func_lod` (brushes meant to fade out at their `DisappearDist`) blocks: `CFunc_LOD::Spawn` (`vampire.dll` `0x10114ac0`) makes it `SOLID_BSP`, and only a `Solid` key that is not zero takes that back (its `KeyValue`, `0x10114bf0`, adds `FSOLID_NOT_SOLID`). The maps hold 363 of them in 31 maps, 355 with `Solid` 0: landings, steps and ledges, such as the landing over the steps by `sm_warehouse_1`'s platform. OpenBL had left them all open until 2026-12-13: the thug posted on that landing stood chest deep in it, and the player fell through it. *OpenBL's:* they are drawn at any distance.

**Turned ones.** The player's box stays upright however the brush entity is turned: the original turns the way of the move into the brush's space and keeps the box's sizes (`CM_TransformedBoxTrace`, `engine.dll` `0x20031940`). *OpenBL's:* exact, the box itself turned into that space, tested against the brush's sides and by its own six faces against the brush's bounds (`Collision::trace_turned`), as for turned props. Until 2026-12-31 the box about the turned box stood for it, up to half as large again: the cover of the vent by the beach house's washing machine, swung 120 degrees up and clear of the duct, held whoever crept in under it (the owner's report).

## Pushed

A `trigger_push` gives the player a base velocity for its next move ([triggers.md](triggers.md#pushes-trigger_push)): the flat part is added to the velocity for the walk or the fall and taken back out after (Source's `WalkMove` and `AirMove`, `vampire.dll` `0x101204f6`), and the upward part is added to the velocity times the step (`StartGravity`, `0x10123eab`). Climbing takes none; swimming adds all of it to its move and takes it out after. In water the push sets the velocity itself. Code: `Player::add_base_velocity`, `Player::move`.

## Between two steps

A `func_rotating` sent `SetSpeed` turns at that share of its `maxspeed`, the whole of it at most; under 0 it turns the other way (`0x100c0b40`). The temple's trap blades are sent 600, and turned 600 times too fast until 2027-01-01, so that they seemed to jump about.

Movers go by steps 1/66 s apart, the original's ticks. A frame drawn more or less often than that showed them moved with some frames and not with others, and the player standing on one with them: the cable car of `sp_observatory_2` jerked all the way up. *OpenBL's* (since 2027-01-01): after the steps of a frame, a door, a `func_movelinear`, a `func_rotating`, a `func_keyframed_mover` or a lift that is under way is brought on to where it is at the frame's own time (`Entity::glide` in `src/sim/movers.cpp`, called by `World`), its children and whoever stands on it with it. Its steps, its arrival and its outputs stay at the original's times. What goes by steps still does: triggers a brush enters are asked at its steps, and a brush hurts who is in its way at most 66 times a second.

The view, the weapon in hand and the player's body are placed before the world moves, so each is moved on by as much as the world then carried the player (`World::player_carried`).

Test: "between its steps it moves with every frame" in `tests/test_observatory.cpp`.

## Moving brushes

Doors, lifts, trains and fans are solid brush entities that move (their own motion, or a parent's carrying them: the blades of `hw_warrens_4`'s fan are three `func_brush`es parented to the `func_rotating` hub). As Source's pushers do (`SV_Push`, `SV_PushRotate`), each one that moved over a step moves the player by its own motion over that step if the player stands on it, or if it moved into the player (clear of it before, inside it now): the player keeps its place against it, so a lift carries them and a blade sweeps them along its face. Code: `World::push_characters`, after each step's thinks; `Player::ground_entity`. A player already inside it before it moved is left alone, so nothing carries a stuck player round.

The push is swept, past the brush and everything parented with it (`World::family`), and stops at anything else solid: nothing pushes the player into the world.

**Pinned** (the push held back, the player still inside the brush): *OpenBL's*, the player slips through. Their own moves pass that brush and its family until they are clear of it (`Player::pass_through`). So a player who drops onto the fan in `hw_warrens_4` lands on a blade, is carried round into the clip bar across the shaft, slips through and falls to the bottom, as footage of the original shows. A Source pusher held back stalls instead (a door going back, a fan stopping); what lets the original's player through there was not read.

Tested (`tests/test_sim.cpp`, "Pushers"): dropped onto that fan, the player is carried round, slips through and lands at the bottom of the shaft.

**NPCs** (since 2026-12-31). Source's push takes every solid entity the brush meets or that stands on it, characters alike. So a lift carries the NPCs on its floor (turned with it, if it turns), and a door moves the ones in its way aside, by its own motion over the step, swept with their own hull past the brush and its family. The world, a prop, another NPC or the player stops the push. *OpenBL's:* a push held by the floor or a low step is tried again 18 units up. Left alone are the dead, the hidden, those parented to something, those in a paired act (a feed, a stealth kill), rats, and one who was inside the brush before it moved. Code: `World::push_npcs`. Loose props are pushed too ([physics.md](physics.md)). Until then doors and lifts passed through NPCs.

**Not solid.** A `func_keyframed_mover` with spawnflag 1 stops nobody and pushes nobody (`CFuncKeyframedMover::Spawn`, `0x10223d73`: `FSOLID_NOT_SOLID`): the truck of `sp_giovanni_1`, the train of `hw_ash_sewer_1` (its two `func_brush`es are solid) and two of the taxi ride's buildings.

**Blocked.** Someone the brush cannot push clear blocks it: its `Entity::blocked` runs as they are pinned, as Source's pusher calls `Blocked`.

- **A door** (`func_door`, `func_door_rotating`), as a blocking begins, fires `OnBlockedClosing` while it closes and `OnBlockedOpening` otherwise, the one in its way the activator (`CBaseDoor::StartBlocked`, `vampire.dll` `0x100f1340`, by `m_toggle_state`).
- **A sliding door** with a `wait` of 0 or more that is closing goes back open (`CBaseDoor::Blocked`, `0x100f14b0`: not while opening, and only with a flag at `+0x654` that its constructor sets).
- **A swinging door** goes by a rule of its own (`CRotDoor::Blocked`, `0x100f3900`): opening or closing, whatever its `wait`, it turns back if who blocks it is ahead of it, that is nearer than it is, by the angle about its hinge, to where it is going. One behind it does not turn it. (Stuck at one angle for fifteen tries, the original's turns back anyway. OpenBL's passes through whom it cannot turn from, so it is never stuck.)
- **Doors of one name**: the others of its class and `targetname` with a `wait` of 0 or more go the way the blocked one now goes (`0x100f12a0` on), so both halves of a lift's doors open again. 24 names are shared in the shipped maps, 21 of them by doors with such a `wait`.
- **Damage** (`Entity::crush_damage`): a door's and a `func_rotating`'s `dmg`, a `func_movelinear`'s `blockdamage` (`0x100c0cd0`, `0x101174a0`), as crushing damage each step it moves on into them. In the shipped maps: 10 for `sm_junkyard_1`'s `car_stack_tipper`, 3 for the blades of `ch_fulab_1`, 1 for the observatory's telescope doors.
- **NPCs let a door be** whose opening was blocked: the original's for 5 or 20 seconds (`0x1027de00`, `0x1027dfb0`), *OpenBL's* for 5. *OpenBL's* too: the one who opened it does not turn it back, but is passed through; the original's NPC steps back and tries again.

The tutorial's warehouse lift relies on it: its doorway's halves close toward each other, and each one's `OnBlockedClosing` opens all four. OpenBL had no blocking until 2026-12-07 (`Door::blocked` in `src/sim/movers.cpp`, `World::push_characters`; tests in `tests/test_feeding.cpp` and `tests/test_sim.cpp`).

On all 101 maps, every door opened and shut with the NPCs where the maps put them, some ten doors meet an NPC at all.

Not built: NPCs kicking doors in.

## Water

23 of the 101 shipped maps have brushes of water, most of it too shallow to swim in (the hubs' puddles and gutters); the deep water a player can reach is mostly in the Warrens (`hw_warrens_1`, `_2`, `_3`, `_5`), `la_plaguebearer_sewer_1` and `sp_soc_3`. The brushes' contents (`CONTENTS_WATER`, `0x20`; `sim::contents::Water`) say what is in them, and the leaves' water data (`BspLeafWater`: the surface's height and material) what the surface is.

**The level** (Source's `CheckWater`; `Player::check_water`, `water_level()`): a point an inch above the feet in water is level 1, the middle of the hull (36 up) level 2, the eyes level 3. At level 1 the player wades: the footsteps sound of the water's surface material (`surfaceproperties.txt`'s `water`, `slime`, ... by the leaf water's texinfo) instead of the floor's. Landing in water at any level hurts nothing (`Player::land`; the original's `CheckFalling` likewise).

**Shadow brushes are no water** (since 2027-01-02, the owner's report). A brush of `tools/tools_shadow` (944 in 57 maps; it only casts a shadow in the bake) has water's bit `0x20` beside one of its own, `0x100`, which no brush of water has. OpenBL took it for water, and the player splashed walking along the edges of `hw_chinese_1`'s fallen gallery. The original asks the leaf's contents (`GetPointContents`), which hold no detail brush.

**Swimming** (from level 2; `vampire.dll`'s `WaterMove`, `0x101200c0`; `Player::swim`). The keys move along the view, forward by its pitch as well, so looking down and pressing forward dives. The speed wanted is 0.8 of the pace the keys give on the ground. The water takes the speed times `sv_friction` (4) each second, and the gain is `sv_accelerate`'s (10); `sv_waterfriction` and `sv_wateraccelerate` are registered and never read. No gravity. What is Bloodlines' own goes by the neck, a point half-way between the eyes and three quarters of the hull (59 up):

| The neck | No key down | Looking up and swimming on |
| --- | --- | --- |
| Under water | Rises, 40 a second wanted | Goes up |
| Under by less than 3 units | Floats still | Goes up |
| Out of the water | Settles back, 40 a second wanted | Goes on level, at most waist-high out: no swimming out into the air |

So a swimmer who lets go comes up and floats with the head out. The jump key (`CheckJumpButton`, `0x10122747`), off the bottom, gives the jump's own speed (185) upwards each move while it is held; on the bottom with the eyes out it is an ordinary jump. Under water (level 3) nothing is stood on.

*OpenBL's* (2027-01-02, the owner's report): out of the water the swimmer settles back with a key down too. The original only takes the upward part away, so whoever came up and swam on went along with the waist out of the water, as if floating. The pull is gentler the nearer the neck is to the surface, and there is none within 32 units of a shore along the way swum, where the swimmer climbs out.

**Out onto an edge** (`CheckWaterJump`, `0x1011fb50`; `Player::check_water_jump`): waist-deep, not sinking faster than 180 a second, moving (if at all) the way the view looks, with something solid on a line 24 units ahead from 8 above the hull's middle and nothing on one 64 above that, the player is pushed up at 260 and 50 a second into the edge, for up to two seconds or until out of the water (`WaterJump`, `0x1011ffe0`). The rise is kept while the waist is under and falls under half the gravity after. No key but the way forward is needed.

**The body** plays `swim` moving and `treadwater` still, and is never in the air in water of level 2 or more (`BodyAnimator`, [CAMERA.md](../CAMERA.md#the-players-body)).

**Sounds** (`0x10122590`; `Player::water_sound`): going into water, coming out of it, and once a second while the jump key swims up, one of `surfaces/wade/`'s four steps at the footsteps' volume. The strokes themselves are the wading steps ([AUDIO.md](../AUDIO.md#footsteps)).

*Until 2026-12-30* the swim was Source's: with no key down it sank at 60 a second, and the climb out asked for a floor past the edge. The body was taken for falling a quarter of a second after it left the bottom and stayed in the fall's pose for as long as it swam (the owner's report, from Prelude II's sewer).

Not built: water that flows (the contents `0x7c0000`, which none of the 101 shipped maps uses; the pipes' currents are `trigger_push`es, which set the velocity), breathing (vampires need none). Tested: `tests/test_sim.cpp`, "Player: water"; `tests/test_water.cpp`; `tests/test_player_view.cpp`, "Player body: sequences from movement".

### Splashes

`client.dll` makes them for each character each frame (`0x10099630`; `game::WaterSplashes`):

- **Falling in** from dry, faster than 200 units a second down: *OpenBL's:* seven of the small splashes below, one where the feet went in and six in a ring 22 units round it. The original starts `waterbigsplash_emitter`, four bursts of blue drops thrown towards the map's east whichever way the fall went, and starts it too high or too low by the height of the feet in the map, so hardly anyone has seen it ([ORIGINAL_ISSUES.md](../ORIGINAL_ISSUES.md)). Put at the surface it looked wrong and was dropped.
- **Wading or swimming with the eyes out** (levels 1 and 2), 50 units a second or faster over the ground: `watersplash_emitter` each 0.05 s less 0.000078 s for each unit of speed, where the feet were 0.035 s ago, 0 to 8 units over the surface.

The surface is found by halving, up to 1024 units above the feet. *OpenBL's:* NPCs further than 1500 units from the eye make none.

## Ladders

Ladders are brushes of `CONTENTS_LADDER` (`0x20000000`; `sim::contents::Ladder`), solid besides as grates (`0x38000008`) or windows (`0x30000002`): 40 shipped maps have them, from `sp_tutorial_1`'s three and `sm_hub_1`'s seven to `la_parkinggarage_1`'s 82 (the ladder models and `TOOLS/TOOLSINVISIBLELADDER` over them). There is no ladder entity (`func_ladder`, `func_useableladder`); the `func_brush`es with `climbable` 1 (33, hidden until scripts show them: `grate1_climb`, `Invis_Step`, `vent_ladder`) are ladder brushes a script turns on.

**Climbing** (`vampire.dll`'s `CGameMovement::LadderMove`, `0x10123540`, Source's with Bloodlines' speeds; `Player::ladder_move`, `on_ladder()`): each move the player's hull is traced two units the way the controls push along the view (or, once on a ladder, the way into its face, `m_vecLadderNormal`); a ladder brush hit takes the controls, its face's normal kept. Forward and back give `rules.txt`'s `LadderClimbSpeedVertical` (100 units a second; read at `0x101e68f9`, whose defaults, 150 and 75, the shipped file overrides) along the view's forward, and left and right its `LadderClimbSpeedHorizontal` (50) along the view's right. The forward is the view's own, pitch and all (`AngleVectors` of the view angles, `0x10127552`), so **the view picks the way**: the velocity is split at the face, the part into the face turned up the face (`perp` = up × normal, the climb direction = normal × perp) and the rest kept. Pushing forward climbs looking level (100 a second), faster looking up (141 at 45 degrees up), stops at 45 degrees down and descends looking further down; back does the opposite. *OpenBL's:* forward and back always go at the full 100, the way the original's fold gives; near 45 degrees down, where the original crawls (12 a second at 50 degrees) and turns about with a twitch of the mouse, OpenBL keeps the way already taken while the fold's own speed is within a quarter of the full one (about 35 to 55 degrees down on an upright ladder), and takes the original's way when the key is pressed afresh there. *OpenBL's:* the side keys stop at the ladder's edge: a point a hand's width (8 units) beyond the hull's leading side must still be before the ladder brush (at the feet or at the head). The brushes are their ladder models widened by half the hull each side (`hw_warrens_4`'s shaft: rungs 32 wide, brush 64), so the body stays over the rungs, and on a ladder no wider than the hull it does not slide at all. The original keeps the climber on while any of the hull touches the brush, so sliding sideways carries the body up to half its width past the edge, hanging beside the rungs, and then drops it (`hw_warrens_4`'s shaft ladder is a brush 64 wide); its first person shows only the drop. Standing on solid (the map's contents one unit under the feet are solid and nothing else, `0x1012376f`) and pushing away, another 100 away from the face lets go at the foot. No key: the climber hangs. Jump leaps off at 270 along the face's normal, into the air state Falling. Gravity does not apply on a ladder. The climber steps onto the top as the trace stops finding the ladder and the floor takes over. **Empty hands:** getting on puts the weapon in hand away (it is kept in `m_hLastLadderItem`, `+0x1dfc`, and the player switches to `item_w_unarmed`, `0x101236fc`); leaving the ladder by the leap or otherwise takes it back (`0x10183330`, from `0x10123818` and `0x101276ba`). The body plays `ladder_up` or `ladder_down` by the way it moves, holding the cycle when hanging (`BodyAnimator`), however long it hangs (off the ground, but not in the air). *OpenBL's:* the view stays as it was getting on, a melee weapon's third person too, and `togglecamera` switches it on the ladder as with empty hands anywhere (in the original the switch to `item_w_unarmed` ends a melee weapon's third person; the footage climbs in first person); in third person the body faces into the ladder's face whichever way the view turns. Footage of the original (a shaft, looking down while descending and up at the grate while climbing) agrees. *OpenBL's:* the speeds are the shipped `rules.txt`'s, not read from the file (as for the jump); the leap waits for the jump key to be pressed again, where the original leaps whenever it is held (holding jump onto a ladder would throw the player straight off). OpenBL had climbed at 200 both ways, and its viewer had passed the camera's pitch (up positive) where the movement takes Source's (down positive), turning the view's choice upside down (and with it the swim's dive, and what the view aims at above or below: using, carrying, feeding, stealth kills, disciplines; loaded original saves' pitch too). On the rungs the player steps as the original does, only while moving ([AUDIO.md](../AUDIO.md#footsteps)).

**The crypt's trap grates** (`sp_giovanni_4`; *OpenBL's*, 2027-01-02, the owner's report). The grates over the pits fall open under the player and hang down. The map marks the doors `climbable`, and makes their brush, a strip 6 units deep along the hinge, a ladder; the bars that hang from it are `func_brush`es that are neither, so as far as the code was read the original's player cannot climb them (`OnLadder`, `0x101234d0`: ladder contents, or a climbable surface, which no shipped one is). A brush whose parent is marked `climbable` 1 is climbed here (`World::climbs`): no other map has one. Test: "a grate fallen open hangs as one" in `tests/test_sim.cpp`.

## NPCs start on the floor

The maps do not place NPCs on the floor. Of the 1,383 characters the shipped maps have, nearly 1,100 stand half a unit or more above it: 420 by 6 to 12 units (Santa Monica's street people are 9 up, at -103 over a street at -112), 109 by 12 to 24, and 15 by more, up to 41 (the surfers' bodies on the beach of `sm_pier_1`). Drawn where the map has them, they floated over their shadows until they first walked.

**The original** (`vampire.dll` `0x10273ae0`, what an NPC does once as it starts): an NPC that walks (not move type fly, no flying capability) and has not spawnflag 4 is given the floor under it: `CAI_MoveProbe::FloorPoint`, a flat box of the hull's width swept 256 units down (mask `0x202400b`), from a step higher if it starts in something; found nothing, the console has "NPC %s stuck in wall--level design error". One with spawnflag 4 ("fall to ground") is taken off the ground instead and falls as anything does. 1,446 of the maps' 1,479 `npc_V*` entities (the cameras among them) have that flag, so nearly all of them simply fall the few units as the map starts.

**OpenBL** (`sim::Npc::activate`, `Npc::floor_under`): as an NPC starts (the map's, or one a maker spawns) the same flat box is swept down from its feet, through what NPCs stand on (the world, brush entities, props; not each other), and the NPC is put where it stops:

- With spawnflag 4, as far as there is a floor (4,096 units), and **not if it starts in something solid**: such an NPC does not fall in the original either. Those are the seated and the lying, in their furniture (Mercurio on his sofa, Heather on her gurney, the patrons of Vesuvius, the theatre's audience), and they stay as the map has them.
- Without it (33 NPCs), 256 units, from a step (18 units) higher if it starts in something.
- Not the classes that are no characters (cameras, payphones, newscasters), nor `npc_VManBat`, nor one with a parent.

**Where OpenBL differs**: there is no fall. An NPC is on the floor from the first frame, where the original's comes down over the first moments of the map (under the loading fade). The box is the human hull's width (26 units; 8 for rats and the prone), not each model's own.

A saved game keeps where each NPC stands (`settled` in its state); loading one saved before this change brings down the NPCs that had not moved.

Tested (`tests/test_sim.cpp`, "NPCs: stood on the floor as the map starts"): Santa Monica's 35 NPCs, each with nothing under it afterwards, and Mercurio left on his sofa.
