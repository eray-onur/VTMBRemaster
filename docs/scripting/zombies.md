# Zombies

`npc_VZombie` (48 placed in 4 maps) and the makers that spawn them, `npc_maker_zombie` (114 in 6 maps): the Hollywood cemetery's risen dead, the crackhouse's plague victims, the hospital's, and the Giovanni crypt's.

A zombie crawls out of the ground, shambles at the player and claws them, and now and then lunges to grab them and feed until they struggle free. The cemetery's bang on its gates instead. This page has the makers first, then [the zombie](#the-zombie), [the gates](#the-gates), and where OpenBL differs.

Read from `vampire.dll`: `CNPC_VZombie` (`NPC_VZombie.cpp`, vtable `0x104d1d3c`), `CNPCMaker` (vtable `0x1049f404`) and `CNPCMaker_Zombie` (`0x104a0bbc`), and the player's side of the grab in `CBasePlayer`. Tests: `tests/test_zombies.cpp`.

## The makers

`npc_maker` and `npc_maker_zombie` make the NPC whose keys they carry: of class `NPCType`, named `NPCTargetname`, where the maker stands. In the original the maker is itself an NPC entity that parses every child key, and it builds each child by parsing its own key block again. Code: `NpcMaker` in `src/sim/logic.cpp`.

### When it makes one

- **Enabled** (not `Flag_StartDisabled`, or the `Enable` input), it thinks. `Enable` makes one at once (`0x1034b490`). `Disable` stops it and `Toggle` turns it the other way.
- **The think** (`0x1034bbf0`) makes one, then thinks again:
  - after `SpawnFrequency` seconds, when it made one or already has `MaxLiveChildren` alive;
  - after one to two seconds, when something else held it up.
- **`MaxNPCCount`** is how many the think makes in all. With `Flag_InfChild` it never runs out. Once it has run out (`IsDepleted`, `0x1034b430`) the think stops and `Enable` does nothing.
- **The `Spawn` input** makes one now. It asks every check below, but not `MaxNPCCount` (`0x1034b500`).
- **A map start:** an enabled maker first thinks after `SpawnFrequency`; a zombie maker adds one to two seconds (`0x1034cc60`).

### What can hold it up

`CanMakeNPC` (`0x1034b580`), in this order:

1. **`MaxLiveChildren`** of its children are alive. 0 or less means any number.
2. **A cutscene hides what is in its way** (`events_world`'s `HideCutsceneInterferingEntities`, until `Unhide…`).
3. **`Flag_NPCClip`:** the maker is within the player's potentially visible set. Despite its name, it means "only where the player cannot see".
4. **`Flag_ViewCone`:** the maker is in the player's view cone: ahead of the eyes, and within a cone of 0.5 from a point 40 units behind them. No line of sight is asked. (The original lets a maker's first child through; see [Original bugs OpenBL leaves out](#original-bugs-openbl-leaves-out).)
5. **`MinPCDistance`:** the player is nearer than this. It is 0 in every shipped map.
6. **Someone stands on the spot:** the player or a living NPC within a flat box 34 units each way at the maker's height.

A zombie maker asks one thing first (`0x1034d0a0`): the player must be within its `remove_distance` (1024 if not given). The measure is the three distances along the axes added up, times 0.9.

### What the child gets

- Every key of the maker but the maker's own.
- `spawnflags` 4 (it falls to the ground), or 516 with `Flag_Fade`. `Flag_InfChild` sets `Flag_Fade` too.
- `OnSpawnNPC` fires with the maker as the activator.
- A zombie maker's child (`0x1034d140`) also gets:
  - `item_w_zombie_fists`, whatever `additionalequipment` says (58 makers name `item_w_fists_zombie`, which is no item);
  - its AI type from `Flag_ZombieAIType` ([below](#ai-types));
  - a burst of earth, `Zombies_spawning_emitter`, at the maker for 15 seconds;
  - shown and thinking, whatever `StartHidden` says.

### When a child goes

`DeathNotice` (`0x1034bc90`):

- **Killed:** `OnNPCDied` fires, then `OnLastNPCDied` if the maker has run out.
- **Removed while alive:** the maker gets that one back to make again.

### Keys the original never reads

`Flag_IsGlobalSpawner`, `Flag_UseGlobalSpawnerSettings` and `NPCSquadname` are in the maps and not in the DLL. `Flag_NoDrop` is read only by the flesh-pile maker.

### Where OpenBL differs

- **The child's name:** the original spawns it under the maker's name and renames it after. OpenBL names it first.
- **`spawnflags` 0x200** is HL2's corpse fade, but no NPC code in `vampire.dll` was found to read it: `CorpseFade` is called only after gibbing (`0x102658f0`, `0x1032af40`). Nothing is done with it.
- **A think never runs twice in a tick.** With `SpawnFrequency` 0 the original thinks again the next frame.
- **Not built:** removing a maker that has no model.

## The zombie

Code: `game::Zombies` (`src/game/zombies.cpp`) runs every `npc_VZombie`; `sim::Npc` sets it up; `game::NpcCombat` and `game::NpcReactions` leave the class alone. The program prints what they do ("zombie: … crawls out of the ground").

### As it spawns

`Spawn` and `NPCInit` (`0x103df170`, `0x103defc0`), whatever its keys say:

- **Its fists:** `item_w_zombie_fists` (3 dice of bashing, `Close_Combat_Brawl`). The maps' `additionalequipment` is ignored.
- **No notice of the Masquerade:** its five `pl_` reaction levels are 999999, so it never investigates, flees or attacks over the player's crimes or powers.
- **Its voice** is `Zombie_Male` or `Zombie_Female` by its sex (`SetModel`, `0x103e0540`), whatever its template names.
- **It is not drawn** until it crawls out.
- **Its first lunge** may come `DelayInitial` (10 s) later at the soonest.

The `Zombie` template (`npctemplate009.txt`) gives it 50 health, Strength 5, bashing damage cut to 45%, `Disallow_Knockbacks`, bad blood, and a feed on it that always succeeds. The feed is never made, though: a zombie's model has none of the sequences of someone fed upon, and without them the original's grab does not begin (`0x1032908e`). Until 2027-01-02 OpenBL asked nothing of the kind, and a player in a frenzy drank from one (the owner's report; `sim::attempt_feed`'s tests in `src/sim/feeding.cpp`, test in `tests/test_feeding.cpp`).

### Out of the ground

Its first think is `SCHED_VZOMBIE_CRAWL_OUT_OF_GROUND`: it is shown and plays `ACT_GETUP_FRONT`, one of the model's sequences for it by their weights (a man's model has `CrawlOut`, four seconds, and `GetUpFront`). Nothing interrupts it. A zombie that is hidden, or held by `DisableThink`, crawls out when it first thinks.

**A scripted sequence can take it before or during its crawl:** the original's `CanPlaySequence` (`0x10278090`) asks nothing of its schedule. Until something shows it, it stays unseen: `NPCInit` hid it (`EF_NODRAW`), and only the crawl or an `Unhide` clears that. `ScriptUnhide` shows it whether or not it is out of the ground. If its crawl had not begun, it crawls out when the script lets it go. The cemetery's three shot zombies are shown by the map's `ScriptUnhide`, play their scripts, and die without crawling.

**Struck as it crawls out** (`OnTakeDamage`, `0x103e0826`), it does not flinch. One that does not ragdoll dies: it plays its death and becomes a corpse ([below](#death)), and `OnDeath` fires. One that ragdolls takes no notice. (The original forces the death on it without killing it; see [Original bugs OpenBL leaves out](#original-bugs-openbl-leaves-out).)

### AI types

The `ZombieAIType` key (a number), a maker's `Flag_ZombieAIType`, or the `SetZombieAIType` input (a name; `0x103e0e30`).

| # | Name | What it does |
|---|---|---|
| 0 | `None` | Idle, it goes about its interesting places if it has any. With the player for its enemy it attacks. |
| 1 | `AttackPlayer` | The player is its enemy from the start. Farther from the player than its `remove_distance` (1024 if not given), it dies. |
| 2, 3 | `AttackNearestGate`, `AttackNextNearestGate` | Its interesting places. The two are the same code; nothing looks for a gate. See [the gates](#the-gates). |
| 4 | `AttackRandom` | It becomes 1, 2 or 3 at random, whether set by the input, a maker or the key. |
| 5 | `Idle` | Stands still. |
| 6 | `Wander` | Its interesting places, as 2. |
| 7 | `FearPlayer` | Cowers where it stands, turning to keep the player in front of it. |
| 8 | `FearFacing` | Cowers without turning. |

- **Struck by the player**, a zombie of any type has the player for its enemy from then on. One that cowered becomes `AttackPlayer` for good.
- **Cowering** is `ACT_COWER`, `ACT_COWER2` or `ACT_COWER3`, one rolled as the zombie is made. Only the plague victims' models have them, and only the crackhouse uses the fear types.
- **A type 0 zombie that hates the player** (`player_reaction` `D_HT`) takes them for its enemy when it sees them. *OpenBL's reading:* the original gives every zombie a class hatred of the player, and how that ranks against a `D_NU` of its own was not read; the Giovanni crypt's puzzle zombies are `D_NU` until a relay sets `D_HT`, which fits the zombie's own key winning.

### Fighting

`SelectSchedule` (`0x103df2e0`), with the player for its enemy:

- **It sees them** (`COND_SEE_ENEMY`, from `GatherEnemyConditions`, `0x10270cba`): the player is in its view cone and not Obfuscated (its `FVisible`, `0x103e0bc0`), however far off and whatever is between. (Until 2027-01-01 OpenBL also asked for its seek distance, 440 units in the cemetery, so most of a wave stood where it rose.) Then `SCHED_VZOMBIE_MELEE_ATTACK`. It walks up at its run, a shamble of 17 units a second, then makes one of its fists' attacks, picked by their weights: `Claw1`, `Claw2` (twice as likely) or `Lunge`. Their hit records strike as any NPC's ([melee.md](melee.md)). A blow that reaches the player, blocked or not, spatters blood on them: the impact table's `Impact_Flesh_Emitter`, as the fists are not in it ([damage.md](damage.md#impact-effects)). A landed one also washes the screen red ([damage.md](damage.md#the-damage-fade)).
- **No way to them:** it waits two to three seconds facing them, then tries again.
- **It does not see them:** it stands, facing as it did; one that rose with its back to the player waits so. A zombie never hunts where it last saw the player.

**Every hit makes it flinch** (`OnTakeDamage`, `0x103e06d0`): `ACT_BIG_FLINCH`, whatever it was doing, even when the blow did no damage. It is not knocked back, and it neither dodges nor blocks.

**It groans** (`0x103e0fa0`, `0x103e1080`): while it is within 250 units of the player (`rules_tables.txt`'s `Float_Sound_Info`, the zombies' distance) and not in a grapple, one check in ten plays its voice's `float` (`float_1` to `float_12`), then none for `FloatSoundMinDelay` (5 s). The checks are its AI's, ten a second (OpenBL's reading of how often the original asks). Its `floatfreq` key is overwritten (with one in ten) each time.

### The lunge and the grab

Ten times a second (`RunAI`, `0x103df850`), a zombie of type 0 or 1 that sees its enemy 98 to 160 units away, is not mid-attack, and has waited out its timer, lunges 2 times in 100. Its next lunge is 20 seconds later at the soonest, whether or not this one lands. All figures are `rules.txt`'s `Zombie_Grapple_Info`.

- **The lunge** (`SCHED_VZOMBIE_FEED_LUNGE`): it runs at the player with `ACT_ZOMBIE_FEED_LUNGE`, 54 units a second, until its path ends against them, or for at most `LungeTimeMin` to `LungeTimeMax` (3.6 s).
- **The grab** (`TASK_VZOMBIE_ATTEMPT_FEED`): it has the player grab *it*. `CBasePlayer::BeFedOnByZombie` (`0x10168700`) starts the player's own grapple, type 8, with the zombie as its partner. It is refused when the player is in any grapple already, is crouched with no room to stand, or is more than 64 units away over the ground.
- **The embrace** is the feed's ([feeding.md](feeding.md#the-embrace)) with `ACT_ZOMBIE_FEEDING_…` activities: the grab, the bite, then the feed loop while the player is held, then a release. The activities' numbers run the other way round for the first three, so there the player plays the `VICTIM` side and the zombie the `ATTACKER`'s. In the releases the player plays the `ATTACKER` side and the zombie the `VICTIM`'s, whose motion carries it off. A zombie with its back to a wall cannot be shoved off, so the player is thrown back instead.
- **Held** (`0x10169960`): the hold lasts 9 seconds. Each frame with a new press of attack, jump, a movement key or feed takes 0.3 seconds off it. From 1.3 seconds in, the player takes 1 point of claw damage every 0.2 seconds, not soaked. With no key pressed that is 39 points.
- **Not knocked back, not struck free:** the player's knockback (`0x101606e0`) refuses while the player has a grapple partner and is the grapple's first party (role 0, which `StartGrapple`, `0x10328df0`, gives the one it is called on: the player, here). A blow ends only a feed or a seduction (grapple types 0 and 2, `0x10163094`), so another enemy's hits land on a held player and move nothing. Until 2026-12-25 OpenBL threw a held player back, with the zombie's hold going on from wherever it was left.
- **Free:** when the hold is over the release plays as the loop's round ends. The zombie never lets go by itself; it dying or being removed ends the hold too.
- **Meanwhile:** the player cannot move, is seen in third person, puts their weapon away, and makes no frenzy check. The player does not feed on the zombie. No grapple sounds play. Each bite washes the screen red ([damage.md](damage.md#the-damage-fade)), so it stays red from the first bite until 0.4 s after the last.
- **The bar** ([UI.md](../UI.md#the-progress-bar)): "BRAINS!!!" with the hold's time left while the player is held. Broken free, it says "Escaped!" at once as it fades out. Code: `sim::Player::begin_zombie_grab`, `grab_tick`, `grab_left`; `game::FeedAnimation::start_zombie`; `ui::Hud::draw_progress_bar`.

No other NPC grabs the player: every other grapple in `vampire.dll` has the player as the attacker.

### Damage

- **A gun's shot to the head** (`TraceAttack`, `0x103e0430`): the shot's multiplier becomes `zombie_headshot_mod`, 10, over the head's usual doubling. Blood bursts from the head (`zombie_headshot_dmg_emitter`).
- **A melee blow's** multiplier is `zombie_melee_mod`, 1: no change.
- There is no instant kill: with 50 health, most head shots kill by the damage alone.

### Death

`CreateCorpse` (`0x103dfbb0`):

- **Blown apart:** a hit of more than `zombie_gib_amt` (100) over the health it had left marks it. When it dies a chunk of flesh flies from its head, its template's `DeathGib` model (`models/gibs/hgibs.mdl`) breaks into its six pieces (jaw, arms, leg, skull, torso), one time in twenty a severed arm drops, and the zombie is removed.
- **`should_ragdoll` 1:** a ragdoll, as any NPC.
- **Otherwise:** it plays its death (`ACT_CAULDRON_DEATH`, `SCHED_VZOMBIE_ANIMATED_DEATH`). As that ends, `CBaseCombatCharacter::SpawnStaticCorpse` (`0x1032be80`) puts a `prop_base` in its place: its model held in the death's last frame, not solid. The zombie is hidden, and removed half a second later. So once its corpse lies there, scripts no longer find it by name or class. Code: `StaticCorpse` in `src/sim/props.cpp`.

## The gates

The Hollywood cemetery's gate zombies come from eight makers with type 2 and `use_interesting` 1. They go to the two `zombie_bang_gate` places, and each bang of the gate takes a point of its health.

- **The places** are [interesting places](interesting_places.md). The zombie has its own copies of the schedules (`SCHED_VZOMBIE_WALK_TO_INTERESTING_PLACE`…), which seeing the player does not interrupt and which do not wait for the player to be able to see it before it sets off again.
- **No place to go:** where a human stands and looks again, a zombie wanders (`SCHED_VZOMBIE_WANDER`, `TASK_VZOMBIE_WANDER_GET_PATH`): it walks towards the node nearest it, a cycle of its walk at a time, until it is there, then looks for a place again.
- **The type** `zombie_bang_gate` plays `ACT_IDLE` 1 time in 6 and `ACT_MELEE_ATTACK_HEAVY` (`BangGate`) 5 in 6: its frequencies, 1 and 5, are [weights](interesting_places.md#the-types). One zombie bangs about every 3 seconds. Until 2027-01-01 OpenBL had it 5 times in 100: left alone for the quest's five minutes, a gate took about 4 points, and the quest could not be lost.
- **How long a gate holds:** 33 health for each of its four models ([props.md](props.md#destructable-props-prop_destructable)), 132 bangs. Left undefended, one broke between 4½ minutes and the end of the five in each of four runs (vanilla twice, the Unofficial Patch, Clan Quest Mod).
- **The place beyond the gate** (`interesting_place_gate_zom_escape`) is enabled from the start, only hidden, and nothing in the pick looks at that (`0x102dad60`). So a zombie may pick it while the gate stands, finds no way, and picks again; once the gate is down, the first to arrive ends the quest.
- **A gate in the way** (*OpenBL's*, 2027-01-02, the owner's report): a place a whole gate bars the way to is not picked (`shut_off` in `src/game/npc_places.cpp`). Half the zombies picked the one beyond the north gate and shuffled along it looking for another way, for up to a minute, before they picked the gate, which made the quest easier than it should be.
- **The bang:** `BangGate` carries animation event 1003 with option 1. The NPC's handler (`CAI_BaseNPC::HandleAnimEvent`, `0x10274e30`) passes it to its interesting place, which fires `OnAnimEvent1` (`0x102db3e0`). The map takes a point of health off the gate with it (`gate_north,RemoveHealth,1`) and counts it for the quest.

## Original bugs OpenBL leaves out

These look like developer mistakes in `vampire.dll`. OpenBL does what was clearly meant.

1. **The hold's bar after breaking free.** The server hides it as the player breaks free ("Escaped!"), but its per-frame update (`0x10175672`, every frame of the grapple) shows it again at 0 on the next frame, since the grapple lasts until the release ends. So the original shows "BRAINS!!!" over an empty bar through the release, and "Escaped!" only when the grapple ends. OpenBL says "Escaped!" as the player breaks free.
2. **Struck as it crawls out, a zombie lies down without dying.** `OnTakeDamage` (`0x103e0826`) forces `SCHED_VZOMBIE_ANIMATED_DEATH` on a zombie still alive: it becomes a corpse and is removed, but `OnDeath` never fires, and the maps' counters hang on it (the Giovanni mansion's `zombieKillCounter()` and `gio3_checkAllZombieDead()`). OpenBL kills it, so `OnDeath` fires.
3. **A `Flag_ViewCone` maker's first child may appear in plain view.** The cone test multiplies by the maker's `m_flStealthVisionCone`, which is 0 until its first `MakeNPC` sets it to 1 (`0x1028fc90`), so the first spawn passes whatever the player looks at. OpenBL applies the cone to the first too.
4. **`ZombieAIType` 4 (`AttackRandom`) written as a key is never rolled.** Only `SetZombieAIType` (`0x103e0980`), the input and the makers turn it into 1 to 3. As a key it stays 4 and acts as a gate type. OpenBL rolls it as the zombie is first met. (No map uses it.)
5. **The lunge's timeout.** `TASK_VZOMBIE_FEED_LUNGE_PATH` (`0x103e00ac`, `0x103e00ba`) reads the lunge's *distances* where its times were meant, giving 98 to 160 seconds, and never reads `LungeTimeMin` and `LungeTimeMax`. It shows only when the zombie cannot reach the player: the original's keeps lunge-running after them for minutes. OpenBL uses the times, 3.6 s.
6. **A zombie whose damage is refused "dies".** The same branch of `OnTakeDamage` forces the death schedule when the base refuses the damage: an `invincible` zombie, or one struck by its own team, that does not ragdoll plays its death and turns into a corpse. OpenBL has no such branch. (No shipped zombie is invincible.)
7. **The headshot flag is never cleared.** `TraceAttack` (`0x103e0430`) sets `m_bHeadshot` and only a later traced hit clears it, so damage without a trace after a head shot still shows the head's blood. OpenBL works a head shot out for each shot.
8. **A maker's zombie gets two pairs of fists.** `CNPCMaker_Zombie::MakeNPC` (`0x1034d140`) equips `item_w_zombie_fists` though the zombie's own `NPCInit` (`0x103defc0`) has armed it already: apparently for the 58 makers that name `item_w_fists_zombie`, which is no item. OpenBL gives one.

## A limit of the original kept on record

- **A maker's keys are copied into a buffer of 4,096 bytes** (`ParseMapData`, `0x1034b3c0`) with no check of their length; the child is made from that copy. A maker with more would overflow it in the original. No shipped maker comes near it. OpenBL has no such buffer; should a limit on a maker's keys be wanted, this is the original's.

## Dead or unfinished in the original (not worked on)

None of this does anything in the shipped game, so OpenBL leaves it out:

- **The makers' `SetZombieAIType` inputs.** The function that sets a maker's AI type (`0x1034cf20`) and its two input handlers (`0x1034d000`, `0x1034d050`) are written but never registered in a datadesc: no map can call them.
- **`TASK_VZOMBIE_ATTACK_GATE` and `TASK_VZOMBIE_ATTACK_PLAYER`** are registered but in no schedule and handled by no task code.
- **`COND_VZOMBIE_PLAYER_ATTACKED` and `COND_VZOMBIE_PLAYER_TOOCLOSE`** are registered but never set, so the fear types' "attacked" test is always false: only damage ends their fear.
- **`AttackNearestGate` and `AttackNextNearestGate`** run the same code: nothing in the zombie looks for a gate, and "next nearest" is never told apart.
- **The template's `DeathGibParticle`** has a getter (`0x101d4f40`) that nothing calls; the template's own comment says "currently ignored!!".
- **`SCHED_VZOMBIE_IGNORE_INVESTIGATE_UNKNOWN_ATTACK`** is never chosen: `TranslateSchedule` turns the troika's unknown-attack investigation into the melee attack instead.

## Where OpenBL differs

- **Its paths' ends:** the original's end within 24 units of the player (10 for the lunge) or where the player blocks the way; OpenBL's walker stops where the two hulls meet (33 across, centre to centre), which is where the original's are blocked.
- **A provoked zombie keeps the player as its enemy** for good, standing where it cannot see them. What the original does when its enemy stays unseen (Source's enemy memory and the NPC state falling back to idle) was not read.
- **Saved:** whether it has crawled out and its AI type. Not what it is doing, nor a grab under way.
- **A hold ends when the two are apart** (*OpenBL's*): the zombie farther than the grab's reach (64 units) over the ground, or more than 72 units above or below the player's feet, as when a script moves it (`SetOrigin`). The original's goes on wherever the zombie is. Test: "Zombies: a hold does not go on from afar".
- **Killed while held, the player's body stays in view.** Until 2026-12-25 the hold's release put the view back to first person 1.3 s after the death had set third person, and the body, not drawn in first person, was gone.

Both came up in Prelude I's fight on the oil rig (`bp_oil_rig_1`), whose ghouls burst three seconds after the player comes near. Their script kills a player within 40 units of the burst, written so that a bitten player does not outlive it, and then moves the ghoul to a spawn point. Thrown back by the beast's claw while held, the player was over 40 units away at the burst, lived, and was held on by a ghoul standing across the deck until the beast killed them. With no knockback in a hold the mod's own rule holds again: bitten by a ghoul that bursts, the player dies.

## Not built

- `OnAttackedVictim`: what fires it was not found. No map connects it.
- Deaths at an interesting place, and the other gaps [interesting_places.md](interesting_places.md) lists.

## Two NPC inputs the zombie maps use

- **`TakeDamage N`** (`0x102c29a0`): N points of plain damage from the activator. The cemetery's three shot zombies take 500 so.
- **`DisableThink 1`** (`0x1029f2a0`): the NPC's think is skipped. It does nothing and keeps what it plays, until `DisableThink 0`. The Giovanni crypt's two zombies wait this way for their doors. OpenBL: no system takes an NPC held so.
