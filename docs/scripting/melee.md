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

- **Attack** (`GetRawAttackValue`): no dice. The weapon activation's `BaseLethality`, plus the attacker's value of the `Dmg`'s feat (the sum of its bases: Brawl + Strength for `Close_Combat_Brawl`), less its `SkillRequirement`, not below 0. A new Brujah (Strength 2, Brawl 1) attacks at 8 + 3 − 1 = 10 with the fists, every time, 11 with the clan's effect (`Clan (Brujah)`: `Close_Combat_Brawl` +1, [characters.md](characters.md)); Potence adds to Strength, so to this. The cvar `raw_attack_value_forced` (−1: off) overrides the feat's value.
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

## NPCs fighting back

NPCs holding a weapon for hand-to-hand fighting fight the player (code: `game::NpcCombat`; tests: `tests/test_melee.cpp`). That is their `additionalequipment` item whose damage goes by a close-combat feat (`sim::melee_item`: `Close_Combat_Brawl` for fists and claws, `Close_Combat_Melee` for knives, bats and swords; the claws' `item_type` is `hidden`), when their model has the weapon's attacks. Activities name the weapon by its `anim_prefix` in capitals, or that plural: `ACT_MELEE_ATTACK_TIREIRON`, `ACT_READY_BASEBALLBAT`, `ACT_RUN_CLAWS`. In the tutorial: the thug with the baseball bat and the clawed shovelhead (the thug with the .38 shoots: [NPCs with guns](#npcs-with-guns)); not Jack. Across the maps, `item_w_fists` arms 85 NPCs (zombies, thugs such as sm_warehouse_1's `thug_outback`, the pier's vampires) and the claws 31; `item_w_unarmed` (no `anim_prefix`) arms none. Without a weapon's run or ready sequence (the undead models have only `ACT_MELEE_ATTACK_FISTS`), an NPC runs and stands with `ACT_RUN` and `ACT_IDLE`. The 58 `npc_maker_zombie`s of hw_cemetery_1 name an `item_w_fists_zombie` that no item file defines: their zombies come unarmed ([NPC makers](#npc-makers)).

**Joining.** Struck by the player, an armed NPC fights at once; one that hates the player (`player_reaction` `D_HT`) joins once it sees them, as its senses have it ([perception.md](perception.md#eyes-and-ears): its seek distance and view cone, stealth, Obfuscate), and turns toward the player's noises it hears. What it does then is the melee's: [NPCs in a melee](#npcs-in-a-melee).

**Fighting.** Not reacting to anything, the NPC turns to face the player (360° a second) and does what the [melee](#npcs-in-a-melee) has it do: runs up (`ACT_RUN_<weapon>`; by the map's node graph when it cannot go straight, [AI graphs](../formats/ai_graphs.md#pathfinding)) at its sequence's speed going forward (the `move_yaw` blend's animation at 0), as the player's hull swept against walls, NPCs and the player, up 18-unit steps; moves about the player; attacks. Footage of the original shows a tire iron swung every 1.5 to 2.8 s.

**Its blows** strike as the player's do (the attack's hit records, its bones posed, against the player as a cylinder 16 units round and 72 tall, once an attack) and are rolled the same way the other way round: the NPC's attack value (its weapon's lethality, plus Melee + Strength for a bat, less the skill required), the player's defence and soak rolls at the player's difficulties (3). Landing, they take the damage off the player's health (`Player::hurt`, which the tutorial's unkillable player survives) and knock the player back by the side struck, as NPCs are, the controls waiting until it is over; a flying knockback throws the player as NPCs are thrown (away from the attacker, harder for its higher attack value): the throw (`ACT_KNOCKBACK_FLYING_INTO_*`), the flight's loop while in the air, and once down the landing, which lies a moment and gets up again (`ACT_KNOCKBACK_FLYING_LAND`). Of the two families answering these activities with equal weight, OpenBL plays the gut one (`knockback_flyinggut_*`): footage of the original (Ming Xiao's tentacle) shows the thrown player tumble, lie on his back about 1.5 s with the legs up, and rise in half a second, as `knockback_flyinggut_land_back` does; `knockback_flying_land` sits up at once. The landing's first frames carry on from the flight (the legs still up from it), so it is never played from standing. Footage of the original shows the player knocked down by a tire iron.

**The guard.** TAB (`+wpn_secondaryatk`, "Toggle attack mode" in `kb_act.lst`) held with a melee weapon readied raises the guard (`ACT_PREBLOCK_fists`). `vampire.dll` counts the player as blocking (`WasMeleeBlocked`, `0x10160e90`) while the player's activity is `0x1154` or `0x52`. A blow from in front (the half the player faces, as for NPCs) that the dice say is dodged or blocked is: the player plays the block (`ACT_BLOCK_fists`, `_HEAVY_` staggering), dodge or dodge with a counter-attack (`ACT_DODGE_ATTACK_fists`, whose own blow strikes), and takes nothing; blocked, the NPC recoils (its attack's blocked reaction). Blows from the side or behind are never blocked. With the bat thug's attack value of 6 a guarded Brujah blocks most of his swings.

**Losing the player** (`NpcCombat`'s memory of them; the original's enemy memory and `SCHED_TROIKA_CHASE_ENEMY_LKP`). An NPC fighting that no longer sees the player keeps where it last knew them: their true place for 2.5 s more (Source's free knowledge, `AI_DEF_FREE_KNOWLEDGE_DURATION`), then the last place seen, moved to where a noise of theirs is heard. It runs there (the schedule's path to the enemy's last known position, tolerance 24 units), looks about for 3 to 6 s (`ACT_ALERT_FIDGET_AGRO_LOOKAROUND_<weapon>`, the plain one, or `ACT_ALERT_FIDGET_LOOKAROUND`), idles up to a second, waits 10 to 30 s and looks about again, as the schedule re-runs. Not built of it: the 2.5 s walk on past the spot in a random direction (`TASK_GET_DIRECTED_PATH_TO_ENEMY_LKP_RND`, `TASK_WALK_PATH_HUNT`), the step back of `SCHED_TROIKA_WAIT_FOR_OCCLUDED_ENEMY`, and the squad and flanking variants. A minute unseen (Source's `AI_DEF_ENEMY_DISCARD_TIME`, 60; both numbers Source's defaults, not read from `vampire.dll`) it gives up: it hates the player still and fights again on sight, but is no longer fighting (cops counted out of the pursuit, [reactions.md](reactions.md#cops)) nor alert, and stands where the hunt ended (the original's idle schedule resumes there, a patrol path where it has one). A chase stuck for 1.5 s looks for its way again with the link it could not walk kept off ([AI graphs](../formats/ai_graphs.md#pathfinding)); a hunt's chase stuck 4 s hunts where it stands (the original's `COND_ENEMY_UNREACHABLE`). The "scouring the area" `NPC_STATE_HUNTING` with its `SCHED_TROIKA_HUNT_*` schedules is behind `debug_allow_npc_hunting`, 0 in the shipped game, so no NPC does it. The viewer prints the steps ("combat: thug_outback loses sight of the player").

**Warned.** As the player's swing begins, each NPC it is aimed at (within 100 units, in front) that can dodge or block is rolled for then (`MeleeRollAndSendNotice`), and starts its block or dodge at once; the blow uses that roll when it lands.

Not yet: NPCs with guns or no weapon do not fight; NPCs do not path round obstacles (they walk straight at the player); the weapons the dead drop (footage: the tire iron picked up, "Item Gained: Tire Iron"); what `knockback_chance` (0.3 for the fists) and `KnockbackPreventTime` decide (the hit code knocks back only when a check on the victim, vtable +0x518 or +0x640, says so); ragdolls; the defence bonus; NPCs' poses are not saved (their sheets are: [openbl_saves.md](../formats/openbl_saves.md)).

## NPCs in a melee

What an NPC that fights hand to hand does while it sees the player, as `vampire.dll`'s melee schedules have it (code: `src/game/npc_brawl.cpp`, `NpcCombat::brawl_think` and `brawl_act`; tests: `tests/test_melee.cpp`). Read from `SelectScheduleMeleeCombat` (`CNPC_VHuman`'s `0x10385e40`, which the vampires share; the Chang brothers' `0x1036d800`), the tasks' `StartTask` and `RunTask` cases in `CAI_BaseNPCTroika` (`0x102a1910`, `0x102aacf0`), and the schedules, which the DLL keeps as text. The viewer prints each change ("combat: thug_2 moves about the player").

### Places

The melee manager gives out the places in a melee (`0x1025d880`-`0x1025e0ae`; code: `game::MeleePlaces`). The DLL makes three managers, "Normal", "Player" and "Boss", of two places each; every NPC is given "Normal" as it spawns (`0x10298c57`) and nothing asks for another, so **a map has two places**: two NPCs fight and the rest wait.

- **Taking one** (`CanEnterMelee`, `0x10385ab0`): its own if it has one, a free one, else the place of the member farthest from its enemy, if that one is farther than the asker. So one that comes nearer than a fighter takes that fighter's place. One holding a gun does not ask from farther than 200 units, nor for 5 to 10 s after leaving.
- **Leaving** (`MustLeaveMelee`, `0x10385d70`; a human's choice only): its place taken, or 200 units off with both places full. One holding a gun leaves 7.5 to 15 s after it came (OpenBL's NPCs hold a gun or a melee weapon, not both, so this is not built).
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

**No pause between attacks:** the weapon's next attack time is the swing's end (`0x103e9e00`). What spaces them is the victim: a player knocked back is not open to attack until the knockback is over and `knockback_no_attack_time` (1 s) more (the player's knockback sets the time, `0x101606e0`; the weapon's condition asks it, `0x10160f60`). An NPC victim is always open. Code: `NpcCombat::player_knocked`.

**The knockbacks these attacks name** (`ACT_Knockback_biguppercutleft`, `ACT_Knockback_smallhighleft`) exist in the models only under the shared weapon names (`ACT_KNOCKBACK_BIGUPPERCUTLEFT_MELEESHARED_ONEHAND`, `_TWOHAND`), which the weapon classes' activity tables fall back on: a victim's reaction is looked for as its weapon's, plain, then shared (`MeleeMoves::reaction`, `NpcActions::react`). Without that fallback a Chang brother's blow never knocked the player back, and he struck again at once from where he stood.

### With a place

Each time what it does ends, in this order (a human's; the Chang brothers' own choice has only the lines marked *):

1. Its place lost: it waits its turn (above).
2. `COND_SHOULD_DODGE`, `COND_SHOULD_BLOCK`: the dodge*, the block (OpenBL: [warned](#npcs-fighting-back), as the player's swing begins).
3. `COND_SHOULD_KICK`, `COND_SHOULD_STEPBACK`: the kick, the step back (`ACT_STEPBACK`, facing the player).
4. `COND_CAN_MELEE_ATTACK1`*: the attack.
5. Not too far*: `SCHED_TROIKA_MELEE_IDLE`, up to four combat moves of half a second to a second round the player, 80° to 120° off its facing, to the side away from the other fighter (the manager's, `0x1025df40`; either side when alone). No room to either side: it stands facing the player half a second. Cut short when it can attack, and when the player is too close or too far.
6. Too far, a friend between it and the player: `SCHED_TROIKA_MELEE_CIRCLE_ADVANCE`, two combat moves round them. (A Chang brother teleports instead*: [chang_brothers.md](chang_brothers.md).)
7. 100 units off or more*, or the player above or below it by 64 units for 3 to 4 s: `SCHED_TROIKA_MELEE_ADVANCE`, a run to within 36 to 100 units, cut short when it can attack and after 2 to 3 s.
8. Else*: `SCHED_TROIKA_MELEE_ADVANCE_SLOW`, closing in at the combat move's pace, until it can attack or the player is 200 to 264 units off.

**The step back** is wanted (`GatherMeleeConditions`, `0x102b2570`, ten times a second) once it has attacked since its last one, or 3 s after it: a time in five while the player is too close, and a time in eleven while it is in reach with nothing to strike with.

**The combat move** (`ACT_COMBATMOVE_<weapon>`; the shared `combatmove` of `meleeshared_onehand.mdl` for most): a looping sequence blended by `move_yaw` (the direction of travel against the facing, to the right positive), 35 units a second forward and 46 sideways, the NPC facing the player throughout. Room for a move is asked first (`0x102a1650`: 40 units a second ahead and 64 to the side, for the move's time; OpenBL also asks for a floor under its end). A weapon's activities fall back as the weapon classes' activity tables do: the Chang blade's on the katana's, then the shared one-handed ones.

**Where OpenBL differs.**

- The melee kick (`SCHED_TROIKA_MELEE_KICK`) is not built. Its condition asks a flag of the weapon held that was not traced to any weapon, and in play NPCs are seen to kick only at doors (the door schedules, also not built: OpenBL's NPCs open them).
- A schedule's interrupts are looked at ten times a second, as its conditions are gathered; damage ends what the NPC does (the knockback takes over).
- **The idle's moves are cut short only by a condition come up since it was chosen.** The original's schedule is cut short by one that holds: with the player nearer than its nearest attack it would start over ten times a second, each time to either side. OpenBL lets the move run.
- **A combat move's direction is turned to** (270° a second), not jumped to; closing in stops 34 units from the player (the hulls meet at 29).
- `COND_ENEMY_UNREACHABLE` and `COND_ENEMY_OCCLUDED` are OpenBL's own hunt ([Losing the player](#npcs-fighting-back)), which goes on from 2.5 s after sight is lost; an NPC touching the player knows where they are whichever way it faces.
- An NPC and the player moved into each other are moved apart.
- Whether a blow knocks the player back at all is OpenBL's (below, "Not yet").

## Dropped weapons

A dead NPC drops the weapon it held (code: `sim::World::drop_weapon`; test: `tests/test_melee.cpp`): its `additionalequipment` item, when that is droppable (`is_droppable`), a weapon (`item_type` `weapon_*`) not `hidden`, and has a world model (`playermodel`, the `g_*.mdl` ground models; not `w_null.mdl`). Fists, claws and `item_w_unarmed` stay, as does the weapon of an NPC with `cantdropweapons` (it is looted from the body instead: [containers.md](containers.md#bodies)). The item, an `item_*` entity of the item's class, lies on the floor a step to the NPC's right where it died (the body may fly on). Using an `item_*` entity, dropped or placed by the map, puts it in the player's inventory, fires `OnPlayerPickup` and removes it. The viewer draws them with the prop renderer (`PropRenderer::add_entity_model`), lit from 16 units above them (lit at the floor's surface, a bat came out green). Not yet: the weapon in the NPC's hand, the item falling and tumbling, the original's pickup message.

## Ragdolls

A dead NPC falls limp (code: `game::Ragdoll`; test: `tests/test_melee.cpp`; the viewer). From its pose when it died (the renderer's, `CharacterRenderer::bone_pose`), each solid of its model's `.phy` that names a bone becomes a rigid body at its mass centre, with the solid's mass, moving as the blow threw it: a flying knockback's launch, else 120 units/s away from the player and 40 up. Position-based dynamics in 8 substeps a step: gravity 800, the `ragdollconstraint`s holding each child bone's origin to its parent and its turn from the bind pose within the x, y and z limits (about the child's axes, as a rotation vector), and each body's box corners and middle pushed out of brushes and props along the surface they crossed, most of their slide taken back (friction). Bones without a solid ride on their parent as posed; those above every solid (`Bip01`), on the root body. Still for a second (no body moving 10 units/s over a step), it sleeps. The renderer draws the bones it gives (`set_ragdoll`) instead of the animation; the entity moves to the pelvis, so it is drawn where it is seen. The original's Ipion ragdolls are not matched: their masses, damping and friction, the solids' own shapes, NPCs and the player pushing them.

## Weapons in hand

NPCs hold their `additionalequipment` weapon (code: `CharacterRenderer::set_weapon`; the viewer, as each map loads): the item's wield model (`wieldmodel_m`, or `wieldmodel_f` for models under a `female` folder; not `w_null.mdl`), bone-merged as Source merges bones: its bones named as the character's (`Bip01 Pelvis` up to `Bip01 R Hand`, in the baseball bat's) are placed as the character's are now, the others (the weapon's own) ride on their parents as in its bind pose. It is lit as its holder and hidden with them, and goes when they die (dropping it). Guns too. Not yet: NPCs' idles and walks for holding a weapon (`ACT_IDLE_<weapon>`), so a bat sticks out of a hand hanging as for an empty one.

## NPCs with guns

NPCs holding a gun (`additionalequipment` of `item_type` `weapon_firearm`) fight too (code: `game::NpcCombat`; test: `tests/test_melee.cpp`, the tutorial's thug with the .38). They join as melee fighters do. Where one sees the player (a clear line from 56 units up to the player's eye) within its gun's `Range` (OpenBL reads it as 40 units a unit: the .38's 35 is 1400), it stands, turns to face them, aims (`ACT_IDLE_<class>`) and fires (`ACT_RANGE_ATTACK_<class>`, in place); otherwise it closes in as a melee fighter does, by the node graph when it must, until it sees them. The models name guns' activities by weapon class, not by `anim_prefix`: OpenBL's table (`game::gun_class`) gives the .38 and S&W M64 `SMITH`, the Glock `GLOCK`, the Anaconda `ANACONDA`, the Desert Eagle `DESERTEAGLE`, the mac-10 and Uzi `SUBMACHINEGUN`, the Ithaca `M37`, the Steyr `STEYR`, the Remingtons `REM700`, the crossbows `CROSSBOW`, the super shotgun `SUPERSHOTGUN`. Shots come every `NPC_Attack_Rate_Min` to `_Max` seconds at `NPC_Attack_Rate_Base_Range` units, scaled by distance (down to `Attack_Rate` up close), the first half a second to a second after it starts aiming. Each goes from 56 units up towards the player's chest, off by up to half the gun's `SpreadAngle` (uniform over the cone), and hits if it meets the player's box before the world: further off, fewer hit. A hit rolls as a melee blow (the attack value with `Ranged_Combat`, the soak roll) with no defence: no dodging or blocking bullets. While the player's Celerity is 3 or more, and for guns that fire projectiles, the shot flies instead and hits only if the player is still in its way when it arrives ([disciplines.md](disciplines.md#celerity)). Not yet: ammunition and reloading, muzzle flashes, sounds, tracers, the player's knockbacks from shots, NPCs taking cover.

## NPCs throwing

The Chang brothers (`npc_VChangBrosBlade` and `npc_VChangBrosClaw` in `sp_giovanni_5`, `vampire.dll`'s `CNPC_VChangBros`) throw energy balls (code: `game::NpcCombat`; test: `tests/test_melee.cpp`). They fight hand to hand with their items, `item_w_chang_blade` (`anim_prefix` `katana`, `BaseLethality` 16, lethal) and `item_w_chang_claw` (`claw`, 13, aggravated), but their models name the attacks by the brother, `ACT_MELEE_ATTACK_CHANG_BLADE` and `_CHANG_CLAW`, so OpenBL loads those. They fight once the arena's relay, fired as Chang's dialogue ends, turns them on the player (`SetRelationship !player D_HT 6`).

**The throw** (`CNPC_VChangBros::SpawnEnergyBall`, `0x1036dd20`, run by the ranged-attack task): the brother plays `ACT_CHANG_RANGE_ATTACK` (`RangedAttack01`, 45 frames, 1.5 s) where he stands, the charge glowing in his hands (`chang_ball_charge_emitter`, on both hands' attachments; OpenBL on `Bip01 R Hand`). At the sequence's 0.591 (`RunTask`, `0x104ada38`) the ball, an `item_w_chang_energy_ball`, leaves 40 units ahead of his origin, 10 to the left and 50 up, along his facing raised 45° (the ball's `Launch`, `0x103efe40`: his angles with the pitch less 45), at 800 units a second (`0x104ada30`), gravity off, trailing `chang_projectile_emitter`.

**The flight** (the ball's `Think`, `0x103efa30`, every 0.1 s; its `Spawn`, `0x103ef670`, starts the clocks): for its first 0.65 s (`0x104e1600`) it is steered toward its target's origin plus 40 (`0x104e15f4`), 5000 units/s² (`0x104e15ec`) times the time since its last think, then flies straight; its speed is held between the launch's 800 and 1400 (`0x104e15e8`). So it climbs, curls toward the player and comes down fast: too fast to turn onto someone standing in the open, it lands a hundred or two units past them, on the floor or the wall behind.

**The detonation.** Touching anything (its touch and physics collision, `0x103f00c0`) the ball stops, and at its next think detonates (`0x103ef780`): `grenade_frag_emitter`, an orange light (255 180 100) of radius 256 (`0x910`, set at spawn), a screen shake (amplitude 25, frequency 150, a second, within 256 units) and the game rules' `RadiusDamage` with the ball item's `Dmg`, "10 Aggravated Throwing DMG_BLAST", over the same 256 units. It also swaps the nearest of the arena's `changcoffin` reliefs for a damaged model (`relief_damaged*.mdl`). OpenBL: the ball stops a unit short of what it meets and detonates at its next think; the player within 256 units of it, in clear line from it to their centre, takes the item's 10 dice (difficulty 6, no soak roll for aggravated, the player's automatic soak off), marked aggravated by Bloodlines' own damage bits (not `DMG_BURN`: the ball sets no one alight); its `DMG_BLAST` throws the player away from the brother who threw it ([damage.md](damage.md#damage-effects)): 7 points throw a player at 350 units a second. The viewer plays `grenade_frag_emitter` and the shake, and prints the throws and detonations (`combat: Chang charges an energy ball`, `… throws an energy ball`, `combat: an energy ball detonates at …`, `Chang's energy ball catches you: …`).

**When they throw.** In the viewer the brothers throw from the gallery's ledges, as the original's `SCHED_VCHANGBROS_JUMP_TO_LEDGE` has them: a jump up, a second and a half's charge, the throw ([chang_brothers.md](chang_brothers.md), with their teleports, leaps and united attack). Only the blade's brother throws, and only in that schedule: the jump attack, due 16 s after a brother last landed on the gallery. `NpcCombat` alone (its tests) still throws from where the brother stands, a throw falling due 3 to 6 s after the last with the player more than 180 units away, which is OpenBL's. Not yet: RadiusDamage's falloff with distance (Source scales a blast's damage down toward its edge; how Bloodlines scales dice is not read), its damage to others in reach (the other brother, the reliefs), the light, the ball's model (`changball.mdl`) in flight, its sound, the ghost (`item_w_chang_ghost`: "12 Aggravated Throwing DMG_BLAST"), and the pillars Ming Xiao throws (`rules.txt`'s `ThrowAttackTime*`, another class).

## NPC makers

`npc_maker` and `npc_maker_zombie` make NPCs (code: `sim::NpcMaker` in `src/sim/logic.cpp`; test: `tests/test_sim.cpp`, the tutorial's `guard_maker`). A maker carries the NPC's keys (model, `stattemplate`, `additionalequipment`, `player_reaction`, outputs such as `OnDeath`) and its own: `NPCType` (the class made), `NPCTargetname`, `MaxLiveChildren`, `MaxNPCCount`, `SpawnFrequency`, `Flag_StartDisabled`, `Flag_InfChild` and the other `Flag_*`. `Spawn` makes one where the maker stands, facing as it faces, with the maker's keys less its own; enabled (not `Flag_StartDisabled`, or after `Enable`; `Disable`, `Toggle`), it makes one every `SpawnFrequency` seconds. Never more than `MaxLiveChildren` alive at once, nor more than `MaxNPCCount` in all unless `Flag_InfChild`. `OnSpawnNPC` fires for each. The renderer draws NPCs made while the map runs (`CharacterRenderer::add_character`), armed as the map's; the maker itself is not drawn. The tutorial has 13 makers (the blueblood, the bum, the guard, the rats, thugs, the discipline lessons' victims). Not yet: `Flag_Fade` and the other flags, the makers' own outputs beyond `OnSpawnNPC`, saving what they made.

## The player's weapons

The player fights with any melee weapon carried, picked from the melee menu as the original picks them (the user's account of the original): F1 (`slot2`) opens it with the weapon wielded highlighted, the mouse wheel moves the highlight (and does not pick disciplines while the menu is open), the left button wields the highlighted weapon and closes the menu (that click does not attack); F1 again closes it. It offers the fists and each item carried that is a `sim::melee_item` whose attacks the player's body has (by its `anim_prefix` in capitals, or that plural: `ACT_MELEE_ATTACK_BASEBALLBAT`). An attack while sneaking behind someone unaware is a stealth kill instead of a swing ([stealth_kills.md](stealth_kills.md)). The weapon's activation gives the blows' dice and `Attack_Rate`; its wield model (`wieldmodel_m`, `_f`) is bone-merged into the player's hands while it is readied, and holstering (Z) puts it away. The HUD draws the menu as the original does ([UI.md](../UI.md#weapon-menus)). Not yet: armour (F3 picks are only remembered). The viewer's `--give ITEM` puts an item in the player's inventory and `--wheel T,...` turns the wheel down at those times (scripted runs).

## The player's guns

A gun picked from the F2 menu ([UI.md](../UI.md#weapon-menus)) is readied: the camera follows its `ranged` class (first person unless the player chose third), its wield model is in the player's hands, and Z holsters it; wielding a melee weapon from F1 puts it away. The left button fires at most every `Attack_Rate` seconds while its magazine has rounds (each gun's magazine is tracked, given full: the `Magazine` block's `Size`); R reloads it from the rounds carried (`Character::ammo`, by the gun's class). A shot goes from the eyes along the view, off by up to half the gun's `SpreadAngle` (uniform over the cone), and stops at the first brush, prop or NPC it meets; an NPC is hit as NPCs hit the player ([NPCs with guns](#npcs-with-guns)): the attack value (`BaseLethality` + `Ranged_Combat` - `SkillRequirement`) against the soak roll, no defence. It turns on the player, plays a small knockback, and dying falls limp, pushed along the shot. The F2 menu shows the rounds in the magazine and those carried. In first person the gun's `viewmodel` is drawn at the eyes facing the view (`CharacterRenderer::set_view_model`), with the hands bone-merged onto it (`models/hands/<male|female>/<shared|nosferatu>/v_*_hands.mdl`: the Nosferatu's for the Nosferatu); it plays `ACT_VM_DRAW` as readied, `ACT_VM_PRIMARYATTACK` (`ACT_VM_EMPTIED` for the last round), `ACT_VM_DRYFIRE` empty, `ACT_VM_RELOAD`, and between them `ACT_VM_IDLE` (`ACT_VM_IDLE_EMPTY` empty). The original draws view models with their own field of view (`viewmodel_fov` 54, against `default_fov` 75, both horizontal at 4:3); OpenBL draws it in the main view scaled across it by tan(main / 2) / tan(54 / 2), which matches a capture of the original's .38 in the hand to a few pixels. Muzzle flashes come from the models' animation events ([models.md](../formats/models.md#animation)): the view model's in first person, the body's gun's in third, each NPC's gun's. Not yet: the HUD's weapon emblem with its rounds at the bottom left, the view model's bob and sway, sounds, tracers, decals, the crosshair's bloom (`Crosshair*`, which the original's accuracy follows), reloading's time, the third-person body's gun stances.
