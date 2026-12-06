# Dialogue (`.dlg`)

Conversation trees, one file per NPC or conversation, in `dlg/<area>/<name>.dlg` (138 files in the Steam release). Plain text in Windows-1252 with CRLF line endings. Parser: `openbl/formats/dlg.hpp`.

## Records

Each line is a record of 13 fields. Every field is wrapped in braces, and fields are padded with tabs:

```
{	11	}{	[Tortured]They get you too?	}{	[Tortured]They get you too?	}{	#	}{	npc.SetDisposition("Anger", 1)	}{	pc.SetQuest("Barabus",2)	}{	}{	}{	}{	}{	}{	}{		}
{	12	}{	Barrabus, I presume.	}{	Barrabus, I presume.	}{	21	}{		}{		}{	}{	}{	}{	}{	}{	}{	You are Gary's Chinatown eyes?	}
```

| Column | Meaning |
|---|---|
| 0 | Index. Normally equal to the record's 1-based position in the file. |
| 1 | Text for a male player. On an NPC line, what the NPC says to a male player; on a reply, what the male player says. NPC text may start with an acting direction in `[brackets]`. |
| 2 | Text for a female player (same rules). |
| 3 | `#` marks an NPC line. On a player reply: the index of the NPC line it leads to, `0` to end the conversation, or occasionally a script expression (`RandomLine([571, 561])`). Empty reads as 0. |
| 4 | Condition. On replies, a Python expression deciding whether the reply is offered, with some extra forms: `Humanity -5`, `IsClan(pc,"Nosferatu")`, `Haggle 3; pc.CurrentMoney() >= 100`. On NPC lines it mostly holds statements such as `npc.SetDisposition("Anger", 3)` or `pc.SetCamera("tTherese")` (a [camera shot](camera_shots.md)). |
| 5 | Action: Python statements run when the line is chosen or spoken. |
| 6–11 | Unused. Empty in shipped files apart from one designer note. |
| 12 | Malkavian variant of the text. Used on replies (8,585) and some NPC lines (68). Empty means the normal text is used. |

Which replies belong to an NPC line is not stored. `vampire.dll` builds a table of lines as it reads the file (`CDialog::read_dialog_data`, `0x100e5f38`): a row whose first text column (1) is empty is **no line at all** (`read_line_data`, `0x100e61fd`, returns 0 for it and the row is dropped, whatever its other columns hold), and the lines kept are sorted by their numbers. An NPC line's replies (`0x100e82d0`) are then the lines after it in that table, as far as the next NPC line (or a starting condition's row); a line whose condition fails is passed over, and the fourth that holds is the last, since the packet sent to the client has room for four. So a gap in the numbers ends nothing: Doris's opening offers its replies 2 to 4 and then 6, "My guess, you don't serve my kind here. Goodbye.", past the empty row 5, as footage of the original shows (`dialogue_capture.mp4`: it is a Gangrel's reply 2). And a row with nothing but a Malkavian text (Jack's 335 and 336, left behind when their lines were cut) is not offered, even to a Malkavian. Indices are usually laid out in blocks of ten (NPC line 11, replies 12–15), with empty rows in between.

Until 2026-12-06 OpenBL ended the replies at the first wholly empty row and took any other row for a line. That left out replies after a gap (most often the way out of a conversation: 1,601 reply rows in the shipped files follow a wholly empty row within their NPC line's block) and showed the Malkavian-only rows as blank replies. 636 rows in 113 files have no text in column 1 but something elsewhere: 97 only a Malkavian text, most of the rest only the `#` of an NPC line never written.

## How the original runs a conversation

From the shipped files, the names in `vampire.dll` (`CDialog::GetStartingLine`, "Checking starting conditions for line: %d") and footage of the original, which `game::Dialogue` reproduces (`tests/test_dialogue.cpp` checks the Santa Monica diner against it):

- **Starting conditions.** Rows whose text is `(Starting Condition)` (741, at the end of 120 files) each name an NPC line and a condition. The conversation opens at the first one, in file order, whose condition holds. The NPC's `times_talked` already counts this conversation, so a first meeting tests `npc.times_talked == 1`. The killer in the Santa Monica diner opens at 161 through `G.Story_State < 5 and npc.times_talked == 1`. When none holds, or the file has none (18 of the 138 files, the Chang brothers' among them), the conversation opens on line 1 (`CDialog::GetStartingLine`, 0x100e0b00). The original first asks a script named on the NPC, if it has one; which key names it was not read.
- **Conditions** on replies are Python, with one extra form: `Trait N` holds when the trait is at least N, `Trait -N` when it is at most N (1,231 of them).
  - Conditions combine with `|` and `&`, split **once** (`CDialogDependency::Parse`, 0x100e8fc0): at the first `|`, either side holding, else at the first `&`, both holding. A side is not split again, so in `A & B | C` the left side `A & B` is one test, Python's `&` if it is Python. 508 conditions in 68 files combine so, as in `Seduction 7 & not pc.IsMale()`. A `;` is no separator: the text goes to Python and fails, so the 5 conditions written with one (`Haggle 3; pc.CurrentMoney() >= 100`) never hold.
  - A side is a trait test when its first word names a stat or feat (`ParseDep`, 0x100e9290), else Python, false if it raises. The trait parser (0x102047d0) lower-cases a copy, takes `f_` or `m_` anywhere in it as the gender (skipping the first two characters), turns its first `-` into a space for "at most", then reads the first word as the name and `atoi` of the second as the value; **anything after is ignored**. So `Seduction 4 and not IsMale(pc)` tests Seduction alone (male characters get that line), and `Humanity >= 5` is "Humanity at least 0". The shipped content's mistakes this shows are in [CONTENT_ISSUES.md](../CONTENT_ISSUES.md#1-dialogue-options-that-never-appear-or-appear-when-they-should-not). The traits are feats (Persuasion, Seduction, Intimidate, Haggle, Research; a feat is the sum of its base stats in `feats.txt`), disciplines (Dominate, Dementation), abilities (Intimidation, Firearms, Brawl) and attributes (Humanity, Wits, Intelligence, Appearance). `F_` and `M_` versions (`F_Seduction 1`) are only offered to that gender. The feat or discipline a reply tests decides how it is shown (below).
- **NPC lines'** condition column holds statements, run when the line is said (`npc.SetDisposition("Neutral", 1)` 2,080 times, `pc.SetCamera(...)` 100), then the action column.
  - Statement cells are cut at their first `;`, or failing one their first `&`, again and again, and each piece runs on its own as one statement (`Py_single_input`), one that raises not stopping the next (`CallEventScript`, 0x100e4f30). So `A & B; C` runs `A & B` whole. Ocean House's `G.Therese_Quest = 2 & pc.SetQuest("Hotel",2) & pc.GiveItem("item_g_ghost_pendant")` is three statements; run whole, Python would refuse it and the pendant would never be given.
  - Script cells have their Windows-1252 curly double quotes and closing single quote (0x93, 0x94, 0x92; not 0x91) made straight, as the original's field reader does (0x100e7108): 22 cells are written `CalcFeat(“Persuasion”)`, and they work. The reader drops tabs; OpenBL makes them spaces. The shown text keeps its own.
- **Replies' links** name an NPC line, `0` to end, or a script expression that gives the line (`RandomLine([571, 561])`). A chosen reply's action runs before its link is followed.
- `(Auto-End)` (464, also spelt `(Auto_End)`) and `(Auto-Link)` (450, once `(Auo-Link)`) replies are not offered.
  - **An `(Auto-End)` line closes the conversation as it is given:** on the frame the reply leading to it is picked the view is the player's again, `OnDialogEnd` fires, and the NPC says the line after, over the game. Footage of the original, twice: Doris's "Then I suggest you order something healthy…" (reply picked at 5.85 s, the view back on that frame, her voice from 6.37 s to 13.3 s) and the Chang brothers' last line (picked at 23.25 s, said from 23.79 s over the first six seconds of the fight). `game::Dialogue::auto_ends` tells such a line; the viewer continues it at once.
  - An `(Auto-Link)` line leads on once it has been said. The client holds the text "(press 1 to continue)".
- **A line is said as it is given.** `CDialog::Pick` (0x100e4bd0) works out the next line and hands the NPC its `.vcd` at once (`message_send`, 0x100e58e0, into the NPC's pending line); the NPC's dialogue task (`TASK_RUN_DIALOG`, every think) starts it as a `scripted_scene` when it is neither speaking still nor in a stance's transition (0x102c1400, 0x102c0520), and the `.vcd`s' speech starts at their time 0. No wait is set anywhere on that path.
  - *Recordings of the original nevertheless have the voice 0.45 to 0.54 s after a reply is picked* (four lines in two recordings, timed against the voice files' starts in their sound; the picked reply's text is shown alone meanwhile and begins to fade as the voice begins). Where that half second goes was not found: the client's HUD code and the engine's scene and sound start-up were not read. The recordings' own sound is at most about 0.1 s late (a voice cut by a key press stops within 0.1 s of the replies appearing). OpenBL does not copy the gap: its voice starts with the line.
  - A voice already playing is cut when the player presses on.
- Text: the female column for a female player, the Malkavian column for a Malkavian when it has one. Acting directions in brackets (`[rote politeness, put out]`) are not shown.
- Scripts see the NPC and the player as `npc` and `pc` in `__main__` while the conversation runs.
  - The `vampire` module's `OneOfSet(i, n)` holds for one of n choices a frame: the engine's frame count modulo n against i − 1 (0x10196c50). Of the replies offered together, one of a set shows (589 conditions in `ji`, `doll1`–`doll4` and `clinic_guard`).
  - `pc.CalcFeat(name)` gives a feat's value. `pc.BumpStat(stat, n)` raises a stat a point a step while it is below 5.

## Talkers' inputs and outputs

Every NPC and payphone with a `dialogname` can be talked to, and maps and scripts steer that through these hooks (vampire.dll's CAI_BaseNPCTroika and CBaseCombatCharacter):

- **`WillTalk n`** (86 connections in 32 maps, 44 Python calls, 1 `.dlg` action) silences the talker for 0 and lets it talk again otherwise (0x103418f0). The flag gates `CanTalk`: use, the talk icon and NPC-started conversations. OpenBL keeps it as the key `will_talk`, saved with the entity's keys. Typical uses:
  - silent from the start (`sm_diner_1`'s phone until the thugs are dead, Jack in the tutorial);
  - silenced after one conversation (`OnDialogEnd` → `!self WillTalk 0`);
  - allowed just before a forced conversation.
- **An NPC that hates the player does not talk** (`player_reaction` `D_HT`): no mouth icon, no conversation by using it, none it starts. The Chang brothers turn so as their conversation ends. This is OpenBL's reading of the original's `CanTalk` (0x102c21c0), whose checks were not all identified.
- **`OnDialogBegin`** (49 connections) fires when a conversation starts, and **`OnDialogEnd`** (245 in 65 maps) when it ends, the player as the activator (0x102c0270, 0x102c0360). 115 `OnDialogEnd` connections run story functions, such as the diner's `dorisDialog()` and the pier's `copperDialog()`.
- **`StartPlayerDialog distance`** (78 connections in 33 maps, 17 of them Jack's in the tutorial), **`StartPlayerDialogRemote`** (47) and **`StartPlayerDialogUnforced`** (3): the NPC starts a conversation with the player, if it would talk now.
  - **Walking up first** (code: `game::Session::approach`, the viewer's walk; test: "Dialogue integration: an NPC starting a conversation walks up to the player first" in `tests/test_dialogue.cpp`). The plain and unforced forms first bring the NPC to the player (`SCHED_TROIKA_START_PLAYER_DIALOG`, 0x6d), and the conversation begins once it is there. The input (0x1029ef80) keeps its parameter as a float distance, 0 when there is none: 72 of the connections give none, 4 give 128 and 2 give 256.
    - The schedule paths the NPC to the player with the distance as its tolerance, in its relaxed animations (`FORCE_RELAXED_ANIMS`). `TASK_WALK_RUN_PATH_FOR_DIALOG` walks it (`ACT_WALK`) when it is nearer than the distance and runs it (`ACT_RUN`) otherwise, so one with no distance always runs.
    - OpenBL walks it by the node graph's way, as patrols walk ([patrols.md](../scripting/patrols.md#walking)), to within the distance, or to 40 units when there is none (where the hulls all but touch: OpenBL's).
    - The Remote form starts at once, wherever the NPC is.
    - **OpenBL's own fallbacks:** with no way there, or once the NPC has got no nearer for 3 s (stuck behind someone the original's paths would go round), the conversation begins where it stands, and after 30 s in any case. The walk is dropped if the NPC can no longer talk (dead, hidden, silenced) or another conversation begins. While it walks up it counts as talking to the player: no greetings, reactions or schedules take it.
    - The tests and tools without a viewer start the conversation at once (`Session::set_walk_ups`).
  - The unforced form waits until the player's last fight is 10 s past; OpenBL keeps no such timers, and `events_player.ClearDialogCombatTimers` does nothing.
- **`SetDontFacePlayerInDialog`** sets spawnflag 8: the NPC does not turn to the player when a conversation starts.
- **`SetDefaultDialogCamera shot`** changes the NPC's `default_camera`. `pc.RemoveCamera()` takes the conversation's camera back to it from a `pc.SetCamera` shot.
- **`PlayDialogFile file`** (15 calls in 9 scripts, 3 more commented out: Heather in the Bradbury, Yukie, the Mandarin, Victor, Nines, Spicoli, Bach, Jack in the tutorial, the Prince; code: the input in `sim::Entity::common_input`, `sim::World::say`; test: "PlayDialogFile: the NPC says the file on its voice, from its eyes, cutting its last line short" in `tests/test_dialogue.cpp`). The NPC voices a line outside a conversation (`InputPlayDialogFile`, 0x102c2890, into the NPC's speech, 0x102c0520).
  - The file plays on the NPC's voice channel (`CHAN_VOICE`), so it cuts short whatever the NPC was saying. It is heard from the NPC's eyes (OpenBL: 64 units above its feet) at 80 dB, pitch 100, and the NPC's speech volume: 1, which `SetSpeechVolume` would change, but no shipped map or script sends it.
  - The path is under `sound/`, a leading `sound/` or `*sound/` dropped, written either way round: `\Character\dlg\Main Characters\Heather\line901_col_e.mp3` or `Character/dlg/Chinatown/mandarin/line181_col_e.mp3`. Every file the scripts name outright is in the game.
  - A `.vcd` would play as a `scripted_scene` instead; no script gives one.
  - The NPC's mouth moves with the line's `.lip`, as the client's flex setup moves any speaker's. With no scene there are none of its expression or loud events. Captions (`cl_captions`, off by default) are not shown.
- **`npc.SetGesture`**: both shipped calls (`tourette.dlg` 901, 911) are written `npc.SetDisposition(...) and npc.SetGesture(...)`. `SetDisposition` returns None, so neither runs in the original, and the sequences they name are not on Tourette's model anyway.

Not done:
- `IsFollowerOf` and `HasWeaponEquipped` are in [followers.md](../scripting/followers.md#the-scripts-tests). (`Whisper`, the Malkavian whispers, is in [whispers.md](../scripting/whispers.md).) (`SeductiveFeed`, the seduction a reply ends in, is in [feeding.md](../scripting/feeding.md#seduction).)

## Voice lines

Each NPC line's voice is `sound/character/<the dialogue file's path without .dlg>/line<N>_col_<c>.mp3` (`dlg/Santa Monica/Doris.dlg` line 11: `sound/character/dlg/santa monica/doris/line11_col_e.mp3`; the DLL builds `sound/character/%s` and `/line%d_col_%c.%s`). The letter is the spreadsheet column of the text it reads: `e` the normal text (14,609 files), `f` the female text (659, where it differs: Doris's "What'll it be, honey?"), `m` the Malkavian text (25), `n` lines outside conversations (160: the newscaster, a hostess). OpenBL plays the first that exists of m (for a Malkavian), f (for a female player), e and n. Each voice has a `.lip` (lip-sync) and a `.vcd` (choreography) beside it.


## Quirks in the shipped files

The parser accepts all of these and reports them as diagnostics:

- **12 fields** (620 records): the Malkavian column was left off.
- **Spreadsheet quoting** (`doll1`–`doll4`, `vandal`): fields that held quotes or line breaks were wrapped in `"`, with inner quotes doubled. They are unwrapped only when they show those signs, so ordinary quoted speech is kept as is.
- **Missing `}`** (`arthur.dlg` record 1011, `skelter.dlg` record 815): the next `{` closes the field. If a line break came first, it also ends the record.
- **Index mismatches** (64 records, e.g. `mingxiao2.dlg` has rows without an index): the index is kept as written.
- **Dangling links** (3): replies that point at an index which is not an NPC line.

Steam release totals: 49,736 records, of which 5,563 are NPC lines and 13,139 are player replies, with 10,350 links between them.
