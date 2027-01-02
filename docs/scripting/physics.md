# Props that move

`prop_physics` entities as rigid bodies: they fall, tumble, stack and come to rest against the map, the static props and each other, and sleep while they lie still; blows, shots and blasts push them, and those with health break into their gibs. 1,353 stand in 65 of the Steam maps (crates, barrels, chairs, bottles, boxes). Code: `sim::PhysicsProps` (`World::physics()`), made by `World::load_prop_collision`, stepped in `World::advance`; the entity's inputs in `sim::PhysicsProp` (`src/sim/props.cpp`). Tests: `tests/test_physics.cpp`.

The original's physics is **Ipion** (IVP), in `Bin/vphysics.dll`, under Source's `IPhysics` interfaces. Ipion's own solver (how contacts, friction and stacks are solved, and when a body counts as at rest) is compiled in without names or strings and was not read. So the split is: everything the game and its data decide is the original's; the solver is OpenBL's (position-based dynamics, as the ragdolls': [melee.md](melee.md#ragdolls)), and documented as such below.

## From the original

**Made asleep or awake.** `CPhysicsProp`'s CreateVPhysics (`vampire.dll` `0x10191510`) calls Source's `VPhysicsInitNormal` (`0x100a5ea0`) with `createAsleep` = spawnflag 1. That makes the body (`PhysModelCreate`), sets the move type to VPhysics (7), and wakes it unless it is to start asleep. Ipion makes bodies asleep, so only that wake starts them moving. So:

| Spawnflag | Count | Meaning |
|---|---|---|
| 1 | 645 | Starts asleep: still until something wakes it |
| 2 | 39 | Causes impact damage ([below](#impact-damage)) |
| 4 | 382 | Debris (see [below](#debris)) |
| 8 | 53 | Nothing to the player's world: CPhysicsProp's Spawn (`0x10191450`) only withholds an `AddFlag2(2)`, which only Source's unused gravity gun reads (`0x10411175`). (OpenBL first took it for Source's "motion disabled" and froze these props.) |

Every other prop is awake from the first tick and falls or settles during the map's first moments, as in the original. Props the mappers left in the air fall: the theatre chairs heaped over the stalls of `hw_chinese_1`, a speaker there, the gurneys stacked three high in `la_hospital_1`. In all, 132 of the 1,351 bodies move more than 4 units as their maps start.

**Mass.** The `.phy`'s solids' masses (their sum), or the entity's `override_mass` when it is above 0; then clamped to 0.5–1,000,000 kg. The original's CreateVPhysics (`0x10191602`) clamps only the product with a mass scale, which no shipped prop sets, and takes `override_mass` after that as it is; the shipped ones are 5 to 10,000.

**Material.** The `.phy`'s first solid's `surfaceprop` names a surface in `scripts/surfaceproperties.txt`; its `friction` and `elasticity` are the body's (most solids 0.8 friction; elasticity 0.2 to 1). What a body touches gives its own: the brush's or displacement's material, another body's, or `default` for a static prop.

**Damping.** The `.phy`'s `damping` and `rotdamping`, of the speed and the turning each second (0 on nearly every prop).

**Gravity** 800 units/s² (`sv_gravity`, which `vphysics` takes); `phys_pushscale` and `phys_timescale` 1.

**`phys_rolling_drag`** (default 1) is read in the collision handler (`0x10030312`) and calls a function that is empty in this build (`0x10158550`): it does nothing in Bloodlines.

**Inputs** the maps send: `Wake`, `Sleep`, `EnableMotion`, `DisableMotion`, `Break` (2), `SetDebris` (1), `FadeOutKill` (and the common ones: `ScriptUnhide` on 139 props, `Kill`); the breakable prop's `SetHealth`, `AddHealth` and `RemoveHealth` too ([Breaking](#breaking)).

**Constraints.** 190 constraint entities hold props ([Constraints](#constraints)): `phys_ballsocket` 82 (the lanterns of `ch_dragon_1` and `ch_lotus_1` on their hooks), `phys_constraint` 77 (the fish market's shelves welded to their supports), `phys_hinge` 31 (`sp_soc_1`'s shutters). A prop named by a `phys_*` entity that is not built is held as the map places it (`Body::held`); none of the maps' is now.

## OpenBL's solver

Each prop is one rigid body: its mass centre, turn, velocity and spin, an inertia of its hull's box. It moves its entity by the entity's motion, so it is drawn, lit and traced where it lies like any moved entity.

**Collision points.** Up to 32 points of its `.phy` hull: the corners first, then the middles of its faces and edges, the farthest apart each time. A round one (a barrel, a pipe) gets the rest of its corners too, those more than a unit from one taken, up to 64 in all: lying on its side it sank in between the 32 (until 2027-01-01). The middles matter: two boxes turned against each other on a stack meet edge to edge, with no corner of either in the other (Zhao's boxes in `ch_zhaos_1`).

**Stepping.** 60 ticks a second of 4 substeps. Every body awake is moved under gravity, then each of its points is traced from where it was last outside everything to where it is now (World traces: the map, its brush entities in their poses, the static props and the other props); a point that went in is pushed back out along the surface, and friction takes back its slide along it by at most the push times the two frictions multiplied (Coulomb's). Velocities are then what the positions did. Then the bounce: a contact that closed faster than twice gravity's pull in a substep leaves at the two elasticities multiplied times that speed.

- **Two bodies** share a push by their masses and turns, so a blow carries over (the one struck wakes, unless the push is under 0.1 units: a body settling on one asleep leaves it asleep). Each contact is solved once: a body awake pushes its own points out of others, and only the points of bodies asleep or frozen are pushed out of an awake one by it.
- <a id="edges"></a>**Edges.** Points alone do not find an edge that comes in between them: the nose of a step under a rifle, a table's rim under a plank. Such a body sank in until one of its points touched (until 2027-01-01; of 43 weapons dropped on `ch_temple_1`'s long stairs 18 ended up half a unit to 3.7 units deep). So after its points, each body's hull is cut against the edges near it of what stands still: the map's brushes, its brush entities, the static props (`World::solid_edges`, `Collision::cut_group`, `PhysicsProps::collide_edges`). An edge in it by more than 0.05 units pushes it out the way it came, in the directions between the edge's own two faces, with the materials' friction and bounce as at a point. Not done: the edges of other loose things, and displacements. An edge that lies in a prop where the map itself places it is left alone until the prop has come out of it, as the points are (`Body::edges_from_start`; a barrel in `sm_junkyard_1` set off wandering otherwise).
- **Resting.** Traces stop a hair short of a surface, so a corner at rest touches it only now and then. Within 0.25 units of the surface it last touched, friction still holds it, against the load gravity puts on it.
- **Overlaps the map makes.** A point that begins deep in something (a chair's leg in the hull of the table it is pushed under) keeps out of the map's brushes alone until it comes out. An overlap already there is eased out at no more than 60 units/s and adds no speed (pushed out at once, a prop set into another was flung), except for a body a constraint holds ([Constraints](#constraints)). Two props placed deep in each other (a morgue tray in its bracket, two jars on one pedestal) do not collide with each other at all.
- **Rolling resistance:** while it touches something, its spin is slowed by 1.5 a second, so a barrel set rolling stops.
- **Sleep:** a body whose points have all stayed within 1.5 units of where they were for half a second sleeps; something that strikes it, `Wake`, or a push wakes it.
- **What it lies on going away wakes it** (`Body::rests`, `PhysicsProps::wake_unheld`). A body keeps what it touched as it came to rest (characters, props, brush entities) and where each was from it. Each tick, one asleep wakes if any of those has left its place by 4 units, has gone, is hidden, has died or stands at another height (the player crouching). For another loose thing that only moved it does so twice in a row, until it has slept five seconds: `la_hospital_1` places its morgue trays through one another, and they creep and would rouse each other on and on. Without this a dead creature's pieces hung in the air: they are made 100 units over its feet (the `offset` in `models/gibs/hgibs.phy`), came down on the head of whoever stood beside it, slept there, and stayed where they were as that one walked off. A body the map made asleep has touched nothing yet: it is given what it lies on when that is removed (`note_riders`), so a box set asleep on a crate falls as the crate breaks. Not when that only moves: `ch_fishmarket_1`'s shelves, asleep on props that settle as the map starts, would come down. What Ipion does there was not read. In a save from before this, what was made while the map ran (dropped, broken off) is woken as the game is loaded and settles again.
- No faster than 4,000 units/s. A body fallen 512 units below the map's bounds stops.
- **A frame at a time.** The game steps the physics as `PhysFrame` (`vampire.dll` `0x1002ea90`) steps the original's: a frame longer than a second steps none (its console says "Reset physics clock"), any other a tenth of a second at most (`PhysicsProps::set_frame_limited`, which the game turns on). Slow frames slow the physics down rather than owing more ticks each frame than the last. Tests step all they ask for.
- **Drawn between ticks** (OpenBL's). Drawn where each tick leaves it, a body stands still on the frames no tick falls on and jumps on the others: at 144 frames a second, 84 frames in 144 have no tick. So each tick records where it took each body it stepped from and to (`Body::tick_from`, `tick_to`), and a body is drawn between the two by how far the time not yet stepped is into the next tick, turning about its mass centre (`PhysicsProps::drawn_motion`, `World::drawn_transform`). That draws it a tick (1/60 s) behind where it is. The original's client also draws what moves behind, by 0.1 s, between the server's updates (`engine.dll`'s `cl_interp`, "Interpolate object positions starting this many seconds in past", default 0.1). A body that tick did not step, or that something else has moved since (a teleport, a load), is drawn where it is; a lift carries both places with it (`push_by_brush`). Only drawing uses it: traces, scripts and saves go by where the body is. Over 72 frames at 144 a second of `hw_ash_sewer_1`'s wall blown in, the pieces stood still on 40 frames before and moved on every frame after.
- **Cost** (OpenBL's). Each substep, the entities are read once (`World::begin_trace_focus`). Each body's traces then look only at what is near where its points went (`World::focus_traces`): the brush entities, props and characters, and the map's own brushes, displacement pieces and static props' hulls, gathered once for the body's 32 traces (`Collision::focus`). A body with nothing at all in that box is not traced point by point, unless a displacement or a character is near (a box test does not find itself in those). Elsewhere, the map's traces skip a leaf's brushes their box misses by each brush's bounds, find displacements by a grid, and trace a point against a triangle by where it crosses its plane; shapes are read once a model; a new body is placed against what is near it. With 57 bodies awake (`sm_junkyard_1`'s crates burst under the car) a tick takes 8 to 11 ms, and the frame they burst in 11 ms (it was 150 ms and more, and slow frames owed ever more ticks).

**Saved games** keep each body's sleep, frozen state and velocities (`physics` in the world's state); where it lies is its entity's motion. A save from before props moved has them as their maps place them.

Tested: a barrel thrown up lands on the floor and sleeps, a push on a frozen one does nothing, save and load; a prop starting asleep and woken; and every map: all its props at rest after 12 s, none moved more than 400 units or through the map's brushes.

## Items

What is dropped is a rigid body as the props are: it falls, tumbles down stairs, comes to rest on whatever is there, and can be shot or blown about.

**From the original** (`vampire.dll`):
- Every item and weapon is a body: `CBaseCombatWeapon::Spawn` (`0x10250ce0`) calls `FallInit` (`0x1024f840`), which makes one from its `.phy` (`VPhysicsInitNormal`), awake, and then puts it in collision group 1, debris (`0x100aaa40`): people and other debris pass through it.
- **The player's drop** (`OnDrop`, `0x10252910`) is thrown the way the player looks at a random 64 to 128 units a second. **A dead NPC's** falls from 35 units over its origin (`0x10497c78`), at no speed.
- Either turns at 200 degrees a second about each axis (`Drop`, `0x10252a90`).
- How far one skids is its material's: blades have a friction of 0.1 and a bounce of 1, guns and clubs 0.8 and 0.2 to 0.5. On a level floor a knife goes some 95 units, a shotgun 35; down a flight of stairs a blade goes farther.

**In OpenBL.** `World::drop_item` makes the item (the inventory's Drop, an NPC's weapon, a gun whose rounds were taken and that stays); `World::add_prop_collision` gives it its body.

*OpenBL's:*
- The player's starts 35 units over the feet too, or lower under a low ceiling. Where its length would begin in a wall it is turned about, or set on end.
- **The map's own items stay where the map has them**, and have no body. In the original they are awake and settle as the map starts. Of 84 looked at, 8 would fall 30 units or more with OpenBL's solver, Gimble's key in `sm_medical_1` among them.
- **One shown in the air falls.** An item the map starts hidden and an input shows, hanging more than 30 units over what is under it, gets its body then (`World::settle_item`). The Unofficial Patch's Sheriff's blade in `la_ventruetower_3` is one: it stands a hundred units over the roof, and until 2027-01-01 it hung there out of reach. Counted over the maps: of vanilla's 23 hidden items none falls in play (Ming Xiao's key, 48 units up, turns on a stand shown by the same output), and under the Unofficial Patch the blade and a fire axe in `sm_oceanhouse_2` do.
- By the crosshair an item with a body shows its own picture and name, and is picked up: the hand is for the other loose things (`World::grab_prop`).
- An item without a hull is laid on the ground as before (`World::lay_item`), now on glass and grates as well.

Until 2027-01-01 every dropped item was laid flat where a box of 4 units came down on something solid. Glass and grates were not solid to it, so an item dropped on a glass floor (Prelude II's `bp_museum_3`) ended up below it, and on stairs its middle lay on one step and its ends in the others.

Tests: `tests/test_physics.cpp`, "a dropped item is thrown, tumbles and comes to rest on stairs and on glass, inside nothing"; `tests/test_feeding.cpp`, "the shovelhead drops his tire iron".

## The physics hand

The player takes hold of props with use, carries them in front of the eyes, lets go with use again and throws them with attack. In `vampire.dll` it is a version of Source's early gravity gun (`CWeaponGravityGun`, `CGravControllerPoint`, `CGravityPellet`, its `physgun_*` sounds): Troika gave it `rules.txt`'s `Physics_Hand` and the Masquerade's bookkeeping. Code: `PhysicsProps::grab`, `drop`, `throw_carried`, `hold` (`openbl/sim/physics.hpp`); `sim::PhysicsProp::use`; `World::use` (use while carrying lets go); the program's attack. Tests: `tests/test_physics.cpp`, "Physics hand".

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

Every row has `vel` 1000 ("scalar applied to thrown objects") and `glueradius` 128; `torque` ("not currently used") is 100 but for Strength 4's 0 and Strength 7's 4530. The reader takes `mass`, `vel`, `torque`, `glueradius` and `encumbranceMod` as whole numbers (Strength 2's "45.36" is 45) and `force` as a number. The row is the player's **Strength** (stat 1 of the attributes, its current value, so Potence and Blood Buff raise it: the helper at `0x101e8640` reads it and passes it, less one, to the table's accessors at `0x101e8960`–`0x101e8a40`).

**The stray quote.** The file writes `Hand_Damping"` with a quote too many, just before `Strength_1`. Read as written, it throws the next lines' quotes out of pairing and `Strength_1` is lost. OpenBL removes it before reading, as the Unofficial Patch's copy of `rules.txt` does. How vanilla's parser takes the line was not read (it may lose more than `Strength_1`).

**Taking hold** (use; `0x1014d7c0`). Use on a `prop_physics` takes hold of it where the eyes meet it, if it is not frozen, lies within `Hand_Initial_Distance` of the eyes (OpenBL measures to its centre of mass, less the radius of the sphere about it that holds its hull) and weighs no more than the Strength row's `mass`. The HUD shows `hud/Context_Icons/PhysicsHand` (context icon 9) over what can be taken and `hud/PhysicsHand_Closed` while carrying (both are precached together, `0x1014a040`). Nothing glows (the footage of the barrel in Santa Monica shows the icon, not a highlight).

**Holding.** Each substep the point held is pulled towards the point at its distance in front of the eyes (taken as it was at the grab, at least `Hand_Min_Distance`, at most `Hand_Initial_Distance`), the change in its speed limited by the row's `force` over the mass, gravity given back. Its turning is damped. Pulled farther than `Hand_Initial_Distance` + `Hand_Hold_Distance` from the eyes (held back by a wall, walked away from), it is let go. The player's own traces pass through what they carry. *OpenBL's:* the pull closes the gap over 0.08 s and the turning is damped 10 a second; the original's controller (Source's physgun `CGravControllerPoint` with these values) was not read in detail, nor how it uses `Hand_Damping`.

**Carrying slows the player:** their speed is divided by the mass over the row's `encumbranceMod` ("mass of object divided by this encumbranceMod == divisor to player velocity", a 100 kg trash can halving it at 50); never sped up (OpenBL takes the divisor as at least 1).

<a id="throwing"></a>**Throwing** (attack; `0x1014dd50`). The speed is the row's **`force`** × 0.01 ÷ the mass, at most 40 for a body under 10 kg and 100 from there, times 18, along the view, plus the player's own velocity; and a turn about the body's own x axis of its mass × 6 degrees a second (`0x1014df1f`). At Strength 1 (17,640) anything up to 4.4 kg leaves at 720 units/s, a 7 kg barrel at 454, the 18 kg it can just lift at 176; at Strength 4 a 100 kg crate at 320.

Not the row's `vel`, whatever its comment says ("scalar applied to thrown objects"): the throw asks the third of the row's six getters (`0x101e8640`, through the vtable at `0x10483558`: `0x101e89c0`, `+0x168`), and that is where the reader puts `force` (`0x101e6df3`). Nothing asks for `vel` (`0x101e8560` has no caller). Until 2026-12-30 OpenBL took `vel`: a can left the hand at 180, a 3 kg bin at 60, and the tutorial's cans, thrown level, fell short of the trigger that draws the thug (`trig_physics_distract`). Test: "the tutorial's can, thrown level, flies to where it draws the thug".

**In a fight** (*OpenBL's*) what is thrown hurts whom it meets, and what is carried is held before the chest as a shield: [loose_things.md](loose_things.md).

**The Masquerade.** Taking hold works out three levels from the weight in pounds (the mass × 2.2) by `rules_tables.txt`'s tables: the highest level whose value it reaches.

| Table | Level 1 | 2 | 3 | 4 | 5 | Act |
|---|---|---|---|---|---|---|
| `Physics_Lift_Supernatural_Value` | 300 lb | 975 | 1,650 | 2,325 | 3,000 | supernatural, once it is raised 20 units above its lowest (`debug_physics_lift_height` 20) |
| `Physics_Drag_Supernatural_Value` | 975 | 1,650 | 2,325 | 3,000 | 4,500 | supernatural, once moved 64 units from where it was taken (`debug_physics_drag_dist` 64) |
| `Physics_Throw_Criminal_Value` | 10 | 82.5 | 155 | 227.5 | 300 | criminal, thrown at a speed (before the × 18) of 20 or more (`debug_physics_throw_velocity` 20) |

So lifting is supernatural from 136 kg (300 lb: Strength 4 lifts up to 181), dragging from 443 kg (Strength 8, which lifts 453, to 10), and a throw is a crime from 10 lb (4.5 kg) up, if it leaves at 20 or more: at Strength 1 up to 8.8 kg (the barrels), at Strength 2 up to 22, at Strength 3 up to 55. (Until 2026-12-30, with the speed taken from `vel`, no throw was one. Test: "something of 10 lb thrown is a crime".) The acts go to `World::supernatural_act` and `criminal_act` named `PhysicsLift`, `PhysicsDrag` and `PhysicsThrow` with the model ([reactions.md](reactions.md)).

**The momentum throw.** Letting go of what is carried (use, the hand held back too far, and a throw before its push: `0x1014d140`) checks how fast it is moving. If its speed over 18 is at least `debug_physics_throw_velocity` (20, so 360 units/s), it is a throw all the same: a crime of its throw level by weight, named `PhysicsMomentumThrow`. So swinging something of 10 lb or more round fast with the view and letting go is a crime too. Code: `PhysicsProps::momentum_throw`. Test: "the momentum throw".

## Pushing

A light thing (under 85 kg) at the feet that stops the player, too slanted to step onto, is pushed along as well (*OpenBL's*, 2026-12-30): until then the push only reached what stands above a step's height. Walking into a physics prop shoves it the way the player goes, at their speed (at least their walk), less for one heavier than 85 kg (by 85 over its mass). *OpenBL's:* the original's player pushes with Ipion's shadow object, not read. Tested: the street's other trash bin walked into moves 39 units in 0.6 s.

In a fight, what the player runs into moves no differently, but hurts whom it meets, and a melee blow sends it forward ([loose_things.md](loose_things.md#shoving)).

## Damage

Damage reaches what is not a character through `CBaseEntity::OnTakeDamage` (`vampire.dll` `0x100a0e40`) and what `CBreakableProp` adds (`0x1018f400`), which `prop_physics` is (`CPhysicsProp` over `CBreakableProp`). So is `prop_dynamic`, which breaks the same way without being pushed ([props.md](props.md#breaking)). Code: `Entity::take_damage` (`Entity::Damage`), `World::damage`, `sim::PhysicsProp` (`src/sim/props.cpp`). Tests: `tests/test_physics.cpp`, "blows push props", "bottles", "hw_ash_sewer_1's wall".

**The push** (`CBaseEntity::VPhysicsTakeDamage`, `0x100a1580`). An impulse of the damage × 100 × `phys_pushscale` (1). A line (`CONTENTS_SOLID`) runs from the inflictor's middle to the prop's:

- meeting the prop first: the push is against the surface it met, at the point it met it;
- meeting something else first: no push (unless the damage has bit `0x2000000`, which no weapon names; then a blast's push is multiplied by 100 again);
- meeting nothing (it starts inside the prop, or the prop is hidden): at the prop's middle, straight away from the inflictor, unless the damage is a bullet's or buckshot's.

**The shot's or blow's own push** (`CBaseEntity::TraceAttack`, `0x100a7de0`, which every prop class keeps; `CBreakable`'s, `0x1010dea0`, ends in it). Before the damage is queued, a physics object (`+0x36c`) takes `ApplyForceOffset` (its vtable `+0x7c`) of the hit's direction × `GetDmg` of its `CVDmg_t` × 10, at the end of its trace (`0x100a7ed3`). That number is a shot's lethality (`RangedDamage` set it; once for each thing a volley struck, whatever the share, along the last pellet that met it) and a blow's number alone (the melee hit hands it on through `DispatchTraceAttack`, `0x100a7d00`, at `0x10257cfa`). A new Brujah's Brokk shot adds 50 to the damage's 1000. Code: `Entity::Damage::trace_push`, `World::damage`. Test: "a shot's TraceAttack pushes a prop by its lethality x 10 along the shot" in `tests/test_physics.cpp`. Until 2026-12-20 OpenBL had only the damage's push.

Every prop takes the push: one without `health` takes damage's events only (`m_takedamage` 1, `DAMAGE_EVENTS_ONLY`, from its Spawn at `0x1018f340`). A frozen prop is not moved. *OpenBL's:* the prop's middle is its mass centre (the original's `WorldSpaceCenter`, its box's middle), and debris is in the line's way.

**Health.** A prop with `health` above 0 (178 in the maps: barrels 30 or 40, the crates 4 or 10, the fish market's shelf supports 5, the tutorial's bottles 100) loses the damage, as whole points cut short (`_ftol` of health less damage). Every hit fires **`OnHealthChanged`** with the health left as its parameter (and with 0 for a prop without health). At 0 or less it takes no more damage and breaks 0.001 s later (`Event_Killed`, `0x1018f580`, sets `CBreakablePropBreakThink`), `!activator` the attacker.

**What deals it.**

| Source | Points | Bits | From |
|---|---|---|---|
| A melee blow (the player's, an NPC's) | the weapon's `Dmg` number times itself (the fists and knives 4, the katana 9, the bush hook 16); a club's twice that on a breakable prop (a bat 8) | the weapon's | the attacker's middle |
| A shot (the player's, an NPC's) | the lethality × the gun's `Dmg` number × the share of the volley's pellets that met it | the gun's (`DMG_BULLET`, `DMG_BUCKSHOT`) | the shooter's middle |
| `env_physexplosion` | magnitude − 0.4 × distance | `DMG_BLAST` | the explosion |

**Blows.** The original's melee hit (`0x102579f0`) hands the `TraceAttack` of a blow at anything that is not a character a `CVDmg_t` with no dice rolled: `CVDmg_t::GetDmg` (`0x101faa70`) gives its final damage when one was worked out, and otherwise its number. What goes through is that number too, or the attacker's Potence level if it is more, and as on a character it is multiplied by the weapon's number ([melee.md](melee.md#resolution)): the number times itself (`sim::blow_points`). The number is the `Dmg`'s, plus, when the `Dmg` names a stat before it, the attacker's value of that stat (`CVDmg_t::Parse`, `0x101fb010`, reads a first word that is not a number as a stat; `SetSrc`, `0x101fa960`, which the melee hit calls at `0x10257b33`, adds it). Five items name one: `item_w_wolf_head` ("Strength 1 Aggravated ..."), `item_d_holy_light` ("Strength 2 Lethal ..."), and `item_s_physicshand`, `weapon_physgun` and `weapon_physcannon` ("Strength 0 Bashing ..."). Until 2026-12-20 OpenBL read their first word as the number, 0, and their kind as their feat; in OpenBL only Bach takes one up, the holy light ([bach.md](bach.md)), and strikes no blow with it. The blows that land are those whose box (the hit record's segment then and now) meets the prop's (`MeleeSwingStep`, `0x10343020`, gathers `UTIL_EntitiesInBox`), each prop once a stretch ([melee.md](melee.md#what-a-swing-strikes)). The damage taken is plain, its `CVDmg_t` left behind as a shot's is (below), so `CBreakableProp`'s own scaling applies: × 2 for `DMG_CLUB`, which the bats, batons, tire irons and sledgehammers have, as `CBreakable`'s does (`sim::breakable_class`: the prop classes and `func_breakable`). A crate of 4 breaks at one blow of the fists. Until 2027-01-01 a blow here did the number once, and a club's was not doubled.

**Shots.** `FireBullets` (`0x10268900`) counts the pellets of a volley that met each entity and calls `RangedDamage` (`0x10268330`) once for each, with the share (the pellets that met it over all of them; `0x10268d24`). `RangedDamage` sets the shot's `CVDmg_t` number to the lethality ([melee.md](melee.md#a-shots-damage)) and hands the entity its `TraceAttack` (`CBaseEntity::TraceAttack`, `0x100a7de0`, which queues it with `AddMultiDamage`). Then it overwrites the queued damage (`g_MultiDamage`, `0x1072cb10`, whose `CVDmg_t` pointer `CTakeDamageInfo`'s set, `0x101c28ab`, left empty) with the lethality, less the victim's soak and defence when it is a character, × the `Dmg`'s number × the share (`0x10268706`), and applies it (`ApplyMultiDamage`, `0x101c2c60`). The cvar `debug_forced_bullet_damage` (−1: off) replaces that number when 0 or more. A prop or a breakable is not soaked, so it takes the lethality × the number × the share as plain damage. Its `OnTakeDamage` (`CBreakableProp`'s `0x1018f400`, which `prop_physics` and `prop_dynamic` share; `CBreakable`'s `0x1010e100`) takes that off its health, cut short. `CBreakableProp`'s × 2 for `DMG_CLUB`, × 5 for bit `0x2000000` and × 0.1 for `0x20000`, and `CBreakable`'s × 2 and × 0.1, do apply to a shot, but no gun's `Dmg` names those bits. A new Brujah's Brokk shot (lethality 5, 2 dice) does 10: a barrel of 40 breaks in four shots, and each of the tutorial's bottles (100) takes ten. Their `OnHealthChanged` hides the shooting lesson's popup at the first. Until 2026-12-20 this page said a shot did the gun's dice alone, read from the blow without tracing the shot. The code had followed `RangedDamage` all along (`sim::ranged_damage`).

**Damage names** (`CVDmg_t::StrToDMGFlags`, `0x101fab10`): each name is looked for anywhere in the weapon's `Dmg` (`strstr`). `DMG_CLUB` `0x80`, `DMG_SLASH` 4, `DMG_BULLET` 2, `DMG_BUCKSHOT` `0x4000000`, `DMG_BLAST` `0x40`, `DMG_CLAWBITE` `0x10000000`, `DMG_BURN` 8, `DMG_FAITH` `0x80000000`, `DMG_SUNLIGHT` `0x40000000`, `DMG_SUPERCLAWBITE` `0x8000000`; anything else (`DMG_FIST`) gives none (`sim::MeleeWeapon::from_activation`; OpenBL's own `DMG_FALL` 32 besides).

## Breaking

`Break` (`0x1018fb90`): **`OnBreak`** fires (`!activator` the breaker), its gibs are made, and the prop is removed. The `Break` input breaks it at once; `SetHealth`, `AddHealth` and `RemoveHealth` set its health, fire `OnHealthChanged`, and at 0 or less break it at once.

**Gibs** (`PropBreakableCreateAll`, `0x10192130`): each `break` block of the model's `.phy` (`model`, with `models/` before it and `.mdl` after it, each only where the name lacks it, `0x10191e90`: 38 of the 737 blocks have the `.mdl`; `health`, 1 unless given; `fadetime`; `offset`) is a new `prop_physics` of that model:

- at its offset in the broken prop's frame, turned as the prop was;
- with the block's health, and the prop's `physdamagescale`;
- moving as the prop's body moved at that point (its velocity there, as Ipion's `GetVelocityAtPoint`), turning as it turned;
- its collision by the prop's **`collideable_gibs`** (`m_CollideableGibs`, 2 unless given; another value is "Invalid collision type" and is 2): 0 debris, 1 solid with spawnflag 2, 2 debris if it fades, else solid;
- one with a `fadetime` fades out after it (as `FadeOutKill`).

The tutorial's crates break into seven boards and four splinters, fading after 4 to 13 seconds; the barrels into four pieces. A gib with health 1 breaks at the next blow, into nothing (its own model lists no gibs). *Not read:* a gib model's `placementOrigin` attachment, which the original subtracts from its offset (none of the gibs checked has one), and the block's `bodyindex`.

**`FadeOutKill`** (`0x1018f9f0`, the gibs' fade): the prop is drawn whole until the delay given, then fades out over one to two seconds (`RandomFloat(1, 2)`; OpenBL draws it at that alpha, `Entity::alpha`), debris while fading (the fade's think sets that collision group on a prop without one), and is removed.

**`explosion_params`** (4 props: the junkyard's barrel, the warehouse's gas cans): the prop finds the entity it names, a `params_explosion`, and sets it off at its middle ([params_explosion](#params_explosion)), before it is removed.

## Debris

Spawnflag 4 makes a prop debris (`CPhysicsProp`'s Spawn, `0x10191450`, sets `COLLISION_GROUP_DEBRIS`), as do `SetDebris 1` and a fade; fading gibs are debris. Debris collides with the world and with what has no group of its own (props), not with the player, NPCs or other debris. That is Bloodlines' own rule, read in `vampire.dll` and not seen running: a trace asks of every entity it meets (`CTraceFilterSimple::ShouldHitEntity`, `0x101d31c0`) the entity's own `ShouldCollide` and then the game rules' (`0x1042c0c0`, which takes group 6 as 3 and goes on to `0x1042df70`): of the two groups the smaller is looked at first, and nothing meets group 1, debris, but group 0. The player moves with group 6 and an NPC with 7 (`0x1027c646`); a shot and the search for what to use go with 0. So the player walks through it and does not push it; a debris bottle stands on a crate, and two debris bottles pass through each other. Blows, shots and blasts still meet it. Code: `Body::debris`, `contents::Debris` (a trace without it passes through debris; `World::trace`).

**Props that are debris by their class.** Five classes put themselves in that group as they spawn, each solid as its model's hull turned with it (`SetSolid(3)`, `SOLID_OBB`; `SetCollisionGroup(1)`): `prop_sign` (`CPropSign`'s Spawn, `0x10211b40`), `prop_button` (`0x10215750`), `prop_radio` (`0x1022c220`), `prop_switch` unless it has spawnflag 32768 (`0x1020d850`) and `prop_model_state` unless it has spawnflag 4 (`0x10216610`, group 0 then). So nobody who walks is stopped by a bus stop's sign, a newspaper on a bench, a lift's button or a light switch, and a shot or a use is. In the 101 shipped maps: 73 `prop_sign`, 86 `prop_button`, 9 `prop_radio`, 142 `prop_switch` (two with the spawnflag) and no `prop_model_state`. OpenBL marks them as it lays out a map's solid props (`debris_prop` in `src/sim/world.cpp`, `Physics::set_debris_entity`); until 2026-12-28 those with a collision model stopped the player and NPCs as any prop does, and Chinatown's beat cop was held by the newspaper on the bus stop's bench (`ch_hub_1`, at -213 1128) at every round. The mappers knew: that map's bus stop sign has a clip brush round it. *OpenBL's:* the shape a shot meets is the model's collision model where it has one, not the model's hull; one without a collision model stops no line. Test: "Walkers integration: a sign stops nobody who walks, ..." in `tests/test_places.cpp`.

`npc_transparent`, a key of any entity (`m_bNPCTransparent`, `+0xfc`; `IsNPCTransparent`, `0x100a91f0`), is not about walking: its one reader is the trace filter of an NPC's line of sight (`0x10107630`), which passes through such an entity. Not built: OpenBL's sight lines ([perception.md](perception.md)) do not read the key.

## env_physexplosion

60 in the maps (`hw_ash_sewer_1`'s wall blown in, the junkyard's barrels and crates, Bradbury's doors). `Explode` (`CPhysExplosion`, `0x1004ec60`):

1. **Gathers** the entities `targetentityname` names, else those whose collision box meets a sphere of `radius` about it, or of the magnitude × 2.5 when the radius is 0 (`0x1004ebb0`; `FindEntityInSphere`, `0x100f79b0`, `IsBoxIntersectingSphere` in each one's collision space).
2. **Hurts** those that take damage (`m_takedamage`, `+0x1fc`) and are `MOVETYPE_VPHYSICS` (`GetMoveType`, vt `+0x178`, 7) or have a physics object (`+0x36c`) and are not the player (`+0xa8`, the object only the player has). That is:
   - every physics body;
   - every living NPC (its shadow hull, `0x10272f40`);
   - every solid `prop_dynamic` (`CDynamicProp::CreateVPhysics`, `0x101907e0`: a static object unless `SOLID_NONE`);
   - every `func_breakable` and `func_breakable_surf` (`0x1010d880`, `0x10114bb0`: always one).
3. **Measures** from its place to each one's body target (`BodyTarget`, vt `+0x314`, noisy): a prop's or a brush's middle (`0x1009f2c0`), an NPC's point between a quarter down from its middle and its eyes, drawn as for a blast ([damage.md](damage.md#blasts)). With a `radius`, those farther than it are left.
4. **Deals** `magnitude` less 0.4 for each unit of that distance, not below 0, as plain damage (`DMG_BLAST`, from the explosion's place). A physics object is pushed; a breakable loses it; an NPC takes the points unsoaked.

Hidden ones too: their push, the line meeting nothing, comes at their middle. Code: `sim::PhysExplosion` (`src/sim/props.cpp`), `World::phys_blast_target`. Test: "env_physexplosion reaches what has a physics object, by its body target" in `tests/test_physics.cpp`. Four target `hw_chinese_1`'s doors, once a `phys_convert` has made them physics objects ([below](#phys_convert)); the others props and the pieces of broken doors and walls.

What the maps' blasts reach beyond physics bodies (checked over all 60):
- `sp_observatory_2`'s `skylight_1_boom` and `skylight_2_boom` (magnitude 200, radius 100) shatter the skylights' glass (`func_breakable_surf`, health 5, 11 units off). The werewolf's leap sets them off with the skylight's relay, and nothing else breaks that glass.
- `hw_609_1`'s `boom` (magnitude 600, radius 128), which blows the bedroom door open once the first runner dies, reaches the runner `glenn` behind it, some 100 units off: about 560 points against his 56, so he is blown apart before his scripted roll. *Inferred from the code;* not seen in the running game ([andrei_blood.md](andrei_blood.md#its-death)).
- `sm_oceanhouse_2`'s `lowhole_explosion_5` (magnitude 50) reaches the falling elevator's top (health 5) but, its middle some 158 units off while the cage still hangs, takes nothing from it.
- The rest are health-less props (`m_takedamage` 1: their events alone) and `sp_observatory_2`'s stairs (`func_breakable`, health 1), whose middle lies past the `shardboom` blasts' radius.

Until 2026-12-20 OpenBL's reached only physics bodies, measured to the nearest point of each one's box.

In `hw_ash_sewer_1` the wall's 22 pieces lie in each other, hidden; the relay shows them and the two blasts push them out. A piece whose line from a blast meets another piece first is not pushed and hangs where it was: 20 of the 22 fly (the farthest some 200 units in 0.7 s).

## func_physbox

181 in the maps (42 in `sp_observatory_2`, 30 in `la_bradbury_2`, mostly the pieces of things that are blown apart). A brush entity that moves as a physics object: `CPhysBox`, over `CBaseEntity` alone in Bloodlines (its RTTI bases, and its datamap at `0x1053cf30` with `CBaseEntity`'s as base; HL2's is over `CBreakable`) (datadesc `0x1053cf74`). Code: `sim::PhysBox` (`src/sim/props.cpp`), its body made by `World::load_prop_collision` (`PhysicsShape::from_brush`). Tests: `tests/test_physics.cpp`, "la_bradbury_2's func_physboxes".

- **Its shape and mass** are the map's own: the brush model's solids in the BSP's collision lump, whose text gives each solid's `"mass"` (the compiler's, from the brushes' volume and their material's density) and `"surfaceprop"`. Its VPhysicsInitNormal (`0x1004e500`) multiplies the mass by `massbias` when above 0, takes `override_mass` when above 0, and keeps it within 1 to 1,000,000 kg.
- **Spawnflags** (its Spawn, `0x1004e260`; CreateVPhysics, `0x1004e430`): 1 starts it asleep (156 of the 181 have 17); 16 makes it debris (`SetCollisionGroup(1)`); 4 not solid (not built: no map sets it alone); without 32 it gets an `AddFlag2(2)`, which only the unused gravity gun reads ([above](#from-the-original)).
- **Damage** (`0x1004e970`): the push alone ([Damage](#damage)) and `OnDamaged` when it has an attacker. `m_takedamage` is 1: it has no health to lose (the maps give none).
- **`Wake`** wakes it; the physics hand takes hold of it as of a prop, firing `OnPhysGunPickup`.

`la_bradbury_2`'s doors that blow open: a relay kills the whole door's brush, shows its ten physbox pieces and, 0.1 s on, sets off an `env_physexplosion` aimed at them; nine of the ten fly (the tenth's line from the blast meets another piece first).

## func_pushable

Ten in the maps: `ch_temple_2`'s six vases and the bar across its double doors, a crate in `sm_oceanhouse_2`, two in `sm_warehouse_1`. A brush the player pushes along: `CPushable`, over `CBreakable` (`vampire.dll`, constructor `0x1010f130`). Code: `sim::Pushable` (`src/sim/props.cpp`), its body made as a `func_physbox`'s. Test: "ch_temple_2's vases" in `tests/test_physics.cpp`.

- **Its mass and damping** are its own keys, set on the body as it is made (`0x1010f3d0`): `mass` (30 when not given), `speed_damp` and `rotate_damp` (0.1 each). A vase weighs 60 kg and has 10 and 10.
- **What is parented to it is part of it.** The vases are `prop_dynamic`s, each on a block of 24 units that is the pushable. The block passes through its own vase, and running into the vase pushes the block.
- **Damage** does nothing to it (`0x1010f440`), unless spawnflag 128 makes it breakable, which no map does. It neither hurts what it strikes nor is hurt (`+0x124`, `+0x128`).
- **The physics hand** takes it, if the player's Strength can lift it ([above](#the-physics-hand)): the vases (60 kg) and the bar (100 kg) take Strength 3.
- **Pushing it** (*OpenBL's:* the original's player pushes by their physics shadow, not read): it goes through its middle, so that it slides and does not tip, at a steady 90 units a second, whatever the player's speed and the frame rate. The damping and the floor bring that down to some 75.
- **The bar** has a `speed_damp` of 20,000: nothing moves it, its own weight neither. *OpenBL's:* once the hand has taken it that damping is gone, so it can be lifted off the doors, and falls when let go (the original's hand sets only a body's turning damping, `0x10148829`; what its physics makes of 20,000 was not read). Off its place, it leaves the two triggers there (`Bar_Filter`), which unlock the doors.

**`ch_temple_2`'s plates:** a vase, or the player, on a plate weighs more than its filter's 25 kg ([triggers.md](triggers.md#the-weight-plates)); it sinks, and with both down the Buddha slides back from the stairs.

## phys_convert

54 in the maps, most aimed at doors (32 `func_door_rotating`, 27 `func_brush`, 7 `prop_dynamic`): Bradbury's doors torn off, `hw_chinese_1`'s. `ConvertTarget` (`CPhysConvert`, `0x100502b0`) fires `OnConvert` and makes each entity `target` names a physics object where it stands, awake: the original swaps it for a `simple_physics_brush` (a brush model) or `simple_physics_prop` of the same model, name and pose (`0x1004ff40`), off its parent, debris if `makedebris`, and removes it. *OpenBL's:* the entity itself becomes the physics object (`World::convert_to_physics`): its body is a brush model's from the collision lump or a model's `.phy`, its class's own behaviour stops (only the inputs every entity has reach it: a door no longer opens), its parent no longer carries it, and damage pushes it. It keeps its classname. Saves keep what was converted and where it lies. Not built: `swapmodel` (no map sets it), `make_physhand_target` (an `AddFlag2(2)`).

## params_explosion

44 in the maps: an explosion's settings (`CParamsExplosion`), which `point_explosion` (90; `Explode`), breakable props and `func_breakable`s (`explosion_params`) set off at a point. Code: `World::explode`, `sim::PointExplosion`; the program shows the light and particles (`World::take_explosion_effects`). Tests: `tests/test_physics.cpp`, "gas can", "point_explosion".

The explosion (`0x10104730`) does what the spawnflags pick:

| Flag | What | Keys |
|---|---|---|
| 1 | A light (`te->DynamicLight`) | `dl_color`, `dl_radius` (above 1), `dl_time`, `dl_decay`, `dl_exponent` |
| 2 | Damage | `dmg_amount`, `dmg_radius` (both above 0), `damage_players`, `damage_npcs`, `damage_breakables` |
| 4 | Particles | `particle` (a particle file, `particles/X.txt`; the program starts definition X) |
| 8 | A screen shake | `shk_amp`, `shk_freq`, `shk_dur`, `shk_radius`, `shk_inair` |
| 32 | A sound | `snd_name`, heard to `snd_dist` (above 1; Source's sound level for that radius), pitch `snd_pitch_min` to `snd_pitch_max` percent (100 each unless given) |
| 64 | The damage burns too (`DMG_BURN`) | |
| 512 | The damage goes through walls | |

**The damage** is the game rules' RadiusDamage (`0x10128850`). It reaches each thing within `dmg_radius` that it may hurt: the player unless `damage_players` is 0 (its `FL_CLIENT`), NPCs unless `damage_npcs` is 0 (`FL_NPC`), breakables unless `damage_breakables` is 0 (`0x20000000`; *OpenBL takes the physics props for those*, and the containers with health: [containers.md](containers.md#breaking-them)). It is measured to each one's body target and needs a clear line through the map's brushes there, unless flag 512 is set: the rules are in [damage.md](damage.md#blasts), which the Chang brothers' energy balls share. Each takes the amount less the distance × the amount over the radius, at least 1, as that many dice of lethal blast damage (`CVDmg_t::Set`): the player and NPCs roll and soak them as any dice, while props lose the dice as points and are pushed. It throws the player and NPCs, whatever they soak ([damage.md](damage.md#thrown-by-a-blast)). *Not built:* the noise NPCs hear (`0x800`). Until 2026-12-15 OpenBL measured to the nearest point of each and let props and brush entities block the line. In the test, the warehouse's gas can (20 within 200 units) hurts the player standing 60 units off.

**Where it goes off.** A prop or brush that breaks sets it off at its middle now (`WorldSpaceCenter`, in the break at `0x1018fb90`), a `point_explosion` where it is now (`0x10104650`): one a lift carries goes off where the lift has taken it. Until 2027-01-01 OpenBL set it off where the map put it. So the bomb of `la_ventruetower_2` (`bomb_prop`, sent up in the cargo lift) blew up at the bottom of the shaft: nothing was seen or heard of it from above, and the commandos it is meant for lived. Code: `World::world_center`, `World::abs_origin`; test: "what rides a lift blows up and shakes" in `tests/test_sim.cpp`. The same goes for the other things that act at a place while a parent carries them: `env_shake` ([props.md](props.md#shakes-env_shake)), `env_shooter` (the falling lift's sparks in `sm_oceanhouse_2`), `env_physexplosion` and `env_physimpact`.

`point_explosion` with spawnflag 1 is removed once it goes off.

## Impact damage

Things struck by a physics object are hurt by it only when the striker **causes** impact damage and the struck **receives** it (`CBaseEntity::TakeDamageFromCollision`, `0x100a8400`):

| | Causes | Receives |
|---|---|---|
| `prop_physics` | spawnflag 2 (`0x10191770`; `SetCausesImpactDamage` sets it): 39 props, the junkyard's cars and crates, the temple's traps, `sp_soc_1`'s boulder | with health left (`m_takedamage` 2, `0x1018fe50`) |
| `func_physbox` | spawnflag 8 (`0x1004e8a0`): 3 in the warehouse | no |
| `prop_dynamic` | no | with health left (`m_takedamage` 2: `CBreakableProp`'s, `0x1018fe50`, and its `VPhysicsCollision`, `0x1018fe80`) |
| `func_breakable` | no | unless unbreakable glass (material 7; `IsBreakable`, `0x1010efc0`; its `VPhysicsCollision`, `0x1010e5c0`) |
| characters | what they strike has flag `0x20000000` | always |
| the world, anything else | no | no |

So nothing breaks by falling or being thrown against a wall: only those few strikers hurt what they hit. A blow is a collision that begins (Ipion's collision events are new contacts; staying in touch is friction): two things resting or pushed together are not struck again each tick. And what a character is pushing does not hurt them: `TakeDamageFromCollision` skips the striker the struck pushed that frame (`0x100a84a6`), so walking into the junkyard's crates (which cause impact damage) hurts nobody. (Until this was put right, touching one killed the player.) The damage is Source's `CalculatePhysicsImpactDamage` with the NPC table (`CalculateDefaultPhysicsDamage`, `0x10152060`; the player's table at `0x1057d268`, the NPCs' at `0x1057d360`):

- **Too slight, none:** the striker under 2 kg, or under 5 kg and slower than 36 units/s, or slower than 24 units/s and turning slower than 360°/s.
- **Turning:** if it turns faster than 360°/s, its angular momentum × the scale, read in the angular table (10,000: 10; 22,500: 25; 40,000: 50; 62,500: 500). The momentum is its inertia in kilogram square metres (Ipion's, as `GetInertia` gives it) times its turning in degrees a second.
- **The blow:** the energy each lost in the collision (the drop in speed, squared, times the mass; the striker's × 4 from 500 kg), over the struck's mass, × the scale, read in the linear table (22,500: 5; 62,500: 10; 122,500: 50; 250,000: 100; 1,000,000: 500), added on.
- A striker under 5 kg does at most 2.
- **The scale** is the struck's `physdamagescale` (0.1 for 0: CBreakableProp's Spawn).
- **A static object struck** (a solid `prop_dynamic`, a `func_breakable`) does not move, so it lost no speed. Its mass is its physics object's, the model's `.phy` or the brush's solid in the collision lump: the struck's inverse mass is `GetInvMass` when it is moveable and 1 over `GetMass` when not (`0x10151ebe`), so a static one is weighed as a body of its mass. That Ipion reports a body's collision with a static object to the game is Source's (`CALLBACK_GLOBAL_COLLIDE_STATIC`); `vphysics.dll` was not read. *OpenBL's:* a prop with no `.phy` (its object a box) has no mass to weigh by and is not hurt; `func_breakable_surf` is left out (how its damage takes a crush was not read). Test: "sm_warehouse_1's falling shelf, which causes impact damage, breaks a crate prop_dynamic" in `tests/test_physics.cpp`. Until 2026-12-20 OpenBL noted only collisions between two bodies or with a character, so nothing striking a `prop_dynamic` or a `func_breakable` hurt it.

It is a crush's damage (`DMG_CRUSH`) from the striker, so it pushes as well. Code: `PhysicsProps::impact_damage`, `Entity::causes_impact_damage`, `receives_impact_damage`. Test: a junked car dropped on a junkyard crate crushes it.

**Characters** struck by such a striker always take it ([Characters](#characters)): the player by the player's table (at 22,500: none, 62,500: 10, 202,500: 20, 302,500: 50, 490,000: 100, 1,000,000: 500; at most 1 from a striker under 5 kg; no extra for heavy strikers), NPCs by the NPC table. The damage is then a part of the character's most health: × `m_iMaxHealth` ÷ 100 (`0x100a85e3`; OpenBL: `Max_Health`). It is plain damage (whole points, unsoaked). *OpenBL's:* the character's own mass in the formula is 85 kg, its velocity the player's (an NPC's, none), its scale 1. Test: a junked car dropped on the player takes half their health.

## Constraints

`phys_ballsocket`, `phys_constraint` and `phys_hinge` are Source's `CPhysConstraint` (datadesc built at `0x1002a500`). Code: `sim::PhysConstraint` (`src/sim/props.cpp`), `PhysicsProps::add_constraint`, `solve_constraints`. Tests: `tests/test_physics.cpp`, "constraints hold hooks, pans and shutters".

**From the original.**
- Each holds the bodies `attach1` and `attach2` name (the world for an empty name) at its origin, once the map runs (ActivateConstraint, `0x1002b4c0`).
- `phys_ballsocket` holds a point, `phys_constraint` welds the two, and `phys_hinge` lets them turn only about the line from its origin to `hingeaxis` (a second point).
- **Spawnflag 1:** the two pass through each other while it holds (`PhysDisableEntityCollisions`), and collide again once it breaks or is turned off.
- **Inputs:** `Break`, `TurnOn`, `TurnOff`; broken, it fires `OnBreak` and plays `breaksound`.
- `forcelimit` and `torquelimit` are pounds (`lbs2kg`); 0 never breaks.

*Source's meanings, not read in Bloodlines:* spawnflag 4 makes it inactive, holding nothing until `TurnOn`; spawnflag 8 makes nothing until `TurnOn`.

**OpenBL's** (Ipion's constraint solver is not read; [OpenBL's solver](#openbls-solver)):
- **Solving:** each substep, before the collisions (what a body strikes has the last word), each constraint brings its two sides together, moved by their masses and turns, half the way each pass over eight passes, the last pass whole. A hook on a 220-unit chain overshot under whole steps.
- **Breaking:** a constraint breaks when a tick's correction, as a force, exceeds its limit taken as a weight: the pounds as kilograms × 800 (`sv_gravity`). So a 50 lb ball socket holds a pan against a hard knock but not a blow of 3,000 units/s.
- **Names:** a name for something without a body (a `prop_dynamic` rail, a light) holds to it as to the world.
- **Drag:** a body a constraint holds loses 6 of its speed and spin a second, standing in for Ipion's air drag (`air_density`, not read). Without it a hanging pan swung for ever.
- **Tethers:** a body hanging from the world through two links or more is kept, after the passes, no further from the world's point than the rigid links above it reach (moving it alone; the force counts on each link). `la_dane_1`'s ten-ton cargo hangs from the crane by a 20 kg hook: the passes alone moved the hook nearly all the way each time, and the cargo sagged 220 units while the hook flailed.
- **Overlaps:** a body a constraint holds is not eased out of what it overlaps ([OpenBL's solver](#openbls-solver)); it stays where the constraint holds it. `sp_soc_2`'s `shutter11` is hinged half a unit into its window frame: eased out each substep and pulled back by its hinge, it never came to rest.

Not built: `hingefriction` (3 hinges set it), `phys_animlink` as a map entity (1), `phys_constraintsystem`. The animlink Ming Xiao makes for a prop she carries is `PhysicsProps::link`, and the collisions she ignores with it are `ignore_collisions` ([ming_xiao.md](ming_xiao.md#her-throws)).

## Thrusters

`phys_thruster` (`CPhysThruster`, on `CPhysForce`; 3 in the maps) pushes the object its `attach1` names, as a rocket fixed to it would. `sp_soc_3`'s two (`cageimpact_1`) sway the cave's hanging cages `cage1` and `cage2`: a `logic_timer` says `Activate` every 4 seconds, each push lasts 2, and the cages hang 312 units under their ball sockets, a swing of about 4 seconds, so the pushes add up. `sm_warehouse_1`'s one is only ever killed.

**From the original** (`vampire.dll`):
- **Keys:** `attach1` the object, `force` the push, `forcetime` how many seconds a push lasts (0: until told to stop), `angles` its direction.
- **Inputs:** `Activate` (`0x10027850`) turns the push on (`ForceOn`, `0x100278e0`): nothing if it is on already; with a `forcetime` it thinks `ForceOff` that many seconds later. `Deactivate` turns it off (`0x10027a70`). `scale` (`0x10027890`) turns it on if it is off and multiplies the push.
- **The push** (`SetupForces`, `0x10027de0`): the forward direction of its angles times `force`, kept as the object carries it (the thruster turns with the object).

| Spawnflag | Meaning |
|---|---|
| 1 | on as the map starts |
| 2 | pushes the object (without it, no push along a line) |
| 4 | turns the object (without it, no turning) |
| 8 | the push is along the object's own axes |
| 16 | `force` is times the object's mass: an acceleration |
| 32 | applied at the object's origin, not at the thruster's place |

**OpenBL** (`PhysThruster`, [props.cpp](../../src/sim/props.cpp)): an impulse on the object every 0.015 s while it is on (`PhysicsProps::push`): at the thruster's place on the object with flags 2 and 4, at the mass centre with 2 alone, as a couple with 4 alone. A push under way is saved and goes on after a load.

*OpenBL's:* a body a thruster pushes loses a quarter of its speed and spin a second while a constraint holds it, not the 6 of other hanging things ([Constraints](#constraints)), and sleeps only after 2.5 seconds in place: under 6 the cage crept half a unit and back. The cages sway about 4 units each way; by its own damping of 0.1 a second (Source's default for an object without a `.phy`) the original's would sway about twice as far, not measured in the game. The lighter drag is not given to every hanging thing: a hook struck under it swung for 25 seconds and was then thrown about by the solver.

Tests: `tests/test_physics.cpp` ("the Society's cave cages swing under their thrusters").

## Characters

The player and NPCs stand in a prop's way (`contents::Monster` in the bodies' traces; their hulls as `World::trace` sweeps them, the player's and Source's human hull): a prop lands on them, rolls against their legs and stops. For a prop bigger than they are, whose corners pass on either side of them, the points of their hulls (corners, the middles of faces) are kept out of it too (`PhysicsProps::collide_characters`). They do not move for it. Debris passes through them (Source's collision rules), and what the player carries does not strike the player.

<a id="a-prop-inside-the-player"></a>**A prop inside the player** (*OpenBL's*, 2026-12-30). A loose prop can come to be inside the player: the four pieces of a security camera broken overhead are solid and stay (their `.phy` gives them no `fadetime`), and Prelude II breaks its museum cameras with the use key, from right below. Every step would then begin in something solid, and the player could not move at all. Now the player's moves pass through it until they are clear of it, and one under 85 kg is shoved away from them (`Player::slip_props`, `PhysicsProps::shove_out`). What the player stands on still carries them. The original gets a stuck player out otherwise: 20 times a second it tries a spot close by, until one is free (`CheckStuck`, `vampire.dll` about `0x10124e10`; read, not seen running).

**A box against a turned prop.** A prop's hulls are met in the prop's own space, where an upright box lies turned. Until 2026-12-30 OpenBL took the box about it, square to the prop: for a person, 72 tall and 32 wide, against a tilted prop that was far too wide, and a camera's piece 4 units across held the player from 31 units off. Now the box is met by its own axes: each plane of the hull pushed out by the box's true reach along it, and the box's six faces against the hull's corners (`Collision::trace_hull`). The edges of the two against each other are left out, so past an edge it is still a little wide. Brush models that turn (`trace_moved`: doors, fans) are met as before.

Test: "the pieces of a camera broken overhead do not hold the player".

**NPCs shove light props aside** (*OpenBL's*, as the player pushes: [Pushing](#pushing)). An NPC's own sweeps pass through props under 85 kg (until 2026-12-30 its bullets and its line of fire did too, so no barrel or crate under 85 kg ever stopped an NPC's shot). Each tick, a prop whose box its hull overlaps is set moving away from it, at least at the NPC's speed (60 units/s at least). Heavier props stand in its way. Code: `PhysicsProps::shove_by_npcs`. Test: Jack walking through a trash bin shoves it 60 units.

**NPCs kick props** marked `npc_kickable` at the player when they cannot get at them ([melee.md](melee.md#kicking-props)).

*Not built:* the original's NPCs pushing props by their physics shadows; the kick-at hints (`info_node_kick_at`, of which the maps have none; the kick-over ones are built: [melee.md](melee.md#kick-hints)).

## env_physimpact

130 in 15 maps (the junkyard's cars knocked at the player, `sp_soc_1`'s and `sp_soc_2`'s traps). `Impact` (`CPhysImpact`, `0x1004f030`) pushes the physics object a line from it meets. Code: `sim::PhysImpact`. Test: "sm_junkyard_1's first car".

- **The line:** towards the middle of the entity `directionentityname` names (as long as to that entity's origin), else towards `target_position` (as far as it). Spawnflag 2 makes it far longer (56,756 units).
- **The push:** where the line meets the object, against the surface it meets. Its size is `magnitude`, less by how far along the line it met it unless spawnflag 1 or 2, times the object's mass with spawnflag 4 (so a speed whatever the mass).
- **Spawnflag 8** (with a direction entity): no line; that entity is pushed at its middle, back along the direction, as the code has it.

`ch_temple_2`'s spikes are pushed so: from inside them, so back along the direction is out into the corridor, at 5,000 units a second. Their panel breaks in the same frame, after the push. It is no longer solid from then on (`CBreakable::Die`, `0x1010ec25`), though it is only gone 0.1 s later. Until 2027-01-01 OpenBL's was solid for that 0.1 s, and the spikes bounced off it. They cause impact damage: at that speed the table's most, five times a character's health.

In `sm_junkyard_1` the killers' scripted sequences knock three cars this way (spawnflag 5: no falloff, a speed of `magnitude`). The first flies into `car_hit_crates`, a trigger physics objects touch ([Triggers](#triggers-touched-by-props)), which blows the crates apart.

The wind in `sp_soc_1` and `sp_soc_2`: `shuttertimer` (a `logic_timer`, at random every 1 to 3 s) fires `shutterimpact` and `shutterimpactb`, which bang the shutters on their hinges, so they never come to rest. Likewise `la_dane_1`'s timers (every 1 to 10 s) sway the cargo and hooks on the deck with env_physexplosions (`cargosway`, `hooksway`). Tested: "constraints hold hooks, pans and shutters" (the wind moves `shutter4`); "every map's props come to rest" leaves those pushes out.

## Triggers touched by props

A trigger with spawnflag 8 is touched by physics objects too (Source's `SF_TRIGGER_ALLOW_PHYSICS`; 21 in the maps): a body whose box enters its volume touches it (`OnStartTouch`, `OnEndTouch`), as the player and NPCs do, through the trigger's filter. Code: `World::touch_props`.

## Moving brushes

A solid brush entity that moves (a door, a rotating brush) carries the props it moves into, as Source's pushers push: each body one of whose points it now holds, and did not before, is moved as the brush moved and goes on at that speed (`PhysicsProps::push_by_brush`). The junkyard's `car_stack_tipper` is a door meant to tip the car stack so, once something opens it (not traced: no map output does). *OpenBL's:* Ipion pushes them by the brush's shadow, not read.

## Impact sounds

A prop that strikes something plays its material's impact sound (`CBaseEntity::VPhysicsCollision`, `0x100a6640`, then PhysCollisionSound, `0x10031d50`). Code: `PhysicsProps::impact_sounds`, `World::game_sound`. Test: "a prop that lands hard".

- **Each prop its own:** each body in a collision plays its own material's `impact`: a game sound name (`Metal_Barrel.Impact`), from the sound scripts `scripts/game_sounds_manifest.txt` precaches (Bloodlines': `game_sounds_surfaceproperties.txt`).
- **Volume:** (speed ÷ 320)² of full (`0x10449298`), times the game sound's own volume (a value, or between two). It is played at the game sound's pitch and sound level, one of its waves at random.
- **Limits:** nothing under `physics_impact_sound_min` (0.1: 101 units/s), at most `physics_impact_sound_max` (1), not within 0.025 s of its last, nothing if either material's `gamematerial` is X.
- **Noise:** NPCs hear it (`PHYSICS_LOUD`, once a second for each; in OpenBL by how hard it lands: [loose_things.md](loose_things.md#noise)) as the doing of whoever let go of the prop in the last 10 seconds, which is the player's drop or throw (the physics attacker, `0x100a8240`).
- *OpenBL's:* the speed is the contact's closing speed, the fastest of the tick's.

**No scrape sounds.** The original's friction handler (`CBaseEntity::VPhysicsFriction`, `0x100a6800`, then PhysFrictionSound, `0x100324b0`) only tells NPCs (`PHYSICS_MEDIUM`, for what a character set sliding). It plays nothing, so the materials' `scrape` sounds are never heard in Bloodlines. Not built: that noise.

**A fix that came with it:** the world now takes its files when the props' bodies are made (`World::load_prop_collision`). Until now the game gave them only afterwards, so every body had read the default material (friction 0.8, elasticity 0.25) rather than its own.

## Haunted props

`prop_haunted` (127 in `sm_oceanhouse_2`, the Ocean House's ghost; `vampire.dll`'s `CPropHaunted`, datadesc built at `0x102130a0`). Code: `PropHaunted` in `src/sim/props.cpp`; test: `tests/test_physics.cpp` ("Haunted props integration ..."). Its body is made with the props' and held still, motion disabled (its Spawn, `0x10213ae0`), until it is flung.

- **Inputs.** `ShakeAndFling` shakes it (`0x10214780`): its model's `spin` sequence, looped (a model without one shakes unseen, as the original only warns), `shake_sound`, and `shake_particle` following it (`0x10014c5e`: parented, `MOVETYPE_FOLLOW`), for a random `min_shake` to `max_shake` seconds, then the fling (HauntedThink, `0x102143e0`, a tenth of a second apart). `StartShaking` shakes it until told otherwise; `StopShaking` stops it and it is never flung; `FlingNow` stops any shaking and flings it at once. `Break`, the breakable prop's input (`0x1018f720`), calls the class's own break (`0x10214010`, as striking something does): one with `health` breaks, one without does nothing (the Unofficial Patch's blood creature at 609 King's Way breaks itself so as it is flung). A stop (`0x102148f0`) puts the sequence back to `idle`, fades the shake sound out over `stop_shake_fadeout` seconds (`0x10214480`), and turns the shake particle off (removed 5 s on, so what it gave off finishes).
- **The fling** (`0x10214a20`): the body's motion turned on, its mass centre sent towards the player's middle if `target_player`, else towards `fling_dest`, at `velocity`, turning at a random −180 to 180 degrees a second about each axis times `spin_pitch_scale`, `spin_yaw_scale` and `spin_roll_scale`; `OnFling` with the player its activator; the shake sound stopped, `fling_sound` played, `fling_particle` for 10 seconds where it was flung from (made at the prop's place, not parented).
- **The flight** (`0x10214300`): while it moves faster than `haunted_break_speed` (150), what it strikes takes its `damage` as `DMG_CRUSH` (`0x10213ef0`); slower, it is a plain prop.
- **Breaking** (`0x10213ef0`, then its Break, `0x10214010`, vtable `0x428`): while it can hurt, whatever it strikes (the world, a prop, a character) it first breaks against. One with `health` left stops thinking and its shake sound, plays `break_sound`, and breaks as a breakable prop does (CBreakableProp's Break, `0x1018fb90`): `OnBreak`, its model's gibs, its `explosion_params`, gone. One without health does not break; nor does one killed by damage, since its Break asks for health left. 84 of the 127 have health, so the knives, pans, vases and rivets are gone at their first impact (with gibs where their models have them).

The diary (`item_g_oh_diary`) sets the kitchen off from its `OnPlayerPickup` (`logic_rattlers`, then `logic_kitchenchaos` and its timers: pans, pots, platters, knives); looking at the microwave (`trigger_microve_event`) removes the brush in front of it, flings it at the pantry door with `FlingNow` and has `phys_convert` make the door a body, and the microwave in the door's trigger (`filter_activator_name` `microwave`) sets off the `env_physimpact` that throws the door open.

*OpenBL's:* a flight hurts each character once; a contact closing slower than 50 units a second is a resting one, not a collision; the break waits for the prop's next think, out of the physics step.

## Rails held until pulled free (`prop_physics_contested`)

3 in the maps (`CPhysicsPropContested`, vtable `0x1047568c`): the rusted handrails (`handrailrustedbar.mdl`) of `sm_hub_1` (two `breakable_rail`, whose `OnBreakConstraint` kills the inspection glint `broken_bar_inspection`) and `la_abandoned_building_1`. Each is a physics prop held still from its Spawn (`0x10192ab0`: motion disabled) until someone strong enough uses it:
- **Use** (its OnUseBegin, vtable `0x9c`, `0x10192e60`) asks the user's Strength, stat 1 of their sheet. Under `required_strength` (2 on all three), the infobar says `Physics_Hand_Object_Too_Heavy` and the use ends. At it or over, the rail is pulled free and the physics hand takes it as any physics prop's, if the user's Strength lifts its mass.
- **Pulled free** (`0x10192b50`), its motion is enabled and it wakes. The puller's view is punched (`CBasePlayer::ViewPunch`) by a random angle of up to 6 × `required_strength` on each axis. Their velocity gets 60 × `required_strength` back from where their body faces (along −`BodyDirection3D`). `OnBreakConstraint` fires with them as the activator, and `break_sound` plays at the rail (volume 1, attenuation 0.8: 75 dB). Once free it is a plain physics prop.
- **The HUD** shows the hand over a held rail, whatever the Strength (its context icon, vtable `0x8c`, `0x10193130`: 9 until broken).

*OpenBL's:* the punch's roll is dropped, because OpenBL's view punch has none. The push takes the body's yaw, level. Code: `PhysicsProp::use` and `pull_free` in `src/sim/props.cpp`; the hand icon in `World::use_icon`. Test: "prop_physics_contested: …" in `tests/test_map_classes.cpp`.

## Not built

- The original's first-frame rule (damage in the frame a prop was made only fires its events).
- `func_breakable`'s break sounds (not in the game: [props.md](props.md#func_breakable)).
- Ipion's own drag (an air density and each object's drag coefficient) and its contact solver.
