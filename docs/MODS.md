# Mods

How to install, order and make mods for OpenBL. How the original and the community's mod loader mount a mod folder, and what OpenBL does alike, is in [formats/vpk.md](formats/vpk.md#mod-folders). Code: `openbl/vfs/mods.hpp`, `openbl/vfs/game_filesystem.hpp`.

The game without mods is the default; a mod is only ever loaded when asked for.

[The mod editor](MOD_EDITOR.md) makes tables and scripts for a mod without writing patches by hand; this page is how mods work and what they can hold.

<a id="kinds"></a>
## Legacy mods and OpenBL mods

Every mod is one of two kinds, and the menu shows which:

- <a id="legacy"></a>**Legacy:** made for the original game. Any mod without a [manifest](#the-manifest) counts as one: the Unofficial Patch, Clan Quest Mod, The Final Nights, Antitribu, the two Preludes. So does a mod whose manifest says `"made_for" "original"`, for an author who wants to give an old mod a name, a version or needs.
- **OpenBL:** made for this program. It has a manifest that does not say so.

| | Legacy | OpenBL |
| --- | --- | --- |
| In the menu's order | first | after them |
| Files | as the original and the community's loader mount them | the same, and [patches](#patches) |
| Its dlls | not run; the menu says so | none: the [check](#checking-a-mod) calls one an error |
| [The folder played](#folder-played) | the last legacy mod's | never, if a legacy mod is played |
| [The mod editor](MOD_EDITOR.md) | shows it, never writes to it; a new mod can be built on it | changes it |

**Names.** The six above are listed by their own names and authors, with the version their readmes tell. OpenBL knows them by the folder's name and a file only that mod has; any other goes by its folder's name. The readme's version is shown and nothing more: saves and other mods' `needs` do not go by it. Nothing is written to a mod's folder.

**Two big ones together.** If two legacy mods both bring 50 or more tables, scripts and dialogues of the same names that differ, the menu and the console say that the lower one wins. They can still be played, and nothing is said if the lower one needs or follows the other. Only loose files are counted, and those of one size are taken for the same.

Code: `vfs::ModKind`, `ModInfo::legacy`, `src/vfs/legacy_mods.cpp`.

## Playing

A mod is a folder laid out like `Vampire` (`vdata/`, `python/`, `maps/`, packs, ...). Put it in either place:

- `mods/` in OpenBL's user folder (on Windows `%APPDATA%\OpenBL\OpenBL\mods`), which leaves the game's folder alone;
- beside `Vampire` in the game's folder, where mods for the original go.

```sh
VTMBRemastered --mod Unofficial_Patch                          # one mod
VTMBRemastered --mod unofficial_patch --mod example.clan       # two, the last on top
VTMBRemastered --mod-set "My game" --mod a --mod b             # makes the set "My game" of them, or changes it
VTMBRemastered --mod-set "My game"                             # plays it
```

<a id="menu"></a>**From the menu.** The main menu's Mods button lists the mods in both places, the [legacy](#kinds) ones under a heading of their own and above OpenBL's: tick the mods, put them in order within their kind, name the set if it is to have a name, and click Play. The game changes to them in the same window, in a few seconds: it closes everything but the window and the renderer's device, mounts the mods, and loads its rules, scripts, interface, settings and saves anew, as at a start. It plays the same ones at every plain start until the menu says otherwise. If they cannot be loaded, it says why and goes back to the mods before. From a game under way, go to the main menu first. Play with nothing ticked, or `--no-mods` for one run, is the game alone. If mods end the program before its menu shows, the next plain start leaves them out. Code: `vfs::ModList`, `ui::ModsDialog`, `Run` and `main` in `src/app/main.cpp`.

`--mod` takes a mod's id, its folder's name (either case) or a full path.

<a id="game-folder"></a>**The game's folder.** Mods beside the game are those of the install played. If Bloodlines is installed once, the program finds it by itself. If it is installed more than once, or cannot be found, the first start asks which folder to use, and keeps the answer in `gamedir.txt` in the user folder. Game folder... in the mod menu changes it at any time, in the same window, and plays the same mods if the other install has them. The order: `--game FOLDER` (for one run), the folder chosen, `OPENBL_GAME_DIR`, the program's own folder or the one above it, then the installs Steam and GOG know of. Code: `find_game` in `src/app/main.cpp`, `vfs::read_game_dir`, `platform::game_install_candidates`.

**Sets.** Each set of mods has saves and settings of its own, in `modsets/<name>/` in the user folder, with its list of mods in `set.txt`. Without `--mod-set`, the same mods in the same order share a folder named after them (`+a+b`). A set starts with the settings of the game without mods. To add a mod to a game under way, name the set: its saves stay with it. Screenshots all go to the user folder's `screenshots/`.

**Files scripts write** also go to the set's folder, in `files/`; the game's and the mods' own files are never changed. What a script can see is in [scripting/README.md](scripting/README.md#files). The console commands and aliases mods use are in [UI.md](UI.md#the-games-commands).

**Saves** record the mods they were made with ([formats/openbl_saves.md](formats/openbl_saves.md)). Loading one with other mods works as far as it can, and the console says what differs. The load menu shows the set's own saves, as the save menu does, and those the original left in the folder played. Saves from before the sets do not say their mods; they are all in the user folder's `save/`, so a game without mods shows them. To load one with mods, copy it to the set's `save/`.

<a id="folder-played"></a>**The folder played** is the last [legacy](#kinds) mod: scripts know its name (`sys.moddir`), and its settings and saves count. An add-on with a [manifest](#the-manifest) played over it does not take its place. If there is no legacy mod, it is the last one. Code: `GameFileSystem::played_dir`.

## Changes while playing

A game started with `--take-changes FILE`, as [the mod editor's](MOD_EDITOR.md#playing) *Play* starts it, takes what changes in its mods' folders while it runs. The console's `mods_reload` does the same in any game, for changes made with other programs.

- **Dialogue and its recordings** (`dlg/`, `sound/character/dlg/`), if nothing else changed, are swapped in at once. A conversation reads its file as it starts, so one under way goes on as it was.
- **Anything else** (tables, scripts, models, ...) is held in many places. The game writes `changes.oblsave` in the mod set's folder, closes everything but the window and the renderer's device, mounts the mods anew and loads that save. At the main menu it goes back to the menu.
- **It waits** while the player talks, watches a scene, uses a computer, creates a character or is dead.
- **It tries the files first:** if the mods cannot be mounted or the rules cannot be read, the game goes on without the changes and says why.
- **From a save, not from nothing:** what a map or a script had already done stays done. A change to how a map starts shows in a map not yet visited. A [map's](#maps) new entities are there at once, and the ones removed are gone; an entity the save already holds takes its saved state over the change (where it is, whether it is open), so not every changed key shows before a new game.

The editor writes a new number in FILE for each question, and the game its answer in `FILE.answer`. Code: `vfs::ChangeLine`, `vfs::changed_files`, `GameFileSystem::set_fresh`, `take_changes` in `src/app/main.cpp`.

## Load order

The mods load in the order asked, and the last one wins. A mod's manifest can change that:

- what it **needs** loads before it, and is added if it was not asked for;
- what it comes **after** loads before it, if it is played at all.

**Legacy mods go first.** They bring whole files, and a [patch](#patches) of a mod below the one that brings the file whole is lost: Clan Quest Mod brings 553 table files, and every patch of one of them by a mod above it does nothing. The menu keeps legacy mods first. The command line and sets made before take the order given; then the console and the menu say how many of a mod's changes are lost, and to which mod. A set without a name that was played in another order is a set of its own, so its saves stay with it, and the menu says which it is.

A mod that is missing, too old, in conflict with another, or in a circle stops the game from starting, with the reason. `openbl-cli` tells the rest:

```sh
openbl-cli mods list                                  # the mods installed
OPENBL_MODS="a;b" openbl-cli mods order               # the order they load in
OPENBL_MODS="a;b" openbl-cli mods conflicts           # what both change, whose is used, and patches that fail
```

Files replace whole files. Where two mods bring different versions of one, what the lower one changed in it is lost, even if they changed different entries; `mods conflicts` lists these. A file replaced by a mod that needs or follows the other is only counted, as it is meant. For the game's tables, scripts and dialogue, a [patch](#patches) avoids this.

## Patches

A mod can change parts of a table, a script or a dialogue instead of bringing its own copy: the patch for `<path>` is `patches/<path>` in the mod's folder.

### Tables

A mod can change single entries of a table in `vdata/` instead of bringing its own copy, so mods that change different entries of one table work together. The patch for `vdata/system/quests_hollywood.txt` is `patches/vdata/system/quests_hollywood.txt` in the mod's folder. It is laid out as the table, and its keys say what to do:

```
"Quest[Title=Courier]"                  // The quest whose Title is Courier:
{
	"DisplayName" "A New Name"          //   set a value (added if there is none),
	"CompletionState[ID=1]"             //   go into a block,
	{
		"AwardXP" "2"
	}
	"-CompletionState[ID=3]" ""         //   remove an entry,
	"+CompletionState"                  //   add another, at the end,
	{
		"ID" "4"
	}
	"=CompletionState[ID=2]"            //   put these contents in place of a block's own.
	{
		"ID" "2"
	}
}
```

Where a block has several entries of one key, say which:

| | |
| --- | --- |
| `Key[Child=Value]` | the one whose `Child` has this value; a path goes deeper: `ClanData[Text/TemplateName=Player_Brujah]` |
| `Key[=Value]` | the value `Value` itself, for keys such as `Item` that repeat |
| `Key[#2]` | the second of those left by the other selectors |
| `Key[*]` | all of them |

`+Key` with one of the first three adds right behind the entry it picks: `"+CompletionState[ID=1]"`. `+Key[#0]` adds before the first. It matters only among entries of one key, where their order counts (a discipline's powers, the clans).

Selectors can be combined (`Key[A=1][B=2]`), and case does not matter. Use `[#2]` only where nothing else tells entries apart: a mod below may add or remove some.

- An entry that is not found, or that fits several without `[*]`, is left out and reported, in the console and by `mods conflicts`. The rest of the patch still applies. A patch that is not proper KeyValues is left out whole.
- All entries of one patch are looked up in the table as it was before that patch.
- Patches apply in load order to the table of the highest mod that brings it whole, or the game's. A patch of a mod below that one is lost, and reported.
- Where two mods set the same entry differently, the later one's is used, and `mods conflicts` lists it.
- Only the text a patch names changes. `vdata/system/experience_table.txt` is not KeyValues and cannot be patched.

### Scripts

`patches/python/<name>.py` is run right after the script `python/<name>.py`, in the same module, as if written at its end. A function it defines takes the place of the script's own, everywhere it is called from; the old one can be kept under another name first and called:

```python
Prayer_Start_Before = Prayer_Start

def Prayer_Start():
    if not SomethingOfMine():
        Prayer_Start_Before()
```

Patches of several mods run in load order, so a later mod's function wins; `mods conflicts` does not see this. A script shipped only as `.pyc` cannot be patched.

### Dialogue

`patches/dlg/<name>.dlg` holds lines as in the dialogue itself ([formats/dialogue.md](formats/dialogue.md)):

```
{	242	}{		}{		}{		}{	pc.CalcFeat("Research") >= 3	}
{	300	}{	A new reply.	}{	A new reply.	}{	11	}
```

- A line whose number the dialogue has is changed: a field that is empty, or left off the end, stays as it was, and `{-}` empties it. So the first line above changes only the condition of line 242.
- A line with a new number is added at the end.
- On an NPC's line the script is in the fifth field, the condition's; on a reply, the sixth is what choosing it does.
- There are no comments in a dialogue.

### Maps

`patches/maps/<map>.ent` changes the things in `maps/<map>.bsp`: its entities, which are everything a map holds but its walls, floors and light (NPCs, props, doors, triggers, lights' switches, sounds, the nodes NPCs walk by, and the map's own settings such as its sky). The map file itself stays the game's. The patch is text in the form the map keeps its entities in, one block for each entity it changes:

```
{
"#" "412"
"?classname" "prop_dynamic"
"?targetname" "pawnshop_door"
"origin" "-1810 -2650 144"
"+OnOpen" "alarm,PlaySound,,0,-1"
"-OnClose" ""
}
{
"#" "0"
"skyname" "night_clear"
}
{
"+" "crate"
"classname" "prop_physics"
"model" "models/scenery/misc/crate/crate.mdl"
"origin" "-1900 -2600 150"
}
{
"#" "57"
"-" ""
}
```

| Key | |
| --- | --- |
| `"#" "412"` | which entity: its place in the map's list, the world itself being 0. `"#" "other.mod/crate"` is an entity an earlier mod added. |
| `"?key" "value"` | what the entity has in the game's map. If the one in that place does not have it (the map is another version's, or a mod's own), the one entity that has all of them is meant instead; if none or several have, the block is not applied, and the game and the checker say so. |
| `"key" "value"` | sets the first pair of that key, or adds it. |
| `"+key" "value"` | adds another pair of that key at the end: outputs have one a line. |
| `"-key" "value"` | removes the pairs of that key with that value; with an empty value, all of that key. |
| `"-" ""` | removes the entity. |
| `"+" "name"` | a new entity, with the pairs that follow. The name (letters, digits, `_`, `-`) is the mod's own for it; another patch of the mod, or a mod that needs it, changes it as `"#" "<mod id>/<name>"`. |

- **The other entities keep their places.** A removed one leaves an empty place and new ones come after the map's own, so several mods' patches for one map all mean the same entities, and so do [saves](formats/openbl_saves.md#maps-that-changed).
- **Several mods** change one map each in turn. Where two set the same key of one entity the later wins, and `mods conflicts` lists it. A mod's own copy of the map is a whole file: it goes over the patches of mods below it.
- **The sky** is the map's `skyname` (entity 0): six materials `materials/skybox/<name>rt`, `lf`, `bk`, `ft`, `up` and `dn`, the game's or the mod's own. Maps with a 3D sky box draw it in front of these.
- **The nodes NPCs walk by** are entities too (`info_node` and its kin). Where a mod adds, moves or removes one, the game makes the map's graph again as it loads the map ([formats/ai_graphs.md](formats/ai_graphs.md#rebuilding)): the game's links between the nodes it left alone stay, and the new node is linked to those an NPC can walk to from it. `openbl-cli nav rebuild <map>` shows what that gives.
- **Not changed by these:** walls, floors, their materials and lighting. A light entity's place or colour is baked into the map's lighting, so changing it shows nothing. The models built into the map are no entities: they have [a patch of their own](#static-props).

`openbl-cli mods patch` makes such a patch from a mod's own copy of a map where only its entities differ from the game's. A pair without a key (maps have them where someone blanked a key out by hand; the game does nothing with it) is not compared and no patch names it. Made for each of the Unofficial Patch's 101 maps that the game has too, the patches give back that map's entities exactly: 12,004 entities changed, 6,415 added, 1,840 removed.

#### Static props

`patches/maps/<map>.props` changes the map's static props: the models built into it that never move (pillars, lamps, furniture, railings, whole house fronts; 24,409 in the game's maps). It is written as the entity patch is, with the same `#`, `?`, `+` and `-`, over the map's list of static props, the first being 0:

```
{
"#" "9"
"?model" "models/scenery/furniture/chair/office_chair.mdl"
"-" ""
}
{
"#" "8"
"origin" "1239.9 -186.1 500"
}
{
"+" "pillar"
"classname" "prop_static"
"model" "models/scenery/structural/medical/pillar.mdl"
"origin" "-1804 -2672 144"
"angles" "0 90 0"
"solid" "6"
}
```

A static prop has these keys and no others (the names are those of the map editors' `prop_static`):

| Key | |
| --- | --- |
| `model` | its model: any the game or a mod has. |
| `origin`, `angles` | where it stands, and how it is turned: tilted down, turned to its left, rolled, in degrees. |
| `skin` | which of the model's skins, from 0. |
| `solid` | `0`: nothing meets it. `2`: its box, turned with it (`3`, which 1,043 of the game's have, is taken the same). `6`: the model's own collision shape (its `.phy`); what a new one has if it does not say. |
| `disableshadows` | `1`: it does not shade the light that falls on characters and other models. |
| `fademindist`, `fademaxdist` | it fades out between these distances from the viewer; `fademaxdist` 0 or less: it never does. |
| `lightingorigin` | the place its light is taken at, where that is not to be its middle (one that stands in a wall). |

- **The map is built again as the game reads it.** Static props are part of the map file, so the game writes the mods' changes into the map in memory, and reads that; the game's files stay as they are, and a mod carries only its patch. Everything else in the file stays byte for byte ([formats/maps.md](formats/maps.md#writing-a-map)).
- **A moved or new one is lit and solid where it stands.** OpenBL lights static props itself as a map loads, and they are solid by their models' collision shapes, so neither is left behind in the map.
- **NPCs find their ways round it.** Where a solid static prop is moved, removed or added, the map's node graph is made again as the map loads: links that went through the place are walked again and those no longer walked go, and nodes that could not reach each other are tried ([formats/ai_graphs.md](formats/ai_graphs.md#rebuilding)).
- **Places and names** are as with entities: a removed one leaves an empty place, new ones go to the end under `"<mod id>/<name>"`, and several mods change one map each in turn.
- **What stays as the map was built:** the light on its walls and floors. A static prop's shadow that was baked into them stays where it was, and a new one casts none there. The small detail models scattered on the ground (grass) are not static props.

A patch that names a prop there is not, a value that is no number or a key a static prop does not have is left out, and the game and the checker say so. Format 1.4. `openbl-cli mods patch` does not make these: a mod's own copy of a map whose static props differ stays whole.

Whichever the file, a patch of a mod below one that brings the whole file is lost, and reported. Patches are OpenBL's: the original ignores the `patches/` folder. Code: `formats::KvPatchedText`, `formats::DlgPatchedText`, `formats::PatchedEntities`, `formats::with_bsp_static_props`, `GameFileSystem::apply_patches`, `GameFileSystem::read_map`.

### Patches from whole files

`openbl-cli mods patch <mod> <out-dir>` turns the tables, dialogues and maps a mod brings whole into patches that do the same, under `<out-dir>/patches`; the mod itself is not touched. Each is checked by applying it. A file stays whole, and the tool says why, where no patch can make it: a table with a key a patch cannot name, a dialogue with two lines of one number, a map in which more than the entities differs (its walls or lighting were compiled anew). Of the Unofficial Patch's 718 such files 564 become patches, 48 say the same as vanilla's and 106 stay whole: 98 of them maps, in which the collision data of props and the packed files differ too, or all of it (20 were compiled anew). Comments are not carried over, nor in what order entries of different keys stand. A patch says only what the mod changes in the game's file, or in that of a mod it needs, so the result is for playing over those.

Code: `formats::diff_keyvalues`, `formats::diff_dlg`, `formats::diff_entities`, `modding::patches_for_whole_files`.

## Settings

A mod for OpenBL says in `openbl/settings.txt` what the player can change, and *Options* gets a page more, **Mods**, while such a mod is played (format 1.7):

```
"Settings"
{
	"shield"                                   // Its key: what rules and scripts call it.
	{
		"name"     "Hunters' Shield of Faith"  // As the page shows it.
		"help"     "How strong it is; 0 for none."
		"type"     "number"
		"min"      "0"
		"max"      "5"
		"step"     "1"                         // 1 if not said.
		"default"  "2"
	}
	"vision"
	{
		"name"     "Hunters see through Obfuscate"
		"type"     "switch"
		"default"  "1"                         // 0 (off) if not said.
	}
	"mood"
	{
		"name"     "The city's mood"
		"type"     "choice"
		"options"  { "calm" "Calm"  "tense" "Tense" }  // A value and how it is shown.
		"default"  "calm"                      // The first if not said.
	}
	"journal"
	{
		"name"     "The journal"
		"type"     "key"                       // For a window of the mod's own; format 1.11.
		"default"  "o"
	}
}
```

- The page lists each mod's settings under its name, in the load order; pointing at one shows its `help`, in two lines at most. OK keeps what was changed, and it counts at once; Cancel drops it. Use Defaults puts back what the mods say.
- The values are the set's: `mod_settings.txt` in its folder, beside its saves. Only what differs from the default is written, so the rest follows the mod's next version. A mod taken out leaves its values there.
- [Rules for groups](#group-rules) use a setting's value as `"$shield"`, scripts read it with `ModSetting` of the `vampire` module: `import vampire`, then `vampire.ModSetting("example.mod", "shield")` gives a number, or a choice's text, and `None` if the mod is not played or has no such setting ([scripting/README.md](scripting/README.md#the-vampire-module)).
- The `openbl/` folder is each mod's own and no part of the game's files, so two mods' never get in each other's way. In a [legacy](#kinds) mod it is not read.

Code: `vfs::ModSettings`, `ui::OptionsDialog`, `GameFileSystem::read_own`.

<a id="group-rules"></a>

## Rules for groups

`openbl/rules.txt` (format 1.7) gives everyone of a kind the same, whichever mod brought them, where a [patch](#tables) changes one entry of one table:

```
"Rules"
{
	"The elite see through Obfuscate"          // Its name, for messages.
	{
		"who"
		{
			"template"  "SOC_*"                // One of these...
			"template"  "Hunter*"
			"has"       { "Shield_of_Faith" "3" }  // ...and this, at least.
		}
		"at_least"  { "Divine_Vision" "1" }
		"if"        "vision"
	}
	"Some guards have better guns"
	{
		"who"       { "template" "Guard*"  "map" "la_*" }
		"weapon"    "item_w_deserteagle"
		"chance"    "30"
	}
}
```

| Who | |
| --- | --- |
| `template` | the NPC's `stattemplate`, a `TemplateName` of the `npctemplate` tables; `NPCGeneric` for one without |
| `clan` | the template's `Clan` |
| `kindred`, `supernatural`, `boss` | `1` or `0`: what the template says |
| `has` | stats of the template's, each at least the number |
| `class`, `name`, `map` | the entity's `classname` and `targetname`, and the map it is in |

`*` stands for any text, and case does not matter. Of several lines of one kind one must fit, and every kind that is there. **Bosses are left out** unless a rule names their template in full or says `boss`: those whose template has `Boss 1`, and Bach and Andrei (`AndreiBlood`), whose templates do not.

| What | |
| --- | --- |
| `set`, `add`, `at_least`, `at_most` | stats, abilities and disciplines by their internal names. One the NPC does not have counts as 0 for `add`, and 0 or less leaves it without. What a stat cannot be is cut to what it can |
| `weapon`, `second_weapon` | in place of the one in hand and the one put away |
| `chance` | so many in a hundred of those who fit. Who they are goes by the rule, the map and the NPC's place in it, so it is the same after every load |
| `if` | only while that setting of the mod's is on; `"!key"`: off |

Numbers may be [settings](#settings): `"$key"`.

- **After everything else.** The rules see the tables as all the mods' files and patches leave them, so no order of mods loses them. They are applied in load order, each on what those before it made.
- **They count for each NPC as they are met,** also in a game begun without the mod. A setting changed, a new version of the rules or the mod taken out changes those already met too, but not a stat that a script or a power has changed since, nor the dead. What the rules gave an NPC is in the save ([formats/openbl_saves.md](formats/openbl_saves.md)).
- **Weapons are given as an NPC is made:** in maps not yet visited, or to those a maker or a script makes later. One given stays.
- `openbl-cli mods rules` lists, for the mods in `OPENBL_MODS`, every setting, every rule, and the templates it is about with what they have. The [check](#checking-a-mod) finds stats, weapons and maps there are not, and rules that fit nobody.

Code: `sim::GroupRules`, `World::take_group_rules`, `World::give_weapons`.

<a id="events"></a>

## A script of the mod's own

`openbl/main.py` (format 1.8) is a script that is told what happens in the game, by functions with the names below, and that the save keeps a dictionary for:

```python
data["fiends"] = 0                          # In a new game, and in one saved before the mod was added.

def on_npc_died(npc, killer, kind):
    if killer == FindPlayer() and clan_of(npc) == "Tzimisce":
        data["fiends"] = data["fiends"] + 1
        if data["fiends"] == settings["fiends_needed"]:
            after(2, thanks, 50)            # In two seconds.

def thanks(money):
    FindPlayer().MoneyAdd(money)
    notice("Somebody is glad of it")        # A line at the top left.
```

It is Python 2.1, as the game's scripts are. It has all that the level scripts have: `Find`, `FindPlayer`, `G` and the rest of the [`vampire` module](scripting/README.md#the-vampire-module), and the functions of `vamputil`. It is a module of its own, so two mods can use the same names, and neither takes the other's function away; each mod's function is called, in load order. [examples/spoils_of_the_hunt](examples/spoils_of_the_hunt) is a whole mod.

| Function | Told when |
| --- | --- |
| `on_new_game()` | a new game's first map is up |
| `on_character()` | the player's character is there: once creation is done, or a new game begins without it |
| `on_loaded(version)` | a save is loaded. `version` is the mod's when it was saved: `""` if it was not played then, `"0"` if it did not say |
| `on_map(map, first)` | the player is in a map; `first` is 1 the first time |
| `on_map_left(map)` | just before they leave it |
| `on_settings()` | the player changed the mod's [settings](#settings) |
| `on_npc_made(npc)` | a person or creature is made while playing, by a maker or a script; those a map begins with are not told |
| `on_hurt(victim, attacker, amount, kind)` | somebody lost health; `attacker` is `None` if nobody did it |
| `on_npc_died(npc, killer, kind)` | an NPC died |
| `on_player_died(killer, kind)` | the player did |
| `on_fight_began()`, `on_fight_ended()` | the player is in a fight, and out of it for 5 seconds |
| `on_bite(victim)` | the player's teeth are in |
| `on_fed(victim, blood)` | they let go, or the victim died; `blood` is what they had, in points |
| `on_discipline(name, level, target)` | the player used one: `"Celerity"`. `target` is whom it was aimed at, or `None`. One made to last longer is not told again |
| `on_frenzy(begins)` | 1 as a frenzy begins, 0 as it ends |
| `on_item_gained(item, count)`, `on_item_lost(item, count)` | the player has more, or fewer, of an item: `"item_g_lockpick"` |
| `on_quest(quest, state)` | a quest is given or moves on |
| `on_humanity(now, change)`, `on_masquerade(now, change)`, `on_experience(now, change)` | each changed; for the Masquerade the number of violations |
| `on_used(entity)` | the player used something that is still there: a door, a switch, a cat. For a person it is `on_talk` |
| `on_talk(npc)`, `on_talk_ended(npc)` | a conversation begins, and ends |
| `on_opened(window)`, `on_closed(window)`, `on_pressed(window, button, value)` | the mod's own [window](#windows) opened or closed, and something in it was pressed; only that mod is told |

`kind` is how the blow came: `"bullet"`, `"blade"`, `"blunt"`, `"claws"`, `"fire"`, `"blast"`, `"fall"`, `"sunlight"`, `"faith"`, `"other"`, and `"feeding"` for one drained. A function may take fewer values than there are, the first ones: `def on_npc_died(npc):`.

| Beside the game's own | |
| --- | --- |
| `data` | the mod's own dictionary, kept in the save: numbers, texts, `None`, and lists, tuples and dictionaries of them. Anything else is not kept, and the console says so; for an entity keep its name. What the script puts in as it is read is there first, and a save's over it, so an entry that a new version adds is there in an old game too |
| `settings` | the mod's [settings](#settings), by key |
| `after(seconds, function, ...)` | calls the function after so much time played, with the values given, which are those `data` can keep. It is kept in the save. The function must be one of the script's top level |
| `notice(text)` | a line for the player at the top left |
| `clan_of(who)`, `is_vampire(who)`, `template_of(who)`, `stat_of(who, name)` | of the player or an NPC: `"Tzimisce"` (`"None"` for a mortal), 1 or 0, their `TemplateName`, a stat, ability or discipline as it is now |
| `show(element, key=value, ...)`, `hide(element)` | an [element of the interface](#interface) of the mod's own |
| `map_name()`, `mod_played(id)` | `"sm_hub_1"`; 1 if that mod is played |

- **After the fact.** Everything is told once the game's step is over, so a script never changes a blow that is being worked out; for that there are [two functions that decide](#deciding). What it does itself is told with the next step.
- **A game begins with the script read anew,** and so does each load. What it keeps outside `data` is forgotten.
- **Mistakes** are written to the console with the mod's name, the function and the line, and the game goes on. A function that fails ten times running is not called again until the next load.
- **Half a second at most.** A function that runs longer is stopped, and one stopped twice is not called again until the next load. The script as a whole has two seconds as it is read. What the game's own scripts take that it sets off does not count.
- **A mod taken out** leaves its data in the save, and has it again when it is back.
- **No functions for "every frame",** as in the community's mods for the original: `after` calling itself again does for a clock.

*Not built:* removing a mod's data from a save.

Code: `game::ModEvents`, `script::PythonHost::load_mod`, `cmake/python21/sigcheck.c` (the time limit), `World::tell`.

<a id="deciding"></a>

### Functions that decide

Two functions of `openbl/main.py` (format 1.9) are asked before something happens, and it goes as they answer:

```python
def may_use(entity):
    if entity.GetName() == "crypt_door" and clan_of(FindPlayer()) != "Nosferatu":
        return "Only the hidden know how this opens"

def change_damage(victim, attacker, amount, kind):
    if kind == "fire" and is_vampire(victim):
        return amount * 2
```

| Function | Asked | Its answer |
| --- | --- | --- |
| `may_use(entity)` | as the player is about to use a thing, or to talk to somebody | `0` refuses. A text refuses too, and is shown at the top left. Anything else, or nothing, allows it |
| `change_damage(victim, attacker, amount, kind)` | as the player or an NPC is about to lose health | the points of health to lose instead, 0 for none. Nothing given back leaves them as they are |

- **The amount** is what is left after the victim's soak, for the player as for NPCs. `attacker` and `kind` are as in [`on_hurt`](#events), which then tells what was really lost.
- **Several mods:** all are asked, in load order. One that refuses a use is enough, and the mods after it are not asked. Each mod's `change_damage` gets what the one before it left.
- **Not asked:** whether the player may let go of something begun (a lock being picked, a bomb being planted, a dance, a thing carried); talks that somebody else or the map begins; and deaths that are no matter of points: a stake through the heart, a stealth kill, one drained, one whose blood boils, the werewolf between the doors.
- **They can look, but change nothing** in the game: setting an entity's field, or a function such as `SetName`, `Kill` or `CreateEntityNoSpawn`, is an error there. `data` and `notice` are free, and `after(0, function, ...)` does the rest once the step is over.
- **Mistakes and time** are as for the others. A function that fails or takes too long has not answered, so the game goes on as without it.

Code: `World::Rulings`, `ModEvents::may_use`, `ModEvents::change_damage`, `PythonHost::ask_mod`.

<a id="interface"></a>

## Interface elements of a mod's own

`openbl/interface.txt` (format 1.10) adds elements to the HUD: a counter, a bar, a dial, a list; and [windows](#windows) with buttons. It says how each looks and where it goes; the mod's [script](#events) says what it shows, and when. One layout fits every screen, from 640x480 to an ultrawide one.

```
"Interface"
{
	"count"                                  // Its name, for the script.
	{
		"place"       "top right"
		"layout"      "row"                  // Its boxes beside each other.
		"padding"     "10 6"
		"background"  "0 0 0 130"

		"Picture" { "picture" "drop.png"  "height" "30" }
		"Column"
		{
			"Text" { "text" "The hunt: {kills} of {needed}"  "font" "small" }
			"Bar"  { "value" "{kills}"  "of" "{needed}"  "height" "7"  "colour" "170 12 12" }
		}
		"Values" { "kills" "3"  "needed" "5" }
	}
}
```

```python
show("count", kills=data["kills"], needed=settings["kills"])   # There from now on, with these values.
show("count", kills=4)                                         # The others stay as they are.
hide("count")
```

[examples/spoils_of_the_hunt](examples/spoils_of_the_hunt) has this one, with its picture and a setting to turn it off. What is on the screen is not kept in the save: show it again in `on_loaded`, and in `on_character` for a new game.

**How it fits the screen**

- **A length** is in 768ths of the screen's height, as the game's own HUD is laid out: `"30"` is as large a part of a screen of 720 lines as of one of 2160. A width can be a part of the screen's (`"25%"`; in a box, of the box's), `fill` (what the others in the row leave) or `auto` (as wide as what is in it, the default). `min_width` and `max_width` limit it. A height in per cent is a part of the screen's.
- **A place** is a corner, an edge or the middle, never a number of pixels. The elements of all mods in one place stack, in the mods' order; `"order"` puts one before (`-1`) or after others. They keep clear of each other, of the health and blood bars, and of what the game shows at the top and the foot of the screen (message lines, a boss's health), for which they move aside while it is there.
- **A `Row` goes on in a new line** where the screen has no room for all of it (`"wrap" "0"`: it does not), a `Grid` has as many columns as fit, and a `Text` wraps and makes its box taller. No element is wider than the room there is.
- **For some screens only:** `"wider_than" "1.5"` and `"narrower_than" "1.5"` in any box, by the screen's width over its height (4:3 is 1.33, 16:9 is 1.78, 21:9 is 2.33).
- **`openbl-cli mods check`** lays every element out on eight screens, alone and with the mod's others, with its `Values`, and says what is taller than the screen, has no room for its width or breaks a word in two.

**An element's own keys**

| Key | |
| --- | --- |
| `place` | `top left`, `top`, `top right`, `left`, `middle`, `right`, `bottom left`, `bottom`, `bottom right`; or beside another of the mod's: `below count`, `above count`, `left of count`, `right of count`. That one goes to the other side, or below, where the screen ends, and to the other's place while it is not shown. `top right` if not said |
| `layout` | how what is in it is laid out: `column` (one under the other, if not said), `row` or `grid` |
| `margin` | from the screen's edge: 16 |
| `order` | in its place: 0 |
| `show` | `1`: there from the start, without a script |
| `stays` | seconds until it goes by itself, from the last `show` |
| `fade` | seconds it takes to come and go: 0.25 |
| `scale` | everything in it larger or smaller, 0.25 to 4: `"{$size}"` lets the player choose |
| `Values` | what it shows until the script gives other values. The mod check lays it out with these, so give them all. A block is a list: `"items" { "1" "First"  "2" "Second" }` |

**Boxes.** An element, a `Column`, a `Row` and a `Grid` hold other boxes, up to 8 in one another. Every box can have `width`, `min_width`, `max_width`, `height`, `if`, `wider_than` and `narrower_than`.

| Box | Its keys |
| --- | --- |
| `Column`, `Row`, `Grid` | `gap` between its boxes (4); `padding`: one number, two (across, down) or four (left, top, right, bottom); `align`: `left`, `middle` or `right`, in a `Row` `top`, `middle` or `bottom` (there `middle` if not said); `background` and `border`: colours; `frame`: a picture behind it, with `slice` the size of its corners in the picture's pixels, which stay as they are while its sides stretch; `wrap` (`Row`); `columns`, or `cell`, the least width of one (`Grid`) |
| `Text` | `text`, where `\n` begins a new line; `size` (14); `font`: `text`, `title`, `small`, `plain`, `digits`, `hand`, or a face in `materials/fonts`; `colour`; `align`; `lines`, at most; `shadow` (1) |
| `Picture` | `picture`; `colour`, a tint. With one side given it keeps its shape, with none it has its own size; `max_height` |
| `Bar` | `value` and `of`; `colour`; or `picture`, of which as much shows as it is full, over `empty`; `background`, `border`; `direction`: `right`, `left`, `up` or `down`; `smooth` (1). As wide as what it is with, if nothing is said, and 10 high |
| `Dial` | `picture`, and `needle` over it, turned from `turn_from` (-120) to `turn_to` (120) degrees clockwise as `value` goes from 0 to `of`; `smooth` |
| `Space` | nothing: a gap, or with `"width" "fill"` what pushes the others to the end of a row |

- **A picture** is a PNG in the mod's `openbl/interface/`, named with its `.png` (8 bits a channel, not interlaced), or a material of the game's, `hud/new_ui/useicon`. Make a PNG two or three times as large as it is on a screen of 768 lines, so that it is sharp on a tall one.
- **A colour** is `"red green blue"` or `"red green blue alpha"`, 0 to 255.
- **Values:** `{kills}` in a text, colour, picture's name, `value` or `of` is what the script gave, `{$needed}` the mod's [setting](#settings), which follows what the player sets at once.
- **`"if" "kills"`** has a box there only while the value is not 0 nor empty, `"!kills"` only while it is; `"kills >= 3"` compares (`=`, `!=`, `<`, `>`, `<=`, `>=`). `{kills}` does there too.
- **Lists:** `"items" "quests"` in a `Column`, `Row` or `Grid` repeats what is in it for each entry of the list the script gave, `most` at most. An entry is a text or a number, `{item}`, or a dictionary with names of its own: `show("log", quests=[{"name": "The rat king", "done": 1}])`.
- **When it shows:** with the HUD, so not in conversations, cutscenes and windows, and it fades with it.

The game's own parts can be moved, resized and hidden too: [below](#the-games-hud).

Code: `game::ModInterface` (the file, its layout), `game::InterfaceAssets` (fonts and pictures), `ui::draw_mod_elements`, `ui::Hud::taken`.

<a id="windows"></a>

### Windows

An element with `"window" "1"` (format 1.11) is a window over the game, with buttons, ticks, sliders and lists that scroll:

```
"journal"
{
	"window"   "1"
	"key"      "{$journal}"                  // The key that opens and closes it: a setting, or "o".
	"width"    "46%"  "min_width" "440"  "max_width" "640"
	"padding"  "22 18"
	"background" "10 6 5 235"

	"Text" { "text" "The Hunt"  "font" "title"  "size" "30" }
	"Scroll"
	{
		"width" "fill"  "height" "300"
		"Column" { "items" "prey"  "Text" { "text" "{who}, {how}" } }
	}
	"Button" { "text" "Forget them"  "press" "forget"  "enabled" "prey" }
	"Button" { "text" "Close"  "closes" "1" }
}
```

```python
def on_opened(window):                       # The key opened it, or show("journal").
    show("journal", prey=data["prey"])

def on_pressed(window, button, value):
    if button == "forget":
        data["prey"] = []
        show("journal", prey=[])             # It changes at once.
```

- **One at a time.** `show` opens it, or gives an open one other values; another window closes it. `hide`, its key, Escape and a button with `closes` close it. While a menu, a conversation, a cutscene or a window of the game's is up it waits, and comes after it; its key does nothing then.
- **The game** pauses, the player stops where they stand, and the HUD is gone, as with the inventory. With `"pauses" "0"` the game goes on, and only the player is held.
- **What the script is told** it is told at once, not with the next step, so a window answers while the game is paused. What it does to the game counts at once too, but nothing moves, and `after` waits, until the window is closed; so do lines by `notice`.
- **By the keyboard** as well as the mouse: the arrows and Tab go from one box to the next, Enter and Space press, left and right move a slider, Page Up and Page Down scroll.
- **It fits every screen** by the same rules as the other elements. One too tall for the screen makes its `Scroll`s shorter; if it has none, or that is not enough, all of it scrolls, and the mod check says so. So put what may be long in a `Scroll`.

| Key of a window | |
| --- | --- |
| `window` | `1` |
| `key` | opens and closes it: a name in `scripts/kb_keys.lst` (`o`, `F6`, `MOUSE3`), better `"{$name}"` with a [setting](#settings) of the type `key`, so that the player can change it. The window takes the key from the game's own command on it; the mod check says if there is one |
| `place`, `margin`, `scale`, `layout`, `Values` | as for other elements; in the `middle` if no place is said, and never beside another |
| `pauses` | `1`: the game waits |
| `dim` | the colour over what is behind it: `0 0 0 120`; `0 0 0 0` for none |
| `fade` | seconds it takes to come: 0.1 |

| Box | Its keys, beside those of every box |
| --- | --- |
| `Button` | what the script is told: `press`, a name, and `value`; `closes` `1`: closes the window. `text`, with `font`, `size` and `colour`, or any boxes in it, laid out by `layout`. `background`, `border`, `frame` and `padding` as a `Column`'s, `hover` and `hover_frame` in their place while it is pointed at |
| `Tick` | a box that is on or off, `size` (14) high, with a `text` or other boxes beside it; `value`: on unless it is 0 or empty; `press`: told with the new `value`, 1 or 0. `mark`: the mark's colour, or `picture` for one of its own, over `empty` |
| `Slider` | `value`, `from` (0), `to` (100), `step` (1; 0: none); `press`: told with the new `value`, as it moves. `colour`, `background` and `mark`, the grip's |
| `Scroll` | holds boxes, laid out by `layout`; as tall as they are, `height` at most, and scrolled by the wheel or its bar if they need more. `mark`: the bar's colour |

- **`"value" "{sound}"`** in a `Tick` or a `Slider` changes that value itself when it is pressed or moved, before the script is told, so nothing has to be shown again. In a list it is the entry's own.
- **`"enabled" "blood >= 3"`**, as `if`, in a `Button`, `Tick` or `Slider`: while it does not hold, it is dim and does nothing.
- **In a list,** `"press" "take"  "value" "{id}"` says which entry it was. A value that is a number is one for the script.

Text cannot be typed into a window.

Code: `game::ModInterface::window_frame`, `point`, `step`; `game::ModEvents::deliver_windows`.

<a id="the-games-hud"></a>

### The game's own HUD

The block `Game` in the same file (format 1.12) changes the parts of the game's own HUD, on every screen and without copies of its files:

```
"Interface"
{
	"Game"
	{
		"health"      { "scale" "{$size}" }                       // A setting of the mod's.
		"blood"       { "scale" "{$size}" }
		"messages"    { "place" "bottom left"  "margin" "24" }
		"disciplines" { "move" "0 -20"  "wider_than" "2" }        // Only on wide screens.
		"weapon"      { "hide" "{calm}" }                         // What the script says.
		"crosshair"   { "colour" "120 255 140 200" }

		"Values"   { "calm" "0" }
		"Pictures" { "hud/new_ui/useicon" "hand.png" }
	}
}
```

| Part | What it is |
| --- | --- |
| `health` | the health bar at the left, with `area`, `weapon` and `sneak` in it |
| `area` | the icon that tells an elysium from a place to fight |
| `weapon` | the emblem at its foot: the weapon and its rounds |
| `sneak` | the gauge while sneaking. It takes `health`'s place and moves and resizes with it, but not its colour, and it still shows where `health` is hidden |
| `blood` | the blood bar at the right, with `disciplines` in it |
| `disciplines` | the orb at its foot, with the discipline's name and the bars of those that are active |
| `crosshair` | the ring and its dot. It shows where the player aims, so it cannot be moved |
| `use` | the icon of what can be used |
| `messages` | the lines at the top left |
| `notice` | the line at the top, in the middle |
| `timer` | a script's clock |
| `boss` | a boss's bar |
| `feeding` | the bar of the one fed on |
| `frenzy` | the bar of a frenzy |
| `progress` | the bar of picking a lock and the like |
| `visage` | the dial of a [monstrous visage](#a-monstrous-visage) |
| `menu` | the lists of weapons and disciplines |

| Key of a part | |
| --- | --- |
| `hide` | `1`: it is not drawn |
| `scale` | 0.25 to 4 times its size. It grows from the side it is on: the bars from the foot of the screen, the messages from its corner |
| `move` | `"across down"`, in 768ths of the screen's height, from where it would be |
| `place`, `margin` | a corner, an edge or the middle, as for an element, in place of where it is. A part of another part then stands alone: `"weapon" { "place" "bottom" }` leaves the health bar |
| `colour` | what its colours are multiplied by; the last number makes it see-through |
| `if`, `wider_than`, `narrower_than` | when the block counts |

- **Values** go in as `{name}`, given by the script with `show("game", calm=1)`, and settings as `{$name}`. A value that is empty says nothing. `hide("game")` takes back all the mod does to the HUD until it shows it again; pictures stay.
- **Several blocks** for one part, with different conditions, are read in order: each key counts as the last one that says it. So it is **between mods** too: one makes the health bar smaller and another tints it, and it is both. Where two say the same key the later mod's counts, and `mods conflicts` names it.
- **Elements of mods** keep clear of the bars where they are now, and take the room of those that are hidden.
- The game's pictures get a little soft above twice their size; the letters stay sharp, as the font is taken at the size it is drawn.

<a id="pictures-of-the-games"></a>

**Pictures.** `Pictures` puts a PNG from the mod's `openbl/interface/` in the place of a picture of the game's interface, named by its material without `materials/`, in the HUD, the menus and the windows alike. It is drawn as large as the game's is, whatever its own size, so it can be two or four times as fine; keep its shape. It is still, where a material may move, and it is read as the game starts, so no setting or value can choose it. For the 3D world a material is changed as before, by its own file.

*Not built:* moving the parts of the game's windows and menus, the next step of the [plan](MODDING_PLAN.md).

Code: `game::ModInterface::hud`, `ui::Hud::set_looks`, `render::UiRenderer::push_part`, `set_swaps`.

<a id="travel"></a>

## Travel maps

`openbl/travel.txt` (format 1.13) adds places to the map the cab driver and the sewers show, and whole maps beside it: another city, for a chronicle of its own. In the original the twelve places are fixed in the program ([scripting/travel.md](scripting/travel.md#mods)).

```
"Travel"
{
	"Maps"
	{
		"new_york"                                     // Its name, for the file.
		{
			"name"        "New York"
			"background"  "new_york.png"
			"open"        "NewYork_Open"                // There while G.NewYork_Open is set.
			"levels"      "ny_subway_1 ny_haven_1"     // Also in this city, though no place leads there.
		}
	}
	"Places"
	{
		"harlem"
		{
			"on"       "new_york"
			"name"     "Harlem"
			"level"    "ny_harlem_1"                   // maps/ny_harlem_1.bsp
			"open"     "Harlem_Open"
			"picture"  "harlem.png"
			"lit"      "harlem_lit.png"                // Under the pointer.
			"place"    "420 180 150 90"                // Across, down, width, height.
		}
		"east_la"                                      // On the game's own map, as a name.
		{
			"name"     "East L.A."
			"level"    "el_hub_1"
			"arrive"   "taxi_eastla_downtown_marker"
			"open"     "EastLA_Open"
			"by"       "cab sewers"
			"place"    "880 590"
		}
	}
}
```

Los Angeles is always the first map. The maps of mods follow in load order. With more than one there, the screen has the map's name at its top, with an arrow to each side; the arrow keys and the wheel work too. It opens on the map that has the level the player is in, else on the first. Without such a mod nothing about the screen changes.

**A map's keys**

| Key | |
| --- | --- |
| `name` | at the top of the screen |
| `background` | its picture, as high as the screen. The map itself is the middle 4:3 of it; a wider picture fills wider screens |
| `sewer_background` | another for the sewers |
| `open`, `closed` | when it is there ([below](#travel-open)) |
| `levels` | levels that are in it, besides those its places lead to |
| `replaces` | `main`: this map takes the place of Los Angeles, which is gone with all that is on it. For a chronicle that never goes there |

A map is listed while at least one of its places is open; the first always is.

**A place's keys**

| Key | |
| --- | --- |
| `on` | which map: one of the mod's, `main` (Los Angeles, if not said), or another mod's, `their.mod/new_york`. It is left out while that mod is not played |
| `level` | where it leads. The place of the level the player is in is shown, but cannot be picked |
| `arrive` | the `info_landmark` the player arrives at, facing as it does. If not said, the level's `taxi_landmark` or, from the sewers, `sewer_map_landmark`. Without one of that name the player arrives at the level's start |
| `place` | `"across down width height"` on a map of 1024 by 768; the two first are enough for a name. Keep clear of the map's name: the middle of the top 60 |
| `name` | written on the map if there is no `picture`, or if it cannot be read |
| `picture`, `lit` | as it is, and under the pointer. Without `lit` the picture is darker until it is pointed at |
| `by` | `cab` (if not said), `sewers`, or both |
| `sewer_place`, `sewer_picture`, `sewer_lit` | others for the sewers |
| `open`, `closed` | when it is offered |
| `hide` | `1`: never |

A picture is a PNG in the mod's `openbl/interface/`, or a material of the interface's, as for [elements](#interface). PNGs need 8 bits a channel; image programs often save 16.

<a id="travel-open"></a>

**When it is open.** `open` names variables of the scripts' `G`: all of them have to be set, to a whole number other than 0. `closed` names some that none may be. A place that says neither is always open. Any script sets them, also the mod's [own](#events), and saves keep them:

```python
G.NewYork_Open = 1      # The ticket is bought.
G.In_NewYork = 1        # On arrival; 0 on the way home.
```

Cabs in New York would still go to Los Angeles. A chronicle closes that map while the player is away:

```
"Maps" { "main" { "closed" "In_NewYork" } }
```

**Changes to what is there.** A block named with a `/` changes a place or a map that is not the mod's own; only the keys it gives. `closed` and `levels` are added to those there are.

```
"Places"
{
	"game/dane"    { "hide" "1" }
	"game/museum"  { "picture" "museum.png"  "place" "500 500 130 90" }
	"their.mod/harlem" { "open" "Harlem_Free" }
}
"Maps" { "main" { "background" "la_wider.png" } }
```

The game's places are `santamonica`, `museum`, `hollywood`, `mansion`, `griffith`, `giovanni`, `downtown`, `dane`, `chinatown`, `society`, `609` and `ninesintro`. If two mods change the same key, the later one's counts, and `mods conflicts` names it. Of two mods that replace the first map the later does.

**Bringing the map up** in a level of the mod's own: a cab driver's reply runs `npc.WorldMap(0)`, the sewers' `pc.SewerMap(0)`, as in `dlg/generic/cabbie.dlg`. Or a `trigger_changelevel` whose `map` is `taxi` or `sewer_map` does it. The level needs no `taxi_trigger`; if it has one, its `OnChangeLevel` fires as in the game's hubs.

The file is read as the game starts. `openbl-cli mods check` finds keys, pictures, levels and landmarks there are not, places off the map, and places that cover one another.

Code: `game::TravelMaps` (the file), `game::TravelScreen` (the screen), `World::travel_to`; tests: `tests/test_travel_maps.cpp`.

## Checking a mod

`openbl-cli mods check <mod>` lists the mistakes in a mod (its id, folder's name or path) without starting the game:

- its manifest, and patches that do not apply; `patches/` in a mod that counts as [legacy](#kinds), whose author probably forgot the manifest; dlls in one made for OpenBL;
- names in the tables that nothing has: stats, trait effects, leveling templates, items for sale; a discipline without its `Active_` stat or with too few powers; two of one name; missing models, pictures and sounds;
- scripts' syntax, those in dialogue cells too, a cell read as the game reads it;
- links in dialogue to lines there are not, and lines nothing in the dialogue leads to;
- conditions of replies that the game does not read as they are written: two tests in Python joined by `&` never hold, and of `Seduction 4 and not IsMale(pc)` only the first two words count ([formats/dialogue.md](formats/dialogue.md#how-the-original-runs-a-conversation));
- lines of the NPC's with no recording, or with one that says the text before the change (notes);
- materials' textures;
- in its [changes to maps](#maps): blocks that cannot be applied, a model there is not, a sky without its six materials, and an output, `target` or `parentname` of its own that names nothing in the map; in its [static props](#static-props): blocks that cannot be applied, values that are no numbers, keys they do not have and models there are not;
- in its `openbl/` folder: [settings](#settings) and [rules](#group-rules) that cannot be read, stats, weapons and maps there are not, and rules that fit nobody; its [script](#events): syntax, what fails as it is read, functions named for events there are not, or that want more than they are told; its [travel maps](#travel): pictures, levels and landmarks there are not, and places over one another; its [interface](#interface): keys, pictures, fonts and settings there are not, what does not fit a screen, a part of the HUD that leaves it, a window's key that the game uses, and pictures to replace that the game does not have;
- whole files that could be patches.

It checks the mod over the game and the mods it needs, and leaves out what is wrong without it too. It does not call the scripts' functions, so a misspelt name in one is not found. It does not look into models or into a mod's own copies of maps, and it does not know the entity classes: a misspelt `classname` is not found. Code: `modding::check_mod`.

## Sharing a mod

A mod is shared as a plain `.zip` with its folder in it. The mod editor's *Mod*, *Pack it to share...* makes one ([MOD_EDITOR.md](MOD_EDITOR.md#sharing)), and so does `openbl-cli mods pack <mod> <out.zip or folder>`. Left out, and listed:

- **copies**: files that are the same as the game's, or as those of a mod it needs. They do nothing, and the game's are not the mod's to give away;
- **what is no part of a mod**: programs and dlls, archives, backups, and hidden files and folders.

A mod needs a manifest to be packed. One package holds up to 4 GB.

<a id="installing"></a>**Installing.** *Install a mod...* in the main menu's Mods takes a `.zip` and puts the mods in it in OpenBL's mods folder, not ticked; `openbl-cli mods install <mod.zip>` does the same. Unpacking the `.zip` into that folder by hand works too.

- It finds the mods wherever they are in the `.zip`: folders with a manifest or with the game's folders in them, so most mods made for the original can be installed too. Those with an installer, and `.rar` or `.7z` archives, have to be unpacked by hand.
- If you have the mod already, it says both versions and asks. The one before is moved to `mods_replaced/` in the user folder, never deleted. A mod being played, or one in the game's own folder, is not replaced.
- Everything is unpacked and checked first. If the `.zip` is damaged, made for a later mod format, or has names that lead out of the mod's folder, nothing is installed and it says why.
- It does not see to what a mod needs: the menu says what is missing when it is ticked.

Code: `vfs::pack_mod`, `vfs::open_mod_package`, `vfs::install_mod_package`, `modding::pack_to_share`.

## The manifest

`openbl_mod.txt` in the mod's folder, KeyValues as in the game's own files. Only `id` is required.

```
"Mod"
{
	"id"          "example.clan"      // Letters, digits, '.', '_' and '-'. Never change it: saves and other mods use it.
	"format"      "1.1"               // The mod format it is made for (below). 1.0 if not said.
	"name"        "An Example Clan"
	"made_for"    "openbl"            // Or "original" for a legacy mod. openbl if not said.
	"version"     "1.2"               // Dotted numbers: 1.10 is later than 1.9.
	"author"      "..."
	"description" "..."
	"needs"
	{
		"unofficial_patch" ""         // Any version.
		"example.library"  "1.5"      // 1.5 or later.
	}
	"after"     "example.textures"    // As often as needed.
	"conflicts" "example.other_clan"  // As often as needed.
}
```

A mod without one, as those made for the original, goes by its folder's name in lower case. It has no version, so a mod that needs a certain one of it loads with a note.

### The format

`"format"` says which version of the mod format a mod is made for: what the manifest, the patches and OpenBL's own keys in the tables may hold. This OpenBL reads up to **1.13**.

| | |
| --- | --- |
| 1.0 | the manifest, patches, new clans and ammunition; what a mod without the key is taken for |
| 1.1 | `format` itself, [new disciplines](#a-new-discipline), `disciplinetgt_<name>.txt`, [new feats](#a-new-feat) |
| 1.2 | an item's [`Like`](#a-new-item) |
| 1.3 | [changes to maps](#maps) (`patches/maps/<map>.ent`) |
| 1.4 | [changes to maps' static props](#static-props) (`patches/maps/<map>.props`) |
| 1.5 | an item's [`DamageRange`](#a-new-item) |
| 1.6 | [`made_for`](#kinds); an OpenBL from before does not know the key and takes the mod for one of its own |
| 1.7 | [settings](#settings) and [rules for groups](#group-rules) (`openbl/settings.txt`, `openbl/rules.txt`) |
| 1.8 | [a script of the mod's own](#events) (`openbl/main.py`) |
| 1.9 | [its functions that decide](#deciding) (`may_use`, `change_damage`) |
| 1.10 | [interface elements of its own](#interface) (`openbl/interface.txt`) |
| 1.11 | [windows of its own](#windows), and settings of the type `key` |
| 1.12 | [changes to the game's HUD](#the-games-hud), and [pictures](#pictures-of-the-games) in place of the interface's |
| 1.13 | [places and maps for travelling](#travel) (`openbl/travel.txt`) |

- Name the lowest version that has all the mod uses, so that it loads in as many versions of OpenBL as it can.
- A mod made for a later format than the program reads is not loaded: the mod menu, `mods list` and the console say it needs a newer OpenBL. A program from before 1.1 does not know the key and loads the mod without what it cannot read.
- The second number goes up when mods can do more, and older mods stay as they are. The first goes up only if something would be read differently from before; such an OpenBL is to go on reading mods of the older format in the old way.
- It is not the mod's own `version`, and mods made for the original have none.

Code: `vfs::kModFormat`.

## A new clan

A clan can be added without touching the game's: [examples/example_clan](examples/example_clan) is a whole mod that does it. Copy the folder to `mods/` to play it.

- **The clan** is a `ClanData` template in a file of its own, `vdata/system/clandoc_<name>.txt`; every `clandoc*.txt` is read. `"Playable" "1"` in its `General` block (OpenBL's) offers it at character creation. Give `TemplateName` and `Clan` names no other mod has. Saves keep the clan by its `TemplateName`; loaded without the mod, the character has none.
- **Its bonus and penalty** are the trait effect group its `ClanEffect` names, added by a [patch](#patches) of `traiteffects000.txt`.
- **Autolevel** buys from the two templates it names, added to `levelingtemplate_000.txt`.
- **The questions** of character creation lead to it by a `ClanNode` in `charcreatewizard.txt`, with a `Popup` in each of the three help groups for its texts.
- **The sheet's help** takes its second lines from `<Clan>StatCategoryLine2` in `strings.txt`, if there is one.

Scripts see the clan's number in `pc.clan`: its template's place among all of them, from 9 on for added ones. It depends on the mods played, so do not write it down in a script. The game's own dialogue has lines for its seven clans only.

### A monstrous visage

People run from a Nosferatu's face, and too many of them make a Masquerade violation ([scripting/reactions.md](scripting/reactions.md#a-monstrous-visage)). OpenBL gives the same to whoever has the trait effect `Fx_Monstrous_Visage`, with the warning dial in the HUD. For a clan, put it in the group its `ClanEffect` names:

```
"TraitEffect"
{
	"Trait"		"Fx_Monstrous_Visage"
	"Modifier"	"+1"
}
```

In a background's, an item's or a discipline level's group it lasts as long as that does. `-1` hides a face: a mask for a Nosferatu, say. The game's scripts and conversations ask for the clan and know nothing of it.

## A new discipline

[examples/example_discipline](examples/example_discipline) adds two and gives them to the Brujah: Warding, used on oneself, and Hexes, aimed at others. Copy the folder to `mods/` to play it. How the tables' entries work is in [scripting/disciplines.md](scripting/disciplines.md).

- **The discipline** is a `Stat` added by a [patch](#patches) to the `Disciplines` block of `stats.txt`, with its name, help, sounds and highest level. Its `InternalName` must be no other mod's: saves, scripts and the other tables use it. `"Default" "-1"` keeps it from everybody not given it.
- **Used on oneself** (`"Is_Instant" "1"`): what it does is a second stat, `Active_<InternalName>`, in `ActiveDisciplines`: how long it lasts (`Durations`), what it needs and costs (`IncPredependency`, an `Action` with the trigger `Inc`), and by level its effects and particles. The effects are trait effect groups added to the `Discipline` category of `traiteffects000.txt`.
- **Aimed at others** (`"Is_Instant" "0"`): its powers are `DisciplineTgt` blocks in a file of the mod's own, `vdata/system/disciplinetgt_<name>.txt` (OpenBL's: the original reads numbered files only). One power a level from 1 up, one after the other. Such a discipline needs no `Active_` stat.
- **Who has it**: the `Disciplines` block of a clan's template, by a patch of its `clandoc` file or in a new clan's own. 0 lets the player buy the first dot, 1 starts with it.

It is then on the character sheet, can be bought with experience up to its `Max`, and is in the HUD's list, on hotkeys and in saves like the game's own. A save loaded without the mod loses it and keeps the rest.

Three keys of the discipline's stat are OpenBL's:

| | |
| --- | --- |
| `Gfx_Orb` | the picture in the HUD's orb, a material; without it the `discipline_N` sprite of `scripts/640_hud.txt`, N the discipline's place in the list from 0, and without that `hud/disciplines/<InternalName>_hud` |
| `OnActivate` | a Python statement run as it is used: put on, raised or renewed by itself, or when an aimed power reaches somebody. `{level}` in it is the level |
| `OnDeactivate` | one run as it ends |

A map's `events_player` also fires `OnActivate<InternalName>` and `OnDeactivate<InternalName>`, with the level as parameter (0 at the end). Functions for the statements go in a [patch](#scripts) of `vamputil.py`, which every map's scripts import; there the game's globals are `__main__.G`. The disciplines that do something no table can say (Celerity's time, Obfuscate's cover, Protean's war form) do it in the program, so a new one gets such things only through its script.

Code: `sim::added_discipline_event`, `sim::original_discipline`, `sim::Rules::load`.

## A new feat

A `Feat` added by a patch to `feats.txt` is worked out from the stats its `Base0`, `Base1`, ... name, and changed by trait effects. Conditions in dialogue test it by its `InternalName` (`Example_Athletics 5`), scripts with `pc.CalcFeat("Example_Athletics")`. `"SheetGroup"` (OpenBL's: `Combat`, `Covert`, `Mental` or `Soak`) lists it on the character sheet; without it the feat works but is not shown. The same example mod has one, Athletics.

## A new item

An item is a file of its own, `vdata/items/<class>.txt`, and its name there is its class: `item_w_` begins a weapon's, `item_a_` clothes', `item_g_` the rest's. Scripts give it with `pc.GiveItem("item_g_example")`, and a vendor sells it once it is in their stock in the tables.

`"Like" "item_w_katana"` (OpenBL's, format 1.2) says which of the game's weapons a new one is held, swung or fired as. The game goes by the weapon's class for its stances, the hands' animations and the marks it leaves, so a new weapon without `Like` has those of none. The figures, models, pictures and sounds are the item's own.

`"DamageRange" "600 1200"` in an activation (OpenBL's, format 1.5) says how far a gun keeps its damage, in units, some 39 to a metre: all of it as far as the first distance, half of it from the second on, and evenly less between. OpenBL gives seven of the game's guns theirs ([scripting/melee.md](scripting/melee.md#range)); a file's own goes before, and `"0 0"` takes it away. A gun without one, as every new gun, loses nothing over distance. The items' `WeaponRanges` are not used: in the original they do nothing.

`"can_stakedmg" "1"` is the game's own key, which only OpenBL heeds: the weapon can [stake a vampire](scripting/melee.md#staking), a gun by any of its shots, a melee weapon by the blows made to throw.

Code: `sim::Rules::weapon_kind`.

## A new quest

A quest is an entry of a quest table, with numbered states. Scripts and dialogue move it on with `pc.SetQuest("Example_Quest", 1)`: that writes the log and gives the state's award. `AwardXP` may name an award of the game's or be a number, in hundredths: 201 is two points. The table is one of the game's four, each a page of the quest log: `quests_santamonica.txt`, `quests_downtown.txt`, `quests_hollywood.txt` and `quests_chinatown.txt`. Any other `quests_*.txt` is not read, as in the original.

## New ammunition

A weapon's `Ammo_Type` may be a name the game has not. The most of it the player carries is the cvar `sk_max_<Ammo_Type>` in `cfg/skill1.cfg`.

## The community loader's plugins

The mods' own code for the original's program does not run in OpenBL. What the plugins that come with the Unofficial Patch are for:

| Plugin | In OpenBL |
| --- | --- |
| `console-pause-fix`, `subtitle-pause-fix`, `cutscene-subtitle-background-fix`, `uhd-list-fix`, `model-loader-fix`, and `loader.ini`'s memory, path, history, LOD, refresh rate, focus and widescreen fixes | not needed: faults of the original's program |
| `history-stat-reset-fix` | creation starts the character over at each change of history, clan or sex |
| `container-stack-fix` | see [scripting/containers.md](scripting/containers.md) |
| `vtmb-tweaks`: `bStackableWeapons`, `bEnableAltF4`, `bFixDoorsAtHighFPS` | `is_stackable` counts for weapons too ([scripting/containers.md](scripting/containers.md#stacks)); Alt+F4 quits; doors do not depend on the frame rate |
| `vtmb-tweaks`: `bNoCorpseDespawn`, `bNoTracers`, `bNPCsDropAllWeapons`, `bNoDoorAutoClose`, `bNonSolidRagdolls` | not offered: they change the game |
| `griffith-frenzy-werewolf-fix`, `protean-improved` | not offered: they change the game |

## Playing a mod through

`--drive FILE` plays the game from a list of steps, to try a mod's quests without a player: it goes places, uses things, talks and picks replies, runs Python and takes snapshots, over map changes. The steps are listed in `src/app/drive.hpp`.

```
wait 2
talk Darius 2 12 22        # talk to him, picking these replies where offered
look valve_wheel_1
use
until 20 G.OilRigValves == 1
say FindPlayer().GetQuestState("Oilrig")
snap
```

```sh
VTMBRemastered --game GAME --user-dir TEMP --mod Bloodlines_Prelude_I --walk --map bp_oil_rig_1 --drive steps.txt --screenshot end.png
```

It prints what is said and what `say` finds. A step that does not come about in its time prints `DRIVE FAILED`, and the run goes on.

## Fixes for the Preludes

Two small mods put right the faults below that change play. They hold patches only, nothing of the Preludes' own files, and are examples of patches to scripts and dialogue. Copy one to `mods/` and tick it in the Mods menu; it brings its Prelude with it.

[examples/prelude_i_fixes](examples/prelude_i_fixes):

- a prayer refused beside someone no longer counts as begun, and praying works after loading a save made in a fight;
- Darius can be asked about Brother Grünfeld;
- a ghoul on the oil rig that bursts right beside the player kills them, as meant, and comes back;
- the boulder does no more harm five seconds after it falls (as in the game's own `TurnOffBoulder`), and Holy Sight prints no error.

[examples/prelude_ii_fixes](examples/prelude_ii_fixes):

- Scheherazade, killed, also drops the key to her trunk, and Bakerman's quest goes on;
- her haggling lesson raises Finance (`BumpStat` takes no feat, and Haggle is one) and sets its quest state, where the slip lost both;
- Aaron Cutter's reply for those with Research 3 is offered;
- the ghouls under the church burst as on the oil rig.

## Hunters of Faith

[examples/hunters_of_faith](examples/hunters_of_faith) gives the game's hunters more [holy powers](scripting/enemy_powers.md#hunters) than their tables do. Copy it to `mods/` and tick it in the Mods menu; the option Alternative Balancing must be on (it is by default). It adds, and *Options > Mods* sets how much of it:

- the ordinary Leopold hunters: Shield of Faith 2 (0 to 5);
- the elite ones: Holy Light 1 (0 to 3), beside their Shield of Faith 5 and Divine Vision 5;
- the second street hunter and those hunting Ash in the sewers: Divine Vision 1 (on or off), beside Shield of Faith 3.

It is the example for [settings](#settings) and [rules for groups](#group-rules): three of each and no patch, so no mod that brings the `npctemplate` tables whole takes it away. Version 1.0 was three patches of those tables.

## Spoils of the Hunt

[examples/spoils_of_the_hunt](examples/spoils_of_the_hunt) is the example for [scripts](#events): every fifth person the player kills, in any way but by drinking from them, gives back a point of blood. *Options > Mods* sets how many, how much, and whether a line says so. The count is kept in the save. Its [window](#windows), the journal of the hunt (O, or the key set there), lists the last fifty.

## Bloodlines Prelude I

The first part (v1.8), whose player is a hunter of the Society of Leopold until the Embrace at its end. Its DLLs are Prelude II's byte for byte, so its hunter is made of data and scripts, and these work in OpenBL:

- **Faith** is the blood pool under another name. The feed key prays (`alias +feed "OnBeginPraying()"`): the player kneels through a controller NPC, gains a point every two seconds up to 15, and gets up at the second press. Not in combat, nor within 57 units of an NPC.
- **Numina** are disciplines renamed: Faith Heal (Blood Healing), Divine Light (Animalism: it blinds with `SCHED_TROIKA_DO_BLOODYEYE_ACTIVITY`, [scripting/disciplines.md](scripting/disciplines.md)), Shield of Faith (Fortitude) and Holy Sight (Blood Buff, `Corpus_Vampirus`).

What it asked of the engine beyond Prelude II: aliases over the game's own controls ([UI.md](UI.md#the-games-commands)), the player's `GetAngles`, inputs beside keyvalues of the same letters (`Amplitude`, `Frequency`; [scripting/README.md](scripting/README.md#entities)) `func_particle`s that can be switched ([PARTICLES.md](PARTICLES.md#scripted-effects)) and the console's `camera_kill`, which ends its funeral scene ([scripting/camera_tracks.md](scripting/camera_tracks.md#back-to-the-player)). Its character export is found by Prelude II.

The oil rig's beast is an `npc_VHengeyokai`, the class of Zygaena in `ch_fishmarket_1`, and fights as he does ([scripting/zygaena.md](scripting/zygaena.md)): the ghouls that blow up leave props named `fish`, which it throws.

It has been played through from the Society to the Embrace with [`--drive`](#playing-a-mod-through). Character creation from New Game has been checked in the program up to the sheet. Not tried: the containers of the suite and Sapphy's quest to its end.

Faults in its own files ([fixes](#fixes-for-the-preludes)):

- Functions called that exist nowhere: `Inspection` (`OnActivateAuspex`, on every use of Holy Sight), `TurnOffBoulder` (`bp_soc_1`, `bp_soc_4`), `storeTimer` (`bp_soc_4`), `PlayerInWater`, `PlayerWhatever` and `spawnAshKey` (`bp_soc_3`), and `SkipScene_Relay()`, which is an entity (`bp_soc_1`).
- `bp_oilrig.py` uses `ccmd` without having it, when a ghoul bursts within 40 units of the player: the rest of the burst is lost.
- Without effect, as nothing calls them: `bp_bunker.py`'s `GuardDied` (names `blade`, which is not set) and `PcHasRune` (asks for a misspelt item). The map itself looks for the talisman that keeps the Blood Guardians away, by its right name.
- `G.Grünfeld_Bach` in a dialogue: Python 2.1 takes no such letter in a name, so that topic is never offered.
- A prayer refused near an NPC counts as begun: the next press ends it, and the one after that prays.
- Its readme's own: praying stays refused after loading a save made in combat.

## Bloodlines Prelude II

The full mod OpenBL is tried with (the 2026 Early Access build). What its maps and scripts ask of the engine beyond the shipped game is built: see [scripting/reactions.md](scripting/reactions.md#schedules-from-scripts), [scripting/triggers.md](scripting/triggers.md#text-on-the-screen) and [scripting/README.md](scripting/README.md#entities). `config.cfg` is written at the first start, because its scripts read the player's keys from it.

Its own changes to the original's program, which OpenBL does not run:

- `vampire.dll` `0x101f463c`: entities' female sound groups are never used for a female player. OpenBL has none to use; no shipped data names one.
- `client.dll` `0x1018539c`: the inventory's figures show any Brawl weapon by the Brawl feat, not only `item_w_fists`. OpenBL does the same.
- `stats.txt`, a developer's log, is not written.

Its start was gone through in the original on 2026-12-26 (the game with the mod, each of its wizard's three choices taken) and set against OpenBL's, frame by frame:

- **Import a character from Prelude I.** A pop-up says a blank sheet comes and that the character's name is to be typed on it. The sheet reads "NAME: unnamed", every attribute and ability empty, the feats at 1, with the buttons "Auto-Level is Off", Reset Stats, Accept and Cancel. Accept with "unnamed" is refused; with the name of a character Prelude I exported (`Bloodlines_Prelude_I/PlayerCharacterData/<name>.txt`), the intro plays and the game starts with that character's clan, stats, money and quests. Nothing on the sheet shows the import: it happens in the mod's script after Accept.
- **A new character of the seven clans.** The clan list, the gender, then the sheet with the clan's points to spend (the mod's answer resets what the wizard spent).
- **Caitiff Mode.** A pop-up, then a sheet with points to spend and Auto-Spend Points; Accept with points left is refused ("Points Remaining"). The disciplines are picked in the game, on the wheel that comes after the intro.

OpenBL does the three the same way. What differed on the sheet was put right that day ([UI.md](UI.md#character-creation), [scripting/characters.md](scripting/characters.md#the-character-sheet)): the feats of a sheet without attributes, the buttons' words, Reset Stats on the import's sheet, Accept taken with points left, the blue of a feat an effect changes, and the mod's passive Presence, which no feat counted (its `stats.txt` puts effect groups on the discipline's own stat: [stat actions](scripting/characters.md#the-character-sheet)). Left as it is, and not looked into: in the original's frames with the mod (1280 across) the header's Humanity bubbles sit 59 pixels further right, the name is in a box that starts 29 pixels further left, the groups' headings are a little larger, and the body behind the sheet stands smaller and darker than OpenBL draws them from footage of the game without the mod.

**After Accept.** `sp_genesisdevice_1`'s trigger runs the import (`ShouldImport()`), then the Embrace plays (the mod's own cameras, some 19 seconds from Accept to the next map); its end calls `PrepareDisciplineSelection()`, which for a Caitiff starts the discipline wheel and for everyone else calls `ChangeMap(0.5, "intro_genesisdevice", "boogieout")`, and the game goes on at the foot of the stairs in `bp_intro_1`. Both maps also hold a `logic_auto` that starts hidden and calls the same function from `OnMapLoad`. The original never fires it at the map's start ([formats/maps.md](formats/maps.md#level-changes)); OpenBL did until 2026-12-26, so the Embrace was cut off half a second in, and in `bp_intro_1` the second such call asked for the trigger `boogieout`, which only the first map has: the screen faded to black and stayed so, with the HUD over it, on every start of the mod (the user's report). Both are put right: the hidden `logic_auto` waits, and `ChangeMap` without its trigger does nothing, as in the original ([scripting/README.md](scripting/README.md#the-vampire-module)). A save made in the black screen stays black: start the mod's game again. The import's Humanity was 10 where the original gives 7, from the console's `vclan` ([UI.md](UI.md#the-games-commands)); the row of notices the import raises is not shown ([UI.md](UI.md#messages), OpenBL's).

Its four nights and its ending have been played through with [`--drive`](#playing-a-mod-through), in parts, with the story's state set by hand between them. Not tried: the sewer's bum and its side rooms, and the quests of the caitiff, the magazine and the jade statues to their ends.

Faults in its own files, which show in OpenBL as they do in the original ([fixes](#fixes-for-the-preludes)):

- "Sun Set" never says "You managed to enter the L.A. SUN building": nothing calls `la_sun.py`'s `sunQuest2`.
- Functions called that exist nowhere: `HunterKilled` (hub), `GuardsIgnorePC` (`bp_museum_2`), `murderPaperRead` (L.A. Sun), `SabbatPackDead` (`bp_empire_2`), `FireInTheHole` (church; only `FireInTheHole_PartTwo` exists), `MafiaAttacksContintental` (misspelt, Continental); `mb.ToggleBeam` in `bp_museum_1`, where nothing is named `mb`; `cross` in `opium_den.py`'s `ScheherazadeDeath`; `church.py` uses `ccmd` without having it. `HunterKilled`, `MafiaAttacksContintental` and `FireInTheHole` are never reached: what calls them is never switched on.
- Misspelt in dialogue: `CalcFeat("Resaerch")` (`bp_hospital_aaron_cutter.dlg` 242), `Bumstat` (`scheherazade_2.dlg`); in the church's credits, `__main__..ccmd.disconnect`.
- `bp_chateau_1` wants a script that is not there; no map leads to it. Malkavians and Nosferatu are closed off by the mod.
