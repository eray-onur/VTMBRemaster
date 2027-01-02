# Alternative damage and scaling

OpenBL's proposals for rules that make the player's attributes, abilities and disciplines count where the original's rules ignore them. Each section first states what the original does, as read in `vampire.dll`, `client.dll` and the data. Then it gives the alternative and the numbers behind it.

**Everything proposed on this page is OpenBL's, not the original's.** The original stays the default. An alternative is built as an option a player turns on, never as a silent change.

**The option.** Since 2026-12-31 there is one for all of them, *Alternative Balancing* on the Gameplay page ([UI.md](UI.md#alternative-balancing)), by the owner's wish: what changes how the game plays from then on hangs on it. It is on by default, as the owner chose; off, such rules are the original's. Its first is not from this page: [enemy vampires use their disciplines](scripting/enemy_powers.md). None of the proposals below is built under it yet.

**Status of each alternative:**
- **Proposed:** worked out here, not built.
- **Built (opt-in):** in OpenBL behind an option; the original's rule is still the default.
- **Rejected:** kept for the record, with the reason.

## Ground rules

- **The default matches the original first.** Before an alternative is built, OpenBL's default path must do what the original does, as described in that section.
- **Reuse the original's systems.** Alternatives go through the original's own machinery: its dice damage (`CVDmg_t`), soak feats, defence rolls and trait effects ([damage.md](scripting/damage.md#dice-damage)). Armour, Fortitude, clan bonuses and items then keep working as they do.
- **Calibrate against the game's own numbers.** That means mostly what the guns deal at a similar investment of points ([melee.md](scripting/melee.md#a-shots-damage)), and the health of the enemies met at that stage (`npctemplate*.txt`).

## Checking the numbers

`tools/balance/boltsim.py VDATA_SYSTEM_DIR BASE MULT [THAUM_WEIGHT]` runs the comparisons below on the real NPC templates. Get the data with `openbl-cli fs extract OUT vdata`. It rolls dice as the original does: d10, successes at or over the difficulty less ones, never below 0. Means are over 4,000 rolls, and kills over 600 fights. It assumes NPCs' Fortitude is not active (no automatic soak) and their `Soak_Pool` is 0 (the stat's default).

## Blood Strike and Blood Salvo

Thaumaturgy's level 1 and level 4 powers (`Thaumaturgy_BloodShot` and `Thaumaturgy_Blood_Salvo` in `disciplinetgt_004.txt`). Both fire blood bolts, and both use the same damage code. Blood Strike costs 1 blood, reaches 700 units and recovers in 0.2 s. Blood Salvo costs 3 and hits everyone in a cone (below). Status: **Proposed.**

### The original's calculation

Read in `vampire.dll` on 2026-12-15:

1. **The hit table.** The first `Affects_Table` whose filters the target meets decides (`0x101daad0`). A filter's `DisciplineStrata` must equal the template's exactly; an unset one in either is −1 (filter: `0x101daaf3`; template constructor: `0x101d3850`). So an NPC whose template sets no stratum passes the stratum tables by and reaches the Human, Supernatural or Boss table. All 14 boss templates set a stratum, so the Boss tables are never reached in vanilla. The player's tables (`Hit_Player_Human`, `_Supernatural`) are empty.
2. **The percent.** `Dmg_Health` is read as two integers, `atoi` of the text and of what follows a `-` (`0x101dda70`); the `%` is ignored. The hit rolls `RandomInt(min, max)`, both ends included. That roll is scaled by the caster's discipline "Damage" modifier as `pct × mod / 100`, truncated (`0x101ddaf0`).
   - `mod` starts at 100. The caster's trait effects of type 9 ("Damage") for Thaumaturgy can set it (`Effect_ModInfo(9, 2, …)`, `0x101de862`).
   - Two effects do that: the Tremere history *Eldritch Prodigy* (140) and the *Daimonori* pendant (`item_p_occult_thaum_damage`, equip effect `Item (Occult Thaumaturgy)`, 138).
   - A matching effect **replaces** the value (`0x101f6e70`), so the two don't stack: the later in the character's list wins. That order was not traced.
   - Histories are cut in vanilla ([characters.md](scripting/characters.md#experience)), so in practice only the pendant applies.
3. **The hits.** `floor(victim's Max_Health × pct / 100)` (`0x101de2f0`; `Max_Health` is stat `0x11` of the victim's sheet). Nothing happens at 0.
4. **The damage object.** It is a `CVDmg_t`:
   - lethal, with bits `0x80` (club);
   - its dice and its hits are both those points;
   - flag 8 marks it rolled ahead, so there is no attack roll and no `Automatic_Str_Successes`;
   - the caster is its source and attacker.
5. **The soak** (the dice damage callback, `0x1022f640`) is the victim's `Automatic_Soak_Successes` (Fortitude) plus a roll of `Soak_vs_Lethal`. That feat is `Armor_Rating + Soak_Pool`, and the Kindred version is the same. It is rolled at `Soak_Difficulty_NPC` 7, or `_PC` 3 for the player, counting successes less ones and never below 0 (`0x1022f4f0`). The soak is capped at the hits, and **damage = hits − soak**. There is no defence roll; Kindred dodge only guns ([melee.md](scripting/melee.md#a-shots-damage)).
6. **What is not applied:**
   - The template's `DamageFilterLethal`. The callback multiplies it into the damage object's multiplier (`+0x3c`), which only the gun code (`0x1026868e`) and the melee code (`0x10257e37`) read (through `0x101c2a70`).
   - `ReceivesExtraClubDmg` (template `+0xa9`), a ×4 for club damage that no shipped template sets.
   - *Not checked:* a lethal hit becomes bashing when the attacker's active weapon is a firearm and the victim is Kindred or supernatural (`0x1022f7a5`). Whether the player can hold a gun as the bolt lands was not looked at.
7. **Then it is ordinary damage.** A Blood Shield takes its share, the unkillable cap applies, and the rest goes onto Health ([damage.md](scripting/damage.md#taking-damage)).

Each target of a Salvo has its own hit and its own roll. The Salvo reaches every character within `MaxRadius` 500 of the caster that passes the caster's view cone test (`CBaseCombatCharacter::FInViewCone` with −0.7, from `0x101e2b80`). That lets through everybody in front of the caster's eyes and nobody behind ([disciplines.md](scripting/disciplines.md#a-cones-reach)).

| Target | Blood Strike | Blood Salvo |
|---|---|---|
| Stratum 0, and any NPC with no stratum (human or supernatural) | 35% | 35% |
| Stratum 1 and 3 | 25–39% | 25–39% |
| Stratum 2 and 4 | 19–35% | 19–35% |
| Stratum 5 | 4% | 6–8% |
| Stratum 6 | 2% | 4% |
| Stratum 7 | nothing | nothing |
| Gargoyle | 4% | 2–7% |
| Boss table (never reached) | 2–3% | 6–8% |

**Who is in which stratum** (templates resolved through `ParentTemplateName`):

| Stratum | Templates |
|---|---|
| none (85) | humans: thugs, cops, SWAT, hunters, guards; also the Sabbat ghouls and the Cabbie |
| 0 | generic vampires (22 HP), shovelheads, zombies, Tutorial Jack |
| 1 | most Sabbat and Blood Hunt vampires (128–148 HP), Tzimisce creation 3, the Manbat's minions |
| 2 | the Fortitude and Potence Sabbat and Blood Hunters, Tzimisce creation 2 |
| 3 | Chastity, Julius, the Bomberman, the warehouse's clawed Sabbat |
| 4 | the Lasombra, Tzimisce creation 1, Ming Xiao's proxy, the Ventrue ghouls |
| 5 | the Sheriff, Nagaraja, the Chang brothers, the Gargoyle, the Hengeyokai, Bishop Vick, the Fire Mage, Andrei, Bruno, Yukie, the Killer… |
| 6 | Bach, the Manbat, Ming Xiao |
| 7 (immune) | the Werewolf, `VampireCritical`, `Nos_Attacked` |

### Where OpenBL differs today

`src/sim/discipline_targets.cpp` (`roll_range` and the hit's damage in `DisciplineHits`) does not yet do the above:
- **The roll:** it rolls the percent as a float over the range rather than a whole number, and it rounds rather than truncating.
- **The damage:** it deals plain damage, so armour and Fortitude soak nothing.
- **The modifier:** it ignores the Thaumaturgy "Damage" modifier.
- **The stratum default:** `target_kind` takes a missing stratum as 0 rather than −1. For these two powers that changes nothing in vanilla: Human and Supernatural both give 35%, and every boss has a stratum. Other powers do differ: OpenBL sends an unstratified supernatural NPC to `Hit_Human` instead of `Hit_Supernatural`.

The soak (armour and Fortitude) is the original's since 2027-01-02 ([disciplines.md](scripting/disciplines.md#a-powers-damage)), and the caster's "Damage" modifier counts. As in the original, the [damage filter](scripting/damage.md#the-damage-filter) does not.

### The problem

- **The caster does not count.** Thaumaturgy 1 and 5, Intelligence 1 and 5, all hit the same. The only caster-side factor is the pendant.
- **The target's health sets the damage.** A new Tremere kills a SWAT officer (144 HP, armour 4) in 3 bolts, the same as a 64 HP thug, and much sooner than any early gun: a .38 at Ranged 2 needs 20 shots.
- **Damage falls off a cliff at stratum 5.** Tzimisce creation 1 (stratum 4, 270 HP) dies in 4 bolts; the Fire Mage (stratum 5, 256 HP) takes 26.

### The alternative: a bolt that scales with the caster

The bolt becomes a weapon whose skill is Intelligence + Thaumaturgy, as a gun's is Perception + Firearms:

```
hits   = 3 + Intelligence + Thaumaturgy
soak   = the original's lethal soak (Armor_Rating + Soak_Pool dice at 7, plus Automatic_Soak_Successes)
         + floor(stratum / 2)
damage = max(hits − soak, 0) × 4 × Damage modifier / 100
```

- **Each point counts.** Every point of Intelligence or Thaumaturgy adds 4 damage, from 24 a bolt at Intelligence 2 and Thaumaturgy 1 to 52 at 5 and 5. Thaumaturgy now matters for its first power after the next ones are bought.
- **Strata resist, gradually.** Every two strata add a point of resistance, so bosses at stratum 5 or 6 take about 8 to 12 less a bolt instead of 90% less. Stratum 7 stays immune.
- **Armour and Fortitude soak it,** through the original's own soak.
- **No defence roll, as in the original.** That stays the bolt's edge over guns, which Kindred dodge.
- **The Damage modifier multiplies the result,** so the pendant (138%) and Eldritch Prodigy (140%) stay worth having.

The point of the scale: the first bolt is stronger than the early guns but weaker than the original's 35%. At full investment it about matches the best pistols, while costing blood rather than ammunition.

**Knobs:** the base (3), the multiplier (4), the resistance per stratum (one per two), and the stats' weights. A variant that counts Thaumaturgy twice (base 2) reaches 68 a bolt at 5 and 5 (a thug in 1, the Sheriff in 10, Ming Xiao in 25). That is above any gun, so it is only right if Thaumaturgy is meant to be the late game's damage dealer.

### Numbers

Each cell is mean damage per bolt (or shot) / mean bolts (or shots) to kill; Int is Intelligence, Thaum is Thaumaturgy. `boltsim.py DIR 3 4`:

| Enemy (stratum, HP, armour) | Original, any caster | Int 2 Thaum 1 | Int 3 Thaum 3 | Int 5 Thaum 5 | .38 at Ranged 2 | Anaconda at Ranged 10 |
|---|---|---|---|---|---|---|
| Thug (none, 64, 0) | 22 / 3 | 24 / 3 | 36 / 2 | 52 / 2 | 10 / 7 | 57 / 2 |
| Cop (none, 100, 2) | 34 / 3 | 21 / 5 | 33 / 3.4 | 49 / 2.5 | 9 / 12 | 55 / 2 |
| SWAT (none, 144, 4) | 49 / 3 | 19 / 8 | 31 / 5 | 47 / 3.6 | 7 / 20 | 53 / 3 |
| Sabbat (1, 128, 0) | 40 / 3.7 | 24 / 6 | 36 / 4 | 52 / 3 | 6 / 22 | 51 / 3 |
| Lasombra (4, 136, 0) | 36 / 4.3 | 16 / 9 | 28 / 5 | 44 / 4 | 7 / 21 | 52 / 3 |
| Tzimisce creation 1 (4, 270, 0) | 73 / 4.2 | 16 / 17 | 28 / 10 | 44 / 7 | 8 / 34 | 54 / 5.4 |
| Fire Mage (5, 256, 0) | 10 / 26 | 16 / 16 | 28 / 10 | 44 / 6 | 7 / 39 | 52 / 5.3 |
| Sheriff (5, 570, 0) | 22 / 26 | 16 / 36 | 28 / 21 | 44 / 13 | 2 / 262 | 43 / 14 |
| Ming Xiao (6, 1400, 0) | 28 / 50 | 12 / 117 | 24 / 59 | 40 / 35 | 7 / 190 | 53 / 27 |

The guns are worked out as [melee.md](scripting/melee.md#a-shots-damage) gives them:
- lethality = `BaseLethality` + Ranged − `SkillRequirement`;
- a lethal hit on Kindred or the supernatural becomes bashing, so Stamina joins the soak;
- Kindred then roll Dodge + Wits at 7 against it;
- the result is multiplied by the `Dmg` number.

The .38 is 7, 4, ×2; the Anaconda 14, 5, ×3.

### Blood economy (open)

The damage is only half the balance:
- **The returning blood refunds more than a bolt costs.** Every hit table that casts `Thaumaturgy_BloodShot_Return` gives 2 blood back two seconds later, for a bolt that cost 1. That happens against strata 0, 1, 3, 5 and 6 and unstratified NPCs; strata 2 and 4 and the Gargoyle have no return. So against most targets the bolt is free at any damage, and a Salvo's 3 blood comes back from two targets. A scaled bolt that is also free is too strong. **Suggested:** the return gives 1, and none from stratum 5 up.
- **The fire rate is unchecked.** `RecoveryTime` 0.2 s allows five bolts a second, unless the cast's animation holds the player longer. What limits the rate in the original has not been checked, and it should be before tuning.

### Blood Salvo

The same rule for each target in the cone. Its base is to be set once Blood Strike's is settled. Salvo costs three bolts' blood and needs Thaumaturgy 4, so each target should take at least what a Strike would do there: a base of 3 or more.

## Other features

A survey made on 2026-12-15 of what each of the player's stats does in the original. Its sources are the data (`stats.txt`, `feats.txt`, `traiteffects000.txt`, `disciplinetgt_*.txt`, `rules.txt`, the items), the pages under [scripting/](scripting/), the 138 vanilla `.dlg` files and the vanilla Python. Dialogue counts are reply conditions that test the stat, directly or through a feat it feeds, and are approximate.

A feat is the sum of its stats (`feats.txt`):
- **Combat:** `Close_Combat_Brawl` is Brawl + Strength, `_Melee` Melee + Strength, `Ranged_Combat` Firearms + Perception, `Defensive_Maneuvers` Dodge + Wits.
- **Infiltration:** `Intrusion` (lockpicking) is Dexterity + Security, `Sneaking` Dexterity + Stealth, `Hacking` Wits + Computer, `Inspection` Perception + Investigation.
- **Social and knowledge:** `Persuasion` is Charisma + Academics, `Seduction` Appearance + Subterfuge, `Intimidate` Intelligence + Intimidation, `Haggle` Finance + Manipulation, `Research` Academics + Intelligence.

`stats.txt` marks Charisma, Manipulation, Appearance, Intelligence, Intimidation, Subterfuge, Finance and Academics `"Disabled" "1"`. `feats.txt` marks Persuasion, Seduction, Intimidate, Haggle and Research the same way. Those are exactly the stats and feats no engine rule reads (*inferred:* that is what the flag means).

### What each stat does in the original

**Scales** means each point changes an outcome. **Gate** means it only opens or closes options. **Weak** means it is read but rarely matters, and **None** that no effect was found.

| Stat | What it does | Verdict |
|---|---|---|
| Strength | +1 attack value a point on every blow, so a hit more, worth the weapon's number in damage ([melee.md](scripting/melee.md#resolution)); knockback speed; what can be carried and how fast ([physics.md](scripting/physics.md)); feeding in a fight ([feeding.md](scripting/feeding.md)) | Scales |
| Dexterity | Lockpicking and Sneaking (below); armour lowers it. Nothing in combat. `rules.txt`'s Jumping tables (`Vertical` and the like) are keyed by a "Jumping Feat" that `feats.txt` no longer has: Athletics, whose help text says it improves jumping, is commented out of `stats.txt`, with Animal Ken and Occult. The survey reads the tables as zeroed at `SetupMove` (`0x1018660e`); *not verified* | Scales (stealth only) |
| Stamina | Bashing soak, which also covers bullets because a gunshot on a Kindred becomes bashing ([melee.md](scripting/melee.md#a-shots-damage)). Not in the Kindred lethal soak (commented out in `feats.txt`), nor aggravated. Health is a flat 100 that cannot be bought (`Max_Health` raise cost 10000) | Scales (blunt, bullets) / None (blades, fire, health) |
| Perception | Gun lethality +1 a point, times the gun's `Dmg`; spread. Inspection (below) | Scales (guns) |
| Wits | Defence against every blow and, as a Kindred, every bullet; Hacking | Scales |
| Charisma | Persuasion in dialogue (about 250 checks) | Gate |
| Manipulation | Haggle in dialogue (about 40 checks, 11 conversations); shop prices are fixed | Gate (rare) |
| Appearance | Seduction in dialogue (about 250 checks); seductive feeding. `stats.txt`'s `Appearance_Reaction` table (−25 to +25) goes into an NPC's reaction to the player (`0x10227da0`: 50, the table, what the NPC's clan thinks of the player's by `clandoc000.txt`'s `Reactions`, and the traits' effects), which only a debug text that nothing calls asks for ([characters.md](scripting/characters.md)) | Gate |
| Intelligence | Intimidate and Research in dialogue (about 125 checks); nothing else, Thaumaturgy included | Gate |
| Brawl, Melee | Attack value of fists and claws, and of melee weapons | Scales |
| Firearms | As Perception | Scales |
| Dodge | As Wits | Scales |
| Security | Lockpicking: **at least the lock's difficulty opens it, no dice** ([locks.md](scripting/locks.md)). The bar's time is (5 − feat/4) s. Locked knobs are mostly difficulty 5, 8, 9 and 10, and one is 11, which no one can pick | Gate |
| Computer | Hacking: the same gate against 53 computers and 16 keypads ([computers.md](scripting/computers.md)) | Gate |
| Stealth | Sneaking, while crouched: how far NPCs see and hear the player ([perception.md](scripting/perception.md#stealth)), and the arc behind them for a stealth kill ([stealth_kills.md](scripting/stealth_kills.md)) | Scales (crouched) |
| Intimidation, Subterfuge, Academics, Finance | Their feats, in dialogue only | Gate |
| Investigation | Inspection: 3 dialogue checks. The Malkavian's +2 clan bonus goes into it | Weak |

**The disciplines.** The powers aimed at others, the five in `disciplinetgt_*.txt` (Animalism, Dementation, Dominate, Presence, Thaumaturgy), take their chance, duration and damage from the target's hit table alone ([disciplines.md](scripting/disciplines.md#powers-aimed-at-others)). The rating only unlocks the next power.
- **The only caster-side hook** is the trait effects' Damage and Duration percents (types 9 and 10, as for Blood Strike above). In vanilla only the Daimonori pendant uses them; the histories that would are cut.
- **Fixed per power:** blood cost and recovery time.
- **Example:** Trance holds a human 10–14 s at Dominate 1 and at Dominate 5 alike.

The self disciplines scale only by level: Auspex, Celerity, Fortitude, Obfuscate, Potence and Protean ([disciplines.md](scripting/disciplines.md)).
- **No attribute or ability changes any of them.**
- **Several durations are flat at every level:** Celerity 14 s, Fortitude, Potence and Protean 25 s, and Presence's aura 16 s. Only items stretch them (the amber ×1.25, the Obfuscate ring ×1.4, the Blood Buff ×2).
- **The Blood Buff works against investment.** It raises Strength, Dexterity and Stamina to at least 5, so it helps most the character who put fewest points there.
- **Potence is Strength, and a floor under the soak** in the original: one hit more a level, and at least its level past any soak, either times the weapon's number (in OpenBL a block cannot take that floor away either, since 2026-12-29) ([disciplines.md](scripting/disciplines.md#potence)).

### Candidates

Features where a stat should count but does not, or counts only as pass or fail. Each has its evidence and a direction, not yet a rule. Status of all: **Candidate**.

1. **Powers aimed at others ignore the caster.**
   - *Problem:* experience spent past the unlock buys nothing, and a clan's disciplines feel the same at rating 1 and 5.
   - *Direction:*
     - The rating above the power's level, plus an attribute and ability, lowers the target's stratum for the table lookup or raises the Damage and Duration percents the code already applies.
     - Pairs: Dominate from Manipulation + Intimidation, Dementation from Manipulation + Subterfuge, Animalism from Charisma (Animal Ken is cut from the sheet), Thaumaturgy from Intelligence + Academics.
     - Blood Strike above is the first instance.
2. **Four attributes and five abilities work only in dialogue:** Charisma, Manipulation, Appearance, Intelligence; Intimidation, Subterfuge, Finance, Academics, Investigation.
   - *Problem:* most of the sheet is pass or fail, at the same experience cost as Strength.
   - *Direction:* make them what drives candidates 1, 3, 5 and 6.
3. **Presence's aura is set by its level alone:** its reach (150–700), the humans' penalties, mesmerize 10–25%.
   - *Direction:* Charisma for the reach and the mesmerize chance; Appearance through the unused `Appearance_Reaction` table, which was meant for an NPC's reaction to the player (above).
4. **Lockpicking and hacking are bare gates.**
   - *Problem:* above the difficulty, points only shorten a 2.5–4.75 s bar; below it, the lock never opens.
   - *Direction:* a dice chance near the difficulty (Dexterity or Wits + the skill), so a point short can still succeed sometimes and points over it buy speed and safety.
5. **Inspection does almost nothing:** 3 dialogue checks, yet the Malkavian's clan bonus goes there.
   - *Direction:* noticing hidden NPCs and noises (the sneak HUD's reach), seeing through Obfuscate, highlighting useful items (`client.dll` has a `highlights/insight` path).
6. **Haggle never touches money in shops.**
   - *Direction:* Haggle sets buy and sell prices.
7. **Stamina does not touch health.** Health is a flat 100; blade and aggravated soak and the heal rate ignore Stamina.
   - *Direction:* Stamina raises `Max_Health`, or speeds healing (aggravated healing above all).
8. **Potence's damage that cannot be defended against is missing.** Its help text promises it; the original's code for it has no effect (above).
   - *Built* on 2026-12-29: at least its level's points come through a soak or a block ([disciplines.md](scripting/disciplines.md#potence)).
9. **Dexterity has no part in a fight, and the Jumping tables have no feat to read.** They were made for a Jumping feat built on the cut Athletics.
   - *Direction:* Dexterity (in Athletics' place) drives jump height and length through those tables (check the survey's reading of `SetupMove` first); also recoil and spread recovery, or attack rate.
10. **Obfuscate's cover is all or nothing, and stealth kills always succeed.** The first melee blow out of the cover does 150, 200 or 300% at levels 3 to 5 (`Obf_StealthAtk_Bonus_Percent`, [perception.md](scripting/perception.md#obfuscate)); a shot gains nothing.
    - *Direction:* let Sneaking count in that bonus too; let Sneaking widen what the cover tolerates.
11. **Flat discipline durations** (Celerity, Fortitude, Potence, Protean, Presence).
    - *Direction:* the duration grows with the rating, or with a matching attribute (Stamina for Fortitude and Protean, Dexterity for Celerity, Charisma for Presence).

**A content bug found on the way (not a scaling question):** `python/temple/temple.py` wakes the temple's sleeping guards when `pc.stealth < 8` (east) and `< 7` (west). `pc.stealth` is the Stealth ability, whose maximum is 5, so the guards always wake. The test was presumably meant for the Sneaking feat (Dexterity + Stealth, up to 10). It belongs in [CONTENT_ISSUES.md](CONTENT_ISSUES.md) and is to be fixed in content, not in the engine.
