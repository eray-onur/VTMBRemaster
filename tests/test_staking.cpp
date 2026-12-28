// OpenBL's stakes through vampires' hearts (docs/scripting/melee.md#staking).

#include "openbl/formats/bsp.hpp"
#include "openbl/game/discipline_victims.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_reactions.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/feeding.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <random>
#include <set>
#include <string>
#include <vector>

using namespace openbl;

namespace {

constexpr const char* kPose = "ACT_SNEAKATTACK_SUCCESS_VICTIM_TALLATTACKER_STAKE";

// The Hallowbrook with its Sabbat, one of them picked out.
struct Hotel {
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
    std::vector<std::string> log;

    explicit Hotel(const std::filesystem::path& dir)
        : fs(dir), rules(sim::Rules::load(fs)), bsp(formats::parse_bsp(*fs.read("maps/la_bradbury_2.bsp"))),
          world(bsp), combat(fs), actions(fs) {
        world.set_files(&fs);
        world.set_rules(&rules);
        world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
        world.start();
        player = &world.spawn_player();
        world.advance(0.1);
        combat.reset(game::NavGraph::load(fs, "la_bradbury_2"));
    }
    // An NPC of the map with the template, alive.
    sim::EntityId of(std::string_view stats) {
        for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
            const sim::Entity* e = world.entity(id);
            const sim::Character* c = e && dynamic_cast<const sim::Npc*>(e) ? world.character(id) : nullptr;
            if (c && !e->removed() && !sim::dead(*c) && formats::iequals(e->value("stattemplate"), stats)) {
                if (e->hidden()) {
                    world.fire_input(id, "ScriptUnhide", "", sim::kNoEntity, sim::kNoEntity);
                    world.advance(0.05);
                }
                return id;
            }
        }
        return sim::kNoEntity;
    }
    sim::Npc* npc(sim::EntityId id) { return dynamic_cast<sim::Npc*>(world.entity(id)); }
    // Hurt until `left` of its health is left.
    void leave(sim::EntityId id, int left) {
        sim::Character& c = *world.character(id);
        world.hurt_npc(id, static_cast<float>(sim::hit_points(c) - left), 0, player->id());
        REQUIRE(sim::hit_points(c) == left);
    }
    void run(float seconds) {
        for (const float end = t + seconds; t < end - 0.001f;) {
            t += 0.05f;
            world.advance(0.05);
            victims.update(world, actions, combat, t);
            actions.update(world, t);
            for (std::string& line : victims.take_log()) {
                log.push_back(std::move(line));
            }
        }
    }
    bool logged(std::string_view what) const {
        return std::any_of(log.begin(), log.end(),
                           [&](const std::string& l) { return l.find(what) != std::string::npos; });
    }
};

std::string playing(const game::NpcActions& actions, sim::EntityId id) {
    const auto* p = actions.playing(id);
    return p ? p->activity : std::string();
}

} // namespace

TEST_CASE("Staking: the weapons that can, and the chance by skill, Stamina and the chest") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::Rules rules = sim::Rules::load(fs);
    std::set<std::string> can;
    for (const auto& [name, def] : rules.item_defs) {
        if (def.can_stake) {
            can.insert(name);
        }
    }
    CHECK(can == std::set<std::string>{"item_w_avamp_blade", "item_w_chang_blade", "item_w_crossbow",
                                       "item_w_crossbow_flaming", "item_w_katana", "item_w_sheriff_sword"});

    sim::Character v = sim::Character::from_template(rules, "SabbatWithPotence", 0);
    const auto chance = [&](int skill, int stamina, bool chest) {
        v.set("Stamina", stamina);
        return sim::stake_chance(skill, v, chest);
    };
    CHECK(chance(4, 2, false) == doctest::Approx(0.25f));
    CHECK(chance(4, 2, true) == doctest::Approx(0.5f));
    CHECK(chance(8, 2, false) == doctest::Approx(0.45f));
    CHECK(chance(2, 3, false) == doctest::Approx(0.05f));
    CHECK(chance(1, 5, false) == 0.0f);
    CHECK(chance(10, 1, true) == doctest::Approx(0.9f)); // Never sure.
    CHECK(chance(20, 1, true) == doctest::Approx(0.9f));
}

TEST_CASE("Staking integration: a vampire near its end can be, a human, a boss or one of the story's cannot") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Hotel h(*dir);
    sim::World& w = h.world;
    const sim::EntityId id = h.of("SabbatWithPotence");
    REQUIRE(id != sim::kNoEntity);
    const int most = w.character(id)->max_health();
    CHECK_FALSE(w.can_be_staked(id)); // Unhurt.
    h.leave(id, (most + 3) / 4);
    CHECK_FALSE(w.can_be_staked(id)); // A quarter left is not under it.
    h.leave(id, most / 4 - 1);
    CHECK(w.can_be_staked(id));
    sim::Entity& e = *w.entity(id);
    e.set_value("dialogname", "someone");
    CHECK_FALSE(w.can_be_staked(id));
    e.set_value("dialogname", "");
    e.set_value("is_bossmonster", "1");
    CHECK_FALSE(w.can_be_staked(id));
    e.set_value("is_bossmonster", "0");
    e.set_value("invincible", "1");
    CHECK_FALSE(w.can_be_staked(id));
    e.set_value("invincible", "0");
    CHECK(w.can_be_staked(id));
    // The same hotel's ghoul is a human (the one with the Mac-10 is not, by its template).
    const sim::EntityId ghoul = h.of("SabbatGhoulMelee");
    REQUIRE(ghoul != sim::kNoEntity);
    h.leave(ghoul, 1);
    CHECK_FALSE(w.can_be_staked(ghoul));
    CHECK_FALSE(w.can_be_staked(h.player->id()));
    // Killed, not any more.
    CHECK(w.hurt_npc(id, 1000.0f, 0, h.player->id()));
    CHECK_FALSE(w.can_be_staked(id));
}

TEST_CASE("Staking integration: frozen in the pose for ten seconds, its disciplines ended, then itself again") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Hotel h(*dir);
    sim::World& w = h.world;
    const sim::EntityId id = h.of("SabbatWithPotence");
    REQUIRE(id != sim::kNoEntity);
    h.leave(id, 20);
    sim::Character& c = *w.character(id);
    REQUIRE(sim::set_scripted_discipline(c, "potence", 3));
    REQUIRE(c.current("Active_Potence") == 3);
    REQUIRE(h.victims.stake(w, h.actions, h.combat, id, h.t));
    CHECK(c.current("Active_Potence") == 0);
    CHECK(h.npc(id)->staked());
    CHECK(h.npc(id)->oblivious());
    CHECK(h.victims.held(id));
    CHECK(h.victims.staked(id));
    CHECK(h.victims.expression(id, w.time()) == "Scared");
    CHECK_FALSE(w.can_be_staked(id));                                // Not twice.
    CHECK_FALSE(h.victims.stake(w, h.actions, h.combat, id, h.t));
    h.run(2.0f);
    REQUIRE(playing(h.actions, id) == kPose);
    CHECK(h.actions.playing(id)->hold.value_or(0) == doctest::Approx(0.6f));
    CHECK(h.actions.playing(id)->from == doctest::Approx(0.19f)); // As the stake goes in.
    // A power's hit that ends meanwhile (Presence laid on it before) does not let it go.
    sim::DisciplineHit laid;
    laid.power = laid.name = "Presence";
    laid.target = id;
    laid.caster = h.player->id();
    h.victims.end(w, h.actions, h.combat, laid, h.t);
    const formats::Vec3 at = w.entity(id)->position();
    h.run(7.8f);
    CHECK(h.victims.staked(id));
    CHECK(playing(h.actions, id) == kPose);
    CHECK(w.entity(id)->position() == at);
    h.run(0.4f);
    CHECK_FALSE(h.victims.staked(id));
    CHECK_FALSE(h.npc(id)->staked());
    CHECK(playing(h.actions, id) == "ACT_DISORIENTED");
    CHECK(h.victims.expression(id, w.time()).empty());
    CHECK(h.logged("comes to"));
    h.run(12.0f);
    CHECK_FALSE(h.victims.held(id));
    CHECK_FALSE(h.npc(id)->oblivious());
    CHECK(playing(h.actions, id).empty());
    CHECK_FALSE(sim::dead(c));
}

TEST_CASE("Staking integration: one running somewhere as it is staked stops there, in the pose") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Hotel h(*dir);
    sim::World& w = h.world;
    const sim::EntityId id = h.of("SabbatWithPotence");
    REQUIRE(id != sim::kNoEntity);
    h.reactions.set_held([&](sim::EntityId e) { return h.victims.held(e); });
    h.leave(id, 20);
    const auto run = [&](int steps) {
        for (int i = 0; i < steps; ++i) {
            h.reactions.update(w, h.actions, h.combat, *h.player, h.t, 0.05f, h.rng);
            h.run(0.05f);
        }
    };
    h.reactions.frighten(w, h.actions, id, h.t);
    run(10);
    REQUIRE(h.reactions.state(id) == game::NpcReactions::State::Fleeing);
    CHECK(playing(h.actions, id) != kPose);
    REQUIRE(h.victims.stake(w, h.actions, h.combat, id, h.t));
    run(25); // The pose's own few units back.
    CHECK(playing(h.actions, id) == kPose);
    const formats::Vec3 at = w.entity(id)->position();
    run(60);
    CHECK(playing(h.actions, id) == kPose);
    CHECK(w.entity(id)->position() == at);
}

TEST_CASE("Staking integration: the player's melee blow finishes it, soaked or not; anything else brings it to") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Hotel h(*dir);
    sim::World& w = h.world;
    const sim::EntityId id = h.of("SabbatWithPotence");
    const sim::EntityId other = h.of("SabbatGhoulMac10");
    REQUIRE(id != sim::kNoEntity);
    REQUIRE(other != sim::kNoEntity);
    h.leave(id, 20);
    struct Hit {
        float points;
        sim::EntityId by;
        sim::HurtFrom from;
    };
    const sim::EntityId me = h.player->id();
    // A shot of the player's soaked to nothing, a point from a blast, another's blow.
    for (const Hit& hit : {Hit{0.0f, me, {true, false, 2, {}}}, Hit{1.0f, me, {}}, Hit{1.0f, other, {true, true, 0, {}}}}) {
        REQUIRE(h.victims.stake(w, h.actions, h.combat, id, h.t));
        h.run(1.0f);
        CHECK(h.npc(id)->staked());
        CHECK_FALSE(w.hurt_npc(id, hit.points, 0, hit.by, hit.from));
        CHECK_FALSE(h.npc(id)->staked());
        h.run(0.1f);
        CHECK_FALSE(h.victims.held(id));
        CHECK_FALSE(sim::dead(*w.character(id)));
        h.run(12.0f);
    }
    // One of the player's powers.
    REQUIRE(h.victims.stake(w, h.actions, h.combat, id, h.t));
    sim::DisciplineHit hit;
    hit.power = hit.name = "Mesmerize";
    hit.target = id;
    hit.caster = me;
    hit.aura = true;
    h.victims.begin(w, h.actions, h.combat, h.reactions, hit, h.t); // Presence's reach does not.
    CHECK(h.victims.staked(id));
    hit.aura = false;
    hit.schedule = "SCHED_TROIKA_D_MESMERIZE";
    h.victims.begin(w, h.actions, h.combat, h.reactions, hit, h.t);
    CHECK_FALSE(h.victims.staked(id));
    CHECK(h.victims.held(id)); // By the power now.
    h.run(0.1f);
    CHECK_FALSE(h.npc(id)->staked());
    CHECK(h.npc(id)->oblivious());
    h.victims.end(w, h.actions, h.combat, hit, h.t);
    h.run(12.0f);
    // The finishing blow: nothing got through its soak.
    REQUIRE(h.victims.stake(w, h.actions, h.combat, id, h.t));
    h.run(1.0f);
    CHECK(w.hurt_npc(id, 0.0f, 0, me, {true, true, 0, {}}));
    CHECK(sim::dead(*w.character(id)));
    h.run(0.1f);
    CHECK_FALSE(h.victims.staked(id));
    CHECK_FALSE(h.npc(id)->staked());
}

TEST_CASE("Staking integration: a vampire nobody can bite can be fed on while staked, and comes to as it is let go") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Hotel h(*dir);
    sim::World& w = h.world;
    const sim::EntityId id = h.of("SabbatWithPotence");
    REQUIRE(id != sim::kNoEntity);
    h.victims.set_grappled([&](sim::EntityId e) { return h.player->feeding() == e; });
    h.leave(id, 20);
    CHECK(sim::attempt_feed(w, *h.player, id, false, h.rng) == sim::FeedAttempt::NotFeedable);
    REQUIRE(h.victims.stake(w, h.actions, h.combat, id, h.t));
    h.run(9.0f);
    const int blood = w.character(id)->current("BloodPool");
    REQUIRE(blood > 1);
    REQUIRE(sim::attempt_feed(w, *h.player, id, false, h.rng) == sim::FeedAttempt::Fed);
    h.player->bite(w);
    for (int i = 0; i < 100 && w.character(id)->current("BloodPool") == blood; ++i) {
        h.run(0.05f);
    }
    CHECK(w.character(id)->current("BloodPool") < blood);
    h.run(2.0f); // Past its ten seconds: held on to all the same.
    CHECK(h.victims.staked(id));
    h.player->stop_feeding(w);
    REQUIRE_FALSE(sim::dead(*w.character(id)));
    h.run(0.1f);
    CHECK_FALSE(h.victims.staked(id));
    CHECK_FALSE(h.npc(id)->staked());
    CHECK(h.logged("comes to (let go)"));
    CHECK(sim::attempt_feed(w, *h.player, id, false, h.rng) == sim::FeedAttempt::NotFeedable);
}
