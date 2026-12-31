// OpenBL's enemy vampires that use their disciplines (docs/scripting/enemy_powers.md).

#include "openbl/formats/bsp.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/npc_powers.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/group_rules.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <random>
#include <string>
#include <vector>

using namespace openbl;
using game::FightView;
using game::NpcPower;
using game::power_urgency;

namespace {

// A map with its vampires, one of them brought to blows with the player.
struct Fight {
    vfs::GameFileSystem fs;
    sim::Rules rules;
    formats::BspFile bsp;
    sim::World world;
    sim::Player* player = nullptr;
    game::NpcCombat combat;
    game::NpcActions actions;
    game::NpcPowers powers;
    game::NpcPowers::PlayerState state;
    std::mt19937 rng{5};
    float t = 1.0f;
    bool on = true;
    std::vector<std::string> log;

    Fight(const std::filesystem::path& dir, const std::string& map)
        : fs(dir), rules(sim::Rules::load(fs)), bsp(formats::parse_bsp(*fs.read("maps/" + map + ".bsp"))), world(bsp),
          combat(fs), actions(fs) {
        world.set_files(&fs);
        world.set_rules(&rules);
        world.set_player_character(sim::Character::from_template(rules, "Player_Brujah", 1));
        world.start();
        player = &world.spawn_player();
        world.advance(0.1);
        combat.reset(game::NavGraph::load(fs, map));
        combat.set_busy([this](sim::EntityId id) { return powers.casting(id); });
    }
    sim::EntityId of(std::string_view stats, bool unscripted = false) {
        for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
            const sim::Entity* e = world.entity(id);
            const sim::Character* c = e && dynamic_cast<const sim::Npc*>(e) ? world.character(id) : nullptr;
            if (c && !e->removed() && !sim::dead(*c) && formats::iequals(e->value("stattemplate"), stats) &&
                (!unscripted || e->targetname().starts_with("obfuscate"))) {
                if (e->hidden()) {
                    world.fire_input(id, "ScriptUnhide", "", sim::kNoEntity, sim::kNoEntity);
                    world.advance(0.05);
                }
                return id;
            }
        }
        return sim::kNoEntity;
    }
    // The player before it, and it their enemy.
    void face(sim::EntityId id, float away) {
        sim::Entity* e = world.entity(id);
        const formats::Vec3 at = e->position();
        player->teleport(world, {at[0] + away, at[1], at[2] + 1.0f});
        e->face(world, 0.0f);
        combat.provoke(world, id);
    }
    void run(float seconds) {
        for (const float end = t + seconds; t < end - 0.001f;) {
            t += 0.05f;
            world.advance(0.05);
            powers.update(world, actions, combat, state, {}, on, t);
            (void)combat.update(world, actions, *player, t, rng);
            actions.update(world, t);
            for (std::string& line : powers.take_log()) {
                log.push_back(std::move(line));
            }
        }
    }
    void hurt(sim::EntityId id, float share) {
        world.hurt_npc(id, share * static_cast<float>(world.character(id)->max_health()), 0, player->id());
    }
    int level(sim::EntityId id, NpcPower p) { return game::NpcPowers::levels(world, id)[static_cast<std::size_t>(p)]; }
    // Before it until it calls on something, or `tries` steps have gone.
    bool until_cast(sim::EntityId id, float away, int tries = 200) {
        for (int i = 0; i < tries && !powers.casting(id); ++i) {
            face(id, away);
            run(0.05f);
        }
        return powers.casting(id);
    }
    bool logged(std::string_view what) const {
        return std::any_of(log.begin(), log.end(), [&](const std::string& l) { return l.find(what) != std::string::npos; });
    }
};

} // namespace

TEST_CASE("Enemy powers: when each is wanted") {
    FightView v;
    v.distance = 100;
    CHECK(power_urgency(NpcPower::Potence, 3, v) == 0); // The fight just begun.
    v.fought = 6;
    CHECK(power_urgency(NpcPower::Potence, 3, v) == 1);
    CHECK(power_urgency(NpcPower::Potence, 0, v) == 0); // Not had.
    v.foe_guards = true;
    CHECK(power_urgency(NpcPower::Potence, 3, v) == 2);
    v.distance = 400;
    CHECK(power_urgency(NpcPower::Potence, 3, v) == 0); // Out of reach.
    v.distance = 100;
    v.hand_to_hand = false;
    CHECK(power_urgency(NpcPower::Potence, 3, v) == 0);

    FightView f;
    f.health = 0.4f;
    CHECK(power_urgency(NpcPower::Fortitude, 3, f) == 0); // Low, but nobody hurts it.
    f.lost = 0.05f;
    CHECK(power_urgency(NpcPower::Fortitude, 3, f) == 2);
    f.health = 0.85f;
    CHECK(power_urgency(NpcPower::Fortitude, 3, f) == 0);
    f.lost = 0.1f;
    CHECK(power_urgency(NpcPower::Fortitude, 3, f) == 1);

    FightView c;
    c.distance = 600;
    CHECK(power_urgency(NpcPower::Celerity, 3, c) == 0);
    c.foe_gun = true;
    CHECK(power_urgency(NpcPower::Celerity, 3, c) == 1);
    c.hand_to_hand = false;
    CHECK(power_urgency(NpcPower::Celerity, 3, c) == 0);
    c.distance = 150;
    CHECK(power_urgency(NpcPower::Celerity, 3, c) == 1);

    FightView p;
    p.distance = 500;
    p.friends = 1;
    CHECK(power_urgency(NpcPower::Presence, 1, p) == 0);
    p.friends = 2;
    CHECK(power_urgency(NpcPower::Presence, 1, p) == 1);
    p.distance = 600;
    CHECK(power_urgency(NpcPower::Presence, 1, p) == 0); // Past the first level's 512.
    CHECK(power_urgency(NpcPower::Presence, 2, p) == 1);
    p.presence_about = true;
    CHECK(power_urgency(NpcPower::Presence, 2, p) == 0);

    FightView w;
    w.distance = 100;
    w.fought = 6;
    CHECK(power_urgency(NpcPower::Protean, 1, w) == 0);
    CHECK(power_urgency(NpcPower::Protean, 3, w) == 1);
    w.health = 0.5f;
    CHECK(power_urgency(NpcPower::BloodShield, 3, w) == 2);

    // The hunters'.
    FightView h;
    h.distance = 200;
    CHECK(power_urgency(NpcPower::HolyLight, 1, h) == 1);
    CHECK(power_urgency(NpcPower::DivineVision, 1, h) == 0);
    h.lost = 0.1f;
    CHECK(power_urgency(NpcPower::HolyLight, 1, h) == 2);
    CHECK(power_urgency(NpcPower::ShieldOfFaith, 1, h) == 1);
    h.foe_kindred = false;
    CHECK(power_urgency(NpcPower::HolyLight, 1, h) == 0); // A mortal is not blinded.
    h.foe_kindred = true;
    h.distance = 900;
    CHECK(power_urgency(NpcPower::HolyLight, 1, h) == 0);
    h.distance = 200;
    h.sees = false;
    h.unseen = 1;
    CHECK(power_urgency(NpcPower::HolyLight, 1, h) == 0);
    CHECK(power_urgency(NpcPower::DivineVision, 1, h) == 0);
    h.unseen = 2.5f;
    CHECK(power_urgency(NpcPower::DivineVision, 1, h) == 2);
}

TEST_CASE("Enemy powers integration: the blood hunt's Potence vampire uses his, pays for it and waits") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Fight f(*dir, "sm_hub_2");
    const sim::EntityId id = f.of("BloodHuntPotence", true);
    REQUIRE(id != sim::kNoEntity);
    sim::Character& c = *f.world.character(id);
    const int strength = c.current("Strength"), blood = c.current("BloodPool");
    REQUIRE(game::NpcPowers::levels(f.world, id)[static_cast<std::size_t>(NpcPower::Potence)] == 3);

    SUBCASE("on") {
        f.face(id, 80);
        f.state.guards = true;
        f.run(0.5f);
        CHECK_FALSE(f.powers.casting(id)); // It takes the player in first.
        for (int i = 0; i < 200 && !f.powers.casting(id); ++i) {
            f.face(id, 80);
            f.run(0.05f);
        }
        REQUIRE(f.powers.casting(id));
        CHECK(c.current("BloodPool") == blood - 1);
        CHECK(c.own("Active_Potence") == 0); // Not yet: the warning.
        f.run(game::NpcPowers::kWarning + 0.05f);
        CHECK_FALSE(f.powers.casting(id));
        CHECK(c.own("Active_Potence") == 3);
        CHECK(c.current("Strength") == strength + 3);
        CHECK(game::NpcPowers::levels(f.world, id)[static_cast<std::size_t>(NpcPower::Potence)] == 0); // On.
        // 25 s, then nothing for 10.
        f.state.guards = false;
        f.run(24.0f);
        CHECK(c.own("Active_Potence") == 3);
        f.run(1.5f);
        CHECK(c.own("Active_Potence") == 0);
        CHECK(c.current("Strength") == strength);
        CHECK(f.logged("Potence ends"));
        f.state.guards = true;
        for (int i = 0; i < 160; ++i) {
            f.face(id, 80);
            f.run(0.05f);
        }
        CHECK(c.current("BloodPool") == blood - 1);
    }
    SUBCASE("a stake alone stops it") {
        f.state.guards = true;
        for (int i = 0; i < 200 && !f.powers.casting(id); ++i) {
            f.face(id, 80);
            f.run(0.05f);
        }
        REQUIRE(f.powers.casting(id));
        f.hurt(id, 0.4f);
        f.run(0.1f);
        CHECK(f.powers.casting(id));
        dynamic_cast<sim::Npc*>(f.world.entity(id))->set_staked(true);
        f.run(0.05f);
        CHECK_FALSE(f.powers.casting(id));
        CHECK(f.logged("staked"));
        f.run(1.0f);
        CHECK(c.own("Active_Potence") == 0);
        CHECK(c.current("BloodPool") == blood - 1);
    }
    SUBCASE("without the option, or the blood, none") {
        SUBCASE("option") { f.on = false; }
        SUBCASE("blood") { c.set("BloodPool", 2); }
        const int had = c.current("BloodPool");
        f.state.guards = true;
        for (int i = 0; i < 100; ++i) {
            f.face(id, 80);
            f.run(0.05f);
        }
        CHECK(f.log.empty());
        CHECK(c.current("BloodPool") == had);
    }
    SUBCASE("a script's stays the script's") {
        sim::set_scripted_discipline(c, "potence", 2);
        f.state.guards = true;
        for (int i = 0; i < 100; ++i) {
            f.face(id, 80);
            f.run(0.05f);
        }
        CHECK(f.log.empty());
        f.run(30.0f);
        CHECK(c.own("Active_Potence") == 2);
    }
}

TEST_CASE("Enemy powers integration: Bishop Vick's shield, once, at half health; his Celerity") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Fight f(*dir, "la_crackhouse_1");
    const sim::EntityId id = f.of("BishopVick");
    REQUIRE(id != sim::kNoEntity);
    f.world.entity(id)->set_value("player_reaction", "D_HT 5");
    sim::Character& c = *f.world.character(id);
    const auto level = [&](NpcPower p) { return game::NpcPowers::levels(f.world, id)[static_cast<std::size_t>(p)]; };
    CHECK(level(NpcPower::BloodShield) == 3);
    CHECK(level(NpcPower::Celerity) == 3);
    f.hurt(id, 0.55f);
    for (int i = 0; i < 200 && c.current("HealthBuffer") <= 0; ++i) {
        f.face(id, 200);
        f.run(0.05f);
    }
    CHECK(f.logged("Thaumaturgy"));
    CHECK(c.current("HealthBuffer") == 80);
    CHECK(level(NpcPower::BloodShield) == 0);
    // Pressed, he is quicker for its time.
    for (int i = 0; i < 200 && c.own("Active_Celerity") <= 0; ++i) {
        f.face(id, 150);
        f.run(0.05f);
    }
    f.run(0.05f);
    CHECK(c.own("Active_Celerity") == 3);
    CHECK(dynamic_cast<sim::Npc*>(f.world.entity(id))->quickness() == doctest::Approx(1.0f / 0.62f));
    CHECK(game::own_quickness(*f.world.entity(id)) == game::kGunmanSpeed); // His own pace is the faster.
    f.run(14.5f);
    CHECK(dynamic_cast<sim::Npc*>(f.world.entity(id))->quickness() == 1.0f);
}

TEST_CASE("Enemy powers integration: an elite Leopold hunter's shield, sight and holy light") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Fight f(*dir, "sp_soc_3");
    const sim::EntityId id = f.of("SOC_elite");
    REQUIRE(id != sim::kNoEntity);
    sim::Character& c = *f.world.character(id);
    REQUIRE_FALSE(c.kindred);
    // His Numina block's; the vampires' powers are none of his, nor any
    // for the ordinary ones.
    CHECK(f.level(id, NpcPower::ShieldOfFaith) == 5);
    CHECK(f.level(id, NpcPower::DivineVision) == 5);
    CHECK(f.level(id, NpcPower::HolyLight) == 0);
    c.set("Fortitude", 3);
    CHECK(f.level(id, NpcPower::Fortitude) == 0);
    c.set("Fortitude", -1);
    const sim::EntityId plain = f.of("SOC_average");
    REQUIRE(plain != sim::kNoEntity);
    CHECK(f.level(plain, NpcPower::ShieldOfFaith) == 0);
    const int blood = c.current("BloodPool"), soak = c.current("Soak_Pool");

    SUBCASE("the shield, for 20 s and again after 20") {
        f.face(id, 500);
        f.run(1.0f);
        f.hurt(id, 0.15f);
        REQUIRE(f.until_cast(id, 500, 60));
        f.run(game::NpcPowers::kWarning + 0.05f);
        CHECK(c.own("Active_Shield_of_Faith") == 5);
        CHECK(c.current("Soak_Pool") == soak + 5);
        CHECK(c.current("BloodPool") == blood);
        f.run(19.0f);
        CHECK(c.own("Active_Shield_of_Faith") == 5);
        f.run(1.5f);
        CHECK(c.own("Active_Shield_of_Faith") == 0);
        CHECK(c.current("Soak_Pool") == soak);
        CHECK(f.logged("Shield_of_Faith ends"));
        f.hurt(id, 0.15f);
        CHECK_FALSE(f.until_cast(id, 500, 300)); // 15 s.
    }
    SUBCASE("the holy light blinds who stands in its way") {
        c.set("Holy_Light", 5);
        CHECK(f.level(id, NpcPower::HolyLight) == game::NpcPowers::kMostLight);
        c.set("Holy_Light", 1);
        REQUIRE(f.until_cast(id, 200));
        CHECK(f.powers.casts().at(id).power == NpcPower::HolyLight);
        f.run(0.4f);
        CHECK(f.powers.take_blinding() == 0.0f); // The warning.
        SUBCASE("seen") {
            f.run(0.3f);
            CHECK(f.powers.take_blinding() == doctest::Approx(1.0f));
            CHECK(f.logged("blinds the player"));
        }
        SUBCASE("behind something by then") {
            f.player->teleport(f.world, {0, 0, -20000});
            f.run(0.3f);
            CHECK(f.powers.take_blinding() == 0.0f);
            CHECK(f.logged("does not reach"));
        }
        f.run(1.0f);
        CHECK_FALSE(f.powers.casting(id));
        CHECK(f.powers.take_lowered() == std::vector<sim::EntityId>{id});
    }
    SUBCASE("the sight, once the player is lost") {
        f.face(id, 500);
        f.run(1.5f);
        REQUIRE(f.combat.fighting(id));
        f.player->teleport(f.world, {0, 0, -20000});
        f.run(12.0f);
        CHECK(f.logged("calls on Divine_Vision 5"));
        CHECK(f.world.perception().sees_through(f.world, id));
    }
    SUBCASE("without the option, none") {
        f.on = false;
        c.set("Holy_Light", 1);
        CHECK_FALSE(f.until_cast(id, 200, 100));
    }
}

TEST_CASE("Enemy powers integration: the mod Hunters of Faith") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const std::filesystem::path folder = std::filesystem::path(OPENBL_EXAMPLES_DIR) / "hunters_of_faith";
    const vfs::GameFileSystem files(*dir, {folder.string()});
    const sim::Rules game = sim::Rules::load(files);
    std::vector<vfs::ModFileProblem> problems;
    const sim::GroupRules rules(files, &problems);
    CHECK(problems.empty());
    const auto rated = [&](const char* who, const char* what, bool with) {
        const auto plain = sim::Character::from_template(game, who, 1);
        const auto now = rules.stats(game, {who, "npc_VHumanCombatant", "", "sp_soc_3", 1}, plain);
        return with && now.contains(what) ? now.at(what) : plain.current(what);
    };
    CHECK(rated("SOC_average", "Shield_of_Faith", false) == -1);
    CHECK(rated("SOC_average", "Shield_of_Faith", true) == 2);
    CHECK(rated("SOC_elite", "Holy_Light", false) == 0);
    CHECK(rated("SOC_elite", "Holy_Light", true) == 1);
    CHECK(rated("SOC_elite", "Shield_of_Faith", true) == 5);
    CHECK(rated("HunterSafeArea2", "Shield_of_Faith", false) == 3);
    CHECK(rated("HunterSafeArea2", "Divine_Vision", false) == -1);
    CHECK(rated("HunterSafeArea2", "Divine_Vision", true) == 1);
    CHECK(rated("HunterSafeArea", "Divine_Vision", true) == -1);
    CHECK(rated("HunterHuntingAshElite", "Divine_Vision", true) == 1);
    CHECK(rated("HunterHuntingAshElite", "Shield_of_Faith", true) == 3);
}
