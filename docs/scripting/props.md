# Props that do things

Switches, buttons, the props maps animate, the ornaments NPCs hold, and two small neighbours: `point_teleport` and `env_shake`. Read from `vampire.dll`: `CPropSwitch` (vtable `0x104862fc`), `CPropButton` (`0x10489724`), `CDynamicProp` (datadesc `0x1058d53c`) and `COrnamentProp` (`0x1058d7a4`). Code: `src/sim/props.cpp`, `src/sim/effects.cpp`; the client side in `render::PropRenderer::set_entity_pose` and the viewer.

## Switches (`prop_switch`)

142 in 37 maps: levers, valves, fuse boxes, and every manhole and sewer pipe of the hubs.

- **Used:** `OnUse` fires (`OnLockedUse` if it is locked, and nothing else happens). It then turns on if it was off, off if it was on.
- **Turning** (`SetActive`, `0x1020dce0`): its `on` or `off` sound (`usable/switches/<soundgroup>/`) and its `activate` or `deactivate` sequence start at once. When the sequence has played (`CPropSwitchSwitchThink`, `0x1020dd70`) its skin becomes 1 (on) or 0 (off), **`OnActivate` or `OnDeactivate` fires**, and it rests in `idle_on` or `idle_off`.
- So a manhole's `OnActivate` (the teleport to the sewer) comes a second after the use: its `activate` is 11 frames at 10 a second.
- Its `linkedswitch` turns with it when it is used.
- Inputs: `Toggle` uses it. `Activate` and `Deactivate` turn it if it is not that way already, without `OnUse`. `Lock`, `Unlock`.
- Spawnflag 8192 starts it on, 16384 locked.
- `reset_state`: entered again after a level change, 1 puts it off and 2 on (`0x1020e100`). Medium confidence on when the original calls this.

283 `OnActivate` and 36 `OnDeactivate` connections hang on this.

## Buttons (`prop_button`)

86 in 15 maps: elevator and keypad buttons.

- **Locked** is its `locked` key (not a spawnflag). Pressed locked: `OnPressedLocked` and its `off` sound.
- **Pressed:** `OnPressed`, then the state after its `current_state` (back to the first past `max_states`, which is clamped to 7).
- **A state set** (`0x10215ad0`) fires `OnSetState<state + 1>`, shows as that skin, and plays its `on` sound.
- The original never writes the state it counts from. So a two-state button lights (`OnSetState2`, skin 1) at every press, and the map puts it out again with `SetState 1` when the elevator arrives.
- Inputs: `SetState n` (states from 1, clamped to the button's), `Lock`, `Unlock`, `ToggleLock`, `Use`.

## Animated props (`prop_dynamic`)

- **`LoopSequence`** starts within a second of the map (186 props in 33 maps: palm trees, fans, bats, fish).
- **`SetAnimation name`** (74 connections in 24 maps) plays a sequence by its label from the start. `OnAnimationBegun` fires at once.
  - A sequence that does not loop fires `OnAnimationDone` at the first tenth of a second past its end, and the prop holds its last frame.
  - One that loops never fires it.
  - A name the model lacks does nothing (`hw_luckystar_1`'s werewolf is sent `dance01`; its model has `dance`).
- Bloodlines has no `DefaultAnim`, `SetDefaultAnimation` or `prop_dynamic_override`. `demo_sequence` is an editor key the game does not read.

**Drawing.** Prop meshes are posed on the CPU, so a playing sequence is shown in steps: one per frame of the sequence, at most 15 a second and 256 in all, each step's mesh made once and kept. Short animations (a manhole, a gate) look as they should; the long cinematic ones are coarse.

## Ornaments (`prop_dynamic_ornament`)

28 in 11 maps: Romero's shotgun, the prophet's sign, Jack's knife.

- It is merged onto its `InitialOwner` as the map starts. With no such entity it removes itself.
- `SetAttached name` puts it on someone; `Detach` takes it off. Worn by nobody it is not drawn.
- Hidden (`StartHidden`, `ScriptHide`) it is not drawn either; 15 start so.
- Drawn through the character renderer's ornament slot, one per character.

## `point_teleport`

`Teleport` puts its `target` where the entity stands, facing as it faces. For the player the view turns too, level. The hubs' manholes and pipes are these: 60 or so, fired by their switches' `OnActivate`.

A `!playercontroller` target (4 of them) moves the player's controller NPC, and the player with it; with no controller it moves nobody ([scripted_sequences.md](scripted_sequences.md#the-players-puppet)).

## Shakes (`env_shake`)

`StartShake` shakes the view of a player within its `radius` (anywhere with spawnflag 1) by its `amplitude`, `frequency` and `duration`, less the further off. Spawnflag 4 shakes a player in the air too. `StopShake` ends the shakes; `Amplitude` and `Frequency` set those values. The viewer plays it with `game::ScreenShake`, as Potence's blows. This is Source's `CEnvShake`; the Bloodlines handler was not read.

## Where OpenBL differs

- **A switch whose model cannot be read** (or lacks the sequence) fires `OnActivate` at once.
- **`LoopSequence` start times** are the same for a prop every run (the original rolls 0.1 to 0.99 s).
- **`SetState` on a button with no states** does nothing. The original reads before its output table.
- **Two quirks of the original's props are not kept:** `OnAnimationDone` arriving early on a prop animated before, and `ScriptUnhide` stopping a hidden prop's animation.

## Not built

- `RandomAnimation` (one prop, `hw_609_1`), `OnAnimationLoop` (no map connects it).
- A prop's collision does not follow its animation.
- An ornament's own skin changes (`FadeToSkin`, Eugene's axes).
- Seven ornament owners also carry the same weapon as equipment; both are drawn, one over the other.
- `env_shake`'s physics and rope flags.
