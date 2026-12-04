# Computers

Computers (`prop_hacking`): their terminals, email, menus behind passwords, and hacking. Code: `Computer` in `src/sim/usables.cpp`, `formats::parse_terminal` (`openbl/formats/terminal.hpp`), `game::Terminal` (`openbl/game/terminal.hpp`), `ui::TerminalScreen`; tests: `tests/test_terminal.cpp`, `tests/test_sim.cpp` ("Computers integration ..."). The original's is `vampire.dll`'s `CPropHacking` on `CBaseTerminal` (server side: the client sends each key as `hackcmd <char>`, CTRL-C as `hackcmd break`, leaving as `hackcmd quit`) and `client.dll`'s `C_BaseTerminal`. Code besides: `game::TerminalDisplay` and `game::paint_terminal` (`openbl/game/terminal_display.hpp`).

## The computer

A `prop_hacking` (53 in the maps) keys: `hack_file` (its terminal, `vdata/HackTerminals/*.txt`), `textcolumns` and `textrows` (its screen: mostly 36 by 24), `difficulty` (hacking), `skilltype` (2, hacking), `start_enabled`; `Enable`, `Disable`. Used, it fires `OnUseBegin` and the terminal opens; leaving it, `OnUseEnd`. Its commands fire `OnTrigger0` to `OnTrigger7`. Its use icon is `Hacking`.

## The terminal file

`TerminalDefinition`: `screen saver` (shown while idle), `brackets` (around the prompt, `{}`), `email_username` and `email_password`, `difficulty` (hacking the email), `LogonScreen` (`line0`, `line1`, ...), `Email` blocks (`subject`, `sender`, `body`, `dependency`, a Python expression that must hold for it to be listed, `runscript`, run the first time it is read, `autodelete`, gone once read), and `SubDir` blocks, menus (`name`, typed to enter it; `password`; `difficulty`; `description`), holding `Function` blocks, commands (`name`, typed to run it; `description`; `runtext`, printed; `trigger`, the `OnTrigger` it fires; `runscript`; `dependency`). The 51 shipped terminals hold 102 emails, 75 menus and 217 commands.

## The screens

Each screen is written as `vampire.dll`'s `CPropHacking` writes it, command by command (below), so the rows come out as the original's: checked row for row against footage of the pawnshop's laptop (`docs/gameplay_footages/computer_and_other_items.mp4`, not in the repository). Their words are `strings.txt`'s `Hacking_Strings`. Every screen but an email's starts with a **head** (`0x1021b140`): margins of one column each side, the screen cleared, and a box of dashes (`+----+`) with an empty row, the title, and an empty row in it. Text is 34 characters to a row of 36.

- **Home** (`0x1021aca0`): the logon lines boxed (all starting at the column that centres the longest); "You have N email messages, M unread" and an empty row, if it has email; "Home Menu"; "Available Menus:" (`email`, then the menus, three columns in); "Available Commands:" (`help`, `quit`). At the foot (`0x1021b410`) "Type Menu or Command" on the last row but one, and on the last the prompt, `{name@home}` (the terminal's `brackets`; seven letters of the player's name: the original takes Source's player name, OpenBL the system's user name).
- **A menu** is the same screen: its `description` boxed, "<Name> Menu", the menus to go to (`email`, `home`, the others), and its commands, twenty at most. The prompt names the menu.
- **Commands anywhere:** a menu's name enters it; `email`; `help` (`0x1021b030`: "Help Information" boxed and its four lines, an empty row before each); `list` (the screen it is on, again); `home`; `quit` (leaves the computer, as Escape does). Anything else (`0x1021c3c0`): "Invalid command: <what was typed>" boxed, "Type 'list' to get the available commands", "Type 'help' for assistance", and "[Press 'ENTER' to continue]" on the last row.
- **A password asked** (`0x1021b5e0`; email with an `email_password`, a menu with a `password`): "Password Required" boxed; for a menu, "A password is required to enter subdirectory {name}"; "Password:" on the last row, what is typed straight after it; on the HUD "Press CTRL-C to use the Hacking feat". Wrong, the box reads "PASSWORD FAILED" and "Press 'ENTER' to go back" is added. Right (in any case; `0x1021c890`): "Password Succeeded" boxed, "Password accepted: <password>. Entering menu  {name}" (or "... Entering email."), and Enter goes on. Given once, it is not asked again.
- **Hacking (CTRL-C):** the menu's `difficulty`, else the terminal's, else the computer's. Hacking (the feat: Wits + Computer) below it: "Skill too low to make hack attempt at difficulty: N". Else "Making hack attempt at skill: N", a letter at random is typed for each of the password's (figures on a keypad) to the sound of typing, and (5 − Hacking / 4) / Celerity's rate seconds later the password is accepted, as long as picking a lock takes (`CBaseVampireSkillEntity`, [locks.md](locks.md)).
- **The emails** (`0x1021c040`): "Email for  <username>" boxed; the emails whose dependency holds, ten to a page, `[1]subject`, an unread one's number in inverse video; on the last three rows "N total emails, choose 1...N", "[n]ext or [p]rev for more emails", "[q]uit to exit:".
- **An email** (`0x1021c260`; no head): two empty rows, "(Subject:) ...", "(From:) ...", two empty rows, its body. The foot, "[n]ext, [p]rev, [d]elete, [m]enu, [q]uit: ", is written on the last row but one, where its last word does not fit: it goes to the last row, and (below) the screen moves up a row, leaving an empty row over "[q]uit:". `m` goes back to the list, `q` home.
- **A command run** (`0x1021c6d0`): its menu's description boxed, its `runtext`, "[Press 'ENTER' to continue]".

## The screen

The original's terminal is a grid of characters in `client.dll` (`C_BaseTerminal`), which the server writes to and the client paints onto the computer's monitor. OpenBL does the same: `game::TerminalDisplay` (the grid), `game::paint_terminal` (the picture), `render::PropRenderer::set_screen` (the monitor).

**The grid** is 36 columns by 24 rows at most (three computers ask for more, 42 by 32, 56 and 72 columns: OpenBL gives them 36 by 24). A cell is a character with bit 7 set for normal video and clear for inverse, as on an Apple II. The server sends nine commands (`0x100c83a0`):

| | |
|---|---|
| 1 | the cursor to a column (counted from the left margin) and a row |
| 2 | print a string |
| 3 | take input: the cursor shows, a `_` in place of its cell, a quarter of a second on and off |
| 4 | clear |
| 5, 6 | normal, inverse video |
| 7 | the margins: columns kept free on the left and the right |
| 8, 9 | rub out; one character |

- **Printing wraps by words** (`0x100c7fb0`): a word that would end past the right margin starts the next row (unless it is too long for any row); a space at the margin is dropped.
- **The last row** (`0x100c8060`): a new line that lands on it moves the whole screen up a row instead, so the row above the cursor is then empty. That is the empty row in an email's foot.

**The picture** (`0x100c77f0`) is a 512 by 512 texture, the text in its middle, a cell 14 texels by 16:

- **The font** is the game's own, a table in `client.dll` (`0x10232ee8`): 146 glyphs of 7 by 8 dots in the order of an Apple II's character set, 45 accented letters among them. OpenBL reads it out of the user's `cl_dlls/client.dll` (found by its glyphs for `@` and `A`); it is not in the repository.
- **A dot** is two texels in the scheme's dot colour, with a texel of its halo colour to either side; where dots meet the colours add.
- **Rows.** Each row of dots is one texel row, and the row under it is a quarter of it plus a quarter of the next: the dim lines between. Each row of text glows faintly along its whole width.
- **Colours** are the computer's `colorscheme` (`0x10233378`): 0 green with the odd dots purple and 1 amber with the odd dots blue (an Apple II's colour fringes: most computers are 0, Kilpatrick's is 1), 2 amber, 3 green (the pawnshop's laptop).

**The monitor.** The models' screen material (`models/scenery/furniture/computer/screen`) names a texture of eight magenta texels and the `TextConsole` proxy, which puts the terminal's texture in its place. A computer with no picture yet is dark.

**Idle** (`0x1021a740`), a computer shows its terminal's `screen saver` text ("Have a nice day!") at a random place, in normal or inverse video, moved every `ss_delay` seconds (2 if not set). After use its last screen stays `ss_start` seconds.

**Sounds** (`0x10217690`) are four files under `sound/usable/computers/<soundgroup>/` (the entity's `soundgroup`: `old_computer` for 47 of the 53 computers, `tech_computer` for 2, `keypad` for four keypads; `fancy_computer` ships and nothing names it), heard from the computer:

- `access`: the player sits down to it.
- `typing`: 7.4 seconds of keys clattering, while the Hacking feat works at a password (`0x10217b30`); stopped as the attempt is done (`0x10217d60`). The player's own keys make no sound at a computer (only a keypad has a key sound, `pad_keystroke_1.wav`).
- `error`: a password asked or failed, a command it does not know.
- `accept`: a password taken, a menu entered, `home`.

They all play on one channel of the computer (`0x101f5950`), so a new one cuts the last short. The footage's sound has the `access`, `error` and `accept` beeps where the code says (and no `typing`: nothing is hacked in it). OpenBL also stops them when the player leaves the computer.

Fourteen entities name `elevator_button`, a group with no files: silent.

**The view** goes up to the screen in use, square on, and back when the player leaves. This part is fitted to the footage, not read: half a second each way, the screen filling about half the view's height. The crosshair, the use icon and the glow of what can be used are off meanwhile.

**What OpenBL does its own way:**

- Typed characters and rubbing out redraw the row; the original writes and erases cell by cell.
- A hack's two messages are printed on the password screen; where the original shows them was not read.
- A menu's `dependency` is not read, nor `global_email` (shared email).
- What was read, deleted and unlocked is kept while the terminal is open, not between uses nor in saves.
- Without the game's `client.dll` there is no font, and the terminal is drawn over the view in Tahoma as before.

## Keypads

A keypad's terminal is still drawn over the view (green text on a dark panel, in Tahoma): its screen material is the same magenta placeholder with no proxy, and how the original puts its text there was not read. Its screen in the world is dark.

A `prop_keypad` (16 in the maps) is a terminal too: `vampire.dll`'s `CPropKeypad` on `CBaseTerminal` (`0x1021d660` on). Its keys: `passcode`, `text_id` (a `keypad` block of `vdata/HackTerminals/prop_keypad.txt` by its `TextID`, whose `TitleText` it shows), `textcolumns` and `textrows` (20 by 6), `difficulty`, `start_enabled`; outputs `OnCorrectPassword` and `OnIncorrectPassword`. Its screen (`0x1021df90`): the title at the top and "Password:" with the code typed on the last row; a wrong code fires `OnIncorrectPassword` and shows "PASSWORD FAILED" above it; the right one (in any case) fires `OnCorrectPassword` and shows "Password Succeeded" instead, and the keypad is done with: it cannot be used again (`0x1021ddc0`; OpenBL sends it `Solved`, kept in saves). "quit" or "exit" leaves it (`0x1021deb0`). Each key typed plays `Environmental/Electronic/pad_keystroke_1.wav`. CTRL-C hacks it as a computer's password (with the Hacking feat, `0x1021ddf0`, against its `difficulty`). Several maps put a decoy by the real pad (`glaze_keypad_fake`, `GLAZE`; `hannah_keypad_fake` and `fake_keypad`, `haha`), the real one hidden until a script shows it. OpenBL shows a hack's messages under the title (the original's keypad screen has no place for them), and draws the panel as big as the keypad's 20 by 6 cells, in the computers' cell size.
