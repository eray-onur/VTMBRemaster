#pragma once

#include "openbl/formats/vtf.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace openbl::formats {

bool can_decode_to_rgba8(VtfFormat format);

// Decodes one image into tightly packed 8-bit RGBA, row-major, top row first.
// Used by tools and tests; the renderer uploads block-compressed data as is.
// Throws FormatError for unsupported formats or too little input.
std::vector<std::uint8_t> decode_to_rgba8(VtfFormat format, std::span<const std::byte> data, std::uint32_t width,
                                          std::uint32_t height);

// Decodes one image's colours into floats, three a pixel, in levels of 255,
// row-major, top row first. A block-compressed picture's colours between a
// block's two ends are kept at their thirds (or half), fractions and all, as
// a GPU has them near enough, where decode_to_rgba8 rounds them down to
// whole levels: over a picture as dark as the game's skies that rounding is
// a hundredth of the value and more (render/sky_repair.hpp). The ends stay
// the whole levels their repeated bits give, as a GPU's are: with them as
// fractions of 31 and 63 a sky came out 0.2 to 0.5 of a level brighter than
// the GPU draws the stored one, and so it is within 0.23. Throws as
// decode_to_rgba8.
std::vector<float> decode_to_rgb_float(VtfFormat format, std::span<const std::byte> data, std::uint32_t width,
                                       std::uint32_t height);

} // namespace openbl::formats
