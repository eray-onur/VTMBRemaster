#pragma once

// Bitmap fonts (materials/fonts/<face>_<size>_<weight>_<style>.fnt). Glyph
// images live in page textures <font>-page0, -page1, ..., which are ordinary
// .vmt/.tth materials in the same folder. See docs/formats/fonts.md.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace openbl::formats {

struct FntGlyph {
    // Small per-glyph values: 8 rows of left and 8 of right extents (perhaps),
    // then the left bearing (byte 16) and the width without the bearings (17).
    std::array<std::uint8_t, 18> unknown{};
    std::uint16_t unknown2 = 0;              // Its low byte the right bearing.
    std::int16_t y_offset = 0;               // Top of the glyph relative to the baseline (negative = above).
    std::int16_t y_bottom = 0;               // Its bottom: 3 for descenders, -8 for an apostrophe.
    std::int16_t page = 0;                   // Page texture index.
    std::int16_t width = 0;                  // Pixel width; matches the texture rectangle.
    std::array<float, 4> uv{};               // u0, v0, u1, v1 on the page texture.
    // The space before the glyph's pixels and after them, as Windows' A and
    // C widths: signed.
    int left_bearing() const { return static_cast<std::int8_t>(unknown[16]); }
    int right_bearing() const { return static_cast<std::int8_t>(unknown2 & 0xff); }
    // How far it moves the pen.
    int advance() const { return left_bearing() + width + right_bearing(); }
};

struct FntPage {
    std::int32_t width = 0, height = 0;
    std::int32_t unknown = 0; // 16, 32, 48, ...
};

struct FntFile {
    // Size-related values: [1] the ascent and [2] the descent, which add up to
    // the font's size (Vamp_MainFont 26: 20 + 6); [4] the line height.
    std::array<std::int32_t, 5> header{};
    std::array<std::uint8_t, 256> char_map{}; // Character code -> glyph index.
    std::vector<FntGlyph> glyphs;
    std::vector<FntPage> pages; // Page textures are named <font file name>-page<N>.

    const FntGlyph* glyph_for(unsigned char c) const {
        const std::size_t g = char_map[c];
        return g < glyphs.size() ? &glyphs[g] : nullptr;
    }
};

// Throws FormatError.
FntFile parse_fnt(std::span<const std::byte> data);

} // namespace openbl::formats
