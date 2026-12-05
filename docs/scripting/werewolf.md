# The werewolf (`sp_observatory_2`)

At Griffith Park the player meets Nines at the observatory. A werewolf kills him and hunts the player, who survives until the cable car comes back, or crushes the werewolf between the telescope's doors.

This page is being written as the fight is built. Done so far:
- the map's own classes: [the cable car](#the-cable-car), [the countdown](../UI.md#the-countdown) and the telescope doors' inputs;
- the werewolf's hints and zones;
- the werewolf's hunt, claws and death.

Still to come: its hint moves, teleports and the trap, and `func_breakable`.

## The fight, start to end

1. **Arrival.** The player rides in on the cable car and is held still until it docks. On the way from the station a trigger walks the player to Nines, and the conversation starts.
2. **The conversation.** Lines 612 and 614 set the park on fire (`startFire()`). On one branch the car leaves during the conversation (lines 662 and 663, `startCar()`); otherwise it leaves as the conversation ends.
3. **The cutscene.** As it ends (`nines_gets_attacked`), the cameras show a werewolf killing Nines. That werewolf and the howling one after it are stand-ins (two `npc_VHumanCombatant`s), killed by the map. At the third camera the 240-second countdown is restarted and shown, and the car is told to come back 210 seconds later. As the cutscene ends (`cutscene_end`), the real werewolf (`npc_VWerewolf`, `werewolf`, hidden until now) is unhidden where the howl was staged.
4. **The hunt.** The werewolf breaks through doors, walls, skylights and stairs to reach the player. Every break is the map's, started by the werewolf's own animations.
5. **The end:**
   - **The countdown runs out.** The car docks about 20 s after the clock shows 00:00. Boarding it runs `playerEscape()` (quest `Alliance` state 4, "Escaped from Griffith Park"), and the car takes the player back to `sp_observatory_1`.
   - **The crush.** The doors' generator is switched on, and the player stands on the telescope platform and opens the doors with the lever. The werewolf comes to reach through them. If the lever closes the doors while it reaches, they crush it. The car is called at once, the countdown stops and hides, and the crush pays `Alliance04` ("Killed the Werewolf"). The player still leaves by the car.

The countdown has no fail state: the player can only lose by dying.

## The werewolf

`CNPC_VWerewolf` (`npc_VWerewolf`, built on `CNPC_VBaseBoss` and the troika NPC). Code: `game::Werewolf` (`src/game/werewolf.cpp`); test: `tests/test_observatory.cpp`.

- **Its template is always `Werewolf`** (its `Spawn`, `0x103caa30`; the map names none). That gives 80 health, Stamina 5, Dodge 5, and full resistance to Dominate, Dementation and Thaumaturgy. It cannot be fed on (`NoBiting`), and it is a boss.
- **Its hull** is `WEREWOLF_HULL`, 80 by 80 by 110 (hull 12). It finds its way by the node graph's links for that hull (`UsedHullBits` 4097 in `sp_observatory_2.ain`).
- **It is hidden** (`StartHidden`) until the cutscene's end unhides it. From then on the player is always its enemy (`TASK_VWEREWOLF_ESTABLISH_ENEMY`). It "sees" them through walls: its `FVisible` is always true.
- **It runs** (`ACT_RUN`, 679 units a second) at the player.
- **Its claws:** `item_w_werewolf_attacks`, one aggravated die at a lethality of 28. The swings are the model's seven `ACT_MELEE_ATTACK_WEREWOLF` sequences, from a close claw to a long leap made from 637 to 768 units off. It picks one as the troika melee does: those made from this distance whose swing passes through the player, by their weights. Their hit records knock the player back. It makes no melee across the telescope platform's step (more than 40 units up or down while either of them is on the platform; `0x103d02b0`).
- **It never dodges, blocks or flinches** (its dodge, block and reaction hooks do nothing).
- **Animation events** (`HandleAnimEvent`, `0x103d88e0`):
  - 1003 fires its current hint's `OnAnimEventN`, the map's door and stair breaks;
  - 2100 shakes the screen from its `Bip01` (amplitude 16, frequency 2, for 2 s, within 1500 units);
  - 2101 plays a sound by what it is doing: its exertion or pain voice for its claws, `smash_door` for its smashes, `death_finale` for its death, and so on;
  - its footstep events are silent (`werewolf_footstep_sounds` is 0).
- **Its door-state input:** `ToggleDoorState` (0 closed, 1 closing, 2 open, 3 opening), which the telescope door `rotdoor1` sends as it moves.

### It can be killed

The original's werewolf cannot be hurt, by two hard-coded layers in its own code:

1. **`NPCInit` sets `m_takedamage` to 1, `DAMAGE_EVENTS_ONLY`** (`0x103cafb5`). `CBaseCombatCharacter::OnTakeDamage_Alive` then skips all damage (`0x1033065a`): every source is refused, bullets, blows, explosions, fire and disciplines alike. Its pain sounds still play.
2. **Its `TraceAttack` sets every blow's and shot's damage multiplier to 0** (`0x103ccc63`).

Its only death is the trap: closing the telescope doors on it while it reaches through them. That is still to come here.

**OpenBL leaves both layers out:** blows, shots and every other damage count against its 80 health.
- **Its death:** whether it dies by damage or by the crush, it plays the crush's finale, `death_finale` (6.4 s), and lies in the `play_dead` pose for good, its body left where it fell.
- **The outputs:** `OnBeginCrushAnimation` fires as the finale begins and `OnFinishCrushAnimation` as it ends. So by either death the map calls the cable car, stops and hides the countdown, and pays `Alliance04` ("Killed the Werewolf").
- **Why the finale:** the original has no health death to copy. Its model has no other death and no `.phy` to ragdoll, and the map listens only to those two outputs.

*Not built yet:* its step back when the player is too close (`SCHED_TROIKA_MELEE_STEPBACK`); what it does when it cannot reach the player (its roar, special moves and teleports); and retreating when unseen and far off.

## The cable car

- **`func_keyframed_mover`** (`CFuncKeyframedMover`) moves a brush along a line of **`mover_keyframe`s** at a constant speed, starting at its `start_key`. Each keyframe's `NextKey` names the next one.
  - **Inputs:** `MoveForwards` heads for each keyframe's `NextKey` in turn. `MoveBackwards` heads for the keyframe whose `NextKey` names the one it left. Asking for the way it already goes does nothing. `StopMoving` stops it. `SetSpeed` changes the speed, even mid-leg. `SnapToKeyframe` puts it at a keyframe at once.
  - **Outputs:** at each keyframe it fires `OnReachedKeyframe` and the keyframe's `OnReached`. With no keyframe beyond, it fires `OnReachedEnd` (going forwards) or `OnReachedBeginning` (going backwards), and stops.
  - **Riders:** its children (`parentname`) ride with it. In the observatory those are the car's models, its doors, the boarding trigger and the level change.
  - **Elsewhere:** the sewer train, the Giovanni truck and the taxi ride's scenery use the same class.
  - Code: `FuncKeyframedMover` in `src/sim/movers.cpp`.
- **The line:** `tram_kf_0`, off the map below, through `tram_kf_4` (where the car starts) to `tram_kf_14` (the station). `tram_kf_14`'s `NextKey` names `tram_kf_15`, which does not exist, and that ends the line. The first trip runs at 150 units a second, every later one at 90: the way back takes about 50 s.
- **`prop_clockhand`** (`CPropClockHand`) turns a model like a clock's hand by a `hud_timer` (`timer_entity`).
  - It turns about its angle `rotational_axis` (0 pitch, 1 yaw, 2 roll, the default). The angle is the time gone on the timer, in `units` (0 seconds, 1 minutes, 2 hours), times 360 over `units_per_rot` (60).
  - With no timer it goes by the time since it spawned. Its `timer_elapsed` key is read by nothing.
  - The station's two clocks turn once over the 240 seconds.
- **The doors' lever** is a `prop_switch` whose use sends `ToggleMovement` to the two telescope doors (`func_movelinear`s: [locks.md](locks.md) covers the class). `ToggleMovement` (`0x10116ff0`) works like this: at the end, back to the start; at the start, or on the way back, out to the end; on the way out, nothing. `StopMoving` stops a door where it is.
- **`prop_largehull_ignore`**: a model prop the werewolf walks through (31 here: the stairs' broken pieces, the signs).

Code: `PropClockHand`, `PropLargeHullIgnore` in `src/sim/movers.cpp`; test: `tests/test_observatory.cpp`.
