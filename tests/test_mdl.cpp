#include "openbl/anim/animation.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/formats/vtx.hpp"
#include "openbl/render/mesh_util.hpp"
#include "openbl/render/shipped_bumps.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "test_support.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>

using namespace openbl;
using namespace openbl::formats;

namespace {

// Little-endian byte buffer with patchable fields.
struct Buf {
    std::vector<std::byte> d;

    std::size_t size() const { return d.size(); }
    void grow(std::size_t n) { d.resize(std::max(d.size(), n)); }
    void put(std::size_t at, const void* src, std::size_t n) {
        grow(at + n);
        std::memcpy(d.data() + at, src, n);
    }
    void i32(std::size_t at, std::int32_t v) { put(at, &v, 4); }
    void u16(std::size_t at, std::uint16_t v) { put(at, &v, 2); }
    void u8(std::size_t at, std::uint8_t v) { put(at, &v, 1); }
    void f32(std::size_t at, float v) { put(at, &v, 4); }
    std::size_t str(const std::string& s) {
        const std::size_t at = d.size();
        put(at, s.c_str(), s.size() + 1);
        return at;
    }
};

// Builds a one-triangle model with the given vertex format.
std::vector<std::byte> build_mdl(MdlVertexFormat format) {
    Buf b;
    b.grow(0x1a8);
    b.put(0, "IDST", 4);
    b.i32(4, kMdlVersion);
    b.i32(8, 0x1234);
    b.put(0x0c, "test/tri.mdl", 12);
    b.f32(0xc0, 10.0f);

    const std::size_t bone = 0x1a8;
    b.i32(0xf0, 1);
    b.i32(0xf4, static_cast<std::int32_t>(bone));
    b.grow(bone + 160);
    b.i32(bone + 4, -1);
    b.f32(bone + 0x20, 1.0f);
    b.f32(bone + 0x38, 1.0f); // quaternion w
    b.f32(bone + 0x58, 1.0f);
    b.f32(bone + 0x58 + 20, 1.0f);
    b.f32(bone + 0x58 + 40, 1.0f);

    const std::size_t part = bone + 160;
    const std::size_t model = part + 16;
    const std::size_t mesh = model + 224;
    const std::size_t verts = mesh + 60;
    b.i32(0x140, 1);
    b.i32(0x144, static_cast<std::int32_t>(part));
    b.grow(verts);
    b.i32(part + 4, 1);
    b.i32(part + 8, 1);
    b.i32(part + 12, 16);
    b.put(model, "tri.smd", 8);
    b.i32(model + 0x88, 1);
    b.i32(model + 0x8c, 224);
    b.i32(model + 0x90, 3);
    b.i32(model + 0x94, 224 + 60);
    b.i32(model + 0x9c, static_cast<std::int32_t>(format));
    b.i32(mesh + 4, -224);
    b.i32(mesh + 8, 3);

    const float px[3] = {0.0f, 4.0f, 0.0f};
    const float py[3] = {0.0f, 0.0f, 2.0f};
    switch (format) {
    case MdlVertexFormat::Float:
        for (std::size_t i = 0; i < 3; ++i) {
            const std::size_t v = verts + 44 * i;
            b.u8(v, 255);
            b.f32(v + 12, px[i]);
            b.f32(v + 16, py[i]);
            b.f32(v + 20, 1.0f);
            b.f32(v + 32, 1.0f); // normal +z
            b.f32(v + 36, 0.5f);
            b.f32(v + 40, 0.25f);
        }
        break;
    case MdlVertexFormat::Quantized16:
        b.f32(model + 0xa0, -1.0f); // origin
        b.f32(model + 0xac, 5.0f / 65535.0f);
        b.f32(model + 0xb0, 3.0f / 65535.0f);
        b.f32(model + 0xb4, 1.0f);
        for (std::size_t i = 0; i < 3; ++i) {
            const std::size_t v = verts + 12 * i;
            b.u16(v, static_cast<std::uint16_t>(std::lround((px[i] + 1.0f) / 5.0f * 65535.0f)));
            b.u16(v + 2, static_cast<std::uint16_t>(std::lround(py[i] / 3.0f * 65535.0f)));
            b.u16(v + 6, 12);
            b.u16(v + 8, 65535);
        }
        break;
    case MdlVertexFormat::Quantized8:
        b.f32(model + 0xa0, -2.0f); // The box's least corner...
        b.f32(model + 0xa8, 1.0f);
        b.f32(model + 0xac, 8.0f);  // ...and its size.
        b.f32(model + 0xb0, 2.0f);
        b.f32(model + 0xb4, 3.0f);
        for (std::size_t i = 0; i < 3; ++i) {
            const std::size_t v = verts + 8 * i;
            b.u8(v, static_cast<std::uint8_t>(std::lround((px[i] + 2.0f) / 8.0f * 255.0f)));
            b.u8(v + 1, static_cast<std::uint8_t>(std::lround(py[i] / 2.0f * 255.0f)));
            b.u8(v + 2, 255);
            b.u8(v + 3, 7);
        }
        break;
    }

    const std::size_t tex = b.size();
    b.grow(tex + 20);
    b.i32(0x124, 1);
    b.i32(0x128, static_cast<std::int32_t>(tex));
    const std::size_t tex_name = b.str("tri_skin");
    b.i32(tex, static_cast<std::int32_t>(tex_name - tex));
    const std::size_t dirs = b.size();
    b.grow(dirs + 4);
    b.i32(0x12c, 1);
    b.i32(0x130, static_cast<std::int32_t>(dirs));
    b.i32(dirs, static_cast<std::int32_t>(b.str("models/test/")));
    const std::size_t skins = b.size();
    b.u16(skins, 0);
    b.i32(0x134, 1);
    b.i32(0x138, 1);
    b.i32(0x13c, static_cast<std::int32_t>(skins));
    // Animation scales: 1/256 per position unit, 1/32768 per quaternion component.
    for (std::size_t k = 0; k < 3; ++k) {
        b.f32(bone + 0x3c + 4 * k, 1.0f / 256.0f);
    }
    for (std::size_t k = 0; k < 4; ++k) {
        b.f32(bone + 0x48 + 4 * k, 1.0f / 32768.0f);
    }

    // One 3-frame animation: position x runs 1.0, 2.0, (2.0 repeated); rotation z
    // is a constant 0.5; every other channel keeps the bone default.
    const std::size_t anim = b.size();
    b.grow(anim + 72 + 32);
    b.i32(0x108, 1);
    b.i32(0x10c, static_cast<std::int32_t>(anim));
    b.f32(anim + 4, 30.0f);
    b.i32(anim + 8, 1);
    b.i32(anim + 12, 3);
    b.i32(anim + 48, 72);
    const std::size_t record = anim + 72;
    b.f32(record, 1.0f);
    const std::size_t pos_x = b.size();
    b.u8(pos_x, 2); // valid
    b.u8(pos_x + 1, 3); // total
    b.u16(pos_x + 2, 256);
    b.u16(pos_x + 4, 512);
    const std::size_t rot_z = b.size();
    b.u8(rot_z, 1);
    b.u8(rot_z + 1, 3);
    b.u16(rot_z + 2, 16384);
    b.i32(record + 4, static_cast<std::int32_t>(pos_x - record));
    b.i32(record + 4 + 4 * 5, static_cast<std::int32_t>(rot_z - record));

    const std::size_t seq = b.size();
    b.grow(seq + 764);
    b.i32(0x110, 1);
    b.i32(0x114, static_cast<std::int32_t>(seq));
    b.i32(seq + 8, 1);
    b.i32(seq + 12, -1);
    b.i32(seq + 16, 1);
    b.i32(seq + 52, 2);
    b.i32(seq + 56, 0);
    b.u16(seq + 56 + 2 * 16, 0); // grid [1][0]
    b.i32(seq + 572, 2);
    b.i32(seq + 576, 1);
    b.i32(seq + 580, 0);
    b.i32(seq + 584, -1);
    b.f32(seq + 588, -45.0f);
    b.f32(seq + 596, 45.0f);
    b.f32(seq + 612, 0.2f);
    b.f32(seq + 616, 0.3f);

    // One event, one movement piece, one melee hit, one pose parameter.
    const std::size_t event = b.size();
    b.grow(event + 76);
    b.i32(seq + 20, 1);
    b.i32(seq + 24, static_cast<std::int32_t>(event - seq));
    b.f32(event, 0.5f);
    b.i32(event + 4, 5001);
    b.put(event + 12, "4", 2);
    const std::size_t movement = b.size();
    b.grow(movement + 44);
    b.i32(anim + 16, 1);
    b.i32(anim + 20, static_cast<std::int32_t>(movement - anim));
    b.i32(movement, 2);
    b.i32(movement + 4, motion_flags::X | 0x1000);
    b.f32(movement + 20, 1.0f);
    b.f32(movement + 32, 8.0f);
    const std::size_t sweep = b.size();
    b.grow(sweep + 24 + 188);
    const std::size_t hit = sweep + 24;
    b.i32(seq + 700, 1);
    b.i32(seq + 704, static_cast<std::int32_t>(sweep - seq));
    b.i32(seq + 708, 1);
    b.i32(seq + 712, static_cast<std::int32_t>(hit - seq));
    b.f32(sweep + 20, 3.0f);
    b.f32(hit, 0.25f);
    b.f32(hit + 4, 0.5f);
    b.f32(hit + 12, 15.0f);
    const std::size_t pose = b.size();
    b.grow(pose + 20);
    b.i32(0x180, 1);
    b.i32(0x184, static_cast<std::int32_t>(pose));
    b.f32(pose + 8, -45.0f);
    b.f32(pose + 12, 45.0f);

    // Rig: one hitbox, one attachment, one flex driven by "controller * 0.5",
    // one mouth, one IK chain with one link.
    const std::size_t hset = b.size();
    b.grow(hset + 12 + 32);
    b.i32(0x100, 1);
    b.i32(0x104, static_cast<std::int32_t>(hset));
    b.i32(hset + 4, 1);
    b.i32(hset + 8, 12);
    b.i32(hset + 12 + 4, 1); // group: head
    b.f32(hset + 12 + 20, 2.0f);
    const std::size_t attach = b.size();
    b.grow(attach + 60);
    b.i32(0x148, 1);
    b.i32(0x14c, static_cast<std::int32_t>(attach));
    b.f32(attach + 12 + 12, 4.0f); // translation x
    const std::size_t flex_desc = b.size();
    b.grow(flex_desc + 4 + 20 + 12 + 3 * 8 + 20 + 16 + 28);
    const std::size_t controller = flex_desc + 4;
    const std::size_t rule = controller + 20;
    const std::size_t mouth = rule + 12 + 24;
    const std::size_t chain = mouth + 20;
    b.i32(0x158, 1);
    b.i32(0x15c, static_cast<std::int32_t>(flex_desc));
    b.i32(0x160, 1);
    b.i32(0x164, static_cast<std::int32_t>(controller));
    b.f32(controller + 16, 1.0f);
    b.i32(0x168, 1);
    b.i32(0x16c, static_cast<std::int32_t>(rule));
    b.i32(rule + 4, 3);
    b.i32(rule + 8, 12);
    b.i32(rule + 12, 2);
    b.i32(rule + 20, 1);
    b.f32(rule + 24, 0.5f);
    b.i32(rule + 28, 6);
    b.i32(rule + 32, 0x5a5a5a5a); // Leftover bytes in an operator's value field.
    b.i32(0x178, 1);
    b.i32(0x17c, static_cast<std::int32_t>(mouth));
    b.f32(mouth + 8, -1.0f);
    b.i32(0x170, 1);
    b.i32(0x174, static_cast<std::int32_t>(chain));
    b.i32(chain + 8, 1);
    b.i32(chain + 12, 16);
    b.i32(0x188, static_cast<std::int32_t>(b.str("metal")));

    // "smile" moves two vertices of the mesh (packed flex format 2). Normal
    // table code 0 is -z and 5313 * 12 is +z.
    b.i32(model + 0xc0, 2);
    const std::size_t mesh_flex = b.size();
    b.grow(mesh_flex + 32 + 16);
    b.i32(mesh + 16, 1);
    b.i32(mesh + 20, static_cast<std::int32_t>(mesh_flex - mesh));
    b.f32(mesh_flex + 8, 1.0f);
    b.i32(mesh_flex + 20, 2);
    b.i32(mesh_flex + 24, 32);
    const std::size_t flex_vert = mesh_flex + 32;
    b.u16(flex_vert, 2);
    b.u16(flex_vert + 2, 5313 * 12);
    b.u8(flex_vert + 6, 64);  // 2 units up
    b.u8(flex_vert + 7, 128); // normal delta of length 1, down
    b.u16(flex_vert + 8, 1);
    b.u16(flex_vert + 12, 5313 * 12);
    b.u8(flex_vert + 14, 16); // 0.5 units down (direction code 0)

    // Cloth: one piece whose particles are vertices 1 (attached) and 2, one
    // constraint between them, and one collision capsule.
    const std::size_t cloth_table = b.size();
    const std::size_t cloth = cloth_table + 4;
    const std::size_t cloth_arrays = cloth + 136;
    const std::size_t capsule = cloth_arrays + 20;
    const std::size_t sphere = capsule + 36;
    b.grow(sphere + 20);
    b.i32(model + 0xc8, 1);
    b.i32(model + 0xcc, static_cast<std::int32_t>(cloth_table - model));
    b.i32(cloth_table, static_cast<std::int32_t>(cloth - model));
    b.f32(cloth, 2.0f);
    const std::int32_t cloth_header[] = {2, 1, 1, 92, 1, 1, 0, 96, 0, 0, 112, 0, 112, 0, 0, 112, 0, 112, 2, 112};
    for (std::size_t k = 0; k < std::size(cloth_header); ++k) {
        b.i32(cloth + 4 + 4 * k, cloth_header[k]);
    }
    b.u16(cloth + 92, 1);
    b.u16(cloth + 94, 2);
    b.u16(cloth + 98, 1); // constraint: particles 0 and 1
    b.f32(cloth + 104, -1.0f);
    b.f32(cloth + 108, 16.0f);
    b.i32(mesh + 48, static_cast<std::int32_t>(cloth_arrays - mesh));
    b.i32(mesh + 52, static_cast<std::int32_t>(cloth_arrays + 4 - mesh));
    b.i32(mesh + 56, static_cast<std::int32_t>(cloth_arrays + 12 - mesh));
    b.u8(cloth_arrays, 255); // vertex 0 is skinned, 1 and 2 are cloth
    b.u16(cloth_arrays + 8, 1);
    b.u16(cloth_arrays + 14, 2);
    b.u16(cloth_arrays + 16, 3);
    b.i32(model + 0xd0, 1);
    b.i32(model + 0xd4, static_cast<std::int32_t>(capsule - model));
    b.f32(capsule + 8, 1.5f);
    b.f32(capsule + 32, 3.0f);
    b.i32(model + 0xd8, 1); // and one sphere: radius 2.5 at z 4
    b.i32(model + 0xdc, static_cast<std::int32_t>(sphere - model));
    b.f32(sphere + 4, 2.5f);
    b.f32(sphere + 16, 4.0f);

    const std::size_t include = b.size();
    b.grow(include + 116);
    b.i32(0x194, 1);
    b.i32(0x198, static_cast<std::int32_t>(include));

    b.i32(anim, static_cast<std::int32_t>(b.str("@idle") - anim));
    b.i32(seq, static_cast<std::int32_t>(b.str("idle") - seq));
    b.i32(seq + 4, static_cast<std::int32_t>(b.str("ACT_IDLE") - seq));
    b.i32(include, static_cast<std::int32_t>(b.str("Models\\Shared\\Anims.mdl") - include));
    b.i32(hit + 120, static_cast<std::int32_t>(b.str("ACT_KNOCKBACK_SMALL_HIGH_BACK") - hit));
    b.i32(pose, static_cast<std::int32_t>(b.str("aim_yaw") - pose));
    b.i32(hset, static_cast<std::int32_t>(b.str("default") - hset));
    b.i32(attach, static_cast<std::int32_t>(b.str("mouth") - attach));
    b.i32(flex_desc, static_cast<std::int32_t>(b.str("smile") - flex_desc));
    b.i32(controller, static_cast<std::int32_t>(b.str("mouth") - controller));
    b.i32(controller + 4, static_cast<std::int32_t>(b.str("smile") - controller));
    b.i32(chain, static_cast<std::int32_t>(b.str("rhand") - chain));
    b.i32(bone, static_cast<std::int32_t>(b.str("root") - bone));
    b.i32(part, static_cast<std::int32_t>(b.str("body") - part));
    b.i32(0x8c, static_cast<std::int32_t>(b.size()));
    return b.d;
}

std::vector<std::byte> build_vtx(std::uint8_t group_flags) {
    Buf b;
    b.i32(0, kVtxVersion);
    b.i32(0x10, 0x1234);
    b.i32(0x14, 1);
    b.i32(0x1c, 1);
    b.i32(0x20, 0x24);
    b.i32(0x24, 1); // body part: 1 model
    b.i32(0x28, 8);
    b.i32(0x2c, 1); // model: 1 lod
    b.i32(0x30, 8);
    b.i32(0x34, 1); // lod: 1 mesh
    b.i32(0x38, 12);
    b.u16(0x40, 1); // mesh: 1 strip group
    b.i32(0x44, 8);
    const std::size_t g = 0x48;
    const std::size_t record = (group_flags & vtx_flags::CompactVertices) ? 2 : 12;
    const std::size_t verts = g + 20 + 16;
    const std::size_t indices = verts + 3 * record;
    b.u16(g, 3);
    b.u16(g + 2, 3);
    b.u16(g + 4, 1);
    b.u8(g + 6, group_flags);
    b.i32(g + 8, static_cast<std::int32_t>(verts - g));
    b.i32(g + 12, static_cast<std::int32_t>(indices - g));
    b.i32(g + 16, 20);
    b.u16(g + 20, 3); // strip: 3 indices at 0, 3 vertices at 0
    b.u16(g + 24, 3);
    const std::uint16_t refs[3] = {2, 0, 1};
    for (std::size_t i = 0; i < 3; ++i) {
        b.u16(verts + record * i, 0xAAAA); // bone palette bytes for full records
        b.u16(verts + record * i + record - 2, refs[i]);
        b.u16(indices + 2 * i, static_cast<std::uint16_t>(i));
    }
    return b.d;
}

// Tolerance covers 8-bit quantization (4 / 127.5 units per step).
void check_triangle(const MdlModel& m) {
    REQUIRE(m.vertices.size() == 3);
    CHECK(std::abs(m.vertices[1].position[0] - 4.0f) < 0.02f);
    CHECK(std::abs(m.vertices[2].position[1] - 2.0f) < 0.02f);
    CHECK(std::abs(m.vertices[0].position[0]) < 0.02f);
}

} // namespace

TEST_CASE("MDL float vertices") {
    const auto mdl = parse_mdl(build_mdl(MdlVertexFormat::Float));
    CHECK(mdl.name == "test/tri.mdl");
    CHECK(mdl.checksum == 0x1234);
    REQUIRE(mdl.bones.size() == 1);
    CHECK(mdl.bones[0].name == "root");
    CHECK(mdl.bones[0].parent == -1);
    CHECK(mdl.bones[0].quaternion[3] == 1.0f);
    CHECK(mdl.bones[0].pose_to_bone[2][2] == 1.0f);
    CHECK(mdl.textures == std::vector<std::string>{"tri_skin"});
    CHECK(mdl.texture_dirs == std::vector<std::string>{"models/test/"});
    CHECK(mdl.texture_for(0) == 0);
    CHECK(mdl.texture_for(1) == -1);
    REQUIRE(mdl.body_parts.size() == 1);
    CHECK(mdl.body_parts[0].name == "body");
    const auto& model = mdl.body_parts[0].models.at(0);
    CHECK(model.name == "tri.smd");
    check_triangle(model);
    CHECK(model.vertices[0].has_normal);
    CHECK(model.vertices[0].normal[2] == 1.0f);
    CHECK(model.vertices[0].uv[1] == 0.25f);
    CHECK(model.vertices[0].weights[0] == 255);
}

TEST_CASE("MDL quantized vertices") {
    const auto q16 = parse_mdl(build_mdl(MdlVertexFormat::Quantized16));
    const auto& m16 = q16.body_parts[0].models[0];
    CHECK(m16.vertex_format == MdlVertexFormat::Quantized16);
    check_triangle(m16);
    // Code 12 = table index 1: the first point of ring 1 (azimuth 0).
    CHECK(m16.vertices[0].packed_normal == 12);
    REQUIRE(m16.vertices[0].has_normal);
    CHECK(m16.vertices[0].normal[0] == doctest::Approx(std::sin(3.14159265 / 64)));
    CHECK(m16.vertices[0].normal[1] == doctest::Approx(0.0f));
    CHECK(m16.vertices[0].normal[2] == doctest::Approx(-std::cos(3.14159265 / 64)));
    CHECK(m16.vertices[0].uv[0] == 1.0f);
    CHECK(m16.vertices[0].position[2] == doctest::Approx(0.0f));

    const auto q8 = parse_mdl(build_mdl(MdlVertexFormat::Quantized8));
    const auto& m8 = q8.body_parts[0].models[0];
    check_triangle(m8);
    CHECK(m8.vertices[0].position[2] == doctest::Approx(4.0f)); // A byte of 255: the box's far side.
    CHECK(m8.quant_origin == std::array<float, 3>{-2.0f, 0.0f, 1.0f});
    CHECK(m8.quant_scale == std::array<float, 3>{8.0f, 2.0f, 3.0f});
    CHECK(m8.vertices[0].packed_normal == 7);
    // Index 7 = ring 1 (8 points), seventh point: azimuth 270 degrees.
    REQUIRE(m8.vertices[0].has_normal);
    CHECK(m8.vertices[0].normal[1] == doctest::Approx(-std::sin(3.14159265 / 12)));
    CHECK(m8.vertices[0].normal[0] == doctest::Approx(0.0f).epsilon(1e-5));

    CHECK(mdl_normal_table(64).size() == 5314);
    CHECK(mdl_normal_table(12).size() == 202);
    for (const auto& n : mdl_normal_table(64)) {
        CHECK(std::abs(n[0] * n[0] + n[1] * n[1] + n[2] * n[2] - 1.0f) < 1e-5f);
    }
}

TEST_CASE("MDL animations, sequences and include models") {
    const auto mdl = parse_mdl(build_mdl(MdlVertexFormat::Float));
    REQUIRE(mdl.animations.size() == 1);
    CHECK(mdl.animations[0].name == "@idle");
    CHECK(mdl.animations[0].frame_count == 3);
    CHECK(mdl.animations[0].fps == 30.0f);
    REQUIRE(mdl.sequences.size() == 1);
    CHECK(mdl.sequences[0].label == "idle");
    CHECK(mdl.sequences[0].activity_name == "ACT_IDLE");
    CHECK((mdl.sequences[0].flags & sequence_flags::Looping) != 0);
    CHECK(mdl.sequences[0].animation == 0);

    const auto& seq = mdl.sequences[0];
    CHECK(seq.grid == std::array<std::int32_t, 2>{2, 1});
    CHECK(seq.blend_animations == std::vector<std::int32_t>{0, 0});
    CHECK(seq.blend(1, 0) == 0);
    CHECK(seq.blend_param[0] == 0);
    CHECK(seq.blend_end[0] == 45.0f);
    CHECK(seq.fade_out == doctest::Approx(0.3f));
    REQUIRE(seq.events.size() == 1);
    CHECK(seq.events[0].cycle == 0.5f);
    CHECK(seq.events[0].id == 5001);
    CHECK(seq.events[0].options == "4");
    REQUIRE(seq.melee_sweep.size() == 1);
    CHECK(seq.melee_sweep[0][5] == 3.0f);
    REQUIRE(seq.melee_hits.size() == 1);
    CHECK(seq.melee_hits[0].end_cycle == 0.5f);
    CHECK(seq.melee_hits[0].value == 15.0f);
    CHECK(seq.melee_hits[0].reactions[0] == "ACT_KNOCKBACK_SMALL_HIGH_BACK");
    CHECK(seq.melee_hits[0].reactions[1].empty());
    REQUIRE(mdl.pose_parameters.size() == 1);
    CHECK(mdl.pose_parameters[0].name == "aim_yaw");
    CHECK(mdl.pose_parameters[0].start == -45.0f);
    REQUIRE(mdl.animations[0].movements.size() == 1);
    CHECK(mdl.animations[0].movements[0].end_frame == 2);
    CHECK((mdl.animations[0].movements[0].flags & motion_flags::X) != 0);
    CHECK(mdl.animations[0].movements[0].displacement[0] == 8.0f);

    CHECK(mdl.surface_prop == "metal");
    REQUIRE(mdl.hitbox_sets.size() == 1);
    CHECK(mdl.hitbox_sets[0].name == "default");
    REQUIRE(mdl.hitbox_sets[0].hitboxes.size() == 1);
    CHECK(mdl.hitbox_sets[0].hitboxes[0].group == 1);
    CHECK(mdl.hitbox_sets[0].hitboxes[0].max[0] == 2.0f);
    REQUIRE(mdl.attachments.size() == 1);
    CHECK(mdl.attachments[0].name == "mouth");
    CHECK(mdl.attachments[0].local[0][3] == 4.0f);
    CHECK(mdl.flex_names == std::vector<std::string>{"smile"});
    REQUIRE(mdl.flex_controllers.size() == 1);
    CHECK(mdl.flex_controllers[0].type == "mouth");
    CHECK(mdl.flex_controllers[0].max == 1.0f);
    REQUIRE(mdl.flex_rules.size() == 1);
    REQUIRE(mdl.flex_rules[0].ops.size() == 3);
    CHECK(mdl.flex_rules[0].ops[0].kind == MdlFlexOp::Controller);
    CHECK(mdl.flex_rules[0].ops[1].value == 0.5f);
    CHECK(mdl.flex_rules[0].ops[2].kind == MdlFlexOp::Mul);
    const auto& mesh_flexes = mdl.body_parts[0].models[0].meshes[0].flexes;
    REQUIRE(mesh_flexes.size() == 1);
    CHECK(mesh_flexes[0].targets[1] == 1.0f);
    REQUIRE(mesh_flexes[0].vertices.size() == 2);
    CHECK(mesh_flexes[0].vertices[0].index == 2);
    CHECK(mesh_flexes[0].vertices[0].delta[2] == doctest::Approx(2.0f));
    CHECK(mesh_flexes[0].vertices[0].normal_delta[2] == doctest::Approx(-1.0f));
    CHECK(mesh_flexes[0].vertices[1].index == 1);
    CHECK(mesh_flexes[0].vertices[1].delta[2] == doctest::Approx(-0.5f));
    CHECK(mesh_flexes[0].vertices[1].normal_delta[2] == 0.0f);
    const auto& rig_model = mdl.body_parts[0].models[0];
    CHECK(rig_model.meshes[0].cloth_piece == std::vector<std::uint8_t>{255, 0, 0});
    CHECK(rig_model.meshes[0].cloth_particle == std::vector<std::uint16_t>{0, 0, 1});
    CHECK(rig_model.meshes[0].cloth_slot == std::vector<std::uint16_t>{0, 2, 3});
    REQUIRE(rig_model.cloth.size() == 1);
    const auto& rig_cloth = rig_model.cloth[0];
    CHECK(rig_cloth.parameter == 2.0f);
    CHECK(rig_cloth.particles == std::vector<std::uint16_t>{1, 2});
    CHECK(rig_cloth.attached_particles == 1);
    REQUIRE(rig_cloth.constraints.size() == 1);
    CHECK(rig_cloth.constraints[0].b == 1);
    CHECK(rig_cloth.constraints[0].weight_b == -1.0f);
    CHECK(rig_cloth.constraints[0].rest_length_squared == 16.0f);
    CHECK(rig_cloth.vertex_data.size() == 2);
    REQUIRE(rig_model.cloth_capsules.size() == 1);
    CHECK(rig_model.cloth_capsules[0].radius == 1.5f);
    CHECK(rig_model.cloth_capsules[0].end[2] == 3.0f);
    REQUIRE(rig_model.cloth_spheres.size() == 1);
    CHECK(rig_model.cloth_spheres[0].bone == 0);
    CHECK(rig_model.cloth_spheres[0].radius == 2.5f);
    CHECK(rig_model.cloth_spheres[0].centre == std::array<float, 3>{0.0f, 0.0f, 4.0f});
    REQUIRE(mdl.mouths.size() == 1);
    CHECK(mdl.mouths[0].forward[1] == -1.0f);
    REQUIRE(mdl.ik_chains.size() == 1);
    CHECK(mdl.ik_chains[0].name == "rhand");
    CHECK(mdl.ik_chains[0].links.size() == 1);
    CHECK(mdl.include_models == std::vector<std::string>{"models/shared/anims.mdl"});
    CHECK(mdl.bones[0].position_scale[0] == doctest::Approx(1.0f / 256.0f));

    const auto f0 = mdl.sample_animation(0, 0);
    const auto f1 = mdl.sample_animation(0, 1);
    const auto f2 = mdl.sample_animation(0, 2);
    REQUIRE(f0.size() == 1);
    // Positions are offsets from the bind position (x = 1.0 for this bone).
    CHECK(f0[0].position[0] == doctest::Approx(2.0f));
    CHECK(f1[0].position[0] == doctest::Approx(3.0f));
    CHECK(f2[0].position[0] == doctest::Approx(3.0f)); // last value repeats
    CHECK(f0[0].position[1] == 0.0f);                  // bone default
    CHECK(f0[0].rotation[2] == doctest::Approx(0.5f)); // rotations are absolute
    CHECK(f0[0].rotation[3] == 1.0f);                  // default quaternion w
    CHECK(mdl.sample_animation(0, 99)[0].position[0] == doctest::Approx(3.0f)); // clamped
    CHECK_THROWS_AS(mdl.sample_animation(1, 0), FormatError);
}

TEST_CASE("MDL world and skinning transforms") {
    // Root at the origin; child 10 units along x, rotated 90 degrees about z;
    // grandchild flagged to rotate relative to the root.
    std::vector<MdlBone> bones(3);
    const float s = std::sqrt(0.5f);
    bones[0].parent = -1;
    bones[0].quaternion = {0, 0, 0, 1};
    bones[1].parent = 0;
    bones[1].position = {10, 0, 0};
    bones[1].quaternion = {0, 0, s, s};
    bones[2].parent = 1;
    bones[2].position = {5, 0, 0};
    bones[2].quaternion = {0, 0, 0, 1};
    for (auto& b : bones) {
        b.pose_to_bone = {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}}};
    }

    auto world = mdl_world_transforms(bones, mdl_bind_pose(bones));
    // The child's rotation turns the grandchild's offset onto +y.
    CHECK(world[2][0][3] == doctest::Approx(10.0f));
    CHECK(world[2][1][3] == doctest::Approx(5.0f));
    CHECK(world[2][0][0] == doctest::Approx(0.0f).epsilon(1e-6)); // inherits the 90 degree turn

    bones[2].flags = bone_flags::RotationRelativeToRoot;
    world = mdl_world_transforms(bones, mdl_bind_pose(bones));
    CHECK(world[2][1][3] == doctest::Approx(5.0f)); // position still follows the parent
    CHECK(world[2][0][0] == doctest::Approx(1.0f)); // rotation ignores the parent's turn
    // And the root's: a flagged bone's rotation is the model's own, not
    // Bip01's (the root turned 90 degrees about z leaves it unturned).
    bones[0].quaternion = {0, 0, s, s};
    world = mdl_world_transforms(bones, mdl_bind_pose(bones));
    CHECK(world[2][0][0] == doctest::Approx(1.0f));
    CHECK(world[2][1][0] == doctest::Approx(0.0f).epsilon(1e-6));
    CHECK(world[2][0][3] == doctest::Approx(-5.0f)); // Placed by both turns: (0, 10) + (-5, 0).
    CHECK(world[2][1][3] == doctest::Approx(10.0f));
    bones[0].quaternion = {0, 0, 0, 1};
    world = mdl_world_transforms(bones, mdl_bind_pose(bones));

    const auto skin = mdl_skinning_matrices(bones, world);
    CHECK(skin[1][0][3] == doctest::Approx(10.0f));
    CHECK_THROWS_AS(mdl_world_transforms(bones, {}), FormatError);
}

TEST_CASE("MDL: a bone is found by its name, and where its spaces were changed") {
    std::vector<MdlBone> bones(4);
    bones[0].name = "Bip01";
    bones[1].name = "Bip01 LxHand"; // The Unofficial Patch's Andrei.
    bones[2].name = "Bip01 RxHand";
    bones[3].name = "Bip01 Spine2";
    CHECK(mdl_bone_named(bones, "Bip01 R Hand") == 2u);
    CHECK(mdl_bone_named(bones, "bip01 l hand") == 1u);
    CHECK(mdl_bone_named(bones, "BIP01 SPINE2") == 3u);
    CHECK_FALSE(mdl_bone_named(bones, "Bip01 Footsteps"));
    CHECK_FALSE(mdl_bone_named(bones, "Bip01 Spine1"));
    // The name itself comes first.
    bones.push_back(bones[0]);
    bones[4].name = "Bip01 R Hand";
    CHECK(mdl_bone_named(bones, "Bip01 R Hand") == 4u);
}

TEST_CASE("MDL integration: a flagged spine's animated rotation is the model's own") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    // Spine1's rotation is the model's own (client.dll 0x1008a9f9, the bone
    // chain), not laid over Bip01's. The claws' heavy attack, which every
    // claw combo ends on (the war form's), spins Bip01 about 160 degrees:
    // laid over that too, the spine turned 175 degrees from the pelvis, the
    // upper body wrung round; taken as the model's own, at most about 72.
    const auto angle = [](const MdlMatrix& a, const MdlMatrix& b) {
        float trace = 0.0f;
        for (std::size_t i = 0; i < 3; ++i) {
            for (std::size_t k = 0; k < 3; ++k) {
                trace += a[k][i] * b[k][i];
            }
        }
        return std::acos(std::clamp((trace - 1.0f) / 2.0f, -1.0f, 1.0f)) * 57.29578f;
    };
    const MdlFile mdl = parse_mdl(*gfs.read("models/character/shared/male/claws.mdl"));
    std::size_t pelvis = 0, spine1 = 0, heavy = mdl.sequences.size();
    for (std::size_t b = 0; b < mdl.bones.size(); ++b) {
        pelvis = iequals(mdl.bones[b].name, "Bip01 Pelvis") ? b : pelvis;
        spine1 = iequals(mdl.bones[b].name, "Bip01 Spine1") ? b : spine1;
    }
    for (std::size_t s = 0; s < mdl.sequences.size(); ++s) {
        heavy = iequals(mdl.sequences[s].label, "claws_attack_heavy") ? s : heavy;
    }
    REQUIRE(spine1 > 0);
    REQUIRE(heavy < mdl.sequences.size());
    CHECK((mdl.bones[spine1].flags & bone_flags::RotationRelativeToRoot) != 0);
    const MdlMatrix identity{{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}}};
    float spin = 0.0f, twist = 0.0f;
    for (int k = 0; k <= 20; ++k) {
        const auto pose = anim::sample_sequence(mdl, heavy, static_cast<float>(k) / 20.0f, {});
        const auto world = mdl_world_transforms(mdl.bones, pose);
        spin = std::max(spin, angle(world[0], identity));
        twist = std::max(twist, angle(world[pelvis], world[spine1]));
    }
    CHECK(spin > 150.0f);
    CHECK(twist < 80.0f);

    // The bind pose chains every bone through its parent: the flagged
    // spine's bind rotation is its parent's (the file's inverse bind
    // matrices are that chain's), unlike its animated ones.
    for (const char* path : {"models/character/npc/unique/Downtown/Sheriff/Sheriff.mdl",
                             "models/character/npc/common/shovelhead/shovelhead.mdl",
                             "models/character/pc/male/gangrel/armor_0/gangrel_male_armor_0.mdl"}) {
        INFO(std::string(path));
        const MdlFile model = parse_mdl(*gfs.read(path));
        const auto skin = mdl_skinning_matrices(model.bones, mdl_bind_transforms(model.bones));
        float worst = 0.0f;
        for (const MdlMatrix& m : skin) {
            for (std::size_t r = 0; r < 3; ++r) {
                for (std::size_t c = 0; c < 3; ++c) {
                    worst = std::max(worst, std::abs(m[r][c] - (r == c ? 1.0f : 0.0f)));
                }
                worst = std::max(worst, std::abs(m[r][3]) / 100.0f);
            }
        }
        CHECK(worst < 0.01f);
    }
}

TEST_CASE("MDL integration: the courtroom's props each follow one bone of several") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    const auto sole = [&](const char* path) { return mdl_sole_bone(parse_mdl(*gfs.read(path))); };
    // Played over a 157 s scene each: moved whole by that bone, they follow
    // the hands holding them each frame (PropRenderer::set_entity_pose).
    CHECK(sole("models/cinematic/Santa_Monica/Courtroom/Cin_Sheriff_Sword.mdl") == std::optional<std::size_t>{10});
    CHECK(sole("models/cinematic/Santa_Monica/Courtroom/Cin_Stake.mdl") == std::optional<std::size_t>{11});
    CHECK(sole("models/cinematic/Santa_Monica/Courtroom/Cin_Cigar.mdl") == std::optional<std::size_t>{1});
    CHECK(sole("models/cinematic/Santa_Monica/Haven/Cin_Stake.mdl") == std::optional<std::size_t>{0}); // One bone.
    CHECK_FALSE(sole("models/character/npc/unique/Downtown/Sheriff/Sheriff.mdl")); // Skinned across many.
}

TEST_CASE("MDL integration: the snuff film's doors each follow one bone, skinned in the shader") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    const MdlFile doors = parse_mdl(*gfs.read("models/cinematic/Hollywood/snuff_door/Snuff_door.mdl"));
    // 21 bones, every vertex on one: posed each frame through the film's 44
    // seconds (PropRenderer::set_entity_pose), not in steps of a sixth of one.
    CHECK(doors.bones.size() == 21);
    CHECK_FALSE(mdl_sole_bone(doors));
    CHECK(mdl_rigid_bones(doors));
    CHECK_FALSE(mdl_rigid_bones(parse_mdl(*gfs.read("models/character/npc/unique/Downtown/Sheriff/Sheriff.mdl"))));
    CHECK_FALSE(mdl_rigid_bones(parse_mdl(*gfs.read("models/cinematic/Santa_Monica/Haven/Cin_Stake.mdl")))); // One bone.
}

TEST_CASE("MDL integration: a vertex's fourth bone weighs what its three stored weights leave") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    const MdlFile vv = parse_mdl(*gfs.read("models/character/npc/unique/Downtown/VV/VV.mdl"));
    const MdlModel& body = vv.body_parts.at(0).models.at(0);
    const auto bone = [&](const char* name) {
        for (std::size_t b = 0; b < vv.bones.size(); ++b) {
            if (vv.bones[b].name == name) {
                return static_cast<std::uint16_t>(b);
            }
        }
        FAIL("no bone " << name);
        return std::uint16_t{0};
    };
    std::size_t fourth = 0;
    bool choker = false;
    for (const MdlVertex& v : body.vertices) {
        CHECK(v.weights[0] + v.weights[1] + v.weights[2] + v.weights[3] == 255);
        fourth += v.weights[3] != 0;
        // Her choker: 88 on the neck, 85 on Spine1, 53 on the head, and the
        // 29 they leave on Spine2, the bone at +10.
        choker |= v.weights == std::array<std::uint8_t, 4>{88, 85, 53, 29} &&
                  v.bones == std::array<std::uint16_t, 4>{bone("Bip01 Neck"), bone("Bip01 Spine1"), bone("Bip01 Head"),
                                                          bone("Bip01 Spine2")};
    }
    CHECK(fourth == 59);
    CHECK(choker);

    // Posed by her idle, each such vertex stays near where its heaviest bone
    // alone takes it. Skinned by three bones only, it lost the fourth's share
    // and sank toward her feet: the straps hung to her hips.
    std::size_t idle = vv.animations.size();
    for (std::size_t a = 0; a < vv.animations.size(); ++a) {
        idle = vv.animations[a].name == "@Idle" ? a : idle;
    }
    REQUIRE(idle < vv.animations.size());
    const auto skin = mdl_skinning_matrices(vv.bones, mdl_world_transforms(vv.bones, vv.sample_animation(idle, 0)));
    const auto apply = [](const MdlMatrix& m, const std::array<float, 3>& p) {
        std::array<float, 3> out{};
        for (std::size_t r = 0; r < 3; ++r) {
            out[r] = m[r][0] * p[0] + m[r][1] * p[1] + m[r][2] * p[2] + m[r][3];
        }
        return out;
    };
    float worst = 0;
    for (const MdlVertex& v : body.vertices) {
        if (v.weights[3] == 0) {
            continue;
        }
        std::array<float, 3> blended{};
        for (std::size_t k = 0; k < 4; ++k) {
            const auto p = apply(skin[v.bones[k]], v.position);
            for (std::size_t r = 0; r < 3; ++r) {
                blended[r] += static_cast<float>(v.weights[k]) / 255.0f * p[r];
            }
        }
        const std::size_t heaviest = static_cast<std::size_t>(std::max_element(v.weights.begin(), v.weights.end()) - v.weights.begin());
        const auto rigid = apply(skin[v.bones[heaviest]], v.position);
        worst = std::max(worst, std::hypot(blended[0] - rigid[0], blended[1] - rigid[1], blended[2] - rigid[2]));
    }
    MESSAGE("farthest from its heaviest bone: " << worst);
    CHECK(worst < 2.0f);
}

TEST_CASE("MDL rejects malformed files") {
    auto data = build_mdl(MdlVertexFormat::Float);
    SUBCASE("signature") {
        data[0] = std::byte{'X'};
    }
    SUBCASE("version") {
        data[4] = std::byte{0x25};
    }
    SUBCASE("length field") {
        data.push_back(std::byte{0});
    }
    SUBCASE("vertex format") {
        data[0x1a8 + 160 + 16 + 0x9c] = std::byte{9};
    }
    SUBCASE("vertex count beyond file") {
        data[0x1a8 + 160 + 16 + 0x90] = std::byte{0xff};
    }
    SUBCASE("truncated") {
        data.resize(0x100);
    }
    CHECK_THROWS_AS(parse_mdl(data), FormatError);
}

TEST_CASE("VTX strip groups") {
    for (std::uint8_t flags : {std::uint8_t{0x12}, std::uint8_t{0x0a}}) {
        CAPTURE(int{flags});
        const auto vtx = parse_vtx(build_vtx(flags));
        CHECK(vtx.checksum == 0x1234);
        const auto& mesh = vtx.body_parts.at(0).models.at(0).lods.at(0).meshes.at(0);
        CHECK(mesh.strip_groups.at(0).vertex_refs == std::vector<std::uint16_t>{2, 0, 1});
        CHECK(mesh.triangles() == std::vector<std::uint32_t>{2, 0, 1});
    }
}

TEST_CASE("VTX rejects malformed files") {
    auto data = build_vtx(0x12);
    SUBCASE("version") {
        data[0] = std::byte{7};
    }
    SUBCASE("index out of range") {
        data[data.size() - 2] = std::byte{9};
    }
    SUBCASE("body part offset") {
        data[0x20] = std::byte{0xff};
        data[0x21] = std::byte{0xff};
    }
    CHECK_THROWS_AS(parse_vtx(data), FormatError);
}

TEST_CASE("MDL integration: every model in the real install loads") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    std::size_t models = 0, vtx_files = 0, triangles = 0, vertices = 0, outside_hull = 0;
    std::size_t animations = 0, sequences = 0, samples = 0, non_unit = 0, missing_includes = 0, broken_sequences = 0;
    std::size_t blended = 0, events = 0, bad_events = 0, bad_blend_params = 0, movements = 0, bad_movements = 0,
                melee_hits = 0;
    std::size_t missing_normals = 0;
    std::size_t tangent_models = 0, tangent_vertices = 0, degenerate_tangents = 0, bad_handedness = 0;
    std::size_t hitboxes = 0, attachments = 0, flex_rules = 0, ik_chains = 0, mesh_flexes = 0, bad_flex_targets = 0;
    std::size_t flex_vertices = 0, off_unit_flex_normals = 0;
    std::size_t slanted_cloth_normals = 0, turned_cloth_normals = 0;
    std::size_t cloth_models = 0, cloth_bodies = 0, cloth_capsules = 0, cloth_spheres = 0, bad_cloth_vertices = 0,
                bad_cloth_counts = 0;
    std::size_t cloth_vertices = 0, far_cloth_vertices = 0;
    std::size_t layered = 0, combo_names = 0, unresolved_combos = 0, bad_activities = 0;
    std::map<MdlVertexFormat, std::size_t> formats;
    for (const auto& path : gfs.list_files()) {
        if (!path.ends_with(".mdl")) {
            continue;
        }
        INFO(path);
        const auto data = gfs.read(path);
        MdlFile mdl;
        REQUIRE_NOTHROW(mdl = parse_mdl(*data));
        ++models;
        animations += mdl.animations.size();
        sequences += mdl.sequences.size();
        for (const auto& s : mdl.sequences) {
            broken_sequences += s.animation < 0;
            blended += s.blend_animations.size() > 1;
            events += s.events.size();
            melee_hits += s.melee_hits.size();
            for (const auto& e : s.events) {
                bad_events += e.cycle < 0.0f || e.cycle > 1.0f;
            }
            // The crooked cop's walkie-talkie sequences "blend" two copies of the
            // same animation and have no parameter; that is harmless.
            auto anim_name = [&](std::int32_t a) {
                return a < 0 ? std::string() : mdl.animations[static_cast<std::size_t>(a)].name;
            };
            const bool same = std::all_of(s.blend_animations.begin(), s.blend_animations.end(), [&](std::int32_t a) {
                return anim_name(a) == anim_name(s.blend_animations[0]);
            });
            for (int k = 0; k < 2; ++k) {
                const bool used = s.grid[k] > 1 && !same;
                bad_blend_params += used && (s.blend_param[k] < 0 ||
                                             s.blend_param[k] >= static_cast<std::int32_t>(mdl.pose_parameters.size()));
            }
            layered += !s.layers.empty();
            combo_names += !s.dodge_activity.empty() + !s.blocked_activity.empty() + !s.combo_next.empty() +
                           !s.follow_up.empty();
            // Combo and follow-up sequences are in the same model (names ignore case).
            for (const std::string* next : {&s.combo_next, &s.follow_up}) {
                if (!next->empty()) {
                    unresolved_combos += std::none_of(mdl.sequences.begin(), mdl.sequences.end(),
                                                      [&](const MdlSequence& o) { return iequals(o.label, *next); });
                }
            }
            bad_activities += (!s.dodge_activity.empty() && !s.dodge_activity.starts_with("ACT_")) ||
                              (!s.blocked_activity.empty() && !s.blocked_activity.starts_with("ACT_"));
        }
        for (const auto& set : mdl.hitbox_sets) {
            hitboxes += set.hitboxes.size();
        }
        attachments += mdl.attachments.size();
        flex_rules += mdl.flex_rules.size();
        ik_chains += mdl.ik_chains.size();
        for (const auto& part : mdl.body_parts) {
            for (const auto& m : part.models) {
                cloth_models += !m.cloth.empty();
                cloth_bodies += m.cloth.size();
                cloth_capsules += m.cloth_capsules.size();
                cloth_spheres += m.cloth_spheres.size();
                // LOD 0 of piece p is table slot p. Each cloth vertex sits on its
                // particle, and the piece has one vertex_data entry per cloth vertex.
                std::vector<std::size_t> free_vertices(static_cast<std::size_t>(std::max(m.cloth_pieces, 0)));
                // Each particle's normal in the authored shape, from the edge
                // triangles, as anim::ClothSimulation and StudioRender.dll make it.
                std::vector<std::vector<std::array<float, 3>>> cloth_normals(m.cloth.size());
                for (std::size_t c = 0; c < m.cloth.size(); ++c) {
                    const MdlCloth& piece = m.cloth[c];
                    cloth_normals[c].resize(piece.particles.size());
                    const auto along = [&](std::uint16_t edge) {
                        const auto& a = m.vertices[piece.particles[piece.edges[edge][0]]].position;
                        const auto& b = m.vertices[piece.particles[piece.edges[edge][1]]].position;
                        return std::array<float, 3>{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
                    };
                    for (const auto& t : piece.edge_triangles) {
                        const auto a = along(t[0]), b = along(t[1]);
                        for (std::size_t corner = 2; corner < 5; ++corner) {
                            for (std::size_t k = 0; k < 3; ++k) {
                                const std::size_t l = (k + 1) % 3, o = (k + 2) % 3;
                                cloth_normals[c][t[corner]][k] += a[l] * b[o] - a[o] * b[l];
                            }
                        }
                    }
                }
                for (const auto& mesh : m.meshes) {
                    for (std::size_t v = 0; v < mesh.cloth_piece.size(); ++v) {
                        const std::uint8_t piece = mesh.cloth_piece[v];
                        if (piece == 255) {
                            continue;
                        }
                        const auto c = std::find_if(m.cloth.begin(), m.cloth.end(),
                                                    [&](const MdlCloth& x) { return x.slot == piece; });
                        if (piece >= free_vertices.size() || c == m.cloth.end()) {
                            ++bad_cloth_vertices;
                            continue;
                        }
                        ++free_vertices[piece];
                        const std::size_t p = mesh.cloth_particle[v] & 0x7fffu;
                        const auto& a = m.vertices[mesh.vertex_offset + v].position;
                        const auto& b = p < c->particles.size() ? m.vertices[c->particles[p]].position : a;
                        ++cloth_vertices;
                        // Bit 15 of the particle index: the vertex faces against its particle's normal.
                        if (p < c->particles.size()) {
                            const auto& n = cloth_normals[static_cast<std::size_t>(c - m.cloth.begin())][p];
                            const auto& vn = m.vertices[mesh.vertex_offset + v].normal;
                            const float facing = (n[0] * vn[0] + n[1] * vn[1] + n[2] * vn[2]) *
                                                 ((mesh.cloth_particle[v] & 0x8000u) != 0 ? -1.0f : 1.0f);
                            const float length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                            slanted_cloth_normals += facing < 0.8f * length;
                            turned_cloth_normals += facing <= 0.0f;
                        }
                        // Particles stand for welded vertices up to ~0.1 apart. (A modded
                        // bilttablea.mdl has 14 vertices 0.6 to 10 units from theirs.)
                        far_cloth_vertices += std::abs(a[0] - b[0]) > 0.1f || std::abs(a[1] - b[1]) > 0.1f ||
                                              std::abs(a[2] - b[2]) > 0.1f;
                        bad_cloth_vertices += p >= c->particles.size() || mesh.cloth_slot[v] < c->particles.size() ||
                                              mesh.cloth_slot[v] >= c->particles.size() + c->vertex_data.size();
                    }
                }
                for (std::size_t piece = 0; piece < free_vertices.size(); ++piece) {
                    const auto c = std::find_if(m.cloth.begin(), m.cloth.end(),
                                                [&](const MdlCloth& x) { return x.slot == piece; });
                    bad_cloth_counts += c == m.cloth.end() || c->vertex_data.size() != free_vertices[piece];
                }
                for (const auto& mesh : m.meshes) {
                    mesh_flexes += mesh.flexes.size();
                    for (const auto& f : mesh.flexes) {
                        bad_flex_targets += f.flex < 0 || f.flex >= static_cast<std::int32_t>(mdl.flex_names.size());
                        flex_vertices += f.vertices.size();
                        // A correct normal delta keeps the morphed normal near unit length.
                        for (const auto& fv : f.vertices) {
                            const auto& n = m.vertices[mesh.vertex_offset + fv.index].normal;
                            float len2 = 0.0f;
                            for (std::size_t k = 0; k < 3; ++k) {
                                len2 += (n[k] + fv.normal_delta[k]) * (n[k] + fv.normal_delta[k]);
                            }
                            off_unit_flex_normals += std::abs(std::sqrt(len2) - 1.0f) > 0.1f;
                        }
                    }
                }
            }
        }
        for (const auto& a : mdl.animations) {
            movements += a.movements.size();
            if (!a.movements.empty() && a.frame_count > 1) {
                bad_movements += a.movements.back().end_frame != static_cast<std::int32_t>(a.frame_count) - 1;
            }
        }
        for (const auto& inc : mdl.include_models) {
            missing_includes += !gfs.exists(inc);
        }
        for (std::size_t a = 0; a < mdl.animations.size(); ++a) {
            const std::uint32_t frames = std::max(1u, mdl.animations[a].frame_count);
            for (std::uint32_t frame : {0u, frames / 2, frames - 1}) {
                std::vector<MdlBonePose> pose;
                REQUIRE_NOTHROW(pose = mdl.sample_animation(a, frame));
                for (const auto& p : pose) {
                    const auto& q = p.rotation;
                    const float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
                    non_unit += std::abs(n - 1.0f) > 0.02f;
                    ++samples;
                }
            }
        }
        for (const auto& part : mdl.body_parts) {
            for (const auto& m : part.models) {
                ++formats[m.vertex_format];
                vertices += m.vertices.size();
                // A quantized model's vertices fill its header's hull.
                if (m.vertex_format != MdlVertexFormat::Float) {
                    const float size = std::max({mdl.hull_max[0] - mdl.hull_min[0], mdl.hull_max[1] - mdl.hull_min[1],
                                                 mdl.hull_max[2] - mdl.hull_min[2], 1e-3f});
                    for (const auto& v : m.vertices) {
                        bool outside = false;
                        for (std::size_t k = 0; k < 3; ++k) {
                            outside = outside || v.position[k] < mdl.hull_min[k] - size * 0.03f ||
                                      v.position[k] > mdl.hull_max[k] + size * 0.03f;
                        }
                        outside_hull += outside;
                    }
                }
                for (const auto& v : m.vertices) {
                    missing_normals += !v.has_normal;
                }
                // Tangents are stored as compiled: not always unit length or
                // perpendicular to the normal, and zero where the UVs collapse.
                // Count those with no usable part perpendicular to the normal.
                tangent_models += m.has_tangents;
                for (const auto& v : m.vertices) {
                    if (!m.has_tangents || !v.has_normal) {
                        continue;
                    }
                    const auto& t = v.tangent;
                    const float along = t[0] * v.normal[0] + t[1] * v.normal[1] + t[2] * v.normal[2];
                    float perp2 = 0.0f;
                    for (std::size_t k = 0; k < 3; ++k) {
                        perp2 += (t[k] - along * v.normal[k]) * (t[k] - along * v.normal[k]);
                    }
                    ++tangent_vertices;
                    degenerate_tangents += perp2 < 1e-4f;
                    bad_handedness += std::abs(std::abs(t[3]) - 1.0f) > 1e-3f;
                }
            }
        }
        const std::string base = path.substr(0, path.size() - 4);
        for (const char* suffix : {".dx80.vtx", ".dx7_2bone.vtx"}) {
            const auto vtx_data = gfs.read(base + suffix);
            if (!vtx_data) {
                continue;
            }
            INFO(suffix);
            VtxFile vtx;
            REQUIRE_NOTHROW(vtx = parse_vtx(*vtx_data));
            ++vtx_files;
            CHECK(vtx.checksum == mdl.checksum);
            REQUIRE(vtx.body_parts.size() == mdl.body_parts.size());
            for (std::size_t b = 0; b < mdl.body_parts.size(); ++b) {
                REQUIRE(vtx.body_parts[b].models.size() == mdl.body_parts[b].models.size());
                for (std::size_t m = 0; m < mdl.body_parts[b].models.size(); ++m) {
                    const auto& model = mdl.body_parts[b].models[m];
                    for (const auto& lod : vtx.body_parts[b].models[m].lods) {
                        REQUIRE(lod.meshes.size() == model.meshes.size());
                        for (std::size_t me = 0; me < model.meshes.size(); ++me) {
                            const auto tris = lod.meshes[me].triangles();
                            bool in_range = true;
                            for (auto t : tris) {
                                in_range = in_range && t < model.meshes[me].vertex_count;
                            }
                            CHECK(in_range);
                            if (suffix[3] == '8') {
                                triangles += tris.size() / 3;
                            }
                        }
                    }
                }
            }
        }
    }
    MESSAGE(models << " models, " << vtx_files << " vtx files, " << vertices << " vertices, " << triangles
                   << " dx80 triangles (all LODs); formats float/q16/q8 = " << formats[MdlVertexFormat::Float] << "/"
                   << formats[MdlVertexFormat::Quantized16] << "/" << formats[MdlVertexFormat::Quantized8] << "; "
                   << outside_hull << " vertices outside the header hull");
    CHECK(outside_hull == 0);
    MESSAGE(tangent_models << " body-part models with tangents, " << tangent_vertices << " vertices, " << degenerate_tangents
                           << " degenerate, " << bad_handedness << " with handedness other than +-1");
    CHECK(bad_handedness == 0);
    MESSAGE(animations << " animations, " << sequences << " sequences, " << samples << " bone samples ("
                       << non_unit << " non-unit rotations), " << missing_includes << " missing include models, "
                       << broken_sequences << " sequences with broken animation references");
    // Models compiled with their animations stripped but sequences kept
    // (throwtaxi, woodbox/lid, drknobantique*_static): 8 in the Steam release.
    CHECK(broken_sequences <= 8);
    MESSAGE(blended << " blended sequences, " << events << " events, " << movements << " movement pieces, "
                    << melee_hits << " melee hits");
    CHECK(bad_events == 0);
    CHECK(bad_blend_params == 0);
    MESSAGE(layered << " sequences with layers, " << combo_names << " combo names (" << unresolved_combos
                    << " unresolved)");
    CHECK(layered == 461);
    // Shipped mistakes: fists' Fists_attack_W3 does not exist, and the katana's
    // dodge attack chains to tireiron_attack_med (each in two model files).
    CHECK(unresolved_combos == 4);
    CHECK(bad_activities == 0);
    CHECK(bad_movements == 0);
    MESSAGE(hitboxes << " hitboxes, " << attachments << " attachments, " << flex_rules << " flex rules, "
                     << mesh_flexes << " mesh flexes (" << flex_vertices << " vertices, " << off_unit_flex_normals
                     << " morphed normals off unit length), " << ik_chains << " IK chains");
    CHECK(bad_flex_targets == 0);
    CHECK(flex_vertices == 2793996);
    MESSAGE(cloth_models << " models with cloth (" << cloth_bodies << " cloth bodies over all LODs), "
                         << cloth_capsules << " cloth capsules, " << cloth_spheres << " cloth spheres, " << cloth_vertices << " cloth vertices ("
                         << far_cloth_vertices << " away from their particle, " << slanted_cloth_normals
                         << " over 37 degrees off its normal, " << turned_cloth_normals << " against it)");
    CHECK(cloth_models == 53);
    CHECK(far_cloth_vertices == 0);
    CHECK(bad_cloth_vertices == 0);
    CHECK(bad_cloth_counts == 0);
    CHECK(cloth_capsules == 196);
    CHECK(cloth_spheres == 25); // On 21 models, valid bones checked by the reader.
    CHECK(off_unit_flex_normals * 20 < flex_vertices);
    CHECK(missing_normals == 0); // Every quantized normal code is in its table.
    CHECK(hitboxes == 12705);
    CHECK(flex_rules == 9865);
    CHECK(ik_chains == 824);
    CHECK(non_unit == 0);
    CHECK(models > 4000);
    CHECK(vtx_files >= 2 * models - 1);
}

TEST_CASE("Generated normals: a triangle wound as the game's models are faces its front") {
    // Clockwise seen from +z, as a model's triangles are seen from outside.
    const std::vector<std::array<float, 3>> positions{{0, 0, 0}, {0, 1, 0}, {1, 0, 0}};
    const auto normals = render::detail::smooth_normals(positions, {0, 1, 2});
    REQUIRE(normals.size() == 3);
    for (const auto& n : normals) {
        CHECK(n[0] == doctest::Approx(0.0f));
        CHECK(n[1] == doctest::Approx(0.0f));
        CHECK(n[2] == doctest::Approx(1.0f));
    }
}

TEST_CASE("Generated normals integration: they lie along the normals the game's models store") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    // A prop with float vertices, one with quantized ones, a character.
    for (const char* path : {"models/scenery/furniture/toilet2/toilet_hightank.mdl",
                             "models/scenery/furniture/3leg_table/3leg_table.mdl",
                             "models/character/npc/unique/Downtown/Sheriff/Sheriff.mdl"}) {
        const std::string name = path;
        INFO(name);
        const auto mdl_data = gfs.read(name);
        const auto vtx_data = gfs.read(name.substr(0, name.size() - 4) + ".dx80.vtx");
        REQUIRE(mdl_data);
        REQUIRE(vtx_data);
        const MdlFile mdl = parse_mdl(*mdl_data);
        const VtxFile vtx = parse_vtx(*vtx_data);
        std::size_t along = 0, against = 0;
        for (std::size_t b = 0; b < mdl.body_parts.size() && b < vtx.body_parts.size(); ++b) {
            for (std::size_t m = 0; m < mdl.body_parts[b].models.size(); ++m) {
                const auto& model = mdl.body_parts[b].models[m];
                const auto& lods = vtx.body_parts[b].models[m].lods;
                if (lods.empty()) {
                    continue;
                }
                std::vector<std::array<float, 3>> positions;
                for (const auto& v : model.vertices) {
                    positions.push_back(v.position);
                }
                std::vector<std::uint32_t> indices;
                for (std::size_t me = 0; me < model.meshes.size() && me < lods[0].meshes.size(); ++me) {
                    for (const std::uint32_t t : lods[0].meshes[me].triangles()) {
                        indices.push_back(model.meshes[me].vertex_offset + t);
                    }
                }
                const auto normals = render::detail::smooth_normals(positions, indices);
                for (std::size_t v = 0; v < model.vertices.size(); ++v) {
                    const auto& stored = model.vertices[v].normal;
                    const float dot = stored[0] * normals[v][0] + stored[1] * normals[v][1] + stored[2] * normals[v][2];
                    along += dot > 0.0f;
                    against += dot < 0.0f;
                }
            }
        }
        // (The props: every vertex. The Sheriff: 8,808 of 11,284. Wound the other
        // way round, the counts are the other way round.)
        CHECK(along > 3 * against);
        CHECK(along > 8);
    }
}

namespace {

// The tangents a model's texture asks for, to check the stored ones by: at
// each vertex the way the texture's u runs over the triangles round it, by their area, square
// to the normal; w is the side its v runs to (cross(normal, tangent) * w), as
// in the tangents the game's models store. Zero where the texture has no
// extent.
std::vector<std::array<float, 4>> texture_tangents(const std::vector<std::array<float, 3>>& positions,
                                                          const std::vector<std::array<float, 3>>& normals,
                                                          const std::vector<std::array<float, 2>>& uvs,
                                                          const std::vector<std::uint32_t>& indices) {
    using V = std::array<float, 3>;
    const auto dot = [](const V& a, const V& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    std::vector<V> along_u(positions.size(), V{}), along_v(positions.size(), V{});
    for (std::size_t t = 0; t + 2 < indices.size(); t += 3) {
        const std::uint32_t i[3] = {indices[t], indices[t + 1], indices[t + 2]};
        const float u1 = uvs[i[1]][0] - uvs[i[0]][0], v1 = uvs[i[1]][1] - uvs[i[0]][1];
        const float u2 = uvs[i[2]][0] - uvs[i[0]][0], v2 = uvs[i[2]][1] - uvs[i[0]][1];
        const float det = u1 * v2 - u2 * v1;
        if (std::abs(det) < 1e-12f) {
            continue;
        }
        V s{}, r{}, e1{}, e2{};
        for (std::size_t k = 0; k < 3; ++k) {
            e1[k] = positions[i[1]][k] - positions[i[0]][k];
            e2[k] = positions[i[2]][k] - positions[i[0]][k];
            s[k] = (e1[k] * v2 - e2[k] * v1) / det;
            r[k] = (e2[k] * u1 - e1[k] * u2) / det;
        }
        const V n{e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
        const float area = std::sqrt(dot(n, n)), ls = std::sqrt(dot(s, s)), lr = std::sqrt(dot(r, r));
        for (std::size_t c = 0; c < 3; ++c) {
            for (std::size_t k = 0; k < 3; ++k) {
                along_u[i[c]][k] += ls > 0 ? s[k] / ls * area : 0.0f;
                along_v[i[c]][k] += lr > 0 ? r[k] / lr * area : 0.0f;
            }
        }
    }
    std::vector<std::array<float, 4>> out(positions.size(), {0.0f, 0.0f, 0.0f, 0.0f});
    for (std::size_t v = 0; v < out.size(); ++v) {
        const V& n = normals[v];
        V t = along_u[v];
        const float d = dot(n, t);
        for (std::size_t k = 0; k < 3; ++k) {
            t[k] -= n[k] * d;
        }
        const float len = std::sqrt(dot(t, t));
        if (!(len > 0)) {
            continue;
        }
        const V side{n[1] * t[2] - n[2] * t[1], n[2] * t[0] - n[0] * t[2], n[0] * t[1] - n[1] * t[0]};
        out[v] = {t[0] / len, t[1] / len, t[2] / len, dot(side, along_v[v]) < 0 ? -1.0f : 1.0f};
    }
    return out;
}

} // namespace

TEST_CASE("Stored tangents integration: every model's run along its texture, the static props' too") {
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    // Per kind (0: static props, 1: the rest): models, those most of whose
    // tangents do not lie along the texture's u, vertices, those along it,
    // those whose w has the side of its v.
    std::array<std::array<std::size_t, 5>, 2> found{};
    for (const auto& name : gfs.list_files()) {
        if (!name.ends_with(".mdl")) {
            continue;
        }
        const auto mdl_data = gfs.read(name);
        const auto vtx_data = gfs.read(name.substr(0, name.size() - 4) + ".dx80.vtx");
        if (!mdl_data || !vtx_data) {
            continue;
        }
        const MdlFile mdl = parse_mdl(*mdl_data);
        const VtxFile vtx = parse_vtx(*vtx_data);
        std::size_t all = 0, along = 0, side = 0;
        for (std::size_t b = 0; b < mdl.body_parts.size() && b < vtx.body_parts.size(); ++b) {
            for (std::size_t m = 0; m < mdl.body_parts[b].models.size(); ++m) {
                const auto& model = mdl.body_parts[b].models[m];
                const auto& lods = vtx.body_parts[b].models[m].lods;
                if (lods.empty() || !model.has_tangents) {
                    continue;
                }
                std::vector<std::array<float, 3>> positions, normals;
                std::vector<std::array<float, 2>> uvs;
                bool normals_stored = true;
                for (const auto& v : model.vertices) {
                    positions.push_back(v.position);
                    normals.push_back(v.normal);
                    uvs.push_back(v.uv);
                    normals_stored = normals_stored && v.has_normal;
                }
                std::vector<std::uint32_t> indices;
                for (std::size_t me = 0; me < model.meshes.size() && me < lods[0].meshes.size(); ++me) {
                    for (const std::uint32_t t : lods[0].meshes[me].triangles()) {
                        indices.push_back(model.meshes[me].vertex_offset + t);
                    }
                }
                if (!normals_stored) {
                    normals = render::detail::smooth_normals(positions, indices);
                }
                const auto made = texture_tangents(positions, normals, uvs, indices);
                for (std::size_t v = 0; v < made.size(); ++v) {
                    const auto& s = model.vertices[v].tangent;
                    if (made[v][3] == 0.0f || s[0] * s[0] + s[1] * s[1] + s[2] * s[2] < 0.5f) {
                        continue;
                    }
                    ++all;
                    along += s[0] * made[v][0] + s[1] * made[v][1] + s[2] * made[v][2] > 0.7f;
                    side += s[3] * made[v][3] > 0.0f;
                }
            }
        }
        if (all == 0) {
            continue;
        }
        auto& kind = found[mdl.bones.size() == 1 && mdl.bones[0].name == "static_prop" ? 0 : 1];
        ++kind[0];
        kind[1] += along * 2 < all;
        kind[2] += all;
        kind[3] += along;
        kind[4] += side;
    }
    for (std::size_t k = 0; k < 2; ++k) {
        const auto& f = found[k];
        MESSAGE(std::string(k == 0 ? "static props: " : "the rest: ") << f[0] << " models, " << f[1] << " mostly off their texture; " << f[2]
                                                           << " vertices, " << f[3] << " along it, " << f[4] << " with its side");
        CHECK(f[0] > 900);
        CHECK(f[1] * 50 < f[0]);
        CHECK(f[3] * 10 > f[2] * 9);
        CHECK(f[4] * 10 > f[2] * 9);
    }
}

TEST_CASE("Shipped normal maps: each is in the game, and no other name has one") {
    CHECK(render::shipped_bump("models/scenery/plants/tree/bark_1"));
    CHECK_FALSE(render::shipped_bump("models/hands/fpfhandtop"));
    CHECK_FALSE(render::shipped_bump("models/scenery/structural/sewerpipes/pipegreen2"));
    auto game = test::game_dir();
    if (!game) {
        MESSAGE("OPENBL_GAME_DIR not set; skipping");
        return;
    }
    const vfs::GameFileSystem gfs(*game);
    for (const render::ShippedBump& b : render::kShippedBumps) {
        INFO(b.material);
        CHECK(gfs.read("materials/" + std::string(b.material) + ".vmt"));
        CHECK(gfs.read("materials/" + std::string(b.map) + ".tth"));
    }
}
