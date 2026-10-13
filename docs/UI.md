# In-game UI

How the original's UI is put together, and how OpenBL draws it (`render::UiRenderer` in `src/render`, the HUD in `src/ui`). Reference footage: frames of the original at 1280×720 (`docs/gameplay_footages`, not in the repository).

## Drawing

The UI is drawn after the 3D frame, in screen pixels from the top left. Everything is a textured quad: images of the game's UI materials, solid fills, and glyphs from its bitmap fonts. Quads are drawn in the order given, one draw per run with the same texture.

**Materials.** The HUD materials (`materials/hud/...`) are `UnlitGeneric` with `$translucent`, `$vertexcolor`, `$vertexalpha` and `$ignorez`: the texture times a colour, alpha-blended over everything. `$additive` materials are added instead. Colours stay gamma-encoded, as everywhere in OpenBL's rendering.

**Fonts.** The UI scheme, `resource/trackerscheme.res`, names every font the UI uses, once per screen width: `Dlg_Base_640` is `Vamp_Dialog_Base` 15 pixels tall at weight 900, with `_800`, `_1024`, `_1280` and `_1600` variants growing with the screen. OpenBL takes the variant for the widest of those widths the screen reaches (the plain name if the scheme has no variants), and its bitmap font file is the face in lowercase with spaces as underscores, the height in two digits, the weight in three and `000`: `materials/fonts/vamp_dialog_base_15_900_000.fnt` ([formats/fonts.md](formats/fonts.md)). If that exact size is missing, the nearest within four pixels is used. The scheme also holds the UI's colours (`Dlg_Persuasion` blue, `Dlg_Seduction` pink, `Dlg_Intimidate` green, …; its alpha counts transparency, so 0 is opaque).

The client code names some fonts too: `HudFont` for HUD text, `Dlg_Base` and the persuasion, seduction, dominate, dementation and intimidate fonts for dialogue (`Dlg_Malk` for Malkavians), `Font_640` … `Font_1600` for signs.

**Text.** A glyph is drawn at its pixel size, its top `y_offset` above the baseline, and the pen moves on by its width and one pixel. Spaces move it by a third of the line height: the font files map the space to a placeholder glyph. Both rules are provisional until text is compared with the original letter by letter.

## The HUD

The original's HUD at 1280×720: on the left the health bar in its frame, the current weapon's icon in the frame's top ring and an emblem in its bottom ring; on the right the blood bar, with the active discipline's orb at the bottom and the hotkeyed discipline's name below; a status line at the top left ("FORTITUDE (1)"); a small crosshair in the middle.

Its art is in `materials/hud/new_ui`. Positions are not in any data file (the client code places them), so they are measured from the footage, against the art's alpha:

| Art | Texture | Measured |
|---|---|---|
| `healthbarframe`, `bloodbarframe` | 128×1024 | art in rows 230–830; health tube inside x 19–35, blood tube x 90–106; bottom rings centred at (57, 770) and (64, 765) |
| `healthbarfill`, `bloodbarfill` | 64×512 | opaque x 21–42, rows 50–470 |
| `healthbariconbg`, `bloodbariconbg` | 128×128 | a circle 95 pixels across |

On a 720-line screen the frames are drawn at 0.92 of their texture size, their art's bottom 11 lines above the screen's bottom and the tubes' middles 28 lines in from the sides; everything scales with the screen height. Overlaid on the footage, the left frame matches to a pixel or two.

**Bars.** Blood fills its tube from the bottom with the blood pool over its maximum (the character sheet's `BloodPool` and `BloodPool_Max`), showing the bottom of the fill art. The health fill art is a colour scale, teal at the top and red at the bottom; a full bar in the footage is solid teal, so the bar takes the scale's colour at its level. Health is full until the player can be hurt.

**Crosshair.** `hud/crosshairs/unarmed` at its own size (scaled with the screen height), or `crosshair_interactive` when what the player looks at within use reach can be used (`World::use_target`, `Entity::can_use`): doors that open on use, buttons, switches, door knobs, doors to other maps.

**Messages.** Script output (`print` statements) and events (entering a map) show at the top left in `HudFont` for six seconds, fading over the last, six lines at most.

Not yet: the weapon and discipline icons, the stealth meter and the infobar icons (`materials/hud/infobar_icons`), the dialogue box (`hud/dialogfrmcrnrs`, `dialogfrmedgs`), the inventory, character sheet and other screens.
