# Computers

Computers (`prop_hacking`): their terminals, email, menus behind passwords, and hacking. Code: `Computer` in `src/sim/usables.cpp`, `formats::parse_terminal` (`openbl/formats/terminal.hpp`), `game::Terminal` (`openbl/game/terminal.hpp`), `ui::TerminalScreen`; tests: `tests/test_terminal.cpp`, `tests/test_sim.cpp` ("Computers integration ..."). The original's is `vampire.dll`'s `CPropHacking` on `CBaseTerminal` (server side: the client sends each key as `hackcmd <char>`, CTRL-C as `hackcmd break`, leaving as `hackcmd quit`) and `client.dll`'s `C_BaseTerminal`. The screens below follow footage of the original (`docs/gameplay_footages/computer_and_other_items.mp4`, not in the repository); their words are `strings.txt`'s `Hacking_Strings`.

## The computer

A `prop_hacking` (53 in the maps) keys: `hack_file` (its terminal, `vdata/HackTerminals/*.txt`), `textcolumns` and `textrows` (its screen: mostly 36 by 24), `difficulty` (hacking), `skilltype` (2, hacking), `start_enabled`; `Enable`, `Disable`. Used, it fires `OnUseBegin` and the terminal opens; leaving it, `OnUseEnd`. Its commands fire `OnTrigger0` to `OnTrigger7`. Its use icon is `Hacking`.

## The terminal file

`TerminalDefinition`: `screen saver` (bounced about while idle; not drawn yet), `brackets` (around the prompt, `{}`), `email_username` and `email_password`, `difficulty` (hacking the email), `LogonScreen` (`line0`, `line1`, ...), `Email` blocks (`subject`, `sender`, `body`, `dependency`, a Python expression that must hold for it to be listed, `runscript`, run the first time it is read, `autodelete`, gone once read), and `SubDir` blocks, menus (`name`, typed to enter it; `password`; `difficulty`; `description`), holding `Function` blocks, commands (`name`, typed to run it; `description`; `runtext`, printed; `trigger`, the `OnTrigger` it fires; `runscript`; `dependency`). The 51 shipped terminals hold 102 emails, 75 menus and 217 commands.

## The screens

- **Home:** the logon lines in a dashed box (`+---+`), "You have N email messages, M unread", "Home Menu", "Available Menus:" (`email`, if it has any, and the menus), "Available Commands:" (`help`, `quit`), and at the foot "Type Menu or Command" and the prompt, `{name@home}` (the user's name: the original takes Source's player name, OpenBL the system's user name).
- **Commands anywhere:** a menu's name enters it; `email`; `help` ("Help Information" and its four lines); `list` (the menus and the commands here); `home`; `quit` (leaves the computer, as Escape does). Anything else: "Invalid command", "Type 'help' for assistance".
- **A password asked** (email with an `email_password`, a menu with a `password`): "Password Required", "Password:" at the foot, and on the HUD "Press CTRL-C to use the Hacking feat". Typed (in any case), it enters; wrong, "PASSWORD FAILED". Given once, it is not asked again.
- **Hacking (CTRL-C):** the menu's `difficulty`, else the terminal's, else the computer's. Hacking (the feat: Wits + Computer) below it: "Skill too low to make hack attempt at difficulty: N". Else "Making hack attempt at skill: N", and (5 − Hacking / 4) / Celerity's rate seconds later it enters, "Password accepted: <password>. Entering menu ..." (or "... Entering email."), as long as picking a lock takes (`CBaseVampireSkillEntity`, [locks.md](locks.md)).
- **Email:** "Email for  <username>", the emails listed while their dependency holds, `[1]subject` ..., at the foot "N total emails, choose 1...N", "[n]ext or [p]rev for more emails", "[q]uit to exit:". A number reads one: "<Subject:> ...", "<From:> ...", its body, and "[n]ext, [p]rev, [d]elete, [m]enu," "[q]uit:" (`m` back to the list, `q` home).
- **A menu:** its description boxed, "Current Menu: <name>", its commands; a command shows its `runtext` and "[Press 'ENTER' to continue]". (These two screens are OpenBL's: the footage shows none.)

**What OpenBL does its own way:** the original draws the terminal on the computer's monitor in the world, the camera moving to it; OpenBL draws it over the view, a 4:3 green screen, each character in its column. The original's font is a system one (a monospaced pixel face); OpenBL's is the shipped Tahoma bitmap. What was read, deleted and unlocked is kept while the terminal is open (not between uses, nor in saves); `global_email` (shared email) is not read.

Keypads (`prop_keypad`: `passcode`, `text_id` naming a title in `vdata/HackTerminals/prop_keypad.txt`, `OnCorrectPassword`) are not built yet.
