# Runtime animation

How OpenBL plays the animations described in [formats/models.md](formats/models.md). Code: `src/anim` (`openbl/anim/animation.hpp`); tests: `tests/test_animation.cpp`.

## Sampling a sequence

A sequence plays one animation, or a **blend grid** of up to 16 × 16 animations laid out along one or two pose parameters (`move_yaw` for running directions, `aim_yaw`/`aim_pitch`, `hit_yaw`).

- **Grid position.** Each axis maps its pose parameter's value from the sequence's blend start to end onto the grid's cells, and the pose blends bilinearly between the (up to) four surrounding animations. Values outside the range are clamped; looping parameters (`wrap` 360, e.g. `move_yaw`) wrap into the range first.
- **Broken cells** (grid entries that reference a missing animation) drop out, and the other weights are renormalised.
- **Cycle.** Cycle 0 to 1 covers frames 0 to N − 1 of each animation, interpolating between neighbouring frames. Looping sequences wrap; others hold their last frame.
- **How long a pass takes** (Source's `Studio_CPS`): each blended animation's cycles a second, fps / (N − 1), weighed as the blend weighs it. The cells of a move blend differ in length: the shared male `walk` is 46 frames backward (1.5 s) and 37 forward (1.2 s), the female walk forward 37 frames at 34 fps (1.06 s). `anim::sequence_duration(file, seq, params)`. The ground speed at that pose is the blended root motion over a pass, by that time (`Studio_SeqMovement`; `anim::sequence_ground_speed(file, seq, params)`). The animation player re-times a track's cycle whenever its pose turns it to another way (`AnimationPlayer::retime`), from that moment on, so the cycle does not jump.

  Before this a pass always took its first animation's time, the backward walk's or run's in every move blend: an NPC walking forward at the forward walk's own 53.8 units/s played its legs at 0.8 of their pace (the female walk at 0.7), and its feet slid.
- **Blending poses.** Positions interpolate linearly; rotations use a normalised lerp along the shorter arc.

Checked on Andrei's `run` (9 cells across `move_yaw` −180…180): both ends give the same pose (`run_180`), and values between cells give poses between them.

## Transitions

`AnimationPlayer::play` starts a sequence and fades it in over its `fade_in` time, while the previous sequence keeps playing underneath. Fully covered sequences are dropped. Using the new sequence's fade-in is an assumption; the original could also use the old sequence's fade-out.

Sequences can come from the model's include files (e.g. `models/character/shared/male/*.mdl`); poses are mapped to the model's bones by name.

`set_rate` changes how fast the current sequence plays from a moment on, keeping its cycle there. A sequence's **ground speed** (`sequence_ground_speed`, Source's `GetSequenceGroundSpeed`) is its first animation's root motion over its duration; each movement piece's displacement is from the start of the animation, so the last piece's is the whole. Within a piece the speed runs from its start speed to its end speed ([formats/models.md](formats/models.md#animation): `sequence_root_motion`), which is what a lunge's first frames look like and what the player's movement holds to its fastest pace ([scripting/melee.md](scripting/melee.md#the-lunge)). The player's body plays moving sequences at its speed over theirs ([CAMERA.md](CAMERA.md#the-players-body)).

## In the program

NPCs play an idle picked by weight among their model's `ACT_IDLE` sequences, as Source's `SelectWeightedSequence` picks an activity's sequence (`anim::pick_weighted`: each in turn takes the place with a chance of its activity weight over the weights seen so far), starting at a random cycle. Every NPC that includes the shared `misc.mdl` has four: `idle01` (looping, weight 30) and the one-shot `fidget01`…`fidget03` (weight 1 each). Each time the idle finishes (a loop come round, a fidget's end) the next is picked the same way, so `idle01` mostly loops on and a fidget plays now and then; a request for `ACT_IDLE` (reactions, combat) idles the same way. Until this, OpenBL took the first `ACT_IDLE` it found, which for 196 of the 229 NPC models in `models/character/npc` is the one-shot `fidget01`: they held its last frame from about 2.5 s on, standing frozen everywhere and in conversations. Who idles so, and who by their disposition's stances, is [below](#stances-outside-conversations). To look at a sequence, `VTMBRemastered --npc-sequence NAME` makes every NPC play it by label or activity, and `--pose NAME=VALUE` sets pose parameters, e.g. `--npc-sequence ACT_RUN --pose move_yaw=90` for a sideways run, on the spot.

**A new model** (`CharacterRenderer::set_model`: a croucher's spawn swapping the map's `stalker.mdl` for the crouching woman's, a boss changing shape) makes the character's animation anew on the new bones: an idle at once, then what the simulation asks for, played again at the next update (`Instance::replay`). Until 2026-12-18 that replay was asked by numbering the last sequence played one past the one wanted. The numbers are the program's stamps, so the next sequence asked for could carry that very number. `la_malkavian_2`'s first croucher had her model set before her first sequence (wanted 0, played 1), and her madness was stamp 1. She stood in `idle01` for good, hands on her hips by the wall, while her madness ran underneath.

## Conversation stances

An NPC in a conversation plays its disposition's **stances**, as vampire.dll's `CAI_BaseNPCTroika` does under `TASK_RUN_DIALOG` (`game::ConversationBody`, driven by `MapScene` from the line's voice and choreography). The original does not use `ACT_IDLE` or the `Converse_*` loops of `conversations.mdl` here. Those loops appear only in two maps' `scripted_sequence`s; `ACT_CONVERSE_NORMAL_TALK`/`LISTEN` are registered but nothing plays them.

- **The sequences** (precache, 0x100ec640). Each disposition's `Animation Name`, lowercased, gives exact labels per model: `stance_<name>_idle_1..3`, `stance_<name>_fidget_1..3` and `stance_<name>_trans_<k>_<j>`. A missing `idle_1` is the model's heaviest `ACT_IDLE` sequence (`idle01` on every model that includes `misc.mdl`), and a missing `idle_2` or `idle_3` is `idle_1`. A missing fidget is its stance's idle, and a missing transition is the idle it leads to.
  - The shared `stances.mdl` has idles 1–3 for 18 names. Only Therese has fidgets, and the only transition is the male `Stance_Neutral_Trans_1_2`.
  - "Very Frightened" (Fear level 2) and "Lily" have no stances on any model, so those NPCs idle in `idle01`.
  - Every stance is a 201-frame loop at 30 fps (6.67 s), fading in over 0.45 s (0.5 s for the Neutral idles).
- **The stance.** The NPC keeps a stance index k (0–2) from one conversation to the next. Each time the shown sequence finishes, the next is picked (`GetDispositionSequence`, 0x102c12a0):
  - **Speaking:** stance k's idle, so the loop plays on.
  - **Waiting for the reply:**
    - After a fidget or a stance change, back to the idle.
    - Otherwise, a fidget with `Standing Fidget Chance` (50).
    - Otherwise, if more than `Standing Stance Change Threshold` (3 s) has passed since the last change, another stance with `Standing Stance Change Chance` (80).
    - Otherwise the idle.
  - A chance c succeeds when c > RandomInt(1, 100), so c − 1 times in 100.
  - **Changing stance** (0x102c1230) picks one of the other two stances at random, through `trans[k][k']`.
- **Pauses in a line** (0x102c1680). When a choreography `silence` event starts (its parameter is the pause's length, 0.11–17 s, median 0.26) and the pause is longer than `Talking Stance Change Threshold` (0.15 s), the stance changes at once with `Talking Stance Change Chance` (65). 3,094 of the 5,231 dialogue lines have such pauses, about one per 4.5 s of speech. This is the posture shift the footage shows partway through a line.
- **A new disposition** (`npc.SetDisposition`, 0x102c0f70) switches the body at once, in the same stance k:
  - to `stance_trans_<from>_<k>_<to>_<k>`, else `stance_trans_<from>_1_<to>_1` (none ship);
  - else the new disposition's idle.
  - The same disposition again changes nothing.
- **Finding the disposition** (0x100ec530). The first entry whose name begins with the one given, at the level given, then each level below. So "Flirt" (99 calls) finds "Flirtatious". If nothing matches, Neutral at level 1. Entries after Neutral inherit its values, and `CopyDataFrom` copies another entry first.
  - The DLL defaults a missing `Standing Stance Change Chance` to the threshold read just before it. OpenBL inherits it like the other fields. Every entry that omits it omits the threshold too.
- **A line's `sequence` event** (127 lines, e.g. Smiling Jack's `Smiling_Jack_line141_col_E`) plays its sequence at once, at its own pace, then goes back to the stance.
- **A line's `gesture` event** (505 dialogue lines) plays its sequence as a layer over the stance (`AnimationPlayer::gesture`; `DispatchStartGesture`, 0x10081510, into one of `CBaseAnimatingOverlay`'s four layers).
  - **Timing.** The sequence is stretched to the event's span, played once and dropped at its end. The event's ramp is not used.
  - **Weight.** It rises over the first 0.2 of its cycle and falls over the last 0.2, eased as 3w² − 2w³ (`CAnimationLayer::StudioFrameAdvance`). A snapping sequence (flag 0x2) gets no ramp.
  - **What shows.** The gestures are whole-body animations made for their line, laid over the stance bone by bone by the weights in the animation (each bone's record opens with one), so at full weight the gesture covers the stance wherever its bones weigh 1. The stance keeps running underneath and shows again as the gesture fades. On an 11 s line each ramp takes about 2.3 s, as the footage shows Jack settling.
  - **Coverage.** 493 of the 523 dialogue gestures are on their NPC's model, almost all in its own .mdl. 28 of the 30 missing ones are `Smiling_Jack_Reg_*` on `Smiling_Jack.mdl`, which plays nothing for them in the original either.
- **Where OpenBL differs:**
  - **The start.** The original keeps the NPC's current sequence until it finishes, then switches to the stance. OpenBL crossfades to the stance at once, under the camera's fly-in.
  - **A cut line.** When the player cuts a line short during a sequence event, the original snaps the NPC to the stance in one frame (`StopDialog`, seen in the footage). OpenBL crossfades.
  - **A gesture cut off.** When a line is cut short or the next one begins, the original drops the gesture at once (`RemoveAllGestures` when the next line plays). OpenBL fades it out over 0.3 s. The original also holds the replies back until a gesture's tail has played (201 gestures run over 0.3 s past their speech); OpenBL shows them when the voice ends.
  - **From a script.** `npc.SetGesture(NAME)` (Python, `vampire.dll` `0x10197f70`; only a combat character has it, any other entity raises "SetGesture needs to be called by a combat character.") looks the sequence up on the character's model and adds it as a gesture for its length (`AddGestureSequence`, `0x10099140`), the same layer a line's gesture uses. OpenBL hands it to the same player (`World::script_gesture`, the program's `play_gesture`). The Antitribu mod calls it 81 times; the game's own two calls (`tourette.dlg`, lines 901 and 911) are written `npc.SetDisposition(...) and npc.SetGesture(...)` and never run, in the original either, as `SetDisposition` gives None. Test: "SetGesture hands the game a sequence" in `tests/test_script.cpp`; not seen in a game run.
  - **The end.** Afterwards the NPC's body carries on in its stances, as an idle NPC's does (below).
- **The turn.** At the start the NPC turns toward where the player stands (`Session::start_dialogue`; `LookAtEntity` sets the ideal yaw once). It turns at 450° a second (`MaxYawSpeed` 45 in a stance, times 10, 0x102e1e20), the first tenth of a second at once, for as long as the conversation lasts.

## Stances outside conversations

An idle NPC plays its disposition's stances all the while, not `ACT_IDLE` (`game::NpcBodies`; one body an NPC, shared with its conversations, as the original keeps its stance on the NPC).

- **Who.** The classes whose `SelectSchedule` falls through to `CAI_BaseNPCTroika`'s (0x102af660): the humans, pedestrians, cops, guards, hunters and vampires (`game::disposition_idle_class`). In the Idle state that function ends in `SCHED_TROIKA_IDLE_DISPOSITION`, unless a patrol, a follow leader, a door or `use_interesting` takes over first. Not the animals, rats, zombies, cameras, or the bosses with schedules of their own.
- **The pick.** Each time the sequence shown finishes, `GetDispositionSequence` picks with the disposition's Standing values (above). Outside conversations the original picks twice in the same think (`SetActivity` 0x10272684, then `MaintainActivity` 0x102728a1) and shows the second:
  - a first pick's stance change shows without its transition;
  - a first pick's fidget does not show at all;
  - stances change about twice as often: 0.86 changes per loop end for Neutral, one every 7.4 s, against 0.44 in a conversation (`tests/test_npc_bodies.cpp`).
- **Looking around.** Every 5 s the idle schedule is picked again. An NPC with `allow_alert_lookaround` (and no patrol) then rolls min(30, 5 × (enemy sightings + 2)) in 100 to look around, 10 for one that has met no enemy (0x102af7f4): `ALERT_LOOK_AROUND_NI`, `ACT_ALERT_FIDGET_LOOKAROUND` for 3 to 6 s, then up to 2 s idle. A model without that fidget stays in its stance, as the original falls back to `ACT_DISPOSITION` for an activity with no sequence. OpenBL rolls only for NPCs in view.
- **Who keeps the weighted idle:**
  - NPCs with `use_interesting` 1 (446 standing humans, Doris and Jack among them). They go about their interesting places ([scripting/interesting_places.md](scripting/interesting_places.md)), whose types say what they play; at a place of an idle type (`Idle`, `Citizen_Idle`: over half of them) that is the renderer's weighted `ACT_IDLE`.
  - Models without the disposition's stances (the cabbie). The original loops one weighted `ACT_IDLE` pick forever there, sometimes a fidget; OpenBL keeps picking by weight.
- **Where OpenBL differs:**
  - The first stance starts at a cycle of the NPC's own, so crowds do not move together. The original starts every stance at 0.
  - An NPC back from a reaction or a fight picks at once and crossfades. The original lets the last sequence finish.
  - The stance index is not saved (the original saves `m_CurrStance`).

## Armed NPCs

An NPC's `additionalequipment` is its weapon, held from the start (over 550 NPCs in the Steam maps hold a knife, a pistol, a katana, a bat…). In `vampire.dll` each weapon class has a table that turns the activity an NPC asks for into the weapon's own: `ACT_IDLE` into `ACT_IDLE_KNIFE`, `ACT_WALK` into `ACT_WALK_KNIFE`, `ACT_WALK_RELAXED` into `ACT_WALK_RELAXED_KNIFE`, `ACT_AIM` into `ACT_READY_KNIFE`, and so on for runs, turns, dodges, look-arounds and knockbacks (the classes' `ActivityList`s; 110 entries for the bat). A model that lacks the weapon's activity plays the plain one.

OpenBL does the same in one place: `game::NpcActions::arm(id, suffix)` names the NPC's weapon, and every activity asked of it afterwards is looked up as the weapon's first. The suffix is the item's `anim_prefix` in capitals for a melee weapon and the gun's class for a gun (`game::NpcCombat::weapon_suffix`). So an armed patroller walks with its weapon's walk, a scripted one runs with its run, and an armed NPC with nothing to do stands in its weapon's idle (`knife_idle`, with `knife_fidget` now and then as the renderer picks among the activity's sequences).

- A weapon put away plays nothing of the weapon's: an armed NPC idle with the player it does not hate, or at a `holster_weapon` place, stands in the plain activities ([scripting/interesting_places.md](scripting/interesting_places.md#the-weapon-put-away)).
- Sequence labels and activities that already name a weapon are played as asked.
- An NPC whose disposition's stances show (see above) keeps them, weapon in hand. Whether the original's weapon idle or its stance wins there was not read.
- A weapon class has several tables, tried in turn (`game::weapon_tables`; each class's run of tables lies 0x534 bytes apart in `vampire.dll`'s data, by their `ACT_IDLE` rows): the bat's own (`BASEBALLBAT`, and the plural for the fists and claws), then the shared one-handed set (`MELEESHARED_ONEHAND`), then the katana's; the katana's own, the one-handed set, the bat's; the bush hook's and the sledgehammer's the two-handed set (`MELEESHARED_TWOHAND`) and each other's; the knife's, the tire iron's, the claws' and the fists' the one-handed set; the Chang brothers' claw the claws' and the one-handed set, their blade the katana's, the one-handed set and the bat's; the .38, the Glock, the Anaconda and the Desert Eagle `PISTOL`; the Ithaca, the Remingtons, the Steyr, the super shotgun and the crossbows `TWOHANDED` (the Enfield's tables were not found: OpenBL gives it `TWOHANDED`). So a Glock's cover crouch, which the models have only as the pistols' (`ACT_MIDCRUNCH_IDLE_PISTOL`), is played. The sheriff's sword, the werewolf, the mac-10 and Uzi and the flamethrower have one table.

## Eyes

All the looking is done by the eyes. No character model has a bone controller or a head pose parameter (`aim_yaw` and `aim_pitch` are for weapons), so heads move only as their sequences move them. The NPC talked to looks at the player (`game::EyeGaze`, fed by `MapScene` each frame), as vampire.dll's look (0x1026b810) and eye fidget (0x102c0010) have it:

- **The target** is the eyes of whom it talks to: the player's feet + 64, `EyePosition`. For a camera shot with `DialogPOV` (50 of the 72), it is where the camera is heading instead (its goal, `CBaseCineCam::EyePosition`; vampire.dll 0x1026b871), so in a close-up the NPC looks into the camera. Outside the cone it looks ahead, not at the player. The player must be within 30° of the way the head faces (dot > 0.866); otherwise the eyes look 25 units straight ahead. OpenBL takes the eyes' position and facing from the posed eyeballs: the point between them, and the way they rest (`CharacterRenderer::eyes`). The original uses the head bone and the model's `$eyeposition`, about 7.7 units further back.
- **Easing.** The eyes move toward their goal by the disposition's `Eye Turn Rate` (0.9) of the remaining way per update, and the original updates every 0.03 s in a conversation. OpenBL applies it per 0.03 s of time, whatever the frame rate.
- **Glances.** When the eyes have arrived and an interval of `Min Interval` to `Max Interval` has passed (5–8 s; the first one too, where the original glances at once), they step through the `Fidget Points`. Each is a keypad direction, 1–9: ±20° in pitch and yaw from the head's facing, 25 units out, 7 8 9 up and 1 4 7 to the NPC's left. Each step is held `Hold Min` to `Hold Max` (0.15–0.25 s) after the eyes arrive, then the eyes go back, both ways at the `EyeTarget`'s own `Eye Turn Rate` (0.3).
  - Neutral's points are all −1, meaning one direction at random.
  - Anger's are [0, 2, 0]: the player, down, the player.
  - Apathy's are [7, 8, 9]: an eye-roll.
  - Lay and Damaged have [0, 0, 0]: no glance shows.
  - The footage shows one: the Killer's eyes up and back in 0.23 s.
- **Outside conversations** every NPC in view within 1,200 units of the player looks, in this order (0x1026b810):
  - a glance in progress;
  - its enemy, within the cone: an NPC fighting looks at the player;
  - a random look (0x1026ba90). Of the NPCs and the player standing within 300 units of the point 300 units ahead of its body, and within the cone of its head, it takes the one whose eyes are nearest to where it stands, and looks at those eyes for 1 to 5 whole seconds, or until they leave the cone. With no one, it looks ahead and tries again after 0.5 s. No line of sight is asked. Random looks stay off until 2 s after a conversation.
  - OpenBL leaves out an Obfuscated player, and does not update NPCs out of view or further off (the original slows those to a second and more between updates).
  - **Told where to look.** `LookAtEntityEye`, `LookAtEntityCenter`, `LookAtEntityOrigin` and `LookAtEntityDefault` (`0x10325940` to `0x10325c10`, through `SetLookAtEntity`, `0x10325cb0`) name an entity (`!player`, `!playercontroller`, a targetname). While one is set the NPC's own choice above is not run (`0x10324785`): its eyes are on that entity's eyes or origin every frame, on the point 300 units ahead while the entity is outside the cone, with no easing and no glances; `LookAtEntityDefault`, or the entity's removal, gives the eyes back. `LookAtEntityCenter` sets the eyes' mode too, not the centre's ([ORIGINAL_ISSUES.md](ORIGINAL_ISSUES.md)), and OpenBL keeps that. The end sequences use them (the Prince's eyes on the key, Ming Xiao's on the player). OpenBL: `Npc::look_at`, `EyeGaze::Look::scripted`; saved. Built 2026-12-25.
  - Not done: the original's looks at its navigation waypoint and at combat and danger sounds.

The renderer aims each iris at the target and lets the lids follow ([RENDERING.md](RENDERING.md#eyes-eyes)).

## Facial flexes

Code: `openbl/anim/flex.hpp`. A face is driven by **flex controllers** (44 on a typical head: `blink`, `smile`, `jaw_drop`, `right_lid_raiser`, ...), each with a range (0 to 1 on the shipped heads):

1. **Rules** turn controller values into flex weights: one stack program per flex, run in file order so a rule can read flexes computed before it ([formats/models.md](formats/models.md)). Flexes without a rule weigh 0; division by zero gives 0.
2. **Mesh flexes** turn a flex weight into a morph scale with their four-point ramp (fade in, hold, fade out).
3. The **vertex offsets** of every active mesh flex, times its scale, are summed per vertex.

On the GPU, every vertex any flex can move has a slot (a vertex attribute); a character's summed position and normal offsets go into its per-draw shader data, two float4 per slot, and the vertex shader adds them to the bind-pose position and normal before skinning (the lighting renormalises the normal), so creases of a smile shade as they move.

After the rules, each eyelid flex is set to its lid's height from its lowerer, neutral and raiser flexes ([formats/models.md](formats/models.md), "Eyeball").

Lip-sync drives the controllers while an NPC speaks (below). `VTMBRemastered --flex NAME=VALUE` sets a controller on every NPC, e.g. `--flex smile=1 --flex jaw_drop=0.6` or `--flex blink=1`.

## Lip-sync

Code: `openbl/anim/lipsync.hpp`. Read from the original's `client.dll` (the per-frame flex setup, the phoneme loop and its viseme function):

- **Phoneme sets.** A character speaks with two: the default, `expressions/phonemes_male.vfe` for a man (the NPC's `base_gender` set) or `expressions/phonemes.vfe`, and its own, `expressions/<model name>_phonemes.vfe` (`doris.mdl`: `doris_phonemes.vfe`; the client builds `expressions/%s_%s.vfe` from the model's name and `phonemes`). A phoneme's code finds its setting in the default set; if the character's own set has a setting of the same name, that one is used.
- **Timing.** At `t` seconds into the voice (less `phoneme_delay`, 0), each phoneme of the `.lip` file counts for the share of the window [t, t + w] it covers, w being its own length held between the model's phoneme filter limits (header 0xe8: 0.065 to 0.1 s on most heads; the cvars `phonemefilter_min` and `phonemefilter_max` replace them when both are set, default 0). Its setting's values, times that share, are added to the controllers of its keys. Phonemes ahead of the window, or behind it, count nothing.
- OpenBL takes `t` from how much of the voice has gone to the sound device.

## Faces

Code: `openbl/game/face.hpp`. An NPC's face is the one vampire.dll's `CBaseCombatCharacter::UpdateExpressions` (0x10106050) keeps. Every NPC has one, talked to or not.

**Who has a face.**
- `UpdateCharacter` (0x103246d0) runs `UpdateExpressions` for the player and for every NPC with `bits_CAP_ANIMATEDFACE` (0x800000). `CAI_BaseNPCTroika::Spawn` adds that capability (0x10298df7): every `npc_V*` class but `npc_VCamera` and `npc_VCameraSecurity`. Nothing removes it.
- `CAI_BaseNPCTroika::Activate` (0x1028e310) sets each NPC's `default_disposition` as the level starts, so the face is there from the first frame.
- Nothing in `UpdateExpressions` needs a conversation. A conversation only adds the line's events and the talking expression.
- *OpenBL's:*
  - An NPC with nothing pulling its face (no line, no scene) keeps a face that does not change. So it is worked out once, and again only as its disposition or AI state changes, looked at every 0.03 s (`resting_faces` in the program). One that has spoken is left alone likewise once nothing pulls it any more (`Face::still`, `still_faces`). Until 2027-01-01 everyone who had spoken on a map had their face worked out every frame until the player left it: after a fight in `sm_hub_1`, about 1 ms a frame.
  - The original steps faces every 0.03 s within 512 units of the player and more rarely farther away, up to 8 s. The flex weights are kept between steps.
  - The player's own face is not set (the original's would be expression 0).

**The AI state's face.** A change of `NPC_STATE` (`OnStateChange`, 0x102ae140, then 0x102adfe0) replaces the disposition's expressions:

| State | Resting | Talking | Weight |
|---|---|---|---|
| COMBAT | Anger | Anger_No Deform (with the space) | 1 |
| HUNTING, ALERT, CRIMINAL_SUSPICION | Anger | Anger_No Deform | 0.5 |
| FLEEING, COWERING | Fear | Fear_NoDeform | 1 |
| any other | the disposition's | the disposition's | the disposition's |

OpenBL's states map onto these as follows:
- An NPC engaged in a fight is COMBAT; one hunting the player out of sight is HUNTING.
- Fleeing and cowering are FLEEING and COWERING.
- Suspicion is CRIMINAL_SUSPICION.
- A noise turned to, looked into or looked about is ALERT.
- *OpenBL's:* a zone's act looked into also counts as ALERT; its state was not traced.

Code: `game::state_face`, `NpcFaceState`, `animated_face_class`; the program's `face_state`.

**What pulls on the face.**
- **The line's expression events** (`.vcd` `expression`; 1,127 events in 228 dialogue lines: Lacroix, Jack, Larry, Mercurio, Jeanette, Therese and others).
  - Each pulls the expression its `param2` names. The `param` set name is not read.
  - The name is looked up, trimmed and in any case, in the character's own `expressions/<model name>_expressions.vfe`, then in the shared `expressions/expressions.vfe`. A name found in neither is dropped, as the DLL drops it: 19 events, Jeanette's 'eyes narrowed' and 'Joy_NoDeform' and three of Mercurio's.
  - An event starts when the line reaches it. Its weight follows `CChoreoEvent::GetIntensity` (0x10076280): HL2's `Catmull_Rom_Spline_Normalize` through the ramp's (time, value) points, with (0, 0) before the first and (duration, 0) after the last, clamped to 0–1. The weight is 1 throughout without points, and 0 in the event's first millisecond.
  - The line keeps its own clock (the voice's while it plays). That clock carries on after the voice, for the 24 events that end up to 0.7 s after the speech.
- **A loud expression** (the loud handler, 0x102c17ff). When the voice reaches a `loud` event, it picks one of the disposition's `LoudExpressions` (Neutral's: Raised Both, Raised Right, Raised Left, Lowered Both), unless the last one was pulled less than hold + fades + 0.1 s ago.
  - It pulls at full strength: the DLL passes 1.0, and the table's `intensity` (0.25) is read but never used.
  - It fades in over 0.45 s and out over 0.5 s with smoothstep, holding in between for the loud event's length clamped to 4–10 s (so 4 s).
  - The pick draws from the DLL's slot count, not the names. The count grows with each entry that inherits the names (0x100ebdc3): 5 for Neutral, 9 for an entry with a block of its own. So 1 pick in 5 (Neutral) or 5 in 9 finds nothing, yet still blocks the next.
- **The disposition's expression** (`vdata/system/dispositiontable.txt`): the resting one, or the talking one while it speaks (`Joy` and `Joy_NoDeform`). The disposition is the one a dialogue line set (`npc.SetDisposition("Anger", 3)`, 2,080 calls), else the NPC's `default_disposition` at level 1.

**How they combine.**
- A new line or a cut line ends everything the last line pulled (`FadeoutExpressions`, 0x101063a0).
- Each expression is a whole face: its `.vfe` values above 0 on its controllers and 0 on every other. The `.vfe` weight column is never read.
- Each update, every active expression in the order it began pulls every controller f to f (1 − w) + value × w (`BlendTowards`). Then the disposition's expression pulls with weight intensity × (1 − Σw), if that weight is positive. So while the weights reach 1, the disposition's expression is gone.
- The original keeps the face from one update to the next and steps it every 0.03 s. It settles within two or three steps, at b / (1 − a), where a is the product of the (1 − w)s and b is one update applied to a blank face.
  - OpenBL takes that settled face directly, the same at any frame rate. With one event of weight w over the disposition's D, it is (w²T + (1 − w)D) / (1 − w + w²).
  - Lacroix's first line matches values worked out from the DLL's code to 0.002 (`tests/test_face.cpp`).
- **Lip-sync** (below) is added on top, as the client adds its visemes to the weights the server sends. The client's blink replaces any expression's `blink`.

**Where OpenBL differs.**
- **Missing expressions.** OpenBL pulls toward a blank face whenever an expression is missing from the character's sets. The original:
  - A disposition's resting or talking expression that is missing ('Happy', 'Frightened', 'Joy_NoDeform') becomes expression 0. `SetDisposition`'s lookups (0x100ec360 and its talking twin) return the index only when it is valid (0x10012db4), else 0. Which expression index 0 is was not traced.
  - A state's 'Anger' or 'Fear' that is missing stays −1 (`LookupExpressionIndex`, 0x10106a40, unchecked). `UpdateExpressions` then returns at once, so the face freezes while the NPC is in that state.
- **Network quantisation.** The original rounds the weights to 1/64 to network them. OpenBL does not.
- **The 0.03 s steps** are taken as their settled result, as above.

**Dispositions.** An entry is chosen by name and `DispositionLevel` (the first of each pair: Anger level 1 appears twice), falling back to its level 1, then to the entry whose `Animation Name` it is (78 dialogue lines call Flirtatious "Flirt"), then to Neutral. It starts from Neutral's values ("The "Neutral" disposition must be the first on in the list, it is what the others will get their starting values from"), then those of the entry its `CopyDataFrom` names (the first of that name). An entry naming a resting expression but no talking one (Anger, Enraged) talks with its resting one, as the DLL reads it ("Talking Expression" defaults to the entry's own "Expression Name", 0x100ebb5d). The body's stances and the eyes follow vampire.dll's own lookup, which matches names by their start ([Conversation stances](#conversation-stances), [Eyes](#eyes)).

## Blinking

NPCs blink only within 512 units of the player. The server toggles the blink (`CBaseFlex::Blink`, 0x100b5ce0) from the Troika update 0x102bff20, which counts down only within 512 units of the closest player. The client plays the curve below at each toggle. Farther away, OpenBL starts the countdown again without a blink (`CharacterRenderer::set_blink_centre`). The player's own body blinks wherever it is; the player's blinking is not traced.

Characters whose heads have a `blink` controller blink every 2.5 to 6 seconds (`vdata/system/dispositiontable.txt`: "Min Blink Interval" and "Max Blink Interval", 2.5 and 6.0 in every disposition that sets them under that name; the five entries written `"MinBlinkInterval` lack a quote and the DLL reads only the spaced name). Each blink is the client's: 0.3 seconds, the controller at 2√cos x folded back below 1 (2 − v above it), x running from π/2 to 0, so the lids close fully a little past half way and reopen. Each character's first blink falls within its first 6 seconds, at a time seeded per character so crowds do not blink together.

Checked against the original: the killer's and Doris's mouths in footage of the diner open and close over the same range; the keys of every phoneme of their lines are controllers of their heads.

## Cloth

Hair, skirts, coats and fur on 53 models are particle cloth ([formats/models.md](formats/models.md)). The original simulates them in `StudioRender.dll` as it draws a model, in one 0x6c-byte object per model instance and piece. `anim::ClothSimulation` (`openbl/anim/cloth.hpp`) follows it rule for rule, and `tests/test_cloth.cpp` checks each rule.

**Space and time.** Pieces live in world space: StudioRender's bone matrices take the pose to the world, so a character who walks or turns leaves its cloth trailing. Each draw steps the piece by the time since its last draw: `0x2c0029c0` adds the frames since then × the frame time that `0x2c001030` keeps. Only a model being drawn has its pieces stepped, so OpenBL steps a character's cloth only when the view draws it: not when it is hidden or outside the frustum. Stepped while merely in the PVS, `sp_theatre`'s Sheriff kept his coat as the courtroom scene slid him 300 units out of sight at the Embrace, and it caught on his legs for good. The time T is cut into n = ceil(300 T) substeps, at most 30, of T / n each (`0x2c001e50`; its x87 control word 0x1b3f rounds up).

**A new piece** starts from the skinned shape and relaxes 15 passes against last frame's colliders, keeping no motion. A pass is the first constraint group, the second, the first again, then the collisions. A piece is new on its model's first draw and when it has not been drawn for more than two frames (the original frees it and makes it again). A frame longer than 0.25 s also starts the piece again this way, then steps the whole frame anyway.

**Each substep** k of n, with frac = k / n:
1. **Attached particles** (the first ones of the piece) go frac of the way from last frame's skinned position to this frame's.
2. **Free particles** move by Verlet integration (`0x2c002a30`): new = cur + c (cur − prev), then down by g h².
   - c = 0.97 × h / h_prev. h_prev is 1 s as a piece starts, so the first substep carries almost no motion.
   - g = 384 × the piece's gravity scale, the float that starts its header (0.3 to 8: 3 on the female Tremere's and Malkavian's first outfits, 8 on the Chinatown hostess, 1 on Beckett's coat, 0.3 on furniture cloth).
3. **First constraint group:** each pair goes back to its rest length. With d = b − a and s = 1 − rest / √(|d|² + 10⁻⁴), a += ½ w_a s d and b += ½ w_b s d. The weights' magnitudes sum to 2 and an attached particle weighs 0, so this is an exact projection.
   - The original's SSE path (`0x2c002d90`, taken on any CPU with SSE) solves four constraints at once from one reading of the positions, in batches sized by the piece's byte array. Its approximate reciprocal square root (`rsqrtps`, 12 bits) leaves lengths within about 0.04%. Its x87 fallback (`0x2c0030a0`) uses the Jakobsen approximation of the square root.
   - OpenBL's: the constraints in order, with an exact square root. That is the same wherever a batch shares no particle. Only 13 batches in the game share one (both wolf forms, the stripper, Misti); there the original sums both corrections from the same reading.
4. **Second group, minimum distances only:** with d = a − b, a pair closer than its rest length (|d|² ≤ rest²) moves apart by f = rest² / (|d|² + rest²) − ½: a += f w_a d and b += f w_b d (the Jakobsen approximation of pushing it back out). Each piece stores these rest lengths as a constant fraction of the bind distance (0.001 on Jeanette's skirt, 1 on Beckett's coat), so they keep folds from collapsing without pulling the piece together.
5. **First group** again.
6. **Collisions** (`0x2c0031a0`), triangle by triangle (a, b, c), against every capsule and then every sphere.
   - With n the unit direction from the collider's axis segment (or centre) to a, and dist that distance, the plane is n · p = n · a − dist + radius: tangent to the collider, facing a.
   - The other two corners are pushed out to the plane when they are behind it, attached or not. The first corner is never pushed by its own triangle.
   - The colliders are the model's capsules and spheres (36 and 20 bytes; [formats/models.md](formats/models.md#cloth)), moved by their bones. For every model but the player's own, they include the player's capsule (`client.dll` `0x10092c00`, id 1): radius 18, from the feet to 72 units up, 10 units ahead along the player's yaw. *OpenBL's:* whoever the player holds (a feed, a silent kill, a zombie's grab) is left without the player's capsule (`PlayerBody::held`). The pair stands on one origin, so the capsule stood inside the coat and threw it about (the owner's report, a hunter in a long coat; the original leaves it out only for a model with a move parent, `0x10092c0c`).
   - Each collider sweeps over the substeps, frac of the way from where it was last frame. The model's own are matched by order while the model's counts hold, the player's by its id. A collider new this frame stands still.

**Normals** (`0x2c002500`), made after the step for the light: each of the piece's *edge triangles* gives the cross product of its two edges, b − a each, to its three corners, and the sums are normalised. A vertex takes its particle's, turned round where bit 15 of its particle index is set (`0x2c02385d`): the back of a double-sided skirt. Until 2026-12-30 OpenBL summed the other triangles, which are there for the collisions and cover only half the cloth, and told front from back by comparing with the model's own normals. That left the light on it wrong wherever the half was uneven: dark blotches on the goth girl's white skirt (the owner's report), 403 of whose 788 vertices were lit over 70° off, and on the female Tremere's first skirt and the Sheriff's coat; Jeanette's and Yukie's skirts hardly showed it. Of the game's 26,183 cloth vertices, all but 582 are now within 37° of the model's own normal in the authored shape, and 73 face against it (`tests/test_mdl.cpp` prints both).

Wind is built in: `C_BaseAnimating` reads `env_wind`, and the free particles' carried motion becomes 0.97 − 0.027 |n · ŵ|. No map places an `env_wind`, though, so it never blows. Hair without cloth may dangle by [bone chains](#bone-chains) instead.

**OpenBL's:**
- Substeps are always a whole 1/300 s; what is left of a frame waits for the next, and a frame too short for one substep steps nothing (its attached particles are still drawn with the skeleton). At the 30 to 60 frames a second the original ran at, its substeps were that long or nearly so (1/60 s takes 5 or 6). At OpenBL's hundreds, the original's rule makes them shorter and uneven. Gravity then falls g h² a substep while the constraints pull as hard every substep, so the cloth stiffens. Each change of length also scales the carried motion by h / h_prev, so it shakes. With the original's rule, a pendulum dragged at 60 units/s trails further behind at an uneven 250 to 1000 frames a second than at 60. With whole substeps it swings the same at both (`tests/test_cloth.cpp`). Frames of 30 substeps or more (0.1 s) take the original's rule; `ClothSettings::whole_substeps` off restores it everywhere.
- A piece whose attached particles jump more than 64 units in one frame (a teleport) starts again where the skeleton is, rather than being dragged across, and its colliders are not swept from their old place. A piece gone non-finite also starts again.

Earlier OpenBL simulated pieces in the model's own space at fixed 1/60 s steps, with a 2% pull back to the skinned shape and a guard keeping skirts in front of the body. In model space a character's motion never reached its cloth, which is why hair hung still. Those additions are gone. The original keeps a skirt off the hips with the spheres it puts there (Jeanette's, Yukie's).

The GPU draws cloth vertices at their particle's position: the renderer brings the particles back into the model's space, and the skinning shader reads them from the per-draw data, like flex offsets. `VTMBRemastered --no-cloth` skins cloth like the rest of the model. In a release build, `la_hub_1`'s 16 cloth characters add about 0.16 ms a frame (the character update takes 0.40 ms against 0.24 ms without cloth). A program `--sequence` slower than 4 fps steps more than 0.25 s a frame, so every frame starts the cloth again from its skinned shape, as the original would at that frame rate.

Not used: the vertex data (StudioRender reads it only with a flag its draw path never passes), and the bodies' LOD data (OpenBL keeps LOD 0). Props with cloth are drawn rigid, because nothing moves them yet. Six prop models have cloth: two tables (`bilttablea`, `italian/table`), the Chinese lanterns (`lantern`, `lanternskins`, each with a sphere), `prep_room_curtain` and `temple/panel_cloth`. The maps place them as static props (`ch_temple_1`'s 29 lanterns, `ch_cloud_1`, `ch_tsengs_1`, `sp_giovanni_3`'s curtain), as `prop_physics` lanterns (`ch_lotus_1`, `hw_warrens_5`), and as 27 `prop_dynamic` panels in `ch_temple_2`, all `StartHidden` (`JumpOut_Panel_Broke_N`, revealed by scripts when someone bursts through a panel; their 101-frame sequence would drive the cloth). Not yet compared with the running game.

## Bone chains

The bones of a model's bone chain table ([formats/models.md](formats/models.md)) dangle and droop as the model moves. 474 chains on 85 models move this way: the male Gangrel's twelve dreads, ears, breasts, coat tails, wings, Ming Xiao's tentacles and Andrei's spikes. The game's code calls them physics chains. `client.dll` simulates them, and `anim::BoneChains` (`openbl/anim/bone_chains.hpp`) follows it rule for rule. `tests/test_bone_chains.cpp` checks the rules. Without them, the Gangrel's dreads stood splayed 50° from straight down as bound, like a mop, where the original's hang beside his face.

**Made** (`0x100ac0f0`, one per record, by `0x10096650` into the entity):
- **Links.** A chain's links are its first bone and each later bone whose parent is the last one taken. Its first bone's parent is the **root** it hangs from; a first bone without a parent gives no links ("first moving bone %s cannot be rootless").
- **Rest.** Each link keeps its place on its parent in the bind pose, the parent's `pose_to_bone` times the inverse of its own.
- **Tip.** A link reaches to the next link's bone: its axis and length are that bone's bind offset. The last link reaches as far as its hitbox's farthest face along an axis of its own (its biggest `max` or `−min`), or else as far as the link before it. A chain of one link without a hitbox reaches 4 units along +x.
- **Radius.** How far below its tip a link reaches. Of its two other axes, take the one most upright in the bind pose; the radius is its hitbox's `max` along it (negated if that axis points down), or −32000 without a hitbox. When the link's longest axis is z, `client.dll` takes y in its place, a slip OpenBL keeps.
- **Parameters.** Max angle is in radians. The spring becomes 10^−spring, the share of a link's swing kept each second. Damping and gravity are taken as they are.

**Each pose** (`SetupBones`, `0x1009022c`), every chain in table order updates (`0x100ac880`) on the bones in the world, after the skeleton is posed:
1. dt is the time since its last update; under 1 ms it is 0, and the update does not count as one.
2. **Fade.** The fade rises by dt / 0.2 (`bc_fade`), or falls by that when the chain is off.
3. **Restart.** A first update, a gap over 0.15 s, or a fade at or below 0 restarts the chain (`0x100ad130`) and leaves the animation's pose. The fade goes to 0, the root's place is kept, and each link's point is put at its bone's origin.
4. **Fading in.** Below a fade of 1, each link's place on its parent is kept as animated.
5. **Substeps.** The frame is cut into n = min(ceil(300 dt), 10) even substeps. Each substep steps the points, carries the root from its last place toward this one (slerp and lerp by i / n), then solves the links.
6. **Settling.** A chain that is new, or reset, first solves once without spring, stills its points, and then takes 2n + 20 ever longer steps of (k + 1) / (2n + 20) of a substep, each stepped and solved. The root is not carried.
7. **Blending.** Below a fade of 1, each link's place on its parent becomes the slerp and lerp from the animated place toward the simulated one by the fade.

**Step** (`0x100ad1c0`): each link's point moves by Verlet integration. It goes on by its last motion times the damping × h / h_prev (the first step after a restart only records h), then down by h × gravity, and stays above the ground plus its radius. The ground is the bottom of the entity's box in the world (`bc_ground`).

**Solve** (`0x100ad2c0`), link by link from the root. The link's rest is its parent's bone times its bind place. The bone turns from its rest toward its point, about the cross of the two directions, by the angle between them times spring^h, at most the max angle. The point then moves to the bone's new tip. A tip below the ground is set on it, and the bone turns there all the way.

A point within 0.57° of its rest (|cross|² < 0.0001) leaves the bone at rest, and the point goes back to the resting tip with no motion kept. So gravity alone cannot start a link longer than about a unit: at gravity 3 a substep drops it 0.01 units. Motion starts it, and so does a restart. Each point then sits on its own bone's origin, so the first solve turns the link toward a direction made only of rounding, by up to its max angle, and gravity holds it from there. The original normalizes rounding to a unit vector too, so its chains start the same way.

The male Gangrel's dreads have gravity 3, damping 0.9, spring 0.3 (half a swing kept a second) and 30°. Gravity against the spring would turn each dread's first bone about 50° from its bind, and the 30° cap stops it there. So the first bones hang 21° from vertical, against 50° as bound, at any frame rate from 20 to 1000 (`tests/test_bone_chains.cpp`). The dreads then hang beside his face, as the original's footage shows them at the Embrace. Gravity 0 chains (breasts, ears) only swing with motion and spring back.

**On and off.** The animation events `EVENT_PHYSICSCHAIN_OFF` (2070) and `EVENT_PHYSICSCHAIN_ON` (2071) name a chain's first bone. `vampire.dll`'s `LookupPhysicsChain` finds the first chain starting at that bone (by name, case ignored), and `TurnOffPhysicsChain` / `TurnOnPhysicsChain` set or clear its bit of `m_nPhysicsChainDisableMask`. A chain that is off fades back to the animation within 0.2 s and then stays restarted. Only Ming Xiao uses the events. Her tentacle attacks hand her tentacles to the animation for the strike, and her regrowth gestures hold a growing tentacle for 7.5 s ([scripting/ming_xiao.md](scripting/ming_xiao.md#the-regrowth)). OpenBL takes the events as the renderer meets them (`CharacterRenderer::collect_events`), from the sequence and from an NPC's gestures (events under 5000, as `CBaseAnimatingOverlay::DispatchAnimEvents` runs its layers').

**Reset.** A network update that moves the entity more than 50 units or turns it more than 60° resets its chains (`0x10094e40` → `0x10096c30` → `0x100ac780`), so they settle at the next update. OpenBL compares from frame to frame.

**OpenBL's:**
- A reset settles from the bones' rest. The original settles from where the links' tips were, so a chain moved 50 units leans back toward its old place by up to its max angle, then recovers over a second.
- The root bone is restored exactly after the substeps; the original keeps the last substep's rebuilt matrix, the same but for rounding.
- Left out: the `bc_override` cvars (`bc_maxangle` 15, `bc_spring` 1, `bc_damp` 0.8, `bc_gravity` 3), which replace every chain's own parameters, and `money`, which scales a one-link chain's bone by 1.

The renderer runs the chains on every posed character (`CharacterRenderer::pose_chains`), including the player's body and the clan screen's figure. It makes them anew with a new model.

## NPC playback rates

An NPC's sequence plays at its entity's `m_flPlaybackRate` (CBaseAnimating `+0x6f4`). Each new sequence resets it to 1 (`ResetSequenceInfo`, `0x10090950`, which the NPC's `ResetSequence` calls every time, `0x10260a50`). A class can set it as its activity changes. The NPC's `SetActivity` (`0x102725d0`) does nothing for the activity it already has. Otherwise `SetActivityAndSequence` (`0x10272490`) resets the sequence, then calls the class's activity hook (vtable `+0x744`; the base's is empty, `0x10295a60`). Ming Xiao's hook (`0x103947b0`, [scripting/ming_xiao.md](scripting/ming_xiao.md)) calls `SetPlaybackAndSpeedScalar` (`0x1008d230`). That sets the playback rate and the ground speed scalar (`+0x564`, which scales the speed she travels at) to one value; a value below 0 sets both to 1. Her swings go at the rate too, as `MeleeSwingUpdate` steps the cycle by the sequence's cycle rate times it (`0x10346dd7`).

In OpenBL:

- **Playing.** `NpcActions::play` and `loop` take a rate. A sequence then takes its duration over the rate: root motion, animation events, footsteps and the step to the chain's next sequence all go with it. A loop asked for again keeps the rate it started with, since the original sets the rate only as the activity changes.
- **Swings.** `MeleeFighter::start` takes the rate too, for the hit windows, the swing's end and its root motion.
- **Walking.** `NpcWalk::rate` plays the gait at the rate and walks as much faster (the speed scalar). `NpcWalk::turn_rate` turns it at its own yaw speed: Source's `UpdateYaw` turns at `MaxYawSpeed` × 10 degrees a second.
- **Drawing.** The rate reaches the renderer as `EntityState::sequence_rate`, which plays the sequence (or the idle it asks for) at it.

Test: "NPC playback rates" in `tests/test_ming_xiao.cpp`.

## Changing shape

`anim::morph_skeletons` changes two skeletons one into the other, as `client.dll` does for the war form's two seconds ([scripting/disciplines.md](scripting/disciplines.md#the-war-form)): bones matched by name move and turn toward one another against their parents and are scaled toward one another's lengths, those without a match shrink away or grow. It takes each skeleton's bones in model space as posed and gives both back. `render::PlayerBody::morph_model` puts a double of that model in the player's body's place, posed by the same sequence, and `morph` (0 to 1) says how far the change is: the renderer fades the body out and the double in by it and gives both the changed skeletons. Test: `tests/test_animation.cpp`.

## Layers

**Layers** (`MdlSequence::layers`; `openbl-cli mdl sequences` lists them): every layered sequence is a weapon sequence, and every layer a weapon overlay: `*_aim_layer` on the aiming sequences of the firearms, crossbow and throwing stars, `*_idle_layer`, `*_bobble_layer` on weapon runs, `*_relaxed_move_layer` on weapon walks. How they play (`client.dll`'s pose of a sequence, `0x10089c40`, which calls itself for each layer): every sequence a sequence names is posed at the **same cycle** and pose parameters, with its own layers, and laid over it at full weight by `SlerpBones` (`0x10088e10`), each bone by its weight in the layer's first animation (the float opening its per-bone record, 1 in full animations). A delta layer (`STUDIO_DELTA` 0x4, the `*_delta` sequences, all with `STUDIO_POST` 0x10 too: flags 0x14) adds its rotation after the pose's (`QuaternionMA`; before it without POST, `QuaternionSM`) and its position; another slerps the bones it weighs toward its own (the `*_aim_layer`s, `*_bobble_layer`s). So a gun's walk carries its aim layer, steered by `aim_pitch`, and its delta bob. Of 427 character models' sequences, 219 are layers, 148 weighing only some bones. OpenBL does the same in `anim::sample_sequence` (every model, every sequence), and gestures blend bone by bone the same way (Source's overlay layers go through `SlerpBones`; OpenBL had blended every bone of a gesture alike). *OpenBL's:* a bone of weight 0 samples as its bind pose; the original samples it as zero (`0x100889f0`), which only its weighted blends meet. Tests: "a sequence's layers" and "layer sequences weigh some bones" in `tests/test_animation.cpp`.

## Not done yet

- **Confirmation against the original**: fade timing, cycle convention ((N − 1) / fps), and the third fade time.
