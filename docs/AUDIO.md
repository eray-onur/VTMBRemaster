# Sound

How the game's sounds play: the music and ambience of sound schemes, the sounds placed in maps, and how far and from where each is heard. Code: `openbl/sim/sound.hpp` (the server: what a map plays, schemes, `ambient_generic`), `openbl/game/sound_player.hpp` (the client: playing that on the mixer), `openbl/audio/mixer.hpp` and `openbl/audio/spatial.hpp`, and `openbl/formats/sound_scheme.hpp`. Tests: `tests/test_sound.cpp`, `tests/test_wav.cpp`. File formats are in [formats/audio.md](formats/audio.md).

Everything here was read from the original binaries: `vampire.dll` for the schemes (`CSoundScheme`, its parser at `0x1022a930`, its think at `0x1022b300`), their manager (`CSoundSchemeManager`, the static at `0x10750d78`) and `ambient_generic` (`0x101ac000`–`0x101ae000`); `engine.dll` for how loud a sound is at a distance (`0x2011a0b0`).

## The server's sounds

As in the original, the server decides what plays and the client plays it. Each map's `sim::World` keeps a table of the sounds playing: the file, the entity it is heard from (or a point), its volume, sound level, pitch, and whether it loops. The client (`game::SoundPlayer`) starts what is new in the table, stops what has left it, and sets every sound's gains each frame. A sound played once leaves the table after its file's length at its pitch, read from the file's headers (`formats::wav_info`, `formats::mp3_seconds`), as the original's server asks the engine for a sound's duration. A sound whose file marks a loop stays until it is stopped. An entity removed takes its sounds with it. A sound can be heard some height above its entity (an NPC's voice from its eyes). An NPC's voice outside a conversation (`World::say`, [`PlayDialogFile`](formats/dialogue.md#talkers-inputs-and-outputs)) is one sound at a time, as the original's voice channel holds one: the next cuts it short. Other sounds can be put on an entity's channel the same way (`World::play_on_channel`): a new sound there stops the last, unless the last is the same sound still playing, as the engine's `SND_PickDynamicChannel` has it. The Tzimisce runners' steps, breath and grunts share their body channel ([andrei_blood.md](scripting/andrei_blood.md#sounds)). Sentence groups (`scripts/sentences.txt`, `SPI_DIES` for `SPI_DIES0` and `SPI_DIES1`) play one of their sounds at random on the voice channel, as `SENTENCEG_PlayRndSz` does (`sim::play_sentence`): the first Tzimisce creation's voice ([tzimisce.md](scripting/tzimisce.md#its-voice-and-steps)). Another map (a level change, a loaded game) stops everything the last one played; going back to a map plays its loops again from the start.

Sound files are named under `sound/` with the data's own capitals and backslashes. 77 of the 1,582 files the 147 scheme files name, and 88 of the files `ambient_generic` entities name, are not in the shipped data; they play nothing, as in the original. (Nearly all of these lack the file under any extension, so OpenBL does not look for an `.mp3` in place of a missing `.wav`; the loops worth having back are [Restored Sounds](#restored-sounds).)

## Sound schemes

155 `ambient_soundscheme` entities name the 147 scheme files (`sound/schemes/*.txt`); four maps name five that do not exist, and `sp_taxiride`'s names none. A scheme has up to four looping tracks and any number of random sounds.

| Block | Keys (default) |
|---|---|
| `SchemeParams` | `RandomSoundCount` (2; held to 0..6), `RoomDSP` (0; 0..255) |
| `Ambient`, `Music`, `Combat`, `Alert` | `Filename`, `Volume` (50, as hundredths), `Dry` (1), `NoPause` (0) |
| `RandomSound` | `Filename`, `Volume` (20), `Frequency` (10), `PitchMin` and `PitchMax` (100), `AudibleRadius` (1600), `DistMin` (800), `DistMax` (1400), `HeightMin` and `HeightMax` (20), `AngleMin` (0), `AngleMax` (360), `Dry` (0) |

`Dry` is sound flag 0x800 (no room effects; `ambient_generic`'s `flag_no_sfx` sets the same bit) and `NoPause` 0x2000 (plays on while the game is paused). A random sound's `NoPause` sets the bit on the `Combat` track instead, a slip in the parser; it changes nothing that plays.

**Turning on and off.** A scheme with `start_enabled` fades in over 2 s when the map starts. Its `FadeIn` and `FadeOut` inputs take seconds (at least 0.5). The 29 maps whose outputs switch schemes use only these two inputs. Entering a map again fades its enabled scheme in again, as the original does when it restores a map.

Only one scheme is on at a time. A `FadeIn` on a scheme that is on already does nothing (`0x1022b590`). On any other, the manager first turns all the rest off (`0x10229270`, each by `0x1022b660`: its think stops and it counts as off), so a scheme that another replaced can be faded in again, and its own `FadeOut` does nothing until then. (Until 2026-12-31 OpenBL left the replaced one on. Prelude II's church goes back to its first scheme after the visions, that `FadeIn` was ignored, and the vision's fight music played on.)

**The tracks.** One manager holds four track slots, ambient, music, combat and alert, for all the map's schemes; the last scheme to fade in owns them. Each slot keeps a volume, a target, a full volume (the scheme's `Volume`) and a rate (the full volume over the fade time). A scheme fading in hands each slot its track:

- the same file as the slot already plays (compared as written): it plays on, its target and full volume set to the new scheme's. A lower volume is reached at once, as the slot holds the volume to its full volume;
- another file: the old track moves to a list of tracks fading out at its rate, and the new one fades in from silence;
- none, or volume 0: the slot's track fades out.

`FadeOut` fades all four out. A track fading out is stopped once it and its target are below 0.01. Tracks are played on the player, heard everywhere, looping (flags 0x101, 0x100 being the loop flag).

**Combat music.** One of the three music tracks plays at a time, but for the fades between them: one that reaches silence with silence as its target is stopped (`0x10229090`), and begins from its start when it is wanted again. So the combat track starts with the fight, and the calm one starts over after it. Every frame the manager picks a mood and sets the targets: calm fades the music up to its full volume and the combat and alert tracks down; combat (mood 2) fades the combat track up; alert (mood 3) the alert track. The original's mood (`0x10228a80`) is alert, before anything else, through the heightened alert that follows a police chase ([scripting/reactions.md](scripting/reactions.md#cops)); failing that, combat while the player has struck or been struck within `soundscheme_combat_music_time` (15 s), while cops or hunters are in pursuit, while a controller NPC of class 3 drives them (the frenzy's, `0x10175180`), while a police response to them is pending (`0x1017f790`), or while NPCs fight them; otherwise calm. OpenBL counts the heightened alert for alert, and for combat a blow by or on the player, a shot fired, any NPC alive fighting the player, and the cops' and hunters' pursuit. *Not built:* a frenzy in which nobody fights yet, and a police response still pending, leave the music calm in OpenBL. A change of mood fires `events_world`'s `OnCombatMusicStart`/`End` and `OnAlertMusicStart`/`End`. In combat the original also calls an engine function with 0.92 (1 otherwise); what it changes is not read. *OpenBL's:* a fighter the map has hidden or stopped (`ScriptHide`, a dead boss's stand-in) keeps no fight's music on (`NpcCombat::seeing_anyone`, 2027-01-02). *OpenBL's* (2027-01-02, the owner's report): the schemes' combat track stays off while the map itself plays a fight's music (an `ambient_generic` whose file has `combat` in its name), as `hw_cemetery_1` does in its quest's last 50 seconds: two played at once.

**Random sounds.** An enabled scheme thinks every 0.1 s. If fewer random sounds are playing than its `RandomSoundCount` (all schemes' sounds counted together), it tries its next random sound in turn: if that one is not already playing, it plays when `RandomInt(1, 1000)` is below its `Frequency` (`soundscheme_randomness` 1000). So each of *n* sounds is tried every 0.1 *n* seconds, with a chance of (`Frequency` − 1) in 1000. It plays at the player's position moved `DistMin`..`DistMax` units across the ground along a world yaw of `AngleMin`..`AngleMax`, at a height between the scheme entity's less `HeightMin` and plus `HeightMax`, at a pitch of `PitchMin`..`PitchMax` percent, heard as far as `AudibleRadius`. It counts as playing for its file's length and 0.2 s more.

## ambient_generic

1,380 in the maps. As Half-Life's and Source's, with Bloodlines' additions:

- `message`: the sound. `health`: volume 0..10 (default 10). `radius`: heard this far (default 1250); spawnflag 1 plays it everywhere. `pitch`: percent.
- spawnflag 16 starts it silent; spawnflag 32 makes it a one-shot. Otherwise it is "looping": on until stopped. Only a looping one starts with the map (`0x101ac930` sets `m_fActive` without spawnflag 16 and with the looping flag, +0x4bd); a one-shot waits for `PlaySound` even without spawnflag 16. OpenBL played those as the map loaded, so the prince's monologue (`Regent_monologue` in `sp_endsequences_b`) was heard over every ending in that map, at the owner's report on 2027-01-02. The other four are `hw_cemetery_1`'s two gate bangs, `ch_lotus_1`'s `sound_kiki_help` and `sp_giovanni_2a`'s `snorting`. Being hidden does not keep a looping one from starting, as far as read (`Activate`, `0x101ac9c0`, does not ask); no map of the original's has one, the Unofficial Patch's have 40. The file itself loops only if it marks a loop (51 WAVs do) or `flag_force_looping` is set (193 entities; loop flag 0x100). A looping entity whose file does not loop plays the file once and stays on.
- `fadein`, `fadeout`: seconds for the full volume range, in steps every 0.2 s of `int(20 / seconds)` hundredths (vampire.dll converts them so; over 20 s the step is 0 and there is no fade). A fade in starts from `volstart` (0..10).
- `SourceEntityName`: heard from that entity (a brush entity from its middle, moving with it).
  Killed, the ambient_generic takes its sound with it wherever it is heard from (`CAmbientGeneric::UpdateOnRemove`; `Sound::owner`): the Ocean House's `Elev_Fall_Sound`, heard from the falling cage, stops as the crash relay kills it.
- Inputs: `PlaySound` (a looping sound starts; a one-shot starts again from the beginning), `StopSound` (fading out if it has a fade out), `ToggleSound`, `Volume` (0..10), `FadeIn` and `FadeOut` (seconds).
- `flag_no_sfx` is dry (0x800), `flag_no_voice_duck` 0x1000 (not lowered under speech), `flag_skip_collide` 0x200. `sound_event`, `sound_event_level` and `sound_event_owner` make NPCs a noise ([below](#its-noise-for-npcs)). The pitch and volume LFOs and spin up/down are 0 in every map but one and are not run.

### Its noise for NPCs

Each time an `ambient_generic` starts (`ToggleSound`, `vampire.dll` `0x101ad470`, from `0x101ad789`), a non-zero `sound_event` puts a noise in the world for NPCs to hear (`CSoundEnt::InsertSound`, `0x101bac90`; [perception.md](scripting/perception.md#noises)):

- **Its class** is `sound_event`'s `SOUND_` bits (`m_nSoundEvent`, +0x4cc): 1 combat, 2 world, 4 player, 8 danger, and so on.
- **Its owner** is the entity named by `sound_event_owner` (+0x4d4, looked up by name until found, `0x101ad9a0`; `!player` is the player). Without one only `CARCASS` (0x20) and `DANGER_SNIPERONLY` (0x800) are made; any other prints "%s has invalid NPC sound event parameters" and makes nothing.
- **Its volume** is `VolumeLevels`' entry for `sound_event_level` (+0x4d0), held within 1 and 3: 180, 240 or 1200 units for an average human.
- **It lasts** the sound file's length, at least 1 s (the engine's `GetSoundDuration`), and NPCs hear it at each think while it lasts. It is never occluded: the call's occlusion flag is 0, which `CanHearSound` reads (`0x1030f89c`).
- **It comes from** where the sound plays.

A noise owned by the player is the player's: stealth's hearing distance comes off it, and Obfuscate hides it. Eleven ambients set `sound_event`:

- `sm_warehouse_1`'s four `sneak_barrier_*` and two `force_noise*`: world noises owned by the player, at level 3.
- `la_museum_1`'s `sound_glass_06`: a combat noise owned by the player, at level 3.
- The museum's `sound_glass_01` to `_03` (`_03` is the lab window before Pisha's fetish) and `sm_warehouse_1`'s `fakesnd_conversation_1`: player noises with no owner, so the original makes nothing for them and OpenBL keeps it so.

Code: `AmbientGeneric::sound_event` (`src/sim/sound.cpp`) and `Perception::insert_noise`. A loaded game's sounds played again make no noise.

## Footsteps

The player's steps are `vampire.dll`'s step sound update (`0x1011e940`, Source's `UpdateStepSound` with Bloodlines' figures; `Player::step_sounds`):

- A step can come once its timer has run out (it counts down every move, on the ground or not, `0x1011f520`), moving across the ground: on it, or off it in water. Walking is under 220 units/s; the walk threshold is 120. Crouched, on a ladder or in water both are lower, 80 and 60, and every wait is 100 ms longer.
- On the ground the next step comes after 400 ms walking or 300 ms running; 800 ms below 100 units/s across the ground. The run (188.5 forward, the original's too) is under 220, so on foot the player only ever takes walking steps.
- Its volume: 0.2 walking, 0.5 running; on dirt (`gamematerial` D) 0.25 and 0.55, on vents (V) 0.4 and 0.7; crouched ×0.35; then × `footstep_pc_vol` (0.5).
- On dry ground it plays only while a movement key is held, or when moving faster than a walk (sliding). On a ladder or in water no key is asked for.
- Feet take turns, a left step then a right one: one of the surface's `stepleft` or `stepright` files at random, at a pitch of 95 to 105 (`PlayStepSound`, `0x1011e430`), heard at 75 dB.

The surface is what the ground trace hits: the brush side's or displacement's texinfo, its material's `$surfaceprop` (the map's pakfile first, a patch material's base), looked up in `scripts/surfaceproperties.txt`. That file lists a surface's sounds as repeated keys, one file each; `base` starts a surface from another's keys (its own keys replace the base's), and `default`'s keys go into every surface lacking them; a material without `$surfaceprop` is `default`.

**Water** (the levels are the movement's, [movement.md](scripting/movement.md#water)). Ankle-deep (level 1) the steps are the `water` surface's whatever lies under, at full volume (×`footstep_pc_vol`, 0.5), every 400 ms walking or 300 running, plus water's 100. Waist-deep or more (wading, swimming, under water too) they are `wade`'s, at full volume, every 600 ms and the 100. Of four wading steps one is put off a move: a counter the original keeps for everyone (`0x1070b898`) lets the step through on three counts and returns at the fourth without setting the timer. OpenBL had played the water's own surface at the ground's volumes (0.1), and on the ground only, so a wade along a sloping bed, where the player leaves the ground for a move or two at a time, kept losing steps.

**Jumping and landing.** The take-off steps on the floor at 0.5 (`CheckJumpButton`, `0x10122853`), whatever the keys. A landing (`CheckFalling`, `0x10125db0`) is reckoned by the speed down as the move began (`m_flFallVelocity`, set at the start of each move off the ground, `0x10127633`), and only if that is more than nothing. Slower than a jump's own landing it steps 0.25 loud. That threshold is `sqrt(2 · sv_gravity · sv_jump_boost)` (200) plus the jump skill's vertical part times `BaseJumpVelocity`, which `SetupMove` zeroes (`0x1018660e`), and at least `fall_threshold` (200). Faster, in water it is as loud as the speed is of the safe fall's (`sqrt(2 · sv_gravity · SafeFallDist)`, 620), with no damage. On land it is 1.0 past the safe fall (with its damage), 0.85 past half of it, 0.65 past 200, else 0.5, which only a floating floor reaches (173 off the speed; not built). The step timer then starts over, the regular step comes if it would, and the landing's own step plays on the floor (under the water too) at that volume, without `footstep_pc_vol`. *OpenBL's:* coming back down slower than 100 units a second after leaving the ground rising, not by a jump, is no landing. That happens when walking into a steep face, a kerb's bevel or a wall's foot, which turns the speed up it for a move or two, and the original's rule would step every few frames along the face. Waist-deep there is no landing check, as in Source.

**On a ladder** (move type 10; `Player::step_sounds` from `ladder_move`'s path) the steps are the `ladder` surface's, 0.35 loud (crouched ×0.35) times `footstep_pc_vol`, and come every 450 ms: the 350 the ladder sets and the 100 a ladder adds (`0x1011eb06`, `0x1011ec9c`). Held still on the rungs the speed is nothing, so no step comes; moving again, up or down, the next comes as soon as its timer allows. The original asks for speed across the ground there too (`0x1011ea82`), which on an upright ladder is only the view's slant off the rungs' normal; *OpenBL's:* any speed.

**NPCs** step on their models' animation events (`CAI_BaseNPC::HandleAnimEvent`): 2050 and 2051 a normal step, 2052 and 2053 a heavy one (`0x1026d460`). The foot is picked at random, the surface's `stepleft` or `stepright`. With `footstep_npc_use_templates` (1) the volume and the distance it is heard are the stat template's `NormalFootfallVol` and `NormalFootfallDist` (heavy: `HeavyFootfallVol`, `HeavyFootfallDist`), else `footstep_normal_vol` 0.5 over `footstep_normal_dist` 256 (heavy: 0.85 over 512); the distance becomes a sound level as a radius does. OpenBL fires them from the sequences `game::NpcActions` plays (fights, reactions), looping or not; NPCs standing idle or moved by nothing else do not step.

## Effects

**Folder schemes.** `vampire.dll` reads `vdata/system/sndscheme_*.txt` for sound names and finds the files by folder: Weapons (`sound/weapons/melee|ranged|ejection/...`), Usable (`usable/openable`, `usable/switches`, `usable/computers`) and Character (`character/female|male|monster|animal/...`). A sound `name` in a folder is `<name>.wav`, or one of `<name>_1.wav`, `<name>_2.wav`, ... picked at random (`RandomInt(1, n)`); a folder that lacks it falls back to its parent's (a baton has no swish: `weapons/melee/swish_N`). `World::scheme_sound`.

**Items** name their own sounds in `SoundData` blocks: the item's (`pickup`, `swish`), each activation's (`attack`, `attack_npc`, `empty`, `deploy`, `put_away`, `fidget`, `botch`, `stealth_kill_success`, ...) and the magazine's (`reload`, `reload_npc`), each with `sound1`, `sound2`, ... to pick from. `vampire.dll` pairs each with a scheme name (`reload_npc` with `Reload`), the fallback to the item's `sound_group` folder; OpenBL plays the `SoundData` files only. Played: the player's guns' `attack` and `empty`, `reload`, the melee weapon's `attack` (its swish) as a swing begins, `deploy` when readied from the weapon menus, `pickup` when picked up; NPCs' `attack_npc` as they shoot or swing.

**Impacts.** A weapon's `impact_snd_group` (fist, blade, metal, wood, bullet) names the keys of the surface struck: `<group>_<soak|norm|crit>_impact` (vphysics builds them as `%s_%s_impact`). Characters are heard as the `flesh` surface; bullets striking the world as the surface hit's `bullet_norm_impact`. The effect's `kind` picks among norm, soak and crit ([damage.md](scripting/damage.md#impact-effects)). OpenBL plays crit for a blow that does damage and for a stake, norm for a shot that does and for a blow that gets through a block, soak for what does none.

**Doors and switches** use their `soundgroup` (`standard_door`, `metal_chest`, `small_metal_switch`, ...). Doors under `usable/openable/<group>`: `open` as one starts to open, `swing` as it starts to close, `close` once shut, `locked` used while locked. This is OpenBL's reading of the names (and of the movers' own pairs: `func_movelinear` entities name `open` or `swing` as their start sound and `close` as their stop sound); where in the door's motion `vampire.dll` plays them is not read. `func_button` plays its group's `on` as it goes in and `off` as it comes back out, neither with spawnflag 8192 (`vampire.dll` `0x100c9560`, `0x100c97c0`; its `sounds` key is not read, only worldspawn's is), and its `locked_sound` when used locked; `prop_button` its group's `on` when a state is set and `off` pressed locked; `prop_switch` `on` and `off` as it turns ([scripting/props.md](scripting/props.md)). A brush entity's sounds are heard from the middle of its model's box, which is about the entity's origin (a turning door's is its hinge), moved as the entity has moved.

**NPC voices.** An NPC's voice folder is its `soundgroup`, else its stat template's `SoundGroup`, under `character/<gender>/` (or `monster`, `animal`, the other gender's, wherever the group is). Its gender is the template's `Gender`; for `Male, Female`, OpenBL takes it from the model (a woman's model path says `female`, `prostitute`, `stripper` or `_girl`). Hurt it plays `pain`, killed `death`.

**Disciplines.** Each discipline in `stats.txt` names `Snd_ActivateUI`, `Snd_MaintainUI` and `Snd_DeactivateUI` (Fortitude and Obfuscate also `Snd_Extra1UI`..`Snd_Extra3UI`, its soaks and hiding). OpenBL plays the activation sound as a power starts or is renewed, the maintain sound looping while it lasts (from the load on, if a save was made under it), the deactivation sound as it ends; all in front, at full volume. Obfuscate's loop is silent while its cover is broken, and starts again as it comes back ([perception.md](scripting/perception.md#obfuscate); OpenBL's, the owner's wish; what the original does then was not traced). That the maintain sound loops (its files run about 10 s, without loop marks, against powers of 30 s and more) is OpenBL's reading, not read from `client.dll`. The targeted powers' `SoundFX` blocks (`disciplinetgt_*.txt`) play with their particles, at the cast and at each hit, from the caster or the victim ([disciplines.md](scripting/disciplines.md#powers-aimed-at-others)).

**The infobar** (`client.dll`, `0x10056f00`): every message plays `Interface/Infobar/<InternalName>.wav` (with `_f` or `_m` for the player's sex when the type `NeedsGender`); type 77 plays `Interface/error.wav`. Of the 83 types (82 names, one listed twice), 19 have their own file and `Need_Blood` its gendered pair; the rest are silent. OpenBL plays each message's file (`World::infobar`). *Not built:* the two forms by the player's sex (`need_blood.wav`, which ships too, plays for both) and type 77's `error.wav`.

**Loudness.** These sounds play at full volume and 75 dB (Source's `ATTN_NORM`, as its 2003 `WeaponSound` emits), from the entity (the player's own are in front at full volume), but for two whose levels are the original's: impacts at volume 0.75 to 1 and pitch 94 to 106 ([damage.md](scripting/damage.md#impact-effects)), and NPCs' voices at 66 dB ([voices.md](scripting/voices.md)). The original's levels for the rest are not read.

Built elsewhere: computers and keypads ([computers.md](scripting/computers.md)), feeding ([feeding.md](scripting/feeding.md#sounds)), stealth kills ([stealth_kills.md](scripting/stealth_kills.md)), NPCs' idle lines, barks and fear ([voices.md](scripting/voices.md)), the whispers of Malkavian dialogue ([whispers.md](scripting/whispers.md)), physics props' impacts ([physics.md](scripting/physics.md#impact-sounds); the original plays no scrapes), ejected shells (`weapons/ejection/drop_*` as the brass lands), Fear_Start as an NPC catches fire ([damage.md](scripting/damage.md#catching-fire)). `riled` has no caller in the original and is not played.

## Hearing a sound

A sound's sound level (dB) comes from a radius as `vampire.dll` computes it: 20 log10(radius / 36) + 40, truncated (radius 1250: 70 dB). 0 means heard everywhere.

The gain at a distance is `engine.dll`'s (Source's `SND_GetGain`, with `snd_refdb` 60, `snd_refdist` 36, `snd_gain` 1, `snd_gain_max` 1, `snd_gain_min` 0.01, `snd_foliage_db_loss` 4):

1. distance multiplier *m* = 10^(60/20) / 10^(level/20) / 36;
2. relative distance *r* = distance × *m* × 10^(4 × (distance / 1200) / 20);
3. gain = 1 / *r* (10 when *r* ≤ 0.1);
4. above 0.5 it is compressed: gain = 1 − 1 / (*Y* gain^*p*), *Y* = −1 / (0.5^*p* (0.5 − 1)), *p* = 2.5, or 2.5 − (level − 90) × 1.7 / 50 for sounds over 90 dB;
5. below 0.01 it falls on to 0.01 (2 − 0.01 *r*), never below 0.001.

It is panned across two speakers as Source does: right = gain (1 + *d*) / 2, left = gain (1 − *d*) / 2, *d* being the listener's right axis dotted with the direction to the sound. Sounds heard everywhere, and sounds on the player itself (the scheme tracks), are in front. OpenBL plays everything at twice those levels, so that a sound in front is at its full volume, and clips the mix as the original's mixer does. The listener is where the view is drawn from (the third-person camera when it is behind the player).

**Heard from elsewhere, or not at all.** Any entity's sounds can be heard from another entity (`SetSoundOverrideEnt`), or play on unheard (`SetFakeSilence`, which puts them at 4096, 4096, 4096). The haven TVs and the stereos work this way ([scripting/news.md](scripting/news.md#fake-silence-and-the-sound-override); `World::sound_position`).

### Occlusion

A sound behind walls is quieter (`engine.dll` `0x2011a6a8`..`0x2011aec1`; `game::obscured_target`, applied by `game::SoundPlayer`):

- A trace runs from the listener to the sound through solid and moveable brushes and props (mask `0x4091`; not characters). Clear (a fraction of 0.99 or more), the sound is heard whole.
- Blocked, four more traces run to points offset from the sound across the line of sight, 138 units each way, sideways and up and down. That is the channel's radius when it has none of its own: the engine works it out from a sound level it reads as 0, (0 − 60) × 216 / 80 + 24.
- Each blocked trace past the first takes off `snd_obscured_gain_dB`, −2.70 dB. A sound blocked only on the straight line is not lowered at all; with every trace blocked it is 10.8 dB down (0.29).
- The gain eases toward that over a quarter of a second (`0x2011a460`). Sounds on the player and sounds heard everywhere are never obscured.
- Two sounds are traced again each frame, in turn (the engine traces two channels a frame). *OpenBL's:* a new sound is traced at once and starts at its target; a sound too far to be heard (at the floor its level falls to, a thousandth of its volume) is not traced, and counts as new when it is heard again.

**Muffled** (*OpenBL's*). The original only lowers a sound behind walls. OpenBL also takes away its highs, by the share of the five traces blocked (`game::obscured_muffle`): a fifth for a sound whose straight line alone is blocked (heard round a corner, which the original does not lower at all), all of it with every trace blocked. It eases as the gain does, over a quarter of a second. The mixer runs two one-pole low-passes on each side of such a sound, after resampling, their cutoff 20 kHz × (1/20)^muffle (`audio::Mixer::muffle_cutoff`): about 11 kHz round a corner, 1 kHz with every trace blocked. They start from the sound as it is, so no click. None run with Environmental Effects off (`dsp_on` 0), which also stops the room effects. With Distance Effects on, a sound also comes [round the wall](#round-walls).

**Ducking.** The engine's ducking (`snd_duckvolume` 0.4, `snd_duckattacktime` 0.25 s, `snd_duckreleasetime` 3.0 s; `0x20120560`) answers only voice-chat sources (the channels whose source says it is voice, its virtual at `+0x10`). The second kind it measures (`+0x44`) only drives the speakers' mouths (`0x20118880`). So nothing lowers the game's sounds under an NPC's speech in single player, and OpenBL lowers nothing either. `ambient_generic`'s `flag_no_voice_duck` has nothing to opt out of.

*OpenBL's:* with the Audio page's Lower Sounds Under Dialogue on (the default, saved as `snd_duck_dialogue`), the conversation's voice is the mixer's ducker (`Mixer::set_ducker`): while it plays every other sound is lowered to the engine's own 0.4, over its 0.25 s attack, and comes back over its 3 s release once the line ends, eased across each buffer (`Mixer::set_ducking`). Off, nothing is lowered, as in the original.

### Surround

The original can play on four speakers, though nothing in its menus says so. Its cvar `snd_surround` (archived, default 0) is set as the sound starts (`S_Init`, `0x20118d6c`) from a command-line token of the same name with no dash (`CommandLine()->ParmValue("snd_surround", 0)`), so it is off unless the game is started with `snd_surround 1` among its parameters. On, `CAudioDirectSound` makes four DirectSound buffers, front left, front right, rear left and rear right, and names its device `4 Channel Surround` (`0x20117230`).

- **The split** (`SpatializeChannel`, the device's vtable slot `0x28`, `0x20117390`): with *r* the listener's right axis and *f* its forward axis each dotted with the direction to the sound, the four volumes are the stereo gain times (1 − *r*)(1 + *f*)/4, (1 + *r*)(1 + *f*)/4, (1 − *r*)(1 − *f*)/4 and (1 + *r*)(1 − *f*)/4, each held to 0..255. They always add up to the two speakers' total: a sound ahead is all front, one behind all rear, one beside half each.
- **The DSP** runs over all four: a mono slot over the four speakers' mean, its output on every one (`0x2012fec0`); a stereo slot over the front and rear pairs' mean, its output on both pairs (`0x201307a0`). `dsp_spatial` always runs (preset 40), so every sound that is not dry came out of front and rear alike: only dry sounds were heard from behind.
- The spatial pass sets four delays in place of two (its per-side loop at `0x2011b848` runs over four channels); not read further, and OpenBL keeps its two.

*OpenBL's:* the Audio page's 3D Sound (on by default, saved as `snd_3d`; `Mixer::set_3d`):

- **On four speakers or more** (the default device's layout, which SDL reports as it starts: quad, 5.1, 7.1), each sound is split as the original splits it (`audio::front_rear`, from `game::sound_front`), eased over each buffer as its gains are. The rear pair goes to the back speakers, to the sides on 6.1, to both at 0.707 on 7.1; the centre and the LFE get nothing (`audio::spread`). The room bus takes the four speakers' mean through `dsp_room` and plays on all four, as the original's mono slot does. Unlike the original, the rear pair runs through `dsp_water`, `dsp_player` and `dsp_spatial` slots of its own, given the same presets and spatial values, so sounds through the DSP keep front from back.
- **On two speakers** a sound behind the listener loses some of its highs, as a head shadows sounds from behind: its muffle (as walls make, [above](#occlusion)) takes 0.35 × how far behind it is (`audio::rear_muffle`; the forward dot below 0), about 7 kHz straight behind, nothing beside or ahead. It stacks with the walls' (1 − (1 − walls)(1 − behind)), and works with Environmental Effects off.
- **Off**, the two front speakers alone, as vanilla.

Not built: the original's near-sound blend in `SND_Spatialize` (`0x2011ebcf`), which pulls the dots toward ahead as the listener comes within a channel's radius.

### Distance

*OpenBL's:* the Audio page's Distance Effects (on by default, saved as `snd_distance_effects`). The original only lowers a far sound.

- **Duller:** past 256 units a sound is muffled as walls muffle it ([above](#occlusion)), by 0.7 × (1 − e^((256 − distance) / 2200)) (`game::distance_muffle`): a cutoff of about 11 kHz at 1,000 units, 2.5 kHz at the most. It joins the walls' as 1 − (1 − walls)(1 − distance), and is off with Environmental Effects off. The amount is chosen, not measured: air alone takes much less over these distances.
- **Doppler** (`game::Doppler`): a sound's pitch follows its source's speed toward the listener, 1 / (1 − v / 13,504 units a second). The speed is taken over a twentieth of a second and eased over a tenth. Under 0.5% of sound's speed (68 units a second) there is none, and past 3,000 units a second the source was put there rather than moved. The listener's own movement counts for nothing, as the camera cuts.

Neither touches the player's own sounds or those heard everywhere.

### Round walls

*OpenBL's*, part of Distance Effects. The original knows only the straight line: a sound in the next room comes through the wall, quieter, from where it is ([above](#occlusion)). Here a sound whose straight line is blocked is also looked for the way round, and is heard mostly from the first corner or doorway on it.

- **The map's openings** (`game::SoundWays`). The BSP tree cuts the map's open space into convex cells; the polygons between them are cut from its planes as a map compiler cuts its portals, cracks narrower than 3 units left out. That gives every doorway, vent and corner of any map as it is, mods' too: up to some 6,200 cells and 5,200 openings, in 0.1 s at most, off the main thread. Static props and displacements are not in it.
- **The search** goes out from the listener over the openings, the shortest way first, 3,000 units at most. It starts again every quarter of a second, or once the listener has moved 24 units, and takes 200 openings a frame; until it is done the last one is used.
- **Doors** (`World::sound_blockers`): a shut one on the way leaves 0.15 of a sound (−16 dB), dulls it, and counts as 500 units more; one swinging open lets by more with the root of how far open it is. Any other solid brush entity is as a shut door where it stands. Windows let sound by, as they do in the original's traces.
- **The way pulled tight:** each point on it is moved to where the way past it is shortest, until none moves, so that it hugs the corners. That gives its length, how far it turns in all, and its first corner.
- **How it is heard** (`game::heard_past`). By the way round it has the level of its length, less 6 dB for each right angle turned (15 dB at most) and what the doors take, and is muffled by a quarter for each right angle. The two are added up, and the direction goes to the stronger, the wall's part counted at −20 dB for that. It is never quieter or duller than through the wall alone, and never louder than in the open. A recording already made to sound shut in is therefore not muffled twice.
- **With no way round** (a sound placed inside a wall, a room shut off) all is as before.

Its changes ease over a quarter of a second, as the walls' do. What NPCs hear is unchanged, and so are conversations' voices, the player's own sounds and those heard everywhere.

**Checked:** over the 101 maps, of 1,538 characters and placed sounds within 1,500 units of the start and behind something, 1,092 have a way round; all of them together come 2 dB louder on average, 224 by more than 6. A fire in the next corridor of `la_hospital_1` comes 26 dB stronger in the ear toward the corner instead of 6, 7 dB louder and with its highs. A search takes 4 ms at most (`sm_beachhouse_1`), under 1 ms of it in one frame; walking through `sm_beachhouse_1` and `ch_hub_1`, the sounds took 0.13 ms a frame more than before, and the whole mix was as loud within 0.1 dB. Not judged by ear.

### Headphones

*OpenBL's:* the Audio page's Headphones (off by default, saved as `snd_headphones`; `Mixer::set_headphones`). A sound with a place in the world is heard as two ears hear it (`audio::Binaural`), with the head as a ball 8.75 cm in radius (Brown and Duda's model): the far ear hears it up to 0.66 ms later and without its highs, the near ear with more of them, both the low notes alike. One behind is muffled 1.4 times as much as 3D Sound does on two speakers. A sound straight ahead, music, the interface's sounds and a conversation's voice are as they were.

It is for headphones only: speakers let each ear hear both sides. `dsp_spatial` does not run with it, as its delays, up to 50 ms and different on each side, would hide the head's. On a device of four speakers or more, the front pair alone plays.

It does not tell above from below, which takes the shape of the listener's own ears.

### Even voices

*OpenBL's:* the Audio page's Even Voice Levels (on by default, saved as `snd_even_voices`; `game::VoiceLevels`). The characters were recorded at different levels: over 104 folders of `sound/character/dlg/`, the middle line of each runs from −25.3 to −14.8 LUFS. Each character's lines are played louder or quieter by one amount, which brings its middle line to −20.5 LUFS (at most 6 dB either way), so a whisper stays quieter than the same character's shout. The amount comes from 12 of its lines, measured by ITU-R BS.1770 (`audio::loudness`) the first time the character speaks.

A line that would pass full scale is lowered round its peaks (`audio::louder`) and not cut off. It applies to conversations and to the lines characters say in the world.

### Balanced mix

*OpenBL's:* the Audio page's Balanced Mix (on by default, saved as `snd_balanced_mix`). Three things the original does not do:

- **Loud moments are turned down, not cut off** (`audio::Limiter`, `Mixer::set_limiter`). The original's mixer cuts samples over full scale, and so does OpenBL without this, at twice its levels: one submachine gun over `la_hub_1`'s combat music cut 1.2 to 1.9% of the frames, a rough crackle. With it, the mix is heard 2.9 ms late, and by the time a peak comes the whole mix has been turned down to where the peak just fits (0.3 dB under full scale); it comes back up over about 0.12 s. A mix that stays under that goes through sample for sample. All speakers are turned down alike.
- **A fight's music comes in nearer the calm music** (`game::fight_track_cut`). The combat tracks were recorded up to 7 LU louder than those they take over from (*Mission Impossible* −15.4 and −8.4 LUFS, *Crypts* −15.9 and −9.8), and some schemes raise them further. Each file is measured by ITU-R BS.1770 as the map starts, off the main thread, and taken at its scheme's volume; what is more than 4 LU over the calm track is taken off the combat or alert track, 4 dB at most. Of the 96 pairs in the scheme files, 39 stay as they were, and none that was over comes out less than 4 LU over: Santa Monica's streets go from 11 to 7, downtown from 9 to 5, the Warrens from 6 to 4. Nothing is made louder.
- **The broken fluorescent tube is turned down** (`game::softened`; the owner's wish, 2026-12-31). `environmental/machines/floresent light2.wav` is a hard buzz at 1.2 kHz that cuts in and out by some 15 dB, some twenty times in its 3.8 s; the original's maps place it four times (`sm_medical_1`, at full volume, `sm_warehouse_1`, `hw_luckystar_1`, `hw_warrens_5`). It is played 8 dB quieter and muffled by 0.6 (a cutoff of 3.3 kHz), in mods' maps as well. The steady hum of the other 210 or so tubes, `floresent light.wav`, is as it was.

### Music on the beat

*OpenBL's:* the Audio page's Music on the Beat (on by default, saved as `snd_music_on_beat`; `game::Music`). In the original a fight's track fades in over the calm one wherever that is, and the calm one starts over after every fight. With the option on, the client plays the schemes' music itself (the calm, combat and alert tracks; the ambient ones stay as they are):

- **A fight comes in on the beat.** Its track begins, with its own first beat, on the next beat of the music that plays: never more than 0.52 s later (`Music::kLongestWait`; a slower pulse is taken by its halves). It is there at half its volume at once and at all of it in a second, and the calm track goes in 1.2 s from that beat. Every fight's track begins at its beginning, as in the original.
- **It leaves at the end of a bar**, four beats, at most 2.5 s on; the two cross over 2.5 s. How long a fight's music lasts is the original's rule, unchanged: 15 s after the last blow, and as long as someone who has noticed the player still fights or searches for them (but see [Hunted music](#hunted-music) for those who have lost them).
- **The calm music is taken up where it was**, from the start of the bar it was in: after a fight, and when a scheme gives way to another on the same map and comes back (the street after the sewers). Another map or a loaded game starts it anew.
- **Loops have no hole.** MP3 files carry some 50 ms of silence at the start and 20 at the end; a track goes round without them, and over a whole number of beats where its file ends within a sixteenth of a second of one (nine of the measured files). A longer silence is the track's own and stays.

The beats of 18 shipped files are written down (`game::beat_grid`), measured from their onsets and good over the whole length of each; a file of another length by the same name is a mod's own and has none. Music with no steady pulse (*Creepy Ambience*, *Crypts*, *Moldy Old World*, *Disturbed and Twisted*, the stems, the licensed songs) has none either: the fight's track comes in on it at once. A scheme that names the same file for both goes on without a break; one with no combat track falls silent in a fight, as before.

The start is counted in samples by the mixer (`Mixer::play_on`), so it does not depend on the frame rate. The mood, its times and `events_world`'s outputs are the world's as before, and Balanced Mix and Restored Sounds apply to this music as to any. A track whose file is still being decoded does not cut off what plays: that goes on until the new one is ready.

### Small sounds

*OpenBL's:* the Audio page's Small Sounds (on by default, saved as `snd_small_sounds`; `game::SmallSounds`). Most schemes play a random sound around the player every few seconds; some have none, or name one whose `Frequency` of 0 never beats the roll, and those places are silent but for their music. 28 such maps now make a small sound of their own now and then, all from the game's own files, by the kind of place (`game::place_kind`):

| Place | Maps | Heard |
|---|---|---|
| Old houses | `la_malkavian_2` to `4`, `la_chantry_1`, `sp_giovanni_2a` and `2b` | timbers, water in the pipes, draughts, wind at the windows, a clock striking far off |
| Theatre | `hw_chinese_1` | timbers, a draught, a gust outside, paper |
| Hotels and flats | `la_empire_1` to `3`, `la_skyline_1` | the lift, pipes, ventilation, a flush |
| Towers | `la_ventruetower_1`, `1b`, `2` and `3` | the lift, ventilation, gusts outside |
| Museum | `la_museum_1` | ventilation, a draught, pipes, a creak |
| Garage | `la_parkinggarage_1` | drips, pipes, a gust outside |
| Temple | `ch_temple_1`, `ch_temple_2` | a lantern swinging, paper lanterns, timbers, a draught, chimes far off |
| Under the temple | `ch_temple_3`, `ch_temple_4` | drips, draughts, a lantern |
| Crypts | `sp_giovanni_3` to `5` | drips, draughts, wind, a rat |
| Shops | `ch_fishmarket_1`, `ch_tsengs_1`, `ch_ramen_1`, `hw_redspot_1` | pipes, ventilation |

- **Seldom:** 14 to 40 s from the end of one to the next, and up to three times as long for a player who has stood still for over 20 s. One at a time (a drip falls three to seven times in one place), and none of the last three again.
- **From a place:** a wall or a ceiling the player does not look at, the floor under a ceiling, or the far side of a wall, where [occlusion](#occlusion) dulls it. None under the open sky.
- **Faint:** each file is brought to about −30 LUFS where it comes from (12 more behind a wall, which takes most of that away), and falls off with distance as a 75 dB sound. Pitch and level differ each time.
- **Not in the way:** none in a conversation, a scene's shot, a fight or an alert, nor for 14 s after; one that plays goes within a second. None is a step, a voice, a door or a blow, which someone sneaking could take for an enemy, and NPCs do not hear them.
- **The maps' own first:** a scheme in force with more than one random sound that can be heard keeps them off. So does a map of another name: a mod's.

### Hunted music

*OpenBL's:* the Audio page's Hunted Music (on by default, saved as `snd_hunted_music`). In the original there is calm music and fight music, and nothing for the time between, when someone looks for the player and does not see them. With the option on that time has a sound of its own, made of the map's calm track: 4.7 dB lower and without its highs (two low-passes at about 1.6 kHz), over the game's `environmental/spooky/lowrumble.wav`. It comes in over 2.5 s and goes in one. It is heard (`sim::SoundSchemes::hunted`):

- **while the music is calm**, when an NPC suspects the player, looks into a place they acted in, or is a cop sent for them; or when one that hates them turns to a noise of theirs, walks to it, looks about there, or goes to where it saw someone ([reactions.md](scripting/reactions.md#noises)). It lasts 4 s longer than the search. An NPC on its way back to its post has given up, and one that only looks around looks for nobody;
- **in place of a fight's music**, once nobody who is after the player has seen them for 8 s. In the original the fight's music goes on at full strength for as long as anyone searches, up to a minute. As soon as one of them sees the player it is back, on the beat. If they give up, the dull music goes on until the 15 s of the fight's mood are over. This part needs Music on the Beat, which plays the tracks itself, and a scheme with a calm track. Cops or hunters in pursuit keep the fight's music.

The world's mood does not know of it: `events_world`'s `OnCombatMusicStart` and the others fire as they did. The rumble is 10.6 s long and was not made to go round; its last two seconds are crossed into its first two (`game::seamless`). It is set 6 LU under the map's calm track (`game::rumble_gain`), so the two together are a little fainter than the calm track alone: in `sm_warehouse_1` about 2.5 LU. It lies around 67 Hz, so small speakers may not give it at all.

### Slowed sounds

*OpenBL's* (agreed by the owner, 2027-01-02; no option, by the owner's wish). Under [Celerity](scripting/disciplines.md#celerity) the world is slowed, but the original plays its sounds as ever. In OpenBL they are lower, slower and duller, more so with each level (`game::slowed`):

- **How much:** the pitch is the player's rate to the power of −0.6, and the dulling 0.75 × (1 − 1 / rate). So at level 1 (1.19 times as fast as the world) the pitch is 0.90, at level 5 (2.5 times) 0.58. By the whole rate it would be 0.4, where speech can no longer be followed. It follows the world's pace, which takes a quarter of a second to change, and swells back three times in Celerity's last second ([disciplines.md](scripting/disciplines.md#celeritys-feel)).
- **What:** all that is heard from a place and is not the player's own: gunshots, voices, steps, machines; also the map's ambient track, the storm's rain and its thunder.
- **What not:** the player's own steps, weapons and voice, who is as fast as ever; the music; and sounds heard everywhere alike, such as the interface's.

A spoken line lasts longer so, as the speaker's slowed lips do. Test: "Slowed sounds: …" in `tests/test_hunted.cpp`.

### Hungry hearts

*OpenBL's:* the Audio page's Hungry Hearts (on by default, saved as `snd_hungry_hearts`; `game::HungryHearts`). A vampire with next to no blood left hears the hearts of the living close by: `interface/heartbeat_loop.wav`, which the game plays only while feeding.

- **When:** with three blood points or fewer, where the game itself speaks of needing blood. That is a point sooner than the [Beast](scripting/frenzy.md#the-check) first tries to take over with someone near (under 3), so the hearts are a warning as well. Faint at three points, loudest at none.
- **Whose:** those the player could feed on (`sim::prey`): alive, with blood left, no vampire, no animal, and not one the game lets nobody bite. The three nearest within 640 units (12 m), one more every third of a second.
- **From where they stand**, evenly fainter up to those 640 units; a wall dulls them as any sound. Each has a pace of its own, always the same for the same person. In fright it goes up by nearly half, and it stops with their death.
- **Not** in a conversation, a scene's shot, a feed or a fight; but in the hunt after one, when nobody sees the player.

It tells the player where people are, and who among them is no prey: a difference in how the game plays ([GAMEPLAY_DIFFERENCES.md](GAMEPLAY_DIFFERENCES.md#feeding-and-frenzy)). NPCs hear nothing of it.

### Restored sounds

*OpenBL's:* the Audio page's Restored Sounds (on by default, saved as `snd_restored_sounds`; `sim::sound_stand_in`). Some looping sounds the maps name were never shipped, so those places are silent in the original. Where the file is missing, another is heard:

| Missing | Heard | Where |
|---|---|---|
| `area/santa_monica/clinic/clinic main bg4.wav` | `clinic main bg2.wav`: the same recording | the background of `sm_medical_1` and `la_hospital_1` |
| `environmental/fire/fire_roaring2.wav` | `fire_roaring.wav`: the same recording | the fires of `la_malkavian_4`, `la_malkavian_5` and `sp_observatory_2` |
| `environmental/weather/wind_misc2_loop.wav` | `wind_misc2.wav`: the same recording | `hw_cemetery_1`'s wind |
| `sound/environmental/interior/room_small.wav` | the same, without `sound/` | the background of `sp_giovanni_2a` and `sp_giovanni_2b` |
| `music/creepy_ambience.mp3` and `.wav` | `music/music/creepy_ambience.wav` | `sp_giovanni_3`'s music |
| `music/santa_monica/santa_monica_theme.mp3` | `santa_monica_theme2.mp3`, at 0.8 | the music of `sm_pier_1` and `sm_hub_2` |
| `music/stems/vampire extra music stem6.mp3` | `vampire extra music stem5.mp3`, at 0.45 | `hw_metalhead_1`'s music |

The first three are certain: mods that ship the missing files have the same samples in them, with a loop marked. The last two are OpenBL's choice of the nearest track, brought to about the volume that track's own schemes give it. A mod that ships the file, or whose scheme names another (as the Unofficial Patch's do for the pier), is heard as it wants to be. Left silent: one-shots, and music only leftover entities name.

## Room effects

`engine.dll`'s DSP (a 2003 Source `snd_dsp`) runs presets from `scripts/dsp_presets.txt` in slots over the mix. OpenBL ports it (`audio::dsp`, `src/audio/dsp.cpp`) routine by routine: integer samples of the 16-bit range, its Q12 fixed point (4096 = 1.0) with arithmetic shifts and truncating conversions (its `_ftol`), and its hard-coded 44100 Hz rate, at which OpenBL's mixer now runs.

**The preset file** (loader `0x20131dd0`): `{ number algorithm mix_min mix_max duration fade db_min db_mixdrop {PRC p1 p2 ...} ... }`, up to five processors. The numbers after the algorithm are stored in that order (the file's own column comment, `# ptype mixrng dur fade dbmin mixdrop`, is right; its longer comment about a processor count and gain is stale). Names are looked up in one token table (`0x201b23a0`, first match, any case) whatever the position, so preset 40's `MDY LINEAR` delay type reads as `LINEAR` = 1, which for a delay is `ALLPASS`. A preset with one processor is `SIMPLE`; `LINEAR` runs them in series; the parallel, feedback and modulation forms (5 to 13) run each stage a sample late (`0x2012f740`; `FEEDBACK4` and `MOD3` compute a last stage and return an earlier one, as the original). Omitted parameters are 0; each type's create clamps the others into its range, a 0 never. `duration` above 0 makes a one-shot that goes back to the slot's last preset when it runs out (only `dsp_room` and `dsp_player` do); `fade` is the crossfade used when leaving the preset (negative: squared), else the slot's own.

**The processors** (create, next sample; all in `src/audio/dsp.cpp`):
- `FLT` (`0x201279f0`, `0x20127a20`): first-order stages from the bilinear transform at 44100 Hz (`tan(π f/44100)`), in Q12. Quality is the number of stages in series (`LO` one ... `VHI` four); any `qwidth` above 0 makes a band-pass, a high-pass at the cutoff then low-passes at cutoff + qwidth (so `BP` with no width is a low-pass); the gain goes into the first stage.
- `DLY` (`0x20128090`, `0x201280b0`): a delay line of the given milliseconds (`PLAIN` comb, `ALLPASS`, `LOWPASS` with a one-stage filter in the loop whose numerator carries the feedback, the linear types without feedback, and the four-tap types); the output gain is lowered for feedback above about 0.75.
- `MDY` (`0x20129880`, `0x20128a50`): a delay that every 1/modrate seconds glides (a crossfade between two taps over modglide) to a random length within depth of its own, mixed with the dry sound; its modulation input sets a new length.
- `DFR` (`0x2012a420`): allpass delays in series, of 13, 19, 26, 21, 32, 36, 38, 16 ms times its size.
- `RVA` (`0x2012a010`): parallel delays between min and size ms, their feedback falling with length, summed through two low-pass stages at its cutoff (or each delay filtered, `fparallel`); with `fmoddly` each delay is an `MDY`; width/depth/height build delays from room dimensions instead.
- `AMP` (`0x2012c330`): a clip toward a threshold mixed in by distmix (only for thresholds below 0.125), then a gain that can swing between itself and depth below over modglide.
- `CRS` (`0x2012bde0`): an `MDY` on a delay of depth × 100 ms steered by an LFO (513-entry tables). Each change of the LFO's value restarts the 5 ms glide toward its new length without moving the tap, so at the frenzy's 10 Hz the glide never finishes: in effect a fixed 100 ms delay mixed 0.7 wet.
- `PTC`, `ENV`, `LFO` and `EFO` as processors are not ported: no preset the shipped game reaches uses them; they pass the sound through.

**The slots** (`DSP_Init 0x201318c0`, `MIX_PaintChannels 0x20135ab0`): every sound but the dry ones (flag 0x800: a scheme's `Dry`, `ambient_generic`'s `flag_no_sfx`) is mixed together, its room share apart (below) through `dsp_room` and then back in; then `dsp_water` runs while the local player's eyes are under water (water level 3), `dsp_player` always, `dsp_spatial` always; the dry sounds are added and the sum clipped. A slot runs a preset per channel (`dsp_spatial` one a side; `dsp_water` and `dsp_player` one preset over both sides' mean, so mono), crossfading 0 to 4096 over the outgoing preset's fade or the slot's default (room 200 ms, water and player 100 ms, spatial 300 ms) when the preset changes, a change waiting while a crossfade runs (`DSP_CheckNewPresets 0x20132170`). Preset 0 passes the sound through.

| Slot | Default | In the shipped game |
|---|---|---|
| `dsp_room` | 0 | The room the player is in ([rooms](#rooms)): 252 `trigger_environmental_audio` volumes in 20 maps name presets 3 to 25 and 104 to 123. Mono, 200 ms crossfades, run over the room bus alone. Built. |
| `dsp_water` | 14 | Under water: a diffusor (`DFR`), an amplifier swinging the level 4096 to 1639 every 0.1 s over 80 ms (`AMP`), and a small dark reverb (`RVA`, 1800 Hz, its two delays wandering). Built. |
| `dsp_player` | 0 | Set by the player each update ([rooms](#rooms)): 140 while frenzying (below), 40 while Obfuscate hides the player, 15 under water, 16 while the Sheriff's bat's screech deafens them. |
| `dsp_spatial` | 40 | Always: preset 40 is a pure 100 ms delay (an `ALLPASS` with no feedback) that the spatial pass shortens each side (below). Built. |
| `dsp_speaker` | 39 | Never runs: its pass is gated on a byte (`0x213333b0`) cleared every mix and set nowhere, and a sound flagged as a speaker's (0x40) is then mixed in no pass at all. Nothing OpenBL plays has that flag. |
| `dsp_facingaway` | 0 | Off, so its bus does not exist. |
| `dsp_automatic` | 0 | Its slot is allocated but never applied to the sound. |

**`dsp_on`** (the options' Environmental Effects, default 1): at 0, `DSP_Process` (`0x2012f310`) returns at once, so no slot runs over the mix (the sounds that are not dry are still mixed, unchanged). `Mixer::set_dsp_enabled`; the presets' bookkeeping (a one-shot running out) goes on.

**The spatial pass** (`0x2011afc0`, every sound update; `game::SpatialPass`): one world-only trace (`CTraceFilterWorldOnly`, mask 0x4091) of 1200 units from the listener per update, which meets the map's brushes and displacements alone: `TraceRay` returns before the static props for a world-only filter (`0x2006a8b9`), so a car, a crate or a column beside the listener is not heard as a wall (until 2026-12-15 OpenBL's traces met them); three a side: straight to the side, and half of the side vector a quarter forward or back (not unit length). Once the six are in (and at most every quarter second), each side's mean distance, held to 600, sets that side's delay to distance/1200 of the preset's 100 ms (`SetSpatialDelay 0x2011af60` writes 1 − distance/600, which the `MDY`'s modulation turns into the length), gliding there over 50 ms. It acts only when the right side's mean moved by a tenth or more, and two sides closer than a quarter of their mean are pushed apart (the farther one, or the right when equal, moved to the other plus that quarter). So in the open both sides are 600 units, the right is pushed to 900: the left hears everything 50 ms late and the right 75 ms; between near walls a few milliseconds. Until the first pass both sides are 100 ms. The listener is OpenBL's (the view); the original traces from its view origin, normally the same point.

*OpenBL's:* vstdlib's `RandomInt`, which the `MDY` and `AMP` draw from, is not reproducible, so the wandering delays and the random LFO table take OpenBL's own random numbers; the processors' pools (64 of most) are not limited. Not built: Source's widening of near sounds to both speakers. Tests: `tests/test_dsp.cpp`.

**The room slot's share of each sound.** The room DSP does not mix a wet copy with the dry sound at the slot; each sound is painted into separate buses (`MIX_ScaleChannelVolume`, `0x20135f80`), and only the room bus goes through `dsp_room`:
- **The share** (`SND_GetDspMix`, `0x20119690`, each sound update): 0 for a dry sound (flag 0x800), a `>` sound (its name's first character) or with `dsp_on` 0. Otherwise the sound's distance (truncated; the listener's own sounds, the player's, are 12 units off: `SND_Spatialize` takes the view's forward vector × 12, `0x2011e915`), clamped to `dsp_dist_min`..`dsp_dist_max` (0..1440), picks a share along the mix range: `min + (max − min) × (dist − dist_min) / (dist_max − dist_min)`. The range is the cvars `dsp_mix_min` and `dsp_mix_max` (0.6 and 0.99 by default, but every room preset change writes its own `mix_min`, `mix_max`, `db_min` and `db_mixdrop` into `dsp_mix_min`, `dsp_mix_max`, `dsp_db_min`, `dsp_db_mixdrop`: `DSP_SetPreset 0x2012d0c0`). A sound **latches** the range the first time it is placed and keeps it while it plays. When latched, a quiet sound has both ends multiplied by `dsp_db_mixdrop` (0.85): its sound level, recovered as `20 log10(10^(snd_refdb/20) / (snd_refdist × dist_mult))` (`snd_refdb` 60, `snd_refdist` 36; so its level in dB), truncated, at most `dsp_db_min` (70; `<=`, where the file's comment says `<`). A voice (its source says so) has the share times `dsp_voice_scalar` (0.85), held to at most `dsp_voice_max` (0.5).
- **The buses:** the room bus gets the sound at volume × share; the facing bus at volume × (1 − share) × f; with `dsp_facingaway` on, a facing-away bus at volume × (1 − share) × (1 − f), through `dsp_facingaway`'s preset. f is 1, except for a directional sound (`<`): `(dot + 1)/2 × 1.6667`, held to 0..1, where dot is how far the source faces the listener (its forward against the way to the listener; `SND_Spatialize 0x2011e4b0`). So with `dsp_facingaway` off a directional sound turned away loses part of its dry share. After the room DSP the room bus is added to the facing bus; `dsp_water`, `dsp_player` and `dsp_spatial` then run over that sum (above). Volumes are 0..255 a channel after the master gain (above 256 not applied while under the gain limit).
- **OpenBL** (`audio::room_range`, `audio::room_share`, `game::room_share`; the mixer's room bus): each sound update the sound player gives each sound its share, latching its range from the mixer's copy of the four cvars (`Mixer::room_mix`, their defaults 0.6, 0.99, 70 and 0.85 until a room preset is applied, then that preset's). The mixer paints each voice into two buses by it, eased across a buffer as its gains are, runs `dsp_room` over the room bus and adds it to the other before `dsp_water`, `dsp_player` and `dsp_spatial`. *OpenBL's:* the buses are floats, not the original's 0..255 integer volumes; no sound is a voice (engine.dll's `IsVoiceSource` is for waves carrying voice-duck data, and Bloodlines' lines keep their lip sync in `.lip` files), and none is directional (`<`), so the facing value is always 1.

## Rooms

The room effect follows the player through the map's `trigger_environmental_audio` volumes ([triggers.md](scripting/triggers.md#rooms-trigger_environmental_audio)). The chain, from the original:

- **The trigger** (`CTriggerEnvAudio`, `vampire.dll`; key `room_type`, `m_nRoomType` at +0x598): each frame the player touches it (its `Touch`, `0x101cbbc0`) it sets the player's room type (+0x1e08) and the frame it was set (+0x1e0c; `0x101753a0`). Leaving it (`EndTouch`, `0x101cbc10`) sets -1 if the room type is still its own.
- **The player** (`CBasePlayer`, each update, `0x101755d0`) works out the room it sends (`0x10175290`): -1 again once the engine's frame count (its slot 0x1e0) is more than five past the frame it was set; a room type above 0 is sent as it is; else the `RoomDSP` of the `ambient_soundscheme` that last faded in (`0x1022b590` hands the scheme to the player, +0x1e04; the scheme's +0x45c), and 0 without one. It sends `dsp_player` beside it (`0x10175220`, below).
- **The client** (`client.dll` `0x100a6450`) passes both to the engine's sound each frame: `SetRoomType` (its `test_room_dsp` cvar, when set, instead) and `SetPlayerDSP` (`test_player_dsp`). They become `dsp_room` and `dsp_player`.
- **The engine** applies a changed `dsp_room` once its slot is not crossfading (`DSP_CheckNewPresets 0x20132170`), and its `DSP_SetPreset` (`0x2012d0c0`) then writes the preset's `mix_min`, `mix_max`, `db_min` and `db_mixdrop` into `dsp_mix_min`, `dsp_mix_max`, `dsp_db_min` and `dsp_db_mixdrop` (for the room slot, and for `dsp_automatic`'s, which never changes). The slot's first preset is made without it (`DSP_Alloc 0x2012cf30`), so until the first room change the cvars keep their defaults.

**`dsp_player`** (`0x10175220`), in order: 140 while a controller NPC of class 3 drives the player (the frenzy's `npc_VFrenzyShadow`, `0x10175180`); 16 ("WATER L") while the player's +0x2454 bit 1 is set, which the Sheriff's bat form's screech blast sets and clears (`0x1038eeab`, `0x1038f1f4`); 40 (the spatial delay preset, so every sound but the dry ones folded to mono and 100 ms late) while discipline 8, Obfuscate, is at 1 or more and `m_bMeetsObfuscateRules` (+0x14dc) holds (`0x10146a80`); 15 ("WATER M") when the player's water level is 3; else 0. So under water `dsp_player`'s 15 runs as well as `dsp_water`'s 14.

**The maps:** 252 triggers in 20 maps, the Steam install's:

| Map | Room types (count) |
|---|---|
| `hw_ash_sewer_1` | 6 (10), 25 (1), 108 (11) |
| `hw_hub_1` | 6 (5), 108 (6) |
| `hw_warrens_1` | 6 (20), 7, 15, 107 (2), 108 (2), 109 (2), 113 |
| `hw_warrens_2` | 3 (2) |
| `hw_warrens_3` | 0, 6 (21) |
| `la_bradbury_3` | 6, 7 |
| `la_empire_1` | 5, 6 |
| `la_malkavian_1` | 22 |
| `la_malkavian_2` | 5 (6), 6 (2), 8 (13), 9 (5), 10 (3), 19, 22, 110 (8) |
| `la_malkavian_3` | 8 (15), 9 (5), 17, 18 (10), 109 |
| `la_museum_1` | 25 (12) |
| `la_parkinggarage_1` | 25 |
| `la_plaguebearer_sewer_1` | 6 (11), 7, 15 (4), 108 (10) |
| `sp_giovanni_2a`, `sp_giovanni_2b` | 13 |
| `sp_giovanni_3` | 9 |
| `sp_soc_2` | 5 (2), 6 (3), 23 (2) |
| `sp_soc_3` | 16 (2), 23 (6), 24 (5), 25 (2) |
| `sp_soc_4` | 25 (9) |
| `sp_tutorial_1` | 5 (3), 11, 12, 104 (2), 108, 123 (9) |

Presets 0 to 29 are Source's old room types (3 "METALIC M", 5 to 7 tunnels, 8 to 10 chambers, 13 "BRITE L", 15 and 16 water, 17 to 19 concrete, 22 "OUTSIDE L", 23 to 25 caverns); 104 to 123 are Troika's rooms, ducts, halls and alleys ("ROOM DIFFUSE SMALL BRIGHT", "DUCT DIFFUSE SMALL BRIGHT", "HALL EMPTY SMALL BRIGHT", "ALLEY EMPTY HUGE DULL" and so on). All 17 of `sp_tutorial_1`'s start disabled (`StartDisabled 1`), and they have no name, so nothing enables them: the tutorial plays without room effects, in the original too. `la_museum_1`'s great hall is one "CAVERN L" volume round the start.

**OpenBL:** `sim::Player::set_room_type`, `room_dsp` and `player_dsp`; the trigger is `TriggerEnvAudio` (`src/sim/triggers.cpp`); `World::frames` counts the advances, the frame count the room type is timed by; `SoundSchemes::set_room_scheme` keeps the last scheme faded in. The program hands `room_dsp` and `player_dsp` to the mixer each frame (`Mixer::set_room_dsp`, `set_player_dsp`). The bat's screech sets and clears its 16 by `Player::set_deafened` ([sheriff.md](scripting/sheriff.md)). Tests: "Rooms: la_museum_1's trigger_environmental_audio gives the player its room..." in `tests/test_sim.cpp`; "DSP: a sound's share of the room bus..." and "DSP: every room the maps' trigger_environmental_audio name is a preset" in `tests/test_dsp.cpp`. Until 2026-12-21 OpenBL ignored the triggers, never ran `dsp_room`, and set `dsp_player` only for the frenzy.

### Room reverb

*OpenBL's:* the Audio page's Room Reverb (on by default, saved as `snd_room_reverb`). The original has a room effect only where a map names one (above). Everywhere else a sewer sounds as a bedroom does. There, OpenBL measures the room:

- **The room** (`game::RoomProbe`): 64 rays spread evenly round the listener, one traced again each frame, four a frame when the listener has jumped until all are new. They stop at the world's walls, doors and windows, not at props, and reach 60 m. Their lengths give the room's volume and surfaces, and each surface's material (`scripts/surfaceproperties.txt`) how much sound it takes in; Sabine's formula then gives how long a sound lasts. The sky, and what lies past the reach, takes in all of it, so a street has next to none.
- **Its walls' colour** (`game::absorption`): each material takes in the lows, the middle and the highs differently, and each part dies in its own time, the air taking its share of the highs. Stone keeps the lows: in the Giovanni crypts they last some 1.6 times as long as the middle and the highs half as long, a long dark tail. Tile and water keep more of the highs. Wood, plaster and glass let the lows go: on `la_hospital_1`'s lower floor these last 0.7 times as long. The numbers are rounded from the usual tables, and what stands in a room is guessed.
- **Its first echoes** (`game::first_echoes`): off the walls and the ceiling a ray meets nearly straight on, up to six, the strongest. Each comes as late as the way there and back takes, from its own side: 6 ms for a wall 1 m off, 58 ms for one 10 m off. They tell a small room from a hall. The way is that of a sound made where the listener is, as all sounds share one reverb. Under some 10 ms an echo is part of the sound, so near walls count for less, and the floor not at all. What the echoes have, at most 0.4 of the reverb's power, the rest of it loses, so the whole is as loud as it was without them.
- **The sound** (`audio::RoomReverb`): eight delay lines feeding each other, their lengths from the room's size. A change of room eases over about a tenth of a second; when the size changes by a quarter or more, a second set of lines takes over and the first rings out.
- **Its level** is chosen, not measured: at most 0.32 of what feeds it, less by the square of how much of the view is open, and less where sound dies soon. A sound feeds it half of itself when near and all of itself from 800 units; a conversation's voice half. Music, sounds heard everywhere and those marked dry feed it nothing.

It joins the mix where `dsp_room`'s output does. It is silent with Environmental Effects off, under water, and wherever the map names a room of its own.

## The frenzy's filter

While the player frenzies, `dsp_player` is 140, `scripts/dsp_presets.txt`'s "Frenzy player DSP", one of the Troika presets past 139: `LINEAR`, mix 0.2 to 0.8, no duration and no fade of its own (the header's 70 and 0.75 are its `db_min` and `db_mixdrop`, which only a room preset uses), so it comes in and goes out over `dsp_player`'s 100 ms; in series a chorus (`CRS`: a sine at 10 Hz, depth 1.0, mix 0.7) and a low-pass (`FLT LP`: 3000 Hz, `MED`: two stages, gain 0.9). A delay line is written but commented out. As ported (above): every sound but the dry ones, folded to mono, about 70% of it 100 ms late (the chorus's glide never completing), through two first-order low-passes at 3000 Hz. OpenBL had approximated it with its own chorus and Butterworth filters, a 70 s duration and a 0.75 s fade read from the wrong fields; the mixer now runs the preset itself.

## Storm sounds

*OpenBL's:* the Audio page's Storm Sounds (on by default, saved as `snd_storm_sounds`). In the original rain is one loop heard the same everywhere (`sm_hub_1`, `sm_hub_2`, `sm_pier_1` and `sm_beachhouse_1`), and the lightning of the maps that have it is silent; the only thunder is a scripted clap in `sm_oceanhouse_2`. Code: `openbl/game/storm_sounds.hpp` (what is heard), `SoundPlayer::update_storm` (playing it).

- **Rain** plays while the map's rain falls, as hard as the [enhanced rain](RENDERING.md#enhanced-rain) takes it (`sim::EnvParticle::rain_at`). 25 places round the listener, straight overhead and eight ways at 120, 320 and 640 units, are looked at in turn, one a frame: whether rain lands there (an outdoor leaf under the sky), and whether anything stands between. Four voices, one a quarter of the way round, are as loud as the rain in their quarter that is in the clear, plus a quarter of what is behind walls, muffled and less from other floors. Under a roof within 450 units, a fifth drums overhead, clearer on metal or glass. In the open they add up to the level of `sm_hub_1`'s own loop.
- **The maps' own loops** (`rain_light_loop.wav`, `rain1.wav`, when heard everywhere) fade out once these play. Where `StormyNight.wav` plays (inside the Ocean House) the map has its own storm and no rain is added.
- **Thunder** follows a flash (an `env_sprite` of `lightningglow` coming on) from the side of the sky it was on. The maps flash about every other second, so only one is answered at a time, with 8 to 22 s of quiet after each. Its distance is drawn from 700 to 3,500 m: 2 to 10 s behind the flash at 343 m/s, weaker and duller from farther off and indoors; the short claps near, the long roll far (`thunder_heavy1-3.wav`).

**Checked:** `sm_pier_1` in the open and in its spawn tunnel, with it on and off; `sm_junkyard_1`, `sm_oceanhouse_1` and `la_dane_1` (lightning, their rain off): thunder alone. Tests: `tests/test_storm_sounds.cpp`.

<a id="breaking-glass"></a>
## Breaking glass

*OpenBL's:* in the original a breakable window makes a sound only where the map plays one as it breaks: 11 of the 49 (`la_museum_1`'s seven, `hw_netcafe_1`'s four). With the Remaster page's [Realistic Glass](RENDERING.md#breaking-glass) on, the rest are heard too. Every sound is one the game ships. They are for the ear alone: no NPC hears them, as the original's silent windows alert nobody. Code: `openbl/game/glass_sounds.hpp`. Tests: `tests/test_glass_sounds.cpp`.

- **The first glass out of a window** plays `environmental/city/glass breaks.wav`, what the maps' own windows play, louder the more glass goes. A window whose `OnBreak` sends a `PlaySound` is left to it.
- **A `func_breakable` of glass** is heard as a window is; the original gives it no sound of its own.
- **More of the same window going** plays `chandelier_shatter.wav`, shorter and quieter, at most every 0.2 s.
- **Pieces landing** tinkle: a moment (0.13 to 0.28 s) of the last shards falling at the end of one of the game's recordings (`glass breaks.wav`, `glass breaking.wav`, `chandelier_shatter.wav`; `sim::Sound::part`), a little higher for small pieces, at up to 38% volume by the piece's size and speed. At most one every 0.045 s, the hardest landing of that moment.

## The mixer

`audio::Mixer` mixes every sound in software into one 44.1 kHz stereo float stream (the rate the DSP is written for) on the default device (SDL3), resampling each at its pitch (below). Each sound has left and right gains, eased over a buffer when they change. A clip whose file marks a loop loops over it; one told to loop and marking none loops whole. Pausing holds the game's sounds; music marked `NoPause`, the menus' sounds and conversation voices play on. The options' volume scales the whole mix. Files are decoded off the main thread (a scheme's music is minutes of MP3); decoded files no sound uses are dropped once they take more than 256 MB. A file a script writes or deletes is read anew the next time it is played, and its length with it (`GameFileSystem::changed_since`); what plays already plays on. The Clan Quest Mod copies each club's song over one file and plays that; until 2027-01-02 OpenBL went on playing the first one.

The main menu plays its own music only before a game; over a game, the game's music marked `NoPause` plays on instead. What the original does there is not checked.

**Resampling** (*OpenBL's*: the options' High Quality Audio, on by default). The original's `hisound` (`engine.dll` registers it at `0x20118500`, archived) changes nothing: the four places that read it (`0x2012cca8`, `0x20131954`, `0x20132a7c`, `0x20133f5e`) only copy whether it is set into flags (`0x2133139c`, `0x213313a0`, `0x213313a8`, `0x213313ac`) that no code reads, besides clearing four of the DSP's remembered values when it changes. OpenBL gives the option a use:

- **On:** each sound read at any rate but the mix's own (a 22 or 11 kHz clip, or any clip at a pitch) is resampled through a Kaiser-windowed sinc, 16 zero crossings each side, beta 8, cut off at 0.92 of the lower of the clip's and the mix's Nyquist rates (`audio::sinc_taps`). For clips at or below the mix's rate, the weights come from a table of 256 fractions, read between the two nearest, 36 frames a sample (`sinc_phase`, `sinc_mono`, `sinc_stereo`, SSE2). Faster ones (a 44.1 kHz clip pitched up) make theirs each frame, over as many frames as their lower cutoff needs (at most 4 times as fast). At a clip's ends the frames outside it are silence. At a loop's seam they come round the loop, from its end once it has gone round.
- **What it changes.** A 7 kHz tone in a 22 kHz clip comes out within 2 × 10⁻⁵ of the tone (RMS), against 0.24 by linear interpolation, which dulls a clip's highs and adds their images above the clip's Nyquist rate.
- **Off,** or for a sound under −26 dB (both gains below 0.05: far ambience, whose images are inaudible), and for a clip read frame for frame: linear interpolation between the two nearest frames, as before.
- **Cost.** 40 loud stereo voices take about 165 ms a second of one core (linear interpolation: 14 ms). `la_hub_1` plays 54 sounds, most of them far and quiet.
