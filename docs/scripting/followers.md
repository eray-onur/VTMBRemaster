# Followers

An NPC with a follower boss keeps near it while nothing else has it: the prostitutes who walk with the player to an alley, Ash through the sewer, Barabus, Kiki, Nadia, Johansen. Read from `vampire.dll` (CAI_BaseNPCTroika); addresses are its.

## The boss and the distances

- **Keys:** `follower_boss` (the boss's name; saved) and `follower_type` (its distances; saved). 1,859 NPCs and makers carry `follower_type Default`; only Ash (`hw_ash_sewer_1`) starts with a boss, `!player`.
- **Inputs:** `SetFollowerBoss <name>` (`0x102c4430`) and `SetFollowerType <name>`. There is no MakeFollower or AddFollower: scripts call the inputs as methods, `npc.SetFollowerBoss("!player")` (vamputil's `makeFollower()`).
- **Whom a name names** (`ResolveFollowerBoss`, `0x102c44e0`), without case: `!player`, `!friend` and `!nearestfriend` the player; `Player` the player too, with an error printed; `!self` and `!target1` itself; `!enemy` its enemy; any other name the first entity of that name, else itself. Itself or no one leaves it without a boss, which is how the maps' `""` and `"0"` disband. The name is kept even when it names no one.
- **When:** the name is resolved at NPCInit (held back a tenth of a second at a map's start, so `!player` finds the player), after a load, and at each `SetFollowerBoss`. A boss that dies stays the boss.
- **The types** (`rules.txt`'s `Npc_Follower_Info`, `LoadFollowerInfo` `0x102c4680`; an unknown name gets the first, with a warning):

  | Type | Backs away within | Walks beyond | Runs beyond |
  |---|---|---|---|
  | Default | 64 | 100 | 150 |
  | Combat | 64 | 100 | 150 |
  | CombatNonCombatant | 384 | 500 | 550 |

  Walk is forced to at least backaway + 10 and run to at least walk + 10 (`FOLLOWER_DISTANCE_OVERLAP`).
- **How many:** no limit. Each NPC holds only its own boss.

## What a follower does

Only in the idle state, and first: `SelectFollowerSchedule` (`0x102b93c0`) comes before patrols and interesting places. Fights, frights, conversations and scripts have it before that, and it follows again once let go. Only the classes whose idle is the troika's do it (humans, pedestrians, cops, vampires); not animals, zombies, bosses or Chang. By the distance between the two (z too):

- **Within the back-away distance:** it backs away (`SCHED_TROIKA_FOLLOWER_BACKAWAY`): its back-away distance away from the boss, turned by up to 45° either way (`0x102a2d9b`); failing that, a node at least walk − 10 from the boss (`_BACKAWAY_ASTAR`, `0x102a3096`); failing both, it stands 2 to 3 s. It stops once the boss is beyond walk − 10, or within 20 of its spot.
- **Beyond run:** it runs to within walk + 10, then chooses again.
- **Beyond walk:** it walks to within backaway + 10 (74 for Default), running instead once the boss is beyond run + 10.
- **Otherwise:** it waits 2 to 3 s, facing the boss, and chooses again; sooner if the boss comes within the back-away distance or goes beyond walk + 10.
- **No way there:** it stands 2 to 3 s, facing the boss, and tries again. It never teleports.

**Its way** (`FindPath`, `0x102f2060`): a straight walk, or one round what stands in it (`BuildLocalRoute`, `0x10304130`); else the map's node graph, from the node nearest it to the one nearest the boss, which must be joined (`BuildNodeRoute`, `0x10304e00`, `0x100049f8`); else none. It keeps no memory of where the boss went. So where a map's graph has a gap, whoever runs ahead leaves the follower behind, as Johansen on the way out of the Society of Leopold: `sp_soc_4`'s graph has no link through the door of his rooms (`bachdoor`), and `sp_soc_3` has no nodes in its first cave, west of x = −4097.

**Along the boss's own way** (*OpenBL's*, 2027-01-02, after the owner's report of Johansen not following): a follower remembers where its boss walked, a spot every 32 units and 600 at most, forgotten when the boss is moved by a leap of over 240. Where neither a straight line nor the graph leads to the boss, it goes to the newest of those spots within 600 units that it can walk straight to, and on from one to the next; over a cave's rough floor it presses on along what it meets, leaving out a spot it comes no nearer to in half a second. Once a second it looks for a way of its own, and takes it. The console says `NAME goes the way its boss went`. Code: `Followers::keep_trail` and `follow_trail`. Test: "where no way is known, Johansen goes the way the player went" in `tests/test_followers.cpp`.

**Level changes:** a follower never goes with the player (the transition list, `0x101c7ff0`, takes only the player, what the player holds and global entities); the scripts disband the prostitutes at every hub's level change (`resetHos`), and the cemetery shows a prostitute of its own (`ProstituteCem`). Pedestrians coming back into a map by a level change are put back where they spawned and lose their boss (`0x103a25a0`) unless their `level_reset_type` is 2 (Samantha).

## Their relationships

`IRelationType` (`0x10299da0`), toward a character (in this order):
- anyone hates an insane character (`D_INSANE`) who goes for what it guards (`+0x628c`) or whom that one hates (`0x10299dd2`; not read further);
- anyone hates the follower of one it hates or fights (`0x10299eaa`: the target's boss);
- a follower (`0x10299f0f`) likes its boss; hates whom the boss hates (the boss's own `IRelationType`) and the boss's enemy (`GetEnemy`); hates a character that hates the boss or whose target (`+0x2a0`) is the boss; and otherwise takes the target's relation to the boss (the boss's to the target when the target is no NPC);
- the rest by `CBaseCombatCharacter::IRelationType` (`0x10333340`: the class table and the entity's own relationships), which the player always uses.

So a follower fights its boss's enemies, and they fight it: `SCHED_TROIKA_FOLLOW` breaks off on `COND_NEW_ENEMY` and `COND_SEE_ENEMY`, and the fight's schedules have it. Once no one it hates is left, it follows again.

OpenBL (`game::NpcCombat::hates`, `hates_player`) does the follower's and the boss's-followers' rules; the insane rule, the class table and taking the target's relation to the boss are left out, and the player, whose relations are the class table's (not read), hates no one, so a follower of the player hates only those who hate the player or fight them. An NPC hates the player when its `player_reaction` is `D_HT` or the player struck it, never when the player is its boss; it hates the NPC it fights. A follower hates whoever hates its boss or fights it, and whomever an NPC boss fights; any NPC hates the followers of those it hates. A fighter's foe is the player or an NPC (`game::Foe`): the NPCs' fights (melee, guns, cover, kicked props) are the same against either, and a blow names whom it lands on (`NpcBlow::victim`). The program resolves a blow on an NPC as on the player, the victim's sheet defending (`resolve_blow_on_npc`): it may dodge or block a blow with its weapon, the attacker recoiling; it cannot dodge a shot; struck, it is knocked back and turns on the attacker (unarmed, it flees), and its death is the attacker's kill, not the player's. The console says `combat: man turns on thug_outback`.

*OpenBL's:*
- whom it fights: the nearest it sees of those it hates, looked over twice a second (Source's `GetBestEnemy` weighs the relationships' priorities first; not read);
- an NPC sees another as its senses see a place (`Perception::sees_place`: its look distance, its view cone, a clear line to the eyes), touching counts, light and stealth play no part;
- followers' fights are looked for five times a second: a follower that sees one it hates, or one that sees a follower it hates, joins;
- the melee keeps two places round each NPC foe as round the player; a shot on the NPC it is aimed at meets its hull, not its hitboxes, and on [anyone in its way](melee.md#a-friend-in-the-way) their hitboxes; the Chang brothers throw their energy balls only at the player.

## Possession

Dominate 4 (`Dominate_Possession`, 3 blood): "The victim will desperately attack anyone who means you harm, until the victim eventually dies of cardiac arrest." Its human hit (`Hit_Human`, 20 to 35 s; 10 to 15 s for `DisciplineStrata` partial resisters, 1 to 2 s for `Strata_Kill`) runs `SCHED_TROIKA_D_POSSESSION` (`NO_DIALOG_PERSISTENT`, `D_AUTO_FEEDABLE`, then `SCHED_TROIKA_FOLLOW`) with `DoPossession` set; its `OnEnd` runs `SCHED_TROIKA_D_SUICIDE`, the death sequence and death as the player's kill.

`DoPossession` (`0x102c51a0`, called by the hit at `0x101dfd74`):
- the victim forgets its enemy when it hated it, and the caster when it hated them;
- fists when it holds no weapon (the troika's vtable slot `0x4c0`, `0x102b5b20`: `item_w_fists`);
- `player D_LI 99` when the caster is the player;
- the caster its follower boss (`0x102c4470`: `!player`, else the caster's name), type `Combat`;
- its state idle, the caster kept at `+0x60ac`.

Nothing clears the boss afterwards (only the constructor and `ResolveFollowerBoss` write it); the death at the end makes that moot.

OpenBL: `game::possess`, run by `game::DisciplineVictims` on the hit, which keeps the victim out of the reactions while it lasts (`possessed`); the end's suicide is the hit's `OnEnd` schedule, as for Berserk and Bedlam ([disciplines.md](disciplines.md#powers-aimed-at-others)). Test: "Followers: a possessed NPC and its boss's enemy fight each other" in `tests/test_followers.cpp` (`sm_warehouse_1`'s `thug_outback`).

*OpenBL's:* no more talking is `will_talk` 0; `D_AUTO_FEEDABLE` is not read (the victim is feedable as anyone is).

## The scripts' tests

- **`char1.IsFollowerOf(char2)`** (`0x101988c0`): 1 when char1's boss is char2. The player follows no one. Anything but a character as char2 raises `bad args to char1.IsFollowerOf(char2)`. The prostitutes' dialogue opens on it (`prostitute.dlg`), and `hollywood.py` and `vamputil.py` test it.
- **`HasWeaponEquipped(name)`** (`0x101984c0`): 1 when the item in hand (`GetActiveWeapon`) is that one, by classname, case and all (`strcmp`). The player's holstered hands are `item_w_unarmed`, readied fists `item_w_fists`. Brian (`brian.dlg`, line 175) turns angry at anything else in hand: a gun, a melee weapon.

## OpenBL

`sim::Npc::follower_boss`, `follower_type` and the inputs; `sim::FollowerRules`, `sim::resolve_follower_boss` (`openbl/sim/follower.hpp`); `game::Followers` walks them, its owner `NpcOwner::Following` ranked before patrols and places; their fights are `game::NpcCombat`'s ([above](#their-relationships)); the scripts' `IsFollowerOf` and `HasWeaponEquipped` (on the player and on NPCs), the player's item in hand kept by the program (`sim::Player::active_weapon`). The console says `follower: NAME walks to its boss` and the like. Tests: `tests/test_followers.cpp` (Ash in `hw_ash_sewer_1`), `tests/test_script.cpp`.

*OpenBL's:*
- `!enemy` names no one (the sim keeps no NPC's enemy), so it disbands;
- an NPC's item in hand is its `additionalequipment`;
- SetFollowerBoss's other effects are left out: forgetting its enemy and memory, and the flags `0x3008` at `+0x5b84` (meaning unknown). The refusal of an NPC in a squad is built ([squads.md](squads.md#joining)).

*Not built yet:* the pedestrians' reset on coming back into a map, the warnings the original prints.

## The original's slips

1. **Dead schedules:** `SCHED_TROIKA_FOLLOWER_BACKAWAY_NODE` and its failure are never chosen, so `TASK_FIND_FOLLOWER_BACKAWAY_NODE` is dead.
2. **SetFollowerBoss keeps a name that names no one** (`"0"`, `""`), and the flags it sets are never cleared on disbanding.
3. **Copied strings:** HasWeaponEquipped's help says `args: weapon_name ammo_count`, and its argument error is `bad args to HasItem()`.
4. **The names:** `!friend` and `!nearestfriend` name the player, `!target1` the NPC itself.
5. **`fleeingHos` (vanilla `vamputil.py`) uses `G` without defining it**, so it raises a NameError at the first prostitute following the player: she is neither let go nor made to fear the player. (The Unofficial Patch adds `G = __main__.G`.) OpenBL runs the vanilla script as it is.
6. **`hw_hub_1`'s `prostitute_filter`** (a `filter_activator_name`) is among `FindList("prostitut*")`, so `IsFollowerOf` raises on it and `resetHos` sends an input to a filter.
7. **`unfinishedHo`** disbands every prostitute and leaves `G.Whore_Follower` set; **`endRomero`** promises to "disband, fade and teleport" and only prints.
