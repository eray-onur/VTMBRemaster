# The mod editor

`VTMBModEditor` makes and changes [mods](MODS.md) without writing patches by hand. It is a program of its own, beside the game's (`VTMBRemastered`), and is OpenBL's: the original has none. It finds the game as the game's program does, and keeps your mods where the game looks for them (`mods` in your user folder).

It does tables, dialogues, scripts, the entities of maps, new things from templates, previews, playing the mod and packing it to share for now. A map's walls, floors and lighting are on the [roadmap](ROADMAP.md).

## Making a mod

*New mod...* asks for a name and an id. Saves know the mod by its id, so it should not change later. *Build on it...*, beside one of those, makes one that needs that mod and starts from its files.

Mods made for the original game ([legacy](MODS.md#kinds)), wherever they are, and any in the game's own folder are never written to: *Look inside* opens one to read only.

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

## Maps

Choose *Maps* above the list of files and open one. It is drawn as the game draws it, by the game's own renderer, with its sky. On the left are its entities, on the right the keys of the one chosen. What is saved is the mod's [patch of the map](MODS.md#maps): the entities and static props it changes, removes and adds, not a copy of the map.

**Looking round.** Hold the right button in the view to look round; with it held, W A S D move, Q and E go down and up, and Shift makes it faster. The wheel moves ahead, the middle button sideways. Double click an entity in the list to go to it. *Show* chooses the kinds of entity shown and picked, how far away markers are drawn, and *Fully lit* for dark places. Triggers are off at first.

**What is shown.** Models and brush entities are drawn as they are. Entities without a shape (lights, sounds, logic, nodes) have a small square, coloured by kind and left out behind walls; triggers have a box of lines. Characters stand in their models' first pose. Entities that start hidden in the game are shown. The 3D skybox, sprites, particles, ropes and fog are not drawn.

**Choosing.** Click an entity in the view or in the list. Another click at the same place chooses the one behind. The one chosen has a yellow box, and pink lines lead to the entities its outputs name.

**Moving.** Drag one of the three arrows to move it along that axis, or the square to move it over the floor. It stops at the steps of *Grid*. *Place* and *Angles* on the right take numbers and can be dragged; *Onto the floor* stands it on what is under it. A right click in the view offers *Put the chosen one here*.

**Changing.** Each key has its value beside it. A key the mod changed is amber, and says the game's value when pointed at; one it removed is listed in red. The world's `skyname` offers the skies there are. Outputs are listed apart, each as whom it tells, what, with what value, after how many seconds, how often and a script.

**Adding and removing.** *New entity...* and the right click's *New entity here...* ask for a class. One the map has already is made like the first of them, without its name and outputs; any other class starts with its class and place alone. *Copy* and *A copy of the chosen one here* make another like the one chosen. A brush entity cannot be copied: its shape is part of the map as it was built. *Remove* takes an entity out; it stays in the list in red, and *Bring it back* undoes that. *As in the game* undoes all the mod does to one.

**New entities' names.** Each new entity has a name in the patch, made from its class (`prop_dynamic_1`). [Saves know it by that name](formats/openbl_saves.md#maps-that-changed), so it is kept when the map is saved again, and the name of one removed is not given to another. It can be changed, best before the mod is played.

**Nodes.** *Node links* draws the map's node graph: blue links a person walks, orange ones are jumped, grey ones are other creatures'. When the mod adds, moves or removes nodes, the game [makes the graph again](MODS.md#maps) as it loads the map; *Make the graph* shows that graph here and counts what changed.

**Static props**, the models built into the map (pillars, lamps, furniture), are in the list too, as `static` and their model's name, and are chosen, moved, turned, copied and removed as entities are. Each has a fixed set of keys: its model and skin, whether anything meets it (`solid`), whether it shades light, the distances it fades between, and, with *Light it from another place*, where its light is taken. *New entity...* with the class `prop_static` makes one like the map's first; type another model into its `model`. They are saved apart from the entities, as the mod's [patch of the map's static props](MODS.md#static-props), and the game builds them into the map as it reads it. Where the mod changes solid ones, *Make the graph* shows the node graph the game will make: links through the changed places are walked again, and *no longer walked* counts those that went. One whose shadow was baked into the walls and floors leaves it behind when moved.

**A map of the mod's own**, whole in its folder, is changed in the file itself: its entities and static props are written into it.

Not done here yet: walls, floors, lighting and new maps; turning with a handle; choosing several at once; a list of every class the game knows and of each class's keys; a list of the models to choose from.

## Previews

Choose *Models*, *Materials*, *Textures*, *Particles* or *Sounds* above the list of files. They are shown as the game's own renderer has them, but not changed here: make them with other programs, put them in the mod's folder, then *Mod*, *Read its files again* (F6). Beside each file's name is the archive it comes from, and links lead to the files it uses. Red ones are missing; some of the game's are.

- **Models:** drag to turn the view, drag with the right button to move it, and use the wheel to come nearer. On the right are the skins and parts it can wear, its materials, and its movements, also those it takes from other models. A movement that ends begins again. Some are only added over others in the game, and look odd alone. The light comes from behind you, not from a map.
- **Materials:** the main picture, moved and coloured as the material says, and the text. Bumps, shine and light show on a model.
- **Textures:** each size, frame and side, by colour, see-through, or the alpha alone. The wheel makes it larger.
- **Particles:** the effect alone in an empty space, with its text. *Over and over* starts it again once nothing is left of it. An effect that only bends what is behind it shows against the floor's lines.
- **Sounds:** the length, the shape and *Listen*. A few of the game's files are empty.

The floor's lines are 16 units apart at most distances; a person is about 72 units tall.

## What is saved

Only the changes, as a [patch](MODS.md#patches), so that the mod still fits other mods that change the same table or map. A table put back as it was leaves no file. A whole file is written if:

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
| Ctrl+Z, Ctrl+Y | undo and redo in a table, a dialogue or a map |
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

`src/editor` is the program: `editor.cpp` the windows, `table_view.cpp` the table, `dialogue_view.cpp` the dialogue, `voice_player.cpp` the sounds, `map_view.cpp` the maps, `preview.cpp` the previews, `new_things.cpp` the dialogs of *New*, `imgui_renderer.cpp` Dear ImGui drawn through the RHI (`shaders/imgui.hlsl`). What it does to a mod's files is in `src/modding` (`project.hpp`, `dialogue.hpp`, `map_edit.hpp`, `templates.hpp`), which has no window and is tested in `tests/test_modding.cpp` and `tests/test_map_edit.cpp`.
