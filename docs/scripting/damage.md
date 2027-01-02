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

Plain damage, such as `trigger_hurt`'s, is not soaked at all. *OpenBL's:* the player's Fortitude takes a part of it ([disciplines.md](disciplines.md#fortitude-beyond)).

## Dice damage

Weapons and falls make a `CVDmg_t`: a kind (0 bashing, 1 lethal, 2 aggravated), a number of dice, and Source damage bits. Its callback (`0x1022f640`) works out the points:

1. **The attack:** the dice are rolled at difficulty 6; damage whose source is Strength adds `Automatic_Str_Successes`. If that gives no success and is not a botch, it counts as 1. A melee blow rolled ahead (flag 8) skips this: its hits are the blow's margin ([melee.md](melee.md#resolution)).
2. **The soak:** the target's `Automatic_Soak_Successes` (Fortitude: +1 a level, `traiteffects000.txt`'s "Discipline (Fortitude)"). Unless the bits are aggravated, a roll of the target's soak feat is added, at `Damage_Info`'s `Soak_Difficulty_PC` (3) for the player or `_NPC` (7) for others (a melee blow brings the soak it rolled ahead). The soak is capped at the hits.
3. **The damage:** hits less soak, never below 0, goes on as above with the same bits. In OpenBL it is first multiplied by [the target's damage filter](#the-damage-filter). A melee blow's and a shot's hits less soak are multiplied by the weapon's number as well, and taken as plain damage ([melee.md](melee.md#resolution), [a shot's](melee.md#a-shots-damage)).

<a id="the-damage-filter"></a>**The damage filter** is the target's template's `DamageFilter` for the kind, or `DamageFilterFlame` for burns. The callback works it out for every kind of dice damage, but only multiplies it into the damage object's multiplier (`+0x3c`). Two places read that: a shot's damage (`0x1026868e`) and a melee blow's (`0x10257e37`), both through `0x101c2a70`. So in the original a blast, a fall and a discipline's damage take no filter. *OpenBL's, and kept on purpose (the owner's word, 2027-01-02):* a blast, a fall and any other damage that rolls its dice take it as blows and shots do. So the 37 templates whose lethal filter is below 1 (0.90 for 22 of them) take that much less from an explosion. A discipline's damage takes none, [as in the original](disciplines.md#a-powers-damage). Until 2027-01-02 this page said the original filtered them all.

**The soak feat** is chosen by number: from `Soak_vs_Bashing_Kindred` for vampires (or `Soak_vs_Bashing` for mortals), +1 for lethal, +3 for aggravated, and +1 more with `DMG_FALL`. That gives Bashing (Armor_Rating + Stamina + Soak_Pool), Lethal (Armor_Rating + Soak_Pool), Lethal Falling (Armor_Rating / 2 + Soak_Pool + Stamina) and Aggravated (Soak_Pool). A feat's value is the sum of its bases' current values, a base like `Armor_Rating / 2` divided.

## Hit groups

A shot is traced against the NPC's hitboxes (its model's first hitbox set, each a box in a bone's space with a group: 0 generic, 1 head, 2 chest, 3 stomach, 4/5 arms, 6/7 legs, 10 gear), as Source's `MASK_SHOT` traces are. The NPC's TraceAttack (`vampire.dll` `0x10266780`) keeps the group and works out a scaled damage: the head times `sk_npc_head` (2), the chest, stomach, arms and legs times `sk_npc_chest`, `_stomach`, `_arm` and `_leg` (1 each), gear a hundredth; groups 8 and 9 as they are. No shipped `.cfg` changes them. The player's TraceAttack (`0x10162c60`) does the same with `sk_player_head` (2) and `sk_player_chest`, `_stomach`, `_arm` and `_leg` (1 each), with no gear case: an NPC's shot through the player's box meets the player's body's hitboxes (posed as drawn, `CharacterRenderer::kPlayerBody`) or passes them by (`game::player_hit_group_scale`). **The scaled damage is never taken** (checked 2026-12-08): it is the damage info's plain float, and a gun's hit carries a `CVDmg_t`, whose result `AddMultiDamage` (`0x101c2d20`) takes instead. Only the zombie's head counts, through the multiplier ([melee.md](melee.md#a-shots-damage)). The group still decides whether a hit in the head kills an NPC (its unscaled damage against its health: no blood behind it then). Code: `game::trace_hitboxes`, `game::npc_hit_group_scale`. *OpenBL's:* the hitboxes are posed as the renderer draws the NPC (`CharacterRenderer::bone_pose`); a shot through the NPC's box that meets none of them goes on past it; an NPC not yet posed is struck by its box, unscaled. Tests: `tests/test_melee.cpp`, "shots meet the hitboxes, the head's damage doubled".

**The dice** are d10s. Each die is a number 0–99 mapped to a face through `dicerolls.txt`'s weighting tables; "Normal", which the feats name, is uniform. A face of 9 (a 10) succeeds and rolls another die; a face at or above difficulty − 1 succeeds; a face of 0 (a 1) counts against. At most 250 dice are rolled. A roll's successes are successes less ones, not below 0, and a botch is no success with a 1.

<a id="carried-against-a-foe"></a>
## Carried against a foe

An item's `DmgSpecialInfo` block (read by the item loader, `0x1025a997`) makes it count against one kind of attacker: `CritterClass`, the attacker's class; `DmgModifier`, the percent of the damage that still counts (50 if not given); and `SoundFX`. One item of the game's has it: the Rune of the Third Eye, Strauss's talisman (`item_p_gargoyle_talisman`), against `npc_VGargoyle`, 50%.

- **What it does.** Whoever carries it (`GetSpecialDamageModifier`, `0x1033d9d0`, over what they carry) takes that share of what a damage by dice has left after the soak, in whole points (`0x1022fcda` to `0x1022fd25`): of 25, 12.
- **What shows.** `ApplySpecialDamageModifier` (`0x1033db30`) plays the `SoundFX` from the carrier (`Disciplines/BloodHealing_Activate.wav`) and puts the MiscFlag `Has_Special_Hit_Mod` (`0x400`) on them, which makes the [impact](#impact-effects) `special_dmg_soak`'s. The next damage that nothing carried counts against takes the flag off.

Read in `vampire.dll`, not seen running. Until 2026-12-28 OpenBL's talisman did nothing. Checked in a run with a gargoyle given its fists by a patch of the map, before [its own fight](gargoyle.md) was built: its blows cost the player 23 and 21 without the talisman, 12 each with it.

Where several things carried count against one attacker the greatest percent is used (`0x1033da9e`); no two of the game's do.

Code: `formats::ItemDef::special_damage`, `sim::special_damage`, `sim::World::special_damage`. Test: "Strauss's talisman halves what a gargoyle does, and nothing else's" in `tests/test_damage.cpp`.

## Invincible

An NPC with `m_bInvincible` set takes no damage at all. Every NPC class's `OnTakeDamage` is the troika NPC's (`0x102bed30`) or calls it (the werewolf's, the zombie's), and it returns 0 before the base's while the flag is set. So nothing floats, no pain plays, and the NPC neither remembers who struck it nor has a condition to act on: it does nothing about the blow. First, though, it fires its **`OnDamaged`** (`m_OnDamaged`, `+0x5e0c`, the output the base fires for a real hurt at `0x10265f1c`), itself the activator, at most once a moment (`+0x5d98` holds the time it last did). That is how the tutorial's Jack answers a blow: his `OnDamaged` triggers `logic_hit_jack`, which picks one of two lines ("I'd be pissed if this wasn't so cute") and shuts itself off for 12 seconds. He does not move either, since his template has `Disallow_Knockbacks` ([melee.md](melee.md#reactions)). Two others in the shipped maps do something by it: Ox (`ch_cloud_1`) and the diner's Killer (`sm_diner_1`), whose blow turns him to hate. The flag is the keyvalue `invincible`, and the input `MakeInvincible` sets it from its parameter (1 or 0; none clears it, `0x102c2a30`). Jack in the tutorial, Bruno, Mandarin, Beckett, the cabbies and others are invincible in the shipped maps. Ming Xiao's severed tentacles are invincible but as grubs ([ming_xiao.md](ming_xiao.md#the-severed-tentacle)).

The cabbies' class has an `OnTakeDamage` of its own (`npc_VTaxiDriver`, `0x103b3910`), which returns 0 and fires nothing, whatever the flag.

OpenBL: `World::hurt_npc` refuses the damage and fires the output, and `sim::Npc` takes the input. Test: "Invincible NPCs refuse all damage…" in `tests/test_ming_xiao.cpp`. Until 2026-12-28 the output was not built (its name had not been found), and one struck ran off as any unarmed NPC did: Jack fled the player's fists. Until 2027-01-01 one struck or shot by another *NPC* still turned on it: Barabus on the guards of `ch_fulab_1` ([scripted_sequences.md](scripted_sequences.md#interruptions)).

## Falls

`CheckFalling` (`0x10125db0`) passes the speed at landing, past the safe fall's speed (`sqrt(2 · sv_gravity · SafeFallDist)`, 620), to the game rules' `FlPlayerFallDamage`. The speed is `m_flFallVelocity`, the speed down as the landing move began (`0x10127633`), not after that move's gravity. That is `(v² / (2 · sv_gravity) − SafeFallDist) / FallDistPerDmg`: the fall's height past 240 units, a die per 20 (`rules.txt` `Jumping`). The whole number of dice becomes a `CVDmg_t`: bashing under 10 dice, lethal with `DMG_FALL` from 10, applied as above.

The player falls at 600 units/s², three quarters of `sv_gravity` (`cl_showpos` in the original: 60 units/s more each tenth of a second; `rules.txt`'s `JumpGravityMultiplier` 0.75), while the formula divides by `sv_gravity` (800). So a drop of 807 units lands at about 985 units/s and counts as 606 units: 18 dice. Captured in the original (Stamina 1, no soak stats, a one-die Lethal Falling pool), six such drops took 6, 6, 10, 1, 5 and 9, a mean of 6.2. The model expects about 7; with 28 dice (the free-fall reading) it would be about 12. Landing in water hurts nothing (`Player::land` skips the damage at any water level; [movement.md](movement.md#water)). The landing's step is in [AUDIO.md](../AUDIO.md#footsteps). `SupernaturalFallDist` (500), which by its name should make surviving a long fall a supernatural act, does nothing in the original: the fall is compared with it (`0x10125ff8`) and the answer is never used.

## trigger_hurt

`damage` is per second, dealt three seconds' worth at a time: the think runs `HurtAllTouchers(3.0)` and comes back 3 s later, as plain damage of `damagetype`'s bits. Captured in the original: standing in the tutorial's fire (5, a burn) took 15 aggravated on entering and 15 more every 3.0 s, until `MakePlayerUnkillable`'s 75. The fire also sets the player alight (flames round the screen's edge: [Damage effects](#damage-effects)). Each hurt fires `OnHurtPlayer` (`OnHurt` for others), and negative damage heals. Of the 153 shipped volumes, 96 burn (`damagetype` 8). `damagevelocitymag`, `damagevelocitydir` and `damagevelocitypos` (the trigger's function that hurts one entity, `0x101c5f40`): with a magnitude, the hurt's damage info carries a force of that magnitude, along the line from the trigger's origin to `damagevelocitypos` (`damagevelocitydir` 0, worked out at spawn), away from the position (1) or toward it (other values), and the trigger's physics push applies it to a physics object touching (ragdolls, props). Characters are not moved by a damage force: `CreateDamageEffects` throws only for `DMG_BLAST` (below), so of the three maps that set a magnitude (`ch_temple_3`'s blades at 10, `hw_ash_sewer_1`'s train at 14000, `la_ventruetower_2`'s `explosion_player` at 5) only the last moves the player, and that by its `damagetype` 64. OpenBL has the blast's throw alone. *Not built:* the push on a physics object touching.

**`HurtNow`** (`InputHurtNow`, `0x101c6670`). On an enabled `trigger_hurt` everyone inside is hurt one second's worth at once (`HurtAllTouchers(1.0)`), beside its regular three seconds' worth. On a disabled one it is a single strike: the trigger is enabled, a tenth of a second later everyone inside takes three seconds' worth (the think at `0x101c63d0`), and it is disabled again; a touch in between hurts nobody. `ch_fulab_1`'s lightning strikes through one that starts disabled (`strike_hurt`, 2 a second: 6 a strike), as do Prelude I's traps. Until 2026-12-25 OpenBL did not take the input, so the lightning did no harm. Test: "Damage integration: HurtNow" (`tests/test_damage.cpp`).

## Healing

**The slow healing** (`UpdateVampHeal_HOT`, players only) runs on `VampHeal_Info`:

- **Amount:** `Percent` of `Max_Health` heals (1% of 100, at least 1). `VampHeal_Type` 1 and 2 take the percentage of the damage or of what is left instead.
- **Delay:** each heal comes `Rate` seconds after the last (2). A `Duration N%` on `VampHeal_Type` in force makes it that percent (`0x101e90f0`, from `0x10324d7b`): the Heal Rate occult item's 80% gives 1.6 s ([characters.md](characters.md#occult-items)). With aggravated damage left, it is `Aggravated_Heal_Delay_Percent` of that (220%: 4.4 s). Unhurt, the next look is 15 s later.
- **Order:** a heal takes the plain damage first; the aggravated count goes down with it once Health is no more than it, so aggravated damage heals last.
- **Restart:** damage restarts the clock, so healing begins 2 s (or 4.4 s) after the last hit; not while Blood Healing hurries it (*OpenBL's*, [disciplines.md](disciplines.md#blood-healing)).
- **Captured:** after the fire, the original healed 77 → 66 over 50 s (a point every 4.4 s, all of it aggravated); after falls, a point every 2 s.

**Blood** heals 10 health a point (`BloodToHealthRatio`, with `UsesRatio`). Feeding heals so, through `HealthHeal`. Blood Healing is another matter: it hurries the slow healing ([disciplines.md](disciplines.md#blood-healing)).

## Death

Dead, the player stops moving. The client shows `vdata/signs/death.txt`: "You've suffered a Final Death." on `interface/Pop_Ups/death`. A left click closes it once it has shown for `MinShowTime` (3 s), and it runs `ClientCommand` `disconnect`: the game ends and the main menu is as before a game (captured; [UI.md](../UI.md#signs)). Meanwhile the camera pulls back to circle the body ([below](#death-1)), which burns away to a skeleton ([burning death](#burning-death)).

## Elsewhere

Melee blows, their defence and soak rolls and damage to NPCs are in [melee.md](melee.md#resolution), knockbacks in its [Reactions](melee.md#reactions). NPCs set alight: [Catching fire](#catching-fire). The frenzy check a big hit asks (`VampFrenzy_Info`'s `Dmg_Amount` 26, `AggrDmg_Amount` 22) is in [frenzy.md](frenzy.md). `dicerolls.txt` has two more weighting tables than Normal, Heavy and Light; every feat in `feats.txt` names Normal (`PCWeighting`, `NPCWeighting`), so no feat's roll uses them.

## Death

The player's body falls limp as it dies (the player models' `ACT_DIERAGDOLL` is a ragdoll's pose: OpenBL's ragdoll, as for NPCs, from the body's last pose and speed), and `client.dll`'s camera (`0x100fe7f0`, the player's flag 0x400) circles it as the feeding camera does ([feeding.md](feeding.md#the-embrace)): the same angles, yaw turning 50 degrees a second and the view tipping down to 60, but drawn back from the eyes by `camdead_forward_base` (−50) × t ^ `camdead_forward_pow` (1), 50 units a second (`game::death_view`; the original's goes through walls, OpenBL's stops at them as the [feeding camera](feeding.md#the-feeding-camera-and-walls) does), eased in as the views are. The death sign then shows ([UI.md](../UI.md)). A game loaded stands the body up again.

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

## Burning death

Kindred burn to ash as they die, the player too. `CBaseCombatCharacter::CreateCorpse` (`vampire.dll` `0x1032c0e0`) asks `0x10207df0`: the stat template's General `Has_Burning_Death`, or `Kindred` without `Disallow_Kindred_Death` (the template's bytes `+0x98`, `+0x8c`, `+0x9d`, read at `0x101d4855` and on). 31 NPC templates say `Has_Burning_Death` 1; nine (the "Smaller God" family's) `Disallow_Kindred_Death` 1. The tutorial's `TutorialShovelhead` is plain `Kindred` 1, so the raid's Sabbat burns as the Sheriff's pestilence kills him. A template that says nothing of `Kindred`, and has no parent that does, is none (every flag starts as 0: its constructor, `0x101d3895`). Until 2027-01-02 OpenBL left those as the default character's, a kindred, and the crossbow's test subject in the Fu lab burnt to ash under the Unofficial Patch, whose `CDC` template is one (the owner's report). For a burning death `CreateCorpse`:

- calls the corpse's `BurnModel` (`CBaseAnimating`, `0x10090580`, vtable slot `0x3cc`) with `GetSkeletonModelName` (`0x103408e0`): `models/character/npc/common/skeleton/skeleton_male.mdl`, or `skeleton_female.mdl` when `IsMale` says not;
- removes the corpse 10 seconds later (`SUB_Remove`, think at curtime + 10);
- plays `character/vampire burning death.wav` on the body (volume 1, attenuation 0.8, pitch 100).

`BurnModel`:

- sets the body's render fx to 27 and its burn start to now;
- gives each hitbox of the model's first set its own `DMGFX_vampire_death` effect (`env_particle`, attach type 4 `HitBox`, on the hitbox's bone). 0.1 s later each gets rate scale 0 with a ramp time of 1.5 s (`0x100fbc50`), and each is removed 1.6 s after that. The effect gives off rising red ash (`_fx1`, 50 a second), a big orange glow (`_fx2`, `ember5` at size 70) and a burst of 25 sparks (`_fx3`);
- makes a `dynamic_prop` of the skeleton, render fx 27 too, its burn start curtime + 0.5. It follows the body bone by bone (`SetAimEnt`, move type 11) and is removed 3 s after its start.

The program draws a burn when the body is first drawn, timed from the death. A player killed in first person has no body drawn until the death camera has switched to third person, a frame later. OpenBL used to drop that burn, so the player's body lay whole with no ash.

**The look** (`client.dll`, C_BaseAnimating's draw at `0x10092ddb`):

- **Fade.** A body of render fx 27 is drawn with blend 1 − (now − burn start) × 0.5, held within 0 and 1.
- **Material.** Every material with a `$basetexture` is swapped for `effects/burnpeel` (a callback, `0x10192bf0`, copies the base texture and its transform across). `CViewRender::Init` loads that material (`0x1018f7fe`).
- **Shader.** Its shader is `stdshader_dx8`'s `BurnPeel` (vertex-lit, alpha-tested at greater than 0.35, `$burntexture` `effects/burnpeel` by default). Its `ps_1_1` pixel shader (`shaders/psh/burnpeel.vcs`) does:

  ```
  alpha = blend × base.a + noise.a
  rgb   = (alpha > 0.5 ? base : noise).rgb × light
  ```

- **The noise.** `materials/effects/burnpeel` is 128 × 128 noise: alpha 0 to 33/255, colour dark embers (at most 57, 40, 24).

So as the blend falls, the skin turns to charred embers in a speckled band. It then breaks into holes and is gone once the blend is under 0.22, by 1.56 s. The skeleton within peels the same way from 0.5 s later, gone by about 2.06 s. Footage of the tutorial raid shows it: the body darkens under streaming red ash, glows orange from within as it peels, a pale skeleton stands, then crumbles away, about 2.5 s in all.

**OpenBL:**
- **Server side.** `sim::Character::burning_death` decides. On death `World::burn_body` plays the sound, tells the client (`World::take_burnings`: the body and its skeleton, by `npc_female` or the player's sex) and queues the NPC's `Kill` 10 s on (from `World::hurt_npc` and `World::kill_npc`, and `Player::hurt_events` for the player). Pestilence's victim is set burning alive first (`World::burn_model`, `TASK_BURN_MODEL`: [disciplines.md](disciplines.md#powers-aimed-at-others)); its death then plays the sound and queues the `Kill` but sends no second burn.
- **Client side.** The program calls `render::CharacterRenderer::set_burn`: the body drawn in BurnPeel (`shaders/skinned.hlsl`'s `kBurn`, the noise in the detail slot), its shadow peeling with it, and the skeleton bone-merged into it with its start 0.5 s later. It also starts the ember effects with their rate ramped down (`CharacterEffect::ramp`).
- **After a load too.** Whether a character burns stands in its clan's template and not among its stats, which are all a save keeps. `Character::take_clan_flags` reads it again for the player as a game is loaded, OpenBL's or the original's, with the rest of the template's General block: whether it soaks as a kindred, the damage filters, whether it can be knocked back. Until 2026-12-29 a loaded player had a blank sheet's instead, so in any game once loaded the player's body lay whole (the owner's report), and a mod's mortal hero soaked as a vampire.
- **The corpse keeps what it is.** The original burns a copy of the body made at death, so nothing the player's entity does afterwards reaches it. OpenBL's player body is its own corpse. A change of model while it burns (the war form's change finished at death, [disciplines.md](disciplines.md#the-war-form)) carries the burn over, with the skeleton and ornaments fitted to the new bones. Anything given to it afterwards (the frenzy's end putting back what was in hand) burns from the same start, so it is gone as the body is. Until 2026-12-19 either brought the body or the item back unburnt.
- **Lenient.** A peeled-away skeleton is not drawn (where the original removes it at 3.5 s). The body takes the pose OpenBL gives the dead: a ragdoll where a blow threw it, else held in the pose it died in (as the footage's Sabbat holds his crouch).
- **Different.** The glow does not light the skeleton (OpenBL's particles light nothing), so it stands dark where the footage's looks pale.
- **Not read.** The corpse the original burns depends on the death: a client ragdoll (`BecomeClientRagdoll`, `0x10090180`), or a static copy of the body in its last pose (`SpawnStaticCorpse`, `0x1032be80`) when the character's misc flag `0x80000` is set. The footage's Sabbat holds his crouch as he burns. Which deaths set that flag is not read.

`openbl::render::burn_fade` and `burn_pixel` (`openbl/render/burn_peel.hpp`) are the rules above.

## Damage effects

`CBaseCombatCharacter::CreateDamageEffects` (`0x10330d00`), by the damage's bits, on whoever it lands on (OpenBL: `World::take_damage_events`, the damage as it arrives, soaked or not):

- **Burning** (`DMG_BURN`, 8): the body alight where it was struck (`GetFireParticleForHBox`: `DMGFX_body_fire_emitter` on the struck hitbox's bones) for 4 to 5.5 seconds, with `environmental/fire/fire_hit.wav`; the player's screen burning at its foot and sides (`DMGFX_hud_fire_emitter`, attach type 7, `0x10163f70`) as long. OpenBL sets the whole body alight (along every bone from `Bip01`).
- **Freezing** (`DMG_FREEZE`, 16): `DMGFX_body_freeze_emitter` on the body, and for the player `DMGFX_hud_freeze_emitter` in the middle of the screen (attach type 14), with `interface/stealth_discovered.wav`.
- **Shocks** (`DMG_SHOCK`, 256): `DMGFX_body_shock_emitter`, and for the player `DMGFX_hud_shock_emitter`, with `disciplines/potence/melee_hit.wav`.

How long the freezing and shock effects last is not read: OpenBL keeps them 3 seconds. A blast throws too: next.

### Thrown by a blast

A blast (`DMG_BLAST`, 64; `0x1033113c`) throws whoever it strikes, the player and NPCs alike. `OnTakeDamage` does this before the dice are rolled, so a blast that is soaked whole still throws. Read in `vampire.dll`, not seen running.

- **Which way:** away from the damage's attacker (its inflictor failing that), centre to centre, or backward with neither.
- **The player:** at the damage × 50 units a second, within 200 and 1000. The damage is the number of its dice (`CVDmg_t::GetDmg`, `0x101faa70`). The vertical share is tripled, and the whole is added to the player's velocity (slot `0x2a8`, `0x10171150`).
- **An NPC:** a flying knockback (`0x10344f80`, kind 2), which a template with `Disallow_Knockbacks` refuses.
- **A physics object** is not thrown so: it gets the damage's force.

What blasts in the shipped maps: the `params_explosion`s ([physics.md](physics.md#params_explosion)), `env_physexplosion`, `la_ventruetower_2`'s `explosion_player` trigger (30 a second, `damagetype` 64), the Chang brothers' energy balls ([melee.md](melee.md#npcs-throwing)) and united attack, Andrei's charge, and Bach's grenades ([bach.md](bach.md#his-grenades)).

*OpenBL's:*

- **Always off the ground.** The player goes up at 200 units a second or more (`sim::kBlastLift`). The original's line goes straight away from the blast, so one level with the player's middle slides them along the floor, and one above it presses them into it.
- **Away from where it went off,** not from whoever set it off.
- **The player's flying knockback:** the animation for the side the blast comes from, the flight and the landing. The original plays none.
- **How hard an NPC is thrown:** as by a blow whose attack value is the blast's dice, 10 at most.
- **The dead:** whoever the blast kills falls limp, thrown the same way.

Until 2027-01-02 OpenBL threw the player alone, and by the points left after the soak. A blast soaked whole threw nobody: nearly every one of Bach's grenades, which have a single die. In the beach house (`sm_beachhouse_1`) the middle of the water heater is higher than the player's, so its blast pressed them into the floor. Code: `World::BlastThrow`, `sim::blast_throw`, and the program's `throw_by_blast`. Test: `tests/test_blasts.cpp`. Seen off the screen in the beach house, with the player thrown and an NPC thrown both alive and killed by it, and in Bach's fight. The Chang brothers' blasts and Andrei's have not been looked at since. Not playtested.

## Catching fire

A burn sets an NPC alight and makes it stop to put the fire out (code: `sim::World::hurt_npc`, `end_burning`; `game::NpcFires`; test: `tests/test_npc_fires.cpp`).

- **Who catches.** `CreateDamageEffects` lights an NPC only if its `CanBeSetOnFire` (vtable `+0x99c`) agrees. The troika's (`0x102ad0c0`): not while `COND_ON_FIRE` is set, and only once the time at `+0x65bc` has passed. The werewolf's, the rat's, the gargoyle's and the hengeyokai's return false (`0x103ca6b0`, `0x103ad790`; [gargoyle.md](gargoyle.md#what-does-not-touch-him), [zygaena.md](zygaena.md#his-blows)); the ghoul croucher has its own ([ghoul_crouchers.md](ghoul_crouchers.md)). The player always catches.
- **The burn held back.** Alight, the NPC keeps a copy of the damage (a queue at `+0x65a8`, its dice rolled into points) and its schedule is forced to `SCHED_TROIKA_ONFIRE` (0x151; `0x10331042`, through `0x102ae780`, which refuses it to the dead and to an NPC a script holds). `CreateDamageEffects` then returns a flag that makes `OnTakeDamage` stop (`0x1033050b`): the burn deals nothing yet, floats nothing, plays no pain and fires no `OnDamaged`.
- **On fire.** The troika's `GatherConditions` sets `COND_ON_FIRE` while any of its hitboxes' fires burns (the 18 handles at `+0xff8`, `0x102b2d0e`). Each fire lasts 4 to 5.5 s.
- **The schedule** (no interrupts): `TASK_STOP_MOVING`, the knockback expression, `TASK_ON_FIRE_INTO` (`0x102a6f70`: the fear sound, vtable `+0x7b0`, which says `Fear_Start` every time, and `ACT_BURNING_INTO`), `TASK_ON_FIRE_LOOP` (`ACT_BURNING_LOOP`, done when the sequence finishes a pass, `0x102abffe`) and `TASK_ON_FIRE_OUTOF` (`ACT_BURNING_OUTOF`). A task that fails goes to `SCHED_TROIKA_FLEE_AND_COWER_SCREAM`. The shared animations are 0.9 s, 3.3 s a pass and 2.9 s, so the loop ends about 4.2 s after the fire started, before it would go out by itself.
- **The loop's end** deals the copies through `TakeDamage` (`0x100a1250`), oldest first. Then, if the NPC still lives, each hitbox fire is turned off (vtable `+0x3c8`) and removed 2 s later (`0x100fbbb0`). Last, vtable `+0x9a0` (`0x102ad110`) clears `COND_ON_FIRE` and sets `+0x65bc` 15 s on, so it cannot catch again for 15 s.

OpenBL:

- The humans and vampires catch fire (`sim::catches_fire_class`: the troika's classes OpenBL drives as such). *OpenBL's:* the bosses, zombies, Tzimisce creations and ghoul crouchers are left out; their classes take the troika's rule (the croucher's its own, which lets it catch: [ghoul_crouchers.md](ghoul_crouchers.md#leads-not-built)), but each is driven by its own code. Those NPCs, and the classes that refuse, keep a fire from every burn, as before.
- The fire is drawn along the whole body (`DMGFX_body_fire_emitter` from `Bip01`) with `environmental/fire/fire_hit.wav`. Put out, it stops, and what it gave off is gone 2 s later.
- The NPC is held while its schedule runs: it neither fights, walks nor reacts, and no blow moves it.
- *OpenBL's:* an NPC its schedule cannot take (held by a script, a scene, a conversation, a power, a feed) is dealt the held burns at once; the original never deals them. So is one whose model has no `ACT_BURNING_INTO`. Copies dealt at the loop's end light nothing, even when the fire has already gone out by itself; the original's would light it again.
- *Not read:* the original lights only a burn that names a hitbox (its `+0x14` above 0). OpenBL lights every burn. *Not built:* the knockback expression, and fires kept in saves.

## Blasts

A blast is the game rules' `RadiusDamage` (`CSingleplayRules`, `0x10128850`), set off by a `params_explosion` ([physics.md](physics.md#params_explosion)) and by the Chang brothers' energy balls ([melee.md](melee.md#npcs-throwing)). Code: `sim::World::radius_damage`; test: `tests/test_melee.cpp`, "a blast's falloff". For each entity whose bounds meet the blast's sphere (`CEntitySphereQuery`):

1. It must take damage and be solid. It must not carry a flag the caller names (`params_explosion` uses this for `damage_players`, `_npcs` and `_breakables`; the ball names none, so its thrower and his brother are hurt too).
2. A blast in water (its point's contents, `MASK_WATER`) skips the dry (water level 0), and one in the air skips those under water (level 3). *OpenBL's:* an NPC's and a prop's water level are worked out by the player's rule (an inch above its bottom, its middle, its eyes), since only the player keeps one.
3. Its body target (`BodyTarget`, vt+`0x314`, noisy) must be in clear line of the blast, through the map's brushes alone (`CTraceFilterWorldOnly`, mask 1). Neither props, nor brush entities, nor other characters shield it: engine.dll's `CEngineTrace::TraceRay` returns after the BSP's trace for a world-only filter (`0x2006a8b9`), before the entity pass that holds the static props. A blast that goes through walls (its last argument, `params_explosion`'s flag 512) needs no line. A line that begins inside the world counts no distance.
   - The player's target (`0x10174e60`) is their feet, raised by their view's height times 0.5 to 1.
   - An NPC's (`0x102789c0`) lies between a point a quarter of the way down from its middle to its origin and its eyes, at the sum of two draws of 0 to 0.5 (a bell curve).
   - Anything else's (`CBaseEntity`, `0x1009f2c0`) is its middle (`WorldSpaceCenter`).
4. It takes the blast's dice less the distance to that target × the dice over the radius, at least 1 (`0x10128b43`), truncated (`0x10431320`), as the same kind and bits (`CVDmg_t`, `0x101fa8d0`), through `TraceAttack` and `ApplyMultiDamage`.

So the energy ball (10 dice, 256 units) gives 5 dice at 128 units and 1 at the edge. Until 2026-12-15 OpenBL's energy ball gave its whole 10 dice to the player alone, and `params_explosion` measured to each one's nearest point.

## Impact effects

What shows and sounds where a blow or a shot strikes is an effect from the impact table and the surface's impact sound. It is not a blood sprite.

- **When:** every blow that reaches its target, blocked or not (`MeleeHit`, `0x102579f0`, the same for the player and NPCs), and every shot, once for each thing a volley strikes (`RangedDamage`, `0x10268330`), end in `UTIL_ImpactTrace` (`0x101cfef0`). It sends a `CTEGunshotDecal` temp entity to the clients (`TE_GunshotDecal`, `0x10064870`). The player's swing also makes one where it meets a wall without bouncing off it, once a swing (`0x10343f96`; floors and ceilings make none). NPCs' swings meet no walls.
- **How it went** (the call's `kind`):
  - a blow: 2 (crit) it landed, 0 (norm) it landed through a block, 1 (soak) it was blocked or soaked to nothing;
  - a shot: 0 (norm) it did damage, 1 (soak) none;
  - the swing on a wall: 0.
- **The material:** the struck surface's `gamematerial` letter: a brush's texture's, a model's `$surfaceprop` (the engine fills a hull or hitbox hit on a model from it). Every player body (the seven clans') is `flesh`, F. With `kind` 1 (`DecalTrace`, `0x100a6c50`):
  - flesh, F, becomes `flesh_soak`, K; or `fortitude_soak`, R, on a victim with Fortitude's soak up (`IsFortitudeSoak`, `0x103300c0`: a Kindred with Fortitude active, anyone else with Shield of Faith active, whether it soaked anything or not); else `bloodshield_soak`, Z, with Blood Shield up (`IsBloodShield`, `0x10330220`: its HealthBuffer not spent, or the MiscFlag `Forced_BloodShield`); else `special_dmg_soak`, Q, with the MiscFlag `Has_Special_Hit_Mod`;
  - `gargoyle`, A, becomes `gargoyle_soak`, B.
  With another `kind`, F becomes Q with `Has_Special_Hit_Mod` only. The flag is up while what the victim carries counts against its attacker ([below](#carried-against-a-foe)); no shipped file's effects set it.
- **The effect** (the client's `C_TEGunshotDecal::PostDataUpdate`, `client.dll` `0x10039190`; `GetImpactParticle`, `engine.dll` `0x200cacc0`): `vdata/system/particleimpacttable.txt`'s row for the letter. The row's override for the weapon (its item name without `item_w_`) is used, else its `Default_Effect`. A letter with no row plays nothing (tile, slosh, stone...). The engine files rows by its own table of material names (`0x201a8b88`). The file's comments give stale letters for six of them: the real ones are fortitude_soak R, bloodshield_soak Z, special_dmg_soak Q, stone O, ming_xiao N, ming_xiao_tentacle U.
  - **Zombie fists** are not in the table, so a zombie's blow on flesh plays `Impact_Flesh_Emitter`: thirty drops of blood spattering out and falling, and one spray (`Bloodspray2`). The player's own fists play `ImpactFX_Melee_Generic`, claws `ImpactClaws_flesh_Emitter`; most guns on flesh `ImpactFX_Ranged_Generic`; a soaked shot `Impact_Soak_Emitter`.
- **Where:** on a character, at the hit point, following the bone of the struck hitbox (a blow's is the first, a shot's the one it meets), its x axis along the surface's normal, tinted by the light there. Elsewhere (the world, props, glass), at the server's hit point, its x axis along the normal (the client's `cl_v_combat_effects`, 1 by default).
- **The sound** (the client's `0x10038c40`): the struck surface's `<group>_<norm|soak|crit>_impact` for `kind` 0, 1 or 2, the group the weapon's `impact_snd_group` (metal, wood, blade, fist, bullet); a surface without the key has default's, as every surface starts as a copy of it. Volume 0.75 to 1, pitch 94 to 106, 75 dB. A victim with Blood Shield up is heard as `Disciplines/Thaumaturgy/Blood Shield/Hit_1` to `3` instead.
- <a id="decals"></a>**Decals:** only a bullet's impact group leaves one, so no blow leaves one. On the world (`DamageDecal`, `0x100b4ea0`, then the table at `0x101d00c4`), by the struck surface's own letter, not the soaked one: metal `decals/hits/metal/shot1` to `5`, wood `wood/shot`, glass `glass/shot` (16 units), flesh `flesh/blood` (`flesh/soak` when soaked), anything else `concrete/shot` (6.4 units, `DecalModulate`). A breakable's glass takes `decals/break1` to `3`. On a model, `flesh/blood1` to `5` (`soak1` to `5` soaked; at most 50 a model). They stay until the engine recycles them: 4,096 on the world (`r_decals`).
- **Behind the victim:** `TraceBleed` (`0x10268ef0`, in the victim's `TraceAttack`) puts blood on the walls up to 172 units on along the hit from where it struck (brushes only), for damage with `DMG_CRUSH`, `BULLET`, `SLASH`, `BLAST` or `CLUB`: 1 stain under 10, its line jittered by up to 0.1 on each axis; 2 under 25, by 0.2; else 4, by 0.3 (`decals/stains/blooda` to `bloodg`, 38.4 units). What it counts is a blow's `Dmg` dice (always under 10: 1 stain) but a shot's attack value. A gun's bits are its ammunition's (`FireBullets` puts them in the place of its `Dmg`'s, `0x10268950`): every gun bleeds but the flamethrower. None for a hit of less than a point, a blow blocked to nothing, or a shot in the head that kills an NPC. The fists' and zombie fists' `DMG_FIST` is no flag `StrToDMGFlags` knows (its names are `DMG_GENERIC`, `CLUB`, `SLASH`, `BULLET`, `BUCKSHOT`, `BLAST`, `CLAWBITE`, `BURN`, `FAITH`, `SUNLIGHT` and `SUPERCLAWBITE`, matched as parts of the text, `0x101fab10`; checked again 2026-12-07), and the claws' `DMG_SUPERCLAWBITE` is not among the five (`TraceBleed`'s mask, `0x10268f40`), so they leave none. A blow's blood on the ground is its impact's spatter (`ImpactFX_BloodSpatter_Out`): drops that lay a stain particle where they land, fading over two seconds ([particles.md](../formats/particles.md#decals)); a gun's hit on flesh by the MAC-10 or a shotgun also throws drops back that leave lasting drips.

OpenBL (`sim::impact_material`, `sim::impact_particle`, `sim::play_impact_sound`; the program's `show_impact`): the impacts of the player's blows on NPCs, props and walls, the player's shots on NPCs, props and the world, NPCs' blows and shots on the player and on each other, and where NPCs' shots meet the world (`game::NpcCombat::take_world_hits`: a miss, a flying bullet's end, a shot gone past the player's hitboxes). Decals (`sim::bullet_decal`, `sim::breakable_decal`, `sim::trace_bleed`, `sim::blood_stain`; `render::WorldRenderer::add_decal`; the program's `bullet_hole`): every bullet's hole on the world and on brush entities, the player's and NPCs', and the blood behind every character struck. They are projected as infodecals are ([maps.md](../formats/maps.md#decals-infodecal)), only onto faces that look the way the struck surface does. On a brush entity that moves or breaks (a door, a mover, a breakable) a decal lies on that entity's own faces where they were in the map and is drawn with it, and goes when it is hidden (broken); a breakable's glass (`material` 0) takes `decals/break1` to `3`, its unbreakable glass (7) `decals/bproof1`, which does not ship, so none (`CBreakable::DamageDecal`, `0x1010efe0`: decal 44 plus 0 to 2, or 52, else the base's; the base, `0x100b4ea0`, gives none for render mode 4 and `bproof1` for a non-normal render mode on material `G`). A breakable with no `material` key is glass: the key's handler (`0x1010d590`) keeps 0 to 9 and makes anything else 1, and the constructor leaves the field as the zeroed entity has it. On a prop, a physics or static one (`render::PropRenderer::add_decal`), the hole by its `$surfaceprop`'s material, projected onto its mesh in its own space so that it moves with it, the decal's `$modelmaterial` when it has one, at most 50 a prop (the oldest going: `r_maxmodeldecal`); the bullet decals are all `DecalModulate`, which props now draw (2 × texture × what is there, as on the world). On a character struck by a bullet, the player's body included (`render::CharacterRenderer::add_decal`; the program's `body_mark`), the decal for its surface's material (flesh: `blood1` to `5`, `soak1` to `5` when soaked), projected onto its mesh as it is posed then, each vertex put back in the bind pose on the triangle it lies on and carried by that triangle's nearest corner's bones, so that the mark moves with the body; at most 50 a body. *OpenBL's:* the eyes take none; flexes and cloth do not move a mark. Code: `formats::ParticleImpactTable`. Tests: `tests/test_zombies.cpp`, `tests/test_sound.cpp`, `tests/test_bsp.cpp`. *OpenBL's:*
- no tint by the light;
- an NPC's blow on the player strikes the side of the player's box facing the attacker, at its middle height (the original's melee trace was not read); the player's blow on an NPC, where the swing meets the NPC's box, on that face;
- a shot's normal is the line it came along;
- a blow on a prop strikes where the line from the player's middle to the middle of the prop's box meets it: crit if it takes the damage, else soak (the original's trace there is never filled: oddity 6);
- a shot into the world plays the surface's own `bullet_norm_impact`: the original counts it as soaked (oddity 5).

### Tracers

Every shot and every pellet, the player's and NPCs', draws a tracer (`FireSingleShot` calls `MakeTracer`, `0x10267260`, each time: the guns' frequency is 1). The server sends a `Tracer` temp entity from the shot's source to where it struck; the client (`C_TETracer::PostDataUpdate`, `0x10040a60`) draws Half-Life 2's:

- **Another's shot** (`FX_Tracer`, `0x100d9da0`): a streak of `effects/spark`, added to what is behind, 64 to 128 units long and 0.75 to 0.9 wide, running from the source to the end at 5,000 units a second, its tail finishing the run too.
- **The player's own** (`FX_PlayerTracer`, `0x100d9830`): a line of `effects/spark` 6 to 12 wide, from 0 to 8 units along the shot for 256 to 1,024 units (no further than the shot), there for 0.01 s: a frame. Its source is 4 units ahead of the eyes, half a unit down, so the line runs along the view, seen end on: hardly anything shows.
- **Neither** for a shot of under 256 units.
- **The near miss's whiz** (`Bullets.DefaultNearmiss`) is silent: the game sound is only in `scripts/sounds.txt`, which `game_sounds_manifest.txt` leaves out, and its files (`weapons/fx/nearmiss/`) are not shipped.

*OpenBL's:* the player's tracers start at the gun's muzzle and are drawn as another's shot, since the owner's word of 2026-12-30 ([CAMERA.md](../CAMERA.md#from-the-muzzle)); the original's own is left for a shot through a scope.

*OpenBL's:* an NPC's tracer starts at the muzzle of the gun in their hands as last drawn (its model's first attachment, where the flash is), in a fight as in a script. With their weapon put away it is the muzzle of a gun hung on them as an ornament (`CharacterRenderer::muzzle_frame`): the Antitribu mod's near raider in `sp_tutorial_1` fires so, and his streaks came out of his chest. With no gun at all it is the right hand. The shot itself is worked out as before, from 56 units above their feet, so what it hits is unchanged. Until 2026-12-31 a fighter's streak came from there too, the middle of the body.

OpenBL: the program's `add_tracer` and `tracer_beams`, drawn by the beam renderer; NPCs' hitscan shots to the world or the player's box (`game::NpcCombat::take_tracers`, with who fired; the program's `npc_muzzle`; test: `tests/test_melee.cpp`, the gunman). NPCs' projectiles (crossbow bolts, Celerity's slow bullets) fly as their own effects instead.

### What the original leaves dead

- **The blood sprite.** `SpawnBlood` (`0x102699e0`) calls `UTIL_BloodDrips` (`0x101cfb30`), which ends in `te->BloodSprite`. The server's `TE_BloodSprite` (`0x1005df40`) is an empty `ret`, so nothing is sent. The function the client calls for a blood spray of its own (`0x1002ebc0`) is an empty `ret` too, and its `FX_Blood` functions (`0x1002dce0`, `0x1002e730`, `0x1002f480`) have no callers. So the whole HL2 blood-sprite chain is dead: perhaps on purpose, since the impact table replaces it.
- **The German blood remap** in `UTIL_BloodDrips` has no effect (left from HL1).

### Original oddities

These look like developer slips, read from code; OpenBL does not copy what it has not built:

1. **`DMG_FIST` is not a damage flag.** The zombie fists' `Dmg` names it (as one other weapon does), but `StrToDMGFlags` (`0x101fab10`) does not know it, so their bits are 0 and `TraceBleed` leaves no wall blood for them.
2. **`TraceBleed` counts dice, not damage.** *Inferred:* it compares the `Dmg`'s number of dice with its 10 and 25, where HL2 compared the damage dealt. So it almost always puts 1 decal.
3. **A blow's `kind` starts as soak.** `MeleeHit` loads the attacker's field at `+0xa8` as the `kind` and overwrites it with 1 at once (`0x10257b7b`): left over, but harmless.
4. **A miss draws the effect twice.** The client re-traces the hit against the victim. Only when that trace *misses* does it play the flesh effect at the hit point (fixed axes, tint 0.8), and then the normal one as well. It may be meant as a fallback, but it reads as an inverted test.
5. **Shots into the world count as soaked.** The world takes no damage, so the damage of a shot into it is 0 and its `kind` 1: it plays default's `Surfaces/bullet_soak_impact1.wav`, and the surfaces' own `bullet_norm_impact` files play only for props that take damage (`RangedDamage`, `0x10268535` to `0x10268791`; *read from code, not heard in the game*). OpenBL plays the surface's own.
6. **A blow on a prop is handed an empty trace.** For what is not a character, `MeleeSwingStep` makes up a trace from the attacker's middle to the target's whose point, normal and surface are never written (`0x10343eb0` to `0x10343f1a`): the effect's material and place come from whatever was on the stack. OpenBL traces a real line.
7. **A shotgun's volley strikes once.** Each thing struck gets one impact and one `TraceAttack` for the whole volley, on the last pellet's trace (`0x10268796`); earlier pellets' walls get nothing, and a last pellet into nothing leaves the volley no impact at all. OpenBL strikes each thing once by the share of the pellets that met it, as the original does, but gives every pellet its own impact and hole.
8. **A ragdoll on the line** keeps the client from playing the effect and sound of what the shot struck (`0x1003941f`, Half-Life 2's).
9. **The impact table's odd entries:** `supershotgun` on concrete is `Impact_FX_Explosion` (the other shotguns get the shotgun emitter there), `crossbow` on flesh `ImpactFX_Melee_Generic`, `wolf_head` on flesh `ImpactFX_Ranged_Generic`. Kept, as data.
