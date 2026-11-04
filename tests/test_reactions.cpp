#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_reactions.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/reactions.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <random>

using namespace openbl;

TEST_CASE("Player acts: levels kept for their time, refreshed, raised, cleared") {
    sim::PlayerActs acts;
    acts.criminal_act(10.0, 2, -1, "fists");
    CHECK(acts.criminal == 2);
    CHECK(acts.criminal_count == 1);
    CHECK(acts.criminal_until == doctest::Approx(15.0)); // pl_min_act_timer 5
    // A lower act keeps the level; the same one refreshes it; a higher raises it.
    acts.criminal_act(12.0, 1);
    CHECK(acts.criminal == 2);
    CHECK(acts.criminal_until == doctest::Approx(15.0));
    acts.criminal_act(13.0, 2);
    CHECK(acts.criminal_until == doctest::Approx(18.0));
    acts.criminal_act(14.0, 4, 30.0, "kill");
    CHECK(acts.criminal == 4);
    CHECK(acts.criminal_until == doctest::Approx(44.0));
    CHECK(acts.criminal_count == 4);
    acts.expire(43.0);
    CHECK(acts.criminal == 4);
    acts.expire(44.0);
    CHECK(acts.criminal == 0);
    CHECK(acts.criminal_count == 4); // The count stays: what NPCs tell new acts by.
    acts.supernatural_act(1.0, 2);
    acts.supernatural_act(2.0, 0, -1, "Clear");
    CHECK(acts.supernatural == 0);
    CHECK(acts.supernatural_count == 2);

    // -1 and absent keys never react.
    const sim::Entity e(0, {{"classname", "npc_VPedestrian"}, {"pl_criminal_flee", "2"}, {"pl_criminal_attack", "-1"}});
    CHECK(sim::reaction_level(e, "pl_criminal_flee") == 2);
    CHECK(sim::reaction_level(e, "pl_criminal_attack") == sim::kNeverReacts);
    CHECK(sim::reaction_level(e, "pl_investigate") == sim::kNeverReacts);
}

namespace {

// The hub's pedestrian_male sees the player standing before it.
struct Scene {
    vfs::GameFileSystem gfs;
    game::Session session;
    sim::World* w = nullptr;
    sim::Player* player = nullptr;
    sim::EntityId pedestrian = sim::kNoEntity, cop = sim::kNoEntity;
    explicit Scene(const std::filesystem::path& game) : gfs(game), session(gfs, {}) {
        session.start("sm_hub_1");
        w = &session.world();
        player = w->player();
        pedestrian = w->find("pedestrian_male").front();
        cop = w->find("patrol_cop").front();
    }
    // The player before `npc`, which is turned to face it (whichever side
    // of it has room).
    void face(sim::EntityId npc) {
        sim::Entity* e = w->entity(npc);
        const formats::Vec3 at = e->position();
        bool placed = false;
        for (const float degrees : {0.0f, 180.0f, 90.0f, -90.0f}) {
            const float yaw = (e->yaw() + degrees) * 3.14159265f / 180.0f;
            for (const float d : {80.0f, 60.0f, 48.0f}) {
                if (player->teleport(*w, {at[0] + d * std::cos(yaw), at[1] + d * std::sin(yaw), at[2]})) {
                    e->face(*w, e->yaw() + degrees);
                    placed = true;
                    break;
                }
            }
            if (placed) {
                break;
            }
        }
        REQUIRE(placed);
        w->advance(0.3); // A few perception ticks: it sees the player.
        REQUIRE(w->perception().awareness(npc));
        REQUIRE(w->perception().awareness(npc)->sees);
        w->reactions().take();
    }
};

} // namespace

TEST_CASE("Reactions integration: pedestrians flee crimes and the supernatural, cops suspect and attack") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*game);
    sim::World& w = *s.w;
    // pedestrian_male: pl_criminal_flee 2, pl_supernatural_flee 1, attacks never.
    s.face(s.pedestrian);
    w.criminal_act(1, -1, "fists");
    w.advance(0.2);
    CHECK(w.reactions().take().empty()); // Below its flee level.
    w.criminal_act(3, -1, "knife");
    w.advance(0.2);
    auto rs = w.reactions().take();
    REQUIRE(rs.size() == 1);
    CHECK(rs[0].npc == s.pedestrian);
    CHECK(rs[0].kind == sim::ReactionKind::Flee);
    CHECK(rs[0].level == 3);
    CHECK_FALSE(rs[0].supernatural);
    // Seen to once: the same act is not reacted to again.
    w.advance(0.2);
    CHECK(w.reactions().take().empty());
    const sim::Reactions::Witness* witness = w.reactions().witness(s.pedestrian);
    REQUIRE(witness);
    CHECK(witness->criminal_level == 3);

    // The Masquerade: a supernatural act seen in the hub (a safearea) costs a
    // violation, and the pedestrian flees; another within 300 s costs none.
    const int before = s.player->character()->current("Masquerade");
    w.supernatural_act(2, -1, "Protean");
    w.advance(0.2);
    rs = w.reactions().take();
    REQUIRE(rs.size() == 1);
    CHECK(rs[0].kind == sim::ReactionKind::Flee);
    CHECK(rs[0].supernatural);
    CHECK(s.player->character()->current("Masquerade") == before + 1);
    CHECK(w.masquerade_grace_until() == doctest::Approx(w.time() + 300.0).epsilon(0.01));
    w.supernatural_act(2, -1, "Protean");
    w.advance(0.2);
    rs = w.reactions().take();
    REQUIRE(rs.size() == 1);
    CHECK(s.player->character()->current("Masquerade") == before + 1);

    // patrol_cop (npc_VCop): attacks at criminal 1 and supernatural 1; a
    // small crime is a confrontation first, a worse one the fight. (Others
    // about see the player too: only the cop's reactions are looked at.)
    const auto of = [&](sim::EntityId npc) {
        std::vector<sim::Reaction> mine;
        for (const sim::Reaction& r : w.reactions().take()) {
            if (r.npc == npc) {
                mine.push_back(r);
            }
        }
        return mine;
    };
    // The knife is still a level-3 act for its 5 seconds: cleared first.
    w.criminal_act(0, -1, "Clear");
    w.supernatural_act(0, -1, "Clear");
    s.face(s.cop);
    CHECK(w.acts().criminal == 0);
    w.criminal_act(1, -1, "fists");
    w.advance(0.2);
    rs = of(s.cop);
    REQUIRE(rs.size() == 1);
    CHECK(rs[0].kind == sim::ReactionKind::Suspicion);
    w.criminal_act(3, -1, "knife");
    w.advance(0.2);
    rs = of(s.cop);
    REQUIRE(rs.size() == 1);
    CHECK(rs[0].kind == sim::ReactionKind::Attack);
    w.supernatural_act(1, -1, "Celerity");
    w.advance(0.2);
    rs = of(s.cop);
    REQUIRE(rs.size() == 1);
    CHECK(rs[0].kind == sim::ReactionKind::Attack);
    CHECK(rs[0].supernatural);

    // Busy NPCs (fighting, talking) do not react.
    w.reactions().set_busy([&](sim::EntityId id) { return id == s.cop; });
    w.criminal_act(3, -1, "knife");
    w.advance(0.2);
    CHECK(of(s.cop).empty());
    w.reactions().set_busy({});

    // SetRelationship on the NPC itself.
    sim::Entity* cop = w.entity(s.cop);
    CHECK(cop->value("player_reaction") == "D_NU 0");
    w.fire_input(s.cop, "SetRelationship", "player D_HT 5", s.player->id(), s.player->id());
    CHECK(cop->value("player_reaction") == "D_HT 5");

    // The investigate level, as a trigger_player_activity_level sets it.
    w.acts().investigate = 1; // patrol_cop's pl_investigate is 1.
    w.advance(0.2);
    rs = of(s.cop);
    REQUIRE_FALSE(rs.empty());
    CHECK(rs[0].kind == sim::ReactionKind::Investigate);
}

TEST_CASE("Reactions integration: a pedestrian runs from the player and cowers") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Scene s(*game);
    sim::World& w = *s.w;
    s.face(s.pedestrian);
    game::NpcActions actions(s.gfs);
    game::NpcCombat combat(s.gfs);
    combat.reset(game::NavGraph::load(s.gfs, "sm_hub_1"));
    game::NpcReactions reactions;
    reactions.reset(combat.graph());
    std::mt19937 rng(1);
    const formats::Vec3 start = w.entity(s.pedestrian)->position();
    const float before = std::hypot(start[0] - s.player->feet()[0], start[1] - s.player->feet()[1]);
    w.criminal_act(3, -1, "knife");
    w.advance(0.2);
    float t = 0;
    reactions.update(w, actions, combat, *s.player, t, 0.05f, rng);
    REQUIRE(reactions.state(s.pedestrian) == game::NpcReactions::State::Fleeing);
    const auto log = reactions.take_log();
    REQUIRE(log.size() == 1);
    CHECK(log[0] == "pedestrian_male flees (criminal 3)");
    // It runs off (ACT_PANIC_RUN), getting further from the player.
    for (int i = 0; i < 40; ++i) {
        t += 0.05f;
        w.advance(0.05);
        reactions.update(w, actions, combat, *s.player, t, 0.05f, rng);
        actions.update(w, t);
    }
    const formats::Vec3 at = w.entity(s.pedestrian)->position();
    const float after = std::hypot(at[0] - s.player->feet()[0], at[1] - s.player->feet()[1]);
    CHECK(after > before + 100.0f);
    const game::NpcActions::Playing* playing = actions.playing(s.pedestrian);
    REQUIRE(playing);
    CHECK((playing->sequence == "panic_run" || playing->sequence.find("cower") != std::string::npos));
    // Far enough, it cowers, and gets up 20 s after the fright.
    bool cowered = false;
    for (int i = 0; i < 600 && !cowered; ++i) {
        t += 0.05f;
        w.advance(0.05);
        reactions.update(w, actions, combat, *s.player, t, 0.05f, rng);
        actions.update(w, t);
        cowered = reactions.state(s.pedestrian) == game::NpcReactions::State::Cowering;
    }
    CHECK(cowered);
    for (int i = 0; i < 500 && reactions.state(s.pedestrian) != game::NpcReactions::State::None; ++i) {
        t += 0.05f;
        w.advance(0.05);
        reactions.update(w, actions, combat, *s.player, t, 0.05f, rng);
        actions.update(w, t);
    }
    CHECK(reactions.state(s.pedestrian) == game::NpcReactions::State::None);
    // Struck, an unarmed NPC runs too.
    reactions.struck(w, actions, s.pedestrian, t);
    CHECK(reactions.state(s.pedestrian) == game::NpcReactions::State::Fleeing);
    CHECK(reactions.take_log().back() == "pedestrian_male flees (struck)");
}
