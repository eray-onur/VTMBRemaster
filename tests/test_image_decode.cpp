#include "openbl/formats/error.hpp"
#include "openbl/formats/image_decode.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

using namespace openbl::formats;

namespace {

std::vector<std::byte> raw(std::initializer_list<int> values) {
    std::vector<std::byte> out;
    for (int v : values) {
        out.push_back(static_cast<std::byte>(v));
    }
    return out;
}

std::vector<std::uint8_t> pixel(const std::vector<std::uint8_t>& rgba, std::size_t i) {
    return {rgba.begin() + static_cast<std::ptrdiff_t>(i * 4), rgba.begin() + static_cast<std::ptrdiff_t>(i * 4 + 4)};
}

using Px = std::vector<std::uint8_t>;

} // namespace

TEST_CASE("DXT1 four-color block") {
    // c0 = red (0xF800), c1 = blue (0x001F); row 0 uses indices 0,1,2,3.
    const auto block = raw({0x00, 0xF8, 0x1F, 0x00, 0b11100100, 0, 0, 0});
    const auto rgba = decode_to_rgba8(VtfFormat::DXT1, block, 4, 4);
    CHECK(pixel(rgba, 0) == Px{255, 0, 0, 255});
    CHECK(pixel(rgba, 1) == Px{0, 0, 255, 255});
    CHECK(pixel(rgba, 2) == Px{170, 0, 85, 255});
    CHECK(pixel(rgba, 3) == Px{85, 0, 170, 255});
    CHECK(pixel(rgba, 15) == Px{255, 0, 0, 255});
}

TEST_CASE("DXT1 three-color block with transparency") {
    // c0 <= c1 selects 3-color mode; index 3 is transparent black.
    const auto block = raw({0x1F, 0x00, 0x00, 0xF8, 0b11100100, 0, 0, 0});
    const auto rgba = decode_to_rgba8(VtfFormat::DXT1, block, 4, 4);
    CHECK(pixel(rgba, 2) == Px{127, 0, 127, 255});
    CHECK(pixel(rgba, 3) == Px{0, 0, 0, 0});
}

TEST_CASE("DXT5 interpolated alpha") {
    // a0 = 255, a1 = 0 (8-alpha mode); pixel 0 uses index 0, pixel 1 index 1, pixel 2 index 2.
    const auto block = raw({255, 0, 0b10001000, 0, 0, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0});
    const auto rgba = decode_to_rgba8(VtfFormat::DXT5, block, 4, 4);
    CHECK(pixel(rgba, 0) == Px{255, 255, 255, 255});
    CHECK(pixel(rgba, 1)[3] == 0);
    CHECK(pixel(rgba, 2)[3] == 218);
}

TEST_CASE("DXT images smaller than a block") {
    const auto block = raw({0x00, 0xF8, 0x00, 0xF8, 0, 0, 0, 0});
    const auto rgba = decode_to_rgba8(VtfFormat::DXT1, block, 2, 1);
    CHECK(rgba.size() == 8);
    CHECK(pixel(rgba, 1) == Px{255, 0, 0, 255});
}

TEST_CASE("Uncompressed formats") {
    CHECK(decode_to_rgba8(VtfFormat::BGR888, raw({1, 2, 3}), 1, 1) == Px{3, 2, 1, 255});
    CHECK(decode_to_rgba8(VtfFormat::BGRA8888, raw({1, 2, 3, 4}), 1, 1) == Px{3, 2, 1, 4});
    CHECK(decode_to_rgba8(VtfFormat::RGBA8888, raw({1, 2, 3, 4}), 1, 1) == Px{1, 2, 3, 4});
    CHECK(decode_to_rgba8(VtfFormat::ABGR8888, raw({1, 2, 3, 4}), 1, 1) == Px{4, 3, 2, 1});
    CHECK(decode_to_rgba8(VtfFormat::RGB565, raw({0x00, 0xF8}), 1, 1) == Px{255, 0, 0, 255});
    CHECK(decode_to_rgba8(VtfFormat::IA88, raw({9, 7}), 1, 1) == Px{9, 9, 9, 7});
    CHECK(decode_to_rgba8(VtfFormat::BGR888_BlueScreen, raw({255, 0, 0}), 1, 1) == Px{0, 0, 255, 0});
    // Signed dudv bytes (0, -1, +127, -128), biased like a normal map.
    CHECK(decode_to_rgba8(VtfFormat::UVWQ8888, raw({0, 255, 127, 128}), 1, 1) == Px{128, 127, 255, 0});
}

TEST_CASE("DXT colours as floats keep a block's in-between colours at their thirds") {
    // c0 = 24 24 24 (0x18C3), c1 = 16 16 16 (0x1082): a block of a dark sky.
    const auto block = raw({0xC3, 0x18, 0x82, 0x10, 0b11100100, 0, 0, 0});
    const auto bytes = decode_to_rgba8(VtfFormat::DXT1, block, 4, 4);
    const auto rgb = decode_to_rgb_float(VtfFormat::DXT1, block, 4, 4);
    REQUIRE(rgb.size() == 48);
    // The bytes round the two between down; the floats do not.
    CHECK(pixel(bytes, 2) == Px{21, 21, 21, 255});
    CHECK(pixel(bytes, 3) == Px{18, 18, 18, 255});
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(rgb[0 * 3 + c] == 24.0f);
        CHECK(rgb[1 * 3 + c] == 16.0f);
        CHECK(rgb[2 * 3 + c] == doctest::Approx(64.0 / 3.0));
        CHECK(rgb[3 * 3 + c] == doctest::Approx(56.0 / 3.0));
    }
    // The ends the other way round: one colour half way, and black.
    const auto three = decode_to_rgb_float(VtfFormat::DXT1, raw({0x82, 0x10, 0xC3, 0x18, 0b11100100, 0, 0, 0}), 4, 4);
    CHECK(three[2 * 3] == 20.0f);
    CHECK(three[3 * 3] == 0.0f);
    // A picture stored whole: its bytes.
    CHECK(decode_to_rgb_float(VtfFormat::BGR888, raw({1, 2, 3}), 1, 1) == std::vector<float>{3.0f, 2.0f, 1.0f});
    CHECK_THROWS_AS(decode_to_rgb_float(VtfFormat::DXT1, raw({0, 0, 0}), 4, 4), FormatError);
}

TEST_CASE("Decode rejects short input and unsupported formats") {
    CHECK_THROWS_AS(decode_to_rgba8(VtfFormat::DXT1, raw({0, 0, 0}), 4, 4), FormatError);
    CHECK_THROWS_AS(decode_to_rgba8(VtfFormat::RGBA8888, raw({0, 0, 0, 0}), 2, 1), FormatError);
    CHECK_THROWS_AS(decode_to_rgba8(VtfFormat::P8, raw({0}), 1, 1), FormatError);
}
