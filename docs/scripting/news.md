# The news on the TV

Five maps have a TV showing the Nightly News: the havens `sm_apartment_1`, `sm_pawnshop_1`, `la_skyline_1` and `la_empire_2`, and `la_chantry_1`. A newscaster in a hidden room reads the stories, and a camera films him for the TV. The news runs all the time; switching the TV on shows it and lets it be heard.

Code:
- `npc_VNewscaster`: `Newscaster` in `src/sim/scene.cpp`.
- Fake silence and the sound override: `sim::Entity` and `World::sound_position`.
- Monitors posing the characters they film: `render::CharacterRenderer::update`.

Tests in `tests/test_scripted.cpp`: "Newscaster integration: a haven's TV news tells one story after another, from the TV when it is on" and "... a Malkavian talks back to the pawnshop haven's TV".

## The newscaster (`npc_VNewscaster`)

`vampire.dll`'s `CNPC_VNewscaster` (vtable `0x104bf634`) is an NPC that never moves.

**Thinking.** Its think (`0x103a05b0`) runs the NPC's own (`0x10292de0`), then picks the news (`0x103a0670`).

**The stories.** They load at the first think that finds a player (`UTIL_PlayerByIndex(1)`).
- The loader (`0x103a0ab0`) reads `vdata/system/Newscaster_Main.txt` (17 stories) and `Newscaster_Side.txt` (22).
- Each list starts at a random story.
- They are read again each time the map is entered.

**A story** (`0x103a07f0`) is a `Story` block of up to four `Version`s.
- Each version has a `dependency`, which is Python evaluated as `logic_pythoncheck` evaluates it, and a `filename`, which is a `.vcd`.
- The first version whose dependency is empty or true is the one told. A story with no true version is left out.
- A fifth version is refused ("too many versions").
- Nine stories have a take for a Malkavian (`_col_n`), chosen by `IsPCMalk()` ([README.md](README.md#the-vampire-module)): six main and three side.
- At the start of the game four stories can be told: `line1`, `line11` and `line21` of the main list, and `line301` of the side list.

**Picking.** While a story plays (`IsRunningScriptedScene`, `0x102c1170`) it waits. Then it draws r from 0 to A + B, both included, where A and B are the numbers of main and side stories:
- if r is less than A, it tells the next main story;
- otherwise it tells the next side story (with no side stories, nothing that think).

So a main story comes A times in A + B + 1. Each list goes round in order from its random start.

**Telling.** The version's `.vcd` plays as an instanced scripted scene on him (`0x102c0520`): his line, his face and his gestures. *OpenBL's:* the scene is a `logic_choreographed_scene` that the newscaster makes. Every actor is him, and the scene is removed when it ends ([choreographed_scenes.md](choreographed_scenes.md#instanced-scenes)).

**Not read:** the debug overlay (`newscaster_debug`).

## The TV

The five maps wire much the same parts:

- **At map load,** a `logic_auto` sends `newscaster` `SetFakeSilence 1` and, but in `la_skyline_1`, `SetSoundOverrideEnt tv_prop`.
- **The TV's `func_button`** (spawnflags 1057; `soundgroup` `tv` in the pawnshop, `small_metal_switch` in the others) is pressed in and out. It is a toggle (spawnflag 32) that stays in (`wait` -1), so each use turns it the other way (`CBaseButton::ButtonUse`, `vampire.dll` `0x100c9250`), with its group's switch `on` or `off`:
  - `OnIn` sends `SetFakeSilence 0` and `tv_screen` `ScriptUnhide`. In `sm_pawnshop_1` and `sm_apartment_1` it also sends `SetSoundOverrideEnt tv_prop`; in `la_skyline_1` `OnPressed` does.
  - `OnOut` sends `SetFakeSilence 1` and `ScriptHide`.
  - `la_empire_2` has the two the other way round, as its TV starts on.
- **`tv_screen`** is a `func_monitor` that starts hidden (but in `la_empire_2`) and shows the `point_camera` `news_camera` ([RENDERING.md](../RENDERING.md#monitors-func_monitor--point_camera)).

Only the main view's PVS used to pose characters, so the newscaster, seen through the camera alone, stood on the TV in his bind pose. Monitors now count as views for posing.

**The Malkavian talks back.** At map load, `vamputil.py`'s `malkTalkToTV()` checks for a Malkavian with `G.Story_State` 65 or more and `G.News_Spoke` 0 (`sm_pawnshop_1`, `la_skyline_1`). For one, it:
1. hides the newscaster and renames him `newscaster_break`;
2. shows `newscaster_malkavian`, an `npc_VPedestrian` with the newscaster's model and `dlg/Generic/Newscaster.dlg`, and gives it the name `newscaster`;
3. opens `malk_tv_trigger`.

Walking into the trigger turns the TV on through the same inputs, then starts the conversation (`StartPlayerDialogRemote`). `malkTvDone()` puts the newscaster back afterwards.

## Fake silence and the sound override

Every entity (`CBaseEntity`) has two fields that change where its sounds are heard from.

**Fake silence** is `m_bFakeSilence` (`+0x104`).
- `SetFakeSilence` (`0x100a8fc0`) sets it. Its input (`0x100a9120`) takes a nonzero number as silent.

**The sound override** is `m_hSoundOverrideEnt` (`+0x100`).
- `SetSoundOverrideEnt` (`0x100a8e00`) finds the override by name and keeps the name in `m_iszScriptedSoundOverrideEnt` (`+0x108`).
- When a scene ends, the override is put back to the scripted one (`ResetScriptedSoundOverrideEnt`, `0x100a8ef0`, called from `0x102c0e8b`). *OpenBL's:* only the scripted override is kept, so there is nothing to put back.

Both fields are networked and saved. The client places the entity's sounds (`GetSoundSpatialization`, `client.dll` `0x100a3010`):
- **Fake silent:** at (4096, 4096, 4096), out of hearing.
- **Otherwise:** at the override's origin (its own without one), raised by the middle of its own model's bounds.

So the newscaster is heard from the TV, a little off it, since his bounds are not centred on his origin. *OpenBL's:*
- The override is found by its name each time (the original keeps a handle).
- Without an override, a sound keeps OpenBL's own placement: a brush entity's middle, or the entity's origin raised by the sound's height.

The stereos use fake silence too ([props.md](props.md#radios-prop_radio)).
