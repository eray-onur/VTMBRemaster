# Camera shots

`vdata/camerashots/*.txt` describe the scripted camera moves of conversations, cutscenes, grapples and stealth kills. Each file is a KeyValues table, `CameraShotTable`, holding one or more named shots (65 files besides the guide, 72 shots; `special-case.txt` holds five, `stealth_kill.txt` four). The files' own guide is `camera shots how-to.txt` beside them. OpenBL reads them with `formats::parse_camera_shots` and runs them with `game::ShotCamera`.

## A shot

```
DialogDefault
{
	End
	{
		"Position"	"DialogTarget"
		"AttachPos"	"Origin"
		"AttachType"	"Follow"
		"OffsetOrigin"	"[40, 0, 65]"
	}
	Target
	{
		Point1 { "Position" "DialogTarget"  "AttachPos" "Bone: Bip01 Head"  "AttachType" "None" }
	}
	CameraConstraints
	{
		"MoveSpeed" "500"  "MoveAccel" "250"  "FieldOfView" "40"  "DialogPOV" "1"  ...
	}
}
```

- **Start** (14 shots): where the camera starts. Without one it starts where the camera is (the player's view, at the start of a conversation).
- **End** (64 shots): where it moves to. Without one it stays put.
- **Target** (78 points): one point to look at, or two to look halfway between.
- **CameraConstraints**: how it moves.

Each point has:

| Key | Values |
|---|---|
| `Position` | whose position: `Player`, `DialogTarget` (the NPC talked to), `GrappleTarget`, `GrappleAttacker`, `GrappleVictim`, `World` (the origin), `Named` (an entity the caller names) |
| `AttachPos` | where on it: `Origin`, `Center`, `EyePosition`, `Bottom`, `Top`, `AbsMin`, `AbsMax`, `Bone: <name>` (`Bip01 Head`, `cam_bone`, …) or `Attachment: <name>` (`camera_position`, `screen`, …) |
| `AttachType` | `Follow`: moves with it, the offset turned by its facing; `FollowEntAngles`: the same, by the entity's facing; `FollowNoAngles`: moves with it, the offset in world axes; `None`: placed once, when the shot starts |
| `OffsetOrigin` | `[forward, left, up]` from that position, in units: in the facing for `Follow` and `FollowEntAngles` (Source's `AngleMatrix`, whose second column is left), in world axes for `None` and `FollowNoAngles` (vampire.dll 0x1006f43c). The guide's "[ 40, -10, 25 ] would be 40 inches in front of our position, 10 to our left" has the sign backwards; `stealth_kill.txt`'s own comment calls `[64, 64, 96]` "to the left" |

The how-to also names `OffsetOrig` and `OffsetAngles`, and says `OffsetAngle` "currently isn't implemented"; no shipped shot uses them. `npcfollowmove.txt` writes its vectors without quotes (`[-60, 0, 72]`), which a plain KeyValues reading would split at the spaces; OpenBL quotes bracketed runs first.

Constraints (the DLLs' defaults for those a shot leaves out in brackets, client.dll's reader 0x10028e7c):

| Key | Meaning |
|---|---|
| `MoveSpeed` [150] | units per second |
| `MoveAccel` [50] | units per second², speeding up from rest and braking to stop |
| `MaxTurnRate` [90 90 90], `TurnAccel` [30] | each angle's (pitch, yaw, roll) top turning rate, degrees per second, and how fast that rate rises and falls |
| `DistanceTolerance` [10], `AngularTolerance` [1 1 1] | once there (within 1 unit, each angle within 1 degree), how far the goal or the look may move before the camera follows again |
| `FieldOfView` [75] | degrees, 20 to 120, in the game's terms (horizontal at 4:3, as `default_fov`); the view takes it at once |
| `DialogPOV` | NPCs look at where the camera is heading rather than the player's eyes (50 of the 72 shots) |
| `AutoPositionFromTarget` | backs the camera off along the line from the look point until the lower target is in view (CenterFullView, DialogMediumShot, MediumShot) |
| `SyncRotateOnMove` | while it moves, it turns so as to finish as it arrives |
| `SnapOnShotChange` | the shot starts on its end point, looking at its target: a cut (`tTherese`, `tJeanette`, `Lu`) |
| `ShowHud` | the HUD (not done) |
| `DrawViewmodel` | the weapon in view, and only while the camera is not moving: `client.dll` `0x100019a0` asks for the shot's flag and the camera's move speed (`+0x4a4`) at most 1, which it is before it sets off and once it arrives (`game::ShotCamera::draws_view_model`). Done for the lockpick's view model under `Intrusion` ([scripting/locks.md](../scripting/locks.md#the-attempt)), the only one OpenBL draws under a shot |

## Conversations

A conversation opens with the NPC's `default_camera` keyvalue: a shot's name (`DialogDefault` on 1,784 NPCs, `DialogDefaultWoman` on 30) or a file (`vdata/CameraShots/DialogDefaultWoman.txt` on 24, `Cabbie.txt`, `Mercurio.txt`, …), which stands for its base name as a shot's name (vampire.dll's `SetShot`, 0x1006e130). `Gary.txt` holds only `Gary_Left`, so "Gary" names no shot. Three names the maps use are defined nowhere (`Chunk3`, `ChangDialog`, `Zhao`); OpenBL falls back to `DialogDefault` for them and for NPCs without the key. Several files besides `dialogdefault.txt` define a shot named `DialogDefault` (`dynamic2.txt`, `johnny.txt`, `prince_beat.txt`, …); a name finds the shot in its own file first. A dialogue line can switch shots with `pc.SetCamera("tTherese")` (100 times in the dialogue files: `tTherese` 41, `tJeanette` 39, `Chunk2` 12, …).

`DialogDefault` puts the camera 40 units in front of the NPC and 65 above its feet (61 for `DialogDefaultWoman`), looking at its head bone, at 40 degrees: a close-up.

**How the camera runs a shot.** `game::ShotCamera` follows the original. vampire.dll's `CBaseCineCam` (`camera_cinematic`) places the shot's points about 24 times a second, and client.dll's `C_BaseCineCamera` moves and turns the view:
- **The points.** They follow their entities live (the target tracks the head bone as it moves). The one exception is a shot whose Start point has `AttachType` None: then all four points stay where they were when it started (0x1006f010), which only special-case.txt's `Follow` does. The look point is the target, or halfway between two. The goal is the End point, backed off by `AutoPositionFromTarget`.
- **The start.** From the Start point, looking at the target, if the shot has one; otherwise from the view, as it looks.
- **Moving** (0x10001fe0). From rest at `MoveAccel` up to `MoveSpeed`, never below 1 unit a second. It brakes once its stopping distance, v²/2a, reaches what is left. It counts as there within 1 unit, and then holds still until the goal is `DistanceTolerance` away.
- **Turning** (0x10001d40). Each angle turns on its own toward the look:
  - with `SyncRotateOnMove`, while moving, so as to finish as the camera arrives (`time_to_arrive`);
  - otherwise, at a rate rising at `TurnAccel` to `MaxTurnRate` and falling to stop on the angle.
  - An angle settles within 1 degree, then holds until it is off by `AngularTolerance`. So a close-up keeps the pitch it settled on at the start through a head's sway: `DialogDefaultWoman` holds within 7 degrees, `DialogDefault` within 10. The original has a quirk here: it snaps when a turn crosses 0/360 degrees, and OpenBL turns smoothly through it.
- **Steps.** The original's client steps once a frame, never by less than 0.01 s, so its camera runs fast above 100 frames a second. The footage's fly-in, recorded at about 125, takes 0.43 s where the nominal 0.57 s is expected. A transcription of the client's code at that rate reproduces the footage's distance and turn-lag curves frame by frame, including the oddly coded time-to-arrive (`sqrt(2a − x)` in its short branch, 0x100010f0). OpenBL steps 0.01 s at a time at any frame rate, which is the original at up to 100 frames a second; `tests/test_camera_shot.cpp` holds the transcription's values. *OpenBL's:* stepped that way, the camera would stand still on some frames at any rate but 100 and move on others, so it is drawn between the view before its last step and after it, by how far the time not yet stepped is into the next step (`ShotCamera::drawn_view`; a step, 0.01 s, behind). The viewer's camera keeps the stepped view, so what the game reads from it (the player's walk under a stealth kill's shot, the angles a lock's shot hands back) is unchanged; only the picture and the damage floaters drawn over it use the drawn view.
- **The field of view** is the shot's from the first frame. Footage of the original goes from the player's view to the 40-degree close-up in one frame.
- **The end.** When a conversation ends, the original deletes its camera and the view cuts back to the player's eyes (0x10178400); the footage shows the cut for Doris and the Killer, the view coming back level (the yaw kept, the pitch 0), which OpenBL does too. A stealth kill's camera flies back to the eyes at the shot's speed, turning and widening as it goes (OpenBL's choice).

**Points.**
- Attachments (`Attachment: <name>`) are the model's, as drawn.
- `Bone: <name>` is the bone as drawn, about the head without it.
- `Center` and `Top` stand at 36 and 72 above the feet, and `EyePosition` at 64, where the original takes the bounding box's centre and top and the NPC's eye from its head bone.

**Not yet:** named entities (cinematics' `startent`/`endent`/`target1`/`target2`), `ShowHud`, `DrawViewmodel` for view models other than the lockpick's.

**OpenBL keeps its fallback.** Where an NPC's `default_camera` names no shot, the original has no camera at all (`CreateNamedShotCamera` gives up, 0x10070506). OpenBL takes `DialogDefault`. `GrappleAttacker` and `GrappleVictim` are the player and its victim during a stealth kill ([scripting/stealth_kills.md](../scripting/stealth_kills.md)), the only grapple with a shot.

**Framing against the footage.** The original's Doris close-up pitches about 3 degrees down where OpenBL's stays level. With the hold zones that pitch is whatever the camera settled on as it set off, so it depends on where the player and Doris stood. In the footage she stands at the register (her `use_interesting` walks between interesting places, not done yet). In OpenBL she stands at her map origin, 9 units above the floor there (whether the original drops NPCs to the floor is not read).
