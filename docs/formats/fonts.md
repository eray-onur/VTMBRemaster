# Bitmap fonts (`.fnt`)

UI fonts are pre-rendered bitmap fonts in `materials/fonts/`, one file per face, size and weight (`tahoma_07_000_000.fnt`, `times_new_roman_86_900_000.fnt`; 141 in the Steam release). Glyph images live in **page textures** named `<font file name>-page<N>` (ordinary `.vmt` + `.tth`/`.ttz` in the same folder). `fontlist.txt` lists the fonts. Parser: `openbl/formats/fnt.hpp`.

## Layout

| Offset | Contents |
|---|---|
| 0 | `i32` page count (1–9) |
| 4 | `i32` offset of the footer |
| 8 | `i32` 1 |
| 12 | five `i32` size values; the second is the point size, the others look like ascent and line heights (not pinned down) |
| 32 | `i32` offset of the glyph table, always 292 |
| 36 | 256 bytes: glyph index for each character code (unmapped characters point at a default glyph) |
| 292 | 44-byte glyphs, up to the footer |
| footer | one `{i32 width, i32 height, i32, i32 0}` per page, then page names |

**Glyph** (44 bytes):

| Offset | Field |
|---|---|
| 0 | 18 bytes of small per-glyph values; not decoded (perhaps per-row extents) |
| 18 | `u16`, 0–255; not decoded |
| 20 | `i16` vertical offset of the glyph's top from the baseline (negative = above) |
| 22 | `i16` its bottom (3 for descenders such as `g`, −8 for an apostrophe): with the top, the glyph's height on its page |
| 24 | `i16` page index |
| 26 | `i16` pixel width: matches the texture rectangle for all 26,524 glyphs |
| 28 | `f32` u0, v0, u1, v1 on the page texture |

**Page names.** The names stored after the page sizes are unreliable: a two-page font stores `…-page1` followed by a garbled `…-page2`. The page textures that exist always follow the `<font>-page<N>` pattern, which is evidently how the engine finds them. All 141 fonts have every page.

**Header.** In `vamp_dialog_base_15_900_000` the five values are 5, 12, 2, 12, 15: the last is the font's height (the scheme's `tall`), the second its ascent. The 18 glyph bytes before the `u16` look like 8 rows of left extents and 8 of right extents, then the left bearing (byte 16, signed: `Vamp_Small`'s `y` overhangs to the left, −1) and the advance without it (byte 17, the pixel width except for glyphs that overhang, such as `y`). The space maps to a placeholder glyph (the same as `.`).

**Which font the UI uses** is decided by the UI scheme ([UI.md](../UI.md#drawing)).

**Spacing,** fitted to nine lines of the original's dialogue at 1280×720 (`Vamp_Dialog_Base` 18): a glyph is drawn at the pen, and the pen moves on by its left bearing, its pixel width and one pixel; a space moves it by a third of the line height (6 pixels). Every line's width comes out within 4 pixels, and the text overlaid on the footage matches letter for letter.

**Sizes past the files** (OpenBL's). The UI asks for a face at a size scaled with the screen's height (the character sheet's Tahoma is 16 at 720 lines), and takes the file of that size, or the nearest within 4. The files stop at a face's largest: Tahoma's is 28, which a screen of about 1440 lines already passes. Beyond 4 off, OpenBL takes the nearest file there is and draws its glyphs, spacing and metrics scaled up to the size asked for. Before, such text was not drawn at all; on a tall window the character sheet showed its clan and gender boxes empty. A size within 4 is drawn from its file as it is, pixel for pixel. Code: `UiRenderer::face`, `UiFont::scale`.
