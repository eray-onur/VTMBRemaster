# Melee

Fighting hand to hand, as `vampire.dll` runs it. Code: `openbl/game/melee.hpp`; tests: `tests/test_melee.cpp`. The attacks' data is in the models ([formats/models.md](../formats/models.md)): each attack sequence has a direction mask, the next attack of its combo and a combo window, and hit records.

## Readying

A melee weapon's `"camera_class"` is `melee`, so readying one puts the view in third person ([CAMERA.md](../CAMERA.md)). `item_w_fists` ("Unarmed" in its print name, `anim_prefix` `fist`) is one; `item_w_unarmed`, no weapon readied, is `noswitch`. In the program, the left mouse button with empty hands takes the last weapon back, the fists at first ([Holstering](#holstering)); Z with them readied holsters them, back to unarmed and first person, as `client.dll`'s togglecamera does with a melee weapon of type `Weapon_Melee` (`inven_holster`; [CAMERA.md](../CAMERA.md)).

## Choosing the attack

An attack asks for the weapon's attack activity (`ACT_MELEE_ATTACK_<weapon>`, `ACT_MELEE_AIR_ATTACK_<weapon>` off the ground) and `0x10160f90` picks among its sequences by the movement buttons held (`m_nButtons & 0x79a`: forward 8, back 16, strafe left 512, strafe right 1024, also jump and the turn buttons), against each sequence's direction mask:

- mask −1: never picked this way (combo steps);
- mask 0: taken at once when no movement button is held, else kept as the fallback;
- any other mask: taken at once if the buttons it shares with those held are all the movement buttons held; else kept, the last one sharing forward or back, or the last sharing a strafe.

Then the one sharing forward or back, else the one sharing a strafe, else the fallback. For the fists: standing, `fists_attack_JabLeft`; moving forward, `Fists_attack_W1` (with a strafe too, the later `W2`); strafing right, `fists_attack_JabRight`; strafing left (no attack of its own), the jab; backing off, `fists_attack_jump` (its mask, 16, is the back button); in the air, `Fists_air`.

For 5 seconds after an attack, standing, the body takes the weapon's fighting stance (the fists' `fists_ready`, ACT_READY_FISTS), as footage of the original shows (a sewer fight, fists raised between attacks); then it relaxes ([CAMERA.md](../CAMERA.md#weapon-stances)).

Committed to an attack, the controls do nothing until it is over: the movement keys and jump are ignored, and the attack's own root motion carries the player instead (turned to the facing, colliding as walking does).

<a id="attacks-in-the-air"></a>**In the air** the speed the player left the ground with is kept, so an attack in a running jump flies on. The original's walk alone takes the attack's motion as the velocity (`0x1012150b`). `AirMove` (`0x10121120`) does not look at that flag (+0xd0 of the move): it makes a wish of the motion, as of the keys, and `AirAccelerate` (`0x10121000`) adds to the speed along it until that is 30 units a second. The keys do not steer meanwhile (`ACT_MELEE_AIR_ATTACK` is one of `0x10161200`'s activities), and a rise held by the jump key ends (`CheckJumpButton` returns at once, `0x101226cc`). Back on the ground before the attack is over, its own motion is the velocity again. Until 2026-12-31 OpenBL took the motion outright in the air too, and as an air attack hardly has any, a jump stopped dead in mid-air at the click. Code: `Player::move` (`driven_wish`); test: the paces' case in `tests/test_sim.cpp`.

<a id="the-lunge"></a>**It carries a player no faster than their fastest pace.** The original moves a player by a sequence's motion through the player's own movement code, not by the animation directly: while the player is under an animation's motion (the flag byte at +0x1ed8, bit 7), `CPlayerMove::SetupMove` (`0x10186120`) asks `Studio_SeqMovement` for the motion from the sequence's cycle to its cycle a frame on (`0x101863c9`) and makes that, over the frame's time, the command's forward, side and up moves; `CGameMovement::CheckParameters` (`0x1011f140`) scales the three so that together they are within `maxspeed`, which for the player is the fastest of the body's walk, run and sneak paces (208 units a second on the male bodies: [movement.md](movement.md#speeds)); and the walk (`0x1012150b`) takes the result as the velocity outright, with no acceleration or friction. So an attack whose animation leaps is held to a run:

| Attack | Its animation | A player |
|---|---|---|
| `Fists_attack_W1` | 94 units in its first 0.27 s, at up to 570 units a second | 48 units |
| `claws_attack_med` (the claws' swipe) | 100 units in 0.27 s, at up to 580 a second | 56 |
| `claws_attack_far` (the claws' leap) | 227 units, 200 of them in 0.13 s at up to 1,900 a second | 41 |
| `W2`, the jabs (66 to 79 units a second), the long right (in and back), `claws_attack_heavy` (46 units) | | whole |

An NPC's attack is not held back: its motion is applied as it is (`AutoMovement`; [The attack an NPC makes](#the-attack-an-npc-makes)), which is why the leap, made by an NPC from 210 to 268 units away, covers the ground for it and stays close for a player. Until 2026-12-07 OpenBL moved the player by the whole of the animation's motion, so the claws' second strike flew 227 units; the user's account of the original (the player does not lunge that far) is what sent the reading back to the movement code. Code: `sim::UserCommand::driven` with `driven_up` (`Player::move` scales them), `game::MeleeFighter::root_motion`; a frenzy's blows and run are the shadow's, an NPC's, and are not held. Tests: `tests/test_melee.cpp` (the claws' attacks), `tests/test_sim.cpp` (the paces).

Each attack faces where the view looks as it starts (`cl_meleefaceattack` 1; a combo's next attack too) and keeps that facing, its motion with it, while the camera turns freely around the player, as footage of the original shows (the camera swung right round during a chain of attacks, the body holding each attack's direction). Footage of the original (Chinatown, running into a chain of attacks) also shows the stop: the street scrolls on after the attack starts and slows over about a second, rather than stopping dead.

### Attacks that find their target

*OpenBL's*, agreed with the user on 2026-12-30: do not change it to match. In the original an attack faces exactly where the view looks. A player seen from behind has to line it up by eye, and most misses are of an enemy a few degrees off or a hand's breadth too far. Now an attack goes for somebody, if an enemy is about there:

- **Ahead.** The enemy most in line with the view, within 45 degrees either way; of two as much in line the nearer, and one thrown to the ground last.
- **To the side.** With a strafe key held, the enemy that way first (within 45 degrees of it; with forward held too, of the diagonal), though another stands ahead. One more than 45 degrees off the view is attacked with the attack for going forward, since that is what the player does once turned. Nobody there: the strafe's own attack, at whoever is ahead. Every attack of a combo picks anew, so a chain can go from one enemy to the next.
- **Back** does not turn the player round: in every weapon's moves it is a leap ahead.
- **A longer step.** An enemy just out of reach is stepped to, by up to 40 units more than the attack's own motion, spread until the moment it strikes furthest. The step keeps to the [fastest pace](#the-lunge), so a lunge that is held to it already gains nothing.

How far an attack reaches is read off its own swing (`game::melee_reach`: its hit records' points, the body carried by its motion at the player's pace), from 42 units for the fists in the air to 188 for the sledgehammer's leap.

It is a nudge, not a lock. The body turns there at 1,080 degrees a second and then keeps its facing as every attack does; it does not follow somebody who steps aside. The camera is not touched. Only enemies count: whoever hates the player, alive, within 60 units of their height, no wall between. For anybody else, and with nobody about, the attack faces where the view looks. A frenzy's blows, picked by the Beast, are as they were.

The whole of it hangs on `game::kMeleeAim` (`melee_aim.hpp`): false brings the original's facing back. Code: `src/game/melee_aim.cpp`; the program's `aim_attack`. The log says whom an attack goes for ("attack: fists_attack_JabLeft at thug_2, 90 away, -25 degrees off the view, a step of 5 more"). Tests: `tests/test_melee_aim.cpp`. Not playtested.

## Combos

`0x10160dc0` tells whether the attack under way is in its combo window: its cycle between the window's first and second values (0.5 to 0.9 on most fist attacks, 0.65 on the jab). An attack pressed then chains the sequence's next attack; OpenBL starts it when the cycle reaches the window's third value (0.91). Outside the window the original loses the press. The fists' chains: jab, long right, roundhouse kick; right jab, left jab, roundhouse; W1, W2 (whose next, `Fists_attack_W3`, does not exist); jump attack, roundhouse.

The next attack is found by its label, whatever its activity. The Unofficial Patch brings claws of its own (`models/character/shared/*/claws.mdl`): a chain for each way walked, of two to four attacks, standing still the longest. Only the first of each is an `ACT_MELEE_ATTACK_CLAWS`; the rest have no activity. Until 2027-01-02 OpenBL kept a combo's steps by their activity, so there each chain ended at its first swipe, Protean's claws and the Tiger's Claws alike (the owner's report). Test: "the claws" case in `tests/test_melee.cpp`, its second half only where the patch is installed.

**The next attack** may start as the last one's sequence ends. `CWeaponMelee`'s swing (`0x103e9e00`) sets the weapon's and the character's next attack times to now + the sequence's length / the playback rate. Only for an attacker who is not the player (`0x103ea2af`) is that length at least the item's `Attack_Rate`. Until 2026-12-23 OpenBL held the player to `Attack_Rate` too, counted from the swing's start: the sledgehammer's 0.74 s swing was followed by 1.26 s in which every click was lost (2.0 s), the katana's 0.27 s running attack by 0.73 s (1.0 s).

*OpenBL's:* a press that comes too early (before the combo window opens, after it closes, or in an attack that chains nothing) is kept for 0.25 s and taken as soon as the window opens or the attack ends; the original loses it. Being struck, or putting the weapon away, forgets it. Code: `game::MeleeFighter::press`. Test: "Melee integration: slow weapons swing again as the last swing ends, and an early click is kept" in `tests/test_melee.cpp`.

## Hits

### What a swing strikes

Code: `game::MeleeFighter::update`, `game::strike_meets_box`, `game::strike_overlaps`. Test: "Melee integration: the fists' attacks, as the movement keys pick them, and their combos" in `tests/test_melee.cpp`. This is the original's `CBaseCombatCharacter::MeleeSwingUpdate` (`0x10346cd0`, run each update by `UpdateCharacter`) and `MeleeSwingStep` (`0x10343020`).

**A hit record is a segment** in its bone's space: a stretch of the attack (start and end cycles), a bone, and two points, A and B. At most 20 records an attack are read.
- **Forearms, hands, a foot:** A = (15, 20, 25 or 30, 0, 0) and B = the bone itself, so the record is a segment along the bone (what the files' "value" is: A's x).
- **Fingers, a foot:** A = (1, 1, 1) and B = (−1, −1, −1), a point at the bone.
- **Other axes:** a tire iron's record runs along its z, A = (0, 0, 15).

**The swing is stepped** a hundred times a second (`ceil(dt × 100)` steps from the last update). Each step poses the attack's own sequence at its cycle, with no layers, and the feet and facing in between.
- **Active:** a record is in its stretch over a step when its start is at most the step's cycle and its end at least the last step's.
- **Points:** its segment holds `ceil(length / 6)` points, B's end first. A segment of 12 units or less is a single point at its middle.
- **Rays:** each point is traced as a ray from where it was the step before to where it is.

**What it meets:**
- **A character** (an NPC, or the player when an NPC swings) is struck when a point's ray passes through its collision box (`ClipRayToEntity` with `MASK_SOLID`) or starts in it. That box is its hull: 13 units round and 72 tall for NPCs, 16 and 72 (36 crouched) for the player. Hitboxes are not used, nothing in the way stops the swing, and there is no facing or distance test.
- **Anything else in the swing's reach** (physics props, breakables and containers with health; the gathering mask `0x22102080`) is struck when the box about the segment, then and now, meets its box. No ray is tested for these.

**Once per stretch.** Each record keeps whom it struck, and forgets them while it is out of its stretch. The original strikes at each step as it goes (`MeleeSwingUpdate`). OpenBL hands a frame's strikes to the caller after all its steps. So a record that passes its stretch's end forgets only at the next update; until 2026-12-08 it forgot at once, and a swing's last steps in its stretch could land a second blow (a bat's swing struck twice). A character struck is struck for every record whose stretch overlaps the striking one's; what the box struck is struck for every record. A blow lands with its record's reactions ([Reactions](#reactions)).

**A wall met head on** bounces the player's swing (`0x10343fa8`, for the player's class only). A point's ray meets the world (solid, window, grate, moveable) on a face that stands (normal |z| < 0.3), facing the player within 45°, within 20 units of their feet across the ground. The attack's blocked reaction plays, as when an NPC blocks it.

**OpenBL's own way:**
- The original steps 0.1 s ahead of its animation (it takes the cycle from `m_flAnimTime` less 0.1); OpenBL strikes where the swing is drawn.
- The impact effect when a swing meets the world without bouncing (`0x101cfef0`, once a swing) is not built.

What was struck takes the weapon's dice: characters through the melee roll, props as damage, which pushes them and breaks the breakable ones ([physics.md](physics.md#damage)). The program prints what it hits. (The strings `BoneHitboxVolumes` and `HitboxVolumes` are particle emitters' placements, nothing of melee.)

### The pound

Six of the sledgehammer's attacks crack the ground (event 5120, `Sledgehammer_Pound_emitter`: two rings of cracks, a flash, splinters). The original asks the weapon in the hands, not the body, for its attachment `slampoint` (`client.dll` `0x10099d63`: the active weapon, `LookupAttachment`, `GetAttachment`), and without one shows nothing. The sledgehammer's wield models have it at the head, 45 units up the shaft. The fire axe swings with the sledgehammer's moves (`anim_prefix`) but its models have none, so it cracks nothing.

Until 2026-12-31 (the owner's reports) OpenBL looked for it on the body, whose models have none, and fell back on its place: the cracks were at the player's feet, with the fire axe too. Now they are where the head comes down (`weapon_pound` in `src/app/main.cpp`; test: "the sledgehammer pounds the ground" in `tests/test_anim_events.cpp`). *OpenBL's:* on the surface under the head (up to 24 units above it and 32 below), be it a step or a crate, and lying along its slope, where the original leaves them at the head's own height and turned as the head is (attach type 6); where there is none, no cracks hang in the air.

### Slashable paintings

`prop_slashable` (`CPropSlashable`, datadesc `0x1058dba8`) is Gallery Noir's four paintings in `sm_gallery_1`. Swings reach it as they reach breakables. Its `OnTakeDamage` (`0x10193390`) takes a blow only from someone whose active weapon is `item_w_knife` (`GetActiveWeapon`): fists, other blades and guns do nothing. The blow costs health (`health` 1). At 0 or below it takes `damaged_skin` (the cut canvas) and fires `OnSlashed`, with the attacker as activator. The health never comes back, so every later cut fires again.

The order lives in the level script (`gallery.py`, `paintingSlashed`). Each painting's `OnSlashed` passes its number: `painting_0` is 0, `painting_3` is 1, `painting_1` is 2 and `painting_2` is 3. A cut before the lower numbers are cut calls `healPaintings`, which resets the count, fires `painting_healer` (the skins back, the healing particles) and costs the player a blood point. The fourth in order fires `summon_relay`: the doors lock, the summoning camera runs and the Blood Guardian appears 10 s later. In OpenBL only the player's weapon is known, so an NPC's blow never cuts (*OpenBL's*). The guardian then casts Blood Shield on itself ([disciplines.md](disciplines.md#blood-shield)). Code: `PropSlashable` in `props.cpp`.

## Resolution

What a blow does, as `vampire.dll` works it out (read from its code; code: `sim::roll_melee` and the functions beside it in `openbl/sim/damage.hpp`, `World::character`, `World::hurt_npc`; tests: `tests/test_damage.cpp`).

**The sheets.** An NPC's character sheet is its `stattemplate` keyvalue's template in `npctemplate*.txt` (`TutorialThug`, `Tutorial_Jack`), merged over its `ParentTemplateName` chain like the clans' ([characters.md](characters.md)); OpenBL falls back on `NPCGeneric` for the sheet, and on `Clear` for the General block's flags ([reactions.md](reactions.md#humanity)). Its General block says whether it is `Kindred` (which soak feats it uses) and gives its `DamageFilterBashing`, `…Lethal`, `…Aggravated` and `…Flame`, the part of each kind of damage it takes (most 1, 0.95 or 0.9 for lethal; some bosses far less). A thug has 20 health (`Max_Health`), Jack 819.

**The rolls** (`CBaseCombatCharacter::CalcAndStoreMeleeDiceRolls`, made for each defender as the blow is aimed; OpenBL rolls when the blow lands, which comes to the same):

- **Attack** (`GetRawAttackValue`): no dice. The weapon activation's `BaseLethality`, plus the attacker's value of the `Dmg`'s feat (the sum of its bases: Brawl + Strength for `Close_Combat_Brawl`), less its `SkillRequirement`, not below 0. A new Brujah (Strength 2, Brawl 1) attacks at 8 + 3 − 1 = 10 with the fists, every time, 11 with the clan's effect (`Clan (Brujah)`: `Close_Combat_Brawl` +1, [characters.md](characters.md)); Potence adds to Strength, so to this. The cvar `raw_attack_value_forced` (−1: off) overrides the feat's value.
- **Defence:** the defender's `Defensive_Maneuvers` (Dodge + Wits) rolled at `Damage_Info`'s `Defense_Difficulty_NPC` (7; the player's is 3): its successes less ones. An NPC's gains a point or more against [the same move again](#the-same-move-again), the guarding player's [their Dexterity](#a-guard-worth-raising) in dice.
- **Soak:** the defender's soak feat for the weapon's damage (`Soak_vs_Bashing`, Armor_Rating + Stamina + Soak_Pool, for a mortal hit by fists) at `Soak_Difficulty_NPC` (7; the player's 3).

**The margin** is the attack less the defence and the soak. `rules.txt`'s `Melee_Reactions` read it, each threshold "this or less" (`0x10349830`, `0x103498b0`): for the attacker, −3 blocked hard, −1 blocked, else it hits; for the defender, −3 a dodge with a counter-attack, −1 a dodge, 1 a block, 4 a staggering block, else hit and knocked back (the hit record's four reactions, one per side the victim is struck from). Missing from the file, `vampire.dll` uses −3, 0; −4, −2, 0, 2.

**Dodging and blocking** (`WasMeleeBlocked`): only a defender holding a melee weapon (`IsHoldingMeleeWeapon`; for NPCs, their `additionalequipment`: the tutorial's thug with a baseball bat, the shovelhead with claws) and facing the attacker (in front of it) dodges or blocks, when the defender's reaction says so. It is then not knocked back, and a blow with a margin of 0 or less does nothing; one with a margin over 0 (a block at 1, a staggering one at 2 to 4) still does all its damage (`DamageWentThrough`, `0x10349650`; the branch at `0x10257cb3`). OpenBL does so for the blows NPCs block (`sim::avoided_damage`; until 2027-01-01 a block stopped everything); a blow the player's raised guard blocks does nothing but its Potence ([below](#a-guard-worth-raising), *OpenBL's*). Everyone else takes it whatever the margin. (A virtual check on the defender, vtable +0x510, also has to pass; OpenBL takes it as being alive.)

**The damage** (the damage callback, with `CVDmg_t` flag 8 for blows rolled ahead): the margin is the hits, at least 1, with no further roll; the defender's `Automatic_Soak_Successes` and, unless aggravated, the soak rolled above (at most the hits) come off them. So the soak roll counts twice, against the margin and against the damage. What is left is raised to the attacker's Potence level if it is less ([disciplines.md](disciplines.md#potence)), then **multiplied by the weapon's number**, the first of its `Dmg`, and by the defender's damage filter, and goes onto its health. `MeleeHit` says so itself: "Final damage:  DamageInflicted (%f) * (BaseDamage (%f) + DamageModifier(%f)) * Multiplier (%f)" (`0x10257e9f` to `0x10257eb6`; the modifier is the value of a stat the `Dmg` names, 0 for most). The product goes into the multi-damage's plain float (`0x1072cb40`), and as that carries no `CVDmg_t` (`0x101c28ab` leaves its pointer empty), it is what `OnTakeDamage` takes (`0x10330687`). `Automatic_Str_Successes` is added only when the damage's source is Strength itself, not a feat. With the fists, the new Brujah does about 16.7 a blow to the tutorial's thug (two defence dice and one soak die at 7): two blows kill him. Nearly every blow lands; a margin of 4 or less needs the thug to roll 6 or more successes.

The numbers of the vanilla weapons:

| Number | Weapons |
|---|---|
| 1 | the bosses' own (the Gargoyle's, the werewolf's, the Sheriff's, Ming Xiao's, the Tzimisce creations') |
| 2 | fists, claws, knife, baseball bat, baton, tire iron, severed arm, fire axe, torch |
| 3 | katana, occult blade, sledgehammer, the zombies' fists |
| 4 | bush hook |

Until 2027-01-01 (the owner's report: melee much weaker than in the original) OpenBL left the number out, in the belief that the blow's `CVDmg_t` took the float's place. A bush hook, which asks for the most skill (`SkillRequirement` 10), was then the weakest of them: about 4.5 a blow on the thug for a character of Strength and Melee 3 together, where the original does 18. Enemies' blows on the player lacked it too.

**Hurt and killed,** an NPC fires `OnDamaged` (itself the activator, `0x10265f1c`; an invincible one too, though it takes nothing: [damage.md](damage.md#invincible)), and at 0 health `OnDeath` (the player as activator): 417 `OnDeath` outputs in the shipped maps (the tutorial's counters and popups among them). The program prints each blow: the rolls, what the defender does, the damage and the health left.

The fists' activation: `"Dmg"` `2 Bashing Close_Combat_Brawl DMG_FIST`, `BaseLethality` 8, `SkillRequirement` 1, `knockback_chance` 0.3. (`MeleeDamageScalar` in `rules.txt` is Ming Xiao's.)

**In the way.** Living NPCs stand in the player's way as Source's human hull, 26 units across and 72 tall (`contents::Monster`, part of the player's mask as in Source's `MASK_PLAYERSOLID`; `World::trace`): walking into one stops a hull's width short of it, as a wall does, and the use ray stops at it. The dead let the player through, as do rats, prone NPCs and taxi drivers. Makers, cameras, payphones and newscasters are not characters at all: no sheet, no blows.

### The same move again

An NPC learns the player's moves (`CalcAndStoreMeleeDiceRolls`, `0x1034656e`; read, not seen running). Its own debug line says it: "Added Defense Bonus of %d since player is using the same move on this NPC".

- **What it remembers.** Each NPC keeps the last five moves of the player's aimed at it (`+0x6028`): the attack's sequence, how often, and when last. A move not among the five takes the place of the one seen longest ago, and starts as often as the least seen of them (`0x1028b190`).
- **What it gains.** Against a move seen less than 3 s before (`defense_bonus_max_time`), as many points as it was seen more often than the least seen of the five, at most 10 (`defense_bonus_cap`; `0x1028b300`). They are successes, not dice: they come straight off the margin. The first two times it has none, the third 1, the fourth 2.
- **What it means.** The same jab over and over is soon dodged, blocked or countered. A combo's blows are moves of their own, and so are the attacks with each way walked: changing them, or waiting 3 s, keeps the defence down.

Only the player's moves count, not an NPC's at the player or at another NPC. OpenBL (`sim::MoveMemory`, `roll_at_npc`) notes a move once for each swing, prints the bonus, and forgets it all with a map change or a load.

## Reactions

What the NPC does, on screen (code: `game::NpcActions`; tests: `tests/test_melee.cpp`). Each is a chain of activities found through the NPC's model and its includes (a thug's come from `models/character/shared/male/*.mdl`), played from the start; their root motion moves the NPC in the world, swept as its hull against walls and other NPCs, and at the end of the chain the NPC is back to its idle. The renderer plays what `EntityState::sequence` names in place of the idle.

**Knocked back.** Each hit record has four reaction slots, by the side of the victim the blow comes from: in front, at its right, behind, at its left. Each holds up to four activities (a count at +40 of the record), one picked at random; a side with none takes the front's (`CBaseCombatCharacter::GetKnockbackActivity`). An NPC whose template has `Disallow_Knockbacks` is not knocked back at all, by a blow or a shot (`MeleeHit`, `0x102579f0`, asks the victim's vt+0x518, `0x103482e0`, which reads it): the tutorial's Jack, the zombies, and the bosses (Bach, the Sheriff, the Tzimisce, Andrei's beast, Bishop Vick and others). OpenBL kept to this for shots only until 2026-12-28. An NPC struck is turned square to the blow on that side (+180°, +270°, +0° or +90° from the blow's direction). So the fists' jab knocks a man it meets face on back (`ACT_KNOCKBACK_SMALL_HIGH_BACK`, about 33 units), one struck from behind forward; `W2` and the roundhouse kick throw him (`ACT_KNOCKBACK_FLYING_INTO_*`). A flying knockback throws the NPC (`m_KnockbackVelocity`, set at `0x102a0290`): away from the attacker over the ground at 220 + 180 t units a second and up at 200 + 110 t, t a tenth of the attacker's raw attack value (`GetRawAttackValue`: Brawl + Strength with the fists). A new Brujah (t 0.3) throws a man 274 and 233 units a second, about 0.6 s in the air and 160 units away at 800 units/s²; a strong one (t 0.8) about 260 units, as footage of the original shows (a Nosferatu's punch throwing a man several metres, who lies about a second and gets up). In the air the NPC plays the throw (`ACT_KNOCKBACK_FLYING_INTO_*`), then the flight's loop, swept as its hull; on the ground the landing, which ends with it getting up. Struck against a wall it stops there and drops (`ACT_KNOCKBACK_FLYING_WALL_HIT`, `_FALL`, `_LAND`).

**Blocking** plays `ACT_BLOCK_` or `ACT_BLOCK_HEAVY_` and the held weapon's `anim_prefix` (`baseballbat_block`; the claws' prefix `claw` is plural in the activities, `ACT_BLOCK_claws`), facing the attacker. Blocked (the attacker's reaction blocked or blocked hard), the player recoils: the attack's blocked activity (`ACT_BLOCKED_REACTION_LEFT`) in the weapon's form (`_fists`), played as an attack, so the controls wait for it. An NPC warned as the blow is aimed (`MeleeRollAndSendNotice`, [below](#npcs-fighting-back)) dodges or raises its guard, and a fighter that the blow still reaches blocks it, as [The NPC's dodge](#the-npcs-dodge) has it. An NPC not fighting that avoids a blow plays a block, or `ACT_DODGE_ATTACK_` or `ACT_DODGE_` in the weapon's form, as it is warned or as the blow lands. (*OpenBL's:* the original's takes the same schedules as a fighter, being only required to be free to act, `0x1028a190`: [the dodge](#the-npcs-dodge).) With the fists' attack value a block is rare: the tutorial's thug needs four successes on his three dice.

**Who is thrown, and when** (read in `vampire.dll`, not seen running):

- **The attack decides** (in OpenBL it only may: [a throw is won](#a-throw-is-won)). A blow throws only if its hit record names an `ACT_KNOCKBACK_FLYING_INTO_*`. Among the shared weapon models these are the finishers and the spins: the fists' `W2` and roundhouse, the knife's spinning kick, the claws' and the tire iron's heavy blow, the third blow of each katana, sledgehammer and Sheriff's sword combo, and the bush hook's far, heavy and third swings. Each such record has 2 in its byte `+0xba`; no other record there has, nor in any of the game's models (104 records throw; the 1,356 others have 0, 1 or 255).
- **It must land.** A blow dodged or blocked knocks nobody back (`0x10257f9b`).
- **An NPC** is refused it by `Disallow_Knockbacks`, when dead, when not free to act (`0x1028a190`), when held or fed on (`0x102c1170`), or when its model has no such sequence (`0x102a01b0`). The lighter knockbacks stop after some hits in a row ([below](#hits-in-a-row)).
- **A thrown NPC that flies into another** throws that one too ([below](#knocked-over)).
- **The player is never thrown by a blow in the original.** `TranslateFlyingKnockbackActivity` (`0x10344c80`) gives the player `ACT_KNOCKBACK_NORMAL_HIGH_*` for each `FLYING_INTO_*`: a stagger on the ground. Only a blast lifts the player ([damage.md](damage.md#thrown-by-a-blast)). *OpenBL's, and kept on purpose (the owner prefers it, 2026-12-28):* a throwing blow throws the player as it throws an NPC, with the tumble, the fall and the getting up. Do not change it to match. Since the same day it is no longer every one of them, for the player or an NPC: next.

<a id="on-sloping-ground"></a>**On sloping ground.** What a knockback, a stagger or a getting-up moves an NPC by is level, as the sequence has it, and the NPC follows the ground: up with it, and down by up to a step (`NpcActions::update`, `game::grounded_height`; an attack's own step that ends at someone too). Until 2026-12-30 it kept the height it had. On the thin-bloods' beach (`sm_pier_1`) a stagger up the slope put Copper or Julius some 2 units into the sand, and their next step dropped them through it onto the flat floor 30 units below, where they fought on, in sand to the waist. The other half of it was in the traces ([maps.md](../formats/maps.md#a-box-in-a-displacement)); one already down there, in a game saved before, comes up again as they walk. Tests: "staggering over sloping ground, an NPC stays on it" in `tests/test_melee.cpp`. In runs of the fight, someone fell in five of eight with the old behaviour, and nobody in seven with the new.

<a id="the-flinch"></a>**The flinch** (read, not seen running). Besides any knockback, whoever is struck jerks for a moment, over whatever else their body is doing (`CBaseCombatCharacter::DamageFlinch`, `0x103229d0`; code: `sim::World::flinch`, `anim::AnimationPlayer::flinch`; tests: "a character struck jerks, three times at once, but not the dead" in `tests/test_damage.cpp`, "a jerk from a hit, up in a tenth of a second and down in three, three at once" in `tests/test_animation.cpp`):

- **When.** At the end of every `TraceAttack` (an NPC's `0x10266780`, at `0x102669f2`; the player's `0x10162c60`, at `0x10162e68`): each blow neither dodged nor blocked, each shot (once, however many of its pellets met them) and each blast, whether it hurts or not and whether or not they may be knocked back; and each discipline's hit with a [`Flinch`](disciplines.md#knocked-back). Not the dead, nor Ming Xiao (`m_bNoFlinch`, `+0x730`, set by her constructor alone, `0x10390f92`).
- **Which.** `ACT_HIT_HEAD` or `ACT_HIT_TORSO`, evenly, wherever the hit was, with the pose parameter `hit_yaw` at the way it came against the way they face, up to 30 degrees off. The people's shared models have both, men's and women's; a model without them shows nothing.
- **How.** Three at a time (`m_Flinch`, `0x10099690`); one more takes the place of the first to end. The client (`client.dll` `0x10097be8` to `0x10097d84`) lays each one's first frame over the finished pose, by the sequence's bone weights, up in 0.1 s and down again in 0.3 s.

Until 2026-12-28 OpenBL had none, this page saying that the models lacked the sequences: whoever may not be knocked back, Jack for one, stood a blow or a shot without moving.

<a id="a-throw-is-won"></a>**A throw is won** (*OpenBL's*, by rules the owner agreed to on 2026-12-28, having found throwing people about too easy). In the original each throwing blow that lands on an NPC throws it, and the fists' `W2` is there for whoever holds forward and right as they click. In OpenBL a throwing blow that lands throws by a chance, the same for the player and NPCs, whichever strikes (`sim::throw_chance`, the program's `wins_throw`):
- **The weapon's `knockback_chance`.** Item files give it to 17 weapons: the sledgehammer 0.9, the bush hook 0.6, the bat, the torch, the severed arm and the zombies' fists 0.4, the fists 0.3, the tire iron, the baton and the claws 0.1, the fire axe 0.05. The original reads it into the item's data (`0x1025a41f`, `+0x50370`) and nothing more was found that uses it, only its copying (`0x1025c20c`). A weapon with none (the knife, the katana) has 0.1.
- **Strength against Stamina.** 0.1 more for each point the attacker's Strength is over the victim's Stamina, 0.1 less for each under. Potence counts, being Strength.
- **Lost, it staggers:** `ACT_KNOCKBACK_NORMAL_HIGH_*` for `ACT_KNOCKBACK_FLYING_INTO_*`, as the original does for the player (`0x10344c80`). It still knocks back whatever the [hits in a row](#hits-in-a-row).
- **Not twice at once.** One thrown, by whatever threw them, is not thrown by a blow again for 5 s, only staggered.

Thrown every time, as before: whom a blow kills, a shot from near enough, a blast, one [flown into](#knocked-over), a boss's named knockbacks, and the blows of the Sheriff and of the bat he becomes. The program prints the chance at each such blow ("throw 30%: staggered").

What it comes to: over the 215 fighters the maps arm with fists, claws, knives, bats and the like, zombies aside, a throwing blow throws a player of Stamina 1 41 times in 100 on average, of Stamina 3 22 and of Stamina 5 6. The strong ones stand out: downtown's bat thugs have Strength 5 (`DowntownThug`), so 80 in 100 at Stamina 1 and 40 at 5. A player of Strength 2 throws with their fists 29 times in 100 over the 160 templates.

<a id="hits-in-a-row"></a>**Hits in a row** (`m_iHitBuildupCount`, `+0x6064`; read, not seen running). An NPC's class counts the blows struck at it (`0x1029f800`, called at the end of `MeleeHit` whatever came of the blow: landed, dodged or blocked, and whoever struck it). Asked whether a blow may knock it back (`0x1029fec0`), it says no once the count is over `npc_hit_buildup_amount` (2), unless the blow's hit record throws (its byte `+0xba` is 2). The blow is counted after it is asked, so the first three knock it back and a fourth light one does not: it takes the damage and goes on with what it was doing, its own swing too. The count starts anew when a swing of its own is 80 % through (`melee_swing_completion_percent`, `0x10346e43`), and as it spawns. So nobody is held helpless by quick light blows: a fighter gets his swing in; and one who never swings (a gunman, an unarmed man) stands every light blow after the third. A shot does not ask the count (`0x1029fbe0`).

OpenBL: `NpcCombat::may_knock_back`, `count_blow`, `note_swing`, for the player's blows and NPCs' on each other. The program prints "(stands it)" at such a blow. *Not built:* the count is not kept in saves, as the original's is.

<a id="knocked-over"></a>**Knocked over by a thrown one** (read, not seen running). While an NPC flies, touching another NPC notes it (`CAI_BaseNPCTroikaKnockbackTouch`, `0x1029ff40`), and the flight's task (`0x102a0870`) throws that one, unless it is in a flying knockback itself, in the air or lying after one (`0x10344da0`: activities `0x8b` to `0x93`). It is turned to face the one that struck it, whichever side that was, and plays `ACT_KNOCKBACK_FLYING_INTO_FORWARD` (`GetKnockbackActivity` with no hit record, `0x10344afb`). It flies the way the thrown one flew, as if thrown at an attack value of 1 (`0x102a02cf`): 238 units a second over the ground and 211 up, some 125 units. It takes no damage and makes nobody its enemy, and it can throw the next one in its way. The rest of [what refuses a throw](#reactions) holds: it must be alive, free to act, not held, with the sequence in its model. The player is not thrown by it, and the dead throw nobody: they fall as ragdolls. Only the world stops a thrown one, by a face that is no floor and is met within 45° of head on.

OpenBL: `NpcActions::fly`, `take_bowled`, `bowl`; the program's `bowl_over`, which prints "thug_2 flies into thug_3". Until 2026-12-28 a thrown NPC took a person for a wall: it stopped there and slid down them. A knockback or a throw also plays out now before an NPC runs, takes shelter or looks into a noise, as the original's schedules for them have no interrupts; before, one that ran when struck cut its knockback off at once. *OpenBL's:*
- One whose template has `Disallow_Knockbacks` is not thrown by it: the original does not ask here, so there a man thrown into the tutorial's Jack throws Jack.
- The thrown one loses the part of its speed that went into the other and goes on with the rest; what the original leaves it was not traced. On top of one who is not moved, it lands.
- Any wall stops a thrown one, at whatever angle it is met.
- In the air, an NPC neither dodges nor blocks, and only another throw changes its flight.
- A thrown NPC struck from the side or behind is turned square to that side, as for the lighter knockbacks; the original turns every thrown one to face the attacker (`0x10344b2f`).

**Dying.** The original's NPCs die as ragdolls (`ACT_DIERAGDOLL` is a single pose to start one from); with no physics yet, OpenBL throws the dead NPC as a flying knockback, away from the blow (`ACT_KNOCKBACK_FLYING_INTO_` the knockback's direction), and holds the landing where it lies (frame 15 of its 90). Footage of the original shows the dead lying flat and the melee weapons they held dropped beside them (not yet).

### The weight of a blow

*OpenBL's*, agreed with the user on 2026-12-30: do not change it to match. In the original a fist and a sledgehammer land alike. Now, as a blow lands, the player's swing and the reaction of whoever is struck stand still for a moment, and the camera jolts the way the blow went. Only those two stop; everybody else, and the sounds, go on.

| | Still for | The camera |
|---|---|---|
| A blow of the player's | 0.04 s, up to 0.07 for a heavy weapon | 0.4 degrees, up to 1 |
| One made to throw (a combo's last) | 0.03 s more | 0.5 more |
| One that kills | 0.02 s more | 0.3 more |
| Soaked to nothing | 0.03 s | 0.25 |
| Blocked by the NPC, or by the player | 0.04 s | 0.3, 0.4 |
| Blocked by the player [on time](#a-guard-worth-raising) | 0.12 s, the attacker too | 1.2 |
| One the player takes | 0.03 to 0.07 s, by the share of their health it costs | 0.5 to 1.7 |

No blow holds longer than 0.12 s. How heavy a weapon is comes from its item file, by `BaseLethality` or `knockback_chance`, whichever says more (tire iron 0.1, fists 0.3, katana 0.56, sledgehammer 0.9 of 1), and 0.2 more for each level of [Potence](disciplines.md#potence-felt). A swing through several people is felt once, as the heaviest of its blows. The jolt is over in about a fifth of a second. It moves the picture alone, not where the player looks or aims, and only in third person, where hand-to-hand fighting is seen.

- One who is struck and plays no reaction (a boss who stands the blow, a zombie, the dead going limp) is not held; the player's swing is.
- An NPC whose blow lands on the player is not held, only the player's reaction to it.
- The time a guard counts as [on time](#a-guard-worth-raising) is not stretched by it, nor anything in a frenzy.

*The original* has a jolt of its own, for blows the player takes. It is not built. The view is kicked at random on all three axes, by up to 10 either way, or 50 for the first blow in 5 seconds (as a gun's recoil counts them: a kick of 1 swings the view a little over a degree) (`0x10160a60`, with `player_damage_kick_knockback_scalar` 10, `melee_flinch_time` 1 and `melee_flinch_big_time` 5), and by up to 10 times the seconds the knockback lasts when one knocks the player back (`0x101606e0`). *Read, not seen running.* OpenBL applies such a punch in first person alone, so it would only show with a gun in hand.

The whole of it hangs on `game::kMeleeWeight` (`melee_weight.hpp`). Code: `src/game/melee_weight.cpp` (`BlowFeel`, on the player's clock), `NpcActions::hold`, `render::EntityState::sequence_paused`; the program's `feel_blow` and `feel_struck`. Tests: `tests/test_melee_weight.cpp`. Not playtested.

## NPCs fighting back

NPCs holding a weapon for hand-to-hand fighting fight the player (code: `game::NpcCombat`; tests: `tests/test_melee.cpp`). That is their `additionalequipment` item whose damage goes by a close-combat feat (`sim::melee_item`: `Close_Combat_Brawl` for fists and claws, `Close_Combat_Melee` for knives, bats and swords; the claws' `item_type` is `hidden`), when their model has the weapon's attacks. Activities name the weapon by its `anim_prefix` in capitals, or that plural: `ACT_MELEE_ATTACK_TIREIRON`, `ACT_READY_BASEBALLBAT`, `ACT_RUN_CLAWS`. The baton is the exception: its file says `baton`, which no model has a sequence for, and its class's activity table (`CWeaponMelee_Baton`, `0x10673b48`) is the tire iron's, so OpenBL reads its prefix as `tireiron` (`sim::Rules::load`). Until 2026-12-28 its ten holders (the cops of Santa Monica and Hollywood, downtown's parking guards, the Ventrue tower's) counted as unarmed and ran when struck, the 68 NPCs who carry one besides a gun never drew it, and the player could not wield one. In the tutorial: the thug with the baseball bat and the clawed shovelhead (the thug with the .38 shoots: [NPCs with guns](#npcs-with-guns)); not Jack. Across the maps, `item_w_fists` arms 85 NPCs (zombies, thugs such as sm_warehouse_1's `thug_outback`, the pier's vampires) and the claws 31; `item_w_unarmed` (no `anim_prefix`) arms none. Without a weapon's run or ready sequence (the undead models have only `ACT_MELEE_ATTACK_FISTS`), an NPC runs and stands with `ACT_RUN` and `ACT_IDLE`. A model with no attacks of its weapon's but plain `ACT_MELEE_ATTACK` ones fights with those. Andrei's beast is the only such model in the game: his `fist` item meets a model with no `_FISTS` ([andrei.md](andrei.md#what-he-is)). *Inferred:* the beast fights in the original, and these are the only attacks his model has; the original's lookup for this case was not traced. The monsters' own weapons name no `anim_prefix` at all (`item_w_tzimisce3_claw`, `item_w_gargoyle_fist`, `item_w_manbat_claw`, …): their bearers fight with the plain `ACT_MELEE_ATTACK` ones alone. Some NPCs hold no `additionalequipment` but what their template's starting kit gives them (`items.txt`'s `StartingEquip`), which `vampire.dll`'s Troika `Activate` leaves in hand when the key is empty, "0" or `item_w_unarmed`: the Tzimisce runners' claws, which OpenBL puts in their `additionalequipment` ([andrei_blood.md](andrei_blood.md#the-summon-the-piles-the-runners)). The first Tzimisce creation (`npc_VTzimisce`) fights with its kit's claws by AI of its own ([tzimisce.md](tzimisce.md#the-first-creation)). *Not built:* the same for the other monsters armed only by their kits (`npc_VTzimisceHeadClaw`, the Gargoyle, Ming Xiao, the Hengeyokai, ManBat), whose classes have AI of their own not yet read. The 58 `npc_maker_zombie`s of hw_cemetery_1 name an `item_w_fists_zombie` that no item file defines: their zombies come unarmed ([NPC makers](#npc-makers)).

**The zombie fists** (`item_w_zombie_fists`) strike with the fists' attacks whatever their file's `anim_prefix` says: the original's class for them has the fists' activity table (`0x103e5b40`: `ACT_MELEE_ATTACK` is `ACT_MELEE_ATTACK_FISTS`). Bloodlines Prelude's file leaves the prefix blank, so its Ash Rivers had no attack in OpenBL and ran when struck. **The Sheriff's sword** (`item_w_sheriff_sword`) is the other weapon whose file does not name its activities: its `anim_prefix` is `sheriff_sword`, its class's table (`0x10670110`) names them `_SHERIFFSWORD` ([sheriff.md](sheriff.md#the-sheriff-in-the-office)).

**Half health.** An NPC hurt that is left at half its health or under fires `OnHalfHealth`, itself the activator, each time and for the killing hurt too (`CAI_BaseNPC::OnTakeDamage_Alive`, `0x10265f2b`). No shipped map uses it; the Preludes do (Ash's spell and escape in `bp_chateau_1`, the tortured dudes).

**Joining.** Struck by the player, an armed NPC that hates them fights at once. One that does not is made no enemy by the blow: it takes shelter, unless the crime or the map's `OnDamaged` turns it ([reactions.md](reactions.md#struck); until 2026-12-28 any armed NPC fought at once). One that hates the player (`player_reaction` `D_HT`) joins once it sees them, as its senses have it ([perception.md](perception.md#eyes-and-ears): its seek distance and view cone, stealth, Obfuscate), and turns toward the player's noises it hears. What it does then is the melee's: [NPCs in a melee](#npcs-in-a-melee).

**Found.** An NPC that takes a new enemy fires `OnFoundPlayer` if that enemy is the player, then `OnFoundEnemy`, itself the activator. The original does this in `CAI_BaseNPC::GatherEnemyConditions` (`vampire.dll` `0x10270d24`, on `COND_NEW_ENEMY`; members `+0x5e9c` and `+0x5e54`). It skips both for an NPC with its flag 0x20000 at `+0x5d8c`, which OpenBL does not read. In OpenBL a new enemy means: the player seen by a hater, being struck by the player, joining a fight, or a switch to another foe it fights at once. Being struck again by the enemy it already has is not new. An `npc_maker`'s child carries the maker's outputs: in the tutorial's sneaking lesson, `thug_maker`'s thug runs `logic_failed_thug` (the "detected" popup, then the lesson again). OpenBL fired neither output until 2026-12-07 (`found_enemy` in `src/game/npc_combat.cpp`; test in `tests/test_feeding.cpp`).

**Fighting.** Not reacting to anything, the NPC turns to face the player (360° a second) and does what the [melee](#npcs-in-a-melee) has it do: runs up (`ACT_RUN_<weapon>`; by the map's node graph when it cannot go straight, [AI graphs](../formats/ai_graphs.md#pathfinding), to each node itself unless the next is straight ahead, and on by the way it has when it loses sight of the player for a moment) at its sequence's speed going forward (the `move_yaw` blend's animation at 0), as the player's hull swept against walls, NPCs and the player, up 18-unit steps; moves about the player; attacks. Footage of the original shows a tire iron swung every 1.5 to 2.8 s.

**Its blows** strike as the player's do (its hit records' rays through the player's hull, once a stretch: [What a swing strikes](#what-a-swing-strikes)) and are rolled the same way the other way round: the NPC's attack value (its weapon's lethality, plus Melee + Strength for a bat, less the skill required), the player's defence and soak rolls at the player's difficulties (3). Landing, they take the damage off the player's health (`Player::hurt`, which the tutorial's unkillable player survives) and knock the player back by the side struck, as NPCs are, the controls waiting until it is over; a flying knockback throws the player as NPCs are thrown (away from the attacker, harder for its higher attack value): the throw (`ACT_KNOCKBACK_FLYING_INTO_*`), the flight's loop while in the air, and once down the landing, which lies a moment and gets up again (`ACT_KNOCKBACK_FLYING_LAND`). Of the two families answering these activities with equal weight, OpenBL plays the gut one (`knockback_flyinggut_*`): footage of the original (Ming Xiao's tentacle) shows the thrown player tumble, lie on his back about 1.5 s with the legs up, and rise in half a second, as `knockback_flyinggut_land_back` does; `knockback_flying_land` sits up at once. The landing's first frames carry on from the flight (the legs still up from it), so it is never played from standing. Footage of the original shows the player knocked down by a tire iron.

**The guard.** TAB (`+wpn_secondaryatk`, "Toggle attack mode" in `kb_act.lst`) held with a melee weapon readied raises the guard (`ACT_PREBLOCK_fists`). `vampire.dll` counts the player as blocking (`WasMeleeBlocked`, `0x10160e90`) while the player's activity is `0x1154` or `0x52`. A blow from in front (the half the player faces, as for NPCs) that the dice say is dodged or blocked is: the player plays the block (`ACT_BLOCK_fists`, `_HEAVY_` staggering), dodge or dodge with a counter-attack (`ACT_DODGE_ATTACK_fists`, whose own blow strikes), and takes nothing; blocked, the NPC recoils (its attack's blocked reaction). Blows from the side or behind are never blocked. With the bat thug's attack value of 6 a guarded Brujah blocks most of his swings. Activity `0x52` is `ACT_BLOCK`: while a block plays the player still counts as blocking, so a second attacker's blow is met too (until 2026-12-29 OpenBL's guard was down for that half second). OpenBL adds rules of its own: next.

<a id="standing-in-the-guard"></a>**Standing in the guard.** The player does not walk while guarding. The original picks the player's pose anew each frame (`0x1016bb50`, from `0x1016c295`), and with the guard key held it is the guard (`SetAnimation(0xd)`), which takes the speed over the ground away each time (`0x10165091`: the velocity set to 0, 0 and its own upward part). While a block plays (`0x52`, `ACT_BLOCK_HEAVY`) or a blow is thrown back, the body's animation alone moves the player and they cannot jump (`0x10161200`). The guard can be raised only on the ground (`0x10160ec0`). As the speed upward is kept and `CheckJumpButton` does not ask about the guard, a jump still leaves the ground, straight up, and the guard is down until the landing. OpenBL: `UserCommand::guard`. Until 2026-12-31 (the owner's report) the guard was only a pose, and the player walked and ran in it, and guarded in the air.

#### A guard worth raising

*OpenBL's*, by rules the user agreed to on 2026-12-29: do not change them to match. In the original the defence is rolled alike with the guard up or down; the guard only lets a good roll count, so it stops the weak and not the strong. Nothing was found that gives the bonus the loading tip promises ("a bonus to Defense. This bonus is equal to your Dexterity"); the defence feat has a line for a `Defense_Mod`, commented out in `feats.txt`, and `vampire.dll` does not know the name.

- **Dexterity.** A blow from in front at a raised guard is rolled with the player's Dexterity added to the defence's dice, as the tip says (`sim::guard_dice`). They are rolled at 3, so each is worth some 0.7 off the margin.
- **On time.** The guard raised a quarter of a second or less before the blow lands, the blow is always blocked, whatever the dice. The key must have been up for half a second before: hammering it does not do (`game::Guard`; on the player's clock, so Celerity gives more time).
- **Thrown off.** Whoever is blocked on time staggers back (`ACT_KNOCKBACK_NORMAL_HIGH_BACK`), and for 1.5 s neither dodges nor blocks. Bosses (the template's `Boss`, the map's `is_bossmonster`) and those who may never be knocked back (`Disallow_Knockbacks`, the zombies too) are blocked but do not stagger.
- **Got through.** A blow that the dice let through the guard does half its damage and neither throws nor knocks back: the player plays the heavy block, and the guard stays up through it while the key is held. (Knocked back, the player would take the rest of a combo in full.)
- **Giants.** The werewolf, the Gargoyle, Zygaena, the Sheriff's bat, Andrei's beast, the two Tzimisce creations and Ming Xiao with her tentacles strike through any guard, on time or not: half the damage and no throw, but never none, and they knock the player back (`game::strikes_through_guards`).

As before, the guard is no help against blows from the side or behind, shots, or blasts. And Potence's points, times the weapon's number, come through it ([disciplines.md](disciplines.md#potence)).

**Losing the player** (`NpcCombat`'s memory of them; the original's enemy memory and `SCHED_TROIKA_CHASE_ENEMY_LKP`). An NPC fighting that no longer sees the player keeps where it last knew them: their true place for 2.5 s more (Source's free knowledge, `AI_DEF_FREE_KNOWLEDGE_DURATION`), then the last place seen, moved to where a noise of theirs is heard. It runs there (the schedule's path to the enemy's last known position, tolerance 24 units), walks on along the way the player was going (1 s of their speed when last seen for a fighter hand to hand, 1.25 to 2.5 s for a gunman: `TASK_GET_DIRECTED_PATH_TO_ENEMY_LKP`, `TASK_WALK_PATH_HUNT`, along the node graph), looks about for 3 to 6 s (`ACT_ALERT_FIDGET_AGRO_LOOKAROUND_<weapon>`, the plain one, or `ACT_ALERT_FIDGET_LOOKAROUND`), idles up to a second, waits 10 to 30 s and looks about again, as the schedule re-runs (a gunman chooses anew). That is a fighter's every time and a gunman's chase; a gunman may wait, take cover, walk or flank instead ([Out of sight, out of reach](#out-of-sight-out-of-reach)). The squad's is built: while its squad sees the player, a lone hunt is broken off and the NPC runs at them, and a squadmate's sighting is its own news of where they are ([squads.md](squads.md)). The Tzimisce's second creation has them all ([tzimisce.md](tzimisce.md#in-combat-1), `NavGraph::directed_point`). A minute unseen (Source's `AI_DEF_ENEMY_DISCARD_TIME`, 60; both numbers Source's defaults, not read from `vampire.dll`) it gives up: it hates the player still and fights again on sight, but is no longer fighting (cops are counted out of the pursuit and stop hating, and some give up sooner: [reactions.md](reactions.md#cops)) nor alert, and stands where the hunt ended (the original's idle schedule resumes there, a patrol path where it has one). A chase stuck for 1.5 s looks for its way again with the link it could not walk kept off ([AI graphs](../formats/ai_graphs.md#pathfinding)); a hunt's chase stuck 4 s hunts where it stands (*OpenBL's*; a way not found at all is the original's `COND_ENEMY_UNREACHABLE`: [below](#out-of-sight-out-of-reach)). The "scouring the area" `NPC_STATE_HUNTING` with its `SCHED_TROIKA_HUNT_*` schedules is behind `debug_allow_npc_hunting`, 0 in the shipped game, so no NPC does it. The program prints the steps ("combat: thug_outback loses sight of the player").

**The run itself** (*OpenBL's*, both since 2027-01-02). A step goes no further than the next node of its way: a longer one went over the node, the next step back, and so on for good, always moving and so never stuck. At 30 frames a second a szlachta's step is 14 units and a running man's 6, and a node is come by within 2. And a run that has not got on by 24 units in 1.5 s counts as stuck as well, for two fighters who met stepped aside before each other and slid back for ever. Held up by another NPC, it goes through them as the walkers do ([the walk](scripted_sequences.md#the-walk): until 8 units clear, 6 s at most; not through the player, nor through whoever it fights, nor through one who stands where it is going); held up by the world, it looks for another way. Test: `tests/test_chase.cpp`.

**Warned.** As the player's swing begins, each NPC it is aimed at (within 100 units, in front) that can dodge or block is rolled for then (`MeleeRollAndSendNotice`); the blow uses that roll when it lands. One whose roll is a dodge dodges, and one whose roll is a block raises its guard, as below.

### The NPC's dodge

The notice (the troika NPC's vt+0x4f0, `0x1029fa50`) sets `COND_BEING_ATTACKED`, then `COND_SHOULD_DODGE` for a dodge (vt+0x514, the troika's, always allows it) or `COND_SHOULD_BLOCK` for a block. A second hook that sets `COND_SHOULD_DODGE` on its own (vt+0x4f4, `0x1029fb70`) is never called.

- **When.** Free to act (`0x1028a190`: alive, and in no choreographed scene, nor a script that cannot be interrupted; this page had it as fighting, `NPC_STATE_COMBAT` with an enemy, until 2026-12-28, a misreading) and in one of these activities (vt+0x938, `0x1029f940`, asked of `m_Activity`, the plain activity before its weapon's), it takes `SCHED_TROIKA_MELEE_DODGE` at once: standing, walking or running, landing, attacking (`ACT_MELEE_ATTACK`, `_2COMBO`), stepping back, struck (`ACT_HIT_HEAD`, `_TORSO`), the small, normal and big knockbacks (none of the flying ones), a combat move, ducking or side-stepping. Otherwise (blocking, recoiling, a flying knockback, a kick, a fidget) the condition waits for its next choice, where the dodge comes second, after waiting its turn ([With a place](#with-a-place); the humans' `0x10386030`, the Chang brothers' `0x1036d933`, Ming Xiao's `0x10396297`, the runners' `0x103c44f1`). `COND_SHOULD_DODGE` also interrupts nearly every melee schedule (the attacks, feints, idles, advances and waits). Nothing times a condition out: it is kept until the NPC's next schedule begins. The choice reads it, and every schedule begun clears all of the NPC's conditions (`SetSchedule`, `0x10280e50`, which also prints "Schedule: %s"), so a schedule begun otherwise (struck, a hunt's next step, a gunman's choice out of sight) drops it; an NPC with no enemy has them cleared too (`0x1027be60`). The Gargoyle, the Hengeyokai and the Sabbat leader clear it at every think (their `GatherConditions`, `0x10378df0`, `0x103803d0`, `0x103a77f0`), so they dodge only at once.
- **The dodge** (`TASK_STOP_MOVING`, `TASK_MELEE_DODGE`; CNPC_VHuman's start `0x103848dc`, run `0x10384b40`). Turned to the attacker, it plays the dodge the blow's attack names (the sequence's dodge activity, [models.md](../formats/models.md): `ACT_DODGE_DUCK` on `katana_attack_Left_Right2`), else `ACT_STEPBACK`, in its weapon's form (the shared `dodge_stepback`, `dodge_duck`). It faces the attacker throughout. A duck lasts until the blow's swing is over (`IsMeleeSwingOver`). A step back lasts half its sequence while the attacker's roll against it stands (`GetMeleeDiceRolls`), its whole sequence when not.
- **The counter** (`TASK_MELEE_DODGE_ATTACK`, `0x102a733f`). After a step back, if the roll was a dodge with a counter (`Melee_Reactions`, [Resolution](#resolution)) and its model has `ACT_DODGE_ATTACK` in its weapon's form, it plays that, facing the enemy. The `*_dodge_attack` sequences have hit records (0.167 to 0.5 of the sequence, 94 to 135 units ahead), so the counter strikes as an attack does. Every weapon has one but the baseball bat: `baseballbat_dodge_attack` names no activity, so the bat's holders never counter. Otherwise, or after a duck, the schedule fails into `SCHED_TROIKA_MELEE_IDLE`.
- The NPCs' `ACT_DODGE_<weapon>` sequences (`baseballbat_dodge`) are the player's: no NPC asks for `ACT_DODGE`.

OpenBL (`NpcCombat::warn_dodge`, `npc_brawl.cpp`) does this for every fighter hand to hand. *OpenBL's:*
- The roll is kept until the swing is over.
- A failed dodge goes to the next choice, not straight to the idle.
- The counter makes the attack's sounds.
- A model without the dodge's sequence does not dodge.
- Under Celerity the swing's end is counted on the world's clock as on the player's.

**The block.** The notice sets `COND_SHOULD_BLOCK` only (vt+0x510, the troika's, always allows it). The condition interrupts nearly every melee schedule (the attacks, the kick, the feints, idles, advances and waits; not a dodge or a block, whose only interrupt is losing the enemy), so the next choice comes within a tenth of a second. There the block comes after the dodge (the humans' `0x1038605f`).
- **The guard** (`SCHED_TROIKA_MELEE_PREBLOCK`: `TASK_STOP_MOVING`, `TASK_MELEE_PREBLOCK`, `ACT_PREBLOCK` in its weapon's form, `0x1038498d`). It faces the attacker until the attacker's swing reaches every one of its hit windows, then its next choice at once, which cuts the guard's sequence off. The run (`0x10384cd8`) reads the attacker's animation as it is (the enemy's +0x9c, its sequence +0x6f0 through `GetSeqDesc`, its cycle carried on from its last animation time), and ends when that sequence has no hit records (the swing over: an idle, a walk) or its cycle has passed every record's start; it waits only when the sequence cannot be read at all (no model). A next swing begun while the guard is up holds it to that swing's windows. Its schedule's only interrupt is losing the enemy.
- **The block.** A blow it avoids that still reaches it (the melee damage, `0x10257c97`, calls the victim's vt+0x4f8 for every avoided blow, dodged or blocked: "BLOCKING DODGE", "BLOCKING STAGGER") makes an NPC free to act (`0x1028a190`, as for the dodge) block at once (`0x1029fcf0`). A staggering block (the roll's reaction 3) takes `SCHED_TROIKA_MELEE_BLOCK_HEAVY` (`ACT_BLOCK_HEAVY`, `0x10384978`); any other `SCHED_TROIKA_MELEE_BLOCK` (`ACT_BLOCK`, `0x10384966`). So a dodge whose blow still reaches the NPC turns into a block. The block lasts until its sequence ends or 0.3 s after it began (+0x1564; the run, `0x10384c4e`), facing the enemy. The heavy block then plays the counter (`TASK_MELEE_DODGE_ATTACK`), with no roll asked.
- Then the attacker's own hook (vt+0x4fc) makes it recoil ([Reactions](#reactions)).

OpenBL (`NpcCombat::warn_block`, `blocked`). *OpenBL's:* an NPC not fighting, or without the block's sequence, plays its reaction ([Reactions](#reactions)) rather than these schedules; the guard counts the windows of the swing it was warned of, by its start and length, not the attacker's live animation, so a next swing gives a new guard from its own warning rather than holding this one.

**A gunman's dodge** (`SCHED_TROIKA_COMBAT_DODGE`, `_DODGE2`, `_DODGE_WAIT`, `_DODGE_FLANK`; not built). The ranged choice asks for it after the hint and cover schedules (`0x102b7cf0`, after `0x102b7690`) when they found nothing, and only while `debug_allow_dodge` is set: "Allows or disallows NPC dodging when no cover nodes are found". Its default is 0, so no gunman dodges in the shipped game, and OpenBL leaves it out. Set, it would go:
- **A pending dodge** (NPC flag 0x800 of +0x14b8, cleared as read): seven times in ten it waits (`_DODGE_WAIT`: faces the enemy and idles a second), and sets the one-shot flag that makes the next out-of-sight choice a flank ([Out of sight, out of reach](#out-of-sight-out-of-reach)). Otherwise it flanks (`_DODGE_FLANK`) and puts off its next dodge by 15 s.
- **Otherwise**, seeing the enemy, past its next dodge time (+0x65a4), with capability 0x2000 of +0x5b84, without NPC flag 0x20000 of +0x14bc and with +0x6435 clear: its next dodge comes in 10 to 20 s. Six times in ten it takes `_DODGE`: waits 0.2 s, finds lateral cover from the enemy, may dive (`TASK_ATTEMPT_DIVE`), and runs there with relaxed animations. Otherwise it takes `_DODGE2`, the same with the nearest cover.

Not yet: NPCs with no weapon do not fight; NPCs do not path round obstacles (they walk straight at the player); the weapons the dead drop (footage: the tire iron picked up, "Item Gained: Tire Iron"); what `knockback_chance` (0.3 for the fists) decides (`KnockbackPreventTime`, 5 s, is only for the player's view kick, `0x10160a60`); ragdolls; the defence bonus; NPCs' poses are not saved (their sheets are: [openbl_saves.md](../formats/openbl_saves.md)).

## NPCs in a melee

What an NPC that fights hand to hand does while it sees the player, as `vampire.dll`'s melee schedules have it (code: `src/game/npc_brawl.cpp`, `NpcCombat::brawl_think` and `brawl_act`; tests: `tests/test_melee.cpp`). Read from `SelectScheduleMeleeCombat` (`CNPC_VHuman`'s `0x10385e40`, which the vampires share; the Chang brothers' `0x1036d800`), the tasks' `StartTask` and `RunTask` cases in `CAI_BaseNPCTroika` (`0x102a1910`, `0x102aacf0`), and the schedules, which the DLL keeps as text. The program prints each change ("combat: thug_2 moves about the player").

### Places

The melee manager gives out the places in a melee (`0x1025d880`-`0x1025e0ae`; code: `game::MeleePlaces`). The DLL makes three managers, "Normal", "Player" and "Boss", of two places each; every NPC is given "Normal" as it spawns (`0x10298c57`) and nothing asks for another, so **a map has two places**: two NPCs fight and the rest wait.

- **Taking one** (`CanEnterMelee`, `0x10385ab0`): its own if it has one, a free one, else the place of the member farthest from its enemy, if that one is farther than the asker. So one that comes nearer than a fighter takes that fighter's place. One holding a gun does not ask from farther than 200 units, nor for 5 to 10 s after leaving.
- **Leaving** (`MustLeaveMelee`, `0x10385d70`; a human's choice only): its place taken, or 200 units off with both places full. One with a gun besides leaves 7.5 to 15 s after it came ([The second weapon](#the-second-weapon)).
- The dead, the hidden and those who no longer know where the player is give up their place (OpenBL's).

**Without a place** it waits its turn:

| Schedule | When | What |
|---|---|---|
| `SCHED_TROIKA_WAIT_FOR_MELEE_ADVANCE` | farther than 300 units | runs up to 100 to 164 units |
| `SCHED_TROIKA_WAIT_FOR_MELEE_CHEER` | a human, three times in four, not nearer than 100 | stands by for 1 to 3 s, in its idle or its fidget (`TASK_MELEE_CHEER`); ends if the player comes within 36 units |
| `SCHED_TROIKA_WAIT_FOR_MELEE` | else | a combat move round the player for 1 to 3 s, toward 100 units from them |

and asks for a place again as each ends.

### The attack an NPC makes

Each attack sequence names the distances it is made from (the sequence's `+716`, `+720`: [models.md](../formats/models.md)) and the boxes its swing passes through, in the attacker's space as it starts. An NPC's attacks are those of its weapon's activity that answer no movement key (attack directions −1): `tireiron_attack_slash`, where the player's is `tireiron_attack_slash2`; `knife_attack_npc_Slash`. `ChooseMeleeAttackSequence` (`0x10347180`) keeps those

- made from this distance: the attacker's origin to the victim's middle, over the ground;
- whose own movement nothing but the victim stops (by more than 8 units; OpenBL also asks that no other fighter stands in the way);
- whose swing passes through where the victim stands, taken as straight ahead (a box of the sequence's meeting the victim's);

and picks one by their activity weights (`ChooseSequenceFromList`, `0x10348100`). The attack moves the attacker by its root motion, and the attacker turns to keep facing its victim through it (`0x102ab2b2`). Some of them:

| Weapon | Attack | From | Carries it |
|---|---|---|---|
| Chang blade | `attack_FlipKick` | 33 to 62 | 4 |
| | `attack_far_spin` | 70 to 118 | 48 |
| | `katana_attack_far_roll` | 160 to 198 | 119 |
| | `attack_Run` | 150 to 192 | 160 |
| | `attack_jump` | 205 to 233 | 174 |
| Chang claw | `claws_attack_short` | 35 to 51 | 6 |
| | `claws_attack_far` | 39 to 92 | 49 |
| | `claws_attack_jump` | 149 to 213 | 173 |
| Tire iron | `tireiron_attack_slash` | 12 to 84 | |
| | `tireiron_attack_hack2` | 0 to 85 | |

**The attack condition** (the melee weapon's, `0x103ea7e0`), with *least* and *most* the nearest and farthest any of its attacks is made from:

| Condition | When |
|---|---|
| `COND_CAN_MELEE_ATTACK1` | facing the victim (within about 45°), its last attack over, the victim open to attack, and an attack found as above |
| `COND_TOO_FAR_FOR_MELEE` | farther than 1.2 × *most*, or than 256 units if that is more |
| `COND_TOO_FAR_TO_ATTACK` | farther than *most* |
| `COND_NOT_FACING_ATTACK` | not facing |
| `COND_TOO_CLOSE_TO_ATTACK` | nearer than *least* |
| `COND_TOO_FAR_TO_ATTACK` again | the victim open to attack, but none found (`0x103eab06`): it stands between its attacks' distances, or the way of each is blocked. Nearer than a quarter of its attacks' middle distance (the mean of their boxes' middles ahead, within *least* and *most*) it is `COND_TOO_CLOSE_TO_ATTACK` instead |

**No pause between attacks:** the weapon's next attack time is the swing's end (`0x103e9e00`). What spaces them is the victim: a player knocked back is not open to attack until the knockback is over and `knockback_no_attack_time` (1 s) more (the player's knockback sets the time, `0x101606e0`; the weapon's condition asks it, `0x10160f60`). An NPC victim is always open. Code: `NpcCombat::player_knocked`.

**The knockbacks these attacks name** (`ACT_Knockback_biguppercutleft`, `ACT_Knockback_smallhighleft`) exist in the models only under the shared weapon names (`ACT_KNOCKBACK_BIGUPPERCUTLEFT_MELEESHARED_ONEHAND`, `_TWOHAND`), which the weapon classes' activity tables fall back on: a victim's reaction is looked for as its weapon's, plain, then shared (`MeleeMoves::reaction`, `NpcActions::react`). Without that fallback a Chang brother's blow never knocked the player back, and he struck again at once from where he stood.

### With a place

Each time what it does ends, in this order (a human's; the Chang brothers' own choice has only the lines marked *):

1. Its place lost: it waits its turn (above).
2. `COND_SHOULD_DODGE`, `COND_SHOULD_BLOCK`: the dodge*, the guard ([The NPC's dodge](#the-npcs-dodge)).
3. `COND_SHOULD_KICK`, `COND_SHOULD_STEPBACK`: the kick, the step back (`ACT_STEPBACK`, facing the player).
4. `COND_CAN_MELEE_ATTACK1`*: the attack.
5. Not too far*: `SCHED_TROIKA_MELEE_IDLE`, up to four combat moves of half a second to a second round the player, 80° to 120° off its facing, to the side away from the other fighter (the manager's, `0x1025df40`; either side when alone). No room to either side: it stands facing the player half a second. Cut short when it can attack, and when the player is too close or too far.
6. Too far, a friend between it and the player: `SCHED_TROIKA_MELEE_CIRCLE_ADVANCE`, two combat moves round them. (A Chang brother teleports instead*: [chang_brothers.md](chang_brothers.md).)
7. 100 units off or more*, or the player above or below it by 64 units for 3 to 4 s: `SCHED_TROIKA_MELEE_ADVANCE`, a run to within 36 to 100 units, cut short when it can attack and after 2 to 3 s.
8. Else*: `SCHED_TROIKA_MELEE_ADVANCE_SLOW`, closing in at the combat move's pace, until it can attack or the player is 200 to 264 units off.

**The step back** is wanted (`GatherMeleeConditions`, `0x102b2570`, ten times a second) once it has attacked since its last one, or 3 s after it: a time in five while the player is too close, and a time in eleven while it is in reach with nothing to strike with.

**The combat move** (`ACT_COMBATMOVE_<weapon>`; the shared `combatmove` of `meleeshared_onehand.mdl` for most): a looping sequence blended by `move_yaw` (the direction of travel against the facing, to the right positive), 35 units a second forward and 46 sideways, the NPC facing the player throughout. Room for a move is asked first (`0x102a1650`: 40 units a second ahead and 64 to the side, for the move's time; OpenBL also asks for a floor under its end). A weapon's activities fall back as the weapon classes' activity tables do: the Chang blade's on the katana's, then the shared one-handed ones.

**The Tzimisce runners** (`npc_VTzimisceRunner`) choose for themselves. They have no kick, step back or leaving, and no combat moves. They stand facing the player where others circle, and run at a player more than 256 units off. Every knockback is their uppercut ([andrei_blood.md](andrei_blood.md#their-choice-in-the-melee)).

**Where OpenBL differs.**

- The melee kick (`SCHED_TROIKA_MELEE_KICK`) is not built. Its condition asks a flag of the weapon held that was not traced to any weapon, and in play NPCs are seen to kick only at doors (the door schedules, also not built: OpenBL's NPCs open them).
- A schedule's interrupts are looked at ten times a second, as its conditions are gathered; damage ends what the NPC does (the knockback takes over).
- **The idle's moves are cut short only by a condition come up since it was chosen.** The original's schedule is cut short by one that holds: with the player nearer than its nearest attack it would start over ten times a second, each time to either side. OpenBL lets the move run.
- **A combat move's direction is turned to** (270° a second), not jumped to; closing in stops 34 units from the player (the hulls meet at 29).
- `COND_ENEMY_UNREACHABLE` and `COND_ENEMY_OCCLUDED` are OpenBL's own hunt ([Losing the player](#npcs-fighting-back); built from the original's choices: [below](#out-of-sight-out-of-reach)), which goes on from 2.5 s after sight is lost; an NPC touching the player knows where they are whichever way it faces.
- An NPC and the player moved into each other are moved apart.
- Whether a blow knocks the player back at all is OpenBL's (below, "Not yet").

### Out of sight, out of reach

What an NPC does in a fight when it cannot see the player, or cannot get to them, is each class's own choice in the original (code: `src/game/npc_occluded.cpp` and `NpcCombat::update`; tests: "Out of sight: the shares a gunman's percent_occluded keys make", "a gunman that loses sight of the player waits, takes cover, walks, flanks or runs" and "a fighter that sees the player but cannot reach them takes cover" in `tests/test_melee.cpp`). OpenBL builds the humans' choices. The monsters each need their own, checked as each is built.

**Out of reach** (`COND_ENEMY_UNREACHABLE`). An NPC holds the player out of reach when no way to them, or to where it last knew them, is found (`RememberUnreachable`; OpenBL: `NavGraph::path` finds none). It holds that until the player is 120 units from where they were then (`IsUnreachable`, `0x102741e0`), and for 3 s at most.

**A fighter hand to hand** (`CNPC_VHuman`'s melee choice, `0x10385e40`, which the vampires share).
- **Out of sight** (`0x102b6fe0`): it does not ask the shares. It runs to where it last knew the player (`SCHED_TROIKA_MELEE_ADVANCE_NR_LKP`, tolerance 24). It then walks on for 1 s of the player's speed when last seen, along the way they were going (`_EXTRAPOLATE`: `TASK_GET_DIRECTED_PATH_TO_ENEMY_LKP` 1.0, `TASK_WALK_PATH_HUNT`; `NavGraph::directed_point`). Then it looks about 3 to 6 s, idles up to 1 s and waits 10 to 30 s ([Losing the player](#npcs-fighting-back)).
- **Its way there not found:** it looks about where it stands (`_NR_LKP_FAILED`).
- **The player out of reach in its sight** (`0x103861dc`): it leaves the melee and takes cover (`TAKE_COVER_FROM_ENEMY`, schedule `0x17`). It stops and waits 0.2 s, then finds cover from the player (`TASK_FIND_COVER_FROM_ENEMY`; `NavGraph::cover_node`, within 1,024 units). It runs there (tolerance 24), faces the player and idles 1 s; then it chooses again. With no cover it idles (`FAIL_TAKE_COVER`) and chooses again. One with a gun besides turns to it instead ([The second weapon](#the-second-weapon)).
- *OpenBL's:* a run up whose way is not found ends at once, and the cover follows. The original's falls to its fail schedule (the idle's combat moves) first. Losing sight does not cut the cover short. Out of sight, a player it holds out of reach is not run at during the free knowledge's 2.5 s.

**A gunman out of sight** (the troika's occluded selector, `0x102b8320`, virtual slot `0x978`, from the ranged choice `0x102b7fc0`):
- **The player out of reach too:** it waits (`SCHED_TROIKA_WAIT_FOR_OCCLUDED_ENEMY`). The player out of reach cuts every one of its schedules short, so this wait is chosen again at every think. It stays in its first idle until the memory is forgotten.
- **Otherwise it rolls 0 to 99 against five shares**, from the map keys `percent_occluded_wait`, `_cover`, `_walk`, `_flank` and `_chase`. The troika's `Spawn` (`0x102990f3`) makes them cumulative thresholds, each share times 100 over their sum (`game::occluded_thresholds`). Keys adding to nothing, as when none is given, warn that they "do not add up to 100%" and take the defaults: 10, 30, 10, 20 and 30. 1,872 NPCs in 97 maps set them. Most (1,539) have the defaults; 111 always chase; 26 always wait.

| Share | Alone | Its squad seeing the player (`COND_SQUAD_SEE_ENEMY`) |
|---|---|---|
| wait | `SCHED_TROIKA_WAIT_FOR_OCCLUDED_ENEMY` | `_WAIT_FOR_OCCLUDED_ENEMY_SQUAD` |
| cover | `_COVER_FROM_OCCLUDED_ENEMY` | `_COVER_FROM_OCCLUDED_ENEMY_SQUAD` |
| walk | `_CHASE_ENEMY_LKP_WALK` | `_CHASE_ENEMY_WALK_SQUAD` |
| flank | `_CHASE_ENEMY_LKP_FLANK` | `_CHASE_ENEMY_SQUAD` |
| chase | `_CHASE_ENEMY_LKP` | `_CHASE_ENEMY_SQUAD` |

What each does:
- **The wait:** facing where it last knew the player, it idles 3 to 7 s, looks about 1 to 4 s, idles up to 1 s, steps back 0.5 to 1 s and waits up to 4 s. Then comes the look (`_LOOK`): it looks about 3 to 6 s, idles up to 1 s, waits 3 s, does that again with a wait of 2 s, waits 0.1 s and chooses again. A step back it cannot take goes to the look at once. *Inferred*, as for the second Tzimisce creation: the step back is 40 units a second straight away from the player, along a way it can walk straight.
- **Cover:** cover from where it last knew the player (`TASK_FIND_COVER_FROM_LASTENEMY_LKP`; `NavGraph::cover_node` with the player's eyes over that place). That is where it stands, if already hidden there. It runs there (`ACT_RUN`), then does the wait's look. With no cover, or a run that fails, it does the wait instead. *OpenBL's:* a run not over in 10 s fails.
- **The walk:** the chase below at a walk (`ACT_WALK_<class>`).
- **The flank:** a node it would see the player from (`TASK_FIND_FLANK_NODE_TO_ENEMY`, `0x102a24b1`, through `FindLos`; `NavGraph::los_node`). The player's eyes stand over where it last knew them. The node lies beyond its weapon's least range and within its greatest. OpenBL takes 0 to the gun's `Range`, and asks for a clear line from its eyes there to theirs. It runs there, looks about 3 to 6 s, idles up to 1 s and waits 10 to 30 s. With no node, or a run that fails, it does the chase.
- **The chase:** the hunt ([Losing the player](#npcs-fighting-back)). It runs to where it last knew them and walks on 1.25 to 2.5 s of their speed along the way they were going (`TASK_GET_DIRECTED_PATH_TO_ENEMY_LKP_RND` 2.5). Then it looks about, idles and waits as above, and chooses again.
- **The squad's variants:** the same, but its squad's sighting no longer cuts them short. The walk goes at the player and ends where it gets to; the chase runs at them.
- **When these end:** seeing the player, or the player out of reach, cuts each short. A choice made without its squad's sight is cut short when its squad sees the player, and it chooses again.
- **Its squad seeing the player:** *OpenBL's:* a squadmate saw them within 0.2 s (`sim::Squads::others_see`). The original's `COND_SQUAD_SEE_ENEMY` (`0x102b2730`) reads the squad's memory, which holds the NPC's own last sighting too, so in a squad its first choice on losing sight was always a squad variant, and the map's shares were never used as written. OpenBL leaves its own sighting out of this choice: it takes the squad variants only while a squadmate really sees the player.

Not built of it:
- The selector's frenzied chase (`m_bfNPCFrenziedFlags` 0x100): OpenBL has no frenzy for these NPCs.
- Two flags that make the flank seven or eight times in ten (one at `+0x14bc`, and a one-shot at `+0x14b8` cleared as it is read). What sets them was not traced.
- The flank's search: `FindLos` is asked one of two ways, as the player was seen within 2 s or longer ago (`0x102ed9c0`, `0x102edaa0`). OpenBL makes one search.
- *OpenBL's:* a way on it cannot walk ends where it is.

**Elsewhere:**
- **The player above** (all melee classes): more than 64 units above the NPC for 3 to 4 s, a fighter runs up ([With a place](#with-a-place)), and a human with a gun leaves the melee for it ([The second weapon](#the-second-weapon)).
- **A dodge** (`COND_SHOULD_DODGE`, `SCHED_TROIKA_MELEE_DODGE`): built ([The NPC's dodge](#the-npcs-dodge)). A gunman's dodge is switched off in the shipped game.
- **The first Tzimisce creation** has its own (`game::Tzimisce`): out of sight it runs to where it last saw the player; out of reach it runs to cover and waits, or stands off ([tzimisce.md](tzimisce.md#in-combat)).
- **The runners** (`npc_VTzimisceRunner`): their `Spawn` forces the chase alone. Out of sight their melee choice runs at where they last saw the player (`SCHED_TROIKA_MELEE_ADVANCE_NR_LKP`). Out of reach they take `0x17` without leaving the melee. OpenBL's runners do what its fighters do.
- **The other monsters:** not checked.

## Dropped weapons

A dead NPC drops the weapon it held (code: `sim::World::drop_weapon`; test: `tests/test_melee.cpp`): its `additionalequipment` item, when that is droppable (`is_droppable`), a weapon (`item_type` `weapon_*`) not `hidden`, and has a world model (`playermodel`, the `g_*.mdl` ground models; not `w_null.mdl`). Fists, claws and `item_w_unarmed` stay, as does the weapon of an NPC with `cantdropweapons` (it is gone with the body: [containers.md](containers.md#bodies)). The item, an `item_*` entity of the item's class, falls from 35 units over the NPC's feet where it died (the body may fly on), turning, and comes to rest as a loose thing does ([physics.md](physics.md#items); test: "Tutorial integration: the shovelhead drops his tire iron on the ground as he dies" in `tests/test_feeding.cpp`). Using an `item_*` entity, dropped or placed by the map, puts it in the player's inventory, fires `OnPlayerPickup` and removes it; an item new to the player shows "Item Gained: …" at the top centre ([UI.md](../UI.md#the-hud)). The program draws them with the prop renderer (`PropRenderer::add_entity_model`), lit from 16 units above them (lit at the floor's surface, a bat came out green). Not yet: the weapon in the NPC's hand.

## Ragdolls

A dead NPC falls limp (code: `game::Ragdoll`; test: `tests/test_melee.cpp`; the program). From its pose when it died (the renderer's, `CharacterRenderer::bone_pose`), each solid of its model's `.phy` that names a bone becomes a rigid body at its mass centre, with the solid's mass, moving as the blow threw it: a flying knockback's launch, else 120 units/s away from the player and 40 up. Position-based dynamics in substeps of 1/480 s, eight a step at most ([what a step costs](#what-a-step-costs)): gravity 800, the `ragdollconstraint`s holding each child bone's origin to its parent and its turn from the bind pose within the x, y and z limits (about the child's axes, as a rotation vector), and each body's collision points pushed out of brushes and props along the surface they crossed. Bones without a solid ride on their parent as posed; those above every solid (`Bip01`), on the root body. Still for a second (no body moving 10 units/s over a step), it sleeps. The renderer draws the bones it gives (`set_ragdoll`) instead of the animation; the entity moves to the pelvis, so it is drawn where it is seen. Each solid's mass, damping and turn damping are its `.phy`'s (the gang members': 0.05, and 2 to 5 a second), as the original's RagdollCreate gives them to Ipion. So is its material (`flesh`), whose friction with what it touches holds it as the props' does (Coulomb's). Its collision points are its hull's own corners (the twelve farthest apart, a tenth of the way in), and its turning a box of its hull's size (the three axes' mean; OpenBL's) times the solid's `inertia` (the model's `$inertia`: 5 for the characters, whose limbs turn that much harder). NPCs' deaths in the original are client ragdolls (`BecomeClientRagdoll`, from the death schedule), which the player and NPCs do not push. The joints' friction is the `.phy`'s `xfriction`, `yfriction` and `zfriction` (1 on the characters' turning axes), which `vphysics.dll` parses into the joint's torque about that axis with its speed 0 (`0x26023d79`): each substep the child's turning against its parent is slowed by at most that torque, as newton metres (*OpenBL's:* how Ipion applies it was not read). Still, OpenBL's: every body within 10 units of where it was when the ragdoll last went anywhere, for a second (a light hand or foot rocking on the floor, and the creep that comes of it, do not keep it awake). Ragdolls do not collide with each other (`client.dll`'s `cl_ragdoll_collide`, 0). **Shot:** a shot through a ragdoll pushes it (`client.dll`'s `CRagdollBulletEnumerator`, `0x100390a0`): the first ragdoll the shot's line meets gets an impulse of 4000 along the line (`0x1003904b`) on its root body, where it is struck, and wakes; the shot goes on. OpenBL finds where by the ragdoll's hitboxes as it lies. **The maps' ragdolls** (`prop_ragdoll`, 38 in 10 maps: the Warrens' corpses, the net café's dead, the Malkavian maps' bodies) are ragdolls from the start: `CRagdollProp`'s Spawn (`0x10154e40`) poses the model as its first sequence has it at its first frame (`SetupBones`), where the entity's origin and angles put it, and makes its ragdoll there, awake, to fall limp; spawnflag 4 makes it debris; spawnflag 32 is the gravity gun's flag (`AddFlag2(2)`), nothing else. OpenBL starts each as the map's scene starts, seen or not (a hidden one lies where it fell when shown), draws it as a character (`CharacterRenderer::set_ragdoll`), and gives it no rigid body in the world's traces. Tests: `tests/test_melee.cpp`, "a map's ragdoll falls limp from where it is placed". **No fade.** A dead NPC's ragdoll stays where it lies: `BecomeClientRagdoll` asks for it with `TriggerClientRagdoll(-1, -1.0, -1.0, force, bone)` (`0x100902dc`), whose fade delay and duration both below zero mean it never fades (`0x1008b800`: `m_flRagDollBeginFadeTime` and `m_flRagDollFadeDuration` set to −1; `Spawn` and `ClearAllClientRagdolling` only clear the slots), and `client.dll` has no limit or fade of its own. OpenBL's lie as long. **Explosions.** `client.dll`'s `CRagdollExplosionEnumerator` (`0x100367e0`) answers the explosion temp entity (`TEExplosion`'s `m_nRadius` and `m_nMagnitude`, `0x10036a80`): each ragdoll within the radius that a line from the blast reaches (`MASK_SHOT`) is pushed along that line by the magnitude × (1 − its distance over the radius) × 500. No explosion in the shipped game sends that temp entity: a `params_explosion` (`point_explosion`, the props' `explosion_params`) sends a light, particles, its damage and shake (`0x10104730`), the Chang brothers' energy ball the same (`0x103ef780`), and the maps have no `env_explosion`. So nothing pushes a dead NPC's ragdoll by explosion, in the original or in OpenBL. The thrown grenades (not built) are where one would come from; whether their blast sends it was not read. Not matched: Ipion's solver.

**Whatever killed it.** The death schedule ragdolls an NPC whatever its death came from, so a map's own killing falls limp as a blow's does: a script's `TakeDamage` (the troika NPC's `InputTakeDamage`, `0x102c29a0`, is plain damage of its parameter through `CBaseEntity::TakeDamage`, `0x100a1250`), a `trigger_hurt`'s, a blast's, a thrown prop's. `hw_netcafe_1`'s Razor dies so: `bob_kill_razor`'s `OnEndSequence` hurts him for 100 as Bob's jump on him ends, and he lies where `razor_hit` (`scripted_getting_attacked`) left him. The world lists every NPC's death (`World::take_deaths`); the program lets fall limp, from where it stands, each one none of its own code has shown (a blow's, a shot's, a feeding's, a stealth kill's, a power's), but those whose own code plays the death: the zombies, the werewolf, Ming Xiao and her tentacles. Until 2026-12-15 only those its code dealt fell, and Razor stood dead. Test: "Scripted sequences integration: the net cafe's Razor dies as Bob's jump on him ends, and his death is told" in `tests/test_scripted.cpp`.

**A pose past its joints** (*OpenBL's*). A ragdoll is brought within its joints' limits where it lies before it moves (16 passes over the joints, its speed untouched). A step sets a joint past its limits right at once, and a body's speed is what the step moved it over the step's time, so a pose the joints do not allow was thrown, the harder the shorter the frames: Razor's last frame of `scripted_getting_attacked` turns his joints past theirs, and at 200 frames a second he flew to the ceiling (at 60, a hop of 40 units). Test: "Melee integration: a ragdoll made past its joints' limits lies where it was posed (the net cafe's Razor)" in `tests/test_melee.cpp`.

<a id="what-a-step-costs"></a>**What a step costs** (*OpenBL's*). Each substep traces every collision point of every body, some 200 traces for a character. A step is cut into substeps of 1/480 s, eight at most: a sixtieth of a second takes eight as before, a frame at 120 a second four (it took eight of half the length). And the traces look only at the brush entities, props and characters near the ragdoll's points that substep (`World::focus_traces`, as [the props' bodies](physics.md#openbls-solver) do; the map's entities are read once for all the ragdolls of a frame), with the same answers. Until 2026-12-25 every step took eight substeps and every trace looked through the whole map: on Prelude I's oil rig, whose 11 `prop_ragdoll`s fall limp as the map starts, the ragdolls took 52 ms of each frame for the first two seconds and 21 ms for the two after, and each death 1.5 to 3.5 ms a frame while its body settled; now 12 ms, 3 ms and 0.2 to 0.5 ms, measured in the same runs. They still step on the main thread: `World::trace` keeps what it looks up in the world's own scratch, so two cannot trace at once.

**Hulls far from their bones** (*OpenBL's*). Two of the game's 286 character ragdolls were compiled against another skeleton: the Tzimisce runner's `tzim3.phy` and `malefreshcorpse.phy`. Every hull in them lies 130 to 160 units from its bone, though the hulls' shapes and sizes are right (the runner's head hull is the size of its head hitbox). The original's Ipion takes them where they are; what that looks like in the original was not seen. OpenBL's solver cannot hold bodies that turn about points so far from their joints: a dead runner's arms and head flew hundreds of units apart. So a hull lying farther from its bone than four times its own reach plus 16 units is moved onto its bone's hitboxes, or onto the bone where the bone has none (the runner's placeholder pelvis and spine, 1.3 units across). A runner's ragdoll then falls in one piece (test: `tests/test_runners.cpp`). In play a runner leaves no ragdoll: its death blows it apart ([andrei_blood.md](andrei_blood.md#its-death)).

## Weapons in hand

The original gives an NPC its `alternateequipment`, which it holds, then its `additionalequipment`, held instead (`0x1029a2ae`; neither when the key is empty, "0" or `item_w_unarmed`). So one with only an alternate weapon fights with that: 13 NPCs in the game's maps (four of them `hw_hub_1`'s `thug`s, with the .38) and two Sabbat on Prelude I's oil rig. `sim::Npc` makes it their `additionalequipment`. Until 2026-12-25 OpenBL ignored the key: they stood unarmed, and ran when struck. One with both changes between them as it fights ([below](#the-second-weapon)).

NPCs hold their `additionalequipment` weapon (code: `CharacterRenderer::set_weapon`; the program, as each map loads): the item's wield model (`wieldmodel_m`, or `wieldmodel_f` for models under a `female` folder; not `w_null.mdl`), bone-merged as Source merges bones: its bones named as the character's (`Bip01 Pelvis` up to `Bip01 R Hand`, in the baseball bat's) are placed as the character's are now, the others (the weapon's own) ride on their parents as in its bind pose. It is lit as its holder and hidden with them, and goes when they die (dropping it). Guns too. What an armed NPC plays is its weapon's, then the tables its weapon falls back on ([ANIMATION.md](../ANIMATION.md#armed-npcs)).

## The second weapon

Some 140 NPCs in the game's maps have both an `additionalequipment` and an `alternateequipment`, nearly all a gun and something for close up: the Ventrue Tower's guards, the warehouse's thugs, the Tong. They start with the first, and change as the fight goes (code: `NpcCombat::spare`, `change_weapon`; test: "a gunman turns to his melee weapon up close, and back to his gun" in `tests/test_melee.cpp`). Read from `CNPC_VHuman`'s choices, which the vampires and police share: the ranged one (`0x10386560`), the melee one (`0x10385e40`), `CanEnterMelee` (`0x10385ab0`) and `LeaveMelee` (`0x10385cf0`).

**From the gun to the melee weapon** (`SCHED_TROIKA_SWITCH_TO_MELEE`), when all of these hold:

- its enemy is within 100 units (`COND_TOO_CLOSE_FOR_RANGED`, `0x1024f670`) and its gun is not empty;
- it did not leave a melee in the last 5 to 10 s;
- its enemy is not both more than 64 units above or below it and out of its reach;
- it gets one of the melee's two [places](#places). With both taken by others nearer, it goes on shooting.

**From the melee weapon to the gun** (`SCHED_TROIKA_SWITCH_TO_RANGED`), at its next choice once:

- it has been in the melee 7.5 to 15 s; or
- its enemy is too far for a melee, or its run up to them took more than 2 to 3 s; or
- they have been 64 units above or below for 3 to 4 s; or
- it cannot see them, or finds no way to them.

It then waits 1 to 2 s before its first shot. So does one whose first weapon is the melee one: it runs up with that, and takes its gun out only once one of these happens.

- **Yukie** (`0x103dd8b0`) stays in a melee 22.5 to 45 s, and needs no place nor wait for it.
- **Bach** has his own rules ([bach.md](bach.md)). So have Andrei, the Sheriff and the Chang brothers.
- *OpenBL's:* it waits out the 1 to 2 s where it stands; the original steps back meanwhile.
- *OpenBL's:* one that loses sight of its enemy turns to its gun 2.5 s later, once it no longer knows where they are.
- *Not built:* changing because the gun has no ammunition left. OpenBL's NPCs always have more, and reload.

**Bishop Vick** keeps his shotgun (*OpenBL's*, 2027-01-02, the owner's report). The game gives him the shotgun alone; the Unofficial Patch gives him a knife besides, which by the rules above he would take up close. While he holds a gun he has no second weapon (`NpcCombat::spare`; test in `tests/test_melee.cpp`).

**The Tiger's Claws** (`item_w_chang_claw`), the claw's brother's own weapon, are given to the player by the Unofficial Patch, whose item file leaves `anim_prefix` empty where the game's says `claw`. The original goes by the item's class (`CWeaponMelee_ChangClaw`, whose activity table falls back on the claws'), so an empty prefix is read as `claw` there. Until 2027-01-02 the player could not equip them, and the claw's brother, left without a weapon the fight code knew, ran from the first blow and had no health bar (the owner's reports).

## Shooting at a hint

A gunman shoots at a point the map marks, in place of its enemy, while the enemy stands where the mark asks. Code: `sim::ShootAtHint` (`src/sim/cover_hint.cpp`), `NpcCombat::shoot_hint_of` and `shoot_hint_think` (`src/game/npc_combat.cpp`), `cover_think`'s `Plan::Hint` (`src/game/npc_cover.cpp`); tests: "Yukie shoots the coolant tank he stands by" (`tests/test_hengeyokai.cpp`), "a gunman in cover shoots at a hint" (`tests/test_melee.cpp`).

**In the maps.** 22 hints of type 10400: the class `info_node_shoot_at` (its type whatever the map says, `0x102d8124`), or an `info_node_hint` with that `hinttype`.

| Map | Hints | Used |
|---|---|---|
| `ch_fishmarket_1` | 8, `Coolant_Target1` to `8`, one before each coolant tank, 192 units up; `target_name` `Yukie`, any angle, 1 to 32,000 units; hidden | Each tank's `trigger_multiple` (NPCs only, enabled as the fight starts) shows its hint while an NPC stands in its 300-unit box and hides it when they leave. Yukie shoots the tank by Zygaena: it breaks, removes the hint and sets its cold off, which freezes him ([zygaena.md](zygaena.md#yukie)). |
| `ch_zhaos_1` | 2, `shoot_at_me`, at the office's windows; hidden | Never: nothing shows them. The windows' `OnBreak` sends `DisableHint`, which a hidden hint does not hear (and `hw_metalhead_1`'s window sends it to no one). |
| `sm_warehouse_1` | 3 `silo_box`, disabled | Never: nothing enables them. |
| `sp_soc_4` | 9 `grenade_spawn_N` | As places only: Bach's grenades ([bach.md](bach.md)). No NPC there carries a gun but Bach, who has his own code. |

**From the original.** In `CNPC_VHuman`'s ranged choice (`0x10386560`; Ming Xiao's has a copy), after its first test and before the turn to the melee weapon ([The second weapon](#the-second-weapon)): with no hint it looks for one (`FindShootAtHint`, `0x102b6b50`), and with one, its gun not empty, it takes `SCHED_TROIKA_RANGE_ATTACK1_SHOOT_AT_HINT`: its shots go at the hint (`TASK_SET_SHOOT_TARGET_OVERRIDE`), it stops, faces and fires as at an enemy. The search is made again 2 to 2.5 s after the last, over the hints within the gun's reach (`m_fMaxRange1`; 1,024 without a gun), the least of distance times `hint_rating` first. The hint it has is checked each time its conditions are gathered (`0x10293177`) and dropped when it fails. A hint passes (`0x102961a0`) when:

- it is not disabled (so not hidden);
- its `target_name` is empty or the NPC's name;
- the NPC's enemy is `target_dist_min` (64 if 0) to `target_dist_max` (any distance if 0) from the hint across the ground: 64 more either way for the hint it shoots at already;
- the enemy is within half its `target_angle_range` (10 if 0: 5 degrees either way) of the hint's facing;
- for one it does not shoot at yet, the line from its eyes to the hint is clear.

From behind cover the same hint gives `SCHED_TROIKA_TAKE_COVER_HINT_SHOOT_AT_HINT` (schedule `0xa2`), the first choice of an NPC at a med, low or corner cover hint (`0x102b78f0`, before the shot at its enemy and the peeks): the hint it has, or one from `FindShootAtHint`, and then out of cover, aim up to half a second, the shot at the hint, back in, hidden for the gun's pause and up to 2 s more (`TASK_SET_SHOOT_TARGET_OVERRIDE`, `TASK_SNAP_TO_HINT`, `TASK_PLAY_COVER_OUTOF`, `_AIM`, `TASK_WAIT_RANDOM 0.5`, `TASK_RANGE_ATTACK1`, `TASK_PLAY_COVER_INTO`, `_IDLE`, `TASK_WAIT_ATTACK_TIME1`, `TASK_WAIT_RANDOM 2`; a new enemy or a hint gone bad ends it).

**OpenBL.** As above, standing and from cover: `NpcCombat::shoot` takes the point to aim at, and what the shot or bolt meets on its line is damaged as any shot's ([physics.md](physics.md#damage)). *OpenBL's:* the nearest hint is taken (every map's hints have one rating); the eyes are 56 units up, as its muzzle; from cover it turns to the hint while it is out for that shot (how the original turns there was not read), and a reload in cover comes before the shot (as the fake reload and the empty gun come before the other choices there); one that shoots at a hint in the open does not look for cover meanwhile (the original's hint schedule choice, which looks for cover, comes before its ranged choice: `0x103862c1`, `0x1038658c`). No map of the game brings the two together (the three maps with shoot-at hints that are ever shown have Yukie alone using them, and she takes no cover); a mod's may.

A tank is round: a bolt aimed at its hint from far to one side goes by it, in the original too by its shape.

## NPCs with guns

NPCs holding a gun (`additionalequipment` of `item_type` `weapon_firearm`) fight too (code: `game::NpcCombat`; test: `tests/test_melee.cpp`, the tutorial's thug with the .38). They join as melee fighters do. Where one sees the player (a clear line from 56 units up to the player's eye) within its gun's `Range` (OpenBL reads it as 40 units a unit: the .38's 35 is 1400), it stands, turns to face them, [aims](#the-gun-at-its-target) (`ACT_AIM_<class>`) and fires (`ACT_RANGE_ATTACK_<class>`, in place); otherwise it closes in as a melee fighter does, by the node graph when it must, until it sees them. The models name guns' activities by weapon class, not by `anim_prefix`: OpenBL's table (`game::gun_class`) gives the .38 and S&W M64 `SMITH`, the Glock `GLOCK`, the Anaconda `ANACONDA`, the Desert Eagle `DESERTEAGLE`, the mac-10 and Uzi `SUBMACHINEGUN`, the Ithaca `M37`, the Steyr `STEYR`, the Remingtons `REM700`, the crossbows `CROSSBOW`, the super shotgun `SUPERSHOTGUN`. A shot's pause to the next (`0x102c5570`, asked at `0x102a33b0`) is the gun's `Attack_Rate`, plus what a number drawn from `NPC_Attack_Rate_Min` to `_Max` is over it times the *square root* of the distance over `NPC_Attack_Rate_Base_Range` (`npc_shot_pause`): the .38 fires every 1.75 s on average at 120 units, every 2.9 s at 600. (Until 2026-12-24 OpenBL left the root out: 5.6 s at 600.) The first comes half a second to a second after it starts aiming. Each goes from 56 units up towards the player's chest, off by up to half the gun's `SpreadAngle` (uniform over the cone), and hits if it meets the player before the world or [anyone else](#a-friend-in-the-way): further off, fewer hit. A hit does the [shot's damage](#a-shots-damage): no dodging or blocking bullets, but the player, a Kindred, takes a gun's lethal damage as bashing and rolls their defence against it. A shotgun's pellets each scatter, and the player is struck once by the share of them that hit. While the player's Celerity is 3 or more, and for guns that fire projectiles, the shot flies instead and hits only if the player is still in its way when it arrives ([disciplines.md](disciplines.md#celerity)). A shot through the player's box meets the player's hitboxes (the body's, posed as drawn) or passes them by. The group struck does not change the damage ([damage.md](damage.md#hit-groups)). Each shot plays the gun's `attack_npc` sound; muzzle flashes come from the animation events.

**Reloading.** A gunman's gun holds its `Magazine` block's `Size` (the .38 six), one off each shot (`0x10255836`). Apart from it he counts his shots down to a fake reload (`m_iFakeReloadCount`, +0x65f0, one off each shot, not each pellet, in `FireBullets`, `0x10268919`), from a number drawn from his template's `NpcFakeReloadCountMin` to `NpcFakeReloadCountMax` at spawn (`0x1029a556`) and after each fake reload (`0x102c54c0`; 8 and the min when not given: the .38's templates 6, the Glock's 7, the mac-10's and Uzi's 20, the crossbow's 4, `NPCGeneric` 8). Early in the ranged choice (`0x102b7fc0`, at `0x102b8069`) the check `0x102b8620` picks his reload, once his last shot has played:

- His count spent (`debug_allow_fake_reload` is 1): a fake reload, the count drawn again. `SCHED_TROIKA_HIDE_AND_FAKE_RELOAD1` runs for cover (`TASK_FIND_COVER_FROM_ENEMY`: a node out of the enemy's sight within 1024 units, as the Tzimisce creations look) and then `_RELOAD2` faces the enemy and plays `ACT_RELOAD_FAST` through his gun's activities; with no cover, its fail schedule plays it where he stands. No sound plays and nothing goes into his gun. At a hint it is `_FAKE_RELOAD_COVER` ([below](#taking-cover)).
- Else his gun empty: his gun's reload. In sight of the enemy (`COND_SEE_ENEMY` or `COND_NEW_ENEMY`), `SCHED_TROIKA_HIDE_AND_RELOAD1` runs for cover the same way (its fail schedule `SCHED_RELOAD` reloads where he stands); out of sight, `_HIDE_AND_RELOAD2` reloads where he stands. The reload (`TASK_RELOAD`) is his weapon's (`ACT_RELOAD_<class>`: `smith_reload`, 3.2 s, for the .38) with the magazine's `reload_npc` sound, and he is full when it is over. A model with no reload of his own is full again at once.

Each is cut short by a blow of 20 or more (`COND_HEAVY_DAMAGE`); `_HIDE_AND_RELOAD2`'s reload also by the enemy coming into sight. A real reload cut short is still due; a fake one is not done again. The .38's gunmen count six shots to a fake reload and have six rounds, so the shot that empties the gun spends the count: they fake a reload first, then reload theirs. Code: `NpcCombat::reload_think` (`src/game/npc_cover.cpp`). *OpenBL's:* the run is given up after 10 s and the reload played where he is; a model without `ACT_RELOAD_FAST` (the thugs') fakes with his gun's reload; the magazine refills as the reload ends (the original's on its animation event, not read).

<a id="a-friend-in-the-way"></a>**A friend in the way.** A gunman looks along his line of fire before he shoots, and his shot stops at the first character it meets, whoever that is. Until 2026-12-29 OpenBL's gunmen shot regardless, and their shots passed through every NPC but the one they were aimed at.

- **The look** (`CheckAttacks`, `0x1026dfd0`, asking `WeaponLOSCondition`, `0x1024f3d0`), with his enemy in range and within 60 degrees of his facing: a line from his gun to their middle, and to their eyes if a wall stops that one. The first thing on it decides. His enemy, or anyone else he hates, leaves it clear; any other character blocks it (`COND_WEAPON_BLOCKED_BY_FRIEND`). That holds a follower's fire too, with the player in his way. OpenBL looks ten times a second.
- **Blocked,** he holds his fire until 1.5 s after the last look that found someone (+0x5b88), standing with his gun on his enemy (`SCHED_TROIKA_WAIT_FOR_CLEAR_SHOT`, chosen at `0x102b0160`).
- **Blocked 2.5 s** without a break (+0x5b8c, `COND_EXTENDED_BLOCKED_BY_FRIEND`), he moves for a clear shot (`SCHED_TROIKA_MOVE_FOR_CLEAR_SHOT_NOEX`, from the ranged choice, `0x10386560`): 1 to 3 s round his enemy at the [combat move](#with-a-place)'s distance and ways (`TASK_CIRCLE_ENEMY`), still facing them, and again while he is blocked. The models have combat moves for melee weapons alone, so he goes at his walk, as the original falls back on it (`0x102a6cf6`). With no room either way he stands 5 s and tries again (`_WAIT_FOR_CLEAR_SHOT_NOEX`).
- **At a cover hint** a shot counts as clear only with no such character on the way (`0x102b5de0`); blocked, he peeks, as with no shot. There is no hold there. A shot at a [shoot-at hint](#shooting-at-a-hint) asks nothing.
- **The shot** (the pellet trace, `0x10267b60`; a projectile's touch, `0x101eec30`) goes past the shooter alone. Nothing found in it, or in the damage after it, spares a friend: whoever stands in the way is hurt as if aimed at, the player by a follower's shot too. A volley strikes each one it meets once, by the share of its pellets that met them.
- **Lead, not built: the scatter.** `SpreadAngle` is read as a tangent of 0.0087156 a degree (`0x10259719`), so a shot goes off by up to half the angle there too, but by the sum of two random numbers each way (`0x10268170`), which gathers the shots in the middle, where OpenBL's lie evenly over the cone. Worked out, not seen running, for the .38 at 470 units: 82 shots in 100 at the player's box where OpenBL's are 67, and 1 at somebody close beside them where OpenBL's are 4. Building it makes every gunman more accurate.
- **Struck by mistake,** a friend takes no revenge: one struck fights whom he hates and nobody else ([reactions.md](reactions.md#struck)).

Bodies are met by their hitboxes as they are drawn, and a pellet that passes between limbs flies on. *OpenBL's:* an NPC he aims at is still met by its hull; the shots of scripted gunmen who fight nobody (`NpcCombat::stray_shot`) still pass through people; and he does not back away from an enemy who comes too close while he is blocked, which OpenBL's gunmen do not do at all. The second Tzimisce creation has [its own answer](tzimisce.md#its-line-of-fire) to a blocked line. Read in `vampire.dll`, not seen running. Code: `NpcCombat::friend_on_line`, `look_along_line`, `first_body` (`src/game/npc_combat.cpp`), `clear_shot_think` (`src/game/npc_brawl.cpp`), the program's `body_on_line`. Test: "a friend in a gunman's way holds his fire, then sends him round for a clear shot" (`tests/test_melee.cpp`).

The guns define no tracers. Being shot shows on the player as the damage effects and [a jerk of the body](#the-flinch).

#### The gun at its target

Read from `vampire.dll` (code: `NpcCombat::aim_dials`, `stand_aiming`; test: "an NPC with a gun shoots the player from where he sees them" in `tests/test_melee.cpp`, whose player walks round him):

- **Between shots** he waits with his gun up: `TASK_WAIT_ATTACK_TIME1` asks for `ACT_AIM` (`0x102a33e3`), which the gun's table turns into `ACT_AIM_<class>`. A model without it idles.
- **The dials.** Each frame an NPC with an enemy sets its model's `aim_pitch` and `aim_yaw` (`0x102bf070`): the way from its eyes to the enemy's body where it last knew them (`0x10278650`), 7.5° added to the yaw, its facing taken off, both held within 45°. With no enemy both are 0. The aiming and firing sequences are blended by them, so the gun points up and down stairs and at whoever stands close. OpenBL sets them for those who hold a gun, and eases them at 360° a second (*OpenBL's*; the original's clients ease what the server sends). At a [hint](#shooting-at-a-hint) they point at the hint.
- **While he fires** he keeps turning to his enemy (the attack task's run, `0x102ab1e5`).

Until 2027-01-02 OpenBL's gunmen stood in the gun's idle between shots, a shotgun held across the body, set no dials and did not turn while a shot's animation played (a second and more with the shotgun's pump). Up close the gun pointed past the player, and its streaks went by them (the owner's report, from `la_bradbury_2`). Where the shots go did not change. Not built: the original's bullet leaves the gun's muzzle (`Weapon_ShootPosition`, `0x103338c0`: the attachment `muzzleflash`); OpenBL's leaves from 56 units over the feet, and its streak is drawn from the muzzle.

## Taking cover

*OpenBL's:* with no hint of the map's to use, a gunman crouches behind a heavy crate or the like that lies loose: [loose_things.md](loose_things.md#furniture-as-cover). The rest of this section is the original's hints.

A gunman takes cover at the maps' cover hints and fights from there (code: `sim::CoverHint` in `src/sim/cover_hint.cpp`, `NpcCombat::cover_think` and `game::cover_hint_valid` in `src/game/npc_cover.cpp`; tests: "Cover hints: their defaults, the test a hint must pass, where an NPC stands at one" and "a gunman takes cover at a hint and fights from it" in `tests/test_melee.cpp`, the tutorial's thug with the .38).

**The hints.** `info_node_cover_med` (429 in the maps), `info_node_cover_low` (267) and `info_node_cover_corner` (1,434) each make a `CAI_Hint` of themselves (`0x102d7d30`; the class decides the kind, as the original corrects a wrong `hinttype`). `CAI_Hint::Spawn` (`0x102d0b60`) fills in a field the map leaves at 0. A med or low hint's `target_angle_range` defaults to 60 and is halved: the enemy must be within 30 degrees of its facing (`angles`). A corner's defaults to 17 and has 43 added: the enemy must be within 60 degrees of its facing but further than about 43 off it (a dot under 0.731). `target_dist_min` defaults to 256, `target_dist_max` to any distance, `hint_rating` to 3, which picks a row of `rules_tables.txt`'s `NPC_Cover_Distance_Scalar` (8 last resort to 1 superb; 3 is 2.5). `group_id` 1 to 32 is one bit, anything else every group; an NPC uses the hints of its `hint_groups` ("1 2 3": bit n-1 for each, `0x102989e0`; 1,716 of the maps' NPCs list all 32). `StartHintDisabled`, then `EnableHint` and `DisableHint`, switch one off and on (36 start off; saved).

**Hidden hints.** `CAI_Hint` has its own `ScriptHide` and `ScriptUnhide` (`0x102d0860`, `0x102d0890`): hiding a hint disables it, showing it enables it, and `StartHidden` runs the first as the map starts (`0x100aafc8`). A hidden entity hears no input but `ScriptUnhide` (`CBaseEntity::AcceptInput`), so `EnableHint` does nothing to one. 89 cover hints start hidden: 69 in the hubs and `la_dane_1` (`hw_hub_1` 28, `sm_hub_1` 24, `la_hub_1` 12, `ch_hub_1` 4, `la_dane_1` 1), which nothing shows, so no one takes cover at them; `ch_zhaos_1`'s 15 and `ch_temple_3`'s 4, which those maps show as their fights move on; `sp_soc_3`'s 1. `ch_zhaos_1` and `sm_warehouse_1` hide others as crates break. Built for every hint class (cover, shoot-at, the werewolf's); until 2026-12-25 OpenBL's NPCs took cover at hidden hints. *OpenBL's:* the original's `DisableHint` hides the hint as well (`0x102d0a20`), so there `EnableHint` never brings back a hint `DisableHint` took; OpenBL's does. Test: "a hidden hint is disabled, and hears only ScriptUnhide" (`la_hub_1`).

**When it looks.** A gunman may seek cover (`0x102953e0`) while the player is out of its sight, or once `m_flCanSeekCoverTimer` has run out: seeing the player with none set, it is set 1 to 3 s on (`0x102ad340`), so it fires from where it stands a moment first. An `npc_VLasombra` (three in `la_bradbury_2`) can be told to seek none: its input `DisableCover` (`0x103893f0`) takes seconds, during which `0x103893c0` answers no, and lets go of the hint it has for one; the map gives 100 as they turn to shadow and 0 a second after they stand in the next one (until 2026-12-31 unknown to OpenBL). Its hint search (`CAI_BaseNPCTroika::FindHintNode`, `0x102b7110`, through `0x102d2980`) looks at the hints within 1024 units of it that no other NPC holds and none gave up in the last minute, and takes one that passes the cover test with its line of sight forced (`m_bForceCoverLOSCheck`):

- the hint enabled and of one of its groups (`FValidateHintType`, `0x10295c20`);
- within 64 units up or down of the NPC;
- the enemy `target_dist_min` to `target_dist_max` from the hint across the ground, and within the gun's reach (`m_fMaxRange1`; OpenBL: the gun's `Range` as above), unless `stay_entrenched`;
- a hint on the NPC's side of the enemy: the ways from the enemy to the NPC and to the hint, each normalized with its rise, at least 0.2 alike in the ground plane;
- the enemy within its cone (above);
- a clear line from the hint at the top of the NPC's hull (72 units) to the enemy's eyes (`0x102968f0`).

The original works each hint's distance times its rating's scalar out but takes the first that passes, going round the hints from the last one any NPC took. *OpenBL's:* the one with the least of that score. At a corner it leans out on the side the enemy is: left when they are to the left of the hint's facing (`m_bLeaningLeft`). It looks every half second (*OpenBL's*; the original at each schedule choice). The hints NPCs shoot at are [below](#shooting-at-a-hint). The node graph's cover from an enemy out of sight, which `percent_occluded_cover` offers rather than a hint, is [below](#out-of-sight-out-of-reach).

**Getting there** (`SCHED_TROIKA_TAKE_COVER_HINT`). It runs to the hint (`FORCE_RELAXED_ANIMS`: `ACT_RUN`) and is snapped onto its spot (`TASK_SNAP_TO_HINT`, `0x102b6120`): the hint on the floor, or at a corner 1.4 hull half widths (18.2 units) off it, 45 degrees right of its facing when it leans left, left when right. It turns to face the enemy (`TASK_FACE_ENEMY`; it keeps facing them while there) and hides. *OpenBL's:* it runs to within 8 units of the hint and is snapped from there (a way that ends further than 32 units short gives the hint up), gives up a hint it finds no way to or cannot reach in 10 s (no one takes it for 10 s), and runs facing its way (the original moves facing the enemy, `MOVE_FACE_ENEMY`, and may dive, `TASK_ATTEMPT_DIVE`, not read).

**There** (the hint schedule choice, `0x102b7690`). Each time the last schedule ends:

- Its shots to a [fake reload](#npcs-with-guns) spent: it fakes one in cover (`SCHED_TROIKA_HIDE_AND_FAKE_RELOAD_COVER`): `ACT_RELOAD_FAST` as the hint has it, which is the hidden idle at a med or low one, with no sound and nothing put in its gun.
- Its gun empty: it reloads in cover, the same move with the magazine's `reload_npc` sound, full when it is over. *OpenBL's:* the original's real reload is `_HIDE_AND_RELOAD1`'s, which leaves the hint for cover from the graph.
- A clear shot at the enemy (`0x102b5de0`; OpenBL's: it sees them within the gun's reach, in a clear line from 56 units up to their eyes; [no friend in the way](#a-friend-in-the-way)): two peeks fewer counted. Against an enemy without a gun (the original asks whether the enemy's weapon is ranged; OpenBL whether the player holds a gun ready) it comes out, aims and stays out, firing (`SCHED_TROIKA_TAKE_COVER_HINT_VS_MELEE`, then `_VS_MELEE_ATK`: up to half a second, the shot, the gun's pause and up to 2 s more). Against one with a gun it comes out, aims up to half a second, fires, goes back in and stays hidden for the gun's pause and up to 2 s more (`_HINT_ATTACK`). After waiting out of cover it fires from there (`_PEEK_OUT_FIRE`) or, three times in ten, goes back in for up to 1 s and up to 4 s more (`_PEEK_OUT_RETURN`).
- No shot: it peeks (`_PEEK_OUT`: out, aim up to half a second, back in, hidden up to 1 s and up to 4 s more), four times at most and only while the enemy is not out of its sight (`m_iPeekOutCount`). Then it gives the hint up, and no one takes that hint for a minute (`ClearHintNode(60)`); the fight goes on in the open, and it may look for another hint. An NPC with `stay_entrenched` 1 instead comes out and waits there until it sees the enemy (`_PEEK_OUT_WAIT`).

A hint that no longer passes the test (`COND_HINT_INVALID`, looked at ten times a second, the line of sight not asked) is given up at once. The hint it holds keeps passing however it got there (the side test is not made), and whatever the enemy does if it is entrenched. The dead and those that give up the hunt give their hint up.

**Its moves** (`TASK_PLAY_COVER_INTO`, `_IDLE`, `_OUTOF`, `_AIM` and the reload's, `0x102a13d0` to `0x102a1510`):

| Hint | Hidden | Coming out | Aiming | Back in | Reload |
|---|---|---|---|---|---|
| med | `ACT_MIDCRUNCH_IDLE` | `ACT_MIDCRUNCH_OUTOF` | `ACT_MIDCROUCH` | `ACT_MIDCRUNCH_INTO` | `ACT_MIDCRUNCH_IDLE` |
| low | `ACT_CRUNCH_IDLE` | `ACT_CRUNCH_OUTOF` | `ACT_CROUCH` | `ACT_CRUNCH_INTO` | `ACT_CRUNCH_IDLE` |
| corner | `ACT_CORNER_COVER_IDLE` | `ACT_LEAN_LEFT_INTO` / `_RIGHT_` | `ACT_LEAN_LEFT_IDLE` / `_RIGHT_` | `ACT_LEAN_LEFT_OUTOF` / `_RIGHT_` | `ACT_RELOAD_FAST` |

Each is the gun's (`_SMITH`), else its family's, else plain. The guns' second activity tables give the family: `PISTOL` for the .38, Glock, Anaconda and Desert Eagle, `TWOHANDED` for the Ithaca, Remingtons, Steyr, super shotgun and crossbows (`game::gun_family`). The models have the corners' moves for `SMITH`, `ANACONDA`, `DESERTEAGLE`, `STEYR`, `SUBMACHINEGUN` and `TWOHANDED`, the med and low ones for `PISTOL`, `CROSSBOW`, `STEYR`, `SUBMACHINEGUN` and `TWOHANDED`; one it lacks falls back on the standing idle. The shot from cover plays `ACT_RANGE_ATTACK_MIDCROUCHED`, `_CROUCHED` or `_LEANING_LEFT`/`_RIGHT` by the hint (by their names: `TASK_RANGE_ATTACK1`'s translation was not traced), and goes as any of its shots do, from where it stands.

## Kicking props

An NPC that cannot get at the player kicks a prop at them (code: `NpcCombat::kick_think`, `game::kick_prop_for`, `game::kick_prop` in `src/game/npc_combat.cpp`; test: "an NPC whose way is blocked kicks a kickable prop at the player" in `tests/test_melee.cpp`). The props are those with `npc_kickable` 1: six physics barrels in the maps, five round the serial killer's fight in `sm_junkyard_1` (`barreld.mdl`, health 40) and one in `sm_warehouse_1`. An NPC may only with `allow_kick_hint_use` 1 (`m_bAllowKickHintUse`; 1,795 of the maps' NPCs set it, 77 set 0, and without it the field is 0).

**When.** vampire.dll's schedule choice offers it (`0x102b7690`, from the melee's `SelectScheduleMeleeCombat`, `0x10385e40`, and the ranged choice through `0x102b7cf0`) to an NPC not dodging (`DODGING`, 0x800 of `m_bfAINPCFlags`) nor at a hint, every 2 s (`RandomFloat(2, 2)`): in a melee, out of reach (its attacks and step back come first) with its way to the player blocked (`0x102a11d0`: a box twice its hull across and 12 units tall, from its eyes to the player's, meets something); OpenBL also offers it to a gunman that has no clear shot (the ranged choice's own conditions were not read). It takes the nearest across the ground of the kickable props within 512 units across and 64 up or down (`0x102b6650`) that is in the way to the player (`0x102b62e0`): the way from the NPC to the prop and the way from the prop to the player, each normalized with its rise, within 10 degrees of each other in the ground plane (0.9848). With a barrel's middle 26 units up that holds only from about 200 units off each way. There must also be a clear line from 8 units over the prop's origin to the player's eyes (the line starts inside the prop, which a Source ray does not meet).

**The kick** (`SCHED_TROIKA_KICK_PROP_AT_ENEMY`). It runs (`FORCE_RELAXED_ANIMS`: `ACT_RUN`) to 64 units behind the prop from the player (`TASK_GET_PATH_TO_KICK_PROP`); the snap task does nothing. There it plays `ACT_KICK` (`TASK_KICK_PROP`: activity 3204, by its weapon's class, `ACT_KICK_<class>`, then the shared `ACT_KICK_MELEESHARED_ONEHAND` or `_TWOHAND`, `kick_short`/`kick_long`), and the prop flies at once (`KickObject`, `0x102b6890`). It goes at the player's feet raised 16 units, from the prop's middle (its mass centre in OpenBL). The way is turned to within 20 degrees of the kicker's facing (beyond, along the nearer edge, its rise kept). It flies at its mass times 100 units a second, at most 1000 (a barrel of 7 kg: 700), plus 150 up, and no longer turns. It does not hurt its kicker. Then the NPC looks again 2 s on. A prop gone ends it (`COND_KICK_PROP_INVALID`). *OpenBL's:* it kicks within 4 units of its spot (the task's tolerance is 0), and gives up after 6 s of trying to get there.

### Kick hints

A gunman with `allow_kick_hint_use` (the `AllowKickHintUse` input sets it) may kick something over at a kick hint, `info_node_kick_over`, as it might take cover (code: `sim::CoverHint` and its kind `KickOver`, `game::kick_hint_valid`, `NpcCombat::cover_think`; test: "Melee integration: a gunman kicks the beach house's table over at its kick hint" in `tests/test_melee.cpp`). There is one in the maps: `kick_spot` in `sm_beachhouse_1`, by the table, whose `OnNPCKicked` turns the table over (`table`, a [`prop_mover`](props.md#prop_mover), `RotateToDest`). Its other output enables a cover hint, `table_cover`, that no entity is named, so it does nothing. The gang members there have `allow_kick_hint_use`; Carl, 64 units off it with a .38, is the one who kicks.

- **When.** The ranged schedule choice (`0x102b7cf0`) searches with every hint class, the kick-over hints' (class 4, `0x102d0e7e`) among them, for an NPC with `allow_kick_hint_use` (`0x102b7690`). The melee choice searches only for kick-at hints, of which the maps have none (`info_node_kick_at`, `SCHED_TROIKA_HINT_KICK_AT_ENEMY`). It looks when it looks for cover ([Taking cover](#taking-cover)), and the hint found decides: a kick-over one (type 10300) gives `SCHED_TROIKA_HINT_KICK_OVER`.
- **The hint's test** (`FValidateHintType`, `0x10295ed0`) passes when:
  - it has a group in common with the NPC and is not disabled;
  - the enemy is within its `target_dist_min` to `target_dist_max` across the ground (256 and any distance by default), 64 units more either way for the hint the NPC holds;
  - the enemy is in front of it within its `target_angle_range` (60 by default, halved: 30 degrees either way);
  - the NPC is within 512 units of it (but for the hint it holds);
  - and the enemy's eyes are in clear sight from it, at the top of the NPC's hull (`0x102968f0`).
- **What it does.** It runs to the hint (`FORCE_RELAXED_ANIMS`: `ACT_RUN`), is snapped onto it, and turns the way it faces (`TASK_FACE_HINTNODE`). Then `TASK_KICK_HINT` (`0x10f`, `0x102a5f86`) plays `ACT_KICK_MELEESHARED_ONEHAND` (`kick_short`, `kick_long`).
  - **As the kick starts,** the hint fires `OnNPCKicked`, the NPC its activator (`0x102d0910`). It is then disabled, and with it every hint of its `Group` when it has one.
  - **Once the kick is done,** the NPC lets the hint go, not to be used for 60 s (`ClearHintNode(60)`), and fights on.
  - The hint failing its test on the way (`COND_HINT_INVALID`) ends it.
- *OpenBL's:* the kick plays in full before the NPC goes on. It turns until it is within 2 degrees of the hint's facing.

## NPCs throwing

The Chang brothers (`npc_VChangBrosBlade` and `npc_VChangBrosClaw` in `sp_giovanni_5`, `vampire.dll`'s `CNPC_VChangBros`) throw energy balls (code: `game::NpcCombat`; test: `tests/test_melee.cpp`). They fight hand to hand with their items, `item_w_chang_blade` (`anim_prefix` `katana`, `BaseLethality` 16, lethal) and `item_w_chang_claw` (`claw`, 13, aggravated), but their models name the attacks by the brother, `ACT_MELEE_ATTACK_CHANG_BLADE` and `_CHANG_CLAW`, so OpenBL loads those. They fight once the arena's relay, fired as Chang's dialogue ends, turns them on the player (`SetRelationship !player D_HT 6`).

**The throw** (`CNPC_VChangBros::SpawnEnergyBall`, `0x1036dd20`, run by the ranged-attack task): the brother plays `ACT_CHANG_RANGE_ATTACK` (`RangedAttack01`, 45 frames, 1.5 s) where he stands, the charge glowing in his hands (`chang_ball_charge_emitter`, on both hands' attachments; OpenBL on `Bip01 R Hand`). At the sequence's 0.591 (`RunTask`, `0x104ada38`) the ball, an `item_w_chang_energy_ball`, leaves 40 units ahead of his origin, 10 to the left and 50 up, along his facing raised 45° (the ball's `Launch`, `0x103efe40`: his angles with the pitch less 45), at 800 units a second (`0x104ada30`), gravity off, trailing `chang_projectile_emitter`.

**The flight** (the ball's `Think`, `0x103efa30`, every 0.1 s; its `Spawn`, `0x103ef670`, starts the clocks): for its first 0.65 s (`0x104e1600`) it is steered toward its target's origin plus 40 (`0x104e15f4`), 5000 units/s² (`0x104e15ec`) times the time since its last think, then flies straight; its speed is held between the launch's 800 and 1400 (`0x104e15e8`). So it climbs, curls toward the player and comes down fast: too fast to turn onto someone standing in the open, it lands a hundred or two units past them, on the floor or the wall behind.

**The ball** is the item's `playermodel`, `changball.mdl`: a sphere of 112 triangles in the autopsy table's texture, set by the base weapon's spawn (`0x10250ce0`). Its `Launch` draws three spins (`RandomInt(-30, 30)`) and throws them away, so it flies facing as it was thrown. The footage shows it, lit orange, as it bursts (`chang_brothers_fight.mp4`, 1:03).

**The detonation.** The ball's touch (with its physics collision, `0x103f00c0`) runs once. The ball stops, breaks the nearest relief (below), and detonates at its next think (`0x103ef780`):

- `grenade_frag_emitter`.
- An orange light (`TE_DynamicLight`): 255 180 100, exponent 0, radius 256 (`+0x910`, set at spawn), `grenade_lighttime` 3 s, `grenade_lightdecay` 2000 a second. So it is gone in an eighth of a second.
- Its "botch" sound (`WeaponSound` 13): `weapons/grenade/explode.wav`.
- A screen shake: amplitude 25, frequency 150, a second, within 256 units.
- A blast of the ball item's `Dmg`, "10 Aggravated Throwing DMG_BLAST", over the same 256 units ([damage.md](damage.md#blasts)). Everyone in reach takes the 10 dice less the falloff: 5 at 128 units, 1 at the edge. That includes the player, either brother and the props.

The ball is removed a tenth of a second later (vt+`0x1dc`, `0x1024f7f0`).

**The reliefs.** The touch also looks for a relief (`0x103f0200`). It takes the solid entities that take damage, are named `changcoffin...` in any case (`_strnicmp`, 11 letters, `0x103f01b0`) and whose bounds meet 80 units round the ball, and picks the one whose origin is nearest. That relief stops taking damage, so no ball finds it again, and gets one of `relief_damaged.mdl`, `relief_damaged2.mdl` and `relief_damaged3.mdl` at random (`SetModel`). It stays solid, keeping its old shape. The map's ten reliefs are all named `ChangCoffin01` ([chang_brothers.md](chang_brothers.md#the-reliefs)).

**In OpenBL** (`game::NpcCombat`, `game::break_relief`, `sim::World::radius_damage`):

- The ball stops a unit short of what it meets, and detonates at its next think.
- The player rolls the dice the blast leaves them (difficulty 6, no soak roll for aggravated, the player's automatic soak off). They are marked aggravated by Bloodlines' own damage bits, not `DMG_BURN`: the ball sets no one alight.
- Its `DMG_BLAST` throws the player and the other brother by the dice left of it, soaked or not ([damage.md](damage.md#thrown-by-a-blast)): 7 dice throw a player at 350 units a second.
- The NPCs and props in reach are hurt where the blast is worked out.
- A broken relief is known by its model, where the original clears its `m_takedamage`.
- The program draws the ball, the burst, its light (when the options' combat effects are on) and the shake. It prints the throws, the reliefs and the detonations: `combat: Chang charges an energy ball`, `… throws an energy ball`, `combat: an energy ball breaks a relief: …`, `combat: an energy ball detonates at …`, `Chang's energy ball catches you: …`.

**When they throw.** In the program the brothers throw from the gallery's ledges, as the original's `SCHED_VCHANGBROS_JUMP_TO_LEDGE` has them: a jump up, a second and a half's charge, the throw ([chang_brothers.md](chang_brothers.md), with their teleports, leaps and united attack). Only the blade's brother throws, and only in that schedule: the jump attack, due 16 s after a brother last landed on the gallery. `NpcCombat` alone (its tests) still throws from where the brother stands, a throw falling due 3 to 6 s after the last with the player more than 180 units away, which is OpenBL's. Not yet: the pillars Ming Xiao throws (`rules.txt`'s `ThrowAttackTime*`, another class). The ghost (`item_w_chang_ghost`: "12 Aggravated Throwing DMG_BLAST") is cut content, never thrown ([CUT_CONTENT.md](../CUT_CONTENT.md#the-chang-brothers-ghost-sp_giovanni_5)).

## NPC makers

`npc_maker`, `npc_maker_zombie` and `npc_maker_fleshpile` (Andrei's flesh piles, which make a runner only when he summons: [andrei_blood.md](andrei_blood.md#the-summon-the-piles-the-runners)) make NPCs (code: `sim::NpcMaker` in `src/sim/logic.cpp`; test: `tests/test_sim.cpp`, the tutorial's `guard_maker`). A maker carries the NPC's keys (model, `stattemplate`, `additionalequipment`, `player_reaction`, outputs such as `OnDeath`) and its own: `NPCType` (the class made), `NPCTargetname`, `MaxLiveChildren`, `MaxNPCCount`, `SpawnFrequency`, `Flag_StartDisabled`, `Flag_InfChild` and the other `Flag_*`. `Spawn` makes one where the maker stands, facing as it faces, with the maker's keys less its own; enabled (not `Flag_StartDisabled`, or after `Enable`; `Disable`, `Toggle`), it makes one every `SpawnFrequency` seconds. Never more than `MaxLiveChildren` alive at once, nor more than `MaxNPCCount` in all unless `Flag_InfChild`. `OnSpawnNPC` fires for each. The renderer draws NPCs made while the map runs (`CharacterRenderer::add_character`), armed as the map's; the maker itself is not drawn. The tutorial has 13 makers (the blueblood, the bum, the guard, the rats, thugs, the discipline lessons' victims). Not yet: `Flag_Fade` and the other flags, the makers' own outputs beyond `OnSpawnNPC`, saving what they made.

## The player's weapons

The player fights with any melee weapon carried, picked from the melee menu as the original picks them (the user's account of the original): F1 (`slot2`) opens it with the weapon wielded highlighted, the mouse wheel moves the highlight (and does not pick disciplines while the menu is open), the left button wields the highlighted weapon and closes the menu (that click does not attack); F1 again closes it. It offers the fists and each item carried that is a `sim::melee_item` whose attacks the player's body has (by its `anim_prefix` in capitals, or that plural: `ACT_MELEE_ATTACK_BASEBALLBAT`). An attack while sneaking behind someone unaware is a stealth kill instead of a swing ([stealth_kills.md](stealth_kills.md)). The weapon's activation gives the blows' dice and `Attack_Rate`; its wield model (`wieldmodel_m`, `_f`) is bone-merged into the player's hands while it is readied, and holstering (Z) puts it away. The renderer keeps the model asked for and puts it in the hands when the body is made or changes model. The body is first made when it is first seen, so until 2026-12-13 the first melee weapon wielded from first person was never drawn. The torch burns while wielded ([PARTICLES.md](../PARTICLES.md#torches)). The HUD draws the menu as the original does ([UI.md](../UI.md#weapon-menus)); F3 wears armour ([characters.md](characters.md#armour)). The program's `--give ITEM` puts an item in the player's inventory and `--wheel T,...` turns the wheel down at those times (scripted runs).

## Claws

Protean from its second level, and a frenzy, put a vampire in the clawed form ([disciplines.md](disciplines.md#protean), [frenzy.md](frenzy.md)): their trait effect groups take `item_w_fists` away, give `item_w_claws` (Protean 4 `item_w_claws_protean4`, Protean 5 `item_w_claws_protean5`; the Gangrel's frenzy the Protean 4 ones) and set the `Excluded_Equipment` stat to `Clawed_Form`.

**Who may wield what.** `Excluded_Equipment` (the character's attribute 0x1f) names one of `items.txt`'s `ExcludedEquipTables` ("equipment that is *not* wieldable by a particular critter"), each a set of excluded flags and a set of required ones. An item's `equip_mask` gives it flags, a bit each in `vampire.dll`'s order of names (`0x105c7638`): never 1, blueblood 2, no_blueblood 4, wolfform 8, no_wolfform 0x10, clawedform 0x20, no_clawedform 0x40, npc 0x80, no_npc 0x100; "normal" is no_wolfform and no_clawedform together. The reader (`0x1025b630`) starts a weapon or an armour (`item_w_*`, `item_a_*`) as normal and anything else as never, then adds the names written, any name but "never" taking never off. Of the 216 items 186 say nothing, 14 say `ClawedForm` (the claws and the monsters' fists), 13 `Normal`, and one each `WolfForm` (`item_w_wolf_head`), `Normal No_Npc` (the lockpick) and `Never` (the wallet). An item may be wielded when it is not never, has none of the table's excluded flags, and has one of its required flags if the table has any (`0x10220460`; `CBaseCombatCharacter::Inventory_Can_Wield`, `0x10335a70`):

| Table | Excluded | Required | So |
|---|---|---|---|
| `Default` (0) | ClawedForm, WolfForm | | everything but the claws and the wolf's bite |
| `Toreador` (1) | No_BlueBlood | | everything (no shipped item is marked) |
| `Clawed_Form` (2) | WolfForm | ClawedForm | the claws alone: not a gun, not the fists, not the empty hands (`item_w_unarmed`) |
| `Clawed_Form_Toreador` (3) | No_BlueBlood, WolfForm | ClawedForm | the same |
| `Wolf_Form` (4) | ClawedForm | WolfForm | the wolf's bite alone |
| the monsters' (`TzimisceCreation1`, `Gargoyle`, `ManBat`, ...) | | ClawedForm | their own claws |

**What comes to hand.** Each time a trait effect group goes on or comes off a character, `Inventory_Wield_Update` (`0x10335b80`) looks at the weapon in hand: if it may no longer be wielded, the last weapon held (+0xea4) is taken if that may be, else the best of what is carried (`GetNextBestWeapon`, `0x101413e0`: the heaviest by the item's `weight` that is usable and may be wielded: fists and unarmed 1, melee weapons 2, guns and thrown weapons 3, the claws 10), else `item_w_unarmed`. So the claws come out whatever was in hand, a gun included, and `CBasePlayer::SelectItem` (`0x100b7fe0`) refuses anything else while the form lasts (`0x100b80b1`). The claws are not in the weapon menus (`is_visible_in_hud` 0).

**The claws.** `anim_prefix` `claw`: the body's `ACT_*_CLAWS` activities (`models/character/shared/<sex>/claws.mdl`: the hunched idle, the ready stance, walk and run, block and dodge), with the wield models `models/weapons/claw/wield/w_m_claws.mdl` and `w_f_claws.mdl` on the hands. Their blows are `2 Aggravated Close_Combat_Brawl DMG_SUPERCLAWBITE` at a `BaseLethality` of 8 (Protean 4's 12, Protean 5's 16) where the fists' are `2 Bashing ... DMG_FIST` at 8: the same dice, but aggravated, which a vampire does not soak ([damage.md](damage.md)). `knockback_chance` 0.1 (the fists' 0.3), `Attack_Rate` 0.5, their own swish, deploy and put-away sounds (`sound_group` `Claws`).

**Their attacks** (`ACT_MELEE_ATTACK_CLAWS`, chosen as [above](#choosing-the-attack)): standing or moving forward or left, a swipe (`claws_attack_med`); strafing right, its mirror (`claws_attack_med_right`); backing off, a pounce (`claws_attack_jump`); in the air, `Claws_air`. The combos: the swipe, the leap (`claws_attack_far`; the mirror's is `claws_attack_far_left`), the heavy blow (`claws_attack_heavy`, whose victims are thrown: `ACT_KNOCKBACK_FLYING_INTO_*`); the pounce goes straight to the heavy blow. The windows are 0.5 to 0.9 of the swipe and 0.55 to 0.9 of the leap. How far each carries the player: [the lunge](#the-lunge).

Code: `formats::equip_mask`, `formats::ExcludedEquipment::allows`, `sim::Character::can_wield` and `next_best_weapon`; the program's `wield_update` runs each frame after the body model is settled and does what `Inventory_Wield_Update` does, and `hold()` and the F1 and F2 menus refuse what may not be wielded. Tests: `tests/test_vdata.cpp` (masks and tables), `tests/test_character.cpp` (Protean's claws, level by level), `tests/test_frenzy.cpp`, `tests/test_melee.cpp` (the attacks).

*OpenBL's:* when the form ends, what was held before the claws came out comes back (a gun readied, a melee weapon, or the empty hands). The original asks its last-weapon slot and, failing that, takes the heaviest thing carried (by the weights a gun before a blade before the fists); what that slot holds by then was not traced, so the two may differ for a player who went in bare-handed. OpenBL also keeps a count per item of what the groups give and take, so a frenzy over Protean's claws leaves Protean's when it ends; the original gives and takes items by name one at a time (`0x101f9a80`, `0x101f9af0`), and what it makes of two groups giving the same claws was not traced either.

## The player's guns

A gun picked from the F2 menu ([UI.md](../UI.md#weapon-menus)) is readied: the camera follows its `ranged` class (first person unless the player chose third), its wield model is in the player's hands, and Z flips the view, keeping the choice for guns (`camera_prefs`; [CAMERA.md](../CAMERA.md)), as the original does; wielding a melee weapon from F1 puts it away. The left button fires at most every `Attack_Rate` seconds while its magazine has rounds (held, for an autofire gun: [fire modes](#fire-modes)) (each gun's magazine is tracked, given full: the `Magazine` block's `Size`; a gun taken comes with the rounds in it, and one the player has already is taken as ammunition: [containers.md](containers.md#guns-and-their-rounds)); R reloads it from the rounds carried (`Character::ammo`, by the gun's class), and an empty one reloads by itself ([reloading](#reloading)). A shot goes from the eyes along the view (and its [punch](#recoil)), scattered by the player's [ranged accuracy](#ranged-accuracy) (not the gun's `SpreadAngle`, which only NPCs' shots use), and stops at the first brush, prop or NPC it meets (debris too); a prop takes the lethality × the gun's dice, unsoaked, and is pushed by it ([physics.md](physics.md#damage)); an NPC takes the [shot's damage](#a-shots-damage). It turns on the player, is knocked back only when shot from near enough ([below](#a-shots-knockback)), and dying falls limp, pushed along the shot. The F2 menu shows the rounds in the magazine and those carried. In first person the gun's `viewmodel` is drawn at the eyes facing the view (`CharacterRenderer::set_view_model`), with the hands bone-merged onto it (`models/hands/<male|female>/<shared|nosferatu>/v_*_hands.mdl`: the Nosferatu's for the Nosferatu; bones the view model lacks follow the hands' own copy of its sequence, as the lockpick's left hand does: [locks.md](locks.md#the-attempt)), in the nearest tenth of the depth as Source draws view models, so a wall never hides it; it plays `ACT_VM_DRAW` as readied, `ACT_VM_PRIMARYATTACK` (`ACT_VM_EMPTIED` for the last round), `ACT_VM_DRYFIRE` empty, `ACT_VM_RELOAD`, and between them `ACT_VM_IDLE` (`ACT_VM_IDLE_EMPTY` empty). The original draws view models with their own field of view (`viewmodel_fov` 54, against `default_fov` 75, both horizontal at 4:3); OpenBL draws it in the main view scaled across it by tan(main / 2) / tan(54 / 2), which matches a capture of the original's .38 in the hand to a few pixels. Muzzle flashes come from the models' animation events ([models.md](../formats/models.md#animation)): the view model's in first person, the body's gun's in third, each NPC's gun's. The shot kicks the view ([recoil](#recoil)). The view [bobs](../CAMERA.md#the-bob) as the player moves, and the gun drifts while idle. The health bar's emblem shows the gun with its rounds ([UI.md](../UI.md)). Shots leave tracers and [decals](damage.md#impact-effects), and the third-person body takes the gun's [stances](../CAMERA.md#weapon-stances).

**The player's projectile weapons.** The crossbow and flaming crossbow (`fires_projectile` 1, with a `projectile_model`) do not hit at once. `FireBullets` (`0x10268900`) makes each pellet a `vampireprojectile` (`0x101ef900`, launched by `0x101ef540`) instead of tracing it. The projectile starts at the shot's source, the eyes (*OpenBL's:* the crossbow itself, [CAMERA.md](../CAMERA.md#from-the-muzzle)), and flies straight along the pellet's scattered aim. Its velocity is the gun's `projectile_velocity` (850 for the crossbow, 1000 for the flaming one; `0x101efab7`) divided by the player's Celerity table, as an NPC's bolt is ([disciplines.md](disciplines.md#celerity)). It is drawn as its `projectile_model` (`bolt.mdl`), trailing its `projectile_particles` (the flaming one's `crossbow_flame_emitter`). Its touch (`0x101eec30`) calls `RangedDamage` (`0x10268330`) on what it touches, with its share of the volley. So a bolt that gets there does what a shot's pellet does: the same damage, hit group, knockback, blood and impact. A prop takes the lethality × the dice too. Neither bolt sticks (`projectile_sticks` 0): it is gone when it hits. It stops at the first character, prop or wall in its way. The shot's dice, gun and knockback are fixed when it is fired, so a gun put away while its bolt flies does not change the bolt. *OpenBL's:* a bolt flies at most the hitscan shot's 56,755.84 units; the original's flies until it touches something. The program traces each bolt every frame along its whole remaining way (the world, then an NPC's hitboxes) and strikes what that trace meets within the frame's step (`update_player_bolts`, `resolve_shot`). Seen in the program: a bolt into a guard of `sm_warehouse_1`, and into a bottle of `sp_tutorial_1`.

#### Stuck projectiles

*OpenBL's, on the original's rules.* A projectile weapon's bolt stays where it hits, the player's and NPCs' alike. In vanilla only an item with `projectile_sticks` 1 does: the throwing star and Ming Xiao's spit. The crossbows say 0, so their bolts vanish as they hit. OpenBL makes every bolt fired alone stick (not [a volley's](#volleys)), with the original's timings for a sticking projectile:

- **In the world** it stays 15 s (`CVampireProjectile`'s touch, `0x101eec30`: the time + 15 at `0x101eee14`).
- **In a prop or a character** it stays 75 s (`0x101eed66`) and moves with it: a prop's motion, or the bone of the hitbox it struck (the original parents it to the bone, `0x101ef04c`).
- **Its last 5 s** it falls (`MOVETYPE_FLYGRAVITY`, set by its physics step, `0x101ee850`, and its think, `0x101ee5a0`), to the floor.
- **Its trail** gives off for as long as it is there: the flaming crossbow's bolt burns on in the wall. When it goes, its trail gives off no more and what it gave off lives out 10 s (its removal, `0x101ee7d0`). Every projectile's trail now ends that way, a flying one's too; before, it vanished at once.

Where OpenBL differs from the original's sticking:

- **A body.** In the original a projectile in a character goes when the character dies (its physics step asks the parent's `IsAlive`, `0x101ee935`). OpenBL leaves it in the body until its time is up or the body is removed, since a bolt that kills would otherwise vanish at once. A prop broken or hidden takes its bolts with it.
- **Its place.** The original's projectile stops with its origin at the surface. `bolt.mdl`'s origin is its tail (the model runs 10 units forward of it), so a bolt stuck that way would be inside the wall. OpenBL sets it back 7 units, its tip 3 units in. As it starts to fall, it is drawn clear of the wall.
- **NPCs' bolts** stick in the world and in props. One that hits the player or another character vanishes as before.

The plain crossbow's bolt has no trail: the item names an empty `projectile_particles`, and `KeyValues::GetString` gives `BulletTrail_Emitter` only for a key not given (`0x1025a4bf`). OpenBL read an empty value as missing until 2026-12-20, so its bolts, the player's and NPCs', trailed `BulletTrail_Emitter`. An NPC's shot also becomes a projectile only when its gun has a `projectile_model` (`FireBullets`, `0x10268b52`).

Code: the program's `stick_bolt` and `update_stuck_bolts`; `game::NpcCombat::take_landed` gives the NPCs' bolts that met the world or a prop. Test: "Melee integration: under Celerity, bullets fly slowly enough to step out of their way" in `tests/test_melee.cpp` checks the item keys. Seen in the program: a bolt in a `sm_warehouse_1` container, standing out of it; one in a guard's left leg, moving with his bone; a wall bolt falling 10 s on and gone at 15 s. Not seen: an NPC's bolt stuck, a bolt in a moving prop.

#### Volleys

Mods give a shotgun projectiles for its pellets: the dragon's breath of the Unofficial Patch (18 a shot, `item_w_crossbow_flaming`) and of the Clan Quest Mod (16, `item_w_crossbow`), each pellet trailing fire. No weapon of the game itself fires more than one. The original is said to crash with them.

- **In the original** each pellet is an entity, `vampireprojectile` (`FireBullets`, `0x10268b52`; made at `0x101ef900`), and its trail another (`0x101ef99a`). The projectiles are solid boxes of no size (`0x101ee440`) that all start at one point; touching one another they do nothing (their touch returns when what it met is a projectile, `0x101eec30`). A trail's entity goes only 10 s after its projectile (`0x101ee7d0`), so quick firing piles them up: 32 to 36 entities a shot. Running out of entities would explain the crash, but this is *inferred*: the crash itself was not traced. The spent shells have no part in it ([models.md](../formats/models.md#shells-and-clips)).
- **In OpenBL** projectiles are no entities and never meet one another. Those of a volley are gone as they hit, as the original's (`game::projectile_stays`); only one fired alone stays, or one whose item has `projectile_sticks`. Until 2026-12-31 every pellet stayed in the wall and burned on for 15 s.

- **Their fire** (`FlameThrowerFire_Emitter`) burns for a second from the shot, where each pellet hit for the rest of it: an effect whose root has no `frames` lives a second (`engine.dll` `0x200ce380`), and the original removes the trail only 10 s after its projectile without turning it off. Until 2027-01-01 it gave off for all of the 10 s in OpenBL, pale blobs hanging about whoever was hit.

**The sound of the hit.** An item's `projectile_impact_sound` is played by each projectile where it hits (the touch, `0x101eec30`: volume 1, attenuation 0.8). Ming Xiao's spit has one in the game itself, both crossbows under the Unofficial Patch. OpenBL read none until 2027-01-01 (`sim::play_projectile_impact`). *OpenBL's:* the pellets of one volley, which hit together, make it once. `projectile_sound`, played as a projectile sets off (item `+0x500f0`), is named by no item found and is not read.

Tests: `tests/test_shells.cpp`; the sound, `tests/test_ming_xiao.cpp`; the fire's end, `tests/test_particle_system.cpp`.

#### Burning bolts

*OpenBL's.* A flaming crossbow's bolt (`crossbow_flame_emitter`) lights what is around it, flying or stuck, while it is there. The original's fire trails light nothing: its particles make no light, and the projectile makes none (`CVampireProjectile`, `0x101ef540`, `0x101efa30`). The light is a dynamic light of the engine's kind ([RENDERING.md](../RENDERING.md#dynamic-lights)): colour 150, 80, 30 at exponent 0, a radius of 128 units flickering between about 0.7 and 1 of it, renewed each frame under the bolt's own key (`kProjectileLightKey`), gone a tenth of a second after the bolt. There is none without Combat Effects, as there are no muzzle flash lights. Like every dynamic light it counts among the four drawn nearest the eye. Seen in the program: a bolt burning in `sp_tutorial_1`'s crate, its face and the bottles on it lit orange.

#### Throwing stars

*OpenBL's: cut content, built on the original's data.* `item_w_throwing_star` is a full item file. Its description jokes that the weapon was never finished ("you wish you had infomodel, wieldmodels and a projectile model"). `vampire.dll` has no class for it and registers no `ThrowingStar` ammunition; it only defines `sk_max_throwing_star`, read by nothing. No level, vendor or script gives one. OpenBL builds it as the item describes it, so a player given one (`--give item_w_throwing_star`, or a mod) can use it:

- **A gun to the player.** A `weapon_thrown` that fires projectiles counts as a gun (`sim::ranged_item`): in the F2 menu, readied, auto-switched to and equipped from the inventory as the guns are. The grenade (thrown, no projectiles) stays out. NPCs given one take it as their gun too (`NpcCombat`), playing the `THROWING_STAR` activities their models have.
- **The throw** is the gun path: one star a press every `Attack_Rate` (3.5 s), its `Dmg` (2 lethal, `Ranged_Combat`), `Accuracy` 6, flying at `projectile_velocity` 550 and sticking where it hits (`projectile_sticks` 1) as [stuck projectiles](#stuck-projectiles) do. It trails `BulletTrail_Emitter`, the default, since the item gives no `projectile_particles`. No muzzle flash: its `muzzleflash_particle` is empty.
- **Ten in the hand, ten carried.** The magazine is 10 (`Size`, `Default_Size`); the stars carried are capped by `cfg/skill1.cfg`'s `sk_max_throwing_star`, 10. R takes carried stars into the hand, in 1 s: a reload lasts the view model's sequence ([reloading](#reloading)), and with none OpenBL takes a second (the item's `ReloadTime`, 3.5, is not read). The infobar shows the Anaconda's pictures, which the item names.
- **Picked up again.** A star stuck in the world, a prop or a dead body comes back when the player passes within 24 units of it, feet to eyes, while carrying the weapon: into the hand, or the hand full, among the stars carried. One in a living character stays there. A star falling at the end of its 15 s is still picked up. (`pick_up_thrown` in the program.)
- **The body** takes the player models' `THROWING_STAR` set (`ACT_IDLE_THROWING_STAR`, `ACT_AIM_THROWING_STAR`, `ACT_RANGE_ATTACK_LAYER_THROWING_STAR`, ...; [CAMERA.md](../CAMERA.md#weapon-stances)), so in third person the arm throws.
- **Its models.** Every model the item names lacks `.mdl` and was never shipped (`models/weapons/throwing_star/...`). The unused `models/weapons/projectile/star_proj.mdl` was, and stands for the ground, wield, info and projectile models (`Rules::load`). Its texture, `oldchrome`, was not shipped either; the star's own material (`models/weapons/throwing_star/throwingstar`) was, and is drawn instead (`render::detail::model_material_name`). The view model `v_throwing_star.mdl` is missing: nothing is drawn in first person but the crosshair. The star is a flat disc about 10 units across. It flies flat, edge on to the eye behind it, and stands with its middle 3 units back of the hit, so half its edge is in the wall.
- **Silent.** Its sounds (`Weapons/Ranged/Throwing_Star/*.wav`) were not shipped.

Test: "Throwing stars: the cut weapon readied and thrown as a gun, on the model that was shipped" in `tests/test_ranged.cpp`. Seen in the program: `sm_warehouse_1`, readied from F2, a star thrown at the guard (the body's throw in third person), one thrown into the ground, stuck there, and picked up again by walking over it ("10 in hand").

### The flamethrower

`item_w_flamethrower` is no gun to the original: `CWeaponRanged_FlameThrower` (`vampire.dll`) throws a stream of burning links that fly, rise, meet things and go out. Until 2027-01-02 OpenBL fired it as a gun, a bullet and a muzzle flash every 0.2 s (the owner's report). Code: `game::Flamethrower` (`src/game/flamethrower.cpp`) and the program's `update_flames` and `update_flame_effects`.

- **The trigger.** A press (`0x103e2ec0`) plays `Activate.wav` and burns for at least 0.75 s. Letting go (`0x103e2e70`) plays `Deactivate.wav`. Empty (`0x103e3240`), it plays `Deactivate.wav` and `Empty.wav`, once a press. While it burns, every frame throws a link and takes a round (`0x103e2f30`, `0x103e31c0`, `0x103e3200`). It holds 150 rounds, 250 under the Unofficial Patch.
- **A link** (updated at `0x103e19b0`; 50 at most, the oldest given up, `0x103e1c00`) sets off at `ft_link_velocity` 800 plus the player's own speed. `ft_link_drag` 0.1 leaves it a tenth of its speed after a second, `ft_link_gravity` -100 makes it rise, and `ft_link_lifetime` ends it after 1 s. So the stream reaches some 313 units. Its trace meets water too (mask `0x46004033`).
- **Whom it burns** (`0x103e32b0`, `0x103e3570`). A character a link meets, or one within `ft_node_dmg_radius` 12 of a link (looked for every 0.05 s, `0x103e3930`), takes the weapon's damage (110 lethal and 1 aggravated, `Burn`), at most once in 0.5 s (`0x10449270`). One who can be set on fire burns at 18 hitboxes for 4 to 5.5 s. Props stop the stream and take nothing.
- **What it lights.** Where a link meets wood (surface `W` or `P`, `0x103e2470`) a `flame_cluster` burns for 3 s, and every 0.5 s gives 1 point of burning to whoever is within 24 units (`0x103e20c0`). The player too.
- **How it looks** (`client.dll`). `Flamethrower_Chain_emitter` on every link (`0x10027860`), placed by attach type 8: the root and all it gives off stay at the link. At the muzzle the `Inactive` pilot light or the `Active` jet (`0x100280a0`). Where a link ends, by the surface: steam on water, flames on wood, otherwise no effect of its own (`0x10027990`). The chain of a link that met something goes at once; that of one burnt out finishes.

*OpenBL's:*

- 30 links and 30 rounds a second, whatever the frame rate. In the original both go by the frame, so at 200 frames a second a full tank lasts 0.75 s.
- Flames flare where the stream meets any surface, a prop too, at most one in 0.1 s within 32 units; wood that burns within 12 units already is not lit again.
- With Combat Effects the stream lights what is around it.
- `Activate.wav`, 7 s long, is played again if the trigger is still held.
- In first person the links leave the muzzle as it is seen, and meet the crosshair's line 250 units out. In third person they go from the gun's muzzle to what the crosshair covers, as [shots](../CAMERA.md#from-the-muzzle) do.
- The noise, the end of Obfuscate and the body's firing motion come at each `Attack_Rate` (0.2 s).

Tests: `tests/test_flamethrower.cpp`. Seen in the program: the stream from the roof of `la_ventruetower_3` in both views, a guard of `sm_warehouse_1` burning and dead at the second hit, fire on the ground of `sm_oceanhouse_1`, and steam on the water of `hw_ash_sewer_1`. By tests only: wood burning on.

### Fire modes

A gun's attacks are its `Activation` blocks, looked up by `Tag` (`vampire.dll` `0x102517e0`; `formats::ItemDef::activation_index`, `primary`): `Primary` is what the left button fires, `Secondary` what TAB (`+wpn_secondaryatk`, bound by `cfg/default.cfg`) does. Their order in the file does not matter: the Uzi's `PrimaryMode2` comes first. A gun whose `Secondary` is `Toggle_Primary_Mode` (the Uzi, the Anaconda, the super shotgun) has a second mode, `PrimaryMode2`, and TAB switches between them (`0x10239270`). Going to mode 2 plays `ACT_VM_TOPRIMARY2` and the toggle block's `to_mode2` sound; going back plays `ACT_VM_TOPRIMARY1` and `to_mode1`. Then the infobar's `Weapon_Mode_Select` shows "Mode selected: " and the new mode's number: 0 or 1, as the server sends it and the client prints `%s%d`. Each mode has its own `Attack_Rate`, kick, crosshair sizes, knockback, dice and sounds. Each gun keeps its mode while put away and in a save (`Character::fire_modes`). In mode 2 the view model plays its second set: `ACT_VM_IDLE2`, `ACT_VM_IDLE2_EMPTY`, `ACT_VM_FIDGET2`, `ACT_VM_DRAW2`, `ACT_VM_FIRE2`, `ACT_VM_EMPTIED2`, `ACT_VM_RELOAD2` and `ACT_VM_DRYFIRE2`. The idles, the fidget and the dry fire are chosen by the mode at `0x10239416`, `0x102393e0` and `0x10238247`; the rest follow the same names. The Uzi's model has the second set and no `TOPRIMARY` sequences, so its switch shows nothing. The Anaconda's has both. The toggle waits for the next shot and then holds the next one for its block's `Attack_Rate` (*OpenBL's* reading of that rate). NPCs fire their gun's `Primary`.

**Autofire.** An attack whose block has `allow_autofire` `1` fires again while the button is held, as each shot comes due. The others need a press for each shot: `ItemPostFrame` (`0x10253ea0`) drops a held attack unless the attack allows autofire (`0x10257820`). A press starts the wait from now (`0x10254024`). Held, each shot adds `Attack_Rate` to the last one's due time (`0x102386c9`), so the beat holds; OpenBL fires at most one shot a frame. The Uzi's `Primary` fires every 0.10 s while held and its mode 2 once a press (0.30 s). The Anaconda is the other way round: one shot a press, and its mode 2 fires while held. The Mac-10 and the Steyr fire while held. The flamethrower does too, but by rules of its own ([below](#the-flamethrower)). Tests: "Fire modes: the guns' attacks by Tag, autofire, and the mode kept in a save" in `tests/test_ranged.cpp`.

### Zoom

A gun whose `Secondary` is `Zoom_Out_Loop` has a scope: the Remington M700 (`Scope_Ranges` `0, 5`) and the Steyr AUG (`0, 15`). TAB moves to the next of its `Scope_Ranges` and wraps back to the first (`vampire.dll` `0x10239d80`; the weapon's +0x914). Each range is a field of view, horizontal at 4:3 (the player's `m_iFOV`), and 0 is the view's own. Readying the gun starts at the first range that is 0 (`0x1023a2a0`). Zoomed:

- **The view.** It narrows to the range: the Remington's 5 degrees against the usual 75.
- **The mouse.** It slows by the same ratio, as `client.dll` slows it: the fov over `default_fov`, times `zoom_sensitivity_ratio` (1) (`0x100a5dc0`).
- **The view model.** It is hidden (player +0x1f14, `0x10174550`).
- **The crosshair.** It is `Crosshair_Zero` alone ([UI.md](../UI.md#crosshair)).
- **The shot.** It goes straight along the aim and its punch, with no scatter: `FireBullets` adds no spread while `m_iFOV` is set (`0x102689f7`). It is the zoom block's shot: its dice, `Ammo_Cost` and `Ammo_Fired` (`0x102387d4` takes the `Secondary` activation for the bullet). The Remington's zoomed shot is `15 Lethal` at `BaseLethality` 5, against `3 Lethal` at 10 unzoomed. The rate, the kick and the bloom stay the attack's.

Going in plays the zoom block's `zoom_out` sound and coming back plays `zoom_in`: the original's sound types 9 and 4, the other way round from their names. Both name `PLACEHOLDER/weapons/zoom_*.wav`, which does not exist, so zooming is silent ([CONTENT_ISSUES.md](../CONTENT_ISSUES.md#42-items-confirmed-unless-noted)). TAB waits for the last secondary's `Attack_Rate`, then holds both attacks for it (`0x102383b0`, the toggle's too). Putting the gun away ends the zoom. Reloading does not end it.

**Letting go.** The zoom ends whenever the gun is put away. `CWeaponRanged`'s `Holster` (`0x10239d10`, slot 0x4f0) sets the player's `m_iFOV` (+0x1e78) back to 0 and the scope's range (+0x914) to −1, so it comes back unzoomed. The gun is put away:

- by a switch to another weapon, or by its being dropped or taken away (`Weapon_Switch`, `Weapon_Equip`, `RemovePlayerItem`, `RemoveAllItems`);
- at death (`0x10163af0`, which also zeroes the fov, `0x10163db5`);
- in the claws or the beast's form;
- when a physics object is picked up (`player_pickup`'s Init, `0x1040cfd0`: the weapon in hand's `Holster`). Letting go deploys it again (its Shutdown, `0x1040d0a0`, slot 0x4ec), the weapon still the one in hand;
- by the `Holster` input (`CBaseCombatCharacter::InputHolster`, `0x1015f510`: `SelectItem item_w_unarmed`, giving the empty hands first if the player lacks them). Only `ch_dragon_1`'s elevator doors send it (`!player,Holster` as they open), and nothing brings the weapon back;
- for every conversation ([dialogue.md](../formats/dialogue.md#weapons));
- while a shop or loot window is open (below).

`togglecamera` (Z) with a gun that has `Scope_Ranges` sends `force_sniper_third_person` (`client.dll` `0x100ff86c`). On the server (`0x100d60c0`) that lets a zoomed scope go back to its first unzoomed range (`0x1023a2a0`), the gun staying out, whichever way the view flips. Nothing else ends it: the camera does not check the fov, so a scope can zoom in third person, where *OpenBL's* picture sways with it as in first ([CAMERA.md](../CAMERA.md#recoil-and-sway-in-third-person)).

A shop's and a loot window's opening sends `inven_holster dontunholster` (`client.dll` `0x1016ef73`, `0x1016f0f5`), and their closing `inven_holster` (`0x1016f302`). The plain inventory sends neither. `inven_holster` (`vampire.dll` `0x100d5f10`) toggles:

- With a weapon in hand, it takes the empty hands.
- With the empty hands, a flag (`0x106e7e90`) left by an earlier `dontunholster` is cleared and nothing more happens.
- Otherwise, with no argument, it takes back the last weapon (`SelectLastItem`), unless the player is busy. The busy test (`0x101681a0`) counts any of these:
  - a controller NPC (+0x1db0, `GetControllerNPC`), unless it classifies as 3 (`0x10175180`, vtable 0x228);
  - a script holding the player (+0xfe8);
  - an entity in use (+0x1040): a lock being picked, a sign being read, a [bomb being planted](triggers.md#bomb-sites);
  - a barter or loot window (+0x1eb8, set by `0x1017c600` with `showbarter` and `showloot`);
  - the view given to a camera (+0x19b4 with +0x1ec4 above 0, `0x1017cf90`) or to a camera track (+0x19c0, `0x1017d280`; +0x19cc, `0x1017d460`);
  - Elysium (the world's +0x49c at 2; [areas.md](areas.md)), or a level change under way (+0x4ac).

  A player in a frenzy is never busy (`0x10175180`).
- With `dontunholster`, it sets the flag.

So a window opened with a gun in hand puts it away and gives it back unzoomed. One opened with the empty hands leaves them. A shop opened from a conversation finds the hands empty already, and the conversation's end brings the weapon back. *OpenBL's:* the busy test counts what OpenBL has of these: a lock, a sign or a bomb site in use, a camera override, and the controller NPC (its `Classify`, `0x103a4890`, gives 2, so it always counts), and Elysium. A script's hold, the windows (whose closing may reach the server before or after the window's flag is cleared) and the level change are left out.

#### Holstering

**holster** (H in `default.cfg`) sends `inven_holster`: H puts the weapon in hand away, and H again takes it back. Z with a melee weapon runs it too, so H brings that weapon back as well.

**A click with empty hands** takes the last weapon back too. The empty hands' own `ItemPostFrame` (`item_w_unarmed`, vtable `0x104e7dbc` slot 0x4fc, `0x103f54a0`; read, not seen running) does it with the attack button down: it takes the last weapon held (`m_hLastWeapon`, +0xea4) unless that is the empty hands themselves, else the last melee weapon (+0xea8), else the first carried of `item_w_fists`, `item_w_claws`, `item_w_claws_protean4` and `item_w_claws_protean5`. It then runs that weapon's own `ItemPostFrame`, so a melee weapon swings with the same click. A gun comes out, and OpenBL fires it once it is [drawn](#the-draw). Until 2026-12-29 a click in OpenBL always readied the melee weapon chosen, even with a gun put away. *OpenBL's:* not on a ladder, where the gun comes back at the end of the climb.

**The view** (*OpenBL's*, agreed 2026-12-29). Putting a weapon away with H leaves the view as it is, and so does taking it back with H, with a click or with `lastinv`. A gun taken back in the other view keeps that view as the guns' choice (`camera_prefs`, as Z does). A melee weapon always comes out in third person, as it is fought with only there. In the original, a melee weapon's third person lasts only while it is in hand: the client's think sets the flag each frame from the `camera_class` of the item in hand (`client.dll` `0x100a5e5d`; cleared at `0x100a5f9b`), so H with a bat goes back to first person unless Z had chosen third. A gun taken back goes by `camera_prefs`. Z with a melee weapon still puts it away and goes to first person, as in the original: that is the key for the view. Code: `game::CameraMode::take_back`, the program's `put_away` and `hold` with `keep_view`; test: "Camera mode: a weapon taken back into empty hands keeps the view" in `tests/test_player_view.cpp`.

`SelectLastItem` (`0x10170b50`) does nothing when the player has no last weapon, as in a new game. *OpenBL's:* H then takes out the melee weapon chosen, the fists at first; so it does when the last weapon is no longer carried.

What is in hand stays there through level changes and saves. The original's saves keep it in the player's `m_hActiveWeapon`, `m_hLastWeapon` and `m_hLastMeleeWeapon`, which OpenBL reads. Its own keep it in the character's `hands` ([openbl_saves.md](../formats/openbl_saves.md)). A weapon that a conversation, a ladder or something carried has put away for the moment counts as in hand. Code: `sim::Character::Hands`, the program's `keep_hands` and `take_up_hands`.

Code: the program's `drop_zoom`, `settle_zoom` (the fov let go walking or not), `holster_command`, `busy`, `talk_began` and `talk_ended`; the physics hand's and the `Holster` input's in its `walk` (`sim::Player::take_holster_request`).

**The sway.** While the gun is in hand, two phases turn (`0x10236130`), one for pitch and one for yaw. Each turns at a speed picked at random from the item's `ZoomSwayDeltaMagnitudeMin` to `Max`, in radians a second (defaults 0.6 and 3). The speed lasts for a stretch picked from `ZoomSwayTimerMin` to `Max` seconds (0.5 and 2), easing from the last speed to the new one over the stretch (`0x10235bf0`). Zoomed, the view's punch is held at least at sin(phase) × 6 (1 − t) degrees, t being the weapon feat's value over 10 (at most 1). A novice's scope wanders up to 6 degrees; at 10 it holds still. The kick still throws the view past it. `client.dll` reads the same keys but never uses them. Code: `sim::ScopeSway`, `sim::ViewPunch::at_least`. Tests: "Zoom: the scoped guns' ranges, and the sway by the weapon feat" in `tests/test_ranged.cpp`.

### Botches and jams

The original never applies them. `items.txt` has `BotchTypes`, each with an owner's damage, rounds lost, a forced reload, a break or a drop (Misfire, Cylinder Falls Open, Slide Flies Off, Chamber Explodes...). It also has `BotchTables`, which pick three types for each kind of weapon. Every weapon's activation names one (`Botch_Table` `Pistols`, `Revolvers`, `Melee_Weapons`...). `vampire.dll` reads them all (`0x101eb6f0` the types, `0x101ebd30` the tables, the activation's reader at `0x10251434`), but only debug printouts read them back (`0x10255dd0`, `0x1021ebc0`, the console's `vbotchtypes` and `vbotchtables`). One other check reads whether the weapon's activation has a table at all (`0x102577e0`, from the NPC weapon drop at `0x1032ce40`). `m_bIsJammed` (weapon +0x89a) is only ever cleared: at spawn (`0x10250ac0`) and by a reload (`0x102552c0`). `DefaultReload` (`0x10254b00`) would let a jammed gun reload with no rounds carried. Nothing sets it, so no gun jams. OpenBL builds neither. A botched roll still counts for the [damage dice](damage.md).

### Ranged accuracy

The player's guns scatter by one number, `vampire.dll`'s `m_fCurrentRangedAccuracy` (code: `sim::RangedAccuracy`; test: `tests/test_ranged.cpp`), 0 to 99, which the crosshair shows too ([UI.md](../UI.md#crosshair)). Taking another item in hand starts it at 99 (`0x10160520`). Each frame a gun (an item of the firearm kinds) is in hand it drifts towards a size (`0x101600a0`), by the activation's `Crosshair*` keys (read as whole numbers, with defaults: `CrosshairMinSize` 0, `FireSize` 85, `FireSizeMin` 0, `WalkSizeMin` 50 / `Max` 70, `RunSizeMin` 70 / `Max` 90, `IncSpeedMin` 50 / `Max` 80, `DecSpeedMin` 3 / `Max` 99; `CrosshairFirePercent` 1), scaled by t, the weapon feat's value (`GetRawAttackValue`) over 10:

- At rest the size is `CrosshairMinSize`. With a movement key or jump held, it is the walking size from 60 units a second and the running size from 110. The walking size is `WalkSizeMax` + (`WalkSizeMin` − `WalkSizeMax`) × t³, and the running size the same with `RunSize*`.
- Turning: each frame the change of the view's pitch and yaw (the greater) times the frame's time, over 0.05, up to 1, gives a share of the way from `CrosshairMinSize` to the walking size. If that is more than the movement asked, it is the size, and the growing speed is scaled by the share too.
- It grows at (`IncSpeedMax` + (`IncSpeedMin` − `IncSpeedMax`) × t) × 3 a second and shrinks at (`DecSpeedMin` + (`DecSpeedMax` − `DecSpeedMin`) × t) × 3 a second, never past the size.

Each shot then blooms it (`0x10160560`) by (`FireSize` + (`FireSizeMin` − `FireSize`) × t − `CrosshairMinSize`) × `CrosshairFirePercent`, up to 99. The shot itself is scattered by the value before the shot (`0x10268170`): a spread of 0.285 × value / 99 (`0x10160680`), as a tangent off the line of sight, by x and y each the sum of two uniform numbers in [−0.5, 0.5], drawn again until x² + y² ≤ 1. A Brokk 17c held still settles at its smallest, 12, a scatter of up to 2 degrees (sooner the better the feat); just drawn it is at 99, up to 16 degrees.

The original's frame for the turning is a usercmd's, so its turning counts for less the faster the game runs; OpenBL takes the turn's rate at 60 frames a second whatever its own frame rate (OpenBL's choice). The speed the original compares is the player's whole velocity, vertical too, as OpenBL's is.

### A shot's damage

What a bullet does is worked out by `RangedDamage` (`vampire.dll` `0x10268330`, whose debug strings name the steps) and the dice damage callback (`0x1022f640`). It is the same for the player's shots and NPCs' (code: `sim::ranged_damage`; test: `tests/test_ranged.cpp`, "Shots"):

1. **The lethality** is the attack value as for a blow: `BaseLethality` + the attacker's value of the `Dmg`'s feat (`Ranged_Combat`: Perception + Firearms) − `SkillRequirement`, not below 0 (`0x10258290`), and at least 1 (`0x10268474`). It goes in as the hits of the shot's `CVDmg_t`, rolled ahead (flag 8), so no damage dice are rolled.
2. **Bashing on the supernatural.** A lethal hit from a `weapon_firearm` on a victim that is Kindred or whose template is `Supernatural` becomes bashing, unless the template sets `Disallow_FirearmsToBashing` (only the `Gargoyle`'s does) (`0x1022f7a5`: "Changing lethal firearm damage to bashing because target is...").
3. **The soak** is any dice damage's ([damage.md](damage.md#dice-damage)): the victim's `Automatic_Soak_Successes`, plus a roll of its soak feat for the kind the hit now is, unless the bits are aggravated. This is capped at the hits.
4. **The defence.** A Kindred victim (the template's `Kindred`; the player always) then rolls `Defensive_Maneuvers` (Dodge + Wits) at `Defense_Difficulty_PC` (3) or `_NPC` (7). Its successes less its ones come off what got through ("Supernatural Rolling Defense against Firearm", `0x10268568`). Mortals roll none.
5. **The damage** is "Lethality that went through × BaseDamage × Multiplier" (`0x10268706`). BaseDamage is the `Dmg`'s number: the Brokk's 2, the Remington's second mode 15. The multiplier is the share of the volley's pellets that struck the victim, times the victim's damage filter for the kind. A zombie's head replaces the share with `zombie_headshot_mod` (10; `CNPC_VZombie::TraceAttack`, `0x103e0430`). The cvar `debug_forced_bullet_damage` (−1: off) overrides it. The points then go on as any damage's ([damage.md](damage.md#taking-damage)).

A new Brujah (Ranged 1) does 5 × 2 = 10 with the Brokk to the tutorial's thug, a mortal with nothing to soak a lethal hit: two shots kill him. A thing that is not a character (a prop, a breakable) is not soaked: it takes the lethality × the base damage × the share as plain damage, which `RangedDamage` puts in place of what `TraceAttack` queued ([physics.md](physics.md#damage)): a barrel of 40 breaks in four of those Brokk shots.

**NPCs' shots and swings at props.** An NPC's shot is the same `FireBullets`, so a pellet whose line meets a prop or a breakable before the foe strikes it, each thing once a volley by its share of the pellets, as the player's shots do. A flying bullet that meets one strikes it with its pellet's share. An NPC's swing runs the same `MeleeSwingStep` (`UpdateCharacter` runs `MeleeSwingUpdate` for every character), so a physics body or a breakable whose box its strike overlaps takes the weapon's dice in points, once a stretch. OpenBL's shots and swings went through props or past them, hurting only their foe. Code: `game::NpcCombat::shoot_thing`, `swing_at_things`. Tests: "an NPC's shot that meets a prop strikes it" and "an NPC's swing strikes a breakable prop" in `tests/test_melee.cpp`. *Not drawn:* a swing's impact on a prop (the shot's is). *OpenBL's:* the scripted gunmen of `stray_shot` (the tutorial's raid) still hurt nothing. Their gun is not one a fighter holds.

**The hit groups do not count.** The NPCs' and the player's `TraceAttack` (`0x10266780`, `0x10162c60`) scale the hit by `sk_npc_head` (2) and the like. They scale the damage info's plain float, which the dice damage then overrides (`AddMultiDamage`, `0x101c2d20`, takes the `CVDmg_t`'s result when there is one). So in the original a headshot does what a body shot does, apart from the zombie's own head ([ORIGINAL_ISSUES.md](../ORIGINAL_ISSUES.md)). The scale only decides whether a hit in the head kills (and so leaves no blood behind). OpenBL's headshots count: [below](#headshots).

**Pellets.** A shot fires its activation's `Ammo_Fired` pellets (the reader's default is its `Ammo_Cost`, at least 1; `0x10259378`). The Ithaca and the super shotgun fire 8, every other gun 1. Each pellet scatters on its own: the player's by the [ranged accuracy](#ranged-accuracy), an NPC's within its `SpreadAngle`. `FireBullets` (`0x10268900`) traces each pellet and counts what each meets. Then it strikes each thing once, with the share of the pellets that met it as the multiplier. A shot takes its `Ammo_Cost` of rounds (every gun's is 1), and its line reaches 56,755.84 units (the bullet function, `0x102387b0`). Projectiles (the crossbows, and every NPC bullet while the player's Celerity slows them) carry a pellet's share each.

*OpenBL's:* every pellet makes its own impact, hole and tracer on what it meets. The original makes one impact for each thing struck, on the volley's last pellet's line ([damage.md](damage.md#original-oddities), oddity 7). A zombie's head is decided by the last pellet that struck it. The original uses the volley's last pellet's line, whatever that one met.

**Read but unused.** An activation's `Accuracy`, `WeaponRanges` (nine squared distances) and `GrossPointBlank` (ten values, 50 by default) are parsed and copied with the weapon. Neither DLL reads them again, so in the original range does not change a shot's damage. OpenBL's does: [below](#range).

### Headshots

*OpenBL's*, agreed by the user on 2026-12-28; nothing of it is the original's. The player's shot in the head does more, by what the victim is:

| Victim | A headshot does |
|---|---|
| A person | 2 times |
| A vampire, or anything else supernatural (the template's `Kindred` or `Supernatural`) | 1.5 times |
| A boss (the template's `Boss`, or the map's `is_bossmonster`) | 1.25 times |
| A zombie | 10 times, as in the original (`zombie_headshot_mod`) |

- The head is the hit group 1 of the hitbox the shot meets. The other groups count for nothing, as before.
- Each pellet counts by itself: of a shotgun's eight, only those that met the head are worth more.
- The factor is on the pellet's share, so after the soak and the defence.
- Not a flamethrower's or any other burn's.
- Nobody's shots at the player, nor an NPC's at another, have headshots.

Bosses are marked in two places. Some templates have `Boss` (the Sheriff's, the Gargoyle's, Ming Xiao's, the werewolf's); Bach, Andrei, the Chang brothers and others have only the map's `is_bossmonster`. Either makes a boss here.

Code: `sim::headshot_scale`, `sim::headshots`, the program's `resolve_shot`. Test: "Shots: a headshot counts for more, by what the victim is" in `tests/test_ranged.cpp`.

### Range

*OpenBL's*, agreed by the user on 2026-12-28. A handgun's or a submachine gun's damage falls with the distance the bullet has flown: whole up to the first distance, half from the second on, evenly in between. It is the same for the player's shots and NPCs'.

| Gun | Whole up to | Half from |
|---|---|---|
| The .38 (`item_w_thirtyeight`) | 750 units (19 m) | 1200 (30 m) |
| The Anaconda (`item_w_colt_anaconda`) | 700 (18 m) | 1500 (38 m) |
| The Brokk 17c (`item_w_glock_17c`), the McLusky (`item_w_deserteagle`) | 600 (15 m) | 1200 (30 m) |
| The Braddock (`item_w_mac_10`), the Lassiter (`item_w_uzi`) | 500 (13 m) | 1000 (25 m) |
| The Steyr Aug (`item_w_steyr_aug`) | 1600 (41 m) | 3200 (81 m) |

- The rifle, the crossbows and the flamethrower are as they were. So are the shotguns: their spread already leaves few pellets on a far target.
- Every pellet by its own way; a bullet slowed by Celerity by the whole way it has flown.
- What is not a character (a prop, a lock) takes the whole damage from any distance.
- A gun's accuracy is not touched.

**Why not the game's own table.** The activations' `WeaponRanges` and `GrossPointBlank` look made for this, but they cannot be used as they are: several mods' pistols carry a copy of the shotgun's table, and the Anaconda's second mode has one that contradicts its first. A new key, `DamageRange "full half"`, in an activation of an item's file sets both distances, and `0 0` takes a gun's away ([MODS.md](../MODS.md)).

Code: `sim::DamageRange`, `MeleeWeapon::range`, `give_damage_range` (character.cpp, where the seven guns are listed), `NpcBlow::flown`. Tests: "Shots: a gun's damage falls with distance by its DamageRange", "Shots: a mod's gun has its own DamageRange, and may take the game's away" in `tests/test_ranged.cpp`.

### Staking

*OpenBL's*, by rules the user agreed to on 2026-12-28. A crossbow's bolt or a heavy blow of a blade can go through a vampire's heart and freeze them. The original has only what is left of it: six items' files say `can_stakedmg "1"`, which nothing in `vampire.dll` was found to ask, and a stake was cut ([CUT_CONTENT.md](../CUT_CONTENT.md#the-stake)).

**When.** All of these have to hold:

- **The weapon** has `can_stakedmg`: the two crossbows, the katana, the Sheriff's sword, `item_w_avamp_blade` and `item_w_chang_blade`. A blade stakes only with a blow [made to throw](#a-throw-is-won), such as the katana's third. A mod's weapon can have the key too ([MODS.md](../MODS.md#a-new-item)).
- **The hit** is the player's, it lands, and it leaves the victim alive with less than a quarter of their health.
- **The victim** is a vampire (their template's `Kindred`; among them, by the data, the office guards of the Ventrue tower, `VentrueGhouls`, and of the Sabbat's ghouls the one with the Mac-10, `SabbatGhoulMac10`), no boss (`Boss`, or the map's `is_bossmonster`), nobody with a conversation (`dialogname`) and not `invincible`. They are not in the air, not on fire, and not already held by a power, a feed or a stake.
- **The chance** comes off: 25 in 100, and 5 more for each point the weapon's feat (Ranged or Melee; the Sheriff's sword goes by Brawl) is over twice the victim's Stamina, 5 less for each under. That is the measure of a [throw](#a-throw-is-won), a tenth for each point of difference, as a feat is an attribute and an ability together. A bolt that meets the chest (hit group 2) has 25 more. Never more than 90.

| The attacker's feat | Stamina 1 | Stamina 2 | Stamina 3 |
|---|---|---|---|
| 4 | 35, in the chest 60 | 25, 50 | 15, 40 |
| 7 | 50, 75 | 40, 65 | 30, 55 |
| 10 | 65, 90 | 55, 80 | 45, 70 |

A blow or a bolt that stakes neither throws nor knocks back.

**Staked.** The victim throws up their arms, stiffens and arches back, and stops there, 1.5 s in, standing. They stand so for 10 s in all: they do not breathe, blink, look about, speak, move, fight, dodge or block, and the disciplines they had on are over. A bolt stays in their chest, as [bolts do](#stuck-projectiles). To the other systems they are held as by a power: [oblivious](squads.md#oblivious), and the map hears `OnIncapacitatedStart`. While an NPC is held, by a stake or by a power, what they were on their way to (a noise they went to look into) waits, and does not move their body.

**How it ends:**

- **The player's melee blow**, with any weapon or none, is their death, whatever they would have soaked.
- **They can be fed on**, though every one of these vampires' templates says `NoBiting`: nobody can drink from them otherwise. They do not resist. The ten seconds wait meanwhile, and the letting go ends it.
- **Any other hit wakes them**: a shot, a blast, fire, somebody else's blow, a power aimed at them. Presence, which is laid on whoever is near, does not.
- **After ten seconds** they come to by themselves. Either way they play `ACT_DISORIENTED` once and fight on.

**Whom it concerns.** In the unmodded maps: the Hallowbrook's Sabbat (`la_bradbury_2`), the Blood Hunt's hunters (`sm_hub_2`), the Ventrue Tower's guards (`la_ventruetower_2`), the two with claws in the warehouse (`sm_warehouse_1`), the tutorial's shovelheads, and a few more. Hunters with crossbows cannot stake the player.

The pose is the victim's part of the stealth kill with the stake, which the game ships and never plays (`ACT_SNEAKATTACK_SUCCESS_VICTIM_TALLATTACKER_STAKE`, men's and women's), from 0.19 of its cycle, as the stake goes in, to 0.6, where it is held. (The katana's unused finishing move has its victim off the ground on the blade, which looks wrong on someone left standing.) A model without it stands as it stood. The stake is not kept in a save, as a power's hold is not: loaded, they are free.

Code: `sim::stake_chance`, `World::can_be_staked`, `Npc::staked`, `game::DisciplineVictims::stake`, the program's `stakes`. The program prints the chance ("stake 70%: through the heart"). Tests: `tests/test_staking.cpp`.

### A shot's knockback

A shot knocks an NPC back only from near enough. Before the damage is taken, the NPCs' slot `0x528` (`0x1029fbe0`, every V NPC class's: humans, vampires, zombies, the werewolf, the gargoyle ...) measures the distance from the shot's source to the NPC's middle. Within the activation's `MajorKnockbackDist` the shot throws it (`ACT_KNOCKBACK_FLYING_INTO_*`). Within `MinorKnockbackDist` it plays a small one (`ACT_KNOCKBACK_SMALL_HIGH_*`). Farther, or with both 0 (the reader's default, `0x10259518`), there is no knockback at all. The side struck picks the direction, from the table at `0x10579690` (`0x1013d900`). The knockback (`0x10344f80`) is refused for a dead NPC and for a template with `Disallow_Knockbacks` (`Tutorial_Jack`, the zombies, the Sheriff, the Sabbat leaders, the SWAT heavies, ...).

Only four guns set any: the Ithaca and the super shotgun throw within 105 units and knock back within 250. The Anaconda knocks back within 400. The Remington's scope (its second activation) knocks back within 1500, and so do the super shotgun's and the Anaconda's second activations within 250 and 350. Every other gun's shot never knocks anyone back. The player's own slot `0x528` does nothing (`ret 8`), so shots never knock the player back.

**The player with a gun in hand.** While the player holds a ranged weapon (item flags `0x6000`), a blow knocks them back only if the attacker's template has `KnockbackRangedPlayer` (`0x1016eb20`, the player's `CanBeKnockedBack`). Those are the werewolf, the gargoyle, the hengeyokai, the man-bat, Ming Xiao, the Sheriff, the Sabbat leader and Andrei. A thug's bat still hurts but no longer knocks back a player who is aiming.

Code: `sim::KnockbackDistances`, `Character::knockbacks`, `Character::knockback_ranged_player`; test: `tests/test_ranged.cpp`, "Shots: knocked back". *OpenBL's:* a thrown NPC is thrown by the shooter's weapon feat, as a blow's thrower is. The guns use their first activation until the second modes are built.

### Reloading

The guns reload as Source's weapons do, with Bloodlines' changes (`CWeaponRanged`, `vampire.dll`). R starts a reload when the magazine has room and rounds are carried (`DefaultReload`, `0x10254b00`). So does an empty magazine with rounds carried, once the fire buttons are up and the gun may fire (`ItemPostFrame`, `0x10254125`), unless the item's `item_flags` has 2 (no gun has: theirs are 0; the default is 8). The view model plays `ACT_VM_RELOAD` and the gun's `reload` sound plays. The reload lasts that sequence of the view model, over the player's time scale (Celerity's rate, as the view model plays; 1 s without a view model: `0x10254cd0`), and the gun fires no sooner. When it ends the magazine takes what it has room for of the rounds carried (`FinishReload`, `0x102552c0`) and may fire at once. Putting the gun away lets the reload go, and no rounds go in.

**In a feed, a zombie's grab or a stealth kill** the weapon does nothing. `CBasePlayer::ItemPostFrame` (`0x10174ce0`) returns at once while the player is paired with someone (+0x1538, +0x153c), so R starts no reload, an empty magazine does not reload itself, and a scope or a fire mode does not change. A reload the pair cut into ends once it is over, its rounds going in then. No other weapon can be taken either, nor the one in hand put away (`SelectItem`, `0x100b7fe0`). Code: the program's `grappling` and `pick`.

The item's `ReloadTime` is not the reload's length. Neither DLL times anything by it; client.dll only turns it into the item description's reload text (`Item_Reload_Str_Mapping`). The Brokk 17c's says 3.5, but its view model's reload takes 70 frames at 30 a second, 2.3 s.

A gun with `reload_single` (the Ithaca M37; `m_bReloadsSingly`) loads a round at a time (`CheckReload`, `0x10255050`). It first plays `ACT_VM_RELOAD_BEGIN`, which loads nothing, then `ACT_VM_RELOAD` once for each round, each with the sound. It stops when the magazine is full, when the rounds run out, or after the round under way if fire is pressed with rounds in (`0x10239680`). Then `ACT_VM_RELOAD_COMPLETE` plays, and the gun fires after it. Firing an empty gun plays the `empty` sound and `ACT_VM_DRYFIRE`, and the next try waits for that sequence to end (`0x10238230`).

**What the reload looks like.** The view model is the gun alone. The arm that brings the new magazine belongs to the hands, the player's second view model (`models/hands/...`). The Brokk's view model has only twelve bones. The weapon's `SendWeaponAnim` (`0x10253390`) gives the hands the sequence of the activity that its table (`ActivityOverride`, `0x1024f210`) makes of the gun's. So the Brokk's `ACT_VM_RELOAD` becomes the hands' `ACT_VM_RELOAD_GLOCK`, falling back to `_PISTOL` and then the plain activity. The tiers are those of the [weapon stances](../CAMERA.md#weapon-stances), except that the Uzi's and Mac-10's view rows name their own (`_UZI`, `_MAC10`). The hands' sequence lasts as long as the gun's. OpenBL had played the hands' sequence named after the gun's sequence, which no gun's reload has, so the left hand stayed put and the magazine came from nowhere.

The body, seen in third person, gets the reload as a layer over whatever it is standing or moving in. `SetAnimation`'s `PLAYER_RELOAD` (`0x10164e62`, called from the reload's start at `0x10254d08`) puts `ACT_RELOAD_LAYER`, through the gun's table (`ACT_RELOAD_LAYER_GLOCK`), on the player's overlay layer (`0x1015fbb0`). It plays at the player's time scale. Like Source's layers, it blends in over the first fifth of its cycle and out over the last. A layer that is still playing is not started again, so the Ithaca's shells share one. A reload readies nothing; only attacks do.

All three start when the reload sound plays and run on the same clock. Switching the camera mid-reload shows the gun, the hands and the body as far through the reload as the sound is. The view model keeps playing while unseen. It is drawn from where it has got to, without replaying the flashes and shells it passed, and a sequence that ended while unseen comes back as the idle. Code: the program's `view_activity`, `hands_activity` and `body_layer` (`game::player_view_activities`, `src/game/weapon_stances.cpp`); the renderer's `set_view_model` and `set_player_body`. *OpenBL's:* a move that takes the whole body (a stealth kill, the embrace, a knockdown, a scene's move, the war form's change) ends the layer. Of the original's animators for these special states, only one has been read, and it clears the player's layer (`0x10165330`).

**A shot's layer.** Each shot lays its own layer over the body on the same overlay layer. The guns' shot (`CWeaponRanged`, `0x10238580`, which every gun's vtable holds at `+0x5d0`) plays the view model's fire. It then calls the owner's `SetAnimation(PLAYER_ATTACK1, 1)` (`0x10238661`). With a gun in hand, `SetAnimation` (`0x10164dfc`) keeps the stance and passes `ACT_RANGE_ATTACK1_LAYER` as the layer. The gun's table names its rows without the 1: `ACT_RANGE_ATTACK_LAYER_GLOCK`, then `_PISTOL`. The 1 asks for a restart, so every shot starts the layer over, even while the last one is still playing. A shot replaces a reload's layer, and a reload replaces a shot's. The Glock's (`glock_attack_layer`) is 15 frames at 30 a second (0.47 s) with the snap flag, so it has no blend. It squares the upper body into a two-handed hold for that half second, with the sequence's own aim layer and recoil delta (`glock_attack_delta`), then snaps back to the aim. The same call stamps the readiness (`0x1016498a`), so only a shot readies a gun. An empty gun's click (`HandleFireOnEmpty`, `0x10238230`) plays the dry fire and calls neither. OpenBL had readied the gun on the click too. Code: the program's `fire` and `body_layer`. *Not yet:* the frag grenade's and Chang's thrown powers' layers, which call it with no restart (`0x103ee556`, `0x103f2245`): the player cannot use those weapons yet.

### The draw

A gun taken in hand fires, zooms and reloads only once its view model's `ACT_VM_DRAW` has played out. Bloodlines' `DefaultDeploy` (`vampire.dll` `0x10253b70`) plays no animation: it keeps the draw activity on the weapon (+0x854) and the deploy sound. The ranged weapons' `WeaponIdle` (`0x10239350`; the base's is `0x10254eb0`) plays it once the idle time has passed. It then sets the owner's next attack (`m_flNextAttack`, +0x1564) to the draw's end (the weapon's idle time, which the animation sets) and the gun's own attacks to now. Until then `CBasePlayer::ItemPostFrame` (`0x10174ce0`) runs only the weapon's busy frame, so nothing fires or reloads. An owner without the player's +0xa8 object, presumably an NPC, waits 0.2 s after a deploy instead.

*OpenBL's:* the draw plays as the gun is readied. The original holds it back until a frame with no fire button down (`WeaponIdle` runs only then), so a trigger held through the switch could fire first. The draw's length is the view model's sequence, at the [celerity](disciplines.md) rate as the other view model times are. Code: the program's `ready_gun` (`draw_until_`).

### Out of ammunition

A gun with no rounds in it and none carried can be taken in hand like any other. It stays there and clicks dry until the player takes another.

The original has the code to put it away: `ItemPostFrame` (`vampire.dll` `0x102540ca`) would take the next best weapon (`ReloadOrSwitchWeapons`), `DefaultDeploy` (`0x10253b70`) and `Weapon_CanSwitchTo` (`0x1032db60`) would refuse the gun, and `GetNextBestWeapon` (`0x101413e0`) would pass it over. All four ask `HasAnyAmmo` (`0x10253a70`) first, and that is always true. It is true if either of the weapon's two kinds of ammunition is there (`HasAmmo`, `0x10253ab0`), and a kind the weapon does not use counts as there (`UsesAmmo`, `0x10253b40`: `m_iAmmoTypes`, −1 without a `Magazine` block). No item in vanilla, the Unofficial Patch or Prelude II has two `Magazine` blocks, and no weapon class of those overrides either function but the physics hand's.

Until 2026-12-31 OpenBL did put an empty gun away. With a hotkey on one, each press took it in hand and at once swapped it for another gun.

`GetNextBestWeapon` is still what picks a weapon when the one in hand may no longer be held: the heaviest one carried that may be wielded. Every gun and thrown weapon weighs 3, the melee weapons 2, and the fists 1. Code: `sim::Character::next_best_weapon`; test: "Disciplines: Auspex's auras, how far, and Protean's heat above it" in `tests/test_character.cpp`.

### Under water

Every gun fires under water. `ItemPostFrame` (`vampire.dll` `0x10254001`) would run `HandleFireOnEmpty` in place of the attack with the eyes under water (water level 3). It does that only for a weapon without `m_bFiresUnderwater` (+0x8b4, named in the data description). The base weapon's constructor (`0x101ee2e0`) clears that flag, but `CWeaponRanged`'s (`0x10238070`) sets it, and so do the melee weapons' (`0x103e9ac0`). No item turns it off, so the check never bites. (OpenBL briefly made guns click under water, in 3d7a19e, before this was found.)

### Recoil

Each shot kicks the view (`CWeaponRanged`'s kick, `vampire.dll` `0x102397b0`, called after the shot, `0x10255ad5`; code: `sim::GunKick`, `sim::ViewPunch`; test: `tests/test_ranged.cpp`). The kick is in degrees, by the activation's `Kick*` keys, with defaults (`0x1025944f`): `KickPitchMin` −0.75 and `Max` −10, `KickPitchDeviationMin` 0.2 and `Max` 3, `KickYawMin` −0.2 and `Max` −1.5, `KickYawDeviationMin` 0.1 and `Max` 1. Pitch is Source's, so negative is up, and negative yaw is to the right. With t the weapon feat's value over 10 (0 to 1), the kick's pitch is `KickPitchMax` + (`KickPitchMin` − `KickPitchMax`) × t², plus a uniform number within ± the deviation, which runs the same way from `DeviationMax` to `DeviationMin`. The yaw is likewise. There is no roll. `KickTime` is read by neither DLL.

The kick goes to the player's punch angle, `m_vecPunchangle`, through `ViewPunch` (`0x101710b0`): its velocity gains 20 times the kick. `DecayPunchAngle` (`0x1011f720`) springs it back on the player's clock. Each step the angle moves by the velocity, the velocity is damped by (1 − 9 × the step's time) and pulled back by the angle times 65 × the step's time (at most 2), and the angle is clamped to ±89 pitch and ±179 yaw. Once both squared lengths are under 0.001 both go to rest. The view adds the punch, and so does the gun's view model (client.dll's normal view, `0x10191427`; `CalcViewModelView` gets the punched angles). So does the aim of the next shot (`0x10176520`), and so does the turning the [ranged accuracy](#ranged-accuracy) notes (`0x10160222`). A Brokk 17c at feat 0 kicks about 7.5 degrees up; at feat 10, about 1.75.

Guns whose base kick is 0 (the .38) still jitter by the default deviations, as the original's do. The kick is OpenBL's to draw only in first person: in third person the punch moves the aim but not the camera (the original's third-person camera wasn't checked).
