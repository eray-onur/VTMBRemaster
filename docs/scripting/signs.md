# Signs

Things the player reads in the game's sign window ([UI.md](../UI.md#signs)): `game_sign`, a pop-up the map opens (the tutorial's lessons), and `prop_sign`, a model the player uses (notes, newspapers, bus-stop and sewer maps). Code: `src/sim/signs.cpp`; the window `openbl/ui/sign.hpp`; tests: `tests/test_signs.cpp`.

While reading one, the player is *using* it, as `vampire.dll`'s player uses an entity (its use entity at +0x1040). Use begins with the entity's own begin (`CBasePlayer` `0x10167d70`) and ends when the window is closed (`player_stopuse`, `0x10167fd0`). Beginning one ends the one read before. The world keeps that sign (`World::sign_in_use`) and hands the game what to show (`World::take_sign_requests`): the sign, shown or not, its file, the fade, and whether it pauses the game. That is the server's SignUI message: a byte for shown, the fade as a float and the entity; when shown, also a pause byte and the file.

## game_sign

`CGameSign` (datadesc `0x105ab994`). There are 66 in the maps: 64 in `sp_tutorial_1`, plus `la_hub_1`'s and `sm_pawnshop_1`'s `start_game_popup`.

| Key | |
|---|---|
| `definition_file` | the `vdata/signs` file |
| `fade_in`, `fade_out` | seconds (0.5 unless given: the constructor, `0x10212530`) |
| `pause` | 1 unless given: the game stops while it is open |
| `spawnflags` | 1: while the game runs, the attack button closes it from `fade_in` + 2 s after it opened (`0x10212c00`); 2: the player is left free while it is open; 4: kept after use |

Inputs and outputs:
- **OpenWindow** (`0x102126c0`) acts on the activator's player, else the local player. It stops what that player was using, then begins this sign's use: `OnUseBegin`, then the window opens over `fade_in`.
- **CloseWindow** (`0x10212790`) ends the use, but only if the player is reading this sign.
- **ChangeFile** (`0x10212680`) names another file, by its name in the game or by a full path into the game's or a mod's folder, as a script that writes the file itself has it (`vfs::ScriptFiles::game_name`; Clan Quest Mod Upgraded's achievements).
- **End of use** (`0x10212d70`, `0x10212a30`): `OnUseEnd`, then the window fades out over `fade_out`. Without spawnflag 4 the sign is then removed (`UTIL_Remove`), so it is read once.

`OnUseBegin` and `OnUseEnd` are the base entity's outputs (datadesc at `0x100a3fc0`). The sign's begin and end call the base's (`0x1000d39b`, `0x10004444`) before their own. That those base calls are what fire the outputs is read from that order, not traced further.

The tutorial's popups are spawnflags 5 and pause 1, and many chain: `popup_35`'s `OnUseEnd` opens `popup_56`. With every connection run in its tick, an OpenWindow sent twice at once ends the first use (firing `OnUseEnd`) before beginning the second. The drained-pool lesson does exactly this: events_world's `OnPlayerHasNoBlood` triggers `logic_noblood` directly and again through `counter_noblood` and `case_noblood`. So `popup_7`'s `OnUseEnd` (`resetState()`) runs as it opens.

**The player held.** Unless spawnflag 2 is set, the player is held while the sign is open: a flag at +0x19f7 is set, and bits 1 and 8 at +0x1d60, flags the grapple and seduction code also reads. OpenBL's version: the program stops the player's moves and actions while any sign is open, and until its window has faded out, so the click that closed it does not also attack. The player stops at once, and while the sign pauses the game nothing moves ([UI.md](../UI.md#windows-and-the-game)).

## prop_sign

`CPropSign` (datadesc `0x105ab844`). There are 73 in 23 maps.

| Key | |
|---|---|
| `model` | the prop |
| `definition_file` | the file |
| `use_icon` | the context icon (18 unless given, `0x10211a50`) |
| `pause` | 0 unless given: the game runs on while it is open |

Inputs and outputs:
- **Used** (`0x10211db0`): `OnReadBegin`, and the window opens over 0.5 s. The player is held (+0x19f7, and bit 1 at +0x1d60).
- **Closing:** any button pressed while it is open ends the use (`0x10211e00` reads the player's buttons pressed, +0x208c). OpenBL's version: any key or mouse button except Escape and the wheel, for the original's bound buttons.
- **End of use** (`0x10211e70`): `OnReadEnd`, and the window fades out over 0.5 s.
- **ChangeFile** names another file.

It fires no `OnUseBegin` or `OnUseEnd`. Maps hang scripts on `OnReadBegin`: the pawnshop's paper runs `murderPaperRead()`, the Regent's invitation `regentInvite()`.

## NewspaperData

Before opening, both kinds look into the file (`CPropSign::LoadSignData` `0x10212200`, `CGameSign::LoadSignData` `0x10212da0`). A file whose root holds `Sign` blocks is a picker. Each block has a `dependency` (a Python expression) and a `filename`. The first block whose dependency holds names the file that is shown. A file with no block that holds is shown itself.

For example, `Newspaper_ALL.txt` picks the paper of the story so far (`G.Story_State >= 0 and G.Story_State < 5`: `Newspaper_Serial_Killer.txt`, and so on). The papers themselves are layouts under a `NewspaperData` root, which the window reads like a `SignData`.
