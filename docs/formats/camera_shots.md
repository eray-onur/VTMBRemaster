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
| `ShowHud` | the HUD under a map's shot ([the maps' cameras](#the-maps-cameras)); only `special-case.txt`'s `Intrusion` and `Hacking` set it, to 1 (`hackcam.txt` and `npcfollowcut.txt` write 0) |
| `DrawViewmodel` | the weapon in view, and only while the camera is not moving: `client.dll` `0x100019a0` asks for the shot's flag and the camera's move speed (`+0x4a4`) at most 1, which it is before it sets off and once it arrives (`game::ShotCamera::draws_view_model`). No weapon is in view under a computer's or a keypad's `Hacking` ([scripting/computers.md](../scripting/computers.md#the-view)). Done for the lockpick's view model under `Intrusion` ([scripting/locks.md](../scripting/locks.md#the-attempt)), the only one OpenBL draws under a shot |

## Conversations

A conversation opens with the NPC's `default_camera` keyvalue: a shot's name (`DialogDefault` on 1,784 NPCs, `DialogDefaultWoman` on 30) or a file (`vdata/CameraShots/DialogDefaultWoman.txt` on 24, `Cabbie.txt`, `Mercurio.txt`, …), which stands for its base name as a shot's name (vampire.dll's `SetShot`, 0x1006e130). `Gary.txt` holds only `Gary_Left`, so "Gary" names no shot. Four more names the maps use are defined nowhere (`Johnny`, `Chunk3`, `ChangDialog`, `Zhao`): `johnny.txt` holds only a `DialogDefault`. The shots are one list, every file's in turn (`0x10072810`, each block a shot under its own name), searched by name (`0x10072a50`, "Camera shot %s not found!"), so a file's name finds nothing. Such a conversation has no camera ([below](#no-camera)). OpenBL takes `DialogDefault` for an NPC without the key. Several files besides `dialogdefault.txt` define a shot named `DialogDefault` (`dynamic2.txt`, `johnny.txt`, `prince_beat.txt`, …); a name finds the shot in its own file first. A dialogue line can switch shots with `pc.SetCamera("tTherese")` (100 times in the dialogue files: `tTherese` 41, `tJeanette` 39, `Chunk2` 12, …).

`DialogDefault` puts the camera 40 units in front of the NPC and 65 above its feet (61 for `DialogDefaultWoman`), looking at its head bone, at 40 degrees: a close-up.

**How the camera runs a shot.** `game::ShotCamera` follows the original. vampire.dll's `CBaseCineCam` (`camera_cinematic`) places the shot's points about 24 times a second, and client.dll's `C_BaseCineCamera` moves and turns the view:
- **The points.** They follow their entities live (the target tracks the head bone as it moves). The one exception is a shot whose Start point has `AttachType` None: then all four points stay where they were when it started (0x1006f010), which only special-case.txt's `Follow` does. The look point is the target, or halfway between two. The goal is the End point, backed off by `AutoPositionFromTarget`.
- **The start.** From the Start point, looking at the target, if the shot has one; otherwise from the view last drawn, as it looks (client.dll `0x10002210` reads it from the renderer).
  - So the view must be back at the player's eyes when a camera track has ended or a teleport has moved the player, under a sign too. Prelude I's `bp_soc_4` does all three: its title is a sign, its opening track ends as `pc_teleport` puts the player in the cave, and Bach speaks a second later. The program holds the player under a sign and still places the view. When it did not, Bach's camera flew from the monastery's gate through the rock.
  - *OpenBL's* (2027-01-01, the owner's report): a player put more than 256 units away while a shot ran has the next one start at their eyes. `sp_taxiride` takes them from the cab to Trip, Mercurio or Vandal by a `point_teleport` under the cab's own camera; the talk's camera then set off from the cab, some 2000 units above, and showed blackness for seconds.
- **Moving** (0x10001fe0). From rest at `MoveAccel` up to `MoveSpeed`, never below 1 unit a second. It brakes once its stopping distance, v²/2a, reaches what is left. It counts as there within 1 unit, and then holds still until the goal is `DistanceTolerance` away.
- **Turning** (0x10001d40). Each angle turns on its own toward the look:
  - with `SyncRotateOnMove`, while moving, so as to finish as the camera arrives (`time_to_arrive`);
  - otherwise, at a rate rising at `TurnAccel` to `MaxTurnRate` and falling to stop on the angle.
  - An angle settles within 1 degree, then holds until it is off by `AngularTolerance`. So a close-up keeps the pitch it settled on at the start through a head's sway: `DialogDefaultWoman` holds within 7 degrees, `DialogDefault` within 10. The original has a quirk here: it snaps when a turn crosses 0/360 degrees, and OpenBL turns smoothly through it. OpenBL keeps this rule for the maps' own shots; a conversation's differs ([below](#ends-up-aimed)).
- **Steps.** The original's client steps once a frame, never by less than 0.01 s, so its camera runs fast above 100 frames a second. The footage's fly-in, recorded at about 125, takes 0.43 s where the nominal 0.57 s is expected. A transcription of the client's code at that rate reproduces the footage's distance and turn-lag curves frame by frame, including the oddly coded time-to-arrive (`sqrt(2a − x)` in its short branch, 0x100010f0). OpenBL steps 0.01 s at a time at any frame rate, which is the original at up to 100 frames a second; `tests/test_camera_shot.cpp` holds the transcription's values. *OpenBL's:* stepped that way, the camera would stand still on some frames at any rate but 100 and move on others, so it is drawn between the view before its last step and after it, by how far the time not yet stepped is into the next step (`ShotCamera::drawn_view`; a step, 0.01 s, behind). The program's camera keeps the stepped view, so what the game reads from it (the player's walk under a stealth kill's shot, the angles a lock's shot hands back) is unchanged; only the picture and the damage floaters drawn over it use the drawn view.
- **The field of view** is the shot's from the first frame. Footage of the original goes from the player's view to the 40-degree close-up in one frame.
- **The end.** When a conversation ends, the original deletes its camera and the view cuts back to the player's eyes (0x10178400); the footage shows the cut for Doris and the Killer, the view coming back level (the yaw kept, the pitch 0), which OpenBL does too. A stealth kill's cuts too, to behind the player, the view level along the way they stand ([scripting/stealth_kills.md](../scripting/stealth_kills.md#the-shot)); until 2026-12-31 OpenBL's flew back. A map left during a shot (a line that changes the level, a save loaded in a conversation) ends it too: the player's field of view and direction come back before the next map, or its lens would stay on there. So do a camera track's and a scope's.

<a id="ends-up-aimed"></a>**A conversation's shot ends up aimed at who is talked to** (*OpenBL's*, 2026-12-28; `game::ShotCamera::turn_towards`). In the original an angle settles wherever it first comes within a degree of the look, the camera still on its way, and is then held while the look turns by up to the tolerance (`0x10001dd9`..`0x10001eb7`, the flag at `+0x4c1`; read, not seen running). From another height or distance the look turns a good deal on the way. Begun in third person the camera comes down from behind the player, passes the angle early and keeps it, so the close-up shows the chest and cuts the head off. A shot with a `DialogTarget` among its targets now goes on turning until it has arrived, settles there within a degree, and holds within the tolerance as before. A held angle that has been off by more than 3 degrees for over a second is brought back, at most 12 degrees a second (`kAimSlack`, `kAimPatience`, `kAimRate`), so a sway of the head still moves nothing and a talker who straightens up is followed. The other shots (the maps' cameras, a lock's, a stealth kill's) keep the original's rule.

Measured over 9,828 starts in third person (32 to 100 units off, up to 20 aside, the view up to 30 degrees down, 20 up and 24 aside), 5 s in, the share off by more than 3 degrees and the most any was off: the game's own `DialogDefault` 28.4 % and 10.0 degrees before, `DialogDefaultWoman` 19.2 % and 7.0, Prelude II's 25.4 % and 17.3 %; none and 1.0 now. From the eyes it was 14.3 % and 8.9 % (Prelude II's 20.3 % and 8.1 %), and is none now. Seen in the game in Prelude II's `bp_church_1`, Jack talked to in third person from `560 192 456`, the view 8 degrees down: the pitch wanted at the end is 8.3 degrees down, and it was 16.2 before and is 8.8 now.

**Points.**
- Attachments (`Attachment: <name>`) are the model's, as drawn.
- `Bone: <name>` is the bone as drawn, about the head without it.
- `Center` and `Top` stand at 36 and 72 above the feet, and `EyePosition` at 64, where the original takes the bounding box's centre and top and the NPC's eye from its head bone.

No conversation's shot sets `ShowHud` or `DrawViewmodel` (of the 72 shots, only `special-case.txt`'s `Intrusion` sets `DrawViewmodel` 1, and it and `Hacking` alone `ShowHud` 1), so a conversation hides the HUD and draws no view model, as OpenBL does.

`GrappleAttacker` and `GrappleVictim` are the player and its victim during a stealth kill ([scripting/stealth_kills.md](../scripting/stealth_kills.md)), the only grapple with a shot. Its four are a set, from which one with nothing in the way is taken ([which](../scripting/stealth_kills.md#the-shot)).

**Framing against the footage.** The original's Doris close-up pitches about 3 degrees down where OpenBL's stays level. With the hold zones that pitch is whatever the camera settled on as it set off, so it depends on where the player and Doris stood. In the footage she stands at the register, one of her [interesting places](../scripting/interesting_places.md). When this was compared OpenBL had none of those: she stood at her map origin, 9 units above the floor, which NPCs now [fall to](../scripting/movement.md#npcs-start-on-the-floor). It has not been compared again.

**A map's shot begun with the conversation** wins over the conversation's own. In the Fu lab the Mandarin speaks from the monitor: the map asks for the talk and, 0.01 s later, starts a camera on the screen. At 30 frames a second both fall in one step, and until 2027-01-02 the talk's own shot then came last and showed the Mandarin himself (the owner's report). A shot begun after the talk was asked for, in the same step, now stays (`Session::keep_shot_`; test in `tests/test_dialogue.cpp`).

### No camera

The conversation's start (`0x10178280`) makes the NPC's shot (`CreateNamedShotCamera`, `0x10070470`) and sets it (`SetCamera`, `0x1017cef0`), for every partner but a payphone.
- **A shot named nowhere.** `CreateNamedShotCamera` gives up (`0x10070506`) and the player's camera is set to none. The conversation is seen from the player's own view: the eyes, or behind the player in third person. This is Johnny's conversation (`ch_glaze_1`, where the TV beside him comes on for the Mandarin's lines), and Zhao's, Gary's (`hw_warrens_5`) and Chunk's (`la_ventruetower_1` and `1b`).
- **`pc.SetCamera`** brings a shot in later (Gary's `Dynamic1`, Chunk's `Chunk2`). The Python method (`0x10198070`, then `0x1017d020`) takes `DialogDefault` for a name found nowhere.
- **`pc.RemoveCamera()`** is the player's input `RemoveCamera` (`0x10171f10`). The camera goes (`SetCamera(0)`), a cut to the player's view. A camera track (`+0x19c0`) is let go over 1 s instead (`0x1017d6d0`; [scripting/camera_tracks.md](../scripting/camera_tracks.md)). Only Gary's conversation sends it.
- **A call on a payphone** has no shot either. It is a grapple, seen in third person ([scripting/feeding.md](../scripting/feeding.md#payphones)).

Code: the program's conversation shot. The player is held and the view goes on meanwhile; the keys and the mouse do nothing. Until 2026-12-14 OpenBL took `DialogDefault` for these, so Johnny stayed in close-up throughout, and `RemoveCamera` went back to the NPC's own shot.

## The maps' cameras

43 `camera_cinematic` entities in 26 maps take over the view for a moment of a scene: VV walking up to her office in `hw_vesuvius_1`, for example. 33 connections send them `StartShot` and 32 `EndShot`, and scripts call both as methods (`camera.StartShot()`). In vampire.dll this is `CBaseCineCam` (datadesc 0x105463c0). Code: `sim::World::start_shot` and `end_shot`, the session's check of the shot's name, the program's shot selection. Tests: "Map cameras" in `tests/test_camera_track.cpp`.

**Keys.**
- `shotname` is a shot's name or a file standing for its base name, as `default_camera`. Every name the maps use is defined (`hw_sinbin_1`'s hacking camera names `HackCam.txt`, whose shot is `HackCam`; it is not `special-case.txt`'s `Hacking`).
- `startent`, `endent`, `target1` and `target2` name the entities that the shot's four points follow when their `Position` is `Named`. 0x1006ef50 binds them by index, 0 to 3.
  - They are found when the shot starts, each the first entity of its name (`FindEntityByName`, 0x100f7770). `!player` and the other `!` names are resolved the usual way.
- `point_player` (8 cameras) would turn the player toward the camera's look (`m_bForcePlayerLook`, +0x5e8). It never acts. It is read on the camera that runs the shot (0x1006fc56), and `StartShot` copies only the draw flag onto that one.

**Spawnflags.**
- 2 (20 cameras): the player's body is drawn under the shot (`m_bDrawPlayer`, +0x640, set at spawn by 0x1006d9a0). client.dll draws the local player under a camera only with it (0x100a7a50).
- 4 (8 cameras): the camera removes itself at `EndShot` (0x101cd940). The cameras the game makes itself (conversations', locks') get it too.

**`StartShot`** (0x10070720, then 0x10070780) acts for the player:
1. It finds the four named entities.
2. It sets the shot on the player's camera if the player has one, a conversation's (the conversation goes on under the map's shot). Otherwise it makes a camera (0x10070470).
3. It copies `m_bDrawPlayer`, gives the camera the player's view (0x1017cef0) and immobilizes the player (`m_bIsImmobilized`, +0x19f7, set by 0x1015ef40).

Immobilized, the player cannot move (`CPlayerMove::SetupMove` zeroes the movement) and the attack buttons are dropped. If no shot has the name, 0x10070470 makes no camera, and `StartShot` prints a warning and holds nobody. OpenBL's session does the same (`Session::advance`).

**`EndShot`** (0x10070750, then 0x10070990):
1. It takes the player's camera away, and the view cuts back to the eyes.
2. It lets the player go (0x1015ef60) and clears bits 1 and 8 of the player's `m_iVFlags` (+0x1d60; what they mark was not read).

**With conversations.** A conversation's start immobilizes the player too (0x10178280). Its end (0x10178400) deletes the player's camera, whatever shot it runs, and lets the player go, so a conversation that ends during a map's shot ends the shot as well. The shot, the entities it follows and the player's immobility are saved (the original saves the camera and the player's handle to it).

**The HUD** is hidden under a map's shot unless the shot has `ShowHud` 1, which only `special-case.txt`'s `Intrusion` and `Hacking` have. A conversation's HUD (the dialogue box) is unchanged.

**Talking to someone who walks.** The original does not refuse a conversation with an NPC that walks to a scripted mark. `CanTalk` (0x102c21c0) refuses in the NPC states whose flags (`m_bfNPCStateFlags`, +0x5b64, set per state by 0x1026e3e0) have bit 4: states 2, 7 to 11, 13 and 14. Script (4) has only 0x8. VV cannot be talked to on her way upstairs because of her shot:
- `VV_failsafe-logic` sends her to `VV_to_Office` and starts `VV_cam`: `NPCFollow`, following her (`target1` `vv`), with spawnflag 2.
- The player is held until she touches trigger `*30` at the top of the stairs (filtered to her), whose `EndShot` lets go. In OpenBL that takes about 10 s.

***OpenBL's:***
- Under a map's shot the program takes no input at all. The original drops only movement and the attack buttons, so use would still reach whatever the player's eyes, which are not shown, face.
- After the shot, the view comes back to the eyes with the angles it had before.
- A Named point on an entity without a body (an `info_target`, the camera itself) is at the entity's origin, whatever the point's `AttachPos`. How the original places those was not read.
- A conversation whose map shot ends gets its own shot back; in the original the view would be at the eyes. No map ends a shot during a conversation.

**A lead.** The cameras that conversations make have `m_bDrawPlayer` 0, so the original would not draw the player's body under a conversation's shot. OpenBL's conversations are unchanged; this was not checked against footage.
