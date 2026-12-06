# Sound

How the game's sounds play: the music and ambience of sound schemes, the sounds placed in maps, and how far and from where each is heard. Code: `openbl/sim/sound.hpp` (the server: what a map plays, schemes, `ambient_generic`), `openbl/game/sound_player.hpp` (the client: playing that on the mixer), `openbl/audio/mixer.hpp` and `openbl/audio/spatial.hpp`, and `openbl/formats/sound_scheme.hpp`. Tests: `tests/test_sound.cpp`, `tests/test_wav.cpp`. File formats are in [formats/audio.md](formats/audio.md).

Everything here was read from the original binaries: `vampire.dll` for the schemes (`CSoundScheme`, its parser at `0x1022a930`, its think at `0x1022b300`), their manager (`CSoundSchemeManager`, the static at `0x10750d78`) and `ambient_generic` (`0x101ac000`–`0x101ae000`); `engine.dll` for how loud a sound is at a distance (`0x2011a0b0`).

## The server's sounds

As in the original, the server decides what plays and the client plays it. Each map's `sim::World` keeps a table of the sounds playing: the file, the entity it is heard from (or a point), its volume, sound level, pitch, and whether it loops. The client (`game::SoundPlayer`) starts what is new in the table, stops what has left it, and sets every sound's gains each frame. A sound played once leaves the table after its file's length at its pitch, read from the file's headers (`formats::wav_info`, `formats::mp3_seconds`), as the original's server asks the engine for a sound's duration. A sound whose file marks a loop stays until it is stopped. An entity removed takes its sounds with it. A sound can be heard some height above its entity (an NPC's voice from its eyes). An NPC's voice outside a conversation (`World::say`, [`PlayDialogFile`](formats/dialogue.md#talkers-inputs-and-outputs)) is one sound at a time, as the original's voice channel holds one: the next cuts it short. Another map (a level change, a loaded game) stops everything the last one played; going back to a map plays its loops again from the start.

Sound files are named under `sound/` with the data's own capitals and backslashes. 77 of the 1,582 files the 147 scheme files name, and 88 of the files `ambient_generic` entities name, are not in the shipped data; they play nothing, as in the original. (Nearly all of these lack the file under any extension, so OpenBL does not look for an `.mp3` in place of a missing `.wav`.)

## Sound schemes

155 `ambient_soundscheme` entities name the 147 scheme files (`sound/schemes/*.txt`); four maps name five that do not exist, and `sp_taxiride`'s names none. A scheme has up to four looping tracks and any number of random sounds.

| Block | Keys (default) |
|---|---|
| `SchemeParams` | `RandomSoundCount` (2; held to 0..6), `RoomDSP` (0; 0..255) |
| `Ambient`, `Music`, `Combat`, `Alert` | `Filename`, `Volume` (50, as hundredths), `Dry` (1), `NoPause` (0) |
| `RandomSound` | `Filename`, `Volume` (20), `Frequency` (10), `PitchMin` and `PitchMax` (100), `AudibleRadius` (1600), `DistMin` (800), `DistMax` (1400), `HeightMin` and `HeightMax` (20), `AngleMin` (0), `AngleMax` (360), `Dry` (0) |

`Dry` is sound flag 0x800 (no room effects; `ambient_generic`'s `flag_no_sfx` sets the same bit) and `NoPause` 0x2000 (plays on while the game is paused). A random sound's `NoPause` sets the bit on the `Combat` track instead, a slip in the parser; it changes nothing that plays.

**Turning on and off.** A scheme with `start_enabled` fades in over 2 s when the map starts. Its `FadeIn` and `FadeOut` inputs take seconds (at least 0.5). The 29 maps whose outputs switch schemes use only these two inputs. Entering a map again fades its enabled schemes in again, as the original does when it restores a map.

**The tracks.** One manager holds four track slots, ambient, music, combat and alert, for all the map's schemes; the last scheme to fade in owns them. Each slot keeps a volume, a target, a full volume (the scheme's `Volume`) and a rate (the full volume over the fade time). A scheme fading in hands each slot its track:

- the same file as the slot already plays (compared as written): it plays on, its target and full volume set to the new scheme's. A lower volume is reached at once, as the slot holds the volume to its full volume;
- another file: the old track moves to a list of tracks fading out at its rate, and the new one fades in from silence;
- none, or volume 0: the slot's track fades out.

`FadeOut` fades all four out. A track fading out is stopped once it and its target are below 0.01. Tracks are played on the player, heard everywhere, looping (flags 0x101, 0x100 being the loop flag).

**Combat music.** All three music tracks play at once, two of them silent. Every frame the manager picks a mood and sets the targets: calm fades the music up to its full volume and the combat and alert tracks down; combat (mood 2) fades the combat track up; alert (mood 3) the alert track. The original's mood (`0x10228a80`) is alert, before anything else, through the heightened alert that follows a police chase ([scripting/reactions.md](scripting/reactions.md#cops)); failing that, combat while the player has struck or been struck within `soundscheme_combat_music_time` (15 s; 80 s if the ConVar is missing), while cops or hunters are in pursuit, or while NPCs fight them; otherwise calm. OpenBL counts the heightened alert for alert, and for combat a blow by or on the player, a shot fired, any NPC alive fighting the player, and the cops' and hunters' pursuit. A change of mood fires `events_world`'s `OnCombatMusicStart`/`End` and `OnAlertMusicStart`/`End`. In combat the original also calls an engine function with 0.92 (1 otherwise); what it changes is not read.

**Random sounds.** An enabled scheme thinks every 0.1 s. If fewer random sounds are playing than its `RandomSoundCount` (all schemes' sounds counted together), it tries its next random sound in turn: if that one is not already playing, it plays when `RandomInt(1, 1000)` is below its `Frequency` (`soundscheme_randomness` 1000). So each of *n* sounds is tried every 0.1 *n* seconds, with a chance of (`Frequency` − 1) in 1000. It plays at the player's position moved `DistMin`..`DistMax` units across the ground along a world yaw of `AngleMin`..`AngleMax`, at a height between the scheme entity's less `HeightMin` and plus `HeightMax`, at a pitch of `PitchMin`..`PitchMax` percent, heard as far as `AudibleRadius`. It counts as playing for its file's length and 0.2 s more.

## ambient_generic

1,380 in the maps. As Half-Life's and Source's, with Bloodlines' additions:

- `message`: the sound. `health`: volume 0..10 (default 10). `radius`: heard this far (default 1250); spawnflag 1 plays it everywhere. `pitch`: percent.
- spawnflag 16 starts it silent; spawnflag 32 makes it a one-shot. Otherwise it is "looping": on until stopped. The file itself loops only if it marks a loop (51 WAVs do) or `flag_force_looping` is set (193 entities; loop flag 0x100). A looping entity whose file does not loop plays the file once and stays on.
- `fadein`, `fadeout`: seconds for the full volume range, in steps every 0.2 s of `int(20 / seconds)` hundredths (vampire.dll converts them so; over 20 s the step is 0 and there is no fade). A fade in starts from `volstart` (0..10).
- `SourceEntityName`: heard from that entity (a brush entity from its middle, moving with it).
- Inputs: `PlaySound` (a looping sound starts; a one-shot starts again from the beginning), `StopSound` (fading out if it has a fade out), `ToggleSound`, `Volume` (0..10), `FadeIn` and `FadeOut` (seconds).
- `flag_no_sfx` is dry (0x800), `flag_no_voice_duck` 0x1000 (not lowered under speech), `flag_skip_collide` 0x200. `sound_event` and `sound_event_level` tell NPCs a sound was heard; OpenBL's NPCs do not listen yet. The pitch and volume LFOs and spin up/down are 0 in every map but one and are not run.

## Footsteps

The player's steps are `vampire.dll`'s step sound update (`0x1011e940`, Source's `UpdateStepSound` with Bloodlines' figures):

- A step can come once its timer has run out, on the ground, moving across it. Walking is under 220 units/s (crouched: 80); the walk threshold is 120 (crouched: 60).
- The next step comes after 400 ms walking or 300 ms running; 800 ms below 100 units/s across the ground; 100 ms more crouched.
- Its volume: 0.2 walking, 0.5 running; on dirt (`gamematerial` D) 0.25 and 0.55, on vents (V) 0.4 and 0.7; crouched ×0.35; then × `footstep_pc_vol` (0.5).
- It plays only while a movement key is held, or when moving faster than a walk (sliding).
- Feet take turns, a left step then a right one: one of the surface's `stepleft` or `stepright` files at random.

The surface is what the ground trace hits: the brush side's or displacement's texinfo, its material's `$surfaceprop` (the map's pakfile first, a patch material's base), looked up in `scripts/surfaceproperties.txt`. That file lists a surface's sounds as repeated keys, one file each; `base` starts a surface from another's keys (its own keys replace the base's), and `default`'s keys go into every surface lacking them; a material without `$surfaceprop` is `default`.

OpenBL's provisional run speed (190) is under the original's 220, so its player only ever takes walking steps. Ladders (`ladder`, 0.35 every 350 ms), shallow water (`water`) and wading (`wade`, every 600 ms) wait for ladders and water. **NPCs** step on their models' animation events (`CAI_BaseNPC::HandleAnimEvent`): 2050 and 2051 a normal step, 2052 and 2053 a heavy one (`0x1026d460`). The foot is picked at random, the surface's `stepleft` or `stepright`. With `footstep_npc_use_templates` (1) the volume and the distance it is heard are the stat template's `NormalFootfallVol` and `NormalFootfallDist` (heavy: `HeavyFootfallVol`, `HeavyFootfallDist`), else `footstep_normal_vol` 0.5 over `footstep_normal_dist` 256 (heavy: 0.85 over 512); the distance becomes a sound level as a radius does. OpenBL fires them from the sequences `game::NpcActions` plays (fights, reactions), looping or not; NPCs standing idle or moved by nothing else do not step.

## Effects

**Folder schemes.** `vampire.dll` reads `vdata/system/sndscheme_*.txt` for sound names and finds the files by folder: Weapons (`sound/weapons/melee|ranged|ejection/...`), Usable (`usable/openable`, `usable/switches`, `usable/computers`) and Character (`character/female|male|monster|animal/...`). A sound `name` in a folder is `<name>.wav`, or one of `<name>_1.wav`, `<name>_2.wav`, ... picked at random (`RandomInt(1, n)`); a folder that lacks it falls back to its parent's (a baton has no swish: `weapons/melee/swish_N`). `World::scheme_sound`.

**Items** name their own sounds in `SoundData` blocks: the item's (`pickup`, `swish`), each activation's (`attack`, `attack_npc`, `empty`, `deploy`, `put_away`, `fidget`, `botch`, `stealth_kill_success`, ...) and the magazine's (`reload`, `reload_npc`), each with `sound1`, `sound2`, ... to pick from. `vampire.dll` pairs each with a scheme name (`reload_npc` with `Reload`), the fallback to the item's `sound_group` folder; OpenBL plays the `SoundData` files only. Played: the player's guns' `attack` and `empty`, `reload`, the melee weapon's `attack` (its swish) as a swing begins, `deploy` when readied from the weapon menus, `pickup` when picked up; NPCs' `attack_npc` as they shoot or swing.

**Impacts.** A weapon's `impact_snd_group` (fist, blade, metal, wood, bullet) names the keys of the surface struck: `<group>_<soak|norm|crit>_impact` (vphysics builds them as `%s_%s_impact`). Characters are heard as the `flesh` surface; bullets striking the world as the surface hit's `bullet_norm_impact`. Which of soak, norm and crit the original picks is not read; OpenBL plays soak for a blow that does no damage, crit for one that kills, norm otherwise.

**Doors and switches** use their `soundgroup` (`standard_door`, `metal_chest`, `small_metal_switch`, ...). Doors under `usable/openable/<group>`: `open` as one starts to open, `swing` as it starts to close, `close` once shut, `locked` used while locked. This is OpenBL's reading of the names (and of the movers' own pairs: `func_movelinear` entities name `open` or `swing` as their start sound and `close` as their stop sound); where in the door's motion `vampire.dll` plays them is not read. `func_button` plays its `sounds` file when pressed (else its group's `on`), its `locked_sound` when used locked; `prop_button` its group's `on` when a state is set and `off` pressed locked; `prop_switch` `on` and `off` as it turns ([scripting/props.md](scripting/props.md)). A brush entity's sounds are heard from the middle of its model's box, which is about the entity's origin (a turning door's is its hinge), moved as the entity has moved.

**NPC voices.** An NPC's voice folder is its `soundgroup`, else its stat template's `SoundGroup`, under `character/<gender>/` (or `monster`, `animal`, the other gender's, wherever the group is). Its gender is the template's `Gender`; for `Male, Female`, OpenBL takes it from the model (a woman's model path says `female`, `prostitute`, `stripper` or `_girl`). Hurt it plays `pain`, killed `death`.

**Disciplines.** Each discipline in `stats.txt` names `Snd_ActivateUI`, `Snd_MaintainUI` and `Snd_DeactivateUI` (Fortitude and Obfuscate also `Snd_Extra1UI`..`Snd_Extra3UI`, its soaks and hiding). OpenBL plays the activation sound as a power starts or is renewed, the maintain sound looping while it lasts, the deactivation sound as it ends; all in front, at full volume. That the maintain sound loops (its files run about 10 s, without loop marks, against powers of 30 s and more) is OpenBL's reading, not read from `client.dll`. The targeted powers' `SoundFX` blocks (`disciplinetgt_*.txt`) wait for those powers.

**The infobar** (`client.dll`, `0x10056f00`): every message plays `Interface/Infobar/<InternalName>.wav` (with `_f` or `_m` for the player's sex when the type `NeedsGender`); type 77 plays `Interface/error.wav`. Of the 83 types (82 names, one listed twice), 19 have their own file and `Need_Blood` its gendered pair; the rest are silent. OpenBL has no infobar yet; it plays the sounds of `MoneyAdd` and `MoneyRemove` (`money_gained`, `money_lost`), `HumanityAdd` (`humanity_gain`, `humanity_loss`), a Masquerade violation, an experience award, and a quest's state set (`quest_complete` for a success, else `quest_log_updated`).

**Loudness.** These sounds play at full volume and 75 dB (Source's `ATTN_NORM`, as its 2003 `WeaponSound` emits), from the entity (the player's own are in front at full volume). The original's levels for them are not read.

Waiting for the gameplay they belong to: physics impacts and scrapes (`impact`, `scrape`: moving physics props), computers and keypads (`usable/computers`: hacking), feeding, stealth kills, targeted disciplines, ejected shells (`client.dll` plays `weapons/ejection/drop_*` as the brass models `cl_ejectbrass` throws land). Not yet: the remaining character sounds (`riled`, `fear_*`, idles, combat barks) and the whispers of Malkavian dialogue.

## Hearing a sound

A sound's sound level (dB) comes from a radius as `vampire.dll` computes it: 20 log10(radius / 36) + 40, truncated (radius 1250: 70 dB). 0 means heard everywhere.

The gain at a distance is `engine.dll`'s (Source's `SND_GetGain`, with `snd_refdb` 60, `snd_refdist` 36, `snd_gain` 1, `snd_gain_max` 1, `snd_gain_min` 0.01, `snd_foliage_db_loss` 4):

1. distance multiplier *m* = 10^(60/20) / 10^(level/20) / 36;
2. relative distance *r* = distance × *m* × 10^(4 × (distance / 1200) / 20);
3. gain = 1 / *r* (10 when *r* ≤ 0.1);
4. above 0.5 it is compressed: gain = 1 − 1 / (*Y* gain^*p*), *Y* = −1 / (0.5^*p* (0.5 − 1)), *p* = 2.5, or 2.5 − (level − 90) × 1.7 / 50 for sounds over 90 dB;
5. below 0.01 it falls on to 0.01 (2 − 0.01 *r*), never below 0.001.

It is panned across two speakers as Source does: right = gain (1 + *d*) / 2, left = gain (1 − *d*) / 2, *d* being the listener's right axis dotted with the direction to the sound. Sounds heard everywhere, and sounds on the player itself (the scheme tracks), are in front. OpenBL plays everything at twice those levels, so that a sound in front is at its full volume, and clips the mix as the original's mixer does. The listener is where the view is drawn from (the third-person camera when it is behind the player).

### Occlusion

A sound behind walls is quieter (`engine.dll` `0x2011a6a8`..`0x2011aec1`; `game::obscured_target`, applied by `game::SoundPlayer`):

- A trace runs from the listener to the sound through solid and moveable brushes and props (mask `0x4091`; not characters). Clear (a fraction of 0.99 or more), the sound is heard whole.
- Blocked, four more traces run to points offset from the sound across the line of sight, 138 units each way, sideways and up and down. That is the channel's radius when it has none of its own: the engine works it out from a sound level it reads as 0, (0 − 60) × 216 / 80 + 24.
- Each blocked trace past the first takes off `snd_obscured_gain_dB`, −2.70 dB. A sound blocked only on the straight line is not lowered at all; with every trace blocked it is 10.8 dB down (0.29).
- The gain eases toward that over a quarter of a second (`0x2011a460`). Sounds on the player and sounds heard everywhere are never obscured.
- *OpenBL's:* each sound is traced again every 0.15 s (the engine traces two channels a frame), and a new sound starts at its target.

**Ducking.** The engine's ducking (`snd_duckvolume` 0.4, `snd_duckattacktime` 0.25 s, `snd_duckreleasetime` 3.0 s; `0x20120560`) answers only voice-chat sources (the channels whose source says it is voice, its virtual at `+0x10`). The second kind it measures (`+0x44`) only drives the speakers' mouths (`0x20118880`). So nothing lowers the game's sounds under an NPC's speech in single player, and OpenBL lowers nothing either. `ambient_generic`'s `flag_no_voice_duck` has nothing to opt out of.

**Room effects (not built yet).** `engine.dll`'s DSP runs presets from `scripts/dsp_presets.txt` (`0x20131dd8`) in slots: `dsp_room` (0; set through the engine's function at `0x200016f0`, which the scheme's `RoomDSP` reaches as the player's `m_sndRoomDSP`; of the shipped schemes only one sets it, to 111, a small bright hall reverb), `dsp_water` (14 under water: a diffusor, an amplifier and a small reverb), `dsp_player` (the frenzy's 140, built: above), `dsp_speaker` (39, "distorted speaker": a 50× amplifier with its threshold and a 1000 Hz band-pass), `dsp_spatial` (40, "player spatial (wall) delay": a 100 ms modulated delay, which an automatic pass, `0x2011afc0`, sets from traces around the listener), `dsp_facingaway` (0); `dsp_automatic` is 0, so Source's automatic room detection (the `adsp_*` cvars) is off. Building them means porting the presets' processors (`DFR`, `AMP`, `RVA`, `MDY`, `FLT` and the rest) from `engine.dll`, and the dry flag (0x800) leaving a sound out. Also not yet: Source's widening of near sounds to both speakers.

## The frenzy's filter

While the player frenzies, `vampire.dll` sets `dsp_player` to 140, `scripts/dsp_presets.txt`'s "Frenzy player DSP", one of the Troika presets past 139: `LINEAR`, mix 0.2 to 0.8, a 70 s duration and a 0.75 s fade; in series a chorus (`CRS`: a sine at 10 Hz, depth 1.0, mix 0.7) and a low-pass (`FLT LP`: 3000 Hz, `MED` quality, gain 0.9). A delay line is written but commented out.

OpenBL: `audio::FrenzyFilter`, which the mixer runs over the game's (pausable) sounds while the viewer says the player frenzies (`Mixer::set_frenzy_filter`); the menus' sounds and the music stay clean. Test: "Frenzy: the filter on the game's sounds" in `tests/test_frenzy.cpp`.

*OpenBL's:* the chorus's delay (10 ms, swung 5 ms either way at full depth), the filters (two 12 dB-an-octave Butterworth sections) and the mix (always 0.8: the preset's level-driven mix is not read) are its own, Source's DSP code not being read; it fades in over 0.1 s and out over 0.75 s.

## The mixer

`audio::Mixer` mixes every sound in software into one 48 kHz stereo float stream on the default device (SDL3), resampling each at its pitch with linear interpolation. Each sound has left and right gains, eased over a buffer when they change. A clip whose file marks a loop loops over it; one told to loop and marking none loops whole. Pausing holds the game's sounds; music marked `NoPause`, the menus' sounds and conversation voices play on. The options' volume scales the whole mix. Files are decoded off the main thread (a scheme's music is minutes of MP3); decoded files no sound uses are dropped once they take more than 256 MB.

The main menu plays its own music only before a game; over a game, the game's music marked `NoPause` plays on instead. What the original does there is not checked.
