# The Chang brothers

The boss fight of `sp_giovanni_5`: `npc_VChangBrosBlade` (targetname `ChangBrosBlade`) and `npc_VChangBrosClaw` (`Chang`), `vampire.dll`'s `CNPC_VChangBros` on `CNPC_VVampireBoss`. Their hand-to-hand fighting and the energy ball itself are in [melee.md](melee.md#npcs-throwing). This page is their own moves: the teleport, the super jump, the jump to a ledge to throw from, and the united attack.

Read from the DLL: `SelectSchedule` `0x1036b250`, `GatherConditions` `0x1036b590`, the three checks (`0x1036c8d0`, `0x1036cab0`, `0x1036cbd0`), the node choices (`0x1036cce0`, `0x1036cfa0`, `0x1036d100`), `StartTask` `0x1036b750`, `RunTask` `0x1036bfc0`, `GetSector` `0x1036e580`, and the five schedules' texts. Code: `game::ChangBrothers`; tests: `tests/test_chang.cpp`.

**What was not checked:** there is no footage of this fight, so how it plays is the code's word alone. The rhythm in particular (how often the blade's brother moves) follows from the conditions as read and may feel different in the original.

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

The blade's brother is brother 0, the claw's brother 1 (their `NPCInit`s). **Only the blade's leaps and teleports of his own accord**, and he sets off the united attack's blast. The claw's fights hand to hand, and both throw from ledges and teleport when they cannot reach the player.

Each time a brother is free to choose, in this order:

1. **The united attack**, if the other lives, 30 s have passed since the last, and either has lost half his health.
2. **The jump attack** (the blade's), unless either brother landed on the gallery in the last 16 s. Neither he nor the player may be outside the arena.
3. **The teleport** (the blade's), if he has lost a tenth of his health since his last, or the player has kept him in front of them, within 150 units on their level and within 70 degrees of their facing, for 21 s.
4. **The ledge**, to throw an energy ball.
5. **The teleport** again, for either, when one of the two is in the pit and the other on the gallery (`IsUnreachable`).

Otherwise he fights as any NPC.

So the blade's brother does not stand and fight: most of the time he is leaping or teleporting about the player. He settles only for the 16 s after a brother has been up on the gallery.

## The teleport

- `ACT_CHANG_TELEPORT_IN` (0.97 s), then he is gone (`chang_teleport_in_emitter` where he stood).
- He goes to the node nearest the player that is at least 100 units from them, one in the player's sector before any other. A node within 100 units of himself, of where he last went, or of the other brother (or where that one is headed) is not taken.
- 1.2 s later he is there (`chang_teleport_out_emitter`), facing the player, and plays `ACT_CHANG_TELEPORT_OUT` (0.5 s).
- An emergency teleport (the fallback when a jump to a ledge fails) has no wind-up and takes 0.2 s.

## The super jump

- To the same kind of node as a teleport.
- The way must be clear: the player and the other brother both more than 100 units from the stretch jumped, and neither end outside the arena. If not, he teleports instead.
- He turns to the node and leaps (`ACT_LEAP_ASCEND_CHANG_BLADE`), rising 150 units on the level, or 50 over the higher end when the ends differ by more than 40; then lands (`ACT_LAND_CHANG_BLADE`, 0.73 s).
- Landing on the gallery starts the 16 s in which no jump attack is made.

## The ledge and the ball

- The ledge is the farthest from him that a jump can reach. With none, he teleports.
- Up there he charges for 1.5 s (`ACT_CHANG_UNITED_IDLE`, the ball glowing in his hands), then throws (`ACT_CHANG_RANGE_ATTACK`, the ball leaving at its 0.591).
- He comes down by teleporting, being unreachable from the pit.

## The united attack

1. Each brother teleports to his `jumpbase` node by the column and waits, unseen, until the other is there too.
2. Both appear and play `ACT_CHANG_UNITED_PRE` (1.33 s) facing the centre, `chang_center_emitter` burning over it.
3. They hold `ACT_CHANG_UNITED_IDLE` until 4 s after the later of them began.
4. `ACT_CHANG_UNITED_POST`: `chang_blast_emitter` at the centre, and the player takes **40 points of lethal blast damage** (`npctemplate012`'s `SpecialMoveADamage`) anywhere within 1000 units of it, that is, anywhere in the arena. Only outside the arena (sector 4) is safe.

If the other brother dies while one waits, the one comes back as from a teleport.

## Where OpenBL differs

- **When a ball is thrown** is OpenBL's: a throw falls due 3 to 6 s after the last, with the player more than 180 units away. The original jumps to a ledge when it cannot find a way to the player (`COND_ENEMY_UNREACHABLE`, and route failures), which OpenBL's navigation does not report the same way.
- **Half a second passes** between one move's end and the next's choice. The original chooses again at once.
- **The jump's arc** is a plain parabola under 800 units/s²; the original's `TASK_JUMP` was not read.
- **A brother's moves wait for his blow to finish**; the original's schedules are not interrupted either, but its blows are schedules too.
- **The united blast** is not checked for a clear line to the player.
- The emitters play where the brother stands, not on his attachments (`chang_powerup_emitter`, `chang_spine_emitter` on the united attack are left out).

## Not built

- **The ghost** (`item_w_chang_ghost`, "spawned when a coffin is broken open": a spirit that flies at the player for 12 aggravated dice) and the coffin reliefs a ball breaks.
- The ball's falloff with distance, its light and its sound (see [melee.md](melee.md#npcs-throwing)).
- The debug cvars `changbros_force_united_attack`, `_teleport`, `_ledge_attack`.
