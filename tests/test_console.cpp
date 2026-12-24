#include "openbl/game/console.hpp"

#include <doctest/doctest.h>

#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

using openbl::game::Console;

namespace {

std::vector<std::string> texts(const Console& c) {
    std::vector<std::string> out;
    for (const auto& l : c.lines()) {
        out.push_back(l.text);
    }
    return out;
}

} // namespace

TEST_CASE("console splits lines at semicolons outside quotes and at line breaks") {
    CHECK(Console::split("echo a; echo b") == std::vector<std::string>{"echo a", " echo b"});
    CHECK(Console::split("alias x \"echo a; echo b\"\necho c") ==
          std::vector<std::string>{"alias x \"echo a; echo b\"", "echo c"});
    CHECK(Console::split(";;  ;").empty());
    // A quote left open ends at the line break.
    CHECK(Console::split("echo \"a;b\necho c;d").size() == 3);
}

TEST_CASE("console tokenizes on whitespace, quotes and comments") {
    CHECK(Console::tokenize("bind \"w\" \"+forward\"") == Console::Args{"bind", "w", "+forward"});
    CHECK(Console::tokenize("  echo  hello   there // not this") == Console::Args{"echo", "hello", "there"});
    CHECK(Console::tokenize("echo \"a b\"c") == Console::Args{"echo", "a b", "c"});
    CHECK(Console::tokenize("   ").empty());
}

TEST_CASE("console runs commands and cvars without case") {
    Console c;
    std::vector<Console::Args> got;
    c.add_command("Map", "Start a map.", [&](const Console::Args& a) { got.push_back(a); });
    std::string heard;
    c.add_cvar("sv_test", "5", "A test.", [&](const std::string& v) { heard = v; });

    c.execute("MAP sp_tutorial_1; sv_test 7");
    REQUIRE(got.size() == 1);
    CHECK(got[0] == Console::Args{"MAP", "sp_tutorial_1"});
    CHECK(c.cvar("SV_TEST") == "7");
    CHECK(heard == "7");

    // A cvar named alone prints its value as the original does.
    c.execute("sv_test");
    CHECK(texts(c).back() == "\"sv_test\" = \"7\"");
}

TEST_CASE("console cvars kept elsewhere are read and written through their functions") {
    Console c;
    double volume = 0.5;
    c.add_cvar(
        "volume", "Sound volume.", [&] { return std::to_string(volume).substr(0, 3); },
        [&](const std::string& v) { volume = std::stod(v); });
    c.execute("volume 0.8");
    CHECK(volume == doctest::Approx(0.8));
    CHECK(c.cvar("volume") == "0.8");
    c.execute("incrementvar volume 0 1 0.3");
    CHECK(volume == doctest::Approx(0.0)); // Past the top: back to the bottom.
}

TEST_CASE("console sends typed lines nothing takes to the fallback, whole") {
    Console c;
    std::vector<std::string> python;
    c.set_fallback([&](std::string_view t) { python.emplace_back(t); });
    c.execute("   __main__.FindPlayer().SetOrigin((1, 2, 3))");
    c.execute("x = 1; y = 2");
    REQUIRE(python.size() == 3);
    CHECK(python[0] == "__main__.FindPlayer().SetOrigin((1, 2, 3))");
    CHECK(python[1] == "x = 1");
    CHECK(python[2] == "y = 2"); // Its leading blanks gone, as the original skips them.

    // A script's line is not run as Python.
    c.execute("holster", Console::Source::Script);
    CHECK(python.size() == 3);
}

TEST_CASE("console aliases run their commands and guard against loops") {
    Console c;
    int runs = 0;
    c.add_command("bump", "", [&](const Console::Args&) { ++runs; });
    c.execute("alias twice \"bump; bump\"");
    c.execute("twice");
    CHECK(runs == 2);
    // One named as a command stands before it (Cmd_ExecuteString, 0x2002ea18).
    CHECK(!c.aliased("+feed"));
    int feeds = 0;
    c.add_command("+feed", "", [&](const Console::Args&) { ++feeds; });
    c.execute("alias +feed bump");
    CHECK(c.aliased("+FEED"));
    c.execute("+feed");
    CHECK(runs == 3);
    CHECK(feeds == 0);
    c.execute("alias loop loop");
    c.execute("loop"); // Stops, printing why.
    CHECK(texts(c).back().find("nested too deep") != std::string::npos);
}

TEST_CASE("console exec runs a config file") {
    Console c;
    std::map<std::string, std::string> files{{"cfg/autoexec.cfg", "developer 1\necho done // comment"}};
    c.set_reader([&](std::string_view p) -> std::optional<std::string> {
        const auto it = files.find(std::string(p));
        return it == files.end() ? std::nullopt : std::optional(it->second);
    });
    c.execute("exec autoexec");
    CHECK(c.cvar("developer") == "1");
    CHECK(texts(c).back() == "done");
    c.execute("exec user.cfg");
    CHECK(texts(c).back() == "couldn't exec user.cfg");
}

TEST_CASE("console submit echoes the line and keeps a history") {
    Console c;
    c.submit("echo hello there");
    CHECK(texts(c) == std::vector<std::string>{"] echo hello there", "hello there"});
    c.submit("echo a");
    c.submit("echo hello there"); // Typed again: moves to the end.
    CHECK(c.history() == std::vector<std::string>{"echo a", "echo hello there"});
    for (int i = 0; i < 150; ++i) {
        c.remember("line " + std::to_string(i));
    }
    CHECK(c.history().size() == 100);
    CHECK(c.history().front() == "line 50");
}

TEST_CASE("console completes names by prefix, cvars with their values; history for nothing typed") {
    Console c;
    c.add_cvar("cl_bob", "0.01", "");
    c.add_cvar("cl_backspeed", "400", "");
    c.add_command("CL_command", "", [](const Console::Args&) {});
    const auto list = c.completions("cl_b");
    REQUIRE(list.size() == 2);
    CHECK(list[0].shown == "cl_backspeed \"400\"");
    CHECK(list[0].text == "cl_backspeed");
    CHECK(list[1].shown == "cl_bob \"0.01\"");
    CHECK(c.completions("CL_C").at(0).text == "CL_command");
    CHECK(c.completions("zzz").empty());
    c.remember("echo 1");
    c.remember("echo 2");
    const auto history = c.completions("");
    REQUIRE(history.size() == 2);
    CHECK(history[1].text == "echo 2");
}

TEST_CASE("console output keeps partial lines, developer messages only with developer set") {
    Console c;
    c.print("abc");
    c.print("def\nghi\n\n");
    CHECK(texts(c) == std::vector<std::string>{"abcdef", "ghi", ""});
    const auto before = c.revision();
    c.dprint("hidden\n");
    CHECK(texts(c).size() == 3);
    c.execute("developer 1");
    c.dprint("shown\n");
    CHECK(c.lines().back().text == "shown");
    CHECK(c.lines().back().tone == Console::Tone::Developer);
    CHECK(c.revision() > before);
    c.execute("clear");
    CHECK(c.lines().empty());
}

TEST_CASE("console capture copies a stream into the console and passes it on") {
    Console c;
    std::ostringstream out;
    {
        const auto capture = c.capture(out);
        out << "level change to " << "sp_theatre" << "\n";
    }
    out << "after\n";
    CHECK(out.str() == "level change to sp_theatre\nafter\n");
    CHECK(texts(c) == std::vector<std::string>{"level change to sp_theatre"});
}
