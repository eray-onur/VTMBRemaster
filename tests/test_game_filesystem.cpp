#include "openbl/formats/error.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

using namespace openbl;
using namespace openbl::test;
using formats::VpkKind;
using formats::VpkWriteEntry;
using Kind = vfs::GameFileSystem::Source::Kind;

TEST_CASE("GameFileSystem resolution order") {
    TempDir tmp;
    const auto content = tmp.path() / "Vampire";
    std::filesystem::create_directories(content);

    const std::vector<VpkWriteEntry> base = {
        {"vdata/system/strings.txt", bytes("base")},
        {"dlg/isaac.dlg", bytes("base-dlg")},
        {"sound/a.wav", bytes("wav")},
    };
    const std::vector<VpkWriteEntry> patch = {
        {"vdata/system/strings.txt", bytes("patched")},
        {"dlg/isaac.dlg", bytes("patched-dlg")},
    };
    const std::vector<VpkWriteEntry> dirs = {{"maps", {}}, {"python/somewhere", {}}};
    formats::write_vpk(content / "pack000.vpk", base);
    formats::write_vpk(content / "pack002.vpk", patch);
    formats::write_vpk(content / "pack001.vpk", dirs, VpkKind::DirectoryIndex);
    write_raw(content / "DLG" / "Isaac.dlg", bytes("loose-dlg"));

    // Install root resolves to its Vampire/ content directory.
    const vfs::GameFileSystem gfs(tmp.path());
    CHECK(gfs.content_dir() == content);

    CHECK(*gfs.read("sound/a.wav") == bytes("wav"));
    CHECK(*gfs.read("vdata/system/strings.txt") == bytes("patched"));
    CHECK(gfs.source_of("vdata/system/strings.txt")->file.filename() == "pack002.vpk");

    CHECK(*gfs.read("dlg/isaac.dlg") == bytes("loose-dlg"));
    CHECK(gfs.source_of("dlg/isaac.dlg")->kind == Kind::Loose);

    CHECK_FALSE(gfs.exists("missing.txt"));
    CHECK_FALSE(gfs.read("missing.txt").has_value());
    CHECK(gfs.shadowed_count() == 3);

    CHECK(gfs.is_directory("python"));
    CHECK(gfs.is_directory("python/somewhere"));
    CHECK(gfs.is_directory("vdata/system"));
    CHECK_FALSE(gfs.is_directory("sound/a.wav"));

    CHECK(gfs.list_files().size() == 3);
}

TEST_CASE("GameFileSystem integration: real install mounts") {
    auto game = game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    CHECK(gfs.list_files().size() > 60000);
    CHECK(gfs.is_directory("vdata/system"));
    CHECK(gfs.exists("vdata/system/strings.txt"));
    CHECK(gfs.read("vdata/system/strings.txt").has_value());
}

TEST_CASE("GameFileSystem mounts mod folders over the game") {
    TempDir tmp;
    const auto root = tmp.path();
    std::filesystem::create_directories(root / "Vampire");
    const std::vector<VpkWriteEntry> base = {{"scripts/a.txt", bytes("base")}, {"scripts/b.txt", bytes("base b")}};
    formats::write_vpk(root / "Vampire" / "pack000.vpk", base);
    write_raw(root / "Vampire" / "scripts" / "c.txt", bytes("base loose"));
    write_raw(root / "Mod" / "scripts" / "a.txt", bytes("mod"));
    write_raw(root / "Mod" / "scripts" / "c.txt", bytes("mod loose"));
    write_raw(root / "Mod" / "new.txt", bytes("added"));
    write_raw(root / "Mod2" / "new.txt", bytes("added later"));

    const vfs::GameFileSystem gfs(root, {"Mod", "Mod2"});
    REQUIRE(gfs.mod_dirs().size() == 2);
    auto text = [&](std::string_view path) {
        const auto d = gfs.read(path);
        return d ? std::string(reinterpret_cast<const char*>(d->data()), d->size()) : std::string("<missing>");
    };
    CHECK(text("scripts/a.txt") == "mod");
    CHECK(text("scripts/b.txt") == "base b");
    CHECK(text("scripts/c.txt") == "mod loose");
    CHECK(text("new.txt") == "added later");
    CHECK_THROWS_AS(vfs::GameFileSystem(root, {"Missing"}), formats::FormatError);
    // The game's own folder is no mod, and a folder mounts once.
    CHECK(vfs::GameFileSystem(root, {"Vampire"}).mod_dirs().empty());
    CHECK(vfs::GameFileSystem(root, {"Mod", "Mod2", "Mod"}).mod_dirs().size() == 2);
    CHECK(vfs::GameFileSystem(root).played_folder() == "Vampire");
    CHECK(gfs.played_folder() == "Mod2");
}

TEST_CASE("GameFileSystem mounts the packs the original does, in its order") {
    TempDir tmp;
    const auto content = tmp.path() / "Vampire";
    std::filesystem::create_directories(content);
    const auto pack = [&](const char* name) {
        const std::vector<VpkWriteEntry> entries = {{"all.txt", bytes(name)}, {std::string(name) + ".txt", bytes(name)}};
        formats::write_vpk(content / name, entries);
    };
    for (const char* name : {"pack000.vpk", "pack001.vpk", "pack003.vpk", "pack100.vpk", "pack101.vpk", "pack103.vpk",
                             "pack200.vpk", "pack2.vpk", "pack0002.vpk"}) {
        pack(name);
    }
    {
        const vfs::GameFileSystem gfs(tmp.path());
        // 000 and 001, then 100 and 101: those past a gap are not opened.
        CHECK(gfs.archives().size() == 4);
        CHECK(gfs.skipped_packs().size() == 3);
        CHECK_FALSE(gfs.exists("pack003.vpk.txt"));
        CHECK_FALSE(gfs.exists("pack103.vpk.txt"));
        CHECK(gfs.exists("pack100.vpk.txt"));
        // The first range beats the second, the highest number first in each.
        CHECK(*gfs.read("all.txt") == bytes("pack001.vpk"));
    }
    pack("pack002.vpk");
    const vfs::GameFileSystem gfs(tmp.path());
    CHECK(*gfs.read("all.txt") == bytes("pack003.vpk"));
}

TEST_CASE("GameFileSystem: a mod's saves, settings and native code") {
    TempDir tmp;
    const auto root = tmp.path();
    std::filesystem::create_directories(root / "Vampire");
    formats::write_vpk(root / "Vampire" / "pack000.vpk", {});
    for (const char* folder : {"Vampire", "Mod", "Mod2"}) {
        write_raw(root / folder / "cfg" / "config.cfg", bytes(folder));
        write_raw(root / folder / "cfg" / (std::string(folder) + ".cfg"), bytes(folder));
        write_raw(root / folder / "save" / (std::string(folder) + ".sav"), bytes(folder));
    }
    write_raw(root / "Mod" / "dlls" / "vampire.dll", bytes("x"));
    write_raw(root / "Bin" / "loader" / "fix.VTM", bytes("x"));
    write_raw(root / "Bin" / "loader" / "loader.ini", bytes("x"));
    write_raw(root / "Docs" / "Help" / "Readme", bytes("x"));

    const vfs::GameFileSystem vanilla(root);
    CHECK(vanilla.exists("save/vampire.sav"));
    CHECK(*vanilla.read("cfg/config.cfg") == bytes("Vampire"));
    CHECK(vanilla.native_code().empty());

    std::filesystem::remove(root / "Mod2" / "cfg" / "config.cfg");
    const vfs::GameFileSystem gfs(root, {"Mod", "Mod2"});
    CHECK_FALSE(gfs.exists("save/vampire.sav"));
    CHECK_FALSE(gfs.exists("save/mod.sav"));
    CHECK(gfs.exists("save/mod2.sav"));
    CHECK_FALSE(gfs.exists("cfg/config.cfg")); // Not one of the folders below.
    CHECK(gfs.exists("cfg/vampire.cfg"));
    CHECK(gfs.exists("cfg/mod.cfg"));
    REQUIRE(gfs.native_code().size() == 2);
    CHECK(gfs.native_code()[0].filename() == "vampire.dll");
    CHECK(gfs.native_code()[1].filename() == "fix.VTM");

    const auto mods = vfs::GameFileSystem::find_mods(root);
    REQUIRE(mods.size() == 2);
    CHECK(mods[0].name == "Mod");
    CHECK(mods[0].native_code.size() == 1);
    CHECK(mods[1].name == "Mod2");
}
