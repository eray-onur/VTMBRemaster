#include "openbl/render/world_renderer.hpp"

#include "openbl/render/lamp_shadows.hpp"

#include "half.hpp"
#include "openbl/core/jobs.hpp"
#include "openbl/formats/lightmap_ring.hpp"

#include "openbl_floor_gloss_ps.h"
#include "openbl_floor_gloss_vs.h"
#include "openbl_glass_ps.h"
#include "openbl_water_ps.h"
#include "openbl_water_vs.h"
#include "openbl_world_ps.h"
#include "openbl_world_vs.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <sstream>
#include <string>
#include <tuple>

namespace openbl::render {

namespace {

using formats::BspFace;
using formats::BspFile;

struct Vertex {
    float position[3];
    float uv[2];
    float lightmap_uv[2]; // Style 0's block; further styles follow at style_step intervals.
    float blend;
    std::uint8_t styles[4]; // Light styles of the face, its first four; 255 = unused.
    float style_step;       // U distance between consecutive style blocks in the atlas.
    float normal[3];        // Smoothed over the face's triangles (displacements curve).
    // Bump-lit faces: U distance from a style's flat lightmap to its first of
    // three directional ones (each style holds four blocks); 0 otherwise.
    float bump_step;
    // The texture's u and v axes in world space, made perpendicular to the
    // normal: the tangent frame of $bumpmap normals (docs/RENDERING.md).
    float tangent_s[3];
    float tangent_t[3];
    // The face's fifth to eighth styles (253 faces of the game's maps have
    // more than four); unused wherever a vertex is made without them.
    std::uint8_t more_styles[4] = {255, 255, 255, 255};
};
static_assert(sizeof(Vertex) == 84);
static_assert(sizeof(Vertex) == LampShadows::kWorldVertexSize); // The lamps' cut-out casters are drawn from these.

// Lightmap styles drawn per face: all eight a Bloodlines face stores, as the
// original sums them (engine.dll 0x200704d0, to the first unused of 8).
constexpr std::size_t kMaxFaceStyles = 8;
constexpr float kDecalFaceLift = 0.1f; // Units a brush face of a $decal material is lifted off its plane.
constexpr std::int32_t kSurfBumpLight = formats::surf_flags::BumpLight;

// Whether `point` is inside the world's solid: in a solid leaf, or in a
// solid brush of its leaf (a detail brush makes no leaf of its own).
bool in_solid(const BspFile& bsp, const formats::Vec3& point) {
    const std::size_t at = bsp.leaf_at(point);
    if (at >= bsp.leafs.size()) {
        return false;
    }
    const formats::BspLeaf& leaf = bsp.leafs[at];
    if (leaf.contents & formats::contents::Solid) {
        return true;
    }
    for (std::size_t i = 0; i < leaf.num_leaf_brushes; ++i) {
        const std::size_t listed = std::size_t{leaf.first_leaf_brush} + i;
        if (listed >= bsp.leaf_brushes.size()) {
            break;
        }
        const std::size_t brush = bsp.leaf_brushes[listed];
        if (brush < bsp.brushes.size() && (bsp.brushes[brush].contents & formats::contents::Solid) &&
            bsp.point_in_brush(brush, point)) {
            return true;
        }
    }
    return false;
}

struct PushConstants {
    float mvp[16];
    float alpha_ref;
    float light_scale;
    std::uint32_t flags;
    std::uint32_t params_index;
    float opacity; // Scales the output alpha (area portal windows); 1 otherwise.
    // A moved brush entity: the shader data element of its 3 transform rows (0: none).
    std::uint32_t transform_row;
    // A brush entity's rendercolor in place of the material's $color: its
    // three bytes, red lowest, with bit 24 set; 0: none.
    std::uint32_t entity_color;
    float pad;
};
static_assert(sizeof(PushConstants) == 96);

struct WaterPushConstants {
    float refract[4]; // Tint (encoded), amount.
    float reflect[4]; // Tint (encoded; the original's DX9 shader does not apply it), amount.
    float bump_u[4];  // dudv and normal map transform, u row; w: flags.
    float bump_v[4];  // v row.
    float cheap[4];   // Fog colour (encoded) of cheap water.
    float cheap_range[4]; // Cheap-water start and end distances.
};
static_assert(sizeof(WaterPushConstants) == 96);

constexpr std::uint32_t kWaterReflect = 1;
constexpr std::uint32_t kWaterRefract = 2;
constexpr std::uint32_t kWaterCheap = 4;
constexpr std::uint32_t kWaterForceCheap = 8;
constexpr std::uint32_t kWaterUnderside = 16;
constexpr std::uint32_t kWaterEnhanced = 32;
constexpr std::uint32_t kWaterShore = 64;
// OpenBL's sea (WaterPlane::enhanced): its material, how far past the map it
// reaches, and the world units one repeat of its waves spans.
constexpr const char* kSeaMaterial = "dev/dev_water2";
constexpr float kSeaMargin = 16384.0f;
constexpr float kSeaTile = 384.0f;

constexpr std::uint32_t kAlphaTest = 1;
constexpr std::uint32_t kBlendLayers = 2;
constexpr std::uint32_t kUnlit = 4;
constexpr std::uint32_t kSelfIllum = 8;
constexpr std::uint32_t kTranslucent = 16;
constexpr std::uint32_t kModulate = 32;
constexpr std::uint32_t kMultiplyLayers = 64;
constexpr std::uint32_t kAdditive = 128;
constexpr std::uint32_t kEnvmap = 256;
constexpr std::uint32_t kEnvmapMaskShift = 9; // 2 bits: RenderMaterial::EnvmapMask.
constexpr std::uint32_t kSmoothLight = 65536;  // The lightmap filtered by a cubic B-spline (OpenBL's).
constexpr std::uint32_t kLampCaster = 4096;    // Casts in the lamps' maps (casts_cutout), and takes no lamp shadow.
constexpr std::uint32_t kBump = 2048;         // A normal map lit by the directional lightmaps.
constexpr std::uint32_t kDetail = 8192;       // $detail.
constexpr std::uint32_t kOpacityOnly = 16384; // Alpha is the opacity alone (an opaque material fading).
// A broken func_breakable_surf's pieces (ShatteredGlass): lit by 0.7 of the
// lightmap and 0.3 of full light, times the crack texture (the detail) at
// the brush's texture coordinates (the vertices' tangent_s).
constexpr std::uint32_t kShattered = 32768;
// Realistic glass's share of the shader data (glass.hlsl): the view's
// projection, the depth's terms and the hits' count, then the hits.
constexpr std::size_t kGlassFloats = (5 + kMaxGlassHits * 2) * 4;
// Pieces of realistic glass left in a broken window (GlassCell; glass.hlsl):
// the vertices' blend is the distance from their side, their tangent_s.z how
// the side shows, their tangent_t the piece's lean.
constexpr std::uint32_t kPieces = 131072;
constexpr std::uint32_t kSolidDrawn = 262144; // A translucent face whose solid part the opaque pass has drawn (OpenBL's).
// OpenBL's surface detail: the smoother filter for textures drawn larger than
// themselves, a decal's (its edges crisp, its texture not repeated), and the
// texture's grain in the detail's place.
constexpr std::uint32_t kMagnify = 524288;
constexpr std::uint32_t kMagnifyDecal = 1048576;
constexpr std::uint32_t kGrain = 2097152;
// begin_translucent calls (several a frame) before broken glass's old buffers go.
constexpr std::uint64_t kGlassRetireAfter = 64;

// Source polygons are wound clockwise seen from the front, and stay clockwise
// in Vulkan framebuffer space with our Y-flipped projection (verified visually
// on ch_lotus_1: the opposite setting culls the walls facing the camera).
constexpr bool kFrontCounterClockwise = false;

using detail::to_half;

bool face_drawn(const BspFile& bsp, const BspFace& face) {
    using namespace formats::surf_flags;
    return (bsp.texinfos[face.texinfo].flags & (NoDraw | Sky | Sky2D | Trigger | Skip | Hint)) == 0 &&
           bsp.texinfos[face.texinfo].texdata >= 0;
}

bool face_has_lightmap(const BspFile& bsp, const BspFace& face) {
    return face.light_offset >= 0 && face.style_count() > 0 &&
           (bsp.texinfos[face.texinfo].flags & formats::surf_flags::NoLight) == 0;
}

std::size_t face_styles(const BspFace& face) {
    return std::min(face.style_count(), kMaxFaceStyles);
}

// A ring luxel's light in one style, from the face that holds it; `kind`: 0
// the flat lightmap, 1 to 3 the directions. Black in a style that face does
// not have (its light does not reach there); nothing for a direction it
// cannot give.
std::optional<std::array<float, 3>> ring_luxel(const BspFile& bsp, const formats::LightmapRingSource& r,
                                               std::uint8_t style, std::size_t kind) {
    const BspFace& face = bsp.faces[r.face];
    const bool bump = (bsp.texinfos[face.texinfo].flags & kSurfBumpLight) != 0;
    if (!face_has_lightmap(bsp, face) || (kind != 0 && !(bump && r.same_frame))) {
        return std::nullopt;
    }
    const std::size_t styles = face_styles(face);
    const auto slot = static_cast<std::size_t>(
        std::find(face.styles.begin(), face.styles.begin() + static_cast<std::ptrdiff_t>(styles), style) -
        face.styles.begin());
    std::array<float, 3> out{};
    if (slot == styles) {
        return out;
    }
    const auto w = static_cast<std::size_t>(face.lightmap_size[0] + 1);
    const auto h = static_cast<std::size_t>(face.lightmap_size[1] + 1);
    const std::byte* src = bsp.lighting.data() + face.light_offset + (slot * (bump ? 4 : 1) + kind) * w * h * 4;
    const auto x = std::min(static_cast<std::size_t>(r.s), w - 1), y = std::min(static_cast<std::size_t>(r.t), h - 1);
    const float fx = r.s - static_cast<float>(x), fy = r.t - static_cast<float>(y);
    for (std::size_t c = 0; c < 4; ++c) {
        const float weight = ((c & 1) ? fx : 1.0f - fx) * ((c >> 1) ? fy : 1.0f - fy);
        const auto rgb = formats::decode_rgbe(
            src + (std::min(y + (c >> 1), h - 1) * w + std::min(x + (c & 1), w - 1)) * 4);
        for (std::size_t k = 0; k < 3; ++k) {
            out[k] += rgb[k] * weight;
        }
    }
    return out;
}

// Per-vertex normals of a face mesh: its triangles' normals summed and
// normalised, turned to the face's front (so displacements curve smoothly).
std::vector<std::array<float, 3>> face_normals(const BspFile& bsp, std::size_t f, const formats::BspFaceMesh& mesh) {
    // Its front: the face's own plane faces out of its front; `side` tells only how it lies against its node's plane (docs/formats/maps.md).
    const formats::Vec3 front = bsp.planes[bsp.faces[f].plane].normal;
    std::vector<std::array<float, 3>> out(mesh.positions.size(), {0, 0, 0});
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const auto& a = mesh.positions[mesh.indices[i]];
        const auto& b = mesh.positions[mesh.indices[i + 1]];
        const auto& c = mesh.positions[mesh.indices[i + 2]];
        const float e1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        const float e2[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        const float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
        for (std::size_t k = 0; k < 3; ++k) {
            for (int j = 0; j < 3; ++j) {
                out[mesh.indices[i + k]][static_cast<std::size_t>(j)] += n[j];
            }
        }
    }
    for (auto& n : out) {
        const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (len < 1e-6f) {
            n = front;
            continue;
        }
        const float sign = (n[0] * front[0] + n[1] * front[1] + n[2] * front[2]) < 0.0f ? -1.0f : 1.0f;
        for (float& c : n) {
            c *= sign / len;
        }
    }
    return out;
}

// A texture axis (texinfo u or v, xyz) made perpendicular to `normal` and normalised.
void tangent_axis(const std::array<float, 4>& axis, const std::array<float, 3>& normal, float out[3]) {
    const float d = axis[0] * normal[0] + axis[1] * normal[1] + axis[2] * normal[2];
    float len = 0.0f;
    for (std::size_t k = 0; k < 3; ++k) {
        out[k] = axis[k] - normal[k] * d;
        len += out[k] * out[k];
    }
    len = std::sqrt(len);
    for (std::size_t k = 0; k < 3; ++k) {
        out[k] = len > 1e-6f ? out[k] / len : 0.0f;
    }
}

// A brush model instance: the world (model 0) or a brush entity at its origin.
struct ModelInstance {
    std::size_t model = 0;
    formats::Vec3 origin{};
    const formats::BspEntity* entity = nullptr;
};

std::string entity_value(const formats::BspEntity& e, const char* key) {
    const auto it = e.find(key);
    return it == e.end() ? std::string() : it->second;
}

formats::Vec3 entity_vec3(const formats::BspEntity& e, const char* key) {
    formats::Vec3 v{};
    std::istringstream(entity_value(e, key)) >> v[0] >> v[1] >> v[2];
    return v;
}

// Brush entities the engine never draws: triggers hide themselves (EF_NODRAW),
// and dust motes, particle volumes and inspection brushes only use their
// brushes as volumes. Their faces are mostly tool materials, but not all (760
// faces of trigger_hurt in the shipped maps have a plain texture). Nor
// those of a class the game has not (formats::game_class), never made.
bool entity_drawn(const formats::BspEntity& e) {
    const auto it = e.find("classname");
    if (it == e.end()) {
        return true;
    }
    const std::string& c = it->second;
    return !c.starts_with("trigger_") && c != "func_dustmotes" && c != "func_particle" &&
           c != "inspection_brush" && formats::game_class(c);
}

// Brush entities that move or go while the map runs, named or not (a door
// opened by use, a breakable that breaks): drawn by batches of their own,
// which take their transforms and their hiding.
bool moving_class(std::string_view cls) {
    static constexpr std::string_view kMoving[] = {"func_door", "func_movelinear", "func_rotating", "func_train",
                                                   "func_tracktrain", "func_breakable", "func_physbox",
                                                   "func_button", "func_rot_button", "func_plat", "func_pushable",
                                                   "func_keyframed", "func_water_analog", "momentary_"};
    return std::any_of(std::begin(kMoving), std::end(kMoving), [&](std::string_view m) { return cls.starts_with(m); });
}

// Whether a brush entity is drawn by batches of its own whatever its name:
// one that moves or goes, or that the map turns (formats::brush_turn).
bool own_place(const formats::BspEntity& e) {
    const std::string cls = entity_value(e, "classname");
    return moving_class(cls) || formats::brush_turn(cls, entity_value(e, "angles")).has_value();
}

std::vector<ModelInstance> model_instances(const BspFile& bsp) {
    std::vector<ModelInstance> out{{0, {}, nullptr}};
    for (const auto& e : bsp.entities) {
        auto model = e.find("model");
        if (model == e.end() || model->second.size() < 2 || model->second[0] != '*' || !entity_drawn(e)) {
            continue;
        }
        const std::size_t index = std::strtoul(model->second.c_str() + 1, nullptr, 10);
        if (index == 0 || index >= bsp.models.size()) {
            continue;
        }
        out.push_back({index, entity_vec3(e, "origin"), &e});
    }
    return out;
}

// Render-target size of a monitor picture (square).
constexpr std::uint32_t kMonitorResolution = 512;

} // namespace

// The decals made in play: each its vertices and indices, the buffers made
// again from them when they change, the old ones kept a while for the
// frames still drawing with them.
struct WorldRenderer::DynamicDecals {
    const BspFile* bsp = nullptr;
    std::vector<std::array<float, 2>> lightmap_offsets;
    std::vector<char> moving_entities; // Those with a place of their own (own_place; made on the first decal).
    std::function<void(Vertex&, std::size_t, const std::array<float, 2>&)> light;
    struct Decal {
        const RenderMaterial* material = nullptr;
        std::int32_t entity = -1; // On a moving brush entity's faces: drawn with it.
        bool combat = false;      // Combat Effects' (add_decal).
        // OpenBL's lasting blood (set_pool): its key (0: add_decal's), how
        // opaque it is drawn, and the cube map it reflects.
        std::uint64_t pool = 0;
        float opacity = 1.0f;
        const rhi::Texture* envmap = nullptr;
        std::vector<Vertex> vertices;
        std::vector<std::uint32_t> indices; // Into its own vertices.
    };
    // `decal`'s triangles and vertices from the pieces projected, those on
    // the faces it may lie on: the brush entity's (`entity`), else those that never move.
    void find_moving_entities(); // The first time.
    void fill(Decal& decal, const std::vector<formats::BspDecalPiece>& pieces, std::int32_t entity) const;
    std::deque<Decal> decals;
    bool dirty = false;
    std::unique_ptr<rhi::Buffer> vertices_buffer, indices_buffer;
    std::vector<Batch> batches; // One per material.
    struct Retired {
        std::unique_ptr<rhi::Buffer> vertices, indices;
        std::vector<Batch> batches;
        std::uint64_t at = 0;
    };
    std::deque<Retired> retired;
    std::uint64_t draws = 0;
};

// A func_breakable_surf: its brush's drawn faces, and once broken the
// pieces drawn in place of them (set_broken_glass), their buffers made on
// the next draw and the old ones kept a while for the frames still drawing
// with them.
struct WorldRenderer::BrokenGlass {
    std::int32_t entity = -1;
    formats::Vec3 origin{};
    struct Face {
        std::size_t face = 0;
        const RenderMaterial* crack = nullptr; // Its material's $crackmaterial.
    };
    std::vector<Face> faces;
    std::int32_t batch = -1; // The translucent batch of its brush, whose place in the order the pieces take.
    bool broken = false;
    const rhi::Texture* envmap = nullptr; // The cubemap nearest it ("env_cubemap").
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    struct Draw {
        std::uint32_t first_index = 0, index_count = 0;
        const RenderMaterial* piece = nullptr;
        const RenderMaterial* crack = nullptr;
        const RenderMaterial* whole = nullptr; // Realistic glass's pieces: the glass's own material.
    };
    std::vector<Draw> draws;
    bool dirty = false;
    std::unique_ptr<rhi::Buffer> vertices_buffer, indices_buffer;
    struct Retired {
        std::unique_ptr<rhi::Buffer> vertices, indices;
        std::uint64_t at = 0;
    };
    std::deque<Retired> retired;
};

WorldRenderer::WorldRenderer(rhi::Device& device, MaterialSystem& materials, const BspFile& bsp,
                             const std::vector<std::string>& shown)
    : device_(device), styles_(bsp), dynamic_(std::make_unique<DynamicDecals>()), materials_(&materials) {
    dynamic_->bsp = &bsp;
    std::vector<std::array<float, 2>>& lightmap_offsets = dynamic_->lightmap_offsets;
    build_lightmap_atlas(bsp, lightmap_offsets);
    const float inv_w = 1.0f / static_cast<float>(stats_.lightmap_width);
    const float inv_h = 1.0f / static_cast<float>(stats_.lightmap_height);

    // Group faces by material so each material is one draw.
    struct FaceRef {
        std::size_t face;
        formats::Vec3 origin;
    };
    // The 3D skybox: the sky_camera's BSP area (an area of its own in every
    // shipped map). Faces there are drawn only in the skybox pass.
    for (const auto& e : bsp.entities) {
        if (entity_value(e, "classname") == "sky_camera") {
            SkyCamera sky;
            sky.origin = entity_vec3(e, "origin");
            if (const std::string scale = entity_value(e, "scale"); !scale.empty() && std::atof(scale.c_str()) > 0) {
                sky.scale = static_cast<float>(std::atof(scale.c_str()));
            }
            sky.fog = Fog::from_entity(e);
            sky.area = bsp.leafs[bsp.leaf_at(sky.origin)].area;
            sky_camera_ = sky;
            break;
        }
    }
    std::vector<char> in_skybox(bsp.faces.size(), 0);
    if (sky_camera_) {
        for (const auto& leaf : bsp.leafs) {
            if (leaf.area != sky_camera_->area) {
                continue;
            }
            for (std::uint16_t i = 0; i < leaf.num_leaf_faces; ++i) {
                const std::size_t lf = std::size_t{leaf.first_leaf_face} + i;
                if (lf < bsp.leaf_faces.size() && bsp.leaf_faces[lf] < in_skybox.size()) {
                    in_skybox[bsp.leaf_faces[lf]] = 1;
                }
            }
        }
    }
    // Entities with StartHidden start invisible until a script shows them (the
    // haven TV until switched on, a monitor's "dead" screen until its camera
    // breaks), so they are not drawn. Monitors (func_monitor) show their
    // point_camera's view.
    std::map<std::string, const formats::BspEntity*> cameras;
    // func_areaportalwindow: the brush it fades (its "target"), by targetname.
    std::map<std::string, Batch::PortalFade> portal_windows;
    for (const auto& e : bsp.entities) {
        if (entity_value(e, "classname") == "point_camera") {
            cameras[entity_value(e, "targetname")] = &e;
        }
        if (entity_value(e, "classname") == "func_areaportalwindow" && !entity_value(e, "target").empty()) {
            Batch::PortalFade fade;
            fade.start = static_cast<float>(std::atof(entity_value(e, "FadeStartDist").c_str()));
            fade.end = static_cast<float>(std::atof(entity_value(e, "FadeDist").c_str()));
            fade.limit = static_cast<float>(std::atof(entity_value(e, "TranslucencyLimit").c_str()));
            portal_windows[entity_value(e, "target")] = fade;
        }
    }
    std::map<std::int64_t, Batch::PortalFade> fades_by_entity;
    // Key: material name, the monitor whose picture its faces show (-1: none),
    // whether the faces are in the 3D skybox, and for translucent materials
    // what places them in the drawing order: the BSP node they lie on, the
    // face itself (detail faces lie on no node; Source draws each in the
    // nearest leaf listing it), or their brush entity.
    enum Owner : int { kUnordered, kNode, kFace, kEntity };
    // Last: the map entity of a named brush entity (its faces batched on
    // their own so scripts can hide and show it), else -1.
    std::map<std::tuple<std::string, int, bool, int, std::int64_t, std::int64_t>, std::vector<FaceRef>> by_material;
    entity_hidden_.assign(bsp.entities.size(), 0);
    entity_looks_.assign(bsp.entities.size(), {});
    caster_entities_.resize(bsp.entities.size());
    std::transform(bsp.entities.begin(), bsp.entities.end(), caster_entities_.begin(), [](const formats::BspEntity& e) {
        return static_cast<std::uint8_t>(moving_class(entity_value(e, "classname")));
    });
    door_boxes_.assign(bsp.entities.size(), std::nullopt);
    for (std::size_t i = 0; i < bsp.entities.size(); ++i) {
        const formats::BspEntity& e = bsp.entities[i];
        const std::string model = entity_value(e, "model");
        if (!std::string_view(entity_value(e, "classname")).starts_with("func_door") || model.size() < 2 || model[0] != '*') {
            continue;
        }
        if (const std::size_t index = std::strtoul(model.c_str() + 1, nullptr, 10); index < bsp.models.size()) {
            const formats::Vec3 at = entity_vec3(e, "origin");
            formats::Vec3 lo = bsp.models[index].mins, hi = bsp.models[index].maxs;
            for (std::size_t k = 0; k < 3; ++k) {
                lo[k] += at[k];
                hi[k] += at[k];
            }
            door_boxes_[i] = {lo, hi};
        }
    }
    entity_transforms_.assign(bsp.entities.size(), std::nullopt);
    transform_rows_.assign(bsp.entities.size(), 0);
    const auto nodes_of_face = formats::face_nodes(bsp);
    std::int64_t entity_number = 0;
    // Water faces at one height (within 2 units) make up one water plane.
    // Each face's plane, and whether a brush entity carries it, for the
    // plane's clusters once the faces' are known.
    std::vector<std::tuple<std::size_t, std::size_t, bool>> water_faces;
    auto water_plane = [&](std::size_t f, const formats::Vec3& origin, bool skybox) {
        const auto mesh = formats::build_face_mesh(bsp, f);
        float z = 0;
        formats::Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
        for (const auto& p : mesh.positions) {
            z += p[2] + origin[2];
            for (int k = 0; k < 3; ++k) {
                lo[k] = std::min(lo[k], p[k] + origin[k]);
                hi[k] = std::max(hi[k], p[k] + origin[k]);
            }
        }
        z /= static_cast<float>(std::max<std::size_t>(mesh.positions.size(), 1));
        for (std::size_t i = 0; i < water_planes_.size(); ++i) {
            WaterPlane& plane = water_planes_[i];
            if (plane.skybox == skybox && std::abs(plane.z - z) <= 2.0f) {
                for (int k = 0; k < 3; ++k) {
                    plane.mins[k] = std::min(plane.mins[k], lo[k]);
                    plane.maxs[k] = std::max(plane.maxs[k], hi[k]);
                }
                plane.patches.push_back({lo[0], lo[1], hi[0], hi[1]});
                return i;
            }
        }
        WaterPlane plane;
        plane.z = z;
        plane.mins = lo;
        plane.maxs = hi;
        plane.patches = {{lo[0], lo[1], hi[0], hi[1]}};
        plane.skybox = skybox;
        water_planes_.push_back(plane);
        return water_planes_.size() - 1;
    };
    for (const ModelInstance& inst : model_instances(bsp)) {
        int monitor = -1;
        const std::int64_t entity_index = inst.entity ? inst.entity - bsp.entities.data() : -1;
        // A brush entity with a name can be hidden or moved, one with a
        // parent is carried by it (a door's room number, a func_illusionary
        // with no name of its own), and one of a moving class moves or goes
        // unnamed (the Ocean House boiler room's chain-link gate, opened by
        // use): each has batches of its own. Unnamed doors were drawn where
        // the map put them until 2026-12-10, though they swung.
        // And one with render keys can be left out by them (sim::has_render_keys).
        // or tinted.
        const auto keyed = [&](const char* key) { return std::atoi(entity_value(*inst.entity, key).c_str()) != 0; };
        const auto tinted = [&] {
            const std::string c = entity_value(*inst.entity, "rendercolor");
            return !c.empty() && c != "255 255 255";
        };
        const std::int64_t own_batches =
            inst.entity && (!entity_value(*inst.entity, "targetname").empty() ||
                            !entity_value(*inst.entity, "parentname").empty() ||
                            own_place(*inst.entity) || keyed("rendermode") || keyed("renderfx") ||
                            tinted())
                ? entity_index
                : -1;
        if (inst.entity && entity_value(*inst.entity, "StartHidden") == "1" &&
            std::find(shown.begin(), shown.end(), entity_value(*inst.entity, "targetname")) == shown.end()) {
            ++stats_.hidden_entities;
            if (own_batches < 0) {
                continue; // Unnamed: nothing can show it.
            }
            entity_hidden_[static_cast<std::size_t>(entity_index)] = 1;
        }
        if (inst.entity && entity_value(*inst.entity, "classname") == "func_monitor") {
            if (const auto cam = cameras.find(entity_value(*inst.entity, "target")); cam != cameras.end()) {
                const formats::BspEntity& c = *cam->second;
                MonitorView view;
                view.origin = entity_vec3(c, "origin");
                if (c.contains("look_dest")) {
                    view.look_at = entity_vec3(c, "look_dest");
                } else {
                    // Source angles: pitch (down positive), yaw.
                    const auto angles = entity_vec3(c, "angles");
                    const float p = angles[0] * 3.14159265f / 180.0f, y = angles[1] * 3.14159265f / 180.0f;
                    view.look_at = {view.origin[0] + std::cos(p) * std::cos(y), view.origin[1] + std::cos(p) * std::sin(y),
                                    view.origin[2] - std::sin(p)};
                }
                if (const std::string fov = entity_value(c, "FOV"); !fov.empty()) {
                    view.fov = static_cast<float>(std::atof(fov.c_str()));
                }
                view.target = device.create_render_target(kMonitorResolution, kMonitorResolution);
                monitor = static_cast<int>(monitors_.size());
                monitors_.push_back(std::move(view));
                ++stats_.monitors;
            }
        }
        const auto& model = bsp.models[inst.model];
        ++entity_number;
        const bool portal_window =
            inst.entity && portal_windows.contains(entity_value(*inst.entity, "targetname"));
        if (portal_window) {
            fades_by_entity[entity_number] = portal_windows[entity_value(*inst.entity, "targetname")];
        }
        // Brush entities belong to the skybox if their origin is in its area.
        const bool entity_in_skybox = inst.entity && sky_camera_ &&
                                      bsp.leafs[bsp.leaf_at(inst.origin)].area == sky_camera_->area;
        for (std::int32_t i = 0; i < model.num_faces; ++i) {
            const std::size_t f = static_cast<std::size_t>(model.first_face + i);
            if (!face_drawn(bsp, bsp.faces[f])) {
                ++stats_.skipped_faces;
                continue;
            }
            const auto texdata = static_cast<std::size_t>(bsp.texinfos[bsp.faces[f].texinfo].texdata);
            const std::string& name = bsp.texdatas[texdata].material;
            const RenderMaterial& mat = materials.material(name);
            const int screen = monitor >= 0 && mat.camera_feed ? monitor : -1;
            const bool skybox = inst.entity ? entity_in_skybox : in_skybox[f] != 0;
            stats_.skybox_faces += skybox;
            int owner = kUnordered;
            std::int64_t owner_id = 0;
            if (mat.water && !mat.skip) {
                // Only the upward-facing faces are water surfaces. From below
                // they are drawn with the $bottommaterial, so the undersides
                // some maps have as faces are left out, as are the sides.
                const auto& face = bsp.faces[f];
                const float up = bsp.planes[face.plane].normal[2]; // (Its front: its own plane's.)
                if (up < 0.9f) {
                    ++stats_.skipped_faces;
                    continue;
                }
                const std::size_t plane_index = water_plane(f, inst.origin, skybox);
                water_faces.emplace_back(plane_index, f, inst.entity != nullptr);
                WaterPlane& p = water_planes_[plane_index];
                // The first material decides the plane's water fog.
                p.fog_material = p.fog_material ? p.fog_material : &mat;
                // Each plane's faces are batches of their own: whether the
                // eye is under the surface goes by the batch's height
                // (draw_water). Until 2027-01-02 hw_warrens_1's water at
                // four heights was one batch, and was drawn as seen from
                // below by an eye above it.
                owner_id = static_cast<std::int64_t>(plane_index);
            }
            if ((mat.translucent || mat.modulate || portal_window) && !mat.water) {
                if (inst.entity) {
                    owner = kEntity;
                    owner_id = entity_number;
                } else if (nodes_of_face[f] >= 0) {
                    owner = kNode;
                    owner_id = nodes_of_face[f];
                } else {
                    owner = kFace;
                    owner_id = static_cast<std::int64_t>(f);
                }
            }
            by_material[{name, screen, skybox, owner, owner_id, own_batches}].push_back({f, inst.origin});
        }
    }

    std::map<std::size_t, std::vector<std::uint32_t>> leaves_of_face;
    for (const auto& [key, faces] : by_material) {
        if (std::get<3>(key) == kFace) {
            leaves_of_face[static_cast<std::size_t>(std::get<4>(key))];
        }
    }
    for (std::size_t l = 0; l < bsp.leafs.size() && !leaves_of_face.empty(); ++l) {
        const auto& leaf = bsp.leafs[l];
        for (std::uint16_t i = 0; i < leaf.num_leaf_faces; ++i) {
            const std::size_t lf = std::size_t{leaf.first_leaf_face} + i;
            if (lf < bsp.leaf_faces.size()) {
                if (auto it = leaves_of_face.find(bsp.leaf_faces[lf]); it != leaves_of_face.end()) {
                    it->second.push_back(static_cast<std::uint32_t>(l));
                }
            }
        }
    }

    // The clusters of the world leaves listing each face.
    std::vector<std::vector<std::int32_t>> face_clusters(bsp.faces.size());
    for (const auto& leaf : bsp.leafs) {
        for (std::uint16_t i = 0; i < leaf.num_leaf_faces; ++i) {
            const std::size_t lf = std::size_t{leaf.first_leaf_face} + i;
            if (lf < bsp.leaf_faces.size() && bsp.leaf_faces[lf] < face_clusters.size()) {
                auto& clusters = face_clusters[bsp.leaf_faces[lf]];
                if (std::find(clusters.begin(), clusters.end(), leaf.cluster) == clusters.end()) {
                    clusters.push_back(leaf.cluster);
                }
            }
        }
    }
    for (const auto& [plane_index, f, carried] : water_faces) {
        WaterPlane& plane = water_planes_[plane_index];
        plane.carried = plane.carried || carried;
        if (carried || face_clusters[f].empty()) {
            plane.everywhere = true;
            continue;
        }
        for (const std::int32_t c : face_clusters[f]) {
            if (std::find(plane.clusters.begin(), plane.clusters.end(), c) == plane.clusters.end()) {
                plane.clusters.push_back(c);
            }
        }
    }
    for (WaterPlane& plane : water_planes_) {
        std::sort(plane.clusters.begin(), plane.clusters.end());
    }

    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    // Lightmap coordinates and styles of a point on face `f`, from its
    // face-relative luxel position.
    auto light_vertex = [this, &bsp, &lightmap_offsets, inv_w, inv_h](Vertex& out, std::size_t f,
                                                                      const std::array<float, 2>& luxel) {
        const BspFace& face = bsp.faces[f];
        // (A face that is never drawn has no place in the atlas: build_lightmap_atlas.)
        const bool lit = face_has_lightmap(bsp, face) && lightmap_offsets[f][0] >= 0.0f;
        if (lit) {
            // Clamp to the face's luxels so bilinear filtering never reads a neighbour.
            const float s = std::clamp(luxel[0], 0.0f, static_cast<float>(face.lightmap_size[0]));
            const float t = std::clamp(luxel[1], 0.0f, static_cast<float>(face.lightmap_size[1]));
            out.lightmap_uv[0] = (lightmap_offsets[f][0] + s + 0.5f) * inv_w;
            out.lightmap_uv[1] = (lightmap_offsets[f][1] + t + 0.5f) * inv_h;
        } else {
            // No lightmap. A face that takes no light (SURF_NOLIGHT: water,
            // unlit materials) is drawn at full brightness. One that takes
            // light and was given no samples by the map's compiler (slivers
            // at window sills and wall feet, mostly) is black, as the
            // original's lightmap of it is cleared and nothing added
            // (docs/RENDERING.md#faces-without-a-lightmap).
            const bool takes_light = (bsp.texinfos[face.texinfo].flags & formats::surf_flags::NoLight) == 0 &&
                                     !bsp.lighting.empty();
            const std::array<float, 2>& luxel_at = takes_light ? black_luxel_ : white_luxel_;
            out.lightmap_uv[0] = luxel_at[0] * inv_w;
            out.lightmap_uv[1] = luxel_at[1] * inv_h;
        }
        for (std::size_t k = 0; k < 4; ++k) {
            out.styles[k] = 255;
            out.more_styles[k] = 255;
        }
        if (lit) {
            for (std::size_t k = 0; k < face_styles(face); ++k) {
                (k < 4 ? out.styles[k] : out.more_styles[k - 4]) = face.styles[k];
            }
            // Bump-lit faces store four lightmaps per style: flat, then the three directions.
            const float block = static_cast<float>(face.lightmap_size[0] + 3) * inv_w;
            const bool bump = (bsp.texinfos[face.texinfo].flags & kSurfBumpLight) != 0;
            out.style_step = bump ? 4.0f * block : block;
            out.bump_step = bump ? block : 0.0f;
        } else {
            out.styles[0] = 0; // The white luxel, at full brightness.
        }
    };
    dynamic_->light = light_vertex;
    for (const auto& [key, faces] : by_material) {
        const RenderMaterial& mat = materials.material(std::get<0>(key));
        stats_.missing_materials += mat.missing;
        if (mat.skip) {
            stats_.skipped_faces += faces.size();
            continue;
        }
        Batch batch;
        batch.material = &mat;
        batch.monitor = std::get<1>(key);
        batch.skybox = std::get<2>(key);
        const int owner = std::get<3>(key);
        batch.node = owner == kNode ? static_cast<std::int32_t>(std::get<4>(key)) : -1;
        batch.entity_index = static_cast<std::int32_t>(std::get<5>(key));
        batch.entity = owner == kEntity;
        batch.first_index = static_cast<std::uint32_t>(indices.size());
        const std::size_t first_vertex = vertices.size();
        // Each face's mesh and clusters: those of the leaves listing it, or
        // (brush entities, displacements) of the leaves its bounds touch.
        struct Prepared {
            const FaceRef* ref;
            formats::BspFaceMesh mesh;
            std::vector<std::int32_t> clusters;
            formats::Vec3 mins, maxs;
        };
        std::vector<Prepared> prepared;
        const bool opaque = !mat.water && !mat.translucent;
        for (const FaceRef& ref : faces) {
            if (!mat.water && !mat.unlit && !face_has_lightmap(bsp, bsp.faces[ref.face]) && !bsp.lighting.empty() &&
                (bsp.texinfos[bsp.faces[ref.face].texinfo].flags & formats::surf_flags::NoLight) == 0) {
                ++stats_.dark_faces;
            }
            Prepared p{&ref, formats::build_face_mesh(bsp, ref.face), {}, {1e30f, 1e30f, 1e30f}, {-1e30f, -1e30f, -1e30f}};
            for (const auto& v : p.mesh.positions) {
                for (int k = 0; k < 3; ++k) {
                    p.mins[k] = std::min(p.mins[k], v[k] + ref.origin[k]);
                    p.maxs[k] = std::max(p.maxs[k], v[k] + ref.origin[k]);
                }
            }
            if (opaque) {
                const bool moved = ref.origin[0] != 0 || ref.origin[1] != 0 || ref.origin[2] != 0;
                if (!moved) {
                    p.clusters = face_clusters[ref.face];
                }
                if (p.clusters.empty() && !p.mesh.positions.empty()) {
                    for (std::uint32_t l : formats::leaves_in_box(bsp, p.mins, p.maxs)) {
                        const std::int32_t c = bsp.leafs[l].cluster;
                        if (std::find(p.clusters.begin(), p.clusters.end(), c) == p.clusters.end()) {
                            p.clusters.push_back(c);
                        }
                    }
                }
                std::sort(p.clusters.begin(), p.clusters.end());
            }
            if (mat.water && !p.mesh.positions.empty()) {
                // The leaves on both sides of the surface, for draw_water.
                // Not those outside the visibility data (the pool's walls
                // and floor), which would count as always in sight.
                for (std::uint32_t l : formats::leaves_in_box(bsp, {p.mins[0], p.mins[1], p.mins[2] - 1.0f},
                                                              {p.maxs[0], p.maxs[1], p.maxs[2] + 1.0f})) {
                    if (bsp.leafs[l].cluster >= 0 && std::find(batch.leaves.begin(), batch.leaves.end(), l) == batch.leaves.end()) {
                        batch.leaves.push_back(l);
                    }
                }
            }
            prepared.push_back(std::move(p));
        }
        std::stable_sort(prepared.begin(), prepared.end(),
                         [](const Prepared& a, const Prepared& b) { return a.clusters < b.clusters; });
        // OpenBL's lamp shadows: how much of a cut-out material's faces lies
        // on something solid (Batch::resting), by what is kRestingDepth
        // behind each face's middle.
        constexpr float kRestingDepth = 3.0f;
        const bool cut_out = (mat.alpha_test || mat.translucent) && !mat.water && owner != kEntity;
        float area = 0.0f, area_resting = 0.0f;
        for (const Prepared& p : prepared) {
            const FaceRef& ref = *p.ref;
            const auto& mesh = p.mesh;
            if (opaque && (batch.runs.empty() || batch.runs.back().clusters != p.clusters)) {
                Batch::Run run;
                run.first_index = static_cast<std::uint32_t>(indices.size());
                run.clusters = p.clusters;
                run.mins = p.mins;
                run.maxs = p.maxs;
                batch.runs.push_back(std::move(run));
            }
            if (opaque) {
                Batch::Run& run = batch.runs.back();
                for (int k = 0; k < 3; ++k) {
                    run.mins[k] = std::min(run.mins[k], p.mins[k]);
                    run.maxs[k] = std::max(run.maxs[k], p.maxs[k]);
                }
            }
            const auto base = static_cast<std::uint32_t>(vertices.size());
            const auto normals = face_normals(bsp, ref.face, mesh);
            if (cut_out && !mesh.positions.empty()) {
                glm::vec3 middle(0.0f), normal(0.0f);
                for (std::size_t v = 0; v < mesh.positions.size(); ++v) {
                    middle += glm::vec3(mesh.positions[v][0], mesh.positions[v][1], mesh.positions[v][2]);
                    normal += glm::vec3(normals[v][0], normals[v][1], normals[v][2]);
                }
                middle = middle / static_cast<float>(mesh.positions.size()) +
                         glm::vec3(ref.origin[0], ref.origin[1], ref.origin[2]);
                float face_area = 0.0f;
                for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
                    const auto at = [&](std::size_t k) {
                        const auto& q = mesh.positions[mesh.indices[i + k]];
                        return glm::vec3(q[0], q[1], q[2]);
                    };
                    face_area += 0.5f * glm::length(glm::cross(at(1) - at(0), at(2) - at(0)));
                }
                area += face_area;
                if (glm::length(normal) > 1e-4f) {
                    const glm::vec3 behind = middle - glm::normalize(normal) * kRestingDepth;
                    if (in_solid(bsp, {behind.x, behind.y, behind.z})) {
                        area_resting += face_area;
                    }
                }
            }
            for (std::size_t v = 0; v < mesh.positions.size(); ++v) {
                Vertex out{};
                // A brush face of a $decal material lies in the plane of
                // what it is laid on: lifted off it, as the infodecals are
                // (Source offsets its depth instead), or the two would
                // fight for each pixel and the face come and go with the view.
                const float lift = mat.decal ? kDecalFaceLift : 0.0f;
                for (int k = 0; k < 3; ++k) {
                    out.position[k] = mesh.positions[v][k] + ref.origin[k] + normals[v][k] * lift;
                }
                out.uv[0] = mesh.uvs[v][0];
                out.uv[1] = mesh.uvs[v][1];
                light_vertex(out, ref.face, mesh.lightmap_uvs[v]);
                out.blend = mesh.alphas[v];
                std::copy(normals[v].begin(), normals[v].end(), out.normal);
                const auto& tex = bsp.texinfos[bsp.faces[ref.face].texinfo].texture_vecs;
                tangent_axis(tex[0], normals[v], out.tangent_s);
                tangent_axis(tex[1], normals[v], out.tangent_t);
                vertices.push_back(out);
            }
            for (std::uint32_t idx : mesh.indices) {
                indices.push_back(base + idx);
            }
            if (opaque) {
                batch.runs.back().index_count = static_cast<std::uint32_t>(indices.size()) - batch.runs.back().first_index;
            }
            ++stats_.faces;
        }
        batch.index_count = static_cast<std::uint32_t>(indices.size()) - batch.first_index;
        batch.resting = area > 0.0f && area_resting > 0.5f * area;
        stats_.triangles += batch.index_count / 3;
        std::array<float, 3> lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
        for (std::size_t v = first_vertex; v < vertices.size(); ++v) {
            for (std::size_t k = 0; k < 3; ++k) {
                lo[k] = std::min(lo[k], vertices[v].position[k]);
                hi[k] = std::max(hi[k], vertices[v].position[k]);
            }
        }
        for (std::size_t k = 0; k < 3; ++k) {
            batch.center[k] = (lo[k] + hi[k]) * 0.5f;
            batch.mins[k] = lo[k];
            batch.maxs[k] = hi[k];
        }
        if (owner == kFace) {
            const auto it = leaves_of_face.find(static_cast<std::size_t>(std::get<4>(key)));
            if (it != leaves_of_face.end()) {
                batch.leaves = it->second;
            }
        }
        // Translucent faces on nodes are culled by the leaves around them too.
        if ((owner == kEntity || owner == kFace || ((mat.translucent || mat.modulate) && !mat.water)) && batch.leaves.empty() &&
            !faces.empty()) {
            batch.leaves = formats::leaves_in_box(bsp, {lo[0], lo[1], lo[2]}, {hi[0], hi[1], hi[2]});
        }
        if (owner == kEntity) {
            if (const auto it = fades_by_entity.find(std::get<4>(key)); it != fades_by_entity.end()) {
                batch.portal_fade = it->second;
            }
        }
        (mat.water ? water_ : (mat.translucent || mat.modulate || batch.portal_fade) ? translucent_ : opaque_).push_back(std::move(batch));
    }

    // infodecals: the base texture's size times $decalscale, projected onto
    // nearby brush faces and lifted slightly off them to avoid z-fighting.
    // One laid on a brush entity with batches of its own (named, with a
    // parent, or own_place: a door) is drawn with it, so it moves with it as
    // Source's decals do on the brush model they hit. By the entity and not
    // by the face: two doors may share a model (the Smoke Shop's, which
    // Clan Quest Mod makes of another door's).
    constexpr float kDecalLift = 0.1f;
    std::vector<char> decal_entities(bsp.entities.size(), 0);
    for (const ModelInstance& inst : model_instances(bsp)) {
        if (inst.entity && (!entity_value(*inst.entity, "targetname").empty() ||
                            !entity_value(*inst.entity, "parentname").empty() || own_place(*inst.entity))) {
            decal_entities[static_cast<std::size_t>(inst.entity - bsp.entities.data())] = 1;
        }
    }
    struct Decal {
        const RenderMaterial* material;
        formats::Vec3 at;
        std::vector<formats::BspDecalPiece> pieces;
    };
    std::vector<Decal> decals;
    for (const auto& e : bsp.entities) {
        const auto cls = e.find("classname");
        const auto texture = e.find("texture");
        const auto origin = e.find("origin");
        if (cls == e.end() || cls->second != "infodecal" || texture == e.end() || origin == e.end()) {
            continue;
        }
        const RenderMaterial& mat = materials.material(texture->second);
        if (mat.missing || mat.skip) {
            ++stats_.unplaced_decals;
            continue;
        }
        formats::Vec3 at{};
        std::istringstream(origin->second) >> at[0] >> at[1] >> at[2];
        decals.push_back({&mat, at, {}});
    }
    // Projected on every thread: each decal is its own, the map only read.
    core::JobPool::shared().parallel_for(decals.size(), [&](std::size_t i) {
        Decal& d = decals[i];
        const auto& size = d.material->base->desc();
        d.pieces = formats::project_decal(bsp, d.at, static_cast<float>(size.width) * d.material->decal_scale,
                                          static_cast<float>(size.height) * d.material->decal_scale);
    });
    // In the order the map first uses each material, so that overlapping
    // posters lie the same way over each other every run.
    std::map<const RenderMaterial*, std::size_t> decal_order;
    std::map<std::tuple<std::size_t, bool, std::int32_t>, std::vector<formats::BspDecalPiece>> decal_pieces;
    std::vector<const RenderMaterial*> decal_materials;
    for (Decal& d : decals) {
        (d.pieces.empty() ? stats_.unplaced_decals : stats_.decals) += 1;
        const auto [order, first] = decal_order.try_emplace(d.material, decal_materials.size());
        if (first) {
            decal_materials.push_back(d.material);
        }
        const bool decal_in_skybox = sky_camera_ && bsp.leafs[bsp.leaf_at(d.at)].area == sky_camera_->area;
        for (formats::BspDecalPiece& piece : d.pieces) {
            const std::int32_t on =
                piece.entity >= 0 && decal_entities[static_cast<std::size_t>(piece.entity)] ? piece.entity : -1;
            decal_pieces[{order->second, decal_in_skybox, on}].push_back(std::move(piece));
        }
    }
    for (const auto& [key, pieces] : decal_pieces) {
        Batch batch;
        batch.material = decal_materials[std::get<0>(key)];
        batch.skybox = std::get<1>(key);
        batch.entity_index = std::get<2>(key);
        batch.entity = batch.entity_index >= 0;
        batch.decal = true;
        batch.first_index = static_cast<std::uint32_t>(indices.size());
        // Culled like opaque faces: grouped by the clusters of the faces they
        // lie on (displacements: of the leaves their bounds touch).
        struct Placed {
            const formats::BspDecalPiece* piece;
            std::vector<std::int32_t> clusters;
            formats::Vec3 mins, maxs;
        };
        std::vector<Placed> placed;
        for (const auto& piece : pieces) {
            Placed p{&piece, {}, {1e30f, 1e30f, 1e30f}, {-1e30f, -1e30f, -1e30f}};
            for (const auto& v : piece.positions) {
                for (int k = 0; k < 3; ++k) {
                    p.mins[k] = std::min(p.mins[k], v[k]);
                    p.maxs[k] = std::max(p.maxs[k], v[k]);
                }
            }
            if (piece.entity < 0 && piece.face < face_clusters.size()) {
                p.clusters = face_clusters[piece.face];
            }
            if (p.clusters.empty() && !piece.positions.empty()) {
                for (std::uint32_t l : formats::leaves_in_box(bsp, p.mins, p.maxs)) {
                    const std::int32_t c = bsp.leafs[l].cluster;
                    if (std::find(p.clusters.begin(), p.clusters.end(), c) == p.clusters.end()) {
                        p.clusters.push_back(c);
                    }
                }
            }
            std::sort(p.clusters.begin(), p.clusters.end());
            placed.push_back(std::move(p));
        }
        std::stable_sort(placed.begin(), placed.end(),
                         [](const Placed& a, const Placed& b) { return a.clusters < b.clusters; });
        for (const Placed& p : placed) {
            const auto& piece = *p.piece;
            if (batch.runs.empty() || batch.runs.back().clusters != p.clusters) {
                Batch::Run run;
                run.first_index = static_cast<std::uint32_t>(indices.size());
                run.clusters = p.clusters;
                run.mins = p.mins;
                run.maxs = p.maxs;
                batch.runs.push_back(std::move(run));
            }
            Batch::Run& run = batch.runs.back();
            for (int k = 0; k < 3; ++k) {
                run.mins[k] = std::min(run.mins[k], p.mins[k]);
                run.maxs[k] = std::max(run.maxs[k], p.maxs[k]);
            }
            const auto base = static_cast<std::uint32_t>(vertices.size());
            for (std::size_t v = 0; v < piece.positions.size(); ++v) {
                Vertex out{};
                for (std::size_t k = 0; k < 3; ++k) {
                    out.position[k] = piece.positions[v][k] + piece.normal[k] * kDecalLift;
                }
                out.uv[0] = piece.uvs[v][0];
                out.uv[1] = piece.uvs[v][1];
                light_vertex(out, piece.face, piece.lightmap_uvs[v]);
                std::copy(piece.normal.begin(), piece.normal.end(), out.normal);
                vertices.push_back(out);
            }
            // A convex polygon in the face's winding: a triangle fan.
            for (std::uint32_t k = 2; k < piece.positions.size(); ++k) {
                indices.insert(indices.end(), {base, base + k - 1, base + k});
            }
            run.index_count = static_cast<std::uint32_t>(indices.size()) - run.first_index;
        }
        batch.index_count = static_cast<std::uint32_t>(indices.size()) - batch.first_index;
        if (batch.index_count > 0) {
            decals_.push_back(std::move(batch));
        }
    }
    // OpenBL's sea (docs/RENDERING.md#enhanced-water): a map whose water
    // volume draws nothing (the Santa Monica pier's water/invisible_water:
    // nodraw, only fog for an eye in it) gets a surface at its height across
    // the whole map and well past it, drawn with dev/dev_water2 (the same
    // fog) when enhanced water is on. What the map draws stands in front of
    // it; it shows where only the sky did. Water drawn with a shader that is
    // none of water's is none of these: the Fu lab's electrified pool
    // (water/cheap_water, LightmappedGeneric) is a brush entity's, its
    // height the entity's own, and the sea at it ran through the lobby.
    {
        std::optional<float> sea;
        for (const formats::BspLeafWater& w : bsp.leaf_water) {
            if (w.texinfo < 0 || static_cast<std::size_t>(w.texinfo) >= bsp.texinfos.size()) {
                continue;
            }
            const std::int32_t td = bsp.texinfos[static_cast<std::size_t>(w.texinfo)].texdata;
            if (td < 0 || static_cast<std::size_t>(td) >= bsp.texdatas.size()) {
                continue;
            }
            const RenderMaterial& its = materials.material(bsp.texdatas[static_cast<std::size_t>(td)].material);
            if (!its.water && its.skip) {
                sea = sea ? std::max(*sea, w.surface_z) : w.surface_z;
            }
        }
        const RenderMaterial& sea_material = materials.material(kSeaMaterial);
        if (sea && sea_material.water && !bsp.models.empty()) {
            const auto& world = bsp.models[0];
            const float x0 = world.mins[0] - kSeaMargin, x1 = world.maxs[0] + kSeaMargin;
            const float y0 = world.mins[1] - kSeaMargin, y1 = world.maxs[1] + kSeaMargin;
            Batch batch;
            batch.material = &sea_material;
            batch.enhanced = true;
            batch.first_index = static_cast<std::uint32_t>(indices.size());
            const auto base = static_cast<std::uint32_t>(vertices.size());
            for (const auto& [x, y] : {std::pair{x0, y0}, std::pair{x1, y0}, std::pair{x1, y1}, std::pair{x0, y1}}) {
                Vertex v{};
                v.position[0] = x;
                v.position[1] = y;
                v.position[2] = *sea;
                v.uv[0] = x / kSeaTile;
                v.uv[1] = -y / kSeaTile;
                v.normal[2] = 1.0f;
                vertices.push_back(v);
            }
            indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
            batch.index_count = 6;
            batch.center = {(x0 + x1) * 0.5f, (y0 + y1) * 0.5f, *sea};
            batch.mins = {x0, y0, *sea};
            batch.maxs = {x1, y1, *sea};
            water_.push_back(std::move(batch));
            WaterPlane plane;
            plane.z = *sea;
            plane.mins = {x0, y0, *sea};
            plane.maxs = {x1, y1, *sea};
            plane.patches = {{x0, y0, x1, y1}};
            plane.fog_material = &sea_material;
            plane.everywhere = true;
            plane.enhanced = true;
            water_planes_.push_back(plane);
        }
    }
    stats_.batches = opaque_.size() + translucent_.size() + water_.size() + decals_.size();
    stats_.water_planes = water_planes_.size();

    if (!vertices.empty()) {
        vertices_ = device.create_buffer({vertices.size() * sizeof(Vertex), rhi::BufferUsage::Vertex},
                                         std::as_bytes(std::span(vertices)));
        indices_ = device.create_buffer({indices.size() * sizeof(std::uint32_t), rhi::BufferUsage::Index},
                                        std::as_bytes(std::span(indices)));
    }

    rhi::PipelineDesc pd;
    pd.alpha_to_coverage = true; // OpenBL's: alpha-tested edges smoothed under anti-aliasing.
    pd.vertex.spirv = openbl_world_vs;
    pd.pixel.spirv = openbl_world_ps;
    pd.vertex_stride = sizeof(Vertex);
    pd.attributes = {{0, rhi::Format::RGB32_Float, 0},
                     {1, rhi::Format::RG32_Float, 12},
                     {2, rhi::Format::RG32_Float, 20},
                     {3, rhi::Format::R32_Float, 28},
                     {4, rhi::Format::RGBA8_UInt, 32},
                     {5, rhi::Format::R32_Float, 36},
                     {6, rhi::Format::RGB32_Float, 40},
                     {7, rhi::Format::R32_Float, 52},
                     {8, rhi::Format::RGB32_Float, 56},
                     {9, rhi::Format::RGB32_Float, 68},
                     {10, rhi::Format::RGBA8_UInt, 80}};
    // Base, second base, lightmap, envmap (cube), envmap mask, bump map,
    // detail, then the lamp shadows' depth maps (OpenBL's).
    pd.texture_count = 7 + kLampShadowMaps;
    pd.push_constant_size = sizeof(PushConstants);
    pd.shader_data = true;
    pd.front_counter_clockwise = kFrontCounterClockwise;
    const rhi::BlendMode blends[] = {rhi::BlendMode::Opaque, rhi::BlendMode::Alpha, rhi::BlendMode::Additive};
    for (std::size_t b = 0; b < 3; ++b) {
        for (std::size_t c = 0; c < 2; ++c) {
            pd.blend = blends[b];
            pd.depth_write = b == 0;
            pd.cull = c == 0 ? rhi::CullMode::Back : rhi::CullMode::None;
            pipelines_[b][c] = device.create_pipeline(pd);
        }
    }

    // Realistic glass (OpenBL's): with the view behind it, sharp and blurred
    // twice, and its depth.
    pd.pixel.spirv = openbl_glass_ps;
    pd.pixel_entry = "ps_glass";
    pd.texture_count = 7 + kLampShadowMaps + 4;
    pd.blend = rhi::BlendMode::Premultiplied;
    pd.depth_write = false;
    for (std::size_t c = 0; c < 2; ++c) {
        pd.cull = c == 0 ? rhi::CullMode::Back : rhi::CullMode::None;
        pane_pipelines_[c] = device.create_pipeline(pd);
    }
    pd.pixel.spirv = openbl_world_ps;
    pd.pixel_entry = "ps_main";
    pd.texture_count = 7 + kLampShadowMaps;

    pd.cull = rhi::CullMode::Back;
    pd.depth_write = false;
    pd.blend = rhi::BlendMode::Alpha;
    decal_pipelines_[0] = device.create_pipeline(pd);
    pd.blend = rhi::BlendMode::Modulate;
    decal_pipelines_[1] = device.create_pipeline(pd);

    rhi::PipelineDesc wd;
    wd.vertex.spirv = openbl_water_vs;
    wd.pixel.spirv = openbl_water_ps;
    wd.vertex_stride = sizeof(Vertex);
    wd.attributes = {{0, rhi::Format::RGB32_Float, 0}, {1, rhi::Format::RG32_Float, 12}};
    wd.texture_count = 6; // dudv, normal map, reflection, refraction, envmap (cheap water), refraction depth.
    wd.push_constant_size = sizeof(WaterPushConstants);
    wd.shader_data = true;
    wd.cull = rhi::CullMode::None;
    // The refraction replaces what is behind the surface.
    wd.blend = rhi::BlendMode::Opaque;
    wd.depth_write = false;
    water_pipeline_ = device.create_pipeline(wd);
    const std::array<std::uint8_t, 4> black{0, 0, 0, 255};
    const std::span<const std::byte> black_mip = std::as_bytes(std::span(black));
    black_ = device.create_texture({1, 1, 1, rhi::Format::RGBA8_UNorm}, std::span(&black_mip, 1));
    black_cube_ = materials.black_cube();
    for (std::size_t i = 0; i < kLampShadowMaps; ++i) {
        lamp_shadow_maps_[i] =
            device.create_render_target(LampShadows::target_width(), LampShadows::target_height(i), 1, true);
    }

    // Materials without an environment map bind stand-ins (the shader skips them).
    auto envmap_or = [&](const RenderMaterial& m) { return m.envmap ? m.envmap : materials.black_cube(); };
    auto mask_or = [&](const RenderMaterial& m) { return m.envmap_mask ? m.envmap_mask : materials.white(); };
    auto bump_or = [&](const RenderMaterial& m) { return m.bumpmap ? m.bumpmap : materials.white(); };
    auto detail_or = [&](const RenderMaterial& m) { return m.detail ? m.detail : m.grain ? m.grain : materials.white(); };
    sampler_ = device.create_sampler({});
    for (auto* list : {&opaque_, &translucent_}) {
        for (Batch& batch : *list) {
            const RenderMaterial& m = *batch.material;
            const rhi::Texture* base =
                batch.monitor >= 0 ? &monitors_[static_cast<std::size_t>(batch.monitor)].target->texture() : m.base;
            const auto textures = with_lamp_maps({base, m.base2, lightmap_.get(), envmap_or(m), mask_or(m),
                                                  bump_or(m), detail_or(m)});
            batch.bind_group = device.create_bind_group(*pipelines_[0][0], *sampler_, textures);
            if (batch.monitor >= 0) {
                continue; // The picture is the render target, not texture frames.
            }
            for (const rhi::Texture* frame : m.base_frames) {
                const auto frame_textures =
                    with_lamp_maps({frame, (m.blend_layers || m.multiply_layers) ? m.base2 : frame, lightmap_.get(),
                                    envmap_or(m), mask_or(m), bump_or(m), detail_or(m)});
                batch.frame_bind_groups.push_back(device.create_bind_group(*pipelines_[0][0], *sampler_, frame_textures));
            }
        }
    }
    // Water painted on a brush entity lying on real water, over nearly all of
    // it (OpenBL's; docs/RENDERING.md#enhanced-water).
    for (Batch& batch : opaque_) {
        if (!batch.material->painted_water || batch.entity_index < 0 || batch.skybox || batch.maxs[2] - batch.mins[2] > 1.0f) {
            continue;
        }
        const float area = (batch.maxs[0] - batch.mins[0]) * (batch.maxs[1] - batch.mins[1]);
        batch.over_water = std::any_of(water_planes_.begin(), water_planes_.end(), [&](const WaterPlane& p) {
            const float x = std::min(batch.maxs[0], p.maxs[0]) - std::max(batch.mins[0], p.mins[0]);
            const float y = std::min(batch.maxs[1], p.maxs[1]) - std::max(batch.mins[1], p.mins[1]);
            return !p.skybox && !p.enhanced && std::abs(p.z - batch.center[2]) <= 2.0f && x > 0.0f && y > 0.0f &&
                   x * y >= 0.9f * area;
        });
    }
    // Floor reflections (OpenBL's): the environment-mapped opaque batches.
    for (std::size_t i = 0; i < opaque_.size(); ++i) {
        const Batch& batch = opaque_[i];
        const RenderMaterial& m = *batch.material;
        if (!m.envmap || batch.decal || batch.skybox || batch.monitor >= 0 || m.alpha_test || m.water || m.painted_water || m.glass ||
            m.unlit || m.params_index >= materials.params().size()) {
            continue;
        }
        const auto& tint = materials.params()[m.params_index].envmap_tint;
        const float bright = 0.299f * tint[0] + 0.587f * tint[1] + 0.114f * tint[2];
        if (bright > 0.02f) {
            gloss_batches_.push_back({i, bright, static_cast<std::uint32_t>(m.envmap_mask_mode)});
        }
    }
    if (!gloss_batches_.empty()) {
        rhi::PipelineDesc gd;
        gd.vertex.spirv = openbl_floor_gloss_vs;
        gd.pixel.spirv = openbl_floor_gloss_ps;
        gd.vertex_stride = sizeof(Vertex);
        gd.attributes = {{0, rhi::Format::RGB32_Float, 0}, {1, rhi::Format::RG32_Float, 12}, {2, rhi::Format::RGB32_Float, 40}};
        gd.texture_count = 3; // Base, envmap mask, the view's depth.
        gd.push_constant_size = 80;
        gd.cull = rhi::CullMode::Back;
        gd.front_counter_clockwise = kFrontCounterClockwise;
        gd.depth_test = false;
        gd.depth_write = false;
        gloss_pipeline_ = device.create_pipeline(gd);
    }
    create_water_targets(0, 0); // Bind groups with stand-ins until the program sizes the targets.
    rhi::SamplerDesc clamped;
    clamped.address = rhi::AddressMode::Clamp;
    decal_sampler_ = device.create_sampler(clamped);
    for (Batch& batch : decals_) {
        const auto textures = with_lamp_maps({batch.material->base, batch.material->base2, lightmap_.get(),
                                              envmap_or(*batch.material), mask_or(*batch.material),
                                              bump_or(*batch.material), detail_or(*batch.material)});
        batch.bind_group = device.create_bind_group(*decal_pipelines_[0], *decal_sampler_, textures);
    }

    // The map's breakable glass (func_breakable_surf): the drawn faces of
    // each one's brush, with their materials' $crackmaterial (a face whose
    // material names none takes the brush's first), and the translucent
    // batch whose place the pieces take once it breaks.
    for (const ModelInstance& inst : model_instances(bsp)) {
        if (!inst.entity || entity_value(*inst.entity, "classname") != "func_breakable_surf") {
            continue;
        }
        BrokenGlass glass;
        glass.entity = static_cast<std::int32_t>(inst.entity - bsp.entities.data());
        glass.origin = inst.origin;
        const auto& model = bsp.models[inst.model];
        const RenderMaterial* first_crack = nullptr;
        for (std::int32_t i = 0; i < model.num_faces; ++i) {
            const std::size_t f = static_cast<std::size_t>(model.first_face + i);
            if (!face_drawn(bsp, bsp.faces[f])) {
                continue;
            }
            const auto texdata = static_cast<std::size_t>(bsp.texinfos[bsp.faces[f].texinfo].texdata);
            const RenderMaterial& mat = materials.material(bsp.texdatas[texdata].material);
            if (mat.skip) {
                continue;
            }
            const RenderMaterial* crack = mat.crack_material.empty() ? nullptr : &materials.material(mat.crack_material);
            if (crack && (crack->missing || crack->skip)) {
                crack = nullptr;
            }
            first_crack = first_crack ? first_crack : crack;
            glass.faces.push_back({f, crack});
        }
        for (BrokenGlass::Face& face : glass.faces) {
            face.crack = face.crack ? face.crack : first_crack;
        }
        std::erase_if(glass.faces, [](const BrokenGlass::Face& face) { return face.crack == nullptr; });
        for (std::size_t b = 0; b < translucent_.size(); ++b) {
            if (translucent_[b].entity_index == glass.entity) {
                glass.batch = static_cast<std::int32_t>(b);
                break;
            }
        }
        glass_.push_back(std::move(glass));
    }
}

WorldRenderer::BrokenGlass* WorldRenderer::find_glass(std::int32_t entity) {
    for (BrokenGlass& g : glass_) {
        if (g.entity == entity) {
            return &g;
        }
    }
    return nullptr;
}

bool WorldRenderer::broken_glass(std::int32_t entity) const {
    return entity >= 0 && std::any_of(glass_.begin(), glass_.end(),
                                      [&](const BrokenGlass& g) { return g.entity == entity && g.broken; });
}

void WorldRenderer::set_broken_glass(std::int32_t entity, const std::vector<GlassPiece>& pieces) {
    BrokenGlass* glass = find_glass(entity);
    if (!glass) {
        return;
    }
    const BspFile& bsp = *dynamic_->bsp;
    glass->broken = true;
    glass->dirty = true;
    glass->vertices.clear();
    glass->indices.clear();
    glass->draws.clear();
    // The cubemap nearest its middle, for the cracked material's "env_cubemap".
    formats::Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (const GlassPiece& p : pieces) {
        for (const auto& c : p.corners) {
            for (std::size_t k = 0; k < 3; ++k) {
                lo[k] = std::min(lo[k], c[k]);
                hi[k] = std::max(hi[k], c[k]);
            }
        }
    }
    if (!pieces.empty()) {
        glass->envmap = materials_->nearest_cubemap({(lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f});
    }
    // The pieces over each face, grouped by their material: one draw each.
    std::vector<std::string> order;
    for (const GlassPiece& p : pieces) {
        if (std::find(order.begin(), order.end(), p.material) == order.end()) {
            order.push_back(p.material);
        }
    }
    for (const BrokenGlass::Face& face : glass->faces) {
        const BspFace& f = bsp.faces[face.face];
        const formats::BspTexInfo& ti = bsp.texinfos[f.texinfo];
        float width = 1.0f, height = 1.0f;
        if (ti.texdata >= 0 && static_cast<std::size_t>(ti.texdata) < bsp.texdatas.size()) {
            const auto& td = bsp.texdatas[static_cast<std::size_t>(ti.texdata)];
            width = td.width > 0 ? static_cast<float>(td.width) : 1.0f;
            height = td.height > 0 ? static_cast<float>(td.height) : 1.0f;
        }
        formats::Vec3 normal = bsp.planes[f.plane].normal;
        if (f.side != 0) {
            normal = {-normal[0], -normal[1], -normal[2]};
        }
        for (const std::string& name : order) {
            const RenderMaterial& piece_material = materials_->material(name);
            if (piece_material.missing || !piece_material.base) {
                continue;
            }
            BrokenGlass::Draw draw;
            draw.first_index = static_cast<std::uint32_t>(glass->indices.size());
            draw.piece = &piece_material;
            draw.crack = face.crack;
            for (const GlassPiece& p : pieces) {
                if (p.material != name) {
                    continue;
                }
                const auto base = static_cast<std::uint32_t>(glass->vertices.size());
                for (std::size_t c = 0; c < 4; ++c) {
                    Vertex v{};
                    const formats::Vec3& at = p.corners[c];
                    const formats::Vec3 local{at[0] - glass->origin[0], at[1] - glass->origin[1], at[2] - glass->origin[2]};
                    std::copy(at.begin(), at.end(), v.position);
                    v.uv[0] = p.uv[c][0];
                    v.uv[1] = p.uv[c][1];
                    // The face's lightmap at the corner, and its texture
                    // coordinates there, for the crack texture.
                    const auto& ls = ti.lightmap_vecs[0];
                    const auto& lt = ti.lightmap_vecs[1];
                    dynamic_->light(v, face.face,
                                    {local[0] * ls[0] + local[1] * ls[1] + local[2] * ls[2] + ls[3] -
                                         static_cast<float>(f.lightmap_mins[0]),
                                     local[0] * lt[0] + local[1] * lt[1] + local[2] * lt[2] + lt[3] -
                                         static_cast<float>(f.lightmap_mins[1])});
                    const auto& ts = ti.texture_vecs[0];
                    const auto& tt = ti.texture_vecs[1];
                    v.tangent_s[0] = (local[0] * ts[0] + local[1] * ts[1] + local[2] * ts[2] + ts[3]) / width;
                    v.tangent_s[1] = (local[0] * tt[0] + local[1] * tt[1] + local[2] * tt[2] + tt[3]) / height;
                    std::copy(normal.begin(), normal.end(), v.normal);
                    glass->vertices.push_back(v);
                }
                glass->indices.insert(glass->indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
            }
            draw.index_count = static_cast<std::uint32_t>(glass->indices.size()) - draw.first_index;
            if (draw.index_count > 0) {
                glass->draws.push_back(draw);
            }
        }
    }
}

void WorldRenderer::set_broken_glass(std::int32_t entity, const std::vector<GlassCell>& cells) {
    BrokenGlass* glass = find_glass(entity);
    if (!glass) {
        return;
    }
    const BspFile& bsp = *dynamic_->bsp;
    glass->broken = true;
    glass->dirty = true;
    glass->vertices.clear();
    glass->indices.clear();
    glass->draws.clear();
    if (glass->faces.empty() || cells.empty()) {
        return;
    }
    glass->envmap = materials_->nearest_cubemap(cells.front().corners.front());
    // (Over the first face: the glass's brush has one drawn.)
    const std::size_t face = glass->faces.front().face;
    const BspFace& f = bsp.faces[face];
    const formats::BspTexInfo& ti = bsp.texinfos[f.texinfo];
    if (ti.texdata < 0 || static_cast<std::size_t>(ti.texdata) >= bsp.texdatas.size()) {
        return;
    }
    const auto& td = bsp.texdatas[static_cast<std::size_t>(ti.texdata)];
    const float width = td.width > 0 ? static_cast<float>(td.width) : 1.0f;
    const float height = td.height > 0 ? static_cast<float>(td.height) : 1.0f;
    formats::Vec3 normal = bsp.planes[f.plane].normal;
    if (f.side != 0) {
        normal = {-normal[0], -normal[1], -normal[2]};
    }
    const auto vertex = [&](const formats::Vec3& at, const formats::Vec3& n, float inside, float side, const formats::Vec3& lean) {
        Vertex v{};
        const formats::Vec3 local{at[0] - glass->origin[0], at[1] - glass->origin[1], at[2] - glass->origin[2]};
        std::copy(at.begin(), at.end(), v.position);
        const auto along = [&](const auto& a) { return local[0] * a[0] + local[1] * a[1] + local[2] * a[2] + a[3]; };
        v.uv[0] = along(ti.texture_vecs[0]) / width;
        v.uv[1] = along(ti.texture_vecs[1]) / height;
        dynamic_->light(v, face, {along(ti.lightmap_vecs[0]) - static_cast<float>(f.lightmap_mins[0]),
                                  along(ti.lightmap_vecs[1]) - static_cast<float>(f.lightmap_mins[1])});
        v.blend = inside;
        std::copy(n.begin(), n.end(), v.normal);
        v.tangent_s[2] = side;
        std::copy(lean.begin(), lean.end(), v.tangent_t);
        glass->indices.push_back(static_cast<std::uint32_t>(glass->vertices.size()));
        glass->vertices.push_back(v);
    };
    constexpr float kHalf = 0.15f; // Half its thickness (game::GlassDebris::kThickness).
    for (const GlassCell& cell : cells) {
        const std::size_t n = cell.corners.size();
        formats::Vec3 middle{};
        for (const auto& c : cell.corners) {
            for (std::size_t k = 0; k < 3; ++k) {
                middle[k] += c[k] / static_cast<float>(n);
            }
        }
        for (std::size_t i = 0; i < n; ++i) {
            const formats::Vec3 &p = cell.corners[i], &q = cell.corners[(i + 1) % n];
            const formats::Vec3 e{q[0] - p[0], q[1] - p[1], q[2] - p[2]};
            const float l = std::max(std::sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]), 1e-4f);
            formats::Vec3 out{(e[1] * normal[2] - e[2] * normal[1]) / l, (e[2] * normal[0] - e[0] * normal[2]) / l,
                              (e[0] * normal[1] - e[1] * normal[0]) / l};
            float inside = out[0] * (p[0] - middle[0]) + out[1] * (p[1] - middle[1]) + out[2] * (p[2] - middle[2]);
            if (inside < 0.0f) {
                inside = -inside;
                out = {-out[0], -out[1], -out[2]};
            }
            const float side = i < cell.sides.size() ? cell.sides[i] : 0.0f;
            vertex(middle, normal, inside, side, cell.lean);
            vertex(p, normal, 0.0f, side, cell.lean);
            vertex(q, normal, 0.0f, side, cell.lean);
            if (side > 1.5f) {
                // Its cut edge, as thick as the glass.
                const auto off = [&](const formats::Vec3& at, float s) {
                    return formats::Vec3{at[0] + normal[0] * s, at[1] + normal[1] * s, at[2] + normal[2] * s};
                };
                const formats::Vec3 a = off(p, -kHalf), b = off(q, -kHalf), c = off(q, kHalf), d = off(p, kHalf);
                for (const formats::Vec3& at : {a, b, c, a, c, d}) {
                    vertex(at, out, 0.0f, 3.0f, {});
                }
            }
        }
    }
    BrokenGlass::Draw draw;
    draw.index_count = static_cast<std::uint32_t>(glass->indices.size());
    draw.whole = &materials_->material(td.material);
    glass->draws.push_back(draw);
}

void WorldRenderer::clear_broken_glass(std::int32_t entity) {
    if (BrokenGlass* glass = find_glass(entity)) {
        glass->broken = false;
        glass->dirty = true;
        glass->vertices.clear();
        glass->indices.clear();
        glass->draws.clear();
    }
}

void WorldRenderer::draw_broken_glass(rhi::CommandList& cmd, BrokenGlass& glass) {
    while (!glass.retired.empty() && translucent_passes_ - glass.retired.front().at > kGlassRetireAfter) {
        glass.retired.pop_front();
    }
    if (glass.dirty) {
        glass.dirty = false;
        if (glass.vertices_buffer) {
            glass.retired.push_back({std::move(glass.vertices_buffer), std::move(glass.indices_buffer), translucent_passes_});
        }
        if (!glass.vertices.empty()) {
            glass.vertices_buffer = device_.create_buffer(
                {glass.vertices.size() * sizeof(Vertex), rhi::BufferUsage::Vertex}, std::as_bytes(std::span(glass.vertices)));
            glass.indices_buffer = device_.create_buffer(
                {glass.indices.size() * sizeof(std::uint32_t), rhi::BufferUsage::Index}, std::as_bytes(std::span(glass.indices)));
        }
    }
    if (!glass.vertices_buffer || glass.draws.empty()) {
        return;
    }
    const WorldDrawSettings& settings = pass_.settings;
    MaterialSystem& ms = *materials_;
    const GlassView* view = settings.glass && settings.glass->scene ? settings.glass : nullptr;
    const rhi::Pipeline& pipeline = view ? *pane_pipelines_[1] : *pipelines_[1][1]; // Alpha-blended, both sides ($nocull).
    cmd.set_pipeline(pipeline);
    cmd.bind_shader_data(pass_.data);
    cmd.set_vertex_buffer(*glass.vertices_buffer);
    cmd.set_index_buffer(*glass.indices_buffer);
    for (const BrokenGlass::Draw& draw : glass.draws) {
        if (draw.whole) {
            // Realistic glass's: as its brush is, but for a view without
            // it (a monitor's), which shows the pieces plain.
            const RenderMaterial& m = *draw.whole;
            const rhi::Texture* envmap = m.envmap_nearest && glass.envmap ? glass.envmap : m.envmap;
            const std::array<const rhi::Texture*, 7> textures{m.base, m.base2, lightmap_.get(),
                                                              envmap ? envmap : ms.black_cube(),
                                                              m.envmap_mask ? m.envmap_mask : ms.white(), ms.white(),
                                                              m.detail ? m.detail : ms.white()};
            const std::array<const void*, 3> key{draw.whole, envmap, &glass};
            PushConstants pc{};
            std::memcpy(pc.mvp, pass_.view_projection.data(), sizeof(pc.mvp));
            pc.light_scale = settings.light_scale;
            pc.flags = kTranslucent | (view ? kPieces : 0u) | ((m.unlit || settings.fullbright) ? kUnlit : 0u) |
                       (settings.smooth_lightmaps ? kSmoothLight : 0u) |
                       (envmap && settings.envmaps
                            ? kEnvmap | (static_cast<std::uint32_t>(m.envmap_mask_mode) << kEnvmapMaskShift)
                            : 0u);
            pc.params_index = m.params_index < pass_.rows ? m.params_index : 0;
            pc.opacity = 1.0f;
            if (view) {
                cmd.set_bind_group(pane_group(*view, key, textures));
            } else {
                auto& made = glass_groups_[key];
                if (!made) {
                    made = device_.create_bind_group(pipeline, *sampler_, with_lamp_maps(textures));
                }
                cmd.set_bind_group(*made);
            }
            cmd.push_constants(&pc, sizeof(pc));
            cmd.draw_indexed(draw.index_count, draw.first_index);
            continue;
        }
        const RenderMaterial& crack = *draw.crack;
        const rhi::Texture* envmap = crack.envmap_nearest && glass.envmap ? glass.envmap : crack.envmap;
        const std::array<const void*, 3> key{draw.piece, draw.crack, envmap};
        // The piece's texture is the base and the envmap's mask (the
        // shader's t0 in both); the crack texture is the detail.
        const std::array<const rhi::Texture*, 7> textures{draw.piece->base, draw.piece->base, lightmap_.get(),
                                                          envmap ? envmap : ms.black_cube(), draw.piece->base, ms.white(),
                                                          crack.detail ? crack.detail : ms.white()};
        const rhi::BindGroup* group = nullptr;
        if (view) {
            group = &pane_group(*view, key, textures);
        } else {
            auto& made = glass_groups_[key];
            if (!made) {
                made = device_.create_bind_group(pipeline, *sampler_, with_lamp_maps(textures));
            }
            group = made.get();
        }
        PushConstants pc{};
        std::memcpy(pc.mvp, pass_.view_projection.data(), sizeof(pc.mvp));
        pc.light_scale = settings.light_scale;
        pc.flags = kTranslucent | kShattered | (settings.fullbright ? kUnlit : 0) |
                   (settings.smooth_lightmaps ? kSmoothLight : 0) |
                   (envmap && settings.envmaps
                        ? kEnvmap | (static_cast<std::uint32_t>(RenderMaterial::EnvmapMask::Texture) << kEnvmapMaskShift)
                        : 0);
        pc.params_index = crack.params_index < pass_.rows ? crack.params_index : 0;
        pc.opacity = 1.0f;
        cmd.set_bind_group(*group);
        cmd.push_constants(&pc, sizeof(pc));
        cmd.draw_indexed(draw.index_count, draw.first_index);
    }
    pass_.bound = nullptr; // The next item binds its own pipeline and the world's buffers again.
}

bool WorldRenderer::pane(const Batch& batch) {
    return batch.material->glass && !batch.portal_fade && batch.monitor < 0 && !batch.decal;
}

bool WorldRenderer::glass_item(std::uint32_t index) const {
    if (index >= translucent_.size()) {
        return false;
    }
    const Batch& batch = translucent_[index];
    return pane(batch) || (batch.entity_index >= 0 && broken_glass(batch.entity_index));
}

const RenderMaterial* WorldRenderer::surface_material(std::int32_t texinfo) const {
    const BspFile* bsp = dynamic_ ? dynamic_->bsp : nullptr;
    if (!bsp || !materials_ || texinfo < 0 || static_cast<std::size_t>(texinfo) >= bsp->texinfos.size()) {
        return nullptr;
    }
    const std::int32_t texdata = bsp->texinfos[static_cast<std::size_t>(texinfo)].texdata;
    return texdata >= 0 && static_cast<std::size_t>(texdata) < bsp->texdatas.size()
               ? &materials_->material(bsp->texdatas[static_cast<std::size_t>(texdata)].material)
               : nullptr;
}

bool WorldRenderer::glass_surface(std::int32_t texinfo) const {
    const RenderMaterial* m = surface_material(texinfo);
    return m && m->glass;
}

bool WorldRenderer::see_through_surface(std::int32_t texinfo) const {
    const RenderMaterial* m = surface_material(texinfo);
    return m && (m->glass || m->alpha_test || m->translucent || m->water);
}

formats::Vec3 WorldRenderer::map_point(std::int32_t entity, const formats::Vec3& at) const {
    if (entity < 0 || static_cast<std::size_t>(entity) >= entity_transforms_.size() ||
        !entity_transforms_[static_cast<std::size_t>(entity)]) {
        return at;
    }
    const auto& t = *entity_transforms_[static_cast<std::size_t>(entity)]; // A turn and a move: undone by its transpose.
    const formats::Vec3 d{at[0] - t[3], at[1] - t[7], at[2] - t[11]};
    return {t[0] * d[0] + t[4] * d[1] + t[8] * d[2], t[1] * d[0] + t[5] * d[1] + t[9] * d[2],
            t[2] * d[0] + t[6] * d[1] + t[10] * d[2]};
}

const rhi::BindGroup& WorldRenderer::pane_group(const GlassView& glass, const std::array<const void*, 3>& key,
                                                const std::array<const rhi::Texture*, 7>& textures) {
    if (pane_version_ != glass.version) {
        pane_groups_.clear();
        pane_version_ = glass.version;
    }
    auto& group = pane_groups_[key];
    if (!group) {
        const auto with_maps = with_lamp_maps(textures);
        std::array<const rhi::Texture*, 7 + kLampShadowMaps + 4> all{};
        std::copy(with_maps.begin(), with_maps.end(), all.begin());
        const std::array<const rhi::Texture*, 4> view{glass.scene, glass.soft, glass.softer, glass.depth};
        std::copy(view.begin(), view.end(), all.begin() + with_maps.size());
        group = device_.create_bind_group(*pane_pipelines_[0], *sampler_, all);
    }
    return *group;
}

WorldRenderer::~WorldRenderer() = default;

std::array<rhi::RenderTarget*, WorldRenderer::kLampShadowMaps> WorldRenderer::lamp_shadow_targets() {
    std::array<rhi::RenderTarget*, kLampShadowMaps> out{};
    for (std::size_t i = 0; i < kLampShadowMaps; ++i) {
        out[i] = lamp_shadow_maps_[i].get();
    }
    return out;
}

std::array<const rhi::Texture*, WorldRenderer::kLampShadowMaps> WorldRenderer::lamp_shadow_depths() const {
    std::array<const rhi::Texture*, kLampShadowMaps> out{};
    for (std::size_t i = 0; i < kLampShadowMaps; ++i) {
        const rhi::Texture* depth = lamp_shadow_maps_[i]->depth_texture();
        out[i] = depth ? depth : black_.get(); // A device without sampled depth: never read.
    }
    return out;
}

bool WorldRenderer::casts_cutout(const Batch& batch) {
    const RenderMaterial& m = *batch.material;
    // (metal/metalbarsa, alpha-tested bars, has glass's $surfaceprop.)
    return (m.alpha_test || (m.translucent && !m.glass && !m.glass_only)) && !batch.resting && !m.base_opaque && m.base &&
           !m.additive && !m.unlit &&
           !m.self_illum && !m.water && !m.painted_water && !m.decal && !m.skip && !m.camera_feed && !batch.decal &&
           !batch.skybox && batch.monitor < 0 && !batch.portal_fade && batch.pool == 0 && batch.index_count > 0;
}

bool WorldRenderer::casts_solid(const Batch& batch) const {
    const RenderMaterial& m = *batch.material;
    return batch.entity_index >= 0 && static_cast<std::size_t>(batch.entity_index) < caster_entities_.size() &&
           caster_entities_[static_cast<std::size_t>(batch.entity_index)] != 0 && batch.index_count > 0 && !batch.skybox &&
           !batch.decal && batch.monitor < 0 && !m.decal && !m.skip && !m.water && !m.painted_water && !m.translucent &&
           !m.alpha_test && !m.self_illum && !m.unlit;
}

void WorldRenderer::draw_shadow_casters(rhi::CommandList& cmd, std::span<const LampView> views,
                                        const formats::Vec3& origin, float reach, LampShadows& shadows,
                                        bool cutouts) const {
    const std::vector<MaterialParams>& params = materials_->params();
    const auto within = [&](const formats::Vec3& lo, const formats::Vec3& hi) {
        float d2 = 0.0f;
        for (std::size_t k = 0; k < 3; ++k) {
            const float d = std::max({lo[k] - origin[k], 0.0f, origin[k] - hi[k]});
            d2 += d * d;
        }
        return d2 <= reach * reach;
    };
    // What is in the lamp's reach, and then of that what each picture sees.
    struct Caster {
        const Batch* batch;
        bool solid;
        std::optional<std::pair<formats::Vec3, formats::Vec3>> moved;
        float share; // A door's, by how far it is open (door_share); else 1.
    };
    std::vector<Caster> casters;
    for (const std::vector<Batch>* batches : {&opaque_, &translucent_}) {
        for (const Batch& batch : *batches) {
            const bool solid = casts_solid(batch);
            if ((!solid && !(cutouts && casts_cutout(batch))) || hidden(batch) ||
                (batch.entity_index >= 0 && !glass_.empty() && broken_glass(batch.entity_index))) {
                continue;
            }
            const auto moved = moved_box(batch);
            float share = 1.0f;
            if (batch.entity_index >= 0) {
                const auto i = static_cast<std::size_t>(batch.entity_index);
                if (const auto& door = door_boxes_[i]) {
                    share = entity_transforms_[i] ? door_share(*entity_transforms_[i], (*door)[0], (*door)[1]) : 0.0f;
                }
            }
            if (share > 0.0f && (moved ? within(moved->first, moved->second) : within(batch.mins, batch.maxs))) {
                casters.push_back({&batch, solid, moved, share});
            }
        }
    }
    std::vector<std::array<std::uint32_t, 2>> ranges; // A batch's draws: first index, count.
    for (const LampView& view : views) {
        const auto seen = [&](const formats::Vec3& lo, const formats::Vec3& hi) {
            return within(lo, hi) && view.sees(origin, lo, hi);
        };
        bool begun = false;
        for (const Caster& caster : casters) {
            const Batch& batch = *caster.batch;
            // What of it is in the lamp's reach: its runs, or all of it
            // (a translucent batch has none; a moved brush is not where
            // its runs were found).
            const auto& moved = caster.moved;
            ranges.clear();
            if (moved || batch.runs.empty()) {
                if (moved ? seen(moved->first, moved->second) : seen(batch.mins, batch.maxs)) {
                    ranges.push_back({batch.first_index, batch.index_count});
                }
            } else {
                for (const Batch::Run& run : batch.runs) {
                    if (!seen(run.mins, run.maxs)) {
                        continue;
                    }
                    if (!ranges.empty() && ranges.back()[0] + ranges.back()[1] == run.first_index) {
                        ranges.back()[1] += run.index_count;
                    } else {
                        ranges.push_back({run.first_index, run.index_count});
                    }
                }
            }
            if (ranges.empty()) {
                continue;
            }
            ++(caster.solid ? shadows.drawn().doors : shadows.drawn().world_batches);
            if (!begun) {
                shadows.begin_view(cmd, view);
            }
            const RenderMaterial& m = *batch.material;
            const rhi::Texture* base = caster.solid            ? &shadows.no_holes()
                                       : m.base_frames.empty() ? m.base
                                                               : m.base_frames[m.base_frame % m.base_frames.size()];
            shadows.bind_cutout(cmd, LampShadows::Vertices::World, *base);
            if (!begun) {
                cmd.set_vertex_buffer(*vertices_);
                cmd.set_index_buffer(*indices_);
                begun = true;
            }
            LampShadows::Constants pc;
            std::memcpy(pc.mvp, view.view_projection.data(), sizeof(pc.mvp));
            std::copy(origin.begin(), origin.end(), pc.lamp);
            if (moved) {
                const std::array<float, 12>& t = *entity_transforms_[static_cast<std::size_t>(batch.entity_index)];
                const auto mvp = multiply(view.view_projection, transform_matrix(t));
                std::memcpy(pc.mvp, mvp.data(), sizeof(pc.mvp));
                // The lamp in the brush's own space: its transform is a turn and a move.
                for (std::size_t k = 0; k < 3; ++k) {
                    pc.lamp[k] = t[k] * (origin[0] - t[3]) + t[4 + k] * (origin[1] - t[7]) + t[8 + k] * (origin[2] - t[11]);
                }
            }
            float alpha = 1.0f;
            if (!caster.solid && m.params_index != 0 && m.params_index < params.size()) {
                const MaterialParams& p = params[m.params_index];
                std::copy(p.transform_u.begin(), p.transform_u.end(), pc.transform_u);
                std::copy(p.transform_v.begin(), p.transform_v.end(), pc.transform_v);
                alpha = p.color[3];
            }
            pc.cover = caster.share *
                       (caster.solid ? 1.0f : LampShadows::cover(m.alpha_test, m.alpha_ref, alpha * batch.opacity));
            pc.nearest = kCasterNear;
            pc.push = kCasterPush;
            pc.push_share = kCasterPushShare;
            cmd.push_constants(&pc, sizeof(pc));
            for (const auto& range : ranges) {
                cmd.draw_indexed(range[1], range[0]);
            }
        }
    }
}

std::size_t WorldRenderer::draw_flash_casters(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                                              const formats::Vec3& origin, float reach, std::size_t face,
                                              LampShadows& shadows) const {
    std::size_t drawn = 0;
    for (const Batch& batch : opaque_) {
        const RenderMaterial& m = *batch.material;
        if (batch.entity_index < 0 || batch.index_count == 0 || hidden(batch) || batch.skybox || batch.decal || m.decal ||
            m.skip || m.water || m.painted_water || m.translucent || m.alpha_test || batch.monitor >= 0 ||
            (!glass_.empty() && broken_glass(batch.entity_index))) {
            continue;
        }
        const auto moved = moved_box(batch);
        const bool all = moved || batch.runs.empty();
        const auto seen = [&](const formats::Vec3& lo, const formats::Vec3& hi) {
            float d2 = 0.0f;
            for (std::size_t k = 0; k < 3; ++k) {
                const float d = std::max({lo[k] - origin[k], 0.0f, origin[k] - hi[k]});
                d2 += d * d;
            }
            return d2 <= reach * reach && flash_sees(face, origin, lo, hi);
        };
        bool begun = false;
        const auto draw = [&](std::uint32_t count, std::uint32_t first) {
            if (!begun) {
                shadows.bind_solid(cmd, LampShadows::Vertices::World);
                cmd.set_vertex_buffer(*vertices_);
                cmd.set_index_buffer(*indices_);
                LampShadows::Constants pc;
                const auto mvp = moved ? multiply(view_projection, transform_matrix(*entity_transforms_[static_cast<std::size_t>(
                                                                       batch.entity_index)]))
                                       : view_projection;
                std::memcpy(pc.mvp, mvp.data(), sizeof(pc.mvp));
                cmd.push_constants(&pc, sizeof(pc));
                begun = true;
                ++drawn;
            }
            cmd.draw_indexed(count, first);
        };
        if (all) {
            if (moved ? seen(moved->first, moved->second) : seen(batch.mins, batch.maxs)) {
                draw(batch.index_count, batch.first_index);
            }
            continue;
        }
        for (const Batch::Run& run : batch.runs) {
            if (seen(run.mins, run.maxs)) {
                draw(run.index_count, run.first_index);
            }
        }
    }
    return drawn;
}

std::array<const rhi::Texture*, 7 + WorldRenderer::kLampShadowMaps>
WorldRenderer::with_lamp_maps(const std::array<const rhi::Texture*, 7>& textures) const {
    std::array<const rhi::Texture*, 7 + kLampShadowMaps> out{};
    std::copy(textures.begin(), textures.end(), out.begin());
    for (std::size_t i = 0; i < kLampShadowMaps; ++i) {
        const rhi::Texture* depth = lamp_shadow_maps_[i]->depth_texture();
        out[7 + i] = depth ? depth : black_.get(); // A device without sampled depth: never read.
    }
    return out;
}

namespace {
constexpr std::size_t kMaxDynamicDecals = 4096; // r_decals.
constexpr std::uint64_t kRetireAfter = 64;      // Opaque draws (several a frame) before old buffers go.
} // namespace

bool WorldRenderer::add_decal(const std::string& material, const formats::Vec3& origin, float reach,
                              const std::optional<formats::Vec3>& facing, std::int32_t entity, bool combat,
                              float scale) {
    DynamicDecals& d = *dynamic_;
    if (!d.bsp || !materials_ || !d.light) {
        return false;
    }
    const RenderMaterial& mat = materials_->material(material);
    if (mat.missing || mat.skip || !mat.base) {
        return false;
    }
    d.find_moving_entities();
    const BspFile& bsp = *d.bsp;
    // A moving brush entity struck: its faces, where they were in the map
    // (the point and the facing taken back by how far it has moved).
    const bool moving = entity >= 0 && static_cast<std::size_t>(entity) < d.moving_entities.size() &&
                        d.moving_entities[static_cast<std::size_t>(entity)] != 0;
    formats::Vec3 at = origin;
    std::optional<formats::Vec3> towards = facing;
    if (moving && static_cast<std::size_t>(entity) < entity_transforms_.size() &&
        entity_transforms_[static_cast<std::size_t>(entity)]) {
        const std::array<float, 12>& t = *entity_transforms_[static_cast<std::size_t>(entity)];
        const formats::Vec3 p{origin[0] - t[3], origin[1] - t[7], origin[2] - t[11]};
        for (int k = 0; k < 3; ++k) {
            at[k] = t[k] * p[0] + t[4 + k] * p[1] + t[8 + k] * p[2];
        }
        if (facing) {
            for (int k = 0; k < 3; ++k) {
                (*towards)[k] = t[k] * (*facing)[0] + t[4 + k] * (*facing)[1] + t[8 + k] * (*facing)[2];
            }
        }
    }
    const auto& size = mat.base->desc();
    const auto pieces = formats::project_decal(bsp, at, static_cast<float>(size.width) * mat.decal_scale * scale,
                                               static_cast<float>(size.height) * mat.decal_scale * scale, reach,
                                               towards ? &*towards : nullptr, moving ? entity : -1);
    DynamicDecals::Decal decal;
    decal.material = &mat;
    decal.entity = moving ? entity : -1;
    d.fill(decal, pieces, moving ? entity : -1);
    if (decal.indices.empty()) {
        return false;
    }
    if (combat && !combat_decals_) {
        return true;
    }
    decal.combat = combat;
    d.decals.push_back(std::move(decal));
    if (d.decals.size() > kMaxDynamicDecals) {
        d.decals.pop_front();
    }
    d.dirty = true;
    return true;
}

void WorldRenderer::DynamicDecals::find_moving_entities() {
    if (!moving_entities.empty()) {
        return;
    }
    moving_entities.assign(std::max<std::size_t>(bsp->entities.size(), 1), 0);
    for (std::size_t i = 0; i < bsp->entities.size(); ++i) {
        const formats::BspEntity& e = bsp->entities[i];
        moving_entities[i] = entity_value(e, "model").starts_with("*") && own_place(e);
    }
}

void WorldRenderer::DynamicDecals::fill(Decal& decal, const std::vector<formats::BspDecalPiece>& pieces,
                                         std::int32_t entity) const {
    const DynamicDecals& d = *this;
    constexpr float kLift = 0.1f; // As the infodecals.
    for (const auto& piece : pieces) {
        if (entity >= 0 ? piece.entity != entity
                        : piece.entity >= 0 && d.moving_entities[static_cast<std::size_t>(piece.entity)] != 0) {
            continue;
        }
        const auto base = static_cast<std::uint32_t>(decal.vertices.size());
        for (std::size_t v = 0; v < piece.positions.size(); ++v) {
            Vertex out{};
            for (std::size_t k = 0; k < 3; ++k) {
                out.position[k] = piece.positions[v][k] + piece.normal[k] * kLift;
            }
            out.uv[0] = piece.uvs[v][0];
            out.uv[1] = piece.uvs[v][1];
            d.light(out, piece.face, piece.lightmap_uvs[v]);
            std::copy(piece.normal.begin(), piece.normal.end(), out.normal);
            decal.vertices.push_back(out);
        }
        for (std::uint32_t k = 2; k < piece.positions.size(); ++k) {
            decal.indices.insert(decal.indices.end(), {base, base + k - 1, base + k});
        }
    }
}

bool WorldRenderer::set_pool(std::uint64_t key, const RenderMaterial& material, const formats::Vec3& origin,
                             float size, float opacity, const rhi::Texture* envmap) {
    DynamicDecals& d = *dynamic_;
    if (key == 0 || !d.bsp || !d.light || material.missing || !material.base) {
        return false;
    }
    d.find_moving_entities();
    const auto old = std::find_if(d.decals.begin(), d.decals.end(), [&](const auto& x) { return x.pool == key; });
    if (!combat_decals_) {
        if (old != d.decals.end()) {
            d.decals.erase(old);
            d.dirty = true;
        }
        return true; // A combat decal: none while Combat Effects are off.
    }
    constexpr float kReach = 6.0f; // Over the seams and small steps of the floor it lies on.
    const formats::Vec3 up{0.0f, 0.0f, 1.0f};
    const auto pieces = formats::project_decal(*d.bsp, origin, size, size, kReach, &up);
    DynamicDecals::Decal decal;
    decal.material = &material;
    decal.combat = true;
    decal.pool = key;
    decal.opacity = std::clamp(opacity, 0.0f, 1.0f);
    decal.envmap = envmap;
    d.fill(decal, pieces, -1);
    if (decal.indices.empty()) {
        return false;
    }
    if (old != d.decals.end()) {
        *old = std::move(decal);
    } else {
        d.decals.push_back(std::move(decal));
        if (d.decals.size() > kMaxDynamicDecals) {
            d.decals.pop_front();
        }
    }
    d.dirty = true;
    return true;
}

void WorldRenderer::set_pool_opacity(std::uint64_t key, float opacity) {
    DynamicDecals& d = *dynamic_;
    opacity = std::clamp(opacity, 0.0f, 1.0f);
    for (auto& decal : d.decals) {
        if (decal.pool == key) {
            decal.opacity = opacity;
        }
    }
    for (Batch& b : d.batches) {
        if (b.pool == key) {
            b.opacity = opacity; // Drawn so from now, without the buffers made again.
        }
    }
}

void WorldRenderer::remove_pool(std::uint64_t key) {
    auto& decals = dynamic_->decals;
    const auto kept = std::remove_if(decals.begin(), decals.end(), [&](const auto& d) { return d.pool == key; });
    if (kept != decals.end()) {
        decals.erase(kept, decals.end());
        dynamic_->dirty = true;
    }
}

std::size_t WorldRenderer::decal_count() const {
    return dynamic_->decals.size();
}

void WorldRenderer::set_combat_decals(bool on) {
    combat_decals_ = on;
    if (on) {
        return;
    }
    auto& decals = dynamic_->decals;
    const auto kept = std::remove_if(decals.begin(), decals.end(), [](const auto& d) { return d.combat; });
    if (kept != decals.end()) {
        decals.erase(kept, decals.end());
        dynamic_->dirty = true;
    }
}

void WorldRenderer::draw_dynamic_decals(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                                        const WorldDrawSettings& settings, std::size_t rows, rhi::ShaderDataRef data) {
    DynamicDecals& d = *dynamic_;
    ++d.draws;
    while (!d.retired.empty() && d.draws - d.retired.front().at > kRetireAfter) {
        d.retired.pop_front();
    }
    if (d.dirty) {
        d.dirty = false;
        if (d.vertices_buffer) {
            d.retired.push_back({std::move(d.vertices_buffer), std::move(d.indices_buffer), std::move(d.batches), d.draws});
        }
        d.batches.clear();
        std::vector<Vertex> vertices;
        std::vector<std::uint32_t> indices;
        // Grouped by material (and the brush entity they ride on), each its
        // own draw, in the order first made.
        // Each pool its own draw (set_pool), faded by itself.
        std::vector<std::tuple<const RenderMaterial*, std::int32_t, std::uint64_t>> order;
        for (const auto& decal : d.decals) {
            const std::tuple key{decal.material, decal.entity, decal.pool};
            if (std::find(order.begin(), order.end(), key) == order.end()) {
                order.push_back(key);
            }
        }
        for (const auto& [m, entity, pool] : order) {
            Batch batch;
            batch.material = m;
            batch.decal = true;
            batch.entity_index = entity;
            batch.pool = pool;
            batch.first_index = static_cast<std::uint32_t>(indices.size());
            const rhi::Texture* pool_envmap = nullptr;
            for (const auto& decal : d.decals) {
                if (decal.material != m || decal.entity != entity || decal.pool != pool) {
                    continue;
                }
                batch.opacity = decal.opacity;
                pool_envmap = decal.envmap;
                const auto base = static_cast<std::uint32_t>(vertices.size());
                vertices.insert(vertices.end(), decal.vertices.begin(), decal.vertices.end());
                for (const std::uint32_t i : decal.indices) {
                    indices.push_back(base + i);
                }
            }
            batch.index_count = static_cast<std::uint32_t>(indices.size()) - batch.first_index;
            MaterialSystem& ms = *materials_;
            const auto textures = with_lamp_maps({m->base, m->base2, lightmap_.get(),
                                                  pool_envmap ? pool_envmap : m->envmap ? m->envmap : ms.black_cube(),
                                                  m->envmap_mask ? m->envmap_mask : ms.white(),
                                                  m->bumpmap ? m->bumpmap : ms.white(),
                                                  m->detail ? m->detail : ms.white()});
            batch.bind_group = device_.create_bind_group(*decal_pipelines_[0], *decal_sampler_, textures);
            d.batches.push_back(std::move(batch));
        }
        if (!vertices.empty()) {
            d.vertices_buffer = device_.create_buffer({vertices.size() * sizeof(Vertex), rhi::BufferUsage::Vertex},
                                                      std::as_bytes(std::span(vertices)));
            d.indices_buffer = device_.create_buffer({indices.size() * sizeof(std::uint32_t), rhi::BufferUsage::Index},
                                                     std::as_bytes(std::span(indices)));
        }
    }
    if (!d.vertices_buffer || d.batches.empty() || settings.skybox) {
        return;
    }
    cmd.set_vertex_buffer(*d.vertices_buffer);
    cmd.set_index_buffer(*d.indices_buffer);
    draw_batches(cmd, d.batches, view_projection, settings, rows, data);
    cmd.set_vertex_buffer(*vertices_);
    cmd.set_index_buffer(*indices_);
}

void WorldRenderer::create_water_targets(std::uint32_t width, std::uint32_t height) {
    const bool built = water_.empty() || water_.front().bind_group;
    if (built && water_target_size_ == std::array<std::uint32_t, 2>{width, height}) {
        return;
    }
    if (built) {
        device_.wait_idle(); // The old targets and bind groups may still be in use.
    }
    water_target_size_ = {width, height};
    const bool targets = width > 0 && height > 0 &&
                         std::any_of(water_planes_.begin(), water_planes_.end(), [](const WaterPlane& p) { return !p.skybox; });
    water_reflection_ = targets ? device_.create_render_target(width, height) : nullptr;
    // With its depth: enhanced water's shores (docs/RENDERING.md#enhanced-water).
    water_refraction_ = targets ? device_.create_render_target(width, height, 1, true) : nullptr;
    for (Batch& batch : water_) {
        // Water in the 3D skybox is not drawn into the targets' view, so it does not sample them.
        const bool sampled = water_reflection_ && !batch.skybox;
        const rhi::Texture* reflection = sampled ? &water_reflection_->texture() : black_.get();
        const rhi::Texture* refraction = sampled ? &water_refraction_->texture() : black_.get();
        const rhi::Texture* refraction_depth =
            sampled && water_refraction_->depth_texture() ? water_refraction_->depth_texture() : black_.get();
        // The material's bind group and one per frame (the dudv and normal maps
        // step through their frames together).
        auto groups = [&](const RenderMaterial& m, std::unique_ptr<rhi::BindGroup>& first,
                          std::vector<std::unique_ptr<rhi::BindGroup>>& frames) {
            const rhi::Texture* envmap = m.envmap ? m.envmap : black_cube_;
            auto group = [&](const rhi::Texture* dudv, const rhi::Texture* normal) {
                const rhi::Texture* textures[] = {dudv, normal, reflection, refraction, envmap, refraction_depth};
                return device_.create_bind_group(*water_pipeline_, *sampler_, textures);
            };
            first = group(m.dudv, m.normal_map);
            frames.clear();
            const std::size_t count = std::max(m.dudv_frames.size(), m.normal_frames.size());
            for (std::size_t f = 0; f < count; ++f) {
                frames.push_back(group(f < m.dudv_frames.size() ? m.dudv_frames[f] : m.dudv,
                                       f < m.normal_frames.size() ? m.normal_frames[f] : m.normal_map));
            }
        };
        groups(*batch.material, batch.bind_group, batch.frame_bind_groups);
        if (batch.material->bottom) {
            groups(*batch.material->bottom, batch.bottom_bind_group, batch.bottom_frame_bind_groups);
        }
    }
}

const rhi::BindGroup& WorldRenderer::Batch::current_bind_group() const {
    if (!frame_bind_groups.empty()) {
        const std::uint32_t frame = material->water ? material->normal_frame : material->base_frame;
        return *frame_bind_groups[frame % frame_bind_groups.size()];
    }
    return *bind_group;
}

void WorldRenderer::build_lightmap_atlas(const BspFile& bsp, std::vector<std::array<float, 2>>& offsets) {
    // (-1: no place in the atlas.)
    offsets.assign(bsp.faces.size(), {-1.0f, -1.0f});
    // Only what is drawn: the faces of triggers and of the other brush
    // entities that are never drawn have lightmaps in the file too (a tenth
    // of the luxels over the game's maps, trigger_changelevel's and
    // trigger_hurt's most of them).
    std::vector<std::uint8_t> drawn(bsp.faces.size(), 0);
    for (const ModelInstance& inst : model_instances(bsp)) {
        const auto& model = bsp.models[inst.model];
        for (std::int32_t i = 0; i < model.num_faces; ++i) {
            const std::size_t f = static_cast<std::size_t>(model.first_face + i);
            drawn[f] = f < bsp.faces.size() && face_drawn(bsp, bsp.faces[f]);
        }
    }
    struct Rect {
        std::size_t face;
        std::uint32_t w, h;
    };
    std::vector<Rect> rects;
    std::uint64_t area = 0;
    for (std::size_t f = 0; f < bsp.faces.size(); ++f) {
        const BspFace& face = bsp.faces[f];
        if (!face_has_lightmap(bsp, face)) {
            continue;
        }
        if (!drawn[f]) {
            stats_.lightmap_luxels_left_out += static_cast<std::uint64_t>(face.lightmap_size[0] + 1) *
                                               static_cast<std::uint64_t>(face.lightmap_size[1] + 1) * face_styles(face);
            continue;
        }
        // Bump-lit faces: four blocks per style (flat, then the three directions).
        const bool bump = (bsp.texinfos[face.texinfo].flags & kSurfBumpLight) != 0;
        const auto blocks = static_cast<std::uint32_t>(face_styles(face)) * (bump ? 4 : 1);
        // Each block has a ring of one luxel round it, which keeps it apart
        // from its neighbours and gives the smooth lighting's filter what
        // lies past its edges (docs/RENDERING.md#smooth-lighting).
        const auto w = static_cast<std::uint32_t>(face.lightmap_size[0] + 3) * blocks;
        const auto h = static_cast<std::uint32_t>(face.lightmap_size[1] + 3);
        rects.push_back({f, w, h});
        area += std::uint64_t{w} * h;
    }
    std::sort(rects.begin(), rects.end(), [](const Rect& a, const Rect& b) { return a.h > b.h; });

    const std::uint32_t width = area > 1500u * 1500u ? 4096 : 2048;
    // Shelf packing; a 4x4 white block for faces that take no light comes
    // first, then a 4x4 black one for those given none, read at their middles
    // (the smooth lighting's filter spans four luxels).
    std::uint32_t x = 8, y = 0, shelf = 4;
    std::vector<std::array<std::uint32_t, 2>> placed(rects.size());
    for (std::size_t i = 0; i < rects.size(); ++i) {
        if (x + rects[i].w > width) {
            x = 0;
            y += shelf;
            shelf = 0;
        }
        placed[i] = {x, y};
        x += rects[i].w;
        shelf = std::max(shelf, rects[i].h);
    }
    const std::uint32_t height = std::max<std::uint32_t>(4, (y + shelf + 4) & ~3u);
    stats_.lightmap_width = width;
    stats_.lightmap_height = height;

    std::vector<std::uint16_t> pixels(std::size_t{width} * height * 4, 0);
    const std::uint16_t one = to_half(1.0f);
    for (std::uint32_t py = 0; py < 4; ++py) {
        for (std::uint32_t px = 0; px < 4; ++px) {
            const std::size_t o = (std::size_t{py} * width + px) * 4;
            pixels[o] = pixels[o + 1] = pixels[o + 2] = pixels[o + 3] = one;
        }
    }
    white_luxel_ = {2.0f, 2.0f};
    for (std::uint32_t py = 0; py < 4; ++py) {
        for (std::uint32_t px = 4; px < 8; ++px) {
            pixels[(std::size_t{py} * width + px) * 4 + 3] = one; // Black, opaque.
        }
    }
    black_luxel_ = {6.0f, 2.0f};

    // Each face's blocks and their rings, every face writing only its own rect.
    auto rings = formats::lightmap_ring_sources(bsp);
    core::JobPool::shared().parallel_for(rects.size(), [&](std::size_t i) {
        const BspFace& face = bsp.faces[rects[i].face];
        offsets[rects[i].face] = {static_cast<float>(placed[i][0] + 1), static_cast<float>(placed[i][1] + 1)};
        const auto lw = static_cast<std::size_t>(face.lightmap_size[0] + 1);
        const auto lh = static_cast<std::size_t>(face.lightmap_size[1] + 1);
        const std::size_t stride = lw + 2;
        const bool bump = (bsp.texinfos[face.texinfo].flags & kSurfBumpLight) != 0;
        const std::size_t kinds = bump ? 4 : 1;
        std::vector<std::array<float, 3>> block(stride * (lh + 2));
        std::vector<std::uint8_t> known(block.size());
        // The file holds the blocks in the same order: per style, flat then the three directions.
        for (std::size_t k = 0; k < face_styles(face) * kinds; ++k) {
            const std::byte* src = bsp.lighting.data() + face.light_offset + k * lw * lh * 4;
            std::fill(known.begin(), known.end(), std::uint8_t{0});
            for (std::size_t ly = 0; ly < lh; ++ly) {
                for (std::size_t lx = 0; lx < lw; ++lx) {
                    block[(ly + 1) * stride + lx + 1] = formats::decode_rgbe(src + (ly * lw + lx) * 4);
                }
            }
            for (const auto& r : rings[rects[i].face]) {
                if (const auto luxel = ring_luxel(bsp, r, face.styles[k / kinds], k % kinds)) {
                    const std::size_t at = static_cast<std::size_t>(r.y + 1) * stride + static_cast<std::size_t>(r.x + 1);
                    block[at] = *luxel;
                    known[at] = 1;
                }
            }
            formats::extend_lightmap_ring(block, known, lw, lh);
            for (std::size_t y = 0; y < lh + 2; ++y) {
                std::size_t o = ((placed[i][1] + y) * width + placed[i][0] + k * stride) * 4;
                for (std::size_t x = 0; x < stride; ++x, o += 4) {
                    for (std::size_t c = 0; c < 3; ++c) {
                        pixels[o + c] = to_half(block[y * stride + x][c]);
                    }
                    pixels[o + 3] = one;
                }
            }
        }
    });
    const std::span<const std::byte> mip = std::as_bytes(std::span(pixels));
    lightmap_ = device_.create_texture({width, height, 1, rhi::Format::RGBA16_Float}, std::span(&mip, 1));
    lightmap_pixels_ = std::move(pixels);
    lightmap_rings_ = std::move(rings);
}

void WorldRenderer::set_openness(const BspFile& bsp, const std::vector<std::vector<std::uint8_t>>& open) {
    if (open.size() != bsp.faces.size() || lightmap_pixels_.empty()) {
        return;
    }
    // In the lightmap's alpha, of each face's first block and its ring.
    const std::vector<std::array<float, 2>>& offsets = dynamic_->lightmap_offsets;
    const std::size_t width = stats_.lightmap_width;
    const auto at = [&](std::size_t f, float s, float t) { // Between luxels too.
        if (f >= open.size() || open[f].empty()) {
            return 1.0f;
        }
        const int w = bsp.faces[f].lightmap_size[0] + 1, h = bsp.faces[f].lightmap_size[1] + 1;
        const int x = std::clamp(static_cast<int>(s), 0, w - 1), y = std::clamp(static_cast<int>(t), 0, h - 1);
        const float fx = std::clamp(s - static_cast<float>(x), 0.0f, 1.0f), fy = std::clamp(t - static_cast<float>(y), 0.0f, 1.0f);
        const auto luxel = [&](int i, int j) {
            return static_cast<float>(open[f][static_cast<std::size_t>(std::min(j, h - 1) * w + std::min(i, w - 1))]) / 255.0f;
        };
        return (luxel(x, y) * (1 - fx) + luxel(x + 1, y) * fx) * (1 - fy) +
               (luxel(x, y + 1) * (1 - fx) + luxel(x + 1, y + 1) * fx) * fy;
    };
    std::vector<std::uint8_t> changed(offsets.size());
    core::JobPool::shared().parallel_for(offsets.size(), [&](std::size_t f) {
        const auto& rings = lightmap_rings_[f];
        if (offsets[f][0] < 0.0f ||
            (open[f].empty() && std::none_of(rings.begin(), rings.end(), [&](const auto& r) { return !open[r.face].empty(); }))) {
            return;
        }
        changed[f] = 1;
        const int w = bsp.faces[f].lightmap_size[0] + 1, h = bsp.faces[f].lightmap_size[1] + 1;
        const auto x0 = static_cast<std::ptrdiff_t>(offsets[f][0]), y0 = static_cast<std::ptrdiff_t>(offsets[f][1]);
        const auto put = [&](int x, int y, float value) {
            lightmap_pixels_[static_cast<std::size_t>((y0 + y) * static_cast<std::ptrdiff_t>(width) + x0 + x) * 4 + 3] = to_half(value);
        };
        for (int y = -1; y <= h; ++y) {
            for (int x = -1; x <= w; ++x) {
                put(x, y, at(f, static_cast<float>(std::clamp(x, 0, w - 1)), static_cast<float>(std::clamp(y, 0, h - 1))));
            }
        }
        for (const auto& r : rings) {
            put(r.x, r.y, at(r.face, r.s, r.t));
        }
    });
    if (std::find(changed.begin(), changed.end(), std::uint8_t{1}) != changed.end()) {
        device_.update_texture(*lightmap_, std::as_bytes(std::span(lightmap_pixels_)));
    }
    lightmap_pixels_ = {};
    lightmap_rings_ = {};
}

const rhi::Pipeline& WorldRenderer::pipeline_for(const RenderMaterial& m) const {
    const std::size_t blend = !m.translucent ? 0 : (m.additive ? 2 : 1);
    return *pipelines_[blend][m.no_cull ? 1 : 0];
}

std::size_t WorldRenderer::build_shader_data(const WorldDrawSettings& settings) {
    auto values = settings.style_values ? *settings.style_values : styles_.values(settings.time);
    if (!settings.light_styles) {
        std::fill(values.begin() + 1, values.end(), 0.0f);
    }
    // Light styles, the fog, then as many material params rows as fit in the shader data.
    constexpr std::size_t kStyleFloats = 4 * 16;
    constexpr std::size_t kFogFloats = 8;
    constexpr std::size_t kEyeFloats = 4;
    constexpr std::size_t kLightFloats = kMaxDynamicLights * kDynamicLightFloats;
    constexpr std::size_t kLampFloats = kLampShadowMaps * LampShadows::kRows * 4;
    constexpr std::size_t kHeadFloats = kStyleFloats + kFogFloats + kEyeFloats + kLightFloats + kLampFloats +
                                        kFireFloats + kGlassFloats;
    constexpr std::size_t kRowFloats = sizeof(MaterialParams) / sizeof(float);
    // Moved brush entities' transforms go after the params rows, 3 float4 each.
    std::size_t moved = 0;
    for (const auto& t : entity_transforms_) {
        moved += t.has_value();
    }
    const std::size_t rows = std::min<std::size_t>(
        settings.material_params ? settings.material_params->size() : 1,
        (rhi::kMaxShaderDataSize / sizeof(float) - kHeadFloats - moved * 12) / kRowFloats);
    const std::size_t transforms_at = kHeadFloats + std::max<std::size_t>(rows, 1) * kRowFloats;
    shader_data_.assign(transforms_at + moved * 12, 0.0f);
    std::size_t next = transforms_at;
    for (std::size_t i = 0; i < entity_transforms_.size(); ++i) {
        transform_rows_[i] = 0;
        if (entity_transforms_[i]) {
            std::copy(entity_transforms_[i]->begin(), entity_transforms_[i]->end(), shader_data_.begin() + static_cast<std::ptrdiff_t>(next));
            transform_rows_[i] = static_cast<std::uint32_t>(next / 4);
            next += 12;
        }
    }
    std::copy(values.begin(), values.end(), shader_data_.begin());
    const auto fog = settings.fog.rows();
    std::copy(fog.begin(), fog.end(), shader_data_.begin() + kStyleFloats);
    std::copy(settings.camera_position.begin(), settings.camera_position.end(),
              shader_data_.begin() + kStyleFloats + kFogFloats);
    shader_data_[kStyleFloats + kFogFloats + 3] = settings.night_vision; // The eye's fourth.
    // The dynamic lights, in the lightmaps' terms (the shader scales them).
    auto lights = pack_dynamic_lights(settings.dynamic_lights, 1.0f);
    for (std::size_t i = 0; i < kMaxDynamicLights; ++i) {
        lights[i * kDynamicLightFloats + kDynamicLightRimFloat] = settings.dynamic_rim; // OpenBL's.
    }
    std::copy(lights.begin(), lights.end(), shader_data_.begin() + kStyleFloats + kFogFloats + kEyeFloats);
    // The lamp shadows (OpenBL's): none unless given.
    if (settings.lamp_shadows) {
        std::copy(settings.lamp_shadows->begin(), settings.lamp_shadows->end(),
                  shader_data_.begin() + kStyleFloats + kFogFloats + kEyeFloats + kLightFloats);
    }
    if (settings.fires) { // OpenBL's.
        std::copy(settings.fires->begin(), settings.fires->end(),
                  shader_data_.begin() + kStyleFloats + kFogFloats + kEyeFloats + kLightFloats + kLampFloats);
    }
    shader_data_[kHeadFloats - kGlassFloats + 19] = settings.contact_shade; // OpenBL's.
    if (settings.glass) {
        float* g = shader_data_.data() + kHeadFloats - kGlassFloats;
        const auto& vp = pass_.view_projection; // (Glass is drawn in the translucent pass alone.)
        for (std::size_t r = 0; r < 4; ++r) {
            for (std::size_t c = 0; c < 4; ++c) {
                g[r * 4 + c] = vp[c * 4 + r];
            }
        }
        g[16] = settings.glass->depth_terms[0];
        g[17] = settings.glass->depth_terms[1];
        // The nearest hits, each where its brush entity is now.
        std::vector<std::pair<float, std::array<float, 8>>> hits;
        if (settings.glass->hits) {
            for (const GlassHit& h : *settings.glass->hits) {
                std::array<float, 3> at = h.at;
                if (h.entity >= 0 && static_cast<std::size_t>(h.entity) < entity_transforms_.size()) {
                    if (const auto& t = entity_transforms_[static_cast<std::size_t>(h.entity)]) {
                        for (std::size_t k = 0; k < 3; ++k) {
                            at[k] = (*t)[k * 4] * h.at[0] + (*t)[k * 4 + 1] * h.at[1] + (*t)[k * 4 + 2] * h.at[2] + (*t)[k * 4 + 3];
                        }
                    }
                }
                const float dx = at[0] - settings.camera_position[0], dy = at[1] - settings.camera_position[1],
                            dz = at[2] - settings.camera_position[2];
                hits.push_back({dx * dx + dy * dy + dz * dz,
                                {at[0], at[1], at[2], h.seed, h.radius, h.cracks, h.hole, 0.0f}});
            }
        }
        const std::size_t shown = std::min(hits.size(), kMaxGlassHits);
        std::partial_sort(hits.begin(), hits.begin() + static_cast<std::ptrdiff_t>(shown), hits.end(),
                          [](const auto& a, const auto& b) { return a.first < b.first; });
        g[18] = static_cast<float>(shown);
        for (std::size_t i = 0; i < shown; ++i) {
            std::copy(hits[i].second.begin(), hits[i].second.end(), g + 20 + i * 8);
        }
    }
    for (std::size_t r = 0; r < std::max<std::size_t>(rows, 1); ++r) {
        const MaterialParams p = settings.material_params && r < rows ? (*settings.material_params)[r] : MaterialParams{};
        std::memcpy(shader_data_.data() + kHeadFloats + r * kRowFloats, &p, sizeof(p));
    }
    // OpenBL's: what stops the dynamic lights (render/light_walls.hpp), a
    // table a light after everything else, where it fits; the light's row
    // says where.
    if (settings.light_walls && settings.dynamic_lights) {
        for (std::size_t i = 0; i < std::min(settings.dynamic_lights->size(), kMaxDynamicLights); ++i) {
            const std::shared_ptr<const LightWalls>& walls = (*settings.light_walls)[i];
            if (!walls ||
                (shader_data_.size() + LightWalls::kRows * 4) * sizeof(float) > rhi::kMaxShaderDataSize) {
                continue;
            }
            shader_data_[kStyleFloats + kFogFloats + kEyeFloats + i * kDynamicLightFloats +
                         kDynamicLightWallsFloat] = static_cast<float>(shader_data_.size() / 4);
            append_light_walls(shader_data_, *walls);
        }
    }
    // The casting lamps' likewise, their rows' last float saying where.
    if (settings.lamp_shadows && settings.lamp_walls) {
        for (std::size_t i = 0; i < settings.lamp_walls->size(); ++i) {
            const std::shared_ptr<const LightWalls>& walls = (*settings.lamp_walls)[i];
            const std::size_t lamp = kStyleFloats + kFogFloats + kEyeFloats + kLightFloats + i * LampShadows::kRows * 4;
            if (!walls || shader_data_[lamp + 23] <= 0.0f ||
                (shader_data_.size() + LightWalls::kRows * 4) * sizeof(float) > rhi::kMaxShaderDataSize) {
                continue;
            }
            shader_data_[lamp + 35] = static_cast<float>(shader_data_.size() / 4);
            append_light_walls(shader_data_, *walls);
        }
    }
    // OpenBL's room reflections: a box a cubemap, and in each material's row
    // where its cubemap's lies (the self-illumination tint's fourth).
    if (settings.rooms && settings.cubemap_rows) {
        std::vector<float> placed(settings.rooms->size(), 0.0f);
        for (const auto& [row, cubemap] : *settings.cubemap_rows) {
            if (row >= rows || cubemap >= placed.size() || (*settings.rooms)[cubemap].strength <= 0.0f) {
                continue;
            }
            if (placed[cubemap] == 0.0f) {
                if ((shader_data_.size() + kRoomBoxFloats) * sizeof(float) > rhi::kMaxShaderDataSize) {
                    break;
                }
                placed[cubemap] = static_cast<float>(shader_data_.size() / 4);
                const auto box = room_box_rows((*settings.rooms)[cubemap]);
                shader_data_.insert(shader_data_.end(), box.begin(), box.end());
            }
            shader_data_[kHeadFloats + row * kRowFloats + 15] = placed[cubemap];
        }
    }
    return std::max<std::size_t>(rows, 1);
}

// The alpha from which a translucent material's texel counts as solid.
constexpr float kSolidAlpha = 0.99f;

void WorldRenderer::draw_batch(rhi::CommandList& cmd, const Batch& batch, const std::array<float, 16>& vp,
                               const WorldDrawSettings& settings, std::size_t rows, const rhi::Pipeline*& bound,
                               const rhi::ShaderDataRef* data, bool solid) {
    if ((batch.monitor >= 0 && !settings.draw_monitors) || batch.skybox != settings.skybox || hidden(batch)) {
        return;
    }
    if (batch.over_water && settings.enhanced_water &&
        !entity_transforms_[static_cast<std::size_t>(batch.entity_index)]) {
        return; // The real water under it shows instead (unless it has been moved off it).
    }
    // Broken glass: its pieces are drawn in its brush's place (and the
    // decals on it gone with it).
    if (batch.entity_index >= 0 && !glass_.empty() && broken_glass(batch.entity_index)) {
        return;
    }
    const RenderMaterial& m = *batch.material;
    // An area portal window's brush: by the viewer's distance to its bounds.
    float opacity = 1.0f;
    if (batch.portal_fade) {
        float d2 = 0;
        for (std::size_t k = 0; k < 3; ++k) {
            const float d = std::max({batch.mins[k] - settings.camera_position[k], 0.0f,
                                      settings.camera_position[k] - batch.maxs[k]});
            d2 += d * d;
        }
        const auto& f = *batch.portal_fade;
        const float t = f.end > f.start ? std::clamp((std::sqrt(d2) - f.start) / (f.end - f.start), 0.0f, 1.0f) : 1.0f;
        opacity = f.limit + (1.0f - f.limit) * t;
        if (opacity <= 0.0f) {
            return;
        }
    }
    // A brush entity's rendercolor and, out of the normal mode, its
    // renderamt (docs/RENDERING.md#render-keys).
    const EntityLook look = batch.entity_index >= 0 && !batch.decal
                                ? entity_looks_[static_cast<std::size_t>(batch.entity_index)] : EntityLook{};
    if (m.translucent) {
        opacity *= look.alpha;
    }
    // Whether the opaque pass draws what is solid of it: only what hides all
    // that is behind it.
    const bool has_solid =
        (m.translucent || batch.portal_fade) && !batch.decal && m.base && !m.additive && !m.modulate && !m.glass_only &&
        !m.refract && opacity * batch.opacity >= 0.999f &&
        (!m.translucent || !settings.material_params || m.params_index >= rows ||
         (*settings.material_params)[m.params_index].color[3] >= 0.999f);
    if (solid ? !has_solid : has_solid && !m.translucent) {
        return; // (An opaque one not faded at all: drawn whole there.)
    }
    const GlassView* view =
        !solid && settings.glass && settings.glass->scene && pane(batch) ? settings.glass : nullptr;
    const rhi::Pipeline& pipeline = solid                        ? *pipelines_[0][m.no_cull ? 1 : 0]
                                    : view                       ? *pane_pipelines_[m.no_cull ? 1 : 0]
                                    : batch.decal || m.modulate  ? *decal_pipelines_[m.modulate ? 1 : 0]
                                    : batch.portal_fade && !m.translucent ? *pipelines_[1][m.no_cull ? 1 : 0]
                                                                         : pipeline_for(m);
    if (&pipeline != bound) {
        cmd.set_pipeline(pipeline);
        if (data) {
            cmd.bind_shader_data(*data);
        } else {
            cmd.set_shader_data(shader_data_.data(), shader_data_.size() * sizeof(float));
        }
        bound = &pipeline;
    }
    PushConstants pc{};
    std::memcpy(pc.mvp, vp.data(), sizeof(pc.mvp));
    if (batch.entity_index >= 0) {
        const auto e = static_cast<std::size_t>(batch.entity_index);
        if (entity_transforms_[e] && transform_rows_[e] != 0) {
            const auto mvp = multiply(vp, transform_matrix(*entity_transforms_[e]));
            std::memcpy(pc.mvp, mvp.data(), sizeof(pc.mvp));
            pc.transform_row = transform_rows_[e];
        }
    }
    pc.light_scale = settings.light_scale;
    pc.alpha_ref = shader_alpha_ref(m);
    pc.flags = (m.alpha_test ? kAlphaTest : 0) | (m.blend_layers ? kBlendLayers : 0) |
               (settings.smooth_lightmaps ? kSmoothLight : 0) |
               ((m.unlit || settings.fullbright) ? kUnlit : 0) | (m.self_illum ? kSelfIllum : 0) |
               ((m.translucent || batch.decal) ? kTranslucent : 0) | (m.modulate ? kModulate : 0) |
               (m.multiply_layers ? kMultiplyLayers : 0) | ((m.additive && !batch.decal) ? kAdditive : 0) |
               (m.envmap && settings.envmaps ? kEnvmap | (static_cast<std::uint32_t>(m.envmap_mask_mode) << kEnvmapMaskShift) : 0) |
               (m.bumpmap && settings.bumpmaps && !batch.decal ? kBump : 0) | (m.detail && !m.modulate ? kDetail : 0) |
               (settings.lamp_cutouts && casts_cutout(batch) ? kLampCaster : 0);
    if (settings.surface_filter && batch.monitor < 0) {
        pc.flags |= kMagnify | (batch.decal && m.translucent && !m.modulate && !m.additive ? kMagnifyDecal : 0u);
    }
    if (settings.surface_grain && m.grain && !m.detail && batch.monitor < 0 && !batch.decal) {
        pc.flags |= kGrain;
    }
    // An additive material whose base alpha is its self-illumination or
    // envmap mask adds its colour whole (ONE, ONE): the alpha is no opacity
    // (Source's SetAdditiveBlendingShadowState, by TextureIsTranslucent).
    // sp_giovanni_5's rosette of light on the pit's floor is one.
    if (m.additive && !batch.decal && (m.self_illum || m.envmap_mask_mode == RenderMaterial::EnvmapMask::BaseAlpha)) {
        pc.flags |= kOpacityOnly;
    }
    pc.params_index = m.params_index < rows ? m.params_index : 0;
    pc.opacity = opacity * batch.opacity;
    pc.entity_color = look.color;
    if (batch.portal_fade) {
        pc.flags |= kTranslucent | (m.translucent ? 0u : kOpacityOnly);
    }
    if (solid) {
        pc.flags &= ~(kTranslucent | kOpacityOnly);
        if (m.translucent) {
            pc.flags |= kAlphaTest;
            pc.alpha_ref = kSolidAlpha;
        }
    } else if (has_solid && !m.glass) {
        pc.flags |= kSolidDrawn; // (Glass is drawn whole over it: its cracks run on across what is painted on it.)
    }
    if (view) {
        MaterialSystem& ms = *materials_;
        const bool layers = m.blend_layers || m.multiply_layers;
        const rhi::Texture* base = m.base_frames.empty() ? m.base : m.base_frames[m.base_frame % m.base_frames.size()];
        cmd.set_bind_group(pane_group(*view, {&batch, base, nullptr},
                                      {base, layers ? m.base2 : base, lightmap_.get(), m.envmap ? m.envmap : ms.black_cube(),
                                       m.envmap_mask ? m.envmap_mask : ms.white(), m.bumpmap ? m.bumpmap : ms.white(),
                                       m.detail ? m.detail : m.grain ? m.grain : ms.white()}));
    } else {
        cmd.set_bind_group(batch.current_bind_group());
    }
    cmd.push_constants(&pc, sizeof(pc));
    const formats::ViewVisibility* vis = settings.visibility;
    if (!vis || batch.runs.empty()) {
        cmd.draw_indexed(batch.index_count, batch.first_index);
        return;
    }
    // A brush entity the simulation has moved (a door swung open) is not
    // where its runs' boxes and clusters were found: it is culled by its
    // box moved with it, against the frustum alone. (Culled as in the map,
    // an open door vanished whenever its doorway was out of view.)
    if (const auto moved = moved_box(batch)) {
        if (vis->box(moved->first, moved->second)) {
            cmd.draw_indexed(batch.index_count, batch.first_index);
        }
        return;
    }
    // The visible runs, adjacent ones merged into one draw.
    std::uint32_t first = 0, count = 0;
    for (const Batch::Run& run : batch.runs) {
        bool visible = vis->box(run.mins, run.maxs);
        if (visible && !vis->sees_all_clusters()) {
            visible = run.clusters.empty() || std::any_of(run.clusters.begin(), run.clusters.end(),
                                                         [&](std::int32_t c) { return vis->cluster(c); });
        }
        if (!visible) {
            continue;
        }
        if (count > 0 && first + count == run.first_index) {
            count += run.index_count;
            continue;
        }
        if (count > 0) {
            cmd.draw_indexed(count, first);
        }
        first = run.first_index;
        count = run.index_count;
    }
    if (count > 0) {
        cmd.draw_indexed(count, first);
    }
}

std::optional<std::pair<formats::Vec3, formats::Vec3>> WorldRenderer::moved_box(const Batch& batch) const {
    if (batch.entity_index < 0 || !entity_transforms_[static_cast<std::size_t>(batch.entity_index)]) {
        return std::nullopt;
    }
    const std::array<float, 12>& t = *entity_transforms_[static_cast<std::size_t>(batch.entity_index)];
    // Its faces' box in the map: the batch's own, or its runs' together.
    formats::Vec3 lo = batch.mins, hi = batch.maxs;
    if (!batch.runs.empty()) {
        lo = {1e30f, 1e30f, 1e30f};
        hi = {-1e30f, -1e30f, -1e30f};
        for (const Batch::Run& run : batch.runs) {
            for (std::size_t k = 0; k < 3; ++k) {
                lo[k] = std::min(lo[k], run.mins[k]);
                hi[k] = std::max(hi[k], run.maxs[k]);
            }
        }
    }
    formats::Vec3 out_lo{1e30f, 1e30f, 1e30f}, out_hi{-1e30f, -1e30f, -1e30f};
    for (int corner = 0; corner < 8; ++corner) {
        const formats::Vec3 p{(corner & 1) ? hi[0] : lo[0], (corner & 2) ? hi[1] : lo[1], (corner & 4) ? hi[2] : lo[2]};
        for (std::size_t k = 0; k < 3; ++k) {
            const float v = t[k * 4] * p[0] + t[k * 4 + 1] * p[1] + t[k * 4 + 2] * p[2] + t[k * 4 + 3];
            out_lo[k] = std::min(out_lo[k], v);
            out_hi[k] = std::max(out_hi[k], v);
        }
    }
    return std::pair{out_lo, out_hi};
}

void WorldRenderer::draw_batches(rhi::CommandList& cmd, const std::vector<Batch>& batches,
                                 const std::array<float, 16>& vp, const WorldDrawSettings& settings, std::size_t rows,
                                 rhi::ShaderDataRef data) {
    // Bound again at each pipeline change.
    const rhi::Pipeline* bound = nullptr;
    for (const Batch& batch : batches) {
        draw_batch(cmd, batch, vp, settings, rows, bound, &data);
    }
}

void WorldRenderer::draw_opaque(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                                const WorldDrawSettings& settings) {
    if (!vertices_) {
        return;
    }
    cmd.set_pipeline(*pipelines_[0][0]);
    cmd.set_vertex_buffer(*vertices_);
    cmd.set_index_buffer(*indices_);
    // The view's shader data placed once for the faces, the decals and those
    // made in play (each placed a copy of its own, and a frame with water
    // seen ran out of shader data).
    const std::size_t rows = build_shader_data(settings);
    const rhi::ShaderDataRef data = cmd.set_shader_data(shader_data_.data(), shader_data_.size() * sizeof(float));
    draw_batches(cmd, opaque_, view_projection, settings, rows, data);
    // OpenBL's: the solid part of what is translucent, so that the depth has
    // it (docs/RENDERING.md#the-solid-part-of-the-translucent). The
    // translucent pass draws the rest.
    const rhi::Pipeline* bound = nullptr;
    for (const Batch& batch : translucent_) {
        draw_batch(cmd, batch, view_projection, settings, rows, bound, &data, true);
    }
    draw_batches(cmd, decals_, view_projection, settings, rows, data);
    draw_dynamic_decals(cmd, view_projection, settings, rows, data);
}

const rhi::Texture* WorldRenderer::draw_floor_gloss(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                                                    const rhi::Texture& depth, const std::array<float, 2>& depth_to_z) {
    if (!vertices_ || !gloss_pipeline_ || gloss_batches_.empty()) {
        return nullptr;
    }
    const std::uint32_t w = depth.desc().width, h = depth.desc().height;
    if (!gloss_target_ || gloss_target_->texture().desc().width != w || gloss_target_->texture().desc().height != h) {
        gloss_target_ = device_.create_render_target(w, h, 1, false);
        gloss_groups_.clear();
    }
    if (gloss_depth_ != &depth) {
        gloss_groups_.clear(); // Another view target, or one made again.
        gloss_depth_ = &depth;
    }
    struct GlossPush {
        float mvp[16];
        float depth_to_z[2];
        float tint;
        std::uint32_t mask_mode;
    };
    static_assert(sizeof(GlossPush) == 80);
    const float clear[4] = {0, 0, 0, 0};
    cmd.begin_render_target(*gloss_target_, clear);
    cmd.set_pipeline(*gloss_pipeline_);
    cmd.set_vertex_buffer(*vertices_);
    cmd.set_index_buffer(*indices_);
    const MaterialSystem& ms = *materials_;
    for (const GlossBatch& g : gloss_batches_) {
        const Batch& batch = opaque_[g.batch];
        // A moved brush entity (a door) is drawn where it was built: left out.
        if (hidden(batch) || (batch.entity_index >= 0 &&
                              entity_transforms_[static_cast<std::size_t>(batch.entity_index)].has_value())) {
            continue;
        }
        auto& group = gloss_groups_[g.batch];
        if (!group) {
            const RenderMaterial& m = *batch.material;
            const std::array<const rhi::Texture*, 3> textures{m.base, m.envmap_mask ? m.envmap_mask : ms.white(), &depth};
            group = device_.create_bind_group(*gloss_pipeline_, *sampler_, textures);
        }
        cmd.set_bind_group(*group);
        GlossPush pc{};
        std::copy(view_projection.begin(), view_projection.end(), pc.mvp);
        pc.depth_to_z[0] = depth_to_z[0];
        pc.depth_to_z[1] = depth_to_z[1];
        pc.tint = g.tint;
        pc.mask_mode = g.mask_mode;
        cmd.push_constants(&pc, sizeof(pc));
        cmd.draw_indexed(batch.index_count, batch.first_index);
    }
    cmd.end_render_target();
    return &gloss_target_->texture();
}

void WorldRenderer::draw_water_surfaces(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                                        const WorldDrawSettings& settings) {
    if (!vertices_) {
        return;
    }
    cmd.set_pipeline(*pipelines_[0][0]);
    cmd.set_vertex_buffer(*vertices_);
    cmd.set_index_buffer(*indices_);
    draw_water(cmd, view_projection, settings);
}

WorldRenderer::EntityLook WorldRenderer::entity_look(const EntityState& state) {
    EntityLook look;
    look.alpha = std::clamp(state.alpha, 0.0f, 1.0f);
    if (state.color != std::array<float, 3>{1.0f, 1.0f, 1.0f}) {
        look.color = 1u << 24;
        for (std::size_t k = 0; k < 3; ++k) {
            look.color |= static_cast<std::uint32_t>(std::lround(std::clamp(state.color[k], 0.0f, 1.0f) * 255.0f)) << (8 * k);
        }
    }
    return look;
}

void WorldRenderer::set_entity_states(const std::vector<EntityState>& states) {
    for (std::size_t i = 0; i < entity_hidden_.size(); ++i) {
        entity_hidden_[i] = i < states.size() && states[i].hidden;
        entity_transforms_[i] = i < states.size() ? states[i].transform : std::nullopt;
        entity_looks_[i] = i < states.size() ? entity_look(states[i]) : EntityLook{};
    }
}

void WorldRenderer::collect_translucent(const formats::BspDrawOrder& order, const WorldDrawSettings& settings,
                                        std::uint32_t source, std::vector<TranslucentItem>& out) const {
    const auto& eye = settings.camera_position;
    for (std::size_t i = 0; i < translucent_.size(); ++i) {
        const Batch& b = translucent_[i];
        if (b.skybox != settings.skybox || (b.monitor >= 0 && !settings.draw_monitors) || hidden(b)) {
            continue;
        }
        if (const auto moved = moved_box(b)) {
            if (settings.visibility && !settings.visibility->box(moved->first, moved->second)) {
                continue;
            }
        } else if (settings.visibility && !settings.visibility->object(b.leaves, b.mins, b.maxs)) {
            continue;
        }
        TranslucentItem item;
        item.slot = b.node >= 0 ? order.node_slot(static_cast<std::size_t>(b.node)) : order.nearest_slot(b.leaves);
        item.world = !b.entity;
        const float dx = b.center[0] - eye[0], dy = b.center[1] - eye[1], dz = b.center[2] - eye[2];
        item.distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        item.middle = {b.center[0], b.center[1], b.center[2]};
        item.source = source;
        item.index = static_cast<std::uint32_t>(i);
        out.push_back(item);
    }
}

void WorldRenderer::begin_translucent(rhi::CommandList& cmd, const std::array<float, 16>& view_projection,
                                      const WorldDrawSettings& settings) {
    pass_.view_projection = view_projection;
    pass_.settings = settings;
    pass_.rows = build_shader_data(settings);
    pass_.bound = nullptr;
    ++translucent_passes_;
    if (!vertices_) {
        return;
    }
    cmd.set_pipeline(*pipelines_[1][0]);
    pass_.data = cmd.set_shader_data(shader_data_.data(), shader_data_.size() * sizeof(float));
}

void WorldRenderer::draw_translucent_item(rhi::CommandList& cmd, std::uint32_t index, bool rebind) {
    if (!vertices_ || index >= translucent_.size()) {
        return;
    }
    if (rebind) {
        pass_.bound = nullptr;
    }
    const Batch& batch = translucent_[index];
    if (batch.entity_index >= 0 && !glass_.empty()) {
        BrokenGlass* glass = find_glass(batch.entity_index);
        if (glass && glass->broken) {
            if (glass->batch == static_cast<std::int32_t>(index) && batch.skybox == pass_.settings.skybox) {
                draw_broken_glass(cmd, *glass);
            }
            return;
        }
    }
    if (!pass_.bound) {
        cmd.set_vertex_buffer(*vertices_);
        cmd.set_index_buffer(*indices_);
    }
    draw_batch(cmd, batch, pass_.view_projection, pass_.settings, pass_.rows, pass_.bound, &pass_.data);
}

void WorldRenderer::draw_water(rhi::CommandList& cmd, const std::array<float, 16>& vp,
                               const WorldDrawSettings& settings) {
    if (water_.empty() || !settings.draw_water) {
        return;
    }
    cmd.set_pipeline(*water_pipeline_);
    // Shader data: camera position and time, the world fog, then the
    // view-projection matrix (the same for every water batch).
    const auto fog = settings.fog.rows();
    water_data_.assign({settings.camera_position[0], settings.camera_position[1], settings.camera_position[2],
                        settings.time});
    water_data_.insert(water_data_.end(), fog.begin(), fog.end());
    water_data_.insert(water_data_.end(), vp.begin(), vp.end());
    // Enhanced water's: the lamps' count, the refraction's depth row and
    // scale, and the lamps (OpenBL's; docs/RENDERING.md#enhanced-water).
    // (None in the 3D skybox: the lamps are the world's, at its scale.)
    const std::size_t lamps = settings.enhanced_water && settings.water_lamps && !settings.skybox
                                  ? std::min(settings.water_lamps->size(), kMaxWaterLamps)
                                  : 0;
    const auto& rd = settings.refraction_depth;
    const bool shore = settings.enhanced_water && rd[3] != 0.0f && rd[4] != 0.0f && rd[5] != 0.0f;
    water_data_.insert(water_data_.end(), {static_cast<float>(lamps), 0.0f, 0.0f, 0.0f});
    water_data_.insert(water_data_.end(), {rd[0], rd[1], rd[2], rd[3], rd[4], rd[5], 0.0f, 0.0f});
    for (std::size_t i = 0; i < lamps; ++i) {
        const WaterLamp& l = (*settings.water_lamps)[i];
        water_data_.insert(water_data_.end(), {l.origin[0], l.origin[1], l.origin[2], l.reach, l.color[0], l.color[1],
                                               l.color[2], 0.0f});
    }
    cmd.set_shader_data(water_data_.data(), water_data_.size() * sizeof(float));
    WaterPushConstants pc{};
    for (const Batch& batch : water_) {
        if (batch.skybox != settings.skybox || hidden(batch) || (batch.enhanced && !settings.enhanced_water)) {
            continue;
        }
        // Out of the view or its PVS, as the world's other faces
        // (docs/RENDERING.md#visibility): what hides it may be an undrawn
        // face, as the rock under sp_endsequences_b's sea is.
        if (settings.visibility) {
            const auto moved = moved_box(batch);
            if (moved ? !settings.visibility->box(moved->first, moved->second)
                      : !settings.visibility->object(batch.leaves, batch.mins, batch.maxs)) {
                continue;
            }
        }
        // From below the surface (the faces face up), with the $bottommaterial.
        const bool below = settings.camera_position[2] < batch.center[2];
        const bool bottom = below && batch.material->bottom && batch.bottom_bind_group;
        const RenderMaterial& m = bottom ? *batch.material->bottom : *batch.material;
        const bool targets = settings.water_targets && water_reflection_ && !batch.skybox;
        // Enhanced water draws $forcecheap water with the reflection and the
        // refraction its $bottommaterial has (OpenBL's;
        // docs/RENDERING.md#enhanced-water), with its own waves and fog.
        const bool uncheapened = settings.enhanced_water && targets && !bottom && m.force_cheap && m.bottom &&
                                 m.bottom->reflect && m.bottom->refract;
        const RenderMaterial& look = uncheapened ? *m.bottom : m;
        const bool refract = targets && look.refract;
        for (std::size_t k = 0; k < 3; ++k) {
            // Without a refraction, the surface shows its fog colour.
            pc.refract[k] = refract ? look.refract_tint[k] : m.fog_color[k];
            pc.reflect[k] = look.reflect_tint[k];
            pc.bump_u[k] = m.bump_transform[k];
            pc.bump_v[k] = m.bump_transform[3 + k];
        }
        pc.refract[3] = look.refract_amount;
        pc.reflect[3] = look.reflect_amount;
        // Cheap water needs no render targets, so it works in the 3D skybox too
        // (la_dane_1's open sea is skybox water).
        const bool cheap = !uncheapened && m.envmap && (m.force_cheap || m.cheap_end > m.cheap_start);
        pc.bump_u[3] = static_cast<float>((targets && look.reflect ? kWaterReflect : 0) | (refract ? kWaterRefract : 0) |
                                          (cheap ? kWaterCheap : 0) | (cheap && m.force_cheap ? kWaterForceCheap : 0) |
                                          (below ? kWaterUnderside : 0) |
                                          (settings.enhanced_water ? kWaterEnhanced : 0) |
                                          (shore && refract ? kWaterShore : 0));
        for (std::size_t k = 0; k < 3; ++k) {
            pc.cheap[k] = m.fog_color[k];
        }
        // Distances are world units; the 3D skybox is drawn at 1/scale (as for its fog).
        const float scale = batch.skybox && sky_camera_ ? sky_camera_->scale : 1.0f;
        pc.cheap_range[0] = m.cheap_start / scale;
        pc.cheap_range[1] = m.cheap_end / scale;
        if (bottom) {
            const auto& frames = batch.bottom_frame_bind_groups;
            cmd.set_bind_group(frames.empty() ? *batch.bottom_bind_group : *frames[m.normal_frame % frames.size()]);
        } else {
            cmd.set_bind_group(batch.current_bind_group());
        }
        cmd.push_constants(&pc, sizeof(pc));
        cmd.draw_indexed(batch.index_count, batch.first_index);
    }
}

} // namespace openbl::render
