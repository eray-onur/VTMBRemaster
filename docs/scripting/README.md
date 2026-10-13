# The Python script host

Bloodlines' game logic is Python 2.1, shipped as game data ([formats/python.md](../formats/python.md)). OpenBL runs those scripts unmodified in an embedded CPython 2.1.3 ([ARCHITECTURE.md](../ARCHITECTURE.md), decision 3) and supplies the engine API they call. This page records that API as it has been worked out, and what OpenBL implements of it. The host is `script::PythonHost` (`src/script`); the interpreter build is `cmake/Python21.cmake`.

The evidence is the shipped scripts (what they call, and how), the map entities, and the names, docstrings and error messages in the original server DLL (`dlls/vampire.dll`). The original interpreter is `Bin/vampire_python21.dll`, which reports itself as **2.1.2**.

## The interpreter

CPython 2.1.3 is the last bug-fix release of 2.1 and compiles the same bytecode (magic 60202). OpenBL builds it as a static library with its own `config.h` and module table (`cmake/python21/`). Changes from a stock Windows build:

- **No threads and no dynamic loading.** Scripts run on the simulation thread only.
- **No access to the operating system.** The `nt`/`posix`, `signal`, `msvcrt` and `_locale` modules are left out, and `sys.path` is empty, so Python never opens files itself (see "Modules" below).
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

The original's DLL also holds the format `%s_patch()` next to these strings; what calls it is not known yet.

## Modules

The original imports through the filesystem: Python reads `<game>/python/...` itself and writes `.pyc` files beside the sources (a played GOG install has `vamputil.pyc` next to `vamputil.py`). The `.pyc` files inside the VPKs are not seen by it. The Unofficial Patch overrides scripts by shipping its own `python/` tree.

OpenBL imports through the game's file system instead, so loose files, packs and mod folders layer the same way as every other asset. It never writes. `__import__` is wrapped: a module that is not yet loaded and not built in is looked up in each search directory as `NAME.py` (compiled from source; Windows line ends are accepted), then `NAME.pyc`, and then Python's own import finishes the job. Packages are not used by any script and are not supported.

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
| `ChangeMap(delay, landmark, trigger)` | Changes level after `delay` seconds through the named `trigger_changelevel`, which names the map; the player arrives at `landmark`. | Yes: the trigger's `ChangeLevel` input with the landmark as its parameter ([formats/maps.md](../formats/maps.md#level-changes)) |
| `CreateEntityNoSpawn(classname, origin, angles)` | Creates an entity without spawning it. | Yes |
| `CallEntitySpawn(entity)` | Spawns an entity made by `CreateEntityNoSpawn`. | Yes |
| `SquadSeesPlayer`, `IsPCMalk`, `OneOfSet`, the `*_Open` flags | Named in the DLL; unused by the shipped scripts or not yet understood. | No |

## Entities

Entities reach scripts as objects of one Python class per entity, so `Find("a") is Find("a")` holds. An object made for an entity of an earlier map, or for one that was killed, raises `RuntimeError: game entity has been deleted` (the original's message).

- **Methods** (the original's docstrings): `GetName`, `SetName`, `GetOrigin`, `GetCenter`, `GetAngles`, `GetAngleVectors`, `GetModelName`, `IsAlive` are implemented. `SetOrigin`, `SetAngles` and `SetModel` exist in the original and are not implemented yet.
- **Inputs as methods:** any other capitalised name is the entity's input of that name, delivered at once (`ent.ScriptUnhide()`, `ent.Skin(2)`); the arguments become the parameter. Source matches input names without case, and `hollywood.py` calls `offwork.kill()`, so the inputs every entity takes (`Kill`, `ScriptHide`, `FireUser1`, …) are also recognised in lowercase. The outputs the input fires are queued as usual. Inputs nothing understands are counted by `class.Input` in the host's stats.
- **Fields:** the original's `__getattr__` "gets attributes of C++ object by their keyvalue name". In OpenBL, lowercase names read the entity's keyvalues, as an int, a float, a tuple of three floats, or a string; `skin` is the model's current skin. Assigning sets the keyvalue (`switch.skin = 1` switches the skin). Other fields the original keeps on its C++ objects (`times_talked`, …) raise `AttributeError` until the systems that own them exist.
- **Characters:** the player has a character sheet. Its stats are fields by the original's keyvalue names (`pc.clan`, `pc.base_animalism`, `pc.stealth`), and it has the methods `HasItem`, `GiveItem`, `RemoveItem`, `SetQuest`, `GetQuestState`, `IsMale`, `CurrentMoney`, `GetMasqueradeLevel`, `GiveAmmo`, `AmmoCount` and `SetCamera` and the character inputs (`MoneyAdd`, `HumanityAdd`, `AwardExperience`, …). [characters.md](characters.md) has the details. Entities have `SetDisposition(name, level)` (an NPC's mood; [ANIMATION.md](../ANIMATION.md#faces)). The DLL lists more character methods (`React`, `SeductiveFeed`, `CalcFeat`, `BumpStat`, …); until they exist they are treated as inputs, so a call returns `None` and is counted as unhandled. NPCs have no sheets yet.

## `G`

`G` holds the story state that every map shares and that saves keep: 345 different variables in the shipped scripts (`G.Story_State`, `G.Yukie_Quest`, …), plus the `morgue` dictionary of dead characters that `IsDead` and `MarkAsDead` use. No script sets a variable before reading it, so an unset variable reads as **0**. Assigning `G.morgue` raises an error, as in the original ("morgue cannot directly modified"), and so does assigning `ClearAll`, its method that resets everything (`gclearall` in the console). Saves store the variables as a protocol 0 pickle ([formats/saves.md](../formats/saves.md)); OpenBL does not save or restore them yet.

## What the shipped scripts do in OpenBL today

`openbl-cli sim MAP [--clan NAME] [--female]` runs a map with its level script, the player a new character of that clan, and prints each statement as it runs, with any traceback. In the integration test, one session runs through all 101 maps with a new Malkavian. All 22 level scripts import without errors. In the first 30 seconds of each map 163 statements run; 3 of them raise:

- 1 calls `changeLevelCheck`, which only the Unofficial Patch's `vamputil.py` defines, from `sp_giovanni_3`;
- 2 look up entities the map does not have and call a method on the `None` they get back, which the original would do too: `ghouls_pits2_s_1` in `la_malkavian_3`, and in `hw_jewelry_1`, for Malkavians and Nosferatu only, `studiodoor1-trigger_event`, which `hollywood.py`'s `malkNosCatchAll` expects (it is in `hw_609_1` and `hw_netcafe_1`).
