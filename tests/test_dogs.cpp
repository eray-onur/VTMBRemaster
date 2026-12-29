// The dog (docs/scripting/animals.md#the-dog), put in a map of the game's:
// none of them has one.

#include "openbl/formats/bsp.hpp"
#include "openbl/game/dogs.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_reactions.hpp"
#include "openbl/sim/feeding.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/sound.hpp"
#include "openbl/sim/stealth_kill.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <random>
#include <string>
#include <vector>

using namespace openbl;
using game::Dogs;

namespace {

constexpr const char* kModel = "models/character/monster/dog/feral/dog_feral.mdl";

// The theatre's floor, a dog on it and the player `off` units before it.
struct Yard {
    vfs::GameFileSystem fs;
    sim::Rules rules;
    formats::BspFile bsp;
    sim::World world;
    sim::Player* player = nullptr;
    sim::EntityId id = sim::kNoEntity;
    game::NpcCombat combat;
    game::NpcActions actions;
    game::NpcReactions reactions;
    Dogs dogs;
    std::mt19937 rng{5};
    float t = 1.0f;
    int bites = 0;
    int frights = 0;
    std::vector<std::string> log;

    Yard(const std::string& dir, float off, formats::BspEntityPairs keys)
        : fs(dir), rules(sim::Rules::load(fs)), bsp(formats::parse_bsp(*fs.read("maps/hw_chinese_1.bsp"))), world(bsp),
          combat(fs), actions(fs), reactions(), dogs(fs) {
        world.load_prop_collision(fs);
        world.set_files(&fs);
        world.set_rules(&rules);
        world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
        world.start();
        player = &world.spawn_player();
        player->unkillable = true;
        world.advance(0.1);
        world.remove(world.find("Gargoyle").front()); // Not to fight here.
        // A node with 280 units of clear, level floor beside it.
        const auto graph = game::NavGraph::load(fs, "hw_chinese_1");
        REQUIRE(graph);
        formats::Vec3 at{};
        bool found = false;
        for (const formats::Vec3& node : graph->nodes()) {
            if ((found = clear_way(node, 280.0f).has_value())) {
                at = node;
                break;
            }
        }
        REQUIRE(found);
        formats::BspEntityPairs all{{"classname", "npc_VDog"},
                                    {"model", kModel},
                                    {"stattemplate", "Doggie"},
                                    {"player_reaction", "D_NU 0"},
                                    {"use_interesting", "0"},
                                    {"vision", "1000"},
                                    {"origin", std::to_string(at[0]) + " " + std::to_string(at[1]) + " " +
                                                   std::to_string(at[2])}};
        all.insert(all.end(), keys.begin(), keys.end());
        id = world.create(all);
        world.advance(0.1);
        combat.reset(game::NavGraph::load(fs, "hw_chinese_1"));
        combat.set_busy([this](sim::EntityId e) { return dogs.driving(e); });
        combat.set_harmless([this](sim::EntityId e) { return dogs.harmless(world, e); });
        place(off);
    }
    // The way from `at` (radians) with `off` units of clear floor, level at its end.
    std::optional<float> clear_way(const formats::Vec3& at, float off) const {
        constexpr std::int32_t kMask = sim::contents::Solid | sim::contents::Moveable;
        for (int k = 0; k < 16; ++k) {
            const float a = static_cast<float>(k) * 0.3926991f;
            const formats::Vec3 to{at[0] + off * std::cos(a), at[1] + off * std::sin(a), at[2]};
            const sim::Trace line = world.trace({at[0], at[1], at[2] + 30}, {to[0], to[1], to[2] + 30}, {-16, -16, -8},
                                                {16, 16, 40}, kMask, id);
            const sim::Trace down = world.trace({to[0], to[1], to[2] + 30}, {to[0], to[1], to[2] - 12}, {-16, -16, 0},
                                                {16, 16, 8}, kMask, id);
            if (line.fraction >= 1.0f && !line.start_solid && down.fraction < 1.0f && !down.start_solid) {
                return a;
            }
        }
        return std::nullopt;
    }
    // The player `off` units in front of it.
    void place(float off) {
        const formats::Vec3 at = world.entity(id)->position();
        const auto a = clear_way(at, off);
        REQUIRE(a);
        REQUIRE(player->teleport(world, {at[0] + off * std::cos(*a), at[1] + off * std::sin(*a), at[2] + 2.0f}));
        world.entity(id)->face(world, *a * 57.29578f);
    }
    float off() const {
        const formats::Vec3 at = world.entity(id)->position(), to = player->feet();
        return std::hypot(to[0] - at[0], to[1] - at[1]);
    }
    bool run(float seconds, const std::function<bool()>& until = {}) {
        for (const float end = t + seconds; t < end; t += 1.0f / 60.0f) {
            world.advance(1.0 / 60.0);
            combat.update(world, actions, *player, t, rng);
            bites += static_cast<int>(dogs.update(world, actions, combat, *player, t, 1.0f / 60.0f, rng,
                                                  {{}, [this](sim::EntityId e) { return !combat.fighting(e); },
                                                   [this](sim::EntityId) { ++frights; }})
                                          .size());
            actions.update(world, t);
            for (std::string& line : dogs.take_log()) {
                log.push_back(std::move(line));
            }
            if (until && until()) {
                return true;
            }
        }
        return false;
    }
    bool logged(std::string_view what) const {
        return std::any_of(log.begin(), log.end(),
                           [&](const std::string& l) { return l.find(what) != std::string::npos; });
    }
};

} // namespace

TEST_CASE("Dogs: what is one, and what cannot be done to it") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Yard y(dir->string(), 60, {});
    const sim::Entity& e = *y.world.entity(y.id);
    CHECK(sim::dog(e));
    CHECK(e.value("additionalequipment") == "item_w_fists");
    CHECK(sim::character_sound_folder(y.world, y.id).empty()); // The game ships no dog's voice; no man's instead.
    // The patch's pack of rats, of the same class.
    const sim::EntityId rats = y.world.create({{"classname", "npc_VDog"},
                                               {"model", "models/character/monster/rat/rat.mdl"},
                                               {"origin", "0 0 0"}});
    CHECK_FALSE(sim::dog(*y.world.entity(rats)));
    CHECK(y.world.entity(rats)->value("additionalequipment").empty());
    CHECK(sim::attempt_feed(y.world, *y.player, y.id, false, y.rng) == sim::FeedAttempt::NotFeedable);
    // An edge between: nothing of the map's bites for it, till it is given one.
    CHECK_FALSE(Dogs::map_bites(y.world, y.id));
}

TEST_CASE("Dogs: it snarls within its warn range, and goes for the player within its conflict range") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Yard y(dir->string(), 160, {{"warn_range", "200"}, {"conflict_range", "100"}});
    REQUIRE(y.run(3, [&] { return y.dogs.doing(y.id) == Dogs::Doing::Snarl; }));
    CHECK(y.dogs.regard(y.id) == Dogs::Regard::Unknown);
    CHECK_FALSE(y.combat.fighting(y.id));
    // It keeps to it, over and over, while the player stands there.
    y.run(12);
    CHECK_FALSE(y.combat.fighting(y.id));
    CHECK(y.logged("snarls at the player"));
    // Out of its range it lets them be.
    y.place(260);
    CHECK(y.run(8, [&] { return !y.dogs.driving(y.id); }));
    // Too close while it snarls.
    y.place(160);
    REQUIRE(y.run(3, [&] { return y.dogs.doing(y.id) == Dogs::Doing::Snarl; }));
    y.place(80);
    REQUIRE(y.run(8, [&] { return y.combat.fighting(y.id); }));
    CHECK(y.dogs.regard(y.id) == Dogs::Regard::Warned);
    CHECK(y.logged("too close"));
    // And bites.
    CHECK(y.run(12, [&] { return y.bites > 0; }));
}

TEST_CASE("Dogs: one whose map bites for it makes no attack while that bite is off") {
    // Clan Quest Mod's two beside Jesse (el_hub_1): neutral, a disabled
    // trigger_hurt on each, which their master's anger enables.
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Yard y(dir->string(), 160, {{"targetname", "rex"}, {"warn_range", "200"}, {"conflict_range", "100"}});
    const sim::EntityId bite = y.world.create({{"classname", "trigger_hurt"},
                                               {"targetname", "rex_bite"},
                                               {"spawnflags", "1"},
                                               {"StartDisabled", "1"},
                                               {"origin", "0 0 0"}});
    y.world.fire_input(bite, "SetParent", "rex", sim::kNoEntity, sim::kNoEntity);
    REQUIRE(Dogs::map_bites(y.world, y.id));
    REQUIRE(y.run(3, [&] { return y.dogs.doing(y.id) == Dogs::Doing::Snarl; }));
    CHECK(y.dogs.harmless(y.world, y.id));
    y.place(90);
    REQUIRE(y.run(8, [&] { return y.combat.fighting(y.id); }));
    y.combat.take_log();
    const auto attacks = [&] {
        const auto lines = y.combat.take_log();
        return std::any_of(lines.begin(), lines.end(),
                           [](const std::string& l) { return l.find("attacks from") != std::string::npos; });
    };
    // It comes up and stands by the player.
    y.place(200);
    y.run(10);
    CHECK(y.combat.fighting(y.id));
    CHECK_FALSE(attacks());
    CHECK(y.off() < 80.0f);
    CHECK(y.off() > 40.0f);
    // The bite on, it attacks; off again or gone, no more.
    y.world.fire_input(bite, "Enable", {}, sim::kNoEntity, sim::kNoEntity);
    CHECK_FALSE(y.dogs.harmless(y.world, y.id));
    CHECK(y.run(12, attacks));
    y.world.remove(bite);
    CHECK(y.dogs.harmless(y.world, y.id));
    CHECK(y.bites == 0); // Its own does no harm.
}

TEST_CASE("Dogs: without the keys it neither snarls nor minds the player; hurt, it goes for them") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    Yard y(dir->string(), 60, {});
    y.run(5);
    CHECK_FALSE(y.dogs.driving(y.id));
    CHECK_FALSE(y.combat.fighting(y.id));
    y.reactions.struck(y.world, y.actions, y.combat, y.id, y.player->id(), y.t);
    CHECK(y.combat.fighting(y.id));
    CHECK(y.run(15, [&] { return y.bites > 1; }));
}

TEST_CASE("Dogs: the friendship levels, and the schedules a script asks for") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    {
        Yard y(dir->string(), 60, {{"warn_range", "200"}, {"conflict_range", "100"}, {"friendship_level", "5"}});
        CHECK(y.run(3, [&] { return y.dogs.doing(y.id) == Dogs::Doing::Sit; }));
        CHECK(y.dogs.regard(y.id) == Dogs::Regard::Friend);
        y.run(8);
        CHECK_FALSE(y.combat.fighting(y.id));
    }
    {
        Yard y(dir->string(), 60, {{"warn_range", "200"}, {"conflict_range", "100"}, {"friendship_level", "6"}});
        y.run(5);
        CHECK_FALSE(y.dogs.driving(y.id)); // It takes no notice.
        CHECK(y.dogs.schedule(y.world, y.actions, y.combat, y.id, "SCHED_VDOG_MADEFRIEND", y.t, y.rng));
        CHECK(y.dogs.doing(y.id) == Dogs::Doing::Sit);
        CHECK(y.run(6, [&] { return !y.dogs.driving(y.id); }));
        CHECK(y.dogs.schedule(y.world, y.actions, y.combat, y.id, "SCHED_VDOG_SNARL", y.t, y.rng));
        CHECK(y.dogs.doing(y.id) == Dogs::Doing::Snarl);
        CHECK_FALSE(y.dogs.schedule(y.world, y.actions, y.combat, y.id, "SCHED_IDLE_STAND", y.t, y.rng));
    }
}

TEST_CASE("Dogs: one that fears the player runs; and one whose map bites for it is known") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    {
        Yard y(dir->string(), 100, {{"warn_range", "200"}});
        y.world.entity(y.id)->set_value("player_reaction", "D_FR 5");
        CHECK(y.run(3, [&] { return y.frights > 0; }));
    }
    {
        // As the patch's Butch: the trigger on a sound that is on the dog
        // (parents are tied as the map starts), and a dog with none.
        const vfs::GameFileSystem fs(*dir);
        formats::BspFile bsp = formats::parse_bsp(*fs.read("maps/hw_chinese_1.bsp"));
        std::vector<formats::BspEntityPairs> all = bsp.entity_pairs;
        for (const char* name : {"rex", "bella"}) {
            all.push_back({{"classname", "npc_VDog"}, {"model", kModel}, {"targetname", name}, {"origin", "0 0 0"}});
        }
        all.push_back({{"classname", "ambient_generic"}, {"targetname", "rex_bark"}, {"parentname", "rex"}, {"origin", "0 0 0"}});
        all.push_back({{"classname", "trigger_hurt"}, {"targetname", "rex_hurt"}, {"parentname", "rex_bark"}, {"origin", "0 0 0"}});
        bsp.set_entities(all);
        sim::World world(bsp);
        world.start();
        CHECK(Dogs::map_bites(world, world.find("rex").front()));
        CHECK_FALSE(Dogs::map_bites(world, world.find("bella").front()));
    }
}
