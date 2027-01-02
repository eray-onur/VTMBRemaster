# Cameras

The maps watch the player through two kinds of camera:

- **Unseen cameras** are NPCs with no body: `npc_VCamera` and `npc_VCameraSecurity` (`vampire.dll`'s `CNPC_VCamera` and `CNPC_VCameraSecurity`, `NPC_VCamera.cpp`). They are a squad's eyes. OpenBL builds them as `sim::NpcCamera` (`openbl/sim/npc_camera.hpp`).
- **Security cameras** are visible props that pan: `security_camera` (`CSecCamera`, a breakable prop), in `la_museum_1`, the Ventrue tower and `sm_medical_1`. An `npc_VCameraSecurity` sees through one. OpenBL builds them as `sim::SecurityCamera` (`openbl/sim/security_camera.hpp`).

Tests: `tests/test_cameras.cpp`. The addresses below are `vampire.dll`'s.

## The unseen cameras

### In the maps

87 `npc_VCamera`s in 18 maps; 84 of them are in a squad. 34 start hidden: the precognition cameras (`Precog_Cams`, `Botch2_Precog_Cam`, `Barracks_Precog_cam`) wait until a botched approach unhides them. Six of them have outputs, 11 `OnFoundPlayer` connections between them:

- `sm_warehouse_1`'s `ware1a cammera` (vision 500) watches the inside thugs' floor. Finding the player triggers `stealth failed`, whose relay gives the six `ware_cammera_teams` cameras (vision 0 until then) `VISION 950` and teams the warehouse up. The first of those six moves `Thugs_Inside_JDA` into its squad when it finds the player. The thugs kill `ware1a cammera` (`OnFoundEnemy`) once they have found the player themselves.
- `la_dane_1`'s `Cam_Obfu_Check` (in no squad, vision 400) unhides two triggers.
- `sp_giovanni_2a`'s and `2b`'s main hall cameras start `Bruno_Event` and unhide the secret door's trigger.
- `ch_lotus_1`'s basement camera starts the basement's guards.

59 hate the player (`D_HT`); 28 are neutral (`D_NU`) and take no enemy (`ch_zhaos_1`'s ten eyes, `sp_giovanni_1`'s guard cameras, `hw_609_1`'s four with the runners, and others). `chinatown.py` sets `ch_zhaos_1`'s eyes to hate the Tong and the Tong's cameras to hate Zhao.

Scripts and outputs send them `TweakParam` (`VISION`, `SQUAD`, and 38 empty ones, which are refused), `ScriptHide`, `ScriptUnhide`, `Kill` and `SetRelationship`.

### What one is

- **No body.** Its `Spawn` (`0x103689c0`) gives it `models/null.mdl`. It is not solid (`SOLID_NONE`), it flies (`MOVETYPE_FLY`), and it is never drawn.
- **Not a character.** It has no stat sheet, and nothing fights it, hurts it, feeds on it or casts at it (OpenBL keeps it out of `npc_character_class`).
- **In squads.** It adds `bits_CAP_SQUAD`, so it joins its `squadname` when made, as the NPCs do ([squads](squads.md#joining)).
- **Its eyes are its origin.** Its model has no eye position and its hull is never sized, so `SetDefaultEyeOffset` adds nothing.
- **Its view cone is 0.2**, as every NPC's: about 78 degrees each side.

### Its look

Every tenth of a second the camera looks as an NPC does ([perception](perception.md#eyes-and-ears)):

- Its seek distance comes from its `npc_perception`, or its `vision` (most cameras set one: 400 to 3600, or 0, blind until a `TweakParam` opens its eyes).
- It is always alert (its `SelectIdealState`, `0x10368f80`, always answers state 3), so the player's stealth shrinks its sight. It never sees through stealth: it is never in combat and nothing strikes it.
- It looks only as far as 3072 units, through the player's [Obfuscate](perception.md#obfuscate) never.
- Its one schedule (`SCHED_VCAMERA_WAIT_INFINITE`, 0x156: `TASK_WAIT_INDEFINITE` until `COND_NEW_ENEMY`) heeds no noise, so it hears nothing.
- It counts as seeing the player for the sneak HUD's "!" and for Obfuscate's "Seen" ([perception](perception.md#obfuscate)), as every NPC's look does.
- It is never the sneak HUD's threat: its `SetClosestPlayer` callers are replaced (vt+0x698, vt+0x6bc).

### Its enemy

A camera that hates the player takes them for its enemy when:

- it sees them itself, or
- its squad has them in its memory, whoever saw them. `BestEnemy` takes the player from the squad's memory, and a member that finds the player gives them to the rest (`SquadNewEnemy`, `0x103161a0`).

Then it fires `OnFoundPlayer` and `OnFoundEnemy`, itself the activator (`CAI_BaseNPC::GatherEnemyConditions`, `0x10270d24`, on the new enemy). While it has them:

- What it sees, its squad knows (`Squads::report_seen`). That brings the squad's fighters, who join a fight once their squad remembers the player ([squads](squads.md#how-openbl-builds-it)).
- In a squad, it passes the enemy on (`SelectIdealState` calls `SquadNewEnemy`). The shared memory does that already.

It keeps the enemy until the memory forgets them: 60 s unseen by anyone in its squad (`AI_DEF_ENEMY_DISCARD_TIME`), or, in no squad, by itself. Then a new sighting finds them again, and the outputs fire again. A dead player, a camera no longer hating the player, or a hidden camera finds nothing: hidden, it neither looks nor forgets, as the hidden NPCs.

**Threading** ([decision 7](../ARCHITECTURE.md)): each camera's look reads the perception's last look and its squad's memory. It writes only itself and its own report slot in the squad. `World::advance` lets every camera look, then fires what they found in the order of their ids.

**Saves** keep whether a camera has its enemy (`enemy`) and when it last saw the player itself (`seen_at`), so a loaded camera does not find the player again.

## The security cameras

### In the maps

18 `security_camera`s:

- **`la_museum_1`, 6** (`securitycam.mdl`). They look 512 to 1024 units, pan 90 degrees in 5 s and pause 2 s, and are tipped 15 degrees down. `sec_cam_3` sweeps 180 degrees in 15 s without a pause and breaks at one point of damage; the rest take 10. Finding the player, each triggers `alert_event` and enables a guard maker (`last_sec_cam_6` spawns one). Broken, each kills its `npc_VCameraSecurity` (`sec_cam_N_npc`; the map has none for `last_sec_cam_6`), and three set their guard makers going too.
- **`la_ventruetower_1` and `1b`, 5 each** (`cam.mdl`). Spawnflag 1: they never look. They only pan, -90 degrees, and break at one point.
- **`sm_medical_1`, 2** (`cam.mdl`). With health 0 they take no damage. Finding the player, each starts its guard's `aiscripted_schedule` (`StartSchedule`).

All are `solid` 6 (their `.phy`) and cast no shadow.

### What one is

- **A breakable prop.** It is drawn as the props are, and is solid by its model's `.phy` (`World::load_prop_collision`), so shots, swings and blasts reach it. With `health` it takes damage, without it only fires its events (`OnHealthChanged`). At 0 it breaks: its sound stops (`Break`, `0x1020c7f0`), then `OnBreak`, its gibs and its `explosion_params`, and it is gone (CBreakableProp's, `0x1018fb90`). The museum's `securitycam.mdl` lists four gibs: the burnt-out camera, its lens and two pieces. `cam.mdl` (the Ventrue tower, the clinic) lists none, so in the original it leaves nothing; *OpenBL's:* it leaves the museum camera's four, as any security camera whose model lists none does. `Break`, `SetHealth`, `AddHealth` and `RemoveHealth` work as on the physics props ([physics](physics.md#breaking)).
- **Two angles.** Its first is the map's `angles`; its second has `rotdegrees` more yaw. It turns at the whole degrees of `rotdegrees` over `turntime`, flying free (`MOVETYPE_NOCLIP`; its `Spawn`, `0x1020c0d0`).
- **Its skin** shows its state: 0 at rest, 2 zooming in, 1 alarmed.

### Its round

It thinks every tenth of a second, starting a tenth after the map starts, its first state due at once (`Activate`, `0x1020c250`). While on, its state moves on when its timer is due (`UpdateState`, `0x1020c3d0`; `SetState`, `0x1020c4f0`):

| State | What it does | Then |
|---|---|---|
| 0, paused at its first angle | waits `pausetime` | 2 |
| 2, panning to its second | turns there, its pan sound playing | `OnPanToEnd`, then 1 |
| 1, paused at its second | waits `pausetime` | 3 |
| 3, panning to its first | turns there, its pan sound playing | `OnPanToStart`, then 0 |
| 4, zooming in | stops where it is; `zoom_in`, its zoom-in sound, skin 2, for `zoom_time` | 6 if it sees the player still, else 5 |
| 5, zooming out | `zoom_out`, its zoom-out sound, for `zoom_time` | 8 |
| 8, back to work | skin 0; turns to its second angle, its pan sound playing | 1 |
| 6, alarmed | stops; `OnPlayerDiscovered` (the player the activator), its alarm, skin 1; off, spotted | |
| 7, off | stops; its sound stopped, skin 0; not spotted | |

A pan ends when the turn does: `MoveDone` (`0x1020c850`) stops its sound, sets it at its final angles and moves its state on at once. Its pan outputs have the camera as their activator. An `AngularMove` already at its goal is done at once, before its state's timer is set; so a camera back to work from where it paused at its second angle goes straight on to pan back, its pause skipped, as in the original.

It looks once a quarter of a second has passed since its last look (`m_nLookTimer`): every third think. Seeing the player, unless it is zooming in or alarmed, it zooms in, whatever it was doing.

**Inputs:** `Enable` turns it on and back to work (state 8); `Disable` turns it off where it is (7); `Toggle` does the one it is not.

### Its look

`LookForPlayer` (`0x1020cd30`) sees the player when all of these hold:

- It is not spawnflag 1.
- The player is not hidden by [Obfuscate](perception.md#obfuscate) (the power in force and its cover holding, `0x10146a80`).
- Across the ground, from its origin to the player's, they are within its `radius` and not in its `blindspot`.
- They are in its cone (`InViewCone`, `0x1020cc60`): the way from it to the player's eyes, flat, against the way it faces, pitch and all, beats the cosine of half its `fieldofview`. A camera tipped down 15 degrees sees a narrower cone: the museum's 45 degrees become about 34.
- Nothing opaque lies between its origin and the player's eyes (`MASK_OPAQUE`: windows and characters do not hide them).

It does not use the player's stealth: its sight is all or nothing.

### Its zoom

Zooming in or out, its sequence plays at `1 / zoom_time` (`StudioFrameAdvance`, `0x1008f120`). Played to its end, the camera holds `zoom_idle` (zooming in) or `idle` (zooming out). `cam.mdl` has no zoom sequences: the original warns "Security Camera no sequence named" and plays its first, as OpenBL does.

The original never resets the cycle, so it carries on from one sequence to the next:

- Only the first zoom in after the map starts plays.
- Every zoom out is at its end at once: the `idle`'s end.
- Every later zoom in is at its end at once too, since the frame advance makes up the time since the last one.

OpenBL keeps the cycle and the frame advance as the original does, so its cameras do the same. For the client to draw it, the camera's `animation` is its sequence moving on at that rate while it zooms, else held where it stopped (`Entity::Animation::held`).

### Its sounds

It plays one sound at a time, each stopping the last (`PlaySound`, `0x1020c9a0`), on `CHAN_ITEM`:

- The alarm (`alarmsnd`) plays at full volume, heard to twice its `radius`.
- The pan, zoom-in and zoom-out sounds play at 0.6, heard to 1.25 times its `radius`.

### Its unseen camera

An `npc_VCameraSecurity` is an [unseen camera](#the-unseen-cameras) that sees through its `linked_camera`. `GetLinkedCamera` (`0x10369e70`) finds that camera by name: the first entity of the name, if it is a security camera.

- **Its cone** is the camera's (`FInViewCone`, `0x10369fb0`).
- **Its line of sight** is the camera having spotted the player (state 6) and seeing them still (`FVisible`, `0x10369ff0`, `0x1020cd00`). So it sees the player only once its camera has sounded the alarm.
- **Its own seek distance** (`vision`, 512 to 1024 in the museum), by the player's stealth, still applies.

Seeing the player, it takes them for its enemy and tells its squad, as every unseen camera does: the museum's four in `squad_basement` bring the basement's guards. Once it has had its camera, it removes itself when that camera is gone.

**Threading** ([decision 7](../ARCHITECTURE.md)): the camera thinks in the world's time order, as every entity does, and writes only itself. Its outputs and sounds go through the world as any entity's do. The `npc_VCameraSecurity`'s look reads it during the perception's look.

**Saves** keep a camera's state, timers, angles, turn, sound, sequence and cycle, health, and whether it is on and has spotted the player. A sound that loops plays again when the save is loaded. None of the maps' camera sounds loops, not even the alarm (`Security_Alarm.wav` has no cue or sampler chunk), so in practice none restarts.

## Differences from the original

- **Only the player is an enemy.** The original's camera takes for its enemy anyone it hates. `ch_zhaos_1`'s eyes and the Tong's cameras hate each other's side, but OpenBL's look only at the player (*not built*: [leads](#leads-not-built)). `npc_VCameraSecurity` takes only the player in the original too (vt+0x750, `0x1036a030`).
- **A neutral camera takes no enemy.** `SquadNewEnemy` hands the enemy to every member whatever its disposition. A neutral camera so handed the player would fire `OnFoundPlayer` in the original. None of the 28 neutral cameras has an output, so nothing changes.
- **No PVS test.** A security camera's look also asks that the player be in its PVS (`0x101d1800`). OpenBL's leaves that to the line of sight, which a clear line passes anyway (*OpenBL's*).
- **When an `npc_VCameraSecurity` notices its camera is gone.** The original's asks for its camera only when the player is within its seek distance; OpenBL's asks at each look, so it is removed at once (*OpenBL's*). It has no outputs, so nothing else changes.
- **Its timing.** The original's clock ticks 66 times a second, so its thinks fall a few milliseconds after their tenths, and a pan ends before the think due with it. OpenBL's runs each think at its exact time, and ends a turn before a think due at the same moment, which comes out the same.

## Leads not built

- **A security camera from an original save.** Its state, angles and timers (`m_nState`, `m_flStateTimer`, ...) are not read, so it starts its round again. OpenBL's own saves keep them.
- **The breakable props' other inputs on a security camera** (`FadeOutKill` and the rest): no map sends them.
- **NPCs as enemies:** `ch_zhaos_1`'s eyes on the Tong and the Tong's cameras on Zhao. OpenBL's NPCs fight each other, but its cameras take only the player.
- **What a neutral member does with an enemy `SquadNewEnemy` forced on it** is not read. `sp_giovanni_2a`'s `MainHall_Guards` (9 neutral members), `sp_giovanni_3`'s `Zombies2` (4 neutral zombie makers), `ch_fulab_1`'s `guards` (2) and `ch_lotus_1`'s `tongBase` share a squad with a camera that hates the player. OpenBL's neutral members never take the player for an enemy.
