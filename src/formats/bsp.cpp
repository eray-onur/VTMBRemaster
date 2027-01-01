#include "openbl/formats/bsp.hpp"

#include "openbl/formats/mesh_decal.hpp"

#include "binary_reader.hpp"
#include "physics_solid.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/static_props.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <utility>

namespace openbl::formats {

namespace {

constexpr std::size_t kHeaderSize = 8 + 16 * bsp_lump::Count + 4;
constexpr std::size_t kFaceSize = 104;
constexpr std::size_t kTexInfoSize = 72;
constexpr std::size_t kTexDataSize = 32;
constexpr std::size_t kModelSize = 48;
constexpr std::size_t kDispInfoSize = 176;
constexpr std::size_t kDispVertSize = 20;
constexpr std::size_t kStaticPropNameSize = 128; // A detail prop's model name too.

struct Lump {
    std::size_t offset = 0;
    std::size_t length = 0;
};

class Parser {
public:
    explicit Parser(std::span<const std::byte> data) : data_(data), in_(data, "BSP") {}

    BspFile run() {
        BspFile bsp;
        if (data_.size() < kHeaderSize) {
            in_.fail("file too small for header");
        }
        const auto magic = in_.bytes(4);
        if (magic[0] != std::byte{'V'} || magic[1] != std::byte{'B'} || magic[2] != std::byte{'S'} ||
            magic[3] != std::byte{'P'}) {
            in_.fail("missing VBSP signature");
        }
        bsp.version = in_.i32();
        if (bsp.version != kBspVersion) {
            in_.fail("unsupported version " + std::to_string(bsp.version));
        }
        for (Lump& lump : lumps_) {
            const std::int32_t offset = in_.i32();
            const std::int32_t length = in_.i32();
            in_.bytes(8); // version, fourCC
            if (offset < 0 || length < 0 || static_cast<std::uint64_t>(offset) + length > data_.size()) {
                in_.fail("lump out of range");
            }
            lump = {static_cast<std::size_t>(offset), static_cast<std::size_t>(length)};
        }
        bsp.map_revision = in_.i32();

        const auto entity_bytes = lump_data(bsp_lump::Entities);
        std::string_view entity_text(reinterpret_cast<const char*>(entity_bytes.data()), entity_bytes.size());
        if (auto nul = entity_text.find('\0'); nul != std::string_view::npos) {
            entity_text = entity_text.substr(0, nul);
        }
        bsp.set_entities(parse_bsp_entity_pairs(entity_text));
        bsp.base_entities = bsp.entity_pairs.size();
        for (std::size_t i = 0; i < bsp.entities.size(); ++i) {
            if (bsp.entities[i].contains("openbl_id")) {
                bsp.base_entities = i;
                break;
            }
        }

        for_each(bsp_lump::Planes, 20, [&](detail::BinaryReader& r) {
            BspPlane p;
            p.normal = vec3(r);
            p.dist = r.f32();
            p.type = r.i32();
            bsp.planes.push_back(p);
        });
        for_each(bsp_lump::Vertices, 12, [&](detail::BinaryReader& r) { bsp.vertices.push_back(vec3(r)); });
        for_each(bsp_lump::Edges, 4, [&](detail::BinaryReader& r) {
            const std::uint16_t a = r.u16();
            bsp.edges.push_back({a, r.u16()});
        });
        for_each(bsp_lump::SurfEdges, 4, [&](detail::BinaryReader& r) { bsp.surf_edges.push_back(r.i32()); });
        parse_texdata(bsp);
        for_each(bsp_lump::TexInfo, kTexInfoSize, [&](detail::BinaryReader& r) {
            BspTexInfo t;
            for (auto& row : t.texture_vecs) {
                for (float& f : row) {
                    f = r.f32();
                }
            }
            for (auto& row : t.lightmap_vecs) {
                for (float& f : row) {
                    f = r.f32();
                }
            }
            t.flags = r.i32();
            t.texdata = r.i32();
            bsp.texinfos.push_back(t);
        });
        parse_faces(bsp);
        for_each(bsp_lump::Models, kModelSize, [&](detail::BinaryReader& r) {
            BspModel m;
            m.mins = vec3(r);
            m.maxs = vec3(r);
            m.origin = vec3(r);
            m.head_node = r.i32();
            m.first_face = r.i32();
            m.num_faces = r.i32();
            if (m.first_face < 0 || m.num_faces < 0 ||
                static_cast<std::size_t>(m.first_face) + static_cast<std::size_t>(m.num_faces) > bsp.faces.size()) {
                in_.fail("model faces out of range");
            }
            bsp.models.push_back(m);
        });
        const auto light = lump_data(bsp_lump::Lighting);
        bsp.lighting.assign(light.begin(), light.end());
        bsp.repaired_luxels = repair_marked_luxels(bsp);
        parse_displacements(bsp);
        parse_game_lump(bsp);
        for_each(bsp_lump::WorldLights, 88, [&](detail::BinaryReader& r) {
            BspWorldLight l;
            l.origin = vec3(r);
            l.intensity = vec3(r);
            l.normal = vec3(r);
            l.cluster = r.i32();
            l.type = static_cast<BspLightType>(r.i32());
            l.style = r.i32();
            l.stopdot = r.f32();
            l.stopdot2 = r.f32();
            l.exponent = r.f32();
            l.radius = r.f32();
            l.constant_attn = r.f32();
            l.linear_attn = r.f32();
            l.quadratic_attn = r.f32();
            l.flags = r.i32();
            l.texinfo = r.i32();
            l.owner = r.i32();
            bsp.world_lights.push_back(l);
        });
        for_each(bsp_lump::LeafFaces, 2, [&](detail::BinaryReader& r) {
            const std::uint16_t f = r.u16();
            if (f >= bsp.faces.size()) {
                in_.fail("leaf face out of range");
            }
            bsp.leaf_faces.push_back(f);
        });
        parse_brushes(bsp);
        for_each(bsp_lump::LeafWaterData, 12, [&](detail::BinaryReader& r) {
            BspLeafWater w;
            w.surface_z = r.f32();
            w.min_z = r.f32();
            w.texinfo = static_cast<std::int16_t>(r.u16());
            bsp.leaf_water.push_back(w);
        });
        parse_areas(bsp);
        for_each(bsp_lump::Leafs, 32, [&](detail::BinaryReader& r) {
            BspLeaf leaf;
            leaf.contents = r.i32();
            leaf.cluster = static_cast<std::int16_t>(r.u16());
            const std::uint16_t area_flags = r.u16();
            leaf.area = area_flags & 0x1ff;
            leaf.flags = static_cast<std::uint16_t>(area_flags >> 9);
            for (auto& v : leaf.mins) {
                v = static_cast<std::int16_t>(r.u16());
            }
            for (auto& v : leaf.maxs) {
                v = static_cast<std::int16_t>(r.u16());
            }
            leaf.first_leaf_face = r.u16();
            leaf.num_leaf_faces = r.u16();
            leaf.first_leaf_brush = r.u16();
            leaf.num_leaf_brushes = r.u16();
            leaf.water_data = static_cast<std::int16_t>(r.u16());
            if (std::size_t{leaf.first_leaf_face} + leaf.num_leaf_faces > bsp.leaf_faces.size() ||
                std::size_t{leaf.first_leaf_brush} + leaf.num_leaf_brushes > bsp.leaf_brushes.size() ||
                (leaf.water_data >= 0 && static_cast<std::size_t>(leaf.water_data) >= bsp.leaf_water.size()) ||
                (!bsp.areas.empty() && leaf.area >= bsp.areas.size())) {
                in_.fail("leaf references out of range");
            }
            bsp.leafs.push_back(leaf);
        });
        parse_visibility(bsp);
        for_each(bsp_lump::Cubemaps, 16, [&](detail::BinaryReader& r) {
            BspCubemap c;
            for (auto& v : c.origin) {
                v = r.i32();
            }
            c.size = r.i32();
            bsp.cubemaps.push_back(c);
        });
        parse_collision(bsp);
        for_each(bsp_lump::VertexNormals, 12, [&](detail::BinaryReader& r) { bsp.vertex_normals.push_back(vec3(r)); });
        for_each(bsp_lump::VertexNormalIndices, 2, [&](detail::BinaryReader& r) {
            const std::uint16_t i = r.u16();
            if (i >= bsp.vertex_normals.size()) {
                in_.fail("vertex normal index out of range");
            }
            bsp.vertex_normal_indices.push_back(i);
        });
        parse_primitives(bsp);
        for (const std::byte b : lump_data(bsp_lump::DispLightmapAlphas)) {
            bsp.disp_lightmap_alphas.push_back(std::to_integer<std::uint8_t>(b));
        }
        parse_disp_samples(bsp);
        for_each(bsp_lump::Nodes, 32, [&](detail::BinaryReader& r) {
            BspNode node;
            node.plane = r.i32();
            node.children = {r.i32(), r.i32()};
            r.bytes(12); // Bounds.
            node.first_face = r.u16();
            node.num_faces = r.u16();
            if (static_cast<std::size_t>(node.first_face) + node.num_faces > bsp.faces.size()) {
                in_.fail("BSP node faces out of range");
            }
            const auto valid = [&](std::int32_t c) {
                return c >= 0 ? static_cast<std::size_t>(c) < lumps_[bsp_lump::Nodes].length / 32
                              : static_cast<std::size_t>(-static_cast<std::int64_t>(c) - 1) < bsp.leafs.size();
            };
            if (node.plane < 0 || static_cast<std::size_t>(node.plane) >= bsp.planes.size() || !valid(node.children[0]) ||
                !valid(node.children[1])) {
                in_.fail("BSP node out of range");
            }
            bsp.nodes.push_back(node);
        });
        const auto pak = lump_data(bsp_lump::PakFile);
        bsp.pakfile.assign(pak.begin(), pak.end());
        return bsp;
    }

private:
    std::span<const std::byte> lump_data(std::size_t index) const {
        return data_.subspan(lumps_[index].offset, lumps_[index].length);
    }

    template <typename Fn> void for_each(std::size_t index, std::size_t record, Fn&& fn) {
        const auto bytes = lump_data(index);
        if (bytes.size() % record != 0) {
            in_.fail("lump " + std::to_string(index) + " size is not a multiple of " + std::to_string(record));
        }
        detail::BinaryReader r(bytes, "BSP lump " + std::to_string(index));
        for (std::size_t i = 0; i < bytes.size() / record; ++i) {
            r.seek(i * record);
            fn(r);
        }
    }

    static Vec3 vec3(detail::BinaryReader& r) {
        const float x = r.f32();
        const float y = r.f32();
        return {x, y, r.f32()};
    }

    void parse_texdata(BspFile& bsp) {
        const auto strings = lump_data(bsp_lump::TexDataStringData);
        std::vector<std::int32_t> table;
        for_each(bsp_lump::TexDataStringTable, 4, [&](detail::BinaryReader& r) { table.push_back(r.i32()); });
        for_each(bsp_lump::TexData, kTexDataSize, [&](detail::BinaryReader& r) {
            BspTexData t;
            t.reflectivity = vec3(r);
            const std::int32_t name_id = r.i32();
            t.width = r.i32();
            t.height = r.i32();
            if (name_id < 0 || static_cast<std::size_t>(name_id) >= table.size() || table[name_id] < 0 ||
                static_cast<std::size_t>(table[name_id]) >= strings.size()) {
                in_.fail("texdata name out of range");
            }
            std::string name;
            for (std::size_t i = static_cast<std::size_t>(table[name_id]);
                 i < strings.size() && strings[i] != std::byte{0}; ++i) {
                name.push_back(static_cast<char>(strings[i]));
            }
            t.material = normalize_game_path(name);
            bsp.texdatas.push_back(std::move(t));
        });
    }

    void parse_faces(BspFile& bsp) {
        for_each(bsp_lump::Faces, kFaceSize, [&](detail::BinaryReader& r) {
            BspFace f;
            for (auto& c : f.average_light) {
                c = r.u32();
            }
            f.plane = r.u16();
            f.side = r.u8();
            f.on_node = r.u8();
            f.first_edge = r.i32();
            f.num_edges = r.u16();
            f.texinfo = r.u16();
            f.dispinfo = static_cast<std::int16_t>(r.u16());
            f.fog_volume = static_cast<std::int16_t>(r.u16());
            for (auto& s : f.styles) {
                s = r.u8();
            }
            r.bytes(16); // Always zero in the shipped maps.
            f.light_offset = r.i32();
            f.area = r.f32();
            f.lightmap_mins = {r.i32(), r.i32()};
            f.lightmap_size = {r.i32(), r.i32()};
            f.original_face = r.i32();
            f.num_primitives = r.u16();
            f.first_primitive = r.u16();

            if (f.plane >= bsp.planes.size() || f.texinfo >= bsp.texinfos.size()) {
                in_.fail("face plane or texinfo out of range");
            }
            if (f.first_edge < 0 || static_cast<std::size_t>(f.first_edge) + f.num_edges > bsp.surf_edges.size()) {
                in_.fail("face edges out of range");
            }
            for (std::size_t e = 0; e < f.num_edges; ++e) {
                const std::int32_t se = bsp.surf_edges[static_cast<std::size_t>(f.first_edge) + e];
                const std::size_t edge = static_cast<std::size_t>(se < 0 ? -static_cast<std::int64_t>(se) : se);
                if (edge >= bsp.edges.size() || bsp.edges[edge][0] >= bsp.vertices.size() ||
                    bsp.edges[edge][1] >= bsp.vertices.size()) {
                    in_.fail("face edge references missing vertex");
                }
            }
            if (f.light_offset >= 0 && f.style_count() > 0) {
                const std::uint64_t luxels = std::uint64_t(f.lightmap_size[0] + 1) * std::uint64_t(f.lightmap_size[1] + 1);
                if (f.lightmap_size[0] < 0 || f.lightmap_size[1] < 0 ||
                    static_cast<std::uint64_t>(f.light_offset) + luxels * 4 * f.style_count() > lumps_[bsp_lump::Lighting].length) {
                    in_.fail("face lightmap out of range");
                }
            }
            bsp.faces.push_back(f);
        });
    }

    void parse_displacements(BspFile& bsp) {
        for_each(bsp_lump::DispVerts, kDispVertSize, [&](detail::BinaryReader& r) {
            BspDispVert v;
            v.vector = vec3(r);
            v.distance = r.f32();
            v.alpha = r.f32();
            bsp.dispverts.push_back(v);
        });
        for_each(bsp_lump::DispInfo, kDispInfoSize, [&](detail::BinaryReader& r) {
            BspDispInfo d;
            d.start_position = vec3(r);
            d.first_vert = r.i32();
            d.first_tri = r.i32();
            d.power = r.i32();
            d.min_tesselation = r.i32();
            d.smoothing_angle = r.f32();
            d.contents = r.i32();
            d.face = r.u16();
            if (d.power < 1 || d.power > 4) {
                in_.fail("displacement power out of range");
            }
            const auto side = static_cast<std::size_t>(d.vertices_per_side());
            if (d.first_vert < 0 || static_cast<std::size_t>(d.first_vert) + side * side > bsp.dispverts.size() ||
                d.face >= bsp.faces.size()) {
                in_.fail("displacement out of range");
            }
            bsp.dispinfos.push_back(d);
        });
        for (const BspFace& f : bsp.faces) {
            if (f.dispinfo >= 0 && static_cast<std::size_t>(f.dispinfo) >= bsp.dispinfos.size()) {
                in_.fail("face references missing displacement");
            }
        }
    }

    // One sample per luxel of every displacement face (in face order): a
    // triangle index (one byte, or 255 plus a second byte) and three
    // barycentric bytes.
    void parse_disp_samples(BspFile& bsp) {
        const auto bytes = lump_data(bsp_lump::DispLightmapSamplePositions);
        if (bytes.empty()) {
            return;
        }
        std::size_t p = 0;
        auto next = [&] {
            if (p >= bytes.size()) {
                in_.fail("displacement sample positions run past their lump");
            }
            return std::to_integer<std::uint8_t>(bytes[p++]);
        };
        for (const BspFace& f : bsp.faces) {
            if (f.dispinfo < 0) {
                continue;
            }
            const auto& disp = bsp.dispinfos[static_cast<std::size_t>(f.dispinfo)];
            const std::uint32_t triangles = 2u * static_cast<std::uint32_t>(disp.vertices_per_side() - 1) *
                                            static_cast<std::uint32_t>(disp.vertices_per_side() - 1);
            const std::size_t luxels = std::size_t(f.lightmap_size[0] + 1) * std::size_t(f.lightmap_size[1] + 1);
            for (std::size_t i = 0; i < luxels; ++i) {
                BspDispSample sample;
                sample.triangle = next();
                if (sample.triangle == 255) {
                    sample.triangle = static_cast<std::uint16_t>(sample.triangle + next());
                }
                for (auto& w : sample.barycentric) {
                    w = next();
                }
                if (sample.triangle >= triangles) {
                    in_.fail("displacement sample triangle out of range");
                }
                bsp.disp_lightmap_samples.push_back(sample);
            }
        }
        if (p != bytes.size()) {
            in_.fail("displacement sample positions do not fill their lump");
        }
    }

    void parse_primitives(BspFile& bsp) {
        for_each(bsp_lump::PrimitiveVertices, 12, [&](detail::BinaryReader& r) { bsp.primitive_vertices.push_back(vec3(r)); });
        for_each(bsp_lump::PrimitiveIndices, 2, [&](detail::BinaryReader& r) { bsp.primitive_indices.push_back(r.u16()); });
        for_each(bsp_lump::Primitives, 10, [&](detail::BinaryReader& r) {
            BspPrimitive p;
            p.type = r.u16();
            p.first_index = r.u16();
            p.index_count = r.u16();
            p.first_vertex = r.u16();
            p.vertex_count = r.u16();
            if (std::size_t{p.first_index} + p.index_count > bsp.primitive_indices.size() ||
                std::size_t{p.first_vertex} + p.vertex_count > bsp.primitive_vertices.size()) {
                in_.fail("primitive out of range");
            }
            for (std::size_t i = 0; i < p.index_count; ++i) {
                const std::uint16_t v = bsp.primitive_indices[std::size_t{p.first_index} + i];
                if (v < p.first_vertex || v >= p.first_vertex + p.vertex_count) {
                    in_.fail("primitive index outside its vertices");
                }
            }
            bsp.primitives.push_back(p);
        });
        for (const auto& f : bsp.faces) {
            if (f.num_primitives > 0 && std::size_t{f.first_primitive} + f.num_primitives > bsp.primitives.size()) {
                in_.fail("face primitives out of range");
            }
        }
    }

    void parse_brushes(BspFile& bsp) {
        for_each(bsp_lump::BrushSides, 8, [&](detail::BinaryReader& r) {
            BspBrushSide side;
            side.plane = r.u16();
            side.texinfo = static_cast<std::int16_t>(r.u16());
            side.dispinfo = static_cast<std::int16_t>(r.u16());
            side.bevel = static_cast<std::int16_t>(r.u16());
            if (side.plane >= bsp.planes.size() ||
                (side.texinfo >= 0 && static_cast<std::size_t>(side.texinfo) >= bsp.texinfos.size())) {
                in_.fail("brush side out of range");
            }
            bsp.brush_sides.push_back(side);
        });
        for_each(bsp_lump::Brushes, 12, [&](detail::BinaryReader& r) {
            BspBrush b;
            b.first_side = r.i32();
            b.num_sides = r.i32();
            b.contents = r.i32();
            if (b.first_side < 0 || b.num_sides < 0 ||
                static_cast<std::size_t>(b.first_side) + static_cast<std::size_t>(b.num_sides) > bsp.brush_sides.size()) {
                in_.fail("brush sides out of range");
            }
            bsp.brushes.push_back(b);
        });
        for_each(bsp_lump::LeafBrushes, 2, [&](detail::BinaryReader& r) {
            const std::uint16_t b = r.u16();
            if (b >= bsp.brushes.size()) {
                in_.fail("leaf brush out of range");
            }
            bsp.leaf_brushes.push_back(b);
        });
    }

    void parse_areas(BspFile& bsp) {
        for_each(bsp_lump::ClipPortalVerts, 12, [&](detail::BinaryReader& r) { bsp.clip_portal_verts.push_back(vec3(r)); });
        for_each(bsp_lump::AreaPortals, 12, [&](detail::BinaryReader& r) {
            BspAreaPortal a;
            a.key = r.u16();
            a.other_area = r.u16();
            a.first_clip_vert = r.u16();
            a.num_clip_verts = r.u16();
            a.plane = r.i32();
            if (std::size_t{a.first_clip_vert} + a.num_clip_verts > bsp.clip_portal_verts.size() || a.plane < 0 ||
                static_cast<std::size_t>(a.plane) >= bsp.planes.size()) {
                in_.fail("area portal out of range");
            }
            bsp.area_portals.push_back(a);
        });
        for_each(bsp_lump::Areas, 8, [&](detail::BinaryReader& r) {
            BspArea a;
            a.num_portals = r.i32();
            a.first_portal = r.i32();
            if (a.num_portals < 0 || a.first_portal < 0 ||
                static_cast<std::size_t>(a.first_portal) + static_cast<std::size_t>(a.num_portals) > bsp.area_portals.size()) {
                in_.fail("area portals out of range");
            }
            bsp.areas.push_back(a);
        });
        for (const auto& portal : bsp.area_portals) {
            if (portal.other_area >= bsp.areas.size()) {
                in_.fail("area portal leads to a missing area");
            }
        }
    }

    // Header: i32 cluster count, then per cluster i32 PVS and PAS offsets
    // into the lump. Rows are run-length compressed (see decompress).
    void parse_visibility(BspFile& bsp) {
        const auto bytes = lump_data(bsp_lump::Visibility);
        if (bytes.empty()) {
            return;
        }
        detail::BinaryReader r(bytes, "BSP visibility");
        auto& vis = bsp.visibility;
        vis.clusters = r.i32();
        if (vis.clusters < 0 || static_cast<std::uint64_t>(vis.clusters) * 8 > r.remaining()) {
            in_.fail("visibility cluster count out of range");
        }
        for (std::int32_t c = 0; c < vis.clusters; ++c) {
            const std::int32_t pvs = r.i32();
            const std::int32_t pas = r.i32();
            if (pvs < 0 || pas < 0 || static_cast<std::size_t>(pvs) >= bytes.size() ||
                static_cast<std::size_t>(pas) >= bytes.size()) {
                in_.fail("visibility offset out of range");
            }
            vis.offsets.push_back({pvs, pas});
        }
        vis.data.assign(bytes.begin(), bytes.end());
        for (const auto& leaf : bsp.leafs) {
            if (leaf.cluster >= vis.clusters) {
                in_.fail("leaf cluster out of range");
            }
        }
    }

    // Collision for brush models: blocks of {i32 model, i32 data size,
    // i32 text size, i32 solid count}, the solids (each i32 size + data, as in
    // .phy files), then KeyValues text; a model of -1 ends the list.
    void parse_collision(BspFile& bsp) {
        const auto bytes = lump_data(bsp_lump::PhysCollide);
        detail::BinaryReader r(bytes, "BSP collision");
        std::size_t at = 0;
        while (at + 16 <= bytes.size()) {
            r.seek(at);
            const std::int32_t model = r.i32();
            if (model == -1) {
                return;
            }
            const std::int32_t data_size = r.i32();
            const std::int32_t text_size = r.i32();
            const std::int32_t solids = r.i32();
            if (model < 0 || static_cast<std::size_t>(model) >= bsp.models.size() || data_size < 0 || text_size < 0 ||
                solids < 0 || static_cast<std::uint64_t>(data_size) + static_cast<std::uint64_t>(text_size) >
                                  bytes.size() - (at + 16)) {
                in_.fail("collision block out of range");
            }
            BspCollisionModel cm;
            cm.model = model;
            std::size_t solid = at + 16;
            const std::size_t data_end = solid + static_cast<std::size_t>(data_size);
            for (std::int32_t k = 0; k < solids; ++k) {
                r.seek(solid);
                const std::int32_t size = r.i32();
                if (size < 0 || solid + 4 + static_cast<std::size_t>(size) > data_end) {
                    in_.fail("collision solid out of range");
                }
                cm.solids.push_back(detail::parse_physics_solid(bytes, solid + 4, static_cast<std::size_t>(size), r));
                solid += 4 + static_cast<std::size_t>(size);
            }
            if (solid != data_end) {
                in_.fail("collision solids do not fill their block");
            }
            std::string_view text(reinterpret_cast<const char*>(bytes.data() + data_end), static_cast<std::size_t>(text_size));
            if (const auto nul = text.find('\0'); nul != std::string_view::npos) {
                text = text.substr(0, nul);
            }
            cm.text = parse_keyvalues(text);
            bsp.collision.push_back(std::move(cm));
            at = data_end + static_cast<std::size_t>(text_size);
        }
        if (!bytes.empty()) {
            in_.fail("collision lump has no end marker");
        }
    }

    // Detail props, version 2: model names (128 bytes each), then 40-byte
    // props. There is no sprite dictionary in this version.
    void parse_detail_props(BspFile& bsp, std::span<const std::byte> bytes) {
        detail::BinaryReader r(bytes, "BSP detail props");
        const std::int32_t names = r.i32();
        if (names < 0 || static_cast<std::uint64_t>(names) * kStaticPropNameSize > r.remaining()) {
            in_.fail("detail prop model count out of range");
        }
        for (std::int32_t n = 0; n < names; ++n) {
            const auto raw = r.bytes(kStaticPropNameSize);
            std::string name;
            for (std::byte b : raw) {
                if (b == std::byte{0}) {
                    break;
                }
                name.push_back(static_cast<char>(b));
            }
            bsp.detail_prop_models.push_back(normalize_game_path(name));
        }
        const std::int32_t props = r.i32();
        // Maps recompiled by the Unofficial Patch carry 4 trailing bytes
        // (usually zero, sometimes leftover memory) after the props.
        if (props < 0 || (static_cast<std::uint64_t>(props) * 40 != r.remaining() &&
                          static_cast<std::uint64_t>(props) * 40 + 4 != r.remaining())) {
            in_.fail("detail prop count does not match the lump size");
        }
        for (std::int32_t p = 0; p < props; ++p) {
            const std::size_t start = r.pos();
            BspDetailProp d;
            d.origin = vec3(r);
            d.angles = vec3(r);
            d.model = r.u16();
            d.leaf = r.u16();
            for (auto& c : d.lighting) {
                c = r.u8();
            }
            d.first_light_style = r.u32();
            d.light_style_count = r.u8();
            // Three more bytes, often 0xCD (uninitialised memory in the compiler).
            if (d.model >= bsp.detail_prop_models.size()) {
                in_.fail("detail prop references missing model");
            }
            bsp.detail_props.push_back(d);
            r.seek(start + 40);
        }
    }

    // Detail prop light styles: i32 count, then 5-byte {ColorRGBExp32, style}.
    void parse_detail_light_styles(BspFile& bsp, std::span<const std::byte> bytes) {
        detail::BinaryReader r(bytes, "BSP detail prop lighting");
        const std::int32_t count = r.i32();
        if (count < 0 || static_cast<std::uint64_t>(count) * 5 != r.remaining()) {
            in_.fail("detail light style count does not match the lump size");
        }
        for (std::int32_t i = 0; i < count; ++i) {
            BspDetailLightStyle s;
            for (auto& c : s.lighting) {
                c = r.u8();
            }
            s.style = r.u8();
            bsp.detail_light_styles.push_back(s);
        }
    }

    void parse_game_lump(BspFile& bsp) {
        const auto bytes = lump_data(bsp_lump::GameLump);
        if (bytes.empty()) {
            return;
        }
        detail::BinaryReader dir(bytes, "BSP game lump");
        const std::int32_t count = dir.i32();
        bool details = true;
        for (std::int32_t i = 0; i < count; ++i) {
            const std::uint32_t id = dir.u32();
            dir.u16(); // flags
            const std::uint16_t version = dir.u16();
            const std::int32_t offset = dir.i32();
            const std::int32_t length = dir.i32();
            if (offset < 0 || length < 0 || static_cast<std::uint64_t>(offset) + length > data_.size()) {
                in_.fail("game lump out of range");
            }
            const auto sub = data_.subspan(static_cast<std::size_t>(offset), static_cast<std::size_t>(length));
            if (id == 0x64707270u) { // 'dprp'
                // The game reads version 2 alone; a map with another (two of
                // the Antitribu mod's have 4, a later compiler's) loads
                // without its detail props and their light styles, as the
                // original's does (client.dll 0x100e0700: "Map uses old
                // detail prop file format.. ignoring detail props").
                if (version != 2) {
                    details = false;
                    bsp.notes.push_back("detail props of version " + std::to_string(version) +
                                        " left out (the game reads version 2)");
                    continue;
                }
                parse_detail_props(bsp, sub);
                continue;
            }
            if (id == 0x64706c74u) { // 'dplt'
                parse_detail_light_styles(bsp, sub);
                continue;
            }
            if (id == kMapChangesPart) { // OpenBL's: where a mod changed what is solid.
                detail::BinaryReader r(sub, "BSP map changes");
                const std::int32_t boxes = r.i32();
                if (boxes < 0 || static_cast<std::uint64_t>(boxes) * 24 > r.remaining()) {
                    in_.fail("map change count out of range");
                }
                for (std::int32_t b = 0; b < boxes; ++b) {
                    const Vec3 lo = vec3(r);
                    bsp.changed_boxes.push_back({lo, vec3(r)});
                }
                continue;
            }
            if (id != kStaticPropPart) {
                continue;
            }
            if (version != 4) {
                in_.fail("unsupported static prop version " + std::to_string(version));
            }
            BspStaticPropLump lump = parse_static_prop_lump(sub);
            for (const std::string& name : lump.models) {
                bsp.static_prop_models.push_back(normalize_game_path(name));
            }
            bsp.static_props = std::move(lump.props);
        }
        if (!details) {
            bsp.detail_light_styles.clear();
        }
    }

    std::span<const std::byte> data_;
    detail::BinaryReader in_;
    std::array<Lump, bsp_lump::Count> lumps_{};
};

} // namespace

std::vector<std::uint8_t> BspVisibility::decompress(std::int32_t cluster, int kind) const {
    if (cluster < 0 || cluster >= clusters || kind < 0 || kind > 1) {
        throw FormatError("BSP visibility: cluster out of range");
    }
    const std::size_t bytes = (static_cast<std::size_t>(clusters) + 7) / 8;
    std::vector<std::uint8_t> out;
    out.reserve(bytes);
    // A zero byte is followed by a count of zero bytes; other bytes are literal.
    std::size_t i = static_cast<std::size_t>(offsets[static_cast<std::size_t>(cluster)][static_cast<std::size_t>(kind)]);
    while (out.size() < bytes) {
        if (i >= data.size()) {
            throw FormatError("BSP visibility: row runs past the end of the data");
        }
        const auto b = std::to_integer<std::uint8_t>(data[i++]);
        if (b != 0) {
            out.push_back(b);
            continue;
        }
        if (i >= data.size()) {
            throw FormatError("BSP visibility: row runs past the end of the data");
        }
        out.insert(out.end(), std::to_integer<std::uint8_t>(data[i++]), 0);
    }
    if (out.size() != bytes) {
        throw FormatError("BSP visibility: row overruns the cluster count");
    }
    return out;
}

namespace {

Vec3 lerp(const Vec3& a, const Vec3& b, float t) {
    return {a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t};
}

std::array<float, 2> texture_uv(const BspFile& bsp, const BspTexInfo& ti, const Vec3& p) {
    float w = 1.0f;
    float h = 1.0f;
    if (ti.texdata >= 0 && static_cast<std::size_t>(ti.texdata) < bsp.texdatas.size()) {
        const auto& td = bsp.texdatas[static_cast<std::size_t>(ti.texdata)];
        w = td.width > 0 ? static_cast<float>(td.width) : 1.0f;
        h = td.height > 0 ? static_cast<float>(td.height) : 1.0f;
    }
    const auto& s = ti.texture_vecs[0];
    const auto& t = ti.texture_vecs[1];
    return {(p[0] * s[0] + p[1] * s[1] + p[2] * s[2] + s[3]) / w, (p[0] * t[0] + p[1] * t[1] + p[2] * t[2] + t[3]) / h};
}

std::array<float, 2> lightmap_uv(const BspFace& face, const BspTexInfo& ti, const Vec3& p) {
    const auto& s = ti.lightmap_vecs[0];
    const auto& t = ti.lightmap_vecs[1];
    return {p[0] * s[0] + p[1] * s[1] + p[2] * s[2] + s[3] - static_cast<float>(face.lightmap_mins[0]),
            p[0] * t[0] + p[1] * t[1] + p[2] * t[2] + t[3] - static_cast<float>(face.lightmap_mins[1])};
}

} // namespace

std::array<float, 3> decode_rgbe(const std::byte* luxel) {
    const float scale = std::ldexp(1.0f, static_cast<std::int8_t>(luxel[3])) / 255.0f;
    return {static_cast<float>(luxel[0]) * scale, static_cast<float>(luxel[1]) * scale,
            static_cast<float>(luxel[2]) * scale};
}

bool marked_luxel(const std::byte* luxel) {
    const auto r = std::to_integer<unsigned>(luxel[0]), g = std::to_integer<unsigned>(luxel[1]),
               b = std::to_integer<unsigned>(luxel[2]);
    const int exponent = static_cast<std::int8_t>(luxel[3]);
    // 159/0/0 at exponent 4 is 2544, at 5 5088; nothing lit is so red or so bright.
    if (exponent >= 3 && r >= 100 && g <= 2 && b <= 2) {
        return true;
    }
    // The first with more light added to it: over the maps, the red's excess
    // piles up from 2480 to 2660, warm and cool light either side of 2544.
    const float excess = std::ldexp(static_cast<float>(r) - static_cast<float>(std::max(g, b)), exponent);
    return excess >= 2460.0f && excess <= 2680.0f;
}

std::size_t repair_marked_luxels(BspFile& bsp) {
    std::size_t repaired = 0;
    std::vector<std::array<float, 3>> light;
    std::vector<std::uint8_t> bad, next;
    for (const BspFace& face : bsp.faces) {
        if (face.light_offset < 0 || face.style_count() == 0 || face.lightmap_size[0] < 0 || face.lightmap_size[1] < 0 ||
            face.texinfo >= bsp.texinfos.size()) {
            continue;
        }
        const std::size_t w = static_cast<std::size_t>(face.lightmap_size[0]) + 1;
        const std::size_t h = static_cast<std::size_t>(face.lightmap_size[1]) + 1;
        const bool bump = (bsp.texinfos[face.texinfo].flags & surf_flags::BumpLight) != 0;
        const std::size_t blocks = face.style_count() * (bump ? 4 : 1);
        for (std::size_t k = 0; k < blocks; ++k) {
            const std::size_t at = static_cast<std::size_t>(face.light_offset) + k * w * h * 4;
            if (at + w * h * 4 > bsp.lighting.size()) {
                break;
            }
            std::byte* block = bsp.lighting.data() + at;
            bad.assign(w * h, 0);
            std::size_t left = 0;
            for (std::size_t i = 0; i < w * h; ++i) {
                bad[i] = marked_luxel(block + i * 4) ? 1 : 0;
                left += bad[i];
            }
            if (left == 0) {
                continue;
            }
            repaired += left;
            light.resize(w * h);
            for (std::size_t i = 0; i < w * h; ++i) {
                light[i] = bad[i] ? std::array<float, 3>{} : decode_rgbe(block + i * 4);
            }
            // A ring at a time, from the lit luxels inwards.
            while (left > 0) {
                next = bad;
                std::size_t filled = 0;
                for (std::size_t y = 0; y < h; ++y) {
                    for (std::size_t x = 0; x < w; ++x) {
                        if (!bad[y * w + x]) {
                            continue;
                        }
                        std::array<float, 3> sum{};
                        int n = 0;
                        for (int dy = -1; dy <= 1; ++dy) {
                            for (int dx = -1; dx <= 1; ++dx) {
                                const std::ptrdiff_t nx = static_cast<std::ptrdiff_t>(x) + dx;
                                const std::ptrdiff_t ny = static_cast<std::ptrdiff_t>(y) + dy;
                                if (nx < 0 || ny < 0 || nx >= static_cast<std::ptrdiff_t>(w) ||
                                    ny >= static_cast<std::ptrdiff_t>(h) ||
                                    bad[static_cast<std::size_t>(ny) * w + static_cast<std::size_t>(nx)]) {
                                    continue;
                                }
                                const auto& c = light[static_cast<std::size_t>(ny) * w + static_cast<std::size_t>(nx)];
                                sum = {sum[0] + c[0], sum[1] + c[1], sum[2] + c[2]};
                                ++n;
                            }
                        }
                        if (n > 0) {
                            light[y * w + x] = {sum[0] / static_cast<float>(n), sum[1] / static_cast<float>(n),
                                                sum[2] / static_cast<float>(n)};
                            next[y * w + x] = 0;
                            ++filled;
                        }
                    }
                }
                if (filled == 0) {
                    break; // No lit luxel in the block: what is left is black.
                }
                bad = next;
                left -= filled;
            }
            // Back into the lump, as the exponent and mantissas that hold them.
            for (std::size_t i = 0; i < w * h; ++i) {
                if (!marked_luxel(block + i * 4)) {
                    continue;
                }
                const std::array<float, 3> c = bad[i] ? std::array<float, 3>{} : light[i];
                const float top = std::max({c[0], c[1], c[2]}) * 255.0f;
                int exponent = 0;
                if (top > 0.0f) {
                    exponent = std::clamp(static_cast<int>(std::ceil(std::log2(top / 255.0f))), -127, 127);
                }
                const float scale = 255.0f / std::ldexp(1.0f, exponent);
                for (std::size_t ch = 0; ch < 3; ++ch) {
                    block[i * 4 + ch] = static_cast<std::byte>(
                        static_cast<std::uint8_t>(std::clamp(std::lround(c[ch] * scale), 0L, 255L)));
                }
                block[i * 4 + 3] = static_cast<std::byte>(static_cast<std::int8_t>(top > 0.0f ? exponent : 0));
            }
        }
    }
    return repaired;
}

std::size_t BspFace::style_count() const {
    std::size_t n = 0;
    while (n < styles.size() && styles[n] != 255) {
        ++n;
    }
    return n;
}

std::vector<Vec3> BspFile::face_polygon(const BspFace& face) const {
    std::vector<Vec3> out;
    out.reserve(face.num_edges);
    for (std::size_t e = 0; e < face.num_edges; ++e) {
        out.push_back(face_corner(face, e));
    }
    return out;
}

const Vec3& BspFile::face_corner(const BspFace& face, std::size_t corner) const {
    const std::int32_t se = surf_edges[static_cast<std::size_t>(face.first_edge) + corner];
    const auto& edge = edges[static_cast<std::size_t>(se < 0 ? -static_cast<std::int64_t>(se) : se)];
    return vertices[se >= 0 ? edge[0] : edge[1]];
}

BspBrushHull BspFile::brush_hull(std::size_t brush) const {
    BspBrushHull hull;
    if (brush >= brushes.size()) {
        return hull;
    }
    const BspBrush& b = brushes[brush];
    // Bevel planes only help box traces and never cut a correct brush; some
    // shipped bevels are wrong and would empty the hull, so they are skipped.
    std::vector<const BspPlane*> sides;
    for (std::int32_t s = 0; s < b.num_sides; ++s) {
        const auto side = static_cast<std::size_t>(b.first_side + s);
        if (side < brush_sides.size() && brush_sides[side].plane < planes.size() && brush_sides[side].bevel == 0) {
            sides.push_back(&planes[brush_sides[side].plane]);
        }
    }
    using D3 = std::array<double, 3>;
    auto dot = [](const D3& a, const Vec3& n) { return a[0] * n[0] + a[1] * n[1] + a[2] * n[2]; };
    constexpr double kHuge = 65536.0;
    constexpr double kEpsilon = 0.01;
    constexpr float kBig = static_cast<float>(kHuge);
    hull.min = {kBig, kBig, kBig};
    hull.max = {-kBig, -kBig, -kBig};
    for (std::size_t i = 0; i < sides.size(); ++i) {
        const BspPlane& p = *sides[i];
        // A large square on the plane, wound to face outwards.
        const D3 n{p.normal[0], p.normal[1], p.normal[2]};
        const D3 up = std::abs(n[2]) < 0.9 ? D3{0, 0, 1} : D3{1, 0, 0};
        D3 u{up[1] * n[2] - up[2] * n[1], up[2] * n[0] - up[0] * n[2], up[0] * n[1] - up[1] * n[0]};
        const double ul = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
        for (double& c : u) {
            c /= ul;
        }
        const D3 v{n[1] * u[2] - n[2] * u[1], n[2] * u[0] - n[0] * u[2], n[0] * u[1] - n[1] * u[0]};
        std::vector<D3> poly;
        static constexpr double kCorners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}}; // Counter-clockwise about n.
        for (const auto& [su, sv] : kCorners) {
            poly.push_back({n[0] * p.dist + (u[0] * su + v[0] * sv) * kHuge, n[1] * p.dist + (u[1] * su + v[1] * sv) * kHuge,
                            n[2] * p.dist + (u[2] * su + v[2] * sv) * kHuge});
        }
        // Keep the part behind every other side.
        for (std::size_t j = 0; j < sides.size() && poly.size() >= 3; ++j) {
            if (j == i) {
                continue;
            }
            const BspPlane& q = *sides[j];
            if (q.normal == p.normal && q.dist == p.dist) {
                continue; // Duplicate plane.
            }
            std::vector<D3> out;
            for (std::size_t k = 0; k < poly.size(); ++k) {
                const D3& a = poly[k];
                const D3& c = poly[(k + 1) % poly.size()];
                const double da = dot(a, q.normal) - q.dist;
                const double dc = dot(c, q.normal) - q.dist;
                if (da <= kEpsilon) {
                    out.push_back(a);
                }
                if ((da < -kEpsilon && dc > kEpsilon) || (da > kEpsilon && dc < -kEpsilon)) {
                    const double t = da / (da - dc);
                    out.push_back({a[0] + (c[0] - a[0]) * t, a[1] + (c[1] - a[1]) * t, a[2] + (c[2] - a[2]) * t});
                }
            }
            poly = std::move(out);
        }
        if (poly.size() < 3) {
            continue;
        }
        std::vector<Vec3> face;
        for (const D3& c : poly) {
            face.push_back({static_cast<float>(c[0]), static_cast<float>(c[1]), static_cast<float>(c[2])});
            for (std::size_t k = 0; k < 3; ++k) {
                hull.min[k] = std::min(hull.min[k], face.back()[k]);
                hull.max[k] = std::max(hull.max[k], face.back()[k]);
            }
        }
        hull.faces.push_back(std::move(face));
    }
    return hull;
}

bool BspFile::point_in_brush(std::size_t brush, const Vec3& point, float tolerance) const {
    if (brush >= brushes.size()) {
        return false;
    }
    const BspBrush& b = brushes[brush];
    for (std::int32_t s = 0; s < b.num_sides; ++s) {
        const auto side = static_cast<std::size_t>(b.first_side + s);
        if (side >= brush_sides.size() || brush_sides[side].plane >= planes.size()) {
            return false;
        }
        if (brush_sides[side].bevel != 0) {
            continue; // See brush_hull.
        }
        const BspPlane& p = planes[brush_sides[side].plane];
        if (p.normal[0] * point[0] + p.normal[1] * point[1] + p.normal[2] * point[2] - p.dist > tolerance) {
            return false;
        }
    }
    return true;
}

std::size_t BspFile::leaf_at(const Vec3& point) const {
    std::int32_t node = models.empty() ? 0 : models[0].head_node;
    while (node >= 0 && static_cast<std::size_t>(node) < nodes.size()) {
        const BspNode& n = nodes[static_cast<std::size_t>(node)];
        const BspPlane& p = planes[static_cast<std::size_t>(n.plane)];
        const float d = p.normal[0] * point[0] + p.normal[1] * point[1] + p.normal[2] * point[2] - p.dist;
        node = n.children[d >= 0 ? 0 : 1];
    }
    return node < 0 ? static_cast<std::size_t>(-static_cast<std::int64_t>(node) - 1) : 0;
}

std::int32_t BspFile::model_contents(std::size_t model, const Vec3& point) const {
    if (model >= models.size()) {
        return 0;
    }
    std::int32_t node = models[model].head_node;
    // A tree is no deeper than it has nodes: a file with a loop in it ends.
    for (std::size_t steps = 0; node >= 0 && static_cast<std::size_t>(node) < nodes.size() && steps <= nodes.size();
         ++steps) {
        const BspNode& n = nodes[static_cast<std::size_t>(node)];
        const BspPlane& p = planes[static_cast<std::size_t>(n.plane)];
        const float d = p.normal[0] * point[0] + p.normal[1] * point[1] + p.normal[2] * point[2] - p.dist;
        node = n.children[d >= 0 ? 0 : 1];
    }
    const auto leaf = static_cast<std::size_t>(-static_cast<std::int64_t>(node) - 1);
    return node < 0 && leaf < leafs.size() ? leafs[leaf].contents : 0;
}

std::vector<bool> BspFile::sky_visible_leaves() const {
    std::vector<bool> out(leafs.size(), visibility.clusters <= 0);
    if (visibility.clusters <= 0) {
        return out;
    }
    const std::size_t bytes = (static_cast<std::size_t>(visibility.clusters) + 7) / 8;
    std::vector<std::uint8_t> seen(bytes, 0);
    std::vector<bool> joined(static_cast<std::size_t>(visibility.clusters), false);
    for (const BspLeaf& leaf : leafs) {
        if (leaf.cluster < 0 || leaf.cluster >= visibility.clusters || joined[static_cast<std::size_t>(leaf.cluster)]) {
            continue;
        }
        bool sky = false;
        for (std::uint16_t i = 0; i < leaf.num_leaf_faces && !sky; ++i) {
            const std::size_t lf = std::size_t{leaf.first_leaf_face} + i;
            if (lf >= leaf_faces.size() || leaf_faces[lf] >= faces.size()) {
                continue;
            }
            const std::size_t ti = faces[leaf_faces[lf]].texinfo;
            sky = ti < texinfos.size() && (texinfos[ti].flags & surf_flags::Sky) != 0;
        }
        if (!sky) {
            continue;
        }
        joined[static_cast<std::size_t>(leaf.cluster)] = true;
        std::vector<std::uint8_t> row;
        try {
            row = visibility.decompress(leaf.cluster);
        } catch (const FormatError&) {
            return std::vector<bool>(leafs.size(), true); // Unreadable visibility: the sky everywhere.
        }
        for (std::size_t b = 0; b < bytes && b < row.size(); ++b) {
            seen[b] |= row[b];
        }
    }
    for (std::size_t l = 0; l < leafs.size(); ++l) {
        const std::int32_t c = leafs[l].cluster;
        out[l] = c >= 0 && c < visibility.clusters && (seen[static_cast<std::size_t>(c) >> 3] & (1u << (c & 7))) != 0;
    }
    return out;
}

namespace {

// Recursive segment test through the BSP tree.
bool trace_node(const BspFile& bsp, std::int32_t node, const Vec3& a, const Vec3& b, std::int32_t mask, int depth) {
    if (node < 0) {
        const auto leaf = static_cast<std::size_t>(-static_cast<std::int64_t>(node) - 1);
        return leaf < bsp.leafs.size() && (bsp.leafs[leaf].contents & mask) != 0;
    }
    if (depth > 256 || static_cast<std::size_t>(node) >= bsp.nodes.size()) {
        return false;
    }
    const BspNode& n = bsp.nodes[static_cast<std::size_t>(node)];
    const BspPlane& p = bsp.planes[static_cast<std::size_t>(n.plane)];
    const float da = p.normal[0] * a[0] + p.normal[1] * a[1] + p.normal[2] * a[2] - p.dist;
    const float db = p.normal[0] * b[0] + p.normal[1] * b[1] + p.normal[2] * b[2] - p.dist;
    if (da >= 0 && db >= 0) {
        return trace_node(bsp, n.children[0], a, b, mask, depth + 1);
    }
    if (da < 0 && db < 0) {
        return trace_node(bsp, n.children[1], a, b, mask, depth + 1);
    }
    const float t = da / (da - db);
    const Vec3 mid = lerp(a, b, t);
    const int near_side = da >= 0 ? 0 : 1;
    return trace_node(bsp, n.children[near_side], a, mid, mask, depth + 1) ||
           trace_node(bsp, n.children[1 - near_side], mid, b, mask, depth + 1);
}

// True if `p`, on the face's plane, is inside the face's convex polygon.
bool face_contains(const BspFile& bsp, const BspFace& face, const Vec3& p) {
    const Vec3& n = bsp.planes[face.plane].normal;
    bool inside_pos = true, inside_neg = true; // Either winding.
    for (std::size_t e = 0; e < face.num_edges; ++e) {
        const std::int32_t se = bsp.surf_edges[static_cast<std::size_t>(face.first_edge) + e];
        const auto& edge = bsp.edges[static_cast<std::size_t>(se < 0 ? -static_cast<std::int64_t>(se) : se)];
        const Vec3& v0 = bsp.vertices[se >= 0 ? edge[0] : edge[1]];
        const Vec3& v1 = bsp.vertices[se >= 0 ? edge[1] : edge[0]];
        const Vec3 d{v1[0] - v0[0], v1[1] - v0[1], v1[2] - v0[2]};
        const Vec3 q{p[0] - v0[0], p[1] - v0[1], p[2] - v0[2]};
        const Vec3 c{d[1] * q[2] - d[2] * q[1], d[2] * q[0] - d[0] * q[2], d[0] * q[1] - d[1] * q[0]};
        const float s = c[0] * n[0] + c[1] * n[1] + c[2] * n[2];
        inside_pos = inside_pos && s >= -0.01f;
        inside_neg = inside_neg && s <= 0.01f;
    }
    return face.num_edges >= 3 && (inside_pos || inside_neg);
}

enum class SurfaceTrace { Miss, Hit, Blocked, Sky };

SurfaceTrace trace_surface(const BspFile& bsp, std::int32_t node, const Vec3& a, const Vec3& b, int depth,
                           BspSurfaceHit& hit) {
    if (node < 0) {
        const auto leaf = static_cast<std::size_t>(-static_cast<std::int64_t>(node) - 1);
        return leaf < bsp.leafs.size() && (bsp.leafs[leaf].contents & contents::Solid) ? SurfaceTrace::Blocked
                                                                                        : SurfaceTrace::Miss;
    }
    if (depth > 256 || static_cast<std::size_t>(node) >= bsp.nodes.size()) {
        return SurfaceTrace::Miss;
    }
    const BspNode& n = bsp.nodes[static_cast<std::size_t>(node)];
    const BspPlane& p = bsp.planes[static_cast<std::size_t>(n.plane)];
    const float da = p.normal[0] * a[0] + p.normal[1] * a[1] + p.normal[2] * a[2] - p.dist;
    const float db = p.normal[0] * b[0] + p.normal[1] * b[1] + p.normal[2] * b[2] - p.dist;
    if ((da >= 0) == (db >= 0)) {
        return trace_surface(bsp, n.children[da >= 0 ? 0 : 1], a, b, depth + 1, hit);
    }
    const Vec3 mid = lerp(a, b, da / (da - db));
    const int near_side = da >= 0 ? 0 : 1;
    if (const auto r = trace_surface(bsp, n.children[near_side], a, mid, depth + 1, hit); r != SurfaceTrace::Miss) {
        return r;
    }
    for (std::size_t i = 0; i < n.num_faces; ++i) {
        const std::size_t f = static_cast<std::size_t>(n.first_face) + i;
        const BspFace& face = bsp.faces[f];
        if (face.side != near_side || face.dispinfo >= 0 || face.texinfo >= bsp.texinfos.size()) {
            continue;
        }
        const BspTexInfo& ti = bsp.texinfos[face.texinfo];
        if ((ti.flags & (surf_flags::Sky | surf_flags::Sky2D)) && face_contains(bsp, face, mid)) {
            return SurfaceTrace::Sky;
        }
        if (face.light_offset < 0 || face.style_count() == 0 ||
            (ti.flags & (surf_flags::Sky | surf_flags::Sky2D | surf_flags::NoDraw)) || !face_contains(bsp, face, mid)) {
            continue;
        }
        const auto uv = lightmap_uv(face, ti, mid);
        hit.face = f;
        hit.point = mid;
        hit.luxel = {std::clamp(uv[0], 0.0f, static_cast<float>(face.lightmap_size[0])),
                     std::clamp(uv[1], 0.0f, static_cast<float>(face.lightmap_size[1]))};
        return SurfaceTrace::Hit;
    }
    return trace_surface(bsp, n.children[1 - near_side], mid, b, depth + 1, hit);
}

} // namespace

bool BspFile::segment_blocked(const Vec3& a, const Vec3& b, std::int32_t mask) const {
    if (nodes.empty() || models.empty()) {
        return false;
    }
    return trace_node(*this, models[0].head_node, a, b, mask, 0);
}

std::optional<BspSurfaceHit> BspFile::trace_lightmap(const Vec3& a, const Vec3& b, bool* sky) const {
    BspSurfaceHit hit;
    const SurfaceTrace r =
        nodes.empty() || models.empty() ? SurfaceTrace::Miss : trace_surface(*this, models[0].head_node, a, b, 0, hit);
    if (sky) {
        *sky = r == SurfaceTrace::Sky;
    }
    if (r != SurfaceTrace::Hit) {
        return std::nullopt;
    }
    return hit;
}

void BspFile::set_entities(std::vector<BspEntityPairs> pairs) {
    entity_pairs = std::move(pairs);
    entities.clear();
    for (const BspEntityPairs& entity : entity_pairs) {
        entities.emplace_back();
        for (const auto& [key, value] : entity) {
            entities.back()[key] = value; // The last of a repeated key wins.
        }
    }
}

BspFile parse_bsp(std::span<const std::byte> data) {
    return Parser(data).run();
}

std::vector<BspEntity> parse_bsp_entities(std::string_view text) {
    std::vector<BspEntity> out;
    for (const BspEntityPairs& pairs : parse_bsp_entity_pairs(text)) {
        BspEntity& entity = out.emplace_back();
        for (const auto& [key, value] : pairs) {
            entity[key] = value;
        }
    }
    return out;
}

bool game_class(std::string_view classname) {
    // The classes the maps name that no string in vampire.dll does, in any
    // case (its factory dictionary is case-blind).
    static constexpr std::string_view kNone[] = {"ent_angl", "ai_script_conditions", "ambient_location"};
    return std::none_of(std::begin(kNone), std::end(kNone),
                        [&](std::string_view n) { return iequals(n, classname); });
}

std::optional<std::array<float, 9>> brush_turn(std::string_view classname, std::string_view angles) {
    if (!iequals(classname, "func_door_rotating") && !iequals(classname, "func_brush")) {
        return std::nullopt;
    }
    Vec3 a{};
    std::sscanf(std::string(angles).c_str(), "%f %f %f", &a[0], &a[1], &a[2]);
    if (std::all_of(a.begin(), a.end(), [](float x) { return std::fmod(x, 360.0f) == 0.0f; })) {
        return std::nullopt;
    }
    // Source's angle matrix: roll about x, pitch about y, yaw about z.
    constexpr float kRad = 3.14159265f / 180.0f;
    const float sp = std::sin(a[0] * kRad), cp = std::cos(a[0] * kRad);
    const float sy = std::sin(a[1] * kRad), cy = std::cos(a[1] * kRad);
    const float sr = std::sin(a[2] * kRad), cr = std::cos(a[2] * kRad);
    return std::array<float, 9>{cp * cy, sr * sp * cy - cr * sy, cr * sp * cy + sr * sy,
                                cp * sy, sr * sp * sy + cr * cy, cr * sp * sy - sr * cy,
                                -sp,     sr * cp,                cr * cp};
}

namespace {

// Three numbers with a comma after one or more ("-43.767, 88.68, 916.2")
// lose the commas. The original takes a vector apart at white space alone and
// reads each piece by atof (UTIL_StringToFloatArray, vampire.dll 0x101d0310),
// which stops at the comma; sscanf would stop there for good. No map of the
// game has one; the Unofficial Patch's la_ventruetower_3 (the Sheriff's bats)
// and hw_warrens_5, and maps of other mods do.
void drop_vector_commas(std::string& value) {
    if (value.find(',') == std::string::npos) {
        return;
    }
    std::string out;
    int pieces = 0;
    std::size_t pos = 0;
    const auto space = [](char c) { return c == ' ' || c == '\t'; };
    while (pos < value.size()) {
        if (space(value[pos])) {
            ++pos;
            continue;
        }
        std::size_t end = pos;
        while (end < value.size() && !space(value[end])) {
            ++end;
        }
        std::string piece = value.substr(pos, end - pos);
        if (piece.back() == ',') {
            piece.pop_back();
        }
        const char* const first = piece.c_str();
        char* last = nullptr;
        std::strtod(first, &last);
        if (piece.empty() || last != first + piece.size() || ++pieces > 3) {
            return; // No vector: an output, a list of names.
        }
        out += (out.empty() ? "" : " ") + piece;
        pos = end;
    }
    if (pieces == 3) {
        value = std::move(out);
    }
}

} // namespace

std::vector<BspEntityPairs> parse_bsp_entity_pairs(std::string_view text) {
    std::vector<BspEntityPairs> out;
    for (BspEntityBlock& block : parse_bsp_entity_blocks(text)) {
        for (auto& [key, value] : block.pairs) {
            drop_vector_commas(value);
        }
        out.push_back(std::move(block.pairs));
    }
    return out;
}

std::vector<BspEntityBlock> parse_bsp_entity_blocks(std::string_view text) {
    std::vector<BspEntityBlock> out;
    std::size_t pos = 0;
    // Also skips "//" comment lines, which the Unofficial Patch uses to disable
    // entity outputs (la_bradbury_2).
    auto skip_space = [&] {
        for (;;) {
            while (pos < text.size() &&
                   (text[pos] == ' ' || text[pos] == '\t' || text[pos] == '\r' || text[pos] == '\n')) {
                ++pos;
            }
            if (pos + 1 < text.size() && text[pos] == '/' && text[pos + 1] == '/') {
                while (pos < text.size() && text[pos] != '\n') {
                    ++pos;
                }
                continue;
            }
            return;
        }
    };
    // Values may contain \" (Python code in entity I/O); other backslashes are literal.
    auto quoted = [&](std::string& value) {
        skip_space();
        if (pos >= text.size() || text[pos] != '"') {
            return false;
        }
        value.clear();
        for (++pos; pos < text.size(); ++pos) {
            if (text[pos] == '\\' && pos + 1 < text.size() && text[pos + 1] == '"') {
                value.push_back('"');
                ++pos;
            } else if (text[pos] == '"') {
                ++pos;
                return true;
            } else {
                value.push_back(text[pos]);
            }
        }
        throw FormatError("BSP entities: unterminated string");
    };
    // A token that is no quoted string is a word, as the original reads one
    // (MapEntity_ParseToken, vampire.dll 0x10136ce0): to the next white
    // space or one of {}()', quotes in it and all. The Antitribu mod's
    // la_library_1 has `]"OnTrigger" "downstairsbttn,SetState,..."`: a key
    // of `]"OnTrigger"`, which no class reads, so that output is lost there
    // as it is here. False at an entity's closing brace.
    auto token = [&](std::string& value, bool& word) {
        if (quoted(value)) {
            word = false;
            return true;
        }
        if (pos >= text.size() || text[pos] == '}') {
            return false;
        }
        word = true;
        value.clear();
        const auto ends = [](char c) {
            return static_cast<unsigned char>(c) <= ' ' || c == '{' || c == '}' || c == '(' || c == ')' || c == '\'';
        };
        // (One of those characters is a token by itself.)
        const bool single = ends(text[pos]);
        do {
            value.push_back(text[pos++]);
        } while (!single && pos < text.size() && !ends(text[pos]));
        return true;
    };
    for (;;) {
        skip_space();
        if (pos >= text.size()) {
            break;
        }
        if (text[pos] != '{') {
            throw FormatError("BSP entities: expected '{'");
        }
        const std::size_t begin = pos;
        ++pos;
        BspEntityPairs entity;
        for (;;) {
            skip_space();
            if (pos >= text.size()) {
                throw FormatError("BSP entities: unterminated entity");
            }
            if (text[pos] == '}') {
                ++pos;
                break;
            }
            std::string key;
            std::string value;
            bool key_word = false, value_word = false;
            if (!token(key, key_word) || !token(value, value_word)) {
                // A key with nothing after it but the closing brace: the
                // entity ends there (the original's "closing brace without data").
                if (pos < text.size() && text[pos] == '}') {
                    continue;
                }
                throw FormatError("BSP entities: expected key and value");
            }
            // A word with a quote in it names nothing, and could not be
            // written back as a key or a value: left out.
            if ((key_word && key.find('"') != std::string::npos) || (value_word && value.find('"') != std::string::npos)) {
                continue;
            }
            // Text glued to a closing quote is an editing slip (the Unofficial
            // Patch's sp_giovanni_2b has `"...,"mop`); skip it to the end of the line.
            if (pos < text.size() && text[pos] != ' ' && text[pos] != '\t' && text[pos] != '\r' &&
                text[pos] != '\n' && text[pos] != '"' && text[pos] != '}') {
                while (pos < text.size() && text[pos] != '\n') {
                    ++pos;
                }
            }
            entity.emplace_back(std::move(key), std::move(value));
        }
        out.push_back({std::move(entity), begin, pos});
    }
    return out;
}

BspFaceMesh build_face_mesh(const BspFile& bsp, std::size_t face_index) {
    const BspFace& face = bsp.faces.at(face_index);
    const BspTexInfo& ti = bsp.texinfos[face.texinfo];
    const auto polygon = bsp.face_polygon(face);
    BspFaceMesh mesh;

    if (face.dispinfo < 0 && face.num_primitives > 0) {
        // T-junction-free triangulation: triangle strips over extra vertices on
        // the face's plane. Strip winding alternates, so each triangle is
        // oriented to match the polygon's winding (its Newell normal).
        Vec3 normal{};
        for (std::size_t i = 0; i < polygon.size(); ++i) {
            const Vec3& a = polygon[i];
            const Vec3& b = polygon[(i + 1) % polygon.size()];
            normal[0] += (a[1] - b[1]) * (a[2] + b[2]);
            normal[1] += (a[2] - b[2]) * (a[0] + b[0]);
            normal[2] += (a[0] - b[0]) * (a[1] + b[1]);
        }
        for (std::uint16_t k = 0; k < face.num_primitives; ++k) {
            const BspPrimitive& prim = bsp.primitives[std::size_t{face.first_primitive} + k];
            const auto base = static_cast<std::uint32_t>(mesh.positions.size());
            for (std::uint16_t v = 0; v < prim.vertex_count; ++v) {
                const Vec3& p = bsp.primitive_vertices[std::size_t{prim.first_vertex} + v];
                mesh.positions.push_back(p);
                mesh.uvs.push_back(texture_uv(bsp, ti, p));
                mesh.lightmap_uvs.push_back(lightmap_uv(face, ti, p));
                mesh.alphas.push_back(0.0f);
            }
            for (std::uint16_t i = 0; i + 2 < prim.index_count; ++i) {
                std::array<std::uint32_t, 3> t{};
                for (std::size_t c = 0; c < 3; ++c) {
                    t[c] = base + bsp.primitive_indices[std::size_t{prim.first_index} + i + c] - prim.first_vertex;
                }
                if (t[0] == t[1] || t[1] == t[2] || t[0] == t[2]) {
                    continue; // Degenerate join between strip runs.
                }
                const Vec3& a = mesh.positions[t[0]];
                const Vec3& b = mesh.positions[t[1]];
                const Vec3& c = mesh.positions[t[2]];
                const Vec3 u{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
                const Vec3 w{c[0] - a[0], c[1] - a[1], c[2] - a[2]};
                const Vec3 n{u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0]};
                if (n[0] * normal[0] + n[1] * normal[1] + n[2] * normal[2] < 0) {
                    std::swap(t[1], t[2]);
                }
                mesh.indices.insert(mesh.indices.end(), t.begin(), t.end());
            }
        }
        if (!mesh.indices.empty()) {
            return mesh;
        }
        mesh = {};
    }

    if (face.dispinfo < 0) {
        for (const Vec3& p : polygon) {
            mesh.positions.push_back(p);
            mesh.uvs.push_back(texture_uv(bsp, ti, p));
            mesh.lightmap_uvs.push_back(lightmap_uv(face, ti, p));
            mesh.alphas.push_back(0.0f);
        }
        for (std::uint32_t i = 2; i < polygon.size(); ++i) {
            mesh.indices.insert(mesh.indices.end(), {0u, i - 1, i});
        }
        return mesh;
    }

    const BspDispInfo& disp = bsp.dispinfos[static_cast<std::size_t>(face.dispinfo)];
    if (polygon.size() != 4) {
        throw FormatError("displacement face is not a quad");
    }
    // Rotate the corners so that the one nearest the start position comes first.
    std::size_t first = 0;
    float best = INFINITY;
    for (std::size_t i = 0; i < 4; ++i) {
        float d = 0;
        for (std::size_t k = 0; k < 3; ++k) {
            d += (polygon[i][k] - disp.start_position[k]) * (polygon[i][k] - disp.start_position[k]);
        }
        if (d < best) {
            best = d;
            first = i;
        }
    }
    std::array<Vec3, 4> c;
    for (std::size_t i = 0; i < 4; ++i) {
        c[i] = polygon[(first + i) % 4];
    }

    const auto n = static_cast<std::uint32_t>(disp.vertices_per_side());
    const float step = 1.0f / static_cast<float>(n - 1);
    for (std::uint32_t row = 0; row < n; ++row) {
        const Vec3 a = lerp(c[0], c[1], static_cast<float>(row) * step);
        const Vec3 b = lerp(c[3], c[2], static_cast<float>(row) * step);
        for (std::uint32_t col = 0; col < n; ++col) {
            const Vec3 base = lerp(a, b, static_cast<float>(col) * step);
            const BspDispVert& dv = bsp.dispverts[static_cast<std::size_t>(disp.first_vert) + row * n + col];
            mesh.positions.push_back({base[0] + dv.vector[0] * dv.distance, base[1] + dv.vector[1] * dv.distance,
                                      base[2] + dv.vector[2] * dv.distance});
            mesh.uvs.push_back(texture_uv(bsp, ti, base));
            // A displacement's lightmap is laid out along its own grid, not
            // the face's lightmap axes: x from the start corner along the
            // third corner's edge (the columns), y along the second's (the rows).
            mesh.lightmap_uvs.push_back({static_cast<float>(col) * step * static_cast<float>(face.lightmap_size[0]),
                                         static_cast<float>(row) * step * static_cast<float>(face.lightmap_size[1])});
            mesh.alphas.push_back(dv.alpha / 255.0f);
        }
    }
    for (std::uint32_t row = 0; row + 1 < n; ++row) {
        for (std::uint32_t col = 0; col + 1 < n; ++col) {
            const std::uint32_t i0 = row * n + col;
            const std::uint32_t i1 = i0 + 1;
            const std::uint32_t i2 = i0 + n;
            const std::uint32_t i3 = i2 + 1;
            // Alternate the diagonal so the grid is symmetric.
            if ((row + col) % 2 == 0) {
                mesh.indices.insert(mesh.indices.end(), {i0, i2, i3, i0, i3, i1});
            } else {
                mesh.indices.insert(mesh.indices.end(), {i0, i2, i1, i1, i2, i3});
            }
        }
    }
    return mesh;
}

namespace {

Vec3 sub3(const Vec3& a, const Vec3& b) {
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}

float dot3(const Vec3& a, const Vec3& b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

Vec3 cross3(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

// Adds the part of a decal centred near `origin` (in the face's model space)
// that lies on face `f`, moved by `offset` into world space.
void append_decal_piece(const BspFile& bsp, std::size_t f, const Vec3& origin, const Vec3& offset, float width,
                        float height, float reach, float behind, const Vec3* facing, std::int32_t entity,
                        std::vector<BspDecalPiece>& out) {
    const BspFace& face = bsp.faces[f];
    if (face.dispinfo >= 0 || face.plane >= bsp.planes.size() || face.texinfo >= bsp.texinfos.size()) {
        return;
    }
    // The face's own plane faces out of its front: `side` (the plane's
    // number's low bit, as vbsp writes it) tells how it lies against its
    // node's plane, the pair's even one, not against this.
    const BspPlane& plane = bsp.planes[face.plane];
    const Vec3 n{plane.normal[0], plane.normal[1], plane.normal[2]};
    const float d = dot3(n, origin) - plane.dist;
    // The decal must be in front of the face (or on it) and close.
    if (d < -behind || d > reach || (facing && dot3(n, *facing) < 0.5f)) {
        return;
    }
    const BspTexInfo& ti = bsp.texinfos[face.texinfo];
    using namespace surf_flags;
    if ((ti.flags & (NoDraw | Sky | Sky2D | Trigger | Skip | Hint)) != 0 || ti.texdata < 0 ||
        static_cast<std::size_t>(ti.texdata) >= bsp.texdatas.size() ||
        bsp.texdatas[static_cast<std::size_t>(ti.texdata)].material.starts_with("tools/")) {
        return; // Invisible: tool brushes (triggers, clips) take no decals.
    }
    // Decal axes on the face: up follows world +z on walls and world +y on
    // floors and ceilings; right completes a frame seen from the front.
    const Vec3 world_up = std::abs(n[2]) < 0.7f ? Vec3{0, 0, 1} : Vec3{0, 1, 0};
    Vec3 right = cross3(world_up, n);
    const float len = std::sqrt(dot3(right, right));
    for (float& c : right) {
        c /= len;
    }
    const Vec3 up = cross3(n, right);
    const Vec3 center{origin[0] - n[0] * d, origin[1] - n[1] * d, origin[2] - n[2] * d};
    // Clip the face polygon to the decal rectangle. Most faces of the plane
    // lie wholly outside one of its edges: told without a list made for them,
    // for a fight puts several stains a blow on the walls.
    const std::array<std::pair<Vec3, float>, 4> edges{{{right, width * 0.5f},
                                                        {Vec3{-right[0], -right[1], -right[2]}, width * 0.5f},
                                                        {up, height * 0.5f},
                                                        {Vec3{-up[0], -up[1], -up[2]}, height * 0.5f}}};
    std::array<bool, 4> reached{};
    for (std::size_t e = 0; e < face.num_edges; ++e) {
        const Vec3 p = sub3(bsp.face_corner(face, e), center);
        for (std::size_t k = 0; k < edges.size(); ++k) {
            reached[k] = reached[k] || dot3(p, edges[k].first) - edges[k].second <= 0.0f;
        }
    }
    if (std::ranges::find(reached, false) != reached.end()) {
        return;
    }
    std::vector<Vec3> poly = bsp.face_polygon(face);
    for (const auto& [axis, half] : edges) {
        std::vector<Vec3> clipped;
        for (std::size_t k = 0; k < poly.size(); ++k) {
            const Vec3& a = poly[k];
            const Vec3& b = poly[(k + 1) % poly.size()];
            const float da = dot3(sub3(a, center), axis) - half;
            const float db = dot3(sub3(b, center), axis) - half;
            if (da <= 0.0f) {
                clipped.push_back(a);
            }
            if ((da < 0.0f) != (db < 0.0f) && da != db) {
                const float t = da / (da - db);
                clipped.push_back({a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t});
            }
        }
        poly = std::move(clipped);
        if (poly.size() < 3) {
            return;
        }
    }
    BspDecalPiece piece;
    piece.face = f;
    piece.entity = entity;
    piece.normal = n;
    for (const Vec3& p : poly) {
        const Vec3 rel = sub3(p, center);
        piece.positions.push_back({p[0] + offset[0], p[1] + offset[1], p[2] + offset[2]});
        piece.uvs.push_back({dot3(rel, right) / width + 0.5f, 0.5f - dot3(rel, up) / height});
        piece.lightmap_uvs.push_back(lightmap_uv(face, ti, p));
    }
    out.push_back(std::move(piece));
}

// False where displacement `face` is surely out of the box of `size` around
// `origin`, by its corners and its vertices' farthest way from them: much
// cheaper than its mesh, which only the near ones are built for.
bool displacement_near(const BspFile& bsp, const BspFace& face, const Vec3& origin, float size) {
    const BspDispInfo& disp = bsp.dispinfos[static_cast<std::size_t>(face.dispinfo)];
    Vec3 out{}; // The farthest along each axis.
    const auto side = static_cast<std::size_t>(disp.vertices_per_side());
    for (std::size_t v = 0; v < side * side; ++v) {
        const BspDispVert& dv = bsp.dispverts[static_cast<std::size_t>(disp.first_vert) + v];
        for (std::size_t k = 0; k < 3; ++k) {
            out[k] = std::max(out[k], std::abs(dv.vector[k] * dv.distance));
        }
    }
    constexpr float kSlack = 1.0f; // Rounding's.
    for (std::size_t k = 0; k < 3; ++k) {
        float lo = std::numeric_limits<float>::max(), hi = -lo;
        for (std::size_t e = 0; e < face.num_edges; ++e) {
            const float p = bsp.face_corner(face, e)[k];
            lo = std::min(lo, p);
            hi = std::max(hi, p);
        }
        if (origin[k] - size > hi + out[k] + kSlack || origin[k] + size < lo - out[k] - kSlack) {
            return false;
        }
    }
    return true;
}

} // namespace

std::vector<BspDecalPiece> project_decal(const BspFile& bsp, const Vec3& origin, float width, float height,
                                         float reach, const Vec3* facing, std::int32_t entity) {
    std::vector<BspDecalPiece> out;
    if (bsp.models.empty() || width <= 0.0f || height <= 0.0f) {
        return out;
    }
    // The world, then brush entities at their origins (doors, func_brush,
    // ...), each with the decal as it lies to its brushes: one the map
    // turns (brush_turn), turned back about its origin.
    struct Instance {
        std::size_t model = 0;
        Vec3 offset{};
        std::int32_t entity = -1;
        Vec3 local{}, facing{};
    };
    std::vector<Instance> instances;
    if (entity < 0) {
        instances.push_back({0, Vec3{}, -1, origin, facing ? *facing : Vec3{}});
    }
    for (std::size_t number = 0; number < bsp.entities.size(); ++number) {
        if (entity >= 0 && number != static_cast<std::size_t>(entity)) {
            continue;
        }
        const BspEntity& e = bsp.entities[number];
        const auto model = e.find("model");
        if (model == e.end() || model->second.size() < 2 || model->second[0] != '*') {
            continue;
        }
        const std::size_t index = std::strtoul(model->second.c_str() + 1, nullptr, 10);
        if (index == 0 || index >= bsp.models.size()) {
            continue;
        }
        Vec3 at{};
        if (const auto o = e.find("origin"); o != e.end()) {
            std::sscanf(o->second.c_str(), "%f %f %f", &at[0], &at[1], &at[2]);
        }
        Instance in{index, at, static_cast<std::int32_t>(number), sub3(origin, at), facing ? *facing : Vec3{}};
        const auto cls = e.find("classname");
        const auto angles = e.find("angles");
        if (entity < 0 && cls != e.end() && angles != e.end()) {
            if (const auto turn = brush_turn(cls->second, angles->second)) {
                const auto back = [&r = *turn](const Vec3& v) { // (Its transpose undoes a turn.)
                    return Vec3{r[0] * v[0] + r[3] * v[1] + r[6] * v[2], r[1] * v[0] + r[4] * v[1] + r[7] * v[2],
                                r[2] * v[0] + r[5] * v[1] + r[8] * v[2]};
                };
                in.local = back(in.local);
                in.facing = back(in.facing);
            }
        }
        instances.push_back(in);
    }
    // Faces the origin is in front of (or on); failing that, faces up to 8
    // units in front of it: many shipped decals sit just inside the wall.
    for (const float behind : {0.5f, 8.0f}) {
        for (const Instance& in : instances) {
            const BspModel& model = bsp.models[in.model];
            for (std::int32_t i = 0; i < model.num_faces; ++i) {
                const auto f = static_cast<std::size_t>(model.first_face + i);
                if (f >= bsp.faces.size()) {
                    break;
                }
                append_decal_piece(bsp, f, in.local, in.offset, width, height, reach, behind,
                                   facing ? &in.facing : nullptr, in.entity, out);
            }
        }
        if (!out.empty()) {
            return out;
        }
    }
    if (entity >= 0) {
        return out;
    }
    // Displacements (bumpy terrain and walls): as in the original engine
    // (R_DecalLeaf in engine.dll), every displacement whose bounds overlap the
    // box of half the decal's larger side around the origin, with no 4-unit
    // limit; projected onto its triangles from that distance.
    const float size = std::max(width, height) * 0.5f;
    for (std::size_t f = 0; f < bsp.faces.size(); ++f) {
        if (bsp.faces[f].dispinfo < 0) {
            continue;
        }
        if (!displacement_near(bsp, bsp.faces[f], origin, size)) {
            continue;
        }
        const BspFaceMesh mesh = build_face_mesh(bsp, f);
        Vec3 lo{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
        Vec3 hi{-lo[0], -lo[1], -lo[2]};
        for (const Vec3& p : mesh.positions) {
            for (int k = 0; k < 3; ++k) {
                lo[k] = std::min(lo[k], p[k]);
                hi[k] = std::max(hi[k], p[k]);
            }
        }
        bool overlap = !mesh.positions.empty();
        for (int k = 0; k < 3; ++k) {
            overlap = overlap && origin[k] - size <= hi[k] && origin[k] + size >= lo[k];
        }
        if (!overlap) {
            continue;
        }
        const auto decal = project_mesh_decal(mesh.positions, mesh.indices, origin, width, height, {0, 0, 1}, {0, 1, 0},
                                              std::max(size, reach), 0.0f);
        if (!decal) {
            continue;
        }
        // One piece per clipped triangle, with lightmap coordinates interpolated.
        for (std::size_t t = 0; t + 2 < decal->indices.size(); t += 3) {
            if (facing && dot3(decal->normals[decal->indices[t]], *facing) < 0.5f) {
                continue;
            }
            BspDecalPiece piece;
            piece.face = f;
            for (std::size_t k = 0; k < 3; ++k) {
                const std::uint32_t v = decal->indices[t + k];
                piece.positions.push_back(decal->positions[v]);
                piece.uvs.push_back(decal->uvs[v]);
                const std::size_t src = decal->source_triangles[v];
                const auto& b = decal->barycentrics[v];
                std::array<float, 2> luv{};
                for (std::size_t c = 0; c < 3; ++c) {
                    const auto& l = mesh.lightmap_uvs[mesh.indices[src + c]];
                    luv[0] += l[0] * b[c];
                    luv[1] += l[1] * b[c];
                }
                piece.lightmap_uvs.push_back(luv);
            }
            piece.normal = decal->normals[decal->indices[t]];
            out.push_back(std::move(piece));
        }
    }
    return out;
}

} // namespace openbl::formats
