# The mod editor

`VTMBModEditor` makes and changes [mods](MODS.md) without writing patches by hand. It is a program of its own, beside the game's (`VTMBRemastered`), and is OpenBL's: the original has none. It finds the game as the game's program does, and keeps your mods where the game looks for them (`mods` in your user folder).

It does tables, dialogues, scripts, new things from templates, previews, playing the mod and packing it to share for now. Maps are on the [roadmap](ROADMAP.md).

## Making a mod

*New mod...* asks for a name and an id. Saves know the mod by its id, so it should not change later. *Build on it...*, beside a mod in the game's folder, makes one that needs that mod and starts from its files.

Mods in the game's own folder are never written to: *Look inside* opens one to read only.

## Tables

The files on the left are the tables, dialogues and scripts the mod has or could change; the list above them shows [other kinds](#previews). Amber ones are changed by the mod, green ones are its own.

A table is a tree. Beside each value is the one without the mod. Amber entries are changed, green ones new, and red ones removed, with *Put back* beside them. The search opens every block that holds what it finds; *Only what the mod changes* hides the rest. A right click on an entry adds, copies, renames, moves or removes it, or makes it *As without the mod*. If the value names a model, picture, effect or sound, *Open* shows that file. A long value has a larger field behind *...*.

Undo and Redo go back through the edits, also past a save.

## Dialogue

On the left is the conversation as a tree: where it starts and on what conditions, then each line of the NPC's, the replies to it, and the lines they lead to. A line can turn up in several places, and a conversation that goes round can be opened round and round. *All that the NPC says* lists every line, also those only a script starts. Colours are as in a table; the NPC's lines are blue.

On the right is the line chosen:

- **The NPC's line:** what it says, also to a woman or a Malkavian, the scripts it runs, its replies, and what leads to it. *Listen* plays its recording. Without one, the editor says where the MP3 would be; the game shows such a line silently until the player goes on.
- **A reply:** its text, the condition it is offered on, what choosing it runs, and where it leads: to a line, a new one, or the end. One can also lead on or end by itself, if no reply is offered.
- **A starting condition:** the conversation begins at the first that holds, so their order counts. *Up* and *Down* change it, as they do the replies'.

How the game reads a dialogue ([formats/dialogue.md](formats/dialogue.md)) sets some limits:

- A line's replies are those with the numbers behind it, up to the NPC's next line. The editor numbers them, and says so if there is no number left, as behind about one in eight of the game's lines. The NPC's own lines keep their numbers, as their recordings are named by them.
- Only the first four replies whose conditions hold are offered.
- Removing a line of the NPC's removes its replies.
- Braces in a text become round brackets, as they end a field.

*New*, *Table, dialogue or script...* makes a new one, `dlg/<name>.dlg`. An NPC says it if the map gives it as the NPC's `dialogname`.

## New things

*New* in the menu makes something whole and ready to play. A dialog asks for what matters and starts the rest from something the game or the mod has. Everything it touches is written at once, or nothing if something is wrong. The tables then open at the new entries, to be changed like the rest, and the line below says how scripts use them.

| | Starts from | What it makes |
|---|---|---|
| Discipline | on oneself: the look and sound of one of the game's; at others: a power of the game's for each level | the stat, its powers or effects, the picture in the HUD's orb, and the first dot for the clans chosen ([more](MODS.md#a-new-discipline)) |
| Clan | another clan's bodies, starting equipment and so on | its template with three disciplines and the order of its attributes and abilities, its bonus and penalty, how it buys by itself, and the questions of character creation that lead to it ([more](MODS.md#a-new-clan)) |
| History | | the history, for some clans or all, with what it changes |
| Feat | up to four stats | the feat, on the character sheet if wanted ([more](MODS.md#a-new-feat)) |
| Item | any item: its model, pictures, sounds and figures | the item, in a vendor's stock if wanted ([more](MODS.md#a-new-item)) |
| Quest | | the quest and its states, with experience and money ([more](MODS.md#a-new-quest)) |

- **The id** is the name in the tables, scripts and saves. The dialog suggests one that begins with the mod's, so that no other mod has it. It should not change later.
- **Histories** are off in the game (`vchar_edit_histories`). The dialog can turn them on in the mod's `cfg/autoexec.cfg`. That file takes the place of the one below it, so it starts as a copy of it.
- **Undo** does not take a new thing back; remove its entries in the tables.
- A template puts nothing in the maps or the dialogue: a quest is set, and an item other than a vendor's given, by a script or a line of dialogue.

*Table, dialogue or script...* makes an empty file, or one that adds to the game's.

## Previews

Choose *Models*, *Materials*, *Textures*, *Particles* or *Sounds* above the list of files. They are shown as the game's own renderer has them, but not changed here: make them with other programs, put them in the mod's folder, then *Mod*, *Read its files again* (F6). Beside each file's name is the archive it comes from, and links lead to the files it uses. Red ones are missing; some of the game's are.

- **Models:** drag to turn the view, drag with the right button to move it, and use the wheel to come nearer. On the right are the skins and parts it can wear, its materials, and its movements, also those it takes from other models. A movement that ends begins again. Some are only added over others in the game, and look odd alone. The light comes from behind you, not from a map.
- **Materials:** the main picture, moved and coloured as the material says, and the text. Bumps, shine and light show on a model.
- **Textures:** each size, frame and side, by colour, see-through, or the alpha alone. The wheel makes it larger.
- **Particles:** the effect alone in an empty space, with its text. *Over and over* starts it again once nothing is left of it. An effect that only bends what is behind it shows against the floor's lines.
- **Sounds:** the length, the shape and *Listen*. A few of the game's files are empty.

The floor's lines are 16 units apart at most distances; a person is about 72 units tall.

## What is saved

Only the changes, as a [patch](MODS.md#patches), so that the mod still fits other mods that change the same table. A table put back as it was leaves no file. A whole file is written if:

- the mod already has its own whole copy;
- there is no such file without the mod;
- no patch can say the change; the editor then tells why.

Saving writes a patch anew, so comments written in it by hand are lost; the editor says so when it opens one.

## Scripts

The game's script is on the left, the mod's addition on the right. The addition runs right after the game's script, so a function of the same name takes the place of the game's ([Scripts](MODS.md#scripts)).

## Problems

The mod is [checked](MODS.md#checking-a-mod) when it opens and after each save. A click on a problem opens its file, and in a dialogue its line, which shows it too.

## Playing

*Play...* (F5) saves everything and starts the game with this mod, at the main menu or in a map as a character of the clan chosen, one of the mod's own too.

*Update the game* (F7) saves everything and has a game started with *Play* take the changes while it runs. The line at the bottom says what it answers. Changed dialogue is there for the next conversation, without a pause. For anything else the game saves itself, reads the mod anew and goes on from that save in the same window; it waits for a conversation or a scene to end first. How: [MODS.md](MODS.md#changes-while-playing).

## Sharing

*Mod*, *Pack it to share...* saves everything, asks for the name, version, author and description others will see, and packs the mod into one `.zip` in `packed` in your user folder, named by its id and version. It says what it left out, such as copies of the game's own files, and which mods its players need too. *Show it* opens the folder. How others install it: [MODS.md](MODS.md#sharing-a-mod).

## Keys

| Key | |
|---|---|
| Ctrl+S | saves the file shown |
| Ctrl+Z, Ctrl+Y | undo and redo in a table or a dialogue |
| F5 | Play |
| F7 | saves everything and updates the running game |
| F6 | reads the mod's files again |

## Options

| Option | |
|---|---|
| `--game DIR` | the game's folder |
| `--user-dir DIR` | where mods are kept, in place of the user folder |
| `--mod ID` | opens this mod |
| `--open PATH` | with `--mod`, opens this file, as `vdata/system/stats.txt` |
| `--size WxH` | the window's size |
| `--validation` | Vulkan's checks |
| `--script FILE` | plays clicks and keys from a file and quits, for tests: `move X Y`, `click X Y`, `rclick X Y`, `dclick X Y`, `wheel X Y N`, `drag X Y TO_X TO_Y`, `open PATH`, `type TEXT`, `key NAME`, `wait FRAMES`, `snap FILE.png` |

## Code

`src/editor` is the program: `editor.cpp` the windows, `table_view.cpp` the table, `dialogue_view.cpp` the dialogue, `voice_player.cpp` the sounds, `preview.cpp` the previews, `new_things.cpp` the dialogs of *New*, `imgui_renderer.cpp` Dear ImGui drawn through the RHI (`shaders/imgui.hlsl`). What it does to a mod's files is in `src/modding` (`project.hpp`, `dialogue.hpp`, `templates.hpp`), which has no window and is tested in `tests/test_modding.cpp`.
