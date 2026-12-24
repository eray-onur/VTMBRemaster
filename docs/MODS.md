# Mods

How to install, order and make mods for OpenBL. How the original and the community's mod loader mount a mod folder, and what OpenBL does alike, is in [formats/vpk.md](formats/vpk.md#mod-folders). Code: `openbl/vfs/mods.hpp`, `openbl/vfs/game_filesystem.hpp`.

The game without mods is the default; a mod is only ever loaded when asked for.

## Playing

A mod is a folder laid out like `Vampire` (`vdata/`, `python/`, `maps/`, packs, ...). Put it in either place:

- `mods/` in OpenBL's user folder (on Windows `%APPDATA%\OpenBL\OpenBL\mods`), which leaves the game's folder alone;
- beside `Vampire` in the game's folder, where mods for the original go.

```sh
VTMBRemastered_Viewer --mod Unofficial_Patch                          # one mod
VTMBRemastered_Viewer --mod unofficial_patch --mod example.clan       # two, the last on top
VTMBRemastered_Viewer --mod-set "My game" --mod a --mod b             # makes the set "My game" of them, or changes it
VTMBRemastered_Viewer --mod-set "My game"                             # plays it
```

<a id="menu"></a>**From the menu.** With a mod in either place, the main menu has a Mods button: tick the mods, put them in order, name the set if it is to have a name, and click Play. The program starts again with them, and plays the same ones at every plain start until the menu says otherwise. Play with nothing ticked, or `--no-mods` for one run, is the game alone. If mods end the program before its menu shows, the next plain start leaves them out. Code: `vfs::ModList`, `ui::ModsDialog`.

`--mod` takes a mod's id, its folder's name (either case) or a full path.

**Sets.** Each set of mods has saves and settings of its own, in `modsets/<name>/` in the user folder, with its list of mods in `set.txt`. Without `--mod-set`, the same mods in the same order share a folder named after them (`+a+b`). A set starts with the settings of the game without mods. To add a mod to a game under way, name the set: its saves stay with it. Screenshots all go to the user folder's `screenshots/`.

**Files scripts write** also go to the set's folder, in `files/`; the game's and the mods' own files are never changed. What a script can see is in [scripting/README.md](scripting/README.md#files). The console commands and aliases mods use are in [UI.md](UI.md#the-games-commands).

**Saves** record the mods they were made with ([formats/openbl_saves.md](formats/openbl_saves.md)). Loading one with other mods works as far as it can, and the console says what differs. Saves from before the sets do not say, and are all in the user folder's `save/`, so every set's load menu shows them too.

## Load order

The mods load in the order asked, and the last one wins. A mod's manifest can change that:

- what it **needs** loads before it, and is added if it was not asked for;
- what it comes **after** loads before it, if it is played at all.

A mod that is missing, too old, in conflict with another, or in a circle stops the game from starting, with the reason. `openbl-cli` tells the rest:

```sh
openbl-cli mods list                                  # the mods installed
OPENBL_MODS="a;b" openbl-cli mods order               # the order they load in
OPENBL_MODS="a;b" openbl-cli mods conflicts           # what both change, whose is used, and patches that fail
```

Files replace whole files. Where two mods bring different versions of one, what the lower one changed in it is lost, even if they changed different entries; `mods conflicts` lists these. A file replaced by a mod that needs or follows the other is only counted, as it is meant. For the game's tables, a [patch](#patches) avoids this.

## Patches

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
	"+CompletionState"                  //   add another,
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

Selectors can be combined (`Key[A=1][B=2]`), and case does not matter. Use `[#2]` only where nothing else tells entries apart: a mod below may add or remove some.

- An entry that is not found, or that fits several without `[*]`, is left out and reported, in the console and by `mods conflicts`. The rest of the patch still applies. A patch that is not proper KeyValues is left out whole.
- All entries of one patch are looked up in the table as it was before that patch.
- Patches apply in load order to the table of the highest mod that brings it whole, or the game's. A patch of a mod below that one is lost, and reported.
- Where two mods set the same entry differently, the later one's is used, and `mods conflicts` lists it.
- Only the text a patch names changes. `vdata/system/experience_table.txt` is not KeyValues and cannot be patched, nor can files outside `vdata/`.

Patches are OpenBL's: the original ignores the `patches/` folder.

## The manifest

`openbl_mod.txt` in the mod's folder, KeyValues as in the game's own files. Only `id` is required.

```
"Mod"
{
	"id"          "example.clan"      // Letters, digits, '.', '_' and '-'. Never change it: saves and other mods use it.
	"name"        "An Example Clan"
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

## A new clan

A clan can be added without touching the game's: [examples/example_clan](examples/example_clan) is a whole mod that does it. Copy the folder to `mods/` to play it.

- **The clan** is a `ClanData` template in a file of its own, `vdata/system/clandoc_<name>.txt`; every `clandoc*.txt` is read. `"Playable" "1"` in its `General` block (OpenBL's) offers it at character creation. Give `TemplateName` and `Clan` names no other mod has. Saves keep the clan by its `TemplateName`; loaded without the mod, the character has none.
- **Its bonus and penalty** are the trait effect group its `ClanEffect` names, added by a [patch](#patches) of `traiteffects000.txt`.
- **Autolevel** buys from the two templates it names, added to `levelingtemplate_000.txt`.
- **The questions** of character creation lead to it by a `ClanNode` in `charcreatewizard.txt`, with a `Popup` in each of the three help groups for its texts.
- **The sheet's help** takes its second lines from `<Clan>StatCategoryLine2` in `strings.txt`, if there is one.

Scripts see the clan's number in `pc.clan`: its template's place among all of them, from 9 on for added ones. It depends on the mods played, so do not write it down in a script. The game's own dialogue has lines for its seven clans only.

## New ammunition

A weapon's `Ammo_Type` may be a name the game has not. The most of it the player carries is the cvar `sk_max_<Ammo_Type>` in `cfg/skill1.cfg`.

## The community loader's plugins

The mods' own code for the original's program does not run in OpenBL. What the plugins that come with the Unofficial Patch are for:

| Plugin | In OpenBL |
| --- | --- |
| `console-pause-fix`, `subtitle-pause-fix`, `cutscene-subtitle-background-fix`, `uhd-list-fix`, `model-loader-fix`, and `loader.ini`'s memory, path, history, LOD, refresh rate, focus and widescreen fixes | not needed: faults of the original's program |
| `history-stat-reset-fix` | creation starts the character over at each change of history, clan or sex |
| `container-stack-fix` | see [scripting/containers.md](scripting/containers.md) |
| `vtmb-tweaks`: `bStackableWeapons`, `bEnableAltF4`, `bFixDoorsAtHighFPS` | `is_stackable` counts for weapons too; Alt+F4 quits; doors do not depend on the frame rate |
| `vtmb-tweaks`: `bNoCorpseDespawn`, `bNoTracers`, `bNPCsDropAllWeapons`, `bNoDoorAutoClose`, `bNonSolidRagdolls` | not offered: they change the game |
| `griffith-frenzy-werewolf-fix`, `protean-improved` | not offered: they change the game |

## Bloodlines Prelude I

The first part (v1.8), whose player is a hunter of the Society of Leopold until the Embrace at its end. Its DLLs are Prelude II's byte for byte, so its hunter is made of data and scripts, and these work in OpenBL:

- **Faith** is the blood pool under another name. The feed key prays (`alias +feed "OnBeginPraying()"`): the player kneels through a controller NPC, gains a point every two seconds up to 15, and gets up at the second press. Not in combat, nor within 57 units of an NPC.
- **Numina** are disciplines renamed: Faith Heal (Blood Healing), Divine Light (Animalism: it blinds with `SCHED_TROIKA_DO_BLOODYEYE_ACTIVITY`, [scripting/disciplines.md](scripting/disciplines.md)), Shield of Faith (Fortitude) and Holy Sight (Auspex).

What it asked of the engine beyond Prelude II: aliases over the game's own controls ([UI.md](UI.md#the-games-commands)), the player's `GetAngles`, inputs beside keyvalues of the same letters (`Amplitude`, `Frequency`; [scripting/README.md](scripting/README.md#entities)) and `func_particle`s that can be switched ([PARTICLES.md](PARTICLES.md#scripted-effects)). Its character export is found by Prelude II.

The oil rig's beast is an `npc_VHengeyokai`, the class of Zygaena in `ch_fishmarket_1`, and fights as he does ([scripting/zygaena.md](scripting/zygaena.md)): the ghouls that blow up leave props named `fish`, which it throws.

Faults in its own files:

- Functions called that exist nowhere: `Inspection` (`OnActivateAuspex`, on every use of Holy Sight), `TurnOffBoulder` (`bp_soc_1`, `bp_soc_4`), `storeTimer` (`bp_soc_4`), `PlayerInWater`, `PlayerWhatever` and `spawnAshKey` (`bp_soc_3`), and `SkipScene_Relay()`, which is an entity (`bp_soc_1`).
- `bp_bunker.py`'s `GuardDied` names `blade`, which is not set, so the metro guard drops no key. `bp_oilrig.py` calls `ccmd` without having it, when a ghoul bursts within 40 units of the player.
- `bp_bunker.py`'s `PcHasRune` asks for an item misspelt (`item_p_occultgargoyle_talisman`), so the Blood Guardians always come.
- `G.Grünfeld_Bach` in a dialogue: Python 2.1 takes no such letter in a name, so that topic is never offered.
- A prayer refused near an NPC counts as begun: the next press ends it, and the one after that prays.
- Its readme's own: praying stays refused after loading a save made in combat.

## Bloodlines Prelude II

The full mod OpenBL is tried with (the 2026 Early Access build). What its maps and scripts ask of the engine beyond the shipped game is built: see [scripting/reactions.md](scripting/reactions.md#schedules-from-scripts), [scripting/triggers.md](scripting/triggers.md#text-on-the-screen) and [scripting/README.md](scripting/README.md#entities). `config.cfg` is written at the first start, because its scripts read the player's keys from it.

Its own changes to the original's program, which OpenBL does not run:

- `vampire.dll` `0x101f463c`: entities' female sound groups are never used for a female player. OpenBL has none to use; no shipped data names one.
- `client.dll` `0x1018539c`: the inventory's figures show any Brawl weapon by the Brawl feat, not only `item_w_fists`. OpenBL does the same.
- `stats.txt`, a developer's log, is not written.

Faults in its own files, which show in OpenBL as they do in the original:

- Functions called that exist nowhere: `HunterKilled` (hub), `GuardsIgnorePC` (`bp_museum_2`), `murderPaperRead` (L.A. Sun), `SabbatPackDead` (`bp_empire_2`), `FireInTheHole` (church; only `FireInTheHole_PartTwo` exists), `MafiaAttacksContintental` (misspelt, Continental); `mb.ToggleBeam` in `bp_museum_1`, where nothing is named `mb`; `cross` in `opium_den.py`'s `ScheherazadeDeath`.
- Misspelt in dialogue: `CalcFeat("Resaerch")` (`bp_hospital_aaron_cutter.dlg` 242), `Bumstat` (`scheherazade_2.dlg`); in the church's credits, `__main__..ccmd.disconnect`.
- `bp_chateau_1` wants a script that is not there; no map leads to it. Malkavians and Nosferatu are closed off by the mod.
