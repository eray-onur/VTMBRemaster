# Camera tracks

The cutscene camera. A `camera_track` is the first key of a chain of `camera_keyframe`s; played, it runs along the chain. One track gives the camera its place, another what it looks at. 147 tracks and 695 keyframes stand in 40 of the Steam maps: the Chang brothers' chamber, the museum, the endings.

Read from `vampire.dll`: `CCameraKeyFrame` (vtable `0x104536ec`) and `CCameraTrack` (`0x10453b9c`), Activate `0x100cb750`, the walk along the chain `0x100cc430`, the outputs `0x100ccea0`, the lens `0x100cce10`, the player's side `0x1017d280` (position), `0x1017d460` (target), `0x1017d6d0` (restore); and from `client.dll` the blend with the eyes' view (`0x100ffb90`).

Code: `sim::CameraKey` (both classes), `World::camera_override`; the program draws from it. Tests: `tests/test_camera_track.cpp`.

Checked against footage of the original (`chang_brothers_fight.mp4`, the whole of `sp_giovanni_5`): the shot's frames at 0.8, 3.5 and 8 s after the trigger lie on OpenBL's, and the cut at 9.03 s.

## Keys

| Key | On | Meaning |
|---|---|---|
| `NextKey` | both | The next key's name. None: the chain ends here |
| `TimeControl` | both | 1: the way to the next key takes `MoveTime` seconds. 0: it is travelled at `MoveSpeed` |
| `MoveTime`, `MoveSpeed` | both | Seconds, or units a second, from this key to the next |
| `Pause` | both | Seconds held at this key on arriving, before leaving it |
| `RateOut`, `RateIn` | both | The speed it leaves a key with and arrives at one with, against the mean (1 and 1: steady; 0: from or to rest) |
| `Corner` | both | 1: the path's curve ends at this key |
| `FocalLength` | both | The lens. 28.2, the usual, is a 74° field of view |
| `Roll` | both | Degrees about the view's direction |
| `HoldAtEnd` | track | 1: the view stays on the last key when the chain ends. 0: the camera goes back to the player |
| `FromPlayerTime`, `ToPlayerTime` | track | Seconds to blend in from the player's view, and back to it |

`PositionInterpolator` is in every entity (always 1) and is read by nothing.

## Playing

`PlayAsCameraPosition` and `PlayAsCameraTarget` give the player's camera a track in that role and start it. The camera is at the position track's place with its field of view and roll, and looks at the target track's place.

- **Only a target track:** the camera stays at the player's eyes and looks at it.
- **Only a position track:** OpenBL looks as the player looks. The original leaves the last target in place. The maps that play a position track alone give it an NPC to look at ([below](#an-npc-as-the-target)).

Playing a track does nothing else: the player is not frozen by it. Maps freeze the player themselves, with the controller NPC ([scripted_sequences.md](scripted_sequences.md#the-players-puppet)).

**While a track has the view** (from the footage):

- **It has it over a conversation's camera too.** A conversation begun under a track runs with its own camera unseen: the dialogue box comes up when that camera has reached the speaker (2.4 s into the Chang brothers'), over the track's picture. When the track gives the view back, the picture cuts to the conversation's camera.
- **The HUD is gone at once and whole,** and back at once when the track ends. Only then does a conversation fade it out.
- **The message lines at the top left still show.** The centred notices ("Experience Rewarded: 2") wait until the HUD is back.

## An NPC as the target

An NPC can take the target's role instead of a track. Four inputs of every NPC (`CBaseCombatCharacter`, all through `SetAsCameraTarget`, `0x103322e0`), 12 connections in 8 maps:

| Input | Looks at | Parameter |
|---|---|---|
| `SetBodyAsCameraTarget` | The middle of the NPC's box | none |
| `SetHeadAsCameraTarget` | Its head | none |
| `FadeBodyAsCameraTarget` | The middle of its box | Seconds to cross to it |
| `FadeHeadAsCameraTarget` | Its head | Seconds to cross to it |

The NPC is handed to the player's camera by the function a target track is handed to it by (`0x1017d460`), so it replaces a target track and is replaced by one, and `RestoreCameraToPlayerControl` on the position track gives everything back. The camera follows the NPC as it moves (`GetCameraTargetPosition`, `0x103320b0`).

With no track or NPC on the camera yet, the view comes from the player's over the seconds given. From another target, the look point crosses from the old one to the new over them.

`World::look_camera_at`; the NPC's inputs are in `sim::Npc::input`. The body is 36 units above the feet (half the 72 of the hull), the head 64.

**Mercurio's way home** (`sm_hub_1`, the trigger in the alley by the pawnshop). 0.3 s after the trigger `mercurio_camera_start` plays as the position, up the alley, and `!playercontroller` is told `SetBodyAsCameraTarget`: the camera watches the player's own body walk up the alley towards it. After the track's 10 s pause (or when the puppet reaches its mark, if sooner) `mercurio_target` takes the target and `mercurio_camera_start_2` the position: the cut to Mercurio at his door. His sequence ends 16.3 s after the trigger and the camera is given back. Before this was built the first shot looked wherever the player happened to look.

## Along the chain

From a key to the next:

1. The track's own `Pause` is held first.
2. The way takes `MoveTime`, or the distance over `MoveSpeed` (the mean of both keys' speeds unless the next key is a corner).
3. With `f` the share of that time gone, the share of the way is `s = Ro·f + (3 − Ri − 2Ro)·f² + (Ri + Ro − 2)·f³`, with `Ro` this key's `RateOut` and `Ri` the next key's `RateIn`.
4. The place is a Catmull-Rom spline at `s` through the two keys, with the key before and the key after as its outer points. A corner key, or a missing one, stands in for itself. Field of view and roll go the same way.
5. The next key is reached, and held for its `Pause`.

Between two corners the path is straight but not even: the place is `0.5s + 1.5s² − s³` of the way.

**A cut.** A key with `TimeControl` whose `MoveTime` is 0.05 s or less jumps to the next. Its little time is added to the next key's `Pause` if that has one, else to its own; both keys become corners. Cuts are common: `MoveTime` is 0 on 359 keys and 0.03 on 154.

**The tracks run 2% fast.** In the original a chain's keys come at 0.980 of their times, while everything else keeps time: the I/O's delays, the scenes, the actors' animations, the sounds. OpenBL runs every chain at `CameraKey::kRate` (1.02) against the world's clock, and the outputs its keys fire come on the chain's time. The blends to and from the player's view keep the world's. Measured on footage of `sp_theatre` (`docs/gameplay_footages/1_Prologue part 1.mp4`, the Steam `vampire.dll` and `engine.dll`):
- **The cuts:** 40 of them, over the Embrace and the courtroom, fall on `20.04 + 0.980·t` in the footage, `t` their keys' times on the map's schedule, give or take 0.2 s.
- **The sounds:** the Embrace's music, whisper and scream (started by the trigger's delays) and 10 of the courtroom scenes' lines (LaCroix's, Nines') fall on `T + t`, without the 0.98, to 0.1%.
- **The actors, against the camera, without the sound:** the Embrace's arm reaching for the wine glass comes 0.2 s early in the shot (8 s in); the stake blows come 0.8 s late (55 to 57 s in).
- **What it changes:** at the nominal rate the courtroom's last cuts came 3 s after the lines they were cut for, and the Embrace's stake blows (and their blood, `stake_impact`) came while the camera was still on the doorway.
- **Ming Xiao's ending** (`sp_endsequences_b`) fits it too: her animation puts her under the floor from 97.67 to 100.03 s, behind the shot of the player's face. At 1.02 that shot runs from 96.1 to 100.0 s; at the nominal rate it would start after she is gone, at 98, and end 2 s after she is back. The Unofficial Patch shortens it by a second, and she was missing for the first second of the next ([ORIGINAL_ISSUES.md](../ORIGINAL_ISSUES.md#developer-slips-in-code)).
- **Why is not known.** The walk times itself from the engine's server clock (`IVEngineServer` slot `0x1dc`, `Time(false)`, `engine.dll` `0x2010acd0`: `sv.time`), the clock `gpGlobals->curtime`, and so the event queue, is copied from each frame (`0x200f7e40`). A 60th of a second taken as 17 ms is the same 2%, so a frame time rounded up to whole milliseconds may be the cause. If so, other frame rates give other speeds.

## Outputs

Each fires once per play, and only while the camera still has the track in that role:

- `OnReachedKeyframe` as a key is come to, before its pause. The track's own fires as it starts.
- `OnLeavingKeyframe` when the pause is over.
- `OnAnimationCompleted` on the track, after the last key's pause.

## Back to the player

`RestoreCameraToPlayerControl` works on the position track only. The camera goes back over the longest of its parameter and the tracks' `ToPlayerTime`; with none, at once. A track that is not held at its end does the same when its chain ends, in either role: the position track or the target track the camera is playing (`0x100cc98c`). The tutorial's lockpicks shot (`trigger_3`) ends this way: its position track `trackc1` is held, its target track `focusc1` is not, and the `RestoreCameraToPlayerControl` the map sends to `focusc1` does nothing.

**`camera_kill`**, the console's ("Kills all cinematic cameras", `0x10071970`, no flags), removes every `camera_cinematic`, one that runs its shot ending it for the player first (`0x1006e890`, `0x10070990`), and then every `camera_track`. The keyframes stay. A removed track has its role no more: the player's handle to it is dead, and with both handles dead the camera's weight is 0 (`0x1017d900`), so the view is the player's at once, without a blend, and none of its keys' outputs fires again. A track removed by `Kill` goes the same way; with the other track still there the camera keeps that one.

Bloodlines Prelude I leaves its funeral with it (`bp_soc_1`). The scene's skip, Attack bound to an alias the map's script points at `SkipScene()`, fires the scene's `logic_timer`, whose `OnTimer` sends `RestoreCameraToPlayerControl` to the scene's second position track five seconds on, and runs `ccmd.camera_kill` five seconds on as well. The text that says to press Attack shows during the opening shot, which another track plays, so there the restore does nothing and only `camera_kill` gives the view back. Until 2026-12-25 OpenBL did not have the command: Attack pressed in the opening shot used up the timer, the scene ran on to its last key (held 10,000 s) and never ended. Untouched, the scene ends when the timer fires by itself, 220 s after the map loaded. Code: `World::kill_cameras`, `World::remove`; the program's `camera_kill`. Test: "Camera tracks: camera_kill removes the tracks and the map's cameras, and the view is the player's". Checked in the mod: Attack six seconds into the opening shot fades the scene out and the view is the player's, by the burnt pyre, within eight seconds; untouched, the scene fades out at 220 s and the view is the player's by 231 s.

While blending in or out the view is between the eyes' and the tracks', by a weight `w` smoothed as `w²(3 − 2w)`: the place between the eye and the camera, the look point between 240 units ahead of the eye and the target. The player's body fades by the track camera's distance from the eyes times `w` (unsmoothed), and is drawn whole or not at all while the bars show ([CAMERA.md](../CAMERA.md), item 6).

## The cinematic bars

While a track has the view the picture is cut to 16:9 by black bars above and below, drawn by `client.dll`'s `CViewRender::DrawCinematicBars` (`0x101a03a0`):

- **How much.** An amount `a` follows the track's weight `w` before smoothing: the client mode's `0x1002a200`, `(now − m_flCameraOverrideFadeStartTime) / m_flCameraOverrideFadeDuration` clamped to 0..1, counted down when the duration is negative (`0x100fcba7`). `a` moves toward it by the frame time over `cl_cinebar_time` (0.5 s) and stops on it. `cl_force_cinebar` (−1) holds it at a value when 0 or more.
- **How big.** Each bar's room is `half = (height − width × 0.5625) / 2`. On a window 16:9 or wider that is nothing and no bar is drawn. Each bar is solid black for `(1 − cl_cinebar_fuzz) × half × a^p` (fuzz 0.1, `cl_cinebar_power` `p` 3), then shaded from opaque to clear out to `half × a^(1/p)`. OpenBL draws that fade as strips a pixel tall.
- **The damage floaters.** The client draws none while `a` is above 0 (`0x1009a870` asks `CViewRender` slot `0xa4`, `0x10192850`). That holds on any window, whether the bars show or not. So the tutorial raid's 100 points dealt to `sabbat_redshirt_3` (`logic_shot_11`'s `TakeDamage`) float over nothing in the original. OpenBL showed them until the bars were built.

Code: the program (`cinebars`).

## The Chang brothers' chamber

`sp_giovanni_5`, from the trigger in the doorway:

| Time | What happens |
|---|---|
| 0 s | `Cam_1` plays as the position and `Cam_Tar_1` as the target; the controller NPC is made; the player's disciplines end. `foundSarcophagusRoom()` moves the quest on |
| 0–3 s | The camera flies from the doorway to over the balcony's mark |
| 1–8 s | What it looks at sinks from eye height to the pit's floor |
| 3 s | `Cam_2` is reached: the claw's brother starts the conversation, and `player_perch` puts the controller NPC, and so the player, on the balcony's mark |
| 5.4 s | The dialogue box comes up over the shot: the conversation's unseen camera has reached the speaker |
| 9 s | The camera is given back: the picture cuts to the conversation's camera, and the HUD shows again, with "Experience Rewarded: 2", then "Quest Log Updated" |
| The conversation's end | The way back up is hidden, the controller NPC removed, both brothers hate the player: the fight ([chang_brothers.md](chang_brothers.md)) |
| Both dead | `chang_death_counter` reaches 2: `killedChangs()` moves the quest on ("Experience Rewarded: 3", "Quest Log Updated", "Quest Complete"). 4 s later `gio5_changDefeated()` calls `ChangeMap(3, …)`: the screen fades to black over 3 s, and the map changes to the truck's |

## Where OpenBL differs

- **The player is held while a track runs** (2027-01-02, the owner's report; `World::camera_track_running`). Most maps have a controller NPC hold them. The Giovanni mansion's bookcase makes its only once the sword has been pulled, and until then the player walked about unseen. (The bookcase closes again by itself 10 s after it has opened: the map's own `secret_door`, in the game's files too.)
- **The player's body is not drawn within 16 units of the view,** and fades in over the next 16. The balcony's mark puts the camera inside the player's head, and the footage shows nothing of the body there; how the original keeps it out of the picture was not read.
- **A new track in a role cuts in.** The original fades from the old track to the new over the new one's `FromPlayerTime`. Only two tracks have one. (An NPC given with a `Fade...` input is crossed to, as above.)
- **An NPC's head is its eyes' height standing,** 64 units over its feet. The original takes the place of the head's bone, so it follows a head that an animation lowers (a body falling). One map uses the head on NPCs that fall (`hw_asphole_1`).
- **The crossing between targets is eased as the view's blend is** (`w²(3 − 2w)`). The original's curve for it is in `client.dll` and was not read.
- **A target track that is not held at its end** stays as it is. Only a position track's end gives the camera back.
- **On a cut in `sp_endsequences_b` the original moves the other track 0.1 s ahead,** so both cut in the same frame. OpenBL does not. That code (`client.dll` 0x100cc6aa to 0x100cc7f9) runs only when the map's name compares equal to `sp_endsequences_b` (0x100cc6d3). Other maps' tracks, such as `hw_jewelry_1`'s snuff film cameras, are sampled as they are in OpenBL, and their cut times are equal by design.

## Not built

- The player input `RemoveCamera`, which restores over 1 s.
