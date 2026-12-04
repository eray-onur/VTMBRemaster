# Props that move

`prop_physics` entities as rigid bodies: they fall, tumble, stack and come to rest against the map, the static props and each other, and sleep while they lie still. 1,353 stand in 65 of the Steam maps (crates, barrels, chairs, bottles, boxes). Code: `sim::PhysicsProps` (`World::physics()`), made by `World::load_prop_collision`, stepped in `World::advance`; the entity's inputs in `sim::PhysicsProp` (`src/sim/props.cpp`). Tests: `tests/test_physics.cpp`.

The original's physics is **Ipion** (IVP), in `Bin/vphysics.dll`, under Source's `IPhysics` interfaces. Ipion's own solver (how contacts, friction and stacks are solved, and when a body counts as at rest) is compiled in without names or strings and was not read. So the split is: everything the game and its data decide is the original's; the solver is OpenBL's (position-based dynamics, as the ragdolls': [melee.md](melee.md#ragdolls)), and documented as such below.

## From the original

**Made asleep or awake.** `CPhysicsProp`'s CreateVPhysics (`vampire.dll` `0x10191510`) calls Source's `VPhysicsInitNormal` (`0x100a5ea0`) with `createAsleep` = spawnflag 1. That makes the body (`PhysModelCreate`), sets the move type to VPhysics (7), and wakes it unless it is to start asleep. Ipion makes bodies asleep, so only that wake starts them moving. So:

| Spawnflag | Count | Meaning |
|---|---|---|
| 1 | 645 | Starts asleep: still until something wakes it |
| 2 | 39 | Takes no physics damage (not built) |
| 4 | 382 | Debris: does not collide with the player or NPCs (not built: the player and NPCs do not touch props yet) |
| 8 | 53 | Motion disabled: never moves until `EnableMotion` |

Every other prop is awake from the first tick and falls or settles during the map's first moments, as in the original. Props the mappers left in the air fall: the theatre chairs heaped over the stalls of `hw_chinese_1`, a speaker there, the gurneys stacked three high in `la_hospital_1`. In all, 132 of the 1,351 bodies move more than 4 units as their maps start.

**Mass.** The `.phy`'s solids' masses (their sum), or the entity's `override_mass` when it is above 0; then clamped to 0.5–1,000,000 kg, as CreateVPhysics clamps it (`0x10191602`, there after a mass scale no shipped prop sets).

**Material.** The `.phy`'s first solid's `surfaceprop` names a surface in `scripts/surfaceproperties.txt`; its `friction` and `elasticity` are the body's (most solids 0.8 friction; elasticity 0.2 to 1). What a body touches gives its own: the brush's or displacement's material, another body's, or `default` for a static prop.

**Damping.** The `.phy`'s `damping` and `rotdamping`, of the speed and the turning each second (0 on nearly every prop).

**Gravity** 800 units/s² (`sv_gravity`, which `vphysics` takes); `phys_pushscale` and `phys_timescale` 1.

**`phys_rolling_drag`** (default 1) is read in the collision handler (`0x10030312`) and calls a function that is empty in this build (`0x10158550`): it does nothing in Bloodlines.

**Inputs** the maps send: `Wake`, `Sleep`, `EnableMotion`, `DisableMotion` (and the common ones: `ScriptUnhide` on 139 props, `FadeOutKill`, `Kill`). Not built: `Break` (2), `SetDebris` (1).

**Constraints.** 190 constraint entities hold props (`phys_ballsocket` 82: the lanterns of `ch_dragon_1` on their hooks; `phys_constraint` 77: the fish market's shelves welded to their supports; `phys_hinge` 31). They are not built; a prop named as `attach1` or `attach2` of any `phys_*` entity is held as the map places it until they are (`Body::held`).

## OpenBL's solver

Each prop is one rigid body: its mass centre, turn, velocity and spin, an inertia of its hull's box. It moves its entity by the entity's motion, so it is drawn, lit and traced where it lies like any moved entity.

**Collision points.** Up to 32 points of its `.phy` hull: the corners first, then the middles of its faces and edges, the farthest apart each time. The middles matter: two boxes turned against each other on a stack meet edge to edge, with no corner of either in the other (Zhao's boxes in `ch_zhaos_1`).

**Stepping.** 60 ticks a second of 4 substeps. Every body awake is moved under gravity, then each of its points is traced from where it was last outside everything to where it is now (World traces: the map, its brush entities in their poses, the static props and the other props); a point that went in is pushed back out along the surface, and friction takes back its slide along it by at most the push times the two frictions multiplied (Coulomb's). Velocities are then what the positions did. Then the bounce: a contact that closed faster than twice gravity's pull in a substep leaves at the two elasticities multiplied times that speed.

- **Two bodies** share a push by their masses and turns, so a blow carries over (the one struck wakes, unless the push is under 0.1 units: a body settling on one asleep leaves it asleep). Each contact is solved once: a body awake pushes its own points out of others, and only the points of bodies asleep or frozen are pushed out of an awake one by it.
- **Resting.** Traces stop a hair short of a surface, so a corner at rest touches it only now and then. Within 0.25 units of the surface it last touched, friction still holds it, against the load gravity puts on it.
- **Overlaps the map makes.** A point that begins deep in something (a chair's leg in the hull of the table it is pushed under) keeps out of the map's brushes alone until it comes out. An overlap already there is eased out at no more than 60 units/s and adds no speed (pushed out at once, a prop set into another was flung). Two props placed deep in each other (a morgue tray in its bracket, two jars on one pedestal) do not collide with each other at all.
- **Rolling resistance:** while it touches something, its spin is slowed by 1.5 a second, so a barrel set rolling stops.
- **Sleep:** a body whose points have all stayed within 1.5 units of where they were for half a second sleeps; something that strikes it, `Wake`, or a push wakes it.
- No faster than 4,000 units/s. A body fallen 512 units below the map's bounds stops.

**Saved games** keep each body's sleep, frozen state and velocities (`physics` in the world's state); where it lies is its entity's motion. A save from before props moved has them as their maps place them.

Tested: a barrel thrown up lands on the floor and sleeps, a push on a frozen one does nothing, save and load; a prop starting asleep and woken; and every map: all its props at rest after 8 s, none moved more than 400 units or through the map's brushes.

## The physics hand

The player takes hold of props with use, carries them in front of the eyes, lets go with use again and throws them with attack. In `vampire.dll` it is a version of Source's early gravity gun (`CWeaponGravityGun`, `CGravControllerPoint`, `CGravityPellet`, its `physgun_*` sounds): Troika gave it `rules.txt`'s `Physics_Hand` and the Masquerade's bookkeeping. Code: `PhysicsProps::grab`, `drop`, `throw_carried`, `hold` (`openbl/sim/physics.hpp`); `sim::PhysicsProp::use`; `World::use` (use while carrying lets go); the viewer's attack. Tests: `tests/test_physics.cpp`, "Physics hand".

**`Physics_Hand`** (`rules.txt`, read at `0x101e6d1d`; `sim::PhysicsHandRules`). The designers' comments in the file say what each value is for:

| Key | Value | Meaning |
|---|---|---|
| `Hand_Min_Distance` | 0 | The nearest a thing is held from the eyes |
| `Hand_Initial_Distance` | 64 | How far away something can be taken hold of |
| `Hand_Hold_Distance` | 12 | How much farther it is kept hold of ("added to initial distance") |
| `Hand_Damping` | 500 | "Rotational damping applied" |

Then a row for each Strength, `Strength_1` to `Strength_10`:

| Strength | `mass` (kg it lifts) | `force` (N) | `encumbranceMod` |
|---|---|---|---|
| 1 | 18 | 17,640 | 50 |
| 2 | 45 | 44,453 | 60 |
| 3 | 113 | 111,132 | 70 |
| 4 | 181 | 177,811 | 80 |
| 5 | 294 | 288,933 | 90 |
| 6 | 362 | 355,612 | 100 |
| 7 | 408 | 400,065 | 110 |
| 8, 9, 10 | 453, 544, 680 | | 120, 130, 140 |

Every row has `vel` 1000 ("scalar applied to thrown objects"), `torque` 100 ("not currently used") and `glueradius` 128. The reader takes `mass`, `vel`, `torque`, `glueradius` and `encumbranceMod` as whole numbers (Strength 2's "45.36" is 45) and `force` as a number. The row is the player's **Strength** (stat 1 of the attributes, its current value, so Potence and Blood Buff raise it: the helper at `0x101e8640` reads it and passes it, less one, to the table's accessors at `0x101e8960`–`0x101e8a40`).

**The stray quote.** The file writes `Hand_Damping"` with a quote too many, just before `Strength_1`. Read as written, it throws the next lines' quotes out of pairing and `Strength_1` is lost. OpenBL removes it before reading, as the Unofficial Patch's copy of `rules.txt` does. How vanilla's parser takes the line was not read (it may lose more than `Strength_1`).

**Taking hold** (use; `0x1014d7c0`). Use on a `prop_physics` takes hold of it where the eyes meet it, if it is not frozen, lies within `Hand_Initial_Distance` of the eyes (to its hull) and weighs no more than the Strength row's `mass`. The HUD shows `hud/Context_Icons/PhysicsHand` (context icon 9) over what can be taken and `hud/PhysicsHand_Closed` while carrying (both are precached together, `0x1014a040`). Nothing glows (the footage of the barrel in Santa Monica shows the icon, not a highlight).

**Holding.** Each substep the point held is pulled towards the point at its distance in front of the eyes (taken as it was at the grab, at least `Hand_Min_Distance`, at most `Hand_Initial_Distance`), the change in its speed limited by the row's `force` over the mass, gravity given back. Its turning is damped. Pulled farther than `Hand_Initial_Distance` + `Hand_Hold_Distance` from the eyes (held back by a wall, walked away from), it is let go. The player's own traces pass through what they carry. *OpenBL's:* the pull closes the gap over 0.08 s and the turning is damped 10 a second; the original's controller (Source's physgun `CGravControllerPoint` with these values) was not read in detail, nor how it uses `Hand_Damping`.

**Carrying slows the player:** their speed is divided by the mass over the row's `encumbranceMod` ("mass of object divided by this encumbranceMod == divisor to player velocity", a 100 kg trash can halving it at 50); never sped up (OpenBL takes the divisor as at least 1).

**Throwing** (attack; `0x1014dd50`). The speed is the row's `vel` × 0.01 ÷ the mass, at most 40 for a body under 10 kg and 100 from there, times 18, along the view, plus the player's own velocity: with `vel` 1000 a 3 kg bin leaves at 60 units/s, a 1 kg bottle at 180, anything under 0.25 kg at 720. The original also gives an angular impulse of the mass × 6, which is not applied.

**The Masquerade.** Taking hold works out three levels from the weight in pounds (the mass × 2.2) by `rules_tables.txt`'s tables: the highest level whose value it reaches.

| Table | Level 1 | 2 | 3 | 4 | 5 | Act |
|---|---|---|---|---|---|---|
| `Physics_Lift_Supernatural_Value` | 300 lb | 975 | 1,650 | 2,325 | 3,000 | supernatural, once it is raised 20 units above its lowest (`debug_physics_lift_height` 20) |
| `Physics_Drag_Supernatural_Value` | 975 | 1,650 | 2,325 | 3,000 | 4,500 | supernatural, once moved 64 units from where it was taken (`debug_physics_drag_dist` 64) |
| `Physics_Throw_Criminal_Value` | 10 | 82.5 | 155 | 227.5 | 300 | criminal, thrown at a speed (before the × 18) of 20 or more (`debug_physics_throw_velocity` 20) |

So lifting is supernatural from 136 kg (300 lb: Strength 4 lifts up to 181), dragging from 442 kg (Strength 9 and 10), and a throw would be a crime only for something under half a kilogram (fast enough) yet over 4.5 kg (heavy enough): with these rows, no throw is a crime. The acts go to `World::supernatural_act` and `criminal_act` named `PhysicsLift`, `PhysicsDrag` and `PhysicsThrow` with the model ([reactions.md](reactions.md)).

## Pushing

Walking into a physics prop shoves it the way the player goes, at their speed (at least their walk), less for one heavier than 85 kg (by 85 over its mass). *OpenBL's:* the original's player pushes with Ipion's shadow object, not read. Tested: the street's other trash bin walked into moves 39 units in 0.6 s.

## Not built

- NPCs against props, and the debris flag (props that do not collide with the player or NPCs).
- The momentum throw (`PhysicsMomentumThrow`, `0x1014d140`: what is carried flung by the player's own movement).
- Blows, bullets and explosions pushing them (`env_physexplosion`, 60 in the maps); damage and breaking (`health`, `OnBreak`, the `.phy` break blocks' gibs).
- `func_physbox` (181), `phys_convert` (54), `prop_ragdoll` (38), the constraints.
- Impact and scrape sounds.
- Ipion's own drag (an air density and each object's drag coefficient) and its contact solver.
