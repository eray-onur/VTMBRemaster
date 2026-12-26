#include "openbl/anim/rope.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <vector>

using namespace openbl;
using anim::Vec3;

TEST_CASE("Rope: a slack chain settles into its exact rest shape") {
    // Three 50-unit links over a 100-unit span: the middle link level, the
    // outer ones at 60 degrees, so the inner nodes hang 50 sin 60 below.
    const auto nodes = anim::rope_rest_nodes({0, 0, 0}, {100, 0, 0}, 50.0f, 2);
    REQUIRE(nodes.size() == 4);
    CHECK(nodes[0] == Vec3{0, 0, 0});
    CHECK(nodes[3] == Vec3{100, 0, 0});
    CHECK(nodes[1][0] == doctest::Approx(25.0f).epsilon(0.01));
    CHECK(nodes[2][0] == doctest::Approx(75.0f).epsilon(0.01));
    CHECK(nodes[1][2] == doctest::Approx(-43.30f).epsilon(0.01));
    CHECK(nodes[2][2] == doctest::Approx(-43.30f).epsilon(0.01));
    CHECK(nodes[1][1] == doctest::Approx(0.0f));
}

TEST_CASE("Rope: no slack is a straight line") {
    const auto nodes = anim::rope_rest_nodes({0, 0, 0}, {30, 0, 30}, 0.0f, 1);
    REQUIRE(nodes.size() == 3);
    CHECK(nodes[1][0] == doctest::Approx(15.0f));
    CHECK(nodes[1][2] == doctest::Approx(15.0f));
}

TEST_CASE("Rope: the curve passes through every node") {
    const std::vector<Vec3> nodes{{0, 0, 0}, {10, 0, -5}, {20, 0, -5}, {30, 0, 0}};
    const auto curve = anim::rope_curve(nodes, 4);
    REQUIRE(curve.size() == 13);
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        for (int k = 0; k < 3; ++k) {
            CHECK(curve[i * 4][static_cast<std::size_t>(k)] == doctest::Approx(nodes[i][static_cast<std::size_t>(k)]));
        }
    }
}

TEST_CASE("Rope: a chain that moves: held at both ends it follows them, let go at one it hangs from the other, "
          "let go at both it falls") {
    const anim::Vec3 a{0, 0, 100}, b{120, 0, 100};
    const std::vector<anim::Vec3> rest = anim::rope_rest_nodes(a, b, 12.0f, 4);
    const float link = 132.0f / 5.0f;
    const auto length = [](const std::vector<anim::Vec3>& nodes) {
        float sum = 0;
        for (std::size_t i = 0; i + 1 < nodes.size(); ++i) {
            sum += std::sqrt((nodes[i + 1][0] - nodes[i][0]) * (nodes[i + 1][0] - nodes[i][0]) +
                             (nodes[i + 1][1] - nodes[i][1]) * (nodes[i + 1][1] - nodes[i][1]) +
                             (nodes[i + 1][2] - nodes[i][2]) * (nodes[i + 1][2] - nodes[i][2]));
        }
        return sum;
    };
    // Held where it hung: it stays as it hung.
    anim::RopeChain held{rest, rest, link};
    for (int i = 0; i < 300; ++i) {
        held.step(1.0f / 60.0f, a, b, false, false);
    }
    for (std::size_t i = 0; i < rest.size(); ++i) {
        CHECK(held.nodes[i][0] == doctest::Approx(rest[i][0]).epsilon(0.02));
        CHECK(held.nodes[i][2] == doctest::Approx(rest[i][2]).epsilon(0.02));
    }
    // An end moved: the chain's ends are where they are held, its length kept.
    const anim::Vec3 lower{120, 0, 40};
    for (int i = 0; i < 300; ++i) {
        held.step(1.0f / 60.0f, a, lower, false, false);
    }
    CHECK(held.nodes.front() == a);
    CHECK(held.nodes.back() == lower);
    CHECK(length(held.nodes) == doctest::Approx(134.2f).epsilon(0.03)); // The ends are that far apart now: taut.
    // Let go at its far end: it comes to hang straight down from the near one.
    anim::RopeChain hanging{rest, rest, link};
    for (int i = 0; i < 1800; ++i) {
        hanging.step(1.0f / 60.0f, a, b, false, true);
    }
    CHECK(hanging.nodes.front() == a);
    CHECK(std::abs(hanging.nodes.back()[0]) < 6.0f);
    CHECK(hanging.nodes.back()[2] == doctest::Approx(100.0f - 132.0f).epsilon(0.04));
    CHECK(length(hanging.nodes) == doctest::Approx(132.0f).epsilon(0.02));
    // Let go at both: it falls, all of it, as long as it was.
    anim::RopeChain falling{rest, rest, link};
    for (int i = 0; i < 60; ++i) {
        falling.step(1.0f / 60.0f, a, b, true, true);
    }
    for (const anim::Vec3& node : falling.nodes) {
        CHECK(node[2] < 100.0f - 250.0f); // A second's fall under 800 units a second squared, less the drag.
    }
    CHECK(length(falling.nodes) == doctest::Approx(132.0f).epsilon(0.03));
    // A long frame steps no more than eight sixtieths.
    anim::RopeChain jumped{rest, rest, link};
    jumped.step(5.0f, a, b, true, true);
    CHECK(jumped.nodes.front()[2] > 100.0f - 10.0f);
}
