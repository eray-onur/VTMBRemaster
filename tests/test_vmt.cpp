#include "openbl/formats/error.hpp"
#include "openbl/formats/vmt.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <map>

using namespace openbl;
using namespace openbl::formats;

TEST_CASE("VMT parse") {
    const auto mat = parse_vmt("\"VertexLitGeneric\"\r\n"
                               "{\r\n"
                               "\t\"$baseTexture\" \"models\\Scenery\\misc\\fwheel\\whllghts\"\r\n"
                               "\t\"$surfaceprop\" \"concrete\"\r\n"
                               "\t\"$surfaceprop\" \"brick\"\r\n"
                               "\t\"$envmapmask\" \"/models/scenery/ref.vtf\"\r\n"
                               "\t\"Proxies\" { \"AnimatedTexture\" { \"animatedTextureFrameRate\" \"10\" } }\r\n"
                               "\t\"LightmappedGeneric_DX6\" { \"$basetexture\" \"old\" }\r\n"
                               "}\r\n");
    CHECK(mat.shader == "vertexlitgeneric");
    CHECK(mat.param("$BaseTexture") == "models\\Scenery\\misc\\fwheel\\whllghts");
    CHECK(mat.param("$surfaceprop") == "brick");
    CHECK_FALSE(mat.param("$envmap"));
    CHECK(mat.texture_path("$basetexture") == "materials/models/scenery/misc/fwheel/whllghts");
    CHECK(mat.texture_path("$envmapmask") == "materials/models/scenery/ref");
    REQUIRE(mat.proxies.size() == 1);
    CHECK(mat.proxies[0].key == "AnimatedTexture");
    REQUIRE(mat.sub_blocks.size() == 1);
    CHECK(mat.sub_blocks[0].key == "LightmappedGeneric_DX6");
    CHECK(mat.diagnostics.empty());
}

TEST_CASE("VMT patch materials") {
    const auto base = parse_vmt("\"LightmappedGeneric\" { \"$basetexture\" \"glass/glass01\" \"$envmap\" \"env_cubemap\" }");
    const auto patch = parse_vmt("\"patch\" { \"include\" \"GLASS/GLASS01\" "
                                 "\"insert\" { \"$envmap\" \"maps/x/c1_2_3\" \"$translucent\" \"1\" } }");
    CHECK_FALSE(is_vmt_patch(base));
    REQUIRE(is_vmt_patch(patch));
    CHECK(vmt_patch_include(patch) == "materials/glass/glass01.vmt");
    const auto merged = apply_vmt_patch(base, patch);
    CHECK(merged.shader == "lightmappedgeneric");
    CHECK(merged.param("$basetexture") == "glass/glass01");
    CHECK(merged.param("$envmap") == "maps/x/c1_2_3");
    CHECK(merged.param("$translucent") == "1");
    CHECK_THROWS_AS(vmt_patch_include(parse_vmt("\"patch\" { }")), FormatError);
}

TEST_CASE("VMT without a shader block") {
    CHECK_THROWS_AS(parse_vmt(""), FormatError);
    CHECK_THROWS_AS(parse_vmt("\"VertexLitGeneric\"\n}\n\"$basetexture\" \"x\"\n}"), FormatError);
}

TEST_CASE("VMT: a backslash line is one junk key and its value, as the original's tokenizer reads it") {
    // metal/fireescape1a (Chinatown's fire escapes), as shipped: the line
    // is the key `\\"$translucent"` and its 1; the rest stands.
    const auto escape = parse_vmt("\"LightmappedGeneric\"\r\n{\r\n\t\\\\\"$translucent\" 1\r\n\t\"$alphatest\" 1\r\n"
                                  "\t\"$basetexture\" \"metal/FireEscape1a_CLR\"\r\n\t\"%compilePassBullets\" 1\r\n}\r\n");
    CHECK(escape.param("$basetexture") == "metal/FireEscape1a_CLR");
    CHECK(escape.param("$alphatest") == "1");
    CHECK_FALSE(escape.param("$translucent"));
    CHECK(escape.diagnostics.empty());
    // A lamp's: no $selfillum; the line after it is read as written.
    const auto lamp = parse_vmt("\"VertexLitGeneric\"\n{\n\t\"$basetexture\" \"models/lamp\"\n\t\\\\\"$selfillum\" 1\n"
                                "\t\"$surfaceprop\" \"metal\"\n}\n");
    CHECK(lamp.param("$basetexture") == "models/lamp");
    CHECK_FALSE(lamp.param("$selfillum"));
    CHECK(lamp.param("$surfaceprop") == "metal");
    // Chinatown's girl (citizen/chinatown/female1/gcchina_body): her
    // reflection is commented out so, and stays off.
    const auto girl = parse_vmt("VertexLitGeneric\r\n{\r\n\t\"$basetexture\"\t\"models\\body\"\r\n"
                                "\t\\\\\"$envmapmask\"\t\"models\\bodySpec\"\r\n\t\\\\\"$envmap\" \t\"env_cubemap\"\r\n}\t\r\n");
    CHECK(girl.param("$basetexture") == "models\\body");
    CHECK_FALSE(girl.param("$envmap"));
    CHECK_FALSE(girl.param("$envmapmask"));
    // With a space after the backslashes they are a token of their own, and
    // the pairs after them shift by one, as the original reads them too.
    const auto spaced = parse_vmt("\"VertexLitGeneric\"\n{\n\t\"$basetexture\" \"x\"\n\t\\\\ \"$envmap\" \"env_cubemap\"\n}\n");
    CHECK(spaced.param("\\\\") == "$envmap");
    CHECK_FALSE(spaced.param("$envmap"));
}

TEST_CASE("VMT keeps diagnostics from recovered errors") {
    const auto mat = parse_vmt("\"UnlitGeneric\" { \"$basetexture\" \"a\"");
    CHECK(mat.param("$basetexture") == "a");
    CHECK(mat.diagnostics.size() == 1);
}

TEST_CASE("VMT integration: every material in the real install parses") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    std::size_t materials = 0, failed = 0, with_diagnostics = 0, base_textures = 0, missing_textures = 0;
    std::map<std::string, std::size_t> shaders;
    for (const auto& path : gfs.list_files()) {
        if (!path.ends_with(".vmt")) {
            continue;
        }
        ++materials;
        const auto data = gfs.read(path);
        REQUIRE(data);
        const std::string_view text(reinterpret_cast<const char*>(data->data()), data->size());
        try {
            const auto mat = parse_vmt(text);
            ++shaders[mat.shader];
            with_diagnostics += !mat.diagnostics.empty();
            if (auto tex = mat.texture_path("$basetexture")) {
                ++base_textures;
                missing_textures += !gfs.exists(*tex + ".tth") && !gfs.exists(*tex + ".vtf");
            }
        } catch (const FormatError&) {
            ++failed;
        }
    }
    MESSAGE(materials << " materials, " << failed << " without a shader block, " << with_diagnostics
                      << " with diagnostics, " << missing_textures << " of " << base_textures
                      << " $basetexture references missing, " << shaders.size() << " shaders");
    CHECK(materials > 11000);
    CHECK(failed <= 1);         // materials/models/gibs/glass-gib.vmt
    CHECK(shaders["vertexlitgeneric"] > 5000);
}
