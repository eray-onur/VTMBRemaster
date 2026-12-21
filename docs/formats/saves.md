# Save games (`.sav`)

OpenBL loads these and writes saves of its own ([openbl_saves.md](openbl_saves.md)). Bloodlines writes saves to `save/` in the active game folder: `Vampire/save`, or the mod's own folder when a mod is active (`Unofficial_Patch/save`). Parser: `openbl/formats/sav.hpp`. The container layout below was worked out from three saves made with the GOG release and the Unofficial Patch. All three embedded file types are decoded, and saves can be written back.

**Privacy.** The original engine writes uninitialised memory into unused parts of fixed-size fields. In practice that includes fragments of the player's environment variables, such as their Windows user name and installed tool paths. Do not share save files publicly, and never commit them or excerpts from them.

## Container

| Part | Layout |
|---|---|
| Header | `"JSAV"`, `i32` version (117), `i32` header block size, `i32` token count, `i32` token table size |
| Token table | token-count zero-terminated strings. It is a hash table of 16,383 slots, so almost all are empty. The others hold field names (`GameHeader`, `mapCount`, `mapName`, `comment`, `userName`, `GLOBAL`). |
| Header block | records `{u16 size, u16 token}` followed by `size` bytes; the token is a slot in the token table |
| Embedded files | repeated to the end of the file: `char name[260]`, `i32` size, `i32` compressed size of the first chunk, then the data (below) |

**Header block.** `GameHeader` holds 4 (the number of fields that follow), then `mapCount`, `mapName` (32 bytes, the current map), `comment` (80 bytes: the map path and play time, as shown in the load menu; `openbl-cli save info` prints these), `userName` (80 bytes: the location name shown in the menu) and `GLOBAL` (0).

**Compression.** Embedded files are zlib-compressed in chunks of 512 KiB of uncompressed data. The first chunk's compressed size is in the entry header. Each later chunk is preceded by its own `i32` compressed size.

**Embedded files.** Three per visited map:

| File | Contents |
|---|---|
| `<map>.HL1` | entity state (up to about 1 MB): see below. Parser: `openbl/formats/save_state.hpp` |
| `<map>.HL2` | client-side state: client entities and decals. See below. Parser: `parse_client_state` |
| `<map>.HL3` | transition list: `i32` count, then that many `.HL1` entity-table indices. Parser: `parse_transition_list` |

In the three test saves, every byte is accounted for and every chunk decompresses to its declared size.

## Map state files (`.HL1`)

These files describe themselves. Every value is a **record**, `{u16 size, u16 token, size bytes}`, where the token is a slot in the file's own name table. Records are grouped into **structs**: a record named after the type, holding an `i32` field count, followed by that many field records. Only fields that differ from their defaults are written. A field whose value is exactly a sequence of structs is a nested struct (for example `m_Collision` → `CCollisionProperty`).

| Part | Layout |
|---|---|
| Header | `"VALV"`, `i32` version 117, `i32` name table size, `i32` name count (16,383 slots), `i32` header section size, `i32` body section size |
| Name table | as in the container |
| Header section | `i32`, `i32`, `i32` block count, then per block `uv {elems {SaveRestoreBlockHeader_t {szName, locHeader, locBody}}}`. The blocks are **Entities**, **EventQueue**, **Physics**, **AI** and **Python**. |
| Entity table | at header section + Entities `locHeader`: `i32` count, then one `ETABLE` struct per entity slot (`id`, `edictindex`, `saveentityindex`, `location`, `size`, `flags_*`, `classname`). Slots without a size are free. |
| Body section | global structs (`Save Header`: skill, time, map and sky name; `ADJACENCY`: level transitions and landmarks; `LIGHTSTYLE`: the current pattern string of each light style), then the entity data |
| Entity data | at body + `location`, `size` bytes: one struct per class in the hierarchy, base first (`CBaseEntity`, `CBaseAnimating`, …, `CBasePlayer`, `CHL2_Player`). A few classes add raw bytes after the last struct: 1 for some NPC classes, 29 for the player. |
| Other blocks | at (start of the entity data) + `locBody`: `EventQueue` (`PEvent` structs), `Physics` (`PhysObjectHeader_t`), `AI` (a few raw bytes), `Python` |
| Python block | entries `{u8 1, i32 length, pickle}`. The pickles are Python protocol 0. The first is a dictionary of the scripts' global variables (`Story_State`, and with the Unofficial Patch flags such as `Patch_Plus`); the second is a smaller per-map dictionary. **Never unpickle untrusted data.** `parse_pickle` (`openbl/formats/pickle.hpp`) is a restricted reader for protocols 0 and 1. It builds plain values and records class references and constructor calls as inert data without running them. All 18 pickles in the test saves decode to dictionaries (strings and integers only), and 9 of them hold `Story_State`. |

The player entity holds the character sheet as array fields with readable element names: `m_iVAttributesBase[ v_attribute_strength ]`, `m_iVAbilitiesCurrent[ v_ability_stealth ]`, `m_iVDisciplinesBase[ v_discipline_auspex ]`, plus clan, generation, humanity, blood pool, health, position and hotkeys. `openbl-cli save entity SAVE player` prints them, with the records a packed field holds (`m_QuestList`'s quests) unpacked under it (any class works; `-` lists the globals, the classes present, the event queue and the decoded pickles); [scripting/characters.md](../scripting/characters.md) explains the sheet.

## Loading a save

`game::Session::load_save` (the viewer's `--load SAVE`) loads the save's current map (`mapName`) as a loaded game, not a new one, and from its `.HL1`:

- **The player** where it stood (`m_vecAbsOrigin`), looking as it looked (`pl` → `v_angle`).
- **The character sheet**: every `m_iVAttributes`, `m_iVAbilities` and `m_iVDisciplines` record, base and current, through the character's keyvalue field names (`m_iVAttributesBase[ v_attribute_strength ]` sets `base_strength`).
- **Money**: the player's `m_iMoney`.
- **Quests**: the player's `m_QuestList`, a vector (an `i32` count, then per element `uv`, 1, and `elems`, the element's records; `formats::packed_records`) of `ASSIGNED_QUEST` structs (`vampire.dll`'s description at `0x10580c08`): `szTitle` (48 bytes: "Romero"), `idxQuestTable` (the quest's place in the game's own quest table, which reads the quest files Santa Monica, Downtown, Hollywood, Chinatown in that order: Romero, Hollywood's sixth, is 21 + 18 + 5 = 44; the Unofficial Patch's files differ, so a save made with it is read over its files), `idxState` (the current state's place among the quest's `CompletionState`s, 0 the first, left out at 0), `iOrder` (the journal's) and `bIsDirty`. Each quest loads at its `idxState`-th state, with that state's and the earlier ones' awards marked paid (the experience they gave is in the sheet). `m_iCurrQuestLogArea` is the journal's open tab; the journal's order is not kept yet.
- **What the player carries**: every `item_*` entity whose `m_hOwnerEntity` is the player's slot in the entity table (NPCs' items name theirs), `m_iItemCount` of each (at least one). In the test saves: `item_w_unarmed` twice, `item_w_fists`, `item_a_lt_cloth`, `item_g_keyring`, `item_g_wallet`. A gun's magazine comes with it (`m_iMagazineCurAmts`, two `i32`: the primary magazine's rounds, −1 for none; `Character::magazines`), and the rounds carried for it from the player's `m_iAmmo` (an `i32` per ammo type, left out when all are zero) by the gun's ammo type (`m_iAmmoTypes`' first): so the unpatched `autosave01`'s one spare .38 round (`m_iAmmo[14]` = 1, the .38's ammo type 14) comes back as one round carried for `item_w_thirtyeight`. *OpenBL's:* the original keeps spare rounds by ammo type, OpenBL by gun (`Character::ammo`), so two guns of one type each get the type's count. Of the player's guns only the two crossbows share one (`CrossbowBolt`).
- **The scripts' globals**: the first Python pickle, a dictionary, assigned key by key to `G` (numbers, strings, `None`). The second pickle is empty in every test save.
- **The event queue**: the `EventQueue` block's `PEvent` structs, the inputs and statements still to fire: `m_flFireTime` is seconds from the save (the engine writes its times relative to the clock: 5.0, 10.5, 13.0 for the hub's crosswalk lights), `m_iTarget` (a name; else `m_pEntTarget`, a slot) and `m_iTargetInput`, the parameter `m_VariantValue` (a `variant_t`: `iszVal`, else `iVal`, `flVal`, `bVal`, `vecVal`), `m_pActivator` and `m_pCaller` (slots, mapped to the restored or re-made entities); a Python statement is `m_pPyObj` (`u8` 1, `i32` length, the text: `hunterStats()`) with `m_qeType` 1. Each is queued again with its delay (9, 8 and 13 in the test saves).
- **Made while playing**: the saved entities the map does not have (`LoadedEntities::unmatched_saved`) are made again where OpenBL can: loose items (owned by no one: the player's are in its inventory, an NPC's go with the NPC), NPCs from the maker whose `NPCType` and `NPCTargetname` they bear (its template, `spawn_from_maker`), and physics props (a broken prop's parts), each then given its saved state; the rest are named in `left_out` (`player_manager`, `ai_hint`, `worldspawn`, `weapon_physcannon` and the engine's own; NPCs' weapons; a few `prop_dynamic`s and `scripted_scene`s). The viewer prints the counts as it loads (`save: …`).
- **The other maps**: every `<map>.HL1` is kept, and a level change into a map not yet entered since the load starts it as a loaded game and lays that state over it the same way (entities, re-made ones, events), before the player arrives at the landmark: the tutorial's saves go back into `sp_theatre` with 473 entities restored and 16 events, the hub's into `sm_pawnshop_2`.

- **The map's entities.** The original saves the map's entities in the order the map spawns them, leaving out those it drops at spawn (unnamed lights, `info_node`s, `infodecal`s, `light_environment`, a fired `trigger_autosave`): in the tutorial autosave, save slots 220, 251, 269 and 288 hold map entities 415, 471, 486 and 529. So the two lists align class by class: OpenBL takes the longest run of pairs in order with the same name and, for entities that stay put, the same place (within 2 units; `npc_`, `prop_`, `func_`, `item_` and `weapon_` entities may have moved), and the same model (`m_ModelName`: a broken pallet's gibs are `pallet_part1`…`4`, other props spawned while playing). Each pair takes its saved state: its name (`m_iName`), whether a script hid it (`m_bScriptHidden`), where it is (`m_vecAbsOrigin`, `m_angAbsRotation`, as a motion from its map pose with Source's angle convention, unless `m_pMoveParent` names a parent that carries it: props knocked about, NPCs that walked), and by class: triggers' and relays' `m_bDisabled`, timers' `m_iDisabled`, doors' `m_toggle_state` (Source's 0 open, 1 closed, 2 opening, 3 closing) and how far open they are from the saved origin (`func_door`) or angles (`func_door_rotating`). A map entity left without a pair, of a class the save holds at all, was removed (lights excepted). A field the save leaves out has its default, zero.

A save must be loaded over the map it was made on. Saves of the unpatched game load over the Steam release's maps: 14 test saves (the tutorial, the Hollywood hub, the Red Spot, the cemetery) restore 65 to 1,022 entities each, money, quests and items. The three test saves were made with the Unofficial Patch, which replaces 109 maps (the tutorial's among them, with twice the lights and info_nodes); over the patched maps (`--game <GOG> --mod Unofficial_Patch`) every class lines up: 1,170 of the tutorial's entities restored and 3 removed in each save, and the player stands where the save has it (on an elevator the map starts lower down).

Every `prop_physics` of the test saves (54 in the tutorial) stands where the save has it.

**Classes' own state.** Each matched or re-made entity's class reads what the save has of it (`Entity::restore`; a field left out is 0):

- `math_counter`: its value, from `m_OutValue` (an output variable: its records are `Value`, the variant's type, 1 float or 5 integer, then `m_Value`, an `i32` and the value in a record of its own; `sim::saved_output_value`), `m_bHitMax`, `m_bHitMin`. Every counter in the test saves is still at 0.
- `logic_case_toggle`: its current case, `m_iCurrentCase` (`case_noblood` is at 0 in the tutorial saves, against the map's 1).
- `func_button`: `m_bLocked`, and `m_toggle_state` (`CBaseToggle`: 0 at the top, pressed in, which the save leaves out; 1 at the bottom, out; 2 going in; 3 coming out); one still in comes back out when its saved `m_flNextThink` falls due (times are from the save's).
- `prop_button`: `m_bLocked` (the hub's `sewer_map` is locked) and its skin, `m_nSkin` (its `m_nState` stays the map's).
- `prop_switch`: `m_bActivated` and `m_bLocked`, standing as it rests.
- `prop_dynamic`: its sequence, `m_nSequence`, and how far through it, `m_flCycle` (0 to 1). An input set that sequence before the save, and the map does not send the input again on a load. The index counts the model's own sequences first, then its includes' depth first, and a label already counted gets no new index, as Source numbers a model with includes (`World::sequence_label`). The unpatched saves bear the order out: `sp_theatre`'s stakes at `sire_post` (5) and `pc_post` (2), the Giovanni yard's truck shut (`idle_close`, 2) and its manhole open (`idle_on`, 2). A sequence that ends and had not got there plays on and fires `OnAnimationDone` at its end; none fires `OnAnimationBegun` again. The sequence is left out when it is the first (0), and then the map's own stands. So does one already playing. If the save names another model (`m_ModelName`, set by a script), the sequence is not followed.
- NPCs whose `m_lifeState` is not 0 (1 dying, 2 dead): their sheets are spent, so they lie dead where the save has them, without `OnDeath` again (`LoadedEntities::dead`). The test saves' one is `quick02`'s `thug_1` in the tutorial (dying, in death sequence 1085, `m_NPCState` 7). The save keeps no body's contents (the thug has only `m_LootableType` 2 and its `m_spawnEquipment`), so the body is filled as at a death (`Npc::fill_loot`), its weapon lying apart unless it has `cantdropweapons` (a dropped one is a loose item of the save's).

**The journal's order**: each saved quest's `iOrder` (`Character::quest_order`). The original gives a quest its order when it is first assigned, one more than the highest yet (`0x1017cc65`), and keeps it through its later states (the setter, `0x10182260`, stores the order it is handed); the test saves run 1, 2, 3, 4 in the order the quests came (Tutorial, Mercurio, Strauss, Trip Drugs). The server sends each quest's table index, order, state and dirty flag to the client (user message 77, seven quests a message, `0x1017c900`), and the journal sorts each box by it, highest first (below).

*OpenBL's:* NPCs' sequences (`m_nSequence`, `m_flCycle`) are not read. OpenBL's NPCs take their sequences from what they do as soon as the map runs.

Not yet: the transition list (`.HL3`: the carried items travel with the character anyway). Over the patch's files, its re-encoded textures load (their range tables are only read at the end; [textures.md](textures.md#tth-layout)) and its Python imports (`import nt` finds a module that refuses the file system; [scripting/README.md](../scripting/README.md)).

The light style strings saved here match the Quake patterns OpenBL uses for styles 1–12, which independently confirms them.

Totals over the three test saves: 9 map states, 5,224 entities, 245,206 saved fields, 18 pickles. 162 entities carry class-specific trailing bytes, kept raw.

**Trailing class data.** The bytes after an entity's last struct are always a single zero byte for the NPC classes (`npc_maker`, `npc_VPedestrian`, `npc_VHumanCombatant`, `npc_VVampire`, `npc_VRat`). For the player they are always 29 bytes: `u8 1`, `i32 0`, `i32 0`, `i32 −1`, one `f32` that varies, then `f32[3]` of zeros. They're kept raw.

## Client state (`.HL2`)

Client state uses the same record format as `.HL1`, with a longer file header: `"VALV"`, then these `i32` fields:

| Field | Meaning |
|---|---|
| version | 117 |
| entity data size | size of the client entity data |
| header section size | size of the header section |
| decal section size | size of the decal list |
| name table size | bytes in the name table |
| decal count | number of decals in the list |
| name count | 16,383 |

After the name table come the header section, the client entity data and the decal list. The file ends with a length-prefixed string (`i32` length, then the text).

- **Header section:** a single `Entities` block and its entity table (`ETABLE` rows, as in `.HL1`).
- **Client entities:** `C_BaseEntity` structs.
- **Decal list:** `DECALLIST` structs (`position`, `flags`, `name` such as `rusta`, and `entityIndex`). These are the decals placed in the level.

Totals in the test saves: 9 client states, 1,541 client entity slots, 426 decals, and each decal count matches its header.

## Transition list (`.HL3`)

An `i32` count followed by that many indices into the map's `.HL1` entity table. These are the entities that travel with the player through a level change: always the player, plus carried items such as `item_w_unarmed`, `item_g_wallet`, `item_g_keyring` and `item_w_fists`. All 33 indices in the test saves are valid.

## Writing saves

`openbl/formats/save_write.hpp` provides the writer.

**Name tables.** Records refer to names by their slot in a 16,383-slot hash table, so a writer has to rebuild the table exactly. The hash, recovered from the saves, works on each byte in turn: rotate the 32-bit value right by 4 bits, then XOR in the byte. A name's slot is the hash modulo 16,383; if that slot is taken, it goes to the next free one. Across the 1,217 names in the test saves, 1,167 are at their hash slot and 50 are one or two slots after it.

**Functions:**

- `SaveTokenTable` rebuilds a name table.
- `encode_save_structs` writes records.
- `write_sav` writes a container, compressing in 512 KiB zlib chunks.

**Round-trip checks.** Rewriting the test saves gives:

- byte-identical uncompressed parts (signature, sizes, name table, header fields);
- identical embedded files after decompression;
- all 5,224 `.HL1` entities re-encoded byte for byte from their parsed records.

**The original game loads them.** A test save was rewritten with `openbl-cli save rewrite`, then loaded with `load` in the running GOG game with the Unofficial Patch. It opened in `sp_tutorial_1` with the character, NPCs and HUD restored. It was 16% smaller than the original only because of zlib's compression level. On loading any save, the game unpacks the embedded `.HL1`/`.HL2`/`.HL3` files into the save folder as working copies.
