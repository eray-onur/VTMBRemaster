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
| Protean at level 1–5, at each update of the character | | 1, 2, 2, 4, 5 | `0x1017e840`; OpenBL `sim::discipline_acts` |
| Celerity at level 2 or more while moving, at each update, for half a second | | its level − 1 | `0x1017e760`; OpenBL `sim::discipline_acts` |
| a targeted discipline's effect | some 3 | its `SupernaturalLvl` (`disciplinetgt_*.txt`) | `CVTgt_DisciplineFXMgr_t::ActivateEffect_Trigger`; not yet, with the targeted disciplines |
| throwing, dragging or lifting things with the physics hand | `Physics_Throw_Criminal_Value` | `Physics_Drag/Lift_Supernatural_Value` (rules_tables.txt), by the weight | the hand (`0x1014abe0`, `0x1014dd50`; [physics.md](physics.md#the-physics-hand)) |
| standing in a `trigger_player_activity_level` | its `criminal_level` | its `supernatural_level` | while inside; `investigate_level` likewise |
| a new map, a game loaded | 0 | 0 | `CC_GClearAll`, `OnRestoreComplete` |

The **investigate level** has no acts: only the trigger zones (and the test ConVar `pl_investigate_level`) set it.

OpenBL registers them from the same places (`World::criminal_act`, `supernatural_act`): the program's blows and shots, `sim::attempt_feed` and the feed's pulses, the lock, the stealth kill, Protean and Celerity in the program, the trigger. `pl_criminal_level`, `pl_supernatural_level` and `pl_investigate_level` are the original's ConVars for testing; OpenBL has none.

## Who sees them

Every NPC with the Troika AI (`CAI_BaseNPCTroika`) checks the acts each think, against its map keys:

| Key | Meaning |
|---|---|
| `pl_criminal_flee`, `pl_supernatural_flee` | the level at or over which it flees |
| `pl_criminal_attack`, `pl_supernatural_attack` | ... attacks |
| `pl_investigate` | the investigate level at or over which it investigates |

`-1` never reacts (the shipped NPCs: combatants that hate the player anyway, some pedestrians). The commonest values are 6 (never, in practice) for guards and combatants, flee at criminal 2 and supernatural 1 for pedestrians, and attack at criminal 1 and supernatural 1 for cops (flee at 5 and 4). The check (`0x1028efc0`):

1. Nothing while it is frenzied or busy with a discipline; nothing of the supernatural outside a `safearea` (worldspawn's; combat areas have none) or while its criminal or supernatural ignore timer runs (5 seconds, set when its nearest player is in a vehicle; no shipped map has a `prop_vehicle_*` or `func_vehicle` entity, so OpenBL leaves them out).
2. **Static acts** the world holds (the `CSActs` manager at `0x109253f8`, up to 64; `debug_cs_los` shows the lines NPCs test their sight of them along, `0x1028ebc0`: the act's place in the NPC's view cone and in clear sight from its eyes): each is an act of a kind and level at a place for a time, with an offender to attack over it or none, and an NPC that sees one takes it as it would the player's act of that level. The shipped sources (`0x102ca2a0`'s callers): an NPC's death leaves its **body** as a criminal act of 3, 16 units above its origin, for good, with no offender, so it is fled and reported but no one is attacked over it (`0x102bf340`); **Protean's transformation** is a supernatural act at the player for the level's worth of seconds with the player the offender (`0x101f8b81`); and `TASK_SUPERNATURAL_ACT` registers one of level 2 for 2 seconds on the victims of Blood Boil, Purge and Suicide. OpenBL (`sim::StaticAct`, `Reactions::add_static_act`): the bodies (`World::hurt_npc`) and Protean (the program); the targeted disciplines' wait for them. Each NPC takes a static act in once (the original re-tests it each think while it remains in sight).
3. It must see the player (`COND_SEE_PLAYER`; [perception.md](perception.md#eyes-and-ears)).
4. **A Nosferatu**: with the player's template `Player_Nosferatu`, within 64 units (`m_flPlayerDist`) and in its view within 40 degrees (`FInViewCone`, 0.766), and only when its supernatural flee or attack level is 2 or under: a supernatural act of level 2, again after the `m_flNosferatuIgnoreTimer`; but never one with a conversation of its own, nor anywhere but in a Masquerade area that is not `nosferatu_tolerrant` ([below](#a-monstrous-visage)).
5. **Investigate**: the investigate level at or over `pl_investigate` sets `COND_INVESTIGATE_LEVEL`.
6. **Criminal**: a new act (the count above what it has processed) at the player's criminal level: at or over `pl_criminal_flee`, it witnesses it and sets `COND_CRIMINAL_FLEE_LEVEL`; at or over `pl_criminal_attack`, `COND_CRIMINAL_ATTACK_LEVEL`. Witnessing records the level, where the player was and who (`m_iPLCriminalLevelWitnessed`, `m_vecPLCriminalLocation`, `m_hCriminalOffender`) and stamps `m_flCriminalWitnessedTimer` 20 seconds on.
7. **Supernatural**: the same with its own keys and records.

The conditions pick its state (`0x102ad340`, `0x102ad660`; the states are `0x1027e660`'s: None, Idle, Combat, Alert, Script, Playdead, Prone, Dead, Fleeing, Retreating, Cowering, Hunting, Dialog, Oblivious, CriminalSuspicion): a flee condition makes it `NPC_STATE_FLEEING`; a supernatural attack condition `NPC_STATE_COMBAT`; a criminal attack condition `COMBAT` for a witnessed level over 2, or when it is in combat or suspicion already, or already hates the offender, else, if it may suspect (`m_bAllowCriminalSuspicion`, which cops set), `NPC_STATE_CRIMINAL_SUSPICION`, else `COMBAT`.

OpenBL (`sim::Reactions`): the same, each perception tick, for NPCs the perception says see the player, with the game's word on who is busy (fighting, talking, being fed on or killed: `Reactions::set_busy`); an act that happens while an NPC is busy passes it by. The reactions come out as `sim::Reaction`s (`Flee`, `Attack`, `Suspicion`, `Investigate`) for the game to take (`Reactions::take`), with the witness record (`Reactions::witness`). Suspicion is for `npc_VCop` (the class that sets the flag is not read; cops are its users in the maps). The ignore timers and vehicles are left out.

## A monstrous visage

*Seen:* `0x1028efc0` (its test at `0x1028f299`), `0x1028ef20`, `0x10181be0`. *OpenBL:* `sim::monstrous_visage`, `visage_matters`, `visage_frightens` (`openbl/sim/reactions.hpp`), `Reactions::visage_threat`, `sim::VisageRadar`.

**Whose.** The original asks for the player's template, `Player_Nosferatu`. *OpenBL's:* the Nosferatu clan has a monstrous visage, and so has whoever a trait effect `Fx_Monstrous_Visage` above 0 gives one: a mod's clan by its `ClanEffect`, a background, an item, a discipline's level ([MODS.md](../MODS.md#a-monstrous-visage)). `-1` takes a Nosferatu's away. No trait effect of the game's or the known mods' has that name, so nothing changes without one.

**Whom it frightens.** One whose supernatural flee or attack level is 2 or under, who is not oblivious and not Kindred (`0x1028ef20` asks that last for the warning alone; no NPC of vanilla's differs by it), and who has **no conversation of its own**: +0x128 is the map's `dialogname` key (`m_iDialog`), not whether it is talking. So Knox, whose `pl_supernatural_flee` is 2, may be stood beside for as long as one likes. Until 2026-12-31 OpenBL took the field for "in a conversation": Knox ran once the talk was over, as did the 32 others of vanilla's Masquerade areas who have one.

**Where.** Only in a Masquerade area (safe area 1). In Elysium (2) faces frighten nobody (`0x1028f09b`), though other supernatural acts count there; until 2026-12-31 OpenBL had the 19 there with such a level run too. `nosferatu_tolerrant` areas and combat areas are free of it.

**The warning.** Every third of a second the player's think finds the nearest such NPC within 512 units and tells the client (`m_idxNosferatuRadarNPC`), which draws a dial with an arrow towards them (turned by 180 degrees less the direction from them to the player, the picture's own pointing up) ([UI.md](../UI.md#the-visage-warning)). It asks neither whether they see the player nor whether they are near enough yet. *OpenBL's* (2026-12-31): while Obfuscate hides the player it counts only those who see through it, so the dial goes, and is back when the cover breaks with somebody near.

**Obfuscate** protects from all of it, as in the original: a face frightens only one who sees the player (`COND_SEE_PLAYER`), so nobody while [the cover](perception.md#obfuscate) holds.

Tests: "Monstrous visage", the two "Monstrous visage integration" and "Visage warning" in `tests/test_reactions.cpp`.

## What they do

`game::NpcReactions`, on the fight clock, as the original's schedules have it:

- **Fleeing** (`SCHED_TROIKA_FLEE_AND_COWER` and kin): it runs (`ACT_PANIC_RUN`, else `ACT_RUN`) by the node graph to the node farthest from the player within 1500 units (without a graph, 400 units straight away), then cowers (`ACT_COWER_INTO`, then `ACT_COWER`, facing the player) until the fright is 20 seconds old (the witnessed timer; a new one starts it over), and gets up (`ACT_COWER_OUTOF`). Not yet: the scream, the stall when cornered, dying of fright (`FLEE_AND_DIE`). *OpenBL's:* held up on the way (another character standing where it runs, as at the end of a Santa Monica alley), it cowers where it is once it has got no nearer, by 8 units, for 1.5 s; until 2026-12-20 it ran on the spot, stepping from side to side, until its fright was over. How the original's flee ends when its way is blocked was not traced. Test: "Reactions integration: a pedestrian runs from the player and cowers" in `tests/test_reactions.cpp`.
- **Struck** (a blow, a shot): by its class and its feelings, [below](#struck). One whose fight is its own code's never runs, whatever it is struck by or sees: Andrei's blood form (which holds no weapon, and ran), zombies, the werewolf, the Tzimisce creations, Ming Xiao and her tentacles.
- **Attacking**: its relationship becomes hate (`player_reaction` `D_HT 5`) and it fights ([melee.md](melee.md#npcs-fighting-back), `NpcCombat::provoke`); unarmed, it flees instead.
- **Suspicion** (`NPC_STATE_CRIMINAL_SUSPICION`): it walks up to within 96 units of the player and faces them for 10 seconds; caught at another crime meanwhile, it attacks. Not yet: its lines ("Hey, what are you doing?"), the original's wait at the last known place (`CRIMSUSP_WAIT_AT_LKP`).
- **Investigating a zone** (`COND_INVESTIGATE_LEVEL`): it walks to where the player was, looks about for 4 seconds, and walks back to where it stood.
- **Noises**: what an NPC does about a noise it hears, by its alert level, is the next section; what it does about the player seen far off, the one after.

The program prints each ("reaction: pedestrian_male flees (criminal 3)", "pedestrian_male steps towards a noise (alert 2)").

## Struck

What a blow or a shot makes of an NPC, read from `vampire.dll` (not seen running). The damage (`OnTakeDamage_Alive`, `0x10265ed0`, `0x102beda0`) keeps where it came from (`m_vecLastDamageAttackPos`, `+0x5b9c`: the attacker's middle, if the NPC can see it), puts that place in the NPC's enemy memory if it did not see them (`0x1026613d`: under the attacker's name if it remembers them already, else under no one's), and sets `COND_LIGHT_DAMAGE` (any), `COND_HEAVY_DAMAGE` (over 20) and `COND_REPEATED_DAMAGE`. What follows is its class's `SelectIdealState` (vt+0x734):

- **A blow makes no enemy.** `BestEnemy` (`0x102743c0`) takes from the memory only those the NPC's relationship (`0x10299da0`) says to hate or fear, and a stranger's blow does not put them there: one the map turns to hate as it is hurt fights once it sees them, at once if it faces them. A neutral NPC fights the player for a blow only if the crime it is reaches its `pl_criminal_attack` ([who sees them](#who-sees-them); fists 1, a knife or a gun 3), or if something turns its relationship. The mappers say so: nine NPCs carry `OnDamaged` → `SetRelationship`, "player D_HT 5", to turn on the player at all (Hollywood's four `thug`s, the Killer in the diner and at the Junkyard, Yukie, Mercurio at the pier, the warehouse's first Sabbat).
- **Pedestrians** (`npc_VPedestrian` and `npc_VDialogPedestrian`, one class; `0x103a2e30`), idle or alert, flee (`NPC_STATE_FLEEING`), as from a crime.
- **Cops** (`CNPC_VCop`; `0x103726c0`, which asks `0x103723f0` first), idle or alert, `no_alert_state` or not, fight the player who hurt them: hatred ("Player D_HT 10"), and `NPC_STATE_COMBAT`. The same for a combat sound or a bullet of the player's that comes with an attack on them (`BEING_ATTACKED`): a shot that misses, which OpenBL does not build. OpenBL: `NpcReactions::turn_on_player`; until 2026-12-31 a cop took shelter like everyone else.
- **Everyone else** (humans, vampires, combatants, guards; `0x103851e0`, `0x10387380`, all through the troika's `0x102ad660`) goes from idle to `NPC_STATE_ALERT` (`0x102ad6bb`), unless it has `no_alert_state`, in which case it does nothing. A script that can be interrupted lets it go (`0x102adc48`). Alert, it looks to the damage before any noise (`0x102af8fa`, `0x102b8c40`) with `SCHED_TROIKA_SHOT_BY_UNKNOWN` (`0x105f68c8`):
  1. It finds the nearest node of the graph hidden from where the blow came from, 32 to 1024 units off (`TASK_FIND_COVER_FROM_SAVEPOSITION`, `0x102a2231`), and runs there. Until it is there and turned it looks into nothing (`DONT_INVESTIGATE`).
  2. It turns to the way back to where the blow came from.
  3. It looks about (`ACT_ALERT_FIDGET_AGRO_LOOKAROUND`) 5 s and up to 5 more, idles as long, looks about as long again, and idles 20 s and up to 5 more. A noise or a sight it looks into, or an enemy, ends it; another blow does not.
  4. Idle again, it walks back where it stood and faces as it did (`SCHED_TROIKA_IDLE_RETURN_TO_INITIAL`, which one that has been alert runs, `0x102ae140`). A blow on the way back starts it over.
- **One that suspected the player** (`NPC_STATE_CRIMINAL_SUSPICION`) fights if it was they who struck it (`0x102adceb`).
- **An invincible one** has no damage and no conditions, so it does nothing; its `OnDamaged` fires ([damage.md](damage.md#invincible)).
- In a fight with no weapon it can use, it takes `SCHED_TROIKA_TAKE_COVER_NO_AMMO` (`0x102b88b4`), after a gun or a melee weapon it carries besides (`SWITCH_TO_RANGED`, `SWITCH_TO_MELEE`: `alternateequipment`); OpenBL's NPCs change weapons for other reasons ([melee.md](melee.md#the-second-weapon)), never for want of ammunition.

A swing at an NPC is a crime whether it lands, is blocked or is dodged: `MeleeHit` registers it (`0x10257b03`) before it asks which.

OpenBL: `NpcCombat::struck` (a fight only with one it hates) and `NpcReactions::struck` (the rest; the state is `Sheltering`), for the player's blows and shots, Blood Strike's and the beetle's knockback, and an NPC's blow on one that cannot fight. The program prints "Sweeper takes shelter (struck)", "looks about (struck)", "flees (struck)". Until 2026-12-28 any armed NPC the player struck fought at once and any unarmed one fled, whatever it was. Tests: the three cases beginning "Reactions integration: struck", "a blow makes no enemy" and "one that suspected" in `tests/test_reactions.cpp`.

*OpenBL's:*
- One that hates whoever struck it, or comes to by its `OnDamaged`, and has nothing to fight with runs and cowers, rather than taking cover.
- Rats and other animals flee a blow. Their own rules (`0x1035fe80`) were not read through. The dog goes for whoever struck it ([animals.md](animals.md#the-dog)).
- With no hidden node in reach it looks about where it stands. The original's schedule fails there; what follows was not read.
- A follower its boss strikes does nothing; what the original's does was not read.
- An armed NPC another NPC strikes fights back whatever it felt ([followers.md](followers.md#their-relationships)).
- One held up on its way for a second (3 s on the way back) goes on from where it is.

## Noises

What NPCs hear is in [perception.md](perception.md#noises); what they do about it is `CAI_BaseNPCTroika`'s alert state. Read from `vampire.dll`: the heard sounds sorted by class (`0x102b38c0`), the conditions (`0x102b1cd0`), `ShouldInvestigate` (`0x102b3270`), the ideal state (`0x102ad660`), the alert state's schedule (`0x102b9060`, and by alert level `0x102b8980`), the look-around chance (`0x102af7f4`), and the schedules themselves, which the DLL keeps as text (`SCHED_TROIKA_ALERT_TURN_TO_SOUND` at `0x105ffd78` and its neighbours). Code: `game::NpcReactions` (`hear`), `sim::noise_class`, `sim::investigate_mode_allows`.

**Classes.** Every noise is made with a class (`CSoundEnt`'s `SOUND_` flags), and an NPC's hearing keeps the best noise of each class it heard this think, each setting its condition: `COND_HEAR_COMBAT` (1: guns), `COND_HEAR_WORLD` (2: physics, doors, bottles), `COND_HEAR_PLAYER` (4: the player's footsteps, jumps and landings), `COND_HEAR_DANGER` (8: feeding on someone, an NPC hurt or fleeing), `COND_HEAR_BULLET_IMPACT` (0x10: bullets and melee hitting the world), `COND_HEAR_PHYSICS_DANGER` (0x400), `COND_HEAR_FLINCH` (0x800). The classes are read off the original's emitters (the calls into `0x101bac90`); explosions OpenBL counts as combat (`sim::noise_class`).

**Whose noise it looks into** (`0x102b1cd0`, `0x102b3270`). A danger is always looked into (`COND_INVESTIGATE_SOUND`). For the rest the NPC's `investigate_mode` decides, `investigate_mode_combat` for combat sounds and impacts: 0 never; 1 a player it hates (`player_reaction` `D_HT`); 2 a player it is not neutral to; 3 any player; 4 anyone it hates; 5 anyone it is not neutral to; 6 anyone; over 6 nothing ("bad investigate mode"). The shipped NPCs are mostly 4 (1696; 57 are 3, 10 are 6, 89 never), so a pedestrian's footsteps are nobody's business until it hates the player, while the Santa Monica cop's `investigate_mode_combat` 6 sends it to any gunshot. OpenBL counts other NPCs' and the world's noises neutral (NPCs have no relationships among themselves here). Also not looked into: anything while the NPC's ignore timer runs (two seconds after a combat sound sent it, `SCHED_TROIKA_IGNORE_SOUNDS_FOR_A_WHILE`), and further noises of a maker it is already looking into (the original's ignored entity, `m_hIgnore...` at `0x647c`), so one burst of footsteps is one reaction. `no_alert_state` keeps the NPC out of the alert state altogether: it hears nothing.

A noise counts for the think it is heard in: one that reaches an NPC talked to, held by a power, fed on or in a script is not acted on once it is free again (until 2026-12-28 OpenBL kept it, and the one fed on turned to the sound of the feed after it). Nor does one already on its way to a noise go on: a talk and a `scripted_sequence` are schedules of their own, which take the place of the one it was at (`NpcReactions::set_taken`). Until 2026-12-31 only a scene's actors and those looking around were let go so: Prelude II's security guard (`bp_chase_1`), who had heard the player's steps, walked up to them through the talk with him and on through the script that has him cower in his corner.

**The alert level** (`m_eAlertLevel`, 0 to 3, `0x102b8980`): each noise of the player's or a danger it looks into raises it one, and the level says how far it goes:

- 0 → 1, `ALERT_TURN_TO_SOUND`: it stops, looks at the noise, after 0.1–0.5 s says its `Target_Suspect` line, and 0.1–1.5 s later is done;
- 1 → 2, `ALERT_STEP_TOWARDS_SOUND`: the same look and line, then it walks towards the noise for two seconds (`TASK_WALK_PATH_TIMED 2`), and `ALERT_LOOK_AROUND`: the aggressive look-around fidget (`ACT_ALERT_FIDGET_AGRO_LOOKAROUND`; the shipped citizens lack it and OpenBL turns their idle about instead) for five seconds, its `Suspect_Giveup` line, up to a second's idle, and the walk back to where it stood (within 5 units), facing as it did;
- 2 → 3, `INVESTIGATE_SOUND`: the same, but it walks all the way (within 20 units of the noise) before the look-around and the walk back.

A combat sound or an impact makes it heightened at once (`0x102b9209`), ignores other sounds for two seconds, and sends it at a run with a flinch first (`INVESTIGATE_SOUND_FLINCH`: `ACT_COWER_INTO`, then the investigation); a world sound sends it all the way too, the level as it was. `full_investigate` starts heightened. The level never falls: it is reset with the NPC's spawn, so an NPC that has heard the player three times walks over to every noise after (the original's `debug_heightened_alert_expire_time`, 40 s, is the *player's* cop alert, below). OpenBL's levels last the map, unsaved. Held up on the way (the player standing where the noise was, a wall) the NPC counts itself arrived once it has got no nearer for most of a second.

**Looking around** (`allow_alert_lookaround`, 1222 NPCs; `0x102af7f4`): an idle NPC may look about where it stands, `ALERT_LOOK_AROUND_NI` (`ACT_ALERT_FIDGET_LOOKAROUND` 3–6 s, then up to 2 s idle). It is no noise's doing: the idle schedule rolls for it each time it is picked, every 5 s, with a chance of min(30, 5 × (enemy sightings + 2)) percent, 10 for an NPC that has met no enemy (`m_iEnemySightings`, not `npc_perception`). `game::NpcBodies` rolls it ([ANIMATION.md](../ANIMATION.md#stances-outside-conversations)); a model without the fidget stays as it stands.

An NPC the reactions are turning or moving to a noise is left alone by `NpcCombat`'s own turn to the player's noises (`NpcCombat::set_handled`), so a hater that hears the player comes looking and fights on sight. Not built: the sound's source seen (`COND_SEE_SOUND_SOURCE`), the hunt (`SCHED_TROIKA_HUNT_*`, an enemy lost), `INVESTIGATE_OTHER_SOUND` (an NPC flag's variant), the flinch expression.

## An unknown seen

An NPC that sees the player far off does not know them for an enemy yet: it has seen *something*. Read from `vampire.dll`: `QuerySeeEntity` (`0x102b4760`), `OnSeeEntity` (`0x102b3e00`), `CAI_BaseNPC::OnLooked` (`0x1026a2c0`), the conditions (`0x102b15c0`), the unknown's timer (`0x1028e360`), the schedule choice (`0x102b8a60`) and the schedules' text (`SCHED_TROIKA_INVESTIGATE_UNKNOWN` at `0x105fd948` and its neighbours). Code: `sim::Perception` (`Awareness::unknown`), `game::NpcReactions::see_unknowns`.

**Which sighting is one.** The player seen beyond 70% of the NPC's seek distance, as stealth leaves it ([perception.md](perception.md#eyes-and-ears): the green and orange readings of the sneak HUD's orb), by an NPC whose `investigate_mode` looks into the player (the modes above; `ShouldInvestigate`, `0x102b3270`). Not in a fight whose enemy is in clear sight, nor for five seconds after the player struck it: then it sees as far as it looks. Nearly every enemy placed in the game's maps has mode 4 and hates the player (499 NPCs; of the other haters 47 have mode 3, 9 have 6, 6 have 1, and 38 have 0 and never look into anything), so this is how most of them first meet the player. What it sees so is its *best unknown* (`m_hBestSeeUnknown`, +0x6088), and its look passes that one by (`OnLooked` skips it, `0x1026a362`): no enemy, no fight. Within 70% the player is seen for what they are, as before.

**A new one.** The first time, `OnUnknownVisionPlayer` fires, the player its activator (`0x102b3efd`; `sm_warehouse_1`'s office thug raises his fellows' sight and hearing with it), and a timer of 5 to 10 seconds starts (`m_flSeeUnknownRunTimer`). An unknown is lost a second and a half after it was last seen; the same one seen again counts one more sighting (`m_iSeeUnknownRepeatSightings`) and fires nothing.

**What it does** (`0x102b1623`). At each new sighting it rolls once: with a chance of 50 in a hundred, 20 less for each sighting before (30, 10, then never), it lets the unknown be; with `full_investigate` it never does.

- Let be (`INVESTIGATE_UNKNOWN_IGNORE`): it stops, looks at it, says its `Target_Suspect` line after up to half a second, and up to a second and a half later goes on as it was. The player still counts as unseen while they stay in the far band. If they come nearer at more than 20 units a second once the timer is past, it looks into them after all (`COND_UNKNOWN_ADVANCING`, `0x102b174a`).
- Looked into (`INVESTIGATE_UNKNOWN`, then `INVESTIGATE_UNKNOWN_OTHER`): the same stop, look and line, then it walks to where the unknown stands, to where it stands now as long as it sees it. Lost, it walks on to where it last saw it (`INVESTIGATE_UNKNOWN_LOST`), looks about for five seconds, says its `Suspect_Giveup` line and walks back to where it stood (`INVESTIGATE_UNKNOWN_RETURN`), as after a noise. Seen again meanwhile, it sets off again.

Whichever it does, the walk brings it within 70% if the player stays in view, and then the fight starts ([melee.md](melee.md)).

OpenBL's: it is the player only (the original has unknowns among NPCs too, which it may attack unseen, `ATTACK_UNKNOWN`); the creatures with fights of their own (zombies, the werewolf, Andrei's creations, Ming Xiao, rats) and NPCs with `no_alert_state` see as before; the counts and timers last the map, unsaved; the original's three flags that keep an NPC from investigating at all (`0x4000080` of its flags, +0x6435) are not read. Until 2026-12-25 OpenBL had every NPC fight at once from as far as it could see. Tests: "the player seen far off is an unknown" and "an unknown seen is let be half the first times" in `tests/test_reactions.cpp`.

## The Masquerade

A supernatural act an NPC reacts to in a `safearea` is a Masquerade violation (`0x1017f4a0`, from the NPC's schedule as it flees or attacks, `0x102aead5`, `0x102b05b9`): the player's `ChangeMasqueradeLevel 1` (its infobar message `Masquerade_Violation`), at most once every `debug_masquerade_timer` seconds (300: "so that you don't wipe yourself after a single spree"). OpenBL: `World::masquerade_violation`, from `Reactions` as it emits the flee or attack. The violation also stamps the NPC's `m_flSupernaturalWitnessedTimer` 20 s on, and with `debug_supernatural_cop_spawn` (default 0) would ask for cops as a crime does ([Cops](#cops)). The player also keeps a list of the NPCs a Nosferatu's face scared (`AddScaredNPC` `0x1017fd60`; by entity, each for `scarednpc_time` 180 s). One that only flees from the face goes on the list and is no violation; one that attacks is. Once more than `scarednpc_count` (3) are on it, the oldest costs a violation and the list is cleared (`SupernaturalScare`, `0x10169c6e`). OpenBL: `Reactions::add_scared`, `check_scared`.

**`ChangeMasqueradeLevel`** (`0x1022dea0`; the player's input `0x10341a2f` runs it once for each unit of its number, the console's `debug_change_masquerade_level` once). A step up adds one violation and shows `Masquerade_Violation`; at the fifth the game is over: `G.Story_State` becomes 666 and the level changes to `sp_masquerade_1` at `masq_landmark`. A step down takes one away if there is any and shows `Masquerade_Enforced` either way. Then `events_world` fires `OnMasqueradeLevel<N>` for the level now (1 to 5, the level as its parameter; a step up to a level outside that fires `OnMasqueradeLevel1`, a step down to 0 none) and `OnMasqueradeLevelChanged`, the player the activator. The hubs hang their hunters on the second: each hub's `OnMasqueradeLevelChanged` runs `checkMasquerade()`, which has `hunter_maker_1` to `3` spawn the hunters of levels 2 to 4 (the numbered outputs are used by the Unofficial Patch and the mods only). OpenBL: `World::masquerade_changed`, from the player's input. Until 2026-12-25 OpenBL counted the violations and showed the lines but fired neither output and had no fifth violation's ending, so no hunter ever came for a careless player. Test: "Masquerade: a step tells events_world its level" (`tests/test_sim.cpp`).

## Cops

Code: `sim::CopResponse` (`openbl/sim/cops.hpp`, `World::cops`: the modes), `game::Police` (`openbl/game/police.hpp`: what the cops do of them), the `events_world` entity (`src/sim/logic.cpp`). Tests: `tests/test_cops.cpp` (the "Police integration" cases for what the cops do). Read from `vampire.dll`: `CBasePlayer::CriminalActWitnessed` (`0x1017f2a0`), `SpawnResponseCops` (`0x1017ed00`), its think (`0x1017ec40`), the response (`0x1017ee80`), `CopsForLevel` (`0x1017ec10`), the pursuit counts (`0x1017f650`, `0x1017f6e0`) and modes (`0x1017f900`–`0x1017fa14`), the `CopGenerator` (`0x10310c10`), `events_world`'s fields and inputs (`0x105c290c`–`0x105c2c4c`), `CNPC_VCop`'s relationship (`0x10372b70`), state change (`0x10371c20`), idle choice (`0x10371ee0`) and schedules (kept as text from `0x10631d58`), the ConVars `debug_response_timer_min` (5), `_max` (7.5), `debug_cop_grace_time` (30), `debug_heightened_alert_expire_time` (40).

**The report.** An NPC fleeing or attacking a criminal act (and a cop suspecting one) reports it to the player (`CriminalActWitnessed`): nothing where the area is a combat area (`events_world`'s safe area 0; OpenBL reads worldspawn's `safearea`, which `SetSafeArea` changes), else the infobar line `Criminal_Violation` (index 5; no sound shipped) and `SpawnResponseCops(level, witness, where)`: a response due in 5 to 7.5 seconds (`debug_response_timer_min` to `_max`) with the act's level, the witness and the place, or, with one pending, its level raised if the new act's is higher. OpenBL sends the infobar line once per request or raise (the original with each witness, which its HUD filters). While hunters chase the player (their count above 0, `0x1017ed03`) no cops are asked for; the line is told all the same (*OpenBL's:* once in 7.5 s).

<a id="animals"></a>**Animals tell nobody** (*OpenBL's*, the owner's wish, 2026-12-31; [Alternative Balancing](../UI.md#alternative-balancing)). In the original a rat, a cat or a dog that flees or attacks an act of the player's reports it as a person does: their classes share the troika's `SelectSchedule` parts that report (`0x102ae920`, slot `0x6d4` of `CNPC_VAnimal`, `CNPC_VScurrying`, `CNPC_VRat` and `CNPC_VDog` too), and nothing there asks who the witness is. Vanilla has one rat that can (`hw_hub_1`, `pl_criminal_flee` 1; the others have 6 or -1). The Unofficial Patch's and the later mods' cats and dogs all can, by `pl_criminal_attack` 1 and `pl_supernatural_attack` 2. In OpenBL an animal still flees or attacks as its keys say, but no cops come of it and it is no Masquerade violation; it does not count among those a [monstrous visage](#a-monstrous-visage) has scared, nor does the HUD's dial warn of it. An animal is one of those classes or a person's class with a rat's, a cat's or a dog's model (`sim::animal`). What people see done to an animal counts as before. `Reactions::animals_tell_nobody`; test: "Animals integration: a rat, a cat or a dog flees a crime and tells nobody, and none is an innocent".

**The response** (`0x1017ee80`), when the time comes and the witness still exists: how many cops is the level less one, at least one (`CopsForLevel`), under a grace: the first act within `debug_cop_grace_time` (30 s) brings its cops and starts the grace at its level; a higher act within it brings only the difference and restarts the grace; a lower or equal one nothing. Then:

- in a **cop wait area** (`events_world`'s `copwaitarea` 1: the shops, apartments and other interiors, 24 maps; `SetCopWaitArea`), nothing is made: `events_world` fires `OnCopsOutside` with the `copwaitgrace` (`SetCopGrace`; the scripts' `world.SetCopGrace(0.0)`) as its parameter and, if that is not 0, `OnCopsComing`, once; the map's own logic brings the cops (the scripts' `spawnCopCar`, the makers), as the player comes out;
- elsewhere the `CopGenerator`, the `npc_maker` of that name (the five hubs: `sm_hub_1`, `sm_pier_1`, `hw_hub_1`, `la_hub_1`, `ch_hub_1`; a cop with `player_reaction` `D_HT 10`, never reacting itself), makes them, past its `MaxNPCCount` ("Could not find NPCMaker( CopGenerator )" otherwise), and the player's last position is given them.

**Where they appear** (`0x10310d70`): at a node of the map's graph, searched outward over the links from the one nearest the player, the nearest to them first: at least 512 units off, not past 8192, with no clear line from the player's eyes to it (mask `0x2804091`), no climbing node, room for a cop, and not one used in the last second. With none, no cop is made. OpenBL: `NavGraph::unseen_node`, `CopResponse::set_place`; *OpenBL's:* nobody may stand there, and on a map without a graph they are made where the maker stands (until 2026-12-31 they always were, in plain view at times).

**What those do** (`SCHED_VCOP_RUN_TO_SAVED`, `0x10635960`): run until they see the place, walk up to it, look about for 3 to 8 s, idle up to a second, walk to a random node within 2048 units and stop hating the player (`TASK_VCOP_STOP_HATING_PLAYER`). The player, a squadmate who sees them or a crime ends it; a noise does not. OpenBL: `NpcReactions::send`. Then they are idle, and a cop that came from a maker (`m_bCameFromSpawner`), unless it has a patrol path while the alert or a chase is on, either walks the map (`SCHED_VCOP_WANDER_PATROL`: to a random node within 4096 units, 3 to 6 s there, and again), as long as no more than three of the map's living cops are not on their way out, or goes (`SCHED_VCOP_WANDER_AND_VANISH`: the same within 2048 units, removed there if the player cannot see it). Leaving the idle state takes it off that list again. OpenBL: `game::Police::update`, `NpcReactions::wander`. Until 2026-12-31 they walked back to the maker and stood there, hating the player, for good.

**Who hates the player** (`IRelationType`, `0x10372b70`). Every cop of the map does, whatever its own relationship, while the player is *wanted*: during the pursuit, during the heightened alert, and for 30 s from when a response's cops were made or a cop that hates them last saw them (the suspect, `0x10370560`, set again by the cop's `OnSeeEntity`, `0x10371ae0`). So the cop at the corner joins his fellows' chase once he sees the player. A cop's own hatred lasts as long as its fight: "Player D_HT 10" as it goes into combat with them, "Player D_NU 10" as it leaves it (`StopHating`, `0x10372dd0`; also as it falls back to idle, alert or fleeing). As the alert starts and as it ends every cop of the map stops hating them and the suspect is forgotten (`0x103706b0`): after "Police Giving Up" the player may walk past any of them. As the first cop takes up a chase, those that suspect the player join it at once (`0x103705e0`). OpenBL: `CopResponse::wanted`, `Entity::wanted`, `NpcCombat::stop_hating`. Until 2026-12-31 a cop that had once hated the player did for good, and the others took no part.

**Giving up.** A cop hand to hand gives up like anyone, a minute after it last saw the player. One with a gun may sooner: its own wait and cover ([melee.md](melee.md#out-of-sight-out-of-reach)) end not in choosing anew but in leaving the fight (`SCHED_VCOP_WAIT_FOR_OCCLUDED_ENEMY_LOOK_DONE`, `0x106349a0`: `TASK_SUGGEST_STATE ALERT`). The wait: 1 to 3 s idle, 1 to 4 s looking about, up to a second, a step back, up to 2 s; the step back failing, 3 to 6 s looking about, up to a second, 3 s. The cover: once there. Its chase, walk and flank are the troika's.

**The pursuit mode.** Cops fighting the player (`npc_VCop`s `NpcCombat` has fighting them; the original's cops count themselves in as they take up the chase and out as they stop hating the player, `TASK_VCOP_STOP_HATING_PLAYER`, or die): the first fires `events_world`'s `OnStartCopPursuitMode` (the maps unhide their manhole pursuit triggers and backup cop timers, which spawn more cops as the player passes), the last `OnEndCopPursuitMode`, and starts the **heightened alert**: `OnStartCopAlertMode` and the infobar line `Cop_Heightened_Alert_Start` (59), and, 40 seconds later with no cop in pursuit, `OnEndCopAlertMode` and `Cop_Heightened_Alert_End` (60); a new chase meanwhile ends the alert. The hunters' pursuit is counted the same way for `npc_VHunter`s (`0x1017f7b0`, `0x1017f830`: `OnStartHunterPursuitMode` with the first, `OnEndHunterPursuitMode` with the last, and nothing more; no shipped map listens for them). `OnCopsComing`'s count is not built; the response's timers are not saved (a cop chasing the player as the game is saved hates them after a load too).

**From map to map** (`0x1017efe7`, `0x1017f170`). Cops who answered in a wait area stand outside, and cops in pursuit follow: as the player leaves, the level change carries how many wait outside, whether any are in pursuit and what is left of the heightened alert (`World::LevelChange`), and the landmark the player arrives at fires its own outputs: `OnSpawnOneCopCar` for one or two waiting, `OnSpawnTwoCopCars` for three or four, `OnSpawnNoCopCars` otherwise, then `OnCopsInPursuit` and `OnHeightenedAlert` where they hold. The hubs' landmarks park their police cars and wake their makers on these. (`OnDelaySpawnOneCopCar` and `OnDelaySpawnTwoCopCars` are in the landmark's table but nothing in `vampire.dll` fires them.) Until 2026-12-25 OpenBL fired none of them: a crime inside a shop cost nothing once the player walked out. Test: "Cops integration: the cops left waiting outside" (`tests/test_cops.cpp`).

**`events_world`** (one a map, targetname `world`): keys `copwaitarea`, `copwaitgrace`, `nosferatu_tolerrant`, `nofrenzyarea`, the wetness fades; inputs `SetSafeArea` (0 combat, 1 safe, 2 elysium; [areas.md](areas.md)), `SetCopWaitArea`, `SetCopGrace`, `SetNosferatuTolerant`, `SetNoFrenzyArea`, `FadeGlobalWetness` ([below](#wetness)), and `AIEnable`, `HideCutsceneInterferingEntities`, `UnhideCutsceneInterferingEntities`, which OpenBL takes and leaves. `PlayEndCredits <file>` plays the end credits ([UI.md](../UI.md#the-credits)). As the music's mood changes (the setter at `0x10228e80`: 1 normal, 2 combat, 3 alert) it fires the new mood's `OnNormalMusicStart`, `OnCombatMusicStart` or `OnAlertMusicStart`, then the old one's `OnNormalMusicEnd`, `OnCombatMusicEnd` or `OnAlertMusicEnd` (`SoundSchemes::update`; the two for the normal mood were not fired until 2026-12-25). The Masquerade's outputs are [above](#the-masquerade).

### Wetness

How wet the world is, 0 (dry) to 1, drives the street materials' `GlobalWetness` proxy, which writes it times its `scale` into `$envmaptint`, so wet streets shine (code: `sim::World::wetness`; test: "FadeGlobalWetness fades the world's wetness" in `tests/test_sim.cpp`).

- **The server** (`vampire.dll`'s `CWorld`) keeps the target: worldspawn's `wetness_fadetarget` (`+0x518`), and its fade times `wetness_fadein` (`+0x51c`, 5 seconds unless given) and `wetness_fadeout` (`+0x520`, 10). All three are networked. `events_world`'s `FadeGlobalWetness` (`0x1023e1c0`) clamps its parameter to 0..1 and sets the target (`0x1023b5b0`, on the world entity).
- **The client** (`client.dll`'s `C_World`) starts dry, then each frame (`0x100ca750`) moves its wetness toward the target by the frame's time over `wetness_fadein` while it is below the target, or over `wetness_fadeout` while it is above. The rate is 1/fade a second, so the fades are whole-way times. Only the proxy reads it (`0x100ee980`: the wetness times `scale`, clamped to 0..1).
- **The maps.** `sm_hub_1` (fades of 10 and 20 seconds) starts dry. Its `rain_on_timer` fires 180 to 300 seconds in. It turns the rain emitters' rate up (`SetRateScale 1`, ramped over their `ramp_time` of 10 s: [PARTICLES.md](../PARTICLES.md#scripted-effects)), plays the rain sounds, and 10 seconds later sends `FadeGlobalWetness 1`. Its `rain_off_timer` (180 to 500 s) reverses all of this.
- **Not copied.** The client's `OnDataChanged` (`0x100ca800`) sets the wetness to the integer at `+0x430`, read as a float. This is apparently the area type (`safearea`), so it is about 0 whenever the world entity's networked state changes, a `FadeGlobalWetness` included. In the original the fade in starts from dry anyway. The fade out never runs: the streets dry at once, 10 seconds after the rain stops. *OpenBL's:* the wetness fades both ways from where it is.
- **Saved** with the world (`wetness`: where the fade started, its target, and when).

## Humanity

A kill by the player's hand, by any means (a blow, a shot, a stealth kill, a feed that drains the victim; `World::hurt_npc` with the player the attacker), is the criminal act of 4 above, and an innocent victim costs Humanity (`CBasePlayer::Event_KilledOther`, `0x1017fb30`). **Innocent** (`CBaseCombatCharacter::IsInnocent`, `0x1033d580`; `sim::innocent`): the template's `AlwaysInnocent` says so outright; otherwise the template must be none of `NeverInnocent` (the Igor mafia, Ventrue security, Lu Fang's men, the Ash sewers' and a few more), `Kindred`, `Supernatural` or `Boss`, the NPC must be no animal (`CNPC_VAnimal`, whose constructor, `0x1035eba0`, sets the pointer asked for, `+0xac`: the rats and other scurriers, the dogs and the zombies) and never have hated the player (the character flag `Was_Hateful`; OpenBL asks whether it hates them now or is alert, or, a cop, has fought them: its key `was_hateful`), and the map's `safearea` must be 1 or 2: in combat areas no one is innocent. *OpenBL's* (Alternative Balancing, 2026-12-31): an animal is never an innocent, whatever its template says. The Unofficial Patch marks `NPCGeneric` `AlwaysInnocent`, the template of a few rats (`hw_warrens_4`, `la_malkavian_1` and `la_malkavian_3` in vanilla's maps, `bp_nos_lair_1` in Prelude II), so with it and the mods built on it each of those cost a point; in vanilla no animal does. An NPC whose `stattemplate` is in no table has the flags of `clandoc000.txt`'s `Clear`, none set: at its spawn the original leaves it on the template it began with when the name is not found (`0x10298d93`, `0x10206c30`), which is taken to be the first, `Clear` (not read further). The maps have three such names: `BeachhouseThugDennis` (Dennis in `sm_beachhouse_1`; the table has `BeachhouseDennis`), `HunterHuntingAshCrossbow` and `HeadRunners`. OpenBL took `NPCGeneric` until 2026-12-31, so with the Unofficial Patch killing Dennis cost a point though he was fighting the player (the owner's report). The cost (`0x1022d9d0`): Humanity moves one point towards 3, two with the `Fx_Humanity_Mods_Doubled` effect, never below 3 by this, with `Humanity_Loss`; a player already at 3 or under loses nothing more. Scripts' `HumanityAdd` (`InputHumanityAdd`, `0x1022dc30`; `sim::humanity_add`) applies the same doubling, holds the stat within 0 and its Max (10) and tells `Humanity_Loss` or `Humanity_Gain`.

## Schedules from scripts

Three inputs put an NPC on an AI schedule at once (`World::change_schedule`, taken by the program): **`FleeAndDie`** (`0x1029f210`), **`Faint`** (`0x1029f250`) and **`ChangeSchedule`** with a schedule's name (`0x102c33f0`; an empty name or one starting with `-` does nothing). The shipped maps send `Faint` (Doris in `sm_diner_1`; `shu.Faint()` in Chinatown's script) and neither of the others; Bloodlines Prelude II sends those, Prelude I `Faint`. Built (`NpcReactions::schedule`, else `DisciplineVictims::schedule`; any other name is logged):

- `SCHED_TROIKA_KNOCKOUT` (`Faint`'s): [the knockout](#the-knockout).

- `SCHED_TROIKA_FLEE_AND_DIE`: it runs from the player as below, and at the end of the run, if the world stands between its eyes and the player's (`TASK_DIE_IF_PLAYER_CANT_SEE`, `0x102a3198`), it is gone. Else it waits half a second and runs again. Nothing interrupts it.
- `SCHED_TROIKA_FLEE_AND_COWER`: the fleeing [above](#what-they-do).
- `SCHED_VCOP_WANDER_AND_VANISH`: it walks to a random node within 2048 units and is gone if unseen there, else it stands 3 to 6 seconds and is let go.
- The disciplines' own (`SCHED_TROIKA_SWAT_INSECTS`, `SCHED_TROIKA_D_SUICIDE`, ...; [disciplines.md](disciplines.md)).
- `SCHED_TROIKA_MESMERIZED`: the daze a feed leaves its victim in ([feeding.md](feeding.md#the-daze)).

`SetInvestigateMode` and `SetInvestigateModeCombat` (`0x102c2ab0`, `0x102c2b20`) set an NPC's `investigate_mode` and `investigate_mode_combat` from a whole number 0 to 6; anything else is refused with the original's "SetInvestigateMode requires integer from 0 to 6".

**What an NPC tells the map**, itself the activator unless said (each was read at its firing site; none of these fired in OpenBL until 2026-12-25):

- `OnHearWorld`, `OnHearPlayer`, `OnHearCombat` (`CAI_BaseNPC::OnListened`, `0x1026a6be`): each time it listens, one for each kind it heard: a world noise, the player, and a combat noise, a bullet's impact or danger. Doris cowers on the third, the Giovanni guards challenge on the second (`src/sim/perception.cpp`).
- `OnLostPlayerLOS` then `OnLostEnemyLOS` (`0x10270c15`), as it loses sight of an enemy it had in sight, the first only when that is the player; `OnLostPlayer` or `OnLostEnemy` (`0x1027a0bf`), one of the two, as it gives the enemy up (`src/game/npc_combat.cpp`).
- `OnStateFleeing` (`OnStateChange`, `0x102ae140`), as it starts to flee; the activator is what it flees from (`NpcReactions::begin`).
- `OnIncapacitatedStart`, as a discipline or a schedule makes it oblivious (`TASK_MAKE_OBLIVIOUS` with 1, `0x102a72e3`: every discipline's victim schedule, Mesmerize, the knockout). `OnIncapacitatedEnd` is the same task with 0, which no schedule of the original runs; OpenBL fires it as the NPC comes round, which is what the maps that connect it wait for ([ORIGINAL_ISSUES.md](../ORIGINAL_ISSUES.md)). A scripted sequence's own oblivion fires neither.

- `OnUnknownVisionPlayer` (`0x102b3efd`), the first time it sees the player far off without making them out ([above](#an-unknown-seen)).

`AllowOpenDoors` (`0x102c3540`) with 0 takes from an NPC's capabilities the three a door asks for (`0xd00`: using things, doors that open by themselves, doors it opens; the door's test, `0x1027f550`), and with 1 gives them back: no door opens for it meanwhile, so a way through a shut one is no way (`Door::open_for`; Nadia in the Giovanni crypts, `sp_giovanni_4`). `SetFallToGround` (`0x102c3470`) sets or clears the NPC flag `DONT_FALL_TO_GROUND`, whose one reader (`0x10293311`) calls a function that does nothing (`0x102bfdf0`): OpenBL takes the input and does nothing either (`sp_soc_4` sends it to Bach).

`SetMovementMultiplier` (`0x102c3580`) scales an NPC's animations and the ground they cover: below 0 is 1 again, 0 a thousandth. `StayEntrenched` (`0x102c2bd0`) sets its `stay_entrenched`. `SpawnTempParticle` (`0x1008d8b0`) plays a `params_particle`'s effect on any entity once. Tests: "FleeAndDie and ChangeSchedule", "Faint knocks an NPC out", "AllowOpenDoors" and "SetMovementMultiplier" in `tests/test_reactions.cpp`.

### The knockout

`SCHED_TROIKA_KNOCKOUT` (schedule 250), read from its text and its tasks (`CAI_BaseNPCTroika`'s task switches: `TASK_KNOCKOUT` `0x102a3339` and `0x102ab465`, `TASK_UNKNOCKOUT` `0x102a3364` and `0x102ab045`, `TASK_SLEEP_BOUNDING_BOX` `0x102a70e6`). Nothing interrupts it.

1. `TASK_MAKE_OBLIVIOUS` and `TASK_STOP_MOVING`: it is oblivious (`OnIncapacitatedStart` fires).
2. `TASK_KNOCKOUT`: the NPC flags `SLEEPING`, `NO_DIALOG`, `DONT_INVESTIGATE` and `ONE_HIT_KILL` go on (`0x440a0000`), and it plays `ACT_SLEEP_FALL_INTO` to its end.
3. `TASK_SLEEP_BOUNDING_BOX 1`, then `ACT_SLEEP_IDLE` for 60 seconds and up to 120 more (`TASK_WAIT 60`, `TASK_WAIT_RANDOM 120`), then `TASK_SLEEP_BOUNDING_BOX 0`. The task swaps the box blows are tested against for one 60 by 60 by 80 and back.
4. `TASK_UNKNOCKOUT`: `ACT_SLEEP_GETUP`, then `ACT_DISORIENTED`, and at its end the four flags go off.

While `ONE_HIT_KILL` is on, any blow that leaves it alive kills it (`OnTakeDamage_Alive`, `0x102bee93`), as the striker's kill. `SLEEPING` is also read by others finding their way and tracing past it (`0x1029afc0`, `0x1029b180`, `0x10340650`, `0x10181c39`, `0x10294070`, `0x103e1080`; not followed).

Code: a chain of `game::DisciplineVictims` (way in, loop of its own length, way out, the disoriented end), `sim::Npc::one_hit_kill`, `World::hurt_npc`. *OpenBL's:* the oblivion ends as the daze starts, not after it (the chains' rule; the one-blow death holds to the daze's end); the box is not swapped (OpenBL tests blows against the body's own boxes); a save made meanwhile loads with the NPC up (chains are not saved).

**The NPC flags**, as `vampire.dll` names them (the name table read at `0x1030cbd5` to `0x1030d0e9`; the first word at NPC `+0x14b8`, the second at `+0x14bc`):

| Bit | First word | Second word |
| --- | --- | --- |
| `0x1` | `D_IS_BUSY` | `SLEEP_BOUNDING_BOX` |
| `0x2` | `DO_STARTLED` | `FINISH_SPECIAL_NAV` |
| `0x4` | `AT_CROSSWALK` | `SCHEDULE_CHANGED` |
| `0x8` | `PRESERVE_PATH` | `INTERESTING_LOST` |
| `0x10` | `FINDING_BODY` | `TASKS_FACE_ENEMY` |
| `0x20` | `CARRYING_BODY` | `TASKS_FACE_TARGET` |
| `0x40` | `NAV_IGNORE_NPC` | `IGNORE_SQUAD_SEE_ENEMY` |
| `0x80` | `IN_FLEE_SCHED` | `NO_UNKNOWN_ATTACK` |
| `0x100` | `INITIAL_FLEE` | `COVER_VS_MELEE_MODE` |
| `0x200` | `COWER_PATH` | `IGNORE_DOOR_FAILURE` |
| `0x400` | `COWERING` | `MOVE_FACE_ENEMY` |
| `0x800` | `DODGING` | `DISALLOW_TGT_DISCIPLINE` |
| `0x1000` | `MADE_HUNT_PATH` | `MADE_OBLIVIOUS` |
| `0x2000` | `AT_COVER_HINT` | `SQUAD_NEW_ENEMY` |
| `0x4000` | `ANIM_MOVEMENT` | `DONT_FALL_TO_GROUND` |
| `0x8000` | `DONE_EXTRAPOLATING` | `DISABLE_BURST_FIRE` |
| `0x10000` | `FORCE_RELAXED_ANIMS` | `D_CALM` |
| `0x20000` | `SLEEPING` | `D_INSANE` |
| `0x40000` | `BOTCHED_ATTACK` | `D_POSSESSED` |
| `0x80000` | `NO_DIALOG` | `D_MILDLY_CRAZY` |
| `0x100000` | `SKIPPED_SOUND` | `D_FOLLOW` |
| `0x200000` | `LOOKED_AT_UNKNOWN` | `D_NIGHTMARE` |
| `0x400000` | `IGNORE_UNKNOWN` | |
| `0x800000` | `ATTACK_UNKNOWN` | |
| `0x1000000` | `MADE_INITIAL_RESPONSE` | |
| `0x2000000` | `FINISHED_IGNORE_UNKNOWN` | |
| `0x4000000` | `DONT_INVESTIGATE` | |
| `0x8000000` | `PLAYING_FACE_ANIM` | |
| `0x10000000` | `FORCED_OCCLUDE` | |
| `0x20000000` | `INTERESTING_INTO` | |
| `0x40000000` | `ONE_HIT_KILL` | |

## Relationships

`player_reaction` (`D_HT 5`: hate at priority 5; `D_NU 0` neutral; Source's `D_ER`, `D_HT`, `D_FR`, `D_LI`, `D_NU` are 0–4) is what an NPC thinks of the player, which `NpcCombat` reads for who fights on sight. The input `SetRelationship` (`OnDamaged` and `OnGrappleBegin` outputs use it: `Yukie,SetRelationship,player D_HT 5`) sets it; OpenBL keeps it as the entity's `player_reaction` when the target is `player`, and for another NPC's name keeps whether it hates (`D_HT`) each NPC of that name there is then (`sim::Npc::hates`, saved): it fights them on sight (`game::NpcCombat`), as Yukie and Zygaena do, the parking garage's gang and Tong, and Ash's hunters. <a id="fear"></a>**Fear** (`D_FR`): an NPC that fears someone has them for an enemy as one that hates does (`BestEnemy`, `0x102743c0`, takes either), and what it does about one it sees is to make its sound of fear and run (`SelectSchedule`, `0x102afd0f` and the base's `0x1028a703`: schedule 0x1b, `SCHED_RUN_FROM_ENEMY`). Vanilla's Tawni fears the player from the start, others once they are struck or by a script (the Chinatown dolls, Arthur, Chunk). OpenBL (`NpcReactions::fear`, 2026-12-31; before, one that feared the player stood there) does so for fear of the player: free, and with the player in sight, it flees and cowers. *OpenBL's:* by the flight and the cowering of any frightened NPC, that schedule's tasks not having been found; it does not get up while it still sees the player; an armed one does the same; rats keep to their own ways. Test: "Reactions integration: a talk or a script ends the way to a noise, and one that fears the player runs at their sight". *OpenBL's:* fear of other NPCs and priorities between NPCs are not kept. `default_disposition` is the mood ([ANIMATION.md](../ANIMATION.md#faces)), not the relationship.
