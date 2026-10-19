# Melee

Fighting hand to hand, as `vampire.dll` runs it. Code: `openbl/game/melee.hpp`; tests: `tests/test_melee.cpp`. The attacks' data is in the models ([formats/models.md](../formats/models.md)): each attack sequence has a direction mask, the next attack of its combo and a combo window, and hit records.

## Readying

A melee weapon's `"camera_class"` is `melee`, so readying one puts the view in third person ([CAMERA.md](../CAMERA.md)). `item_w_fists` ("Unarmed" in its print name, `anim_prefix` `fist`) is one; `item_w_unarmed`, no weapon readied, is `noswitch`. In the viewer, the left mouse button readies the fists and attacks; Z with them readied holsters them, back to unarmed and first person, as `client.dll`'s togglecamera does with a melee weapon (`inven_holster`).

## Choosing the attack

An attack asks for the weapon's attack activity (`ACT_MELEE_ATTACK_<weapon>`, `ACT_MELEE_AIR_ATTACK_<weapon>` off the ground) and `0x10160f90` picks among its sequences by the movement buttons held (`m_nButtons & 0x79a`: forward 8, back 16, strafe left 512, strafe right 1024, also jump and the turn buttons), against each sequence's direction mask:

- mask −1: never picked this way (combo steps);
- mask 0: taken at once when no movement button is held, else kept as the fallback;
- any other mask: taken at once if the buttons it shares with those held are all the movement buttons held; else kept, the last one sharing forward or back, or the last sharing a strafe.

Then the one sharing forward or back, else the one sharing a strafe, else the fallback. For the fists: standing, `fists_attack_JabLeft`; moving forward, `Fists_attack_W1` (with a strafe too, the later `W2`); strafing right, `fists_attack_JabRight`; strafing left (no attack of its own), the jab; backing off, `fists_attack_jump` (its mask, 16, is the back button); in the air, `Fists_air`.

With the fists readied and standing, the body takes the fighting stance, `fists_ready` (ACT_READY_FISTS), as footage of the original shows (a sewer fight, fists raised between attacks).

Committed to an attack, the controls do nothing until it is over: the movement keys and jump are ignored, and the attack's own root motion carries the player instead (turned to the facing, colliding as walking does, also when a lunge leaves the ground for a moment). `Fists_attack_W1` lunges 94 units in its first 0.27 s (up to about 490 units a second, 172 over the attack), `W2` and the jabs step in at 66 to 79 a second, the long right steps in and back. Each attack faces where the view looks as it starts (`cl_meleefaceattack` 1; a combo's next attack too) and keeps that facing, its motion with it, while the camera turns freely around the player, as footage of the original shows (the camera swung right round during a chain of attacks, the body holding each attack's direction). Footage of the original (Chinatown, running into a chain of attacks) also shows the stop: the street scrolls on after the attack starts and slows over about a second, rather than stopping dead.

## Combos

`0x10160dc0` tells whether the attack under way is in its combo window: its cycle between the window's first and second values (0.5 to 0.9 on most fist attacks, 0.65 on the jab). An attack pressed then chains the sequence's next attack; OpenBL starts it when the cycle reaches the window's third value (0.91). Outside the window the press is lost. The fists' chains: jab, long right, roundhouse kick; right jab, left jab, roundhouse; W1, W2 (whose next, `Fists_attack_W3`, does not exist); jump attack, roundhouse. A new attack waits for the item's `Attack_Rate` (0.5 s for the fists) from the last one's start.

## Hits

Each hit record gives a stretch of the attack (start and end cycles), a bone (a forearm, a hand, a foot) and a value: 15, 20, 25 or 30 on the striking records. Records of value 1, followed by 1, 1, −1, −1, −1, come in pairs with them and are left out. OpenBL takes the value as the reach: a sphere of that radius about the bone, posed as the attack is at that moment, is tested against NPCs as upright cylinders 16 units round and 72 tall, each struck once an attack. Whether the value is the reach, and how the original tests hitboxes (`BoneHitboxVolumes`, the models' hitbox sets), is not confirmed. The viewer prints what it hits.

## Resolution

What a blow does, as `vampire.dll` works it out (read from its code; code: `sim::roll_melee` and the functions beside it in `openbl/sim/damage.hpp`, `World::character`, `World::hurt_npc`; tests: `tests/test_damage.cpp`).

**The sheets.** An NPC's character sheet is its `stattemplate` keyvalue's template in `npctemplate*.txt` (`TutorialThug`, `Tutorial_Jack`), merged over its `ParentTemplateName` chain like the clans' ([characters.md](characters.md)); OpenBL falls back on `NPCGeneric`. Its General block says whether it is `Kindred` (which soak feats it uses) and gives its `DamageFilterBashing`, `…Lethal`, `…Aggravated` and `…Flame`, the part of each kind of damage it takes (most 1, 0.95 or 0.9 for lethal; some bosses far less). A thug has 20 health (`Max_Health`), Jack 819.

**The rolls** (`CBaseCombatCharacter::CalcAndStoreMeleeDiceRolls`, made for each defender as the blow is aimed; OpenBL rolls when the blow lands, which comes to the same):

- **Attack** (`GetRawAttackValue`): no dice. The weapon activation's `BaseLethality`, plus the attacker's value of the `Dmg`'s feat (the sum of its bases: Brawl + Strength for `Close_Combat_Brawl`), less its `SkillRequirement`, not below 0. A new Brujah (Strength 2, Brawl 1) attacks at 8 + 3 − 1 = 10 with the fists, every time; Potence adds to Strength, so to this. The cvar `raw_attack_value_forced` (−1: off) overrides the feat's value.
- **Defence:** the defender's `Defensive_Maneuvers` (Dodge + Wits) rolled at `Damage_Info`'s `Defense_Difficulty_NPC` (7; the player's is 3): its successes less ones. Against the player, NPCs add a bonus capped by the cvar `defense_bonus_cap` (not yet).
- **Soak:** the defender's soak feat for the weapon's damage (`Soak_vs_Bashing`, Armor_Rating + Stamina + Soak_Pool, for a mortal hit by fists) at `Soak_Difficulty_NPC` (7; the player's 3).

**The margin** is the attack less the defence and the soak. `rules.txt`'s `Melee_Reactions` read it, each threshold "this or less" (`0x10349830`, `0x103498b0`): for the attacker, −3 blocked hard, −1 blocked, else it hits; for the defender, −3 a dodge with a counter-attack, −1 a dodge, 1 a block, 4 a staggering block, else hit and knocked back (the hit record's four reactions, one per side the victim is struck from). Missing from the file, `vampire.dll` uses −3, 0; −4, −2, 0, 2.

**Dodging and blocking** (`WasMeleeBlocked`): only a defender holding a melee weapon (`IsHoldingMeleeWeapon`; for NPCs, their `additionalequipment`: the tutorial's thug with a baseball bat, the shovelhead with claws) and facing the attacker (in front of it) dodges or blocks, when the defender's reaction says so; then the blow does nothing. Everyone else takes it whatever the margin. (A virtual check on the defender, vtable +0x510, also has to pass; OpenBL takes it as being alive.)

**The damage** (the damage callback, with `CVDmg_t` flag 8 for blows rolled ahead): the margin is the hits, at least 1, with no further roll; the defender's `Automatic_Soak_Successes` and, unless aggravated, the soak rolled above (at most the hits) come off them. So the soak roll counts twice, against the margin and against the damage. What is left, times the defender's damage filter, goes onto its health. `Automatic_Str_Successes` is added only when the damage's source is Strength itself, not a feat. With the fists, the new Brujah does about 8.3 a blow to the tutorial's thug (two defence dice and one soak die at 7): three blows kill him. Nearly every blow lands; a margin of 4 or less needs the thug to roll 6 or more successes.

**Hurt and killed,** an NPC fires `OnDamaged`, and at 0 health `OnDeath` (the player as activator): 417 `OnDeath` outputs in the shipped maps (the tutorial's counters and popups among them). The viewer prints each blow: the rolls, what the defender does, the damage and the health left.

The fists' activation: `"Dmg"` `2 Bashing Close_Combat_Brawl DMG_FIST`, `BaseLethality` 8, `SkillRequirement` 1, `knockback_chance` 0.3. (`MeleeDamageScalar` in `rules.txt` is Ming Xiao's.)

**In the way.** Living NPCs stand in the player's way as Source's human hull, 26 units across and 72 tall (`contents::Monster`, part of the player's mask as in Source's `MASK_PLAYERSOLID`; `World::trace`): walking into one stops a hull's width short of it, as a wall does, and the use ray stops at it. The dead let the player through, as do rats, prone NPCs and taxi drivers. Makers, cameras, payphones and newscasters are not characters at all: no sheet, no blows.

## Reactions

What the NPC does, on screen (code: `game::NpcActions`; tests: `tests/test_melee.cpp`). Each is a chain of activities found through the NPC's model and its includes (a thug's come from `models/character/shared/male/*.mdl`), played from the start; their root motion moves the NPC in the world, swept as its hull against walls and other NPCs, and at the end of the chain the NPC is back to its idle. The renderer plays what `EntityState::sequence` names in place of the idle.

**Knocked back.** Each hit record has four reaction slots, by the side of the victim the blow comes from: in front, at its right, behind, at its left. Each holds up to four activities (a count at +40 of the record), one picked at random; a side with none takes the front's (`CBaseCombatCharacter::GetKnockbackActivity`). An NPC struck is turned square to the blow on that side (+180°, +270°, +0° or +90° from the blow's direction). So the fists' jab knocks a man it meets face on back (`ACT_KNOCKBACK_SMALL_HIGH_BACK`, about 33 units), one struck from behind forward; `W2` and the roundhouse kick throw him (`ACT_KNOCKBACK_FLYING_INTO_*`). A flying knockback throws the NPC (`m_KnockbackVelocity`, set at `0x102a0290`): away from the attacker over the ground at 220 + 180 t units a second and up at 200 + 110 t, t a tenth of the attacker's raw attack value (`GetRawAttackValue`: Brawl + Strength with the fists). A new Brujah (t 0.3) throws a man 274 and 233 units a second, about 0.6 s in the air and 160 units away at 800 units/s²; a strong one (t 0.8) about 260 units, as footage of the original shows (a Nosferatu's punch throwing a man several metres, who lies about a second and gets up). In the air the NPC plays the throw (`ACT_KNOCKBACK_FLYING_INTO_*`), then the flight's loop, swept as its hull; on the ground the landing, which ends with it getting up. Struck against a wall it stops there and drops (`ACT_KNOCKBACK_FLYING_WALL_HIT`, `_FALL`, `_LAND`).

**Dodging and blocking** play `ACT_DODGE_ATTACK_`, `ACT_DODGE_`, `ACT_BLOCK_` or `ACT_BLOCK_HEAVY_` and the held weapon's `anim_prefix` (`baseballbat_block`; the claws' prefix `claw` is plural in the activities, `ACT_BLOCK_claws`), facing the attacker. Blocked (the attacker's reaction blocked or blocked hard), the player recoils: the attack's blocked activity (`ACT_BLOCKED_REACTION_LEFT`) in the weapon's form (`_fists`), played as an attack, so the controls wait for it. The original warns defenders as the blow is aimed (`MeleeRollAndSendNotice`), so they raise their guard before it lands (`ACT_PREBLOCK_*`); OpenBL decides and plays it when the blow lands. With the fists' attack value a block is rare: the tutorial's thug needs four successes on his three dice.

**Dying.** The original's NPCs die as ragdolls (`ACT_DIERAGDOLL` is a single pose to start one from); with no physics yet, OpenBL throws the dead NPC as a flying knockback, away from the blow (`ACT_KNOCKBACK_FLYING_INTO_` the knockback's direction), and holds the landing where it lies (frame 15 of its 90). Footage of the original shows the dead lying flat and the melee weapons they held dropped beside them (not yet).

Not yet: NPCs do not fight back; what `knockback_chance` (0.3 for the fists) and `KnockbackPreventTime` decide (the hit code knocks back only when a check on the victim, vtable +0x518 or +0x640, says so); ragdolls; the defence bonus; NPC sheets and poses are not saved.
