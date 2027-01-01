// The travel maps with what mods add to them (docs/MODS.md#travel).

#include "openbl/game/session.hpp"
#include "openbl/game/travel_maps.hpp"
#include "openbl/modding/mod_check.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <set>

using namespace openbl;
using namespace openbl::test;
using game::InterfaceDraw;
using game::TravelMaps;
using game::TravelScreen;

namespace {

void write(const std::filesystem::path& file, const std::string& text) { write_raw(file, bytes(text)); }

// Letters 10 wide whatever their size, pictures of 64 by 32.
class Plain : public game::InterfaceAssets {
public:
    using InterfaceAssets::InterfaceAssets;
    const Font* font(std::string_view face, float tall) override {
        auto glyphs = std::make_shared<formats::FntFile>();
        glyphs->glyphs.resize(1);
        glyphs->glyphs[0].width = 10;
        font_.file = face;
        font_.glyphs = glyphs;
        font_.ascent = tall * 0.8f;
        font_.line = tall;
        return &font_;
    }
    const Picture* picture(std::size_t mod, std::string_view name) override {
        if (name.starts_with("missing")) {
            return nullptr;
        }
        picture_ = {mod, std::string(name), 64, 32};
        return &picture_;
    }

private:
    Font font_;
    Picture picture_;
};

struct Install {
    TempDir tmp;
    std::filesystem::path root = tmp.path() / "game";
    std::vector<std::string> mods;
    Install() {
        std::filesystem::create_directories(root / "Vampire");
        formats::write_vpk(root / "Vampire" / "pack000.vpk", {});
    }
    void add(const std::string& id, const std::string& travel) {
        const auto dir = tmp.path() / id;
        write(dir / "openbl_mod.txt", "Mod { id " + id + " format 1.13 }");
        write(dir / "openbl/travel.txt", "Travel {\n" + travel + "\n}");
        mods.push_back(dir.string());
    }
    vfs::GameFileSystem files() const { return vfs::GameFileSystem(root, mods); }
};

std::vector<std::string> ids(const TravelScreen& s) {
    std::vector<std::string> out;
    for (const auto* p : s.offered()) {
        out.push_back(p->id);
    }
    return out;
}

using Names = std::vector<std::string>;

const std::string kNewYork = R"(
    Maps { new_york { name "New York"  background ny.png  open NewYork_Open  levels "ny_bar_1" } }
    Places {
        harlem { on new_york  name Harlem  level maps/NY_Harlem_1.bsp  picture harlem.png  lit harlem_lit.png  place "420 180 150 90" }
        docks  { on new_york  name Docks  level ny_docks_1  arrive dock_mark  open Docks_Open  place "100 600"  by "cab sewers" }
    }
)";

} // namespace

TEST_CASE("Travel maps: without mods they are the game's") {
    Install in;
    const auto files = in.files();
    std::vector<vfs::ModFileProblem> problems;
    const TravelMaps maps(files, &problems);
    CHECK(problems.empty());
    CHECK_FALSE(maps.changed());
    REQUIRE(maps.maps().size() == 1);
    REQUIRE(maps.places().size() == 12);
    Plain assets(files);
    TravelScreen screen(maps);
    const std::set<std::string, std::less<>> set{"Downtown_Open", "Kingsway_Open", "Hollywood_Open"};
    const auto is_set = [&](std::string_view n) { return set.contains(n); };
    for (const bool sewer : {false, true}) {
        screen.open(sewer, is_set, "la_hub_1");
        screen.point(-1, -1);
        CHECK(screen.maps_there() == 1);
        // What was drawn before there were mods' maps: black, the map, a picture a place.
        const auto draws = screen.frame(assets, 1280, 768);
        REQUIRE(draws.size() == 5);
        CHECK(draws[1].name == "interface/WorldMap/MapBack");
        CHECK(draws[1].at.x == 128);
        CHECK(draws[1].at.w == 1024);
        CHECK(draws[1].part.h == 0.75f);
        CHECK(draws[2].name == (sewer ? "interface/SewerMap/hollywood" : "interface/WorldMap/hollywood"));
        CHECK(draws[2].at.x == 128 + 481);
        CHECK(draws[2].at.w == 171);
        CHECK(draws[2].part.w == doctest::Approx(171.0 / 256));
        CHECK(draws[2].colour.r == 1);
        CHECK(draws[4].at.x == 128 + (sewer ? 377 : 386));
        CHECK(draws[4].part.w == doctest::Approx((sewer ? 169.0 : 165.0) / 256)); // The sewers' 609 is wider.
        // Downtown is where the player is; Hollywood lights up and is picked.
        screen.point(128 + 700, 500);
        CHECK_FALSE(screen.click());
        screen.point(128 + 560, 450);
        CHECK(screen.frame(assets, 1280, 768)[2].name.ends_with("hollywoodHL"));
        const auto t = screen.click();
        REQUIRE(t);
        CHECK(t->map == "hw_hub_1");
        CHECK(t->landmark == (sewer ? "sewer_map_landmark" : "taxi_landmark"));
        CHECK(t->trigger == (sewer ? "sewer_map_trigger" : "taxi_trigger"));
        CHECK_FALSE(t->at_landmark);
        CHECK_FALSE(t->any_way);
        screen.turn(1);
        CHECK(screen.map().id == "main");
    }
}

TEST_CASE("Travel maps: a mod's own map, after the game's") {
    Install in;
    in.add("ny", kNewYork);
    const auto files = in.files();
    std::vector<vfs::ModFileProblem> problems;
    const TravelMaps maps(files, &problems);
    for (const auto& p : problems) {
        MESSAGE(p.line << ": " << p.message);
    }
    CHECK(problems.empty());
    Plain assets(files);
    TravelScreen screen(maps);
    std::set<std::string, std::less<>> set{"Downtown_Open"};
    const auto is_set = [&](std::string_view n) { return set.contains(n); };
    screen.open(false, is_set, "la_hub_1");
    CHECK(screen.maps_there() == 1);
    set.insert("NewYork_Open");
    screen.open(false, is_set, "la_hub_1");
    REQUIRE(screen.maps_there() == 2);
    CHECK(screen.map().id == "main");
    CHECK(ids(screen) == Names{"game/downtown"});
    // By the arrow to the right, and round.
    screen.point(-1, -1);
    auto draws = screen.frame(assets, 1024, 768);
    CHECK(std::any_of(draws.begin(), draws.end(), [](const auto& d) { return d.text == "Los Angeles"; }));
    const auto arrow = std::find_if(draws.begin(), draws.end(), [](const auto& d) { return d.text == ">"; });
    REQUIRE(arrow != draws.end());
    screen.point(arrow->at.x + 2, arrow->at.y - 2);
    CHECK_FALSE(screen.click());
    CHECK(screen.map().id == "ny/new_york");
    CHECK(ids(screen) == Names{"ny/harlem"});
    screen.turn(1);
    CHECK(screen.map().id == "main");
    screen.turn(-1);
    set.insert("Docks_Open");
    // Where the player is: one of its places, or another of its levels.
    for (const char* level : {"ny_harlem_1", "NY_Bar_1"}) {
        screen.open(false, is_set, level);
        CHECK(screen.map().id == "ny/new_york");
    }
    // Harlem's picture, dimmed until it is lit; the docks' name written.
    screen.open(false, is_set, "ny_bar_1");
    screen.point(430, 190);
    draws = screen.frame(assets, 1024, 768);
    CHECK(draws[1].name == "ny.png");
    CHECK(draws[1].mod == 0);
    CHECK(draws[1].at.w == 1536); // As wide as its shape makes it.
    CHECK(draws[2].name == "harlem_lit.png");
    CHECK(std::any_of(draws.begin(), draws.end(), [](const auto& d) { return d.text == "Docks"; }));
    screen.turn(0); // As the program does each frame: what is under the pointer stays.
    auto t = screen.click();
    REQUIRE(t);
    CHECK(t->map == "ny_harlem_1");
    CHECK(t->landmark == "taxi_landmark");
    CHECK(t->at_landmark);
    CHECK(t->any_way);
    screen.point(110, 610);
    t = screen.click();
    REQUIRE(t);
    CHECK(t->landmark == "dock_mark");
    CHECK(t->trigger == "taxi_trigger");
    // By the sewers only the docks; and the first map, though nothing is open.
    set = {"NewYork_Open", "Docks_Open"};
    screen.open(true, is_set, "la_hub_1");
    CHECK(screen.maps_there() == 2);
    CHECK(ids(screen).empty());
    screen.turn(1);
    CHECK(ids(screen) == Names{"ny/docks"});
}

TEST_CASE("Travel maps: changes to the game's places and to other mods' maps") {
    Install in;
    // It is for the next mod's map, whichever is loaded first.
    in.add("more", R"(
        Maps { ny/new_york { closed Snowed_In }  main { name "The Angels"  closed In_NewYork }  far/away { name Nobody } }
        Places {
            queens { on ny/new_york  name Queens  level ny_queens_1  place "700 300" }
            far    { on far/away  name Far  level far_1  place "1 1" }
            game/dane { hide 1 }
            game/museum { place "10 20 30 40"  picture museum.png }
            game/hollywood { level hw_other_1 }
        }
    )");
    in.add("ny", kNewYork + "Places { game/museum { place \"50 60 70 80\" } }");
    const auto files = in.files();
    std::vector<vfs::ModFileProblem> problems;
    const TravelMaps maps(files, &problems);
    CHECK(problems.empty());
    REQUIRE(maps.clashes().size() == 1);
    CHECK(maps.clashes()[0].what == "game/museum, place");
    CHECK(maps.clashes()[0].winner == 1);
    std::set<std::string, std::less<>> set{"NewYork_Open", "Dane_Open", "Museum_Open", "Hollywood_Open"};
    const auto is_set = [&](std::string_view n) { return set.contains(n); };
    Plain assets(files);
    TravelScreen screen(maps);
    screen.open(false, is_set, "x");
    CHECK(screen.map().name == "The Angels");
    CHECK(ids(screen) == Names{"game/museum", "game/hollywood"});
    const auto draws = screen.frame(assets, 1024, 768);
    CHECK(draws[2].name == "museum.png");
    CHECK(draws[2].mod == 0);
    CHECK(draws[2].at.x == 50);
    CHECK(draws[2].part.w == 1);
    CHECK(draws[2].colour.r < 1); // It has no lit one.
    screen.point(500, 330);
    REQUIRE(screen.click());
    CHECK(screen.click()->map == "hw_other_1");
    CHECK(screen.click()->at_landmark);
    screen.turn(1);
    CHECK(ids(screen) == Names{"more/queens", "ny/harlem"});
    // In New York the first map is closed; snowed in, it is all there is.
    set.insert("In_NewYork");
    screen.open(false, is_set, "x");
    CHECK(screen.maps_there() == 1);
    CHECK(screen.map().id == "ny/new_york");
    set.insert("Snowed_In");
    screen.open(false, is_set, "x");
    CHECK(screen.maps_there() == 1);
    CHECK(screen.map().id == "main");
}

TEST_CASE("Travel maps: a chronicle's map in the place of the first") {
    Install in;
    in.add("a", "Maps { paris { name Paris replaces main } } Places { louvre { on paris name Louvre level p_1 place \"1 1\" } "
                "angels { name Angels level la_x place \"1 1\" } }");
    in.add("b", "Maps { rome { name Rome } oslo { name Oslo replaces main } }");
    const auto files = in.files();
    std::vector<vfs::ModFileProblem> problems;
    const TravelMaps maps(files, &problems);
    CHECK(problems.empty());
    std::vector<std::string> names;
    for (const auto& m : maps.maps()) {
        names.push_back(m.name);
    }
    CHECK(names == Names{"Oslo", "Paris", "Rome"}); // The last mod's; no Los Angeles.
    REQUIRE(maps.places().size() == 1);
    CHECK(maps.places()[0].id == "a/louvre");
    REQUIRE(maps.clashes().size() == 1);
    CHECK(maps.clashes()[0].what == "the first map");
}

TEST_CASE("Travel maps: what is wrong in a file is said") {
    Install in;
    in.add("a", R"(
        Stuff { }
        Maps { "a b" { name X }  ok { name Ok  colour red }  ok { name Again }  nameless { }  odd { name Odd replaces ok } }
        Places {
            no_level { name X place "1 1" }
            no_place { name X level l_1 }
            bad      { name X level l_1 place "1 2 3" }
            lost     { name X level l_1 place "1 1" on nowhere }
            silent   { level l_1 place "1 1" }
            small    { name X level l_1 place "1 1" picture x.png }
            way      { name X level l_1 place "1 1" by boat }
            game/mars { hide 1 }
        }
    )");
    const auto files = in.files();
    std::vector<vfs::ModFileProblem> problems;
    const TravelMaps maps(files, &problems);
    std::string all;
    for (const auto& p : problems) {
        CHECK(p.line > 0);
        all += p.message + "\n";
    }
    INFO(all);
    for (const char* said : {"\"Stuff\" is none of its blocks", "\"a b\" is no name", "no key \"colour\" for a map", "two maps \"ok\"",
                             "nameless: it needs a \"name\"", "only \"main\"", "no_level: it needs a \"level\"", "no_place: it needs a \"place\"",
                             "\"place\" is \"1 2 3\"", "lost: there is no map \"a/nowhere\"", "silent: it needs a \"name\" or a \"picture\"",
                             "small: with a picture", "\"by\" is \"boat\"", "there is no place \"game/mars\" among the game's: santamonica"}) {
        CAPTURE(said);
        CHECK(all.find(said) != all.npos);
    }
}

TEST_CASE("Travel maps: to a mod's place and back out of a map without the cab's trigger") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    TempDir tmp;
    write(tmp.path() / "trip/openbl_mod.txt", "Mod { id trip format 1.13 made_for openbl }");
    write(tmp.path() / "trip/openbl/travel.txt", R"(Travel { Places {
        church { name "The church"  level la_confession_1  place "600 500"  open Church_Open }
        gone   { name Gone  level no_such_1  arrive x  place "600 505" }
        cloud  { name Clouds  level ch_cloud_1  arrive no_mark  place "960 700"  picture none.png }
        crypt  { name Crypt  level ch_cloud_1  place "100 100 64 32"  picture deep.png  lit none.png }
    } })");
    // A PNG of 16 bits a channel, which the game does not read: its name is written.
    std::string png("\x89PNG\r\n\x1a\n\0\0\0\rIHDR\0\0\0\x40\0\0\0\x20\x10\x06\0\0\0", 29);
    write(tmp.path() / "trip/openbl/interface/deep.png", png + std::string(8, '\0'));
    const vfs::GameFileSystem fs(*dir, {(tmp.path() / "trip").string()});
    game::Session session(fs, {"Brujah", false, [](std::string_view) {}, {}});
    session.start("la_hub_1");
    TravelScreen screen{TravelMaps(fs)};
    const auto open = [&] {
        REQUIRE(session.scripts().exec("FindPlayer().WorldMap(0)\n"));
        const auto request = session.world().take_map_screen_request();
        REQUIRE(request);
        screen.open(request->sewer, [&](std::string_view n) { return session.scripts().flag_set(n); }, session.map());
    };
    const auto go = [&](float x, float y) {
        game::InterfaceAssets assets(fs);
        screen.frame(assets, 1024, 768);
        screen.point(x, y);
        const auto t = screen.click();
        REQUIRE(t);
        session.world().travel_to(t->landmark, t->trigger, t->map, t->at_landmark);
        CHECK(session.advance(0.1));
        CHECK(session.map() == t->map);
    };
    open();
    CHECK(ids(screen) == Names{"trip/gone", "trip/cloud", "trip/crypt"});
    {
        game::InterfaceAssets assets(fs);
        const auto draws = screen.frame(assets, 1024, 768);
        CHECK(std::any_of(draws.begin(), draws.end(), [](const auto& d) { return d.text == "Crypt"; }));
    }
    REQUIRE(session.scripts().exec("G.Church_Open = 1\nG.Downtown_Open = 1\n"));
    open();
    CHECK(ids(screen) == Names{"game/downtown", "trip/church", "trip/gone", "trip/cloud", "trip/crypt"});
    // No landmark of the cab's in the church: its start.
    session.world().travel_to("taxi_landmark", "taxi_trigger", "la_confession_1", true);
    REQUIRE(session.advance(0.1));
    REQUIRE(session.map() == "la_confession_1");
    CHECK(session.world().find("taxi_trigger").empty());
    const auto starts = session.world().find_by_class("info_player_start");
    REQUIRE_FALSE(starts.empty());
    const auto at = session.world().entity(starts.front())->origin();
    auto feet = session.world().player()->feet();
    CHECK(std::hypot(feet[0] - at[0], feet[1] - at[1]) < 64);
    // And back, to Downtown's cab.
    open();
    go(700, 410);
    CHECK(session.map() == "la_hub_1");
    const auto mark = session.world().landmark("taxi_landmark");
    REQUIRE(mark);
    feet = session.world().player()->feet();
    CHECK(std::hypot(feet[0] - (*mark)[0], feet[1] - (*mark)[1]) < 64);

    // The mod check.
    std::string all;
    for (const auto& f : modding::check_mod(*dir, {}, (tmp.path() / "trip").string())) {
        all += f.path + ": " + f.message + "\n";
    }
    INFO(all);
    for (const char* said : {"church: la_confession_1 has no info_landmark taxi_landmark", "gone: there is no map no_such_1",
                             "gone: it and church cover one another", "cloud: ch_cloud_1 has no info_landmark no_mark",
                             "\"place\" needs its width and height", "crypt: deep.png cannot be read",
                             "crypt: there is no picture none.png in openbl/interface/"}) {
        CAPTURE(said);
        CHECK(all.find(said) != all.npos);
    }
}
