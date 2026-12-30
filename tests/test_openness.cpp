#include "openbl/render/openness.hpp"

#include "openbl/core/jobs.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <vector>

using namespace openbl;
using formats::Vec3;

namespace {

struct Mesh {
    std::vector<Vec3> positions, normals;
    std::vector<std::uint32_t> indices;
};

// A box, each side with corners of its own.
void add_box(Mesh& mesh, const Vec3& lo, const Vec3& hi) {
    for (std::size_t axis = 0; axis < 3; ++axis) {
        for (int side = 0; side < 2; ++side) {
            const auto base = static_cast<std::uint32_t>(mesh.positions.size());
            for (int c = 0; c < 4; ++c) {
                Vec3 p{}, n{};
                const bool u = c == 1 || c == 2, v = c >= 2;
                p[axis] = side ? hi[axis] : lo[axis];
                p[(axis + 1) % 3] = u ? hi[(axis + 1) % 3] : lo[(axis + 1) % 3];
                p[(axis + 2) % 3] = v ? hi[(axis + 2) % 3] : lo[(axis + 2) % 3];
                n[axis] = side ? 1.0f : -1.0f;
                mesh.positions.push_back(p);
                mesh.normals.push_back(n);
            }
            for (const std::uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u}) {
                mesh.indices.push_back(base + i);
            }
        }
    }
}

// The half space below z = 0 solid, with one lit face of 257 x 257 units on
// it, a luxel every 16.
formats::BspFile floor_map() {
    formats::BspFile bsp;
    bsp.planes.resize(1);
    bsp.planes[0].normal = {0, 0, 1};
    bsp.planes[0].dist = 0;
    bsp.nodes.resize(1);
    bsp.nodes[0].children = {-1, -2};
    bsp.leafs.resize(2);
    bsp.leafs[1].contents = formats::contents::Solid;
    bsp.vertices = {{-128, -128, 0}, {128, -128, 0}, {128, 128, 0}, {-128, 128, 0}};
    bsp.edges = {{0, 1}, {1, 2}, {2, 3}, {3, 0}};
    bsp.surf_edges = {0, 1, 2, 3};
    bsp.texinfos.resize(1);
    bsp.texinfos[0].lightmap_vecs = {{{1.0f / 16, 0, 0, 0}, {0, 1.0f / 16, 0, 0}}};
    bsp.faces.resize(1);
    formats::BspFace& face = bsp.faces[0];
    face.num_edges = 4;
    face.light_offset = 0;
    face.styles = {0, 255, 255, 255, 255, 255, 255, 255};
    face.lightmap_mins = {-8, -8};
    face.lightmap_size = {16, 16};
    bsp.models.resize(1);
    bsp.models[0].num_faces = 1;
    return bsp;
}

std::array<float, 16> at(float x, float y, float z) { return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, z, 1}; }

} // namespace

TEST_CASE("Openness: a ray meets the nearest triangle, from either side") {
    Mesh mesh;
    add_box(mesh, {-8, -8, 0}, {8, 8, 16});
    add_box(mesh, {-8, -8, 40}, {8, 8, 56});
    const render::TriangleTree tree(mesh.positions, mesh.indices);
    render::TriangleTree::Hit hit;
    REQUIRE(tree.first({1, 2, 30}, {0, 0, -1}, 100, hit));
    CHECK(hit.distance == doctest::Approx(14));
    REQUIRE(tree.first({1, 2, 30}, {0, 0, 1}, 100, hit));
    CHECK(hit.distance == doctest::Approx(10));
    REQUIRE(tree.first({1, 2, 8}, {0, 0, 1}, 100, hit)); // From inside: the top's back.
    CHECK(hit.distance == doctest::Approx(8));
    CHECK_FALSE(tree.first({1, 2, 30}, {0, 0, 1}, 9, hit));
    CHECK_FALSE(tree.first({20, 2, 30}, {0, 0, 1}, 100, hit));
}

TEST_CASE("Openness: a box alone hides nothing from itself, whatever its normals") {
    Mesh mesh;
    add_box(mesh, {-16, -16, 0}, {16, 16, 32});
    for (const bool smooth : {false, true}) {
        CAPTURE(smooth);
        if (smooth) { // As a crate modelled with one normal a corner.
            for (std::size_t v = 0; v < mesh.positions.size(); ++v) {
                const Vec3& p = mesh.positions[v];
                mesh.normals[v] = {p[0] > 0 ? 0.577f : -0.577f, p[1] > 0 ? 0.577f : -0.577f, p[2] > 16 ? 0.577f : -0.577f};
            }
        }
        const render::TriangleTree tree(mesh.positions, mesh.indices);
        const auto points = render::openness_points(mesh.positions, mesh.normals, mesh.indices, tree, core::JobPool::shared());
        CHECK(points.positions.size() == (smooth ? 8 : 24));
        for (const float open : render::own_openness(points)) {
            CHECK(open == doctest::Approx(1.0f));
        }
    }
}

TEST_CASE("Openness: a table's underside is hidden by the floor and its top is not") {
    const formats::BspFile bsp = floor_map();
    Mesh mesh;
    add_box(mesh, {-30, -30, 28}, {30, 30, 32});
    const render::TriangleTree tree(mesh.positions, mesh.indices);
    const auto points = render::openness_points(mesh.positions, mesh.normals, mesh.indices, tree, core::JobPool::shared());
    const auto open = render::placed_openness(bsp, points, at(0, 0, 0), {});
    const auto high = render::placed_openness(bsp, points, at(0, 0, 200), {});
    for (std::size_t p = 0; p < open.size(); ++p) {
        CHECK(high[p] == doctest::Approx(1.0f));
        if (points.normals[p][2] > 0.5f) {
            CHECK(open[p] == doctest::Approx(1.0f));
        } else if (points.normals[p][2] < -0.5f) {
            CHECK(open[p] < 0.65f);
            CHECK(open[p] > 0.3f);
        }
    }
}

TEST_CASE("Openness: a crate darkens towards the floor it stands on, sunk into it or not") {
    const formats::BspFile bsp = floor_map();
    for (const float sunk : {0.0f, 6.0f}) {
        CAPTURE(sunk);
        Mesh mesh;
        add_box(mesh, {-20, -20, 0}, {20, 20, 40});
        const render::TriangleTree tree(mesh.positions, mesh.indices);
        const auto points = render::openness_points(mesh.positions, mesh.normals, mesh.indices, tree, core::JobPool::shared());
        const auto open = render::placed_openness(bsp, points, at(0, 0, -sunk), {});
        for (std::size_t p = 0; p < open.size(); ++p) {
            if (std::abs(points.normals[p][2]) > 0.5f) {
                continue;
            }
            const bool foot = points.positions[p][2] < 20;
            CHECK(open[p] > (foot ? 0.35f : 0.75f));
            CHECK(open[p] < (foot ? 0.7f : 1.01f));
        }
    }
}

TEST_CASE("Openness: the floor is darkened under and beside what stands on it, and not further off") {
    const formats::BspFile bsp = floor_map();
    Mesh mesh;
    add_box(mesh, {-24, -24, 0}, {24, 24, 48});
    const render::TriangleTree tree(mesh.positions, mesh.indices);
    const render::PlacedTree crate{&tree, at(0, 0, 0), {-24, -24, 0}, {24, 24, 48}};
    const auto open = render::lightmap_openness(bsp, std::span(&crate, 1), core::JobPool::shared());
    REQUIRE(open.size() == 1);
    REQUIRE(open[0].size() == 17 * 17);
    const auto luxel = [&](int x, int y) { return static_cast<int>(open[0][static_cast<std::size_t>((y + 8) * 17 + x + 8)]); };
    CHECK(luxel(0, 0) < 150);
    CHECK(luxel(2, 0) < 220);       // 8 units from its side.
    CHECK(luxel(2, 0) > luxel(0, 0));
    CHECK(luxel(3, 0) > luxel(2, 0));
    CHECK(luxel(7, 0) == 255);
    CHECK(luxel(2, 0) == doctest::Approx(luxel(-2, 0)).epsilon(0.1));
    // Nothing near it: no luxels at all.
    const render::PlacedTree far{&tree, at(900, 0, 0), {876, -24, 0}, {924, 24, 48}};
    CHECK(render::lightmap_openness(bsp, std::span(&far, 1), core::JobPool::shared())[0].empty());
}

TEST_CASE("Openness: what was found is kept in a file, and taken only for what it was found from") {
    const std::filesystem::path file = std::filesystem::temp_directory_path() / "openbl_test_openness" / "map.bin";
    std::filesystem::remove_all(file.parent_path());
    CHECK_FALSE(render::read_openness(file, 7));
    const render::OpennessRecord record{{{1, 2, 3}, {}}, {4, 5}, {{}, {6}, {}}};
    REQUIRE(render::write_openness(file, 7, record));
    const auto back = render::read_openness(file, 7);
    REQUIRE(back);
    CHECK(back->models == record.models);
    CHECK(back->placed == record.placed);
    CHECK(back->world == record.world);
    CHECK_FALSE(render::read_openness(file, 8));
    std::filesystem::resize_file(file, std::filesystem::file_size(file) - 1); // Cut short.
    CHECK_FALSE(render::read_openness(file, 7));
    std::filesystem::remove_all(file.parent_path());

    render::OpennessKey here, moved;
    formats::BspFile bsp = floor_map();
    here.add(bsp);
    bsp.planes[0].dist = 1;
    moved.add(bsp);
    CHECK(here.value() != moved.value());
}
