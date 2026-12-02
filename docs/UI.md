# In-game UI

How the original's UI is put together, and how OpenBL draws it (`render::UiRenderer` in `src/render`, the HUD in `src/ui`). Reference footage: frames of the original at 1280×720 (`docs/gameplay_footages`, not in the repository).

## The mouse

As in the original: in the game the pointer is hidden and the mouse turns the view, left and right as well as up and down, with no button held; the wheel selects disciplines, the right button uses the selected one and the left button attacks. The pointer shows while a menu or screen is up (the main menu and its dialogs, character creation, the character sheet, the inventory and barter) and hides again when it closes. In conversations the view stays put and the pointer stays hidden (replies are picked by number). The viewer's free-fly camera (V) keeps its own controls: the right button held turns it, the wheel sets its speed.

## Drawing

The UI is drawn after the 3D frame, in screen pixels from the top left. Everything is a textured quad: images of the game's UI materials, solid fills, and glyphs from its bitmap fonts. Quads are drawn in the order given, one draw per run with the same texture.

**Materials.** The HUD materials (`materials/hud/...`) are `UnlitGeneric` with `$translucent`, `$vertexcolor`, `$vertexalpha` and `$ignorez`: the texture times a colour, alpha-blended over everything. `$additive` materials are added instead. Materials with an `AnimatedTexture` proxy play their texture's frames at its frame rate. Colours stay gamma-encoded, as everywhere in OpenBL's rendering.

**Fonts.** The UI scheme, `resource/trackerscheme.res`, names every font the UI uses, once per screen mode: `Dlg_Base_640` is `Vamp_Dialog_Base` 15 pixels tall at weight 900, with `_800`, `_1024`, `_1280` and `_1600` variants growing with the screen. OpenBL takes the variant for the tallest of the modes 640×480 … 1600×1200 the screen reaches (the plain name if the scheme has no variants), and its bitmap font file is the face in lowercase with spaces as underscores, the height in two digits, the weight in three and `000`: `materials/fonts/vamp_dialog_base_15_900_000.fnt` ([formats/fonts.md](formats/fonts.md)). If that exact size is missing, the nearest within four pixels is used. The scheme also holds the UI's colours (`Dlg_Persuasion` blue, `Dlg_Seduction` pink, `Dlg_Intimidate` green, …). Their alpha only matters for some: `Dlg_FillBkg` is "0 0 0 175" with the comment "Here we care about the alpha!", while text colours write 0 and are drawn opaque.

The client code names some fonts too: `HudFont` for HUD text, `Dlg_Base` and the persuasion, seduction, dominate, dementation and intimidate fonts for dialogue (`Dlg_Malk` for Malkavians), `Font_640` … `Font_1600` for signs.

**Text.** A glyph is drawn at the pen at its pixel size, its top `y_offset` above the baseline, and the pen moves on by its left bearing, its width and one pixel; spaces move it by a third of the line height (the font files map the space to a placeholder glyph). Fitted to the original's dialogue text ([formats/fonts.md](formats/fonts.md)).

## The HUD

The original's HUD at 1280×720: on the left the health bar in its frame, the area's icon in the frame's top ring and an emblem in its bottom ring; on the right the blood bar, with the selected discipline's orb over the emblem at the bottom and its power's name below; a status line at the top left while a power is on ("FORTITUDE (1)"); a small crosshair in the middle.

Its art is in `materials/hud/new_ui`. Positions are not in any data file (the client code places them), so they are measured from the footage, against the art's alpha:

| Art | Texture | Measured |
|---|---|---|
| `healthbarframe`, `bloodbarframe` | 128×1024 | art in rows 230–830; health tube inside x 19–35, blood tube x 90–106; bottom rings' holes centred at (61.5, 768) and (63.5, 744), 87 pixels across: the blood ring sits higher, so the blood fill's end runs into it, under the emblem |
| `healthbar/healthbar`, `bloodbar/bloodbar` | 64×512, animated (30 frames at 10 per second; 35 at 15) | opaque x 21–43; rows 46–464 and 62–450 |
| `healthbariconbg`, `bloodbariconbg` | 128×128 | a circle 95 pixels across |

The blood frame's art sits 24 pixels higher in its texture than the health frame's; the original draws it that much lower, so the two rings and top ornaments are level. On a 720-line screen the frames are drawn at 0.92 of their texture size, the health art's bottom 11 lines above the screen's bottom and the tubes' middles 28 lines in from the sides; everything scales with the screen height. Overlaid on the footage, the left frame matches to a pixel or two.

**Bars.** The fills are the animated textures, drawn at the frames' scale with their corner at (−7, 276) of the health frame's pixels and (64, 280) of the blood frame's: their opaque strips then cover the footage's bars exactly, wall to wall. A partly full bar shows the bottom of its strip, over `healthbarfillblack`. The health art is grey: the original's bar is that times a teal tint, (135, 250, 255), the same at every height of the footage's bar (sampled within about 5%). Blood is drawn as it is; its art darkens towards the bottom, as the original's bar does. Blood fills to the blood pool over its maximum (the character sheet's `BloodPool` and `BloodPool_Max`).

**Health** (`client.dll`'s health bar, `CHudHealth`'s `Health` and `AgrDmg` messages): the level is the hit points in percent of `Max_Health` ([damage.md](scripting/damage.md)). The bar moves towards it 3 points a frame (180 a second here). Its texture rows follow the percentage in a straight line, row 467 − 4.21 × percent (46 at full, as measured). Its colour goes from (124, 238, 255) at full, through (111, 151, 156) at half, to (255, 41, 22) at nothing, in straight lines. Here that scale is multiplied so that full is the footage's (135, 250, 255); captured at 84% health, the original's measured tint is (129, 219, 224), and the model gives (130, 221, 223). A hit slides the bar down over a few frames.

Aggravated damage (`AgrDmg`, a percentage too) shows **amber** right above what is left, in the same art. Captured standing in the tutorial's fire, the tint measures (276, 189, 28) against the teal's, more red than a tint can give, so (255, 175, 26). It shrinks from below as it heals. Plain damage leaves the tube black above the fill. A hit also flashes the screen red; not yet. Not yet either: the part between where the bar is and where it is going, which the client draws differently.

The other `new_ui` bar textures (`healthbarfill`, a teal-to-red scale; `bloodbarfill`; `healthbargrayscale`; the `first`…`fourth` bars and `stealth_*`) belong to other meters and are not used yet.

**Sneaking** (not built; read from `client.dll`'s `VStealth` element, `0x100622c0`–`0x10063720`, for when it is): while the player sneaks the health frame is overlaid with `hud/HealthSneak_Backing` and `HealthSneak_Frame`, a light gauge (`hud/lightgauge_frame` with `lightgauge_0`…`lightgauge_4`, the stealth light level smoothed a step a frame; `lightgauge_Obfu` under Obfuscate, `lightgauge_ObfuDefeated` when seen through), a sneak icon (`hud/Sneak_Icon_Sneaking`, `Sneak_Icon_Spotted`, `Sneak_Icon_Obfuscated`) and a meter (`hud/new_ui/stealthfillbg`, `stealthfillfull`, `stealthframe`, coloured `stealth_green`, `stealth_orange`, `stealth_red` by the player's networked stealth byte, `stealth_seen` once spotted). It animates three values (one 0 to 240 at 120 a second as sneaking begins and ends, two 0 to 255 at 255 a second for the spotted and sneaking fades) and plays `player/stealth_discovered.wav` as the player is spotted. Its states are two bits of the player's `m_bitsCharState` (1 sneaking, 0x40 spotted) and its inputs the stealth info the server sends (`m_iDebugStealthFeat`, `m_iDebugStealthLight`, `m_flStealthVisionScalar`, `m_flStealthHearingDist`; OpenBL's `sim::PlayerStealth`); its debug text reads "LIGHT: ST(%3d) * LI(%3d) -> LIs(%3.0f%%)" and "SOUND: ST(%3d) -> SNd(%5.0f)". Positions are in 1024×768 units (the paint multiplies the screen's width by 1/768 and its height by 1/1024 before its constants 404, 64, 128, 30, 512, 110, 31, 187, 52, 204).

**Area.** The top ring shows what kind of place the player is in: the masks of a Masquerade area (`hud/area_icons/area_icon_safearea`), the Gothic E of Elysium (`area_icon_elysium`) or a gun for combat (`area_icon_combat`). It is the map's `worldspawn` key `safearea`: the client indexes a table of the three icons with it, clamped to 0–2 (`client.dll`), so 0 is combat, 1 the masks and 2 Elysium. 20 maps set 1 (the hubs, shops, the diner), 15 set 2 (the Chantry, the Asylum, Ventrue Tower, the player's apartments, the Vesuvius), 5 set 0, and the other 61 (sewers, warrens, the Giovanni mansion, warehouses) leave it out, so are combat. The `SetSafeArea` input changes it (not yet). The icon is drawn additively at 50 frame pixels, centred 3 pixels right of and 3 below the ring hole's middle (27, 246), as the footage shows it.

**Discipline.** The blood ring shows the selected discipline's orb (`hud/disciplines/<name>_hud`, additive, over the ring's dark emblem) and its power's name under the ring in `Copperplate` (`Vamp_Small` 14 at 720 lines), white, centred, wrapped at 90 frame pixels: a new Gangrel in the footage shows Animalism's "Nightwisp Ravens" in two lines. The orb is 85 frame pixels across, its circle's middle ((64, 54) of the texture) 3 pixels right of the ring hole's middle; the name's baselines 42.4 and 57.6 below it; the paw and the letters land within a pixel of the footage's. The power's name: for the four targeted disciplines the targeting names of `strings.txt` (`UI_Animalism_Targeting`: Nightwisp Ravens, Burrowing Beetle, ...), which is what the client reads; for the rest `stats.txt`'s "Level N: <name>", or the discipline's own name where that is blank (Celerity, Potence, ...), which is a guess. `stats.txt`'s own `Gfx_Hud` paths are misspelled (`Animalisim_Base`), so the orbs are named by discipline. The one shown is the selected discipline ([scripting/disciplines.md](scripting/disciplines.md)); until one is chosen, the first in `stats.txt` order the character has, at its level, Fortitude aside. While powers are on, a status line at the top left lists them ("CELERITY (1)  BLOOD BUFF (1)"), in the messages' font and place (not measured).

**Discipline time bars.** Each active discipline gets an arc left of the blood ring that empties from the top as its time runs out (the tutorial's pop-up: "a time bar just to the left of the discipline icon"). `client.dll` draws them from a table of four (`hud/new_ui/firstbar…fourthbar`: a frame, a lace, a black fill and four coloured fills each), out from the ring in the order the powers were turned on. In its 1024×768 units from the HUD's bottom right (the right edge, and the bottom the frames sit on, 11 pixels up at 720 lines; the frames' scale, 0.92 at 720 lines): a bar's texture at (x + 152, y + 127) left and up of it, the four at (0, 0), (17, 12), (72, 15), (96, 44) with sizes 64×128, 64×128, 128×128, 128×128; the arc in rows 21–107, 21–107, 13–100, 27–107 of the texture; the outermost bar alone draws its lace, at (22, 0), (60, 6), (20, 15) or (4, 1) further left and up; the discipline's name right-aligned at the frame's left plus 43, 30, 64 or 65 pixels, its top at (y − label_y − arc height − arc top + 127) units above the bottom (label_y −3, −4, −7, 2). The fill's colour is the discipline's place among the character's own (`client.dll` counts the ones it has before it, in order): aqua, orange, yellow, then gray; a Gangrel's Fortitude is orange and Protean yellow, as the footage shows. The labels are in the fill's colour, brighter (Fortitude's (181, 120, 77) and Protean's (182, 187, 115) measured; aqua's and gray's scaled alike), in the Copperplate face (`Vamp_Small`) at 11 for 720 lines. Overlaid on footage of the original (the prologue's Fortitude and Protean) the arcs, laces and labels land within a pixel or two. Not yet: the half-transparent bar `client.dll` draws for one discipline (index 8) while a flag on the player is off.

**Crosshair.** The fists' (`item_w_unarmed`'s `SpriteData` `crosshair`): `hud/crosshairs/unarmed`, a ring with four notches, at its own size (scaled with the screen height). The red `crosshair_interactive` is the guns' (`Interactive_Crosshair`), not the fists'; their `crosshair2`, `unarmed_lit`, is not used yet (when the original shows it is not read). Looking at someone to talk to hides it (`docs/gameplay_footages/cursor_interaction_with_npcs.mp4`); over other things it stays (`computer_and_other_items.mp4`).

### Use icons

What the player can use within reach (`World::use_target`) shows in the original's `CHudUseIcon` (`client.dll`): at the foot of the screen in the middle, `hud/new_ui/useicon` (an ornate ring) with `hud/Context_Icons/Context_Icon_Back` and the icon inside it, fading in and out over about a quarter of a second (the footage); and the thing itself glows. Code: `World::use_icon` (`src/sim/usables.cpp`), `ui::Hud::draw_use_icon`, `PropRenderer::set_highlight`; tests: `tests/test_sim.cpp` ("Use icons ...").

**Which icon.** Map entities say it by number: `use_icon`, `locked_icon` (when locked: doors, door knobs by their door, buttons) and `key_icon` (locked, with its key carried; [locks.md](scripting/locks.md)), numbers into `client.dll`'s table at `0x102700b0` (0 none; 1 CarryBody, 2 Hacking, 3 Intrusion, 4 Key, 6 Lootable, 10 Portal, 12 Switchable, 14 Talk_Female, 15 Talk_Male, 18 Note, ... 72 push; `kUseIcons`). Doors and knobs are mostly 10 (a door) and 3 locked (lockpicking); signs 18 (a note); containers 6. Before any of them, 19 `stealth_succeed` when the player could stealth kill the NPC looked at ([scripting/stealth_kills.md](scripting/stealth_kills.md); `Hud::set_stealth_target`). Others by their class: someone to talk to, their gender's mouth (`Talk_Male`, `Talk_Female`, `sim::npc_female`); computers (`prop_hacking`) `Hacking`, as the footage shows (once computers can be used: hacking is not built); an item lying about, its inventory picture (its `SpriteData` `weapon`, the selected tile, 100x64 of it) with its name under the ring (`grabbing_item.mp4`). Placed from the footage at 1280x720: the ring 100 across, its middle 89% down; the backing and icon 86 across.

**The glow** (`client.dll`'s highlight materials, `0x10270094`): the thing's model drawn again over itself, unlit, with the material's texture at its `Sine` proxy's `$alpha`: door knobs `hud/LockHighlight_OPEN` (green, 0.15 to 0.45 over 1.5 s, blended) or `hud/LockHighlight_LOCKED` when locked (0.70 to 0.75); weapons `highlights/weapon` (red, 0.25 to 1 every quarter second, added); the rest `highlights/default` (0 to 0.15 every half second, added). A door aimed at lights its knob nearest the aim. Brush entities (doors themselves, buttons) do not glow; nor do people. How the original picks the highlight for each class is not read (the classes' `GetUseIcon` and their highlight are virtuals); OpenBL's choice follows the footage. Not yet: the `Context_Icon_Ring` model the original also draws.

**Messages.** Script output (`print` statements) and events (entering a map) show at the top left in `HudFont` for six seconds, fading over the last, six lines at most.

## Weapon menus

F1 (melee), F2 (ranged) and F3 (clothes) each open a menu of what the player carries of that kind, with the one in use highlighted; the mouse wheel moves the highlight (down: the next), the left button takes the highlighted one and closes the menu, and the same key again closes it (the user's account; behaviour checked in the GOG copy on 2026-10-27). Code: `ui::Hud::set_item_menu`, the viewer's map scene. Measured from the original at 1280x720 (scaled with the screen height): a column at the top left over the health bar's top: the menu's emblem (`hud/catagory_icons/meleeweapons`, `rangedweapons`, `armors`; its frame is in the art), 92x92 at (95, 0); then a tile per item from y 93, 92 wide at x 94, 60 high and 59.5 apart for weapons (armour art, taller, at its own height), in the order of the items' `bucket_position` (the fists first). The highlighted tile shows the item's selected art (the `weapon` sprite, whose material draws the texture opaque, `$translucent` 0, so the red swirl stored under its clear alpha shows) in `hud/selectionframe`; the others their plain art (`weapon_s`) in a faint box. Guns show their rounds at the tile's bottom right in `HudFont`: those in its magazine (a gun not yet readied: full, the `Magazine` block's `Size`) and those carried ("6/0"). F1 wields the weapon picked, F2 readies the gun picked ([the player's guns](scripting/melee.md#the-players-guns)); F3's pick is only remembered until the player can wear armour. Not yet: the clothes worn listed in F3 (the starting clothes are not an inventory item here), the red fringe blending leaves around the plain art.

## The readied gun

With a gun readied, the health bar's emblem shows it (code: `ui::Hud::set_readied_gun`), measured from the original at 1280x720: its plain inventory art (`weapon_s`) 100 wide, centred at (56, 660), the rounds in its magazine over its size above it ("6/6", centred at x 57, baseline 633) and the rounds carried below ("0", x 60, baseline 683), pale yellow. OpenBL writes them in `HudFont`, smaller than the original's digits (their font is not identified yet).

## Dialogue

The original's dialogue box, measured on footage at 1280×720 (four frames of two conversations in the Santa Monica diner), all distances scaling with the screen height:

| Part | At 720 lines |
|---|---|
| Panel | 780 wide, centred; its bottom 20 above the screen's; it grows upwards with its lines |
| Fill | the scheme's `Dlg_FillBkg`, black at 175 of 255 |
| Frame | `hud/dialogfrmcrnrs` (additive white, its shape in alpha), nine-sliced: its 64×64 quarters as the corners (ornaments top left and bottom right), its middle row and column stretched along the edges |
| Text | 35 in from the panel's left, wrapped 35 from its right; first baseline 45 below the panel's top; 27 from the NPC's line to the first reply, 23 from reply to reply and between wrapped lines; 52 from the last baseline to the panel's bottom |
| Fonts | `Dlg_Base` (`Vamp_Dialog_Base` 18 at 720 lines); a Malkavian's replies in `Dlg_Malk`; replies resting on a feat or discipline in `Dlg_Persuasion`, `Dlg_Seduction`, `Dlg_Intimidate`, `Dlg_Dominate` or `Dlg_Dementation`, in the scheme's colour of that name |
| Colours | the NPC's line gold, about (172, 144, 12); replies light grey, about (192, 192, 192); the last pick, while the NPC answers, dimmer, about (118, 118, 118) |

The NPC's line is shown above the replies when the player asks for it: the left mouse button shows and hides it, and a game option keeps it shown (the viewer's `--dialogue-npc-lines`). A line waiting to be continued (an auto-end or auto-link) shows it with "(press 1 to continue)". The HUD is hidden while talking. Number keys pick a reply.

The scheme's sizes are named for the 4:3 modes 640×480 … 1600×1200; the original takes the size for the tallest of them the screen reaches: at 1280×720, the `_800` size, which the footage's text matches letter for letter. (The HUD's message lines use `HudFont` the same way.)

While the NPC's voice line plays, the replies wait: the box shows the NPC's line (if shown) and the player's last pick, numbered as it was offered and dimmed; footage of the original shows the same. A number key cuts the line short (the DLL's `dlg_interrupt`). A line that ends or leads on by itself does so when its voice ends; without a voice it waits for "(press 1 to continue)".

**Camera.** The NPC turns to the player and the camera flies from the player's eyes to the NPC's camera shot (`default_camera`; `DialogDefault`: a close-up of the face at 40 degrees); the HUD fades out as it flies and the dialogue box fades in once it is there and has something to show. When the talk ends the camera flies back to the player's eyes. See [formats/camera_shots.md](formats/camera_shots.md).

**Fades**, measured on footage of the original (the blood emblem's red and the box's corner, at 20 frames a second): a conversation fades the HUD out linearly over 2 seconds, from its start (the killer's: 16.1 s to 18.1 s); the box fades in over 0.8 seconds once it has something to show, which with the NPC's line hidden is after the NPC's first line (18.1 s to 18.9 s). After the talk the box fades out over 0.8 seconds, showing what it last showed, and the HUD comes back at the same 2-second rate.

Replies are picked with the number keys only: the original has no mouse selection (checked in the game), and the left mouse button only shows and hides the NPC's line. OpenBL keeps it that way for now.

Not yet: the `[P]`/`[S]` markers from `vdata/system/dialog.txt` (unconfirmed on screen); the replies fading in after the NPC's line (footage of the Red Spot clerk shows them brightening from dim).

Not yet: the weapon and discipline icons, the stealth meter and the infobar icons (`materials/hud/infobar_icons`), the dialogue box (`hud/dialogfrmcrnrs`, `dialogfrmedgs`), the inventory, character sheet and other screens.

## Character sheet

The original's "character editor": `C` opens it on its Sheet tab, `L` on its Quest Log (`cfg/default.cfg`: `+chareditor`, `+questlog`); Escape or the same key closes it; the mouse picks the tabs. Code: `openbl/ui/character_sheet.hpp`. Its layout is in the client's code, not in a data file (the `resource/*.res` layouts are the menus'), so it is measured on footage of the original at 1280×720. It is a 1024×768 layout stretched to the screen: a 16×16 bubble is drawn 20×15, and every window texture at its own size times 1.25 by 0.9375 (the Feats frame spans 276 pixels for its 220 of art). The art is `materials/interface/charactermaintenance`.

| Part | At 1280×720 |
|---|---|
| Behind | `background` stretched to the screen; the Sheet and Quest Log show it faintly (black at 93%), the Info tab through `cm_fogging` |
| Header | `cm_topbar` across the top (1280×120; its five masks are the Masquerade's, struck through by `cm_masquerade_strike` per violation); the clan's `cm_clan_symbol_<clan>` at (15, 7); the name in `Vamp_MainFont` 20; Humanity's ten bubbles from x 637, 22.4 apart; the tabs Sheet, Info, Quest Log in `Vamp_Small` 14 at x 65, 240, 387 (the open one light blue) |
| Sections | titles in `Vamp_MainFont` 26 over a stretched `cm_divider` (Attributes, Abilities, Disciplines at y 110, 251, 417); column titles in `Vamp_MainFont` 16 |
| Stats | three columns from x 27, 342, 657; a row every 27 lines; the name in `Vamp_Small` 14 (tan), a grey line to x +193, five bubbles from x +206.5, 21.9 apart (`cm_bubble_filled` to the base value, `cm_bubble_bonus` above it, `cm_bubble_empty`) |
| Disciplines | the ones the character has, three to a row (not the blood powers, `Blood_Healing` and `Corpus_Vampirus`) |
| Feats | `featwindow` at (960, 94); Combat, Covert, Mental, Soak with their feats as "Unarmed ~ 1" (feats.txt's sums: `Close_Combat_Brawl`, `Intrusion`, `Soak_vs_Bashing`, …) |
| Help | `infowindow` at (−150, 477): the last stat pointed at, as footage shows it: its group's title and line (`strings.txt` `StatCategoryTitles`, `StatCategoryLine1`, by group 0–6: Physical … Disciplines) in `Vamp_MainFont` 26 and `Vamp_Dialog_Base` 15, what the next dot costs at the right (`client.dll`'s `"%s: %d"` with `strings.txt`'s `CostStrings`: "Cost: N", "Initial Cost: N" from a rating of 0, "Cost: --" at the stat's maximum; costs in [characters.md](scripting/characters.md#experience)), then the stat's name and its `HelpText`. The clans' `<Clan>StatCategoryLine2` lines are not shown there |
| Below | Experience in `experience` at (970.5, 588.8); the buttons Turn AutoLevel On, Accept, Cancel |
| Info tab | `infowindow2` at (30, 141); "Clan: <name>", then the clan's advantage and penalty (`clandoc000.txt`'s `ShortDescription`, `ShortPenaltyDescription`, on the clan's text-only template entry) |
| Quest Log | the regions Santa Monica, Downtown, Hollywood, Chinatown (the one being played lit); Active Quests (`activequestwindow`), Completed and Failed boxes with scroll buttons (`cm_dropdownbutton_up`, turned over for the top ones); a quest is its journal name in green small caps and its state's text, wrapped |

Overlaid on the footage the bubbles, leader lines, frames and titles land within a pixel or two; the Quest Log shows the Romero quest of a save word for word. The name is the original's `name` setting ("unnamed" in `default.cfg`; "Bailey" in the footage is a player's own). The quest boxes show the lines that fit; their arrow buttons scroll them a line at a time (how far the original's move per click is not measured). The viewer's `--python STATEMENT` runs a statement in `__main__` at the start, like the original console's `python` (screenshots: 14 Santa Monica quests given with `FindPlayer().SetQuest`, the Active box scrolled 5 lines). Not yet: the player's model in the background.

### Spending experience

On the Sheet tab a click on a bubble raises its stat to it, a dot at a time while the experience lasts, or lowers it below it, as far as the dots bought since the screen opened go; the Experience box shows what is left. Accept closes the screen keeping the raises and Cancel closes it undoing them; closing it with C or Escape keeps them. Turn AutoLevel On (Off while on) flips the [AutoLevel](scripting/characters.md#autolevel) switch, which Accept applies, spending experience at once. Code: `sim::Advancement` (`openbl/sim/advancement.hpp`), costs and the original's rules in [characters.md](scripting/characters.md#experience). The viewer's `--sheet-clicks X,Y;X,Y` clicks the open sheet at 1280×720 points, one a frame (screenshots: with 8 experience, Strength 1 → 2 and Brawl 0 → 1 leave 1, and Firearms reads "Initial Cost: 3"). Not confirmed against the original: whether a dot just bought can be taken back, and whether closing the screen without Accept keeps the raises.

## Inventory

`I` opens and closes it (`slot6`, "General Inventory"), Escape or Exit closes it. Code: `openbl/ui/inventory.hpp`. Measured on footage of the original at 1280×720; the game stays in view behind it.

| Part | At 1280×720 |
|---|---|
| Category | its icon (`hud/catagory_icons/<meleeweapons, rangedweapons, thrownweapons, armors, generalinven>`) at (96, 0), 96×90, between barter's cycle buttons (`hud/barter_loot/bart_catcycle_l_up`, `_r_up`; `_dwn`, lit red, under the mouse) at (40, 15) and (193, 15). Only categories with items; an item's category is the first word of its `item_type` (`weapon_melee`, `weapon_firearm`, `weapon_thrown`, `armor`, `generic` and `bloodpack`; one that is only `hidden`, as `item_w_unarmed`, has none) |
| Tiles | the category's items from (92, 88) down, 105 wide: each its `SpriteData` art (`weapon` when selected, `weapon_s` not; the used 100×64 of a 128×64 texture, all 128 high for armor), the selected one on red in `hud/selectionframe`. Armor art is per clan and sex: the files name Brujah's female pictures (`Armors/BrujahF/Brujah_F_A0`), the game shows the player's (`Armors/GangrelM/Gangrel_M_A0`) |
| Panel | `hud/infowindow` (its art 27..480 × 0..981 of 512×1024) on 447..829 × 48..627; the item's `printname` in `Vamp_MainFont` 26 at (468, 303), its `description` in `Vamp_Plain` 20 from (468, 360), 21 apart |
| Buttons | Equip / Can't Equip, Drop / Can't drop (`is_droppable`), Exit, 123×50 at x 445, 579, 713, y 642, in `buttonmid`'s frame; a disabled one grey |

Not yet: the item's `infomodel` turned in the panel's picture (its tile art stands in), a weapon's figures (Brawl Combat Requirement, Damage Potential, Lethality, Feat Adjustment, Base Damage, in yellow above its description), equipping, dropping, the wallet's picture by the money carried.


## Main menu

The viewer opens on it when given game data but no map or save, and Escape opens it over a game (not while talking); the game stops meanwhile, and Escape or Continue goes back. Code: `openbl/ui/main_menu.hpp` (title and buttons), the viewer's `MenuScene` (behind them). Read from `client.dll`'s `CVMainMenu` and measured on footage of the original at 1280×720.

**Behind it.** `resource/MainMenuParticles.txt` gives the camera (`camera_fov` 50, horizontal at 4:3; `camera_near` 2; `camera_rotation` −4, degrees a second about the vertical), the skybox (`default_skybox` `MM_Skybox`: dark red smoke with "BLOODLINES" written round it) and the music (`music/Vampire_Theme.mp3`, otherwise `music/Vampire_Theme_Mono.wav`; played again when it ends). Its `Particle` entries (clouds, clan names, embers) are read but never added: the original's loop drops them, so they are not drawn here either. It adds two effects of its own, each placed on the plane 1.5 × `camera_near` in front of the camera:

- `MM_menu_emitter`, a red glow (`MM_menu_fx1`, `d_thaumcast2` sprites, `red 9000`) whose particles start at random points over the label under the mouse, each scaled as it starts by the glow's level times K over the label's area in pixels. The level fades in and out (a quarter second here). `CVMainMenu`'s K is 500; with our particles that is about five times brighter than the footage, so K is 60, measured (mean red over the glow 87 against the footage's 83). Many dim, rotated copies of the sprite make the original's noisy cloud.
- `MM_cursor_emitter`, small rings (`d_target_ring2`) at the mouse, which follow it.

**Title and buttons.** In 1024×768 units scaled by the screen's height: `interface/mainmenu/vtm_title` 636×256 at y 35, centred. Under it (2 below) the buttons, each the widest label plus 20 wide and the font's height plus 4 tall, 2 apart; the labels are centred on the widest one, which puts them 10 left of the middle. Labels are `VMainMenu_BTN_*` from `resource/gameui_english.txt` without the `&`, in the scheme's `MainMenu` font (`Vamp_MainFont` 55 at 720, whose height is its ascent plus descent, 54), colour 168 0 0 at alpha 192, with a black outline one pixel wide (the footage's; the font's pages are white). A sound plays as the mouse comes over a button (`interface/mm_cursor_over.wav`) and on a click (`interface/mm_click_on.wav`).

| Shown | Buttons |
|---|---|
| Before a game | New Game, Load Game, Options, Quit |
| In a game | Continue, Reload, Load Game, Save Game, Options, Main Menu |
| In a game that cannot be saved now | Continue, Reload, Load Game, Options, Main Menu |
| Dead | Reload, Load Game, Main Menu |

When the player dies, the death sign comes first ([signs](#signs)); clicking it away ends the game, leaving the menu as before one (captured). Escape while dead, before that, opens the menu's Dead form, which Escape does not close; that `CVMainMenu`'s Dead buttons belong there is inferred, not seen. New Game starts `sp_tutorial_1` with the `--clan` character until character creation exists; Reload loads the save last loaded, or starts the map again; Main Menu ends the game. Save Game opens the [save menu](#save-game). In a game, New Game, Reload, Main Menu and loading a save ask first, and Quit always does ([confirmations](#confirmations)). Not yet: `mm_cursor_loop.wav` and `mm_cursor_left.wav`, which list a game that cannot be saved or a dead player uses.

## Signs

`client.dll`'s `SignUI` shows `vdata/signs/*.txt`: a `BackgroundImage` (material, `Wide`, `Tall`, optional `XPos`/`YPos`), `TextBlock`s (text, a font per screen width as `Font_640` … `Font_1600` or else `Font`, position, size, `TextRGBA`) and `Rules`: `CloseOnLeftClick`, `MinShowTime` seconds before a click may close it, and `ClientCommand`, run on closing. Code: `openbl/ui/sign.hpp`. Only the death sign is shown so far (`death.txt`: "You've suffered a Final Death." in `ParagraphText` at (134, 50) of a 512×128 background; on closing, `disconnect`, then the [main menu](#main-menu)). Captured in the original at 1280×720, the sign is laid out in 1024×768 units scaled by the screen's height and centred: its frame spans x 452–832, y 333–385, and the text sits where `XPos`/`YPos` put it (here within 2 pixels). `ParagraphText` is not in the shipped schemes, so the text falls back to `HudFont`, which draws it 194 pixels wide against the original's 192. The sign shows at once on death and the crosshair goes. Meanwhile the camera pulls back to third person and circles the body as it burns away to a skeleton, and the screen fades to black under the sign; not yet. Clicking it away runs `disconnect`: the game ends and the main menu is as before a game (New Game, Load Game, Options, Quit), as the capture shows. The viewer's `--hurt AMOUNT[,BITS]` hurts the player at the start (Source's `hurtme`): `--hurt 100` shows the death sign.

## Load game

The main menu's Load Game opens `gameui.dll`'s `CLoadGameDialog` over it (the title stays, the buttons go); Escape or Cancel closes it. Code: the list in `openbl/game/saves.hpp`, the dialog in `openbl/ui/load_dialog.hpp`. The viewer looks in `--save-dir`, else `OPENBL_SAVE_DIR`, else `<game>/<last --mod, or Vampire>/save`; `--load-menu` opens it at start. Saves made with a mod load over that mod (`--mod Unofficial_Patch` for the Unofficial Patch's).

**The list.** Every readable `*.sav` in the folder, and OpenBL's own saves (`*.oblsave`, [formats/openbl_saves.md](formats/openbl_saves.md)) from its user folder, the newest file first (empty or damaged ones are left out), in four columns from the save's header ([formats/saves.md](formats/saves.md)):

| Column | From |
|---|---|
| Saved Game | `userName`: "Auto Save", "Quick Save" or the name the player gave |
| Map | `mapName`'s title in `vdata/system/MapNames_Localized.txt` ("HollyWood (Hub)", "Special( Tutorial )"), else the map's name |
| Elapsed Time | the play time at the end of `comment` ("maps/hw_hub_1.bsp … 00:57") |
| Time Stamp | when the file was written, as `asctime` writes it: "Mon Oct 12 16:06:19 2026" |

A click selects a row; Load game or a second click on the selected row within 0.4 s loads it (in a game, after `GameUI_ConfirmProgress`); the wheel or the arrows scroll. Delete saved game deletes an OpenBL save after `GameUI_ConfirmDelete`; it is dim for the original's, which live in the game's folder. An OpenBL save's Elapsed Time is the whole game's play time; the original's is the map's clock, minutes and seconds, as Source writes its comment.

## Save game

The in-game menu's Save Game opens `gameui.dll`'s `CSaveGameDialog`, laid out by `resource/SaveGameDialog.res` like the load menu (code: `openbl/ui/load_dialog.hpp`, its save mode): the frame 786×414, the help `#GameUI_SaveGameHelp` (four lines, fitted into its 90-unit label, smaller than the load menu's two; the save menu is not measured on footage), the list at (16, 138) 750×230, Delete, Save game and Cancel at y 378. The first row is `#GameUI_NewSavedGame` ("New saved game"): typing while it is selected names the save (a bar after the name); Save game writes a new file, `Vampire-NNN.oblsave` in OpenBL's user folder, named as typed or after the map's title. The other rows are OpenBL's saves; Save game on one overwrites it under its own name after `GameUI_ConfirmOverwrite`. Saving closes the menu. The viewer's `--save-menu` opens it over a game, `--menu-clicks X,Y;...` clicks the menus at 1280×720 points (`--menu-text` types first): a save named "Haven test" written, overwritten after OK, and deleted from the load menu after OK.

## Confirmations

`resource/ConfirmDialog.res` (code: `openbl/ui/confirm_dialog.hpp`): a 536×192 frame centred, `#GameUI_ConfirmTitle` ("Please Confirm") as the load menu's title, the question from (40, 60), OK at (330, 162) and Cancel at (430, 162), 90×24. Escape is Cancel. The questions: `GameUI_ConfirmProgress` (New Game, Main Menu and loading in a game), `GameUI_ConfirmReload`, `GameUI_ConfirmQuit`, `GameUI_ConfirmOverwrite`, `GameUI_ConfirmDelete`. The viewer's `--confirm TOKEN` shows one.

**Layout.** `resource/LoadGameDialog.res` in 1024×768 units stretched to the screen (×1.25 and ×0.9375 at 1280×720), the 786×390 frame centred: the help label at (20, 50), the list at (20, 98) 750×244, Delete (20, 352) 206×24, Load (286, 352) 136×24, Cancel (430, 352) 90×24. From footage: the title `#GameUI_LoadGame` red (163 0 12) centred with its baseline 28 down, `interface/charactermaintenance/cm_divider` under it, the help `#GameUI_LoadGameHelp` in two lines; the list's header 17 high with the columns at 0, 260, 463 and 557, rows 21.3 apart (20 pixels at 720), the selected one dark red (85 16 21); a scroll bar 14.4 wide at the right. Colours are the scheme's: the frame 55 44 37, VGUI's sunken border (`BorderDark` 40 30 21 above and to the left, `BorderBright` 145 128 128 below and to the right), the list 77 63 47, row text 232 221 206, white when selected. Fonts, by text widths on the footage: `Vamp_MainFont` 26 for the title, help and buttons, Tahoma 20 (weight 500) for the rows and Tahoma 16 for the header, about 1.25 times the scheme's sizes for 720.

Not yet: deleting a save (its button is dim; the original asks `#GameUI_ConfirmDelete` first), the scroll bar's thumb, sorting by a column. (The loading screen: [scripting/travel.md](scripting/travel.md#the-loading-screen).)

## Options

The main menu's Options opens `gameui.dll`'s `COptionsDialog` over it: a tab per page, each laid out by its `resource/OptionsSub*.res`, and OK (keep what was changed) and Cancel (or Escape: drop it). Code: `openbl/ui/options_dialog.hpp`, the settings in `openbl/game/options.hpp` with the original's defaults (`cfg/default.cfg`). `--options PAGE` opens it at start (`keyboard`, `mouse`, `audio`, `video`, `visual`, `gameplay`).

**Layout.** Measured on footage at 1280×720: the frame 1000×380 centred, its title `#GameUI_Options` in `BloodNormal` (168 9 9) centred, six tabs 137 wide and 138 apart from (147, 201), 23 high, the active one open onto the page with its name in the footage's yellow (179 172 111); the page from (147, 224) to (1133, 514); OK at (859, 519) and Cancel at (996, 519), 127×22. A page's `.res` units start at the page's inner corner (148, 225), 1.25 × 0.9375 pixels each. Text is `Vamp_MainFont` 26, as in the load menu; the drop-down lists' text Tahoma 20, the sliders' end labels Tahoma 13.

| Control | Drawn (pixels at 720, from the control's `.res` place) |
|---|---|
| Check box | a 14-pixel box 7 in, centred on the control's height, light (160 166 150) with a black tick when set; the label 33 in with its baseline 19 down, yellow when set |
| Slider | the label 5 in, baseline 22 down; a sunken track from 3 in to 6 short of the right, 32 down, with eleven ticks under it; an 11×17 thumb at the value; the end labels under it, 57 down |
| Drop-down list | the label 3 in, baseline 14 down; an 18-high box (32 32 32) 17 down, the choice in it and an arrow at the right; its choices open under it, the current one dark red |
| Note | the label's lines 23 apart, centred on its height |

| Page | Controls |
|---|---|
| Keyboard | `scripts/kb_act.lst`'s 39 actions in a list with each one's key and alternate from `cfg/default.cfg`, the higher key number first (`scripts/kb_keys.lst`: UPARROW before w, a before the comma, as the footage shows); Use Defaults, Set New Key and Clear Key (dim) |
| Mouse | Reverse mouse, Mouse look, Mouse filter; Mouse sensitivity 1 to 20 (default 3: the view turns 0.022° × 3 a pixel) |
| Audio | Volume (made in code, not in its `.res`: placed as in the footage), View Subtitles (`cl_captions`, default off), Environmental Effects, High Quality Audio |
| Video | the note `#GameUI_NotifyVideo`; Resolution; Bump Mapping |
| Visual | the note `#GameUI_NotifyVisual`; Shadows (None, Simple, Complex, Soft); Geometric Detail (Low…High); Combat Effects; Gamma (1.00…3.00, 1.5 as in the footage); Particles (Min…Normal) |
| Gameplay | Auto Renew Disciplines, Show Damage Floaters |

The `.res` files also place controls the footage does not show (Video's Lighting and Image Quality, Visual's Shadow Count); they are left out. The first tab is "Keyboard" (`#GameUI_Keyboard`, Steam's text); the footage's "Controls" is from GOG's copy of `gameui_english.txt`, which differs there.

**What OK changes in OpenBL.** The mouse (sensitivity and Reverse mouse turn the view), the volume (every sound) and View Subtitles (the NPC's line stays in the dialogue box, as `--dialogue-npc-lines` makes it). The rest is kept but not used yet: Mouse look and filter, the audio quality and effects, the resolution and bump mapping, the visual settings and the gameplay options. Settings last for the run: they are not saved yet.

## Character creation

New Game starts `client.dll`'s character creation wizard (`CharGenWizard`) over `vdata/system/charcreatewizard.txt`, then the character sheet in its creation mode; Accept starts `sp_tutorial_1` with the character made. The stats it leads to are in [scripting/characters.md](scripting/characters.md#creation). Code: `openbl/game/wizard.hpp` (the logic), `openbl/ui/wizard_screen.hpp` (its pop-ups), `openbl/ui/character_sheet.hpp` (creation mode). The viewer's `--create` starts it, `--wizard-picks 1,2,...` answers its pop-ups by number and `--accept NAME` then names the character and accepts it (screenshots: answering 1 throughout and accepting starts the tutorial with a Brujah, Celerity on the HUD).

**Pop-ups.** The file's groups (`Strings/PopUpGroups`: `Trait_Popups`, the two `Trait_*_Winner_Popups`, `Clan_Popups`, the help groups, `Misc_Popups`) are sections of `Popup`s, each with a background (`Bkg_Image`), its text's region and up to five `Action`s (answers and buttons) in 1024×768 units. A section's `Defaults` fill in what a pop-up leaves out: values by key, blocks (`Region`, `Action`) by their position, merged the same way. An answer is shown if it has text and its `Trait_Prereq`s hold (two answers can share a place: the Combat questions' first answer is another once Combat has been chosen); `KeyLookup` gives the number key that picks it.

**Answers.** An answer sets the gender (`SetGenderMale`/`Female`), counts its `Trait` (Combat, Non-Combat, Social, Stealth, Intellect, Unarmed, Armed, Ranged), picks a clan (`CharTemplate`) or, with `ProcessTraitChoices`, re-orders the traits (below); `EndCharGenWiz` ends the wizard; a ticked `IsCheckBox` ("Do not show help text.") acts as the pop-up goes. Its `Next` names the next pop-up: among those of that name that can show, one not shown yet, else any, at random; if none of that name can show, its section's `NextSection`. A pop-up can show if its clan (`CharTemplate`) is the one chosen, its `Trait_Prereq`s hold, with `Order_Prereqs` each answer's trait is first or second in its combination and has been chosen, and with `Clan_Prereqs` its answers offer both clans the traits picked. A section counts the pop-ups it shows; at its `MaxCount`, or when the next name has nothing left to show, re-ordering sends the wizard to its `NextSection` instead.

**Ordering and clans.** Traits sort by how often they were chosen (the original's comparator never says "equal", so ties fall as MSVC's `qsort` leaves them for eight or fewer: its "shortsort"). The first `TraitOrdering` whose combination puts its `Trait` at its `Index` (and whose prerequisites hold) gives four slots, a combination's trait at an index each; with three or more, each clan of `Clan_Tables` scores, for each of its Primary, Secondary and Tertiary traits that is among the first three slots (and chosen), `ConnectionScores` for that slot and that rank. The two best (the first of equals) are asked between (`Clan_Chooser`); a lead of more than 5 leaves only the best. Answering 1 throughout gives what footage of the original shows: male, Combat, Social, Unarmed, Combat, Unarmed, then Brujah or Gangrel; Brujah, his help (`Help_Popup0b`, "You have been embraced by the Brujah clan…"), and the help of the sheet's parts.

**The screens.** A pop-up's `Bkg_Image` (`Interface/Pop_Ups/Pop_Up_N`, 512×512) is stretched over the screen: `Pop_Up_1` is the questions' frame on black with red ornaments, the help pop-ups' images are a frame and a red highlight around the part of the sheet they explain, over the sheet. Its text is `Vamp_Dialog_Base` 15 from its `TextRegion`'s corner, wrapped to its width; answers are the same font in their `Region`s, a `UsesBorder` button over `interface/pop_ups/pop_up_button` with its text centred, the check box a light square with its label in `Copperplate` (`Vamp_Small`). A click or the answer's number picks it. Footage of the original and ours line up (the questions, `Help_Popup1` on black, the Attributes help over the sheet).

**The sheet in creation.** Measured on footage: the header's "Name:" in yellow (248 216 56) with the name typed after it (clicking the field takes the keyboard; Enter or a click elsewhere ends it), no Masquerade title; the tabs Base and Sheet. Base: the street through `cm_fogging`, the titles Clan and Gender over lists (71…618, at 194 and 288, 23 high) that open their choices under them; the original's are plain white Windows-style lists with `cm_dropdownbutton_up` at the right and a blue highlight, OpenBL's darker to suit the game: a dark fill with a thin beige edge, beige text and arrow, the chosen entry in dark red (Brujah … Ventrue; Male, Female: a choice starts the character again with that clan or gender), the clan's `clandoc` description in `infowindow3` at (24, 428), and Next (to the Sheet tab). Sheet: as in the game, a bubble raising its stat to it (or lowering it below it) with the group's points, the description box's "Remaining Points: N" in the cost's place, and the buttons Turn AutoLevel On, Reset Stats, Accept and Cancel (1000…1259, at 622, 652 and 682, 23 high); Reset Stats and Cancel ask first (`Misc_Popup_WarnResetStats`, `Misc_Popup_WarnCancel`), Accept without a name says so (`Misc_Popup_NoName`).

Not yet: the character standing on the Base tab's street (the player's model), Turn AutoLevel On, the clans' feat bonuses on the sheet (Brujah's +1 to Brawl shows Unarmed 4 in the original, 3 here), and the loading screen before the wizard (the original loads a map with its tips).

## Barter

A vendor's dialogue opens it with `npc.StartBarter(G.Story_State, vendor_state[, special])`: the inventory screen with the vendor's goods. The vendor is the one in `vendors.txt` named as the NPC's targetname (`Slater`); `--barter VENDOR` opens one at stage 0. Code: the rules in `openbl/game/barter.hpp`, the screen in `openbl/ui/inventory.hpp`.

- **Stock:** the vendor's items that are not `AmmoOnly`, with `MinStage` up to the stage and `MinVendorState` up to the vendor state, each once (Slater at stage 0: the Anaconda, the Mac-10, the sledgehammer and light leather).
- **Prices:** the item's `worth` times `rules_tables.txt`'s `Barter_Buy_Adjustment` (buying) or `Barter_Sell_Adjustment` (selling) at Haggle − 1, rounded: 1.8 and 0.5 at Haggle 1, 1 at 10 (the Anaconda, worth 250: 450 and 125).
- **Buying and selling:** Buy (disabled when the money carried is short) moves the item to the player and takes its price; Sell gives its sell price and the item goes; an item that is not droppable is Can't Sell.

| Part | At 1280×720 |
|---|---|
| Vendor column | the stock as tiles from x 1093 down, under the vendor's `VendorImage` at (1093, 0), 96×90 (the cash register, `hud/catagory_icons/cashregister`, drawn once) |
| Money | `UI_Wallet_Strings[0]` and ` $N` in `Vamp_Ammo` 24 at weight 900 (the only weight it has; `Vamp_MainFont` has no digits), yellow (250, 224, 40), centred at x 642, baseline 25 |
| Price | `Value: $p` above the description: the buy price for the vendor's item, the sell price for the player's |
| Buttons | Buy / Sell / Can't Sell in Equip's place |

Not yet: `StartBarter`'s third argument (the special offer), vendors' ammunition (`AmmoOnly` items sold as ammunition), the stock running out, weapons' figures.
