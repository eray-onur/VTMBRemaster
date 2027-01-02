# Content issues: bugs left in the shipped data

Bugs the developers left in Bloodlines' own data (the unpatched Steam release): dialogue, Python level scripts, the maps' entities, `vdata` and sound schemes. Engine slips (what `vampire.dll`, `client.dll` and `engine.dll` do wrong) are in [ORIGINAL_ISSUES.md](ORIGINAL_ISSUES.md).

OpenBL plays the shipped data as it is ([ROADMAP.md](ROADMAP.md): vanilla is the baseline), so these show in OpenBL as they do in the original; the Unofficial Patch fixes many of them in its own files. The list comes from a scripted pass over every file (names checked case-insensitively against every map, script and file the game ships), with what a broken line does settled by reading `vampire.dll`; headline entries were checked again by hand. Treat "Suspect" entries as leads.

Scope: the shipped data and scripts (dialogue `.dlg`, Python level scripts, BSP entity lumps, `vdata`, sound schemes). The engine code is not audited, but some of it was read to settle what a broken line actually does (see "Engine facts used"). Issues already listed in [ORIGINAL_ISSUES.md](ORIGINAL_ISSUES.md#mistakes-in-the-shipped-data) are left out: the observatory's 51 dead sends, `IsDead`/`G.morgue`, `item_w_fists_zombie`, the dance01 werewolf, the `\\` materials, and the rest.

**Confidence labels**
- **Confirmed**: the defect is in the data and its effect follows from engine code that was read, or from Python semantics.
- **Likely**: the defect is certain but its in-game effect is inferred.
- **Suspect**: it may be intended, or the effect could not be settled.

"UP" marks entries that the Unofficial Patch changes in the same place. That is independent corroboration only: the audit is of vanilla.


## Engine facts used (read from `vampire.dll`)

- **Dialogue conditions** (PC-line field 5) go through `CDialogDependency::Parse` (`0x100e8fc0`). It splits the text **once**, at the first `|` if there is one, otherwise at the first `&`; the sides are not split again, and a `;` is not a separator. Each side (`ParseDep`, `0x100e9290`) is a stat test when its first word names a stat or feat, else Python. The stat parser (`0x102047d0`) works on a lower-cased copy: `f_` or `m_` anywhere makes the test that gender's (and skips the first two characters), the first `-` becomes a space and makes it "at most", then `strtok` takes the name and `atoi` of the next word. **Anything after those two words is ignored**, and a second word that is no number gives 0 (`Humanity >= 5` tests "Humanity at least 0"). A Python side runs with `Py_eval_input`; when it raises, the side is **false**.
- **NPC-line field 5 and every action field** are not dependencies: `CDialog::CallEventScript` (`0x100e4f30`) cuts the cell at its first `;`, or failing one its first `&`, again and again, and runs each piece on its own with `Py_single_input` (`0x100`, call at `0x100e5139`). A piece that raises does not stop the pieces after it. So `A & B` runs `A` and then `B`, but `A & B; C` runs `A & B` as one Python statement.
- **`usescript`** on an NPC is evaluated (`0x102`, call at `0x100e0e5a`) only when no "(Starting Condition)" row matches.
- **`pc.SetQuest`** returns `None` (`_Py_NoneStruct`, `0x1019987f`). Quest titles are matched with `Q_strnicmp(title, name, strlen(title))`, which is case-insensitive (`0x10221a79`).
- **Map Python**: the 6th field of an output (`target,input,param,delay,times,<python>,`), `logic_pythoncheck.python_script` and `usescript` all run in `__main__`. `__main__` holds `from vampire import *`, `from vamputil import *` and `from <worldspawn levelscript> import *` (strings at `0x591960..`).
- **Unset `G.<flag>` attributes read as 0** (*inferred*: vanilla dialogue relies on `G.X == 0` being true for flags never set).

---

## 1. Dialogue: options that never appear, or appear when they should not

### 1.1 Windows "smart quotes": not a bug
Bytes `0x93`/`0x94` (“ ”) stand in for `"` in 22 conditions and 3 actions (Ming Xiao's clan branches, `regent.dlg` 273, `flynn.dlg` 14 and 112, `andrei.dlg` 313, `wongho.dlg` 585-586, Cal's and Chunk's whispers). The dialogue reader turns `0x93`, `0x94` and `0x92` into straight quotes as it reads each field (`0x100e7108`), so these run as written in vanilla. The Unofficial Patch rewrites them anyway. (`wongho.dlg` 585-586 still depend on `G.Mandarin_Knows`, which is never set: see 1.5.)

### 1.2 A stat check joined to Python with `and`/`or` instead of `&`/`|`. Confirmed (UP fixes most)
The stat parser keeps the first two tokens and throws the rest away, so only the stat check counts. 29 rows:

| File:line | Condition (the part that is silently dropped is after the number) | Visible result |
|---|---|---|
| `downtown la/tin_can_bill.dlg` 24 | `Seduction 4 and not IsMale(pc)` | Male PCs get the female seduction line. |
| `santa monica/phil.dlg` 4, 44, 74 | `Seduction 6 and not IsMale(pc) & G.Phil_Seduce < 2` | Male PCs get the female line "Are you saying you want me to leave?" |
| `downtown la/bum.dlg` 84, 94; `santa monica/smblueblood.dlg` 126 | `Dominate 1 and IsClan(pc,"Ventrue")` | Any PC with Dominate (for example a Tremere) gets the Ventrue-only command. |
| `downtown la/hannah.dlg` 148, 149 | `Humanity -6 and G.Hannah_Truth == 1` / `... == 0` | Both mutually exclusive lines show together. |
| `chinatown/ji.dlg` 187, 197 | `Persuasion 6 and not IsDead("Lu")` | Offered even after Lu Fang is dead. |
| `downtown la/chunk2.dlg` 373, 415; `chunk3.dlg` 373 | `Seduction 9 and G.Chunk_Seduce == 1` | The seduction follow-up shows without the earlier seduction. |
| `santa monica/tourette.dlg` 55, 104, 124, 154, 204 | `Persuasion 4 and G.Therese_Seduce >= 4 and G.Jeanette_Seduce >= 4` | The "make them stop fighting" options ignore both seduction flags. |
| `downtown la/bum.dlg` 90, 100 | `Persuasion - 5 or Intimidate - 5` | Only "Persuasion below 5" is tested. |
| `main characters/mingxiao.dlg` 522 | `Perception 4 or Wits 4` | Wits is never consulted. |
| `brother_kanker.dlg` 35, `christopher.dlg` 164, `nines.dlg` 814, `e.dlg` 52, `phil.dlg` 42, `smblueblood.dlg` 167, `trip.dlg` 54 | `<Stat> N and G.<flag> ...` (`trip.dlg` 54: `Intimidate 3 and Seduction <= 2`) | The one-time or state flag is ignored, so the option repeats or shows out of turn. |

### 1.3 Other conditions with a Python error (always false), or a broken stat test. Confirmed
| File:line | Condition | Effect |
|---|---|---|
| `downtown la/prince1.dlg` 674, 934, 963, 1059; `prince2.dlg` 294, 573, 1223 | `G.Prince_Hardwarn == 0 pc.masquerade == 4` (no `and`) | LaCroix's "hard warning" Auto-Link at Masquerade 4 never fires. The conversation falls through to Auto-End. UP rewrites these. |
| `main characters/jack.dlg` 1832, 1833 | `Humanity >= 5` / `Humanity <= 4` | Stat tests whose value is `atoi(">=")` = 0 and `atoi("<=")` = 0, so both are "Humanity at least 0" and **both** answers about the hunter show, whatever the Humanity. UP: `Humanity 5`/`Humanity -5`. |
| `hollywood/romero.dlg` 539 | `Persuasion >= 4 & IsClan(pc,"Malkavian")` | The left side is "Persuasion at least 0" (`atoi(">=")`), so the Persuasion 4 requirement is lost: any Malkavian gets the option. |
| `main characters/mingxiao.dlg` 143 | `(perception -4 or intelligence -3) & G.Ming_Human == 0` | Python on both sides of the `&`, so never offered (as `damsel.dlg` 314 below). UP replaces it. |
| `hollywood/vv.dlg` 794, 796, 797 | `G.Isaac_Quest == 1; G.Velvet_Snuff == 0` and similar (`;` inside an eval) | VV's "snuff film", "Ash" and "Isaac" topics never appear. UP fixes. |
| `main characters/caine.dlg` 295 | `IsClan(pc,"Ventrue"); pc.CurrentMoney() >= 10` | The Ventrue "ten bucks" tip is never offered. UP fixes. |
| `santa monica/vandal.dlg` 72 | field is `"Haggle 3; pc.CurrentMoney() >= 100⏎"` (CSV quotes and a line break) | The line break makes the original's reader slip a column: the condition read is `81`, which always holds, so "I'll give you $100…" is always offered, money or not. OpenBL reads the cell as written: `Haggle 3` (the `;` and the money check ignored, as the original would). UP fixes. |
| `generic/doll1.dlg`-`doll4.dlg` 122-125 | cells with line breaks (CSV quotes) | The original's reader slips a column and loses the action `npc.SetRelationship("player D_FR 5")`: the dolls never turn fearful. OpenBL reads the cells as written. |
| `downtown la/damsel.dlg` 314, 315 | `Python & Python` | A condition keeps one Python text, the second side's; with no stat test, `&` fails: never offered ([dialogue.md](formats/dialogue.md)). |
| `main characters/nines.dlg` 363; `ash.dlg` 13, 73, 83; `caine.dlg` 445 | `Python \| Python` | Only the right side is tested: Nines's 363 (`IsClan(pc,"Toreador")\|IsClan(pc,"Malkavian")`) is offered to a Malkavian, never a Toreador. |
| `santa monica/vandal.dlg` 163 (row 164) | `G.Vandal_Please < = 5 & G. Vandal_Please >= 3` | Python on both sides of the `&` never holds (and the left side is a syntax error). With `Vandal_Please` at 3-5, none of the three Auto-Links after line 161 is valid: 162 needs `==6`, 164 needs `<3`. The intended 181 branch is unreachable and the talk has no exit. UP fixes. |
| `giovanni/mira.dlg` 262 | `Persuasion 10 & G.Mira_Hidden = 1` (an assignment) | Never offered. UP: `==`. |
| `downtown la/boris.dlg` 75 | `Seduction 4 & Not IsMale(pc)` (capital `Not`), and the row has **only its female text** | Never offered: a row whose first text is empty is no line to the original at all ([dialogue.md](formats/dialogue.md)), whatever its condition. The same goes for the 97 rows left with only a Malkavian text when their lines were cut (`main characters/jack.dlg` 335 "May I mine your gray matter?", 336 "I am no longer here."). |
| `santa monica/trip.dlg` 140 | `... or IsClan(pc,"Nosferatu") or Trip_Name == 0` | `Trip_Name` lacks `G.`. For a female, non-Nosferatu PC with Seduction ≥3, every earlier test is false, so NameError makes the "Forget it" exit disappear. Likely. |

### 1.4 G-flag names spelled differently where they are set and tested. Confirmed (UP renames all but the last two)
| Read (file:line) | Written | Visible result |
|---|---|---|
| `nines.dlg` 764 `G.Nines_FreeState == 0` | `nines.dlg` 791 `G.Nines_Freestate = 1` | "You can't seriously expect me to take out the Kuei-Jin alone" stays on offer after it is answered. |
| `nines.dlg` 214, 223 `G.NInes_Leader == 0` | `nines.dlg` 241 `G.Nines_Leader = 1` | "Sounds like you're the prince of the anarchs" repeats. |
| `regent.dlg` 753, 754, 756, 757 `G.Regent_Lacroix` | 274, 293 `G.Regent_LaCroix = 1` (744 writes `Regent_Lacroix` but leaves the talk) | After you accuse Strauss of disloyalty to LaCroix (741 → 742 → 751), you are given the anarch lines ("I'd never sell out to the Camarilla") instead of the loyalist ones. |
| `regent.dlg` 424, 425 `G.Regent_Gargoyle_Inside == 1` | `regent.dlg` 481 `G.Regent_Gargoyleinside` | The Gargoyle "secrets" options never appear. UP: `Regent_Gargoyleinside == 0`. |
| `arthur.dlg` 34, 122, 182 `G.Arthru_Knox < 1` | `G.Arthur_Knox` (201, 221, 241…) | The test is always true, so Arthur keeps offering "Is the bounty hunter you have now any good?" after the Knox job. |
| `caine.dlg` 162, 166, 175, 176, 202 `G.Cain_Flee` | `caine.dlg` 191 `G.Caine_Flee = 1` | The cabbie's "Screw him / make my own destiny" options (166, 176) never show, and 162/175/202 always do. |
| `caine.dlg` 442, 445 `G.Caine_Anarchs` | `G.Caine_Anarch` (many) | The final reading never takes the anarch branch (442 → 451). Row 445's right side `G.Caine_Anarchs < 3 and …` is true, so **anarch-aligned players get the loner reading**. |
| `damsel.dlg` 313 `G.DamselRegent == 0` | `damsel.dlg` 511 `G.Damsel_Regent = 1` | "You know anything about the Regent?" never goes away. |
| `boris.dlg` 52, 53 `G.Demo_Go == 1` | `dema.dlg` 22, 23, 61, 71 `G.Dema_Go` | "This would be easier without your goon" never appears. |
| `mercurio.dlg` 1017 `G.Mercrio_Mgun == 0` (a starting condition) | `mercurio.dlg` 661 `G.Mercurio_Mgun = 1` | The start line 661 (the machine-gun topic) repeats on every visit once Story_State ≥60 and Swat = 1. |
| `isaac.dlg` 498 `G.Velvet_Ask == 1` | nothing; `G.Velvet_Ash` exists | "What can you tell me about Velvet?" never appears. UP replaces it. |
| `mingxiao.dlg` 514, 523 `G.Wong_Kiki`, `G.Kiki_Quest`, `G.Wong_Blewit` | `G.WongHo_Kiki` (`wongho.dlg` 121); the other two are never written | "His daughter has been kidnapped" never appears. UP: `G.WongHo_Kiki == 1 and G.Kiki_Rescued == 0`. |
| `isaac.dlg` 499, 682; `vv.dlg` 796 `G.Ash_Know` | nothing; `G.Ash_Known` is set in `ash.dlg` | "Tell me about Ash" never shows, and "Where can I find Ash?" always does. **Suspect**: UP keeps `Ash_Know`. |

### 1.5 Flags tested in dialogue but never set anywhere. Suspect (some are debug switches)
Checked across Python, dialogue, map outputs, quest events, hack terminals and other vdata. Debug toggles that are plainly meant to stay at 0 (`Extra_Lines` ×106, `Jack_Extra`, `Extra_Jack`, `Extra_Line`, `Flynn_Extra`, `Test_Jack`, `Test_Patty`) are left out. The rest:

- `G.Vick_Dead` (18 reads in `damsel.dlg`) and `G.Zhao_Dead` (5, `wongho.dlg`): no map or script sets them when Bishop Vick or Zhao dies.
- `G.Mandarin_Knows` (`wongho.dlg` 552-586 and `hackterminals/fu_terminals2.txt`).
- `G.Mitnick_Gary` (11 reads, `mitnick.dlg`), `G.Paul_Seen` (6, `damsel.dlg`), `G.Silver_Know` (4, `mingxiao.dlg`), `G.Kjspy_Dead` (`mingxiao.dlg` 14, 718, 824).
- `G.Nines_Spoken` (`skelter.dlg` 807-809; UP renames it `Nines_Ending`), `G.Nines_Finale` (`skelter.dlg` 532-533).
- `G.Muddy_Seen`, `G.Junkie_Exit`, `G.Jeanette_Mail`, `G.Knox_G`, `G.Asian_Seen`, `G.Ox_Story`, `G.PC_KnowsDMP`, `G.Sweeper_Isaac`, `G.Yukie_Egiru`, `G.Bank_Computer`, `G.Bertram_NR`/`Bertram_PLC`, `G.Carson_Rescued`, `G.Chris_Sarcophagus`, `G.Malcolm_Wife` (read in `malcolm.dlg`, set only in a hack terminal), `G.Regent_Prince`.

Each one keeps a branch permanently on or permanently off.

### 1.6 Actions that compare instead of assign, so the flag is never set. Confirmed (UP fixes)
| File:line | Action | Effect |
|---|---|---|
| `giovanni/victor.dlg` 51 | `G.Victor_Pissed == 1` | The starting condition at 213 (`G.Victor_Pissed == 1` → 51) never fires. Victor is never "still angry" when you return. |
| `santa monica/mercurio.dlg` 591 | `G.Mercurio_Isaac == 1` | The "Isaac." topic (509, which needs `Mercurio_Isaac == 0`) never goes away. |
| `main characters/regent.dlg` 186 | `G.Regent_Camarilla == 1` | "Camarilla? What's that all about?" repeats. |
| `downtown la/boris.dlg` 174 | `G.Boris_Venus` (a bare read) | "Call off the debt" does not reset the flag. UP: `= 0`. |
| `santa monica/knox.dlg` 750 | `G.Knox_Pissed == 3` | The anger state is not raised to 3. Likely. |
| `santa monica/bertram.dlg` 103 | `G.Bertram_Feud == 1` | Harmless: the flag is set elsewhere. |
| `ch_temple_2`, OnFoundPlayer of `guard_waterwheel1/2/3` (map) | `G.Temple2SencondChanceLost == 1` | The other guards use `= 1`. Being spotted by the waterwheel guards does not cost the "second chance" that `t2botched()` checks. |

### 1.7 Actions that silently fail
- **`santa monica/arthur.dlg` 301**: `pc.SetQuest("Arthur Knox", 5) and pc.MoneyAdd( 100 )`. `SetQuest` returns `None`, so `MoneyAdd` never runs and Arthur's promised $100 is not paid. Quest state 5 has `"AwardMoney" "201"`, which may pay something. Confirmed (UP: `; pc.MoneyAdd(200)`).
- **`generic/doll1.dlg`–`doll4.dlg` 122-125**: the action field is a spreadsheet-escaped cell, `"⏎npc.SetRelationship(""player D_FR 5"")"`, which the original's reader loses (1.3). `D_FR` is fear: the blood doll was meant to be afraid of the Nosferatu from then on (after 121, "Huh? AAH!"), and is not. Confirmed (UP fixes).
- **`giovanni/christopher.dlg` 261**: `pc.GiveItem("item_g_ring_03")`. The item file is `vdata/items/item_g_ring03.txt`; no `item_g_ring_03` exists. Chris's reward ring is likely never given. Likely (UP leaves it).
- **`hollywood/flynn.dlg` 342, 343**: `pc.GiveItem("item_g_guymag")`. No such item (the magazine is `item_g_guy_magazine`). Harmless (UP deletes the call).
- **`downtown la/skelter.dlg` 334**: `pc.SetQuest("Junky",6)`, but Junky defines only states 1-4 (`quests_downtown.txt` ~468-491). The call does nothing (`vampire.dll` `0x1017cc5a`): the journal stays at the state before. Likely (UP adds state 8 and uses it).
- **`giovanni/nadia.dlg` 72, 112, 262, 272**: `gio2_nadiaLeave()` is undefined; `giovanni.py` defines `nadiaLeave()`. NameError, so Nadia does not walk off after she is insulted. Confirmed.
- **`giovanni/luca.dlg` 52, 54**: `Relay_Open_Front_Door()` calls an entity name as a function (NameError). Harmless: line 11 runs `gio1_openFront()`.
- **`giovanni/nadia.dlg` 601, 611, 621** (placeholder "JDA im pissed JDA" lines): `Sequence_pull_lever_Nadia()`, an entity name called as a function. Suspect: the rows look unused.
- **`santa monica/tourette.dlg` 721, 761**: `pc.SetQuest("Tourette",4) & pc.SetQuest("Warehouse",3)`. The action is cut at the `&`, so both calls run on their own. Not a bug.

### 1.8 Broken dialogue structure
- **`chinatown/mandarin.dlg` 292, 293**: the Auto-Links point at rows 301 and 311, which are NPC rows (`#`) **with no text**. The conversation goes to an empty line. Likely (UP changes 292 to `0` and empties 293).
- **`santa monica/arthur.dlg` 1011**: `{	1011	{	(Starting Condition)…` is missing the `}` after the index, so the fields after it shift. Separately, the starting condition at 1009, `G.Arthur_Knox > 1 or G.Arthur_Knox < 4`, is **always true** (`and` was meant). It catches every visit that 1002-1008 miss and shadows 1010 and 1011. Confirmed in the data. The visible effect is small because 1009 leads to the generic hub line 231.
- **`downtown la/skelter.dlg` row 815**: the last field `{		` has no closing `}` before the line ends. The 815/816 starting conditions run together. Suspect: the effect depends on how the engine recovers.
- **Rows with an empty index field**: `wongho.dlg` 35 and 83, `doll1.dlg` 24 and 34, `gargoyle.dlg` 53, each carrying a real PC line. Also `bertram.dlg` file row 946 is labelled `956`, duplicating the real 956. Suspect: rows otherwise match their file position, so the engine may count by position.
- **`main characters/mingxiao.dlg` 503**: "I found out about your little project with the Fu Syndicate..." has an empty link. Moot, because `G.Silver_Know` is never 2 (1.5). UP sets 751.
- **`downtown la/danecopconvo3.dlg` 142** links to 151, which does not exist. The file is not used by any map.

### 1.9 Dialogue files that maps name but that do not exist. Confirmed (data)
- `sp_giovanni_2a` and `sp_giovanni_2b`: `npc_VSabbatGunman` "Bruno" has `dialogname = dlg/Giovanni/Bruno.dlg`, and no `bruno.dlg` ships. Using Bruno gives "Could not load dialog file". Low visibility: he is invincible and in the "meeting" squad.
- `sm_junkyard_1`: "Night Watchman" (`npc_BaseVampAI`, model `models/character/npc/doppleganger/doppleganger.mdl`, which does not ship either) names `Santa Monica/Nightwatchman.dlg` (missing), `usescript NightwatchmenDlg()` (undefined) and weapon `item_w_sw_m64` (no such item). This looks like a leftover test NPC. Suspect: it may be unreachable or invisible.

---

## 2. Python: level scripts and the script calls in maps

### 2.1 Maps calling functions that exist nowhere. Confirmed (NameError when the output fires)
| Map / entity / output | Call | Effect |
|---|---|---|
| `la_chantry_1`, `la_hub_1`, `la_skyline_1`, `sm_pawnshop_1`: `item_m_money_clip "werewolf_reward"` OnPlayerPickup | `werewolfReward()` | Undefined, so taking the reward does nothing but give the money. Harmless: the quest's last state (4, "success") is set by `vamputil.werewolfBloodQuestDone()`, which LaCroix's email "Nicely done..." on the haven's computer runs when it is read (`vdata/hackterminals/haven_pc.txt`; there once the blood has been mailed). Whoever never reads it has the quest open in the journal. |
| `sm_pawnshop_1` `HavenTeleport2` OnChangeLevel | `werewolfBloodHavenExit()` | Undefined. Only `werewolfBloodClinicEnter/Exit/Pickup` exist. |
| `ch_hub_1`, `hw_hub_1`, `la_hub_1`, `sm_hub_1`: `hunter_maker_1/2/3` OnNPCDied | `huntesDead[0] = 1` | Typo for `vamputil.huntersDead`, and all three makers write index `[0]`. Harmless in vanilla because nothing reads the list. UP uses it. |
| `sp_giovanni_2b` `guard_8`, `guard_9`, `npc_maker guard_2` (OnHearPlayer / OnDamaged / OnFoundEnemy) | `gio2_npcCheckNosferatu()`, `gio2_npcAggroAll()`, `gio2_setAlarm()` | Undefined; `giovanni.py` has `checkNosferatu`, `gio2_aggroInside` and `gio1_setAlarm`. These guards never raise the mansion alarm or check for a Nosferatu PC. |
| `sp_giovanni_3` logic_auto OnMapLoad | `changeLevelCheck()` | Undefined in vanilla. UP adds it to `vamputil`. |
| `sp_taxiride` trigger_multiple OnStartTouch | `enterPawnshop()` | Undefined. |
| `sp_tutorial_1` `trig_popup_obfuscate`, `trig_popup_melee`, `trig_popup_rats`, `trig_popup_physicsdisc` | `OnApproachThug1()`, `OnPreMelee()`, `OnPreRats()`, `OnPostPhysics()` | Undefined in `tutorial.py`. These triggers are `StartHidden 1`: hidden, they are not touched, so they never fire unless a script shows them. |
| `usescript` keys: `la_hub_1` igor_buddy_1/2 (`igor_buddy`), `sm_bailbonds_1` Arthur (`KilpatrickDlg()`), `sm_medical_1` Nurse (`heatherDlg()`) | undefined names | They run only when no starting condition matches. That can happen for the Nurse on a first talk (none of `nurse.dlg`'s 7 starting rows is true); it gives a console error and the default line. Low. |

### 2.2 Undefined names inside called script functions. Confirmed (UP fixes the first three)
| Where | Bug | Effect |
|---|---|---|
| `python/hollywood/hollywood.py:180` `onHatterDeath()`, run by `hw_luckystar_1` DHatter OnDeath | `script = CreateEntityNoSpawn("item_g_Hatters_Screenplay", …)` is followed by `__main__.CallEntitySpawn(key)`, and `key` is undefined | The screenplay is created but never spawned. **Killing Hatter (Writer quest state 1) does not drop the screenplay.** UP: `CallEntitySpawn(script)`. |
| `python/chinatown/chinatown.py:508` `npcZhaoHateTong()`, run by `ch_zhaos_1` `zhao_combat_start` OnEndSequence | `haocam2.SetRelationship(...)` (typo for `zhaocam2`) | NameError aborts the rest of the function. `zhaocam2`… `zhaocam6` are never told to hate Tong wave 2 (lines 509-530+), so part of Zhao's crew ignores the second Tong wave. |
| `python/giovanni/giovanni.py:250` `gio2_guestsFlee()`, run by `sp_giovanni_2a` Relay_Boched_Level | `guest = Find("Guest")` then `for guest in guests:` (`guests` undefined; there are no entities named "Guest" in the map either) | When the mansion stealth is botched, the guests do not flee, and `Adam.FleeAndDie()` after the loop never runs. UP: `Finds("PartyGuest")`. |
| `python/tutorial/tutorial.py:470` `OnOpenDoorDisc3()` (via `logic_check_disc3`) | calls the undefined `FailDisc3Nodisc()` | Opening the third discipline door without using the discipline raises NameError instead of giving the failure popup that the disc-2 version has. Low: the door is normally locked. |
| `python/bradbury/bradbury.py:133` `shadowOccupied()` | `shadowList[number] = 1` (should be `G.shadowList`) | Not called by any map. Dead. |
| `python/vamputil.py:65` `NumTimesTalkedTo()` | uses `npc`, which is not visible inside `vamputil` | Not called. Dead. |

### 2.3 G-flag spellings in Python that differ from where the flag is set. Confirmed
| Where | Read | Written | Effect |
|---|---|---|---|
| `python/downtown/downtown.py:345` `UnsetCDC()` | `G.Regent_QuestPestilence > 3` | `G.Regent_Questpestilence = 4` (`regent.dlg` 331) | After finishing the plague for the Tremere Regent (rather than Damsel), the CDC men are never removed from downtown. |
| `python/santamonica/santamonica.py:1439` `chunkGone()` | `G.Chunk_Dementate == 1` | `G.Chunk_Demented` (`santamonica.py:1516`, `chunk.dlg` 231) | After you dement Chunk, his "dementated" sequence is not restored when you re-enter Santa Monica. |
| `python/santamonica/santamonica.py:1014` `lockHaven()` | `G.Regent_Famly == 3` | `G.Regent_Family` (`regent.dlg` 631-661) | Taking the Regent's haven does not lock the Santa Monica haven mailbox. |
| `python/fusyndicate/fusyndicate.py:179` `barabusHaxxor()` | `G.Barabus_Exit != 1` | `G.Barrabus_Exit = 1` (`barabus.dlg` 71) | Barabus's hacking sequence can replay at the server terminal after he has left. Likely. |
| `python/vamputil.py:159` `doll1dlg()` (usescript of the blood dolls) | `G.Doll_Seduce == 1` | `G.Doll1_Seduce` … `Doll4_Seduce` | The "already seduced" opening (line 91) is never used. |

### 2.4 Entity names searched for by scripts that exist in no map the script serves. Likely (each `Find` returns None, and usually raises AttributeError next)
These are case-insensitive misses, checked against every map whose `levelscript` loads the module, with wildcards resolved.

- `chinatown.py:322-336` `badguy_2`, `badguy_4`; `:444` `zhao_eye_7`
- `downtown.py:392` `rat` (only in hw_hub_1 and sp_tutorial_1)
- `gallery.py:30` `camera_switch` (only in the Ventrue tower maps)
- `giovanni.py:183/249` `Guest`; `:355` `zombie_1`; `:362` `Relay_Nadia_to_2b`
- `hollywood.py:244` `hunter_5`
- `malkavian.py:177` `ghouls_pits2_s_1`
- `santamonica.py:944/959` `player_understudy` (only in sp_theatre); `:1278` `victimblooda`; `:1643` `Ocean_House`
- `temple.py`: `guard_east_quarters`, `guard_barracks`, `guard_room2_1*`…`4*`, `temple2_pressure_door`, `Trigger_Botched_Previous_1`, `guard_central`, `guard_waterwheel_downstairs`, `guard_hub`. The temple alarm design is half-wired: `G.tpl1_alarm`, `tpl2_alarm`, `tpl2_pressure1/2` are read but never written, and only `tpl3_alarm` is set by the map.
- `tutorial.py:353/356` `trig_popup_frenzy2`
- `ventrue.py:70/76/78/153/200` `turn_around`, `prince1_trigger`, `prince2_trigger`, `setcombat`, `base_elev_down`
- `warehouse.py:14` `Sabbat1` (only in sp_ninesintro): the map's two are `NPC_Sabbat1` and `NPC_Sabbat2`, so `hateSabbat()` sets nothing, and the Sabbat that `bringOnSabbat()` shows once the bomb is set never turn on the thugs. They are neutral to the player (`player_reaction D_NU 0`): they stand where they were put (see 7). (`:147`'s `Exit_Block` is there: a hidden `func_button`, which it shows.)
- `chunk.dlg` 232 action: `dementation_sequence`

### 2.5 Script files that never run. Info
- `python/oceanhouse/oceanhouse.py` is no map's levelscript. sm_oceanhouse_2 uses `santamonica`, and sm_oceanhouse_1 has none. Its steam, laundry and sprinkler logic is dead.
- `e3.py`, `e32004.py`, `demo.py` and `demolevelscript.py` are demo leftovers; only sp_genesisdevice_1 uses `demo`. Their undefined names and misspelt flags (`Cal_known`, `Cal_permission`, `Cal_quits`, `Trip_Dominated`, …) are left out.
- These maps have **no** `levelscript`: ch_shrekhub, hw_warrens_1/2/3, la_ventruetower_3, sm_oceanhouse_1, sm_shreknet_1, sp_epilogue, sp_soc_2. Their map Python does not need one.
- `python/vamputil.py` uses `SetQuest("Werewolf blood", n)` while the quest title is "Werewolf Blood". This is **not** a bug: titles are matched case-insensitively.
- `python/santamonica/santamonica.py:798` `updateDrugQuest()` sets the nonexistent quest "Trip Drugs". It is never called.

---

### 2.6 The player's yaw tested as -180 to 180. Confirmed (UP keeps the test)
The player's `GetAngles()` yaw is 0 to 360: client.dll's `AdjustYaw` (`0x101025f0`) puts it through anglemod every frame, and the server's `CPlayerMove::FinishMove` (`0x10186c10`) and `SetAngles` (`0x100b2d00`) keep it as sent. `GetAngles` (`0x10197360`) returns it unchanged.

| Where | Test | Effect |
|---|---|---|
| `python/tutorial/tutorial.py:312` `jackflashChopshopDoor()`, run each second by `sp_tutorial_1` `trig_port_chopshop_door` | `int(FindPlayer().GetAngles()[1]) in range(-135, 45)` | Meant as "facing away from Jack" (south-west round to east). Only 0 to 44 can match, so walking straight away from him (about 322) never flashes him to `teleport_1`. The map covers for it: `trig_popup_jump`, inside, triggers `logic_jackflash_chopshop_door` with `popup_8`. |

`jackflashChopshopOffice()` (`range(45, 135)`) is in range and works.

## 3. Maps: entity I/O sent to names that do not exist

Method: for every output (`target,input,…`), the target was checked case-insensitively against the map's targetnames, classnames, `!`-names, `world`, wildcards, maker `NPCTargetname`s and every `SetName("…")` in the scripts. The result is **810 sends to missing targets**, 301 distinct (map, target) pairs once the known `sp_observatory_2` set and the copied street-light prefab are taken out. The street-light relays in la_hub_1 send ~72 times to `streetlight_*` lights that the map lacks. Most are invisible leftovers (renamed patrols, cover nodes, a removed elevator in the Ventrue tower, teleports in the unused `sm_hub_2`). The ones a player could notice:

| Map | Sender → missing target (input) | What is lost |
|---|---|---|
| sm_oceanhouse_2 | `trigger_ghostlaughwalkway` → `sound_bar_convo`, `sound_bar_laugh`, `sound_ghostlaughwalkway` (PlaySound); `trigger_knockwalkway` → `sound_knocking_walkway` | Haunted-house scare sounds on the walkway are silent. |
| sm_oceanhouse_2 | `hallvase4` Break, `sconce_charge_test` Break, `stair_plug_r`, `ethereal_flame_03/04-light` SetPattern/Kill, `chandelier_light_to_kill`, `cagelight_basement_1` Skin, `logic_dumbwaiter` Trigger | Several poltergeist effects do nothing. |
| hw_netcafe_1 | `razor_hit` OnBeginSequence → `sound_razordies` (PlaySound) | No sound when Razor is killed. |
| la_bradbury_2 | `doorbreak7a`, `doorbreak8aaa`, `doorbreak12aa` (PlaySound); `f2_impact_1a`, `f2_convert_1a`, … ; unhides of `f1_h_feed_vessel_2`, `f2_m_ghoul_6`, `f2_m_ghoul_9`, `f2_m_protean_1`, `f2_r_ghoul_1/3`, `f4_h_feed_vessel_1/3`, … | Some door-bash sounds and impacts are missing, and some scripted ghouls and feeding vessels never appear. |
| sp_tutorial_1 | `sSabbat_howl_4` → `sound_howl`; `logic_gunfire` → `sound_combat_4`; `logic_raid_2` → `explosion`, `logic_sheriff`; `logic_raid` → `logic_sabbat_outside`; `cam_focus_1/3`, `cam_track_1` | Missing howl and gunfire sounds and raid-cutscene cues. |
| la_ventruetower_2 | `bomb_guy_upstairs` → `thug_7` (StartPlayerDialogRemote) | The upstairs bomb-guy remote dialogue never starts. |
| la_ventruetower_1b | `repel_2c` → `repel_3c` (its next script) | The last script of the commando on the third rope is named `repel_3`, as the first's is, so it is not his next. |
| sm_hub_1 | `chunk_dominated` OnEndSequence → `chunkaa` (StartPlayerDialog); logic_auto → `jenny_cries` (BeginSequence); `Knox` OnDialogEnd → `knox_shield` | Chunk's post-domination line, Jenny's crying sequence and Knox's shield do not happen. |
| sp_giovanni_2a / 2b | `prop_doorknob` OnSkillAttemptBegin → `guard1`, `guard7` (StartPlayerDialog) | Lock-picking in front of guards does not trigger their challenge dialogue. |
| ch_temple_3 | `guard_patrol_north` OnFoundEnemy → `guard_room_hidden` (ScriptUnhide) | Alarm reinforcements never appear. |
| ch_dragon_1 | `kiki_rescue` (logic_pythoncheck) OnTrue → `kiki` (ScriptUnhide); logic_auto → `blooddoll_sit_male`, `wongho_sit` | Kiki is never shown at the Red Dragon after her rescue (she exists only in ch_lotus_1). Suspect. |
| la_hospital_1 | `trigger_once` → `pisha_eat_guy_scene` (Start/Cancel), `pisha_eat_guy_done` → `pisha_eat_guy_corpse_loop` | Pisha's feeding scene is missing. |
| sm_junkyard_1 | `real_killer_trigger` → `killer_double`; `bitey_to_car`, `duke_to_stack`, `spike_to_front` (StartSchedule) | Junkyard dog scripted moves and the killer double do nothing. |
| la_dane_1 | hacking terminal OnTrigger0/1/2 → `relay_camera_stern/midship/bow`; `relay_start_persuaded_Dirty_Cop` → `relay_print_manifest` | The security-camera options on the Dane's computer do nothing. Persuading the dirty cop does not fire a "print manifest" relay. Suspect: the manifest may come from elsewhere. |
| hw_cemetery_1 | `romero` OnDamaged → `fake_romero` (Hide/Unhide); landmark → `door_button` | |
| sm_warehouse_1 | `coward_soundevent`, `ambientcrickets` ×10 (PlaySound/StopSound); `forky_*`; `unhide_back_guards`, `unhide_n_office_thug`, `unhide_row1`, `unhide_trig_combat_main` (×17 Triggers) | Several guard-unhide relays and ambient sounds are dead. |
| sp_soc_2 | 9× `sentry*` OnFoundEnemy → `ip_blind_monk_cower` (Enable) | |

**Effects left out.** Confirmed (UP fixes):
- `sp_tutorial_1`, the alley fight (`logic_alley_scene`, the cutscene after the raid): `sabbat_redshirt_5` aims his `item_w_mac_10` at the player while `sound_mac10` plays its bursts ("Cut Sabbat Burst.wav", 0 to 7 s and 9.1 to 9.6 s) and `trig_player_shot` hurts the player, but **no muzzle flash** shows. A gun's flash in a cutscene is map content. The raid does it so: `timer_muzzle_flash` turns on the `env_particle` `muzzle_flash` (`particles/MuzzleFlash_emitter.txt`) on the ornament `mac10_2`'s `flash` bone. The alley has no such particle or timer. Its cinematic (`jack_VS_sabbat.mdl`, `entire_scene`) carries no animation events, and `sSabbat_shoot_player`, a scripted sequence whose post-idle `submachinegun_attack` would fire the gun, is triggered by nothing. Footage of the original shows no flash there either. The Unofficial Patch adds an ornament `mac10_1` on him with `muzzle_flash_2` and `_3` (`MuzzleFlash_emitter_a`/`_b`), pulsed by `timer_muzzle_flash_3` for the first 2 s and by `timer_muzzle_flash_2` from the scene's `OnTrigger1` to `OnTrigger2`, and removes the gun at 11 s (`RemoveMac10()`, `mac10_1,Kill`).

**Triggers never shown.** Confirmed (UP fixes):
- `sm_oceanhouse_2`, the boiler room: `trigger_steamevent` (StartHidden, StartDisabled) sets off `logic_steamy`, the `env_steam` `steamgout` gushing at the player. The breaker (`BreakerBox`) only has `Boiler_Poltergiest_Relay_ON` send it `Enable`; nothing sends `ScriptUnhide`. A hidden trigger is not solid (`CBaseEntity::ScriptHide`, `vampire.dll` `0x100a8710`, sets `SOLID_NONE`), so it never fires and the steam never comes. The Unofficial Patch's breaker also sends `trigger_steamevent,ScriptUnhide`, and its trigger does not start disabled. The rivets' steam (`Boiler_Steam1`, `2`, turned on by `RivetC`'s and `RivetF`'s `OnFling`) is unaffected.

**Malformed outputs.** Confirmed, all harmless:
- `hw_sinbin_1` `Chastity_go_hostile-trigger`: `OnStartTouchX = "note:,This trigger also enabled via python,…"`, a comment written as an output.
- `sp_soc_2` `monk_upstairs_conversation`: `OnDamaged = ",TweakParam,vision 540,0,-1,,"` has an input but no target.
- Target with no input: `la_confession_1` `dancer_female` OnDamaged → `dancer_female` (self, empty input); `sm_oceanhouse_2` `pendant` → `Return_Teleport_Trigger` (empty input, only its Python runs); `sp_soc_1` `boulder` → `boulder` (empty input).
- `linked_door` naming no door (Confirmed, data): `sm_hub_1` and `sm_hub_2` `apartment_door_left` (Mercurio's) → `func_door_rotating`, a classname, where `apartment_door_right` was meant; also `hw_jewelry_1` `andrei_doora`/`andrei_doorb` → `doorb`/`doora`, `la_bradbury_2` `doubledoor2b` → `doubledoor2 a`, `la_ventruetower_1b` → `first_floor_e`/`_f`, `la_ventruetower_3` `ballroomelev1` → `ballroomelev2`. The original looks the key up by targetname only (`FindEntityByName`, `vampire.dll` `0x100ef9ce`), so these doors open alone. (OpenBL once sent it as an I/O target, which also matches classnames: Mercurio's door opened every rotating door in the hub, the gallery's and Shreknet's level changes with them.)

---

### 3.1 Triggers both hidden and disabled that are only unhidden. Confirmed (by the code of `vampire.dll`)

`ScriptHide` (`0x100a8710`) keeps an entity's solid flags and `ScriptUnhide` (`0x100a8990`) gives them back. A trigger with `StartDisabled` has no trigger flag to give back, so it stays off until it gets `Enable`. These never do, and never fire. Not seen in the original running:

| Map | Trigger | What is lost |
|---|---|---|
| sp_endsequences_a | `force_dialog_prince` | LaCroix does not start the last talk himself; the player has to speak to him. |
| sm_hub_1 | `west_`, `east_` and `north_manhole_pursuit_trigger` (two of each) | The cop who comes in at the manhole one flees to (`pursuit_cop_west` and the others). |
| sm_oceanhouse_2 | `BoilRoom_Sound_Triggers` (three) | The boiler room's sounds `sound_bp_1` to `sound_bp_3`. |
| sm_oceanhouse_2 | `trigger_dumbwaiter_1` | The dumbwaiter's ride to floor 2. |

## 4. vdata

### 4.1 Unterminated strings in KeyValues files. Confirmed (data), effect Likely
An odd number of `"` makes the KeyValues reader pair the rest of the block wrongly.
- **`vdata/items/item_g_bach_journal.txt:13`, `item_g_warr_clipboard.txt:13`, `item_g_warr_ledger_1.txt:13`, `item_g_warr_ledger_2.txt:13`**: the multi-line `"description"` is never closed (109 quote characters in each file). Everything after it is misread as keys: `bucket`, `item_type "powerup"`, `SoundData` and the inventory icons in `SpriteData`. UP closes each string; its counts are 110-116.
- **`vdata/system/stats.txt:86`**: `"Clamping		"1"` lacks the closing quote. The rest of table `Subpool_Attribute_Primary_Secondary_Tertiary` (`"0" "2"`, `"1" "1"`, `"2" "0"`) is paired as whitespace keys. Suspect effect on the character-creation point pools.
- **`vdata/system/rules.txt:297`**: `Hand_Damping"		"500"` lacks the opening quote. The physics-grab damping key is misread. Suspect effect.
- **`vdata/items/item_w_rem_m_700_bach.txt:297`**: `"width"		100"` lacks the opening quote, so the `ammo2`/`zoom`/`crosshair` sprite blocks of Bach's rifle are garbled. Harmless: it is the NPC's weapon.
- **Sound schemes**, `"Filename"	"environmental/seafront/buoy.wav` with no closing quote: `sm_pier_1.txt:249`, `sm_hub_tunnel_pier.txt:248`, `elizabethdane_interior.txt:22`, `elizabethdane_exterior.txt:22`, `beachhouse_dennis_talk_temp.txt:24`. The file name swallows the newline and the next key, so that buoy sound never plays and the block's settings shift. Used by sm_pier_1 and sm_hub_1 (and the Dane schemes if used).

### 4.2 Items. Confirmed unless noted
- `item_g_animaltrainingbook.txt:50`: the icon is `"hud/Inventory_Images/General_Items/AnimalTrainingBook "`, with a **trailing space**, so the unselected inventory icon is missing. The `.vmt` exists without the space.
- `item_g_locket.txt:43,54` and `item_g_pulltoy.txt:36,47`: icons point to `hud/Inventory_Images/locket…` and `PullToy…`. The files are under `…/General_Items/`. Both items are unused in maps, scripts and vendors, so this is low.
- `item_g_jumbles_flyer.txt:7-8`: `models/items/Flyer/info/flyer.mdl` and `…/ground/flyer.mdl` do not exist. Low: the item is not placed or given anywhere.
- `item_a_hvy_leather.txt:7`: playermodel `models/armor3.mdl` does not exist, and the viewmodel is HL2's `v_pistol.mdl`. Suspect: armour has no world pickup.
- `item_w_throwing_star.txt:5` (`v_throwing_star.mdl`) and `item_w_sledgehammer.txt:7` (`v_bushhook.mdl`): the view models are missing. These are cut weapons. The throwing star's `playermodel`, `wieldmodel_f`/`_m`, `infomodel` and `projectile_model` (lines 6-9, 39) all name `models/weapons/throwing_star/ground/g_throwing_star` without `.mdl`, and no such folder ships; the unused `models/weapons/projectile/star_proj.mdl` does. Its description jokes that it was never finished. How the original's model loading takes a name without `.mdl` was not read. OpenBL, building the cut star, puts `star_proj.mdl` in their place and gives it the star's material for its missing `oldchrome` ([melee.md](scripting/melee.md#throwing-stars)).
- `item_w_remington_m_700.txt:11`: infomodel `models/weapons/rifle_rem700//info/i_rifle_rem700.mdl` has a doubled slash, while the single-slash path exists. Suspect: it depends on whether the file system collapses `//`.
- `item_w_flamethrower.txt:95-99` has a second `KickPitchMin/Max`, `KickYawMax` and `KickTime` in the same Activation block (`-10/-10/-3/0.02`, then `0.0`). `item_w_rem_m_700_bach.txt:108-109` and `227-228` have `BaseLethality 25` → `5` and `SkillRequirement 6` → `5`. Which value wins depends on the reader. Suspect.
- `item_w_crossbow*.txt`, `item_w_mingxiao_spit.txt` and `item_w_tzimisce2_head.txt` have `impact_snd_group ""` and then `"bullet"`.
- `item_w_remington_m_700.txt`, `item_w_rem_m_700_bach.txt`, `item_w_steyr_aug.txt`: the zoom block's `zoom_in` and `zoom_out` sounds are `PLACEHOLDER/weapons/zoom_in.wav` and `zoom_out.wav`, which do not exist, so zooming is silent. `sound/weapons/ranged/zoom.wav` exists and nothing names it. Confirmed.
- `item_w_uzi.txt`: the Toggle_Primary_Mode block's sound back to mode 1 is named `"to-mode1"`, with a hyphen. The toggle asks for `to_mode1` (`vampire.dll` `0x10239270`, sound type 3), so switching the Uzi back to its first mode is silent; `to_mode2` plays. Confirmed.

### 4.3 Vendors and item tables
- `vdata/system/vendors.txt` 180, 300, 408, 508, 614, 791, 985: seven vendors list `item_w_rocketlauncher`, which does not exist (MinStage 100). Low: nothing would be shown.
- `vdata/system/items.txt` 973, 977, 1056-1286 (11×) name `item_g_electronic_lockpick`, `item_w_wallet`, `item_a_flak_jacket` and `item_a_riot_gear`; none of them exists. Suspect: tables that are probably unused.

### 4.4 Quests and experience
- `quests_santamonica.txt:271` Lily state 7 ("You have retrieved Lily's belongings"): `"AwardXP" "401"` is a number, not an `experience_table` key. The matching key `Thinned01 | Retrieved Lily's belongings | 101` exists and nothing uses it (the quest's other states use `Thinned02`-`Thinned04`). The XP for getting Lily's belongings is lost. Likely.
- `quests_hollywood.txt:674` (Barabus 3, `"Success"`) and `quests_santamonica.txt:796` (Slashterpiece 5, `"Failure"`) are capitalised; the file's own comment says they must be lower case. Suspect: the comparison may be case-insensitive.
- Junky state 6: see 1.7.
- **The Glaze's quests (`ch_glaze_1`)**:
  - **Johnny's state 2 goes to the wrong quest.** `chinatown/johnny.dlg` 191 and `chinatown/mandarin.dlg` 41 ("Dispose of Johnny…") run `pc.SetQuest("Mandarin",2)`, though `quests_chinatown.txt` marks Dragon's Tail (`Johnny`) state 2 as "Mandarin 41". So Come into My Parlor appears early at "You have survived the Mandarin's experiments", with its `Mandarin01` award, and Dragon's Tail never reaches state 2. Confirmed (UP sets `"Johnny",2`).
  - **Johnny's death moves only a quest already begun.** `SetJohnnyQuest()` (`chinatown.py`, run by Johnny's `OnDeath`) sets Dragon's Tail to 3 only when `pc.GetQuestState("Johnny") > 0`, which only Zhao's line 21 sets. Without Zhao, killing Johnny shows nothing. It then awards `Johnny02` ("Stealth Killed Johnny") when `G.Johnny_ShotPlayer` is 0. That flag is set nowhere, so the stealth award comes with any kill, on top of the quest's `Johnny01`. Confirmed (UP keeps the quest test and drops the `Johnny02` award).
  - **The Mandarin's hostile ending.** After Johnny's death the Mandarin opens on 51. Only 61, reached through "Who are you?", begins Come into My Parlor (`G.Mandarin_Fu = 1`). The route 53 → 73 → 81 can instead end on 83, "I'm coming for you. . .", which sets only `G.Mandarin_Fu = 2` and no quest. The journal then has no entry for the Fu Syndicate until its own scripts set state 2 or 3. Likely intended (UP empties 81's action and 83, so every route goes through 61).
  - OpenBL runs all three as vanilla does. Test: "Glaze integration: Johnny's death ends Dragon's Tail, the Mandarin's talk after it begins his quest" (`tests/test_dialogue.cpp`).

---

## 5. Sounds

### 5.1 Sound-scheme files that maps name but that do not exist. Confirmed (that ambience is missing)
- `ch_dragon_1` → `sound/Schemes/bar_sounds.txt`
- `ch_ramen_1` → `sound/Schemes/ramen.txt`
- `hw_hub_1` `sound_cenertery` → `sound/schemes/Cemetery.txt`
- `hw_hub_1` `sound_jewlery` → `sound/schemes/AbramsJewlry.txt`
- `la_ventruetower_1` `sounds` → `sound/Schemes/Empire_Penthouse.txt`

### 5.2 Files named in sound schemes that maps use but that do not exist. Confirmed (data), effect: silent
79 missing entries in all, about 60 of them in schemes a map uses. Typical causes are a wrong suffix or folder:

- `\Environmental\Sewers\pipe Rattle alt 01.wav` in 20 sewer and warrens schemes. Only `pipe rattle.wav` and `pipe rattle stress.wav` ship.
- `waves_5.wav` in beachhouse, sm_pier_1, sm_hub_tunnel_pier and sp_soc_1; `waves_1-4` and `6-9` ship.
- `Distant_Giggle1-4.wav` (lotusblossom); `Sniffle1 distant` / `Sneeze4 distant` / `Clearthroat4 distant` (netcafe); `distant_car_door_alt.wav` (la_hub_1, la_ventrue_gauntlet_roof_1).
- `Whispers\Moaning\Woman_moan alt.wav` and `Child_moan_alt2/3`, `Child_cry alt` (both oceanhouse_interior schemes); `Whispers\Distrust\Hemlock alt.wav` and `Moon alt.wav` (sp_tutorial_city).
- `Glass Break.wav` (la_crackhouse_1, la_malkavian_4_fire; `glass breaking.wav` ships); `Fire_Roaring2.wav` (`fire_roaring.wav` ships); `clinic main bg4.wav` (bg, bg2 ship); `Steamburt3.wav`, `steam4.wav` under the wrong folder (sm_warehouse).
- `sp_giovanni_2a.txt:12` `sound\Environmental\Interior\Room_Small.wav`, with a spurious `sound\` prefix (the file exists without it).
- Music: `music/Santa_Monica/Santa_Monica_Theme.mp3` (sm_pier_1, sm_streets; there is no `music/santa_monica/` folder at all), `music/Creepy_Ambience.mp3` (gp_giovanni_3; only `creepy_ambience1-3.mp3` ship), `Music\Stems\Vampire Extra Music Stem6.mp3` (hw_metalhead_1).

### 5.3 Sounds that maps' entities name but that do not exist. Confirmed (data)
172 entries: 89 `ambient_generic`s (55 files) and, in the first and third groups below, 83 of buttons and lifts. The largest groups:

- `environmental/electronic/button_beep.wav` ×70, all but 4 on `func_button`s (`unlocked_sound`, `sounds`): la_ventruetower_1b ×24, ch_temple_2 ×10, hw_sinbin_1 ×6, …
- `Environmental/Fire/Fire_Roaring2.wav` ×13
- `environmental/machines/elevator_stop.wav` ×8 and `elevator_operate.wav` ×5 (`func_elevator`s and one `func_movelinear`)
- `Environmental/Sewers/water dribbling alt 02.wav` ×8
- The whole `Music/Stems/Mid_Short cutscene*.mp3` set (hw_609_1, hw_ash_sewer_1, hw_cemetery_1 `music_zombietheam`/`music_botch`, hw_warrens_1/3, la_bradbury_3, sm_oceanhouse_2 tension and basement music). No `music/stems` folder ships.
- `music/Hollywood/Hollywood_Theme.wav`, `Vesuvius_Track.wav` (hw_hub_1, sm_beachhouse_1), `music/confession_music_1.wav`.
- sm_oceanhouse_2 ghost effects (`Distant_Laughter1/7/9`, `squeaky_wood door_open/close`, `heavy_iron_gate_close`, `Ambient_High_Heels3 distant`, `White_Noise2`).
- `sp_soc_4` `bach_shot_sound` / `bach_reload_sound` (`Weapons/Ranged/Sniper_Rifle/…`).
- `ch_cloud_1` `sound_laugh` `Character/dlg/Chinatown/Mr.Ox/line311_col_E.wav`.
- Tutorial thug barks `Young_Thug/Riled_1`, `Sabbat_Thug/Riled_1/2`.
- `sm_hub_1` `asylum_sounds` → `Chiasm - Isolated.mp3`, and the pier arcade ambience.

### 5.4 `scripts/game_sounds_surfaceproperties.txt`
16 `wave` entries name HL2 files that do not ship: `ambient/areas/d1_town/wood_creak1-6.wav`, `impact/physics/flesh/heavy/hit_hard1.wav`, `impact/physics/metal/hit_hard1.wav`, `impact/physics/glass/bottle/hit_hard1.wav`, and others. Those surface impacts are silent. Confirmed (data).

### 5.5 The lockpick's sounds. Confirmed (data), effect: picking a lock is silent
`vdata/items/item_g_lockpick.txt` names `weapons/lockpicks/attempt.wav`, `success.wav` and `botch.wav`. No `sound/weapons/lockpicks/` folder ships; the lockpick's sounds are under `sound/items/lockpicks/` (`attempt.wav`, `success.wav`, `botch.wav`, `pick_loop.wav` and others).

## 6. Models and particle effects referenced by maps
- `hw_warrens_3` prop_ragdoll (entity #289): `models/character/npc/common/corpse/security_guard/sg_head.mdl` does not exist, so an error model or nothing is shown. Likely.
- `sm_junkyard_1` "Night Watchman": `models/character/npc/doppleganger/doppleganger.mdl` (see 1.9).
- `la_bradbury_3`: the unnamed `env_particle` on `male_corpse`, the body hung over the boss arena (attach type 2, bone `Bone07`, on from the start), names `particles/Blood_entrails_emitter.txt`, which does not ship. So nothing comes from the corpse. OpenBL logs the effect as missing and draws nothing. Confirmed (data). UP (adds `particles/blood_entrails_emitter.txt`).
- `expressions/creation1_full.vfe`: the first Tzimisce creation's expressions (`normal`, `angry`, `scream`, `dead`, on its model's flex keys of those names) ship under that name. `vampire.dll` looks for a model's own set as `expressions/<model>_expressions.vfe` (`ReloadExpressionsForMyModel`, `0x10106c40`), here `creation1_full_expressions.vfe`, so the set is never loaded. The faces its AI pulls at each change of state (`OnStateChange`, `0x103ba2c0`) are not found and are skipped, so its face never changes ([tzimisce.md](scripting/tzimisce.md#its-face)). Confirmed (data). Not changed by UP. OpenBL plays it as the original does.

## 7. Maps: leftovers in the geometry and the lighting
- `sm_warehouse_1`: a 64-unit cube of `a_basetexture` (a detail brush of the world: x 2688 to 2752, y -448 to -384, z -320 to -256) hangs 64 units over the tracks of the east yard, by the door `chrisdr1`. `NPC_Sabbat2`, whose death opens that door, is placed 16 units over the cube's top, so when it is shown after the bomb is set it drops onto the cube and stands 128 units above the ground, neutral and still (2.4). Confirmed (data). OpenBL shows it as the data has it.
- `hw_warrens_2`: a floor is left in `a_basetexture`, the level designers' grey grid, where its neighbours have a texture. Confirmed (data; the Unofficial Patch leaves it). OpenBL shows it as the data has it.
- `sm_warehouse_1`: the directional lightmaps of its 56 bump-lit faces (the station platform's planks and the boxcars' corrugated sides) are wild in one or two of their three directions: thousands of times the flat lightmap's light (the first on all those looked at, the third on most; the second is mostly sound). The original's lightmaps are scaled to the flat one as they are made, so the surfaces are as bright as they should be and only the relief of their bump maps is lit from the wrong sides ([RENDERING.md](RENDERING.md#bump-mapped-lightmaps)). Confirmed (data). OpenBL scales them the same way.

---

## Counts

| Area | Confirmed / Likely | Suspect |
|---|---|---|
| Dialogue: conditions (1.2, 1.3, 1.6) | 55 rows across 16 entries (1.1 is not a bug) | 1 |
| Dialogue: flag spellings (1.4) | 12 | 1 |
| Dialogue: flags never set (1.5) | none | ~25 flags |
| Dialogue: actions, structure, missing files (1.7-1.9) | 13 | 5 |
| Python and map → script (2.1-2.3) | 19 | 3 |
| Script `Find` names absent (2.4) | ~35 names | |
| Map I/O to missing targets (3) | 810 sends / 301 pairs; ~20 player-visible groups listed | |
| vdata (4) | 14 | 6 |
| Sound (5) | 5 schemes + ~60 used scheme files + 172 in maps' entities (89 `ambient_generic`) + 16 game sounds | |
| Triggers never enabled (3.1) | 11 triggers on 3 maps | |
| Models and particle effects (6) | 3 | |
| Map geometry and lighting (7) | 2 | |
