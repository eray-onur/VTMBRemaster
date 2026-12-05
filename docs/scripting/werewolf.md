# The werewolf (`sp_observatory_2`)

At Griffith Park the player meets Nines at the observatory. A werewolf kills him and hunts the player, who survives until the cable car comes back, or crushes the werewolf between the telescope's doors.

This page is being written as the fight is built. Done so far: the map's own classes ([The cable car](#the-cable-car), [the countdown](../UI.md#the-countdown), the telescope doors' inputs). Still to come: the werewolf itself, its nodes and hints, its zones, and `func_breakable`.

## The fight, start to end

1. **Arrival.** The player rides in on the cable car and is held still until it docks. On the way from the station a trigger walks the player to Nines, and the conversation starts.
2. **The conversation.** Lines 612 and 614 set the park on fire (`startFire()`). On one branch the car leaves during the conversation (lines 662 and 663, `startCar()`); otherwise it leaves as the conversation ends.
3. **The cutscene.** As it ends (`nines_gets_attacked`), the cameras show a werewolf killing Nines. That werewolf and the howling one after it are stand-ins (two `npc_VHumanCombatant`s), killed by the map. At the third camera the 240-second countdown is restarted and shown, and the car is told to come back 210 seconds later. As the cutscene ends (`cutscene_end`), the real werewolf (`npc_VWerewolf`, `werewolf`, hidden until now) is unhidden where the howl was staged.
4. **The hunt.** The werewolf breaks through doors, walls, skylights and stairs to reach the player. Every break is the map's, started by the werewolf's own animations.
5. **The end:**
   - **The countdown runs out.** The car docks about 20 s after the clock shows 00:00. Boarding it runs `playerEscape()` (quest `Alliance` state 4, "Escaped from Griffith Park"), and the car takes the player back to `sp_observatory_1`.
   - **The crush.** The doors' generator is switched on, and the player stands on the telescope platform and opens the doors with the lever. The werewolf comes to reach through them. If the lever closes the doors while it reaches, they crush it. The car is called at once, the countdown stops and hides, and the crush pays `Alliance04` ("Killed the Werewolf"). The player still leaves by the car.

The countdown has no fail state: the player can only lose by dying.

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
