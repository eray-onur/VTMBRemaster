# Elevators

`func_elevator` (`CFuncElevator`, `vampire.dll`) is a brush moved straight up or down between up to eight floors. The tutorial's warehouse lift (`sp_tutorial_1`'s `tutelev`) is one: its doors and buttons ride on it (`parentname`), its "1" and "2" buttons close the doors and send it through a counter and a `logic_case`, and reaching floor 2 sets `G.Tut_Elev = 1`.

**Keys.** `floor1` to `floor8`: the world height of its origin at each floor (the tutorial's floor 1 is its origin's, -135; floor 2, 64). `numfloors`: how many are used. `speed`: units a second. `startsound` and `stopsound`. The datadesc (`0x105aae34`) keeps the heights at `+0x608`, `m_nNumFloors` `+0x62c`, `m_nCurrFloor` `+0x630` (-1 while moving), `m_nTargetFloor` `+0x634`, `m_OnMoveStart` `+0x638`, `m_vecOrigPos` `+0x800` and `m_bLocked` `+0x80c`.

**Spawn** (`0x1020f220`): at floor 1, unlocked. The `locked` key is overwritten there, so a map's `"locked" "1"` does nothing.

**Inputs.**
- `GotoFloor N` (`0x1020f3f0`): nothing while it moves or is locked. At floor N already, that floor's outputs again. Otherwise it sets off for floor N's height at its speed, firing `OnMoveStart` (the input's activator) and playing `startsound`; on arriving (`0x1020f6c0`) `OnReachFloorAny` and `OnReachFloorN` (`0x1020f700`), itself the activator, and a tenth of a second later `stopsound`.
- `SnapToFloor N` (`0x1020f330`): there at once, no outputs.
- `Lock`, `Unlock` (`0x1020f2c0`, `0x1020f2e0`).
- `CallCurrentFloorOutputs` (`0x1020f300`): the current floor's outputs, not while moving.

**Its sounds** are `CFuncMoveLinear`'s, whose movement it uses: setting off (`LinearMove`, `0x10116570`) plays `startsound` on its channel 4 and, given one, `loopsound` on channel 3; a tenth of a second after arriving (`StopMoveSound`, `0x101169a0`) both are stopped and `stopsound` plays. `elevator_operation.wav` is 25 seconds long, so a short ride cuts it. `func_movelinear` does the same (the observatory's doors, `ch_temple_2`'s idol). Until 2026-12-25 OpenBL let `startsound` play out after the lift had stopped, and played no `loopsound`.

**Passing floors.** Its think (`0x1020f5d0`, every 0.1 s while it moves) fires `OnPassFloorAny` and `OnPassFloorN` for floors 2 to 8 as it goes by them.

**OpenBL's choices.**
- **Floors passed.** OpenBL fires passes only for floors strictly between where it set off and where it goes. The original's think also fires them going up for unused floors, whose height is left at 0, below the lift. No shipped output listens for those.
- **Floor number.** A floor past `numfloors` is refused. The original lets `GotoFloor numfloors+1` through, to that unused floor's height.
- **Buttons.** A `prop_button` is found within 2.5 units of the view (its model's radius is 1.4, a panel's buttons are 5 apart), or by its bounds if larger. The original takes the one least off the view within 15 degrees, so it offers a floor while the player looks at the plate or a painted button.
- **Stopping.** `stopsound` plays as it arrives, not a tenth of a second later; a `func_movelinear` stopped by `StopMoving` goes silent, where the original's sound plays on.
- **Timing.** It moves a step every 1/66 s (the other movers' step), not on the original's 0.1 s think.

Code: `FuncElevator` in `src/sim/movers.cpp`. Tests: `tests/test_sim.cpp` (the inputs and outputs) and `tests/test_feeding.cpp` (the tutorial's lift, from its button to `G.Tut_Elev`).
