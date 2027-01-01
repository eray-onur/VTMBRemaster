# Modding plan (2026-12-31; agreed; M1 to M4 built, and of M9 the elements that show, the windows and changes to the HUD)

What would bring OpenBL's mods ([MODS.md](MODS.md)) closer to what Bethesda's games allow: many small mods by different people, played together, each with its own scripts, settings and saved state. And how older mods, made for the original, keep their place beside them.

## Rules

- **Without mods the game is as it is now.** Everything here does nothing until a mod asks for it.
- **Legacy mods play as in the original.** Nothing here changes how they load or run; what is new is for mods made for OpenBL.
- **No program code in mods.** A mod is data and Python inside the game's sandbox, so it cannot touch the computer and an update of OpenBL does not break it. Script extenders and their plugins are what breaks in Bethesda's games at every update.
- **Text files, one job each,** that the mod check and the mod editor can read.
- **A mod's mistake costs that mod, not the game:** it is reported with the mod's name, and the game goes on.

## What there was at the start

Better than in Bethesda's games: patches change single entries, script functions, dialogue lines and map entities, so two mods can share a file without a merged patch. In Skyrim the last mod to touch a record wins all of it, which is why tools such as Bashed Patch and Mator Smash exist. Each set of mods has its own saves and settings, and a mod can be checked without playing.

Missing:

1. **A mod cannot follow what happens** (a kill, a bite, a new map) but by replacing the game's functions, and two mods that replace the same one shut each other out, unseen by `mods conflicts`.
2. **It has no place of its own in a save.** All share `G`, where names can clash.
3. **It has no settings** the player can change in the game.
4. **"All hunters" cannot be said.** [Hunters of Faith](MODS.md#hunters-of-faith) names templates one by one in three files, and misses any a legacy mod adds.
5. **Conflicts show only on the command line.**
6. **The two kinds of mod are told apart, but hardly shown.** A mod without `openbl_mod.txt` is taken for one made for the original. The menu says so only in the details of the mod selected, and the list mixes both.
7. **The wrong order loses changes.** A patch is lost if a mod lower in the list brings the same file whole. Clan Quest Mod brings 553 table files, and any an OpenBL mod above it patches is lost: one of Hunters of Faith's three. Only `mods conflicts` says so.

## Items

Sizes: S a small round, M a round of its own, L several.

### M1. Legacy mods and OpenBL mods (S to M). Built: [MODS.md](MODS.md#kinds)

**Two kinds, decided in one place** (`ModInfo::kind`), and asked for by everything else:

- **Legacy:** made for the original. Any mod without a manifest, and one whose manifest says `"made_for" "original"`, so that an author can give an old mod a name, a version and needs without its becoming something else.
- **OpenBL:** has a manifest and does not say that.

All six older mods tried so far come out as Legacy with no change to their folders: the Unofficial Patch, Clan Quest Mod, The Final Nights, Antitribu and both Preludes. The two Preludes' fixes and Hunters of Faith come out as OpenBL.

| | Legacy | OpenBL |
| --- | --- | --- |
| Loads | first | after the legacy ones |
| Files | as now | as now, with patches |
| Its dlls | not run, and the menu says so | has none; the check calls them a mistake |
| The folder played, `sys.moddir`, its `config.cfg` | as now | never takes that place from a legacy mod |
| Events, settings, group rules (M2 to M4) | not read | yes |
| The mod check | mistakes in it are listed as the mod's own, for information | as now |
| Mod editor | opened to look at; changes go into a new OpenBL mod that needs it | edited |
| Packed for sharing | only with a manifest, as now | yes |

**In the menu,** two groups under headings of their own, in the order they load:

```
  MADE FOR THE ORIGINAL GAME
  [x] Clan Quest Mod                4.1     Legacy
  [ ] The Final Nights              1.6     Legacy
  [ ] Bloodlines Prelude II                 Legacy
  MADE FOR OPENBL
  [x] Hunters of Faith              1.0
  [ ] Prelude II: Fixes             1.2     needs Bloodlines Prelude II
```

(The versions of the legacy mods are examples.) *Move up* and *Move down* stay within a group. The details say in plain words what does not run and what the mod is.

**Proper names.** A legacy mod is listed by its folder today: "CQM", "tfn". A short list shipped with OpenBL gives the known ones their name and author, recognised by the folder's name and a file only that mod has. A version is shown only where the mod's readme says it for certain, and only shown: saves and other mods' needs do not go by it. An unknown mod keeps its folder's name. Nothing is written into a mod's folder.

**Two big ones at once.** Ticking two legacy mods that both bring the same scripts or tables whole shows a warning, not a refusal: "Both change most of the game; the lower one wins." The Unofficial Patch under another is a common wish, and Clan Quest Mod has its own copy of it.

**Sets made before** keep their order, as a set without a name is found by it, and its saves with it. If an OpenBL mod stands above a legacy one in such a set, the console says what is lost, and the menu puts it right at the next Play and says so.

*Risk:* a mod for OpenBL whose author forgot the manifest counts as Legacy; the check says so if it finds a `patches/` folder.

### M2. Events, and a script and saved data for each mod (L). Built: [MODS.md](MODS.md#events)

(As built the events and the two functions that decide have a few other names and values than planned here: MODS.md has them. Removing a mod's data from a save by the command line is not built.)

A mod's `openbl/main.py` is a module of its own, so names in two mods never clash. It is loaded once the game's scripts are, and defines functions by name for what it wants to hear of:

```python
# openbl/main.py
def on_npc_died(npc, killer, how):
    if killer is FindPlayer() and npc.clan == "Tzimisce":
        data["fiends"] = data.get("fiends", 0) + 1
        if data["fiends"] == settings["fiends_needed"]:
            killer.AwardExperience("fiend_hunter")
```

(A sketch; the names may change.) Every mod's function is called, in load order.

| | |
| --- | --- |
| The game | `on_new_game`, `on_loaded(version)`, `on_map(map, first_visit)`, `on_map_left` |
| People | `on_npc_seen` (one comes into being), `on_hurt(victim, attacker, weapon, amount)`, `on_npc_died(npc, killer, how)`, `on_fight_began`, `on_fight_ended` |
| The player | `on_fed(victim, blood)`, `on_discipline(name, level)`, `on_item(item, gained)`, `on_item_used`, `on_quest(quest, state)`, `on_humanity`, `on_masquerade`, `on_frenzy`, `on_experience` |
| Things | `on_used(entity)`, `on_talk(npc)`, `on_talk_ended` |
| Time | `after(seconds, function)`, kept in saves; no function called every frame |

- **After the fact.** Events are queued and delivered when the game's step is done, so a mod never kills someone in the middle of the blow that is being worked out.
- **Two that decide,** as the second part: `may_use(entity)`, which can refuse, and `damage(victim, attacker, weapon, amount)`, which gives back another amount. These are called at once and may change nothing else.
- **`data`** is the mod's own dictionary, saved with the game as `G` is (numbers, strings, lists). It stays in the save if the mod is taken out, so that putting it back works, and `openbl-cli` can remove it. A mod with a newer version gets `on_loaded` with the old one, to bring its data up to date.
- **Mistakes:** an error is reported with the mod's name, the event and the line. A function that fails ten times running is not called again until the next load.

*Risks:* the interpreter is Python 2.1, 25 years old; a function that never ends would hang the game, so there must be a limit on its time, which has to be tried first. Events for things that happen often (`on_hurt`) must cost nothing when no mod listens. Where an event belongs has to be found for each in OpenBL's own code; feeding, death and quests have one place each, items several.

### M3. A settings page (M). Built: [MODS.md](MODS.md#settings)

`openbl/settings.txt` says what the player can change: a switch, a number with its limits, or a choice from a list, with a line of help. *Options* has a **Mods** page while a mod played has settings, a heading for each mod. The values are the mod set's, count at once, and are read by group rules (`"$shield"`) and scripts (`ModSetting`).

### M4. Rules for groups (M). Built: [MODS.md](MODS.md#group-rules)

`openbl/rules.txt` says what a whole group gets, whatever mod brought its members: by template (with `*`), clan, class, name, map, human or vampire, or what they already have; stats and disciplines set, added, raised or lowered, or other weapons; with a chance, or while a setting is on. Bosses are left out unless a rule means them. `openbl-cli mods rules` lists who gets what, and the check warns of a rule that fits nobody.

Built otherwise than first planned: the rules change each NPC's own sheet as they are met, not the tables. So they need no order after the patches, may differ by map and by person, and a setting changed in the middle of a game reaches those already met. What a rule gave is kept in the save, so that it can be taken back. Weapons alone are given once, as an NPC is made. Giving other items is not built; it waits for a mod that needs it.

### M5. Conflicts in the menu and the editor (M)

What `mods conflicts` knows, one click from the mod list: which two mods, what both change, whose is used. New: script functions two mods both replace, two rules that set one stat, patches lost to a whole file lower down (point 7).

### M9. The interface: elements of a mod's own, and changes to the game's (L). Built but for the game's own windows and the preview: [MODS.md](MODS.md#interface)

The aim is new elements (a meter, a tracker, a window with buttons) that fit any screen, not only new pictures for the old ones. Today a mod can change the interface's pictures, fonts and texts and a few of the dialogue's colours, by whole files; places, sizes and what is shown are in the program, whose own parts are laid out in 768ths of the screen's height.

**One layout language,** in the mod's `openbl/interface/`, for its own elements and for the game's. A sketch; as built, in one file, `openbl/interface.txt`, some names are others (MODS.md):

```
"Element"
{
	"id"      "hunt"
	"show"    "$show_hunt"          // A setting, or what the script says.
	"anchor"  "top right"           // Of the screen, or "below" another element.
	"margin"  "16"
	"width"   "22%"  "min" "180"  "max" "320"
	"Column"
	{
		"Text" { "text" "{title}"  "wrap" "1" }
		"Bar"  { "value" "{kills}"  "of" "5"  "picture" "interface/hunt/bar.png" }
	}
}
```

**How it fits the screen:**

- Sizes are in 768ths of the screen's height, as the game's, so an element is as large at 720 lines as at 2160; or in parts of the screen's width or of what holds it, with a least and a most.
- Everything hangs on a corner, an edge or the middle of the screen, or on another element, never on a pixel. 4:3, 16:9 and 32:9 need no files of their own.
- Rows, columns and grids place what is in them, and go on in the next line where there is no room. Texts wrap, and an element grows with its text, so translations fit.
- A block can count only on wide or narrow screens, for what has to look different there.
- Elements of several mods on one corner stack, and keep clear of the game's own bars.
- A change of resolution or window size lays everything out anew at once.

**Steps,** each useful alone:

1. **Elements that show (M; built):** texts, pictures (PNG too), bars, dials and lists in the HUD, fed by the script with values (`show("hunt", kills=3)`). The mod check lays each out at several sizes and warns of what does not fit.
2. **Windows (L; built):** buttons, ticks, sliders and lists that scroll, by mouse and keys, on a key of the mod's own; the script hears of what is pressed. They pause the game as the inventory does. As built, the key can be a setting of the new type `key`, and what is pressed is told at once, while the game waits.
3. **The game's own parts (M; the HUD built):** the same file moves, resizes, recolours or hides them, one entry each, so that two mods that change different things go together. First the HUD, then the windows one by one. As built, it also puts PNGs in the place of the interface's pictures ([MODS.md](MODS.md#the-games-hud)).

A preview in the mod editor, at any screen size, is still to come.

*Looked into:* the game's font files go up to 88 pixels (the menus' face; 37 the dialogue's), and text of 14 units is 39 high at 4K, so mods need no TrueType fonts of their own.

A full language for interfaces, such as Skyrim's Flash files, is left out: mods there replace whole menus, shut each other out, and break with every update.

### Later

- **M6. Quest files of a mod's own,** with a page in the log (M). Quests can be added now, but only to the four regions the original has. Its other half, destinations for the cab and the sewers, is built, with maps of other cities ([MODS.md](MODS.md#travel)).
- **M7. PNG textures and glTF models** without converting them first (L). *To look into first:* skeletons and faces.
- **M8. New maps** (L): on the [roadmap](ROADMAP.md) as part of the mod editor.
- Small ones: optional parts chosen at install, translations as add-ons, `.7z` archives.

## Order proposed

1. **M1** (built) alone: it is small, seen at once, and the rest needs the two kinds told apart.
2. **M3 and M4** (built), with Hunters of Faith rewritten as their example: less risk than events, and useful without any script.
3. **M2,** first the events that only tell, with a small example mod, then the two that decide (built).
4. **M9:** elements that show, then windows, then changes to the game's own parts.
5. **M5.**

M1 made the mod format 1.6, for the key `made_for`; M3 and M4 made it 1.7, M2 made it 1.8 and, with the functions that decide, 1.9, the first step of M9 1.10, its second 1.11 and its third 1.12. The travel maps made it 1.13. Older OpenBL mods go on as they are.

## Not checked

- What the events cost in a crowded map.

## Sources

- LOOT, *Introduction to Load Orders* (the last loaded wins the whole record): <https://loot.github.io/docs/help/Introduction-To-Load-Orders>
- Mator Smash, merged patches: <https://www.nexusmods.com/skyrim/mods/90987>
- Spell Perk Item Distributor, the model for M4: <https://mythiq.net/mods/game/skyrim-special-edition/spell-perk-item-distributor/>
- OpenMW's Lua scripting, the model for M2: <https://openmw.readthedocs.io/en/latest/reference/lua-scripting/overview.html> and its handlers: <https://openmw.readthedocs.io/en/latest/reference/lua-scripting/engine_handlers.html>
