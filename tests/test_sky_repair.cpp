#include "openbl/formats/image_decode.hpp"
#include "openbl/formats/tth.hpp"
#include "openbl/formats/vtf.hpp"
#include "openbl/render/sky_repair.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

using namespace openbl;

namespace {

// Six pictures of `size` texels a side, each texel from `colour(face, x, y)`.
template <class Colour>
std::array<render::SkyPicture, 6> sky(std::uint32_t size, bool compressed, Colour&& colour) {
    std::array<render::SkyPicture, 6> faces;
    for (std::size_t f = 0; f < 6; ++f) {
        faces[f].size = size;
        faces[f].compressed = compressed;
        faces[f].rgb.resize(std::size_t{size} * size * 3);
        for (std::uint32_t y = 0; y < size; ++y) {
            for (std::uint32_t x = 0; x < size; ++x) {
                const std::array<float, 3> c = colour(f, x, y);
                for (std::size_t k = 0; k < 3; ++k) {
                    faces[f].rgb[(std::size_t{y} * size + x) * 3 + k] = c[k];
                }
            }
        }
    }
    return faces;
}

std::array<float, 3> unit(const std::array<float, 3>& d) {
    const float length = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    return {d[0] / length, d[1] / length, d[2] / length};
}

float brightness(const float* c) {
    return render::kSkyLuma[0] * c[0] + render::kSkyLuma[1] * c[1] + render::kSkyLuma[2] * c[2];
}

} // namespace

TEST_CASE("Sky repair: a point of a face, its direction, and the face past its edge") {
    constexpr float kSize = 64.0f;
    for (std::size_t f = 0; f < 6; ++f) {
        // A point of the face comes back as itself.
        const render::SkyPoint in = render::sky_point(render::sky_direction(f, 11.5f, 40.5f, kSize), kSize);
        CHECK(in.face == f);
        CHECK(in.x == doctest::Approx(11.5f));
        CHECK(in.y == doctest::Approx(40.5f));
        // One past each edge lies on another face, on the same line from the middle.
        for (const auto& [x, y] : {std::pair{-1.5f, 20.0f}, {65.5f, 20.0f}, {20.0f, -1.5f}, {20.0f, 65.5f}}) {
            const std::array<float, 3> d = unit(render::sky_direction(f, x, y, kSize));
            const render::SkyPoint out = render::sky_point(d, kSize);
            CHECK(out.face != f);
            CHECK(out.x > 0.0f);
            CHECK(out.x < kSize);
            CHECK(out.y > 0.0f);
            CHECK(out.y < kSize);
            const std::array<float, 3> back = unit(render::sky_direction(out.face, out.x, out.y, kSize));
            CHECK(back[0] == doctest::Approx(d[0]).epsilon(0.0001));
            CHECK(back[1] == doctest::Approx(d[1]).epsilon(0.0001));
            CHECK(back[2] == doctest::Approx(d[2]).epsilon(0.0001));
        }
    }
    // Past the right face's top row is the top face, past its bottom row the bottom one.
    CHECK(render::sky_point(render::sky_direction(0, 32.0f, -2.0f, kSize), kSize).face == 4);
    CHECK(render::sky_point(render::sky_direction(0, 32.0f, 66.0f, kSize), kSize).face == 5);
}

TEST_CASE("Sky repair: the squares the compression's rounding makes go, and the mean stays") {
    // An even dark grey as a 5:6:5 compression keeps it: red and blue rounded
    // up in one block of 4 x 4 texels and down in the next.
    const std::array<float, 3> grey{20.0f, 20.0f, 20.0f};
    auto faces = sky(32, true, [&](std::size_t, std::uint32_t x, std::uint32_t y) {
        const float way = ((x / 4 + y / 4) & 1) ? 4.0f : -4.0f;
        return std::array<float, 3>{grey[0] + way, grey[1], grey[2] - way};
    });
    render::SkyRepairStats stats;
    REQUIRE(render::sky_repair(faces, &stats));
    CHECK(stats.max_move <= render::kSkyColourReach + 0.001f);
    CHECK(stats.mean_move > 2.0f);
    for (const render::SkyPicture& face : faces) {
        for (std::size_t i = 0; i < face.rgb.size(); i += 3) {
            CHECK(std::abs(face.rgb[i] - grey[0]) < 1.0f);
            CHECK(std::abs(face.rgb[i + 1] - grey[1]) < 1.0f);
            CHECK(std::abs(face.rgb[i + 2] - grey[2]) < 1.0f);
        }
    }
}

TEST_CASE("Sky repair: what is painted stays, and black stays black") {
    // A lit cloud against a black hill and a dark blue square in the black:
    // each is more than the rounding.
    auto painted = [](std::size_t, std::uint32_t x, std::uint32_t y) {
        if (y < 16) {
            return std::array<float, 3>{90.0f, 120.0f, 100.0f};
        }
        if (x >= 8 && x < 12 && y >= 24 && y < 28) {
            return std::array<float, 3>{0.0f, 0.0f, 60.0f};
        }
        return std::array<float, 3>{0.0f, 0.0f, 0.0f};
    };
    const auto stored = sky(32, true, painted);
    auto faces = stored;
    render::SkyRepairStats stats;
    REQUIRE(render::sky_repair(faces, &stats));
    CHECK(stats.max_move <= render::kSkyColourReach + 0.001f);
    for (std::size_t f = 0; f < 6; ++f) {
        for (std::size_t i = 0; i < faces[f].rgb.size(); ++i) {
            CHECK(std::abs(faces[f].rgb[i] - stored[f].rgb[i]) <= render::kSkyColourReach + 0.001f);
            CHECK(faces[f].rgb[i] >= 0.0f);
            CHECK(faces[f].rgb[i] <= 255.0f);
        }
        // Black away from anything painted: black.
        const float* far = faces[f].rgb.data() + (std::size_t{22} * 32 + 24) * 3;
        CHECK(far[0] == 0.0f);
        CHECK(far[1] == 0.0f);
        CHECK(far[2] == 0.0f);
        // Black beside the cloud gains no more than the brightness's reach.
        const float* beside = faces[f].rgb.data() + (std::size_t{16} * 32 + 20) * 3;
        CHECK(brightness(beside) <= render::kSkyLightReach + 0.001f);
        // The square in the black keeps its blue.
        const float* square = faces[f].rgb.data() + (std::size_t{25} * 32 + 9) * 3;
        CHECK(square[2] >= 60.0f - render::kSkyColourReach - 0.001f);
    }
    // A picture stored whole moves by half a level at most.
    auto whole = sky(32, false, painted);
    REQUIRE(render::sky_repair(whole, &stats));
    CHECK(stats.max_move <= render::kSkyWholeReach + 0.001f);
    // Pictures of several sizes are left alone.
    auto mixed = stored;
    mixed[3] = sky(16, true, painted)[3];
    CHECK_FALSE(render::sky_repair(mixed));
    CHECK(mixed[0].rgb == stored[0].rgb);
}

TEST_CASE("Sky repair: a face's ring is the sky past its edge") {
    // A sky that shades slowly with the direction.
    auto shade = [](const std::array<float, 3>& d) {
        const std::array<float, 3> u = unit(d);
        return std::array<float, 3>{100.0f + 50.0f * u[2], 80.0f + 40.0f * u[0], 60.0f - 30.0f * u[1]};
    };
    constexpr std::uint32_t kSize = 48;
    const auto faces = sky(kSize, true, [&](std::size_t f, std::uint32_t x, std::uint32_t y) {
        return shade(render::sky_direction(f, static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, kSize));
    });
    const auto taps = render::detail::sky_taps(kSize, render::kSkyRing);
    const std::size_t whole = kSize + 2 * render::kSkyRing;
    for (std::size_t f = 0; f < 6; ++f) {
        CHECK(taps[f].size() == whole * whole - std::size_t{kSize} * kSize);
        const std::vector<float> ringed = render::sky_ringed(faces, f, render::kSkyRing, taps[f]);
        REQUIRE(ringed.size() == whole * whole * 4);
        for (std::size_t y = 0; y < whole; ++y) {
            for (std::size_t x = 0; x < whole; ++x) {
                const std::array<float, 3> want =
                    shade(render::sky_direction(f, static_cast<float>(x) - render::kSkyRing + 0.5f,
                                                static_cast<float>(y) - render::kSkyRing + 0.5f, kSize));
                const float* got = ringed.data() + (y * whole + x) * 4;
                // Within a level: the ring is read between the next face's texels.
                CHECK(std::abs(got[0] * 255.0f - want[0]) < 1.0f);
                CHECK(std::abs(got[1] * 255.0f - want[1]) < 1.0f);
                CHECK(std::abs(got[2] * 255.0f - want[2]) < 1.0f);
                CHECK(got[3] == 1.0f);
            }
        }
    }
}

TEST_CASE("Sky flash: a place takes the flash by its brightness against the sky's mean") {
    // The mean is of the sky above the horizon: the face overhead and the
    // upper halves of the four round it. A sky of 40 above and 200 below.
    const auto faces = sky(16, true, [](std::size_t f, std::uint32_t, std::uint32_t y) {
        const float level = f == 5 || (f < 4 && y >= 8) ? 200.0f : 40.0f;
        return std::array<float, 3>{level, level, level};
    });
    CHECK(render::sky_mean_light(faces) == doctest::Approx(40.0f));
    // The mean place takes the flash whole, a dark one 0.45 of it, a bright
    // one more by its brightness, none more than 1.8 times.
    CHECK(render::sky_flash_share(40.0f, 40.0f) == doctest::Approx(1.0f));
    CHECK(render::sky_flash_share(0.0f, 40.0f) == doctest::Approx(render::kSkyFlashLeast));
    CHECK(render::sky_flash_share(80.0f, 40.0f) == doctest::Approx(1.55f));
    CHECK(render::sky_flash_share(400.0f, 40.0f) == doctest::Approx(render::kSkyFlashMost));
    // A sky that is black: the flash as it is.
    CHECK(render::sky_flash_share(0.0f, 0.0f) == 1.0f);
}

TEST_CASE("The game's skies integration: each loses its colour squares and keeps its brightness") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*dir);
    // How far the colour (red less the brightness) strays from the face's
    // mean, and how much one texel's brightness differs from the next's.
    auto measure = [](const render::SkyPicture& face, double& mean, double& colour, double& step) {
        const std::size_t n = face.size;
        double sum = 0.0, red = 0.0, red2 = 0.0, steps = 0.0;
        for (std::size_t i = 0; i < n * n; ++i) {
            const float* c = face.rgb.data() + i * 3;
            const double r = c[0] - brightness(c);
            sum += brightness(c);
            red += r;
            red2 += r * r;
            if (i % n != 0) {
                steps += std::abs(brightness(c) - brightness(c - 3));
            }
        }
        const double count = static_cast<double>(n * n);
        mean = sum / count;
        colour = std::sqrt(std::max(0.0, red2 / count - (red / count) * (red / count)));
        step = steps / count;
    };
    // The eight skies the maps name (docs/formats/maps.md).
    for (const char* name : {"santamonica", "holly", "la", "pier", "chinatown", "warehouse", "hav", "moon"}) {
        CAPTURE(std::string(name));
        std::array<render::SkyPicture, 6> faces;
        double low_by = 0.0;
        float apart = 0.0f;
        std::size_t decoded = 0;
        for (std::size_t f = 0; f < 6; ++f) {
            const std::string path = std::string("materials/skybox/") + name + render::kSkyFaces[f].suffix;
            const auto tth = gfs.read(path + ".tth");
            const auto ttz = gfs.read(path + ".ttz");
            REQUIRE(tth);
            const auto vtf = formats::VtfTexture::parse(
                formats::assemble_vtf(*tth, ttz ? std::optional(std::span<const std::byte>(*ttz)) : std::nullopt).data);
            const std::uint32_t mip = vtf.largest_available_mip();
            REQUIRE(vtf.mip_width(mip) == vtf.mip_height(mip));
            faces[f].size = vtf.mip_width(mip);
            faces[f].compressed = formats::vtf_format_is_compressed(vtf.header().format);
            faces[f].rgb = formats::decode_to_rgb_float(vtf.header().format, vtf.image(mip, 0, 0), vtf.mip_width(mip),
                                                        vtf.mip_height(mip));
            // A block's two colours between its ends are kept at their
            // thirds: the bytes' decode rounds them down, a third of a level
            // on average over half the texels, which shows over a dark sky.
            const auto bytes = formats::decode_to_rgba8(vtf.header().format, vtf.image(mip, 0, 0), vtf.mip_width(mip),
                                                        vtf.mip_height(mip));
            REQUIRE(bytes.size() / 4 * 3 == faces[f].rgb.size());
            for (std::size_t i = 0; i < bytes.size() / 4; ++i) {
                for (std::size_t k = 0; k < 3; ++k) {
                    const float whole = static_cast<float>(bytes[i * 4 + k]);
                    low_by += faces[f].rgb[i * 3 + k] - whole;
                    apart = std::max(apart, std::abs(faces[f].rgb[i * 3 + k] - whole));
                }
            }
            decoded += bytes.size() / 4 * 3;
        }
        CHECK(apart < 1.0f);
        CHECK(low_by >= 0.0);
        const auto stored = faces;
        render::SkyRepairStats stats;
        REQUIRE(render::sky_repair(faces, &stats));
        CHECK(stats.max_move <= (faces[0].compressed ? render::kSkyColourReach : render::kSkyWholeReach) + 0.001f);
        double colour_before = 0, colour_after = 0, step_before = 0, step_after = 0;
        for (std::size_t f = 0; f < 6; ++f) {
            double mean_a = 0, colour_a = 0, step_a = 0, mean_b = 0, colour_b = 0, step_b = 0;
            measure(stored[f], mean_a, colour_a, step_a);
            measure(faces[f], mean_b, colour_b, step_b);
            INFO(std::string(render::kSkyFaces[f].suffix)
                 << ": brightness " << mean_a << " to " << mean_b << ", colour " << colour_a << " to " << colour_b
                 << ", step " << step_a << " to " << step_b);
            CHECK(std::abs(mean_b - mean_a) < 0.1);
            if (mean_a == 0.0) {
                // A face that is black (under the pier) stays so.
                CHECK(mean_b == 0.0);
                continue;
            }
            CHECK(colour_b <= colour_a);
            CHECK(step_b <= step_a);
            colour_before += colour_a / 6.0;
            colour_after += colour_b / 6.0;
            step_before += step_a / 6.0;
            step_after += step_b / 6.0;
        }
        MESSAGE(std::string(name) << ", " << faces[0].size << " texels a side"
                                  << std::string(faces[0].compressed ? "" : ", stored whole")
                                  << ": the bytes' decode " << low_by / static_cast<double>(decoded)
                                  << " of a level lower; a channel moved by " << stats.mean_move << " levels on average, " << stats.max_move
                     << " at most; the sky above the horizon " << render::sky_mean_light(stored) << " to "
                     << render::sky_mean_light(faces) << "; colour strays " << colour_before << " to " << colour_after
                     << ", a texel's step " << step_before << " to " << step_after);
    }
}
