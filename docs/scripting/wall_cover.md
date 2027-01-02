# Cover at a wall's end

*OpenBL's own* (2026-12-30, agreed with the owner). In the original only NPCs use corners: a gunman steps behind one, leans out, shoots and goes back ([melee.md](melee.md#taking-cover)). The player has no such move, though the player's models hold the same animations, never played. Now the player can do it too, in third person with a gun or a throwing star readied.

**The whole of it is behind one constant:** `game::kWallCover` in `src/game/include/openbl/game/wall_cover.hpp`. With it `false` there is no key, no option, no line in `config.cfg`, and nothing of the below happens; the tests pass either way.

## What the player does

- **Y** (`takecover`; the Keyboard page's Take Cover (Guns)) takes cover at the nearest fitting wall end within 72 units. The character runs there, faces the wall and raises the gun. Where nothing fits, nothing happens. It is never taken by itself.
- **The attack** leans out, fires once out (a quarter of a second), and stays out while it is held and half a second after. Let go, the character steps back in. A weapon whose next shot is long in coming, as the throwing star's four seconds, is waited for behind the wall.
- **Reloading** is done behind the wall.
- **Leaving:** Y again, walking away from the wall or out past its end, jumping, sneaking, a melee weapon or none, first person, a scope, a throw or a talk. So does a shot at what is behind the player. Walking along the wall goes to its other end if that is as near (a pillar).
- **The option:** the Gameplay page's Take Cover with Guns (`cl_tp_cover`, on by default). The key is Y since 2027-01-02, Q before: Clan Quest Mod Upgraded binds Q at each start. Where Y is taken, or a mod binds it at each start (Antitribu's `cl_showpos 1`), it is Q. A `config.cfg` with it on Q, or whose Q a mod had taken, moves over once; another key of the player's choice stays, and so does none (`game::Bindings::add_own`, `move_cover`; test: "Options: cover is on Y, on Q where a mod has Y, and settings with it on Q move over" in `tests/test_session.cpp`).

## What fits

`find_wall_cover` looks 24 ways round the player for an upright wall of the world or a solid prop, follows it both ways to its end, and wants:

- something that stops a bullet at chest (40) and head height (62), for at least 30 units back from the end. A step in its face up to 24 units deep, as a pillar's slab has, is the same wall;
- floor and room to stand 22 units in from the end, and a clear way there;
- room to lean out, and a clear view past the wall there.

Of several it takes the nearest whose end lies towards what the player looks at. Checked against the corners the original's makers marked for their gunmen (`info_node_cover_corner`, each tried from both sides), it finds a place at 176 of 210 in `la_museum_1`, 129 of 140 in `sm_warehouse_1`, 63 of 78 in `la_hub_1` and 144 of 158 in `la_ventruetower_1b`.

Not covered: low walls and what the map holds in place (one must crouch behind those), and doors that move. Loose crates are, below.

<a id="behind-a-crate"></a>
## Behind a crate

Y takes a loose heavy thing 30 to 50 units tall as well ([loose_things.md](loose_things.md#furniture-as-cover) has what counts), if it is nearer than a wall's end, lies within 72 units towards what the player looks at, and the way behind it is clear. The character crouches behind it; the attack rises and fires over it, and letting go goes down again. Walking back or aside leaves it, and so does its being moved or broken. It needs no sneaking and gives none.

- **The moves** are the gunmen's own at low cover: `ACT_CRUNCH_*` low down, `ACT_MIDCRUNCH_*` from 46 units up, `ACT_MIDCROUCH_*` and `ACT_RANGE_ATTACK_MIDCROUCHED_*` to aim and fire (`over_cover_moves`).
- **The eyes** and the point NPCs aim at go down with the body, 42 units low down and 24 half crouched, so those who hunt the player lose sight of them.
- **The camera** stands over the shoulder, 16 units lower and 1.4 times as far back: the character would be below the picture.

## The body

The moves are the shared ones of `move_and_ranged.mdl`: `ACT_CORNER_COVER_IDLE_*` behind the wall, `ACT_LEAN_RIGHT_INTO_*`, `_IDLE_*`, `_OUTOF_*` and `ACT_RANGE_ATTACK_LEANING_RIGHT_*`, and the same to the left, by the gun's own set and, where that lacks one, the set of a gun held alike (`cover_moves`). The steps out and in are played at twice their pace. 58 of the 59 playable bodies have them; the Gangrel's war form has not, and takes no cover. The women's own left-hand sets are of no use: they begin out and end where they stand. Women lean left with the Steyr's.

The moves carry the head 22 units aside and 10 down. The feet step out besides, 8 units to the right or 20 to the left: the gun is in the right hand, and without it its muzzle was behind the wall still.

## Who can be hit

The player's eyes and the point NPCs aim at move with the lean (`Player::set_lean`, `Foe::lean`), and shots go against the body as it is posed. So hidden, the wall stops what is fired from ahead and up to about 35 degrees aside; an NPC that walks round the corner sees and hits the player as ever. NPCs do nothing new about it.

## The camera

It looks past the wall's end from 46 units aside of the player, on the side the wall ends, and stays there as the body leans, so the crosshair does not move. The shot starts at the muzzle ([CAMERA.md](../CAMERA.md#from-the-muzzle)).

## Seen and not seen

Seen in runs of the game: `la_museum_1`, both sides of a pillar, a man and a woman, the .38, the Uzi, the shotgun, the crossbow and the throwing star, reloading, leaving by the keys; `sm_warehouse_1`, a fight with thugs, who miss the player hidden and hit them out. Not seen: the other bodies, the rifles, a wall's other end taken by the keys in the game, uneven ground. Not playtested.

Code: `game::WallCover`, `find_wall_cover`, `cover_moves` (`src/game/wall_cover.cpp`); the program's `update_cover`, `cover_animation`. Tests: `tests/test_wall_cover.cpp`.
