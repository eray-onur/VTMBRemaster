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

`--mod` takes a mod's id, its folder's name (either case) or a full path.

**Sets.** Each set of mods has saves and settings of its own, in `modsets/<name>/` in the user folder, with its list of mods in `set.txt`. Without `--mod-set`, the same mods in the same order share a folder named after them (`+a+b`). A set starts with the settings of the game without mods. To add a mod to a game under way, name the set: its saves stay with it. Screenshots all go to the user folder's `screenshots/`.

**Saves** record the mods they were made with ([formats/openbl_saves.md](formats/openbl_saves.md)). Loading one with other mods works as far as it can, and the console says what differs. Saves from before the sets do not say, and are all in the user folder's `save/`, so every set's load menu shows them too.

## Load order

The mods load in the order asked, and the last one wins. A mod's manifest can change that:

- what it **needs** loads before it, and is added if it was not asked for;
- what it comes **after** loads before it, if it is played at all.

A mod that is missing, too old, in conflict with another, or in a circle stops the game from starting, with the reason. `openbl-cli` tells the rest:

```sh
openbl-cli mods list                                  # the mods installed
OPENBL_MODS="a;b" openbl-cli mods order               # the order they load in
OPENBL_MODS="a;b" openbl-cli mods conflicts           # files both bring, and whose is used
```

Mods replace whole files. Where two bring different versions of one, what the lower one changed in it is lost, even if they changed different entries; `mods conflicts` lists these. A file replaced by a mod that needs or follows the other is only counted, as it is meant.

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
