#include "openbl/render/projection.hpp"
#include "openbl/render/self_shadow.hpp"

#include <doctest/doctest.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <cmath>
#include <functional>

using namespace openbl;

namespace {

constexpr int kTexels = 256;

// A map of one surface: `depth(x, y)` at each texel.
using Map = std::function<float(int, int)>;

// A flat surface seen at a slant: its depth changes by `slope` a texel.
Map plane(float at, glm::vec2 slope, glm::vec2 through = {128.0f, 128.0f}) {
    return [=](int x, int y) {
        return at + slope.x * (static_cast<float>(x) + 0.5f - through.x) +
               slope.y * (static_cast<float>(y) + 0.5f - through.y);
    };
}

// Something `nearer` before a flat surface `behind`, over the texels left of `edge`.
Map before(float nearer, float behind, int edge) {
    return [=](int x, int) { return x < edge ? nearer : behind; };
}

} // namespace

TEST_CASE("characters shade themselves: a light shades by its share of the light, and by how near the body is") {
    // A light lost among the rest shades nothing: in a room of even light nobody shades themselves.
    CHECK(render::self_strength(0.0f) == 0.0f);
    CHECK(render::self_strength(render::kSelfShareStart) == 0.0f);
    // Whole from a third of the light or so, and never all of the light.
    CHECK(render::self_strength(render::kSelfShareFull) == doctest::Approx(render::kSelfShade));
    CHECK(render::self_strength(1.0f) == doctest::Approx(render::kSelfShade));
    CHECK(render::kSelfShade < 1.0f);
    // Between the two it comes in with the share, with no step.
    float last = 0.0f;
    for (float share = 0.0f; share <= 1.0f; share += 0.01f) {
        const float s = render::self_strength(share);
        CHECK(s >= last);
        CHECK(s - last <= 0.06f);
        last = s;
    }
    // By distance: whole near, gone far, with no step between.
    CHECK(render::self_reach(0.0f) == 1.0f);
    CHECK(render::self_reach(render::kSelfNear) == 1.0f);
    CHECK(render::self_reach(render::kSelfFar) == 0.0f);
    CHECK(render::self_reach(2.0f * render::kSelfFar) == 0.0f);
    // A view zoomed in reaches as much further: 60 degrees tall is the measure.
    CHECK(render::self_zoom(render::kSelfZoomOne) == doctest::Approx(1.0f));
    CHECK(render::self_zoom(-render::kSelfZoomOne) == doctest::Approx(1.0f)); // (Whichever way up.)
    CHECK(render::self_reach(2.0f * render::kSelfNear, 2.0f) == 1.0f);
    CHECK(render::self_reach(2.0f * render::kSelfFar, 2.0f) == 0.0f);
    CHECK(render::self_reach(render::kSelfNear, 0.5f) < 1.0f);
    last = 1.0f;
    for (float d = render::kSelfNear; d <= render::kSelfFar; d += 2.0f) {
        const float r = render::self_reach(d);
        CHECK(r <= last);
        CHECK(last - r <= 0.03f);
        last = r;
    }
}

TEST_CASE("characters shade themselves: a map's rows give a point's place and depth in the light's view") {
    // A light 200 units off sees 48 units round a point 36 up, as a character's shadow light does.
    const glm::vec3 centre(10.0f, -20.0f, 36.0f), from(210.0f, -20.0f, 96.0f);
    const float distance = glm::length(centre - from);
    glm::mat4 projection =
        render::perspective(2.0f * std::asin(48.0f / distance), 1.0f, distance - 48.0f, distance + 48.0f);
    projection[1][1] *= -1.0f;
    const glm::mat4 view_projection = projection * glm::lookAt(from, centre, glm::vec3(0, 0, 1));
    // The model stands turned and moved.
    const glm::mat4 model =
        glm::rotate(glm::translate(glm::mat4(1.0f), glm::vec3(10.0f, -20.0f, 0.0f)), 0.7f, glm::vec3(0, 0, 1));
    const auto rows = render::self_rows(view_projection * model, 0.5f, 2, kTexels);
    const auto row = [&](std::size_t r, const glm::vec4& p) {
        return rows[r * 4] * p.x + rows[r * 4 + 1] * p.y + rows[r * 4 + 2] * p.z + rows[r * 4 + 3] * p.w;
    };
    for (const glm::vec3& local : {glm::vec3(0.0f, 0.0f, 36.0f), glm::vec3(8.0f, -5.0f, 60.0f), glm::vec3(-12.0f, 3.0f, 4.0f)}) {
        const glm::vec4 p(local, 1.0f);
        const glm::vec4 clip = view_projection * model * p;
        // The depth from the light is the clip w: the distance along the view.
        const glm::vec3 world = glm::vec3(model * p);
        CHECK(row(2, p) == doctest::Approx(glm::dot(world - from, glm::normalize(centre - from))).epsilon(1e-4));
        CHECK(row(0, p) / row(2, p) == doctest::Approx(clip.x / clip.w).epsilon(1e-4));
        CHECK(row(1, p) / row(2, p) == doctest::Approx(clip.y / clip.w).epsilon(1e-4));
        // And it lies in the map.
        CHECK(std::abs(clip.x / clip.w) < 1.0f);
        CHECK(std::abs(clip.y / clip.w) < 1.0f);
    }
    CHECK(rows[12] == 0.5f);
    CHECK(rows[13] == 2.0f);
    CHECK(rows[15] == static_cast<float>(kTexels));
    // The middle of what the map holds is the middle of the map.
    const glm::vec4 middle = view_projection * glm::vec4(centre, 1.0f);
    CHECK(middle.x / middle.w == doctest::Approx(0.0f).epsilon(1e-4));
    CHECK(middle.y / middle.w == doctest::Approx(0.0f).epsilon(1e-4));
}

TEST_CASE("characters shade themselves: a surface slanted to the light does not shade itself") {
    // Whatever the slant up to the most a texel is taken to change by, and
    // wherever in a texel the point lies: the point is the surface's own.
    for (const glm::vec2 slope : {glm::vec2(0.0f, 0.0f), glm::vec2(0.4f, 0.0f), glm::vec2(-0.9f, 0.7f),
                                  glm::vec2(render::kSelfSlope, -render::kSelfSlope)}) {
        const Map map = plane(120.0f, slope);
        for (const glm::vec2 at : {glm::vec2(128.0f, 128.0f), glm::vec2(128.3f, 127.6f), glm::vec2(100.9f, 140.1f)}) {
            const float depth = 120.0f + slope.x * (at.x - 128.0f) + slope.y * (at.y - 128.0f);
            CAPTURE(slope.x);
            CAPTURE(slope.y);
            CHECK(render::self_shadow_share(map, at, depth, slope) == 0.0f);
            // Nor a point a little off it towards the light, as the lookup's is.
            CHECK(render::self_shadow_share(map, at, depth - render::kSelfOffset, slope) == 0.0f);
        }
    }
    // A limb's roundness within the filter stays under the bias: a round of
    // 2 units' radius seen head on, a texel three eighths of a unit.
    const float radius = 2.0f, texel = 0.375f;
    const Map limb = [&](int x, int) {
        const float across = (static_cast<float>(x) + 0.5f - 128.0f) * texel;
        return 120.0f + radius - std::sqrt(std::max(radius * radius - across * across, 0.0f));
    };
    CHECK(render::self_shadow_share(limb, {128.0f, 128.0f}, 120.0f, {0.0f, 0.0f}) == 0.0f);
    // And on its side, a unit off its middle, with the slant it has there:
    // a round thing lies behind its own plane everywhere.
    const float off = 1.0f, deep = std::sqrt(radius * radius - off * off);
    CHECK(render::self_shadow_share(limb, {128.0f + off / texel, 128.0f}, 120.0f + radius - deep,
                                    {off / deep * texel, 0.0f}) == 0.0f);
}

TEST_CASE("characters shade themselves: a surface's plane is its smooth normal's, as the map sees it") {
    // A light 200 units off, its map 90 degrees wide; a surface through a
    // point off the map's middle, slanted two ways.
    const glm::vec3 light(200.0f, 30.0f, 60.0f), at(1.0f, -4.0f, 6.0f), n = glm::normalize(glm::vec3(0.8f, 0.5f, -0.2f));
    const glm::mat4 to_light = glm::perspective(1.5707963f, 1.0f, 1.0f, 1000.0f) *
                               glm::lookAt(light, glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    const auto rows = render::self_rows(to_light, 0.8f, 0, 256);
    const auto seen = [&](const glm::vec3& p) {
        const glm::vec4 c = to_light * glm::vec4(p, 1.0f);
        return glm::vec3((c.x / c.w * 0.5f + 0.5f) * 256.0f, (c.y / c.w * 0.5f + 0.5f) * 256.0f, c.w);
    };
    const glm::vec3 here = seen(at);
    const glm::vec2 slope = render::self_slope(rows, n, glm::vec2(here) / 256.0f, here.z);
    const glm::vec3 a = glm::normalize(glm::cross(n, glm::vec3(0.0f, 0.0f, 1.0f))), b = glm::cross(n, a);
    for (const glm::vec3 to : {a, b, a - b}) {
        const glm::vec3 there = seen(at + 0.05f * to);
        CHECK(there.z - here.z ==
              doctest::Approx(slope.x * (there.x - here.x) + slope.y * (there.y - here.y)).epsilon(0.05));
    }
}

// The owner's report of 2026-12-29: LaCroix's face in the theatre, its
// triangles drawn into its shade.
TEST_CASE("characters shade themselves: a round thing made of flat sides does not show them") {
    // A neck of 3 units' radius and of ten sides, its normals smooth, lit
    // from +x; a texel three eighths of a unit across it.
    constexpr float kTexel = 0.375f, kRadius = 3.0f, kSide = 6.2831853f / 10.0f;
    const auto surface = [&](float angle) { // The flat side's own distance from the middle.
        const float in = std::remainder(angle, kSide);
        return kRadius * std::cos(kSide / 2.0f) / std::cos(in);
    };
    const Map map = [&](int x, int) {
        const float across = (static_cast<float>(x) + 0.5f - 128.0f) * kTexel;
        float nearest = 1000.0f;
        for (float angle = -1.6f; angle <= 1.6f; angle += 0.002f) {
            const float r = surface(angle);
            if (std::abs(r * std::sin(angle) - across) < 0.01f) {
                nearest = std::min(nearest, 120.0f - r * std::cos(angle));
            }
        }
        return nearest;
    };
    float most = 0.0f;
    for (float angle = -1.4f; angle <= 1.4f; angle += 0.02f) {
        const float cosine = std::cos(angle);
        const float t = std::clamp((cosine - render::kSelfFacing[0]) / (render::kSelfFacing[1] - render::kSelfFacing[0]),
                                   0.0f, 1.0f);
        const float r = surface(angle) + render::kSelfOffset;
        const glm::vec2 at(128.0f + r * std::sin(angle) / kTexel, 128.0f);
        const float share = render::self_shadow_share(map, at, 120.0f - r * cosine, {std::tan(angle) * kTexel, 0.0f});
        most = std::max(most, share * t * t * (3.0f - 2.0f * t));
    }
    CHECK(most < 0.03f);
}

TEST_CASE("characters shade themselves: what stands before a surface shades it, softly at its edge") {
    // An arm 6 units before the chest, over the texels left of 128.
    const Map map = before(114.0f, 120.0f, 128);
    const auto share = [&](float x) { return render::self_shadow_share(map, {x, 128.0f}, 120.0f, {0.0f, 0.0f}); };
    // Wholly behind it, all of the way is shut; clear of it, none.
    CHECK(share(128.0f - static_cast<float>(render::kSelfTent) - 0.5f) == doctest::Approx(1.0f));
    CHECK(share(128.0f + static_cast<float>(render::kSelfTent) + 0.5f) == 0.0f);
    // At its edge half, and between the two it falls evenly with no step.
    CHECK(share(128.0f) == doctest::Approx(0.5f));
    float last = 1.0f, steepest = 0.0f;
    for (float x = 124.0f; x <= 132.0f; x += 0.05f) {
        const float s = share(x);
        CHECK(s <= last + 1e-5f);
        steepest = std::max(steepest, last - s);
        last = s;
    }
    // (A tent 2 x kSelfTent texels wide: at its steepest a third of the way a texel.)
    CHECK(steepest <= 0.05f / static_cast<float>(render::kSelfTent) + 1e-4f);
    // What is nearer by less than the bias shades nothing: a fold of the
    // clothes is not an arm.
    const Map fold = before(120.0f - 0.8f * render::kSelfBias[0], 120.0f, 128);
    CHECK(render::self_shadow_share(fold, {120.0f, 128.0f}, 120.0f, {0.0f, 0.0f}) == 0.0f);
    const Map thing = before(120.0f - 1.05f * render::kSelfBias[1], 120.0f, 128);
    CHECK(render::self_shadow_share(thing, {120.0f, 128.0f}, 120.0f, {0.0f, 0.0f}) == doctest::Approx(1.0f));
    // Nothing nearer the light than the point: the point's own side of the
    // arm, lit, with the chest behind it in the map's other texels.
    CHECK(render::self_shadow_share(map, {120.0f, 128.0f}, 114.0f, {0.0f, 0.0f}) == 0.0f);
}

TEST_CASE("characters shade themselves: the filter's weights add up to one wherever the point lies in a texel") {
    const Map all = [](int, int) { return 0.0f; };
    for (float fx = 0.0f; fx < 1.0f; fx += 0.125f) {
        for (float fy = 0.0f; fy < 1.0f; fy += 0.125f) {
            CHECK(render::self_shadow_share(all, {64.0f + fx, 200.0f + fy}, 50.0f, {0.0f, 0.0f}) == doctest::Approx(1.0f));
        }
    }
    // A tent's weight: whole at the point, none from kSelfTent texels off.
    CHECK(render::self_tent(0.0f) == 1.0f);
    CHECK(render::self_tent(static_cast<float>(render::kSelfTent)) == 0.0f);
    CHECK(render::self_tent(-static_cast<float>(render::kSelfTent) - 1.0f) == 0.0f);
}
