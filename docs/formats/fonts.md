# Bitmap fonts (`.fnt`)

UI fonts are pre-rendered bitmap fonts in `materials/fonts/`, one file per face, size and weight (`tahoma_07_000_000.fnt`, `times_new_roman_86_900_000.fnt`; 141 in the Steam release). Glyph images live in **page textures** named `<font file name>-page<N>` (ordinary `.vmt` + `.tth`/`.ttz` in the same folder). `fontlist.txt` lists the fonts. Parser: `openbl/formats/fnt.hpp`.

## Layout

| Offset | Contents |
|---|---|
| 0 | `i32` page count (1–9) |
| 4 | `i32` offset of the footer |
| 8 | `i32` 1 |
| 12 | five `i32` size values; the second is the ascent, the third the descent (together the size in the file's name in 103 of the 141 fonts) and the last the line height; the first and the fourth are not pinned down |
| 32 | `i32` offset of the glyph table, always 292 |
| 36 | 256 bytes: glyph index for each character code (unmapped characters point at a default glyph) |
| 292 | 44-byte glyphs, up to the footer |
| footer | one `{i32 width, i32 height, i32, i32 0}` per page, then page names |

**Glyph** (44 bytes):

| Offset | Field |
|---|---|
| 0 | 16 bytes of small per-glyph values; not decoded (perhaps 8 rows of left and 8 of right extents) |
| 16 | `i8` left bearing: Windows' A width |
| 17 | `u8` the width without the bearings (the pixel width except for glyphs that overhang) |
| 18 | `i8` right bearing: Windows' C width; then a zero byte |
| 20 | `i16` vertical offset of the glyph's top from the baseline (negative = above) |
| 22 | `i16` its bottom (3 for descenders such as `g`, −8 for an apostrophe): with the top, the glyph's height on its page |
| 24 | `i16` page index |
| 26 | `i16` pixel width: matches the texture rectangle for all 26,524 glyphs |
| 28 | `f32` u0, v0, u1, v1 on the page texture |

**Page names.** The names stored after the page sizes are unreliable: a two-page font stores `…-page1` followed by a garbled `…-page2`. The page textures that exist always follow the `<font>-page<N>` pattern, which is evidently how the engine finds them. All 141 fonts have every page. **A page is a material, not a texture**: its `.vmt`'s `$basetexture` may be another font's page. The Unofficial Patch's sizes for tall screens are made so (`tahoma_28_500_000-page0.vmt` draws `Tahoma_25_500_000-page0`, and has no texture of its own). Until 2026-12-24 OpenBL read the texture by the page's name, so with the patch at 2560×1600 the dialogs had no text. A glyph is as tall as its bottom less its top; its share of the page gives the same in the original's fonts, but not on a borrowed page. A font none of whose pages can be read is passed over for the next nearest size.

**Header.** In `vamp_dialog_base_15_900_000` the five values are 5, 12, 2, 12, 15: ascent 12, descent 2, line height 15. The line height equals the size in the file's name (the scheme's `tall`) here and in 22 other fonts; in 90 it is 1 to 3 more. The space maps to a placeholder glyph (the same as `.`).

**Which font the UI uses** is decided by the UI scheme ([UI.md](../UI.md#drawing)).

**Spacing.** A glyph is drawn its left bearing past the pen, and the pen moves on by the left bearing, the pixel width and the right bearing, all three from the glyph's record (`vguimatsurface.dll` `0x100166b0`, `GetCharABCwide`). A space moves it by its placeholder glyph's three (6 pixels in `Vamp_Dialog_Base` 18, 5 in `Vamp_MainFont` 20). The loading screen's text laid over footage at 1280×720 matches letter for letter, as nine lines of dialogue did. OpenBL first took one pixel for the right bearing, fitted to the dialogue, whose glyphs mostly have 1; faces with 0 or −1, `Vamp_MainFont` above all, came out a tenth too wide.

**Sizes past the files** (OpenBL's). The UI asks for a face at a size scaled with the screen's height (the character sheet's Tahoma is 16 at 720 lines), and takes the file of that size, or the nearest within 4. The files stop at a face's largest: Tahoma's is 28, which a screen of about 1440 lines already passes. Beyond 4 off, OpenBL takes the nearest file there is and draws its glyphs, spacing and metrics scaled up to the size asked for. Before, such text was not drawn at all; on a tall window the character sheet showed its clan and gender boxes empty. A size within 4 is drawn from its file as it is, pixel for pixel. Code: `UiRenderer::face`, `UiFont::scale`.
