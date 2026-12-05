# Damage, healing and death

How the player is hurt, heals and dies, as `vampire.dll` does it (read from its code; addresses are the Steam build's). Code: `openbl/sim/damage.hpp`, `sim::Player::hurt`, `trigger_hurt` and `events_player` in `src/sim`.

## Health

The **Health** stat counts damage taken: 0 is unhurt, `Max_Health` (100) is dead. `Health_Aggravated_Dmg` counts how much of it is aggravated. The entity's hit points (`m_iHealth`, what saves and the HUD show) are `Max_Health − Health`. `CBaseCombatCharacter::HealthHeal` settles it: it heals while `0 < Health < Max_Health` by `CVStatList_t::SubBase(Health, 1)`, and `OnTakeDamage_Alive` adds damage with `AddBase(Health, n)`. So `IncPredependency "Health < Max_Health"` on every power means "alive" (see [disciplines.md](disciplines.md)).

## Taking damage

`CBaseCombatCharacter::OnTakeDamage_Alive` takes a damage's points:

- The amount is Bloodlines' damage object's result (`CVDmg_t`, below) when there is one, else Source's plain float damage. Nothing happens at 0 or less.
- `HealthBuffer` (stat `0x19`, Thaumaturgy's Blood Shield: [disciplines.md](disciplines.md#blood-shield)) takes its share first (`0x10330733`): while it is not 0, the block percent the shield set (`Health_Buffer_Block_Percent`, 50) times the damage times 0.01, truncated, comes off the damage. A share smaller than what is left of the buffer is debited from it (`SubBase`); a share as large or larger is still taken off the damage whole, the buffer is set to 0 and the shield ends on the character (`0x103307e9`, by the power's name). Nothing more happens if no damage is left. OpenBL: `sim::take_damage`, the block percent kept on the character (`Character::health_buffer_block_percent`).
- With the player made unkillable (`events_player`'s `MakePlayerUnkillable`, which the tutorial sends on loading and `tutorial.py` undoes on leaving), damage stops at 75.
- Its whole points (truncated) go onto Health. Damage with any of the bits `0xC8000008` (`DMG_BURN` and three of Bloodlines' own) also goes onto `Health_Aggravated_Dmg`.
- Then `OnTakeDamage` starts the slow healing over (`BeginVampHeal_HOT`), and if Health has reached `Max_Health` the character dies (`Event_Killed`). The `events_player` entities fire `OnPlayerTookDamage` and `OnPlayerKilled` (one map uses the latter).

Plain damage, such as `trigger_hurt`'s, is not soaked at all.

## Dice damage

Weapons and falls make a `CVDmg_t`: a kind (0 bashing, 1 lethal, 2 aggravated), a number of dice, and Source damage bits. Its callback (`0x1022f640`) works out the points:

1. **The attack:** the dice are rolled at difficulty 6; damage whose source is Strength adds `Automatic_Str_Successes`. If that gives no success and is not a botch, it counts as 1. A melee blow rolled ahead (flag 8) skips this: its hits are the blow's margin ([melee.md](melee.md#resolution)).
2. **The soak:** the target's `Automatic_Soak_Successes` (Fortitude: +1 a level, `traiteffects000.txt`'s "Discipline (Fortitude)"). Unless the bits are aggravated, a roll of the target's soak feat is added, at `Damage_Info`'s `Soak_Difficulty_PC` (3) for the player or `_NPC` (7) for others (a melee blow brings the soak it rolled ahead). The soak is capped at the hits.
3. **The damage:** hits less soak, never below 0, times the target's damage filter (its template's `DamageFilter` for the kind, `DamageFilterFlame` for burns), goes on as above with the same bits.

**The soak feat** is chosen by number: from `Soak_vs_Bashing_Kindred` for vampires (or `Soak_vs_Bashing` for mortals), +1 for lethal, +3 for aggravated, and +1 more with `DMG_FALL`. That gives Bashing (Armor_Rating + Stamina + Soak_Pool), Lethal (Armor_Rating + Soak_Pool), Lethal Falling (Armor_Rating / 2 + Soak_Pool + Stamina) and Aggravated (Soak_Pool). A feat's value is the sum of its bases' current values, a base like `Armor_Rating / 2` divided.

## Hit groups

A shot is traced against the NPC's hitboxes (its model's first hitbox set, each a box in a bone's space with a group: 0 generic, 1 head, 2 chest, 3 stomach, 4/5 arms, 6/7 legs, 10 gear), as Source's `MASK_SHOT` traces are. The NPC's TraceAttack (`vampire.dll` `0x10266780`) keeps the group and scales the attack's damage by it before it is taken (so before the soak): the head times `sk_npc_head` (2), the chest, stomach, arms and legs times `sk_npc_chest`, `_stomach`, `_arm` and `_leg` (1 each), gear a hundredth; groups 8 and 9 as they are. No shipped `.cfg` changes them. The player's TraceAttack (`0x10162c60`) does the same with `sk_player_head` (2) and `sk_player_chest`, `_stomach`, `_arm` and `_leg` (1 each), with no gear case: an NPC's shot through the player's box meets the player's body's hitboxes (posed as drawn, `CharacterRenderer::kPlayerBody`) or passes them by (`game::player_hit_group_scale`). Code: `game::trace_hitboxes`, `game::npc_hit_group_scale`; the hits scaled in `sim::melee_damage`. *OpenBL's:* the hitboxes are posed as the renderer draws the NPC (`CharacterRenderer::bone_pose`); a shot through the NPC's box that meets none of them goes on past it; an NPC not yet posed is struck by its box, unscaled. Tests: `tests/test_melee.cpp`, "shots meet the hitboxes, the head's damage doubled".

**The dice** are d10s. Each die is a number 0–99 mapped to a face through `dicerolls.txt`'s weighting tables; "Normal", which the feats name, is uniform. A face of 9 (a 10) succeeds and rolls another die; a face at or above difficulty − 1 succeeds; a face of 0 (a 1) counts against. At most 250 dice are rolled. A roll's successes are successes less ones, not below 0, and a botch is no success with a 1.

## Falls

`CheckFalling` passes the speed at landing to the game rules' `FlPlayerFallDamage`. That is `(v² / (2 · sv_gravity) − SafeFallDist) / FallDistPerDmg`: the fall's height past 240 units, a die per 20 (`rules.txt` `Jumping`). The whole number of dice becomes a `CVDmg_t`: bashing under 10 dice, lethal with `DMG_FALL` from 10, applied as above.

The player falls at 600 units/s², three quarters of `sv_gravity` (`cl_showpos` in the original: 60 units/s more each tenth of a second; `rules.txt`'s `JumpGravityMultiplier` 0.75), while the formula divides by `sv_gravity` (800). So a drop of 807 units lands at about 985 units/s and counts as 606 units: 18 dice. Captured in the original (Stamina 1, no soak stats, a one-die Lethal Falling pool), six such drops took 6, 6, 10, 1, 5 and 9, a mean of 6.2. The model expects about 7; with 28 dice (the free-fall reading) it would be about 12. Landing in water hurts nothing (`Player::land` skips the damage at any water level; [movement.md](movement.md#water)). `SupernaturalFallDist` (500) marks surviving a fall as a supernatural act; not yet.

## trigger_hurt

`damage` is per second, dealt three seconds' worth at a time: the think runs `HurtAllTouchers(3.0)` and comes back 3 s later, as plain damage of `damagetype`'s bits. Captured in the original: standing in the tutorial's fire (5, a burn) took 15 aggravated on entering and 15 more every 3.0 s, until `MakePlayerUnkillable`'s 75. The fire also sets the player alight (flames round the screen's edge); not yet. Each hurt fires `OnHurtPlayer` (`OnHurt` for others), and negative damage heals. Of the 153 shipped volumes, 96 burn (`damagetype` 8). `damagevelocitymag`, `damagevelocitydir` and `damagevelocitypos` (`CTriggerHurt::HurtEntity`, `0x101c5f40`): with a magnitude, the hurt's damage info carries a force of that magnitude, along the line from the trigger's origin to `damagevelocitypos` (`damagevelocitydir` 0, worked out at spawn), away from the position (1) or toward it (other values), and the trigger's physics push applies it to a physics object touching (ragdolls, props). Characters are not moved by a damage force: `CreateDamageEffects` throws only for `DMG_BLAST` (below), so of the three maps that set a magnitude (`ch_temple_3`'s blades at 10, `hw_ash_sewer_1`'s train at 14000, `la_ventruetower_2`'s `explosion_player` at 5) only the last moves the player, and that by its `damagetype` 64. OpenBL, with no physics objects, keeps the blast's throw alone.

## Healing

**The slow healing** (`UpdateVampHeal_HOT`, players only) runs on `VampHeal_Info`:

- **Amount:** `Percent` of `Max_Health` heals (1% of 100, at least 1). `VampHeal_Type` 1 and 2 take the percentage of the damage or of what is left instead.
- **Delay:** each heal comes `Rate` seconds after the last (2). With aggravated damage left, it is `Aggravated_Heal_Delay_Percent` of that (220%: 4.4 s). Unhurt, the next look is 15 s later.
- **Order:** a heal takes the plain damage first; the aggravated count goes down with it once Health is no more than it, so aggravated damage heals last.
- **Restart:** damage restarts the clock, so healing begins 2 s (or 4.4 s) after the last hit.
- **Captured:** after the fire, the original healed 77 → 66 over 50 s (a point every 4.4 s, all of it aggravated); after falls, a point every 2 s.

**Blood** heals 10 health a point (`BloodToHealthRatio`, with `UsesRatio`). Feeding and Blood Healing's `BloodHealFunc` both heal through `HealthHeal`.

## Death

Dead, the player stops moving. The client shows `vdata/signs/death.txt`: "You've suffered a Final Death." on `interface/Pop_Ups/death`. A left click closes it once it has shown for `MinShowTime` (3 s), and it runs `ClientCommand` `disconnect`: the game ends and the main menu is as before a game (captured; [UI.md](../UI.md#signs)). In the original the camera meanwhile pulls back to circle the body as it burns away; not yet.

## Not yet

Knockbacks, burning (a burn sets NPCs alight) and the weighting tables Heavy and Light. These belong with combat. Melee blows, their defence and soak rolls and damage to NPCs are in [melee.md](melee.md#resolution). The frenzy check a big hit asks (`VampFrenzy_Info`'s `Dmg_Amount` 26, `AggrDmg_Amount` 22) is in [frenzy.md](frenzy.md).

## Death

The player's body falls limp as it dies (the player models' `ACT_DIERAGDOLL` is a ragdoll's pose: OpenBL's ragdoll, as for NPCs, from the body's last pose and speed), and `client.dll`'s camera (`0x100fe7f0`, the player's flag 0x400) circles it as the feeding camera does ([feeding.md](feeding.md#the-embrace)): the same angles, yaw turning 50 degrees a second and the view tipping down to 60, but drawn back from the eyes by `camdead_forward_base` (−50) × t ^ `camdead_forward_pow` (1), 50 units a second, through walls as that one does (`game::death_view`), eased in as the views are. The death sign then shows ([UI.md](../UI.md)). A game loaded stands the body up again.

### The damage fade

Being hit washes the screen red: `CBasePlayer::OnTakeDamage` (`0x10163020`; the fades at `0x1016330e`–`0x1016347a`) sends a `ScreenFade` (`UTIL_ScreenFade`, `0x101ce290`) for any damage more than 0, whatever its kind, with no cooldown. None is sent while a cutscene camera has the view (the player's view mode 6). Its colour depends on the disciplines in force:

| In force | Colour (RGBA) | Held | Then gone over | Flags |
|---|---|---|---|---|
| Shield of Faith | 180, 240, 255, 120 | 0.1 s | 0.05 s | in, modulate |
| else Fortitude | 180, 180, 180, 60 | 0 | 0.2 s | in |
| else | 255, 120, 120, 120 | 0.3 s | 0.1 s | in, modulate |

- **Several hits:** each adds a fade. The client averages the live fades' colours and takes the highest alpha (`CViewEffects::FadeCalculate`, `client.dll` `0x10197190`). So a zombie's bite, a point every 0.2 s, keeps the screen red from its first tick until 0.4 s after its last.
- **Modulate:** the fade is drawn with `engine/modulatesinglecolor`, which Bloodlines makes `$additive`. Its colour times its alpha is added to the picture, under the HUD (`engine.dll` `CRender::ViewDrawFade`, `0x20079560`).
- *Inferred:* a blow soaked to nothing sends none, since its damage is not more than 0.

Code: `sim::Player::damage_fade`, drawn with the screen's other fades (`World::screen_fade_view`).

What else damage shows are its effects (below).

## Damage effects

`CBaseCombatCharacter::CreateDamageEffects` (`0x10330d00`), by the damage's bits, on whoever it lands on (OpenBL: `World::take_damage_events`, the damage as it arrives, soaked or not):

- **Burning** (`DMG_BURN`, 8): the body alight where it was struck (`GetFireParticleForHBox`: `DMGFX_body_fire_emitter` on the struck hitbox's bones) for 4 to 5.5 seconds, with `environmental/fire/fire_hit.wav`; the player's screen burning at its foot and sides (`DMGFX_hud_fire_emitter`, attach type 7, `0x10163f70`) as long. OpenBL sets the whole body alight (along every bone from `Bip01`).
- **Freezing** (`DMG_FREEZE`, 16): `DMGFX_body_freeze_emitter` on the body, and for the player `DMGFX_hud_freeze_emitter` in the middle of the screen (attach type 14), with `interface/stealth_discovered.wav`.
- **Shocks** (`DMG_SHOCK`, 256): `DMGFX_body_shock_emitter`, and for the player `DMGFX_hud_shock_emitter`, with `disciplines/potence/melee_hit.wav`.

How long the freezing and shock effects last is not read: OpenBL keeps them 3 seconds. A blast (`DMG_BLAST`, 64; `0x10331144`) also throws the one struck: away from the damage's attacker (its inflictor failing that), centre to centre, or backward with neither, at the damage × 50 units a second within 200 and 1000, the vertical share tripled, handed to the character's throw virtual (slot `0x2a8`), which only `CBasePlayer` fills (`0x10171150`: added to its velocity, off the ground); NPCs are not thrown, nor is a physics object (it gets the force instead). Shipped sources: `la_ventruetower_2`'s `explosion_player` trigger (30 a second, `damagetype` 64) and the Chang brothers' thrown weapons (`item_w_chang_energy_ball`, `_ghost`: `Throwing`, aggravated, `DMG_BLAST`; the frag grenade is in the files but on no map). OpenBL (`sim::blast_throw_speed`, the viewer's damage events with the damage's attacker): the throw as the original's, played as a flying knockback (the throw animation for the side the blast comes from, the flight, the landing), which the original does not play; the Chang brothers' energy balls detonate as blasts of their item's 10 aggravated dice within 256 units ([melee.md](melee.md#npcs-throwing)).
