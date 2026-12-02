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

1. Nothing while it is frenzied, busy with a discipline, or in a conversation (`m_iDialog`); nothing of the supernatural outside a `safearea` (worldspawn's; combat areas have none) or while its criminal or supernatural ignore timer runs (5 seconds, set when its nearest player is in a vehicle; no shipped map has a `prop_vehicle_*` or `func_vehicle` entity, so OpenBL leaves them out).
2. **Static acts** the world holds (the `CSActs` manager at `0x109253f8`, up to 64; `debug_cs_los` shows the lines NPCs test their sight of them along, `0x1028ebc0`: the act's place in the NPC's view cone and in clear sight from its eyes): each is an act of a kind and level at a place for a time, with an offender to attack over it or none, and an NPC that sees one takes it as it would the player's act of that level. The shipped sources (`0x102ca2a0`'s callers): an NPC's death leaves its **body** as a criminal act of 3, 16 units above its origin, for good, with no offender, so it is fled and reported but no one is attacked over it (`0x102bf340`); **Protean's transformation** is a supernatural act at the player for the level's worth of seconds with the player the offender (`0x101f8b81`); and `TASK_SUPERNATURAL_ACT` registers one of level 2 for 2 seconds on the victims of Blood Boil, Purge and Suicide. OpenBL (`sim::StaticAct`, `Reactions::add_static_act`): the bodies (`World::hurt_npc`) and Protean (the viewer); the targeted disciplines' wait for them. Each NPC takes a static act in once (the original re-tests it each think while it remains in sight).
3. It must see the player (`COND_SEE_PLAYER`; [perception.md](perception.md#eyes-and-ears)).
4. **A Nosferatu**: with the player's template `Player_Nosferatu`, within 64 units (`m_flPlayerDist`) and in its view within 40 degrees (`FInViewCone`, 0.766), and only when its supernatural flee or attack level is 2 or under: a supernatural act of level 2, unless the area is `nosferatu_tolerrant` (worldspawn), again after the `m_flNosferatuIgnoreTimer`.
5. **Investigate**: the investigate level at or over `pl_investigate` sets `COND_INVESTIGATE_LEVEL`.
6. **Criminal**: a new act (the count above what it has processed) at the player's criminal level: at or over `pl_criminal_flee`, it witnesses it and sets `COND_CRIMINAL_FLEE_LEVEL`; at or over `pl_criminal_attack`, `COND_CRIMINAL_ATTACK_LEVEL`. Witnessing records the level, where the player was and who (`m_iPLCriminalLevelWitnessed`, `m_vecPLCriminalLocation`, `m_hCriminalOffender`) and stamps `m_flCriminalWitnessedTimer` 20 seconds on.
7. **Supernatural**: the same with its own keys and records.

The conditions pick its state (`0x102ad340`, `0x102ad660`; the states are `0x1027e660`'s: None, Idle, Combat, Alert, Script, Playdead, Prone, Dead, Fleeing, Retreating, Cowering, Hunting, Dialog, Oblivious, CriminalSuspicion): a flee condition makes it `NPC_STATE_FLEEING`; a supernatural attack condition `NPC_STATE_COMBAT`; a criminal attack condition `COMBAT` for a witnessed level over 2, or when it is in combat or suspicion already, or already hates the offender, else, if it may suspect (`m_bAllowCriminalSuspicion`, which cops set), `NPC_STATE_CRIMINAL_SUSPICION`, else `COMBAT`.

OpenBL (`sim::Reactions`): the same, each perception tick, for NPCs the perception says see the player, with the game's word on who is busy (fighting, talking, being fed on or killed: `Reactions::set_busy`); an act that happens while an NPC is busy passes it by. The reactions come out as `sim::Reaction`s (`Flee`, `Attack`, `Suspicion`, `Investigate`) for the game to take (`Reactions::take`), with the witness record (`Reactions::witness`). Suspicion is for `npc_VCop` (the class that sets the flag is not read; cops are its users in the maps). The ignore timers and vehicles are left out.

## What they do

`game::NpcReactions`, on the fight clock, as the original's schedules have it:

- **Fleeing** (`SCHED_TROIKA_FLEE_AND_COWER` and kin): it runs (`ACT_PANIC_RUN`, else `ACT_RUN`) by the node graph to the node farthest from the player within 1500 units (without a graph, 400 units straight away), then cowers (`ACT_COWER_INTO`, then `ACT_COWER`, facing the player) until the fright is 20 seconds old (the witnessed timer; a new one starts it over), and gets up (`ACT_COWER_OUTOF`). Not yet: the scream, the stall when cornered, dying of fright (`FLEE_AND_DIE`).
- **Struck** by the player (a blow, a shot), an NPC that cannot fight back runs the same way (`NpcReactions::struck`; the original's damage conditions); an armed one fights ([melee.md](melee.md#npcs-fighting-back)).
- **Attacking**: its relationship becomes hate (`player_reaction` `D_HT 5`) and it fights ([melee.md](melee.md#npcs-fighting-back), `NpcCombat::provoke`); unarmed, it flees instead.
- **Suspicion** (`NPC_STATE_CRIMINAL_SUSPICION`): it walks up to within 96 units of the player and faces them for 10 seconds; caught at another crime meanwhile, it attacks. Not yet: its lines ("Hey, what are you doing?"), the original's wait at the last known place (`CRIMSUSP_WAIT_AT_LKP`).
- **Investigating a zone** (`COND_INVESTIGATE_LEVEL`): it walks to where the player was, looks about for 4 seconds, and walks back to where it stood.
- **Noises**: what an NPC does about a noise it hears, by its alert level, is the next section.

The viewer prints each ("reaction: pedestrian_male flees (criminal 3)", "pedestrian_male steps towards a noise (alert 2)").

## Noises

What NPCs hear is in [perception.md](perception.md#noises); what they do about it is `CAI_BaseNPCTroika`'s alert state. Read from `vampire.dll`: the heard sounds sorted by class (`0x102b38c0`), the conditions (`0x102b1cd0`), `ShouldInvestigate` (`0x102b3270`), the ideal state (`0x102ad660`), the alert state's schedule (`0x102b9060`, and by alert level `0x102b8980`), the look-around chance (`0x102af7f4`), and the schedules themselves, which the DLL keeps as text (`SCHED_TROIKA_ALERT_TURN_TO_SOUND` at `0x105ffd78` and its neighbours). Code: `game::NpcReactions` (`hear`), `sim::noise_class`, `sim::investigate_mode_allows`.

**Classes.** Every noise is made with a class (`CSoundEnt`'s `SOUND_` flags), and an NPC's hearing keeps the best noise of each class it heard this think, each setting its condition: `COND_HEAR_COMBAT` (1: guns), `COND_HEAR_WORLD` (2: physics, doors, bottles), `COND_HEAR_PLAYER` (4: the player's footsteps, jumps and landings), `COND_HEAR_DANGER` (8: feeding on someone, an NPC hurt or fleeing), `COND_HEAR_BULLET_IMPACT` (0x10: bullets and melee hitting the world), `COND_HEAR_PHYSICS_DANGER` (0x400), `COND_HEAR_FLINCH` (0x800). The classes are read off the original's emitters (the calls into `0x101bac90`); explosions OpenBL counts as combat (`sim::noise_class`).

**Whose noise it looks into** (`0x102b1cd0`, `0x102b3270`). A danger is always looked into (`COND_INVESTIGATE_SOUND`). For the rest the NPC's `investigate_mode` decides, `investigate_mode_combat` for combat sounds and impacts: 0 never; 1 a player it hates (`player_reaction` `D_HT`); 2 a player it is not neutral to; 3 any player; 4 anyone it hates; 5 anyone it is not neutral to; 6 anyone; over 6 nothing ("bad investigate mode"). The shipped NPCs are mostly 4 (1696; 57 are 3, 10 are 6, 89 never), so a pedestrian's footsteps are nobody's business until it hates the player, while the Santa Monica cop's `investigate_mode_combat` 6 sends it to any gunshot. OpenBL counts other NPCs' and the world's noises neutral (NPCs have no relationships among themselves here). Also not looked into: anything while the NPC's ignore timer runs (two seconds after a combat sound sent it, `SCHED_TROIKA_IGNORE_SOUNDS_FOR_A_WHILE`), and further noises of a maker it is already looking into (the original's ignored entity, `m_hIgnore...` at `0x647c`), so one burst of footsteps is one reaction. `no_alert_state` keeps the NPC out of the alert state altogether: it hears nothing.

**The alert level** (`m_eAlertLevel`, 0 to 3, `0x102b8980`): each noise of the player's or a danger it looks into raises it one, and the level says how far it goes:

- 0 → 1, `ALERT_TURN_TO_SOUND`: it stops, looks at the noise, after 0.1–0.5 s says its `Target_Suspect` line, and 0.1–1.5 s later is done;
- 1 → 2, `ALERT_STEP_TOWARDS_SOUND`: the same look and line, then it walks towards the noise for two seconds (`TASK_WALK_PATH_TIMED 2`), and `ALERT_LOOK_AROUND`: the aggressive look-around fidget (`ACT_ALERT_FIDGET_AGRO_LOOKAROUND`; the shipped citizens lack it and OpenBL turns their idle about instead) for five seconds, its `Suspect_Giveup` line, up to a second's idle, and the walk back to where it stood (within 5 units), facing as it did;
- 2 → 3, `INVESTIGATE_SOUND`: the same, but it walks all the way (within 20 units of the noise) before the look-around and the walk back.

A combat sound or an impact makes it heightened at once (`0x102b9209`), ignores other sounds for two seconds, and sends it at a run with a flinch first (`INVESTIGATE_SOUND_FLINCH`: `ACT_COWER_INTO`, then the investigation); a world sound sends it all the way too, the level as it was. `full_investigate` starts heightened. The level never falls: it is reset with the NPC's spawn, so an NPC that has heard the player three times walks over to every noise after (the original's `debug_heightened_alert_expire_time`, 40 s, is the *player's* cop alert, below). OpenBL's levels last the map, unsaved. Held up on the way (the player standing where the noise was, a wall) the NPC counts itself arrived once it has got no nearer for most of a second.

**Looking around** (`allow_alert_lookaround`, 1222 NPCs; `0x102af7f4`): a noise an NPC hears but does not look into may still have it look about where it stands, `ALERT_LOOK_AROUND_NI` (`ACT_ALERT_FIDGET_LOOKAROUND` 3–6 s, then up to 2 s idle), with a chance of min(30, 5 × (`npc_perception` + 2)) percent, 25 for the common perception 3; the original rolls as it picks its next schedule, OpenBL once a second while the noise lasts.

An NPC the reactions are turning or moving to a noise is left alone by `NpcCombat`'s own turn to the player's noises (`NpcCombat::set_handled`), so a hater that hears the player comes looking and fights on sight. Not built: the sound's source seen (`COND_SEE_SOUND_SOURCE`), the hunt (`SCHED_TROIKA_HUNT_*`, an enemy lost), `INVESTIGATE_OTHER_SOUND` (an NPC flag's variant), the flinch expression.

## The Masquerade

A supernatural act an NPC reacts to in a `safearea` is a Masquerade violation (`0x1017f4a0`, from the NPC's schedule as it flees or attacks, `0x102aead5`, `0x102b05b9`): the player's `ChangeMasqueradeLevel 1` (its infobar message `Masquerade_Violation`), at most once every `debug_masquerade_timer` seconds (300: "so that you don't wipe yourself after a single spree"). OpenBL: `World::masquerade_violation`, from `Reactions` as it emits the flee or attack. The violation also stamps the NPC's `m_flSupernaturalWitnessedTimer` 20 s on, and with `debug_supernatural_cop_spawn` (default 0) would ask for cops as a crime does ([Cops](#cops)). The player also keeps a list of the NPCs its powers scared (`AddScaredNPC` `0x1017fd60`, from the witness check; by name, each for `scarednpc_time` 180 s): once more than `scarednpc_count` (3) are on it, the oldest costs a violation and the list is cleared (`SupernaturalScare`, `0x10169c6e`), which within the 300 s grace of the first witness's violation changes nothing; OpenBL leaves the list out.

## Cops

Code: `sim::CopResponse` (`openbl/sim/cops.hpp`, `World::cops`), the `events_world` entity (`src/sim/logic.cpp`). Tests: `tests/test_cops.cpp`. Read from `vampire.dll`: `CBasePlayer::CriminalActWitnessed` (`0x1017f2a0`), `SpawnResponseCops` (`0x1017ed00`), its think (`0x1017ec40`), the response (`0x1017ee80`), `CopsForLevel` (`0x1017ec10`), the pursuit counts (`0x1017f650`, `0x1017f6e0`) and modes (`0x1017f900`–`0x1017fa14`), the `CopGenerator` (`0x10310c10`), `events_world`'s fields and inputs (`0x105c290c`–`0x105c2c4c`), the ConVars `debug_response_timer_min` (5), `_max` (7.5), `debug_cop_grace_time` (30), `debug_heightened_alert_expire_time` (40).

**The report.** An NPC fleeing or attacking a criminal act (and a cop suspecting one) reports it to the player (`CriminalActWitnessed`): nothing where the area is a combat area (`events_world`'s safe area 0; OpenBL reads worldspawn's `safearea`, which `SetSafeArea` changes), else the infobar line `Criminal_Violation` (index 5; no sound shipped) and `SpawnResponseCops(level, witness, where)`: a response due in 5 to 7.5 seconds (`debug_response_timer_min` to `_max`) with the act's level, the witness and the place, or, with one pending, its level raised if the new act's is higher. OpenBL sends the infobar line once per request or raise (the original with each witness, which its HUD filters).

**The response** (`0x1017ee80`), when the time comes and the witness still exists: how many cops is the level less one, at least one (`CopsForLevel`), under a grace: the first act within `debug_cop_grace_time` (30 s) brings its cops and starts the grace at its level; a higher act within it brings only the difference and restarts the grace; a lower or equal one nothing. Then:

- in a **cop wait area** (`events_world`'s `copwaitarea` 1: the shops, apartments and other interiors, 24 maps; `SetCopWaitArea`), nothing is made: `events_world` fires `OnCopsOutside` with the `copwaitgrace` (`SetCopGrace`; the scripts' `world.SetCopGrace(0.0)`) as its parameter and, if that is not 0, `OnCopsComing`, once; the map's own logic brings the cops (the scripts' `spawnCopCar`, the makers), as the player comes out;
- elsewhere the `CopGenerator`, the `npc_maker` of that name (the five hubs: `sm_hub_1`, `sm_pier_1`, `hw_hub_1`, `la_hub_1`, `ch_hub_1`; a cop with `player_reaction` `D_HT 10`, never reacting itself), makes them, past its `MaxNPCCount` ("Could not find NPCMaker( CopGenerator )" otherwise), and the player's last position is given them: OpenBL's `NpcReactions::send` runs each to the scene heightened (the original's generator picks a spawn point out of the player's sight; OpenBL spawns at the maker).

**The pursuit mode.** Cops fighting the player (`npc_VCop`s `NpcCombat` has fighting; the original's cops count themselves in as they take up the chase and out as they stop hating the player, `TASK_VCOP_STOP_HATING_PLAYER`, or die): the first fires `events_world`'s `OnStartCopPursuitMode` (the maps unhide their manhole pursuit triggers and backup cop timers, which spawn more cops as the player passes), the last `OnEndCopPursuitMode`, and starts the **heightened alert**: `OnStartCopAlertMode` and the infobar line `Cop_Heightened_Alert_Start` (59), and, 40 seconds later with no cop in pursuit, `OnEndCopAlertMode` and `Cop_Heightened_Alert_End` (60); a new chase meanwhile ends the alert. The hunters' pursuit is counted the same way for `npc_VHunter`s (`0x1017f7b0`, `0x1017f830`: `OnStartHunterPursuitMode` with the first, `OnEndHunterPursuitMode` with the last, and nothing more; no shipped map listens for them). `OnCopsComing`'s count and the Masquerade level outputs (`OnMasqueradeLevel1..3`) are not built; the response's timers are not saved.

**`events_world`** (one a map, targetname `world`): keys `copwaitarea`, `copwaitgrace`, `nosferatu_tolerrant`, `nofrenzyarea`, the wetness fades; inputs `SetSafeArea` (0 combat, 1 safe, 2 elysium), `SetCopWaitArea`, `SetCopGrace`, `SetNosferatuTolerant`, `SetNoFrenzyArea`, and `AIEnable`, `FadeGlobalWetness`, `HideCutsceneInterferingEntities`, `UnhideCutsceneInterferingEntities`, `PlayEndCredits`, which OpenBL takes and leaves. Its `OnCombatMusicStart`/`End` and `OnMasqueradeLevelChanged` outputs are not fired yet.

## Humanity

A kill by the player's hand, by any means (a blow, a shot, a stealth kill, a feed that drains the victim; `World::hurt_npc` with the player the attacker), is the criminal act of 4 above, and an innocent victim costs Humanity (`CBasePlayer::Event_KilledOther`, `0x1017fb30`). **Innocent** (`CBaseCombatCharacter::IsInnocent`, `0x1033d580`; `sim::innocent`): the template's `AlwaysInnocent` says so outright; otherwise the template must be none of `NeverInnocent` (the Igor mafia, Ventrue security, Lu Fang's men, the Ash sewers' and a few more), `Kindred`, `Supernatural` or `Boss`, the NPC must never have hated the player (the character flag `Was_Hateful`; OpenBL asks whether it hates them now) nor be fighting (two handles of its the original tests, read here as its alert), and the map's `safearea` must be 1 or 2: in combat areas no one is innocent. The cost (`0x1022d9d0`): Humanity moves one point towards 3, two with the `Fx_Humanity_Mods_Doubled` effect, never below 3 by this, with `Humanity_Loss`; a player already at 3 or under loses nothing more. Scripts' `HumanityAdd` (`InputHumanityAdd`, `0x1022dc30`; `sim::humanity_add`) applies the same doubling, holds the stat within 0 and its Max (10) and tells `Humanity_Loss` or `Humanity_Gain`.

## Relationships

`player_reaction` (`D_HT 5`: hate at priority 5; `D_NU 0` neutral; Source's `D_ER`, `D_HT`, `D_FR`, `D_LI`, `D_NU` are 0–4) is what an NPC thinks of the player, which `NpcCombat` reads for who fights on sight. The input `SetRelationship` (`OnDamaged` and `OnGrappleBegin` outputs use it: `Yukie,SetRelationship,player D_HT 5`) sets it; OpenBL keeps it as the entity's `player_reaction` when the target is `player`, and drops other targets (NPCs keep no relationships between themselves here). `default_disposition` is the mood ([ANIMATION.md](../ANIMATION.md#faces)), not the relationship.
