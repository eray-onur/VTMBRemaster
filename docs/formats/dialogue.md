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
| 3 | `#` marks an NPC line. On a player reply: the index of the NPC line it leads to, `0` to end the conversation, or occasionally a script expression (`RandomLine([571, 561])`). Empty on placeholder rows. |
| 4 | Condition. On replies, a Python expression deciding whether the reply is offered, with some extra forms: `Humanity -5`, `IsClan(pc,"Nosferatu")`, `Haggle 3; pc.CurrentMoney() >= 100`. On NPC lines it mostly holds statements such as `npc.SetDisposition("Anger", 3)` or `pc.SetCamera(...)`; how the original treats those is unverified. |
| 5 | Action: Python statements run when the line is chosen or spoken. |
| 6–11 | Unused. Empty in shipped files apart from one designer note. |
| 12 | Malkavian variant of the text. Used on replies (8,585) and some NPC lines (68). Empty means the normal text is used. |

Which replies belong to an NPC line is not stored. Replies are the unbroken run of records after an NPC line, up to the first empty row (or the next NPC line): Doris's opening offers its replies 2–4 but never 6, which follows an empty row 5, as footage of the original confirms. Indices are usually laid out in blocks of ten (NPC line 11, replies 12–15), with empty placeholder rows in between.

## How the original runs a conversation

From the shipped files, the names in `vampire.dll` (`CDialog::GetStartingLine`, "Checking starting conditions for line: %d") and footage of the original, which `game::Dialogue` reproduces (`tests/test_dialogue.cpp` checks the Santa Monica diner against it):

- **Starting conditions.** Rows whose text is `(Starting Condition)` (741, at the end of 120 files) each name an NPC line and a condition. The conversation opens at the first one, in file order, whose condition holds. The NPC's `times_talked` already counts this conversation, so a first meeting tests `npc.times_talked == 1`. The killer in the Santa Monica diner opens at 161 through `G.Story_State < 5 and npc.times_talked == 1`.
- **Conditions** on replies are Python, with one extra form: `Trait N` holds when the trait is at least N, `Trait -N` when it is at most N (1,231 of them; parts are separated by `;`, as in `Haggle 3; pc.CurrentMoney() >= 100`). The traits are feats (Persuasion, Seduction, Intimidate, Haggle, Research; a feat is the sum of its base stats in `feats.txt`), disciplines (Dominate, Dementation), abilities (Intimidation, Firearms, Brawl) and attributes (Humanity, Wits, Intelligence, Appearance). `F_` and `M_` versions (`F_Seduction 1`) are only offered to that gender. The feat or discipline a reply tests decides how it is shown (below).
- **NPC lines'** condition column holds statements, run when the line is said (`npc.SetDisposition("Neutral", 1)` 2,080 times, `pc.SetCamera(...)` 100), then the action column.
- **Replies' links** name an NPC line, `0` to end, or a script expression that gives the line (`RandomLine([571, 561])`). A chosen reply's action runs before its link is followed.
- `(Auto-End)` (464, also spelt `(Auto_End)`) and `(Auto-Link)` (450, once `(Auo-Link)`) replies are not offered: the NPC line ends the conversation, or leads on, once it has been said. The client holds the text "(press 1 to continue)".
- Text: the female column for a female player, the Malkavian column for a Malkavian when it has one. Acting directions in brackets (`[rote politeness, put out]`) are not shown.
- Scripts see the NPC and the player as `npc` and `pc` in `__main__` while the conversation runs.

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
