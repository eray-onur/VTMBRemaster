// The luxels past a lightmap's edges, for the smooth lighting
// (docs/RENDERING.md#smooth-lighting).

#include "openbl/formats/lightmap_ring.hpp"

#include <doctest/doctest.h>

#include <cmath>

using namespace openbl;
using namespace openbl::formats;

namespace {

// A rectangle of the floor z = 0, its lightmap a luxel per 16 units.
void add_floor(BspFile& bsp, float x0, float y0, float x1, float y1) {
    const auto first = static_cast<std::uint16_t>(bsp.vertices.size());
    bsp.vertices.insert(bsp.vertices.end(), {Vec3{x0, y0, 0}, Vec3{x0, y1, 0}, Vec3{x1, y1, 0}, Vec3{x1, y0, 0}});
    BspFace f;
    f.first_edge = static_cast<std::int32_t>(bsp.surf_edges.size());
    f.num_edges = 4;
    for (std::uint16_t i = 0; i < 4; ++i) {
        bsp.surf_edges.push_back(static_cast<std::int32_t>(bsp.edges.size()));
        bsp.edges.push_back({static_cast<std::uint16_t>(first + i), static_cast<std::uint16_t>(first + (i + 1) % 4)});
    }
    f.styles.fill(255);
    f.styles[0] = 0;
    f.light_offset = 0;
    f.lightmap_mins = {static_cast<std::int32_t>(std::floor(x0 / 16)), static_cast<std::int32_t>(std::floor(y0 / 16))};
    f.lightmap_size = {static_cast<std::int32_t>(std::ceil(x1 / 16)) - f.lightmap_mins[0],
                       static_cast<std::int32_t>(std::ceil(y1 / 16)) - f.lightmap_mins[1]};
    bsp.faces.push_back(f);
}

BspFile floor_map() {
    BspFile bsp;
    bsp.planes.push_back({{0, 0, 1}, 0, 2});
    BspTexInfo ti;
    ti.texture_vecs = {{{4, 0, 0, 0}, {0, -4, 0, 0}}};
    ti.lightmap_vecs = {{{1.0f / 16, 0, 0, 0}, {0, 1.0f / 16, 0, 0}}};
    bsp.texinfos.push_back(ti);
    return bsp;
}

} // namespace

TEST_CASE("Lightmap rings: a touching face's luxels lie past the edge, on the same places") {
    BspFile bsp = floor_map();
    add_floor(bsp, 0, 0, 72, 64);   // Its edge half way between luxels 4 and 5.
    add_floor(bsp, 72, 0, 160, 64); // Goes on from it: its luxel 0 is the first's 4.
    add_floor(bsp, 0, 80, 72, 144); // Across a wall 16 units thick from the first.
    const auto rings = lightmap_ring_sources(bsp);
    REQUIRE(rings.size() == 3);
    REQUIRE(bsp.faces[0].lightmap_size == std::array<std::int32_t, 2>{5, 4});
    std::size_t right = 0;
    for (const auto& r : rings[0]) {
        CHECK(r.face == 1);
        CHECK(r.same_frame);
        CHECK(r.x == 6); // The second's luxel 2.
        CHECK(r.s == doctest::Approx(2.0f));
        CHECK(r.t == doctest::Approx(static_cast<float>(r.y)));
        ++right;
    }
    CHECK(right == 5); // Rows 0 to 4: past the ends neither face has light.
    for (const auto& r : rings[1]) {
        CHECK(r.face == 0);
        CHECK(r.x == -1);
        CHECK(r.s == doctest::Approx(3.0f));
    }
    CHECK(rings[1].size() == 5);
    CHECK(rings[2].empty());
}

TEST_CASE("Lightmap rings: a door flush with the floor is no part of it") {
    BspFile bsp = floor_map();
    add_floor(bsp, 0, 0, 64, 64);
    add_floor(bsp, 64, 0, 128, 64);
    BspModel world, door;
    world.num_faces = 1;
    door.first_face = 1;
    door.num_faces = 1;
    bsp.models = {world, door};
    const auto rings = lightmap_ring_sources(bsp);
    CHECK(rings[0].empty());
    CHECK(rings[1].empty());
}

TEST_CASE("Lightmap rings: what no face holds goes on straight, so the filter meets the edge luxels") {
    // 3 x 2 luxels, one of the ring given.
    constexpr std::size_t w = 3, h = 2, stride = w + 2;
    std::vector<std::array<float, 3>> block(stride * (h + 2));
    std::vector<std::uint8_t> known(block.size());
    const float in[h][w] = {{1, 2, 5}, {3, 3, 4}};
    for (std::size_t y = 0; y < h; ++y) {
        for (std::size_t x = 0; x < w; ++x) {
            block[(y + 1) * stride + x + 1] = {in[y][x], 0, 0};
        }
    }
    block[1 * stride + 4] = {7, 0, 0};
    known[1 * stride + 4] = 1;
    extend_lightmap_ring(block, known, w, h);
    const auto at = [&](std::size_t x, std::size_t y) { return block[y * stride + x][0]; };
    CHECK(at(0, 1) == doctest::Approx(0));
    CHECK(at(4, 1) == doctest::Approx(7)); // Kept.
    CHECK(at(4, 2) == doctest::Approx(5));
    // The B-spline at a corner luxel is the luxel itself.
    const float k[3] = {1.0f / 6, 4.0f / 6, 1.0f / 6};
    float corner = 0;
    for (std::size_t y = 0; y < 3; ++y) {
        for (std::size_t x = 0; x < 3; ++x) {
            corner += k[y] * k[x] * at(x, y);
        }
    }
    CHECK(corner == doctest::Approx(1));
    // A lightmap one luxel wide goes on as it is.
    std::vector<std::array<float, 3>> one(9);
    std::vector<std::uint8_t> none(9);
    one[4] = {2, 0, 0};
    extend_lightmap_ring(one, none, 1, 1);
    for (const auto& c : one) {
        CHECK(c[0] == doctest::Approx(2));
    }
}
