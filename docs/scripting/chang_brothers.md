# The Chang brothers

The boss fight of `sp_giovanni_5`: `npc_VChangBrosBlade` (targetname `ChangBrosBlade`) and `npc_VChangBrosClaw` (`Chang`), `vampire.dll`'s `CNPC_VChangBros` on `CNPC_VVampireBoss`. Their hand-to-hand fighting and the energy ball itself are in [melee.md](melee.md#npcs-throwing). This page is their own moves: the teleport, the super jump, the jump to a ledge to throw from, and the united attack.

Read from the DLL: `SelectSchedule` `0x1036b250`, `GatherConditions` `0x1036b590`, the three checks (`0x1036c8d0`, `0x1036cab0`, `0x1036cbd0`), the node choices (`0x1036cce0`, `0x1036cfa0`, `0x1036d100`), `StartTask` `0x1036b750`, `RunTask` `0x1036bfc0`, `GetSector` `0x1036e580`, and the five schedules' texts. Code: `game::ChangBrothers`; tests: `tests/test_chang.cpp`.

**Checked against footage** of the whole fight (`chang_brothers_fight.mp4`), which showed the first reading wrong: it had the blade's brother leaping or teleporting every few seconds, where the original's fights hand to hand for long stretches. Read again, the conditions belong to other schedules than first thought (their registrations, `0x1036a495`-`0x1036a813`): the timed "jump attack" is the leap to a ledge with the energy ball, and the super jump is what a brother does when he has no way to the player. The footage's energy balls 18 s apart (1:03, 1:21) and its long melees by the walls (outside the arena's 370 units, where no jump attack is made) fit the reading below.

## Before the fight

The player comes in by a doorway onto a balcony over the pit. A trigger there starts a shot of the chamber, puts the player on the balcony's mark, and has the claw's brother speak; however the conversation goes, it ends in the fight. When both are dead the quest moves on and the map changes to `sp_giovanni_1`, at the truck. The timeline is in [camera_tracks.md](camera_tracks.md#the-chang-brothers-chamber).

## The arena

The map marks it with hint nodes:

| Entity | Hint type | Count | Use |
|---|---|---|---|
| `info_node_chang_column` | 18001 | 1 | The centre, (-72, 75) |
| `info_node_chang_jumpbase` | 18000 | 2 | Where the brothers stand for the united attack, either side of the centre |
| `info_node_chang_teleport` | 18002 | 43 | Places to teleport and leap to: the floor, the gallery, the ramps |
| `info_node_chang_ledge` | 18003 | 5 | Ledges of the gallery, 255 units up, to throw from |

**Sectors** (`GetSector`), about the centre:

- 1 and 2: the pit, the floor within 370 units. Sector 1 is the floor within 16 units of the centre: the original compares a squared distance with 270 there, unsquared.
- 3: the gallery, 200 units up or more, within 525.
- 4: anywhere else (the corridor the player comes in by).

## Who does what

The blade's brother is brother 0, the claw's brother 1 (their `NPCInit`s). **Only the blade's leaps and teleports of his own accord**, and he sets off the united attack's blast. The claw's fights hand to hand and throws nothing. Both teleport when they cannot reach the player. OpenBL tells them apart by their class too, not by what their weapon's file names: the Unofficial Patch's leaves the claws' `anim_prefix` empty ([melee.md](melee.md#the-second-weapon)).

Each time a schedule of his ends, a brother chooses, in this order (`SelectSchedule`):

1. **The united attack**, if the other lives, 30 s have passed since the last, and either has lost half his health.
2. **The jump attack** (the blade's): a leap to a ledge of the gallery to throw an energy ball from. It is due unless either brother landed on the gallery in the last 16 s, and only with neither he nor the player outside the arena. With no ledge the way to which is clear, he teleports instead, and the attack is due still.
3. **The teleport** (the blade's), if he has lost a tenth of his health since his last, or the player has kept him in front of them, within 150 units on their level and within 70 degrees of their facing, for 21 s with the other brother alive. Left alone he is never faced out of his place: the other brother is asked for first (`0x1036cb34`), and the 7 s the original has for a brother alone are never reached. (OpenBL used them until 2027-01-02.)
4. **The super jump**, for either, when he has no way to the player: one of the two in the pit and the other on the gallery (`IsUnreachable`). A way that is not clear is teleported instead. So a brother comes down from his ledge.

Otherwise he fights hand to hand, by his own choice of the melee's schedules (`SelectScheduleMeleeCombat`, `0x1036d800`; [melee.md](melee.md#with-a-place)): he dodges, attacks when an attack of his fits the distance (the blade's reach from 33 to 233 units, the claw's from 35 to 213: [the attack an NPC makes](melee.md#the-attack-an-npc-makes)), moves about a player in reach he cannot strike yet, teleports when too far to strike with his brother between him and the player, and else runs up (from 100 units or more) or closes in. He does not step back, kick or block, and never gives up his place: with two places in a melee and two brothers, neither ever waits for the other.

**None of these interrupts a schedule.** A blow, a combat move and a run up are schedules, and at each one's end he is asked first, before the melee's own choice (`ChangBrothers::choose`, by `NpcCombat::set_chooser`, as Andrei's beast). So a brother crossing the pit to the player does not break off to leap, and a blow chained on a blow never keeps the united attack waiting.

**The rhythm this makes**, with the player in the open pit: the jump attack is due, but a player within 100 units of him blocks every way to a ledge, so he teleports away; from there a ledge is clear, he leaps up, throws, and the landing starts the 16 s; he comes down by a super jump, closes in and fights for what is left of them; then again. By the walls, the niche and on the ramps (outside the arena) no jump attack is made, and he fights on.

## The teleport

- `ACT_CHANG_TELEPORT_IN` (0.97 s), then he is gone (`chang_teleport_in_emitter` where he stood).
- He goes to the node nearest the player that is at least 100 units from them, one in the player's sector before any other. A node within 100 units of himself, of where he last went, or of the other brother (or where that one is headed) is not taken.
- 1.2 s later he is there (`chang_teleport_out_emitter`), facing the player, and plays `ACT_CHANG_TELEPORT_OUT` (0.5 s).
- An emergency teleport (the fallback when a jump to a ledge fails) has no wind-up and takes 0.2 s.

## The super jump

- When he has no way to the player (the pit against the gallery), to the same kind of node as a teleport.
- The way must be clear: the player and the other brother both more than 100 units from the stretch jumped, and neither end outside the arena. If not, he teleports instead.
- He turns to the node and leaps (`ACT_LEAP_ASCEND_CHANG_BLADE`), rising 150 units on the level, or 50 over the higher end when the ends differ by more than 40; then lands (`ACT_LAND_CHANG_BLADE`, 0.73 s).
- Landing on the gallery starts the 16 s in which no jump attack is made.

## The ledge and the ball

- The blade's alone: the ball is thrown in this schedule and nowhere else (`SpawnEnergyBall` has the one caller, `0x1036c1cb`), so once in 16 s at most.
- The ledge is the farthest from him that a jump can reach. With none, he teleports.
- Up there he charges for 1.5 s (`ACT_CHANG_UNITED_IDLE`, the ball glowing in his hands), then throws (`ACT_CHANG_RANGE_ATTACK`, the ball leaving at its 0.591).
- He comes down by a super jump, the player in the pit being out of his reach; by a teleport if the way is not clear.

## The united attack

1. Each brother teleports to his `jumpbase` node by the column and waits, unseen, until the other is there too.
2. Both appear and play `ACT_CHANG_UNITED_PRE` (1.33 s) facing the centre, `chang_center_emitter` burning over it.
3. They hold `ACT_CHANG_UNITED_IDLE` until 4 s after the later of them began.
4. `ACT_CHANG_UNITED_POST`: `chang_blast_emitter` at the centre. Anywhere within 1000 units of it, that is, anywhere in the arena, the player takes **40 lethal dice of `DMG_BLAST`** (`npctemplate012`'s `SpecialMoveADamage`), soaked as any dice are. No wall shields them: the original traces to them but never reads the trace. They are always knocked back, by the side the blast comes from as they face (`ACT_KNOCKBACK_BIGUPPERCUT`, or its `LEFT` or `RIGHT`). That is the bosses' `CausePlayerAOEDamage` (`0x103c7230`, called at `0x1036bd4f`), which Andrei's charge uses too ([andrei.md](andrei.md#the-charge)). Only outside the arena (sector 4) is safe. Until 2026-12-13 OpenBL dealt 40 points with no knockback.

If the other brother dies while one waits, the one comes back as from a teleport.

## Where OpenBL differs

- **No way to the player** is only the pit against the gallery. The original's route failures (a path task failing) lead to the super jump too, and so does taking cover.
- **The jump's arc** is a plain parabola under 800 units/s²; the original's `TASK_JUMP` was not read.
- **A brother's moves wait for his blow to finish**; the original's schedules are not interrupted either, but its blows are schedules too.
- The emitters play where the brother stands, not on his attachments (`chang_powerup_emitter`, `chang_spine_emitter` on the united attack are left out).

## The reliefs

The ten carved reliefs round the chamber's wall are all named `ChangCoffin01` in the map (`prop_dynamic`, `models/scenery/misc/relief/reliefstatue.mdl`, skins 0 to 4, `solid` 6). "Coffin" is the developers' name for them; there are no coffins as such. An energy ball that touches anything breaks the nearest relief within 80 units, once: it takes one of `relief_damaged.mdl`, `relief_damaged2.mdl` and `relief_damaged3.mdl` at random and no more damage, and stays solid. The details are in [melee.md](melee.md#npcs-throwing); the code is `game::break_relief`. Until 2026-12-15 this page said a broken relief stops being solid: the touch clears its `m_takedamage` (`+0x1fc`), not its solidity.

**The ghost is cut content, and never appears:** breaking a relief spawns nothing. Not to be built. The details are in [CUT_CONTENT.md](../CUT_CONTENT.md#the-chang-brothers-ghost-sp_giovanni_5).

## Not built

- The debug cvars `changbros_force_united_attack`, `_teleport`, `_ledge_attack`.
