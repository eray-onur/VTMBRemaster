# Locks and keys

Door knobs, padlocks and locked containers: picking them, and keys. Code: `Lock` in `src/sim/usables.cpp` (`prop_doorknob`, `prop_doorknob_electronic`, `prop_padlock`, `item_container_lock`), `ui::Hud::draw_lockpick`; tests: `tests/test_sim.cpp` ("Locks integration ..."). The original's is `vampire.dll`'s `CBaseLockableEnt` (on `CBaseVampireSkillEntity`, shared with computers and keypads); the addresses below are its.

## The map's keys

| Key | |
|---|---|
| `difficulty` | Lockpicking needed; 0 (561 of 692 knobs) an open knob |
| `skilltype` | 1 (all knobs): the skill picked with, Lockpicking; computers and keypads 2, hacking |
| `key_name` | The item that opens it (`item_k_*`) |
| `delete_key` | Using the key takes it |
| `requires_key` | Only its key opens it (no picking) |
| `locksnd` | Played when it will not open |
| `diceroll` | (Kept by the original; its roll for locks passes no dice: see below) |
| `use_icon`, `locked_icon`, `key_icon` | Its use icon ([UI.md](../UI.md#use-icons)) |

Outputs: `OnSkillAttemptBegin` (picking starts), `OnSkillSuccess` (picked open), `OnSkillAttemptCycle` (an attempt that failed), `OnSkillFail` (a botch; the original's roll for locks never botches), `OnUseBegin`, `OnUseEnd`. Inputs: `Lock`, `Unlock`.

## How it works

**Locked or not** (the lock's state, `m_LastRoll`: 3 and up open): a knob with a `difficulty` starts locked, one without open (`0x102259e0`; its model shows `handle_locked` or `handle_unlocked`, not yet drawn). A knob opens its door (the entity it is parented to). **A door with a knob is as locked as its knob** (`CBaseDoor`'s lock test, `0x100eec70`): its own lock (spawnflag 2048, its `Lock` and `Unlock`) counts only when it has no knob, or when nobody is asking. A door keeps two knobs at most, the first two parented to it (`0x100ee630`), and asks the one nearer whoever would open it, by the distance along each axis (`0x100ee950`; a tie goes to the second): the outside knob for someone outside. So a picked knob opens a door the map locked: the tutorial's office door (`tutchopdoorc`, 2304) has knobs of difficulty 1 outside and 2 inside and no `Unlock` anywhere. Maps that unlock a knob from its own `OnSkillSuccess` (`rot_door9_knob,Unlock`) do nothing more than the pick did. A knob's lock is its own (`0x10224100`), whatever its door's. Not done: the door's lock while police chase the player, and spawnflag 512's against NPCs.

**Using it locked** (`0x10224ae0`, `0x10225070`):

1. Its key carried (`key_name`): it opens, "Used Key: " (infobar `Key_Used`, `strings.txt`'s `Infobar_Strings` 19) with the key's name; with `delete_key`, "Lost Key: " (20) and the key is gone; its door opens (`0x10224950`).
2. Else, with `requires_key`, nothing (its `locksnd`).
3. Else without lockpicks (`item_g_lockpick`): "Need Lockpicks" (15). They are not used up.
4. Else the player picks it: `OnSkillAttemptBegin`, and the HUD's bar (`hud/lockpick_progressbar` filled with `lockpick_progressliquid`) fills over **(5 − Lockpicking / 4) / Celerity's rate** seconds (`0x1020aea0`: 4 s at Lockpicking 4; the player's Celerity, `0x1488`, quickens it). Then (`0x1020b090`, the rules' roll `0x101e7ea0` with no dice) **Lockpicking at least its difficulty** opens it: `OnSkillSuccess`, "Lockpicking skill succeeded." (75). Else it stays shut: `OnSkillAttemptCycle`, "Lockpicking skill below lock difficulty: " and the difficulty (24). Lockpicking is the `Intrusion` feat (Dexterity + Security). A pick that succeeds only opens the lock (`0x1020b270` fires `OnSkillSuccess`); the door opens when the knob is used again (`0x102241f0`: an open knob activates its door, `CRotDoor::DoorActivate`, `0x100f26b0`).

While police chase the player (its door's flag), the original refuses with "Doors unusable while cops are in pursuit" (77) and shows `door_playerwanted`; there are no police yet.

**What OpenBL does its own way:** the original deploys a lockpick weapon (`CWeaponLockpick`, first person) for the attempt; OpenBL keeps the player as they are and ends the attempt if they go farther than 80 units from the lock (the lock's use distance). Where the original draws the bar is not measured: OpenBL puts it over the use icon. A door to another map is reached through its knob: using the knob opens the door, whose `OnFullyOpen` sends its level change `ChangeNow`; so a locked one stays shut until picked or keyed.

Infobar texts reach the HUD's lines (`World::infobar`, `take_infobars`); the original's infobar (a banner with an icon at the top) is not built.

## Movers

Doors (`func_door`, `func_door_rotating`: 192 and 1108 in the shipped maps) move at a constant speed, as the original's do (`CRotDoor::DoorGoUp`, `0x100f2fc0`, sets the move time as the angle left over the speed; no easing), with their `soundgroup`'s sounds ([AUDIO.md](../AUDIO.md)). Lifts and platforms are `func_movelinear` (33: `ch_fulab_1`'s ten, `la_museum_1`'s eight, the sewer's train among them): a brush moved `movedistance` units along its `angles` direction at `speed`, standing at `startposition` (0 to 1) of the way to begin with; `Open` and `Close` send it to either end, `SetPosition` to a fraction, `SetSpeed` changes its speed; it never comes back by itself. It fires `OnMoveTowardsEnd` and `OnMoveTowardsStart` as it sets off, `OnReachEnd`, `OnReachStart` and `OnStop` as it arrives, and plays its `startsound` and `stopsound` then (the `loopsound` meanwhile and `blockdamage` are not done). No shipped map has a train, a track or a platform entity.
