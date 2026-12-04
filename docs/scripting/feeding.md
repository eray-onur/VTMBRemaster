# Feeding

Pressing the feed key (`+feed`, F in `default.cfg`) on someone in front of the player drinks their blood until it is pressed again ([the feed key](#the-feed-key)). Code: `openbl/sim/feeding.hpp` (the rules), `openbl/game/feed_animation.hpp` (the embrace). Tests: `tests/test_feeding.cpp`. Read from `vampire.dll`: `CBasePlayer::Replenish` (`0x10168320`), `LookForGrappleVictim` (`0x101690b0`), `AttemptFeed` (`0x10168910`), `StartGrappleAttack` (`0x10328df0`) and `CBaseCombatCharacter`'s `CanBeFedUponBy`, `ResistsFeeding`, `FeedBegin`, `Feed`, `DecBloodPool` and `GrappleSoundCmd` (`0x103395f0`–`0x1033b400`).

## Who can be fed on

The feed key looks for a victim with a box 8 units each way swept from the player's eyes to a point 32 units ahead and 32 below along the view: what it hits, if it is a character. So the player feeds standing against the victim. If it hits nothing, `LookForGrappleVictim` searches a cone for a rat (`RatFilter`: `Classify()` 13, OpenBL's `npc_VRat`): `rat_feed_radius` 120 units and `rat_feed_arc` 90°, 45° each side of the view's yaw; OpenBL takes the nearest the eyes can see ([Rats](#rats)).

A victim must be alive, have blood left, and its template's `General` must not set `NoBiting` (66 templates do). The original also refuses an NPC flagged `NOT_FEEDABLE` by its AI schedules, and one already in a grapple; OpenBL also refuses while the player vomits. Nothing else refuses a feed: a Ventrue feeds on anyone and bad blood is drunk like any, what they cost coming as the feed ends ([after the feed](#after-the-feed)); `vampire.dll` never shows `Feed_Failed_Not_Blueblood` (no call passes its type, 16). A full pool refuses nothing either: `AttemptFeed` reads the player's blood and its maximum (`0x10168a24`) and lets them be, and `vampire.dll` never shows `Feed_Failed_Sated` (no call passes its type, 18). The player feeds on, the victim losing its blood, the player's staying full. (Only the blood packs ask whether the pool is full: `IsBloodPoolFull`, `0x10338950`.)

## Resisting

`ResistsFeeding`: a victim resists only while it fights the player ("Suppressing feed resist since NPC is not in combat with the player"), and never with the template's `FastFood` or the trait effect `Fx_No_Resist_Feeding`. Out of a fight feeding always works. The original also lets the player feed without a roll on a victim mesmerized, disoriented, lost or cowering (four AI schedules): OpenBL skips it for one cowering (`NpcReactions::State::Cowering`); mesmerized, disoriented and lost wait for the disciplines that cause them.

A resisting victim rolls its Hacking feat (Wits + Computer; the original's log calls it "hacking is used for NPC feed resistance") at difficulty 6. The player feeds if their `Close_Combat_Brawl` feat (Brawl + Strength, not rolled) is more than the roll's successes less its ones; otherwise `Feed_Attempt_Failed`.

## Drinking

`FeedBegin` starts a clock: the first pulse comes after (the victim's blood + 1) × 0.15 + 0.3 seconds, and each pulse after the last one's interval less 0.15 s, down to 0.3 s, so feeding speeds up as it goes. Each pulse:

- the player gains a point of blood (`IncBloodPool`, not past the stat's `Max`, 15: `BloodPool_Max`, 10, is only the blood a character starts with) and heals `VampFeedingHeal_Info`'s `BloodToHealthRatio`, 10 health a point;
- the victim loses a point (`DecBloodPool`), and its damage rises to at least Max_Health × the share of its blood drained (its blood when full being its template's); with no blood left it dies, a kill by the player's hand: a criminal act of 4, and an innocent's costs Humanity ([reactions.md](reactions.md#humanity)).

**The histories' bonus.** `FeedBegin` works out a bonus for the first pulse: `CVTraitEffectList_t::Effect_ModInfo` (`0x1000a9d9`) sums the player's trait effects on `BloodPool` of the "Damage N" kind (whole numbers, not the disciplines' "Damage 135%"; `Character::damage_mod`), two gated by character flags (a 22-entry table at `0x10619ec8`, `strings_internal.txt`'s `Name13` on, set by trait effects of the same name): `Fx_Feed_Bonus_Opp_Gender` wants a victim of the other sex, `Fx_Feed_Bonus_Tramps` one whose template's General has `Tramp` (the bums and hookers of `npctemplate008.txt`), or there is no bonus. A positive bonus is added to the first pulse; a negative one is a penalty, each pulse's point skipped until it is paid, and it is held to the victim's blood (bonus + blood ≥ 1), so a victim always gives at least a point. In `traiteffects000.txt` only histories carry these: `History (Lowborn)` has the tramps gate over "Damage 2", `History (Blunt Fangs)` "Damage −2", and `History (Perv)` and `History (Slut)` the sex gate over no "Damage" at all (their `BloodPool +2` is plain blood), so the original's gate guards nothing; OpenBL gives those two the point the gate implies. Histories are cut from the shipped game ([characters.md](characters.md#costs)), so no player gets any of it unless a script adds the effect; `sim::feed_bonus` has it ready.

Feeding goes on while the victim lives and has blood, until the player lets go ([the feed key](#the-feed-key)). The original also calls the AI's hearing (`PLAYER_AGGRESSIVE_FEED` in `sound_volume_table.txt`) on each pulse; OpenBL's NPCs do not listen yet. Taking hold is a criminal act of level 1 and each pulse a criminal 3 and supernatural 2: onlookers flee, and a feed seen in a safearea is a Masquerade violation ([reactions.md](reactions.md)).

## The feed key

The feed key is a toggle. While it is down and the player is in no grapple, a feed is tried on whoever is in front, every frame (`CBasePlayer`'s post-frame, `0x101728f0`: `m_nButtons & IN_FEED`, 0x400000, calls `Replenish`); so holding it before the victim is in reach takes them as soon as they are. Once fed, the feed goes on by itself (`m_bFeeding`, `+0x14a8`; nothing reads the key's release). The player lets go by pressing the key again, or attack, jump or a movement key: any button of 0x400f9b newly pressed (`m_afButtonPressed`), which with `default.cfg`'s binds is F, the left button or Enter, Space, W, A, S, D, the arrow keys and `,` and `.`; but not within the first second (`0x10169960`: the time since the feed began must be at least 1.0). The victim running dry or dying ends it too (below). *OpenBL's:* a feed refused (a victim that resists, or one that cannot be fed on) is not tried again while the key stays down, where the original's refused grab (`ACT_FEEDING_ENGAGE_FAILURE`) plays out before the next try; OpenBL has no arrow-key or `,`/`.` binds.

## Rats

A rat found by the cone is fed on as grapple type 6 (`Replenish`: `Classify()` 13 picks it; 0 is a person): the same `AttemptFeed` (a rat never resists), `FeedBegin` and pulses. The `Rat` template (`npctemplate005.txt`, under `Scurrying`) has one point of blood and one of health, so a rat gives one pulse, 0.6 s in, and dies. Two clan flags change that (`Feed`, `0x1033a5a3`): with `FX_Increased_Rat_Feed` (`Clan (Nosferatu)`) a pulse from a rat gives three points, and a penalty is forgotten; with `Fx_Cannot_Rat_Feed` (`Clan (Ventrue)`) the pulses give nothing at all: the rat is taken and drained for nothing, its pulses counted as drunk, and as the feed ends `Feed_Failed_Cannot_Rat_Feed` says so ([after the feed](#after-the-feed); no sound shipped). The embrace plays `ACT_RAT_FEED_ENGAGE`, `_LOOP` (while the player feeds) and `_RELEASE`, no bite and no fly-back, attacker and victim sides as for people, and the player's `Feed_On_Animal_Start`, `_Loop` and `_End` sounds. The clan groups come with the character ([characters.md](characters.md)); the rats in the shipped maps come from `npc_maker`s (`NPCType` `npc_VRat`).

## After the feed

As a feed ends (let go, or the victim drained: `FeedEnd`, `CBasePlayer`'s virtual `0x5f0`, `0x10169660`; code: `Player::stop_feeding`), what the blood cost (test: "bad blood is drunk, then vomited; a Ventrue drinks a commoner" in `tests/test_feeding.cpp`). The feed counts the points it gave (`+0x14a0`: each pulse's point the pool took, `IncBloodPool` refusing past its cap; a rat's under `Fx_Cannot_Rat_Feed` counted all the same):

- A Ventrue (the player's template `Is_Blueblood`, `FeedsOnBlueBloodsOnly`, `0x10339cd0`) who fed on a commoner (no `Is_Blueblood`): of a `Tramp` (the bums and hookers of `npctemplate008.txt`), one time in two (`RandomInt(0, 100) < 50`) `Feed_Failed_Was_Lowborn`, and the blood drunk is vomited; of anyone else, nothing, and nothing further is asked. A Ventrue feeds on ordinary citizens without harm.
- Else, bad blood (the template's `Has_Badblood`, "makes the feeder vomit": the `Zombie`s, the `Plague-Bum`, a crack house junkie): `Feed_Failed_BadBlood`, and the blood drunk is vomited.
- Else, a rat under `Fx_Cannot_Rat_Feed`: `Feed_Failed_Cannot_Rat_Feed`.

**Vomiting** (`SetAnimation(12)`; the player's activities by `0x10164040`): `ACT_VOMIT_INTO` (`vomit_into`, 2.2 s), then `ACT_VOMIT_IDLE` (`vomit_idle`, 2.8 s) looping, each loop losing two points (one when one is left) until the feed's are gone, and one loop more, unless the trait effect `Thaumaturgy_Purge` holds; then `ACT_VOMIT_GETOUT` (`vomit_getout`, 2 s). The sequences' events throw `VomitBlood_Emitter`. The player's body models have them, but for the Gangrel's and the Nosferatu's, which then lose the blood at once (OpenBL's). Code: `Player::vomiting`, its progress in `Player::feed_tick`; the viewer plays the sequences on the body, the player standing still, seen from behind while it lasts (OpenBL's: the original's camera then was not read). Another feed waits until it is over.

## Blood packs

Blood packs (`item_type` `bloodpack`: `item_g_bloodpack`, `item_g_bluebloodpack`) are drunk from the inventory's `Use` ([UI.md](../UI.md#inventory)) as their `PrimaryAttack` drinks them (`CBloodPack`, `0x103fc060`; `CBlueBloodPack`, `0x103fc4e0`; code: `sim::drink_blood_pack`; test: "Blood packs" in `tests/test_feeding.cpp`): not while the pool is full (`IsBloodPoolFull`: `BloodPool` at its `Max`, 15) and the player unhurt (no `Health` damage); else the item's `bloodpoints_restored` points (3) one by one, each a point of blood (`IncBloodPool`) healing `BloodToHealthRatio` (10), stopping once the pool is full; the pack is used up whatever is left of it. A Ventrue drinking the plain pack has its points counted as a feed's are (`+0x14a0`), but what follows from that was not traced; OpenBL counts nothing for packs.

## Sounds

`GrappleSoundCmd`: `Interface/heartbeat_loop.wav` loops while the player feeds, heard everywhere; the player's `Feed_On_Start`, `Feed_On_Loop` and `Feed_On_End` (`character/male` or `character/female`; `Feed_On_Animal_` for a rat) and the victim's `Fed_Upon_Start`, `Fed_Upon_Loop` and `Fed_Upon_End` from its voice folder ([AUDIO.md](../AUDIO.md#effects)).

## The embrace

`StartGrappleAttack` turns the player to face the victim. The player is behind it when the two face within 90 degrees of each other, else in front; `CheckAndTranslateGrapplePosition` tries that side first and the other if the models lack its animations. Each plays its side of the grapple activities: `ACT_FEEDING_<phase>_ATTACKER_<TALL|SHORT>VICTIM_<FRONT|BACK>` for the player and `ACT_FEEDING_<phase>_VICTIM_<TALL|SHORT>ATTACKER_<FRONT|BACK>` for the victim, a man being the tall one and a woman the short one (`GetGrappleSize`).

Both are put on one origin: the victim's, less the `Bip01` offset of its first frame turned to the player's facing, so the victim's body stays where it stood; the victim faces the player's way from behind and the other way in front.

The phases change as the sequence playing ends (`vampire.dll`'s grapple update, `0x101655b0`; activity ids `ACT_FEEDING_ENGAGE` 0xf5b, `_ATTACK_RELEASE` 0xf6d, `_IDLE` 0xf64, `_BITE` 0xf76, `_FEED_LOOP` 0xf7f, `_FEED_RELEASE` 0xf88, `_RELEASE` 0xf91, `_RELEASE_PC_FLYBACK` 0xf9a):

- the grab (`ENGAGE`, or `IDLE`) ends in the `BITE` if the player still feeds, else in a plain `RELEASE`;
- the bite, and each round of the `FEED_LOOP`, lead to the loop again while the player feeds and the victim can be fed on, else to `FEED_RELEASE`. So letting go finishes the loop's round (about 2 s) before the release.

Either release becomes `RELEASE_PC_FLYBACK`, the victim throwing the player off, when `CBasePlayer`'s virtual `+0x6a8` (`0x10165790`, given the grapple partner) holds: a hull the victim's size (its collision bounds; OpenBL's NPC hull), swept from where the victim stands to 100 units straight behind it (against its facing), ignoring the player, hits something or starts in something. With its back near a wall the victim cannot stumble back, so it shoves the player away instead (`sim::thrown_back`). The attacker's fly-back sequence moves the body in its bones, not its root: when it ends OpenBL puts the player's feet where the body landed, the last frame's `Bip01` offset from the first turned to the facing, if nothing is in the way. `ATTACK_RELEASE` is not reached from feeding. A victim drained to death plays no release of its own: it falls limp where it was held (OpenBL's ragdoll) as the player's release begins.

`client.dll`'s camera (`0x100fe7f0`, which also runs the seduction and death cameras) follows its `camfeed_` ConVars, *t* seconds after the feeding began (times a rate the client keeps at 1):

- yaw: the view's yaw when it began + `camfeed_yaw` (50) × *t*, circling the pair;
- pitch (Source's, down positive): `camfeed_pitch` (80) × (1 − `camfeed_pitch_pow1` (2) ^ (`camfeed_pitch_pow2` (−0.35) × *t*)), held to `camfeed_pitch_max` (60): level at first, looking down more and more;
- roll: `camfeed_roll` (0);
- where: the player's eyes, moved along that view by `camfeed_forward_base` (−50) × *t* ^ `camfeed_forward_pow` (0.5), so it draws back from the eyes while it turns and rises.

`camfeed_pitch_min` (0) and `camfeed_yaw_end` (2) are registered but never read. The camera eases in from the view and back out after over half a second, as the client's views blend: a fraction moving 2 a second, smoothstepped ((3 − 2f)f²), the camera's offset from the eyes eased in its angles (the yaw the short way) and its length (`0x100fe600`). Nothing traces it: the original's feeding camera goes through walls, and OpenBL's does too. A camera inside a wall is in no cluster and would see the whole map (all drawn, slowly); OpenBL draws then what the player's eyes see. The body is drawn as in third person for the embrace, and the view goes back to what it was after it.
