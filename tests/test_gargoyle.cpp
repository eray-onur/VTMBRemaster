// The Gargoyle of the Chinese theatre (docs/scripting/gargoyle.md).

#include "openbl/formats/bsp.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/game/gargoyle.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <random>
#include <string>
#include <vector>

using namespace openbl;
using game::Gargoyle;

namespace {

constexpr const char* kModel = "models/character/monster/gargoyle/gargoyle.mdl";

// The theatre with him down on its floor and the player before him.
struct Stage {
    vfs::GameFileSystem fs;
    sim::Rules rules;
    formats::BspFile bsp;
    sim::World world;
    sim::Player* player = nullptr;
    sim::EntityId id = sim::kNoEntity;
    sim::Npc* him = nullptr;
    game::NpcCombat combat;
    game::NpcActions actions;
    Gargoyle fight;
    std::mt19937 rng{5};
    float t = 1.0f;
    int blows = 0;
    std::vector<std::string> log;

    explicit Stage(const std::string& dir)
        : fs(dir), rules(sim::Rules::load(fs)), bsp(formats::parse_bsp(*fs.read("maps/hw_chinese_1.bsp"))), world(bsp),
          combat(fs), actions(fs), fight(fs) {
        world.load_prop_collision(fs);
        world.set_files(&fs);
        world.set_rules(&rules);
        world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
        world.start();
        player = &world.spawn_player();
        player->unkillable = true;
        world.advance(0.1);
        id = world.find("Gargoyle").front();
        him = dynamic_cast<sim::Npc*>(world.entity(id));
        combat.reset(game::NavGraph::load(fs, "hw_chinese_1"));
        fight.reset("hw_chinese_1");
        combat.set_busy([this](sim::EntityId e) { return fight.busy(e); });
        combat.set_chooser([this](sim::EntityId e) { return fight.choose(world, actions, combat, *player, e, t); });
        actions.set_unmoved([this](sim::EntityId e) { return fight.schedule(e) == Gargoyle::Sched::Death; });
    }

    bool run(float seconds, const std::function<bool()>& until = {}) {
        for (const float end = t + seconds; t < end; t += 1.0f / 60.0f) {
            world.advance(1.0 / 60.0);
            blows += static_cast<int>(combat.update(world, actions, *player, t, rng).size());
            blows += static_cast<int>(fight.update(world, actions, combat, *player, t, 1.0f / 60.0f).size());
            actions.update(world, t);
            for (std::string& line : fight.take_log()) {
                log.push_back(std::move(line));
            }
            for (std::string& line : combat.take_log()) {
                log.push_back(std::move(line));
            }
            if (until && until()) {
                return true;
            }
        }
        return false;
    }
    std::string all() const {
        std::string s;
        for (const std::string& l : log) {
            s += l + "\n";
        }
        return s;
    }
    bool logged(std::string_view what) const {
        return std::any_of(log.begin(), log.end(),
                           [&](const std::string& l) { return l.find(what) != std::string::npos; });
    }
    std::size_t pillars() const {
        std::size_t n = 0;
        for (const sim::EntityId e : world.find_by_name("pillar")) {
            n += !world.entity(e)->removed();
        }
        return n;
    }
};

} // namespace

TEST_CASE("Gargoyle: his fists, his size, and what does not touch him") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Stage s(dir->string());
    REQUIRE(s.him);
    REQUIRE(s.him->stone());
    // His template's starting kit alone gives him fists; the map has none.
    CHECK(s.him->value("additionalequipment") == "item_w_gargoyle_fist");
    CHECK(sim::npc_hull(*s.him).maxs == formats::Vec3{15, 15, 100});
    sim::Character* sheet = s.world.character(s.id);
    REQUIRE(sheet);
    CHECK(sheet->knockbacks);
    CHECK_FALSE(s.world.can_be_set_on_fire(s.id));

    // Bullets and pellets make him no more than a noise: no jerk; a blow
    // that hurts does.
    const formats::Vec3 way{0, 10, 0};
    s.world.flinch(s.id, way, sim::damage_bits::Bullet, 20.0f);
    s.world.flinch(s.id, way, sim::damage_bits::Buckshot, 20.0f);
    s.world.flinch(s.id, way, sim::damage_bits::Club, 0.0f);
    CHECK(s.world.flinches(s.id).empty());
    s.world.flinch(s.id, way, sim::damage_bits::Club, 5.0f);
    CHECK(s.world.flinches(s.id).size() == 1);

    // Half the blows knock him back, a shotgun's none; nobody else is asked.
    s.run(0.1f);
    int stood = 0;
    for (int k = 0; k < 1000; ++k) {
        stood += s.fight.refuses_knockback(s.world, s.id, sim::damage_bits::Club, s.rng);
    }
    CHECK(stood > 430);
    CHECK(stood < 570);
    CHECK(s.fight.refuses_knockback(s.world, s.id, sim::damage_bits::Buckshot, s.rng));
    CHECK_FALSE(s.fight.refuses_knockback(s.world, s.player->id(), sim::damage_bits::Buckshot, s.rng));
}

TEST_CASE("Gargoyle: once he hates the player he fights them, and any hurt makes him") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Stage s(dir->string());
    s.world.set_origin(s.id, {0.0f, 60.0f, 5.0f});
    REQUIRE(s.player->teleport(s.world, {0.0f, 200.0f, 5.0f}));
    s.run(1.0f);
    (void)s.world.take_shakes(); // (His entrance's.)
    CHECK_FALSE(s.combat.fighting(s.id));
    CHECK_FALSE(s.him->hates_player());
    // A scratch, whoever gave it.
    CHECK_FALSE(s.world.hurt_npc(s.id, 1.0f, sim::damage_bits::Club, sim::kNoEntity));
    CHECK(s.him->hates_player());
    s.run(0.2f);
    CHECK(s.combat.fighting(s.id));
    CHECK(s.run(20.0f, [&] { return s.blows >= 3; }));
    INFO(s.all());
    // The ground shakes under his steps.
    int stomps = 0;
    for (const sim::World::Shake& shake : s.world.take_shakes()) {
        stomps += shake.amplitude == 2.0f && shake.radius == 1024.0f;
    }
    CHECK(stomps > 0);
    // Warned of blows, he neither dodges nor raises a guard.
    game::MeleeAttack swing;
    CHECK(s.combat.warn_dodge(s.world, s.actions, s.id, s.player->feet(), &swing, s.t + 0.5f, true, s.t));
    CHECK(s.combat.warn_block(s.world, s.id, s.player->feet(), &swing, s.t, s.t + 0.5f, s.t));
    s.run(3.0f);
    CHECK_FALSE(s.logged("dodges"));
    CHECK_FALSE(s.logged("guard"));
    CHECK_FALSE(s.logged("place in the melee"));
}

TEST_CASE("Gargoyle: a player on the balcony has it smashed from under them") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Stage s(dir->string());
    // Up on it, by its east side (the ceiling over it is 256 up).
    formats::Vec3 up{};
    bool found = false;
    for (float y = 300.0f; y < 600.0f && !found; y += 20.0f) {
        for (float x = 380.0f; x < 430.0f && !found; x += 10.0f) {
            const sim::Trace d = s.world.trace({x, y, 180.0f}, {x, y, 0.0f}, {-16, -16, 0}, {16, 16, 72},
                                               sim::contents::PlayerSolid, sim::kNoEntity);
            if (!d.start_solid && d.fraction < 1.0f && d.end[2] > 80.0f && d.entity >= 0 &&
                s.world.entity(static_cast<sim::EntityId>(d.entity))->targetname() == "pillar") {
                up = {d.end[0], d.end[1], d.end[2] + 1.0f};
                found = true;
            }
        }
    }
    REQUIRE(found);
    s.world.set_origin(s.id, {0.0f, 60.0f, 5.0f});
    REQUIRE(s.player->teleport(s.world, up));
    s.player->move(s.world, {}, 1.0f / 60.0f);
    // The nearest to the player, not to him.
    const sim::EntityId nearest = Gargoyle::find_pillar(s.world, up);
    REQUIRE(nearest != sim::kNoEntity);
    CHECK(s.world.entity(nearest)->position()[0] > 0.0f);
    const std::size_t before = s.pillars();
    CHECK(before == 8);
    s.world.fire_input(s.id, "SetRelationship", "player D_HT 5", sim::kNoEntity, sim::kNoEntity);
    s.combat.provoke(s.world, s.id);
    CHECK(s.run(10.0f, [&] { return s.fight.schedule(s.id) == Gargoyle::Sched::FindPillar; }));
    const bool smashed = s.run(60.0f, [&] { return s.pillars() < before; });
    INFO(s.all());
    CHECK(smashed);
    CHECK(s.world.entity(nearest)->removed());
}

TEST_CASE("Gargoyle: the blow that kills him begins his death, and he bursts at its end") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Stage s(dir->string());
    s.world.set_origin(s.id, {0.0f, 60.0f, 5.0f});
    REQUIRE(s.player->teleport(s.world, {0.0f, 160.0f, 5.0f}));
    int told = 0; // His OnDeath, as the map connects it.
    s.world.set_trace([&](const sim::TraceEntry& e) { told += e.target == "SoundScheme_COMBAT" && e.input == "FadeOut"; });
    s.run(0.2f);
    const sim::Character& sheet = *s.world.character(s.id);
    CHECK_FALSE(s.world.hurt_npc(s.id, 100000.0f, sim::damage_bits::Club, s.player->id()));
    CHECK(s.him->stone()->dying);
    CHECK_FALSE(sim::dead(sheet));
    CHECK(sim::hit_points(sheet) == 1);
    CHECK(s.world.take_deaths().empty());
    s.run(1.0f);
    CHECK(s.fight.schedule(s.id) == Gargoyle::Sched::Death);
    CHECK(s.fight.busy(s.id));
    CHECK(told == 0);
    // Nothing more counts, nor moves him.
    CHECK_FALSE(s.world.hurt_npc(s.id, 100000.0f, sim::damage_bits::Club, s.player->id()));
    CHECK(sim::hit_points(sheet) == 1);
    CHECK(s.fight.refuses_knockback(s.world, s.id, sim::damage_bits::Club, s.rng));
    // Saved so.
    formats::KvNode saved;
    s.him->save_state(saved);
    s.him->stone()->dying = false;
    s.him->load_state(s.world, saved);
    CHECK(s.him->stone()->dying);

    const std::size_t entities = s.world.entity_count();
    const float began = s.t;
    CHECK(s.run(8.0f, [&] { return sim::dead(sheet); }));
    INFO(s.all());
    CHECK(s.t - began > 3.0f);
    CHECK(s.world.take_deaths() == std::vector<sim::EntityId>{s.id});
    CHECK(s.him->corpse_fade_start() >= 0);
    CHECK(s.him->script_hidden()); // Only the pieces are seen.
    // In pieces of stone: his template's, broken; no man's skull, nor an arm.
    bool pieces = false;
    for (std::size_t k = entities; k < s.world.entity_count(); ++k) {
        const sim::Entity* e = s.world.entity(static_cast<sim::EntityId>(k));
        const std::string model(e->value("model"));
        pieces = pieces || model.find("gargoyle") != std::string::npos;
        CHECK(model.find("hgibs") == std::string::npos);
        CHECK(e->classname() != "item_w_severed_arm");
    }
    CHECK(pieces);
    s.run(1.0f);
    CHECK(told == 1);
    CHECK_FALSE(s.fight.busy(s.id));
}
