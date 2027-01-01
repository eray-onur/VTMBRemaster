#include "openbl/render/prop_renderer.hpp"

#include "openbl/core/jobs.hpp"
#include "openbl/formats/mesh_decal.hpp"
#include "openbl/anim/animation.hpp"
#include "openbl/formats/keyvalues.hpp"

#include "openbl/formats/error.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/vtx.hpp"
#include "openbl/render/baked_props.hpp"
#include "openbl/render/lamp_caster.hpp"
#include "openbl/render/lamp_shadows.hpp"
#include "openbl/render/mesh_util.hpp"
#include "openbl/render/prop_lighting.hpp"
#include "openbl/render/sky_repair.hpp"

#include "half.hpp"
#include "model_materials.hpp"

#include "openbl_prop_ps.h"
#include "openbl_prop_vs.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <future>
#include <optional>
#include <sstream>
#include <unordered_set>

namespace openbl::render {

namespace {

struct Vertex {
    float position[3];
    float uv[2];
    float normal[3];
    float tangent[4]; // Texture u axis, handedness (for $bumpmap); zero if the model has none.
};
static_assert(sizeof(Vertex) == LampShadows::kPropVertexSize); // The lamps' casters are drawn from these.

struct PushConstants {
    float mvp[16];
    std::uint32_t cube[9]; // 18 half-floats: rgb per cube face
    float alpha_ref;
    std::uint32_t flags;
    std::uint32_t params_index;
    float model_z[4]; // World z row of the model transform (water fog).
};
static_assert(sizeof(PushConstants) == 128);

constexpr std::array<float, 3> kNoTint{1.0f, 1.0f, 1.0f};

constexpr std::uint32_t kAlphaTest = 1;
constexpr std::uint32_t kPixelLight = 2; // Lit at each pixel (prop.hlsl; OpenBL's Model Lighting).
constexpr std::uint32_t kUnlit = 4;
constexpr std::uint32_t kSelfIllum = 8;
constexpr std::uint32_t kTranslucent = 16;
constexpr std::uint32_t kModulate = 32; // DecalModulate (prop.hlsl).
constexpr std::uint32_t kMultiplyLayers = 64;
constexpr std::uint32_t kAdditive = 128;
constexpr std::uint32_t kEnvmap = 256;
constexpr std::uint32_t kEnvmapMaskShift = 9;
constexpr std::uint32_t kBump = 2048;
constexpr std::uint32_t kLights = 4096; // The instance's block holds its local lights.
constexpr std::uint32_t kDetail = 8192; // $detail.
constexpr std::uint32_t kWind = 32768; // Moved by the wind, as the instance's block says (OpenBL's).
constexpr std::uint32_t kRefract = 65536; // A Refract material over a copy of the view (prop.hlsl; OpenBL's).
constexpr std::uint32_t kSkinned = 16384; // Moved by the bones after the instance's block (Instance::palette).
constexpr std::uint32_t kFadeShift = 24; // 8 bits: 255 - the fade's opacity.
// The LOD blend (OpenBL's; render/model_lod.hpp's LodBlend): 6 bits, the
// next LOD's share of the samples in 64ths (0: no blend), and which of the
// two this draw is.
constexpr std::uint32_t kLodBlendShift = 17;
constexpr std::uint32_t kLodNext = 1u << 23;

// The pose of a model skinned in the shader: the mesh as stored, each
// vertex's tangent w (its binormal's sign) times 1 + the bone it follows.
const std::string kSkinnedPose = "#skinned";
// A pose ending "~bN": its model's body N (Source's m_nBody) in place of
// the first of each body part (add_entity_model's body).
constexpr char kBodyMark[] = "~b";

// Source angles: pitch (down positive) about Y, yaw about Z, roll about X;
// applied roll, then pitch, then yaw.
glm::mat4 prop_transform(const formats::Vec3& origin, const formats::Vec3& angles) {
    glm::mat4 m = glm::translate(glm::mat4(1.0f), glm::vec3(origin[0], origin[1], origin[2]));
    m = glm::rotate(m, glm::radians(angles[1]), glm::vec3(0, 0, 1));
    m = glm::rotate(m, glm::radians(angles[0]), glm::vec3(0, 1, 0));
    m = glm::rotate(m, glm::radians(angles[2]), glm::vec3(1, 0, 0));
    return m;
}

formats::Vec3 parse_vec3(const formats::BspEntity& e, const char* key) {
    formats::Vec3 v{};
    if (auto it = e.find(key); it != e.end()) {
        std::istringstream(it->second) >> v[0] >> v[1] >> v[2];
    }
    return v;
}

// The sequence a model plays by `label`: its own, or the first of that label
// its include models bring, depth first, as characters find theirs
// (ModelLibrary::find_sequence) and as the original looks a prop's sequence
// up among the model's and its includes' together (a prop_dynamic's
// LoopSequence, vampire.dll 0x101906c0: Prelude I's mourners, props of
// character models, pray with the shared male moves). "#0": the model's own
// first, which a model entity is drawn by until it plays another; one with
// none of its own is drawn as modelled.
struct PlayedSequence {
    std::shared_ptr<const formats::MdlFile> file; // The file that holds it.
    std::size_t sequence = 0;
};
std::optional<PlayedSequence> find_sequence(const AssetSource& assets, const std::shared_ptr<const formats::MdlFile>& mdl,
                                            std::string_view label) {
    std::vector<std::shared_ptr<const formats::MdlFile>> stack{mdl};
    std::vector<std::string> seen;
    std::vector<std::string> paths{std::string()};
    while (!stack.empty() && seen.size() < 64) {
        std::shared_ptr<const formats::MdlFile> file = std::move(stack.back());
        const std::string path = std::move(paths.back());
        stack.pop_back();
        paths.pop_back();
        if (!file || std::find(seen.begin(), seen.end(), path) != seen.end()) {
            continue;
        }
        seen.push_back(path);
        for (std::size_t s = 0; s < file->sequences.size(); ++s) {
            const formats::MdlSequence& q = file->sequences[s];
            if (q.animation >= 0 && static_cast<std::size_t>(q.animation) < file->animations.size() &&
                (label == "#0" || formats::iequals(q.label, label))) {
                return PlayedSequence{std::move(file), s};
            }
        }
        if (label == "#0") {
            break;
        }
        for (auto it = file->include_models.rbegin(); it != file->include_models.rend(); ++it) {
            std::string include = formats::normalize_game_path(*it);
            try {
                stack.push_back(assets.model(include));
                paths.push_back(std::move(include));
            } catch (const std::exception&) {
            }
        }
    }
    return std::nullopt;
}

// The model's bones' local poses at `cycle` of the sequence. One of an
// include file is laid on the model's bones by their names, each the same
// offset from the model's bind as from that file's (anim::on_own_bone, as
// characters play the shared moves); a bone the file lacks keeps its bind.
std::vector<formats::MdlBonePose> sample_played(const formats::MdlFile& mdl, const PlayedSequence& played, float cycle) {
    const formats::MdlFile& file = *played.file;
    const std::vector<float> params(file.pose_parameters.size(), 0.0f);
    std::vector<formats::MdlBonePose> sampled = anim::sample_sequence(file, played.sequence, cycle, params);
    if (&file == &mdl) {
        return sampled;
    }
    std::vector<formats::MdlBonePose> out = formats::mdl_bind_pose(mdl.bones);
    for (std::size_t b = 0; b < mdl.bones.size(); ++b) {
        for (std::size_t f = 0; f < file.bones.size() && f < sampled.size(); ++f) {
            if (formats::iequals(file.bones[f].name, mdl.bones[b].name)) {
                out[b] = anim::on_own_bone(sampled[f], file.bones[f], mdl.bones[b]);
                break;
            }
        }
    }
    return out;
}

// Whether a material is drawn blended, with the translucent things. A
// cut-out with $translucent too is not, but in the 3D skybox: the fire's glow
// behind the observatory is drawn before the dome of clouds, which then lay
// over the glow in the sky and not over that on the far trees, and those shone
// (OpenBL's: dark against it, as they were).
bool blended(const RenderMaterial& m, bool skybox) { return m.translucent || (skybox && m.cut_out); }

} // namespace

struct PropRenderer::ParsedModel {
    std::shared_ptr<const formats::MdlFile> mdl; // Shared (vfs::GameFileSystem::model).
    formats::VtxFile vtx;
    // formats::mdl_sole_bone: such a model moves whole by that bone
    // (set_entity_pose).
    std::optional<std::size_t> sole_bone;
    // formats::mdl_rigid_bones: posed by its bones in the shader (set_entity_pose).
    bool rigid = false;
};

// A model's vertices and indices as load_model makes them, before the device
// and the materials take part: what can be made on any thread.
struct PropRenderer::Geometry {
    std::shared_ptr<const ParsedModel> files; // Null: no model.
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices; // LOD 0's triangles; empty: no model.
    struct MeshRange {
        std::uint32_t first, count;
        std::int32_t material;
        std::vector<std::array<std::uint32_t, 2>> lods; // Into lod_indices.
    };
    std::vector<MeshRange> ranges;
    std::vector<std::uint32_t> lod_indices; // LOD 1 on, after LOD 0's.
    std::vector<float> lod_switch;
    std::vector<std::array<float, 6>> bone_boxes; // kSkinnedPose: Model::bone_boxes.
    // What it adds to the stats.
    bool posed = false, generated_normals = false;
    std::size_t triangles = 0;
    std::exception_ptr error; // Thrown making it; load_model throws it again.
};

PropRenderer::PropRenderer(rhi::Device& device, MaterialSystem& materials, const AssetSource& assets,
                           const formats::BspFile& bsp, const std::vector<std::string>& shown,
                           const std::array<const rhi::Texture*, kLampMaps>& lamp_maps,
                           const std::optional<std::filesystem::path>& openness_file)
    : device_(device), materials_(materials), assets_(assets), bsp_(bsp), lamp_maps_(lamp_maps) {
    for (const rhi::Texture*& map : lamp_maps_) {
        map = map ? map : materials_.white(); // Never read: no lamp's rows name it.
    }
    rhi::PipelineDesc pd;
    pd.alpha_to_coverage = true; // OpenBL's: alpha-tested edges smoothed under anti-aliasing.
    pd.vertex.spirv = openbl_prop_vs;
    pd.pixel.spirv = openbl_prop_ps;
    pd.vertex_stride = sizeof(Vertex);
    pd.attributes = {{0, rhi::Format::RGB32_Float, 0},
                     {1, rhi::Format::RG32_Float, 12},
                     {2, rhi::Format::RGB32_Float, 20},
                     {3, rhi::Format::RGBA32_Float, 32},
                     {4, rhi::Format::RGBA8_UNorm, 0, true}};
    pd.second_stride = 4; // How open each vertex is (find_openness).
    // Base, second layer, envmap (cube), envmap mask, bump map, detail; the casting lamps' depth maps.
    pd.texture_count = 6 + kLampMaps;
    pd.push_constant_size = sizeof(PushConstants);
    pd.shader_data = true; // Material params table.
    pd.front_counter_clockwise = false;
    const rhi::BlendMode blends[] = {rhi::BlendMode::Opaque, rhi::BlendMode::Alpha, rhi::BlendMode::Additive};
    for (std::size_t b = 0; b < 3; ++b) {
        for (std::size_t c = 0; c < 2; ++c) {
            pd.blend = blends[b];
            pd.depth_write = b == 0;
            pd.cull = c == 0 ? rhi::CullMode::Back : rhi::CullMode::None;
            pipelines_[b][c] = device.create_pipeline(pd);
        }
    }
    pd.blend = rhi::BlendMode::Modulate;
    pd.depth_write = false;
    pd.cull = rhi::CullMode::Back;
    modulate_pipeline_ = device.create_pipeline(pd);
    sampler_ = device.create_sampler({});

    const PropLighting lighting(bsp);
    // Props in the 3D skybox's area (the sky_camera's) are drawn only in the skybox pass.
    for (const auto& e : bsp.entities) {
        if (auto cls = e.find("classname"); cls != e.end() && cls->second == "sky_camera") {
            sky_area_ = bsp.leafs[bsp.leaf_at(parse_vec3(e, "origin"))].area;
        }
    }
    auto add = [&](const std::string& path, const formats::Vec3& origin, const formats::Vec3& angles,
                   std::size_t skin, const std::optional<formats::Vec3>& lighting_origin,
                   const formats::BspStaticProp* static_prop, const std::string& pose = {}) {
        add_instance(bsp, lighting, path, origin, angles, skin, lighting_origin, static_prop, pose, false);
    };

    // The model entities drawn here: props, and the security cameras.
    const auto drawn_entity = [](const formats::BspEntity& e) {
        auto cls = e.find("classname");
        auto model = e.find("model");
        // Ornaments are worn: drawn on whoever has them (CharacterRenderer::set_ornament);
        // the maps' ragdolls lie as their ragdolls do (CharacterRenderer::set_ragdoll).
        return cls != e.end() && model != e.end() &&
               (cls->second.starts_with("prop_") || cls->second == "security_camera") &&
               formats::normalize_game_path(model->second).ends_with(".mdl") &&
               cls->second != "prop_dynamic_ornament" && cls->second != "prop_ragdoll";
    };
    // Their models read and their vertices made on every thread first, for
    // add_instance to finish in the map's order.
    std::vector<std::pair<std::string, std::string>> models;
    for (const auto& sp : bsp.static_props) {
        models.emplace_back(bsp.static_prop_models[sp.model], std::string());
    }
    for (const auto& e : bsp.entities) {
        if (drawn_entity(e)) {
            models.emplace_back(formats::normalize_game_path(e.at("model")), "#0");
        }
    }
    prepare_models(models);

    constexpr std::uint8_t kUseLightingOrigin = 0x2;
    for (const auto& sp : bsp.static_props) {
        const std::size_t before = instances_.size();
        add(bsp.static_prop_models[sp.model], sp.origin, sp.angles, static_cast<std::size_t>(std::max(sp.skin, 0)),
            (sp.flags & kUseLightingOrigin) ? std::optional(sp.lighting_origin) : std::nullopt, &sp);
        if (instances_.size() > before) {
            instances_.back().static_prop = static_cast<std::int32_t>(&sp - bsp.static_props.data());
        }
    }
    for (const auto& e : bsp.entities) {
        if (!drawn_entity(e)) {
            continue;
        }
        auto model = e.find("model");
        // StartHidden: invisible until a script shows it.
        bool hidden = false;
        if (auto h = e.find("StartHidden"); h != e.end() && h->second == "1") {
            const auto name = e.find("targetname");
            hidden = name == e.end() || std::find(shown.begin(), shown.end(), name->second) == shown.end();
        }
        const std::size_t before = instances_.size();
        std::size_t skin = 0;
        if (auto s = e.find("skin"); s != e.end()) {
            skin = static_cast<std::size_t>(std::max(0, std::atoi(s->second.c_str())));
        }
        const auto origin = parse_vec3(e, "origin");
        // Model entities are drawn posed by their animation: the model's
        // first sequence ("#0") until they play another (set_entity_pose).
        const std::string pose = "#0";
        add(formats::normalize_game_path(model->second), origin, parse_vec3(e, "angles"), skin, std::nullopt, nullptr,
            pose);
        if (instances_.size() > before) {
            instances_.back().entity = static_cast<std::int32_t>(&e - bsp.entities.data());
            instances_.back().hidden = hidden;
        }
    }
    stats_.instances = instances_.size();
    // Lit on every thread: each instance's light is its own.
    core::JobPool::shared().parallel_for(instances_.size(), [&](std::size_t i) { trace_light(instances_[i], lighting); });
    for (const Instance& inst : instances_) {
        stats_.styled_lighting += inst.styled != nullptr;
    }
    if (openness_file) {
        find_openness(*openness_file);
    }
    place_decals(bsp);
    prepared_.clear();
}

std::unique_ptr<rhi::Buffer> PropRenderer::open_buffer(std::span<const std::uint8_t> open) const {
    std::vector<std::uint32_t> texels(open.size());
    std::transform(open.begin(), open.end(), texels.begin(), [](std::uint8_t o) { return o * 0x01010101u; });
    return device_.create_buffer({std::max<std::size_t>(texels.size(), 1) * 4, rhi::BufferUsage::Vertex},
                                 std::as_bytes(std::span(texels)));
}

void PropRenderer::bind_open(rhi::CommandList& cmd, const Instance& inst) const {
    if (inst.open_at >= 0 && placed_open_buffer_) {
        cmd.set_second_vertex_buffer(*placed_open_buffer_, static_cast<std::size_t>(inst.open_at) * 4);
    } else {
        cmd.set_second_vertex_buffer(*inst.model->open);
    }
}

// find_openness' work: on threads of its own while the rest of the map loads.
// What it reads (the models' vertices, the map) stays as it is meanwhile;
// where the props stand it has for itself.
struct PropRenderer::Openness {
    struct Shape {
        const Model* model = nullptr;
        std::string path;
        std::vector<std::uint32_t> solid; // The triangles that hide light.
        TriangleTree tree{{}, {}};
        OpennessPoints points;
        std::vector<std::uint8_t> open; // Per vertex, by itself alone.
    };
    struct Stand {
        std::size_t shape = 0;
        std::int32_t static_prop = -1;
        std::array<float, 16> transform{};
        formats::Vec3 mins{}, maxs{};
        std::size_t at = 0; // Its first vertex in `placed`.
    };
    std::vector<Shape> shapes;
    std::vector<Stand> stands;
    std::vector<std::uint8_t> placed;
    std::vector<std::vector<std::uint8_t>> world;
    std::filesystem::path file; // Where it is kept.
    float seconds = 0.0f;
    bool kept = false; // Read from there.
    std::future<void> done; // Last: what it writes outlives it.

    void run(const formats::BspFile& bsp);
    void work(const formats::BspFile& bsp);
};

void PropRenderer::Openness::run(const formats::BspFile& bsp) {
    const auto started = std::chrono::steady_clock::now();
    OpennessKey key;
    if (!file.empty()) {
        key.add(bsp);
        for (const Shape& s : shapes) {
            key.add(s.model->positions);
            key.add(s.model->normals);
            key.add(s.solid);
        }
        for (const Stand& s : stands) {
            key.add(std::span<const float>(s.transform));
            key.add(std::array{static_cast<std::uint32_t>(s.shape)});
        }
        if (auto record = read_openness(file, key.value());
            record && record->models.size() == shapes.size() && record->placed.size() == placed.size() &&
            record->world.size() == bsp.faces.size()) {
            for (std::size_t i = 0; i < shapes.size(); ++i) {
                shapes[i].open = std::move(record->models[i]);
            }
            placed = std::move(record->placed);
            world = std::move(record->world);
            kept = true;
        }
    }
    if (!kept) {
        work(bsp);
        if (!file.empty()) {
            OpennessRecord record;
            for (const Shape& s : shapes) {
                record.models.push_back(s.open);
            }
            record.placed = placed;
            record.world = world;
            write_openness(file, key.value(), record); // (Failing, it is found again next time.)
        }
    }
    seconds = std::chrono::duration<float>(std::chrono::steady_clock::now() - started).count();
}

void PropRenderer::Openness::work(const formats::BspFile& bsp) {
    core::JobPool pool(core::JobPool::shared().workers());
    const auto byte = [](float open) { return static_cast<std::uint8_t>(std::lround(std::clamp(open, 0.0f, 1.0f) * 255.0f)); };
    for (Shape& s : shapes) {
        s.tree = TriangleTree(s.model->positions, s.solid);
        s.points = openness_points(s.model->positions, s.model->normals, s.solid, s.tree, pool);
        const std::vector<float> own = own_openness(s.points);
        s.open.resize(s.points.of.size());
        for (std::size_t v = 0; v < s.open.size(); ++v) {
            s.open[v] = byte(own[s.points.of[v]]);
        }
    }
    std::vector<PlacedTree> props;
    for (const Stand& s : stands) {
        if (!shapes[s.shape].tree.empty()) {
            props.push_back({&shapes[s.shape].tree, s.transform, s.mins, s.maxs});
        }
    }
    pool.parallel_for(stands.size(), [&](std::size_t i) {
        const Stand& s = stands[i];
        std::vector<PlacedTree> near;
        for (const PlacedTree& p : props) {
            bool close = p.transform != s.transform;
            for (std::size_t k = 0; k < 3; ++k) {
                close = close && p.mins[k] - kOpennessReach < s.maxs[k] && p.maxs[k] + kOpennessReach > s.mins[k];
            }
            if (close) {
                near.push_back(p);
            }
        }
        const OpennessPoints& points = shapes[s.shape].points;
        const std::vector<float> open = placed_openness(bsp, points, s.transform, near);
        for (std::size_t v = 0; v < points.of.size(); ++v) {
            placed[s.at + v] = byte(open[points.of[v]]);
        }
    });
    world = lightmap_openness(bsp, props, pool);
}

void PropRenderer::find_openness(const std::filesystem::path& file) {
    openness_ = std::make_unique<Openness>();
    Openness& o = *openness_;
    std::unordered_map<const Model*, std::size_t> shape_at;
    std::size_t vertices = 0;
    for (const Instance& inst : instances_) {
        if (inst.skybox) {
            continue;
        }
        const auto [it, fresh] = shape_at.emplace(inst.model, o.shapes.size());
        if (fresh) {
            Openness::Shape& s = o.shapes.emplace_back();
            s.model = inst.model;
            s.path = inst.path;
            // What hides light: its solid meshes (not glass, leaves or a fence's wire).
            for (const Mesh& mesh : inst.model->skins[inst.skin]) {
                const RenderMaterial& m = *mesh.material;
                if (!m.translucent && !m.additive && !m.modulate && !(m.alpha_test && !m.base_opaque)) {
                    const auto from = inst.model->triangle_indices.begin() + mesh.first_index;
                    s.solid.insert(s.solid.end(), from, from + mesh.index_count);
                }
            }
        }
        if (inst.static_prop >= 0) {
            o.stands.push_back({it->second, inst.static_prop, inst.transform, inst.mins, inst.maxs, vertices});
            vertices += inst.model->positions.size();
        }
    }
    o.placed.assign(vertices, 255);
    o.file = file;
    o.done = std::async(std::launch::async, [&o, this] { o.run(bsp_); });
}

std::vector<std::vector<std::uint8_t>> PropRenderer::take_openness() {
    if (!openness_) {
        return {};
    }
    const std::unique_ptr<Openness> o = std::move(openness_);
    o->done.get();
    stats_.openness_seconds = o->seconds;
    stats_.openness_kept = o->kept;
    for (Openness::Shape& s : o->shapes) {
        own_open_[s.path] = std::move(s.open);
    }
    for (const auto& [key, model] : models_) {
        const auto own = own_open_.find(key.substr(0, key.find('|'))); // (model_key)
        if (model && own != own_open_.end() && own->second.size() == model->positions.size()) {
            model->open = open_buffer(own->second);
        }
    }
    placed_open_ = std::move(o->placed);
    if (!placed_open_.empty()) {
        placed_open_buffer_ = open_buffer(placed_open_);
    }
    std::unordered_map<std::int32_t, std::size_t> at;
    for (const Openness::Stand& s : o->stands) {
        at.emplace(s.static_prop, s.at);
    }
    for (Instance& inst : instances_) {
        if (const auto stand = at.find(inst.static_prop); inst.static_prop >= 0 && stand != at.end()) {
            inst.open_at = static_cast<std::int64_t>(stand->second);
        }
        for (Decal& decal : inst.decals) {
            decal.open = decal_open(inst, decal);
        }
    }
    return std::move(o->world);
}

std::unique_ptr<rhi::Buffer> PropRenderer::decal_open(const Instance& inst, const Decal& decal) const {
    const auto own = own_open_.find(inst.path);
    const std::uint8_t* under =
        inst.open_at >= 0 ? placed_open_.data() + inst.open_at
        : own != own_open_.end() && own->second.size() == inst.model->positions.size() ? own->second.data()
                                                                                       : nullptr;
    std::vector<std::uint8_t> open(decal.on.size(), 255);
    for (std::size_t v = 0; under && v < open.size(); ++v) {
        float sum = 0.0f;
        for (std::size_t k = 0; k < 3; ++k) {
            sum += decal.on[v].share[k] * static_cast<float>(under[decal.on[v].vertex[k]]);
        }
        open[v] = static_cast<std::uint8_t>(std::clamp(sum, 0.0f, 255.0f));
    }
    return open_buffer(open);
}

void PropRenderer::place_decals(const formats::BspFile& bsp) {
    // Decals the world cannot place (no brush face within 4 units) go on the
    // nearest prop surface within this distance.
    constexpr float kReach = 8.0f;
    struct Decal {
        const RenderMaterial* material;
        formats::Vec3 origin;
        float width, height;
        bool on_world = false;
        Instance* best = nullptr;
        std::optional<formats::MeshDecal> projected;
    };
    std::vector<Decal> decals;
    for (const auto& e : bsp.entities) {
        const auto cls = e.find("classname");
        const auto texture = e.find("texture");
        if (cls == e.end() || cls->second != "infodecal" || texture == e.end()) {
            continue;
        }
        const RenderMaterial& mat = materials_.material(texture->second);
        if (mat.missing || mat.skip) {
            continue;
        }
        const auto& size = mat.base->desc();
        decals.push_back({&mat, parse_vec3(e, "origin"), static_cast<float>(size.width) * mat.decal_scale,
                          static_cast<float>(size.height) * mat.decal_scale});
    }
    // Where each goes, found on every thread: each decal is its own, the
    // world and the props only read.
    core::JobPool::shared().parallel_for(decals.size(), [&](std::size_t i) {
        Decal& decal = decals[i];
        const formats::Vec3& origin = decal.origin;
        if (!formats::project_decal(bsp, origin, decal.width, decal.height).empty()) {
            decal.on_world = true; // WorldRenderer draws it.
            return;
        }
        const glm::vec3 o(origin[0], origin[1], origin[2]);
        for (Instance& inst : instances_) {
            const glm::mat4 m = glm::make_mat4(inst.transform.data());
            const glm::vec3 c(m * glm::vec4(glm::make_vec3(inst.model->center.data()), 1.0f));
            if (glm::length(o - c) > inst.model->radius + kReach) {
                continue;
            }
            const glm::mat4 inv = glm::inverse(m);
            const glm::vec3 lo(inv * glm::vec4(o, 1.0f));
            const glm::vec3 z = glm::normalize(glm::vec3(inv * glm::vec4(0, 0, 1, 0)));
            const glm::vec3 y = glm::normalize(glm::vec3(inv * glm::vec4(0, 1, 0, 0)));
            auto d = formats::project_mesh_decal(inst.model->positions, inst.model->triangle_indices,
                                                 {lo.x, lo.y, lo.z}, decal.width, decal.height, {z.x, z.y, z.z},
                                                 {y.x, y.y, y.z}, kReach);
            if (d && (!decal.projected || d->distance < decal.projected->distance)) {
                decal.best = &inst;
                decal.projected = std::move(d);
            }
        }
    });
    for (const Decal& decal : decals) {
        if (decal.on_world) {
            continue;
        }
        if (!decal.best || !make_decal(*decal.best, *decal.material, *decal.projected)) {
            ++stats_.unplaced_decals;
            continue;
        }
        ++stats_.decals;
    }
}

bool PropRenderer::make_decal(Instance& inst, const RenderMaterial& mat, const formats::MeshDecal& projected) {
    // Models use the decal's $modelmaterial variant when it has one.
    const RenderMaterial& draw_mat = mat.model_material.empty() ? mat : materials_.material(mat.model_material);
    if (draw_mat.missing || !draw_mat.base || projected.indices.empty()) {
        return false;
    }
    std::vector<Vertex> vertices;
    for (std::size_t v = 0; v < projected.positions.size(); ++v) {
        const auto& p = projected.positions[v];
        const auto& n = projected.normals[v];
        vertices.push_back({{p[0], p[1], p[2]}, {projected.uvs[v][0], projected.uvs[v][1]}, {n[0], n[1], n[2]}});
    }
    Decal decal;
    decal.vertices = device_.create_buffer({vertices.size() * sizeof(Vertex), rhi::BufferUsage::Vertex},
                                           std::as_bytes(std::span(vertices)));
    decal.indices = device_.create_buffer({projected.indices.size() * sizeof(std::uint32_t), rhi::BufferUsage::Index},
                                          std::as_bytes(std::span(projected.indices)));
    for (std::size_t v = 0; v < vertices.size(); ++v) {
        const std::size_t t = projected.source_triangles[v];
        const std::vector<std::uint32_t>& of = inst.model->triangle_indices;
        decal.on.push_back({{of[t], of[t + 1], of[t + 2]}, projected.barycentrics[v]});
    }
    decal.open = decal_open(inst, decal); // As open as the prop is under it.
    decal.index_count = static_cast<std::uint32_t>(projected.indices.size());
    decal.material = &draw_mat;
    const rhi::Texture* textures[] = {draw_mat.base,     draw_mat.base2,    materials_.black_cube(),
                                      materials_.white(), materials_.white(), materials_.white()};
    decal.bind_group = material_group(textures);
    inst.decals.push_back(std::move(decal));
    if (inst.decals.size() > kMaxModelDecals) {
        retired_decals_.emplace_back(std::move(inst.decals.front()), draws_);
        inst.decals.erase(inst.decals.begin());
    }
    return true;
}

bool PropRenderer::add_decal(std::int32_t entity, const std::string& material, const formats::Vec3& origin) {
    const RenderMaterial& mat = materials_.material(material);
    if (mat.missing || mat.skip || !mat.base) {
        return false;
    }
    const auto& size = mat.base->desc();
    const float width = static_cast<float>(size.width) * mat.decal_scale;
    const float height = static_cast<float>(size.height) * mat.decal_scale;
    constexpr float kReach = 8.0f;
    const glm::vec3 o(origin[0], origin[1], origin[2]);
    Instance* best = nullptr;
    std::optional<formats::MeshDecal> best_decal;
    for (Instance& inst : instances_) {
        if (inst.hidden || (entity >= 0 ? inst.entity != entity : inst.entity >= 0)) {
            continue;
        }
        const glm::mat4 m = glm::make_mat4(inst.transform.data());
        const glm::vec3 c(m * glm::vec4(glm::make_vec3(inst.model->center.data()), 1.0f));
        if (glm::length(o - c) > inst.model->radius + kReach) {
            continue;
        }
        const glm::mat4 inv = glm::inverse(m);
        const glm::vec3 lo(inv * glm::vec4(o, 1.0f));
        const glm::vec3 z = glm::normalize(glm::vec3(inv * glm::vec4(0, 0, 1, 0)));
        const glm::vec3 y = glm::normalize(glm::vec3(inv * glm::vec4(0, 1, 0, 0)));
        auto d = formats::project_mesh_decal(inst.model->positions, inst.model->triangle_indices, {lo.x, lo.y, lo.z},
                                             width, height, {z.x, z.y, z.z}, {y.x, y.y, y.z}, kReach);
        if (d && (!best_decal || d->distance < best_decal->distance)) {
            best = &inst;
            best_decal = std::move(d);
        }
    }
    return best && make_decal(*best, mat, *best_decal);
}

bool PropRenderer::add_instance(const formats::BspFile& bsp, const PropLighting& lighting, const std::string& path,
                                const formats::Vec3& origin, const formats::Vec3& angles, std::size_t skin,
                                const std::optional<formats::Vec3>& lighting_origin,
                                const formats::BspStaticProp* static_prop, const std::string& pose, bool light) {
    const Model* model = load_model(path, pose);
    if (!model) {
        return false;
    }
    Instance inst;
    inst.model = model;
    inst.path = path;
    inst.pose = pose;
    inst.skybox = sky_area_ && bsp.leafs[bsp.leaf_at(origin)].area == *sky_area_;
    if (inst.skybox) {
        repair_sky_layers(*model);
    }
    inst.skin = skin < model->skins.size() ? skin : 0;
    const glm::mat4 m = prop_transform(origin, angles);
    std::memcpy(inst.transform.data(), glm::value_ptr(m), sizeof(inst.transform));
    inst.map_transform = inst.transform;
    // The world-space box around the model's bounds.
    glm::vec3 lo(INFINITY), hi(-INFINITY);
    for (int corner = 0; corner < 8; ++corner) {
        glm::vec3 local = glm::make_vec3(model->center.data());
        for (int k = 0; k < 3; ++k) {
            local[k] += ((corner >> k) & 1 ? 1.0f : -1.0f) * model->half_extent[static_cast<std::size_t>(k)];
        }
        const glm::vec3 w(m * glm::vec4(local, 1.0f));
        lo = glm::min(lo, w);
        hi = glm::max(hi, w);
    }
    inst.explicit_lighting_origin = lighting_origin.has_value();
    if (light) {
        light_instance(inst, lighting, lighting_origin);
    } else {
        inst.lit_at = lighting_point(inst, lighting_origin);
    }
    const glm::vec3 c = glm::make_vec3(inst.lit_at.data());
    for (const Mesh& mesh : model->skins[inst.skin]) {
        inst.envmapped = inst.envmapped || mesh.material->envmap;
        inst.has_translucent = inst.has_translucent || blended(*mesh.material, inst.skybox);
    }
    if (static_prop && (static_prop->flags & formats::kStaticPropFades)) {
        inst.fade = *static_prop;
        ++stats_.fading;
    }
    inst.leaves = formats::leaves_in_box(bsp, {lo.x, lo.y, lo.z}, {hi.x, hi.y, hi.z});
    inst.mins = {lo.x, lo.y, lo.z};
    inst.maxs = {hi.x, hi.y, hi.z};
    if (inst.envmapped) {
        inst.cubemap = materials_.nearest_cubemap({c.x, c.y, c.z});
    }
    // The wind (OpenBL's) blows outdoors (leaf contents 0x800), as rain falls
    // there, and over the 3D skybox.
    if (inst.model) {
        const formats::Vec3 centre{(inst.mins[0] + inst.maxs[0]) * 0.5f, (inst.mins[1] + inst.maxs[1]) * 0.5f,
                                   (inst.mins[2] + inst.maxs[2]) * 0.5f};
        if (inst.skybox || (bsp.leafs[bsp.leaf_at(centre)].contents & 0x800) != 0) {
            inst.wind = wind_bend(inst.path, inst.model->center[2] - inst.model->half_extent[2],
                                  inst.model->center[2] + inst.model->half_extent[2]);
        }
    }
    instances_.push_back(std::move(inst));
    return true;
}

void PropRenderer::light_instance(Instance& inst, const PropLighting& lighting,
                                  const std::optional<formats::Vec3>& lighting_origin) {
    inst.lit_at = lighting_point(inst, lighting_origin);
    const bool was_styled = inst.styled != nullptr;
    trace_light(inst, lighting);
    if (inst.styled && !was_styled) {
        ++stats_.styled_lighting;
    } else if (!inst.styled && was_styled) {
        --stats_.styled_lighting;
    }
}

std::array<float, 3> PropRenderer::lighting_point(const Instance& inst,
                                                  const std::optional<formats::Vec3>& lighting_origin) {
    // The model's centre (or its explicit lighting origin).
    const glm::mat4 m = glm::make_mat4(inst.transform.data());
    const glm::vec3 c = lighting_origin ? glm::vec3(glm::make_vec3(lighting_origin->data()))
                                        : glm::vec3(m * glm::vec4(glm::make_vec3(model_box(inst).first.data()), 1.0f));
    return {c.x, c.y, c.z};
}

void PropRenderer::trace_light(Instance& inst, const PropLighting& lighting) const {
    const auto [center, half] = model_box(inst);
    const glm::mat4 m = glm::make_mat4(inst.transform.data());
    std::array<std::array<float, 3>, 3> rotation{};
    for (int r = 0; r < 3; ++r) {
        for (int k = 0; k < 3; ++k) {
            rotation[static_cast<std::size_t>(r)][static_cast<std::size_t>(k)] = m[k][r];
        }
    }
    const formats::Vec3 origin{m[3][0], m[3][1], m[3][2]};
    auto solid = [&](const glm::vec3& p) {
        return (bsp_.leafs[bsp_.leaf_at({p.x, p.y, p.z})].contents & formats::contents::Solid) != 0;
    };
    const glm::vec3 c = glm::make_vec3(inst.lit_at.data());
    if (!solid(c)) {
        // How far the model goes from the point it is lit at.
        const float reach = glm::length(glm::make_vec3(half.data())) +
                            glm::length(glm::vec3(m * glm::vec4(glm::make_vec3(center.data()), 1.0f)) - c);
        LightingInputs inputs = lighting.gather({c.x, c.y, c.z}, rotation, reach);
        inst.lighting = resolve(inputs, lighting.default_styles());
        if (inputs.styled()) {
            inst.styled = std::make_unique<StyledLighting>(StyledLighting{std::move(inputs), lighting.default_styles()});
        } else {
            inst.styled.reset();
        }
    } else {
        // Embedded in the world (e.g. a building wrapped around a brush
        // block): light each side of the cube from just outside that side
        // of the model's bounds, where the lit surroundings are visible.
        // All lights are folded into the cube, as the samples differ per side.
        inst.lighting.cube = lighting.sample({origin[0], origin[1], origin[2] + 16.0f}, rotation).folded;
        for (std::size_t face = 0; face < 6; ++face) {
            glm::vec3 local = glm::make_vec3(center.data());
            const std::size_t axis = face / 2;
            const float sign = (face % 2) ? -1.0f : 1.0f;
            local[static_cast<int>(axis)] += sign * (half[axis] + 8.0f);
            const glm::vec3 p(m * glm::vec4(local, 1.0f));
            if (!solid(p)) {
                inst.lighting.cube.color[face] = lighting.sample({p.x, p.y, p.z}, rotation).folded.color[face];
            }
        }
        inst.lighting.folded = inst.lighting.cube;
    }
}

PropRenderer::~PropRenderer() = default;

void PropRenderer::repair_sky_layers(const Model& model) {
    for (const std::vector<Mesh>& skin : model.skins) {
        for (const Mesh& mesh : skin) {
            if (mesh.sky_asked) {
                continue;
            }
            mesh.sky_asked = true;
            const RenderMaterial& m = *mesh.material;
            if (!sky_layer(m.unlit, blended(m, true) || m.additive, m.alpha_test,
                           !m.base_frames.empty() || m.multiply_layers || m.camera_feed)) {
                continue;
            }
            const rhi::Texture* repaired = materials_.repaired_base(m.name);
            if (!repaired) {
                continue;
            }
            const rhi::Texture* textures[] = {repaired,
                                              m.base2 == m.base ? repaired : m.base2,
                                              m.envmap ? m.envmap : materials_.black_cube(),
                                              m.envmap_mask ? m.envmap_mask : materials_.white(),
                                              bump_of(m),
                                              m.detail ? m.detail : materials_.white()};
            mesh.sky_group = material_group(textures);
            ++stats_.sky_layers;
            if (std::find(stats_.sky_layer_materials.begin(), stats_.sky_layer_materials.end(), m.name) ==
                stats_.sky_layer_materials.end()) {
                stats_.sky_layer_materials.push_back(m.name);
            }
        }
    }
}

const rhi::Texture* PropRenderer::bump_of(const RenderMaterial& m) const {
    return m.bumpmap ? m.bumpmap : m.shipped_bumpmap ? m.shipped_bumpmap : materials_.white();
}

std::unique_ptr<rhi::BindGroup> PropRenderer::material_group(std::span<const rhi::Texture* const> textures) const {
    std::array<const rhi::Texture*, 6 + kLampMaps> all{};
    std::copy_n(textures.begin(), std::min<std::size_t>(textures.size(), 6), all.begin());
    std::copy(lamp_maps_.begin(), lamp_maps_.end(), all.begin() + 6);
    return device_.create_bind_group(*pipelines_[0][0], *sampler_, all);
}

bool PropRenderer::add_entity_model(std::int32_t entity, const std::string& path, const formats::Vec3& origin,
                                    const formats::Vec3& angles, std::int32_t body, bool small) {
    blocks_changed();
    if (!lighting_) {
        lighting_ = std::make_unique<PropLighting>(bsp_);
    }
    // Lit from a little above it: lying on the floor, its centre is at the
    // floor's surface.
    const formats::Vec3 above{origin[0], origin[1], origin[2] + 16.0f};
    const std::string pose = body > 0 ? "#0" + std::string(kBodyMark) + std::to_string(body) : "#0";
    if (!add_instance(bsp_, *lighting_, formats::normalize_game_path(path), origin, angles, 0, above, nullptr, pose)) {
        return false;
    }
    instances_.back().entity = entity;
    instances_.back().small = small;
    stats_.instances = instances_.size();
    if (!entity_instances_.empty()) {
        entity_instances_[entity].push_back(instances_.size() - 1); // (Empty: found when next asked.)
    }
    return true;
}

bool PropRenderer::set_entity_model(std::int32_t entity, const std::string& path) {
    blocks_changed();
    const std::string normalized = formats::normalize_game_path(path);
    bool changed = false;
    for (Instance& inst : instances_) {
        if (inst.entity != entity || inst.path == normalized) {
            continue;
        }
        const Model* model = load_model(normalized, "#0");
        if (!model) {
            return false;
        }
        inst.model = model;
        inst.path = normalized;
        inst.pose = "#0";
        // Its pose now in the new model's mesh: the old one's bone no longer carries it.
        if (inst.rigid_pose) {
            inst.rigid_pose.reset();
            inst.transform = inst.moved ? multiply(transform_matrix(*inst.moved), inst.map_transform) : inst.map_transform;
        }
        inst.palette.clear();
        inst.posed_box.reset();
        inst.skin = inst.skin < model->skins.size() ? inst.skin : 0;
        inst.envmapped = inst.has_translucent = false;
        for (const Mesh& mesh : model->skins[inst.skin]) {
            inst.envmapped = inst.envmapped || mesh.material->envmap;
            inst.has_translucent = inst.has_translucent || blended(*mesh.material, inst.skybox);
        }
        // (Placed on the old model's faces: kept a while for the frames drawing them.)
        for (Decal& decal : inst.decals) {
            retired_decals_.emplace_back(std::move(decal), draws_);
        }
        inst.decals.clear();
        fit_box(inst);
        changed = true;
    }
    return changed;
}

std::pair<std::array<float, 3>, std::array<float, 3>> PropRenderer::model_box(const Instance& inst) {
    if (inst.posed_box) {
        const auto& b = *inst.posed_box;
        return {{(b[0] + b[3]) * 0.5f, (b[1] + b[4]) * 0.5f, (b[2] + b[5]) * 0.5f},
                {(b[3] - b[0]) * 0.5f, (b[4] - b[1]) * 0.5f, (b[5] - b[2]) * 0.5f}};
    }
    return {inst.model->center, inst.model->half_extent};
}

void PropRenderer::fit_box(Instance& inst) const {
    const glm::mat4 m = glm::make_mat4(inst.transform.data());
    const auto [center, half] = model_box(inst);
    glm::vec3 lo(INFINITY), hi(-INFINITY);
    for (int corner = 0; corner < 8; ++corner) {
        glm::vec3 local = glm::make_vec3(center.data());
        for (int k = 0; k < 3; ++k) {
            local[k] += ((corner >> k) & 1 ? 1.0f : -1.0f) * half[static_cast<std::size_t>(k)];
        }
        const glm::vec3 w(m * glm::vec4(local, 1.0f));
        lo = glm::min(lo, w);
        hi = glm::max(hi, w);
    }
    inst.leaves = formats::leaves_in_box(bsp_, {lo.x, lo.y, lo.z}, {hi.x, hi.y, hi.z});
    inst.mins = {lo.x, lo.y, lo.z};
    inst.maxs = {hi.x, hi.y, hi.z};
}

// The files of `path` (its .mdl, shared, and .dx80.vtx); null if either is unreadable.
std::shared_ptr<const PropRenderer::ParsedModel> PropRenderer::read_files(const AssetSource& assets,
                                                                          const std::string& path) {
    try {
        const std::string base = path.substr(0, path.size() - 4);
        auto mdl = assets.model(path);
        const auto vtx_data = mdl ? assets.read(base + ".dx80.vtx") : std::nullopt;
        if (mdl && vtx_data) {
            const std::optional<std::size_t> bone = formats::mdl_sole_bone(*mdl);
            const bool rigid = !bone && formats::mdl_rigid_bones(*mdl);
            return std::make_shared<ParsedModel>(ParsedModel{std::move(mdl), formats::parse_vtx(*vtx_data), bone, rigid});
        }
    } catch (const std::exception&) {
    }
    return nullptr;
}

std::shared_ptr<const PropRenderer::ParsedModel> PropRenderer::parsed(const std::string& path) {
    if (const auto it = parsed_.find(path); it != parsed_.end()) {
        return it->second;
    }
    return parsed_.emplace(path, read_files(assets_, path)).first->second;
}

void PropRenderer::build_geometry(const AssetSource& assets, Geometry& g, const std::string& asked) {
    if (!g.files) {
        return;
    }
    std::string pose = asked;
    std::int32_t body = 0;
    if (const std::size_t mark = asked.rfind(kBodyMark); mark != std::string::npos) {
        body = std::max(0, std::atoi(asked.c_str() + mark + 2));
        pose = asked.substr(0, mark);
    }
    const formats::MdlFile& mdl = *g.files->mdl;
    const formats::VtxFile& vtx = g.files->vtx;
    if (mdl.checksum != vtx.checksum || vtx.body_parts.size() != mdl.body_parts.size()) {
        throw formats::FormatError("mdl/vtx mismatch");
    }
    std::vector<Vertex>& vertices = g.vertices;
    std::vector<std::uint32_t>& indices = g.indices;
    using MeshRange = Geometry::MeshRange;
    std::vector<MeshRange>& ranges = g.ranges;
    std::vector<std::uint32_t>& lod_indices = g.lod_indices;
    std::vector<float>& lod_switch = g.lod_switch;
    // The pose's skinning matrices, if a sequence poses the mesh and
    // some bone of it moves the mesh from where it was modelled.
    std::vector<formats::MdlMatrix> skinning;
    const bool skinned = pose == kSkinnedPose && g.files->rigid;
    if (skinned) {
        g.bone_boxes.assign(mdl.bones.size(), {INFINITY, INFINITY, INFINITY, -INFINITY, -INFINITY, -INFINITY});
    }
    if (!pose.empty() && !mdl.bones.empty() && !skinned) {
        // "label@k/n": step k of n through the sequence.
        std::string label = pose;
        float cycle = 0.0f;
        if (const std::size_t at = pose.rfind('@'); at != std::string::npos) {
            unsigned k = 0, n = 0;
            if (std::sscanf(pose.c_str() + at + 1, "%u/%u", &k, &n) == 2 && n > 0) {
                label = pose.substr(0, at);
                cycle = std::min(static_cast<float>(k) / static_cast<float>(n), 1.0f);
            }
        }
        if (const auto sequence = find_sequence(assets, g.files->mdl, label)) {
            skinning = formats::mdl_skinning_matrices(
                mdl.bones, formats::mdl_world_transforms(mdl.bones, sample_played(mdl, *sequence, cycle)));
            bool moved = false;
            for (const auto& m : skinning) {
                for (int r = 0; r < 3; ++r) {
                    for (int c = 0; c < 4; ++c) {
                        moved = moved || std::abs(m[r][c] - (r == c ? 1.0f : 0.0f)) > 1e-3f;
                    }
                }
            }
            if (!moved) {
                skinning.clear();
            } else {
                g.posed = true;
            }
        }
    }
    // A vertex (or, with `w` 0, a direction) moved by the pose.
    auto skin = [&](const formats::MdlVertex& v, const std::array<float, 3>& p, float w) {
        if (skinning.empty()) {
            return p;
        }
        std::array<float, 3> out{};
        float total = 0;
        for (std::size_t k = 0; k < v.weights.size(); ++k) {
            if (v.weights[k] == 0 || v.bones[k] >= skinning.size()) {
                continue;
            }
            const auto& m = skinning[v.bones[k]];
            const float f = static_cast<float>(v.weights[k]) / 255.0f;
            total += f;
            for (std::size_t r = 0; r < 3; ++r) {
                out[r] += f * (m[r][0] * p[0] + m[r][1] * p[1] + m[r][2] * p[2] + m[r][3] * w);
            }
        }
        return total > 0 ? out : p;
    };
    bool needs_normals = false;
    for (std::size_t b = 0; b < mdl.body_parts.size(); ++b) {
        const auto& part = mdl.body_parts[b];
        // The body's model of this part: (body / base) % its models (Source's
        // R_StudioSetupModel); the first with no body given.
        const std::size_t pick =
            part.models.empty() ? 0 : static_cast<std::size_t>(body / std::max(part.base, 1)) % part.models.size();
        if (part.models.empty() || vtx.body_parts[b].models.size() <= pick || vtx.body_parts[b].models[pick].lods.empty()) {
            continue;
        }
        const auto& mo = part.models[pick];
        const auto& lods = vtx.body_parts[b].models[pick].lods;
        const auto& lod = lods[0];
        if (lod_switch.empty()) {
            for (const auto& l : lods) {
                lod_switch.push_back(l.switch_point);
            }
        }
        const auto vertex_base = static_cast<std::uint32_t>(vertices.size());
        needs_normals = needs_normals || std::any_of(mo.vertices.begin(), mo.vertices.end(),
                                                      [](const formats::MdlVertex& v) { return !v.has_normal; });
        for (const auto& v : mo.vertices) {
            auto t = mo.has_tangents ? v.tangent : std::array<float, 4>{};
            const auto p = skin(v, v.position, 1.0f);
            const auto n = skin(v, v.normal, 0.0f);
            const auto u = skin(v, {t[0], t[1], t[2]}, 0.0f);
            if (skinned) {
                // The bone it follows (mdl_rigid_bones: its one weighted bone).
                std::size_t bone = 0;
                for (std::size_t k = 0; k < v.weights.size(); ++k) {
                    if (v.weights[k] != 0) {
                        bone = v.bones[k];
                        break;
                    }
                }
                t[3] = (t[3] < 0.0f ? -1.0f : 1.0f) * static_cast<float>(1 + bone);
                auto& box = g.bone_boxes[bone];
                for (std::size_t k = 0; k < 3; ++k) {
                    box[k] = std::min(box[k], p[k]);
                    box[k + 3] = std::max(box[k + 3], p[k]);
                }
            }
            vertices.push_back({{p[0], p[1], p[2]}, {v.uv[0], v.uv[1]}, {n[0], n[1], n[2]}, {u[0], u[1], u[2], t[3]}});
        }
        for (std::size_t me = 0; me < mo.meshes.size() && me < lod.meshes.size(); ++me) {
            const auto tris = lod.meshes[me].triangles();
            if (tris.empty()) {
                continue;
            }
            MeshRange r{static_cast<std::uint32_t>(indices.size()), static_cast<std::uint32_t>(tris.size()),
                        mo.meshes[me].material, {}};
            for (std::uint32_t t : tris) {
                indices.push_back(vertex_base + mo.meshes[me].vertex_offset + t);
            }
            // The same mesh's other levels of detail (the same vertices).
            for (std::size_t l = 1; l < lods.size(); ++l) {
                const auto more = me < lods[l].meshes.size() ? lods[l].meshes[me].triangles()
                                                             : std::vector<std::uint32_t>{};
                r.lods.push_back({static_cast<std::uint32_t>(lod_indices.size()),
                                  static_cast<std::uint32_t>(more.size())});
                for (std::uint32_t t : more) {
                    lod_indices.push_back(vertex_base + mo.meshes[me].vertex_offset + t);
                }
            }
            ranges.push_back(std::move(r));
            g.triangles += tris.size() / 3;
        }
    }
    if (!indices.empty() && needs_normals) {
        std::vector<std::array<float, 3>> positions;
        positions.reserve(vertices.size());
        for (const Vertex& v : vertices) {
            positions.push_back({v.position[0], v.position[1], v.position[2]});
        }
        const auto normals = detail::smooth_normals(positions, indices);
        for (std::size_t v = 0; v < vertices.size(); ++v) {
            vertices[v].normal[0] = normals[v][0];
            vertices[v].normal[1] = normals[v][1];
            vertices[v].normal[2] = normals[v][2];
        }
        g.generated_normals = true;
    }
}

void PropRenderer::prepare_models(const std::vector<std::pair<std::string, std::string>>& models) {
    // Each model's files once, then each pose's vertices once, on every thread.
    std::vector<std::string> paths;
    std::unordered_set<std::string> seen;
    for (const auto& [path, pose] : models) {
        if (!parsed_.contains(path) && seen.insert(path).second) {
            paths.push_back(path);
        }
    }
    std::vector<std::shared_ptr<const ParsedModel>> files(paths.size());
    core::JobPool::shared().parallel_for(paths.size(), [&](std::size_t i) { files[i] = read_files(assets_, paths[i]); });
    for (std::size_t i = 0; i < paths.size(); ++i) {
        parsed_.emplace(paths[i], std::move(files[i]));
    }
    std::vector<std::string> keys, poses;
    std::vector<std::unique_ptr<Geometry>> built;
    seen.clear();
    for (const auto& [path, pose] : models) {
        std::string key = model_key(path, pose);
        if (!models_.contains(key) && !prepared_.contains(key) && seen.insert(key).second) {
            built.push_back(std::make_unique<Geometry>());
            built.back()->files = parsed_.at(path);
            keys.push_back(std::move(key));
            poses.push_back(pose);
        }
    }
    core::JobPool::shared().parallel_for(built.size(), [&](std::size_t i) {
        try {
            build_geometry(assets_, *built[i], poses[i]);
        } catch (...) {
            built[i]->error = std::current_exception();
        }
    });
    for (std::size_t i = 0; i < keys.size(); ++i) {
        prepared_.emplace(std::move(keys[i]), std::move(built[i]));
    }
}

std::string PropRenderer::model_key(const std::string& path, const std::string& pose) {
    return pose.empty() ? path : path + "|" + pose;
}

const PropRenderer::Model* PropRenderer::load_model(const std::string& path, const std::string& pose) {
    const std::string key = model_key(path, pose);
    if (auto it = models_.find(key); it != models_.end()) {
        return it->second.get();
    }
    std::unique_ptr<Model> model;
    try {
        std::unique_ptr<Geometry> g;
        if (auto it = prepared_.find(key); it != prepared_.end()) {
            g = std::move(it->second);
            prepared_.erase(it);
        } else {
            g = std::make_unique<Geometry>();
            g->files = parsed(path);
            try {
                build_geometry(assets_, *g, pose);
            } catch (...) {
                g->error = std::current_exception();
            }
        }
        stats_.posed_models += g->posed;
        stats_.triangles += g->triangles;
        stats_.generated_normals += g->generated_normals;
        if (g->error) {
            std::rethrow_exception(g->error);
        }
        if (!g->indices.empty()) {
            const formats::MdlFile& mdl = *g->files->mdl;
            const std::vector<Vertex>& vertices = g->vertices;
            std::vector<std::uint32_t>& indices = g->indices;
            using MeshRange = Geometry::MeshRange;
            const std::vector<MeshRange>& ranges = g->ranges;
            model = std::make_unique<Model>();
            glm::vec3 lo(INFINITY), hi(-INFINITY);
            for (const Vertex& v : vertices) {
                lo = glm::min(lo, glm::make_vec3(v.position));
                hi = glm::max(hi, glm::make_vec3(v.position));
            }
            const glm::vec3 center = (lo + hi) * 0.5f;
            model->center = {center.x, center.y, center.z};
            model->radius = glm::length(hi - lo) * 0.5f;
            model->half_extent = {(hi.x - lo.x) * 0.5f, (hi.y - lo.y) * 0.5f, (hi.z - lo.z) * 0.5f};
            model->positions.reserve(vertices.size());
            for (const Vertex& v : vertices) {
                model->positions.push_back({v.position[0], v.position[1], v.position[2]});
                model->normals.push_back({v.normal[0], v.normal[1], v.normal[2]});
            }
            model->triangle_indices = indices;
            // As open as the same model was found at the map's load; else all open.
            const auto own = own_open_.find(path);
            model->open = open_buffer(own != own_open_.end() && own->second.size() == vertices.size()
                                          ? own->second
                                          : std::vector<std::uint8_t>(vertices.size(), 255));
            // The other levels of detail's triangles after LOD 0's.
            const auto lod_base = static_cast<std::uint32_t>(indices.size());
            indices.insert(indices.end(), g->lod_indices.begin(), g->lod_indices.end());
            model->lod_switch = std::move(g->lod_switch);
            model->bone_boxes = std::move(g->bone_boxes);
            model->vertices = device_.create_buffer({vertices.size() * sizeof(Vertex), rhi::BufferUsage::Vertex},
                                                    std::as_bytes(std::span(vertices)));
            model->indices = device_.create_buffer({indices.size() * sizeof(std::uint32_t), rhi::BufferUsage::Index},
                                                   std::as_bytes(std::span(indices)));
            const std::size_t families = std::max<std::size_t>(1, mdl.skin_families.size());
            model->skins.resize(families);
            for (std::size_t f = 0; f < families; ++f) {
                for (const MeshRange& r : ranges) {
                    Mesh mesh;
                    mesh.first_index = r.first;
                    mesh.index_count = r.count;
                    for (const auto& [first, count] : r.lods) {
                        mesh.lods.push_back({lod_base + first, count});
                    }
                    mesh.material = &materials_.material(detail::model_material_name(assets_, mdl, mdl.texture_for(r.material, f)));
                    if (mesh.material->skip && !mesh.material->glass_only) {
                        continue;
                    }
                    const RenderMaterial& mm = *mesh.material;
                    const rhi::Texture* envmap = mm.envmap ? mm.envmap : materials_.black_cube();
                    const rhi::Texture* mask = mm.envmap_mask ? mm.envmap_mask : materials_.white();
                    const rhi::Texture* bump = bump_of(mm);
                    const rhi::Texture* detail_map = mm.detail ? mm.detail : materials_.white();
                    const rhi::Texture* textures[] = {mm.base, mm.base2, envmap, mask, bump, detail_map};
                    mesh.bind_group = material_group(textures);
                    for (const rhi::Texture* frame : mm.base_frames) {
                        const rhi::Texture* frame_textures[] = {frame, mm.multiply_layers ? mm.base2 : frame, envmap, mask,
                                                                bump,  detail_map};
                        mesh.frame_bind_groups.push_back(
                            material_group(frame_textures));
                    }
                    model->skins[f].push_back(std::move(mesh));
                }
            }
            ++stats_.models;
        }
    } catch (const formats::FormatError& e) {
        std::fprintf(stderr, "model %s: %s\n", path.c_str(), e.what());
        model.reset();
    }
    if (!model) {
        ++stats_.missing_models;
    }
    return models_.emplace(key, std::move(model)).first->second.get();
}

const rhi::Pipeline& PropRenderer::pipeline_for(const RenderMaterial& m, bool translucent) const {
    const std::size_t blend = !translucent ? 0 : (m.additive ? 2 : 1);
    return *pipelines_[blend][m.no_cull ? 1 : 0];
}

std::size_t PropRenderer::lit_by_lamps(const LampRows& lamps) const {
    std::size_t count = 0;
    for (const Instance& inst : instances_) {
        count += lamp_tag(lamps, inst.lighting) != 0;
    }
    return count;
}

std::size_t PropRenderer::build_shader_data(const PropDrawSettings& settings) {
    static const std::vector<MaterialParams> kDefaults{MaterialParams{}};
    const std::vector<MaterialParams>& params = settings.material_params ? *settings.material_params : kDefaults;
    // Shader data: the fog (2 float4), the eye (w: where the instance blocks
    // start), the dynamic lights (16 float4), the wind, the casting lamps
    // (36 float4: LampShadows::rows, or nothing), the material params table, then a block per instance drawn in
    // this pass while room is left: its local lights (8 float4) and its
    // model-to-world rows (3 float4), its bend in the wind and its tint
    // (its rendercolor, for the dynamic lights: the cube and the local
    // lights come tinted; the fourth float: which of the casting lamps its
    // local lights are, lamp_tag).
    constexpr std::size_t kHeadFloats = 12 + kMaxDynamicLights * kDynamicLightFloats + 4 + kLampFloats + kFireFloats;
    constexpr std::size_t kBlockFloats = kLocalLightFloats + 12 + 4 + 4;
    constexpr std::size_t kTagFloat = kBlockFloats - 1;
    // OpenBL's lamp shadows on the props (not on the 3D skybox's).
    const LampRows* lamps = settings.skybox ? nullptr : settings.lamp_shadows;
    const LampPlaces places = lamp_places(lamps);
    constexpr std::size_t kRowFloats = sizeof(MaterialParams) / sizeof(float);
    const std::size_t capacity = rhi::kMaxShaderDataSize / sizeof(float) - kHeadFloats;
    const std::size_t rows = std::min({params.size(), capacity / kRowFloats, std::size_t{0xFFFF}});
    const auto fog = settings.fog.rows();
    shader_data_.assign(fog.begin(), fog.end());
    const std::size_t blocks_start = kHeadFloats / 4 + rows * kRowFloats / 4;
    shader_data_.insert(shader_data_.end(),
                        {settings.eye[0], settings.eye[1], settings.eye[2], static_cast<float>(blocks_start)});
    const auto lights = pack_dynamic_lights(settings.dynamic_lights, settings.light_scale);
    shader_data_.insert(shader_data_.end(), lights.begin(), lights.end());
    shader_data_.insert(shader_data_.end(), {settings.wind[0], settings.wind[1], settings.wind[2], settings.contact_shade});
    static const LampRows kNoLamps{};
    const LampRows& lamp_rows = lamps ? *lamps : kNoLamps;
    shader_data_.insert(shader_data_.end(), lamp_rows.begin(), lamp_rows.end());
    // OpenBL's: the fires' lights that waver, in the props' light's terms.
    FireRows fires = settings.fires && !settings.skybox ? *settings.fires : FireRows{};
    for (std::size_t i = 0; i < kFireLights; ++i) {
        for (std::size_t c = 4; c < 7; ++c) {
            fires[i * kFireRows * 4 + c] *= settings.light_scale;
        }
    }
    shader_data_.insert(shader_data_.end(), fires.begin(), fires.end());
    const auto* first = reinterpret_cast<const float*>(params.data());
    shader_data_.insert(shader_data_.end(), first, first + rows * kRowFloats);

    // OpenBL's: what stops the dynamic lights (render/light_walls.hpp), a
    // table a light after the instances' blocks, where it fits; the light's
    // row in the head says where.
    const auto append_walls = [&] {
        if (!settings.light_walls || !settings.dynamic_lights || settings.skybox) {
            return;
        }
        for (std::size_t i = 0; i < std::min(settings.dynamic_lights->size(), kMaxDynamicLights); ++i) {
            const std::shared_ptr<const LightWalls>& walls = (*settings.light_walls)[i];
            if (!walls ||
                (shader_data_.size() + LightWalls::kRows * 4) * sizeof(float) > rhi::kMaxShaderDataSize) {
                continue;
            }
            shader_data_[12 + i * kDynamicLightFloats + kDynamicLightWallsFloat] =
                static_cast<float>(shader_data_.size() / 4);
            append_light_walls(shader_data_, *walls);
        }
    };
    Blocks& kept = blocks_[settings.skybox ? 1 : 0];
    const std::size_t head = shader_data_.size();
    if (kept.valid && kept.light_scale == settings.light_scale && kept.head == head &&
        kept.index.size() == instances_.size()) {
        if (lamps && kept.lamps != places) {
            // Other lamps cast now: which of them each prop's lights are.
            // (Without lamps the tags are left: no row above names a lamp.)
            for (std::size_t i = 0; i < instances_.size(); ++i) {
                if (const std::uint32_t block = kept.index[i]; block != UINT32_MAX) {
                    kept.data[block * kBlockFloats + kTagFloat] =
                        static_cast<float>(lamp_tag(*lamps, instances_[i].lighting));
                }
            }
            kept.lamps = places;
        }
        shader_data_.insert(shader_data_.end(), kept.data.begin(), kept.data.end());
        instance_blocks_ = kept.index;
        append_walls();
        return rows;
    }
    instance_blocks_.assign(instances_.size(), UINT32_MAX);
    std::uint32_t blocks = 0;
    // A skinned instance's bones follow its block, as many blocks as they
    // fill (kSkinned); those instances go first, as they are not drawn
    // without them.
    for (const bool skinned : {true, false}) {
        for (std::size_t i = 0; i < instances_.size(); ++i) {
            const Instance& inst = instances_[i];
            if (inst.palette.empty() != !skinned) {
                continue;
            }
            const std::size_t bone_blocks = (inst.palette.size() + kBlockFloats - 1) / kBlockFloats;
            if (inst.skybox != settings.skybox || blocks + bone_blocks >= 0xFFFF ||
                (shader_data_.size() + kBlockFloats * (1 + bone_blocks)) * sizeof(float) > rhi::kMaxShaderDataSize) {
                continue;
            }
            instance_blocks_[i] = blocks;
            blocks += static_cast<std::uint32_t>(1 + bone_blocks);
            const auto local = inst.tint == kNoTint
                                   ? pack_local_lights(inst.lighting, inst.transform, settings.light_scale)
                                   : pack_local_lights(tinted(inst.lighting, inst.tint), inst.transform,
                                                       settings.light_scale);
            shader_data_.insert(shader_data_.end(), local.begin(), local.end());
            for (std::size_t r = 0; r < 3; ++r) {
                for (std::size_t c = 0; c < 4; ++c) {
                    shader_data_.push_back(inst.transform[c * 4 + r]); // Column-major.
                }
            }
            shader_data_.insert(shader_data_.end(),
                                {inst.wind.pivot, inst.wind.per_height, inst.wind.bend, inst.wind.flutter});
            shader_data_.insert(shader_data_.end(),
                                {inst.tint[0], inst.tint[1], inst.tint[2],
                                 lamps ? static_cast<float>(lamp_tag(*lamps, inst.lighting)) : 0.0f});
            shader_data_.insert(shader_data_.end(), inst.palette.begin(), inst.palette.end());
            shader_data_.resize(shader_data_.size() + bone_blocks * kBlockFloats - inst.palette.size(), 0.0f);
        }
    }
    kept.valid = true;
    kept.light_scale = settings.light_scale;
    kept.head = head;
    kept.lamps = places;
    kept.data.assign(shader_data_.begin() + static_cast<std::ptrdiff_t>(head), shader_data_.end());
    kept.index = instance_blocks_;
    append_walls();
    return rows;
}

void PropRenderer::blocks_changed() {
    for (Blocks& b : blocks_) {
        b.valid = false;
    }
}

void PropRenderer::draw_instance(rhi::CommandList& cmd, const std::array<float, 16>& vp,
                                 const PropDrawSettings& settings, std::size_t rows, std::size_t index,
                                 bool translucent, Bound& bound, const rhi::ShaderDataRef* data) {
    const Instance& inst = instances_[index];
    if (inst.hidden || inst.skybox != settings.skybox || inst.alpha <= 0.0f ||
        (settings.visibility && !settings.visibility->object(inst.leaves, inst.mins, inst.maxs))) {
        return;
    }
    if (settings.fog.feeding != Fog::Feeding::None && inst.entity >= 0 &&
        inst.maxs[2] > settings.fog.feeding_feet + Fog::kFeedingHeight + Fog::kFeedingRise) {
        return; // (The static props are the world's: they stay.)
    }
    const bool fading = inst.alpha < 1.0f;
    if (fading && !translucent) {
        return; // Drawn whole with the translucent things.
    }
    const std::uint32_t block = instance_blocks_[index];
    if (!inst.palette.empty() && block == UINT32_MAX) {
        return; // Its bones did not fit (build_shader_data).
    }
    const bool blown = inst.wind.moves() && inst.palette.empty() && block != UINT32_MAX &&
                       (settings.wind[0] != 0.0f || settings.wind[1] != 0.0f);
    const std::uint32_t skin_bits = !inst.palette.empty() ? kSkinned : blown ? kWind : 0u;
    auto bind = [&](const rhi::Pipeline& pipeline) {
        if (&pipeline != bound.pipeline) {
            cmd.set_pipeline(pipeline);
            if (data) {
                cmd.bind_shader_data(*data);
            } else {
                cmd.set_shader_data(shader_data_.data(), shader_data_.size() * sizeof(float));
            }
            bound.pipeline = &pipeline;
        }
    };
    PushConstants pc{};
    const glm::mat4 mvp = glm::make_mat4(vp.data()) * glm::make_mat4(inst.transform.data());
    std::memcpy(pc.mvp, glm::value_ptr(mvp), sizeof(pc.mvp));
    for (std::size_t k = 0; k < 4; ++k) {
        pc.model_z[k] = inst.transform[k * 4 + 2]; // Column-major: row 2.
    }
    // Without a block, every light is folded into the cube.
    const AmbientCube& cube = block != UINT32_MAX ? inst.lighting.cube : inst.lighting.folded;
    for (std::size_t h = 0; h < 18; ++h) {
        const std::uint32_t half = detail::to_half(cube.color[h / 3][h % 3] * inst.tint[h % 3] * settings.light_scale);
        pc.cube[h / 2] = (h % 2) ? ((pc.cube[h / 2] & 0xFFFFu) | (half << 16)) : half;
    }
    const std::uint32_t block_bits = block != UINT32_MAX ? block << 16 : 0u;
    const std::uint32_t light_bits = block != UINT32_MAX ? kLights : 0u;
    const std::uint32_t fade_bits =
        fading ? (255u - static_cast<std::uint32_t>(inst.alpha * 255.0f)) << kFadeShift : 0u;
    // Turning into its next LOD (not while fading: it is drawn whole then):
    // both drawn, each over the samples the other leaves.
    const std::uint32_t share =
        fading || inst.lod_next <= 0.0f ? 0u
                                        : std::clamp(static_cast<std::uint32_t>(inst.lod_next * 64.0f + 0.5f), 1u, 63u);
    const auto draw_lod = [&](std::size_t lod, std::uint32_t lod_bits) {
        for (const Mesh& mesh : inst.model->skins[inst.skin]) {
            const RenderMaterial& m = *mesh.material;
            const bool blend = blended(m, inst.skybox);
            if (blend != translucent && !fading) {
                continue;
            }
            const GlassView* glass = m.refract && settings.glass && settings.glass->scene ? settings.glass : nullptr;
            if (m.glass_only && !glass) {
                continue;
            }
            // A fading prop's opaque meshes blend by the fade, without writing depth.
            bind(!glass && (blend || !fading) ? pipeline_for(m, blend) : *pipelines_[1][m.no_cull ? 1 : 0]);
            if (inst.model != bound.model) {
                cmd.set_vertex_buffer(*inst.model->vertices);
                cmd.set_index_buffer(*inst.model->indices);
                bound.model = inst.model;
            }
            if (&inst != bound.open) {
                bind_open(cmd, inst);
                bound.open = &inst;
            }
            pc.alpha_ref = shader_alpha_ref(m);
            // An additive, self-illuminated model (sp_giovanni_5's shafts of
            // light, beam.mdl) shows its texture's own colour, added by its
            // alpha: fitted to footage of the original, where the shafts are
            // about three times as bright as the little light that reaches them
            // would make them (docs/RENDERING.md#additive-surfaces).
            const bool glows = m.additive && m.self_illum;
            const bool lit = !(m.unlit || glows || settings.fullbright);
            pc.flags = (m.alpha_test ? kAlphaTest : 0) | (lit ? 0 : kUnlit) |
                       (lit && settings.pixel_light ? kPixelLight : 0) |
                       (m.self_illum ? kSelfIllum : 0) | (blend ? kTranslucent : 0) |
                       (m.multiply_layers ? kMultiplyLayers : 0) | (m.additive ? kAdditive : 0) |
                       (settings.bumpmaps && (m.bumpmap || (lit && m.shipped_bumpmap && settings.shipped_bumps &&
                                                            settings.pixel_light))
                            ? kBump
                            : 0) | (m.detail ? kDetail : 0) | light_bits | fade_bits |
                       skin_bits | lod_bits;
            pc.params_index = (m.params_index < rows ? m.params_index : 0) | block_bits;
            const rhi::BindGroup* group = mesh.frame_bind_groups.empty()
                                              ? mesh.bind_group.get()
                                              : mesh.frame_bind_groups[m.base_frame % mesh.frame_bind_groups.size()].get();
            if (settings.skybox && settings.sky_layers && mesh.sky_group) {
                group = mesh.sky_group.get();
            }
            if (m.envmap && settings.envmaps && block != UINT32_MAX) {
                pc.flags |= kEnvmap | (static_cast<std::uint32_t>(m.envmap_mask_mode) << kEnvmapMaskShift);
                if (m.envmap_nearest && inst.cubemap && inst.cubemap != m.envmap) {
                    auto& g = mesh.cubemap_groups[inst.cubemap];
                    if (!g) {
                        const rhi::Texture* textures[] = {m.base, m.base2, inst.cubemap, m.envmap_mask,
                                                          bump_of(m),
                                                          m.detail ? m.detail : materials_.white()};
                        g = material_group(textures);
                    }
                    group = g.get();
                }
            }
            if (m.text_console) {
                // A terminal's screen: its own picture, if it has one yet.
                if (const auto screen = screens_.find(inst.entity); screen != screens_.end()) {
                    group = screen->second.group.get();
                }
            }
            PushConstants own = pc;
            if (glass) {
                // Bending what is behind it (the amount as the original's
                // Refract_DX80 takes it: docs/RENDERING.md#refract-glass).
                own.flags = kRefract | (pc.flags & (kEnvmap | kLights | kSkinned | kWind | 0xFFFE0000u));
                own.alpha_ref = m.refract_amount > 0.1f ? m.refract_amount * 0.015f : m.refract_amount;
                for (std::size_t k = 0; k < 3; ++k) {
                    own.cube[k] = std::bit_cast<std::uint32_t>(m.refract_tint[k]);
                }
                if (refract_version_ != glass->version) {
                    refract_groups_.clear();
                    refract_version_ = glass->version;
                }
                const rhi::Texture* cube = !m.envmap                                ? materials_.black_cube()
                                           : m.envmap_nearest && inst.cubemap ? inst.cubemap
                                                                              : m.envmap;
                auto& g = refract_groups_[{m.dudv, cube}];
                if (!g) {
                    const rhi::Texture* textures[] = {m.dudv ? m.dudv : materials_.white(), glass->scene, cube,
                                                      materials_.white(), materials_.white(), materials_.white()};
                    g = material_group(textures);
                }
                group = g.get();
            }
            cmd.set_bind_group(*group);
            cmd.push_constants(&own, sizeof(own));
            const auto [first, count] = mesh.range(lod);
            if (count) {
                cmd.draw_indexed(count, first);
            }
        }
    };
    draw_lod(inst.lod, share << kLodBlendShift);
    if (share) {
        draw_lod(inst.lod + 1u, (share << kLodBlendShift) | kLodNext);
    }
    if (!translucent) {
        return;
    }
    // Highlighted: again, additive and unlit, in the highlight's texture.
    if (inst.entity >= 0 && inst.entity == highlight_entity_ && highlight_group_ && highlight_alpha_ > 0) {
        bind(*pipelines_[highlight_additive_ ? 2 : 1][0]);
        if (inst.model != bound.model) {
            cmd.set_vertex_buffer(*inst.model->vertices);
            cmd.set_index_buffer(*inst.model->indices);
            bound.model = inst.model;
        }
        bind_open(cmd, inst);
        bound.open = &inst;
        const std::uint32_t glow =
            (255u - static_cast<std::uint32_t>(std::clamp(highlight_alpha_, 0.0f, 1.0f) * 255.0f)) << kFadeShift;
        for (const Mesh& mesh : inst.model->skins[inst.skin]) {
            pc.alpha_ref = 0;
            pc.flags = kUnlit | kTranslucent | (highlight_additive_ ? kAdditive : 0) | glow | skin_bits;
            pc.params_index = 0 | block_bits;
            cmd.set_bind_group(*highlight_group_);
            cmd.push_constants(&pc, sizeof(pc));
            const auto [first, count] = mesh.range(inst.lod);
            if (count) {
                cmd.draw_indexed(count, first);
            }
        }
    }
    // Decals on this prop: alpha-blended over it, lit like it; a
    // DecalModulate one darkening or lightening what is there.
    for (const Decal& decal : inst.decals) {
        const RenderMaterial& m = *decal.material;
        bind(m.modulate ? *modulate_pipeline_ : *pipelines_[1][0]);
        cmd.set_vertex_buffer(*decal.vertices);
        cmd.set_index_buffer(*decal.indices);
        cmd.set_second_vertex_buffer(*decal.open);
        bound.model = nullptr;
        bound.open = nullptr;
        pc.alpha_ref = m.alpha_ref;
        const bool lit = !(m.unlit || settings.fullbright);
        pc.flags = (m.alpha_test ? kAlphaTest : 0) | (lit ? 0 : kUnlit) |
                   (lit && settings.pixel_light ? kPixelLight : 0) |
                   (m.self_illum ? kSelfIllum : 0) | kTranslucent | (m.modulate ? kModulate : 0) | light_bits |
                   fade_bits | (blown ? kWind : 0u);
        pc.params_index = (m.params_index < rows ? m.params_index : 0) | block_bits;
        cmd.set_bind_group(*decal.bind_group);
        cmd.push_constants(&pc, sizeof(pc));
        cmd.draw_indexed(decal.index_count, 0);
    }
}

void PropRenderer::update_fades(const std::array<float, 3>& eye) {
    for (Instance& inst : instances_) {
        if (!inst.fade) {
            continue;
        }
        // Measured to the prop's origin (engine.dll takes its render origin).
        const auto& o = inst.fade->origin;
        const float dx = o[0] - eye[0], dy = o[1] - eye[1], dz = o[2] - eye[2];
        inst.alpha = formats::static_prop_fade(*inst.fade, std::sqrt(dx * dx + dy * dy + dz * dz));
    }
}

void PropRenderer::update_lods(const LodView& view) {
    for (Instance& inst : instances_) {
        const LodBlend blend = inst.model ? studio_lod_blend(view, inst.model->lod_switch, inst.mins, inst.maxs)
                                          : LodBlend{};
        inst.lod = static_cast<std::uint8_t>(blend.lod);
        inst.lod_next = blend.next;
    }
}

void PropRenderer::set_entity_states(const std::vector<EntityState>& states) {
    blocks_changed();
    for (Instance& inst : instances_) {
        if (inst.entity < 0 || static_cast<std::size_t>(inst.entity) >= states.size()) {
            continue;
        }
        apply_state(inst, states[static_cast<std::size_t>(inst.entity)]);
    }
}

std::vector<bool> PropRenderer::number_static_props(std::int32_t first) {
    blocks_changed();
    std::vector<bool> drawn(bsp_.static_props.size(), false);
    for (Instance& inst : instances_) {
        if (inst.static_prop >= 0) {
            inst.entity = first - inst.static_prop;
            inst.fade.reset(); // It is another's to show and hide now.
            inst.alpha = 1.0f;
            drawn[static_cast<std::size_t>(inst.static_prop)] = true;
        }
    }
    entity_instances_.clear();
    return drawn;
}

void PropRenderer::set_entity_state(std::int32_t entity, const EntityState& state) {
    if (entity == -1) {
        return; // The static props' number: none of them is moved.
    }
    for (const std::size_t i : instances_of(entity)) {
        Instance& inst = instances_[i];
        if (state.hidden && inst.hidden) {
            continue; // Still put away: nothing drawn changes.
        }
        blocks_changed();
        apply_state(inst, state);
    }
}

void PropRenderer::apply_state(Instance& inst, const EntityState& state) {
    inst.hidden = state.hidden;
    inst.alpha = state.alpha; // (Entities have no distance fade.)
    inst.tint = state.color;
    // Carried by a door or turned: the motion after the map pose. (Its
    // lighting stays as sampled in the map pose.)
    inst.transform = state.transform ? multiply(transform_matrix(*state.transform), inst.map_transform)
                                     : inst.map_transform;
    if (inst.rigid_pose) {
        inst.transform = multiply(inst.transform, *inst.rigid_pose);
    }
    if (state.transform != inst.moved) {
        // It has moved (a knob on a door that swings): the box it is
        // culled by and the leaves it is seen from go with it. Left
        // where the map put them, it vanished whenever that place was
        // out of view or out of sight.
        inst.moved = state.transform;
        fit_box(inst);
        // Lit where it is now, as Source lights a model each frame at
        // its origin: carried 16 units or more from where it was last
        // lit, sampled again (the Ocean House's fallen elevator, lit
        // until then at the top of its shaft). *OpenBL's* step.
        const glm::mat4 m = glm::make_mat4(inst.transform.data());
        const glm::vec3 c(m * glm::vec4(glm::make_vec3(model_box(inst).first.data()), 1.0f));
        const glm::vec3 was = glm::make_vec3(inst.lit_at.data());
        if (!inst.explicit_lighting_origin && glm::distance(c, was) >= 16.0f) {
            if (!lighting_) {
                lighting_ = std::make_unique<PropLighting>(bsp_);
            }
            light_instance(inst, *lighting_, std::nullopt);
        }
    }
    if (state.skin >= 0 && static_cast<std::size_t>(state.skin) < inst.model->skins.size() &&
        static_cast<std::size_t>(state.skin) != inst.skin) {
        inst.skin = static_cast<std::size_t>(state.skin);
        inst.envmapped = inst.has_translucent = false;
        for (const Mesh& mesh : inst.model->skins[inst.skin]) {
            inst.envmapped = inst.envmapped || mesh.material->envmap;
            inst.has_translucent = inst.has_translucent || blended(*mesh.material, inst.skybox);
        }
        if (inst.envmapped && !inst.cubemap) {
            const formats::Vec3 c{(inst.mins[0] + inst.maxs[0]) * 0.5f, (inst.mins[1] + inst.maxs[1]) * 0.5f,
                                  (inst.mins[2] + inst.maxs[2]) * 0.5f};
            inst.cubemap = materials_.nearest_cubemap(c);
        }
    }
}

std::uint32_t PropRenderer::pose_steps(const std::string& path, const std::string& sequence) {
    const std::string key = path + "|" + sequence;
    if (const auto it = pose_steps_.find(key); it != pose_steps_.end()) {
        return it->second;
    }
    std::uint32_t steps = 0;
    try {
        const auto files = parsed(path);
        if (const auto played = files ? find_sequence(assets_, files->mdl, sequence) : std::nullopt) {
            // 60 steps a second (the poses between frames sampled as the
            // original's renderer blends them), 256 in all; one for a
            // single frame.
            const formats::MdlFile& file = *played->file;
            const auto& a = file.animations[static_cast<std::size_t>(file.sequences[played->sequence].animation)];
            const std::uint32_t frames = a.frame_count > 1 ? a.frame_count - 1 : 1;
            const float seconds = a.fps > 0 ? static_cast<float>(frames) / a.fps : 0.0f;
            steps = a.frame_count > 1 ? std::clamp(static_cast<std::uint32_t>(seconds * 60.0f + 0.5f), 1u, 256u) : 1u;
        }
    } catch (const std::exception&) {
    }
    pose_steps_.emplace(key, steps);
    return steps;
}

const std::vector<std::size_t>& PropRenderer::instances_of(std::int32_t entity) {
    if (entity_instances_.empty()) {
        for (std::size_t i = 0; i < instances_.size(); ++i) {
            if (instances_[i].entity != -1) {
                entity_instances_[instances_[i].entity].push_back(i);
            }
        }
    }
    static const std::vector<std::size_t> kNone;
    const auto found = entity_instances_.find(entity);
    return found == entity_instances_.end() ? kNone : found->second;
}

void PropRenderer::set_entity_pose(std::int32_t entity, const std::string& sequence, float cycle) {
    if (sequence == "#0") {
        return; // A class's fall back on the model's first sequence: as it is drawn already.
    }
    blocks_changed();
    for (const std::size_t i : instances_of(entity)) {
        Instance& inst = instances_[i];
        // A model whose vertices all follow one bone moves whole: its mesh
        // as stored, carried by that bone's pose at this very cycle, so it
        // moves as smoothly as the frames come rather than in the steps
        // below (sp_ninesintro's taxi and grenade play 61 and 51 seconds:
        // about four steps a second; sp_theatre's courtroom sword, stake
        // and cigar 157: one and a half, hopping from hand to hand). Skinned
        // by that bone alone, the mesh is just where the original's
        // renderer, which skins each frame, draws it.
        if (const auto files = parsed(inst.path); files && files->sole_bone) {
            const formats::MdlFile& mdl = *files->mdl;
            const auto played = find_sequence(assets_, files->mdl, sequence);
            const Model* stored = played ? load_model(inst.path) : nullptr;
            if (!stored || stored->skins.size() != inst.model->skins.size()) {
                continue;
            }
            formats::MdlMatrix s{};
            try {
                s = formats::mdl_skinning_matrices(
                    mdl.bones,
                    formats::mdl_world_transforms(mdl.bones, sample_played(mdl, *played, std::clamp(cycle, 0.0f, 1.0f))))
                    [*files->sole_bone];
            } catch (const formats::FormatError&) {
                continue;
            }
            inst.model = stored;
            inst.pose = sequence + "@rigid";
            inst.rigid_pose = std::array<float, 16>{s[0][0], s[1][0], s[2][0], 0.0f, s[0][1], s[1][1], s[2][1], 0.0f,
                                                    s[0][2], s[1][2], s[2][2], 0.0f, s[0][3], s[1][3], s[2][3], 1.0f};
            inst.transform = multiply(inst.moved ? multiply(transform_matrix(*inst.moved), inst.map_transform)
                                                 : inst.map_transform,
                                      *inst.rigid_pose);
            // Its box and light where it is, each 16 units it goes.
            const glm::mat4 m = glm::make_mat4(inst.transform.data());
            const glm::vec3 c(m * glm::vec4(glm::make_vec3(stored->center.data()), 1.0f));
            if (glm::distance(c, glm::make_vec3(inst.rigid_fitted.data())) >= 16.0f) {
                inst.rigid_fitted = {c.x, c.y, c.z};
                fit_box(inst);
                if (!inst.explicit_lighting_origin && glm::distance(c, glm::make_vec3(inst.lit_at.data())) >= 16.0f) {
                    if (!lighting_) {
                        lighting_ = std::make_unique<PropLighting>(bsp_);
                    }
                    light_instance(inst, *lighting_, std::nullopt);
                }
            }
            continue;
        }
        // A model whose vertices each follow one bone: its mesh as stored,
        // each vertex moved in the shader by its bone posed at this very
        // cycle (hw_jewelry_1's snuff film doors, 21 bones through 44
        // seconds, which the steps below took a sixth of a second apart:
        // the doors jerked open), as the original's renderer skins each
        // frame.
        if (const auto files = parsed(inst.path); files && files->rigid) {
            const formats::MdlFile& mdl = *files->mdl;
            const auto played = find_sequence(assets_, files->mdl, sequence);
            const Model* skinned = played ? load_model(inst.path, kSkinnedPose) : nullptr;
            if (!skinned || skinned->skins.size() != inst.model->skins.size() ||
                skinned->bone_boxes.size() != mdl.bones.size()) {
                continue;
            }
            std::vector<formats::MdlMatrix> bones;
            try {
                bones = formats::mdl_skinning_matrices(
                    mdl.bones,
                    formats::mdl_world_transforms(mdl.bones, sample_played(mdl, *played, std::clamp(cycle, 0.0f, 1.0f))));
            } catch (const formats::FormatError&) {
                continue;
            }
            if (bones.size() != mdl.bones.size()) {
                continue;
            }
            inst.model = skinned;
            inst.pose = sequence + "@skinned";
            inst.palette.resize(bones.size() * 12);
            std::array<float, 6> box{INFINITY, INFINITY, INFINITY, -INFINITY, -INFINITY, -INFINITY};
            for (std::size_t b = 0; b < bones.size(); ++b) {
                const formats::MdlMatrix& m = bones[b];
                for (std::size_t r = 0; r < 3; ++r) {
                    for (std::size_t c = 0; c < 4; ++c) {
                        inst.palette[b * 12 + r * 4 + c] = m[r][c];
                    }
                }
                // The box around each bone's vertices, carried by the bone.
                const auto& bb = skinned->bone_boxes[b];
                if (bb[0] > bb[3]) {
                    continue;
                }
                for (int corner = 0; corner < 8; ++corner) {
                    const float p[3] = {bb[(corner & 1) ? 3 : 0], bb[(corner & 2) ? 4 : 1], bb[(corner & 4) ? 5 : 2]};
                    for (std::size_t r = 0; r < 3; ++r) {
                        const float w = m[r][0] * p[0] + m[r][1] * p[1] + m[r][2] * p[2] + m[r][3];
                        box[r] = std::min(box[r], w);
                        box[r + 3] = std::max(box[r + 3], w);
                    }
                }
            }
            if (box[0] > box[3]) {
                box = {skinned->center[0] - skinned->half_extent[0], skinned->center[1] - skinned->half_extent[1],
                       skinned->center[2] - skinned->half_extent[2], skinned->center[0] + skinned->half_extent[0],
                       skinned->center[1] + skinned->half_extent[1], skinned->center[2] + skinned->half_extent[2]};
            }
            const bool first = !inst.posed_box;
            inst.posed_box = box;
            // Its box and leaves where the pose has it (a door swung open),
            // each 4 units a side of it goes, and its light each 16 its
            // centre does.
            bool shifted = first;
            for (std::size_t k = 0; k < 6; ++k) {
                shifted = shifted || std::abs(box[k] - inst.posed_fitted[k]) > 4.0f;
            }
            if (shifted) {
                inst.posed_fitted = box;
                fit_box(inst);
                const glm::mat4 m = glm::make_mat4(inst.transform.data());
                const glm::vec3 c(m * glm::vec4(glm::make_vec3(model_box(inst).first.data()), 1.0f));
                if (!inst.explicit_lighting_origin && glm::distance(c, glm::make_vec3(inst.lit_at.data())) >= 16.0f) {
                    if (!lighting_) {
                        lighting_ = std::make_unique<PropLighting>(bsp_);
                    }
                    light_instance(inst, *lighting_, std::nullopt);
                }
            }
            continue;
        }
        const std::uint32_t steps = pose_steps(inst.path, sequence);
        if (steps == 0) {
            continue;
        }
        const auto step = static_cast<std::uint32_t>(std::clamp(cycle, 0.0f, 1.0f) * static_cast<float>(steps) + 0.5f);
        const std::string pose = sequence + "@" + std::to_string(step) + "/" + std::to_string(steps);
        if (pose == inst.pose) {
            continue;
        }
        if (const Model* model = load_model(inst.path, pose); model && model->skins.size() == inst.model->skins.size()) {
            const Model& was = *inst.model;
            inst.model = model;
            inst.pose = pose;
            // A pose that carries the mesh well away from where the last
            // had it (sp_ninesintro's taxi, which its `move` drives some
            // 2500 units down the street from the prop's origin): the box it
            // is culled by and the leaves it is seen from go with it, and it
            // is lit where it is now, as set_entity_states does for a prop
            // carried away. Left at its first pose's, the taxi was culled
            // where it stood before the scene and never seen.
            bool apart = false;
            for (std::size_t k = 0; k < 3; ++k) {
                apart = apart || std::abs(model->center[k] - was.center[k]) > 16.0f ||
                        std::abs(model->half_extent[k] - was.half_extent[k]) > 16.0f;
            }
            if (!apart) {
                continue;
            }
            fit_box(inst);
            const glm::mat4 m = glm::make_mat4(inst.transform.data());
            const glm::vec3 c(m * glm::vec4(glm::make_vec3(model->center.data()), 1.0f));
            if (!inst.explicit_lighting_origin && glm::distance(c, glm::make_vec3(inst.lit_at.data())) >= 16.0f) {
                if (!lighting_) {
                    lighting_ = std::make_unique<PropLighting>(bsp_);
                }
                light_instance(inst, *lighting_, std::nullopt);
            }
        }
    }
}

void PropRenderer::set_highlight(std::int32_t entity, const std::string& material, float alpha, bool additive) {
    highlight_entity_ = entity;
    highlight_alpha_ = alpha;
    highlight_additive_ = additive;
    if (entity < 0 || material == highlight_name_) {
        return;
    }
    highlight_name_ = material;
    highlight_material_ = &materials_.material(material);
    const rhi::Texture* textures[] = {highlight_material_->base, highlight_material_->base2, materials_.black_cube(),
                                      materials_.white(), materials_.white(), materials_.white()};
    highlight_group_ = material_group(textures);
}

void PropRenderer::set_screen(std::int32_t entity, std::span<const std::uint8_t> rgba, std::uint32_t size) {
    if (entity < 0 || size == 0 || rgba.size() < static_cast<std::size_t>(size) * size * 4) {
        return;
    }
    Screen screen;
    const std::span<const std::byte> mip = std::as_bytes(rgba.first(static_cast<std::size_t>(size) * size * 4));
    screen.texture = device_.create_texture({size, size, 1, rhi::Format::RGBA8_UNorm}, std::span(&mip, 1));
    const rhi::Texture* textures[] = {screen.texture.get(), screen.texture.get(), materials_.black_cube(),
                                      materials_.white(),   materials_.white(),   materials_.white()};
    screen.group = material_group(textures);
    screens_[entity] = std::move(screen);
}

std::optional<PropRenderer::ScreenRect> PropRenderer::screen_rect(std::int32_t entity,
                                                                  const std::array<float, 3>& viewer) const {
    for (const Instance& inst : instances_) {
        if (inst.entity != entity || !inst.model || inst.skin >= inst.model->skins.size()) {
            continue;
        }
        const Model& model = *inst.model;
        const glm::mat4 world = glm::make_mat4(inst.transform.data());
        std::vector<glm::vec3> points;
        glm::vec3 normal(0.0f);
        for (const Mesh& mesh : model.skins[inst.skin]) {
            if (!mesh.material->text_console) {
                continue;
            }
            for (std::uint32_t i = mesh.first_index; i + 2 < mesh.first_index + mesh.index_count; i += 3) {
                glm::vec3 p[3];
                for (int k = 0; k < 3; ++k) {
                    const formats::Vec3& v = model.positions[model.triangle_indices[i + static_cast<std::uint32_t>(k)]];
                    p[k] = glm::vec3(world * glm::vec4(v[0], v[1], v[2], 1.0f));
                    points.push_back(p[k]);
                }
                // The faces' own normals, each turned the way of the first.
                const glm::vec3 n = glm::cross(p[1] - p[0], p[2] - p[0]);
                normal += glm::dot(n, normal) < 0.0f ? -n : n;
            }
        }
        if (points.empty() || glm::length(normal) < 1e-6f) {
            continue;
        }
        normal = glm::normalize(normal);
        glm::vec3 lo(points[0]), hi(points[0]);
        for (const glm::vec3& q : points) {
            lo = glm::min(lo, q);
            hi = glm::max(hi, q);
        }
        const glm::vec3 centre = (lo + hi) * 0.5f;
        if (glm::dot(normal, glm::vec3(viewer[0], viewer[1], viewer[2]) - centre) < 0.0f) {
            normal = -normal;
        }
        // Up: the world's, laid in the screen's plane (a screen lying flat:
        // the model's forward).
        glm::vec3 up = glm::vec3(0, 0, 1) - normal * normal.z;
        if (glm::length(up) < 0.05f) {
            const glm::vec3 forward = glm::vec3(world * glm::vec4(1, 0, 0, 0));
            up = forward - normal * glm::dot(forward, normal);
        }
        up = glm::normalize(up);
        const glm::vec3 right = glm::cross(up, normal);
        float w0 = 0, w1 = 0, h0 = 0, h1 = 0;
        for (const glm::vec3& q : points) {
            const glm::vec3 d = q - centre;
            w0 = std::min(w0, glm::dot(d, right));
            w1 = std::max(w1, glm::dot(d, right));
            h0 = std::min(h0, glm::dot(d, up));
            h1 = std::max(h1, glm::dot(d, up));
        }
        ScreenRect rect;
        rect.centre = {centre.x, centre.y, centre.z};
        rect.normal = {normal.x, normal.y, normal.z};
        rect.up = {up.x, up.y, up.z};
        rect.width = w1 - w0;
        rect.height = h1 - h0;
        return rect;
    }
    return std::nullopt;
}

void PropRenderer::update_lighting(const std::array<float, LightStyles::kCount>& styles) {
    blocks_changed();
    for (Instance& inst : instances_) {
        if (inst.styled) {
            inst.styled->update(styles, inst.lighting);
        }
    }
}

void PropRenderer::draw_opaque(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                               const PropDrawSettings& settings) {
    const std::size_t rows = build_shader_data(settings);
    ++draws_;
    while (!retired_decals_.empty() && draws_ - retired_decals_.front().second > 64) {
        retired_decals_.pop_front();
    }
    // Placed once and bound again at each pipeline change: a copy per change
    // ran out of the frame's shader data in busy views (ch_temple_1).
    cmd.set_pipeline(*pipelines_[0][0]);
    const rhi::ShaderDataRef data = cmd.set_shader_data(shader_data_.data(), shader_data_.size() * sizeof(float));
    Bound bound;
    bound.pipeline = pipelines_[0][0].get();
    for (std::size_t i = 0; i < instances_.size(); ++i) {
        draw_instance(cmd, view_projection, settings, rows, i, false, bound, &data);
    }
}

void PropRenderer::collect_translucent(const formats::BspDrawOrder& order, const PropDrawSettings& settings,
                                       std::uint32_t source, std::vector<TranslucentItem>& out) const {
    for (std::size_t i = 0; i < instances_.size(); ++i) {
        const Instance& inst = instances_[i];
        const bool highlighted = inst.entity >= 0 && inst.entity == highlight_entity_ && highlight_alpha_ > 0;
        if (inst.hidden || inst.skybox != settings.skybox || inst.alpha <= 0.0f ||
            !(inst.has_translucent || !inst.decals.empty() || inst.alpha < 1.0f || highlighted) ||
            (settings.visibility && !settings.visibility->object(inst.leaves, inst.mins, inst.maxs))) {
            continue;
        }
        TranslucentItem item;
        item.slot = order.nearest_slot(inst.leaves);
        const float dx = inst.transform[12] - settings.eye[0], dy = inst.transform[13] - settings.eye[1],
                    dz = inst.transform[14] - settings.eye[2];
        item.distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        item.middle = {(inst.mins[0] + inst.maxs[0]) * 0.5f, (inst.mins[1] + inst.maxs[1]) * 0.5f,
                       (inst.mins[2] + inst.maxs[2]) * 0.5f};
        item.source = source;
        item.index = static_cast<std::uint32_t>(i);
        out.push_back(item);
    }
}

void PropRenderer::begin_translucent(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                                     const PropDrawSettings& settings) {
    pass_.view_projection = view_projection;
    pass_.settings = settings;
    pass_.rows = build_shader_data(settings);
    pass_.bound = {};
    cmd.set_pipeline(*pipelines_[1][0]);
    pass_.data = cmd.set_shader_data(shader_data_.data(), shader_data_.size() * sizeof(float));
}

void PropRenderer::draw_translucent_item(rhi::CommandList& cmd, std::uint32_t index, bool rebind) {
    if (index >= instances_.size()) {
        return;
    }
    if (rebind) {
        pass_.bound = {};
    }
    draw_instance(cmd, pass_.view_projection, pass_.settings, pass_.rows, index, true, pass_.bound, &pass_.data);
}

bool PropRenderer::refract_item(std::uint32_t index) const {
    if (index >= instances_.size() || !instances_[index].model) {
        return false;
    }
    const auto& meshes = instances_[index].model->skins[instances_[index].skin];
    return std::any_of(meshes.begin(), meshes.end(), [](const Mesh& m) { return m.material->refract; });
}

std::vector<ShadowReceiverProp> PropRenderer::shadow_receivers() const {
    // Each model's triangles once, shared by its props.
    std::unordered_map<const Model*, std::pair<std::shared_ptr<const std::vector<formats::Vec3>>,
                                               std::shared_ptr<const std::vector<std::uint32_t>>>>
        shared;
    std::vector<ShadowReceiverProp> out;
    for (const Instance& inst : instances_) {
        if (inst.entity != -1 || !inst.model || inst.skybox || inst.has_translucent ||
            inst.model->triangle_indices.empty()) {
            continue;
        }
        auto& triangles = shared[inst.model];
        if (!triangles.first) {
            triangles.first = std::make_shared<const std::vector<formats::Vec3>>(inst.model->positions);
            triangles.second = std::make_shared<const std::vector<std::uint32_t>>(inst.model->triangle_indices);
        }
        out.push_back({triangles.first, triangles.second, inst.transform, inst.mins, inst.maxs});
    }
    return out;
}

void PropRenderer::draw_shadow_casters(rhi::CommandList& cmd, std::span<const LampView> views,
                                       const formats::BspWorldLight& lamp, float reach, LampLayer layer,
                                       LampShadows& shadows, bool cutouts,
                                       const std::vector<MaterialParams>* params,
                                       std::span<const ActorBox> actors) const {
    const formats::Vec3& origin = lamp.origin;
    // A static prop and the lamp's place, for what is kept of the two.
    const auto pair_key = [&](const Instance& inst) {
        std::uint32_t bits[3];
        std::memcpy(bits, origin.data(), sizeof(bits));
        return (static_cast<std::uint64_t>(&inst - instances_.data()) << 40) ^
               (static_cast<std::uint64_t>(bits[0]) * 0x9E3779B97F4A7C15ull) ^
               (static_cast<std::uint64_t>(bits[1]) * 0xC2B2AE3D27D4EB4Full) ^ (static_cast<std::uint64_t>(bits[2]) << 7);
    };
    // Whether a prop whose box is near the lamp is the lamp's own
    // (lamps_own), by its surface: a post's vertices lie far apart, and its
    // lamp between them. (By its box, a tree beside a street lamp or a long
    // rail that passes one was a fixture and cast nothing.) A static prop's
    // answer is kept, by the prop and the lamp's place.
    const glm::vec3 along = lamp_along(lamp);
    const auto fixture = [&](const Instance& inst) {
        std::uint64_t key = 0;
        if (inst.entity < 0) {
            key = pair_key(inst);
            if (const auto it = fixture_cache_.find(key); it != fixture_cache_.end()) {
                return it->second;
            }
        }
        const auto& corners = inst.model->triangle_indices;
        bool own = corners.empty(); // Unknown: as its box says.
        if (!own) {
            glm::mat4 model = glm::make_mat4(inst.transform.data());
            if (inst.rigid_pose) {
                model = model * glm::make_mat4(inst.rigid_pose->data());
            }
            const glm::vec3 from = glm::vec3(glm::inverse(model) * glm::vec4(origin[0], origin[1], origin[2], 1.0f));
            const auto corner = [&](std::size_t k) {
                const formats::Vec3& p = inst.model->positions[corners[k]];
                return glm::vec3(p[0], p[1], p[2]);
            };
            float best = 1e30f;
            glm::vec3 nearest(0.0f);
            for (std::size_t k = 0; k + 2 < corners.size(); k += 3) {
                const glm::vec3 to = to_triangle(from, corner(k), corner(k + 1), corner(k + 2));
                if (const float d = glm::dot(to, to); d < best) {
                    best = d;
                    nearest = to;
                }
            }
            own = lamps_own(glm::mat3(model) * nearest, along);
        }
        if (inst.entity < 0) {
            fixture_cache_.emplace(key, own);
        }
        return own;
    };
    // Its box's distance from the lamp, squared; nothing if it never casts.
    const auto distance2 = [&](const Instance& inst) -> std::optional<float> {
        if (inst.hidden || inst.small || !inst.model || inst.skybox || inst.alpha < 0.5f || !inst.palette.empty() ||
            inst.skin >= inst.model->skins.size()) {
            return std::nullopt;
        }
        float d2 = 0.0f;
        for (std::size_t k = 0; k < 3; ++k) {
            const float d = std::max({inst.mins[k] - origin[k], 0.0f, origin[k] - inst.maxs[k]});
            d2 += d * d;
        }
        return d2;
    };
    // Whose shadow the lightmaps hold, found once a lamp and prop, on every
    // thread, as the lamp first casts.
    std::vector<std::pair<const Instance*, std::uint64_t>> unknown;
    for (const Instance& inst : instances_) {
        if (inst.static_prop >= 0) {
            if (const auto d2 = distance2(inst); d2 && *d2 <= reach * reach && !baked_cache_.contains(pair_key(inst))) {
                unknown.emplace_back(&inst, pair_key(inst));
            }
        }
    }
    if (!unknown.empty()) {
        std::vector<std::uint8_t> found(unknown.size());
        core::JobPool::shared().parallel_for(unknown.size(), [&](std::size_t i) {
            const Instance& inst = *unknown[i].first;
            std::vector<std::uint32_t> indices; // Of what casts.
            for (const Mesh& mesh : inst.model->skins[inst.skin]) {
                const RenderMaterial* m = mesh.material;
                if (m && !m->translucent && !m->self_illum && !m->unlit) {
                    const auto first = inst.model->triangle_indices.begin() + mesh.first_index;
                    indices.insert(indices.end(), first, first + mesh.index_count);
                }
            }
            const bool no_shadow =
                (bsp_.static_props[static_cast<std::size_t>(inst.static_prop)].flags & formats::kStaticPropNoShadow) != 0;
            found[i] = prop_shade(bsp_, lamp, reach, inst.model->positions, indices, inst.transform).baked(no_shadow);
        });
        for (std::size_t i = 0; i < unknown.size(); ++i) {
            baked_cache_.emplace(unknown[i].second, found[i] != 0);
        }
    }
    std::vector<const Instance*> cast;
    for (const Instance& inst : instances_) {
        const auto near = distance2(inst);
        if (!near) {
            continue;
        }
        const float d2 = *near;
        if (d2 > reach * reach || (d2 < kLampBeside * kLampBeside && fixture(inst))) {
            continue;
        }
        if (inst.rigid_pose && held_size(inst.model->half_extent) && touches_actor(inst.mins, inst.maxs, actors)) {
            ++shadows.drawn().held;
            continue;
        }
        if (inst.static_prop >= 0 && baked_cache_.at(pair_key(inst))) {
            if (layer == LampLayer::Unbaked) {
                continue;
            }
            ++shadows.drawn().baked;
        }
        ++shadows.drawn().props;
        cast.push_back(&inst);
    }
    std::vector<const Instance*> seen;
    for (const LampView& view : views) {
        seen.clear();
        std::copy_if(cast.begin(), cast.end(), std::back_inserter(seen),
                     [&](const Instance* inst) { return view.sees(origin, inst->mins, inst->maxs); });
        if (!seen.empty()) {
            shadows.begin_view(cmd, view);
            draw_casters(cmd, view.view_projection, seen, shadows, cutouts, params);
        }
    }
}

std::size_t PropRenderer::draw_flash_casters(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                                             const formats::Vec3& origin, float reach, std::size_t face,
                                             LampShadows& shadows, const std::vector<MaterialParams>* params) const {
    std::vector<const Instance*> cast;
    for (const Instance& inst : instances_) {
        if (inst.hidden || inst.small || !inst.model || inst.skybox || inst.alpha < 0.5f || !inst.palette.empty() ||
            inst.skin >= inst.model->skins.size()) {
            continue;
        }
        float d2 = 0.0f;
        for (std::size_t k = 0; k < 3; ++k) {
            const float d = std::max({inst.mins[k] - origin[k], 0.0f, origin[k] - inst.maxs[k]});
            d2 += d * d;
        }
        if (d2 <= reach * reach && flash_sees(face, origin, inst.mins, inst.maxs)) {
            cast.push_back(&inst);
        }
    }
    draw_casters(cmd, view_projection, cast, shadows, true, params);
    return cast.size();
}

void PropRenderer::draw_casters(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                                std::span<const Instance* const> cast, LampShadows& shadows, bool cutouts,
                                const std::vector<MaterialParams>* params) const {
    const glm::mat4 vp = glm::make_mat4(view_projection.data());
    const rhi::Buffer* bound = nullptr;
    // The alpha-tested meshes met on the way, drawn after the solid ones.
    struct CutOut {
        const Instance* inst;
        const Mesh* mesh;
        glm::mat4 mvp;
    };
    std::vector<CutOut> cut;
    for (const Instance* const caster : cast) {
        const Instance& inst = *caster;
        bool any = false;
        const auto placed = [&] {
            glm::mat4 model = glm::make_mat4(inst.transform.data());
            if (inst.rigid_pose) {
                model = model * glm::make_mat4(inst.rigid_pose->data());
            }
            return vp * model;
        };
        for (const Mesh& mesh : inst.model->skins[inst.skin]) {
            const RenderMaterial* m = mesh.material;
            if (!m || m->translucent || m->self_illum || m->unlit) {
                continue;
            }
            const auto range = mesh.range(inst.lod);
            if (range[1] == 0) {
                continue;
            }
            if (m->alpha_test && !m->base_opaque) {
                if (cutouts && m->base) {
                    cut.push_back({&inst, &mesh, placed()});
                }
                continue;
            }
            if (!any) {
                const glm::mat4 mvp = placed();
                cmd.push_constants(glm::value_ptr(mvp), sizeof(mvp));
                if (bound != inst.model->vertices.get()) {
                    cmd.set_vertex_buffer(*inst.model->vertices);
                    cmd.set_index_buffer(*inst.model->indices);
                    bound = inst.model->vertices.get();
                }
                any = true;
            }
            cmd.draw_indexed(range[1], range[0]);
        }
    }
    shadows.drawn().cut_meshes += static_cast<std::uint32_t>(cut.size());
    for (const CutOut& c : cut) {
        const RenderMaterial& m = *c.mesh->material;
        shadows.bind_cutout(cmd, LampShadows::Vertices::Prop, *m.base);
        LampShadows::Constants pc;
        std::memcpy(pc.mvp, glm::value_ptr(c.mvp), sizeof(pc.mvp));
        float alpha = 1.0f;
        if (params && m.params_index != 0 && m.params_index < params->size()) {
            const MaterialParams& p = (*params)[m.params_index];
            std::copy(p.transform_u.begin(), p.transform_u.end(), pc.transform_u);
            std::copy(p.transform_v.begin(), p.transform_v.end(), pc.transform_v);
            alpha = p.color[3];
        }
        pc.cover = LampShadows::cover(true, m.alpha_ref, alpha);
        cmd.push_constants(&pc, sizeof(pc));
        if (bound != c.inst->model->vertices.get()) {
            cmd.set_vertex_buffer(*c.inst->model->vertices);
            cmd.set_index_buffer(*c.inst->model->indices);
            bound = c.inst->model->vertices.get();
        }
        const auto range = c.mesh->range(c.inst->lod);
        cmd.draw_indexed(range[1], range[0]);
    }
}

std::vector<MovingShadowReceiver> PropRenderer::moving_shadow_receivers() const {
    std::vector<MovingShadowReceiver> out;
    for (const Instance& inst : instances_) {
        if (inst.entity < 0 || inst.hidden || inst.small || !inst.model || inst.skybox || inst.alpha < 1.0f ||
            !inst.palette.empty() || inst.skin >= inst.model->skins.size()) {
            continue;
        }
        MovingShadowReceiver r;
        for (const Mesh& mesh : inst.model->skins[inst.skin]) {
            const RenderMaterial* m = mesh.material;
            if (!m || m->translucent || m->alpha_test || m->self_illum || m->unlit) {
                continue;
            }
            const auto range = mesh.range(inst.lod);
            if (range[1] > 0) {
                r.ranges.push_back(range);
            }
        }
        if (r.ranges.empty()) {
            continue;
        }
        r.vertices = inst.model->vertices.get();
        r.indices = inst.model->indices.get();
        r.transform = inst.transform;
        if (inst.rigid_pose) {
            // Its bone's pose after its place, as it is drawn.
            const glm::mat4 m = glm::make_mat4(inst.transform.data()) * glm::make_mat4(inst.rigid_pose->data());
            std::memcpy(r.transform.data(), glm::value_ptr(m), sizeof(r.transform));
        }
        r.mins = inst.mins;
        r.maxs = inst.maxs;
        r.leaves = inst.leaves;
        out.push_back(std::move(r));
    }
    return out;
}

} // namespace openbl::render
