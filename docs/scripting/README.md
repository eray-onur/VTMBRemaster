# The Python script host

Bloodlines' game logic is Python 2.1, shipped as game data ([formats/python.md](../formats/python.md)). OpenBL runs those scripts unmodified in an embedded CPython 2.1.3 ([ARCHITECTURE.md](../ARCHITECTURE.md), decision 3) and supplies the engine API they call. This page records that API as it has been worked out, and what OpenBL implements of it. The host is `script::PythonHost` (`src/script`); the interpreter build is `cmake/Python21.cmake`.

The evidence is the shipped scripts (what they call, and how), the map entities, and the names, docstrings and error messages in the original server DLL (`dlls/vampire.dll`). The original interpreter is `Bin/vampire_python21.dll`, which reports itself as **2.1.2**.

## The interpreter

CPython 2.1.3 is the last bug-fix release of 2.1 and compiles the same bytecode (magic 60202). OpenBL builds it as a static library with its own `config.h` and module table (`cmake/python21/`). Changes from a stock Windows build:

- **No threads and no dynamic loading.** Scripts run on the simulation thread only.
- **No access to the operating system.** The `posix`, `signal`, `msvcrt` and `_locale` modules are left out, and `sys.path` is empty, so Python never opens files itself. Modules come through the game's file system (see "Modules" below), and `open`, `execfile` and `nt` (Windows Python's file system module) work on the game's folder as OpenBL shows it to scripts, with what they write kept apart (see "Files" below).
- **Built-in modules:** `array`, `binascii`, `cmath`, `cPickle`, `cStringIO`, `errno`, `gc`, `marshal`, `math`, `md5`, `new`, `operator`, `sha`, `strop`, `struct`, `time`, `xreadlines`, `_codecs`, `_weakref`, `imp`. The shipped scripts import `math`, `time`, `strop`, `struct` and `marshal`. The original builds in the standard 2.1 Windows set, which adds the old regular expression engines (`pcre`, `regex`) and media modules (`audioop`, `imageop`, `rgbimg`, `rotor`); no shipped script uses them.
- **Integers:** on Windows `long` stays 32 bits on x64, so ints, their overflow (`OverflowError` in 2.1) and string hashes, and with them dictionary order, match the 32-bit original. A 64-bit Linux build (untested) has 64-bit ints, and dictionaries may iterate in a different order there.
- **A stack check on 64-bit.** Python 2.1 only checks for stack overflow on 32-bit Windows, and its recursion limit alone does not keep the C stack safe: at the default of 1000, recursion through `__repr__` overflows a 1 MB stack even in an optimised build (debug builds overflow at about 600 plain calls). OpenBL's check (`cmake/python21/stackcheck.c`) compares the stack pointer with the thread's stack bounds, every 10 calls and in `repr`, `str` and comparisons. With less than 256 KB left, Python raises `MemoryError` instead of crashing. Runaway recursion therefore ends in that error or in the usual `RuntimeError` at depth 1000.
- `SystemExit` is reported instead of ending the process.

Python 2.1 keeps its state in process globals, so there is one host at a time. As in the original, it lives for the whole session: modules imported on one map, and their globals, are still there on the next.

## Start-up

`vampire.dll` sets the interpreter up once, then once per map. OpenBL does the same, in this order:

1. The module search path gets `python/` and `python/lib/` (the original appends `<game>/python/` and `<game>/python/lib/` to `sys.path`).
2. The engine's module, `vampire`, is created (below).
3. `G`, the global variables object, is put in `__main__`.
4. In `__main__`: `import __main__`, `from vampire import *`, `from vamputil import *`.
5. **Per map:** worldspawn's `levelscript` key names the map's module (`santamonica` on 16 maps, `downtown` 14, `hollywood` 13, … 22 names; 9 maps have none). `python/<levelscript>/` joins the search path and `from <levelscript> import *` runs in `__main__`. A module is imported only once per session, so later maps with the same level script copy its names into `__main__` again without running its top level again. One map, `sm_tattoo`, names `levelscript`, which is the file `python/levelscript.py`.

6. **The map's own function.** With the level script imported, `<map>_patch()` runs in `__main__`, the map's name in lowercase, once the map is as it is to be (`LevelInitPostEntity`, `0x1019a7a5`): as the map is entered and as a save is loaded in it. Vanilla defines one, `hw_warrens_5_patch`, which only sets a flag; the Unofficial Patch and Bloodlines Prelude II have them for most of their maps (Prelude's item lists come from there). OpenBL: `Session::patch`, since 2026-12-24. *OpenBL's:* a map without one is passed over quietly, where the original prints a `NameError`. Test: "Level scripts: a map's own _patch function" in `tests/test_session.cpp`.

## Modules

The original imports through the filesystem: Python reads `<game>/python/...` itself and writes `.pyc` files beside the sources (a played GOG install has `vamputil.pyc` next to `vamputil.py`). The `.pyc` files inside the VPKs are not seen by it. The Unofficial Patch overrides scripts by shipping its own `python/` tree.

OpenBL imports through the game's file system instead, so loose files, packs and mod folders layer the same way as every other asset. It never writes. `__import__` is wrapped: a module that is not yet loaded and not built in is looked up in each search directory as `NAME.py` (compiled from source; Windows line ends are accepted), then `NAME.pyc`, and then Python's own import finishes the job. Packages load the same way: a directory with `__init__.py` (any search directory's, after the plain modules of that name), its submodules from that directory (a dotted name part by part, and the names of a `from … import` that are submodules), and, as Python 2 resolves a bare name from inside a package, the importing package's own submodule of that name before a top-level module. No shipped script uses packages; the Unofficial Patch's `vamputil.py` imports its `zvtool` package, whose modules import each other by their bare names.

## Files

The shipped scripts open no files. Mods' do, with paths from the game's folder (the original's working directory): the Unofficial Patch copies `kb_act.lst` for its hunter mode and rewrites the haven computer's text (`fileutil.py`), and Bloodlines Prelude rebinds keys in `cfg/config.cfg` and hands a character from its first part to its second in a Python file. In OpenBL a script sees the game's folder and nothing else of the computer, and it changes no file of the game's or of a mod's. Code: `vfs::ScriptFiles` (the paths), `src/script/python_files.cpp` (Python's side).

- **Paths** are relative to a made-up `C:\Game` (`nt.getcwd()`), which has the loose files of `Vampire` and of every mod folder. A path that leaves it, and Windows' device names (`nul`, `com1`), are refused with the usual `IOError` or `OSError`.
- **Writing** goes to `files/<folder>/...` (lower case) in the set's folder ([MODS.md](../MODS.md#playing)). What is there stands over the game's file of that name, for scripts and for the game itself, so a rewritten `kb_act.lst` or terminal text is used. A file may have 64 MB and a set's files 256 MB in all. Deleting those files undoes what the scripts wrote.
- **Other sets:** a file another set wrote into a mod's folder is seen too, read only, if that mod is not played now. So Prelude II finds what Prelude I exported. That mod's `cfg/config.cfg` reads as the settings of the set that plays it (the latest written, if several do), as the original keeps each mod's settings in its own folder: Prelude II's import copies the player's key bindings from Prelude I's. Until 2026-12-26 it got the file the mod ships there, its makers' bindings. Code: `vfs::played_folder_of`, `ScriptFiles::Options::other_configs`.
- **The settings:** the played folder's `cfg/config.cfg` reads as the player's settings. A script may write it, and the game then takes it with `exec`. `save/` is not shown to the game from the scripts' files.
- **Python's side:** `open` gives a file object held in memory, saved at `flush`, `close` or when it is dropped. `nt` has `getcwd`, `stat`, `listdir`, `access`, `mkdir`, `rmdir`, `remove`, `unlink` and `rename`; `chdir`, `chmod`, `system` and the rest raise `OSError`. Of `imp`'s loaders only `load_source` works; the others raise `ImportError`. `reload` does not bring the disk's functions back.

Tests: `tests/test_script_files.cpp`.

## Statements

Map entity outputs carry a Python statement in their sixth field ([formats/maps.md](../formats/maps.md#entities)): 1,621 connections in the shipped maps, 772 different statements. The simulation queues them with the output's delay and the host runs each in `__main__`'s namespace when it comes due. They call level-script functions (`spawnCopCar(1)`, `resetHos()`), set or test `G` variables, or call engine functions (`__main__.FindPlayer()`). None refers to the caller or activator.

Dialogue conditions and actions (`.dlg`) and choreography events are Python too. They need the dialogue system, and the scripts expect `npc` and `pc` in `__main__` while they run (`vamputil` reads both from there).

## The `vampire` module

Every name below is imported into `__main__`, so scripts call them bare or as `__main__.Name`.

| Function | What it does | OpenBL |
|---|---|---|
| `FindEntityByName(name)` | The entity with that targetname, or `None`. The original's docstring calls several matches an error. | Yes: names compare without case and may end in `*`; with several matches it warns and returns the first. |
| `FindEntitiesByName(name)` | A list of the entities with that name. | Yes |
| `FindEntitiesByClass(classname)` | A list of the entities of that class. | Yes |
| `FindPlayer()` | The player, or `None` before one is spawned. | Yes |
| `ScheduleTask(delay, statement)` | Runs a statement after `delay` seconds (41 calls in the scripts). | Yes, through the simulation's event queue |
| `ChangeMap(delay, landmark, trigger)` | Fades the screen to black over `delay` seconds (kept within 0.1 and 10; `CBasePlayer`'s side, 0x1023c760), then changes level through the named `trigger_changelevel`, which names the map; the player arrives at `landmark`. | Yes: the trigger's `ChangeLevel` with the landmark as its parameter, a call that reaches a hidden trigger too ([formats/maps.md](../formats/maps.md#hidden-entities)) |
| `CreateEntityNoSpawn(classname, origin, angles)` | Creates an entity without spawning it. | Yes |
| `CallEntitySpawn(entity)` | Spawns an entity made by `CreateEntityNoSpawn`. | Yes |
| `ccmd.NAME = "ARGS"` | Runs the console command NAME with those arguments (`__main__.ccmd.holster = ""`; the Unofficial Patch's `vamputil.py` runs its `cfg/autoexec.cfg` aliases so: `c.Lost = ""`, `c.incVision = ""`, `ccmd.npc_ignore_player = 1`). | The line queues for the game (`PythonHost::take_console_commands`); the CLI's `sim` lists them. The program runs it on its console ([UI.md](../UI.md#the-games-commands)): commands, cvars, and the aliases of the mods' `autoexec.cfg` and `user.cfg`; what it does not know it reports |
| `ccmd.NAME` (read) | Runs the console command NAME with no arguments (`engine.dll` `0x200da640`): `sp_genesisdevice_1`'s trigger runs `ccmd.createplayer`. The original then returns NULL with no exception set, which Python reports as a `SystemError` once the command is queued | Queued the same way; OpenBL returns `None` |
| `cvar.NAME`, `cvar.NAME = VALUE` | A console variable, read and set (the patch's `cvar.sv_runscale = 1.2`, `cvar.feedvision = 0`, `__main__.cvar.name` for the player's name). | A table (`set_cvar`, `cvar`), names without case, kept up to date from the console's cvars. As in the original (`engine.dll` `0x200da690`) a read gives an int, a float or a string, by the text (OpenBL's: only if all of it is a number, where the original takes "3rd" for 3). Setting one also sets the console's. An unknown name raises `AttributeError`; the program sets `name` to the character's |
| `IsPCMalk()` | 1 if the player is Malkavian, otherwise 0; `None` with no player (`0x10196bb0`: the player's character template against `Player_Malkavian`). Nine news stories test it ([news.md](news.md)). | Yes, by the player's clan |
| `OneOfSet(which, of)` | 1 for one of `of` choices a frame ([formats/dialogue.md](../formats/dialogue.md)). | Yes |
| `SquadSeesPlayer(name)` | 1 if an NPC within 4096 units of the player, in the squad of that name, has the player in its view cone (`0x10196f30`; no line of sight asked). No shipped script calls it. | Yes ([squads.md](squads.md#entities-and-script)) |
| the `*_Open` flags | Named in the DLL; unused by the shipped scripts or not yet understood. | No |

## Entities

Entities reach scripts as objects of one Python class per entity, so `Find("a") is Find("a")` holds. An object made for an entity of an earlier map, or for one that was killed, raises `RuntimeError: game entity has been deleted` (the original's message).

- **Methods** (the original's docstrings): `GetName`, `SetName`, `GetOrigin`, `GetCenter`, `GetAngles`, `GetAngleVectors`, `GetModelName`, `IsAlive`, `SetModel`, `SetOrigin` and `SetAngles` are implemented. `GetAngles` gives the angles in the world now: the map's turned by the entity's motion (a brush entity's as the map has them); the player's are the view's, the pitch held to 90 either way (`CPlayerMove::FinishMove`, `0x10186d57`) and the yaw from -180 to 180, which the tutorial's `jackflashChopshopOffice` (45 to 135) and `jackflashChopshopDoor` ask for. Until 2026-12-24 the player's were always 0. `GetCenter` is the middle of the entity's box, as the original's (`0x10197280` returns the virtual at +0x300, `WorldSpaceCenter`): an NPC's hull's, a model's box's, a brush's; with no box, the origin. Until 2026-12-25 OpenBL gave an NPC's or a prop's origin, the NPC's feet, so Prelude I's bursting ghouls threw their pieces from the floor.
- **`SetModel(path)`** (`vampire.dll` `0x101977a0`) precaches the model and sets it only if it loads (`PrecacheModel` above 1): a model the game does not have changes nothing (`World::set_model`). The level scripts call it 185 times: the Embrace dresses the sire and the stakers by the player's clan and sex (`theatre.py`'s `courtroomSire`, 105 calls in all) and the understudy in the player's model; Heather changes clothes; Tourette becomes Therese; the serial killer takes his beast form; the regent's guards become a Nosferatu for some clans (`chooseCamarilla`). The renderers swap the model (`CharacterRenderer::set_model`, `PropRenderer::set_entity_model`): an NPC keeps where it stands and how it is lit, and gets its new model's pose, idle, faces and cloth, the weapon in its hands fitted to the new bones; its melee moves are read from the new model (`NpcCombat::refit`). A loaded game's models (saves keep them) are put on as its map's scene starts. *Not built:* a prop's collision stays its old model's (no script sets one after the prop has spawned).
- **`SetOrigin((x, y, z))`** and **`SetAngles((pitch, yaw, roll))`** (`0x101975e0`, `0x101976b0`: `CBaseEntity::SetAbsOrigin` and `SetAbsAngles`) put the entity there, and turn it, in the world, by its motion (in its parent's frame if a parent carries it); `SetAngles` keeps its origin where it is. The player is moved by its feet, or turned by its view. The scripts move a note to where Phil stands (`santamonica.py`) and the placed bomb's prop to the bomb's place (`ventrue.py`, `demo.py`). *OpenBL's:* a physics body moves with its entity and wakes (the original's `SetAbsOrigin` leaves a VPhysics object where it was). Tests: `tests/test_script.cpp` "scripts remodel, move and turn entities"; `tests/test_session.cpp` "the Embrace dresses the sire and the stakers".
- **Inputs as methods:** any other capitalised name is the entity's input of that name, delivered at once (`ent.ScriptUnhide()`, `ent.Skin(2)`); the arguments become the parameter. Source matches input names without case, and `hollywood.py` calls `offwork.kill()`, so the inputs every entity takes (`Kill`, `ScriptHide`, `FireUser1`, …) are also recognised in lowercase. The outputs the input fires are queued as usual. A hidden entity takes none but `ScriptUnhide`, as from the map ([formats/maps.md](../formats/maps.md#hidden-entities)). Inputs nothing understands are counted by `class.Input` in the host's stats.
- **The `Character` class:** `__main__.Character` is a Python class whose attributes every entity answers to (the original's entities are instances of such classes): a function set on it is a method of the entity. The Unofficial Patch's `vamputil.py` adds `Character.Near` so. OpenBL has one entity class, so the attributes reach every entity, not only characters.
- **Fields:** the original's `__getattr__` "gets attributes of C++ object by their keyvalue name". In OpenBL, lowercase names read the entity's keyvalues, as an int, a float, a tuple of three floats, or a string; `skin` is the model's current skin. A name is looked up case and all (`0x10195940`): `env_shake`'s `amplitude` is its keyvalue and `Amplitude(2)` the input. Maps spell some keys otherwise than the original's fields, so OpenBL matches lowercase names in any case, capitalised ones only exactly. Assigning sets the keyvalue (`switch.skin = 1` switches the skin). Other fields the original keeps on its C++ objects (`times_talked`, …) raise `AttributeError` until the systems that own them exist.
- **Characters:** the player has a character sheet. Its stats are fields by the original's keyvalue names (`pc.clan`, `pc.base_animalism`, `pc.stealth`), and it has the methods `HasItem`, `GiveItem`, `RemoveItem`, `SetQuest`, `GetQuestState`, `IsMale`, `CurrentMoney`, `GetMasqueradeLevel`, `GiveAmmo`, `AmmoCount`, `SetCamera`, `CalcFeat`, `BumpStat`, `SeductiveFeed` ([feeding.md](feeding.md#seduction)), `IsFollowerOf` and `HasWeaponEquipped` ([followers.md](followers.md#the-scripts-tests); NPCs answer those two as well) and the character inputs (`MoneyAdd`, `HumanityAdd`, `AwardExperience`, …). [characters.md](characters.md) has the details. Entities have `SetDisposition(name, level)` (an NPC's mood; [ANIMATION.md](../ANIMATION.md#faces)). The DLL lists more character methods (`React`, `DialogDiscipline`, …); until they exist they are treated as inputs, so a call returns `None` and is counted as unhandled.
- **NPCs' stats** are fields by the same names (`npc.base_vhealth`, the damage it has taken; `npc.base_bloodpool`), read from its sheet after its keyvalues, and `BumpStat` raises them.
- **`SetExpression(name, delay=0, fade_in=0.25, seconds=9999, fade_out=0.25, weight=1)`** (`0x10197ce0`): an expression on an NPC's face over its disposition's. *OpenBL's:* the fades and the weight are the face's own.
- **`npc_VFrenzyShadow`**: while the player's frenzy lasts there is one to find, as in the original, where it is the NPC that drives the player ([frenzy.md](frenzy.md)). *OpenBL's:* it has no body and no stats of its own. Mods' `OnFrenzyBegin` raises its Strength, Stamina and Wits by what the clan's `FrenzyEffect` gives; OpenBL has that effect in force on the player, so `BumpStat` on it does nothing.

## `G`

`G` holds the story state that every map shares and that saves keep: 345 different variables in the shipped scripts (`G.Story_State`, `G.Yukie_Quest`, …), plus the `morgue` dictionary of dead characters that `IsDead` and `MarkAsDead` use. No script sets a variable before reading it, so an unset variable reads as **0**. Assigning `G.morgue` raises an error, as in the original ("morgue cannot directly modified"), and so does assigning one of its methods ("Cannot set method of PyDataManager").

The original's object is `vampire.dll`'s `PyDataManager` (its type at `0x1058fa08`; made with `InitMode` 0 and put in `__main__` at `0x1019a4b6`), and OpenBL's has what it has:

- `G.ClearAll()` (`0x1019b7b0`) forgets the variables but not the morgue (`gclearall` in the console). `G.keys()` (`0x1019b7e0`) lists their names.
- `G.InitMode` is a number kept on the object, 0 at the start; it cannot be deleted. No shipped script reads it.
- It is a mapping too (`0x1058f9f8`): `G["name"]` reads and writes as `G.name` does, any key but a string reads as 0, and `len(G)` counts the variables. `temple.py` sets the idols' `G["tpl3_" + idol + "_final"]`, and `tutorial.py`'s `saveState` and its reset copy every variable with `G.keys()` and `G[k]` after each talk with Jack (`DialogPostProcess`). Until 2026-12-06 OpenBL's `G` had none of this, and both raised.

Saves store the variables as a protocol 0 pickle ([formats/saves.md](../formats/saves.md)); OpenBL does not save or restore them yet.

## What the shipped scripts do in OpenBL today

`openbl-cli sim MAP [--clan NAME] [--female]` runs a map with its level script, the player a new character of that clan, and prints each statement as it runs, with any traceback. In the integration test, one session runs through all 101 maps with a new Malkavian. All 22 level scripts import without errors. In the first 30 seconds of each map 163 statements run; 3 of them raise:

- 1 calls `changeLevelCheck`, which only the Unofficial Patch's `vamputil.py` defines, from `sp_giovanni_3`;
- 2 look up entities the map does not have and call a method on the `None` they get back, which the original would do too: `ghouls_pits2_s_1` in `la_malkavian_3`, and in `hw_jewelry_1`, for Malkavians and Nosferatu only, `studiodoor1-trigger_event`, which `hollywood.py`'s `malkNosCatchAll` expects (it is in `hw_609_1` and `hw_netcafe_1`).
