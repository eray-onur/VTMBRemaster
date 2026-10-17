# Characters

What the original keeps about a character, and how OpenBL models it (`sim::Character`, `sim::Rules` in `src/sim/character.hpp`). The evidence: the rule tables in `vdata/system` ([formats/text_data.md](../formats/text_data.md)), the player entity in save games (`openbl-cli save entity SAVE player` prints it), the field and input names in `dlls/vampire.dll`, and how the shipped scripts use them.

## The character sheet

**Stats.** `stats.txt` defines every stat a character has, in four categories: Attributes (35), Abilities (13), Disciplines (17) and ActiveDisciplines (17), each with a range and a default. The original's player keeps them as arrays with a **base** and a **current** value per stat (`m_iVAttributesBase[ v_attribute_strength ]`, `m_iVAttributesCurrent[ … ]`, the same for abilities and disciplines). Things that read like separate properties are attribute slots too: clan, gender, blood pool and its maximum, health, generation, level, humanity, **masquerade** (violations, 0 to 5) and **experience**. Values are numbers; where a stat has a `NameMapping`, the name tables in `strings.txt` and `strings_internal.txt` give the numbers names (`Gender`: 0 Female, 1 Male; `AttributeOrder`: 4 is `Mental_Social_Physical`).

**Clans** have fixed numbers, used by scripts (`vamputil.IsClan`) and saves: None 0, Brujah 2, Gangrel 3, Malkavian 4, Nosferatu 5, Toreador 6, Tremere 7, Ventrue 8. No name table gives these (`ClanStrs` numbers Brujah 1), so OpenBL keeps them as a compatibility map ([ARCHITECTURE.md](../ARCHITECTURE.md), decision 2); 1 is not used by any shipped clan.

**Other state on the player**, named in the DLL: money (`m_iMoney`), quests (`m_QuestList`), experience awards already given (`m_ExpList`), maps reached (`m_MapAccessList`), e-mail flags, criminal and supernatural act counters. Inventory items are entities the player owns (`item_g_wallet`, `item_g_keyring`, weapons), which travel with the player through level changes. The test saves are all from the tutorial, where money, quests and experience are still zero; and since only fields that differ from their defaults are saved, how quests and money are stored in a save is not known yet.

## A new character

Each clan has a template in `clandoc000.txt` (`Player_Brujah` … `Player_Ventrue`) giving its starting attributes, abilities and disciplines; character creation then spends points on top. OpenBL builds a new character the same way: every stat at its default, then the template's values, the clan's number from the template's `Clan`, and the gender chosen. Template values that are names go through the stat's name table (`"Attrib_Order" "Mental_Social_Physical"` is 4), or for `Starting_Equipment` and `Excluded_Equipment` through the starting kits in `items.txt` (`Player_Kindred` is 1). Disciplines the template does not list are **-1**, unavailable. The starting kit gives the money and items.

A female Malkavian built this way has the values a tutorial save holds before points are spent: clan 4, attribute order 4, ability order 5, blood pool 8 of 10, generation 10, humanity 7, maximum health 100, level 1, Auspex, Corpus Vampirus, Dementation and Obfuscate at 1, every other discipline -1, starting kit 1. Her kit (`item_a_lt_cloth`, `item_g_keyring`, `item_g_wallet`, `item_w_fists`, `item_w_unarmed`) is what that save's player carries. The tools start the player as a new character of a clan (`--clan NAME`, `--female`; default a male Brujah).

### Creation

`sim::Creation` (`openbl/sim/creation.hpp`) is a new character with the points character creation gives it, as `client.dll` keeps them. Each attribute group (Physical, Social, Mental), ability group (Talents, Skills, Knowledges) and the disciplines has a pool: `rules_tables.txt`'s `Subpool_<group>` at the clan's number (0 for every group, 1 for the disciplines), plus, by the template's `Attrib_Order` and `Ability_Order`, `stats.txt`'s `Subpool_Attribute_Primary_Secondary_Tertiary` (2, 1, 0) and `Subpool_Ability_Primary_Secondary_Tertiary` (3, 2, 1) for the groups the order puts first, second and third (`Attribute_Order_Lookups`, `Ability_Order_Lookups`; characters that are not Kindred take the `_Kine` tables, 1 each). A point raises a stat of its group by one, up to 5; lowering gives it back, down to the template's value. Disciplines are those the clan has, not Corpus Vampirus or Blood Healing.

The creation wizard spends them with the clan's `CharGen_AutoLevel_Template` (`Brujah_CharGen`): `client.dll` runs `vautolvl <template> -1` after setting the clan. A leveling template is a list of `Level { "<stat>" "<value>" }`, some in `LevelGroup`s with a `Dependency` (`Attrib_Order == Physical_Mental_Social`): in file order, each raises its stat to its value if its group's dependency holds, stopping at the first it cannot pay for. A male Brujah comes out as the footage of the original shows him after the wizard: Strength, Stamina and Wits 2, Brawl, Dodge, Intimidation, Firearms, Melee and Finance 1, Potence 2, every point spent. The groups for other orders are never used: the wizard does not change the clan's orders.

## In scripts

Characters are entities with more fields and methods ([README.md](README.md#entities)).

**Fields** are the original's keyvalue names for the stats: the current value is the stat's name in lowercase (`pc.clan`, `pc.humanity`, `pc.stealth`, `pc.bloodpool`, `pc.masquerade`), the base value `base_` and that (`pc.base_animalism`), active disciplines `active_` and `base_active_`. Five differ from the stat's name: `computers` (Computer), `intimidate` (Intimidation), `vhealth` (Health), `vmax_health` (Max_Health) and `health_buffer` (HealthBuffer). Scripts can assign them.

**Methods:** `HasItem(item)`, `GiveItem(item)` and `RemoveItem(item)` take an item's classname, which must exist in `vdata/items/` (else "invalid item name"); `SetQuest(quest, state)` and `GetQuestState(quest)` take a quest's title (else "invalid quest name"); `IsMale()`, `CurrentMoney()`, `GetMasqueradeLevel()`, `GiveAmmo(weapon, count)`, `AmmoCount(weapon)`; `SetCamera(shot)` moves the conversation's camera to a camera shot ([../formats/camera_shots.md](../formats/camera_shots.md)).


**Inputs**, which maps can send too: `MoneyAdd`, `MoneyRemove`, `ChangeMasqueradeLevel`, `HumanityAdd`, `Bloodgain`, `Bloodloss` (blood stays within the blood pool's maximum, the others within their stat's range) and `AwardExperience` (an award's name in `experience_table.txt`).

**Quests** (`quests_*.txt`, 62 quests): a quest's state is 0 until set. The first time the player reaches a state, it pays the state's experience and money and runs its `Event` script. 139 states award experience: 138 by an award's name in `experience_table.txt` (`"AwardXP" "Carson01"`) and one by a number; no shipped state has an event. Each named award pays once, whether it comes from a quest state or from `AwardExperience`.

Not yet: the other character methods in the DLL (`CalcFeat`, `BumpStat`, `SetDisposition`, `React`, `SeductiveFeed`, `DialogDiscipline`, `StartBarter`, `IsFollowerOf`, …), NPCs' sheets (templates from `npctemplate*.txt`), dialogue fields such as `times_talked`, feats, levelling, and keeping the character through a level change or a save.
