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
        write(dir / "openbl_mod.txt", "Mod { id " + id + " format 1.10 }");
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
