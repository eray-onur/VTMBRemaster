# Computers

Computers (`prop_hacking`): their terminals, email, menus behind passwords, and hacking. Code: `Computer` in `src/sim/usables.cpp`, `formats::parse_terminal` (`openbl/formats/terminal.hpp`), `game::Terminal` (`openbl/game/terminal.hpp`), `ui::TerminalScreen`; tests: `tests/test_terminal.cpp`, `tests/test_sim.cpp` ("Computers integration ..."). The original's is `vampire.dll`'s `CPropHacking` on `CBaseTerminal` (server side: `AcceptCmd`, `0x1021a830`, takes what the client sends: a line as `hackcmd <line>` when Enter is pressed, CTRL-C as `hackcmd break`, leaving as `hackcmd quit`; on an email's screen each key as it is pressed, below) and `client.dll`'s `C_BaseTerminal`. Code besides: `game::TerminalDisplay` and `game::paint_terminal` (`openbl/game/terminal_display.hpp`).

## The computer

A `prop_hacking` (53 in the maps) keys: `hack_file` (its terminal, `vdata/HackTerminals/*.txt`), `textcolumns` and `textrows` (its screen: mostly 36 by 24), `difficulty` (hacking), `skilltype` (2, hacking), `start_enabled`; `Enable`, `Disable`. Used, it fires `OnUseBegin` and the terminal opens; leaving it, `OnUseEnd`. Its commands fire `OnTrigger0` to `OnTrigger7`. Its use icon is `Hacking`.

## The terminal file

`TerminalDefinition`: `screen saver` (shown while idle), `brackets` (around the prompt, `{}`), `email_username` and `email_password`, `difficulty` (in seven files, meant for hacking the email, but never read: [hacking](#hacking)), `LogonScreen` (`line0`, `line1`, ...), `Email` blocks (`subject`, `sender`, `body`, `dependency`, a Python expression that must hold for it to be listed, `runscript`, run the first time it is read; `autodelete` is in `haven_pc.txt`'s two spams and the examples, but `vampire.dll` never reads it, so they stay once read: footage of the pawnshop laptop lists "DANG! It's big you know!!!111" again after it was read; [CUT_CONTENT.md](../CUT_CONTENT.md#emails-that-delete-themselves-once-read-autodelete)), and `SubDir` blocks, menus (`name`, typed to enter it; `password`; `difficulty`; `description`), holding `Function` blocks, commands (`name`, typed to run it; `description`; `runtext`, printed; `trigger`, the `OnTrigger` it fires; `runscript`; `dependency`). The 51 shipped terminals hold 102 emails, 75 menus and 217 commands.

## The screens

Each screen is written as `vampire.dll`'s `CPropHacking` writes it, command by command (below), so the rows come out as the original's: checked row for row against footage of the pawnshop's laptop (`docs/gameplay_footages/computer_and_other_items.mp4`, not in the repository). Their words are `strings.txt`'s `Hacking_Strings`. Every screen but an email's starts with a **head** (`0x1021b140`): margins of one column each side, the screen cleared, and a box of dashes (`+----+`) with an empty row, the title, and an empty row in it. Text is 34 characters to a row of 36.

- **Home** (`0x1021aca0`): the logon lines boxed (all starting at the column that centres the longest); "You have N email messages, M unread" and an empty row, if it has email; "Home Menu"; "Available Menus:" (`email`, then the menus, three columns in); "Available Commands:" (`help`, `quit`). At the foot (`0x1021b410`) "Type Menu or Command" on the last row but one, and on the last the prompt, `{name@home}` (the terminal's `brackets`; seven letters of the player's name: the original takes Source's player name, OpenBL the system's user name).
- **A menu** is the same screen: its `description` boxed, "<Name> Menu", the menus to go to (`email`, `home`, the others), and its commands, twenty at most. The prompt names the menu.
- **Commands anywhere:** a menu's name enters it; `email`; `help` (`0x1021b030`: "Help Information" boxed and its four lines, an empty row before each); `list` (the screen it is on, again); `home`; `quit` (leaves the computer, as Escape does). Anything else (`0x1021c3c0`): "Invalid command: <what was typed>" boxed, "Type 'list' to get the available commands", "Type 'help' for assistance", and "[Press 'ENTER' to continue]" on the last row.
- **A password asked** (`0x1021b5e0`; email with an `email_password`, a menu with a `password`): "Password Required" boxed; for a menu, "A password is required to enter subdirectory {name}"; "Password:" on the last row, what is typed straight after it; in the info window "Press CTRL-C to use the Hacking feat". Wrong, the box reads "PASSWORD FAILED" and "Press 'ENTER' to go back" is added. Nothing typed, "quit" or Escape goes home (`0x10217f50`, `0x1021c6a0`; until 2026-12-31 OpenBL took nothing for a wrong password, and Escape left the computer). Right (in any case; `0x1021c890`): "Password Succeeded" boxed, "Password accepted: <password>. Entering menu  {name}" (or "... Entering email."), and Enter goes on. Given once, it is not asked again.
- **Hacking (CTRL-C)** at a password: [below](#hacking).
- **The emails** (`0x1021c040`): "Email for  <username>" boxed; the emails whose dependency holds, ten to a page, `[1]subject`, an unread one's number in inverse video; on the last three rows "N total emails, choose 1...N", "[n]ext or [p]rev for more emails", "[q]uit to exit:". A line is typed and sent with Enter (`0x1021b9c0`): a number reads that email; otherwise its first letter, without case, turns the page (`n`, `p`) or goes home (`q`); anything else shows the list again.
- **An email** (`0x1021c260`; no head): two empty rows, "(Subject:) ...", "(From:) ...", two empty rows, its body. The foot, "[n]ext, [p]rev, [d]elete, [m]enu, [q]uit: ", is written on the last row but one, where its last word does not fit: it goes to the last row, and (below) the screen moves up a row, leaving an empty row over "[q]uit:". It takes keys, not lines: the screen sets `m_HackFlags` 4 (`0x10219240`), and the client sends each key as it is pressed (`client.dll` `0x100c7166`, `hackcmd %c`; Escape leaves). `n` and `p` read the next and the previous email (at either end the same one is shown again), `d` deletes it and shows the list, `m` shows the list, `q` goes home; any other key, Enter and Backspace among them, is refused and `AcceptCmd` shows the list (`0x1021a91c`). Footage of the pawnshop laptop: `n` pressed three times turns three emails, no Enter between. Until 2026-12-14 OpenBL waited for Enter here. The screens that say "[Press 'ENTER' to continue]" set `m_HackFlags` 1: the client sends only Enter and Escape.
- **A command run** (`0x1021c6d0`): its menu's description boxed, its `runtext`, "[Press 'ENTER' to continue]".

## Hacking

As the original has it since 2026-12-31 (`Terminal::begin_hack`). Before, a skill too low was told at once and nothing tried, the password's place held letters at random to the end, some difficulties were read where the original does not, and keypads could be hacked.

- **How it starts.** CTRL-C while a password is asked: the client sends "break" (`client.dll` `0x100c7159`), and `AcceptCmd` starts the attempt (`0x1021a93b`, `0x10217b30`). The word typed and given with Enter does the same. Anywhere else "break" is a line like any other: no such command.
- **What it needs.** Hacking (the feat: Wits + Computer) of at least the menu's `difficulty`, if that is above 0, else the computer's own, the map's key (`0x1021cae0`). An email's password always goes by the computer's own. A `difficulty` at the top of the file is never read (`LoadFromFile`, `0x1021cba0`), so of the six that guard an email five need something else than they say: the Fu lab's `fu_terminals2` Hacking 1, not 7; three of the net cafe's 5, not 2, 3 and 4; the museum's `museum_computer_2` 2, not 3. Every computer goes by Hacking, whatever its `skilltype` (`0x1021a239` sets it, as the map loads): nine in the maps say 1, lockpicking.
- **The attempt.** No dice (`0x101e8100`), and it is decided at once, with the computer's outputs, as a lock's (`0x10217b64`): `OnSkillAttemptBegin`, `OnSkillAttemptCycle`, then `OnSkillSuccess` or `OnSkillFail`. The player learns of it only after (5 − Hacking / 4) / Celerity's rate seconds ([locks.md](locks.md)), and there is no telling before: with enough skill the password is typed, without it letters at random, as many. They fill in from the left as the time goes, and the rest of the row flickers, new letters each time (`0x10217d60`; *OpenBL's:* 20 times a second rather than each frame, since each change is a new picture of the screen to make), to the sound of typing. No key is taken meanwhile, Escape neither.
- **What comes of it.** What was typed is given as the password. Right, "Password Succeeded". Wrong, the home menu, not "PASSWORD FAILED" (`0x1021c560`). It can be tried again at once.
- **The notes** are in the info window, not on the computer's screen (the `InfoCtrl` message's cases 3, 5 and 6, from `0x10055da7`): "Press CTRL-C to use the Hacking feat" while a password is asked; "Making hack attempt at skill: N"; after one that failed "Skill too low to make hack attempt at difficulty: N", until the next line is given. White, with a black shadow two pixels off, no box, at the foot of the screen ([triggers.md](triggers.md#info-window-game_text)). `Terminal::note`.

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

**A new picture** (*OpenBL's*) is made only when what the screen shows changes: its cells, its cursor's place, and the blink's phase while a cursor shows. The program paints it and the renderer takes it as the frame is prepared (`Scene::set_screen` keeps it for `update`). Until 2026-12-25 it was handed over between frames, where making a texture waits for the graphics card to finish the frame before, and a keypad waiting for its code blinks its cursor all the time (a solved one, with no cursor, was painted again at each blink too): each keypad cost a stall of some 8 ms four times a second, wherever on the map the player was. Prelude I's oil rig, with two keypads and a computer, stuttered four times a second for it (115 stalls of 15 ms in 25 seconds, 2 after). A screen far from the player's eyes is left as it is: beyond 512 units a keypad's cursor stays lit, and beyond 2,048 an idle computer's saver stays where it was (neither can be made out from there).

**Sounds** (`0x10217690`) are four files under `sound/usable/computers/<soundgroup>/` (the entity's `soundgroup`: `old_computer` for 47 of the 53 computers, `tech_computer` for 2, `keypad` for four keypads; `fancy_computer` ships and nothing names it), heard from the computer:

- `access`: the player sits down to it.
- `typing`: 7.4 seconds of keys clattering, while the Hacking feat works at a password (`0x10217b30`); stopped as the attempt is done (`0x10217d60`). The player's own keys make no sound at a computer (only a keypad has a key sound, `pad_keystroke_1.wav`).
- `error`: a password asked or failed, a command it does not know.
- `accept`: a password taken, a menu entered, `home`.

They all play on one channel of the computer (`0x101f5950`), so a new one cuts the last short. The footage's sound has the `access`, `error` and `accept` beeps where the code says (and no `typing`: nothing is hacked in it). OpenBL also stops them when the player leaves the computer.

Fourteen entities name `elevator_button`, a group with no files: silent.

<a id="the-view"></a>**The view.** The use (`CPropHacking` `0x1021a5b0`, `CPropKeypad` `0x1021ddf0`) makes a `camera_cinematic` (`0x10070470`) playing `vdata/camerashots/special-case.txt`'s **`Hacking`** shot on the terminal and gives it the player's view (`0x1017cef0`). The shot flies to the model's `screen_axis` attachment and looks at its `screen`, at up to 300 units a second (`MoveAccel` 250), with a field of view of 75 and the HUD shown. The model so sets the distance: about 9 units from a keypad (`AlarmKeypad.mdl`), which is seen whole, and 16 from a monitor or a laptop. At the end of the use the view is cut back to the player's (`0x10218220`, `SetCamera(0)`). The footage's laptop agrees.
- The player is turned to the middle of the terminal's box while they use it (each tick, `0x102182b0`), and is left looking at it. They are held where they stand.
- The crosshair, the use icon and the glow of what can be used are off meanwhile, and so is the weapon in hand (`DrawViewmodel` 0).
- **Not built:** a player further than 80 units (in x and y together) from the terminal's box is slid towards it (`0x10218320`).
- *OpenBL's:* a model without the two attachments (`furniture/computer_new/monitor.mdl`, one prop in the maps) has the view OpenBL gave every terminal until 2026-12-31: square on, half a second each way, the screen filling about half the view's height, and now never nearer than 9 units. What the original does with such a model was not read.

**What OpenBL does its own way:**

- Typed characters and rubbing out redraw the row; the original writes and erases cell by cell.
- A menu's `dependency` is not read.
- Without the game's `client.dll` there is no font, and the terminal is drawn over the view in Tahoma as before.

## Keypads

**Its screen.** A keypad is drawn on its own screen as a computer is on its monitor. The keypad model (`AlarmKeypad.mdl`) looks for its materials in `models/scenery/furniture/computer/` before its own folder, so its `screen` is the computers' `screen.vmt`, with the `TextConsole` proxy. (Its own folder's `screen.vmt`, with no proxy, is never reached.) Both classes reach the client as `CBaseTerminal` (`client.dll` knows only `C_BaseTerminal`), so the keypad's 20 by 6 grid is painted as a computer's is ([The screen](#the-screen)), its text in the middle of the texture.
- **What it shows:** its title and the code's row (`0x1021df90`), drawn by a think a second after it spawns (`0x1021d9d0`; OpenBL draws it at once). It shows "Password:", or "Password Succeeded" once solved. It changes as its use goes and keeps what its use left (`0x1021de40` sets no saver).
- **The view** goes up to it as to a computer's screen, by the same shot ([the view](#the-view)). Until 2026-12-31 OpenBL fitted the keypad's small display to half the view's height, some two units away: only bare wall was seen on the way, and none of the keys once there.
- **Solved, it lets the player go** at its next tick (its slot 0xa4, `0x1021de70`, makes the call "quit" does, `0x10167fd0`). OpenBL kept them at it until they typed "quit".
- Without the game's `client.dll` the keypad is drawn over the view in Tahoma, as computers are.

A `prop_keypad` (16 in the maps) is a terminal too: `vampire.dll`'s `CPropKeypad` on `CBaseTerminal` (`0x1021d660` on). Its keys: `passcode`, `text_id` (a `keypad` block of `vdata/HackTerminals/prop_keypad.txt` by its `TextID`, whose `TitleText` it shows), `textcolumns` and `textrows` (20 by 6), `difficulty`, `start_enabled`; outputs `OnCorrectPassword` and `OnIncorrectPassword`. Its screen (`0x1021df90`): the title at the top and "Password:" with the code typed on the last row; a wrong code fires `OnIncorrectPassword` and shows "PASSWORD FAILED" above it; the right one (in any case) fires `OnCorrectPassword` and shows "Password Succeeded" instead, and the keypad is done with: it cannot be used again (`0x1021ddc0`; OpenBL sends it `Solved`, kept in saves). "quit" or "exit" leaves it (`0x1021deb0`). Each key typed plays `Environmental/Electronic/pad_keystroke_1.wav`. It cannot be hacked, whatever `difficulty` and `skilltype` its map gives it: its `AcceptCmd` knows only "quit" and "exit", so the "break" that CTRL-C sends is a wrong code like any other, and it shows no note on hacking (`0x1021ddf0` only names the `Hacking` camera shot). Until 2026-12-31 OpenBL let CTRL-C open it. Several maps put a decoy by the real pad (`glaze_keypad_fake`, `GLAZE`; `hannah_keypad_fake` and `fake_keypad`, `haha`), the real one hidden until a script shows it. Without the game's font OpenBL draws the panel over the view as big as the keypad's 20 by 6 cells, in the computers' cell size.

## Kept between uses

A computer remembers what its terminal was told (code: `sim::TerminalState`, `game::kept_terminal_state` and `game::keep_terminal_state`, `Terminal::state` and `restore`). Tests in `tests/test_terminal.cpp`: "what was read, deleted and unlocked is kept between uses" and "a computer keeps its terminal's state in saves; the havens' share their email".

`CPropHacking` keeps it in fields its save holds:
- `m_bSubdirUnlocked`: five flags, one per menu whose password was given.
- `m_bEmailUnlocked`: the email's password was given.
- `m_EmailFlags`: 128 numbers, one per email. 1 means read (`0x1021a530`) and 2 means deleted by `[d]elete` (`0x1021a560`).

`CPropKeypad` keeps `m_bIsUnlocked`, its code given.

When the player sits down to the computer again:
- the menus and email whose password was given do not ask again;
- an email read is not counted unread, and its `runscript` does not run again;
- an email deleted is gone;
- a keypad solved stays solved, on its screen too.

OpenBL's saves keep the same (the computer's `unlocked`, `email_unlocked`, `email_flags`, `solved`). A loaded original save gives them from those fields.

**Shared email.** The four havens' computers (`haven_pc` in `sm_pawnshop_1`, `la_hub_1`, `la_chantry_1` and `la_skyline_1`) have `global_email` 1. Their email's flags are the player's, by the computer's name (`CBasePlayer::m_GlobalEmailFlags`):
- taken as the player sits down (`LoadGlobalEmailState`, `0x1021a2f0`, from the use's start, `0x1021a5b0`);
- given back as they leave (`SaveGlobalEmailState`, `0x1021a3d0`, from `0x1021a6c0`).

So an email read in one haven is read in all of them. OpenBL keeps these flags in the player's character (`sim::Character::global_email`, in its saves). The original's save holds them in a field of its own kind that OpenBL does not read, so a loaded original save starts them unread.
