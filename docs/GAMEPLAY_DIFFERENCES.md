# Where OpenBL plays differently from the original

OpenBL follows the original game. This page lists the places where it plays differently **on purpose**: rules of its own, slips it corrects, and small changes to controls, characters and the camera. Each line says what the original does, what OpenBL does, and where to read more.

It is about how the game plays. Elsewhere:
- how the game looks and sounds: the options of the Remaster page ([UI.md](UI.md#options)), [RENDERING.md](RENDERING.md), [AUDIO.md](AUDIO.md);
- all the original's slips, with what became of each: [ORIGINAL_ISSUES.md](ORIGINAL_ISSUES.md);
- what OpenBL has not built yet: [ROADMAP.md](ROADMAP.md) and [unbuilt_classes.md](scripting/unbuilt_classes.md);
- rules only proposed: [ALTERNATIVE_SCALING.md](ALTERNATIVE_SCALING.md).

The other pages mark the same things as *OpenBL's*. A new difference in how the game plays gets a line here as well.

**Alternative Balancing** marks a rule that this option of the Gameplay page turns off ([UI.md](UI.md#alternative-balancing)): new differences in how the game plays go under it from 2026-12-31 on.

**Agreed** marks a rule the project's owner has asked for or approved: do not change it to match the original.

## Fighting

| What | In the original | In OpenBL | More |
|---|---|---|---|
| **Headshots** (agreed) | A shot in the head does what a shot in the body does, but for zombies (10 times) | The player's shots in the head do 2 times the damage to people, 1.5 to vampires and other supernaturals, 1.25 to bosses. A shotgun's pellets count one by one. Nobody has headshots on the player | [melee.md](scripting/melee.md#headshots) |
| **Range** (agreed) | A bullet does the same damage at any distance | The damage of seven handguns and submachine guns falls to half over a distance of each gun's own, for NPCs' guns too | [melee.md](scripting/melee.md#range) |
| **Staking** (agreed) | Nothing of the kind, though six weapons are marked as able to | A crossbow's bolt or a heavy blow of a blade may go through the heart of a vampire with less than a quarter of their health: by chance, better with skill and for a bolt in the chest, worse against Stamina. They stand frozen for 10 s. One melee blow kills them, or the player can feed on them; any other hit wakes them. No bosses and nobody one can talk to; nobody stakes the player | [melee.md](scripting/melee.md#staking) |
| **Blocking** (agreed) | The dice decide whether the guard is up or down: it only lets a good roll count, and a blow blocked only just still does its damage. The tip's bonus of the Dexterity is given by nothing | A raised guard adds the Dexterity to the defence. Raised a quarter of a second or less before the blow, it always blocks, and the attacker staggers and is open for 1.5 s; bosses do not stagger. What it blocks does no damage. A blow that gets through it does half its damage and neither throws nor knocks back. The giants' blows always get through | [melee.md](scripting/melee.md#a-guard-worth-raising) |
| **Throwing people about** (agreed) | Every blow made to throw throws an NPC | It throws by a chance: the weapon's `knockback_chance`, and the attacker's Strength against the victim's Stamina. Otherwise the victim staggers. Nobody is thrown by a blow twice within 5 s | [melee.md](scripting/melee.md#a-throw-is-won) |
| **The player thrown** (agreed) | A heavy blow only staggers the player; only a blast lifts them | A heavy blow that wins its throw knocks the player off their feet: the tumble, the fall and the getting up | [melee.md](scripting/melee.md#reactions) |
| Thrown by an explosion | The player goes straight away from the blast, so one at the height of their middle or over it slides them along the floor or presses them into it | The player always goes up off the ground, and plays the tumble and the landing | [damage.md](scripting/damage.md#thrown-by-a-blast) |
| **The damage filter** (agreed) | A template's damage filter (0.90 for many) lessens blows and shots only | It lessens explosions, falls and everything else that rolls dice too, but not disciplines | [damage.md](scripting/damage.md#the-damage-filter) |
| **Attacks find their target** (agreed) | A melee attack faces exactly where the view looks | It turns to an enemy about there, or on the side a strafe key points to, and steps a little further to one just out of reach. It can still miss, and the camera stays the player's | [melee.md](scripting/melee.md#attacks-that-find-their-target) |
| **The weight of a blow** (agreed) | Light and heavy blows land alike | The player's swing and whoever is struck stop for a few hundredths of a second and the camera jolts, most for heavy weapons, a combo's last blow and a block on time | [melee.md](scripting/melee.md#the-weight-of-a-blow) |
| **Thrown things** (agreed) | Hurt nobody, but for a few heavy props the maps mark | Do up to 40 damage by weight and speed, make people stagger, and the heaviest can knock them down. They can dodge or guard, and count it as an attack | [loose_things.md](scripting/loose_things.md#throws-that-hurt) |
| **Carried things as shields** (agreed) | Whatever is carried, however small, stops every shot that meets it, for ever | In a fight a thing big enough is held before the chest and stops shots until it is used up, by its weight and material; blasts do half. Heavy blows knock it away, the player cannot run with 10 kg or more, and gunmen go round it | [loose_things.md](scripting/loose_things.md#shields) |
| **Shoving things at people** (agreed) | Does nothing, and a melee blow hardly moves a crate | In a fight a crate run into, or sent flying by a melee blow, hurts the enemies it meets, at half of what a throw does. What NPCs kick at the player does the same. Pushing itself is unchanged | [loose_things.md](scripting/loose_things.md#shoving) |
| **Furniture as cover** (agreed) | Gunmen hide only where the maps mark a place | They also crouch behind a loose crate or the like of 40 kg or more and fire over it, until it is moved or broken. So can the player, with Y, and push one into place first | [loose_things.md](scripting/loose_things.md#furniture-as-cover) |
| **The noise things make** (agreed) | Whatever the player drops or throws is heard 500 units off, through walls, however softly it lands | Only what lands hard. The rest is heard 250 or 100 units off, and not through walls | [loose_things.md](scripting/loose_things.md#noise) |
| Knocked over by a thrown body | Throws anybody it meets | Not those who may never be knocked back, such as the tutorial's Jack | [melee.md](scripting/melee.md#knocked-over) |
| Clicks in a combo | A click that comes too early is lost | It is kept for a quarter of a second and taken as soon as it can be | [melee.md](scripting/melee.md#combos) |
| Crossbow bolts | Vanish where they hit | Stay in what they hit for a while; a burning one lights what is around it | [melee.md](scripting/melee.md#stuck-projectiles) |
| Spent shells | Almost none in first person; the player's in third person; none from others' guns | From everyone's guns, in both views (looks and sounds only) | [models.md](formats/models.md#shells-and-clips) |
| Throwing stars | Never finished, and given by nothing | Work, if a mod or the console gives them | [melee.md](scripting/melee.md#throwing-stars) |
| Holding the trigger while drawing a gun | The shot can come before the gun is up | The gun is drawn first | [melee.md](scripting/melee.md#the-draw) |
| The flamethrower | A link of fire and a round every frame, so the faster the computer the sooner it is empty; where it meets stone or a prop nothing is seen | 30 rounds and 50 links a second at any frame rate. Flames flare wherever the stream meets something, and it lights its surroundings (the last two looks only) | [melee.md](scripting/melee.md#the-flamethrower) |
| After the claws or the war form | The heaviest thing carried may come to hand | What was held before comes back | [melee.md](scripting/melee.md#claws) |
| Obfuscate's stealth blow | At levels 1 and 2, and just after it has run out, the blow does no damage (a slip) | An ordinary blow's damage | [perception.md](scripting/perception.md#obfuscate) |
| **Talking from Obfuscate** (agreed; Alternative Balancing) | Nobody it hides the player from answers. Below level 5 the use key breaks it and the next press talks; at 5 it holds | One press talks, and a conversation breaks it at every level | [perception.md](scripting/perception.md#obfuscate) |
| The warning of a frightening face | Goes on while Obfuscate hides the player | Is gone while it does | [reactions.md](scripting/reactions.md#a-monstrous-visage) |

## Bosses

| Who | In the original | In OpenBL | More |
|---|---|---|---|
| The werewolf | Nothing hurts it; only the observatory's doors kill it | Every damage counts against its 80 health, but for that of what it smashes itself and of doors that close on it, and it can be killed in a fight. The map takes that as it takes the crush, and leaves the doors and their lever working | [werewolf.md](scripting/werewolf.md#it-can-be-killed) |
| Zygaena | The fish he throws bump the player and do no harm; he steps back after most of his blows | They hurt and knock back; he keeps at the player | [zygaena.md](scripting/zygaena.md#openbls) |
| The Gargoyle | A man's skull flies out of the stone as he bursts; he can be hurt on while he dies; an enemy in mid-jump may already count as out of his reach; his smash at the balcony hardly harms it, though his walking up to it may break it | No skull; nothing more counts once his death has begun; out of reach only after two looks a second apart; the smash breaks it | [gargoyle.md](scripting/gargoyle.md) |
| Ming Xiao | The pedestals she throws do no harm. A blast counts as a melee blow while the player has a melee weapon in hand | They hurt and knock back. Only a melee weapon's blow counts as one | [ming_xiao.md](scripting/ming_xiao.md#her-throws) |
| Andrei, at King's Way | With no place far enough from the player to come up, the game crashes. His runners' runs at a player far off have no end | He comes back where he went in. The runs give up after 6 s | [andrei_blood.md](scripting/andrei_blood.md) |
| Bach's grenades | Thrown level from the top of the cliff; how far they roll was not read | Tossed up a little too, so that they clear the edge and go off below | [bach.md](scripting/bach.md#his-grenades) |
| Any boss | Struck while out of its fight for a moment, it does what any NPC does (not traced) | Never runs from a blow of somebody it hates | [bach.md](scripting/bach.md#the-holy-light-and-the-teleport) |
| Bishop Vick, under the Unofficial Patch | Has a knife besides his shotgun, and would take it up close | Keeps his shotgun, as in the game without the patch | [melee.md](scripting/melee.md#the-second-weapon) |

## Disciplines and items

| What | In the original | In OpenBL | More |
|---|---|---|---|
| **Potence** (agreed) | Its help says that its extra damage cannot be defended against; only a soak cannot take it all away: at least its level times the weapon's number comes through | The same comes through a block and the player's guard too: at level 5, 10 points with the fists, 20 with a bush hook. A dodged blow misses. For the player and everybody else alike | [disciplines.md](scripting/disciplines.md#potence) |
| **Potence seen and felt** (agreed) | A blow looks and lands the same at every level | With each level a killing blow throws the body farther, blows land heavier and sound deeper, and a swing that meets a wall dents it. Looks and feel only; no damage changes | [disciplines.md](scripting/disciplines.md#potence-felt) |
| **Enemy vampires' powers** (agreed; Alternative Balancing) | An enemy has a discipline only where a map's script switches it on | Those rated in Celerity, Potence, Fortitude, Presence or Protean use it when it serves them, for a point of blood, after a warning of 0.6 s that only a stake stops. Bishop Vick raises a Blood Shield once | [enemy_powers.md](scripting/enemy_powers.md) |
| **Hunters' holy powers** (agreed; Alternative Balancing) | Only Bach uses his ratings; a few others have a power from a map's script | Hunters rated in Shield of Faith, Divine Vision or Holy Light use it in a fight, after the same warning, for 20 s and 20 s apart. Divine Vision sees through Obfuscate; Holy Light blinds who does not get behind something | [enemy_powers.md](scripting/enemy_powers.md#hunters) |
| **Blood Healing** (agreed; only mods give it) | Healing speeds up after a wait of up to 2 s, or 4.4 s with aggravated damage, out of the 5 s it lasts. Used again meanwhile, it takes blood and gives nothing | It speeds up at once, so every use heals as much. Used again, it goes on for as long again. Blows do not hold it up. Unhurt, it takes no blood and does nothing | [disciplines.md](scripting/disciplines.md#blood-healing) |
| Presence's trance | The step back that comes with it takes its place, so the trance is never seen (a slip) | The trance follows the step back | [disciplines.md](scripting/disciplines.md#knocked-back) |
| Presence's penalty | An enemy that walks out of its reach keeps the penalty until the Presence ends (a slip) | It is gone at once | [disciplines.md](scripting/disciplines.md#presence) |
| **Presence** (agreed; Alternative Balancing) | Lowers the numbers of those in reach. They are rolled for once for the trance, which lasts while they stay and which a blow does not end. Its help's slower attacks, its daze, its frightened and its effect on people's opinion are not carried out | The player's own: those in reach attack 10% slower a level and falter; who fights is rolled for every 5 s, for a trance of 6 to 9 s that damage breaks, and at levels 4 and 5 for fear, which has humans run for 8 s. Cops look past petty crimes more often, and passers-by turn to watch | [disciplines.md](scripting/disciplines.md#presence-beyond) |
| **Fortitude** (agreed; Alternative Balancing) | Soaks what is rolled in dice. Fires, doors and the like are not lessened, though its help says "regardless of the source". A blow soaked to nothing still staggers, throws and ends a feed | The player's own: takes 10% a level off those too, but never off what is meant to kill. A blow soaked to nothing does not move them, and each level counts as a point of Stamina against being thrown; giants and bosses still move them. Bare hands recoil from it | [disciplines.md](scripting/disciplines.md#fortitude-beyond) |
| The blood a power costs | An item's discount could take it below nothing | Never below nothing | [disciplines.md](scripting/disciplines.md#effects) |
| The Odious Chalice | Gives all its blood at once, and what does not fit is lost | Gives what fits or heals, and keeps the rest | [characters.md](scripting/characters.md#occult-items) |
| **More than 24 items in the bag, a shop or a container** (agreed) | The rest are not shown | They scroll. A full bag has tabs, duplicates share a tile, and what is new is marked | [UI.md](UI.md#many-items) |
| Drugs, rings, watches, car stereos | Not shown in a shop or a container once one is carried, so no second one can be had | Shown, and can be taken | [UI.md](UI.md#inventory) |

## Feeding and frenzy

| What | In the original | In OpenBL | More |
|---|---|---|---|
| Letting go early | Any key counts at once before the bite, even the one that began the hold. A rat can be let go | Not in the hold's first second; a rat cannot be let go | [feeding.md](scripting/feeding.md#the-feed-key) |
| A blow in the middle of a feed | Ends it at once | Ends it, and the victim's release is played | [feeding.md](scripting/feeding.md#the-feed-key) |
| A rat's feed | Silent, though the game has the sounds for it | The sounds are played | [feeding.md](scripting/feeding.md#rats) |
| **Hungry hearts** (agreed) | A heart is heard only while feeding on its owner | With 3 blood points or fewer, the hearts of the nearest people one could feed on are faintly heard from where they stand, through walls too. An option, on by default | [AUDIO.md](AUDIO.md#hungry-hearts) |
| **Slowed sounds** (agreed) | Under Celerity the world is slowed and its sounds are not | They are lower, slower and duller with each level; the player's own and the music stay as they are | [AUDIO.md](AUDIO.md#slowed-sounds) |
| **Celerity's trails** (agreed) | The last frame is shown again over the whole new one, so the effect all but goes at a high frame rate and smears everything as the view turns | Only what moves leaves a trail, as long at any frame rate; that of enemies who are fast themselves is brighter than they are | [disciplines.md](scripting/disciplines.md#celerity-trails) |
| **Celerity's feel** (agreed) | The world's pace changes at once, with nothing to tell that it is about to end; a slowed bullet is a dot, and silent | The world winds down and up in a quarter of a second, the view widens for a moment, the last second is heard; slowed bullets bend the air behind them and are heard passing; rain hangs, and dust is thrown up | [disciplines.md](scripting/disciplines.md#celeritys-feel) |
| **A frenzy with the hands full** (agreed; Alternative Balancing) | A check during a feed or a stealth kill counts as resisted, and none comes for 120 s | It waits, and is rolled as soon as the player's hands are free | [frenzy.md](scripting/frenzy.md#hands-full) |
| A feed nobody saw begin, in a safe area or Elysium | Everyone on the map stands still until it is over | They go on with what they were doing, and only do not notice | [areas.md](scripting/areas.md#a-feed-nobody-sees-begin) |
| The Beast's choice of prey | Whoever it can reach, hates the player, or is in sight, before the nearest | The nearest; one it gets no closer to is let be for three seconds and the next taken | [frenzy.md](scripting/frenzy.md#openbl) |
| Feeding while looking down | The reach ends nearer the steeper the look: somebody who cowers low in a corner cannot be fed on | A level reach is tried too | [feeding.md](scripting/feeding.md#who-can-be-fed-on) |

## The camera and the controls

| What | In the original | In OpenBL | More |
|---|---|---|---|
| **The camera and walls** (agreed) | A camera trailing a moving player can go into a wall | It stops at the wall | [CAMERA.md](CAMERA.md#out-of-the-walls) |
| **The feeding camera and walls** (agreed) | The cameras that circle a feed, a seduction and the player's death go through walls | They stop at the wall, drawing in before it and out again past it | [feeding.md](scripting/feeding.md#the-feeding-camera-and-walls) |
| **The camera in conversations** (agreed) | It can stop with its angle on the speaker's chest | It ends up aimed at their face | [camera_shots.md](formats/camera_shots.md#ends-up-aimed) |
| **Aiming in third person** (agreed) | A shot goes along the eyes' line, over what the crosshair covers | It goes where the crosshair points. An option of the Gameplay page brings the original's back | [CAMERA.md](CAMERA.md#aiming-in-third-person) |
| Recoil and a scope's sway in third person | They turn the shot and not the picture, so it strikes beside the crosshair | They turn the picture too, as in first person, and the shot strikes where the crosshair is | [CAMERA.md](CAMERA.md#recoil-and-sway-in-third-person) |
| **Where shots start** (agreed) | At the player's eyes, in both views; tracers and bolts are seen to come from the head | In third person at the gun's muzzle, a crossbow's groove or the throwing hand, and they go from there to what the crosshair covers. In first person the shot is the eyes' still, but its streak or bolt is seen to leave the weapon. An NPC's streak leaves their gun too; what they hit is worked out as before | [CAMERA.md](CAMERA.md#from-the-muzzle) |
| **Over the shoulder** (agreed) | In third person the camera stands straight behind the player, who covers what a gun is aimed at | With a gun or a thrown weapon it glides over a shoulder and a little closer, and back with a melee weapon or empty hands. X changes shoulders. An option of the Gameplay page brings the original's back | [CAMERA.md](CAMERA.md#over-the-shoulder) |
| **Cover at walls** (agreed) | Only NPCs hide behind corners and lean out to shoot | With a gun in third person Y puts the player behind the end of a wall; the attack leans out and fires, letting go goes back in, and hidden the player is only hit by who comes round it. An option of the Gameplay page turns it off | [scripting/wall_cover.md](scripting/wall_cover.md) |
| Stuck in a loose thing | The player is tried in spots close by until one is free | They walk out of it, and a light one is shoved aside | [physics.md](scripting/physics.md#a-prop-inside-the-player) |
| **The crosshair in third person** (agreed) | With empty hands a small ring stays in the middle of the screen, in both views | In third person it shows only with several things to use close together, or with a discipline chosen that is aimed at someone. An option of the Gameplay page brings the original's back | [UI.md](UI.md#the-ring-in-third-person) |
| **Holstering** (agreed) | Putting a melee weapon away goes back to first person, and a gun taken back goes to the view last chosen for guns | The view stays as it is, both ways. Only a melee weapon taken out in first person changes it, as it is fought with in third | [melee.md](scripting/melee.md#holstering) |
| Field of view and frame rate | Fixed; a wider screen sees no more | Options, and a wider screen sees more at the sides | [UI.md](UI.md#options) |
| The gun while walking | The walking bob stops and starts in one frame at a jump, a landing or a wall, and the gun hops on the screen | It is eased over about a tenth of a second | [CAMERA.md](CAMERA.md#the-bob) |
| The menu over a game | Fades in and out over 2 s | Over half a second. Before a game, and for New Game, Reload, Main Menu and Quit, it is the original's 2 s | [UI.md](UI.md#the-menus-fades) |
| Ladders | The climb slows to a crawl near 45 degrees down | Full speed, whatever the view; and the side keys do not slide the player off the edge | [movement.md](scripting/movement.md#ladders) |
| Swimming at the surface | Whoever swims on stays waist-high out of the water | They settle back into it, but for where a shore is to be climbed | [movement.md](scripting/movement.md#water) |
| Two currents at once | The last one touched wins | Both pull | [triggers.md](scripting/triggers.md) |
| Dancing and planting a bomb | The view stays as it is; no change of it was found | Seen in third person while they last, so that they can be seen | [triggers.md](scripting/triggers.md#dance-floors) |
| A window or a talk opening | The player slides to a stop | They stop at once | [UI.md](UI.md#windows-and-the-game) |
| **During a stealth kill** (the owner's wish) | The weapon in hand does nothing and cannot be changed; the other keys were not traced | No key does anything until the victim is dead, but for looking about and the main menu | [stealth_kills.md](scripting/stealth_kills.md#nothing-else-meanwhile) |
| **The player dying in a stealth kill** (agreed) | Not traced | It ends at once: the victim dies too if the blow has landed, else it lives | [stealth_kills.md](scripting/stealth_kills.md#the-player-dies) |
| Crushed by a moving brush | Not traced | The player slips through it and does not get stuck | [movement.md](scripting/movement.md#moving-brushes) |

## Other characters

| What | In the original | In OpenBL | More |
|---|---|---|---|
| Dogs | In no map; one that a mod adds snarls and runs up to whoever comes too close, but never attacks | They attack and bite, unless the map bites for them and has that switched off. Nobody can feed on them or kill them by stealth | [animals.md](scripting/animals.md#the-dog) |
| Followers left behind | One that finds no way to the player over the map's graph stands where it is until they come back into sight, as Johansen can in the Society's caves | It goes the way the player went | [followers.md](scripting/followers.md#what-a-follower-does) |
| **Giving up a chase** (agreed) | 73 recorded lines that never play; one time in four the line for losing sight of somebody | The other three times, one of the group says it is giving up | [voices.md](scripting/voices.md#barks) |
| **Animals as witnesses** (agreed; Alternative Balancing) | A rat, a cat or a dog that sees a crime brings the police, or costs a Masquerade violation, as a person does; one whose template a mod marks "always innocent" costs Humanity when killed | They tell nobody, and killing or draining one never costs Humanity | [reactions.md](scripting/reactions.md#animals) |
| **Others' crimes** (agreed) | Everybody found dead counts as the player's crime, whoever killed them, and another vampire's visible power as the player's breach of the Masquerade | Those whom other people kill are still fled from, but bring neither a violation nor the police on the player; other vampires' powers are theirs to answer for | [reactions.md](scripting/reactions.md#others-doing) |
| **Dead rats and cats** | Their models have no ragdoll and no death animation: killed, they should stop where they stand | They fall over and lie there | [animals.md](scripting/animals.md#dead) |
| Crowds on the pavements | Walkers are solid to each other and can stand held up | They step round each other, look for another way round, and slip through somebody who stands in the only one | [scripted_sequences.md](scripting/scripted_sequences.md#the-walk) |
| Fighters in each other's way | Solid to each other | One who is held up by a friend for a second and a half slips through them | [melee.md](scripting/melee.md#npcs-fighting-back) |
| A patrol point nobody can get to | They stand and try again for ever, as one of the net café's creatures does | They go on to the next point | [patrols.md](scripting/patrols.md#where-openbl-differs) |
| A place somebody stands on | May be chosen all the same | Not chosen while there is another | [interesting_places.md](scripting/interesting_places.md#where-openbl-differs) |
| Frightened with the way blocked | Not traced | Cowers where they are after a second and a half | [reactions.md](scripting/reactions.md#what-they-do) |
| Coming up to the player to talk | Not traced for one who is held up | After 3 s with no way on, the talk begins from where they stand | [dialogue.md](formats/dialogue.md) |
| A player who walks off meanwhile | They go to where the player stood and talk from there, however far off the player is by then | They follow | [dialogue.md](formats/dialogue.md) |
| The Tzimisce creations | One whose way to the player is too narrow for it gives up and hides; not seen played | They go to the nearest place they fit, and strike from there | [tzimisce.md](scripting/tzimisce.md) |
| The cemetery's zombies and the gates | Half of them may pick the place beyond a gate that still stands, and look about for a way to it | They go for the gate | [zombies.md](scripting/zombies.md#the-gates) |
| Turning somebody who talks | A script may take anybody, talkers too | Only to turn them | [scripted_sequences.md](scripting/scripted_sequences.md#taking-an-npc) |
| A door blocked by the one who opened it | They step back, let it be for 5 to 20 s and try again | It opens through them | [movement.md](scripting/movement.md#moving-brushes) |
| Pushing vases and crates (`func_pushable`) | Not traced: the player's physics shadow pushes them | They slide without tipping, at the same speed whatever the player's own | [physics.md](scripting/physics.md#func_pushable) |
| The bar across the temple's doors | Damped so that nothing moves it; what the hand makes of that was not traced | Lifted off with Strength 3, and it falls when let go | [physics.md](scripting/physics.md#func_pushable) |
| Light things in the way | Not traced | People push them aside as they walk | [physics.md](scripting/physics.md#characters) |
| Items the map places | Loose from the start: they settle as the map starts | They stay where the map has them. Only what is dropped falls and tumbles | [physics.md](scripting/physics.md#items) |

## Maps and saves

| What | In the original | In OpenBL | More |
|---|---|---|---|
| **The cops still looking for one on arrival** (agreed) | The line that says so is sent, but as far as is known does not show | It shows, with its sound | [areas.md](scripting/areas.md#coming-to-another-kind) |
| The console's `map` while a game is played | Starts a new game there, the character lost | The game goes on there: the character, the story and the maps visited are kept (`map NAME anew` starts that map over; the endings' maps always start over) | [UI.md](UI.md#going-to-a-map) |
| Slips in the maps | The observatory's stairs, skylights, doors, cable car, timer and the music after the werewolf, the theatre's stake in the Embrace, and a shot of Ming Xiao's ending | Corrected as the map loads | [ORIGINAL_ISSUES.md](ORIGINAL_ISSUES.md#developer-slips-in-code) |
| Sneaking bonus of a dark place | Saving and loading inside it adds the bonus again, for good (a slip) | It does not | [ORIGINAL_ISSUES.md](ORIGINAL_ISSUES.md#developer-slips-in-code) |
| Knobs of a door that starts open | Hang where the door would be shut (`ch_lotus_1`; read in its code, not seen) | Are on the door | [locks.md](scripting/locks.md#a-door-the-map-turns) |
| A name in character creation | May be left empty | Must be given | [UI.md](UI.md#character-creation) |
| The pits of the Giovanni crypts | The grates that fall open under the player are marked to be climbed, but only a strip at the hinge can be | They are climbed | [movement.md](scripting/movement.md#ladders) |
| A camera's ride through a scene | Holds the player only where the map has something hold them | Always holds the player | [camera_tracks.md](scripting/camera_tracks.md#where-openbl-differs) |
| Somebody about to speak as the player arrives | The player can act, and strike them, in the second before they speak; struck, Ming Xiao never talks and the story stops | The player's keys do nothing until they begin | [maps.md](formats/maps.md) |
| The cemetery's last minute | Not traced: the map plays a fight's music of its own beside the usual one | Only the map's | [AUDIO.md](AUDIO.md#sound-schemes) |
