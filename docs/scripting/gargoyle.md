# The Gargoyle

The fight in the Chinese theatre (`hw_chinese_1`, `npc_VGargoyle`), as `vampire.dll`'s `CNPC_VGargoyle` has it (`NPC_VGargoyle.cpp`, `0x10377700` to `0x1037a700`; read in the code, not seen running). Code: `openbl/game/gargoyle.hpp` (`game::Gargoyle`), `sim::Npc::Stone`, his part in the melee in `src/game/npc_brawl.cpp`. Tests: `tests/test_gargoyle.cpp`. Not playtested.

He breaks through the skylight, lands and talks. If the talk goes wrong he hates the player, and so he does at any hurt, whatever was said (`OnTakeDamage_Alive`, `0x10378c10`: the player at `D_HT` 10).

<a id="his-fight"></a>
## His fight

His fists (`item_w_gargoyle_fist`) are his template's: the map gives him no weapon, and `Starting_Equipment` (`Gargoyle`, in `items.txt`) holds them alone. *OpenBL's:* its NPCs fight with their `additionalequipment`, so they are put there. Until 2026-12-28 he had none and only stood there.

With them he fights as any NPC does ([melee.md](melee.md#npcs-in-a-melee)): two swings (`gargoyle_rAttack`, `_lAttack`), two charges and two stomps. What is his own:

- **He never gives ground.** He neither dodges, nor guards, nor kicks things at the player. Within 50 units he does not step back or find anyone too close. He asks for no place among those who fight the player, and never makes way for another (`GatherConditions`, `0x10378df0`).
- **He is hard to move.** A blow that would knock him back does so half the time, and a shotgun's never (`0x10378d30`). It is asked once a blow; one he stands neither moves him nor stops his swing.
- **He is slow.** He has one gait, 76 units a second, for walking and running.
- **He walks through things.** What stands in the 24 units before him and is higher than a step breaks if it is a `prop_dynamic`, whatever its health, and is pushed aside if it is a loose prop: five times his speed, and 75 units a second up (`0x10378b80`, `0x10379b40`).
- **His steps shake the ground** (events 2050 and 2051: amplitude 2, frequency 0.2, for 0.2 s, within 1024 units; `stomp_1` to `_4.wav`; code: `sim::play_npc_footstep`). He grunts as he strikes (`exert_heavy_1` to `_3.wav`) and roars as he charges (event 2, `roar2.wav`).

His hull is his own, 30 × 30 × 100 (hull 14, `GARGOYLE_HULL`), and he finds his ways by it.

*OpenBL's:* the original's step nearer (`ACT_COMBATMOVE`) is not in his model, so its schedule would fail; he walks up instead.

## He brings the balcony down

An enemy he has no way to is not safe (`SelectSchedule`, `0x103788d0`). He looks for the thing named `pillar` nearest **the enemy**, not him (`FindPillar`, `0x10378ec0`), walks to within 40 units of it, turns to it and smashes it (`ACT_SPECIAL_ATTACK1`, `gargoyle_pillarCrush`; `SCHED_VGARGOYLE_FIND_PILLAR`). Then he looks again. With no way to the pillar he stands and starts over (`_REPEAT_FIND_PILLAR`); with none left he fights as before.

*OpenBL's:* the smash breaks what it reaches. By the original's numbers it is 1 point of the section's 100 ([physics.md](physics.md#damage)), and what brings the section down there is his standing within 24 units of it as he faces it (above); he stops within 40 units of its middle, which leaves him now and then a few units too far off to.

In the theatre the eight things named `pillar` are the balcony itself, one section each, along both sides. Each has 100 health, and breaking it takes its floor from under whoever stands there, with creaks, dust and beams of its own. The six columns in the middle are `central_pillar`: he never goes for them. Either kind takes a club's 10 points whenever he walks against it (`Touch`, `0x1037a270`), and breaks if he walks through it.

*OpenBL's:* the enemy counts as out of reach after two looks a second apart, so a jump does not send him to the balcony.

<a id="his-death"></a>
## His death

The blow that would kill him does not. It begins his death (`Event_Killed`, `0x10378da0`, only sets `SCHED_VGARGOYLE_DEATH`): he staggers about for five and a half seconds (`gargoyle_death`), and nothing cuts it short. At its end (`TASK_DIE_GIB`, `0x103790d0`) `OnGibDeath` fires, he is killed, himself the killer, and bursts into pieces of stone (`garg_gibbs.mdl`, his template's `DeathGib`). So his `OnDeath`, which quiets the combat music and has the script set the quest (`SetGargoyleQuestState`), comes only then.

His body is hidden as he bursts, as any body blown apart is ([andrei_blood.md](andrei_blood.md#its-death)); his pieces come without the burst of blood. The killer being himself, the kill is not counted as the player's.

*OpenBL's:*
- Nothing more counts against him while he dies, and that is kept in saves.
- No man's skull flies out of the stone. The original throws one from everybody blown apart, the Gargoyle too ([ORIGINAL_ISSUES.md](../ORIGINAL_ISSUES.md)).

<a id="what-does-not-touch-him"></a>
## What does not touch him

- **Fire:** he never burns (`CanBeSetOnFire` says no).
- **Things thrown or falling:** no impact hurts him.
- **Teeth and stealth kills:** nobody can take hold of him.
- **Presence:** its marks are only cleared from him.
- **What hurts him** is his template's (`npctemplate012.txt`): of bashing damage he takes half as much again (`DamageFilterBashing` 1.5), of aggravated a quarter (0.25) and of lethal a twentieth (0.05). Clubs and bare fists are for him; blades and claws are not.
- **Bullets** stay lethal, where other supernatural creatures take them as bashing (`Disallow_FirearmsToBashing`, [melee.md](melee.md#a-shots-damage)), so they do next to nothing: a .38 in the leg took none of his 800 points in a run. He does not jerk under them either, as he does under a blow (`DamageFlinch`, `0x10378cb0`).

Strauss's talisman halves what he does ([damage.md](damage.md#carried-against-a-foe)).
