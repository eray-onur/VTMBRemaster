# NPC voices

What NPCs say on their own: idle lines, floats near the player, and the barks of their fights and frights. Pain, death and feeding lines are elsewhere ([damage.md](damage.md), [feeding.md](feeding.md)); lines from dialogue files are the conversation's. Read from `vampire.dll`; addresses are its.

## How a line plays

Every voice slot (`CAI_BaseNPCTroika`'s vtable from `0x7a0`) looks its name up in the Character scheme (`vdata/system/sndscheme_char.txt`) and plays it with `CVSoundScheme::Play` (`0x101f5950`):

- **The channel:** the voice channel (`CHAN_VOICE`), so a new line cuts the one the NPC was saying. Volume 1, pitch 100, 66 dB (attenuation 1.25). A float is 80 dB from an NPC with a dialogue; the werewolf's pain and exertion are heard everywhere.
- **The folder:** the table by the NPC's kind (`female`, `male`, `monster`, `animal`), then its map key `soundgroup`, else its stat template's `SoundGroup`; the nearest folder up that has the file.
- **The file:** `<name>.wav`, or `<name>_<n>.wav` with n from 1 to the sound's `MaxRange` (3 unless the scheme says otherwise; Float's is 12).

## Idle lines

Each think (`CAI_BaseNPC::GatherConditions`, `0x1026ec30`), an NPC in the Idle or Alert state, not gagged (spawnflag 2), not talking, not held by a power, may say something (`ShouldPlayIdleSound`, `0x1027a420`):

- **A float first** (`ShouldFloat`, `0x10294070`, and `0x1027a530`): the player within 50 units (`Float_Sound_Info`) and not in a conversation, the NPC's `floatfreq` neither 0 nor 8, 5 s since its last float, and one chance in `floatfreq` + 1. That think it says nothing else. About 90 map NPCs set a `floatfreq`; no map or script fires the input `PlayFloat`.
- **Else one time in a thousand**, `Idle_Calm`: `Comfort` instead under Presence's calm (`D_CALM`), `Upset` while being comforted (`SCHED_TROIKA_COMFORT`, then one think in 21).
- **The think** (`CalcNextNormalThink`, `0x10290b60`) comes every 0.1 s while the NPC is in the player's sight; else, by its distance from them, every 0.1 to 3 s from 2,048 units on (up to 0.3 s more at 3), three times that (6 at most) in their PVS but out of sight, ten times (16 at most) out of it. So an idle NPC in sight says a line about every 100 s.

## Barks

- **Surprised:** an idle NPC with a new enemy, one time in five (`SelectIdealState`, `0x102ad928`).
- **Target_Acquired:** 0.2 s after it faces its new enemy (`SCHED_TROIKA_START_COMBAT`), cutting the surprise short.
- **Target_Lost:** its enemy forgotten (`ChooseEnemy`'s `COND_LOST_ENEMY`), one time in four.
- **Target_Reacquired:** an enemy that had eluded it seen again (`UpdateEnemyMemory`); not while a power holds it.
- **Target_Suspect** and **Suspect_Giveup:** when it investigates and gives up ([reactions.md](reactions.md)).
- **Flee:** once a flight begun at a crime or a supernatural act (the `INITIAL_FLEE` flag).
- **Fear_Start:** in a fight, fearing its enemy and struck by it; and catching fire.
- **Scream_Death:** one think in a hundred while frenzied by Dementation (Berserk, Bedlam).
- **Activities:** the scheme's sounds with an `Activity` play as the activity starts and stop as it changes: `Fear_Loop` cowering, `PanicRun_Loop`, crying, snoring, `Comfort`...

The zombies' idle and float are their own ([zombies.md](zombies.md)); the bosses say none.

## OpenBL

`sim::play_character_sound` (variants to `MaxRange`, on the voice channel through `World::say`, 66 dB; `World::character_sounds` reads the scheme); `game::NpcVoices` runs the idle lines, floats and barks at the original's rates, the barks from `game::NpcCombat::take_cues` and `game::NpcReactions::take_cues`. The console says `voice: NAME: idle_calm` and the like. Tests: `tests/test_npc_voices.cpp`.

*OpenBL's:*
- the Idle state is an NPC that is idle, at an interesting place, patrolling or following; the Alert state's idle lines are left out;
- "in sight" is in the player's PVS with a clear line from their eyes to its head.

*Not built yet:* Comfort and Upset, Scream_Death, Fear_Start on catching fire, the activities' sounds.

## The original's slips

1. **`floatfreq` 8 turns floats off** (`cmp eax, 8` at `0x1027a547`), yet 49 of the hubs' NPC makers and the pier's cops set 8; and a frequency of X gives one chance in X + 1, not the "1 time in X" `rules_tables.txt` says. Kept.
2. **Idle_Agitated cannot play:** the idle gate allows only Idle and Alert, and neither state has the flag that picks it. Only the zombies, whose gate has no state test, say it.
3. **One stray numbered file silences a whole table's plain ones:** the number of variants is counted over all the folders of a table, so a `_2` anywhere makes every pick numbered: no male NPC's `fear_start.wav`, `laugh_insane_*.wav` or `scream_start.wav` ever plays, and `Surprised` is silent for every man but the Asian and Mercurio. And the count is one past the last number, so a pick can fall on a file that does not exist. OpenBL plays the folder's own: not copied.
4. **MaxRange 3** keeps most folders' fourth to fifteenth lines silent. Kept (it is the scheme's).
5. **Dead slots:** `Target_Acquired`'s slot, `Exert_Light`, `Riled` and `Target_GiveUp` have no caller (their files never play); one slot looks up the name `???` and plays nothing; another is a copy of `Target_Reacquired` that nothing calls; `Alarmed_Loop`, `Animal_Kened` and `Warning_Loop` are never called.
6. **The female player's override folders** (`Female_PC_Override`) are supported, but none ship.
7. **Misnamed files never load:** `suprised_*`, `target_aqquired`, `target_give_up`, `maddness_*`, names with spaces. One map sets `soundgroup "Unqiue/nurse"`, and nine entities name `Young_Thug/Tong`, a folder that does not exist.
