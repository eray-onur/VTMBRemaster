#include "openbl/formats/dlg.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/kv_patch.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

using namespace openbl;
using namespace openbl::test;
using formats::KvPatchedText;

namespace {

const std::string kQuests = "// Quests\n"
                            "\"Quest\"\n{\n"
                            "\t\"Title\"\t\"Courier\" // First\n"
                            "\t\"XP\"\t1\n"
                            "\t\"State\"\n\t{\n\t\t\"ID\" \"1\"\n\t\t\"Text\" \"Go\"\n\t}\n"
                            "\t\"State\"\n\t{\n\t\t\"ID\" \"2\"\n\t\t\"Text\" \"Went\"\n\t}\n"
                            "}\n"
                            "\"Quest\"\n{\n\t\"Title\" \"Other\"\n\t\"Item\" \"a\"\n\t\"Item\" \"b\"\n}\n";

std::string patched(const std::string& patch) {
    KvPatchedText t(kQuests);
    t.apply(patch, 0);
    for (const auto& p : t.problems()) {
        MESSAGE(p.message);
    }
    CHECK(t.problems().empty());
    return t.text();
}

std::string replaced(std::string from, const std::string& to) {
    std::string s = kQuests;
    const auto at = s.find(from);
    REQUIRE(at != std::string::npos);
    return s.replace(at, from.size(), to);
}

std::string problem(const std::string& patch) {
    KvPatchedText t(kQuests);
    t.apply(patch, 0);
    CHECK(t.text() == kQuests);
    return t.problems().size() == 1 ? t.problems()[0].message : "";
}

bool has(const std::string& s, std::string_view part) { return s.find(part) != std::string::npos; }

} // namespace

TEST_CASE("Table patches: only what is named changes") {
    CHECK(patched("Quest[Title=courier] { XP 5 }") == replaced("\t1\n", "\t\"5\"\n"));
    CHECK(patched("Quest[Title=Courier] { State[ID=2] { Text \"Say \\\"no\\\"\" } }") ==
          replaced("\"Went\"", "\"Say \\\"no\\\"\""));
    CHECK(patched("Quest[Title=Courier] { State[#1] { Text x } }") == replaced("\"Go\"", "\"x\""));
    CHECK(patched("Quest[State/ID=1] { XP 2 }") == replaced("\t1\n", "\t\"2\"\n"));
    CHECK(patched("Quest[Title=Courier] { -XP \"\" }") == replaced("\t\"XP\"\t1\n", ""));
    CHECK(patched("Quest[Title=Courier] { New 1 }") ==
          replaced("\"Went\"\n\t}\n", "\"Went\"\n\t}\n\t\"New\"\t\"1\"\n"));
    CHECK(patched("Quest[Title=Other] { Item[=b] c }") == replaced("\"b\"", "\"c\""));
    CHECK(patched("Quest[Title=Other] { +Item c }") == replaced("\"b\"\n", "\"b\"\n\t\"Item\"\t\"c\"\n"));
    CHECK(patched("Quest[Title=Other] { -Item[*] \"\" }") == replaced("\t\"Item\" \"a\"\n\t\"Item\" \"b\"\n", ""));
    CHECK(patched("Quest[Title=Courier] { =State[ID=1] { ID 9 } }") ==
          replaced("\n\t\t\"ID\" \"1\"\n\t\t\"Text\" \"Go\"\n\t}", "\n\t\t\"ID\"\t\"9\"\n\t}"));
    CHECK(patched("+Quest { Title New State { ID 1 } }") ==
          kQuests + "\"Quest\"\n{\n\t\"Title\"\t\"New\"\n\t\"State\"\n\t{\n\t\t\"ID\"\t\"1\"\n\t}\n}\n");
}

TEST_CASE("Table patches: what cannot be done is said") {
    CHECK(has(problem("Quest { XP 5 }"), "there are 2"));
    CHECK(has(problem("Quest[Title=Nope] { XP 5 }"), "not found"));
    CHECK(has(problem("Quest[Title=Courier] { State[ID=1] x }"), "block"));
    CHECK(has(problem("Quest[Title=Courier] { \"XP[\" 5 }"), "not a key"));
    CHECK(has(problem("+Quest { -XP 5 }"), "plain keys"));
    CHECK(has(problem("Quest[Title=Courier] { XP 5"), "not closed"));
    // A block the table leaves open is closed first.
    KvPatchedText open("A\n{\n\tB\n\t{\n\t\tx 1 // end");
    open.apply("A { y 2 }", 0);
    const auto closed = formats::parse_keyvalues(open.text());
    CHECK(closed.diagnostics.empty());
    REQUIRE(closed.roots.size() == 1);
    CHECK(closed.roots[0].find("y"));
    CHECK(closed.roots[0].find("B")->children.size() == 1);
    // The rest of the patch still counts.
    KvPatchedText t(kQuests);
    t.apply("Quest[Title=Nope] { XP 5 }\nQuest[Title=Courier] { XP 5 }", 0);
    CHECK(t.problems().size() == 1);
    CHECK(t.text() == replaced("\t1\n", "\t\"5\"\n"));
}

TEST_CASE("Table patches: several owners") {
    KvPatchedText t(kQuests);
    t.apply("Quest[Title=Courier] { XP 5 New 1 State[ID=2] { Text a } }", 0);
    t.apply("Quest[Title=Courier] { State[ID=1] { Text longer } State[ID=2] { Text a } }", 1);
    CHECK(t.overrides().empty()); // Other entries, and one alike.
    t.apply("Quest[Title=Courier] { XP 6 New 2 -State[ID=1] \"\" }", 2);
    CHECK(t.problems().empty());
    REQUIRE(t.overrides().size() == 3);
    for (const auto& o : t.overrides()) {
        CHECK(o.owner == 2);
        CHECK(o.loser == (has(o.entry, "State") ? 1 : 0));
    }
    const auto doc = formats::parse_keyvalues(t.text());
    CHECK(doc.roots[0].find("XP")->value == "6");
    CHECK(doc.roots[0].find("New")->value == "2");
    CHECK(doc.roots[0].find("State")->find("Text")->value == "a");
}

TEST_CASE("Table patches: read through the file system") {
    TempDir tmp;
    const auto root = tmp.path();
    write_raw(root / "Vampire" / "vdata" / "q.txt", bytes(kQuests));
    formats::write_vpk(root / "Vampire" / "pack000.vpk", {});
    write_raw(root / "a" / "patches" / "vdata" / "q.txt", bytes("Quest[Title=Courier] { XP 5 }"));
    write_raw(root / "b" / "patches" / "vdata" / "Q.txt", bytes("Quest[Title=Courier] { XP 6 }"));
    write_raw(root / "b" / "patches" / "vdata" / "none.txt", bytes("A 1"));
    write_raw(root / "b" / "patches" / "scripts" / "x.txt", bytes("A 1"));
    write_raw(root / "whole" / "vdata" / "q.txt", bytes("Quest { Title Courier XP 1 }"));
    const auto xp = [](const vfs::GameFileSystem& fs) {
        const auto data = fs.read("VDATA\\q.txt");
        REQUIRE(data);
        return formats::parse_keyvalues({reinterpret_cast<const char*>(data->data()), data->size()})
            .roots.at(0).find("XP")->value;
    };
    CHECK(xp(vfs::GameFileSystem(root)) == "1");
    const vfs::GameFileSystem ab(root, {(root / "a").string(), (root / "b").string()});
    CHECK(xp(ab) == "6");
    CHECK(ab.patched_files() == std::vector<std::string>{"vdata/q.txt"});
    CHECK(ab.patch_problems().size() == 2);
    REQUIRE(ab.patch_conflicts().size() == 1);
    CHECK(ab.patch_conflicts()[0].winner == 1);
    CHECK(ab.patch_conflicts()[0].loser == 0);
    CHECK_FALSE(ab.exists("patches/vdata/q.txt"));
    // A whole file goes over the patches below it and under those above.
    const vfs::GameFileSystem mixed(root, {(root / "a").string(), (root / "whole").string(), (root / "b").string()});
    CHECK(xp(mixed) == "6");
    REQUIRE(mixed.patch_conflicts().size() == 1);
    CHECK(mixed.patch_conflicts()[0].winner == 1);
    CHECK(mixed.patch_conflicts()[0].entry.empty());
}

TEST_CASE("Dialogue patches: single fields and new lines") {
    const std::string dlg = "{ 1 }{ Hi }{ Hi }{ # }{ }{ }{ }{ }{ }{ }{ }{ }{ }\r\n"
                            "{ 2 }{ Bye. }{ Bye. }{ 0 }{ G.X == 0 }{ G.Y = 1 }{ }{ }{ }{ }{ }{ }{ }";
    formats::DlgPatchedText text(dlg);
    text.apply("{2}{}{}{}{G.X == 1}\n{3}{More}{More}{1}\n", 0);
    text.apply("{2}{}{}{}{G.X == 2}{-}\n{x}{a}\n{2}{b}\n", 1);
    const auto out = formats::parse_dlg(text.text());
    CHECK(out.diagnostics.empty());
    REQUIRE(out.lines.size() == 3);
    CHECK(text.text().starts_with(dlg.substr(0, dlg.find('\n'))));
    CHECK(out.lines[1].male_text == "Bye.");
    CHECK(out.lines[1].next == "0");
    CHECK(out.lines[1].condition == "G.X == 2");
    CHECK(out.lines[1].action.empty());
    CHECK(out.lines[2].male_text == "More");
    CHECK(out.lines[2].next == "1");
    REQUIRE(text.overrides().size() == 1);
    CHECK(text.overrides()[0].entry == "line 2, condition");
    CHECK(text.overrides()[0].loser == 0);
    CHECK(text.problems().size() == 2); // No number; twice.
}

TEST_CASE("Script and dialogue patches: read through the file system") {
    TempDir tmp;
    const auto root = tmp.path();
    write_raw(root / "Vampire" / "python" / "x" / "x.py", bytes("def a():\n    return 1")); // No line end.
    write_raw(root / "Vampire" / "dlg" / "d.dlg", bytes("{1}{Hi}{Hi}{0}{}{}{}{}{}{}{}{}{}"));
    formats::write_vpk(root / "Vampire" / "pack000.vpk", {});
    write_raw(root / "a" / "patches" / "python" / "x" / "x.py", bytes("def a():\n    return 2\n"));
    write_raw(root / "a" / "patches" / "dlg" / "d.dlg", bytes("{1}{Hello}"));
    write_raw(root / "a" / "patches" / "python" / "none.py", bytes("a = 1\n"));
    const vfs::GameFileSystem fs(root, {(root / "a").string()});
    const auto read = [&](const char* path) {
        const auto data = fs.read(path);
        REQUIRE(data);
        return std::string(reinterpret_cast<const char*>(data->data()), data->size());
    };
    CHECK(fs.played_folder() == "a");
    // An add-on (it has a manifest) over a mod made for the original does not
    // take its place as the folder played, nor hide its settings.
    write_raw(root / "a" / "cfg" / "config.cfg", bytes("a 1\n"));
    write_raw(root / "b" / "openbl_mod.txt", bytes("Mod { id b }"));
    write_raw(root / "b" / "python" / "b.py", bytes("b = 1\n"));
    const vfs::GameFileSystem both(root, {(root / "a").string(), (root / "b").string()});
    CHECK(both.played_folder() == "a");
    CHECK(both.exists("cfg/config.cfg"));
    CHECK(both.exists("python/b.py"));
    CHECK(vfs::GameFileSystem(root, {(root / "b").string()}).played_folder() == "b");
    CHECK(read("python/x/x.py") == "def a():\n    return 1\ndef a():\n    return 2\n");
    CHECK(formats::parse_dlg(read("dlg/d.dlg")).lines.at(0).male_text == "Hello");
    CHECK(fs.patched_files() == std::vector<std::string>{"dlg/d.dlg", "python/x/x.py"});
    REQUIRE(fs.patch_problems().size() == 1);
    CHECK(fs.patch_problems()[0].path == "python/none.py");
}

namespace {

// Each value's span reads back as the value.
std::size_t check_spans(const std::string& text, const std::vector<formats::KvNode>& nodes) {
    std::size_t bad = 0;
    for (const auto& n : nodes) {
        if (n.is_block) {
            bad += n.body_begin > n.body_end || n.body_end > n.end || n.end > text.size();
            bad += check_spans(text, n.children);
        } else if (n.body_begin != n.body_end) {
            const auto one = formats::parse_keyvalues("k " + text.substr(n.body_begin, n.body_end - n.body_begin),
                                                      {.escaped_quotes = true});
            // A string that lost its closing quote is read without the space after it.
            std::string value = one.roots.empty() ? "?" : one.roots[0].value;
            if (!one.diagnostics.empty()) {
                value.erase(value.find_last_not_of(" \t\r\n") + 1);
            }
            bad += value != n.value;
        }
    }
    return bad;
}

bool alike(const std::vector<formats::KvNode>& a, const std::vector<formats::KvNode>& b, std::size_t count) {
    if (a.size() < count || b.size() < count) {
        return false;
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (a[i].key != b[i].key || a[i].value != b[i].value || a[i].children.size() != b[i].children.size() ||
            !alike(a[i].children, b[i].children, a[i].children.size())) {
            return false;
        }
    }
    return true;
}

} // namespace

TEST_CASE("Table patches: the shipped tables") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    std::size_t files = 0;
    for (const std::string& path : fs.list_files()) {
        if (!path.starts_with("vdata/") || !path.ends_with(".txt") || path == "vdata/system/experience_table.txt") {
            continue;
        }
        CAPTURE(path);
        const auto data = fs.read(path);
        REQUIRE(data);
        const std::string text(reinterpret_cast<const char*>(data->data()), data->size());
        const auto before = formats::parse_keyvalues(text, {.escaped_quotes = true});
        CHECK(check_spans(text, before.roots) == 0);
        // Add a value to the first block.
        if (before.roots.empty() || !before.roots[0].is_block) {
            continue;
        }
        ++files;
        KvPatchedText t(text);
        t.apply("\"" + before.roots[0].key + "[#1]\" { openbl_test 1 }", 0);
        CHECK(t.problems().empty());
        for (const bool escaped : {true, false}) {
            CAPTURE(escaped);
            const auto was = formats::parse_keyvalues(text, {.escaped_quotes = escaped});
            const auto now = formats::parse_keyvalues(t.text(), {.escaped_quotes = escaped});
            CHECK(now.diagnostics.size() <= was.diagnostics.size());
            REQUIRE(now.roots.size() == was.roots.size());
            const auto& a = was.roots[0].children;
            const auto& b = now.roots[0].children;
            CHECK(b.size() == a.size() + 1);
            CHECK(alike(a, b, a.size()));
        }
    }
    MESSAGE(files, " tables");
    CHECK(files > 300);
}

TEST_CASE("Table patches: added behind another") {
    CHECK(patched("Quest[Title=Other] { +Item[=a] c }") ==
          replaced("\"a\"\n", "\"a\"\n\t\"Item\"\t\"c\"\n"));
    CHECK(patched("Quest[Title=Other] { +Item[#0] c }") ==
          replaced("\t\"Item\" \"a\"\n", "\t\"Item\"\t\"c\"\n\t\"Item\" \"a\"\n"));
    // Behind the comment of its line.
    CHECK(patched("Quest[Title=Courier] { +Title[#1] Late }") ==
          replaced("// First\n", "// First\n\t\"Title\"\t\"Late\"\n"));
    CHECK(has(problem("+Quest[Title=Nope] { Title x }"), "not found"));
    CHECK(has(problem("Quest[Title=Other] { +Item[*] c }"), "not all"));
    CHECK(has(problem("Quest[Title=Other] { Item[#0] c }"), "not a key"));
    KvPatchedText line("A { x 1 x 2 }");
    line.apply("A { +x[#1] 9 }", 0);
    CHECK(line.problems().empty());
    CHECK_FALSE(formats::keyvalues_difference(line.text(), "A { x 1 x 9 x 2 }"));
}

TEST_CASE("Table patches worked out from a changed table") {
    const auto diff = [](const std::string& to) {
        const formats::KvDiff d = formats::diff_keyvalues(kQuests, to);
        CHECK(d.problem == "");
        return d.patch;
    };
    CHECK(diff(kQuests) == "");
    CHECK(diff("// Another comment\n" + kQuests) == "");
    CHECK(diff(replaced("\t1\n", "\t5\n")) == "\"Quest[Title=Courier]\"\n{\n\t\"XP\"\t\"5\"\n}\n");
    CHECK(diff(replaced("\"Went\"", "\"Say \\\"no\\\"\"")) ==
          "\"Quest[Title=Courier]\"\n{\n\t\"State[ID=2]\"\n\t{\n\t\t\"Text\"\t\"Say \\\"no\\\"\"\n\t}\n}\n");
    CHECK(diff(replaced("\t\"Item\" \"a\"\n", "")) == "\"Quest[Title=Other]\"\n{\n\t\"-Item[=a]\"\t\"\"\n}\n");
    CHECK(diff(replaced("\"a\"\n", "\"a\"\n\t\"Item\" \"c\"\n")) ==
          "\"Quest[Title=Other]\"\n{\n\t\"+Item[=a]\"\t\"c\"\n}\n");
    CHECK(diff(replaced("\"b\"\n", "\"b\"\n\t\"Item\" \"c\"\n\t\"New\" 1\n")) ==
          "\"Quest[Title=Other]\"\n{\n\t\"+Item\"\t\"c\"\n\t\"New\"\t\"1\"\n}\n");
    // A new name of one that else stays, two swapped, a value become a block, all gone.
    CHECK(has(diff(replaced("\"Courier\"", "\"Runner\"")), "\"Title\"\t\"Runner\""));
    diff(replaced("\"Item\" \"a\"\n\t\"Item\" \"b\"", "\"Item\" \"b\"\n\t\"Item\" \"a\""));
    diff(replaced("\"XP\"\t1", "\"XP\" { Low 1 High 2 }"));
    diff("");
    CHECK(formats::diff_keyvalues("A 1", "A 1 \"+B\" 2").problem != "");
}

TEST_CASE("Table patches worked out: every shipped table, changed all over") {
    const auto dir = game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    // Every seventh value another, every eleventh entry gone, every
    // thirteenth there twice.
    struct Change {
        std::size_t at = 0;
        std::string text;
        void write(const std::vector<formats::KvNode>& nodes) {
            for (const formats::KvNode& n : nodes) {
                ++at;
                if (at % 11 == 0) {
                    continue;
                }
                const int times = at % 13 == 0 ? 2 : 1;
                const bool other = at % 7 == 0;
                for (int i = 0; i < times; ++i) {
                    text += quote(n.key);
                    if (n.is_block) {
                        text += " {\n";
                        write(n.children);
                        text += "}\n";
                    } else {
                        text += " " + quote(n.value + (other ? "x" : "")) + "\n";
                    }
                }
            }
        }
        static std::string quote(const std::string& s) {
            std::string out = "\"";
            for (const char c : s) {
                out += c == '"' ? std::string("\\\"") : std::string(1, c);
            }
            return out + "\"";
        }
    };
    const vfs::GameFileSystem fs(*dir);
    std::size_t files = 0;
    for (const std::string& path : fs.list_files()) {
        if (!path.starts_with("vdata/") || !path.ends_with(".txt") || path == "vdata/system/experience_table.txt") {
            continue;
        }
        CAPTURE(path);
        const auto data = fs.read(path);
        REQUIRE(data);
        const std::string text(reinterpret_cast<const char*>(data->data()), data->size());
        Change change;
        change.write(formats::parse_keyvalues(text, {.escaped_quotes = true}).roots);
        const formats::KvDiff d = formats::diff_keyvalues(text, change.text);
        // Two have entries no patch can name ("-", one without a name): said.
        if (path == "vdata/system/credits.txt" || path == "vdata/system/rules.txt") {
            CHECK(has(d.problem, "a patch cannot"));
        } else {
            CHECK(d.problem == "");
        }
        ++files;
    }
    CHECK(files > 50);
}
