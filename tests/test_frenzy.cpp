#include "openbl/game/melee.hpp"
#include "openbl/game/nav.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/frenzy.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace openbl;

namespace {

// The hub, the player with a pedestrian put 100 units before it (someone to
// turn on), its blood full.
struct Hub {
    vfs::GameFileSystem gfs;
    game::Session session;
    sim::World* w = nullptr;
    sim::Player* player = nullptr;
    sim::Character* me = nullptr;
    explicit Hub(const std::filesystem::path& game) : gfs(game), session(gfs, {}) {
        session.start("sm_hub_1");
        w = &session.world();
        player = w->player();
        me = player->character();
        me->set("BloodPool", me->current("BloodPool_Max"));
        const auto folk = w->find("pedestrian_male");
        REQUIRE_FALSE(folk.empty());
        const formats::Vec3 at = player->feet();
        w->entity(folk.front())->place(*w, {at[0] + 100.0f, at[1], at[2]}, 180.0f);
        w->advance(0.1);
        w->take_infobars();
    }
    bool told(std::string_view type) {
        for (const auto& m : w->take_infobars()) {
            if (m.type == type) {
                return true;
            }
        }
        return false;
    }
};

} // namespace

TEST_CASE("Frenzy: rules.txt's VampFrenzy_Info") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const sim::HealthRules& r = sim::Rules::load(fs).health;
    CHECK(r.frenzy_dmg_amount == 26);
    CHECK(r.frenzy_aggr_dmg_amount == 22);
    CHECK(r.frenzy_default_difficulty == 5);
    CHECK(r.frenzy_blood_min_penalty == 5);
    CHECK(r.frenzy_blood_min_for_hunger == 3);
    CHECK(r.frenzy_hunger_difficulty == 5);
    CHECK(r.frenzy_success_cooldown == doctest::Approx(190.0f));
    CHECK(r.frenzy_failure_cooldown == doctest::Approx(120.0f));
}

TEST_CASE("Frenzy integration: scripts' npc_VFrenzyShadow, there as long as the frenzy lasts") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Hub h(*dir);
    sim::World& w = *h.w;
    sim::Frenzy& frenzy = w.frenzy();
    CHECK(w.find_by_class("npc_VFrenzyShadow").empty());
    REQUIRE(frenzy.check(w, 99999) == sim::Frenzy::Outcome::Frenzied);
    REQUIRE(w.find_by_class("Npc_VFrenzyShadow").size() == 1);
    CHECK(w.find_by_class("Npc_VFrenzyShadow").front() == frenzy.shadow());
    w.advance(11.0);
    CHECK_FALSE(frenzy.frenzying());
    CHECK(w.find_by_class("npc_VFrenzyShadow").empty());
    CHECK(frenzy.shadow() == sim::kNoEntity);
}

TEST_CASE("Frenzy integration: none begins during a stealth kill") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Hub h(*dir);
    sim::World& w = *h.w;
    h.player->set_stealth_victim(w.find("pedestrian_male").front());
    CHECK(w.frenzy().check(w, 99999) == sim::Frenzy::Outcome::Resisted);
    CHECK_FALSE(w.frenzy().frenzying());
    h.player->set_stealth_victim(sim::kNoEntity); // Over: the Beast may come again.
    CHECK(w.frenzy().check(w, 99999) == sim::Frenzy::Outcome::Frenzied);
}

TEST_CASE("Frenzy integration: OpenBL's, a check during a stealth kill waits until it is over") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Hub h(*dir);
    sim::World& w = *h.w;
    sim::Frenzy& frenzy = w.frenzy();
    frenzy.waits_for_hands = true;
    const sim::EntityId victim = w.find("pedestrian_male").front();
    h.player->set_stealth_victim(victim);
    CHECK(frenzy.check(w, 99999) == sim::Frenzy::Outcome::Skipped);
    CHECK(frenzy.waiting());
    CHECK(frenzy.next_check() < w.time()); // No cooldown for it.
    w.advance(1.0);
    CHECK_FALSE(frenzy.frenzying());
    h.player->set_stealth_victim(sim::kNoEntity);
    w.advance(0.1);
    CHECK(frenzy.frenzying());
    CHECK_FALSE(frenzy.waiting());
    // Hunger waits for nothing: it asks by itself, if the blood is still low.
    w.advance(11.0);
    REQUIRE_FALSE(frenzy.frenzying());
    h.player->set_stealth_victim(victim);
    CHECK(frenzy.hunger_check(w, 99999) == sim::Frenzy::Outcome::Skipped);
    CHECK_FALSE(frenzy.waiting());
    // The player dead, nothing waits any more.
    frenzy.check(w, 99999);
    CHECK(frenzy.waiting());
    sim::take_damage(*h.me, 1000.0f, 0);
    REQUIRE(h.player->dead());
    w.advance(0.1);
    CHECK_FALSE(frenzy.waiting());
}

TEST_CASE("Frenzy integration: a check lost gives the Beast ten seconds, then the cooldown") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Hub h(*dir);
    sim::World& w = *h.w;
    sim::Frenzy& frenzy = w.frenzy();
    CHECK_FALSE(frenzy.frenzying());
    CHECK(frenzy.next_check() < 0);
    const int strength = h.me->current("Strength");
    // Forced (a difficulty of 1000 or more is not resisted): the frenzy
    // begins, the clan's effect on (Frenzy(Kindred): Strength +5), the
    // Frenzy message told, the next check 190 s off.
    REQUIRE(frenzy.check(w, 99999) == sim::Frenzy::Outcome::Frenzied);
    CHECK(frenzy.frenzying());
    CHECK(frenzy.count() == sim::Frenzy::kCount);
    CHECK_FALSE(frenzy.hunger());
    CHECK(h.me->current("Strength") == strength + 5);
    // And the clawed form: the fists gone, the claws the only weapon.
    CHECK(h.me->next_best_weapon() == "item_w_claws");
    CHECK_FALSE(h.me->can_wield("item_w_unarmed"));
    CHECK_FALSE(h.me->can_wield("item_w_fists"));
    CHECK(h.told("Frenzy"));
    CHECK(frenzy.take_change() == std::optional(true));
    CHECK(frenzy.next_check() == doctest::Approx(w.time() + 190.0));
    // Another check meanwhile is nothing.
    CHECK(frenzy.check(w, 99999) == sim::Frenzy::Outcome::Skipped);
    // Ten seconds of it.
    w.advance(9.5);
    CHECK(frenzy.frenzying());
    w.advance(1.0);
    CHECK_FALSE(frenzy.frenzying());
    CHECK(h.me->current("Strength") == strength);
    CHECK(h.me->can_wield("item_w_fists"));
    CHECK(h.me->can_wield("item_w_unarmed"));
    CHECK_FALSE(h.me->items.contains("item_w_claws"));
    CHECK(frenzy.take_change() == std::optional(false));
    // Within the cooldown an ordinary check waits; a forced one does not.
    CHECK(frenzy.check(w, 5) == sim::Frenzy::Outcome::Skipped);
    REQUIRE(frenzy.check(w, 99999) == sim::Frenzy::Outcome::Frenzied);
    frenzy.end(w);
    CHECK_FALSE(frenzy.frenzying());
    CHECK(h.me->current("Strength") == strength);
}

TEST_CASE("Frenzy integration: under Obfuscate it runs and ends as ever, whatever becomes of either meanwhile") {
    // (The original can crash there, as the owner has seen.)
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Hub h(*dir);
    sim::World& w = *h.w;
    sim::Frenzy& frenzy = w.frenzy();
    const formats::Vec3 at = h.player->feet();
    enum class Way { Holds, Ended, Begun, Renewed, Struck, Ran, Fed };
    for (const char* clan : {"Player_Nosferatu", "Player_Malkavian", "Player_Gangrel"}) {
        for (int level = 1; level <= 5; ++level) {
            for (const Way way : {Way::Holds, Way::Ended, Way::Begun, Way::Renewed, Way::Struck, Way::Ran, Way::Fed}) {
                CAPTURE(clan);
                CAPTURE(level);
                CAPTURE(static_cast<int>(way));
                // Out of everyone's sight, so that Obfuscate starts.
                h.player->teleport(w, {at[0], at[1], at[2] + 4000});
                *h.me = sim::Character::from_template(h.session.rules(), clan, 1);
                h.me->set("Obfuscate", level);
                h.me->set("BloodPool", h.me->current("BloodPool_Max"));
                w.advance(5.5);
                const int strength = h.me->current("Strength");
                if (way != Way::Begun) {
                    REQUIRE(sim::activate_discipline(*h.me, "Obfuscate", level) == sim::Activation::Activated);
                    w.advance(0.1);
                    REQUIRE(w.perception().obfuscated(w));
                }
                h.player->teleport(w, at);
                REQUIRE(frenzy.check(w, 99999) == sim::Frenzy::Outcome::Frenzied);
                CHECK(w.find_by_class("npc_VFrenzyShadow").size() == 1);
                sim::UserCommand run;
                run.forward = 1;
                for (int i = 0; i < 11 * 30; ++i) {
                    if (i == 90) {
                        switch (way) {
                        case Way::Holds: break;
                        case Way::Ended: sim::end_discipline(*h.me, "Obfuscate"); break;
                        case Way::Begun:
                        case Way::Renewed: sim::activate_discipline(*h.me, "Obfuscate", level); break;
                        case Way::Struck: h.player->hurt(w, 5, 0); break;
                        case Way::Ran:
                            for (auto& [power, time] : h.me->discipline_time) {
                                time.remaining = 0.01;
                            }
                            break;
                        case Way::Fed: frenzy.fed(w); break;
                        }
                    }
                    run.yaw = static_cast<float>(i * 12 % 360);
                    h.player->move(w, run, 1.0f / 30.0f);
                    h.session.advance(1.0 / 30.0);
                }
                CHECK_FALSE(frenzy.frenzying());
                CHECK(h.me->current("Strength") == strength);
                CHECK(w.find_by_class("npc_VFrenzyShadow").empty());
                if (way == Way::Holds) {
                    CHECK(h.me->current("Active_Obfuscate") == level);
                }
                sim::end_discipline(*h.me, "Obfuscate");
            }
        }
    }
}

TEST_CASE("Frenzy integration: blows, hunger, a script's trigger, and a no-frenzy area") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    // One session at a time (one Python host): each case in its own scope.
    {
        Hub h(*dir);
        sim::World& w = *h.w;
        sim::Frenzy& frenzy = w.frenzy();
        // A blow under Dmg_Amount asks nothing; one of 26 is a check at
        // difficulty 5: lost or resisted, the next check is some time off.
        h.player->hurt(w, 25, 0);
        CHECK(frenzy.next_check() < 0);
        h.player->hurt(w, 26, 0);
        CHECK(frenzy.next_check() > w.time());
        const bool frenzied = frenzy.frenzying();
        MESSAGE("the blow of 26: " << (frenzied ? "frenzied" : "resisted"));
        CHECK(frenzy.next_check() == doctest::Approx(w.time() + (frenzied ? 190.0 : 120.0)));
    }
    {
        // Aggravated damage asks from 22.
        Hub h(*dir);
        h.player->hurt(*h.w, 21, sim::damage_bits::Aggravated);
        CHECK(h.w->frenzy().next_check() < 0);
        h.player->hurt(*h.w, 22, sim::damage_bits::Aggravated);
        CHECK(h.w->frenzy().next_check() > h.w->time());
    }
    {
        // Hunger: with the blood under 3 the world asks each tick at
        // difficulty 5 less the blood; lost, it is a hunger frenzy; resisted
        // with less than 4 blood, Need_Blood is told.
        Hub h(*dir);
        h.me->set("BloodPool", 1);
        h.w->advance(0.2);
        REQUIRE(h.w->frenzy().next_check() > h.w->time());
        if (h.w->frenzy().frenzying()) {
            CHECK(h.w->frenzy().hunger());
        } else {
            CHECK(h.told("Need_Blood"));
        }
    }
    {
        // A script's FrenzyTrigger needs no roll, and no one near.
        Hub h(*dir);
        REQUIRE(h.w->fire_input(h.player->id(), "FrenzyTrigger", {}, sim::kNoEntity, sim::kNoEntity));
        CHECK(h.w->frenzy().frenzying());
        CHECK(h.told("Frenzy"));
    }
    {
        // A no-frenzy area (events_world's SetNoFrenzyArea) allows none.
        Hub h(*dir);
        const auto events = h.w->find_by_class("events_world");
        REQUIRE_FALSE(events.empty());
        REQUIRE(h.w->fire_input(events.front(), "SetNoFrenzyArea", "1", sim::kNoEntity, sim::kNoEntity));
        CHECK(h.w->frenzy().check(*h.w, 99999) == sim::Frenzy::Outcome::Skipped);
        REQUIRE(h.w->fire_input(events.front(), "SetNoFrenzyArea", "0", sim::kNoEntity, sim::kNoEntity));
        CHECK(h.w->frenzy().check(*h.w, 99999) == sim::Frenzy::Outcome::Frenzied);
    }
}

TEST_CASE("Frenzy integration: a feed ends it, the embrace the frenzy's; someone 128 units below is not near") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Hub h(*dir);
    sim::World& w = *h.w;
    sim::Frenzy& frenzy = w.frenzy();
    const int strength = h.me->current("Strength");
    REQUIRE(frenzy.check(w, 99999) == sim::Frenzy::Outcome::Frenzied);
    frenzy.take_change();
    // The feed (the shadow's TASK_VFRENZYSHADOW_ATTEMPT_FEED): the frenzy
    // over at once, its effect off, and the embrace the frenzy's.
    frenzy.fed(w);
    CHECK_FALSE(frenzy.frenzying());
    CHECK(frenzy.grapple());
    CHECK(h.me->current("Strength") == strength);
    CHECK(frenzy.take_change() == std::optional(false));
    frenzy.grapple_over();
    CHECK_FALSE(frenzy.grapple());
    // Not frenzying, a feed changes nothing.
    frenzy.fed(w);
    CHECK_FALSE(frenzy.grapple());
    // The box about the player is 128 units up and down (0x10376d46): every
    // NPC out of it, the frenzy has no one to turn on.
    const formats::Vec3 at = h.player->feet();
    for (sim::EntityId id = 0; id < w.entity_count(); ++id) {
        sim::Entity* e = w.entity(id);
        if (e && sim::npc_character_class(e->classname())) {
            const formats::Vec3 o = e->position();
            if (std::abs(o[0] - at[0]) <= sim::Frenzy::kReach && std::abs(o[1] - at[1]) <= sim::Frenzy::kReach) {
                e->place(w, {o[0], o[1], at[2] - 200.0f}, e->yaw());
            }
        }
    }
    CHECK(frenzy.check(w, 99999) == sim::Frenzy::Outcome::Resisted);
}

TEST_CASE("War form integration: the change into the beast and back, no frenzy meanwhile, Protean's time held in a pair") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Hub h(*dir);
    sim::World& w = *h.w;
    sim::Player& p = *h.player;
    sim::Character& me = *h.me;
    CHECK_FALSE(p.wolf());
    CHECK_FALSE(p.wolf_body());
    CHECK(p.wolf_morph_start() < 0);
    // Protean 5: its group raises Fx_Model_Wolf and gives the claws of 16.
    me.set("Protean", 5);
    REQUIRE(sim::activate_discipline(me, "Protean") == sim::Activation::Activated);
    CHECK(me.fx("Fx_Model_Wolf") == 1);
    CHECK(me.next_best_weapon() == "item_w_claws_protean5");
    // The next tick sees it: the change starts, a wolf from now, the body
    // its own until the change is over.
    w.advance(0.05);
    CHECK(p.wolf());
    CHECK_FALSE(p.wolf_body());
    CHECK(p.wolf_morph_to_beast());
    const double began = p.wolf_morph_start();
    CHECK(began >= 0);
    // No frenzy is checked for meanwhile, not even one that cannot be
    // resisted, and the next is put off as after one resisted.
    CHECK(w.frenzy().check(w, 99999) == sim::Frenzy::Outcome::Skipped);
    CHECK_FALSE(w.frenzy().frenzying());
    CHECK(w.frenzy().next_check() == doctest::Approx(w.time() + 120.0));
    // Nor does the player move while the change lasts.
    const formats::Vec3 stood = p.feet();
    sim::UserCommand run;
    run.forward = 1.0f;
    run.yaw = p.body_yaw();
    for (int i = 0; i < 10; ++i) {
        p.move(w, run, 0.05f);
        w.advance(0.05);
    }
    CHECK(std::hypot(p.feet()[0] - stood[0], p.feet()[1] - stood[1]) < 1.0f);
    w.advance(0.5);
    CHECK(p.wolf_morph_start() == began);
    CHECK_FALSE(p.wolf_body());
    // Two seconds on: the beast.
    w.advance(1.1);
    CHECK(p.wolf_morph_start() < 0);
    CHECK(p.wolf());
    CHECK(p.wolf_body());
    CHECK(w.frenzy().check(w, 99999) == sim::Frenzy::Outcome::Skipped);
    // And moves again once it is over.
    for (int i = 0; i < 10; ++i) {
        p.move(w, run, 0.05f);
        w.advance(0.05);
    }
    CHECK(std::hypot(p.feet()[0] - stood[0], p.feet()[1] - stood[1]) > 20.0f);
    // Ended: the change back, still a wolf and the beast's body until it is over.
    sim::end_discipline(me, "Protean");
    CHECK(me.fx("Fx_Model_Wolf") == 0);
    w.advance(0.05);
    CHECK(p.wolf());
    CHECK(p.wolf_body());
    CHECK_FALSE(p.wolf_morph_to_beast());
    CHECK(p.wolf_morph_start() >= 0);
    w.advance(2.1);
    CHECK_FALSE(p.wolf());
    CHECK_FALSE(p.wolf_body());
    CHECK(p.wolf_morph_start() < 0);

    // Taken back half way: a change starts over, of the body into itself.
    REQUIRE(sim::activate_discipline(me, "Protean") == sim::Activation::Activated);
    w.advance(1.0);
    CHECK(p.wolf_morph_to_beast());
    const double first = p.wolf_morph_start();
    sim::end_discipline(me, "Protean");
    w.advance(0.05);
    CHECK(p.wolf_morph_start() > first);
    CHECK_FALSE(p.wolf_morph_to_beast());
    CHECK_FALSE(p.wolf_body());
    CHECK(p.wolf());
    w.advance(2.1);
    CHECK_FALSE(p.wolf());
    CHECK_FALSE(p.wolf_body());

    // Protean's time does not run out while its bearer is in a pair with
    // another (feeding): put off a second at a time. Another's is not held.
    REQUIRE(sim::activate_discipline(me, "Protean") == sim::Activation::Activated);
    me.set("Fortitude", 1);
    REQUIRE(sim::activate_discipline(me, "Fortitude") == sim::Activation::Activated);
    me.paired = true;
    sim::run_disciplines(me, 60.0);
    CHECK(me.current("Active_Protean") == 5);
    CHECK(me.current("Active_Fortitude") == 0);
    CHECK(me.discipline_time.at("Active_Protean").remaining == doctest::Approx(1.0));
    sim::run_disciplines(me, 5.0);
    CHECK(me.current("Active_Protean") == 5);
    me.paired = false;
    sim::run_disciplines(me, 0.5);
    CHECK(me.current("Active_Protean") == 5);
    sim::run_disciplines(me, 0.6);
    CHECK(me.current("Active_Protean") == 0);
    CHECK(me.fx("Fx_Model_Wolf") == 0);
}

TEST_CASE("War form integration: dying ends a change under way in the form it was changing into, and the corpse keeps it") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Hub h(*dir);
    sim::World& w = *h.w;
    sim::Player& p = *h.player;
    sim::Character& me = *h.me;
    me.set("Protean", 5);
    REQUIRE(sim::activate_discipline(me, "Protean") == sim::Activation::Activated);
    w.advance(0.05);
    w.advance(0.5);
    REQUIRE(p.wolf_morph_start() >= 0);
    REQUIRE_FALSE(p.wolf_body());
    (void)w.take_burnings();
    // Killed half way: Event_Killed's RemoveControllerNPC(1, 1) gives the
    // player the double's model, so the corpse that burns is the beast's.
    p.hurt(w, 1000.0f, 0);
    REQUIRE(p.dead());
    CHECK(p.wolf_morph_start() < 0);
    CHECK(p.wolf_body());
    CHECK(w.take_burnings().size() == 1);
    // Protean running out on the dead starts no change back.
    sim::end_discipline(me, "Protean");
    for (int i = 0; i < 60; ++i) {
        w.advance(0.05);
    }
    CHECK(p.wolf_morph_start() < 0);
    CHECK(p.wolf_body());
}

TEST_CASE("Frenzy: the shadow's attacks and run on the player's body") {
    const auto dir = test::game_dir();
    if (!dir) {
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    // A Brujah's body includes shared/male/frenzy.mdl: its three
    // ACT_ATTACK_FRENZY attacks, each with its hit records, and the run.
    const std::string body = "models/character/pc/male/brujah/armor0/brujah_male_armor_0.mdl";
    const game::MeleeMoves moves = game::MeleeMoves::load(fs, body, "FRENZY");
    const auto attacks = moves.of_activity("ACT_ATTACK_FRENZY");
    REQUIRE(attacks.size() == 3);
    for (const game::MeleeAttack* a : attacks) {
        CHECK(a->label.starts_with("frenzy_attack_0"));
        CHECK_FALSE(a->hits.empty());
    }
    CHECK(moves.reaction("ACT_KNOCKBACK_NORMAL_HIGH_BACK") != nullptr); // Its reactions too.
}

TEST_CASE("Frenzy integration: the prey is where an NPC is now, in the shadow's box, alive and shown") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Hub h(*dir);
    sim::World& w = *h.w;
    const sim::EntityId folk = w.find("pedestrian_male").front();
    sim::Entity* e = w.entity(folk);
    const formats::Vec3 at = h.player->feet();
    CHECK(sim::frenzy_prey(w, *h.player, folk)); // 100 units ahead (Hub).
    // Its place now, not its map origin: walked off out of the box, it is
    // no prey wherever the map put it.
    e->place(w, {at[0] + 1100.0f, at[1], at[2]}, 180.0f);
    CHECK_FALSE(sim::frenzy_prey(w, *h.player, folk));
    // 128 units up and down (0x10376d46).
    e->place(w, {at[0] + 100.0f, at[1], at[2] + 120.0f}, 180.0f);
    CHECK(sim::frenzy_prey(w, *h.player, folk));
    e->place(w, {at[0] + 100.0f, at[1], at[2] - 129.0f}, 180.0f);
    CHECK_FALSE(sim::frenzy_prey(w, *h.player, folk));
    e->place(w, {at[0] + 100.0f, at[1], at[2]}, 180.0f);
    // Hidden, or dead, it is left out.
    w.call_input(folk, "ScriptHide", "", sim::kNoEntity, sim::kNoEntity);
    CHECK_FALSE(sim::frenzy_prey(w, *h.player, folk));
    w.call_input(folk, "ScriptUnhide", "", sim::kNoEntity, sim::kNoEntity);
    CHECK(sim::frenzy_prey(w, *h.player, folk));
    sim::Character* c = w.character(folk);
    REQUIRE(c);
    c->set("Health", c->max_health()); // Health counts the damage taken.
    CHECK_FALSE(sim::frenzy_prey(w, *h.player, folk));
}

TEST_CASE("Frenzy integration: the way along the nodes is asked of the player's own hull, not an NPC's") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    game::Session session(gfs, {});
    session.start("sm_asylum_1");
    sim::World& w = session.world();
    const sim::EntityId player = w.player()->id();
    const auto graph = game::NavGraph::load(gfs, "sm_asylum_1");
    REQUIRE(graph);
    // Two nodes of the middle floor the graph links for a human's hull (26
    // units across): the player's (32) does not get between them.
    const formats::Vec3 a{-891.03f, 534.2f, -153.62f}, b{-846.68f, 456.24f, -153.62f};
    const auto node = [&](const formats::Vec3& p) {
        return std::any_of(graph->nodes().begin(), graph->nodes().end(), [&](const formats::Vec3& n) {
            return std::hypot(n[0] - p[0], n[1] - p[1]) < 0.1f && std::abs(n[2] - p[2]) < 0.1f;
        });
    };
    REQUIRE(node(a));
    REQUIRE(node(b));
    CHECK(game::NavGraph::clear(w, sim::kNoEntity, a, b));
    CHECK_FALSE(game::NavGraph::clear(w, player, a, b));
    // Where both fit, both go.
    const formats::Vec3 c{-795.82f, 560.04f, -153.62f}, d{-787.1f, 466.77f, -153.62f};
    REQUIRE(node(c));
    REQUIRE(node(d));
    CHECK(game::NavGraph::clear(w, sim::kNoEntity, d, c));
    CHECK(game::NavGraph::clear(w, player, d, c));
}
