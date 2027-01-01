#include "openbl/game/session.hpp"
#include "openbl/sim/area.hpp"
#include "openbl/sim/cops.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/feeding.hpp"
#include "openbl/sim/frenzy.hpp"
#include "openbl/sim/perception.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/reactions.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <random>
#include <string>
#include <vector>

using namespace openbl;

namespace {

// A hub, a safe area as it starts, the player able to use what it is given.
struct Hub {
    vfs::GameFileSystem gfs;
    game::Session session;
    sim::World* w = nullptr;
    sim::Player* player = nullptr;
    sim::Character* me = nullptr;
    sim::EntityId events = sim::kNoEntity;
    std::vector<std::string> first_lines; // Told as the game began.
    explicit Hub(const std::filesystem::path& game) : gfs(game), session(gfs, {}) {
        session.start("sm_hub_1");
        w = &session.world();
        player = w->player();
        me = player->character();
        events = w->find_by_class("events_world").front();
        first_lines = lines();
    }
    std::vector<std::string> lines() {
        std::vector<std::string> out;
        for (const auto& m : w->take_infobars()) {
            out.push_back(m.type);
        }
        return out;
    }
    void set_area(const char* level) {
        w->fire_input(events, "SetSafeArea", level, sim::kNoEntity, sim::kNoEntity);
    }
    void begin(std::initializer_list<const char*> disciplines) {
        for (const char* d : disciplines) {
            CAPTURE(d);
            REQUIRE(sim::begin_discipline(*me, d, 1));
        }
    }
    bool on(std::string_view discipline) {
        const auto all = sim::active_disciplines(*me);
        return std::any_of(all.begin(), all.end(), [&](const auto& a) { return a.discipline == discipline; });
    }
};

bool has(const std::vector<std::string>& lines, std::string_view line) {
    return std::find(lines.begin(), lines.end(), line) != lines.end();
}

} // namespace

TEST_CASE("Areas integration: the player's weapon and disciplines as SetSafeArea changes the area") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Hub h(*dir);
    sim::World& w = *h.w;
    CHECK(sim::area_type(w) == sim::AreaType::Safe);
    h.player->take_holster_request();
    // The same area again is no change.
    h.begin({"Celerity", "Fortitude"});
    h.set_area("1");
    CHECK(h.on("Celerity"));
    // Combat ends nothing.
    h.set_area("0");
    CHECK(sim::area_type(w) == sim::AreaType::Combat);
    CHECK(h.on("Celerity"));
    CHECK(h.on("Fortitude"));
    CHECK_FALSE(h.player->take_holster_request());
    // A safe area ends Celerity and Protean, and leaves the rest.
    h.set_area("1");
    CHECK_FALSE(h.on("Celerity"));
    CHECK(h.on("Fortitude"));
    CHECK_FALSE(h.player->take_holster_request());
    h.set_area("0");
    h.begin({"Protean"});
    h.set_area("1");
    CHECK_FALSE(h.on("Protean"));
    // Elysium ends them all, and the weapon is put away.
    h.begin({"Celerity"});
    h.set_area("2");
    CHECK(sim::in_elysium(w));
    CHECK_FALSE(h.on("Celerity"));
    CHECK_FALSE(h.on("Fortitude"));
    CHECK(h.player->take_holster_request());
    // Changed about the player, the area says nothing.
    CHECK(h.lines().empty());
}

TEST_CASE("Areas integration: what Elysium bars: weapons but the hidden ones, disciplines, the frenzy") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Hub h(*dir);
    sim::World& w = *h.w;
    const auto& defs = w.rules()->item_defs;
    const auto barred = [&](const char* item) { return sim::weapon_barred(w, defs.at(item).type); };
    CHECK_FALSE(sim::hands_barred(w));
    CHECK_FALSE(barred("item_w_thirtyeight"));
    CHECK_FALSE(sim::discipline_barred(w, "Auspex"));
    h.set_area("2");
    CHECK(sim::hands_barred(w));
    CHECK(barred("item_w_thirtyeight"));
    CHECK(barred("item_w_baseball_bat"));
    CHECK(barred("item_w_fists"));
    CHECK_FALSE(barred("item_w_unarmed"));
    CHECK_FALSE(barred("item_w_claws"));
    CHECK(sim::discipline_barred(w, "Auspex"));
    CHECK(sim::discipline_barred(w, "Corpus_Vampirus"));
    // The blood buff may help with a lock.
    w.set_lockpicking(h.events);
    CHECK(sim::discipline_barred(w, "Auspex"));
    CHECK_FALSE(sim::discipline_barred(w, "Corpus_Vampirus"));
    w.set_lockpicking(sim::kNoEntity);
    // Nobody frenzies there, and one who frenzied before is not held back.
    h.me->set("BloodPool", h.me->current("BloodPool_Max"));
    CHECK(w.frenzy().check(w, 99999) != sim::Frenzy::Outcome::Frenzied);
    h.set_area("1");
    REQUIRE(w.frenzy().check(w, 99999) == sim::Frenzy::Outcome::Frenzied);
    h.set_area("2");
    CHECK_FALSE(sim::hands_barred(w));
    w.frenzy().end(w);
    CHECK(sim::hands_barred(w));
}

TEST_CASE("Areas integration: the line that says where one has come") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Hub h(*dir);
    sim::World& w = *h.w;
    CHECK(has(h.first_lines, "Area_Type_Safe")); // As the game begins.
    h.set_area("0");
    sim::announce_area(w);
    CHECK(h.lines() == std::vector<std::string>{"Area_Type_Combat"});
    h.set_area("2");
    sim::announce_area(w);
    CHECK(h.lines() == std::vector<std::string>{"Area_Type_Elysium"});
    // They come without their sounds (agreed); the cops' line, as others, has its own.
    const auto heard = [&](std::string_view name) {
        return std::any_of(w.sounds().begin(), w.sounds().end(), [&](const auto& s) { return s.second.path.find(name) != std::string::npos; });
    };
    CHECK_FALSE(heard("Area_Type_"));
    w.infobar("Area_Type_CopAlert");
    CHECK(heard("Area_Type_CopAlert"));
    // Every line is one the game has.
    for (const char* line : {"Area_Type_Combat", "Area_Type_Safe", "Area_Type_Elysium", "Area_Type_CopAlert",
                             "Weapons_Not_Allowed", "Disciplines_Not_Allowed"}) {
        CAPTURE(line);
        CHECK(w.rules()->infobar_type(line));
    }
}

TEST_CASE("Areas integration: a feed nobody saw begin is not noticed, in a safe area") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    Hub h(*dir);
    sim::World& w = *h.w;
    std::mt19937 rng(7);
    h.me->set("BloodPool", 1);
    const auto feed = [&] {
        for (const sim::EntityId id : w.find("pedestrian_male")) {
            if (w.character(id) && sim::attempt_feed(w, *h.player, id, false, rng) == sim::FeedAttempt::Fed) {
                return true;
            }
        }
        return false;
    };
    // Seen just now, it is a feed like any other.
    w.advance(0.1);
    const bool seen = w.perception().player_seen_since(w, w.time() - 3.0);
    CHECK(sim::feeds_unnoticed(w) == !seen);
    h.set_area("0");
    CHECK_FALSE(sim::feeds_unnoticed(w)); // Never in a combat area.
    REQUIRE(feed());
    h.player->bite(w);
    CHECK_FALSE(h.player->feeding_unnoticed());
    h.player->stop_feeding(w);
    // Far above the street, where nobody looks, for more than three seconds.
    h.set_area("1");
    const formats::Vec3 at = h.player->feet();
    h.player->teleport(w, {at[0], at[1], at[2] + 6000.0f});
    for (int i = 0; i < 50 && !sim::feeds_unnoticed(w); ++i) {
        h.player->teleport(w, {at[0], at[1], at[2] + 6000.0f});
        w.advance(0.1);
    }
    REQUIRE(sim::feeds_unnoticed(w));
    h.player->teleport(w, at);
    REQUIRE(feed());
    h.player->bite(w);
    CHECK(h.player->feeding_unnoticed());
    // Another comes to stand before them, looking on.
    sim::EntityId onlooker = sim::kNoEntity;
    for (const sim::EntityId id : w.find("pedestrian_male")) {
        if (id != h.player->feeding() && w.character(id)) {
            onlooker = id;
        }
    }
    REQUIRE(onlooker != sim::kNoEntity);
    const formats::Vec3 here = h.player->feet();
    w.entity(onlooker)->place(w, {here[0] + 80.0f, here[1], here[2]}, 180.0f);
    // Acts go by, then count again once the victim is let go.
    const auto noticed = [&] {
        w.reactions().take();
        w.criminal_act(3, -1, "knife");
        w.advance(0.2);
        const auto all = w.reactions().take();
        return std::any_of(all.begin(), all.end(), [&](const auto& x) { return x.npc == onlooker; });
    };
    CHECK_FALSE(noticed());
    h.player->stop_feeding(w);
    CHECK_FALSE(h.player->feeding_unnoticed());
    CHECK(noticed());
}
