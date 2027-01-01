#include "openbl/formats/bsp.hpp"
#include "openbl/formats/draw_order.hpp"
#include "openbl/formats/mesh_decal.hpp"
#include "openbl/formats/visibility.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/zip.hpp"
#include "openbl/sim/collision.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>

using namespace openbl;
using namespace openbl::formats;

namespace {

struct Writer {
    std::vector<std::byte> d;
    template <typename T> void put(T v) {
        const auto* p = reinterpret_cast<const std::byte*>(&v);
        d.insert(d.end(), p, p + sizeof(T));
    }
    void raw(const void* p, std::size_t n) {
        const auto* b = static_cast<const std::byte*>(p);
        d.insert(d.end(), b, b + n);
    }
    void vec(float x, float y, float z) {
        put(x);
        put(y);
        put(z);
    }
};

// A map with one 64x64 quad at z=0 (face 0) and one power-1 displacement on the same quad (face 1).
std::vector<std::byte> build_bsp() {
    std::array<Writer, bsp_lump::Count> lumps;
    const std::string entities = "{\n\"classname\" \"worldspawn\"\n\"skyname\" \"la\"\n}\n"
                                 "{\n\"classname\" \"light\"\n\"origin\" \"0 0 64\"\n}\n";
    lumps[bsp_lump::Entities].raw(entities.c_str(), entities.size() + 1);

    lumps[bsp_lump::Planes].vec(0, 0, 1);
    lumps[bsp_lump::Planes].put(0.0f);
    lumps[bsp_lump::Planes].put(2);

    const float corners[4][2] = {{0, 0}, {0, 64}, {64, 64}, {64, 0}};
    for (const auto& c : corners) {
        lumps[bsp_lump::Vertices].vec(c[0], c[1], 0);
    }
    for (std::uint16_t e = 0; e < 4; ++e) {
        lumps[bsp_lump::Edges].put(e);
        lumps[bsp_lump::Edges].put(static_cast<std::uint16_t>((e + 1) % 4));
    }
    for (std::int32_t e = 0; e < 4; ++e) {
        lumps[bsp_lump::SurfEdges].put(e);
    }

    const char name[] = "Brick\\Wall01";
    lumps[bsp_lump::TexDataStringData].raw(name, sizeof(name));
    lumps[bsp_lump::TexDataStringTable].put(0);
    lumps[bsp_lump::TexData].vec(0.5f, 0.5f, 0.5f);
    lumps[bsp_lump::TexData].put(0);
    for (std::int32_t v : {128, 128, 128, 128}) {
        lumps[bsp_lump::TexData].put(v);
    }
    // texinfo: u = x, v = y (texels), lightmap 1 luxel per 16 units.
    for (float f : {1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1 / 16.f, 0.f, 0.f, 0.f, 0.f, 1 / 16.f, 0.f, 0.f}) {
        lumps[bsp_lump::TexInfo].put(f);
    }
    lumps[bsp_lump::TexInfo].put(0);
    lumps[bsp_lump::TexInfo].put(0);

    for (std::int16_t disp : {std::int16_t{-1}, std::int16_t{0}}) {
        Writer& f = lumps[bsp_lump::Faces];
        for (int i = 0; i < 8; ++i) {
            f.put(std::uint32_t{0});
        }
        f.put(std::uint16_t{0});
        f.put(std::uint8_t{0});
        f.put(std::uint8_t{0});
        f.put(std::int32_t{0});
        f.put(std::uint16_t{4});
        f.put(std::uint16_t{0});
        f.put(disp);
        f.put(std::int16_t{-1});
        const std::uint8_t styles[8] = {0, 255, 255, 255, 255, 255, 255, 255};
        f.raw(styles, 8);
        f.raw(std::array<std::byte, 16>{}.data(), 16);
        f.put(std::int32_t{0}); // light offset
        f.put(4096.0f);
        f.put(std::int32_t{0});
        f.put(std::int32_t{0});
        f.put(std::int32_t{4}); // 5x5 luxels
        f.put(std::int32_t{4});
        f.put(std::int32_t{0});
        f.put(std::uint32_t{0});
    }
    lumps[bsp_lump::Lighting].d.resize(5 * 5 * 4);

    lumps[bsp_lump::Models].vec(0, 0, 0);
    lumps[bsp_lump::Models].vec(64, 64, 0);
    lumps[bsp_lump::Models].vec(0, 0, 0);
    for (std::int32_t v : {0, 0, 2}) {
        lumps[bsp_lump::Models].put(v);
    }

    // BSP tree: one node on plane 0 (z = 0); empty leaf above, solid leaf below.
    lumps[bsp_lump::Nodes].put(std::int32_t{0});
    lumps[bsp_lump::Nodes].put(std::int32_t{-1});
    lumps[bsp_lump::Nodes].put(std::int32_t{-2});
    lumps[bsp_lump::Nodes].d.resize(32);
    for (std::int32_t contents : {0, 1}) {
        Writer& l = lumps[bsp_lump::Leafs];
        const std::size_t at = l.d.size();
        l.put(contents);
        l.put(std::int16_t{static_cast<std::int16_t>(contents ? -1 : 0)});
        l.d.resize(at + 32);
        const std::int16_t no_water = -1;
        std::memcpy(l.d.data() + at + 28, &no_water, 2);
    }

    // One point light (88-byte record).
    {
        Writer& w = lumps[bsp_lump::WorldLights];
        w.vec(0, 0, 100);   // origin
        w.vec(500, 400, 300); // intensity
        w.vec(0, 0, -1);    // normal
        w.put(std::int32_t{0}); // cluster
        w.put(std::int32_t{1}); // type: point
        w.put(std::int32_t{0}); // style
        for (float f : {0.0f, 0.0f, 0.0f, 256.0f, 0.0f, 0.0f, 1.0f}) {
            w.put(f);
        }
        for (std::int32_t v : {0, -1, 0}) {
            w.put(v);
        }
    }

    // Displacement: power 1 (3x3), starting at corner (64, 64), centre raised by 10.
    Writer& di = lumps[bsp_lump::DispInfo];
    di.vec(64, 64, 0);
    for (std::int32_t v : {0, 0, 1, 0}) {
        di.put(v);
    }
    di.put(0.0f);
    di.put(1);
    di.put(std::uint16_t{1});
    di.d.resize(176);
    for (int i = 0; i < 9; ++i) {
        lumps[bsp_lump::DispVerts].vec(0, 0, 1);
        lumps[bsp_lump::DispVerts].put(i == 4 ? 10.0f : 0.0f);
        lumps[bsp_lump::DispVerts].put(i == 4 ? 255.0f : 0.0f);
    }

    // Game lump with one static prop.
    {
        Writer sprp;
        sprp.put(1);
        char model[128] = "Models/Props/Chair.mdl";
        sprp.raw(model, sizeof(model));
        sprp.put(0);
        sprp.put(1);
        sprp.vec(10, 20, 30);
        sprp.vec(0, 90, 0);
        sprp.put(std::uint16_t{0});
        sprp.put(std::uint16_t{0});
        sprp.put(std::uint16_t{0});
        sprp.put(std::uint8_t{6});
        sprp.put(std::uint8_t{0});
        sprp.put(std::int32_t{1});
        sprp.put(0.0f);
        sprp.put(500.0f);
        sprp.vec(0, 0, 0);
        lumps[bsp_lump::GameLump].put(1);
        lumps[bsp_lump::GameLump].put(std::uint32_t{0x73707270});
        lumps[bsp_lump::GameLump].put(std::uint16_t{0});
        lumps[bsp_lump::GameLump].put(std::uint16_t{4});
        lumps[bsp_lump::GameLump].put(std::int32_t{0}); // patched below
        lumps[bsp_lump::GameLump].put(static_cast<std::int32_t>(sprp.d.size()));
        lumps[bsp_lump::GameLump].raw(sprp.d.data(), sprp.d.size());
    }

    Writer out;
    out.raw("VBSP", 4);
    out.put(kBspVersion);
    const std::size_t header = 8 + 16 * bsp_lump::Count + 4;
    std::size_t offset = header;
    std::size_t game_lump_offset = 0;
    for (std::size_t i = 0; i < bsp_lump::Count; ++i) {
        out.put(static_cast<std::int32_t>(offset));
        out.put(static_cast<std::int32_t>(lumps[i].d.size()));
        out.put(std::int32_t{0});
        out.put(std::int32_t{0});
        if (i == bsp_lump::GameLump) {
            game_lump_offset = offset;
        }
        offset += lumps[i].d.size();
    }
    out.put(std::int32_t{7});
    for (const auto& l : lumps) {
        out.raw(l.d.data(), l.d.size());
    }
    const auto sprp_offset = static_cast<std::int32_t>(game_lump_offset + 4 + 16);
    std::memcpy(out.d.data() + game_lump_offset + 12, &sprp_offset, 4);
    return out.d;
}

// A zip with one stored and one deflated entry.
std::vector<std::byte> build_zip() {
    struct File {
        std::string name;
        std::string data;
        bool deflate;
    };
    const std::vector<File> files = {{"Materials\\a.vmt", "stored text", false},
                                     {"materials/b.vmt", std::string(200, 'x'), true}};
    Writer local, central;
    for (const File& f : files) {
        std::vector<Bytef> packed(compressBound(static_cast<uLong>(f.data.size())) + 16);
        uLong packed_size = 0;
        if (f.deflate) {
            z_stream zs{};
            deflateInit2(&zs, 9, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
            zs.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(f.data.data()));
            zs.avail_in = static_cast<uInt>(f.data.size());
            zs.next_out = packed.data();
            zs.avail_out = static_cast<uInt>(packed.size());
            deflate(&zs, Z_FINISH);
            packed_size = zs.total_out;
            deflateEnd(&zs);
        } else {
            std::memcpy(packed.data(), f.data.data(), f.data.size());
            packed_size = static_cast<uLong>(f.data.size());
        }
        const auto local_offset = static_cast<std::uint32_t>(local.d.size());
        const std::uint16_t method = f.deflate ? 8 : 0;
        local.put(std::uint32_t{0x04034b50});
        local.put(std::uint16_t{20});
        local.put(std::uint16_t{0});
        local.put(method);
        local.put(std::uint32_t{0}); // time, date
        local.put(std::uint32_t{0}); // crc (not checked)
        local.put(static_cast<std::uint32_t>(packed_size));
        local.put(static_cast<std::uint32_t>(f.data.size()));
        local.put(static_cast<std::uint16_t>(f.name.size()));
        local.put(std::uint16_t{0});
        local.raw(f.name.data(), f.name.size());
        local.raw(packed.data(), packed_size);

        central.put(std::uint32_t{0x02014b50});
        central.put(std::uint16_t{20});
        central.put(std::uint16_t{20});
        central.put(std::uint16_t{0});
        central.put(method);
        central.put(std::uint32_t{0});
        central.put(std::uint32_t{0});
        central.put(static_cast<std::uint32_t>(packed_size));
        central.put(static_cast<std::uint32_t>(f.data.size()));
        central.put(static_cast<std::uint16_t>(f.name.size()));
        central.put(std::uint16_t{0});
        central.put(std::uint16_t{0});
        central.put(std::uint16_t{0});
        central.put(std::uint16_t{0});
        central.put(std::uint32_t{0});
        central.put(local_offset);
        central.raw(f.name.data(), f.name.size());
    }
    Writer out;
    out.raw(local.d.data(), local.d.size());
    out.raw(central.d.data(), central.d.size());
    out.put(std::uint32_t{0x06054b50});
    out.put(std::uint32_t{0});
    out.put(static_cast<std::uint16_t>(files.size()));
    out.put(static_cast<std::uint16_t>(files.size()));
    out.put(static_cast<std::uint32_t>(central.d.size()));
    out.put(static_cast<std::uint32_t>(local.d.size()));
    out.put(std::uint16_t{0});
    return out.d;
}

} // namespace

TEST_CASE("BSP entities") {
    const auto ents = parse_bsp_entities("{\n\"classname\" \"worldspawn\"\n}\n{ \"a\" \"b c\" \"origin\" \"1 2 3\" }");
    REQUIRE(ents.size() == 2);
    CHECK(ents[0].at("classname") == "worldspawn");
    CHECK(ents[1].at("a") == "b c");
    const auto escaped = parse_bsp_entities("{ \"python_script\" \"IsDead(\\\"Mandarin\\\")\" \"model\" \"a\\b.mdl\" }");
    CHECK(escaped[0].at("python_script") == "IsDead(\"Mandarin\")");
    CHECK(escaped[0].at("model") == "a\\b.mdl");
    const auto commented = parse_bsp_entities("{\n\"a\" \"1\"\n//\"OnTrigger\" \"x,Kill,,0,1,,\"\n\"b\" \"2\"\n}");
    CHECK(commented[0].size() == 2);
    CHECK(commented[0].at("b") == "2");
    const auto glued = parse_bsp_entities("{\n\"a\" \"1\"mop\n\"b\" \"2\"\n}");
    CHECK(glued[0].at("a") == "1");
    CHECK(glued[0].at("b") == "2");
    // A token without quotes is a word, as the original reads one. The
    // Antitribu mod's la_library_1 has a stray bracket before a key: the
    // word it makes with the key names nothing, and the pair is left out.
    const auto stray = parse_bsp_entities(
        "{\n\"a\" \"1\"\n]\"OnTrigger\" \"x,SetState,1,0,-1,,\"\n\"b\" \"2\"\n}\n{ \"c\" \"3\" }");
    REQUIRE(stray.size() == 2);
    CHECK(stray[0].size() == 2);
    CHECK(stray[0].at("a") == "1");
    CHECK(stray[0].at("b") == "2");
    CHECK(stray[1].at("c") == "3");
    const auto words = parse_bsp_entities("{ classname worldspawn \"skill\" 2 }");
    CHECK(words[0].at("classname") == "worldspawn");
    CHECK(words[0].at("skill") == "2");
    // A key with nothing after it but the brace: the entity ends there.
    const auto bare = parse_bsp_entities("{ \"a\" \"1\" \"b\" }{ \"c\" \"3\" }");
    REQUIRE(bare.size() == 2);
    CHECK(bare[0].size() == 1);
    CHECK(bare[1].at("c") == "3");
    CHECK_THROWS_AS(parse_bsp_entities("{ \"a\" \"b\""), FormatError);
    CHECK_THROWS_AS(parse_bsp_entities("{ \"a\" \"b"), FormatError);
}

TEST_CASE("BSP parse") {
    const auto bsp = parse_bsp(build_bsp());
    CHECK(bsp.version == kBspVersion);
    CHECK(bsp.map_revision == 7);
    REQUIRE(bsp.entities.size() == 2);
    CHECK(bsp.entities[0].at("skyname") == "la");
    REQUIRE(bsp.texdatas.size() == 1);
    CHECK(bsp.texdatas[0].material == "brick/wall01");
    REQUIRE(bsp.faces.size() == 2);
    CHECK(bsp.faces[0].style_count() == 1);
    CHECK(bsp.faces[0].lightmap_size[0] == 4);
    CHECK(bsp.faces[1].dispinfo == 0);
    CHECK(bsp.face_polygon(bsp.faces[0]).size() == 4);
    REQUIRE(bsp.static_props.size() == 1);
    CHECK(bsp.static_prop_models[0] == "models/props/chair.mdl");
    CHECK(bsp.static_props[0].origin[2] == 30.0f);
    CHECK(bsp.static_props[0].angles[1] == 90.0f);
    CHECK(bsp.static_props[0].fade_max == 500.0f);
}

TEST_CASE("BSP face meshes") {
    const auto bsp = parse_bsp(build_bsp());
    const auto quad = build_face_mesh(bsp, 0);
    CHECK(quad.positions.size() == 4);
    CHECK(quad.indices.size() == 6);
    CHECK(quad.uvs[2][0] == doctest::Approx(0.5f)); // x = 64 over a 128-texel texture

    const auto disp = build_face_mesh(bsp, 1);
    REQUIRE(disp.positions.size() == 9);
    CHECK(disp.indices.size() == 2 * 2 * 6);
    // The grid starts at the corner nearest the start position (64, 64).
    CHECK(disp.positions[0][0] == 64.0f);
    CHECK(disp.positions[0][1] == 64.0f);
    // The centre vertex is displaced 10 units along +z, with full alpha.
    CHECK(disp.positions[4][0] == 32.0f);
    CHECK(disp.positions[4][2] == 10.0f);
    CHECK(disp.alphas[4] == 1.0f);
    // Texture coordinates use the undisplaced surface.
    CHECK(disp.uvs[4][0] == doctest::Approx(0.25f));
}

TEST_CASE("Collision: a box already in a displacement drops no further in, and moves out or along freely") {
    // One of 64 x 64, its middle 10 up; a character's box in it to 5 under
    // that top, as one pushed up a slope at a level.
    const auto bsp = parse_bsp(build_bsp());
    const sim::Collision world(bsp);
    const Vec3 mins{-16, -16, 0}, maxs{16, 16, 72};
    const auto sweep = [&](const Vec3& from, const Vec3& to) {
        return world.trace(0, from, to, mins, maxs, sim::contents::Solid);
    };
    const Vec3 in{32, 32, 5};
    const auto down = sweep(in, {32, 32, -100});
    CHECK(down.fraction == 0.0f);
    CHECK(down.normal[2] > 0.7f);
    CHECK_FALSE(down.start_solid);
    CHECK(sweep(in, {32, 32, 60}).fraction == 1.0f);
    CHECK(sweep(in, {36, 32, 5}).fraction == 1.0f);
    // From above it, down onto it as ever; and from under it, up against
    // where the box's sides meet it, 5 up.
    const auto onto = sweep({32, 32, 40}, {32, 32, -100});
    CHECK(onto.end[2] == doctest::Approx(10.0f).epsilon(0.01));
    CHECK(sweep({32, 32, -100}, {32, 32, 40}).end[2] == doctest::Approx(-67.0f).epsilon(0.01));
    // Resting on it, it moves off to every side.
    for (const auto& way : {Vec3{40, 0, 0}, Vec3{-40, 0, 0}, Vec3{0, 40, 0}, Vec3{0, -40, 0}}) {
        CHECK(sweep(onto.end, {onto.end[0] + way[0], onto.end[1] + way[1], onto.end[2]}).fraction == 1.0f);
    }
}

TEST_CASE("BSP world lights and line of sight") {
    const auto bsp = parse_bsp(build_bsp());
    REQUIRE(bsp.world_lights.size() == 1);
    const auto& light = bsp.world_lights[0];
    CHECK(light.type == BspLightType::Point);
    CHECK(light.origin[2] == 100.0f);
    CHECK(light.intensity[1] == 400.0f);
    CHECK(light.radius == 256.0f);
    CHECK(light.quadratic_attn == 1.0f);
    CHECK(light.texinfo == -1);

    REQUIRE(bsp.nodes.size() == 1);
    REQUIRE(bsp.leafs.size() == 2);
    CHECK(bsp.leaf_at({0, 0, 10}) == 0);
    CHECK(bsp.leaf_at({0, 0, -10}) == 1);
    CHECK_FALSE(bsp.segment_blocked({0, 0, 10}, {50, 50, 5}));
    CHECK(bsp.segment_blocked({0, 0, 10}, {0, 0, -5}));
    CHECK(bsp.segment_blocked({0, 0, -10}, {0, 0, -20}));
    CHECK_FALSE(bsp.segment_blocked({0, 0, -10}, {0, 0, -20}, contents::Water));
}

TEST_CASE("BSP lightmap coordinates and RGBE") {
    const auto bsp = parse_bsp(build_bsp());
    const auto quad = build_face_mesh(bsp, 0);
    // 1 luxel per 16 units, mins 0: corner (64, 64) is luxel (4, 4).
    CHECK(quad.lightmap_uvs[2][0] == doctest::Approx(4.0f));
    CHECK(quad.lightmap_uvs[2][1] == doctest::Approx(4.0f));
    CHECK(quad.lightmap_uvs[0][0] == doctest::Approx(0.0f));
    // A displacement's lightmap follows its grid from the start corner (64, 64):
    // columns along x, rows along y, whatever the face's lightmap axes say.
    const auto disp = build_face_mesh(bsp, 1);
    REQUIRE(disp.lightmap_uvs.size() == 9);
    REQUIRE(bsp.faces[1].lightmap_size[0] == 4);
    REQUIRE(bsp.faces[1].lightmap_size[1] == 4);
    CHECK(disp.lightmap_uvs[0][0] == doctest::Approx(0.0f)); // start corner
    CHECK(disp.lightmap_uvs[0][1] == doctest::Approx(0.0f));
    CHECK(disp.lightmap_uvs[2][0] == doctest::Approx(4.0f)); // row 0, last column
    CHECK(disp.lightmap_uvs[2][1] == doctest::Approx(0.0f));
    CHECK(disp.lightmap_uvs[6][0] == doctest::Approx(0.0f)); // last row, column 0
    CHECK(disp.lightmap_uvs[6][1] == doctest::Approx(4.0f));

    const std::byte luxel[4] = {std::byte{255}, std::byte{128}, std::byte{0}, std::byte{0xFF}}; // exponent -1
    const auto rgb = decode_rgbe(luxel);
    CHECK(rgb[0] == doctest::Approx(0.5f));
    CHECK(rgb[1] == doctest::Approx(128.0f / 255.0f / 2.0f));
    CHECK(rgb[2] == 0.0f);
}

TEST_CASE("BSP: luxels the compiler marked take their neighbours' light") {
    // A face with a lightmap of 3 by 2 luxels: lit ones, and the marker
    // (pure red, 255 x 10: 159/0/0 at exponent 4) in a corner and beside it.
    BspFile bsp;
    bsp.texinfos.emplace_back();
    BspFace face;
    face.styles.fill(255);
    face.styles[0] = 0;
    face.light_offset = 4; // Past a first luxel that is no face's.
    face.lightmap_size = {2, 1};
    bsp.faces.push_back(face);
    const auto luxel = [&](int r, int g, int b, int e) {
        for (const int v : {r, g, b, e}) {
            bsp.lighting.push_back(static_cast<std::byte>(static_cast<std::uint8_t>(v)));
        }
    };
    luxel(159, 0, 0, 4);     // Not in the face: left as it is.
    luxel(100, 100, 100, 0); // Row 0.
    luxel(200, 100, 50, 0);
    luxel(159, 0, 0, 5);     // Marked, next to no lit luxel but the one beside it and below.
    luxel(50, 100, 150, 0);  // Row 1.
    luxel(160, 1, 0, 4);     // Marked, with a little light added.
    luxel(159, 0, 0, 4);     // Marked.
    CHECK(marked_luxel(bsp.lighting.data() + 0));
    CHECK_FALSE(marked_luxel(bsp.lighting.data() + 4));
    CHECK(marked_luxel(bsp.lighting.data() + 5 * 4));
    // A red light is not a marker: not that bright, and not that pure.
    const std::byte red_light[4] = {std::byte{190}, std::byte{80}, std::byte{80}, std::byte{0}};
    const std::byte bright[4] = {std::byte{30}, std::byte{120}, std::byte{147}, std::byte{1}};
    CHECK_FALSE(marked_luxel(red_light));
    CHECK_FALSE(marked_luxel(bright));
    // One with real light added: 2544 over (96, 80, 64).
    const std::byte lit_marker[4] = {std::byte{165}, std::byte{5}, std::byte{4}, std::byte{4}};
    CHECK(marked_luxel(lit_marker));

    CHECK(repair_marked_luxels(bsp) == 3);
    CHECK(marked_luxel(bsp.lighting.data() + 0)); // Outside every face.
    for (std::size_t i = 1; i <= 6; ++i) {
        CHECK_FALSE(marked_luxel(bsp.lighting.data() + i * 4));
    }
    const auto at = [&](std::size_t i) { return decode_rgbe(bsp.lighting.data() + i * 4); };
    // (1, 1): the mean of (0, 0), (1, 0) and (0, 1), its lit neighbours.
    CHECK(at(5)[0] == doctest::Approx((100 + 200 + 50) / 3.0 / 255.0).epsilon(0.02));
    CHECK(at(5)[2] == doctest::Approx((100 + 50 + 150) / 3.0 / 255.0).epsilon(0.02));
    // (2, 0) and (2, 1): of (1, 0) alone, the only lit luxel beside them.
    CHECK(at(3)[0] == doctest::Approx(200 / 255.0).epsilon(0.02));
    CHECK(at(6)[1] == doctest::Approx(100 / 255.0).epsilon(0.02));
    CHECK(repair_marked_luxels(bsp) == 0);

    // A lightmap of nothing but markers is black.
    BspFile dark;
    dark.texinfos.emplace_back();
    face.light_offset = 0;
    face.lightmap_size = {0, 0};
    dark.faces.push_back(face);
    dark.lighting = {std::byte{159}, std::byte{0}, std::byte{0}, std::byte{4}};
    CHECK(repair_marked_luxels(dark) == 1);
    CHECK(decode_rgbe(dark.lighting.data()) == std::array<float, 3>{0, 0, 0});
}

TEST_CASE("BSP integration: the tutorial map's marked luxels") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto bsp = parse_bsp(*fs.read("maps/sp_tutorial_1.bsp"));
    MESSAGE(bsp.repaired_luxels << " marked luxels");
    CHECK(bsp.repaired_luxels > 4000);
    CHECK(bsp.repaired_luxels < 6000);
    // None is left in any face's lightmap.
    std::size_t left = 0;
    for (const BspFace& face : bsp.faces) {
        if (face.light_offset < 0 || face.style_count() == 0) {
            continue;
        }
        const std::size_t luxels = static_cast<std::size_t>(face.lightmap_size[0] + 1) *
                                   static_cast<std::size_t>(face.lightmap_size[1] + 1) * face.style_count();
        for (std::size_t i = 0; i < luxels; ++i) {
            left += marked_luxel(bsp.lighting.data() + static_cast<std::size_t>(face.light_offset) + i * 4);
        }
    }
    CHECK(left == 0);
}

TEST_CASE("BSP rejects malformed files") {
    auto data = build_bsp();
    SUBCASE("signature") {
        data[0] = std::byte{'X'};
    }
    SUBCASE("version") {
        data[4] = std::byte{20};
    }
    SUBCASE("lump out of range") {
        data[8 + 16 * bsp_lump::Faces + 3] = std::byte{0x7f};
    }
    SUBCASE("truncated") {
        data.resize(100);
    }
    CHECK_THROWS_AS(parse_bsp(data), FormatError);
}

TEST_CASE("Zip archives") {
    const auto data = build_zip();
    const ZipArchive zip(data);
    REQUIRE(zip.entries().size() == 2);
    const auto* a = zip.find("MATERIALS/A.VMT");
    REQUIRE(a);
    const auto bytes_a = zip.read(*a);
    CHECK(std::string(reinterpret_cast<const char*>(bytes_a.data()), bytes_a.size()) == "stored text");
    const auto* b = zip.find("materials/b.vmt");
    REQUIRE(b);
    CHECK(b->method == 8);
    CHECK(zip.read(*b).size() == 200);
    CHECK(zip.find("missing") == nullptr);

    auto bad = data;
    bad.resize(10);
    CHECK_THROWS_AS(ZipArchive{bad}, FormatError);
}

TEST_CASE("BSP brush hulls") {
    // A 2 x 4 x 6 box from six axis planes, plus a diagonal plane cutting a corner.
    BspFile bsp;
    const Vec3 normals[] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    const float dists[] = {1, 1, 2, 2, 3, 3};
    for (std::size_t i = 0; i < 6; ++i) {
        bsp.planes.push_back({normals[i], dists[i]});
    }
    const float r = std::sqrt(0.5f);
    bsp.planes.push_back({{r, r, 0}, 2.0f * r}); // x + y <= 2
    for (std::uint16_t i = 0; i < 7; ++i) {
        bsp.brush_sides.push_back({i});
    }
    bsp.brushes.push_back({0, 7, contents::Solid});
    const auto hull = bsp.brush_hull(0);
    CHECK(hull.faces.size() == 7);
    CHECK(hull.min[0] == doctest::Approx(-1.0f));
    CHECK(hull.max[1] == doctest::Approx(2.0f));
    CHECK(hull.max[2] == doctest::Approx(3.0f));
    for (const auto& face : hull.faces) {
        CHECK(face.size() >= 3);
        for (const auto& v : face) {
            CHECK(bsp.point_in_brush(0, v, 0.01f));
        }
    }
    CHECK(bsp.point_in_brush(0, {0, 0, 0}));
    CHECK_FALSE(bsp.point_in_brush(0, {0.9f, 1.9f, 0}));
    CHECK(bsp.point_in_brush(0, {0.9f, 1.9f, 0}, 1.0f));
}

TEST_CASE("BSP integration: brush hulls match the compiled world collision") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    std::size_t solid_brushes = 0, empty_hulls = 0, collision_points = 0, covered_points = 0, disp_points = 0;
    for (const auto& path : gfs.list_files()) {
        if (!path.ends_with(".bsp")) {
            continue;
        }
        INFO(path);
        const auto bsp = parse_bsp(*gfs.read(path));
        // Bucket brush bounds in 256-unit cells to find candidates quickly.
        constexpr float kCell = 256.0f;
        std::map<std::array<int, 3>, std::vector<std::size_t>> grid;
        for (std::size_t b = 0; b < bsp.brushes.size(); ++b) {
            const auto hull = bsp.brush_hull(b);
            if ((bsp.brushes[b].contents & contents::Solid) != 0) {
                ++solid_brushes;
                empty_hulls += hull.faces.size() < 4;
            }
            if (hull.faces.empty()) {
                continue;
            }
            std::array<int, 3> lo{}, hi{};
            for (std::size_t k = 0; k < 3; ++k) {
                lo[k] = static_cast<int>(std::floor((hull.min[k] - 1.0f) / kCell));
                hi[k] = static_cast<int>(std::floor((hull.max[k] + 1.0f) / kCell));
            }
            for (int x = lo[0]; x <= hi[0]; ++x) {
                for (int y = lo[1]; y <= hi[1]; ++y) {
                    for (int z = lo[2]; z <= hi[2]; ++z) {
                        grid[{x, y, z}].push_back(b);
                    }
                }
            }
        }
        if (bsp.collision.empty() || bsp.collision[0].model != 0) {
            continue;
        }
        // Displacements have collision but no brushes: bucket their vertices too.
        std::map<std::array<int, 3>, std::vector<Vec3>> disp_grid;
        for (std::size_t f = 0; f < bsp.faces.size(); ++f) {
            if (bsp.faces[f].dispinfo < 0) {
                continue;
            }
            for (const auto& v : build_face_mesh(bsp, f).positions) {
                disp_grid[{static_cast<int>(std::floor(v[0] / kCell)), static_cast<int>(std::floor(v[1] / kCell)),
                           static_cast<int>(std::floor(v[2] / kCell))}]
                    .push_back(v);
            }
        }
        // Every vertex of the world's physics hulls should lie on or in a brush.
        for (const auto& s : bsp.collision[0].solids) {
            for (const auto& p : s.pieces) {
                for (const auto& v : p.vertices) {
                    ++collision_points;
                    const std::array<int, 3> cell{static_cast<int>(std::floor(v[0] / kCell)),
                                                  static_cast<int>(std::floor(v[1] / kCell)),
                                                  static_cast<int>(std::floor(v[2] / kCell))};
                    const auto it = grid.find(cell);
                    const bool in_brush =
                        it != grid.end() && std::any_of(it->second.begin(), it->second.end(), [&](std::size_t b) {
                            return bsp.point_in_brush(b, v, 1.0f);
                        });
                    covered_points += in_brush;
                    if (!in_brush) {
                        const auto d = disp_grid.find(cell);
                        disp_points += d != disp_grid.end() &&
                                       std::any_of(d->second.begin(), d->second.end(), [&](const Vec3& w) {
                                           return std::abs(w[0] - v[0]) < 1.0f && std::abs(w[1] - v[1]) < 1.0f &&
                                                  std::abs(w[2] - v[2]) < 1.0f;
                                       });
                    }
                }
            }
        }
    }
    MESSAGE(solid_brushes << " solid brushes (" << empty_hulls << " without a closed hull); " << covered_points
                          << " of " << collision_points << " world collision vertices on or in a brush, "
                          << disp_points << " more on displacements");
    CHECK(empty_hulls == 0);
    // Brushes and displacements together account for the compiled collision.
    CHECK(covered_points + disp_points > collision_points * 9999 / 10000);
}

TEST_CASE("BSP decal projection") {
    // One 128 x 128 floor face at z = 0, facing up.
    BspFile bsp;
    bsp.planes.push_back({{0, 0, 1}, 0});
    bsp.vertices = {{-64, -64, 0}, {-64, 64, 0}, {64, 64, 0}, {64, -64, 0}};
    bsp.edges = {{0, 1}, {1, 2}, {2, 3}, {3, 0}};
    bsp.surf_edges = {0, 1, 2, 3};
    bsp.texdatas.push_back({});
    bsp.texdatas[0].material = "concrete/floor";
    bsp.texinfos.push_back({});
    bsp.texinfos[0].texdata = 0;
    BspFace face;
    face.num_edges = 4;
    bsp.faces.push_back(face);
    BspModel world;
    world.num_faces = 1;
    bsp.models.push_back(world);

    auto pieces = project_decal(bsp, {10, 0, 2}, 32, 16);
    REQUIRE(pieces.size() == 1);
    Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    for (std::size_t i = 0; i < pieces[0].positions.size(); ++i) {
        const auto& p = pieces[0].positions[i];
        for (std::size_t k = 0; k < 3; ++k) {
            lo[k] = std::min(lo[k], p[k]);
            hi[k] = std::max(hi[k], p[k]);
        }
        // On floors the decal's up is world +y, so v = 0 along the +y edge.
        if (p[1] == doctest::Approx(8.0f)) {
            CHECK(pieces[0].uvs[i][1] == doctest::Approx(0.0f));
        }
    }
    CHECK(lo[0] == doctest::Approx(-6.0f));
    CHECK(hi[0] == doctest::Approx(26.0f));
    CHECK(hi[1] == doctest::Approx(8.0f));
    CHECK(hi[2] == doctest::Approx(0.0f));
    // Just behind the face: placed by the fallback (shipped decals often sit inside walls).
    CHECK_FALSE(project_decal(bsp, {10, 0, -2}, 32, 16).empty());
    CHECK(project_decal(bsp, {10, 0, -10}, 32, 16).empty()); // Too far behind.
    CHECK(project_decal(bsp, {10, 0, 6}, 32, 16).empty());  // Too far in front.
    // Clipped at the face's edge.
    pieces = project_decal(bsp, {60, 0, 0}, 32, 16);
    REQUIRE(pieces.size() == 1);
    float max_x = -1e9f, max_u = -1e9f;
    for (std::size_t i = 0; i < pieces[0].positions.size(); ++i) {
        max_x = std::max(max_x, pieces[0].positions[i][0]);
        max_u = std::max(max_u, pieces[0].uvs[i][0]);
    }
    CHECK(max_x == doctest::Approx(64.0f));
    CHECK(max_u == doctest::Approx(0.625f));
}

TEST_CASE("BSP decal projection: on doors that share a model, each as the map turns it") {
    // One face facing +y, 48 wide from its hinge: a door along x at the
    // origin, and the same brushes turned 90 degrees, along y, at x = 1000.
    BspFile bsp;
    bsp.planes.push_back({{0, 1, 0}, 2});
    bsp.vertices = {{0, 2, -50}, {0, 2, 50}, {48, 2, 50}, {48, 2, -50}};
    bsp.edges = {{0, 1}, {1, 2}, {2, 3}, {3, 0}};
    bsp.surf_edges = {0, 1, 2, 3};
    bsp.texdatas.push_back({});
    bsp.texdatas[0].material = "wood/door";
    bsp.texinfos.push_back({});
    bsp.texinfos[0].texdata = 0;
    BspFace face;
    face.num_edges = 4;
    bsp.faces.push_back(face);
    BspModel leaf;
    leaf.num_faces = 1;
    bsp.models = {BspModel{}, leaf};
    bsp.entities = parse_bsp_entities(R"(
{ "classname" "worldspawn" }
{ "classname" "func_door_rotating" "model" "*1" "origin" "0 0 0" }
{ "classname" "func_door_rotating" "model" "*1" "origin" "1000 0 0" "angles" "0 90 0" }
)");
    const auto plain = project_decal(bsp, {24, 3, 0}, 16, 16);
    REQUIRE(plain.size() == 1);
    CHECK(plain[0].entity == 1);
    // The turned one's face looks along -x, at x = 998; the piece comes as
    // it lies on the brushes unturned.
    const auto turned = project_decal(bsp, {997, 24, 0}, 16, 16);
    REQUIRE(turned.size() == 1);
    CHECK(turned[0].entity == 2);
    CHECK(turned[0].normal[1] == doctest::Approx(1.0f));
    for (const Vec3& p : turned[0].positions) {
        CHECK(std::abs(p[0] - 1024.0f) == doctest::Approx(8.0f));
        CHECK(p[1] == doctest::Approx(2.0f));
    }
    CHECK(project_decal(bsp, {1024, 3, 0}, 16, 16).empty()); // Where the brushes were built: nothing.
    // Of one entity alone, given so.
    CHECK(project_decal(bsp, {1024, 3, 0}, 16, 16, 4.0f, nullptr, 2).size() == 1);
    CHECK(project_decal(bsp, {24, 3, 0}, 16, 16, 4.0f, nullptr, 2).empty());
    CHECK_FALSE(brush_turn("func_door", "0 90 0"));
    CHECK_FALSE(brush_turn("func_door_rotating", "0 360 0"));
    CHECK(brush_turn("func_door_rotating", "0 90 0"));
}

TEST_CASE("BSP decal projection: a face's own plane faces out of its front, whatever its side") {
    // A floor face at z = 0 (its plane the pair's even one, side 0) and the
    // ceiling below it (the odd one, already facing down, side 1: vbsp
    // writes the plane's number's low bit as the side).
    BspFile bsp;
    bsp.planes.push_back({{0, 0, 1}, 0});
    bsp.planes.push_back({{0, 0, -1}, 0});
    bsp.vertices = {{-64, -64, 0}, {-64, 64, 0}, {64, 64, 0}, {64, -64, 0}};
    bsp.edges = {{0, 1}, {1, 2}, {2, 3}, {3, 0}};
    bsp.edges.insert(bsp.edges.end(), {{0, 3}, {3, 2}, {2, 1}, {1, 0}}); // The ceiling's, wound the other way.
    bsp.surf_edges = {0, 1, 2, 3, 4, 5, 6, 7};
    bsp.texdatas.push_back({});
    bsp.texdatas[0].material = "concrete/floor";
    bsp.texinfos.push_back({});
    bsp.texinfos[0].texdata = 0;
    BspFace floor;
    floor.num_edges = 4;
    BspFace ceiling = floor;
    ceiling.plane = 1;
    ceiling.side = 1;
    ceiling.first_edge = 4;
    bsp.faces = {floor, ceiling};
    BspModel world;
    world.num_faces = 2;
    bsp.models.push_back(world);
    // From below, on the ceiling, facing down.
    const auto below = project_decal(bsp, {0, 0, -2}, 16, 16);
    REQUIRE(below.size() == 1);
    CHECK(below[0].face == 1);
    CHECK(below[0].normal[2] == doctest::Approx(-1.0f));
    // From above, on the floor.
    const auto above = project_decal(bsp, {0, 0, 2}, 16, 16);
    REQUIRE(above.size() == 1);
    CHECK(above[0].face == 0);
    // On the surface itself, both qualify; a bullet's normal picks the one it struck.
    CHECK(project_decal(bsp, {0, 0, 0}, 16, 16).size() == 2);
    const Vec3 down{0, 0, -1};
    const auto struck = project_decal(bsp, {0, 0, 0}, 16, 16, 4.0f, &down);
    REQUIRE(struck.size() == 1);
    CHECK(struck[0].face == 1);
}

TEST_CASE("Mesh decal projection") {
    // A 32-unit cube, triangles wound counter-clockwise seen from outside.
    const std::vector<Vec3> p{{0, 0, 0}, {32, 0, 0}, {32, 32, 0}, {0, 32, 0}, {0, 0, 32}, {32, 0, 32}, {32, 32, 32}, {0, 32, 32}};
    const std::vector<std::uint32_t> idx{0, 2, 1, 0, 3, 2,  4, 5, 6, 4, 6, 7,  0, 1, 5, 0, 5, 4,
                                         1, 2, 6, 1, 6, 5,  2, 3, 7, 2, 7, 6,  3, 0, 4, 3, 4, 7};
    const Vec3 z{0, 0, 1}, y{0, 1, 0};
    // On the -y face (normal -y), 2 units in front of its centre.
    auto d = project_mesh_decal(p, idx, {16, -2, 16}, 8, 4, z, y);
    REQUIRE(d);
    CHECK(d->distance == doctest::Approx(2.0f));
    float min_x = 1e9f, max_x = -1e9f, max_z = -1e9f;
    for (std::size_t i = 0; i < d->positions.size(); ++i) {
        CHECK(d->normals[i][1] == doctest::Approx(-1.0f));
        CHECK(d->positions[i][1] == doctest::Approx(-0.1f)); // Lifted off the face.
        min_x = std::min(min_x, d->positions[i][0]);
        max_x = std::max(max_x, d->positions[i][0]);
        max_z = std::max(max_z, d->positions[i][2]);
        // Up follows +z: v = 0 at the top edge.
        if (d->positions[i][2] == doctest::Approx(18.0f)) {
            CHECK(d->uvs[i][1] == doctest::Approx(0.0f));
        }
    }
    CHECK(min_x == doctest::Approx(12.0f));
    CHECK(max_x == doctest::Approx(20.0f));
    CHECK(max_z == doctest::Approx(18.0f));
    // Near an edge it stops there: one projection direction, so a side face at
    // 90 degrees is left out rather than smeared.
    d = project_mesh_decal(p, idx, {30, -1, 16}, 8, 8, z, y);
    REQUIRE(d);
    float edge_x = -1e9f;
    for (std::size_t i = 0; i < d->positions.size(); ++i) {
        CHECK(d->normals[i][1] == doctest::Approx(-1.0f));
        edge_x = std::max(edge_x, d->positions[i][0]);
    }
    CHECK(edge_x == doctest::Approx(32.0f));
    CHECK_FALSE(project_mesh_decal(p, idx, {16, -10, 16}, 8, 8, z, y)); // Too far.
}

TEST_CASE("BSP lightmap trace") {
    // A 64 x 64 floor face at z = 0 on the only node; empty above, solid below.
    BspFile bsp;
    bsp.planes.push_back({{0, 0, 1}, 0});
    bsp.vertices = {{0, 0, 0}, {0, 64, 0}, {64, 64, 0}, {64, 0, 0}};
    bsp.edges = {{0, 1}, {1, 2}, {2, 3}, {3, 0}};
    bsp.surf_edges = {0, 1, 2, 3};
    bsp.texinfos.push_back({});
    bsp.texinfos[0].lightmap_vecs = {{{1 / 16.f, 0, 0, 0}, {0, 1 / 16.f, 0, 0}}};
    BspFace face;
    face.num_edges = 4;
    face.styles = {0, 255, 255, 255, 255, 255, 255, 255};
    face.light_offset = 0;
    face.lightmap_size = {4, 4};
    bsp.faces.push_back(face);
    bsp.lighting.resize(5 * 5 * 4);
    BspNode node;
    node.children = {-1, -2};
    node.num_faces = 1;
    bsp.nodes.push_back(node);
    bsp.leafs.resize(2);
    bsp.leafs[1].contents = contents::Solid;
    bsp.models.push_back({});

    const auto hit = bsp.trace_lightmap({40, 24, 10}, {40, 24, -10});
    REQUIRE(hit);
    CHECK(hit->face == 0);
    CHECK(hit->point[2] == doctest::Approx(0.0f));
    CHECK(hit->luxel[0] == doctest::Approx(2.5f));
    CHECK(hit->luxel[1] == doctest::Approx(1.5f));
    CHECK_FALSE(bsp.trace_lightmap({100, 24, 10}, {100, 24, -10})); // Off the face: blocked by solid.
    CHECK_FALSE(bsp.trace_lightmap({40, 24, 10}, {50, 24, 20}));    // Never reaches the plane.
    CHECK_FALSE(bsp.trace_lightmap({40, 24, -10}, {40, 24, 10}));   // Starts inside solid.
    bool sky = true;
    CHECK(bsp.trace_lightmap({40, 24, 10}, {40, 24, -10}, &sky));
    CHECK_FALSE(sky);

    // The same face as sky: no hit, and the trace says it saw the sky.
    bsp.texinfos[0].flags = surf_flags::Sky;
    CHECK_FALSE(bsp.trace_lightmap({40, 24, 10}, {40, 24, -10}, &sky));
    CHECK(sky);
    CHECK_FALSE(bsp.trace_lightmap({100, 24, 10}, {100, 24, -10}, &sky)); // Off the face: solid, not sky.
    CHECK_FALSE(sky);
}

TEST_CASE("BSP draw order: back to front from the eye") {
    // Node 0 splits at x = 0 (front: x >= 0); its front child, node 1, splits
    // at y = 0. Leaves: 0 (x < 0), 1 (x >= 0, y >= 0), 2 (x >= 0, y < 0).
    BspFile bsp;
    bsp.planes.push_back({{1, 0, 0}, 0});
    bsp.planes.push_back({{0, 1, 0}, 0});
    BspNode root;
    root.plane = 0;
    root.children = {1, -1};
    root.num_faces = 1; // Face 0.
    BspNode inner;
    inner.plane = 1;
    inner.children = {-2, -3};
    inner.first_face = 1;
    inner.num_faces = 1; // Face 1.
    bsp.nodes = {root, inner};
    bsp.leafs.resize(3);
    bsp.faces.resize(3); // Face 2 lies on no node (as for brush entities).
    bsp.models.push_back({});

    BspDrawOrder order(bsp);
    order.update({10, 10, 0}); // In leaf 1.
    // Farthest first: leaf 0 behind the x plane, then the x plane's faces,
    // then leaf 2 behind the y plane, the y plane's faces, and the eye's leaf.
    CHECK(order.leaf_slot(0) < order.node_slot(0));
    CHECK(order.node_slot(0) < order.leaf_slot(2));
    CHECK(order.leaf_slot(2) < order.node_slot(1));
    CHECK(order.node_slot(1) < order.leaf_slot(1));
    CHECK(order.point_slot({5, 5, 0}) == order.leaf_slot(1));

    order.update({-10, 10, 0}); // In leaf 0: now the x >= 0 half is behind.
    CHECK(order.leaf_slot(1) < order.node_slot(0));
    CHECK(order.leaf_slot(2) < order.node_slot(0));
    CHECK(order.node_slot(0) < order.leaf_slot(0));

    const auto nodes = face_nodes(bsp);
    CHECK(nodes == std::vector<std::int32_t>{0, 1, -1});

    // A box across the x plane touches leaves 0 and 1 and is drawn in the
    // nearer one; a box inside leaf 2 touches only it.
    auto across = leaves_in_box(bsp, {-5, 5, 0}, {5, 10, 1});
    std::sort(across.begin(), across.end());
    CHECK(across == std::vector<std::uint32_t>{0, 1});
    CHECK(leaves_in_box(bsp, {1, -9, 0}, {2, -8, 1}) == std::vector<std::uint32_t>{2});
    CHECK(order.nearest_slot(across) == order.leaf_slot(0)); // The eye is in leaf 0 now.
    order.update({10, 10, 0});
    CHECK(order.nearest_slot(across) == order.leaf_slot(1));
}

TEST_CASE("View visibility: the eye's PVS and the frustum's sides") {
    // One node splits at x = 0: leaf 0 (x >= 0) is cluster 0, leaf 1 (x < 0)
    // cluster 1. Cluster 0 sees only itself; cluster 1 sees both.
    BspFile bsp;
    bsp.planes.push_back({{1, 0, 0}, 0});
    BspNode node;
    node.children = {-1, -2};
    bsp.nodes.push_back(node);
    bsp.leafs.resize(2);
    bsp.leafs[0].cluster = 0;
    bsp.leafs[1].cluster = 1;
    bsp.models.push_back({});
    bsp.visibility.clusters = 2;
    bsp.visibility.offsets = {{{20, 20}}, {{21, 21}}};
    bsp.visibility.data.assign(20, std::byte{0});
    bsp.visibility.data.push_back(std::byte{0x01});
    bsp.visibility.data.push_back(std::byte{0x03});

    // The identity matrix: clip space is world space, the frustum's sides x and y = +/-1.
    const std::array<float, 16> identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    ViewVisibility vis(bsp);
    vis.update({5, 0, 0}, identity); // Cluster 0.
    CHECK_FALSE(vis.sees_all_clusters());
    CHECK(vis.leaf(0));
    CHECK_FALSE(vis.leaf(1));
    CHECK(vis.cluster(-1)); // Outside the visibility data.
    const std::vector<std::uint32_t> both{1, 0};
    CHECK(vis.any_leaf(both));
    const std::vector<std::uint32_t> far_side{1};
    CHECK_FALSE(vis.any_leaf(far_side));
    vis.update({-5, 0, 0}, identity); // Cluster 1.
    CHECK(vis.leaf(0));
    CHECK(vis.leaf(1));

    CHECK(vis.box({-0.5f, -0.5f, 0}, {0.5f, 0.5f, 0}));
    CHECK(vis.box({0.9f, 0, 0}, {3, 1, 0}));       // Partly inside.
    CHECK_FALSE(vis.box({2, -1, 0}, {3, 1, 0}));   // Right of x = 1.
    CHECK_FALSE(vis.box({0, -3, 0}, {1, -1.5f, 0})); // Below y = -1.
    // One plane more (a view clipped at a water surface): z >= 4 kept.
    const std::array<float, 4> keep{0, 0, 1, -4};
    vis.update({-5, 0, 0}, identity, &keep);
    CHECK(vis.box({-0.5f, -0.5f, 5}, {0.5f, 0.5f, 6}));
    CHECK(vis.box({-0.5f, -0.5f, 3}, {0.5f, 0.5f, 4.5f})); // Partly past it.
    CHECK_FALSE(vis.box({-0.5f, -0.5f, 0}, {0.5f, 0.5f, 3.9f}));
    CHECK_FALSE(vis.box({2, -1, 5}, {3, 1, 6})); // The sides as ever.
    vis.update({-5, 0, 0}, identity); // And none again.
    CHECK(vis.box({-0.5f, -0.5f, 0}, {0.5f, 0.5f, 3.9f}));

    bsp.leafs[0].contents = contents::Solid;
    vis.update({5, 0, 0}, identity); // In solid: everything.
    CHECK(vis.sees_all_clusters());
    CHECK(vis.leaf(1));
}

TEST_CASE("View visibility: closed area portals hide the areas behind them") {
    // Leaf 0 (x >= 0, cluster 0, area 1) and leaf 1 (x < 0, cluster 1, area
    // 2), joined by portal 5. Both clusters see each other.
    BspFile bsp;
    bsp.planes.push_back({{1, 0, 0}, 0});
    BspNode node;
    node.children = {-1, -2};
    bsp.nodes.push_back(node);
    bsp.leafs.resize(2);
    bsp.leafs[0].cluster = 0;
    bsp.leafs[0].area = 1;
    bsp.leafs[1].cluster = 1;
    bsp.leafs[1].area = 2;
    bsp.models.push_back({});
    bsp.visibility.clusters = 2;
    bsp.visibility.offsets = {{{20, 20}}, {{21, 21}}};
    bsp.visibility.data.assign(20, std::byte{0});
    bsp.visibility.data.push_back(std::byte{0x03});
    bsp.visibility.data.push_back(std::byte{0x03});
    bsp.areas = {{0, 0}, {1, 0}, {1, 1}};
    BspAreaPortal to2, to1;
    to2.key = 5;
    to2.other_area = 2;
    to1.key = 5;
    to1.other_area = 1;
    bsp.area_portals = {to2, to1};
    // A door's portal, closed at the start.
    BspEntity portal;
    portal.emplace("classname", "func_areaportal");
    portal.emplace("portalnumber", "5");
    portal.emplace("StartOpen", "0");
    bsp.entities.push_back(portal);

    const std::array<float, 16> identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    ViewVisibility vis(bsp);
    CHECK_FALSE(vis.portal_open(5));
    vis.update({5, 0, 0}, identity);
    CHECK(vis.leaf(0));
    CHECK_FALSE(vis.leaf(1));
    CHECK(vis.area(1));
    CHECK_FALSE(vis.area(2));
    vis.set_portal_open(5, true);
    vis.update({5, 0, 0}, identity);
    CHECK(vis.leaf(1));
    vis.set_portal_open(5, false);
    vis.update({-5, 0, 0}, identity); // From the other side.
    CHECK(vis.leaf(1));
    CHECK_FALSE(vis.leaf(0));
}

TEST_CASE("Static prop fade: linear in the squared distance") {
    BspStaticProp prop;
    prop.fade_min = 1000;
    prop.fade_max = 2000;
    CHECK(static_prop_fade(prop, 3000) == 1.0f); // Flag unset: never fades.
    prop.flags = kStaticPropFades;
    CHECK(static_prop_fade(prop, 500) == 1.0f);
    CHECK(static_prop_fade(prop, 1000) == 1.0f);
    CHECK(static_prop_fade(prop, 2000) == 0.0f);
    CHECK(static_prop_fade(prop, 2500) == 0.0f);
    // Halfway in squared distance (1581 units) is half faded; halfway in
    // distance (1500) is still 7/12 opaque.
    CHECK(static_prop_fade(prop, std::sqrt(2.5e6f)) == doctest::Approx(0.5f));
    CHECK(static_prop_fade(prop, 1500) == doctest::Approx(7.0f / 12.0f));
    prop.fade_min = prop.fade_max; // Pops out at the distance.
    CHECK(static_prop_fade(prop, 1999) == 1.0f);
    CHECK(static_prop_fade(prop, 2000) == 0.0f);
}

TEST_CASE("BSP integration: infodecals land on world faces") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    std::size_t decals = 0, placed = 0, pieces = 0, bad_uvs = 0;
    std::map<std::string, std::size_t> unplaced_by_map;
    for (const auto& path : gfs.list_files()) {
        if (!path.ends_with(".bsp")) {
            continue;
        }
        const auto bsp = parse_bsp(*gfs.read(path));
        for (const auto& e : bsp.entities) {
            const auto cls = e.find("classname");
            const auto origin = e.find("origin");
            if (cls == e.end() || cls->second != "infodecal" || origin == e.end()) {
                continue;
            }
            Vec3 o{};
            std::sscanf(origin->second.c_str(), "%f %f %f", &o[0], &o[1], &o[2]);
            const auto result = project_decal(bsp, o, 32.0f, 32.0f);
            ++decals;
            placed += !result.empty();
            unplaced_by_map[path] += result.empty();
            pieces += result.size();
            for (const auto& p : result) {
                for (const auto& uv : p.uvs) {
                    bad_uvs += uv[0] < -0.001f || uv[0] > 1.001f || uv[1] < -0.001f || uv[1] > 1.001f;
                }
            }
        }
    }
    std::string worst;
    for (const auto& [map, n] : unplaced_by_map) {
        if (n > 0 && worst.size() < 300) {
            worst += map + " " + std::to_string(n) + ", ";
        }
    }
    MESSAGE(placed << " of " << decals << " infodecals land on a face (" << pieces << " pieces); unplaced: " << worst);
    CHECK(decals == 4609);
    CHECK(bad_uvs == 0);
    // Faces in front, faces up to 8 units behind, then displacements; the rest
    // are probably on props (PropRenderer places those) or float further off.
    // (4520 while a face with side 1 was read backwards: decals 4 to 8 units
    // in front of such a face passed as "behind" it.)
    CHECK(placed >= 4513);
}

TEST_CASE("BSP integration: 3D skyboxes are areas of their own") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    std::size_t skyboxes = 0, separate = 0;
    std::string shared;
    for (const auto& path : gfs.list_files()) {
        if (!path.ends_with(".bsp")) {
            continue;
        }
        const auto bsp = parse_bsp(*gfs.read(path));
        std::optional<Vec3> camera, start;
        for (const auto& e : bsp.entities) {
            const auto cls = e.find("classname");
            const auto origin = e.find("origin");
            if (cls == e.end() || origin == e.end()) {
                continue;
            }
            Vec3 o{};
            std::sscanf(origin->second.c_str(), "%f %f %f", &o[0], &o[1], &o[2]);
            if (cls->second == "sky_camera") {
                camera = o;
            } else if (cls->second == "info_player_start" && !start) {
                start = o;
            }
        }
        if (!camera || !start) {
            continue;
        }
        ++skyboxes;
        const auto sky_area = bsp.leafs[bsp.leaf_at(*camera)].area;
        const auto start_area = bsp.leafs[bsp.leaf_at({(*start)[0], (*start)[1], (*start)[2] + 32})].area;
        if (sky_area != start_area) {
            ++separate;
        } else if (shared.size() < 200) {
            shared += path + " ";
        }
    }
    MESSAGE(skyboxes << " maps with a 3D skybox, " << separate << " with it in an area of its own; shared: " << shared);
    CHECK(skyboxes == 42);
    CHECK(separate == skyboxes); // So "draw the sky camera's area" isolates a skybox.
}

TEST_CASE("BSP integration: every map in the real install loads") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    std::size_t maps = 0, faces = 0, triangles = 0, props = 0, missing_materials = 0, materials = 0,
                missing_props = 0;
    std::size_t brushes = 0, clusters = 0, bad_vis = 0, detail_props = 0, bad_detail_styles = 0, cubemaps = 0,
                collision_models = 0, collision_triangles = 0, world_collision = 0, primitive_faces = 0,
                bad_primitive_area = 0, disp_samples = 0, late_style_faces = 0, late_style_maps = 0;
    for (const auto& path : gfs.list_files()) {
        if (!path.ends_with(".bsp")) {
            continue;
        }
        INFO(path);
        const auto data = gfs.read(path);
        BspFile bsp;
        REQUIRE_NOTHROW(bsp = parse_bsp(*data));
        ++maps;
        REQUIRE_FALSE(bsp.models.empty());
        REQUIRE_FALSE(bsp.entities.empty());
        CHECK(bsp.entities[0].at("classname") == "worldspawn");
        const ZipArchive pak(bsp.pakfile);
        for (const auto& td : bsp.texdatas) {
            const std::string vmt = "materials/" + td.material + ".vmt";
            ++materials;
            missing_materials += !gfs.exists(vmt) && !pak.find(vmt);
        }
        for (const auto& e : pak.entries()) {
            CHECK_NOTHROW(pak.read(e));
        }
        auto area = [](const Vec3& a, const Vec3& b, const Vec3& c) {
            const Vec3 u{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
            const Vec3 w{c[0] - a[0], c[1] - a[1], c[2] - a[2]};
            const Vec3 n{u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0]};
            return 0.5 * std::sqrt(double(n[0]) * n[0] + double(n[1]) * n[1] + double(n[2]) * n[2]);
        };
        for (std::size_t f = 0; f < bsp.faces.size(); ++f) {
            BspFaceMesh mesh;
            REQUIRE_NOTHROW(mesh = build_face_mesh(bsp, f));
            triangles += mesh.indices.size() / 3;
            if (bsp.faces[f].num_primitives > 0 && bsp.faces[f].dispinfo < 0) {
                // Primitive strips must cover exactly the face polygon.
                const auto poly = bsp.face_polygon(bsp.faces[f]);
                double poly_area = 0, mesh_area = 0;
                for (std::size_t i = 2; i < poly.size(); ++i) {
                    poly_area += area(poly[0], poly[i - 1], poly[i]);
                }
                for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
                    mesh_area += area(mesh.positions[mesh.indices[i]], mesh.positions[mesh.indices[i + 1]],
                                      mesh.positions[mesh.indices[i + 2]]);
                }
                ++primitive_faces;
                // 512 of 516 match to 1%; four (ash sewer, warrens 3 and 5) lose a
                // 1.5-4% sliver, apparently dropped by the map compiler.
                bad_primitive_area += std::abs(mesh_area - poly_area) > 0.05 * poly_area + 0.01;
            }
        }
        faces += bsp.faces.size();
        // A face has eight style slots and some use more than four of them: a
        // renderer that reads four drops a light from each (the Asylum's dance
        // floor under its four stage lights).
        const auto late = static_cast<std::size_t>(std::count_if(
            bsp.faces.begin(), bsp.faces.end(), [](const BspFace& face) { return face.style_count() > 4; }));
        late_style_faces += late;
        late_style_maps += late > 0;
        props += bsp.static_props.size();
        for (const auto& m : bsp.static_prop_models) {
            missing_props += !gfs.exists(m);
        }

        brushes += bsp.brushes.size();
        detail_props += bsp.detail_props.size();
        cubemaps += bsp.cubemaps.size();
        for (const auto& d : bsp.detail_props) {
            bad_detail_styles += d.first_light_style != 0xFFFFFFFF &&
                                 std::size_t{d.first_light_style} + d.light_style_count > bsp.detail_light_styles.size();
        }
        // Every cluster decompresses and sees itself.
        clusters += static_cast<std::size_t>(bsp.visibility.clusters);
        for (std::int32_t c = 0; c < bsp.visibility.clusters; ++c) {
            std::vector<std::uint8_t> row;
            REQUIRE_NOTHROW(row = bsp.visibility.decompress(c));
            bad_vis += ((row[static_cast<std::size_t>(c) >> 3] >> (c & 7)) & 1) == 0;
        }
        collision_models += bsp.collision.size();
        for (const auto& cm : bsp.collision) {
            for (const auto& s : cm.solids) {
                for (const auto& p : s.pieces) {
                    collision_triangles += p.triangles.size();
                }
            }
        }
        world_collision += !bsp.collision.empty() && bsp.collision[0].model == 0;
        disp_samples += bsp.disp_lightmap_samples.size();
        CHECK(bsp.disp_lightmap_samples.size() == bsp.disp_lightmap_alphas.size());
    }
    MESSAGE(maps << " maps, " << faces << " faces, " << triangles << " triangles, " << props << " static props ("
                 << missing_props << " prop models missing), " << missing_materials << " of " << materials
                 << " materials missing");
    MESSAGE(brushes << " brushes, " << clusters << " visibility clusters, " << detail_props << " detail props, "
                    << cubemaps << " cubemaps, " << collision_models << " collision models with "
                    << collision_triangles << " triangles");
    CHECK(maps > 100);
    CHECK(bad_vis == 0);
    CHECK(bad_detail_styles == 0);
    CHECK(world_collision == maps);
    MESSAGE(disp_samples << " displacement lightmap samples");
    MESSAGE(primitive_faces << " faces triangulated from primitives, " << bad_primitive_area
                            << " whose area differs from the polygon");
    CHECK(bad_primitive_area == 0);
    MESSAGE(late_style_faces << " faces in " << late_style_maps << " maps use more than four light styles");
    CHECK(late_style_faces > 0);
}

TEST_CASE("BSP integration: the blood on Mercurio's door lies on the door's faces, so it moves with it") {
    auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto bsp = parse_bsp(*fs.read("maps/sm_apartment_1.bsp"));
    // door1, func_door_rotating *4; the infodecal decals/stains/bloodbgb on
    // it. The world renderer draws decal pieces on a named brush entity's
    // faces in that entity's batch, moved with it.
    const auto& door = bsp.models.at(4);
    const auto pieces = project_decal(bsp, {77.0f, 641.855f, 91.8301f}, 64, 64);
    REQUIRE_FALSE(pieces.empty());
    const bool on_door = std::any_of(pieces.begin(), pieces.end(), [&](const BspDecalPiece& p) {
        return p.face >= static_cast<std::size_t>(door.first_face) &&
               p.face < static_cast<std::size_t>(door.first_face + door.num_faces);
    });
    CHECK(on_door);
}

TEST_CASE("BSP integration: where the sky can be seen from (engine.dll's IsSkyboxVisible)") {
    const auto dir = test::game_dir();
    if (!dir) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem fs(*dir);
    const auto bsp = parse_bsp(*fs.read("maps/hw_hub_1.bsp"));
    const std::vector<bool> sky = bsp.sky_visible_leaves();
    REQUIRE(sky.size() == bsp.leafs.size());
    // hw_hub_1's alley, where the third-person camera stands under the
    // skybox's copy of the wall: the sky is seen.
    CHECK(sky[bsp.leaf_at({-1856.21f, -2097.83f, -54.45f})]);
    // Inside the alley's wall (a leaf without a cluster): it is not, so the
    // original draws neither sky there.
    const std::size_t solid = bsp.leaf_at({-1735.0f, -1863.0f, 85.0f});
    CHECK(bsp.leafs[solid].cluster < 0);
    CHECK_FALSE(sky[solid]);
    std::size_t marked = 0;
    for (const bool s : sky) {
        marked += s ? 1 : 0;
    }
    MESSAGE(marked << " of " << sky.size() << " leaves see the sky");
    CHECK(marked > 0);
    CHECK(marked < sky.size());
}

// The Unofficial Patch's bats (la_ventruetower_3): "-96, 1232, -128".
TEST_CASE("BSP entities: three numbers set apart by commas are read as by spaces, and no other text with commas") {
    const auto entities = parse_bsp_entity_pairs(
        "{ \"origin\" \"-96, 1232, -128\" \"angles\" \"0 90 0\" \"levels\" \"1, 2, 3, 4\" "
        "\"OnTrigger\" \"door,Open,,0,-1,,\" }");
    REQUIRE(entities.size() == 1);
    REQUIRE(entities[0].size() == 4);
    CHECK(entities[0][0].second == "-96 1232 -128");
    CHECK(entities[0][1].second == "0 90 0");
    CHECK(entities[0][2].second == "1, 2, 3, 4");
    CHECK(entities[0][3].second == "door,Open,,0,-1,,");
}
