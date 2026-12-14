# Cameras

The maps watch the player through two kinds of camera:

- **Unseen cameras** are NPCs with no body: `npc_VCamera` and `npc_VCameraSecurity` (`vampire.dll`'s `CNPC_VCamera` and `CNPC_VCameraSecurity`, `NPC_VCamera.cpp`). They are a squad's eyes. OpenBL builds them as `sim::NpcCamera` (`openbl/sim/npc_camera.hpp`).
- **Security cameras** are visible props that pan: `security_camera` (`CSecCamera`), in `la_museum_1`, the Ventrue tower and `sm_medical_1`. An `npc_VCameraSecurity` sees through one. Neither is built yet (see [leads](#leads-not-built)).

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

## Differences from the original

- **Only the player is an enemy.** The original's camera takes for its enemy anyone it hates. `ch_zhaos_1`'s eyes and the Tong's cameras hate each other's side, but OpenBL's NPCs do not fight NPCs, so they wait for that ([leads](#leads-not-built)). `npc_VCameraSecurity` takes only the player in the original too (vt+0x750, `0x1036a030`).
- **A neutral camera takes no enemy.** `SquadNewEnemy` hands the enemy to every member whatever its disposition. A neutral camera so handed the player would fire `OnFoundPlayer` in the original. None of the 28 neutral cameras has an output, so nothing changes.

## Leads not built

- **`npc_VCameraSecurity`** (5, all in `la_museum_1`) and the `security_camera` props it sees through. `GetLinkedCamera` (`0x10369e70`) finds its `linked_camera` by name. Once it has found one it removes itself when that one is gone. Its `FInViewCone` (vt+0x5ac, `0x10369fb0`) is the linked camera's cone (`0x1020cc60`). Its `FVisible` (vt+0x324, `0x10369ff0`) asks that the linked camera has spotted the player (+0x7d8) and still sees them (`0x1020cd00`). Its own seek distance still applies.
- **NPCs as enemies:** `ch_zhaos_1`'s eyes on the Tong and the Tong's cameras on Zhao wait for NPCs fighting NPCs.
- **What a neutral member does with an enemy `SquadNewEnemy` forced on it** is not read. `sp_giovanni_2a`'s `MainHall_Guards` (9 neutral members), `sp_giovanni_3`'s `Zombies2` (4 neutral zombie makers), `ch_fulab_1`'s `guards` (2) and `ch_lotus_1`'s `tongBase` share a squad with a camera that hates the player. OpenBL's neutral members never take the player for an enemy.
