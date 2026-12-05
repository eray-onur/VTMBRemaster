# The original's slips and dead code

The developers' apparent mistakes and the code that never runs, found while rebuilding the game from `vampire.dll`, `client.dll`, `engine.dll` and the data. Each entry links to the page that explains it. This page is the list to come back to.

Whole features the game holds but never shows (cut content) are in [CUT_CONTENT.md](CUT_CONTENT.md); this page is for smaller slips and unreachable code.

**Status:**
- **Fixed:** OpenBL does what was clearly meant.
- **Kept:** OpenBL does as the original does, for now.
- **Not built:** OpenBL has not built the feature it belongs to yet.
- **Dead:** nothing in the shipped game reaches it, so there is nothing to do unless content is added.

*Inferred* marks a reading of intent rather than of code.

## Developer slips in code

| Where | Slip | Status |
|---|---|---|
| Zombie's hold | The progress bar's per-frame update shows the bar again after "Escaped!", until the release ends ([zombies.md](scripting/zombies.md#original-bugs-openbl-leaves-out) 1) | Fixed |
| Zombie crawling out | A zombie struck as it crawls out lies down without dying, so `OnDeath` never fires and the Giovanni mansion's counters hang (2) | Fixed |
| Zombie maker | A `Flag_ViewCone` maker's first child may appear in plain view: the cone factor is 0 until its first spawn (3) | Fixed |
| Zombie AI type | `ZombieAIType` 4 (`AttackRandom`) written as a key is never rolled (4) | Fixed |
| Zombie lunge | The lunge's timeout reads the lunge's distances as seconds (98 to 160 s) instead of `LungeTimeMin`/`Max` (5) | Fixed (3.6 s) |
| Zombie damage | A zombie whose damage is refused (invincible, or its own team) "dies" anyway (6) | Fixed (not copied) |
| Zombie head shot | The headshot flag is never cleared, so later untraced damage shows the head's blood (7) | Fixed (not copied) |
| Zombie maker | A maker's zombie is given a second pair of fists (8) | Fixed (not copied) |
| Melee blood | `DMG_FIST` is no flag `StrToDMGFlags` knows, so the zombie fists (and one other weapon) leave no wall blood ([damage.md](scripting/damage.md#original-oddities) 1) | Not built (wall blood) |
| Melee blood | `TraceBleed` counts the `Dmg`'s dice where HL2 used the damage dealt, so it nearly always puts one decal (2, *inferred*) | Not built (wall blood) |
| Melee impact | A blow that does no damage takes its impact kind from the attacker's debug field (3, *inferred*) | Kept (no visible effect found) |
| Melee impact | The client plays the flesh effect a second time when its own re-trace *misses* (4) | Not copied (one effect) |
| Rats | The threat-rescan timer is never set, so the rat looks every think ([animals.md](scripting/animals.md#original-oddities) 1) | Kept |
| Rats | The evade point's jitter leans toward the threat (2, *inferred*) | Kept |
| Rats | `fright_duration` is saved as a time, so a load re-bases it (3) | Kept |
| Animals | `CNPC_VAnimal::SelectIdealState`'s no-enemy combat case tests a condition that cannot hold, and warns even when it handles the case (4) | Kept (no effect) |
| Werewolf | Made unkillable by hard-coded behaviour (community report; being read) | To be removed |

## A limit kept on record

- **A maker's keys go into a 4,096-byte buffer** with no length check ([zombies.md](scripting/zombies.md#a-limit-of-the-original-kept-on-record)). No shipped maker comes near it. OpenBL has no such buffer, but the figure is kept should a limit be wanted.

## Dead or unfinished code

| Where | What never runs | Page |
|---|---|---|
| Zombie makers | `SetZombieAIType` inputs: written, never registered | [zombies.md](scripting/zombies.md#dead-or-unfinished-in-the-original-not-worked-on) |
| Zombies | `TASK_VZOMBIE_ATTACK_GATE`, `_ATTACK_PLAYER`: in no schedule | 〃 |
| Zombies | `COND_VZOMBIE_PLAYER_ATTACKED`, `_TOOCLOSE`: never set | 〃 |
| Zombies | `AttackNearestGate` and `AttackNextNearestGate` run the same code | 〃 |
| Zombies | The template's `DeathGibParticle`: a getter nothing calls | 〃 |
| Zombies | `SCHED_VZOMBIE_IGNORE_INVESTIGATE_UNKNOWN_ATTACK`: never chosen | 〃 |
| Blood | The HL2 blood sprite: `TE_BloodSprite` is an empty `ret`, the client's spray after it too, and `FX_Blood` has no callers | [damage.md](scripting/damage.md#what-the-original-leaves-dead) |
| Blood | `UTIL_BloodDrips`' German remap (from HL1) | 〃 |
| Animals | The startle: its flag `DO_STARTLED` is never set | [animals.md](scripting/animals.md#dead-or-unfinished-in-the-original) |
| Animals | `SCHED_VANIMAL_FLEE`, `_LOITER`, `_INTERACT`, `_WAIT_AT_CROSSWALK`: never chosen | 〃 |
| Rats | `TASK_VSCURRYING_MARK_EVADE_FAIL` marks nothing | 〃 |
| Animals | `friendship_level`, `warn_range`, `conflict_range`, "player attacked me": unused by rats (meant for the dog) | 〃 |
| Dog | `npc_VDog` is in no map | 〃 |
| Feeding | `camfeed_pitch_min` and `camfeed_yaw_end`: registered, never read | [feeding.md](scripting/feeding.md) |
| Physics | `prop_physics` flag 8: only Source's unused gravity gun reads what it withholds | [physics.md](scripting/physics.md) |

## Mistakes in the shipped data

| What | Page |
|---|---|
| 125 lines in 100 materials comment out with `\\` instead of `//`, shifting the keys after them | [formats/materials.md](formats/materials.md) |
| 115 of 10,913 `$basetexture` references name textures that do not exist (typos, moved files) | 〃 |
| 58 zombie makers name `item_w_fists_zombie`, which is no item (the zombie is armed anyway) | [zombies.md](scripting/zombies.md#original-bugs-openbl-leaves-out) 8 |
| `hw_luckystar_1`'s werewolf prop is sent `dance01`; its model has `dance` | [props.md](scripting/props.md) |
| 58 lip-sync words end before they start | [formats/lipsync.md](formats/lipsync.md) |
| `particleimpacttable.txt`'s comments give stale material letters for six materials | [damage.md](scripting/damage.md#impact-effects) |
