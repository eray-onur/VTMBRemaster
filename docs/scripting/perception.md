# Perception

What NPCs see and hear of the player: noises and how far they carry, the player's stealth in the dark, each NPC's eyes and ears, and Obfuscate's cover. Code: `openbl/sim/perception.hpp` (`sim::Perception`, run by `World::advance` every tenth of a second of world time; `World::make_noise`); tests: `tests/test_perception.cpp`. The original's is `vampire.dll`'s Source AI senses (`CAI_Senses`) with Troika's stealth rules on top; the addresses below are `vampire.dll`'s.

## Noises

`vdata/system/sound_volume_table.txt` gives each kind of noise a level (`SoundTypes`, 34 kinds in the order of the table at `0x10597c48`), each level how far an average human hears it (`VolumeLevels`, units) and whether the world stops it (`OccludedVolumeLevels`): sneaking 180 units, walking, running, jumping, an NPC hurt 240, feeding on someone 240, gunshots and explosions 1200 through walls, a door 500 through walls, physics and bullet impacts 100 to 500. `MiscData`'s `PLAYER_RUN_SPEED` (128) parts walking from running.

**The player's noise** (`0x1016b480`): one sound, made anew as it moves: crouched and moving `PLAYER_FOOTSTEP_SNEAK`, faster than 128 units a second `PLAYER_FOOTSTEP_RUN`, else `PLAYER_FOOTSTEP_WALK`, in the air from a jump `PLAYER_JUMP`, on landing `PLAYER_LAND_SOFT`; standing still none. Louder takes over at once; quieter only as the old one falls, 250 units a second. (The original picks the landings by player states it keeps, `0x1db4` 8, 10 and 11, not read; OpenBL makes every landing a soft one.)

**Other noises** OpenBL makes: feeding on someone (`PLAYER_AGGRESSIVE_FEED`, `Player::begin_feeding`), an NPC hurt (`NPC_TAKE_DAMAGE`, `World::hurt_npc`), the player's shots (`PLAYER_GUNSHOT_BASE`), and a map's `ambient_generic` with a `sound_event` ([AUDIO.md](../AUDIO.md#its-noise-for-npcs)). The ambient's noise has a class instead of a kind and lasts at least a second. Not yet: impacts, doors, physics, explosions, NPCs fleeing.

**Hearing** (`CAI_Senses::Listen`, `0x1030f940`; `CanHearSound`, `0x1030f7b0`): each think an NPC hears the noises not yet listened to (a noise lives until the think after it was made), its own aside, within the noise's volume times its hearing scale (below); a noise the player made less the stealth's hearing distance (`CBaseEntity::AdjustSoundDistForStealth`, `0x1009d850`), and not at all from the NPC's deaf zone while the player sneaks ([stealth_kills.md](stealth_kills.md#the-deaf-zone)). A noise of an occludable level is not heard at all with the world between (`0x102703f0`, `debug_sound_occlusion` 1: a line from a point near the noise, within its maker's bounds or 8 units around it, to the ear; OpenBL's line starts at the noise itself).

## Stealth

The player's stealth (`0x103517e0`), from `vdata/system/stealth.txt`:

- **The light on the player:** the original samples the light at three points of its box in turn, one a frame (an eighth from the top, an eighth from the bottom, the middle), sums the three over 12 (`0.083325`: their average over 4) and keeps it within `worldlight_min`..`worldlight_max` (0, 1); carrying `item_w_torch` it is 1. Each sample is the engine's light at a point (`IVEngineServer` slot `0x1d8`, `engine.dll` `0x20108970`), as luminance with the weights 0.3, 0.59, 0.11, linear: no lightmaps, no bounce, no gamma. The sum (`0x200a4e90`, read 2026-12-08):
  - None at all where the point is outside the map's visibility (its leaf's cluster -1); lights whose own cluster is -1 are skipped too.
  - The sun: only the map's first `emit_skylight` is tried, seen or not. A line from the point 56756 units against its direction must end on a sky surface (`SURF_SKY`); then its intensity counts in full, with no style and no facing.
  - Every other light (sky ambient aside) whose cluster the point's PVS holds: its falloff (`0x200a5620`) is 1 / (constant + linear d + quadratic d²), unclamped, nothing beyond a radius it has; an emissive surface's is 1 / max(d², 1) within its radius; a quake light's is linear − d. That is times its style's brightness now (`d_lightstylevalue` / 264, 1 for `m`), and the light is dropped if it comes to 0.
  - Then a line from the point to the light's origin must reach it whole (fraction 1). The trace is `IEngineTrace::TraceRay` with mask `0x4191` (solid, slime, opaque, the fog test, moveable) and a filter (`0x200a55d0`, trace type 3) that hits the world and the static props without `STATIC_PROP_NO_SHADOW` (flag `0x10`), no other entity.
  - Last, its cone (`0x200a57e0`): a spot's ramp between `stopdot2` and `stopdot` (to its exponent unless 0 or 1), an emissive surface's facing (nothing at 0.01 or below).

  Its level is the first of `StealthLightRangeTable`'s bounds (0.99, 0.95, 0.87 ... 0.03, 0) it is above: 0 in full light, 10 in the dark. OpenBL's samples are `sim::light_at`, that sum, tracing the world's collision (brushes, displacements and solid static props, `contents::SkipShadowless` leaving out those flagged `0x10`), taken by the viewer as the original does. Until 2026-12-08 OpenBL summed the lights a model's lighting is gathered from instead. Its lines were tested against the BSP tree's leaves alone, which detail brushes (`func_detail`, contents `0x8000001`: the crates, beams and trims of every map) and static props never stand in, and they stopped 8 units short of each light. So the shade those cast read as light. Behind sp_tutorial_1's alley crate, under the pier's spotlight, it read 0.3 (level 6) where the engine has 0.02 (level 10). Every NPC saw a sneaking player in such shade from near its full seek distance: for the tutorial's Sneaking 1, 0.87 of it instead of 0.5. The sneak meter read red there as well, where the original reads about 65%. (Before that, OpenBL read the light on the player's body that Obfuscate's overlay reads, gamma-encoded; in first person, with no body drawn, it read nothing, so the player counted as fully lit wherever it crouched.) In sp_tutorial_1's yard this reads about 0.02 in the shadows (level 10) and up to 0.5 in the pools of light (level 5).
- **Sneaking:** the player's `Sneaking` feat (Dexterity + Stealth), at most 10, plus its stealth bonus (`Character::stealth_bonus`, the character's `m_nStealthBonus`, held within −10 and 10 by `GetStealthModifier`, `0x1032fab0`, and added to feat 1, Sneaking, alone, `0x101e5892`). The bonus comes from `trigger_stealth_mod` volumes (`CStealthModifier`): entering one adds its `stealth_modifier` (`0x101cba00`) and leaving takes it off (`0x101cba40`). sp_tutorial_1's sneaking yard is one such volume, worth 2, so the tutorial's Sneaking 1 reads column 3 of the tables there. The character sheet works its feats out on the client (`Feats::FeatValue`) without the bonus, so it still shows 1 (`Character::shown_trait`). Checked in the original with `debug_stealth_toggle`, whose "LIGHT: ST(n)" is the feat the tables read: walking out of the yard took 2 off, walking back in put 2 back. Until 2026-12-08 OpenBL had no `trigger_stealth_mod`, so in the yard it read column 1, a seek distance up to 0.5 of the NPC's where the original's is 0.39 (in the dark) and 0.83 where the original's is 0.69 (at the yard's back door, light level 8). The thug there saw a sneaking player from 448 units where the original's sees from 373. The original also stacks the bonus across a load; see [ORIGINAL_ISSUES.md](../ORIGINAL_ISSUES.md).
- **While it sneaks (crouched)**, the light's row and the Sneaking column of the tables give how far it is seen (`StealthVisionScalarTable`, a scale on NPCs' seek distance: 1 in full light to 0.05 at Sneaking 9 in the dark), how wide (`StealthVisionConeScalarTable`, a scale on their view cones, 0.5 to 1) and how much less it is heard (`StealthHearingDistTable`, 8 units a point of Sneaking). Standing, it is seen and heard as anyone.
- **What the sneak HUD reads** ([UI.md](../UI.md), `Perception::sneak_reading`): the light level fills its gauge; its orb reads the nearest alive NPC hating the player that is not yet fighting it (`0x101828b0`, the player's stealth target; `0x10182a90` packs the reading as `m_tgtStealthInfo`): the distance is origin to origin (each NPC's `SetClosestPlayer`, `0x10293a80`, hands it to the player's `SetStealthTarget`). With A the NPC's seek distance, A' what stealth leaves of it (A × the vision scalar) and B 0.7 A', it reads red at 100% within B and nothing beyond A. Between them it reads (A − distance) / (A − B) of 100%, orange within (100 + `StealthMeter_FudgePercent`)% of A' and green beyond (`threat_reading`). rules.txt's 14 becomes 114 as it is read (`0x101e66d3` adds the 100), so the orb is orange within 1.14 A'. Because A' grows with the light on the player, stepping into light turns the orb orange as its percent jumps. Footage of the original shows exactly this: 47 green to 67 orange, 86 orange back to 66 green. (Until 2026-12-08 OpenBL took the fudge as read, so it never showed orange, and it kept A' at 80 units or more, which the code does not: its floor is 0.) Spotted (the "!", `m_bitsCharState` 0x40) is an NPC seeing the player while it sneaks or Obfuscate is up.

## Eyes and ears

Each NPC (`CAI_BaseNPC`, `0x1028fb70`) has an Inspection: its `npc_perception` keyvalue, which nearly every shipped NPC sets (1872 of 1878; 1 to 10, `0x1029aa10`), most of them 3. It picks the NPC's **seek distance** from `feats.txt`'s `Inspection_Vision_Distances` (290 units at 1, 440 at 3, 540 at 6, 2400 at 10) and its **hearing scale** from `Inspection_Hearing_Scalars` (0.71 at 1, 1 at 3, 2 at 10). Its `vision` and `hearing` keyvalues set them instead unless -1 (126 NPCs are blind, `vision` 0, and 134 deaf). `TweakParam` `VISION`, `HEARING` and `NPCPERCEPTION` change the three while the map runs (`ch_temple_1`'s guards fall asleep and wake so), the senses worked out anew at the next look ([squads.md](squads.md#tweakparam)). An NPC made oblivious (a power's hold, a script that cannot be interrupted) neither looks nor listens while it is (`CAI_BaseNPC::PerformSensing`, `0x1026e55a`): what it last saw and heard stands ([squads.md](squads.md#oblivious)). Its view cone is 0.2 (`m_flFieldOfView`, set by the common NPC spawn `0x10298d30`: about 78 degrees each side); a few classes set others (0.5, -0.5, -1), not read.

**Seeing the player** (`CAI_Senses::Look`, `0x1030ff10`; `QuerySeeEntity`, `0x102b4760`):

1. Within how far it looks (`m_LookDist`: 3072, from `CAI_Senses`' constructor, `0x1027cc50`), and its seek distance times the stealth's vision scale (within 70% of it the original also notes the player as close), unless it fights an enemy that has not slipped away (its state Combat, 2 in Troika's numbering, where Source's is 3, and `m_bEnemyWentOccluded` clear) or lately struck by the player (`m_flStealthVisionOverrideTime`, below). An NPC alerted by a noise (state Alert, 3) still sees by stealth. The enemy slips away (`SetEnemyOccluded`, `0x10270180`, from `GatherEnemyConditions`) when out of sight and more than 64 units from where it was last seen; seen again, it is held again. Struck by its enemy, the NPC sees through stealth for 5 seconds (`0x102bef8f`, from its damage handling), hearing its gunfire (`COND_HEAR_COMBAT`) for 1 (`0x102b3c7d`; `0x1028e8b0` sets the time, the later kept). OpenBL: `Perception::set_fighting` (from `NpcCombat`), the enemy taken to be the player whoever the NPC fights, and the 5 seconds for any NPC the player hurts (`World::hurt_npc`).
2. In its view cone (`CBaseCombatCharacter::FinViewCone3dNew`, `0x103264d0`): in front of its eyes, and seen from 40 units behind them (`debug_viewcone_back_dist`), the direction's dot with its facing, times the stealth's cone scale, above its view cone.
3. In clear sight (`FVisible`, the mask `0x2804091`: windows and grates see-through, NPCs in the way not).
4. Not hidden by Obfuscate from it (below).

An NPC's eyes are where `SetDefaultEyeOffset` (`0x10274ca0`) puts them: its model's eye position (the header's, [models.md](../formats/models.md); a citizen's 68.4 units up, the werewolf's 158.2, the first Tzimisce creation's 100), added to where it stands, not turned with it. A model with none (zero) has them three quarters of the way up its class's hull, its mins and maxs added times 0.75: the Tzimisce runners' are 18 units up, crawling or not ([andrei_blood.md](andrei_blood.md#eyes-and-body)). They face its `angles`; what they look at is the middle of the player's box. The fights read the same eyes (`sim::npc_eye`): an NPC seeing another, and its way to the player before it runs up in a melee.

**The unseen cameras** (`npc_VCamera`) look the same way, from their origin, and never hear; always alert, they see by stealth ([cameras.md](cameras.md#its-look)). An `npc_VCameraSecurity` looks through its security camera's cone and sight ([cameras.md](cameras.md#its-unseen-camera)); the security cameras themselves see without regard to stealth ([cameras.md](cameras.md#its-look-1)).

**What they do with it** (`game::NpcCombat`, `game::NpcReactions`): an NPC that hates the player (`player_reaction` `D_HT`, [melee.md](melee.md#npcs-fighting-back)) fights once it sees them; one that hears a noise it cares about turns to it, steps towards it or walks over by its alert level ([reactions.md](reactions.md#noises); each noise carries a class, `sim::noise_class`, which says whose business it is). Fighting, an NPC sees as far as it looks until the player slips away; alerted, it sees by stealth. What they do about the player's crimes and powers (fleeing, suspecting, attacking, the Masquerade) is in [reactions.md](reactions.md). Not built: the hunt after an enemy lost (`SCHED_TROIKA_HUNT_*`), the HUD's sneak icon and light gauge (`client.dll`'s `VStealth` element, `0x100622c0`, with `StealthMeter_FudgePercent`).

## Obfuscate

All of this was read from `vampire.dll`; the addresses are where.

**Hidden from whom** (`0x10146b20`): the Obfuscated player (`Active_Obfuscate` 1 or more *and* its cover holding, `0x10146a80`) is seen only by:
- an NPC with Auspex or Divine Vision in force (`Active_Auspex`, `Active_Divine_Vision`);
- an NPC whose template has `HasTrueSight` (27 templates; Sabbat leaders, Andrei, the Lasombra ...), within its `TrueSightVisionDistance`, origin to origin (0: any distance).

The same test hides it from three things:
- **Sight** (`QuerySeeEntity`, `0x102b4760`).
- **Hearing** (the NPC's `QueryHearSound`, `0x102b35b0`): a sound whose owner is hidden from the NPC is not heard. So an Obfuscated player's steps alert no one. A shot is heard, since firing breaks the cover first.
- **Its notice**: whether it will talk to the player. This is the troika NPC's vt+0x49c (`0x102c21c0`), which `CBasePlayer::PlayerUse` asks of an NPC used (`0x10167a87`) and the use-target search asks of one in view (`0x10167677`). The use icon asks it too (`0x102c0220`: the mouth only when it holds). Refused, the use does nothing (`0x10167a8f` jumps to the end) and no icon shows (code: `sim::World::talk_refusal`, `use_icon`; test: "Use icons: what the map gives, locked or not; computers; someone to talk to" in `tests/test_sim.cpp`). It holds when all of these do:
  - Both alive (vt+0x278), the NPC not unconscious (`IsUnconscious`, `0x10341aa0`). Built: dead.
  - The NPC's +0x1088 set: `WillTalk` (OpenBL's `talks`, as before).
  - The NPC's state's mask (+0x5b64, set per state by `0x1026e3e0`; the states named by the game's own table, `0x1027e660`: Idle 0x31, Combat 0x8f, Alert 0x39, Script 8, Dead, Retreating, Cowering, Oblivious 4, Fleeing 0x85, Hunting and Criminal Suspicion 0x7f) without bit 4: so not fighting, fleeing, retreating, cowering, hunting, oblivious or suspicious. Built: `Perception::fighting`, `Npc::oblivious`, and the game's flight, cowering and suspicion (`World::set_npc_refuses_talk`, from `NpcReactions`). Alert and Script states talk, so an NPC looking into a noise or walking to a scripted mark does.
  - The player not hidden from it (`0x10146b20`), as above.
  - The relationship to the player (vt+0x650) neither `D_HT` (`talks`) nor `D_FR`. OpenBL reads its `player_reaction`.
  - Its flags `NO_DIALOG` (0x80000 of +0x14b8, the first word, which schedules set as they run: the powers' hits and activities, `SCHED_TROIKA_D_MESMERIZE` among them, and `SCHED_TROIKA_FOLLOW`, `_COMFORT`, `_LAUGHING`) and `NO_DIALOG_PERSISTENT` (0x90000000: 0x10000000 of +0x14bc, the second word; Possession's) clear (the flag names at `0x1030cdb0`, `0x1030d198`). Built: an NPC held by a power (`DisciplineVictims::held`, through the same hook) and a possessed one (`will_talk` 0, as before).
  - *Not built:* `0x100b5190` (the entity's +0xf4 byte); the NPC talking with someone else (`0x102c1170`: +0x64c0, +0x64ec or a dialogue partner; OpenBL has one conversation at a time); the player held by a controller NPC (`0x10175180`, +0x1db0); the NPC busy with a discipline (`IsBusyWithDiscipline`, `0x1033e2b0`; no NPC of OpenBL's casts one at the player's use); a global's +0x4ac (`0x1023bd00`: the object `0x1023c020` registers, the one that reads `sv_stepsize`; what +0x4ac holds was not traced).
  - The viewer prints why ("does not notice the player", "will not talk now (busy)").
  - The talk search (`0x10167470`) passes a refusing NPC by: it looks again with a wider trace for one that will talk, else finds none. OpenBL's use search has no such second look. The NPC's own walk-up to a forced conversation asks it on arrival (`0x102a4e98`); OpenBL's walk-up does not (*OpenBL's*: a forced conversation is never refused for the NPC's state).

**Its cover** is a set of bits for what the player does now (`0x10146e20`), tested against a mask for the level (`0x1046bae4`). The player's `SetAnimation` (`0x10164240`) computes the bits each time it runs, from the activity it just picked and the animation asked for.

| Bit | Message | From | Breaks at level |
|---|---|---|---|
| 0x1, 0x4 | Crouching, Standing | `FL_DUCKING`: [sneak mode](movement.md#sneak-mode), which a press of the sneak key toggles. Going down it is set 0.4 s after the press, standing up cleared 0.2 s after | never |
| 0x2 | Moved | `ACT_SNEAK`: moving ducked | 1 |
| 0x8 | Walking | `ACT_WALK` and its strafes, `ACT_WALK_RELAXED` | 1–3 |
| 0x10 | Running | `ACT_RUN`, `ACT_RUNB`, `ACT_RUN_AIM`, `ACT_RUN_RELAXED` | 1–3 |
| 0x20 | Jumping | `ACT_JUMP`, `ACT_HOP`, `ACT_LEAP`, `ACT_LEAP_ASCEND` | 1–3 |
| 0x40 | Using | see below | 1–4 |
| 0x80 | Attacking | see below | 1, 2 |
| 0x100 | Attacking, not a stealth kill | see below | 3–5 |
| 0x200 | Someone can see you | seen in the last 5 seconds | 1–5 |
| 0x400 | Feeding | in a grapple that is not a stealth kill | 1–5 |
| 0x800 | Bumped Object | moved into a character | 1–5 |

The masks are 0xefa, 0xef8, 0xf78, 0xf40 and 0xf00. So level 1 holds only keeping still; 2 and 3 moving crouched (`tutorial_popup_obfuscate3.txt`: "With level two Obfuscate, you will have to be crouched to stay invisible"); 3 and up a stealth kill; 4 moving freely; 5 using things.

Where the bits come from:
- **Moving** is by the activity, so by [how `SetAnimation` picks it](../CAMERA.md): above 5 units a second over the ground; the walk only while the speed and the speed the controls ask for are both within the walk's pace plus 1, the run otherwise. So with the run key down the message is "Running" from the first step. Falling, climbing and swimming are none of these.
- **Using** (0x40), any of:
  - the use key held (`IN_USE` in the buttons, `0x10146e5e`), whether or not anything is used;
  - the use animation (`SetAnimation` asked for 10);
  - something in use (the use entity, `+0x1040`), or a conversation (the dialogue partner, `+0xfe8`, set by `SetDialogPartner`, `0x10107050`; read at `0x1014711d`);
  - an object carried in the physics hand (the weapon's `+0x42c`);
  - an item taken, by use or given by a script (`Inventory_Insert` sets misc flag 0x80, `0x10334f43`, which the cover reads once and clears, `0x101470ed`). A script's `GiveItem` notes it for the player.
- **Attacking** (0x80), any of:
  - the feed key held (button 0x400000, `IN_FEED`);
  - an attack's activity (`ACT_MELEE_ATTACK` and its combo, heavy and crouched forms, `ACT_RANGE_ATTACK1` and its layer, crouched, leaning forms, `ACT_THROW`, `ACT_DRYFIRE_LAYER`);
  - `SetAnimation` asked for an attack (5 or 8).
- **Not a stealth kill** (0x100): set with any 0x80 unless the player is in a grapple of type 3, a stealth kill (`0x10146f5d`), which clears it. So a swing at the air breaks levels 3 to 5 as a blow does. Two things set both bits whatever the grapple (misc flag 0x200000):
  - a weapon fired (`0x10238819`);
  - a discipline cast at someone (`0x101e35d0`, once it has found whom it reaches).
- **Seen** (0x200): each NPC's look tells the player whom it saw, filed by the NPC's disposition (`0x1026a3b3`, `0x1017ff40`). The cover asks every file but the liking one (`0x101471ab`): hate, fear and neutral count, friends do not. The look is the NPC's own sight, so it is only those who see through Obfuscate, or anyone once the cover is broken.
- **Feeding** (0x400): the grapple's victim and slot set, and its type not 3. A zombie's hold is one too.
- **Bumped** (0x800): the player's move touched a character (`0x10147690` from the move's touch list sets misc flag 0x100; props do not count), unless a stealth kill is under way or an attack bit is set.

**Breaking** (`0x10147710`, each frame while Obfuscate is up). When a breaking bit is set and the cover holds:
- `D_ObfuscateBroke_Emitter` on `Bip01 Spine` for 10 seconds;
- the message for the lowest breaking bit, the 30th infobar type on (`Obfuscate_Failed_*`), after `UIHudObfFeedbackStrs`' "Level Two Obfuscate Failed: ";
- the time it may come back: now plus `rules.txt`'s `Obfuscate_Info/Obf_Broke_Reset_Delay` (2.5 s). It is set once, as the cover goes.

The cover stays broken while any breaking bit is set. It is back the first frame none is and that time has passed. So walking for three seconds and then stopping brings it back at once; one use of something brings it back 2.5 seconds later. OpenBL had restarted the delay every frame the break went on, until 2026-12-12.

Broken, the discipline stays on: its translucency and overlay go on ([disciplines.md](disciplines.md#obfuscate)), and its blood is spent. What changes is that NPCs see and hear the player, and the HUD's mask goes (the player's `m_bitsCharState` bit 1 is this same test, `0x1018186c`).

**A stealth attack** (`rules.txt`'s `Obfuscate_Info`, "Stealth Attack"): a melee blow from the cover does more. A break whose breaking bits include an attack (0x80 or 0x100) sets the player's misc flag 0x100000 (`0x10147811`). The cover's bits clear it the first time they hold no attack (`0x1014720c`), so it lasts while the swing that broke the cover goes on. A melee blow landing meanwhile (`MeleeHit`, `0x102579f0`) multiplies its final damage by `Obf_StealthAtk_Bonus_Percent<level>` over 100 (`0x10257eba`; the getter, `0x101e8f20`, reads the active level) and clears the flag, so only the first blow gains. The shipped file: 0, 0, 150, 200 and 300; `vampire.dll`'s default is 200 for each (`0x10146608`). So a swing from Obfuscate 3 does half again as much, from 5 three times as much. A stealth kill (levels 3 to 5) keeps the cover and so takes none; at levels 1 and 2 any attack breaks it. Shots and disciplines break the cover too and set the flag, but no shot reads it. *OpenBL's:* the original multiplies by the percent as it is, so a percent of 0 makes the blow do nothing. That is the shipped levels 1 and 2, and a blow landing after Obfuscate ran out ([ORIGINAL_ISSUES.md](../ORIGINAL_ISSUES.md)); OpenBL takes 0 as no change (`sim::stealth_attack_scale`). The viewer notes an attack for as long as the swing plays (`fighter_.current()`), as the original's attack activity lasts; until 2026-12-20 only the press counted. Code: `Perception::take_stealth_attack`, the viewer's `resolve_blow`. Test: "Perception integration: a swing that breaks Obfuscate's cover is a stealth attack, its bonus by the level" in `tests/test_perception.cpp`.

**Starting it** (`0x101467b0`, `Active_Obfuscate`'s `ObfuscateCanInc`): the cover's own test at the level about to go on (its dots, as it is passive; 1 otherwise). It runs the break above, message and effect too, and Obfuscate starts only if the cover holds after. Refused, it plays `Obfuscate_Unhidden.wav` and no blood is spent. So:
- level 1 to 3 will not start while walking, and none will start within 5 seconds of being seen;
- none will start within the reset delay of a break, though nothing breaks it now (then the sound alone).

Up already, the test is skipped. OpenBL had asked only that no NPC saw the player at that moment, until 2026-12-12.

**Its timer** (`0x10147218`, `0x10147430`): it runs only while a bit of 0x5fa is set (moving, using, attacking, feeding). Keeping still the player is "lurking" and the time stands (`Character::lurking`, which `run_disciplines` heeds), as `stats.txt`'s help says. Changing, it sends "Lurking: Obfuscate Timer Paused" or "Obfuscate Timer Running" (the infobar types `Obfuscate_Paused` and `Obfuscate_Running`).

The gameplay footage (`docs/gameplay_footages/obfuscate.mp4`, not in the repository) shows the messages: "Level Two Obfuscate Failed: Running" standing up and running at level 2, "Lurking: Obfuscate Timer Paused" and "Obfuscate Timer Running" as the player stops and moves crouched; at level 4 moving never fails.

*OpenBL's:*
- The moving bits come from the player's speed, wish speed and state by `SetAnimation`'s rule, not from an activity kept by the sim. Off the ground by a jump is "Jumping" until landing.
- The viewer tells the sim what the sim cannot see: the use and feed keys held, a computer in use, a swing, a shot, a stealth kill under way (`Perception::note_player_action`, `note_stealth_kill`).
- Bumping is moving, or trying to, with an NPC standing within 34 units, not the move's own touch.
- A break plays `Obfuscate_Unhidden.wav` and the cover's return `Obfuscate_Hidden.wav` (the discipline's `Snd_Extra` sounds); where the original plays them on a break was not found.

*Not built:*
- The rest of the NPC's notice test above.
- The stealth-kill bonuses (`Obf_StealthAtk_Bonus_Percent3`..`5`: 150, 200, 300%): loaded by the original, no reader found.

Code: `Perception::update_cover`, `sees_through`, `hears` in `src/sim/perception.cpp`; the start in `activate_discipline` (`src/sim/disciplines.cpp`). Tests: "Perception integration: an NPC sees the player in front, hears it behind; Obfuscate hides it" and "... Obfuscate 1 breaks as the player walks, and the HUD says why" in `tests/test_perception.cpp`.
