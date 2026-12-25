# The mod editor

`VTMBModEditor` makes and changes [mods](MODS.md) without writing patches by hand. It is a program of its own, beside the game's (`VTMBRemastered`), and is OpenBL's: the original has none. It finds the game as the game's program does, and keeps your mods where the game looks for them (`mods` in your user folder).

It does tables, scripts and playing the mod for now. Templates for new clans, disciplines and the rest, dialogue, previews and maps are on the [roadmap](ROADMAP.md).

## Making a mod

*New mod...* asks for a name and an id. Saves know the mod by its id, so it should not change later. *Build on it...*, beside a mod in the game's folder, makes one that needs that mod and starts from its files.

Mods in the game's own folder are never written to: *Look inside* opens one to read only.

## Tables

The files on the left are all the tables, dialogues and scripts the mod has or could change. Amber ones are changed by the mod, green ones are its own.

A table is a tree. Beside each value is the one without the mod. Amber entries are changed, green ones new, and red ones removed, with *Put back* beside them. The search opens every block that holds what it finds; *Only what the mod changes* hides the rest. A right click on an entry adds, copies, renames, moves or removes it, or makes it *As without the mod*. A long value has a larger field behind *...*.

Undo and Redo go back through the edits, also past a save.

## What is saved

Only the changes, as a [patch](MODS.md#patches), so that the mod still fits other mods that change the same table. A table put back as it was leaves no file. A whole file is written if:

- the mod already has its own whole copy;
- there is no such file without the mod;
- no patch can say the change; the editor then tells why.

Saving writes a patch anew, so comments written in it by hand are lost; the editor says so when it opens one.

## Scripts

The game's script is on the left, the mod's addition on the right. The addition runs right after the game's script, so a function of the same name takes the place of the game's ([Scripts](MODS.md#scripts)).

## Problems

The mod is [checked](MODS.md#checking-a-mod) when it opens and after each save. A click on a problem opens its file.

## Playing

*Play...* (F5) saves everything and starts the game with this mod, at the main menu or in a map as a character of the clan chosen. A game that is already running does not take changes; start it again.

## Keys

| Key | |
|---|---|
| Ctrl+S | saves the file shown |
| Ctrl+Z, Ctrl+Y | undo and redo in a table |
| F5 | Play |

## Options

| Option | |
|---|---|
| `--game DIR` | the game's folder |
| `--user-dir DIR` | where mods are kept, in place of the user folder |
| `--mod ID` | opens this mod |
| `--open PATH` | with `--mod`, opens this file, as `vdata/system/stats.txt` |
| `--size WxH` | the window's size |
| `--validation` | Vulkan's checks |
| `--script FILE` | plays clicks and keys from a file and quits, for tests: `move X Y`, `click X Y`, `rclick X Y`, `dclick X Y`, `wheel X Y N`, `type TEXT`, `key NAME`, `wait FRAMES`, `snap FILE.png` |

## Code

`src/editor` is the program: `editor.cpp` the windows, `table_view.cpp` the table, `imgui_renderer.cpp` Dear ImGui drawn through the RHI (`shaders/imgui.hlsl`). What it does to a mod's files is in `src/modding` (`project.hpp`), which has no window and is tested in `tests/test_modding.cpp`.
