#include "openbl/formats/ain.hpp"
#include "openbl/formats/bsp.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/phy.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/ragdoll.hpp"
#include "openbl/sim/collision.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/sound.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/sim/zombie.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

using namespace openbl;

namespace {

constexpr const char* kRunnerModel = "models/character/monster/tzimisce/creation3/tzim3.mdl";

struct Map609 {
    explicit Map609(const std::filesystem::path& dir)
        : fs(dir), rules(sim::Rules::load(fs)), bsp(formats::parse_bsp(*fs.read("maps/hw_609_1.bsp"))),
          world(bsp) {
        world.set_rules(&rules);
        world.set_files(&fs);
        world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
        world.start();
        world.spawn_player();
        world.advance(0.1);
    }
    sim::EntityId make(const std::string& classname, const formats::Vec3& at) {
        const sim::EntityId id = world.create(
            {{"classname", classname},
             {"origin", std::to_string(at[0]) + " " + std::to_string(at[1]) + " " + std::to_string(at[2])},
             {"angles", "0 0 0"},
             {"model", kRunnerModel}});
        world.spawn(id);
        return id;
    }
    // The middle of brush model `index`'s volume (a trigger's), where its
    // entity puts it.
    formats::Vec3 middle(sim::EntityId trigger) const {
        const sim::Entity& t = *world.entity(trigger);
        const auto index = static_cast<std::size_t>(std::stoi(std::string(t.value("model")).substr(1)));
        const formats::BspModel& m = bsp.models[index];
        const formats::Vec3 o = t.origin();
        return {o[0] + (m.mins[0] + m.maxs[0]) * 0.5f, o[1] + (m.mins[1] + m.maxs[1]) * 0.5f,
                o[2] + (m.mins[2] + m.maxs[2]) * 0.5f};
    }
    vfs::GameFileSystem fs;
    sim::Rules rules;
    formats::BspFile bsp;
    sim::World world;
};

} // namespace

TEST_CASE("Runners integration: their ways take the runner hull's walked links") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Map609 m(*dir);
    const auto graph = game::NavGraph::load(m.fs, "hw_609_1");
    REQUIRE(graph);
    // In the basement a link from the southeast to the northeast is hull
    // 13's alone (move type 1): a runner's way takes it, a man's cannot.
    const formats::Vec3 a{341.0f, -419.0f, -250.0f}, b{168.0f, 290.0f, -250.0f};
    const sim::EntityId runner = m.make("npc_VTzimisceRunner", a);
    const sim::EntityId man = m.make("npc_VHuman", a);
    const auto way = graph->path(m.world, runner, a, b);
    REQUIRE(way.size() == 3);
    CHECK(way[0] == a);
    CHECK(way[1] == b);
    const auto other = graph->path(m.world, man, a, b);
    CHECK((other.empty() || other.size() > 3 || other[1] != b));
}

TEST_CASE("Runners integration: no NPC's way takes a link it could only jump") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Map609 m(*dir);
    // Two nodes on the basement's floor, a man's walk apart, and one link
    // between them: a way takes it if it is walked (bit 1, alone or with the
    // jump), never if it could only be jumped (2): no NPC has the jump.
    const formats::Vec3 a{-463.0f, 345.0f, -250.0f}, b{-455.0f, 288.0f, -250.0f};
    const sim::EntityId man = m.make("npc_VHuman", a);
    for (const std::int32_t moves : {1, 2, 3}) {
        CAPTURE(moves);
        formats::AinGraph ain;
        for (const formats::Vec3& at : {a, b}) {
            formats::AinNode n;
            n.origin = at;
            ain.nodes.push_back(n);
        }
        formats::AinLink link;
        link.source = 0;
        link.dest = 1;
        link.hull_moves.assign(sim::kRunnerHull + 1, 0);
        link.hull_moves[0] = moves;
        ain.links.push_back(link);
        const game::NavGraph graph(std::move(ain));
        const auto way = graph.path(m.world, man, a, b);
        CHECK(way.empty() == (moves == 2));
    }
}

TEST_CASE("Runners integration: a trigger_small_hull makes a runner small and crawling until it leaves") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Map609 m(*dir);
    game::NpcActions actions(m.fs);
    std::vector<sim::EntityId> pipes = m.world.find_by_class("trigger_small_hull");
    REQUIRE(pipes.size() == 5);
    const sim::EntityId runner = m.make("npc_VTzimisceRunner", {0.0f, 0.0f, -250.0f});
    auto* npc = dynamic_cast<sim::Npc*>(m.world.entity(runner));
    REQUIRE(npc);
    float t = 1.0f;
    // Out of the pipes, its own walk and idle; asked to run, its walk (its
    // model tags its run ACT_WALK and has no ACT_RUN).
    CHECK(npc->value("small_hull") != "1");
    REQUIRE(actions.loop(m.world, runner, "ACT_RUN", t));
    CHECK(actions.playing(runner)->activity == "ACT_WALK");
    CHECK(actions.ground_speed(m.world, runner, "ACT_RUN") > 400.0f);
    // Every pipe's trigger shrinks it: the basement's (spawnflags 2) and
    // the one upstairs for the player alone (spawnflags 1).
    for (const sim::EntityId pipe : pipes) {
        CAPTURE(m.world.entity(pipe)->spawnflags());
        npc->place(m.world, m.middle(pipe), 0.0f);
        m.world.advance(0.05);
        CHECK(npc->value("small_hull") == "1");
        const sim::NpcHull hull = sim::npc_hull(*npc);
        CHECK(hull.maxs[0] == doctest::Approx(3.0f));
        // Its crawl: ACT_WALK, ACT_RUN, ACT_IDLE and ACT_FIDGET as its
        // ACT_TZ_*2; a walk started big is started anew.
        REQUIRE(actions.loop(m.world, runner, "ACT_RUN", t));
        CHECK(actions.playing(runner)->activity == "ACT_TZ_RUN2");
        REQUIRE(actions.loop(m.world, runner, "ACT_WALK", t));
        CHECK(actions.playing(runner)->activity == "ACT_TZ_WALK2");
        REQUIRE(actions.loop(m.world, runner, "ACT_IDLE", t));
        CHECK(actions.playing(runner)->activity == "ACT_TZ_IDLE2");
        REQUIRE(actions.loop(m.world, runner, "ACT_FIDGET", t));
        CHECK(actions.playing(runner)->activity == "ACT_TZ_FIDGET2");
        // Out of it again: its own size and walk.
        npc->place(m.world, {0.0f, 0.0f, -250.0f}, 0.0f);
        m.world.advance(0.05);
        CHECK(npc->value("small_hull") == "0");
        CHECK(sim::npc_hull(*npc).maxs[0] == doctest::Approx(12.0f));
        REQUIRE(actions.loop(m.world, runner, "ACT_WALK", t));
        CHECK(actions.playing(runner)->activity == "ACT_WALK");
    }
    // Made small and normal at the same time (one pipe left as the next is
    // entered), it stays small.
    npc->notify_small(m.world);
    npc->notify_normal(m.world);
    CHECK(npc->value("small_hull") == "1");
    m.world.advance(0.05);
    npc->notify_normal(m.world);
    CHECK(npc->value("small_hull") == "0");
    // Others make nothing of it.
    const sim::EntityId man = m.make("npc_VHuman", {0.0f, 0.0f, -250.0f});
    auto* human = dynamic_cast<sim::Npc*>(m.world.entity(man));
    human->place(m.world, m.middle(pipes.back()), 0.0f);
    m.world.advance(0.05);
    CHECK(human->value("small_hull") != "1");
}

TEST_CASE("Runners integration: every knockback its uppercut; its steps a breath, its attacks a grunt") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Map609 m(*dir);
    game::NpcActions actions(m.fs);
    std::mt19937 rng(3);
    const sim::EntityId runner = m.make("npc_VTzimisceRunner", {0.0f, 0.0f, -250.0f});
    // Struck from any side, whatever the blow's hit record names.
    const std::array<std::vector<std::string>, 4> reactions{
        std::vector<std::string>{"ACT_KNOCKBACK_SMALL_HIGH_BACK"}, {}, {}, {}};
    for (const formats::Vec3 from :
         {formats::Vec3{100, 0, -250}, formats::Vec3{-100, 0, -250}, formats::Vec3{0, 100, -250}}) {
        CHECK(actions.react(m.world, runner, from, sim::DefenderReaction::Hit, &reactions, "", false, 10.0f,
                            1.0f, rng) == "knockback");
        actions.stop(m.world, runner);
    }
    const auto own = [&] {
        std::vector<std::string> out;
        for (const auto& [id, s] : m.world.sounds()) {
            if (s.source == runner) {
                out.push_back(s.path);
            }
        }
        return out;
    };
    // A step on event 2050 or 2051, then a breath on the same channel, which
    // stops it.
    for (const int event : {2050, 2051}) {
        sim::play_npc_footstep(m.world, runner, event);
        const auto heard = own();
        REQUIRE(heard.size() == 1);
        CHECK(heard[0].find("TC_Runner/Breath") != std::string::npos);
    }
    // The grunt as it attacks cuts the breath short.
    sim::play_runner_exert(m.world, runner);
    const auto heard = own();
    REQUIRE(heard.size() == 1);
    CHECK(heard[0].find("TC_Runner/Exert_Heavy_") != std::string::npos);
}

TEST_CASE("Runners integration: a dead runner falls limp in one piece") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Map609 m(*dir);
    const auto mdl = formats::parse_mdl(*m.fs.read(kRunnerModel));
    const auto phy_data = m.fs.read("models/character/monster/tzimisce/creation3/tzim3.phy");
    REQUIRE(phy_data);
    const auto phy = formats::parse_phy(*phy_data);
    // On the basement's floor, struck from the south as a blow throws the
    // dead (120 units/s away, 40 up), and as a flying knockback launches.
    const sim::EntityId runner = m.make("npc_VTzimisceRunner", {-100.0f, 40.0f, -250.0f});
    const formats::Vec3 at = m.world.entity(runner)->position();
    for (const formats::Vec3 thrown : {formats::Vec3{0, 120, 40}, formats::Vec3{0, 400, 300}}) {
        CAPTURE(thrown[1]);
        auto ragdoll =
            game::Ragdoll::make(mdl, phy, game::Ragdoll::placed_pose(mdl, at, {0, 270, 0}), thrown);
        REQUIRE(ragdoll);
        const auto start = ragdoll->pose();
        const auto length = [&](const std::vector<formats::MdlMatrix>& p, std::size_t b) {
            const auto& a = p[b];
            const auto& c = p[static_cast<std::size_t>(mdl.bones[b].parent)];
            return std::hypot(a[0][3] - c[0][3], a[1][3] - c[1][3], a[2][3] - c[2][3]);
        };
        float worst = 0.0f, far = 0.0f;
        for (int i = 0; i < 60 * 6 && !ragdoll->asleep(); ++i) {
            ragdoll->step(m.world, 1.0f / 60.0f, runner);
            const auto now = ragdoll->pose();
            const formats::Vec3 c = ragdoll->centre();
            for (std::size_t b = 0; b < now.size(); ++b) {
                far =
                    std::max(far, std::hypot(now[b][0][3] - c[0], now[b][1][3] - c[1], now[b][2][3] - c[2]));
                if (mdl.bones[b].parent >= 0) {
                    worst = std::max(worst, length(now, b) - length(start, b));
                }
            }
        }
        CHECK(ragdoll->asleep());
        // A little give as it lands, none once it lies (the bodies once flew
        // hundreds of units apart: docs/scripting/melee.md#ragdolls).
        CHECK(worst < 8.0f);
        CHECK(far < 60.0f);
        // Down on the floor, nothing under it.
        const auto lying = ragdoll->pose();
        int below = 0, stretched = 0;
        for (std::size_t b = 0; b < lying.size(); ++b) {
            below += lying[b][2][3] < at[2] - 4.0f ? 1 : 0;
            if (mdl.bones[b].parent >= 0) {
                stretched += length(lying, b) > length(start, b) + 2.0f ? 1 : 0;
            }
        }
        CHECK(stretched == 0);
        CHECK(below == 0);
        CHECK(ragdoll->centre()[2] < at[2] + 30.0f);
    }
}

TEST_CASE("Runners integration: a runner killed is blown apart into its template's gibs and a blood burst; its "
          "body, frozen and burning not, fades out from 10 s") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Map609 m(*dir);
    CHECK(sim::gibs_on_death("npc_VTzimisceRunner", 0)); // Its ShouldGib (0x103c3040): always.
    CHECK_FALSE(sim::gibs_on_death("npc_VTzimisce", 0));
    CHECK(sim::gibs_on_death("npc_VHuman", sim::damage_bits::AlwaysGib));
    CHECK_FALSE(sim::gibs_on_death("npc_VHuman", sim::damage_bits::AlwaysGib | sim::damage_bits::NeverGib));
    const sim::EntityId runner = m.world.create({{"classname", "npc_VTzimisceRunner"},
                                                 {"origin", "-100 40 -250"},
                                                 {"angles", "0 0 0"},
                                                 {"model", kRunnerModel},
                                                 {"stattemplate", "TzimisceCreation3"}});
    m.world.spawn(runner);
    REQUIRE(m.world.character(runner));
    CHECK(m.world.character(runner)->burning_death); // Has_Burning_Death 1, which the gibs pass over.
    (void)m.world.take_burnings();
    const sim::EntityId before = static_cast<sim::EntityId>(m.world.entity_count());
    (void)m.world.take_bone_particles();
    REQUIRE(m.world.hurt_npc(runner, 10000.0f, 0, sim::kNoEntity));
    m.world.advance(0.05);
    // Event_Gibbed's explosive gibs: the burst at its spine for 5 s, and
    // CorpseFade: the body kept, whole until 10 s, then fading; but hidden
    // (its ScriptHide), so that only the pieces are seen.
    const std::vector<sim::World::BoneParticle> bursts = m.world.take_bone_particles();
    REQUIRE(bursts.size() == 1);
    CHECK(bursts[0].entity == runner);
    CHECK(bursts[0].particle == "D_Thaum_Bld_Cauldron_Explode_Tgt_Emitter");
    CHECK(bursts[0].bone == "Bip01 Spine2");
    CHECK(bursts[0].seconds == doctest::Approx(5.0f));
    CHECK((m.world.character(runner)->misc_flags & (1u << 3)) != 0); // Allow_Thaum_Exp.
    const auto* body = dynamic_cast<const sim::Npc*>(m.world.entity(runner));
    REQUIRE(body);
    CHECK_FALSE(body->removed());
    CHECK(body->script_hidden());
    REQUIRE(body->corpse_fade_start() >= 0);
    const double faded = body->corpse_fade_start();
    CHECK(body->alpha(faded + 9.9) == doctest::Approx(1.0f));
    CHECK(body->alpha(faded + 10.0) == doctest::Approx(248.0f / 255.0f));
    CHECK(body->alpha(faded + 10.15) == doctest::Approx(241.0f / 255.0f));
    CHECK(body->alpha(faded + 13.55) == doctest::Approx(3.0f / 255.0f));
    CHECK(body->alpha(faded + 13.65) == doctest::Approx(0.0f));
    CHECK(m.world.take_burnings().empty());
    // The template's DeathGib, hgibs_TZ3_Runner.mdl, broken into the pieces
    // its .phy lists (runner_head, runner_l_arm, ...), and the head gib.
    int pieces = 0, heads = 0;
    for (sim::EntityId id = before; id < m.world.entity_count(); ++id) {
        const sim::Entity* e = m.world.entity(id);
        if (!e || e->removed()) {
            continue;
        }
        const std::string model = formats::normalize_game_path(std::string(e->value("model")));
        pieces += model.find("gibs/runner_") != std::string::npos ? 1 : 0;
        heads += model == "models/gibs/hgibs.mdl" ? 1 : 0;
    }
    CHECK(pieces >= 3);
    CHECK(heads == 1);
    // Removed 0.2 s after its alpha reaches 0 (13.8 s).
    for (int i = 0; i < 134 && !body->removed(); ++i) {
        m.world.advance(0.1);
    }
    CHECK_FALSE(body->removed());
    m.world.advance(0.5);
    CHECK(body->removed());
}

TEST_CASE("Runners integration: the bedroom door's env_physexplosion reaches the runner glenn behind it and blows "
          "him apart") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    // beddoor-logic_relay (the first runner's OnDeath) sets off "boom"
    // (magnitude 600, radius 128) 0.03 s on. Explode (0x1004ec60) skips
    // only the player of what has a physics object, and an NPC has its
    // shadow hull, so glenn, about 100 units off, takes some 560 plain
    // points against his 56: his ShouldGib always says yes.
    Map609 m(*dir);
    const std::vector<sim::EntityId> glenns = m.world.find_by_name("glenn");
    REQUIRE(glenns.size() == 1);
    const sim::EntityId glenn = glenns.front();
    REQUIRE(m.world.character(glenn));
    REQUIRE_FALSE(sim::dead(*m.world.character(glenn)));
    sim::EntityId boom = sim::kNoEntity;
    for (const sim::EntityId id : m.world.find_by_name("boom")) {
        if (m.world.entity(id)->classname() == "env_physexplosion") {
            boom = id;
        }
    }
    REQUIRE(boom != sim::kNoEntity);
    const auto t = m.world.phys_blast_target(glenn);
    REQUIRE(t);
    CHECK(t->npc);
    const formats::Vec3 at = m.world.entity(boom)->position();
    const float d = std::sqrt((t->target[0] - at[0]) * (t->target[0] - at[0]) +
                              (t->target[1] - at[1]) * (t->target[1] - at[1]) +
                              (t->target[2] - at[2]) * (t->target[2] - at[2]));
    MESSAGE("glenn's body target is " << d << " units from the blast");
    CHECK(d < 128.0f);
    (void)m.world.take_bone_particles();
    REQUIRE(m.world.fire_input(boom, "Explode", "", sim::kNoEntity, sim::kNoEntity));
    m.world.advance(0.05);
    CHECK(sim::dead(*m.world.character(glenn)));
    const std::vector<sim::World::BoneParticle> bursts = m.world.take_bone_particles();
    REQUIRE(bursts.size() == 1); // Event_Gibbed's burst.
    CHECK(bursts[0].entity == glenn);
}

TEST_CASE("Runners integration: low eyes and a low body; grown back on a pipe's curved floor") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Map609 m(*dir);
    sim::Player& player = *m.world.player();
    REQUIRE(player.teleport(m.world, {150.0f, -235.0f, -255.0f}));
    // In the basement's east pipe, facing the room: its eyes are 18 units
    // up (its model has none of its own), under the pipe's roof, and it
    // sees the player.
    const sim::EntityId runner = m.make("npc_VTzimisceRunner", {450.0f, -235.0f, -240.0f});
    m.world.entity(runner)->face(m.world, 180.0f);
    bool seen = false;
    for (int i = 0; i < 20 && !seen; ++i) {
        m.world.advance(0.05);
        const sim::Awareness* a = m.world.perception().awareness(runner);
        seen = a && a->sees;
    }
    CHECK(seen);
    // Traces meet its own hull, 24 units high, not a man's.
    const sim::EntityId other = m.make("npc_VTzimisceRunner", {0.0f, 0.0f, -250.0f});
    const formats::Vec3 at = m.world.entity(other)->position();
    constexpr std::int32_t mask = sim::contents::Monster;
    const sim::Trace over = m.world.trace({at[0] - 100, at[1], at[2] + 40}, {at[0] + 100, at[1], at[2] + 40},
                                          {0, 0, 0}, {0, 0, 0}, mask, sim::kNoEntity);
    CHECK(over.fraction == doctest::Approx(1.0f));
    const sim::Trace into = m.world.trace({at[0] - 100, at[1], at[2] + 12}, {at[0] + 100, at[1], at[2] + 12},
                                          {0, 0, 0}, {0, 0, 0}, mask, sim::kNoEntity);
    CHECK(into.fraction < 1.0f);
    CHECK(into.entity == static_cast<std::int32_t>(other));
    // Small at the bottom of the pipe's mouth, where a normal hull would
    // stand in its curved sides: grown back, it stands on the curve.
    auto* npc = dynamic_cast<sim::Npc*>(m.world.entity(other));
    npc->notify_small(m.world);
    constexpr std::int32_t solid = sim::contents::Solid | sim::contents::MonsterClip;
    const sim::Trace floor = m.world.trace({341, -227, -230}, {341, -227, -300}, sim::kRunnerSmallHullMins,
                                           sim::kRunnerSmallHullMaxs, solid, other);
    REQUIRE(floor.fraction < 1.0f);
    npc->place(m.world, floor.end, 180.0f);
    const formats::Vec3 low = npc->position();
    REQUIRE(m.world.trace(low, low, sim::kRunnerHullMins, sim::kRunnerHullMaxs, solid, other).start_solid);
    m.world.advance(0.05);
    npc->notify_normal(m.world);
    const formats::Vec3 high = npc->position();
    CHECK(high[2] > low[2]);
    CHECK(high[2] < low[2] + 18.0f);
    CHECK(!m.world.trace(high, high, sim::kRunnerHullMins, sim::kRunnerHullMaxs, solid, other).start_solid);
}
