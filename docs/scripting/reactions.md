# NPC reactions

What NPCs do about what the player does: crimes and the supernatural seen, pedestrians running, cops confronting and attacking, the Masquerade's violations, and relationships set by scripts. Code: `openbl/sim/reactions.hpp` (`sim::PlayerActs`, the player's acts; `sim::Reactions`, what NPCs make of them, run by `World::advance` every tenth of a second; `World::masquerade_violation`), `openbl/game/npc_reactions.hpp` (`game::NpcReactions`, the answers), `Entity::common_input` (`SetRelationship`), `trigger_player_activity_level` in `src/sim/triggers.cpp`. Tests: `tests/test_reactions.cpp`. Read from `vampire.dll`: `CBasePlayer::RegisterCriminalAct` (`0x1017e150`), `RegisterSupernaturalAct` (`0x1017df50`), the act timer (`0x1017deb0`) and expiry (`0x1017e900`), `CAI_BaseNPCTroika`'s check of the acts each think (`0x1028efc0`), its ideal state for them (`0x102ad340`, `0x102ad660`), its witness records (`0x1028ea60`), the state names (`0x1027e660`), `CTriggerPlayerActivityLevel::Touch` (`0x102108e0`), the Masquerade's cost (`0x1017f4a0`) and the ConVars `pl_min_act_timer` (5), `debug_masquerade_timer` (300), `debug_cop_grace_time` (30).

## The player's acts

The player has a **criminal level** and a **supernatural level**: the worst recent act of each kind. An act (`RegisterCriminalAct(level, seconds, name)`) raises the level to its own if that is higher, refreshes the time if equal, and is otherwise only counted; the level lasts the act's time (`pl_min_act_timer`, 5 seconds, unless the act says) and then drops to 0 ("Clear"). Each kind also counts its acts, which is how an NPC tells a new act from one it has already seen to. The original stores these scrambled against tampering and logs them with `debug_show_cs_acts`. What counts, and as what:

| Act | Criminal | Supernatural | Where |
|---|---|---|---|
| an attack with a weapon | the item's `CriminalLevel` (fists 1, knife 3, most guns 3; `formats::ItemDef::criminal_level`) | | `CWeaponRanged::Attack`, the melee hit (`0x102579f0`), the fists (`0x10161fc0`) |
| a kill | 4 | | `CNPC_VPlayerController::Event_TookLife` |
| taking hold of someone (a feed, a stealth kill) | 1 | | `StartGrappleAttack` |
| each pulse of a feed | 3 | 2 | `CBaseCombatCharacter::Feed`; the interrupted feed 1 |
| picking a lock | 1 | | `0x1017e900` |
| Protean at level 1–5 | | 1, 2, 2, 4, 5 | `0x1017e840` |
| Celerity in force, every half second | | its level − 1 | `0x1017e760` |
| a targeted discipline's effect | some 3 | its `SupernaturalLvl` (`disciplinetgt_*.txt`) | `CVTgt_DisciplineFXMgr_t::ActivateEffect_Trigger`; not yet, with the targeted disciplines |
| throwing, dragging or lifting things with Potence | `Physics_Throw_Criminal_Value` | `Physics_Drag/Lift_Supernatural_Value` (rules.txt) | not yet |
| standing in a `trigger_player_activity_level` | its `criminal_level` | its `supernatural_level` | while inside; `investigate_level` likewise |
| a new map, a game loaded | 0 | 0 | `CC_GClearAll`, `OnRestoreComplete` |

The **investigate level** has no acts: only the trigger zones (and the test ConVar `pl_investigate_level`) set it.

OpenBL registers them from the same places (`World::criminal_act`, `supernatural_act`): the viewer's blows and shots, `sim::attempt_feed` and the feed's pulses, the lock, the stealth kill, Protean and Celerity in the viewer, the trigger. `pl_criminal_level`, `pl_supernatural_level` and `pl_investigate_level` are the original's ConVars for testing; OpenBL has none.

## Who sees them

Every NPC with the Troika AI (`CAI_BaseNPCTroika`) checks the acts each think, against its map keys:

| Key | Meaning |
|---|---|
| `pl_criminal_flee`, `pl_supernatural_flee` | the level at or over which it flees |
| `pl_criminal_attack`, `pl_supernatural_attack` | ... attacks |
| `pl_investigate` | the investigate level at or over which it investigates |

`-1` never reacts (the shipped NPCs: combatants that hate the player anyway, some pedestrians). The commonest values are 6 (never, in practice) for guards and combatants, flee at criminal 2 and supernatural 1 for pedestrians, and attack at criminal 1 and supernatural 1 for cops (flee at 5 and 4). The check (`0x1028efc0`):

1. Nothing while it is frenzied, busy with a discipline, or in a conversation (`m_iDialog`); nothing of the supernatural outside a `safearea` (worldspawn's; combat areas have none) or while its criminal or supernatural ignore timer runs (5 seconds, set when its nearest player is in a vehicle).
2. **Static acts** the map holds (`debug_cs_los` shows the lines NPCs test their sight of them along): OpenBL has none.
3. It must see the player (`COND_SEE_PLAYER`; [perception.md](perception.md#eyes-and-ears)).
4. **A Nosferatu**: with the player's template `Player_Nosferatu`, within 64 units (`m_flPlayerDist`) and in its view within 40 degrees (`FInViewCone`, 0.766), and only when its supernatural flee or attack level is 2 or under: a supernatural act of level 2, unless the area is `nosferatu_tolerrant` (worldspawn), again after the `m_flNosferatuIgnoreTimer`.
5. **Investigate**: the investigate level at or over `pl_investigate` sets `COND_INVESTIGATE_LEVEL`.
6. **Criminal**: a new act (the count above what it has processed) at the player's criminal level: at or over `pl_criminal_flee`, it witnesses it and sets `COND_CRIMINAL_FLEE_LEVEL`; at or over `pl_criminal_attack`, `COND_CRIMINAL_ATTACK_LEVEL`. Witnessing records the level, where the player was and who (`m_iPLCriminalLevelWitnessed`, `m_vecPLCriminalLocation`, `m_hCriminalOffender`) and stamps `m_flCriminalWitnessedTimer` 20 seconds on.
7. **Supernatural**: the same with its own keys and records.

The conditions pick its state (`0x102ad340`, `0x102ad660`; the states are `0x1027e660`'s: None, Idle, Combat, Alert, Script, Playdead, Prone, Dead, Fleeing, Retreating, Cowering, Hunting, Dialog, Oblivious, CriminalSuspicion): a flee condition makes it `NPC_STATE_FLEEING`; a supernatural attack condition `NPC_STATE_COMBAT`; a criminal attack condition `COMBAT` for a witnessed level over 2, or when it is in combat or suspicion already, or already hates the offender, else, if it may suspect (`m_bAllowCriminalSuspicion`, which cops set), `NPC_STATE_CRIMINAL_SUSPICION`, else `COMBAT`.

OpenBL (`sim::Reactions`): the same, each perception tick, for NPCs the perception says see the player, with the game's word on who is busy (fighting, talking, being fed on or killed: `Reactions::set_busy`); an act that happens while an NPC is busy passes it by. The reactions come out as `sim::Reaction`s (`Flee`, `Attack`, `Suspicion`, `Investigate`) for the game to take (`Reactions::take`), with the witness record (`Reactions::witness`). Suspicion is for `npc_VCop` (the class that sets the flag is not read; cops are its users in the maps). The static acts, ignore timers and vehicles are left out.

## What they do

`game::NpcReactions`, on the fight clock, as the original's schedules have it:

- **Fleeing** (`SCHED_TROIKA_FLEE_AND_COWER` and kin): it runs (`ACT_PANIC_RUN`, else `ACT_RUN`) by the node graph to the node farthest from the player within 1500 units (without a graph, 400 units straight away), then cowers (`ACT_COWER_INTO`, then `ACT_COWER`, facing the player) until the fright is 20 seconds old (the witnessed timer; a new one starts it over), and gets up (`ACT_COWER_OUTOF`). Not yet: the scream, the stall when cornered, dying of fright (`FLEE_AND_DIE`).
- **Struck** by the player (a blow, a shot), an NPC that cannot fight back runs the same way (`NpcReactions::struck`; the original's damage conditions); an armed one fights ([melee.md](melee.md#npcs-fighting-back)).
- **Attacking**: its relationship becomes hate (`player_reaction` `D_HT 5`) and it fights ([melee.md](melee.md#npcs-fighting-back), `NpcCombat::provoke`); unarmed, it flees instead.
- **Suspicion** (`NPC_STATE_CRIMINAL_SUSPICION`): it walks up to within 96 units of the player and faces them for 10 seconds; caught at another crime meanwhile, it attacks. Not yet: its lines ("Hey, what are you doing?"), the original's wait at the last known place (`CRIMSUSP_WAIT_AT_LKP`).
- **Investigating** (`SCHED_TROIKA_INVESTIGATE_*`): it walks to where the player was, looks about for 4 seconds, and walks back to where it stood. The original's `investigate_mode` (0 never; 1 a hated player; 2 a non-neutral player; 3 any player; 4 anyone hated; 5 anyone non-neutral; 6 anyone; `0x102b3270`) governs which noises it investigates, with `investigate_mode_combat` in a fight and `full_investigate`; OpenBL does not investigate noises yet.
- **Alert** (`allow_alert_lookaround`): an NPC that hears the player without seeing them turns to the noise for 3 seconds (`SCHED_TROIKA_ALERT_TURN_TO_SOUND`). The original's alert levels (`m_eAlertLevel`, `0x102b8980`: idle, alert, heightened, with `ACT_ALERT_*` fidgets by weapon) and `no_alert_state` are not built.

The viewer prints each ("reaction: pedestrian_male flees (criminal 3)").

## The Masquerade

A supernatural act an NPC reacts to in a `safearea` is a Masquerade violation (`0x1017f4a0`, from the NPC's schedule as it flees or attacks): the player's `ChangeMasqueradeLevel 1` (its infobar message `Masquerade_Violation`), at most once every `debug_masquerade_timer` seconds (300: "so that you don't wipe yourself after a single spree"). OpenBL: `World::masquerade_violation`, from `Reactions` as it emits the flee or attack. A criminal act witnessed likewise stamps the NPC's timer and, with `debug_supernatural_cop_spawn`, the original may spawn cops (`debug_cop_grace_time` 30 s; `SupernaturalScare`): not built.

## Relationships

`player_reaction` (`D_HT 5`: hate at priority 5; `D_NU 0` neutral; Source's `D_ER`, `D_HT`, `D_FR`, `D_LI`, `D_NU` are 0–4) is what an NPC thinks of the player, which `NpcCombat` reads for who fights on sight. The input `SetRelationship` (`OnDamaged` and `OnGrappleBegin` outputs use it: `Yukie,SetRelationship,player D_HT 5`) sets it; OpenBL keeps it as the entity's `player_reaction` when the target is `player`, and drops other targets (NPCs keep no relationships between themselves here). `default_disposition` is the mood ([ANIMATION.md](../ANIMATION.md#faces)), not the relationship.
