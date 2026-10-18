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

What a hit does is dice: `rules.txt`'s `Melee_Reactions` read the attacker's successes over the defender's. At −3 or below the attacker is blocked hard, at −1 blocked; the defender dodges with an attack at −3 or below, dodges at −1, blocks at 1, blocks staggering at 4, and above that is hit and knocked back (the hit record's four reactions, one per side the victim is struck from). The fists' activation: `"Dmg"` `2 Bashing Close_Combat_Brawl DMG_FIST`, `BaseLethality` 8, `SkillRequirement` 1, `knockback_chance` 0.3; `MeleeDamageScalar` 1. Not yet: NPCs have no character sheets, so nothing is rolled or damaged, and NPCs neither react nor block the player's way.
