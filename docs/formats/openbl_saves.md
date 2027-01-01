# OpenBL saves

OpenBL writes its own saves rather than the original's `.sav` ([ARCHITECTURE.md](../ARCHITECTURE.md), decision 8). It still loads the original's saves ([saves.md](saves.md)). Code: `game::Session::save_game` and `load_game`, each class's `save_state` / `load_state` in `src/sim`, the file format in `openbl/formats/state_tree.hpp`.

## The file

A tree of KeyValues text, `.oblsave`. Keys and values are always quoted, and `%`, `"`, `\`, `{`, `}` and control characters in them are percent-encoded (`%22`), so Python statements and any bytes survive; reading decodes them. Numbers are written to round-trip exactly (`%.17g`).

```
"OpenBLSave"
{
	"version" "1"           // Loading refuses other versions.
	"title" "..."           // What a load menu lists.
	"map" "ch_hub_1"        // The map the player is in.
	"pitch" "-10"           // The player's view.
	"yaw" "33"
	"play_time" "754.2"     // Seconds played, for the lists.
	"mods" { "unofficial_patch" "" ... }   // The mods played, in load order, with their versions; absent before 2026-12-24.
	"G" { "Story_State" "7" ... "morgue" "{}" }
	"mod_data" { "<mod>" { ... } ... }   // What the mods' own scripts keep; absent if there is nothing.
	"maps" { "<map>" { <world> } ... }   // Every map visited, in the order first visited.
}
```

**G** holds the scripts' global variables as Python literals: each variable whose `repr()` evaluates back to an equal value (numbers, strings, and lists, tuples and dictionaries of them; the shipped scripts store nothing else), and the morgue. Loading empties `G` and sets each one.

**mod_data** holds a block for each mod whose [script](../MODS.md#events) keeps something: the mod's `version`, `data` (an `entry` for each of its dictionary, the literal `(key, value)`), and a `timer` block for each call that waits (`in` seconds of play, `function`, `arguments`: a tuple's literal). A block of a mod that is not played, or whose script cannot be read, is written back as it was.

**A world** holds its clock (`time`), `next_order` (the event queue's tie-breaker), `new_game`, the wetness's fade (`wetness`: `from`, `target`, `since`), the 64 light styles on or off (`styles`), the area portals (`portals`), the touch triggers the player stands in (`touched`, entity ids), the queued inputs and statements (`events`: `input` or `script` blocks with their time, order, target, input or statement, parameter, activator and caller), and `entities`.

**NPCs** (`npcs`) are the sheets of the NPCs the game has looked at (fought, hurt, killed: `World::character` makes one on demand), blocks keyed by entity id with the same fields as the player's `character`; so the dead stay dead. What mods' [rules for groups](../MODS.md#group-rules) gave one is in its `by_rules` block, by stat (none without such mods): a stat still at that value follows the rules when they change or go. Where a body lies is its entity's `motion`; the ragdoll's pose is not kept (a loaded body falls limp again where it is). A model entity keeps the sequence it plays (`animation`), a switch whether it is on, locked or turning, an ornament its wearer. An NPC's entity also keeps its `patrol` and the scripted sequence that has it (`script`, `script_state`); the script's entity keeps its NPC, what waits behind it, its start time and its count of NPCs on their way, and whether it holds its NPC oblivious (`oblivious`: held so again once the rest is loaded, `Entity::loaded`; the NPC's own count is not kept, nor the squads' cuts: [squads.md](../scripting/squads.md#entities-and-script)) ([scripted_sequences.md](../scripting/scripted_sequences.md)). An unseen camera keeps whether it has the player for its enemy (`enemy`) and when it last saw them (`seen_at`) ([cameras.md](../scripting/cameras.md#its-enemy)). A security camera keeps its round: `state`, `state_timer`, `look_timer`, its own next think (`next_think_own`), `enabled`, `spotted`, its angles (`angles_now`, `final_angles`, a `turn` under way), its `sound`, its sequence (`sequence`, `sequence_loops`, `cycle`, `playback`, `anim_time`, `prev_anim_time`, `sequence_finished`), `health`, `takes_damage`, and a break under way (`breaker`, `break_at`) ([cameras.md](../scripting/cameras.md#the-security-cameras)). A ghoul croucher keeps a `croucher` block: `disturbed`, `exited`, its pose (`unaware`), its next touch burn (`next_touch_burn`), and its fire (`fire_made`, `fire`: an entity made while playing) ([ghoul_crouchers.md](../scripting/ghoul_crouchers.md#saves)). A model's `animation` held where it stopped keeps when (`held`). A scene under way is kept too: the world's `controller` (the player's controller NPC, itself an entity made while playing) and `camera` (the tracks in each role, since when, and a restore under way), and on each playing `camera_track` when it started and how many of its outputs have fired ([camera_tracks.md](../scripting/camera_tracks.md)).

**Entities** are blocks keyed by entity id, which is the entity's place in the world's table: map entities come first, in the map's order, then those created while playing (scripts' `CreateEntityNoSpawn`, the player), and removed ones stay in the table, so ids never move. A map entity is written only if it has something to say; a created one always, with `created` (the keyvalues it was made from) or `player`. Every entity can write:

| Field | |
|---|---|
| `hidden` | when it differs from how the world made it (`StartHidden`, a sprite's start-on flag) |
| `removed`, `unspawned` | killed; created and not yet spawned |
| `skin` | when it differs from the map's |
| `motion` | how far it has moved from its map pose (a 3×3 rotation and a translation) |
| `next_think` | the world time it next thinks at |
| `keyvalues` | all of them, once a script or AddOutput changed one |
| `outputs` | all its connections, once AddOutput added one or one used up a fire count |

and classes add theirs: `logic_relay` enabled; `logic_timer` enabled, refire time, random bounds, high/low; doors their position (0 closed, 1 open; one that starts open has its two places swapped, and says so: `swapped`), target, lock and opener, `func_door_rotating` the way it swings; `func_rotating` speed and angle; triggers enabled, `trigger_multiple` its next firing; buttons locked, pressed and presser; containers what they hold (`items`) and whether they broke (`broken`; their health and damaged model are keyvalues). The player writes where its feet are, its velocity, whether it is on the ground or crouched, and its `character`: every stat's base and current value, money, the experience hundredths waiting, quests, items, ammunition, the awards paid, what the hands hold (`hands`: the weapon in hand, the last one, the melee weapon chosen, and what the claws took the place of; absent before 2026-12-25), the selected discipline, the trait effects in force and each active discipline's seconds left.

## Loading

`load_game` builds the map the player is in again and starts it as a loaded game (`World::start(false)`, the scripts bound to it and its level script imported), then lays the saved state over it: the entities created while playing are created again in order (the player among them), what starting queued is dropped for the saved queue, and each entity takes its state. Then `G` is restored and the current map is restored as a loaded game, not a level change, as `vampire.dll`'s `LevelInit` (`0x1011a86d`) has it: each entity's restore hook (vtable `0x208`) is told which. A `logic_auto` fires `OnMapLoad` again only with spawnflag 2 (`0x10130d40`), and a `prop_switch` keeps its saved state rather than its `reset_state` (`0x1020e100`). Until 2026-12-08 OpenBL fired every `OnMapLoad` on a load, so the tutorial's `logic_auto` sent `Jack,WillTalk,0` and Jack never spoke again after a reload. A save made in the middle of a conversation is not supported (the conversation is not saved).

**The other maps wait** as the save has them (`Session::Map::asleep`), and each is built the same way when a level change first enters it (`Session::wake`); `G` is kept as it is by then, whatever the map's start runs. A game saved meanwhile writes their state back unchanged. Until 2027-01-01 (the owner's report: loads grew longer as a game went on) a load built every map visited, about 0.1 s each: a save with 17 maps loads in 1.4 s where it took 3.1 s. A save that names a map the game has not is still refused as it loads. Test: "OpenBL saves: a game saved in one map and loaded, with the map left before" in `tests/test_session.cpp`.

### Maps that changed

A save knows a map's entities by their places in its list, and a mod's [map patch](../MODS.md#maps) can add to that list, as can a mod installed or removed between saving and loading. So that every state still finds its entity:

- Each saved map keeps `map_base`, how many entities the map had of its own, and `added`: the place of each entity a mod had added, by its name (`<mod id>/<name>`).
- On loading, before the map is built, its list is arranged as the save had it (`World::arrange_for_save`): the map's own entities first, then each mod's entity at the place the save gives it, with an empty place where the mod no longer has it. The places of the entities created while playing (the player, what scripts made) are kept empty for them. A mod's entities that are new since the save come after all these, and start as the map has them.
- An entity removed by a mod since the save is an empty place, and its saved state is dropped.

Before 2026-12-25 the entities created while playing were created again only if their places were past the map's list, so a save loaded with a longer list (a mod's new entity) lost the player. *OpenBL's*; the original's saves hold whole entities and have no such case. Test: `tests/test_map_patches.cpp`.

Not saved yet: the level scripts' own module variables (the shipped scripts keep their state in `G`), the random numbers' state (a random `logic_timer` draws new waits after loading), anything that only exists while a conversation, barter or menu is open.

<a id="autosaves"></a>
## Autosaves

The original saves the game by itself **as the player arrives on a map**: `LevelInit` sends the engine's `autosave` command when the map is loaded with an old level to come from (`vampire.dll` `0x1011a94f`), the first visit as any later one, but not for a game loaded or begun. The two [`trigger_autosave`](../scripting/triggers.md#autosaves-trigger_autosave) send it too, and mods' scripts can. The command (`engine.dll` `0x20099010`) then

- does nothing with `autosave_on` 0 (1 by default);
- does nothing until `autosave_time_delay` seconds (300) have passed since the last save of any kind, the player's own too (`0x20099071`; the time goes on through maps and loaded games): going in and out of a house does not save each time. There is no clock that saves on its own, however long the player stays on a map;
- waits while the game cannot be saved (below), and is then tried anew, the five minutes too (`0x20095420`);
- keeps the nine before: `autosave.sav` becomes `autosave01.sav`, that one `02`, up to `09` (`0x200956e0`).

OpenBL does the same with `autosave.oblsave` (`Session::change_level` asks, `game::AutosaveClock`, `game::roll_saves`). Until 2026-12-31 (the owner's report) only the triggers' two were written, over the one before and at any time. The quick save (`quick.oblsave`, F9 or the console's `save quick`) keeps its nine the same way, `quick01` to `quick09`, in the load menu with the rest; F12 loads the newest. (Until later that day OpenBL kept one.) A save that is refused moves none. Code: `write_save` in `src/app/main.cpp`. Tests: "Saves: autosaves, none soon after another save" and "Level changes: a session walks out of the White Cloud and back" in `tests/test_session.cpp`.

## When it cannot be saved

Some of what the player is in, a save does not keep: a grapple, a conversation, a window. The original does not save during those (none of its grapple's fields is in `vampire.dll`'s save tables), and since 2026-12-28 neither does OpenBL. Each frame the player answers why the game cannot be saved now (`0x10174f80`) and the engine is told (`0x101755ee`; kept by its save object, `engine.dll` `0x20095420`). In the order it asks:

| Reason | The player | In OpenBL | The line (`infobartypes.txt`, `Infobar_Strings`) |
|---|---|---|---|
| 2 | talks with someone (`+0xfe8`) | a conversation | "Cannot Save in Dialog" (`NoSave_Dialog`, 66) |
| 3 | is in a grapple (`m_GrappleRole`, `m_GrapplePartner`) | a feed, from the hold until its release has played out; a stealth kill; a zombie's grab | "Cannot Save while Grappling" (`NoSave_Grappling`, 67) |
| 4 | uses something (`+0x1040`) | a lock being picked, a computer or keypad, a sign being read, a bomb being planted, a dance | "Cannot Save while using" (`NoSave_Using`, 68) |
| 7 | is driven by a controller of class 3 (`0x10175180`) | a frenzy | "Cannot save while frenzying" (`NoSave_Cutscene`, 70) |
| 6 | has the view given to a camera (`+0x19c0`, `+0x19cc`, `0x1017cf90`), or is driven by any other controller (`+0x1db0`) | a `camera_track`, a `camera_cinematic`, a scene of the player's puppet (`npc_VPlayerController`, [scripted_sequences.md](../scripting/scripted_sequences.md#the-players-puppet)) | "Cannot save while in cutscene" (`NoSave_Cutscene`, 71) |
| 1 | is in a barter or loot window (`+0x1eb8`), or changes level (the game rules' `+0x4ac`) | a shop, a loot window | "Cannot save game at this time" (`Cannot_Save_Game`, 55) |
| 5 | is dead | dead | "Cannot save while dead (only undead)" (`NoSave_Dead`, 69) |

What can be in use is what answers the player's use with a begin of its own (its virtual `0x80`): the locks, `CBaseTerminal` and the keypad, `CPropSign`, `CGameSign`, `CTriggerBombSite`, `CTriggerElectricBugaloo`, and a `CFuncMonitor`. *Fixed:* the shipped lines of the frenzy and the cutscene are the wrong way round ([ORIGINAL_ISSUES.md](../ORIGINAL_ISSUES.md)). Not counted by OpenBL: the change into or out of the war form, whose double (`npc_VWolfMorph`) is a controller in the original; a save has the form without the change.

While there is a reason, `save` (F9's too) writes nothing and shows its line at the top left (`0x200957f0`), in a conversation too; in a shop or loot window, which covers it, once the window is closed; and the menu has no Save Game ([UI.md](../UI.md#main-menu)). A save that is written shows `Game_Saved`, "Game Saved" (`0x20098f55`); until 2026-12-28 OpenBL's own line for it never showed. The original's "Game Saving..." before it is not shown: OpenBL's is written at once. An autosave asked for meanwhile waits, and is written once there is none (`0x20099184`, `0x20095420`).

Code: `game::save_refusal` in `openbl/game/saves.hpp`, asked by the program's `write_save` and `can_save`. The mod editor's changes, which are taken through a save, wait too. *OpenBL's:* the quick load key does nothing in a conversation. Read in both DLLs, not seen running. Test: "Saves: why the game cannot be saved" in `tests/test_session.cpp`.

The save menu ([UI.md](../UI.md#save-game)) writes `Vampire-NNN.oblsave` files, and the load menu lists them with the original's saves. A save also keeps the game's play time (`play_time`, seconds), which the lists show. The program writes `save/quick.oblsave` in OpenBL's user folder (`%APPDATA%/OpenBL/OpenBL` on Windows; `--user-dir` changes it) on **F9** and loads it on **F12**, the original's quick save and quick load keys (`cfg/default.cfg`); `--load` takes either kind of save, and `--save PATH` writes one when a `--screenshot` run ends.
