#include "openbl/formats/ain.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/formats/entity_patch.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/nav_build.hpp"
#include "openbl/game/session.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>

using namespace openbl;
using namespace openbl::test;

namespace {

std::string_view text_of(const std::vector<std::byte>& data) {
    return {reinterpret_cast<const char*>(data.data()), data.size()};
}

bool linked(const formats::AinGraph& g, std::int32_t a, std::int32_t b) {
    return std::any_of(g.links.begin(), g.links.end(), [&](const formats::AinLink& l) {
        return (l.source == a && l.dest == b) || (l.source == b && l.dest == a);
    });
}

} // namespace

TEST_CASE("Node graphs integration: each written again is the same file, its zones counted as the original's") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    std::size_t graphs = 0;
    for (const auto& path : fs.list_files()) {
        if (!path.ends_with(".ain")) {
            continue;
        }
        INFO(path);
        const auto data = fs.read(path);
        REQUIRE(data);
        const formats::AinGraph graph = formats::parse_ain(text_of(*data));
        CHECK((formats::write_ain(graph) == text_of(*data)));
        formats::AinGraph counted = graph;
        for (auto& n : counted.nodes) {
            n.zone = 0;
            n.link_count = 0;
        }
        counted.zones.clear();
        game::count_nav_zones(counted);
        CHECK(counted.zones == graph.zones);
        CHECK(std::equal(counted.nodes.begin(), counted.nodes.end(), graph.nodes.begin(), graph.nodes.end(),
                         [](const formats::AinNode& a, const formats::AinNode& b) {
                             return a.zone == b.zone && a.link_count == b.link_count;
                         }));
        ++graphs;
    }
    CHECK(graphs == 100);
}

TEST_CASE("Node graphs integration: a map's node entities are its graph's nodes, in every map") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    std::size_t graphs = 0, nodes = 0;
    for (const auto& path : fs.list_files()) {
        if (!path.ends_with(".ain")) {
            continue;
        }
        INFO(path);
        const std::string map = "maps/" + path.substr(path.rfind('/') + 1, path.size() - path.rfind('/') - 5) + ".bsp";
        const auto data = fs.read(path), bsp = fs.read(map);
        REQUIRE(data);
        REQUIRE(bsp);
        const formats::AinGraph graph = formats::parse_ain(text_of(*data));
        const auto found = game::nav_nodes(formats::parse_bsp_entity_pairs(formats::bsp_entity_text(*bsp)));
        CHECK(game::nav_nodes_are(found, graph));
        // And their facing.
        for (std::size_t i = 0; i < std::min(found.size(), graph.nodes.size()); ++i) {
            if (found[i].yaw != graph.nodes[i].yaw) {
                FAIL_CHECK("node " << i << " faces " << graph.nodes[i].yaw << ", its entity " << found[i].yaw);
                break;
            }
        }
        ++graphs;
        nodes += found.size();
    }
    CHECK(graphs == 100);
    CHECK(nodes == 11305);
}

TEST_CASE("Node graphs integration: made again for a map; a new node gets its links, one gone takes its own") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto data = fs.read("maps/graphs/sm_pawnshop_1.ain");
    const auto map = fs.read("maps/sm_pawnshop_1.bsp");
    REQUIRE(data);
    REQUIRE(map);
    const formats::AinGraph shipped = formats::parse_ain(text_of(*data));
    const formats::BspFile bsp = formats::parse_bsp(*map);
    const std::vector<game::NavNode> nodes = game::nav_nodes(bsp);
    REQUIRE(nodes.size() == 5);
    const game::NavBuildWorld built(bsp, fs);

    // Nothing changed: the same file.
    const game::NavRebuild same = game::rebuild_nav_graph(built.world(), nodes, &shipped);
    CHECK_FALSE(same.changed());
    CHECK(same.nodes_kept == 5);
    CHECK(same.links_kept == 6);
    CHECK((formats::write_ain(same.graph) == text_of(*data)));

    // A node between the first and the third (64 units apart on one floor),
    // and one far over the roof.
    std::vector<game::NavNode> more = nodes;
    more.push_back({0, {-1804, -2672, 153}, 90.0f, 40, false});
    more.push_back({0, {-1804, -2672, 4000}, 0.0f, 41, false});
    const game::NavRebuild grown = game::rebuild_nav_graph(built.world(), more, &shipped);
    CHECK(grown.nodes_kept == 5);
    CHECK(grown.nodes_new == 2);
    CHECK(grown.links_kept == 6);
    CHECK(grown.links_made >= 2);
    REQUIRE(grown.graph.nodes.size() == 7);
    CHECK(linked(grown.graph, 5, 0));
    CHECK(linked(grown.graph, 5, 2));
    CHECK(grown.graph.nodes[5].hull_offsets[0] == doctest::Approx(shipped.nodes[0].hull_offsets[0]).epsilon(0.01));
    CHECK(grown.graph.nodes[5].hull_offsets[1] == doctest::Approx(0.1f)); // A hull the graph is not for.
    CHECK(grown.graph.nodes[5].zone == 4);
    CHECK(grown.graph.nodes[5].yaw == 90.0f);
    CHECK(grown.graph.nodes[5].link_count >= 2);
    CHECK(grown.graph.editor_ids[5] == 40);
    CHECK(grown.graph.nodes[6].zone == 1); // Alone.
    CHECK(grown.graph.nodes[6].link_count == 0);
    CHECK(grown.graph.zones == std::vector<std::int32_t>{0, 2, 0, 0, 6});
    // The shipped links stand first, as they were.
    for (std::size_t i = 0; i < shipped.links.size(); ++i) {
        CHECK(grown.graph.links[i].source == shipped.links[i].source);
        CHECK(grown.graph.links[i].dest == shipped.links[i].dest);
    }
    // It reads as any graph.
    const formats::AinGraph again = formats::parse_ain(formats::write_ain(grown.graph));
    CHECK(again.nodes.size() == 7);
    CHECK(again.links.size() == grown.graph.links.size());
    CHECK(again.nodes[0].mask_bit(5)); // The first node's neighbour, and it the new one's.
    CHECK(again.nodes[5].mask_bit(0));

    // The fourth node gone (linked to the second and the fifth), the second moved a little.
    std::vector<game::NavNode> fewer = nodes;
    fewer.erase(fewer.begin() + 3);
    fewer[1].origin[0] += 8.0f;
    const game::NavRebuild shrunk = game::rebuild_nav_graph(built.world(), fewer, &shipped);
    CHECK(shrunk.nodes_kept == 3);
    CHECK(shrunk.nodes_gone == 2);
    CHECK(shrunk.nodes_new == 1);
    CHECK(shrunk.links_kept == 2); // First to third, first to fifth.
    CHECK(shrunk.links_gone == 4);
    CHECK(linked(shrunk.graph, 0, 2));
    CHECK(linked(shrunk.graph, 0, 3));
    CHECK(linked(shrunk.graph, 0, 1)); // The moved one, found again.
    for (const formats::AinNode& n : shrunk.graph.nodes) {
        CHECK(n.mask.size() == 1);
        CHECK((n.mask[0] >> 4) == 0u);
    }

    // And every link looked for: those of the shipped graph are found.
    const game::NavRebuild all = game::rebuild_nav_graph(built.world(), nodes, &shipped, true);
    for (const formats::AinLink& l : shipped.links) {
        CHECK_MESSAGE(linked(all.graph, l.source, l.dest), l.source << " to " << l.dest);
    }
}

TEST_CASE("Node graphs integration: the game makes the graph again for a map whose nodes a mod changes") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    TempDir tmp;
    const auto mod = tmp.path() / "m";
    write_raw(mod / "openbl_mod.txt", bytes("\"Mod\"\n{\n\"id\" \"m\"\n}\n"));
    write_raw(mod / "patches" / "maps" / "sm_pawnshop_1.ent",
              bytes("{\n\"+\" \"node\"\n\"classname\" \"info_node\"\n\"nodeid\" \"40\"\n\"origin\" \"-1804 -2672 153\"\n}\n"));
    const vfs::GameFileSystem fs(*dir, {mod.string()});
    REQUIRE(game::NavGraph::load(fs, "sm_pawnshop_1"));
    CHECK(game::NavGraph::load(fs, "sm_pawnshop_1")->size() == 5);
    std::string out;
    game::Session session(fs, {"Brujah", true, [&](std::string_view text) { out += text; }, {}});
    session.start("sm_pawnshop_1");
    CHECK(out.find("node graph made again") != std::string::npos);
    const auto graph = game::NavGraph::load(fs, "sm_pawnshop_1");
    REQUIRE(graph);
    CHECK(graph->size() == 6);
    // A map whose nodes are as they were keeps its graph.
    const vfs::GameFileSystem plain(*dir);
    CHECK(game::follow_nav_nodes(session.bsp(), plain, "sm_pawnshop_1").has_value());
    CHECK_FALSE(game::follow_nav_nodes(formats::parse_bsp(*plain.read("maps/sm_pawnshop_1.bsp")), plain, "sm_pawnshop_1"));
}
