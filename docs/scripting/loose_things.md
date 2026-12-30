# Loose things in a fight

*OpenBL's own* (2026-12-30, agreed with the owner). In the original the physics hand is for puzzles and mischief. What the player throws at someone does nothing to them (only props a map marks with spawnflag 2, such as junked cars, hurt by striking), what they carry stops every shot that meets it for ever, however small it is (in OpenBL it stopped none until now: [physics.md](physics.md#characters)), and a crate pushed at an enemy does nothing. Now barrels, crates, chairs and bins count: thrown, held up, or shoved.

**The whole of it is behind one constant:** `sim::kLooseThings` in `src/sim/include/openbl/sim/loose_things.hpp`, with every number below. How the hand takes, carries and throws, and how things are pushed, is [physics.md](physics.md)'s and stays as it was.

What a map holds in place (frozen, on a constraint, debris) never counts, and what a map calls by name is never broken nor used up to pieces by these rules: a quest may want it.

<a id="throws-that-hurt"></a>
## Throws that hurt

What the player throws, or lets go of while it moves as fast as a throw (360 units/s), hurts whoever it meets in the next 5 seconds, each once.

- **Damage:** the root of its weight in kilograms times its speed as it strikes, over 5, at most 40; nothing under 200 units/s. Bashing, soaked as any (`soaked_points`). Everybody has 100 health.

| Thrown at full speed, by Strength | 1 | 2 | 3 | 4 | 5 |
|---|---|---|---|---|---|
| A can or a bottle, 1 kg | 5 | 5 | 5 | 5 | 5 |
| A bin, 3 kg | 9 | 9 | 9 | 9 | 9 |
| A barrel, 7 kg | 11 | 14 | 14 | 14 | 14 |
| A chair, 15 kg | 11 | 18 | 28 | 31 | 33 |
| A crate, 100 kg | | | 28 | 36 | 40 |

- **What it does to them:** under 8 (before the soak) a flinch, from 8 a stagger, from 20 it can knock them down, by the chance and the 5 seconds' rest of a blow made to throw ([melee.md](melee.md#a-throw-is-won); a weapon's own chance is the common 10% here). Bosses, and those whose template has `Disallow_Knockbacks`, are hurt and go on.
- **Getting out of its way:** 0.3 s before it arrives, one who could dodge or block a blow (a melee weapon in hand, facing it: `World::can_block`) rolls their Defensive Maneuvers. With 1 success and 1 more for each 360 units/s of its speed they dodge, and it flies past; with one fewer, they raise a guard. A gunman has no dodge to play and does neither.
- **A raised guard halves it,** the player's too, and then it only makes them flinch.
- **It is an attack:** they turn on the player as after a blow, and it is a crime as a fist's is (besides the throw's own, by weight).
- **Things that can break** take the same damage from it, and it from landing: bottles and weak crates break.
- **In Elysium** (`safearea` 2) it hurts nobody.

<a id="noise"></a>
## Noise

A prop that lands within 10 seconds of the player's letting go of it is heard as their doing. In the original always as `PHYSICS_LOUD`; now by how hard it strikes:

| Speed | Noise | Heard within | Through walls |
|---|---|---|---|
| from 300 units/s | `PHYSICS_LOUD` | 500 units | yes |
| from 200 | `PHYSICS_MEDIUM` | 250 | no |
| from 101 (below, no sound at all) | `PHYSICS_SOFT` | 100 | no |

So one set down gently draws nobody from the next room. A louder landing is heard even within the second in which the original lets nobody hear another. Those who go to look go to where it landed, as before.

<a id="shields"></a>
## Shields

In a fight (someone fights the player, or did in the last 5 seconds) a carried thing at least 20 units wide and 24 tall is held close before the chest, its top below the eyes. Whatever the player looks at, up or down, it stays there; it turns with them. It is let go only when held back 24 units farther off than anything else carried, measured level. Thrown from there it flies in an arc to what the crosshair is on (within 1000 units; out of its reach, along the line there raised by 15 degrees): along the view, as from before the eyes, it would scrape the ground.

- **It stops what is shot at them** from its side, until it is used up: its weight in kilograms times 1 for cardboard, 6 for metal, 3 for wood and anything else, at least 10 and at most 150 points. A 7 kg barrel takes 42, about four pistol shots. Cardboard takes half of each shot, and lets the other half through.
- **Used up,** it is knocked from the hands, and breaks if it can. Taken up again it stops nothing more (saved games know). Anything too small for a shield stops no shots either.
- **Blasts** on its side do half.
- **A heavy melee blow** (one made to throw) from its side knocks it from the hands, and lands.
- **The weapon stays away,** as with anything carried, and with 10 kg or more the player walks and cannot run.
- **Gunmen** fire at it. One whose shots it has stopped for 3 seconds goes round for a clear one, with the move he makes round a friend in his way ([melee.md](melee.md#a-friend-in-the-way)); with no room for it he fires on.

<a id="shoving"></a>
## Shoving

- **Running into a loose thing** of 10 to 85 kg pushes it exactly as before ([physics.md](physics.md#pushing)), in a fight and out of it: maps and mods, Prelude II among them, have crates that must be moved so. In a fight the only new thing is that whoever it meets is hurt.
- **A melee blow** sends one forward: at 200 units/s, 40 more for each Strength over 1, less from 45 kg up. Before, a blow hardly moved it.
- **What it does:** half of what one thrown so would, nothing under 90 units/s, and a stagger at most. Each is hurt by a shoved thing once in 5 seconds. The player's shoves hurt only those who hate them: bumping a crate into a bystander is no attack.
- **What NPCs kick at the player** ([melee.md](melee.md#kicking-props)) follows the same rule from 10 to 85 kg. The guard halves it.

<a id="furniture-as-cover"></a>
## Furniture as cover

A heavy thing that lies loose hides who crouches behind it, and can be pushed where it is wanted. It has a switch of its own, `game::kFurnitureCover` in `src/game/include/openbl/game/furniture_cover.hpp`, which needs `sim::kLooseThings` too.

- **What counts:** a loose thing of 40 kg or more, lying still, at least 32 units wide seen from the enemy and 30 to 50 tall over the floor behind it: any taller, nobody shoots over it. There must be floor and room for the one behind it. Under 46 units tall they crouch low down behind it, from 46 up half crouched.
- **Gunmen.** The map's own cover hints come first ([melee.md](melee.md#taking-cover)). With none to use, a gunman takes the nearest such thing within 400 units, on his side of the enemy and 256 units or more from them, that hides him and that he can shoot over; one that holds his post stays there. He goes round its corners, not through it, crouches, and rises to fire over it as at a low hint. One gunman to a thing. He leaves it when it has moved 6 units, is broken or carried off, hides him no longer, or the enemy is within 128 units.
- **The player.** Q with a gun in third person takes the nearer of a wall's end and such a thing within 72 units: [wall_cover.md](wall_cover.md#behind-a-crate).
- **What is shot at it** meets it as ever: a crate the map made to break is short-lived cover (`sp_tutorial_1`'s and `sm_warehouse_1`'s have 10 health).
- **Pushing it** is unchanged ([physics.md](physics.md#pushing)).

**How many there are.** The 101 vanilla maps have about 75, most in a few places: 38 boxes in `ch_fishmarket_1`, 11 crates and the junked cars in `sm_junkyard_1`, 6 crates in each of `sm_warehouse_1` and `sp_soc_4`, 4 in `sm_medical_1`, 3 in `sp_tutorial_1`. A limit of 15 kg would add three.

*Seen in runs of the game* (`sp_tutorial_1`): a thug going behind a crate, crouching and firing over it, with the map's hints switched off; the player hidden behind one, rising, hitting him, and leaving. *Not seen:* things of 46 to 50 units, and any other map. Not playtested.

## In the code

`PhysicsProps::hurl` marks a thrown or shoved body; as it meets someone (`impact_damage`) it is in `take_hits`, and about to, in `take_incoming`. The program's `resolve_prop_hit` and `resolve_incoming` do the rest. The original's impact damage, for those few things that do any, is left out for a pair the rule covers and kept where the rule does nothing. Shields: `shield`, `wear_shield`, `knock_away`, `hold`; `shot_line` in `src/game/npc_combat.cpp`; `World::radius_damage`. *Not covered:* what is shot by those who are no common gunmen (the second Tzimisce creation, Ming Xiao) stops at whatever is held, as before, and does not wear it.

Furniture: `is_furniture`, `behind_furniture`, `way_behind`, `find_furniture_cover` (`src/game/furniture_cover.cpp`), `NpcCombat::find_furniture`.

Tests: `tests/test_loose_things.cpp`, `tests/test_furniture_cover.cpp`.
