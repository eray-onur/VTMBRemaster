#include "openbl/audio/dsp.hpp"
#include "openbl/game/melee.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/frenzy.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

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
    CHECK(frenzy.take_change() == std::optional(false));
    // Within the cooldown an ordinary check waits; a forced one does not.
    CHECK(frenzy.check(w, 5) == sim::Frenzy::Outcome::Skipped);
    REQUIRE(frenzy.check(w, 99999) == sim::Frenzy::Outcome::Frenzied);
    frenzy.end(w);
    CHECK_FALSE(frenzy.frenzying());
    CHECK(h.me->current("Strength") == strength);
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

TEST_CASE("Frenzy: the filter on the game's sounds, dsp_presets.txt's preset 140") {
    // A low tone passes much as it was; a high one is cut by the low-pass.
    const auto rms = [](float hz, bool on, int seconds_tenths) {
        audio::FrenzyFilter filter(48000);
        std::vector<float> buf(4800 * 2);
        double t = 0, sum = 0;
        std::size_t n = 0;
        for (int block = 0; block < seconds_tenths; ++block) {
            for (std::size_t f = 0; f < 4800; ++f, t += 1.0 / 48000) {
                buf[2 * f] = buf[2 * f + 1] = static_cast<float>(std::sin(2 * 3.14159265358979 * hz * t));
            }
            filter.process(buf.data(), 4800, on);
            if (block >= seconds_tenths / 2) {
                for (float v : buf) {
                    sum += v * v;
                    ++n;
                }
            }
        }
        return std::sqrt(sum / static_cast<double>(n));
    };
    const double clean = 1.0 / std::sqrt(2.0);
    CHECK(rms(200, false, 10) == doctest::Approx(clean).epsilon(0.001)); // Off: untouched.
    CHECK(rms(200, true, 10) > 0.6 * clean);
    CHECK(rms(12000, true, 10) < 0.35 * clean); // Only the 0.2 left clean comes through.
    // Off again, it fades out over 0.75 s.
    audio::FrenzyFilter filter(48000);
    std::vector<float> buf(4800 * 2, 0.0f);
    filter.process(buf.data(), 4800, true);
    CHECK(filter.level() == doctest::Approx(1.0f));
    filter.process(buf.data(), 4800, false);
    CHECK(filter.level() > 0.8f);
    CHECK(filter.level() < 0.9f);
    for (int i = 0; i < 7; ++i) {
        filter.process(buf.data(), 4800, false);
    }
    CHECK(filter.level() == 0.0f);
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
