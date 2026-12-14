# Locks and keys

Door knobs, padlocks and locked containers: picking them, and keys. Code: `Lock` in `src/sim/usables.cpp` (`prop_doorknob`, `prop_doorknob_electronic`, `prop_padlock`, `item_container_lock`), `ui::Hud::draw_progress_bar`, the viewer's lockpick view; tests: `tests/test_sim.cpp` ("Locks integration ..."). The original's is `vampire.dll`'s `CBaseLockableEnt` (on `CBaseVampireSkillEntity`, shared with computers and keypads); the addresses below are its.

## The map's keys

| Key | |
|---|---|
| `difficulty` | Lockpicking needed; 0 (561 of 692 knobs) an open knob |
| `skilltype` | 1 (all knobs): the skill picked with, Lockpicking; computers and keypads 2, hacking |
| `key_name` | The item that opens it (`item_k_*`) |
| `delete_key` | Using the key takes it |
| `requires_key` | Only its key opens it (no picking). Every `prop_doorknob_electronic` has it, whatever the map says: its spawn (`0x102262f0`) sets `m_bRequiresKey` (`+0x815`) after the knob's |
| `locksnd` | Played when it will not open |
| `diceroll` | (Kept by the original; its roll for locks passes no dice: see below) |
| `use_icon`, `locked_icon`, `key_icon` | Its use icon ([UI.md](../UI.md#use-icons)) |

Outputs: `OnSkillAttemptBegin` (picking starts), `OnSkillSuccess` (picked open), `OnSkillAttemptCycle` (an attempt that failed), `OnSkillFail` (a botch; the original's roll for locks never botches), `OnUseBegin` (as an attempt begins: `0x1020acb0`, through `0x100a4fe0`), `OnUseEnd` (as it ends, however it ends: `0x1020adc0`, through `0x100a5030`; OpenBL fired it at once, as the attempt began, until 2026-12-14). Inputs: `Lock`, `Unlock`.

## How it works

**Locked or not** (the lock's state, `m_LastRoll`: 3 and up open): a knob with a `difficulty` starts locked, one without open (`0x102259e0`; its model shows `handle_locked` or `handle_unlocked`, not yet drawn). A knob opens its door (the entity it is parented to). **A door with a knob is as locked as its knob** (`CBaseDoor`'s lock test, `0x100eec70`): its own lock (spawnflag 2048, its `Lock` and `Unlock`) counts only when it has no knob, or when nobody is asking. A door keeps two knobs at most, the first two parented to it (`0x100ee630`), and asks the one nearer whoever would open it, by the distance along each axis (`0x100ee950`; a tie goes to the second): the outside knob for someone outside. So a picked knob opens a door the map locked: the tutorial's office door (`tutchopdoorc`, 2304) has knobs of difficulty 1 outside and 2 inside and no `Unlock` anywhere. Maps that unlock a knob from its own `OnSkillSuccess` (`rot_door9_knob,Unlock`) do nothing more than the pick did. A knob's lock is its own (`0x10224100`), whatever its door's. **A knob opens its door whatever the door's flags**: the door's `DoorknobUse` (`0x100eef50`) asks the knob on the user's side and, when it is open, activates the door (vtable `0x3c8`), with no check of the door's "use opens" (spawnflag 256). Eight doors with knobs lack that flag: the Ocean House's rooms 218 and 318 (`room4JDA`, `room5door`) and its lower burned room, the Lucky Star's `hoteldr2` to `hoteldr5`, and the Lotus Blossom's `dbb`. They open by their knobs as the others do; until 2026-12-12 OpenBL's never opened. Not done: the door's lock while police chase the player, and spawnflag 512's against NPCs.

**Using it locked** (`0x10224ae0`, `0x10225070`):

1. Its key carried (`key_name`): it opens, "Used Key: " (infobar `Key_Used`, `strings.txt`'s `Infobar_Strings` 19) with the key's name; with `delete_key`, "Lost Key: " (20) and the key is gone; its door opens (`0x10224950`).
2. Else, with `requires_key` (any electronic knob), nothing (its `locksnd`).
3. Else without lockpicks (`item_g_lockpick`): "Need Lockpicks" (15). They are not used up.
4. Else the player picks it (see [The attempt](#the-attempt)): `OnSkillAttemptBegin`, and the HUD's bar fills over **(5 − Lockpicking / 4) / Celerity's rate** seconds (`0x1020aea0`: 4 s at Lockpicking 4; the player's Celerity, `0x1488`, quickens it). Then (`0x1020b090`, the rules' roll `0x101e7ea0` with no dice) **Lockpicking at least its difficulty** opens it: `OnSkillSuccess`, "Lockpicking skill succeeded." (75). Else it stays shut: `OnSkillAttemptCycle`, "Lockpicking skill below lock difficulty: " and the difficulty (24). Lockpicking is the `Intrusion` feat (Dexterity + Security). A pick that succeeds only opens the lock (`0x1020b270` fires `OnSkillSuccess`); the door opens when the knob is used again (`0x102241f0`: an open knob activates its door, `CRotDoor::DoorActivate`, `0x100f26b0`).

While police chase the player (its door's flag), the original refuses with "Doors unusable while cops are in pursuit" (77) and shows `door_playerwanted`; there are no police yet.

### The attempt

The lock becomes the player's skill entity (`CBasePlayer` `0x10167d70`, its `0x1040`), and each frame the player's side runs it (`0x10167e00`):

- **The lockpick in hand.** The lock names its item (`0x10224ca0`: `item_g_lockpick`); while another is in hand the player switches to it (`Weapon_Switch`). Its weapon script's `camera_class` is `force_1st`, so the view is first person while it is out. When the attempt ends the player takes back the item held before (`0x10167fd0`: `SwitchToLastWeapon`), and with it the view they had: back to third person if they were in it.
- **The camera.** The attempt (`0x10225070`) makes a `camera_cinematic` (`0x10070470`) playing `vdata/camerashots/special-case.txt`'s **`Intrusion`** shot on the lock and gives it the player's view (`0x1017cef0`). The shot flies to the lock model's `camera_position` attachment (`doorknob_round_brass`: 20 units out from its lock, 3 up), looking at its `camera_target` (on the lock), at up to 300 units a second (`MoveAccel` 450), the view model drawn (`DrawViewmodel` 1). At the end (`0x10225140`) the view is taken back: a cut to the eyes, which look at the lock.
- **No hands until the camera arrives.** Under a shot camera the client draws the view model (`client.dll` `0x100019a0`, asked by the view's setup, `0x1018e370`) only with the shot's `DrawViewmodel` and while the camera is not moving: its move speed (`+0x4a4`) at most 1 unit a second. The speed is held at 1 or more while it flies and zeroed when it arrives (`0x100021cd`); turning does not count. So for the flight, about half a second, the view shows the door and no hands, and the hands appear the frame the camera stops (footage of the original's tutorial, at the office door). OpenBL's `game::ShotCamera::draws_view_model`; the viewer hides the lockpick's view model while it is false. Until 2026-12-14 OpenBL drew the hands from the first frame, sweeping in with the camera.
- **The animation.** Each time the lockpick is ready the lock's think has it play `ACT_VM_PRIMARYATTACK` (`CWeaponLockpick` `0x103f4f40`): `v_lockpicks_ref`'s `v_lockpicks_atk`, the right arm working the pick into the lock, over and over. It is ready almost at once: the draw (`ACT_VM_DRAW`) leaves the next attack (`+0x730`) to the base weapon's idle (`0x10254eb0`), which sets it to now. So the pick is already working, unseen, during the flight, and the hands show up mid-pick; OpenBL's plays on while hidden, for the same. Its `ACT_VM_LOCKPICK_START`, `_PICK` and `_END` sequences are never asked for. The hands (`models/hands/.../v_shared_male_hands.mdl`) have their own `v_lockpicks_atk`, in which the left hand lies flat on the door, as footage of the original's tutorial shows it.
- **Where the player stands** (`0x10224440`, as the attempt begins and whenever the player is farther than the lock's use distance, 80): 31 units out from the lock, along its `camera_position` less its `camera_target` (level), on ground found within 1024 units under that spot. The player is swept there from where they stand, with their box, and turned to the lock. A spot in something solid or over nothing leaves them where they are (the console says "too close to solid geometry to pick!" or "no solid ground over lockpick position!"). Walking away does not end the attempt: the player is put back.
- **Use again stops it.** With a skill entity, the player's use (`PlayerUse`, `0x10167850`) tries the stealth kill (`0x10167370`) and then asks the entity whether use ends it (its slot `0xb0`, true for locks), and ends the attempt (`0x10167fd0`), wherever the player looks. It ends unrolled: no `OnSkillSuccess` or `OnSkillAttemptCycle`, the lock as it was; the bar fades out with "Failed" at the percent reached, and `OnUseEnd` fires. Until 2026-12-14 OpenBL's use did nothing while picking. In the viewer use starts no conversation meanwhile.
- **It stops when the lock cannot be begun.** Each frame (`0x101678e5`) the player asks the lock whether it could begin (`0x10224ae0`) and ends the attempt when not: opened some other way (its `Unlock`, its key) or the lockpicks gone.
- **The attack does nothing** meanwhile (the player's `0x19f7`: `0x10253f20` clears the attack buttons).
- **The bar** ([UI.md](../UI.md#the-progress-bar)): "Lockpicking" while it fills; "Success" or "Failed" as it fades out over five seconds.
- **Silent.** The lockpick's script names `weapons/lockpicks/attempt.wav`, `success.wav` and `botch.wav`, which do not exist (the files are under `sound/items/lockpicks/`; [CONTENT_ISSUES.md](../CONTENT_ISSUES.md#5-sounds)), so picking makes no sound in vanilla either.
- The player's body plays `ACT_TOOL_LOCKPICK` (`0x10224cc0`; `ACT_IDLE` with the key carried), seen only in third person, which the lockpick does not allow.

**What OpenBL does its own way:**
- The lockpick is drawn in the hand without being wielded: the gun or melee weapon readied stays readied underneath and is drawn again after.
- The distance at which the player is put back is measured from their eyes to the lock.
- The hands play their own copy of the view model's sequence and move the bones it has none of; how the original's client animates them is not read. They are set where the view model is by the root bone they share, as the hands' model lacks the view model's offset (the weapon script's `origin_z` 68).
- As in Source, the view model is drawn in the nearest tenth of the depth (its depth range 0 to 0.1), so it is never hidden by the world: the left hand lies on the door's surface.

A door to another map is reached through its knob: using the knob opens the door, whose `OnFullyOpen` sends its level change `ChangeNow`; so a locked one stays shut until picked or keyed.

Infobar texts reach the HUD's lines (`World::infobar`, `take_infobars`); the original's infobar (a banner with an icon at the top) is not built.

## Movers

Doors (`func_door`, `func_door_rotating`: 192 and 1108 in the shipped maps) move at a constant speed, as the original's do (`CRotDoor::DoorGoUp`, `0x100f2fc0`, sets the move time as the angle left over the speed; no easing), with their `soundgroup`'s sounds ([AUDIO.md](../AUDIO.md)). Lifts and platforms are `func_movelinear` (33: `ch_fulab_1`'s ten, `la_museum_1`'s eight, the sewer's train among them): a brush moved `movedistance` units along its `angles` direction at `speed`, standing at `startposition` (0 to 1) of the way to begin with; `Open` and `Close` send it to either end, `SetPosition` to a fraction, `SetSpeed` changes its speed; it never comes back by itself. It fires `OnMoveTowardsEnd` and `OnMoveTowardsStart` as it sets off, `OnReachEnd`, `OnReachStart` and `OnStop` as it arrives, and plays its `startsound` and `stopsound` then (the `loopsound` meanwhile and `blockdamage` are not done). No shipped map has a train, a track or a platform entity.
