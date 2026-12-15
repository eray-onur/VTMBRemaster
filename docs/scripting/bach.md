# Bach

**Not built.** This page keeps what has been read of the fight, for when it is built. Bach is the Society of Leopold hunter fought in `sp_soc_4`. The map's `npc_VBach` (targetname `Bach`, `stattemplate` `Bach`, `models/character/npc/unique/Malkavian_Mansion/Bach/Bach.mdl`, `additionalequipment` `item_w_rem_m_700_bach`) is `vampire.dll`'s `CNPC_VBach` (factory name at `0x1036347b`). In OpenBL he has no class of his own yet: only `sim::Squads` names him (`src/sim/squads.cpp`).

## What he loads

His precache (`0x103637b0`) names:

- His weapons: `item_w_grenade_frag`, `item_w_katana` and `item_w_rem_m_700_bach`.
- His sounds: `Character/Boss/Bach/bach_grenade.wav`, `bach_shield.wav`, `bach_camp_warn.wav`, `bach_holy_light.wav` and `snipe_warn6.wav`.

His holy light is a discipline weapon, `item_d_holy_light` (`CDisciplineWeapon`, `0x103f2220`, referenced at `0x103656a5` and `0x103656b9`).

## His grenades

Bach does not throw his grenades from the hand. He makes one at a spawn point of the map (`0x10365860`, called with the point's name and a speed):

1. No more than one every 5 s: the time of the last is kept at `+0x6680`.
2. It finds the point by name (`FindEntityByName`, `0x100f7770`). If the map has no such point, nothing happens.
3. It creates an `item_w_grenade_frag` at the point's origin and angles, arms it (`0x103eec60` with 1), and makes it take damage (`+0x1fc` 2; `+0x210` 1 and `+0x1ec` 0 are not named yet).
4. It gives the grenade a physics object if it has none (`0x100a5ea0`), and launches it along the point's facing at the given speed.

The points are `info_node_shoot_at`s named `grenade_spawn_1` to `_10` (no `_8`), on the map's two levels. One state switch (`0x10365cc0`, a jump table at `0x10365fb4`) chooses among six calls:

| Point | Speed |
|---|---|
| `grenade_spawn_5` | 300 |
| `grenade_spawn_6` | 80 |
| `grenade_spawn_7` | -26 |
| `grenade_spawn_10` | -26 |
| `grenade_spawn_9` | 85 |
| `grenade_spawn_8` | 15: the map has no such point, so this one never comes |

`grenade_spawn_1` to `_4` are not used here. What picks the case (`+0x66a1`, `+0x669c`) has not been read.

The grenade's own code is `CWeaponThrown_Grenade_Frag`. Its `PrimaryAttack` (`0x103ee510`) lays the thrower's attack only for a player owner (`SetAnimation(5, 0)` at `0x103ee556`), and no player gets grenades in vanilla. Its blast is presumably the same `RadiusDamage` as the energy ball's ([damage.md](damage.md#blasts), `sim::World::radius_damage`), but its detonation has not been read.

## Not read

- His schedules, conditions and choice (`SelectSchedule` and the rest).
- His rifle's sniping and its warning (`snipe_warn6.wav`).
- His camping warning (`bach_camp_warn.wav`) and what sets it off.
- His shield (`bach_shield.wav`).
- His holy light's effect.
- The katana fight.
- The fight's map logic in `sp_soc_4`.
