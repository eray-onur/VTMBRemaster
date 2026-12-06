# Malkavian whispers

A Malkavian player hears voices: a whispered word or phrase, played when a conversation line calls for one. The sounds are 46 files in 10 folders under `sound/whispers/`, one folder per kind:

| Folder | Files |
|---|---|
| `ambiguous` | 7 |
| `crying` | 3 |
| `danger` | 8 |
| `deluded` | 4 |
| `distrust` | 4 |
| `gibberish` | 5 |
| `lying` | 5 |
| `moaning` | 3 |
| `quest` | 3 |
| `threat` | 4 |

Six dialogue lines call for one, all NPC lines' actions in Santa Monica:

- **Cal:** `Crying` as he says he always hated that job (line 151), and `Deluded` at line 261.
- **Chunk:** `Deluded` at line 51.
- **The killer:** `Danger` as he says he will fight to the death (line 21), `Deluded` at line 111, and `Threat` at line 161.

Cal's and Chunk's are written with curly quotes (`Whisper(“Crying”)`). They run all the same, because the dialogue reader makes curly quotes straight ([formats/dialogue.md](../formats/dialogue.md)).

Read from `vampire.dll`:
- the player's `Whisper` input (`InputWhisper`, `0x10171da0`);
- `CDialog::PlayWhisper` (`0x100e0a40`) and the player's timing of it (`0x10182c40`);
- the picking (`0x101f63b0`) and playing (`0x101f6530`) of a file.

Code: `Player::input`, `play_held_whisper`, `whisper` and `whisper_tick` in `src/sim/player.cpp`; `Dialogue::say` in `src/game/dialogue.cpp`. Test: "Malkavian whispers: held for the NPC line, timed to its voice; at once outside a conversation; for Malkavians alone" in `tests/test_dialogue.cpp`.

## How one plays

`Whisper(kind)` in a script is `vamputil.Whisper`, which calls `pc.Whisper(kind)`: the player's `Whisper` input.

- **Malkavians only.** For anyone else it does nothing. (The original compares the player's character template with `Player_Malkavian`; OpenBL checks the clan.)
- **Outside a conversation** it plays at once.
- **In a conversation** the dialogue holds it until it gives the next NPC line (`CDialog::message_send`, `0x100e58e0`). An NPC line's statements and action run before the line is given, so a whisper there comes with that line.
  - **With a voice:** the NPC says the line and hands the whisper over with its sound file. The whisper plays half a second before the line's voice ends.
  - **Without a voice:** it plays a tenth of a second later.
- **Which file:** the `.wav` files in `sound/whispers/<kind>/` are counted and one is picked at random.
- **How it sounds:** emitted from the player, to the player alone, at full volume and normal pitch.

A whisper still held when a conversation ends is forgotten when the next one starts (`Acquire` and `load` clear CDialog's +0x33ad). Every shipped `Whisper(...)` is in an NPC line's action column, which runs once the line has been said ([dialogue.md](../formats/dialogue.md)), so the whisper comes with the next NPC line; after Cal's 151, an `(Auto-End)`, it is held as the conversation closes and never heard.

Not kept over a save: a held whisper, and one waiting its turn (at most a few seconds).
