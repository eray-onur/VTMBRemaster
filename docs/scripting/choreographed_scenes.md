# Choreographed scenes

A `logic_choreographed_scene` plays a `.vcd` scene ([formats/choreography.md](../formats/choreography.md)) on the actors it names: their lines, faces, gestures and sequences, timed. There are 100 in 29 maps, started 119 times. They range from an NPC's line with a gesture (the dirty cop on his radio in `la_dane_1`, Nadia pointing the way in the Giovanni mansion) to the cinematics (the Embrace, the courtroom, the Prince's chambers).

The original is `vampire.dll`'s `CSceneEntity` (vtable `0x1044f05c`; datadesc `0x105481c4`).

Code:
- `sim::SceneEntity` (`src/sim/scene.cpp`) keeps the scene's clock, its speech and triggers, what it hides and where it puts its actors.
- `game::ChoreoScenes` (`src/game/choreo_scenes.cpp`) moves the actors.
- The program layers the gestures and drives the faces.

Tests in `tests/test_scripted.cpp`: "Choreographed scenes integration: the dirty cop calls his buddy, speaking and gesturing, then the scene ends", "... a cinematic's actors play its model's sequence, each on its own skeleton, and end on its root" (`hw_luckystar_1`'s killer and Muddy), and "... the Nines intro's inactive puppet plays, and part 2 takes its actors from part 1 on its own spot".

## The scene

- **Its file**, `SceneFile`, is read as the map starts. Its end is its last event's end.
- **`Start`** (`0x100829e0`) does nothing without a scene, or while the scene plays. When it does start:
  - the clock starts at 0;
  - the actors are found;
  - `position_start` and `hide_ents` are applied;
  - `OnStart` fires.
- **The clock** is the wall clock (`curtime` less the start). `Pause` stops the events but not the clock, so what falls due during a pause happens together at `Resume`. A `ScriptHide`den scene stops the same way.
- **The end.** `OnCompletion` fires at the first look past the end (`SimulationFinished`, `0x1007d1e0`). It does not wait for the sounds. `position_end` is applied first, and the hidden come back after.
- **`Cancel`** (`0x10082b80`) ends it with `OnCanceled`. It applies no `position_end`. `Kill` cancels first.
- **`target1`–`target4`** only name `!target1`–`!target4` for scenes, which no `.vcd` uses.

## The actors

Each of the scene's actors is found by its name (`FindNamedEntity`, `0x10083cd0`):
- `Player` and `!player` are the player;
- `!playercontroller` is the player's controller NPC (made by `events_player`'s `CreateControllerNPC`, [scripted_sequences.md](scripted_sequences.md#the-players-puppet));
- anything else is the first entity of that name.

**Inactive actors and channels play.** Faceposer can switch an actor or a channel off (`active "0"`). `vampire.dll` reads those flags only to write a scene back out (`0x1007cd98` for the actor, `0x1007cc50` for the channel), so an inactive actor plays like any other. Two map scenes have one: `sp_ninesintro`'s part 1 (`ninesintro_part1_bip1.vcd` and its Nosferatu twin) marks the player's puppet inactive, and that actor carries the bat-to-the-head particle and the stomp's grunt. Until 2026-12-13 OpenBL skipped such actors, so the player stood out of the cinematic and its triggers never fired.

While its scene plays, an NPC actor is the scene's. Nothing else moves it: no patrols, places, reactions or greetings.

**But one that only speaks goes on with what it was at.** The original switches the AI off only for `position_start` 1, so an NPC on its way somewhere walks on while it talks. OpenBL lets an actor go on with its interesting place, its patrol or its boss if the scene does not stand it on its own spot and has no `sequence` for it. Until 2027-01-02 it stopped every actor: the tutorial's Jack, struck on his way to his place by the door (`ip_0b2`), speaks a quip (`logic_jack_hit_1001` and its like, speech only), and was taken off his walk. He then chose a place he cannot reach (`ip_by_window`) and stood about, and each further blow began it again. Code: `ChoreoScenes::walks_on`. Test: "struck on his way to the door, the tutorial's Jack speaks and walks on" in `tests/test_scripted.cpp`.

- **`position_start` 1** (`0x10081ed0`) stands each actor on the scene entity, facing as it faces, with its AI off. Other values leave them where they are.
- **`position_end`** (`0x100821f0`):
  - 0 leaves them where they are;
  - 1 puts them on the scene;
  - 2 puts them back where they stood at the start;
  - 3 puts them where the animation leaves its root bone (`MatchOriginAnglesToAnimation("bip01")`, `0x1008eec0`), 30 of the scenes. The routine asks where the root has carried the actor's model from its bind pose. It takes the actor's own `bip01` as it is posed (`GetBoneTransform`; the animation model's bone of the renamed name moves it, `Bip02` for an actor renamed from it) and that bone's `pose_to_bone` in the actor's own model. The new origin is the posed matrix times `pose_to_bone`'s translation, that is the model's origin as the root carries it, height and all (`SetLocalOrigin`, then `SetAbsOrigin`). The new yaw is that of the model's −y carried the same way; pitch and roll stay. A model faces −y as it binds and +x as it is animated ([models.md](../formats/models.md)), so that yaw is where the body now looks (`game::ChoreoScenes::root_end`; by the test "a root carries its model from the bind pose" the cop standing idle comes out where his model is, turned by 0°).
    - *OpenBL's:* a root that ends less than 48 units under where the actor stood (seated, lying) keeps the actor's height, so that the actor is not looked for under its own floor. An NPC is then put on the floor under its hull at once (`Npc::floor_under`, up to 256 units down, from a step higher), where the original leaves the fall to the NPC's step physics.
    - The player's puppet (`!playercontroller`) is placed like any actor, and the player with it. In the original `position_end` comes before `OnCompletion`; in OpenBL the simulation has fired `OnCompletion` by the time the game poses the root, so when that output took the puppet away (`RemoveControllerNPC`) the player is put where the puppet ended.
    - The tutorial's alley fight ends Jack about 120 units from the scene's spot, where the alley is 9 units lower. The Sheriff's change ([sheriff.md](sheriff.md)) ends the bat in the sky, 273 units over the roof, and the player's puppet 312 units over it, onto which the player falls.
    - Until 2026-12-08 Jack stayed at the spot's height, floating. Until 2026-12-26 OpenBL kept the actor's height (the Sheriff's change left the player in the office under the roof) and measured the facing against the animation model's own bind pose, which is some pose of its scene: an actor whose root is bound there as in its own model (two in three of the roots) ended a quarter turn to the left of where the scene showed it, the others by whatever their bind was turned.
- *OpenBL's:* a cancelled scene's actors are let go. The original leaves those of a `position_start` 1 scene frozen and not solid, because cancelling restores nothing.
- **One scene after another.** A scene's `OnCompletion` often starts the next on the same actors: `sp_ninesintro`'s part 1 starts part 2 (`logic_choreo_3` and `_4`) on the puppet, the three Sabbat, Nines and the cabbie. The original starts it a frame after the end, from its event queue, so the end's `position_end` comes first and the start's `position_start` after. OpenBL's simulation starts it in the same step. `game::ChoreoScenes` therefore handles the scenes that ended before those that began. An actor that a playing scene has taken keeps that scene's models and face, and it is not put on the old scene's root when the new scene has stood it on its own spot. Until 2026-12-13 part 1's end came after part 2's start: it put Nines where part 1's animation left him, 426 units off part 2's spot, and took part 2's models off him, so after his pistol shot he was gone from every shot.

**What an actor was at** is over as the scene takes it: a noise it looked into, a flight, a look around (`NpcReactions::set_taken`). The scene has its body, and the reaction ends without a word to it. Until 2026-12-29 a reaction already under way went on beneath the scene, turned the actor, and at its end stopped what the scene had it play. An idle NPC [looks around](../ANIMATION.md#stances-outside-conversations) by chance, and LaCroix did so three seconds before the walk out of the theatre (`Prince_Escort_Male`): he stood where he was, turned away, while the player walked and he spoke (the owner's report, in Clan Quest Mod; it is chance, and vanilla's as well). A `scripted_sequence` ends a look around in the same way.

## Events

- **`speak`** (`0x10081700`): the line on the actor's voice channel (`World::say`), cutting short what it was saying.
  - It starts a tenth of a second early (`snd_mixahead`).
  - It plays at 80 dB, or heard everywhere with `full_sound`, from the actor's eyes.
  - **The file:** the event names it under `sound/`. Its extension becomes `.mp3` where that file is (`V_SetExtension`), since 67 of the maps' scenes' 154 lines name a `.wav` the game has as an `.mp3`.
  - The level the event gives ("70dB") is read and not used.
  - **`override_speech_target`** names who the voice comes from. The actor's mouth still moves.
- **`sequence`**: the actor's sequence of that name (CNPC_VHuman's `AddSceneEvent`, `0x102c1680`: `LookupSequence`, then `ResetSequence` from its start), at its own rate.
  - A sequence that does not loop holds its last frame.
  - On the scene's spot (`position_start` 1) its root motion does not move the actor.
  - The sequence is looked for in the actor's own model, then in the scene's extra animation models ([below](#the-cinematics-animation-models)).
- **`gesture`**: the gesture layered over the actor's body, one cycle stretched over the event (`AddGestureSequence`, `0x10099140`).
- **`expression`** and **`loud`**: the actor's face. The scene's expression events and loud stretches run on the scene's own clock rather than a line's. Each line said in it gives its phonemes, so the mouth moves to the line on top ([ANIMATION.md](../ANIMATION.md#faces)).
- **`firetrigger`**: `OnTrigger1` to `OnTrigger4` by its number, the actor the activator. With the actor not found, nothing fires.
- **`silence`** plays a listening idle only for an NPC in conversation; it does nothing in these scenes.

## The cinematics' animation models

The cinematics (56 scenes with a `BaseAnim`, 19 also with `MaleAnim` and `FemaleAnim`) keep their actors' animations in one model under `models/cinematic/`.
- **The models** (`0x100843d0`, `AddExtraAnimationModels` at `0x1008e0a0`). While the scene plays, each actor takes the extra models: the player's gender's `MaleAnim` or `FemaleAnim` (`IsMale`, `0x10336920`), then `BaseAnim`.
- **Finding a sequence.** A sequence the actor's own model lacks is found in those, in that order (`LookupSequence`, `0x1008f7b0`). The Embrace's actors all play `entire_scene` from the Embrace's model. OpenBL keeps the extra models on the actor (`NpcActions::set_extra_models`) and hands them to the renderer (`EntityState::extra_models`).
- **`bonerename "Bip02" "Bip01"`** (each actor's, in the `.vcd`) says which skeleton in the model is the actor's (`0x100c7be0`). The model holds one skeleton per actor, `Bip01` to `Bip04`.
  - The actor's bone named `Bip01 …` takes the model's `Bip02 …`; the model's bones without the prefix animate nothing (`anim::AnimationPlayer::rename_bones`).
  - The original's client does the renaming (the networked `m_szBoneRenameSrcPrefix` and `m_szBoneRenameDstPrefix`).
- **Root motion.** On the scene's spot the actor does not move, and the root bone's travel shows in the pose. In a group model each skeleton starts apart from the others, so the actors stand where their skeletons are.
- **Positions as they stand.** The model is posed from its own header (`CalcBonePosition` adds the values to that file's bind), so its positions are taken as they are, not laid on the actor's own bind as an included shared move is ([models.md](../formats/models.md#animation)). OpenBL marks a scene's model so by `rename_bones`, with empty prefixes when the actor has no `bonerename`. Laid on the actor's bind, the tutorial's alley fight (`jack_VS_sabbat.mdl`) lost its actors until 2026-12-08: Jack's skeleton (`Bip02`) starts 771 units up, so he sank 760 units under the alley, and `sabbat_redshirt_5` (`Bip03`) stood off its marks.
- **Seen where the body is.** The actor's entity stays on the scene's spot while the cinematic carries its body away: `sabbat_redshirt_5` is thrown some 800 units down the alley by the phones. OpenBL fits each character's box and leaves to its posed bones (`CharacterRenderer::fit_to_pose`), and always poses a scene's actors, so a body is drawn where it is, not culled where its entity stands. The original's render bounds for an actor playing its scene's model come from its posed hitboxes (`C_BaseAnimating::GetLocalRenderBounds`, `client.dll` 0x10094350); OpenBL's box is the bones' with 24 units round them (*OpenBL's*). The original also lights such an actor from the middle of those bounds, where its body is ([RENDERING.md](../RENDERING.md#models-vertexlitgeneric), "A character's lighting origin").
- **The player's puppet.** The controller NPC is never drawn: the player's body is drawn where it stands, playing what it plays ([scripted_sequences.md](scripted_sequences.md#the-players-puppet)). In a cinematic the body takes the puppet's extra models and bonerename. Its box follows its posed bones, and it is always posed, as an actor's body is (`render::PlayerBody::extra_models`). `sp_ninesintro`'s player rides in the cab, gets out, and is knocked down with the bat some 2600 units from the scene's spot.
- **The end.** When the scene ends or is cancelled, the extra models are gone, and the actor goes back to its idle.

## `hide_ents`

`hide_ents` 1 (`0x100826b0`) hides the characters that would spoil the scene while it plays, and shows them again when it ends or is cancelled. The original takes those that hate the player, or have the player for enemy while fighting. OpenBL takes the NPCs whose `player_reaction` is hatred (`D_HT`). The scene's own actors are never hidden.

## Instanced scenes

The game can also play a `.vcd` on one NPC without a map entity: an instanced `scripted_scene` (`0x102c0520`). The haven newscaster tells his stories this way ([news.md](news.md)). OpenBL makes a `logic_choreographed_scene` for it (`SceneEntity::play_on`):
- every actor the scene names is that NPC;
- it is removed when it ends or is cancelled;
- a save keeps it, and whose it is.

## Not built

- `force_lod_2` (a networked flag the client was not read for). `force_lod`, without the `_2`, is read by nothing.
- Captions.
