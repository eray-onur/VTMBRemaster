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
| `OffsetOrigin` | `[forward, right, up]` from that position, in units. The guide: "[ 40, -10, 25 ] would be 40 inches in front of our position, 10 to our left, and 25 above us" |

The how-to also names `OffsetOrig` and `OffsetAngles`, and says `OffsetAngle` "currently isn't implemented"; no shipped shot uses them. `npcfollowmove.txt` writes its vectors without quotes (`[-60, 0, 72]`), which a plain KeyValues reading would split at the spaces; OpenBL quotes bracketed runs first.

Constraints (the how-to's example values in brackets, which OpenBL takes as defaults):

| Key | Meaning |
|---|---|
| `MoveSpeed` [350] | units per second |
| `MoveAccel` [200] | units per second², speeding up and slowing down |
| `MaxTurnRate` [90 90 90], `TurnAccel` [45] | turning limits, degrees per second |
| `DistanceTolerance` [12], `AngularTolerance` [10 10 10] | a followed point may move this far before the camera follows |
| `FieldOfView` [75] | degrees, in the game's terms (horizontal at 4:3, as `default_fov`) |
| `DialogPOV` | NPCs look at the camera rather than the player's eyes |
| `AutoPositionFromTarget` | moves the camera so the two targets are at the screen's top and bottom |
| `ShowHud`, `DrawViewmodel`, `SnapOnShotChange`, `SyncRotateOnMove` | flags the guide does not describe |

## Conversations

A conversation opens with the NPC's `default_camera` keyvalue: a shot's name (`DialogDefault` on 1,784 NPCs, `DialogDefaultWoman` on 30) or a file (`vdata/CameraShots/DialogDefaultWoman.txt` on 24, `Cabbie.txt`, `Mercurio.txt`, …), meaning that file's shot. Three names the maps use are defined nowhere (`Chunk3`, `ChangDialog`, `Zhao`); OpenBL falls back to `DialogDefault` for them and for NPCs without the key. Several files besides `dialogdefault.txt` define a shot named `DialogDefault` (`dynamic2.txt`, `johnny.txt`, `prince_beat.txt`, …); a name finds the shot in its own file first. A dialogue line can switch shots with `pc.SetCamera("tTherese")` (100 times in the dialogue files: `tTherese` 41, `tJeanette` 39, `Chunk2` 12, …).

`DialogDefault` puts the camera 40 units in front of the NPC and 65 above its feet (61 for `DialogDefaultWoman`), looking at its head bone, at 40 degrees: a close-up. Footage of the original shows the camera flying there from the player's eyes in about half a second, the HUD up until it arrives, the dialogue box after; when the talk ends it flies back. The NPC turns to face the player first.

OpenBL's camera moves at `MoveSpeed`, slowing at `MoveAccel` to stop on the point (so it covers the last stretch at √(2·accel·distance)); turns straight to the target each frame; and widens or narrows its field of view in step with the distance covered. Coming back, it heads for the player's eyes at the same speeds and turns back to where the player looked. The killer in `sm_diner_1` framed this way matches the original's close-up. Not yet: the turn limits (`MaxTurnRate`, `TurnAccel`), `AngularTolerance`, `AutoPositionFromTarget`, `DialogPOV`, attachments and named entities; NPCs turn at once rather than over time. `GrappleAttacker` and `GrappleVictim` are the player and its victim during a stealth kill ([scripting/stealth_kills.md](../scripting/stealth_kills.md)), the only grapple with a shot.
