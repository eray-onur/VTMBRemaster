# Perception

What NPCs see and hear of the player: noises and how far they carry, the player's stealth in the dark, each NPC's eyes and ears, and Obfuscate's cover. Code: `openbl/sim/perception.hpp` (`sim::Perception`, run by `World::advance` every tenth of a second of world time; `World::make_noise`); tests: `tests/test_perception.cpp`. The original's is `vampire.dll`'s Source AI senses (`CAI_Senses`) with Troika's stealth rules on top; the addresses below are `vampire.dll`'s.

## Noises

`vdata/system/sound_volume_table.txt` gives each kind of noise a level (`SoundTypes`, 34 kinds in the order of the table at `0x10597c48`), each level how far an average human hears it (`VolumeLevels`, units) and whether the world stops it (`OccludedVolumeLevels`): sneaking 180 units, walking, running, jumping, an NPC hurt 240, feeding on someone 240, gunshots and explosions 1200 through walls, a door 500 through walls, physics and bullet impacts 100 to 500. `MiscData`'s `PLAYER_RUN_SPEED` (128) parts walking from running.

**The player's noise** (`0x1016b480`): one sound, made anew as it moves: crouched and moving `PLAYER_FOOTSTEP_SNEAK`, faster than 128 units a second `PLAYER_FOOTSTEP_RUN`, else `PLAYER_FOOTSTEP_WALK`, in the air from a jump `PLAYER_JUMP`, on landing `PLAYER_LAND_SOFT`; standing still none. Louder takes over at once; quieter only as the old one falls, 250 units a second. (The original picks the landings by player states it keeps, `0x1db4` 8, 10 and 11, not read; OpenBL makes every landing a soft one.)

**Other noises** OpenBL makes: feeding on someone (`PLAYER_AGGRESSIVE_FEED`, `Player::begin_feeding`), an NPC hurt (`NPC_TAKE_DAMAGE`, `World::hurt_npc`), the player's shots (`PLAYER_GUNSHOT_BASE`). Not yet: impacts, doors, physics, explosions, NPCs fleeing.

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
- **Sneaking:** the player's `Sneaking` feat (Dexterity + Stealth), at most 10.
- **While it sneaks (crouched)**, the light's row and the Sneaking column of the tables give how far it is seen (`StealthVisionScalarTable`, a scale on NPCs' seek distance: 1 in full light to 0.05 at Sneaking 9 in the dark), how wide (`StealthVisionConeScalarTable`, a scale on their view cones, 0.5 to 1) and how much less it is heard (`StealthHearingDistTable`, 8 units a point of Sneaking). Standing, it is seen and heard as anyone.
- **What the sneak HUD reads** ([UI.md](../UI.md), `Perception::sneak_reading`): the light level fills its gauge; its orb reads the nearest alive NPC hating the player that is not yet fighting it (`0x101828b0`, the player's stealth target; `0x10182a90` packs the reading as `m_tgtStealthInfo`): with A the NPC's seek distance, A' what stealth leaves of it (A × the vision scalar, 80 units at least) and B 0.7 A', red at 100% within B, nothing beyond A, between them (A − distance) / (A − B) of 100%, orange within `StealthMeter_FudgePercent` (rules.txt, 14) of A', which the shipped number puts inside B (`threat_reading`). Spotted (the "!", `m_bitsCharState` 0x40) is an NPC seeing the player while it sneaks or Obfuscate is up.

## Eyes and ears

Each NPC (`CAI_BaseNPC`, `0x1028fb70`) has an Inspection: its `npc_perception` keyvalue, which nearly every shipped NPC sets (1872 of 1878; 1 to 10, `0x1029aa10`), most of them 3. It picks the NPC's **seek distance** from `feats.txt`'s `Inspection_Vision_Distances` (290 units at 1, 440 at 3, 540 at 6, 2400 at 10) and its **hearing scale** from `Inspection_Hearing_Scalars` (0.71 at 1, 1 at 3, 2 at 10). Its `vision` and `hearing` keyvalues set them instead unless -1 (126 NPCs are blind, `vision` 0, and 134 deaf). Its view cone is 0.2 (`m_flFieldOfView`, set by the common NPC spawn `0x10298d30`: about 78 degrees each side); a few classes set others (0.5, -0.5, -1), not read.

**Seeing the player** (`CAI_Senses::Look`, `0x1030ff10`; `QuerySeeEntity`, `0x102b4760`):

1. Within how far it looks (`m_LookDist`: 3072, from `CAI_Senses`' constructor, `0x1027cc50`), and its seek distance times the stealth's vision scale (within 70% of it the original also notes the player as close), unless it fights an enemy that has not slipped away (its state Combat, 2 in Troika's numbering, where Source's is 3, and `m_bEnemyWentOccluded` clear) or lately struck by the player (`m_flStealthVisionOverrideTime`, below). An NPC alerted by a noise (state Alert, 3) still sees by stealth. The enemy slips away (`SetEnemyOccluded`, `0x10270180`, from `GatherEnemyConditions`) when out of sight and more than 64 units from where it was last seen; seen again, it is held again. Struck by its enemy, the NPC sees through stealth for 5 seconds (`0x102bef8f`, from its damage handling), hearing its gunfire (`COND_HEAR_COMBAT`) for 1 (`0x102b3c7d`; `0x1028e8b0` sets the time, the later kept). OpenBL: `Perception::set_fighting` (from `NpcCombat`), the enemy taken to be the player whoever the NPC fights, and the 5 seconds for any NPC the player hurts (`World::hurt_npc`).
2. In its view cone (`CBaseCombatCharacter::FinViewCone3dNew`, `0x103264d0`): in front of its eyes, and seen from 40 units behind them (`debug_viewcone_back_dist`), the direction's dot with its facing, times the stealth's cone scale, above its view cone.
3. In clear sight (`FVisible`, the mask `0x2804091`: windows and grates see-through, NPCs in the way not).
4. Not hidden by Obfuscate from it (below).

OpenBL's NPCs' eyes are 64 units above their feet, facing their `angles`; what they look at is the middle of the player's box.

**What they do with it** (`game::NpcCombat`, `game::NpcReactions`): an NPC that hates the player (`player_reaction` `D_HT`, [melee.md](melee.md#npcs-fighting-back)) fights once it sees them; one that hears a noise it cares about turns to it, steps towards it or walks over by its alert level ([reactions.md](reactions.md#noises); each noise carries a class, `sim::noise_class`, which says whose business it is). Fighting, an NPC sees as far as it looks until the player slips away; alerted, it sees by stealth. What they do about the player's crimes and powers (fleeing, suspecting, attacking, the Masquerade) is in [reactions.md](reactions.md). Not built: the hunt after an enemy lost (`SCHED_TROIKA_HUNT_*`), the HUD's sneak icon and light gauge (`client.dll`'s `VStealth` element, `0x100622c0`, with `StealthMeter_FudgePercent`).

## Obfuscate

**Starting it:** `Active_Obfuscate`'s `ObfuscateCanInc == 1` holds only while no NPC sees the player (`Character::watched`).

**Hidden from whom** (`0x10146b20`): the Obfuscated player (`Active_Obfuscate` 1 or more, and its cover holding, `0x10146a80`) is seen only by an NPC with Auspex or Divine Vision in force (`Active_Auspex`, `Active_Divine_Vision`), or whose template has `HasTrueSight` (27 templates; Sabbat leaders, Andrei, the Lasombra ...), within its `TrueSightVisionDistance` (0: any distance).

**Its cover** (`0x10146e20` and `0x10147710`): what the player does each moment, as bits, against a mask for the level (`0x1046bae4`). The bits are named by `infobartypes.txt`'s `Obfuscate_Failed_*` messages (30 on, in their order: the message for the lowest breaking bit is the one sent), whose texts are `strings.txt`'s `Infobar_Strings` 30–41 after `UIHudObfFeedbackStrs`' "Level Two Obfuscate Failed: ":

| Bit | | Breaks at level |
|---|---|---|
| 0x1, 0x4 | crouching, standing (still) | never |
| 0x2 | moving crouched ("Moved") | 1 |
| 0x8, 0x10, 0x20 | walking, running, jumping | 1–3 |
| 0x40 | using something | 1–4 |
| 0x80 | attacking | 1, 2 |
| 0x100 | attacking someone, not a stealth kill | 3–5 |
| 0x200 | someone saw the player in the last 5 seconds ("Someone can see you") | 1–5 |
| 0x400 | feeding | 1–5 |
| 0x800 | bumping into something ("Bumped Object") | 1–5 |

So level 1 holds only standing still; 2 and 3 only moving crouched (`tutorial_popup_obfuscate3.txt`: "With level two Obfuscate, you will have to be crouched to stay invisible"), 3 also stealth kills; 4 moving freely; 5 also using things; nothing holds while feeding, bumping into something or being seen. The gameplay footage (`docs/gameplay_footages/obfuscate.mp4`, not in the repository) shows the original's messages: "Level Two Obfuscate Failed: Running" standing up and running at level 2, "Lurking: Obfuscate Timer Paused" and "Obfuscate Timer Running" as the player stops and moves crouched; at level 4 moving never fails (the one "Level Four ... Running" in it comes before Obfuscate is turned on at 4, a level 2 still running after the sheet raised it).

Broken, it shows `D_ObfuscateBroke_Emitter` on the player's spine, plays `Obfuscate_Unhidden.wav` (`Snd_Extra2UI`) and sends the message; it stays broken while what breaks it goes on, and comes back `rules.txt`'s `Obfuscate_Info/Obf_Broke_Reset_Delay` (2.5 s) after, with `Obfuscate_Hidden.wav`.

**Its timer** (`0x10147218`, `0x10147430`): it runs only while the player does any of 0x5fa (moving, using, attacking, feeding); keeping still the player is "lurking" and the time stands (`Character::lurking`, which `run_disciplines` heeds), as `stats.txt`'s help says. Changing, it sends "Lurking: Obfuscate Timer Paused" or "Obfuscate Timer Running" (`Infobar_Strings` 63, 64).

OpenBL notes using (`World::use`), attacks (melee swings and shots), attacks that strike someone (a blow or a shot hitting an NPC; a stealth kill, [stealth_kills.md](stealth_kills.md), is an attack but not one of these), feeding, being seen (by its perception: only by those who see through Obfuscate, or once the cover is broken), and bumping, which it takes as moving against an NPC standing within 34 units (the original's is any touch, props too). The original's "seen" comes from lists it keeps of four kinds (`0x10003977`, not read). The stealth-kill bonuses (`Obf_StealthAtk_Bonus_Percent3`..`5`: 150, 200, 300%) are loaded by the original but no reader of them was found.
