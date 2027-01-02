// OpenBL's: what the player's Presence does beyond the original's
// (docs/scripting/disciplines.md#presence-beyond). The original's own rules
// are in test_discipline_targets.cpp.

#include "openbl/formats/bsp.hpp"
#include "openbl/game/discipline_victims.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_reactions.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/discipline_targets.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/reactions.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <random>
#include <string>
#include <vector>

using namespace openbl;
using State = game::NpcReactions::State;

namespace {

// A map with the game's systems a Presence works through, driven as the
// program drives them.
struct Stage {
    vfs::GameFileSystem fs;
    sim::Rules rules;
    formats::BspFile bsp;
    sim::World world;
    sim::Player* player = nullptr;
    game::NpcCombat combat;
    game::NpcActions actions;
    game::NpcReactions reactions;
    game::DisciplineVictims victims;
    std::mt19937 rng{5};
    float t = 1.0f;
    bool alone = false, steady = false, fights = true;
    std::vector<std::string> log;

    Stage(const std::filesystem::path& dir, const std::string& map)
        : fs(dir), rules(sim::Rules::load(fs)), bsp(formats::parse_bsp(*fs.read("maps/" + map + ".bsp"))), world(bsp),
          combat(fs), actions(fs) {
        world.set_files(&fs);
        world.set_rules(&rules);
        world.set_player_character(sim::Character::from_template(rules, "Player_Toreador", 1));
        world.start();
        player = &world.spawn_player();
        world.advance(0.1);
        combat.reset(game::NavGraph::load(fs, map));
        reactions.reset(combat.graph());
        combat.set_busy([this](sim::EntityId id) { return victims.held(id) || victims.afraid(id); });
        reactions.set_held([this](sim::EntityId id) { return victims.held(id); });
        reactions.set_afraid([this](sim::EntityId id) { return victims.afraid(id); });
        hits().set_presence_foe([this](sim::EntityId id) {
            return sim::DisciplineHits::PresenceFoe{fights && !victims.held(id), alone, steady};
        });
    }
    sim::DisciplineHits& hits() { return world.discipline_hits(); }
    sim::Character& me() { return *player->character(); }
    void presence(int level) {
        me().set("Presence", level);
        me().set("BloodPool", 15);
        REQUIRE(sim::activate_discipline(me(), "Presence") == sim::Activation::Activated);
    }
    const sim::DisciplineHit* under(sim::EntityId id) {
        for (const sim::DisciplineHit& h : hits().hits()) {
            if (h.aura && h.target == id) {
                return &h;
            }
        }
        return nullptr;
    }
    // The player before it, and it facing them.
    void before(sim::EntityId id, float away) {
        sim::Entity* e = world.entity(id);
        const formats::Vec3 at = e->position();
        player->teleport(world, {at[0] + away, at[1], at[2] + 1.0f});
        e->face(world, 0.0f);
    }
    void step(float dt = 0.05f) {
        t += dt;
        world.advance(dt);
        for (const sim::DisciplineHit& h : hits().take_begun()) {
            victims.begin(world, actions, combat, reactions, h, t);
        }
        for (const sim::DisciplineHit& h : hits().take_ended()) {
            const bool was = victims.afraid(h.target);
            victims.end(world, actions, combat, h, t);
            if (was && !victims.afraid(h.target)) {
                reactions.rouse(world, actions, combat, h.target, t);
            }
        }
        for (const sim::EntityId id : hits().take_falters()) {
            victims.falter(world, id);
            combat.falter(id, t, game::DisciplineVictims::kFalter);
        }
        victims.update(world, actions, combat, t);
        (void)combat.update(world, actions, *player, t, rng);
        reactions.update(world, actions, combat, *player, t, dt, rng);
        actions.update(world, t);
        for (std::vector<std::string> lines : {combat.take_log(), reactions.take_log(), victims.take_log()}) {
            log.insert(log.end(), lines.begin(), lines.end());
        }
    }
};

sim::EntityId named(const sim::World& w, const char* name) {
    const auto found = w.find(name);
    return found.empty() ? sim::kNoEntity : found.front();
}

} // namespace

TEST_CASE("Presence beyond integration: who fights the player in it is slowed, rolled for anew, and may run") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Stage s(*dir, "sm_hub_1");
    const sim::EntityId id = named(s.world, "pedestrian_male");
    REQUIRE(id != sim::kNoEntity);
    sim::Character& them = *s.world.character(id);
    sim::DisciplineHits& hits = s.hits();
    const auto stand = [&](float seconds) {
        for (float left = seconds; left > 0.01f; left -= 0.1f) {
            s.before(id, 90.0f);
            s.world.advance(0.1);
        }
    };

    SUBCASE("the pace by the level, and back with its end") {
        s.fights = false;
        for (int level = 1; level <= 5; ++level) {
            CHECK(them.presence_pace == 1.0f);
            s.presence(level);
            stand(0.6f);
            REQUIRE(s.under(id));
            CHECK(them.presence_pace == doctest::Approx(1.0f + 0.1f * static_cast<float>(level)));
            CHECK(s.me().presence_pace == 1.0f);
            sim::end_discipline(s.me(), "Presence");
            s.world.advance(0.05);
            CHECK(them.presence_pace == 1.0f);
        }
    }
    SUBCASE("a falter as it comes within reach, and again only for who fights") {
        s.presence(1); // (No trance, no fear at level 1.)
        s.fights = false;
        stand(12.0f);
        CHECK(hits.take_falters() == std::vector<sim::EntityId>{id});
        sim::end_discipline(s.me(), "Presence");
        s.world.advance(0.05);
        s.fights = true;
        s.presence(1);
        stand(12.0f);
        const auto falters = hits.take_falters().size();
        CHECK(falters >= 2); // Every 5 to 9 s.
        CHECK(falters <= 3);
    }
    SUBCASE("the trance: rolled every five seconds, with an end, and a blow breaks it") {
        int first = 0, later = 0, rounds = 40;
        bool ended = false, broke = false;
        for (int i = 0; i < rounds; ++i) {
            s.presence(3);
            stand(0.6f);
            hits.take_ended();
            const sim::DisciplineHit* h = s.under(id);
            REQUIRE(h);
            bool entranced = h->table == "Hit_Human_Mesmerized";
            first += entranced;
            for (int k = 0; k < 29 && !entranced; ++k) { // To 15 s.
                stand(0.5f);
                h = s.under(id);
                REQUIRE(h);
                CHECK(h->table != "Hit_Human_Afraid"); // Not at level 3.
                if (h->table == "Hit_Human_Mesmerized") {
                    entranced = true;
                    ++later;
                }
            }
            if (entranced) {
                CHECK(h->schedule == "SCHED_TROIKA_D_MESMERIZE");
                CHECK(h->until - s.world.time() <= sim::DisciplineHits::kTranceMost);
                CHECK(h->remove_on_damage);
                CHECK(them.presence_pace == doctest::Approx(1.3f));
                if (!broke) {
                    s.world.hurt_npc(id, 2.0f, 0, s.player->id());
                    s.world.advance(0.05);
                    const auto over = hits.take_ended();
                    REQUIRE_FALSE(over.empty());
                    CHECK(over.front().interrupted);
                    broke = true;
                    // Under the plain hit again, and no trance for a while.
                    stand(4.0f);
                    REQUIRE(s.under(id));
                    CHECK(s.under(id)->table == "Hit_Human");
                } else if (!ended && s.me().current("Active_Presence") > 0) {
                    const double until = h->until;
                    s.me().set("BloodPool", 15);
                    while (s.world.time() < until + 0.6 && s.me().current("Active_Presence") > 0) {
                        stand(0.1f);
                    }
                    if (s.me().current("Active_Presence") > 0) {
                        REQUIRE(s.under(id));
                        CHECK(s.under(id)->table == "Hit_Human");
                        ended = true;
                    }
                }
            }
            sim::end_discipline(s.me(), "Presence");
            s.world.advance(0.05);
        }
        MESSAGE("Presence 3, forty times of 15 s: entranced at once " << first << ", later " << later);
        CHECK(broke);
        CHECK(first >= 2);
        CHECK(first <= 15);
        CHECK(later >= 6);
        CHECK(first + later <= 34);
    }
    SUBCASE("fear: at 4 and 5, for who fights, never for the steady") {
        s.alone = true;
        const auto frights = [&](int level, int times) {
            int n = 0;
            for (int i = 0; i < times; ++i) {
                s.presence(level);
                stand(0.6f);
                const sim::DisciplineHit* h = s.under(id);
                REQUIRE(h);
                if (h->table == "Hit_Human_Afraid") {
                    ++n;
                    CHECK(h->schedule == "SCHED_TROIKA_D_AFRAID");
                    CHECK_FALSE(h->remove_on_damage);
                    // It runs out of reach with it.
                    const sim::EntityId runner = id;
                    s.player->teleport(s.world, {s.world.entity(runner)->position()[0] + 1500.0f,
                                                 s.world.entity(runner)->position()[1],
                                                 s.world.entity(runner)->position()[2]});
                    s.world.advance(1.0);
                    CHECK(s.under(id) != nullptr);
                    s.world.advance(sim::DisciplineHits::kFearLasts);
                    CHECK(s.under(id) == nullptr);
                }
                sim::end_discipline(s.me(), "Presence");
                s.world.advance(0.05);
            }
            return n;
        };
        CHECK(frights(3, 20) == 0);
        const int five = frights(5, 40);
        MESSAGE("Presence 5, alone, forty times: " << five << " frightened");
        CHECK(five >= 3);
        CHECK(five <= 20);
        s.steady = true;
        CHECK(frights(5, 20) == 0);
        s.steady = false;
        s.fights = false;
        CHECK(frights(5, 20) == 0);
    }
    SUBCASE("off, as the original's") {
        hits.presence_beyond = false;
        s.presence(3);
        int entranced = 0;
        for (int i = 0; i < 20; ++i) {
            stand(0.6f);
            REQUIRE(s.under(id));
            CHECK(s.under(id)->until < 0);
            CHECK(them.presence_pace == 1.0f);
            CHECK(hits.presence_awe(s.world, id) == 0);
            entranced += s.under(id)->table == "Hit_Human_Mesmerized";
        }
        CHECK((entranced == 0 || entranced == 20)); // Rolled once.
        CHECK(hits.take_falters().empty());
    }
}

TEST_CASE("Presence beyond integration: awe lets petty crimes pass and has passers-by turn to watch") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Stage s(*dir, "sm_hub_1");
    s.fights = false;
    const sim::EntityId id = named(s.world, "pedestrian_male"), cop = named(s.world, "patrol_cop");
    REQUIRE(id != sim::kNoEntity);
    REQUIRE(cop != sim::kNoEntity);
    sim::DisciplineHits& hits = s.hits();
    s.before(id, 100.0f);
    CHECK(hits.presence_awe(s.world, id) == 0);
    // The data's +20, and +10 a level above the first, within the radius.
    for (int level = 1; level <= 5; ++level) {
        s.presence(level);
        s.before(id, 100.0f);
        CHECK(hits.presence_awe(s.world, id) == 10 + 10 * level);
        sim::end_discipline(s.me(), "Presence");
    }
    CHECK(hits.presence_awe(s.world, id) == 0);

    SUBCASE("a passer-by turns, and back") {
        sim::Entity& e = *s.world.entity(id);
        s.before(id, 100.0f);
        e.face(s.world, 120.0f);
        for (int i = 0; i < 40; ++i) {
            s.reactions.watch(s.world, id, true, s.t, 0.05f);
            s.t += 0.05f;
        }
        CHECK(std::abs(std::remainder(e.yaw(), 360.0f)) < 16.0f);
        for (int i = 0; i < 40; ++i) {
            s.reactions.watch(s.world, id, false, s.t, 0.05f);
            s.t += 0.05f;
        }
        CHECK(std::abs(std::remainder(e.yaw() - 120.0f, 360.0f)) < 1.5f);
    }
    SUBCASE("a cop and a petty crime, and a worse one") {
        const auto suspects = [&](int presence, int times) {
            int n = 0;
            for (int i = 0; i < times; ++i) {
                s.before(cop, 80.0f);
                if (presence > 0) {
                    s.presence(presence);
                }
                s.world.advance(0.3);
                s.world.reactions().take();
                s.world.criminal_act(1, -1, "lock");
                s.world.advance(0.2);
                s.reactions.update(s.world, s.actions, s.combat, *s.player, s.t, 0.05f, s.rng);
                n += s.reactions.state(cop) == State::Suspicion;
                s.world.criminal_act(0, -1, "Clear");
                sim::end_discipline(s.me(), "Presence");
                s.reactions.reset(s.combat.graph());
                s.t += 20.0f;
            }
            return n;
        };
        CHECK(suspects(0, 10) == 10);
        const int awed = suspects(5, 40);
        MESSAGE("Presence 5, forty petty crimes before a cop: suspected " << awed);
        CHECK(awed >= 6); // Two in five.
        CHECK(awed <= 27);
        // What is no petty crime is answered as ever.
        s.before(cop, 80.0f);
        s.presence(5);
        s.world.advance(0.3);
        s.world.reactions().take();
        s.world.criminal_act(3, -1, "knife");
        s.world.advance(0.2);
        const auto seen = s.world.reactions().take();
        CHECK(std::ranges::any_of(seen, [&](const sim::Reaction& r) {
            return r.npc == cop && r.kind == sim::ReactionKind::Attack;
        }));
    }
}

TEST_CASE("Presence beyond integration: a guard's shots come slower, and one put to flight runs, struck or not, and comes back") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    SUBCASE("slower") {
        // The time between a magazine's shots, standing before him: the same
        // dice with and without Presence 5, each from the map's start (later
        // he is in and out of cover, which says nothing of his pace).
        const auto pause = [&](bool on) {
            float sum = 0;
            for (const unsigned seed : {1u, 2u, 3u}) {
                Stage s(*dir, "sm_warehouse_1");
                s.rng.seed(seed);
                s.steady = true;
                const sim::EntityId id = named(s.world, "Truckyard_Guard_1");
                REQUIRE(id != sim::kNoEntity);
                float first = 0;
                int shots = 0;
                for (int i = 0; i < 800 && shots < 6; ++i) {
                    if (on && s.me().current("Active_Presence") < 1) {
                        s.presence(5);
                    }
                    s.me().set("Health", 0);
                    s.before(id, 120.0f);
                    if (i == 0) {
                        s.combat.provoke(s.world, id);
                    }
                    s.step();
                    if (std::ranges::count(s.combat.take_shooters(), id) > 0 && ++shots == 1) {
                        first = s.t;
                    }
                }
                REQUIRE(shots == 6);
                sum += (s.t - first) / 5.0f;
            }
            return sum / 3.0f;
        };
        const float plain = pause(false), slowed = pause(true);
        MESSAGE("seconds from shot to shot: " << plain << ", under Presence 5 " << slowed);
        CHECK(slowed > plain * 1.2f);
        CHECK(slowed < plain * 1.8f);
    }
    SUBCASE("entranced by a later roll, he stays so, till a blow") {
        Stage s(*dir, "sm_warehouse_1");
        const sim::EntityId id = named(s.world, "Truckyard_Guard_1");
        REQUIRE(id != sim::kNoEntity);
        s.steady = true;
        s.before(id, 120.0f);
        s.combat.provoke(s.world, id);
        const auto step = [&] {
            if (s.me().current("Active_Presence") < 1) {
                s.presence(5);
            }
            s.me().set("Health", 0);
            s.before(id, 120.0f);
            s.step();
        };
        const auto entranced = [&] {
            const sim::DisciplineHit* h = s.under(id);
            return h && !h->schedule.empty();
        };
        step();
        for (int i = 0; i < 4000 && (i < 40 || !entranced()); ++i) {
            step();
        }
        REQUIRE(entranced());
        for (int i = 0; i < 60; ++i) {
            step();
        }
        CHECK(entranced());
        CHECK(s.victims.held(id));
        s.world.hurt_npc(id, 1.0f, 0, s.player->id());
        step();
        CHECK_FALSE(entranced());
        for (int i = 0; i < 40; ++i) {
            step();
        }
        CHECK_FALSE(s.victims.held(id));
        CHECK(s.combat.fighting(id));
    }
    SUBCASE("to flight and back") {
        Stage s(*dir, "sm_warehouse_1");
        const sim::EntityId id = named(s.world, "Truckyard_Guard_1");
        REQUIRE(id != sim::kNoEntity);
        s.alone = true;
        s.before(id, 120.0f);
        s.combat.provoke(s.world, id);
        s.step();
        REQUIRE(s.combat.fighting(id));
        // By a later roll, in the plain hit's place, whose end is told after
        // the fright's start.
        for (int i = 0; i < 4000 && !s.victims.afraid(id); ++i) {
            if (s.me().current("Active_Presence") < 1) {
                s.presence(5);
            }
            s.me().set("Health", 0);
            s.before(id, 120.0f);
            s.step();
        }
        REQUIRE(s.victims.afraid(id));
        s.step();
        CHECK(s.reactions.state(id) == State::Fleeing);
        const formats::Vec3 from = s.world.entity(id)->position();
        for (int i = 0; i < 40; ++i) {
            s.step();
        }
        // Shot at, he still runs.
        s.world.hurt_npc(id, 3.0f, 0, s.player->id());
        s.combat.provoke(s.world, id);
        for (int i = 0; i < 20; ++i) {
            s.step();
        }
        const formats::Vec3 to = s.world.entity(id)->position();
        CHECK(std::hypot(to[0] - from[0], to[1] - from[1]) > 100.0f);
        CHECK((s.reactions.state(id) == State::Fleeing || s.reactions.state(id) == State::Cowering));
        // Over, he fights again.
        for (int i = 0; i < 200 && s.victims.afraid(id); ++i) {
            s.step();
        }
        CHECK_FALSE(s.victims.afraid(id));
        s.step();
        CHECK(s.combat.fighting(id));
        CHECK(s.reactions.state(id) == State::None);
    }
}
