// The interface elements of mods made for OpenBL: what their file says, how
// they fit screens of every shape, and what scripts show
// (docs/MODS.md#interface).

#include "openbl/game/mod_interface.hpp"
#include "openbl/game/session.hpp"
#include "openbl/modding/mod_check.hpp"
#include "openbl/script/python_host.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>

using namespace openbl;
using namespace openbl::test;
using game::InterfaceDraw;
using game::InterfaceRect;
using game::ModInterface;

namespace {

void write(const std::filesystem::path& file, const std::string& text) { write_raw(file, bytes(text)); }

// Letters half as wide as they are tall, and pictures of 64 by 32.
class Plain : public game::InterfaceAssets {
public:
    using InterfaceAssets::InterfaceAssets;
    const Font* font(std::string_view face, float tall) override {
        if (face == "none") {
            return nullptr;
        }
        auto glyphs = std::make_shared<formats::FntFile>();
        glyphs->glyphs.resize(1);
        glyphs->glyphs[0].width = 10;
        auto& f = fonts_[tall];
        f.file = face;
        f.scale = tall / 20;
        f.glyphs = glyphs;
        f.ascent = tall * 0.8f;
        f.line = tall;
        return &f;
    }
    const Picture* picture(std::size_t mod, std::string_view name) override {
        if (name.empty() || name == "missing") {
            return nullptr;
        }
        auto& p = pictures_[std::string(name)];
        p = {mod, std::string(name), 64, 32};
        return &p;
    }

private:
    std::map<float, Font> fonts_;
    std::map<std::string, Picture> pictures_;
};

struct Install {
    TempDir tmp;
    std::filesystem::path root = tmp.path() / "game";
    std::vector<std::string> mods;
    explicit Install(const std::string& layout) {
        std::filesystem::create_directories(root / "Vampire");
        formats::write_vpk(root / "Vampire" / "pack000.vpk", {});
        add("a", layout);
    }
    void add(const std::string& id, const std::string& layout) {
        const auto dir = tmp.path() / id;
        write(dir / "openbl_mod.txt", "Mod { id " + id + " format 1.12 }");
        write(dir / "openbl/interface.txt", "Interface {\n" + layout + "\n}");
        mods.push_back(dir.string());
    }
    vfs::GameFileSystem files() const { return vfs::GameFileSystem(root, mods); }
};

constexpr std::array<std::pair<float, float>, 9> kScreens = {{{640, 480}, {800, 600}, {1024, 768}, {1280, 720}, {1280, 1024},
                                                              {1920, 1080}, {2560, 1080}, {3840, 2160}, {5120, 1440}}};

bool overlap(const InterfaceRect& a, const InterfaceRect& b) {
    return a.x < b.x + b.w - 0.01f && b.x < a.x + a.w - 0.01f && a.y < b.y + b.h - 0.01f && b.y < a.y + a.h - 0.01f;
}

script::PythonHost::ShownValues values(std::initializer_list<std::pair<std::string, std::string>> list) {
    script::PythonHost::ShownValues out;
    for (const auto& [k, v] : list) {
        out[k].text = v;
    }
    return out;
}

// Drawn long enough to be whole.
ModInterface::Frame settled(ModInterface& ui, game::InterfaceAssets& assets, float w, float h, double& now,
                            std::span<const InterfaceRect> taken = {}) {
    ModInterface::Frame out;
    for (int i = 0; i < 40; ++i) {
        out = ui.frame(assets, w, h, now += 0.1, taken);
    }
    return out;
}

} // namespace

TEST_CASE("Mod interface: what is wrong in the file is said, and the rest of it counts") {
    const Install in("good { place \"bottom left\" Text { text Hi } }\n"
                     "good { }\n"
                     "leaf 1\n"
                     "odd { place sideways Text { colur red Row { } } Circle { } layout pile width wide padding \"1 2 3\" }\n"
                     "ring { place \"below gnir\" }\n"
                     "gnir { place \"right of ring\" }\n"
                     "lost { place \"below nobody\" }");
    std::vector<vfs::ModFileProblem> problems;
    const auto files = in.files();
    const ModInterface ui(files, &problems);
    CHECK(ui.names("a") == std::vector<std::string>{"good", "odd", "ring", "gnir", "lost"});
    const auto says = [&](std::string_view part, std::size_t line) {
        return std::any_of(problems.begin(), problems.end(),
                           [&](const auto& p) { return p.message.find(part) != std::string::npos && p.line == line; });
    };
    CHECK(says("two elements called good", 3));
    CHECK(says("\"leaf\" is no element", 4));
    CHECK(says("\"place\" is \"sideways\"", 5));
    CHECK(says("no key \"colur\"", 5));
    CHECK(says("a Text holds no other boxes", 5));
    CHECK(says("there is no box \"Circle\"", 5));
    CHECK(says("\"layout\" is \"pile\"", 5));
    CHECK(says("\"width\" is \"wide\"", 5));
    CHECK(says("\"padding\"", 5));
    CHECK(says("there is no element gnir", 6));
    CHECK(says("there is no element nobody", 8));
    CHECK(problems.size() == 11);
}

TEST_CASE("Mod interface: an element is as large and stands as far in on every screen") {
    const Install in("corner { place \"bottom right\" margin 20 show 1 width 200 Text { text \"One two\" size 20 } }\n"
                     "wide { place top show 1 width 50% min_width 300 max_width 700 Text { text Hello } }\n"
                     "middle { place middle show 1 Picture { picture x width 100 } }");
    const auto files = in.files();
    Plain assets(files);
    for (const auto& [w, h] : kScreens) {
        CAPTURE(w);
        CAPTURE(h);
        ModInterface ui(files);
        double now = 0;
        const auto f = settled(ui, assets, w, h, now);
        REQUIRE(f.placed.size() == 3);
        const float unit = h / 768;
        const auto at = [&](std::size_t element) {
            return std::find_if(f.placed.begin(), f.placed.end(), [&](const auto& p) { return p.element == element; })->at;
        };
        const InterfaceRect corner = at(0), wide = at(1), middle = at(2);
        CHECK(corner.w == doctest::Approx(200 * unit));
        CHECK(h - corner.y - corner.h == doctest::Approx(20 * unit));
        CHECK(w - corner.x - corner.w == doctest::Approx((20 + 118) * unit)); // In from the blood bar's emblem.
        CHECK(wide.w == doctest::Approx(std::min(std::clamp(w / 2, 300 * unit, 700 * unit), w - 2 * 134 * unit)));
        CHECK(wide.x == doctest::Approx((w - wide.w) / 2));
        CHECK(middle.x + middle.w / 2 == doctest::Approx(w / 2));
        CHECK(middle.y + middle.h / 2 == doctest::Approx(h / 2));
        CHECK(middle.h == doctest::Approx(50 * unit)); // The picture's shape.
    }
}

TEST_CASE("Mod interface: rows go on in a new line, texts wrap, and nothing leaves its box") {
    const Install in("one { place middle layout row gap 10 padding 5 show 1 max_width 220 background \"0 0 0\"\n"
                     "Picture { picture a width 100 } Picture { picture b width 100 } Picture { picture c width 100 } }\n"
                     "two { place bottom show 1 width 100 Text { text \"aaaa bbbb cccc dddddddddddddddddddddd\" size 20 } }\n"
                     "three { place top show 1 width 200 layout row gap 0 Text { text ab size 20 } Bar { value 1 height 20 } Picture { picture d width 30 } }\n"
                     "five { place \"top left\" show 1 layout row width 300 Text { text \"filled up to the end\" size 20 width fill } Text { text ab size 20 } }\n"
                     "four { place left show 1 layout grid cell 40 gap 0 items list max_width 130 Text { text \"{item}\" size 20 }\n"
                     "values { list { 1 a 2 b 3 c 4 d } } }");
    const auto files = in.files();
    Plain assets(files);
    for (const auto& [w, h] : kScreens) {
        CAPTURE(w);
        ModInterface ui(files);
        double now = 0;
        const auto f = settled(ui, assets, w, h, now);
        const float u = h / 768;
        std::map<std::string, InterfaceRect> pictures;
        std::vector<std::string> lines;
        for (const InterfaceDraw& d : f.draws) {
            if (d.kind == InterfaceDraw::Kind::Picture) {
                pictures[d.name] = d.at;
            } else if (d.kind == InterfaceDraw::Kind::Text && d.colour.r > 0) {
                lines.push_back(d.text);
            }
            if (d.kind != InterfaceDraw::Kind::Text) {
                CHECK(std::any_of(f.placed.begin(), f.placed.end(), [&](const auto& p) {
                    return d.at.x >= p.at.x - 1 && d.at.y >= p.at.y - 1 && d.at.x + d.at.w <= p.at.x + p.at.w + 1 &&
                           d.at.y + d.at.h <= p.at.y + p.at.h + 1;
                }));
            }
        }
        // Two beside each other, the third under them.
        CHECK(pictures["a"].y == pictures["b"].y);
        CHECK(pictures["b"].x > pictures["a"].x);
        CHECK(pictures["c"].x == pictures["a"].x);
        CHECK(pictures["c"].y == doctest::Approx(pictures["a"].y + 60 * u).epsilon(0.02));
        // Ten letters a line; the long word is broken.
        const auto has = [&](std::string_view line) { return std::find(lines.begin(), lines.end(), line) != lines.end(); };
        CHECK(has("aaaa bbbb"));
        CHECK(has("cccc"));
        CHECK(has("dddddddddd"));
        CHECK(has("dd"));
        CHECK(std::any_of(f.complaints.begin(), f.complaints.end(),
                          [](const auto& c) { return c.message.find("broken in two") != std::string::npos; }));
        // The bar has what the others leave of the row.
        const auto bar = std::find_if(f.draws.begin(), f.draws.end(), [&](const InterfaceDraw& d) {
            return d.kind == InterfaceDraw::Kind::Fill && std::abs(d.at.w - 150 * u) <= 2; // To whole pixels.
        });
        CHECK(bar != f.draws.end());
        // What fills a row is laid out in what it gets, not in less.
        CHECK(std::none_of(f.complaints.begin(), f.complaints.end(), [](const auto& c) { return c.message.find("\"fill") != std::string::npos; }));
        CHECK(has("filled up to the end"));
        // A cell for each in the list, three to a line.
        const auto grid = std::find_if(f.placed.begin(), f.placed.end(), [](const auto& p) { return p.element == 4; });
        CHECK(grid->at.w == doctest::Approx(120 * u));
        CHECK(grid->at.h == doctest::Approx(40 * u).epsilon(0.05));
        CHECK(has("d"));
    }
}

TEST_CASE("Mod interface: elements of several mods keep clear of each other and of the HUD") {
    Install in("one { place \"top right\" show 1 width 300 Space { height 100 } }\n"
               "two { place \"top right\" show 1 width 250 Space { height 100 } }\n"
               "beside { place \"left of one\" show 1 width 300 Space { height 40 } }\n"
               "under { place \"below two\" show 1 width 100 Space { height 40 } }");
    in.add("b", "one { place \"top right\" order -1 show 1 width 200 Space { height 30 } }\n"
                "title { place top show 1 width 400 Space { height 60 } }\n"
                "low { place bottom show 1 width 200 Space { height 50 } }\n"
                "low2 { place \"bottom left\" show 1 width 200 Space { height 50 } }");
    const auto files = in.files();
    Plain assets(files);
    for (const auto& [w, h] : kScreens) {
        CAPTURE(w);
        CAPTURE(h);
        const float u = h / 768;
        const std::vector<InterfaceRect> taken = {{0, 0, 420 * u, 70 * u}, {w / 2 - 60 * u, 630 * u, 120 * u, 138 * u}};
        ModInterface ui(files);
        double now = 0;
        const auto f = settled(ui, assets, w, h, now, taken);
        REQUIRE(f.placed.size() == 8);
        const InterfaceRect bars[] = {{0, 146 * u, 80 * u, h}, {w - 80 * u, 146 * u, 80 * u, h},
                                      {0, 650 * u, 112 * u, h}, {w - 112 * u, 650 * u, 112 * u, h}};
        for (std::size_t i = 0; i < f.placed.size(); ++i) {
            const InterfaceRect& a = f.placed[i].at;
            CAPTURE(ui.elements()[f.placed[i].element].id);
            CHECK(a.x >= -0.01f);
            CHECK(a.y >= -0.01f);
            CHECK(a.x + a.w <= w + 0.01f);
            CHECK(a.y + a.h <= h + 0.01f);
            for (std::size_t j = i + 1; j < f.placed.size(); ++j) {
                CHECK_FALSE(overlap(a, f.placed[j].at));
            }
            for (const InterfaceRect& t : taken) {
                CHECK_FALSE(overlap(a, t));
            }
            for (const InterfaceRect& t : bars) {
                CHECK_FALSE(overlap(a, t));
            }
        }
        // The other mod's, whose order is lower, is first.
        const auto at = [&](std::size_t e) {
            return std::find_if(f.placed.begin(), f.placed.end(), [&](const auto& p) { return p.element == e; })->at;
        };
        CHECK(at(4).y < at(0).y);
        CHECK(at(0).y < at(1).y);
        CHECK(at(3).y == doctest::Approx(at(1).y + at(1).h + 6 * u)); // Below its neighbour.
    }
}

TEST_CASE("Mod interface: values, conditions, settings, fades and time") {
    const Install in("a { place middle fade 0.5 scale \"{$size}\"\n"
                     "Text { text \"{n} of {$most}{none}\\nend\" colour \"{c}\" shadow 0 }\n"
                     "Text { if n text yes shadow 0 } Text { if !n text no shadow 0 } Text { if \"n >= 3\" text many shadow 0 }\n"
                     "Text { wider_than 1.5 text broad shadow 0 } Text { narrower_than 1.5 text slim shadow 0 }\n"
                     "values { n 0 c \"255 0 0\" } }\n"
                     "b { place bottom stays 2 fade 0 Text { text brief shadow 0 } }\n"
                     "c { place top fade 0 Bar { value \"{v}\" of 10 width 100 } }");
    const auto files = in.files();
    Plain assets(files);
    write(in.tmp.path() / "a/openbl/settings.txt",
          "Settings { most { type number min 1 max 9 default 7 } size { type number min 1 max 2 default 1 } }");
    const auto with_settings = in.files();
    ModInterface ui(files);
    vfs::ModSettings settings(with_settings);
    ui.set_settings(settings);
    const auto texts = [](const ModInterface::Frame& f) {
        std::string out;
        for (const auto& d : f.draws) {
            out += d.kind == InterfaceDraw::Kind::Text ? d.text + "|" : "";
        }
        return out;
    };
    double now = 100;
    CHECK(settled(ui, assets, 1280, 720, now).draws.empty()); // Nothing is there until it is shown.
    ui.show("a", "A", {});
    auto f = ui.frame(assets, 1280, 720, now += 0.25);
    CHECK(texts(f) == "0 of 7|end|no|broad|");
    CHECK(f.draws.at(0).colour.a == doctest::Approx(0.5)); // Half faded in.
    CHECK(f.draws.at(0).colour.g == 0);
    ui.show("a", "a", values({{"n", "3"}}));
    f = settled(ui, assets, 1024, 768, now);
    CHECK(texts(f) == "3 of 7|end|yes|many|slim|");
    CHECK(f.draws.at(0).colour.a == 1);
    CHECK(f.draws.at(0).colour.g == 0); // The values not given again stay.
    const float one = f.placed.at(0).at.h;
    settings.set("a", "size", "2");
    ui.set_settings(settings);
    CHECK(settled(ui, assets, 1024, 768, now).placed.at(0).at.h == doctest::Approx(2 * one).epsilon(0.02));
    ui.show("b", "a", {}); // Another mod's is not one's own.
    ui.hide("a", "a");
    CHECK(settled(ui, assets, 1024, 768, now).draws.empty());

    ui.show("a", "b", {});
    CHECK(texts(ui.frame(assets, 1280, 720, now += 0.1)) == "brief|");
    CHECK(texts(ui.frame(assets, 1280, 720, now += 1.8)) == "brief|");
    CHECK(texts(ui.frame(assets, 1280, 720, now += 0.4)).empty());

    // A bar moves to where it is to be.
    ui.show("a", "c", values({{"v", "0"}}));
    CHECK(ui.frame(assets, 1024, 768, now += 0.1).draws.empty());
    ui.show("a", "c", values({{"v", "10"}}));
    f = ui.frame(assets, 1024, 768, now += 0.05);
    REQUIRE(f.draws.size() == 1);
    CHECK(f.draws[0].at.w > 20);
    CHECK(f.draws[0].at.w < 80);
    CHECK(settled(ui, assets, 1024, 768, now).draws.at(0).at.w == 100);
    ui.reset();
    CHECK(settled(ui, assets, 1024, 768, now).draws.empty());
}

TEST_CASE("Mod interface: it gives way to the HUD gently, and is where it belongs at once on a new screen") {
    const Install in("a { place top show 1 fade 0 width 200 Space { height 40 } }");
    const auto files = in.files();
    Plain assets(files);
    ModInterface ui(files);
    double now = 0;
    const float home = settled(ui, assets, 1024, 768, now).placed.at(0).at.y;
    CHECK(home == 16);
    const std::vector<InterfaceRect> boss = {{256, 47, 512, 64}};
    const float first = ui.frame(assets, 1024, 768, now += 0.05, boss).placed.at(0).at.y;
    CHECK(first > home);
    CHECK(first < 100);
    CHECK(settled(ui, assets, 1024, 768, now, boss).placed.at(0).at.y == doctest::Approx(117));
    const std::vector<InterfaceRect> larger = {{512, 94, 1024, 128}};
    CHECK(ui.frame(assets, 2048, 1536, now += 0.01, larger).placed.at(0).at.y == doctest::Approx(234));
}

TEST_CASE("Mod interface: a script shows its own elements, and nothing else") {
    std::string out;
    script::PythonHost host([](std::string_view) { return std::optional<std::string>(); }, [&](std::string_view t) { out += t; });
    host.set_mod_elements("a", {"count", "list"});
    REQUIRE(host.load_mod("a",
                          "show('Count', Kills=3, Share=0.5, name='x', none=None)\n"
                          "def rows(): show('list', them=[1, 'two', {'Name': 'three', 'n': 3}], empty=())\n"
                          "def gone(): hide('count')\n"
                          "def unknown(): show('other')\n"
                          "def bad(): show('count', what=gone)\n"
                          "def worse(): show('count', what=[[1]])\n",
                          "a"));
    auto shows = host.take_mod_shows();
    REQUIRE(shows.size() == 1);
    CHECK(shows[0].mod == "a");
    CHECK(shows[0].element == "count");
    CHECK(shows[0].on);
    CHECK(shows[0].values.at("kills").text == "3");
    CHECK(shows[0].values.at("share").text == "0.5");
    CHECK(shows[0].values.at("name").text == "x");
    CHECK(shows[0].values.at("none").text.empty());
    using Call = script::PythonHost::ModCall;
    CHECK(host.call_mod("a", "rows", {}) == Call::Fine);
    CHECK(host.call_mod("a", "gone", {}) == Call::Fine);
    shows = host.take_mod_shows();
    REQUIRE(shows.size() == 2);
    REQUIRE(shows[0].values.at("them").rows.size() == 3);
    CHECK(shows[0].values.at("them").rows[1].at("item") == "two");
    CHECK(shows[0].values.at("them").rows[2].at("name") == "three");
    CHECK(shows[0].values.at("empty").list);
    CHECK_FALSE(shows[1].on);
    CHECK(out.empty());
    for (const char* function : {"unknown", "bad", "worse"}) {
        out.clear();
        CHECK_MESSAGE(host.call_mod("a", function, {}) == Call::Raised, function);
    }
    CHECK(host.take_mod_shows().empty());
    host.exec("import openbl\nopenbl.show('count')"); // Not from the game's own scripts.
    CHECK(out.find("for a mod's own script") != std::string::npos);
}

TEST_CASE("Mod interface integration: the example fits every screen in the game's own fonts") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const auto mod = std::filesystem::path(OPENBL_EXAMPLES_DIR) / "spoils_of_the_hunt";
    const vfs::GameFileSystem files(*dir, {mod.string()});
    std::vector<vfs::ModFileProblem> problems;
    ModInterface ui(files, &problems);
    CHECK(problems.empty());
    game::InterfaceAssets assets(files);
    // Text is in letters as large as asked for, whatever sizes the files have.
    for (const float tall : {9.0f, 14.0f, 23.0f, 40.0f, 60.0f, 120.0f}) {
        for (const char* face : {"text", "title", "small", "plain", "digits", "hand", "Times New Roman"}) {
            const auto* f = assets.font(face, tall);
            REQUIRE_MESSAGE(f, face);
            const float size = static_cast<float>(f->glyphs->header[1] + f->glyphs->header[2]) * f->scale;
            CHECK_MESSAGE(size == doctest::Approx(tall).epsilon(0.12), face);
        }
    }
    CHECK_FALSE(assets.font("no such face", 14));
    const auto* drop = assets.picture(0, "drop.png");
    REQUIRE(drop);
    CHECK(drop->mod == std::size_t{0});
    CHECK(drop->width == 64);
    REQUIRE(assets.picture(0, "hud/new_ui/useicon"));
    CHECK_FALSE(assets.picture(0, "hud/no_such_picture"));

    vfs::ModSettings settings(files);
    ui.set_settings(settings);
    ui.show("openbl.spoils_of_the_hunt", "count", values({{"kills", "2"}, {"needed", "5"}}));
    for (const auto& [w, h] : kScreens) {
        CAPTURE(w);
        double now = 0;
        const auto f = settled(ui, assets, w, h, now);
        REQUIRE(f.placed.size() == 1);
        CHECK(f.complaints.empty());
        const InterfaceRect& at = f.placed[0].at;
        CHECK(at.x + at.w <= w);
        CHECK(at.w / h < 0.35f);
        CHECK(at.h / h == doctest::Approx(42.0f / 768).epsilon(0.12)); // As large a part of each.
        CHECK(std::any_of(f.draws.begin(), f.draws.end(), [](const InterfaceDraw& d) { return d.text == "The hunt: 2 of 5"; }));
    }
    CHECK(modding::check_mod(*dir, {}, mod.string()).empty());
}

TEST_CASE("Mod interface integration: the example counts a kill on the screen, and a loaded game shows it again") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem files(*dir, {(std::filesystem::path(OPENBL_EXAMPLES_DIR) / "spoils_of_the_hunt").string()});
    std::string out;
    const game::SessionOptions options{"Tremere", false, [&](std::string_view t) { out += t; }, {}};
    game::InterfaceAssets assets(files);
    double now = 0;
    const auto shown = [&](game::Session& s) {
        std::string line;
        for (const InterfaceDraw& d : settled(s.mod_interface(), assets, 1280, 720, now).draws) {
            line = d.kind == InterfaceDraw::Kind::Text ? d.text : line;
        }
        return line;
    };
    std::string save;
    {
        game::Session s(files, options);
        s.start("sm_diner_1");
        s.advance(0.05);
        CHECK(shown(s) == "The hunt: 0 of 5");
        sim::World& w = s.world();
        w.hurt_npc(w.find("Doris").front(), 1.0e6f, 2, w.player()->id(), {.certain = true});
        s.advance(0.05);
        CHECK(shown(s) == "The hunt: 1 of 5");
        save = s.save_game({0, 0});
        // Turned off in the options: gone, and back when it is on again.
        vfs::ModSettings settings = s.mod_settings();
        settings.set("openbl.spoils_of_the_hunt", "count", "0");
        s.set_mod_settings(settings);
        s.advance(0.05);
        CHECK(shown(s).empty());
        s.start("sm_diner_1");
        s.advance(0.05);
        CHECK(shown(s).empty());
    }
    game::Session s(files, options);
    s.load_game(save);
    s.advance(0.05);
    CHECK(shown(s) == "The hunt: 1 of 5");
    CHECK_MESSAGE(out.find("Python error") == std::string::npos, out);
}

namespace {

// A window as the program has it: laid out, and pointed at in its last frame.
struct Shown {
    ModInterface& ui;
    game::InterfaceAssets& assets;
    float w = 1280, h = 720;
    double now = 100;

    ModInterface::Frame frame() { return ui.window_frame(assets, w, h, now += 1); }
    // What is pressed as `press`; the `nth` of them.
    ModInterface::Hit hit(std::string_view press, std::size_t nth = 0) {
        for (const auto& hit : frame().hits) {
            if (hit.press == press && nth-- == 0) {
                return hit;
            }
        }
        FAIL("nothing is pressed as ", press);
        return {};
    }
    void click(const ModInterface::Hit& at, float along = 0.5f) {
        const float x = at.seen.x + at.seen.w * along, y = at.seen.y + at.seen.h / 2;
        ui.point(x, y, true, true, 0);
        frame();
        ui.point(x, y, false, false, 0);
    }
    bool says(std::string_view text) {
        const auto f = frame();
        return std::any_of(f.draws.begin(), f.draws.end(), [&](const InterfaceDraw& d) { return d.text == text; });
    }
};

std::string told(ModInterface& ui) {
    std::string out;
    for (const auto& t : ui.take_told()) {
        using Kind = ModInterface::Told::Kind;
        out += (out.empty() ? "" : " ") + (t.kind == Kind::Opened ? "+" + t.window : t.kind == Kind::Closed ? "-" + t.window : t.button + "=" + t.value);
    }
    return out;
}

bool within(const InterfaceRect& in, const InterfaceRect& of) {
    return in.x >= of.x - 1 && in.y >= of.y - 1 && in.x + in.w <= of.x + of.w + 1 && in.y + in.h <= of.y + of.h + 1;
}

} // namespace

TEST_CASE("Mod windows: what is wrong in the file is said") {
    const Install in("hud { key j Button { press a } Column { Tick { } } }\n"
                     "good { window 1 key j pauses 0 dim \"0 0 0 0\" Button { text Hi press a } Slider { from 1 to 5 } }\n"
                     "bad { window 1 show 1 stays 3 place \"below good\" Button { text Nothing } Scroll { layout pile } Slider { Text { } } }\n"
                     "beside { place \"below good\" }\n");
    const auto files = in.files();
    std::vector<vfs::ModFileProblem> problems;
    ModInterface ui(files, &problems);
    std::string all;
    for (const auto& p : problems) {
        all += p.message + "\n";
    }
    CAPTURE(all);
    CHECK_MESSAGE(problems.size() == 10, all);
    for (const char* part : {"\"key\" is for windows", "work in windows only", "\"bad\" has no key \"show\"", "\"bad\" has no key \"stays\"",
                             "a window is at a corner", "a Button does nothing", "\"layout\" is \"pile\"", "a Slider holds no other boxes",
                             "there is no element good it could be beside"}) {
        CHECK_MESSAGE(all.find(part) != std::string::npos, part);
    }
    CHECK(ui.elements()[1].window);
    CHECK_FALSE(ui.elements()[1].pauses);
    CHECK(ui.elements()[1].place == ModInterface::Place::Middle);
}

TEST_CASE("Mod windows: one fits every screen, its list scrolls, and what is out of sight is not pressed") {
    std::string rows;
    for (int i = 0; i < 40; ++i) {
        rows += "\"" + std::to_string(i) + "\" { id " + std::to_string(i) + " } ";
    }
    const Install in("shop { window 1 width 60% min_width 300 padding 20 gap 10 Text { text Shop size 30 }\n"
                     " Scroll { width fill Column { width fill items goods Row { width fill Text { text \"Thing {id}\" width fill }\n"
                     "  Button { text Buy press buy value \"{id}\" } } } }\n"
                     " Row { width fill Space { width fill } Button { text Close closes 1 press done } }\n"
                     " Values { goods { " + rows + "} } }\n"
                     "tall { window 1 Column { items goods Text { text \"Line {id}\" size 40 } } Button { text Ok closes 1 press ok }\n"
                     " Values { goods { " + rows + "} } }\n");
    const auto files = in.files();
    ModInterface ui(files);
    Plain assets(files);
    ui.allow_window(true);
    for (const auto& [w, h] : kScreens) {
        CAPTURE(w);
        Shown s{ui, assets, w, h};
        ui.hide("a", "tall");
        ui.show("a", "shop", {});
        auto f = s.frame();
        CHECK(f.complaints.empty());
        REQUIRE(f.placed.size() == 1);
        const InterfaceRect at = f.placed[0].at;
        CHECK(within(at, {0, 0, w, h}));
        CHECK(at.x + at.w / 2 == doctest::Approx(w / 2).epsilon(0.01)); // In the middle.
        CHECK(at.h > 0.85f * h);                                         // As much of the list as there is room for.
        REQUIRE(f.scrollers.size() == 1);
        const auto list = f.scrollers[0];
        CHECK(list.most > 0);
        std::size_t seen = 0;
        for (const auto& hit : f.hits) {
            seen += hit.press == "buy" && hit.seen.h > 0;
            CHECK((hit.seen.h <= 0 || within(hit.seen, at)));
        }
        CHECK(seen > 2);
        CHECK(seen < 40);
        for (const auto& d : f.draws) { // Cut off at the list's edge, or outside of it.
            CHECK((d.kind != InterfaceDraw::Kind::Text || !d.text.starts_with("Thing") || (d.clip && within(*d.clip, at))));
        }
        // The wheel: down to the last.
        for (int i = 0; i < 200; ++i) {
            ui.point(list.at.x + 5, list.at.y + 5, false, false, -1);
            s.frame();
        }
        f = s.frame();
        CHECK(f.scrollers[0].offset == doctest::Approx(f.scrollers[0].most).epsilon(0.01));
        ui.take_told();
        s.click(s.hit("buy", 39));
        CHECK(told(ui) == "buy=39");
        CHECK(s.says("Thing 39"));

        // Without a Scroll all of it does, and the check says so.
        ui.show("a", "tall", {});
        f = s.frame();
        REQUIRE(f.placed.size() == 1);
        CHECK(within(f.placed[0].at, {0, 0, w, h}));
        REQUIRE(f.complaints.size() == 1);
        CHECK(f.complaints[0].message.find("put what may be long in a Scroll") != std::string::npos);
        CHECK(s.hit("ok").seen.h <= 0);
        ui.step(ModInterface::Step::Next); // The keyboard has it in sight.
        CHECK(s.hit("ok").seen.h > 0);
        ui.step(ModInterface::Step::Press);
        CHECK_FALSE(ui.window_up());
        ui.take_told();
    }
    const auto all = std::array<std::size_t, 2>{0, 1};
    CHECK(ui.try_out(assets, 1280, 720, all).complaints.size() == 1);
}

TEST_CASE("Mod windows: buttons, ticks and sliders tell the script, and change their own values") {
    const Install in("w { window 1 width 400 gap 10 Text { text \"{sound} {level} {name}\" }\n"
                     " Button { text Plain press plain value 007 }\n"
                     " Button { text Off press off enabled \"{level} > 5\" }\n"
                     " Tick { text Sound press sound value \"{sound}\" }\n"
                     " Slider { press level value \"{level}\" from 0 to 10 step 2 }\n"
                     " Slider { press fixed value 3 from 0 to 10 }\n"
                     " Column { items them Tick { text \"{who}\" press \"with_{who}\" value \"{on}\" } }\n"
                     " Button { text Close press bye closes 1 }\n"
                     " Values { sound 0 level 4 name x them { 1 { who ann on 1 } 2 { who bob on 0 } } } }");
    const auto files = in.files();
    ModInterface ui(files);
    Plain assets(files);
    Shown s{ui, assets};
    ui.show("a", "w", {});
    CHECK_FALSE(ui.window_up()); // Something else is over the game: it waits.
    CHECK(told(ui).empty());
    CHECK(s.frame().draws.empty());
    ui.allow_window(true);
    CHECK(ui.window_up());
    CHECK(ui.window_pauses());
    CHECK(told(ui) == "+w");

    s.click(s.hit("plain"));
    CHECK(told(ui) == "plain=007");
    for (const auto& h : s.frame().hits) {
        CHECK(h.press != "off");
    }
    s.click(s.hit("sound"));
    CHECK(told(ui) == "sound=1");
    CHECK(s.says("1 4 x"));
    s.click(s.hit("sound"));
    CHECK(told(ui) == "sound=0");
    s.click(s.hit("with_bob"));
    CHECK(told(ui) == "with_bob=1");
    CHECK(s.hit("with_bob").value == "1");
    CHECK(s.hit("with_ann").value == "1");

    // Dragged beyond its end, in steps; each new value once.
    const auto slider = s.hit("level");
    const float y = slider.at.y + slider.at.h / 2;
    ui.point(slider.at.x + slider.at.w * 0.41f, y, true, true, 0);
    CHECK(told(ui).empty()); // It is at 4 already.
    s.frame();
    ui.point(slider.at.x + slider.at.w * 0.62f, y, true, false, 0);
    s.frame();
    ui.point(slider.at.x + slider.at.w * 0.63f, y + 200, true, false, 0);
    s.frame();
    ui.point(slider.at.x + slider.at.w * 5, y, true, false, 0);
    s.frame();
    ui.point(slider.at.x, y, false, false, 0);
    CHECK(told(ui) == "level=6 level=10");
    CHECK(s.says("0 10 x"));
    s.click(s.hit("off")); // The level lets it now.
    CHECK(told(ui) == "off=");
    s.click(s.hit("fixed"), 0.8f);
    CHECK(told(ui) == "fixed=8");
    CHECK(s.hit("fixed").value == "3"); // Not its own to change.

    // Shown again it stays as it is; a menu over it, and it is back after.
    ui.show("a", "w", values({{"name", "y"}}));
    CHECK(told(ui).empty());
    CHECK(s.says("0 10 y"));
    ui.allow_window(false);
    CHECK_FALSE(ui.window_up());
    ui.allow_window(true);
    CHECK(told(ui).empty());
    s.click(s.hit("bye"));
    CHECK(told(ui) == "bye= -w");
    CHECK_FALSE(ui.window_up());
    CHECK(s.frame().draws.empty());
    CHECK(ui.frame(assets, 1280, 720, 1).draws.empty()); // Never among the HUD's.
}

TEST_CASE("Mod windows: the keyboard, keys that open them, and one at a time") {
    Install in("a { window 1 key \"{$key}\" Row { Button { text 1 press r1 } Button { text 2 press r2 } }\n"
               " Row { Button { text 3 press r3 } Button { text 4 press r4 } } Slider { press s value \"{v}\" from 0 to 1 step 0.25 }\n"
               " Values { v 0 } }\n"
               "b { window 1 key F6 pauses 0 Text { text b } }");
    write(in.tmp.path() / "a/openbl/settings.txt", "Settings { key { type key default j } nokey { type key } odd { type key default \"a b\" } }");
    const auto files = in.files();
    std::vector<vfs::ModFileProblem> problems;
    vfs::ModSettings settings(files, &problems);
    CHECK(problems.size() == 2);
    ModInterface ui(files);
    ui.set_settings(settings);
    Plain assets(files);
    Shown s{ui, assets};
    using Step = ModInterface::Step;
    const auto key = [&](std::vector<std::string> names) { return ui.window_key(names); };
    CHECK_FALSE(key({"J"})); // Not over a menu.
    ui.allow_window(true);
    CHECK_FALSE(key({"K"}));
    CHECK(key({"J"}));
    CHECK(told(ui) == "+a");
    const auto press = [&](std::initializer_list<Step> steps) {
        for (const Step step : steps) {
            s.frame();
            ui.step(step);
        }
        return told(ui);
    };
    CHECK(press({Step::Press}).empty()); // On nothing yet.
    CHECK(press({Step::Down, Step::Press}) == "r1=");
    CHECK(press({Step::Right, Step::Press}) == "r2=");
    CHECK(press({Step::Down, Step::Press}) == "r4=");
    CHECK(press({Step::Left, Step::Press}) == "r3=");
    CHECK(press({Step::Up, Step::Press}) == "r1=");
    CHECK(press({Step::Previous, Step::Right, Step::Right, Step::Left}) == "s=0.25 s=0.5 s=0.25");
    CHECK(press({Step::Next, Step::Press}) == "r1="); // Round to the first.
    CHECK_FALSE(key({"F6"})); // Its own key alone, while it is up.
    ui.show("a", "b", {});
    CHECK(told(ui) == "-a +b");
    CHECK_FALSE(ui.window_pauses());
    CHECK(key({"F6"}));
    CHECK(told(ui) == "-b");
    settings.set("a", "key", "MOUSE3");
    CHECK(settings.find("a", "key")->shown("u") == "U");
    ui.set_settings(settings);
    CHECK_FALSE(key({"J"}));
    CHECK(key({"x", "mouse3"}));
    CHECK(told(ui) == "+a");
    ui.reset(); // Another game.
    CHECK_FALSE(ui.window_up());
    CHECK(told(ui).empty());
}

TEST_CASE("Mod windows integration: a script fills its window and hears of its buttons while the game waits") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const std::string id = "openbl.spoils_of_the_hunt";
    const vfs::GameFileSystem files(*dir, {(std::filesystem::path(OPENBL_EXAMPLES_DIR) / "spoils_of_the_hunt").string()});
    std::string out;
    const game::SessionOptions options{"Tremere", false, [&](std::string_view t) { out += t; }, {}};
    game::InterfaceAssets assets(files);
    game::Session s(files, options);
    s.start("sm_diner_1");
    s.advance(0.05);
    ModInterface& ui = s.mod_interface();
    Shown window{ui, assets};
    const std::vector<std::string> o{"O"};
    ui.allow_window(true);
    REQUIRE(ui.window_key(o));
    s.deliver_mod_windows(); // No step of the game between.
    CHECK(window.says("Nobody yet."));
    for (const auto& h : window.frame().hits) {
        CHECK(h.press != "forget"); // Nothing to forget.
    }
    REQUIRE(ui.window_key(o));
    sim::World& w = s.world();
    w.hurt_npc(w.find("Doris").front(), 1.0e6f, sim::damage_bits::Bullet, w.player()->id(), {.certain = true});
    s.advance(0.05);
    s.deliver_mod_windows();
    REQUIRE(ui.window_key(o));
    s.deliver_mod_windows();
    CHECK(window.says("1 dead"));
    CHECK(window.says("A mortal"));
    CHECK(window.says("shot"));
    window.click(window.hit("forget"));
    s.deliver_mod_windows();
    CHECK(window.says("Nobody yet."));
    CHECK(window.says("1 dead"));
    ui.close_window();
    s.deliver_mod_windows();
    CAPTURE(out);
    CHECK(out.find("rror") == std::string::npos);
}

TEST_CASE("Mod HUD: a mod moves, resizes, tints and hides the game's own parts, and two mods go together") {
    Install in("game { health { scale 0.5 colour \"255 0 0 128\" } blood { hide \"{$plain}\" } crosshair { scale 2 move \"3 3\" }\n"
               " messages { place \"bottom right\" margin 20 } use { move \"0 -100\" if low } weapon { move \"10 0\" }\n"
               " visage { wider_than 2 hide 1 } nonsense { } Pictures { \"materials\\HUD/Frame.vmt\" frame.png other thing } Values { low 0 } }");
    write(in.tmp.path() / "a/openbl/settings.txt", "Settings { plain { type switch default 0 } }");
    in.add("b", "game { health { scale 0.8 } blood { colour \"0 255 0\" } Pictures { hud/frame b.png } }");
    const auto files = in.files();
    std::vector<vfs::ModFileProblem> problems;
    ModInterface ui(files, &problems);
    CHECK(problems.size() == 3); // The crosshair's move, a part there is not, and a picture that is none.
    vfs::ModSettings settings(files);
    ui.set_settings(settings);
    for (const auto& [w, h] : kScreens) {
        CAPTURE(w);
        const float unit = h / 768;
        const auto& hud = ui.hud(w, h);
        const auto at = [&](const char* part) { return hud.find(part)->second; };
        // The last mod's size, the other's colour: from its foot, at the left edge.
        CHECK(at("health").scale == doctest::Approx(0.8f));
        CHECK(at("health").colour.a == doctest::Approx(128.0f / 255));
        CHECK(at("health").at.x == doctest::Approx(0));
        CHECK(at("health").at.y + at("health").at.h == doctest::Approx(h).epsilon(0.002));
        CHECK_FALSE(at("health").moved);
        CHECK_FALSE(at("blood").hidden);
        CHECK(at("blood").colour.g == 1);
        CHECK(at("crosshair").at.x + at("crosshair").at.w / 2 == doctest::Approx(w / 2).epsilon(0.002));
        CHECK_FALSE(at("crosshair").moved);
        CHECK(at("messages").at.x + at("messages").at.w == doctest::Approx(w - 20 * unit).epsilon(0.002));
        CHECK(at("messages").at.y + at("messages").at.h == doctest::Approx(h - 20 * unit).epsilon(0.002));
        CHECK_FALSE(hud.contains("use"));
        CHECK(hud.contains("visage") == (w / h > 2));
        // The weapon goes with the bar it is in.
        CHECK(at("weapon").at.x == doctest::Approx((14 * 0.8f) * unit).epsilon(0.1));
    }
    // The script and the settings.
    ui.show("a", "game", values({{"low", "1"}}));
    CHECK(ui.hud(1024, 768).find("use")->second.dy == doctest::Approx(-100));
    settings.set("a", "plain", "1");
    ui.set_settings(settings);
    CHECK(ui.hud(1024, 768).find("blood")->second.hidden);
    ui.hide("a", "game");
    CHECK_FALSE(ui.hud(1024, 768).contains("use"));
    CHECK(ui.hud(1024, 768).find("health")->second.colour.a == 1);
    ui.reset();
    CHECK(ui.hud(1024, 768).find("health")->second.colour.a < 1);

    REQUIRE(ui.swaps().size() == 2);
    CHECK(ui.swaps()[0].material == "hud/frame");
    const auto clashes = ui.clashes();
    REQUIRE(clashes.size() == 2);
    CHECK(clashes[0].what == "the HUD's health, scale");
    CHECK(clashes[0].winner == 1);
    CHECK(clashes[1].what == "hud/frame");
    CHECK(ui.names("a") == std::vector<std::string>{"game"});
    CHECK(ui.names("b") == std::vector<std::string>{"game"});
}

TEST_CASE("Mod HUD: other elements take the room a bar has left, and keep clear of where it went") {
    const std::string mark = "mark { place left show 1 width 100 Text { text x } }";
    const Install plain(mark), hidden(mark + " game { health { hide 1 } }"), smaller(mark + " game { health { scale 0.5 } }"),
        moved(mark + " game { health { place left margin 0 scale 0.5 } }");
    const auto x_of = [&](const Install& in, float w, float h) {
        const auto files = in.files();
        ModInterface ui(files);
        Plain assets(files);
        double now = 0;
        const auto f = settled(ui, assets, w, h, now);
        REQUIRE(f.placed.size() == 1);
        return f.placed[0].at;
    };
    for (const auto& [w, h] : kScreens) {
        CAPTURE(w);
        const float unit = h / 768;
        CHECK(x_of(plain, w, h).x == doctest::Approx((88 + 16) * unit).epsilon(0.05));
        CHECK(x_of(hidden, w, h).x == doctest::Approx(16 * unit).epsilon(0.05));
        CHECK(x_of(smaller, w, h).x == doctest::Approx((44 + 16) * unit).epsilon(0.05));
        const auto files = moved.files();
        const InterfaceRect bar = ModInterface(files).hud(w, h).find("health")->second.at;
        CHECK_FALSE(overlap(x_of(moved, w, h), bar));
    }
}
