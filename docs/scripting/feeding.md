# Feeding

Holding the feed key (`+feed`, F in `default.cfg`) on someone in front of the player drinks their blood. Code: `openbl/sim/feeding.hpp` (the rules), `openbl/game/feed_animation.hpp` (the embrace). Tests: `tests/test_feeding.cpp`. Read from `vampire.dll`: `CBasePlayer::Replenish` (`0x10168320`), `LookForGrappleVictim` (`0x101690b0`), `AttemptFeed` (`0x10168910`), `StartGrappleAttack` (`0x10328df0`) and `CBaseCombatCharacter`'s `CanBeFedUponBy`, `ResistsFeeding`, `FeedBegin`, `Feed`, `DecBloodPool` and `GrappleSoundCmd` (`0x103395f0`–`0x1033b400`).

## Who can be fed on

The feed key looks for a victim with a box 8 units each way swept from the player's eyes to a point 32 units ahead and 32 below along the view: what it hits, if it is a character. (If it hits nothing the original then searches a cone, `rat_feed_arc` 90° and `rat_feed_radius` 120 units, for rats; OpenBL has no rat feeding yet.) So the player feeds standing against the victim.

A victim must be alive, have blood left, and its template's `General` must not set `NoBiting` (66 templates do). The original also refuses an NPC flagged `NOT_FEEDABLE` by its AI schedules, and one already in a grapple. Then, each with its infobar message and sound:

- the player's blood is full: `Feed_Failed_Sated`;
- the player's template has `Is_BlueBlood` (the Ventrue) and the victim's does not: `Feed_Failed_Not_Blueblood`;
- the victim's template has `Has_Badblood`: `Feed_Failed_BadBlood`.

Where in the original these three are checked is not read; OpenBL checks them in this order before the roll.

## Resisting

`ResistsFeeding`: a victim resists only while it fights the player ("Suppressing feed resist since NPC is not in combat with the player"), and never with the template's `FastFood` or the trait effect `Fx_No_Resist_Feeding`. Out of a fight feeding always works. The original also lets the player feed without a roll on a victim mesmerized, disoriented, lost or cowering (four AI schedules; OpenBL's NPCs have none of them yet).

A resisting victim rolls its Hacking feat (Wits + Computer; the original's log calls it "hacking is used for NPC feed resistance") at difficulty 6. The player feeds if their `Close_Combat_Brawl` feat (Brawl + Strength, not rolled) is more than the roll's successes less its ones; otherwise `Feed_Attempt_Failed`.

## Drinking

`FeedBegin` starts a clock: the first pulse comes after (the victim's blood + 1) × 0.15 + 0.3 seconds, and each pulse after the last one's interval less 0.15 s, down to 0.3 s, so feeding speeds up as it goes. Each pulse:

- the player gains a point of blood (not past `BloodPool_Max`) and heals `VampFeedingHeal_Info`'s `BloodToHealthRatio`, 10 health a point;
- the victim loses a point (`DecBloodPool`), and its damage rises to at least Max_Health × the share of its blood drained (its blood when full being its template's); with no blood left it dies.

With the trait effect `Fx_Feed_Bonus_Opp_Gender` (a clan's) and a victim of the other sex, the first pulse gives that many points more. The original's bonus goes through a roll (`0x1000a9d9`) and also has `Fx_Feed_Bonus_Tramps` for victims a template marks; OpenBL adds the trait's value and leaves tramps out.

Feeding goes on while the key is held, the victim lives and has blood. The original also calls the AI's hearing (`PLAYER_AGGRESSIVE_FEED` in `sound_volume_table.txt`) on each pulse; OpenBL's NPCs do not listen yet. Taking hold is a criminal act of level 1 and each pulse a criminal 3 and supernatural 2: onlookers flee, and a feed seen in a safearea is a Masquerade violation ([reactions.md](reactions.md)).

## Sounds

`GrappleSoundCmd`: `Interface/heartbeat_loop.wav` loops while the player feeds, heard everywhere; the player's `Feed_On_Start`, `Feed_On_Loop` and `Feed_On_End` (`character/male` or `character/female`) and the victim's `Fed_Upon_Start`, `Fed_Upon_Loop` and `Fed_Upon_End` from its voice folder ([AUDIO.md](../AUDIO.md#effects)).

## The embrace

`StartGrappleAttack` turns the player to face the victim. The player is behind it when the two face within 90 degrees of each other, else in front; `CheckAndTranslateGrapplePosition` tries that side first and the other if the models lack its animations. Each plays its side of the grapple activities: `ACT_FEEDING_<phase>_ATTACKER_<TALL|SHORT>VICTIM_<FRONT|BACK>` for the player and `ACT_FEEDING_<phase>_VICTIM_<TALL|SHORT>ATTACKER_<FRONT|BACK>` for the victim, a man being the tall one and a woman the short one (`GetGrappleSize`).

Both are put on one origin: the victim's, less the `Bip01` offset of its first frame turned to the player's facing, so the victim's body stays where it stood; the victim faces the player's way from behind and the other way in front.

The phases change as the sequence playing ends (`vampire.dll`'s grapple update, `0x101655b0`; activity ids `ACT_FEEDING_ENGAGE` 0xf5b, `_ATTACK_RELEASE` 0xf6d, `_IDLE` 0xf64, `_BITE` 0xf76, `_FEED_LOOP` 0xf7f, `_FEED_RELEASE` 0xf88, `_RELEASE` 0xf91, `_RELEASE_PC_FLYBACK` 0xf9a):

- the grab (`ENGAGE`, or `IDLE`) ends in the `BITE` if the player still feeds, else in a plain `RELEASE`;
- the bite, and each round of the `FEED_LOOP`, lead to the loop again while the player feeds and the victim can be fed on, else to `FEED_RELEASE`. So letting go finishes the loop's round (about 2 s) before the release.

Either release becomes `RELEASE_PC_FLYBACK` (the player thrown back) when a check on the player (virtual `+0x6a8`) holds; what it tests is not read, and OpenBL never plays it. `ATTACK_RELEASE` is not reached from feeding. A victim drained to death plays no release of its own: it falls limp where it was held (OpenBL's ragdoll) as the player's release begins.

`client.dll`'s camera (`0x100fe7f0`, which also runs the seduction and death cameras) follows its `camfeed_` ConVars, *t* seconds after the feeding began (times a rate the client keeps at 1):

- yaw: the view's yaw when it began + `camfeed_yaw` (50) × *t*, circling the pair;
- pitch (Source's, down positive): `camfeed_pitch` (80) × (1 − `camfeed_pitch_pow1` (2) ^ (`camfeed_pitch_pow2` (−0.35) × *t*)), held to `camfeed_pitch_max` (60): level at first, looking down more and more;
- roll: `camfeed_roll` (0);
- where: the player's eyes, moved along that view by `camfeed_forward_base` (−50) × *t* ^ `camfeed_forward_pow` (0.5), so it draws back from the eyes while it turns and rises.

`camfeed_pitch_min` (0) and `camfeed_yaw_end` (2) are registered but never read. The camera eases in from the view and back out after over half a second, as the client's views blend: a fraction moving 2 a second, smoothstepped ((3 − 2f)f²), the camera's offset from the eyes eased in its angles (the yaw the short way) and its length (`0x100fe600`). Nothing traces it: the original's feeding camera goes through walls, and OpenBL's does too. A camera inside a wall is in no cluster and would see the whole map (all drawn, slowly); OpenBL draws then what the player's eyes see. The body is drawn as in third person for the embrace, and the view goes back to what it was after it.
