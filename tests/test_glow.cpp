#include "openbl/render/glow.hpp"

#include <doctest/doctest.h>

#include <cmath>

using namespace openbl;

TEST_CASE("a glow's brightness goes to its visible share in 0.2 s up and 0.1 s down") {
    // r_glowfadein 0.2, r_glowfadeout 0.1 (client.dll 0x100c3098, 0x100c310a).
    CHECK(render::glow_eased(0.0f, 1.0f, 0.05f) == doctest::Approx(0.25f));
    CHECK(render::glow_eased(1.0f, 0.0f, 0.05f) == doctest::Approx(0.5f));
    // It stops at the share, from either side.
    CHECK(render::glow_eased(0.9f, 1.0f, 0.05f) == doctest::Approx(1.0f));
    CHECK(render::glow_eased(0.5f, 0.4f, 0.05f) == doctest::Approx(0.4f));
    CHECK(render::glow_eased(0.4f, 0.4f, 1.0f) == doctest::Approx(0.4f));
    // No time, no change.
    CHECK(render::glow_eased(0.3f, 1.0f, 0.0f) == doctest::Approx(0.3f));
    // The whole way at 240 frames a second: 48 frames up, 24 down.
    float level = 0.0f;
    int frames = 0;
    for (; level < 1.0f; ++frames) {
        level = render::glow_eased(level, 1.0f, 1.0f / 240.0f);
    }
    CHECK(std::abs(frames - 48) <= 1);
    for (frames = 0; level > 0.0f; ++frames) {
        level = render::glow_eased(level, 0.0f, 1.0f / 240.0f);
    }
    CHECK(std::abs(frames - 24) <= 1);
}

TEST_CASE("a rendermode 3 glow keeps one size on the screen unless its renderfx is 14") {
    // *pscale *= distance * 0.005, skipped by the early return for renderfx 14
    // and for rendermode 9 (client.dll 0x100c30e9, 0x100c3197).
    CHECK(render::glow_size(3, 0, 200.0f) == doctest::Approx(1.0f));
    CHECK(render::glow_size(3, 0, 800.0f) == doctest::Approx(4.0f));
    CHECK(render::glow_size(3, 2, 50.0f) == doctest::Approx(0.25f));
    CHECK(render::glow_size(3, 14, 800.0f) == doctest::Approx(1.0f));
    CHECK(render::glow_size(9, 0, 800.0f) == doctest::Approx(1.0f));
    CHECK(render::glow_size(5, 0, 800.0f) == doctest::Approx(1.0f));
}

TEST_CASE("a glow's visible share is taken on the original's proxy, nearer the eye") {
    CHECK(render::glow_proxy_radius(9, 640.0f) == doctest::Approx(3.0f));
    CHECK(render::glow_proxy_radius(3, 640.0f) == doctest::Approx(15.0f));

    const std::array<float, 3> eye{0, 0, 0}, origin{400, 0, 0}, right{0, -1, 0}, up{0, 0, 1};
    const auto points = render::glow_proxy_points(eye, origin, right, up, 10.0f);
    // The middle: 16 units nearer along the line of sight.
    CHECK(points[0].ahead);
    CHECK(points[0].point[0] == doctest::Approx(384.0f));
    CHECK(points[0].point[1] == doctest::Approx(0.0f));
    for (std::size_t i = 1; i < render::kGlowProxyPoints; ++i) {
        const auto& p = points[i].point;
        CHECK(points[i].ahead);
        // On the line of sight to a point 0.7 of the radius from the middle...
        const float scale = 400.0f / p[0];
        CHECK(std::hypot(p[1] * scale, p[2] * scale) == doctest::Approx(7.0f));
        // ...between the rim's 12 units and the middle's 16 nearer.
        const float whole = std::sqrt(400.0f * 400.0f + 49.0f);
        CHECK(whole - std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]) == doctest::Approx(13.2f).epsilon(0.001));
        // No two share a height or a side: an edge passes them one at a time.
        for (std::size_t j = 1; j < i; ++j) {
            CHECK(std::abs(p[1] - points[j].point[1]) > 1.0f);
            CHECK(std::abs(p[2] - points[j].point[2]) > 1.0f);
        }
    }
    // An eye within the pull of the glow sees none of it.
    const auto close = render::glow_proxy_points(eye, {10, 0, 0}, right, up, 3.0f);
    for (const auto& p : close) {
        CHECK_FALSE(p.ahead);
    }
}

TEST_CASE("a glow's sight is traced again once the eye has moved enough") {
    const std::array<float, 3> from{100.0f, 200.0f, 64.0f};
    // Near: 2 units.
    CHECK(render::glow_sight_kept({101.5f, 200.0f, 64.0f}, from, 80.0f));
    CHECK_FALSE(render::glow_sight_kept({102.5f, 200.0f, 64.0f}, from, 80.0f));
    // Far: a 64th of the distance, in any direction.
    CHECK(render::glow_sight_kept({100.0f, 215.0f, 64.0f}, from, 1024.0f));
    CHECK_FALSE(render::glow_sight_kept({100.0f, 212.0f, 76.0f}, from, 1024.0f));
    CHECK(render::glow_sight_kept(from, from, 0.0f));
}

TEST_CASE("an animated sprite steps through its frames, and a blended one shows two") {
    // The original: the frame alone. A candle's eight frames at 7 a second
    // loop over the first seven, one round a second.
    auto f = render::sprite_frames(0.5f, 7.0f, 8, false, false);
    CHECK(f.first == 3);
    CHECK(f.share == 0.0f);
    f = render::sprite_frames(6.5f / 7.0f, 7.0f, 8, false, false);
    CHECK(f.first == 6);
    f = render::sprite_frames(1.5f, 7.0f, 8, false, false);
    CHECK(f.first == 3); // 10.5 frames in, less the last frame's 7.
    f = render::sprite_frames(7.5f / 7.0f, 7.0f, 8, false, false);
    CHECK(f.first == 0); // Past the last frame: back by 7, never the eighth.
    // OpenBL's blended flames: the next frame's share is how far the time is into this one.
    f = render::sprite_frames(1.5f, 7.0f, 8, false, true);
    CHECK(f.first == 3);
    CHECK(f.second == 4);
    CHECK(f.share == doctest::Approx(0.5f).epsilon(0.01));
    f = render::sprite_frames(6.25f / 7.0f, 7.0f, 8, false, true);
    CHECK(f.first == 6);
    CHECK(f.second == 0); // Round to the first again.
    CHECK(f.share == doctest::Approx(0.25f).epsilon(0.01));
    // Play once: up to the last frame and no further (the entity turns off there).
    f = render::sprite_frames(0.25f, 10.0f, 4, true, false);
    CHECK(f.first == 2);
    f = render::sprite_frames(5.0f, 10.0f, 4, true, false);
    CHECK(f.first == 3);
    f = render::sprite_frames(0.15f, 10.0f, 2, true, false);
    CHECK(f.first == 1);
    // Not stepped: two frames that loop, no frame rate, one frame, not on yet.
    CHECK(render::sprite_frames(3.3f, 4.0f, 2, false, true).first == 0);
    CHECK(render::sprite_frames(3.3f, 0.0f, 8, false, true).first == 0);
    CHECK(render::sprite_frames(3.3f, 7.0f, 1, false, true).first == 0);
    f = render::sprite_frames(-1.0f, 7.0f, 8, false, true);
    CHECK(f.first == 0);
    CHECK(f.share == 0.0f);
}
