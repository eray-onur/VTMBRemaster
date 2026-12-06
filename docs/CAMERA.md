# The player's view

Where the player's view is drawn from: at the eyes (first person) or from a camera behind and above the player (third person), and the player's body that third person shows. Code: `openbl/game/player_view.hpp` (camera and view modes) and `openbl/game/player_body.hpp` (the body's model and sequences), drawn by `render::CharacterRenderer::set_player_body`. Tests: `tests/test_player_view.cpp`. The dialogue camera is separate ([formats/camera_shots.md](formats/camera_shots.md)).

Everything here was read from the original `client.dll`: its ConVars, its camera object (vtable `0x10224d4c`, held at `0x1027ba58`), and its camera functions (`0x100ff130` each frame, `0x100fd350` placing the third-person camera).

## First or third person

Every item has a `"camera_class"` (`vdata/items/*.txt`). The client keeps it as a bit: ranged 2, thrown 4, force_1st 8, melee 0x10, and 0 for `noswitch` or anything else. Melee weapons and the fists are `melee`; lockpicks and the physics hand `force_1st`; the guns `ranged`; most items, the disciplines and `item_w_unarmed` (no weapon readied) `noswitch`.

- **camera_prefs** is a mask of the classes shown in first person. The client's default is 6 (ranged and thrown); the shipped `default.cfg` sets 7.
- **A weapon readied** (`camera_weaponswitch` 1): `force_1st` goes to first person, `melee` to third, `noswitch` keeps the view, and ranged or thrown follow `camera_prefs`.
- **togglecamera** (Z in `default.cfg`) flips the view. For ranged and thrown it also keeps the choice in `camera_prefs` (a bit cleared for third person, set for first); then the class's rule above applies again, so a `force_1st` item stays in first person and a melee weapon in third. Unarmed, it simply flips. A melee weapon's third person is a flag of its own (`CInput` `+0xf8`, set when a weapon of class melee is readied, `0x1009c27c`; the view is third person while it or the toggle's own flag is set, `0x100ffa20`). With that flag set and the item in hand of type `Weapon_Melee` (the first of `vdata/system/items.txt`'s `ItemTypes`, id 0, kept at weapon info `+0x24d0` from `item_type`'s first word), togglecamera (`0x100ff800`) runs `inven_holster` and clears both flags: the weapon goes away and the view is first person. A melee-class item of another type (the claws and the wolf head, `hidden`) stays out and keeps third person.
- `thirdperson` and `firstperson` set the view directly.

OpenBL has no readied weapons yet, so the player is unarmed: Z flips the view, which starts in first person and is kept over level changes. The viewer's `--third-person` starts in third person.

The views blend into each other over half a second: a fraction moves 2 a second towards the view wanted, and is eased with smoothstep, (3 − 2t)t². The camera's arm grows by it and its angles turn by it from the eyes' angles.

## The third-person camera

Its ConVars: `cam_idealdist` 85, `cam_targetangle` 15, `cam_trace_radius` 9, `cam_fadestart` 32, `cam_fadeend` 18, `cam_idealpitch` 0, `cam_idealyaw` 0, `cam_yaw` 0, `cam_collide` 1. Each frame, in Source's angles (pitch down positive):

1. **The aim point**: 2000 units from the eyes along the line of sight, *L* = 2000. `0x100fcec0` gives two points, the line of sight traced to the first thing it hits and the untraced one; the camera (`0x100fd350`) is given the untraced one, so what the player looks at never moves it. (OpenBL first used the traced point: facing a wall up close swung the camera up overhead, which the original never does.)
2. **The arm** from the eyes is turned back from the line of sight so that, seen from a camera at the ideal distance *D*, the eyes and the aim point are `cam_targetangle` *T* apart: its pitch is the view's pitch − (acos(*D* sin *T* / *L*) + 90 − *T*), taken into 0–360 and stopped at 270 (straight up). Its yaw is the view's. Looking level, it rises 15.6° behind the player; looking down, it rises further, until it is overhead.
3. The arm's angles follow with a lag: each frame they move the frame time / 0.1 s of the way, never more than 30° behind.
4. **Collision**: a box 9 units each way is traced out along the arm to *D*. A floor or ceiling hit (a normal within 45° of vertical) brings it 7 units closer still, at once. The camera moves in at once and back out at 2*D* (170) units a second.
5. **The view** looks halfway between the eyes and the aim point: it is turned from the arm by 180° less half their angle seen from the camera (eased with a 1 s time constant at 60° a second, never more than *T* behind). With nothing in the way that angle is *T*, so the eyes sit 7.5° below the middle of the screen and the aim point 7.5° above it. Looking level, the camera is 82 units behind the eyes and 23 above, looking 8° down.
6. **The player fades** as the camera comes close: drawn opaque at 32 units from the eyes or more, gone at 18, see-through between.
7. **Off the ground the camera's height follows on a spring.** Measured on footage of the original (Chinatown, `jumpcam`: a running jump with the button held, the shift of the distant buildings frame by frame): the picture moves steadily from the take-off, peaks about 78 pixels (at 720 lines) around the landing and eases back over about three quarters of a second, without overshooting. With the original's jump (below, 0.82 s held), a critically damped follow of the eyes' height at 5.9 radians a second (time constant 0.17 s) reproduces it within a few pixels (fitted 0, 1, 7, 19, 34, 50, 64, 74, 77, 74, 63, 47, 33, 22, 14, 9, 5, 3 at every tenth of a second against the measured 0, 4, 7, 11, 17, 30, 50, 67, 75, 78, 75, 64, 48, 33, 22, 14, 10, 7, 4); OpenBL's own jump in the same street measured the same way gives 1, 4, 10, 19, 29, 41, 52, 62, 69, 74, 75, 75, 72, 65, 56, 46, 37, 29, 23, 18, 14 every frame from take-off, against the original's 7, 11, 12, 17, 25, 36, 50, 63, 70, 75, 78, 78, 75, 69, 58, 48, 38, 29, 22, 16, 12. OpenBL springs the camera's height so while the player is off the ground and until the jump's lag has settled; on the ground the camera rides along with the eyes, from the second frame after a landing (the landing's own last drop is the spring's), so slopes and stairs keep their framing. At most 50 units behind (`cdamp_maxdist`). The view's angles are not turned. How the client produces this is not read (its spring `0x100fd0b0`, `cdamp_hookesconstant` 4, as called keeps the camera about a frame behind). (OpenBL first held the camera still through jumps, then followed them at 2, then 4.8 radians a second against a provisional jump 0.77 s long: the fall lasted too long.)

The framing matches the tutorial footage of the original (the player seen from behind in `sp_tutorial_1`'s back yard): the top of the head 20 pixels below the middle of a 720-pixel picture against the original's 15, the shoulders 95 against 93, and about as wide.

Not yet: the leap's distance (in the footage a running jump carries the player well ahead of the camera, which catches up after the landing; the original's jump seems to add speed over the ground, `Jump skill: Horiz` in its debug text, not yet read), the vertical smoothing of the eyes over steps, the seduction and death cameras (`camseduct_*`, `camdead_*`; the feeding camera is in [scripting/feeding.md](scripting/feeding.md#the-feeding-camera)), and `cl_meleefaceattack`. The crosshair is drawn in the screen's very middle, as the client puts it (`0x100648c0`: (W − w) / 2, (H − h) / 2, its size scaled as a 1024x768 layout's); the 18 pixels above the middle once read from footage were not the client's (its art is centred in its texture). The camera's traces see brushes but not NPCs or props.

## The player's body

The model comes from the clan's template in `clandoc000.txt` (`Player_<clan>`): `M_Body0` to `M_Body5` for a man, `F_Body0` to `F_Body5` for a woman, by the armour worn (the armour items' inventory images name the index). OpenBL takes the body for the armour worn (`sim::Character::armor_index`). Its lighting is sampled as an NPC's is, again whenever it has moved 4 units or turned 5°. It casts no shadow yet.

It faces where the player looks and plays, by label (the models' include files have them all; a clan's own `run` comes first, e.g. `runbrujah_pcidles_allsequences.mdl`):

| State | Sequence |
| --- | --- |
| Standing (it starts moving above 15 units a second, and stands again below 5) | `idle01` |
| Moving slower than halfway between the walk and run speeds | `walk` |
| Faster | `run` |
| Crouched, still / moving | `crouch` / `sneak` |
| A running jump (faster than 10 units a second over the ground) | `leap` |
| A standing jump, rising / coming down | `hop_up` / `hop_down` |
| Off the ground without a jump for 0.25 s, or a leap or hop still in the air after 1 s | `falling` |
| Back on the ground, standing, from a fall or landing faster than 260 units a second | `land` (its 20 frames); past 537 (a fall that hurts) `land_hard` (its 71) |
| Back on the ground from a jump, or moving | straight on with `idle01`, `walk` or `run` |

The jumps are `vampire.dll`'s: its movement keeps an air state, `m_VAirMovement` (in the move data at 0xc0; names from its debug text, `0x101273e0`): 0 None, 1 Leap, 2 Hop, 3 Hop_Up, 4 Hop_Down, 5 Maintain, 6 Descent, 7 Falling, 8 Landed, 9 LandedInWater, 10 LandedHard, 11 LandedExtremelyHard. Its jump (`0x101226b0`) is a Leap when the player moves faster than 10 units a second over the ground, else a Hop_Up; its landing check (`0x10125db0`) turns Hop_Up into Hop_Down once the player stops rising, and Leap or Hop_Down into Falling under a player flag not yet identified. A landing slower than a jump's own (a threshold from the jump height and gravity) goes back to None, with no landing to show, from a hop or a leap; Landed (and the hard ones) come from faster ones, and only when no movement key is held. How long a landing holds the player (`0x101282b0`) is the length of `ACT_LAND` (`ACT_LAND_CROUCH` when crouched, `ACT_LAND_HARD` for the hard ones) times a factor; OpenBL does not hold the player yet. The player models carry these activities: `hop` (ACT_HOP), `hop_up`, `hop_down`, `leap`, `leap_ascend`, `leap_descend`, `falling`, `land`, `land_hard`; the unlabelled `jump` is not used. Where the client maps the states to these sequences has not been found; OpenBL plays them by state as the table says, and the 1 s, 260 and 537 thresholds are its own. Footage of the original (`hw_cemetery_1`) shows the hop's flung arms and raised knee rising, the arm-raised fall, and a leap landing into the run, as OpenBL now plays them.

Each switch has a margin, so that the jitters of movement do not flicker the body between sequences (each change fades over the new sequence's fade-in, 0.2 s): running starts 15 units a second above halfway between the walk and run speeds and stops 15 below (turning dips the speed briefly), and pushing against a wall, which jitters between standing and a few units a second, stays standing. Losing the ground for a moment at a bump or the top of a slope keeps the sequence going; only a jump (`Player::jumping`) or a real fall leaves it. These came from recordings of the viewer on `hw_cemetery_1`'s paths, where running uphill lost the ground for a frame at bumps and the body flashed into a jump pose.

`move_yaw` is the direction of travel against the facing as `vampire.dll`'s player animation sets it (`0x10164870`): the body's yaw less the velocity's, so right is positive (the models' `run_90` and `walk_90` step to the right, `run_270` to the left), eased towards it at 720° a second (the frame time × 4 × 180) while it keeps changing. OpenBL first had it left positive, which played every strafe mirrored (footage of the original running with strafes showed it). With it, the moving sequences' blend grids give the strafes and backwards steps. Moving sequences play at the player's ground speed over their own (`walk` 35 units a second, the shared `run` 123, Brujah's `run` 205, `sneak` 27), between a quarter and four times as fast, so the feet keep to the ground; switching between them keeps the step they were on. How the original's `vampire.dll` picks the player's activities and playback rate has not been read yet; these choices are OpenBL's.

## Frame times

The viewer steps the game by a smoothed frame time (code: `FramePacer` in `tools/openbl-viewer/main.cpp`), not by the clock's interval since the last frame. With vsync on a 144 Hz display those intervals measured 5.8 to 11.3 ms, though a frame is shown every 6.9 ms: a game stepped by them moves a different distance each frame across evenly shown frames, and the world judders as the player runs (the player's own movement is even: 190 units a second every frame, whatever the step).

- A frame steps by the mean of the last twenty intervals.
- What that leaves owing to the clock is paid back a twentieth a frame, a tenth of the step at most, so the game keeps time with its sound.
- An interval over two and a half times the usual, or under a quarter of it (a hitch, a load, the first frames), is taken as it is, and the mean starts over.

Measured over 17 s of running in `sm_hub_1`: the step changes by 0.9% from one frame to the next (median; 2.5% at the 90th percentile), where the raw intervals changed by a third. Image sequences (`--sequence`) step by their own fixed rate.
