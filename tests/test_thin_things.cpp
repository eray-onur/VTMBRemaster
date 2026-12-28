#include "openbl/formats/image_decode.hpp"
#include "openbl/formats/tth.hpp"
#include "openbl/formats/vmt.hpp"
#include "openbl/formats/vtf.hpp"
#include "openbl/render/thin_things.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

using namespace openbl;

namespace {

// A picture's mips, each the mean of the four texels under it, as a texture tool makes them.
std::vector<std::vector<std::uint8_t>> box_mips(std::vector<std::uint8_t> top, std::uint32_t size) {
    std::vector<std::vector<std::uint8_t>> mips;
    mips.push_back(std::move(top));
    for (std::uint32_t s = size / 2; s >= 1; s /= 2) {
        const std::vector<std::uint8_t>& above = mips.back();
        std::vector<std::uint8_t> next(std::size_t{s} * s);
        for (std::uint32_t y = 0; y < s; ++y) {
            for (std::uint32_t x = 0; x < s; ++x) {
                const auto at = [&](std::uint32_t sx, std::uint32_t sy) {
                    return static_cast<unsigned>(above[std::size_t{sy} * s * 2 + sx]);
                };
                next[std::size_t{y} * s + x] = static_cast<std::uint8_t>(
                    (at(x * 2, y * 2) + at(x * 2 + 1, y * 2) + at(x * 2, y * 2 + 1) + at(x * 2 + 1, y * 2 + 1) + 2) / 4);
            }
        }
        mips.push_back(std::move(next));
    }
    return mips;
}

// A chain-link fence's alpha: wires a texel thick, eight texels apart, both ways.
std::vector<std::uint8_t> fence(std::uint32_t size) {
    std::vector<std::uint8_t> a(std::size_t{size} * size, 0);
    for (std::uint32_t y = 0; y < size; ++y) {
        for (std::uint32_t x = 0; x < size; ++x) {
            if (x % 8 == 0 || y % 8 == 0) {
                a[std::size_t{y} * size + x] = 255;
            }
        }
    }
    return a;
}

// Over a mip's texels, each drawn a pixel: the share that pass the test,
// which is what the sharpened edge draws of it, and what is drawn with the
// share of those that do not pass added where it is flat (all of it, here).
struct Cover {
    double sharp = 0.0, with_share = 0.0;
};
Cover cover_of(std::span<const std::uint8_t> alpha, float reference) {
    Cover c;
    for (const std::uint8_t a : alpha) {
        const float value = static_cast<float>(a) / 255.0f;
        const bool passes = value >= reference;
        c.sharp += passes ? 1.0 : 0.0;
        c.with_share += passes ? 1.0 : static_cast<double>(render::share_cover(value, reference));
    }
    const double n = alpha.empty() ? 1.0 : static_cast<double>(alpha.size());
    return {c.sharp / n, c.with_share / n};
}

std::optional<formats::VtfTexture> load_texture(const vfs::GameFileSystem& gfs, const std::string& path) {
    if (auto tth = gfs.read(path + ".tth")) {
        const auto ttz = gfs.read(path + ".ttz");
        auto assembled =
            formats::assemble_vtf(*tth, ttz ? std::optional(std::span<const std::byte>(*ttz)) : std::nullopt);
        return formats::VtfTexture::parse(std::move(assembled.data));
    }
    if (auto vtf = gfs.read(path + ".vtf")) {
        return formats::VtfTexture::parse(std::move(*vtf));
    }
    return std::nullopt;
}

} // namespace

TEST_CASE("thin things: a rope under a pixel wide is drawn a pixel wide at its share of cover") {
    // At a pixel and over, as it is.
    CHECK(render::thin_rope(1.0f).widen == 1.0f);
    CHECK(render::thin_rope(1.0f).cover == 1.0f);
    CHECK(render::thin_rope(3.5f).widen == 1.0f);
    CHECK(render::thin_rope(3.5f).cover == 1.0f);
    // Under it: a pixel wide, and what it covers of that is its own width, so
    // it takes as much of the picture as its strip would have, in whole pixels' samples.
    for (const float pixels : {0.9f, 0.5f, 0.25f, 0.05f}) {
        const render::ThinRope t = render::thin_rope(pixels);
        CHECK(pixels * t.widen == doctest::Approx(render::kLeastRopePixels));
        CHECK(t.cover == doctest::Approx(pixels / render::kLeastRopePixels));
        CHECK(t.cover * t.widen == doctest::Approx(1.0f));
    }
    // A rope of no width at all: nothing drawn, and nothing divided by nothing.
    CHECK(render::thin_rope(0.0f).cover == 0.0f);
    CHECK(render::thin_rope(0.0f).widen == doctest::Approx(1e4f));
}

TEST_CASE("thin things: a cut-out's sharpened edge stands, and a flat share under it is added where it is drawn small") {
    // A texel a pixel long or more: not drawn small at all. Two a pixel and over: wholly.
    CHECK(render::minified(0.25f) == 0.0f);
    CHECK(render::minified(1.0f) == 0.0f);
    CHECK(render::minified(1.5f) == doctest::Approx(0.5f));
    CHECK(render::minified(2.0f) == 1.0f);
    CHECK(render::minified(16.0f) == 1.0f);
    // The sharpened edge: from none to whole over a pixel, half at the reference.
    CHECK(render::edge_cover(0.5f, 0.5f, 0.2f) == doctest::Approx(0.5f));
    CHECK(render::edge_cover(0.6f, 0.5f, 0.2f) == doctest::Approx(1.0f));
    CHECK(render::edge_cover(0.4f, 0.5f, 0.2f) == doctest::Approx(0.0f));
    CHECK(render::edge_cover(0.55f, 0.5f, 0.2f) == doctest::Approx(0.75f));
    // How flat a share is: none within a pixel at its slope is an edge, two pixels off is flat.
    CHECK(render::flat_share(0.3f, 0.6f) == 0.0f);
    CHECK(render::flat_share(0.3f, 0.3f) == 0.0f);
    CHECK(render::flat_share(0.3f, 0.2f) == doctest::Approx(0.5f));
    CHECK(render::flat_share(0.3f, 0.15f) == doctest::Approx(1.0f));
    CHECK(render::flat_share(0.125f, 0.0f) == 1.0f);
    CHECK(render::flat_share(0.0f, 0.0f) == 0.0f);

    // An even alpha of an eighth, a fence's wires across the pixel: no cover
    // by the edge at any size, and an eighth with the share once it is drawn small.
    CHECK(render::edge_cover(0.125f, 0.5f, 0.0f) == 0.0f);
    CHECK(render::cut_out_cover(0.125f, 0.5f, 0.0f, 0.5f) == 0.0f);
    CHECK(render::cut_out_cover(0.125f, 0.5f, 0.0f, 1.0f) == 0.0f);
    CHECK(render::cut_out_cover(0.125f, 0.5f, 0.0f, 1.5f) == doctest::Approx(0.0625f));
    CHECK(render::cut_out_cover(0.125f, 0.5f, 0.0f, 2.0f) == doctest::Approx(0.125f));
    CHECK(render::cut_out_cover(0.125f, 0.5f, 0.0f, 9.0f) == doctest::Approx(0.125f));
    // Beside an edge the picture resolves (the alpha falls to none within the
    // pixel), drawn as small as may be: the sharpened edge alone.
    CHECK(render::cut_out_cover(0.3f, 0.5f, 0.6f, 9.0f) == doctest::Approx(render::edge_cover(0.3f, 0.5f, 0.6f)));
    CHECK(render::cut_out_cover(0.2f, 0.5f, 0.5f, 9.0f) == 0.0f);
    // Never less than the sharpened edge gives, whatever the alpha, its slope and the size.
    for (const float alpha : {0.0f, 0.05f, 0.125f, 0.4f, 0.5f, 0.55f, 0.7f, 1.0f}) {
        for (const float change : {0.0f, 0.02f, 0.1f, 0.4f, 1.0f}) {
            for (const float texels : {0.5f, 1.0f, 1.5f, 2.0f, 9.0f}) {
                const float edge = render::edge_cover(alpha, 0.5f, change);
                const float cover = render::cut_out_cover(alpha, 0.5f, change, texels);
                CHECK(cover >= edge);
                CHECK(cover <= 1.0f);
                if (texels <= 1.0f || alpha >= 0.5f) {
                    CHECK(cover == edge); // At its own size, and where the test passes: as it was.
                }
            }
        }
    }
}

TEST_CASE("thin things: a share is the alpha at a reference of a half, and half cover at the reference for any") {
    for (int i = 0; i <= 10; ++i) {
        const float alpha = static_cast<float>(i) / 20.0f;
        CHECK(render::share_cover(alpha, 0.5f) == doctest::Approx(alpha));
    }
    for (const float reference : {0.1f, 0.25f, 0.5f, 0.7f, 0.9f}) {
        CHECK(render::share_cover(0.0f, reference) == doctest::Approx(0.0f));
        CHECK(render::share_cover(reference, reference) == doctest::Approx(0.5f));
        CHECK(render::share_cover(1.0f, reference) == doctest::Approx(0.5f)); // Over it: the edge's.
        // More alpha is never less cover, and no step on the way.
        float before = 0.0f;
        for (int i = 0; i <= 200; ++i) {
            const float cover = render::share_cover(static_cast<float>(i) / 200.0f, reference);
            CHECK(cover >= before);
            CHECK(cover - before < 0.03f);
            CHECK(cover <= 0.5f);
            before = cover;
        }
    }
}

TEST_CASE("thin things: a fence's wires drawn small lose their cover by the edge and keep it with the share") {
    // Wires a texel thick, eight apart, both ways: 15 texels of 64 are wire.
    const auto mips = box_mips(fence(128), 128);
    const Cover full = cover_of(mips[0], 0.5f);
    CHECK(full.sharp == doctest::Approx(15.0 / 64.0));
    CHECK(full.with_share == doctest::Approx(15.0 / 64.0)); // Every texel is wire or hole: nothing to add.
    // Two texels a pixel: a texel of the mip holds two wire texels of four on
    // a wire and passes still. Four and more: seven of sixteen at most, where
    // two wires cross, so none does and the fence is gone.
    CHECK(cover_of(mips[1], 0.5f).sharp > 0.2);
    CHECK(cover_of(mips[2], 0.5f).sharp == 0.0);
    CHECK(cover_of(mips[3], 0.5f).sharp == 0.0);
    CHECK(cover_of(mips[4], 0.5f).sharp == 0.0);
    // With the share the fence covers what its wires cover, at every size
    // (and where the edge still draws it, what the edge draws).
    for (std::size_t m = 2; m <= 5; ++m) {
        CAPTURE(m);
        CHECK(cover_of(mips[m], 0.5f).with_share == doctest::Approx(15.0 / 64.0).epsilon(0.02));
    }
    CHECK(cover_of(mips[1], 0.5f).with_share == doctest::Approx(cover_of(mips[1], 0.5f).sharp));
}

TEST_CASE("thin things: which materials cover by share, and the reference a shader is given") {
    CHECK(render::covers_by_share(true, 0.5f));
    CHECK(render::covers_by_share(true, 0.01f));
    CHECK(render::covers_by_share(true, 0.99f));
    CHECK_FALSE(render::covers_by_share(false, 0.5f)); // No cut-out.
    CHECK_FALSE(render::covers_by_share(true, 0.0f));  // Every texel passes: no edge.
    CHECK_FALSE(render::covers_by_share(true, 1.0f));
    // 1 more says so, and a reference as it is stays under 1 (the sharpened
    // edge alone: hair's solid part at 0.9, everything that sets nothing).
    CHECK(render::shader_reference(0.5f, true) == doctest::Approx(1.5f));
    CHECK(render::shader_reference(0.5f, false) == 0.5f);
    CHECK(render::shader_reference(0.9f, false) < 1.0f);
    for (const float reference : {0.01f, 0.5f, 0.99f}) {
        CHECK(render::shader_reference(reference, true) >= 1.0f);
        CHECK(render::shader_reference(reference, true) - 1.0f == doctest::Approx(reference));
    }
}

TEST_CASE("The game's cut-outs integration: what their smaller mips keep by the edge and with the share") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*dir);
    std::unordered_map<std::string, float> textures; // A cut-out material's base texture and its reference.
    std::size_t materials = 0, by_share = 0, at_half = 0;
    for (const auto& path : gfs.list_files()) {
        if (!path.ends_with(".vmt")) {
            continue;
        }
        const auto data = gfs.read(path);
        if (!data) {
            continue;
        }
        try {
            const auto mat =
                formats::parse_vmt(std::string_view(reinterpret_cast<const char*>(data->data()), data->size()));
            const auto test = mat.param("$alphatest");
            if (!test || std::atoi(std::string(*test).c_str()) == 0) {
                continue;
            }
            float reference = 0.5f;
            if (auto ref = mat.param("$alphatestreference")) {
                reference = static_cast<float>(std::atof(std::string(*ref).c_str()));
            }
            ++materials;
            by_share += render::covers_by_share(true, reference) ? 1 : 0;
            at_half += reference == 0.5f ? 1 : 0;
            if (const auto base = mat.texture_path("$basetexture")) {
                textures.emplace(*base, reference);
            }
        } catch (const std::exception&) {
        }
    }
    CHECK(materials > 100);
    // Every one of them has an edge to cover by.
    CHECK(by_share == materials);
    MESSAGE(materials << " alpha-tested materials, " << at_half << " at a reference of a half, " << textures.size()
                      << " base textures");

    // Each smaller mip (of 64 texels and over) against the largest's cover:
    // the share of texels that pass, which is what the sharpened edge draws
    // of it, and that with the share of the others added.
    constexpr std::size_t kMips = 7;
    std::array<double, kMips> sharp_sum{}, share_sum{};
    std::array<std::size_t, kMips> counted{};
    struct Row {
        std::string path;
        double cover = 0.0;       // The largest mip's, by the test.
        double full_added = 0.0;  // What the share adds to the largest mip, against that.
        double sharp = 2.0;       // The least a smaller mip keeps by the edge.
        double with_low = 2.0, with_high = 0.0; // And the least and the most with the share.
    };
    std::vector<Row> rows;
    std::size_t no_edge = 0;
    for (const auto& [path, reference] : textures) {
        std::optional<formats::VtfTexture> vtf;
        try {
            vtf = load_texture(gfs, path);
        } catch (const std::exception&) {
        }
        if (!vtf) {
            continue;
        }
        const auto& h = vtf->header();
        const std::uint32_t first = vtf->largest_available_mip();
        if (first >= h.mip_count || !formats::can_decode_to_rgba8(h.format)) {
            continue;
        }
        std::vector<Cover> covers;
        std::vector<std::size_t> texels;
        for (std::uint32_t m = first; m < h.mip_count; ++m) {
            const auto rgba = formats::decode_to_rgba8(h.format, vtf->image(m), vtf->mip_width(m), vtf->mip_height(m));
            std::vector<std::uint8_t> a(rgba.size() / 4);
            for (std::size_t i = 0; i < a.size(); ++i) {
                a[i] = rgba[i * 4 + 3];
            }
            covers.push_back(cover_of(a, reference));
            texels.push_back(a.size());
        }
        const double cover = covers[0].sharp;
        if (cover <= 0.0 || cover >= 1.0) {
            ++no_edge;
            continue;
        }
        Row row{path, cover, (covers[0].with_share - cover) / cover};
        for (std::size_t m = 1; m < covers.size() && texels[m] >= 64; ++m) {
            const double sharp = covers[m].sharp / cover, with = covers[m].with_share / cover;
            CHECK(with >= sharp); // The share only adds.
            if (m < kMips) {
                sharp_sum[m] += std::min(sharp, 2.0);
                share_sum[m] += std::min(with, 2.0);
                ++counted[m];
            }
            row.sharp = std::min(row.sharp, sharp);
            row.with_low = std::min(row.with_low, with);
            row.with_high = std::max(row.with_high, with);
        }
        if (row.sharp < 2.0) {
            rows.push_back(std::move(row));
        }
    }
    for (std::size_t m = 1; m < kMips; ++m) {
        if (counted[m] != 0) {
            MESSAGE("mip " << m << ": " << counted[m] << " textures, against the largest mip's cover "
                           << sharp_sum[m] / static_cast<double>(counted[m]) << " by the edge, "
                           << share_sum[m] / static_cast<double>(counted[m]) << " with the share");
        }
    }
    std::size_t sharp_half = 0, sharp_tenth = 0, with_half = 0, with_tenth = 0, with_double = 0, soft = 0;
    for (const Row& r : rows) {
        sharp_half += r.sharp < 0.5;
        sharp_tenth += r.sharp < 0.9;
        with_half += r.with_low < 0.5;
        with_tenth += r.with_low < 0.9;
        with_double += r.with_high > 2.0;
        soft += r.full_added > 0.1;
    }
    MESSAGE("of " << rows.size() << " with an edge (" << no_edge << " have none), in the mip that keeps the least: by the edge "
                  << sharp_half << " keep under half their cover and " << sharp_tenth << " under nine tenths; with the share "
                  << with_half << " and " << with_tenth << "; " << with_double << " have over twice their cover in some mip");
    MESSAGE(soft << " have alpha under the reference in their largest mip that would add over a tenth to its cover");
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.with_low < b.with_low; });
    for (const Row& r : rows) {
        if (r.with_low < 0.9 || r.with_high > 2.0 || r.full_added > 0.1) {
            std::printf("  %-74s cover %.3f  mips keep %.2f by the edge, %.2f to %.2f with the share; the largest's adds %.2f\n",
                        r.path.c_str(), r.cover, r.sharp, r.with_low, r.with_high, r.full_added);
        }
    }
    // Many of the game's cut-outs lose much of their cover by the edge as
    // they are drawn small; with the share few lose a tenth and none half.
    CHECK(sharp_half > 10);
    CHECK(sharp_tenth > sharp_half);
    CHECK(with_half == 0);
    CHECK(with_tenth < sharp_tenth / 4);
}
