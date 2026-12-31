# Enemies that use their disciplines

*OpenBL's* (agreed with the project's owner on 2026-12-31), part of the [Alternative Balancing](../UI.md#alternative-balancing) option. With it off, nothing on this page happens. The vampires come first; [the hunters](#hunters) have rules of their own at the end.

In the original a discipline of an NPC's starts only where a map's script switches it on, and then has no end ([disciplines.md](disciplines.md#scripted-disciplines)). The ratings in the templates are read by nothing that would use them. So Bishop Vick has Celerity 3 and Thaumaturgy 3 and never uses either, nor do the Hallowbrook's twelve Celerity gunmen, nor anybody Protean: the maps do ask `protean 3` for seven of them, but `SetScriptedDiscipline` does not know the name and refuses it. Here they use them.

## Who

An NPC that hates the player and fights them, whose template makes it a vampire (`Kindred`) and gives it a rating in **Celerity, Potence, Fortitude, Presence or Protean**, at that level. In vanilla: the Hallowbrook's Sabbat, the Santa Monica blood hunt, Bishop Vick, Jezebel Locke, the Killer in the junkyard. Mods' templates count the same.

Not:
- humans and ghouls, whatever they are rated in these (the hunters' holy powers are [others](#hunters));
- the bosses whose fights have an order of their own: Bach, Andrei (both), the Sheriff, the Chang brothers, the Gargoyle, Zygaena;
- a power a script has given: it stays as the script set it, at its level and without an end, and is not used on top.

Protean goes to level 4 at most (no war form), and level 1, which only sharpens the senses, is not used.

## When

Every half second one that sees the player, and has for a second, weighs its powers (`game::power_urgency`). Each is of no use now, **useful**, or **needed**; it calls on the most urgent.

| Power | Useful | Needed |
|---|---|---|
| Fortitude | it lost a tenth of its health in the last 4 s | it lost a fifth in 4 s, or anything while under half |
| Presence, with the player inside its radius (512 units at level 1, 128 more a level) and nobody near it having one on | two others fight beside it; or the player is within 350 units and someone is with it, or the fight has lasted 8 s | the player is within 350 units and it is under half its health |
| Celerity, hand to hand | the player holds a gun 300 to 1,200 units off; or is close and nearly finished (under 30%), or the fight has lasted 10 s | it is being hurt from that far; or lost 15% in 4 s close by |
| Celerity, with a gun | the player is within 250 units | and hurts it; or it lost 15% in 4 s |
| Potence, hand to hand, within 200 units | the fight has lasted 5 s, or it lost a tenth in 4 s | the player's guard is up ([Potence comes through one](disciplines.md#potence)), or they are under 35% |
| Protean, hand to hand, within 200 units | as Potence | it is under half its health |

Two as urgent: the one first in the table. None is begun in the middle of an attack or a reaction, behind cover, in a scene, held by a power or fed on. Of a group within 1,024 units only one begins at a time, 3 s apart.

## What it costs

- **A point of blood** for each use, of the 10 most have.
- It lasts as long as the player's (`stats.txt`'s `Initial_N`: Potence, Fortitude and Protean 25 s, Presence 16, Celerity 14).
- One at a time, and 10 s after its end before the next.
- With 5 points or less it uses only what it needs, with 2 or less nothing. Feeding on it takes the same blood.

## The warning

It stops for 0.6 s, facing the player, with the power's sound, its particles and a flash of light in its colour: dark red for Blood Shield, cyan for Fortitude, gold for Presence, white for Celerity, blue for Potence, red for Protean. Then the power is on. **Only [a stake](melee.md#staking) stops it**; the blood is gone all the same. Blows do not, and neither does a headshot. As it runs out the power's own end sound plays.

## What they do

As the player's, at the same level: [Potence](disciplines.md#potence) adds its level to the Strength, Fortitude to the soak, [Presence](disciplines.md#presence) weighs on the player and helps the group, and:

- **Celerity** quickens its melee attacks, as a script's does, and, unlike a script's, its running and its shots too: 1.19 to 2.5 times by level. A [Sabbat gunman](disciplines.md#the-sabbat-gunmens) already moves three times as fast and moves no faster.
- **Protean** gives one that fights with something else its claws (`item_w_claws`; at level 4 `item_w_claws_protean4`) if its model can use them, and what it held back afterwards.

## Bishop Vick's Blood Shield

Once in the fight, at half his health, whatever else he has on: Thaumaturgy's [Blood Shield](disciplines.md#blood-shield), which takes half of each blow until it has taken 80. A point of blood and the same warning. Only his template (`BishopVick`) has it.

## Hunters

Mortals who hate the player use the holy powers they are rated in: **Shield of Faith**, **Divine Vision** and **Holy Light**. The ratings are in the template's `Numina` block or, as the street hunters', in `Disciplines`; the original reads `Numina` only for a template with no `Disciplines` block (`0x101d4671` to `0x101d469f`), and so does OpenBL (until 2026-12-31 it read none). Rated in vanilla:

| Who | Ratings |
|---|---|
| The eight elite Leopold hunters (`SOC_elite`: three in `sp_soc_2`, five in `sp_soc_3`) | Shield of Faith 5, Divine Vision 5 |
| The three street hunters after Masquerade violations (`HunterSafeArea`, `2`, `3`) | Shield of Faith 3; the third has it from the map's script already, without an end |
| Those hunting Ash (`HunterHuntingAsh38`, `Elite`, from `HunterHuntingAshCrossbows`) | Shield of Faith 3; some get Divine Vision 1 from the map's scripts |

In the original none of these ratings is used. Bach is left out: [his fight](bach.md) has its own shield and holy light. More hunters have more of them with the mod [Hunters of Faith](../MODS.md#hunters-of-faith).

`Mind_Shield` is not used: the tables name it, with an empty help text, but nothing was found that it does.

| Power | Useful | Needed | What it does |
|---|---|---|---|
| Holy Light, seeing a player who is a vampire, within 768 units | the player is within 250 units, or the fight has lasted 8 s | it is being hurt, and the player is that near or it is under half its health | blinds the player as [Bach's](bach.md#on-the-players-screen) does, for level<sup>1.43</sup> s: 1, 2.7, 4.8 (level 3 at most) |
| Divine Vision | – | it lost sight of the player 2 s ago, in a fight | sees through [Obfuscate](perception.md#obfuscate). It cannot know whether a wall or the blood hides them, so it is often called on for nothing |
| Shield of Faith | as Fortitude | as Fortitude | its level added to the soak |

They think as the vampires do, with the same pace, the same one of a group at a time and the same 0.6 s of warning (gold, green and pale green light). What differs:

- **No cost.** Most hunters have no faith points in their templates. Instead the shield and the sight last 20 s (the tables' 40 are the player's), and 20 s pass after any of the three before the next.
- **The holy light can be escaped.** The hunter holds up the cross for the warning, and only then it flashes: whoever is behind something by then is not blinded. (Bach's asks only whether he could be seen from there at all.) No two are begun within 15 s, whoever casts them. Mortal player characters, as the Preludes' hunters, are not blinded.
- **What stops the warning** is whatever takes hold of the hunter: a discipline that holds them, or being fed on. They cannot be staked.
- An Obfuscated player that no one fights is not looked for: Divine Vision is for a fight under way.

## Code

`game::NpcPowers`, `power_urgency` (`src/game/npc_powers.cpp`), `sim::begin_discipline`, `own_celerity`, `sim::Npc::quickness`, `NpcCombat::hold_weapon`; the program's `update_npc_powers`. A power that is on, the weapon put away and Vick's used shield are kept in a save; the 10 s wait and a warning under way are not. The log says `combat: … calls on Potence 3`. Test: `tests/test_npc_powers.cpp`. The cross in a hunter's hand is only drawn (`crosses_`); what they fight with stays their own.
