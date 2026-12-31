# Sound and music plan (2026-12-30; all built by 2026-12-31)

What could make the game sound better than it does today ([AUDIO.md](AUDIO.md)) without making it sound like another game. All of it OpenBL's own.

## Rules

- **The score stays Rik Schaffer's.** No new music, no replaced tracks, no filter over all of it. The slow, dirty, half-ambient sound is the recordings' own; the work is in when, how loud and from where they are heard.
- **The game's own library first.** It ships more than most maps use. Outside recordings only if the owner agrees, with their licence.
- **Dread by taking away.** Silence, distance and a sound with no visible cause; no orchestral swells, no jump-scare stings.
- Each item is an option or part of one, with recordings of both ways to compare, and the original's way always left.

## What was measured

From the Steam install's files, and from two recordings off the screen (`--record-audio`). LUFS is a file's loudness by ITU-R BS.1770; dB is a recording's average level (RMS):

1. **The mix hits its ceiling.** In `la_hub_1` one submachine gun over the combat music clips 1.2 to 1.9% of the frames, a rough crackle. OpenBL plays at twice the original's levels and cuts off what is over, as the original does at its own.
2. **Combat music jumps.** In the same recording the calm street is at −25.5 dB and the combat track alone, the gun silent, at about −16.7. The files differ too: *Mission Impossible* −15.4 LUFS and its combat track −8.4; *Crypts* −15.9 and −9.8; *Dangerous Places* −20.5 and −18.1.
3. **Changes ignore the beat, and the calm track starts over.** The combat track starts from its beginning with the fight, faded up usually over 2 s, on whatever beat the calm one is at. It fades out on a clock, 15 s after the last blow, and the calm track, stopped once it was silent, begins again from its first bar after every fight, so its opening is heard far more than the rest. The original does the same.
4. **The tracks keep strict time.** *Dangerous Places* and its combat track are both at 150 beats a minute, *Santa Monica Theme* at 75, *Mission Impossible* at 120 and its combat track at 130, `default_combat` and *Crypts*' at 138. So changes can fall on a bar. The ambient pieces have no beat to find.
5. **Loops hiccup.** Nearly every MP3 track starts with 45 to 70 ms of silence, most of it padding from the encoder, heard as a gap each time a track that does not fade out comes round.
6. **Some places lost their music.** Schemes name files that were not shipped, so nothing plays, in the original too: `sm_pier_1` and `sm_hub_2` (`santa_monica_theme.mp3`), `hw_metalhead_1` (`vampire extra music stem6.mp3`), `sp_giovanni_3` (`creepy_ambience.mp3`, though a `creepy_ambience.wav` lies one folder deeper). Background loops are lost the same way at both hospitals, the cemetery, `la_malkavian_4`'s fire, and `sp_giovanni_2a` and `2b`, where the path only has `sound/` too many.
7. **Some places are nearly mute.** Of 82 maps whose scheme starts with them, 28 have one random sound or none: the temples, the museum, the Empire Hotel, the Skyline, the Ventrue tower, most of the Giovanni mansion, Grout's mansion. Some of these have sounds placed by hand as well (67 in the museum); the temples' second and fourth parts and the Giovanni crypts have next to nothing.

## Items

Sizes: S a few hours' round, M a round of its own, L several.

**A1. A mix with headroom (S). Built: [Balanced Mix](AUDIO.md#balanced-mix).** A limiter that looks a few milliseconds ahead in place of the cut at full scale, so gunfire stays hard and stops crackling. Then the combat tracks brought nearer their calm partners, by measured loudness as the voices already are, still clearly louder. *Risk:* a limiter set too hard pumps; it must do nothing in a quiet scene.

**A2. The lost music and backgrounds (S). Built: [Restored Sounds](AUDIO.md#restored-sounds).** Three of the lost backgrounds turned out to be shipped under other names. Each missing file of point 6 gets the nearest one that did ship: *Santa Monica Theme 2* at the pier and the beach hub, the deeper `creepy_ambience.wav` in the Giovanni crypt, and so on, by a short list. A mod or patch that brings the file or its own scheme comes first. *Risk:* taste, place by place: somebody may like the pier with only the surf.

**A3. Music that moves with the fight (M). Built: [Music on the Beat](AUDIO.md#music-on-the-beat).** The combat track starts on the calm track's next beat where it has one, at once where it has none. It lasts while someone still hunts the player, and leaves at the end of a bar. The calm track takes up where it was, not from its first bar. Loops without the padding. *Risk:* waiting for a bar delays the warning; never more than about half a second. The scripts' outputs (`OnCombatMusicStart` and the rest) must fire when they do now.

**A4. Rooms that are never quite silent (M). Built: [Small Sounds](AUDIO.md#small-sounds).** For the maps of point 7, small sounds from the game's own library, chosen by the place: old wood and pipes in Grout's mansion, stone and draughts in the crypts, far lifts and ventilation in the towers. Rare, faint, never the same twice in pitch, level and place, and rarer the longer the player stands still. Dead Space's *creepy ambi patch* is the model. *Risk:* too much of it turns to a haunted-house ride; and a sound that seems to be an enemy misleads someone sneaking, so no footsteps, voices or doors.

**A5. Being hunted, and the Beast (M). Built: [Hunted Music](AUDIO.md#hunted-music) and [Hungry Hearts](AUDIO.md#hungry-hearts).** Something between calm and combat, made of what is there. While someone searches for the player, the calm track loses its highs and drops back, and the game's `lowrumble.wav` comes up under it. And with the blood pool nearly empty, the hearts of the living close by are heard, faintly, from where they stand (`heartbeat_loop.wav`, now only for feeding): a vampire's own heart is still, so the beat is always someone else's. *Risk:* the hearts tell the player where people are, a small gameplay difference, agreed on and listed in [GAMEPLAY_DIFFERENCES.md](GAMEPLAY_DIFFERENCES.md#feeding-and-frenzy).

**A6. Sound that comes through the door (L). Built, part of [Distance Effects](AUDIO.md#round-walls), from the maps' own space rather than the area portals.** Today a wall makes a sound quieter and duller, but it still comes straight through the wall. It should come from the open doorway, louder as the door swings open, and round a corner from the corner: Thief had this in 1998 with a second, simple map of rooms, and Wwise's rooms and portals are the same idea. The maps' area portals (518) and doors (1,300) are a start for such a map, not all of it. It would matter most for clubs, guards talking in the next room, and the sewers. *Risk:* the largest item; some clubs already have a recording made to sound shut in, which must not be muffled twice. What NPCs hear stays as it is.

**A7. Stone, tile and tunnels (M). Built, part of [Room Reverb](AUDIO.md#room-reverb), its level left as it was.** Room Reverb gives every room one smooth tail. Add the first few echoes off the nearest walls, which tell the ear a room's size, and let the highs die sooner than the lows by what the walls are made of: a long dark tail in the Giovanni crypts, the church and the temples, a short hard one in tiled rooms. *First:* its present level was worked out and never judged by ear; the owner listens before anything is added.

## Left out

- **New music, or layers made by splitting the score:** the separate instruments were never shipped, and splitting them by machine leaves artefacts. The files under `music/stems` are short finished pieces, not layers.
- **Crackle, tape hiss or a cassette filter over the music:** it is a 90s sound, but the score has its own dirt already.
- **Recorded churches (convolution):** York Minster's echo may be used with credit (CC BY 4.0), but it costs more than A7 and is one cathedral in a game with few. Worth another look if A7 falls short.
- **Loud sounds that hide quiet ones (HDR audio, Battlefield):** made for battlefields; A1 does what is needed here.
- **Rays traced for sound, and heads measured for headphones:** much work over what walls, rooms and Headphones do now.

## Order proposed

1. **A1 and A2 together:** small, measured faults, heard at once.
2. **A3**, what changes every fight.
3. **A4**, then **A5**, the mood.
4. **A7**, after the owner has listened to the reverb as it is.
5. **A6** last, by its size, though it may be the finest of them.

No costs are given: none of this had been built then.

## Not checked

- The recordings were of two maps, with no NPC shooting back; the warehouse one never clipped.
- The tempi come from a program, not an ear: the regular ones agree with the tracks' lengths, the ambient ones are not given.
- Nothing here was judged by ear, nor A1 to A7 as built: they were measured in recordings.

## Sources

Read, or a summary of the page read:

- pc2000s, *Thief: The Dark Project Aesthetics*, quoting Eric Brosius on ambience and music becoming one thing: <https://pc2000s.substack.com/p/thief-the-dark-project-aesthetics>
- Tom Leonard, *Postmortem: Thief: The Dark Project* (the room database): <https://www.gamedeveloper.com/design/postmortem-i-thief-the-dark-project-i->
- *Dead Space Sound Design*, interview with Don Veca (fear emitters, the creepy ambi patch): <http://www.originalsoundversion.com/dead-space-sound-design-in-space-no-one-can-hear-interns-scream-they-are-dead-interview/>
- *Tone Glow 230: Akira Yamaoka* (noise and silence in Silent Hill): <https://toneglow.substack.com/p/tone-glow-230-akira-yamaoka>
- A doctoral thesis's chapter on dynamic music (where crossfades fail, placing changes on strong beats): <https://etheses.whiterose.ac.uk/id/eprint/27365/1/Chapters/Chapter%203/Chapter%203.html>
- *How Video Game Music Adapts*: <https://starchild.music/blog/how-video-game-music-adapts>
- DICE, *Automatic Audio in Frostbite*, GDC 2008 (HDR audio): <https://media.gdcvault.com/gdc08/slides/S6159i1.pdf>

To read before the item they are for (known from search results only):

- A1: Giannoulis, Massberg and Reiss, *Digital Dynamic Range Compressor Design*, 2012: <https://aes.org/publications/elibrary-page/?id=16354>
- A5: *The sound of Alien: Isolation* (music led by how hidden and how threatened the player is): <https://audiomediainternational.com/the-sound-of-alien-isolation/>
- A6: *Rooms and Portals with Wwise Spatial Audio*: <https://blog.audiokinetic.com/rooms-and-portals-with-wwise-spatial-audio/>
- A7: Jot, *Efficient models for reverberation and distance rendering*: <https://freeverb3-vst.sourceforge.io/doc/10.1.1.48.8176.pdf>; York Minster's recording: <https://www.openair.hosted.york.ac.uk/?page_id=797>
