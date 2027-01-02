# Ghoul crouchers (`la_malkavian_2` to `_4`)

The Malkavian mansion's ghouls. Most crouch in a fit of madness and take no notice of the player until something disturbs them. Then they get up and fight. At the end of the mansion (`la_malkavian_4`) they are on fire.

`npc_VGhoulCroucher` is `CNPC_VGhoulCroucher` in vampire.dll, a human combatant with its own spawn, two schedules of its own and a few overrides. Everything here was read from vampire.dll. In OpenBL:
- `sim::Npc` holds its state, its wakings, its fire and its burns (`src/sim/npc.cpp`);
- `game::GhoulCrouchers` plays its madness and its get-out (`src/game/ghoul_crouchers.cpp`);
- tests: `tests/test_ghoul_crouchers.cpp`.

None of it has been playtested yet.

## In the maps

52 crouchers in three maps, 44 of them in squads:

| Map | Crouchers | Disturbed from the start | Burning | Hidden at the start |
|---|---|---|---|---|
| `la_malkavian_2` | 23 | 7 | 0 | 1 |
| `la_malkavian_3` | 17 | 7 | 0 | 0 |
| `la_malkavian_4` | 12 | 12 | 12 | 6 |

The maps give them two keys of their own: `disturbed` (0 or 1) and `on_fire` (0 or 1). The burning ones in `la_malkavian_4` are hidden and shown by the map (five `ScriptHide` and five `ScriptUnhide` outputs). A croucher's outputs: `OnDisturbed`, `OnDisturbedByPlayer`, and every NPC's (`OnGrappleBegin`, `OnFoundPlayer`...).

## As it spawns

`Spawn` (`0x1037b040`) and `NPCInit` (`0x1037b290`) set it up from its two keys, whatever else the map says:

- **Template:** `MalkMansionStalkerBurning` if `on_fire`, else `MalkMansionStalker` if `disturbed`, else `MalkMansionCroucher`.
- **Model:** disturbed, the stalker (`models/character/npc/unique/Malkavian_mansion/Stalker/stalker.mdl`); undisturbed, the crouching woman (`.../Stalker_Female/stalker_female.mdl`).
  - The map's own `model` is never drawn, so it may be one that cannot be. Clan Quest Mod's maps name `Stalker/Stalker_female.mdl`, which the mod ships without its meshes. Until 2026-12-29 OpenBL made an NPC's character from the map's model alone and only then changed it: with none to change, the mod's burning ghouls were flames with no body (the owner's report). Now a character is made as the model is set (`apply_model` in `src/app/main.cpp`). Since 2026-12-30 this holds for NPCs made while the map runs too: Prelude II's `npc_maker`s make its hunters with `models/null.mdl`, and their `OnSpawnNPC` gives each its model a tenth of a second later (`SetHunterN` in the mod's `hub.py`); they fought unseen (the owner's report). The character is made where the NPC stands then, and its weapon put in its hand. The engine finds a model's meshes by the path of its `.mdl`, as OpenBL does, and not by the name inside it (`engine.dll` `0x200bb2d0`).
- **Weapon:** its inventory is destroyed first (`Inventory_Destroy`, so the map's `alternateequipment` goes too). Then disturbed, the ghoul claws (`item_w_claws_ghoul`); undisturbed, a knife (`item_w_knife`).
- **Hatred of the player:** `AddClassRelationship(CLASS_PLAYER, D_HT, 10)`. The base has already read the map's `player_reaction` into that same class relationship, so the croucher's wins. OpenBL writes `player_reaction` as `D_HT 10`.
- **No notice of the player's crimes or supernatural displays:** the five `pl_` levels at 999999.
- **Its pose:** `m_nUnawareType` is rolled `RandomInt(0, 3)`. It picks the idle and the get-out (the tables at `0x1063abcc` and `0x1063abdc`):

  | Type | Idle | Get-out |
  |---|---|---|
  | 0 | `ACT_MADNESS_IDLE` | `ACT_MADNESS_GETOUT` |
  | 1 | `ACT_LAUGH_IDLE` | `ACT_LAUGH_GETOUT` |
  | 2 | `ACT_SOBBING_IDLE` | `ACT_SOBBING_GETOUT` |
  | 3 | `ACT_MADNESS_IDLE` | `ACT_MADNESS_GETOUT` |

- **Disturbed from the map:** also out of its pose (`m_bUnawareExited`), so it fights from the start.
- **Burning:** its fire (see [Burning](#burning)).
- **Voice:** `Zombie_Male` or `Zombie_Female` by its sex, as the zombies'.

## Its madness

Undisturbed, `SelectSchedule` (`0x1037bd60`) picks `SCHED_VGHOUL_CROUCHER_UNAWARE`: one task, `TASK_VGHOUL_CROUCHER_PLAY_UNAWARE_ACTIVITY`. It plays the pose's idle, a loop, and the task ends as the sequence finishes, which a loop does each time it comes round. The schedule is then chosen again, and the idle starts again.

- **Reset each round** (code: `NpcActions::restart_loop`; test: "Ghoul crouchers: the madness loops; disturbed, the get-out as it comes round; struck, none" in `tests/test_ghoul_crouchers.cpp`). The task's `StartTask` (`0x1037b8b0`) resets the idle as the ideal activity (`ResetIdealActivity`, `0x10289ee0`). When `m_Activity` (`+0xfec`) is that activity already, it is set to `ACT_RESET` first, then `SetIdealActivity` (`0x10272650`, `m_IdealActivity` `+0xff0`) sets it again. So each round is a change of activity, and the loop starts afresh.
- **Its sound.** Each such change goes to the sound scheme's activity hook ([voices.md](voices.md#activities)), which says the idle's sound again: `Madness_Loop`, `Laugh_Insane_Loop` or `Crying_Loop`. They are looked up in its voice folder, `character/monster/Zombie_Female` or `Zombie_Male`, and the folders above it.
  - Vanilla ships none there (they are under `character/female` and `character/male`), so in vanilla the crouchers say nothing.
  - The Unofficial Patch adds them under `character/monster` and its two zombie folders. Its `madness_loop.wav` is 2.0 s and its `crying_loop.wav` 1.7 s: the loops' lengths (`madness_idle` 61 frames, `sobbing_idle` 52, at 30 fps). The laugh, 13.5 s, is cut short each round on the voice channel.
  - Until 2026-12-18 OpenBL kept the loop going unchanged, so a croucher said its sound once, as the map began.

Disturbed but not yet out of its pose, it picks `SCHED_VGHOUL_CROUCHER_UNAWARE_EXIT`: the pose's get-out, after which it is out (`m_bUnawareExited`). A model without the get-out fails the task, out first. Out, the human combatant's schedules fight.

Neither schedule has interrupts. A croucher disturbed in the middle of its loop plays the loop to its end before it gets out, and the reactions (knockbacks) are not part of its schedules. In OpenBL a knockback played over it ends its schedule, and it chooses again once the knockback has played (`game::GhoulCrouchers::interrupt`). Until it is out, the combat, the reactions to noises and the reactions to the player's acts leave it alone (`game::GhoulCrouchers::driving`).

The `stalker` and `stalker_female` models have all three idles and all three get-outs (`sobbing_outof` is `ACT_SOBBING_GETOUT`).

## Waking

Undisturbed, its `GatherConditions` (`0x1037b570`) gathers no conditions at all: it neither sees nor hears anything (OpenBL's `sim::Perception` skips it: `sim::Npc::unaware`). Only `COND_NEW_ENEMY` gets through, and it answers that with `OnDisturbed` on itself. Without it, it sets its own `COND_VGHOUL_CROUCHER_UNAWARE` (0x79), which no schedule names.

`OnDisturbed` (`0x1037b6e0`) works once. It sets `m_bWasDisturbed`, clears `m_bUnawareExited` (the get-out is still to play), and fires `OnDisturbedByPlayer` if the activator is the player, else `OnDisturbed`. Its hatred of the player, which it then adds again, it has had since it spawned.

What disturbs it:

- **Its squad.** A disturbed croucher's `GatherConditions` runs the base's. On `COND_NEW_ENEMY` it calls `SquadNewEnemy` (`0x103161a0`), which gives the enemy to each squad member without one. An undisturbed member then has `COND_NEW_ENEMY` and disturbs itself, itself the activator. In OpenBL, `sim::Squads` reports the enemies that are new to a squad's memory in each step (`Squads::news`). `sim::advance_ghoul_crouchers` then disturbs the undisturbed crouchers that squad lists, in order, after the squads have merged their reports. So the order the NPCs are stepped in, or the threads they are stepped on, changes nothing ([squads.md](squads.md)).
- **A blow.** `OnTakeDamage_Alive` disturbs it, the attacker the activator, and marks it out of its pose at once: struck, it needs no get-out (`World::hurt_npc`).
- **A touch.** `StartTouch` (`0x1037bf60`) disturbs it when the player or a living NPC starts to touch it, that one the activator. OpenBL's player records what its moves run into (`Player::slide`). What it ran into this move and not the last starts to be touched. A player pressing against it every frame touches it once; one that stops and walks in again touches it again, as Source's touch links do.
- **The map:** nothing. The maps send crouchers only `ScriptHide`, `ScriptUnhide` and patrol inputs.

Undisturbed, its `IsValidStealthKillTarget` (`0x1037bbc0`) says yes without asking what the base asks (idle, unseen, unheard). The deaf arc and the reach still count ([stealth_kills.md](stealth_kills.md)).

## Burning

`on_fire` gives it `MalkMansionStalkerBurning` and a fire:

- **Its fire.** `NPCInit` makes an `env_particle` (`CreateParticle`, `0x100fbc90`) of `la_malkavian_4_ghoul_body_fire_emitter` at the world's origin. It is attached to the croucher's bones (attach type 1, Tree) and turned on (`m_hBurningParticle`, +0x6670).
- **Its rate.** Its `NPCThink` (`0x1037b3f0`) sets the fire's rate scale by the player's distance (`m_flPlayerDist`; 20000 without a player): whole within 200 units, falling to a tenth at 600 and beyond: `max(1 - clamp((d - 200) / 400, 0, 1), 0.1)`. OpenBL sends `SetRateScale` only when the value changes. The program reads it every frame.
- **Hidden with it.** Its `ScriptHide` and `ScriptUnhide` (`0x1037c1c0`, `0x1037c2f0`) pass the input on to the fire. In OpenBL a hidden scripted emitter keeps running undrawn.
- **Its burns** (`BurnPlayer`, `0x1037c090`, points of `DMG_BURN` from the croucher):
  - the player starting to touch it, 5, at most every 5 seconds (`m_flNextTouchBurnTime`);
  - each blow of its that reaches the player, blocked or not (`OnVictimHitByMe`, `0x1037be80`), 10;
  - the player trying to grapple it (a feed, a seductive feed, a stealth kill: its grapple entry, `0x1037b500`), 10. The grapple is refused: no feed, no stealth kill, no `OnGrappleBegin`. OpenBL's `sim::attempt_feed` and `sim::seductive_feed` answer `FeedAttempt::Refused`; `game::StealthKillAnimation::start` fails and `refused()` says why.

`BurnPlayer` also sets each of the player's hitboxes alight for 5 seconds (`BurnHitbox`, `0x1032f770`). OpenBL draws no such fire yet (see [Leads not built](#leads-not-built)).

## The grapple

Every NPC with the Troika AI fires `OnGrappleBegin` as a grapple takes it (`EnterGrappleState`, `0x1026cdc0`, from `CAI_BaseNPCTroika`'s grapple entry `0x102b5c00`), the partner the activator. OpenBL fires it for a feed, a seductive feed and a stealth kill (`sim::Npc::enter_grapple`). `ghoul_library_s_1` in `la_malkavian_2` uses it.

## Its think

The crouchers think every 0.1 s, after the squads in `World::advance` and in the order of their ids (`sim::advance_ghoul_crouchers`). One whose think is disabled does not. A hidden burning croucher gets its fire all the same, hidden with it.

## Saves

An `Npc` that is a croucher saves a `croucher` block: `disturbed`, `exited`, `unaware`, `next_touch_burn`, `fire_made`, `fire` ([formats/openbl_saves.md](../formats/openbl_saves.md)). A save from before keeps what the map and its spawn gave, and its burning crouchers make their fires at their first think.

## Where OpenBL differs

- **The fire is made at the first think, not as it spawns.** The entities made while playing keep their ids in saves made before the crouchers were built. *OpenBL's.*
- **A hidden scripted emitter runs undrawn.** The original's client draws an `env_particle` regardless (`C_EnvParticle::ShouldDraw`, `client.dll` `0x100aef40`, asks only about the player's view). Whether a hidden entity is simply not sent to the client is unverified. *OpenBL's.*

## Leads not built

- **The player's hitboxes on fire** (`BurnHitbox`, `0x1032f770`): the 5-second fire `BurnPlayer` sets on each of them.
- **Catching fire.** In the original any croucher but the burning ones can be set on fire: its `CanBeSetOnFire` (`0x1037c420`) refuses only one that burns already, and leaves the rest to the troika's ([damage.md](damage.md#catching-fire)). In OpenBL none does (`sim::catches_fire_class` leaves the class out): a burn hurts it at once.
- **The grapple's damage records** (`+0x65b4`): `EnterGrappleState` first applies what it holds; nothing in OpenBL fills them yet.
- **The zombie's grab and the type-5 grapple** do not fire the NPC's `OnGrappleBegin` yet.
- **Its fire after its death:** whether the original stops it, removes it or lets it burn on is not read yet. In OpenBL it burns on.
- **An NPC walking into one:** the original's NPC movement makes no `PhysicsImpact`, so `StartTouch`'s NPC branch is unreachable in practice. OpenBL keeps the branch (`sim::Npc::start_touch`) but nothing calls it for NPCs.
