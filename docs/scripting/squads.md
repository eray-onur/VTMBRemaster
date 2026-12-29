# Squads

NPCs that share a `squadname` fight as one. A squad shares one memory of its enemies, as `vampire.dll`'s `CAI_Squad` does: where an enemy was last seen, and when, belong to the squad, whoever saw them. When one member sees the player, the rest come. OpenBL builds this in `sim::Squads` (`openbl/sim/squads.hpp`), which `World` owns. The human fighters and runners (`game::NpcCombat`), the second Tzimisce creation (`game::TzimisceHeadClaw`), the zombies and the unseen cameras (`sim::NpcCamera`) read and write it.

## Who is in one

Across the shipped maps, 944 entities name a squad. Most of them are:

- 393 `npc_VHumanCombatant` (the Chinatown temple and Lotus Blossom, the Hollywood hub, Bradbury, the Ash sewer).
- 153 `npc_maker` and 114 `npc_maker_zombie`. A maker gives what it makes its own keyvalues, `squadname` among them, so what it makes joins the maker's squad. Its `NPCSquadname` is never read.
- 84 `npc_VCamera` and 5 `npc_VCameraSecurity`.
- 45 `npc_VZombie`, 44 `npc_VGhoulCroucher`, 18 `npc_VSabbatGunman` and 16 `npc_VVampire`.
- In the Hollywood warrens, the Tzimisce creations with the runners:
  - `hw_warrens_3`: the second creation in `tz` and `tz4`, with runners.
  - `hw_warrens_4`: the second creation in `tz4`, with runners. The first creations in `final_squad` (with two flesh piles), `tz3` (with a runner) and `tz5`.
  - `la_bradbury_2`: a second creation in `fatguysteam`.

### Joining

- **When made.** `ReadyNPC` puts an NPC in its `squadname`'s squad and makes the squad if there is none. Only classes whose `Spawn` adds `bits_CAP_SQUAD` (0x4000000) join:
  - `CNPC_VHuman`'s `Spawn` (`0x10384690`) adds the flag for every class built on it.
  - The animals, the cameras, the dogs, Ming Xiao and his tentacle, the second Tzimisce creation, the runners and the zombies add it themselves.
  - **Never join:** the pedestrians (`npc_VPedestrian`, `npc_VDialogPedestrian`), the first Tzimisce creation (`npc_VTzimisce`), werewolves, `CNPC_VGuard1`, hunters, rats, bat swarms, frenzy shadows, molemen, the Sheriff's swarm and the bosses' base. So the first creations in `hw_warrens_4`'s `final_squad`, `tz3` and `tz5` each fight alone.
  - `sim::squad_class` lists the joining classes.
- **Names** match without case. A squad keeps the name it was made with.
- **16 listed.** A squad lists 16 members. The 17th to join takes the last listed place ("Error!! Squad %s is too big!!! Replacing last member"). The member it replaces stays in the squad and keeps sharing its memory, but is no longer listed, so `logic_squad_condition` does not ask it. Three shipped squads are bigger: `ch_fulab_1`'s `guards` (19), `ch_zhaos_1`'s `tong_squad` (17) and `sp_giovanni_4`'s `squad_zombie` (31).
- **`TweakParam`** `SQUAD <name>` (`ProcessTweakParam`, `0x1029aa10`; the key at `0x1029a930`) takes an NPC out of its squad and puts it in the one named, of any class. Its text is cut at spaces and commas; a text with fewer than two words is refused with the original's error.
- **Leaving.** A member leaves its squad at its death (`0x10265d5c`). OpenBL also drops one that is removed.
- **Followers** may not be in squads. `SetFollowerBoss` on an NPC in a squad is refused (`0x102c4580`) with the original's warning: "%s - Followers can not be in squads.  This functionality not implemented."

## What a squad shares

- **One enemy memory.** A member's `GetEnemies` (vt+0x874, `0x10273e10`) returns the memory at +0x5d88. For a squad member that is the squad's own memory (`CAI_Squad` +8). `BestEnemy` picks from that memory, so a member takes for its enemy anyone a squadmate saw that it hates, however far off it stands.
  - A sighting moves where an enemy is known to be only when it is 12 units or more away from the last place. When the enemy was last seen is updated with every sighting.
  - For 2.5 s after a sighting, the memory follows where the enemy truly is (`AI_DEF_FREE_KNOWLEDGE_DURATION`).
  - An enemy unseen for 60 s is forgotten (`AI_DEF_ENEMY_DISCARD_TIME`), and so is a dead one.
- **Cut off.** A member cut off from its squad (`m_iSquadDisconnected`, +0x5bb0, above 0) has no squad and an empty memory. The count goes up at `0x1026d050` and down at `0x1026d0c0`, so each cut needs its own reconnect. What cuts a member off:
  - Mesmerize and Forgetful Mind: `TASK_DISCONNECT_FROM_SQUAD`, `0x102a5370`.
  - Possession: the hit's `DoPossession`, `0x102c5200`.
  - Berserk and Bedlam: the hit's `DoFrenzy`, `0x102c5310` (the NPC hates the player, `D_LI 99` turned round, and frenzies).
  - In those cases the hit's end reconnects it (`0x101def94`, on flag 0x800000).
  - Being made [oblivious](#oblivious), until it is no longer.
  - The Sheriff's ManBat (`npc_VManBat`, `la_ventruetower_3`) once cuts its minions off (`0x1038fc80`, below).
- **A squadmate is never an enemy.** `UpdateEnemyMemory` (`0x102709c0`) refuses an entity in the NPC's own squad. OpenBL's `NpcCombat` never takes a squadmate for a foe, and the Dominate and Presence target rules count one as a friend (`sim::discipline_targets`).
- **`COND_SQUAD_SEE_ENEMY`** (0x31; set at `0x102b2787`, in `0x102b2730`): the NPC is in a squad and has an enemy, and the squad's memory saw that enemy within the last 0.2 s.
  - Schedules use it to break off a lone search: the troika's `_CHASE_ENEMY_LKP` and `_MELEE_ADVANCE_NR_LKP` interrupts.
  - The occluded choice (`0x102b8320`) then takes `SCHED_TROIKA_CHASE_ENEMY_SQUAD`. That is a run straight at the enemy (`TASK_GET_PATH_TO_ENEMY`, `TASK_RUN_PATH`, relaxed animations).
- **A new enemy passed on** (`CAI_Squad::SquadNewEnemy`, `0x103161a0`). Each member still in the squad that has another enemy (or none), does not see its own, and uses the squad's memory is given the enemy and `COND_NEW_ENEMY`.
  - For NPCs on the plain base, the ideal-state choice (`0x1026f590`, vt+0x730) passes it on.
  - The troika NPCs override that slot (`0x102ad340`), which passes nothing on. Their combat `SelectSchedule` (`0x102ae920`) passes it on only when NPC flag 0x2000 of +0x14bc is set.
  - Since the shared memory already gives every member the enemy through `BestEnemy`, OpenBL builds the memory and not the passing-on (below).

## How OpenBL builds it

Squads follow [decision 7 of the architecture](../ARCHITECTURE.md): the result does not depend on thread scheduling or on the order NPCs update in.

- **Read-only during updates.** While the NPCs update, a squad's memory is only read, as it stood when the world's step began.
- **Own report slot.** What an NPC sees, it writes into a report slot that belongs to it alone (`Squads::report_seen`).
- **Merge between steps.** At the start of each `World::advance`, `Squads::advance` does the following, in id order:
  - NPCs met for the first time join their squads.
  - The dead and the removed leave.
  - The reports are merged into the memories.
  - The memories are refreshed: the 2.5 s of true positions, and the 60 s and death discards.
  - The enemies new to a squad's memory are kept as that step's news (`Squads::news`), for `SquadNewEnemy`.

  No NPC's update writes what another's reads.
- **One step behind.** A member learns of a squadmate's sighting at the next step, 1/60 s later. That is well inside the original's own think intervals.

What each controller does with it:

- **Human fighters and runners** (`game::NpcCombat`):
  - The player, or an NPC it hates, is a foe candidate once its squad remembers them, however far off.
  - It reports what it sees.
  - Not seeing its foe, it takes the squad's newer news of where they are.
  - While its squad sees them, a lone search is cut short: a fighter hand to hand runs at them, and a gunman chooses anew by its squad's variants ([melee](melee.md#out-of-sight-out-of-reach)). *OpenBL's:* for a gunman's choice its squad sees them only by a squadmate's sighting, not its own (`Squads::others_see`).
  - Once it has given up a hunt, only news newer than that brings it back.
- **The second Tzimisce creation** (`game::TzimisceHeadClaw`):
  - It reports what it sees and where the player is when they strike it.
  - Its squad's news makes the player its new enemy ("learns of the player from its squad").
  - `COND_SQUAD_SEE_ENEMY` interrupts its idle, alert, last-known-place chase and waits.
  - Its occluded choice takes `ChaseSquad` (`SCHED_TROIKA_CHASE_ENEMY_SQUAD`: tolerance 24, a run at the player; failing, `ChaseFailed`).
- **Ghoul crouchers** (`sim::advance_ghoul_crouchers`, [ghoul_crouchers.md](ghoul_crouchers.md#waking)): an enemy new to its squad's memory disturbs an undisturbed croucher of that squad (`SquadNewEnemy`). Undisturbed, it reports nothing: it senses nothing.
- **Zombies:** a hating zombie takes the player for its enemy when its squad remembers them, reports what it sees, and reports a strike.
- **Unseen cameras** (`sim::NpcCamera`, [cameras](cameras.md)): a hating camera takes the player for its enemy when it sees them or its squad remembers them, fires `OnFoundPlayer`, and reports what it sees. Cameras join their squads with the NPCs, in id order. An `npc_VCameraSecurity` sees through its security camera, once that has spotted the player ([cameras](cameras.md#its-unseen-camera)).
- **Not in squads:** the first creation, `game::Tzimisce` (its class never joins).

### Entities and script

- **`logic_squad_condition`** (`CLogicSquadCondition`, `la_ventruetower_1b`'s `floor_2_vis_check`). `Test` asks whether any listed member of `squad_name` has `condition` now (`0x10135c10`). The conditions are `COND_SEE_PLAYER` and `COND_HEAR_PLAYER`, as `logic_npc_condition` reads them. It fires `OnTrue`, else `OnFalse` (`0x10135d00`). An unknown condition ("%s has invalid condition %s!") or an unknown squad ("%s was unable to find squad: %s") is reported and counts as false.
- **`SquadSeesPlayer(name)`** (Python, `0x10196f30`): 1 if an NPC within 4096 units of the player (a camera too), in the squad of that name (without case), has the player in its view cone. No line of sight is asked for (`FInViewCone`). No shipped script calls it. The original reads the squad name of every NPC near the player and would crash at one in no squad; OpenBL passes over those (*OpenBL's*).
- **Saves** keep the squads, their lists and their memories. They do not keep the cuts: whoever made a cut and is saved makes it again once the rest is loaded (`Entity::loaded`: a script holding its NPC [oblivious](#oblivious)). The game's cuts (a power's hold) go with their hits, which saves do not keep either. Until 2026-12-14 saves kept the cuts, so an NPC loaded under Mesmerize or Possession stayed out of its squad for good. A save from before squads has none, and every NPC joins at the next step as when made.

## Oblivious

An NPC can be made oblivious (`m_iIsOblivious`, +0x5bb4, a count). `MakeOblivious` (`0x1026d130`) clears its enemy (`SetEnemy(NULL)`), cuts it off from its squad and raises the count. `MakeNotOblivious` (`0x1026d160`) lowers the count (never below 0) and reconnects it. OpenBL: `sim::Npc::make_oblivious`, `make_not_oblivious` and `oblivious`; clearing the enemy is the caller's (the game's fight).

While oblivious, an NPC:

- **senses nothing.** `CAI_BaseNPC::PerformSensing` (`0x1026e55a`) leaves its senses alone, so it neither looks nor listens; what it last saw and heard stands. OpenBL: `sim::Perception` passes over it, its awareness as it was.
- **can be killed by stealth from any side.** `FindVictim` (`0x101be3fa`) asks for the deaf arc only of one that is not oblivious ([stealth kills](stealth_kills.md)).
- **says no at vt+0x92c** (`0x1028ef20`, the troika's), a test of whether it may react to the player as a Nosferatu or to the supernatural (its callers, `0x10181d17` and `0x10260059`, look at `Player_Nosferatu` and the `PLSupernaturalFlee`/`Attack` levels). OpenBL keeps those NPCs out of the reactions already: the held victims and the NPCs of uninterruptible scripts.
- **does not aim at its shoot target** (`0x102bf0a3`).

Who makes one oblivious:

- **A power's schedule.** `TASK_MAKE_OBLIVIOUS TRUE` (`0x102a72f0`) sets NPC flag `MADE_OBLIVIOUS` (0x80001000) and makes it oblivious; `FALSE` (which no schedule uses) undoes it. When its schedule changes, `OnScheduleChange` (`0x102a0a45`) clears the flag and undoes it. 35 schedules start with it: those of Trance, Mesmerize, Hysteria, Purge, the blood shot's knockback, the beetle, the Ravens, the Spectral Wolves (and their escape), the Bloodsuckers' Communion, the insects and Pestilence, Blood Boil (and its bosses'), Suicide, Vision of Death, Daze, the `_DO_*_ACTIVITY` ones, sleep, the knockout, the resist activities, and Blood Boil's on Ming Xiao and her tentacle. Not Mass Hallucination's, Berserk's, Possession's or Brainwipe's. OpenBL (`game::DisciplineVictims`): a chain's victim from its start until it is over or on to the disoriented end, a chain after another keeping the hold; the two knockbacks' victims while their recoil or flinch plays (at most 3 s, *OpenBL's*: the original's lasts until `TASK_MELEE_KNOCKBACK` ends).
- **A script that cannot be interrupted** (spawnflag 32: `m_interruptable` false, `0x101a7082`). It makes its NPC oblivious as it takes it (`PossessEntity` and the other takes, `0x101a7c41`, `0x101a916b`, `0x101a9866`), on its walk to the mark too, until it lets it go (`CineCleanup`, `0x1027d1c8`). OpenBL: `sim::ScriptedSequence`, saved with the script and held again after a load. A script whose `m_interruptable` changes while it holds its NPC makes it oblivious or not then (`0x101a8890`, from `0x10274e30`): not built, the caller not identified.
- **A grapple.** `EnterGrappleState` (`0x1026cdc0`) and the slot beside it (`0x1026cec0`) make the NPC oblivious, and nothing undoes it: no grapple's end calls `0x1026d160`. Not built ([leads](#leads-not-built)).

## TweakParam

`TweakParam` (`InputTweakParam`, `0x1029ea40`; `ProcessTweakParam`, `0x1029aa10`) cuts its text at spaces and commas: the first word a key (without case), the second its value. Fewer than two words are refused with the original's "Argument to ProcessTweakParam(%s) is in the wrong format." The maps use it 236 times: `VISION` 105, `HEARING` 91, `SQUAD` 17 and `NPCPERCEPTION` 2. The other 21 are refused: 19 empty ones (`sp_soc_1`'s guards' `OnFoundEnemy`, which carry only a Python script), `ch_temple_1`'s "1.5" and `hw_sinbin_1`'s "0.1". `hollywood.py` gives `fakeAsh` "vision 0" and "hearing 0". The keys (code: `sim::npc_tweak_param`, for the NPCs and the cameras; tests: "Perception integration: an NPC sees the player in front, ..." and the squads' in `tests/test_squads.cpp`):

- **`SQUAD`**: out of its squad and into the one named ([above](#joining)).
- **`VISION`** and **`HEARING`**: its seek distance (`m_flSeekDistBase`) and its hearing scale (`m_flHearingScalarBase`), kept in its `vision` and `hearing` keyvalues as a map sets them; -1 gives back its Inspection tables'. A negative value other than -1 is kept, with the original's complaints ("NPCs are not allowed to view their inner-selves", "Inside of your ears there are drums"). Its senses are worked out anew at its next look (`0x1028fb70`; [perception](perception.md)).
- **`NPCPERCEPTION`**: its perception (`m_iNPCPerception`, its `npc_perception`), held to 1 to 10 with the original's "invalid NPCPERCEPTION parameter (%d).  Must be between 1 and 10"; its senses likewise anew.
- **`CAPABILITIES`** and **`GOALS`**, and a key it does not know, do nothing but print a developer message in the original; OpenBL prints nothing.
- **Not built, and used by no shipped content.** OpenBL prints "TweakParam KEY VALUE on NAME: not built":
  - `IPGROUPS` and `HINTGROUPS`: its interesting places' and hint nodes' groups ([interesting places](interesting_places.md)).
  - `TPMOVETIMER`: how long before it may teleport to where it was going (read at `0x1029a6c1`, `0x102a1e72`, `0x102c245c`).
  - `IGNOREATTACK`: `IgnoreDetectedAttack`, read at `0x102bf563`.
  - `NOALERTSTATE`: no alert state, read wherever the alert state is chosen (`0x102a1bc8` and more).

## Differences from the original

- **No memory wipe on `TweakParam`.** In the original, `TweakParam SQUAD` gives the NPC the new squad's memory in place of its own. OpenBL's controllers keep their own memory beside the squad's, so what the NPC knew stays. In the shipped uses the NPC either sees the player at that moment or is not fighting (*OpenBL's*).
- **Squad sounds wait for nothing.** The squad's sound wait (`m_flSquadSoundWaitTime`, squad +0x60) is dead in the original. The troika's `FOkToMakeSound` (`0x102b4c10`) tests a function pointer instead of calling it, so it always says yes unless the NPC is busy. OpenBL has no wait either.
- **Slots** (`SQUAD_SLOT_ATTACK1`, `_ATTACK2`, `m_iMySquadSlot`) are registered but never read in the original, so nothing is built.

## Comfort

The victims of two hits on humans join the comfort list as the hit lands (`CBaseCombatCharacter::AddToComfortList`, `0x10323630`, from `0x101de95d`): the hits with `AddToComfort` 1, `disciplinetgt_001.txt`'s `Hit_Human` (its schedule `SCHED_TROIKA_D_BERSERK`) and `disciplinetgt_002.txt`'s (`SCHED_TROIKA_D_SUICIDE`). They leave it as the hit ends (`0x101def60`) or they die or are removed (`RemoveFromComfortList`, `0x10323770`, from `0x103278a6` and `0x1032ba92`), which also sets their count of comforters (+0xe94) back to none.

- **Who comes.** An idle NPC, every 0.2 to 0.4 s (the troika's idle choice, `0x102b1a20`), finds the nearest character within 1024 units on the list. If that one is in no squad or in the NPC's, and fewer than 3 have come to it, the count goes up and `COND_COMFORT` (0x27) leads to `SCHED_TROIKA_COMFORT` (0x12f). The count only goes down when the list lets the victim go, so a comforter broken off is not replaced.
- **The schedule.** `DONT_INVESTIGATE` and `NO_DIALOG` set; it runs to within 60 units of the victim (no way there fails it to `Idle_Stand`), faces it, and plays one of two comfort sets at random (`TASK_PLAY_COMFORT_INTO`, `0x102a51b3`: `ACT_COMFORT_INTO` or `ACT_COMFORT2_INTO`; `TASK_DO_COMFORT_LOOP` and `TASK_PLAY_COMFORT_OUTOF` take the activity after the current one, `0x102a51e8`: the set's `_IDLE`, then its `_OUTOF`), then waits 4 s and for the player's PVS. A new or seen enemy, the squad's enemy, fear, damage, giving way or danger break it off.
- **The loop never ends by itself.** `TASK_DO_COMFORT_LOOP`'s run case does nothing (`0x102aad71`), so the comforter loops until an interrupt.
- **Lines.** While comforting, its idle lines come one think in 21 and are `Comfort` ([voices.md](voices.md#idle-lines)).

OpenBL (`game::NpcComfort`, the list from `sim::DisciplineHit::comfort`; tests: `tests/test_npc_comfort.cpp`): the idle NPCs are those OpenBL has idle, at a place, patrolling or following, of the troika's human and vampire classes; one fighting, reacting, held, burning, talking or in a script is broken off, as is one taking damage. While it comforts it is out of dialogue and its owner is the reactions'. *OpenBL's:* the loop also ends once the victim is off the list (its hit over or it dead): the comforter plays the way out and waits its 4 s; without that it would stand over the body for good. *Not built:* `DONT_INVESTIGATE` (the reactions may still take it, which breaks it off) and the wait for the player's PVS.

## Leads not built

Each of these needs gameplay OpenBL has not built yet.

- **A neutral member given an enemy.** `SquadNewEnemy` (`0x103161a0`) hands the enemy to every listed member that does not see it, whatever its disposition. What a neutral NPC does with it is not read ([cameras](cameras.md#leads-not-built)): `sp_giovanni_2a`'s `MainHall_Guards` and `sp_giovanni_3`'s `Zombies2` share a squad with a camera that hates the player.
- **Other `SquadNewEnemy` callers.** Ming Xiao (`0x10397380`, from `0x1039777e` and `0x10397d72`) gives her enemy to a tentacle and passes it to her squad. The dog (`0x10374e50`), in no shipped map. Neither is built (the dog is, without this). (The ghoul croucher's, from its `GatherConditions`, is: [ghoul_crouchers.md](ghoul_crouchers.md#waking).)
- **Blocked doors.** A member that finds a door blocked (`m_hBlockedDoor`, +0x5d28; `m_hCondHitByDoor`, +0x5d2c) tells its squad, unless the squad has that door already (`0x1027de00`, `0x1027dfb0`: marks of 5 or 20 s). The squad keeps the door 15 s (+0x70 and +0x74; set at `0x10316660`, read at `0x103166b0`), and paths through it cost -2, impassable, to every member (`0x102984a0`); `0x102b7370` checks it for condition 0x59. OpenBL's NPCs open doors (`open_for`, `npc_walk`'s door ahead) but have no blocked door.
- **The ManBat's minions** (`0x1038fc80`, from `0x1038cc61`): once, the Sheriff's ManBat (`npc_VManBat`, `la_ventruetower_3`) finds its living `ManBat_Minion`s, made by an `npc_maker` of `ManBat Squad`, gives each a relationship (`0x10332ca0`, disposition 2, priority 10) to the ManBat's +0x628c, and cuts it off from the squad. The ManBat's fight is not built.
- **The grapple's oblivious hold** ([above](#oblivious)): `EnterGrappleState` makes an NPC oblivious, and no grapple's end undoes it, so an NPC fed on that lives would stay oblivious, out of its squad and senseless, for good. Unverified in play; OpenBL's feeding (`game::FeedAnimation`) and stealth kills hold their victims their own way.
- **A script's `m_interruptable` changed while it holds its NPC** (`0x101a8890`, from `0x10274e30`, called at `0x1029b69f` and `0x10357842`): the caller is not identified.
- **Hearing.** Whether the troika's listening (not read) writes the enemy memory, as a blow does (below).
- **Not identified:** `0x1030bfd0` counts the NPCs in no squad that have an enemy.

### Read, with nothing left to build

- **vt+0x908**, which leaving a squad calls on each member (`0x10315983`), is an empty `ret 4` (`0x101a6cc0`) in all 57 NPC classes.
- **Flag 0x2000** (`SQUAD_NEW_ENEMY`, NPC flags +0x14bc). With it, the troika's combat `SelectSchedule` (`0x102ae920`) clears it and picks `SCHED_TROIKA_START_COMBAT_SQUAD` (0xeb: `TASK_WAIT_FACE_ENEMY` 0.2, `Target_Acquired`, the combat start, `TASK_SQUAD_NEW_ENEMY`, `TASK_WAIT_RANDOM` 0.2); without it, it calls `SquadNewEnemy` itself (`0x102ae9dc`). Every NPC class overrides the base's vt+0x730 (`0x1026f590`, the only one setting the flag, on the NPC itself through +0x98): the troika's `0x102ad340` passes nothing on; the cameras' (`0x10368f80`) passes the enemy on in a squad ([cameras](cameras.md#its-enemy)); the dog's (`0x10374d80`) ends in the troika's. Otherwise only a hit table's `AI_NPCFlag` `SQUAD_NEW_ENEMY` sets it (the names at `0x1030cbd0`, the hit's at `0x101de0d5`), and the shipped tables name only `D_CALM`. The path is dead in the shipped game; the shared memory gives every member the enemy anyway.
- **DoFrenzy** (`0x102c5310`) is Berserk's and Bedlam's: built ([above](#what-a-squad-shares)).
- **The humans' occluded choice.** `CNPC_VHuman`, `_VHumanCombatant` and `_VPedestrian`, the vampires and the zombies keep the troika's (`0x102b8320`, vt+0x978), so theirs takes `SCHED_TROIKA_CHASE_ENEMY_SQUAD` as the second creation's does. OpenBL's fighters chase in every occluded case ([melee](melee.md)), the squad's among them.
- **`0x10265ed0`** is not hearing: it is `CAI_BaseNPC::OnTakeDamage_Alive`, from the troika's (`0x102beda0`), as in Source. Struck by an NPC or the player (flags 0x2080) it does not see (vt+0x5ac, vt+0x324), the NPC puts the blow's origin into its memory, the squad's for a member (`UpdateEnemyMemory`, vt+0x880): its inflictor's place, else 64 units along the attack's direction. If it has an enemy it does not see and does not know the attacker, the place goes to its enemy instead. OpenBL's fighters, the second creation and the zombies tell their squad where the player is when struck (`NpcCombat`: for 0.5 s after a blow, as if seen; *OpenBL's*: the true place, where the original writes it once a blow).
- **`TweakParam`**: [built](#tweakparam), all the keys content uses.
